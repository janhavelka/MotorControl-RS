#!/usr/bin/env python3
"""Plan and rehearse RS qualification offline. Rehearsals use synthetic byte tapes."""

import argparse
import ast
from collections import Counter
import csv
import json
from pathlib import Path
import re
import subprocess
import sys
from types import SimpleNamespace

import bench_stress
from bench_probe import BenchError
from check_promptset import SOFTWARE, check
import coverage_matrix
import hil_candidate
import hil_fixture
import hil_rehearsal as rehearsal

ROOT = Path(__file__).resolve().parents[1]
PROMPTS = ROOT / "docs/prompts"
ESS = PROMPTS / "ess_driver"


def registries(file, *names):
    """Read literal registry keys without importing the device clients."""
    tree = ast.parse((ROOT / "scripts" / file).read_text(encoding="utf-8"), filename=file)
    result = {}
    for node in tree.body:
        if not isinstance(node, ast.Assign) or not isinstance(node.targets[0], ast.Name):
            continue
        name = node.targets[0].id
        if name not in names:
            continue
        if name in result or not isinstance(node.value, ast.Dict):
            raise ValueError(f"{file}: expected one {name} dictionary")
        keys = []
        for key, value in zip(node.value.keys, node.value.values):
            if key is None and isinstance(value, ast.Name) and value.id in result:
                keys.extend(result[value.id])
            elif isinstance(key, ast.Constant) and isinstance(key.value, str):
                keys.append(key.value)
            else:
                raise ValueError(f"{file}: unknown {name} entry")
        if not keys or len(set(keys)) != len(keys):
            raise ValueError(f"{file}: empty or duplicate names in {name}")
        result[name] = keys
    if missing := set(names) - result.keys():
        raise ValueError(f"{file}: missing {sorted(missing)}")
    return result


def profile_cases(profile, file, pattern, expected):
    path = PROMPTS / profile / file
    ids = re.findall(pattern, path.read_text(encoding="utf-8"), re.M)
    if ids != expected:
        raise ValueError(f"{file}: expected {expected}, found {ids}")
    return {"source": path.relative_to(ROOT).as_posix(), "cases": ids}


def historical_evidence(framework):
    """Reconcile the archived per-image records, keeping every trial verdict."""
    directory = ROOT / "docs/reports/2026-12-20_ess_01"
    files = {key: directory / f"{framework}_{key}.json" for key in ("expected", "cases", "companion")}
    inputs = {key: coverage_matrix.load(path) for key, path in files.items()}
    rows = coverage_matrix.strict_rows(coverage_matrix.load(coverage_matrix.INVENTORY), **inputs)
    saved = directory / f"{framework}_matrix.json"
    if coverage_matrix.load(saved) != dict(rows=rows, operations=coverage_matrix.operations(rows), problems=[]):
        raise ValueError(f"{saved.name}: matrix differs from the strict join")
    return {
        "sources": {key: path.relative_to(ROOT).as_posix() for key, path in files.items()},
        "matrix": saved.relative_to(ROOT).as_posix(),
        "image": inputs["expected"]["image"],
        "variant_count": len(inputs["expected"]["variants"]),
        "case_ids": sorted({row["case"] for row in inputs["cases"]["variants"].values() if "case" in row}),
        "recorded_verdicts": Counter(row["verdict"] for row in inputs["companion"].values()),
        "failed_trials": {trial: row["case"] for trial, row in inputs["companion"].items()
                          if row["verdict"] == "FAIL"},
        "variants": {variant: {**spec, "mapping": inputs["cases"]["variants"][variant]}
                     for variant, spec in inputs["expected"]["variants"].items()},
    }


WIRED_REGISTRIES = (
    ("04", "bench_scenarios", "FOLDER_SCENARIOS"), ("06", "bench_outputs", "CASES"),
    ("07", "bench_stop_inputs", "CASES"), ("09", "bench_input_starts", "CASES"),
    ("10", "bench_pairs", "CASES"), ("11", "bench_limits", "CASES"), ("12", "bench_switch", "CASES"),
    ("13+21", "bench_pt", "CASES"), ("14", "bench_velocity", "CASES"), ("15", "bench_tuning", "CASES"),
    ("16", "bench_alarms", "CASES"), ("17", "bench_persistence", "CASES"), ("18", "bench_link", "CASES"),
    ("19", "bench_multi", "CASES"), ("20", "bench_soak_wired", "CASES"),
)

