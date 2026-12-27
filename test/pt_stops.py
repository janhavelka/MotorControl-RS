"""PT stop simulations. The only serial stream is the in-memory probe fixture."""
import unittest
from copy import deepcopy
from types import SimpleNamespace
from unittest.mock import patch

import bench_pt as pt
from bench_probe_test import ActionSerial, Clock, GROUP_STOP_TERMINAL, Serial


def stopped(address, position=0, running=False):
    return dict(ok=True, address=address, state_blocks=[
        dict(block=0, running=running, raw_motion=4 if running else 1, raw_alarm=0, alarm_flag=False),
        dict(block=1, raw_inputs=0, raw_outputs=0),
        dict(block=2, raw_speed=0, position_words=[0, position])],
        steps=[dict(first=6, attempted_us=10, latest_us=20)])


class Fixture(pt.Live):
    def __init__(self, fault, guard):
        self.fault = fault
        self.frames, self.calls, self.trace = [], [], []
        self.active_trial = {}
        self.clock = Clock()
        actions = ActionSerial(lambda row: row.update(host_serial=dict(known=True, generation=1, baud=115200, format="8N1")))

        def simulate(i, command, args):
            if command == "stop":
                if self.fault == "lost_line":
                    return b""
                self.frames.append((int(args[1]), args[0]))
                if self.fault == "lost_reply":
                    return b""
            return actions(i, command, args)

        self.serial = Serial(simulate)
        console = pt.probe.Console(self.serial, clock=self.clock, sleeper=self.clock.sleep)
        console.identify()
        super().__init__(console, None, {}, SimpleNamespace(address=1), 1)
        self.pt_case = dict(binding=9, serial=1, selected=1, declaration=1)
        self.reads = []
        send = console.command

        def commands(name, **kwargs):
            if name == "read-state":
                address = kwargs["address"]
                self.reads.append(address)
                return dict(stopped(address, position=1 if fault == "drift" and len(self.reads) == 2 else 0),
                            operation_id=(200 if self.calls else 50)+len(self.reads), generation=9,
                            target=address, host_serial=dict(generation=1))
            return send(name, **kwargs)

        console.command = commands
        self.deadman_on_us = 1 if guard else None
        self.tables[1] = {n: [60, 100, 100, 0, 100] for n in range(1, 17)}
        if guard:
            self.tables[1][1][3:] = [65535, 65336]  # -200
        result = dict(known=True, position_change=1000 if guard else 40, running_observed=True,
                      last_request_us=20000, last_reply_us=20100, completed_us=1500, outcome="stopped",
                      state="succeeded", execution="observed", start="observed",
                      position_known=True, completion="finite_stopped", missing=[], further="none_seen")
        self.session = dict(operation_id=6, phase="done", members=[
            dict(address=1, expected_displacement=-200 if guard else 100, result=result)],
            isolation=dict(admitted=True), source=dict(on_us=500))
        target = -200 if guard else 100
        self.arm = dict(address=1, record=1, function=12, position_mode=0, record_operation_id=5,
                        record_words=self.tables[1][1], record_target=target, expected_displacement=target,
                        baseline_position=0, expected_endpoint=target, layout="pt2-deadman" if guard else "pin3",
                        selector_terminals=[1, 2, 0] if guard else [1, 2, 3])

    def call(self, name, **kwargs):
        self.trace.append(name)
        if name == "arm-segment":
            return dict(ok=True, operation_id=6, session=dict(operation_id=6, phase="armed", kind="segment",
                        group=False, terminal="x0", mode="relative", members=[self.arm]))
        if name == "stop":
            self.calls.append(kwargs["address"])
            reply = super().call(name, **kwargs)
            row = self.session["members"][0]
            row.update(stop_id=reply["operation_id"], stop_result="confirmed")
            row["result"].update(stop_id=row["stop_id"], stop_requested=True, stopped_after_stop=True)
            return reply
        if name == "arm-trigger" and self.fault == "interrupt":
            raise KeyboardInterrupt()
        if name == "release" and self.fault == "release":
            return dict(ok=False)
        if name == "bench" and self.calls and self.fault == "view" and not kwargs.get("host_args"):
            self.fault = None
            raise pt.probe.BenchError("post-stop view")
        return dict(ok=True, session=self.session, now_us=900,
                    outputs=[dict(name=n, active=False) for n in pt.probe.BENCH_OUTPUTS])

    def read_state(self, address):
        return pt.stops.sample(stopped(address))


