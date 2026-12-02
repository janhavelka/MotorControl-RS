"""Verify the LC57BK source denominator and the boundaries of its generated access table."""
import copy
import io
import json
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
import re
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import check_lc57_operations as inventory
import generate_lc57_registers as generator


class PublishedVectors(unittest.TestCase):
    def test_cpp_fixtures_match_every_published_frame(self):
        source = (inventory.ROOT / "test/lc57_codec_test.cpp").read_text(encoding="utf-8")
        ledger = inventory.ROOT / "docs/reference/lichuan_lc57bk_rs485_vectors.json"
        vectors = json.loads(ledger.read_text(encoding="utf-8"))["vectors"]
        expected = {v["id"]: bytes.fromhex(v["published_hex"]) for v in vectors}
        self.assertEqual(len(expected), 21)
        declarations = re.findall(r"constexpr uint8_t manual_(\w+)\[\] = \{([^}]+)\};", source)
        self.assertEqual(len(declarations), len(expected))
        fixtures = {name: bytes(int(v.strip(), 16) for v in values.split(","))
                    for name, values in declarations}
        self.assertEqual(fixtures, expected)


class OperationInventory(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ledger = inventory.load_ledger()

    def reject_policy(self, field, addition):
        changed = copy.deepcopy(self.ledger)
        changed["wire_policy"][field].append(addition)
        with self.assertRaises(ValueError):
            inventory.check(changed)

    def test_unknown_function_and_broadcast(self):
        self.reject_policy("functions", 4)
        changed = copy.deepcopy(self.ledger)
        changed["wire_policy"]["unicast"][0] = 0
        with self.assertRaises(ValueError):
            inventory.check(changed)

    def test_scalar_write_exclusions(self):
        for address in (0x0031, 0x0317, 0x2601, 0x2602, 0x0008, 0x03F0, 0x03F1,
                        0x2402, 0x0036, *range(0x2403, 0x2409)):
            with self.subTest(address=hex(address)):
                self.reject_policy("fc06_settings", address)

    def test_reads_cannot_cross_boundaries_or_split_pairs(self):
        for start, count in ((0x0317, 3), (0x2606, 3), (0x0313, 1),
                             (0x0312, 3), (0x2400, 2), (0x2409, 10), (0xFFFF, 2)):
            with self.subTest(start=hex(start), count=count):
                self.reject_policy("fc03_windows", [start, count])

    def test_writes_require_exact_reviewed_shapes(self):
        for start, count in ((0x2601, 1), (0x2602, 1), (0x2600, 8),
                             (0x2403, 6), (0x240C, 6), (0x240D, 3)):
            with self.subTest(start=hex(start), count=count):
                self.reject_policy("fc10_table_windows", [start, count])

    def test_table_window_cannot_be_promoted_to_published_example(self):
        changed = copy.deepcopy(self.ledger)
        policy = changed["wire_policy"]
        window = [0x2608, 6]
        policy["fc10_table_windows"].remove(window)
        policy["fc10_example_windows"].append(window)
        with self.assertRaises(ValueError):
            inventory.check(changed)

    def test_disputed_position_n_start_is_guarded(self):
        changed = copy.deepcopy(self.ledger)
        trigger = next(entry for entry in changed["wire_policy"]["fc06_actions"] if entry["address"] == 0x2402)
        trigger["values"].append(0x18)
        with self.assertRaises(ValueError):
            inventory.check(changed)

    def test_every_register_requires_named_source_coverage(self):
        changed = copy.deepcopy(self.ledger)
        for operation in changed["operations"]:
            if 0x0002 in operation["addresses"]:
                operation["addresses"].remove(0x0002)
        with self.assertRaises(ValueError):
            inventory.check(changed)

    def test_source_citation_and_hardware_claim(self):
        for field, value in (("sources", []), ("sources", [{"source_id": "LC-USER", "pdf_page": 21}]),
                             ("issue_ids", ["LC-D20"]), ("hardware", "TESTED")):
            with self.subTest(field=field):
                changed = copy.deepcopy(self.ledger)
                changed["operations"][0][field] = value
                with self.assertRaises(ValueError):
                    inventory.check(changed)

    def test_issue_disposition_and_model_revision(self):
        changed = copy.deepcopy(self.ledger)
        del changed["issue_dispositions"]["LC-D02"]
        with self.assertRaises(ValueError):
            inventory.check(changed)
        changed = copy.deepcopy(self.ledger)
        models = changed["profile"]["listing_candidates"]
        models[models.index("LC57BK-RC-82N220")] = "LC57BK-RC-82N230"
        with self.assertRaises(ValueError):
            inventory.check(changed)

    def test_prose_operations_stay_in_coverage(self):
        for name in ("software_baud", "pause", "resume"):
            with self.subTest(operation=name):
                changed = copy.deepcopy(self.ledger)
                changed["operations"] = [op for op in changed["operations"] if op["id"] != name]
                with self.assertRaises(ValueError):
                    inventory.check(changed)

    def test_native_method_and_terminal_choices_stay_in_coverage(self):
        for name, choice in (("home_method", "19"), ("input_functions", "45"),
                             ("output_functions", "19"), ("fault_detection", "13"), ("status", "2")):
            with self.subTest(operation=name, choice=choice):
                changed = copy.deepcopy(self.ledger)
                op = next(op for op in changed["operations"] if op["id"] == name)
                del op["choices"][choice]
                with self.assertRaises(ValueError):
                    inventory.check(changed)

    def test_generator_check_detects_drift_without_rewriting(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "Access.h"
            catalogue = path.with_name("RegisterTable.inc")
            bench = path.with_name("_bench_lc57_access.py")
            with mock.patch.object(generator, "OUTPUT", path), mock.patch.object(generator, "CATALOGUE", catalogue), \
                    mock.patch.object(generator, "BENCH_ACCESS", bench), \
                    redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
                self.assertEqual(generator.main([]), 0)
                self.assertEqual(generator.main(["--check"]), 0)
                for artifact in (path, catalogue, bench):
                    with self.subTest(artifact=artifact.name):
                        original = artifact.read_bytes()
                        stale = original + b"// stale\n"
                        artifact.write_bytes(stale)
                        self.assertEqual(generator.main(["--check"]), 1)
                        self.assertEqual(artifact.read_bytes(), stale)
                        artifact.write_bytes(original)


class PublicCodecCoverage(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ledger = inventory.load_ledger()

    def test_only_callable_subsets_have_api_and_native_evidence(self):
        implemented = {op["id"] for op in self.ledger["operations"] if op.get("implementation") == "IMPLEMENTED"}
        self.assertEqual(implemented, {"read_words", "write_word", "write_words", "exception_codes", "probe", "scan",
                                      "status", "command_position", "speed_feedback", "stationary",
                                      "emergency_stop", "alarm_reset", "zero_position", "position_rearm",
                                      "jog_start", "jog_stop", "segment_successor", "half_current", "motor_identification",
                                      "direction_level", "subdivision", "motor_currents", "encoder_lines", "loop_mode",
                                      "loop_gains", "fir_filter", "vibration", "arrival_threshold", "input_polarity",
                                      "output_polarity", "input_filters", "input_functions", "output_functions", "output_extension",
                                      "home_timeout", "power_on_home", "brake_delays", "clear_alarm_on_enable", "stop_times"})
        partial = {op["id"] for op in self.ledger["operations"] if op.get("implementation") == "PARTIAL"}
        self.assertEqual(partial, {"default_enable", "fault_detection", "following_error", "input_states", "output_states", "feedback_position",
                                  "segment_records", "segment_position_mode", "jog_profile",
                                  "home_parameters", "home_method", "home_start", "segment_start", "position_target", "pause",
                                  "speed_segment_positive", "speed_segment_negative", "software_address", "save", "factory_restore"})
        for name, updates in (("read_words", {"api": "position_words"}),
                              ("probe", {"implementation": "IMPLEMENTED", "native": "PASS", "api": "read_words"}),
                              ("probe", {"cli": "lc57 scan"}), ("identity", {"cli": "lc57 probe"}),
                              ("write_words", {"hardware": "PASS"}), ("write_word", {"cli": "lc57 write"}),
                              ("status", {"api": "read_config"}), ("subdivision", {"implementation": "PARTIAL"}),
                              ("stationary", {"hardware": "PASS"}), ("identity", {"api": "read_state"}),
                              ("jog_stop", {"api": "position_native"}), ("resume", {"api": "jog_native"}),
                              ("emergency_stop", {"api": "alarm_reset"}), ("zero_position", {"hardware": "PASS"}),
                              ("segment_start", {"api": "position_native"}), ("input_functions", {"implementation": "PARTIAL"}),
                              ("automatic_path", {"api": "segment_start"}), ("speed_segment_positive", {"hardware": "PASS"}),
                              ("home_parameters", {"api": "read_home"}), ("home_start", {"hardware": "PASS"}),
                              ("home_method", {"implementation": "IMPLEMENTED"})):
            with self.subTest(operation=name, updates=updates):
                changed = copy.deepcopy(self.ledger)
                next(op for op in changed["operations"] if op["id"] == name).update(updates)
                with self.assertRaises(ValueError):
                    inventory.check(changed)

    def test_native_scalar_fields_cover_the_stage_09_ledger(self):
        routes = (inventory.MOTOR_SETTING_OPERATIONS | inventory.TUNING_OPERATIONS |
                  inventory.IO_OPERATIONS | inventory.PROTECTION_OPERATIONS)
        expected = {address for operation in self.ledger["operations"]
                    if operation["id"] in routes or operation["id"] in ("default_enable", "software_address")
                    for address in operation["addresses"]}
        source = (inventory.ROOT / "src/profiles/lichuan_lc57bk_rs485/NativeSettings.cpp").read_text(encoding="utf-8")
        fields = re.findall(r'\{Field::(\w+), "([a-z0-9-]+)", (0x[0-9A-Fa-f]+),', source)
        self.assertEqual({int(address, 16) for _, _, address in fields}, expected)
        self.assertEqual(len(fields), len({field for field, _, _ in fields}))
        self.assertEqual(len(fields), len({name for _, name, _ in fields}))

    def test_unclassified_and_missing_lc_declarations(self):
        header = inventory.PUBLIC / "Codec.h"
        original = Path.read_text
        for missing in (True, False):
            with self.subTest(missing=missing):
                def changed_header(path, *args, **kwargs):
                    source = original(path, *args, **kwargs)
                    if path != header:
                        return source
                    if missing:
                        return source.replace("parseWriteSingleRegister(", "renamedWriteParser(")
                    return source + "\nbool uncatalogued() noexcept;\n"

                with mock.patch.object(Path, "read_text", changed_header):
                    with self.assertRaisesRegex(ValueError, "LC57BK public functions"):
                        inventory.check_public_surface(self.ledger["public_surface"])

    def test_producing_api_and_executed_native_cases(self):
        for changes in ({"symbols": ["isDocumentedRejection"]}, {"header": "../ess_rs/Codec.h"},
                        {"test": "test/codec_test.cpp"}, {"cases": ["requestPolicyTypo"]},
                        {"cases": ["exceptions"]}):
            with self.subTest(changes=changes):
                surface = copy.deepcopy(self.ledger["public_surface"])
                surface["position_words"].update(changes)
                with self.assertRaises(ValueError):
                    inventory.check_public_surface(surface)

        original = Path.read_text
        def skipped_case(path, *args, **kwargs):
            source = original(path, *args, **kwargs)
            if path.name == "lc57_codec_test.cpp":
                return source.replace("    exceptions();", "    // exceptions();")
            return source

        with mock.patch.object(Path, "read_text", skipped_case):
            with self.assertRaisesRegex(ValueError, "no executed native test case exceptions"):
                inventory.check_public_surface(self.ledger["public_surface"])


if __name__ == "__main__":
    unittest.main()
