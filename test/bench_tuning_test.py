"""Wired bench 15 control-and-tuning harness: Y0 intervals from aux1 edges, the
in-position sample, the threshold bisection, the spread comparison, the plan
and the verdicts (no port)."""
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import bench_records as records  # noqa: E402
import bench_tuning as tun  # noqa: E402


def sample(end_us, motion):
    return {"motion": motion, "windows": {"motion": [end_us - 2000, end_us]}}


class IntervalTest(unittest.TestCase):
    def test_running_and_in_position_edges(self):
        # aux1 is inverted: Y0 = 2 on (running) reads inactive, Y0 = 4 off (left position) reads active.
        running = {"t0_us": 0, "t1_us": 3000000, "edges": [{"at_us": 50000, "active": False}, {"at_us": 1150000, "active": True}]}
        self.assertEqual(tun.y0_interval(running, 2), 1100.0)
        arrival = {"t0_us": 0, "t1_us": 3000000, "edges": [{"at_us": 52000, "active": True}, {"at_us": 1153000, "active": False}]}
        self.assertEqual(tun.y0_interval(arrival, 4), 1101.0)
        self.assertIsNone(tun.y0_interval(arrival, 2))  # The wrong first level is not a running edge.
        self.assertIsNone(tun.y0_interval({"t0_us": 0, "t1_us": 1, "edges": []}, 4))
        self.assertIsNone(tun.y0_interval(running, 5))

    def test_edges_outside_the_window_are_ignored(self):
        trial = {"t0_us": 100, "t1_us": 1000, "edges": [{"at_us": 50, "active": False}, {"at_us": 200, "active": False},
                                                        {"at_us": 1200, "active": True}]}
        self.assertIsNone(tun.y0_interval(trial, 2))


class InPositionTest(unittest.TestCase):
    def test_needs_the_move_to_leave_its_position(self):
        samples = [sample(10, 1), sample(20, 1), sample(30, 4), sample(40, 4), sample(50, 1)]
        self.assertEqual(tun.first_in_position(samples, 0), 50)
        self.assertIsNone(tun.first_in_position([sample(10, 1), sample(20, 1)], 0))
        self.assertEqual(tun.first_in_position([sample(10, 0), sample(20, 1)], 0), 20)


class AnalysisTest(unittest.TestCase):
    def test_spread_and_trend(self):
        base = tun.spread([1100.0, 1101.0, 1102.0])
        self.assertEqual(base, {"n": 3, "min": 1100.0, "max": 1102.0, "mean": 1101.0})
        self.assertEqual(tun.beyond([1090.0, 1095.0], base), "earlier")
        self.assertEqual(tun.beyond([1110.0], base), "later")
        self.assertEqual(tun.beyond([1101.5, 1099.0], base), "within")
        self.assertEqual(tun.beyond([None], base), "unknown")
        self.assertIsNone(tun.spread([None]))

    def test_percent_rounds_half_up_like_the_application(self):
        # Python's round() rounds 76.5 to 76; candidatePercent gives 77 (wired bench 15 T5).
        self.assertEqual(tun.percent(102, 75), 77)
        self.assertEqual((tun.percent(409, 75), tun.percent(409, 125), tun.percent(6553, 125)), (307, 511, 8191))

    def test_bisection(self):
        self.assertEqual(tun.bisect_next(4000, 0), 2000)
        self.assertEqual(tun.bisect_next(5, 4), None)
        passing, alarming, steps = 4000, 0, 0
        while (candidate := tun.bisect_next(passing, alarming)) is not None:
            steps += 1
            if candidate < 137:
                alarming = candidate
            else:
                passing = candidate
        self.assertEqual((passing, alarming), (137, 136))
        self.assertLessEqual(steps, tun.THRESHOLD_STEPS)

    def test_brake_edges(self):
        edges = [{"at_us": 900, "active": True}, {"at_us": 1500, "active": False}, {"at_us": 9000, "active": True}]
        self.assertEqual(tun.brake_edges(edges, 1000, 5000), [{"after_ms": 0.5, "active": False}])


