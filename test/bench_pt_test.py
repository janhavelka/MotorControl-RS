"""Wired bench 13 PT harness: PIN map, layout, selection consequences, the
fallback gate, the W0 path guard and verdicts, and the interlock's named
selection members and held PIN outputs (no port)."""
import sys
import unittest
from contextlib import redirect_stderr
from io import StringIO
from pathlib import Path
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import bench_pt as pt  # noqa: E402
import bench_records as records  # noqa: E402
import bench_scenarios as scenarios  # noqa: E402
from pt_cleanup import CleanupTest  # noqa: E402,F401
from pt_grades import TrialGateTests  # noqa: E402,F401
from pt_returns import ReturnTest  # noqa: E402,F401
from pt_stops import PtStopsTest  # noqa: E402,F401


def targets(first=400, step=400, sentinel=100):
    out = {n: step * n if n > 1 else first for n in range(1, 9)}
    out.update({n: sentinel for n in range(9, 17)})
    return out


class EvidenceTest(unittest.TestCase):
    def test_group_returns_are_plan_only_and_sentinels_follow_source(self):
        argv = ["--scenario", "pt-segments", "--image-level", "21", "--address", "1",
                "--firmware", __file__, "--evidence-mib", "64", "--evidence-records", "200000"]
        for case in ("P2", "P9", "P10", "P9s"):
            scenarios.arguments(argv + ["--plan-only", "--cases", case])
            with redirect_stderr(StringIO()) as err, self.assertRaises(SystemExit):
                scenarios.arguments(argv + ["--run-dir", "build/bench/2026-12-26_wb13_group", "--cases", case])
            self.assertIn("plan-only", err.getvalue())
        for drives in (["4"], ["1", "2"]):
            with redirect_stderr(StringIO()) as err, self.assertRaises(SystemExit):
                scenarios.arguments(argv + ["--run-dir", "build/bench/2026-12-26_wb13_group",
                                            "--cases", "P1", "--drives", *drives])
            self.assertIn("single", err.getvalue())
        for cases in (["P3s", "P11"], ["P3s"], ["P11", "P3s", "P9s"], ["P3", "P1"]):
            with redirect_stderr(StringIO()), self.assertRaises(SystemExit):
                scenarios.arguments(argv + ["--plan-only", "--cases", *cases])
        scenarios.arguments(argv + ["--plan-only", "--cases", "P11", "P2r", "P3s"])

    def test_selected_pt_relation_applies_only_to_the_planned_return(self):
        argv = ["--scenario", "pt-segments", "--image-level", "21", "--address", "1",
                "--firmware", __file__, "--evidence-mib", "64", "--evidence-records", "200000",
                "--plan-only", "--position-relation", "independent.json"]
        for cid in ("P9", "P10", "P9s", "P2r", "P12"):
            with redirect_stderr(StringIO()), self.assertRaises(SystemExit):
                scenarios.arguments(argv + ["--cases", cid])
        baseline = records.load_baseline()
        reads = baseline["drives"]["1"]["reads"]
        proof = dict(address=1, config=reads["config"]["raw"], input_functions=[12, 14, 15, 16],
                     raw_word=reads["motion-profile"]["raw"][0], minimum_rpm=47, evidence="synthetic")
        for cid, change, allowed in (("P1", {}, True), ("P1", {"minimum_rpm": 301}, False),
                                     ("P1", {"address": 4}, False), ("W0b", {}, False),
                                     ("B1", {"input_functions": [1, 2, 3, 0]}, True)):
            with self.subTest(case=cid, change=change), patch.object(records, "_load_json", return_value=dict(proof, **change)):
                args = scenarios.arguments(argv + ["--cases", cid])
                plan = scenarios.folder_plan(args, baseline)
                self.assertEqual(plan["restoration_plan"]["admissible"], allowed)
                if not allowed:
                    self.assertEqual(plan["restoration_plan"]["refused"][0]["key"], "position_relation")

    def test_historical_and_unqualified_images_refuse_before_live_work(self):
        for cid, image in (("W0a", "12"), ("W0b", "13"), ("W0c", "20")):
            with self.subTest(case=cid), redirect_stderr(StringIO()), self.assertRaises(SystemExit):
                scenarios.arguments(["--scenario", "pt-segments", "--image-level", image, "--address", "1",
                                     "--firmware", __file__, "--run-dir", "build/bench/2026-12-27_wb13_pt",
                                     "--cases", cid])

    def verdict(self, case, trials, source=None):
        run = Mock()
        cases = {case: {"trials": trials}}
        if source:
            cases["P9s"] = {"trials": source}
        pt.case_verdicts(run, case, {"address": 1, "cases": cases}, None)
        return run.verdict.call_args.args[2]

    def test_absolute_requires_no_operation_and_observed_counters(self):
        t = dict(reply=dict(ok=False, reason="pt_absolute_unresolved", operation_id=0, bus_traffic=False),
                 latest_before=9, latest_after=9, ons_before=dict.fromkeys(pt.probe.BENCH_OUTPUTS, 8),
                 ons_after=dict.fromkeys(pt.probe.BENCH_OUTPUTS, 8))
        self.assertEqual(self.verdict("P2r", [t]), "PASS")
        for bad in (dict(t, ons_before={}, ons_after={}), dict(t, latest_before=None, latest_after=None),
                    dict(t, reply=dict(t["reply"], operation_id=10))):
            self.assertEqual(self.verdict("P2r", [bad]), "FAIL")

    def test_refusal_only_plan_has_no_settings_or_motion(self):
        args = Mock(cases=["P2r"], address=1, drives=None, image_level=21)
        writes, restore, _, commands, _, expected, left = pt.plan(args, {}, {})
        self.assertEqual((writes, restore["steps"], left), ([], [], []))
        self.assertIn("arm segment x0 absolute 1", " ".join(commands))
        self.assertNotIn("arm trigger", " ".join(commands))
        self.assertIn("P2r", expected["sent"])

    def test_signed_observation_requires_each_member_and_slot(self):
        def trial(n):
            changes = {1: 400*n, 2: -400*n, 4: 300*n}
            words = {a: [pt.CASES["P9s"]["tables"][a]["rpm"], 100, 100, (v >> 16) & 65535, v & 65535]
                     for a, v in changes.items()}
            rows = [dict(address=a, admit=True, member=True, mode=0, stored_known=True, io=[0, 12, 14, 15, 16],
                         io_known=True, state_known=True,
                         stored_started_us=41000+a*1000, io_started_us=50000+a*8000,
                         state_started_us=53000+a*8000, state_reply_us=56000+a*8000,
                         stored_age_us=59000-a*1000, io_age_us=50000-a*8000, state_age_us=47000-a*8000,
                         stored=w[3:]+w[:3], state=[0, 1, (n-1)*2, 0, 0, 0, 0]) for a, w in words.items()]
            armed = [dict(address=a, record=n, record_words=words[a], record_target=v, baseline_position=0,
                          expected_displacement=v, expected_endpoint=v, selector_terminals=[1, 2, 3])
                     for a, v in changes.items()]
            results = {a: dict(state="succeeded", position_change=v, outcome="attributed", completion="finite_stopped",
                               execution="observed", start="observed", missing=[],
                               source_commanded=True, source_active=False,
                               known=True, effect="displacement", change_observed=True, stop_requested=False,
                               position_known=True, expected_known=True, expected_change=v, completed_change=v, completed_us=500000,
                               arrived=True, arrived_us=490000, settled=False, settled_us=0, further="none_seen",
                               on_us=100000, off_us=150050, last_reply_us=1600000) for a, v in changes.items()}
            session = dict(operation_id=n, phase="done", mode="relative", isolation=dict(admitted=True, rows=rows),
                           kind="segment", terminal="x0", armed_us=40000, group=True,
                           source=dict(triggered=True, state="hold_elapsed", output="mosfet1", width_ms=50,
                                       on_us=100000, off_us=150050),
                           members=[dict(m, function=12, position_mode=0, layout="pin3",
                                         result=results[m["address"]]) for m in armed])
            pins = [k for k, v in pt.pin_levels(n).items() if v]
            selection = dict(record=n, last_change_us=len(pins)*1000 if pins else None,
                             changed=[dict(output=k, on=True, at_us=i*1000) for i, k in enumerate(pins, 1)],
                             levels={a: dict(inputs=(n-1)*2, record=n) for a in changes})
            return dict(record=n, mode=0, members=[1, 2, 4], trigger={"ok": True}, on_us=100000,
                        session=session, session_id=n, selection=selection, record_words=words, armed=armed,
                        start=dict.fromkeys(changes, 0), after=changes.copy(),
                        expected=changes, results=results)
        rows = [trial(n) for n in range(1, 9)]
        sentinels = [dict(t, source="P9s", sentinels=pt.CASES["P9s"]["sentinels"]) for t in rows]
        self.assertEqual(self.verdict("P3s", sentinels), "FAIL")
        self.assertEqual(self.verdict("P3s", sentinels, rows), "PASS")
        self.assertEqual(self.verdict("P3s", sentinels, rows[:-1]), "FAIL")
        for case in ("P9s", "P3s"):
            def check(data):
                if case == "P9s":
                    return self.verdict(case, data)
                return self.verdict(case, [dict(t, source="P9s", sentinels=pt.CASES["P9s"]["sentinels"])
                                           for t in data], data)
            self.assertEqual(check(rows), "PASS")
            for bad in (dict(rows[0], results={}), dict(rows[0], refused="trigger"), rows[1],
                        dict(rows[0], repeat=True), dict(rows[0], mode=1), dict(rows[0], after={1: 0}),
                        dict(rows[0], session={}), dict(rows[0], trigger={"ok": False}),
                        dict(rows[0], members=[1, 4]), dict(rows[0], continued_motion=[1])):
                self.assertEqual(check([bad, *rows[1:]]), "FAIL")
            self.assertEqual(check(rows[:-1]), "FAIL")
        for change in (dict(mode=1), dict(io=[]), dict(state=[0, 1, 2, 0, 0, 0, 0]), dict(stored_known=False),
                       dict(stored=[]), dict(stored_age_us=2000000), dict(state_reply_us=100001),
                       dict(state_known=False), dict(io_known=False), dict(state=[0, 9, 0, 0, 0, 0, 0])):
            bad = trial(1)
            bad["session"]["isolation"]["rows"][0].update(change)
            self.assertEqual(self.verdict("P9s", [bad, *rows[1:]]), "FAIL")
        for change in (dict(record=7), dict(record_target=-400), dict(baseline_position=1), dict(record_words=[])):
            bad = trial(1)
            bad["armed"][0].update(change)
            self.assertEqual(self.verdict("P9s", [bad, *rows[1:]]), "FAIL")
        for change in (dict(off_us=0), dict(further="seen"), dict(completed_change=900),
                       dict(arrived_us=0), dict(settled=True), dict(position_known=False),
                       dict(completed_us=90000), dict(expected_change=401), dict(stop_requested=True),
                       dict(change_observed=False), dict(expected_known=False), dict(effect="endpoint")):
            bad = trial(1)
            bad["results"][1].update(change)
            self.assertEqual(self.verdict("P9s", [bad, *rows[1:]]), "FAIL", change)
        for change in (dict(record=3), dict(levels={}), dict(last_change_us=99999)):
            bad = trial(1)
            bad["selection"].update(change)
            self.assertEqual(self.verdict("P9s", [bad, *rows[1:]]), "FAIL", change)
        bad = trial(1)
        bad["session"]["source"]["state"] = "interrupted"
        self.assertEqual(self.verdict("P9s", [bad, *rows[1:]]), "FAIL")
        for at in (40000, 40001, None):
            bad = trial(2)
            bad["selection"]["last_change_us"] = bad["selection"]["changed"][0]["at_us"] = at
            self.assertEqual(self.verdict("P9s", [rows[0], bad, *rows[2:]]), "PASS" if at == 40000 else "FAIL")
        for change in (dict(output="mosfet1"), dict(on=False), dict(at_us=50000)):
            bad = trial(4)
            bad["selection"]["changed"][0].update(change)
            self.assertEqual(self.verdict("P9s", [*rows[:3], bad, *rows[4:]]), "FAIL", change)
        for change in (dict(terminal="x3"), dict(kind="position"), dict(group=False), dict(armed_us=45000)):
            bad = trial(1)
            bad["session"].update(change)
            self.assertEqual(self.verdict("P9s", [bad, *rows[1:]]), "FAIL", change)
        bad = trial(1)
        bad["session"]["isolation"]["rows"][0]["state_reply_us"] = 67000
        self.assertEqual(self.verdict("P9s", [bad, *rows[1:]]), "FAIL")
        single = trial(1)
        single["members"] = [4]
        single["session"]["group"] = False
        single["armed"] = single["armed"][-1:]
        single["session"]["members"] = single["session"]["members"][-1:]
        peers = single["session"]["isolation"]["rows"][:2]
        for peer in peers:
            peer.update(member=False, io=[0, 1, 2, 3, 0])
        self.assertIsNone(pt.table_trial_problem("P1", single, 4, 0))
        for change in (dict(io=[0, 12, 14, 15, 16]), dict(state=[1, 1, 0, 0, 0, 0, 0]),
                       dict(state=[0, 1, 0, 0, 0, 0, 10])):
            with patch.dict(peers[0], change):
                self.assertIsNotNone(pt.table_trial_problem("P1", single, 4, 0))
        settled = trial(1)
        settled["results"][1].update(completed_change=402, settled=True, settled_us=541000, further="not_excluded")
        self.assertEqual(self.verdict("P9s", [settled, *rows[1:]]), "PASS")
        rows[0]["results"][2]["position_change"] = 1500
        self.assertEqual(self.verdict("P3s", sentinels, rows), "FAIL")

    def test_changed_record_before_arm(self):
        live = Mock()
        words = [60, 100, 100, 0, 400]
        live.tables = {1: {1: words}}
        for i in range(5):
            changed = words.copy()
            changed[i] += 1
            with patch.object(pt, "headroom"), patch.object(pt, "select_record"), \
                    patch.object(pt, "arm_reads", return_value=(changed, 0, 5)), self.assertRaisesRegex(pt.probe.BenchError, "changed"):
                pt.pt_trial(live, 1, 0, [1])
            live.call.assert_not_called()

    def test_table_abort_keeps_observations_and_stops_before_return(self):
        trial = dict(record=1, mode=0, members=[1], refused="unsafe endpoint")
        for error in (None, "return failed"):
            runs = []
            with patch.object(pt, "pt_trial", return_value=trial.copy()) as start, \
                    patch.object(pt, "return_to", side_effect=pt.probe.BenchError("return failed")) as back, \
                    patch.object(pt, "table_trial_problem", return_value=None if error else "unsafe endpoint"), \
                    self.assertRaisesRegex(pt.probe.BenchError, error or "unsafe endpoint"):
                if error:
                    start.return_value = dict(record=1, mode=0, members=[1], start={1: 200}, after={1: 600},
                                              expected={1: 400}, results={1: dict(outcome="attributed", position_change=400)})
                pt.run_table(Mock(), 1, "P1", runs)
            self.assertEqual(len(runs), 1)
            self.assertEqual(start.call_count, 1)
            self.assertEqual(back.call_count, int(bool(error)))

    def test_changed_sentinel_in_setup_prevents_layout(self):
        live = Mock()
        live.checked.return_value = {"observation": {"raw": [0] * 7}}
        before = {n: [60 if n <= 8 else 15, 100, 100, 0, v] for n, v in targets().items()}
        live.pt_case = {"before": {1: {"reads": {"segment.position.%d" % n: {"raw": words}
                                                 for n, words in before.items()}}}}
        after = dict(before)
        after[16] = [15, 99, 100, 0, 100]
        with patch.object(pt.settings, "select"), patch.object(pt, "read_records", side_effect=[before, after]), \
                patch.object(pt, "assign_layout") as layout, self.assertRaisesRegex(pt.probe.BenchError, "record 16"):
            pt.setup_table(live, 1, 0)
        layout.assert_not_called()


