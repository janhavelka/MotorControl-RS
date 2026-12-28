"""Wired bench 19 harness: pure checks, case selection and the scenario record.
Runs without pyserial: the module must import it only where a port opens."""
import itertools
import sys
import types
import unittest
from unittest import mock
from pathlib import Path

sys.modules["serial"] = None  # CI runners have no pyserial.
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import bench_multi as multi  # noqa: E402
import bench_records as records  # noqa: E402
from bench_session import verify_restoration  # noqa: E402


def sample(address, operation, position):
    return dict(address=address, target=address, operation_id=operation, binding=5, serial=1,
                motion=0, speed=0, alarm=0, position_words=[0, position])


def group_stop():
    return dict(ok=True, state="succeeded", count=len(multi.DRIVES), declaration=4, binding_generation=5,
                host_serial={"generation": 1}, group_kind="stop", operation_id=10, stop_policy="normal",
                members=[dict(address=a, operation_id=10+a, admission="admitted",
                              completion="observed", outcome="observed", execution="acknowledged",
                              uncertain=False, state="succeeded") for a in multi.DRIVES])


def finding(address, outcome=1, known=True):
    return {"address": address, "outcome": outcome, "raw_model": 20202, "identity_known": known,
            "identity_ambiguous": False, "identity": [20202, 41, address, address] if known else [0, 0, 0, 0]}


def ended(**changes):
    value = {"phase": 4, "outcome": 1, "requests": 16, "findings": [finding(a) for a in multi.DRIVES],
             "silent": list(multi.EXPECTED_SILENT), "settles": 5, "settle": "recovered", "late_bytes": 0,
             "boundary_required": True, "boundary_crossed": False, "restored": False}
    value.update(changes)
    return value


RESTORED = dict(ended(), phase=5, boundary_crossed=True, restored=True)
REFUSED = {"probe": "busy", "frames": 0, "restore": "recovery_required"}


class DiscoveryBoundaryTests(unittest.TestCase):
    def test_restoration_checks_address_tuple_and_one_explicit_recovery(self):
        serial = {"baud": 115200, "format": "8N1"}
        scan = {"original_tuple": serial, "original_target": [4, 4, 57], "restored": True}
        host = {"active": serial, "active_known": True, "blocked": False, "configuring": False}
        wiring = {"target": 4, "address": 4, "generation": 57}
        recovered = {"ok": True, "outcome": "recovered"}
        record = {"scan": scan, "after": {"host": host, "wiring": wiring}}
        verify_restoration(record)
        wiring["generation"] = 58
        with self.assertRaisesRegex(multi.probe.BenchError, "restoration disagrees"):
            verify_restoration(record)
        record["scan_recovery"] = recovered
        verify_restoration(record)
        for field, value in (("generation", 57), ("generation", 59), ("address", 1), ("target", 1)):
            after = {"host": host, "wiring": dict(wiring, **{field: value})}
            with self.subTest(field=field, value=value), self.assertRaises(multi.probe.BenchError):
                verify_restoration(dict(record, after=after))
        after = {"host": dict(host, active={"baud": 38400, "format": "8N1"}), "wiring": wiring}
        with self.assertRaises(multi.probe.BenchError):
            verify_restoration(dict(record, after=after))

    def run_boundary(self, case, address=None, change=None, *, extra_rx=0, restore_change=None,
                     recovery_ok=True, interrupt=False):
        if case == "D2":
            end = ended()
            tokens = multi.PAST_SILENT
        else:
            end = ended(outcome=6, requests=5, silent=[], settles=0, settle="none", boundary_required=False,
                        findings=[finding(1), finding(2), finding(3, outcome=5, known=False)])
            tokens = multi.SCAN
        for item in end["findings"]:
            item["target"] = [0, item.pop("address")]
            if item["target"][1] == address:
                item.update(change)
        restored = dict(end, phase=5, boundary_crossed=case == "D2", restored=True)
        if restore_change:
            restored.update(restore_change)
        probe_after = {"ok": True, "outcome": "success"}
        recovery = "recovered" if recovery_ok else "expired"
        replies = {"probe": [{"result": "busy"}, probe_after] if case == "D2" else [probe_after],
                   "discover": [{"result": "recovery_required"}, {"ok": True, "result": "accepted"},
                                {"ok": True, "result": "accepted"}],
                   "recover": [{"ok": recovery_ok, "outcome": recovery}]}
        live = mock.Mock(detail={})
        before = dict(started=21, frames=21, failed=0, timeouts=0, rx_bytes=147, discarded=0)
        if case == "D2":
            end_stats = dict(started=32, frames=27, failed=5, timeouts=5, rx_bytes=207, discarded=0)
            live.stats.side_effect = [before, end_stats, end_stats,
                                      dict(end_stats, started=33, frames=28, rx_bytes=214 + extra_rx)]
        else:
            live.stats.side_effect = [before, dict(started=27, frames=26, failed=1, timeouts=1,
                                                  rx_bytes=194 + extra_rx, discarded=0)]
        live.inspect.side_effect = [end, restored]
        live.checked.return_value = {"result": "accepted"}
        def call(name, **kwargs):
            reply = replies[name].pop(0)
            if interrupt and reply is probe_after:
                raise multi.probe.BenchError("lost final probe")
            return reply
        live.call.side_effect = call
        if interrupt:
            with self.assertRaisesRegex(multi.probe.BenchError, "lost final probe"):
                multi.boundary(live, tokens, case)
        else:
            multi.boundary(live, tokens, case)
        live.checked.assert_called_once_with("discover", host_args=tokens)
        self.assertEqual(live.inspect.call_count, 2)
        self.assertTrue(all(not pending for pending in replies.values()))
        detail = live.detail[case]
        self.assertEqual(detail["recover"]["outcome"], recovery)
        self.assertEqual(detail["restore"], "accepted")
        self.assertEqual(detail["finish"], "accepted")
        if interrupt:
            self.assertEqual(detail["scan_restored"], restored)
            self.assertNotIn("verdict", detail)
            live.run.verdict.assert_not_called()
            return
        failed = change or extra_rx or restore_change or not recovery_ok
        self.assertEqual(detail["probe_after"], "success")
        self.assertEqual(detail["verdict"], "FAIL" if failed else "PASS")
        self.assertEqual(detail["ended"]["settles"], 5 if case == "D2" else 0)
        self.assertEqual(detail["ended"]["silent"], multi.EXPECTED_SILENT if case == "D2" else [])
        if case == "D3":
            self.assertEqual([(f["address"], f["outcome"]) for f in detail["ended"]["findings"]][-1], (3, 5))
        grade = live.run.verdict.call_args.args
        self.assertEqual(grade[:3], (case, "drive-reported", "FAIL" if failed else "PASS"))
        for saved in (detail["ended"], detail["restored"]):
            for item, original in zip(saved["findings"], end["findings"], strict=True):
                self.assertEqual(item["identity_ambiguous"], original["identity_ambiguous"])
                self.assertEqual(item["identity_known"], original["identity_known"])
                self.assertEqual(item["identity"], original["identity"])

    def test_clean_controls(self):
        for case in ("D2", "D3"):
            with self.subTest(case=case):
                self.run_boundary(case)

    def test_discovery_traffic_and_recovery(self):
        for case in ("D2", "D3"):
            for fault in (dict(extra_rx=1), dict(restore_change={"late_bytes": 1}),
                          dict(restore_change={"requests": 17}), dict(recovery_ok=False), dict(interrupt=True)):
                with self.subTest(case=case, fault=fault):
                    self.run_boundary(case, **fault)

    def test_all_expected_responders_require_consistent_identity(self):
        for case, addresses in (("D2", multi.DRIVES), ("D3", (1, 2))):
            for address in addresses:
                for change in (
                    {"identity": [0x1234, 41, address, address], "identity_ambiguous": True},
                    {"identity": [0x4EEA, 41, 8, address], "identity_ambiguous": True},
                    {"identity_ambiguous": True},
                    {"raw_model": 0x1234, "identity": [0x1234, 41, address, address]},
                    {"identity": [0x4EEA, 42, address, address]},
                    {"identity": [0x4EEA, 41, address, 8]},
                    {"identity_known": False, "identity": [0, 0, 0, 0]},
                ):
                    with self.subTest(case=case, address=address, change=change):
                        self.run_boundary(case, address, change)


