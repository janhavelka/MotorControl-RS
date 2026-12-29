#!/usr/bin/env python3
"""Plan and rehearse RS qualification offline. Rehearsals use synthetic byte tapes."""

import argparse
import ast
from collections import Counter
import csv
import json
from pathlib import Path
import re
import sys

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
    coverage_matrix.strict_rows(coverage_matrix.load(coverage_matrix.INVENTORY), **inputs)
    return {
        "sources": {key: path.relative_to(ROOT).as_posix() for key, path in files.items()},
        "image": inputs["expected"]["image"],
        "variant_count": len(inputs["expected"]["variants"]),
        "case_ids": sorted({row["case"] for row in inputs["cases"]["variants"].values() if "case" in row}),
        "recorded_verdicts": Counter(row["verdict"] for row in inputs["companion"].values()),
        "failed_trials": {trial: row["case"] for trial, row in inputs["companion"].items()
                          if row["verdict"] == "FAIL"},
        "variants": {variant: {**spec, "mapping": inputs["cases"]["variants"][variant]}
                     for variant, spec in inputs["expected"]["variants"].items()},
    }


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
    return {
        "execution_enabled": False,
        "purpose": "Offline inventory and synthetic rehearsal. Physical admission remains closed.",
        "pending_software": [i for i in SOFTWARE if states[i] != "Complete"],
        "blocked_references": [s["id"] for s in stages if s["role"] == "reference" and s["state"] == "Blocked"],
        "stages": stages,
        "reviewed_crosswalk": "docs/reports/2026-12-28_ess_19.md#inputs-for-stage-20",
        "rehearsal_routes": {key: vars(route) for key, route in rehearsal.ROUTES.items()},
        "profiles": {
            "ESS": {
                "historical_evidence": {name: historical_evidence(name) for name in ("arduino", "idf")},
                "scenario_names": scenarios["SCENARIOS"],
                "pairs": registries("bench_pairs.py", "CASES")["CASES"],
                "multi": registries("bench_multi.py", "CASES")["CASES"],
                "smoke": {"cases": 1, "workload_credit": False},
                "K1": {"cases": k1, "minimum_active_seconds": 28800},
                "K2": {"mixes": k2, "seconds_each": 3600, "cross_reads": True, "skip": ["home"]},
                "exclusions": "Retain stage 12 refusals, G3 exclusions and all unproved stop and return paths.",
            },
            "LC57BK": {
                "12A": profile_cases(lc, "12a_first_contact.md", r"^\| (Q\d+) ", [f"Q{i}" for i in range(1, 13)]),
                "12B": profile_cases(lc, qualification, r"^(\d+)\. ", list("123456")),
            },
            "TL57": {"12": profile_cases(tl, qualification, r"^(\d+)\. ", list("3456"))},
        },
    }


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--plan", action="store_true", help="validate and print the offline JSON inventory")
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
    except (OSError, ValueError, SyntaxError, KeyError, TypeError, csv.Error) as exc:
        print(f"Invalid offline plan: {exc}", file=sys.stderr)
        return 1
    if args.plan:
        print(json.dumps(inventory, indent=2))
    else:
        print("Offline inventory verified. Hardware execution disabled.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
