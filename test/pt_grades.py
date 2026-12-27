"""Selected PT simulations. These synthetic sessions never open a port."""
import sys
import unittest
from contextlib import nullcontext
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import bench_pt as pt  # noqa: E402


def stopped(members, policy="fast"):
    items = [dict(address=a, operation_id=10+a, state="succeeded", outcome="observed",
                  execution="acknowledged", completion="observed", uncertain=False, admission="admitted")
             for a in members]
    if len(items) == 1:
        return dict(items[0], ok=True, stop_policy=policy)
    return dict(ok=True, operation_id=10, state="succeeded", group_kind="stop", stop_policy=policy, members=items)


def sample(cid, n=None, policy="fast", drive=1):
    """Complete trigger, peer checks, member evidence and standstill on simulated drives."""
    case = pt.CASES[cid]
    group = case["kind"] in ("group", "group-stop")
    members = [1, 2, 4] if group else [drive]
    n = n or case.get("record", 1)
    deadman = cid in ("B1", "W0b", "W0c")
    interrupt = cid in ("P8", "P10")
    layout = "pt2-deadman" if deadman else "pin3"
    width = case.get("width_ms", 50)
    on = 100000
    off = on + width*1000 + 1
    pins = [k for k, v in pt.pin_levels(n).items() if v]
    bits = (n-1)*2
    selection = dict(record=n, last_change_us=len(pins)*1000 if pins else None,
                     changed=[dict(output=k, on=True, at_us=i*1000) for i, k in enumerate(pins, 1)],
                     levels={a: dict(inputs=bits, record=n) for a in members})
    rows, armed, observed = [], [], []
    expected, words, results, start, after = {}, {}, {}, {}, {}
    order = [a for a in pt.DRIVES if a not in members] + members
    for i, a in enumerate(order, 1):
        member = a in members
        io = [8, 12, 14, 15, 5] if deadman else [0, 12, 14, 15, 16]
        inputs = bits if member or not deadman else bits | 8
        row = dict(address=a, member=member, admit=True, io=io if member else [0, 1, 2, 3, 0],
                   state=[0, 1, inputs, 0, 0, 100+a, 0], io_known=True, state_known=True,
                   io_started_us=50000+i*8000, state_started_us=53000+i*8000, state_reply_us=56000+i*8000,
                   io_age_us=50000-i*8000, state_age_us=47000-i*8000)
        rows.append(row)
        if not member:
            continue
        table = case.get("tables", pt.TABLES)[a]
        target, rpm = (4000, 60) if cid == "B1" else case.get("record1", (n*table["step"], table["rpm"]))
        start[a], expected[a] = 100+a, target
        change = 600 if cid == "B1" else target//2 if interrupt else target
        after[a] = start[a] + change
        words[a] = [rpm, 100, 100, (target >> 16) & 65535, target & 65535]
        row.update(stored_started_us=41000+a*1000, stored_age_us=59000-a*1000,
                   stored_known=True, mode=0, stored=words[a][3:]+words[a][:3])
        arm = dict(address=a, record=n, record_words=words[a], record_target=target, baseline_position=start[a],
                   expected_displacement=target, expected_endpoint=start[a]+target,
                   selector_terminals=[1, 2, 0] if deadman else [1, 2, 3])
        armed.append(arm)
        r = results[a] = dict(state="succeeded", outcome="stopped" if interrupt else "attributed",
                              execution="observed", start="observed", completion="finite_stopped", missing=[],
                              effect="displacement", known=True, position_known=True, expected_known=True,
                              expected_change=target, position_change=change, running_observed=True,
                              stop_input_observed=cid == "B1", stop_input_us=750000 if cid == "B1" else 0,
                              source_commanded=True, input_observed=True, change_observed=True, source_active=False,
                              stop_requested=interrupt, stopped_after_stop=interrupt, stop_id=10+a if interrupt else 0,
                              further="none_seen", completed_change=change, completed_us=1600000,
                              arrived=True, arrived_us=1590000, settled=False, settled_us=0,
                              on_us=on, off_us=off, last_reply_us=4100000)
        observed.append(dict(arm, function=12, position_mode=0, layout=layout, result=r, stop_id=r["stop_id"],
                             stop_result="confirmed" if interrupt else "none"))
    session = dict(operation_id=3, phase="done", mode="relative", isolation=dict(admitted=True, rows=rows),
                   kind="segment", terminal="x0", armed_us=40000, group=group, members=observed,
                   source=dict(triggered=True, state="hold_elapsed", output="mosfet1", width_ms=width,
                               on_us=on, off_us=off))
    t = dict(record=n, mode=0, members=members, group=group, width_ms=width, layout=layout,
             session=session, session_id=3, trigger={"ok": True}, on_us=on, selection=selection,
             record_words=words, armed=armed, start=start, after=after, expected=expected,
             results=results, timeline=[dict(address=a, change=r["position_change"]) for a, r in results.items()])
    if cid == "B1":
        t["lapse"] = dict(lapse_at_s=0.5, last_renewal_s=0.09)
    if interrupt:
        t["stop_sent"] = dict(policy=policy, running_seen=True, view_us=1350000,
                              reply=dict(stopped(members, policy), started_us=1360000),
                              outputs_after={pin: dict(active=False, off_reason="motor_stop", off_us=1360000)
                                             for pin in (*pt.PIN_OUTPUTS, pt.TRIGGER_OUTPUT)})
    return t


