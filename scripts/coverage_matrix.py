#!/usr/bin/env python3
"""Offline coverage matrix of the ESS operation inventory.

Use --strict with an independent plan, case map and observations for one
image. Without --strict, display the legacy wired bench 20 map, including
operation defaults. See docs/ess_api_cli_coverage.md for the JSON formats.
"""
import argparse
import csv
from datetime import date
from hashlib import sha256
import json
from pathlib import Path
import re
import sys

import generate_ess_registers as catalogue
from _bench_evidence import invalid_constant, unique_object

ROOT = Path(__file__).resolve().parents[1]
INVENTORY = ROOT / "docs/reference/ess_rs_operations.json"
VERDICTS = ("PASS", "FAIL", "NOT_RUN", "BLOCKED", "REFUSED", "INDETERMINATE")
LEVELS = ("local", "sent", "acknowledged", "read back", "drive-reported",
          "controller-timestamped", "independently observed")
COLUMNS = ("id", "key", "historical", "case", "gate", "drives", "fixture", "level", "verdict", "reason")
TRIAL_COLUMNS = ("variant", "step", "trial", "date", "firmware", "image", "record")


def load(path):
    """Reject duplicate keys before a later value can hide an earlier trial."""
    return json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique_object, parse_constant=invalid_constant)


def historical(operation):
    """Latest dated report among the operation's hardware evidence, or None."""
    evidence = operation.get("hardware", {}).get("evidence", [])
    return max((path for path in evidence if "/reports/" in path), default=None)


def keys(operation):
    found = [("field", r) for r in operation.get("records", [])]
    found += [("index", c) for c in operation.get("choices", [])]
    found += [("route", c) for c in operation.get("cli_commands", [])]
    return found or [("operation", operation["id"])]


def rows(inventory, cases=None):
    """Display historical defaults. These rows cannot establish strict coverage."""
    cases = cases or {}
    out = []
    for operation in inventory["operations"]:
        report = historical(operation)
        for kind, key in keys(operation):
            entry = cases.get(operation["id"], {})
            override = cases.get(f"{operation['id']}:{key}", {})
            if "exclusion" in override or ("exclusion" in entry and "case" in override):
                entry = override
            else:
                entry = dict(entry, **override)
            row = dict(id=operation["id"], key=f"{kind} {key}", implementation=operation["implementation"],
                       inventory=operation["hardware"]["state"], historical=report,
                       case=entry.get("case"), gate=entry.get("gate"), drives=entry.get("drives"),
                       fixture=entry.get("fixture"), level=entry.get("level"),
                       verdict=entry.get("verdict", "NOT_RUN"), exclusion=entry.get("exclusion"),
                       reason=entry.get("reason") or entry.get("exclusion") or operation.get("reason"))
            if row["implementation"] == "UNSUPPORTED":
                row["level"] = "sent"  # Historical refusal label, no hardware-effect credit.
            out.append(row)
    return out


def fields(obj, required, label, optional=()):
    if not isinstance(obj, dict):
        raise ValueError(f"{label}: expected an object")
    missing = set(required) - obj.keys()
    extra = obj.keys() - set(required) - set(optional)
    if missing or extra:
        raise ValueError(f"{label}: missing {sorted(missing)}, unknown {sorted(extra)}")


def nonempty(value):
    return isinstance(value, str) and bool(value.strip())


