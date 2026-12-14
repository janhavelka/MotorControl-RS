"""Pass both applications' probe and retained operation transcripts through the bench client."""
from copy import deepcopy
import json
import os
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import bench_probe as bench


def rejects_forgery(validate, item):
    try:
        validate(item, False)
    except bench.BenchError:
        return
    raise AssertionError(("forged terminal evidence", item))


def check(executable):
    output = subprocess.check_output([executable, "--lc57-fixtures"], text=True, timeout=30)
    console = bench.Console(None, clock=lambda: 0)
    requests = {100: "debug", 101: "profile-list", 102: "lc57-probe", 103: "result", 104: "result", 105: "release",
                106: "lc57-probe", 107: "lc57-probe", 108: "lc57-probe", 116: "release", 117: "release", 118: "release",
                121: "result", 122: "result", 123: "result", 124: "result", 126: "result", 127: "result",
                128: "result", 129: "result", 130: "result"}
    expected_codes = {102: None, 106: 4, 107: 5, 108: 255}
    handles = {}
    seen = set()
    transmissions = {}
    responses = []
    current = None
    for line in output.splitlines():
        item = json.loads(line, object_pairs_hook=bench.unique_object)
        if item["type"] == "traffic":
            console._dispatch(item)
            assert item["profile"] == bench.lc57.PROFILE and item["mode"] == "decoded", item
            if item["kind"] == "TX":
                assert item["raw_hex"] == "02030010000185FC", item
                transmissions[item["sequence"]] = item["transaction"]
            if item["kind"] == "RX":
                assert transmissions[item["expected_request_sequence"]] == item["transaction"], item
                assert item["decoded"]["register_start"] == 16, item
                responses.append(item["decoded"]["exception_code"])
            continue
        request = item["id"]
        if request not in handles:
            command = requests[request]
            operation = item["operation_id"] if request >= 121 else current if command in ("result", "release") else None
            handle = bench.Command(console, request, command, 0, 1, 2 if command == "lc57-probe" else None,
                                   None, operation)
            if command == "debug":
                handle.host_args = ("decoded",)
            handles[request] = handle
            console.pending[request] = handle
        handle = handles[request]
        console._dispatch(item)
        if handle.command == "lc57-probe" and item["type"] == "reply":
            assert handle.accepted and item["address"] == 2, item
            current = handle.operation_id
        if item["type"] == "lc57_probe":
            code = expected_codes[request]
            assert request not in seen and item["detail"] == (code or 0), item
            assert item["execution"] == ("acknowledged" if code is None else "rejected" if code == 4 else "unknown"), item
            seen.add(request)
        if request == 103:
            assert item["pending"] is True, item
        if request == 104:
            assert item["pending"] is False and item["ok"], item
        if request == 121:
            assert item["pending"] is True and item["read_kind"] == "state", item
        if request == 122:
            assert item["ok"] and item["completed_steps"] == 8 and item["raw_status_2401"] == 0x803F, item
            rejects_forgery(bench.lc57.check_read, dict(item, raw_status_2401=0))
            tampered = deepcopy(item)
            tampered["feedback_position_raw"]["bits"] ^= 1
            rejects_forgery(bench.lc57.check_read, tampered)
            names = ("ready", "alarm", "position_complete_bit", "home_complete_bit", "speed_reached", "limit")
            qualified = dict(item, status_word_qualified=True, status_flags=dict.fromkeys(names, True))
            bench.lc57.check_read(qualified, False)
            qualified["status_flags"]["alarm"] = False
            rejects_forgery(bench.lc57.check_read, qualified)
        if request == 123:
            assert item["pending"] and item["action_kind"] == "emergency_stop", item
        if request == 124:
            assert item["ok"] and item["execution"] == "acknowledged" and item["completion"] == "not_observed", item
            tampered = deepcopy(item)
            tampered["steps"][0]["received_length"] += 1
            rejects_forgery(bench.lc57.check_action, tampered)
            rejects_forgery(bench.lc57.check_action, dict(item, execution="unknown"))
        if request == 126:
            assert item["pending"] and item["position_kind"] == "native", item
        if request == 127:
            assert item["ok"] and item["execution"] == "acknowledged" and item["completion"] == "unobserved", item
            for index, field, value in ((0, "first", 0x2403), (2, "rx_hex", "0206240200170000")):
                tampered = deepcopy(item)
                tampered["writes"][index][field] = value
                rejects_forgery(bench.lc57.check_position, tampered)
        if request == 128:
            assert item["pending"] and item["profile"] == bench.lc57.PROFILE, item
        if request == 129:
            assert item["ok"] and item["execution"] == "acknowledged" and item["completion"] == "not_observed", item
            for key, value in (("completion", "observed"), ("speed_reached", True)):
                rejects_forgery(bench.lc57.check_velocity, dict(item, **{key: value}))
        if request == 130:
            assert item["stop_rebound"] and item["stop_before_recovery"]["tx_accepted"] == 0, item
            tampered = deepcopy(item)
            tampered["stop_before_recovery"]["tx_accepted"] = 1
            rejects_forgery(bench.lc57.check_velocity, tampered)
    assert set(handles) == set(requests) and seen == set(expected_codes), (set(handles), seen)
    assert len(transmissions) == 4 and responses == [0, 4, 5, 255], responses
    assert all(handle.terminal is not None for handle in handles.values()) and not console.operations


