"""Exercise the actual reference consoles and the offline HIL entry point."""
import argparse
from contextlib import ExitStack
import gzip
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import hil
import hil_rehearsal as runner
import hil_device
import hil_stress_device

RELAYS = {"relay1": 120, "relay2": 500}
CASES = [*runner.REQUIRED["ESS"], *(f"ESS/standstill/{a}" for a in (1, 2, 4)),
         "ESS/wb19/D1", "ESS/wb04/H06", *(f"ESS/stop-check/{a}" for a in (1, 2, 4)),
         "ESS/wb19/D2", "ESS/wb19/D3", "ESS/wb17/S0", "ESS/wb13+21/P2r", "ESS/wb15/start-speed",
         *(f"ESS/wb19/{case}" for case in ("G1", "G2", "G3", "G4", "R1")), "ESS/wb09/B1",
         "ESS/workload/smoke",
         "ESS/workload/K2/standard", "ESS/workload/K2/extended"]


def require(condition, detail):
    if not condition:
        raise AssertionError(detail)


def record(root, image, commit, index, key, relations):
    route = runner.ROUTES[key]
    device = hil_device.Device(image["path"])
    try:
        if route.owner in runner.RECORD_OWNERS:
            step = runner.nested_plan(route, image, commit, RELAYS if route.owner == "soak" else None, relations)
            result = runner.run_recorded_case(route, step, device, root, index, image, commit)
            require(result["nested_exit"] == result["record_check_exit"] == 0, (key, result))
        elif route.owner == "setting":
            step = dict(timeout_s=3, **runner.setting_plan(route, relations))
            runner.run_setting(route, step, device, lambda *a, **k: None)
        else:
            run = runner.run_probe if route.owner == "probe" else runner.run_standstill
            run(route, dict(timeout_s=3, repetitions=runner.B01_COUNT), device, lambda *a, **k: None)
    finally:
        device.close()
    return device.rows


def replay(root, selection, name, expected):
    manifest, plan, out = root / (name + ".json"), root / (name + "-plan.json"), root / name
    runner.write_new(manifest, selection)
    require(hil.main(["--prepare", str(manifest), "--out", str(plan)]) == 0, manifest)
    code = hil.main(["--rehearse", str(plan), "--out", str(out)])
    report = runner.read_json(out / "campaign.json")
    failed = [(s["id"], s["reason"]) for s in report["steps"] if s["verdict"] == "FAIL"]
    require(code == expected and report["ok"] == (code == 0), (code, failed))
    require(report["physical_credit"] is False, report["mode"])
    require((out / "rehearsal-open.json").exists() == bool(expected), name)
    return report["steps"]


def control_sources(key):
    soak = runner.soak
    name = runner.ROUTES[key].case
    if name == "pt_trigger":
        return hil_device.relations(soak.PT_DRIVES, list(soak.pt.LAYOUT.values()))
    layouts = soak.position_layouts([name])
    if layouts:
        members = soak.DRIVES if name in soak.GROUP_CASES else [soak.starts.OWNER]
        return hil_device.relations(members, list(next(iter(layouts))))


def record_segment(path, capture, framework, image, commit, index, key, relations):
    route = runner.ROUTES[key]
    step = runner.nested_plan(route, image, commit, RELAYS, relations)
    with gzip.open(path, "xb", compresslevel=1) as stream:
        stream.write(runner.hil_stress.encode(dict(case=key, fixture="sim-ess", framework=framework,
                                                  image=image["sha256"])))
        device = hil_device.StreamDevice(image["path"], stream)
        try:
            result = runner.run_recorded_case(route, step, device, capture, index, image, commit)
        finally:
            device.close()
    require(result["nested_exit"] == result["record_check_exit"] == 0, (key, result))
    runner.hil_soak.grade(capture / result["record"], route.case, RELAYS, runner.read_json)


