"""Exercise host framing and finite campaigns using a fake serial stream only."""

import copy
import importlib.util
import io
import json
import math
import subprocess
import sys
import tempfile
import threading
import time
from contextlib import redirect_stderr
from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
SPEC = importlib.util.spec_from_file_location("bench_probe", ROOT / "scripts/bench_probe.py")
bench = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(bench)

# Fixture keys of a wiring reply from an image with the board table. "host" is
# consistent with any declared value when no board table is present.
WIRING_KEYS = dict(sources=["host"] * 6, board=None, fixture="absent")


class EvidenceImports(unittest.TestCase):
    def test_selected_relation_excludes_other_campaigns(self):
        import bench_link
        import bench_scenarios
        import bench_multi
        import bench_motion
        import bench_repeat
        import bench_soak_wired
        import bench_stress
        from unittest.mock import patch

        evidence = ["--position-relation", "unused.json"]
        for scenario in ("outputs", "position", "angle", "stop", "input-start-single", "input-start-shared",
                         "position-interrupt", "pt-segments", "velocity-jog-pv", "alarms-failures", "control-tuning"):
            error = io.StringIO()
            with self.subTest(scenario=scenario), redirect_stderr(error), self.assertRaises(SystemExit):
                bench_scenarios.arguments(["--scenario", scenario, "--plan-only", *evidence])
            self.assertIn("scenario-specific arguments", error.getvalue())
        folder = ["--run-dir", "unused", "--firmware", "unused.bin", "--commit", "unused"]
        for parse, options in ((bench_multi.arguments, ["--group", "MOTION", *folder]),
                               (bench_link.arguments, ["--case", "W1", *folder]),
                               (bench_soak_wired.arguments, [*folder, "--relay-used", "relay1=0,relay2=0"]),
                               (bench_repeat.main, ["--out", "unused", "--plan-only"]),
                               (bench_motion.main, ["--phase", "forward", "--out", "unused", "--plan-only"]),
                               (bench_stress.main, ["--out", "unused", "--duration", "0"])):
            error = io.StringIO()
            with self.subTest(parse=parse), redirect_stderr(error), self.assertRaises(SystemExit), \
                    patch.object(sys, "argv", ["test", *options, *evidence]):
                parse()
            self.assertIn("unrecognized arguments: --position-relation", error.getvalue())

    def test_error_and_helpers_have_one_identity_across_supported_imports(self):
        import _bench_evidence as evidence
        import bench_probe as imported
        import bench_motion
        import bench_repeat
        import bench_session
        import bench_scenarios

        alias_spec = importlib.util.spec_from_file_location("bench_evidence_import_alias", ROOT / "scripts/bench_probe.py")
        alias = importlib.util.module_from_spec(alias_spec)
        alias_spec.loader.exec_module(alias)
        for module in (bench, imported, alias, bench_motion, bench_repeat, bench_session, bench_scenarios.probe):
            self.assertIs(module.BenchError, evidence.BenchError)
        for name in ("wire_crc", "check_counts", "unique_object", "invalid_constant",
                     "evidence_age_valid", "evidence_age_deadline", "_reply_status",
                     "home_arguments", "move_arguments", "velocity_arguments",
                     "ACTION_KINDS", "HOME_EVIDENCE_COLUMNS", "HOST_BAUDS", "TYPED_WINDOWS"):
            self.assertIs(getattr(bench, name), getattr(evidence, name))
            self.assertIs(getattr(imported, name), getattr(evidence, name))
        for name in ("operation_id", "check_probe", "check_read_evidence", "check_capture_read",
                     "check_typed_read", "check_state_values", "check_state_block", "check_cached_state",
                     "check_action", "check_move", "check_position_interrupt", "check_velocity", "check_home"):
            self.assertIs(getattr(bench.Console, "_" + name), getattr(evidence, name))
            self.assertIs(getattr(imported.Console, "_" + name), getattr(evidence, name))
        with self.assertRaises(imported.BenchError):
            evidence.check_counts({"count": True}, ("count",), "fixture")

    def test_pure_module_import_and_validation_need_no_session_or_io(self):
        # A fresh interpreter makes this independent of already imported sessions.
        code = '''
import builtins
import importlib.abc
import json
import sys
import time
sys.path.insert(0, sys.argv[1])
class ForbiddenSession(importlib.abc.MetaPathFinder):
    def find_spec(self, fullname, path=None, target=None):
        if fullname.split(".")[0] in {"bench_probe", "serial"}:
            raise AssertionError("pure evidence imported session/serial")
sys.meta_path.insert(0, ForbiddenSession())

def forbidden(*args, **kwargs):
    raise AssertionError("pure evidence performed file/clock I/O")
builtins.open = forbidden
time.monotonic = time.time = time.sleep = forbidden
import _bench_evidence as evidence
assert not hasattr(evidence, "Console")
assert evidence.wire_crc(bytes.fromhex("01030200017984")) == 0
evidence.check_counts({"count": 1}, ("count",), "fixture")
fixtures = json.loads(sys.argv[2])
evidence.check_typed_read(fixtures["state"], "state", 1)
evidence.check_action(fixtures["action"], "enable", 1, None)
evidence.check_move(fixtures["move"], 1, tuple(fixtures["move_args"]))
evidence.check_position_interrupt(fixtures["interrupt"], 1, 40)
evidence.check_velocity(fixtures["velocity"], 1, tuple(fixtures["velocity_args"]))
evidence.check_home(fixtures["home"], 1, tuple(fixtures["home_args"]))
assert "bench_probe" not in sys.modules and "serial" not in sys.modules
'''
        fixtures = dict(state=typed_terminal(2, "state"), action=action_terminal(2, "enable"),
                        move=move_terminal(2), interrupt=position_interrupt_terminal(2), velocity=velocity_terminal(2), home=home_terminal(2),
                        move_args=Framing.MOVE_ARGS, velocity_args=Framing.VELOCITY_ARGS, home_args=Framing.HOME_ARGS)
        result = subprocess.run([sys.executable, "-I", "-B", "-c", code, str(ROOT / "scripts"),
                                 json.dumps(fixtures)],
                                capture_output=True, text=True, timeout=15)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_direct_script_help_resolves_private_module_outside_repository(self):
        with tempfile.TemporaryDirectory() as directory:
            result = subprocess.run([sys.executable, "-B", str(ROOT / "scripts/bench_probe.py"), "--help"],
                                    cwd=directory, capture_output=True, text=True, timeout=15)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("--port", result.stdout)
        self.assertIn("capture-read", result.stdout)

    def test_reply_status_preserves_length_address_function_crc_and_echo_precedence(self):
        read = bytes.fromhex("01030200017984")
        write = bytes.fromhex("01060010000149CF")
        cases = (
            (b"", 4, 1, 3, 7, None, ("FRAME_ERROR", 2, 2)),
            (read[:-1], 6, 1, 3, 7, None, ("FRAME_ERROR", 2, 2)),
            (bytes([2]) + read[1:], 7, 1, 3, 7, None, ("FRAME_ERROR", 3, 3)),
            (read[:1] + bytes([4]) + read[2:], 7, 1, 3, 7, None, ("FRAME_ERROR", 4, 4)),
            (read[:2] + bytes([4]) + read[3:], 7, 1, 3, 7, None, ("FRAME_ERROR", 5, 5)),
            (write[:-1] + bytes([0]), 8, 1, 6, 8, (0x10, 2), ("CRC_ERROR", 6, 6)),
            (write, 8, 1, 6, 8, (0x10, 2), ("FRAME_ERROR", 7, 7)),
            (write, 8, 1, 6, 8, (0x10, 1), ("OK", 0, 0)),
        )
        for raw, received, address, function, length, echo, expected in cases:
            with self.subTest(raw=raw.hex(), echo=echo):
                self.assertEqual(bench._reply_status(raw, received, address, function, length, echo), expected)


def encoded(item):
    return (json.dumps(item) + "\n").encode("ascii")


def reply(request_id, command, **fields):
    if command == "debug":
        fields.setdefault("missed", 0)
        fields.setdefault("skipped", 0)
        fields.setdefault("owner", dict(phase="IDLE", busy=False, recovery_required=False, pending=0, retained=0))
        fields.setdefault("capture", dict(mode="timer", faults=0, max_poll_gap_us=12))
        fields.setdefault("memory", dict(valid=True, stack_free_bytes=2000, internal_free=10000, psram_free=100000))
    if command in ("status", "health"):
        fields.setdefault("state_blocks", [dict(block=i, valid=False, current=False, fresh=False, source="absent",
            target=0, address=0, generation=0, operation_id=0, attempt_known=False, last_attempt_ok=False,
            last_attempt_us=0, last_attempt_target=0, last_attempt_address=0, last_attempt_generation=0,
            last_attempt_operation_id=0, last_attempt_status="OK", last_attempt_detail=0, last_success_us=0,
            observed_earliest_us=0, observed_latest_us=0, delivered_us=0, invalidated_us=0, age_us=None, value=None) for i in range(3)])
        fields["state_blocks"][2].setdefault("current_config_operation_id", 0)
        fields["state_blocks"][2].setdefault("interpretation_current", False)
        for key, value in dict(now_us=20000, stale_after_ms=5000, selected_target=1, selected_address=1,
            selected_generation=9, monitoring="disabled", atomic_snapshot=False, sample_time="drive_internal_age_undocumented",
            communication_known=False, communication_target=0, communication_address=0, communication_generation=0,
            communication_earliest_us=0, communication_latest_us=0, age_source="model_probe", communication_age_us=None).items():
            fields.setdefault(key, value)
        if command == "health":
            fields.setdefault("alarms", "unknown"); fields.setdefault("state", "unknown")
    if command in {"probe", "capture-read", "experiment-read", "recover"} and (fields.get("result") == "accepted"
            or fields.get("type") in {"probe", "capture_read", "experiment_read", "recovery"}):
        fields.setdefault("operation_id", request_id + 100)
        if fields.get("type") in {"probe", "capture_read", "experiment_read", "recovery"}:
            fields.setdefault("command_id", request_id)
    return {"type": "reply", "id": request_id, "command": command,
            "profile": "ess_rs", "ok": True, **fields}


def load_reply(request_id, settings=(0, 0, 0), **fields):
    return reply(request_id, "load", **dict(zip(bench.LOAD_FIELDS, settings)),
                 ready=True, capture_mode="timer", elapsed_us=20000,
                 work_us=4000, work_iterations=2, console_lines=2,
                 cpu_valid=False, cpu0_busy_pct=None, cpu1_busy_pct=None,
                 console_dropped=0, capture_us=800, capture_samples=200,
                 timer_callbacks=180, sample_gap_limit_us=85,
                 sample_gap_exceeded=False, capture_high_water=7,
                 owner_gap_max_us=5001, capture_gap_max_us=10,
                 work_stack_free_bytes=2500, **fields)


def driver_terminal(request_id, update=False):
    """Independent signed/pair read vectors and one direction update."""
    frames = [(0x10, 1, True, bytes.fromhex("01060010000149CF")),
              (0x10, 1, False, bytes.fromhex("01030200017984"))] if update else [
        (0x10, 2, False, bytes.fromhex("01030400000640E862")),
        (0x17, 3, False, bytes.fromhex("0103060000000000002175")),
        (0x37, 4, False, bytes.fromhex("010308000100020003000469FA")),
        (0x50, 2, False, bytes.fromhex("01030400000001FA33"))]
    # Seal literal register payloads independently; the production builder is absent.
    evidence = []
    for index, (reg, count, write, raw) in enumerate(frames):
        raw = raw[:-2] + bench.wire_crc(raw[:-2]).to_bytes(2, "little")
        evidence.append([index, reg, count, write, 0, raw.hex(), len(raw), 8, True, True, True, False,
                         1100 + index * 100, 1110 + index * 100, 1120 + index * 100, 1, "OK", 0, 0, 1000 if index == 0 else 1020 + index * 100])
    return reply(request_id, "driver", type="driver", command_id=request_id, operation_id=request_id + 100,
                 driver=True, driver_kind="update" if update else "read", state="succeeded", outcome="success",
                 status="OK", detail=0, target=1, address=1, generation=9, configuration_generation=3,
                 started_us=1000, deadline_us=20000, stationary_valid_until_us=20000, serviced_us=evidence[-1][14], completed_steps=len(evidence),
                 fields=1 if update else 0, effects=1 if update else 0, uncertain=False, atomic=False, active_settings_known=False,
                 progress_columns=bench.DRIVER_PROGRESS_COLUMNS,
                 progress=[[1, 0x10, 0, 1, True, True, 1, False, 0, "acknowledged"]] if update else [],
                 evidence_columns=bench.DRIVER_EVIDENCE_COLUMNS, evidence=evidence,
                 observation=None if update else dict(raw=[0, 1600, 0, 0, 0, 1, 0], known_fields=127,
                     positive_words=[1, 2], negative_words=[3, 4], pair_known=True,
                     positive_bits=65538, negative_bits=196612, signed_limits="measured_order_0",
                     native_scale="position_increments", limits_decoded=True, positive_limit=65538, negative_limit=196612))


def position_start_speed_terminal(request_id):
    """Independent FC03 prior FFFF, FC06 3000 and FC03 3000 vectors."""
    item = driver_terminal(request_id, True)
    item.update(type="motion-profile-start-speed", command="motion-profile-start-speed",
                driver_group="position_start_speed", echo_readback_policy=False,
                settlement="checked_ack_readback", requested_native=3000, physical_scaling_known=False,
                prior=dict(operation_id=request_id + 100, raw=65535, known_fields=0,
                           raw_hex="010302FFFFB9F4", attempted_us=700, earliest_us=800,
                           latest_us=810, delivered_us=820))
    item["progress"] = [[1, 0x20, 65535, 3000, True, True, 3000, False, 0, "acknowledged"]]
    for row, raw in zip(item["evidence"], ("010600200BB88F42", "0103020BB8BF06")):
        row[1] = 0x20; row[5] = raw; row[6] = len(raw) // 2
    return item


def homing_auxiliary_terminal(request_id, choice=7):
    """Independent auxiliary FC06/FC03 vectors for all twelve enumerated choices."""
    vectors = (
        ("01060030000089C5", "0103020000B844"),
        ("0106003000014805", "01030200017984"),
        ("0106003000020804", "01030200023985"),
        ("010600300003C9C4", "0103020003F845"),
        ("0106003000048806", "0103020004B987"),
        ("01060030000549C6", "01030200057847"),
        ("01060030000609C7", "01030200063846"),
        ("010600300007C807", "0103020007F986"),
        ("0106003000088803", "0103020008B982"),
        ("01060030000949C3", "01030200097842"),
        ("01060030000A09C2", "010302000A3843"),
        ("01060030000BC802", "010302000BF983"))
    item = driver_terminal(request_id, True)
    item.update(type="home-auxiliary", command="home-auxiliary", driver_group="homing_auxiliary",
                echo_readback_policy=False, settlement="checked_ack_readback", requested_choice=choice,
                active_policy_qualified=False, prior=dict(operation_id=request_id + 100,
                    raw=65535, known_fields=0, raw_hex="010302FFFFB9F4",
                    attempted_us=700, earliest_us=800, latest_us=810, delivered_us=820))
    item["progress"] = [[1, 0x30, 65535, choice, True, True, choice, False, 0, "acknowledged"]]
    for row, raw in zip(item["evidence"], vectors[choice]):
        row[1] = 0x30; row[5] = raw; row[6] = len(raw) // 2
    return item


def typed_terminal(request_id, kind):
    """Literal independently reviewed windows/vectors, not firmware helpers."""
    fixtures = (
        ((0, 4), "0103000000044409", "0103084EEA12340001A58103E3"),
    ) if kind == "identity" else (
        ((0x1D, 3), "0103001D000395CD", "010306003C00320064D154"),
    ) if kind == "velocity_parameters" else (
        ((0x30, 7), "0103003000070407", "01030E00070018003C001E00641234ABCDEE29"),
    ) if kind == "homing_parameters" else (
        ((6, 7), "010300060007E409", "01030E00008011A5F5000312345678FFFF8106"),
    ) if kind == "state" else (
        ((0x10, 2), "010300100002C5CE", "01030400010640A9A3"),
        ((0x13, 3), "010300130003F40E", "010306002A00020003D972"),
        ((0x17, 3), "010300170003B5CF", "0103060001000100018CB5"),
        ((0x40, 5), "010300400005841D", "01030AA5F50000000100020011557C"),
        ((0x100, 2), "010301000002C5F7", "010304000210005633"),
    )
    steps = []
    for index, ((first, count), tx, rx) in enumerate(fixtures):
        steps.append(dict(step=index, first=first, count=count, event=0, status="OK", detail=0,
                          frame_error=0, qualified=True, attempted_us=1000 if index == 0 else 1100 + index * 1000, earliest_us=2000 + index * 1000,
                          latest_us=2050 + index * 1000, delivered_us=2100 + index * 1000,
                          tx=tx, rx=rx, received_length=len(rx) // 2, tx_accepted=8,
                          execution_unknown=False, transport_detail=1))
    command = {"velocity_parameters": "velocity-read", "homing_parameters": "home-read"}.get(kind, "read-" + kind)
    result = reply(request_id, command, type="read", command_id=request_id,
                   operation_id=request_id + 100, read_kind=kind, state="succeeded", outcome="success",
                   status="OK", detail=0, target=1, address=1, generation=9, started_us=1000,
                   deadline_us=20000, serviced_us=steps[-1]["delivered_us"], completed_steps=len(steps),
                   active_serial=dict(known=True, baud=115200, data_bits=8, parity=1, stop_bits=1), steps=steps)
    if kind == "velocity_parameters":
        result["configuration_generation"] = 3
        result[kind] = dict(raw_speed=60, raw_acceleration_time=50, raw_deceleration_time=100,
                            acceleration_time_in_range=True, deceleration_time_in_range=True,
                            speed_signed_resolution=7, speed_scale_resolution=5, ramp_scale_resolution=5)
    elif kind == "homing_parameters":
        result["configuration_generation"] = 3
        result[kind] = dict(raw_auxiliary=7, raw_method=24, raw_search_speed=60, raw_return_speed=30,
                            raw_ramp_time=100, raw_offset_words=[0x1234, 0xABCD],
                            auxiliary_known=True, method_known=True, method_support="implemented",
                            search_speed_in_range=True, return_speed_in_range=True, ramp_time_in_range=True,
                            speed_scale_resolution=5, ramp_scale_resolution=5,
                            offset_word_order_resolution=9, offset_signed_resolution=7, offset_scale_resolution=5)
    elif kind == "identity":
        result[kind] = dict(raw_model=0x4EEA, raw_version=0x1234, raw_active_node=1, raw_dip=0xA581,
                            active_node_known=True, active_node=1, model_resolution=2, version_resolution=3,
                            dip_resolution=4, dip_issues=320, model="mapping_unresolved", firmware="mapping_unresolved",
                            dip="mapping_conflict_unresolved")
    elif kind == "state":
        result["decode_config"] = dict(operation_id=90, word_order_known=True, word_order=1, algorithm_known=True, algorithm=2)
        result["state_blocks"] = [
            dict(block=0, config_operation_id=90, raw_alarm=0, alarm_known=True, raw_motion=0x8011, unknown_motion_bits=0x8000,
                 in_position=True, homing_complete=False, running=False, alarm_flag=False, released=True, enabled=False,
                 positive_soft_limit=False, negative_soft_limit=False),
            dict(block=1, config_operation_id=90, raw_inputs=0xA5F5, raw_outputs=3, unknown_input_bits=0xA5F0, unknown_output_bits=0,
                 inputs=[True, False, True, False], outputs=[True, True], levels="logical_valid_not_voltage"),
            dict(block=2, config_operation_id=90, position_words=[0x1234, 0x5678], raw_speed=0xFFFF, pair_known=True,
                 raw_position=0x56781234, position_source=2, word_order_resolution=0, position_source_resolution=0,
                 position_signed_resolution=7, position_scale_resolution=5, speed_signed_resolution=7, speed_unit_resolution=8,
                 physical_units="unresolved", raw_encoder_counts=None)]
    else:
        result[kind] = dict(raw=dict(direction=1, subdivision=1600, custom_node=42, baud=2, format=3,
                                    over_limit_stop=1, soft_limit_enable=1, word_order=1,
                                    input_polarity=0xA5F5, algorithm=2, encoder_resolution=4096),
                            known=dict(direction=True, baud=True, format=True, over_limit_stop=True,
                                       soft_limit_enable=True, word_order=True, algorithm=True),
                            unknown_polarity_bits=0xA5F0, subdivision_resolution=5, encoder_resolution=0,
                            subdivision_issues=4, custom_node_issues=64, over_limit_stop_issues=1024,
                            soft_limit_issues=256, encoder_scale_source=3,
                            stored_serial=dict(baud_code=2, format_code=3, activation="power_cycle_required"),
                            units="command_scale_unresolved_encoder_readback_only",
                            inputs=[dict(function=value, known=True, inverted=bool(5 & (1 << index)),
                                         wiring=0, level_known=False, level=None)
                                    for index, value in enumerate((0, 1, 2, 17))])
    return result


def cached_state(request_id, command="health"):
    item = reply(request_id, command, readiness="unknown", communication="current", alarms="clear", state="observed")
    values = typed_terminal(2, "state")["state_blocks"]
    item["now_us"] = 5000
    if command == "status": item["uptime_ms"] = 5
    item.update(communication_known=True, communication_target=1, communication_address=1, communication_generation=9,
                communication_earliest_us=1000, communication_latest_us=4050, communication_age_us=4000)
    # Every block comes from the same 0x0006/7 reply and shares its provenance.
    for index, block in enumerate(item["state_blocks"]):
        block.update(valid=True, current=True, fresh=True, source="checked_rtu_register", target=1, address=1, generation=9,
            operation_id=102, attempt_known=True, last_attempt_ok=True, last_attempt_us=1000,
            last_attempt_target=1, last_attempt_address=1, last_attempt_generation=9, last_attempt_operation_id=102,
            last_success_us=2050, observed_earliest_us=1000, observed_latest_us=2050, delivered_us=2100,
            age_us=4000, value=values[index])
    item["state_blocks"][2].update(current_config_operation_id=90, interpretation_current=True)
    return item


class TypedSerial:
    """Read operation storage survives inspections until explicit release."""
    def __init__(self, mutate=None, admission_only=False):
        self.retained = {}
        self.mutate = mutate
        self.admission_only = admission_only

    def __call__(self, request_id, command, args):
        if command == "read" or (command in ("velocity", "home") and args and args[0] == "read"):
            kind = {"velocity": "velocity_parameters", "home": "homing_parameters"}.get(command, args[0])
            terminal = typed_terminal(request_id, kind)
            if self.mutate:
                self.mutate(terminal)
            self.retained[terminal["operation_id"]] = terminal
            accepted = reply(request_id, terminal["command"], result="accepted", address=1,
                             operation_id=request_id + 100, read_kind=kind)
            return encoded(accepted) + (b"" if self.admission_only else encoded(terminal))
        if command == "result":
            original = self.retained[int(args[0])]
            return encoded({**original, "type": "reply", "id": request_id, "command": "result"})
        if command == "release":
            self.retained.pop(int(args[0]))
        return Serial.normal(request_id, command, args)


def traffic_record(sequence=1, kind="TX", mode="decoded"):
    def frame(prefix):
        return (prefix + bench.wire_crc(prefix).to_bytes(2, "little")).hex()
    request = frame(bytes((1,3,0,0,0,1)))
    response = frame(bytes((1,3,2,0x4e,0xea)))
    rx = kind == "RX"
    return dict(type="traffic", profile="ess_rs", mode=mode, sequence=sequence, transaction=1,
        kind=kind, at_us=200 if rx else 100, start_us=150 if rx else 0, end_us=190 if rx else 0,
        uncertainty_us=2 if rx else 0, length=7 if rx else 8, code=0, complete=True,
        raw_hex=response if rx else request, expected_request_hex=request if rx and mode=="decoded" else "",
        expected_request_sequence=1 if rx and mode=="decoded" else 0,
        decode_status="OK" if mode=="decoded" else None, decode_detail=0, frame_error=0,
        decoded=dict(address=1,function=3,register_start=0,register_count=1,exception=False,exception_code=0,
            words=[20202] if rx else [],function_name="read_registers",register_names=["DRIVER_MODEL"]) if mode=="decoded" else None)


def motion_profile_reply(request_id, action="inspect", restored=False, pending=False, current_start=30):
    words = [30, 50, 50, 60, 0, 5000]
    current = [current_start, *words[1:]]
    def frame(prefix):
        return (prefix + bench.wire_crc(prefix).to_bytes(2, "little")).hex()
    read_tx = frame(bytes((1, 3, 0, 0x20, 0, 6)))
    write_tx = frame(bytes((1, 16, 0, 0x21, 0, 5, 10)) + b"".join(x.to_bytes(2, "big") for x in words[1:]))
    data = reply(request_id, "motion-profile", request=action, result="accepted",
        pending=pending, saved=True, restored=restored and not pending, session_ok=not pending,
        phase=(2 if pending else 3) if restored else 1, address=1, configuration_generation=3, serial_generation=1,
        original=list(words), current=list(current), tx_hex=write_tx if restored and pending else read_tx,
        rx_hex="" if pending else frame(bytes((1, 3, 12)) + b"".join(x.to_bytes(2, "big") for x in current)),
        tx_accepted=0 if pending else 8, tx_complete=not pending, closure_qualified=not pending,
        closure_earliest_us=0 if pending else 3000, closure_latest_us=0 if pending else 3200,
        delivered_us=0 if pending else 3300, deadline_us=10000, execution_unknown=False, error="none",
        write_tx_hex="", write_reply_hex="", write_tx_accepted=0, write_tx_complete=False,
        write_closure_qualified=False, write_closure_earliest_us=0, write_closure_latest_us=0,
        write_delivered_us=0, write_execution_unknown=False, restore_unsettled=False,
        write_deadline_us=10000 if restored else 0, write_configuration_generation=3 if restored else 0,
        write_serial_generation=1 if restored else 0, write_binding_generation=9 if restored else 0)
    if restored and not pending:
        data.update(write_tx_hex=write_tx, write_reply_hex=frame(bytes((1, 16, 0, 0x21, 0, 5))),
            write_tx_accepted=19, write_tx_complete=True, write_closure_qualified=True,
            write_closure_earliest_us=1100, write_closure_latest_us=1200, write_delivered_us=1300)
    if action == "forget":
        for key in ("pending", "saved", "restored", "session_ok", "tx_complete", "closure_qualified",
                    "execution_unknown", "write_tx_complete", "write_closure_qualified", "write_execution_unknown", "restore_unsettled"):
            data[key] = False
        for key in ("phase", "address", "configuration_generation", "serial_generation", "tx_accepted", "deadline_us",
                    "closure_earliest_us", "closure_latest_us", "delivered_us", "write_tx_accepted",
                    "write_closure_earliest_us", "write_closure_latest_us", "write_delivered_us", "write_deadline_us",
                    "write_configuration_generation", "write_serial_generation", "write_binding_generation"):
            data[key] = 0
        for key in ("tx_hex", "rx_hex", "write_tx_hex", "write_reply_hex"):
            data[key] = ""
        data["original"] = [0] * 6
        data["current"] = [0] * 6
    return data


def action_terminal(request_id, command, policy=None):
    tx = {"enable": "0106002D001299CE", "motor-release": "0106002D0011D9CF",
          "alarm-clear": "0106002D0021D9DB", "position-clear": "0106002D0031D817", "stop": "0106002701003851" if policy == "normal" else "01060027020038A1"}[command]
    if command == "position-clear":
        prefix = bytes((1, 6, 0, 0x2D, 0, 0x31))
        tx = (prefix + bench.wire_crc(prefix).to_bytes(2, "little")).hex()
    motion = 17 if command == "motor-release" else 1
    raw = bytes((1, 3, 4, 0, 0, 0, 0 if command == "position-clear" else motion))
    rx = (raw + bench.wire_crc(raw).to_bytes(2, "little")).hex()
    empty = dict(step=0, event=0, raw_hex="", received_length=0, tx_accepted=0, tx_complete=False,
        response_confirmed=False, qualified=False, execution_unknown=False, earliest_us=0,
        latest_us=0, delivered_us=0, transport_detail=0, status="OK", detail=0, frame_error=0)
    write = dict(empty, raw_hex=tx, received_length=8, tx_accepted=8, tx_complete=True,
        response_confirmed=True, qualified=True, earliest_us=1100, latest_us=1200, delivered_us=1250)
    observation = dict(write, step=1, raw_hex=rx, received_length=9, earliest_us=2000, latest_us=2200, delivered_us=2300)
    result = reply(request_id, command, type="action", command_id=request_id, operation_id=request_id + 100,
        action_kind=bench.ACTION_KINDS[command], stop_policy=policy, read_kind=None, capture_read=False,
        recovery=False, target=1, address=1, generation=9, state="succeeded", outcome="observed",
        execution="acknowledged", completion="observed", observation_known=True, interrupted_by_stop=False, raw_alarm=0,
        raw_motion=motion, started_us=1000, deadline_us=10000, serviced_us=2300, polls=1,
        write_evidence=write, last_observation=observation, failure_evidence=empty)
    if command == "position-clear":
        result.update(device_position=0, position_clear_qualified=True, raw_position=0, raw_motion=None, raw_alarm=None)
    return result


class ActionSerial:
    def __init__(self, mutate=None):
        self.retained = {}
        self.mutate = mutate

    def __call__(self, request_id, command, args):
        if command in bench.ACTION_COMMANDS:
            terminal = action_terminal(request_id, command, args[0] if command == "stop" else None)
            if self.mutate: self.mutate(terminal)
            self.retained[request_id + 100] = terminal
            return encoded(reply(request_id, command, result="accepted", operation_id=request_id + 100, address=1)) + encoded(terminal)
        if command == "result":
            return encoded(dict(self.retained[int(args[0])], type="reply", id=request_id, command="result"))
        if command == "release": self.retained.pop(int(args[0]), None)
        return Serial.normal(request_id, command, args)


class StopRetentionSerial(ActionSerial):
    """Explicit admission records, without duplicating the firmware allocator."""
    def __init__(self, records, *, deliver=True):
        super().__init__()
        self.records = iter(records)
        self.deliver = deliver

    def __call__(self, request_id, command, args):
        if command == "stop":
            metadata = next(self.records)
            metadata = {} if metadata is None else metadata
            address = int(args[1]) if len(args) > 1 else 1
            terminal = action_terminal(request_id, command, args[0])
            if self.mutate: self.mutate(terminal)
            terminal.update(metadata, address=address, target=address)
            for key in ("write_evidence", "last_observation"):
                if not terminal[key]["raw_hex"]: continue
                prefix = bytes((address,)) + bytes.fromhex(terminal[key]["raw_hex"])[1:-2]
                terminal[key]["raw_hex"] = (prefix + bench.wire_crc(prefix).to_bytes(2, "little")).hex()
            self.retained[request_id + 100] = terminal
            accepted = reply(request_id, command, result="accepted", operation_id=request_id + 100, address=address)
            accepted.update(metadata)
            return encoded(accepted) + (encoded(terminal) if self.deliver else b"")
        return super().__call__(request_id, command, args)


def move_terminal(request_id):
    empty = dict(step=0, event=0, raw_hex="", received_length=0, tx_accepted=0, tx_complete=False,
        response_confirmed=False, qualified=False, execution_unknown=False, earliest_us=0,
        latest_us=0, delivered_us=0, transport_detail=0, status="OK", detail=0, frame_error=0)
    def frame(step, prefix, tx_size, first, last, delivered):
        raw = bytes(prefix)
        raw += bench.wire_crc(raw).to_bytes(2, "little")
        return dict(empty, step=step, raw_hex=raw.hex(), received_length=len(raw), tx_accepted=tx_size,
            tx_complete=True, response_confirmed=True, qualified=True, earliest_us=first,
            latest_us=last, delivered_us=delivered)
    return reply(request_id, "move-relative", type="move", command_id=request_id, operation_id=request_id + 100,
        move_kind="relative", action_kind=None, read_kind=None, capture_read=False, recovery=False,
        target=1, address=1, generation=9, configuration_generation=3, state="succeeded", outcome="observed",
        status="OK", detail=0, setup_execution="acknowledged", execution="acknowledged", completion="observed",
        staging_applied=True, uncertain=False, running_observed=True, observation_known=True, interrupted_by_stop=False,
        raw_alarm=0, raw_motion=1, started_us=1000, deadline_us=10000, serviced_us=4300, polls=2,
        native_rpm=60, ramp="configured", staging_words=[100, 100, 60, 0, 1000],
        requested=dict(numerator=1000, denominator=1, unit="steps", frame=0, relative=True, wrapped=False, angle_path=2, half_turn_tie=0, basis=0, rounding=0,
            approximate=False, rational_radians=True, radians=None, maximum_quantization_error=0, maximum_approximation_error=None),
        effective_native=1000, displacement_native=1000, endpoint_known=False, endpoint_native=0,
        zero_displacement=False, exact_arithmetic=True, rounding_error=0, approximation_error_bound=0, requested_native_approximate=None,
        prerequisites=dict(target=1, generation=9, configuration_generation=3, observed_us=900, maximum_age_us=10000,
            raw_alarm=0, raw_motion=1, command_units_verified=True, relative_basis_verified=True,
            negative_encoding_verified=False, configured_ramp_verified=True, serial_inputs_permit=True,
            readiness_qualified=True, word_order_known=True, word_order=0, start_speed_known=True, start_speed=10),
        reference=dict(target=0, generation=0, configuration_generation=0, native_known=False, native_position=0, basis=0, source=0, observed_us=0, maximum_age_us=0),
        staging_evidence=frame(0, [1, 16, 0, 0x21, 0, 5], 19, 1100, 1200, 1250),
        trigger_evidence=frame(1, [1, 6, 0, 0x27, 0, 1], 8, 2000, 2100, 2150),
        activity_evidence=frame(2, [1, 3, 4, 0, 0, 0, 4], 8, 3000, 3200, 3300),
        last_observation=frame(3, [1, 3, 4, 0, 0, 0, 1], 8, 4000, 4200, 4300), failure_evidence=empty)


def position_interrupt_terminal(request_id, original_id=40, relative=True):
    empty = dict(step=0, event=0, raw_hex="", received_length=0, tx_accepted=0, tx_complete=False,
        response_confirmed=False, qualified=False, execution_unknown=False, earliest_us=0,
        latest_us=0, delivered_us=0, transport_detail=0, status="OK", detail=0, frame_error=0)
    # Independent RTU vectors: FC06 MOTION_COMMAND, serial interrupt bit 3 plus
    # relative bit 0 (0x0009), or absolute bits 2/0 (0x000D).
    trigger = dict(empty, step=1, raw_hex="010600270009f9c7" if relative else "01060027000df804",
        received_length=8, tx_accepted=8, tx_complete=True, response_confirmed=True, qualified=True,
        earliest_us=1100, latest_us=1200, delivered_us=1250)
    return reply(request_id, "position-interrupt", type="move", command_id=request_id, operation_id=request_id + 100,
        ok=False, move_kind="relative" if relative else "absolute", position_interrupt=True,
        action_kind=None, read_kind=None, capture_read=False, recovery=False,
        target=1, address=1, generation=9, configuration_generation=3, state="succeeded", outcome="acknowledged",
        status="OK", detail=0, setup_execution="not_transmitted", execution="acknowledged", completion="not_observed",
        setup="stored", staging_applied=False, uncertain=False, observation_known=False, running_observed=False,
        endpoint_known=False, displacement_known=False, interrupted_by_stop=False,
        started_us=1000, deadline_us=10000, serviced_us=1250, native_rpm=60,
        staging_words=[100, 100, 60, 0, 1000], trigger_step=1, trigger_evidence=trigger, failure_evidence=empty,
        stored=dict(original_operation_id=original_id, target=1, address=1, generation=9, configuration_generation=3,
            subdivision=1000, word_order=0, relative=relative, qualified=True, qualified_us=900, maximum_age_us=10000,
            start_speed=10, acceleration_time=100, deceleration_time=100, speed=60, target_bits=1000),
        relation=dict(original_operation_id=original_id, replacement_operation_id=request_id + 100, observation_superseded=True))


class MoveSerial:
    def __init__(self, mutate=None, admission_only=False):
        self.retained = {}
        self.mutate = mutate
        self.admission_only = admission_only

    def __call__(self, request_id, command, args):
        if command == "move":
            terminal = move_terminal(request_id)
            if self.mutate: self.mutate(terminal)
            self.retained[request_id + 100] = terminal
            accepted = reply(request_id, "move-relative", result="accepted", operation_id=request_id + 100, address=1)
            return encoded(accepted) + (b"" if self.admission_only else encoded(terminal))
        if command in bench.ACTION_COMMANDS:
            terminal = action_terminal(request_id, command, args[0] if command == "stop" else None)
            self.retained[request_id + 100] = terminal
            return encoded(reply(request_id, command, result="accepted", operation_id=request_id + 100, address=1)) + encoded(terminal)
        if command == "read":
            terminal = typed_terminal(request_id, args[0])
            if args[0] == "state":
                # Campaign cleanup must prove zero speed separately from the
                # non-running flag; the generic raw-decoder vector is 0xFFFF.
                prefix = bytes.fromhex(terminal["steps"][0]["rx"])[:15] + b"\0\0"
                terminal["steps"][0]["rx"] = (prefix + bench.wire_crc(prefix).to_bytes(2, "little")).hex()
                terminal["state_blocks"][2]["raw_speed"] = 0
            self.retained[request_id + 100] = terminal
            return encoded(reply(request_id, "read-" + args[0], result="accepted", operation_id=request_id + 100, address=1, read_kind=args[0])) + encoded(terminal)
        if command == "result":
            return encoded(dict(self.retained[int(args[0])], type="reply", id=request_id, command="result"))
        if command == "release": self.retained.pop(int(args[0]), None)
        return Serial.normal(request_id, command, args)


def home_terminal(request_id):
    empty = [0, 0, "", 0, 0, False, False, False, False, 0, 0, 0, 0, "OK", 0, 0]
    def frame(step, prefix, at):
        raw = bytes(prefix); raw += bench.wire_crc(raw).to_bytes(2, "little")
        return [step, 0, raw.hex(), len(raw), 21 if step == 0 else 8, True, True, True, False,
                at, at + 10, at + 20, 1, "OK", 0, 0]
    staging = frame(0, (1,16,0,0x31,0,6), 1100)
    trigger = frame(1, (1,6,0,0x27,0,16), 1200)
    completion = frame(2, (1,3,4,0,0,0,3), 1300)
    zero = frame(3, (1,3,4,0,0,0,0), 1400)
    return reply(request_id, "home", type="home", command_id=request_id, operation_id=request_id+100,
        home=True, read_kind=None, action_kind=None, move_kind=None, capture_read=False, recovery=False,
        state="succeeded", outcome="observed", status="OK", detail=0, setup_execution="acknowledged",
        execution="acknowledged", completion="observed", target=1, address=1, generation=9,
        configuration_generation=3, started_us=1000, deadline_us=1000000, serviced_us=1420, polls=1,
        phase=3, method=35, staging_words=[35,60,30,100,0,0], staging_applied=True, uncertain=False,
        running_observed=False, homed_low_observed=True, observation_known=True, raw_alarm=0, raw_motion=3,
        raw_position_words=[0,0], interrupted_by_stop=False, completion_observed_us=1250,
        prerequisites=dict(observed_us=1000,maximum_age_us=100000,raw_motion=1,auxiliary=7,reference_semantics_qualified=True,qualified_parameters=[35,60,30,100]),
        evidence_columns=bench.HOME_EVIDENCE_COLUMNS, staging_evidence=staging, trigger_evidence=trigger,
        activity_evidence=list(empty), low_evidence=list(empty), last_observation=completion,
        completion_evidence=completion, zero_evidence=zero, failure_evidence=list(empty))


class HomeSerial(MoveSerial):
    def __call__(self, request_id, command, args):
        if command == "home":
            terminal = home_terminal(request_id)
            if self.mutate: self.mutate(terminal)
            self.retained[request_id+100] = terminal
            return encoded(reply(request_id, "home", result="accepted", operation_id=request_id+100, address=1)) + encoded(terminal)
        return super().__call__(request_id, command, args)


class Clock:
    def __init__(self):
        self.now = 0.0

    def __call__(self):
        return self.now

    def sleep(self, delay):
        self.now += delay


def velocity_terminal(request_id):
    original = move_terminal(request_id)
    empty = original["failure_evidence"]
    def frame(step, prefix, tx_size, timestamp):
        raw = bytes(prefix); raw += bench.wire_crc(raw).to_bytes(2, "little")
        return dict(empty, step=step, raw_hex=raw.hex(), received_length=len(raw), tx_accepted=tx_size,
                    tx_complete=True, response_confirmed=True, qualified=True,
                    earliest_us=timestamp, latest_us=timestamp + 50, delivered_us=timestamp + 100)
    return reply(request_id, "velocity", type="velocity", command_id=request_id, operation_id=request_id + 100,
        velocity=True, target=1, address=1, generation=9, configuration_generation=3, state="succeeded", outcome="observed",
        status="OK", detail=0, setup_execution="acknowledged", execution="acknowledged", completion="observed",
        staging_applied=True, uncertain=False, needs_stop=False, running_observed=True, service_missed=False,
        observation_known=True, interrupted_by_stop=False, raw_alarm=0, raw_motion=4,
        started_us=1000, deadline_us=1000000, stop_due_us=501000, serviced_us=503100, polls=1, phase=3,
        native_rpm=60, ramp="configured", staging_words=[60, 100, 100], requested_ramp_ms=[0, 0], stop_policy="normal",
        requested=dict(numerator=60, denominator=1, position_unit=3, time_unit=1, frame=0, duration_us=500000, rounding=0,
            approximate=False, maximum_quantization_error_rpm=0, maximum_approximation_error_rpm=0,
            acceleration=0, deceleration=0, acceleration_unit=[0, 0, 0], deceleration_unit=[0, 0, 0], ramp_rounding=0),
        exact_arithmetic=True, rounding_error=0, approximation_error_bound=0, requested_rpm_approximate=0,
        stop_execution="acknowledged", stop_completion="observed", stop_outcome="observed",
        staging_evidence=frame(0, [1, 16, 0, 0x1D, 0, 3], 15, 1100),
        trigger_evidence=frame(1, [1, 6, 0, 0x27, 0, 2], 8, 2000),
        activity_evidence=frame(2, [1, 3, 4, 0, 0, 0, 4], 8, 3000), failure_evidence=dict(empty),
        last_observation={key: value for key, value in frame(2, [1, 3, 4, 0, 0, 0, 4], 8, 3000).items()
                          if key in ("step", "raw_hex", "earliest_us", "latest_us", "delivered_us")},
        stop_write_evidence=frame(0, [1, 6, 0, 0x27, 1, 0], 8, 501000),
        stop_observation=frame(1, [1, 3, 4, 0, 0, 0, 1], 8, 503000), stop_failure_evidence=dict(empty))


class VelocitySerial(MoveSerial):
    def __call__(self, request_id, command, args):
        if command == "velocity":
            terminal = velocity_terminal(request_id)
            if self.mutate: self.mutate(terminal)
            self.retained[request_id + 100] = terminal
            accepted = reply(request_id, command, result="accepted", operation_id=request_id + 100, address=1)
            return encoded(accepted) + (b"" if self.admission_only else encoded(terminal))
        return super().__call__(request_id, command, args)


class Serial:
    def __init__(self, handler=None, fragment=256):
        self.input = bytearray()
        self.writes = []
        self.fragment = fragment
        self.handler = handler or self.normal
        self.short = False

    @staticmethod
    def normal(request_id, command, args):
        if command == "version":
            return encoded(reply(request_id, command, product="MotorControl-RS",
                                 protocol=3, version="0.test", outstanding_capacity=10))
        if command == "probe":
            address = int(args[0]) if args else 1
            tx = bytes((address, 3, 0, 0, 0, 1))
            rx = bytes((address, 3, 2, 0, 60))
            tx = (tx + bench.wire_crc(tx).to_bytes(2, "little")).hex()
            rx = (rx + bench.wire_crc(rx).to_bytes(2, "little")).hex()
            return (encoded(reply(request_id, command, result="accepted", address=address))
                    + encoded(reply(request_id, command, type="probe", address=address,
                                    transport="FRAME", codec="OK", detail=0, frame_error=0, raw_model=60,
                                    outcome="success", execution_unknown=False,
                                    duration_us=12345, tx_bytes=8, rx_bytes=7,
                                    timing_valid=True, raw_truncated=False,
                                    observed_earliest_us=13300, observed_latest_us=13345,
                                    delivered_us=16000,
                                    identity="responder_only", register_start=0, register_count=1,
                                    tx_hex=tx, rx_hex=rx, confidence="responder_model_unresolved",
                                    manufacturer_confirmed=False, exact_model_confirmed=False,
                                    collision_excluded=False)))
        if command == "capture-read":
            address = int(args[0]) if args else 1
            assert address == 1  # This fixed independent raw-frame fixture is node 1.
            return (encoded(reply(request_id, command, result="accepted", address=address))
                    + encoded(reply(request_id, command, type="capture_read", address=address,
                                    transport="FRAME", codec="OK", detail=0, frame_error=0, raw_model=None,
                                    outcome="success", execution_unknown=False,
                                    duration_us=12345, tx_bytes=8, rx_bytes=37,
                                    capture_read=True, register_start=304, register_count=16,
                                    timing_valid=True, raw_truncated=False,
                                    observed_earliest_us=13300, observed_latest_us=13345,
                                    delivered_us=16000, identity="not_requested",
                                    tx_hex="01030130001045F5",
                                    rx_hex="010320" + "00" * 32 + "927A")))
        if command == "experiment-read":
            address = int(args[0]) if args else 1
            assert address == 1  # Fixed independent raw-frame fixture for node 1.
            return (encoded(reply(request_id, command, result="accepted", address=address))
                    + encoded(reply(request_id, command, type="experiment_read", address=address,
                                    transport="FRAME", codec="OK", detail=0, frame_error=0, raw_model=None,
                                    outcome="success", execution_unknown=False,
                                    duration_us=12345, tx_bytes=8, rx_bytes=9,
                                    capture_read=False, register_start=59, register_count=2,
                                    timing_valid=True, raw_truncated=False,
                                    observed_earliest_us=13300, observed_latest_us=13345,
                                    delivered_us=16000, identity="not_requested",
                                    tx_hex="0103003B0002B5C6", rx_hex="01030400C80032FA18",
                                    experiment_read=True, decision="D8", words=[200, 50],
                                    exception_code=None, confidence="not_requested",
                                    manufacturer_confirmed=False, exact_model_confirmed=False,
                                    collision_excluded=False)))
        if command == "read" and args[:1] == ["exception"]:
            # Function manual p11 examples: documented exception reply frames.
            code, address = int(args[1]), int(args[2]) if len(args) > 2 else 1
            name = {3: "empty_address", 5: "read_count", 6: "write_only"}[code]
            _, first, count = bench._evidence.EXCEPTION_READS[name]
            rx = bytes((address, 0x83, code))
            rx += bench.wire_crc(rx).to_bytes(2, "little")
            return (encoded(reply(request_id, "read-exception", result="accepted", address=address,
                                  operation_id=request_id + 100))
                    + encoded(reply(request_id, "read-exception", type="exception_read", address=address,
                                    command_id=request_id, operation_id=request_id + 100,
                                    transport="FRAME", codec="EXCEPTION", detail=code, frame_error=0, raw_model=None,
                                    outcome="device_rejected", execution_unknown=False, cancellation="none",
                                    duration_us=12345, tx_bytes=8, rx_bytes=5,
                                    capture_read=False, register_start=first, register_count=count,
                                    timing_valid=True, raw_truncated=False,
                                    observed_earliest_us=13300, observed_latest_us=13345,
                                    delivered_us=16000, identity="not_requested",
                                    tx_hex=bench._evidence.exception_read_request(address, name).hex().upper(),
                                    rx_hex=rx.hex().upper(), exception_read=True, request=name,
                                    documented_code=code, reply="exception", exception_code=code,
                                    documented=True, byte_count=None, confidence="not_requested",
                                    manufacturer_confirmed=False, exact_model_confirmed=False,
                                    collision_excluded=False)))
        if command in {"release", "cancel"}:
            return encoded(reply(request_id, command, operation_id=int(args[0]), result="done"))
        if command == "recover":
            return (encoded(reply(request_id, command, result="accepted"))
                    + encoded(reply(request_id, command, type="recovery", recovery=True,
                                    outcome="recovered", transport="NONE", requested_us=1000,
                                    deadline_us=50000, finished_us=1500)))
        if command == "status":
            return encoded(reply(request_id, command, busy=False, recovery_required=False,
                                 phase="DONE", transport="FRAME", last_probe_known=True,
                                 last_probe_ok=True, raw_model=60, age_ms=20, uptime_ms=1000))
        if command == "health":
            return encoded(reply(request_id, command, communication="current",
                                 readiness="unknown", alarms="unknown", state="unknown"))
        if command == "memory":
            return encoded(reply(request_id, command, valid=True, internal_free=150000,
                                 internal_min=145000, internal_largest=130000,
                                 psram_free=8000000, psram_min=7990000, psram_largest=7900000,
                                 stack_free_bytes=2500))
        return encoded(reply(request_id, command, started=10, frames=10, failed=0))

    def read(self, limit):
        count = min(limit, self.fragment, len(self.input))
        data = bytes(self.input[:count])
        del self.input[:count]
        return data

    def write(self, data):
        self.writes.append(data)
        parts = data.decode("ascii").split()
        self.input.extend(self.handler(int(parts[0][1:]), parts[1], parts[2:]))
        return len(data) - 1 if self.short else len(data)


def operation_transcript(record, mutate=None, mutate_live=False):
    """Route an existing terminal fixture without recreating its payload schema."""
    terminal = copy.deepcopy(record)
    terminal.update(id=2, command_id=2, operation_id=102)
    command = terminal["command"]
    wire_command = {"velocity-read": "velocity", "home-read": "home", "motion-profile-start-speed": "motion-profile", "home-auxiliary": "home", "position-interrupt": "position"}.get(command,
        "read" if command in bench.TYPED_READS else "move" if command in bench.MOVE_COMMANDS else command)

    def handler(request_id, requested, args):
        if requested == wire_command:
            terminal.update(id=request_id, command_id=request_id)
            accepted = reply(request_id, command, result="accepted", operation_id=102,
                             address=terminal.get("address", 1), read_kind=bench.TYPED_READS.get(command))
            item = copy.deepcopy(terminal)
            if mutate is not None and mutate_live:
                mutate(item)
            return encoded(accepted) + encoded(item)
        if requested == "result":
            item = dict(copy.deepcopy(terminal), type="reply", id=request_id, command="result")
            if mutate is not None and not mutate_live:
                mutate(item)
            return encoded(item)
        return Serial.normal(request_id, requested, args)

    return handler


def check_fixture_routes(record, *, live_command=None):
    """Use real formatter payloads at the admitted dispatcher boundary.

    Arguments remain unknown here; fake-serial tests separately exercise begin
    and correlation with the exact original request arguments.
    """
    clock = Clock()
    port = Serial()
    console = bench.Console(port, clock=clock, sleeper=clock.sleep)
    terminal = dict(copy.deepcopy(record), id=2, command_id=2, operation_id=102)
    if terminal.get("position_interrupt"):
        terminal["relation"]["replacement_operation_id"] = 102
        if terminal["relation"]["original_operation_id"] == 102:
            terminal["relation"]["original_operation_id"] = terminal["stored"]["original_operation_id"] = 101
    if terminal.get("driver_group") in ("position_start_speed", "homing_auxiliary") and terminal["prior"]["operation_id"]:
        terminal["prior"]["operation_id"] = 102
    if live_command is not None:
        terminal.update(command=live_command, type="read" if live_command in bench.TYPED_READS else live_command)
    original = bench.Command(console, 2, terminal["command"], 0, 1,
                             terminal.get("address"), None, 102)
    original.accepted = True
    original.stop_policy = terminal.get("stop_policy") if terminal.get("action_kind") == "stop" else None
    if original.stop_policy is not None:
        original.stop_retention = bench.Console._check_stop_retention(terminal, original.stop_policy)
    console.pending[2] = original
    console.operations[102] = original
    console._dispatch(terminal)
    assert original.terminal is terminal
    for request_id, historical in ((3, False), (4, True)):
        if historical:
            console.operations.clear()
        query = bench.Command(console, request_id, "result", 0, 1, None, None, 102)
        console.pending[request_id] = query
        inspected = dict(copy.deepcopy(terminal), type="reply", id=request_id, command="result")
        console._dispatch(inspected)
        assert query.terminal is inspected and original.terminal is terminal
    # Real failed terminals must not slip through the permissive raw failure
    # validator after their only family selector disappears.
    stripped = dict(copy.deepcopy(terminal), type="reply", id=5, command="result")
    for key in ("driver", "home", "velocity", "action_kind", "read_kind", "move_kind", "position_interrupt"):
        stripped.pop(key, None)
    query = bench.Command(console, 5, "result", 0, 1, None, None, 102)
    console.pending[5] = query
    try:
        console._dispatch(stripped)
    except bench.BenchError:
        pass
    else:
        raise AssertionError("historical fixture without its family selector accepted")
    assert query.terminal is None and original.terminal is terminal
    assert not port.writes, "result routing cannot issue recovery or replay"


class Framing(unittest.TestCase):
    def routing_fixtures(self):
        for command in ("probe", "capture-read", "recover"):
            yield json.loads(Serial.normal(2, command, []).splitlines()[1]), {}
        for kind in bench.TYPED_WINDOWS:
            yield typed_terminal(2, kind), {}
        for command in bench.ACTION_COMMANDS:
            policy = "normal" if command == "stop" else None
            yield action_terminal(2, command, policy), dict(stop_policy=policy)
        yield move_terminal(2), dict(move_args=self.MOVE_ARGS)
        yield position_interrupt_terminal(2), dict(host_args=("40",))
        yield velocity_terminal(2), dict(velocity_args=self.VELOCITY_ARGS)
        yield home_terminal(2), dict(home_args=self.HOME_ARGS)
        yield driver_terminal(2), dict(driver_args=("read",))
        yield position_start_speed_terminal(2), dict(host_args=("3000",))
        yield homing_auxiliary_terminal(2), dict(host_args=("7",))

    def test_all_operation_families_keep_live_retained_and_historical_routing(self):
        for terminal, arguments in self.routing_fixtures():
            command = terminal["command"]
            with self.subTest(command=command):
                console = self.session(operation_transcript(terminal), fragment=17)
                handle = console.begin(command, timeout_s=.1, **arguments)
                live = console.wait(handle)
                inspected = console.command("result", operation_id=102, timeout_s=.1)
                self.assertEqual(inspected["command_id"], live["command_id"])
                self.assertIs(handle.terminal, live)
                self.assertIs(console.operations[102], handle)
                console.command("release", operation_id=102, timeout_s=.1)
                self.assertEqual(len(self.port.writes), 4)
                self.assertFalse(console.operations)

                console = self.session(operation_transcript(terminal), fragment=17)
                historical = console.command("result", operation_id=102, timeout_s=.1)
                self.assertEqual(historical["command_id"], 2)
                self.assertFalse(console.operations, "historical inspection cannot invent a local admission")
                self.assertEqual(self.port.writes, [b"@1 version\n", b"@2 result 102\n"])

    def test_conflicting_kind_flags_refused_on_every_terminal_route(self):
        selectors = dict(home=True, driver=True, velocity=True, move_kind="relative", position_interrupt=True,
                         action_kind="enable", recovery=True, capture_read=True, read_kind="state")
        for terminal, arguments in self.routing_fixtures():
            for field, value in selectors.items():
                if terminal.get(field) == value:
                    continue
                for route in ("live", "retained", "historical"):
                    with self.subTest(command=terminal["command"], field=field, route=route):
                        mutate = lambda item: item.update({field: value})
                        console = self.session(operation_transcript(terminal, mutate, route == "live"))
                        if route == "live":
                            self.failed(lambda: console.wait(console.begin(terminal["command"], timeout_s=.1, **arguments)), "kind")
                            self.assertIsNone(console.operations[102].terminal)
                            self.assertEqual(len(self.port.writes), 2)
                        else:
                            if route == "retained":
                                handle = console.begin(terminal["command"], timeout_s=.1, **arguments)
                                original = console.wait(handle)
                            self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), ".+")
                            if route == "retained":
                                self.assertIs(handle.terminal, original)
                            self.assertEqual(len(self.port.writes), 3 if route == "retained" else 2)

    def test_missing_or_malformed_kind_cannot_select_another_validator(self):
        for terminal, arguments in self.routing_fixtures():
            active = [name for name in ("home", "driver", "velocity", "move_kind", "position_interrupt", "action_kind",
                                        "recovery", "capture_read", "read_kind") if terminal.get(name)]
            mutations = [lambda item: item.update(move_kind=[]),
                         lambda item: item.update(home=1),
                         lambda item: item.update(recovery="false")]
            mutations.extend(lambda item, name=name: item.pop(name) for name in active)
            for index, mutate in enumerate(mutations):
                for route in ("live", "retained", "historical"):
                    with self.subTest(command=terminal["command"], mutation=index, route=route):
                        console = self.session(operation_transcript(terminal, mutate, route == "live"))
                        if route == "live":
                            action = lambda: console.wait(console.begin(terminal["command"], timeout_s=.1, **arguments))
                        else:
                            if route == "retained":
                                console.wait(console.begin(terminal["command"], timeout_s=.1, **arguments))
                            action = lambda: console.command("result", operation_id=102, timeout_s=.1)
                        self.failed(action, ".+")

    def test_unknown_failed_result_cannot_hide_its_family_as_a_raw_probe(self):
        for terminal, _ in self.routing_fixtures():
            if terminal["command"] in ("probe", "recover"):
                continue
            with self.subTest(command=terminal["command"]):
                def remove_kind(item):
                    item["ok"] = False
                    for field in ("home", "driver", "velocity", "move_kind", "action_kind", "capture_read", "read_kind"):
                        item.pop(field, None)
                console = self.session(operation_transcript(terminal, remove_kind))
                self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), ".+")
                self.assertFalse(console.operations)
                self.assertEqual(self.port.writes, [b"@1 version\n", b"@2 result 102\n"])

        raw = json.loads(Serial.normal(2, "probe", []).splitlines()[1])
        raw.update(ok=False, outcome="cancelled", transport="CANCELLED", confidence="none")
        console = self.session(operation_transcript(raw))
        result = console.command("result", operation_id=102, timeout_s=.1)
        self.assertFalse(result["ok"])
        self.assertFalse(console.operations)
        for field, value in (("register_start", False), ("register_count", True),
                             ("register_start", 304), ("register_count", 16),
                             ("register_start", None), ("register_count", None)):
            with self.subTest(field=field, value=value):
                def malformed_window(item):
                    if value is None:
                        item.pop(field)
                    else:
                        item[field] = value
                console = self.session(operation_transcript(raw, malformed_window))
                self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), "probe kind")

    def test_malformed_settings_group_refused_before_terminal_publication(self):
        terminal = driver_terminal(2)
        for group in ([], {}, False, None, 1):
            for route in ("live", "retained", "historical"):
                with self.subTest(group=group, route=route):
                    mutate = lambda item: item.update(driver_group=group)
                    console = self.session(operation_transcript(terminal, mutate, route == "live"))
                    if route == "live":
                        action = lambda: console.wait(console.begin("driver", driver_args=("read",), timeout_s=.1))
                    else:
                        if route == "retained":
                            handle = console.begin("driver", driver_args=("read",), timeout_s=.1)
                            original = console.wait(handle)
                        action = lambda: console.command("result", operation_id=102, timeout_s=.1)
                    self.failed(action, "driver group")
                    if route == "live":
                        self.assertIsNone(console.operations[102].terminal)
                    elif route == "retained":
                        self.assertIs(handle.terminal, original)
                    else:
                        self.assertFalse(console.operations)
                    query_id = 3 if route == "retained" else 2
                    self.assertIsNone(console.pending[query_id].terminal)
                    self.assertFalse(any(event["event"] == "complete" and event["id"] == query_id
                                         for event in self.events))
                    self.assertEqual(len(self.port.writes), query_id)

    def test_pending_velocity_policy_matches_pending_formatter_contract(self):
        for known in (False, True):
            for fields in ({}, {"stop_policy": None}, *({"stop_policy": value}
                           for value in ("normal", "fast", "invalid", [], {}, False, 1))):
                with self.subTest(known=known, fields=fields):
                    def handler(i, command, args):
                        if command == "velocity":
                            return encoded(reply(i, command, result="accepted", operation_id=102, address=1))
                        if command == "result":
                            return encoded(reply(i, command, result="pending", operation_id=102,
                                                 command_id=2, recovery=False, velocity=True, **fields))
                        return Serial.normal(i, command, args)
                    console = self.session(handler)
                    if known:
                        handle = console.begin("velocity", velocity_args=self.VELOCITY_ARGS, timeout_s=.1)
                    query_id = 3 if known else 2
                    if fields.get("stop_policy") is None:
                        result = console.command("result", operation_id=102, timeout_s=.1)
                        self.assertEqual(result["result"], "pending")
                        self.assertTrue(console.synchronized)
                    else:
                        self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), "policy")
                        self.assertIsNone(console.pending[query_id].terminal)
                        self.assertFalse(any(event["event"] == "complete" and event["id"] == query_id
                                             for event in self.events))
                    if known:
                        self.assertIs(console.operations[102], handle)
                        self.assertIsNone(handle.terminal)
                    else:
                        self.assertFalse(console.operations)
                    expected = [b"@1 version\n"]
                    if known:
                        expected.append(b"@2 velocity 60 rpm native 500 configured normal\n")
                    expected.append(f"@{query_id} result 102\n".encode())
                    self.assertEqual(self.port.writes, expected)

    def test_pending_historical_result_requires_one_unambiguous_kind(self):
        selectors = [("home", True), ("driver", True), ("velocity", True), ("move_kind", "relative"),
                     ("action_kind", "enable"), ("recovery", True), ("capture_read", True), ("read_kind", "state")]
        for index, (field, value) in enumerate(selectors):
            for other, other_value in selectors[index + 1:]:
                with self.subTest(fields=(field, other)):
                    def handler(i, command, args):
                        if command == "result":
                            fields = dict(result="pending", operation_id=102, command_id=2, recovery=False)
                            fields.update({field: value, other: other_value})
                            return encoded(reply(i, command, **fields))
                        return Serial.normal(i, command, args)
                    console = self.session(handler)
                    self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), "kind")
                    self.assertFalse(console.operations)
                    self.assertEqual(len(self.port.writes), 2)

        console = self.session(lambda i, command, args: encoded(reply(i, command, result="pending",
            operation_id=102, command_id=2)) if command == "result" else Serial.normal(i, command, args))
        self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), "lifecycle")

    def test_exact_endpoint_completion_without_running(self):
        t = move_terminal(1)
        empty = dict(t["failure_evidence"])
        t.update(running_observed=False, position_feedback_matches_command=True, position_confirmed=True,
                 observed_position=1100, observed_speed=0, endpoint_known=True, endpoint_native=1100,
                 activity_evidence=empty)
        t["reference"].update(target=1, generation=9, configuration_generation=3, native_known=True,
                             native_position=100, source=1, observed_us=900, maximum_age_us=10000)
        def position_frame(e, pos=1100, speed=0, flags=1):
            raw = bytes([1,3,14,0,0,0,flags,0,0,0,0]) + pos.to_bytes(4,'big') + speed.to_bytes(2,'big')
            raw += bench.wire_crc(raw).to_bytes(2,'little')
            e.update(raw_hex=raw.hex(), received_length=len(raw))
        t["position_match_evidence"] = dict(move_terminal(1)["activity_evidence"])
        position_frame(t["position_match_evidence"]); position_frame(t["last_observation"])
        bench.Console._check_move(t,1,None)
        for field, value in (("position_confirmed",False),("execution","unknown"),("observed_position",1101),
                             ("observed_speed",1),("position_feedback_matches_command",False)):
            bad=copy.deepcopy(t);bad[field]=value
            with self.assertRaises(bench.BenchError): bench.Console._check_move(bad,1,None)
        for name in ("position_match_evidence","last_observation"):
            for pos,speed,flags in ((100,0,1),(1101,0,1),(1100,1,1),(1100,0,4),(1100,0,9)):
                bad=copy.deepcopy(t);position_frame(bad[name],pos,speed,flags)
                with self.assertRaises(bench.BenchError): bench.Console._check_move(bad,1,None)
        bad=copy.deepcopy(t);bad["position_match_evidence"]["step"]=1
        with self.assertRaises(bench.BenchError): bench.Console._check_move(bad,1,None)
        bad=copy.deepcopy(t);bad["position_match_evidence"]["delivered_us"]=4100
        with self.assertRaises(bench.BenchError): bench.Console._check_move(bad,1,None)

    def test_running_completion_retains_endpoint_mismatch(self):
        t = move_terminal(1)
        t.update(position_feedback_matches_command=True, position_confirmed=False, position_mismatch=True,
                 observed_position=1099, observed_speed=0, endpoint_known=True, endpoint_native=1100)
        t["reference"].update(target=1, generation=9, configuration_generation=3, native_known=True,
                             native_position=100, source=1, observed_us=900, maximum_age_us=10000)
        def position_frame(e, pos, speed, flags):
            raw = bytes([1,3,14,0,0,0,flags,0,0,0,0]) + pos.to_bytes(4,'big') + speed.to_bytes(2,'big')
            raw += bench.wire_crc(raw).to_bytes(2,'little')
            e.update(raw_hex=raw.hex(), received_length=len(raw))
        position_frame(t["activity_evidence"], 500, 60, 4); position_frame(t["last_observation"], 1099, 0, 1)
        bench.Console._check_move(t,1,None)  # Retained and accepted, never a rejection.
        older = copy.deepcopy(t); del older["position_mismatch"]
        bench.Console._check_move(older,1,None)  # Records without the additive field stay readable.
        for field, value in (("position_mismatch",False),("position_mismatch",1),("position_feedback_matches_command",False)):
            bad=copy.deepcopy(t);bad[field]=value
            with self.assertRaises(bench.BenchError): bench.Console._check_move(bad,1,None)
        bad=copy.deepcopy(t);bad["position_confirmed"]=True;bad["position_match_evidence"]=copy.deepcopy(t["last_observation"])
        with self.assertRaises(bench.BenchError): bench.Console._check_move(bad,1,None)
        same=copy.deepcopy(t);same["endpoint_native"]=1099
        with self.assertRaises(bench.BenchError): bench.Console._check_move(same,1,None)

    def test_home_input_rule_follows_each_method_path(self):
        import _bench_evidence as evidence
        permit = lambda method, required, function, wiring, level: evidence.home_inputs_permit(
            method, required, [function], [wiring], level)
        CONNECTED, UNCONNECTED = 2, 1
        for method, required in ((1, 4), (2, 2), (17, 4), (33, 0), (34, 0), (35, 0), (19, 1)):
            self.assertTrue(permit(method, required, 1, UNCONNECTED, 1), "origin is never a fault")
        self.assertFalse(permit(17, 4, 2, CONNECTED, 1)); self.assertTrue(permit(17, 4, 3, CONNECTED, 1))
        self.assertFalse(permit(2, 2, 3, CONNECTED, 1)); self.assertFalse(permit(33, 0, 2, CONNECTED, 1))
        self.assertTrue(permit(35, 0, 2, CONNECTED, 1)); self.assertTrue(permit(35, 0, 3, CONNECTED, 1))
        for function in (4, 5, 6):
            self.assertTrue(permit(17, 4, function, CONNECTED, 0))
            for method, required in ((17, 4), (35, 0)): self.assertFalse(permit(method, required, function, CONNECTED, 1))
        for function in range(7, 14):
            self.assertTrue(permit(35, 0, function, UNCONNECTED, 0))
            self.assertFalse(permit(35, 0, function, CONNECTED, 0)); self.assertFalse(permit(35, 0, function, UNCONNECTED, 1))
        for function in range(14, 18): self.assertTrue(permit(17, 4, function, CONNECTED, 1))

    HOME_ARGS = ("35", "60", "30", "100", "zero")

    def test_evidence_limits_stop_with_one_retained_failure_record(self):
        for options, fields in ((dict(max_records=2), {}),
                                (dict(max_bytes=512), dict(text="x" * 512)),
                                (dict(max_record_bytes=256), dict(text="x" * 512))):
            with self.subTest(options=options):
                stream = io.StringIO()
                evidence = bench.Evidence(stream, Clock(), **options)
                evidence("first")
                with self.assertRaisesRegex(bench.BenchError, "capacity exhausted"):
                    evidence("second", **fields)
                before = stream.getvalue()
                with self.assertRaises(bench.BenchError): evidence("retry")
                self.assertEqual(stream.getvalue(), before)
                records = [json.loads(line) for line in before.splitlines()]
                self.assertEqual(records[-1]["event"], "evidence_limit")
                self.assertFalse(records[-1]["ok"])
                self.assertEqual(len(records), evidence.records)
                self.assertEqual(len(before), evidence.bytes)
                self.assertLessEqual(evidence.records, evidence.max_records)
                self.assertLessEqual(evidence.bytes, evidence.max_bytes)

    def test_evidence_output_failure_outside_console_forbids_later_send(self):
        for failure in ("write", "flush", "short"):
            class FailingStream(io.StringIO):
                writes = 0
                flushes = 0
                def write(self, text):
                    self.writes += 1
                    if self.writes == 1 and failure == "write":
                        raise OSError("evidence disk unavailable")
                    if self.writes == 1 and failure == "short":
                        return super().write(text[:-1])
                    return super().write(text)
                def flush(self):
                    self.flushes += 1
                    if self.flushes == 1 and failure == "flush":
                        raise OSError("evidence flush unavailable")
                    return super().flush()
            console = self.session()
            stream = FailingStream()
            evidence = bench.Evidence(stream, self.clock)
            console.emit = evidence
            with self.subTest(failure=failure):
                with self.assertRaises((OSError, bench.BenchError)):
                    evidence("phase_command", result={"ok": True})
                self.assertTrue(evidence.exhausted)
                # The stream would recover, but the experiment must not.
                before = stream.getvalue()
                with self.assertRaisesRegex(bench.BenchError, "capacity exhausted"):
                    console.command("stats", timeout_s=.1)
                self.assertFalse(console.synchronized)
                self.assertEqual(self.port.writes, [b"@1 version\n"])
                self.assertEqual(stream.getvalue(), before)
                self.assertEqual(stream.writes, 1)

    def test_cpu_evidence_preserves_available_bounds_or_explicit_unknown(self):
        for change in ({}, {"cpu_valid": True, "cpu0_busy_pct": 0, "cpu1_busy_pct": 100}):
            item = load_reply(1)
            item.update(change)
            bench.check_load_reply(item, (0, 0, 0))
        for change in ({"cpu_valid": None}, {"cpu_valid": 1},
                       {"cpu_valid": True, "cpu0_busy_pct": 0, "cpu1_busy_pct": None},
                       {"cpu_valid": True, "cpu0_busy_pct": -1, "cpu1_busy_pct": 100},
                       {"cpu_valid": True, "cpu0_busy_pct": 101, "cpu1_busy_pct": 0},
                       {"cpu_valid": True, "cpu0_busy_pct": True, "cpu1_busy_pct": 0},
                       {"cpu_valid": True, "cpu0_busy_pct": 50.0, "cpu1_busy_pct": 0},
                       {"cpu0_busy_pct": 0}):
            item = load_reply(1)
            item.update(change)
            with self.subTest(change=change), self.assertRaisesRegex(bench.BenchError, "CPU"):
                bench.check_load_reply(item, (0, 0, 0))
        for field in ("cpu_valid", "cpu0_busy_pct", "cpu1_busy_pct"):
            item = load_reply(1)
            del item[field]
            with self.subTest(missing=field), self.assertRaisesRegex(bench.BenchError, "CPU"):
                bench.check_load_reply(item, (0, 0, 0))

    def test_disconnect_read_or_write_poison_session_without_recovery(self):
        for stage in ("write", "read", "terminal"):
            with self.subTest(stage=stage):
                console = self.session()
                def disconnected(*_): raise OSError("USB disconnected")
                if stage == "write": self.port.write = disconnected
                elif stage == "read": self.port.read = disconnected
                else:
                    self.port.handler = lambda i, cmd, _: encoded(reply(i, cmd, result="accepted", address=1))
                    handle = console.begin("probe", timeout_s=.1)
                    self.assertTrue(handle.accepted)
                    self.port.read = disconnected
                with self.assertRaisesRegex(OSError, "USB disconnected"):
                    console.wait(handle) if stage == "terminal" else console.command("probe", timeout_s=.1)
                self.assertFalse(console.synchronized)
                before = len(self.port.writes)
                with self.assertRaisesRegex(bench.BenchError, "cannot be reused"):
                    console.command("recover", timeout_s=.1)
                self.assertEqual(len(self.port.writes), before)

    def test_single_byte_serial_fragments_keep_original_correlation(self):
        console = self.session()
        self.port.fragment = 1
        result = console.command("probe", address=1, timeout_s=.1)
        self.assertEqual((result["command_id"], result["operation_id"]), (2, 102))
        self.assertTrue(console.synchronized)
        self.assertEqual(self.port.writes, [b"@1 version\n", b"@2 probe 1\n", b"@3 release 102\n"])

    def test_interrupt_during_final_diagnostics_cannot_publish_pass(self):
        console = self.session()
        original = self.port.handler
        stats = 0
        def handler(i, command, args):
            nonlocal stats
            if command == "stats":
                stats += 1
                if stats == 2: raise KeyboardInterrupt()
            return original(i, command, args)
        self.port.handler = handler
        with self.assertRaises(KeyboardInterrupt):
            bench.campaign(console, "stress", count=1, interval_s=0, timeout_s=.1)
        self.assertFalse(self.events[-1]["ok"])
        self.assertEqual(self.events[-1]["iterations"], 1)
        self.assertEqual(self.events[-1]["error"], "interrupted")

    def test_requested_work_or_owner_delay_must_actually_run(self):
        for field, value, error in (("work_us", 0, "no measured work"),
                                    ("owner_gap_max_us", 4999, "not observed")):
            console = self.load_session()
            normal = self.port.handler
            def inactive(i, command, args):
                response = normal(i, command, args)
                if command == "load": response = encoded({**json.loads(response), field: value})
                return response
            self.port.handler = inactive
            with self.subTest(field=field), self.assertRaisesRegex(bench.BenchError, error):
                bench.campaign(console, "load", count=2, interval_s=0, timeout_s=.1, load=(2000,5000,128))
            self.assertFalse(self.events[-1]["ok"])
            self.assertEqual(self.events[-1]["probes_passed"], 2)

    def test_nonrunning_with_nonzero_speed_never_counts_as_cleanup(self):
        for speeds, passes, reads in (((25, 0), True, 2), ((25,) * 10, False, 10)):
            device = MoveSerial()
            original = device.__call__
            samples = iter(speeds)
            def handler(i, command, args):
                response = original(i, command, args)
                if command == "read" and args[0] == "state":
                    accepted, terminal = map(json.loads, response.splitlines())
                    speed = next(samples)
                    prefix = bytes.fromhex(terminal["steps"][0]["rx"])[:15] + speed.to_bytes(2, "big")
                    terminal["steps"][0]["rx"] = (prefix + bench.wire_crc(prefix).to_bytes(2, "little")).hex()
                    terminal["state_blocks"][2]["raw_speed"] = speed
                    device.retained[terminal["operation_id"]] = terminal
                    response = encoded(accepted) + encoded(terminal)
                return response
            console = self.session(handler)
            with self.subTest(passes=passes):
                if passes:
                    bench.move_campaign(console, move_args=self.MOVE_ARGS, cleanup_stop="fast", timeout_s=3, address=1)
                else:
                    with self.assertRaisesRegex(bench.BenchError, "observation bound"):
                        bench.move_campaign(console, move_args=self.MOVE_ARGS, cleanup_stop="fast", timeout_s=3, address=1)
                commands = [line.decode().split()[1] for line in self.port.writes]
                self.assertEqual(commands.count("move"), 1)
                self.assertEqual(commands.count("stop"), 1)
                self.assertEqual(commands.count("read"), reads)
                self.assertEqual(self.events[-1]["ok"], passes)
                self.assertEqual(self.events[-1]["cleanup"], "drive_reported_standstill" if passes else "unknown")

    def test_native_inspection_and_release_failures_are_both_retained(self):
        def handler(i, command, args):
            if command == "driver":
                terminal = driver_terminal(i)
                return encoded(reply(i, "driver", result="accepted", address=1, operation_id=i + 100)) + encoded(terminal)
            if command in ("result", "release"):
                return encoded(reply(i, command, ok=False, result="busy"))
            return Serial.normal(i, command, args)
        console = self.session(handler)
        with self.assertRaisesRegex(bench.BenchError, "inspection failed"):
            bench.driver_read_campaign(console, timeout_s=.1, address=1)
        commands = [line.decode().split()[1] for line in self.port.writes]
        self.assertEqual(commands, ["version", "driver", "result", "release"])
        summary = self.events[-1]
        self.assertFalse(summary["ok"])
        self.assertEqual(summary["error"], "driver retained result inspection failed")
        self.assertEqual(summary["release_error"], "driver result release rejected")
        self.assertTrue(console.synchronized)
        self.assertEqual(len(console.operations), 1)

    def test_move_disabled_age_keeps_terminal_and_framing_valid(self):
        # Reproduces the hardware rejection: firmware emits maximum_age_us=0.
        console = self.session(MoveSerial(lambda r: r["prerequisites"].update(maximum_age_us=0)))
        result = console.command("move-relative", address=1, move_args=self.MOVE_ARGS)
        self.assertTrue(result["ok"])
        self.assertTrue(console.synchronized)
        self.assertEqual([line.decode().split()[1] for line in self.port.writes], ["version", "move", "release"])
        for mutate in (
                lambda r: r["prerequisites"].update(observed_us=r["started_us"] + 1),
                lambda r: r["prerequisites"].update(generation=10),
                lambda r: r["prerequisites"].update(readiness_qualified=False),
                lambda r: r["prerequisites"].update(maximum_age_us=100),
                lambda r: r.update(deadline_us=2100),
                lambda r: r["activity_evidence"].update(latest_us=1000)):
            item = move_terminal(2); item["prerequisites"]["maximum_age_us"] = 0
            mutate(item)
            with self.assertRaises(bench.BenchError): bench.Console._check_move(item, 1, self.MOVE_ARGS)

    def test_move_optional_reference_age_preserves_binding_and_write_budget(self):
        item = move_terminal(2); item["prerequisites"]["maximum_age_us"] = 0
        item.update(endpoint_known=True, endpoint_native=1050)
        item["reference"].update(native_known=True, target=1, generation=9, configuration_generation=3,
                                 native_position=50, source=1, observed_us=100, maximum_age_us=0)
        bench.Console._check_move(item, 1, self.MOVE_ARGS)
        for mutation in ({"observed_us":1001}, {"maximum_age_us":900}, {"generation":10}, {"source":0}):
            bad = copy.deepcopy(item); bad["reference"].update(mutation)
            with self.assertRaises(bench.BenchError): bench.Console._check_move(bad, 1, self.MOVE_ARGS)

    def test_home_optional_age_retains_deadline_and_new_event_checks(self):
        item = home_terminal(2); item["prerequisites"].update(observed_us=0, maximum_age_us=0)
        bench.Console._check_home(item, 1, None)
        for mutate in (
                lambda r: r["prerequisites"].update(observed_us=1001),
                lambda r: r["prerequisites"].update(maximum_age_us=1000),
                lambda r: r.update(deadline_us=1250),
                lambda r: r.update(homed_low_observed=False),
                lambda r: r["prerequisites"].update(qualified_parameters=[35, 60, 30, 101])):
            bad = copy.deepcopy(item); mutate(bad)
            with self.assertRaises(bench.BenchError): bench.Console._check_home(bad, 1, None)

    def test_cached_zero_age_reports_old_checked_evidence_without_rejuvenation(self):
        item = cached_state(2)
        item.update(now_us=31000000, stale_after_ms=0, communication_age_us=30999000)
        for block in item["state_blocks"]:
            block["age_us"] = item["now_us"] - block["observed_earliest_us"]
        bench.Console._check_cached_state(item)
        for mutate in (
                lambda r: r["state_blocks"][0].update(observed_earliest_us=r["now_us"] + 1),
                lambda r: r["state_blocks"][0].update(generation=10),
                lambda r: r["state_blocks"][0].update(valid=False),
                lambda r: r["state_blocks"][0].update(invalidated_us=2000),
                lambda r: r.update(communication_latest_us=r["now_us"] + 1),
                lambda r: r.update(communication_generation=10),
                lambda r: r.update(stale_after_ms=5000)):
            bad = copy.deepcopy(item); mutate(bad)
            with self.assertRaises(bench.BenchError): bench.Console._check_cached_state(bad)
        item.update(stale_after_ms=5000, communication="stale", state="unknown", alarms="unknown")
        for block in item["state_blocks"]: block["fresh"] = False
        bench.Console._check_cached_state(item)

    def test_home_exact_native_arguments_never_send_on_rejection(self):
        console = self.session()
        for tokens in (("3.5", *self.HOME_ARGS[1:]), ("35", "4", "30", "100", "zero"),
                       ("35", "60", "301", "100", "zero"), ("35", "60", "30", "29", "zero"),
                       (*self.HOME_ARGS[:4], "0"), (*self.HOME_ARGS[:4], "268435456"), (*self.HOME_ARGS[:4], "+5"),
                       (*self.HOME_ARGS, "extra")):
            with self.assertRaises(ValueError): console.begin("home", home_args=tokens)
        self.assertEqual(len(self.port.writes), 1)
        parsed = bench.arguments(["--port", "FAKE", "--log", "unused", "home", *self.HOME_ARGS, "--cleanup-stop", "normal"])
        self.assertEqual(parsed.home_args, self.HOME_ARGS)
        self.assertEqual(parsed.home_facts, ())

    FACTS = ("mechanics", "rates", "ramp", "zero-offset", "auxiliary", "inputs")

    def home_arguments(self, *tokens):
        return bench.arguments(["--port", "FAKE", "--log", "unused", "home", *tokens, "--cleanup-stop", "normal"])

    def test_home_mode_accepts_33_34_35_and_keeps_switch_methods_explicit(self):
        # Methods 33 and 34 are now reachable (owner decision D3); each fact stays the caller's.
        for method in ("33", "34", "35"):
            parsed = self.home_arguments(method, *self.HOME_ARGS[1:], "--fact", "mechanics")
            self.assertEqual(parsed.home_args[0], method); self.assertEqual(parsed.home_facts, ("mechanics",))
        for rejected in (("18", *self.HOME_ARGS[1:]), ("15", *self.HOME_ARGS[1:]), ("-1", *self.HOME_ARGS[1:]),
                         ("3", *self.HOME_ARGS[1:]), ("3", *self.HOME_ARGS[1:], "--fact", "inputs"),
                         ("3", *self.HOME_ARGS[1:], "--wiring", "x0", "connected"),
                         ("35", *self.HOME_ARGS[1:], "--fact", "everything"),
                         ("35", *self.HOME_ARGS[1:], "--fact", "rates", "--fact", "rates"),
                         ("35", *self.HOME_ARGS[1:], "--wiring", "x9", "connected")):
            with self.subTest(rejected=rejected), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                self.home_arguments(*rejected)
        parsed = self.home_arguments("3", *self.HOME_ARGS[1:], "--fact", "inputs", "--wiring", "x0", "connected")
        self.assertEqual(parsed.home_wiring, (("x0", "connected"),))

    def home_console(self, install=None):
        """A real home terminal behind real read fixtures and a scripted install reply."""
        typed, home = TypedSerial(), HomeSerial()
        homed = []
        def handler(i, command, args):
            if command == "wiring":
                return encoded(reply(i, command, result="done", target=17, address=1, generation=9,
                                     configuration_generation=3, inputs=[2, 0, 0, 0], outputs=[0] * 2, bus_traffic=False, **WIRING_KEYS))
            if command == "home" and args[:1] == ["qualification"]:
                return encoded(install(i) if install else reply(i, "home-qualification-install", result="done"))
            if not homed and (command == "read" or (command == "home" and args[:1] == ["read"])):
                return typed(i, command, args)
            if command == "release" and int(args[0]) in typed.retained:
                return typed(i, command, args)
            if command == "home": homed.append(i)
            return home(i, command, args)
        return self.session(handler)

    def test_home_campaign_installs_exactly_the_stated_facts_before_one_home(self):
        console = self.home_console()
        bench.home_campaign(console, home_args=self.HOME_ARGS, facts=self.FACTS, wiring=(),
                            cleanup_stop="normal", timeout_s=3, address=1)
        lines = [line.decode() for line in self.port.writes]
        commands = [" ".join(line.split()[1:]) for line in lines]
        self.assertEqual([next(j for j, line in enumerate(commands) if line.startswith(name)) < commands.index("home qualification install 35 60 30 100 " + " ".join(self.FACTS))
                          for name in ("read config", "read state", "home read")], [True, True, True])
        install = next(line for line in commands if line.startswith("home qualification install"))
        self.assertEqual(install, "home qualification install 35 60 30 100 " + " ".join(self.FACTS))
        self.assertLess(commands.index(install), next(i for i, line in enumerate(commands) if line.startswith("home 35")))
        self.assertEqual(sum(line.startswith("home 35") for line in commands), 1)
        self.assertEqual(self.events[-1]["homes_attempted"], 1)

    def test_home_campaign_declares_wiring_before_its_reads(self):
        console = self.home_console()
        bench.home_campaign(console, home_args=self.HOME_ARGS, facts=self.FACTS, wiring=(("x0", "connected"),),
                            cleanup_stop="normal", timeout_s=3, address=1)
        commands = [" ".join(line.decode().split()[1:]) for line in self.port.writes]
        self.assertEqual(commands[1], "wiring x0 connected")
        self.assertTrue(commands[2].startswith("read config"))

    def test_home_campaign_without_facts_asserts_none(self):
        def handler(i, command, args):
            if command == "home":
                return encoded(reply(i, command, ok=False, result="qualification_required", address=1, operation_id=0))
            return Serial.normal(i, command, args)
        console = self.session(handler)
        with self.assertRaises(bench.BenchError) as raised:
            bench.home_campaign(console, home_args=self.HOME_ARGS, facts=(), wiring=(),
                                cleanup_stop="normal", timeout_s=3, address=1)
        self.assertIn("qualification_required", str(raised.exception))
        self.assertEqual([line.decode().split()[1:] for line in self.port.writes][1:], [["home", *self.HOME_ARGS, "1"]])
        self.assertEqual(self.events[-1]["cleanup"], "not_required")

    def test_refused_install_names_its_reason_and_sends_no_home(self):
        for fields in (dict(result="missing_fact", fact="index"), dict(result="reads_required", read_first="home read"),
                       dict(result="stated_offset_required")):
            console = self.home_console(lambda i: reply(i, "home-qualification-install", ok=False, **fields))
            with self.subTest(fields=fields), self.assertRaises(bench.BenchError) as raised:
                bench.home_campaign(console, home_args=self.HOME_ARGS, facts=self.FACTS, wiring=(),
                                    cleanup_stop="normal", timeout_s=3, address=1)
            self.assertIn(fields["result"], str(raised.exception))
            self.assertTrue(console.synchronized)
            self.assertFalse(any(line.decode().split()[1:3] == ["home", "35"] for line in self.port.writes))

    def test_qualification_route_replies_are_exact(self):
        for fields in (dict(ok=True, result="accepted"), dict(ok=True, result="done", fact="index"),
                       dict(ok=False, result="made_up"), dict(ok=False, result="missing_fact"),
                       dict(ok=False, result="reads_required"), dict(ok=False, result="busy", fact="index"),
                       dict(ok=True, result="done", operation_id=7)):
            def handler(i, command, args):
                if command == "velocity": return encoded(reply(i, "velocity-qualification-install", **fields))
                return Serial.normal(i, command, args)
            console = self.session(handler)
            with self.subTest(fields=fields), self.assertRaises(bench.BenchError):
                console.command("velocity-qualification-install", host_args=("rpm", "ramp", "inputs"))
        console = self.session()
        for command, tokens in (("velocity-qualification-install", ("rpm", "rpm")), ("velocity-qualification-install", ("bogus",)),
                                ("position-clear-qualification-install", ("rpm",)), ("home-qualification-install", ("35", "60")),
                                ("home-qualification-revoke", ("extra",)), ("motion-profile-start-speed-relation", ("30",)),
                                ("motion-profile-start-speed-relation", ("3001", "20")), ("motion-profile-start-speed-relation", ("30", "0"))):
            with self.subTest(command=command, tokens=tokens), self.assertRaises(ValueError):
                console.begin(command, host_args=tokens)
        self.assertEqual(len(self.port.writes), 1)

    def test_binding_checked_start_speed_install(self):
        route = "motion-profile-start-speed-relation"
        request = ("30", "47", "4", "11", "23", "2")
        receipt = dict(result="done", address=4, binding_generation=11, configuration_generation=23,
                       serial_generation=2, raw_word=30, minimum_rpm=47, qualified_us=300,
                       maximum_age_us=500000, bus_traffic=False)
        def handler(i, command, args):
            if command == "motion-profile":
                self.assertEqual(args, ["start-speed", "relation", *request])
                return encoded(reply(i, route, **fields))
            return Serial.normal(i, command, args)
        fields = receipt
        console = self.session(handler)
        self.assertEqual(console.command(route, host_args=request)["qualified_us"], 300)
        for key in receipt:
            with self.subTest(key=key):
                fields = dict(receipt)
                del fields[key]
                with self.assertRaises(bench.BenchError):
                    self.session(handler).command(route, host_args=request)
        for key in ("address", "binding_generation", "configuration_generation", "serial_generation",
                    "raw_word", "minimum_rpm", "qualified_us", "maximum_age_us", "bus_traffic", "tx_hex"):
            fields = dict(receipt, **{key: True if key in ("bus_traffic", "qualified_us", "maximum_age_us") else 3})
            with self.subTest(key=key), self.assertRaises(bench.BenchError):
                self.session(handler).command(route, host_args=request)
        for bad in (request[:3], request[:5], request + ("1",), ("30","47","248","1","1","1"),
                    ("30","47","4","1","0","1"), ("30","47","4","1","1","4294967296")):
            with self.assertRaises(ValueError):
                console.begin(route, host_args=bad)

    def test_selected_position_refusal_detail(self):
        def stale(i, command, args):
            if command == "move":
                return encoded(reply(i, "move-relative", result="accepted", operation_id=10, address=1,
                                     reason="start_speed_relation"))
            return Serial.normal(i, command, args)
        with self.assertRaisesRegex(bench.BenchError, "stale refusal"):
            self.session(stale).begin("move-relative", address=1, move_args=self.MOVE_ARGS)
        for command in bench.MOVE_COMMANDS:
            handle = bench.Command(None, 1, command, 0, 1, 4, None, None)
            for reason, read in (("start_speed_relation", "motion-profile read"),
                                 ("start_speed_above_request", "none"), ("profile_stale", "motion-profile read")):
                refusal = dict(ok=False, result="unavailable", address=4, operation_id=0,
                               purpose="motion", reason=reason, read_first=read)
                bench.Console._check_admission_refusal(handle, refusal)
                for bad in (dict(refusal, address=1), dict(refusal, operation_id=1), dict(refusal, result="busy"),
                            dict(refusal, terminal="x0"), dict(refusal, read_first="read config"),
                            {k:v for k,v in refusal.items() if k != "address"}):
                    with self.assertRaises(bench.BenchError):
                        bench.Console._check_admission_refusal(handle, bad)
                for other in ("enable", "group-move", "velocity"):
                    with self.assertRaises(bench.BenchError):
                        bench.Console._check_admission_refusal(bench.Command(None,1,other,0,1,4,None,None), refusal)

    def test_qualification_required_is_a_recognized_refusal(self):
        def handler(i, command, args):
            if command == "velocity": return encoded(reply(i, "velocity", ok=False, result="qualification_required", address=1, operation_id=0))
            return Serial.normal(i, command, args)
        console = self.session(handler)
        result = console.command("velocity", velocity_args=("30", "rpm", "native", "200", "configured", "normal"), address=1)
        self.assertEqual(result["result"], "qualification_required"); self.assertTrue(console.synchronized)

    def test_io_qualification_preserves_exact_facts_and_context(self):
        def handler(i, command, args):
            if command == "io":
                self.assertEqual(args[0], "qualification")
                return encoded(reply(i, "io-qualification-" + args[1], result="done"))
            return Serial.normal(i, command, args)
        console = self.session(handler)
        requests = (
            ("install", ("247", "x3", "17", "1", "assign", "before", "triggers-inhibited", "protection-removal")),
            ("install", ("member", "2", "x0", "7", "0", "finite-move", "after", "triggers-inhibited")),
            ("install", ("1", "x0", "0", "0", "configure", "unknown")),
            ("install", ("1", "y1", "10", "1", "1", "assign", "after", "control", "either")),
            ("revoke", ("1", "y1", "assign")),
            ("revoke", ("member", "2", "x0", "finite-move")),
        )
        for action, tokens in requests:
            console.command("io-qualification-" + action, host_args=tokens)
            self.assertEqual(self.port.writes[-1].decode().split()[1:], ["io", "qualification", action, *tokens])
        for function in range(18):
            value = bench.io_qualification_arguments("io-qualification-install", ("1", "x0", str(function), "0", "assign", "unknown"))
            self.assertEqual(value["function"], function)
            self.assertFalse(value["triggers_inhibited"] or value["protection_removal"])
        console.next_id = 0xFFFFFFFF
        console.command("io-qualification-install", host_args=requests[0][1])
        self.assertLessEqual(len(self.port.writes[-1]), 128)
        self.assertLessEqual(len(self.port.writes[-1].split()), 22)

    def test_io_qualification_invalid_tokens_never_reach_serial(self):
        console = self.session()
        bad = (
            ("install", ()), ("install", ("member",)),
            ("install", ("0", "x0", "0", "0", "assign", "unknown")),
            ("install", ("248", "x0", "0", "0", "assign", "unknown")),
            ("install", ("1", "x4", "0", "0", "assign", "unknown")),
            ("install", ("1", "x00", "0", "0", "assign", "unknown")),
            ("install", ("1", "x0", "18", "0", "assign", "unknown")),
            ("install", ("1", "x0", "1.0", "0", "assign", "unknown")),
            ("install", ("1", "x0", "0", "2", "assign", "unknown")),
            ("install", ("1", "x0", "0", "0", "assign", "guessed")),
            ("install", ("1", "x0", "0", "0", "assign", "unknown", "all")),
            ("install", ("1", "x0", "0", "0", "assign", "unknown", "triggers-inhibited", "triggers-inhibited")),
            ("install", ("1", "x0", "0", "0", "configure", "unknown", "protection-removal")),
            ("install", ("member", "1", "x0", "0", "0", "assign", "unknown")),
            ("install", ("1", "y0", "11", "0", "0", "assign", "unknown", "none", "either")),
            ("install", ("1", "y0", "6", "0", "0", "assign", "unknown", "none", "either")),
            ("install", ("1", "y0", "0", "0", "2", "assign", "unknown", "none", "either")),
            ("install", ("1", "y0", "0", "0", "0", "assign", "unknown", "guess", "either")),
            ("install", ("1", "y0", "0", "0", "0", "assign", "unknown", "none", "guess")),
            ("install", ("1", "y0", "0", "0", "0", "assign", "unknown", "none", "either", "extra")),
            ("inspect", ("1", "x0")), ("inspect", ("1", "x0", "assign", "extra")),
            ("revoke", ("member", "2", "x0", "configure")), ("revoke", ("1", "y0", "finite-move")),
        )
        for action, tokens in bad:
            with self.subTest(action=action, tokens=tokens), self.assertRaises(ValueError):
                console.begin("io-qualification-" + action, host_args=tokens)
        with self.assertRaises(ValueError):
            console.begin("io-qualification-revoke", host_args=("1", "x0", "assign"), address=1)
        self.assertEqual(len(self.port.writes), 1)

    def test_io_qualification_cannot_claim_a_write_or_operation(self):
        for fields in (dict(result="accepted"), dict(result="done", operation_id=0), dict(result="done", command_id=7),
                       dict(result="done", bus_traffic=True), dict(result="done", tx_hex="0106"), dict(result="done", tx_bytes=8)):
            def handler(i, command, args):
                if command == "io": return encoded(reply(i, "io-qualification-install", **fields))
                return Serial.normal(i, command, args)
            console = self.session(handler)
            with self.subTest(fields=fields), self.assertRaises(bench.BenchError):
                console.command("io-qualification-install", host_args=("1", "x0", "0", "0", "assign", "unknown"))
        for fields in (dict(result="qualification_required"), dict(result="reads_required", read_first="io read")):
            def refused(i, command, args):
                if command == "io": return encoded(reply(i, "io-qualification-install", ok=False, **fields))
                return Serial.normal(i, command, args)
            console = self.session(refused)
            result = console.command("io-qualification-install", host_args=("1", "x0", "0", "0", "assign", "unknown"))
            self.assertEqual(result["result"], fields["result"])
            self.assertTrue(console.synchronized)

    def test_home_qualification_gate_is_one_attempt_with_no_cleanup_write(self):
        def handler(i, command, args):
            if command == "home":
                self.assertEqual(tuple(args[:-1]), self.HOME_ARGS)
                return encoded(reply(i, command, ok=False, result="timing_unqualified"))
            return Serial.normal(i, command, args)
        console = self.session(handler)
        with self.assertRaises(bench.BenchError):
            bench.move_campaign(console, command="home", move_args=None, home_args=self.HOME_ARGS,
                                cleanup_stop="normal", timeout_s=3, address=1)
        self.assertEqual([line.decode().split()[1] for line in self.port.writes], ["version", "home"])
        self.assertEqual(self.events[-1]["homes_attempted"], 1)
        self.assertEqual(self.events[-1]["cleanup"], "not_required")

    def test_home_unresolved_and_invalid_are_exact_unadmitted_results(self):
        for method, disposition in (("15", "invalid"), ("-1", "unresolved")):
            def handler(i, command, args):
                if command != "home": return Serial.normal(i, command, args)
                return encoded(reply(i, command, ok=False, result=disposition, address=1, operation_id=0))
            console = self.session(handler)
            result = console.command("home", home_args=(method, *self.HOME_ARGS[1:]), address=1)
            self.assertFalse(result["ok"])
            self.assertEqual(result["result"], disposition)
            self.assertFalse(console.operations)
            self.assertTrue(console.synchronized)
            self.assertEqual([line.decode().split()[1] for line in self.port.writes], ["version", "home"])

    def test_negative_admission_cannot_invent_disposition_operation_or_target(self):
        for fields in ({"result": "made_up_success"}, {"result": []}, {"result": {}},
                       {"operation_id": 99}, {"operation_id": False},
                       {"address": 2}, {"address": True}):
            def handler(i, command, args):
                if command != "home": return Serial.normal(i, command, args)
                item = reply(i, command, ok=False, result="unresolved", address=1, operation_id=0)
                item.update(fields); return encoded(item)
            console = self.session(handler)
            with self.subTest(fields=fields), self.assertRaises(bench.BenchError):
                console.command("home", home_args=("18", *self.HOME_ARGS[1:]), address=1)
            self.assertFalse(console.synchronized)
            self.assertEqual(len(self.port.writes), 2)

    MOVE_ARGS = ("1000", "steps", "native", "60", "configured")
    def test_home_success_inspection_release_and_bounded_stop_cleanup(self):
        console = self.session(HomeSerial(), fragment=19)
        bench.move_campaign(console, command="home", move_args=None, home_args=self.HOME_ARGS,
                            cleanup_stop="normal", timeout_s=3, address=1)
        commands = [line.decode().split()[1] for line in self.port.writes]
        self.assertEqual(commands.count("home"), 1); self.assertEqual(commands.count("stop"), 1)
        self.assertNotIn("recover", commands); self.assertFalse(console.operations)
        self.assertEqual(self.events[-1]["cleanup"], "drive_reported_standstill")
        self.assertEqual(self.events[-1]["physical_observation"], "not_supplied")

    def test_home_malformed_completion_keeps_unknown_cleanup_without_replay(self):
        console = self.session(HomeSerial(lambda r: r.update(homed_low_observed=False)))
        with self.assertRaises(bench.BenchError):
            bench.move_campaign(console, command="home", move_args=None, home_args=self.HOME_ARGS,
                                cleanup_stop="normal", timeout_s=3, address=1)
        self.assertEqual([line.decode().split()[1] for line in self.port.writes], ["version", "home"])
        self.assertFalse(console.synchronized); self.assertEqual(self.events[-1]["cleanup"], "unknown")

    def test_home_impossible_admission_motion_is_not_trusted(self):
        # Unknown bits are retained by reads, but cannot qualify home readiness.
        for flag in (4, 8, 16, 32, 64, 0x80, 0x8000):
            record = home_terminal(1)
            record["prerequisites"]["raw_motion"] = flag
            with self.subTest(flag=flag), self.assertRaises(bench.BenchError):
                bench.Console._check_home(record, 1, None)

    def test_home_forged_local_failure_cannot_relabel_success(self):
        for outcome, detail in (("cancelled", 22), ("transport_error", 21)):
            record = home_terminal(1)
            record.update(ok=False, state="failed", completion="not_observed", outcome=outcome,
                          uncertain=True, status="ILLEGAL_VALUE", detail=detail)
            record["failure_evidence"] = list(record["zero_evidence"])
            with self.subTest(outcome=outcome), self.assertRaises(bench.BenchError):
                bench.Console._check_home(record, 1, None)

    def test_home_deadline_can_follow_on_time_intermediate_completion(self):
        record = home_terminal(1)
        record.update(ok=False, state="failed", completion="not_observed", outcome="deadline",
                      uncertain=True, status="ILLEGAL_VALUE", detail=20, deadline_us=1350, serviced_us=1600)
        record["zero_evidence"] = [0, 0, "", 0, 0, False, False, False, False, 0, 0, 0, 0, "OK", 0, 0]
        # The qualifying completion closed on time, but delayed delivery leaves
        # no budget to issue its required subsequent zero-pair read.
        record["completion_evidence"][11] = 1600
        record["last_observation"] = list(record["completion_evidence"])
        record["failure_evidence"] = list(record["completion_evidence"])
        bench.Console._check_home(record, 1, None)
        record["serviced_us"] = record["failure_evidence"][11] = 1320
        record["last_observation"][11] = record["completion_evidence"][11] = 1320
        with self.assertRaises(bench.BenchError):
            bench.Console._check_home(record, 1, None)

    def test_driver_exact_grammar_rejects_without_port_traffic(self):
        console = self.session()
        for args in (None, (), ("set",), ("set", "direction", "1", "direction", "0"),
                     ("set", "direction", "1.0"), ("set", "subdivision", "-1"),
                     ("set", "subdivision", "65536"), ("read", "1"), ("set", "unknown", "1"),
                     ("set", "positive-limit", "9223372036854775808")):
            with self.assertRaises(ValueError): console.command("driver", driver_args=args)
        self.assertEqual(len(self.port.writes), 1)
        self.assertEqual(bench.driver_arguments(("set", "positive-limit", "9223372036854775807", "negative-limit", "-9223372036854775808")),
                         {"positive-limit": 2**63 - 1, "negative-limit": -2**63})

    def test_position_start_speed_exact_grammar_and_one_attempt(self):
        terminal = position_start_speed_terminal(2)
        console = self.session(operation_transcript(terminal))
        self.assertEqual(bench.position_start_speed_arguments(("0",)), 0)
        self.assertEqual(bench.position_start_speed_arguments(("3000",)), 3000)
        for invalid in (-1, 3001, 65535, 2**32, True, 0.5, "30", None):
            with self.assertRaises(ValueError): console.set_position_start_speed(invalid)
        for invalid in (None, (), ("-1",), ("0.5",), ("3001",), ("30", "extra"), ("٣٠",), (30,)):
            with self.assertRaises(ValueError): console.begin("motion-profile-start-speed", host_args=invalid)
        with self.assertRaises(ValueError):
            console.begin("motion-profile-start-speed", host_args=("3000",), address=2)
        self.assertEqual(len(self.port.writes), 1)
        handle = console.begin("motion-profile-start-speed", host_args=("3000",))
        self.assertEqual(console.wait(handle)["prior"]["raw"], 65535)
        self.assertEqual(self.port.writes[-1], b"@2 motion-profile start-speed 3000\n")
        result = console.command("result", operation_id=102)
        self.assertEqual(result["progress"][0][6], 3000)
        console.command("release", operation_id=102)
        self.assertEqual(len(self.port.writes), 4)
        self.assertFalse(console.operations)
        console = self.session(operation_transcript(position_start_speed_terminal(2)))
        self.assertTrue(console.set_position_start_speed(3000)["ok"])
        self.assertEqual(self.port.writes, [b"@1 version\n", b"@2 motion-profile start-speed 3000\n", b"@3 release 102\n"])

    def test_position_start_speed_strict_prior_and_interpretation(self):
        terminal = position_start_speed_terminal(2)
        bench.Console._check_driver(terminal, 1, ("3000",), "position_start_speed")
        changes = [lambda t: t.update(physical_scaling_known=True), lambda t: t.update(echo_readback_policy=True),
                   lambda t: t.update(requested_native=3001), lambda t: t["prior"].update(raw=1),
                   lambda t: t["prior"].update(known_fields=1), lambda t: t["prior"].update(operation_id=103),
                   lambda t: t["prior"].update(raw_hex="01030200017984"),
                   lambda t: t["prior"].update(delivered_us=1001),
                   lambda t: t["progress"][0].__setitem__(2, 1), lambda t: t["progress"][0].__setitem__(1, 0x10),
                   lambda t: t.update(outcome="update_not_admitted", ok=False, state="failed", status="INVALID_CONFIG")]
        for change in changes:
            broken = copy.deepcopy(terminal); change(broken)
            with self.assertRaises(bench.BenchError): bench.Console._check_driver(broken, 1, None, "position_start_speed")
        with self.assertRaises(bench.BenchError):
            bench.Console._check_driver(terminal, 1, ("2999",), "position_start_speed")

    def test_homing_auxiliary_all_choices_and_one_attempt(self):
        for choice in range(12):
            with self.subTest(choice=choice):
                terminal = homing_auxiliary_terminal(2, choice)
                bench.Console._check_driver(terminal, 1, (str(choice),), "homing_auxiliary")
                console = self.session(operation_transcript(terminal))
                result = console.set_homing_auxiliary(choice)
                self.assertEqual(result["requested_choice"], choice)
                self.assertEqual(result["prior"]["raw"], 65535)
                self.assertEqual(result["progress"][0][6], choice)
                self.assertFalse(result["active_policy_qualified"])
                self.assertEqual(self.port.writes, [b"@1 version\n",
                    f"@2 home auxiliary {choice}\n".encode("ascii"), b"@3 release 102\n"])
                self.assertFalse(console.operations)

    def test_homing_auxiliary_exact_choice_grammar_before_traffic(self):
        console = self.session(operation_transcript(homing_auxiliary_terminal(2)))
        for invalid in (-1, 12, 65535, 2**32, True, 7.5, "7", None):
            with self.assertRaises(ValueError): console.set_homing_auxiliary(invalid)
        for invalid in (None, (), ("-1",), ("7.5",), ("12",), ("65535",), ("7", "extra"), ("?",), (7,)):
            with self.assertRaises(ValueError): console.begin("home-auxiliary", host_args=invalid)
        with self.assertRaises(ValueError):
            console.begin("home-auxiliary", host_args=("7",), address=2)
        self.assertEqual(self.port.writes, [b"@1 version\n"])
        handle = console.begin("home-auxiliary", host_args=("7",))
        self.assertEqual(console.wait(handle)["prior"]["raw"], 65535)
        retained = console.command("result", operation_id=102)
        self.assertEqual(retained["progress"][0][6], 7)
        console.command("release", operation_id=102)
        self.assertEqual(len(self.port.writes), 4)

    def test_homing_auxiliary_strict_evidence_and_qualification_boundary(self):
        terminal = homing_auxiliary_terminal(2)
        changes = [lambda t: t.update(active_policy_qualified=True),
                   lambda t: t.update(active_policy_qualified=0),
                   lambda t: t.update(active_settings_known=True),
                   lambda t: t.update(echo_readback_policy=True),
                   lambda t: t.update(requested_choice=12),
                   lambda t: t.update(requested_choice=65535),
                   lambda t: t.update(requested_choice=True),
                   lambda t: t["prior"].update(raw=7),
                   lambda t: t["prior"].update(known_fields=1),
                   lambda t: t["prior"].update(operation_id=103),
                   lambda t: t["prior"].update(raw_hex="0103020007F986"),
                   lambda t: t["prior"].update(delivered_us=1001),
                   lambda t: t["progress"][0].__setitem__(2, 7),
                   lambda t: t["progress"][0].__setitem__(1, 0x31),
                   lambda t: t["progress"][0].__setitem__(7, True),
                   lambda t: t.update(outcome="update_not_admitted", ok=False, state="failed", status="INVALID_CONFIG")]
        for change in changes:
            broken = copy.deepcopy(terminal); change(broken)
            with self.assertRaises(bench.BenchError):
                bench.Console._check_driver(broken, 1, None, "homing_auxiliary")
        with self.assertRaises(bench.BenchError):
            bench.Console._check_driver(terminal, 1, ("6",), "homing_auxiliary")
        with self.assertRaises(bench.BenchError):
            bench.Console._check_driver(terminal, 1, None, "position_start_speed")

    def test_driver_read_update_and_retained_inspection_correlation(self):
        for update in (False, True):
            terminal = None
            def handler(i, command, args):
                nonlocal terminal
                if command == "version": return Serial.normal(i, command, args)
                if command == "driver":
                    self.assertIn(args[0], ("read", "set"))
                    terminal = driver_terminal(i, update)
                    return encoded(reply(i, "driver", result="accepted", address=1, operation_id=i + 100)) + encoded(terminal)
                if command == "result": return encoded({**terminal, "type": "reply", "id": i, "command": "result"})
                return Serial.normal(i, command, args)
            console = self.session(handler)
            args = ("set", "direction", "1") if update else ("read",)
            handle = console.begin("driver", address=1, driver_args=args)
            self.assertEqual(console.wait(handle), terminal)
            inspected = console.command("result", operation_id=handle.operation_id)
            self.assertEqual(inspected["evidence"], terminal["evidence"])
            self.assertIn(b"driver", self.port.writes[1])
            self.assertTrue(console.command("release", operation_id=handle.operation_id)["ok"])

    def test_driver_checked_partial_progress_cannot_be_fabricated(self):
        for update in (False, True):
            item = driver_terminal(2, update)
            bench.Console._check_driver(item, 1, ("set", "direction", "1") if update else ("read",))
            changes = [lambda t: t.update(active_settings_known=True), lambda t: t.update(configuration_generation=0),
                       lambda t: t.update(effects=2), lambda t: t.update(uncertain=True),
                       lambda t: t["evidence"][0].__setitem__(5, "00"), lambda t: t["evidence"][0].__setitem__(13, 0),
                       lambda t: t.update(evidence_columns=[])]
            if update:
                changes += [lambda t: t["progress"][0].__setitem__(4, False), lambda t: t["progress"][0].__setitem__(6, 2),
                            lambda t: t["progress"][0].__setitem__(7, True), lambda t: t["progress"][0].__setitem__(9, "unknown")]
            else:
                changes += [lambda t: t["observation"].update(positive_bits=0), lambda t: t["observation"].update(known_fields=0)]
            for change in changes:
                broken = copy.deepcopy(item); change(broken)
                with self.assertRaises(bench.BenchError): bench.Console._check_driver(broken, 1, None)

    def test_driver_read_campaign_inspects_releases_once_and_never_writes(self):
        terminal = None
        def handler(i, command, args):
            nonlocal terminal
            if command == "driver":
                self.assertEqual(args, ["read", "1"])
                terminal = driver_terminal(i)
                return encoded(reply(i, "driver", result="accepted", address=1, operation_id=i + 100)) + encoded(terminal)
            if command == "result": return encoded({**terminal, "type": "reply", "id": i, "command": "result"})
            return Serial.normal(i, command, args)
        console = self.session(handler)
        bench.driver_read_campaign(console, timeout_s=0.1, address=1)
        self.assertEqual([line.decode().split()[1] for line in self.port.writes], ["version", "driver", "result", "release"])
        parsed = bench.arguments(["--port", "fake", "--log", "unused.jsonl", "driver-read"])
        self.assertEqual(parsed.mode, "driver-read")
        self.assertEqual(parsed.count, 1)

    def test_driver_unconfirmed_reads_fail_without_publishing_readback(self):
        for update in (False, True):
            item = driver_terminal(2, update)
            item["evidence"][-1][9] = False
            # A valid CRC, address and payload do not confirm the responder.
            with self.assertRaises(bench.BenchError): bench.Console._check_driver(item, 1, None)
            item.update(ok=False, state="failed", outcome="unconfirmed_response", status="ILLEGAL_VALUE", detail=17,
                        completed_steps=len(item["evidence"]) - 1, observation=None)
            if update:
                item["uncertain"] = True
                item["progress"][0][5] = False
                item["progress"][0][6] = 0
            bench.Console._check_driver(item, 1, None)
            if update:
                self.assertTrue(item["progress"][0][4])
                self.assertEqual(item["progress"][0][9], "acknowledged")
                broken = copy.deepcopy(item)
                broken["progress"][0][5] = True
                broken["progress"][0][6] = 1
                broken["uncertain"] = False
                with self.assertRaises(bench.BenchError): bench.Console._check_driver(broken, 1, None)
    VELOCITY_ARGS = ("60", "rpm", "native", "500", "configured", "normal")

    def test_velocity_strict_correlation_retention_and_single_cleanup(self):
        console = self.session(VelocitySerial(), fragment=19)
        events = []; console.emit = lambda event, **data: events.append((event, data))
        bench.velocity_campaign(console, velocity_args=self.VELOCITY_ARGS, cleanup_stop="normal", timeout_s=3, address=1)
        commands = [line.decode().split()[1] for line in self.port.writes]
        self.assertEqual(commands.count("velocity"), 1); self.assertEqual(commands.count("stop"), 1)
        self.assertNotIn("recover", commands); self.assertFalse(console.operations)
        self.assertEqual(events[-1][1]["cleanup"], "drive_reported_standstill")
        self.assertEqual(events[-1][1]["physical_observation"], "not_supplied")
        self.assertEqual(events[-1][1]["velocities_attempted"], 1)

    def test_velocity_rejection_and_poison_never_replay(self):
        def rejected(i, command, args):
            if command == "velocity": return encoded(reply(i, command, ok=False, result="timing_unqualified"))
            return Serial.normal(i, command, args)
        console = self.session(rejected)
        with self.assertRaises(bench.BenchError):
            bench.velocity_campaign(console, velocity_args=self.VELOCITY_ARGS, cleanup_stop="fast", timeout_s=3, address=1)
        self.assertEqual([line.decode().split()[1] for line in self.port.writes], ["version", "velocity"])
        console = self.session(VelocitySerial(lambda item: item.update(command_id=99)))
        events = []; console.emit = lambda event, **data: events.append((event, data))
        with self.assertRaises(bench.BenchError):
            bench.velocity_campaign(console, velocity_args=self.VELOCITY_ARGS, cleanup_stop="normal", timeout_s=3, address=1)
        self.assertFalse(console.synchronized)
        self.assertEqual(events[-1][1]["cleanup"], "unknown")
        self.assertEqual([line.decode().split()[1] for line in self.port.writes], ["version", "velocity"])

    def test_velocity_bad_evidence_has_no_success_shape(self):
        for mutate in (lambda t: t.update(native_rpm=0), lambda t: t.update(stop_due_us=500999),
                lambda t: t.update(running_observed=False), lambda t: t.update(needs_stop=True),
                lambda t: t.update(service_missed=True), lambda t: t.update(stop_completion="not_observed"),
                lambda t: t["trigger_evidence"].update(raw_hex="010600270001F806"),
                lambda t: t["activity_evidence"].update(earliest_us=1000),
                lambda t: t["stop_write_evidence"].update(response_confirmed=False),
                lambda t: t["stop_observation"].update(raw_hex=t["activity_evidence"]["raw_hex"]),
                lambda t: t.update(ok=False, state="failed"), lambda t: t.update(stop_outcome="transport_error"),
                lambda t: t.update(raw_motion=65535), lambda t: t.update(raw_alarm=65535),
                lambda t: t.pop("last_observation"), lambda t: t["last_observation"].update(raw_hex=""),
                lambda t: t["last_observation"].update(latest_us=501001),
                lambda t: t["last_observation"].update(step=1),
                lambda t: t["last_observation"].update(earliest_us=1000, latest_us=1000),
                lambda t: t["last_observation"].update(earliest_us=2100, latest_us=2200, delivered_us=2300)):
            terminal = velocity_terminal(2); mutate(terminal)
            with self.assertRaises(bench.BenchError): bench.Console._check_velocity(terminal, 1, self.VELOCITY_ARGS)

    def test_velocity_failed_start_preserves_uncertainty_after_checked_stop(self):
        t = velocity_terminal(2)
        t.update(ok=False, state="failed", outcome="transport_error", status="FRAME_ERROR", detail=19, execution="unknown", uncertain=True)
        t.update(running_observed=False, observation_known=False, raw_alarm=None, raw_motion=None)
        t["activity_evidence"] = dict(t["stop_failure_evidence"])
        t["last_observation"] = {key: t["stop_failure_evidence"][key] for key in ("step", "raw_hex", "earliest_us", "latest_us", "delivered_us")}
        e = t["trigger_evidence"]
        e.update(event=1, raw_hex="", received_length=0, response_confirmed=False, qualified=False,
                 execution_unknown=True, earliest_us=0, latest_us=0, status="FRAME_ERROR", detail=19)
        t["failure_evidence"] = dict(e)
        bench.Console._check_velocity(t, 1, self.VELOCITY_ARGS)
        self.assertFalse(t["needs_stop"]); self.assertTrue(t["uncertain"])
        t["uncertain"] = False
        with self.assertRaisesRegex(bench.BenchError, "uncertainty"):
            bench.Console._check_velocity(t, 1, self.VELOCITY_ARGS)

    def test_velocity_parser_is_exact_bounded_and_requires_cleanup_policy(self):
        for args in (("nan", *self.VELOCITY_ARGS[1:]), ("1/0", *self.VELOCITY_ARGS[1:]),
                (*self.VELOCITY_ARGS[:3], "0", *self.VELOCITY_ARGS[4:]),
                (*self.VELOCITY_ARGS[:3], "12001", *self.VELOCITY_ARGS[4:]),  # Wired bench 14: the console bound.
                (*self.VELOCITY_ARGS, "round", "nearest", "-1"),
                (*self.VELOCITY_ARGS, "round", "nearest", "1", "approx", "1")):
            with self.assertRaises(ValueError): bench.velocity_arguments(args)
        with self.assertRaises(ValueError):
            bench.velocity_campaign(self.session(VelocitySerial()), velocity_args=self.VELOCITY_ARGS,
                                    cleanup_stop="normal", timeout_s=0.5, address=1)
        parsed = bench.arguments(["--port", "FAKE", "--log", "unused", "velocity", "60", "rpm", "native", "500", "configured", "normal", "--cleanup-stop", "fast"])
        self.assertEqual(parsed.velocity_args, self.VELOCITY_ARGS); self.assertEqual(parsed.cleanup_stop, "fast")

    def test_velocity_acceleration_grammar_and_retained_ramp(self):
        args = ("60", "rpm", "native", "500", "accel", "700", "60", "rpm/s", "normal", "ramp-round", "nearest")
        parsed = bench.velocity_arguments(args)
        self.assertEqual((parsed["ramp"], parsed["ramp_rounding"], parsed["acceleration"]["unit"]), ("acceleration", 1, [3, 1, 0]))
        for bad in (("60", "rpm", "native", "500", "accel", "0", "60", "rpm/s", "normal"),
                    ("60", "rpm", "native", "500", "accel", "700", "60", "rpm", "normal"),
                    ("60", "rpm", "native", "500", "accel", "-7", "60", "rpm/s", "normal"),
                    (*self.VELOCITY_ARGS, "ramp-round", "nearest")):
            with self.assertRaises(ValueError): bench.velocity_arguments(bad)
        t = velocity_terminal(2)
        t.update(ramp="acceleration", staging_words=[60, 86, 1000], requested_ramp_ms=[85.714285714285708, 1000])
        t["requested"].update(acceleration=700.0, deceleration=60.0, acceleration_unit=[3, 1, 0], deceleration_unit=[3, 1, 0], ramp_rounding=1)
        bench.Console._check_velocity(t, 1, args)
        for mutate in (lambda t: t.update(staging_words=[60, 0, 1000]), lambda t: t.update(requested_ramp_ms=[90, 1000]),
                       lambda t: t["requested"].update(acceleration=600.0), lambda t: t["requested"].update(ramp_rounding=0),
                       lambda t: t.update(ramp="configured")):
            bad = velocity_terminal(2)
            bad.update(ramp="acceleration", staging_words=[60, 86, 1000], requested_ramp_ms=[85.714285714285708, 1000])
            bad["requested"].update(acceleration=700.0, deceleration=60.0, acceleration_unit=[3, 1, 0], deceleration_unit=[3, 1, 0], ramp_rounding=1)
            mutate(bad)
            with self.assertRaises(bench.BenchError): bench.Console._check_velocity(bad, 1, args)
        cli = bench.arguments(["--port", "FAKE", "--log", "unused", "velocity", "60", "rpm", "native", "500", "accel", "normal",
                               "--acceleration", "700", "60", "rpm/s", "--ramp-round", "nearest", "--cleanup-stop", "fast"])
        self.assertEqual(cli.velocity_args, args)

    def test_velocity_late_qualified_failure_is_retained_not_mistaken_for_success(self):
        t = velocity_terminal(2)
        t.update(ok=False, state="failed", outcome="deadline", status="ILLEGAL_VALUE", detail=19,
                 execution="unknown", uncertain=True, running_observed=False, observation_known=False,
                 raw_alarm=None, raw_motion=None, serviced_us=1000100, stop_execution="not_transmitted",
                 stop_completion="not_observed", stop_outcome="deadline", needs_stop=True, completion="not_observed")
        empty = dict(t["stop_failure_evidence"])
        t["activity_evidence"] = dict(empty); t["stop_write_evidence"] = dict(empty); t["stop_observation"] = dict(empty)
        t["last_observation"] = {key: empty[key] for key in ("step", "raw_hex", "earliest_us", "latest_us", "delivered_us")}
        # The codec still checked the echo; only the operation missed its budget.
        t["trigger_evidence"].update(earliest_us=501001, latest_us=501050, delivered_us=501100)
        t["failure_evidence"] = dict(t["trigger_evidence"])
        t["stop_failure_evidence"].update(event=3, delivered_us=1000100, status="ILLEGAL_VALUE", detail=19)
        bench.Console._check_velocity(t, 1, self.VELOCITY_ARGS)
        forged = copy.deepcopy(t)
        raw = bytearray.fromhex(forged["trigger_evidence"]["raw_hex"]); raw[-1] ^= 1
        forged["trigger_evidence"]["raw_hex"] = raw.hex()
        forged["failure_evidence"] = dict(forged["trigger_evidence"])
        with self.assertRaisesRegex(bench.BenchError, "codec result"):
            bench.Console._check_velocity(forged, 1, self.VELOCITY_ARGS)
        t["needs_stop"] = False
        with self.assertRaisesRegex(bench.BenchError, "stop obligation"):
            bench.Console._check_velocity(t, 1, self.VELOCITY_ARGS)

    def test_velocity_host_timeout_is_finite_and_retains_unknown_stop(self):
        console = self.session(VelocitySerial(admission_only=True))
        events = []; console.emit = lambda event, **data: events.append((event, data))
        with self.assertRaises(bench.BenchError):
            bench.velocity_campaign(console, velocity_args=self.VELOCITY_ARGS, cleanup_stop="normal", timeout_s=1, address=1)
        self.assertLess(self.clock.now, 1.1)
        self.assertFalse(console.synchronized); self.assertEqual(events[-1][1]["cleanup"], "unknown")
        self.assertEqual([line.decode().split()[1] for line in self.port.writes], ["version", "velocity"])

    def test_velocity_clean_idle_interrupt_requests_one_stop_and_routes_original_terminal(self):
        fixture = VelocitySerial(admission_only=True)
        def handler(request_id, command, args):
            response = fixture(request_id, command, args)
            if command == "stop":
                # The interrupted velocity still owns its original correlation;
                # its terminal may arrive interleaved with the cleanup stop.
                return encoded(fixture.retained[102]) + response
            return response
        console = self.session(handler, fragment=19)
        interrupted = False
        def sleep(delay):
            nonlocal interrupted
            if not interrupted:
                interrupted = True
                raise KeyboardInterrupt()
            self.clock.sleep(delay)
        console.sleep = sleep
        with self.assertRaises(KeyboardInterrupt):
            bench.velocity_campaign(console, velocity_args=self.VELOCITY_ARGS,
                                    cleanup_stop="normal", timeout_s=3, address=1)
        commands = [line.decode().split()[1] for line in self.port.writes]
        self.assertEqual(commands.count("velocity"), 1)
        self.assertEqual(commands.count("stop"), 1)
        self.assertNotIn("recover", commands)
        self.assertTrue(console.synchronized)
        self.assertFalse(console.operations)
        summary = self.events[-1]
        self.assertEqual(summary["cleanup"], "drive_reported_standstill")
        self.assertEqual(summary["velocity_result"]["operation_id"], 102)
        self.assertEqual(summary["error"], "interrupted")
        self.assertFalse(summary["ok"])

    def test_velocity_interrupted_serial_read_keeps_unknown_cleanup(self):
        console = self.session(VelocitySerial(admission_only=True))
        original = self.port.read
        def interrupted_read(limit):
            if any(handle.accepted for handle in console.pending.values()):
                raise KeyboardInterrupt()  # No assertion that the OS consumed zero bytes.
            return original(limit)
        self.port.read = interrupted_read
        with self.assertRaises(KeyboardInterrupt):
            bench.velocity_campaign(console, velocity_args=self.VELOCITY_ARGS,
                                    cleanup_stop="normal", timeout_s=3, address=1)
        self.assertFalse(console.synchronized)
        self.assertEqual([line.decode().split()[1] for line in self.port.writes], ["version", "velocity"])
        self.assertEqual(self.events[-1]["cleanup"], "unknown")

    def test_velocity_rejects_impossible_precision_tokens_and_failure_records(self):
        for change in (
                lambda t: t.update(exact_arithmetic=False),
                lambda t: t.update(requested_rpm_approximate=60),
                lambda t: t.update(ok=False, state="failed", outcome="transport_error", status="ILLEGAL_VALUE", detail=18),
                lambda t: t["activity_evidence"].update(step=0),
                lambda t: t["last_observation"].update(step=255),
                lambda t: t["last_observation"].update(latest_us=3049),
                lambda t: t["stop_write_evidence"].update(step=1),
                lambda t: t["stop_observation"].update(step=0),
                lambda t: t["stop_write_evidence"].update(earliest_us=1100, latest_us=1150, delivered_us=1200),
                lambda t: t["failure_evidence"].update(event=3, delivered_us=503100, status="ILLEGAL_VALUE", detail=17)):
            terminal = velocity_terminal(2)
            change(terminal)
            with self.assertRaises(bench.BenchError):
                bench.Console._check_velocity(terminal, 1, self.VELOCITY_ARGS)

    def test_velocity_local_time_and_missing_activity_failures_have_no_fabricated_frame(self):
        terminal = velocity_terminal(2)
        terminal.update(ok=False, state="failed", outcome="deadline", status="ILLEGAL_VALUE", detail=24,
                        uncertain=True, service_missed=True)
        bench.Console._check_velocity(terminal, 1, self.VELOCITY_ARGS)
        terminal = velocity_terminal(2)
        terminal.update(ok=False, state="failed", outcome="observation_limit", status="ILLEGAL_VALUE", detail=25,
                        uncertain=True, running_observed=False, raw_motion=1)
        terminal["activity_evidence"] = dict(terminal["failure_evidence"])
        raw = bytes((1, 3, 4, 0, 0, 0, 1))
        terminal["last_observation"]["raw_hex"] = (raw + bench.wire_crc(raw).to_bytes(2, "little")).hex()
        bench.Console._check_velocity(terminal, 1, self.VELOCITY_ARGS)

    def test_velocity_unsent_trigger_expiry_preserves_staging_without_fake_reply(self):
        terminal = velocity_terminal(2)
        terminal.update(ok=False, state="failed", outcome="deadline", status="ILLEGAL_VALUE", detail=17,
                        phase=1, serviced_us=501000, execution="not_transmitted", uncertain=True,
                        completion="not_observed", needs_stop=False, running_observed=False,
                        observation_known=False, raw_alarm=None, raw_motion=None, polls=0,
                        stop_execution="not_transmitted", stop_completion="not_observed", stop_outcome="none")
        empty = terminal["failure_evidence"]
        for name in ("trigger_evidence", "activity_evidence", "stop_write_evidence", "stop_observation"):
            terminal[name] = dict(empty)
        terminal["last_observation"] = {key: empty[key] for key in
                                       ("step", "raw_hex", "earliest_us", "latest_us", "delivered_us")}
        bench.Console._check_velocity(terminal, 1, self.VELOCITY_ARGS)
        terminal["serviced_us"] -= 1
        with self.assertRaisesRegex(bench.BenchError, "failure lacks terminal evidence"):
            bench.Console._check_velocity(terminal, 1, self.VELOCITY_ARGS)

    def test_velocity_late_start_reply_keeps_unknown_execution(self):
        t = velocity_terminal(2)
        t.update(ok=False, state="failed", outcome="deadline", status="ILLEGAL_VALUE", detail=19,
                 execution="unknown", uncertain=True, running_observed=False, observation_known=False, raw_alarm=None, raw_motion=None)
        t["trigger_evidence"].update(earliest_us=501001, latest_us=501050, delivered_us=501100)
        t["failure_evidence"] = dict(t["trigger_evidence"])
        t["activity_evidence"] = dict(t["stop_failure_evidence"])
        t["last_observation"] = {key: t["stop_failure_evidence"][key] for key in ("step", "raw_hex", "earliest_us", "latest_us", "delivered_us")}
        t["stop_write_evidence"].update(earliest_us=501200, latest_us=501250, delivered_us=501300)
        bench.Console._check_velocity(t, 1, self.VELOCITY_ARGS)
        t["execution"] = "acknowledged"
        with self.assertRaises(bench.BenchError): bench.Console._check_velocity(t, 1, self.VELOCITY_ARGS)

    def test_late_write_preserves_checked_codec_independently_of_execution(self):
        action = action_terminal(2, "enable")
        empty = copy.deepcopy(action["failure_evidence"])
        action.update(ok=False, state="failed", outcome="deadline", status="ILLEGAL_VALUE", detail=11,
                      execution="unknown", completion="not_observed", observation_known=False,
                      raw_alarm=None, raw_motion=None, polls=0, serviced_us=10100)
        action["write_evidence"].update(earliest_us=10001, latest_us=10050, delivered_us=10100)
        action["last_observation"] = empty
        action["failure_evidence"] = dict(action["write_evidence"])
        bench.Console._check_action(action, "enable", 1, None)
        home = home_terminal(2); empty_home = list(home["failure_evidence"])
        home.update(ok=False, state="failed", outcome="deadline", status="ILLEGAL_VALUE", detail=20,
                    execution="unknown", completion="not_observed", uncertain=True, observation_known=False,
                    raw_alarm=0, raw_motion=0, polls=0, phase=1, deadline_us=1250, serviced_us=1260,
                    completion_observed_us=0)
        home["trigger_evidence"][9:12] = [1241, 1251, 1260]
        for name in ("activity_evidence", "last_observation", "completion_evidence", "zero_evidence"):
            home[name] = list(empty_home)
        home["failure_evidence"] = list(home["trigger_evidence"])
        bench.Console._check_home(home, 1, None)
        for item, name, check in (
                (action, "write_evidence", lambda t: bench.Console._check_action(t, "enable", 1, None)),
                (home, "trigger_evidence", lambda t: bench.Console._check_home(t, 1, None))):
            key = "raw_hex" if name == "write_evidence" else 2
            for fault in ("crc", "echo"):
                forged = copy.deepcopy(item)
                raw = bytearray.fromhex(forged[name][key])
                if fault == "crc": raw[-1] ^= 1
                else:
                    raw[5] ^= 1
                    raw[-2:] = bench.wire_crc(raw[:-2]).to_bytes(2, "little")
                forged[name][key] = raw.hex()
                forged["failure_evidence"] = copy.deepcopy(forged[name])
                with self.assertRaisesRegex(bench.BenchError, "codec result"):
                    check(forged)

    def test_supplied_write_uncertainty_survives_checked_echo_and_observation(self):
        for item, check in (
                (action_terminal(2, "enable"), lambda t: bench.Console._check_action(t, "enable", 1, None)),
                (move_terminal(2), lambda t: bench.Console._check_move(t, 1, self.MOVE_ARGS))):
            evidence = "write_evidence" if "action_kind" in item and item["action_kind"] else "trigger_evidence"
            item[evidence]["execution_unknown"] = True
            with self.assertRaises(bench.BenchError): check(item)
            item["execution"] = "unknown"
            check(item)
        # Ordinary settings cannot use the stored-settings echo/readback policy.
        item = driver_terminal(2, True)
        item.update(ok=False, state="failed", outcome="unconfirmed_response", status="ILLEGAL_VALUE", detail=17,
                    uncertain=True, completed_steps=0, serviced_us=1120)
        item["evidence"] = item["evidence"][:1]
        item["evidence"][0][11] = True
        item["progress"][0][4:7] = [False, False, 0]
        item["progress"][0][-1] = "unknown"
        bench.Console._check_driver(item, 1, None)
        item["progress"][0][4] = True; item["progress"][0][-1] = "acknowledged"
        with self.assertRaises(bench.BenchError): bench.Console._check_driver(item, 1, None)

    def test_unknown_home_can_report_observation_without_success(self):
        def uncertain(t):
            t.update(ok=False, state="failed", outcome="unconfirmed_response", status="ILLEGAL_VALUE", detail=24,
                     execution="unknown", uncertain=True)
            t["trigger_evidence"][6] = False
            t["failure_evidence"] = copy.deepcopy(t["trigger_evidence"])
        console = self.session(HomeSerial(uncertain))
        handle = console.begin("home", home_args=("35", "60", "30", "100", "zero"), timeout_s=.1)
        terminal = console.wait(handle)
        self.assertEqual(terminal["completion"], "observed")
        self.assertFalse(terminal["ok"])
        inspected = console.command("result", operation_id=terminal["operation_id"], timeout_s=.1)
        self.assertEqual(inspected["failure_evidence"], terminal["trigger_evidence"])
        for change in (lambda t: t.update(uncertain=False), lambda t: t.update(homed_low_observed=False),
                       lambda t: t["zero_evidence"].__setitem__(6, False),
                       lambda t: t.update(failure_evidence=copy.deepcopy(t["zero_evidence"]))):
            forged = copy.deepcopy(terminal); change(forged)
            with self.assertRaises(bench.BenchError): bench.Console._check_home(forged, 1, None)

    def test_position_clear_qualification_inspection_is_local_and_exact(self):
        def respond(request_id, command, args):
            if command != "position-clear": return Serial.normal(request_id, command, args)
            self.assertEqual((command, args), ("position-clear", ["qualification"]))
            return encoded(reply(request_id, "position-clear-qualification", present=True, valid=True,
                target=1, address=1, generation=9, configuration_generation=3, semantics_qualified=True))
        console = self.session(respond)
        item = console.command("position-clear-qualification", timeout_s=.1)
        self.assertTrue(item["valid"])
        for fields in (dict(generation=0), dict(present=False), dict(semantics_qualified=False),
                       dict(operation_id=1), dict(address=True)):
            forged = dict(item, **fields)
            with self.assertRaises(bench.BenchError): bench.Console._check_position_clear_qualification(forged)
        empty = dict(item, present=False, valid=False, semantics_qualified=False,
                     target=0, address=0, generation=0, configuration_generation=0)
        bench.Console._check_position_clear_qualification(empty)

    def test_move_setup_policies_and_checked_partial_writes(self):
        import copy
        for setup, changes, selected in (("stored", [], (0, 0)), ("verify", [], (0, 0)),
                ("verify", [0], (0, 1)), ("verify", [1], (1, 1)), ("verify", [2], (2, 1)),
                ("verify", [3], (3, 2)), ("verify", [4], (3, 2)), ("verify", [0, 2], (0, 5))):
            t = move_terminal(2)
            empty = dict(t["failure_evidence"])
            t.update(setup=setup, trigger_step=2 if setup == "verify" else 1,
                     setup_offset=selected[0], setup_count=selected[1], verification_known=setup == "verify",
                     verification_words=[0] * 5, verification_raw_hex="", verification_evidence=dict(empty))
            if setup == "verify":
                before = list(t["staging_words"])
                for i in changes: before[i] += 1
                raw = bytes((1, 3, 10)) + b"".join(word.to_bytes(2, "big") for word in before)
                raw += bench.wire_crc(raw).to_bytes(2, "little")
                t.update(verification_words=before, verification_raw_hex=raw.hex(),
                         verification_evidence=dict(t["staging_evidence"], raw_hex=raw[:9].hex(),
                             received_length=15, tx_accepted=8, earliest_us=1010, latest_us=1020, delivered_us=1030))
                for name in ("staging_evidence", "trigger_evidence", "activity_evidence", "last_observation"):
                    t[name]["step"] += 1
            if selected[1] == 0:
                t.update(staging_applied=False, setup_execution="not_transmitted", staging_evidence=dict(empty))
            else:
                offset, count = selected
                value = t["staging_words"][offset]
                prefix = bytes((1, 6, 0, 0x21 + offset, value >> 8, value & 255)) if count == 1 else bytes((1, 16, 0, 0x21 + offset, 0, count))
                t["staging_evidence"].update(raw_hex=(prefix + bench.wire_crc(prefix).to_bytes(2, "little")).hex(),
                                             tx_accepted=8 if count == 1 else 13 if count == 2 else 19)
            args = self.MOVE_ARGS + ("setup", setup)
            bench.Console._check_move(t, 1, args)
            bad = copy.deepcopy(t)
            bad["trigger_step"] = 3
            with self.assertRaises(bench.BenchError): bench.Console._check_move(bad, 1, args)
            if setup == "verify":
                for key, value in (("verification_raw_hex", t["verification_raw_hex"][:-2] + "ff"),
                                   ("verification_known", False), ("setup_count", 4)):
                    bad = copy.deepcopy(t); bad[key] = value
                    with self.assertRaises(bench.BenchError): bench.Console._check_move(bad, 1, args)
        for tokens in (("setup",), ("setup", "unknown"), ("setup", "verify", "setup", "stored")):
            with self.assertRaises(ValueError): bench.move_arguments("relative", self.MOVE_ARGS + tokens)

    def test_move_verification_timeout_is_read_failure_without_write_uncertainty(self):
        t = move_terminal(2)
        empty = dict(t["failure_evidence"])
        failure = dict(empty, event=1, tx_accepted=8, tx_complete=True, delivered_us=1100,
                       status="ILLEGAL_VALUE", detail=1)
        t.update(setup="verify", trigger_step=2, setup_offset=0, setup_count=5,
                 verification_known=False, verification_words=[0] * 5, verification_raw_hex="",
                 verification_evidence=failure, failure_evidence=dict(failure),
                 ok=False, state="failed", outcome="transport_error", status="ILLEGAL_VALUE", detail=1,
                 setup_execution="not_transmitted", execution="not_transmitted", completion="not_observed",
                 staging_applied=False, uncertain=False, running_observed=False, observation_known=False,
                 raw_alarm=None, raw_motion=None, serviced_us=1100, polls=0)
        for key in ("staging_evidence", "trigger_evidence", "activity_evidence", "last_observation"):
            t[key] = dict(empty)
        bench.Console._check_move(t, 1, self.MOVE_ARGS + ("setup", "verify"))
        t["uncertain"] = True
        with self.assertRaisesRegex(bench.BenchError, "uncertainty"):
            bench.Console._check_move(t, 1, self.MOVE_ARGS + ("setup", "verify"))

    def test_absolute_and_angle_preserve_coordinates_and_start_flags(self):
        for kind in ("absolute", "angle"):
            def converted(t):
                t.update(command="move-" + kind, move_kind=kind, endpoint_known=True,
                         endpoint_native=1000, displacement_native=250)
                t["requested"].update(relative=False, wrapped=kind == "angle")
                if kind == "angle": t["requested"].update(unit="deg", frame=1)
                t["reference"].update(target=1, generation=9, configuration_generation=3,
                    native_known=True, native_position=750, source=3, observed_us=900, maximum_age_us=10000)
                raw = bytes((1, 6, 0, 0x27, 0, 5))
                t["trigger_evidence"]["raw_hex"] = (raw + bench.wire_crc(raw).to_bytes(2, "little")).hex()
            arguments = self.MOVE_ARGS if kind == "absolute" else ("1000", "deg", "motor", "shortest", "reject", "60", "configured")
            responder = MoveSerial(converted)
            def handler(i, command, args):
                raw = responder(i, command, args)
                if command == "move":
                    raw = raw.replace(b"move-relative", ("move-" + kind).encode())
                return raw
            console = self.session(handler)
            result = console.command("move-" + kind, address=1, move_args=arguments)
            self.assertEqual(result["effective_native"], 1000)
            self.assertEqual(result["displacement_native"], 250)
            self.assertIn(("move " + kind).encode(), self.port.writes[1])
            for mutate in (lambda t: t["reference"].update(configuration_generation=4),
                           lambda t: t["reference"].update(observed_us=1001),
                           lambda t: t["reference"].update(native_known=False),
                           lambda t: t.update(endpoint_native=1001),
                           lambda t: t["requested"].update(wrapped=kind != "angle")):
                bad = copy.deepcopy(result); mutate(bad)
                with self.assertRaises(bench.BenchError): bench.Console._check_move(bad, 1, arguments, kind)
            wrong = copy.deepcopy(result)
            wrong["trigger_evidence"]["raw_hex"] = move_terminal(2)["trigger_evidence"]["raw_hex"]
            with self.assertRaises(bench.BenchError): bench.Console._check_move(wrong, 1, arguments, kind)

    def test_rounded_radian_move_keeps_public_api_provenance(self):
        item = move_terminal(2)
        item["requested"].update(numerator=1, unit="rad", frame=1, rounding=1, approximate=True,
            maximum_quantization_error=0.5, maximum_approximation_error=math.nextafter(1e-9, 0))
        item.update(exact_arithmetic=False, requested_native_approximate=1000.125,
                    rounding_error=-0.125, approximation_error_bound=1e-11)
        arguments = ("1", "rad", "motor", "60", "configured", "round", "nearest", "0.5", "approx", "0.000000001")
        bench.Console._check_move(item, 1, arguments)
        with self.assertRaises(bench.BenchError):
            bench.Console._check_move(item, 1, arguments[:-1] + ("0.000000002",))
        for malformed in (("1", "deg", "motor", "60", "configured", "round", "nearest", "1", "approx", "1"),
                          ("1", "turn", "motor", "shortest", "wrong", "60", "configured")):
            with self.assertRaises(ValueError): bench.move_arguments("angle" if "shortest" in malformed else "relative", malformed)

    def test_clear_position_is_separate_zero_only_observation(self):
        console = self.session(ActionSerial())
        result = console.command("position-clear", address=1)
        self.assertEqual(result["raw_position"], 0)
        self.assertIsNone(result["raw_motion"])
        self.assertEqual(self.port.writes[1], b"@2 position-clear 1\n")
        # Original function manual p70: auxiliary action 49 (0x31), not 0x22.
        self.assertEqual(bytes.fromhex(result["write_evidence"]["raw_hex"]), bytes.fromhex("0106002D0031D817"))
        for mutate in (lambda t: t.update(device_position=1), lambda t: t.update(position_clear_qualified=False),
                       lambda t: t.update(raw_position=1), lambda t: t.update(raw_motion=1),
                       lambda t: t.update(action_kind="clear_alarm")):
            bad = copy.deepcopy(result); mutate(bad)
            with self.assertRaises(bench.BenchError): bench.Console._check_action(bad, "position-clear", 1, None)
        wrong = copy.deepcopy(result)
        raw = bytes((1, 6, 0, 0x2D, 0, 0x22))
        wrong["write_evidence"]["raw_hex"] = (raw + bench.wire_crc(raw).to_bytes(2, "little")).hex()
        with self.assertRaises(bench.BenchError): bench.Console._check_action(wrong, "position-clear", 1, None)

    def test_unreferenced_absolute_keeps_displacement_and_reference_unknown(self):
        item = move_terminal(2)
        item.update(command="move-absolute", move_kind="absolute", effective_native=0, endpoint_native=0,
            endpoint_known=True, displacement_known=False, displacement_native=0,
            execution="unknown")
        item["staging_words"][3:] = [0, 0]
        item["requested"].update(relative=False, numerator=0)
        raw = bytes((1, 6, 0, 0x27, 0, 5))
        item["trigger_evidence"].update(raw_hex=(raw + bench.wire_crc(raw).to_bytes(2, "little")).hex(),
                                        response_confirmed=False)
        arguments = ("0", "steps", "native", "60", "configured")
        bench.Console._check_move(item, 1, arguments, "absolute")
        mutations = [lambda t: t.pop("displacement_known"), lambda t: t.update(displacement_known=True),
            lambda t: t.update(displacement_known=0), lambda t: t.update(displacement_native=-99),
            lambda t: t.update(endpoint_known=False), lambda t: t.update(zero_displacement=True),
            lambda t: t.update(effective_native=1), lambda t: t.update(endpoint_native=1),
            lambda t: t["requested"].update(numerator=1), lambda t: t["requested"].update(frame=1),
            lambda t: t["requested"].update(unit="fullsteps"), lambda t: t["requested"].update(relative=True),
            lambda t: t["reference"].update(native_known=True), lambda t: t["reference"].update(native_position=99),
            lambda t: t["reference"].update(source=3), lambda t: t["reference"].update(observed_us=900),
            lambda t: t["activity_evidence"].update(response_confirmed=False),
            lambda t: t["last_observation"].update(response_confirmed=False),
            lambda t: t["staging_evidence"].update(response_confirmed=False)]
        for mutate in mutations:
            bad = copy.deepcopy(item); mutate(bad)
            with self.subTest(mutation=mutate):
                with self.assertRaises(bench.BenchError): bench.Console._check_move(bad, 1, arguments, "absolute")
        for kind in ("relative", "angle"):
            with self.assertRaises(bench.BenchError): bench.Console._check_move(item, 1, None, kind)
        ordinary = move_terminal(2); ordinary["displacement_known"] = False
        with self.assertRaises(bench.BenchError): bench.Console._check_move(ordinary, 1, self.MOVE_ARGS)

    def test_zero_radians_absolute_retains_allowance_without_approximating(self):
        item = move_terminal(2)
        item.update(command="move-absolute", move_kind="absolute", effective_native=0, endpoint_native=0,
                    endpoint_known=True, displacement_native=-750)
        item["staging_words"][3:] = [0, 0]
        item["requested"].update(relative=False, numerator=0, unit="rad", frame=1, approximate=True,
                                 rounding=1, maximum_quantization_error=1, maximum_approximation_error=0.5)
        item["reference"].update(target=1, generation=9, configuration_generation=3,
            native_known=True, native_position=750, source=3, observed_us=900, maximum_age_us=10000)
        raw = bytes((1, 6, 0, 0x27, 0, 5))
        item["trigger_evidence"]["raw_hex"] = (raw + bench.wire_crc(raw).to_bytes(2, "little")).hex()
        args = ("0", "rad", "motor", "60", "configured", "round", "nearest", "1", "approx", "0.5")
        bench.Console._check_move(item, 1, args, "absolute")
        item["requested"]["numerator"] = 1
        with self.assertRaises(bench.BenchError): bench.Console._check_move(item, 1, None, "absolute")

    def test_finite_coordinate_modes_keep_explicit_policy_arguments(self):
        common = ["--port", "COM13", "--log", "unused.jsonl"]
        absolute = bench.arguments(common + ["move-absolute", "720", "deg", "motor", "60", "configured", "--cleanup-stop", "normal"])
        self.assertEqual(absolute.move_args, ("720", "deg", "motor", "60", "configured"))
        angle = bench.arguments(common + ["move-angle", "1", "rad", "motor", "shortest", "negative", "60", "configured",
            "--round", "nearest", "--maximum-error", "1", "--approximation-error", "0.001", "--cleanup-stop", "fast"])
        self.assertEqual(angle.move_args, ("1", "rad", "motor", "shortest", "negative", "60", "configured", "round", "nearest", "1", "approx", "0.001"))

    def test_unknown_move_inspections_preserve_api_rounding_and_radian_inputs(self):
        for rounding in (1, 2, 3, 4):
            item = move_terminal(2)
            item["requested"].update(numerator=2001 if rounding != 4 else 1999, denominator=2,
                rounding=rounding, maximum_quantization_error=0.5)
            item["rounding_error"] = -0.5 if rounding != 4 else 0.5
            def handler(request_id, command, args):
                return encoded(dict(item, type="reply", id=request_id, command="result")) if command == "result" else Serial.normal(request_id, command, args)
            console = self.session(handler)
            self.assertEqual(console.command("result", operation_id=102)["requested"]["rounding"], rounding)
        for rational in (True, False):
            item = move_terminal(2)
            item["requested"].update(numerator=1, denominator=1, unit="rad", frame=1, rounding=1,
                approximate=True, rational_radians=rational, radians=None if rational else 1,
                maximum_quantization_error=0.5, maximum_approximation_error=1e-9)
            item.update(exact_arithmetic=False, requested_native_approximate=1000.125,
                rounding_error=-0.125, approximation_error_bound=1e-11)
            bench.Console._check_move(item, 1, None)
            referenced = copy.deepcopy(item)
            referenced.update(endpoint_known=True, endpoint_native=51000, requested_native_approximate=51000.125)
            bench.Console._check_move(referenced, 1, None)
            for mutate in (lambda t: t["requested"].update(maximum_approximation_error=1e-12),
                           lambda t: t["requested"].update(maximum_quantization_error=0.1),
                           lambda t: t["requested"].update(approximate=False),
                           lambda t: t.update(requested_native_approximate=None)):
                bad = copy.deepcopy(item); mutate(bad)
                with self.assertRaises(bench.BenchError): bench.Console._check_move(bad, 1, None)
        item["requested"]["radians"] = None
        with self.assertRaises(bench.BenchError): bench.Console._check_move(item, 1, None)
        with self.assertRaises(bench.BenchError): bench.Console._check_move(item, 1, self.MOVE_ARGS)

    def test_move_retained_inspection_and_exact_request_correlation(self):
        console = self.session(MoveSerial())
        handle = console.begin("move-relative", address=1, move_args=self.MOVE_ARGS)
        result = console.wait(handle)
        self.assertTrue(result["ok"] and result["running_observed"])
        self.assertEqual(result["effective_native"], 1000)
        inspected = console.command("result", operation_id=handle.operation_id)
        self.assertEqual(inspected["staging_evidence"], result["staging_evidence"])
        console.command("release", operation_id=handle.operation_id)
        self.assertFalse(console.operations)
        self.assertEqual(self.port.writes[1], b"@2 move relative 1000 steps native 60 configured 1\n")

    def test_position_interrupt_exact_wire_and_ack_only_retention(self):
        for relative in (True, False):
            terminal = position_interrupt_terminal(2, relative=relative)
            console = self.session(operation_transcript(terminal), fragment=17)
            handle = console.begin("position-interrupt", host_args=("40",), timeout_s=.1)
            result = console.wait(handle)
            self.assertFalse(result["ok"])
            self.assertEqual(result["outcome"], "acknowledged")
            self.assertEqual(result["completion"], "not_observed")
            self.assertFalse(result["endpoint_known"] or result["displacement_known"])
            self.assertEqual(self.port.writes, [b"@1 version\n", b"@2 position interrupt 40\n"])
            inspected = console.command("result", operation_id=handle.operation_id)
            self.assertEqual(inspected["trigger_evidence"], result["trigger_evidence"])
            self.assertEqual(inspected["relation"]["original_operation_id"], 40)
            self.assertIs(console.operations[102], handle)
            console.command("release", operation_id=handle.operation_id)
            self.assertFalse(console.operations)

    def test_position_interrupt_arguments_reject_new_targets_and_setup_before_tx(self):
        console = self.session()
        for tokens in (None, (), ("0",), ("4294967296",), ("-1",), ("+1",), ("1.0",), ("1 2",),
                       ("1\nstop",), ("1", "2"), ("1", "setup", "stored"), (1,), ["1"], ("9" * 129,)):
            with self.subTest(tokens=tokens), self.assertRaises(ValueError):
                console.begin("position-interrupt", host_args=tokens)
        for extras in (dict(address=2), dict(operation_id=40), dict(stop_policy="normal"),
                       dict(move_args=self.MOVE_ARGS), dict(home_args=self.HOME_ARGS), dict(load=(0, 0, 0))):
            with self.subTest(extras=extras), self.assertRaises(ValueError):
                console.begin("position-interrupt", host_args=("40",), **extras)
        self.assertEqual(self.port.writes, [b"@1 version\n"])
        prefix = ["--port", "FAKE", "--log", "unused", "position-interrupt"]
        self.assertEqual(bench.arguments(prefix + ["4294967295"]).host_args, ("4294967295",))
        for extra in ([], ["0"], ["4294967296"], ["40", "1000"], ["40", "--setup", "stored"]):
            with self.subTest(extra=extra), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                bench.arguments(prefix + extra)

    def test_position_interrupt_pending_live_and_historical_have_relation_without_terminal_evidence(self):
        for known in (False, True):
            for superseded in (False, True):
                def handler(i, command, args):
                    if command == "position":
                        return encoded(reply(i, "position-interrupt", result="accepted", operation_id=102, address=1))
                    if command == "result":
                        return encoded(reply(i, command, result="pending", operation_id=102, command_id=2,
                            recovery=False, capture_read=False, read_kind=None, action_kind=None,
                            move_kind="relative", position_interrupt=True,
                            relation=dict(original_operation_id=40, replacement_operation_id=102, observation_superseded=superseded)))
                    return Serial.normal(i, command, args)
                console = self.session(handler)
                if known:
                    handle = console.begin("position-interrupt", host_args=("40",), timeout_s=.1)
                result = console.command("result", operation_id=102, timeout_s=.1)
                self.assertEqual(result["result"], "pending")
                self.assertEqual(result["relation"]["observation_superseded"], superseded)
                if known:
                    self.assertIsNone(handle.terminal)
                    self.assertIs(console.operations[102], handle)
                else:
                    self.assertFalse(console.operations)
                self.assertEqual(len(self.port.writes), 3 if known else 2)

    def test_position_interrupt_pending_rejects_identity_kind_and_terminal_conflicts(self):
        mutations = (
            lambda t: t.update(position_interrupt=1), lambda t: t.update(position_interrupt="true"),
            lambda t: t.update(move_kind="angle"), lambda t: t.update(velocity=True),
            lambda t: t.update(home=True), lambda t: t.update(driver=True), lambda t: t.update(action_kind="stop"),
            lambda t: t.update(read_kind="state"), lambda t: t.update(capture_read=True),
            lambda t: t.update(recovery=True), lambda t: t.pop("relation"),
            lambda t: t["relation"].update(replacement_operation_id=101),
            lambda t: t["relation"].update(original_operation_id=102),
            lambda t: t["relation"].update(observation_superseded=1),
            lambda t: t.update(outcome="acknowledged"), lambda t: t.update(trigger_evidence={}),
            lambda t: t.update(stored={}), lambda t: t.update(observation_known=False),
            lambda t: t.update(polls=0), lambda t: t.update(last_observation={}),
        )
        for mutate in mutations:
            for known in (False, True):
                def handler(i, command, args):
                    if command == "position":
                        return encoded(reply(i, "position-interrupt", result="accepted", operation_id=102, address=1))
                    if command == "result":
                        pending = reply(i, command, result="pending", operation_id=102, command_id=2,
                            recovery=False, capture_read=False, read_kind=None, action_kind=None,
                            move_kind="relative", position_interrupt=True,
                            relation=dict(original_operation_id=40, replacement_operation_id=102, observation_superseded=False))
                        mutate(pending)
                        return encoded(pending)
                    return Serial.normal(i, command, args)
                with self.subTest(known=known, mutation=mutations.index(mutate)):
                    console = self.session(handler)
                    if known:
                        handle = console.begin("position-interrupt", host_args=("40",), timeout_s=.1)
                    self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), ".+")
                    if known:
                        self.assertIsNone(handle.terminal)
                    self.assertEqual(len(self.port.writes), 3 if known else 2)

    def test_position_interrupt_refusal_and_lost_admission_do_not_replay_or_touch_original(self):
        for refused in (False, True):
            def handler(i, command, args):
                if command == "position":
                    return encoded(reply(i, "position-interrupt", ok=False, result="axis_conflict")) if refused else b""
                return Serial.normal(i, command, args)
            console = self.session(handler)
            original = bench.Command(console, 1, "move-relative", 0, 1, 1, None, 40)
            console.operations[40] = original
            if refused:
                result = console.command("position-interrupt", host_args=("40",), timeout_s=.1)
                self.assertEqual(result["result"], "axis_conflict")
            else:
                self.failed(lambda: console.begin("position-interrupt", host_args=("40",), timeout_s=.1), "deadline")
            self.assertIs(console.operations[40], original)
            self.assertIsNone(original.terminal)
            self.assertEqual(self.port.writes, [b"@1 version\n", b"@2 position interrupt 40\n"])

    def test_position_interrupt_malformed_evidence_never_publishes_or_replays(self):
        mutations = (
            lambda t: t.update(ok=True), lambda t: t.update(completion="observed"), lambda t: t.update(outcome="observed"),
            lambda t: t.update(observation_known=True), lambda t: t.update(running_observed=True),
            lambda t: t.update(endpoint_known=True), lambda t: t.update(displacement_known=True),
            lambda t: t.update(setup="write"), lambda t: t.update(staging_applied=True),
            lambda t: t.update(setup_execution="acknowledged"), lambda t: t.update(trigger_step=0),
            lambda t: t.update(last_observation=move_terminal(2)["last_observation"]),
            lambda t: t.update(polls=0), lambda t: t.update(reference={}),
            lambda t: t.update(position_confirmed=True), lambda t: t.update(observed_position=1000),
            lambda t: t.update(uncertain=True), lambda t: t.update(state="failed"),
            lambda t: t["stored"].update(original_operation_id=41), lambda t: t["stored"].update(generation=10),
            lambda t: t["stored"].update(configuration_generation=4), lambda t: t["stored"].update(address=2),
            lambda t: t["stored"].update(target=2), lambda t: t["stored"].update(qualified=False),
            lambda t: t["stored"].update(relative=False), lambda t: t["stored"].update(word_order=2),
            lambda t: t["stored"].update(qualified_us=1001), lambda t: t["stored"].update(maximum_age_us=100),
            lambda t: t["stored"].update(target_bits=1001), lambda t: t["stored"].update(speed=61),
            lambda t: t["stored"].update(start_speed=3001), lambda t: t["stored"].update(subdivision=399),
            lambda t: t.update(staging_words=[100, 100, 60, 1000, 0]),
            lambda t: t["relation"].update(observation_superseded=False),
            lambda t: t["relation"].update(original_operation_id=0),
            lambda t: t["trigger_evidence"].update(raw_hex="010600270001f801"),
            lambda t: t["trigger_evidence"].update(raw_hex="01060027000df804"),
            lambda t: t["trigger_evidence"].update(raw_hex="010600270009f9c6"),
            lambda t: t["trigger_evidence"].update(raw_hex="01030400000001"),
            lambda t: t["trigger_evidence"].update(step=0), lambda t: t["trigger_evidence"].update(event=2),
            lambda t: t["trigger_evidence"].update(tx_accepted=7),
            lambda t: t["trigger_evidence"].update(response_confirmed=False),
            lambda t: t["trigger_evidence"].update(qualified=False),
            lambda t: t["trigger_evidence"].update(earliest_us=999),
            lambda t: t["trigger_evidence"].update(delivered_us=1251),
            lambda t: t["failure_evidence"].update(step=1),
        )
        for index, mutate in enumerate(mutations):
            for route in ("live", "historical"):
                with self.subTest(mutation=index, route=route):
                    console = self.session(operation_transcript(position_interrupt_terminal(2), mutate, route == "live"))
                    if route == "live":
                        self.failed(lambda: console.wait(console.begin("position-interrupt", host_args=("40",), timeout_s=.1)), ".+")
                        self.assertIsNone(console.operations[102].terminal)
                    else:
                        self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), ".+")
                        self.assertFalse(console.operations)
                    self.assertEqual(len(self.port.writes), 2)

    def test_position_interrupt_original_id_and_retained_evidence_are_immutable(self):
        console = self.session(operation_transcript(position_interrupt_terminal(2)))
        self.failed(lambda: console.wait(console.begin("position-interrupt", host_args=("41",), timeout_s=.1)), "relation")
        self.assertEqual(len(self.port.writes), 2)
        def changed(item):
            item["stored"]["start_speed"] = 11
        console = self.session(operation_transcript(position_interrupt_terminal(2), changed))
        handle = console.begin("position-interrupt", host_args=("40",), timeout_s=.1)
        original = console.wait(handle)
        self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), "immutable")
        self.assertIs(handle.terminal, original)
        self.assertEqual(original["stored"]["start_speed"], 10)

    def test_position_interrupt_failures_conserve_execution_and_copied_evidence(self):
        cases = []
        for event, accepted, unknown in ((1, 3, True), (1, 8, True), (2, 0, False), (2, 8, True), (3, 0, False), (3, 8, True)):
            t = position_interrupt_terminal(2)
            failure = dict(t["failure_evidence"], step=1, event=event, tx_accepted=accepted,
                tx_complete=accepted == 8, execution_unknown=unknown, delivered_us=10000 if event == 3 else 1250,
                status="ILLEGAL_VALUE", detail={1: 17, 2: 18, 3: 16}[event])
            t.update(state="failed", outcome={1: "transport_error", 2: "cancelled", 3: "deadline"}[event],
                execution="unknown" if unknown else "not_transmitted", status=failure["status"], detail=failure["detail"],
                uncertain=bool(accepted or unknown), serviced_us=failure["delivered_us"],
                trigger_evidence=failure, failure_evidence=copy.deepcopy(failure))
            if accepted == 0:
                # Original completion/cancellation or replacement expiry can
                # finish the held request before old observation settles.
                t["relation"]["observation_superseded"] = False
            cases.append(t)
        for outcome, changes, status, detail, execution in (
            ("unconfirmed_response", dict(response_confirmed=False), "ILLEGAL_VALUE", 20, "unknown"),
            ("timing_unqualified", dict(qualified=False, earliest_us=0, latest_us=0), "ILLEGAL_VALUE", 19, "unknown"),
            ("reply_error", dict(raw_hex="010600270009f9c6", status="CRC_ERROR", detail=6, frame_error=6), "CRC_ERROR", 6, "unknown"),
            ("reply_error", dict(raw_hex="018602c3a1", received_length=5, status="EXCEPTION", detail=2, frame_error=10), "EXCEPTION", 2, "rejected"),
            ("deadline", dict(earliest_us=10000, latest_us=10001, delivered_us=10010), "ILLEGAL_VALUE", 16, "unknown"),
        ):
            t = position_interrupt_terminal(2)
            t["trigger_evidence"].update(changes)
            t.update(state="failed", outcome=outcome, status=status, detail=detail, execution=execution, uncertain=execution != "rejected",
                serviced_us=t["trigger_evidence"]["delivered_us"], failure_evidence=copy.deepcopy(t["trigger_evidence"]))
            cases.append(t)
        for index, terminal in enumerate(cases):
            with self.subTest(case=index):
                console = self.session(operation_transcript(terminal))
                handle = console.begin("position-interrupt", host_args=("40",), timeout_s=.1)
                result = console.wait(handle)
                self.assertFalse(result["ok"])
                inspected = console.command("result", operation_id=102, timeout_s=.1)
                self.assertEqual(inspected["failure_evidence"], result["trigger_evidence"])
                self.assertEqual(len(self.port.writes), 3)
                bad = copy.deepcopy(terminal)
                bad["uncertain"] = not bad["uncertain"]
                with self.assertRaises(bench.BenchError): bench.Console._check_position_interrupt(bad, 1, 40)
                bad = copy.deepcopy(terminal)
                bad["failure_evidence"]["transport_detail"] += 1
                with self.assertRaises(bench.BenchError): bench.Console._check_position_interrupt(bad, 1, 40)

    def test_position_interrupt_qualification_and_deadline_boundaries(self):
        t = position_interrupt_terminal(2)
        t["stored"].update(word_order=1, maximum_age_us=300)
        t["staging_words"] = [100, 100, 60, 1000, 0]
        # Closure at qualification expiry is inclusive, even with later delivery.
        bench.Console._check_position_interrupt(t, 1, 40)
        bad = copy.deepcopy(t)
        bad["trigger_evidence"]["latest_us"] += 1
        with self.assertRaises(bench.BenchError): bench.Console._check_position_interrupt(bad, 1, 40)
        t.update(state="failed", outcome="deadline", status="ILLEGAL_VALUE", detail=6,
                 execution="unknown", uncertain=True)
        t["trigger_evidence"]["latest_us"] += 1
        t["failure_evidence"] = copy.deepcopy(t["trigger_evidence"])
        bench.Console._check_position_interrupt(t, 1, 40)
        zero_age = position_interrupt_terminal(2)
        zero_age["stored"]["maximum_age_us"] = 0
        zero_age["trigger_evidence"].update(earliest_us=9999, latest_us=10000, delivered_us=10010)
        zero_age["serviced_us"] = 10010
        bench.Console._check_position_interrupt(zero_age, 1, 40)
        saturated = position_interrupt_terminal(2)
        saturated["stored"]["maximum_age_us"] = 0xFFFFFFFFFFFFFFFF
        bench.Console._check_position_interrupt(saturated, 1, 40)

    def test_position_interrupt_held_expiry_preserves_unsuperseded_original(self):
        t = position_interrupt_terminal(2)
        t["stored"]["maximum_age_us"] = 300
        failure = dict(t["failure_evidence"], step=1, event=3, delivered_us=1200,
                       status="ILLEGAL_VALUE", detail=6)
        t.update(state="failed", outcome="deadline", status="ILLEGAL_VALUE", detail=6,
            execution="not_transmitted", uncertain=False, serviced_us=1200,
            trigger_evidence=failure, failure_evidence=copy.deepcopy(failure))
        t["relation"]["observation_superseded"] = False
        console = self.session(operation_transcript(t))
        original = bench.Command(console, 1, "move-relative", 0, 1, 1, None, 40)
        console.operations[40] = original
        handle = console.begin("position-interrupt", host_args=("40",), timeout_s=.1)
        result = console.wait(handle)
        self.assertEqual(result["detail"], 6)
        self.assertIs(console.operations[40], original)
        self.assertIsNone(original.terminal)
        self.assertEqual(console.command("result", operation_id=102)["trigger_evidence"], failure)
        self.assertEqual(len(self.port.writes), 3)
        t["trigger_evidence"].update(tx_accepted=1, execution_unknown=True)
        t["failure_evidence"] = copy.deepcopy(t["trigger_evidence"])
        t.update(uncertain=True, execution="unknown")
        with self.assertRaisesRegex(bench.BenchError, "unsuperseded"):
            bench.Console._check_position_interrupt(t, 1, 40)

    def test_position_interrupt_programmatic_historical_result_has_zero_command_id(self):
        # Reproduced with an in-flight original observation and no old reply:
        # the held programmatic replacement expires without acquiring a bus
        # request. Its real formatter uses command_id=0 and relation=false.
        terminal = position_interrupt_terminal(2)
        failure = dict(terminal["failure_evidence"], step=1, event=3, delivered_us=10020,
                       status="ILLEGAL_VALUE", detail=16)
        terminal.update(command_id=0, state="failed", outcome="deadline", status="ILLEGAL_VALUE", detail=16,
            execution="not_transmitted", uncertain=False, serviced_us=10020,
            trigger_evidence=failure, failure_evidence=copy.deepcopy(failure))
        terminal["relation"]["observation_superseded"] = False
        for pending in (False, True):
            def handler(i, command, args):
                if command == "result":
                    record = dict(terminal, type="reply", id=i, command=command)
                    if pending:
                        record = reply(i, command, result="pending", operation_id=102, command_id=0,
                            recovery=False, capture_read=False, move_kind="relative", position_interrupt=True,
                            relation=terminal["relation"])
                    return encoded(record)
                return Serial.normal(i, command, args)
            console = self.session(handler)
            result = console.command("result", operation_id=102, timeout_s=.1)
            self.assertEqual(result["command_id"], 0)
            self.assertFalse(console.operations, "historical inspection must not invent a console admission")
            self.assertEqual(len(self.port.writes), 2)
        for command_id in (0, 1, 3, False, -1, 0x100000000, None):
            console = self.session(operation_transcript(position_interrupt_terminal(2),
                lambda item: item.update(command_id=command_id)))
            handle = console.begin("position-interrupt", host_args=("40",), timeout_s=.1)
            original = console.wait(handle)
            self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), "command ID")
            self.assertIs(handle.terminal, original)
            if command_id not in (0, 1, 3) or type(command_id) is not int:
                console = self.session(operation_transcript(terminal, lambda item: item.update(command_id=command_id)))
                self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), "command ID")

    def test_ordinary_move_relation_preserves_observed_completion_and_legacy_discriminator(self):
        t = move_terminal(2)
        t["relation"] = dict(original_operation_id=102, replacement_operation_id=103, observation_superseded=False)
        for position_interrupt in (None, False):
            if position_interrupt is False:
                t["position_interrupt"] = False
            console = self.session(operation_transcript(t))
            result = console.wait(console.begin("move-relative", move_args=self.MOVE_ARGS))
            self.assertTrue(result["ok"])
            self.assertEqual(result["completion"], "observed")
        for change in (dict(original_operation_id=103), dict(replacement_operation_id=102), dict(observation_superseded=1)):
            bad = copy.deepcopy(t)
            bad["relation"].update(change)
            console = self.session(operation_transcript(bad))
            self.failed(lambda: console.wait(console.begin("move-relative", move_args=self.MOVE_ARGS)), "relation")

    def test_move_trigger_closure_bound_includes_staging_delivery(self):
        def inclusive(t):
            t["trigger_evidence"]["earliest_us"] = t["staging_evidence"]["delivered_us"]
        console = self.session(MoveSerial(inclusive))
        result = console.command("move-relative", address=1, move_args=self.MOVE_ARGS)
        self.assertTrue(result["ok"])
        self.assertTrue(console.synchronized)
        self.assertEqual(len(self.port.writes), 3)  # Identify, move once, local release.

    def test_move_cancel_same_tick_as_staging_retains_cleanup_access(self):
        def cancelled(t):
            delivered = t["staging_evidence"]["delivered_us"]
            empty = copy.deepcopy(t["failure_evidence"])
            evidence = dict(empty, step=1, event=2, delivered_us=delivered,
                status="ILLEGAL_VALUE", detail=18)
            t.update(ok=False, state="failed", outcome="cancelled", status="ILLEGAL_VALUE", detail=18,
                execution="not_transmitted", completion="not_observed", uncertain=True, polls=0,
                serviced_us=delivered, running_observed=False, observation_known=False, raw_alarm=None, raw_motion=None)
            t["trigger_evidence"] = evidence
            t["failure_evidence"] = copy.deepcopy(evidence)
            t["activity_evidence"] = copy.deepcopy(empty)
            t["last_observation"] = empty
        console = self.session(MoveSerial(cancelled))
        events = []; console.emit = lambda event, **data: events.append((event, data))
        with self.assertRaisesRegex(bench.BenchError, "move rejected or failed: cancelled"):
            bench.move_campaign(console, move_args=self.MOVE_ARGS, cleanup_stop="normal", timeout_s=3, address=1)
        self.assertTrue(console.synchronized)
        commands = [line.decode().split()[1] for line in self.port.writes]
        self.assertEqual(commands.count("move"), 1)
        self.assertEqual(commands.count("stop"), 1)
        self.assertEqual(events[-1][1]["cleanup"], "drive_reported_standstill")
        self.assertTrue(events[-1][1]["move_result"]["uncertain"])

    def test_move_write_readiness_deadlines_and_delayed_delivery(self):
        def failure(step, age, delivered=None, local=False):
            item = move_terminal(2)
            item["prerequisites"]["maximum_age_us"] = age
            empty = copy.deepcopy(item["failure_evidence"])
            evidence = copy.deepcopy(item["staging_evidence" if step == 0 else "trigger_evidence"])
            if local:
                evidence = dict(empty, step=step, event=3, status="ILLEGAL_VALUE", detail=6)
            if delivered is not None: evidence["delivered_us"] = delivered
            item.update(ok=False, state="failed", outcome="deadline", status="ILLEGAL_VALUE", detail=6,
                completion="not_observed", serviced_us=evidence["delivered_us"], polls=0,
                running_observed=False, observation_known=False, raw_alarm=None, raw_motion=None,
                execution=("acknowledged" if evidence["latest_us"] <= 900 + age else "unknown") if step == 1 and not local else "not_transmitted",
                setup_execution=("not_transmitted" if local else "acknowledged" if evidence["latest_us"] <= 900 + age else "unknown") if step == 0 else "acknowledged",
                staging_applied=step != 0 or (not local and evidence["latest_us"] <= 900 + age), uncertain=not (step == 0 and local))
            item["staging_evidence" if step == 0 else "trigger_evidence"] = evidence
            item["failure_evidence"] = copy.deepcopy(evidence)
            if step == 0: item["trigger_evidence"] = copy.deepcopy(empty)
            item["activity_evidence"] = copy.deepcopy(empty)
            item["last_observation"] = empty
            return item
        # Local readiness expiry may precede the overall deadline; late closure
        # stays UNKNOWN; only on-time closure retains ACK despite delayed delivery.
        for item in (failure(0, 250, 1150, True), failure(1, 400, 1300, True),
                     failure(0, 250), failure(0, 300), failure(1, 500)):
            with self.subTest(item=item):
                bench.Console._check_move(item, 1, self.MOVE_ARGS)
                if item["failure_evidence"]["event"] == 0:
                    forged = copy.deepcopy(item)
                    name = "staging_evidence" if forged["failure_evidence"]["step"] == 0 else "trigger_evidence"
                    raw = bytearray.fromhex(forged[name]["raw_hex"]); raw[-1] ^= 1
                    forged[name]["raw_hex"] = raw.hex()
                    forged["failure_evidence"] = dict(forged[name])
                    with self.assertRaisesRegex(bench.BenchError, "codec result"):
                        bench.Console._check_move(forged, 1, self.MOVE_ARGS)
        timely = move_terminal(2)
        timely["prerequisites"]["maximum_age_us"] = 1200  # Trigger closure equals cap2100; delivery2150.
        bench.Console._check_move(timely, 1, self.MOVE_ARGS)
        saturated = copy.deepcopy(timely)
        saturated["prerequisites"]["maximum_age_us"] = 2**64 - 1
        bench.Console._check_move(saturated, 1, self.MOVE_ARGS)
        for malformed in (failure(0, 250, 1149, True), failure(1, 400, 1299, True)):
            with self.assertRaises(bench.BenchError): bench.Console._check_move(malformed, 1, self.MOVE_ARGS)
        late = copy.deepcopy(timely); late["prerequisites"]["maximum_age_us"] -= 1
        with self.assertRaises(bench.BenchError): bench.Console._check_move(late, 1, self.MOVE_ARGS)
        expired_stage = copy.deepcopy(timely)
        expired_stage["staging_evidence"].update(delivered_us=2100)
        with self.assertRaises(bench.BenchError): bench.Console._check_move(expired_stage, 1, self.MOVE_ARGS)
        admission_at_expiry = copy.deepcopy(timely)
        admission_at_expiry["prerequisites"]["maximum_age_us"] = 100
        with self.assertRaises(bench.BenchError): bench.Console._check_move(admission_at_expiry, 1, self.MOVE_ARGS)
        unsent_after_stale_stage = failure(1, 350, 1300, True)
        with self.assertRaises(bench.BenchError): bench.Console._check_move(unsent_after_stale_stage, 1, self.MOVE_ARGS)

    def test_move_campaign_interrupt_before_acceptance_is_unknown_without_replay(self):
        def interrupt(request_id, command, arguments):
            if command == "move": raise KeyboardInterrupt()
            return Serial.normal(request_id, command, arguments)
        console = self.session(interrupt)
        events = []; console.emit = lambda event, **data: events.append((event, data))
        with self.assertRaises(KeyboardInterrupt):
            bench.move_campaign(console, move_args=self.MOVE_ARGS, cleanup_stop="normal", timeout_s=3, address=1)
        self.assertFalse(console.synchronized)
        self.assertEqual(len(self.port.writes), 2)
        self.assertEqual(events[-1][1]["cleanup"], "unknown")
        self.assertIn("framing", events[-1][1]["cleanup_error"])

    def test_move_campaign_interrupt_during_wait_is_unknown_without_replay(self):
        console = self.session(MoveSerial(admission_only=True))
        read = self.port.read
        def interrupt(limit):
            if not self.port.input and len(self.port.writes) == 2: raise KeyboardInterrupt()
            return read(limit)
        self.port.read = interrupt
        events = []; console.emit = lambda event, **data: events.append((event, data))
        with self.assertRaises(KeyboardInterrupt):
            bench.move_campaign(console, move_args=self.MOVE_ARGS, cleanup_stop="normal", timeout_s=3, address=1)
        self.assertFalse(console.synchronized)
        self.assertTrue(console.operations[102].accepted)
        self.assertEqual(len(self.port.writes), 2)
        self.assertEqual(events[-1][1]["cleanup"], "unknown")
        self.assertIn("framing", events[-1][1]["cleanup_error"])

    def test_move_corrupted_staging_trigger_completion_and_provenance_fail_without_replay(self):
        changes = [lambda t: t.update(configuration_generation=4),
            lambda t: t.update(effective_native=999), lambda t: t["requested"].update(numerator=999),
            lambda t: t.update(native_rpm=61), lambda t: t["prerequisites"].update(configured_ramp_verified=False),
            lambda t: t["prerequisites"].update(observed_us=1001), lambda t: t["prerequisites"].update(word_order=1),
            lambda t: t["staging_evidence"].update(tx_accepted=8), lambda t: t["staging_evidence"].update(response_confirmed=False),
            lambda t: t["trigger_evidence"].update(earliest_us=1200),
            lambda t: t["trigger_evidence"].update(raw_hex=t["staging_evidence"]["raw_hex"]),
            lambda t: t.update(running_observed=False), lambda t: t["activity_evidence"].update(earliest_us=2100),
            lambda t: t["activity_evidence"].update(raw_hex=t["last_observation"]["raw_hex"]),
            lambda t: t["last_observation"].update(raw_hex=t["activity_evidence"]["raw_hex"]),
            lambda t: t["last_observation"].update(earliest_us=3300), lambda t: t.update(uncertain=True),
            lambda t: t.update(command_id=99), lambda t: t.update(operation_id=99)]
        for change in changes:
            with self.subTest(change=change):
                console = self.session(MoveSerial(change))
                with self.assertRaises(bench.BenchError): console.command("move-relative", address=1, move_args=self.MOVE_ARGS)
                self.assertEqual(len(self.port.writes), 2)
                self.assertFalse(console.synchronized)

    def test_move_activity_requires_fault_free_correlated_observation(self):
        def frame(entry, alarm, motion):
            raw = bytes((1, 3, 4, alarm >> 8, alarm & 255, motion >> 8, motion & 255))
            entry["raw_hex"] = (raw + bench.wire_crc(raw).to_bytes(2, "little")).hex()
        for alarm, motion in ((1, 4), (0, 12), (0, 20), (0, 36), (0, 68)):
            item = move_terminal(2); frame(item["activity_evidence"], alarm, motion)
            with self.subTest(alarm=alarm, motion=motion):
                with self.assertRaises(bench.BenchError): bench.Console._check_move(item, 1, self.MOVE_ARGS)
        future = move_terminal(2); future["activity_evidence"]["step"] = 64
        with self.assertRaises(bench.BenchError): bench.Console._check_move(future, 1, self.MOVE_ARGS)
        missing = move_terminal(2)
        missing.update(ok=False, state="failed", outcome="cancelled", status="ILLEGAL_VALUE", detail=18,
            completion="not_observed", uncertain=True, observation_known=False, raw_alarm=None, raw_motion=None, polls=1)
        missing["last_observation"] = copy.deepcopy(missing["failure_evidence"])
        missing["failure_evidence"].update(step=3, event=2, delivered_us=4300, status="ILLEGAL_VALUE", detail=18)
        with self.assertRaises(bench.BenchError): bench.Console._check_move(missing, 1, self.MOVE_ARGS)
        # A bounded operation can exhaust its single poll on the first RUNNING
        # report. Activity and last observation then retain exactly one event.
        same = move_terminal(2)
        same.update(ok=False, state="failed", outcome="observation_limit", status="ILLEGAL_VALUE", detail=21,
            completion="not_observed", uncertain=True, raw_motion=4, polls=1, serviced_us=3300)
        same["last_observation"] = copy.deepcopy(same["activity_evidence"])
        same["failure_evidence"] = copy.deepcopy(same["activity_evidence"])
        bench.Console._check_move(same, 1, self.MOVE_ARGS)
        changed = copy.deepcopy(same); changed["activity_evidence"]["earliest_us"] -= 1
        with self.assertRaises(bench.BenchError): bench.Console._check_move(changed, 1, self.MOVE_ARGS)
        # A local cancellation may share the latest RUNNING delivery timestamp.
        cancelled = move_terminal(2)
        frame(cancelled["last_observation"], 0, 4)
        cancelled.update(ok=False, state="failed", outcome="cancelled", status="ILLEGAL_VALUE", detail=18,
            completion="not_observed", uncertain=True, raw_motion=4)
        cancelled["failure_evidence"].update(step=4, event=2, delivered_us=4300, status="ILLEGAL_VALUE", detail=18)
        bench.Console._check_move(cancelled, 1, self.MOVE_ARGS)

    def test_move_staging_timeout_retains_uncertainty_and_never_starts_or_replays(self):
        def timeout(t):
            t.update(ok=False, state="failed", outcome="transport_error", status="ILLEGAL_VALUE", detail=17,
                setup_execution="unknown", execution="not_transmitted", completion="not_observed", staging_applied=False,
                uncertain=True, running_observed=False, observation_known=False, raw_alarm=None, raw_motion=None, polls=0, serviced_us=1500)
            empty = t["failure_evidence"]
            t["trigger_evidence"] = copy.deepcopy(empty)
            t["activity_evidence"] = copy.deepcopy(empty)
            t["last_observation"] = copy.deepcopy(empty)
            t["staging_evidence"] = dict(empty, event=1, tx_accepted=5, execution_unknown=True,
                delivered_us=1500, status="ILLEGAL_VALUE", detail=17)
            t["failure_evidence"] = copy.deepcopy(t["staging_evidence"])
        console = self.session(MoveSerial(timeout))
        result = console.command("move-relative", address=1, move_args=self.MOVE_ARGS)
        self.assertFalse(result["ok"])
        self.assertTrue(result["uncertain"])
        self.assertEqual(len(self.port.writes), 3)
        self.assertTrue(console.synchronized)

    def test_move_arguments_are_bounded_before_transmission(self):
        console = self.session()
        before = len(self.port.writes)
        for arguments in (None, (), ("1", "steps", "native", "60", "default"),
            ("1", "steps", "unknown", "60", "configured"), ("1 2", "steps", "native", "60", "configured"),
            ("1" * 128, "steps", "native", "60", "configured")):
            with self.subTest(arguments=arguments):
                with self.assertRaises(ValueError): console.begin("move-relative", address=1, move_args=arguments)
                self.assertEqual(len(self.port.writes), before)
                self.assertTrue(console.synchronized)

    def test_move_campaign_one_attempt_stop_cleanup_and_local_release(self):
        console = self.session(MoveSerial())
        events = []; console.emit = lambda event, **data: events.append((event, data))
        bench.move_campaign(console, move_args=self.MOVE_ARGS, cleanup_stop="normal", timeout_s=3, address=1)
        commands = [line.decode().split()[1] for line in self.port.writes]
        self.assertEqual(commands.count("move"), 1)
        self.assertEqual(commands.count("stop"), 1)
        self.assertEqual(commands.count("read"), 1)
        self.assertNotIn("motor-release", commands)
        self.assertNotIn("recover", commands)
        self.assertFalse(console.operations)
        summary = events[-1][1]
        self.assertEqual(summary["cleanup"], "drive_reported_standstill")
        self.assertEqual(summary["physical_observation"], "not_supplied")
        self.assertTrue(summary["ok"])

    def test_move_campaign_rejection_sends_no_cleanup_motor_command(self):
        def rejected(i, command, args):
            if command == "move": return encoded(reply(i, "move-relative", ok=False, result="timing_unqualified"))
            return Serial.normal(i, command, args)
        console = self.session(rejected)
        events = []; console.emit = lambda event, **data: events.append((event, data))
        with self.assertRaises(bench.BenchError):
            bench.move_campaign(console, move_args=self.MOVE_ARGS, cleanup_stop="fast", timeout_s=3, address=1)
        self.assertEqual(len(self.port.writes), 2)
        self.assertEqual(events[-1][1]["cleanup"], "not_required")
        self.assertFalse(events[-1][1]["ok"])

    def refused_cleanup_session(self, refusals, recover_ok=True):
        fixture = MoveSerial()
        def handler(request_id, command, args):
            if command == "stop" and refusals:
                return encoded(reply(request_id, "stop", ok=False, result=refusals.pop(0), address=1))
            if command == "recover" and not recover_ok:
                return encoded(reply(request_id, "recover", ok=False, result="results_full"))
            return fixture(request_id, command, args)
        console = self.session(handler)
        events = []; console.emit = lambda event, **data: events.append((event, data))
        return console, events

    def test_move_cleanup_refused_stop_does_one_recover_and_one_fresh_stop(self):
        console, events = self.refused_cleanup_session(["busy"])
        bench.move_campaign(console, move_args=self.MOVE_ARGS, cleanup_stop="fast", timeout_s=3, address=1)
        commands = [line.decode().split()[1] for line in self.port.writes]
        self.assertEqual(commands.count("move"), 1)  # The original is never replayed.
        self.assertEqual(commands.count("stop"), 2)
        self.assertEqual(commands.count("recover"), 1)
        self.assertLess(commands.index("recover"), len(commands) - 1 - commands[::-1].index("stop"))
        summary = events[-1][1]
        attempts = summary["cleanup_attempts"]
        self.assertEqual([item.get("result") for item in attempts[:1]], ["busy"])
        self.assertEqual(attempts[1]["type"], "recovery")
        self.assertEqual(attempts[2]["type"], "action")
        self.assertIs(summary["stop_result"], attempts[2])
        self.assertEqual(summary["cleanup"], "drive_reported_standstill")
        self.assertTrue(summary["ok"])

    def test_move_cleanup_second_refusal_ends_without_a_third_stop(self):
        console, events = self.refused_cleanup_session(["busy", "busy", "busy"])
        with self.assertRaises(bench.BenchError):
            bench.move_campaign(console, move_args=self.MOVE_ARGS, cleanup_stop="fast", timeout_s=3, address=1)
        commands = [line.decode().split()[1] for line in self.port.writes]
        self.assertEqual((commands.count("move"), commands.count("stop"), commands.count("recover")), (1, 2, 1))
        summary = events[-1][1]
        self.assertEqual(len(summary["cleanup_attempts"]), 3)
        self.assertEqual(summary["cleanup"], "unknown")
        self.assertFalse(summary["ok"])

    def test_move_cleanup_refused_recover_sends_no_fresh_stop(self):
        console, events = self.refused_cleanup_session(["busy"], recover_ok=False)
        with self.assertRaises(bench.BenchError):
            bench.move_campaign(console, move_args=self.MOVE_ARGS, cleanup_stop="normal", timeout_s=3, address=1)
        commands = [line.decode().split()[1] for line in self.port.writes]
        self.assertEqual((commands.count("stop"), commands.count("recover")), (1, 1))
        self.assertEqual(len(events[-1][1]["cleanup_attempts"]), 2)
        self.assertEqual(events[-1][1]["cleanup"], "unknown")

    def test_move_cleanup_accepted_failed_stop_is_never_resent(self):
        fixture = MoveSerial()
        def handler(request_id, command, args):
            if command == "stop":
                terminal = action_terminal(request_id, "stop", args[0])
                terminal.update(ok=False, state="failed", outcome="transport_error", execution="unknown", completion="not_observed", status="ILLEGAL_VALUE")
                fixture.retained[request_id + 100] = terminal
                return encoded(reply(request_id, "stop", result="accepted", operation_id=request_id + 100, address=1)) + encoded(terminal)
            return fixture(request_id, command, args)
        console = self.session(handler)
        events = []; console.emit = lambda event, **data: events.append((event, data))
        with self.assertRaises(bench.BenchError):
            bench.move_campaign(console, move_args=self.MOVE_ARGS, cleanup_stop="fast", timeout_s=3, address=1)
        commands = [line.decode().split()[1] for line in self.port.writes]
        self.assertEqual((commands.count("stop"), commands.count("recover")), (1, 0))

    def test_legacy_recovery_replacement_and_two_stop_limit(self):
        console = self.session(MoveSerial())
        first = console.begin("recover"); console.wait(first)
        second = console.begin("recover"); console.wait(second)  # Firmware released the first.
        self.assertTrue(first.released)
        normal = console.begin("stop", address=1, stop_policy="normal"); console.wait(normal)
        fast = console.begin("stop", address=1, stop_policy="fast"); console.wait(fast)
        self.assertEqual(len(console.operations), 3)
        with self.assertRaisesRegex(bench.BenchError, "quota"):
            console.begin("stop", address=1, stop_policy="fast")

    def test_stop_replacement_keeps_original_terminal_and_run_log(self):
        fixture = StopRetentionSerial([dict(replaced_operation_id=old, stop_escalation=False)
                                       for old in (0, 102, 103, 104)])
        console = self.session(fixture, fragment=1)
        handles = []
        evidence = []
        for _ in range(4):
            handle = console.begin("stop", address=1, stop_policy="normal")
            evidence.append(copy.deepcopy(console.wait(handle)))
            handles.append(handle)
        self.assertEqual(list(console.operations), [105])
        self.assertEqual([h.released for h in handles], [True, True, True, False])
        self.assertEqual([h.terminal for h in handles], evidence)
        retired = [e for e in self.events if e["event"] == "result_replaced"]
        self.assertEqual([(e["operation_id"], e["replacement_operation_id"]) for e in retired],
                         [(102, 103), (103, 104), (104, 105)])
        terminals = [e["response"] for e in self.events if e["event"] == "reply" and e["response"]["type"] == "action"]
        self.assertEqual(terminals, evidence)
        self.assertEqual(len(self.port.writes), 5)  # No release, recovery or write replay.
        self.assertEqual(console.command("result", operation_id=105),
                         dict(evidence[-1], type="reply", id=6, command="result"))

    def test_stop_reserved_pools_and_group_slots_leave_control_capacity(self):
        fixture = StopRetentionSerial([dict(replaced_operation_id=0, stop_escalation=e)
                                       for e in (False, False, True, True)], deliver=False)
        def handler(i, command, args):
            if command == "enable":
                return encoded(reply(i, command, result="accepted", operation_id=i + 100, address=1))
            if command == "group":
                return encoded(reply(i, "group-stop", result="accepted", operation_id=i + 100, address=0))
            if command == "recover":
                return encoded(reply(i, command, result="accepted", operation_id=i + 100))
            if command == "result":
                original = fixture.retained[int(args[0])]
                return encoded(reply(i, command, result="pending", operation_id=original["operation_id"],
                    command_id=original["command_id"], action_kind="stop", stop_policy=original["stop_policy"],
                    recovery=False, capture_read=False, replaced_operation_id=original["replaced_operation_id"],
                    stop_escalation=original["stop_escalation"]))
            return fixture(i, command, args)
        console = self.session(handler, fragment=7)
        for _ in range(8):
            console.begin("enable", address=1)
        console.begin("recover")
        stops = [console.begin("stop", address=address, stop_policy=policy)
                 for address, policy in ((1, "normal"), (2, "normal"), (1, "fast"), (2, "fast"))]
        groups = [console.begin("group-stop", host_args=(policy,)) for policy in ("normal", "fast")]
        self.assertEqual(len(console.operations), 15)
        self.assertEqual(len(console.pending), 15)
        self.assertTrue(console.command("status")["ok"])
        self.assertEqual(console.command("result", operation_id=stops[0].operation_id)["result"], "pending")
        self.assertEqual(len(console.operations), 15)
        self.assertTrue(all(console.operations[h.operation_id] is h for h in groups + stops))
        self.assertTrue(all(h.terminal is None for h in groups + stops))

    def test_stop_replacement_preserves_failed_evidence_and_other_stop(self):
        fixture = StopRetentionSerial([dict(replaced_operation_id=old, stop_escalation=False) for old in (0, 0, 102)])
        def lost_ack(t):
            if t["command_id"] > 3: return
            empty = copy.deepcopy(t["failure_evidence"])
            t.update(ok=False, state="failed", outcome="transport_error", execution="unknown",
                     completion="not_observed", observation_known=False, raw_alarm=None, raw_motion=None,
                     polls=0, last_observation=empty, serviced_us=1250)
            t["write_evidence"].update(event=1, raw_hex="", received_length=0, qualified=False,
                response_confirmed=False, execution_unknown=True, earliest_us=0, latest_us=0,
                status="ILLEGAL_VALUE", detail=12)
            t["failure_evidence"] = copy.deepcopy(t["write_evidence"])
        fixture.mutate = lost_ack
        console = self.session(fixture)
        first = console.begin("stop", address=1, stop_policy="normal"); console.wait(first)
        second = console.begin("stop", address=2, stop_policy="normal"); console.wait(second)
        saved = copy.deepcopy(first.terminal)
        replacement = console.begin("stop", address=2, stop_policy="fast"); console.wait(replacement)
        self.assertEqual(list(console.operations), [second.operation_id, replacement.operation_id])
        self.assertTrue(first.released)
        self.assertFalse(second.released)
        self.assertEqual(first.terminal, saved)
        self.assertEqual(first.terminal["execution"], "unknown")
        self.assertTrue(first.terminal["failure_evidence"]["execution_unknown"])
        self.assertEqual(len(self.port.writes), 4)

    def test_stop_reserve_recycling_keeps_pending_normal_and_group_stops(self):
        fixture = StopRetentionSerial([dict(replaced_operation_id=old, stop_escalation=reserve)
                                       for old, reserve in ((0, False), (0, False), (0, True), (104, True))], deliver=False)
        def handler(i, command, args):
            if command == "group":
                return encoded(reply(i, "group-stop", result="accepted", operation_id=i + 100, address=0))
            return fixture(i, command, args)
        console = self.session(handler, fragment=1)
        normal1 = console.begin("stop", address=1, stop_policy="normal")
        normal2 = console.begin("stop", address=2, stop_policy="normal")
        fast1 = console.begin("stop", address=1, stop_policy="fast")
        group = console.begin("group-stop", host_args=("fast",))
        self.port.input.extend(encoded(fixture.retained[fast1.operation_id]))
        saved = copy.deepcopy(console.wait(fast1))
        fast2 = console.begin("stop", address=2, stop_policy="fast")
        self.assertEqual(fast2.stop_retention, (fast1.operation_id, True))
        self.assertEqual(list(console.operations), [normal1.operation_id, normal2.operation_id, group.operation_id, fast2.operation_id])
        self.assertTrue(fast1.released)
        self.assertEqual(fast1.terminal, saved)
        self.assertTrue(all(h.terminal is None for h in (normal1, normal2, group, fast2)))
        self.port.input.extend(encoded(fixture.retained[fast2.operation_id]))
        self.assertTrue(console.wait(fast2)["ok"])

    def test_stop_metadata_never_belongs_to_other_operations(self):
        for route in ("accepted", "terminal", "group"):
            with self.subTest(route=route):
                fixture = ActionSerial()
                def handler(i, command, args):
                    if route == "group" and command == "group":
                        return encoded(reply(i, "group-stop", result="accepted", operation_id=i + 100,
                            address=0, replaced_operation_id=0, stop_escalation=False))
                    output = fixture(i, command, args)
                    if command == "enable":
                        records = [json.loads(line) for line in output.splitlines()]
                        records[route == "terminal"].update(replaced_operation_id=0, stop_escalation=False)
                        return b"".join(encoded(item) for item in records)
                    return output
                console = self.session(handler)
                with self.assertRaisesRegex(bench.BenchError, "another operation kind"):
                    console.begin("group-stop", host_args=("normal",)) if route == "group" else console.command("enable")

    def test_stop_legacy_explicit_release_allows_another_stop(self):
        console = self.session(ActionSerial())
        first = console.begin("stop", stop_policy="normal"); console.wait(first)
        second = console.begin("stop", stop_policy="fast"); console.wait(second)
        console.command("release", operation_id=first.operation_id)
        third = console.begin("stop", stop_policy="fast"); console.wait(third)
        self.assertEqual(list(console.operations), [second.operation_id, third.operation_id])
        self.assertTrue(first.released)
        self.assertIsNone(third.stop_retention)

    def test_stop_metadata_rejected_before_retained_results_change(self):
        changes = [dict(replaced_operation_id=999, stop_escalation=False),
                   dict(replaced_operation_id=103, stop_escalation=False),
                   dict(replaced_operation_id=102, stop_escalation=True),
                   dict(replaced_operation_id=0), dict(stop_escalation=False),
                   dict(replaced_operation_id=True, stop_escalation=False),
                   dict(replaced_operation_id=-1, stop_escalation=False),
                   dict(replaced_operation_id=0x100000000, stop_escalation=False),
                   dict(replaced_operation_id=0, stop_escalation=1)]
        for bad in changes:
            with self.subTest(metadata=bad):
                console = self.session(StopRetentionSerial([dict(replaced_operation_id=0, stop_escalation=False), bad]))
                first = console.begin("stop", stop_policy="normal"); console.wait(first)
                saved = copy.deepcopy(first.terminal)
                with self.assertRaises(bench.BenchError):
                    console.begin("stop", stop_policy="fast")
                self.assertEqual(list(console.operations), [first.operation_id])
                self.assertEqual(first.terminal, saved)
                self.assertFalse(first.released)
                self.assertEqual(len(self.port.writes), 3)

    def test_stop_replacement_cannot_retire_pending_or_other_kinds(self):
        for kind in ("stop", "enable", "recover", "group-stop"):
            with self.subTest(kind=kind):
                fixture = StopRetentionSerial([dict(replaced_operation_id=old, stop_escalation=False)
                                               for old in ((0, 102) if kind == "stop" else (102,))], deliver=False)
                def handler(i, command, args):
                    if command == "group":
                        return encoded(reply(i, "group-stop", result="accepted", operation_id=i + 100, address=0))
                    return fixture(i, command, args)
                console = self.session(handler)
                first = console.begin(kind, **({"stop_policy": "normal"} if kind == "stop" else
                    {"host_args": ("normal",)} if kind == "group-stop" else {}))
                if kind not in ("stop", "group-stop"):
                    console.wait(first)
                with self.assertRaisesRegex(bench.BenchError, "unknown, pending or non-stop"):
                    console.begin("stop", stop_policy="fast")
                self.assertEqual(list(console.operations), [first.operation_id])
                self.assertFalse(first.released)

    def test_stop_escalation_requires_normal_and_distinct_pending_address(self):
        for scenario in ("no_normal", "wrong_address", "normal_in_reserve", "duplicate", "third_primary", "third_reserve"):
            with self.subTest(scenario=scenario):
                plan = []
                requests = []
                if scenario != "no_normal":
                    plan.append(False); requests.append((1, "normal"))
                if scenario in ("duplicate", "third_primary", "third_reserve"):
                    plan.append(False); requests.append((2, "normal"))
                if scenario in ("duplicate", "third_reserve"):
                    plan.append(True); requests.append((1, "fast"))
                if scenario == "third_reserve":
                    plan.append(True); requests.append((2, "fast"))
                plan.append(scenario != "third_primary")
                fixture = StopRetentionSerial([dict(replaced_operation_id=0, stop_escalation=e) for e in plan], deliver=False)
                console = self.session(fixture)
                for address, policy in requests:
                    console.begin("stop", address=address, stop_policy=policy)
                saved = dict(console.operations)
                with self.assertRaises(bench.BenchError):
                    console.begin("stop", address=2 if scenario == "wrong_address" else 1,
                                  stop_policy="normal" if scenario == "normal_in_reserve" else "fast")
                self.assertEqual(console.operations, saved)

    def test_stop_retention_metadata_is_immutable_in_pending_and_terminal_results(self):
        for route in ("live", "pending", "retained"):
            for change in (lambda item: item.update(replaced_operation_id=999),
                           lambda item: item.update(stop_escalation=True),
                           lambda item: item.pop("stop_escalation"),
                           lambda item: (item.pop("stop_escalation"), item.pop("replaced_operation_id"))):
                with self.subTest(route=route, change=change):
                    fixture = StopRetentionSerial([dict(replaced_operation_id=0, stop_escalation=False)], deliver=False)
                    console = self.session(fixture)
                    first = console.begin("stop", stop_policy="fast")
                    terminal = fixture.retained[first.operation_id]
                    if route == "retained":
                        self.port.input.extend(encoded(terminal)); console.wait(first)
                    damaged = copy.deepcopy(terminal)
                    if route == "pending":
                        damaged = reply(3, "result", result="pending", operation_id=first.operation_id,
                            command_id=first.id, action_kind="stop", stop_policy="fast", recovery=False,
                            replaced_operation_id=0, stop_escalation=False)
                    change(damaged)
                    saved = copy.deepcopy(first.terminal)
                    with self.assertRaises(bench.BenchError):
                        if route == "live":
                            self.port.input.extend(encoded(damaged)); console.wait(first)
                        else:
                            self.port.handler = lambda i, command, args: encoded(dict(damaged, type="reply", id=i, command="result"))
                            console.command("result", operation_id=first.operation_id)
                    self.assertEqual(first.terminal, saved)
                    self.assertFalse(first.released)

    def test_release_after_stop_requires_explicit_facts_and_exact_id(self):
        console = self.session(ActionSerial())
        facts = dict(mechanics_permit_release=True, triggers_inhibited=True)
        for stop_id in (0, -1, 0x100000000, True, "42"):
            with self.assertRaises(ValueError): console.release_after_stop(stop_id, **facts)
        with self.assertRaises(TypeError): console.release_after_stop(42)
        for name in facts:
            with self.assertRaises(ValueError): console.release_after_stop(42, **dict(facts, **{name: False}))
            with self.assertRaises(ValueError): console.release_after_stop(42, **dict(facts, **{name: 1}))
        for tokens in (("after-stop", "0", "mechanics-permit-release", "triggers-inhibited"),
                       ("after-stop", "42", "mechanics-permit-release"),
                       ("after-stop", "42", "triggers-inhibited", "mechanics-permit-release")):
            with self.assertRaises(ValueError): console.begin("motor-release", host_args=tokens)
        with self.assertRaises(ValueError):
            console.begin("motor-release", address=1, host_args=("after-stop", "42", "mechanics-permit-release", "triggers-inhibited"))
        self.assertEqual(len(self.port.writes), 1)
        result = console.release_after_stop(42, **facts)
        self.assertTrue(result["ok"])
        self.assertEqual(self.port.writes[1], b"@2 motor-release after-stop 42 mechanics-permit-release triggers-inhibited\n")
        self.assertEqual(self.port.writes[2], b"@3 release 102\n")
        self.assertFalse(console.operations)
        result = console.command("motor-release", address=1)
        self.assertTrue(result["ok"])
        self.assertEqual(self.port.writes[3], b"@4 motor-release 1\n")

    def test_release_after_stop_cli_requires_both_fact_flags(self):
        prefix = ["--port", "fake", "--log", "fake.jsonl", "motor-release"]
        flags = ["--after-stop", "42", "--mechanics-permit-release", "--triggers-inhibited"]
        args = bench.arguments(prefix + flags)
        self.assertEqual(args.after_stop, 42)
        self.assertTrue(args.mechanics_permit_release and args.triggers_inhibited)
        self.assertIsNone(bench.arguments(prefix).after_stop)
        for bad in (flags[:-1], flags[2:], ["--after-stop", "0", *flags[2:]], ["--after-stop", "4294967296", *flags[2:]]):
            with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit): bench.arguments(prefix + bad)

    def test_release_after_stop_refusal_has_no_admitted_target(self):
        for disposition in ("invalid", "busy", "unavailable", "timing_unqualified"):
            with self.subTest(disposition=disposition):
                def handler(i, command, args):
                    if command == "motor-release":
                        return encoded(reply(i, command, ok=False, result=disposition, address=0, operation_id=0))
                    return Serial.normal(i, command, args)
                console = self.session(handler)
                result = console.release_after_stop(42, mechanics_permit_release=True, triggers_inhibited=True)
                self.assertFalse(result["ok"])
                self.assertEqual(result["result"], disposition)
                self.assertTrue(console.synchronized)
                self.assertFalse(console.operations)
                self.assertEqual(len(self.port.writes), 2)  # No recovery, release, retry or cleanup.
                self.assertTrue(console.command("status")["ok"])
        for qualified, changes in ((False, {}), (True, dict(address=True)),
                                   (True, dict(address=-1)), (True, dict(operation_id=42))):
            with self.subTest(qualified=qualified, changes=changes):
                def handler(i, command, args):
                    if command == "motor-release":
                        return encoded(dict(reply(i, command, ok=False, result="invalid", address=0, operation_id=0), **changes))
                    return Serial.normal(i, command, args)
                console = self.session(handler)
                with self.assertRaises(bench.BenchError):
                    if qualified:
                        console.release_after_stop(42, mechanics_permit_release=True, triggers_inhibited=True)
                    else:
                        console.command("motor-release", address=1)

    def test_move_campaign_poisoned_reply_retains_unknown_cleanup(self):
        console = self.session(MoveSerial(lambda t: t.update(running_observed=False)))
        events = []; console.emit = lambda event, **data: events.append((event, data))
        with self.assertRaises(bench.BenchError):
            bench.move_campaign(console, move_args=self.MOVE_ARGS, cleanup_stop="normal", timeout_s=3, address=1)
        self.assertEqual(len(self.port.writes), 2)
        self.assertEqual(events[-1][1]["cleanup"], "unknown")
        self.assertIn("framing", events[-1][1]["cleanup_error"])
        self.assertFalse(events[-1][1]["ok"])

    def test_debug_commands_and_nonconsuming_interleaved_frames(self):
        mode="off"
        def handler(request_id, command, args):
            nonlocal mode
            if command=="debug":
                if args: mode=args[0]
                return encoded(reply(request_id,"debug",mode=mode,observed=2,emitted=2,dropped=0,cursor=2,
                    overwritten=0,capture_dropped=0,retained=2,capacity=16))
            normal=Serial.normal(request_id,command,args)
            if command=="probe":
                accepted,terminal=normal.splitlines(keepends=True)
                return accepted+encoded(traffic_record())+encoded(traffic_record(2,"RX"))+terminal
            return normal
        console=self.session(handler,fragment=17)
        self.assertEqual(console.command("debug",host_args=("decoded",))["mode"],"decoded")
        result=console.command("probe",address=1)
        self.assertTrue(result["ok"])
        self.assertEqual(len([e for e in self.events if e["event"]=="traffic"]),2)
        self.assertFalse(console.operations)
        self.assertEqual(console.command("debug",host_args=())["mode"],"decoded")
        self.assertEqual(console.command("debug",host_args=("off",))["mode"],"off")
        before=len(self.port.writes)
        for args in (("invalid",),("raw","off"),["raw"],("decoded\n",)):
            with self.assertRaises(ValueError): console.command("debug",host_args=args)
        self.assertEqual(len(self.port.writes),before)

    def test_debug_cached_snapshot_and_independent_loss_counters(self):
        good = reply(2,"debug",mode="raw",observed=3,emitted=2,dropped=1,missed=4,skipped=5,cursor=12,
                     overwritten=4,capture_dropped=0,retained=3,capacity=16)
        for mutate in (lambda x:x.update(missed=3), lambda x:x.update(dropped=2),
                lambda x:x.update(skipped=-1), lambda x:x.pop("owner"),
                lambda x:x["owner"].update(busy=1), lambda x:x["owner"].update(phase="running"),
                lambda x:x["capture"].update(faults=-1), lambda x:x["capture"].update(mode="unknown"),
                lambda x:x["memory"].update(valid=1), lambda x:x["memory"].update(internal_free=-1)):
            bad=copy.deepcopy(good); mutate(bad)
            def handler(i,cmd,args):
                if cmd=="debug": return encoded(dict(bad,id=i))
                return Serial.normal(i,cmd,args)
            console=self.session(handler)
            with self.assertRaises(bench.BenchError): console.command("debug",host_args=("raw",))
        def valid(i,cmd,args):
            return encoded(dict(good,id=i)) if cmd=="debug" else Serial.normal(i,cmd,args)
        console=self.session(valid)
        self.assertEqual(console.command("debug",host_args=("raw",))["missed"],4)

    def test_debug_session_uses_regular_path_and_restores_previous_mode(self):
        mode="raw"
        def handler(i,cmd,args):
            nonlocal mode
            if cmd=="debug":
                if args: mode=args[0]
                return encoded(reply(i,cmd,mode=mode,observed=0,emitted=0,dropped=0,cursor=0,
                                     overwritten=0,capture_dropped=0,retained=0,capacity=16))
            return Serial.normal(i,cmd,args)
        console=self.session(handler)
        with bench.debug_session(console,"decoded",.1) as evidence:
            result=console.command("probe",address=1)
            self.assertTrue(result["ok"])
        self.assertEqual(mode,"raw")
        self.assertEqual(evidence["cleanup"],"restored")
        commands=[line.decode().split()[1:] for line in self.port.writes]
        self.assertEqual(commands,[['version'],['debug'],['debug','decoded'],['probe','1'],['release','104'],['debug'],['debug','raw']])
        before=len(self.port.writes)
        with bench.debug_session(console,None,.1): pass
        self.assertEqual(len(self.port.writes),before)

    def test_debug_session_preserves_operation_error_if_display_cleanup_fails(self):
        mode="off"; queries=0
        def handler(i,cmd,args):
            nonlocal mode,queries
            if cmd!="debug": return Serial.normal(i,cmd,args)
            queries+=1
            if queries>2: return encoded(reply(i,cmd,ok=False,result="unavailable"))
            if args: mode=args[0]
            return encoded(reply(i,cmd,mode=mode,observed=0,emitted=0,dropped=0,cursor=0,
                                 overwritten=0,capture_dropped=0,retained=0,capacity=16))
        console=self.session(handler)
        with self.assertRaisesRegex(bench.BenchError,"original operation failure"):
            with bench.debug_session(console,"decoded",.1) as evidence:
                raise bench.BenchError("original operation failure")
        self.assertEqual(evidence["cleanup"],"failed")
        self.assertIn("debug selection",evidence["cleanup_error"])
        self.assertFalse(any(b"probe" in line for line in self.port.writes))

    def test_debug_session_does_not_send_cleanup_into_untrusted_stream(self):
        def handler(i,cmd,args):
            if cmd!="debug": return Serial.normal(i,cmd,args)
            return encoded(reply(i,cmd,mode=args[0] if args else "off",observed=0,emitted=0,dropped=0,cursor=0,
                                 overwritten=0,capture_dropped=0,retained=0,capacity=16))
        console=self.session(handler)
        with bench.debug_session(console,"raw",.1) as evidence:
            console.synchronized=False
        self.assertEqual(evidence["cleanup"],"skipped_unsynchronized")
        self.assertEqual(len(self.port.writes),3)

    def test_debug_session_restores_after_synchronized_final_query_refusal(self):
        mode="off"; queries=0
        def handler(i,cmd,args):
            nonlocal mode,queries
            if cmd!="debug": return Serial.normal(i,cmd,args)
            queries+=1
            if queries==3: return encoded(reply(i,cmd,ok=False,result="unavailable"))
            if args: mode=args[0]
            return encoded(reply(i,cmd,mode=mode,observed=0,emitted=0,dropped=0,cursor=0,
                                 overwritten=0,capture_dropped=0,retained=0,capacity=16))
        console=self.session(handler)
        with self.assertRaisesRegex(bench.BenchError,"debug selection/query failed"):
            with bench.debug_session(console,"decoded",.1) as evidence:
                pass
        self.assertEqual(mode,"off")
        self.assertEqual(evidence["restored"]["mode"],"off")
        self.assertEqual(evidence["cleanup"],"failed")
        self.assertEqual([line.decode().split()[1:] for line in self.port.writes],
                         [['version'],['debug'],['debug','decoded'],['debug'],['debug','off']])

    def test_debug_session_evidence_failure_preserves_primary_or_first_cleanup_error(self):
        for failure in ("body", "query", "none"):
            queries=0
            def handler(i,cmd,args):
                nonlocal queries
                if cmd!="debug": return Serial.normal(i,cmd,args)
                queries+=1
                if failure=="query" and queries==3:
                    return encoded(reply(i,cmd,ok=False,result="unavailable"))
                return encoded(reply(i,cmd,mode=args[0] if args else "off",observed=0,emitted=0,dropped=0,cursor=0,
                                     overwritten=0,capture_dropped=0,retained=0,capacity=16))
            console=self.session(handler)
            def failing_sink(event,**fields):
                if event=="debug_session": raise OSError("evidence sink unavailable")
            console.emit=failing_sink
            expected="primary operation" if failure=="body" else "debug selection/query" if failure=="query" else "evidence sink"
            with self.subTest(failure=failure), self.assertRaisesRegex((bench.BenchError,OSError),expected):
                with bench.debug_session(console,"raw",.1) as evidence:
                    if failure=="body": raise bench.BenchError("primary operation")
            self.assertEqual(evidence["evidence_error"],"evidence sink unavailable")
            self.assertEqual(evidence["restored"]["mode"],"off")
            self.assertEqual(len(self.port.writes),5)

    def test_debug_cli_selection_is_optional_and_no_old_alias(self):
        prefix=["--port","fake","--log","unused.jsonl"]
        self.assertIsNone(bench.arguments(prefix+["probe"]).debug)
        self.assertEqual(bench.arguments(prefix+["--debug","decoded","probe"]).debug,"decoded")
        self.assertEqual(bench.arguments(prefix+["debug","raw"]).host_args,("raw",))
        with redirect_stderr(io.StringIO()):
            with self.assertRaises(SystemExit): bench.arguments(prefix+["--debug","raw","debug","off"])
            with self.assertRaises(SystemExit): bench.arguments(prefix+["sniff","raw"])
        console=self.session()
        with self.assertRaises(ValueError): console.command("sniff",host_args=("raw",))

    def test_debug_invalid_translation_cannot_publish_invented_values(self):
        good=traffic_record(2,"RX")
        for mutate in (lambda x:x.update(raw_hex=x["raw_hex"][:-4]+"0000"),
                lambda x:x.update(expected_request_hex=""),lambda x:x.update(expected_request_sequence=2),
                lambda x:x.update(complete=False),lambda x:x.update(length=8),
                lambda x:x.update(sequence=0),lambda x:x.update(id=1),
                lambda x:x.update(mode="off"),lambda x:x.update(decode_detail=1),
                lambda x:x["decoded"].update(words=[99]),lambda x:x["decoded"].update(register_start=1),
                lambda x:x["decoded"].update(function_name="write_register")):
            console=self.session(); bad=copy.deepcopy(good); mutate(bad)
            with self.subTest(mutation=mutate):
                with self.assertRaises(bench.BenchError): console._dispatch(bad)
        console=self.session()
        bad=copy.deepcopy(good); bad.update(raw_hex=bad["raw_hex"][:-4]+"0000",decode_status="CRC_ERROR",decoded=None,frame_error=7)
        console._dispatch(bad)
        self.assertEqual(self.events[-1]["response"]["raw_hex"],bad["raw_hex"])
        with self.assertRaises(bench.BenchError): console._dispatch(bad)

    def test_interleaved_replies_do_not_exhaust_another_command_budget(self):
        retained = []
        def handler(i, cmd, args):
            normal = Serial.normal(i, cmd, args)
            if cmd == "probe":
                accepted, terminal = normal.splitlines(keepends=True)
                retained.append(terminal)
                return accepted
            if cmd == "status":
                item = json.loads(normal)
                item["padding"] = "x" * 4000
                return encoded(item)
            return normal
        console = self.session(handler)
        pending = console.begin("probe", address=1, timeout_s=10)
        initial = pending.input_bytes
        for _ in range(12):
            self.assertTrue(console.command("status")["ok"])
        self.assertEqual(pending.input_bytes, initial)
        self.port.input.extend(retained[0])
        self.assertTrue(console.wait(pending, release=True)["ok"])

    def test_debug_noise_budget_is_separate_from_command_response(self):
        def handler(request_id,command,args):
            normal=Serial.normal(request_id,command,args)
            if command!="probe": return normal
            accepted,terminal=normal.splitlines(keepends=True)
            records=[]
            for sequence in range(1,121):
                item=traffic_record(sequence,mode="raw")
                item.update(complete=False,length=256,raw_hex="ff"*256)
                records.append(encoded(item))
            self.assertGreater(sum(map(len,records)),bench.MAX_INPUT)
            return accepted+b"".join(records)+terminal
        console=self.session(handler)
        result=console.command("probe",address=1)
        self.assertTrue(result["ok"])
        self.assertEqual(len([e for e in self.events if e["event"]=="traffic"]),120)
        self.assertFalse(console.operations)

    def test_partial_traffic_line_is_completed_before_next_command(self):
        console=self.session()
        raw=encoded(traffic_record(mode="raw"))
        split=60
        console.buffer.extend(raw[:split])
        original_sleep=self.clock.sleep
        sent=False
        def sleep(delay):
            nonlocal sent
            original_sleep(delay)
            if not sent:
                self.port.input.extend(raw[split:]); sent=True
        console.sleep=sleep
        result=console.command("probe",address=1,timeout_s=.1)
        self.assertTrue(result["ok"] and console.synchronized)
        self.assertEqual(console.traffic_sequence,1)
        self.assertEqual(len([e for e in self.events if e["event"]=="traffic"]),1)

    def test_debug_counter_regression_rejected_across_mode_changes(self):
        def handler(request_id,command,args):
            if command!="debug": return Serial.normal(request_id,command,args)
            return encoded(reply(request_id,"debug",mode=args[0],observed=2 if args[0]=="raw" else 1,
                emitted=2 if args[0]=="raw" else 1,dropped=0,cursor=2 if args[0]=="raw" else 1,
                overwritten=0,capture_dropped=0,retained=2,capacity=16))
        console=self.session(handler)
        console.command("debug",host_args=("raw",))
        with self.assertRaises(bench.BenchError): console.command("debug",host_args=("off",))

    def test_motion_profile_commands_retain_snapshot_and_restore_proof(self):
        restored = False
        def handler(request_id, command, args):
            nonlocal restored
            if command != "motion-profile": return Serial.normal(request_id, command, args)
            if args[0] == "restore": restored = True
            return encoded(motion_profile_reply(request_id, args[0], restored, args[0] != "inspect"))
        console = self.session(handler)
        for action in ("read", "inspect", "restore", "inspect"):
            result = console.command("motion-profile", host_args=(action,))
            self.assertEqual(result["pending"], action != "inspect")
        self.assertTrue(result["restored"])
        self.assertEqual([line.decode().split()[1:] for line in self.port.writes][1:],
                         [["motion-profile", x] for x in ("read", "inspect", "restore", "inspect")])

    def test_motion_profile_rejects_false_success_and_malformed_evidence(self):
        mutations = [lambda x: x.update(request="read"), lambda x: x.update(tx_complete=False),
            lambda x: x.update(tx_accepted=7), lambda x: x.update(session_ok=1),
            lambda x: x.update(pending=True), lambda x: x.update(phase=2),
            lambda x: x.update(rx_hex=x["rx_hex"][:-4] + "0000"),
            lambda x: x.update(current=[0]*6), lambda x: x.update(restored=False),
            lambda x: x.update(write_tx_accepted=18), lambda x: x.update(write_tx_complete=False),
            lambda x: x.update(write_reply_hex=x["write_reply_hex"][:-4] + "0000"),
            lambda x: x.update(write_execution_unknown=True), lambda x: x.update(execution_unknown=True),
            lambda x: x.update(closure_latest_us=10001, delivered_us=10002),
            lambda x: x.update(write_closure_latest_us=10001, write_delivered_us=10002),
            lambda x: x.update(closure_earliest_us=1200),
            lambda x: x.update(binding_generation=2),
            lambda x: x.update(binding_generation=0, start_speed_relation_required=False,
                               start_speed_relation_valid=False, relation_qualified_us=0),
            lambda x: x.update(binding_generation=2, start_speed_relation_required=False,
                               start_speed_relation_valid=True, relation_qualified_us=300),
            lambda x: x.update(binding_generation=2, start_speed_relation_required=True,
                               start_speed_relation_valid=False, relation_qualified_us=300)]
        for mutate in mutations:
            def handler(request_id, command, args):
                if command != "motion-profile": return Serial.normal(request_id, command, args)
                item = motion_profile_reply(request_id, restored=True); mutate(item); return encoded(item)
            console = self.session(handler)
            with self.subTest(mutation=mutate):
                with self.assertRaises(bench.BenchError): console.command("motion-profile", host_args=("inspect",))
                self.assertFalse(console.synchronized)

    def test_motion_profile_restores_only_its_five_words(self):
        def with_payload(item):
            raw = bytes((1, 3, 12)) + b"".join(word.to_bytes(2, "big") for word in item["current"])
            item["rx_hex"] = (raw + bench.wire_crc(raw).to_bytes(2, "little")).hex()
            return item

        for stationary in (False, True):
            item = motion_profile_reply(0, restored=True, current_start=3000)
            if stationary:
                item.update(session_ok=False, restored=False, error="stationary_required", restore_unsettled=True)
            def handler(i, command, args):
                if command != "motion-profile": return Serial.normal(i, command, args)
                return encoded(dict(item, id=i))
            console = self.session(handler)
            result = console.command("motion-profile", host_args=("inspect",))
            self.assertEqual(result["original"][0], 30)
            self.assertEqual(result["current"][0], 3000)
            self.assertEqual(result["current"][1:], result["original"][1:])
            self.assertEqual(result["restored"], not stationary)
            # A valid FC03 payload still cannot settle a mismatching written word.
            item["current"][1] += 1
            with_payload(item)
            with self.assertRaises(bench.BenchError):
                console.command("motion-profile", host_args=("inspect",))

    def test_motion_profile_keeps_all_six_original_words_immutable(self):
        item = motion_profile_reply(0, restored=True, current_start=3000)
        def handler(i, command, args):
            if command != "motion-profile": return Serial.normal(i, command, args)
            return encoded(dict(item, id=i))
        console = self.session(handler)
        console.command("motion-profile", host_args=("inspect",))
        item["original"][0] = 31  # An excluded write word is still immutable snapshot history.
        with self.assertRaises(bench.BenchError):
            console.command("motion-profile", host_args=("inspect",))

    def test_motion_profile_unknown_restore_rejects_mismatching_written_readback(self):
        item = motion_profile_reply(0, restored=True, pending=True)
        item.update(pending=False, error="transaction", execution_unknown=True, restore_unsettled=True,
            tx_accepted=19, tx_complete=True, delivered_us=2000, write_tx_hex=item["tx_hex"],
            write_tx_accepted=19, write_tx_complete=True, write_delivered_us=2000, write_execution_unknown=True)
        original_write = copy.deepcopy(item)
        def handler(i, command, args):
            if command != "motion-profile": return Serial.normal(i, command, args)
            return encoded(dict(item, id=i))
        console = self.session(handler)
        console.command("motion-profile", host_args=("inspect",))
        item = motion_profile_reply(0, restored=True, current_start=3000)
        for key, value in original_write.items():
            if key.startswith("write_"): item[key] = copy.deepcopy(value)
        item.update(execution_unknown=True, restore_unsettled=False)
        item["current"][2] += 1
        raw = bytes((1, 3, 12)) + b"".join(word.to_bytes(2, "big") for word in item["current"])
        item["rx_hex"] = (raw + bench.wire_crc(raw).to_bytes(2, "little")).hex()
        with self.assertRaises(bench.BenchError):
            console.command("motion-profile", host_args=("inspect",))

    def test_motion_profile_grammar_rejects_before_transmission(self):
        console = self.session()
        before = len(self.port.writes)
        for tokens in (None, (), ("read", "1"), ("write",), ("restore\n",), ["read"]):
            with self.assertRaises(ValueError): console.command("motion-profile", host_args=tokens)
        self.assertEqual(before, len(self.port.writes))

    def test_motion_profile_unknown_restore_can_only_reconcile_with_read_only_evidence(self):
        attempt = motion_profile_reply(0, restored=True, pending=True)
        attempt.update(pending=False, error="transaction", execution_unknown=True, restore_unsettled=True,
            tx_accepted=19, tx_complete=True, delivered_us=2000, write_tx_hex=attempt["tx_hex"],
            write_tx_accepted=19, write_tx_complete=True, write_delivered_us=2000, write_execution_unknown=True)
        stage = 0
        def handler(i, command, args):
            nonlocal stage
            if command != "motion-profile": return Serial.normal(i, command, args)
            action = args[0]
            if stage == 0 or action in ("forget", "restore"):
                item = copy.deepcopy(attempt)
                if action in ("forget", "restore"): item.update(ok=False, result="busy")
                stage = 1
            else:
                item = motion_profile_reply(i, action, restored=True, current_start=3000)
                for key in attempt:
                    if key.startswith("write_"): item[key] = copy.deepcopy(attempt[key])
                item.update(deadline_us=20000, execution_unknown=True, restore_unsettled=stage < 4,
                    closure_earliest_us=6000, closure_latest_us=6200, delivered_us=6300, serial_generation=2)
                if stage >= 5:
                    item.update(phase=1, restored=False)
                if action == "read":
                    item.update(pending=True, session_ok=False, restored=False, rx_hex="", tx_accepted=0,
                        tx_complete=False, closure_qualified=False, closure_earliest_us=0,
                        closure_latest_us=0, delivered_us=0)
                elif stage == 2:
                    item.update(session_ok=False, restored=False, error="stationary_required")
                stage += 1
            item.update(id=i, request=action)
            return encoded(item)
        console = self.session(handler)
        original = console.command("motion-profile", host_args=("inspect",))
        for action in ("forget", "restore"):
            refused = console.command("motion-profile", host_args=(action,))
            self.assertFalse(refused["ok"])
            self.assertTrue(refused["restore_unsettled"])
            self.assertEqual(refused["write_tx_hex"], original["write_tx_hex"])
        first_read = console.command("motion-profile", host_args=("read",))
        self.assertEqual(first_read["phase"], 3)
        self.assertEqual(first_read["serial_generation"], 2)
        self.assertEqual(first_read["write_serial_generation"], 1)
        stationary = console.command("motion-profile", host_args=("inspect",))
        self.assertEqual(stationary["error"], "stationary_required")
        self.assertTrue(stationary["restore_unsettled"])
        console.command("motion-profile", host_args=("read",))
        settled = console.command("motion-profile", host_args=("inspect",))
        self.assertEqual(settled["original"][0], 30)
        self.assertEqual(settled["current"][0], 3000)
        self.assertTrue(settled["session_ok"])
        self.assertTrue(settled["restored"])
        self.assertFalse(settled["restore_unsettled"])
        self.assertTrue(settled["write_execution_unknown"])
        self.assertTrue(settled["execution_unknown"])
        self.assertEqual(settled["write_reply_hex"], "")
        self.assertEqual(settled["write_deadline_us"], 10000)
        self.assertEqual(settled["deadline_us"], 20000)
        refreshed = console.command("motion-profile", host_args=("read",))
        self.assertEqual(refreshed["phase"], 1)
        self.assertEqual(refreshed["write_tx_hex"], original["write_tx_hex"])
        refreshed = console.command("motion-profile", host_args=("inspect",))
        self.assertTrue(refreshed["session_ok"])
        self.assertFalse(refreshed["restored"])
        self.assertTrue(refreshed["write_execution_unknown"])
        self.assertTrue(refreshed["execution_unknown"])
        self.assertEqual([line.decode().split()[1:] for line in self.port.writes][1:],
            [["motion-profile", action] for action in ("inspect", "forget", "restore", "read", "inspect", "read", "inspect", "read", "inspect")])

    def test_motion_profile_retained_write_context_cannot_change_or_disappear(self):
        mutations = [dict(write_deadline_us=11000), dict(write_configuration_generation=4),
            dict(write_serial_generation=2), dict(write_binding_generation=10),
            dict(serial_generation=2),
            dict(write_tx_accepted=18, write_tx_complete=False), dict(write_delivered_us=1500),
            dict(write_execution_unknown=True, execution_unknown=True), dict(restore_unsettled=True, saved=False)]
        for fields in mutations:
            calls = 0
            def handler(i, command, args):
                nonlocal calls
                if command != "motion-profile": return Serial.normal(i, command, args)
                item = motion_profile_reply(i, restored=True)
                if calls: item.update(fields)
                calls += 1
                return encoded(item)
            console = self.session(handler)
            console.command("motion-profile", host_args=("inspect",))
            with self.subTest(fields=fields), self.assertRaises(bench.BenchError):
                console.command("motion-profile", host_args=("inspect",))
            self.assertFalse(console.synchronized)
            self.assertEqual(len(self.port.writes), 3)

    def test_motion_profile_new_read_resets_only_previous_read_uncertainty(self):
        def handler(i, command, args):
            if command != "motion-profile": return Serial.normal(i, command, args)
            item = motion_profile_reply(i, args[0], restored=True)
            item.update(phase=1, restored=False, deadline_us=20000)
            if args[0] == "inspect":
                item.update(session_ok=False, error="transaction", execution_unknown=True, rx_hex="",
                    closure_qualified=False, closure_earliest_us=0, closure_latest_us=0)
            else:
                item.update(pending=True, session_ok=False, tx_accepted=0, tx_complete=False, rx_hex="",
                    closure_qualified=False, closure_earliest_us=0, closure_latest_us=0, delivered_us=0)
            return encoded(item)
        console = self.session(handler)
        failed_read = console.command("motion-profile", host_args=("inspect",))
        self.assertTrue(failed_read["execution_unknown"])
        self.assertFalse(failed_read["write_execution_unknown"])
        refresh = console.command("motion-profile", host_args=("read",))
        self.assertFalse(refresh["execution_unknown"])
        self.assertFalse(refresh["write_execution_unknown"])
        self.assertEqual(refresh["write_tx_hex"], failed_read["write_tx_hex"])
        self.assertEqual(refresh["write_deadline_us"], failed_read["write_deadline_us"])
        self.assertEqual(len(self.port.writes), 3)

    def test_wiring_query_and_all_terminal_declarations_are_local(self):
        inputs, outputs = [0] * 4, [0] * 2
        def handler(i, command, args):
            if command != "wiring": return Serial.normal(i, command, args)
            if args:
                terminal, disposition = bench.wiring_arguments(tuple(args))
                (inputs if terminal[0] == "x" else outputs)[int(terminal[1])] = disposition
            return encoded(reply(i, command, result="done", target=17, address=1, generation=9,
                configuration_generation=3, inputs=inputs, outputs=outputs, bus_traffic=False, **WIRING_KEYS))
        console = self.session(handler)
        self.assertEqual(console.command("wiring", host_args=())["inputs"], [0] * 4)
        for terminal in ("x0", "x1", "x2", "x3", "y0", "y1"):
            for disposition in ("unknown", "unconnected", "connected"):
                result = console.command("wiring", host_args=(terminal, disposition))
                states = result["inputs" if terminal[0] == "x" else "outputs"]
                self.assertEqual(states[int(terminal[1])], ("unknown", "unconnected", "connected").index(disposition))
        self.assertFalse(console.operations)
        self.assertEqual(len(self.port.writes), 20)  # Version plus 19 local commands; no read/release.
        self.assertTrue(all(line.decode().split()[1] == "wiring" for line in self.port.writes[1:]))

    @staticmethod
    def bench_reply(i, command, state, *, ok=True, result="done", now=5000):
        outputs = []
        for index, name in enumerate(bench.BENCH_OUTPUTS):
            hold = state.get(name, 0)
            outputs.append(dict(name=name, gpio=(45, 18, 3, 46)[index], active=bool(hold), hold_ms=hold,
                                ons=1 if hold else 0, on_us=now if hold else 0, off_us=0 if hold else 1000,
                                due_us=now + hold * 1000 if hold else 0, off_reason="none" if hold else "boot"))
        edges = state.get("edges", [])
        sensed = dict(name="aux1", gpio=17, known=True, active=bool(edges and edges[-1][1]), edges=len(edges),
                      overwritten=0, recent=edges)
        return encoded(reply(i, command, ok=ok, result=result, ready=True, now_us=now, outputs=outputs,
                             input=sensed, bus_traffic=False, motion_command=False))

    def test_bench_outputs_and_input_are_local(self):
        state = {}
        def handler(i, command, args):
            if command != "bench": return Serial.normal(i, command, args)
            request = bench.bench_arguments(tuple(args))
            if request["op"] == "on": state[request["output"]] = request["hold_ms"]
            elif request["op"] == "off": state.pop(request["output"], None)
            elif request["op"] == "off_all": state.clear()
            elif request["op"] == "clear": state["edges"] = []
            else: state.setdefault("edges", [[7000, True]])
            return self.bench_reply(i, command, state)
        console = self.session(handler)
        self.assertEqual(console.command("bench", host_args=())["input"]["edges"], 1)
        result = console.command("bench", host_args=("on", "mosfet1", "200"))
        self.assertTrue(result["outputs"][2]["active"])
        console.command("bench", host_args=("on", "relay2", "60000"))
        self.assertFalse(console.command("bench", host_args=("off", "mosfet1"))["outputs"][2]["active"])
        self.assertFalse(any(o["active"] for o in console.command("bench", host_args=("off",))["outputs"]))
        self.assertEqual(console.command("bench", host_args=("clear",))["input"]["edges"], 0)
        self.assertFalse(console.operations)
        self.assertEqual([line.decode().split(maxsplit=1)[1].strip() for line in self.port.writes[1:]],
                         ["bench", "bench on mosfet1 200", "bench on relay2 60000", "bench off mosfet1", "bench off", "bench clear"])

    def test_bench_grammar_rejects_before_transmission(self):
        console = self.session()
        before = len(self.port.writes)
        for tokens in (("on",), ("on", "relay1"), ("on", "relay1", "0"), ("on", "relay1", "60001"),
                       ("on", "relay1", "010"), ("on", "relay1", "+5"), ("on", "pump", "10"), ("on", "Relay1", "10"),
                       ("off", "relay1", "now"), ("off", "aux1"), ("toggle",), ("clear", "all"), ("on", "relay1", 10),
                       ["off"], ("on", "relay1", "10\nprobe")):
            with self.subTest(tokens=tokens), self.assertRaises(ValueError):
                console.command("bench", host_args=tokens)
        self.assertEqual(len(self.port.writes), before)
        self.assertTrue(console.synchronized)

    def test_bench_reply_must_match_request(self):
        def handler(i, command, args):
            if command != "bench": return Serial.normal(i, command, args)
            return self.bench_reply(i, command, {})  # Firmware claims success but the output stays off.
        console = self.session(handler)
        with self.assertRaisesRegex(bench.BenchError, "requested output is not on"):
            console.command("bench", host_args=("on", "relay1", "100"))
        def unavailable(i, command, args):
            if command != "bench": return Serial.normal(i, command, args)
            return encoded(reply(i, command, ok=False, result="unavailable"))
        console = self.session(unavailable)
        self.assertEqual(console.command("bench", host_args=())["result"], "unavailable")

    def test_wiring_grammar_rejects_before_transmission(self):
        console = self.session()
        before = len(self.port.writes)
        for tokens in (("x0",), ("x0", "unknown", "1"), ("x4", "unknown"), ("y2", "connected"),
                       ("X0", "unknown"), ("x0", "disabled"), ("x0", "1"), ("x0", "connected\nprobe"),
                       ("x0", False), (False, "unknown"), ["x0", "unknown"]):
            with self.subTest(tokens=tokens), self.assertRaises(ValueError):
                console.command("wiring", host_args=tokens)
        self.assertEqual(len(self.port.writes), before)
        self.assertTrue(console.synchronized)

    def test_wiring_context_accepts_full_width_ids_without_truncation(self):
        for number, address in ((1, 1), (0xFFFFFFFF, 247)):
            def handler(i, command, args):
                if command != "wiring": return Serial.normal(i, command, args)
                return encoded(reply(i, command, result="done", target=number, address=address,
                    generation=number, configuration_generation=number, inputs=[0, 1, 2, 0],
                    outputs=[1, 2], bus_traffic=False, **WIRING_KEYS))
            console = self.session(handler)
            result = console.command("wiring", host_args=())
            self.assertEqual(result["target"], number)
            self.assertEqual(result["generation"], number)
            self.assertEqual(result["configuration_generation"], number)
            self.assertEqual(result["address"], address)
            self.assertFalse(console.operations)

    def test_wiring_query_preserves_disabled_configuration_generation(self):
        def handler(i, command, args):
            if command != "wiring": return Serial.normal(i, command, args)
            return encoded(reply(i, command, result="done", target=1, address=1, generation=9,
                configuration_generation=0, inputs=[0] * 4, outputs=[0] * 2, bus_traffic=False, **WIRING_KEYS))
        console = self.session(handler)
        self.assertEqual(console.command("wiring", host_args=())["configuration_generation"], 0)
        self.assertFalse(console.operations)
        self.assertEqual(len(self.port.writes), 2)

    def test_wiring_rejects_malformed_context_and_wrong_correlation_without_retry(self):
        mutations = [dict(id=999), dict(command="config"), dict(profile="another"), dict(ok=1),
            dict(result="accepted"), dict(result="unknown", ok=False), dict(bus_traffic=True),
            dict(target=0), dict(target=True), dict(target=0x100000000), dict(address=0),
            dict(address=248), dict(address=1.0), dict(generation=False), dict(generation=0),
            dict(configuration_generation=False), dict(configuration_generation=0x100000000),
            dict(inputs=[0] * 3), dict(inputs=[0, 0, 0, True]), dict(inputs=[0, 0, 0, 3]),
            dict(outputs=[0]), dict(outputs=[0, -1]), dict(outputs=[0, "0"]),
            dict(inputs=[1, 0, 0, 0]), dict(operation_id=0), dict(command_id=5),
            dict(tx_hex=""), dict(rx_bytes=0), dict(tx_accepted=0)]
        for fields in mutations:
            def handler(i, command, args):
                if command != "wiring": return Serial.normal(i, command, args)
                item = reply(i, command, result="done", target=1, address=1, generation=9,
                    configuration_generation=3, inputs=[0] * 4, outputs=[0] * 2, bus_traffic=False, **WIRING_KEYS)
                item.update(fields)
                return encoded(item)
            console = self.session(handler)
            with self.subTest(fields=fields), self.assertRaises(bench.BenchError):
                console.command("wiring", host_args=("x0", "unknown"))
            self.assertFalse(console.synchronized)
            self.assertEqual(len(self.port.writes), 2)
            with self.assertRaises(bench.BenchError): console.command("wiring", host_args=())
            self.assertEqual(len(self.port.writes), 2)

    def test_wiring_board_fixture_keys_are_checked(self):
        board = dict(inputs=[2, 2, 2, 2], outputs=[2, 1])
        applied = dict(inputs=[2, 2, 2, 0], outputs=[2, 1], sources=["board", "board", "board", "host", "board", "board"],
                       board=board, fixture="applied")
        invalid = dict(inputs=[0, 0, 0, 2], outputs=[0, 0], sources=["invalid_table"] * 3 + ["host"] + ["invalid_table"] * 2,
                       board=None, fixture="invalid", fixture_error="duplicate_address")
        unlisted = dict(inputs=[0] * 4, outputs=[0] * 2, sources=["default"] * 6, board=None, fixture="applied")
        def session(fields):
            def handler(i, command, args):
                if command != "wiring": return Serial.normal(i, command, args)
                return encoded(reply(i, command, result="done", target=4, address=4, generation=9,
                    configuration_generation=3, bus_traffic=False, **fields))
            return self.session(handler)
        for fields in (applied, invalid, unlisted, dict(WIRING_KEYS, inputs=[1] * 4, outputs=[1] * 2)):
            result = session(fields).command("wiring", host_args=())
            self.assertEqual(result["sources"], fields["sources"])
            self.assertEqual(result["board"], fields["board"])
            self.assertTrue(bench.board_declares_connected(result) == (fields["board"] is not None))
        older = dict(inputs=[1] * 4, outputs=[1] * 2)
        bad = [(older, "older than the board fixture table"),
               (dict(applied, sources=applied["sources"][:5]), "declaration source"),
               (dict(applied, sources=["board"] * 5 + ["somewhere"]), "declaration source"),
               (dict(applied, sources=["board"] * 6), "board source without the board value"),
               (dict(applied, board=dict(inputs=[2, 2, 2, 0], outputs=[2, 1])), "invalid board declaration"),
               (dict(applied, board=dict(inputs=[2, 2, 2, 2])), "invalid board declaration"),
               (dict(applied, fixture="installed"), "unknown fixture state"),
               (dict(applied, fixture_error="duplicate_address"), "validation error without an invalid table"),
               (dict(invalid, fixture_error=None), "invalid table without its validation error"),
               (dict(invalid, board=board), "invalid table with board"),
               (dict(invalid, sources=["default"] * 6, inputs=[0] * 4), "invalid table with board or default"),
               (dict(invalid, inputs=[1, 0, 0, 2]), "invalid table source with a declared value"),
               (dict(unlisted, inputs=[2, 0, 0, 0]), "default source with a connected value"),
               (dict(unlisted, sources=["board"] * 6), "board source without the board value"),
               (dict(applied, sources=["default"] + applied["sources"][1:], inputs=[0, 2, 2, 0]), "listed address with default"),
               (dict(WIRING_KEYS, inputs=[0] * 4, outputs=[0] * 2, sources=["invalid_table"] * 6), "absent table")]
        for fields, message in bad:
            with self.subTest(fields=fields), self.assertRaisesRegex(bench.BenchError, message):
                session(fields).command("wiring", host_args=())

    def test_wiring_refusal_preserves_returned_declarations(self):
        for refusal in ("busy", "invalid", "ids_exhausted"):
            def handler(i, command, args):
                if command != "wiring": return Serial.normal(i, command, args)
                return encoded(reply(i, command, ok=False, result=refusal, target=1, address=1,
                    generation=9, configuration_generation=0 if refusal == "ids_exhausted" else 3, inputs=[0] * 4, outputs=[0] * 2,
                    bus_traffic=False, **WIRING_KEYS))
            console = self.session(handler)
            result = console.command("wiring", host_args=("x0", "connected"))
            self.assertFalse(result["ok"])
            self.assertEqual(result["inputs"], [0] * 4)
            self.assertFalse(console.operations)
            self.assertTrue(console.synchronized)

    def test_useaddr_is_explicit_synchronous_selection_without_operation(self):
        def handler(i, command, args):
            if command == "useaddr":
                return encoded(reply(i, command, result="done", address=int(args[0]), operation_id=0))
            return Serial.normal(i, command, args)
        console = self.session(handler)
        for address in (1, 17, 247):
            result = console.command("useaddr", address=address)
            self.assertEqual(result["address"], address)
            self.assertEqual(result["operation_id"], 0)
        self.assertFalse(console.operations)
        self.assertEqual([line.decode().split()[1:] for line in self.port.writes][1:],
                         [["useaddr", str(address)] for address in (1, 17, 247)])
        before = len(self.port.writes)
        for address in (None, False, True, 0, 248, -1, 4294967296, 1.0, "1", "1\nprobe"):
            with self.subTest(address=address), self.assertRaises(ValueError):
                console.command("useaddr", address=address)
        self.assertEqual(before, len(self.port.writes))

    def test_useaddr_rejects_wrong_correlation_and_bus_shaped_success(self):
        for fields in ({"address": 2}, {"address": True}, {"operation_id": 1}, {"operation_id": False},
                       {"result": "accepted"}, {"command_id": 99}, {"tx_bytes": 8}, {"bus_traffic": True},
                       {"ok": False, "result": "unknown"}, {"ok": False, "result": "busy", "operation_id": 1}):
            def handler(i, command, args):
                if command != "useaddr": return Serial.normal(i, command, args)
                item = reply(i, command, result="done", address=1, operation_id=0); item.update(fields)
                return encoded(item)
            console = self.session(handler)
            with self.subTest(fields=fields), self.assertRaises(bench.BenchError):
                console.command("useaddr", address=1)
            self.assertFalse(console.synchronized)
            self.assertEqual(len(self.port.writes), 2)

    def test_useaddr_explicit_refusal_remains_a_local_result(self):
        for refusal in ("busy", "invalid", "unavailable", "ids_exhausted"):
            def handler(i, command, args):
                if command != "useaddr": return Serial.normal(i, command, args)
                return encoded(reply(i, command, ok=False, result=refusal, address=17, operation_id=0))
            console = self.session(handler)
            self.assertEqual(console.command("useaddr", address=17)["result"], refusal)
            self.assertTrue(console.synchronized)
            self.assertFalse(console.operations)

    def test_motion_profile_forget_releases_only_the_explicit_snapshot(self):
        forgotten = False
        def handler(i, command, args):
            nonlocal forgotten
            if command != "motion-profile": return Serial.normal(i, command, args)
            if args[0] == "forget": forgotten = True
            if args[0] == "read": forgotten = False
            item = motion_profile_reply(i, "forget" if forgotten else args[0], pending=args[0] == "read")
            item["request"] = args[0]
            return encoded(item)
        console = self.session(handler)
        console.command("motion-profile", host_args=("inspect",))
        self.assertTrue(console.motion_profile["saved"])
        result = console.command("motion-profile", host_args=("forget",))
        self.assertEqual(result["phase"], 0)
        self.assertFalse(result["saved"])
        self.assertEqual(console.motion_profile, result)
        self.assertFalse(console.operations)
        self.assertEqual(self.port.writes[-1].decode().split()[1:], ["motion-profile", "forget"])
        self.assertFalse(console.command("motion-profile", host_args=("inspect",))["saved"])
        # A later snapshot is a new explicit read, with no hidden restoration.
        self.assertTrue(console.command("motion-profile", host_args=("read",))["pending"])

    def test_motion_profile_forget_rejects_retained_or_invented_wire_evidence(self):
        mutations = [lambda x: x.update(saved=True), lambda x: x.update(original=[1]*6),
            lambda x: x.update(current=[1]*6), lambda x: x.update(address=1), lambda x: x.update(serial_generation=1),
            lambda x: x.update(execution_unknown=True), lambda x: x.update(write_execution_unknown=True),
            lambda x: x.update(delivered_us=1), lambda x: x.update(tx_hex="0103"),
            lambda x: x.update(ok=False, result="unknown"), lambda x: x.update(result="done")]
        for mutate in mutations:
            def handler(i, command, args):
                if command != "motion-profile": return Serial.normal(i, command, args)
                item = motion_profile_reply(i, "forget"); mutate(item); return encoded(item)
            console = self.session(handler)
            with self.subTest(mutation=mutate), self.assertRaises(bench.BenchError):
                console.command("motion-profile", host_args=("forget",))
            self.assertFalse(console.synchronized)
            self.assertEqual(len(self.port.writes), 2)

    def test_busy_motion_profile_forget_preserves_the_snapshot(self):
        def handler(i, command, args):
            if command != "motion-profile": return Serial.normal(i, command, args)
            item = motion_profile_reply(i)
            item["request"] = args[0]
            if args[0] == "forget": item.update(ok=False, result="busy")
            return encoded(item)
        console = self.session(handler)
        console.command("motion-profile", host_args=("inspect",))
        original = copy.deepcopy(console.motion_profile)
        result = console.command("motion-profile", host_args=("forget",))
        self.assertFalse(result["ok"])
        self.assertTrue(result["saved"])
        self.assertEqual(result["original"], original["original"])
        self.assertEqual(result["tx_hex"], original["tx_hex"])
        self.assertTrue(console.synchronized)
        self.assertEqual(len(self.port.writes), 3)

    def test_action_observation_requires_checked_echo(self):
        for command, policy in (("enable", None), ("motor-release", None), ("stop", "normal"), ("stop", "fast")):
            good = action_terminal(1, command, policy)
            good.update(execution="unknown")
            good["write_evidence"]["response_confirmed"] = False
            bench.Console._check_action(good, command, 1, policy)
            mutations = [lambda x: x["write_evidence"].update(raw_hex="0106002D00120000"),
                lambda x: x["write_evidence"].update(tx_accepted=7, tx_complete=False),
                lambda x: x["write_evidence"].update(event=1),
                lambda x: x["write_evidence"].update(qualified=False, earliest_us=0, latest_us=0),
                lambda x: x["last_observation"].update(response_confirmed=False),
                lambda x: x["last_observation"].update(earliest_us=1200),
                lambda x: x.update(deadline_us=1150)]
            for mutate in mutations:
                bad = copy.deepcopy(good); mutate(bad)
                with self.subTest(command=command, mutation=mutate):
                    with self.assertRaises(bench.BenchError): bench.Console._check_action(bad, command, 1, policy)

    def test_unconfirmed_move_keeps_confirmed_staging_and_fresh_completion(self):
        good = move_terminal(1)
        good.update(execution="unknown")
        good["trigger_evidence"]["response_confirmed"] = False
        bench.Console._check_move(good, 1, self.MOVE_ARGS)
        mutations = [lambda x: x["trigger_evidence"].update(raw_hex="0106002700010000"),
            lambda x: x["trigger_evidence"].update(tx_accepted=7, tx_complete=False),
            lambda x: x["trigger_evidence"].update(event=1),
            lambda x: x["trigger_evidence"].update(qualified=False, earliest_us=0, latest_us=0),
            lambda x: x["staging_evidence"].update(response_confirmed=False),
            lambda x: x["activity_evidence"].update(response_confirmed=False),
            lambda x: x["last_observation"].update(response_confirmed=False),
            lambda x: x["last_observation"].update(earliest_us=3100),
            lambda x: x["prerequisites"].update(maximum_age_us=1150)]
        for mutate in mutations:
            bad = copy.deepcopy(good); mutate(bad)
            with self.subTest(mutation=mutate):
                with self.assertRaises(bench.BenchError): bench.Console._check_move(bad, 1, self.MOVE_ARGS)

    def test_unconfirmed_echo_late_delivery_retains_deadline_without_observation(self):
        action = action_terminal(1, "enable")
        action.update(execution="unknown", ok=False,
            state="failed", completion="not_observed", outcome="deadline", observation_known=False,
            raw_alarm=None, raw_motion=None, polls=0, serviced_us=10000)
        empty = copy.deepcopy(action["failure_evidence"])
        action["write_evidence"].update(response_confirmed=False, delivered_us=10000)
        action["failure_evidence"] = copy.deepcopy(action["write_evidence"])
        action["last_observation"] = empty
        bench.Console._check_action(action, "enable", 1, None)
        move = move_terminal(1)
        empty = copy.deepcopy(move["failure_evidence"])
        move.update(execution="unknown", ok=False,
            state="failed", completion="not_observed", outcome="deadline", status="ILLEGAL_VALUE", detail=10,
            observation_known=False, running_observed=False, uncertain=True,
            raw_alarm=None, raw_motion=None, polls=0, serviced_us=10000)
        move["trigger_evidence"].update(response_confirmed=False, delivered_us=10000)
        move["failure_evidence"] = copy.deepcopy(move["trigger_evidence"])
        move["last_observation"] = copy.deepcopy(empty); move["activity_evidence"] = empty
        bench.Console._check_move(move, 1, self.MOVE_ARGS)

    def test_action_terminal_and_retained_round_trip(self):
        for command, policy in (("enable", None), ("motor-release", None), ("alarm-clear", None),
                                ("stop", "normal"), ("stop", "fast")):
            with self.subTest(command=command, policy=policy):
                console = self.session(ActionSerial())
                handle = console.begin(command, address=1, stop_policy=policy)
                result = console.wait(handle)
                self.assertTrue(result["ok"])
                inspected = console.command("result", operation_id=handle.operation_id)
                self.assertEqual(inspected["write_evidence"], result["write_evidence"])
                console.command("release", operation_id=handle.operation_id)
                self.assertFalse(console.operations)

    def test_action_acknowledgement_requires_confirmed_source_and_exact_request(self):
        changes = [lambda t: t.pop("interrupted_by_stop"),
                   lambda t: t.update(interrupted_by_stop=1),
                   lambda t: t["write_evidence"].update(response_confirmed=False),
                   lambda t: t["write_evidence"].update(tx_complete=False),
                   lambda t: t["write_evidence"].update(raw_hex="0106002D0011D9CF"),
                   lambda t: t.update(raw_motion=17),
                   lambda t: t.update(action_kind="release"),
                   lambda t: t.update(command_id=999),
                   lambda t: t["last_observation"].update(raw_hex="010304000000010000")]
        for change in changes:
            with self.subTest(change=change):
                console = self.session(ActionSerial(change))
                with self.assertRaises(bench.BenchError): console.command("enable", address=1)
                self.assertEqual(len(self.port.writes), 2)

    def test_completed_action_can_retain_accepted_stop_interruption(self):
        console = self.session(ActionSerial(lambda t: t.update(interrupted_by_stop=True)))
        handle = console.begin("enable", address=1)
        result = console.wait(handle)
        self.assertTrue(result["ok"] and result["interrupted_by_stop"])
        inspected = console.command("result", operation_id=handle.operation_id)
        self.assertTrue(inspected["interrupted_by_stop"])
        console.command("release", operation_id=handle.operation_id)

    def test_action_rejects_impossible_cross_transaction_evidence(self):
        def failure_on_success(t):
            t["failure_evidence"] = copy.deepcopy(t["write_evidence"])
            t["failure_evidence"].update(status="CRC_ERROR", frame_error=6)

        changes = {
            "observation before acknowledgement": lambda t: t["last_observation"].update(
                earliest_us=1001, latest_us=1010, delivered_us=1020),
            "closure after deadline": lambda t: t.update(deadline_us=2100),
            "poll count differs from token": lambda t: t.update(polls=64),
            "successful truncated observation": lambda t: t["last_observation"].update(received_length=100),
            "success retains failure": failure_on_success,
            "success serviced after final event": lambda t: t.update(serviced_us=2400),
            "unbounded detail": lambda t: t["write_evidence"].update(transport_detail=2**31),
        }
        for name, change in changes.items():
            with self.subTest(name=name):
                console = self.session(ActionSerial(change))
                with self.assertRaises(bench.BenchError):
                    console.command("stop", address=1, stop_policy="normal")
                self.assertEqual(len(self.port.writes), 2)  # No retry or result release after bad evidence.

    def test_action_accepts_ontime_observation_delivered_after_deadline(self):
        def late(t):
            t.update(serviced_us=11000)
            t["last_observation"].update(delivered_us=11000)
        console = self.session(ActionSerial(late))
        result = console.command("enable", address=1)
        self.assertTrue(result["ok"])
        self.assertLess(result["last_observation"]["latest_us"], result["deadline_us"])

    def test_action_exception_classification_preserves_unknown_codes(self):
        for code in (0, 1, 5, 7, 8, 255):
            def exception(t):
                raw = bytes((1, 0x86, code))
                t.update(ok=False, state="failed", outcome="reply_error",
                    execution="rejected" if code in (1, 2, 3, 4, 6, 7) else "unknown", completion="not_observed",
                    observation_known=False, raw_alarm=None, raw_motion=None, polls=0, serviced_us=1250,
                    last_observation=copy.deepcopy(t["failure_evidence"]))
                t["write_evidence"].update(raw_hex=(raw + bench.wire_crc(raw).to_bytes(2, "little")).hex(),
                    received_length=5, status="EXCEPTION", detail=code, frame_error=10)
                t["failure_evidence"] = copy.deepcopy(t["write_evidence"])
            with self.subTest(code=code):
                console = self.session(ActionSerial(exception))
                result = console.command("enable", address=1)
                self.assertEqual(result["write_evidence"]["detail"], code)
                if code not in (1, 2, 3, 4, 6, 7):
                    result["execution"] = "rejected"
                    with self.assertRaises(bench.BenchError): bench.Console._check_action(result, "enable", 1, None)
                else:
                    result["write_evidence"]["detail"] = code + 1
                    with self.assertRaises(bench.BenchError): bench.Console._check_action(result, "enable", 1, None)

    def test_action_retains_failed_truncated_and_unqualified_frames(self):
        for qualified in (False, True):
            def failure(t):
                empty = copy.deepcopy(t["failure_evidence"])
                t.update(ok=False, state="failed", outcome="reply_error" if qualified else "timing_unqualified",
                    completion="not_observed", observation_known=False, raw_alarm=None, raw_motion=None, polls=0,
                    last_observation=empty)
                t["failure_evidence"] = dict(step=1, event=0, raw_hex="010304000000010000", received_length=100,
                    tx_accepted=8, tx_complete=True, response_confirmed=True, qualified=qualified,
                    execution_unknown=True, earliest_us=2000 if qualified else 0, latest_us=2200 if qualified else 0,
                    delivered_us=2300, transport_detail=0, status="FRAME_ERROR", detail=2, frame_error=2)
            with self.subTest(qualified=qualified):
                console = self.session(ActionSerial(failure))
                result = console.command("enable", address=1)
                self.assertEqual(result["execution"], "acknowledged")
                self.assertEqual(result["failure_evidence"]["received_length"], 100)
                result["outcome"] = "cancelled"
                with self.assertRaises(bench.BenchError): bench.Console._check_action(result, "enable", 1, None)

    def test_action_retains_prior_observation_on_later_cancellation(self):
        def cancelled(t):
            # RUNNING remains set, so this checked stop observation was incomplete.
            raw = bytes((1, 3, 4, 0, 0, 0, 5))
            t["last_observation"]["raw_hex"] = (raw + bench.wire_crc(raw).to_bytes(2, "little")).hex()
            t.update(ok=False, state="failed", outcome="cancelled", completion="not_observed",
                     raw_motion=5, serviced_us=2500)
            t["failure_evidence"].update(step=2, event=2, delivered_us=2500, status="ILLEGAL_VALUE", detail=13)
        console = self.session(ActionSerial(cancelled))
        result = console.command("stop", address=1, stop_policy="normal")
        self.assertEqual(result["polls"], 1)
        self.assertTrue(result["observation_known"])
        self.assertEqual(result["execution"], "acknowledged")
        for change in (lambda t: t["failure_evidence"].update(step=3),
                       lambda t: t["failure_evidence"].update(response_confirmed=True),
                       lambda t: t["failure_evidence"].update(delivered_us=2000)):
            corrupt = copy.deepcopy(result)
            change(corrupt)
            with self.assertRaises(bench.BenchError): bench.Console._check_action(corrupt, "stop", 1, "normal")

    def test_action_partial_and_full_tx_failures_remain_unknown_without_replay(self):
        for accepted in (1, 8):
            def failure(t):
                empty = copy.deepcopy(t["failure_evidence"])
                t.update(ok=False, state="failed", outcome="transport_error", execution="unknown",
                    completion="not_observed", observation_known=False, raw_alarm=None, raw_motion=None, polls=0,
                    last_observation=empty, serviced_us=1250)
                t["write_evidence"].update(event=1, raw_hex="", received_length=0, tx_accepted=accepted,
                    tx_complete=accepted == 8, qualified=False, response_confirmed=False, execution_unknown=True,
                    earliest_us=0, latest_us=0, status="ILLEGAL_VALUE", detail=12)
                t["failure_evidence"] = copy.deepcopy(t["write_evidence"])
            console = self.session(ActionSerial(failure))
            result = console.command("enable", address=1)
            self.assertEqual(result["execution"], "unknown")
            self.assertEqual(len(self.port.writes), 3)  # identify, one write request, local result release
            self.assertFalse(console.operations)

    def test_retained_action_kind_and_stop_policy_cannot_change(self):
        fixture = ActionSerial()
        console = self.session(fixture)
        handle = console.begin("stop", address=1, stop_policy="normal")
        console.wait(handle)
        fixture.retained[handle.operation_id] = dict(fixture.retained[handle.operation_id], stop_policy="fast")
        with self.assertRaisesRegex(bench.BenchError, "policy"):
            console.command("result", operation_id=handle.operation_id)

    def test_actions_share_ordinary_quota_but_stop_has_reserved_result(self):
        fixture = ActionSerial()
        console = self.session(fixture)
        for _ in range(bench.MAX_PROBES):
            handle = console.begin("enable", address=1)
            console.wait(handle)
        recovery = console.begin("recover"); console.wait(recovery)
        stop = console.begin("stop", address=1, stop_policy="fast"); console.wait(stop)
        self.assertEqual(len(console.operations), bench.MAX_OPERATIONS)
        with self.assertRaisesRegex(bench.BenchError, "retained result quota"):
            console.begin("enable", address=1)

    def test_actions_are_explicit_single_attempts_when_timing_unqualified(self):
        for command in bench.ACTION_COMMANDS:
            with self.subTest(command=command):
                def rejected(i, name, args):
                    if name in bench.ACTION_COMMANDS:
                        return encoded(reply(i, name, ok=False, result="timing_unqualified", address=1))
                    return Serial.normal(i, name, args)
                console = self.session(rejected)
                policy = "normal" if command == "stop" else None
                result = console.command(command, address=1, stop_policy=policy)
                self.assertFalse(result["ok"])
                self.assertEqual(result["result"], "timing_unqualified")
                self.assertFalse(console.operations)
                expected = f"@2 {command}" + (" normal" if policy else "") + " 1\n"
                self.assertEqual(self.port.writes, [b"@1 version\n", expected.encode()])

    def test_stop_policy_rejected_before_serial_and_actions_not_campaigns(self):
        console = self.session()
        for command, policy in (("stop", None), ("stop", "release"), ("enable", "normal")):
            with self.assertRaises(ValueError):
                console.command(command, stop_policy=policy)
        for command in bench.ACTION_COMMANDS:
            with self.assertRaises(ValueError):
                bench.campaign(console, command, count=1, interval_s=0, timeout_s=1, address=1)
        self.assertEqual(self.port.writes, [b"@1 version\n"])
        for policy in ("normal", "fast"):
            args = bench.arguments(["--port", "fake", "--log", "fake.jsonl", "stop", policy])
            self.assertEqual(args.stop_policy, policy)
            self.assertEqual(args.count, 1)

    def test_host_preparation_preserves_integer_precision_and_correlation(self):
        value = 9007199254740993
        def handler(request_id, command, args):
            if command == "prepare":
                return encoded(reply(request_id, command, code="OK", detail=0, bus_traffic=False,
                    motion_command=False, wire_motion="not_requested", configuration_generation=2,
                    target=1, address=1, binding_generation=1,
                    requested=dict(numerator=value, denominator=1, unit="steps", frame=0, relative=True, wrapped=False, angle_path=2, half_turn_tie=0, basis=0, rounding=0),
                    requested_native=dict(integral=value, numerator=0, denominator=1, negative=False),
                    requested_native_approximate=None, effective_native=value, endpoint_known=False, endpoint_native=0,
                    displacement_known=True, displacement_native=value, zero_displacement=False,
                    rounding_error=0, approximation_error_bound=0, exact_arithmetic=True))
            return Serial.normal(request_id, command, args)
        console = self.session(handler)
        result = console.command("prepare", host_args=("relative", str(value), "steps", "native", "actual"))
        self.assertEqual(result["effective_native"], value)
        self.assertEqual(self.port.writes[-1], b"@2 prepare relative 9007199254740993 steps native actual\n")
        self.assertFalse(console.operations)
        result["bus_traffic"] = True
        with self.assertRaises(bench.BenchError):
            bench.Console._check_axis(result, True)
        result["bus_traffic"] = False
        result["requested_native"]["denominator"] = False
        with self.assertRaises(bench.BenchError):
            bench.Console._check_axis(result, True)

    def test_host_arguments_are_bounded_before_transmission(self):
        console = self.session()
        for arguments in (None, (), ["config"], ("config\nrecover",), ("config set",), ("\u00e9",),
                          ("x",) * 9, ("x" * 128,)):
            with self.subTest(arguments=arguments), self.assertRaises(ValueError):
                console.command("axis", host_args=arguments)
        with self.assertRaises(ValueError):
            console.command("probe", host_args=("config",))
        self.assertEqual(self.port.writes, [b"@1 version\n"])

    def test_host_axis_rejection_remains_local(self):
        def handler(request_id, command, args):
            if command == "axis":
                return encoded(reply(request_id, command, ok=False, code="INVALID_CONFIG", detail=7,
                    bus_traffic=False, motion_command=False))
            return Serial.normal(request_id, command, args)
        console = self.session(handler)
        self.assertFalse(console.command("axis", host_args=("origin", "0"))["ok"])
        self.assertTrue(console.synchronized)
        self.assertFalse(console.operations)

    def test_malformed_exact_fraction_rejections_are_not_replayed(self):
        def handler(request_id, command, args):
            if command in ("axis", "prepare"):
                return encoded(reply(request_id, command, ok=False, code="ILLEGAL_VALUE", detail=1,
                    bus_traffic=False, motion_command=False))
            return Serial.normal(request_id, command, args)
        console = self.session(handler)
        requests = (
            ("prepare", ("relative", "1/2.0", "steps", "native", "actual", "nearest", "1")),
            ("prepare", ("absolute", "1/2.000", "steps", "native", "nearest", "1")),
            ("axis", ("config", "set", "command", "1/2.0")),
        )
        for command, arguments in requests:
            with self.subTest(command=command, arguments=arguments):
                before = len(self.port.writes)
                result = console.command(command, host_args=arguments)
                self.assertFalse(result["ok"])
                self.assertEqual(len(self.port.writes), before + 1)
                self.assertTrue(console.synchronized)
                self.assertFalse(console.operations)

    def test_zero_radian_and_approximate_zero_targets_keep_provenance(self):
        scenarios = [
            (("relative", "0", "rad", "motor", "actual"), 0, True, 0, 0),
            (("absolute", "0", "rad", "motor"), -(2**63), True, 0, 0),
            (("absolute", "0", "rad", "motor"), 2**63 - 1, True, 0, 0),
            (("absolute", "1", "rad", "motor", "nearest", "1", "0.0001"), 0, False, 0.1549, 0.00000001),
        ]
        for arguments, effective, exact, approximate, error in scenarios:
            with self.subTest(arguments=arguments, effective=effective):
                relative = arguments[0] == "relative"
                def handler(request_id, command, args):
                    if command == "prepare":
                        return encoded(reply(request_id, command, code="OK", detail=0, bus_traffic=False,
                            motion_command=False, wire_motion="not_requested", configuration_generation=2,
                            target=1, address=1, binding_generation=1,
                            requested=dict(numerator=0 if exact else 1, denominator=1, unit="rad", frame=1,
                                relative=relative, wrapped=False, angle_path=2, half_turn_tie=0, basis=0, rounding=0 if exact else 1),
                            requested_native=dict(integral=effective, numerator=0, denominator=1, negative=False) if exact else None,
                            requested_native_approximate=None if exact else approximate,
                            effective_native=effective, endpoint_known=not relative, endpoint_native=0 if relative else effective,
                            displacement_known=relative, displacement_native=0, zero_displacement=relative,
                            rounding_error=0 if exact else -approximate,
                            approximation_error_bound=error, exact_arithmetic=exact))
                    return Serial.normal(request_id, command, args)
                console = self.session(handler)
                result = console.command("prepare", host_args=arguments)
                self.assertEqual(result["effective_native"], effective)
                self.assertEqual(result["exact_arithmetic"], exact)
                self.assertEqual(result["approximation_error_bound"], error)
                self.assertEqual(len(self.port.writes), 2)
                self.assertFalse(console.operations)
                self.assertTrue(console.synchronized)

    def test_exhausted_host_generation_is_queryable_but_never_prepared(self):
        def handler(request_id, command, args):
            if command == "axis":
                return encoded(reply(request_id, command, code="OK", detail=0, bus_traffic=False,
                    motion_command=False, wire_motion="not_requested", configuration_generation=0,
                    target=1, address=1, binding_generation=1,
                    operator_scales=[dict(numerator=0, denominator=1, source=0) for _ in range(5)]))
            return Serial.normal(request_id, command, args)
        console = self.session(handler)
        result = console.command("axis", host_args=("config",))
        self.assertEqual(result["configuration_generation"], 0)
        self.assertTrue(console.synchronized)
        with self.assertRaisesRegex(bench.BenchError, "configuration generation"):
            bench.Console._check_axis(result, True)

    def session(self, handler=None, fragment=256, identify=True):
        self.clock = Clock()
        self.port = Serial(handler, fragment)
        self.events = []
        self.console = bench.Console(
            self.port, clock=self.clock, sleeper=self.clock.sleep,
            on_event=lambda event, **fields: self.events.append({"event": event, **fields}),
        )
        if identify:
            self.console.identify(timeout_s=0.1)
        return self.console

    def failed(self, action, text):
        with self.assertRaisesRegex(bench.BenchError, text):
            action()
        writes = len(self.port.writes)
        with self.assertRaises(bench.BenchError):
            self.console.command("status", timeout_s=0.1)
        self.assertEqual(len(self.port.writes), writes, "failed session must never send again")

    def load_session(self, *, probe_failure=None):
        settings = (0, 0, 0)

        def handler(request_id, command, args):
            nonlocal settings
            if command == "load":
                if args:
                    settings = tuple(int(value) for value in args)
                return encoded(load_reply(request_id, settings))
            if command == "probe" and probe_failure:
                return (encoded(reply(request_id, command, result="accepted", address=1))
                        + encoded(reply(request_id, command, type="probe", ok=False,
                                        address=1, transport=probe_failure, codec="NOT_CHECKED")))
            return Serial.normal(request_id, command, args)

        return self.session(handler)

    def test_fragmented_probe_and_cached_health(self):
        console = self.session(fragment=1)
        result = console.command("probe", address=17, timeout_s=0.1)
        self.assertEqual(result["raw_model"], 60)
        self.assertEqual(result["identity"], "responder_only")
        self.assertEqual(self.port.writes[-2:], [b"@2 probe 17\n", b"@3 release 102\n"])
        health = console.command("health", timeout_s=0.1)
        self.assertEqual(health["readiness"], "unknown")
        accepts = [entry for entry in self.events if entry["event"] == "reply"
                   and entry["response"].get("result") == "accepted"]
        self.assertEqual(len(accepts), 1)

    def test_lc57_probe_lifecycle_and_exception_meaning(self):
        serial = dict(known=True, baud=38400, format="8N1", generation=3)
        for code in (None, 2, 5, 255):
            with self.subTest(code=code):
                def handler(request_id, command, args):
                    if command == "lc57":
                        self.assertEqual(args, ["probe", "17"])
                        prefix = bytes((17, 3, 2, 0x12, 0x34)) if code is None else bytes((17, 0x83, code))
                        frame = prefix + bench.wire_crc(prefix).to_bytes(2, "little")
                        accepted = reply(request_id, "lc57-probe", profile=bench.lc57.PROFILE,
                                         result="accepted", operation_id=102, address=17)
                        terminal = dict(accepted, command_id=request_id, type="lc57_probe", host_serial=serial,
                            ok=code is None, pending=False, stale=False, first=16, count=1, tx_accepted=8,
                            reason="FRAME", timing_qualified=True,
                            owner_outcome="success" if code is None else "device_rejected" if code == 2 else "checked_exception",
                            cancellation="none",
                            manufacturer_confirmed=False, exact_model_confirmed=False, confidence="responder_only",
                            rx_hex=frame.hex(), received_length=len(frame), raw_subdivision=0x1234 if code is None else None,
                            outcome="responder" if code is None else "exception", status="OK" if code is None else "EXCEPTION",
                            detail=code or 0, frame_error=0 if code is None else 10,
                            execution="acknowledged" if code is None else "rejected" if code == 2 else "unknown")
                        del terminal["result"]
                        return encoded(accepted) + encoded(terminal)
                    if command == "release":
                        return encoded(reply(request_id, command, profile=bench.lc57.PROFILE, result="done", operation_id=102))
                    return Serial.normal(request_id, command, args)
                console = self.session(handler)
                result = console.command("lc57-probe", address=17, timeout_s=0.1)
                self.assertEqual(result["detail"], code or 0)
                self.assertEqual(self.port.writes[-2:], [b"@2 lc57 probe 17\n", b"@3 release 102\n"])
                if code in (5, 255):
                    with self.assertRaisesRegex(bench.BenchError, "overclaims rejection"):
                        bench.lc57.check_probe(dict(result, execution="rejected"), 17, False)
                if code is None:
                    with self.assertRaisesRegex(bench.BenchError, "wrong checked word"):
                        bench.lc57.check_probe(dict(result, raw_subdivision=0), 17, False)

    def test_tl57_probe_command_and_release(self):
        def handler(request_id, command, args):
            if command == "tl57":
                self.assertEqual(args, ["probe", "2"])
                accepted = reply(request_id, "tl57-probe", profile=bench.tl57.PROFILE,
                                 result="accepted", operation_id=102, address=2)
                terminal = dict(accepted, command_id=request_id, type="tl57_probe",
                    host_serial=dict(known=True, baud=115200, format="8N1", generation=1),
                    pending=False, stale=False, first=1, count=1, tx_accepted=8,
                    reason="FRAME", timing_qualified=True, owner_outcome="success", cancellation="none",
                    manufacturer_confirmed=False, exact_model_confirmed=False, confidence="responder_only",
                    rx_hex="0203024EEA486B", received_length=7, raw_version=0x4EEA,
                    outcome="responder", status="OK", detail=0, frame_error=0, execution="acknowledged")
                del terminal["result"]
                return encoded(accepted) + encoded(terminal)
            if command == "release":
                return encoded(reply(request_id, command, profile=bench.tl57.PROFILE, result="done", operation_id=102))
            return Serial.normal(request_id, command, args)

        parsed = bench.arguments(["--port", "FAKE", "--log", "unused", "--address", "2", "tl57-probe"])
        result = self.session(handler).command(parsed.mode, address=parsed.address, timeout_s=0.1)
        self.assertEqual(result["raw_version"], 0x4EEA)
        self.assertEqual(self.port.writes[-2:], [b"@2 tl57 probe 2\n", b"@3 release 102\n"])

    def test_foreign_profile_is_rejected_for_each_probe_route(self):
        for expected, foreign in (("probe", bench.lc57.PROFILE), ("lc57-probe", "ess_rs"),
                                  ("tl57-probe", bench.lc57.PROFILE)):
            with self.subTest(expected=expected):
                def handler(request_id, command, args):
                    if command in ("probe", "lc57", "tl57"):
                        return encoded(reply(request_id, expected, profile=foreign, result="accepted", operation_id=102, address=1))
                    return Serial.normal(request_id, command, args)
                console = self.session(handler)
                with self.assertRaisesRegex(bench.BenchError, "profile"):
                    console.command(expected, address=1, timeout_s=0.1)

    def test_traffic_without_a_profile_cannot_publish_decoded_words(self):
        console = self.session()
        item = traffic_record(2, "RX", "raw")
        item.update(mode="decoded", profile="unknown")
        console._check_traffic(item)
        with self.assertRaisesRegex(bench.BenchError, "translation"):
            console._check_traffic(dict(item, sequence=3, decoded={"words": [4]}))

    def test_traffic_names_exception_examples_exactly(self):
        console = self.session()
        for name, status in (("empty_address", "UNSUPPORTED"), ("read_count", "INVALID_CONFIG"), ("write_only", "UNSUPPORTED")):
            with self.subTest(name=name):
                request = bench._evidence.exception_read_request(2, name)
                answer = bytes((2, 0x83, bench._evidence.EXCEPTION_READS[name][0]))
                answer += bench.wire_crc(answer).to_bytes(2, "little")
                tx = traffic_record(console.traffic_sequence + 1)
                tx.update(raw_hex=request.hex().upper(), decode_status=status, decoded=None, exception_example=name)
                console._check_traffic(tx)
                rx = traffic_record(console.traffic_sequence + 1, "RX")
                rx.update(raw_hex=answer.hex(), length=5, expected_request_hex=request.hex(), decode_status=status,
                          decoded=None, exception_example=name)
                console._check_traffic(rx)
                for change in ({"exception_example": "read_count" if name != "read_count" else "write_only"},
                               {"exception_example": None}, {"exception_example": 3}):
                    with self.assertRaisesRegex(bench.BenchError, "exception example"):
                        console._check_traffic(dict(rx, sequence=console.traffic_sequence + 1, **change))
                unlabeled = dict(tx, sequence=console.traffic_sequence + 1)
                del unlabeled["exception_example"]
                with self.assertRaisesRegex(bench.BenchError, "exception example"):
                    console._check_traffic(unlabeled)
        # Raw lines, an ordinary read and a neighbouring window carry no label.
        raw = traffic_record(console.traffic_sequence + 1, mode="raw")
        raw["raw_hex"] = bench._evidence.exception_read_request(2, "write_only").hex()
        with self.assertRaisesRegex(bench.BenchError, "exception example"):
            console._check_traffic(dict(raw, exception_example="write_only"))
        console._check_traffic(raw)
        with self.assertRaisesRegex(bench.BenchError, "exception example"):
            console._check_traffic(dict(traffic_record(console.traffic_sequence + 1), exception_example="empty_address"))
        neighbour = bytes((2, 3, 0, 0x1C, 0, 2))
        neighbour += bench.wire_crc(neighbour).to_bytes(2, "little")
        with self.assertRaisesRegex(bench.BenchError, "exception example"):
            console._check_traffic(dict(traffic_record(console.traffic_sequence + 1), raw_hex=neighbour.hex(),
                                        decode_status="UNSUPPORTED", decoded=None, exception_example="empty_address"))

    def test_decoded_traffic_uses_each_profiles_wire_windows(self):
        console = self.session()

        def traffic(profile, function, first, count, value=0):
            control = value if function == 6 else count
            prefix = bytes((1, function)) + first.to_bytes(2, "big") + control.to_bytes(2, "big")
            words = [value] * count if function != 3 else []
            if function == 16:
                prefix += bytes((2 * count,)) + value.to_bytes(2, "big") * count
            raw = prefix + bench.wire_crc(prefix).to_bytes(2, "little")
            item = traffic_record(console.traffic_sequence + 1)
            item.update(profile=profile, raw_hex=raw.hex(), length=len(raw))
            item["decoded"].update(function=function, register_start=first, register_count=count,
                                   function_name={3: "read_registers", 6: "write_register", 16: "write_registers"}[function],
                                   words=words, register_names=[None] * count)
            console._check_traffic(item)

        lc = bench.lc57.PROFILE
        ess = "ess_rs"
        for reg in (0x37, 0x39, *range(0x60, 0xBB, 6)):
            traffic(ess, 16, reg, 2)
        for base in range(0x2600, 0x2640, 8):
            traffic(lc, 16, base, 6)
            traffic(lc, 16, base, 7)
            traffic(lc, 16, base + 1, 2)
        traffic(lc, 16, 0x240C, 7, 0x7FFF)
        traffic(lc, 3, 0x0312, 4)
        traffic(lc, 6, 0x2402, 1, 0x40)
        traffic(lc, 6, 0x0036, 1, 247)
        unsupported = ((lc, 16, 0x0037, 2, 0), (ess, 16, 0x2600, 6, 0),
                       (lc, 16, 0x2600, 5, 0), (lc, 16, 0x2601, 2, 0x8000),
                       (lc, 3, 0x0313, 1, 0), (lc, 3, 0x2607, 2, 0),
                       (lc, 6, 0x2402, 1, 0xFF), (lc, 6, 0x0036, 1, 248),
                       (ess, 6, 0x0060, 1, 0), (ess, 3, 0x0004, 1, 0))
        for case in unsupported:
            with self.subTest(case=case), self.assertRaisesRegex(bench.BenchError, "wire policy"):
                traffic(*case)

    def test_lc57_cache_keeps_its_own_address_and_generation(self):
        unknown = dict(known=False, responsive=False, address=0, generation=0, operation_id=0)
        bench.lc57.check_cached_probe(unknown)
        bench.lc57.check_cached_probe(dict(known=True, responsive=True, address=2, generation=7, operation_id=13))
        for update in ({"responsive": True}, {"address": 2}, {"generation": True}, {"operation_id": 13}):
            with self.subTest(update=update), self.assertRaises(bench.BenchError):
                bench.lc57.check_cached_probe(dict(unknown, **update))

    def test_typed_reads_fragmented_and_explicitly_released(self):
        for kind in ("identity", "config", "state"):
            with self.subTest(kind=kind):
                console = self.session(TypedSerial(), fragment=1)
                terminal = console.command("read-" + kind, address=1, timeout_s=0.1)
                self.assertEqual(terminal["state"], "succeeded")
                self.assertEqual(len(terminal["steps"]), len(bench.TYPED_WINDOWS[kind]))
                self.assertEqual(self.port.writes[-2:], [f"@2 read {kind} 1\n".encode(), b"@3 release 102\n"])
                self.assertFalse(console.operations)

    def test_state_read_uses_canonical_wire_command(self):
        console = self.session(TypedSerial(), fragment=1)
        terminal = console.command("read-state", address=1, timeout_s=0.1)
        self.assertEqual(terminal["command"], "read-state")
        self.assertEqual(self.port.writes[-2:], [b"@2 read state 1\n", b"@3 release 102\n"])

    def test_homing_parameter_read_retains_all_seven_words_until_release(self):
        handler = TypedSerial()
        console = self.session(handler, fragment=1)
        handle = console.begin("home-read", address=1, timeout_s=.1)
        terminal = console.wait(handle)
        self.assertEqual((terminal["command"], terminal["read_kind"]), ("home-read", "homing_parameters"))
        self.assertEqual(terminal["steps"][0]["tx"], "0103003000070407")
        self.assertEqual(terminal["steps"][0]["received_length"], 19)
        self.assertEqual(terminal["homing_parameters"]["raw_offset_words"], [0x1234, 0xABCD])
        self.assertEqual(self.port.writes[-1], b"@2 home read 1\n")
        self.assertIs(console.operations[102], handle)
        inspected = console.command("result", operation_id=102, timeout_s=.1)
        self.assertEqual(inspected["homing_parameters"], terminal["homing_parameters"])
        self.assertEqual(inspected["steps"], terminal["steps"])
        console.command("release", operation_id=102, timeout_s=.1)
        self.assertFalse(console.operations)
        self.assertFalse(handler.retained)
        self.port.handler = lambda i, command, args: encoded(reply(i, command, ok=False, result="invalid"))
        self.assertFalse(console.command("result", operation_id=102, timeout_s=.1)["ok"])
        self.assertEqual(sum(b"home read" in line for line in self.port.writes), 1)

    def test_homing_parameter_pending_inspection_checks_kind(self):
        for kind in ("homing_parameters", "state", "velocity_parameters", None, [], True):
            with self.subTest(kind=kind):
                console = self.session(TypedSerial(admission_only=True))
                console.begin("home-read", timeout_s=.1)
                self.port.handler = lambda i, command, args: encoded(reply(i, command,
                    result="pending", operation_id=102, command_id=2, recovery=False,
                    capture_read=False, read_kind=kind))
                if kind == "homing_parameters":
                    self.assertEqual(console.command("result", operation_id=102, timeout_s=.1)["result"], "pending")
                else:
                    self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), "kind")

    def test_homing_parameter_raw_mapping_membership_and_resolutions_are_checked(self):
        mutations = (
            lambda r: r.update(configuration_generation=0),
            lambda r: r.update(configuration_generation=True),
            lambda r: r["homing_parameters"].update(raw_auxiliary=8),
            lambda r: r["homing_parameters"].update(raw_method=True),
            lambda r: r["homing_parameters"].update(raw_search_speed=61),
            lambda r: r["homing_parameters"].update(raw_return_speed=31),
            lambda r: r["homing_parameters"].update(raw_ramp_time=101),
            lambda r: r["homing_parameters"].update(raw_offset_words=[0xABCD, 0x1234]),
            lambda r: r["homing_parameters"].update(raw_offset_words=[0x1234]),
            lambda r: r["homing_parameters"].update(raw_offset_words=[True, 0xABCD]),
            lambda r: r["homing_parameters"].update(auxiliary_known=False),
            lambda r: r["homing_parameters"].update(method_known=False),
            lambda r: r["homing_parameters"].update(method_support="unimplemented"),
            lambda r: r["homing_parameters"].update(search_speed_in_range=1),
            lambda r: r["homing_parameters"].update(return_speed_in_range=False),
            lambda r: r["homing_parameters"].update(ramp_time_in_range=False),
            *(lambda r, key=key: r["homing_parameters"].update({key: 0}) for key in
              ("speed_scale_resolution", "ramp_scale_resolution", "offset_word_order_resolution",
               "offset_signed_resolution", "offset_scale_resolution")),
            lambda r: r["steps"][0].update(count=5),
            lambda r: r["steps"][0].update(first=0x31),
            lambda r: r["steps"][0].update(rx="01030C00070018003C001E006412343BAD", received_length=17),
            lambda r: r["steps"][0].update(rx="01031000070018003C001E00641234ABCD5678DA5A", received_length=21),
        )
        for mutate in mutations:
            with self.subTest(mutate=mutate):
                console = self.session(TypedSerial(mutate))
                self.failed(lambda: console.command("home-read", timeout_s=.1), "typed-read")
                self.assertEqual(self.port.writes, [b"@1 version\n", b"@2 home read\n"])

    def test_homing_parameter_unknown_words_survive_delayed_on_time_closure(self):
        def unknown(r):
            r["steps"][0]["rx"] = "01030EFFFFFFFCF123E234D345C456B5673801"
            r["homing_parameters"].update(raw_auxiliary=65535, raw_method=65532, raw_search_speed=0xF123,
                raw_return_speed=0xE234, raw_ramp_time=0xD345, raw_offset_words=[0xC456, 0xB567],
                auxiliary_known=False, method_known=False, method_support="unknown",
                search_speed_in_range=False, return_speed_in_range=False, ramp_time_in_range=False)
            r["serviced_us"] = r["steps"][0]["delivered_us"] = r["deadline_us"] + 5000
        console = self.session(TypedSerial(unknown))
        terminal = console.command("home-read", timeout_s=.1)
        self.assertTrue(terminal["ok"])
        self.assertGreater(terminal["serviced_us"], terminal["deadline_us"])
        self.assertEqual(terminal["homing_parameters"]["raw_method"], 65532)
        self.assertFalse(terminal["homing_parameters"]["method_known"])

    def test_homing_parameter_zero_offset_stays_unresolved_and_method_support_is_separate(self):
        fixture = typed_terminal(2, "homing_parameters")
        for method, known, support in ((1, True, "implemented"), (2, True, "implemented"),
                (7, True, "implemented"), (8, True, "implemented"), (9, True, "implemented"), (10, True, "implemented"),
                (23, True, "implemented"), (24, True, "implemented"), (25, True, "implemented"), (26, True, "implemented"),
                (11, True, "implemented"), (12, True, "implemented"),
                (13, True, "implemented"), (14, True, "implemented"),
                (15, False, "unknown"), (16, False, "unknown"), (17, True, "implemented"),
                (18, True, "implemented"), (27, True, "implemented"), (28, True, "implemented"),
                (29, True, "implemented"), (30, True, "implemented"), (31, False, "unknown"),
                (32, False, "unknown"), (33, True, "implemented"), (34, True, "implemented"),
                (35, True, "implemented"), (36, False, "unknown"), (0xFFFC, False, "unknown"),
                (0xFFFD, False, "unknown"), (0xFFFE, False, "unknown"), (0xFFFF, False, "unknown")):
            with self.subTest(method=method):
                item = copy.deepcopy(fixture)
                raw = bytearray.fromhex(item["steps"][0]["rx"])
                raw[5:7] = method.to_bytes(2, "big")
                raw[13:17] = bytes(4)
                raw[-2:] = bench.wire_crc(raw[:-2]).to_bytes(2, "little")
                item["steps"][0]["rx"] = raw.hex()
                item["homing_parameters"].update(raw_method=method, method_known=known,
                    method_support=support, raw_offset_words=[0, 0])
                bench.Console._check_typed_read(item, "homing_parameters", 1)
                self.assertEqual(item["homing_parameters"]["offset_word_order_resolution"], 9)
                for key in ("offset_word_order_resolution", "offset_signed_resolution", "offset_scale_resolution"):
                    broken = copy.deepcopy(item); broken["homing_parameters"][key] = 0
                    with self.assertRaises(bench.BenchError):
                        bench.Console._check_typed_read(broken, "homing_parameters", 1)

    def test_homing_parameter_retained_configuration_generation_is_immutable(self):
        handler = TypedSerial()
        console = self.session(handler)
        handle = console.begin("home-read", timeout_s=.1)
        original = console.wait(handle)
        handler.retained[102] = {**original, "configuration_generation": 4}
        self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), "immutable")
        self.assertIs(handle.terminal, original)

    def test_homing_parameter_campaign_selects_only_the_read_and_release(self):
        parsed = bench.arguments(["--port", "FAKE", "--log", "unused", "typed-read", "--kind", "homing_parameters"])
        self.assertEqual(parsed.kind, "homing_parameters")
        console = self.session(TypedSerial())
        bench.typed_read_campaign(console, kind="homing_parameters", timeout_s=.1, address=1)
        self.assertEqual(sum(b"home read" in line for line in self.port.writes), 1)
        self.assertEqual(sum(line.split()[1] == b"result" for line in self.port.writes), 1)
        self.assertEqual(sum(line.split()[1] == b"release" for line in self.port.writes), 1)
        self.assertFalse(console.operations)

    def test_velocity_parameter_read_uses_family_wire_command_and_retains_result(self):
        handler = TypedSerial()
        console = self.session(handler, fragment=1)
        handle = console.begin("velocity-read", address=1, timeout_s=.1)
        terminal = console.wait(handle)
        self.assertEqual((terminal["command"], terminal["read_kind"]), ("velocity-read", "velocity_parameters"))
        self.assertEqual(terminal["steps"][0]["tx"], "0103001D000395CD")
        self.assertEqual(self.port.writes[-1], b"@2 velocity read 1\n")
        self.assertIs(console.operations[102], handle)
        inspected = console.command("result", operation_id=102, timeout_s=.1)
        self.assertEqual(inspected["velocity_parameters"], terminal["velocity_parameters"])
        self.assertEqual(inspected["steps"], terminal["steps"])
        console.command("release", operation_id=102, timeout_s=.1)
        self.assertFalse(console.operations)
        self.assertFalse(handler.retained)
        self.port.handler = lambda i, command, args: encoded(reply(i, command, ok=False, result="invalid"))
        stale = console.command("result", operation_id=102, timeout_s=.1)
        self.assertFalse(stale["ok"])
        self.assertEqual(sum(line.split()[1] == b"velocity" for line in self.port.writes), 1)

    def test_velocity_parameter_pending_inspection_checks_kind(self):
        for kind in ("velocity_parameters", "state", None, [], True):
            with self.subTest(kind=kind):
                console = self.session(TypedSerial(admission_only=True))
                console.begin("velocity-read", timeout_s=.1)
                self.port.handler = lambda i, command, args: encoded(reply(i, command,
                    result="pending", operation_id=102, command_id=2, recovery=False,
                    capture_read=False, read_kind=kind))
                if kind == "velocity_parameters":
                    self.assertEqual(console.command("result", operation_id=102, timeout_s=.1)["result"], "pending")
                else:
                    self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), "kind")

    def test_velocity_parameter_raw_and_resolution_evidence_cannot_be_fabricated(self):
        mutations = (
            lambda r: r.update(configuration_generation=0),
            lambda r: r.update(configuration_generation=True),
            lambda r: r["velocity_parameters"].update(raw_speed=-1),
            lambda r: r["velocity_parameters"].update(raw_speed=True),
            lambda r: r["velocity_parameters"].update(raw_acceleration_time=51),
            lambda r: r["velocity_parameters"].update(raw_deceleration_time=65536),
            lambda r: r["velocity_parameters"].update(acceleration_time_in_range=False),
            lambda r: r["velocity_parameters"].update(deceleration_time_in_range=1),
            lambda r: r["velocity_parameters"].update(speed_signed_resolution=0),
            lambda r: r["velocity_parameters"].update(speed_scale_resolution=0),
            lambda r: r["velocity_parameters"].update(ramp_scale_resolution=0),
            lambda r: r["steps"][0].update(count=2),
            lambda r: r["steps"][0].update(tx="0103002000030401"),
        )
        for mutate in mutations:
            with self.subTest(mutate=mutate):
                console = self.session(TypedSerial(mutate))
                self.failed(lambda: console.command("velocity-read", timeout_s=.1), "typed-read")
                self.assertEqual(self.port.writes, [b"@1 version\n", b"@2 velocity read\n"])

    def test_velocity_parameter_unknown_words_and_delayed_closure_remain_raw(self):
        def unknown(r):
            r["steps"][0]["rx"] = "010306FFFF07D007D1E38F"
            r["velocity_parameters"].update(raw_speed=65535, raw_acceleration_time=2000,
                raw_deceleration_time=2001, deceleration_time_in_range=False)
            r["serviced_us"] = r["steps"][0]["delivered_us"] = r["deadline_us"] + 5000
        console = self.session(TypedSerial(unknown))
        result = console.command("velocity-read", timeout_s=.1)
        self.assertTrue(result["ok"])
        self.assertGreater(result["serviced_us"], result["deadline_us"])
        self.assertEqual(result["velocity_parameters"]["raw_speed"], 65535)
        self.assertFalse(result["velocity_parameters"]["deceleration_time_in_range"])

    def test_velocity_parameter_retained_generation_is_immutable(self):
        handler = TypedSerial()
        console = self.session(handler)
        handle = console.begin("velocity-read", timeout_s=.1)
        original = console.wait(handle)
        handler.retained[102] = {**original, "configuration_generation": 4}
        self.failed(lambda: console.command("result", operation_id=102, timeout_s=.1), "immutable")
        self.assertIs(handle.terminal, original)

    def test_velocity_parameter_campaign_selects_only_the_read_and_explicit_release(self):
        parsed = bench.arguments(["--port", "FAKE", "--log", "unused", "typed-read", "--kind", "velocity_parameters"])
        self.assertEqual(parsed.kind, "velocity_parameters")
        console = self.session(TypedSerial())
        bench.typed_read_campaign(console, kind="velocity_parameters", timeout_s=.1, address=1)
        self.assertEqual(sum(b"velocity read" in line for line in self.port.writes), 1)
        self.assertEqual(sum(line.split()[1] == b"result" for line in self.port.writes), 1)
        self.assertEqual(sum(line.split()[1] == b"release" for line in self.port.writes), 1)
        self.assertFalse(console.operations)

    def test_state_decoder_rejects_fabricated_polarity_units_and_unknown_bits(self):
        mutations = (lambda r: r["state_blocks"][0].update(enabled=True),
                     lambda r: r["state_blocks"][0].update(unknown_motion_bits=0),
                     lambda r: r["state_blocks"][1].update(inputs=[False] * 4),
                     lambda r: r["state_blocks"][2].update(raw_encoder_counts=1),
                     lambda r: r["state_blocks"][2].update(raw_position=0x12345678),
                     lambda r: r["state_blocks"][2].update(speed_unit_resolution=0))
        for mutate in mutations:
            with self.subTest(mutate=mutate):
                console = self.session(TypedSerial(mutate))
                self.failed(lambda: console.command("read-state", address=1, timeout_s=0.1), "typed-read state")
                self.assertEqual(self.port.writes[-1], b"@2 read state 1\n")

    def test_state_unknown_configuration_and_alarm_remain_raw(self):
        def mutate(r):
            first = r["steps"][0]
            data = bytes.fromhex("01030E00048011A5F5000312345678FFFF")
            first["rx"] = (data + bench.wire_crc(data).to_bytes(2, "little")).hex()
            r["state_blocks"][0].update(raw_alarm=4, alarm_known=False)
            r["decode_config"].update(operation_id=0, word_order_known=False, word_order=0, algorithm_known=False, algorithm=1)
            for value in r["state_blocks"]:
                value["config_operation_id"] = 0
            r["state_blocks"][2].update(pair_known=False, raw_position=0, position_source=0, word_order_resolution=9, position_source_resolution=10)
        console = self.session(TypedSerial(mutate))
        result = console.command("read-state", address=1, timeout_s=0.1)
        self.assertTrue(result["ok"])
        self.assertEqual(result["state_blocks"][0]["raw_alarm"], 4)
        self.assertFalse(result["state_blocks"][2]["pair_known"])

    def test_state_failure_publishes_no_blocks(self):
        def failed(r, blocks):
            r.update(ok=False, state="failed", outcome="transport_error", status="ILLEGAL_VALUE", detail=11, completed_steps=0)
            r["steps"][0].update(event=1, status="ILLEGAL_VALUE", detail=11, qualified=False, earliest_us=0, latest_us=0,
                                 rx="", received_length=0, execution_unknown=True)
            r["state_blocks"] = r["state_blocks"][:blocks]
        console = self.session(TypedSerial(lambda r: failed(r, 0)))
        result = console.command("read-state", address=1, timeout_s=0.1)
        self.assertFalse(result["ok"])
        self.assertEqual(result["state_blocks"], [])
        console = self.session(TypedSerial(lambda r: failed(r, 2)))
        with self.assertRaisesRegex(bench.BenchError, "only a complete read publishes blocks"):
            console.command("read-state", address=1, timeout_s=0.1)

    def test_action_invalidation_retains_raw_but_invalidates_current_cache(self):
        item = cached_state(2)
        original = copy.deepcopy(item["state_blocks"][0]["value"])
        item["state_blocks"][0].update(invalidated_us=2100, current=False, fresh=False)
        item.update(alarms="unknown", state="unknown")
        bench.Console._check_cached_state(item)
        self.assertEqual(item["state_blocks"][0]["value"], original)
        for invalid in (None, True, -1, 5001):
            bad = copy.deepcopy(item); bad["state_blocks"][0]["invalidated_us"] = invalid
            with self.assertRaises(bench.BenchError): bench.Console._check_cached_state(bad)
        item["state_blocks"][0].update(current=True, fresh=True)
        with self.assertRaises(bench.BenchError): bench.Console._check_cached_state(item)
        item["state_blocks"][0].update(invalidated_us=999)
        item.update(alarms="clear", state="observed")
        bench.Console._check_cached_state(item)

    def test_cached_state_separate_ages_unknown_alarms_and_generation(self):
        item = cached_state(2)
        bench.Console._check_cached_state(item)
        item["state_blocks"][0]["value"].update(raw_alarm=4, alarm_known=False)
        item["alarms"] = "present"
        bench.Console._check_cached_state(item)
        item["state_blocks"][0]["value"].update(raw_alarm=0xBEEF)
        item["alarms"] = "unknown"
        bench.Console._check_cached_state(item)
        item["state_blocks"][0]["value"].update(alarm_flag=True, raw_motion=0x8019)
        item["alarms"] = "present"
        bench.Console._check_cached_state(item)
        item.update(stale_after_ms=2, communication="stale", state="unknown", alarms="unknown")
        for block in item["state_blocks"]:
            block["fresh"] = block["age_us"] <= 2000
        bench.Console._check_cached_state(item)
        item["selected_generation"] = 10
        item["communication"] = "unknown"
        for block in item["state_blocks"]:
            block.update(current=False, fresh=False)
        item["state_blocks"][2].update(current_config_operation_id=0, interpretation_current=False)
        bench.Console._check_cached_state(item)

    def test_cached_state_rejects_rejuvenation_and_readiness_claims(self):
        mutations = (lambda r: r["state_blocks"][0].update(age_us=0),
                     lambda r: r["state_blocks"][1].update(last_success_us=5000),
                     lambda r: r["state_blocks"][2].update(generation=10),
                     lambda r: r.update(readiness="ready"),
                     lambda r: r.update(alarms="present"),
                     lambda r: r.update(communication_generation=10),
                     lambda r: r.update(atomic_snapshot=True))
        for mutate in mutations:
            item = cached_state(2); mutate(item)
            with self.assertRaises(bench.BenchError):
                bench.Console._check_cached_state(item)

    def test_cached_state_rejects_corrupt_raw_decode_schema(self):
        mutations = (
            lambda r: r["state_blocks"][0]["value"].update(enabled=True),
            lambda r: r["state_blocks"][0]["value"].update(unknown_motion_bits=0),
            lambda r: r["state_blocks"][0]["value"].update(block=False),
            lambda r: r["state_blocks"][0]["value"].update(raw_alarm=True),
            lambda r: r["state_blocks"][0]["value"].pop("alarm_flag"),
            lambda r: r["state_blocks"][1]["value"].update(inputs=[1, False, True, False]),
            lambda r: r["state_blocks"][1]["value"].update(unknown_input_bits=0),
            lambda r: r["state_blocks"][2]["value"].update(raw_encoder_counts=42),
            lambda r: r["state_blocks"][2]["value"].update(position_words=[False, 1]),
            lambda r: r["state_blocks"][2]["value"].update(raw_position=123),
            lambda r: r["state_blocks"][2]["value"].update(position_source=True),
            lambda r: r["state_blocks"][2]["value"].update(position_source_resolution=10),
            lambda r: r["state_blocks"][2]["value"].update(speed_unit_resolution=0),
            lambda r: r["state_blocks"][2]["value"].update(config_operation_id=False),
            lambda r: r["state_blocks"][2].update(current_config_operation_id=True),
            lambda r: r["state_blocks"][2].update(interpretation_current=False))
        for command in ("status", "health"):
            for mutate in mutations:
                with self.subTest(command=command, mutate=mutate):
                    item = cached_state(2, command); mutate(item)
                    with self.assertRaises(bench.BenchError):
                        bench.Console._check_cached_state(item)

    def test_corrupt_cached_state_stops_session_without_replay(self):
        def handler(request_id, command, args):
            if command == "status":
                item = cached_state(request_id, command)
                item["state_blocks"][0]["value"].pop("alarm_flag")
                return encoded(item)
            return Serial.normal(request_id, command, args)
        console = self.session(handler)
        self.failed(lambda: console.command("status", timeout_s=0.1), "decoded field differs")
        self.assertEqual(self.port.writes, [b"@1 version\n", b"@2 status\n"])

    def test_cached_feedback_retains_old_configuration_without_promoting_interpretation(self):
        item = cached_state(2)
        item["state_blocks"][2].update(current_config_operation_id=91, interpretation_current=False)
        bench.Console._check_cached_state(item)
        item["state_blocks"][2]["interpretation_current"] = True
        with self.assertRaises(bench.BenchError):
            bench.Console._check_cached_state(item)

    def test_monitor_arguments_are_bounded_before_any_send(self):
        console = self.session()
        for request in (True, (99, 1), (100, 0), (100, 1001), (60001, 1), (True, 1), [100, 1]):
            with self.subTest(request=request), self.assertRaises(ValueError):
                console.begin("monitor", monitor=request)
        self.assertEqual(len(self.port.writes), 1)

    def test_stationary_state_health_campaign_uses_explicit_reads_and_retention(self):
        typed = TypedSerial()
        latest = None
        def handler(request_id, command, args):
            nonlocal latest
            if command == "read" and args and args[0] == "state":
                latest = typed_terminal(request_id, "state")
            if command == "monitor":
                return encoded(reply(request_id, command, enabled=False, interval_ms=0, count=0, remaining=0,
                    operation_id=0, next_due_us=0, admitted=0, rejected=0, cancelled=0))
            if command in ("status", "health") and not args:
                cached = cached_state(request_id, command)
                if latest:
                    step = latest["steps"][0]
                    for block in cached["state_blocks"]:
                        block["operation_id"] = block["last_attempt_operation_id"] = latest["operation_id"]
                        block["observed_earliest_us"] = step["attempted_us"]
                        block["age_us"] = cached["now_us"] - step["attempted_us"]
                return encoded(cached)
            return typed(request_id, command, args)
        console = self.session(handler)
        bench.campaign(console, "state-health", count=2, interval_s=0.01, timeout_s=0.1, address=1)
        commands = [entry.decode().split()[1:] for entry in self.port.writes]
        self.assertEqual(commands.count(["read", "state", "1"]), 2)
        self.assertEqual(commands.count(["read", "config", "1"]), 1)
        self.assertEqual(len([command for command in commands if command[0] == "release"]), 3)
        self.assertFalse(typed.retained)

    def test_state_health_campaign_rejects_missing_old_or_corrupted_cache(self):
        for fault in ("missing", "old", "corrupt"):
            with self.subTest(fault=fault):
                typed = TypedSerial()
                latest = None
                def handler(request_id, command, args):
                    nonlocal latest
                    if command == "read" and args and args[0] == "state":
                        latest = typed_terminal(request_id, "state")
                    if command == "monitor":
                        return encoded(reply(request_id, command, enabled=False, interval_ms=0, count=0, remaining=0,
                            operation_id=0, next_due_us=0, admitted=0, rejected=0, cancelled=0))
                    if command in ("status", "health") and not args:
                        cached = cached_state(request_id, command)
                        if latest:
                            if fault == "missing":
                                return encoded(reply(request_id, command, uptime_ms=5, readiness="unknown"))
                            step = latest["steps"][0]
                            for block in cached["state_blocks"]:
                                block["operation_id"] = latest["operation_id"] - (fault == "old")
                                block["observed_earliest_us"] = step["attempted_us"]
                                block["age_us"] = cached["now_us"] - step["attempted_us"]
                            if fault == "corrupt":
                                cached["state_blocks"][2]["value"]["raw_speed"] ^= 1
                        return encoded(cached)
                    return typed(request_id, command, args)
                console = self.session(handler)
                with self.assertRaisesRegex(bench.BenchError, "does not match completed refresh"):
                    bench.campaign(console, "state-health", count=1, interval_s=0, timeout_s=0.1, address=1)
                self.assertEqual(len([entry for entry in self.port.writes if b"read state" in entry]), 1)

    def test_typed_invalid_evidence_never_releases_or_replays(self):
        mutations = (
            lambda r: r.update(read_kind="identity"),
            lambda r: r.update(generation=True),
            lambda r: r.update(target=0),
            lambda r: r.update(address=2),
            lambda r: r.update(completed_steps=4),
            lambda r: r.update(state="active"),
            lambda r: r["config"]["raw"].update(subdivision=1000),
            lambda r: r["config"]["known"].update(direction=False),
            lambda r: r["config"]["inputs"][0].update(level_known=True, level=False),
            lambda r: r["config"].update(encoder_scale_source=4),
            lambda r: r["active_serial"].update(baud=True),
            lambda r: r["steps"][1].update(first=0x17),
            lambda r: r["steps"][1].update(step=0),
            lambda r: r["steps"][1].update(earliest_us=2000),
            lambda r: r["steps"][0].update(tx="010300120002640E"),
            lambda r: r["steps"][0].update(rx=r["steps"][0]["rx"][:-2] + "00"),
            lambda r: r["steps"][0].update(received_length=38),
            lambda r: r["steps"][0].update(tx_accepted=9),
        )
        for mutate in mutations:
            with self.subTest(mutate=mutate):
                console = self.session(TypedSerial(mutate))
                self.failed(lambda: console.command("read-config", address=1, timeout_s=0.1),
                            "typed-read|result kind does not match retained operation")
                self.assertEqual(len(self.port.writes), 2)

    def test_typed_unknown_codes_and_zero_encoder_remain_successful_raw_reads(self):
        def future_codes(r):
            first = bytearray.fromhex(r["steps"][0]["rx"])
            first[3:5] = b"\xFF\xFF"
            first[-2:] = bench.wire_crc(first[:-2]).to_bytes(2, "little")
            r["steps"][0]["rx"] = first.hex()
            r["config"]["raw"]["direction"] = 65535
            r["config"]["known"]["direction"] = False
            encoder = bytearray.fromhex(r["steps"][4]["rx"])
            encoder[5:7] = b"\x00\x00"
            encoder[-2:] = bench.wire_crc(encoder[:-2]).to_bytes(2, "little")
            r["steps"][4]["rx"] = encoder.hex()
            r["config"]["raw"]["encoder_resolution"] = 0
            r["config"].update(encoder_resolution=6, encoder_scale_source=0)

        console = self.session(TypedSerial(future_codes), fragment=7)
        result = console.command("read-config", timeout_s=0.1)
        self.assertTrue(result["ok"])
        self.assertEqual(result["config"]["raw"]["direction"], 65535)
        self.assertEqual(result["config"]["raw"]["encoder_resolution"], 0)

    def test_typed_failed_partial_reply_is_retained_without_decoded_publication(self):
        def crc_failure(r):
            r.update(ok=False, state="failed", outcome="reply_error", status="CRC_ERROR", detail=6,
                     completed_steps=1, config=None)
            r["steps"] = r["steps"][:2]
            r["steps"][1].update(status="CRC_ERROR", detail=6, frame_error=6,
                                 rx=r["steps"][1]["rx"][:-2] + "00")

        console = self.session(TypedSerial(crc_failure), fragment=3)
        handle = console.begin("read-config", timeout_s=0.1)
        terminal = console.wait(handle)
        self.assertFalse(terminal["ok"])
        inspected = console.command("result", operation_id=102, timeout_s=0.1)
        self.assertEqual(inspected["steps"], terminal["steps"])
        self.assertIsNone(inspected["config"])
        console.command("release", operation_id=102, timeout_s=0.1)
        self.assertEqual(sum(line.split()[1] == b"read" for line in self.port.writes), 1)

    def test_typed_failed_control_events_preserve_partial_capture_and_uncertainty(self):
        for event, outcome in ((1, "transport_error"), (2, "cancelled"), (3, "deadline")):
            with self.subTest(event=event):
                def failed(r):
                    r.update(ok=False, state="failed", outcome=outcome, status="ILLEGAL_VALUE", detail=12,
                             completed_steps=0, config=None, serviced_us=25000)
                    r["steps"] = r["steps"][:1]
                    r["steps"][0].update(event=event, status="ILLEGAL_VALUE", detail=12,
                                         qualified=False, earliest_us=0, latest_us=0, delivered_us=25000,
                                         rx="010304", received_length=3, execution_unknown=True,
                                         transport_detail=17)

                console = self.session(TypedSerial(failed))
                terminal = console.command("read-config", timeout_s=0.1)
                self.assertFalse(terminal["ok"])
                self.assertEqual(terminal["steps"][0]["rx"], "010304")
                self.assertTrue(terminal["steps"][0]["execution_unknown"])

    def test_typed_final_on_time_closure_can_be_delivered_after_fixed_deadline(self):
        def delayed(r):
            r["serviced_us"] = r["deadline_us"] + 5000
            r["steps"][-1]["delivered_us"] = r["serviced_us"]

        for kind in ("identity", "config"):
            with self.subTest(kind=kind):
                console = self.session(TypedSerial(delayed))
                terminal = console.command("read-" + kind, timeout_s=0.1)
                self.assertGreater(terminal["serviced_us"], terminal["deadline_us"])
                self.assertTrue(terminal["ok"])

    def test_typed_failure_outcome_must_match_retained_step(self):
        def inconsistent(r):
            r.update(ok=False, state="failed", outcome="cancelled", status="ILLEGAL_VALUE", detail=12,
                     completed_steps=0, config=None)
            r["steps"] = r["steps"][:1]
            r["steps"][0].update(status="CRC_ERROR", detail=6, frame_error=6,
                                 rx=r["steps"][0]["rx"][:-2] + "00")

        console = self.session(TypedSerial(inconsistent))
        self.failed(lambda: console.command("read-config", timeout_s=0.1), "failure outcome")
        self.assertEqual(len(self.port.writes), 2)

    def test_typed_campaign_arguments_select_explicit_kind_without_port_access(self):
        parsed = bench.arguments(["--port", "FAKE", "--log", "unused.jsonl", "typed-read", "--kind", "config"])
        self.assertEqual((parsed.mode, parsed.kind, parsed.count, parsed.interval), ("typed-read", "config", 1, 0))

    def test_typed_retained_result_rejects_changed_target_and_pending_kind(self):
        handler = TypedSerial()
        console = self.session(handler)
        handle = console.begin("read-identity", timeout_s=0.1)
        terminal = console.wait(handle)
        handler.retained[102] = {**terminal, "generation": 10}
        self.failed(lambda: console.command("result", operation_id=102, timeout_s=0.1), "immutable")
        for read_kind in (None, "config", [], True):
            with self.subTest(read_kind=read_kind):
                handler = TypedSerial(admission_only=True)
                console = self.session(handler)
                console.begin("read-identity", timeout_s=0.1)
                self.port.handler = lambda i, command, args: encoded(reply(
                    i, command, result="pending", operation_id=102, command_id=2,
                    recovery=False, capture_read=False, read_kind=read_kind))
                self.failed(lambda: console.command("result", operation_id=102, timeout_s=0.1), "kind")

    def test_typed_campaign_reads_inspects_releases_once_per_kind(self):
        console = self.session(TypedSerial(), fragment=9)
        bench.campaign(console, "typed-read", count=1, interval_s=0, timeout_s=0.1, address=1)
        bus_commands = [line for line in self.port.writes if line.split()[1] == b"read"]
        self.assertEqual(len(bus_commands), 2)
        self.assertIn(b"read identity 1", bus_commands[0])
        self.assertIn(b"read config 1", bus_commands[1])
        for name in (b"result", b"release"):
            self.assertEqual(sum(line.split()[1] == name for line in self.port.writes), 2)
        self.assertFalse(console.operations)
        summary = self.events[-1]
        self.assertTrue(summary["ok"])
        self.assertEqual(summary["reads_passed"], 2)

    def test_capture_read_fragmented_retained_and_released(self):
        console = self.session(fragment=1)
        handle = console.begin("capture-read", address=1, timeout_s=0.1)
        terminal = console.wait(handle)
        self.assertEqual(terminal["rx_bytes"], 37)
        self.assertIsNone(terminal["raw_model"])
        self.port.handler = lambda i, cmd, args: encoded({
            **terminal, "type": "reply", "id": i, "command": cmd, "recovery": False})
        inspected = console.command("result", operation_id=handle.operation_id, timeout_s=0.1)
        self.assertEqual(inspected["rx_hex"], terminal["rx_hex"])
        self.port.handler = Serial.normal
        console.command("release", operation_id=handle.operation_id, timeout_s=0.1)
        self.assertTrue(handle.released)
        self.assertEqual(sum(b"capture-read" in value for value in self.port.writes), 1)

    def test_capture_read_rejects_invalid_window_raw_frames_and_kind(self):
        for change in ({"register_start": 0}, {"register_count": 15}, {"register_count": True},
                       {"capture_read": False}, {"recovery": True}, {"raw_model": 60}, {"identity": "responder_only"},
                       {"rx_bytes": 7}, {"tx_bytes": 7}, {"tx_hex": "01030130001045F4"},
                       {"tx_hex": "010300000001840A"}, {"rx_hex": "010302003CB855"},
                       {"rx_hex": "010320" + "00" * 32 + "927B"}, {"tx_hex": "01 030130001045F5"},
                       {"type": "probe"}, {"read_kind": "config"}):
            with self.subTest(change=change):
                console = self.session()
                def handler(i, cmd, args):
                    accepted, terminal = map(json.loads, Serial.normal(i, cmd, args).splitlines())
                    return encoded(accepted) + encoded({**terminal, **change})
                self.port.handler = handler
                self.failed(lambda: console.command("capture-read", timeout_s=0.1),
                            "inconsistent|result evidence|sequence is invalid|result kind does not match retained operation")

    def test_experiment_read_words_exception_and_release(self):
        console = self.session()
        handle = console.begin("experiment-read", address=1, timeout_s=0.1)
        terminal = console.wait(handle)
        self.assertEqual((terminal["words"], terminal["exception_code"]), ([200, 50], None))
        console.command("release", operation_id=handle.operation_id, timeout_s=0.1)
        self.assertTrue(handle.released)
        self.assertEqual(sum(b"experiment-read" in value for value in self.port.writes), 1)
        # A device exception keeps its raw code and publishes no words.
        def rejected(i, cmd, args):
            if cmd != "experiment-read":
                return Serial.normal(i, cmd, args)
            accepted, terminal = map(json.loads, Serial.normal(i, cmd, args).splitlines())
            return encoded(accepted) + encoded({**terminal, "ok": False, "codec": "EXCEPTION", "detail": 2,
                "frame_error": 10, "outcome": "device_rejected", "rx_bytes": 5, "rx_hex": "018302C0F1",
                "words": None, "exception_code": 2})
        console = self.session()
        self.port.handler = rejected
        terminal = console.command("experiment-read", timeout_s=0.1)
        self.assertEqual((terminal["ok"], terminal["words"], terminal["exception_code"]), (False, None, 2))

    def test_experiment_read_rejects_wrong_window_frames_words_and_kind(self):
        for change in ({"register_start": 0x0122}, {"register_count": 1}, {"experiment_read": False},
                       {"experiment_read": "yes"}, {"decision": "D4"}, {"capture_read": True}, {"recovery": True},
                       {"raw_model": 60}, {"identity": "responder_only"}, {"confidence": "none"},
                       {"words": [200, 51]}, {"words": None}, {"words": [200]}, {"exception_code": 2},
                       {"tx_hex": "0103003B0001F5C7"}, {"tx_hex": "010301220002642D"},
                       {"rx_hex": "01030400000000FA33"}, {"rx_hex": "01030400C80032FA19"},
                       {"rx_bytes": 7}, {"type": "probe"}, {"read_kind": "config"}):
            with self.subTest(change=change):
                console = self.session()
                def handler(i, cmd, args):
                    accepted, terminal = map(json.loads, Serial.normal(i, cmd, args).splitlines())
                    return encoded(accepted) + encoded({**terminal, **change})
                self.port.handler = handler
                self.failed(lambda: console.command("experiment-read", timeout_s=0.1),
                            "inconsistent|result evidence|sequence is invalid|does not match retained operation")

    def test_read_exception_examples_are_checked_and_released(self):
        for code, frame in (("3", "0103001C000145CC"), ("5", "010300200020" "45D8"), ("6", "010300270001" "3401")):
            with self.subTest(code=code):
                self.assertEqual(bench._evidence.exception_read_request(1, {"3": "empty_address", "5": "read_count",
                                 "6": "write_only"}[code]).hex().upper(), frame)
                retained = {}
                def handler(i, cmd, args):
                    if cmd == "result":
                        return encoded({**retained[int(args[0])], "type": "reply", "id": i, "command": "result"})
                    response = Serial.normal(i, cmd, args)
                    if cmd == "read":
                        terminal = json.loads(response.splitlines()[1]); retained[terminal["operation_id"]] = terminal
                    return response
                console = self.session()
                self.port.handler = handler
                handle = console.begin("read-exception", host_args=(code,), address=1, timeout_s=0.1)
                terminal = console.wait(handle)
                self.assertEqual((terminal["reply"], terminal["exception_code"], terminal["documented"]),
                                 ("exception", int(code), True))
                self.assertEqual(self.port.writes[-1].decode().split()[1:], ["read", "exception", code, "1"])
                inspected = console.command("result", operation_id=handle.operation_id, timeout_s=0.1)
                self.assertTrue(inspected["exception_read"])
                console.command("release", operation_id=handle.operation_id, timeout_s=0.1)
                self.assertTrue(handle.released)
        parsed = bench.arguments(["--port", "FAKE", "--log", "unused", "--address", "2", "read-exception", "5"])
        self.assertEqual((parsed.mode, parsed.code, parsed.address), ("read-exception", "5", 2))
        console = self.session()
        writes = len(self.port.writes)
        for args in (None, (), ("4",), ("3", "1"), (3,)):
            with self.subTest(args=args), self.assertRaisesRegex(ValueError, "documented code 3, 5 or 6"):
                console.begin("read-exception", host_args=args, timeout_s=0.1)
        self.assertEqual(len(self.port.writes), writes)
        # Another code is kept and marked undocumented; a normal reply of the
        # requested size is classified without values; no reply is not ok.
        def other(i, cmd, args):
            if cmd != "read": return Serial.normal(i, cmd, args)
            accepted, terminal = map(json.loads, Serial.normal(i, cmd, args).splitlines())
            rx = bytes((1, 0x83, 4)); rx += bench.wire_crc(rx).to_bytes(2, "little")
            return encoded(accepted) + encoded({**terminal, "detail": 4, "exception_code": 4,
                                                "documented": False, "rx_hex": rx.hex()})
        def normal(i, cmd, args):
            if cmd != "read": return Serial.normal(i, cmd, args)
            accepted, terminal = map(json.loads, Serial.normal(i, cmd, args).splitlines())
            rx = bytes((1, 3, 2, 0, 7)); rx += bench.wire_crc(rx).to_bytes(2, "little")
            return encoded(accepted) + encoded({**terminal, "codec": "OK", "detail": 0, "outcome": "success",
                "rx_bytes": 7, "rx_hex": rx.hex(), "reply": "normal_reply", "exception_code": None,
                "documented": None, "byte_count": 2})
        def none(i, cmd, args):
            if cmd != "read": return Serial.normal(i, cmd, args)
            accepted, terminal = map(json.loads, Serial.normal(i, cmd, args).splitlines())
            return encoded(accepted) + encoded({**terminal, "ok": False, "transport": "TIMEOUT", "codec": "NOT_CHECKED",
                "detail": 0, "outcome": "timeout", "execution_unknown": True, "rx_bytes": 0, "rx_hex": "",
                "reply": "none", "exception_code": None, "documented": None})
        for handler, expected in ((other, (True, "exception", False)), (normal, (True, "normal_reply", None)),
                                  (none, (False, "none", None))):
            with self.subTest(handler=handler.__name__):
                console = self.session()
                self.port.handler = handler
                terminal = console.command("read-exception", host_args=("3",), timeout_s=0.1)
                self.assertEqual((terminal["ok"], terminal["reply"], terminal["documented"]), expected)

    def test_read_exception_rejects_inconsistent_terminals(self):
        for change in ({"request": "read_count"}, {"documented_code": 5}, {"register_start": 0x1D},
                       {"register_count": 2}, {"exception_read": False}, {"capture_read": True},
                       {"experiment_read": True}, {"raw_model": 60}, {"identity": "responder_only"},
                       {"confidence": "none"}, {"reply": "normal_reply"}, {"reply": "none"},
                       {"exception_code": None}, {"documented": False}, {"byte_count": 2},
                       {"codec": "OK"}, {"detail": 0}, {"outcome": "success"}, {"rx_bytes": 7},
                       {"tx_hex": "0103001D0001" "140C"}, {"rx_hex": "0183050133"}, {"ok": False},
                       {"type": "probe"}, {"read_kind": "config"}, {"address": 2}):
            with self.subTest(change=change):
                console = self.session()
                def handler(i, cmd, args):
                    if cmd != "read": return Serial.normal(i, cmd, args)
                    accepted, terminal = map(json.loads, Serial.normal(i, cmd, args).splitlines())
                    return encoded(accepted) + encoded({**terminal, **change})
                self.port.handler = handler
                self.failed(lambda: console.command("read-exception", host_args=("3",), address=1, timeout_s=0.1),
                            "read-exception|inconsistent|result evidence|sequence is invalid|does not match")

    def test_experiment_read_window_is_the_only_traffic_exception(self):
        self.assertTrue(bench.traffic_window_allowed("ess_rs", 3, 0x003B, 2, b""))
        for first, count in ((0x003B, 1), (0x003C, 1), (0x003A, 2), (0x003B, 3)):
            self.assertFalse(bench.traffic_window_allowed("ess_rs", 3, first, count, b""))
        self.assertFalse(bench.traffic_window_allowed("ess_rs", 6, 0x003B, 1, b""))

    def test_capture_read_pending_inspection_cannot_change_kind(self):
        for command in ("probe", "capture-read"):
            with self.subTest(command=command):
                def handler(i, cmd, args):
                    if cmd == command:
                        return Serial.normal(i, cmd, args).splitlines()[0] + b"\n"
                    return encoded(reply(i, cmd, command_id=2, operation_id=102,
                                         result="pending", recovery=False,
                                         capture_read=command != "capture-read"))
                console = self.session()
                self.port.handler = handler
                handle = console.begin(command, timeout_s=0.1)
                self.failed(lambda: console.command("result", operation_id=handle.operation_id,
                                                    timeout_s=0.1), "kind does not match")

    def test_capture_read_and_probe_share_retained_quota(self):
        console = self.session()
        handles = []
        for index in range(bench.MAX_PROBES):
            handle = console.begin("probe" if index % 2 else "capture-read", timeout_s=0.1)
            console.wait(handle)
            handles.append(handle)
        console.command("release", operation_id=handles[0].operation_id, timeout_s=0.1)
        replacement = console.begin("capture-read", timeout_s=0.1)
        console.wait(replacement)
        self.assertEqual(len(console.operations), 8)
        self.failed(lambda: console.begin("capture-read", timeout_s=0.1), "retained result quota")

    def test_capture_read_campaign_and_loaded_campaign_are_finite(self):
        console = self.load_session()
        bench.campaign(console, "capture-read", count=1, interval_s=0, timeout_s=0.1)
        bench.campaign(console, "load", count=3, interval_s=0, timeout_s=0.1,
                       load=(2000, 5000, 128), read_command="capture-read")
        commands = [value.split()[1] for value in self.port.writes]
        self.assertEqual(commands.count(b"capture-read"), 4)
        self.assertEqual(commands.count(b"release"), 4)
        self.assertNotIn(b"probe", commands)
        self.assertEqual(self.events[-1]["read_command"], "capture-read")

    def test_capture_read_failure_stops_without_retry_or_recovery(self):
        console = self.session()
        def handler(i, cmd, args):
            if cmd != "capture-read":
                return Serial.normal(i, cmd, args)
            accepted, terminal = map(json.loads, Serial.normal(i, cmd, args).splitlines())
            terminal.update(ok=False, outcome="transport_error", transport="RX_ERROR", codec="NOT_CHECKED")
            return encoded(accepted) + encoded(terminal)
        self.port.handler = handler
        with self.assertRaisesRegex(bench.BenchError, "probe failed"):
            bench.campaign(console, "capture-read", count=1, interval_s=0, timeout_s=0.1)
        commands = [value.split()[1] for value in self.port.writes]
        self.assertEqual(commands, [b"version", b"stats", b"capture-read", b"release"])

    def test_capture_read_arguments_and_cached_config(self):
        prefix = ["--port", "unused", "--log", "unused.jsonl"]
        self.assertEqual(bench.arguments(prefix + ["capture-read"]).count, 1)
        loaded = bench.arguments(prefix + ["load", "--capture-read", "--count", "3"])
        self.assertTrue(loaded.capture_read)
        self.assertEqual(loaded.count, 3)
        console = self.session()
        self.assertTrue(console.command("config", timeout_s=0.1)["ok"])
        self.assertEqual(self.port.writes[-1], b"@2 config\n")

    def test_wire_crc_matches_preserved_vendor_example(self):
        self.assertEqual(bench.wire_crc(bytes.fromhex("010300230001")), 0xC075)
        self.assertEqual(bench.wire_crc(bytes.fromhex("010302003CB855")), 0)

    def test_startup_requires_complete_bounded_lines(self):
        console = self.session(identify=False)
        self.port.input.extend(b"rst:0x1\n" + encoded({"type": "boot"}))
        console.drain_startup(0.02)
        console.identify(timeout_s=0.1)
        self.assertTrue(console.identified)
        with self.assertRaises(bench.BenchError):
            console.drain_startup(0.02)

    def test_incomplete_startup_is_not_discarded(self):
        console = self.session(identify=False)
        self.port.input.extend(b"half boot line")
        self.failed(lambda: console.drain_startup(0.01), "incomplete line")
        self.assertEqual(self.port.writes, [])

    INHERITED = {"type": "move", "profile": "ess_rs", "id": 2, "command": "move-relative", "command_id": 2,
                 "operation_id": 668, "ok": True, "state": "succeeded", "outcome": "success"}

    def inherited_session(self, line, split):
        """Wired bench 18 U1: an earlier session's move ends while this one runs;
        its line starts after the first reply and ends before the second one
        (the firmware writes whole lines, so replies never split it)."""
        calls = iter((lambda normal: normal + line[:split], lambda normal: line[split:] + normal))

        def handler(request_id, command, args):
            return next(calls, lambda normal: normal)(Serial.normal(request_id, command, args))
        return self.session(handler, identify=False)

    def test_inherited_terminal_is_routed_across_replies(self):
        line = encoded(self.INHERITED)
        console = self.inherited_session(line, 40)
        console.inherit(2, "move-relative", 668)
        console.drain_startup(0.01)
        console.identify(timeout_s=0.1)  # A partial line follows the version reply.
        self.assertTrue(console.command("status", timeout_s=0.1)["ok"])
        self.assertEqual(self.port.writes, [b"@1 version\n", b"@3 status\n"])  # ID 2 stays the earlier session's.
        self.assertEqual(console.wait_inherited(668, timeout_s=0.01), self.INHERITED)
        self.assertEqual([e["response"] for e in self.events if e["event"] == "inherited"], [self.INHERITED])
        self.port.input.extend(line)
        self.failed(lambda: console.command("health", timeout_s=0.1), "duplicate inherited terminal")

    def test_partial_line_without_an_inherited_operation_still_fails(self):
        console = self.inherited_session(encoded(self.INHERITED), 40)
        self.failed(lambda: console.identify(timeout_s=0.1), "incomplete trailing")

    def test_inherited_terminal_during_startup_and_absent(self):
        console = self.session(identify=False)
        console.inherit(2, "move-relative", 668)
        console.inherit(5, "move-absolute", 670)
        self.port.input.extend(encoded(self.INHERITED))
        console.drain_startup(0.01)
        console.identify(timeout_s=0.1)
        self.assertEqual(console.wait_inherited(668, timeout_s=0.01)["operation_id"], 668)
        self.assertIsNone(console.wait_inherited(670, timeout_s=0.05))
        with self.assertRaisesRegex(bench.BenchError, "before the first command"):
            console.inherit(7, "move-relative", 671)

    def test_inherited_terminal_must_match_its_operation(self):
        console = self.session(identify=False)
        console.inherit(2, "move-relative", 668)
        with self.assertRaises(ValueError):
            console.inherit(2, "move-absolute", 669)  # Same request ID.
        with self.assertRaises(ValueError):
            console.inherit(3, "status", 669)  # Not an operation command.
        self.port.input.extend(encoded(dict(self.INHERITED, type="read")))
        self.failed(lambda: console.drain_startup(0.01), "does not match its operation")

    def test_unrelated_line_is_not_taken_as_inherited(self):
        console = self.session(identify=False)
        console.inherit(2, "move-relative", 668)
        self.port.input.extend(encoded(dict(self.INHERITED, operation_id=669)))
        self.failed(lambda: console.drain_startup(0.01), "unexpected structured reply")

    def test_probe_requires_identified_firmware(self):
        console = self.session(identify=False)
        with self.assertRaises(bench.BenchError):
            console.command("probe")
        self.assertEqual(self.port.writes, [])

    def test_wrong_firmware_stops_before_probe(self):
        console = self.session(lambda i, cmd, _: encoded(reply(i, cmd, product="Other",
                                                            protocol=1)), identify=False)
        self.failed(lambda: console.identify(timeout_s=0.1), "not the supported")
        self.assertEqual(len(self.port.writes), 1)

    def test_only_whitelisted_commands_and_valid_addresses(self):
        console = self.session()
        for command, address in (("probe\nreset", None), ("motor_reset", None),
                                 ("probe", 0), ("probe", 248), ("probe", True),
                                 ("status", 1)):
            with self.assertRaises(ValueError):
                console.command(command, address=address)
        self.assertEqual(len(self.port.writes), 1)

    def test_timeout_does_not_retry(self):
        console = self.session()
        self.port.handler = lambda *_: b""
        self.failed(lambda: console.command("probe", timeout_s=0.02), "deadline expired")
        self.assertEqual(self.port.writes, [b"@1 version\n", b"@2 probe\n"])

    def test_missing_probe_terminal_does_not_retry(self):
        console = self.session()
        self.port.handler = lambda i, cmd, _: encoded(reply(i, cmd, result="accepted", address=1))
        self.failed(lambda: console.command("probe", timeout_s=0.02), "deadline expired")
        self.assertEqual(len(self.port.writes), 2)

    def test_short_write_stops(self):
        console = self.session()
        self.port.short = True
        self.failed(lambda: console.command("probe", timeout_s=0.1), "short serial")

    def test_wrong_id_command_and_boolean_id(self):
        for fields in ({"id": 1}, {"id": True}, {"command": "health"}, {"ok": 1}):
            with self.subTest(fields=fields):
                console = self.session()
                self.port.handler = lambda i, cmd, _: encoded({**reply(i, cmd), **fields})
                self.failed(lambda: console.command("status", timeout_s=0.1), "does not match")

    def test_json_duplicate_keys_and_nonfinite_values(self):
        for content in (b'{"type":"reply","id":2,"id":2}\n',
                        b'{"x":NaN}\n', b'{"x":Infinity}\n', b'{broken}\n'):
            with self.subTest(content=content):
                console = self.session()
                self.port.handler = lambda *_: content
                self.failed(lambda: console.command("status", timeout_s=0.1), "malformed JSON")

    def test_wrong_profile_stops(self):
        console = self.session()
        self.port.handler = lambda i, cmd, _: encoded(reply(i, cmd, profile="other"))
        self.failed(lambda: console.command("status", timeout_s=0.1), "profile")

    def test_probe_address_matches_request_and_acceptance(self):
        for admission, terminal in ((2, 2), (True, 1), (248, 248), (1, 2), (1, True)):
            with self.subTest(admission=admission, terminal=terminal):
                console = self.session()
                self.port.handler = lambda i, cmd, _: (
                    encoded(reply(i, cmd, result="accepted", address=admission))
                    + encoded(reply(i, cmd, type="probe", address=terminal, ok=False)))
                self.failed(lambda: console.command("probe", address=1, timeout_s=0.1), "address")

    def test_probe_success_requires_consistent_evidence(self):
        for change in ({"transport": "NO_RESPONSE"}, {"codec": "EXCEPTION"},
                       {"outcome": "transport"}, {"execution_unknown": True},
                       {"raw_model": None}, {"raw_model": True}, {"raw_model": 65536},
                       {"tx_bytes": 0}, {"rx_bytes": 5}, {"rx_bytes": 7.0},
                       {"duration_us": None}, {"duration_us": True}, {"duration_us": -1},
                       {"timing_valid": False}, {"raw_truncated": True}, {"read_kind": "identity"}):
            with self.subTest(change=change):
                console = self.session()

                def malformed(i, cmd, args):
                    accepted, terminal = (json.loads(line) for line in Serial.normal(i, cmd, args).splitlines())
                    return encoded(accepted) + encoded({**terminal, **change})

                self.port.handler = malformed
                self.failed(lambda: console.command("probe", timeout_s=0.1), "result evidence|result kind")

    def test_probe_raw_frames_and_decoded_model_must_agree_before_release(self):
        # CRC-valid wrong-address, wrong-window and wrong-model vectors test
        # correlation independently of the parser's claimed OK disposition.
        for change in ({"rx_hex": "010302003C0000"},
                       {"rx_hex": "020302003CFC55"},
                       {"rx_hex": "0103020000B844"},
                       {"rx_hex": "010402003CB921"},
                       {"rx_hex": "010304003C5854"},
                       {"rx_hex": "010302003C"},
                       {"rx_hex": "010302003CB85500"},
                       {"rx_hex": "01 0302003CB855"},
                       {"tx_hex": "010300000001840B"},
                       {"tx_hex": "010300010001D5CA"},
                       {"tx_hex": None}, {"rx_hex": True},
                       {"register_start": 1}, {"register_count": 2},
                       {"register_start": False}, {"register_count": True},
                       {"identity": "exact_model"}):
            with self.subTest(change=change):
                console = self.session()
                def malformed(i, cmd, args):
                    accepted, terminal = map(json.loads, Serial.normal(i, cmd, args).splitlines())
                    return encoded(accepted) + encoded({**terminal, **change})
                self.port.handler = malformed
                self.failed(lambda: console.command("probe", address=1, timeout_s=.1),
                            "raw frame evidence")
                self.assertEqual(self.port.writes, [b"@1 version\n", b"@2 probe 1\n"])

    def test_successful_read_cannot_claim_parser_errors_or_omit_raw_evidence(self):
        for command in ("probe", "capture-read"):
            for key in ("detail", "frame_error", "tx_hex", "rx_hex"):
                for value in (None, True, 7):
                    with self.subTest(command=command, key=key, value=value):
                        console = self.session()
                        def malformed(i, cmd, args):
                            accepted, terminal = map(json.loads, Serial.normal(i, cmd, args).splitlines())
                            if value is None:
                                terminal.pop(key)
                            else:
                                terminal[key] = value
                            return encoded(accepted) + encoded(terminal)
                        self.port.handler = malformed
                        self.failed(lambda: console.command(command, address=1, timeout_s=.1),
                                    "result evidence|raw frame evidence")
                        self.assertEqual(len(self.port.writes), 2)

    def test_successful_probe_requires_current_confidence_and_native_window_fields(self):
        for key in ("confidence", "manufacturer_confirmed", "exact_model_confirmed",
                    "collision_excluded", "register_start", "register_count", "identity"):
            with self.subTest(key=key):
                console = self.session()
                def malformed(i, cmd, args):
                    accepted, terminal = map(json.loads, Serial.normal(i, cmd, args).splitlines())
                    terminal.pop(key)
                    return encoded(accepted) + encoded(terminal)
                self.port.handler = malformed
                self.failed(lambda: console.command("probe", timeout_s=.1),
                            "confidence|raw frame evidence")
                self.assertEqual(len(self.port.writes), 2)

    def test_probe_exception_remains_failure_without_replay(self):
        console = self.session()
        def exception(i, cmd, args):
            if cmd != "probe":
                return Serial.normal(i, cmd, args)
            accepted, terminal = map(json.loads, Serial.normal(i, cmd, args).splitlines())
            terminal.update(ok=False, codec="EXCEPTION", detail=2, frame_error=10,
                            outcome="reply_error", raw_model=None, rx_bytes=5,
                            rx_hex="018302C0F1", identity="unknown", confidence="responder_only")
            return encoded(accepted) + encoded(terminal)
        self.port.handler = exception
        terminal = console.command("probe", address=1, timeout_s=.1)
        self.assertFalse(terminal["ok"])
        self.assertEqual((terminal["codec"], terminal["detail"], terminal["confidence"]),
                         ("EXCEPTION", 2, "responder_only"))
        self.assertEqual(self.port.writes, [b"@1 version\n", b"@2 probe 1\n", b"@3 release 102\n"])

    def test_reply_in_time_survives_a_slow_evidence_write(self):
        # Soak of 14 December 2026: a 22 ms reply failed after the host stalled
        # for 5 s or more while recording it. The deadline bounds arrival only.
        console = self.session()
        recorded = console.emit

        def slow(event, **fields):
            recorded(event, **fields)
            if event == "reply":
                self.clock.now += 1.0

        console.emit = slow
        item = console.command("status", timeout_s=0.1)
        self.assertTrue(item["ok"])
        self.assertTrue(console.synchronized)
        self.assertEqual(self.events[-1]["event"], "complete")

    def test_background_file_writes_in_order_without_waiting_for_the_disk(self):
        release = threading.Event()

        class BlockingStream(io.StringIO):
            def write(self, text):
                release.wait(5)
                return super().write(text)

        stream = BlockingStream()
        out = bench.BackgroundFile(stream)
        for index in range(100):
            self.assertEqual(out.write("%d\n" % index), len("%d\n" % index))  # Returns while the disk blocks.
            out.flush()
        release.set()
        out.close()
        self.assertEqual(stream.getvalue(), "".join("%d\n" % index for index in range(100)))

    def test_background_file_latches_a_failed_write(self):
        class FailingStream(io.StringIO):
            def write(self, text):
                raise OSError("disk unavailable")

        out = bench.BackgroundFile(FailingStream())
        out.write("first\n")
        while out.error is None:
            time.sleep(0.001)
        with self.assertRaisesRegex(bench.BenchError, "no further work"):
            out.write("second\n")
        with self.assertRaisesRegex(bench.BenchError, "no further work"):
            out.close()
        # Evidence stops at the next record, as with a synchronous stream.
        evidence = bench.Evidence(out, Clock())
        with self.assertRaises(bench.BenchError):
            evidence("after_failure")
        self.assertTrue(evidence.exhausted)

    def test_background_file_keeps_slow_writes(self):
        clock = Clock()

        class SlowStream(io.StringIO):
            def write(self, text):
                clock.now += 2.0
                return super().write(text)

        out = bench.BackgroundFile(SlowStream(), clock=clock)
        out.write("line\n")
        out.close()
        self.assertEqual([(w["seconds"], w["bytes"]) for w in out.slow_writes()], [(2.0, 5)])
        with self.assertRaisesRegex(bench.BenchError, "closed"):
            out.write("late\n")

    def test_reply_read_in_time_survives_a_slow_line_record(self):
        # Diagnostic soak of 14 December 2026: recording a console line took up
        # to 4.7 s during parallel builds. Arrival is judged by the read.
        console = self.session(fragment=65536)
        recorded = console.emit

        def slow(event, **fields):
            recorded(event, **fields)
            if event == "line":
                self.clock.now += 1.0

        console.emit = slow
        item = console.command("status", timeout_s=0.1)
        self.assertTrue(item["ok"])
        self.assertTrue(console.synchronized)

    def test_late_reply_records_its_deadline_diagnostics(self):
        console = self.session()
        original_read = self.port.read
        late = [True]

        def late_read(limit):
            data = original_read(limit)
            if data and late[0]:  # Only the first read of the reply is late.
                late[0] = False
                self.clock.now += 0.2
            return data

        self.port.read = late_read
        self.failed(lambda: console.command("status", timeout_s=0.1), "deadline expired")
        expired = [e for e in self.events if e["event"] == "deadline_expired"]
        self.assertEqual(len(expired), 1)
        self.assertEqual(expired[0]["command"], "status")
        self.assertGreaterEqual(expired[0]["waited_s"], 0.1)
        self.assertEqual(expired[0]["since_input_s"], 0.0)  # Input was flowing: not device silence.

    def test_silent_device_records_waiting_deadline_diagnostics(self):
        console = self.session()
        self.port.handler = lambda *_: b""
        self.failed(lambda: console.command("probe", timeout_s=0.02), "deadline expired")
        expired = [e for e in self.events if e["event"] == "deadline_expired"]
        self.assertEqual([e["phase"] for e in expired], ["waiting"])
        self.assertIsNotNone(expired[0]["since_input_s"])  # The identify reply was the last input.

    def test_slow_evidence_write_adds_a_host_stall_record(self):
        clock = Clock()

        class SlowStream(io.StringIO):
            def write(self, text):
                if '"stalled"' in text:
                    clock.now += 2.0
                return super().write(text)

        stream = SlowStream()
        evidence = bench.Evidence(stream, clock)
        evidence("fast", value=1)
        evidence("stalled", value=2)
        records = [json.loads(line) for line in stream.getvalue().splitlines()]
        self.assertEqual([r["event"] for r in records], ["fast", "stalled", "host_stall"])
        self.assertEqual((records[2]["where"], records[2]["stalled_event"]), ("evidence", "stalled"))
        self.assertEqual((records[2]["encode_s"], records[2]["write_s"]), (0.0, 2.0))
        self.assertEqual(evidence.records, 3)

    def test_terminal_arriving_after_deadline_stops(self):
        console = self.session()
        original_read = self.port.read

        def late_read(limit):
            data = original_read(limit)
            if data:
                self.clock.now += 0.2
            return data

        self.port.read = late_read
        self.failed(lambda: console.command("status", timeout_s=0.1), "deadline expired")

    def test_probe_requires_acceptance_first(self):
        console = self.session()
        self.port.handler = lambda i, cmd, _: encoded(reply(i, cmd, type="probe"))
        self.failed(lambda: console.command("probe", timeout_s=0.1), "sequence is invalid")

    def test_rejected_probe_is_a_complete_reply(self):
        console = self.session()
        self.port.handler = lambda i, cmd, _: encoded(reply(i, cmd, ok=False, result="busy"))
        result = console.command("probe", timeout_s=0.1)
        self.assertFalse(result["ok"])
        self.assertTrue(console.synchronized)

    def test_duplicate_reply_and_partial_trailer(self):
        for tail in (encoded(reply(2, "status", uptime_ms=1000)), b'{"type":'):
            with self.subTest(tail=tail):
                console = self.session()
                self.port.handler = lambda i, cmd, _: encoded(reply(i, cmd, uptime_ms=1000)) + tail
                self.failed(lambda: console.command("status", timeout_s=0.1),
                            "duplicate|incomplete trailing")

    def test_pending_response_stops_before_another_send(self):
        console = self.session()
        self.port.input.extend(encoded(reply(1, "version")))
        self.failed(lambda: console.command("probe", timeout_s=0.1), "unsolicited")
        self.assertEqual(len(self.port.writes), 1)

    def test_panic_reset_and_boot_stop_active_session(self):
        for line in (b"Guru Meditation Error\n", b"rst:0x1\n", encoded({"type": "boot"})):
            with self.subTest(line=line):
                console = self.session()
                self.port.handler = lambda *_: line
                self.failed(lambda: console.command("probe", timeout_s=0.1),
                            "fault|does not match")

    def test_invalid_utf8_stops(self):
        console = self.session()
        self.port.handler = lambda *_: b"\xff\n"
        self.failed(lambda: console.command("status", timeout_s=0.1), "UTF-8")

    def test_line_and_total_byte_limits(self):
        for content in (b"x" * (bench.MAX_LINE + 1), b"noise\n" * (bench.MAX_INPUT // 6 + 1)):
            with self.subTest(length=len(content)):
                console = self.session()
                self.port.handler = lambda *_: content
                self.failed(lambda: console.command("status", timeout_s=0.1), "input limit")
                self.assertLessEqual(len(console.buffer), bench.MAX_LINE + 256)

    def test_request_ids_do_not_wrap(self):
        console = self.session()
        console.next_id = 0x100000000
        with self.assertRaisesRegex(bench.BenchError, "IDs exhausted"):
            console.command("probe")
        self.assertEqual(len(self.port.writes), 1)

    def test_device_uptime_regression_stops(self):
        console = self.session()
        console.command("status", timeout_s=0.1)
        self.port.handler = lambda i, cmd, _: encoded(reply(i, cmd, uptime_ms=3))
        self.failed(lambda: console.command("status", timeout_s=0.1), "uptime regressed")

    def test_stress_is_exactly_explicit_probes(self):
        console = self.session()
        bench.campaign(console, "stress", count=100, interval_s=0.01, timeout_s=0.1,
                       address=7, sleeper=self.clock.sleep)
        commands = [line.decode("ascii").strip().split()[1:] for line in self.port.writes]
        self.assertEqual(commands.count(["probe", "7"]), 100)
        self.assertEqual(commands.count(["health"]), 100)
        self.assertEqual(commands.count(["memory"]), 100)
        self.assertEqual(sum(parts[0] == "release" for parts in commands), 100)
        self.assertFalse(any(parts[0] in {"recover", "reset"} for parts in commands))
        self.assertEqual(self.events[-1]["event"], "summary")

    def test_watch_never_probes(self):
        console = self.session()
        bench.campaign(console, "watch", count=4, interval_s=0, timeout_s=0.1)
        commands = [line.decode("ascii").strip().split()[1] for line in self.port.writes]
        self.assertEqual(commands, ["version", "stats"] + ["status", "health", "memory"] * 4
                         + ["stats"])

    def test_failed_probe_stops_campaign_without_recovery(self):
        console = self.session()
        normal = self.port.handler

        def fail_probe(request_id, command, args):
            if command == "probe":
                return (encoded(reply(request_id, command, result="accepted", address=1))
                        + encoded(reply(request_id, command, type="probe", ok=False,
                                        address=1,
                                        transport="NO_RESPONSE", codec="NOT_RUN")))
            return normal(request_id, command, args)

        self.port.handler = fail_probe
        with self.assertRaisesRegex(bench.BenchError, "probe failed"):
            bench.campaign(console, "stress", count=5, interval_s=0, timeout_s=0.1)
        self.assertEqual(self.port.writes[-2:], [b"@3 probe 1\n", b"@4 release 103\n"])
        self.assertEqual(len(self.port.writes), 4)

    def test_evidence_contains_memory_and_unknown_readiness(self):
        console = self.session()
        stream = io.StringIO()
        console.emit = bench.Evidence(stream, self.clock)
        bench.campaign(console, "watch", count=1, interval_s=0, timeout_s=0.1)
        records = [json.loads(line) for line in stream.getvalue().splitlines()]
        responses = [row["response"] for row in records if row["event"] == "reply"]
        memory = next(row for row in responses if row["command"] == "memory")
        health = next(row for row in responses if row["command"] == "health")
        self.assertEqual(memory["psram_min"], 7990000)
        self.assertEqual(health["readiness"], "unknown")
        self.assertTrue(all("utc" in row and "elapsed_s" in row for row in records))

    def test_load_campaign_records_configuration_costs_and_memory(self):
        console = self.load_session()
        bench.campaign(console, "load", count=3, interval_s=0, timeout_s=0.1,
                       load=(2000, 5000, 128))
        commands = [line.decode("ascii").strip().split()[1:] for line in self.port.writes]
        expected = [["version"], ["load", "2000", "5000", "128"], ["stats"]]
        for operation in (104, 110, 116):
            expected += [["probe", "1"], ["release", str(operation)], ["status"],
                         ["health"], ["memory"], ["load"]]
        self.assertEqual(commands, expected + [["stats"]])
        summary = self.events[-1]
        self.assertTrue(summary["ok"])
        self.assertEqual(summary["probes_attempted"], 3)
        self.assertEqual(summary["probes_passed"], 3)
        self.assertEqual(summary["probes_failed"], 0)
        self.assertEqual(summary["latency_us"], {"min": 12345, "max": 12345, "mean": 12345})
        self.assertEqual(summary["last_load"]["capture_mode"], "timer")
        self.assertEqual(summary["last_load"]["capture_gap_max_us"], 10)
        self.assertEqual(summary["last_load"]["work_us"], 4000)
        self.assertEqual(summary["last_memory"]["internal_min"], 145000)

    def test_failed_load_probe_collects_cached_evidence_and_stops(self):
        console = self.load_session(probe_failure="TIMING_UNCERTAIN")
        with self.assertRaisesRegex(bench.BenchError, "TIMING_UNCERTAIN"):
            bench.campaign(console, "load", count=100, interval_s=0, timeout_s=0.1,
                           load=(2000, 5000, 128))
        commands = [line.decode("ascii").strip().split()[1] for line in self.port.writes]
        self.assertEqual(commands, ["version", "load", "stats", "probe", "release", "status",
                                    "health", "memory", "load", "stats"])
        summary = self.events[-1]
        self.assertFalse(summary["ok"])
        self.assertEqual(summary["probes_failed"], 1)
        self.assertEqual(summary["probes_passed"], 0)
        self.assertEqual(summary["load_settings"], (2000, 5000, 128))
        self.assertEqual(summary["last_load"]["owner_delay_us"], 5000)
        self.assertIn("TIMING_UNCERTAIN", summary["error"])

    def test_load_requires_complete_capture_diagnostics(self):
        for field in ("timer_callbacks", "sample_gap_limit_us", "capture_high_water", "sample_gap_exceeded"):
            invalid = (None, -1, True, 1.5, "1", 1 << 64) if field != "sample_gap_exceeded" else (None, 0, 1, "false")
            for value in invalid:
                with self.subTest(field=field, value=value):
                    console = self.load_session()
                    normal = self.port.handler

                    def malformed(i, command, args):
                        response = normal(i, command, args)
                        if command == "load":
                            item = json.loads(response)
                            if value is None:
                                del item[field]
                            else:
                                item[field] = value
                            response = encoded(item)
                        return response

                    self.port.handler = malformed
                    self.failed(lambda: console.command("load", timeout_s=0.1), field)

    def test_load_capture_diagnostics_require_consistent_counts_and_mode(self):
        for changed, error in (({"timer_callbacks": 201}, "callbacks exceed"),
                               ({"sample_gap_limit_us": 0}, "limit does not match"),
                               ({"capture_mode": "poll"}, "limit does not match")):
            with self.subTest(changed=changed):
                response = {**load_reply(1), **changed}
                with self.assertRaisesRegex(bench.BenchError, error):
                    bench.check_load_reply(response, (0, 0, 0))
        # Stopping timer capture need not erase its historical callback count.
        bench.check_load_reply({**load_reply(1), "capture_mode": "poll", "sample_gap_limit_us": 0}, None)

    def test_load_capture_gap_stops_campaign_but_keeps_diagnostics_inspectable(self):
        for read_command in ("probe", "capture-read"):
            for failed_snapshot in (1, 2):
                with self.subTest(read_command=read_command, failed_snapshot=failed_snapshot):
                    console = self.load_session()
                    normal = self.port.handler
                    snapshots = 0

                    def faulted(i, command, args):
                        nonlocal snapshots
                        response = normal(i, command, args)
                        if command == "load":
                            snapshots += 1
                            response = encoded({**json.loads(response),
                                                "sample_gap_exceeded": snapshots >= failed_snapshot})
                        return response

                    self.port.handler = faulted
                    with self.assertRaisesRegex(bench.BenchError, "capture sample gap exceeded"):
                        bench.campaign(console, "load", count=3, interval_s=0, timeout_s=0.1,
                                       load=(2000, 5000, 128), read_command=read_command)
                    summary = self.events[-1]
                    self.assertFalse(summary["ok"])
                    self.assertTrue(summary["last_load"]["sample_gap_exceeded"])
                    self.assertEqual(summary["probes_attempted"], failed_snapshot - 1)
                    commands = [line.split()[1] for line in self.port.writes]
                    self.assertEqual(commands.count(read_command.encode()), failed_snapshot - 1)
                    self.assertEqual(commands.count(b"load"), failed_snapshot)
                    self.assertNotIn(b"recover", commands)
                    self.assertNotIn(b"reset", commands)
                    self.assertTrue(console.synchronized)
                    self.assertTrue(console.command("load", timeout_s=0.1)["sample_gap_exceeded"])
                    self.assertTrue(console.command("stats", timeout_s=0.1)["ok"])
                    # Recovery remains a separate explicit operator action.
                    self.assertTrue(console.command("recover", timeout_s=0.1)["ok"])

    def test_load_cannot_pass_without_exercising_requested_work(self):
        for counters, error in (({"console_lines": 0, "console_dropped": 2}, "no complete lines"),
                                ({"work_iterations": 0, "console_lines": 0}, "no competing task")):
            with self.subTest(counters=counters):
                console = self.load_session()
                normal = self.port.handler

                def inactive(i, command, args):
                    response = normal(i, command, args)
                    if command == "load":
                        response = encoded({**json.loads(response), **counters})
                    return response

                self.port.handler = inactive
                with self.assertRaisesRegex(bench.BenchError, error):
                    bench.campaign(console, "load", count=1, interval_s=0,
                                   timeout_s=0.1, load=(2000, 5000, 128))
                self.assertEqual(self.events[-1]["probes_passed"], 1)
                self.assertFalse(self.events[-1]["ok"])
                self.assertEqual(self.port.writes[-1].split()[1], b"stats")

    def test_load_timeout_never_attempts_diagnostics_or_cleanup(self):
        console = self.load_session()
        normal = self.port.handler
        self.port.handler = lambda i, cmd, args: b"" if cmd == "probe" else normal(i, cmd, args)
        self.failed(lambda: bench.campaign(console, "load", count=100, interval_s=0,
                                           timeout_s=0.02, load=(5000, 20000, 256)), "deadline")
        self.assertEqual([line.decode("ascii").split()[1] for line in self.port.writes],
                         ["version", "load", "stats", "probe"])
        self.assertFalse(self.events[-1]["ok"])
        self.assertEqual(self.events[-1]["load_settings"], (5000, 20000, 256))

    def test_load_rejection_stops_before_any_probe(self):
        console = self.load_session()
        self.port.handler = lambda i, cmd, _: encoded(reply(i, cmd, ok=False, result="busy"))
        with self.assertRaisesRegex(bench.BenchError, "load failed"):
            bench.campaign(console, "load", count=2, interval_s=0, timeout_s=0.1,
                           load=(2000, 5000, 128))
        self.assertEqual(len(self.port.writes), 2)
        self.assertEqual(self.events[-1]["probes_attempted"], 0)
        self.assertFalse(self.events[-1]["ok"])

    def test_invalid_load_settings_never_send(self):
        for settings in (None, (), [0, 0, 0], (True, 0, 0), (-1, 0, 0), (5001, 0, 0),
                         (0, 20001, 0), (0, 0, 257), (0, 0, 2.5), (0, 0, "256")):
            with self.subTest(settings=settings):
                console = self.session()
                with self.assertRaises(ValueError):
                    bench.campaign(console, "load", count=1, interval_s=0,
                                   timeout_s=0.1, load=settings)
                self.assertEqual(len(self.port.writes), 1)
        console = self.session()
        with self.assertRaises(ValueError):
            console.command("probe", load=(0, 0, 0))
        with self.assertRaises(ValueError):
            bench.campaign(console, "stress", count=1, interval_s=0,
                           timeout_s=0.1, load=(0, 0, 0))
        self.assertEqual(len(self.port.writes), 1)

    def test_invalid_campaign_count_never_sends(self):
        for count in (True, 1.0, "1", None, 0, 1000001):
            with self.subTest(count=count):
                console = self.session()
                with self.assertRaises(ValueError):
                    bench.campaign(console, "stress", count=count, interval_s=0, timeout_s=0.1)
                self.assertEqual(len(self.port.writes), 1)

    def test_load_reply_requires_matching_settings_and_counters(self):
        for change in ({"workload_us": 1000}, {"owner_delay_us": True}, {"console_bytes": 257},
                       {"ready": False}, {"capture_mode": "driver"}, {"capture_mode": []},
                       {"capture_us": None}, {"capture_samples": True}, {"work_us": -1},
                       {"owner_gap_max_us": 2**64}, {"work_stack_free_bytes": 2.5}):
            with self.subTest(change=change):
                console = self.session()
                self.port.handler = lambda i, cmd, _: encoded({**load_reply(i), **change})
                self.failed(lambda: console.command("load", load=(0, 0, 0), timeout_s=0.1),
                            "load|capture")

    def test_load_configuration_change_stops_before_next_probe(self):
        console = self.load_session()
        normal = self.port.handler

        def changed(request_id, command, args):
            if command == "load" and not args:
                return encoded(load_reply(request_id, (0, 0, 0)))
            return normal(request_id, command, args)

        self.port.handler = changed
        with self.assertRaisesRegex(bench.BenchError, "configuration does not match"):
            bench.campaign(console, "load", count=100, interval_s=0, timeout_s=0.1,
                           load=(2000, 5000, 128))
        commands = [line.decode("ascii").split()[1] for line in self.port.writes]
        self.assertEqual(commands.count("probe"), 1)
        self.assertEqual(commands[-1], "load")
        self.assertFalse(self.events[-1]["ok"])

    def test_load_text_can_follow_terminal_in_fragments(self):
        for trailer in (b"#", b"# load ", b"# load xxxxx"):
            with self.subTest(trailer=trailer):
                console = self.session()
                self.port.handler = lambda i, cmd, _: encoded(reply(i, cmd)) + trailer
                console.command("stats", timeout_s=0.1)
                self.assertTrue(console.synchronized)
                self.assertEqual(console.buffer, trailer)
                self.port.input.extend(b"xxxx\n")
                self.port.handler = Serial.normal
                console.command("status", timeout_s=0.1)
                self.assertEqual(len(self.port.writes), 3)
                self.assertTrue(any(event.get("text", "").startswith("#") for event in self.events))

    def test_partial_load_line_waits_without_sending(self):
        console = self.session()
        self.console.buffer.extend(b"# load ")
        original_read = self.port.read
        polls = 0

        def delayed_tail(limit):
            nonlocal polls
            polls += 1
            if polls == 3:
                self.assertEqual(len(self.port.writes), 1)
                self.port.input.extend(b"xxxx\n")
            return original_read(limit)

        self.port.read = delayed_tail
        console.command("status", timeout_s=0.1)
        self.assertEqual(len(self.port.writes), 2)
        self.assertGreater(self.clock.now, 0)

    def test_incomplete_load_line_deadline_stops_before_send(self):
        console = self.session()
        console.buffer.extend(b"# load ")
        self.failed(lambda: console.command("probe", timeout_s=0.02), "deadline")
        self.assertEqual(len(self.port.writes), 1)

    def test_startup_retains_only_a_partial_fixture_line(self):
        console = self.session(identify=False)
        self.port.input.extend(b"boot text\n# load ")
        console.drain_startup(0.01)
        self.assertEqual(console.buffer, b"# load ")
        self.port.input.extend(b"xxxx\n")
        console.identify(timeout_s=0.1)
        self.assertTrue(console.identified)
        self.assertEqual(self.port.writes, [b"@1 version\n"])

    def test_load_text_does_not_hide_a_watchdog(self):
        console = self.load_session()
        self.port.input.extend(b"# load watchdog timeout\n")
        self.failed(lambda: console.command("probe", timeout_s=0.1), "watchdog fault")
        self.assertEqual(len(self.port.writes), 1)

    def test_owner_watchdog_diagnostics_are_not_a_panic_line(self):
        console = self.session()
        def diagnostic(request_id, command, args):
            return encoded({**json.loads(Serial.normal(request_id, command, args)),
                            "owner_watchdog": {"subscribed": True, "error": 0,
                                               "timeout_ms": 5000, "last_feed_us": 123,
                                               "completed_loops": 42}, "reset_reason": 6})
        self.port.handler = diagnostic
        result = console.command("drv", timeout_s=0.1)
        self.assertTrue(result["owner_watchdog"]["subscribed"])
        self.assertTrue(console.synchronized)

    def test_memory_requires_valid_measurements(self):
        for change in ({"valid": False}, {"internal_free": True}, {"psram_min": None},
                       {"internal_largest": -1}, {"stack_free_bytes": 2**64}):
            with self.subTest(change=change):
                console = self.session()

                def malformed(request_id, command, args):
                    return encoded({**json.loads(Serial.normal(request_id, command, args)), **change})

                self.port.handler = malformed
                self.failed(lambda: console.command("memory", timeout_s=0.1), "memory")

    def test_load_arguments_are_explicit_and_bounded(self):
        prefix = ["--port", "unused", "--log", "unused.jsonl", "load"]
        args = bench.arguments(prefix + ["--work-us", "5000", "--owner-delay-us", "20000",
                                         "--console-bytes", "256", "--count", "2"])
        self.assertEqual(args.load, (5000, 20000, 256))
        self.assertEqual(args.count, 2)
        for options in (["--work-us", "5001"], ["--owner-delay-us", "20001"],
                        ["--console-bytes", "257"], ["--console-bytes", "-1"]):
            with self.subTest(options=options), redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit) as exit_status:
                    bench.arguments(prefix + options)
                self.assertEqual(exit_status.exception.code, 2)

    def test_interleaved_local_reply_and_probe_terminal(self):
        for terminal_first in (False, True):
            with self.subTest(terminal_first=terminal_first):
                probe_id = None

                def handler(i, command, args):
                    nonlocal probe_id
                    if command == "probe":
                        probe_id = i
                        return encoded(reply(i, command, result="accepted", address=17))
                    if command == "status":
                        terminal = Serial.normal(probe_id, "probe", ["17"]).splitlines()[1] + b"\n"
                        status = Serial.normal(i, command, args)
                        return terminal + status if terminal_first else status + terminal
                    return Serial.normal(i, command, args)

                console = self.session(handler)
                handle = console.begin("probe", address=17, timeout_s=0.1)
                self.assertTrue(handle.accepted)
                self.assertIsNone(handle.terminal)
                status = console.command("status", timeout_s=0.1)
                self.assertEqual(status["id"], 3)
                terminal = console.wait(handle)
                self.assertEqual((terminal["id"], terminal["command_id"], terminal["operation_id"]),
                                 (2, 2, 102))
                self.assertEqual(terminal["address"], 17)
                self.assertEqual([line.split()[1] for line in self.port.writes],
                                 [b"version", b"probe", b"status"])
                console.command("release", operation_id=102, timeout_s=0.1)
                self.assertTrue(handle.released)
                self.assertFalse(console.operations)

    def test_two_operations_complete_out_of_command_order(self):
        probes = []

        def handler(i, command, args):
            if command == "probe":
                probes.append((i, args))
                return Serial.normal(i, command, args).splitlines()[0] + b"\n"
            if command == "drv":
                terminals = [Serial.normal(p, "probe", a).splitlines()[1] + b"\n"
                             for p, a in reversed(probes)]
                return terminals[0] + Serial.normal(i, command, args) + terminals[1]
            return Serial.normal(i, command, args)

        console = self.session(handler, fragment=17)
        first = console.begin("probe", address=7, timeout_s=0.1)
        second = console.begin("probe", address=8, timeout_s=0.1)
        console.command("drv", timeout_s=0.1)
        self.assertEqual(console.wait(first)["address"], 7)
        self.assertEqual(console.wait(second)["address"], 8)
        self.assertEqual(set(console.operations), {102, 103})
        self.assertEqual(sum(line.split()[1] == b"probe" for line in self.port.writes), 2)

    def test_result_inspection_keeps_original_operation_context(self):
        pending = True

        def handler(i, command, args):
            if command == "probe":
                return encoded(reply(i, command, result="accepted", address=1))
            if command == "result":
                if pending:
                    return encoded(reply(i, command, command_id=2, operation_id=102,
                                         result="pending", recovery=False))
                item = json.loads(Serial.normal(2, "probe", ["1"]).splitlines()[1])
                return encoded({**item, "type": "reply", "id": i, "command": "result"})
            return Serial.normal(i, command, args)

        console = self.session(handler)
        handle = console.begin("probe", timeout_s=0.1)
        report = console.command("result", operation_id=102, timeout_s=0.1)
        self.assertEqual(report["result"], "pending")
        self.assertIsNone(handle.terminal)
        self.port.input.extend(Serial.normal(2, "probe", ["1"]).splitlines()[1] + b"\n")
        terminal = console.wait(handle)
        pending = False
        for _ in range(3):
            view = console.command("result", operation_id=102, timeout_s=0.1)
            self.assertEqual(view["command_id"], terminal["command_id"])
            self.assertEqual(view["observed_latest_us"], terminal["observed_latest_us"])
        self.assertFalse(handle.released)
        console.command("release", operation_id=102, timeout_s=0.1)
        self.assertTrue(handle.released)
        self.assertEqual(sum(line.split()[1] == b"probe" for line in self.port.writes), 1)

    def test_result_inspection_rejects_wrong_known_operation_kind(self):
        for command in ("probe", "recover"):
            for pending in (False, True):
                with self.subTest(command=command, pending=pending):
                    def handler(i, cmd, args):
                        if cmd == command:
                            return Serial.normal(i, cmd, args).splitlines()[0] + b"\n"
                        if cmd == "result":
                            if pending:
                                return encoded(reply(i, cmd, command_id=2, operation_id=102,
                                                     result="pending", recovery=command == "probe"))
                            wrong = "recover" if command == "probe" else "probe"
                            item = json.loads(Serial.normal(2, wrong, ["1"]).splitlines()[1])
                            return encoded({**item, "type": "reply", "id": i, "command": cmd})
                        return Serial.normal(i, cmd, args)

                    console = self.session(handler)
                    handle = console.begin(command, timeout_s=0.1)
                    self.failed(lambda: console.command("result", operation_id=handle.operation_id,
                                                        timeout_s=0.1), "kind does not match")
                    self.assertEqual(sum(line.split()[1] == command.encode() for line in self.port.writes), 1)

    def test_result_inspection_rejects_terminal_regression_to_pending(self):
        for command in ("probe", "recover"):
            with self.subTest(command=command):
                console = self.session()
                handle = console.begin(command, timeout_s=0.1)
                terminal = console.wait(handle)
                self.port.handler = lambda i, cmd, args: encoded(reply(
                    i, cmd, command_id=handle.id, operation_id=handle.operation_id,
                    result="pending", recovery=command == "recover"))
                self.failed(lambda: console.command("result", operation_id=handle.operation_id,
                                                    timeout_s=0.1), "regressed to pending")
                self.assertIs(handle.terminal, terminal)

    def test_result_inspection_rejects_changed_retained_terminal_evidence(self):
        for command, fields in (
                ("probe", {"raw_model": 61, "rx_hex": "010302003D7995"}),
                ("probe", {"observed_earliest_us": 13301, "delivered_us": 16001}),
                ("probe", {"ok": False, "outcome": "cancelled", "transport": "CANCELLED", "confidence": "none"}),
                ("recover", {"finished_us": 1501}),
                ("recover", {"ok": False, "outcome": "expired", "finished_us": 50000})):
            with self.subTest(command=command, fields=fields):
                console = self.session()
                handle = console.begin(command, timeout_s=0.1)
                terminal = console.wait(handle)
                self.port.handler = lambda i, cmd, args: encoded({
                    **terminal, **fields, "type": "reply", "id": i, "command": cmd})
                self.failed(lambda: console.command("result", operation_id=handle.operation_id,
                                                    timeout_s=0.1), "changed immutable retained terminal")
                self.assertIs(handle.terminal, terminal)

    def test_recovery_inspection_preserves_terminal_with_new_query_routing(self):
        console = self.session(fragment=7)
        handle = console.begin("recover", timeout_s=0.1)
        terminal = console.wait(handle)
        self.port.handler = lambda i, cmd, args: encoded({
            **terminal, "type": "reply", "id": i, "command": cmd})
        for _ in range(3):
            inspected = console.command("result", operation_id=handle.operation_id, timeout_s=0.1)
            self.assertNotEqual(inspected["id"], terminal["id"])
            self.assertEqual(inspected["finished_us"], terminal["finished_us"])
        self.assertTrue(console.synchronized)
        self.assertEqual(sum(line.split()[1] == b"recover" for line in self.port.writes), 1)

    def test_cancel_is_explicit_local_work_with_original_terminal(self):
        def handler(i, command, args):
            if command == "probe":
                return encoded(reply(i, command, result="accepted", address=1))
            if command == "cancel":
                return (Serial.normal(i, command, args)
                        + encoded(reply(2, "probe", type="probe", address=1, ok=False,
                                        transport="CANCELLED", codec="NOT_CHECKED")))
            return Serial.normal(i, command, args)

        console = self.session(handler)
        handle = console.begin("probe", timeout_s=0.1)
        self.assertTrue(console.command("cancel", operation_id=102, timeout_s=0.1)["ok"])
        terminal = console.wait(handle)
        self.assertEqual((terminal["id"], terminal["operation_id"], terminal["transport"]),
                         (2, 102, "CANCELLED"))
        self.assertFalse(terminal["ok"])
        console.command("release", operation_id=102, timeout_s=0.1)
        self.assertEqual([line.split()[1] for line in self.port.writes],
                         [b"version", b"probe", b"cancel", b"release"])

    def test_recovery_explicitly_waits_and_releases_distinct_result(self):
        console = self.session(fragment=1)
        terminal = console.command("recover", timeout_s=0.1)
        self.assertEqual((terminal["type"], terminal["command"], terminal["outcome"]),
                         ("recovery", "recover", "recovered"))
        self.assertEqual(terminal["operation_id"], 102)
        self.assertEqual(self.port.writes, [b"@1 version\n", b"@2 recover\n", b"@3 release 102\n"])
        self.assertFalse(console.operations)

    def test_recovery_can_settle_interrupted_probe_before_its_own_terminal(self):
        def handler(i, command, args):
            if command == "probe":
                return encoded(reply(i, command, result="accepted", address=1))
            if command == "recover":
                return (encoded(reply(2, "probe", type="probe", address=1, ok=False,
                                      transport="CANCELLED", codec="NOT_CHECKED"))
                        + Serial.normal(i, command, args))
            return Serial.normal(i, command, args)

        console = self.session(handler)
        probe = console.begin("probe", timeout_s=0.1)
        recovery = console.begin("recover", timeout_s=0.1)
        self.assertEqual(console.wait(probe)["operation_id"], 102)
        self.assertEqual(console.wait(recovery)["operation_id"], 103)
        self.assertEqual(set(console.operations), {102, 103})
        console.command("release", operation_id=102, timeout_s=0.1)
        console.command("release", operation_id=103, timeout_s=0.1)
        self.assertFalse(console.operations)

    def test_wrong_terminal_operation_or_original_command_id_stops(self):
        for fields in ({"operation_id": 103}, {"operation_id": True}, {"operation_id": None},
                       {"operation_id": 0}, {"command_id": 3}, {"command_id": True}):
            with self.subTest(fields=fields):
                console = self.session()

                def malformed(i, command, args):
                    accepted, terminal = [json.loads(line) for line in Serial.normal(i, command, args).splitlines()]
                    return encoded(accepted) + encoded({**terminal, **fields})

                self.port.handler = malformed
                self.failed(lambda: console.command("probe", timeout_s=0.1), "does not match acceptance")
                self.assertEqual(len(self.port.writes), 2)

    def test_missing_or_invalid_admission_operation_id_stops(self):
        for operation in (None, True, 0, -1, 0x100000000):
            with self.subTest(operation=operation):
                console = self.session()
                self.port.handler = lambda i, command, args: encoded(reply(
                    i, command, result="accepted", address=1, operation_id=operation))
                self.failed(lambda: console.begin("probe", timeout_s=0.1), "operation ID")
                self.assertEqual(len(self.port.writes), 2)

    def test_duplicate_terminal_never_causes_release_or_retry(self):
        console = self.session()

        def duplicated(i, command, args):
            accepted, terminal = Serial.normal(i, command, args).splitlines()
            return accepted + b"\n" + terminal + b"\n" + terminal + b"\n"

        self.port.handler = duplicated
        self.failed(lambda: console.command("probe", timeout_s=0.1), "duplicate|incomplete trailing")
        self.assertEqual(len(self.port.writes), 2)

    def test_delayed_duplicate_detected_before_new_send(self):
        console = self.session()
        terminal = console.command("probe", timeout_s=0.1)
        self.port.input.extend(encoded(terminal))
        before = len(self.port.writes)
        self.failed(lambda: console.command("status", timeout_s=0.1), "unsolicited")
        self.assertEqual(len(self.port.writes), before)

    def test_interleaved_bad_operation_poisoning_prevents_further_commands(self):
        def handler(i, command, args):
            if command == "probe":
                return encoded(reply(i, command, result="accepted", address=1))
            if command == "status":
                terminal = json.loads(Serial.normal(2, "probe", ["1"]).splitlines()[1])
                return encoded({**terminal, "operation_id": 999}) + Serial.normal(i, command, args)
            return Serial.normal(i, command, args)

        console = self.session(handler)
        console.begin("probe", timeout_s=0.1)
        self.failed(lambda: console.command("status", timeout_s=0.1), "does not match acceptance")
        self.assertEqual([line.split()[1] for line in self.port.writes], [b"version", b"probe", b"status"])

    def test_result_release_and_cancel_require_strict_operation_echo(self):
        for command in ("result", "release", "cancel"):
            with self.subTest(command=command):
                console = self.session()
                self.port.handler = lambda i, name, args: encoded(reply(i, name, operation_id=999))
                self.failed(lambda: console.command(command, operation_id=17, timeout_s=0.1),
                            "operation ID does not match")

    def test_release_rejection_poisons_convenience_command(self):
        console = self.session()

        def reject_release(i, command, args):
            if command == "release":
                return encoded(reply(i, command, ok=False, result="busy", operation_id=int(args[0])))
            return Serial.normal(i, command, args)

        self.port.handler = reject_release
        self.failed(lambda: console.command("probe", timeout_s=0.1), "release was rejected")
        self.assertEqual([line.split()[1] for line in self.port.writes], [b"version", b"probe", b"release"])

    def test_recovery_terminal_requires_checked_outcome_and_deadlines(self):
        for fields in ({"outcome": "unknown"}, {"outcome": []}, {"ok": False}, {"recovery": False},
                       {"finished_us": None}, {"deadline_us": True}, {"requested_us": 50000},
                       {"finished_us": 50000}, {"transport": None}, {"transport": "FRAME"}, {"read_kind": "config"}):
            with self.subTest(fields=fields):
                console = self.session()

                def malformed(i, command, args):
                    accepted, terminal = [json.loads(line) for line in Serial.normal(i, command, args).splitlines()]
                    return encoded(accepted) + encoded({**terminal, **fields})

                self.port.handler = malformed
                self.failed(lambda: console.command("recover", timeout_s=0.1),
                            "result kind does not match retained operation" if "recovery" in fields or "read_kind" in fields else "recovery")
                self.assertEqual(len(self.port.writes), 2)

    def test_probe_observation_bounds_are_separate_from_delivery(self):
        for fields in ({"observed_latest_us": None}, {"delivered_us": True},
                       {"observed_earliest_us": 14000}, {"delivered_us": 12000}):
            with self.subTest(fields=fields):
                console = self.session()

                def malformed(i, command, args):
                    accepted, terminal = [json.loads(line) for line in Serial.normal(i, command, args).splitlines()]
                    return encoded(accepted) + encoded({**terminal, **fields})

                self.port.handler = malformed
                self.failed(lambda: console.command("probe", timeout_s=0.1), "probe")

    def test_original_host_deadline_is_not_renewed_by_local_commands(self):
        def handler(i, command, args):
            if command == "probe":
                return encoded(reply(i, command, result="accepted", address=1))
            return Serial.normal(i, command, args)

        console = self.session(handler)
        handle = console.begin("probe", timeout_s=0.02)
        self.clock.sleep(0.01)
        console.command("status", timeout_s=0.1)
        self.assertEqual(handle.deadline, 0.02)
        self.clock.sleep(0.01)
        self.failed(lambda: console.command("status", timeout_s=0.1), "deadline expired")
        self.assertEqual(len(self.port.writes), 3)

    def test_host_handles_have_a_fixed_limit_and_wait_frees_capacity(self):
        console = self.session()
        handles = [console.begin("stats", timeout_s=0.1) for _ in range(bench.MAX_COMMANDS)]
        before = len(self.port.writes)
        with self.assertRaisesRegex(bench.BenchError, "outstanding command limit"):
            console.begin("stats", timeout_s=0.1)
        self.assertTrue(console.synchronized)
        self.assertEqual(len(self.port.writes), before)
        console.wait(handles[0])
        console.command("stats", timeout_s=0.1)
        self.assertEqual(len(console.pending), bench.MAX_COMMANDS - 1)

    def test_retained_probe_quota_requires_release_and_does_not_replay(self):
        console = self.session()
        handles = []
        for _ in range(bench.MAX_PROBES):
            handle = console.begin("probe", timeout_s=0.1)
            console.wait(handle)
            handles.append(handle)
        self.assertEqual(len(console.operations), bench.MAX_PROBES)
        recovery = console.begin("recover", timeout_s=0.1)
        console.wait(recovery)
        self.assertEqual(len(console.operations), bench.MAX_PROBES + 1)
        self.port.handler = lambda i, command, args: encoded(reply(i, command, ok=False, result="results_full"))
        rejection = console.command("probe", timeout_s=0.1)
        self.assertFalse(rejection["ok"])
        self.assertEqual(len(console.operations), bench.MAX_PROBES + 1)
        self.port.handler = Serial.normal
        console.command("release", operation_id=handles[0].operation_id, timeout_s=0.1)
        replacement = console.begin("probe", timeout_s=0.1)
        self.assertGreater(replacement.operation_id, recovery.operation_id)
        console.wait(replacement, release=True)

    def test_operation_ids_never_reuse_after_explicit_release(self):
        console = self.session()
        console.command("probe", timeout_s=0.1)

        def reused(i, command, args):
            acceptance = json.loads(Serial.normal(i, command, args).splitlines()[0])
            return encoded({**acceptance, "operation_id": 102})

        self.port.handler = reused
        self.failed(lambda: console.begin("probe", timeout_s=0.1), "not monotonic")

    def test_invalid_control_arguments_never_send(self):
        console = self.session()
        for command in ("result", "release", "cancel"):
            for operation_id in (None, True, 0, -1, 0x100000000, "1"):
                with self.subTest(command=command, operation_id=operation_id):
                    with self.assertRaises(ValueError):
                        console.command(command, operation_id=operation_id)
        with self.assertRaises(ValueError):
            console.command("probe", operation_id=17)
        self.assertEqual(len(self.port.writes), 1)

    def test_previous_protocols_are_rejected_before_motor_commands(self):
        for protocol in (1, 2):
            console = self.session(identify=False)
            self.port.handler = lambda i, command, args: encoded(reply(i, command, product="MotorControl-RS",
                                                                      protocol=protocol, outstanding_capacity=10))
            self.failed(lambda: console.identify(timeout_s=0.1), "not the supported")
            self.assertEqual(self.port.writes, [b"@1 version\n"])

    def test_begin_rejects_admission_received_after_its_original_deadline(self):
        console = self.session()
        self.port.handler = lambda i, command, args: encoded(reply(i, command, result="accepted", address=1))
        original_read = self.port.read

        def late_read(limit):
            data = original_read(limit)
            if data:
                self.clock.sleep(0.2)
            return data

        self.port.read = late_read
        self.failed(lambda: console.begin("probe", timeout_s=0.1), "deadline expired")
        self.assertEqual(len(self.port.writes), 2)


class HostDevice:
    """Host configuration state and immutable retained operation records."""
    def __init__(self):
        self.original = dict(baud=115200, format="8N1")
        self.active = dict(self.original); self.requested = dict(self.original)
        self.generation = 1; self.blocked = False; self.failure = "none"
        self.retained = {}; self.mutate = None; self.mismatch_transport = "NO_RESPONSE"
        self.mismatch_evidence = {}
        self.setup_failure = False; self.restore_failure = False
        self.recovery_required = False

    def serial(self):
        return dict(known=True, **self.active, generation=self.generation)

    def __call__(self, i, command, args):
        if command == "host":
            requested = bench.host_arguments(tuple(args))
            ok = True; result = "done"
            if args and args != ["caps"]:
                selected = dict(self.original if requested.get("restore") else self.active)
                selected.update({key: value for key, value in requested.items() if key != "restore"})
                if self.recovery_required and not self.blocked:
                    ok = False; result = "recovery_required"
                elif self.blocked or selected != self.active:
                    self.requested = selected; self.generation += 1
                    failed = self.restore_failure if requested.get("restore") else self.setup_failure
                    self.blocked = failed
                    self.failure = ("restore" if requested.get("restore") else "adapter") if failed else "none"
                    if failed: ok = False; result = "failed"
                    else: self.active = dict(selected)
            state = reply(i, command, ok=ok, result=result, original=dict(self.original),
                          requested=dict(self.requested), active=dict(self.active), active_known=not self.blocked,
                          blocked=self.blocked, configuring=False, serial_generation=self.generation,
                          actual_baud=0 if self.blocked else self.active["baud"], failure=self.failure,
                          device_settings_changed=False, supported_bauds=list(bench.HOST_BAUDS),
                          supported_formats=list(bench.HOST_FORMATS), timing=bench.host_timing(**dict(baud=self.active["baud"], fmt=self.active["format"])))
            if self.mutate: self.mutate(state)
            return encoded(state)
        if command == "result":
            value = dict(self.retained[int(args[0])], id=i, type="reply", command="result")
            if self.mutate: self.mutate(value)
            return encoded(value)
        if command == "release":
            del self.retained[int(args[0])]
            return Serial.normal(i, command, args)
        if command in ("probe", "recover"):
            admission, terminal = [json.loads(line) for line in Serial.normal(i, command, args).splitlines()]
            terminal["host_serial"] = self.serial()
            if command == "probe" and self.active != self.original:
                terminal.update(ok=False, transport=self.mismatch_transport, codec="NOT_CHECKED", outcome="transport",
                                raw_model=None, execution_unknown=True, tx_bytes=8, rx_bytes=0,
                                timing_valid=False, raw_truncated=False, rx_hex="", identity="unknown", confidence="none")
                terminal.update(self.mismatch_evidence)
                self.recovery_required = True
            if command == "recover": self.recovery_required = False
            if self.mutate: self.mutate(terminal)
            self.retained[terminal["operation_id"]] = copy.deepcopy(terminal)
            return encoded(admission) + encoded(terminal)
        if command == "read" and args == ["identity", "1"]:
            terminal = typed_terminal(i, "identity")
            terminal["host_serial"] = self.serial()
            parity, stops = {"8N1": (1, 1), "8N2": (1, 2), "8E1": (2, 1), "8O1": (3, 1)}[self.active["format"]]
            terminal["active_serial"] = dict(known=True, baud=self.active["baud"], data_bits=8, parity=parity, stop_bits=stops)
            if self.mutate: self.mutate(terminal)
            self.retained[terminal["operation_id"]] = copy.deepcopy(terminal)
            return encoded(reply(i, "read-identity", result="accepted", read_kind="identity", address=1,
                                 operation_id=terminal["operation_id"])) + encoded(terminal)
        return Serial.normal(i, command, args)


class HostSerialTests(unittest.TestCase):
    def session(self):
        self.device = HostDevice(); self.clock = Clock(); self.events = []
        self.port = Serial(self.device)
        self.console = bench.Console(self.port, clock=self.clock, sleeper=self.clock.sleep,
                                    on_event=lambda event, **fields: self.events.append(dict(event=event, **fields)))
        self.console.identify(timeout_s=0.1)
        return self.console

    def test_all_reviewed_tuples_and_bounded_arguments(self):
        c = self.session(); c.command("host")
        for baud in bench.HOST_BAUDS:
            for fmt in bench.HOST_FORMATS:
                item = c.command("host", host_args=("set", str(baud), fmt))
                self.assertEqual(item["active"], dict(baud=baud, format=fmt))
                self.assertEqual(item["timing"], bench.host_timing(baud, fmt))
                bits = 2 if fmt == "8N2" else 1
                self.assertEqual(item["timing"]["stop_guard_us"], (bits * 100000000 + baud * 98 - 1) // (baud * 98) + 2)
                self.assertEqual(item["timing"]["reply_gap_us"], 304 if baud == 115200 else
                                 912 if (baud, fmt) == (38400, "8N1") else item["timing"]["gap35_us"])
        before = len(self.port.writes)
        for tokens in (("baud", "57600"), ("fmt", "7E1"), ("set", "9600", "8E2"), ("set", "9600", "8N1", "again"), ("baud", "9600\nprobe")):
            with self.assertRaises(ValueError): c.command("host", host_args=tokens)
        self.assertEqual(len(self.port.writes), before)
        c.command("host", host_args=("restore",))
        previous = c.serial["serial_generation"]
        c.command("host", host_args=("restore",))
        self.assertEqual(c.serial["serial_generation"], previous)
        args = bench.arguments(["--port", "FAKE", "--log", "unused", "host-check", "--baud", "9600", "--fmt", "8E1"])
        self.assertEqual((args.baud, args.host_baud, args.fmt), (115200, 9600, "8E1"))

    def test_host_state_mutations_rejected(self):
        changes = [lambda x: x.update(active_known=False), lambda x: x.update(device_settings_changed=True),
                   lambda x: x.update(supported_bauds=[9600] * 5), lambda x: x.update(serial_generation=True),
                   lambda x: x["timing"].update(character_max_us=87), lambda x: x["active"].update(format="8E2"),
                   lambda x: x.update(failure="adapter"), lambda x: x.update(actual_baud=-1),
                   lambda x: x.update(actual_baud=0), lambda x: x.update(actual_baud=117505)]
        for mutation in changes:
            with self.subTest(mutation=mutation):
                c = self.session(); self.device.mutate = mutation
                with self.assertRaises(bench.BenchError): c.command("host")

    def test_successful_change_must_match_request_and_generation(self):
        for mutation in (lambda x: x.update(serial_generation=1), lambda x: x["active"].update(baud=38400)):
            c = self.session(); c.command("host"); self.device.mutate = mutation
            with self.assertRaises(bench.BenchError): c.command("host", host_args=("baud", "9600"))

    def test_8n2_requires_two_slow_stop_bits_of_publication_guard(self):
        c = self.session(); c.command("host")
        self.device.mutate = lambda x: x["timing"].update(stop_guard_us=bench.host_timing(9600, "8N1")["stop_guard_us"])
        with self.assertRaisesRegex(bench.BenchError, "timing does not match"):
            c.command("host", host_args=("set", "9600", "8N2"))

    def test_failed_setup_query_explicit_repair_and_failed_restore(self):
        c = self.session(); c.command("host"); self.device.setup_failure = True
        failed = c.command("host", host_args=("set", "9600", "8N2"))
        self.assertFalse(failed["ok"]); self.assertTrue(failed["blocked"])
        self.assertFalse(c.command("host")["active_known"])
        self.device.setup_failure = False
        fixed = c.command("host", host_args=("set", "9600", "8N2"))
        self.assertTrue(fixed["ok"]); self.assertEqual(fixed["serial_generation"], 3)
        self.device.restore_failure = True
        failed = c.command("host", host_args=("restore",))
        self.assertEqual(failed["failure"], "restore"); self.assertFalse(failed["active_known"])
        self.device.restore_failure = False
        self.assertTrue(c.command("host", host_args=("restore",))["ok"])
        self.assertNotIn("recover", [line.decode().split()[1] for line in self.port.writes])

    def test_failed_attempt_must_retain_exact_request_and_generation(self):
        mutations = (lambda x: x["requested"].update(baud=38400), lambda x: x["requested"].update(format="8O1"),
                     lambda x: x.update(serial_generation=1), lambda x: x.update(serial_generation=3),
                     lambda x: x.update(failure="restore"), lambda x: x["active"].update(baud=9600))
        for mutation in mutations:
            c = self.session(); c.command("host"); self.device.setup_failure = True; self.device.mutate = mutation
            with self.assertRaises(bench.BenchError): c.command("host", host_args=("set", "9600", "8N2"))
        c = self.session(); c.command("host"); self.device.restore_failure = True
        c.command("host", host_args=("baud", "9600"))
        self.device.mutate = lambda x: x["requested"].update(baud=19200)
        with self.assertRaises(bench.BenchError): c.command("host", host_args=("restore",))

    def test_query_cannot_fabricate_repair_or_change_requested_tuple(self):
        for tokens in ((), ("caps",)):
            for mutate in (lambda x: x.update(active_known=True, blocked=False, failure="none", actual_baud=115200),
                           lambda x: x["requested"].update(baud=19200)):
                c = self.session(); c.command("host"); self.device.setup_failure = True
                self.assertFalse(c.command("host", host_args=("set", "9600", "8N2"))["ok"])
                self.device.mutate = mutate
                with self.assertRaisesRegex(bench.BenchError, "query changed saved host state"):
                    c.command("host", host_args=tokens)

    def test_historical_operation_tuple_survives_host_change(self):
        c = self.session(); c.command("host")
        h = c.begin("probe", address=1); original = c.wait(h)
        c.command("host", host_args=("set", "9600", "8E1"))
        inspected = c.command("result", operation_id=h.operation_id)
        self.assertEqual(inspected["host_serial"], original["host_serial"])
        self.assertNotEqual(inspected["host_serial"]["generation"], c.serial["serial_generation"])
        c.command("release", operation_id=h.operation_id)

    def test_queries_and_refusals_preserve_failure_and_actual_baud(self):
        for tokens in ((), ("caps",), ("restore",)):
            with self.subTest(tokens=tokens):
                c = self.session(); c.command("host"); self.device.setup_failure = True
                self.assertEqual(c.command("host", host_args=("set", "9600", "8N2"))["failure"], "adapter")
                if tokens == ("restore",):
                    original = self.port.handler
                    def refused(i, command, args):
                        item = json.loads(original(i, command, [])) if command == "host" else None
                        if item is not None:
                            item.update(ok=False, result="busy", failure="runner")
                            return encoded(item)
                        return original(i, command, args)
                    self.port.handler = refused
                else:
                    self.device.mutate = lambda item: item.update(failure="runner")
                with self.assertRaisesRegex(bench.BenchError, "altered host state|changed saved host state"):
                    c.command("host", host_args=tokens)
        for tokens in ((), ("caps",), ("restore",), ("set", "9600", "8N1")):
            with self.subTest(actual_baud=tokens):
                c = self.session(); c.command("host")
                self.device.recovery_required = tokens[0:1] == ("set",)
                self.device.mutate = lambda item: item.update(actual_baud=115201)
                with self.assertRaisesRegex(bench.BenchError, "altered host state|changed saved host state"):
                    c.command("host", host_args=tokens)

    def test_compiled_capabilities_cannot_change_on_query_or_selection(self):
        mutations = (lambda item: item.update(supported_bauds=[9600, 115200]),
                     lambda item: item.update(supported_formats=["8N1", "8N2"]))
        for tokens in ((), ("caps",), ("set", "9600", "8N2")):
            for mutation in mutations:
                with self.subTest(tokens=tokens, mutation=mutation):
                    c = self.session(); c.command("host"); self.device.mutate = mutation
                    with self.assertRaisesRegex(bench.BenchError, "adapter capabilities changed"):
                        c.command("host", host_args=tokens)

    def test_fabricated_historical_tuple_and_typed_tuple_disagreement_rejected(self):
        for field, value in (("baud", 9600), ("format", "8N2"), ("generation", 2), ("known", False)):
            c = self.session(); c.command("host")
            self.device.mutate = lambda x: x["host_serial"].update({field: value})
            with self.assertRaises(bench.BenchError): c.command("probe", address=1)
        c = self.session(); c.command("host", host_args=("set", "9600", "8E1"))
        self.assertTrue(c.command("read-identity", address=1)["ok"])
        self.device.mutate = lambda x: x["active_serial"].update(stop_bits=2)
        with self.assertRaises(bench.BenchError): c.command("read-identity", address=1)

    def test_finite_host_check_has_exact_declared_reads_recovery_restore(self):
        c = self.session()
        bench.host_check_campaign(c, baud=9600, fmt="8N1", timeout_s=1, address=1)
        commands = [line.decode().split()[1] for line in self.port.writes]
        self.assertEqual(commands.count("probe"), 3); self.assertEqual(commands.count("recover"), 1)
        self.assertEqual(commands.count("result"), 3); self.assertEqual(commands.count("release"), 4)
        self.assertEqual(self.device.active, self.device.original)
        summary = self.events[-1]
        self.assertTrue(summary["ok"]); self.assertTrue(summary["restored"])
        self.assertEqual((summary["motor_writes"], summary["automatic_retries"]), (0, 0))

    def test_unexpected_mismatch_failure_has_no_read_replay_or_recovery(self):
        c = self.session(); self.device.mismatch_transport = "RX_ERROR"
        with self.assertRaisesRegex(bench.BenchError, "expected read-only"):
            bench.host_check_campaign(c, baud=9600, fmt="8N1", timeout_s=1, address=1)
        commands = [line.decode().split()[1] for line in self.port.writes]
        self.assertEqual(commands.count("probe"), 2); self.assertNotIn("recover", commands)
        self.assertFalse(self.events[-1]["restored"])

    def test_length_mismatch_retains_received_byte_and_refused_restoration(self):
        c = self.session(); self.device.mismatch_transport = "LENGTH"
        self.device.mismatch_evidence = dict(rx_bytes=1, rx_hex="F9", timing_valid=True)
        with self.assertRaisesRegex(bench.BenchError, "expected read-only no-response evidence"):
            bench.host_check_campaign(c, baud=9600, fmt="8N1", timeout_s=1, address=1)
        commands = [line.decode().split()[1:] for line in self.port.writes]
        self.assertEqual(commands, [["version"], ["host"], ["probe", "1"], ["result", "103"], ["release", "103"],
                                    ["host", "set", "9600", "8N1"], ["probe", "1"], ["result", "107"],
                                    ["release", "107"], ["host", "restore"]])
        summary = self.events[-1]
        self.assertFalse(summary["ok"]); self.assertFalse(summary["restored"])
        self.assertTrue(summary["restoration_attempted"])
        self.assertEqual(summary["reads_attempted"], 2)
        self.assertEqual(summary["recoveries_attempted"], 0)
        self.assertEqual((summary["motor_writes"], summary["automatic_retries"]), (0, 0))
        mismatch = summary["mismatch_result"]
        self.assertEqual((mismatch["transport"], mismatch["tx_bytes"], mismatch["rx_bytes"], mismatch["rx_hex"]),
                         ("LENGTH", 8, 1, "F9"))
        self.assertTrue(mismatch["timing_valid"]); self.assertTrue(mismatch["execution_unknown"])
        self.assertEqual(mismatch["codec"], "NOT_CHECKED")
        restore = next(event["response"] for event in reversed(self.events)
                       if event["event"] == "reply" and event["response"].get("command") == "host")
        self.assertFalse(restore["ok"]); self.assertEqual(restore["result"], "recovery_required")
        self.assertEqual(c.serial["active"], dict(baud=9600, format="8N1"))
        self.assertTrue(c.serial["active_known"]); self.assertFalse(c.serial["blocked"])
        self.assertEqual(c.serial["serial_generation"], 2)
        self.assertTrue(self.device.recovery_required); self.assertTrue(c.synchronized)
        self.assertFalse(c.operations); self.assertFalse(self.device.retained)

    def test_two_host_checks_release_all_retained_recovery_results(self):
        c = self.session()
        for baud, fmt in ((9600, "8N1"), (115200, "8E1")):
            bench.host_check_campaign(c, baud=baud, fmt=fmt, timeout_s=1, address=1)
            self.assertFalse(self.device.retained)
            self.assertFalse(c.operations)
        commands = [line.decode().split()[1] for line in self.port.writes]
        self.assertEqual(commands.count("recover"), 2); self.assertEqual(commands.count("probe"), 6)

    def test_failed_declared_restoration_is_not_replayed(self):
        c = self.session(); self.device.restore_failure = True
        with self.assertRaisesRegex(bench.BenchError, "restoration failed"):
            bench.host_check_campaign(c, baud=9600, fmt="8N1", timeout_s=1, address=1)
        restores = [line for line in self.port.writes if line.decode().split()[1:] == ["host", "restore"]]
        self.assertEqual(len(restores), 1)
        self.assertTrue(self.device.blocked); self.assertFalse(self.events[-1]["restored"])
        self.assertTrue(self.events[-1]["restoration_attempted"])

    def test_probe_admission_timeout_or_interruption_counts_each_attempt(self):
        for stage in (1, 2, 3):
            for interrupted in (False, True):
                with self.subTest(stage=stage, interrupted=interrupted):
                    c = self.session(); original = self.port.handler
                    attempts = 0
                    def dropped(i, command, args):
                        nonlocal attempts
                        if command == "probe":
                            attempts += 1
                            if attempts == stage: return b""
                        return original(i, command, args)
                    self.port.handler = dropped
                    read = self.port.read
                    def interrupted_read(limit):
                        if attempts == stage: raise KeyboardInterrupt()
                        return read(limit)
                    if interrupted: self.port.read = interrupted_read
                    error = KeyboardInterrupt if interrupted else bench.BenchError
                    with self.assertRaises(error):
                        bench.host_check_campaign(c, baud=9600, fmt="8N1", timeout_s=0.1, address=1)
                    commands = [line.decode().split()[1:] for line in self.port.writes]
                    self.assertEqual(sum(command[0] == "probe" for command in commands), stage)
                    self.assertEqual(sum(command[0] == "recover" for command in commands), int(stage == 3))
                    self.assertEqual(commands.count(["host", "restore"]), int(stage == 3))
                    summary = self.events[-1]
                    self.assertEqual(summary["reads_attempted"], stage)
                    self.assertFalse(summary["ok"])
                    self.assertEqual(summary["restored"], stage == 3)
                    self.assertEqual(summary["restoration_attempted"], stage == 3)
                    self.assertEqual(summary["automatic_retries"], 0)
                    self.assertFalse(c.synchronized)
                    self.assertEqual(self.device.active, self.device.original if stage != 2 else dict(baud=9600, format="8N1"))


def check_stop_recovery_fixtures(executables):
    """Validate real retained stop/velocity records from both frontends."""
    assert len(executables) == 4 and len({Path(p).resolve() for p in executables}) == 4
    records = []
    for executable in executables:
        output = subprocess.check_output([executable, "--emit-recovery-result"], text=True, timeout=10)
        assert len(output.encode("utf-8")) <= bench.MAX_LINE
        record = json.loads(output, object_pairs_hook=bench.unique_object)
        assert record["type"] == "reply" and record["command"] == "result"
        assert record["stop_recovery"]["result"]["outcome"] == "recovered"
        assert record["stop_recovery"]["before_attempt"]["tx_accepted"] == 0
        command = "velocity" if record.get("velocity") else "stop"
        check_fixture_routes(dict(record, command=command, type="velocity" if command == "velocity" else "action"))
        for mutate in (
                lambda t: t["stop_recovery"].update(operation_id=t["operation_id"]),
                lambda t: t["stop_recovery"].update(pending=True, result=None),
                lambda t: t["stop_recovery"]["result"].update(finished_us=t["stop_recovery"]["result"]["deadline_us"]),
                lambda t: t["stop_recovery"]["before_attempt"].update(tx_accepted=1),
                lambda t: t["stop_recovery"]["before_attempt"].update(execution_unknown=True),
                lambda t: t["stop_recovery"]["before_attempt"].update(value=256 if t["stop_policy"] == "fast" else 512),
                lambda t: t["stop_recovery"]["before_attempt"].update(outcome=2, transport="FRAME", qualified=True),
                lambda t: t["stop_recovery"]["result"].update(ok=False, outcome="expired", transport="REQUEST_DEADLINE"),
                lambda t: t["stop_recovery"]["result"].update(ok=False, outcome="read_error", transport="bogus"),
                lambda t: t["stop_recovery"]["before_attempt"].update(address=2),
                lambda t: t["stop_recovery"]["before_attempt"].update(raw_hex="01")):
            bad = copy.deepcopy(record)
            mutate(bad)
            try:
                bench._evidence.check_stop_recovery(bad)
            except bench.BenchError:
                pass
            else:
                raise AssertionError("host accepted inconsistent attached recovery")
        pending = dict(copy.deepcopy(record), result="pending")
        pending["stop_recovery"].update(pending=True, result=None)
        bench._evidence.check_stop_recovery(pending)
        records.append(record)
    assert records[0] == records[1] and records[2] == records[3]


def check_position_interrupt_fixtures(executables):
    """Check production Arduino/IDF formatter output before the normal host suite."""
    assert len(executables) == 2 and Path(executables[0]).resolve() != Path(executables[1]).resolve()
    records = []
    for executable in executables:
        output = subprocess.check_output([executable, "--emit-console-result"], text=True, timeout=10)
        assert len(output.encode("utf-8")) <= bench.MAX_LINE
        record = json.loads(output, object_pairs_hook=bench.unique_object)
        assert record["type"] == "reply" and record["command"] == "result"
        original_id = record["stored"]["original_operation_id"]
        bench.Console._check_position_interrupt(record, 1, original_id)
        assert not record["ok"] and record["outcome"] == "acknowledged" and record["completion"] == "not_observed"
        terminal = dict(copy.deepcopy(record), type="move", command="position-interrupt")
        check_fixture_routes(terminal)
        # Exercise the actual structured record through serial admission and
        # retained inspection as well as the direct dispatcher routes above.
        terminal["relation"]["replacement_operation_id"] = 102
        clock = Clock()
        port = Serial(operation_transcript(terminal), fragment=17)
        console = bench.Console(port, clock=clock, sleeper=clock.sleep)
        console.identify(timeout_s=.1)
        handle = console.begin("position-interrupt", host_args=(str(original_id),), timeout_s=.1)
        live = console.wait(handle)
        inspected = console.command("result", operation_id=102, timeout_s=.1)
        assert live["trigger_evidence"] == inspected["trigger_evidence"] == record["trigger_evidence"]
        assert console.operations[102] is handle and not handle.released
        assert port.writes == [b"@1 version\n", f"@2 position interrupt {original_id}\n".encode(), b"@3 result 102\n"]
        for mutate in (lambda t: t.update(completion="observed"),
                       lambda t: t["stored"].update(generation=record["generation"] + 1),
                       lambda t: t["trigger_evidence"].update(raw_hex="010600270001F801"),
                       lambda t: t["relation"].update(replacement_operation_id=original_id)):
            bad = copy.deepcopy(record)
            mutate(bad)
            try:
                bench.Console._check_position_interrupt(bad, 1, original_id)
            except bench.BenchError:
                pass
            else:
                raise AssertionError("forged production interruption evidence accepted")
        records.append(record)
    assert records[0] == records[1], "Arduino/IDF production interruption records differ"
    print("PASS: both production position-interrupt formatters accepted through live/retained/historical host routes")



# Drive-group lines copied from the actual application (test/group_app_test.cpp
# fixture) and re-correlated per request; members, timing and evidence unchanged.
GROUP_SET_TERMINAL = json.loads('{"type":"group","profile":"ess_rs","id":5,"command":"group-set","command_id":5,"operation_id":19,"group_kind":"set","ok":true,"state":"succeeded","declaration":5,"binding_generation":2,"aborted":false,"failed_address":0,"started_us":984267,"finished_us":1140961,"count":3,"members":[{"address":1,"operation_id":21,"admission":"admitted","status":"OK","detail":0,"join":"joined","read_state":"succeeded","raw_model":20202,"raw_version":41,"raw_active_node":1,"config_known":true,"profile_known":true},{"address":2,"operation_id":23,"admission":"admitted","status":"OK","detail":0,"join":"joined","read_state":"succeeded","raw_model":20202,"raw_version":41,"raw_active_node":2,"config_known":true,"profile_known":true},{"address":4,"operation_id":25,"admission":"admitted","status":"OK","detail":0,"join":"joined","read_state":"succeeded","raw_model":20202,"raw_version":41,"raw_active_node":4,"config_known":true,"profile_known":true}],"host_serial":{"known":true,"baud":115200,"format":"8N1","generation":1}}')
GROUP_MOVE_TERMINAL = json.loads('{"type":"group","profile":"ess_rs","id":3,"command":"group-move","command_id":3,"operation_id":12,"group_kind":"move","ok":true,"state":"succeeded","declaration":1,"binding_generation":1,"aborted":false,"failed_address":0,"started_us":225604,"finished_us":350001,"count":3,"request":{"relative":true,"value":[200,1],"unit":"steps","frame":0,"speed_rpm":60,"setup":"write","start":"staged"},"on_failure":"leave","start_tx_spread_us":14116,"running_bound_spread_us":14288,"members":[{"address":1,"operation_id":13,"admission":"admitted","status":"OK","detail":0,"start":"started","state":"succeeded","outcome":"observed","execution":"acknowledged","setup_execution":"not_transmitted","completion":"observed","uncertain":false,"interrupted_by_stop":false,"effective_native":200,"start_tx_complete":true,"start_tx_end_us":277134,"start_tx_uncertainty_us":22,"running_observed":true,"running_earliest_us":308044,"running_latest_us":308068,"stop_operation_id":0,"stop_admission":"not_attempted","stop_state":"empty","stop_execution":"not_transmitted","stop_completion":"not_observed","stage":"staged","stage_execution":"acknowledged","stage_readback":"match","stage_tx_complete":true,"stage_tx_end_us":231138,"stage_read_latest_us":242241,"stage_status":"OK","stage_detail":0},{"address":2,"operation_id":14,"admission":"admitted","status":"OK","detail":0,"start":"started","state":"succeeded","outcome":"observed","execution":"acknowledged","setup_execution":"not_transmitted","completion":"observed","uncertain":false,"interrupted_by_stop":false,"effective_native":200,"start_tx_complete":true,"start_tx_end_us":284192,"start_tx_uncertainty_us":22,"running_observed":true,"running_earliest_us":314140,"running_latest_us":314164,"stop_operation_id":0,"stop_admission":"not_attempted","stop_state":"empty","stop_execution":"not_transmitted","stop_completion":"not_observed","stage":"staged","stage_execution":"acknowledged","stage_readback":"match","stage_tx_complete":true,"stage_tx_end_us":246786,"stage_read_latest_us":257889,"stage_status":"OK","stage_detail":0},{"address":4,"operation_id":15,"admission":"admitted","status":"OK","detail":0,"start":"started","state":"succeeded","outcome":"observed","execution":"acknowledged","setup_execution":"not_transmitted","completion":"observed","uncertain":false,"interrupted_by_stop":false,"effective_native":200,"start_tx_complete":true,"start_tx_end_us":291250,"start_tx_uncertainty_us":22,"running_observed":true,"running_earliest_us":322308,"running_latest_us":322332,"stop_operation_id":0,"stop_admission":"not_attempted","stop_state":"empty","stop_execution":"not_transmitted","stop_completion":"not_observed","stage":"staged","stage_execution":"acknowledged","stage_readback":"match","stage_tx_complete":true,"stage_tx_end_us":262434,"stage_read_latest_us":273537,"stage_status":"OK","stage_detail":0}],"host_serial":{"known":true,"baud":115200,"format":"8N1","generation":1}}')
GROUP_MOVE_SEQUENTIAL = json.loads('{"type":"group","profile":"ess_rs","id":9,"command":"group-move","command_id":9,"operation_id":20,"group_kind":"move","ok":true,"state":"succeeded","declaration":1,"binding_generation":1,"aborted":false,"failed_address":0,"started_us":398058,"finished_us":504673,"count":3,"request":{"relative":true,"value":[50,1],"unit":"steps","frame":0,"speed_rpm":60,"setup":"write","start":"sequential"},"on_failure":"leave","start_tx_spread_us":35158,"running_bound_spread_us":33667,"members":[{"address":1,"operation_id":21,"admission":"admitted","status":"OK","detail":0,"start":"started","state":"succeeded","outcome":"observed","execution":"acknowledged","setup_execution":"acknowledged","completion":"observed","uncertain":false,"interrupted_by_stop":false,"effective_native":50,"start_tx_complete":true,"start_tx_end_us":410636,"start_tx_uncertainty_us":22,"running_observed":true,"running_earliest_us":443210,"running_latest_us":443234,"stop_operation_id":0,"stop_admission":"not_attempted","stop_state":"empty","stop_execution":"not_transmitted","stop_completion":"not_observed","stage":"not_attempted","stage_execution":"not_transmitted","stage_readback":"not_read","stage_tx_complete":false,"stage_tx_end_us":0,"stage_read_latest_us":0,"stage_status":"OK","stage_detail":0},{"address":2,"operation_id":22,"admission":"admitted","status":"OK","detail":0,"start":"started","state":"succeeded","outcome":"observed","execution":"acknowledged","setup_execution":"acknowledged","completion":"observed","uncertain":false,"interrupted_by_stop":false,"effective_native":50,"start_tx_complete":true,"start_tx_end_us":425686,"start_tx_uncertainty_us":22,"running_observed":true,"running_earliest_us":455326,"running_latest_us":455350,"stop_operation_id":0,"stop_admission":"not_attempted","stop_state":"empty","stop_execution":"not_transmitted","stop_completion":"not_observed","stage":"not_attempted","stage_execution":"not_transmitted","stage_readback":"not_read","stage_tx_complete":false,"stage_tx_end_us":0,"stage_read_latest_us":0,"stage_status":"OK","stage_detail":0},{"address":4,"operation_id":23,"admission":"admitted","status":"OK","detail":0,"start":"started","state":"succeeded","outcome":"observed","execution":"acknowledged","setup_execution":"acknowledged","completion":"observed","uncertain":false,"interrupted_by_stop":false,"effective_native":50,"start_tx_complete":true,"start_tx_end_us":445794,"start_tx_uncertainty_us":22,"running_observed":true,"running_earliest_us":476853,"running_latest_us":476877,"stop_operation_id":0,"stop_admission":"not_attempted","stop_state":"empty","stop_execution":"not_transmitted","stop_completion":"not_observed","stage":"not_attempted","stage_execution":"not_transmitted","stage_readback":"not_read","stage_tx_complete":false,"stage_tx_end_us":0,"stage_read_latest_us":0,"stage_status":"OK","stage_detail":0}],"host_serial":{"known":true,"baud":115200,"format":"8N1","generation":1}}')
GROUP_STOP_TERMINAL = json.loads('{"type":"group","profile":"ess_rs","id":10,"command":"group-stop","command_id":10,"operation_id":24,"group_kind":"stop","ok":true,"state":"succeeded","declaration":1,"binding_generation":1,"aborted":false,"failed_address":0,"started_us":2559056,"finished_us":2596423,"count":3,"stop_policy":"fast","members":[{"address":1,"operation_id":25,"admission":"admitted","status":"OK","detail":0,"state":"succeeded","outcome":"observed","execution":"acknowledged","completion":"observed","uncertain":false,"raw_alarm":0,"raw_motion":1},{"address":2,"operation_id":26,"admission":"admitted","status":"OK","detail":0,"state":"succeeded","outcome":"observed","execution":"acknowledged","completion":"observed","uncertain":false,"raw_alarm":0,"raw_motion":1},{"address":4,"operation_id":27,"admission":"admitted","status":"OK","detail":0,"state":"succeeded","outcome":"observed","execution":"acknowledged","completion":"observed","uncertain":false,"raw_alarm":0,"raw_motion":1}],"host_serial":{"known":true,"baud":115200,"format":"8N1","generation":1}}')
GROUP_READ_TERMINAL = json.loads('{"type":"group","profile":"ess_rs","id":11,"command":"group-read-state","command_id":11,"operation_id":28,"group_kind":"read_state","ok":true,"state":"succeeded","declaration":1,"binding_generation":1,"aborted":false,"failed_address":0,"started_us":5677458,"finished_us":5743261,"count":3,"members":[{"address":1,"operation_id":29,"admission":"admitted","status":"OK","detail":0,"read_state":"succeeded","state_known":true,"raw_alarm":0,"raw_motion":1,"raw_inputs":0,"position_known":true,"raw_position":0},{"address":2,"operation_id":30,"admission":"admitted","status":"OK","detail":0,"read_state":"succeeded","state_known":true,"raw_alarm":0,"raw_motion":1,"raw_inputs":0,"position_known":true,"raw_position":0},{"address":4,"operation_id":31,"admission":"admitted","status":"OK","detail":0,"read_state":"succeeded","state_known":true,"raw_alarm":0,"raw_motion":1,"raw_inputs":0,"position_known":true,"raw_position":0}],"host_serial":{"known":true,"baud":115200,"format":"8N1","generation":1}}')
GROUP_SHOW = json.loads('{"type":"reply","profile":"ess_rs","id":12,"command":"group-show","ok":true,"result":"done","bus_traffic":false,"capacity":15,"count":3,"declaration":1,"binding_generation":1,"sequencing":false,"operations":{"set":1,"read_state":28,"move":20,"stops":[24,0]},"members":[{"address":1,"target":1,"generation":1,"configuration_generation":1,"current":true,"identity_known":true,"raw_model":20202,"raw_version":41,"raw_active_node":1,"config_known":true,"profile_known":true,"profile":[10,100,100,60,0,0],"inputs":[0,0,0,0],"outputs":[0,0],"start_speed_relation_required":false,"input_sources":["default","default","default","default"],"output_sources":["default","default"],"board":null},{"address":2,"target":2,"generation":1,"configuration_generation":1,"current":true,"identity_known":true,"raw_model":20202,"raw_version":41,"raw_active_node":2,"config_known":true,"profile_known":true,"profile":[10,100,100,60,0,0],"inputs":[0,0,0,0],"outputs":[0,0],"start_speed_relation_required":false,"input_sources":["default","default","default","default"],"output_sources":["default","default"],"board":null},{"address":4,"target":4,"generation":1,"configuration_generation":1,"current":true,"identity_known":true,"raw_model":20202,"raw_version":41,"raw_active_node":4,"config_known":true,"profile_known":true,"profile":[10,100,100,60,0,0],"inputs":[1,0,0,0],"outputs":[0,0],"start_speed_relation_required":false,"input_sources":["default","default","default","default"],"output_sources":["default","default"],"board":null}]}')
GROUP_STATUS = json.loads('{"type":"reply","profile":"ess_rs","id":13,"command":"group-status","ok":true,"result":"done","bus_traffic":false,"capacity":15,"count":3,"declaration":1,"binding_generation":1,"sequencing":false,"operations":{"set":1,"read_state":28,"move":20,"stops":[24,0]},"members":[{"address":1,"current":true,"motion_fresh":true,"io_fresh":true,"feedback_fresh":true,"raw_alarm":0,"raw_motion":1,"raw_inputs":0,"position_known":true,"raw_position":0,"age_ms":3211,"settling":false,"settle_until_us":0,"reserved":false},{"address":2,"current":true,"motion_fresh":true,"io_fresh":true,"feedback_fresh":true,"raw_alarm":0,"raw_motion":1,"raw_inputs":0,"position_known":true,"raw_position":0,"age_ms":3189,"settling":false,"settle_until_us":0,"reserved":false},{"address":4,"current":true,"motion_fresh":false,"io_fresh":false,"feedback_fresh":false,"raw_alarm":0,"raw_motion":1,"raw_inputs":0,"position_known":true,"raw_position":0,"age_ms":null,"settling":false,"settle_until_us":0,"reserved":false}]}')
GROUP_MOVE_ARGS = ("relative", "200", "steps", "native", "60", "configured", "on-failure", "leave")
GROUP_SEQUENTIAL_ARGS = ("relative", "50") + GROUP_MOVE_ARGS[2:6] + ("start", "sequential") + GROUP_MOVE_ARGS[6:]


class DriveGroupRouteTests(unittest.TestCase):
    """Host validation of the multi-drive 02 group routes; no device is opened."""

    def session(self, handler):
        self.clock = Clock()
        self.port = Serial(handler)
        console = bench.Console(self.port, clock=self.clock, sleeper=self.clock.sleep)
        console.identify(timeout_s=0.1)
        return console

    @staticmethod
    def routed(terminals, mutate=None, accepted_fields=None):
        """Answer group commands with their acceptance and one re-correlated terminal."""
        state = dict(next_operation=200)
        def handler(i, command, args):
            if command != "group":
                return Serial.normal(i, command, args)
            name = "group-read-state" if args[:2] == ["read", "state"] else "group-" + args[0]
            item = copy.deepcopy(terminals[name])
            if item.get("type") == "reply":  # Local view.
                item.update(id=i)
                if mutate: mutate(item)
                return encoded(item)
            state["next_operation"] += 10
            operation = state["next_operation"]
            item.update(id=i, command_id=i, operation_id=operation)
            if mutate: mutate(item)
            accepted = reply(i, name, result="accepted", address=0, operation_id=operation, **(accepted_fields or {}))
            return encoded(accepted) + encoded(item)
        return handler

    TERMINALS = {"group-set": GROUP_SET_TERMINAL, "group-move": GROUP_MOVE_TERMINAL, "group-stop": GROUP_STOP_TERMINAL,
                 "group-read-state": GROUP_READ_TERMINAL, "group-show": GROUP_SHOW, "group-status": GROUP_STATUS}

    def test_grammar_rejects_before_transmission(self):
        console = self.session(Serial.normal)
        before = len(self.port.writes)
        invalid = (("group-set", ()), ("group-set", tuple(str(a) for a in range(1, 17))), ("group-set", ("1", "1")),
                   ("group-set", ("0",)), ("group-set", ("248",)), ("group-set", ("01",)),
                   ("group-show", ("1",)), ("group-read-state", ("state",)), ("group-stop", ()),
                   ("group-stop", ("slow",)), ("group-wiring", ("4", "x4", "unconnected")),
                   ("group-wiring", ("4", "x0")), ("group-move", GROUP_MOVE_ARGS[:-2]),
                   ("group-move", GROUP_MOVE_ARGS[:-1] + ("stop",)),
                   ("group-move", ("absolute",) + GROUP_MOVE_ARGS[1:]),
                   ("group-move", GROUP_MOVE_ARGS[:6] + ("setup", "stored") + GROUP_MOVE_ARGS[6:]),
                   ("group-move", GROUP_MOVE_ARGS[:6] + ("basis", "actual") + GROUP_MOVE_ARGS[6:]),
                   ("group-move", ("relative", "50", "steps", "native", "6.5", "configured", "on-failure", "leave")),
                   ("group-move", GROUP_MOVE_ARGS[:6] + ("setup", "verify") + GROUP_MOVE_ARGS[6:]),
                   ("group-move", GROUP_MOVE_ARGS[:6] + ("start", "later") + GROUP_MOVE_ARGS[6:]),
                   ("group-move", GROUP_MOVE_ARGS[:6] + ("start", "sequential", "setup", "write") + GROUP_MOVE_ARGS[6:]),
                   ("group-set", ["1"]), ("group-set", ("1\nprobe",)))
        for command, tokens in invalid:
            with self.subTest(command=command, tokens=tokens), self.assertRaises(ValueError):
                console.command(command, host_args=tokens)
        self.assertEqual(len(self.port.writes), before)
        self.assertTrue(console.synchronized)
        self.assertEqual(bench.group_arguments("group-move", GROUP_MOVE_ARGS)["on_failure"], "leave")
        self.assertEqual(bench.group_arguments("group-move", GROUP_MOVE_ARGS)["start"], "staged")
        self.assertEqual(bench.group_arguments("group-move", GROUP_SEQUENTIAL_ARGS)["start"], "sequential")
        verify = GROUP_MOVE_ARGS[:6] + ("setup", "verify", "start", "sequential") + GROUP_MOVE_ARGS[6:]
        self.assertEqual(bench.group_arguments("group-move", verify)["setup"], "verify")
        self.assertEqual(len(bench.group_arguments("group-set", tuple(str(a) for a in range(1, 16)))["addresses"]), 15)
        self.assertEqual(bench.group_arguments("group-move", GROUP_MOVE_ARGS[:6] + ("setup", "write", "on-failure", "stop", "fast"))["on_failure"], "stop_fast")

    def test_views_are_local_and_carry_no_operation(self):
        console = self.session(self.routed(self.TERMINALS))
        show = console.command("group-show")
        self.assertEqual([m["address"] for m in show["members"]], [1, 2, 4])
        status = console.command("group-status")
        self.assertIsNone(status["members"][2]["age_ms"])
        self.assertFalse(console.operations)
        self.assertEqual([line.decode().split()[1:] for line in self.port.writes[1:]], [["group", "show"], ["group", "status"]])
        for fields in (dict(bus_traffic=True), dict(capacity=5), dict(operation_id=3), dict(count=2),
                       dict(members=[dict(address=1, current=True)] * 3), dict(operations=dict(set=1)), dict(result="accepted")):
            def mutate(item, fields=fields): item.update(fields)
            console = self.session(self.routed(self.TERMINALS, mutate))
            with self.subTest(fields=fields), self.assertRaises(bench.BenchError):
                console.command("group-show")

    def test_member_wiring_sources_and_board_are_checked(self):
        def member(index, **fields):
            def mutate(item):
                item["members"][index].update(fields)
            return mutate
        def drop(index, key):
            def mutate(item):
                del item["members"][index][key]
            return mutate
        board = dict(inputs=[2, 2, 2, 2], outputs=[2, 1])
        accepted = member(2, inputs=[2, 2, 2, 0], outputs=[2, 1], input_sources=["board", "board", "board", "host"],
                          output_sources=["board", "board"], board=board)
        show = self.session(self.routed(self.TERMINALS, accepted)).command("group-show")
        self.assertEqual(show["members"][2]["board"], board)
        self.assertEqual(show["members"][2]["input_sources"][3], "host")
        for mutate, message in ((drop(0, "input_sources"), "older than the board fixture table"),
                                (drop(1, "board"), "older than the board fixture table"),
                                (member(0, input_sources=["default"] * 3), "invalid member wiring sources"),
                                (member(0, output_sources=["default", "nowhere"]), "declaration source"),
                                (member(2, input_sources=["board"] * 4), "board source without the board value"),
                                (member(1, inputs=[2, 0, 0, 0]), "default source with a connected value")):
            console = self.session(self.routed(self.TERMINALS, mutate))
            with self.subTest(message=message), self.assertRaisesRegex(bench.BenchError, message):
                console.command("group-show")

    def test_wiring_and_clear_replies_match_request(self):
        cleared = dict(GROUP_SHOW, command="group-clear", count=0, members=[])
        wiring = dict(GROUP_SHOW, command="group-wiring")
        console = self.session(self.routed({"group-clear": cleared, "group-wiring": wiring}))
        self.assertEqual(console.command("group-wiring", host_args=("4", "x0", "unconnected"))["members"][2]["inputs"][0], 1)
        self.assertEqual(console.command("group-clear")["count"], 0)
        self.assertEqual(self.port.writes[-2].decode().split()[1:], ["group", "wiring", "4", "x0", "unconnected"])
        console = self.session(self.routed({"group-wiring": wiring}))
        with self.assertRaises(bench.BenchError):
            console.command("group-wiring", host_args=("4", "x1", "unconnected"))
        console = self.session(self.routed({"group-clear": dict(GROUP_SHOW, command="group-clear")}))
        with self.assertRaises(bench.BenchError):
            console.command("group-clear")

    def test_group_operations_route_one_terminal_each(self):
        console = self.session(self.routed(self.TERMINALS))
        for command, args in (("group-set", ("1", "2", "4")), ("group-read-state", ()),
                              ("group-move", GROUP_MOVE_ARGS), ("group-stop", ("fast",))):
            with self.subTest(command=command):
                handle = console.begin(command, host_args=args)
                terminal = console.wait(handle, release=command == "group-move")
                self.assertEqual(terminal["type"], "group")
                self.assertEqual(terminal["command_id"], handle.id)
        wire = [line.decode().split()[1:] for line in self.port.writes[1:]]
        self.assertEqual(wire[:5], [["group", "set", "1", "2", "4"], ["group", "read", "state"], ["group", "move", *GROUP_MOVE_ARGS],
                                    ["release", str(console.last_operation_id - 10)], ["group", "stop", "fast"]])
        # The firmware replaces a delivered set/read result; the harness mirrors it.
        console.wait(console.begin("group-set", host_args=("1", "2", "4")))
        self.assertEqual(sum(o.command == "group-set" for o in console.operations.values()), 1)

    def test_group_terminal_inconsistencies_are_rejected(self):
        def member(index, **fields):
            def mutate(item):
                item["members"][index].update(fields)
            return mutate
        cases = (
            ("group-set", ("1", "2", "3"), None),  # Members differ from the request.
            ("group-set", ("1", "2", "4"), member(1, join="absent")),
            ("group-move", GROUP_MOVE_ARGS, member(0, start="unknown")),
            ("group-move", GROUP_MOVE_ARGS, member(1, stop_operation_id=77, stop_admission="admitted")),
            ("group-move", GROUP_MOVE_ARGS, member(2, completion="not_observed")),
            ("group-move", GROUP_MOVE_ARGS, lambda item: item.update(aborted=True)),
            ("group-move", GROUP_MOVE_ARGS, lambda item: item.update(failed_check="start_speed_relation")),
            ("group-move", GROUP_MOVE_ARGS, lambda item: item.update(on_failure="stop_fast")),
            ("group-move", GROUP_MOVE_ARGS, member(0, operation_id=0)),
            ("group-stop", ("normal",), None),  # Policy differs.
            ("group-stop", ("fast",), member(0, completion="not_observed")),
            ("group-read-state", (), lambda item: item.update(state="failed")),
            ("group-read-state", (), lambda item: item.update(group_kind="move")),
        )
        for command, args, mutate in cases:
            with self.subTest(command=command, args=args):
                console = self.session(self.routed(self.TERMINALS, mutate))
                with self.assertRaises(bench.BenchError):
                    console.wait(console.begin(command, host_args=args))

    def test_failed_group_move_keeps_member_outcomes_independent(self):
        failed = copy.deepcopy(GROUP_MOVE_TERMINAL)
        failed.update(ok=False, state="failed", aborted=True, failed_address=2, on_failure="stop_fast")
        failed["members"][1].update(start="unknown", state="failed", outcome="transport_error", execution="unknown",
                                    completion="not_observed", uncertain=True, stop_operation_id=31, stop_admission="admitted",
                                    stop_state="succeeded", stop_execution="acknowledged", stop_completion="observed")
        failed["members"][0].update(stop_operation_id=30, stop_admission="admitted", stop_state="succeeded",
                                    stop_execution="acknowledged", stop_completion="observed", interrupted_by_stop=True,
                                    state="failed", outcome="cancelled", completion="not_observed", uncertain=True)
        failed["members"][2].update(start="not_sent", state="failed", outcome="cancelled", execution="not_transmitted",
                                    setup_execution="not_transmitted", completion="not_observed", start_tx_complete=False,
                                    start_tx_end_us=0, start_tx_uncertainty_us=0, running_observed=False,
                                    running_earliest_us=0, running_latest_us=0)
        args = GROUP_MOVE_ARGS[:-1] + ("stop", "fast")
        console = self.session(self.routed({"group-move": failed}))
        terminal = console.wait(console.begin("group-move", host_args=args))
        self.assertEqual([m["start"] for m in terminal["members"]], ["started", "unknown", "not_sent"])
        # A policy stop for a member whose start never left is rejected.
        failed["members"][2].update(stop_operation_id=32, stop_admission="admitted")
        console = self.session(self.routed({"group-move": failed}))
        with self.assertRaises(bench.BenchError):
            console.wait(console.begin("group-move", host_args=args))

    def test_group_refusal_names_only_a_requested_member(self):
        def refused(address, result="unavailable"):
            def handler(i, command, args):
                if command != "group":
                    return Serial.normal(i, command, args)
                return encoded(reply(i, "group-set", ok=False, result=result, address=address, operation_id=0))
            return handler
        self.assertFalse(self.session(refused(2)).command("group-set", host_args=("1", "2"))["ok"])
        self.assertFalse(self.session(refused(0, "busy")).command("group-set", host_args=("1", "2"))["ok"])
        with self.assertRaises(bench.BenchError):
            self.session(refused(4)).command("group-set", host_args=("1", "2"))

    def test_group_stops_use_their_own_two_retained_slots(self):
        def handler(i, command, args):
            if command != "group":
                return Serial.normal(i, command, args)
            return encoded(reply(i, "group-stop", result="accepted", address=0, operation_id=500 + i))
        console = self.session(handler)
        first = console.begin("group-stop", host_args=("normal",))
        second = console.begin("group-stop", host_args=("fast",))
        self.assertTrue(first.accepted and second.accepted)
        self.assertEqual(sum(bench.operation_quota(o.command) == "group-stop" for o in console.operations.values()), 2)
        with self.assertRaises(bench.BenchError):
            console.begin("group-stop", host_args=("fast",))  # Both group stops still pending.

    def test_sequential_and_staged_terminals_follow_their_mode(self):
        console = self.session(self.routed({"group-move": GROUP_MOVE_SEQUENTIAL}))
        terminal = console.wait(console.begin("group-move", host_args=GROUP_SEQUENTIAL_ARGS))
        self.assertEqual(terminal["request"]["start"], "sequential")
        self.assertEqual(self.port.writes[-1].decode().split()[1:], ["group", "move", *GROUP_SEQUENTIAL_ARGS])
        # The mode on the line must be the requested one, with matching staging evidence.
        for terminal_fixture, args in ((GROUP_MOVE_SEQUENTIAL, GROUP_MOVE_ARGS), (GROUP_MOVE_TERMINAL, GROUP_SEQUENTIAL_ARGS)):
            console = self.session(self.routed({"group-move": terminal_fixture}))
            with self.assertRaises(bench.BenchError):
                console.wait(console.begin("group-move", host_args=args))
        for member_fields in (dict(stage="not_attempted"), dict(stage_readback="mismatch"), dict(setup_execution="acknowledged"),
                              dict(stage="failed")):
            def mutate(item, member_fields=member_fields):
                item["members"][1].update(member_fields)
            console = self.session(self.routed({"group-move": GROUP_MOVE_TERMINAL}, mutate))
            with self.subTest(fields=member_fields), self.assertRaises(bench.BenchError):
                console.wait(console.begin("group-move", host_args=GROUP_MOVE_ARGS))

    def test_failed_stage_means_no_member_started(self):
        failed = copy.deepcopy(GROUP_MOVE_TERMINAL)
        failed.update(ok=False, state="failed", aborted=True, failed_address=2, failed_check="stage_failed")
        for member in failed["members"]:
            member.update(start="not_sent", state="failed", outcome="cancelled", execution="not_transmitted",
                          completion="not_observed", start_tx_complete=False, start_tx_end_us=0, start_tx_uncertainty_us=0,
                          running_observed=False, running_earliest_us=0, running_latest_us=0, effective_native=200)
        failed["members"][1].update(stage="failed", stage_readback="mismatch", stage_status="ILLEGAL_VALUE")
        failed["members"][2].update(stage="not_attempted", stage_execution="not_transmitted", stage_readback="not_read",
                                    stage_tx_complete=False, stage_tx_end_us=0, stage_read_latest_us=0)
        console = self.session(self.routed({"group-move": failed}))
        terminal = console.wait(console.begin("group-move", host_args=GROUP_MOVE_ARGS))
        self.assertEqual([m["stage"] for m in terminal["members"]], ["staged", "failed", "not_attempted"])
        failed["members"][0].update(start="started", execution="acknowledged", state="succeeded", outcome="observed",
                                    completion="observed")
        console = self.session(self.routed({"group-move": failed}))
        with self.assertRaises(bench.BenchError):
            console.wait(console.begin("group-move", host_args=GROUP_MOVE_ARGS))

    def test_full_capacity_group_line_fits_the_host_bound(self):
        line = copy.deepcopy(GROUP_MOVE_TERMINAL)
        member = line["members"][0]
        line["members"] = [dict(member, address=a, operation_id=4294967000 + a) for a in range(1, bench.GROUP_CAPACITY + 1)]
        line["count"] = bench.GROUP_CAPACITY
        self.assertLess(len(json.dumps(line, separators=(",", ":"))), bench.MAX_LINE)
        console = self.session(self.routed({"group-move": line}))
        terminal = console.wait(console.begin("group-move", host_args=GROUP_MOVE_ARGS))
        self.assertEqual(len(terminal["members"]), 15)

class GroupMemberPlanTests(unittest.TestCase):
    """Inert host assembly and exact submitted evidence; no motor traffic."""

    session = DriveGroupRouteTests.session
    routed = staticmethod(DriveGroupRouteTests.routed)

    @staticmethod
    def intent(value, relative=True, generation=1):
        return dict(relative=relative, wrapped=False, value=[value, 1], unit="steps", frame=0,
                    configuration_generation=generation, basis=0, path=2, tie=0, rounding=0,
                    maximum_quantization_error=0, approximate=False, rational_radians=True, radians=0,
                    maximum_approximation_error=0, speed_rpm=60, ramp=1, setup="write")

    @classmethod
    def view(cls, count=3):
        view = copy.deepcopy(GROUP_SHOW)
        if count != 3:
            view["members"] = [dict(copy.deepcopy(view["members"][0]), address=a, target=a, raw_active_node=a) for a in range(1, count + 1)]
        view["count"] = count
        view["plan"] = dict(active=False, declaration=0, binding_generation=0, count=0, start="staged", on_failure="none", members=[])
        for member in view["members"]:
            address = member["address"]
            member.update(configuration_operation_id=10 + address, motion_operation_id=20 + address, feedback_operation_id=20 + address,
                          reference_current=False, reference=dict(target=0, address=0, generation=0, configuration_generation=0,
                          native_known=False, native_position=0, basis=0, source=0, observed_us=0, maximum_age_us=0))
            member["axis"] = dict(ok=True, code="OK", detail=0, bus_traffic=False, motion_command=False, wire_motion="not_requested",
                                  configuration_generation=1, target=address, address=address, binding_generation=1,
                                  operator_scales=[dict(numerator=0, denominator=1, source=0) for _ in range(5)])
        return view

    @classmethod
    def terminal(cls, view):
        result = copy.deepcopy(GROUP_MOVE_TERMINAL)
        result.update(individual=True, request=dict(start=view["plan"]["start"]), on_failure=view["plan"]["on_failure"], count=view["count"])
        template = result["members"][0]
        intents = {m["address"]: m["request"] for m in view["plan"]["members"]}
        result["members"] = [dict(copy.deepcopy(template), address=m["address"], operation_id=301 + i,
                                  request=copy.deepcopy(intents[m["address"]]), effective_native=intents[m["address"]]["value"][0])
                             for i, m in enumerate(view["members"])]
        return result

    def planner(self, *, count=3, mutate=None, defer=False):
        view = self.view(count)
        self.retained = []
        def handler(i, command, args):
            if command != "group":
                return Serial.normal(i, command, args)
            if args[:2] == ["plan", "submit"]:
                terminal = self.terminal(view)
                terminal.update(id=i, command_id=i, operation_id=300)
                if mutate:
                    mutate(terminal)
                accepted = encoded(reply(i, "group-move", result="accepted", address=0, operation_id=300))
                if defer:
                    self.retained.append(encoded(terminal))
                    return accepted
                return accepted + encoded(terminal)
            name = "group-" + "-".join(args[:2]) if args[0] == "plan" else "group-" + args[0]
            if args[:2] == ["plan", "begin"]:
                parsed = bench.group_arguments(name, tuple(args[2:]))
                view["plan"] = dict(active=True, declaration=1, binding_generation=1, count=0, members=[], **parsed)
            elif args[:2] == ["plan", "add"]:
                parsed = bench.group_arguments(name, tuple(args[2:]))
                value = bench.Fraction(parsed["value"])
                intent = self.intent(value.numerator, parsed["relative"])
                intent.update(value=[value.numerator, value.denominator], unit=parsed["unit"],
                              frame=("native", "motor", "load").index(parsed["frame"]), speed_rpm=parsed["speed_rpm"], setup=parsed["setup"])
                view["plan"]["members"].append(dict(address=parsed["address"], request=intent))
                view["plan"]["count"] += 1
            elif args[:2] == ["plan", "clear"]:
                view["plan"].update(active=False, count=0, members=[])
            item = copy.deepcopy(view)
            item.update(id=i, command=name)
            return encoded(item)
        return self.session(handler)

    def assemble(self, console, addresses=(1, 2, 4)):
        console.command("group-plan-begin", host_args=("on-failure", "leave"))
        for index, address in enumerate(addresses):
            console.command("group-plan-add", host_args=(str(address), "absolute" if index == 2 else "relative",
                            str((index + 1) * (-25 if index % 2 else 50)), "steps", "native", "60", "configured"))

    def test_new_grammar_rejects_before_tx(self):
        console = self.session(Serial.normal)
        before = len(self.port.writes)
        bad = (("group-plan-begin", ()), ("group-plan-begin", ("on-failure", "stop")),
               ("group-start-speed-inspect", ("0",)), ("group-start-speed-inspect", ("248",)),
               ("group-start-speed-install", ("1", "1", "1", "1", "1", "10")),
               ("group-start-speed-install", ("1", "1", "1", "1", "0", "10", "47")),
               ("group-start-speed-install", ("4", "4294967296", "1", "1", "1", "10", "47")),
               ("group-start-speed-install", ("4", "1", "1", "1", "1", "3001", "47")),
               ("group-start-speed-install", ("4", "1", "1", "1", "1", "10", "0")),
               ("group-plan-begin", ("start", "broadcast", "on-failure", "leave")),
               ("group-plan-add", ("1", "angle", "50", "steps", "native", "60", "configured")),
               ("group-plan-add", ("1", "relative", "50", "steps", "native", "60", "configured", "setup", "stored")),
               ("group-plan-add", ("1", "absolute", "1/0", "steps", "native", "60", "configured")),
               ("group-reference", ("1", "1", "1", "1", "10", "20", "0", "1000")),
               ("group-reference", ("1", "1", "1", "1", "10", "20", "0", "4294967296", "command-coordinate-qualified")))
        for command, args in bad:
            with self.subTest(command=command, args=args), self.assertRaises(ValueError):
                console.command(command, host_args=args)
        with self.assertRaises(ValueError):
            console.command("group-plan-submit")
        self.assertEqual(len(self.port.writes), before)

    def test_plan_is_inert_until_complete_explicit_submit(self):
        console = self.planner()
        console.command("group-plan-begin", host_args=("on-failure", "leave"))
        console.command("group-plan-add", host_args=("1", "relative", "50", "steps", "native", "60", "configured"))
        with self.assertRaises(ValueError):
            console.command("group-plan-submit")
        self.assertFalse(console.operations)
        console.command("group-plan-clear")
        self.assemble(console)
        self.assertFalse(console.operations)
        terminal = console.command("group-plan-submit")
        self.assertTrue(terminal["ok"])
        self.assertEqual([m["request"]["relative"] for m in terminal["members"]], [True, True, False])
        self.assertEqual(sum(b"group plan submit" in line for line in self.port.writes), 1)
        self.assertIsNone(console.group_plan)

    def test_plan_expectation_is_frozen_and_not_replayed(self):
        console = self.planner(defer=True)
        self.assemble(console)
        cached = console.group_plan
        handle = console.begin("group-plan-submit")
        cached["members"][0]["request"]["value"][0] = 999
        self.port.input.extend(self.retained[0])
        self.assertTrue(console.wait(handle)["ok"])
        self.assertEqual(handle.group_plan["members"][0]["request"]["value"], [50, 1])
        self.assertEqual(sum(b"group plan submit" in line for line in self.port.writes), 1)

    def test_forged_member_intents_and_bindings_are_rejected(self):
        mutations = (lambda t: t["members"][0]["request"].update(value=[51, 1]),
                     lambda t: t["members"][1]["request"].update(frame=1),
                     lambda t: t["members"][2]["request"].update(relative=True),
                     lambda t: t["members"][0]["request"].update(configuration_generation=2),
                     lambda t: t.update(declaration=2), lambda t: t["members"].reverse(),
                     lambda t: t["members"][1].update(address=8), lambda t: t.update(individual=False))
        for mutate in mutations:
            console = self.planner(mutate=mutate)
            self.assemble(console)
            with self.subTest(mutate=mutate), self.assertRaises(bench.BenchError):
                console.command("group-plan-submit")
            self.assertEqual(sum(b"group plan submit" in line for line in self.port.writes), 1)
            self.assertFalse(console.synchronized)

    def test_common_value_and_frame_are_checked_exactly(self):
        for fields in (dict(value=[201, 1]), dict(frame=1)):
            console = self.session(self.routed({"group-move": GROUP_MOVE_TERMINAL}, lambda item: item["request"].update(fields)))
            with self.assertRaises(bench.BenchError):
                console.command("group-move", host_args=GROUP_MOVE_ARGS)
        console = self.session(self.routed({"group-move": GROUP_MOVE_TERMINAL}))
        args = ("relative", "400/2") + GROUP_MOVE_ARGS[2:]
        self.assertTrue(console.command("group-move", host_args=args)["ok"])

    def test_full_capacity_plan_and_terminal_fit_fixed_limits(self):
        console = self.planner(count=15)
        self.assemble(console, tuple(range(1, 16)))
        inspected = console.command("group-plan-show")
        self.assertLess(len(encoded(inspected)), bench.MAX_LINE)
        self.assertEqual(inspected["plan"]["count"], 15)
        terminal = console.command("group-plan-submit")
        self.assertEqual(len(terminal["members"]), 15)
        self.assertLess(len(encoded(terminal)), bench.MAX_LINE)
        self.assertTrue(all(len(line) <= 128 and len(line.split()) <= 22 for line in self.port.writes))

    def test_explicit_reference_matches_every_binding_and_revoke(self):
        tokens = ("1", "1", "1", "1", "11", "21", "-50", "1000000", "command-coordinate-qualified")
        def handler(mutate=None):
            def respond(i, command, args):
                if command != "group":
                    return Serial.normal(i, command, args)
                view = self.view()
                view.update(id=i, command="group-reference")
                if args[-1] != "revoke":
                    member = view["members"][0]
                    member.update(reference_current=True)
                    member["reference"].update(target=1, address=1, generation=1, configuration_generation=1,
                                               native_known=True, native_position=-50, source=4, observed_us=100, maximum_age_us=1000000)
                if mutate:
                    mutate(view)
                return encoded(view)
            return respond
        console = self.session(handler())
        self.assertTrue(console.command("group-reference", host_args=tokens)["ok"])
        self.assertTrue(console.command("group-reference", host_args=("1", "revoke"))["ok"])
        self.assertFalse(console.operations)
        changes = (lambda t: t.update(declaration=2),
                   lambda t: t["members"][0]["reference"].update(native_position=0),
                   lambda t: t["members"][0]["reference"].update(configuration_generation=2),
                   lambda t: t["members"][0]["reference"].update(source=3),
                   lambda t: t["members"][0].update(feedback_operation_id=22),
                   lambda t: t["members"][0]["reference"].update(maximum_age_us=0))
        for change in changes:
            console = self.session(handler(change))
            with self.subTest(change=change), self.assertRaises(bench.BenchError):
                console.command("group-reference", host_args=tokens)

    def test_oversized_member_command_is_rejected_without_tx(self):
        console = self.session(Serial.normal)
        before = len(self.port.writes)
        console.next_id = 0xFFFFFFFF
        tokens = ("247", "absolute", "-9223372036854775808/18446744073709551615", "fullsteps", "native", "65535", "configured", "setup", "verify")
        with self.assertRaises(ValueError):
            console.command("group-plan-add", host_args=tokens)
        self.assertEqual(len(self.port.writes), before)
        self.assertTrue(console.synchronized)

    def test_stale_inert_plan_remains_inspectable_but_cannot_submit(self):
        plan = dict(active=True, declaration=1, binding_generation=1, count=3, start="staged", on_failure="leave",
                    members=[dict(address=a, request=self.intent(50)) for a in (1, 2, 4)])
        for command in ("group-show", "group-status", "group-clear"):
            view = copy.deepcopy(GROUP_STATUS) if command == "group-status" else self.view()
            view.update(command=command, declaration=2, binding_generation=3, plan=copy.deepcopy(plan))
            if command == "group-clear":
                view.update(count=0, members=[])
            console = self.session(self.routed({command: view}))
            reply = console.command(command)
            self.assertEqual(reply["plan"], plan)
            writes = len(self.port.writes)
            with self.subTest(command=command), self.assertRaises(ValueError):
                console.command("group-plan-submit")
            self.assertEqual(len(self.port.writes), writes)
            self.assertEqual(console.group_plan, plan)
            self.assertTrue(console.synchronized)

    def test_refused_submission_preserves_the_inert_plan(self):
        view = self.view()
        view["plan"] = dict(active=True, declaration=1, binding_generation=1, count=3, start="staged", on_failure="leave",
                            members=[dict(address=a, request=self.intent(50)) for a in (1, 2, 4)])
        def handler(i, command, args):
            if command != "group":
                return Serial.normal(i, command, args)
            if args == ["plan", "submit"]:
                return encoded(reply(i, "group-move", ok=False, result="unavailable", address=2, operation_id=0))
            return encoded(dict(copy.deepcopy(view), id=i))
        console = self.session(handler)
        console.command("group-show")
        saved = copy.deepcopy(console.group_plan)
        self.assertFalse(console.command("group-plan-submit")["ok"])
        self.assertEqual(console.group_plan, saved)
        self.assertFalse(console.operations)
        self.assertEqual(sum(b"group plan submit" in line for line in self.port.writes), 1)


PROFILE_STAGE_ARGS = ("20", "40", "100", "0", "7000", "0", "1")


def profile_stage_terminal(request_id, *, unchanged=False):
    """Independent FC03 six words, FC10 0x0021/5, FC03 five words."""
    before = [30, 50, 50, 60, 0, 5000]
    candidate = before[1:] if unchanged else [20, 40, 100, 0, 7000]
    empty = dict(step=0, event=0, raw_hex="", received_length=0, tx_accepted=0,
        tx_complete=False, response_confirmed=False, qualified=False, execution_unknown=False,
        earliest_us=0, latest_us=0, delivered_us=0, transport_detail=0, status="OK", detail=0, frame_error=0)
    def evidence(step, prefix, tx_size, start):
        raw = bytes(prefix)
        raw += bench.wire_crc(raw).to_bytes(2, "little")
        return dict(empty, step=step, raw_hex=raw.hex(), received_length=len(raw), tx_accepted=tx_size,
            tx_complete=True, response_confirmed=True, qualified=True,
            earliest_us=start, latest_us=start+20, delivered_us=start+40)
    return reply(request_id, "motion-profile-stage", type="profile_stage", command_id=request_id,
        operation_id=request_id+100, profile_stage=True, recovery=False, address=1, target_generation=9,
        configuration_generation=3, serial_generation=1, pending=False, staged=True, unchanged=unchanged,
        cancelled=False, execution="not_transmitted" if unchanged else "acknowledged", error="none",
        word_order=0, candidate=candidate, original=list(before), before=before,
        readback=list(candidate), readback_known=True,
        started_us=1000, deadline_us=10000, finished_us=1240 if unchanged else 1640,
        prior_evidence=evidence(0, bytes((1,3,12))+b"".join(w.to_bytes(2,"big") for w in before), 8, 1200),
        write_evidence=dict(empty) if unchanged else evidence(0, (1,16,0,0x21,0,5), 19, 1400),
        readback_evidence=dict(empty) if unchanged else evidence(1, bytes((1,3,10))+b"".join(w.to_bytes(2,"big") for w in candidate),8,1600))


class ProfileArchiveTests(unittest.TestCase):
    session = Framing.session

    @staticmethod
    def archive():
        return dict(schema=bench.PROFILE_ARCHIVE_SCHEMA, address=1, order=0,
                    words=[3000,20,40,100,0,7000], model=0x4EEA, firmware=0x1234)

    @staticmethod
    def route_stage(terminal, *, mutate_result=None):
        retained = {}
        def handler(i, command, args):
            if command == "motion-profile" and args[0] == "stage":
                item = copy.deepcopy(terminal)
                item.update(id=i, command_id=i, operation_id=i+100)
                retained[i+100] = item
                return encoded(reply(i,"motion-profile-stage",result="accepted",operation_id=i+100,address=1))+encoded(item)
            if command == "result":
                item = dict(retained[int(args[0])], id=i, command="result",type="reply")
                if mutate_result: mutate_result(item)
                return encoded(item)
            if command == "release": retained.pop(int(args[0]),None)
            return Serial.normal(i,command,args)
        return handler

    def test_archive_roundtrip_raw_start_is_advisory_and_no_generations(self):
        with tempfile.TemporaryDirectory() as temp:
            path=Path(temp)/"profile.json"
            saved=self.archive()
            bench.save_profile_archive(path,saved)
            loaded=bench.load_profile_archive(path)
            self.assertEqual(loaded,saved)
            self.assertEqual(bench.profile_archive_arguments(loaded),(*PROFILE_STAGE_ARGS,"20202","4660"))
            loaded["words"][0]=65535
            self.assertEqual(bench.profile_archive_arguments(loaded),bench.profile_archive_arguments(saved))
            with self.assertRaises(FileExistsError): bench.save_profile_archive(path,saved)

    def test_archive_rejects_extra_fields_wrong_types_and_unbounded_files(self):
        mutations=(lambda x:x.update(generation=9),lambda x:x.update(saved=True),lambda x:x.update(schema="other"),
            lambda x:x.update(address=True),lambda x:x.update(address=0),lambda x:x.update(address=248),
            lambda x:x.update(order=True),lambda x:x.update(order=2),lambda x:x.update(words=x["words"][:5]),
            lambda x:x["words"].__setitem__(0,1.0),lambda x:x["words"].__setitem__(3,False),
            lambda x:x.update(model=-1),lambda x:x.pop("firmware"),lambda x:x.update(firmware=65536))
        for mutate in mutations:
            data=self.archive();mutate(data)
            with self.subTest(mutate=mutate),self.assertRaises(ValueError): bench.profile_archive(data,stage=True)
        with tempfile.TemporaryDirectory() as temp:
            path=Path(temp)/"profile.json"
            for raw in ('{"schema":1,"schema":2}', '{"words":NaN}', ' '*4097, '[]'):
                path.write_text(raw)
                with self.assertRaises(ValueError): bench.load_profile_archive(path)

    def test_raw_out_of_range_export_is_retained_but_stage_names_target_range(self):
        for order, words in ((0,[0x1000,0]),(1,[0,0x1000])):
            data=self.archive();data.update(order=order);data["words"][4:]=words
            with tempfile.TemporaryDirectory() as temp:
                path=Path(temp)/"raw.json";bench.save_profile_archive(path,data)
                self.assertEqual(json.loads(path.read_text())["words"],data["words"])
                with self.assertRaisesRegex(ValueError,"target_range"): bench.load_profile_archive(path)
        # Above default motion policy, but within native wire bounds: staging is valid.
        data=self.archive();data["words"][3]=3000
        self.assertEqual(bench.profile_archive(data,stage=True)["words"][3],3000)

    def test_stage_grammar_bounds_and_mismatched_address_send_nothing(self):
        console=self.session();before=len(self.port.writes)
        for tokens in (None,(),PROFILE_STAGE_ARGS[:6],(*PROFILE_STAGE_ARGS,"1"),
                       ("2001",*PROFILE_STAGE_ARGS[1:]),(*PROFILE_STAGE_ARGS[:5],"2","1"),
                       (*PROFILE_STAGE_ARGS[:3],"4096","0","0","1"),
                       (*PROFILE_STAGE_ARGS[:6],"0"),(*PROFILE_STAGE_ARGS[:6],"1\nstop")):
            with self.assertRaises(ValueError): console.begin("motion-profile-stage",host_args=tokens)
        with self.assertRaises(ValueError): console.begin("motion-profile-stage",host_args=PROFILE_STAGE_ARGS,address=2)
        self.assertEqual(len(self.port.writes),before)
        console.next_id=0xFFFFFFFF
        line=f"@{console.next_id} motion-profile stage {' '.join(PROFILE_STAGE_ARGS)} 65535 65535"
        self.assertLess(len(line),128);self.assertLessEqual(len(line.split()),22)

    def test_success_and_unchanged_results_are_retained_until_explicit_release(self):
        for unchanged in (False,True):
            terminal=profile_stage_terminal(2,unchanged=unchanged)
            tokens=tuple(map(str,[*terminal["candidate"],0,1]))
            console=self.session(self.route_stage(terminal))
            handle=console.begin("motion-profile-stage",host_args=tokens)
            result=console.wait(handle)
            self.assertTrue(result["staged"]);self.assertEqual(result["unchanged"],unchanged)
            self.assertIn(handle.operation_id,console.operations)
            inspected=console.command("result",operation_id=handle.operation_id)
            self.assertEqual(inspected["candidate"],terminal["candidate"])
            console.command("release",operation_id=handle.operation_id)
            self.assertNotIn(handle.operation_id,console.operations)
            writes=[line.decode().split()[1:] for line in self.port.writes]
            self.assertEqual(sum(line[:2]==["motion-profile","stage"] for line in writes),1)
            self.assertFalse(any(line[0] in ("move","enable","save","recover") for line in writes))

    def test_write_uncertainty_and_cancelled_readback_remain_failed_without_replay(self):
        for case in ("lost-ack","partial-tx","cancelled"):
            cancellation=case=="cancelled"
            item=profile_stage_terminal(2)
            item.update(ok=False,staged=False,error="cancelled" if cancellation else "write",cancelled=cancellation)
            if not cancellation:
                item["write_evidence"].update(event=2,raw_hex="",received_length=0,response_confirmed=False,
                    qualified=False,execution_unknown=True,earliest_us=0,latest_us=0)
                item.update(execution="unknown",readback_known=False,readback=[0]*5)
                item["readback_evidence"]=dict(profile_stage_terminal(2,unchanged=True)["readback_evidence"])
                if case=="partial-tx":item["write_evidence"].update(tx_accepted=3,tx_complete=False)
            console=self.session(self.route_stage(item))
            handle=console.begin("motion-profile-stage",host_args=PROFILE_STAGE_ARGS)
            result=console.wait(handle)
            self.assertFalse(result["ok"]);self.assertEqual(result["execution"],item["execution"])
            self.assertEqual(len(self.port.writes),2)
            console.command("result",operation_id=handle.operation_id)
            self.assertEqual(len(self.port.writes),3)

    def test_corrupted_or_invented_candidate_proof_is_rejected(self):
        mutations=(lambda x:x.update(staged=False),lambda x:x.update(cancelled=True),
            lambda x:x.update(execution="not_transmitted"),lambda x:x.update(readback_known=False),
            lambda x:x.update(profile_stage=False),lambda x:x.update(home=True),lambda x:x.update(word_order=1),
            lambda x:x["before"].__setitem__(2,99),lambda x:x["readback"].__setitem__(1,99),
            lambda x:x["write_evidence"].update(raw_hex="01100021000491C2"),
            lambda x:x["prior_evidence"].update(latest_us=11000,delivered_us=11000),
            lambda x:x["write_evidence"].update(execution_unknown=True),
            lambda x:x["readback_evidence"].update(delivered_us=99999))
        for mutate in mutations:
            item=profile_stage_terminal(2);mutate(item)
            console=self.session(self.route_stage(item))
            with self.subTest(mutate=mutate),self.assertRaises(bench.BenchError):
                console.command("motion-profile-stage",host_args=PROFILE_STAGE_ARGS)

    def test_result_after_host_restart_and_immutable_terminal(self):
        item=profile_stage_terminal(2)
        def handler(i,command,args):
            if command=="result":return encoded(dict(item,id=i,command="result",type="reply"))
            return Serial.normal(i,command,args)
        console=self.session(handler)
        self.assertTrue(console.command("result",operation_id=102)["staged"])
        console=self.session(self.route_stage(item,mutate_result=lambda x:x.update(deadline_us=10001)))
        handle=console.begin("motion-profile-stage",host_args=PROFILE_STAGE_ARGS);console.wait(handle)
        with self.assertRaisesRegex(bench.BenchError,"immutable retained terminal"):
            console.command("result",operation_id=handle.operation_id)

    def test_dedicated_candidate_result_quota_rejects_silent_replacement(self):
        console=self.session(self.route_stage(profile_stage_terminal(2)))
        console.wait(console.begin("motion-profile-stage",host_args=PROFILE_STAGE_ARGS))
        self.assertEqual(bench.operation_quota("motion-profile-stage"),"motion-profile-stage")
        with self.assertRaisesRegex(bench.BenchError,"retained result quota"):
            console.begin("motion-profile-stage",host_args=PROFILE_STAGE_ARGS)

    def test_archive_cli_loads_before_port_access_and_rejects_mismatched_address(self):
        prefix=["--port","fake","--log","unused.jsonl"]
        with tempfile.TemporaryDirectory() as temp:
            path=Path(temp)/"profile.json";bench.save_profile_archive(path,self.archive())
            args=bench.arguments(prefix+["motion-profile","stage",str(path),"--wiring","x0","unconnected"])
            self.assertEqual(args.profile_candidate,self.archive())
            self.assertEqual(args.wiring,[["x0","unconnected"]])
            with redirect_stderr(io.StringIO()):
                for tail in (("motion-profile","stage"),("motion-profile","export",str(path)),
                             ("motion-profile","read",str(path)),
                             ("--address","2","motion-profile","stage",str(path))):
                    with self.assertRaises(SystemExit):bench.arguments(prefix+list(tail))

    @staticmethod
    def transfer_handler(*, profile_failure=False, stage_failure=False):
        terminal=profile_stage_terminal(2)
        if stage_failure:
            terminal.update(ok=False,staged=False,error="write",execution="unknown",readback_known=False,readback=[0]*5)
            terminal["write_evidence"].update(event=2,raw_hex="",received_length=0,response_confirmed=False,
                qualified=False,execution_unknown=True,earliest_us=0,latest_us=0)
            terminal["readback_evidence"]=dict(profile_stage_terminal(2,unchanged=True)["readback_evidence"])
        stage=ProfileArchiveTests.route_stage(terminal)
        def handler(i,command,args):
            if command=="useaddr":return encoded(reply(i,command,result="done",operation_id=0,address=int(args[0])))
            if command=="wiring":return encoded(reply(i,command,result="done",target=1,address=1,generation=9,
                configuration_generation=3,inputs=[1,0,0,0],outputs=[0,0],bus_traffic=False, **WIRING_KEYS))
            if command=="read":
                kind=args[0];item=typed_terminal(i,kind)
                if kind=="config":
                    item["config"]["raw"]["word_order"]=0
                    prefix=bytes((1,3,6,0,1,0,1,0,0))
                    item["steps"][2]["rx"]=(prefix+bench.wire_crc(prefix).to_bytes(2,"little")).hex()
                return encoded(reply(i,item["command"],result="accepted",operation_id=i+100,address=1,read_kind=kind))+encoded(item)
            if command=="motion-profile" and args[0]!="stage":
                item=motion_profile_reply(i,args[0],pending=args[0]=="read")
                if profile_failure:item.update(ok=False,result="busy")
                return encoded(item)
            return stage(i,command,args)
        return handler

    def test_export_and_fresh_host_import_use_checked_reads_and_one_explicit_stage(self):
        with tempfile.TemporaryDirectory() as temp:
            path=Path(temp)/"profile.json"
            console=self.session(self.transfer_handler())
            exported=bench.profile_archive_campaign(console,action="export",path=path,address=1,timeout_s=1)
            self.assertEqual(exported["words"],[30,50,50,60,0,5000])
            first=[line.decode().split()[1:] for line in self.port.writes]
            self.assertFalse(any(line[:2]==["motion-profile","stage"] for line in first))
            # New host process/state: only the file carries candidate bytes.
            candidate=self.archive();path.write_text(json.dumps(candidate))
            console=self.session(self.transfer_handler())
            result=bench.profile_archive_campaign(console,action="stage",path=path,address=1,timeout_s=1,
                                                  wiring=(("x0","unconnected"),))
            self.assertTrue(result["staged"]);self.assertIn(result["operation_id"],console.operations)
            sent=[line.decode().split()[1:] for line in self.port.writes]
            self.assertEqual(sent[-1],["motion-profile","stage",*PROFILE_STAGE_ARGS,"20202","4660"])
            self.assertEqual([line[:2] for line in sent if line[0]=="read"],[["read","config"],["read","identity"],["read","state"]])
            self.assertEqual([line for line in sent if line[0]=="wiring"],[["wiring","x0","unconnected"]])
            self.assertFalse(any(line[0] in ("move","enable","save","recover","stop") for line in sent))
            self.assertNotIn(["release",str(result["operation_id"])],sent)
            self.assertEqual(console.motion_profile["original"],exported["words"])

    def test_fresh_binding_mismatches_and_failed_snapshot_never_submit_candidate(self):
        for key in ("order","model","firmware","address","snapshot"):
            console=self.session(self.transfer_handler(profile_failure=key=="snapshot"))
            candidate=self.archive()
            if key=="order":candidate.update(order=1);candidate["words"][4:]=[7000,0]
            elif key in ("model","firmware"):candidate[key]+=1
            elif key=="address":candidate["address"]=2
            with tempfile.TemporaryDirectory() as temp,self.subTest(key=key):
                path=Path(temp)/"candidate.json";bench.save_profile_archive(path,candidate)
                with self.assertRaises((ValueError,bench.BenchError)):
                    bench.profile_archive_campaign(console,action="stage",path=path,address=1,timeout_s=1)
            self.assertFalse(any(b"motion-profile stage" in line for line in self.port.writes))

    def test_failed_archive_stage_keeps_unknown_result_and_sends_no_rollback(self):
        with tempfile.TemporaryDirectory() as temp:
            path=Path(temp)/"candidate.json";bench.save_profile_archive(path,self.archive())
            console=self.session(self.transfer_handler(stage_failure=True))
            with self.assertRaisesRegex(bench.BenchError,"profile candidate failed"):
                bench.profile_archive_campaign(console,action="stage",path=path,address=1,timeout_s=1)
            retained=list(console.operations.values())
            self.assertEqual(len(retained),1);self.assertEqual(retained[0].terminal["execution"],"unknown")
            sent=[line.decode().split()[1:] for line in self.port.writes]
            self.assertEqual(sum(line[:2]==["motion-profile","stage"] for line in sent),1)
            self.assertFalse(any(line[:2] in (["motion-profile","restore"],["recover"],["stop","fast"]) for line in sent))

    def test_restore_target_range_refusal_preserves_raw_snapshot_evidence(self):
        def handler(i,command,args):
            if command!="motion-profile":return Serial.normal(i,command,args)
            item=motion_profile_reply(i,args[0])
            item["original"][4:]=item["current"][4:]=[0x1000,0]
            prefix=bytes((1,3,12))+b"".join(w.to_bytes(2,"big") for w in item["current"])
            item["rx_hex"]=(prefix+bench.wire_crc(prefix).to_bytes(2,"little")).hex()
            if args[0]=="restore":item.update(ok=False,result="target_range")
            return encoded(item)
        console=self.session(handler)
        original=console.command("motion-profile",host_args=("inspect",))
        refused=console.command("motion-profile",host_args=("restore",))
        self.assertEqual(refused["result"],"target_range")
        for key in ("original","current","rx_hex","deadline_us","session_ok","error"):
            self.assertEqual(refused[key],original[key])


class TargetPairTests(unittest.TestCase):
    session = Framing.session

    def test_explicit_native_values_or_source_required_before_tx(self):
        confirmation = "triggers-inhibited"
        console = self.session()
        self.assertEqual(bench.target_pair_arguments(("update", "247", "-268435455", "268435455", confirmation)),
                         dict(pair_kind="update", address=247, expected=-268435455, requested=268435455))
        self.assertEqual(bench.target_pair_arguments(("settle", "1", "4294967295", confirmation))["source_id"], 0xFFFFFFFF)
        for tokens in ((), ("update", "1", "0", "1"), ("update", "1", "0", "1", "inhibited"),
                       ("update", "1", "-268435456", "0", confirmation), ("update", "1", "0", "268435456", confirmation),
                       ("update", "1", "0", "1\nstop", confirmation), ("update", "1", "0", True, confirmation),
                       ("update", "1", "+1", "0", confirmation), ("update", "1", "0x0", "1", confirmation),
                       ("restore", "0", "1", confirmation), ("settle", "248", "1", confirmation),
                       ("restore", "1", "0", confirmation), ("settle", "1", "4294967296", confirmation),
                       ("restore", "1", "123", "0", confirmation), ("retry", "1", "123", confirmation)):
            with self.subTest(tokens=tokens), self.assertRaises(ValueError):
                console.begin("target-pair", host_args=tokens)
        for address in (True, 2):
            with self.assertRaises(ValueError):
                console.begin("target-pair", address=address, host_args=("restore", "1", "123", confirmation))
        self.assertEqual(len(self.port.writes), 1)

    def test_admission_refusal_does_not_send_another_command(self):
        def handler(i, command, args):
            if command == "version":
                return Serial.normal(i, command, args)
            self.assertEqual((command, args), ("target-pair", ["restore", "1", "12", "triggers-inhibited"]))
            return encoded(reply(i, command, result="busy", address=1, operation_id=0, ok=False))
        console = self.session(handler)
        self.assertFalse(console.command("target-pair", host_args=("restore", "1", "12", "triggers-inhibited"))["ok"])
        self.assertFalse(console.operations)
        self.assertEqual(len(self.port.writes), 2)


def check_position_readiness(executable):
    output = subprocess.check_output([executable, "--emit-position-readiness"], text=True, timeout=10)
    records = [json.loads(line, object_pairs_hook=bench.unique_object) for line in output.splitlines()]
    assert [r["id"] for r in records] == list(range(129, 138))
    clock = Clock()
    def handler(i, command, args):
        if command == "version":
            return Serial.normal(i, command, args)
        return encoded(dict(records.pop(0), id=i))
    console = bench.Console(Serial(handler, fragment=17), clock=clock, sleeper=clock.sleep)
    console.identify()
    def inspect():
        return console.command("motion-profile", host_args=("inspect",))
    def move(speed):
        return console.begin("move-relative", address=4, move_args=("4000","steps","native",str(speed),"configured"))
    before = inspect()
    assert before["start_speed_relation_required"] and not before["start_speed_relation_valid"]
    assert before["original"] == [30,100,100,60,65535,61536] and before["current"] == [30,100,100,60,0,5000]
    missing = console.wait(move(60))
    assert missing["operation_id"] == 0 and missing["reason"] == "start_speed_relation"
    binding = tuple(str(before[k]) for k in ("binding_generation", "configuration_generation", "serial_generation"))
    route = "motion-profile-start-speed-relation"
    receipt = console.command(route, host_args=("30","47","4",*binding))
    assert receipt["qualified_us"] >= before["delivered_us"]
    rejected = console.command(route, host_args=("30","1","1",*binding))
    assert not rejected["ok"] and rejected["result"] == "binding_changed"
    after = inspect()
    assert after["start_speed_relation_valid"] and after["relation_qualified_us"] == receipt["qualified_us"]
    low = console.wait(move(46))
    assert low["operation_id"] == 0 and low["reason"] == "start_speed_above_request"
    revoked = console.wait(move(60))
    assert revoked["address"] == 4 and revoked["operation_id"] == 0 and revoked["reason"] == "start_speed_relation"
    again = console.command(route, host_args=("30","47","4",*binding))
    assert again["qualified_us"] > receipt["qualified_us"]
    assert "reason" not in records[0] and move(60).accepted and not records


def check_target_pair_fixtures(executables):
    """Run each real accepted, terminal, inspection and release line through the host."""
    assert len(executables) == 2 and Path(executables[0]).resolve() != Path(executables[1]).resolve()
    scenarios = {
        "success": ("restore_due", "restored"), "unchanged": ("none",), "drift": ("none",),
        "lost": ("unresolved",), "mismatch": ("unresolved",), "rejected": ("unresolved",),
        "rejected-restore": ("restore_due", "unresolved"),
        "lost-restore": ("restore_due", "unresolved"), "restore-mismatch": ("restore_due", "unresolved"),
        "settle": ("restore_due", "unresolved", "restored"),
    }

    def replay(records, states, unchanged):
        clock = Clock()
        def handler(i, command, args):
            if command == "version":
                return Serial.normal(i, command, args)
            assert records and (records[0]["id"], records[0]["command"]) == (i, command)
            data = encoded(records.pop(0))
            if command == "target-pair":
                data += encoded(records.pop(0))
            return data
        port = Serial(handler, fragment=17)
        console = bench.Console(port, clock=clock, sleeper=clock.sleep)
        console.identify()
        source = None
        for kind, state in zip(("update", "restore", "settle"), states):
            values = ("65538", "65538" if unchanged else "196612") if kind == "update" else (str(source),)
            tokens = (kind, "1", *values, "triggers-inhibited")
            handle = console.begin("target-pair", host_args=tokens)
            live = console.wait(handle)
            assert port.writes[-1].decode().split()[1:] == ["target-pair", *tokens]
            assert live["pair_state"] == state and live["unchanged"] == unchanged
            assert live["ok"] == (unchanged or state in ("restored", "restore_due"))
            if kind == "update":
                source = handle.operation_id
            if state != "none":
                assert live["source_id"] == source and live["original"] == [1, 2] and live["candidate"] == [3, 4]
            inspected = console.command("result", operation_id=handle.operation_id)
            assert inspected["source_id"] == live["source_id"]
            assert console.command("release", operation_id=handle.operation_id)["ok"] and not console.operations
            assert (console.target_pair_pin is not None) == (state in ("restore_due", "unresolved"))
        assert not records and len(port.writes) == 1 + 3 * len(states)

    for scenario, states in scenarios.items():
        frontends = []
        for executable in executables:
            output = subprocess.check_output([executable, "--emit-target-pair", scenario], text=True, timeout=10)
            records = [json.loads(line, object_pairs_hook=bench.unique_object) for line in output.splitlines()]
            assert len(records) == 4 * len(states)
            if scenario.startswith("rejected"):
                assert records[-3]["execution"] == "rejected" and not records[-3]["readback_known"]
            if scenario.startswith("lost"):
                assert records[-3]["execution"] == "unknown" and not records[-3]["readback_known"]
            frontends.append(records)
            replay(list(records), states, scenario == "unchanged")
        assert frontends[0] == frontends[1], "Arduino/IDF target pair evidence differs"
        if scenario == "settle":
            # A new host has no local submission handle. Identical inspections
            # are valid, stale or changed results cannot clear uncertainty.
            update, inverse, settled = records[2], records[6], records[10]
            changed = dict(settled, operation_id=inverse["operation_id"])
            pending = dict(settled, pending=True, result="pending", finished_us=0,
                           pair_state="unresolved", execution="not_transmitted", error="write")
            for stale in (update, changed, pending):
                replies = [update, inverse, inverse, stale]
                def inspect(i, command, args):
                    if command == "version":
                        return Serial.normal(i, command, args)
                    return encoded(dict(replies.pop(0), id=i))
                clock = Clock()
                console = bench.Console(Serial(inspect), clock=clock, sleeper=clock.sleep)
                console.identify()
                for row in replies[:3]:
                    console.command("result", operation_id=row["operation_id"])
                try:
                    console.command("result", operation_id=stale["operation_id"])
                except bench.BenchError:
                    assert console.target_pair_pin["state"] == "unresolved"
                else:
                    raise AssertionError("target pair accepted a stale or changed result")
            profile = motion_profile_reply(1)
            profile["delivered_us"] = inverse["finished_us"] + 1
            handle = bench.Command(console, 1, "motion-profile", 0, 1, 1, None, 0)
            handle.host_args = ("inspect",)
            console._check_motion_profile(handle, profile)
            assert console.target_pair_pin["last"] == (0, 5000)
            assert console.target_pair_pin["state"] == "unresolved"
            # Reacquired generations after recovery permit an observation only.
            recovered = copy.deepcopy(records)
            for record in recovered[9:11]:
                record["target_generation"] += 1
                record["configuration_generation"] += 1
            replay(recovered, states, False)
            # A stop can cancel a read-only settlement while its FC03 is still in flight.
            settle = records[10]
            pending = dict(settle, pending=True, result="pending", finished_us=0, cancelled=True,
                           pair_state="unresolved", prior_known=False, before=[0, 0],
                           prior_evidence=settle["readback_evidence"], last=[1, 4])
            cancelled = dict(settle, ok=False, error="cancelled", cancelled=True, pair_state="unresolved")
            replies = [records[6], pending, cancelled]
            def handler(i, command, args):
                if command == "version":
                    return Serial.normal(i, command, args)
                return encoded(dict(replies.pop(0), id=i))
            clock = Clock()
            console = bench.Console(Serial(handler), clock=clock, sleeper=clock.sleep)
            console.identify()
            console.command("result", operation_id=records[6]["operation_id"])
            assert console.command("result", operation_id=settle["operation_id"])["pending"]
            result = console.command("result", operation_id=settle["operation_id"])
            assert result["last"] == [1, 2] and result["cancelled"] and console.target_pair_pin is not None
        if scenario != "success":
            continue
        # Reject malformed or contradictory host evidence before accepting the terminal.
        for index, field, value in (
                (1, "word_order", 1), (1, "original", [2, 1]), (1, "source_id", 0), (1, "address", 4),
                (1, "pair_kind", "restore"), (1, "profile_stage", True), (1, "requested", 196613),
                (1, "prior_known", False), (1, "before", [2, 1]), (1, "triggers_inhibited", False),
                (1, "execution", "unknown"), (1, "candidate", [4, 3]), (1, "last", [3, 5]),
                (1, "write_evidence.tx_accepted", 19), (1, "write_evidence.raw_hex", "0110002100055000"),
                (1, "write_evidence.step", 0), (1, "write_evidence.tx_accepted", 0),
                (1, "prior_evidence.raw_hex", "010304000200019A33"), (1, "readback_evidence.raw_hex", "010304000100022A32"),
                (1, "prior_evidence.raw_hex", "010304000100020000"), (1, "readback_evidence.qualified", False),
                (1, "readback", [4, 3]), (2, "readback_known", False), (5, "original", [2, 1]),
                (5, "host_serial.baud", 9600), (5, "target_generation", 999), (5, "configuration_generation", 999),
                (5, "pair_state", "restore_due")):
            bad = copy.deepcopy(records)
            node = bad[index]
            if "." in field:
                parent, field = field.split(".")
                node = node[parent]
            node[field] = value
            try:
                replay(bad, states, False)
            except bench.BenchError:
                continue
            raise AssertionError(f"target pair accepted changed record {index} field {field}")


def check_profile_stage_fixtures(executables):
    """Feed production Arduino/IDF result JSON through the ordinary host routes."""
    assert len(executables)==2 and Path(executables[0]).resolve()!=Path(executables[1]).resolve()
    by_frontend=[]
    for executable in executables:
        check_position_readiness(executable)
        records=[]
        for scenario in ("success","unchanged","lost-ack","cancelled","malformed-prior","malformed-write","malformed-readback"):
            output=subprocess.check_output([executable,"--emit-profile-stage",scenario],text=True,timeout=10)
            assert len(output.encode("utf-8"))<=bench.MAX_LINE
            record=json.loads(output,object_pairs_hook=bench.unique_object)
            assert record["type"]=="reply" and record["command"]=="result" and record["profile_stage"] is True
            clock=Clock();port=Serial()
            console=bench.Console(port,clock=clock,sleeper=clock.sleep)
            console._check_profile_stage(record,None)
            assert record["staged"]==(scenario in ("success","unchanged"))
            assert record["unchanged"]==(scenario=="unchanged")
            assert record["execution"]==("not_transmitted" if scenario in ("unchanged","malformed-prior") else
                                         "unknown" if scenario in ("lost-ack","malformed-write") else "acknowledged")
            assert record["cancelled"]==(scenario=="cancelled")
            terminal=dict(copy.deepcopy(record),type="profile_stage",command="motion-profile-stage")
            tokens=tuple(map(str,[*record["candidate"],record["word_order"],record["address"]]))
            port=Serial(ProfileArchiveTests.route_stage(terminal),fragment=17)
            console=bench.Console(port,clock=clock,sleeper=clock.sleep)
            console.identify(timeout_s=.1)
            handle=console.begin("motion-profile-stage",host_args=tokens,timeout_s=.1)
            live=console.wait(handle)
            inspected=console.command("result",operation_id=handle.operation_id,timeout_s=.1)
            for key in ("prior_evidence","write_evidence","readback_evidence","before","original","candidate"):
                assert live[key]==inspected[key]==record[key]
            assert len(port.writes)==3 and handle.operation_id in console.operations
            records.append(record)
        for phase in ("prior", "write", "readback"):
            output=subprocess.check_output([executable,"--emit-profile-stage","pending-stop-"+phase],text=True,timeout=10)
            assert len(output.encode("utf-8"))<=bench.MAX_LINE
            record=json.loads(output,object_pairs_hook=bench.unique_object)
            assert record["pending"] and record["cancelled"] and not record["staged"] and record["error"]=="cancelled"
            # A new host can inspect a cancelled candidate while its frame still settles.
            clock=Clock()
            def handler(i,command,args):
                return encoded(dict(record,id=i)) if command=="result" else Serial.normal(i,command,args)
            port=Serial(handler,fragment=17)
            console=bench.Console(port,clock=clock,sleeper=clock.sleep)
            console.identify(timeout_s=.1)
            inspected=console.command("result",operation_id=record["operation_id"],timeout_s=.1)
            assert inspected["pending"] and inspected["error"]=="cancelled" and console.synchronized
            assert len(port.writes)==2 and b"result" in port.writes[-1]
            records.append(record)
        for restored in (False,True):
            args=[executable,"--emit-profile-snapshot-after-stage"]+(["restored"] if restored else [])
            output=subprocess.check_output(args,text=True,timeout=10)
            assert len(output.encode("utf-8"))<=bench.MAX_LINE
            record=json.loads(output,object_pairs_hook=bench.unique_object)
            assert record["command"]=="motion-profile" and record["request"]=="inspect"
            assert not record["session_ok"] and not record["restored"] and record["closure_qualified"]
            clock=Clock()
            def handler(i,command,args):
                return encoded(dict(record,id=i)) if command=="motion-profile" else Serial.normal(i,command,args)
            port=Serial(handler,fragment=17)
            console=bench.Console(port,clock=clock,sleeper=clock.sleep)
            console.identify(timeout_s=.1)
            inspected=console.command("motion-profile",host_args=("inspect",),timeout_s=.1)
            assert inspected["original"]==record["original"] and inspected["rx_hex"]==record["rx_hex"]
            records.append(record)
        by_frontend.append(records)
    assert by_frontend[0]==by_frontend[1],"Arduino/IDF production candidate evidence differs"


def check_member_receipt(original, install):
    """Malformed receipts cannot qualify a member or cause a second installation."""
    for change in (dict(address=2), dict(target=1), dict(serial_generation=0), dict(declaration=2),
                   dict(configuration_generation=2), dict(binding_generation=True), dict(bus_traffic=True),
                   dict(raw_word=31), dict(profile_words=[30] * 5), dict(minimum_rpm=58),
                   dict(qualified_us=original["now_us"] + 1), dict(profile_observed_us=original["now_us"] + 1),
                   dict(maximum_age_us=500, qualified_us=original["now_us"] - 500,
                        profile_observed_us=original["now_us"]), dict(input_functions=[1, 2, 3, False]),
                   dict(operation_id=0), dict(config={}), dict(start_speed_relation_required=False),
                   dict(start_speed_relation_valid=False), dict(raw_active_node=2), dict(profile_fresh=False)):
        def malformed(request_id, command, args):
            if command == "group":
                return encoded(dict(original, id=request_id, **change))
            return Serial.normal(request_id, command, args)
        clock = Clock()
        port = Serial(malformed)
        client = bench.Console(port, clock=clock, sleeper=clock.sleep)
        client.identify(timeout_s=.1)
        try:
            client.command(install[0], host_args=install[1])
        except bench.BenchError:
            assert len(port.writes) == 2
        else:
            raise AssertionError(f"accepted malformed installation receipt: {change}")


def check_group_member_fixtures(executables):
    """Feed both production console frontends through the real bounded host route."""
    checked = []
    inspect = ("group-start-speed-inspect", ("4",))
    move = ("group-move", ("relative", "50", "steps", "native", "60", "configured", "on-failure", "leave"))
    def install(address, minimum, declaration="1"):
        return "group-start-speed-install", (address, declaration, "1", "1", "1", "30", minimum)
    requests = (("group-show", ()), inspect, move, ("group-start-speed-inspect", ("3",)),
                install("4", "59", "2"), install("1", "47"), install("2", "51"), install("4", "59"), inspect,
                ("group-plan-begin", ("start", "staged", "on-failure", "leave")),
                ("group-plan-add", ("4", "absolute", "100", "steps", "native", "60", "configured")),
                ("group-plan-add", ("1", "relative", "50", "steps", "native", "60", "configured")),
                ("group-plan-add", ("2", "relative", "-25", "steps", "native", "60", "configured")),
                ("group-plan-show", ()), ("group-plan-submit", ()), inspect, move)
    for executable in executables:
        output = subprocess.check_output([executable, "--emit-member-fixtures"], text=True, timeout=10)
        records = [json.loads(line) for line in output.splitlines() if line.startswith("{")]
        packets = []
        for record in records:
            if not packets or packets[-1][0]["id"] != record["id"]:
                packets.append([])
            packets[-1].append(record)
        assert len(packets) == len(requests), "member fixture route count differs"
        cursor = 0
        def handler(request_id, command, args):
            nonlocal cursor
            if command != "group":
                return Serial.normal(request_id, command, args)
            packet = copy.deepcopy(packets[cursor]); cursor += 1
            for record in packet:
                original_id = record["id"]
                record["id"] = request_id
                if record.get("command_id") == original_id:
                    record["command_id"] = request_id
            return b"".join(encoded(record) for record in packet)
        clock = Clock(); port = Serial(handler)
        console = bench.Console(port, clock=clock, sleeper=clock.sleep)
        console.identify(timeout_s=.1)
        outputs = [console.command(command, host_args=args) for command, args in requests]
        assert [m["start_speed_relation_required"] for m in outputs[0]["members"]] == [False, False, True]
        assert outputs[1]["profile_words"] == [30, 100, 100, 60, 0, 5000]
        assert outputs[3]["reason"] == "not_a_member" and outputs[4]["reason"] == "declaration_changed"
        assert [m["minimum_rpm"] for m in outputs[5:8]] == [47, 51, 59]
        assert outputs[7]["qualified_us"] == outputs[8]["qualified_us"] < outputs[8]["now_us"]
        for inspection, refusal in (outputs[1:3], outputs[-2:]):
            assert inspection["start_speed_relation_required"] and not inspection["start_speed_relation_valid"]
            assert refusal["address"] == 4 and refusal["reason"] == "start_speed_relation" and not refusal["operation_id"]
        terminal = outputs[-3]
        assert terminal["failed_check"] == "none"
        assert terminal["individual"] and terminal["ok"] and [m["address"] for m in terminal["members"]] == [1, 2, 4]
        assert [m["request"]["value"] for m in terminal["members"]] == [[50, 1], [-25, 1], [100, 1]]
        assert [m["request"]["relative"] for m in terminal["members"]] == [True, True, False]
        assert len(port.writes) == len(requests) + 2 and port.writes[-3].split()[1] == b"release"
        assert port.writes[2].endswith(b" group start-speed inspect 4\n")
        check_member_receipt(packets[7][0], requests[7])
        assert port.writes[8].endswith(b" group start-speed install 4 1 1 1 1 30 59\n")
        assert all(len(line) <= 128 and len(line.split()) <= 22 for line in port.writes)
        checked.append(outputs)
    assert checked[0] == checked[1], "Arduino/IDF member intent or retained evidence differs"


class ConnectedSettingsTests(unittest.TestCase):
    """Wired bench 03: input facts for settings routes and named refusals."""

    class FactsConsole:
        """Records each command; answers reads and installs like the firmware's JSON."""
        def __init__(self, functions=(1, 2, 3, 0), polarity=0, refuse=None):
            self.calls, self.events = [], []
            self.functions, self.polarity, self.refuse = functions, polarity, refuse

        def emit(self, event, **fields):
            self.events.append((event, fields))

        def command(self, name, **kwargs):
            self.calls.append((name, kwargs))
            if name == "read-config":
                inputs = [dict(function=f, known=True, wiring=2, declared_wiring="connected") for f in self.functions]
                return dict(ok=True, config=dict(raw=dict(input_polarity=self.polarity), inputs=inputs))
            if name == "read-state":
                return dict(ok=True, state_blocks=[])
            if name == "io-qualification-install":
                if self.refuse == kwargs["host_args"][1]:
                    return dict(ok=False, result="qualification_required")
                return dict(ok=True, result="done")
            raise AssertionError("unexpected command " + name)

    def installs(self, console):
        return [kwargs["host_args"] for name, kwargs in console.calls if name == "io-qualification-install"]

    def test_records_copy_the_config_read_and_add_no_fact(self):
        console = self.FactsConsole(functions=(1, 2, 3, 7), polarity=0b0010)
        result = bench.install_input_facts(console, 1, "configure")
        self.assertEqual([name for name, _ in console.calls[:2]], ["read-config", "read-state"])
        self.assertEqual(self.installs(console), [
            ("1", "x0", "1", "0", "configure", "unknown"), ("1", "x1", "2", "1", "configure", "unknown"),
            ("1", "x2", "3", "0", "configure", "unknown"), ("1", "x3", "7", "0", "configure", "unknown")])
        self.assertEqual(len(result["records"]), 4)
        # The helper never adds triggers-inhibited or protection-removal on its own.
        for tokens in self.installs(console):
            self.assertNotIn("triggers-inhibited", tokens); self.assertNotIn("protection-removal", tokens)
        console = self.FactsConsole()
        bench.install_input_facts(console, 4, "segment", "before", {"x3": ("triggers-inhibited",)})
        self.assertEqual(self.installs(console)[3], ("4", "x3", "0", "0", "segment", "before", "triggers-inhibited"))
        self.assertTrue(all(len(tokens) == 6 for tokens in self.installs(console)[:3]))

    def test_invalid_requests_send_nothing(self):
        for arguments in ((1, "assign"), (1, "finite-move"), (0, "configure"), (1, "configure", "sideways"),
                          (1, "configure", "unknown", {"x3": ("protection-removal",)}),
                          (1, "configure", "unknown", {"x4": ("triggers-inhibited",)}),
                          (1, "configure", "unknown", {"x0": ("triggers-inhibited", "triggers-inhibited")})):
            console = self.FactsConsole()
            with self.subTest(arguments=arguments), self.assertRaises(ValueError):
                bench.install_input_facts(console, *arguments)
            self.assertEqual(console.calls, [])

    def test_refused_record_stops_without_retry(self):
        console = self.FactsConsole(refuse="x2")
        with self.assertRaisesRegex(bench.BenchError, "x2 configure facts refused: qualification_required"):
            bench.install_input_facts(console, 1, "configure")
        self.assertEqual([tokens[1] for tokens in self.installs(console)], ["x0", "x1", "x2"])

    def test_named_refusals_are_checked(self):
        good = dict(ok=False, result="qualification_required", address=1, operation_id=0,
                    reason="input_facts_required", purpose="configure", read_first="read config", terminal="x0")
        for command in bench.SETTINGS_REFUSAL_COMMANDS:
            handle = bench.Command(None, 1, command, 0, 1, 1, None, None)
            bench.Console._check_admission_refusal(handle, good)
            bench.Console._check_admission_refusal(handle, dict(good, reason="input_active", read_first="read state", terminal="x1"))
            for broken in (dict(good, reason="facts"), dict(good, purpose="assign"), dict(good, read_first="io read"),
                           dict(good, terminal="x4"), dict(good, result="unavailable"),
                           {k: v for k, v in good.items() if k != "reason"}):
                with self.subTest(command=command, broken=broken), self.assertRaises(bench.BenchError):
                    bench.Console._check_admission_refusal(handle, broken)
        with self.assertRaises(bench.BenchError):
            bench.Console._check_admission_refusal(bench.Command(None, 1, "move-relative", 0, 1, 1, None, None), good)

    def test_assign_settling_and_selection_refusals_are_checked(self):
        io = bench.Command(None, 1, "io", 0, 1, 1, None, None)
        assign = dict(ok=False, result="invalid", address=1, operation_id=0, reason="assign_facts_required",
                      purpose="assign", read_first="io read", terminal="y1")
        bench.Console._check_admission_refusal(io, assign)
        bench.Console._check_admission_refusal(io, dict(assign, reason="assign_facts_differ",
                                                        read_first="io qualification install", terminal="x3"))
        bench.Console._check_admission_refusal(io, dict(assign, reason="wiring_unknown", read_first="wiring"))
        for broken in (dict(assign, read_first="read config"), dict(assign, terminal="y2"),
                       dict(assign, result="qualification_required"), dict(assign, reason="input_active")):
            with self.subTest(broken=broken), self.assertRaises(bench.BenchError):
                bench.Console._check_admission_refusal(io, broken)
        settling = dict(ok=False, result="busy", address=1, operation_id=0, reason="enable_settling",
                        purpose="motion", read_first="none")
        for command in bench.SETTLING_REFUSAL_COMMANDS:
            bench.Console._check_admission_refusal(bench.Command(None, 1, command, 0, 1, 1, None, None), settling)
        for command, item in (("group-move", settling), ("velocity", dict(settling, result="unavailable")),
                              ("velocity", dict(settling, terminal="x0")), ("io", settling)):
            with self.subTest(command=command, item=item), self.assertRaises(bench.BenchError):
                bench.Console._check_admission_refusal(bench.Command(None, 1, command, 0, 1, 1, None, None), item)
        clear = bench.Command(None, 1, "position-clear", 0, 1, 2, None, None)
        selection = dict(ok=False, result="unavailable", address=2, operation_id=0, reason="not_selected",
                         purpose="action", read_first="useaddr")
        bench.Console._check_admission_refusal(clear, selection)
        for broken in (dict(selection, read_first="read state"), dict(selection, result="busy")):
            with self.subTest(broken=broken), self.assertRaises(bench.BenchError):
                bench.Console._check_admission_refusal(clear, broken)

    def test_revalidation_reason_only_on_update_not_admitted(self):
        item = position_start_speed_terminal(2)
        item.update(driver_kind="read", ok=False, state="failed", outcome="update_not_admitted",
                    status="INVALID_CONFIG", fields=0, effects=0, progress=[])
        raw = bytes.fromhex("010302001E"); raw += bench.wire_crc(raw).to_bytes(2, "little")
        row = item["evidence"][0]
        row[1], row[2], row[3], row[5], row[6] = 0x20, 1, False, raw.hex(), len(raw)
        item.update(evidence=[row], completed_steps=1, serviced_us=row[14])
        item["prior"] = {k: 0 for k in item["prior"]}; item["prior"]["raw_hex"] = ""
        for reason in (None, *bench.UPDATE_NOT_ADMITTED_REASONS):
            terminal = copy.deepcopy(item)
            if reason: terminal["reason"] = reason
            bench.Console._check_driver(terminal, 1, None, "position_start_speed")
        for terminal in (dict(copy.deepcopy(item), reason="maybe"), dict(position_start_speed_terminal(2), reason="input_active")):
            with self.assertRaisesRegex(bench.BenchError, "revalidation reason"):
                bench.Console._check_driver(terminal, 1, None, "position_start_speed")


# The actual image C reply to `segment position 1 set target -200 1` on drive 1
# (wired bench 21, 10 December 2026): previous [0, 5000], readback -200 at order 0.
W0B_TARGET_REPLY = '{"type":"segment","profile":"ess_rs","id":115,"command":"segment","command_id":115,"operation_id":50,"driver":true,"driver_kind":"update","ok":true,"state":"succeeded","outcome":"success","status":"OK","detail":0,"target":1,"address":1,"generation":7,"configuration_generation":7,"started_us":15913416,"deadline_us":18913416,"stationary_valid_until_us":18913416,"serviced_us":15934580,"completed_steps":2,"fields":4194304,"effects":4194304,"uncertain":false,"atomic":false,"active_settings_known":false,"progress_columns":["field","register","previous","requested","acknowledged","readback_known","readback","active_known","active","execution"],"progress":[[4194304,96,0,65535,true,true,65535,false,0,"acknowledged"]],"pair_words":[[4194304,0,5000,65535,65336,65535,65336]],"evidence_columns":["step","register","count","write","event","raw_hex","received_length","tx_accepted","tx_complete","response_confirmed","qualified","execution_unknown","earliest_us","latest_us","delivered_us","transport_detail","status","detail","frame_error","attempted_us"],"evidence":[[0,96,2,true,0,"01100060000241D6",8,13,true,true,true,false,15924249,15924285,15925485,1,"OK",0,0,15913416],[1,96,2,false,0,"010304FFFFFF38BA35",9,8,true,true,true,false,15934099,15934135,15934580,1,"OK",0,0,15925485]],"observation":null,"driver_group":"position_segment","echo_readback_policy":true,"settlement":"stored_readback","segment_index":1,"execution_path":"external_input","storage_capacity":16,"maximum_input_selections":8,"host_serial":{"known":true,"baud":115200,"format":"8N1","generation":1}}'


class SignedPtTargetReplyTests(unittest.TestCase):
    """Wired bench 21: the checker refused this correct reply (high word > 0x0FFF)
    after the write was sent, which aborted the first W0b session."""

    def test_recorded_reply(self):
        reply = json.loads(W0B_TARGET_REPLY)
        bench.Console._check_driver(reply, 1, ("position", "1", "set", "target", "-200"), "segment")
        self.assertEqual(reply["pair_words"][0][5:7], [0xFFFF, 0xFF38])
        with self.assertRaises(bench.BenchError):  # The pair must equal the command.
            bench.Console._check_driver(reply, 1, ("position", "1", "set", "target", "200"), "segment")

    def test_range(self):
        for high, low, ok in ((0xF000, 0x0001, True), (0x0FFF, 0xFFFF, True), (0xF000, 0x0000, False), (0x1000, 0x0000, False)):
            reply = json.loads(W0B_TARGET_REPLY)
            reply["pair_words"][0][3:5] = [high, low]
            reply["progress"][0][3] = high
            try:
                bench.Console._check_driver(reply, 1, None, "segment")
                accepted = True
            except bench.BenchError as error:
                accepted = "outside -0x0FFFFFFF..0x0FFFFFFF" not in str(error)
            self.assertEqual(accepted, ok, (hex(high), hex(low)))


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--position-interrupt-fixtures":
        if (len(sys.argv) not in (4,9,12,15,18) or (len(sys.argv)>=9 and sys.argv[4]!="--stop-recovery-fixtures") or
                (len(sys.argv)>=12 and sys.argv[9]!="--profile-stage-fixtures") or
                (len(sys.argv)==15 and sys.argv[12]!="--group-member-fixtures") or
                (len(sys.argv)==18 and (sys.argv[12]!="--target-pair-fixtures" or sys.argv[15]!="--group-member-fixtures"))):
            raise ValueError("expected interruption, optional recovery, candidate, target pair and member fixture executables")
        check_position_interrupt_fixtures(sys.argv[2:4])
        if len(sys.argv)>=9:
            check_stop_recovery_fixtures(sys.argv[5:9])
        if len(sys.argv)>=12:
            check_profile_stage_fixtures(sys.argv[10:12])
        if len(sys.argv)==18:
            check_target_pair_fixtures(sys.argv[13:15])
        if len(sys.argv)>=15:
            check_group_member_fixtures(sys.argv[-2:])
        unittest.main(argv=[sys.argv[0]])
    elif len(sys.argv)==4 and sys.argv[1]=="--target-pair-fixtures":
        check_target_pair_fixtures(sys.argv[2:4])
        unittest.main(argv=[sys.argv[0]])
    elif len(sys.argv)==4 and sys.argv[1]=="--group-member-fixtures":
        check_group_member_fixtures(sys.argv[2:4])
        unittest.main(argv=[sys.argv[0]])
    elif len(sys.argv)==4 and sys.argv[1]=="--profile-stage-fixtures":
        check_profile_stage_fixtures(sys.argv[2:4])
        unittest.main(argv=[sys.argv[0]])
    else:
        unittest.main()
