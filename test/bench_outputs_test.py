"""Wired bench 06 outputs analysis: rows, edges, brackets, events and classes
from recorded reply shapes; scenario arguments and plans (no port)."""
import io
from contextlib import redirect_stderr
from pathlib import Path
import sys
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import bench_outputs as outputs  # noqa: E402
import bench_probe as probe  # noqa: E402
import bench_records as records  # noqa: E402
import bench_scenarios as scenarios  # noqa: E402


def state_reply(operation, start, motion=0, outputs_bits=0, alarm=0, speed=0):
    """A `read state` terminal in the console's shape (one 0x0006/7 step)."""
    steps = [{"first": 6, "attempted_us": start, "latest_us": start + 9000}]
    return {"ok": True, "operation_id": operation, "address": 4, "steps": steps, "state_blocks": [
        {"block": 0, "raw_motion": motion, "raw_alarm": alarm},
        {"block": 1, "raw_outputs": outputs_bits, "raw_inputs": 0},
        {"block": 2, "raw_speed": speed, "position_words": [0, 0]}]}


def tx(seq, transaction, at, frame):
    raw = bytes(frame) + probe.wire_crc(bytes(frame)).to_bytes(2, "little")
    return {"sequence": seq, "transaction": transaction, "kind": "TX", "at_us": at, "start_us": at, "end_us": at + 700,
            "uncertainty_us": 0, "raw_hex": raw.hex()}


def rx(seq, transaction, end):
    return {"sequence": seq, "transaction": transaction, "kind": "RX", "at_us": end, "start_us": end - 600, "end_us": end,
            "uncertainty_us": 40, "raw_hex": "00"}


CUSTOM_ON = [4, 6, 0, 0x4F, 0, 1]
CUSTOM_OFF = [4, 6, 0, 0x4F, 0, 0]


class SampleTest(unittest.TestCase):
    def test_state_sample_windows_and_values(self):
        s = outputs.state_sample(state_reply(7, 1000, motion=5, outputs_bits=1, alarm=0, speed=60))
        self.assertEqual((s["motion"], s["outputs"], s["speed"]), (5, 1, 60))
        self.assertEqual(s["windows"]["motion"], [1000, 10000])
        self.assertEqual(s["windows"]["outputs"], [1000, 10000])
        self.assertIsNone(outputs.state_sample({"ok": False}))
        self.assertIsNone(outputs.state_sample({"ok": True, "steps": []}))
        self.assertEqual(outputs.sample_value(s, ("motion", outputs.RUNNING)), 1)
        self.assertEqual(outputs.sample_value(s, ("alarm",)), 0)
        self.assertEqual(outputs.sample_value(outputs.state_sample(state_reply(8, 0, motion=24)), ("alarm",)), 1)

    def test_transitions_and_overlapping_brackets(self):
        samples = [outputs.state_sample(state_reply(1, 25000, outputs_bits=0)),
                   outputs.state_sample(state_reply(2, 125000, outputs_bits=1)),
                   outputs.state_sample(state_reply(3, 225000, outputs_bits=1))]
        found = outputs.transitions(samples, ("outputs", 1))
        self.assertEqual(len(found), 1)
        self.assertEqual((found[0]["earliest_us"], found[0]["latest_us"]), (25000, 134000))
        inside = outputs.bracket(60000, found, 1)
        self.assertEqual((inside["status"], inside["relation"]), ("measured", "contains the edge"))
        self.assertEqual(inside["relative_us"], [-35000, 74000])
        # The drive transition bracket ends before the edge: reported, not a fault.
        self.assertEqual(outputs.bracket(150000, found, 1)["relation"], "before the edge")
        self.assertEqual(outputs.bracket(10000, found, 1)["relation"], "after the edge")
        self.assertEqual(outputs.bracket(60000, found, 0)["status"], "not observed")
        self.assertEqual(outputs.bracket(9000000, found, 1)["status"], "not observed")