def crosswalk(inventory):
    """The reviewed keys are independent of any image plan or result file."""
    if "coverage_crosswalk" not in inventory:
        if "register_ledger" in inventory:
            raise ValueError("missing ESS coverage crosswalk")
        return {}
    path = (ROOT / inventory["coverage_crosswalk"]).resolve()
    if not path.is_relative_to(ROOT):
        raise ValueError("nonlocal crosswalk")
    reviewed = {}
    checked = set()
    with path.open(encoding="utf-8", newline="") as stream:
        reader = csv.DictReader(stream)
        if not reader.fieldnames or len(set(reader.fieldnames)) != len(reader.fieldnames):
            raise ValueError("missing or duplicate crosswalk columns")
        for entry in reader:
            fields(entry, ("variant", "pages", "api", "route", "native", "software",
                           "owner", "disposition", "requirement"), "crosswalk")
            key = entry["variant"]
            if (not all(map(nonempty, entry.values())) or key in reviewed or
                    entry["software"] not in ("IMPLEMENTED", "PARTIAL", "UNRESOLVED", "UNSUPPORTED") or
                    entry["disposition"] not in ("runnable", "harness", "API", "external", "consumer") or
                    not re.fullmatch(r"0[2-9]|1[0-2]|FieldCore|MachineCore", entry["owner"])):
                raise ValueError(f"{key}: invalid or duplicate crosswalk row")
            if entry["native"] not in checked:
                check = (ROOT / "test" / entry["native"]).resolve()
                if not check.is_relative_to(ROOT / "test") or not check.is_file():
                    raise ValueError(f"{key}: missing native check")
                checked.add(entry["native"])
            reviewed[key] = entry
    if not reviewed:
        raise ValueError("empty crosswalk")
    if "register_ledger" in inventory:
        check_inventory_keys(inventory, reviewed)
    return reviewed


def check_inventory_keys(inventory, reviewed):
    """Include host routes and catalogue entries outside producing operations."""
    if inventory["register_ledger"] != catalogue.LEDGER.relative_to(ROOT).as_posix():
        raise ValueError("unexpected register ledger")
    ledger = load(catalogue.LEDGER)
    base = {op["id"] + ":" + key for op in inventory["operations"] for _, key in keys(op)}
    missing = base - reviewed.keys()
    if missing:
        raise ValueError(f"missing inventory keys in crosswalk: {sorted(missing)}")
    covered = set()
    hosts = {}
    for key, row in reviewed.items():
        parent, marker, suffix = key.partition("#")
        if parent not in base or (marker and not nonempty(suffix)):
            raise ValueError(f"unknown crosswalk variant {key}")
        covered.add(suffix if marker else parent.split(":", 1)[1])
        if suffix.startswith("host-"):
            name = suffix[5:]
            if name in hosts:
                raise ValueError(f"duplicate host route {name}")
            hosts[name] = row["route"]
    routes = {item["wire_command"]: item["route"] for item in inventory["host_routes"]}
    if hosts != routes or len(routes) != len(inventory["host_routes"]):
        raise ValueError("host routes differ from coverage crosswalk")
    required = {r["name"] for r in catalogue.expand(ledger)}
    required.update(group["name"] + "." + choice["name"]
                    for group in ledger["enums"] for choice in group["values"])
    if required - covered:
        raise ValueError(f"missing catalogue entries in crosswalk: {sorted(required - covered)}")


def check_trial(trial, observation, reference, row, records):
    """Match one independently listed observation to its plan and case record."""
    fields(reference, ("date", "record"), trial)
    fields(observation, ("keys", "case", "step", "drive", "firmware", "image", "level",
                         "date", "record", "verdict"), trial, ("reason",))
    for field in ("case", "step", "firmware", "image", "level"):
        if observation[field] != row[field]:
            raise ValueError(f"{trial}: {field} differs from plan for {row['variant']}")
    if type(observation["drive"]) is not int or observation["drive"] != row["drives"][0]:
        raise ValueError(f"{trial}: drive differs from plan for {row['variant']}")
    if any(not nonempty(value) or observation[key] != value for key, value in reference.items()):
        raise ValueError(f"{trial}: missing or mismatched date or record")
    if date.fromisoformat(reference["date"]).isoformat() != reference["date"]:
        raise ValueError(f"{trial}: date must be YYYY-MM-DD")
    filename, _, fragment = reference["record"].partition("#")
    record = Path(filename)
    path = (ROOT / record).resolve()
    if record.is_absolute() or not path.is_relative_to(ROOT) or not path.is_file():
        raise ValueError(f"{trial}: missing or nonlocal record {record}")
    if "software" in row:
        # ESS reports retain a keyed extract of each reviewed observation.
        if path.suffix != ".json" or fragment != trial:
            raise ValueError(f"{trial}: expected a JSON record keyed by trial")
        if path not in records:
            records[path] = load(path)
            if not isinstance(records[path], dict):
                raise ValueError(f"{trial}: expected an object of cited records")
        cited = records[path].get(trial)
        fields(cited, ("source", "observed", "result"), trial)
        if (not nonempty(cited["source"]) or not nonempty(cited["observed"]) or
                cited["result"] != {k: v for k, v in observation.items() if k != "record"}):
            raise ValueError(f"{trial}: cited record differs from observation")
    verdict = observation["verdict"]
    if verdict not in VERDICTS or verdict == "NOT_RUN":
        raise ValueError(f"{trial}: invalid observation verdict {verdict!r}")
    if (verdict != "PASS" or "reason" in observation) and not nonempty(observation.get("reason")):
        raise ValueError(f"{trial}: missing reason")
    if verdict == "REFUSED" and row["level"] != "local":
        raise ValueError(f"{trial}: a refusal establishes only a local guard")
    return dict(row, **reference, trial=trial, verdict=verdict, reason=observation.get("reason"))


