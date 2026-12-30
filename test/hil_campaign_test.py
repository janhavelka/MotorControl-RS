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


def record(root, image, commit, index, key, relations, prior=None):
    route = runner.ROUTES[key]
    device = hil_device.Device(image["native_owner"], route.profile)
    try:
        if route.owner in runner.RECORD_OWNERS:
            step = runner.nested_plan(route, image, commit, RELAYS if route.owner == "soak" else None, relations, prior)
            result = runner.run_recorded_case(route, step, device, root, index, image, commit)
            require(result["nested_exit"] == result["record_check_exit"] == 0, (key, result))
        elif route.owner == "setting":
            step = dict(timeout_s=3, **runner.setting_plan(route, relations))
            runner.run_setting(route, step, device, lambda *a, **k: None)
        elif route.owner == "phase":
            runner.run_phase(route, dict(timeout_s=3), device, lambda *a, **k: None)
        elif route.owner == "target":
            step = dict(timeout_s=3, procedure_plan=runner.target_plan(route.address))
            runner.run_target(route, step, device, lambda *a, **k: None)
        elif route.owner == "reads":
            runner.run_reads(route, dict(timeout_s=3), device, lambda *a, **k: None)
        else:
            run = runner.run_probe if route.owner == "probe" else runner.run_standstill
            run(route, dict(timeout_s=3, repetitions=runner.B01_COUNT if route.case == "B01" else 1), device, lambda *a, **k: None)
    finally:
        device.close()
    return device.rows


def replay(root, selection, name, expected):
    manifest, plan, out = root / (name + ".json"), root / (name + "-plan.json"), root / name
    runner.write_new(manifest, selection)
    require(hil.main(["--prepare", str(manifest), "--out", str(plan)]) == 0, manifest)
    code = hil.main(["--rehearse", str(plan), "--out", str(out)])
    require(code == expected or (out / "campaign.json").is_file(), (name, "no campaign report", code))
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


def trial_sources(route):
    """Supply synthetic inputs for the exact layout selected by the ordinary runner."""
    scenarios = runner.scenarios
    member, case, procedure = route.address, route.case, route.procedure
    if procedure == "MOTION":
        return hil_device.relations((1, 2, 4))
    if procedure in ("input-start-single", "input-start-shared", "position-interrupt"):
        starts = scenarios.bench_starts
        shared = procedure == "input-start-shared"
        state = starts.STATES[starts.CASES[case]["state"]]
        inputs = starts.expected_io(state, 1 if shared else member)[1:5]
        return hil_device.relations((1, 2, 4) if shared else (member,), inputs)
    if procedure == "stop-inputs":
        kind = scenarios.bench_stop.CASES[case]["kind"]
        if kind in ("group", "move", "absolute", "width", "race", "serial", "held"):
            function = int(route.options[route.options.index("--function") + 1])
            return hil_device.relations((1, 2, 4) if kind == "group" else (member,), [1, 2, 3, function])
    if procedure == "limits" and member == 4:
        if scenarios.bench_lim.CASES[case]["kind"] in ("move", "recovery", "held") or case in ("S2", "S3", "S6", "S7"):
            sources = hil_device.relations((member,))
            over = int(route.options[route.options.index("--over-limit") + 1])
            sources[0]["config"].update(soft_limit_enable=int(case in ("S2", "S3", "S6")),
                                        over_limit_stop=0 if case.startswith("S") else over)
            return sources
    if procedure == "switch" and case == "H13":
        sources = hil_device.relations((member,))
        sources[0]["config"]["soft_limit_enable"] = 1
        return sources
    if procedure == "pt-segments" and case in scenarios.bench_pt.COMPARISONS:
        return hil_device.relations((member,), list(runner.soak.pt.LAYOUT.values()))
    if (route.owner == "setting" or procedure == "velocity-jog-pv" and case == "V1"
            or procedure == "outputs" and case in scenarios.MOTION_CASES
            or procedure == "control-tuning" and member == 4):
        return hil_device.relations((member,))


