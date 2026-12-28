"""Offline checks of legacy and image-specific ESS coverage matrices."""
from contextlib import redirect_stdout, redirect_stderr
from copy import deepcopy
import csv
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


class ReviewedImages(unittest.TestCase):
    root = ROOT / "docs/reports/2026-12-20_ess_01"
    pair_keys = {
        "position_target_pair:POSITION_PULSES",
        "position_target_pair:target-pair update ADDRESS EXPECTED TARGET triggers-inhibited",
        "position_target_pair:target-pair restore ADDRESS SOURCE_ID triggers-inhibited",
        "position_target_pair_settle:POSITION_PULSES",
        "position_target_pair_settle:target-pair settle ADDRESS SOURCE_ID triggers-inhibited",
    }

    def setUp(self):
        self.ledger = matrix.load(matrix.INVENTORY)
        self.expected, self.cases, self.companion = (
            matrix.load(self.root / ("arduino_" + name + ".json"))
            for name in ("expected", "cases", "companion"))

    def build(self):
        return matrix.strict_rows(self.ledger, self.cases, self.expected, self.companion)

    def test_archived_keys_and_current_denominator(self):
        archived = matrix.load(ROOT / "docs/reports/2026-11-26_wired_bench_20_coverage_matrix.json")
        def identifiers(rows):
            return {r["id"] + ":" + r["key"].split(" ", 1)[1] for r in rows}
        before = identifiers(archived["rows"])
        current = identifiers(matrix.rows(self.ledger))
        self.assertEqual(len(before), 625)
        self.assertEqual(current, before | {"home_parameters:HomingMethod.METHOD_18"} | self.pair_keys)
        reviewed = matrix.crosswalk(self.ledger)
        self.assertTrue(current <= reviewed.keys())
        for host in self.ledger["host_routes"]:
            self.assertTrue(any(k.endswith("#host-" + host["wire_command"]) for k in reviewed))
        for key, entry in reviewed.items():
            self.assertTrue((ROOT / "test" / entry["native"]).is_file(), key)

    def test_no_inherited_alarm_or_selector_credit(self):
        rows = self.build()
        alarms = [r for r in rows if r["id"] == "read_state" and r["key"].startswith("index ")
                  and "#" not in r["variant"]]
        self.assertEqual(len({r["variant"] for r in alarms}), 12)
        # Each threshold trial witnessed both the alarm bit and code before clear.
        witnessed = [(r["variant"], r["trial"]) for r in alarms if r["verdict"] != "NOT_RUN"]
        self.assertCountEqual(witnessed, [
            ("read_state:MotionStatusBit.RUNNING", "running-bit"),
            ("read_state:MotionStatusBit.RELEASED", "release-bit"),
        ] + [(key, trial) for key in ("read_state:MotionStatusBit.ALARM",
                                      "read_state:AlarmCode.POSITION_TOLERANCE")
             for trial in ("s03-av2-clear", "s03-ah-clear", "s03-ah2-clear")])
        self.assertTrue(all(r["case"] not in ("K1", "B02", "B12") for r in alarms))
        key = "read_state:AlarmCode.OVERVOLTAGE"
        self.assertTrue(next(r for r in alarms if r["variant"] == key)["exclusion"])
        self.assertEqual(self.expected["variants"][key + "#decode"]["level"], "local")
        self.cases["variants"][key]["case"] = "K1"
        with self.assertRaises(ValueError):
            self.build()
        for suffix in ("PT_TRIGGER#pin3-9", "PV_TRIGGER#pv2-deadman-5",
                       "PV_TRIGGER#pv-pt-mix-1", "PV_TRIGGER#pv-pt-mix-16"):
            item = next(r for r in rows if r["variant"].endswith(suffix))
            self.assertEqual((item["software"], item["level"], item["verdict"]),
                             ("UNSUPPORTED", "local", "NOT_RUN"))

    def test_new_image_does_not_inherit_results_or_cited_files(self):
        self.expected["image"] = self.cases["image"] = "a" * 64
        self.companion.clear()
        for case in self.cases["variants"].values():
            case.pop("trials", None)
        with self.assertRaisesRegex(ValueError, "record file"):
            self.build()
        del self.cases["record_files"]
        rows = self.build()
        self.assertEqual(set(matrix.operations(rows).values()), {"NOT_RUN"})

    def test_reviewed_extracts_cannot_silently_drop_a_failed_trial(self):
        trial = "group-1-first-zero"
        observation = self.companion.pop(trial)
        self.assertEqual(observation["verdict"], "FAIL")
        for key in observation["keys"]:
            entry = self.cases["variants"][key]
            del entry["trials"][trial]
            if not entry["trials"]:
                del entry["trials"]
        with self.assertRaisesRegex(ValueError, trial):
            self.build()

    def test_record_digest_and_address_conflicts(self):
        self.cases["record_files"] = {}
        with self.assertRaisesRegex(ValueError, "record file"):
            self.build()
        self.setUp()
        key = "probe:probe#d2"
        self.expected["variants"][key] = dict(drive=1, firmware="0x0029", gate="G1",
                                               level="read back", exclusion="duplicate")
        self.cases["variants"][key] = dict(exclusion="duplicate")
        with self.assertRaisesRegex(ValueError, "duplicate observation"):
            self.build()

    def test_variant_constraints_even_when_plan_and_map_agree(self):
        for suffix, change, error in (
                ("#B08-staged", dict(case="B08v"), "staging"),
                ("#decode", dict(gate="G1", level="drive-reported"), "local evidence"),
                ("#host-position-limits", dict(gate="G1", level="read back"), "local evidence"),
                ("#B08-staged-d2", dict(drive=3), "address suffix")):
            with self.subTest(suffix=suffix):
                key = next(k for k in self.expected["variants"] if k.endswith(suffix))
                plan = self.expected["variants"][key]
                case = self.cases["variants"][key]
                self.expected["variants"][key] = dict(plan, **change)
                if "case" in change:
                    self.cases["variants"][key] = dict(case, **change)
                with self.assertRaisesRegex(ValueError, error):
                    self.build()
                self.expected["variants"][key] = plan
                self.cases["variants"][key] = case

    def test_historical_observations_have_current_keys_and_report_lines(self):
        with (self.root / "history.csv").open(encoding="utf-8", newline="") as stream:
            history = list(csv.DictReader(stream))
        self.assertTrue(history)
        for row in history:
            self.assertIn(row["variant"], self.expected["variants"])
            self.assertIn(row["verdict"], matrix.VERDICTS)
            self.assertIn(row["level"], matrix.LEVELS)
            self.assertTrue(all(row.values()))
            report, line = row["record"].split("#L")
            lines = (ROOT / report).read_text(encoding="utf-8").splitlines()
            self.assertGreater(int(line), 0)
            self.assertTrue(lines[int(line) - 1].strip(), row["record"])

    def test_an_extra_variant_cannot_disappear_even_from_the_plan(self):
        key = "move_relative:group move relative#B08-staged"
        for data in (self.cases, self.expected):
            del data["variants"][key]
        with self.assertRaisesRegex(ValueError, "missing.*B08-staged"):
            self.build()

    def test_cited_contents_must_agree_even_after_coordinated_edits(self):
        item = self.companion["probe-1"]
        item["verdict"] = "FAIL"
        item["reason"] = "unsubstantiated"
        with self.assertRaisesRegex(ValueError, "cited record"):
            self.build()
        self.setUp()
        item = self.companion["probe-1"]
        for key in item["keys"]:
            ref = self.cases["variants"][key]["trials"]["probe-1"]
            ref["record"] = item["record"].replace("arduino_records", "idf_records")
        item["record"] = ref["record"]
        with self.assertRaisesRegex(ValueError, "cited record"):
            self.build()

    def test_image_local_history_and_reproducible_outputs(self):
        for image in ("arduino", "idf"):
            self.expected, self.cases, self.companion = (
                matrix.load(self.root / (image + "_" + name + ".json"))
                for name in ("expected", "cases", "companion"))
            rows = self.build()
            if image == "idf":
                self.assertEqual({item["case"] for item in self.companion.values()}, {"B12"})
            else:
                release = {"B%02d" % i for i in range(1, 12) if i != 8} | {"B08v", "M2", "M3"}
                interrupts = {"position-interrupt " + c for c in ("I1", "I2", "I3", "I4", "I1R", "I3K", "I3N")}
                comparisons = {f"{phase} --comparison {form}-{sign}"
                               for phase in ("forward", "stop-normal", "stop-fast")
                               for form in ("relative", "absolute") for sign in ("positive", "negative")}
                actions = {"actions", "qualified clear", "empty", "wb16 threshold 1", "enable after release",
                           "outputs O8", "O8 and control", "stop-inputs"}
                actions.update("stop-inputs " + c for c in ("pulse", "held", "R1s", "R2a", "R2b", "R2d"))
                actions.update(f"{action} / {start}" for action in ("enable after release", "Err5 clear")
                               for start in ("home", "velocity"))
                history = {stage: set() for stage in ("release", "s02", "s03", "s04", "s05", "ess09", "ess10", "s13", "s14")}
                for name, item in self.companion.items():
                    stage = name.partition("-")[0]
                    history[stage if stage in history else "release"].add(item["case"])
                self.assertEqual(history, {"release": release, "s02": interrupts | comparisons, "s03": actions,
                                           "ess09": {"comm-persistence S0"}, "ess10": {"bench_multi D2", "bench_multi D3"},
                                           "s13": {"L1"}, "s14": {"guard_check"},
                                           "s04": {"home 33 30 30 100 zero", "home restore SNAPSHOT_ID"},
                                           "s05": {"limits L1 L4", "limits L2", "limits L3", "limits L3 L4",
                                                   "limits L1 L2 L3 L4", "limits L5a", "limits S4", "home restore SNAPSHOT_ID"}})
                s0 = self.companion["ess09-s0-drive1"]
                self.assertEqual((s0["drive"], s0["level"], s0["verdict"]), (1, "read back", "PASS"))
                self.assertEqual(s0["keys"], ["save_parameters:persistence begin save#S0"])
                for case, keys in (
                    ("d2", ["bounded_discovery:DRIVER_MODEL", "bounded_discovery:discover"]),
                    ("d3", ["bounded_discovery:discover#D3"]),
                ):
                    scan = self.companion[f"ess10-{case}-active-tuple"]
                    self.assertEqual((scan["drive"], scan["level"], scan["verdict"]), (1, "drive-reported", "PASS"))
                    self.assertEqual(scan["keys"], keys)
                l1 = self.companion["s13-L1-4-unavailable"]
                self.assertEqual((l1["level"], l1["drive"], l1["verdict"]), ("local", 4, "REFUSED"))
                for address in (1, 2, 4):
                    guard = self.companion[f"s14-guard-{address}"]
                    self.assertEqual((guard["level"], guard["drive"], guard["verdict"]), ("local", address, "PASS"))
                for sign in ("positive", "negative"):
                    held = self.companion["s05-held-" + sign]
                    self.assertEqual((held["drive"], held["level"], held["verdict"]), (4, "local", "REFUSED"))
                    flag = self.companion["s05-flag-" + sign]
                    self.assertEqual((flag["drive"], flag["level"], flag["verdict"]), (4, "drive-reported", "PASS"))
                    repeat = self.companion["s05-repeat-flag-" + sign]
                    self.assertEqual((repeat["keys"], repeat["level"], repeat["verdict"]),
                                     (flag["keys"], "drive-reported", "PASS"))
                for trial in ("s05-s4", "s05-restore"):
                    self.assertEqual(self.companion[trial]["verdict"], "FAIL")
                restore = self.companion["s05-repeat-restore"]
                self.assertEqual((restore["drive"], restore["level"], restore["verdict"]), (4, "read back", "PASS"))
                self.assertEqual(self.companion["s05-edges"]["level"], "controller-timestamped")
                for case in ("L5b", "S5"):
                    self.assertIn("exclusion", self.cases["variants"]["io_settings_write:InputFunction.POSITION_MOVE#" + case])
                for name, verdict in (("eh", "PASS"), ("ah", "FAIL"), ("ah2", "PASS")):
                    home = self.companion[f"s04-{name}-home"]
                    restore = self.companion[f"s04-{name}-restore"]
                    self.assertEqual((home["drive"], home["level"], home["verdict"]), (4, "drive-reported", verdict))
                    self.assertEqual((restore["drive"], restore["level"], restore["verdict"]), (4, "read back", "PASS"))
                for name, verdict in (("r2a", "FAIL"), ("r2ar", "FAIL"), ("ah", "FAIL"), ("ah2", "PASS"),
                                      ("o8", "INDETERMINATE"), ("o8r", "PASS")):
                    self.assertEqual(self.companion["s03-" + name]["verdict"], verdict)
                for name, level in (("zero", "drive-reported"), ("zero-ack", "acknowledged"), ("expired", "local")):
                    trial = self.companion["s03-" + name]
                    self.assertEqual((trial["drive"], trial["level"]), (4, level))
                self.assertIn("exclusion", self.cases["variants"]["clear_position:position-clear"])
                self.assertEqual(self.companion["s02-stopfast_relativenegative"]["verdict"], "FAIL")
                self.assertEqual(self.companion["s02-repeat_stopfast_relativenegative"]["verdict"], "PASS")
                self.assertEqual(self.companion["s02-I3K-4"]["verdict"], "FAIL")
                self.assertEqual(self.companion["s02-I3K-4-sent"]["verdict"], "PASS")
                self.assertEqual(self.companion["s02-I3N-1-sent"]["verdict"], "INDETERMINATE")
                self.assertEqual(self.companion["s02-I4-7"]["verdict"], "FAIL")
                self.assertEqual(self.companion["s02-I4-7-edge"]["verdict"], "PASS")
            pair_checks = {"finite_position_staging:POSITION_PULSES#" + suffix
                           for suffix in ("pair-readback", "pair-restore")}
            by_variant = {row["variant"]: row for row in rows}
            for key in pair_checks | self.pair_keys:
                self.assertIn("exclusion", self.cases["variants"][key])
                row = by_variant[key]
                self.assertEqual((row["software"], row["owner"], row["gate"], row["verdict"]),
                                 ("IMPLEMENTED", "12", "G2", "NOT_RUN"))
            summary = matrix.operations(rows)
            self.assertEqual(summary["save_parameters"], "PARTIAL" if image == "arduino" else "NOT_RUN")
            self.assertEqual(summary["position_target_pair"], "NOT_RUN")
            self.assertEqual(summary["position_target_pair_settle"], "NOT_RUN")
            saved = matrix.load(self.root / (image + "_matrix.json"))
            self.assertEqual(saved, dict(rows=rows, operations=summary, problems=[]))
            self.assertEqual(matrix.markdown(rows), (self.root / (image + "_matrix.md")).read_text(encoding="utf-8"))
            self.assertEqual(summary["stored_start_speed_write"], "NOT_RUN")
            self.assertEqual(summary["move_relative"], "FAIL" if image == "arduino" else "NOT_RUN")
            self.assertTrue(all(r["verdict"] == "NOT_RUN" for r in rows if r["case"] == "B08"))


if __name__ == "__main__":
    unittest.main()