class MultiTests(unittest.TestCase):
    def test_d1_counts_every_reply_byte(self):
        replies = [{"command": "probe", "address": a, "ok": True, "answered": a} for a in multi.DRIVES]
        good = {"started": 6, "frames": 6, "failed": 0, "timeouts": 0, "rx_bytes": 60, "discarded": 0}
        self.assertEqual(multi.d1_verdict(good, replies)[0], "PASS")
        for key, value in (("rx_bytes", 61), ("discarded", 1), ("failed", 1), ("started", 7)):
            with self.subTest(key=key):
                self.assertEqual(multi.d1_verdict(dict(good, **{key: value}), replies)[0], "FAIL")
        foreign = replies[:2] + [dict(replies[2], answered=3)]
        self.assertEqual(multi.d1_verdict(good, foreign)[0], "FAIL")

    def test_d2_requires_silence_boundary_and_refusals(self):
        self.assertEqual(multi.d2_problems(ended(), REFUSED, RESTORED), [])
        bad = [(ended(silent=[3, 5, 6, 7]), REFUSED, RESTORED),
               (ended(requests=17), REFUSED, RESTORED),
               (ended(late_bytes=7, settle="late_bytes"), REFUSED, RESTORED),
               (ended(boundary_required=False), REFUSED, RESTORED),
               (ended(findings=[finding(1), finding(2), finding(4, known=False)]), REFUSED, RESTORED),
               (ended(), dict(REFUSED, probe="accepted"), RESTORED),
               (ended(), dict(REFUSED, frames=1), RESTORED),
               (ended(), REFUSED, dict(RESTORED, boundary_crossed=False))]
        for args in bad:
            with self.subTest(args=args):
                self.assertTrue(multi.d2_problems(*args))

    def test_d3_keeps_todays_interlock(self):
        end = ended(outcome=6, requests=5, silent=[], settles=0, settle="none", boundary_required=False,
                    findings=[finding(1), finding(2), finding(3, outcome=5, known=False)])
        self.assertEqual(multi.d3_problems(end, {"restore": "recovery_required"}, dict(end, phase=5, restored=True)), [])
        self.assertTrue(multi.d3_problems(dict(end, silent=[3]), {"restore": "recovery_required"}, dict(end, phase=5, restored=True)))
        self.assertTrue(multi.d3_problems(end, {"restore": "accepted"}, dict(end, phase=5, restored=True)))
        self.assertTrue(multi.d3_problems(dict(end, requests=6), {"restore": "recovery_required"},
                                         dict(end, phase=5, restored=True)))

    def test_targets_errors_and_group_verdict(self):
        origins, start = {1: 100, 2: 200, 4: 300}, {1: 150, 2: 250, 4: 350}
        intents = {1: ("absolute", 2000), 2: ("relative", -800), 4: ("absolute", 0)}
        self.assertEqual(multi.member_targets(origins, intents, start), {1: 2100, 2: -550, 4: 300})
        ok = {"label": "a", "ok": True, "errors": multi.endpoint_errors({1: 10, 2: 20}, {1: 9, 2: 22})}
        self.assertEqual(multi.g_verdict([ok], 2)[0], "PASS")
        self.assertEqual(multi.g_verdict([ok], 1)[0], "FAIL")
        self.assertEqual(multi.g_verdict([ok, {"label": "b", "ok": False, "state": "refused", "error": "unavailable"}], 2)[0], "FAIL")

    def test_stale_member_reads(self):
        reply = {"members": [{"address": 1, "read_state": "succeeded", "status": "OK", "state_known": False},
                             {"address": 2, "read_state": "succeeded", "status": "OK", "state_known": True},
                             {"address": 4, "read_state": "failed", "status": "TIMEOUT", "state_known": False}]}
        self.assertEqual(multi.stale_members(reply), [1])

    def test_stop_evidence_gates_later_plans(self):
        stop = group_stop()
        ids = itertools.count(15)
        still = multi.stopped_states(types.SimpleNamespace(read_state=lambda a: sample(a, next(ids), 500)))
        start, end = {1: 0, 2: 0, 4: 0}, {1: 1500, 2: -1500, 4: 1500}
        self.assertEqual(multi.stop_problems(stop, still, start, end), [])
        self.assertTrue(multi.stop_problems(stop, {a: sample(a, 15, 500) for a in multi.DRIVES}, start, end))
        failed = dict(stop, ok=False, state="failed", members=[dict(m, completion="not_observed") for m in stop["members"]])
        self.assertTrue(multi.stop_problems(failed, still, start, end))                       # failed stop
        self.assertTrue(multi.stop_problems(stop, still, start, {1: 1500, 2: 0, 4: 1500}))  # unmoved member
        running = {**still, 4: {"motion": multi.stops.RUNNING, "speed": 60}}
        self.assertTrue(multi.stop_problems(stop, running, start, end))                       # still running
        with self.assertRaisesRegex(multi.probe.BenchError, r"members \[4\] not stationary"):
            multi.require_stationary(running)
        multi.require_stationary(still)
        self.assertTrue(multi.stop_problems(None, still, start, end))

    def test_r1_rows(self):
        words = [0, 100, 100, 60, 0, 1000]
        row = {"address": 1, "probe": "success", "identity": True, "config": True, "state": True,
               "move": {"ok": True, "accepted": True, "execution": "acknowledged", "outcome": "observed",
                        "travel": 1000, "settled": True},
               "stop_fast": {"travel": 950, "settled": True, "stop": "observed", "accepted": True,
                             "execution": "acknowledged", "outcome": "cancelled", "interrupted_by_stop": True},
               "group": {"ok": True, "accepted": True, "state": "succeeded", "travel": 500},
               "profile": {"address": 1, "original": words, "restored": words, "readback": words, "equal": True},
               "baseline": {"address": 1, "verified": True, "words": words, "readback": words, "selected": words}}
        self.assertEqual(multi.r1_problems([row]), [])
        self.assertTrue(multi.r1_problems([dict(row, move=dict(row["move"], execution="unknown"))]))
        self.assertTrue(multi.r1_problems([dict(row, stop_fast=dict(row["stop_fast"], travel=3000))]))
        self.assertTrue(multi.r1_problems([dict(row, stop_fast=dict(row["stop_fast"], stop="unknown"))]))
        for change in (dict(outcome="deadline"), dict(outcome="transport_error"), dict(interrupted_by_stop=False),
                       dict(execution="unknown"), dict(accepted=False)):
            with self.subTest(change=change):
                self.assertTrue(multi.r1_problems([dict(row, stop_fast=dict(row["stop_fast"], **change))]))
        self.assertTrue(multi.r1_problems([dict(row, group={"ok": True, "state": "succeeded", "travel": 0})]))
        # Audit F3: a row without the same-drive restore comparison, or with a different readback, fails.
        self.assertTrue(multi.r1_problems([{k: v for k, v in row.items() if k != "profile"}]))
        self.assertTrue(multi.r1_problems([dict(row, profile=dict(row["profile"], readback=words[:5] + [4000],
                                                                       equal=False))]))
        for field in ("original", "restored", "readback"):
            with self.subTest(field=field):
                different = dict(row["profile"], **{field: words[:5] + [4000]})
                self.assertTrue(multi.r1_problems([dict(row, profile=different)]))

    def test_case_selection_and_record(self):
        base = ["--group", "MOTION", "--run-dir", "x", "--firmware", "x", "--commit", "c"]
        self.assertEqual(multi.selected_cases(multi.arguments(base)), ["G1", "G2", "G3", "G4"])
        self.assertEqual(multi.selected_cases(multi.arguments(base + ["--cases", "R1"])), ["R1"])
        with self.assertRaises(SystemExit):
            multi.arguments(base + ["--cases", "G3", "R1"])
        args = multi.arguments(base + ["--cases", "G3", "G4"])
        self.assertEqual(multi.selected_cases(args), ["G3", "G4"])
        with self.assertRaises(SystemExit):
            multi.arguments(["--group", "D2", "--cases", "G3", "--run-dir", "x", "--firmware", "x", "--commit", "c"])
        baseline = records.load_baseline()
        record = multi.scenario_record(args, {"path": "x", "sha256": "0" * 64}, "c", baseline)
        self.assertEqual([c["id"] for c in record["cases"]], ["G3", "G4"])
        self.assertNotIn("R1 per drive", " ".join(record["commands"]))
        with self.assertRaisesRegex(multi.probe.BenchError, "independent minimum and activation"):
            multi.check_motion_evidence(record, baseline)
        reads = baseline["drives"]["4"]["reads"]
        relation = dict(address=4, raw_word=30, minimum_rpm=47, config=reads["config"]["raw"],
                        input_functions=reads["io"]["raw"][1:5], evidence="synthetic control")
        for activation in (None, "synthetic activation witness"):
            args.group_relations = {4: dict(relation, activation_evidence=activation)}
            if activation is None:
                with self.assertRaises(multi.probe.BenchError):
                    multi.scenario_record(args, record["image"], "c", baseline)
            else:
                planned = multi.scenario_record(args, record["image"], "c", baseline)
                multi.check_motion_evidence(planned, baseline)
        r1 = multi.scenario_record(multi.arguments(base + ["--cases", "R1"]), record["image"], "c", baseline)
        self.assertNotIn("group plan submit", " ".join(r1["commands"]))
        self.assertEqual({(e["drive"], e["key"]) for e in record["write_list"]},
                         {(a, k) for a in multi.DRIVES for k in ("profile.acceleration", "profile.deceleration",
                                                                  "profile.speed", "profile.target")})
        reads = multi.scenario_record(multi.arguments(["--group", "D2", "--run-dir", "x", "--firmware", "x", "--commit", "c"]),
                                      {"path": "x", "sha256": "0" * 64}, "c", baseline)
        self.assertEqual(reads["write_list"], [])
        self.assertIn("past-silent", reads["commands"][0])


def member(address, tx_end, earliest, latest, **changes):
    value = {"address": address, "start_tx_complete": True, "start_tx_end_us": tx_end, "running_observed": True,
             "running_earliest_us": earliest, "running_latest_us": latest, "completion": "observed"}
    value.update(changes)
    return value


