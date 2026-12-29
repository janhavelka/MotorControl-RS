"""Wired bench 18 link-loss harness: the watchdog reading of a silent window,
a finite move across a controller fault, the item 4 pulse credit rule, the R0
refusal check, the owner pull cases (loss and return brackets, prompt 16
step 5 and F4, verdicts, owner gating) and the scenario record of every case
(no port)."""
import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import bench_link as link  # noqa: E402
import bench_records as records  # noqa: E402


def sample(motion=1, position=0, speed=0, alarm=0):
    return {"motion": motion, "alarm": alarm, "speed": speed, "inputs": 0, "outputs": 0,
            "position_words": [(position >> 16) & 0xFFFF, position & 0xFFFF]}


class WatchdogTests(unittest.TestCase):
    def test_running_window_reports_travel(self):
        a = link.watchdog_answer(10, sample(motion=link.RUNNING | 1, position=24000, speed=120), sample(position=0))
        self.assertEqual((a["answer"], a["travel"]), ("running", 24000))

    def test_soft_limit_stop_is_not_a_watchdog(self):
        a = link.watchdog_answer(60, sample(motion=link.SOFT_POSITIVE | link.HOMED | 1, position=150500), sample())
        self.assertEqual(a["answer"], "stopped_at_soft_limit")

    def test_plain_stop_and_unreadable(self):
        self.assertEqual(link.watchdog_answer(30, sample(motion=1, position=9000), sample())["answer"], "stopped")
        self.assertEqual(link.watchdog_answer(30, None, sample())["answer"], "unreadable")


class MoveOutcomeTests(unittest.TestCase):
    def test_completed_within_tolerance(self):
        o = link.move_outcome(100, 10000, [sample(motion=link.RUNNING, position=3000, speed=60), sample(position=10101)])
        self.assertEqual(o["class"], "completed")
        self.assertTrue(o["moving_after_fault"])

    def test_short_running_fault_and_unreadable(self):
        self.assertEqual(link.move_outcome(0, 12000, [sample(position=4000)])["class"], "stopped_short")
        self.assertEqual(link.move_outcome(0, 12000, [sample(motion=link.RUNNING, position=4000, speed=60)])["class"],
                         "still_running")
        self.assertEqual(link.move_outcome(0, 12000, [sample(position=4000, alarm=5)])["class"], "drive_fault")
        self.assertEqual(link.move_outcome(None, 12000, [sample()])["class"], "unreadable")
        self.assertEqual(link.move_outcome(0, 12000, [None])["class"], "unreadable")


class PulseCreditTests(unittest.TestCase):
    def test_completion_means_no_detected_pulse(self):
        self.assertEqual(link.pulse_credit({"class": "completed"}, True, True)["verdict"], "no_pulse_detected")

    def test_short_stop_is_credited_only_with_every_cause_excluded(self):
        short = {"class": "stopped_short"}
        self.assertEqual(link.pulse_credit(short, True, True)["verdict"], "pulse_credited")
        self.assertEqual(link.pulse_credit(short, False, True)["verdict"], "indeterminate")
        self.assertEqual(link.pulse_credit(short, True, False)["verdict"], "indeterminate")
        self.assertEqual(link.pulse_credit({"class": "drive_fault"}, True, True)["verdict"], "indeterminate")


class RefusalTests(unittest.TestCase):
    rows = [{"name": "marker read", "ok": False, "result": "marker_setter_unavailable", "reason": None,
             "frames": [7, 7]},
            {"name": "factory restore begin", "ok": False, "result": "unavailable",
             "reason": "recommissioning_unavailable", "frames": [7, 7]}]

    def test_named_refusals_with_no_frame_pass(self):
        self.assertTrue(link.refusals_pass(self.rows))

    def test_a_frame_or_another_reason_fails(self):
        framed = [dict(self.rows[0], frames=[7, 8]), self.rows[1]]
        other = [self.rows[0], dict(self.rows[1], reason="busy")]
        self.assertFalse(link.refusals_pass(framed))
        self.assertFalse(link.refusals_pass(other))
        self.assertFalse(link.refusals_pass(self.rows[:1]))