# Key refusals by procedure, since wired names and qualification items overlap.
PROFILE_REFUSALS = {
    "LC57BK/12A/Q3": "No owned finite slot, bounded move and independent stop on this read-only fixture.",
    "LC57BK/12A/Q4": "Requires RC hardware and independent shaft measurement.",
    "LC57BK/12A/Q5": "No measured shaft scale, finite displacement bound or setting activation evidence.",
    "LC57BK/12A/Q7": "No qualified relative basis, finite rearm or switch fixture.",
    "LC57BK/12A/Q8": "Negative native encoding remains unresolved. Test host rejection only.",
    "LC57BK/12A/Q9": "No bounded position move, qualified pause or independent stop observation.",
    "LC57BK/12A/Q10": "No torque and command interlocks for enable-affecting reset.",
    "LC57BK/12A/Q11": "Requires real switches or qualified index and a bounded method plan.",
    "LC57BK/12A/Q12": "No controlled restart. PA_049 and hole 0x0031 remain excluded.",
    "LC57BK/12B/3": "No authorized slot, command, stop and restoration fixture for finite moves.",
    "LC57BK/12B/4": "Requires separate loop hardware, encoder and independent shaft measurement.",
    "LC57BK/12B/5": "No switch, brake, controlled restart or bounded fault fixture.",
    "LC57BK/12B/6": "Failure follow-up needs a new verified candidate and separate admission. No automatic replay.",
    "TL57/12/5": "No switch, load, restart, instrumented timing or separately authorized stress fixture.",
    "TL57/12/6": "Failure follow-up needs a new verified candidate and separate admission. No automatic replay.",
}

REFUSALS = {
    **rehearsal.HOLDS,
    ("01", "B08"): "Staged 100/2000-step group trial needs a verified inverse on each original member. "
                   "The wired 19 absolute plans do not establish that return.",
    ("01", "B08v"): "Historical equal-profile substitution only. Preserve the three first-sample failures. "
                    "The 5000-step observation cannot qualify staged B08.",
    **{("10", case): "Historical experiment or recovery record. Its experimental image route was withdrawn."
       for case in ("P1", "P2", "P3", "P4", "E1", "E2", "E3P", "P3D", "E3X", "E2R", "RB", "E3N")},
    ("17", "P0"): "Needs the owner to disconnect the correct combined plug and witness the return.",
    **{("17", case): "Requires controlled restart, saved baseline or proved return to the original endpoint."
       for case in ("S1", "S2", "P2", "P3", "P4a", "P4b", "P4c", "P5", "F1", "F2", "C1", "C2", "D1", "D2")},
    ("09", "R"): "No verified selected-to-group inverse. Do not reselect after a pending write.",
    ("11", "L4"): "bench_limits.prior_l1 admits drive 4 mode 1 only for S4 after three verified L1 trials.",
    ("11", "L5b"): "Function-7 input/start conflict.",
    ("11", "S5"): "Active soft-limit incompatibility.",
    ("11", "L9"): "Plan-only by stage 05.",
    ("12", "H10"): "No proved function-11 trigger, dead-man and independent stop route.",
    ("13+21", "P2"): "Historical only. Absolute PT refuses. Keep P2r as the refusal trial.",
    ("13+21", "P9"): "Plan-only pending same-drive return and renewed group admission.",
    ("13+21", "P9s"): "Plan-only pending same-drive return and renewed group admission.",
    ("13+21", "P10"): "Plan-only pending same-drive return and renewed group admission.",
    ("13+21", "W0a"): "Historical experimental image only.",
    ("14", "PV5"): "Input assignment conflict. Preserve the refusal.",
    ("15", "T12"): "First FAIL remains. No retry to infer activation or setting effect.",
    ("15", "T13"): "Stage 08 bars repeating the earlier collision write. Preserve raw 0/0.",
    ("17", "S3"): "Requires the post-change endpoint and saved settings. D1 alone cannot prove persistence.",
    ("18", "R0"): "The withdrawn commissioning image and drive 4 return require new evidence.",
    ("18", "PR"): "Historical baseline repair cannot replace the original member snapshots.",
    ("18", "H1"): "Drive 4 return needs independent evidence. A deliberate host stall cannot pass qualification.",
    ("18", "H2"): "No independent stop owner survives a killed harness on this fixture.",
    ("18", "W3"): "Controller reset needs separate admission after the three-drive interlock.",
    **{("18", k): "Moving reset or flash would lose the binding and independent stop. See stage 10."
       for k in ("W1", "W2", "G1", "G2")},
    **{("18", k): "Hands-on cable pull deferred. No controlled link break on this fixture."
       for k in ("L1", "L2", "L3", "L4", "U1")},
    ("19", "broadcast"): "Broadcast remains NO-GO. Responder and per-drive stop are unproved.",
}