def check_route_plans(executable):
    """Prepare every original nested selector. The limits campaign supplies the closed L1 record."""
    image = runner.artifact(executable)
    commit = runner.source_inputs()["commit"]
    for key, route in runner.ROUTES.items():
        if route.owner not in runner.RECORD_OWNERS or key == "ESS/wb11/S4/mode-1":
            continue
        sources = (control_sources(key) if route.owner == "soak" and route.case != "smoke"
                   else trial_sources(route))
        try:
            step = runner.nested_plan(route, image, commit, RELAYS if route.owner == "soak" else None, sources)
        except (Exception, SystemExit) as exc:
            raise AssertionError(f"{key} could not be prepared") from exc
        require(step["procedure_plan"]["restoration_plan"]["admissible"] is True, key)


def first_contact(root, framework, image):
    for fixture, branch, names in (("sim-lc57bk", "12A", ("Q1", "Q2", "Q6")),
                                   ("sim-lc57bk", "12B", ("1", "2")),
                                   ("sim-tl57", "12", ("3", "4"))):
        profile = runner.FIXTURES[fixture]
        folder = root / (profile + "-" + branch)
        folder.mkdir()
        cases = [f"{profile}/{branch}/{name}" for name in names]
        selection = dict(fixture=fixture, framework=framework, image=image["path"], cases=cases, tapes={},
                         authorization=runner.profile_authorization(fixture, image["sha256"], cases))
        for index, key in enumerate(cases, 1):
            rows = record(folder, image, None, index, key, None)
            path = folder / f"{index}.json"
            runner.write_new(path, dict(case=key, image=image["sha256"], framework=framework,
                                        fixture=fixture, exchanges=rows))
            selection["tapes"][key] = str(path)
        key = cases[1]
        bad = runner.read_json(selection["tapes"][key])
        terminal = bad["exchanges"][1]["rx"][-1]
        old = runner.decode(terminal)
        require(old["read_kind"] and old["stale"] is False, key)
        bad["exchanges"][1]["rx"][-1] = runner.hil_stress.encode(dict(old, stale=True)).decode().strip()
        runner.write_new(folder / "stale-tape.json", bad)
        failure = dict(selection, tapes={**selection["tapes"], key: str(folder / "stale-tape.json")})
        steps = replay(folder, failure, "stale", 2)
        require(steps[1]["verdict"] == "FAIL", key)
        steps = replay(folder, selection, "fresh", 0)
        require(steps[-1]["result"]["motion_admitted"] is False, key)


def record_segment(path, capture, framework, image, commit, index, key, relations):
    route = runner.ROUTES[key]
    step = runner.nested_plan(route, image, commit, RELAYS, relations)
    with gzip.open(path, "xb", compresslevel=1) as stream:
        stream.write(runner.hil_stress.encode(dict(case=key, fixture="sim-ess", framework=framework,
                                                  image=image["sha256"])))
        device = hil_device.StreamDevice(image["native_owner"], stream)
        try:
            result = runner.run_recorded_case(route, step, device, capture, index, image, commit)
        finally:
            device.close()
    require(result["nested_exit"] == result["record_check_exit"] == 0, (key, result))
    runner.hil_soak.grade(capture / result["record"], route.case, RELAYS, runner.read_json)


def isolated(root, framework, image, commit, selection, key, name, index, sources=None):
    rows = record(root / "capture", image, commit, index, key, sources)
    path = root / (name + "-tape.json")
    tape = dict(case=key, image=image["sha256"], framework=framework, fixture="sim-ess", exchanges=rows)
    runner.write_new(path, tape)
    initial = CASES[:11]
    request = dict(selection, cases=[*initial, key], relations={key: sources} if sources else {},
                   tapes={**{k: selection["tapes"][k] for k in initial}, key: str(path)})
    if key in ("ESS/15/active-pair", "ESS/wb14/PV6"):
        # Lose the update terminal or the group trigger reply. Preserve the accepted request.
        token = "target-pair update" if key.endswith("active-pair") else "arm trigger"
        i = next(i for i, row in enumerate(rows) if token in row["tx"])
        if token.startswith("target-pair"):
            i = next(j for j in range(i, len(rows)) if any('"target_pair"' in s for s in rows[j]["rx"]))
        lost = root / (name + "-lost.json")
        runner.write_new(lost, dict(tape, exchanges=[*rows[:i], dict(tx=rows[i]["tx"], rx=[], ticks=[[5000, 0]])]))
        failure = dict(request, tapes={**request["tapes"], key: str(lost)})
        result = replay(root, failure, name + "-loss", 2)[-1]
        require(result["id"] == key and result["verdict"] == "FAIL", result)
    replay(root, request, name, 0)


