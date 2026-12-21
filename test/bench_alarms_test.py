"""Wired bench 16 alarms-and-failures harness: the Implement 3 silence
classification, the silence bracket, the step 5 eligibility and branch, stop
frame counting, the position-limits grammar and reply check, the R1 (HW-01)
and R3 (Q04) classification, owner gating and verdicts, and the plan (no
port)."""
import copy
import random
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import bench_alarms as alarms  # noqa: E402
import bench_probe as probe  # noqa: E402
import bench_records as records  # noqa: E402
import bench_velocity as velocity  # noqa: E402

ACK_US = 10_000_000


def silent_move():
    return {"type": "move", "ok": False, "state": "failed", "outcome": "transport_error", "execution": "acknowledged",
            "completion": "not_observed", "polls": 0,
            "trigger_evidence": {"response_confirmed": True, "earliest_us": ACK_US - 900, "latest_us": ACK_US},
            "failure_evidence": {"step": 2, "received_length": 0, "tx_accepted": 8, "delivered_us": ACK_US + 230_000}}


def state(start_us, ok=True, motion=24, alarm=5, position=(0, 100)):
    steps = [{"first": 6, "attempted_us": start_us, "latest_us": start_us + 8000}]
    if not ok:
        return {"ok": False, "outcome": "transport_error", "steps": [{"first": 6, "attempted_us": start_us,
                                                                       "delivered_us": start_us + 200_000}]}
    return {"ok": True, "address": 4, "steps": steps, "state_blocks": [
        {"block": 0, "raw_motion": motion, "raw_alarm": alarm},
        {"block": 1, "raw_outputs": 0, "raw_inputs": 0},
        {"block": 2, "raw_speed": 0, "position_words": list(position)}]}


class ClassificationTest(unittest.TestCase):
    def test_alarm_found_after_silence(self):
        terminal, reply = silent_move(), state(ACK_US + 2_050_000)
        before = (copy.deepcopy(terminal), copy.deepcopy(reply))
        out = alarms.classify_silence(terminal, True, reply)
        self.assertEqual(out["class"], "alarm_after_silence")
        self.assertTrue(out["silent_poll"]["first_poll"])
        self.assertEqual((terminal, reply), before)  # The original result is kept.

    def test_no_reply_is_drive_silent(self):
        terminal = silent_move()
        before = copy.deepcopy(terminal)
        out = alarms.classify_silence(terminal, True, state(ACK_US + 2_100_000, ok=False))
        self.assertEqual(out["class"], "drive_silent")
        self.assertEqual(terminal, before)

    def test_reply_without_alarm(self):
        out = alarms.classify_silence(silent_move(), True, state(ACK_US + 2_000_000, motion=1, alarm=0))
        self.assertEqual(out["class"], "no_alarm")

    def test_alarm_flag_alone_counts(self):
        out = alarms.classify_silence(silent_move(), True, state(ACK_US + 2_000_000, motion=8, alarm=0))
        self.assertEqual(out["class"], "alarm_after_silence")

    def test_malformed_terminal_and_reply(self):
        for broken in ({}, dict(silent_move(), outcome="observation_limit"), dict(silent_move(), execution="unknown"),
                       dict(silent_move(), failure_evidence={"received_length": 3, "tx_accepted": 8})):
            before = copy.deepcopy(broken)
            self.assertEqual(alarms.classify_silence(broken, True, state(ACK_US + 2_500_000))["class"], "not_silence")
            self.assertEqual(broken, before)
        self.assertEqual(alarms.classify_silence(silent_move(), True, {})["class"], "malformed")
        blocks = dict(state(ACK_US + 2_500_000), state_blocks=[])
        self.assertEqual(alarms.classify_silence(silent_move(), True, blocks)["class"], "malformed")

    def test_a_read_before_two_seconds_does_not_decide(self):
        out = alarms.classify_silence(silent_move(), True, state(ACK_US + 1_700_000))
        self.assertEqual(out["class"], "too_early")


class BracketTest(unittest.TestCase):
    def test_bracket_from_reads(self):
        poll = alarms.silent_poll(silent_move())
        reads = [alarms.read_window(state(ACK_US + 1_400_000, ok=False)), alarms.read_window(state(ACK_US + 1_700_000)),
                 alarms.read_window(state(ACK_US + 2_000_000))]
        b = alarms.silence_bracket(poll, reads)
        self.assertEqual(b["last_silent_us"], ACK_US + 1_400_000)
        self.assertEqual(b["first_answer_us"], ACK_US + 1_700_000 + 8_000)
        self.assertEqual(b["end_after_ack_ms"], [1400.0, 1708.0])
        self.assertEqual(b["duration_ms"], [1170.0, 1708.0])
        edges = [{"at_us": ACK_US - 5, "active": False}, {"at_us": ACK_US + 1_080_000, "active": False}]
        self.assertEqual(alarms.edge_in(edges, False, b["ack_us"], b["first_answer_us"])["at_us"], ACK_US + 1_080_000)
        self.assertIsNone(alarms.edge_in(edges, True, b["ack_us"], b["first_answer_us"]))
        self.assertIsNone(alarms.silence_bracket(None, reads))

    def test_alarm_edges_by_polarity(self):
        trial = {"silence": {"bracket": {"ack_us": 0, "first_answer_us": 2_000_000}},
                 "clear": {"clear_tx_us": 3_000_000}, "t1_us": 4_000_000,
                 "edges": [{"at_us": 1_000_000, "active": False}, {"at_us": 3_010_000, "active": True}]}
        out = alarms.alarm_edges(trial, 0)
        self.assertTrue(out["inside"])
        self.assertEqual((out["alarm_after_ack_ms"], out["clear_edge_after_tx_ms"]), (1000.0, 10.0))
        self.assertFalse(alarms.alarm_edges(trial, 1)["inside"])  # Inverted output: the alarm edge reads active.