class ComparisonTest(unittest.TestCase):
    def test_comparisons_bound_all_slots_and_include_the_stop(self):
        for cid, drive, travel in (("P4", 1, 1600), ("P6", 1, 3200), ("P7", 4, 3000)):
            table = pt.comparison_table(cid, drive, 0, 4000 - travel)
            self.assertEqual(len(table), 16)
            for n in range(1, 17):
                expected = ([15, 100, 100, 0, 100] if n > 8 else
                            [300, 500, 500, 0, 3000] if cid == "P7" else [60, 100, 100, 0, 200*n])
                self.assertEqual(table[n], expected)
            for margin in (None, 0, 4001 - travel):
                with self.assertRaises(pt.probe.BenchError):
                    pt.comparison_table(cid, drive, 0, margin)
            for address, start in ((2, 0), (drive, 0x0FFFFFFF-3999)):
                with self.assertRaises(pt.probe.BenchError):
                    pt.comparison_table(cid, address, start, 100)

    def test_p4_firmware_waits_and_contact_uncertainty(self):
        self.assertEqual([o for o in pt.PIN_OUTPUTS if pt.pin_levels(1)[o] != pt.pin_levels(5)[o]], ["mosfet2"])
        change, edge, release = [0, 55000], [60000, 61000], [66000, 100000]
        self.assertEqual(pt.selector_timing(60000, 50000, change, edge, release), "PASS")
        for setup, hold in ((59999, 50000), (60000, 49999)):
            self.assertEqual(pt.selector_timing(setup, hold, change, edge, release), "FAIL")
        for before, after in (([0, 55001], release), (change, [65999, 100000]), (None, release)):
            self.assertEqual(pt.selector_timing(60000, 50000, before, edge, after), "indeterminate")
        self.assertEqual(pt.selector_timing(60000, 50000, [59000, 60000], edge, release), "FAIL")

    def test_p6_only_a_bounded_simulation_can_compare_two_edges(self):
        def result(delta=1600, episodes=1, edge=(80000, 81000), watch=2000000):
            return pt.simulated_second_edge(50000, (60000, 900000), edge, watch, delta, episodes, True)
        self.assertEqual(result(), "no further start observed")
        self.assertEqual(result(3200, 2), "queued")
        self.assertEqual(result(100), "stopped short")
        self.assertEqual(result(2500), "indeterminate")
        self.assertEqual(result(watch=1999999), "indeterminate")
        for edge in ((50000, 80000), (80000, 900000), None):
            self.assertEqual(result(edge=edge), "indeterminate")

    def test_p7_two_metrics_reverse_repeat_and_slot_control(self):
        def trial(op, slot, word):
            return dict(operation_id=op, address=4, slot=slot, word=word, readback=word, written=word != 0,
                        original=0, ending=0, restored=True, lost_edges=0, running_bracketed=True,
                        y0_function=2, aux1_inverted=True, transitions=2, on_to_running=[10, 20],
                        duration=[1000-word, 1010-word])
        control = [trial(i, 1, 0) for i in (1, 2)]
        grade = pt.start_speed_intervals
        self.assertEqual(grade(1, control, "duration"), "read-only control")
        control[1]["written"] = True
        self.assertEqual(grade(1, control, "duration"), "FAIL")
        for slot in range(2, 9):
            rows = [trial(i, slot, word) for i, word in enumerate((0, 60, 180, 180, 60, 0), 1)]
            self.assertEqual(grade(slot, rows, "duration"), "decreasing")
            self.assertEqual(grade(slot, rows, "on_to_running"), "indeterminate")
            for change in (dict(written=False), dict(operation_id=7)):
                self.assertEqual(grade(slot, [rows[0], dict(rows[1], **change), *rows[2:]], "duration"), "FAIL")
            for fault in (dict(address=2), dict(slot=1), dict(operation_id=1), dict(readback=60),
                          dict(ending=60), dict(restored=False)):
                self.assertEqual(grade(slot, rows[:-1] + [dict(rows[-1], **fault)], "duration"), "FAIL")
            for fault in (dict(lost_edges=1), dict(transitions=1), dict(duration=[950, 1001]), dict(aux1_inverted=False)):
                self.assertEqual(grade(slot, rows[:-1] + [dict(rows[-1], **fault)], "duration"), "indeterminate")
            for row in rows[2:4]:
                row["duration"] = [1100, 1200]
            self.assertEqual(grade(slot, rows, "duration"), "non-monotone")