class PlanAndVerdictTest(unittest.TestCase):
    def test_every_case_has_levels_and_kind(self):
        for cid, case in tun.CASES.items():
            self.assertTrue(case["levels"], cid)
            self.assertIn(case["kind"], ("baseline", "candidates", "threshold", "gains", "closed-loop", "not-run",
                                         "algorithm", "collision", "encoder"), cid)
        self.assertEqual(tun.CASES["T12"]["kind"], "encoder")
        self.assertIn("--owner-present", tun.CASES["T12"]["reason"])

    def test_plan_has_an_admissible_restoration(self):
        class Args:
            address, image_level, cases = 4, "15", ["B", "T1", "T5", "T6", "T7", "T8", "T9", "T13"]
        baseline = records.load_baseline()
        write_list, plan, cases, *_ = tun.plan(Args, baseline, tun.velocity.facts())
        keys = {e["key"] for e in write_list}
        self.assertTrue({"io.y0", "filters.arrival-window", "current-loop.kp", "la.kp1", "control.lock-delay",
                         "control.lock-current", "control.closed-maximum-current", "collision.threshold"} <= keys)
        self.assertTrue(plan["admissible"], plan["refused"])
        self.assertEqual([c["id"] for c in cases], Args.cases)

    def test_algorithm_verdict_needs_zero_traffic(self):
        class Run:
            def __init__(self):
                self.out = {}

            def verdict(self, cid, level, verdict, reason=None, evidence=()):
                self.out[(cid, level)] = verdict
        refused = {"accepted": False, "result": "invalid", "latest_before": 5, "latest_after": 5}
        check = {"admitted": False, "reason": "algorithm_refused"}
        run = Run()
        tun.case_verdicts(run, "T11", {"cases": {"T11": {"writes": {1: refused, 2: refused}, "checks": {1: check, 2: check}}}}, None)
        self.assertEqual(run.out[("T11", "sent")], "PASS")
        moved = dict(refused, latest_after=6)
        tun.case_verdicts(run, "T11", {"cases": {"T11": {"writes": {1: moved, 2: refused}, "checks": {1: check, 2: check}}}}, None)
        self.assertEqual(run.out[("T11", "sent")], "FAIL")
        tun.case_verdicts(run, "T12", {"cases": {}}, None)
        self.assertEqual(run.out[("T12", "drive-reported")], "NOT RUN")


def st(position, motion=1, alarm=0, speed=0):
    """A read-state sample with the position as two words, high word first."""
    bits = position & 0xFFFFFFFF
    return {"motion": motion, "alarm": alarm, "speed": speed, "position_words": [bits >> 16, bits & 0xFFFF]}


class Run:
    def __init__(self):
        self.out = {}

    def verdict(self, cid, level, verdict, reason=None, evidence=()):
        self.out[(cid, level)] = (verdict, reason)