def limits(root, framework, image, commit, selection):
    key = "ESS/wb11/S4/mode-1"
    prior = root / "l1"
    isolated(root, framework, image, commit, selection, "ESS/wb11/L1", "l1", 98, hil_device.relations((4,)))
    source = runner.source_inputs()
    firmware = runner.artifact(image["path"])
    proof = runner.prior_run(prior, firmware, framework, source)
    with patch.object(runner, "trial_files", return_value=[]):
        try:
            runner.prior_run(prior, firmware, framework, source)
        except ValueError as error:
            require("evidence changed" in str(error), error)
        else:
            raise AssertionError("accepted missing L1 trace")
    if runner.read_json(prior / "campaign.json")["steps"][-1]["id"] != "ESS/wb11/L1":
        raise AssertionError("no prior L1")
    read = runner.read_json

    def swapped(path):
        data = read(path)
        if path.name == "campaign.json":
            data["steps"][-1]["record"] = data["steps"][6]["record"]
        return data

    with patch.object(runner, "read_json", swapped):
        try:
            runner.prior_run(prior, firmware, framework, source)
        except ValueError:
            pass
        else:
            raise AssertionError("accepted an unrelated prior folder")
    try:
        runner.prior_run(prior, firmware, framework, dict(source, sha256="0" * 64))
    except ValueError:
        pass
    else:
        raise AssertionError("accepted stale L1 from different source bytes")
    rows = record(root / "capture", image, commit, 99, key, None, proof)
    path = root / "mode1-tape.json"
    runner.write_new(path, dict(case=key, image=image["sha256"], framework=framework,
                                fixture="sim-ess", exchanges=rows))
    cases = CASES[:11]
    mode_one = dict(selection, cases=[*cases, key], relations={}, prior_l1=str(prior),
                    tapes={**{k: selection["tapes"][k] for k in cases}, key: str(path)})
    for bad in (dict(mode_one, prior_l1=str(root / "failed")), dict(mode_one, prior_l1=str(root))):
        try:
            runner.prepare(bad, hil.plan())
        except (ValueError, OSError):
            continue
        raise AssertionError("accepted unfinished L1")
    replay(root, mode_one, "mode1", 0)
    isolated(root, framework, image, commit, selection, "ESS/wb14/PV6", "pv6", 100)
    isolated(root, framework, image, commit, selection, "ESS/15/active-pair", "active", 101)


def contaminated(root, selection):
    """Keep the original healthy trace and inject one ended USB stall in the first K2 health sample."""
    key = "ESS/workload/K2/standard"
    path = root / "contaminated.gz"
    injected = False
    with gzip.open(selection["tapes"][key], "rb") as source, gzip.open(path, "xb", compresslevel=1) as out:
        for line in source:
            if not injected and b'"usb_stall"' in line:
                row = runner.decode(line)
                if row["request"] == ["send", "drv", 2.0]:
                    row["reply"]["usb_stall"] = dict(active=False, count=1)
                    line = runner.hil_stress.encode(row)
                    injected = True
            out.write(line)
    require(injected, "no stress health sample")
    cases = [*CASES[:11], "ESS/workload/smoke", key, "ESS/workload/K2/extended"]
    tapes = {case: selection["tapes"][case] for case in cases}
    tapes[key] = str(path)
    bad = dict(selection, cases=cases, relations={}, tapes=tapes)
    rows = replay(root, bad, "contaminated", 2)
    failed = rows[-2]
    require(failed["id"] == key and failed["result"]["nested_exit"] == 3 and rows[-1]["verdict"] == "NOT RUN",
            failed)
    summary = runner.read_json(root / "contaminated" / failed["stress"] / "summary.json")
    require(summary["final"] == 3 and summary["duration_met"] is False
            and summary["health"]["usb_stall"]["count"] == 1, "contaminated session received credit")
    return runner.artifact(root / "contaminated/campaign.json")