def record_digest(path):
    """Pin the reviewed extract, including its source and observations, across checkouts."""
    return sha256(path.read_text(encoding="utf-8").encode("utf-8")).hexdigest()


def strict_rows(inventory, cases, expected, companion):
    """Join the frozen inventory and plan to explicit trials, with no inherited results."""
    fields(expected, ("image", "fixture", "variants"), "expected")
    fields(cases, ("image", "variants"), "cases", ("record_files",))
    if not nonempty(expected["image"]) or expected["image"] != cases["image"]:
        raise ValueError("missing or mismatched target image")
    if not nonempty(expected["fixture"]):
        raise ValueError("missing fixture")
    base = {}
    for row in rows(inventory):
        key = row["id"] + ":" + row["key"].split(" ", 1)[1]
        if key in base:
            raise ValueError(f"duplicate inventory key {key}")
        base[key] = row
    plans = expected["variants"]
    if not base or not isinstance(plans, dict) or not isinstance(companion, dict):
        raise ValueError("need a nonempty inventory, expected variants and companion object")
    reviewed = crosswalk(inventory)
    if reviewed:
        fields(plans, reviewed, "expected variants")
        if not re.fullmatch("[0-9a-fA-F]{64}", expected["image"]):
            raise ValueError("expected image SHA-256")
    missing = base.keys() - plans.keys()
    if missing:
        raise ValueError(f"missing inventory keys in expected variants: {sorted(missing)}")
    fields(cases["variants"], plans, "case map")
    result = []
    uses = {}
    records = {}
    scopes = {}
    for key, plan in plans.items():
        parent, marker, suffix = key.partition("#")
        if parent not in base or (marker and not nonempty(suffix)):
            raise ValueError(f"unknown variant {key}")
        fields(plan, ("drive", "firmware", "level", "gate"), key, ("case", "step", "exclusion"))
        if (type(plan["drive"]) is not int or not 1 <= plan["drive"] <= 247 or
                not nonempty(plan["firmware"]) or plan["level"] not in LEVELS or
                plan["gate"] not in ("G0", "G1", "G2", "G3")):
            raise ValueError(f"{key}: invalid drive, firmware, level or gate")
        # Address copies are the same observation when pointed back at the
        # original drive. Different steps of a procedure keep their own suffix.
        scope = (re.sub(r"[#-]d[0-9]+$", "", key), plan["drive"], plan["level"])
        if scope in scopes:
            raise ValueError(f"{key}: duplicate observation for {scopes[scope]}")
        scopes[scope] = key
        address = re.search(r"[#-]d([0-9]+)$", key)
        if address and int(address[1]) != plan["drive"]:
            raise ValueError(f"{key}: drive differs from address suffix")
        if (suffix.startswith("host-") or suffix in ("decode", "AuxiliaryCommand.INVALID")) and plan["level"] != "local":
            raise ValueError(f"{key}: local evidence only")
        if suffix.startswith("B08-staged") and plan.get("case") == "B08v":
            raise ValueError(f"{key}: verified-equal starts do not test staging")
        row = dict(base[parent], variant=key, image=expected["image"], fixture=expected["fixture"],
                   drives=[plan["drive"]], firmware=plan["firmware"], level=plan["level"],
                   gate=plan["gate"], step=plan.get("step"), reason=None)
        if reviewed:
            row["software"] = reviewed[key]["software"]
            row["owner"] = reviewed[key]["owner"]
        entry = cases["variants"][key]
        if "exclusion" in plan:
            fields(entry, ("exclusion",), key)
            if ("case" in plan or "step" in plan or not nonempty(plan["exclusion"]) or
                    plan["exclusion"] != entry["exclusion"]):
                raise ValueError(f"{key}: conflicting, empty or stale exclusion")
            result.append(dict(row, exclusion=entry["exclusion"], reason=entry["exclusion"]))
            continue
        fields(entry, ("case",), key, ("trials",))
        if not nonempty(plan.get("case")) or plan["case"] != entry["case"] or not nonempty(row["step"]):
            raise ValueError(f"{key}: missing or mismatched case or step")
        row["case"] = entry["case"]
        if "trials" not in entry:
            result.append(row)  # Planned, NOT_RUN.
            continue
        trials = entry["trials"]
        if not isinstance(trials, dict) or not trials:
            raise ValueError(f"{key}: trials must be a nonempty object")
        for trial, reference in trials.items():
            if not nonempty(trial) or trial not in companion:
                raise ValueError(f"{key}: missing observation {trial!r}")
            uses.setdefault(trial, set()).add(key)
            result.append(check_trial(trial, companion[trial], reference, row, records))
    fields(companion, uses, "companion")
    for trial, variants in uses.items():
        listed = companion[trial]["keys"]
        if (not isinstance(listed, list) or not all(nonempty(key) for key in listed) or
                len(listed) != len(variants) or set(listed) != variants):
            raise ValueError(f"{trial}: companion keys differ from case map or contain duplicates")
    if records or "record_files" in cases:
        # A dropped trial or altered extract must not silently erase a failure.
        files = {path.relative_to(ROOT).as_posix(): record_digest(path) for path in records}
        if cases.get("record_files") != files:
            raise ValueError("missing, stale or changed cited record file")
        for path, entries in records.items():
            name = path.relative_to(ROOT).as_posix()
            cited = {trial for trial, obs in companion.items() if obs["record"].partition("#")[0] == name}
            fields(entries, cited, name)
    errors = problems(result, strict=True)
    if errors:
        raise ValueError("\n".join(errors))
    return result