class FailedStopTest(unittest.TestCase):
    def test_err5_clear_keeps_position_before_and_after_enable(self):
        console = mock.Mock(clock=lambda: 0)
        observed = dict(ok=True, execution="acknowledged", outcome="observed")
        idle = state(4, motion=0, alarm=0, position=(0, 91))
        idle["state_blocks"][0].update(running=False, alarm_flag=False, released=False, enabled=True)
        console.command.side_effect = [observed, state(1), state(2), observed,
                                       state(3, motion=16, alarm=0), observed, idle, idle]
        live = alarms.Live(console, SimpleNamespace(), {}, SimpleNamespace(address=4), 5)
        with mock.patch.object(alarms.time, "sleep"):
            result = alarms.clear_alarm(live)
        self.assertEqual([s["position_words"] for s in result["before"]], [[0, 100], [0, 100]])
        self.assertEqual(result["settled"]["position_words"], [0, 91])
        self.assertEqual([c.args[0] for c in console.command.call_args_list],
                         ["stop", "read-state", "read-state", "alarm-clear", "read-state",
                          "enable", "read-state", "read-state"])

    def test_clear_requires_two_matching_stopped_err5_samples(self):
        for bad in (state(2, ok=False), state(2, alarm=1), state(2, motion=28), state(2, motion=16),
                    state(2, position=(1, 100)), dict(state(2), address=2)):
            console = mock.Mock()
            console.command.side_effect = [dict(ok=True, execution="acknowledged", outcome="observed"),
                                           state(1), bad]
            live = alarms.Live(console, SimpleNamespace(), {}, SimpleNamespace(address=4), 5)
            with mock.patch.object(alarms.time, "sleep"), self.assertRaises(probe.BenchError):
                alarms.clear_alarm(live)
            self.assertEqual([c.args[0] for c in console.command.call_args_list], ["stop", "read-state", "read-state"])

    def test_clear_lost_after_err5_does_not_authorize_another_clear(self):
        console = mock.Mock()
        console.command.side_effect = [dict(ok=True, execution="acknowledged", outcome="observed"),
                                       state(1), state(2), dict(ok=False, execution="unknown")]
        live = alarms.Live(console, SimpleNamespace(), {}, SimpleNamespace(address=4), 5)
        with mock.patch.object(alarms.time, "sleep"), self.assertRaises(probe.BenchError):
            alarms.clear_alarm(live)
        with self.assertRaises(probe.BenchError):
            live.call("alarm-clear", address=4)
        self.assertEqual([c.args[0] for c in console.command.call_args_list],
                         ["stop", "read-state", "read-state", "alarm-clear"])

    def stop(self, **changes):
        t = {"action_kind": "stop", "address": 4, "ok": False, "state": "failed", "execution": "acknowledged",
             "completion": "not_observed", "write_evidence": {"tx_accepted": 8}}
        t.update(changes)
        return t

    def test_eligibility(self):
        self.assertTrue(alarms.stop_eligible(self.stop(), 4))
        self.assertTrue(alarms.stop_eligible(self.stop(execution="unknown"), 4))
        for bad in (dict(execution="not_transmitted"), dict(completion="observed"), dict(ok=True),
                    dict(write_evidence={"tx_accepted": 0}), dict(action_kind="enable"), dict(address=2),
                    dict(group=True)):
            self.assertFalse(alarms.stop_eligible(self.stop(**bad), 4), bad)
        self.assertFalse(alarms.stop_eligible(None, 4))

    def test_branch(self):
        s = lambda motion, position: {"motion": motion, "speed": 0, "position_words": [0, position]}
        self.assertEqual(alarms.fresh_branch([s(6, 100), s(6, 112)]), "moving")
        self.assertEqual(alarms.fresh_branch([s(6, 100), s(6, 100)]), "running")
        self.assertEqual(alarms.fresh_branch([s(2, 100), s(2, 112)]), "unsettled")
        self.assertEqual(alarms.fresh_branch([s(2, 100), dict(s(2, 100), speed=-10)]), "unsettled")
        self.assertEqual(alarms.fresh_branch([s(2, 100), None, s(2, 100)]), "unavailable")
        self.assertEqual(alarms.fresh_branch([s(2, 100), s(2, 100)]), "stopped")
        self.assertEqual(alarms.fresh_branch([None, s(6, 100)]), "unavailable")

    def test_failed_fast_stop_is_never_replayed_by_cleanup(self):
        for loss in (probe.BenchError('lost reply'), {'ok': False, 'execution': 'unknown'},
                     {'ok': True, 'execution': 'unknown', 'outcome': 'observed'}):
            console = mock.Mock(synchronized=True)
            console.command.side_effect = [loss, {'ok': True}]
            live = alarms.Live(console, SimpleNamespace(), {}, SimpleNamespace(address=4), 5)
            with self.assertRaises(probe.BenchError):
                alarms.prepared_stop(live)
            self.assertTrue(live.stop_unconfirmed)
            with self.assertRaises(probe.BenchError):
                alarms.prepared_stop(live)
            console.command.assert_called_once()

    def test_failure_verdicts_keep_ack_and_observation_independent(self):
        def verdict(cid, out):
            run = mock.Mock()
            alarms.case_verdicts(run, cid, {"cases": {cid: out}}, None)
            return {call.args[1]: call.args[2] for call in run.verdict.call_args_list}

        lost = dict(n=1, eligible=True, branch="moving", stop_ok=False, stop={"execution": "unknown"})
        f1 = verdict("F1", {"trials": [lost]})
        self.assertNotEqual(f1["acknowledged"], "PASS")
        self.assertEqual(f1["drive-reported"], "PASS")
        refused = {"result": "axis_conflict"}
        f2 = dict(release={"ok": True}, enable_refused=refused, alarm_clear_refused=refused,
                  stop_fast="observed", stopped=True, enable={"ok": True},
                  check_move={"ok": True, "delta": 200}, creep_after_release="stopped")
        self.assertEqual(verdict("F2", f2)["drive-reported"], "PASS")
        for changed in (dict(stop_fast="unknown"), dict(creep_after_release="running"),
                        dict(check_move={"ok": False, "delta": 200}), dict(check_move={"ok": True, "delta": 199})):
            self.assertEqual(verdict("F2", dict(f2, **changed))["drive-reported"], "FAIL")

        stopped = dict(motion=0, speed=0, position_words=[0, 100])
        rows = [dict(rpm=rpm, y0=y0, stuck_running=rpm == 900, control=rpm == 2000,
                     terminal=dict(execution="acknowledged", ok=rpm == 2000, interrupted_by_stop=rpm == 900),
                     stop=dict(ok=True, execution="acknowledged", outcome="observed") if rpm == 900 else None,
                     after=[stopped, stopped], aux1_while_running=y0 == 4,
                     edges=[dict(active=False), dict(active=True)])
                for rpm, y0 in ((900, 2), (900, 4), (2000, 2)) for _ in range(3)]
        self.assertEqual(set(verdict("R2", dict(rows=rows)).values()), {"PASS"})
        self.assertNotIn("PASS", verdict("R2", dict(rows=rows[:1])).values())
        rows[0]["stop"]["execution"] = "unknown"
        self.assertNotEqual(verdict("R2", dict(rows=rows))["drive-reported"], "PASS")
        rows[0]["stop"]["execution"] = "acknowledged"
        rows[0].pop("aux1_while_running")
        self.assertNotEqual(verdict("R2", dict(rows=rows))["controller-timestamped"], "PASS")

    def test_stop_frames(self):
        line = lambda at, raw: '< {"type":"traffic","kind":"TX","at_us":%d,"start_us":0,"raw_hex":"%s"}' % (at, raw)
        lines = [line(10, "0406002701003F51"), line(20, "0406002701003F51"), line(30, "0406002702003FA1"),
                 line(5, "0406002701003F51"), line(40, "0403000600022 45F"), "not traffic"]
        self.assertEqual(alarms.stop_frames(lines, 10, 40), {"4:normal": 2, "4:fast": 1})

    def test_delay_window(self):
        rng = random.Random(1)
        for _ in range(50):
            d = alarms.hw14_delay(rng, (0.362, 0.392), -0.02)
            self.assertTrue(0.382 <= d <= 0.412)


