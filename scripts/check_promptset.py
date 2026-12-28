#!/usr/bin/env python3
"""Structural checks for a sequenced promptset (docs/prompts/<set>/).

Checks SEQUENCE.json against the contract, prompt files and README index
and status tables, including file names, titles, prerequisite links, gates,
the required headings in order, the Verify-and-exit paragraphs, the G0 bench
statement, size bounds and placeholder words. Exit status 1 lists every
problem; nothing is modified.
"""
import argparse
import json
import os
from pathlib import Path
import re
import sys

HEADINGS = ("## Objective and boundaries", "## Read and audit", "### Primary evidence to recheck",
            "## Files and interfaces", "## Implement", "## Bench procedure",
            "## Error cases and negative tests", "## Verify and exit", "## Documentation")
GATES = ("G0", "G1", "G2", "G3")
STATES = ("Pending", "Partial", "Blocked", "Complete")
PLACEHOLDERS = re.compile(r"\b(TODO|TBD|FIXME|XXX)\b")
MIN_BYTES, MAX_BYTES = 2500, 24000
CASE_SPECS = {5, 6, 8, 9, 10, 11}  # Retain paths cited by dated reports.
SOFTWARE = (7, 19, 20, 21)


def check_index(index, status, entry, deps, link, *, wired):
    errors = []
    label = f"{entry['id']:02d}"
    rows = re.findall(rf"^\| \[{label}\]\(([^)]+)\) \|(.*)\|$", index, re.M)
    if len(rows) != 1 or rows[0][0] != link:
        errors.append(f"README.md: expected one index row for {label} linking {link}")
    else:
        cells = [c.strip() for c in rows[0][1].split("|")]
        if cells[-1] != entry.get("gate"):
            errors.append(f"README.md: index gate for {label} is {cells[-1]!r}, expected {entry.get('gate')}")
        # The archived wired set uses descriptions and abbreviates 01 through 19.
        if not wired and cells[0] != entry.get("title"):
            errors.append(f"README.md: index title for {label} differs from SEQUENCE.json")
        allowed = {", ".join(f"{d:02d}" for d in deps) or "none"}
        if wired and deps and deps == list(range(deps[0], deps[-1] + 1)):
            allowed.add(f"{deps[0]:02d}-{deps[-1]:02d}")
        if len(cells) < 3 or cells[1].lower() not in allowed:
            errors.append(f"README.md: index prerequisites for {label} differ from depends_on {deps}")
    statuses = re.findall(rf"^\| {label} \| ([^|\n]*)\|", status, re.M)
    if len(statuses) != 1 or statuses[0].strip() not in STATES:
        errors.append(f"README.md: expected one status row with a known state for {label}")
    return errors


def relative_link(folder, path):
    return Path(os.path.relpath(path, folder)).as_posix()


def prerequisite_link(entry, link):
    """Match the stage number with or without its full title."""
    title = re.escape(entry["title"])
    name = re.escape(link)
    return rf"\[{entry['id']:02d}(?: {title})?\]\({name}\)"


def check_archive(folder, status, label, errors):
    """Keep evidence for skipped prerequisites and the five parked blockers."""
    row = re.search(rf"^\| {label} \| (\w+) \| (.+) \|$", status, re.M)
    allowed = ("Complete", "Blocked") if label in {"04", "05", "06", "08", "11"} else ("Complete",)
    if not row or row[1] not in allowed:
        errors.append(f"README.md: archived {label} must be {' or '.join(allowed)}")
        return
    names = re.findall(r"\]\(\.\./\.\./reports/(\d{4}-\d{2}-\d{2}_ess_" + label + r"\.md)(?:#[\w-]+)?\)", row[2])
    reports = folder.parent.parent / "reports"
    if not any((reports / name).is_file() and (reports / name).stat().st_size for name in names):
        errors.append(f"README.md: archived {label} needs a dated ESS {label} report")