def problems(matrix, strict=False):
    """Check disposition rules. Strict rows require the independent input checks above."""
    if strict and (not matrix or any("variant" not in row for row in matrix)):
        return ["strict coverage requires an explicit case map, expected variants and companion"]
    found = []
    for row in matrix:
        name = row.get("variant") or f"{row['id']} {row['key']}"
        if row["verdict"] not in VERDICTS:
            found.append(f"{name}: unknown verdict {row['verdict']}")
        if row["gate"] == "G3" and row["verdict"] == "PASS":
            found.append(f"{name}: a G3 row cannot get a final-image PASS")
        software = row.get("software", row["implementation"])
        if ((row["implementation"] in ("UNSUPPORTED", "NOT_IMPLEMENTED") or
             software in ("UNSUPPORTED", "UNRESOLVED")) and
                row["verdict"] not in ("REFUSED", "NOT_RUN", "FAIL")):
            found.append(f"{name}: {software} gets a refusal check only, no hardware-effect credit")
        if "variant" not in row and row["implementation"] != "UNSUPPORTED" and row["verdict"] == "REFUSED":
            found.append(f"{name}: REFUSED is the UNSUPPORTED refusal check only")
        if row["verdict"] != "NOT_RUN" and not row["case"]:
            found.append(f"{name}: verdict without a final-image case")
        if row["exclusion"] and row["case"]:
            found.append(f"{name}: case conflicts with exclusion")
        if strict and not (row["case"] or row["exclusion"]):
            found.append(f"{name}: missing case or exclusion")
        if strict and row["gate"] == "G0" and row["level"] != "local":
            found.append(f"{name}: G0 cannot observe a hardware effect")
    return found