class T12AnalysisTest(unittest.TestCase):
    def test_runaway_rule(self):
        self.assertIsNone(tun.runaway(st(1400), 1000))
        self.assertEqual(tun.runaway(st(1401), 1000), "position")
        self.assertEqual(tun.runaway(st(599), 1000), "position")      # Away in either direction.
        self.assertEqual(tun.runaway(st(-500), -100), None)
        self.assertEqual(tun.runaway(st(1000, speed=61), 1000), "speed")
        self.assertEqual(tun.runaway(st(1000, speed=0x10000 - 61), 1000), "speed")  # Signed speed word.
        self.assertIsNone(tun.runaway(st(1000, speed=60), 1000))
        self.assertIsNone(tun.runaway(st(5000), None))                # No start: speed only.

    def test_settle_decision(self):
        self.assertIsNone(tun.settle_decision([st(2000), st(2000), st(2001)]))
        self.assertIsNone(tun.settle_decision([st(8000)] * 3))         # A steady jump is not drift.
        self.assertEqual(tun.settle_decision([st(2000), None, st(2000)]), "silent")
        self.assertEqual(tun.settle_decision([]), "silent")
        self.assertEqual(tun.settle_decision([st(2000), st(2000, alarm=5)]), "alarm")
        self.assertEqual(tun.settle_decision([st(2000, motion=1 | tun.ALARM)]), "alarm")
        self.assertEqual(tun.settle_decision([st(2000, speed=80)]), "runaway-speed")
        self.assertEqual(tun.settle_decision([st(2000), st(2000, motion=tun.RUNNING)]), "drift")
        self.assertEqual(tun.settle_decision([st(2000), st(2021)]), "drift")

    def test_watch_decision(self):
        self.assertIsNone(tun.watch_decision(st(1000, motion=1), 1000, 0.05, False))  # Not started yet.
        self.assertIsNone(tun.watch_decision(st(1100, motion=tun.RUNNING, speed=30), 1000, 0.3, False))
        self.assertEqual(tun.watch_decision(st(1200, motion=1), 1000, 0.6, True), "done")
        self.assertEqual(tun.watch_decision(st(1200, motion=1), 1000, 3.1, False), "done")
        self.assertEqual(tun.watch_decision(st(1150, motion=tun.RUNNING), 1000, 3.1, True), "runaway-time")
        self.assertEqual(tun.watch_decision(st(1150, motion=1, speed=3), 1000, 3.1, True), "runaway-time")
        self.assertEqual(tun.watch_decision(st(1401, motion=tun.RUNNING), 1000, 0.5, False), "runaway-position")
        self.assertEqual(tun.watch_decision(st(1100, motion=tun.RUNNING, speed=70), 1000, 0.5, False), "runaway-speed")
        self.assertEqual(tun.watch_decision(st(1100, motion=tun.RUNNING, alarm=5), 1000, 0.5, False), "alarm")
        # Runaway outranks an alarm in the same sample: stop fast and release.
        self.assertEqual(tun.watch_decision(st(1500, alarm=5), 1000, 0.5, False), "runaway-position")

    def record(self, before=1000, written=(1000, 1000, 1000), start=1000, end=1200, decision="done", alarm=0, **extra):
        out = {"baseline": 4000, "value": 2000, "readback": 2000, "algorithm": 3, "before": tun.brief(st(before)),
               "after_write": [tun.brief(st(p)) for p in written], "settle_decision": None,
               "move": {"start": start, "decision": decision, "samples": [tun.brief(st(start + 100, tun.RUNNING))],
                        "end": tun.brief(st(end, alarm=alarm)), "terminal": {"ok": True, "outcome": "completed"}},
               "restore": {"readback": 4000}, "check_move": {"ok": True, "outcome": "completed", "delta": 200, "alarm": 0}}
        out.update(extra)
        return out

    def test_outcome_classes(self):
        o = tun.t12_outcome(self.record())
        self.assertEqual((o["kind"], o["jump"], o["delta"], o["ratio"]), ("no effect", 0, 200, 1.0))
        o = tun.t12_outcome(self.record(written=(2000, 2000, 2000), start=2000, end=2200))
        self.assertEqual((o["kind"], o["jump"]), ("scale change", 1000))  # The position word rescaled at the write.
        o = tun.t12_outcome(self.record(end=1400))
        self.assertEqual((o["kind"], o["ratio"]), ("scale change", 2.0))
        o = tun.t12_outcome(self.record(end=1100))
        self.assertEqual((o["kind"], o["ratio"]), ("scale change", 0.5))
        o = tun.t12_outcome(self.record(decision="alarm", alarm=5))
        self.assertEqual((o["kind"], o["alarm"]), ("alarm", 5))
        self.assertEqual(tun.t12_outcome(self.record(decision="runaway-position"))["kind"], "runaway")
        drift = self.record(settle_decision="drift", move={})
        self.assertEqual(tun.t12_outcome(drift)["kind"], "runaway")
        refused = self.record(move={"start": 1000, "refused": "busy", "samples": []})
        self.assertEqual(tun.t12_outcome(refused)["kind"], "incomplete")
        # An alarm after the write, before any move, from the silence recovery read.
        silent = self.record(settle_decision="silent", move={},
                             settle={"silence": {"after": tun.brief(st(1000, alarm=5))}, "stop": "observed"})
        self.assertEqual(tun.t12_outcome(silent)["kind"], "alarm")

    def test_verdict(self):
        run = Run()
        detail = {"cases": {"T12": self.record()}}
        tun.case_verdicts(run, "T12", detail, None)
        verdict, reason = run.out[("T12", "drive-reported")]
        self.assertEqual(verdict, "PASS")
        self.assertIn("outcome no effect", reason)
        self.assertIn("ratio 1.0", reason)
        for changed in ({"restore": {"error": "readback 2000", "word": 2000}}, {"restore": {"readback": 2000}},
                        {"check_move": {"ok": True, "delta": 199, "alarm": 0}},
                        {"check_move": {"ok": False, "delta": 200, "alarm": 0}},
                        {"check_move": {"ok": True, "delta": 200, "alarm": 5}}):
            tun.case_verdicts(run, "T12", {"cases": {"T12": self.record(**changed)}}, None)
            self.assertEqual(run.out[("T12", "drive-reported")][0], "FAIL", changed)
        tun.case_verdicts(run, "T12", {"cases": {"T12": self.record(decision="runaway-time")}}, None)
        self.assertEqual(run.out[("T12", "drive-reported")][0], "FAIL")
        tun.case_verdicts(run, "T12", {"cases": {"T12": self.record(decision="alarm", alarm=5)}}, None)
        self.assertEqual(run.out[("T12", "drive-reported")][0], "PASS")
        partial = {k: v for k, v in self.record().items() if k not in ("restore", "check_move")}
        tun.case_verdicts(run, "T12", {"cases": {"T12": partial}}, RuntimeError("console lost"))
        verdict, reason = run.out[("T12", "drive-reported")]
        self.assertEqual(verdict, "FAIL")
        self.assertIn("console lost", reason)

    def test_owner_gate_and_not_run(self):
        class Present:
            owner_present = True

        class Absent:
            owner_present = False
        self.assertTrue(tun.owner_present(Present))
        self.assertFalse(tun.owner_present(Absent))
        self.assertFalse(tun.owner_present(object()))
        run = Run()
        tun.case_verdicts(run, "T12", {"cases": {"T12": {"not_run": tun.CASES["T12"]["reason"]}}}, None)
        verdict, reason = run.out[("T12", "drive-reported")]
        self.assertEqual(verdict, "NOT RUN")
        self.assertIn("--owner-present", reason)

    def test_plan_entry(self):
        baseline = records.load_baseline()

        class Args:
            address, image_level, cases, owner_present = 4, "15", ["T12"], True
        write_list, plan, cases, commands, bounds, *_ = tun.plan(Args, baseline, tun.velocity.facts())
        self.assertIn(tun.T12_KEY, {e["key"] for e in write_list})
        self.assertTrue(plan["admissible"], plan["refused"])
        texts = [s["write"]["text"] for s in plan["steps"] if s["key"] == tun.T12_KEY]
        self.assertEqual(texts, ["control set encoder-resolution 4000 4"])
        self.assertTrue(any("motor-release" in c and "encoder-resolution 2000" in c for c in commands))
        self.assertEqual(bounds["t12"]["runaway_position"], 400)
        self.assertEqual(bounds["t12"]["runaway_speed_word"], 60)
        self.assertEqual([c["id"] for c in cases], ["T12"])
        Args.owner_present = False
        write_list, plan, _, commands, bounds, *_ = tun.plan(Args, baseline, tun.velocity.facts())
        self.assertNotIn(tun.T12_KEY, {e["key"] for e in write_list})
        self.assertIn("T12: NOT RUN without --owner-present (no frame)", commands)
        self.assertFalse(bounds["t12"]["owner_present"])


