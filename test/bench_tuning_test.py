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
import bench_scenarios as scenarios  # noqa: E402
import bench_tuning as tun  # noqa: E402
from bench_scenarios_test import POSITION_RELATION  # noqa: E402
from pt_returns import ReturnBench, words  # noqa: E402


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

    def test_watch_uses_the_actual_stop_view(self):
        trial = dict(t0_us=0, stop_view_us=1000000, t1_us=2700000, lost_edges=[],
                     edges=[dict(at_us=900000, active=True), dict(at_us=1100000, active=False)])
        with mock.patch.object(tun, "lock_delay_ms", return_value=200), mock.patch.object(tun, "move_m", return_value=trial):
            watched, = tun.moves(None, 1, 5, brake=True)
        self.assertEqual(watched["brake_edges"], [dict(after_ms=100.0, active=False)])
        self.assertTrue(tun.valid_watch(watched, 200))
        self.assertFalse(tun.valid_watch(dict(watched, brake_edges=[]), 200))
        self.assertFalse(tun.valid_watch(dict(watched, lock_delay_ms=100), 200))
        self.assertFalse(tun.valid_watch(dict(watched, t1_us=2699999), 200))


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


def observed_move(**extra):
    return dict(ok=True, setup_execution="acknowledged", execution="acknowledged", outcome="observed",
                completion="observed", uncertain=False, **extra)