class InputStopTest(unittest.TestCase):
    """Wired bench 16 F3: the input stop after an eligible, moving failed stop."""

    def rows(self, *items, on_us=1000):
        return [dict(row(i * 0.1, motion, position=position), started_us=on_us + 1 + i * 100_000)
                for i, (motion, position) in enumerate(items)]

    def test_outcome(self):
        self.assertEqual(alarms.input_stop_outcome(self.rows((6, 10), (6, 12), (6, 14)), 1000), "creeping")
        self.assertEqual(alarms.input_stop_outcome(self.rows((6, 10), (6, 10), (6, 10)), 1000), "frozen")
        self.assertEqual(alarms.input_stop_outcome(self.rows((2, 10), (2, 10), (2, 10)), 1000), "ended")
        self.assertEqual(alarms.input_stop_outcome(self.rows((2, 10), (2, 10)), 1000), "indeterminate")  # 100 ms apart.
        self.assertEqual(alarms.input_stop_outcome(self.rows((2, 10), (2, 10), (2, 10)), None), "indeterminate")
        rows = self.rows((6, 8), (6, 8), (2, 10), (2, 10))
        self.assertEqual(alarms.input_stop_outcome(rows, 1000), "creeping")
        self.assertEqual(alarms.input_stop_outcome(rows, 150_000), "indeterminate")  # Only reads begun after the ON.

    def stop(self, **changes):
        out = {"interlock": {"row": "L7"}, "member_row": {"address": 4, "row": "S", "decision": "admit"},
               "on_us": 5_000_000, "off_us": 5_200_000, "on_after_terminal_s": 0.52,
               "stop_fast_after_terminal_s": 1.21, "stop_fast": "observed", "stopped": True, "outcome": "ended"}
        out.update(changes)
        return out

    def out(self, stop=None, **changes):
        out = {"trials": [{"n": 0, "stop_ok": True}, {"n": 1, "stop_ok": False, "eligible": True, "branch": "moving"}],
               "x3_restored": 0, "x3_baseline": 0}
        if stop is not None:
            out["input_stop"] = stop
        out.update(changes)
        return out

    def test_verdicts(self):
        v = alarms.f3_verdicts(self.out(self.stop()), None)
        self.assertEqual((v["controller-timestamped"], v["drive-reported"]), ("PASS", "PASS"), v["reason"])
        for outcome in ("frozen", "creeping"):  # The recorded outcome passes either way.
            self.assertEqual(alarms.f3_verdicts(self.out(self.stop(outcome=outcome)), None)["drive-reported"], "PASS")
        v = alarms.f3_verdicts(self.out(self.stop(outcome="indeterminate")), None)
        self.assertEqual((v["controller-timestamped"], v["drive-reported"]), ("PASS", "indeterminate"))
        # The entry row is the first participant's (L7 here); only the member's own row S counts.
        for changes in (dict(member_row={"address": 4, "row": "L7", "decision": "admit"}),
                        dict(interlock={"row": "S"}, member_row=None), dict(off_us=None),
                        dict(stop_fast_after_terminal_s=2.01)):
            self.assertEqual(alarms.f3_verdicts(self.out(self.stop(**changes)), None)["controller-timestamped"], "FAIL",
                             changes)
        v = alarms.f3_verdicts(self.out(self.stop(stop_fast="unknown")), None)
        self.assertEqual(v["drive-reported"], "FAIL")
        v = alarms.f3_verdicts(self.out(self.stop(stopped=False)), None)
        self.assertEqual(v["drive-reported"], "FAIL")
        v = alarms.f3_verdicts(self.out(self.stop(), x3_restored=6), None)
        self.assertEqual(v["drive-reported"], "FAIL")
        self.assertIn("X3 read back 6, baseline 0", v["reason"])
        refused = {"interlock_refused": "drive 4 has operation 9 pending", "interlock_row": "L4", "rows": [],
                   "stop_fast_after_terminal_s": 0.4, "stop_fast": "completed", "stopped": True,
                   "outcome": "indeterminate"}
        v = alarms.f3_verdicts(self.out(refused), None)
        self.assertEqual((v["controller-timestamped"], v["drive-reported"]), ("FAIL", "FAIL"))
        self.assertIn("no pulse: drive 4 has operation 9 pending", v["reason"])
        v = alarms.f3_verdicts(self.out(), None)  # Not reproduced.
        self.assertEqual((v["controller-timestamped"], v["drive-reported"]), ("indeterminate", "indeterminate"))
        self.assertIn("not reproduced: 2 tries, failed stops [(1, True, 'moving')]", v["reason"])
        self.assertEqual(alarms.f3_verdicts(self.out(), "port lost")["drive-reported"], "FAIL")
        self.assertEqual(alarms.f3_verdicts(self.out(x3_restored=None), None)["drive-reported"], "FAIL")

    def test_case_verdicts_route(self):
        class Run:
            def __init__(self):
                self.out = {}

            def verdict(self, cid, level, verdict, reason=None, evidence=()):
                self.out[(cid, level)] = (verdict, reason)
        run = Run()
        alarms.case_verdicts(run, "F3", {"cases": {"F3": self.out(self.stop())}}, None)
        self.assertEqual({k[1]: v[0] for k, v in run.out.items()},
                         {"controller-timestamped": "PASS", "drive-reported": "PASS"})
        run = Run()
        alarms.case_verdicts(run, "F3", {"cases": {"F3": {"not_run": "F3 runs on drive 4"}}}, None)
        self.assertEqual({v for v in run.out.values()}, {("NOT RUN", "F3 runs on drive 4"), ("NOT RUN", None)})

    def trial(self, seen):
        stop = {"action_kind": "stop", "address": 4, "ok": False, "state": "failed", "execution": "acknowledged",
                "completion": "not_observed", "write_evidence": {"tx_accepted": 8}}
        return {"stop_seen_s": seen, "stop_id": 94, "stop": stop,
                "member": {"io_read": {"ok": True, "operation_id": 90, "started_us": 1, "raw": [0, 1, 2, 3, 6]},
                           "between": [{"command": "read-config", "operation_id": 91}],
                           "after": [{"command": "read-state", "operation_id": 95}]}}

    def live(self):
        calls = []
        live = SimpleNamespace(address=4, timeout=2.0, record={"running_members": []}, views=[], calls=calls,
                               call=lambda name, **kw: calls.append((name, kw)) or {"ok": True},
                               console=object())
        return live

    def test_member(self):
        live = self.live()
        member = alarms.failed_stop_member(live, self.trial(0.0))
        self.assertEqual((member["effect"], member["function"], member["polarity"], member["address"],
                          member["operation_id"], member["output"], member["terminal"]),
                         (records.FAILED_STOP_EFFECT, 6, 0, 4, 94, "mosfet2", "x3"))
        self.assertTrue(records.failed_stop_eligible(member["failed_stop"], 4))

    def test_refused_pulse_still_stops_and_releases(self):
        live = self.live()
        entry = {"row": "L4", "reason": "drive 4 has operation 96 pending", "refusal": None}
        with mock.patch.object(alarms.records, "bench_on", side_effect=records.InterlockRefused(entry)), \
                mock.patch.object(alarms, "prepared_stop", return_value={"outcome": "completed"}) as stop, \
                mock.patch.object(alarms.probe, "observe_stopped", return_value={}), \
                mock.patch.object(alarms.probe, "drive_reported_stopped", return_value=True):
            out = alarms.input_stop_sequence(live, self.trial(alarms.time.monotonic()))
        self.assertEqual(stop.call_count, 1)
        self.assertEqual((out["interlock_row"], out["stopped"], out["outcome"]), ("L4", True, "indeterminate"))
        self.assertLess(out["stop_fast_after_terminal_s"], 2.0)
        self.assertEqual(live.calls, [("release", {"operation_id": 94})])
        self.assertEqual(live.record["running_members"], [])

    def test_late_pulse_is_skipped(self):
        live = self.live()
        with mock.patch.object(alarms.records, "bench_on") as on, \
                mock.patch.object(alarms, "prepared_stop", return_value={"outcome": "completed"}) as stop, \
                mock.patch.object(alarms.probe, "observe_stopped", return_value={}), \
                mock.patch.object(alarms.probe, "drive_reported_stopped", return_value=True):
            out = alarms.input_stop_sequence(live, self.trial(alarms.time.monotonic() - 1.5))
        on.assert_not_called()
        self.assertEqual(stop.call_count, 1)  # The prepared stop fast still goes out.
        self.assertIn("skipped", out)
        self.assertEqual(live.calls, [("release", {"operation_id": 94})])


