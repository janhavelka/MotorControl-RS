"""Record and recheck the software inputs for the offline HIL handoff."""

from pathlib import Path
import re
import subprocess
import sys

import coverage_matrix as coverage
import hil_rehearsal as rehearsal


FULL_CHECKS = (
    "offline-contrasts", "offline-lichuan-lc57bk", "offline-lichuan-tl57",
    "native-configure", "native-build", "native-tests",
    "package-configure", "package-build", "package-install",
    "source-configure", "source-build", "source-tests", "source-codec-symbols",
    "installed-configure", "installed-build", "installed-tests", "installed-codec-symbols",
    "platformio-version", "arduino-builds", "idf-version", "idf-app",
    "idf-core-s3", "idf-core-s2", "idf-portable-s2",
)


def build_artifacts(output):
    bin_suffix = ".exe" if sys.platform == "win32" else ""
    arduino = output / "pio/bench_s3_load_timer"
    idf = output / "idf-app"
    def files(directory, names):
        result = {name: rehearsal.artifact(directory / name) for name in names}
        if any(not entry["bytes"] for entry in result.values()):
            raise ValueError(f"{directory}: empty build artifact")
        return result

    return dict(
        arduino=files(arduino, ("firmware.bin", "bootloader.bin", "partitions.bin", "firmware.factory.bin")),
        idf=files(idf, ("motorcontrol_probe.bin", "sdkconfig", "flasher_args.json",
                       "bootloader/bootloader.bin", "partition_table/partition-table.bin", "ota_data_initial.bin")),
        native=files(output / "native", tuple(f"hil_{name}{bin_suffix}" for name in rehearsal.FRAMEWORKS)),
        source=files(output / "source-consumer", tuple(f"{name}{bin_suffix}" for name in
                     ("read_consumer", "embedded_consumer", "codec_consumer"))),
        installed=files(output / "installed-consumer", tuple(f"{name}{bin_suffix}" for name in
                        ("read_consumer", "embedded_consumer", "codec_consumer"))))


def build_receipt(source, output, checks, *, recheck=False):
    current = rehearsal.source_inputs()
    if source != current:
        # AgentCore can commit a tested working tree after the build. Retain
        # the actual build revision and require identical input bytes.
        if (not recheck or dict(current, commit=source["commit"]) != source
                or not re.fullmatch(r"[a-f0-9]{40}", source["commit"])
                or subprocess.run(["git", "merge-base", "--is-ancestor", source["commit"], current["commit"]],
                                  cwd=rehearsal.ROOT).returncode):
            raise ValueError("candidate source changed since verification began")
    logs = {step["check"]: rehearsal.artifact(output / step["log"]) for step in checks}
    if tuple(logs) != FULL_CHECKS or any(not log["bytes"] for log in logs.values()):
        raise ValueError("missing full verifier checks or logs")
    return dict(source=source, artifacts=build_artifacts(output), logs=logs)


def image_coverage(framework, sha256):
    """Keep the original procedure map and start a fresh companion for the candidate."""
    directory = rehearsal.ROOT / "docs/reports/2026-12-20_ess_01"
    expected = coverage.load(directory / f"{framework}_expected.json")
    cases = coverage.load(directory / f"{framework}_cases.json")
    expected["image"] = sha256
    expected["fixture"] = f"{framework} ESP32-S3 candidate; fixture and drive identity unconfirmed"
    # strict_rows follows the input order. Match the sorted JSON written by write_new.
    expected["variants"] = dict(sorted(expected["variants"].items()))
    cases = dict(image=sha256, variants={
        key: {k: v for k, v in entry.items() if k != "trials"}
        for key, entry in cases["variants"].items()
    })
    companion = {}
    rows = coverage.strict_rows(coverage.load(coverage.INVENTORY), cases, expected, companion)
    if any(row.get("trial") or row["verdict"] != "NOT_RUN" for row in rows):
        raise ValueError(f"{framework}: inherited candidate observations")
    return dict(expected=expected, cases=cases, companion=companion,
                matrix=dict(rows=rows, operations=coverage.operations(rows), problems=[]))