class PinMapTest(unittest.TestCase):
    def test_all_eight_records(self):
        for record in range(1, 9):
            levels = pt.pin_levels(record)
            inputs = sum(1 << (1 + b) for b, o in enumerate(pt.PIN_OUTPUTS) if levels[o])
            self.assertEqual(pt.selected_record(inputs), record)
        self.assertEqual(pt.pin_levels(1), {"relay2": False, "relay1": False, "mosfet2": False})
        self.assertEqual(pt.pin_levels(2), {"relay2": True, "relay1": False, "mosfet2": False})  # PIN0 on relay2 (D2)
        self.assertEqual(pt.pin_levels(3), {"relay2": False, "relay1": True, "mosfet2": False})

    def test_records_beyond_eight_refuse(self):
        for record in (0, 9, 16):
            with self.assertRaises(ValueError):
                pt.pin_levels(record)

    def test_trigger_bit_does_not_select(self):
        self.assertEqual(pt.selected_record(0b0001), 1)  # X0 (trigger) active only

    def test_layout(self):
        self.assertIsNone(pt.layout_problem([0, 12, 14, 15, 16, 0, 0, 0, 0]))
        self.assertIn("not the pin3 layout", pt.layout_problem([0, 1, 2, 3, 0, 0, 0, 0, 0]))
        self.assertIn("not the pin3 layout", pt.layout_problem([0, 12, 14, 15, 17, 0, 0, 0, 0]))  # PIN3 instead of PIN2
        self.assertIn("polarity", pt.layout_problem([2, 12, 14, 15, 16, 0, 0, 0, 0]))