class PositionLimitsGrammarTest(unittest.TestCase):
    def test_arguments(self):
        self.assertEqual(probe.position_limits_arguments(()), {"request": "show"})
        self.assertEqual(probe.position_limits_arguments(("default",)), {"request": "default"})
        self.assertEqual(probe.position_limits_arguments(("set", "2000", "133334", "100", "case", "hw14")),
                         {"request": "set", "limits": {"max_rpm": 2000, "max_rate": 133334, "min_ramp": 100}, "case": "hw14"})
        for bad in (("set", "0", "1", "1", "case", "a"), ("set", "3001", "1", "1", "case", "a"),
                    ("set", "1", "0", "1", "case", "a"), ("set", "1", "2560001", "1", "case", "a"),
                    ("set", "1", "1", "2001", "case", "a"), ("set", "1", "1", "1", "case", "Bad"),
                    ("set", "1", "1", "1", "name", "a"), ("set", "1", "1", "1", "case", "abcdefghijklmnop"),
                    ("default", "x"), ("other",)):
            with self.assertRaises(ValueError):
                probe.position_limits_arguments(bad)

    def reply(self, **changes):
        item = {"ok": True, "result": "done", "request": "set", "reason": "none", "bus_traffic": False,
                "source": "installed", "case": "hw14", "address": 4, "max_rpm": 2000, "max_rate": 133334,
                "min_ramp": 100, "subdivision": 4000, "maximum_position_rpm": 2000, "default_maximum_position_rpm": 750,
                "install_binding": 3, "install_configuration": 9,
                "defaults": {"max_rpm": 2000, "max_rate": 50000, "min_ramp": 100}}
        item.update(changes)
        return item

    def test_reply_check(self):
        handle = SimpleNamespace(host_args=("set", "2000", "133334", "100", "case", "hw14"))
        probe.Console._check_position_limits(handle, self.reply())
        for bad in (dict(maximum_position_rpm=750), dict(case=""), dict(source="default"), dict(bus_traffic=True),
                    dict(defaults={"max_rpm": 2000, "max_rate": 200000, "min_ramp": 100}), dict(max_rate=133333),
                    dict(install_binding=0)):
            with self.assertRaises(probe.BenchError, msg=str(bad)):
                probe.Console._check_position_limits(handle, self.reply(**bad))
        show = SimpleNamespace(host_args=())
        probe.Console._check_position_limits(show, self.reply(
            request="show", source="default", case="", max_rate=50000, maximum_position_rpm=750,
            install_binding=0, install_configuration=0))