def g1_trial(mode, index, offset=0, **member_changes):
    members = [member(1, offset + 1000, offset + 30000, offset + 41000),
               member(2, offset + 1600, offset + 31000, offset + 42000),
               member(4, offset + 2100, offset + 32000, offset + 43000, **member_changes)]
    return {"label": "G1 %s %d" % (mode, index), "mode": mode, "ok": True, "errors": {1: 0, 2: 1, 4: -1},
            "terminal": {"ok": True, "members": members, "started_us": offset, "finished_us": offset + 2_500_000}}


class G1TimingTests(unittest.TestCase):
    """Audit F9: G1 timing evidence apart from the endpoint check."""

    def test_distributions_per_mode(self):
        trials = [g1_trial("staged", 1), g1_trial("staged", 2, offset=10_000_000), g1_trial("sequential", 1)]
        timing = multi.g1_timing(trials)
        self.assertEqual(timing["missing"], [])
        staged = timing["modes"]["staged"]
        self.assertEqual(staged["plans"], 2)
        self.assertEqual(staged["start_tx_spread_us"], {"n": 2, "min": 1100, "median": 1100, "max": 1100})
        self.assertEqual(staged["running_bound_spread_us"]["max"], 13000)  # 43000 - 30000.
        self.assertEqual(staged["duration_us"]["median"], 2_500_000)
        self.assertEqual(staged["running_after_tx_us"]["4"]["min"], 40900)
        verdict, reason, _ = multi.g1_verdict(trials, 2)
        self.assertEqual(verdict, "PASS")
        self.assertIn("start TX spread 1.1/1.1/1.1 ms", reason)

    def test_missing_member_evidence_is_indeterminate(self):
        for changes in ({"start_tx_complete": False}, {"running_observed": False}, {"completion": "not_observed"},
                        {"start_tx_end_us": None}):
            with self.subTest(changes=changes):
                trials = [g1_trial("staged", 1, **changes), g1_trial("sequential", 1)]
                timing = multi.g1_timing(trials)
                self.assertEqual(len(timing["missing"]), 1)
                self.assertIn("drive 4", timing["missing"][0])
                verdict, reason, _ = multi.g1_verdict(trials, 2)
                self.assertEqual(verdict, "indeterminate")
                self.assertIn("timing evidence missing", reason)

    def test_endpoint_fail_stays_fail(self):
        bad = dict(g1_trial("staged", 1), errors={1: 0, 2: 9, 4: 0})
        self.assertEqual(multi.g1_verdict([bad], 2)[0], "FAIL")
        self.assertEqual(multi.g1_verdict([dict(bad, terminal={})], 2)[0], "FAIL")

    def test_failed_plan_adds_no_sample(self):
        refused = {"label": "G1 staged 2", "mode": "staged", "ok": False, "state": "refused", "error": "busy"}
        timing = multi.g1_timing([g1_trial("staged", 1), refused])
        self.assertEqual(timing["modes"]["staged"]["plans"], 1)
        self.assertEqual(multi.g1_verdict([g1_trial("staged", 1), refused], 2)[0], "FAIL")


class G2CauseTests(unittest.TestCase):
    """Audit F9: G2 passes only for the documented zero-displacement refusal."""

    ORIGINS = {1: 100, 2: 200, 4: 300}

    def refusal(self, **changes):
        value = {"label": "G2", "state": "refused", "error": "invalid", "frames": 0, "accepted": False,
                 "start": {1: 28543, 2: 5000, 4: 7000}, "intents": {"1": ["absolute", 28443]},
                 "terminal": {"address": 1, "operation_id": 0, "result": "invalid"}}
        value.update(changes)
        return value

    def test_documented_refusal_passes(self):
        verdict, reason = multi.g2_verdict(self.refusal(), self.ORIGINS)
        self.assertEqual(verdict, "PASS")
        self.assertIn("refused invalid at member 1", reason)

    def test_other_refusals_fail(self):
        for changes in ({"error": "busy"}, {"error": "unavailable"}, {"frames": 1},
                        {"terminal": {"address": 2, "operation_id": 0}}, {"terminal": {"address": 1, "operation_id": 7}},
                        {"state": "succeeded", "error": None, "accepted": True}):
            with self.subTest(changes=changes):
                self.assertEqual(multi.g2_verdict(self.refusal(**changes), self.ORIGINS)[0], "FAIL")

    def test_target_off_the_reference_is_indeterminate(self):
        moved = self.refusal(start={1: 28600, 2: 5000, 4: 7000})
        self.assertEqual(multi.g2_verdict(moved, self.ORIGINS)[0], "indeterminate")
        self.assertEqual(multi.g2_verdict(self.refusal(intents={}), self.ORIGINS)[0], "indeterminate")

    def test_recorded_wired_bench_19_refusal(self):
        """2026-11-24 wb19 motion_e: refused invalid at member 1, operation 0, no frame."""
        recorded = self.refusal(start={"1": 28543}, intents={"1": ["absolute", -1]})
        self.assertEqual(multi.g2_verdict(recorded, {1: 28544})[0], "PASS")


class ProfileConsole:
    """Keep the saved snapshot independent of the words a move left in RAM."""
    synchronized = True

    def __init__(self, case, failure=None, drive=1):
        baseline = records.load_baseline()
        args = multi.arguments(["--group", "MOTION", "--run-dir", "x", "--firmware", "x", "--commit", "c",
                                "--cases", case])
        scenario = multi.scenario_record(args, {"path": "x", "sha256": "0"*64}, "c", baseline)
        self.live = multi.Live(multi._Run(scenario, None), baseline, args)
        self.live.console = self
        self.failure, self.drive = failure, drive
        self.address, self.binding = 1, 21
        self.words = {a: list(baseline["drives"][str(a)]["reads"]["motion-profile"]["raw"]) for a in multi.DRIVES}
        self.saved = None
        self.log = []

    def command(self, name, **kw):
        a = kw.get("address", self.address)
        fault = self.failure if a == self.drive else None
        if name == "motion-profile":
            action, = kw["host_args"]
            self.log.append((action, a))
            if action == "inspect":
                return dict(ok=True, saved=self.saved is not None, pending=False, restore_unsettled=False)
            if action == "forget":
                self.saved = None
                return dict(ok=True)
            if self.saved is None:
                self.saved = list(self.words[a])
            if action == "restore":
                self.words[a] = list(self.saved)
                if fault == "lost restore":
                    raise multi.probe.BenchError("lost restore")
            current = list(self.words[a])
            if action == "read" and fault == "stage input changed" and self.log.count(("read", a)) == 3:
                current[-1] += 1
            if action == "read" and fault == "bad restore" and ("restore", a) in self.log:
                current[-1] += 1
            return dict(ok=True, session_ok=True, pending=False, address=a, closure_earliest_us=12345,
                        saved=True, id=len(self.log), configuration_generation=5, closure_qualified=True,
                        binding_generation=self.binding,
                        serial_generation=1, write_serial_generation=2 if fault == "serial" else 1,
                        write_binding_generation=self.binding + int(fault == "binding"), restored=action == "restore",
                        original=list(self.saved), current=current, restore_unsettled=False,
                        write_execution_unknown=False, execution_unknown=False)
        self.log.append((name, a))
        if name == "useaddr":
            self.address, self.binding = a, self.binding + 1
        if name == "wiring":
            return dict(ok=True, address=a, generation=self.binding)
        if name == "motion-profile-stage":
            before = self.words[a]
            stage = list(map(int, kw["host_args"][:5]))
            self.words[a] = [before[0], *stage]
            if fault == "lost stage":
                raise multi.probe.BenchError("lost stage")
            if fault == "bad stage":
                self.words[a][0] += 1
            return dict(ok=True, address=a, serial_generation=1, target_generation=self.binding,
                        before=before, readback=stage, uncertain=fault == "uncertain stage")
        if name == "stop":
            return dict(ok=True, outcome="observed", execution="unknown" if fault == "cleanup stop" else "acknowledged")
        if name == "group-stop":
            return dict(ok=False, result="unavailable")
        return dict(ok=name != fault, outcome="success")

    @staticmethod
    def stable(console, *, address, stable, **kw):
        assert stable
        return dict(address=address, state_blocks=[dict(block=0, enabled=True, released=False)])

    def run(self, group_move, move):
        with mock.patch.object(multi, "install_coordinates", return_value={}), \
                mock.patch.object(multi, "r1_group_move", group_move), mock.patch.object(multi, "selected_move", move), \
                mock.patch.object(multi.probe, "observe_stopped", self.stable), \
                mock.patch.object(multi.probe, "install_input_facts", return_value=[]):
            multi.motion_session(self.live)


