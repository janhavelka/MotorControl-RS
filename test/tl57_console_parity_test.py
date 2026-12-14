"""Validate the ordinary Arduino and IDF TL57 transcripts through the bench client."""
from copy import deepcopy
import json
import os
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import bench_probe as bench


def transcript(executable):
    console = bench.Console(None, clock=lambda: 0)
    handles, terminals, received = {}, [], []
    operation = None
    for line in subprocess.check_output([executable, "--transcript"], text=True, timeout=30).splitlines():
        item = json.loads(line, object_pairs_hook=bench.unique_object)
        if item["type"] == "traffic":
            console._dispatch(item)
            assert item["profile"] == bench.tl57.PROFILE
            if item["kind"] in ("TX", "RX"):
                decoded = item["decoded"]
                assert decoded["register_start"] == decoded["register_count"] == 1
                assert decoded["register_names"] == ["RAW_VERSION_WORD"]
                if item["kind"] == "RX":
                    received.append(decoded["exception_code"])
            continue
        request = item["id"]
        if request not in handles:
            command = "debug" if request == 10 else ("tl57-probe", "result", "result", "release")[(request - 20) % 4]
            handle = bench.Command(console, request, command, 0, 1, 2 if command == "tl57-probe" else None,
                                   None, operation if command in ("result", "release") else None)
            if command == "debug":
                handle.host_args = ("decoded",)
            handles[request] = console.pending[request] = handle
        console._dispatch(item)
        if item["command"] == "tl57-probe" and item["type"] == "reply":
            operation = handles[request].operation_id
        if item["type"] == "tl57_probe":
            terminals.append((item["raw_version"], item["detail"], item["execution"]))
            forged = dict(item, raw_version=1)
            try:
                bench.tl57.check_probe(forged, 2, False)
            except bench.BenchError:
                pass
            else:
                raise AssertionError("forged raw version accepted")
    assert received == [0, 1, 5, 255]
    assert terminals == [(0x4eea, 0, "acknowledged"), (None, 1, "rejected"),
                         (None, 5, "unknown"), (None, 255, "unknown")]
    return terminals


def read_transcript(executable):
    console = bench.Console(None, clock=lambda: 0)
    lines = subprocess.check_output([executable, "--read-transcript"], text=True, timeout=30).splitlines()
    events = [json.loads(line, object_pairs_hook=bench.unique_object) for line in lines]
    assert all(item["profile"] == bench.tl57.PROFILE for item in events)
    accepted = {item["id"]: item["operation_id"] for item in events if item.get("result") == "accepted"}
    assert set(accepted) == {100, 103, 105}
    terminal = {}
    for item in events:
        if "read_kind" not in item:
            continue
        console._check_operation_payload(item, None, pending=item["pending"])
        assert accepted[item["command_id"]] == item["operation_id"]
        if item["type"] == "tl57_read":
            terminal[item["read_kind"]] = item
        elif not item["pending"]:
            assert terminal[item["read_kind"]]["steps"] == item["steps"]
    versions, state, config = (terminal[key] for key in ("versions", "state", "config"))
    assert (versions["raw_version_1"], versions["raw_version_2"]) == (0x4EEA, 0xFFFF)
    assert state["reserved_status"] == 0x8000 and state["raw_alarm"] == 5 and state["alarm_kind"] == 4
    assert state["outputs"] == [False, True] and state["raw_outputs"] == 0x8006
    assert state["raw_position"] == -1000 and state["speed_rpm"] == -32768 and state["position_meaning"] == "unresolved"
    assert config["subdivision"] == 1600 and config["configured_loop"] == "closed" and config["negative_limit"] == -200
    assert len(config["steps"]) == 8 and config["steps"][-1]["received_length"] == 39
    assert config["input_assignments"][1] == {"raw_function": 7, "known": False, "normally_closed": False}
    for forged in (dict(state, raw_position=1000), dict(config, latest_us=0), dict(versions, raw_version_1=1)):
        try:
            console._check_operation_payload(forged, None)
        except bench.BenchError:
            pass
        else:
            raise AssertionError("forged typed TL57 observation accepted")
    return terminal