class PlanTest(unittest.TestCase):
    def test_plan_routes_every_field(self):
        baseline = records.load_baseline(records.DEFAULT_BASELINE)
        args = SimpleNamespace(address=4, cases=["G1", "A1", "A3", "A4", "A5", "F1", "F2", "R2", "F4", "N1"],
                               image_level="16")
        write_list, restoration, cases, *_ = alarms.plan(args, baseline, velocity.facts())
        keys = {e["key"] for e in write_list}
        self.assertTrue({"filters.deviation-threshold", "io.y0", "io.output-polarity", "drive.subdivision",
                         "profile.acceleration", "jog.speed"} <= keys)
        self.assertTrue(restoration["admissible"], restoration["refused"])
        self.assertEqual([c["id"] for c in cases], args.cases)

    def test_not_run_verdicts(self):
        class Run:
            def __init__(self):
                self.out = {}

            def verdict(self, cid, level, verdict, reason=None, evidence=()):
                self.out[(cid, level)] = (verdict, reason)
        run = Run()
        for cid in ("F4", "R1", "R3", "N1", "F3"):
            alarms.case_verdicts(run, cid, {"cases": {}}, None)
            mine = [v for k, v in run.out.items() if k[0] == cid]
            self.assertTrue(all(v[0] == "NOT RUN" for v in mine) and any(v[1] for v in mine), cid)
        alarms.case_verdicts(run, "F1", {"cases": {"F1": {"trials": [{"n": 0, "stop_ok": True}]}}}, None)
        self.assertEqual(run.out[("F1", "drive-reported")][0], "indeterminate")
        alarms.case_verdicts(run, "F2", {"cases": {"F1": {"trials": [{"n": 0, "stop_ok": True}]}}}, None)
        self.assertEqual(run.out[("F2", "drive-reported")][0], "NOT RUN")

    def test_f3_plan(self):
        baseline = records.load_baseline(records.DEFAULT_BASELINE)
        args = SimpleNamespace(address=4, cases=["F3", "F1"], image_level="16")
        write_list, restoration, cases, commands, bounds, *_ = alarms.plan(args, baseline, velocity.facts())
        planned = {e["key"]: e["candidate"] for e in write_list}
        self.assertEqual({k: planned[k] for k in ("io.x3", "drive.subdivision")}, {"io.x3": 6, "drive.subdivision": None})
        self.assertTrue(restoration["admissible"], restoration["refused"])
        self.assertIn("io.x3", [s["key"] for s in restoration["steps"]])
        self.assertEqual(bounds["f3"]["function"], 6)
        self.assertTrue(any(c.startswith("F3 (drive 4)") for c in commands))
        keys = {e["key"] for e in alarms.plan(SimpleNamespace(**dict(vars(args), address=2)), baseline,
                                              velocity.facts())[0]}
        self.assertNotIn("io.x3", keys)  # F3 is NOT RUN on drives 1 and 2: no X3 write.

    def test_owner_cases_plan(self):
        baseline = records.load_baseline(records.DEFAULT_BASELINE)
        args = SimpleNamespace(address=4, cases=["R1", "R3"], image_level="16", owner_present=True)
        write_list, restoration, cases, commands, bounds, *_ = alarms.plan(args, baseline, velocity.facts())
        planned = {e["key"]: e["candidate"] for e in write_list}
        self.assertEqual({k: planned[k] for k in ("drive.subdivision", "io.y0", "io.custom")},
                         {"drive.subdivision": None, "io.y0": 9, "io.custom": 1})
        self.assertIn("profile.acceleration", planned)
        self.assertTrue(restoration["admissible"], restoration["refused"])
        order = [s["key"] for s in restoration["steps"]]
        self.assertLess(order.index("io.custom"), order.index("io.y0"))  # The custom bit off before Y0 leaves 9.
        self.assertEqual((bounds["hw01"]["attempts"], bounds["q04"]["attempts"], bounds["owner_present"]), (20, 3, True))
        self.assertTrue(any(c.startswith("R1 (owner present") for c in commands))
        self.assertTrue(any(c.startswith("R3 (owner present") for c in commands))
        r1 = dict(vars(args), cases=["R1"])
        planned = {e["key"]: e["candidate"] for e in alarms.plan(SimpleNamespace(**r1), baseline, velocity.facts())[0]}
        self.assertTrue({"drive.subdivision", "io.y0"} <= set(planned) and "io.custom" not in planned)
        for changes in (dict(owner_present=False), dict(address=2)):  # NOT RUN: no write planned.
            other = SimpleNamespace(**dict(vars(args), **changes))
            keys = {e["key"] for e in alarms.plan(other, baseline, velocity.facts())[0]}
            self.assertFalse({"drive.subdivision", "io.y0", "io.custom"} & keys, changes)