class DeclarationConsole(ProfileConsole):
    """Three identical synthetic profiles. Only drive 4 starts revoked."""
    def __init__(self):
        super().__init__("G1")
        self.declaration = 0
        self.members = []
        self.installs, self.faults, self.views = [], {}, {}
        self.required = {4}
        self.functions = [1, 2, 3, 0]
        self.now = 20000
        self.read_id = 6
        self.state_ids = {}

    def evidence(self, address, rpm=47, functions=None):
        raw = self.live.baseline["drives"][str(address)]["reads"]["config"]["raw"]
        return dict(address=address, raw_word=30, minimum_rpm=rpm, evidence="synthetic control",
                    activation_evidence="synthetic activation witness",
                    config=raw, input_functions=functions or self.functions)

    def supply(self, address, rpm=47, functions=None):
        self.live.run.scenario["facts"][str(address)]["group_relation"] = self.evidence(address, rpm, functions)

    def command(self, name, **kw):
        tokens = kw.get("host_args", ())
        if name == "driver":
            return dict(ok=True, observation={"raw": [0] * 6 + [1]})
        if name == "io":
            return dict(ok=True, observation={"raw": [0, *self.functions, 0, 2 if kw["address"] == 4 else 0, 0, 0]})
        if name == "arm-position":
            self.log.append((name, tokens))
            return dict(ok=False, result="unavailable", reason="simulation stopped before arm")
        if not name.startswith("group-"):
            return super().command(name, **kw)
        self.log.append((name, tokens))
        if name == "group-set":
            self.members = list(map(int, tokens))
            self.declaration += 1
            self.views = {}
            for a in self.members:
                drive = self.live.baseline["drives"][str(a)]
                self.views[a] = dict(ok=True, address=a, target=a, declaration=self.declaration,
                                     binding_generation=self.binding, configuration_generation=5, serial_generation=1,
                                     current=True, identity_known=True, config_known=True, profile_known=True,
                                     config=drive["reads"]["config"]["raw"], input_functions=self.functions,
                                     profile_fresh=True, profile_observed_us=self.now - 100, profile_words=list(self.words[a]),
                                     raw_word=30, minimum_rpm=0, qualified_us=0, maximum_age_us=500000,
                                     start_speed_relation_required=a in self.required, start_speed_relation_valid=False,
                                     bus_traffic=False, **drive["live"]["identity"]["raw"])
        if name == "group-clear":
            self.members = []
            self.views = {}
        if name in ("group-axis", "group-reference") and tokens[1] in ("revoke", "config", "origin"):
            self.views[int(tokens[0])]["configuration_generation"] += 1
        if name in ("group-start-speed-inspect", "group-start-speed-install"):
            a = int(tokens[0])
            row = self.views[a]
            if name.endswith("install"):
                self.installs.append(tuple(map(int, tokens)))
                row.update(qualified_us=self.now, minimum_rpm=int(tokens[-1]), start_speed_relation_valid=True,
                           start_speed_relation_required=True)
            return dict(row, now_us=self.now) | self.faults.get(a, {})
        if name == "group-read-state":
            self.read_id += 4
            self.state_ids = {a: self.read_id + 1 + i for i, a in enumerate(self.members)}
        return dict(ok=True, declaration=self.declaration, binding_generation=self.binding,
                    operation_id=self.read_id, host_serial={"generation": 1},
                    members=[dict(address=a, operation_id=self.state_ids.get(a), raw_position=100, state_known=True, position_known=True,
                                  read_state="succeeded", status="OK",
                                  raw_alarm=0, raw_motion=0, configuration_generation=5, current=True,
                                  configuration_operation_id=5, motion_operation_id=self.state_ids.get(a),
                                  feedback_operation_id=self.state_ids.get(a)) for a in self.members])


class GroupEvidenceTests(unittest.TestCase):
    def test_reference_cannot_mix_member_reads_or_reuse_an_old_result(self):
        for field in ("feedback_operation_id", "motion_operation_id", "current"):
            c = DeclarationConsole()
            c.supply(4)
            multi.install_coordinates(c.live)
            c.log.clear()
            def mismatched_show(command):
                show = c.command(command)
                show["members"][1][field] = False if field == "current" else show["members"][0][field]
                return show
            with self.subTest(field=field), mock.patch.object(c.live, "checked", side_effect=mismatched_show):
                with self.assertRaisesRegex(multi.probe.BenchError, "does not match"):
                    multi.reference(c.live)
                c.live.checked.assert_called_once_with("group-show")
                self.assertNotIn("member_relations", c.live.snapshots)
            old = c.live.detail["failed_group_reference"]["read"]
            with mock.patch.object(c.live, "call", return_value=old):
                with self.assertRaisesRegex(multi.probe.BenchError, "lacks checked positions"):
                    multi.group_state(c.live)

    def test_equal_words_one_missing_relation_no_plan(self):
        for required in ({4}, set()):
            c = DeclarationConsole()
            c.required = required
            with self.assertRaisesRegex(multi.probe.BenchError, "drive 4.*start_speed_relation"):
                multi.install_coordinates(c.live)
            self.assertEqual(c.installs, [])

    def test_failed_group_refresh_does_not_repeat_or_reuse_receipts(self):
        c = DeclarationConsole()
        c.supply(4)
        multi.install_coordinates(c.live)
        failure = dict(ok=False, members=[dict(address=4, read_state="succeeded", status="OK", state_known=False)])
        with mock.patch.object(c.live, "call", return_value=failure) as call:
            with self.assertRaisesRegex(multi.probe.BenchError, "group-read-state lacks checked positions"):
                multi.group_state(c.live)
            self.assertEqual(call.call_count, 1)
        with self.assertRaisesRegex(multi.probe.BenchError, "current group declaration"):
            multi.plan(c.live, multi.MIXED, "staged")

    def test_qualify_after_origin_verify_every_return_and_replacement(self):
        c = DeclarationConsole()
        for a, rpm in ((1, 31), (2, 41), (4, 47)):
            c.supply(a, rpm)
        multi.install_coordinates(c.live)
        self.assertEqual(c.installs, [(1, 1, 21, 7, 1, 30, 31), (2, 1, 21, 7, 1, 30, 41),
                                      (4, 1, 21, 7, 1, 30, 47)])
        multi.plan(c.live, multi.MIXED, "staged")
        c.now += 1
        multi.plan(c.live, multi.MIXED, "sequential")
        self.assertEqual(len(c.installs), 3)
        c.views[4]["start_speed_relation_valid"] = False
        with self.assertRaisesRegex(multi.probe.BenchError, "drive 4"):
            multi.plan(c.live, multi.MIXED, "sequential")
        self.assertEqual(len([e for e in c.log if e[0] == "group-plan-begin"]), 2)
        c.command("group-clear")
        multi.install_coordinates(c.live)
        self.assertEqual([r[1] for r in c.installs], [1, 1, 1, 2, 2, 2])

    def test_changed_facts_and_expiry_cannot_refresh_an_install(self):
        for field, value in (("current", False), ("target", 2), ("raw_dip", 1), ("raw_word", 61),
                             ("input_functions", [7, 2, 3, 0]), ("config", {}), ("declaration", 2),
                             ("serial_generation", 9), ("configuration_generation", 2), ("binding_generation", 2),
                             ("qualified_us", 20200), ("profile_fresh", False), ("minimum_rpm", 30),
                             ("now_us", 520000), ("profile_observed_us", 20100)):
            c = DeclarationConsole()
            c.supply(4)
            multi.install_coordinates(c.live)
            c.faults[4] = {field: value}
            with self.subTest(field=field), self.assertRaisesRegex(multi.probe.BenchError, "drive 4"):
                multi.plan(c.live, multi.MIXED, "staged")
            self.assertEqual(len(c.installs), 1)

    def test_r1_one_member_cannot_use_another_declaration(self):
        c = DeclarationConsole()
        c.supply(4)
        multi.install_coordinates(c.live)
        c.command("group-clear")
        c.faults[4] = {"declaration": 1}
        with self.assertRaisesRegex(multi.probe.BenchError, "drive 4"):
            multi.r1_group_move(c.live, 4)
        self.assertEqual(c.members, [])

    def test_r1_preflight_no_install_then_qualifies_the_single_member(self):
        c = DeclarationConsole()
        c.supply(4)
        multi.install_coordinates(c.live, preflight=True)
        self.assertEqual(c.installs, [])
        c.command("group-clear")
        c.begin = mock.Mock(return_value=types.SimpleNamespace(accepted=True))
        c.wait = mock.Mock(return_value=dict(ok=True, state="succeeded", declaration=2, binding_generation=c.binding,
                                             host_serial=dict(generation=1), members=[dict(address=4, effective_native=500)]))
        with mock.patch.object(multi, "read_group_end", side_effect=lambda live, trial, drives: trial.update(end={4: 600})):
            multi.r1_group_move(c.live, 4)
        self.assertEqual(c.installs, [(4, 2, 21, 5, 1, 30, 47)])
        self.assertEqual(c.begin.call_args.args[0], "group-move")

    def test_b1_actual_layout_rechecked_before_arm_and_no_retry_on_refusal(self):
        c = DeclarationConsole()
        c.functions = [7, 2, 3, 0]
        c.supply(4)
        with mock.patch.object(records, "check_input_agreement", return_value={"verdict": "PASS"}):
            multi.starts.enter_state(c.live, "NB")
        self.assertEqual(c.installs, [(4, 1, c.binding, 6, 1, 30, 47)])
        ids = itertools.count(20)
        with mock.patch.object(c.live, "read_state", side_effect=lambda a: dict(sample(a, next(ids), 100), binding=c.binding)):
            first = multi.starts.run_group_start(c.live, dict(multi.starts.CASES["B1"], runs=2))
            self.assertEqual(len(first["trials"]), 1)
            self.assertIn("refused", first["trials"][0])
            c.faults[4] = {"start_speed_relation_valid": False}
            with self.assertRaisesRegex(multi.probe.BenchError, "drive 4"):
                multi.starts.run_group_start(c.live, dict(multi.starts.CASES["B1"], runs=1))
        self.assertEqual([cmd for cmd, *_ in c.log if cmd.startswith("arm-")], ["arm-position"])
        self.assertEqual(len(c.installs), 1)

    def test_mismatched_layout_or_minimum_blocks_planning(self):
        c = DeclarationConsole()
        for changes in (dict(address=2), dict(raw_word=31), dict(minimum_rpm=61), dict(input_functions=[7, 2, 3, 0]),
                        dict(evidence=""), dict(config={}), dict(measured_at=False)):
            c.live.args.group_relations = {4: dict(c.evidence(4), **changes)}
            with self.subTest(changes=changes), self.assertRaisesRegex(multi.probe.BenchError, "drive 4"):
                multi.scenario_record(c.live.args, {}, "offline", c.live.baseline)


