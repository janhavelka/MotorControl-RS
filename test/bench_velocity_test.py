"""Wired bench 14 velocity harness: the plan checker, slopes, the ramp fit, the
creep detector, the dead-man lapse hook, the PV selection row and verdicts (no port)."""
import sys
import unittest
from contextlib import ExitStack, redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import bench_records as records  # noqa: E402
import bench_scenarios as scenarios  # noqa: E402
import bench_velocity as vel  # noqa: E402
from bench_records_test import BASELINE, START_RELATION, SpeedBench  # noqa: E402


def sample(t_s, position, motion=1, speed=0, alarm=0):
    """A read-state sample with its feedback read window around t_s."""
    words = [(position >> 16) & 0xFFFF, position & 0xFFFF]
    us = int(t_s * 1e6)
    return {"motion": motion, "alarm": alarm, "speed": speed & 0xFFFF, "position_words": words, "inputs": 0,
            "windows": {"feedback": [us - 2000, us + 2000], "motion": [us - 6000, us - 4000], "outputs": [us - 4000, us - 2000]}}


def timed_terminal(rpm, a, d):
    return dict(ok=True, outcome="observed", uncertain=False, staging_words=[rpm & 0xFFFF, a, d],
                staging_applied=True, setup_execution="acknowledged", execution="acknowledged", completion="observed",
                stop_execution="acknowledged", stop_outcome="observed", stop_completion="observed", needs_stop=False)


class PlanCheckerTest(unittest.TestCase):
    def test_bad_cell_controls_refuse_during_planning(self):
        base = ["--scenario", "velocity-jog-pv", "--firmware", __file__, "--plan-only",
                "--address", "2", "--image-level", "21", "--cases"]
        for options in (["C4", "--c4-rpm", "2999"], ["C1", "--c1-rows", "100:1", "100:1"],
                        ["C1", "--c1-rows", "200:1"], ["C1", "--c1-rows", "500:0"]):
            with self.subTest(options=options), redirect_stderr(StringIO()), self.assertRaises(SystemExit):
                scenarios.arguments(base + options)

    def test_one_terminal_two_purposes_refuses(self):
        self.assertIsNone(vel.plan_problem([("x0", "jog+"), ("x3", "deadman")]))
        self.assertIn("two purposes", vel.plan_problem([("x3", "jog-"), ("x3", "deadman")]))
        self.assertIn("unknown terminal", vel.plan_problem([("x4", "jog+")]))

    def test_every_case_plan_is_consistent(self):
        for cid, case in vel.CASES.items():
            self.assertIsNone(vel.plan_problem(case["uses"] + vel.layout_uses(case["layout"])), cid)

    def test_j2_and_j4_have_no_deadman(self):
        for cid in ("J2", "J4"):
            self.assertNotIn(("x3", "deadman"), vel.CASES[cid]["uses"])
        self.assertIsNotNone(vel.plan_problem(vel.CASES["J2"]["uses"] + [("x3", "deadman")]))

    def test_layout_functions(self):
        self.assertEqual(vel.LAYOUTS["pv2-deadman"]["x3"], ("deadman", 5, 1))
        self.assertEqual([vel.LAYOUTS["pin3"][t][1] for t in ("x0", "x1", "x2", "x3")], [13, 14, 15, 16])


class StartSpeedTest(unittest.TestCase):
    def setUp(self):
        self.bench = SpeedBench()
        args = mock.Mock(address=1, image_level=14, cases=["V1"], v1_restore_relation=START_RELATION)
        self.live = vel.Live(self.bench, mock.Mock(), BASELINE, args, 5)
        self.plan = vel.plan(args, BASELINE, self.live.facts)[1]
        self.assertTrue(self.plan["admissible"], self.plan["refused"])
        self.plan["steps"] = [s for s in self.plan["steps"] if s["key"].startswith("profile.start-speed")]

    def trials(self, *, abort=False, fail=None):
        words = [[speed, ramp, ramp] for _ in range(2) for ramp in (100, 300, 500) for speed in (30, 60)]
        if fail == "ramp":
            words[0][1] += 1
        setting = lambda _, speed, a, d: {"ok": fail != "setter", "readback": [speed, a, d]}
        def velocity(_, rpm, duration):
            ramp = words_for_run.pop(0)
            terminal = timed_terminal(rpm, ramp, 99 if fail == "effective" else ramp)
            terminal["uncertain"] = fail == "terminal"
            sign = 1 if rpm > 0 else -1
            samples = [sample(1 + i / 20, sign * round(1000 * (i / 20 - ramp / 2000))) for i in range(11, 20)]
            return {"samples": samples, "terminal": terminal, "start_us": 1_000_000, "stop_due_us": 2_000_000,
                    "rpm": rpm}

        words_for_run = [entry[1] for entry in words]
        with mock.patch.object(vel, "jog_set", side_effect=setting), mock.patch.object(vel, "qualify_velocity", side_effect=words), \
                mock.patch.object(vel, "velocity_run", side_effect=records.BenchError("abort") if abort else velocity), \
                mock.patch.object(vel, "settle", return_value={"moving": False}):
            return vel.case_v1(self.live)

    def test_no_default_start_speed_facts_or_temporary_relation(self):
        for facts in vel.facts().values():
            self.assertNotIn("start_speed_min_rpm", facts)
            self.assertNotIn("start_speed_relation", facts)
        self.assertNotIn("start_speed_relation", self.live.facts["2"])
        out = self.trials()
        self.assertEqual(len(out["trials"]), 12)
        run = mock.Mock()
        vel.case_verdicts(run, "V1", {"cases": {"V1": out}}, None)
        self.assertEqual(run.verdict.call_args.args[2], "PASS")
        out["trials"][-1]["terminal"]["stop_execution"] = "unknown"
        vel.case_verdicts(run, "V1", {"cases": {"V1": out}}, None)
        self.assertEqual(run.verdict.call_args.args[2], "FAIL")
        self.assertEqual(self.bench.speed_calls(), [("motion-profile-start-speed", ("0",)),
                                                   ("motion-profile-start-speed", ("30",))])
        results = records.restore(self.bench, vel.v1_cleanup(self.live, self.plan))
        self.assertTrue(all(entry["restored"] for entry in results), results)
        self.assertEqual(self.bench.speed_calls()[-1], ("motion-profile-start-speed-relation", ("30", "47")))

    def test_no_trial_write_after_stale_config_or_mismatched_word(self):
        for word, subdivision in ((31, 1000), (30, 2000)):
            self.live = vel.Live(self.bench, mock.Mock(), BASELINE, self.live.args, 5)
            self.bench.settings[1]["motion-profile"][0] = word
            self.bench.settings[1]["config"]["subdivision"] = subdivision
            with self.assertRaises(records.BenchError):
                self.trials()
            records.restore(self.bench, vel.v1_cleanup(self.live, self.plan))
            self.assertEqual(self.bench.speed_calls(), [])

    def test_abort_after_confirmed_zero_leaves_one_checked_inverse_to_cleanup(self):
        with self.assertRaisesRegex(records.BenchError, "abort"):
            self.trials(abort=True)
        self.assertEqual(len(self.bench.speed_calls()), 1)
        results = records.restore(self.bench, vel.v1_cleanup(self.live, self.plan))
        self.assertTrue(all(entry["restored"] for entry in results), results)
        self.assertEqual([tokens for _, tokens in self.bench.speed_calls()], [("0",), ("30",), ("30", "47")])

    def test_uncertain_inverse_is_never_repeated_or_qualified(self):
        original = self.bench._command

        def lose_inverse(name, address, host, driver, kwargs):
            if name == "motion-profile-start-speed" and host == ("30",):
                return {"ok": False, "uncertain": True}
            return original(name, address, host, driver, kwargs)

        self.bench._command = lose_inverse
        with self.assertRaisesRegex(records.BenchError, "uncertain"):
            self.trials()
        results = records.restore(self.bench, vel.v1_cleanup(self.live, self.plan))
        self.assertTrue(results[0]["uncertain"])
        self.assertEqual([tokens for _, tokens in self.bench.speed_calls()], [("0",), ("30",)])

    def test_matching_readback_cannot_resolve_lost_ack_for_either_trial_write(self):
        for word in (0, 30):
            for raises in (False, True):
                with self.subTest(word=word, raises=raises):
                    self.bench = SpeedBench()
                    self.live = vel.Live(self.bench, mock.Mock(), BASELINE, self.live.args, 5)
                    original = self.bench._command

                    def lose_ack(name, address, host, driver, kwargs):
                        reply = original(name, address, host, driver, kwargs)
                        if name == "motion-profile-start-speed" and host == (str(word),):
                            if raises:
                                raise records.BenchError("lost reply")
                            return {"ok": False, "uncertain": True}
                        return reply

                    self.bench._command = lose_ack
                    with self.assertRaises(records.BenchError):
                        self.trials()
                    results = records.restore(self.bench, vel.v1_cleanup(self.live, self.plan))
                    self.assertTrue(results[0]["uncertain"])
                    self.assertFalse(results[0]["restored"])
                    self.assertEqual(results[0]["ending"], word)
                    calls = [tokens for _, tokens in self.bench.speed_calls()]
                    self.assertEqual(calls, [("0",), ("30",)] if word else [("0",)])

    def test_prepared_stop_cannot_be_replayed_or_followed_by_layout_writes(self):
        self.bench.fail_stop = 1
        for function in (vel.prepared_stop, vel.prepared_stop, vel.restore_layout):
            with self.assertRaisesRegex(records.BenchError, "unconfirmed"):
                function(self.live)
        self.assertEqual([name for name, _ in self.bench.calls], ["stop"])

    def test_refused_setter_stale_ramp_or_uncertain_terminal_ends_trials(self):
        for fail in ("setter", "ramp", "terminal", "effective"):
            with self.subTest(fail=fail):
                self.bench = SpeedBench()
                self.live = vel.Live(self.bench, mock.Mock(), BASELINE, self.live.args, 5)
                with self.assertRaisesRegex(records.BenchError, "V1"):
                    self.trials(fail=fail)
                self.assertEqual(self.bench.speed_calls(), [("motion-profile-start-speed", ("0",))])