def check_typed_results(executable, expected):
    env = dict(os.environ, MOTORCONTROLRS_LC57_STAGE07_OUTPUT="1", MOTORCONTROLRS_LC57_STAGE08_OUTPUT="1",
               MOTORCONTROLRS_LC57_STAGE09_OUTPUT="1", MOTORCONTROLRS_LC57_STAGE10_OUTPUT="1")
    output = subprocess.check_output([executable], text=True, timeout=30, env=env)
    console = bench.Console(None, clock=lambda: 0)
    seen = set()
    for line in output.splitlines():
        item = json.loads(line, object_pairs_hook=bench.unique_object)
        key = next(key for key in expected if key in item)
        assert key not in seen and item["ok"], item
        handle = bench.Command(console, item["id"], "result", 0, 1, None, None, item["operation_id"])
        console.pending[handle.id] = handle
        console._dispatch(item)
        assert handle.terminal == item
        if key == "position_kind":
            tampered = deepcopy(item)
            tampered["setup_execution"] = "acknowledged"
            rejects_forgery(bench.lc57.check_position, tampered)
        elif key == "velocity_kind":
            tampered = deepcopy(item)
            tampered["writes"][2]["value"] = 0
            rejects_forgery(bench.lc57.check_velocity, tampered)
        elif key == "home_kind":
            for field, value in (("reference_established", True), ("travel_completion_observed", True),
                                 ("home_complete_low_observed", False), ("stop_required", False)):
                rejects_forgery(bench.lc57.check_home, dict(item, **{field: value}))
        elif item["settings_kind"] in ("save", "factory_restore"):
            rejects_forgery(bench.lc57.check_settings, dict(item, durability="verified"))
        elif item["settings_kind"] == "address":
            tampered = deepcopy(item)
            tampered["check"]["rx_hex"] = "02" + tampered["check"]["rx_hex"][2:]
            rejects_forgery(bench.lc57.check_settings, tampered)
        else:
            tampered = deepcopy(item)
            slot = 0 if item["settings_kind"] == "native_set" else 6
            tampered["readback"][slot] ^= 1
            rejects_forgery(bench.lc57.check_settings, tampered)
            if item["settings_kind"] == "native_set":
                assert item["previous"] != item["candidate"]
                rejects_forgery(bench.lc57.check_settings, dict(item, write=None))
                write = dict(item["write"], received_length=9)
                rejects_forgery(bench.lc57.check_settings, dict(item, write=write))
                write = dict(item["write"], execution="rejected")
                rejected = dict(item, write=write, outcome="reply_error", ok=False, verified=False,
                                readback=None, value_known=False)
                del rejected["raw"], rejected["value"]
                rejects_forgery(bench.lc57.check_settings, rejected)
        seen.add(key)
    assert seen == set(expected)


