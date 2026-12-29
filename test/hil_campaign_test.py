"""Exercise the actual reference consoles and the offline HIL entry point."""
import argparse
from contextlib import ExitStack
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import hil
import hil_rehearsal as runner
import hil_device

RELAYS = {"relay1": 120, "relay2": 500}
CASES = [*runner.REQUIRED["ESS"], *(f"ESS/standstill/{a}" for a in (1, 2, 4)),
         "ESS/wb19/D1", "ESS/wb04/H06", *(f"ESS/stop-check/{a}" for a in (1, 2, 4)),
         "ESS/wb19/D2", "ESS/wb19/D3", "ESS/wb17/S0", "ESS/wb13+21/P2r", "ESS/workload/smoke"]


def require(condition, detail):
    if not condition:
        raise AssertionError(detail)


def record(root, image, commit, index, key):
    route = runner.ROUTES[key]
    device = hil_device.Device(image["path"])
    try:
        if route.owner in runner.RECORD_OWNERS:
            step = runner.nested_plan(route, image, commit, RELAYS if route.owner == "soak" else None)
            result = runner.run_recorded_case(route, step, device, root, index, image, commit)
            require(result["nested_exit"] == result["record_check_exit"] == 0, (key, result))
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


def campaign(root, framework, executable):
    root.mkdir()
    image = runner.artifact(executable)
    commit = runner.source_inputs()["commit"]
    selection = dict(fixture="sim-ess", framework=framework, image=image["path"], cases=CASES,
                     tapes={}, relay_used=RELAYS)
    capture = root / "capture"
    capture.mkdir()
    for i, key in enumerate(CASES, 1):
        path = root / f"{i:03d}.json"
        rows = record(capture, image, commit, i, key)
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
    index = CASES.index(key)
    require(steps[index]["verdict"] == "FAIL" and steps[index]["result"]["nested_exit"]
            and steps[index]["result"]["record_check_exit"], steps[index])
    require(all(s["verdict"] == "NOT RUN" for s in steps[index+1:]), "continued after loss")
    first = runner.artifact(root / "failed/campaign.json")
    steps = replay(root, selection, "diagnostic", 0)
    require([s["id"] for s in steps if s["verdict"] == "PASS"] == CASES, "missing steps")
    for step in steps:
        if "record" in step:
            checked = runner.records.check_run(root / "diagnostic" / step["record"])
            require(runner.records.check_exit(checked) == 0, step["id"])
    require(runner.artifact(first["path"]) == first, "first failure overwritten")
    print(framework, len(steps), "steps passed, D1 loss retained")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arduino", type=Path)
    parser.add_argument("idf", type=Path)
    parser.add_argument("--replay-out", type=Path)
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
            campaign(root / framework, framework, getattr(args, framework))
        denied.assert_not_called()


if __name__ == "__main__":
    main()
