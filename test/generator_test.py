"""Reject corrupt audited gap metadata before generating an access policy."""
import copy
import importlib.util
import json
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("catalogue", ROOT / "scripts/generate_ess_registers.py")
catalogue = importlib.util.module_from_spec(spec)
spec.loader.exec_module(catalogue)
SOURCE = json.loads(catalogue.LEDGER.read_text(encoding="utf-8"))


class GapValidation(unittest.TestCase):
    def rejected(self, change):
        data = copy.deepcopy(SOURCE)
        change(data["address_coverage"])
        with self.assertRaises(ValueError):
            catalogue.validate(data, catalogue.expand(data))

    def test_complete_span(self):
        occupied = catalogue.validate(SOURCE, catalogue.expand(SOURCE))
        self.assertEqual(len(occupied), 242)

    def test_missing_gap(self):
        self.rejected(lambda coverage: coverage["gaps"].pop())

    def test_overlapping_register(self):
        self.rejected(lambda coverage: coverage["gaps"][0].update(first="0x0000"))

    def test_duplicate_gap(self):
        self.rejected(lambda coverage: coverage["gaps"].append(coverage["gaps"][0]))

    def test_bad_gap_count(self):
        self.rejected(lambda coverage: coverage.update(gap_words=77))

    def test_gap_outside_map(self):
        self.rejected(lambda coverage: coverage["gaps"][-1].update(last="0xFFFF"))

    def test_missing_reserved_word(self):
        self.rejected(lambda coverage: coverage["explicit_reserved"].pop())

    def test_unspecified_access_is_distinct(self):
        self.rejected(lambda coverage: coverage.update(access_unspecified=[]))


class WriteWindowValidation(unittest.TestCase):
    def rejected(self, change):
        data = copy.deepcopy(SOURCE)
        change(data)
        with self.assertRaises(ValueError):
            catalogue.validate(data, catalogue.expand(data))

    def test_exact_source_windows(self):
        # Four documented windows, the soft-limit pairs (wired bench 10) and the
        # sixteen stored PT target pairs (wired bench 13 W0a), all D10.
        pt_targets = {("0x%04X" % (0x0060 + 6 * n), 2) for n in range(16)}
        self.assertEqual({(w["start"], w["count"]) for w in SOURCE["write_multiple_windows"]},
                         {("0x0024", 2), ("0x0021", 5), ("0x001D", 3), ("0x0031", 6), ("0x0037", 2), ("0x0039", 2)} |
                         pt_targets)

    def test_hexadecimal_address_is_never_emitted_as_octal(self):
        data = copy.deepcopy(SOURCE)
        data["write_multiple_windows"][0]["start"] = "0024"
        rows = catalogue.expand(data)
        catalogue.validate(data, rows)
        self.assertEqual(catalogue.access_header(data, rows), catalogue.access_header(SOURCE, rows))

    def test_catalogue_and_access_use_same_hexadecimal_addresses(self):
        data = copy.deepcopy(SOURCE)
        for row in data["registers"]:
            row["address"] = row["address"].removeprefix("0x")
        for group in data["indexed_groups"]:
            for instance in group["instances"]:
                instance["base"] = instance["base"].removeprefix("0x")
        rows = catalogue.expand(data)
        catalogue.validate(data, rows)
        original = catalogue.expand(SOURCE)
        self.assertEqual(catalogue.registers_header(rows), catalogue.registers_header(original))
        self.assertEqual(catalogue.source_file(data, rows), catalogue.source_file(SOURCE, original))
        self.assertEqual(catalogue.access_header(data, rows), catalogue.access_header(SOURCE, original))

    def test_no_windows(self):
        self.rejected(lambda d: d.update(write_multiple_windows=[]))

    def test_duplicate_window(self):
        self.rejected(lambda d: d["write_multiple_windows"].append(d["write_multiple_windows"][0]))

    def test_nonwritable_reserved_and_gap_windows(self):
        for start, count in (("0x000A", 2), ("0x0024", 3), ("0x0060", 6), ("0xFFFF", 2)):
            with self.subTest(start=start, count=count):
                self.rejected(lambda d: d["write_multiple_windows"][0].update(start=start, count=count))

    def test_no_pair_splitting(self):
        for start, count in (("0x0024", 1), ("0x0025", 1), ("0x0021", 4), ("0x0031", 5),
                             ("0x0060", 1), ("0x0061", 1), ("0x0061", 2)):
            with self.subTest(start=start, count=count):
                self.rejected(lambda d: d["write_multiple_windows"][0].update(start=start, count=count))

    def test_bounded_integer_count(self):
        for count in (0, -1, True, "2", 124):
            with self.subTest(count=count):
                self.rejected(lambda d: d["write_multiple_windows"][0].update(count=count))

    def test_source_and_atomicity_not_invented(self):
        for change in (dict(pages=[]), dict(pages=[80]), dict(evidence=""), dict(evidence=" "),
                       dict(evidence=8), dict(partial_application="ATOMIC")):
            with self.subTest(change=change):
                self.rejected(lambda d: d["write_multiple_windows"][0].update(change))

    def test_pt_target_pairs_are_production_windows(self):
        # Wired bench 13 W0a promoted the PT pairs; no experiment table remains.
        rows = catalogue.expand(SOURCE)
        header = catalogue.access_header(SOURCE, rows)
        self.assertNotIn("Experiment", header.split("isExperimentRead")[0])
        production = header.split("canWriteMultiple")[1].split("hasWriteMultipleCount")[0]
        for n in range(16):
            self.assertIn("(start == 0x%04X && count == 2)" % (0x0060 + 6 * n), production)
            self.assertNotIn("(start == 0x%04X && count == 6)" % (0x0060 + 6 * n), production)

    def test_experiment_key_refused(self):
        # A new experiment window needs a new decision and its own builder.
        self.rejected(lambda d: d.update(experiment_windows=[]))

    def test_missing_pair_disposition(self):
        self.rejected(lambda d: next(r for r in d["registers"] if r["name"] == "HOMING_OFFSET").pop("write_constraint"))
        self.rejected(lambda d: next(g for g in d["indexed_groups"] if g["name"] == "POSITION_SEGMENT")["templates"][0].pop("write_constraint"))