class TuningEvidenceTest(unittest.TestCase):
    def verdict(self, cid, case):
        run = Run()
        tun.case_verdicts(run, cid, {"cases": {cid: case}}, None)
        return next(iter(run.out.values()))[0]

    def test_baseline_polls_cannot_measure_y0(self):
        trial = dict(rpm=120, steps=2000, start_position=0, final_position=2000, return_start=2000, returned_to=0,
                     alarm={"alarm": 0}, terminal=observed_move(), return_alarm={"alarm": 0})
        trial["return"] = observed_move(steps=-2000)
        run = Run()
        tun.case_verdicts(run, "B", {"cases": {"B": {"polls": [trial] * 3}}}, None)
        self.assertEqual(run.out[("B", "drive-reported")][0], "PASS")
        self.assertEqual(run.out[("B", "controller-timestamped")][0], "indeterminate")

    def test_wired_baseline_needs_the_brake_series(self):
        trial = dict(rpm=120, steps=2000, start_position=0, final_position=2000, return_start=2000, returned_to=0,
                     alarm={"alarm": 0}, terminal=observed_move(), return_alarm={"alarm": 0},
                     t0_us=0, t1_us=2000000, interval_ms=1000, lost_edges=[])
        trial["return"] = observed_move(steps=-2000)
        case = {"y0_%d" % y0: [dict(trial, edges=[dict(at_us=1000, active=y0 == 4),
                                                 dict(at_us=1001000, active=y0 == 2)])] * tun.BASELINE_MOVES
                for y0 in (2, 4)}
        self.assertNotEqual(self.verdict("B", case), "PASS")
        case["brake_commands"] = [dict(command=name, started_us=10, lost_edges=[],
                                       edges=[dict(at_us=50, active=name == "motor-release")])
                                  for name in ("motor-release", "enable") * 2]
        case["brake_stop"] = [dict(trial, edges=[], stop_view_us=100000, lock_delay_ms=200, brake_edges=[])] * 2
        self.assertEqual(self.verdict("B", case), "PASS")
        case["brake_commands"][-1]["lost_edges"].append(dict(to_us=100))
        self.assertEqual(self.verdict("B", case), "indeterminate")
        case["brake_stop"][0]["returned_to"] = 1
        self.assertEqual(self.verdict("B", case), "FAIL")

    def test_incomplete_or_wrong_restore_is_not_a_pass(self):
        self.assertNotEqual(self.verdict("T8", {"baseline": []}), "PASS")
        proof = dict(ok=True, admitted=True, rule="exact_restore", pin_known=True, pin_word=40, pin_operation_id=8)
        row = dict(key="control.lock-current", value=20, restore_proof=proof, readback=20,
                   baseline=40, restore=dict(readback=41, exact_restore_source=8))
        self.assertFalse(tun.verified_change(row, proof))
        self.assertEqual(self.verdict("T8", {row["key"]: [row]}), "FAIL")
        self.assertEqual(self.verdict("T11", {"checks": {}, "writes": {}}), "FAIL")

    def test_collision_needs_both_original_sources(self):
        proof = dict(ok=True, admitted=True, rule="exact_restore", pin_known=True, pin_word=0, pin_operation_id=8)
        case = {key: dict(value=v, baseline=0, restore_proof=proof, readback=v, restored=0,
                          restore=dict(readback=0, exact_restore_source=8))
                for key, v in (("collision.threshold", 200), ("collision.current", 50))}
        self.assertEqual(self.verdict("T13", case), "PASS")
        row = case["collision.current"]
        row.update(restore_proof=dict(proof, pin_operation_id=9), restore=dict(readback=0, exact_restore_source=9))
        self.assertEqual(self.verdict("T13", case), "FAIL")
        row.update(restore_proof=proof, restore=dict(readback=0, exact_restore_source=8))
        for change in (dict(restore=dict(readback=0, exact_restore_source=9)), dict(restored=1), dict(value=49, readback=49),
                       dict(restore_proof=dict(proof, pin_word=1))):
            self.assertEqual(self.verdict("T13", dict(case, **{"collision.current": dict(row, **change)})), "FAIL")
        del case["collision.current"]
        self.assertEqual(self.verdict("T13", case), "FAIL")

    def test_t9_needs_all_values_and_successful_returns(self):
        trial = dict(rpm=600, steps=2000, start_position=10, final_position=2010, return_start=2010, returned_to=10,
                     alarm={"alarm": 0}, terminal=observed_move(),
                     return_alarm={"alarm": 0})
        trial["return"] = observed_move(steps=-2000)
        proof = dict(ok=True, admitted=True, rule="exact_restore", pin_known=True, pin_word=100, pin_operation_id=8)
        rows = [dict(key="control.closed-maximum-current", value=v, percent=v, restore_proof=proof, readback=v,
                     baseline=100, restore=dict(readback=100, exact_restore_source=8),
                     changed=[trial] * 5, returned=[trial] * 2) for v in (50, 25, 10)]
        case = dict(baseline=[trial] * 5, rows=rows)
        self.assertEqual(self.verdict("T9", case), "PASS")
        self.assertEqual(self.verdict("T9", dict(case, rows=rows[:1])), "FAIL")
        for bad in (dict(terminal={"ok": False}), {"return": {"ok": False}}, dict(returned_to=9),
                    dict(return_start=None), dict(return_start=1000000),
                    dict(terminal=dict(observed_move(), execution="unknown")),
                    {"return": dict(observed_move(steps=-2000), uncertain=True)}):
            rows[0]["changed"][0] = dict(trial, **bad)
            self.assertEqual(self.verdict("T9", case), "FAIL")

    def test_no_motion_profile_for_nonmoving_cases(self):
        args = SimpleNamespace(address=4, image_level="21", cases=["T11", "T13"])
        writes, plan, *_ = tun.plan(args, records.load_baseline(), tun.velocity.facts())
        self.assertEqual({w["key"] for w in writes}, set(tun.COLLISION))
        self.assertTrue(all(s["verify_only"] for s in plan["steps"]))

    def test_gains_need_the_y0_owner_and_a_selected_field(self):
        for address, cid, fields in ((2, "T5", []), (1, "T6", []), (4, "T5", ["kp1"])):
            args = SimpleNamespace(address=address, image_level="21", cases=[cid], fields=fields)
            live = SimpleNamespace(address=address, args=args)
            with mock.patch.object(tun, "set_y0") as y0, mock.patch.object(tun, "moves") as moves, \
                    mock.patch.object(tun, "candidate_series"), mock.patch.object(tun, "baseline_value", return_value=100):
                result = tun.case_gains(live, cid, {})
                y0.assert_not_called()
                moves.assert_not_called()
                self.assertIn("not_run", result)
            writes, plan, *_ = tun.plan(args, records.load_baseline(), tun.velocity.facts())
            self.assertEqual((writes, plan["steps"]), ([], []))

    def test_alarm_needs_the_actual_move_and_reconciliation(self):
        proof = dict(ok=True, admitted=True, rule="row", pin_known=True, pin_word=4000, pin_operation_id=8)
        trial = dict(rpm=120, before_return=4000, alarm=dict(alarm=5, alarm_clear="observed"),
                     reconcile=dict(stopped=True))
        row = dict(value=1, rpm=120, baseline=4000, readback=1, alarm=5, trial=trial,
                   restore=dict(readback=4000, exact_restore_source=0))
        self.assertFalse(tun.threshold_trial(row, proof, 120))
        trial["alarm"]["stop"] = "observed"
        trial.update(steps=2000, start_position=4, final_position=4, return_start=4,
                     terminal=dict(ok=False, outcome="transport_error", execution="unknown", setup_execution="acknowledged"),
                     reconcile=dict(stopped=True, stop="observed"))
        self.assertFalse(tun.threshold_trial(row, proof, 120))
        trial["terminal"]["execution"] = "acknowledged"
        self.assertTrue(tun.threshold_trial(row, proof, 120))
        trial["return_start"] = 9
        self.assertFalse(tun.threshold_trial(row, proof, 120))
        trial.update(returned_to=4, return_alarm=dict(alarm=0))
        trial["return"] = observed_move(steps=-5)
        self.assertTrue(tun.threshold_trial(row, proof, 120))
        trial["return"]["steps"] = -6
        self.assertFalse(tun.threshold_trial(row, proof, 120))
        self.assertFalse(tun.threshold_bracket(dict(steps=[row], lowest_passing=4000, highest_alarming=1), proof, 120))

    def test_change_and_restore_check_fresh_values_and_terminal_source(self):
        live = SimpleNamespace(address=4, baseline=records.load_baseline(), timeout=1, console=mock.Mock(),
                               stop_unconfirmed=False, action_unconfirmed=None, pending_write=None,
                               run=mock.Mock(), events=[], args=SimpleNamespace(image_level="21"),
                               facts=tun.velocity.facts(), inverted=False)
        prior = dict(address=4, observation={"raw": [0, 0]})
        terminal = dict(ok=True, operation_id=11, exact_restore_source=0)

        def prerequisites(console, step, timeout_s, check):
            check({"group": prior})
            return {}

        proof = dict(ok=True, admitted=True, rule="exact_restore", pin_known=True, pin_word=0, pin_operation_id=8)
        with mock.patch.object(tun, "restore_check", return_value=proof), \
                mock.patch.object(records, "use_drive"), mock.patch.object(records, "_prerequisites", side_effect=prerequisites), \
                mock.patch.object(records, "call", return_value=terminal) as dispatched, \
                mock.patch.object(records, "readback", side_effect=[(200, {}), (0, {})]) as readback:
            row = dict(value=200)
            self.assertEqual(tun.write(live, "collision.threshold", 200), 200)
            with self.assertRaisesRegex(tun.probe.BenchError, "fresh prior"):
                tun.restore_field(live, "collision.threshold", 0, proof, row)
            self.assertIsNone(live.pending_write)
            dispatched.assert_called_once()
            prior["observation"]["raw"] = [200, 0]
            terminal.update(operation_id=12, exact_restore_source=9)
            with self.assertRaisesRegex(tun.probe.BenchError, "source differs"):
                tun.restore_field(live, "collision.threshold", 0, proof, row)
            self.assertEqual(row["restore"]["exact_restore_source"], 9)
            self.assertEqual(dispatched.call_count, 2)
            self.assertEqual(readback.call_count, 2)

    def test_wrong_pin_prevents_forward_write(self):
        proof = dict(ok=True, admitted=True, rule="row", pin_known=True, pin_word=7, pin_operation_id=9)
        rows = []
        with mock.patch.object(tun, "baseline_value", return_value=5), mock.patch.object(
                tun, "restore_check", return_value=proof), mock.patch.object(tun, "write") as write, mock.patch.object(
                tun, "moves", return_value=[]):
            tun.candidate_series(None, "filters.arrival-window", [1], 4, rows)
            write.assert_not_called()
            self.assertIn("not_run", rows[0])

    def test_inverse_refuses_a_replaced_pin_before_dispatch(self):
        proof = dict(ok=True, admitted=True, rule="exact_restore", pin_known=True, pin_word=0, pin_operation_id=8)
        for change in (dict(pin_operation_id=9), dict(pin_word=1), dict(admitted=False), dict(rule="row")):
            with self.subTest(change=change), mock.patch.object(tun, "restore_check", return_value=dict(proof, **change)), \
                    mock.patch.object(tun.velocity, "write_field", return_value=0) as inverse:
                live = SimpleNamespace(action_unconfirmed=None, stop_unconfirmed=False, pending_write=None)
                with self.assertRaises(tun.probe.BenchError):
                    tun.restore_field(live, "collision.threshold", 0, proof, dict(value=200))
                inverse.assert_not_called()
                self.assertEqual(live.pending_write, "collision.threshold")

    def test_inverse_read_loss_holds_the_candidate(self):
        live = SimpleNamespace(action_unconfirmed=None, stop_unconfirmed=False, pending_write=None)
        with mock.patch.object(tun, "restore_check", side_effect=TimeoutError), \
                mock.patch.object(tun.velocity, "write_field") as inverse:
            with self.assertRaises(TimeoutError):
                tun.restore_field(live, "collision.threshold", 0, {}, dict(value=200))
            with self.assertRaises(tun.probe.BenchError):
                tun.check_setter(live)
            inverse.assert_not_called()

    def test_profile_read_never_invents_a_relation_or_forgets_the_original(self):
        live = mock.Mock(snapshots={}, expected_profile=None)
        with mock.patch.object(tun.records, "use_drive"), mock.patch.object(
                tun.motion, "profile_snapshot", return_value={"original": [30], "current": [30]}) as snapshot:
            tun.motion_ready(live)
            snapshot.side_effect = tun.probe.BenchError("stale")
            with self.assertRaises(tun.probe.BenchError):
                tun.motion_ready(live)
            self.assertEqual(snapshot.call_count, 2)
            live.call.assert_not_called()
            self.assertNotIn(mock.call("motion-profile", host_args=("forget",)), live.checked.call_args_list)