class AnalyseTest(unittest.TestCase):
    def test_brake_setup_does_not_supply_or_consume_measured_edges(self):
        # Assigning Y0 while enabled left the signal off until the setup enable.
        rows = [dict(start_us=t, end_us=t+100000, expected=expected, status=status)
                for t, expected, status in [(0, None, "recorded"), (100000, None, "recorded"),
                                            (200000, 1, "PASS"), (300000, 1, "PASS")]]
        edges = [dict(at_us=t, active=value) for t, value in
                 [(155000, False), (205000, True), (355000, False)]]
        samples = [outputs.state_sample(state_reply(i, t, motion=m)) for i, (t, m) in
                   enumerate([(0, 0), (60000, 16), (120000, 0), (250000, 16), (320000, 0)])]
        found = outputs.transitions(samples, ("motion", outputs.RELEASED))
        events = outputs.brake_events(rows, edges, found)
        self.assertTrue(events["cycles_complete"])
        self.assertEqual(len(events["setup"]["unpaired_transitions"]), 1)
        self.assertEqual(len(events["pairs"]), 2)
        for incomplete in (edges[:-1], edges[::2], edges + [edges[-1]]):
            self.assertFalse(outputs.brake_events(rows, incomplete, found)["cycles_complete"])
        self.assertFalse(outputs.brake_events(rows, edges, found[:-1])["cycles_complete"])
        rows[-1]["status"] = "indeterminate"
        self.assertFalse(outputs.brake_events(rows, edges, found)["cycles_complete"])

    def setUp(self):
        self.traffic = [tx(1, 1, 100000, CUSTOM_ON), rx(2, 1, 103000), tx(3, 2, 300000, CUSTOM_OFF), rx(4, 2, 303000)]
        self.writes = outputs.wire_writes(self.traffic)
        self.samples = [outputs.state_sample(state_reply(1, 50000, outputs_bits=0)),
                        outputs.state_sample(state_reply(2, 150000, outputs_bits=1)),
                        outputs.state_sample(state_reply(3, 350000, outputs_bits=0))]

    def rows(self):
        return outputs.split_rows([
            {"label": "custom 1", "start_us": 90000, "expect": [
                {"active": False, "write": {"register": 0x4F, "value": 1}, "key": ("outputs", 1), "new": 1,
                 "closure": {"earliest_us": 103500, "latest_us": 104800}, "role": "custom 1"}]},
            {"label": "custom 0", "start_us": 290000, "expect": [
                {"active": True, "write": {"register": 0x4F, "value": 0}, "key": ("outputs", 1), "new": 0,
                 "role": "custom 0"}]}], 500000)

    def test_wire_writes_pair_tx_and_reply(self):
        self.assertEqual([(w["register"], w["value"], w["tx_start_us"], w["ack_end_us"]) for w in self.writes],
                         [(0x4F, 1, 100000, 103000), (0x4F, 0, 300000, 303000)])
        self.assertIsNone(outputs.find_write(self.writes, 0x4F, 1, 200000))
        self.assertEqual(outputs.find_write(self.writes, 0x4F, None, 200000)["value"], 0)

    def test_inverted_edges_pass_with_intervals(self):
        edges = [{"at_us": 105000, "active": False}, {"at_us": 306000, "active": True}]
        result = outputs.analyse(self.rows(), edges, self.samples, self.writes, [])
        self.assertEqual([r["status"] for r in result["rows"]], ["PASS", "PASS"])
        first = result["rows"][0]["intervals"][0]
        self.assertEqual(first["after_tx_start_us"], 5000)
        self.assertEqual(first["after_ack_end_us"], [1960, 2040])
        self.assertEqual(first["after_closure_us"], [200, 1500])
        self.assertEqual(first["drive"]["relation"], "contains the edge")
        self.assertEqual(result["summary"]["by_role"]["custom 1"]["n"], 1)
        self.assertEqual(result["unattributed"], [])

    def test_inverted_reading_missing_and_extra_edges_fail(self):
        wrong = [{"at_us": 105000, "active": True}, {"at_us": 306000, "active": False}]
        result = outputs.analyse(self.rows(), wrong, self.samples, self.writes, [])
        self.assertEqual(result["failed"], ["custom 1", "custom 0"])
        self.assertIn("direction", result["rows"][0]["reason"])
        missing = outputs.analyse(self.rows(), [{"at_us": 105000, "active": False}], self.samples, self.writes, [])
        self.assertIn("missing edge", missing["rows"][1]["reason"])
        extra = outputs.analyse(self.rows(), [{"at_us": 105000, "active": False}, {"at_us": 106000, "active": True},
                                              {"at_us": 306000, "active": True}], self.samples, self.writes, [])
        self.assertIn("extra edge", extra["rows"][0]["reason"])

    def test_lost_edges_and_missing_writes_are_indeterminate(self):
        edges = [{"at_us": 105000, "active": False}, {"at_us": 306000, "active": True}]
        lost = [{"from_us": 295000, "to_us": 320000, "edges_added": 3, "edges_seen": 1}]
        result = outputs.analyse(self.rows(), edges, self.samples, self.writes, lost)
        self.assertEqual(result["indeterminate"], ["custom 0"])
        result = outputs.analyse(self.rows(), edges, self.samples, [], [])
        self.assertIn("write_status", result["rows"][0]["intervals"][0])
        self.assertEqual(result["summary"]["write_missing"], 2)

    def test_unattributed_edge_is_reported(self):
        edges = [{"at_us": 10000, "active": False}, {"at_us": 105000, "active": False}, {"at_us": 306000, "active": True}]
        result = outputs.analyse(self.rows(), edges, self.samples, self.writes, [])
        self.assertEqual(result["unattributed"], [{"at_us": 10000, "active": False}])

    def test_recorded_rows_and_event_pairing(self):
        rows = outputs.split_rows([{"label": "move", "start_us": 0, "expect": None}], 900000)
        samples = [outputs.state_sample(state_reply(1, 0, motion=1)), outputs.state_sample(state_reply(2, 200000, motion=4)),
                   outputs.state_sample(state_reply(3, 600000, motion=1))]
        edges = [{"at_us": 120000, "active": True}, {"at_us": 650000, "active": False}, {"at_us": 800000, "active": True}]
        result = outputs.analyse(rows, edges, samples, [], [])
        self.assertEqual(result["rows"][0]["status"], "recorded")
        events = outputs.pair_events(edges, outputs.transitions(samples, ("motion", outputs.IN_POSITION)), 1)
        self.assertEqual([p.get("event") for p in events["pairs"]], ["clear", "set", None])
        self.assertEqual(len(events["unpaired_edges"]), 1)
        self.assertEqual(events["unpaired_transitions"], [])

    def test_closure_from_operation_results(self):
        move = {"trigger_evidence": {"qualified": True, "earliest_us": 10, "latest_us": 20}}
        action = {"write_evidence": {"qualified": True, "earliest_us": 30, "latest_us": 40}}
        driver = {"evidence_columns": ["register", "write", "qualified", "earliest_us", "latest_us"],
                  "evidence": [[0x4F, False, True, 1, 2], [0x4F, True, True, 50, 60]]}
        self.assertEqual(outputs.closure(move), {"earliest_us": 10, "latest_us": 20})
        self.assertEqual(outputs.closure(action), {"earliest_us": 30, "latest_us": 40})
        self.assertEqual(outputs.closure(driver, 0x4F), {"earliest_us": 50, "latest_us": 60})
        self.assertIsNone(outputs.closure(driver, 0x4C))
        self.assertIsNone(outputs.closure({"write_evidence": {"qualified": False}}))