class GroupRestorationTests(unittest.TestCase):
    def run_group(self, console, *, change=True, interrupt=False):
        def case(live):
            console.log.append(("plan",))
            for a in multi.DRIVES:
                if change:
                    console.words[a][-1] = 500 + a
                if interrupt:
                    raise KeyboardInterrupt

        with mock.patch.object(multi, "case_motion", case):
            console.run(None, None)

    def test_group_restores_only_changed_members_and_verifies_each(self):
        for change in (True, False):
            console = ProfileConsole("G1")
            self.run_group(console, change=change)
            self.assertFalse(console.live.run.hold_selection)
            self.assertEqual([e[1] for e in console.log if e[0] == "motion-profile-stage"],
                             list(multi.DRIVES) if change else [])
            for a in multi.DRIVES:
                pin = console.live.detail["profiles"][a]
                self.assertTrue(pin["verified"])
                self.assertEqual(pin["readback"], pin["words"])
                self.assertEqual(console.words[a], pin["words"])

    def test_group_never_reselects_or_replays_after_failed_restoration(self):
        for drive in multi.DRIVES:
            for failure in ("lost stage", "bad stage", "uncertain stage", "stage input changed"):
                with self.subTest(drive=drive, failure=failure):
                    console = ProfileConsole("G1", failure, drive)
                    with self.assertRaises(multi.probe.BenchError):
                        self.run_group(console)
                    self.assertTrue(console.live.run.hold_selection)
                    self.assertEqual(console.address, drive)
                    self.assertIsNotNone(console.saved)
                    self.assertEqual(console.log.count(("motion-profile-stage", drive)), int(failure != "stage input changed"))
                    self.assertFalse(console.live.detail["profiles"][drive]["verified"])

    def test_stop_with_unknown_execution_blocks_all_restores(self):
        for drive in multi.DRIVES:
            console = ProfileConsole("G1", "cleanup stop", drive)
            with self.assertRaises(multi.probe.BenchError):
                self.run_group(console)
            self.assertTrue(console.live.run.hold_selection)
            self.assertEqual(console.log[console.log.index(("plan",)) + 1:], [("stop", a) for a in multi.DRIVES])

    def test_partial_plan_stops_members_without_reselecting_or_staging(self):
        console = ProfileConsole("G1")
        with self.assertRaises(KeyboardInterrupt):
            self.run_group(console, interrupt=True)
        self.assertTrue(console.live.run.hold_selection)
        self.assertEqual(console.log[console.log.index(("plan",)) + 1:],
                         [("group-stop", 4)] + [("stop", a) for a in multi.DRIVES])

    def test_drift_or_an_open_snapshot_blocks_the_first_plan(self):
        console = ProfileConsole("G1")
        console.words[2][0] += 1
        with self.assertRaises(multi.probe.BenchError):
            self.run_group(console)
        self.assertNotIn(("plan",), console.log)
        self.assertEqual(console.address, 2)
        with mock.patch.object(multi, "_preflight"), mock.patch.object(multi.records, "check_declarations") as select:
            with self.assertRaisesRegex(multi.probe.BenchError, "still open"):
                multi.baseline_before(console.live)
            select.assert_not_called()


class R1OrderTests(unittest.TestCase):
    """Audit F3: per drive the group move runs first; the selected snapshot is
    restored, read back and compared on that drive before the next drive."""

    def run_r1(self, failure=None, drive=1):
        console = ProfileConsole("R1", failure, drive)
        log = console.log

        def group_move(live, a):
            log.append(("group-move", a))
            console.words[a][-1] = 501 if failure == "snapshot drift" and a == drive else 500
            return {"ok": failure != "group", "accepted": True, "state": "failed" if failure == "group" else "succeeded",
                    "travel": 503 if failure == "group drift" else 500}

        def move(live, a, steps, stop_after=None):
            multi.selected_ready(live, a)
            log.append(("move", a, steps))
            console.words[a][-1] = steps
            if a == drive:
                if failure == "reset":
                    console.binding += 1
                if failure == "lost snapshot":
                    console.saved = None
            travel = 0 if failure == "stop travel" else 950
            outcome = "transport_error" if failure == "move during stop" else "cancelled"
            return {"ok": failure != "move" and not stop_after, "outcome": outcome if stop_after else "observed",
                    "accepted": True, "execution": "acknowledged", "interrupted_by_stop": bool(stop_after),
                    "travel": travel if stop_after else steps + (3 if failure == "move drift" else 0),
                    "settled": True, "stop": "unknown" if failure == "stop" else "observed"}

        try:
            console.run(group_move, move)
        except multi.probe.BenchError as error:
            self.assertTrue(console.live.run.hold_selection)
            return log, console.live.detail["R1"], error
        self.assertFalse(console.live.run.hold_selection)
        return log, console.live.detail["R1"], None

    def test_order_per_drive(self):
        log, rows, error = self.run_r1()
        self.assertIsNone(error)
        self.assertEqual(multi.r1_problems(rows), [])
        events = [e for e in log if e[0] in ("group-move", "move", "restore", "read", "forget", "probe", "motion-profile-stage")]
        expected = []
        for a in multi.DRIVES:
            expected += [("probe", a), ("read", a), ("forget", a), ("group-move", a), ("read", a),
                         ("move", a, 1000), ("read", a), ("move", a, 3000), ("read", a), ("restore", a),
                         ("read", a), ("read", a), ("read", a), ("motion-profile-stage", a), ("read", a), ("forget", a)]
        self.assertEqual(events, expected)
        for row in rows:
            self.assertEqual(row["profile"]["readback"][-1], 500)
            self.assertEqual(row["baseline"]["readback"][-1], 5000)

    def test_a_different_readback_stops_before_the_next_drive(self):
        log, rows, error = self.run_r1("bad restore")
        self.assertIsNotNone(error)
        self.assertEqual([r["address"] for r in rows], [1])
        self.assertFalse(rows[0]["profile"]["equal"])
        self.assertNotIn(("forget", 1), log[log.index(("restore", 1)):])
        self.assertFalse(any(e[0] == "probe" and e[1] == 2 for e in log))
        self.assertTrue(multi.r1_problems(rows))

    def test_selected_snapshot_must_match_the_one_member_stage(self):
        log, rows, error = self.run_r1("snapshot drift", 2)
        self.assertIn("differs from the group stage", str(error))
        self.assertEqual([r["address"] for r in rows], [1, 2])
        self.assertNotIn(("move", 2, 1000), log)

    def test_abort_preserves_selection_and_never_substitutes_or_replays(self):
        for drive in multi.DRIVES:
            for failure in ("reset", "lost snapshot", "lost restore", "bad restore", "serial", "binding",
                            "lost stage", "uncertain stage", "bad stage"):
                with self.subTest(drive=drive, failure=failure):
                    log, rows, error = self.run_r1(failure, drive)
                    self.assertIsNotNone(error)
                    self.assertEqual(rows[-1]["address"], drive)
                    tail = log[log.index(("group-move", drive)):]
                    self.assertFalse(any(e[0] in ("forget", "useaddr") for e in tail))
                    self.assertEqual(tail.count(("restore", drive)), int(failure not in ("reset", "lost snapshot")))
                    self.assertEqual(tail.count(("motion-profile-stage", drive)), int("stage" in failure))
                    self.assertEqual([a for name, a, *_ in tail if name == "stop"], list(multi.DRIVES))

    def test_a_failed_move_or_uncertain_stop_ends_r1(self):
        for failure, moves in (("read-state", []), ("group", []), ("group drift", []), ("move", [1000]),
                               ("move drift", [1000]), ("stop", [1000, 3000]), ("stop travel", [1000, 3000]),
                               ("move during stop", [1000, 3000])):
            with self.subTest(failure=failure):
                log, rows, error = self.run_r1(failure=failure)
                self.assertIsNotNone(error)
                self.assertEqual([r["address"] for r in rows], [1])
                self.assertEqual([e[2] for e in log if e[0] == "move"], moves)

    def selected_live(self):
        live = mock.Mock(detail={"profiles": {1: dict(binding=5, serial=1)}}, timeout=1.0)
        live.read_state.side_effect = [sample(1, 5, 0), sample(1, 8, 950), sample(1, 9, 950)]
        live.console.begin.return_value.accepted = True
        live.console.begin.return_value.operation_id = 6
        axis = dict(address=1, target=1, generation=5, host_serial=dict(generation=1))
        live.call.return_value = dict(axis, ok=True, operation_id=7, outcome="observed", execution="acknowledged",
                                      state="succeeded", completion="observed", stop_policy="fast")
        live.console.wait.return_value = dict(axis, operation_id=6, ok=False, outcome="cancelled", execution="acknowledged",
                                              interrupted_by_stop=True)
        return live

    def test_selected_stop_keeps_the_move_terminal(self):
        live = self.selected_live()
        with mock.patch.object(multi, "selected_ready"), mock.patch.object(multi.time, "sleep"):
            result = multi.selected_move(live, 1, multi.R1_STOP_MOVE, stop_after=1.0)
        self.assertTrue(multi._r1_stop_ok(result))
        self.assertEqual(result["execution"], "acknowledged")
        self.assertTrue(result["interrupted_by_stop"])

    def test_selected_stop_with_unknown_execution_blocks_further_moves(self):
        live = self.selected_live()
        live.call.return_value.update(execution="unknown")
        with mock.patch.object(multi, "selected_ready"), mock.patch.object(multi.time, "sleep"), \
                mock.patch.object(multi.probe, "observe_stopped"):
            with self.assertRaises(multi.probe.BenchError):
                multi.selected_move(live, 1, multi.R1_STOP_MOVE, stop_after=1.0)
        self.assertEqual([k.kwargs["address"] for k in live.call.call_args_list if k.args[0] == "stop"], [1, 2, 4])

    def test_selected_stop_cannot_borrow_a_different_operation(self):
        for change in (dict(operation_id=5), dict(address=2), dict(generation=4), dict(stop_policy="normal"),
                       dict(uncertain=True), dict(completion="not_observed")):
            live = self.selected_live()
            live.call.return_value.update(change)
            with self.subTest(change=change), mock.patch.object(multi, "selected_ready"), \
                    mock.patch.object(multi.time, "sleep"), mock.patch.object(multi.probe, "observe_stopped"):
                with self.assertRaises(multi.probe.BenchError):
                    multi.selected_move(live, 1, multi.R1_STOP_MOVE, stop_after=1.0)
                self.assertEqual(live.detail["last_trial"]["stop_terminal"], live.call.return_value)
                self.assertEqual(live.console.begin.call_count, 1)