def case_inventory(profiles):
    rows = {}

    def add(key, profile, case, source, owner, reason=None, **fields):
        if key in rows:
            raise ValueError(f"duplicate case inventory ID {key}")
        if key in rehearsal.ROUTES:
            route = rehearsal.ROUTES[key]
            if (route.profile, route.case) != (profile, case) or reason:
                raise ValueError(f"inconsistent route and case for {key}")
            state = "synthetic route"
        elif key == rehearsal.hil_soak.CAMPAIGN:
            state = "segmented synthetic workload"
            fields["segments"] = rehearsal.hil_soak.SEGMENTS
        elif key == rehearsal.H9:
            if not set(rehearsal.H9_CHOICES) <= rehearsal.ROUTES.keys():
                raise ValueError("missing mandatory H9 choice")
            state = "segmented synthetic trial"
            fields["segments"] = rehearsal.H9_CHOICES
        elif reason:
            state = "source refusal"
        else:
            raise ValueError(f"{key}: missing mandatory route or reviewed refusal")
        rows[key] = dict(profile=profile, case=case, source=source, runner=owner, state=state,
                         reason=reason, **fields)

    for wired, script, registry in WIRED_REGISTRIES:
        filename = f"{script}.py"
        cases = registries(filename, registry)[registry]
        extra = {"04": ("H01", "H02", "H04", "H05", "H06", "H08", "H09"), "11": ("L5b", "S5", "L9"),
                 "12": ("H10",), "13+21": ("P4", "P6", "P7"), "15": ("start-speed",),
                 "19": ("broadcast",)}.get(wired, ())
        for case in dict.fromkeys((*cases, *extra)):
            reason = REFUSALS.get((wired, case))
            if wired == "04" and case in cases:
                # FOLDER_SCENARIOS holds CLI selectors, not wired 04 case IDs.
                continue
            if wired in ("14", "15", "16") and not reason:
                module = {"14": rehearsal.scenarios.bench_velocity, "15": rehearsal.scenarios.bench_tuning,
                          "16": rehearsal.scenarios.bench_alarms}[wired]
                spec = module.CASES.get(case, {})
                reason = spec.get("reason")
                if spec.get("kind") == "in-f1":
                    reason = "Part of F1 only. No independent trial."
            if case == "start-speed":
                script, filename = "bench_records", "bench_records.py"
            add(f"ESS/wb{wired}/{case}", "ESS", case, f"scripts/{filename}", script, reason)
    for case in ("B08", "B08v"):
        add(f"ESS/wb01/{case}", "ESS", case, "docs/reports/2026-12-20_ess_01.md", "bench_multi",
            REFUSALS["01", case])
    for case in ("S04", "S05", "S06", "S07", "S08", "S10", "S12"):
        add(f"ESS/wb03/{case}", "ESS", case, "scripts/bench_scenarios.py", "bench_scenarios")
    for case in ("M01", "M05", "F01", "F02", "F04"):
        add(f"ESS/wb05/{case}", "ESS", case, "scripts/bench_scenarios.py", "bench_scenarios")
    add("ESS/15/active-pair", "ESS", "active-pair", "docs/ess_pair_writes.md#stage-12-offline-plan-for-g2",
        "bench_probe", member=1)
    # Keep required comparisons independent of the dispatcher under review.
    add("ESS/wb01/B05", "ESS", "B05", "scripts/bench_motion.py", "bench_motion", member=1)
    for phase in ("forward", "stop-normal", "stop-fast"):
        for form in ("relative", "absolute"):
            for direction in ("positive", "negative"):
                add(f"ESS/02/{phase}/{form}-{direction}", "ESS", phase,
                    "scripts/bench_motion.py", "bench_motion", member=1)
    for key, route in rehearsal.VARIANTS.items():
        parent = key.rsplit("/", 1)[0]
        add(key, route.profile, route.case, rows[parent]["source"], rows[parent]["runner"], variant_of=parent)
    for key, reason in rehearsal.VARIANT_REFUSALS.items():
        parent = key.rsplit("/", 1)[0]
        source = rows[parent]
        add(key, source["profile"], source["case"], source["source"], source["runner"], reason, variant_of=parent)
    for key in rehearsal.hil_soak.CONTROLS:
        add(key, "ESS", rehearsal.ROUTES[key].case, "scripts/bench_soak_wired.py", "bench_soak_wired",
            workload_credit=False)
    for case in ("smoke", "K1", "K2/standard", "K2/extended"):
        owner = "bench_stress" if case.startswith("K2") else "bench_soak_wired"
        add(f"ESS/workload/{case}", "ESS", case, "docs/prompts/ess_driver/12_qualification.md#workloads", owner)
    for address in (1, 2, 4):
        add(f"ESS/B01/{address}", "ESS", "B01", "docs/archive/prompts/ess_driver/01_coverage.md",
            "bench_probe", member=address)
        add(f"ESS/standstill/{address}", "ESS", "standstill", "docs/prompts/ess_driver/COMMON.md#gates-and-live-work",
            "bench_probe", member=address)
        add(f"ESS/stop-check/{address}", "ESS", "stop-check", "docs/prompts/ess_driver/COMMON.md#gates-and-live-work",
            "bench_probe", member=address)
    for profile in ("LC57BK", "TL57"):
        for branch, spec in profiles[profile].items():
            for case in spec["cases"]:
                key = f"{profile}/{branch}/{case}"
                add(key, profile, case, spec["source"], "bench_probe", PROFILE_REFUSALS.get(key))
    if missing := rehearsal.ROUTES.keys() - rows.keys():
        raise ValueError(f"routes missing from the case inventory: {sorted(missing)}")
    return rows


