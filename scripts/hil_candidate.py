"""Record and recheck the software inputs for the offline HIL handoff."""

from pathlib import Path
import sys

import coverage_matrix as coverage
import hil_rehearsal as rehearsal


def image_coverage(framework, sha256):
    """Keep the original procedure map and start a fresh companion for the candidate."""
    directory = rehearsal.ROOT / "docs/reports/2026-12-20_ess_01"
    expected = coverage.load(directory / f"{framework}_expected.json")
    cases = coverage.load(directory / f"{framework}_cases.json")
    expected["image"] = sha256
    expected["fixture"] = f"{framework} ESP32-S3 candidate; fixture and drive identity unconfirmed"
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
    if set(selection) != {"verification", "arduino_image", "tool_versions"}:
        raise ValueError("candidate inputs require verification, arduino_image and tool_versions")
    if any(stage in inventory["pending_software"] for stage in (7, 19, 20)):
        raise ValueError("candidate requires reviewed G0 stages 07, 19 and 20")
    summary = Path(selection["verification"]).resolve(strict=True)
    verify = rehearsal.read_json(summary)
    checks = {step["check"]: step for step in verify["checks"]}
    required = ("native-tests", "source-tests", "installed-tests", "source-codec-symbols",
                "installed-codec-symbols", "arduino-builds", "idf-app", "idf-core-s3",
                "idf-core-s2", "idf-portable-s2")
    if (verify["status"] != "PASS" or verify["mode"] != "full" or verify["firmware"] != "all"
            or any(checks[name]["exit"] != 0 for name in required)):
        raise ValueError("candidate requires passing full local verification for both frameworks")
    output = summary.parent
    package = rehearsal.artifact(output / verify["package"]["file"])
    if package["sha256"] != verify["package"]["sha256"]:
        raise ValueError("the verified package changed")
    images = {
        "arduino": rehearsal.artifact(selection["arduino_image"]),
        "idf": rehearsal.artifact(output / "idf-app/motorcontrol_probe.bin"),
    }
    if any(not item["bytes"] for item in images.values()) or images["arduino"]["sha256"] == images["idf"]["sha256"]:
        raise ValueError("two distinct firmware binaries required")
    boards = {
        "arduino": rehearsal.artifact(rehearsal.ROOT / "boards/bench_s3_n16r8.json"),
        "idf": rehearsal.artifact(output / "idf-app/sdkconfig"),
    }
    maps = {framework: image_coverage(framework, image["sha256"]) for framework, image in images.items()}
    workload = inventory["profiles"]["ESS"]
    tools = rehearsal.artifact(selection["tool_versions"])
    if not tools["bytes"]:
        raise ValueError("missing tool and dependency versions")
    payload = dict(schema=1, mode="software inputs", physical_credit=False, live_authorized=False,
                   source=rehearsal.source_inputs(), images=images,
                   native_owners={name: rehearsal.artifact(output / "native" /
                                  (f"hil_{name}.exe" if sys.platform == "win32" else f"hil_{name}"))
                                  for name in rehearsal.FRAMEWORKS},
                   boards=boards, package=package, verifier=rehearsal.artifact(summary),
                   tool_versions=tools, stage01=maps, cases=inventory["cases"],
                   historical={name: {key: value for key, value in data.items() if key != "variants"}
                               for name, data in workload["historical_evidence"].items()},
                   fixture=rehearsal.records.FIXTURE, fixture_verified=False,
                   smoke=dict(seconds=rehearsal.SMOKE_SECONDS, case="velocity", case_limit=1),
                   k1=dict(seed=1, segments=rehearsal.hil_soak.SEGMENTS,
                           seconds_per_segment=rehearsal.hil_soak.SEGMENT_SECONDS,
                           minimum_active_seconds=workload["K1"]["minimum_active_seconds"]),
                   k2=workload["K2"], relay_floor=rehearsal.RELAY_FLOOR,
                   relay_budget=rehearsal.stress.RELAY_BUDGET)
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