def action_transcript(executable):
    lines = subprocess.check_output([executable, "--action-transcript"], text=True, timeout=30).splitlines()
    events = [json.loads(line, object_pairs_hook=bench.unique_object) for line in lines]
    terminal = {}
    for item in events:
        assert item["profile"] == bench.tl57.PROFILE
        if "action_word" not in item:
            continue
        bench.tl57.check_action(item, item["pending"])
        if item["type"] == "tl57_action":
            terminal[item["action_word"]] = item
        elif not item["pending"]:
            assert terminal[item["action_word"]]["steps"] == item["steps"]
    assert set(terminal) == {32, 64, 768, 1024, 1280, 1536}
    stop = terminal[32]
    for forged in (dict(stop, speed_rpm=1), dict(stop, steps=stop["steps"][:1]), dict(stop, execution="unknown")):
        try:
            bench.tl57.check_action(forged, False)
        except bench.BenchError:
            pass
        else:
            raise AssertionError("unobserved TL57 stop accepted")
    return terminal


def move_transcript(executable):
    lines = subprocess.check_output([executable, "--move-transcript"], text=True, timeout=30).splitlines()
    events = [json.loads(line, object_pairs_hook=bench.unique_object) for line in lines]
    results = {}
    for item in events:
        assert item["profile"] == bench.tl57.PROFILE
        if "position_kind" not in item:
            continue
        bench.tl57.check_move(item, item["pending"])
        if item["type"] == "tl57_move":
            results[item["completion"]] = item
        elif not item["pending"]:
            assert results[item["completion"]]["steps"] == item["steps"]
    assert set(results) == {"commanded_endpoint", "feedback_endpoint", "native_cycle"}
    terminal = results["commanded_endpoint"]
    assert terminal["endpoint_pulses"] == -1000
    for forged in (dict(terminal, raw_position=1000), dict(terminal, steps=terminal["steps"][:-1]),
                   dict(terminal, completion="feedback_endpoint")):
        try:
            bench.tl57.check_move(forged, False)
        except bench.BenchError:
            pass
        else:
            raise AssertionError("invalid TL57 position completion accepted")
    return results


def jog_transcript(executable):
    lines = subprocess.check_output([executable, "--jog-transcript"], text=True, timeout=30).splitlines()
    events = [json.loads(line, object_pairs_hook=bench.unique_object) for line in lines]
    terminal = []
    for item in events:
        if "jog_rpm" not in item:
            continue
        bench.tl57.check_jog(item, item["pending"])
        if item["type"] == "tl57_jog":
            terminal.append(item)
        elif not item["pending"]:
            assert item["stop_steps"] == terminal[-1]["stop_steps"]
    assert len(terminal) == 2 and terminal[0] == terminal[1]
    result = terminal[0]
    for forged in (dict(result, stop_steps=result["stop_steps"][:1]), dict(result, jog_rpm=100),
                   dict(result, activity_hex=""), dict(result, stop_execution="unknown")):
        try:
            bench.tl57.check_jog(forged, False)
        except bench.BenchError:
            pass
        else:
            raise AssertionError("invalid TL57 JOG witness accepted")
    return terminal


def path_transcript(executable):
    console = bench.Console(None, clock=lambda: 0)
    lines = subprocess.check_output([executable, "--path-transcript"], text=True, timeout=30).splitlines()
    events = [json.loads(line, object_pairs_hook=bench.unique_object) for line in lines]
    terminal = []
    for item in events:
        assert item["profile"] == bench.tl57.PROFILE
        if "path_kind" not in item:
            continue
        console._check_operation_payload(item, None, pending=item["pending"])
        if item["type"] == "tl57_path":
            terminal.append(item)
        elif not item["pending"]:
            assert terminal[-1]["steps"] == item["steps"]
    assert [(t["path_kind"], t["read_only"], t["effect"]) for t in terminal] == [
        ("position", False, "verified"), ("position", True, "not_written"), ("policy", False, "verified")]
    edit, read, policy = terminal
    assert edit["target"] == -5 and read["target"] == -5 and policy["busy_policy"] == "ignore"
    assert all(s["reg"] not in (78, 79) for t in terminal for s in t["steps"])
    pair = edit["steps"][1]

    def framed(head):
        return (head + bench.wire_crc(head).to_bytes(2, "little")).hex().upper()

    control = dict(pair, function=6, reg=78, tx_hex=framed(bytes((2, 6, 0, 78, 0, 1))))
    rejected = dict(pair, rx_hex=framed(bytes((2, 0x90, 1))), execution="rejected")
    for forged in (dict(edit, target=-6), dict(edit, effect="written"), dict(edit, steps=edit["steps"][:-1]),
                   dict(edit, steps=[edit["steps"][0], control] + edit["steps"][2:]),
                   dict(edit, steps=[edit["steps"][0], rejected] + edit["steps"][2:]),
                   dict(read, fields=[dict(read["fields"][0], prior=[0, 0])] + read["fields"][1:]),
                   dict(policy, slot=1), dict(read, read_only=False)):
        try:
            bench.tl57.check_path(forged, False)
        except bench.BenchError:
            pass
        else:
            raise AssertionError("invalid TL57 path evidence accepted")
    return terminal