class SelectionConsequenceTest(unittest.TestCase):
    def test_table_inside(self):
        self.assertIsNone(pt.selection_problem(targets(), 1000, 0, pt.table_bounds(0)))

    def test_reachable_record_outside_the_bound(self):
        t = targets()
        t[8] = 4001  # relative +4001 from the start
        problem = pt.selection_problem(t, 1000, 0, pt.table_bounds(0))
        self.assertIn("record 8", problem)

    def test_unintended_slot_crosses_native_limit(self):
        for sign in (-1, 1):
            table = {n: v * sign for n, v in targets().items()}
            start = sign * (0x0FFFFFFF - 500)
            self.assertIn("record 2", pt.selection_problem(table, start, 0, pt.table_bounds(0)))
        self.assertIsNotNone(pt.selection_problem(targets(), None, 0, pt.table_bounds(0)))

    def test_unreachable_record_still_checked(self):
        t = targets()
        t[12] = -5000  # records 9-16 are bounded as well: PIN3's level is not established
        self.assertIn("record 12", pt.selection_problem(t, 0, 0, pt.table_bounds(0)))

    def test_absolute_window(self):
        t = targets()
        self.assertIsNone(pt.selection_problem(t, 50000, 1, pt.table_bounds(1)))
        t[3] = 8001
        self.assertIn("record 3", pt.selection_problem(t, 0, 1, pt.table_bounds(1)))

    def test_missing_record(self):
        t = targets()
        del t[16]
        self.assertIn("not every record", pt.selection_problem(t, 0, 0, pt.table_bounds(0)))

    def test_w0_bounds(self):
        t = {n: 100 for n in range(2, 17)}
        t[1] = 65536
        self.assertIsNone(pt.selection_problem(t, 19167, 0, pt.w0_bounds()))
        t[7] = 101
        self.assertIn("record 7", pt.selection_problem(t, 19167, 0, pt.w0_bounds()))
        t[7], t[1] = 100, 6553600  # swapped words in record 1 would run 6.5 M
        self.assertIn("record 1", pt.selection_problem(t, 19167, 0, pt.w0_bounds()))


