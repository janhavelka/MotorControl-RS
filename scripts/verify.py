#!/usr/bin/env python3
"""Fail-closed repository verification; full adds explicitly selected firmware builds."""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
import zipfile

ROOT = Path(__file__).resolve().parents[1]
# Native tests without a test/<name>_test.cpp of their own: four fixtures and the ESP-IDF
# startup variant of each shared application suite (the idf_${suite} loop in CMakeLists.txt).
SHARED_NATIVE = ("codec_independent", "probe_app_load", "host_app_enable_wait", "idf_app_enable_wait", *("idf_" + suite for suite in (
    "tl57_app", "tl57_scan", "lc57_app", "lc57_scan", "lc57_segments", "lc57_settings", "lc57_homing", "lc57_motor_settings",
    "lc57_tuning", "lc57_io", "lc57_protection", "lc57_persistence", "lc57_communication", "persistence_app", "move_app", "group_app",
    "position_interrupt_app", "simple_motion_app", "control_app", "velocity_app", "home_app", "motion_profile_app",
    "position_start_speed_app", "homing_auxiliary_app", "stop_path_app", "io_qualification_app", "fixture_wiring_app",
    "connected_setters_app", "input_start_app", "exception_read_app")))

OFFLINE_BUNDLES = (
    ("offline-contrasts", "prepare_serial_contrasts.py"),
    ("offline-lichuan-lc57bk", "prepare_lichuan_references.py"),
    ("offline-lichuan-tl57", "prepare_lichuan_tl57_references.py"),
)


def require_file(path):
    if not path.is_file():
        raise RuntimeError(f"missing required check/input: {path}")
    return path


def tool(name):
    found = shutil.which(name)
    if not found:
        raise RuntimeError(f"missing required tool: {name}")
    return found