def home_transcript(executable):
    console = bench.Console(None, clock=lambda: 0)
    lines = subprocess.check_output([executable, "--home-transcript"], text=True, timeout=30).splitlines()
    events = [json.loads(line, object_pairs_hook=bench.unique_object) for line in lines]
    settings, homes = [], []
    for item in events:
        assert item["profile"] == bench.tl57.PROFILE
        if "settings_kind" not in item and "home_kind" not in item:
            continue
        console._check_operation_payload(item, None, pending=item["pending"])
        if item["type"] == "tl57_settings":
            settings.append(item)
        elif item["type"] == "tl57_home":
            homes.append(item)
    assert [(t["settings_kind"], t["read_only"], t["effect"]) for t in settings] == [
        ("homing", False, "verified"), ("homing", True, "not_written"), ("soft_limits", False, "verified")]
    edit, read, limits = settings
    assert edit["method"] == 35 and read["offset"] == -2
    assert (limits["positive"], limits["negative"], limits["limit_stop"], limits["enabled"]) == (1000, -1000, "emergency", True)
    assert [s["function"] for s in limits["steps"]] == [3, 3, 16, 16, 6, 6, 3, 3]
    assert all(s["reg"] not in (78, 79) for t in settings for s in t["steps"])
    assert len(homes) == 1
    home = homes[0]
    assert (home["method"], home["completed"], home["needs_stop"], home["native_zero_reference"]) == (35, True, False, True)
    assert [s["phase"] for s in home["steps"]] == ["config", "state", "start", "poll"]

    def framed(head):
        return (head + bench.wire_crc(head).to_bytes(2, "little")).hex().upper()

    half = dict(limits["steps"][2], function=6, tx_hex=framed(bytes((2, 6, 0, 0x46, 0, 0))))
    unhomed = dict(home["steps"][3], rx_hex=framed(bytes((2, 3, 14, 0, 1) + (0,) * 12)))
    for forged, check in ((dict(limits, positive=999), bench.tl57.check_path),
                          (dict(limits, steps=limits["steps"][:2] + [half] + limits["steps"][3:]), bench.tl57.check_path),
                          (dict(edit, offset=1), bench.tl57.check_path), (dict(read, settings_kind="limits"), bench.tl57.check_path),
                          (dict(home, native_zero_reference=False), bench.tl57.check_home),
                          (dict(home, needs_stop=True), bench.tl57.check_home),
                          (dict(home, steps=home["steps"][:3] + [unhomed]), bench.tl57.check_home),
                          (dict(home, steps=home["steps"][:2] + [home["steps"][2]] * 2), bench.tl57.check_home),
                          (dict(home, execution="unknown"), bench.tl57.check_home)):
        try:
            check(forged, False)
        except bench.BenchError:
            pass
        else:
            raise AssertionError("invalid TL57 home or limit evidence accepted")
    return settings, homes