class SlopeTest(unittest.TestCase):
    def test_rate_and_slope(self):
        self.assertEqual(vel.rate(60), 1000)
        self.assertEqual(vel.rate(-500, 6000), 50000)
        samples = [sample(1 + 0.05 * i, 1000 + 50 * i) for i in range(20)]
        self.assertAlmostEqual(vel.steady_slope(samples, 0, 10), 1000, places=3)
        self.assertIsNone(vel.steady_slope(samples[:1], 0, 10))

    def test_slope_verdict(self):
        self.assertEqual(vel.slope_verdict(1040, 60, 1000, 0.05)[0], "PASS")
        self.assertEqual(vel.slope_verdict(1100, 60, 1000, 0.05)[0], "FAIL")
        self.assertEqual(vel.slope_verdict(-1000, -60, 1000, 0.05)[0], "PASS")
        self.assertEqual(vel.slope_verdict(1000, -60, 1000, 0.05)[0], "FAIL")  # Wrong direction.
        self.assertEqual(vel.slope_verdict(None, 60, 1000, 0.05)[0], "indeterminate")

    def test_negative_positions_decode(self):
        samples = [sample(0.05 * i, -100 - 50 * i) for i in range(10)]
        self.assertAlmostEqual(vel.steady_slope(samples, -1, 10), -1000, places=3)


class RampFitTest(unittest.TestCase):
    def test_recovers_a_ramp(self):
        v, ramp, t0 = 1000.0, 0.3, 0.1
        pts = []
        for i in range(60):
            t = i * 0.02
            dt = t - t0
            p = 0 if dt <= 0 else v * dt * dt / (2 * ramp) if dt < ramp else v * ramp / 2 + v * (dt - ramp)
            pts.append((t, round(p)))
        fit = vel.ramp_fit(pts, v, 0.0, 0.0, 0.2)
        self.assertAlmostEqual(fit["ramp_s"], 0.3, delta=0.02)
        self.assertAlmostEqual(fit["t0"], 0.1, delta=0.01)
        self.assertIsNone(vel.ramp_fit(pts[:3], v))


class CreepTest(unittest.TestCase):
    def test_creep_and_standstill(self):
        still = [sample(0.05 * i, 500, motion=1, speed=3) for i in range(6)]
        self.assertFalse(vel.creeping(still))
        moving = [sample(0.05 * i, 500 + 3 * i) for i in range(6)]
        self.assertTrue(vel.creeping(moving))
        running = [sample(0.05 * i, 500, motion=1 | 4) for i in range(3)]
        self.assertTrue(vel.creeping(running))
        self.assertTrue(vel.creeping([sample(0, 500, speed=-20)]))  # Signed speed word.


class DeadmanTest(unittest.TestCase):
    def test_lapse_hook_renews_then_shortens_once(self):
        calls = []

        class Live:
            deadman_on_us = 123

        live = Live()
        original = vel.deadman_renew
        vel.deadman_renew = lambda live_, hold_ms=vel.DEADMAN_HOLD_MS: calls.append(hold_ms)
        try:
            hook, trial = vel.deadman_lapse_at(1.0), {}
            hook(live, 0.1, trial)
            hook(live, 0.6, trial)
            self.assertEqual(calls, [vel.DEADMAN_HOLD_MS, 400])
            self.assertIsNone(live.deadman_on_us)
            self.assertEqual(trial["lapse"]["lapse_at_s"], 1.0)
            hook(live, 0.9, trial)
            self.assertEqual(len(calls), 2)  # Never renewed after the lapse was set.
        finally:
            vel.deadman_renew = original