def rollup(inventory_state, verdicts):
    """Keep known failures. Only unanimous passes or refusals earn that verdict."""
    verdicts = list(verdicts)
    if inventory_state == "FAIL" or "FAIL" in verdicts:
        return "FAIL"
    if verdicts and all(v == "REFUSED" for v in verdicts):
        return "REFUSED"
    if verdicts and all(v == "PASS" for v in verdicts):
        return "PASS" if inventory_state in ("PASS", "NOT_RUN") else inventory_state
    if "INDETERMINATE" in verdicts:
        return "INDETERMINATE"
    if "BLOCKED" in verdicts:
        return "BLOCKED"
    if verdicts and (inventory_state == "PASS" or any(v != "NOT_RUN" for v in verdicts)):
        return "PARTIAL"
    return "NOT_RUN"


def operations(matrix):
    grouped = {}
    for row in matrix:
        verdict = row["verdict"]
        if "variant" in row and verdict == "PASS" and row["level"] in ("local", "sent", "acknowledged"):
            verdict = "PARTIAL"  # A valid ACK can pass its own check without proving an effect.
        # Legacy summaries include inventory history. A strict summary is image-local.
        state = "NOT_RUN" if "variant" in row else row["inventory"]
        grouped.setdefault(row["id"], (state, []))[1].append(verdict)
    return {key: rollup(state, verdicts) for key, (state, verdicts) in grouped.items()}


def markdown(matrix):
    cell = lambda v: "" if v is None else (", ".join(map(str, v)) if isinstance(v, list) else str(v)).replace("|", "\\|")
    columns = COLUMNS + TRIAL_COLUMNS if matrix and "variant" in matrix[0] else COLUMNS
    if matrix and "software" in matrix[0]:
        columns += ("software", "owner")
    lines = ["| " + " | ".join(columns) + " |", "|" + " --- |" * len(columns)]
    lines += ["| " + " | ".join(cell(row.get(c)) for c in columns) + " |" for row in matrix]
    return "\n".join(lines) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--inventory", type=Path, default=INVENTORY)
    parser.add_argument("--cases", type=Path, help="JSON case map")
    parser.add_argument("--expected", type=Path, help="strict mode: frozen image and expected variants")
    parser.add_argument("--companion", type=Path, help="strict mode: JSON observations by trial ID")
    parser.add_argument("--markdown", type=Path, help="write the matrix table here")
    parser.add_argument("--json", type=Path, help="write rows and roll-ups here")
    parser.add_argument("--strict", action="store_true", help="verify the plan, case map and observations together")
    args = parser.parse_args(argv)
    try:
        inventory = load(args.inventory)
        if args.strict:
            if not (args.cases and args.expected and args.companion):
                raise ValueError("--strict requires --cases, --expected and --companion")
            matrix = strict_rows(inventory, load(args.cases), load(args.expected), load(args.companion))
            found = []
        else:
            if args.expected or args.companion:
                raise ValueError("--expected and --companion require --strict")
            cases = load(args.cases) if args.cases else {}
            if not isinstance(cases, dict) or "variants" in cases:
                raise ValueError("use --strict with an image-specific map")
            matrix = rows(inventory, cases)
            found = problems(matrix)
            if cases:
                print("Historical view only. Operation defaults may include unobserved choices.", file=sys.stderr)
    except (OSError, ValueError, TypeError, KeyError, csv.Error) as error:
        print(f"coverage matrix: {error}", file=sys.stderr)
        return 1
    if args.markdown:
        args.markdown.write_text(markdown(matrix), encoding="utf-8")
    summary = operations(matrix)
    if args.json:
        args.json.write_text(json.dumps(dict(rows=matrix, operations=summary, problems=found), indent=1),
                             encoding="utf-8")
    print(f"{len(matrix)} rows, {len(summary)} operations, {len(found)} problems")
    for problem in found:
        print(problem)
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
