"""G0 stress traffic. No serial device is opened or reset."""
import io
import json
from pathlib import Path
import random
import sys
import tempfile
import unittest
from unittest import mock

import bench_stress as bench
from bench_probe_test import motion_profile_reply, typed_terminal


def frame(raw):
    return (raw + bench.probe.wire_crc(raw).to_bytes(2, "little")).hex()


def timed_profile(ident, generation, restored=False):
    """Keep simulated reads and writes in order across profile inverses."""
    view = motion_profile_reply(ident, restored=restored)
    view["configuration_generation"] = generation
    if restored:
        view["write_configuration_generation"] = generation - 1
    for key in view:
        if key.endswith("_us") and view[key]:
            view[key] += 10000 * ident
    return view


def checked_read(ident, kind, address, *, subdivision=1000, functions=(1, 2, 3, 0),
                 motion=1, alarm=0, position=0, speed=0):
    """Build matching typed results, including the addressed FC03 bytes."""
    row = typed_terminal(ident, kind)
    row.update(address=address, target=address, generation=9,
               host_serial=dict(known=True, baud=115200, format="8N1", generation=3))
    if kind == "config":
        row["config"]["raw"].update(subdivision=subdivision, word_order=0, input_polarity=0, soft_limit_enable=0)
        row["config"]["unknown_polarity_bits"] = 0
        for entry, function in zip(row["config"]["inputs"], functions):
            entry.update(function=function, wiring=2, inverted=False)
        words = {0x11: subdivision, 0x18: 0, 0x19: 0, 0x40: 0, **dict(enumerate(functions, 0x41))}
    else:
        row["decode_config"]["word_order"] = 0
        high, low = position >> 16, position & 65535
        words = {6: alarm, 7: motion, 10: high, 11: low, 12: speed}
        flags, io_block, counter = row["state_blocks"]
        words[8] = 0
        io_block.update(raw_inputs=0, unknown_input_bits=0, inputs=[False] * 4)
        flags.update(raw_alarm=alarm, alarm_known=alarm in (0, 1, 2, 3, 5), raw_motion=motion,
                     unknown_motion_bits=motion & 0xFF80, in_position=bool(motion & 1),
                     homing_complete=bool(motion & 2), running=bool(motion & 4), alarm_flag=bool(motion & 8),
                     released=bool(motion & 16), enabled=not motion & 16,
                     positive_soft_limit=bool(motion & 32), negative_soft_limit=bool(motion & 64))
        counter.update(raw_speed=speed, position_words=[high, low], raw_position=position)
    for step in row["steps"]:
        tx, rx = (bytearray.fromhex(step[k])[:-2] for k in ("tx", "rx"))
        tx[0] = rx[0] = address
        for i in range(step["count"]):
            value = words.get(step["first"] + i)
            if value is not None:
                rx[3 + i * 2:5 + i * 2] = value.to_bytes(2, "big")
        step.update(tx=frame(tx), rx=frame(rx))
    return row