class VerdictTest(unittest.TestCase):
    def test_jog_verdict(self):
        good = {"result": {"outcome": "attributed", "position_change": 900, "completion": "velocity_stopped"}, "settle": {}}
        self.assertEqual(vel.jog_verdict(good, 1)[0], "PASS")
        self.assertEqual(vel.jog_verdict(good, -1)[0], "FAIL")
        self.assertEqual(vel.jog_verdict({"refused": "arm refused"}, 1)[0], "FAIL")
        moving = dict(good, settle={"moving": True})
        self.assertEqual(vel.jog_verdict(moving, 1)[0], "FAIL")
        incomplete = dict(good, result=dict(good["result"], completion="not_observed"))
        self.assertEqual(vel.jog_verdict(incomplete, 1)[0], "FAIL")

    def test_refused_jog_setup_does_not_arm_the_previous_speed(self):
        live = mock.Mock()
        with mock.patch.object(vel, "set_layout"), mock.patch.object(vel, "restore_layout"), \
                mock.patch.object(vel, "jog_set", return_value={"admitted": False}), \
                mock.patch.object(vel, "install_motion_facts"), mock.patch.object(vel, "velocity_snapshot"), \
                mock.patch.object(vel, "arm_trial") as arm:
            with self.assertRaises(records.BenchError):
                vel.case_jog(live, "J3n")
            arm.assert_not_called()

    def test_failed_third_stop_cannot_qualify_the_speed_for_c4(self):
        terminal = timed_terminal(120, 100, 100)
        runs = [{"terminal": terminal}, {"terminal": terminal}, {"terminal": {"ok": False}}]
        with mock.patch.object(vel, "jog_set", return_value={"ok": True, "readback": [30, 100, 100]}), \
                mock.patch.object(vel, "cell_trial", side_effect=runs), \
                mock.patch.object(vel, "run_slope", return_value=("PASS", "in range")):
            result = vel.case_c1(mock.Mock(), {}, [(100, 1)])
        self.assertIsNone(vel.highest_passing(result))

    def test_deadman_before_width(self):
        on = 10_000_000
        trial = {"on_us": on, "width_ms": 3000, "source": {"off_us": on + 3_000_000},
                 "result": {"completion": "velocity_stopped"},
                 "timeline": [{"change": 100, "reply_us": on + 400_000}, {"change": 700, "reply_us": on + 1_600_000},
                              {"change": 700, "reply_us": on + 2_000_000}]}
        self.assertTrue(vel.deadman_before_width(trial))
        late = dict(trial, timeline=[{"change": 2900, "reply_us": on + 3_100_000}])
        self.assertFalse(vel.deadman_before_width(late))

    def test_cell_tokens_and_highest(self):
        self.assertEqual(vel.cell_tokens(-120, 100, 100, 1000, 2000), ("qualify", "-120", "100", "100", "1000", "2000", "normal"))
        c1 = {"rows": [{"ramp": 100, "sign": 1, "cells": [{"rpm": 120, "verdict": "PASS"}, {"rpm": 300, "verdict": "FAIL"}]},
                       {"ramp": 500, "sign": 1, "cells": [{"rpm": 600, "verdict": "PASS"}]}]}
        self.assertEqual(vel.highest_passing(c1), 120)

    def test_pv4_verdict(self):
        def run(rpm, slope=None, **result):
            r = {"outcome": "attributed", "completion": "velocity_stopped",
                 "position_change": 800 if rpm > 0 else -800, "stop_input_observed": False}
            r.update(result)
            return {"rpm": rpm, "record": 2, "slope": vel.rate(rpm) * (1 if rpm > 0 else -1) if slope is None else slope,
                    "result": r, "settle": {}}
        self.assertEqual(vel.pv4_verdict([run(-30), run(30)])[0], "PASS")
        self.assertEqual(vel.pv4_verdict([run(-30, slope=-0.97 * vel.rate(30)), run(30)])[0], "PASS")
        for bad in ([run(-30, slope=vel.rate(30)), run(30)],            # The negative record ran forward.
                    [run(-30, position_change=800), run(30)],
                    [run(-30, slope=-0.9 * vel.rate(30)), run(30)],
                    [run(-30, stop_input_observed=True), run(30)],
                    [run(-30, outcome="indeterminate"), run(30)],
                    [dict(run(-30), settle={"moving": True}), run(30)],
                    [{"rpm": -30, "refused": "arm record_sign_unqualified"}, run(30)],
                    [run(-30)]):
            self.assertEqual(vel.pv4_verdict(bad)[0], "FAIL", bad)
        self.assertEqual(vel.PV4_SPEEDS, (-30, 30))
        self.assertEqual(-30 & 0xFFFF, 0xFFE2)

    def test_c5_ramp_words(self):
        # Phase C naming keeps C5 on drive 2; every row stays inside the JOG setter's 0..2000 words,
        # and each run lasts its acceleration plus one second at constant speed.
        self.assertTrue("C5".startswith("C"))
        self.assertEqual(vel.CASES["C5"]["kind"], "ramp-words")
        for acceleration, deceleration in vel.C5_RAMPS:
            self.assertTrue(0 <= acceleration <= 2000 and 0 <= deceleration <= 2000)
            self.assertEqual(vel.c5_duration(acceleration), acceleration + 1000)
            self.assertLessEqual(vel.c5_duration(acceleration), 12000)
        self.assertIn((100, 1000), vel.C5_RAMPS)
        self.assertIn((1000, 100), vel.C5_RAMPS)

    def test_pv3n_direction(self):
        self.assertEqual(vel.CASES["PV3n"]["rpm"], -30)
        self.assertEqual(vel.CASES["PV3n"]["kind"], vel.CASES["R6"]["kind"])
        on = 10_000_000

        def detail(change):
            return {"cases": {"PV3n": {"trials": [{
                "on_us": on, "stop_sent": {"at_s": 2.0}, "settle": {"moving": False},
                "result": {"outcome": "attributed", "completion": "velocity_stopped", "position_change": change},
                "timeline": [{"change": change, "reply_us": on + 700_000}]}]}}}

        class Run:
            def __init__(self):
                self.verdicts = []

            def verdict(self, cid, level, verdict, note, evidence):
                self.verdicts.append(verdict)
        for change, want in ((-300, "PASS"), (300, "FAIL")):
            run = Run()
            vel.case_verdicts(run, "PV3n", detail(change), None)
            self.assertEqual(run.verdicts, [want], change)
        missing = detail(-300)
        missing["cases"]["PV3n"]["trials"][0]["settle"] = {}
        run = Run()
        vel.case_verdicts(run, "PV3n", missing, None)
        self.assertEqual(run.verdicts, ["FAIL"])

    def test_abort_rules(self):
        self.assertIn("alarm", vel.abort_problem({"alarm": 5}))
        self.assertIn("slope", vel.abort_problem({"verdict": ("FAIL", "slope 10 /s")}))
        self.assertIn("moving", vel.abort_problem({"after": {"moving": True}}))
        self.assertIsNone(vel.abort_problem({"verdict": ("PASS", ""), "terminal": timed_terminal(120, 100, 100),
                                              "after": {"moving": False}}))
        self.assertIn("late", vel.abort_problem({"late_positions": 1}))
        late = {"start_us": 1_000_000, "stop_due_us": 11_000_000, "samples": [sample(11.1, 0), sample(11.2, 500)]}
        verdict = vel.run_slope(late, 300, 1000, 100, .1)
        self.assertEqual(verdict[0], "indeterminate")
        self.assertIsNotNone(vel.abort_problem({"terminal": timed_terminal(300, 100, 100), "verdict": verdict}))