def io_transcript(executable):
    console = bench.Console(None, clock=lambda: 0)
    lines = subprocess.check_output([executable, "--io-transcript"], text=True, timeout=30).splitlines()
    events = [json.loads(line, object_pairs_hook=bench.unique_object) for line in lines]
    settings = []
    for item in events:
        assert item["profile"] == bench.tl57.PROFILE
        if "settings_kind" not in item:
            continue
        console._check_operation_payload(item, None, pending=item["pending"])
        if item["type"] == "tl57_settings":
            settings.append(item)
    assert [(t["command"], t["settings_kind"], t["read_only"], t["effect"], t["check"]) for t in settings] == [
        ("tl57-io", "inputs", False, "verified", "none"), ("tl57-io", "inputs", False, "not_written", "protected_change"),
        ("tl57-io", "outputs", False, "verified", "none"), ("tl57-direction", "direction", False, "verified", "none"),
        ("tl57-direction", "direction", True, "not_written", "none")]
    inputs, refused, outputs, direction, read = settings
    assert inputs["functions"] == [1, 2, 3, 14, 0] and inputs["fields"][0]["desired"] == [0xE0]
    assert [s["function"] for s in refused["steps"]] == [3] and not refused["value_known"]
    assert [(s["function"], s["reg"]) for s in outputs["steps"]] == [(3, 0x1B), (3, 0x1F), (6, 0x1D), (6, 0x1F), (3, 0x1B), (3, 0x1F)]
    assert outputs["forced"] == 2 and outputs["functions"] == [1, 10]
    assert direction["reference_may_have_changed"] and direction["reversed"] is True
    assert not read["reference_may_have_changed"] and read["subdivision"] == 1000
    assert all(s["reg"] not in (78, 79) for t in settings for s in t["steps"])
    for forged in (dict(refused, check="none"), dict(read, check="trigger_polarity"), dict(direction, reference_may_have_changed=False),
                   dict(outputs, forced=3), dict(inputs, functions=[1, 2, 3, 7, 0]), dict(inputs, settings_kind="outputs"),
                   dict(outputs, steps=outputs["steps"][:2] + outputs["steps"][3:])):
        try:
            bench.tl57.check_path(forged, False)
        except bench.BenchError:
            pass
        else:
            raise AssertionError("invalid TL57 I/O or direction evidence accepted")
    return settings


def serial_transcript(executable):
    console = bench.Console(None, clock=lambda: 0)
    lines = subprocess.check_output([executable, "--serial-transcript"], text=True, timeout=30).splitlines()
    events = [json.loads(line, object_pairs_hook=bench.unique_object) for line in lines]
    settings, status = [], []
    for item in events:
        assert item["profile"] == bench.tl57.PROFILE
        if item.get("command") == "tl57-serial" and "transition" in item:
            status.append(item)
        if "settings_kind" not in item:
            continue
        console._check_operation_payload(item, None, pending=item["pending"])
        if item["type"] == "tl57_settings":
            settings.append(item)
    assert [(t["command"], t["settings_kind"], t["read_only"], t["outcome"], t["effect"], t["check"]) for t in settings] == [
        ("tl57-serial", "serial", False, "acknowledged", "written", "none"),
        ("tl57-serial", "serial", True, "observed", "not_written", "none"),
        ("tl57-serial", "serial", True, "observed", "not_written", "none"),
        ("tl57-persistence", "save", False, "acknowledged", "written", "none"),
        ("tl57-serial", "serial", True, "observed", "not_written", "none"),
        ("tl57-serial", "serial", False, "reply_error", "not_written", "serial_source")]
    change, before, after, save, read, refused = settings
    assert [(s["function"], s["reg"]) for s in change["steps"]] == [(3, 0x20), (6, 0x20)]
    assert change["fields"][0]["desired"] == [5] and change["transition_state"] == "active"
    assert (before["address"], before["activation"], after["address"], after["activation"]) == (2, "stored_inactive", 5, "active")
    assert before["serial_check"] and after["serial_check"] and after["transition_state"] == "succeeded"
    assert [(s["function"], s["reg"]) for s in save["steps"]] == [(6, 0x4F)] and save["fields"][0]["desired"] == [0x200]
    assert (save["durability"], save["stored_format"], save["serial_route_change"]) == ("unverified", 1, True)
    assert read["serial_field"] == "baud" and read["stored"] == 1 and not read["serial_check"]
    assert [s["function"] for s in refused["steps"]] == [3] and refused["serial_field"] == "format"
    assert [t["transition"] for t in status] == [False, True] and status[1]["activation"] == "active"

    def framed(head):
        return (head + bench.wire_crc(head).to_bytes(2, "little")).hex().upper()

    restore = dict(save["steps"][0], tx_hex=framed(bytes((2, 6, 0, 0x4F, 1, 0))),
                   rx_hex=framed(bytes((2, 6, 0, 0x4F, 1, 0))))
    for forged in (dict(save, durability="unknown"), dict(save, steps=[restore]),
                   dict(save, fields=[dict(save["fields"][0], desired=[0x100])]),
                   dict(change, outcome="observed"), dict(change, check="serial_source"),
                   dict(change, steps=change["steps"] + [before["steps"][0]]), dict(change, serial_field="baud"),
                   dict(read, serial_check=True, read_only=False), dict(read, activation="active"),
                   dict(before, activation="bogus"), dict(refused, check="protected_change"),
                   dict(save, restart="performed"), dict(read, stored=2)):
        try:
            bench.tl57.check_path(forged, False)
        except bench.BenchError:
            pass
        else:
            raise AssertionError("invalid TL57 serial or save evidence accepted")
    return settings, status