class FallbackGateTest(unittest.TestCase):
    def test_ledger_default_is_beyond_the_bound(self):
        base = {n: 5000 for n in range(1, 17)}  # 01 baseline [0,5000]: beyond the 4000 bound
        self.assertIn("outside", pt.fallback_gate(base, 0, 0))

    def test_short_records(self):
        t = targets()
        t[4] = 150
        self.assertIn("[4]", pt.fallback_gate(t, 0, 0))

    def test_gate_holds(self):
        self.assertIsNone(pt.fallback_gate(targets(), 0, 0))


class PathGuardTest(unittest.TestCase):
    def test_band(self):
        low, high = pt.path_band(1.0, 1.05, 65536, 300)
        self.assertEqual((low, high), (5000 * (1.0 - pt.PATH_LAG_S) - 400, 5000 * 1.05 + 400))
        self.assertEqual(pt.path_band(20, 20.1, 65536, 300), (65136, 65936))

    def test_on_path(self):
        self.assertIsNone(pt.guard_problem(4500, 1.0, 1.05, 65536, 300))

    def test_mis_selection_at_fifteen_rpm(self):
        self.assertIsNotNone(pt.guard_problem(int(250 * 0.7), 0.7, 0.75, 65536, 300))

    def test_overspeed_and_overrun(self):
        self.assertIsNotNone(pt.guard_problem(9000, 1.0, 1.05, 65536, 300))
        self.assertIsNotNone(pt.guard_problem(66000, 20, 20.1, 65536, 300))

    def test_swapped_order_stops_early(self):
        self.assertIsNotNone(pt.guard_problem(1, 0.7, 0.75, 65536, 300))

    def test_w0a_verdicts(self):
        self.assertEqual(pt.w0a_verdict(65536), ("PASS", 0))
        self.assertEqual(pt.w0a_verdict(65538), ("PASS", 0))
        self.assertEqual(pt.w0a_verdict(1), ("PASS", 1))
        self.assertEqual(pt.w0a_verdict(65000), ("FAIL", None))
        self.assertEqual(pt.w0a_verdict(None), ("indeterminate", None))