class InterlockTests(unittest.TestCase):
    """A reset or reflash case refuses to start when before_flash_check fails
    (a trigger function 7-17 assigned, a drive moving or unreadable)."""

    def test_failed_check_raises_before_any_fault(self):
        live = SimpleNamespace(console=None, timeout=1.0, detail={})
        failing = {"verdict": "FAIL", "rows": [{"address": 1, "problems": ["input function 7-17 assigned: [7, 2, 3, 0]"]}]}
        original = records.before_flash_check
        records.before_flash_check = lambda console, timeout_s: failing
        try:
            with self.assertRaises(link.probe.BenchError):
                link.interlock(live, "before")
            self.assertEqual(live.detail["interlock"]["before"], failing)
            records.before_flash_check = lambda console, timeout_s: {"verdict": "PASS", "rows": []}
            self.assertEqual(link.interlock(live, "w1")["verdict"], "PASS")
        finally:
            records.before_flash_check = original


def row(ok, start, end):
    return {"ok": ok, "start_us": start, "end_us": end}


class LinkBracketTests(unittest.TestCase):
    rows = [row(True, 0, 10_000), row(True, 250_000, 260_000), row(False, 500_000, 600_000),
            row(False, 900_000, 1_000_000), row(True, 1_200_000, 1_210_000)]

    def test_loss_and_return_are_bracketed(self):
        b = link.link_bracket(self.rows)
        self.assertTrue(b["lost"] and b["returned"] and b["bracketed"])
        self.assertEqual(b["loss_us"], [260_000, 600_000])
        self.assertEqual(b["return_us"], [900_000, 1_210_000])
        self.assertEqual(b["duration_ms"], [300.0, 950.0])

    def test_order_and_untimed_rows_do_not_matter(self):
        shuffled = list(reversed(self.rows)) + [{"ok": False, "start_us": None, "end_us": None}]
        self.assertEqual(link.link_bracket(shuffled), link.link_bracket(self.rows))

    def test_no_loss_no_return_and_no_earlier_answer(self):
        self.assertFalse(link.link_bracket(self.rows[:2])["lost"])
        self.assertFalse(link.link_bracket([])["bracketed"])
        open_ = link.link_bracket(self.rows[:4])
        self.assertTrue(open_["lost"])
        self.assertFalse(open_["returned"] or open_["bracketed"])
        self.assertEqual(open_["loss_us"], [260_000, 600_000])
        first = link.link_bracket(self.rows[2:])
        self.assertTrue(first["returned"])
        self.assertFalse(first["bracketed"])  # No answered request before the loss.
        self.assertEqual(first["loss_us"][0], None)

    def test_failure_rows_take_only_unanswered_transmitted_evidence(self):
        terminal = {"failure_evidence": {"tx_accepted": True, "received_length": 0, "attempted_us": 5, "delivered_us": 9},
                    "stop_failure_evidence": {"tx_accepted": True, "received_length": 8, "attempted_us": 20},
                    "write_evidence": {"tx_accepted": True, "received_length": 0, "earliest_us": 30, "latest_us": 40}}
        self.assertEqual(link.failure_rows(terminal), [{"ok": False, "start_us": 5, "end_us": 9,
                                                         "source": "failure_evidence"}])
        self.assertEqual(link.failure_rows(terminal, ("write_evidence",))[0]["start_us"], 30)
        self.assertEqual(link.failure_rows({"failure_evidence": {"tx_accepted": False, "received_length": 0}}), [])
        self.assertEqual(link.failure_rows(None), [])

    def test_no_reply_evidence_has_no_start_and_does_not_reorder_the_bracket(self):
        # 7 December L2: the failed poll's evidence has earliest_us 0 (no reply). Ordered by
        # that 0 it sorted before every read and the bracket came out [None, ...] / [0, ...].
        terminal = {"failure_evidence": {"tx_accepted": True, "received_length": 0, "earliest_us": 0,
                                         "latest_us": 0, "delivered_us": 700_000}}
        rows = link.failure_rows(terminal)
        self.assertEqual(rows[0]["start_us"], None)
        self.assertEqual(link.link_bracket(self.rows + rows), link.link_bracket(self.rows))


def failed_stop(**extra):
    """A stop record that bench_alarms.stop_eligible admits (explicit, failed, transmitted)."""
    return {"action_kind": "stop", "address": link.OWNER, "ok": False, "state": "failed", "execution": "unknown",
            "completion": "not_observed", "write_evidence": {"tx_accepted": True}, **extra}