def require_rejection(check, *values):
    try:
        check(*values)
    except runner.probe.BenchError:
        return
    raise AssertionError("accepted incomplete " + check.__name__)


def check_cleanup_failures(root, step):
    """Damage in-memory copies only. Keep the successful raw evidence unchanged."""
    if step["id"] == "ESS/wb11/L6":
        limits = runner.scenarios.bench_lim
        out = runner.read_json(root / step["record"] / "limits.json")["cases"]["L6"]
        limits.check_recovery(limits.CASES["L6"], out)
        out["trials"][-1]["follow"].pop()
        require_rejection(limits.check_recovery, limits.CASES["L6"], out)
    if "stress" in step:
        path = root / step["stress"]
        resets = {}
        plain = None
        with (path / "cases.jsonl").open("rb") as stream:
            for line in stream:
                row = runner.decode(line)
                if row["case"] == "plain":
                    plain = row
                if row["case"] in runner.stress.RESET_CASES:
                    resets[row["case"]] = row
                if plain and (len(resets) == len(runner.stress.RESET_CASES) or step["case"] == "K2/standard"):
                    break
        require(plain, "no plain K2 move")
        plain["operations"][0]["terminal"] = None
        require_rejection(runner.hil_stress.check_operations, plain, 0)
        if step["case"] == "K2/extended":
            require(set(resets) == set(runner.stress.RESET_CASES), "missing reset case")
            for reset in resets.values():
                runner.hil_stress.check_reset(reset)
                source = reset["profile"]["source_id"]
                reset["profile"]["source_id"] = reset["reset_profiles"][str(reset["address"])]["source_id"]
                require_rejection(runner.hil_stress.check_reset, reset)
                reset["profile"]["source_id"] = source
                reset["reset_witness"]["4"]["functions"][0] = 7
                require_rejection(runner.hil_stress.check_reset, reset)
                del reset["reset_witness"]["4"]
                require_rejection(runner.hil_stress.check_reset, reset)
        with (path / "cases.jsonl").open("rb") as stream:
            for line in stream:
                row = runner.decode(line)
                profile = row["profile"]
                if profile and "echo" in profile:
                    break
            else:
                raise AssertionError("no K2 inverse")
        args = (row["address"], row["position"])
        for field in ("standstill", "after_restore", "echo", "write", "rx"):
            bad = dict(profile, **{field: [] if isinstance(profile[field], list) else ""})
            require_rejection(runner.hil_stress.check_profile, bad, *args)
        with (path / "health.jsonl").open("rb") as stream:
            health = runner.decode(stream.readline())
        health["drv"]["pending"] = 1
        require_rejection(runner.hil_stress.check_health, health)
    if step["case"] == "group_stop_armed":
        with (root / step["record"] / "cases.jsonl").open("rb") as stream:
            raw = stream.readline()
        for field in ("after", "arms", "writes", "stops", "stop_id"):
            row = runner.decode(raw)
            if field == "stops":
                row["group_stops"].pop()
            elif field == "stop_id":
                row["start_case"]["arms"][0]["results"][1]["stop_id"] = 0
            else:
                row["start_case"][field] = {} if field == "after" else []
            require_rejection(runner.hil_soak.observation, row["case"], row)
    if step["case"] == "pt_trigger":
        with (root / step["record"] / "cases.jsonl").open("rb") as stream:
            raw = stream.readline()
        for field in ("after", "writes", "stops", "terminal"):
            row = runner.decode(raw)
            detail = row["pt_case"]
            if field == "stops":
                detail["snapshots"]["pt_stops"].pop()
            elif field == "terminal":
                detail["trial"]["run"]["session"]["members"][0]["result"]["completion"] = "unknown"
            else:
                detail["cleanup"][0][field] = {} if field == "after" else []
            require_rejection(runner.hil_soak.observation, row["case"], row)
    if step["id"] == "ESS/workload/smoke":
        with (root / step["record"] / "cases.jsonl").open("rb") as stream:
            row = runner.decode(stream.readline())
        row["stopped_before_restore"]["1"][0]["speed"] = 100
        require_rejection(runner.hil_soak.ending_states, row)
        del row["layout"]["4"]
        require_rejection(runner.hil_soak.check_layout, row, runner.records.load_baseline())
    if step["id"] == "ESS/workload/control/group_stop_fast":
        path = root / step["record"]
        with (path / "cases.jsonl").open("rb") as stream:
            raw = stream.readline()
        for field in ("readback", "stop", "stale", "drift"):
            row = runner.decode(raw)
            if field == "readback":
                row["profiles"]["1"]["readback"] = []
            elif field == "stale":
                row["cleanup_stops"]["1"]["operation_id"] = 1
            elif field == "drift":
                row["group_trials"][-1]["settling"]["1"]["position_words"] = [0, 902]
            else:
                row["cleanup_stops"]["1"] = None
            require_rejection(runner.hil_soak.observation, row["case"], row)


