"""Failure gates must reject absent/empty checks rather than report PASS."""
import importlib.util
import copy
import json
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile
from unittest import mock

spec = importlib.util.spec_from_file_location("verify", Path(__file__).resolve().parents[1] / "scripts/verify.py")
verify = importlib.util.module_from_spec(spec)
spec.loader.exec_module(verify)


class VerificationFailures(unittest.TestCase):
    def test_packaged_codecs_link_without_catalogues(self):
        ess = "MotorControlRS::ESS_RS::"
        lc = "MotorControlRS::Lichuan_LC57BK_RS485::"
        tl = "MotorControlRS::Lichuan_TL57_RS485::"
        builders = ess + "buildProbe()\n" + lc + "buildWriteMultipleRegisters()\n" + tl + "buildWriteMultipleRegisters()"
        verify.check_codec_link(b"", builders)
        for label in (b"DRIVER_MODEL", b"Half-current delay", b"position_slot_15_target_high"):
            with self.subTest(label=label), self.assertRaisesRegex(RuntimeError, "catalogue strings"):
                verify.check_codec_link(label, builders)
        for profile in (ess, lc, tl):
            with self.subTest(profile=profile), self.assertRaisesRegex(RuntimeError, "catalogue symbols"):
                verify.check_codec_link(b"", builders + "\n" + profile + "findRegister(unsigned short)")
            with self.subTest(missing=profile), self.assertRaisesRegex(RuntimeError, "did not link"):
                verify.check_codec_link(b"", builders.replace(profile, "Other::"))

    def inventory(self, root):
        (root / "test").mkdir()
        (root / "test/foo_test.py").touch()
        (root / "test/foo_test.cpp").touch()
        build = root / "build"
        suffix = ".exe" if verify.os.name == "nt" else ""
        tests = [{"name": name, "command": [str(build / (binary + suffix))]} for name, binary in
                 [("foo", "foo_test"), ("units_preview", "units_preview"),
                  *[(n, n + "_test") for n in verify.SHARED_NATIVE]]]
        tests.append({"name": "foo_python", "command": [sys.executable, str(root / "test/foo_test.py")]})
        for name, script, args in (("version_generated", "generate_version.py", ["check"]),
                ("registers_generated", "generate_ess_registers.py", ["--check"]),
                ("lc57_registers_generated", "generate_lc57_registers.py", ["--check"]),
                ("lc57_operations_inventory", "check_lc57_operations.py", []),
                ("repository_checks", "check_repository.py", []), ("operations_inventory", "check_ess_operations.py", [])):
            tests.append({"name": name, "command": [sys.executable, str(root / "scripts" / script), *args]})
        return {"tests": tests}, build

    def test_missing_input(self):
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaisesRegex(RuntimeError, "missing required"):
                verify.require_file(Path(directory) / "generator.py")

    def test_quick_and_full_stop_on_failed_bundle_before_build(self):
        scripts = verify.ROOT / "scripts"
        bundles = [("offline-contrasts", "prepare_serial_contrasts.py"),
                   ("offline-lichuan-lc57bk", "prepare_lichuan_references.py"),
                   ("offline-lichuan-tl57", "prepare_lichuan_tl57_references.py")]
        for mode in ("quick", "full"):
            with self.subTest(mode=mode), tempfile.TemporaryDirectory() as directory:
                output = Path(directory) / "output"
                with mock.patch.object(verify, "tool"), mock.patch.object(
                        verify.subprocess, "check_output", return_value="ctest version 3.26"), mock.patch.object(
                        verify.subprocess, "run", side_effect=[mock.Mock(returncode=code) for code in (0, 0, 1)]):
                    self.assertEqual(verify.main(["--mode", mode, "--build-dir", str(output)]), 1)
                summary = json.loads((output / "summary.json").read_text(encoding="utf-8"))
                self.assertEqual(summary["status"], "FAIL")
                self.assertEqual([item["check"] for item in summary["checks"]], [name for name, _ in bundles])
                self.assertEqual([item["exit"] for item in summary["checks"]], [0, 0, 1])
                for item, (_, script) in zip(summary["checks"], bundles):
                    command = json.loads((output / item["log"]).read_text(encoding="utf-8").splitlines()[0])
                    self.assertEqual(command, [sys.executable, str(scripts / script), "--check"])

    def test_offline_reference_inputs_are_required(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            scripts = root / "scripts"
            scripts.mkdir()
            inputs = [scripts / filename for filename in ("prepare_serial_contrasts.py",
                      "prepare_lichuan_references.py", "prepare_lichuan_tl57_references.py",
                      "_lichuan_reference_tools.py", "_lichuan_sources.py")]
            for path in inputs:
                path.touch()
            verification = verify.Verification(root, root / "output")
            with mock.patch.object(verification, "run"):
                for path in inputs:
                    with self.subTest(missing=path.name):
                        path.unlink()
                        with self.assertRaisesRegex(RuntimeError, "missing required"):
                            verification.offline_references()
                        path.touch()

    def test_unregistered_suite(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            listing, build = self.inventory(root)
            (root / "test/extra_test.py").touch()
            with self.assertRaisesRegex(RuntimeError, "unregistered Python"):
                verify.check_inventory(root, listing, build)

    def test_no_tests(self):
        with self.assertRaisesRegex(RuntimeError, "no tests"):
            verify.check_inventory(Path("."), {"tests": []}, Path("build"))

    def test_similar_name_does_not_register_test(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            listing, build = self.inventory(root)
            next(t for t in listing["tests"] if t["name"] == "foo_python")["command"][1] = str(root / "test/prefix_foo_test.py")
            with self.assertRaisesRegex(RuntimeError, "unregistered Python"):
                verify.check_inventory(root, listing, build)

    def test_shared_native_fixtures_are_required(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            listing, build = self.inventory(root)
            for name in verify.SHARED_NATIVE:
                with self.subTest(name=name):
                    missing = copy.deepcopy(listing)
                    missing["tests"] = [t for t in missing["tests"] if t["name"] != name]
                    with self.assertRaisesRegex(RuntimeError, "missing or wrong native test"):
                        verify.check_inventory(root, missing, build)
                    wrong = copy.deepcopy(listing)
                    next(t for t in wrong["tests"] if t["name"] == name)["command"] = ["echo"]
                    with self.assertRaisesRegex(RuntimeError, "missing or wrong native test"):
                        verify.check_inventory(root, wrong, build)

    def test_hil_requires_both_native_owners_in_order(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            listing, build = self.inventory(root)
            script = root / "test/hil_campaign_test.py"
            script.touch()
            suffix = ".exe" if verify.os.name == "nt" else ""
            fixtures = [str(build / (name + suffix)) for name in ("hil_arduino", "hil_idf")]
            command = [sys.executable, str(script)]
            listing["tests"].append({"name": "hil_campaign", "command": command})
            for args in ([], fixtures[::-1], fixtures[:1] * 2):
                command[2:] = args
                with self.subTest(args=args), self.assertRaisesRegex(RuntimeError, "HIL campaign"):
                    verify.check_inventory(root, listing, build)
            command[2:] = fixtures
            verify.check_inventory(root, listing, build)

    def test_persistence_harness_requires_both_frontends(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            listing, build = self.inventory(root)
            script = root / "test/persistence_harness_test.py"
            script.touch()
            suffix = ".exe" if verify.os.name == "nt" else ""
            fixtures = [str(build / (name + suffix)) for name in
                        ("persistence_app_test", "idf_persistence_app_test")]
            command = [sys.executable, str(script)]
            listing["tests"].append({"name": "persistence_harness", "command": command})
            for args in ([], ["--fixtures", fixtures[0]], ["--fixtures", fixtures[0], fixtures[0]]):
                command[2:] = args
                with self.subTest(args=args), self.assertRaisesRegex(RuntimeError, "persistence_harness"):
                    verify.check_inventory(root, listing, build)
            command[2:] = ["--fixtures", *fixtures]
            verify.check_inventory(root, listing, build)

    def test_lc57_parity_requires_distinct_frontends(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            listing, build = self.inventory(root)
            script = root / "test/lc57_console_parity_test.py"
            script.touch()
            suffix = ".exe" if verify.os.name == "nt" else ""
            args = [str((build / (name + suffix)).resolve()) for name in
                    ("lc57_app_test", "idf_lc57_app_test", "lc57_segments_test", "idf_lc57_segments_test",
                     "lc57_settings_test", "idf_lc57_settings_test", "lc57_homing_test", "idf_lc57_homing_test",
                         "lc57_motor_settings_test", "idf_lc57_motor_settings_test",
                         "lc57_tuning_test", "idf_lc57_tuning_test", "lc57_io_test", "idf_lc57_io_test",
                         "lc57_protection_test", "idf_lc57_protection_test",
                         "lc57_persistence_test", "idf_lc57_persistence_test", "lc57_communication_test", "idf_lc57_communication_test",
                         "lc57_scan_test", "idf_lc57_scan_test")]
            command = [sys.executable, str(script), *args]
            entry = {"name": "lc57_console_parity", "command": command}
            listing["tests"].append(entry)
            verify.check_inventory(root, listing, build)
            for bad in (args[:2], args[::-1], [*args[:-1], args[-2]], args[:3] + args[4:]):
                entry["command"] = command[:2] + bad
                with self.assertRaisesRegex(RuntimeError, "wrong LC57 application fixtures"):
                    verify.check_inventory(root, listing, build)

    def test_host_requires_both_frontends_for_each_fixture(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            listing, build = self.inventory(root)
            script = root / "test/bench_probe_test.py"
            script.touch()
            suffix = ".exe" if verify.os.name == "nt" else ""
            args = ["--position-interrupt-fixtures", *[str(build / (name+suffix)) for name in
                    ("position_interrupt_app_test", "idf_position_interrupt_app_test")]]
            args += ["--stop-recovery-fixtures", *[str(build / (name+suffix)) for name in
                     ("stop_path_app_test", "idf_stop_path_app_test", "velocity_app_test", "idf_velocity_app_test")]]
            args += ["--profile-stage-fixtures", *[str(build / (name+suffix)) for name in
                     ("motion_profile_app_test", "idf_motion_profile_app_test")]]
            args += ["--target-pair-fixtures", *[str(build / (name+suffix)) for name in
                     ("motion_profile_app_test", "idf_motion_profile_app_test")]]
            args += ["--group-member-fixtures", *[str(build / (name+suffix)) for name in
                     ("group_app_test", "idf_group_app_test")]]
            entry = {"name": "bench_probe", "command": [sys.executable, str(script), *args]}
            listing["tests"].append(entry)
            verify.check_inventory(root, listing, build)
            invalid_args = [[], args[:3], args[1:], [args[0], args[2], args[1], *args[3:]],
                            [*args[:4], args[5], args[4], *args[6:]], [*args[:-1], args[-2]],
                            [*args[:12], args[13], args[12], *args[14:]]]
            invalid_args += [args[:i] + args[i+1:] for i in range(len(args))]
            for invalid in invalid_args:
                entry["command"] = [sys.executable, str(script), *invalid]
                with self.subTest(args=invalid), self.assertRaisesRegex(RuntimeError, "wrong interruption, stop, profile, target pair or group fixtures"):
                    verify.check_inventory(root, listing, build)

    def test_required_command_identity_and_modes(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            listing, build = self.inventory(root)
            self.assertEqual(verify.check_inventory(root, listing, build), len(listing["tests"]))
            for name, command in (("foo", [str(build / "other_test")]),
                    ("foo_python", ["echo", str(root / "test/foo_test.py")]),
                    ("foo_python", [sys.executable, "-O", str(root / "test/foo_test.py")]),
                    ("foo_python", [sys.executable, str(root / "test/foo_test.py"), "-k", "one_case"]),
                    ("version_generated", [sys.executable, str(root / "scripts/generate_version.py")]),
                    ("registers_generated", [sys.executable, str(root / "scripts/generate_ess_registers.py")]),
                    ("lc57_registers_generated", [sys.executable, str(root / "scripts/generate_lc57_registers.py")]),
                    ("lc57_operations_inventory", [sys.executable, str(root / "scripts/check_ess_operations.py")]),
                    ("repository_checks", [sys.executable, str(root / "scripts/check_repository.py"), "--section", "metadata"]),
                    ("version_generated", [sys.executable, str(root / "elsewhere/generate_version.py"), "check"])):
                changed = copy.deepcopy(listing)
                next(t for t in changed["tests"] if t["name"] == name)["command"] = command
                with self.subTest(name=name, command=command), self.assertRaises(RuntimeError):
                    verify.check_inventory(root, changed, build)
            listing["tests"].append(copy.deepcopy(listing["tests"][0]))
            with self.assertRaisesRegex(RuntimeError, "duplicate"):
                verify.check_inventory(root, listing, build)

    def test_per_test_optimization_override(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            listing, build = self.inventory(root)
            test = next(t for t in listing["tests"] if t["name"] == "foo_python")
            for name, value in (("ENVIRONMENT", ["PYTHONOPTIMIZE=1"]),
                                ("ENVIRONMENT_MODIFICATION", ["PYTHONOPTIMIZE=set:1"]),
                                ("ENVIRONMENT", ["pythonoptimize=1"]),
                                ("ENVIRONMENT_MODIFICATION", ["pythonoptimize=set:1"])):
                test["properties"] = [{"name": name, "value": value}]
                with self.subTest(name=name), self.assertRaisesRegex(RuntimeError, "PYTHONOPTIMIZE"):
                    verify.check_inventory(root, listing, build)

    def test_exit_failure_cannot_be_relabelled_pass(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            listing, build = self.inventory(root)
            for name, value in (("WILL_FAIL", True), ("PASS_REGULAR_EXPRESSION", [".*"])):
                listing["tests"][0]["properties"] = [{"name": name, "value": value}]
                with self.subTest(name=name), self.assertRaisesRegex(RuntimeError, "exit-code failure"):
                    verify.check_inventory(root, listing, build)

    def test_archive_bytes_and_members_before_extraction(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            stage = root / "stage"
            stage.mkdir()
            (stage / "private.h").write_bytes(b"required private helper")
            archive, extracted = root / "core.zip", root / "extracted"
            for entries in ([], [("private.h", b"different")], [("../escaped", b"bad")],
                            [("private.h", b"required private helper"), ("extra", b"unexpected")]):
                with zipfile.ZipFile(archive, "w") as package:
                    for name, content in entries:
                        package.writestr(name, content)
                with self.subTest(entries=entries), self.assertRaises(RuntimeError):
                    verify.unpack_core(archive, stage, extracted)
                self.assertFalse(extracted.exists())
            with zipfile.ZipFile(archive, "w") as package:
                package.writestr("private.h", b"required private helper")
            verify.unpack_core(archive, stage, extracted)
            self.assertEqual((extracted / "private.h").read_bytes(), (stage / "private.h").read_bytes())

    def test_entrypoint_missing_check(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            with mock.patch.object(verify, "ROOT", root), mock.patch.object(verify, "tool", return_value="available"):
                self.assertEqual(verify.main(["--build-dir", str(root / "output")]), 1)
            self.assertFalse((root / "output").exists())

    def test_skips_and_zero_work(self):
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "LastTest.log"
            summary = "1/1 Test #1: smoke ................ Passed 0.01 sec\n"
            for text in ("OK (skipped=1)", "Ran 0 tests", "***Not Run", "***NotRun", "Skipped", "***Not Run (Disabled)", "DISABLED"):
                log.write_text(summary + text, encoding="utf-8")
                with self.assertRaisesRegex(RuntimeError, "skipped or empty"):
                    verify.check_test_log(log)
            for text in (summary, "1/1 Testing: smoke\nTest Passed.\n"):
                log.write_text(text, encoding="utf-8")
                verify.check_test_log(log)

    def test_missing_ctest_results(self):
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "LastTest.log"
            for text in ("", " \n\t", '["ctest", "--output-on-failure"]\n',
                         "Start testing: Nov 02 12:00\n---\nEnd testing: Nov 02 12:00\n",
                         "1/1 Test #1: smoke ................\n",
                         "1/1 Test #1: smoke ................ Passed\n",
                         "1/1 Test #1: Passed smoke\n",
                         "Ran 3 tests\nOK\n"):
                log.write_text(text, encoding="utf-8")
                with self.subTest(content=text), self.assertRaisesRegex(RuntimeError, "skipped or empty"):
                    verify.check_test_log(log)


if __name__ == "__main__":
    unittest.main()
