"""The promptset validator rejects structural faults and accepts a minimal valid set."""
import importlib.util
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
ESS = ROOT / "docs/prompts/ess_driver"
ARCHIVE = ROOT / "docs/archive/prompts/ess_driver"
spec = importlib.util.spec_from_file_location("check_promptset", ROOT / "scripts/check_promptset.py")
checker = importlib.util.module_from_spec(spec)
spec.loader.exec_module(checker)

BODY = """
## Objective and boundaries
Deliver the thing. {pad}
## Read and audit
Read the code.
### Primary evidence to recheck
The fact.
## Files and interfaces
One file.
## Implement
1. Work.
## Bench procedure
{bench}
## Error cases and negative tests
Refusals.
## Verify and exit
**Checks.** Run tests.
**Acceptance.** It works.
**Blockers.** None.
## Documentation
The guide.
"""


def prompt(number, title, preamble, bench="1. Run it."):
    return f"# {number:02d} {title}\n{preamble}\n" + BODY.format(pad="x" * 2600, bench=bench)


class PromptsetCheck(unittest.TestCase):
    def build(self, folder, *, first=None, second=None, gate2="G0", readme_gate2="G0"):
        sequence = {"set": "ess_driver", "contract": "COMMON.md", "prompts": [
            {"id": 1, "file": "01_first.md", "title": "First", "depends_on": [], "gate": "G1"},
            {"id": 2, "file": "02_second.md", "title": "Second", "depends_on": [1], "gate": gate2},
        ]}
        (folder / "SEQUENCE.json").write_text(json.dumps(sequence), encoding="utf-8")
        (folder / "COMMON.md").write_text("# Contract\n", encoding="utf-8")
        (folder / "01_first.md").write_text(first or prompt(
            1, "First", "Apply [COMMON.md](COMMON.md). Prerequisites: none. Gate: **G1**."), encoding="utf-8")
        (folder / "02_second.md").write_text(second or prompt(
            2, "Second", f"Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_first.md). Gate: **{gate2}**.",
            bench="None: gate G0." if gate2 == "G0" else "1. Run it."), encoding="utf-8")
        (folder / "README.md").write_text(
            "| [01](01_first.md) | First | None | 01 | G1 |\n"
            f"| [02](02_second.md) | Second | 01 | 08, 12 | {readme_gate2} |\n"
            "\n## Status\n\n"
            "| 01 | Pending | — | — |\n| 02 | Complete | — | — |\n", encoding="utf-8")

    def test_valid_set_passes(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.build(Path(tmp))
            self.assertEqual(checker.check(Path(tmp)), [])

    def test_repository_set_passes(self):
        self.assertEqual(checker.check(ESS), [])

    def test_relative_queue_resolves_archived_siblings(self):
        run = subprocess.run([sys.executable, checker.__file__, "."], cwd=ESS, capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("ess_driver: PASS", run.stdout)

    def test_dependency_order_follows_the_manifest(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            self.build(folder)
            sequence = folder / "SEQUENCE.json"
            plan = json.loads(sequence.read_text(encoding="utf-8"))
            first, second = plan["prompts"]
            plan["prompts"].reverse()
            sequence.write_text(json.dumps(plan), encoding="utf-8")
            errors = checker.check(folder)
            self.assertIn("02_second.md: depends_on must name distinct earlier prompts", errors)
            self.assertIn("README.md: assignment order differs from SEQUENCE.json", errors)

            # Give stage 01 an earlier prerequisite with a higher stable ID.
            second["depends_on"] = []
            first["depends_on"] = [2]
            sequence.write_text(json.dumps(plan), encoding="utf-8")
            for name, changes in {
                "README.md": [("| First | None |", "| First | 02 |"), ("| Second | 01 |", "| Second | None |")],
                "01_first.md": [("Prerequisites: none.", "Prerequisites: [02](02_second.md).")],
                "02_second.md": [("Prerequisites: [01](01_first.md).", "Prerequisites: none.")],
            }.items():
                path = folder / name
                text = path.read_text(encoding="utf-8")
                for old, new in changes:
                    text = text.replace(old, new)
                if name == "README.md":
                    lines = text.splitlines(keepends=True)
                    lines[0], lines[1] = lines[1], lines[0]
                    text = "".join(lines)
                path.write_text(text, encoding="utf-8")
            self.assertEqual(checker.check(folder), [])

    def copy_queue(self, root):
        folder = root / "docs/prompts/ess_driver"
        shutil.copytree(ESS, folder)
        shutil.copytree(ARCHIVE, root / "docs/archive/prompts/ess_driver")
        reports = root / "docs/reports"
        reports.mkdir()
        for path in (ROOT / "docs/reports").glob("*_ess_??.md"):
            shutil.copyfile(path, reports / path.name)
        return folder

    def test_agentcore_handoff_requires_a_reported_homing_outcome(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = self.copy_queue(Path(tmp))
            index = folder / "README.md"
            original = index.read_text(encoding="utf-8")
            reports = Path(tmp) / "docs/reports"
            report = reports / "2026-12-25_ess_04.md"
            report.write_text("Homing evidence", encoding="utf-8")
            for state in ("Pending", "Partial", "Complete", "Blocked"):
                with self.subTest(state=state):
                    row = f"| 04 | {state} | [Homing](../../reports/{report.name}) |"
                    index.write_text(re.sub(r"^\| 04 \| .*$", row, original, flags=re.M), encoding="utf-8")
                    expected = [] if state in ("Complete", "Blocked") else [
                        "README.md: archived 04 must be Complete or Blocked"]
                    self.assertEqual(checker.check(folder), expected)
            other = report.rename(reports / "2026-12-25_ess_03.md")
            missing = "README.md: archived 04 needs a dated ESS 04 report"
            self.assertIn(missing, checker.check(folder))
            index.write_text(index.read_text(encoding="utf-8").replace(report.name, other.name), encoding="utf-8")
            self.assertIn(missing, checker.check(folder))

    def test_invalid_archive_flags_and_unreported_stages_are_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            self.build(folder)
            sequence = folder / "SEQUENCE.json"
            plan = json.loads(sequence.read_text(encoding="utf-8"))
            for value in (True, "true", 1):
                with self.subTest(archived=value):
                    plan["prompts"][1]["archived"] = value
                    sequence.write_text(json.dumps(plan), encoding="utf-8")
                    self.assertTrue(checker.check(folder))

    def test_archived_work_keeps_its_own_report_and_one_source(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            folder = self.copy_queue(root)
            index = folder / "README.md"
            original = index.read_text(encoding="utf-8")
            for state in ("Pending", "Partial", "Blocked"):
                index.write_text(original.replace("| 18 | Complete |", f"| 18 | {state} |"), encoding="utf-8")
                self.assertIn("README.md: archived 18 must be Complete", checker.check(folder))
            index.write_text(original, encoding="utf-8")
            (root / "docs/reports/2026-12-27_ess_18.md").write_text("", encoding="utf-8")
            self.assertIn("README.md: archived 18 needs a dated ESS 18 report", checker.check(folder))
            name = "18_persistence_evidence.md"
            source = root / "docs/archive/prompts/ess_driver" / name
            shutil.copyfile(source, folder / name)
            self.assertTrue(any("not in SEQUENCE.json" in e for e in checker.check(folder)))
            source.unlink()
            self.assertIn(f"{name}: missing prompt file", checker.check(folder))

    def test_ess_gates_and_final_prerequisites(self):
        sequence = json.loads((ESS / "SEQUENCE.json").read_text(encoding="utf-8"))
        stages = {p["id"]: p for p in sequence["prompts"]}
        self.assertEqual(set(stages), set(range(1, 22)))
        self.assertEqual(list(stages)[:9], [1, 2, 3, 13, 14, 15, 16, 17, 18])
        self.assertEqual([i for i, stage in stages.items() if not stage.get("archived")],
                         [7, 19, 20, 21, 12])
        self.assertEqual(sequence["prompts"][-1]["id"], 12)
        for gate, ids in (("G0", [1, 7, 13, 14, 15, 16, 17, 18, 19, 20, 21]), ("G1", [9, 10]),
                          ("G2", [2, 3, 4, 5, 6, 8, 11, 12])):
            self.assertEqual({i for i, stage in stages.items() if stage["gate"] == gate}, set(ids))
        self.assertCountEqual(stages[12]["depends_on"], set(stages) - {12})

    def test_retained_procedures_require_evidence_and_cannot_reenter_queue(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            folder = self.copy_queue(root)
            sequence = folder / "SEQUENCE.json"
            original = sequence.read_text(encoding="utf-8")
            for stage, key, value in [(5, "archived", False), (6, "case_spec", False),
                                      (8, "case_spec", 1), (12, "kind", "work"),
                                      (12, "phase", "host"), (20, "phase", "qualification")]:
                with self.subTest(stage=stage, key=key):
                    data = json.loads(original)
                    next(p for p in data["prompts"] if p["id"] == stage)[key] = value
                    sequence.write_text(json.dumps(data), encoding="utf-8")
                    self.assertTrue(checker.check(folder))
            sequence.write_text(original, encoding="utf-8")
            for report in (root / "docs/reports").glob("*_ess_05.md"):
                report.write_text("", encoding="utf-8")
            self.assertIn("README.md: archived 05 needs a dated ESS 05 report", checker.check(folder))

    def test_software_must_finish_before_qualification(self):
        with tempfile.TemporaryDirectory() as tmp:
            index = self.copy_queue(Path(tmp)) / "README.md"
            original = index.read_text(encoding="utf-8")

            def progress(stage, state, text):
                return re.sub(rf"^\| {stage:02d} \| \w+ \|", f"| {stage:02d} | {state} |", text, flags=re.M)

            accepted = original
            for stage in (7, 19, 20, 21, 12):
                accepted = progress(stage, "Complete", accepted)
            index.write_text(accepted, encoding="utf-8")
            self.assertEqual(checker.check(index.parent), [])
            for before, after in ((7, 19), (19, 20), (20, 21), (21, 12)):
                for state in ("Partial", "Complete"):
                    with self.subTest(stage=after, state=state):
                        invalid = progress(before, "Blocked", progress(after, state, accepted))
                        index.write_text(invalid, encoding="utf-8")
                        self.assertIn(f"README.md: {after:02d} requires completed software stage {before:02d}",
                                      checker.check(index.parent))

    def test_physical_prompt_excludes_implementation(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = self.copy_queue(Path(tmp))
            prompt = folder / "12_qualification.md"
            prompt.write_text(prompt.read_text(encoding="utf-8") + "\n## Implement\n", encoding="utf-8")
            self.assertIn("12_qualification.md: move implementation to a G0 prompt", checker.check(folder))

    def test_hil_inventory_is_offline_and_covers_all_profiles(self):
        command = [sys.executable, "-B", ROOT / "scripts/hil.py"]
        report = subprocess.run(command + ["--plan"], capture_output=True, text=True, check=True)
        plan = json.loads(report.stdout)
        self.assertIs(plan["execution_enabled"], False)
        self.assertEqual([s["id"] for s in plan["stages"] if s["role"] == "host"], [7, 19, 20, 21])
        self.assertEqual([s["id"] for s in plan["stages"] if s["role"] == "qualification"], [12])
        for stage in plan["stages"]:
            self.assertTrue((ROOT / stage["source"]).is_file())
            if stage["role"] == "host":
                self.assertEqual(stage["id"] in plan["pending_software"], stage["state"] != "Complete")
        profiles = plan["profiles"]
        self.assertEqual(len(profiles["LC57BK"]["12A"]["cases"]), 12)
        self.assertEqual(profiles["TL57"]["12"]["cases"], list("3456"))
        ess = profiles["ESS"]
        history = ess["historical_evidence"]
        self.assertEqual(set(history), {"arduino", "idf"})
        self.assertNotEqual(history["arduino"]["image"], history["idf"]["image"])
        self.assertIn("B08v", history["arduino"]["case_ids"])
        failed = history["arduino"]["failed_trials"]
        self.assertEqual(len(failed), history["arduino"]["recorded_verdicts"]["FAIL"])
        self.assertEqual(list(failed.values()).count("B08v"), 3)
        self.assertIn("velocity-jog-pv", ess["scenario_names"])
        self.assertIn("quick", ess["scenario_names"])
        self.assertEqual(len(ess["K1"]["cases"]), 14)
        self.assertEqual(ess["K2"]["mixes"], ["standard", "extended"])
        self.assertFalse(ess["smoke"]["workload_credit"])
        for extra in ([], ["--run"], ["--plan", "--port", "INVALID"], ["--pla"]):
            self.assertEqual(subprocess.run(command + extra, capture_output=True).returncode, 2)

    def test_ess_stage_handoffs(self):
        sequence = json.loads((ESS / "SEQUENCE.json").read_text(encoding="utf-8"))
        deps = {p["id"]: set(p["depends_on"]) for p in sequence["prompts"]}
        # Extra edges can also block independent work, especially stages 15 and 18.
        for stage, required in {
            1: set(), 2: {1}, 3: {1},
            13: {1, 2}, 14: {1, 13}, 15: {1, 2}, 16: {1, 13, 14}, 17: {1, 13, 14, 16}, 18: {1},
            4: {1, 3}, 5: {1, 3, 13}, 6: {1, 5, 13, 14, 16}, 7: {1, 5, 13}, 8: {1, 13},
            9: {1, 18}, 10: {1}, 11: {1, 10, 13, 14},
            19: set(range(1, 19)) - {12}, 20: {19}, 21: {19, 20},
        }.items():
            with self.subTest(stage=stage):
                self.assertEqual(deps[stage], required)

    def test_historical_gap_owners_and_current_links(self):
        ledger = json.loads((ROOT / "docs/reference/ess_rs_operations.json").read_text(encoding="utf-8"))
        sequence = json.loads((ESS / "SEQUENCE.json").read_text(encoding="utf-8"))
        files = {f"{p['id']:02}": (ARCHIVE if p.get("archived") and not p.get("case_spec") else ESS) / p["file"]
                 for p in sequence["prompts"]}

        current = {"homing_methods_remaining": "04", "homing_nonzero_offset": "04",
                   "earlier_collision_access": "08", "position_interrupt": "02"}
        assignment = files["01"].read_text(encoding="utf-8")
        rows = re.findall(r"^\| `(\w+)` \| (\d\d) \| \[(\d\d)\]\(([^)]+)\)", assignment, re.M)
        previous = {"homing_methods_remaining": "14", "homing_nonzero_offset": "12",
                    "earlier_collision_access": "18", "position_interrupt": "09"}
        self.assertEqual({gap["id"]: gap["owner"] for gap in ledger["gaps"]}, current)
        owners = [(gap, old, stage, (ARCHIVE / path).resolve()) for gap, old, stage, path in rows]
        self.assertCountEqual(owners, [(gap, previous[gap], stage, files[stage])
                                       for gap, stage in current.items()])

    def test_archived_wired_set_passes(self):
        self.assertEqual(checker.check(ROOT / "docs/archive/prompts/ess_wired_bench"), [])

    def test_index_and_prerequisite_drift(self):
        changes = [
            ("README.md", "| Second |", "| Old title |"),
            ("README.md", "| Second | 01 |", "| Second | None |"),
            ("README.md", "| 02 | Complete |", "| 02 | Pending |\n| 02 | Complete |"),
            ("README.md", "| 02 | Complete |", "| 02 | Unknown |\n| 02 | Complete |"),
            ("README.md", "## Status", "| [03](03_old.md) | Obsolete | 02 | 01 | G2 |\n## Status"),
            ("README.md", "| 02 | Complete |", "| 03 | Complete | — | — |\n| 02 | Complete |"),
            ("02_second.md", "[01](01_first.md)", "[03](01_first.md)"),
            ("02_second.md", "[01](01_first.md)", "[01 Stale](01_first.md)"),
            ("02_second.md", "[01](01_first.md)", "[01](01_other.md)"),
            ("02_second.md", "[01](01_first.md)", "[01](01_first.md), [01](01_first.md)"),
            ("SEQUENCE.json", '"contract": "COMMON.md"', '"contract": "old.md"'),
            ("SEQUENCE.json", '"depends_on": [1]', '"depends_on": [1, 1]'),
            ("SEQUENCE.json", '"depends_on": [1]', '"depends_on": [2]'),
            ("SEQUENCE.json", '"depends_on": [1]', '"depends_on": [3]'),
            ("SEQUENCE.json", '"depends_on": [1]', '"depends_on": [true]'),
            ("SEQUENCE.json", '"depends_on": [1]', '"depends_on": null'),
        ]
        for name, old, new in changes:
            with self.subTest(change=new), tempfile.TemporaryDirectory() as tmp:
                self.build(Path(tmp))
                path = Path(tmp) / name
                original = path.read_text(encoding="utf-8")
                self.assertIn(old, original)
                path.write_text(original.replace(old, new), encoding="utf-8")
                self.assertTrue(checker.check(Path(tmp)))

    def test_faults_are_reported(self):
        cases = {
            "missing heading": dict(second=prompt(2, "Second", "Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_first.md). Gate: **G0**.",
                                                  bench="None: gate G0.").replace("## Implement\n", "")),
            "duplicate heading": dict(first=prompt(1, "First", "Apply [COMMON.md](COMMON.md). Prerequisites: none. Gate: **G1**.")
                                      .replace("## Implement", "## Implement\n## Implement")),
            "gate mismatch": dict(second=prompt(2, "Second", "Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_first.md). Gate: **G2**.",
                                                bench="None: gate G0.")),
            "missing prerequisite link": dict(second=prompt(2, "Second", "Apply [COMMON.md](COMMON.md). Prerequisites: none. Gate: **G0**.",
                                                            bench="None: gate G0.")),
            "G0 bench statement": dict(second=prompt(2, "Second", "Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_first.md). Gate: **G0**.")),
            "placeholder": dict(first=prompt(1, "First", "Apply [COMMON.md](COMMON.md). Prerequisites: none. Gate: **G1**.") + "\nTODO later\n"),
            "readme gate": dict(readme_gate2="G2"),
            "wrong title": dict(first=prompt(1, "Other", "Apply [COMMON.md](COMMON.md). Prerequisites: none. Gate: **G1**.")),
        }
        for label, overrides in cases.items():
            with self.subTest(label), tempfile.TemporaryDirectory() as tmp:
                self.build(Path(tmp), **overrides)
                self.assertTrue(checker.check(Path(tmp)), label)


if __name__ == "__main__":
    unittest.main()