def reviewed_cases(document):
    table, sep, index = document.split("## Case crosswalk\n", 1)[1].partition("### Regression index\n")
    pattern = r"^\| ([^|\n]+?) \| ([^|\n]+?) \| ([^|\n]+?) \|$"
    rows = re.findall(pattern, table, re.M)[2:]
    controls = re.findall(pattern, index.split("\n##", 1)[0], re.M)[2:]
    expected = "01 02 03 04 05 06 07 08 09 10 11 13/14 15 16 17 18 LC57BK TL57".split()
    if not sep or len(controls) != 22 or [name.split()[0] for name, _, _ in rows] != expected:
        raise ValueError("unrecognized or incomplete stage 19 case crosswalk")
    return dict(cases=[dict(cases=name, evidence=evidence, gates=gates) for name, evidence, gates in rows],
                controls=[dict(requirement=name, implementation=owner, tests=tests) for name, owner, tests in controls])


def earlier_wired(cases):
    """Keep archived procedures distinct from the current commands that cover parts of them."""
    links = {
        "01/B01": "B01/1 B01/2 B01/4", "01/B02": "wb04/H06", "01/B03": "wb04/H09",
        "01/B04": "stop-check/1 stop-check/2 stop-check/4",
        "01/B07": "02/forward/relative-positive 02/stop-normal/relative-positive 02/stop-fast/relative-positive",
        "01/B09": "wb04/H01", "01/B10": "wb04/H02",
        "01/B12": "B01/1 wb04/H06 wb04/H01", "02/W08": "wb04/H02", "02/W09": "wb04/H06",
        "03/S02": "wb15/start-speed", "03/S13": "wb03/S07", "04/H03": "wb04/H01 wb04/H02",
        "05/M02": "wb05/M01", "05/M03": "wb05/M01", "05/M04": "wb05/M01",
        "05/F03": "wb05/F02", "05/F05": "wb05/F02/member-2-filter-2 wb05/F02/member-4-filter-2",
        "11/L8": "wb12/L8", "19/E1": "wb09/E1S", "20/K1": "workload/K1",
        "20/K2": "workload/K2/standard workload/K2/extended", "20/M3": "workload/smoke",
        "21/PV4": "wb14/PV4", "21/PV3n": "wb14/PV3n",
    }
    controls = {
        "01/B06": "Connected setter refusals in connected_setters_app.",
        "01/B11": "Equal archive and assigned-input restrictions in motion_profile_app.",
        **{f"02/W0{i}": "Board declaration and assignment controls in fixture_wiring_app."
           for i in range(1, 8)},
        **{f"03/{case}": "Local qualification and refusal controls in connected_setters_app."
           for case in ("S01", "S03", "S09", "S11", "S11b")},
        **{f"04/L{i}": "Shared output interlock in bench_records and bench_scenarios." for i in range(1, 8)},
        "04/H07": "Negative integrity check in bench_records.",
        "05/N01": "Admission refusals in bench_scenarios and io_qualification_app.",
        "06/O10": "Unknown custom output 10. No generic output override.",
        "06/O11": "Unknown custom output 11. No generic output override.",
        "12/D0": "Dead-man prerequisite for switch trials. A simulated hold gives no physical credit.",
        "12/H11": "Method 18 needs independent reversal and switch evidence.",
        **{f"18/{case}": "Separate host fault control. No stress comparison credit for stalls or saturation."
           for case in ("S1", "S2", "Q1")},
        **{f"19/B{i}": REFUSALS["19", "broadcast"] for i in range(1, 6)},
        "19/K1": "Bias and DIP changes deferred. Separate from soak K1.",
        "20/M1": "Stage 01 per-image expected sets and strict companion joins.",
        "20/M2": "Unsupported rows in the stage 01 per-image matrices.",
    }
    result = {}
    directory = ROOT / "docs/archive/prompts/ess_wired_bench"
    for path in sorted(directory.glob("[0-9][0-9]_*.md")):
        wired = path.name[:2]
        for line in path.read_text(encoding="utf-8").splitlines():
            match = re.match(r"^\| `?([A-Z]+-?\d+[A-Za-z]?)\b", line)
            if not match:
                continue
            case = match[1]
            key = f"{wired}/{case}"
            if key in result:
                raise ValueError(f"duplicate earlier wired case {key}")
            direct = "wb13+21/" + case if wired in ("13", "21") else "wb" + key
            targets = [] if key in controls else ["ESS/" + target for target in links.get(key, direct).split()]
            if missing := set(targets) - cases.keys():
                raise ValueError(f"{key}: missing wired route or refusal {sorted(missing)}")
            result[key] = dict(source=path.relative_to(ROOT).as_posix(), row=line, related_cases=targets,
                               control=controls.get(key), historical_credit=False)
    if len(result) != 266 or (links.keys() | controls.keys()) - result.keys():
        raise ValueError("earlier wired case inventory changed")
    return result