class TuningBench(ReturnBench):
    """Use the PT fixture's profile and clock for two signed tuning legs."""
    def __init__(self):
        super().__init__(4)
        self.state[4]["position"] = words(0)
        self.required = True
        self.synchronized = True
        self.moves = []

    def begin(self, name, **kwargs):
        assert name == "move-relative" and self.selected == kwargs["address"]
        self.moves.append(int(kwargs["move_args"][0]))
        return SimpleNamespace(accepted=True, terminal=True, operation_id=self._next())

    def wait(self, handle, **kwargs):
        delta = self.moves[-1]
        self.after += delta
        self.feedback_reads = 0
        self.state[4]["position"] = words(self.after)
        profile = self.settings[4]["motion-profile"]
        profile[3:] = [120, *words(delta)]
        if self.fail_at == "lost":
            raise TimeoutError("lost terminal")
        return dict(ok=True, profile="ess_rs", state="succeeded", status="OK", outcome="observed", completion="observed",
                    operation_id=handle.operation_id, target=4, address=4, generation=self.binding,
                    configuration_generation=self.configuration, host_serial=dict(known=True, generation=self.serial),
                    move_kind="relative", effective_native=delta, uncertain=False, staging_applied=True,
                    setup_execution="acknowledged", execution="acknowledged", staging_words=profile[1:])

    def _command(self, name, address, host, driver, kwargs):
        if name == "tuning-candidates" and host == ("reset",):
            return dict(ok=True)
        if name == "read-state" and self.fail_at == "return-drift" and len(self.moves) == 2:
            self.feedback_reads += 1
            if self.feedback_reads == 3:
                self.state[4]["position"] = words(1)
        reply = super()._command(name, address, host, driver, kwargs)
        if name == "tuning":
            reply.update(target=address, address=2 if self.fail_at == "borrowed-field" else address,
                         generation=self.binding, host_serial=dict(known=True, generation=self.serial))
        if name == "stop":
            reply["host_serial"]["known"] = True
            if self.fail_at == "wrong-stop" and address == 4:
                reply.update(address=2, target=2)
            if self.fail_at == "old-stop":
                reply["operation_id"] = 1
            if self.fail_at == "uncertain-stop":
                reply["uncertain"] = True
        return reply