class RunVerdictTest(unittest.TestCase):
    def test_match_and_tolerance(self):
        ok = {"expected_change": 1200, "result": {"outcome": "attributed", "position_change": 1201}}
        self.assertEqual(pt.run_verdict(ok)[0], "PASS")
        off = {"expected_change": 1200, "result": {"outcome": "attributed", "position_change": 1100}}
        self.assertEqual(pt.run_verdict(off)[0], "FAIL")
        sentinel = {"expected_change": 1200, "result": {"outcome": "attributed", "position_change": 100}}
        self.assertEqual(pt.run_verdict(sentinel)[0], "FAIL")

    def test_repeat_moves_nothing(self):
        still = {"repeat": True, "expected_change": 0, "result": {"outcome": "indeterminate", "position_change": 0}}
        self.assertEqual(pt.run_verdict(still)[0], "PASS")
        # Historical P2 selected slot 3 again after slot 8, from a different position.
        self.assertEqual(pt.run_verdict(dict(still, expected_change=-13201))[0], "FAIL")
        moved = {"repeat": True, "expected_change": 0, "result": {"outcome": "attributed", "position_change": 800,
                                                                    "running_observed": True}}
        self.assertEqual(pt.run_verdict(moved)[0], "FAIL")

    def test_stop_verdict(self):
        from pt_grades import sample
        trial = {"stop_sent": {"policy": "fast", "outputs_after": {"relay2": {"active": False}}},
                 "results": {1: {"outcome": "stopped", "further": "none_seen", "position_change": 1200}},
                 "expected": {1: 3200}}
        self.assertEqual(pt.stop_verdict(trial, [1])[0], "FAIL")  # No confirmed reply.
        trial = sample("P8")
        self.assertEqual(pt.stop_verdict(trial, [1])[0], "PASS")
        trial["stop_sent"]["outputs_after"]["relay2"]["active"] = True
        self.assertEqual(pt.stop_verdict(trial, [1])[0], "FAIL")


class DeadmanTest(unittest.TestCase):
    """Wired bench 21 item 1: the pt2-deadman layout and the B1 verdict."""

    def test_two_selectors(self):
        self.assertEqual(pt.pin_levels(4, 2), {"relay2": True, "relay1": True})
        self.assertNotIn("mosfet2", pt.pin_levels(1, 2))  # The dead-man output is never a selector.
        with self.assertRaises(ValueError):
            pt.pin_levels(5, 2)
        # X3 held high by the dead-man does not select a record.
        self.assertEqual(pt.selected_record(0b1000, 2), 1)
        self.assertEqual(pt.selected_record(0b1110, 2), 4)

    def test_layout(self):
        self.assertIsNone(pt.layout_problem([8, 12, 14, 15, 5, 0, 0, 0, 0], "pt2-deadman"))
        self.assertIn("polarity", pt.layout_problem([0, 12, 14, 15, 5, 0, 0, 0, 0], "pt2-deadman"))
        self.assertIn("polarity", pt.layout_problem([10, 12, 14, 15, 5, 0, 0, 0, 0], "pt2-deadman"))
        self.assertIn("pt2-deadman layout", pt.layout_problem([8, 12, 14, 15, 16, 0, 0, 0, 0], "pt2-deadman"))
        self.assertIn("polarity", pt.layout_problem([8, 12, 14, 15, 16, 0, 0, 0, 0]))

    def trial(self, **result):
        r = {"stop_input_observed": True, "stop_input_us": 1_600_000, "completion": "finite_stopped",
             "state": "succeeded", "outcome": "attributed", "execution": "observed", "start": "observed",
             "position_known": True, "missing": [],
             "running_observed": True, "position_change": 620, "further": "none_seen"}
        r.update(result)
        return {"on_us": 1_000_000, "lapse": {"lapse_at_s": 0.5}, "results": {1: r}, "expected": {1: 4000}}

    def test_b1_pass(self):
        self.assertEqual(pt.deadman_verdict(self.trial(), 1)[0], "PASS")

    def test_b1_failures(self):
        self.assertEqual(pt.deadman_verdict(self.trial(stop_input_observed=False), 1)[0], "FAIL")
        self.assertEqual(pt.deadman_verdict(self.trial(stop_input_us=900_000), 1)[0], "FAIL")  # Before the ON.
        self.assertEqual(pt.deadman_verdict(self.trial(position_change=4000), 1)[0], "FAIL")  # Reached the target.
        self.assertEqual(pt.deadman_verdict(self.trial(position_change=0), 1)[0], "FAIL")
        self.assertEqual(pt.deadman_verdict(self.trial(further="seen"), 1)[0], "FAIL")
        self.assertEqual(pt.deadman_verdict(self.trial(completion="finite_completed"), 1)[0], "FAIL")
        self.assertEqual(pt.deadman_verdict(dict(self.trial(), lapse=None), 1)[0], "FAIL")
        self.assertEqual(pt.deadman_verdict(dict(self.trial(), continued_motion=[1]), 1)[0], "FAIL")
        self.assertEqual(pt.deadman_verdict({"refused": "arm stop_input_active"}, 1)[0], "FAIL")

    def test_plan_names_the_polarity(self):
        class Args:
            address, drives, cases, image_level = 1, [1, 2, 4], ["B1"], 13
        entries = [e for e in plan_entries(Args) if e["key"] == "io.input-polarity"]
        self.assertEqual(sorted(e["drive"] for e in entries), [1, 2, 4])
        self.assertTrue(all(e["candidate"] == 8 for e in entries))


