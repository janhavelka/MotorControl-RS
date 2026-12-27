"""G0 stress home tests with checked console frames and a finite snapshot ring."""
import collections
import io
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest import mock

import bench_probe_test as fixture
import bench_stress as bench


def frame(*values):
    raw = bytes(values)
    return (raw + bench.probe.wire_crc(raw).to_bytes(2, "little")).hex().upper()


def data(words):
    return b"".join(w.to_bytes(2, "big") for w in words)


def home_read(ident, address, words):
    item = fixture.typed_terminal(ident, "homing_parameters")
    item.update(address=address, target=address)
    item["steps"][0].update(tx=frame(address, 3, 0, 0x30, 0, 7), rx=frame(address, 3, 14, *data(words)))
    item["homing_parameters"].update(raw_auxiliary=words[0], raw_method=words[1], raw_search_speed=words[2],
                                      raw_return_speed=words[3], raw_ramp_time=words[4], raw_offset_words=words[5:])
    return item


def interrupted(ident):
    item = fixture.home_terminal(ident)
    item["prerequisites"]["qualified_parameters"][0] = 33
    item["staging_words"][0] = 33
    failure = [2, 2, "", 0, 0, False, False, False, False, 0, 0, 1420, 0, "ILLEGAL_VALUE", 22, 0]
    item.update(method=33, ok=False, interrupted_by_stop=True, outcome="cancelled", state="failed",
                homed_low_observed=False, uncertain=True, raw_motion=0, observation_known=False, polls=0,
                completion="not_observed", status="ILLEGAL_VALUE", detail=22, phase=2,
                completion_observed_us=0, last_observation=failure, failure_evidence=failure,
                zero_evidence=item["low_evidence"], completion_evidence=item["low_evidence"])
    return item


def restore_reply(view, pending):
    def evidence(tx, rx, t):
        return dict(event=0, tx_accepted=0 if pending else tx, tx_complete=not pending, qualified=not pending,
                    response_confirmed=not pending, execution_unknown=False, earliest_us=0 if pending else t,
                    latest_us=0 if pending else t+1, delivered_us=0 if pending else t+2,
                    status="OK", detail=0, rx_hex="" if pending else rx)
    return dict(view, request="write" if pending else "inspect", kind="home_restore",
                first=0x31, count=6, configuration_generation=3, readback=[] if pending else view["words"],
                pending=pending, session_ok=not pending, readback_known=not pending, cancelled=False, unsettled=False,
                execution="not_transmitted" if pending else "acknowledged", error="none", started_us=1000,
                deadline_us=3000, finished_us=0 if pending else 1500,
                write_evidence=evidence(21, frame(1, 16, 0, 0x31, 0, 6), 1100),
                read_evidence=evidence(8, frame(1, 3, 12, *data(view["words"])), 1200))


class HomeConsole:
    def __init__(self):
        self.address = 1
        self.words = {a: [0, 24, 120, 60, 100, 0, 0] for a in (1, 2, 4)}
        self.generation, self.serial = 9, 1
        self.commands, self.writes = [], []
        self.terminals = {}
        self.first = None
        self.later = collections.deque(maxlen=3)
        self.next_id = 1
        self.pauses = []
        self.hook = lambda text, reply, item: None

    def send(self, command, *args):
        ident, self.next_id = self.next_id, self.next_id + 1
        self.commands.append(command)
        reply = dict(_id=ident, id=ident, type="reply", ok=True, result="done", command=command.replace(" ", "-"))
        words = self.words[self.address]
        item = None
        if command.startswith("useaddr "):
            self.generation += 1
            self.address = int(command.split()[1])
            self.first = None
            self.later.clear()
        elif command == "wiring":
            expected = bench.records._expected_board(self.address)
            reply.update(generation=self.generation, address=self.address, fixture="applied", board=expected,
                         bench_outputs=bench.records.expected_bench_outputs(), bench_output_map="applied",
                         sources=["board"] * 6, **expected)
        elif command == "drv":
            reply.update(busy=False, recovery_required=False, pending=0, reserved=0, retained=0,
                         outstanding_capacity=4, result_capacity=5)
        elif command == "home read":
            item = home_read(ident, self.address, words)
            entry = item["operation_id"], words[1:]
            if not self.first:
                self.first = entry
            else:
                self.later.append(entry)
        elif command.startswith("home auxiliary "):
            self.writes.append(command)
            item = fixture.homing_auxiliary_terminal(ident, int(command.split()[-1]))
            item["prior"].update(raw=words[0], known_fields=1, raw_hex=frame(1, 3, 2, 0, words[0]))
            item["progress"][0][2] = words[0]
            words[0] = item["requested_choice"]
        elif command.startswith(("home 33 ", "home 35 ")):
            self.writes.append(command)
            item = interrupted(ident) if " 33 " in command else fixture.home_terminal(ident)
            words[1:] = item["staging_words"]
        elif command.startswith("stop fast "):
            address = int(command.split()[-1])
            from stress_cleanup import addressed
            item = addressed(fixture.action_terminal(ident, "stop", "fast"), address)
        elif command.startswith("home restore "):
            pending = not command.endswith(" inspect")
            if pending:
                self.writes.append(command)
                source = int(command.split()[-1])
                original = dict([self.first, *self.later])[source]
                self.view = dict(address=self.address, operation_id=ident+100, snapshot_id=source, words=original,
                                 serial_generation=self.serial, target_generation=self.generation)
                words[1:] = original
            reply.update(restore_reply(self.view, pending), command="home-restore", result="accepted")
        elif command.startswith("io qualification install "):
            reply["command"] = "io-qualification-install"
        elif command.startswith("home qualification install "):
            reply["command"] = "home-qualification-install"
        elif command not in ("probe", "debug off", "bench"):
            raise AssertionError(command)
        if item:
            item.update(generation=self.generation,
                        host_serial=dict(generation=self.serial, known=True, baud=115200, format="8N1"))
            self.terminals[ident] = item
            reply.update(command=item["command"], operation_id=item["operation_id"], address=item["address"],
                         result="accepted")
        self.hook(command, reply, item)
        return reply

    def terminal(self, reply, wait):
        return self.terminals.get(reply["_id"])

    def release_all(self):
        pass

    def pump(self, seconds):
        pass


