"""Offline checks of legacy and image-specific ESS coverage matrices."""
from contextlib import redirect_stdout, redirect_stderr
from copy import deepcopy
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import coverage_matrix as matrix


def inventory(*operations):
    return {"operations": [dict(dict(id="op", implementation="IMPLEMENTED", records=["WORD"], cli_commands=["cmd"],
                                     hardware=dict(state="PASS", evidence=["docs/reports/2026-11-18_a.md",
                                                                           "docs/reports/2026-11-20_b.md"]),
                                     reason="why"), **o) for o in operations]}


class CoverageMatrixTests(unittest.TestCase):
    def test_rows_cover_fields_indexes_and_routes_with_the_latest_report(self):
        rows = matrix.rows(inventory(dict(choices=["Bit.A"])))
        self.assertEqual([r["key"] for r in rows], ["field WORD", "index Bit.A", "route cmd"])
        self.assertEqual(rows[0]["historical"], "docs/reports/2026-11-20_b.md")
        self.assertEqual(matrix.problems(rows), [])

    def test_g3_row_cannot_get_a_final_image_pass(self):
        rows = matrix.rows(inventory({}), {"op": dict(case="M1-1", gate="G3", verdict="PASS")})
        self.assertTrue(all("G3 row" in p for p in matrix.problems(rows)))
        self.assertEqual(len(matrix.problems(rows)), len(rows))

    def test_unsupported_row_gets_no_hardware_effect_credit(self):
        rows = matrix.rows(inventory(dict(implementation="UNSUPPORTED")), {"op": dict(case="M2-1", verdict="PASS")})
        self.assertTrue(all("refusal check only" in p for p in matrix.problems(rows)))
        self.assertTrue(all(r["level"] == "sent" for r in rows))
        refused = matrix.rows(inventory(dict(implementation="UNSUPPORTED")), {"op": dict(case="M2-1", verdict="REFUSED")})
        self.assertEqual(matrix.problems(refused), [])
        self.assertEqual(matrix.operations(refused), {"op": "REFUSED"})

    def test_a_fail_is_never_rolled_up_away_and_a_pass_never_widens(self):
        self.assertEqual(matrix.rollup("FAIL", ["PASS", "PASS"]), "FAIL")
        self.assertEqual(matrix.rollup("PASS", ["PASS", "FAIL"]), "FAIL")
        self.assertEqual(matrix.rollup("PASS", ["PASS", "NOT_RUN"]), "PARTIAL")
        self.assertEqual(matrix.rollup("PASS", ["PASS", "PASS"]), "PASS")
        rows = matrix.rows(inventory(dict(hardware=dict(state="FAIL", evidence=[]))), {"op": dict(case="M1", verdict="PASS")})
        self.assertEqual(matrix.operations(rows), {"op": "FAIL"})

    def test_legacy_defaults_are_for_display_only(self):
        source = ROOT / "docs/reports/2026-11-26_wired_bench_20_case_map.json"
        cases = json.loads(source.read_text(encoding="utf-8"))
        ledger = json.loads(matrix.INVENTORY.read_text(encoding="utf-8"))
        rows = matrix.rows(ledger, cases)
        choices = [r for r in rows if r["id"] == "read_state" and r["key"].startswith("index ")]
        self.assertEqual(len(choices), 12)
        self.assertTrue(all(r["verdict"] == "PASS" for r in choices))
        self.assertEqual(matrix.problems(rows), [])
        self.assertTrue(matrix.problems(rows, strict=True))
        cases["read_state:AlarmCode.OVERVOLTAGE"] = dict(exclusion="no activation")
        excluded = next(r for r in matrix.rows(ledger, cases) if r["key"] == "index AlarmCode.OVERVOLTAGE")
        self.assertEqual(excluded["verdict"], "NOT_RUN")
        self.assertIsNone(excluded["case"])
        self.assertRegex(matrix.problems(matrix.rows(inventory({}), {"op": dict(verdict="PASS")}))[0], "without a final-image case")

    def test_the_repository_inventory_builds_a_matrix(self):
        rows = matrix.rows(json.loads(matrix.INVENTORY.read_text(encoding="utf-8")))
        self.assertTrue(rows)
        self.assertEqual(matrix.problems(rows), [])
        self.assertIn("| id | key |", matrix.markdown(rows[:2]))