class BaselineBeforeTests(unittest.TestCase):
    """14 December 2026: a stopped soak left I/O words in a case state; only a recovery run may start there."""

    def live(self):
        run = types.SimpleNamespace(deviations=[], folder=mock.Mock())
        return types.SimpleNamespace(console=object(), run=run, timeout=1.0, baseline={}, args=types.SimpleNamespace(group="D1"))

    def check(self, live, status, recovery):
        with mock.patch.object(multi, "_preflight"), \
                mock.patch.object(multi.records, "check_declarations", return_value={"verdict": "PASS"}), \
                mock.patch.object(multi.records, "read_drive", return_value={}), \
                mock.patch.object(multi.records, "raws_from", return_value={}), \
                mock.patch.object(multi.records, "diff_fields", return_value=[{"status": status}]):
            multi.baseline_before(live, recovery=recovery)

    def test_a_difference_refuses_an_ordinary_run(self):
        live = self.live()
        with self.assertRaisesRegex(multi.probe.BenchError, "differ from the baseline.*no write"):
            self.check(live, "differs", recovery=False)
        self.assertEqual(live.run.deviations, [])

    def test_a_recovery_run_records_the_difference(self):
        live = self.live()
        self.check(live, "differs", recovery=True)
        self.assertEqual(len(live.run.deviations), 1)
        self.assertIn("recovery run", live.run.deviations[0])
        live = self.live()
        self.check(live, "equal", recovery=True)
        self.assertEqual(live.run.deviations, [])

    def test_an_active_output_refuses_a_recovery_run(self):
        live = self.live()
        with mock.patch.object(multi, "_preflight", side_effect=multi.probe.BenchError("a bench output is already on")):
            with self.assertRaisesRegex(multi.probe.BenchError, "already on"):
                multi.baseline_before(live, recovery=True)


class EndpointErrorTests(unittest.TestCase):
    def test_a_member_crossing_zero_is_not_two_to_the_32_off(self):
        """Wired bench 20 K1 (image H): drive 2 moved 0 -> -800 and read back raw 4294966496."""
        self.assertEqual(multi.endpoint_errors({2: -800, 1: 1000}, {2: 4294966496, 1: 1001}), {2: 0, 1: 1})
        self.assertEqual(multi.endpoint_errors({2: 0}, {2: 0}), {2: 0})
        self.assertEqual(multi.endpoint_errors({2: 4294966496}, {2: 0}), {2: 800})
        self.assertEqual(multi.endpoint_errors({4: 500}, {4: 497}), {4: -3})

    def test_group_read_positions_are_signed(self):
        """16 December camera run: drive 2 at -225624 (raw 4294741672) became an
        unsigned origin and every absolute plan was refused invalid."""
        reply = {"ok": True, "operation_id": 10, "members": [
            dict(address=a, raw_position=p, state_known=True, position_known=True,
                 read_state="succeeded", status="OK", operation_id=10+a)
            for a, p in ((1, 13513), (2, 4294741672), (4, 0x80000000))]}
        live = types.SimpleNamespace(call=lambda *a, **k: reply, timeout=5.0, detail={}, snapshots={})
        self.assertEqual(multi.group_state(live)[1], {1: 13513, 2: -225624, 4: -(1 << 31)})

    def test_group_read_cannot_use_an_unknown_position_or_another_address(self):
        for last in (dict(address=4, position_known=False), dict(address=2, position_known=True)):
            with self.subTest(last=last):
                members = [dict(address=a, raw_position=100, state_known=True, position_known=True,
                                status="OK", read_state="succeeded", operation_id=10+a) for a in multi.DRIVES]
                members[-1].update(last)
                reply = {"ok": True, "operation_id": 10, "members": members,
                         "declaration": 3, "binding_generation": 5, "host_serial": dict(generation=1)}
                live = types.SimpleNamespace(call=mock.Mock(return_value=reply), timeout=5.0, detail={},
                                             snapshots={"member_relations": {1: dict(declaration=3, binding_generation=5,
                                                                                    serial_generation=1)}})
                with self.assertRaisesRegex(multi.probe.BenchError, "lacks checked positions"):
                    multi.group_state(live)
                live.call.assert_called_once()
                self.assertEqual(live.detail["failed_group_state"], reply)
                self.assertNotIn("member_relations", live.snapshots)