class Step5Tests(unittest.TestCase):
    def test_branch_selection(self):
        self.assertEqual(link.step5_action(True, "moving"), "release")
        self.assertEqual(link.step5_action(False, "moving"), "stop_now")
        self.assertEqual(link.step5_action(True, "stopped"), "reconcile")
        self.assertEqual(link.step5_action(False, "stopped"), "reconcile")
        for branch in ("unavailable", "running", "unsettled"):
            self.assertEqual(link.step5_action(True, branch), "end")

    def test_record_and_fresh_reads_choose_the_action(self):
        moving = [sample(motion=link.RUNNING | 1, position=1000, speed=60), sample(motion=link.RUNNING | 1, position=1200,
                                                                                 speed=60)]
        stopped = [sample(position=1200), sample(position=1200)]
        eligible = link.alarms.stop_eligible(failed_stop(), link.OWNER)
        self.assertTrue(eligible)
        self.assertEqual(link.step5_action(eligible, link.alarms.fresh_branch(moving)), "release")
        self.assertEqual(link.step5_action(eligible, link.alarms.fresh_branch(stopped)), "reconcile")
        self.assertEqual(link.step5_action(eligible, link.alarms.fresh_branch([None, moving[1]])), "end")
        not_sent = link.alarms.stop_eligible(failed_stop(write_evidence={"tx_accepted": False}), link.OWNER)
        self.assertEqual(link.step5_action(not_sent, link.alarms.fresh_branch(moving)), "stop_now")

    def live(self):
        calls = []
        return SimpleNamespace(calls=calls, call=lambda name, **kw: calls.append((name, kw)) or {"ok": True},
                               mark=lambda *a, **k: None), calls

    def test_a_confirmed_stop_needs_no_action(self):
        live, calls = self.live()
        out = link.step5(live, {"stop": {"ok": True}, "stop_id": 9}, [sample(), sample()], "stopped")
        self.assertEqual(out["action"], "none")
        self.assertEqual(calls, [("release", {"operation_id": 9})])

    def test_unavailable_ends_live_work_without_traffic(self):
        live, calls = self.live()
        with self.assertRaises(link.probe.BenchError):
            link.step5(live, {"stop": failed_stop(), "stop_id": 9}, [None, None], "unavailable")
        self.assertEqual(calls, [])

    def test_stopped_reconciles_then_enables_and_checks(self):
        live, _ = self.live()
        seen = []
        with mock.patch.object(link.alarms, "stop_branch", lambda lv, trial: seen.append(("stop", trial)) or
                               {"stop_fast": "completed", "stopped": True}), \
                mock.patch.object(link, "enable_if_released", lambda lv: seen.append(("enable",)) or {"ok": True}), \
                mock.patch.object(link.alarms, "check_move", lambda lv, steps: seen.append(("check", steps)) or
                                  {"ok": True, "delta": steps}):
            out = link.step5(live, {"stop": failed_stop(), "stop_id": 9}, [sample(), sample()], "stopped")
        self.assertEqual(out["action"], "reconcile")
        self.assertEqual(seen, [("stop", {"stop_id": 9, "branch": "stopped"}), ("enable",), ("check", link.CHECK_STEPS)])
        self.assertEqual(link.f4_verdict(out | {"stop": failed_stop()}, False)[0], "PASS")

    def test_eligible_and_moving_runs_the_release_sequence(self):
        live, _ = self.live()
        with mock.patch.object(link.alarms, "release_sequence", lambda lv, trial: {"trial": trial}):
            out = link.step5(live, {"stop": failed_stop(), "stop_id": 9}, [sample(), sample()], "moving")
        self.assertEqual((out["action"], out["step5"]), ("release", {"trial": {"stop_id": 9, "branch": "moving"}}))