class SimulatedCasesTest(unittest.TestCase):
    """Run the case recipes and graders with scripted measurement and write boundaries."""

    def test_unknown_timed_stop_blocks_outer_replay_and_inverse(self):
        bench = SpeedBench()
        args = mock.Mock(address=1, v1_restore_relation=None)
        run = mock.Mock()
        live = vel.Live(bench, run, BASELINE, args, 5)
        live.velocity_binding = (1, 1, 1)
        terminal = dict(timed_terminal(30, 100, 100), ok=False, stop_execution="unknown", needs_stop=True,
                        stop_outcome="transport_error", stop_completion="not_observed", uncertain=True)
        bench.begin = mock.Mock(return_value=mock.Mock(accepted=True, terminal=terminal, operation_id=35))
        bench.wait = mock.Mock(return_value=terminal)
        with mock.patch.object(vel, "headroom"):
            with self.assertRaisesRegex(records.BenchError, "timed stop"):
                vel.velocity_run(live, 30, 1000)
        with self.assertRaisesRegex(records.BenchError, "unconfirmed stop"):
            scenarios._stop_restore(bench, live, run, {}, 5, owner=1, velocity_layout=True)
        self.assertEqual(live.snapshots["unconfirmed_velocity"]["terminal"]["stop_execution"], "unknown")
        self.assertFalse(any(name in ("stop", "io", "useaddr") for name, _ in bench.calls))
        self.assertTrue(run.hold_selection)

    def test_jog_and_restore_use_distinct_checked_reads_on_one_binding(self):
        for fault in (None, "prior", "readback", "serial", "lost", "restore"):
            with self.subTest(fault=fault):
                self.exercise_jog(fault)

    def exercise_jog(self, fault):
        args = scenarios.arguments(["--scenario", "velocity-jog-pv", "--firmware", __file__, "--plan-only",
                                    "--address", "1", "--image-level", "21", "--cases", "R3"])
        run = scenarios._Run(scenarios.folder_plan(args, BASELINE), mock.Mock())
        bench = SpeedBench()
        original = bench._command
        reads = []
        words = [120, 100, 100]

        def command(name, address, host, driver, kwargs):
            if name == "velocity-limits":
                return {"ok": True}
            if name in ("velocity-jog", "velocity-restore"):
                if name == "velocity-jog":
                    if fault == "lost":
                        raise records.BenchError("lost setter reply")
                    if host[1] == "120":
                        return {"ok": False, "result": "invalid", "reason": "outside_velocity_limits"}
                    source = reads[-1] if fault != "prior" else reads[0]
                    words[:] = [int(w) for w in host[1:]]
                else:
                    source = int(host[0])
                    self.assertEqual(source, reads[0])
                    words[:] = [120, 100, 100]
                return dict(ok=True, session_ok=True, pending=False, unsettled=False,
                            address=1, target_generation=1, serial_generation=2 if fault == "serial" else 1,
                            operation_id=bench._next(), snapshot_id=source + int(fault == "restore" and name == "velocity-restore"),
                            execution="acknowledged", words=list(words), readback_known=True,
                            readback=[60, 100, 99] if fault == "readback" else list(words))
            reply = original(name, address, host, driver, kwargs)
            if name in ("velocity-read", "read-config", "read-state"):
                reply.update(address=address, target=address, generation=1, host_serial={"known": True, "generation": 1})
            if name == "velocity-read":
                reads.append(reply["operation_id"])
                reply["velocity_parameters"].update(raw_speed=words[0], raw_acceleration_time=words[1],
                                                     raw_deceleration_time=words[2])
            return reply

        bench._command = command
        scenarios._velocity(bench, args, {}, run, BASELINE)
        names = [name for name, _ in bench.calls]
        self.assertNotIn("velocity", names)
        self.assertNotIn("arm-trigger", names)
        self.assertEqual(names.count("velocity-restore"), int(fault in (None, "restore")), run.deviations)
        self.assertEqual(names.count("velocity-jog"), 2 if fault in (None, "restore") else 1)
        self.assertEqual(run.hold_selection, fault is not None, run.deviations)
        if not fault:
            self.assertEqual(run.cases["R3"]["verdicts"], {"read back": "PASS"})
            self.assertEqual(words, [120, 100, 100])
            self.assertTrue(all(f["restored"] and not f["uncertain"] for f in run.fields.values()))

    def test_arm_must_match_the_checked_input_and_g2_never_triggers(self):
        for fault in (None, "wrong drive", "sign", "old read", "ramp", "G2", "trigger"):
            with self.subTest(fault=fault):
                live = vel.Live(SpeedBench(), mock.Mock(), BASELINE, mock.Mock(address=1, v1_restore_relation=None), 5)
                live.input_read = {"operation_id": 7, "words": [30, 100, 100]}
                member = dict(address=2 if fault == "wrong drive" else 1, record=2, function=13, stored_rpm=30,
                              expected_direction=-1 if fault == "sign" else 1, record_operation_id=8 if fault == "old read" else 7,
                              staged_words=[30, 100, 101 if fault == "ramp" else 100, 0, 0])
                session = {"operation_id": 42, "members": [member], "phase": "done", "isolation": {"admitted": True}}
                calls = []

                def call(name, **kwargs):
                    calls.append(name)
                    if name in ("arm-pv", "arm-inspect"):
                        return {"ok": True, "session": session}
                    if name == "arm-trigger" and fault == "trigger":
                        return {"ok": False, "reason": "source fault"}
                    return {"ok": True, "execution": "acknowledged", "outcome": "observed"}

                live.call = call
                with mock.patch.object(vel, "headroom"), mock.patch.object(vel, "settle", return_value={"moving": False}):
                    if fault:
                        with self.assertRaises(records.BenchError):
                            vel.arm_trial(live, ("pv", "x0", "2", "pin3"), "mosfet1", 50, rpm=30, refusal_only=fault == "G2")
                    else:
                        vel.arm_trial(live, ("pv", "x0", "2", "pin3"), "mosfet1", 50, rpm=30)
                self.assertEqual(calls.count("arm-trigger"), int(fault in (None, "trigger")))
                if fault == "trigger":
                    self.assertEqual(calls.count("stop"), 1)
                self.assertIn("release", calls)

    def test_selectors_plans_and_grades(self):
        separate = {"V1", "PV6"}
        cases = list(vel.CASES)
        for cid in cases:
            with self.subTest(case=cid):
                address = 2 if cid.startswith("C") else 1
                args = scenarios.arguments(["--scenario", "velocity-jog-pv", "--firmware", __file__,
                                            "--plan-only", "--address", str(address), "--image-level", "21",
                                            "--c4-rpm", "3000", "--cases", cid])
                if cid == "V1":
                    args.v1_restore_relation = START_RELATION
                scenario = scenarios.folder_plan(args, BASELINE)
                self.assertTrue(scenario["restoration_plan"]["admissible"], scenario["restoration_plan"]["refused"])
                self.assertEqual([c["id"] for c in scenario["cases"]], [cid])
                if cid in ("PV3n", "PV4"):
                    self.assertEqual([(w["index"], w["candidate"]) for w in scenario["write_list"]
                                      if w["key"] == "records.speed.speed"], [(2, 0xFFE2)])
                if cid == "PV6":
                    self.assertFalse(any("velocity read" in line for line in scenario["commands"]))
                    self.assertIn("once per address", scenario["prepared_stop"][0])
                run = scenarios._Run(scenario, mock.Mock())
                if vel.CASES[cid]["kind"] == "not-run":
                    bench = mock.Mock()
                    scenarios._velocity(bench, args, {}, run, BASELINE)
                    self.assertFalse(scenario["write_list"])
                    self.assertEqual(len(scenario["commands"]), 1)
                    self.assertIn("excluded", scenario["commands"][0])
                    self.assertEqual(run.cases[cid]["verdicts"], {"drive-reported": "NOT RUN"})
                    self.assertFalse(bench.mock_calls)
                    args.plan_only = False
                    with redirect_stdout(StringIO()), self.assertRaisesRegex(records.BenchError, "before opening the port"):
                        scenarios.run_folder(args, port_opener=bench.open, check_board=bench.check_board)
                    self.assertFalse(bench.mock_calls)
                elif cid not in separate:
                    self.exercise(args, run, cid)

    def exercise(self, args, run, cid):
        bench = SpeedBench()
        live = vel.Live(bench, run, BASELINE, args, 5)
        state = {"jog": 30, "pv": {}, "layout": "baseline"}

        def layout(_, name):
            state["layout"] = name

        def restore(_):
            state["layout"] = "baseline"

        def jog(_, rpm, acceleration=100, deceleration=100):
            if abs(rpm) > 60:
                return {"admitted": False, "reason": "outside_velocity_limits"}
            state["jog"] = rpm
            return {"ok": True, "readback": [rpm & 0xFFFF, acceleration, deceleration]}

        def serial_run(_, rpm, duration, *, cell=None, **kwargs):
            a, d, subdiv = cell or (100, 100, 1000)
            samples = [sample(1 + i * .05, int(i * .05 * rpm * subdiv / 60)) for i in range(1, duration // 50)]
            terminal = timed_terminal(rpm, a, d)
            if cid == "R4":
                terminal.update(ok=False, detail=vel.STOP_INPUT_DETAIL)
                samples = [sample(1.1, 50, motion=4, speed=30), sample(1.5, 200), sample(1.6, 200)]
            return {"samples": samples, "terminal": terminal, "operation_id": 41, "start_us": 1_000_000,
                    "stop_due_us": 1_000_000 + duration * 1000}

        def arm(_, tokens, output, width, **kwargs):
            if cid == "G2" and tokens[-1] == "pin3":
                return {"refused": "pv_edge_needs_deadman"}
            if tokens[0] == "pv":
                rpm = vel.signed16(state["pv"][int(tokens[2])])
            else:
                function = vel.LAYOUTS[state["layout"]][tokens[1]][1]
                rpm = abs(state["jog"]) if function == 9 else -abs(state["jog"]) if function == 10 else state["jog"]
            on = 10_000_000
            off = on + width * 1000
            speed = rpm * 1000 / 60
            timeline = [{"request_us": on + i * 100_000, "reply_us": on + i * 100_000,
                         "change": round(speed * i / 10)} for i in range(1, 9)]
            result = {"outcome": "stopped" if cid == "PV3" else "attributed", "completion": "velocity_stopped",
                      "position_change": timeline[-1]["change"], "stopped_after_stop": cid == "PV3"}
            trial = {"result": result, "on_us": on, "source": {"off_us": off}, "timeline": timeline,
                     "width_ms": width, "settle": {"moving": False}, "finish": {"release": True}}
            if kwargs.get("stop_at_s"):
                trial["stop_sent"] = {"at_s": kwargs["stop_at_s"], "reply": {
                    "ok": True, "execution": "acknowledged", "outcome": "observed"}}
            return trial

        def call(name, **kwargs):
            if name == "bench":
                return {"ok": True, "outputs": list(bench.outputs.values())}
            if name == "velocity-limits" and kwargs.get("host_args") == ("raise",):
                return {"ok": False, "reason": "no_promoted_cells"}
            if name == "velocity-limits":
                return {"ok": True, "consumed_operation_id": 41, "cell_armed": False}
            return {"ok": True, "operation_id": 42}

        refusal = {"accepted": False, "refused": {"reason": "outside_velocity_limits"}}
        with ExitStack() as stack:
            for name, substitute in {
                "jog_set": jog, "set_layout": layout, "restore_layout": restore, "velocity_run": serial_run,
                "arm_trial": arm, "set_pv_record": lambda _, n, speed: state["pv"].update({n: speed}),
                "settle": lambda *a: {"moving": False, "samples": [sample(t, 12) for t in (0, .6, .7)]},
                "alarm_check": lambda _: {"alarm": 0},
                "refused_request": lambda *a: refusal, "read_interruption": lambda _: 0
            }.items():
                stack.enter_context(mock.patch.object(vel, name, side_effect=substitute))
            stack.enter_context(mock.patch.object(vel, "velocity_snapshot", side_effect=lambda *a, **k: [state["jog"], 100, 100]))
            for name in ("write_field", "qualify_velocity", "deadman_on", "deadman_renew",
                         "select_pins", "pv_reads", "install_motion_facts"):
                stack.enter_context(mock.patch.object(vel, name))
            stack.enter_context(mock.patch.object(live, "call", side_effect=call))
            detail = vel.run_cases(live, args, [cid])
        vel.case_verdicts(run, cid, detail, None)
        self.assertEqual(run.cases[cid]["verdicts"], {level: "PASS" for level in vel.CASES[cid]["levels"]})
        self.assertEqual(state["layout"], "baseline")
        if cid == "R2":
            detail["cases"][cid]["limits_after"]["consumed_operation_id"] += 1
            vel.case_verdicts(run, cid, detail, None)
            self.assertEqual(run.cases[cid]["verdicts"]["drive-reported"], "FAIL")
        if cid == "PV3":
            trials = detail["cases"][cid]["trials"]
            self.assertEqual(len(trials), 3)
            self.assertTrue(all(t["finish"]["release"] for t in trials[:2]))
            self.assertIn("not run", trials[2]["second_edge"])
            stop = trials[0].pop("stop_sent", None)
            vel.case_verdicts(run, cid, detail, None)
            self.assertEqual(run.cases[cid]["verdicts"], {"drive-reported": "FAIL"})
            trials[0]["stop_sent"] = stop
            trials[0]["result"].update(outcome="no_start", position_change=0)
            vel.case_verdicts(run, cid, detail, None)
            self.assertEqual(run.cases[cid]["verdicts"], {"drive-reported": "FAIL"})
        if cid in ("C2", "C4"):
            trials = detail["cases"][cid]["trials"]
            for evidence in ({"terminal": {"ok": False}}, {"terminal": {"ok": True, "stop_completion": "not_observed"}},
                             {"ramp_words_match": False}, {"verdict": ("indeterminate", "only late samples")}):
                original = trials[0].copy()
                trials[0].update(evidence)
                vel.case_verdicts(run, cid, detail, None)
                self.assertEqual(run.cases[cid]["verdicts"], {"drive-reported": "FAIL"})
                trials[0] = original


class SessionRebuildTest(unittest.TestCase):
    def test_trials_from_session(self):
        def state(op, t_s, position):
            us = int(t_s * 1e6)
            return {"event": "reply", "response": {
                "type": "read", "command": "read-state", "ok": True, "operation_id": op, "address": 2,
                "state_blocks": [{"block": 0, "raw_motion": 4, "raw_alarm": 0},
                                 {"block": 1, "raw_outputs": 0, "raw_inputs": 0},
                                 {"block": 2, "raw_speed": 120, "position_words": [0, position]}],
                "steps": [{"first": 6, "attempted_us": us, "latest_us": us + 1000},
                          {"first": 8, "attempted_us": us + 1000, "latest_us": us + 2000},
                          {"first": 10, "attempted_us": us + 2000, "latest_us": us + 3000}]}}
        entries = [state(1, 0.0, 0),
                   {"event": "reply", "response": {"type": "reply", "command": "velocity", "ok": True, "operation_id": 7}},
                   state(8, 0.5, 500), state(9, 1.0, 1500),
                   {"event": "reply", "response": {"type": "velocity", "operation_id": 7, "native_rpm": 120, "ok": True,
                                                   "staging_words": [120, 100, 100], "requested": {"duration_us": 2000000},
                                                   "trigger_evidence": {"latest_us": 100000}, "stop_due_us": 2100000,
                                                   "outcome": "observed"}}]
        trials = vel.trials_from_session(entries)
        self.assertEqual(len(trials), 1)
        t = trials[0]
        self.assertEqual((t["rpm"], t["ramp"], t["duration_ms"], t["outcome"]), (120, 100, 2000, "observed"))
        self.assertEqual([vel.stops.position(s) for s in t["samples"]], [500, 1500])


class PvSelectionRowTest(unittest.TestCase):
    """The interlock admits a PIN change of a named selection member whose trigger holds 13 (PV) with its output off."""
    def facts(self, trigger_function):
        return {"address": 1, "unknown": [], "ages_ms": {n: 10 for n in records.INTERLOCK_READS},
                "functions": [trigger_function, 14, 15, 16], "polarity": 0, "running": False, "raw_alarm": 0,
                "alarm_flag": False}

    def test_pv_trigger_admits_selection(self):
        named = {"address": 1, "output": "relay2", "terminal": "x1", "function": 14, "polarity": 0,
                 "effect": records.SELECT_EFFECT, "trigger_terminal": "x0", "trigger_off": True}
        self.assertEqual(records.decide_participant(self.facts(13), "relay2", named=named)["row"], "P")
        self.assertEqual(records.decide_participant(self.facts(12), "relay2", named=named)["row"], "P")
        self.assertEqual(records.decide_participant(self.facts(9), "relay2", named=named)["row"], "L4")
        off = dict(named, trigger_off=False)
        self.assertEqual(records.decide_participant(self.facts(13), "relay2", named=off)["row"], "L4")


class PvGroupTest(unittest.TestCase):
    """PV6 (wired bench 14 F5): the group PV run's plan, call sequence, per-member slopes and verdict."""
    ON, OFF = 10_000_000, 12_000_000

    def trial(self, **changes):
        speeds = vel.pv6_speeds()
        timeline = []
        for address, rpm in speeds.items():
            for k in range(8):  # Samples every 0.2 s from the ON, at the member's own rate.
                t_us = self.ON + 200_000 * k
                timeline.append({"address": address, "change": int(vel.rate(rpm) * 0.2 * k),
                                 "request_us": t_us - 1000, "reply_us": t_us + 1000})
        out = {"members": list(speeds), "speeds": speeds, "on_us": self.ON, "source": {"off_us": self.OFF},
               "timeline": timeline,
               "results": {a: {"outcome": "attributed", "effect": "velocity_run", "completion": "velocity_stopped",
                               "position_change": 900} for a in speeds},
               "cleanup": {"ready": True}}
        out["slopes"] = {a: vel.member_slope(out, a) for a in speeds}
        out.update(changes)
        return out

    def test_speeds_are_distinct_inside_the_input_limit(self):
        speeds = vel.pv6_speeds()
        self.assertEqual(sorted(speeds), sorted(vel.DRIVES))
        self.assertEqual(len(set(speeds.values())), len(speeds))
        self.assertTrue(all(0 < rpm <= vel.LEGACY_RPM for rpm in speeds.values()))

    def test_plan_writes_every_member_once(self):
        class Args:
            address, cases, image_level = 1, ["PV6"], 14
        saved = records.restoration_plan
        records.restoration_plan = lambda *a, **k: {}
        try:
            write_list = vel.plan(Args, {}, {})[0]
        finally:
            records.restoration_plan = saved
        keys = [(e["drive"], e["key"], e["index"]) for e in write_list]
        self.assertEqual(len(keys), len(set(keys)))
        for drive in vel.DRIVES:
            for terminal in records.TERMINALS:
                self.assertIn((drive, "io." + terminal, None), keys)
            self.assertIn((drive, "drive.interruption", None), keys)
            entry = [e for e in write_list if (e["drive"], e["key"], e["index"]) == (drive, "records.speed.speed", vel.PV6_RECORD)]
            self.assertEqual(len(entry), 1)
            self.assertEqual(entry[0]["candidate"], vel.pv6_speeds()[drive])
        self.assertEqual(len(keys), 18)

    def test_member_slopes_and_verdict(self):
        t = self.trial()
        for address, rpm in t["speeds"].items():
            self.assertAlmostEqual(t["slopes"][address], vel.rate(rpm), delta=1.0)
        self.assertEqual(vel.pv6_verdict(t)[0], "PASS")
        slow = {**t["slopes"], 2: t["slopes"][2] * 0.9}
        noisy = {**t["results"], 4: dict(t["results"][4], outcome="indeterminate")}
        backwards = {**t["results"], 1: dict(t["results"][1], position_change=-900)}
        for bad in (self.trial(slopes=slow), self.trial(results=noisy), self.trial(results=backwards),
                    self.trial(continued_motion=[4]), self.trial(refused="arm unavailable record_stale (drive 2)"),
                    self.trial(slopes={**t["slopes"], 1: None})):
            self.assertEqual(vel.pv6_verdict(bad)[0], "FAIL", bad)

    def test_case_verdicts_route(self):
        class Run:
            def __init__(self):
                self.verdicts = []

            def verdict(self, cid, level, verdict, note, evidence):
                self.verdicts.append((level, verdict))
        run = Run()
        vel.case_verdicts(run, "PV6", {"cases": {"PV6": {"trials": [self.trial()]}}}, None)
        self.assertEqual(run.verdicts, [("drive-reported", "PASS")])
        run = Run()
        vel.case_verdicts(run, "PV6", {"cases": {}}, "stopped")
        self.assertEqual(run.verdicts, [("drive-reported", "NOT RUN")])

    class Live:
        def __init__(self):
            self.calls, self.record, self.timeout, self.deadman_on_us, self.address = [], {}, 5, None, 1

        def call(self, name, **kw):
            self.calls.append((name, kw.get("host_args"), kw.get("driver_args"), kw.get("address")))
            if name == "arm-pv":
                return {"ok": True, "session": {"operation_id": 9, "members": [
                    {"address": a, "stored_rpm": rpm, "expected_direction": 1, "record": vel.PV6_RECORD,
                     "record_operation_id": a + 10, "record_words": [rpm, 0, 0, 0, 0]}
                    for a, rpm in vel.pv6_speeds().items()]}}
            if name == "driver":
                return {"ok": True, "address": kw["address"], "observation": {"raw": [0] * 6}}
            if name == "segment":
                return {"ok": True, "address": kw["address"], "segment_index": vel.PV6_RECORD,
                        "operation_id": kw["address"] + 10, "observation": {"raw": [vel.pv6_speeds()[kw["address"]], 0, 0]}}
            if name == "arm-inspect":
                return {"ok": True, "session": {"phase": "done", "isolation": {"admitted": True, "rows": []},
                                                "source": {"on_us": 1, "off_us": 2}, "members": []}}
            return {"ok": True, "result": "accepted"}

        def checked(self, name, **kw):
            return self.call(name, **kw)

        def read_state(self, address):
            self.calls.append(("read-state", None, None, address))
            return {}

    def run_trial(self, live):
        with mock.patch.object(vel, "headroom", lambda live: None), \
                mock.patch.object(vel, "select_pins", lambda live, record, count, members=None:
                                  live.calls.append(("pins", record, count, tuple(members)))):
            trial = {"record": vel.PV6_RECORD, "speeds": vel.pv6_speeds(),
                     "before": {address: {"words": [0, 0, 0]} for address in vel.DRIVES}}
            vel.pv_group_trial(live, trial)
            return trial

    def test_trial_sequence(self):
        live = self.Live()
        trial = self.run_trial(live)
        names = [c[0] for c in live.calls]
        self.assertEqual(live.calls[0], ("pins", vel.PV6_RECORD, 3, tuple(vel.DRIVES)))
        self.assertLess(names.index("group-read-state"), names.index("arm-pv"))
        for address in vel.DRIVES:  # Each member's own reads and records, before the arm.
            reads = [c for c in live.calls if c[3] == address]
            self.assertIn(("segment", None, ("speed", str(vel.PV6_RECORD), "read"), address), reads)
            self.assertIn(("driver", None, ("read",), address), reads)
            installs = [c[1] for c in live.calls if c[0] == "io-qualification-install" and c[1][1] == str(address)]
            self.assertEqual([i[0] for i in installs], ["member"] * 4)
        arm = [c[1] for c in live.calls if c[0] == "arm-pv"][0]
        self.assertEqual(arm[:4], ("x0", str(vel.PV6_RECORD), "pin3", "group"))
        self.assertIn(("arm-trigger", ("9", "mosfet1", str(vel.PV6_WIDTH_MS)), None, None), live.calls)
        self.assertNotIn("group-stop", names)
        self.assertEqual(sorted(trial["armed"]), sorted(vel.DRIVES))

    def test_mismatched_member_record_refuses_before_trigger(self):
        live = self.Live()
        original = live.call

        def changed(name, **kwargs):
            reply = original(name, **kwargs)
            if name == "arm-pv":
                reply["session"]["members"][1]["stored_rpm"] *= -1
            return reply

        live.call = changed
        with self.assertRaisesRegex(records.BenchError, "record differs on drive 2"):
            self.run_trial(live)
        self.assertFalse(any(c[0] == "arm-trigger" for c in live.calls))

    def test_pv6_scenario_through_final_reads(self):
        for fault in (None, "lost", "mismatched", "moving", "inverse", "outputs", "unreleased", "lost arm"):
            with self.subTest(fault=fault):
                self.exercise_pv6(fault)

    def exercise_pv6(self, fault):
        args = scenarios.arguments(["--scenario", "velocity-jog-pv", "--firmware", __file__, "--plan-only",
                                    "--address", "1", "--image-level", "21", "--cases", "PV6"])
        run = scenarios._Run(scenarios.folder_plan(args, BASELINE), mock.Mock())
        bench = SpeedBench()
        original = bench._command
        reads = {}
        inspect_count = 0
        released = False

        def command(name, address, host, driver, kwargs):
            nonlocal inspect_count, released
            if name in ("group-set", "group-reference", "group-read-state", "group-clear", "arm-trigger"):
                return {"ok": True}
            if name == "segment" and driver[2] == "set":
                return bench._group_write(address, "segment.speed.2", 0, int(driver[4]), 0x00C3)
            if name == "arm-pv":
                if fault == "lost arm":
                    raise records.BenchError("lost arm reply")
                members = [dict(address=a, record=2, stored_rpm=rpm, expected_direction=1,
                                record_words=reads[a]["observation"]["raw"], record_operation_id=reads[a]["operation_id"])
                           for a, rpm in vel.pv6_speeds().items()]
                return {"ok": True, "session": {"operation_id": 900, "members": members}}
            if name == "arm-inspect":
                inspect_count += 1
                if inspect_count == 1 and fault in ("lost", "mismatched"):
                    raise records.BenchError("lost observation after ON")
                now = self.ON + inspect_count * 200_000
                members = [dict(address=a, result=dict(outcome="attributed", effect="velocity_run",
                                completion="velocity_stopped", position_change=round(vel.rate(rpm) * inspect_count / 5),
                                last_request_us=now - 1000, last_reply_us=now))
                           for a, rpm in vel.pv6_speeds().items()]
                return {"ok": True, "session": {"phase": "done" if inspect_count >= 5 or fault in ("lost", "mismatched")
                                                else "observing", "isolation": {"admitted": True}, "members": members,
                                                "source": {"on_us": self.ON, "off_us": self.OFF}}}
            if name == "release":
                released = True
                if fault == "moving":
                    bench.state[1]["running"] = True
                return {"ok": fault != "unreleased"}
            if released and fault == "inverse" and address == 2 and name == "io" and driver[0] == "set":
                bench.fail_write = ("io", 1, BASELINE["drives"]["2"]["reads"]["io"]["raw"][1])
            reply = original(name, address, host, driver, kwargs)
            if fault == "outputs" and inspect_count and name == "bench" and not host:
                reply["outputs"] = reply["outputs"][:-1]
            if name == "segment":
                reply.update(address=address, segment_index=2)
                reads[address] = reply
            if name == "driver":
                reply.update(address=address)
            if name == "read-state" and released and address == 1:
                bench.state[1]["running"] = False  # Only the first observation reports movement.
            if name == "stop":
                reply.update(address=address, completion="observed")
                if address == 2 and fault == "lost":
                    raise records.BenchError("stop reply lost")
                if address == 2 and fault == "mismatched":
                    reply["address"] = 1
            return reply

        bench._command = command
        with mock.patch.object(vel, "headroom"), mock.patch.object(vel.time, "sleep"):
            scenarios._velocity(bench, args, {}, run, BASELINE)
            scenarios._finish(bench, run, args.timeout)
        detail = next(c.args[1] for c in run.folder.write_json.call_args_list if c.args[0] == "velocity.json")
        trial = detail["cases"]["PV6"]["trials"][0]
        names = [name for name, _ in bench.calls]
        self.assertEqual(names.count("arm-trigger"), int(fault != "lost arm"), run.deviations)
        stops = [kw["address"] for name, kw in bench.calls if name == "stop"]
        self.assertEqual(stops, [] if fault in (None, "inverse") else vel.DRIVES)
        if fault in ("lost", "mismatched", "outputs", "unreleased", "lost arm"):
            self.assertTrue(detail["selection_held"])
            self.assertIn("unconfirmed stop", detail["restoration_error"])
            if fault in ("lost", "mismatched"):
                self.assertEqual(detail["error"], "lost observation after ON")
                self.assertFalse(trial["cleanup"]["stop_observed"][2])
            self.assertFalse(trial["cleanup"]["ready"])
            self.assertTrue(run.hold_selection)
            self.assertNotIn("group-clear", names)
            self.assertNotIn("useaddr", names[names.index("arm-pv"):])
            self.assertEqual([bench.io(a)[1] for a in vel.DRIVES], [13, 13, 13])
        elif fault == "inverse":
            self.assertTrue(run.hold_selection)
            self.assertEqual(bench.selected, 2)
            self.assertFalse(all(item["restored"] for item in detail["restoration"]))
        else:
            self.assertEqual(run.cases["PV6"]["verdicts"]["drive-reported"], "FAIL" if fault else "PASS")
            self.assertFalse(run.hold_selection)
            self.assertEqual(len(detail["restoration"]), 18)
            self.assertTrue(all(item["restored"] for item in detail["restoration"]))

    def test_confirmed_pv6_cleanup_restores_and_reads_back_each_drive(self):
        bench = SpeedBench()
        args = mock.Mock(address=1, image_level=14, cases=["PV6"], v1_restore_relation=None)
        run = mock.Mock()
        live = vel.Live(bench, run, BASELINE, args, 5)
        _, plan, *_ = vel.plan(args, BASELINE, live.facts)
        original_command = bench._command
        read_key = "segment.speed.%d" % vel.PV6_RECORD
        for address, rpm in vel.pv6_speeds().items():
            bench.io(address)[1:5] = [13, 14, 15, 16]
            bench.settings[address][read_key][0] = rpm

        def command(name, address, host, driver, kwargs):
            if name in ("group-clear", "release"):
                return {"ok": True}
            if name == "arm-inspect":
                return {"ok": True, "session": {"phase": "done"}}
            if name == "segment" and driver[2:] and driver[2] == "set":
                return bench._group_write(address, read_key, 0, int(driver[4]), 0x00C3)
            return original_command(name, address, host, driver, kwargs)

        bench._command = command
        trial = live.pv6 = self.trial(group_requested=True, session_id=9)
        del trial["cleanup"]
        vel.settle_pv6(live, trial)
        self.assertTrue(trial["cleanup"]["ready"])
        self.assertTrue(trial["finish"]["release"])
        results = scenarios._stop_restore(bench, live, run, plan, 5, owner=1, velocity_layout=True)
        self.assertEqual(len(results), 18)
        self.assertTrue(all(entry["restored"] and not entry["uncertain"] for entry in results), results)
        self.assertEqual([entry["drive"] for entry in results], [1] * 6 + [2] * 6 + [4] * 6)
        for address in vel.DRIVES:
            self.assertEqual(bench.io(address), BASELINE["drives"][str(address)]["reads"]["io"]["raw"])
            self.assertEqual(bench.settings[address][read_key][0],
                             records.baseline_field(BASELINE, address, "records.speed.speed", vel.PV6_RECORD)["value"])
        self.assertFalse(any(name == "stop" for name, _ in bench.calls))
        with self.assertRaisesRegex(records.BenchError, "already attempted"):
            scenarios._stop_restore(bench, live, run, plan, 5, owner=1, velocity_layout=True)

    def test_nested_cleanup_preserves_original_failure_without_replaying_or_inverting(self):
        for state, fail_trigger in (("idle", False), ("moving", False), ("unreadable", False), ("moving", True)):
            with self.subTest(state=state, fail_trigger=fail_trigger):
                bench = mock.Mock(synchronized=True)
                run = mock.Mock()
                args = mock.Mock(address=1, image_level=14, cases=["PV6"], v1_restore_relation=None)
                live = vel.Live(bench, run, BASELINE, args, 5)
                calls = []

                def command(name, *, address=None, host_args=(), **kwargs):
                    calls.append((name, address, host_args))
                    if name == "arm-pv":
                        reply = self.Live().call(name)
                        for member in reply["session"]["members"]:
                            member["record_words"][1:3] = baseline_words(member["address"])[1:]
                        return reply
                    if name == "segment":
                        reply = self.Live().call(name, address=address)
                        reply["observation"]["raw"] = baseline_words(address)
                        if any(call[0] == "group-read-state" for call in calls):
                            reply["observation"]["raw"][0] = vel.pv6_speeds()[address]
                        return reply
                    if name == "arm-inspect":
                        raise records.BenchError("original observation failed")
                    if name == "arm-trigger" and fail_trigger:
                        return {"ok": False, "result": "source_fault", "reason": "ON uncertain"}
                    if name == "group-stop" or (name == "stop" and address == 2):
                        raise records.BenchError("lost stop reply")
                    if name == "stop":
                        return {"ok": True, "address": address, "completion": "observed",
                                "execution": "acknowledged", "outcome": "observed"}
                    if name == "bench":
                        return {"ok": True, "outputs": [{"name": o, "active": False} for o in vel.probe.BENCH_OUTPUTS]}
                    return {"ok": True}

                def read_state(address):
                    if address == 2 and state == "unreadable":
                        return None
                    return sample(1, 0, motion=4 if address == 2 and state == "moving" else 1)

                def baseline_words(address):
                    return [records.baseline_field(BASELINE, address, "records.speed." + key, vel.PV6_RECORD)["value"]
                            for key in ("speed", "acceleration", "deceleration")]

                def observe(console, *, address, **kwargs):
                    if address == 2 and state != "idle":
                        raise records.BenchError(state)
                    return {"address": address, "operation_id": 42, "state_blocks": [
                        {"block": 0, "enabled": True, "released": False}]}

                bench.command.side_effect = command
                with mock.patch.object(live, "read_state", side_effect=read_state), \
                        mock.patch.object(vel, "headroom"), mock.patch.object(vel, "select_pins"), \
                        mock.patch.object(vel, "read_interruption", return_value=0), \
                        mock.patch.object(vel, "set_layout"), mock.patch.object(vel, "write_field") as write, \
                        mock.patch.object(vel, "io_words", return_value=[0, 13, 14, 15, 16]), \
                        mock.patch.object(vel.records, "check_input_agreement"), \
                        mock.patch.dict(vel.restore_layout.__kwdefaults__, {"write": mock.Mock()}) as defaults, \
                        mock.patch.object(vel.probe, "observe_stopped", side_effect=observe):
                    error = "PV6 trigger source_fault ON uncertain" if fail_trigger else "original observation failed"
                    with self.assertRaisesRegex(records.BenchError, "^" + error + "$"):
                        vel.case_pv6(live)
                    self.assertEqual(write.call_count, len(vel.DRIVES))
                    with self.assertRaisesRegex(records.BenchError, "unconfirmed"):
                        scenarios._stop_restore(bench, live, run, {}, 5, owner=1, velocity_layout=True)
                    defaults["write"].assert_not_called()
                self.assertEqual([a for name, a, _ in calls if name == "stop"], list(vel.DRIVES))
                self.assertFalse(any(name in ("group-stop", "group-clear", "useaddr") for name, _, _ in calls))
                self.assertTrue(run.hold_selection)
                self.assertEqual(live.pv6["error"], error)
                self.assertTrue(live.pv6["trigger_attempted"])
                cleanup = live.pv6["cleanup"]
                self.assertEqual(cleanup["stop_observed"], {1: True, 2: False, 4: True})
                self.assertIsNone(cleanup["stop_attempts"][2])
                self.assertIn("lost stop reply", cleanup["prepared_stop_errors"][0])
                self.assertEqual(sorted(cleanup["standstill"]), vel.DRIVES if state == "idle" else [1, 4])
                self.assertFalse(cleanup["ready"])


if __name__ == "__main__":
    unittest.main()