def campaign(root, framework, executable, controls=False, k1=False, trials=False, limit_trials=False,
             comparisons=False, trial=None, firmware=None):
    root.mkdir()
    owner = runner.artifact(executable)
    image = runner.artifact(firmware) if firmware else owner.copy()
    runner.write_new(root / "capture.json", dict(synthetic=True, framework=framework, image=image, native_owner=owner,
                                                 source=runner.source_inputs()))
    image["native_owner"] = owner["path"]
    commit = runner.source_inputs()["commit"]
    cases = [*CASES[:11], *runner.hil_soak.CONTROLS] if controls else CASES
    if trials:
        cases = [*CASES[:11], "ESS/wb04/H01", "ESS/wb04/H02", "ESS/wb10/R10", "ESS/wb18/RV",
                 *(f"ESS/wb14/{c}" for c in ("J0", "J1", "J2", "J3n", "PV1", "PV4", "PV3n")),
                 "ESS/wb13+21/P4", "ESS/wb13+21/P6", "ESS/wb13+21/P7"]
    if limit_trials:
        cases = [*CASES[:11], *(key for key, route in runner.ROUTES.items() if route.owner == "phase"),
                 *(key for key in runner.ROUTES if key.startswith("ESS/wb03/")),
                 "ESS/wb04/H04", "ESS/wb04/H05", "ESS/wb04/H08", "ESS/wb06/O5", "ESS/wb07/S1",
                 "ESS/wb07/R2a", "ESS/wb09/A1", "ESS/wb09/A2", "ESS/wb09/A7", "ESS/wb09/I1",
                 "ESS/wb11/L6", "ESS/wb11/S1", "ESS/wb11/S2", "ESS/wb11/S4", "ESS/wb14/V1", "ESS/wb15/T9",
                 "ESS/wb15/T7", "ESS/wb15/T8"]
    if comparisons:
        cases = [*CASES[:11], "ESS/wb06/O7h", "ESS/wb07/S3", "ESS/wb09/A6", "ESS/wb09/A11", "ESS/wb11/L7",
                 "ESS/wb12/H0", "ESS/wb12/H4/methods-24", "ESS/wb12/H8/choices-3", "ESS/wb12/H9/choices-2",
                 "ESS/wb12/H13", "ESS/wb13+21/W0b", "ESS/wb13+21/W0c", "ESS/wb13+21/B1", "ESS/wb13+21/P8",
                 "ESS/wb14/G2", "ESS/wb14/C4", "ESS/wb15/B", "ESS/wb15/T1", "ESS/wb16/A5"]
    if trial:
        cases = [*CASES[:11]]
        if trial == "ESS/wb13+21/W0c":
            cases.append("ESS/wb13+21/W0b")
        cases.append(trial)
    selected = cases
    cases = runner.expand_choices(cases)
    if k1:
        selected = [*CASES[:11], "ESS/workload/smoke", runner.hil_soak.CAMPAIGN]
        cases = [*selected[:-1], *runner.hil_soak.SEGMENTS]
    selection = dict(fixture="sim-ess", framework=framework, image=image["path"], cases=selected,
                     tapes={}, relations={})
    if not (trials or limit_trials or comparisons or trial):
        selection["relay_used"] = RELAYS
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
        elif sources := trial_sources(runner.ROUTES[key]):
            selection["relations"][key] = sources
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
    stall = contaminated(root, selection) if "ESS/workload/K2/extended" in cases else None
    steps = replay(root, selection, "diagnostic", 0)
    require([s["id"] for s in steps if s["verdict"] == "PASS"] == cases, "missing steps")
    if k1:
        result = runner.read_json(root / "diagnostic/campaign.json")["workloads"]["K1"]
        require(result["active_s"] >= 28800 and set(result["counts"]) == set(runner.soak.CASES),
                "missing K1 comparison")
    for step in steps:
        check_cleanup_failures(root / "diagnostic", step)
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
    if stall:
        require(runner.artifact(stall["path"]) == stall, "stress failure overwritten")
    print(framework, len(steps), "steps passed, D1 loss retained")
    if limit_trials:
        limits(root, framework, image, commit, selection)
    elif not (controls or k1 or trials or comparisons or trial):
        first_contact(root, framework, image)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arduino", type=Path)
    parser.add_argument("idf", type=Path)
    parser.add_argument("--arduino-image", type=Path, help="bind the transcript to a separately built Arduino binary")
    parser.add_argument("--idf-image", type=Path, help="bind the transcript to a separately built ESP-IDF binary")
    parser.add_argument("--replay-out", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--controls", action="store_true", help="run all fourteen one-case wired controls")
    mode.add_argument("--trials", action="store_true", help="run I/O, JOG, PV and PT comparisons")
    mode.add_argument("--limits", action="store_true", help="run selected starts, L1 and both S4 modes")
    mode.add_argument("--comparisons", action="store_true", help="exercise switch, PT, velocity, alarm and tuning trials")
    mode.add_argument("--k1", action="store_true", help="record and replay fourteen full K1 segments per image")
    mode.add_argument("--trial", metavar="ESS/...", help="record one ESS trial after the initial checks")
    args = parser.parse_args()
    if bool(args.arduino_image) != bool(args.idf_image) or (args.arduino_image and not args.replay_out):
        parser.error("supply both firmware images with a retained replay directory")
    if args.trial is not None and args.trial != runner.H9:
        route = runner.ROUTES.get(args.trial)
        if (not route or route.profile != "ESS" or route.owner in ("soak", "stress")
                or args.trial in CASES[:11] or args.trial == "ESS/wb11/S4/mode-1"):
            parser.error("select an individual ESS trial from hil.py --list. Use --limits for S4 mode 1")
    with ExitStack() as stack:
        denied = Mock(side_effect=AssertionError("attempted hardware access"))
        ports = SimpleNamespace(comports=denied)
        serial = SimpleNamespace(Serial=denied, tools=SimpleNamespace(list_ports=ports))
        stack.enter_context(patch.dict(sys.modules, {"serial": serial, "serial.tools.list_ports": ports}))
        stack.enter_context(patch.object(runner.probe, "open_port", denied))
        root = args.replay_out
        if root:
            root = runner.synthetic_output(root)
            root.mkdir(parents=True, exist_ok=False)
        else:
            root = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        if not args.replay_out:
            check_route_plans(args.arduino)
        for framework in runner.FRAMEWORKS:
            campaign(root / framework, framework, getattr(args, framework), args.controls, args.k1, args.trials,
                     args.limits, args.comparisons, args.trial, getattr(args, framework + "_image"))
            if not any((args.replay_out, args.controls, args.k1, args.trials, args.limits, args.comparisons, args.trial)):
                campaign(root / (framework + "-controls"), framework, getattr(args, framework), True)
                campaign(root / (framework + "-trials"), framework, getattr(args, framework), trials=True)
                campaign(root / (framework + "-limits"), framework, getattr(args, framework), limit_trials=True)
                campaign(root / (framework + "-comparisons"), framework, getattr(args, framework), comparisons=True)
        denied.assert_not_called()


if __name__ == "__main__":
    main()