def scan_transcript(executable):
    """Pass the TL57 scan replies through the client: one profile, raw version only, no replay."""
    output = subprocess.check_output([executable], text=True, timeout=60,
                                     env=dict(os.environ, MOTORCONTROLRS_TL57_SCAN_OUTPUT="1"))
    records = [json.loads(line, object_pairs_hook=bench.unique_object) for line in output.splitlines()]
    replies = [item for item in records if item["type"] == "reply" and item["command"] == "discover"]
    assert [r["id"] for r in replies] == [3, 13, 14], records
    item, busy, ambiguous = replies
    tl_args = ("profile", bench.tl57.PROFILE)
    assert bench.discovery_arguments(tl_args + ("tuple", "115200", "8O1"))["profile"] == bench.tl57.PROFILE
    for args in (("manufacturer", "lichuan"), tl_args + ("identity",), tl_args + ("tuple", "57600", "8N1")):
        try:
            bench.discovery_arguments(args)
        except ValueError:
            pass
        else:
            raise AssertionError(args)

    def dispatch(report, args=("inspect",)):
        console = bench.Console(None, clock=lambda: 0)
        command = bench.Command(console, report["id"], "discover", 0, 1, None, None, None)
        command.host_args = args
        console.pending[command.id] = command
        console._dispatch(report)
        assert command.terminal == report

    dispatch(item)
    dispatch(busy, ("profile", "ess_rs", "addresses", "2", "3"))
    dispatch(ambiguous, tl_args)  # The client refuses the manufacturer selector before sending it.
    assert item["profile"] == busy["profile"] == bench.tl57.PROFILE and not busy["ok"]
    assert ambiguous["profile"] == "unknown" and ambiguous["result"] == "ambiguous_profile"
    findings = item["scan"]["findings"]
    assert [f["raw_version"] for f in findings] == [None, 0x4EEA]
    assert [f["execution"] for f in findings] == ["rejected", "acknowledged"]
    for index, key, value in ((1, "profile", bench.lc57.PROFILE), (1, "raw_version", 1),
                              (1, "manufacturer_confirmed", True), (1, "identity_known", False),
                              (0, "execution", "unknown"), (1, "tx_hex", "0203001000018437")):
        tampered = deepcopy(item)
        tampered["scan"]["findings"][index][key] = value
        try:
            dispatch(tampered)
        except bench.BenchError:
            pass
        else:
            raise AssertionError((index, key))
    return [(f["raw_version"], f["execution"], f["tx_hex"]) for f in findings]


if __name__ == "__main__":
    assert len(sys.argv) == 5 and transcript(sys.argv[1]) == transcript(sys.argv[2])
    assert scan_transcript(sys.argv[3]) == scan_transcript(sys.argv[4])
    assert read_transcript(sys.argv[1]) == read_transcript(sys.argv[2])
    assert action_transcript(sys.argv[1]) == action_transcript(sys.argv[2])
    assert jog_transcript(sys.argv[1]) == jog_transcript(sys.argv[2])
    assert move_transcript(sys.argv[1]) == move_transcript(sys.argv[2])
    assert path_transcript(sys.argv[1]) == path_transcript(sys.argv[2])
    assert home_transcript(sys.argv[1]) == home_transcript(sys.argv[2])
    assert io_transcript(sys.argv[1]) == io_transcript(sys.argv[2])
    assert serial_transcript(sys.argv[1]) == serial_transcript(sys.argv[2])