class FakeConsole:
    def __init__(self, log):
        self.log, self.stop_ok = log, True

    def begin(self, name, **kwargs):
        self.log.append(("begin", name))
        return SimpleNamespace(accepted=True, terminal={"ok": True}, name=name, operation_id=77)

    def wait(self, handle, release=False):
        self.log.append(("wait", handle.name))
        if handle.name == "stop" and not self.stop_ok:
            return {"ok": False, "outcome": "observation_limit"}
        return {"ok": True, "outcome": "completed"}

    def release_after_stop(self, stop_id, **kwargs):
        self.log.append(("release-after-stop", stop_id, kwargs["mechanics_permit_release"], kwargs["triggers_inhibited"]))
        return {"ok": True, "outcome": "observed"}


class FakeLive:
    """Scripted reads; every command lands in ``log``."""

    def __init__(self, reads):
        self.log, self.reads = [], list(reads)
        self.console = FakeConsole(self.log)
        self.address, self.timeout, self.samples = 4, 5, []

    def read_state(self, address):
        if not self.reads:
            raise AssertionError("unexpected read; log %s" % self.log)
        self.log.append(("read",))
        return self.reads.pop(0)

    def call(self, name, **kwargs):
        self.log.append((name,))
        return {"ok": True, "outcome": "observed"}