def build_payload(selection, inventory):
    if set(selection) != {"verification"}:
        raise ValueError("candidate inputs require one full verifier receipt")
    if any(stage in inventory["pending_software"] for stage in (7, 19, 20)):
        raise ValueError("candidate requires reviewed G0 stages 07, 19 and 20")
    summary = Path(selection["verification"]).resolve(strict=True)
    verified = rehearsal.read_json(summary)
    checks = {step["check"]: step for step in verified["checks"]}
    if (verified["status"] != "PASS" or verified["mode"] != "full" or verified["firmware"] != "all"
            or len(checks) != len(verified["checks"]) or tuple(checks) != FULL_CHECKS
            or any(type(step["exit"]) is not int or step["exit"] != 0 for step in checks.values())
            or "candidate_build" not in verified):
        raise ValueError("candidate requires passing full local verification for both frameworks")
    output = summary.parent
    receipt = verified["candidate_build"]
    if build_receipt(receipt["source"], output, checks.values(), recheck=True) != receipt:
        raise ValueError("verified build artifacts or logs changed")
    package = rehearsal.artifact(output / verified["package"]["file"])
    if package["sha256"].lower() != verified["package"]["sha256"].lower():
        raise ValueError("the verified package changed")
    artifacts = receipt["artifacts"]
    images = {
        "arduino": artifacts["arduino"]["firmware.bin"],
        "idf": artifacts["idf"]["motorcontrol_probe.bin"],
    }
    if images["arduino"]["sha256"] == images["idf"]["sha256"]:
        raise ValueError("two distinct firmware binaries required")
    boards = {
        "arduino": rehearsal.artifact(rehearsal.ROOT / "boards/bench_s3_n16r8.json"),
        "idf": artifacts["idf"]["sdkconfig"],
    }
    maps = {framework: image_coverage(framework, image["sha256"]) for framework, image in images.items()}
    workload = inventory["profiles"]["ESS"]
    pins = ("platformio.ini", "scripts/requirements-verification.txt", ".github/workflows/verify.yml",
            "examples/probe_idf/sdkconfig.defaults", "examples/common/partitions_16mb.csv")
    payload = dict(schema=2, mode="software inputs", physical_credit=False, live_authorized=False,
                   source=receipt["source"], images=images, build_artifacts=artifacts, boards=boards,
                   dependency_pins={name: rehearsal.artifact(rehearsal.ROOT / name) for name in pins},
                   tool_versions=dict(python=verified["python"], ctest=verified["ctest"],
                                      build_logs=receipt["logs"]),
                   package=package, verifier=rehearsal.artifact(summary), stage01=maps,
                   cases=inventory["cases"], routes=inventory["rehearsal_routes"], fixture_holds=inventory["fixture_holds"],
                   admission_checks=inventory["admission_checks"], crosswalk=inventory["crosswalk"],
                   earlier_wired=inventory["earlier_wired"],
                   historical={name: {key: value for key, value in data.items() if key != "variants"}
                               for name, data in workload["historical_evidence"].items()},
                   fixture=rehearsal.records.FIXTURE, fixture_verified=False,
                   smoke=dict(seconds=rehearsal.SMOKE_SECONDS, case="velocity", case_limit=1),
                   k1=dict(seed=1, segments=rehearsal.hil_soak.SEGMENTS,
                           seconds_per_segment=rehearsal.hil_soak.SEGMENT_SECONDS,
                           minimum_active_seconds=workload["K1"]["minimum_active_seconds"]),
                   k2=workload["K2"], relay_floor=rehearsal.RELAY_FLOOR,
                   relay_budget=rehearsal.stress.RELAY_BUDGET,
                   limits=dict(cases=rehearsal.MAX_CASES, exchanges=rehearsal.MAX_EXCHANGES,
                               tape_bytes=rehearsal.MAX_TAPE_BYTES, stress_bytes=rehearsal.hil_stress.MAX_BYTES))
    return dict(selection=selection, payload=payload)


def stage(selection_path, out, inventory):
    record = build_payload(rehearsal.read_json(selection_path), inventory)
    out = rehearsal.synthetic_output(out)
    out.mkdir(parents=True, exist_ok=False)
    for framework, maps in record["payload"]["stage01"].items():
        for key, data in maps.items():
            rehearsal.write_new(out / f"{framework}_{key}.json", data)
    rehearsal.write_new(out / "candidate.json", record)


def verify(path, inventory):
    record = rehearsal.read_json(path)
    current = build_payload(record["selection"], inventory)
    if rehearsal.encoded(current) != rehearsal.encoded(record):
        raise ValueError("candidate inputs or payload changed")
    for framework, maps in current["payload"]["stage01"].items():
        for key, data in maps.items():
            saved = rehearsal.read_json(path.parent / f"{framework}_{key}.json")
            if rehearsal.encoded(saved) != rehearsal.encoded(data):
                raise ValueError(f"{framework}: changed candidate {key}")
    return current["payload"]
