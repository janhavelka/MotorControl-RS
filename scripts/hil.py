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

# These are source procedure dispositions. An integration gap is tracked separately
# from a refusal that would remain after a campaign adapter was implemented.
REFUSALS = {
    ("11", "L1"): "Drive 4 word 30 needs independent minimum rpm and activation evidence.",
    ("11", "L5b"): "Function-7 input/start conflict.",
    ("11", "S5"): "Active soft-limit incompatibility.",
    ("11", "L9"): "Plan-only by stage 05.",
    ("11", "S4/mode-1"): "Require three qualifying mode 0 L1 trials from a separate reviewed run.",
    ("12", "H10"): "No proved function-11 trigger, dead-man and independent stop route.",
    ("13+21", "P2"): "Historical only. Absolute PT refuses. Keep P2r as the refusal trial.",
    ("13+21", "P9"): "Plan-only pending same-drive return and renewed group admission.",
    ("13+21", "P9s"): "Plan-only pending same-drive return and renewed group admission.",
    ("13+21", "P10"): "Plan-only pending same-drive return and renewed group admission.",
    ("13+21", "W0a"): "Historical experimental image only.",
    ("14", "PV5"): "Input assignment conflict. Preserve the refusal.",
    ("15", "T12"): "First FAIL remains. No retry to infer activation or setting effect.",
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
        elif reason:
            state = "source refusal"
        else:
            state, reason = "integration gap", "No verified campaign adapter and grader for this case."
        rows[key] = dict(profile=profile, case=case, source=source, runner=owner, state=state,
                         reason=reason, **fields)

    for wired, script, registry in WIRED_REGISTRIES:
        filename = f"{script}.py"
        cases = registries(filename, registry)[registry]
        extra = {"04": ("H01", "H02", "H06", "H09"), "11": ("L5b", "S5", "L9", "S4/mode-1"),
                 "12": ("H10",), "13+21": ("P4", "P6", "P7"), "15": ("start-speed",),
                 "19": ("broadcast",)}.get(wired, ())
        for case in dict.fromkeys((*cases, *extra)):
            reason = REFUSALS.get((wired, case))
            if wired == "04" and case in cases:
                # FOLDER_SCENARIOS holds CLI selectors, not wired 04 case IDs.
                continue
            if wired == "10" and case != "R10":
                reason = "Historical experiment or recovery record. Its experimental image route was withdrawn."
            if wired == "17" and case not in ("S0", "S3"):
                reason = "Requires controlled restart, saved baseline or proved return to the original endpoint."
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
    for key, route in rehearsal.VARIANTS.items():
        parent = key.rsplit("/", 1)[0]
        add(key, route.profile, route.case, rows[parent]["source"], rows[parent]["runner"], variant_of=parent)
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
                reason = "Negative native encoding remains unresolved. Test host rejection only." if case == "Q8" else None
                add(f"{profile}/{branch}/{case}", profile, case, spec["source"], "bench_probe", reason)
    if missing := rehearsal.ROUTES.keys() - rows.keys():
        raise ValueError(f"routes missing from the case inventory: {sorted(missing)}")
    return rows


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
        "purpose": "Offline inventory and synthetic rehearsal. Physical admission remains closed.",
        "pending_software": [i for i in SOFTWARE if states[i] != "Complete"],
        "blocked_references": [s["id"] for s in stages if s["role"] == "reference" and s["state"] == "Blocked"],
        "stages": stages,
        "reviewed_crosswalk": rehearsal.CROSSWALK + "#inputs-for-stage-20",
        "admission_checks": required_checks,
        "rehearsal_routes": {key: vars(route) for key, route in rehearsal.ROUTES.items()},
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
    return inventory


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False,
                                     epilog="Rehearsal exits 0 on pass, 1 on preparation refusal, "
                                            "or 2 on campaign failure. Hardware access is disabled.")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--plan", action="store_true", help="validate and print the offline JSON inventory")
    mode.add_argument("--list", action="store_true", help="print case IDs, runners and reasons for exclusion")
    mode.add_argument("--check", action="store_true", help="validate source documents and component registries")
    mode.add_argument("--prepare", type=Path, metavar="SELECTION", help="freeze an explicit synthetic campaign")
    mode.add_argument("--rehearse", type=Path, metavar="PLAN", help="execute a frozen campaign on synthetic byte tapes")
    parser.add_argument("--out", type=Path, help="new plan file for --prepare or new directory for --rehearse")
    args = parser.parse_args(argv)
    if bool(args.out) != bool(args.prepare or args.rehearse):
        parser.error("--out is required with --prepare or --rehearse only")
    try:
        inventory = plan()
        if args.prepare:
            rehearsal.write_new(args.out, rehearsal.prepare(rehearsal.read_json(args.prepare), inventory))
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