class GroupAdmissionTests(unittest.TestCase):
    def setUp(self):
        self.origins = dict.fromkeys(multi.DRIVES, 0)
        ids = itertools.count(15)
        self.live = types.SimpleNamespace(detail={}, timeout=1.0, console=mock.Mock(), run=mock.Mock(),
                                          args=types.SimpleNamespace(group="MOTION", cases=None, tolerance=2, g1_runs=2),
                                          read_state=lambda a: sample(a, next(ids), a))
        self.refusal = dict(accepted=False, state="refused", error="unavailable", frames=0, start=self.origins, ok=False)
        self.stop = group_stop()
        self.interrupted = dict(operation_id=2, declaration=4, binding_generation=5, host_serial={"generation": 1},
                                members=[dict(address=a, operation_id=2+a, start="started", execution="acknowledged",
                                              stage_execution="acknowledged", stage_readback="match",
                                              outcome="cancelled", interrupted_by_stop=True) for a in multi.DRIVES])
        self.stopped = dict(accepted=True, ok=False, state="failed", start=self.origins, end={a: a for a in multi.DRIVES},
                            stop_policy="normal", stop_id=10,
                            stop=self.stop, terminal=self.interrupted, settling=multi.stopped_states(self.live), stop_problems=[])

    def test_interrupted_move_requires_accepted_plan_and_complete_stop_evidence(self):
        self.assertEqual(multi.stopped_plan_problems(self.stopped), [])
        failed = [dict(m) for m in self.interrupted["members"]]
        failed[1]["outcome"] = "transport_error"
        for change in (dict(accepted=False), dict(terminal={}), dict(terminal=dict(self.interrupted, members=failed)),
                       dict(stop=None), dict(stop=dict(self.stop, members=self.stop["members"][:-1])),
                       dict(stop=dict(self.stop, members=self.stop["members"] * 2)),
                       dict(stop_problems=["uncertain"]), dict(end=self.origins), dict(settling={})):
            with self.subTest(change=change):
                self.assertTrue(multi.stopped_plan_problems(dict(self.stopped, **change)))
        for change in (dict(start="unknown"), dict(interrupted_by_stop=False), dict(stage_readback="mismatch"),
                       dict(stop_operation_id=8), dict(operation_id=2)):
            with self.subTest(change=change):
                members = [dict(m) for m in self.interrupted["members"]]
                members[0].update(change)
                self.assertTrue(multi.stopped_plan_problems(dict(self.stopped, terminal=dict(self.interrupted, members=members))))

    def test_g3_cannot_resume_on_a_different_stop(self):
        for change in (dict(operation_id=11), dict(declaration=6), dict(binding_generation=6),
                       dict(host_serial={"generation": 2}), dict(stop_policy="fast")):
            trial = dict(self.stopped, stop=dict(self.stop, **change))
            with self.subTest(change=change), mock.patch.object(multi, "submit", return_value=trial) as submit:
                self.assertTrue(multi.run_g3(self.live, self.origins)[0]["stop_problems"])
                self.assertEqual(submit.call_count, 1)

    def test_group_stop_rejects_an_unknown_member_even_with_observed_completion(self):
        for field, value in (("execution", "unknown"), ("outcome", "reply_error"), ("uncertain", True)):
            with self.subTest(field=field):
                members = [dict(m) for m in self.stop["members"]]
                members[1][field] = value
                trial = dict(self.stopped, stop=dict(self.stop, members=members))
                self.assertTrue(multi.stopped_plan_problems(trial))

    def test_lost_or_partial_stops_are_never_sent_again(self):
        partial = group_stop()
        partial["members"][0].update(execution="unknown", uncertain=True)
        partial["members"][1].update(execution="not_transmitted", completion="not_observed")
        partial["ok"] = False
        refused = dict(ok=False, result="unavailable")
        for reply, remaining in ((partial, [2]), (None, []), (refused, [1, 2, 4]), (group_stop(), [])):
            for prior in (True, False):
                with self.subTest(prior=prior, reply=reply):
                    sent = []

                    def call(name, **kwargs):
                        sent.append(kwargs.get("address"))
                        if name == "group-stop":
                            if reply is None:
                                raise multi.probe.BenchError("lost reply")
                            return reply
                        return dict(ok=True)

                    self.live.call = call
                    self.live.detail = dict(last_trial=dict(stop_attempted=True, stop=reply)) if prior else {}
                    multi.prepared_stops(self.live)
                    multi.prepared_stops(self.live)
                    self.assertEqual(sent, ([] if prior else [None]) + remaining)

    def test_group_failure_policy_stop_blocks_replay_on_that_member(self):
        for drive in multi.DRIVES:
            member = dict(address=drive, stop_operation_id=8, stop_execution="unknown")
            self.live.detail = dict(last_trial=dict(terminal=dict(members=[member])))
            self.live.call = mock.Mock(return_value=dict(ok=True))
            multi.prepared_stops(self.live)
            self.assertEqual([c.kwargs["address"] for c in self.live.call.call_args_list],
                             [a for a in multi.DRIVES if a != drive])

    def test_selected_stop_refusal_allows_one_bound_attempt_only_before_tx(self):
        reply = dict(ok=False, result="unavailable")
        for extra, bound in (({}, True), (dict(uncertain=True), False), (dict(execution="unknown"), False)):
            self.live.detail = dict(last_trial=dict(stop_attempted=True, address=2,
                                                    stop_refused=multi._refused_before_tx(dict(reply, **extra))))
            self.live.call = mock.Mock(return_value=reply)
            multi.prepared_stops(self.live)
            calls = [c.args[0] for c in self.live.call.call_args_list if c.kwargs["address"] == 2]
            self.assertEqual(calls, ["read-state", "stop"] if bound else [])

    def test_g3_rejects_refusal_or_incomplete_stop_before_any_resume(self):
        for trial in (self.refusal, dict(self.stopped, stop=None), dict(self.stopped, stop_problems=["uncertain"]),
                      dict(self.stopped, settling={})):
            with self.subTest(trial=trial), mock.patch.object(multi, "submit", return_value=dict(trial)) as submit:
                trials = multi.run_g3(self.live, self.origins)
                self.assertEqual(submit.call_count, 1)
                self.assertTrue(trials[0]["stop_problems"])

    def test_failed_or_refused_resume_blocks_return_and_next_policy(self):
        off_target = dict(accepted=True, ok=True, end={**multi.LONG, 4: multi.LONG[4] + 3})
        for failure in (self.refusal, dict(self.refusal, state="failed", accepted=True, frames=1), off_target):
            with self.subTest(failure=failure), mock.patch.object(multi, "submit", side_effect=[dict(self.stopped), failure]):
                trials = multi.run_g3(self.live, self.origins)
                self.assertEqual(len(trials), 2)
        self.assertEqual(off_target["errors"][4], 3)

    def test_good_g3_still_runs_both_policies_with_returns(self):
        def result(live, intents, mode, label, stop=None):
            return (dict(self.stopped, label=label, stop_policy=stop, stop=dict(self.stop, stop_policy=stop)) if stop else
                    dict(accepted=True, label=label, start=self.origins, ok=True, end={a: v for a, (_, v) in intents.items()}))
        with mock.patch.object(multi, "submit", side_effect=result) as submit:
            multi.run_g3_case(self.live, self.origins)
        self.assertEqual(submit.call_count, 6)
        self.assertEqual(self.live.run.verdict.call_args.args[2], "PASS")

    def test_no_later_plan_or_case_after_an_unexpected_refusal(self):
        for case in ("G1", "G2", "G3", "G4"):
            self.live.args.cases = multi.GROUPS["MOTION"][multi.GROUPS["MOTION"].index(case):]
            refused = dict(self.refusal, label=case + " normal stopped", intents={"1": ["absolute", 0]})
            with self.subTest(case=case), mock.patch.object(multi, "install_coordinates", return_value=self.origins), \
                    mock.patch.object(multi, "group_state", return_value=({}, self.origins)), \
                    mock.patch.object(multi, "submit", side_effect=[refused]) as submit, \
                    mock.patch.object(multi, "run_r1") as r1:
                with self.assertRaises(multi.probe.BenchError):
                    multi.case_motion(self.live)
                self.assertEqual(submit.call_count, 1)
                r1.assert_not_called()
                self.assertEqual(self.live.run.verdict.call_args.args[:3:2], (case, "FAIL"))

    def test_only_the_expected_g2_refusal_passes(self):
        trial = dict(self.refusal, error="invalid", terminal={"address": 1, "operation_id": 0}, intents={"1": ["absolute", 0]})
        with mock.patch.object(multi, "run_g2", return_value=trial):
            multi.run_g2_case(self.live, self.origins)
        self.assertEqual(self.live.run.verdict.call_args.args[2], "PASS")
        admitted = dict(trial, state="succeeded", accepted=True, ok=True)
        with mock.patch.object(multi, "run_g2", return_value=admitted), mock.patch.object(multi, "submit") as submit:
            with self.assertRaises(multi.probe.BenchError):
                multi.run_g2_case(self.live, self.origins)
            submit.assert_not_called()

    def test_refused_group_stop_sends_prepared_stops_before_waiting_for_the_move(self):
        calls = []
        move, stop = types.SimpleNamespace(accepted=True), types.SimpleNamespace(accepted=False)
        self.live.console.begin.side_effect = [move, stop]
        def wait(handle, release):
            calls.append("stop" if handle is stop else "move")
            return {"ok": False, "result": "unavailable" if handle is stop else "failed"}
        self.live.console.wait.side_effect = wait
        with mock.patch.object(multi.bench_switch, "require_headroom"), mock.patch.object(multi, "plan"), \
                mock.patch.object(multi, "reference", return_value=self.origins), mock.patch.object(multi.time, "sleep"), \
                mock.patch.object(multi, "frames", return_value=0), mock.patch.object(multi.probe, "observe_stopped"), \
                mock.patch.object(multi, "prepared_stops", side_effect=lambda live: calls.append("prepared")):
            with self.assertRaises(multi.probe.BenchError):
                multi.submit(self.live, {}, "staged", "test", stop="normal")
        self.assertEqual(calls, ["stop", "prepared", "move"])
        trial = self.live.detail["last_trial"]
        self.assertTrue(trial["prepared_stops_attempted"])
        self.assertEqual(trial["stop"]["result"], "unavailable")
        self.assertEqual(trial["terminal"]["result"], "failed")

    def test_prior_stop_does_not_cover_lost_resume_admission(self):
        self.live.detail["last_trial"] = dict(stop_attempted=True, stop=group_stop())
        self.live.console.begin.side_effect = multi.probe.BenchError("lost admission")
        self.live.call = mock.Mock(return_value=group_stop())
        with mock.patch.object(multi.bench_switch, "require_headroom"), mock.patch.object(multi, "plan"), \
                mock.patch.object(multi, "reference", return_value=self.origins), mock.patch.object(multi, "frames", return_value=0):
            with self.assertRaises(multi.probe.BenchError):
                multi.submit(self.live, {}, "staged", "resume")
        multi.prepared_stops(self.live)
        self.live.call.assert_called_once_with("group-stop", host_args=("fast",))

    def test_both_plan_types_keep_drift_and_send_independent_stops_before_further_reads(self):
        for stop in (None, "fast"):
            readings = iter([900, 500, 500, 902])
            ids = itertools.count(30)
            self.live.read_state = lambda a: sample(a, next(ids), next(readings))
            self.live.console.begin.return_value.accepted = True
            self.live.console.wait.side_effect = [self.stop, {"ok": False}] if stop else [{"ok": True}]
            with self.subTest(stop=stop), mock.patch.object(multi.bench_switch, "require_headroom"), \
                    mock.patch.object(multi, "reference", return_value=self.origins), mock.patch.object(multi, "plan"), \
                    mock.patch.object(multi, "frames", return_value=0), mock.patch.object(multi.time, "sleep"), \
                    mock.patch.object(multi, "group_state") as group_read, mock.patch.object(multi, "prepared_stops") as stops, \
                    mock.patch.object(multi.probe, "observe_stopped"):
                with self.assertRaises(multi.probe.BenchError):
                    multi.submit(self.live, {}, "staged", "test", stop=stop)
                stops.assert_called_once_with(self.live)
                group_read.assert_not_called()
                trial = self.live.detail["last_trial"]
                self.assertTrue(trial["stop_problems"])
                self.assertEqual(multi.stops.position(trial["settling"][1]), 902)

    def test_group_read_after_settling_can_disprove_standstill(self):
        trial = {"terminal": self.interrupted}
        self.live.read_state = mock.Mock(side_effect=[sample(1, 15, 900), sample(1, 16, 900)])
        reply = {"members": [{"address": 1, "raw_alarm": 0, "raw_motion": 0}]}
        with mock.patch.object(multi, "group_state", return_value=(reply, {1: 902})), \
                mock.patch.object(multi, "end_on_uncertain_stop", side_effect=multi.probe.BenchError("blocked")) as stop:
            with self.assertRaisesRegex(multi.probe.BenchError, "blocked"):
                multi.read_group_end(self.live, trial, (1,))
        self.assertEqual(trial["end_read"], reply)
        stop.assert_called_once_with(self.live, ["drive 1 group read contradicts standstill"])