def check_inventory(root, listing, build):
    tests = listing.get("tests", [])
    if not tests:
        raise RuntimeError("CTest registered no tests")
    by_name = {t["name"]: t for t in tests}
    if len(by_name) != len(tests):
        raise RuntimeError("duplicate CTest names obscure check identity")
    for test in tests:
        for prop in test.get("properties", []):
            if prop["name"] in ("WILL_FAIL", "PASS_REGULAR_EXPRESSION") and prop["value"]:
                raise RuntimeError(f"test must preserve exit-code failure: {test['name']}")
    suffix = ".exe" if os.name == "nt" else ""
    native = {p.stem[:-5]: p.stem for p in (root / "test").glob("*_test.cpp")}
    native.update({name: name+"_test" for name in SHARED_NATIVE})
    native["units_preview"] = "units_preview"
    for name, binary in native.items():
        command = by_name.get(name, {}).get("command", [])
        if len(command) != 1 or Path(command[0]).resolve() != (build / (binary+suffix)).resolve():
            raise RuntimeError(f"missing or wrong native test command: {name}")

    def python_command(test, script, arguments=None):
        command = test.get("command", [])
        if len(command) < 2 or Path(command[0]).resolve() != Path(sys.executable).resolve() or Path(command[1]).resolve() != script.resolve():
            raise RuntimeError(f"wrong Python test command: {script.name}")
        if arguments is not None and command[2:] != arguments:
            raise RuntimeError(f"wrong check arguments: {script.name}")
        for prop in test.get("properties", []):
            if prop["name"] in ("ENVIRONMENT", "ENVIRONMENT_MODIFICATION"):
                values = prop["value"] if isinstance(prop["value"], list) else prop["value"].split(";")
                if any(value.partition("=")[0].upper() == "PYTHONOPTIMIZE" for value in values):
                    raise RuntimeError(f"test must not override PYTHONOPTIMIZE: {script.name}")

    for path in sorted((root / "test").glob("*_test.py")):
        registered = next((t for t in tests if len(t.get("command", [])) > 1 and Path(t["command"][1]).resolve() == path.resolve()), None)
        if not registered:
            raise RuntimeError(f"unregistered Python test: {path.name}")
        if path.name == "idf_config_test.py":
            python_command(registered, path)
            if len(registered["command"]) != 4:
                raise RuntimeError("idf_config requires compiler and compiler ID")
        elif path.name == "hil_campaign_test.py":
            python_command(registered, path)
            fixtures = [(build / (name + suffix)).resolve() for name in ("hil_arduino", "hil_idf")]
            if [Path(arg).resolve() for arg in registered["command"][2:]] != fixtures:
                raise RuntimeError("wrong HIL campaign fixtures")
        elif path.name == "persistence_harness_test.py":
            python_command(registered, path)
            args = registered["command"][2:]
            fixtures = [(build / (name + suffix)).resolve() for name in
                        ("persistence_app_test", "idf_persistence_app_test")]
            if args[:1] != ["--fixtures"] or [Path(arg).resolve() for arg in args[1:]] != fixtures:
                raise RuntimeError("wrong persistence_harness fixtures")
        elif path.name == "bench_probe_test.py":
            python_command(registered, path)
            args = registered["command"][2:]
            expected = []
            for flag, fixtures in (("position-interrupt", ("position_interrupt",)),
                                   ("stop-recovery", ("stop_path", "velocity")),
                                   ("profile-stage", ("motion_profile",)),
                                   ("target-pair", ("motion_profile",)),
                                   ("group-member", ("group",))):
                expected.append(f"--{flag}-fixtures")
                expected.extend((build / (prefix + name + "_app_test" + suffix)).resolve()
                                for name in fixtures for prefix in ("", "idf_"))
            if [arg if arg.startswith("--") else Path(arg).resolve() for arg in args] != expected:
                raise RuntimeError("wrong interruption, stop, profile, target pair or group fixtures: bench_probe_test.py")
        elif path.name == "tl57_console_parity_test.py":
            python_command(registered, path)
            fixtures = [(build / (name + suffix)).resolve() for name in
                        ("tl57_app_test", "idf_tl57_app_test", "tl57_scan_test", "idf_tl57_scan_test")]
            if [Path(arg).resolve() for arg in registered["command"][2:]] != fixtures:
                raise RuntimeError("wrong TL57 application fixtures")
        elif path.name == "lc57_console_parity_test.py":
            python_command(registered, path)
            fixtures = [(build / (name + suffix)).resolve() for name in
                        ("lc57_app_test", "idf_lc57_app_test", "lc57_segments_test", "idf_lc57_segments_test",
                         "lc57_settings_test", "idf_lc57_settings_test", "lc57_homing_test", "idf_lc57_homing_test",
                         "lc57_motor_settings_test", "idf_lc57_motor_settings_test",
                         "lc57_tuning_test", "idf_lc57_tuning_test", "lc57_io_test", "idf_lc57_io_test",
                         "lc57_protection_test", "idf_lc57_protection_test",
                         "lc57_persistence_test", "idf_lc57_persistence_test", "lc57_communication_test", "idf_lc57_communication_test",
                         "lc57_scan_test", "idf_lc57_scan_test")]
            if [Path(arg).resolve() for arg in registered["command"][2:]] != fixtures:
                raise RuntimeError("wrong LC57 application fixtures")
        elif path.name == "stop_input_parity_test.py":
            python_command(registered, path)
            expected = [str((build / (binary+suffix)).resolve()) for binary in
                        ("move_app_test", "idf_move_app_test", "velocity_app_test", "idf_velocity_app_test")]
            if [str(Path(arg).resolve()) for arg in registered["command"][2:]] != expected:
                raise RuntimeError("wrong move and velocity fixtures: stop_input_parity_test.py")
        elif path.name.endswith("_console_parity_test.py") or path.name == "discovery_harness_test.py":
            target = "discovery_console_test" if path.name == "discovery_harness_test.py" else "probe_console_test"
            python_command(registered, path)
            expected = [str((build / (target+suffix)).resolve())]
            if path.name == "driver_console_parity_test.py":
                expected.extend(str((build / (binary+suffix)).resolve()) for binary in
                    ("position_start_speed_app_test", "homing_auxiliary_app_test"))
            if path.name == "home_console_parity_test.py":
                expected.extend(str((build / (binary+suffix)).resolve()) for binary in
                    ("home_app_test", "idf_home_app_test"))
            if path.name == "velocity_console_parity_test.py":
                expected.extend(str((build / (binary+suffix)).resolve()) for binary in
                    ("velocity_app_test", "idf_velocity_app_test"))
            if [str(Path(arg).resolve()) for arg in registered["command"][2:]] != expected:
                raise RuntimeError(f"wrong console fixture: {path.name}")
        else:
            python_command(registered, path, [])
    for name, script, arguments in (("version_generated", "generate_version.py", ["check"]),
            ("registers_generated", "generate_ess_registers.py", ["--check"]),
            ("lc57_registers_generated", "generate_lc57_registers.py", ["--check"]),
            ("lc57_operations_inventory", "check_lc57_operations.py", []),
            ("repository_checks", "check_repository.py", []), ("operations_inventory", "check_ess_operations.py", [])):
        if name not in by_name:
            raise RuntimeError(f"missing required CTest check: {name}")
        python_command(by_name[name], root / "scripts" / script, arguments)
    return len(tests)