class F4VerdictTests(unittest.TestCase):
    release = {"release": {"ok": True}, "enable_refused": {"result": "axis_conflict"},
               "alarm_clear_refused": {"result": "axis_conflict"}, "stopped": True, "check_move": {"delta": 200}}

    def f4(self, action, step5=None, stop=None):
        return {"stop": stop or failed_stop(), "action": action, "eligible": action == "release", "branch": "moving",
                "step5": step5 or {}}

    def test_missed_absent_refused_and_confirmed(self):
        self.assertEqual(link.f4_verdict(self.f4("release"), True), ("NOT RUN", link.PULL_MISSED))
        self.assertEqual(link.f4_verdict(None, False)[0], "NOT RUN")
        self.assertEqual(link.f4_verdict({"stop": {"refused": "busy"}}, False)[0], "indeterminate")
        verdict, reason = link.f4_verdict({"stop": {"ok": True}, "action": "none"}, False)
        self.assertEqual(verdict, "indeterminate")
        self.assertIn("NOT REPRODUCED", reason)

    def test_release_needs_every_documented_step(self):
        self.assertEqual(link.f4_verdict(self.f4("release", self.release), False)[0], "PASS")
        enabled = dict(self.release, enable_refused={"result": None, "ok": True})
        self.assertEqual(link.f4_verdict(self.f4("release", enabled), False)[0], "FAIL")
        short = dict(self.release, check_move={"delta": 150})
        self.assertEqual(link.f4_verdict(self.f4("release", short), False)[0], "FAIL")

    def test_stop_now_reconcile_and_unavailable(self):
        self.assertEqual(link.f4_verdict(self.f4("stop_now", {"stopped": True}), False)[0], "PASS")
        self.assertEqual(link.f4_verdict(self.f4("stop_now", {"stopped": False}), False)[0], "FAIL")
        self.assertEqual(link.f4_verdict(self.f4("reconcile", {"stopped": True, "check_move": {"delta": 199}}), False)[0],
                         "FAIL")
        self.assertEqual(link.f4_verdict(self.f4("end"), False)[0], "indeterminate")
        verdict, reason = link.f4_verdict({"stop": failed_stop(), "stop_id": 9}, False)  # The link never returned.
        self.assertEqual(verdict, "indeterminate")
        self.assertIn("step 5 not reached", reason)


class LinkVerdictTests(unittest.TestCase):
    bracket = link.link_bracket(LinkBracketTests.rows)

    def test_pull_missed_and_unbracketed(self):
        self.assertEqual(link.link_verdict(True, self.bracket, []), ("NOT RUN", link.PULL_MISSED))
        self.assertEqual(link.link_verdict(False, link.link_bracket(LinkBracketTests.rows[:4]), [])[0], "FAIL")
        self.assertEqual(link.link_verdict(False, None, [])[0], "FAIL")

    def test_every_check_must_hold(self):
        self.assertEqual(link.link_verdict(False, self.bracket, [("a", True), ("b", True)])[0], "PASS")
        verdict, reason = link.link_verdict(False, self.bracket, [("a", True), ("drive 4 stopped", False)])
        self.assertEqual(verdict, "FAIL")
        self.assertIn("failed: drive 4 stopped", reason)

    def test_sent_counts_the_end_stop_once_plus_planned_stops(self):
        self.assertEqual(link.sent_verdict(True, {}, 1)[0], "NOT RUN")
        self.assertEqual(link.sent_verdict(False, None, 1)[0], "indeterminate")
        self.assertEqual(link.sent_verdict(False, {"4:normal": 1, "4:fast": 1, "1:fast": 3}, 1)[0], "PASS")
        self.assertEqual(link.sent_verdict(False, {"4:normal": 1, "4:fast": 1}, 0)[0], "FAIL")
        self.assertEqual(link.sent_verdict(False, {}, 0)[0], "PASS")  # End stop held and never sent.

    def test_ending_needs_stopped_enabled_alarm_free_and_restored(self):
        good = [{"address": a, "stopped": True, "alarm": False, "enabled": True} for a in link.DRIVES]
        field = {"drive": 4, "key": "jog.speed", "restored": True, "uncertain": False}
        self.assertTrue(link.ending_ok(good, [field])[0])
        self.assertFalse(link.ending_ok([], [field])[0])
        self.assertFalse(link.ending_ok(good[:2] + [dict(good[2], enabled=False)], [field])[0])
        self.assertFalse(link.ending_ok(good, [dict(field, uncertain=True)])[0])