def row(t, motion, speed=0, position=6112):
    return {"t": t, "motion": motion, "speed": speed, "position": position}


class Hw01ClassTest(unittest.TestCase):
    STOP_OK = {"ok": True, "outcome": "observed", "execution": "acknowledged"}
    STOP_LIMIT = {"ok": False, "outcome": "observation_limit"}

    def wait(self, end):
        """Six seconds of rows: moving for 3 s, then ``end(t)`` from 3 s."""
        moving = [row(i * 0.05, 4, 60, 3000 + 50 * i) for i in range(60)]
        return moving + [end(3.0 + i * 0.05) for i in range(60)]

    def test_frozen_tail_reproduced(self):
        rows = self.wait(lambda t: row(t, 4, 0, 6112))
        after = [row(6.1 + i * 0.05, 4) for i in range(3)]
        before = copy.deepcopy((rows, after))
        self.assertEqual(alarms.hw01_class(rows, self.STOP_LIMIT, after), "reproduced")
        self.assertEqual(alarms.hw01_class(rows, self.STOP_OK, [row(6.1, 1)] * 3), "reproduced")
        self.assertEqual((rows, after), before)

    def test_stop_limit_with_running_reproduced(self):
        rows = self.wait(lambda t: row(t, 4, 60, int(t * 1000)))  # Still moving: no frozen tail.
        self.assertEqual(alarms.hw01_class(rows, self.STOP_LIMIT, [row(6.1, 4)] * 3), "reproduced")
        self.assertEqual(alarms.hw01_class(rows, self.STOP_LIMIT, [row(6.1, 4), row(6.2, 1)]), "indeterminate")
        self.assertEqual(alarms.hw01_class(rows, self.STOP_LIMIT, []), "indeterminate")

    def test_normal(self):
        rows = self.wait(lambda t: row(t, 1, 0, 6000))
        self.assertEqual(alarms.hw01_class(rows, self.STOP_OK, [row(6.1, 1)] * 3), "normal")
        for change in (dict(execution="unknown"), dict(outcome="acknowledged")):
            stop = dict(self.STOP_OK, **change)
            self.assertEqual(alarms.hw01_class(rows, stop, [row(6.1, 1)] * 3), "indeterminate")

    def test_indeterminate(self):
        in_position = self.wait(lambda t: row(t, 1, 0, 6000))
        for last in (row(6.3, 1, -10), row(6.3, 1, 0, 7)):
            after = [row(6.1, 1), row(6.2, 1), last]
            self.assertEqual(alarms.hw01_class(in_position, self.STOP_OK, after), "indeterminate")
        unread = alarms.state_row(6.1, None)
        self.assertEqual(alarms.hw01_class(in_position, self.STOP_OK, [row(6.1, 1), unread, row(6.2, 1)]), "indeterminate")
        self.assertEqual(alarms.hw01_class(in_position, {"ok": False, "outcome": "transport_error"}, [row(6.1, 1)] * 3),
                         "indeterminate")
        self.assertEqual(alarms.hw01_class(in_position, self.STOP_OK, [row(6.1, 5)] * 3), "indeterminate")
        moving = self.wait(lambda t: row(t, 4, 60, int(t * 1000)))
        self.assertEqual(alarms.hw01_class(moving, self.STOP_OK, [row(6.1, 1)] * 3), "indeterminate")
        short = [row(0.0, 4, 60, 1), row(5.5, 4, 0, 6112), row(6.0, 4, 0, 6112)]  # Two tail rows are not enough.
        self.assertEqual(alarms.hw01_class(short, self.STOP_OK, [row(6.1, 1)] * 3), "indeterminate")
        self.assertEqual(alarms.hw01_class([alarms.state_row(t, None) for t in (0, 1, 2)], None, None), "indeterminate")

    def test_state_row(self):
        self.assertEqual(alarms.state_row(1.5, {"motion": 4, "speed": 0, "position_words": [0xFFFF, 0xFFF6]}),
                         {"t": 1.5, "motion": 4, "speed": 0, "position": -10})
        self.assertEqual(alarms.state_row(1.5, None), {"t": 1.5, "motion": None, "speed": None, "position": None})