def check_test_log(path):
    content = path.read_text(encoding="utf-8", errors="replace")
    # A CTest listing can leave only headers in LastTest.log. Require a result
    # in either the console summary or the detailed test log.
    completed = re.search(
        r"^\s*\d+/\d+ Test\s+#\s*\d+:[^\r\n]*"
        r"(?:Passed|\*\*\*Failed)\s+\d+(?:\.\d+)? sec\b|^Test (?:Passed|Failed)\.",
        content, re.M)
    if not completed or re.search(r"\bSkipped\b|\bDISABLED\b|\bDisabled\b|\*\*\*Not\s*Run|OK \(skipped=|Ran 0 tests", content):
        raise RuntimeError(f"a required test was skipped or empty: {path}")


def check_codec_link(contents, symbols):
    """Packaged codecs must be linked without descriptive register catalogues."""
    for label in (b"DRIVER_MODEL", b"A table default/model code is not proof",
                  b"Half-current delay", b"Segment 7 delay (ms)", b"position_slot_15_target_high"):
        if label in contents:
            raise RuntimeError("codec-only consumer pulled descriptive catalogue strings")
    for profile, builder in (("ESS_RS", "buildProbe"), ("Lichuan_LC57BK_RS485", "buildWriteMultipleRegisters"),
                             ("Lichuan_TL57_RS485", "buildWriteMultipleRegisters")):
        if f"MotorControlRS::{profile}::{builder}(" not in symbols:
            raise RuntimeError(f"codec-only consumer did not link the {profile} codec")
        if re.search(profile + r"::(?:(?:registerCount|registerAt|findRegister)\(|.*CATALOGUE)", symbols):
            raise RuntimeError(f"codec-only consumer linked {profile} catalogue symbols")