def check_read_values(executable):
    output = subprocess.check_output([executable], text=True, timeout=30,
                                     env=dict(os.environ, MOTORCONTROLRS_LC57_READ_OUTPUT="1"))
    fields = {"config": "raw_stop_time", "segment": "speed_rpm", "jog": "raw_speed", "home": "raw_method"}
    for line in output.splitlines():
        item = json.loads(line, object_pairs_hook=bench.unique_object)
        field = fields.pop(item["read_kind"])
        bench.lc57.check_read(item, False)
        rejects_forgery(bench.lc57.check_read, dict(item, **{field: item[field] ^ 1}))
    assert not fields


def check_scan(executable):
    output = subprocess.check_output([executable], text=True, timeout=30,
                                     env=dict(os.environ, MOTORCONTROLRS_LC57_SCAN_OUTPUT="1"))
    records = [json.loads(line, object_pairs_hook=bench.unique_object) for line in output.splitlines()]
    replies = [item for item in records if item["type"] == "reply" and item["command"] == "discover"]
    assert [r["id"] for r in replies] == [3, 13, 14, 5], records
    item, busy, unsupported, unknown = replies
    lc_args = ("profile", bench.lc57.PROFILE)
    assert bench.discovery_arguments(lc_args)["profile"] == bench.lc57.PROFILE
    # Two reviewed Lichuan scan profiles: the manufacturer filter is refused before TX.
    for args in (("manufacturer", "lichuan"), lc_args + ("identity",),
                 lc_args + ("tuple", "115200", "8N1"), lc_args + ("tuple", "38400", "8E1")):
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
    dispatch(unsupported, lc_args)
    dispatch(unknown, lc_args)  # Firmware with no single route for a selector can return this grammar refusal.
    assert unknown["result"] == "ambiguous_profile"
    assert not busy["ok"] and busy["scan"] == item["scan"] and busy["profile"] == bench.lc57.PROFILE
    assert not unsupported["ok"] and unsupported["scan"]["phase"] == 0
    for bad_reply in (dict(unsupported, profile="ess_rs"), dict(unknown, ok=True), dict(unknown, scan=item["scan"])):
        try:
            dispatch(bad_reply, lc_args)
        except bench.BenchError:
            pass
        else:
            raise AssertionError(bad_reply)
    assert item["profile"] == bench.lc57.PROFILE
    assert [f["raw_subdivision"] for f in item["scan"]["findings"]] == [None, 4660]
    for key, value in (("profile", "ess_rs"), ("raw_subdivision", 0), ("manufacturer_confirmed", True),
                       ("identity_known", False)):
        tampered = deepcopy(item)
        tampered["scan"]["findings"][1][key] = value
        try:
            dispatch(tampered)
        except bench.BenchError:
            pass
        else:
            raise AssertionError(tampered)


if __name__ == "__main__":
    if len(sys.argv) != 23:
        raise SystemExit("expected the Arduino and IDF application and LC57BK operation test executables")
    for binary in sys.argv[1:3]:
        check(binary)
        check_read_values(binary)
    for binary in sys.argv[3:5]:
        check_typed_results(binary, ("position_kind", "velocity_kind"))
    for binary in sys.argv[5:7]:
        check_typed_results(binary, ("settings_kind",))
    for binary in sys.argv[7:9]:
        check_typed_results(binary, ("home_kind",))
    for binary in sys.argv[9:21]:
        check_typed_results(binary, ("settings_kind",))
    for binary in sys.argv[21:23]:
        check_scan(binary)
    print("Both LC57BK application transcripts passed client validation.")
