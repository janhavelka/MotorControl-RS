"""Wired bench 19 E1 (case E1S): the case plan, the image-wait admission, the
threshold table and the report-only verdicts (no port)."""
import sys
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import bench_input_starts as starts  # noqa: E402
import bench_probe as probe  # noqa: E402
import bench_scenarios as scenarios  # noqa: E402


class VersionLive:
    """Answers ``version`` with the given enable_wait_ms; records every call."""

    def __init__(self, wait):
        self.wait, self.calls = wait, []

    def checked(self, name, **kwargs):
        self.calls.append(name)
        reply = {"ok": True, "product": "MotorControl-RS", "protocol": 3, "outstanding_capacity": 10}
        if self.wait is not None:
            reply["enable_wait_ms"] = self.wait
        return reply


def trial(index, address, variant, delay_s, cls, low_us=None, high_us=None, outcome=None, **extra):
    t = {"index": index, "address": address, "variant": variant, "delay_s": delay_s, "class": cls,
         "outcome": outcome or {"moved": "attributed", "ignored": "no_start"}.get(cls)}
    if low_us is not None:
        t["after_ack_us"] = [low_us, high_us]
    t.update(extra)
    return t


class PlanTest(unittest.TestCase):
    def test_interrupt_restore_before_selection(self):
        from unittest.mock import patch
        from types import SimpleNamespace
        stage = {"drive": 4, "write": {"command": "motion-profile-stage",
                 "kwargs": {"host_args": ("100", "100", "60", "0", "5000", "0", "4")}}}
        other = {"drive": 1, "write": {"command": "io"}}
        live = SimpleNamespace(snapshots={}, timeout=5, console=None)
        original = [30, 100, 100, 60, 0, 5000]
        plan = dict(steps=[other, stage], admissible=True)
        with patch.object(starts.motion, "profile_snapshot", return_value=dict(
                original=original, current=original, address=4, closure_earliest_us=80)):
            starts.pin_interrupt_profile(live, plan)
        for flag in ("restore_unsettled", "write_execution_unknown"):
            profile = dict(original=original, current=original, address=4, closure_earliest_us=80)
            profile[flag] = True
            with patch.object(starts.motion, "profile_snapshot", return_value=profile), self.assertRaises(probe.BenchError):
                starts.pin_interrupt_profile(live, plan)
        original[5] = 123
        self.assertEqual(live.snapshots["interrupt"]["words"][-1], 5000)
        with patch.object(starts.records, "restore", return_value=[dict(restored=False, uncertain=True)]) as restore:
            with self.assertRaises(probe.BenchError):
                starts.restore_interrupt_profile(live, plan)
            self.assertEqual(restore.call_count, 1)
            self.assertEqual(restore.call_args.args[1]["steps"], [stage])
        with patch.object(starts.motion, "profile_snapshot", return_value=dict(
                original=original, current=original, address=4, closure_earliest_us=90)):
            with self.assertRaises(probe.BenchError):
                starts.pin_interrupt_profile(live, plan)

    def test_unsettled_cleanup_keeps_selection_through_ending_reads(self):
        from unittest.mock import Mock, patch
        run = scenarios._Run(dict(cases=[], drives=[dict(address=4, required_enabled=True)]), Mock())
        run.original = 1
        stage = {"drive": 4, "write": {"command": "motion-profile-stage"}}
        plan = dict(steps=[stage], admissible=True)
        pin = dict(address=4, pending=True, words=[30, 100, 100, 60, 0, 5000])
        self.assertEqual(scenarios._interrupt_cleanup(run, plan, pin)["steps"], [])
        target = run.fields[(4, "profile.target", None)]
        self.assertTrue(target["uncertain"])
        self.assertIsNone(target["ending"])
        console = Mock(synchronized=True)
        console.command.return_value = {"ok": False}
        with patch.object(starts.records, "outputs_off", return_value={"outputs_off": True, "view": {}}), \
                patch.object(starts.records, "use_drive") as select:
            scenarios._finish(console, run, 5)
            select.assert_not_called()
        self.assertEqual([c.args[0] for c in console.command.call_args_list], ["read-state", "io"])
        self.assertFalse(run.drives[0]["stopped"])
        pin["pending"] = False
        scenarios._interrupt_cleanup(run, plan, pin)
        self.assertEqual(target["ending"], [0, 5000])
        self.assertTrue(target["restored"])
        self.assertFalse(run.hold_selection)

    def test_interrupted_trial_abort_cleanup(self):
        from unittest.mock import Mock, patch
        live = Mock(timeout=5)
        live.console.synchronized = True
        live.call.return_value = {"ok": False, "outcome": "unknown"}
        with patch.object(starts, "restore_interrupt_profile") as restore, \
                patch.object(probe, "observe_stopped") as observe:
            with self.assertRaises(probe.BenchError):
                starts.settle_interrupt(live, {}, {})
            live.call.assert_called_once_with("stop", stop_policy="fast", address=4)
            restore.assert_not_called()
            live.call.return_value = {"ok": True, "execution": "acknowledged", "outcome": "observed"}
            observe.side_effect = probe.BenchError("running")
            with self.assertRaises(probe.BenchError):
                starts.settle_interrupt(live, {}, {})
            restore.assert_not_called()
            observe.side_effect = None
            with patch.object(starts.stops, "sample", return_value={"position_words": [0, 7]}):
                trial = {}
                live.console.wait.side_effect = [{"execution": "acknowledged"}, {"execution": "unknown"}]
                starts.settle_interrupt(live, {}, trial, [("original", Mock(operation_id=7)),
                                                        ("interrupt", Mock(operation_id=9))])
                self.assertEqual(trial["interrupt"]["execution"], "unknown")
                self.assertEqual(trial["original"]["execution"], "acknowledged")
                self.assertEqual(trial["release_ids"], [9, 7])
                self.assertEqual([c.kwargs["operation_id"] for c in live.checked.call_args_list], [9, 7])
            observe.assert_called_with(live.console, address=4, timeout_s=5, stable=True)
            restore.assert_called_once_with(live, {})

    def test_outer_cleanup_does_not_restore_after_lost_stop(self):
        from unittest.mock import Mock, patch
        console = Mock()
        run = Mock(hold_selection=False)
        good = {"ok": True, "execution": "acknowledged", "outcome": "observed"}
        console.command.side_effect = [good, {"ok": False, "execution": "unknown"}, good]
        with patch.object(starts.records, "restore") as restore, self.assertRaises(probe.BenchError):
            scenarios._stop_restore(console, Mock(), run, {}, 5)
        self.assertEqual([c.args[0] for c in console.command.call_args_list], ["stop"] * 3)
        self.assertEqual([c.kwargs["address"] for c in console.command.call_args_list], [1, 2, 4])
        self.assertTrue(run.hold_selection)
        restore.assert_not_called()

    def test_cleanup_stop_transport_exception_holds_selection(self):
        from unittest.mock import Mock, patch
        console = Mock()
        run = Mock(hold_selection=False)
        console.command.side_effect = probe.BenchError("lost reply")
        with patch.object(starts.records, "restore") as restore, self.assertRaises(probe.BenchError):
            scenarios._stop_restore(console, Mock(), run, {}, 5)
        console.command.assert_called_once_with("stop", stop_policy="fast", address=1, timeout_s=5)
        self.assertTrue(run.hold_selection)
        restore.assert_not_called()

    def test_interrupt_admission_alone_never_proves_effect(self):
        detail = {"runs": 1, "trials": [{"interrupt_accepted": True}]}
        for case in ("I1", "I3", "I4"):
            for verdict, _ in starts.case_verdicts(case, detail, None).values():
                self.assertNotEqual(verdict, "PASS")

    def test_case_shape(self):
        case = starts.CASES["E1S"]
        self.assertEqual(case["kind"], "enable-wait")
        self.assertEqual(case["drives"], (2, 4))
        self.assertEqual(case["variants"], ("released", "enabled"))
        self.assertEqual(min(case["delays_s"]), 0.2)
        self.assertEqual(max(case["delays_s"]), 1.0)
        self.assertEqual(starts.case_states(case), ["NA2-rel", "NA-rel"])
        for address in case["drives"]:
            self.assertIn(starts.E1S_STATES[address], case["states"])
        self.assertIn("enable-wait", starts.RUNNERS)

    def test_drive_two_state_starts_drive_two_alone(self):
        state = starts.STATES["NA2-rel"]
        self.assertEqual(state["x0"], {1: 0, 2: 7, 4: 0})
        self.assertEqual(state["members"], [2])
        self.assertFalse(state["group"])

    def test_write_list_covers_both_drives_profiles(self):
        keys = {(w["drive"], w["key"]) for w in starts.write_list(["E1S"])}
        for address in (2, 4):
            self.assertIn((address, "io.x0"), keys)
            for key in starts.stops.PROFILE_KEYS:
                self.assertIn((address, key), keys)
        self.assertFalse(any(drive == 1 and key in starts.stops.PROFILE_KEYS for drive, key in keys))

    def test_every_case_has_an_assertion(self):
        self.assertEqual(set(starts.CASES) - set(scenarios.STARTS_ASSERTIONS), set())