class TuningGuardTest(unittest.TestCase):
    def setUp(self):
        self.console = mock.Mock(synchronized=True)
        self.args = SimpleNamespace(address=4, cases=["T11"], timeout=5)
        self.live = tun.Live(self.console, mock.Mock(), {}, self.args, 5)

    def test_unknown_setting_write_cannot_reach_the_outer_inverse(self):
        baseline = records.load_baseline()
        self.args.image_level = "21"
        self.args.cases = ["T2"]
        self.console.command.return_value = dict(ok=True)
        run = scenarios._Run(dict(cases=[dict(id="T2")], restoration_plan=dict(admissible=True, steps=[])),
                             mock.Mock())

        def cases(live, *args):
            tun.write(live, "filters.deviation-threshold", 8)

        with mock.patch.object(scenarios, "_preflight"), mock.patch.object(records, "read_drive", return_value={}), \
                mock.patch.object(records, "check_declarations", return_value=dict(verdict="PASS")), \
                mock.patch.object(records, "diff_fields", return_value=[]), mock.patch.object(records, "use_drive"), \
                mock.patch.object(records, "apply_write", return_value=dict(written=False, uncertain=True)) as write, \
                mock.patch.object(records, "readback", return_value=(8, {})), \
                mock.patch.object(tun, "run_cases", side_effect=cases), \
                mock.patch.object(scenarios, "_stop_restore") as restore:
            scenarios._tuning(self.console, self.args, {}, run, baseline)
        self.assertEqual(write.call_count, 1, run.deviations)
        restore.assert_not_called()
        self.assertTrue(run.hold_selection)

    def test_t11_unexpected_algorithm_admission_never_reaches_a_setter(self):
        with mock.patch.object(tun, "restore_check", return_value=dict(ok=True, admitted=True)), \
                mock.patch.object(tun, "refused_write") as setter, mock.patch.object(tun, "baseline_value", return_value=3):
            with self.assertRaises(tun.probe.BenchError):
                tun.case_algorithm(self.live)
            setter.assert_not_called()

    def test_t11_checks_both_refusals_without_traffic(self):
        self.args.image_level = "21"
        self.live.baseline = records.load_baseline()
        self.console.command.return_value = dict(ok=True, operation_id=7)
        self.console.begin.return_value = SimpleNamespace(accepted=False)
        self.console.wait.return_value = dict(ok=False, result="invalid", operation_id=0)
        check = dict(ok=True, admitted=False, reason="algorithm_refused")
        with mock.patch.object(records, "use_drive"), mock.patch.object(records, "_prerequisites"), \
                mock.patch.object(tun, "restore_check", return_value=check):
            result = tun.case_algorithm(self.live)
        self.assertEqual(list(result["writes"]), [1, 2])
        self.assertTrue(all(map(tun.zero_traffic, result["writes"].values())))
        self.assertIsNone(self.live.pending_write)

    def test_unexpected_acceptance_latches_the_negative_trial(self):
        self.args.image_level = "21"
        self.live.baseline = records.load_baseline()
        self.console.command.return_value = dict(ok=True, operation_id=7)
        self.console.begin.return_value = SimpleNamespace(accepted=True)
        self.console.wait.return_value = dict(ok=False, uncertain=True)
        with mock.patch.object(records, "use_drive"), mock.patch.object(records, "_prerequisites"):
            with self.assertRaises(tun.probe.BenchError):
                tun.refused_write(self.live, "control.algorithm", 1)
            with self.assertRaises(tun.probe.BenchError):
                tun.refused_write(self.live, "control.algorithm", 2)
        self.console.begin.assert_called_once()
        self.assertEqual(self.live.pending_write, "control.algorithm")

    def test_pinned_setting_cannot_borrow_a_terminal_or_readback(self):
        baseline = records.load_baseline()
        self.args.image_level = "21"
        pin = dict(address=4, binding_generation=3, serial_generation=2, configuration_generation=5)
        reply = dict(ok=True, operation_id=10, address=4, target=4, generation=3, host_serial=dict(known=True, generation=2))
        for fault in ("terminal", "readback", "old", None):
            with self.subTest(fault=fault):
                live = tun.Live(self.console, mock.Mock(), baseline, self.args, 5)
                live.expected_profile = baseline["drives"]["4"]["reads"]["motion-profile"]["raw"]
                live.snapshots["action_profile"] = pin
                self.console.command.return_value = dict(reply, address=4, configuration_generation=5)
                outcome = dict(written=True, uncertain=False, reply=dict(reply, address=2 if fault == "terminal" else 4))
                read = dict(reply, operation_id=9 if fault == "old" else 11, generation=4 if fault == "readback" else 3)
                with mock.patch.object(records, "apply_write", return_value=outcome) as write, \
                        mock.patch.object(records, "readback", return_value=(8, dict(reply=read))):
                    if fault:
                        with self.assertRaises(tun.probe.BenchError):
                            tun.write(live, "filters.deviation-threshold", 8)
                        self.assertTrue(live.pending_write)
                    else:
                        self.assertEqual(tun.write(live, "filters.deviation-threshold", 8), 8)
                        self.assertIsNone(live.pending_write)
                    self.assertEqual(write.call_args.kwargs.get("binding"), (4, 3, 2))

    def test_pinned_round_trip_and_abort_through_cleanup(self):
        args = scenarios.arguments(["--scenario", "control-tuning", "--firmware", __file__, "--plan-only",
                                    "--image-level", "21", "--address", "4", "--cases", "T3"])
        args.position_relation = POSITION_RELATION
        baseline = records.load_baseline()
        for fault in (None, "wrong-stop", "old-stop", "uncertain-stop", "return-drift", "cleanup-drift",
                      "lost", "replaced", "ack", "borrowed-field", "configuration", "setter"):
            with self.subTest(fault=fault):
                console = TuningBench()
                run = scenarios._Run(scenarios.folder_plan(args, baseline), mock.Mock())
                plan = run.scenario["restoration_plan"]
                live = tun.Live(console, run, baseline, args, 5)
                live.facts = run.scenario["facts"]
                scenarios._pin_action_profile(live, plan, 4)
                live.expected_profile = list(live.snapshots["action_profile"]["original"])
                console.fail_at = fault
                with mock.patch.object(tun, "headroom"):
                    if fault in ("return-drift", "lost", "replaced", "configuration"):
                        with self.assertRaises((TimeoutError, tun.probe.BenchError)):
                            tun.move_m(live, before_return=(lambda _: setattr(console, "configuration", 15))
                                       if fault == "configuration" else None)
                        self.assertEqual(len(console.moves), 2 if fault == "return-drift" else 1)
                        self.assertTrue(live.pending_write)
                        continue
                    def setting(current):
                        with mock.patch.object(tun.velocity, "write_field", side_effect=lambda *a, **k: setattr(
                                console, "configuration", 15)):
                            tun.write(current, "filters.deviation-threshold", 4000)

                    trial = tun.move_m(live, before_return=setting if fault == "setter" else None)
                self.assertEqual(console.moves, [2000, -2000])
                self.assertEqual(trial["returned_to"], trial["start_position"])
                self.assertEqual(sum(name == "motion-profile-start-speed-relation" for name, _ in console.calls),
                                 2 if fault == "setter" else 1)
                if fault == "cleanup-drift":
                    console.state[4]["position"] = words(1)
                failed = fault not in (None, "setter")
                if failed:
                    with self.assertRaises(tun.probe.BenchError):
                        scenarios._stop_restore(console, live, run, plan, 5, owner=4)
                else:
                    scenarios._stop_restore(console, live, run, plan, 5, owner=4)
                self.assertEqual(run.hold_selection, failed)
                inverses = [kw for name, kw in console.calls
                            if name == "motion-profile" and kw["host_args"] == ("restore",)]
                self.assertEqual(len(inverses), 1 if fault in (None, "ack", "setter", "borrowed-field") else 0)
                self.assertFalse(any(name == "useaddr" for name, _ in console.calls))

    def test_return_profile_source_replacement_blocks_the_second_move(self):
        pin = {"address": 4, "binding_generation": 3, "serial_generation": 2, "id": 8, "configuration_generation": 5,
               "original": [30, 100, 100, 60, 0, 1], "current": [30, 100, 100, 60, 0, 1]}
        self.live.snapshots["action_profile"] = pin
        self.live.expected_profile = pin["original"]
        swapped = dict(pin, original=[30, 100, 100, 60, 0, 2], start_speed_relation_required=False)
        with mock.patch.object(records, "use_drive") as select, \
                mock.patch.object(self.live, "checked", return_value=dict(address=4, target=4, generation=3,
                                                                         configuration_generation=5)), \
                mock.patch.object(tun.position, "checked_profile", return_value=(swapped, {}, {})) as read:
            with self.assertRaisesRegex(tun.probe.BenchError, "source or binding changed"):
                tun.motion_ready(self.live)
            read.assert_called_once()
            select.assert_not_called()
        self.assertEqual(self.live.pending_write, "tuning profile source")

    def test_return_staging_requires_matching_own_terminal(self):
        terminal = dict(profile="ess_rs", operation_id=7, target=4, address=4, generation=3,
                        host_serial=dict(known=True, generation=2),
                        configuration_generation=5, move_kind="relative", effective_native=-2000, uncertain=False,
                        execution="acknowledged", setup_execution="acknowledged", staging_applied=True,
                        staging_words=[100, 100, 120, 65535, 63536])
        for override in ({}, dict(address=2), dict(configuration_generation=6), dict(execution="unknown"),
                         dict(profile="tl57"), dict(host_serial=dict(known=False, generation=2)),
                         dict(staging_words=[100, 100, 120, 0, 2000])):
            with self.subTest(override=override):
                live = tun.Live(self.console, mock.Mock(), {}, self.args, 5)
                base = [30, 100, 100, 120, 0, 2000]
                live.expected_profile = base
                live.move_configuration = 5
                live.snapshots["action_profile"] = dict(address=4, binding_generation=3, serial_generation=2)
                self.console.begin.return_value = SimpleNamespace(accepted=True, terminal=True, operation_id=7)
                self.console.wait.return_value = dict(terminal, **override)
                with mock.patch.object(live, "read_state", return_value=None):
                    tun.relative(live, -2000, 120)
                self.assertIsNone(live.move_configuration)
                if override:
                    self.assertIs(live.expected_profile, base)
                    self.assertEqual(live.pending_write, "tuning move staging")
                else:
                    self.assertEqual(live.expected_profile, [30, *terminal["staging_words"]])
                    self.assertIsNone(live.pending_write)

    def test_lost_move_stops_once_only_while_synchronized(self):
        baseline = records.load_baseline()
        args = scenarios.arguments(["--scenario", "control-tuning", "--firmware", __file__, "--plan-only",
                                    "--image-level", "21", "--address", "4", "--cases", "T3"])
        args.position_relation = POSITION_RELATION
        for fault in ("begin", "lost", "borrowed"):
            for synchronized in (True, False):
                with self.subTest(fault=fault, synchronized=synchronized):
                    console = TuningBench()
                    run = scenarios._Run(scenarios.folder_plan(args, baseline), mock.Mock())
                    live = tun.Live(console, run, baseline, args, 5)
                    live.facts = run.scenario["facts"]
                    scenarios._pin_action_profile(live, run.scenario["restoration_plan"], 4)
                    live.expected_profile = list(live.snapshots["action_profile"]["original"])
                    console.synchronized = synchronized
                    if fault == "begin":
                        console.begin = mock.Mock(side_effect=TimeoutError)
                    elif fault == "borrowed":
                        console.wait = mock.Mock(return_value=dict(profile="tl57", operation_id=1))
                    else:
                        console.fail_at = "lost"
                    with mock.patch.object(records, "check_input_agreement"), mock.patch.object(records, "use_drive"), \
                            mock.patch.object(records, "read_group", return_value={}), mock.patch.object(tun, "headroom"), \
                            mock.patch.object(tun, "case_threshold", side_effect=lambda live, out: tun.move_m(live)), \
                            self.assertRaises((TimeoutError, tun.probe.BenchError)):
                        tun.run_cases(live, args, ["T3"])
                    self.assertTrue(live.pending_write)
                    self.assertEqual(sum(name == "stop" for name, _ in console.calls), int(synchronized))
                    self.assertLessEqual(len(console.moves), 1)

    def test_cleanup_proves_pinned_profile_inverse_before_releasing_selection(self):
        baseline = records.load_baseline()
        original = baseline["drives"]["4"]["reads"]["motion-profile"]["raw"]
        binding = dict(address=4, binding_generation=3, serial_generation=2, configuration_generation=5)
        staged = [*original[:3], 120, 0, 2000]
        pin = dict(binding, id=8, original=original, current=original)
        read = dict(pin, id=12, current=staged)
        end = dict(pin, id=14, configuration_generation=6, closure_qualified=True, saved=True)
        for lost in (False, True):
            with self.subTest(lost=lost):
                run = mock.Mock(hold_selection=True)
                live = tun.Live(self.console, run, baseline, self.args, 5)
                live.snapshots["action_profile"] = pin
                live.expected_profile = staged
                def command(name, address=4, **kwargs):
                    return dict(ok=True, state="succeeded", execution="acknowledged", outcome="observed", completion="observed",
                                address=address, target=address, operation_id=address, generation=3,
                                host_serial=dict(known=True, generation=2), stop_policy="fast", saved=False, pending=False)

                self.console.command.side_effect = command
                inverse = dict(end, id=13, delivered_us=200)
                with mock.patch.object(tun, "profile_wiring"), mock.patch.object(
                        records, "enabled_idle", side_effect=lambda live, a, **kw: command("read-state", a)), \
                        mock.patch.object(tun.position, "checked_profile", side_effect=[
                            (read, binding, {}), (end, dict(binding, configuration_generation=6), dict(started_us=210))
                        ]), mock.patch.object(tun.motion, "restore_profile", return_value=inverse) as restore, \
                        mock.patch.object(tun.motion, "profile_inverse_confirmed", return_value=not lost), \
                        mock.patch.object(tun.motion, "profile_snapshot", return_value=end):
                    if lost:
                        with self.assertRaisesRegex(tun.probe.BenchError, "unconfirmed tuning profile inverse"):
                            scenarios._stop_restore(self.console, live, run, dict(steps=[]), 5, owner=4)
                    else:
                        scenarios._stop_restore(self.console, live, run, dict(steps=[]), 5, owner=4)
                restore.assert_called_once()
                self.assertEqual(run.hold_selection, lost)
                self.assertEqual(live.pending_write, "tuning profile inverse" if lost else None)

    def test_trial_and_cleanup_do_not_replay_a_lost_stop(self):
        for loss in (tun.probe.BenchError("lost"), dict(ok=False, execution="unknown"),
                     dict(ok=True, execution="unknown", outcome="observed")):
            console = mock.Mock(synchronized=True)
            run = scenarios._Run(dict(cases=[dict(id="T11")], restoration_plan=dict(admissible=True, steps=[])),
                                 mock.Mock())

            def command(name, **kwargs):
                if name == "stop":
                    if isinstance(loss, Exception):
                        raise loss
                    return loss
                return dict(ok=True)

            console.command.side_effect = command
            with mock.patch.object(scenarios, "_preflight"), mock.patch.object(records, "read_drive", return_value={}), \
                    mock.patch.object(records, "check_declarations", return_value=dict(verdict="PASS")), \
                    mock.patch.object(records, "diff_fields", return_value=[]), \
                    mock.patch.object(tun, "run_cases", side_effect=lambda live, *args: tun.prepared_stop(live)):
                scenarios._tuning(console, self.args, {}, run, {})
            self.assertEqual([c.args[0] for c in console.command.call_args_list].count("stop"), 1)
            self.assertTrue(run.hold_selection)

    def test_alarm_scenario_restores_the_changed_prior(self):
        alarms = scenarios.bench_alarms
        self.args.image_level = "21"
        baseline = records.load_baseline()
        live = alarms.Live(self.console, mock.Mock(), baseline, self.args, 5)
        written = []

        def apply(console, step, timeout_s, check, binding=None):
            self.assertIsNone(binding)
            read = step["read"]
            original = baseline["drives"]["4"]["reads"][read]["raw"]
            raw = list(original["raw"] if read == "driver" else original)
            observation = dict(raw=raw, positive_words=[0, 0], negative_words=[0, 0])
            index = {"driver": 1, "io": 5, "tuning.filters": 2}[read]
            raw[index] = prior
            try:
                check({"io" if read == "io" else "group": dict(address=4, observation=observation)})
            except tun.probe.BenchError as error:
                raise records.PrerequisiteError(str(error)) from error
            written.append(step["target"])
            return dict(written=True, uncertain=False)

        with mock.patch.object(records, "use_drive"), mock.patch.object(records, "apply_write", side_effect=apply), \
                mock.patch.object(records, "readback", side_effect=lambda *a, **k: (written[-1], {})):
            for key, value in ((alarms.THRESHOLD_KEY, 8), ("drive.subdivision", 1600), ("io.output-polarity", 1)):
                prior = base = tun.baseline_value(live, key)
                self.assertEqual(alarms.write(live, key, value), value)
                prior = value + 1
                with self.assertRaisesRegex(tun.probe.BenchError, "fresh prior"):
                    alarms.write(live, key, base)
                prior = value
                self.assertEqual(alarms.write(live, key, base), base)
            self.assertEqual(len(written), 6)

    def test_alarm_cleanup_cannot_replay_an_uncertain_threshold_restore(self):
        alarms = scenarios.bench_alarms
        self.args.image_level, self.args.cases = "21", ["A1", "A5"]
        baseline = records.load_baseline()
        _, plan, *_ = alarms.plan(self.args, baseline, tun.velocity.facts())
        self.assertEqual({s["key"] for s in plan["steps"] if not s.get("verify_only")},
                         {"profile.acceleration", "jog.speed"})
        step = next(s for s in plan["steps"] if s["key"] == alarms.THRESHOLD_KEY)
        live = alarms.Live(self.console, mock.Mock(), baseline, self.args, 5)
        with mock.patch.object(records, "use_drive"), mock.patch.object(records, "apply_write", side_effect=[
                dict(written=True, uncertain=False), dict(written=False, uncertain=True)]) as apply, \
                mock.patch.object(records, "readback", return_value=(8, {})):
            alarms.write(live, alarms.THRESHOLD_KEY, 8)
            with self.assertRaisesRegex(tun.probe.BenchError, "uncertain True"):
                alarms.write(live, alarms.THRESHOLD_KEY, 4000)
            result, = records.restore(self.console, dict(plan, steps=[step]))
        self.assertTrue(result["uncertain"])
        self.assertEqual([call.args[1]["target"] for call in apply.call_args_list], [8, 4000])

    def test_failed_alarm_setup_does_not_restore_untouched_fields(self):
        alarms = scenarios.bench_alarms
        self.args.image_level, self.args.cases = "21", ["A1"]
        live = alarms.Live(self.console, mock.Mock(), records.load_baseline(), self.args, 5)
        with mock.patch.object(tun.velocity, "io_words", return_value=[0] * 8), \
                mock.patch.object(tun.velocity, "write_field", side_effect=tun.probe.BenchError("lost")) as setter:
            with self.assertRaisesRegex(tun.probe.BenchError, "lost"):
                alarms.case_alarm(live, "A1", {})
        self.assertEqual([call.args[1:] for call in setter.call_args_list], [("io.y0", 1)])

    def test_cleanup_keeps_all_three_stops_but_cannot_repeat_an_unknown_clear(self):
        self.console.command.side_effect = [dict(ok=False, execution="unknown")] + [
            dict(ok=True, execution="acknowledged", outcome="observed")] * 3
        with self.assertRaises(tun.probe.BenchError):
            self.live.call("alarm-clear", address=4)
        with self.assertRaisesRegex(tun.probe.BenchError, "unconfirmed"):
            scenarios._stop_restore(self.console, self.live, self.live.run, dict(steps=[]), 5, owner=4)
        self.assertEqual([c.args[0] for c in self.console.command.call_args_list], ["alarm-clear"] + ["stop"] * 3)
        self.assertTrue(self.live.run.hold_selection)

    def test_lost_brake_release_cannot_reach_an_enable_or_setting(self):
        self.console.command.side_effect = TimeoutError("lost release")
        with self.assertRaises(TimeoutError):
            tun.brake_setup(self.live)
        self.assertEqual(self.live.action_unconfirmed, "motor-release")
        with self.assertRaises(tun.probe.BenchError):
            self.live.checked("enable", address=4)
        with self.assertRaises(tun.probe.BenchError):
            tun.write(self.live, "io.y0", 0)
        self.console.command.assert_called_once()

    def test_unconfirmed_stop_blocks_candidate_restore(self):
        self.console.command.return_value = dict(ok=False, execution="unknown")
        proof = dict(ok=True, admitted=True, rule="row", pin_known=True, pin_word=5, pin_operation_id=8)
        with mock.patch.object(tun, "baseline_value", return_value=5), mock.patch.object(
                tun, "restore_check", return_value=proof), mock.patch.object(tun, "write", return_value=1), \
                mock.patch.object(tun, "moves", side_effect=lambda live, *a: tun.prepared_stop(live)), \
                mock.patch.object(tun.velocity, "write_field") as write:
            with self.assertRaises(tun.probe.BenchError):
                tun.candidate_series(self.live, "filters.arrival-window", [1], 4, [])
            write.assert_not_called()

    def test_only_planned_err5_can_clear_and_reconcile_before_enable(self):
        stopped = dict(st(10, motion=tun.ALARM | tun.RELEASED, alarm=5), address=4)
        clear = dict(st(10, motion=tun.RELEASED), address=4)
        action = dict(ok=True, execution="acknowledged", outcome="observed")
        for allowed, alarm, drift, expected in ((False, 5, False, False), (True, 1, False, False),
                                                (True, 5, True, False), (True, 5, False, True)):
            self.console.command.reset_mock()
            self.console.command.return_value = dict(action, now_us=0)
            samples = [dict(stopped, alarm=alarm), stopped, dict(stopped, position_words=[0, 10 + drift]), clear]
            with mock.patch.object(tun.stops, "sample", side_effect=samples), mock.patch.object(tun.time, "sleep"), \
                    mock.patch.object(tun.probe, "observe_stopped"), mock.patch.object(tun.probe, "drive_reported_stopped",
                                                                                      return_value=True):
                if expected:
                    self.assertEqual(tun.recover_alarm(self.live, allowed)["alarm"], 5)
                else:
                    with self.assertRaises(tun.probe.BenchError):
                        tun.recover_alarm(self.live, allowed)
            writes = [c.args[0] for c in self.console.command.call_args_list if c.args[0] not in ("read-state", "bench")]
            self.assertEqual(writes, ["stop", "alarm-clear", "stop", "enable"] if expected else ["stop"])

    def test_return_needs_a_bounded_stopped_position_and_confirmed_forward_result(self):
        ok = observed_move()
        for here, terminal, allowed in ((2000, ok, True), (2001, ok, False), (-1, ok, False),
                                        (2000, dict(ok, execution="unknown"), False),
                                        (10, dict(ok=False, outcome="observation_limit"), False)):
            live = mock.Mock(address=4, samples=[], expected_profile=None)
            live.edges.return_value = ([], [])
            live.view.return_value = {"now_us": 100}
            live.read_state.side_effect = [dict(st(position), address=4, windows={"motion": [110, 120]})
                                           for position in (0, here, here, here, here, 0)]
            with mock.patch.object(tun, "headroom"), mock.patch.object(tun, "motion_ready"), \
                    mock.patch.object(tun, "recover_alarm", return_value={"alarm": 0}), \
                    mock.patch.object(tun, "reconcile", return_value=dict(stop="observation_limit", stopped=True)), \
                    mock.patch.object(tun, "relative", return_value=(terminal, [])) as move:
                if allowed:
                    self.assertEqual(tun.move_m(live)["returned_to"], 0)
                    self.assertEqual(move.call_args_list[-1].args[1], -2000)
                else:
                    with self.assertRaises(tun.probe.BenchError):
                        tun.move_m(live)
                    move.assert_called_once()

    def test_unknown_staging_skips_brake_watch_and_return(self):
        def move(live, steps, rpm):
            live.pending_write = "tuning move staging"
            return dict(execution="unknown"), []

        with mock.patch.object(tun, "headroom"), mock.patch.object(tun, "motion_ready"), \
                mock.patch.object(tun, "stopped_position", return_value=0), \
                mock.patch.object(self.live, "view", return_value={"now_us": 100}), \
                mock.patch.object(self.live, "read_state") as read, \
                mock.patch.object(tun, "relative", side_effect=move) as relative:
            with self.assertRaisesRegex(tun.probe.BenchError, "unconfirmed tuning move staging"):
                tun.move_m(self.live, watch_brake_s=3)
        read.assert_not_called()
        relative.assert_called_once()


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