class StoppedStatesTests(unittest.TestCase):
    """Wired bench 20 G3: a late speed word after a group stop is not continued motion."""

    def live(self, sequences):
        reads = {a: iter(seq) for a, seq in sequences.items()}
        ids = itertools.count(15)
        def read(a):
            motion, speed, position = next(reads[a])
            return dict(sample(a, next(ids), position), motion=motion, speed=speed)
        return types.SimpleNamespace(read_state=read)

    def test_standstill_needs_distinct_reads_on_the_same_binding_after_stop(self):
        for change in (dict(operation_id=15), dict(operation_id=14), dict(binding=7), dict(serial=2), dict(target=4)):
            reads = [sample(1, 15, 900), dict(sample(1, 16, 900), **change)]
            live = types.SimpleNamespace(read_state=mock.Mock(side_effect=reads))
            with self.subTest(change=change):
                states = multi.stopped_states(live, drives=(1,), after=14)
                self.assertFalse(states[1]["settled"])
                self.assertEqual(states[1]["first"], reads[0])
                self.assertEqual(states[1]["reason"], "stale or unbound state")

    def test_settling_requires_fault_free_reads_from_the_same_member(self):
        for change in (dict(address=2), dict(motion=8), dict(alarm=5), dict(motion=16)):
            with self.subTest(change=change):
                live = types.SimpleNamespace(read_state=lambda a: dict(sample(1, 15, 5), **change))
                states = multi.stopped_states(live, drives=(1,))
                with self.assertRaises(multi.probe.BenchError):
                    multi.require_stationary(states, drives=(1,))

    def test_late_speed_word_settles_to_stopped(self):
        still = [(0, 0, 500)] * 4
        live = self.live({1: [(0, 33, 900), (0, 0, 900), (0, 0, 900)], 2: still, 4: still})
        states = multi.stopped_states(live, limit_s=5.0)
        self.assertEqual(multi.stop_problems(group_stop(),
                                             states, {1: 0, 2: 0, 4: 0}, {1: 900, 2: 500, 4: 500}), [])

    def test_continued_motion_returns_at_once(self):
        live = self.live({1: [(0, 33, 900), (4, 60, 940)], 2: [(0, 0, 500)] * 2, 4: [(0, 0, 500)] * 2})
        states = multi.stopped_states(live, limit_s=60.0)
        self.assertTrue(states[1]["motion"] & multi.stops.RUNNING)

    def test_one_count_settling_does_not_end_the_wait_for_other_members(self):
        """Soak 14 December 2026 case 14: drive 1 settled by one count while drive 4
        still held speed 2; the wait ended and drive 4's tail sample was flagged."""
        live = self.live({1: [(0, 59, 20075), (0, 10, 20075), (0, 0, 20076), (0, 0, 20076)],
                          2: [(0, 65493, 46878), (0, 0, 46878), (0, 0, 46878)],
                          4: [(0, 2, 45045), (0, 2, 45045), (0, 0, 45044), (0, 0, 45044)]})
        states = multi.stopped_states(live, limit_s=5.0)
        self.assertEqual({a: states[a]["speed"] for a in multi.DRIVES}, {1: 0, 2: 0, 4: 0})
        self.assertEqual(multi.stop_problems(group_stop(),
                                             states, {1: 0, 2: 0, 4: 0}, {1: 20076, 2: 46878, 4: 45044}), [])

    def test_slow_drift_beyond_one_count_is_continued_motion(self):
        live = self.live({1: [(0, 3, 900), (0, 2, 902)], 2: [(0, 0, 500)] * 2, 4: [(0, 0, 500)] * 2})
        states = multi.stopped_states(live, limit_s=60.0)
        self.assertEqual(multi.stops.position(states[1]), 902)  # Returned at once, before drives 2 and 4 settled.
        self.assertEqual(states[2]["position_words"], [0, 500])

    def assert_unsettled(self, states):
        stop = group_stop()
        self.assertTrue(multi.stop_problems(stop, states, {1: 0, 2: 0, 4: 0}, {1: 902, 2: 500, 4: 500}))
        self.assertTrue(any(not sample["settled"] for sample in states.values()))
        with self.assertRaisesRegex(multi.probe.BenchError, "not stationary"):
            multi.require_stationary(states)

    def test_zero_speed_drift_keeps_both_samples_and_fails_both_checks(self):
        live = self.live({1: [(0, 0, 900), (0, 0, 902)], 2: [(0, 0, 500)], 4: [(0, 0, 500)]})
        states = multi.stopped_states(live)
        self.assert_unsettled(states)
        self.assertEqual(multi.stops.position(states[1]["first"]), 900)
        self.assertEqual(multi.stops.position(states[1]), 902)

    def test_one_zero_speed_sample_per_member_before_timeout_is_insufficient(self):
        now = [0.0]
        def read(a):
            now[0] += 1
            return sample(a, int(now[0]), 900)
        with mock.patch.object(multi.time, "monotonic", lambda: now[0]):
            states = multi.stopped_states(types.SimpleNamespace(read_state=read), limit_s=2.9)
        self.assertEqual(set(states), set(multi.DRIVES))
        self.assert_unsettled(states)

    def test_pair_finishing_after_deadline_is_insufficient(self):
        now = [0.0]
        def read(a):
            now[0] += 1
            return sample(a, int(now[0]), 900)
        with mock.patch.object(multi.time, "monotonic", lambda: now[0]):
            states = multi.stopped_states(types.SimpleNamespace(read_state=read), limit_s=5.9)
        self.assert_unsettled(states)

    def test_a_member_that_never_settles_stays_a_problem(self):
        clock = [0.0]
        def tick():
            clock[0] += 0.5
            return clock[0]
        live = self.live({1: [(0, 33, 900)] * 50, 2: [(0, 0, 500)] * 50, 4: [(0, 0, 500)] * 50})
        with mock.patch.object(multi.time, "monotonic", tick):
            states = multi.stopped_states(live, limit_s=2.0)
        self.assertEqual(states[1]["speed"], 33)

    def test_completed_plan_waits_for_speed_zero(self):
        """Soak 14 December 2026 case 12 rerun: after a completed sequential plan
        drive 1 read speed 41, then 1, with RUNNING clear; the reference from that
        sample was refused. The wait ends on two stationary reads per member."""
        still = [(1, 0, 500)] * 4
        live = self.live({1: [(1, 41, 25747), (1, 1, 25747), (1, 0, 25747), (1, 0, 25747)], 2: still, 4: still})
        states = multi.stopped_states(live, limit_s=5.0)
        multi.require_stationary(states)
        self.assertEqual(states[1]["speed"], 0)

    def test_completed_plan_with_a_held_speed_word_ends_the_case(self):
        clock = [0.0]
        def tick():
            clock[0] += 0.1
            return clock[0]
        live = self.live({1: [(1, 6, 25747)] * 50, 2: [(1, 0, 500)] * 50, 4: [(1, 0, 500)] * 50})
        with mock.patch.object(multi.time, "monotonic", tick):
            states = multi.stopped_states(live, limit_s=2.0)
        with self.assertRaisesRegex(multi.probe.BenchError, r"members \[1\] not stationary"):
            multi.require_stationary(states)


if __name__ == "__main__":
    unittest.main()