class TrialGateTests(unittest.TestCase):
    def setUp(self):
        self.live = Mock(timeout=3, record={}, snapshots={}, stop_unconfirmed=False, pt_attempts={})
        self.live.run.hold_selection = False
        self.live.call.return_value = {"ok": False}
        self.live.active_trial = None
        self.args = SimpleNamespace(address=1, drives=None)
        self.back = Mock(side_effect=lambda live, a, target, **kw: dict(position=target, drive=a))
        self.start = Mock()
        change = patch.multiple(pt, pt_trial=self.start, return_to=self.back, declare_group=Mock(),
                                setup_table=Mock(), headroom=Mock(), restore_layout=Mock(),
                                select_record=Mock(), arm_reads=Mock(),
                                case_scope=lambda *args: nullcontext(), create=True)
        change.start()
        self.addCleanup(change.stop)
        agreement = patch.object(pt.records, "check_input_agreement", return_value={"verdict": "PASS"})
        agreement.start()
        self.addCleanup(agreement.stop)

    def exercise(self, cid, trial, error=None):
        self.live.reset_mock()
        self.start.reset_mock()
        self.start.side_effect = error
        self.start.return_value = trial
        self.back.reset_mock()
        try:
            pt.run_cases(self.live, self.args, [cid])
        except (pt.probe.BenchError, KeyboardInterrupt):
            pass
        out = self.live.partial[cid]
        run = Mock()
        pt.case_verdicts(run, cid, dict(address=self.args.address, cases=self.live.partial), "simulated abort")
        return out["trials"], [c.args[2] for c in run.verdict.call_args_list]

    def test_p9_p9s_use_their_own_table_and_stop_before_every_return(self):
        for cid, expected in (("P9", {1: 400, 2: 200, 4: 300}), ("P9s", {1: 400, 2: -400, 4: 300})):
            for member in pt.DRIVES:
                with self.subTest(case=cid, member=member):
                    t = sample(cid)
                    self.assertEqual(t["expected"], expected)
                    t["results"][member].update(position_change=500, completed_change=500)
                    t["after"][member] = t["start"][member] + 500
                    runs, verdicts = self.exercise(cid, t)
                    self.back.assert_not_called()
                    self.start.assert_called_once()
                    self.assertEqual(verdicts, ["FAIL"])
                    self.assertEqual(runs[0]["results"][member]["position_change"], 500)

    def test_failed_result_blocks_return_and_next_start(self):
        for cid in ("P5", "B1", "W0b", "W0c", "G1"):
            for outcome in ("transport_error", "no_start"):
                for moving in (False, True):
                    with self.subTest(case=cid, outcome=outcome, moving=moving):
                        t = sample(cid)
                        t["results"][1].update(outcome=outcome, state="failed" if outcome == "transport_error" else "succeeded")
                        if moving:
                            t["continued_motion"] = [1]
                        runs, verdicts = self.exercise(cid, t)
                        self.back.assert_not_called()
                        self.start.assert_called_once()
                        self.live.call.assert_not_called()
                        self.assertTrue(runs)
                        self.assertEqual(verdicts[0], "FAIL")

    def test_late_fault_overrides_completed_deadman_sample(self):
        t = sample("B1")
        self.assertEqual(pt.deadman_verdict(t, 1)[0], "PASS")
        with patch.dict(t["results"][1], stop_input_us=t["results"][1]["completed_us"] + 1):
            self.assertEqual(pt.deadman_verdict(t, 1)[0], "FAIL")
        t["results"][1].update(outcome="transport_error", state="failed")
        self.assertEqual(pt.deadman_verdict(t, 1)[0], "FAIL")

    def test_held_grader_requires_a_clean_observation(self):
        for outcome in ("transport_error", "no_start", "second_start", "indeterminate", None):
            t = sample("P5")
            t["held"] = {"outcome": outcome}
            t["results"][1].update(outcome=outcome)
            run = Mock()
            pt.case_verdicts(run, "P5", dict(address=1, cases={"P5": dict(trials=[t])}), None)
            self.assertEqual(run.verdict.call_args.args[2], "FAIL", outcome)

    def test_stop_must_interrupt_each_member_and_drop_selectors(self):
        for cid in ("P8", "P10"):
            for fault in ("late", "late_dispatch", "first_near", "last_near", "pin_fault", "early_off"):
                with self.subTest(case=cid, fault=fault):
                    t = sample(cid, policy="normal" if cid == "P8" else "fast")
                    a = t["members"][-1]
                    sent, r = t["stop_sent"], t["results"][a]
                    pin = sent["outputs_after"][pt.PIN_OUTPUTS[1]]
                    if fault == "late":
                        sent["view_us"] = r["completed_us"] + 1
                    elif fault == "late_dispatch":
                        sent["reply"]["started_us"] = r["completed_us"]
                    elif fault == "pin_fault":
                        pin["off_reason"] = "timer_fault"
                    elif fault == "early_off":
                        pin["off_us"] = sent["view_us"] - 1
                    else:
                        r["completed_change"] = t["expected"][a] - 1
                        if fault == "last_near":
                            r.update(position_change=r["completed_change"], settled=True, settled_us=1600100,
                                     further="not_excluded", completed_change=100)
                        else:
                            r.update(settled=True, settled_us=1600100, further="not_excluded")
                        t["after"][a] = t["start"][a] + r["position_change"]
                    self.exercise(cid, t)
                    self.back.assert_not_called()
                    self.assertEqual(self.start.call_count, 1)

    def test_trigger_checks_store_before_io_and_idle_peers_before_members(self):
        group = sample("P9")
        rows = group["session"]["isolation"]["rows"]
        rows[-1].update(stored_started_us=73000, stored_age_us=27000)
        self.assertIsNotNone(pt.table_trial_problem("P9", group, 1))
        single = sample("P1")
        rows = single["session"]["isolation"]["rows"]
        for i, row in enumerate(sorted(rows, key=lambda x: x["address"]), 1):
            row.update(io_started_us=50000+i*8000, state_started_us=53000+i*8000, state_reply_us=56000+i*8000,
                       io_age_us=50000-i*8000, state_age_us=47000-i*8000)
        rows.sort(key=lambda x: x["address"])
        self.assertIsNotNone(pt.table_trial_problem("P1", single, 1))

    def test_refused_arm_and_bad_stop_prevent_return(self):
        for cid in ("P8", "P10"):
            for failure in ("arm", "unavailable", "failed", "unknown", "wrong_id", "output", "uncertain", "alarm", "late"):
                with self.subTest(case=cid, failure=failure):
                    t = sample(cid, policy="normal" if cid == "P8" else "fast")
                    sent = t["stop_sent"]
                    if failure == "arm":
                        t["refused"] = "arm busy"
                        del t["stop_sent"]
                    elif failure == "output":
                        sent["outputs_after"]["relay2"]["active"] = True
                    elif failure == "unavailable":
                        sent["reply"] = dict(ok=False, result="unavailable")
                    elif failure in ("uncertain", "alarm"):
                        reply = sent["reply"]
                        terminal = reply["members"][-1] if cid == "P10" else reply
                        terminal.update(dict(uncertain=True) if failure == "uncertain" else dict(state="failed", outcome="alarm"))
                    elif failure == "late":
                        t["results"][1].update(position_change=t["expected"][1])
                    else:
                        member = t["session"]["members"][-1]
                        member["stop_result"] = failure
                        if failure == "wrong_id":
                            member.update(stop_id=444, stop_result="confirmed")
                    runs, verdicts = self.exercise(cid, t)
                    self.back.assert_not_called()
                    self.start.assert_called_once()
                    self.assertTrue(runs)
                    self.assertEqual(set(verdicts), {"FAIL"})
                    self.assertEqual(pt.stop_verdict(t, t["members"])[0], "FAIL")

    def test_raised_observation_and_return_retain_failed_run(self):
        for cid in ("P5", "B1", "W0b", "W0c", "G1", "P8", "P10", "P9"):
            for during in ("observation", "return"):
                with self.subTest(case=cid, during=during):
                    self.back.side_effect = KeyboardInterrupt("abort")
                    trial = sample(cid, policy="normal" if cid == "P8" else "fast")
                    runs, verdicts = self.exercise(cid, trial, pt.probe.BenchError("read failed") if during == "observation" else None)
                    self.assertEqual(len(runs), 1)
                    self.assertEqual(set(verdicts), {"FAIL"})
                    self.start.assert_called_once()
                    self.assertEqual(self.back.call_count, int(during == "return"))

    def test_complete_sequences_require_all_planned_returns(self):
        for cid in ("P1", "P11", "P9", "P9s", "P5", "B1", "W0b", "W0c", "P8", "P10"):
            with self.subTest(case=cid):
                if cid == "P8":
                    planned = [sample(cid, policy=p) for p in ("normal", "fast")]
                elif cid in ("P1", "P11", "P9", "P9s"):
                    planned = [sample(cid, n) for n in range(1, 9)]
                else:
                    planned = [sample(cid)]
                runs, verdicts = self.exercise(cid, None, planned)
                self.assertEqual(len(runs), len(planned))
                self.assertEqual(set(verdicts), {"PASS"})
                members = planned[0]["members"]
                self.assertEqual([c.args[1] for c in self.back.call_args_list], members * len(planned))
                for t in planned:
                    for member in members:
                        call = next(c for c in self.back.call_args_list
                                    if c.args[1:] == (member, t["start"][member]) and
                                    c.kwargs.get("expected_position") == t["after"][member])
                        if cid in ("W0b", "W0c"):
                            self.assertEqual(call.kwargs["max_displacement"], abs(t["expected"][member])+2)

    def test_regression_control_then_short_hold_refusal(self):
        t = sample("G1")
        pt.arm_reads.return_value = t["record_words"][1], t["start"][1], 40
        snapshot = dict(outputs={pt.TRIGGER_OUTPUT: dict(ons=3), pt.PIN_OUTPUTS[0]: dict(on_us=123)})
        decided = dict(source=dict(state="not_commanded"), isolation=dict(
            admitted=False, row="L4", reason="a PIN output's hold ends before the trigger pulse and its margin"))
        order = []
        self.back.side_effect = lambda *a, **k: order.append("return") or {"position": 101}
        member = dict(t["session"]["members"][0], record_operation_id=40)
        arm = dict(t["session"], phase="armed", operation_id=45, members=[member])
        self.live.call.side_effect = lambda name, **k: order.append(name) or dict(ok=True, operation_id=45, session=arm)
        with patch.object(pt.records, "_bench_view", return_value=snapshot), patch.object(pt.records, "bench_renew"), \
                patch.object(pt.starts, "wait_phase", return_value=decided), \
                patch.object(pt, "_finish_trial") as settled, patch.object(pt, "_abort_trial") as abort:
            runs, verdicts = self.exercise("G1", t)
            self.assertEqual(order, ["return", "arm-segment", "arm-trigger"])
            self.assertEqual(verdicts, ["PASS", "PASS"])
            settled.assert_called_once_with(self.live, runs[0], [1], False)
            abort.assert_not_called()
            decided["source"]["state"] = "hold_elapsed"
            runs, verdicts = self.exercise("G1", t)
            self.assertEqual(verdicts, ["FAIL", "FAIL"])
            abort.assert_called_once_with(self.live, runs[0], [1], False)
            member["record_operation_id"] += 1
            order.clear()
            runs, verdicts = self.exercise("G1", t)
            self.assertEqual(order, ["return", "arm-segment"])
            self.assertEqual(verdicts, ["FAIL", "FAIL"])

    def test_regression_rechecks_the_record_and_position_before_short_hold(self):
        for field in ("words", "position"):
            t = sample("G1")
            words = t["record_words"][1].copy()
            if field == "words":
                words[0] += 1
            pt.arm_reads.return_value = words, t["start"][1] + int(field == "position"), 40
            _, verdicts = self.exercise("G1", t)
            self.assertEqual(verdicts, ["FAIL", "FAIL"])
            self.back.assert_called_once()
            self.live.call.assert_not_called()

    def test_held_repeat_and_ambiguity_are_distinct(self):
        for further in ("seen", "not_excluded", "not_evaluated"):
            t = sample("P5")
            t["results"][1].update(further=further)
            if further == "seen":
                t["results"][1].update(state="failed", outcome="second_start")
            if further == "not_excluded":
                t["results"][1].update(settled=True, settled_us=1600040)
            runs, verdicts = self.exercise("P5", t)
            self.assertEqual(verdicts, ["FAIL"])
            self.back.assert_not_called()
            self.assertEqual(runs[0]["held"]["start"], "observed")
            self.assertEqual(runs[0]["held"]["repeat_observed"], further == "seen")
            self.assertEqual(runs[0]["held"]["ambiguous"], further != "seen")

    def test_missing_and_contradictory_evidence(self):
        for cid in ("P5", "B1", "G1", "P8", "P9", "P10", "W0b", "W0c"):
            for bad in ("trigger", "late_peer", "wrong_member", "final", "after", "no_start", "missing", "active"):
                with self.subTest(case=cid, bad=bad):
                    t = sample(cid, policy="normal" if cid == "P8" else "fast")
                    if bad == "trigger":
                        t["session"]["source"]["triggered"] = False
                    elif bad == "late_peer":
                        t["session"]["isolation"]["rows"][-1]["state_reply_us"] += 50000
                    elif bad == "wrong_member":
                        t["session"]["members"][0]["address"] = 3
                    elif bad == "final":
                        del t["results"][1]
                    elif bad == "no_start":
                        t["results"][1]["start"] = "unconfirmed"
                    elif bad == "missing":
                        t["results"][1]["missing"] = ["sample"]
                    elif bad == "active":
                        t["results"][1]["source_active"] = True
                    else:
                        t["after"][1] += 1
                    runs, verdicts = self.exercise(cid, t)
                    self.back.assert_not_called()
                    self.start.assert_called_once()
                    self.assertTrue(runs)
                    self.assertEqual(set(verdicts), {"FAIL"})

    def test_abort_each_group_return(self):
        for cid in ("P9", "P9s", "P10"):
            for drive in (1, 2, 4):
                def fail_at(live, member, target, **kw):
                    if member == drive:
                        raise KeyboardInterrupt("abort")
                    return {"position": target, "drive": member}

                self.back.side_effect = fail_at
                runs, grades = self.exercise(cid, sample(cid))
                self.assertEqual(set(grades), {"FAIL"})
                self.start.assert_called_once()
                self.assertEqual([c.args[1] for c in self.back.call_args_list], [a for a in pt.DRIVES if a <= drive])
                self.assertEqual(list(runs[0]["returns"]), [a for a in pt.DRIVES if a < drive])

    def test_bad_group_stop_blocks_all_returns(self):
        for drive in (1, 2, 4):
            t = sample("P10")
            member = next(m for m in t["stop_sent"]["reply"]["members"] if m["address"] == drive)
            member["uncertain"] = True
            _, grades = self.exercise("P10", t)
            self.assertEqual(grades, ["FAIL"])
            self.back.assert_not_called()

    def test_single_member_layout_released_before_successful_return_only(self):
        for cid in ("B1", "W0b", "W0c"):
            for address in pt.DRIVES:
                with self.subTest(case=cid, drive=address):
                    self.args.address = address
                    order = []
                    pt.restore_layout.side_effect = lambda live, a: order.append(("restore", a))
                    self.back.side_effect = lambda live, a, target, **kw: order.append(("return", a))
                    t = sample(cid, drive=address)
                    _, grades = self.exercise(cid, t)
                    self.assertEqual(grades, ["PASS"])
                    self.assertEqual(order, [("restore", address), ("return", address)])
                    order.clear()
                    t["results"][address]["outcome"] = "transport_error"
                    _, grades = self.exercise(cid, t)
                    self.assertEqual(grades, ["FAIL"])
                    self.assertEqual(order, [])  # case_scope owns failure cleanup.

    def test_ceiling_requires_the_planned_record_before_arm(self):
        self.live.view.return_value = {"outputs": []}
        for address in pt.DRIVES:
            for word in range(5):
                with self.subTest(address=address, word=word), patch.object(pt, "write_field"):
                    self.live.tables = {address: {1: [60, 10, 20, 0, 400]}}
                    words = [2500, 10, 20, 0, 400]
                    words[word] += 1
                    pt.arm_reads.return_value = words, 0, 6
                    with self.assertRaisesRegex(pt.probe.BenchError, "changed"):
                        pt.run_ceiling(self.live, address)
                    self.live.call.assert_not_called()

    def test_refusal_probes_disarm_unexpected_success_and_block_next_case(self):
        self.live.tables = {1: {1: [60, 10, 20, 0, 400]}}
        pt.arm_reads.return_value = [2500, 10, 20, 0, 400], 0, 6
        for cid, reason in (("P2r", "pt_absolute_unresolved"), ("P12", "record_rate_ceiling")):
            for mode in ("refused", "admitted", "lost_release", "traffic", "wrong_id", "reason", "missing", "pulse"):
                with self.subTest(case=cid, mode=mode):
                    self.live.run.hold_selection = False
                    self.live.view.side_effect = [
                        {"outputs": [dict(name=k, ons=3 + int(after and mode == "pulse" and k == "relay2"))
                                     for k in pt.probe.BENCH_OUTPUTS]} for after in (False, True)]
                    self.live.checked.return_value = dict(saved=False, pending=False, restore_unsettled=False,
                                                          operation_id=7, session=dict(phase="armed"))
                    self.live.call.reset_mock()
                    pt.setup_table.reset_mock()
                    admitted = mode in ("admitted", "lost_release")
                    reply = dict(ok=admitted, reason=None if mode == "reason" else reason,
                                 bus_traffic=mode == "traffic" or admitted, session=dict(operation_id=42),
                                 operation_id=42 if admitted or mode == "wrong_id" else 0)
                    if mode == "missing":
                        del reply["bus_traffic"]
                    self.live.call.side_effect = [reply, dict(result="done"), dict(ok=mode != "lost_release")]
                    with patch.object(pt.records, "use_drive") as select, patch.object(pt, "write_field"):
                        if mode == "refused":
                            self.assertEqual(self.exercise(cid, {})[1], ["PASS"])
                        else:
                            with self.assertRaises(pt.probe.BenchError):
                                pt.run_cases(self.live, self.args, [cid, "P5"])
                            self.assertNotIn("P5", self.live.partial)
                        self.assertEqual(select.call_count, int(cid == "P2r"))
                    commands = [c.args[0] for c in self.live.call.call_args_list]
                    self.assertEqual(commands, ["arm-segment", "disarm", "release"] if admitted else ["arm-segment"])
                    self.assertEqual(self.live.partial[cid]["trials"][0]["reply"]["ok"], admitted)
                    self.start.assert_not_called()
                    self.back.assert_not_called()

    def test_absolute_probe_will_not_reselect_with_pending_work(self):
        for hold in (False, True):
            self.live.run.hold_selection = hold
            self.live.checked.return_value = dict(saved=not hold, pending=False, restore_unsettled=False)
            with patch.object(pt.records, "use_drive") as select, self.assertRaises(pt.probe.BenchError):
                pt.run_cases(self.live, self.args, ["P2r"])
            select.assert_not_called()
            self.live.call.assert_not_called()

    def test_sentinel_requires_complete_successful_source_in_this_run(self):
        for source, check in (("P1", "P3"), ("P11", "P3s"), ("P9s", "P3s")):
            runs = [sample(source, n) for n in range(1, 9)]
            detail = dict(address=1, cases={source: dict(trials=runs)})
            pt.run_case(self.live, self.args, check, {"trials": []}, detail)
            for bad in (dict(trials=runs, error="return failed"), dict(trials=runs[:-1]), {}):
                detail["cases"][source] = bad
                with self.assertRaises(pt.probe.BenchError):
                    pt.run_case(self.live, self.args, check, {"trials": []}, detail)
        self.start.assert_not_called()
        self.back.assert_not_called()