class AdmissionTest(unittest.TestCase):
    def test_image_wait_at_or_below_the_smallest_delay_is_admitted(self):
        case = starts.CASES["E1S"]
        for wait in (100, 200):
            live = VersionLive(wait)
            self.assertEqual(starts.enable_wait_admission(live, case), wait)
            self.assertEqual(live.calls, ["version"])

    def test_longer_or_missing_wait_refuses_before_any_write(self):
        case = starts.CASES["E1S"]
        for wait in (201, 1000, None, "200"):
            with self.subTest(wait=wait):
                live = VersionLive(wait)
                with self.assertRaises(probe.BenchError):
                    starts.enable_wait_admission(live, case)
                self.assertEqual(live.calls, ["version"])
        narrowed = dict(case, delays_s=(0.5, 0.6))
        self.assertEqual(starts.enable_wait_admission(VersionLive(500), narrowed), 500)
        with self.assertRaises(probe.BenchError):
            starts.enable_wait_admission(VersionLive(501), narrowed)


class TableTest(unittest.TestCase):
    def test_brackets_per_drive_and_variant(self):
        trials = [trial(1, 2, "released", 0.3, "ignored", 299_000, 301_000),
                  trial(2, 2, "released", 0.6, "ignored", 598_000, 602_000),
                  trial(3, 2, "released", 0.7, "moved", 699_000, 701_500),
                  trial(4, 2, "released", 0.9, "moved", 898_000, 902_000),
                  trial(5, 4, "enabled", 0.2, "moved", 199_000, 201_000),
                  trial(6, 4, "enabled", 0.4, "other", 399_000, 401_000, outcome="indeterminate")]
        table = starts.enable_wait_table(trials)
        row = table["2 released"]
        self.assertEqual((row["latest_ignored_ms"], row["earliest_moved_ms"]), (598.0, 701.5))
        self.assertTrue(row["ordered"])
        self.assertEqual(row["trials"][2]["after_ack_ms"], [699.0, 701.5])
        enabled = table["4 enabled"]
        self.assertEqual((enabled["latest_ignored_ms"], enabled["earliest_moved_ms"], enabled["other"]), (None, 201.0, 1))
        self.assertTrue(enabled["ordered"])

    def test_refused_or_untimed_trials_do_not_bound_the_threshold(self):
        trials = [trial(1, 2, "released", 0.2, "ignored", refused="arm refused enable_settling"),
                  trial(2, 2, "released", 0.3, "moved", 299_000, 301_000, refused="trigger refused")]
        row = starts.enable_wait_table(trials)["2 released"]
        self.assertEqual((row["latest_ignored_ms"], row["earliest_moved_ms"], row["other"]), (None, None, 2))

    def test_overlap_is_not_ordered(self):
        trials = [trial(1, 4, "released", 0.6, "ignored", 640_000, 650_000),
                  trial(2, 4, "released", 0.5, "moved", 500_000, 520_000)]
        self.assertFalse(starts.enable_wait_table(trials)["4 released"]["ordered"])