def home_run(interrupt=False):
    run = bench.Run.__new__(bench.Run)
    run.args = SimpleNamespace(only="home", skip=(), wiring="declared", cross_reads=True)
    run.addresses = [1, 2, 4]
    run.address = run.selected = 1
    run.console = HomeConsole()
    run.auxiliary_ready = set()
    run.home_pins, run.home_pending, run.home_due = {}, None, False
    run.profile_pin, run.profile_due, run.restore_pending = None, False, False
    run.check_saved_profile = mock.Mock(return_value=False)
    run.random = mock.Mock()
    run.random.choices.return_value = ["home"]
    run.random.choice.side_effect = lambda choices: (
        1 if choices == run.addresses else "fast" if "fast" in choices else 33 if interrupt else 35)
    run.random.random.return_value = 0.1 if interrupt else 0.9
    run.random.uniform.return_value = 0.2
    run.counts = collections.Counter()
    run.stops = {}
    run.settled_position = mock.Mock(return_value=0)
    run.state = lambda: dict(position=0, raw_motion=3 if any(c.startswith("home 35 ") for c in run.console.writes)
                             else 1, raw_alarm=0, raw_speed=0, raw_inputs=0)
    run.read_other = lambda address: run.state()
    run.read = lambda kind: dict(generation=run.console.generation,
                                 host_serial=dict(generation=run.console.serial, known=True, baud=115200, format="8N1"),
                                 config=dict(raw=dict(input_polarity=0, input_functions=[1, 2, 3, 0]),
                                             inputs=[dict(function=f, known=True) for f in (1, 2, 3, 0)]))
    return run