class L4CleanupTests(unittest.TestCase):
    def test_group_cleanup_pins_every_member_and_holds_on_a_lost_stop(self):
        def session(folder, label, live, work, *, stop, **kwargs):
            try:
                work(live.console)
            except BaseException:
                stop(live)
                raise

        for lost in (False, True):
            live = mock.Mock(detail={}, snapshots={}, timeout=1.0, stop_unconfirmed=False)
            live.console.synchronized = True
            log = []

            def call(name, *, address, **kwargs):
                log.append((name, address))
                if lost and address == 2:
                    raise link.probe.BenchError("lost")
                return dict(ok=True, outcome="observed", execution="acknowledged")

            live.console.command.side_effect = call
            with self.subTest(lost=lost), mock.patch.object(link, "session", session), \
                    mock.patch.object(link, "baseline_before"), mock.patch.object(link.velocity, "headroom"), \
                    mock.patch.object(link.multi, "require_closed_profile"), mock.patch.object(link, "_finish") as finish, \
                    mock.patch.object(link.multi, "pin_original", side_effect=lambda live, a: log.append(("pin", a))), \
                    mock.patch.object(link, "group_begin", side_effect=lambda *args: log.append(("group",))), \
                    mock.patch.object(link.probe, "observe_stopped"), \
                    mock.patch.object(link.multi, "restore_original", side_effect=lambda live, a: log.append(("restore", a))):
                if lost:
                    with self.assertRaises(link.probe.BenchError):
                        link.case_l4(None, live)
                else:
                    link.case_l4(None, live)
                expected = [("pin", a) for a in link.DRIVES] + [("group",)] + [("stop", a) for a in link.DRIVES]
                self.assertEqual(log, expected + ([] if lost else [("restore", a) for a in link.DRIVES]))
                self.assertEqual(live.detail["cleanup_stops"], {1: True, 2: not lost, 4: True})
                self.assertEqual(live.snapshots["cleanup_stops"][2] is None, lost)
                self.assertEqual(finish.called, not lost)
                self.assertEqual(live.run.hold_selection, lost)

    def test_lost_failure_policy_stop_survives_summary(self):
        terminal = link.group_summary(dict(members=[dict(address=4, stop_operation_id=8, stop_execution="unknown")]))
        live = mock.Mock(detail=dict(last_trial=dict(terminal=terminal)), timeout=1.0)
        with self.assertRaises(link.probe.BenchError):
            link.multi.finish_profiles(live)
        self.assertTrue(live.run.hold_selection)
        link.multi.prepared_stops(live)
        self.assertEqual([c.kwargs["address"] for c in live.call.call_args_list], [1, 2])


class U1Tests(unittest.TestCase):
    before = {"now_us": 50_000_000, "host_s": 1000.0}
    completed = {"class": "completed"}
    ending = (True, "ending ok")

    def test_board_reset_from_the_controller_clock(self):
        self.assertFalse(link.board_reset(self.before, {"now_us": 64_100_000, "host_s": 1014.0}))
        self.assertTrue(link.board_reset(self.before, {"now_us": 3_000_000, "host_s": 1014.0}))
        self.assertIsNone(link.board_reset(None, {"now_us": 1, "host_s": 1.0}))

    def test_missed_pull(self):
        out = link.u1_verdicts({"missed": True}, self.ending)
        self.assertEqual({v[0] for v in out.values()}, {"NOT RUN"})
        self.assertIn("COM13 stayed", out["drive-reported"][1])

    def test_continuous_clock_and_intact_result_pass(self):
        u1 = {"missed": False, "reset": False, "outcome": self.completed, "operation_id": 12,
              "inherited": {"type": "move", "ok": True, "state": "succeeded", "operation_id": 12},
              "result": {"ok": True, "pending": False, "outcome": "completed", "completion": "observed"}}
        out = link.u1_verdicts(u1, self.ending)
        self.assertEqual((out["drive-reported"][0], out["controller-timestamped"][0]), ("PASS", "PASS"))
        # 7 December: the move's terminal line reaches the session after the reconnect.
        self.assertIn("not delivered", link.u1_verdicts(dict(u1, inherited=None), self.ending)
                      ["controller-timestamped"][1])
        self.assertEqual(link.u1_verdicts(dict(u1, result={"ok": True, "pending": True}), self.ending)
                         ["controller-timestamped"][0], "FAIL")
        self.assertEqual(link.u1_verdicts(dict(u1, outcome={"class": "stopped_short"}), self.ending)
                         ["drive-reported"][0], "FAIL")

    def test_a_restart_is_recorded_not_claimed(self):
        out = link.u1_verdicts({"missed": False, "reset": True, "outcome": self.completed}, self.ending)
        self.assertEqual(out["drive-reported"][0], "PASS")
        self.assertEqual(out["controller-timestamped"][0], "FAIL")
        self.assertIn("not case A", out["controller-timestamped"][1])
        self.assertEqual(link.u1_verdicts({"missed": False, "reset": None, "outcome": self.completed}, self.ending)
                         ["controller-timestamped"][0], "FAIL")