class T12FlowTest(unittest.TestCase):
    """case_encoder against a scripted drive: the gates, the abort order, the
    restore before the enable and the check move."""

    def run_case(self, live, admitted=True, stopped=None, write=None):
        def check(_, key, value):
            live.log.append(("check", value))
            return {"admitted": value == 4000 or admitted, "rule": "exact_restore" if value == 4000 else "row",
                    "reason": "none" if admitted else "encoder_change_refused"}

        def written(_, key, value):
            live.log.append(("write", value))
            return value

        def relative(_, steps, rpm):
            live.log.append(("relative", steps, rpm))
            return {"ok": True, "outcome": "completed"}, []
        stub = lambda name, value=None: (lambda *a, **k: live.log.append((name,)) or value)
        patches = [mock.patch.object(tun, "control_words", lambda _: [3, 4000, 5600, 100, 40, 100, 40, 200]),
                   mock.patch.object(tun, "baseline_value", lambda _, key: {tun.T12_KEY: 4000, "control.algorithm": 3}[key]),
                   mock.patch.object(tun, "restore_check", check), mock.patch.object(tun, "write", write or written),
                   mock.patch.object(tun, "relative", relative), mock.patch.object(tun, "headroom", stub("headroom")),
                   mock.patch.object(tun, "motion_ready", stub("ready")),
                   mock.patch.object(tun, "prepared_stop", stub("stop fast", {"outcome": "observed"})),
                   mock.patch.object(tun, "reconcile", stub("reconcile", {})),
                   mock.patch.object(tun, "stopped_sample", lambda _: live.log.append(("stopped",)) or stopped),
                   mock.patch.object(tun.time, "sleep", lambda s: None)]
        for p in patches:
            p.start()
        try:
            return tun.case_encoder(live, {})
        finally:
            for p in patches:
                p.stop()

    def test_refused_admission_sends_nothing(self):
        live = FakeLive([])
        out = self.run_case(live, admitted=False)
        self.assertEqual(out["not_run"], "encoder-resolution 2000 refused before TX: encoder_change_refused")
        self.assertEqual(live.log, [("check", 4000), ("check", 2000)])

    def test_no_effect_run(self):
        reads = [st(1000), st(1000), st(1000), st(1000),               # before, three after the write
                 st(1000), st(1100, tun.RUNNING, speed=30), st(1200),  # move start and polls
                 st(1200),                                             # move end
                 st(1200), st(1200),                                   # restore before/after
                 st(1200), st(1400)]                                   # check move before/after
        live = FakeLive(reads)
        out = self.run_case(live, stopped=st(1200))
        self.assertEqual(out["move"]["decision"], "done")
        self.assertEqual(out["restore"]["readback"], 4000)
        self.assertNotIn("enable", out)
        self.assertEqual(out["check_move"]["delta"], 200)
        self.assertTrue(tun.t12_verdict(out)[0])
        writes = [e for e in live.log if e[0] == "write"]
        self.assertEqual(writes, [("write", 2000), ("write", 4000)])
        self.assertNotIn(("stop fast",), live.log)

    def runaway(self, stop_ok):
        released = tun.RELEASED
        reads = [st(1000), st(1000), st(1000), st(1000),
                 st(1000), st(1100, tun.RUNNING, speed=30), st(1450, tun.RUNNING, speed=30),
                 st(1500), st(1500, released),                         # end, after the release
                 st(1500, released), st(1500, released),               # restore before/after
                 st(1500), st(1700)]
        live = FakeLive(reads)
        live.console.stop_ok = stop_ok
        out = self.run_case(live, stopped=st(1500, released))
        self.assertEqual(out["move"]["decision"], "runaway-position")
        self.assertLess(live.log.index(("wait", "stop")), live.log.index(("wait", "move-relative")))
        passed, reason = tun.t12_verdict(out)
        self.assertFalse(passed)
        self.assertIn("outcome runaway", reason)
        return live, [e[0] for e in live.log]

    def test_runaway_stops_releases_then_restores_before_enable(self):
        live, names = self.runaway(stop_ok=True)
        order = [live.log.index(("wait", "stop")), names.index("release"), names.index("motor-release"),
                 live.log.index(("write", 4000)), names.index("stopped"), names.index("enable"), names.index("relative")]
        self.assertEqual(order, sorted(order), live.log)
        self.assertNotIn("release-after-stop", names)

    def test_failed_runaway_stop_uses_the_release_after_it(self):
        # T12, 5 December 2026: stop fast ended observation_limit on a hunting
        # loop and plain motor-release was refused axis_conflict.
        live, names = self.runaway(stop_ok=False)
        self.assertIn(("release-after-stop", 77, True, True), live.log)
        self.assertNotIn("motor-release", names)
        order = [live.log.index(("wait", "stop")), names.index("release-after-stop"), names.index("stop fast"),
                 names.index("release"), live.log.index(("write", 4000)), names.index("enable")]
        self.assertEqual(order, sorted(order), live.log)

    def test_alarm_after_the_write_clears_and_skips_the_move(self):
        released = tun.RELEASED
        reads = [st(1000), st(1000), st(1000, alarm=5), st(1000, alarm=5),
                 st(1000, released, alarm=5), st(1000, released, alarm=5),  # two clear witnesses
                 st(1000, released),                                        # after the clear
                 st(1000, released), st(1000, released),                                  # restore before/after
                 st(1000), st(1200)]
        live = FakeLive(reads)
        out = self.run_case(live, stopped=st(1000, released))
        self.assertEqual(out["settle_decision"], "alarm")
        self.assertNotIn("move", out)
        names = [e[0] for e in live.log]
        self.assertNotIn("begin", names)
        self.assertLess(names.index("alarm-clear"), live.log.index(("write", 4000)))
        self.assertEqual(names.count("alarm-clear"), 1)
        self.assertTrue(tun.t12_verdict(out)[0])

    def test_restore_failure_raises_after_recording(self):
        live = FakeLive([st(1000)] * 4 + [st(1000), st(1100, tun.RUNNING), st(1200), st(1200)] + [st(1200)] * 2)

        def failing(_, key, value):
            live.log.append(("write", value))
            if value == 4000:
                raise tun.probe.BenchError("readback 2000")
            return value
        with self.assertRaises(tun.probe.BenchError):
            self.run_case(live, stopped=st(1200), write=failing)
        self.assertEqual([e for e in live.log if e[0] == "write"], [("write", 2000), ("write", 4000)])
        self.assertNotIn("relative", [e[0] for e in live.log])
        self.assertNotIn("enable", [e[0] for e in live.log])


if __name__ == "__main__":
    unittest.main()