class SignedTest(unittest.TestCase):
    """Wired bench 21 item 2: the signed path band, W0b/W0c verdicts and the signed route."""

    def test_band_mirrors(self):
        low, high = pt.path_band(1.0, 1.05, 65536, 300)
        self.assertEqual(pt.path_band(1.0, 1.05, -65536, 300), (-high, -low))
        self.assertEqual(pt.path_band(20, 20.1, -70000, 300), (-70000 - 400, -70000 + 400))
        self.assertIsNone(pt.guard_problem(-4500, 1.0, 1.05, -70000, 300))
        self.assertIsNotNone(pt.guard_problem(4500, 1.0, 1.05, -70000, 300))   # The wrong sign leaves the band.
        self.assertIsNotNone(pt.guard_problem(-70500, 20, 20.1, -70000, 300))  # Overrun.
        self.assertIsNone(pt.guard_problem(-200, 2.0, 2.05, -200, 60))

    def test_bounds(self):
        b = pt.signed_bounds(-70000)
        self.assertEqual(b[1], (-70400, 400))
        self.assertEqual(b[2], (-pt.REL_BOUND, pt.REL_BOUND))
        self.assertIsNone(pt.selection_problem({**targets(), 1: -70000}, 0, 0, b))
        self.assertIsNotNone(pt.selection_problem({**targets(), 1: -70000}, 0, 0, pt.signed_bounds(-200)))

    def trial(self, target=-200, timeline=None, **result):
        r = {"outcome": "attributed", "running_observed": True, "position_change": target, "further": "none_seen",
             "state": "succeeded", "execution": "observed", "start": "observed", "completion": "finite_stopped",
             "position_known": True, "missing": [],
             "stop_input_observed": False}
        r.update(result)
        return {"results": {1: r}, "expected": {1: target},
                "timeline": timeline if timeline is not None else [{"address": 1, "change": 0}, {"address": 1, "change": -150}]}

    def test_w0b(self):
        self.assertEqual(pt.signed_verdict(self.trial(), 1, -200)[0], "PASS")
        self.assertEqual(pt.signed_verdict(self.trial(position_change=-202), 1, -200)[0], "PASS")
        for bad in (self.trial(position_change=-197), self.trial(stop_input_observed=True, stop_input_us=5),
                    self.trial(further="seen"), self.trial(outcome="indeterminate"),
                    self.trial(timeline=[{"address": 1, "change": 3}]), dict(self.trial(), guard_stop={"problem": "x"}),
                    dict(self.trial(), continued_motion=[1]), dict(self.trial(), expected={1: 65336}),
                    {"refused": "arm record_sign_unqualified"}):
            self.assertEqual(pt.signed_verdict(bad, 1, -200)[0], "FAIL", bad)
        self.assertEqual(pt.signed_verdict(self.trial(timeline=[{"address": 2, "change": 50}]), 1, -200)[0], "PASS")

    def test_w0c_sixteen_bit_decode(self):
        self.assertEqual(pt.signed_verdict(self.trial(-70000), 1, -70000)[0], "PASS")
        verdict, note = pt.signed_verdict(self.trial(-70000, position_change=-4464), 1, -70000)
        self.assertEqual(verdict, "FAIL")
        self.assertIn("16-bit decode -4464", note)

    def test_signed_target_route(self):
        baseline = {"drives": {"1": {"fields": [{"key": "records.position.target", "index": 1, "register": 0x60,
                                                 "read": "segment.position.1", "value": [0, 5000]}]}}}
        entry = {"drive": 1, "key": "records.position.target", "index": 1, "candidate": [0xFFFF, 0xFF38]}
        facts = {"1": {records.route_purpose("records.position.target"): {}}}
        steps, refusal = records.plan_entry(baseline, entry, "21", facts, restore=False)
        self.assertIsNone(refusal)
        self.assertEqual(steps[0]["write"]["text"], "segment position 1 set target -200 1")
        _, refusal = records.plan_entry(baseline, entry, "13", facts, restore=False)
        self.assertIn("no ordinary setter", refusal["reason"])
        self.assertEqual(records.write_call({"key": "records.position.target", "index": 1}, [0xFFFF, 0xFF38], 1)[2],
                         "segment position 1 set target -200 1")
        self.assertEqual(records.write_call({"key": "records.position.target", "index": 1}, [0xFFFE, 0xEE90], 1)[2],
                         "segment position 1 set target -70000 1")
        self.assertEqual(records.write_call({"key": "records.speed.speed", "index": 2}, 0xFFE2, 1)[2],
                         "segment speed 2 set speed -30 1")
        self.assertEqual(records.write_call({"key": "records.speed.speed", "index": 2}, 30, 1)[2],
                         "segment speed 2 set speed 30 1")

    def test_evidence_estimate(self):
        class Args:
            address, drives, cases, evidence_records, evidence_mib = 1, [1, 2, 4], ["W0b", "W0c"], 20000, 16
        self.assertIn("raise --evidence-records", pt.evidence_problem(Args))  # The 2026-12-10_wb21_w0bc2 run.
        Args.drives = [2]
        self.assertIn("27000", pt.evidence_problem(Args))  # Independent setup and inverse for both cases.
        Args.drives, Args.cases = [2, 4], ["B1"]
        self.assertIsNotNone(pt.evidence_problem(Args))  # B1 used 18648 of 20000 records on two drives.
        Args.evidence_records, Args.evidence_mib = 40000, 32
        self.assertIsNone(pt.evidence_problem(Args))
        Args.drives, Args.cases = [1], ["P11", "P2r", "P3s"]
        self.assertIsNone(pt.evidence_problem(Args))  # One table and eight runs: about 24000 records.
        Args.cases = ["P9s", "P3s"]
        self.assertIsNotNone(pt.evidence_problem(Args))  # Three tables and 8 x 3 runs: about 72000 records.
        Args.evidence_records, Args.evidence_mib = 100000, 64
        self.assertIsNone(pt.evidence_problem(Args))
        Args.cases = ["P5"]
        Args.evidence_records = 2
        self.assertIsNotNone(pt.evidence_problem(Args))

    def test_signed_tables(self):
        self.assertEqual(pt.CASES["P11"]["tables"], {1: {"step": -400, "rpm": 60}})
        self.assertEqual(pt.CASES["P9s"]["tables"][2], {"step": -400, "rpm": 90})
        self.assertEqual(pt.CASES["P9s"]["sentinels"], {1: -1500, 2: 1500, 4: -1500})
        self.assertEqual(pt.CASES["P3s"]["sources"], ("P11", "P9s"))
        for case in ("P11", "P9s"):  # No table row equals its drive's sentinel.
            for address, row in pt.CASES[case]["tables"].items():
                sentinel = pt.CASES[case]["sentinels"][address]
                self.assertNotIn(sentinel, [row["step"] * n for n in range(1, 9)])
                self.assertTrue(all(abs(row["step"] * n) <= pt.REL_BOUND for n in range(1, 9)))

    def test_sentinel_moves(self):
        def trial(record, changes, sentinels=None, repeat=False):
            return {"record": record, "members": list(changes), "repeat": repeat, "sentinels": sentinels or {},
                    "results": {a: {"position_change": c} for a, c in changes.items()}}
        signed = {1: -1500, 2: 1500, 4: -1500}
        self.assertEqual(pt.sentinel_moves([trial(3, {1: 1200, 2: -1200, 4: 900}, signed)]), [])
        self.assertEqual(pt.sentinel_moves([trial(3, {1: 1200, 2: 1501, 4: 900}, signed)]), ["record 3 drive 2 moved +1501"])
        self.assertEqual(pt.sentinel_moves([trial(2, {1: -1499}, {1: -1500})]), ["record 2 drive 1 moved -1499"])
        self.assertEqual(pt.sentinel_moves([trial(2, {1: 100})]), ["record 2 drive 1 moved +100"])  # P3: +100.
        self.assertEqual(pt.sentinel_moves([trial(2, {1: 100}, repeat=True)]), ["record 2 drive 1 moved +100"])

    def test_cases(self):
        self.assertEqual(pt.CASES["W0b"]["record1"], (-200, 60))
        self.assertEqual(pt.CASES["W0c"]["record1"], (-70000, 300))
        self.assertEqual([(t >> 16) & 0xFFFF for t in (-200, -70000)], [0xFFFF, 0xFFFE])
        self.assertEqual([t & 0xFFFF for t in (-200, -70000)], [0xFF38, 0xEE90])

    def test_plan_names_the_polarity(self):
        class Args:
            address, drives, cases, image_level = 1, [1, 2, 4], ["W0b", "W0c"], 21
        entries = [e for e in plan_entries(Args) if e["key"] == "io.input-polarity"]
        self.assertEqual(sorted(e["drive"] for e in entries), [1, 2, 4])