class StrictCoverageTests(unittest.TestCase):
    def setUp(self):
        self.ledger = inventory(dict(id="read_state", choices=["AlarmCode.OVERVOLTAGE"]))
        self.word = "read_state:WORD"
        self.route = "read_state:cmd"
        self.choice = "read_state:AlarmCode.OVERVOLTAGE"
        self.other = self.route + "#unreachable"
        scope = dict(drive=4, firmware="0x0029", level="drive-reported")
        plan = dict(scope, gate="G1", case="B08", step="state")
        exclusion = dict(scope, gate="G3", exclusion="no activation")
        self.expected = dict(image="image-A", fixture="synthetic", variants={
            self.word: plan, self.route: plan.copy(), self.choice: exclusion,
            self.other: dict(scope, gate="G0", level="local", case="R1", step="admit")})
        proof = dict(date="2026-12-19", record="test/coverage_matrix_test.py")
        case = dict(case="B08", trials={"sample": proof})
        self.cases = dict(image="image-A", variants={
            self.word: case, self.route: deepcopy(case), self.choice: dict(exclusion="no activation"),
            self.other: dict(case="R1", trials={"guard": proof.copy()})})
        self.companion = {
            "sample": dict(scope, **proof, image="image-A", keys=[self.word, self.route],
                           case="B08", step="state", verdict="PASS"),
            "guard": dict(scope, **proof, image="image-A", keys=[self.other], level="local",
                          case="R1", step="admit", verdict="REFUSED", reason="selector unreachable")}

    def build(self):
        return matrix.strict_rows(self.ledger, self.cases, self.expected, self.companion)

    def test_shared_observations_and_variant_refusals(self):
        rows = self.build()
        self.assertEqual(matrix.problems(rows, strict=True), [])
        self.assertEqual([r["verdict"] for r in rows], ["PASS", "PASS", "NOT_RUN", "REFUSED"])
        self.assertEqual(matrix.operations(rows), {"read_state": "PARTIAL"})
        self.assertIn("image-A", matrix.markdown(rows))
        self.assertEqual(matrix.rollup("PASS", ["PASS", "REFUSED"]), "PARTIAL")
        self.assertEqual(matrix.rollup("NOT_RUN", ["REFUSED", "PASS"]), "PARTIAL")
        self.assertEqual(matrix.rollup("NOT_RUN", ["PASS", "NOT_RUN"]), "PARTIAL")
        self.assertEqual(matrix.rollup("PASS", ["PASS", "INDETERMINATE"]), "INDETERMINATE")

    def test_trial_history_and_non_effect_levels(self):
        trials = self.cases["variants"][self.word]["trials"]
        for result in ("INDETERMINATE", "FAIL"):
            trials[result] = dict(trials["sample"], date="2026-12-18")
            self.companion[result] = dict(self.companion["sample"], keys=[self.word],
                                          date="2026-12-18", reason="missing response", verdict=result)
        rows = self.build()
        self.assertEqual([r["verdict"] for r in rows[:3]], ["PASS", "INDETERMINATE", "FAIL"])
        self.assertEqual(matrix.operations(rows)["read_state"], "FAIL")
        for level in ("local", "sent", "acknowledged"):
            self.assertEqual(matrix.operations([dict(rows[0], level=level)])["read_state"], "PARTIAL")

    def test_missing_unknown_and_unlisted_variants(self):
        mapping = self.cases["variants"]
        for key in list(mapping):
            with self.subTest(key=key):
                entry = mapping.pop(key)
                with self.assertRaises(ValueError):
                    self.build()
                mapping[key] = entry
        mapping["read_state:bogus"] = dict(exclusion="typo")
        with self.assertRaises(ValueError):
            self.build()
        self.expected["variants"]["read_state:bogus"] = dict(self.expected["variants"][self.choice], exclusion="typo")
        with self.assertRaises(ValueError):
            self.build()
        del self.expected["variants"]["read_state:bogus"]
        del mapping["read_state:bogus"]
        del mapping[self.other], self.companion["guard"]
        with self.assertRaises(ValueError):
            self.build()
        del self.expected["variants"][self.other]
        del mapping[self.choice], self.expected["variants"][self.choice]
        with self.assertRaises(ValueError):
            self.build()

    def test_explicit_coverage_required_on_every_inventory_row(self):
        for key in ("read_state", self.word):
            with self.subTest(key=key):
                self.cases["variants"] = {key: dict(exclusion="field only")}
                with self.assertRaises(ValueError):
                    self.build()

    def test_planned_case_does_not_inherit_hardware_credit(self):
        del self.cases["variants"][self.word]["trials"]
        self.companion["sample"]["keys"] = [self.route]
        row = self.build()[0]
        self.assertEqual(row["verdict"], "NOT_RUN")
        self.assertIsNone(row.get("record"))
        self.cases["variants"][self.word]["case"] = "B08v"
        with self.assertRaises(ValueError):
            self.build()

    def test_independent_observation_mismatches(self):
        sample = self.companion["sample"]
        for field, value in dict(case="B08v", step="start", level="acknowledged", drive=1,
                                 firmware="0x0028", image="image-B", record="README.md",
                                 date="2026-12-18", keys=[self.word], verdict="REFUSED").items():
            with self.subTest(field=field):
                self.companion["sample"] = dict(sample, **{field: value})
                with self.assertRaises(ValueError):
                    self.build()
        self.companion["sample"] = sample
        self.companion["unused"] = sample
        with self.assertRaises(ValueError):
            self.build()
        del self.companion["unused"], self.companion["sample"]
        with self.assertRaises(ValueError):
            self.build()

    def test_conflicts_stale_exclusions_and_missing_records(self):
        mapping = self.cases["variants"]
        for entry in (dict(exclusion="old D15 rule"), dict(exclusion=""),
                      dict(exclusion="no activation", case="K1"),
                      dict(exclusion="no activation", verdict="PASS")):
            with self.subTest(entry=entry):
                mapping[self.choice] = entry
                with self.assertRaises(ValueError):
                    self.build()
        mapping[self.choice] = dict(exclusion="no activation")
        self.cases["image"] = "stale"
        with self.assertRaises(ValueError):
            self.build()
        self.cases["image"] = "image-A"
        self.companion["guard"]["record"] = mapping[self.other]["trials"]["guard"]["record"] = "missing.json"
        with self.assertRaises(ValueError):
            self.build()

    def test_no_pass_for_unsupported_or_deferred_operations(self):
        for impl in ("UNSUPPORTED", "NOT_IMPLEMENTED"):
            self.ledger["operations"][0]["implementation"] = impl
            with self.assertRaises(ValueError):
                self.build()
        self.ledger["operations"][0]["implementation"] = "IMPLEMENTED"
        for gate in ("G0", "G3", "unknown"):
            self.expected["variants"][self.word]["gate"] = gate
            with self.assertRaises(ValueError):
                self.build()

    def test_cli_requires_companion_and_rejects_duplicate_json_keys(self):
        with tempfile.TemporaryDirectory() as tmp, redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            args = ["--strict"]
            for name in ("inventory", "expected", "cases", "companion"):
                target = Path(tmp) / (name + ".json")
                data = self.ledger if name == "inventory" else getattr(self, name)
                target.write_text(json.dumps(data), encoding="utf-8")
                args.extend(["--" + name, str(target)])
            self.assertEqual(matrix.main(args[:-2]), 1)
            report = Path(tmp) / "matrix.json"
            self.assertEqual(matrix.main(args + ["--json", str(report)]), 0)
            self.assertEqual(json.loads(report.read_text(encoding="utf-8"))["operations"]["read_state"], "PARTIAL")
            target.write_text(json.dumps(data).replace('"step": "state"', '"step":"wrong", "step":"state"'),
                              encoding="utf-8")
            self.assertEqual(matrix.main(args), 1)


if __name__ == "__main__":
    unittest.main()