class VerdictTest(unittest.TestCase):
    LEVELS = ["controller-timestamped", "drive-reported"]

    def verdicts(self, trials, stopped_early=None):
        detail = {"trials": trials, "table": starts.enable_wait_table(trials)}
        return starts.enable_wait_verdicts(detail, self.LEVELS, stopped_early)

    def test_report_only_pass(self):
        v = self.verdicts([trial(1, 2, "released", 0.3, "ignored", 299_000, 301_000),
                           trial(2, 2, "released", 0.9, "moved", 899_000, 901_000)])
        self.assertEqual(v["controller-timestamped"][0], "PASS")
        self.assertEqual(v["drive-reported"][0], "PASS")
        self.assertIn("2 released (299.0, 901.0] ms", v["drive-reported"][1])

    def test_not_run_fail_and_indeterminate(self):
        self.assertEqual(starts.enable_wait_verdicts({}, self.LEVELS, None)["drive-reported"][0], "NOT RUN")
        for bad in ({"outcome": "second_start"}, {"outcome": "unattributed_motion"}, {"outcome": "drive_fault"},
                    {"continued_motion": [2]}):
            with self.subTest(bad=bad):
                t = trial(1, 2, "released", 0.5, "other", 499_000, 501_000, **bad)
                self.assertEqual(self.verdicts([t])["drive-reported"][0], "FAIL")
        refused = self.verdicts([trial(1, 2, "released", 0.5, "other", refused="arm refused enable_settling")])
        self.assertEqual(refused["controller-timestamped"][0], "indeterminate")
        open_ = self.verdicts([trial(1, 2, "released", 0.5, "other", 499_000, 501_000, outcome="indeterminate")])
        self.assertEqual(open_["controller-timestamped"][0], "PASS")
        self.assertEqual(open_["drive-reported"][0], "indeterminate")
        overlap = self.verdicts([trial(1, 4, "released", 0.6, "ignored", 640_000, 650_000),
                                 trial(2, 4, "released", 0.5, "moved", 500_000, 520_000)])
        self.assertEqual(overlap["drive-reported"][0], "indeterminate")
        early = self.verdicts([trial(1, 2, "released", 0.9, "moved", 899_000, 901_000)], "stopped after trial 1")
        self.assertEqual(early["drive-reported"], ("indeterminate", "stopped after trial 1"))

    def test_case_verdicts_routes_the_case(self):
        trials = [trial(1, 2, "released", 0.9, "moved", 899_000, 901_000)]
        v = starts.case_verdicts("E1S", {"trials": trials, "table": starts.enable_wait_table(trials)}, None)
        self.assertEqual(set(v), set(self.LEVELS))
        self.assertEqual(v["drive-reported"][0], "PASS")