def check(folder: Path) -> list[str]:
    folder = folder.resolve()
    errors = []
    try:
        sequence = json.loads((folder / "SEQUENCE.json").read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        return [f"SEQUENCE.json: {exc}"]
    prompts = sequence.get("prompts") if isinstance(sequence, dict) else None
    if not isinstance(prompts, list) or not prompts:
        return ["SEQUENCE.json: no prompts"]
    if sequence.get("contract") != "COMMON.md" or not (folder / "COMMON.md").is_file():
        errors.append("SEQUENCE.json: the preamble contract must resolve to COMMON.md")
    by_id = {}
    for entry in prompts:
        pid = entry.get("id") if isinstance(entry, dict) else None
        if type(pid) is not int or pid in by_id:
            errors.append(f"SEQUENCE.json: invalid or duplicate id {pid!r}")
            continue
        if not isinstance(entry.get("file"), str) or not re.fullmatch(rf"{pid:02d}_[a-z0-9_]+\.md", entry["file"]):
            errors.append(f"SEQUENCE.json: file name must be {pid:02d}_slug.md")
            continue
        if not isinstance(entry.get("title"), str) or not entry["title"].strip():
            errors.append(f"SEQUENCE.json: missing title for {entry['file']}")
            continue
        by_id[pid] = entry
    # Stage numbers are stable references in reports and the register ledger.
    # AgentCore runs the manifest in list order, even across a numbering change.
    ids = list(by_id)
    if sorted(ids) != list(range(1, len(ids) + 1)):
        errors.append("SEQUENCE.json: ids must be 1..N without gaps")
    ess = sequence.get("set") == "ess_driver"
    archive = folder.parent.parent / "archive/prompts/ess_driver"
    paths = {pid: (archive if ess and p.get("archived") is True and pid not in CASE_SPECS else folder) / p["file"]
             for pid, p in by_id.items()}
    if ess and 12 in by_id:
        active = [pid for pid in ids if not by_id[pid].get("archived")]
        if active != [*SOFTWARE, 12] or ids[-1] != 12:
            errors.append("SEQUENCE.json: expected offline stages 07, 19, 20, 21 then qualification 12")
    readme = folder / "README.md"
    text = readme.read_text(encoding="utf-8") if readme.is_file() else ""
    index, _, status = text.partition("## Status\n")
    status = status.split("\n## ", 1)[0]
    labels = set(re.findall(r"^\| \[(\d+)\]\(", index, re.M))
    labels.update(re.findall(r"^\| (\d+) \|", status, re.M))
    for label in sorted(labels - {f"{pid:02d}" for pid in ids}):
        errors.append(f"README.md: stage {label} not in SEQUENCE.json")
    if ess:
        rows = re.findall(r"^\| \[(\d+)\]\(", index, re.M)
        if rows != [f"{pid:02d}" for pid in ids]:
            errors.append("README.md: assignment order differs from SEQUENCE.json")
        # A recorded bench blocker may precede host work. An unresolved
        # software stage cannot authorize the next stage or qualification.
        states = {int(i): value.strip() for i, value in
                  re.findall(r"^\| (\d+) \| ([^|\n]+)\|", status, re.M)}
        for before, after in zip(SOFTWARE, (*SOFTWARE[1:], 12)):
            if states.get(after) in ("Partial", "Complete") and states.get(before) != "Complete":
                errors.append(f"README.md: {after:02d} requires completed software stage {before:02d}")
            deps = by_id.get(after, {}).get("depends_on")
            if isinstance(deps, list) and before not in deps:
                errors.append(f"SEQUENCE.json: {after:02d} must depend on {before:02d}")
    wired = sequence.get("set") == "ess_wired_bench"
    earlier = set()
    for pid in ids:
        entry = by_id[pid]
        name = entry["file"]
        label = f"{pid:02d}"
        archived = entry.get("archived", False)
        if ess and entry.get("case_spec", False) is not (pid in CASE_SPECS):
            errors.append(f"{name}: wrong case_spec flag")
        if ess and pid in CASE_SPECS and archived is not True:
            errors.append(f"{name}: retained case specification must be archived")
        if ess and pid in (*SOFTWARE, 12):
            expected = ("physical", "qualification", "G2") if pid == 12 else ("work", "host", "G0")
            if (entry.get("kind"), entry.get("phase"), entry.get("gate")) != expected:
                errors.append(f"{name}: expected kind, phase and gate {expected}")
        if type(archived) is not bool:
            errors.append(f"{name}: archived must be a boolean")
        elif archived:
            if not ess:
                errors.append(f"{name}: archival is only supported for the ESS driver set")
            else:
                check_archive(folder, status, label, errors)
        if entry.get("gate") not in GATES:
            errors.append(f"{name}: gate must be one of {GATES}")
        deps = entry.get("depends_on")
        valid = (isinstance(deps, list) and all(type(d) is int and d in earlier for d in deps)
                 and len(set(deps)) == len(deps))
        earlier.add(pid)
        if not valid:
            errors.append(f"{name}: depends_on must name distinct earlier prompts")
            continue
        if ess and pid == 12 and set(deps) != set(ids) - {12}:
            errors.append(f"{name}: qualification must depend on every other stage")
        path = paths[pid]
        errors.extend(check_index(index, status, entry, deps, relative_link(folder, path), wired=wired))
        if not path.is_file():
            errors.append(f"{name}: missing prompt file")
            continue
        raw = path.read_bytes()
        if not MIN_BYTES <= len(raw) <= MAX_BYTES:
            errors.append(f"{name}: size {len(raw)} bytes outside {MIN_BYTES}..{MAX_BYTES}")
        text = raw.decode("utf-8").replace("\r\n", "\n")
        lines = [line for line in text.split("\n") if line.strip()]
        if not lines or lines[0] != f"# {label} {entry.get('title', '')}":
            errors.append(f"{name}: first line must be '# {label} {entry.get('title', '')}'")
        preamble = lines[1] if len(lines) > 1 else ""
        common = relative_link(path.parent, folder / "COMMON.md")
        prefix = f"Apply [COMMON.md]({common}). Prerequisites: "
        suffix = f". Gate: **{entry.get('gate')}**."
        required = ", ".join(prerequisite_link(by_id[d], relative_link(path.parent, paths[d])) for d in deps) or "none"
        if not re.fullmatch(re.escape(prefix) + required + re.escape(suffix), preamble):
            errors.append(f"{name}: expected COMMON.md, prerequisite links for {deps} and gate {entry.get('gate')}")
        positions = []
        for heading in HEADINGS:
            if ess and pid == 12 and heading == "## Implement":
                if re.search(r"^## Implement\s*$", text, re.M):
                    errors.append(f"{name}: move implementation to a G0 prompt")
                heading = "## Candidate verification"
            matches = list(re.finditer(rf"^{re.escape(heading)}\s*$", text, re.M))
            if len(matches) != 1:
                errors.append(f"{name}: expected one heading '{heading}', found {len(matches)}")
            else:
                positions.append(matches[0].start())
        if positions != sorted(positions):
            errors.append(f"{name}: headings out of order")
        verify = text.split("## Verify and exit", 1)[-1].split("\n## ", 1)[0]
        for paragraph in ("**Checks.**", "**Acceptance.**", "**Blockers.**"):
            if paragraph not in verify:
                errors.append(f"{name}: Verify and exit lacks {paragraph}")
        bench = text.split("## Bench procedure", 1)[-1].split("\n## ", 1)[0]
        if entry.get("gate") == "G0" and "None: gate G0." not in bench:
            errors.append(f"{name}: a G0 prompt states 'None: gate G0.' under Bench procedure")
        if PLACEHOLDERS.search(text):
            errors.append(f"{name}: contains a placeholder word")
    for location in ([folder, archive] if ess else [folder]):
        for path in location.glob("[0-9][0-9]_*.md"):
            if path not in paths.values():
                errors.append(f"{relative_link(folder, path)}: prompt file not in SEQUENCE.json at this location")
    return errors


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, nargs="?", default=Path(__file__).resolve().parents[1] / "docs/prompts/ess_driver")
    args = parser.parse_args(argv)
    errors = check(args.folder)
    for error in errors:
        print(error)
    print(f"{args.folder.resolve().name}: {'FAIL' if errors else 'PASS'} ({len(errors)} problems)")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