class WorkloadConsole:
    def __init__(self):
        self.sent, self.pauses, self.ring, self.retained = [], [], [], []
        self.selected = self.next_id = 1
        self.subdivision = 1000
        self.wrong = None
        self.subdivision_fault = None
        self.time = 0
        self.closed = False
        self.position = dict.fromkeys(bench.DRIVES, 0)
        self.motion = dict.fromkeys(bench.DRIVES, 1)
        self.saved = False

    def close(self):
        self.closed = True

    def pump(self, seconds):
        self.time += seconds

    def release_all(self):
        pass

    def send(self, command, wait=None):
        self.sent.append(command)
        ident = self.next_id
        self.next_id += 1
        reply = dict(ok=True, result="done", id=ident, _id=ident)
        words = command.split()
        if command == "drv":
            return dict(reply, command="drv", busy=False, recovery_required=False, pending=0, reserved=0,
                        retained=0, result_capacity=8, outstanding_capacity=10)
        if words[0] == "useaddr":
            self.selected = int(words[1])
        if command.startswith("io qualification install "):
            return dict(reply, command="io-qualification-install", bus_traffic=False)
        if command == "wiring":
            board = bench.records._expected_board(self.selected)
            return dict(reply, address=self.selected, generation=9, fixture="applied", sources={},
                        board=board, inputs=board["inputs"], outputs=board["outputs"],
                        bench_output_map="applied", bench_outputs=bench.records.expected_bench_outputs())
        if command == "motion-profile inspect":
            return dict(motion_profile_reply(ident), saved=self.saved, _id=ident)
        if words[0] == "subdivision":
            # The child setting gets the next operation ID before the independent config read.
            return dict(reply, result="accepted", operation_id=ident + 99, command=command)
        if words[0] == "stop":
            return dict(reply, result="accepted", operation_id=ident + 100, command="stop",
                        address=int(words[2]), policy=words[1])
        if words[0] == "read":
            return dict(reply, result="accepted", operation_id=ident + 100, command=command)
        return reply

    def terminal(self, reply, wait):
        command = reply["command"]
        words = command.split()
        ident = reply["_id"]
        if words[0] == "read":
            address = int(words[2]) if len(words) > 2 else self.selected
            if (words[1], address) == self.wrong:
                address = 1
            return checked_read(ident, words[1], address, subdivision=self.subdivision,
                                motion=self.motion[address], position=self.position[address])
        if words[0] == "stop":
            address = reply["address"]
            from bench_probe_test import action_terminal
            return addressed(action_terminal(ident, "stop", reply["policy"]), address)
        if words[0] == "subdivision":
            self.subdivision = int(words[1])
            item = dict(ok=True, type="subdivision", command="subdivision", id=ident, command_id=ident,
                        operation_id=reply["operation_id"], driver_operation_id=ident + 100, pending=False,
                        status="OK", uncertain=False, requested=self.subdivision, readback=self.subdivision)
            return self.subdivision_fault(item) if self.subdivision_fault else item
        raise AssertionError(command)

    def simple(self, command, wait):
        reply = self.send(command)
        if command == "settings":
            return dict(ok=True, type="motor_settings", command="settings", id=reply["id"], command_id=reply["id"],
                        operation_id=reply["id"] + 100, pending=False, address=self.selected, status="OK",
                        actual=dict(config_known=True, subdivision=self.subdivision),
                        maximum_position_rpm=min(2000, 3000000 // self.subdivision))
        return self.terminal(reply, wait)



def addressed(item, address):
    item.update(target=address, address=address, host_serial=dict(known=True, baud=115200, format="8N1", generation=3))
    for value in item.values():
        if isinstance(value, dict) and value.get("raw_hex"):
            value["raw_hex"] = frame(bytes([address]) + bytes.fromhex(value["raw_hex"])[1:-2])
    return item


class ComparisonConsole(WorkloadConsole):
    """Separate RAM per drive. Warm resets retain it but forget the host session."""
    def __init__(self, start=30):
        super().__init__()
        self.original = [start, 50, 50, 60, 0, 5000]
        self.profile = {a: self.original[:] for a in bench.DRIVES}
        self.home = {a: [0, 33, 60, 30, 100, 0, 0] for a in bench.DRIVES}
        self.results = {}
        self.restored = self.revoked = False
        self.profile_generation = 3
        self.lost = None
        self.ramps = {}

    def reset_mcu(self):
        self.sent.append("simulated reset")
        self.revoked = False  # Reset loses RAM evidence, including a prior revocation.
        self.boot_zero = self.position[1]
        self.saved = self.restored = False
        self.selected = 1

    def profile_view(self, ident):
        a = self.selected
        view = timed_profile(ident, self.profile_generation, self.restored)
        view.update(address=a, serial_generation=3, original=self.original, current=self.profile[a], saved=self.saved,
                    start_speed_relation_required=self.revoked == a, start_speed_relation_valid=False,
                    relation_qualified_us=0, binding_generation=9)
        if self.restored:
            view.update(write_serial_generation=3)
        for key in ("tx_hex", "write_tx_hex", "write_reply_hex"):
            if view[key]:
                view[key] = frame(bytes([a]) + bytes.fromhex(view[key])[1:-2])
        view["rx_hex"] = frame(bytes((a, 3, 12)) + b"".join(w.to_bytes(2, "big") for w in self.profile[a]))
        return view

    def send(self, command, wait=None):
        from bench_probe_test import action_terminal, move_terminal, position_interrupt_terminal
        a = self.selected
        reply = super().send(command, wait)
        ident = reply["_id"]
        words = command.split()
        if words[0] in ("accel", "decel", "speed"):
            self.ramps[words[0]] = int(words[1])
        if words[0] == "motion-profile":
            if words[1] == "inspect":
                return self.profile_view(ident)
            self.saved = words[1] != "forget"
            self.restored = words[1] == "restore"
            if self.restored:
                self.profile_generation += 1
                self.profile[a] = self.original[:]
            return dict(reply, saved=self.saved, pending=self.saved)
        if words[:2] == ["move", "relative"]:
            steps, rpm = int(words[2]), int(words[5])
            bits = steps & 0xFFFFFFFF
            item = move_terminal(ident)
            item["requested"]["numerator"] = steps
            item["prerequisites"].update(target=a, negative_encoding_verified=True, start_speed=self.original[0])
            item.update(native_rpm=rpm, effective_native=steps, displacement_native=steps,
                        staging_words=[50, 50, rpm, bits >> 16, bits & 65535])
            self.profile[a] = [self.original[0], *item["staging_words"]]
            self.position[a] = (self.position[a] + steps) & 0xFFFFFFFF
            self.move_id = ident
        elif words[:2] == ["position", "interrupt"]:
            original = self.results[self.move_id]
            if original.get("relation"):
                return dict(reply, ok=False, result="busy", address=a, command="position-interrupt", operation_id=0)
            self.running_sample = True
            item = position_interrupt_terminal(ident, int(words[2]))
            item["stored"].update(address=a, target=a, start_speed=self.original[0], acceleration_time=50, deceleration_time=50,
                                  speed=original["native_rpm"], target_bits=original["effective_native"] & 0xFFFFFFFF)
            item.update(native_rpm=original["native_rpm"], staging_words=original["staging_words"])
            original.update(ok=False, state="failed", outcome="cancelled", completion="not_observed",
                            uncertain=True, raw_motion=4, status="ILLEGAL_VALUE", detail=18, polls=1,
                            relation=item["relation"], last_observation=original["activity_evidence"])
            original["failure_evidence"].update(step=3, event=2, delivered_us=original["serviced_us"],
                                                status="ILLEGAL_VALUE", detail=18)
        elif words[0] in ("motor-release", "enable", "stop") or command == "position-clear":
            if words[0] == "stop":
                a = int(words[-1])
            item = action_terminal(ident, words[0], words[1] if words[0] == "stop" else None)
            if command == "position-clear":
                self.position[a] = 0
            elif words[0] == "stop":
                self.running_sample = False
            else:
                self.running_sample = False
                self.motion[a] = item["raw_motion"]
        else:
            return reply
        self.results[ident] = addressed(item, a)
        return dict(reply, result="accepted", operation_id=ident + 100, command=item["command"], address=a)

    def simple(self, command, wait):
        name = command.split()[0]
        if name not in ("moveby", "moveto"):
            return super().simple(command, wait)
        ident = self.send(command)["_id"]
        self.next_id += 1  # Leave a distinct child ID before the next simulated read.
        a = self.selected
        self.position[a] = ((self.position[a] if name == "moveby" else self.boot_zero) + int(command.split()[1])) & 0xFFFFFFFF
        target = self.position[a] if name == "moveto" else int(command.split()[1])
        self.profile[a] = [self.original[0], *(self.ramps[k] for k in ("accel", "decel", "speed")),
                           (target >> 16) & 65535, target & 65535]
        return dict(ok=True, command=name, type="simple_move", id=ident, command_id=ident, address=a,
                    operation_id=ident + 100, move_operation_id=ident + 101, pending=False, uncertain=False,
                    state="succeeded", status="OK", outcome="observed", execution="acknowledged",
                    already_at_target=False, no_motion_sent=False, raw_alarm=0, interrupted_by_stop=False,
                    effective_native=target, completion="observed")

    def terminal(self, reply, wait):
        ident = reply["_id"]
        if reply.get("command") == "read state" and getattr(self, "running_sample", False):
            self.running_sample = False
            return checked_read(ident, "state", self.selected, motion=4, position=self.position[self.selected])
        if ident in self.results:
            return None if reply["command"] == self.lost else self.results[ident]
        return super().terminal(reply, wait)


class StressCleanupTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.out = Path(directory.name)
        self.console = WorkloadConsole()

    def invoke(self, *args):
        console = self.console
        with (mock.patch.object(bench, "Console", return_value=console),
              mock.patch.object(bench, "host_info", return_value={}),
              mock.patch.object(bench, "keep_awake"), mock.patch.object(sys, "stdout", io.StringIO()),
              mock.patch.object(sys, "argv", ["stress", "--out", str(self.out), "--wiring", "declared", *args]),
              mock.patch.object(bench.time, "monotonic", lambda: console.time),
              mock.patch.object(bench.time, "time", lambda: console.time)):
            code = bench.main()
        self.assertTrue(console.closed)
        data = json.loads((self.out / "summary.json").read_text())
        self.assertEqual(data["final"], code)
        return data

    def changes(self):
        return [s for s in self.console.sent if s.startswith("subdivision ")]

    def test_addressed_read_cannot_use_another_drive(self):
        for kind in ("config", "state"):
            with self.subTest(kind=kind):
                run = bench.Run.__new__(bench.Run)
                run.console, run.profile_pin, run.restore_pending = self.console, None, False
                run.counts = {"reset_interlock": 0}
                run.check_reset_profiles = mock.Mock()
                self.console.wrong = kind, 4
                with self.assertRaises(bench.Anomaly):
                    run.reset_interlock()
                self.assertIn(f"read {kind} 4", self.console.sent)

    def test_reset_stops_an_unselected_moving_peer_first(self):
        for fault in ("running", "speed", "drift"):
            with self.subTest(fault=fault):
                c = self.console = ComparisonConsole()
                terminal = c.terminal

                def peer(reply, wait):
                    if reply["command"] == "read state 2":
                        return checked_read(reply["_id"], "state", 2, motion=4 if fault == "running" else 1,
                                            speed=12 if fault == "speed" else 0,
                                            position=c.next_id if fault == "drift" else 0)
                    return terminal(reply, wait)

                c.terminal = peer
                data = self.invoke("--mix", "extended", "--only", "mcu_reset", "--cases", "1")
                self.assertEqual(data["completed"], 0)
                self.assertNotEqual(data["final"], 0)
                self.assertNotIn("simulated reset", c.sent)
                checks = c.sent.index("read state 2") + (2 if fault == "drift" else 1)
                self.assertEqual(c.sent[checks], "stop fast 2")
                self.assertEqual(c.sent.count("stop fast 2"), 1)
                self.assertIn("2", data["stops"])
                self.assertFalse(data["safety_confirmed"])
                self.assertTrue(data["cleanup_errors"])

    def test_stop_admission_must_match_its_command_before_recovery(self):
        for change in (dict(address=4), dict(id=1), dict(command="probe"),
                       dict(ok=False, result="unavailable", address=4, operation_id=0),
                       dict(ok=False, result="unavailable")):
            with self.subTest(change=change):
                c = self.console = ComparisonConsole()
                send = c.send

                def command(text, wait=None):
                    reply = send(text, wait)
                    if text.startswith("stop "):
                        reply.update(change)
                    return reply

                c.send = command
                data = self.invoke("--only", "stop_moving", "--cases", "1")
                self.assertEqual(data["completed"], 0)
                self.assertFalse(data["safety_confirmed"])
                self.assertEqual(data["pending_stop"], 1)
                self.assertEqual(sum(cmd.startswith("stop ") for cmd in c.sent), 1)
                self.assertNotIn("motion-profile restore", c.sent)

    def test_recovery_interlock_keeps_peer_stop_available(self):
        c = self.console = ComparisonConsole()
        send = c.send

        def unexpected(text, wait=None):
            reply = send(text, wait)
            if text.startswith("move relative"):
                c.position[1] += 500  # Position discrepancy permits a recovery check.
            if text == "read config 2":
                c.motion[2] = bench.RUNNING
            return reply

        c.send = unexpected
        data = self.invoke("--only", "plain", "--cases", "1", "--recover")
        self.assertEqual(data["final"], 5)
        self.assertEqual(data["anomalies"][0]["kind"], "POSITION")
        self.assertNotIn("simulated reset", c.sent)
        self.assertEqual([cmd for cmd in c.sent if cmd.startswith("stop ")], ["stop fast 1", "stop fast 2"])
        self.assertFalse(data["safety_confirmed"])
        self.assertTrue(data["cleanup_errors"])

    def test_retrigger_must_use_the_acknowledged_stage(self):
        for fault in ("ramp", "generation", "speed"):
            with self.subTest(fault=fault):
                c = self.console = ComparisonConsole()
                terminal = c.terminal

                def corrupt(reply, wait):
                    item = terminal(reply, wait)
                    if reply["command"] == "position-interrupt":
                        stored = item["stored"]
                        if fault == "ramp":
                            stored["acceleration_time"] += 1
                            item["staging_words"] = [51, *item["staging_words"][1:]]
                        elif fault == "generation":
                            stored["configuration_generation"] += 1
                            item["configuration_generation"] += 1
                        else:
                            stored["start_speed"] += 1
                    return item

                c.terminal = corrupt
                data = self.invoke("--only", "interrupt_stop", "--cases", "1")
                self.assertNotEqual(data["final"], 0)
                self.assertEqual(data["completed"], 0)
                self.assertTrue(data["pending_write"])
                self.assertEqual(sum(cmd.startswith("stop ") for cmd in c.sent), 1)
                self.assertNotIn("motion-profile restore", c.sent)

    def test_simple_move_requires_checked_parent_and_child(self):
        for change in (dict(no_motion_sent=True), dict(state="failed"), dict(raw_alarm=1),
                       dict(move_operation_id=0), dict(move_operation_id=1), dict(already_at_target=True)):
            with self.subTest(change=change):
                c = self.console = ComparisonConsole()
                simple = c.simple
                c.simple = lambda command, wait: simple(command, wait) | change
                data = self.invoke("--mix", "extended", "--only", "simple", "--cases", "1")
                self.assertEqual(data["completed"], 0)
                self.assertTrue(data["pending_write"])
                self.assertNotIn("motion-profile restore", c.sent)

    def test_release_drift_blocks_credit(self):
        for when in ("motor-release 1", "enable 1"):
            with self.subTest(when=when):
                c = self.console = ComparisonConsole()
                send = c.send

                def command(text, wait=None):
                    reply = send(text, wait)
                    if text == when:
                        c.position[1] += 800
                    return reply

                c.send = command
                data = self.invoke("--only", "release_enable", "--cases", "1")
                self.assertEqual(data["completed"], 0)
                self.assertNotEqual(data["final"], 0)
                self.assertEqual(c.sent.count("enable 1"), int(when == "enable 1"))
                self.assertTrue(data["release_due"])

    def test_wrong_inverse_never_dispatches(self):
        with mock.patch.object(bench.Run, "case_plain", return_value="control"):
            data = self.invoke("--only", "plain", "--cases", "1", "--subdivision", "1600", "--restore", "2000")
        self.assertEqual(self.changes(), [])
        self.assertNotEqual(data["final"], 0)

    def test_invalid_subdivision_options(self):
        for args in (["--subdivision", "1600", "--restore", "0"], ["--subdivision", "0"],
                     ["--subdivision", "1600", "--addresses", "1,2"], ["--restore", "1600"]):
            with self.subTest(args=args), mock.patch.object(sys, "stderr", io.StringIO()), \
                    mock.patch.object(bench.Run, "case_plain", return_value="control"), self.assertRaises(SystemExit):
                self.invoke("--only", "plain", "--cases", "1", *args)
            self.assertEqual(self.console.sent, [])

    def test_interrupt_before_draw_restores_once(self):
        with mock.patch.object(random.Random, "choices", side_effect=KeyboardInterrupt):
            try:
                data = self.invoke("--only", "plain", "--cases", "1", "--subdivision", "1600")
            except KeyboardInterrupt:
                data = json.loads((self.out / "summary.json").read_text())
        self.assertEqual(self.changes(), ["subdivision 1600", "subdivision 1000"])
        self.assertEqual(data["completed"], 0)
        self.assertNotEqual(data["final"], 0)
        self.assertTrue(data["subdivision"]["verified"])

    def test_comparison_mixes(self):
        for mix, count in (("standard", 5), ("extended", 12)):
            # Synthetic startup control outside the drive 4 word 30 hold.
            console = self.console = ComparisonConsole(start=29)
            baseline = {a: list(words) for a, words in console.home.items()}
            names = [name for name in bench.MIXES[mix] if name != "home"]
            self.assertEqual(len(names), count)
            with self.subTest(mix=mix), mock.patch.object(random.Random, "choices", side_effect=[[n] for n in names]):
                data = self.invoke("--mix", mix, "--seed", "5001" if mix == "standard" else "5002", "--cases", str(count), "--addresses", "1,2,4",
                                   "--cross-reads", "--skip", "home")
                self.assertEqual(data["final"], 0, (data["anomalies"], console.sent[-15:]))
                self.assertEqual(data["completed"], count)
                self.assertFalse(data["duration_met"])
                self.assertEqual(set(data["per_drive"]), {"1", "2", "4"})
                self.assertGreater(data["counts"]["cross_read"], 0)
                self.assertFalse(any(c.startswith("home") for c in console.sent))
                self.assertEqual(console.home, baseline)
                self.assertEqual(console.sent.count("simulated reset"), 2 if mix == "extended" else 0)
                self.assertTrue(all(v == console.original for v in console.profile.values()))
                rows = (self.out / "cases.jsonl").read_text().splitlines()[-count:]
                self.assertEqual([json.loads(r)["case"] for r in rows], names)
                for row in map(json.loads, rows):
                    if row["case"] not in ("position_clear", "release_enable"):
                        self.assertTrue(row["profile"]["verified"])
                        self.assertEqual(row["profile"]["pin"][0], row["address"])

    def test_unverified_move_or_stop_never_rebinds(self):
        for lost in ("move-relative", "stop", "position-interrupt"):
            self.console = ComparisonConsole()
            self.console.lost = lost
            name = "interrupt_stop" if lost == "position-interrupt" else "stop_moving"
            with self.subTest(lost=lost):
                data = self.invoke("--only", name, "--recover", "--cases", "2")
                self.assertEqual(data["completed"], 0)
                self.assertTrue(data["profile_due"])
                self.assertTrue(data["pending_write"] or data["pending_stop"])
                self.assertNotEqual(data["final"], 0)
                self.assertEqual(sum(cmd.startswith("stop ") for cmd in self.console.sent), 1)
                self.assertNotIn("simulated reset", self.console.sent)
                self.assertNotIn("motion-profile restore", self.console.sent)
                self.assertNotIn("motion-profile forget", self.console.sent)

    def test_second_move_loss_supersedes_verified_profile_in_summary(self):
        console = self.console = ComparisonConsole()
        send = console.send

        def lose_second(command, wait=None):
            if command.startswith("move relative ") and hasattr(console, "move_id"):
                console.lost = "move-relative"
            return send(command, wait)

        console.send = lose_second
        data = self.invoke("--only", "plain", "--cases", "2")
        self.assertEqual(data["completed"], 1)
        self.assertNotEqual(data["final"], 0)
        self.assertTrue(data["pending_write"] and data["profile_due"])
        first = json.loads((self.out / "cases.jsonl").read_text().splitlines()[0])["profile"]
        current = data["latest_profile_checks"]["1"]
        self.assertTrue(first["verified"])
        self.assertFalse(current["verified"])
        self.assertGreater(current["configuration_id"], first["configuration_id"])
        self.assertEqual(current["pin"], first["pin"])
        self.assertEqual(console.sent.count("motion-profile restore"), 1)

    def test_known_and_lost_subdivision(self):
        for fault in ("none", "lost", "inverse"):
            self.console = ComparisonConsole()
            self.console.subdivision = 1200
            self.console.subdivision_fault = lambda item: (None if fault == "lost" or
                (fault == "inverse" and item["requested"] == 1200) else item)
            with self.subTest(fault=fault):
                data = self.invoke("--only", "plain", "--cases", "2", "--subdivision", "1600")
                self.assertEqual(data["completed"], 2 if fault == "none" else 0, data["anomalies"])
                self.assertEqual(data["final"] == 0, fault == "none")
                self.assertEqual(data["subdivision"]["verified"], fault == "none")
                self.assertEqual(data["subdivision"]["original"]["value"], 1200)
                pair = ["subdivision 1600", "subdivision 1200"]
                self.assertEqual(self.changes(), {"lost": pair[:1], "inverse": pair, "none": pair * 2}[fault])

    def test_revoked_readiness_stops_before_move(self):
        self.console = ComparisonConsole()
        self.console.revoked = 1
        data = self.invoke("--only", "plain", "--cases", "1", "--recover")
        self.assertNotEqual(data["final"], 0)
        self.assertNotIn("simulated reset", self.console.sent)
        self.assertFalse(any(c.startswith("move ") for c in self.console.sent))

    def test_confirmed_release_interruption_reconciles_once(self):
        for lost in (False, True):
            console = self.console = ComparisonConsole()
            terminal = console.terminal
            if lost:
                console.lost = "enable"

            def after_release(reply, wait):
                if reply.get("command") == "read state" and console.motion[1] & bench.RELEASED:
                    console.terminal = terminal
                    raise KeyboardInterrupt
                return terminal(reply, wait)

            console.terminal = after_release
            data = self.invoke("--only", "release_enable", "--cases", "1")
            self.assertEqual(console.sent.count("enable 1"), 1)
            self.assertEqual(data["release_due"], lost)
            self.assertEqual(data["completed"], 0)
            self.assertNotEqual(data["final"], 0)
            self.assertEqual(data["anomalies"][0]["kind"], "KeyboardInterrupt")

    def test_subdivision_qualifies_four_inputs_each_way(self):
        self.console = ComparisonConsole()
        data = self.invoke("--only", "plain", "--cases", "1", "--subdivision", "1600")
        self.assertEqual(data["final"], 0, data["anomalies"])
        self.assertEqual([cmd for cmd in self.console.sent if cmd.startswith("io qualification")],
                         [f"io qualification install 1 x{i} {v} 0 configure unknown"
                          for i, v in enumerate([1, 2, 3, 0])] * 2)

    def test_peer_emergency_does_not_reuse_prior_case_stop(self):
        console = self.console = ComparisonConsole(start=29)
        addresses = iter([4, 1])
        choose = random.Random.choice

        def pick(rng, seq):
            if seq == [1, 4]:
                return next(addresses)
            return choose(rng, seq)

        def unexpected(run):
            console.motion[4] = bench.RUNNING
            run.cross_read()

        with (mock.patch.object(random.Random, "choice", pick),
              mock.patch.object(random.Random, "choices", side_effect=[["stop_moving"], ["plain"]]),
              mock.patch.object(bench.Run, "case_plain", unexpected)):
            data = self.invoke("--addresses", "1,4", "--cases", "2", "--cross-reads", "--skip", "home")
        self.assertEqual(data["completed"], 1)
        self.assertNotEqual(data["final"], 0)
        self.assertEqual(len([s for s in console.sent if s.startswith("stop ") and s.endswith(" 4")]), 2)
        self.assertFalse(data["safety_confirmed"])

    def test_subdivision_checks_setup_and_each_readback(self):
        for fault in ("inputs", "ceiling", "serial", "stale", "stale_driver", "stale_settings", "readback", "inverse"):
            with self.subTest(fault=fault):
                console = self.console = ComparisonConsole()
                send, terminal, simple = console.send, console.terminal, console.simple

                def responses(command, wait=None):
                    reply = send(command, wait)
                    if fault == "inputs" and " x2 " in command:
                        reply.update(ok=False, result="unavailable")
                    return reply

                def checked(reply, wait):
                    result = terminal(reply, wait)
                    if reply["command"] == "read config" and self.changes():
                        if fault == "serial":
                            result["host_serial"]["generation"] += 1
                        if fault == "stale":
                            result["command_id"] -= 1
                        if fault == "readback" or fault == "inverse" and len(self.changes()) == 2:
                            return checked_read(reply["_id"], "config", 1, subdivision=1200)
                    return result

                def settings(command, wait):
                    result = simple(command, wait)
                    if fault == "stale_driver" and command.startswith("subdivision "):
                        result["driver_operation_id"] = 1
                    if fault == "ceiling" and command == "settings" and console.subdivision == 1600:
                        result["maximum_position_rpm"] += 1
                    if fault == "stale_settings" and command == "settings" and console.subdivision == 1600:
                        result["operation_id"] = 1
                    return result

                console.send, console.terminal, console.simple = responses, checked, settings
                data = self.invoke("--only", "plain", "--cases", "1", "--subdivision", "1600")
                self.assertNotEqual(data["final"], 0)
                self.assertEqual(data["completed"], 0)
                if fault == "inputs":
                    self.assertFalse(self.changes())
                elif fault in ("ceiling", "inverse", "stale_settings"):
                    self.assertEqual(self.changes(), ["subdivision 1600", "subdivision 1000"])
                    self.assertEqual(data["subdivision"]["verified"], fault != "inverse")
                else:
                    self.assertEqual(self.changes(), ["subdivision 1600"])
                    self.assertTrue(data["pending_write"])

    def test_incompatible_plans_refuse_before_open(self):
        for args in (["--mix", "extended", "--subdivision", "1600"],
                     ["--usb", "saturate", "--addresses", "1,4"],
                     ["--usb", "saturate", "--only", "plain"],
                     ["--usb", "saturate", "--subdivision", "1600"]):
            with self.subTest(args=args), mock.patch.object(sys, "stderr", io.StringIO()), self.assertRaises(SystemExit):
                self.invoke(*args)
            self.assertFalse(self.console.sent)

    def test_unrelated_profile_change_blocks_inverse(self):
        console = self.console = ComparisonConsole()
        send = console.send

        def changed(command, wait=None):
            if command == "motion-profile read" and hasattr(console, "move_id"):
                console.profile[1][5] ^= 1
            return send(command, wait)

        console.send = changed
        data = self.invoke("--only", "plain", "--cases", "1", "--recover")
        self.assertNotEqual(data["final"], 0)
        self.assertEqual(data["completed"], 0)
        self.assertTrue(data["profile_due"])
        self.assertNotIn("motion-profile restore", console.sent)
        self.assertNotIn("simulated reset", console.sent)

    def test_drift_after_settling_blocks_profile_inverse(self):
        c = self.console = ComparisonConsole()
        send = c.send

        def drift(text, wait=None):
            result = send(text, wait)
            if text == "motion-profile read" and c.sent.count(text) == 2:
                c.position[1] += 500
            return result

        c.send = drift
        data = self.invoke("--only", "plain", "--cases", "1")
        self.assertEqual(data["completed"], 0)
        self.assertTrue(data["profile_due"])
        self.assertNotIn("motion-profile restore", c.sent)

    def test_motion_needs_fresh_state_and_stop_receipts(self):
        for fault in ("binding", "serial", "no_serial", "stale_state", "move_format", "stale_stop"):
            with self.subTest(fault=fault):
                console = self.console = ComparisonConsole()
                terminal = console.terminal

                def corrupt(reply, wait):
                    item = terminal(reply, wait)
                    if reply["command"] == "read state" and "read config" in console.sent and not console.saved:
                        if fault == "binding":
                            item["generation"] += 1
                        elif fault == "serial":
                            item["host_serial"]["generation"] += 1
                        elif fault == "no_serial":
                            del item["host_serial"]
                        elif fault == "stale_state":
                            item["operation_id"] = reply["operation_id"] = 1
                    if reply["command"] == "stop" and fault == "stale_stop":
                        item["operation_id"] = reply["operation_id"] = console.move_id + 100
                    if reply["command"] == "move-relative" and fault == "move_format":
                        item["host_serial"]["format"] = "8E1"
                    return item

                console.terminal = corrupt
                data = self.invoke("--only", "stop_moving", "--cases", "1")
                self.assertNotEqual(data["final"], 0)
                self.assertEqual(data["completed"], 0)
                self.assertEqual(hasattr(console, "move_id"), fault in ("move_format", "stale_stop"))
                self.assertNotIn("motion-profile restore", console.sent)
                self.assertEqual(sum(cmd.startswith("stop ") for cmd in console.sent), 1)

    def test_inverse_needs_fresh_readback_and_standstill(self):
        for fault in ("stale_write", "stale_read", "wrong_generation", "running", "drift"):
            with self.subTest(fault=fault):
                console = self.console = ComparisonConsole()
                profile = console.profile_view

                def inspect(ident):
                    view = profile(ident)
                    if view["restored"]:
                        if fault == "stale_write":
                            view.update(write_closure_earliest_us=1, write_closure_latest_us=2, write_delivered_us=3)
                        elif fault == "wrong_generation":
                            view["write_configuration_generation"] += 1
                        elif fault == "running":
                            console.motion[1] = bench.RUNNING
                        elif fault == "drift":
                            console.position[1] += 5
                    elif fault == "stale_read" and "motion-profile restore" in console.sent:
                        view.update(closure_earliest_us=1, closure_latest_us=2, delivered_us=3)
                    return view

                console.profile_view = inspect
                data = self.invoke("--only", "plain", "--cases", "1")
                self.assertNotEqual(data["final"], 0)
                self.assertEqual(data["completed"], 0)
                self.assertTrue(data["profile_due"])
                self.assertFalse(data["latest_profile_checks"]["1"]["verified"])
                self.assertEqual(console.sent.count("motion-profile restore"), 1)
                self.assertNotIn("motion-profile forget", console.sent)

    def test_drive_four_word_30_cannot_use_startup_or_reset(self):
        choose = random.Random.choice
        for case, selected in (("plain", 4), ("simple_boot", 1)):
            self.console = ComparisonConsole()
            def pick(rng, seq):
                return selected if seq == [1, 2, 4] else choose(rng, seq)
            with self.subTest(case=case), mock.patch.object(random.Random, "choice", pick):
                data = self.invoke("--mix", "extended", "--only", case, "--addresses", "1,2,4",
                                   "--skip", "home", "--cases", "1")
                self.assertIn("PROFILE_READINESS", str(data["anomalies"]))
                self.assertEqual(data["completed"], 0)
                self.assertNotIn("simulated reset", self.console.sent)
                self.assertFalse(any(c.startswith(("move ", "moveto ")) for c in self.console.sent))

    def test_reset_cannot_erase_revocation_on_any_participant(self):
        for name, revoked in (("simple_boot", 1), ("mcu_reset", 4)):
            self.console = ComparisonConsole(start=29)
            self.console.revoked = revoked
            with self.subTest(case=name), mock.patch.object(random.Random, "choice", return_value=1):
                data = self.invoke("--mix", "extended", "--only", name, "--addresses", "1,2,4",
                                   "--skip", "home", "--cases", "1", "--recover")
                self.assertNotIn("simulated reset", self.console.sent)
                self.assertFalse(any(c.startswith(("move ", "moveto ")) for c in self.console.sent))
                self.assertEqual(data["completed"], 0)
                self.assertNotEqual(data["final"], 0)
                self.assertIn("PROFILE_READINESS", str(data["anomalies"]))
                self.assertTrue(data["reset_profiles"][str(revoked)]["required"])

    def test_boot_refuses_changed_profile_before_the_first_move(self):
        self.check_changed_reset("simple_boot")

    def test_idle_reset_refuses_a_replaced_profile_before_credit(self):
        self.check_changed_reset("mcu_reset")

    def check_changed_reset(self, case):
        console = self.console = ComparisonConsole(start=29)
        reset = console.reset_mcu

        def changed_reset():
            selected = console.selected
            reset()
            console.original = [*console.original[:-1], console.original[-1] + 1]
            console.profile[selected] = console.original[:]

        console.reset_mcu = changed_reset
        data = self.invoke("--mix", "extended", "--only", case, "--addresses", "1,2,4",
                           "--skip", "home", "--cases", "1")
        self.assertIn("simulated reset", console.sent)
        self.assertEqual([c for c in console.sent if c.startswith(("moveto ", "motion-profile restore"))], [])
        self.assertEqual(data["completed"], 0)
        self.assertIn("PROFILE_CHANGED", str(data["anomalies"]))

    def test_drift_without_a_stage_has_no_inverse(self):
        console = self.console = ComparisonConsole()
        send = console.send

        def changed(command, wait=None):
            if command == "motion-profile read" and console.saved:
                console.profile[1][5] ^= 1
            return send(command, wait)

        console.send = changed
        data = self.invoke("--mix", "extended", "--only", "mcu_reset", "--cases", "1", "--recover")
        self.assertNotIn("motion-profile restore", console.sent)
        self.assertNotIn("simulated reset", console.sent)
        self.assertEqual(data["completed"], 0)
        self.assertNotEqual(data["final"], 0)
        self.assertTrue(data["profile_due"])