class RefusedSessionTest(unittest.TestCase):
    def test_member_and_stages_survive_release(self):
        for during_stage in (True, False):
            live = Mock(current="NB", snapshots={"memory_three_armed": True})
            live.call.return_value = {"ok": True, "refused_address": 0}
            members = [dict(address=1, staged=True, stage_operation_id=31, stage_execution="acknowledged"),
                       dict(address=4, staged=not during_stage, stage_operation_id=32,
                            stage_execution="not_transmitted" if during_stage else "acknowledged")]
            refused = dict(operation_id=30, phase="done" if during_stage else "armed", members=members,
                           isolation=dict(admitted=False, row="L4", address=4, reason="start_speed_relation"))
            armed = refused if during_stage else dict(phase="armed", members=members)
            with self.subTest(during_stage=during_stage), patch.object(starts, "require_headroom"), \
                    patch.object(starts, "group_reference", return_value={}), patch.object(starts, "line_check"), \
                    patch.object(starts, "arm", return_value=(30, armed)), \
                    patch.object(starts, "wait_phase", return_value=refused), \
                    patch.object(starts, "finish_session", return_value={"release": True}) as finish:
                trial = starts.armed_trial(live, "absolute", 500, 20, group=True, settle=False)
                finish.assert_called_once_with(live, 30)
                self.assertIn("refused", trial)
                self.assertEqual(trial["refused_session"], refused)
                if not during_stage:
                    self.assertEqual(trial["isolation"]["address"], 4)


class HeadroomTest(unittest.TestCase):
    def test_trials_refuse_without_headroom(self):
        class Budget:
            max_bytes, max_records, exhausted = 64 * 1024 * 1024, 200000, False
            bytes, records = 62 * 1024 * 1024, 1000  # 2 MiB left: below one trial and the restoration.

        class Live:
            console = type("Console", (), {"evidence_budget": Budget()})()
            record = {}

            def __getattr__(self, name):
                raise AssertionError("traffic before the headroom check: " + name)
        live = Live()
        with self.assertRaisesRegex(probe.BenchError, "evidence headroom .*no further trial"):
            starts.armed_trial(live, "relative", 500, 20)
        with self.assertRaisesRegex(probe.BenchError, "evidence headroom"):
            starts.unarmed_pulse(live, "mosfet1", 20, [])
        self.assertEqual(live.record, {})
        Budget.bytes = 1024
        starts.require_headroom(live)  # Enough left.


if __name__ == "__main__":
    unittest.main()