class HomeTests(unittest.TestCase):
    def test_initial_selection_is_read_only_on_every_drive(self):
        run = home_run()
        for address in (4, 2, 1):
            run.select(address, force=True)
        self.assertEqual(run.console.writes, [])
        self.assertEqual(set(run.home_pins), {1, 2, 4})
        self.assertEqual(len({p["operation_id"] for p in run.home_pins.values()}), 3)
        for address, pin in run.home_pins.items():
            self.assertEqual([pin["auxiliary"], *pin["words"]], run.console.words[address])

    def test_interrupted_and_completed_restore_both_windows_once(self):
        for interrupt in (False, True):
            with self.subTest(interrupt=interrupt):
                run = home_run(interrupt)
                run.select(1, force=True)
                original = run.console.words[1].copy()
                source = run.console.first[0]
                run.case_home()
                self.assertEqual(run.console.words[1], original)
                self.assertEqual(run.console.writes, ["home auxiliary 7",
                    f"home {33 if interrupt else 35} 60 30 100 zero", f"home restore {source}", "home auxiliary 0"])
                self.assertEqual(run.console.commands.count("stop fast 1"), int(interrupt))
                self.assertFalse(run.home_due)
                self.assertIsNone(run.home_pending)
                self.assertTrue(run.home_pins[1]["verified"])
                self.assertEqual(run.console.commands.count("home restore inspect"), 1)
                self.assertEqual(sum(c.startswith("io qualification install ") for c in run.console.commands), 8)
                for command in ("home auxiliary 7", "home restore inspect", "home auxiliary 0"):
                    self.assertIn("home read", run.console.commands[run.console.commands.index(command)+1:])

    def test_skip_home_keeps_all_seven_words_in_both_mixes(self):
        for mix in ("standard", "extended"):
            run = home_run()
            run.args.mix, run.args.skip, run.args.only = mix, ("home",), None
            self.assertNotIn("home", bench.workload_plan(run.args, run.addresses)["cases"])
            for address in (4, 2, 1):
                run.select(address, force=True)
                self.assertEqual(run.console.words[address], [0, 24, 120, 60, 100, 0, 0])
            self.assertFalse(any(c.startswith("home") for c in run.console.commands))

    def test_ring_eviction_reselection_and_reset(self):
        run = home_run(True)
        run.select(1, force=True)
        first = run.console.first[0]
        for _ in range(8):
            run.prepare_auxiliary()
        self.assertNotIn(first, dict(run.console.later))
        run.case_home()
        self.assertIn(f"home restore {first}", run.console.writes)
        run.select(2)
        run.select(1)
        second = run.console.first[0]
        self.assertNotEqual(second, first)
        self.assertEqual(run.home_pins[1]["last_verified"]["source"], first)
        run.case_home()
        self.assertIn(f"home restore {second}", run.console.writes)
        run.console.generation -= 1  # Same numeric generation, new firmware snapshot ring.
        run.after_reset()
        third = run.console.first[0]
        self.assertNotEqual(third, second)
        self.assertEqual(run.home_pins[1]["operation_id"], third)
        run.case_home()
        self.assertIn(f"home restore {third}", run.console.writes)
        self.assertEqual(run.console.words[1], [0, 24, 120, 60, 100, 0, 0])

    def test_unchanged_windows_need_only_readback(self):
        run = home_run()
        run.console.words[1] = [7, 35, 60, 30, 100, 0, 0]
        run.select(1, force=True)
        run.case_home()
        self.assertEqual(run.console.writes, ["home 35 60 30 100 zero"])
        self.assertTrue(run.home_pins[1]["verified"])

    def test_bad_first_read_or_drift_before_home_never_writes(self):
        for field in ("binding", "serial", "offset", "drift", "stale", "address"):
            with self.subTest(field=field):
                run = home_run()
                if field == "offset":
                    run.console.words[1][-1] = 15
                    with self.assertRaises(bench.Anomaly):
                        run.select(1, force=True)
                    self.assertFalse(run.home_pins)
                else:
                    run.select(1, force=True)
                    def corrupt(command, reply, item):
                        if command != "home read":
                            return
                        if field == "binding":
                            item["generation"] += 1
                        if field == "serial":
                            item["host_serial"]["generation"] += 1
                        if field == "address":
                            item.update(address=4, target=4)
                        if field == "stale":
                            item["operation_id"] = reply["operation_id"] = run.console.first[0]
                    if field == "drift":
                        run.console.words[1][2] = 130
                    run.console.hook = corrupt
                    with self.assertRaises(bench.Anomaly):
                        run.case_home()
                self.assertEqual(run.console.writes, [])

    def test_known_auxiliary_change_is_reconciled_after_qualification_interruption(self):
        for failure in ("keyboard", "refused", "admission", "zero"):
            run = home_run()
            run.select(1, force=True)
            def abort(command, reply, item):
                if command.startswith("home qualification install") and failure not in ("admission", "zero"):
                    if failure == "keyboard":
                        raise KeyboardInterrupt
                    reply.update(ok=False, result="unavailable")
                if command.startswith("home 35 ") and failure in ("admission", "zero"):
                    reply.update(ok=False, result="results_full")
                    if failure == "zero":
                        reply["operation_id"] = 0
                    else:
                        del reply["operation_id"]
                    run.console.words[1][1:] = run.console.first[1]
                    run.console.writes.pop()
            run.console.hook = abort
            with self.assertRaises(KeyboardInterrupt if failure == "keyboard" else bench.Anomaly):
                run.case_home()
            self.assertTrue(run.home_due)
            self.assertIsNone(run.home_pending)
            run.abort()
            run.abort()
            self.assertTrue(run.safety_confirmed)
            self.assertFalse(run.cleanup_errors)
            self.assertEqual(run.console.writes, ["home auxiliary 7", "home auxiliary 0"])
            self.assertTrue(run.home_pins[1]["verified"])

    def test_unreleased_evidence_or_unstable_position_refuses_setup(self):
        for exhausted in (True, False):
            run = home_run()
            run.select(1, force=True)
            if exhausted:
                run.console.retained = [1]
            else:
                first = run.state()
                run.state = mock.Mock(side_effect=[first, dict(first, position=5)])
            with self.assertRaises(bench.Anomaly):
                run.case_home()
            self.assertEqual(run.console.writes, [])
            self.assertFalse(run.home_due)

    def test_uncertain_transmission_or_unverified_inverse_holds_source(self):
        for fault in ("aux lost", "home lost", "stale stop", "old stop", "wrong trigger", "lost inverse",
                      "word reply", "word readback", "aux reply", "aux readback", "stale session", "binding",
                      "serial", "crc", "uncertain", "source"):
            with self.subTest(fault=fault):
                run = home_run(True)
                run.select(1, force=True)
                source = run.console.first[0]
                def corrupt(command, reply, item):
                    if command == "home auxiliary 7" and fault == "aux lost":
                        raise bench.Unresponsive(command)
                    if command.startswith("home 33 "):
                        if fault == "home lost":
                            raise KeyboardInterrupt
                        if fault == "wrong trigger":
                            item["trigger_evidence"][2] = "00"
                    if command == "stop fast 1" and fault == "stale stop":
                        item["operation_id"] -= 1
                    if command == "stop fast 1" and fault == "old stop":
                        item["operation_id"] = reply["operation_id"] = run.home_pending["operation_id"]
                    if command == f"home restore {source}" and fault == "lost inverse":
                        raise bench.Unresponsive(command)
                    if command == "home restore inspect":
                        if fault == "word reply":
                            reply["readback"] = [0] * 6
                        if fault == "word readback":
                            run.console.words[1][2] = 121
                        if fault == "stale session":
                            reply["operation_id"] += 1
                        if fault == "binding":
                            reply["target_generation"] += 1
                        if fault == "serial":
                            reply["serial_generation"] += 1
                        if fault == "crc":
                            reply["write_evidence"]["rx_hex"] = "0110003100060000"
                        if fault == "uncertain":
                            reply["read_evidence"]["execution_unknown"] = True
                        if fault == "source":
                            reply["snapshot_id"] += 1
                    if command == "home auxiliary 0":
                        if fault == "aux reply":
                            item["prior"]["raw"] = 0
                        if fault == "aux readback":
                            run.console.words[1][0] = 7
                run.console.hook = corrupt
                with self.assertRaises((bench.Anomaly, KeyboardInterrupt, bench.Unresponsive)):
                    run.case_home()
                self.assertTrue(run.home_due)
                self.assertIsNotNone(run.home_pending)
                self.assertEqual(run.home_pins[1]["operation_id"], source)
                sent = run.console.commands.copy()
                for operation in (lambda: run.select(2), run.after_reset, run.case_home, lambda: bench.home.finish(run)):
                    with self.assertRaises(bench.Anomaly):
                        operation()
                self.assertEqual(run.console.commands, sent)
                self.assertEqual(run.selected, 1)
                self.assertLessEqual(run.console.writes.count(f"home restore {source}"), 1)
                self.assertLessEqual(run.console.writes.count("home auxiliary 0"), 1)
                if fault in ("aux lost", "home lost", "wrong trigger", "stale stop", "old stop"):
                    self.assertNotIn(f"home restore {source}", sent)
                if fault not in ("aux reply", "aux readback"):
                    self.assertNotIn("home auxiliary 0", sent)

    def test_loop_credits_only_verified_home(self):
        for lost in (False, True):
            with self.subTest(lost=lost), tempfile.TemporaryDirectory() as out:
                run = home_run(True)
                run.out, run.cases = Path(out), io.StringIO()
                run.started = bench.time.time()
                run.args.mix, run.args.seed, run.args.cases = "standard", 1, 1
                run.args.debug, run.args.subdivision = "off", None
                run.args.duration, run.args.recover, run.args.usb = 100, False, "off"
                run.completed, run.moved = 0, 0
                run.by_design, run.group_active = set(), False
                run.relays = bench.RelayCounter()
                run.health, run.positions, run.per_drive = None, {}, collections.Counter()
                run.profile_checks = {}
                run.reset_profiles = {}
                run.anomalies, run.usb_stalls, run.cleanup_errors, run.operations = [], [], [], []
                run.incident = mock.Mock(return_value=Path("incident"))
                run.postmortem = mock.Mock(return_value={})
                run.sample_health = mock.Mock()
                if lost:
                    def corrupt(command, reply, item):
                        if command == "home restore inspect":
                            reply["target_generation"] += 1
                    run.console.hook = corrupt
                code = run.loop()
                result = run.summary(final=code)
                self.assertEqual(code, 3 if lost else 0)
                self.assertEqual(result["completed"], 0 if lost else 1)
                self.assertEqual(result["home_due"], lost)
                self.assertEqual(result["home_pins"][1]["verified"], not lost)
                self.assertEqual(",home,ok," in run.cases.getvalue(), not lost)
                self.assertFalse(result["duration_met"])