class OwnerCaseTests(unittest.TestCase):
    def test_owner_lines(self):
        self.assertEqual(link.owner_line("L1"), "PULL NOW: drive 4's RS485 plug, hold 10 s, then reconnect")
        self.assertEqual(link.owner_line("L4"), "PULL NOW: the RS485 trunk at the controller, hold 5 s, then reconnect")
        self.assertEqual(link.owner_line("U1"), "PULL NOW: the controller's USB cable, hold 10 s, then reconnect")
        self.assertEqual({c for c, v in link.CASES.items() if v.get("owner")}, set(link.PULLS))

    def test_bounds(self):
        self.assertEqual(link.move_s(20000, 60), 20.0)
        self.assertLessEqual(link.LINK_VELOCITY_MS, 12000)  # The console's longest run.
        self.assertGreaterEqual(link.LINK_VELOCITY_MS / 1000, link.PULLS["L1"][1])
        self.assertEqual(link.LINK_JOG[1:], link.JOG[1:])
        for cid in ("L3", "L4", "U1"):
            self.assertGreaterEqual(link.move_s(*link.MOVES[cid]), 2 * link.PULLS[cid][1], cid)


class PlanTests(unittest.TestCase):
    def args(self, case, **extra):
        values = dict(case=case, port="COM13", image_level="18", windows=[10.0, 30.0, 60.0], esptool="esptool.exe",
                      flash_dir=Path("flash"), owner_present=False)
        return SimpleNamespace(**{**values, **extra})

    def record(self, case, **extra):
        return link.scenario_record(self.args(case, **extra), {"path": "i", "sha256": "A" * 64}, "c",
                                    records.load_baseline())

    def test_motion_including_l1_check_move_needs_independent_drive_four_evidence(self):
        for case in (*link.MOVES, "L1"):
            self.assertIn("activation", self.record(case, owner_present=True)["bounds"]["position_hold"])
        for case in ("W1", "W3", "PR", "RV", "L2"):
            self.assertNotIn("position_hold", self.record(case, owner_present=True)["bounds"])
        self.assertNotIn("position_hold", self.record("L1")["bounds"])

    def test_every_case_has_a_valid_record_and_an_admissible_plan(self):
        baseline = records.load_baseline()
        image = {"path": "image.bin", "sha256": "A" * 64}
        for case in link.CASES:
            self.assertIn(case, link.EXPOSURE)
            for present in (False, True):
                record = link.scenario_record(self.args(case, owner_present=present), image, "commit", baseline)
                data = {"schema": records.SCENARIO_SCHEMA, "prompt": "18", "slug": "x", "date": "2026-11-20",
                        "run": "2026-11-20_wb18_x", **record}
                self.assertEqual(records.check_scenario(data), [], case)
                self.assertTrue(record["restoration_plan"]["admissible"], case)

    def test_owner_cases_without_the_owner_send_nothing(self):
        for case in link.PULLS:
            record = self.record(case)
            self.assertEqual(record["commands"], ["none: refused before any traffic (%s)" % link.OWNER_ABSENT])
            self.assertFalse(record["bounds"]["pull"]["owner_present"])
            present = self.record(case, owner_present=True)
            self.assertTrue(any(link.owner_line(case) in c for c in present["commands"]), case)
            self.assertEqual(present["bounds"]["exposure"], link.EXPOSURE[case])

    def test_l1_carries_f4_and_writes_back_jog_and_profile(self):
        record = self.record("L1", owner_present=True)
        self.assertEqual([c["id"] for c in record["cases"]], ["L1", "F4"])
        self.assertEqual(set(record["expected_evidence"]), {"sent", "drive-reported"})
        keys = {(e["drive"], e["key"]) for e in record["write_list"]}
        self.assertEqual(keys, {(4, k) for k in link.PROFILE_KEYS + tuple(link.JOG_KEYS)})
        self.assertIn("velocity", {s.get("snapshot") for s in record["restoration_plan"]["steps"]})
        self.assertEqual({(e["drive"], e["key"]) for e in self.record("L2")["write_list"]},
                         {(4, k) for k in link.JOG_KEYS})

    def test_moves_and_group_restore_their_profile_words(self):
        for case in ("L3", "U1"):
            self.assertEqual({(e["drive"], e["key"]) for e in self.record(case)["write_list"]},
                             {(4, k) for k in link.PROFILE_KEYS}, case)
        l4 = self.record("L4", owner_present=True)
        self.assertEqual({(e["drive"], e["key"]) for e in l4["write_list"]},
                         {(a, k) for a in link.DRIVES for k in link.PROFILE_KEYS})
        self.assertEqual({s["drive"] for s in l4["restoration_plan"]["steps"]}, set(link.DRIVES))
        self.assertIn("group stop fast", l4["prepared_stop"][0])

    def test_inputs_cases_write_stop_on_all_terminals_and_restore_them(self):
        record = link.scenario_record(self.args("G1"), {"path": "i", "sha256": "A" * 64}, "c", records.load_baseline())
        keys = {e["key"]: e["candidate"] for e in record["write_list"]}
        self.assertEqual({k: keys[k] for k in ("io.x0", "io.x1", "io.x2", "io.x3")}, dict.fromkeys(
            ("io.x0", "io.x1", "io.x2", "io.x3"), link.STOP_INPUT))
        restored = {s["key"] for s in record["restoration_plan"]["steps"]}
        self.assertTrue({"io.x0", "io.x1", "io.x2", "io.x3"} <= restored)

    def test_w1_bound_covers_the_longest_window(self):
        rate = link.JOG[0] * 1000 // 60  # increments/s at subdivision 1000
        self.assertGreater(link.SOFT_LIMIT, rate * (max(self.args("W1").windows) + 5))
        self.assertEqual(link.HOME24[1:], ("120", "60", "100"))  # Baseline search, return and ramp words.

    def test_g2_needs_its_flash_folder(self):
        with self.assertRaises(SystemExit):
            link.arguments(["--case", "G2", "--run-dir", "x", "--firmware", "f.bin", "--commit", "c"])