def export_core(root, destination):
    metadata = json.loads((root / "library.json").read_text(encoding="utf-8"))
    allowed = {"include/", "src/", "CMakeLists.txt", "library.json", "LICENSE", "README.md", "CHANGELOG.md"}
    entries = metadata["export"]["include"]
    if set(entries) != allowed or len(entries) != len(allowed):
        raise RuntimeError("core export must contain only the reviewed source-package inputs")
    destination.mkdir()
    for entry in entries:
        source = root / entry
        if source.is_dir():
            shutil.copytree(source, destination / entry)
        else:
            shutil.copy2(require_file(source), destination / entry)
    archive = destination.parent / f"MotorControl-RS-{metadata['version']}.zip"
    with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED) as output:
        for path in sorted(destination.rglob("*")):
            if path.is_file():
                info = zipfile.ZipInfo(path.relative_to(destination).as_posix(), (1980, 1, 1, 0, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                info.external_attr = 0o644 << 16
                output.writestr(info, path.read_bytes())
    return metadata["version"], archive


def unpack_core(archive, stage, destination):
    """Check and build the actual exported ZIP, including every private helper."""
    expected = {p.relative_to(stage).as_posix(): p for p in stage.rglob("*") if p.is_file()}
    with zipfile.ZipFile(archive) as package:
        if len(package.namelist()) != len(expected) or set(package.namelist()) != set(expected):
            raise RuntimeError("exported archive has missing, duplicate or unexpected files")
        for name, path in expected.items():
            if package.read(name) != path.read_bytes():
                raise RuntimeError(f"exported archive bytes differ: {name}")
        package.extractall(destination)


class Verification:
    def __init__(self, root, output):
        self.root, self.output = root, output
        self.results = []

    def run(self, name, command, cwd=None):
        print(f"[{len(self.results)+1}] {name}", flush=True)
        log = self.output / f"{len(self.results)+1:02d}-{name}.log"
        start = time.monotonic()
        with log.open("w", encoding="utf-8") as stream:
            stream.write(json.dumps([str(v) for v in command]) + "\n")
            stream.flush()
            result = subprocess.run([str(v) for v in command], cwd=cwd or self.root,
                                    stdout=stream, stderr=subprocess.STDOUT)
        self.results.append({"check": name, "exit": result.returncode,
                             "seconds": round(time.monotonic()-start, 3), "log": log.name})
        if result.returncode:
            tail = log.read_text(encoding="utf-8", errors="replace")[-5000:]
            raise RuntimeError(f"{name} failed ({result.returncode}); {log}\n{tail}")

    def offline_references(self):
        scripts = self.root / "scripts"
        require_file(scripts / "_lichuan_reference_tools.py")
        require_file(scripts / "_lichuan_sources.py")
        for name, script in OFFLINE_BUNDLES:
            self.run(name, [sys.executable, require_file(scripts / script), "--check"])

    def cmake(self, name, source, build, *options):
        self.run(name+"-configure", ["cmake", "-S", source, "-B", build, "-G", "Ninja",
                                    "-DCMAKE_BUILD_TYPE=Release", *options])
        self.run(name+"-build", ["cmake", "--build", build, "--parallel", "4"])

    def tests(self, name, build):
        self.run(name, ["ctest", "--test-dir", build, "--output-on-failure", "--no-tests=error"])
        check_test_log(self.output / self.results[-1]["log"])
        check_test_log(build / "Testing/Temporary/LastTest.log")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("quick", "full"), default="quick")
    parser.add_argument("--firmware", choices=("all", "arduino", "idf"), default="all",
                        help="explicit full-mode firmware selection; quick never builds firmware")
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--idf-path", type=Path, default=os.environ.get("IDF_PATH"))
    parser.add_argument("--idf-python", default=sys.executable)
    parser.add_argument("--candidate-inputs", action="store_true",
                        help="bind a full two-framework build to its source and candidate artifacts")
    args = parser.parse_args(argv)
    if args.candidate_inputs and (args.mode, args.firmware) != ("full", "all"):
        parser.error("--candidate-inputs requires --mode full --firmware all")
    output = (args.build_dir or ROOT / "build/verify" / datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")).resolve()
    verification = None
    summary = {"mode": args.mode, "firmware": args.firmware if args.mode == "full" else "none",
               "hardware": "NOT RUN (build and host tests only)", "python": sys.version}
    try:
        if sys.version_info < (3, 10) or sys.flags.optimize or os.environ.get("PYTHONOPTIMIZE"):
            raise RuntimeError("Python 3.10+ without PYTHONOPTIMIZE is required (test assertions must run)")
        for name in ("cmake", "ctest", "ninja"):
            tool(name)
        ctest_version = subprocess.check_output(["ctest", "--version"], text=True).splitlines()[0]
        parsed_version = re.search(r"([0-9]+)\.([0-9]+)", ctest_version)
        if not parsed_version or tuple(map(int, parsed_version.groups())) < (3, 26):
            raise RuntimeError("CTest 3.26+ is required for fail-on-zero-tests behavior")
        summary["ctest"] = ctest_version
        for name in ("generate_version.py", "generate_ess_registers.py", "check_ess_operations.py",
                     "generate_lc57_registers.py", "check_lc57_operations.py", "check_repository.py"):
            require_file(ROOT / "scripts" / name)
        for name in ("units_test.cpp", "repository_check_test.py", "verification_test.py", "generator_test.py",
                     "lichuan_reference_test.py", "lc57_inventory_test.py"):
            require_file(ROOT / "test" / name)
        if output.exists():
            raise RuntimeError(f"use a new empty build directory: {output}")
        output.mkdir(parents=True)
        verification = Verification(ROOT, output)
        if args.candidate_inputs:
            import hil_candidate

            candidate_source = hil_candidate.rehearsal.source_inputs()
        verification.offline_references()
        native = output / "native"
        verification.run("native-configure", ["cmake", "-S", ROOT, "-B", native, "-G", "Ninja",
                         "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=ON", f"-DPython3_EXECUTABLE={sys.executable}"])
        verification.run("native-build", ["cmake", "--build", native, "--parallel", "4"])
        listing = subprocess.check_output(["ctest", "--test-dir", str(native), "--show-only=json-v1"], text=True)
        summary["registered_tests"] = check_inventory(ROOT, json.loads(listing), native)
        verification.tests("native-tests", native)
        stage = output / "package-stage"
        version, archive = export_core(ROOT, stage)
        core = output / "MotorControlRS"
        unpack_core(archive, stage, core)
        summary["package"] = {"version": version, "file": archive.name,
                              "sha256": hashlib.sha256(archive.read_bytes()).hexdigest()}
        install = output / "install"
        package_build = output / "package-build"
        verification.cmake("package", core, package_build, "-DBUILD_TESTING=OFF",
                           "-DCMAKE_INSTALL_INCLUDEDIR=sdk/include", f"-DCMAKE_INSTALL_PREFIX={install.as_posix()}")
        verification.run("package-install", ["cmake", "--install", package_build])
        fixture = output / "consumer"
        shutil.copytree(ROOT / "test/installed_consumer", fixture)
        for mode, headers, options in (
                ("source", core / "include", [f"-DMOTORCONTROLRS_SOURCE_DIR={core.as_posix()}"]),
                ("installed", install / "sdk/include", [f"-DCMAKE_PREFIX_PATH={install.as_posix()}"])):
            build = output / (mode+"-consumer")
            verification.cmake(mode, fixture, build, f"-DMOTORCONTROLRS_HEADERS_DIR={headers.as_posix()}",
                               f"-DMOTORCONTROLRS_EXPECTED_VERSION={version}", *options)
            verification.tests(mode+"-tests", build)
            binary = build / ("codec_consumer.exe" if os.name == "nt" else "codec_consumer")
            cache = (build / "CMakeCache.txt").read_text(encoding="utf-8")
            nm = re.search(r"^CMAKE_NM:FILEPATH=(.+)$", cache, re.M)
            if not nm:
                raise RuntimeError("compiler symbol inspector CMAKE_NM is required")
            verification.run(mode+"-codec-symbols", [nm.group(1).strip(), "-C", binary])
            symbols = (output / verification.results[-1]["log"]).read_text(encoding="utf-8", errors="replace")
            check_codec_link(binary.read_bytes(), symbols)
        if args.mode == "full" and args.firmware in ("all", "arduino"):
            pio = shutil.which("pio") or shutil.which("platformio")
            if not pio and os.name == "nt":
                pio = str(require_file(ROOT / "scripts/pio.cmd"))
            if not pio:
                raise RuntimeError("missing required tool: PlatformIO")
            if args.candidate_inputs:
                verification.run("platformio-version", [pio, "--version"])
            pio_build = os.environ.get("PLATFORMIO_BUILD_DIR")
            try:
                if args.candidate_inputs:
                    os.environ["PLATFORMIO_BUILD_DIR"] = str(output / "pio")
                verification.run("arduino-builds", [pio, "run", "-e", "bench_s3_units", "-e", "bench_s3_probe",
                                                     "-e", "bench_s3_load_poll", "-e", "bench_s3_load_timer"])
            finally:
                if pio_build is None:
                    os.environ.pop("PLATFORMIO_BUILD_DIR", None)
                else:
                    os.environ["PLATFORMIO_BUILD_DIR"] = pio_build
        if args.mode == "full" and args.firmware in ("all", "idf"):
            if not args.idf_path:
                raise RuntimeError("full IDF verification requires IDF_PATH or --idf-path")
            idf = require_file(args.idf_path.resolve() / "tools/idf.py")
            os.environ["IDF_PATH"] = str(args.idf_path.resolve())
            if args.candidate_inputs:
                verification.run("idf-version", [args.idf_python, idf, "--version"])
            for name, project, target in (("idf-app", "examples/probe_idf", "esp32s3"),
                    ("idf-core-s3", "test/idf_consumer", "esp32s3"),
                    ("idf-core-s2", "test/idf_consumer", "esp32s2"),
                    ("idf-portable-s2", "test/portability_consumer", "esp32s2")):
                build = output / name
                options = [] if name == "idf-app" else [f"-DMOTORCONTROLRS_COMPONENT_PATH={core.as_posix()}"]
                verification.run(name, [args.idf_python, idf, "-C", ROOT / project, "-B", build,
                    f"-DSDKCONFIG={(build / 'sdkconfig').as_posix()}", f"-DIDF_TARGET={target}", *options, "build"])
        if args.candidate_inputs:
            summary["candidate_build"] = hil_candidate.build_receipt(candidate_source, output, verification.results)
        summary["status"] = "PASS"
    except (RuntimeError, OSError, subprocess.SubprocessError, ValueError, KeyError) as error:
        summary["status"], summary["error"] = "FAIL", str(error)
        print(str(error), file=sys.stderr)
    if verification:
        summary["checks"] = verification.results
        (output / "summary.json").write_text(json.dumps(summary, indent=2)+"\n", encoding="utf-8")
    print(f"{summary['status']}: {output}")
    return 0 if summary["status"] == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main())