def campaign(root, framework, executable, controls=False, k1=False):
    root.mkdir()
    image = runner.artifact(executable)
    commit = runner.source_inputs()["commit"]
    cases = [*CASES[:11], *runner.hil_soak.CONTROLS] if controls else CASES
    selected = cases
    if k1:
        selected = [*CASES[:11], "ESS/workload/smoke", runner.hil_soak.CAMPAIGN]
        cases = [*selected[:-1], *runner.hil_soak.SEGMENTS]
    selection = dict(fixture="sim-ess", framework=framework, image=image["path"], cases=selected,
                     tapes={}, relay_used=RELAYS, relations={})
    capture = root / "capture"
    capture.mkdir()
    for i, key in enumerate(cases, 1):
        if runner.ROUTES[key].owner == "stress":
            path = root / f"{i:03d}.gz"
            hil_stress_device.record(path, capture / str(i), framework, image["sha256"], key, RELAYS)
            selection["tapes"][key] = str(path)
            continue
        path = root / f"{i:03d}.json"
        if key in (*runner.hil_soak.CONTROLS, *runner.hil_soak.SEGMENTS):
            sources = control_sources(key)
            if sources:
                selection["relations"][key] = sources
            if key in runner.hil_soak.SEGMENTS:
                path = root / f"{i:03d}.gz"
                record_segment(path, capture, framework, image, commit, i, key, sources)
                selection["tapes"][key] = str(path)
                continue
        if runner.ROUTES[key].procedure == "MOTION":
            selection["relations"][key] = hil_device.relations((1, 2, 4))
        if key == "ESS/wb09/B1":
            starts = runner.scenarios.bench_starts
            functions = starts.expected_io(starts.STATES[starts.CASES["B1"]["state"]], 1)[1:5]
            selection["relations"][key] = hil_device.relations((1, 2, 4), functions)
        if key == "ESS/wb15/start-speed":
            selection["relations"][key] = hil_device.relations((1,))
        rows = record(capture, image, commit, i, key, selection["relations"].get(key))
        tape = dict(fixture="sim-ess", framework=framework, image=image["sha256"], case=key, exchanges=rows)
        runner.write_new(path, tape)
        selection["tapes"][key] = str(path)
    # Lose the final response after D1 has already exchanged traffic.
    key = "ESS/wb19/D1"
    bad = runner.read_json(selection["tapes"][key])
    last = bad["exchanges"][-1]
    require(last["rx"], last["tx"])
    last.update(rx=[], ticks=[[20000, 0]])
    runner.write_new(root / "lost.json", bad)
    failed = dict(selection, tapes={**selection["tapes"], key: str(root / "lost.json")})
    steps = replay(root, failed, "failed", 2)
    index = cases.index(key)
    require(steps[index]["verdict"] == "FAIL" and steps[index]["result"]["nested_exit"]
            and steps[index]["result"]["record_check_exit"], steps[index])
    require(all(s["verdict"] == "NOT RUN" for s in steps[index+1:]), "continued after loss")
    first = runner.artifact(root / "failed/campaign.json")
    steps = replay(root, selection, "diagnostic", 0)
    require([s["id"] for s in steps if s["verdict"] == "PASS"] == cases, "missing steps")
    if k1:
        result = runner.read_json(root / "diagnostic/campaign.json")["workloads"]["K1"]
        require(result["active_s"] >= 28800 and set(result["counts"]) == set(runner.soak.CASES),
                "missing K1 comparison")
    for step in steps:
        if "stress" in step:
            result = step["result"]
            require(result["completed"] > 0 and result["active_s"] >= 3600 and result["peer_reads"] > 0,
                    step["id"])
            require(set(result["per_drive"]) == {"1", "2", "4"}, step["id"])
            require(len(result["counts"]) == runner.hil_stress.MIXES[step["id"].split("/")[-1]][1], step["id"])
        if "record" in step:
            checked = runner.records.check_run(root / "diagnostic" / step["record"])
            require(runner.records.check_exit(checked) == 0, step["id"])
        if step["id"] in runner.hil_soak.CONTROLS:
            control = step["result"]["control"]
            require(control["completed"] == 1 and control["control"] is True, step["id"])
            try:
                runner.hil_soak.grade(root / "diagnostic" / step["record"], control["case"], RELAYS, runner.read_json)
            except runner.probe.BenchError:
                pass
            else:
                raise AssertionError("one control received segment credit")
    require(runner.artifact(first["path"]) == first, "first failure overwritten")
    print(framework, len(steps), "steps passed, D1 loss retained")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arduino", type=Path)
    parser.add_argument("idf", type=Path)
    parser.add_argument("--replay-out", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--controls", action="store_true", help="run all fourteen one-case wired controls")
    mode.add_argument("--k1", action="store_true", help="record and replay fourteen full K1 segments per image")
    args = parser.parse_args()
    with ExitStack() as stack:
        denied = Mock(side_effect=AssertionError("attempted hardware access"))
        ports = SimpleNamespace(comports=denied)
        serial = SimpleNamespace(Serial=denied, tools=SimpleNamespace(list_ports=ports))
        stack.enter_context(patch.dict(sys.modules, {"serial": serial, "serial.tools.list_ports": ports}))
        stack.enter_context(patch.object(runner.probe, "open_port", denied))
        root = args.replay_out
        if root:
            root = root.resolve()
            root.mkdir(parents=True, exist_ok=False)
        else:
            root = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        for framework in runner.FRAMEWORKS:
            campaign(root / framework, framework, getattr(args, framework), args.controls, args.k1)
            if not args.replay_out and not args.controls and not args.k1:
                campaign(root / (framework + "-controls"), framework, getattr(args, framework), True)
        denied.assert_not_called()


if __name__ == "__main__":
    main()