class ExperimentReadValidation(unittest.TestCase):
    """D8 read-only windows stay exact and never widen ordinary access."""

    def rejected(self, change):
        data = copy.deepcopy(SOURCE)
        change(data)
        with self.assertRaises(ValueError):
            catalogue.validate(data, catalogue.expand(data))

    def test_ledger_window_and_outputs(self):
        self.assertEqual([(w["start"], w["count"], w["decision"]) for w in SOURCE["experiment_reads"]],
                         [("0x003B", 2, "D8")])
        rows = catalogue.expand(SOURCE)
        header = catalogue.access_header(SOURCE, rows)
        self.assertIn("(start == 0x003B && count == 2)", header.split("isExperimentRead")[1])
        flags = catalogue.access_flags(rows)
        self.assertEqual((flags[0x003B], flags[0x003C]), (0, 0))
        self.assertIn("EXPERIMENT_READS = ((59, 2),)", catalogue.bench_access(SOURCE, rows))

    def test_only_unspecified_documented_words(self):
        for start, count in (("0x0000", 1), ("0x003A", 2), ("0x003B", 3), ("0x003D", 1), ("0x0122", 2),
                             ("0x00BF", 1), ("0xFFFF", 1)):
            with self.subTest(start=start, count=count):
                self.rejected(lambda d: d["experiment_reads"][0].update(start=start, count=count))

    def test_decision_source_and_bounds(self):
        for change in (dict(decision="D4"), dict(pages=[]), dict(pages=[80]), dict(evidence=" "),
                       dict(count=0), dict(count=17), dict(count=True)):
            with self.subTest(change=change):
                self.rejected(lambda d: d["experiment_reads"][0].update(change))
        self.rejected(lambda d: d["experiment_reads"].append(d["experiment_reads"][0]))


if __name__ == "__main__":
    unittest.main()