class ClassTest(unittest.TestCase):
    def test_mapping_class(self):
        self.assertEqual(outputs.mapping_class(1, 1, 0), "after")
        self.assertEqual(outputs.mapping_class(1, 1, 1), "before")
        self.assertEqual(outputs.mapping_class(1, 0, 1), "not_separated")


FIRMWARE = ROOT / "test" / "bench_outputs_test.py"  # Any existing file: the record hashes it, no flash.


class ScenarioArgumentsTest(unittest.TestCase):
    def args(self, *extra):
        return scenarios.arguments(["--scenario", "outputs", "--plan-only", "--firmware", str(FIRMWARE), *extra])

    def refused(self, *extra):
        with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            self.args(*extra)

    def test_case_address_image_and_removed_experiment(self):
        args = self.args("--case", "O1", "--address", "4", "--image-level", "06")
        self.assertEqual(args.repetitions, 10)
        self.refused("--case", "O1", "--address", "1", "--image-level", "06")
        self.refused("--case", "O1", "--address", "4", "--image-level", "05")
        self.refused("--case", "O12", "--address", "4", "--image-level", "06")
        self.refused("--case", "O10", "--address", "4", "--image-level", "06")  # D9 removed (Implement 3).
        self.refused("--case", "O11", "--address", "4", "--image-level", "06")
        self.refused("--case", "O1", "--address", "4", "--image-level", "06", "--repetitions", "21")
        self.refused("--scenario", "y0-map", "--repetitions", "3")

    def test_only_runnable_cases_have_write_plans(self):
        self.assertEqual(set(outputs.CASES), {"O1", "O2", "O3", "O4", "O5", "O6", "O7", "O7h", "O8", "O9"})
        self.assertEqual(outputs.CASES.keys(), scenarios.OUTPUT_WRITES.keys())
        self.assertEqual({case["kind"] for case in outputs.CASES.values()}, outputs.RUNNERS.keys())

    def test_every_case_plans_an_admissible_restoration_before_the_port(self):
        baseline = records.load_baseline()
        for case in outputs.CASES:
            plan = scenarios.folder_plan(self.args("--case", case, "--address", "4", "--image-level", "06"), baseline)
            self.assertTrue(plan["restoration_plan"]["admissible"], (case, plan["restoration_plan"]["refused"]))
            self.assertEqual(plan["cases"][0]["id"], case)
            self.assertFalse([w for w in plan["case_writes"] if w["refusal"]], case)
            commands = " ".join(plan["commands"])
            self.assertNotIn("experiment", commands)
            self.assertEqual("home restore" in commands, case in ("O7", "O7h"))
            self.assertIn("outputs.json", plan["expected_evidence"]["controller-timestamped"])
        o7 = scenarios.folder_plan(self.args("--case", "O7", "--address", "4", "--image-level", "06"), baseline)
        snapshot = [s for s in o7["restoration_plan"]["steps"] if s["route"] == "snapshot"]
        self.assertEqual([(s["snapshot"], s["words"]) for s in snapshot], [("home", [24, 120, 60, 100, 0, 0])])