def plan():
    errors = check(ESS)
    if errors:
        raise ValueError("\n".join(errors))
    sequence = json.loads((ESS / "SEQUENCE.json").read_text(encoding="utf-8"))["prompts"]
    status = (ESS / "README.md").read_text(encoding="utf-8").split("## Status\n")[1].split("\n## ")[0]
    states = {int(i): state.strip() for i, state in re.findall(r"^\| (\d+) \| ([^|]+)\|", status, re.M)}
    stages = []
    for entry in sequence:
        folder = ESS
        if entry.get("archived") and not entry.get("case_spec"):
            folder = ROOT / "docs/archive/prompts/ess_driver"
        stages.append({"id": entry["id"], "state": states[entry["id"]], "title": entry["title"],
                       "source": (folder / entry["file"]).relative_to(ROOT).as_posix(),
                       "gate": entry["gate"], "depends_on": entry["depends_on"],
                       "role": "reference" if entry.get("archived") else entry["phase"]})
    scenarios = registries("bench_scenarios.py", "SCENARIOS", "FOLDER_SCENARIOS", "FOLDER_RUNNERS")
    if set(scenarios["FOLDER_SCENARIOS"]) != set(scenarios["FOLDER_RUNNERS"]):
        raise ValueError("bench_scenarios.py: scenario names and folder handlers disagree")
    k1 = registries("bench_soak_wired.py", "CASES")["CASES"]
    mixes = registries("bench_stress.py", "MIXES")["MIXES"]
    k2 = ["standard", "extended"]
    if len(k1) != 14 or not set(k2).issubset(mixes):
        raise ValueError("workload inventory differs from the stage 12 comparison")
    lc, tl = "lichuan_lc57bk_rs485", "lichuan_tl57_rs485"
    qualification = "12_qualification_and_release.md"
    comparison = {}
    for mix, count, seed, completed, peer_reads in (("standard", 5, 5001, 504, 1295),
                                                     ("extended", 12, 5002, 526, 1117)):
        args = SimpleNamespace(only=None, skip=("home",), mix=mix)
        planned = bench_stress.workload_plan(args, [1, 2, 4])
        if planned["problems"] or len(planned["cases"]) != count:
            raise ValueError(f"{mix} workload differs from the stage 12 comparison")
        comparison[mix] = dict(cases=planned["cases"], weights=planned["weights"],
                               exclusions=planned["excluded"], historical_seed=seed,
                               historical_completed=completed, historical_peer_reads=peer_reads)
    crosswalk = ROOT / rehearsal.CROSSWALK
    crosswalk_text = crosswalk.read_text(encoding="utf-8")
    for heading in ("## Case crosswalk", "## Inputs for stage 20", "## Independent review"):
        if heading not in crosswalk_text.splitlines():
            raise ValueError(f"{rehearsal.CROSSWALK}: missing {heading}")
    inputs = crosswalk_text.split("## Inputs for stage 20\n", 1)[1].split("\n## ", 1)[0]
    required_checks = dict(re.findall(r"^\| ([^|\n]+?) \| ([^|\n]+?) \|$", inputs, re.M)[2:])
    if [name.split()[0].rstrip(",") for name in required_checks] != ["L1", "S4", "P4/P6/P7", "Returns", "Lichuan"]:
        raise ValueError("unrecognized or incomplete stage 19 admission table")
    inventory = {
        "execution_enabled": False,
        "purpose": "Offline inventory and rehearsal. Separate fixture selection and review required.",
        "pending_software": [i for i in SOFTWARE if states[i] != "Complete"],
        "blocked_references": [s["id"] for s in stages if s["role"] == "reference" and s["state"] == "Blocked"],
        "stages": stages,
        "reviewed_crosswalk": rehearsal.CROSSWALK + "#inputs-for-stage-20",
        "crosswalk": reviewed_cases(crosswalk_text),
        "admission_checks": required_checks,
        "rehearsal_routes": {key: vars(route) for key, route in rehearsal.ROUTES.items()},
        "fixture_holds": hil_fixture.HOLDS,
        "profiles": {
            "ESS": {
                "historical_evidence": {name: historical_evidence(name) for name in ("arduino", "idf")},
                "scenario_names": scenarios["SCENARIOS"],
                "pairs": registries("bench_pairs.py", "CASES")["CASES"],
                "multi": registries("bench_multi.py", "CASES")["CASES"],
                "smoke": {"cases": 1, "workload_credit": False},
                "K1": {"cases": k1, "minimum_active_seconds": 28800},
                "K2": {"mixes": k2, "comparison": comparison, "seconds_each": 3600, "cross_reads": True,
                       "wiring": "declared", "addresses": [1, 2, 4]},
                "historical_relay_upper_bounds": {
                    "source": "docs/reports/2026-11-26_wired_bench_20_soak_regression_closeout.md#relay-operations",
                    "image_H": {"relay1": 120, "relay2": 474},
                    "image_I": {"relay1": 120, "relay2": 500},
                },
                "exclusions": "Retain stage 12 refusals, G3 exclusions and all unproved stop and return paths.",
            },
            "LC57BK": {
                "12A": profile_cases(lc, "12a_first_contact.md", r"^\| (Q\d+) ", [f"Q{i}" for i in range(1, 13)]),
                "12B": profile_cases(lc, qualification, r"^(\d+)\. ", list("123456")),
            },
            "TL57": {"12": profile_cases(tl, qualification, r"^(\d+)\. ", list("3456"))},
        },
    }
    inventory["cases"] = case_inventory(inventory["profiles"])
    inventory["earlier_wired"] = earlier_wired(inventory["cases"])
    return inventory


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False,
                                     epilog="Rehearsal exits 0 on pass, 1 on preparation refusal, "
                                            "or 2 on campaign failure. Only --run-fixture can access hardware.")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--plan", action="store_true", help="validate and print the offline JSON inventory")
    mode.add_argument("--list", action="store_true", help="print case IDs, runners and reasons for exclusion")
    mode.add_argument("--check", action="store_true", help="validate source documents and component registries")
    mode.add_argument("--prepare", type=Path, metavar="SELECTION", help="freeze an explicit synthetic campaign")
    mode.add_argument("--describe", type=Path, metavar="PLAN", help="verify and display ordered steps, criteria and exclusions")
    mode.add_argument("--rehearse", type=Path, metavar="PLAN", help="execute a frozen campaign on synthetic byte tapes")
    mode.add_argument("--stage-candidate", type=Path, metavar="INPUTS", help="record verified software inputs")
    mode.add_argument("--check-candidate", type=Path, metavar="RECORD", help="recheck all recorded software inputs")
    mode.add_argument("--prepare-fixture", type=Path, metavar="REQUEST", help="check an operator selection offline")
    mode.add_argument("--run-fixture", type=Path, metavar="PLAN", help="LIVE, requires separate stage 12 admission")
    parser.add_argument("--reviewed-sha256", help="approved plan digest, required only with --run-fixture")
    parser.add_argument("--out", type=Path, help="new file for --prepare or new directory for replay or staging")
    args = parser.parse_args(argv)
    if bool(args.out) != bool(args.prepare or args.rehearse or args.stage_candidate or args.prepare_fixture or args.run_fixture):
        parser.error("--out is required only for preparation, staging or execution")
    if bool(args.reviewed_sha256) != bool(args.run_fixture):
        parser.error("--reviewed-sha256 is required only for --run-fixture")
    try:
        inventory = plan()
        if args.prepare_fixture:
            prepared = hil_fixture.prepare(rehearsal.read_json(args.prepare_fixture), inventory)
            rehearsal.write_new(rehearsal.synthetic_output(args.out), prepared)
            print("Fixture plan prepared offline", prepared["plan_sha256"])
            return 0
        if args.run_fixture:
            return hil_fixture.execute(rehearsal.read_json(args.run_fixture), args.out, inventory, args.reviewed_sha256)
        if args.stage_candidate:
            hil_candidate.stage(args.stage_candidate, args.out, inventory)
            return 0
        if args.check_candidate:
            hil_candidate.verify(args.check_candidate, inventory)
            print("Candidate software inputs verified. Physical admission remains closed.")
            return 0
        if args.describe:
            rehearsal.describe(rehearsal.read_json(args.describe), inventory)
            return 0
        if args.prepare:
            rehearsal.write_new(rehearsal.synthetic_output(args.out),
                                rehearsal.prepare(rehearsal.read_json(args.prepare), inventory))
            return 0
        if args.rehearse:
            return rehearsal.execute(rehearsal.read_json(args.rehearse), args.out, inventory)
    except (OSError, EOFError, ValueError, SyntaxError, KeyError, TypeError, csv.Error,
            BenchError, subprocess.CalledProcessError) as exc:
        print(f"Invalid offline plan: {exc}", file=sys.stderr)
        return 1
    if args.list:
        for key, info in sorted(inventory["cases"].items()):
            print(key, info["runner"], info["state"], info["reason"] or "", sep="\t")
    elif args.plan:
        print(json.dumps(inventory, indent=2))
    else:
        print("Offline inventory verified. Hardware execution disabled.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