class GatingTests(unittest.TestCase):
    """Keep attendance, drive 4 evidence and board checks separate."""

    def run_main(self, root, *extra):
        firmware = Path(root) / "image.bin"
        firmware.write_bytes(b"image")
        folder = Path(root) / "2026-12-05_wb18_l1"
        with contextlib.redirect_stdout(io.StringIO()):
            code = link.main(["--case", "L1", "--run-dir", str(folder), "--firmware", str(firmware), "--commit", "c",
                              *extra])
        result = json.loads((folder / "result.json").read_text(encoding="utf-8"))
        return code, {c["id"]: c for c in result["cases"]}, records.check_run(folder)

    def test_without_the_owner_l1_and_f4_are_not_run(self):
        with tempfile.TemporaryDirectory() as root:
            code, cases, report = self.run_main(root)
        self.assertEqual(set(cases), {"L1", "F4"})
        self.assertEqual(cases["L1"]["verdicts"], {"sent": "NOT RUN", "drive-reported": "NOT RUN"})
        self.assertEqual(cases["F4"]["verdicts"], {"drive-reported": "NOT RUN"})
        self.assertIn(link.OWNER_ABSENT, cases["F4"]["reason"])
        self.assertEqual(report["integrity"]["verdict"], "PASS")
        self.assertEqual(code, 2)  # Integrity holds; the session is not a PASS.

    def test_with_the_owner_but_no_activation_the_board_check_is_not_reached(self):
        with tempfile.TemporaryDirectory() as root, mock.patch.object(link.records, "check_board") as board:
            with self.assertRaisesRegex(link.probe.BenchError, "activation"):
                self.run_main(root, "--owner-present")
            board.assert_not_called()

    def test_with_the_owner_the_board_check_runs_first_on_an_unrestricted_word(self):
        def absent(port):
            raise link.probe.BenchError("COM13 not found")
        synthetic = records.load_baseline()
        synthetic["drives"]["4"]["reads"]["motion-profile"]["raw"][0] = 29
        with tempfile.TemporaryDirectory() as root, mock.patch.object(link.records, "check_board", absent), \
                mock.patch.object(link.records, "load_baseline", return_value=synthetic):
            code, cases, report = self.run_main(root, "--owner-present")
        self.assertIn("not reached: COM13 not found", cases["L1"]["reason"])
        self.assertEqual(cases["F4"]["verdicts"], {"drive-reported": "NOT RUN"})
        self.assertEqual(report["integrity"]["verdict"], "PASS")


if __name__ == "__main__":
    unittest.main()