class Q04ClassTest(unittest.TestCase):
    def attempt(self, **changes):
        expected = {"subdivision": 4000, "y0": 9, "custom": 1, "ramps_speed": [100, 100, 2700]}
        a = {"n": 0, "ramp": 100, "expected": expected, "settings": copy.deepcopy(expected),
             "terminal": {"ok": True, "outcome": "completed"}, "missing_reply": False, "alarm": False,
             "aux1_before": False, "aux1_after": False, "edges": [{"at_us": 5, "active": False}]}
        a.update(changes)
        return a

    def test_normal(self):
        a = self.attempt()
        before = copy.deepcopy(a)
        self.assertEqual(alarms.q04_class(a), "normal")
        self.assertEqual(alarms.q04_signature(a), {"missing_reply": False, "lost": [], "unread": [],
                                                   "canary_drop": False, "alarm": False})
        self.assertEqual(a, before)

    def test_reset_to_stored_values(self):
        stored = {"subdivision": 1000, "y0": 0, "custom": 0, "ramps_speed": [100, 100, 60]}
        a = self.attempt(settings=stored, missing_reply=True, terminal={"ok": False, "outcome": "transport_error"})
        self.assertEqual(alarms.q04_signature(a)["lost"], ["custom", "ramps_speed", "subdivision", "y0"])
        self.assertEqual(alarms.q04_class(a), "reproduced")
        self.assertEqual(alarms.q04_class(self.attempt(settings=dict(self.attempt()["settings"], subdivision=1000))),
                         "reproduced")

    def test_canary(self):
        self.assertEqual(alarms.q04_class(self.attempt(edges=[{"at_us": 9, "active": True}])), "reproduced")
        self.assertEqual(alarms.q04_class(self.attempt(aux1_after=True)), "reproduced")
        self.assertEqual(alarms.q04_class(self.attempt(aux1_before=None, aux1_after=True)), "normal")

    def test_missing_reply(self):
        silent = {"ok": False, "outcome": "transport_error"}
        self.assertEqual(alarms.q04_class(self.attempt(missing_reply=True, terminal=silent)), "reproduced")
        # Alarm 5's silence keeps RAM: a missing reply with an alarm and every word kept is not Q04.
        self.assertEqual(alarms.q04_class(self.attempt(missing_reply=True, terminal=silent, alarm=True)), "indeterminate")

    def test_indeterminate(self):
        self.assertEqual(alarms.q04_class(self.attempt(settings={"subdivision": 4000, "y0": 9})), "indeterminate")
        self.assertEqual(alarms.q04_class(self.attempt(terminal={"ok": False, "outcome": "observation_limit"})),
                         "indeterminate")
        self.assertEqual(alarms.q04_class({"n": 0, "refused": "busy"}), "indeterminate")
        self.assertEqual(alarms.q04_class(None), "indeterminate")