def homed_sample(position, motion=outputs.HOMED, speed=0, alarm=0):
    words = [(position >> 16) & 0xFFFF, position & 0xFFFF]
    return {"motion": motion, "speed": speed, "alarm": alarm, "position_words": words}


class HomeFromHomedTest(unittest.TestCase):
    """Backlog: home 35 completion from an already-homed state (wired bench 06 O7 left it open)."""

    def rows(self, edges, lost=()):
        rows = outputs.split_rows([
            {"label": "move +200 (1)", "start_us": 100_000, "expect": None},
            {"label": "home 35 from homed (1)", "start_us": 1_000_000,
             "expect": [{"active": True, "role": "homed-clear"}, {"active": False, "role": "homed-set"}]},
            {"label": "restoration", "start_us": 3_000_000, "expect": None}], 4_000_000)
        return outputs.analyse(rows, edges, [], [], list(lost))["rows"]

    def trial(self, before=200, after=0, **after_changes):
        a = dict(outputs.homed_state(homed_sample(after)), **after_changes)
        return {"index": 1, "before": outputs.homed_state(homed_sample(before)), "after": a,
                "home": {"ok": False, "outcome": "observation_limit"}}

    # Recorded shape (wired bench 06, o7_imageb): Y0 off 27 ms after the request for 12.7 ms.
    PULSE = [{"at_us": 1_027_000, "active": True}, {"at_us": 1_039_700, "active": False}]

    def test_pulse_and_zeroed_state_pass(self):
        v = outputs.home_homed_verdicts([self.trial()], self.rows(self.PULSE))
        self.assertEqual(v["controller-timestamped"][0], "PASS")
        self.assertIn("'median': 12700", v["controller-timestamped"][1])
        self.assertEqual(v["drive-reported"][0], "PASS")
        self.assertIn("observation_limit", v["drive-reported"][1])

    def test_missing_extra_or_reversed_edges_fail(self):
        for edges in (self.PULSE[:1], self.PULSE + [{"at_us": 1_500_000, "active": True}],
                      [dict(e, active=not e["active"]) for e in self.PULSE], []):
            with self.subTest(edges=edges):
                self.assertEqual(outputs.home_homed_verdicts([self.trial()], self.rows(edges))
                                 ["controller-timestamped"][0], "FAIL")

    def test_overwritten_edges_are_indeterminate(self):
        rows = self.rows(self.PULSE, lost=[{"from_us": 1_010_000, "to_us": 1_020_000}])
        self.assertEqual(outputs.home_homed_verdicts([self.trial()], rows)["controller-timestamped"][0], "indeterminate")

    def test_state_after_the_home_is_judged(self):
        rows = self.rows(self.PULSE)
        for changes in ({"position": 200}, {"homed": False}, {"running": True}, {"speed": 3}, {"alarm": True}):
            with self.subTest(changes=changes):
                trial = self.trial(**changes)
                self.assertEqual(outputs.home_homed_verdicts([trial], rows)["drive-reported"][0], "FAIL")
        self.assertEqual(outputs.home_homed_verdicts([self.trial(before=0)], rows)["drive-reported"][0], "indeterminate")
        self.assertEqual(outputs.home_homed_verdicts([], rows)["drive-reported"][0], "NOT RUN")
        lost = dict(self.trial(), after={"read": False})
        self.assertEqual(outputs.home_homed_verdicts([lost], rows)["drive-reported"][0], "indeterminate")

    def run_case(self, before_motion=outputs.HOMED, outcome="observation_limit", first_motion=outputs.HOMED):
        calls = []
        reads = iter([homed_sample(5000, first_motion)] + [homed_sample(200, before_motion)] * 3 +
                     [homed_sample(0)] * 3)
        live = type("Live", (), {})()
        live.args = type("Args", (), {"repetitions": 1})()
        live.rows, live.observations, live.snapshots = [], [], {}
        live.state = lambda: calls.append(("read-state",)) or {"sample": next(reads)}
        live.view = lambda: calls.append(("bench",))
        live.call = lambda name, **kw: calls.append((name, kw.get("stop_policy"))) or {"outcome": "observed"}

        def home(live_, method, unobserved_ok=False):
            calls.append(("home", method, unobserved_ok))
            return {"ok": outcome == "observed", "outcome": outcome, "started_us": 1_000_000 + len(calls)}

        def move(live_, steps, stop_after_s=None):
            calls.append(("move", steps))
            return {"ok": True, "outcome": "observed", "started_us": 500_000}, None

        patches = [mock.patch.object(outputs, "io_write", lambda live_, key, value: calls.append(("write", key, value))),
                   mock.patch.object(outputs, "_fresh_motion_reads", lambda live_: None),
                   mock.patch.object(outputs, "_profile", lambda live_, action: {"current": [30]}),
                   mock.patch.object(outputs, "relation_refresh", lambda live_: None),
                   mock.patch.object(outputs, "profile_refresh", lambda live_: None),
                   mock.patch.object(outputs, "state_sample", lambda reply: reply["sample"]),
                   mock.patch.object(outputs, "_home", home), mock.patch.object(outputs, "move", move)]
        for patch in patches:
            patch.start()
        try:
            outputs.run_home_homed(live)
        finally:
            for patch in patches:
                patch.stop()
        return calls, live

    def test_runner_order_reconciles_an_unobserved_home_once(self):
        calls, live = self.run_case()
        events = [c for c in calls if c[0] in ("write", "move", "home", "stop")]
        self.assertEqual(events, [("write", "homing.auxiliary", 7), ("write", "io.y0", 3), ("move", 200),
                                  ("home", 35, True), ("stop", "fast")])
        self.assertEqual(live.observations[0]["after"]["position"], 0)
        self.assertEqual([r["label"] for r in live.rows], ["move +200 (1)", "home 35 from homed (1)"])
        calls, _ = self.run_case(outcome="observed")
        self.assertNotIn(("stop", "fast"), calls)

    def test_runner_homes_first_when_not_homed_and_refuses_an_unhomed_start(self):
        calls, live = self.run_case(first_motion=0)
        self.assertEqual([c for c in calls if c[0] == "home"], [("home", 35, False), ("home", 35, True)])
        self.assertEqual(live.rows[0]["label"], "setup home 35")
        with self.assertRaisesRegex(probe.BenchError, "not homed and stationary"):
            self.run_case(before_motion=0)

    def test_plan_restores_y0_auxiliary_and_the_home_window(self):
        args = scenarios.arguments(["--scenario", "outputs", "--plan-only", "--firmware", str(FIRMWARE), "--case", "O7h",
                                    "--address", "4", "--image-level", "20"])
        self.assertEqual(args.repetitions, 5)
        plan = scenarios.folder_plan(args, records.load_baseline())
        self.assertTrue(plan["restoration_plan"]["admissible"], plan["restoration_plan"]["refused"])
        self.assertEqual({(w["drive"], w["key"]) for w in plan["write_list"] if w["candidate"] is not None},
                         {(4, "io.y0"), (4, "homing.auxiliary"), (4, "homing.method")})
        self.assertEqual({w["drive"] for w in plan["write_list"]}, {4})
        snapshot = [s for s in plan["restoration_plan"]["steps"] if s["route"] == "snapshot"]
        self.assertEqual([s["snapshot"] for s in snapshot], ["home"])
        self.assertIn("home 35 from that homed state", plan["cases"][0]["assertion"])


if __name__ == "__main__":
    unittest.main()