class PtStopsTest(unittest.TestCase):
    def test_wrong_arm_is_released_without_a_trigger(self):
        for change in (dict(address=2), dict(record=2), dict(record_operation_id=3),
                       dict(record_words=[60, 100, 100, 0, 500]), dict(baseline_position=3),
                       dict(expected_endpoint=500), dict(expected_displacement=500)):
            with self.subTest(change=change):
                live = Fixture(None, False)
                live.arm.update(change)
                with patch.object(pt, "headroom"), patch.object(pt, "select_record", return_value={}), \
                        patch.object(pt, "arm_reads", return_value=(live.tables[1][1], 0, 5)), \
                        self.assertRaises(pt.probe.BenchError):
                    pt.pt_trial(live, 1, 0, [1])
                self.assertNotIn("arm-trigger", live.trace)
                self.assertIn("release", live.trace)

    def trial(self, fault, guard, error=pt.probe.BenchError):
        live = Fixture(fault, guard)
        options = (dict(layout="pt2-deadman", guard=(-200, 60), bounds=pt.signed_bounds(-200))
                   if guard else dict(hook=pt.stop_hook("fast", 0, [1], False)))
        with patch.object(pt, "headroom"), patch.object(pt, "select_record", return_value={}), \
                patch.object(pt.velocity, "deadman_renew"), \
                patch.object(pt, "arm_reads", return_value=(live.tables[1][1], 0, 5)), \
                self.assertRaises(error):
            pt.pt_trial(live, 1, 0, [1], **options)
        return live

    def test_guard_and_timed_stop_timeout_do_not_reenter(self):
        for guard in (True, False):
            for fault, frames in (("lost_line", 0), ("lost_reply", 1)):
                with self.subTest(guard=guard, fault=fault):
                    live = self.trial(fault, guard)
                    self.assertFalse(live.console.synchronized)
                    self.assertEqual(len([s for s in live.serial.writes if b" stop fast " in s]), 1)
                    self.assertEqual(len(live.frames), frames)
                    self.assertEqual(live.calls, [1])
                    self.assertTrue(live.stop_unconfirmed)
                    self.assertIn("guard_stop" if guard else "stop_sent", live.active_trial)
                    with self.assertRaises(pt.probe.BenchError):
                        pt.stop_and_verify(live, [1])
                    self.assertEqual(live.calls, [1])

    def test_unconfirmed_stop_refuses_before_pin_selection(self):
        live = Fixture(None, False)
        live.stop_unconfirmed = True
        with patch.object(pt, "headroom"), patch.object(pt, "select_record") as select, \
                self.assertRaisesRegex(pt.probe.BenchError, "unconfirmed"):
            pt.pt_trial(live, 1, 0, [1])
        select.assert_not_called()
        self.assertEqual(live.trace, [])

    def test_post_stop_view_exception_keeps_ack_and_no_second_stop(self):
        live = self.trial("view", False)
        self.assertTrue(live.console.synchronized)
        self.assertEqual(live.calls, [1])
        self.assertEqual(live.frames, [(1, "fast")])
        self.assertEqual(len([s for s in live.serial.writes if b" stop fast " in s]), 1)
        self.assertTrue(pt.stop_confirmed(live.active_trial["stop_sent"]["reply"], [1]))
        self.assertFalse(live.stop_unconfirmed)
        pt.stop_and_verify(live, [1])
        self.assertEqual(live.reads, [1] * 4)
        self.assertEqual(live.calls, [1])

    def test_timed_stop_terminal_reaches_grader_once(self):
        for policy in ("normal", "fast"):
            live = Fixture(None, False)
            live.arm.update(baseline_position=-40, expected_endpoint=60)
            with patch.object(pt, "headroom"), patch.object(pt, "select_record", return_value={}), \
                    patch.object(pt, "arm_reads", return_value=(live.tables[1][1], -40, 5)):
                trial = pt.pt_trial(live, 1, 0, [1], hook=pt.stop_hook(policy, 0, [1], False))
            self.assertEqual(pt.stop_verdict(trial, [1]), ("PASS", None))
            self.assertEqual(trial["after"][1], 0)
            self.assertTrue(trial["finish"]["release"])
            pt.stop_and_verify(live, [1])
            self.assertEqual(live.calls, [1])
            self.assertEqual(live.frames, [(1, policy)])
            self.assertEqual(live.reads, [1, 1, 1, 1])

    def test_interruption_triggers_once_and_preserves_partial_trial(self):
        live = self.trial("interrupt", True, KeyboardInterrupt)
        self.assertTrue(live.active_trial["trigger_attempted"])
        self.assertEqual(live.calls, [1])
        self.assertLess(live.trace.index("stop"), live.trace.index("release"))
        self.assertIn("KeyboardInterrupt", live.active_trial["error"])
        self.assertTrue(live.active_trial["finish"]["release"])
        self.assertEqual(live.reads, [1, 1])
        pt.stop_and_verify(live, [1])
        self.assertEqual(live.calls, [1])

    def test_release_failure_and_drift_after_apparent_rest_block_trial(self):
        for fault in ("release", "drift"):
            live = self.trial(fault, False)
            self.assertEqual(live.calls, [1])
            self.assertIn("cleanup_error", live.active_trial)
            self.assertIn("bench", live.trace)
            pt.stop_and_verify(live, [1])
            self.assertEqual(live.calls, [1])

    def test_group_attempt_covers_every_member_once(self):
        live = Fixture(None, False)
        members = [1, 2, 4]
        with patch.object(live, "call", return_value=dict(GROUP_STOP_TERMINAL, binding_generation=9)) as send:
            pt.prepared_stop(live, members, True)
            pt.stop_and_verify(live, members)
            send.assert_called_once_with("group-stop", host_args=("fast",), timeout_s=10)
        self.assertEqual(live.reads, [1, 1, 2, 2, 4, 4])
        self.assertTrue(live.snapshots["pt_stops"][0]["confirmed"])
        pt.reset_stops(live, [1])
        pt.stop_and_verify(live, members)
        self.assertEqual(live.calls, [1])

    def test_group_stop_requires_the_current_declaration(self):
        for change in (dict(declaration=2), dict(binding_generation=1), dict(host_serial=dict(generation=2))):
            live = Fixture(None, False)
            reply = dict(GROUP_STOP_TERMINAL, binding_generation=9)
            reply.update(change)
            with patch.object(live, "call", return_value=reply) as send, self.assertRaises(pt.probe.BenchError):
                pt.prepared_stop(live, pt.DRIVES, True)
            self.assertEqual(send.call_count, 1)
            self.assertTrue(live.stop_unconfirmed)

    def test_failed_group_stop_only_dispatches_explicitly_unsent_members(self):
        for member in (1, 2, 4):
            with self.subTest(member=member):
                live = Fixture(None, False)
                reply = deepcopy(GROUP_STOP_TERMINAL)
                reply.update(ok=False, state="failed", binding_generation=9)
                for row in reply["members"]:
                    if row["address"] == member:
                        row.update(execution="not_transmitted", uncertain=False, state="failed")
                call = live.call

                def send(name, **kwargs):
                    return reply if name == "group-stop" else call(name, **kwargs)
                with patch.object(live, "call", side_effect=send):
                    with self.assertRaises(pt.probe.BenchError):
                        pt.prepared_stop(live, [1, 2, 4], True)
                    with self.assertRaises(pt.probe.BenchError):
                        pt.stop_and_verify(live, [1, 2, 4])
                self.assertEqual(live.calls, [member])
                self.assertTrue(live.stop_unconfirmed)

    def test_group_stop_failure_is_retained_and_never_resent(self):
        members = [1, 2, 4]
        for i, member in enumerate(members):
            for change in (dict(uncertain=True), dict(state="failed"), dict(execution="unknown"),
                           dict(address=3), dict(operation_id=24), dict(outcome="failed")):
                with self.subTest(member=member, change=change):
                    live = Fixture(None, False)
                    reply = deepcopy(GROUP_STOP_TERMINAL)
                    reply.update(binding_generation=9)
                    reply["members"][i].update(change)
                    with patch.object(live, "call", return_value=reply) as send:
                        with self.assertRaises(pt.probe.BenchError):
                            pt.prepared_stop(live, members, True)
                        with self.assertRaises(pt.probe.BenchError):
                            pt.stop_and_verify(live, members)
                        self.assertEqual(send.call_count, 1)
                    self.assertTrue(live.stop_unconfirmed)
                    self.assertIs(live.pt_attempts[member]["reply"], reply)
                    self.assertFalse(live.pt_attempts[member]["confirmed"])

    def test_synchronized_negative_replies_still_stop_independent_peers(self):
        for member in [1, 2, 4]:
            for injected in (None, KeyboardInterrupt, pt.probe.BenchError):
                with self.subTest(member=member, fault=injected):
                    live = Fixture(None, False)

                    def send(name, **kwargs):
                        address = kwargs["address"]
                        self.assertEqual(name, "stop")
                        self.assertFalse(live.pt_attempts[address]["confirmed"])
                        live.calls.append(address)
                        if injected and address == member:
                            raise injected()
                        return dict(ok=address != member, address=address, operation_id=address, generation=9,
                                    host_serial=dict(generation=1), target=address,
                                    state="succeeded", outcome="observed", completion="observed",
                                    execution="acknowledged", stop_policy="fast")

                    live.call = send
                    with self.assertRaises(injected or pt.probe.BenchError):
                        pt.stop_and_verify(live, [1, 2, 4])
                    self.assertTrue(live.stop_unconfirmed)
                    with self.assertRaises(pt.probe.BenchError):
                        pt.stop_and_verify(live, [1, 2, 4])
                    with self.assertRaises(pt.probe.BenchError):
                        pt.reset_stops(live, [member])
                    self.assertEqual(live.calls, [1, 2, 4])
                    self.assertEqual([a for a, t in live.pt_attempts.items() if not t["confirmed"]], [member])