class OwnerCaseTest(unittest.TestCase):
    def live(self, owner, address=4):
        return SimpleNamespace(args=SimpleNamespace(owner_present=owner), address=address)

    def test_gating_before_any_call(self):
        self.assertEqual(alarms.case_hw01(self.live(False), {}), {"not_run": alarms.CASES["R1"]["reason"]})
        self.assertEqual(alarms.case_q04(self.live(False), {}), {"not_run": alarms.CASES["R3"]["reason"]})
        self.assertEqual(alarms.case_hw01(self.live(True, 2), {}), {"not_run": "R1 runs on drive 4"})
        self.assertEqual(alarms.case_q04(self.live(True, 1), {}), {"not_run": "R3 runs on drive 4"})

    def test_power_cycle_blocks_later_motion(self):
        class Live:
            address, timeout, console, power_cycle_required = 4, 1.0, None, True

            def __init__(self):
                self.record, self.relay_operations, self.calls = {}, [], []

            def call(self, name, **kwargs):
                self.calls.append(name)
                return {"ok": True}
        live = Live()
        with mock.patch.object(alarms.records, "check_input_agreement", return_value={}), \
                mock.patch.object(alarms.records, "use_drive"):
            detail = alarms.run_cases(live, SimpleNamespace(owner_present=True), ["R1", "R2", "R3", "N1"])
        for cid in ("R1", "R2", "R3"):
            self.assertEqual(detail["cases"][cid], {"not_run": alarms.POWER_CYCLE})
        self.assertEqual(detail["cases"]["N1"], {"note": alarms.CASES["N1"]["reason"]})
        self.assertEqual(live.calls, ["position-limits"])


class OwnerVerdictTest(unittest.TestCase):
    class Run:
        def __init__(self):
            self.out = {}

        def verdict(self, cid, level, verdict, reason=None, evidence=()):
            self.out[(cid, level)] = (verdict, reason)

    def verdict(self, cid, out, error=None):
        run = self.Run()
        alarms.case_verdicts(run, cid, {"cases": {cid: out}}, error)
        (first, reason), (second, other) = run.out[(cid, "drive-reported")], run.out[(cid, "controller-timestamped")]
        self.assertEqual(first, second)
        self.assertIsNone(other)  # The reason is recorded once.
        return first, reason

    @staticmethod
    def hw01(n, cls):
        return {"n": n, "class": cls, "rows": [row(6.0, 4 if cls == "reproduced" else 1)],
                "stop": {"outcome": "observation_limit" if cls == "reproduced" else "completed"},
                "aux1_running": [[1.0, False]]}

    @staticmethod
    def q04(n, cls, **extra):
        return dict({"n": n, "ramp": 100, "class": cls, "terminal": {"outcome": "completed"},
                     "signature": {"missing_reply": False, "lost": [], "unread": [], "canary_drop": False,
                                   "alarm": False}}, **extra)

    def test_r1(self):
        verdict, reason = self.verdict("R1", {"attempts": [self.hw01(0, "normal"), self.hw01(1, "reproduced")],
                                              "power_cycle_required": True})
        self.assertEqual(verdict, "PASS")
        self.assertTrue(reason.startswith("reproduced at try 2; power cycle required: 1 normal"), reason)
        verdict, reason = self.verdict("R1", {"attempts": [self.hw01(n, "normal") for n in range(20)]})
        self.assertEqual(verdict, "indeterminate")
        self.assertTrue(reason.startswith("NOT REPRODUCED in 20 tries"), reason)
        self.assertEqual(self.verdict("R1", {"attempts": [self.hw01(0, "normal")]}, error="lost reply")[0], "FAIL")
        self.assertEqual(self.verdict("R1", {"attempts": [{"n": 0, "refused": "busy"}]})[0], "FAIL")
        self.assertEqual(self.verdict("R1", {"attempts": []}, error="setup")[0], "FAIL")
        self.assertEqual(self.verdict("R1", {"not_run": alarms.CASES["R1"]["reason"]}),
                         ("NOT RUN", alarms.CASES["R1"]["reason"]))

    def test_r3(self):
        control = self.q04(0, "normal", ramp=500, control=True)
        verdict, reason = self.verdict("R3", {"attempts": [self.q04(n, "normal") for n in range(3)], "control": control})
        self.assertEqual(verdict, "indeterminate")
        self.assertTrue(reason.startswith("NOT REPRODUCED in 4 tries") and "control 500/500 normal" in reason, reason)
        self.assertTrue(reason.endswith("cause unresolved without supply data"), reason)
        verdict, reason = self.verdict("R3", {"attempts": [self.q04(0, "reproduced")],
                                              "control": {"not_run": alarms.POWER_CYCLE}})
        self.assertEqual(verdict, "PASS")
        self.assertTrue(reason.startswith("reproduced at try 1; power cycle required") and
                        "control 500/500 not run" in reason, reason)
        verdict, reason = self.verdict("R3", {"attempts": [self.q04(n, "normal") for n in range(3)],
                                              "control": dict(control, **{"class": "reproduced"})})
        self.assertEqual(verdict, "PASS")
        self.assertTrue(reason.startswith("reproduced at the control"), reason)
        self.assertEqual(self.verdict("R3", {"attempts": [self.q04(n, "normal") for n in range(3)]})[0], "FAIL")
        self.assertEqual(self.verdict("R3", {"attempts": [self.q04(0, "normal")], "control": control},
                                      error="lost reply")[0], "FAIL")
        self.assertEqual(self.verdict("R3", {"not_run": "R3 runs on drive 4"}), ("NOT RUN", "R3 runs on drive 4"))


if __name__ == "__main__":
    unittest.main()