def plan_entries(args):
    """plan()'s write list without a baseline (restoration_plan stubbed)."""
    saved = records.restoration_plan
    records.restoration_plan = lambda *a, **k: {}
    try:
        return pt.plan(args, {}, {})[0]
    finally:
        records.restoration_plan = saved


def facts(address, functions, running=False):
    return {"address": address, "unknown": [], "ages_ms": {"io": 10.0, "read-state": 5.0}, "functions": list(functions),
            "polarity": 0, "running": running, "raw_alarm": 0, "alarm_flag": False}


def member(address, output="relay2", terminal="x1", function=14, trigger_off=True):
    return {"address": address, "output": output, "terminal": terminal, "function": function, "polarity": 0,
            "effect": records.SELECT_EFFECT, "trigger_terminal": "x0", "trigger_off": trigger_off}


class SelectionInterlockTest(unittest.TestCase):
    def test_named_selection_member_row_p(self):
        row = records.decide_participant(facts(1, [12, 14, 15, 16]), "relay2", named=member(1))
        self.assertEqual((row["row"], row["decision"]), ("P", "admit"))

    def test_unnamed_selector_with_trigger_refuses_l6(self):
        row = records.decide_participant(facts(1, [12, 14, 15, 16]), "relay2")
        self.assertEqual(row["row"], "L6")

    def test_selection_member_refusals(self):
        self.assertEqual(records.decide_participant(facts(1, [12, 14, 15, 16]), "relay2",
                                                    named=member(1, trigger_off=False))["row"], "L4")
        self.assertEqual(records.decide_participant(facts(1, [7, 14, 15, 16]), "relay2", named=member(1))["row"], "L4")
        self.assertEqual(records.decide_participant(facts(1, [12, 14, 15, 16], running=True), "relay2",
                                                    named=member(1))["row"], "L4")
        self.assertEqual(records.decide_participant(facts(1, [12, 14, 15, 16]), "relay1", named=member(1))["row"], "L4")

    def test_non_member_limits_admitted(self):
        row = records.decide_participant(facts(2, [1, 2, 3, 0]), "relay2", named=[member(1)])
        self.assertEqual(row["row"], "L7")

    def test_held_outputs(self):
        sel = dict(pt.SELECTION)
        f = {1: facts(1, [12, 14, 15, 16]), 2: facts(2, [1, 2, 3, 0]), 4: facts(4, [1, 2, 3, 0])}
        self.assertIsNone(records.held_selection_problem(["relay2"], "relay1", sel, f))
        self.assertIsNone(records.held_selection_problem(["relay2", "relay1"], "mosfet1", sel, f))
        self.assertIn("trigger output is on", records.held_selection_problem(["mosfet1"], "relay2", sel, f))
        self.assertIn("no PIN selection", records.held_selection_problem(["relay2"], "relay1", None, f))
        f[2] = facts(2, [1, 7, 3, 0])  # a start function on the held relay2 terminal X1
        self.assertIn("start function", records.held_selection_problem(["relay2"], "relay1", sel, f))


if __name__ == "__main__":
    unittest.main()
