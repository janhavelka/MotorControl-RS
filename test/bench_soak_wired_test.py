"""Offline checks of the wired soak driver (wired bench 20): plan, verdicts,
per-case restoration, stops and bookkeeping. No port is opened."""
import copy
from contextlib import contextmanager, nullcontext
import json
from pathlib import Path
import sys
import tempfile
import types
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import bench_soak_wired as soak  # noqa: E402
import bench_stress as stress  # noqa: E402
from soak_cleanup import SoakCleanupTests  # noqa: E402,F401

USED = {"relay1": 0, "relay2": 0}


class PlanTests(unittest.TestCase):
    def test_every_soak_case_passes_the_plan_check(self):
        steps = soak.plan_steps(list(soak.CASES))
        self.assertEqual(stress.plan_check(steps, USED), [])
        stop = [s for s in steps if s["case"] == "stop_input"]
        self.assertEqual([s["role"] for s in stop], ["attributed_start", "stop"])
        self.assertEqual(stop[1]["members"], [4])
        group = next(s for s in steps if s["case"] == "start_group")
        self.assertEqual(group["members"], [1, 2, 4])
        self.assertEqual({s["role"] for s in steps if soak.CASES[s["case"]][0] not in ("starts", "pt")}, {"serial"})

    def test_a_start_function_outside_the_case_is_rejected(self):
        steps = soak.plan_steps(["start_relative"])
        steps[0]["assignments"][2]["x0"] = 7
        self.assertRegex(stress.plan_check(steps, USED)[0], "drive 2 x0 = 7 does not match role attributed_start")

    def test_final_restoration_leaves_velocity_words_to_their_cases(self):
        plan = {"admissible": True, "steps": [{"key": "io.x0"}, {"key": "jog.speed", "snapshot": "velocity"}]}
        self.assertEqual(soak.final_plan(plan)["steps"], [{"key": "io.x0"}])

    def test_scenario_names_velocity_restore_only_inside_the_case(self):
        args = soak.arguments(["--run-dir", "x", "--firmware", "f.bin", "--commit", "c",
                               "--relay-used", "relay1=0,relay2=0"])
        record = soak.scenario_record(args, {"path": "f.bin", "sha256": "0" * 64}, soak.records.load_baseline())
        plan = record["restoration_plan"]
        self.assertTrue(any(step.get("snapshot") == "velocity" for step in plan["steps"]))
        final = soak.final_plan(plan)
        self.assertFalse(any(step.get("snapshot") == "velocity" for step in final["steps"]))
        self.assertIn("velocity restore on the same drive", record["commands"][0])
        self.assertNotIn("velocity", record["commands"][-1])

    def test_options(self):
        base = ["--run-dir", "x", "--firmware", "f.bin", "--commit", "c"]
        with mock.patch("sys.stderr"), self.assertRaises(SystemExit):
            soak.arguments(base)  # --relay-used is required.
        with mock.patch("sys.stderr"), self.assertRaises(SystemExit):
            soak.arguments(base + ["--relay-used", "relay1=1,relay2=2", "--port", "COM15"])
        args = soak.arguments(base + ["--relay-used", "relay1=1,relay2=2", "--cases", "5"])
        self.assertEqual((args.repetitions, args.cases, args.relay_used), (1, 5, {"relay1": 1, "relay2": 2}))
        self.assertFalse(args.recover)
        for extra in (["--cases", "1"], ["--case-id", "smoke"], ["--case-id", "smoke", "--cases", "2"]):
            with mock.patch("sys.stderr"), self.assertRaises(SystemExit):
                soak.arguments(base + ["--relay-used", "relay1=1,relay2=2", "--recover"] + extra)
        args = soak.arguments(base + ["--relay-used", "relay1=1,relay2=2", "--recover", "--case-id", "smoke",
                                      "--cases", "1"])
        self.assertTrue(args.recover)

    def test_bad_duration_and_mislabelled_stress_mix_refused_before_open(self):
        base = ["--run-dir", "x", "--firmware", "f.bin", "--commit", "c", "--relay-used", "relay1=1,relay2=2"]
        for extra in [["--duration", d] for d in ("nan", "inf", "0", "-1")] + [["--case-id", "K2"]]:
            with self.subTest(extra=extra), mock.patch("sys.stderr"), self.assertRaises(SystemExit):
                soak.arguments(base + extra)


class VerdictTests(unittest.TestCase):
    def test_start_problems_list_every_non_pass_level(self):
        verdicts = {"drive-reported": ("PASS", None), "controller-timestamped": ("indeterminate", "edge lost")}
        with mock.patch.object(soak.starts, "case_verdicts", return_value=verdicts):
            self.assertEqual(soak.start_problems("start_relative", "A2", {}),
                             ["start_relative controller-timestamped indeterminate: edge lost"])

    def test_group_problems(self):
        ok = dict(label="g 1", ok=True, errors={1: 0, 2: -2, 4: 1})
        self.assertEqual(soak.group_problems("g", [ok]), [])
        self.assertTrue(soak.group_problems("g", [dict(label="g 2", ok=False, stopped_by_case=True)]))
        for trial, text in ((dict(label="g 1", ok=False, state="refused", error="stale"), "plan refused"),
                            (dict(ok, errors={2: 3}), "endpoint errors"),
                            (dict(label="g 1", ok=False, stopped_by_case=True, stop_problems=["member 2 moving"]), "stop")):
            with self.subTest(text):
                self.assertRegex(soak.group_problems("g", [trial])[0], text)

    def test_velocity_problems(self):
        good = {"run": {"terminal": {"ok": True}, "settle": {"moving": False}},
                "restored": [{"key": "velocity.window", "restored": True, "uncertain": False}]}
        self.assertEqual(soak.velocity_problems("velocity", good), [])
        for change, text in ((dict(run={"refused": {"result": "busy"}}), "refused"),
                             (dict(run={"terminal": {"ok": False}, "settle": {"moving": False}}), "terminal"),
                             (dict(run={"terminal": {"ok": True}, "settle": {"moving": True}}), "still moving"),
                             (dict(restored=[{"key": "velocity.window", "restored": False}]), "not restored")):
            with self.subTest(text):
                self.assertRegex(" ".join(soak.velocity_problems("velocity", dict(good, **change))), text)

    def test_restoration_problems_name_each_field_and_drive(self):
        still = {"alarm": 0, "running": False, "raw_speed": 0, "position": 0}
        diff = [{"drive": 1, "group": "io", "key": "x0", "status": "equal"},
                {"drive": 4, "group": "io", "key": "x3", "status": "different"}]
        with mock.patch.object(soak.stops, "moving", side_effect=lambda s: s.get("running")):
            problems = soak.restoration_problems(diff, {1: still, 2: dict(still, running=True), 4: dict(still, alarm=5)})
        self.assertEqual(problems, ["drive 4 io x3: different", "drive 2 not read stopped and alarm-free",
                                    "drive 4 not read stopped and alarm-free"])


class FakeLive:
    def __init__(self):
        self.detail = {}
        self.events, self.samples, self.views, self.snapshots = [], [], [], {}
        self.console, self.timeout, self.run = types.SimpleNamespace(synchronized=True), 5.0, object()
        self.current, self.group, self.address = "BASE", False, 2

    def call(self, name, **kwargs):
        self.events.append(name)
        return {"ok": True, "outputs": [{"name": "relay1", "ons": 4}]} if name == "bench" else {"ok": True}

    checked = call


class LoopTests(unittest.TestCase):
    def fixture(self, folder, cases=None, **runner):
        args = types.SimpleNamespace(seed=1, only=["velocity"], relay_used=dict(USED), duration=1e6, cases=cases,
                                     health_every=2)
        s = soak.Soak(FakeLive(), FakeLive(), args, Path(folder))
        s.runners["velocity"] = runner.get("run", lambda name, argument: ({"ok": True}, []))
        s.restore_case = runner.get("restore", lambda: [])
        return s

    def test_case_limit_health_and_relay_counts(self):
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(soak.bench_switch, "headroom_problem",
                                                                        return_value=None):
            s = self.fixture(folder, cases=4)
            self.assertEqual(s.loop(), 0)
            self.assertEqual((s.completed, s.ended, s.counts), (4, "case limit", {"velocity": 4}))
            lines = (Path(folder) / "health.jsonl").read_text(encoding="utf-8").splitlines()
            self.assertEqual(len(lines), 3)  # Every second case and at the end.
            self.assertEqual(json.loads(lines[0])["relay_ops"]["relay1"]["total"], 0)

    def test_evidence_headroom_cannot_pass_a_zero_or_short_run(self):
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(soak.bench_switch, "headroom_problem",
                                                                        return_value="headroom low"):
            s = self.fixture(folder)
            self.assertNotEqual(s.loop(), 0)
            self.assertEqual((s.completed, s.ended), (0, "evidence headroom: headroom low"))
            self.assertFalse(s.summary()["duration_met"])
            s = self.fixture(folder, cases=2)
            with mock.patch.object(soak.bench_switch, "headroom_problem", side_effect=[None, "low"]):
                self.assertNotEqual(s.loop(), 0)
            self.assertEqual(s.completed, 1)

    def test_duration_uses_elapsed_work_and_needs_a_completed_case(self):
        now = [0.0]
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(soak.bench_switch, "headroom_problem",
                                                                        return_value=None), \
                mock.patch.object(soak.time, "monotonic", side_effect=lambda: now[0]):
            def finish(name, argument):
                now[0] += 2
                return {}, []
            s = self.fixture(folder, run=finish)
            s.args.duration = 1.5
            self.assertEqual(s.loop(), 0)
            self.assertEqual((s.completed, s.ended, s.summary()["active_s"]), (1, "duration", 2))
            self.assertTrue(s.summary()["duration_met"])

    def test_return_requires_a_checked_group_stop(self):
        origins = {a: 0 for a in soak.DRIVES}
        moved = {a: 5 for a in soak.DRIVES}
        refused = dict(label="first", accepted=False, state="refused", ok=False, start=origins)
        incomplete = dict(refused, accepted=True, state="interrupted", end=moved)
        back = dict(label="return", accepted=True, ok=True, start=moved, end=origins)
        for first in (refused, incomplete, dict(incomplete, stop_problems=["member 2 moving"])):
            with self.subTest(first=first), tempfile.TemporaryDirectory() as folder, \
                    mock.patch.object(soak.multi, "pin_original"), mock.patch.object(soak.multi, "finish_profiles") as cleanup, \
                    mock.patch.object(soak.bench_group, "profile_fields"), \
                    mock.patch.object(soak.multi, "install_coordinates", return_value=origins), \
                    mock.patch.object(soak.multi, "submit", side_effect=[first, back]) as submit:
                s = self.fixture(folder)
                detail, problems = s.run_group("group_stop_fast", ("absolute", "staged", "fast"))
                self.assertEqual(submit.call_count, 1)
                self.assertTrue(problems)
                self.assertEqual(detail["trials"], [first])
                cleanup.assert_not_called()

    def test_return_after_observed_interruption(self):
        origins = {a: 0 for a in soak.DRIVES}
        moved = {a: a for a in soak.DRIVES}
        ids = iter([*range(15, 21), *range(26, 32)])
        live = types.SimpleNamespace(read_state=lambda a: dict(address=a, target=a, binding=5, serial=1,
                                                              operation_id=next(ids), alarm=0, motion=0,
                                                              speed=0, position_words=[0, a]))
        binding = dict(declaration=4, binding_generation=5, host_serial={"generation": 1})
        stop = dict(binding, ok=True, state="succeeded", operation_id=10,
                    group_kind="stop", stop_policy="fast", members=[
                        dict(address=a, operation_id=10+a, admission="admitted", completion="observed",
                             outcome="observed", execution="acknowledged", uncertain=False, state="succeeded")
                        for a in soak.DRIVES])
        terminal = dict(binding, operation_id=2,
                        members=[dict(address=a, operation_id=2+a, start="started", execution="acknowledged",
                                      outcome="cancelled", interrupted_by_stop=True,
                                      effective_native=soak.multi.LONG[a], stage_execution="acknowledged", stage_readback="match")
                                 for a in soak.DRIVES])
        first = dict(label="first", mode="staged", accepted=True, ok=False, start=origins, end=moved, state="failed", terminal=terminal,
                     stop=stop, stop_id=10, stop_policy="fast", settling=soak.multi.stopped_states(live), stop_problems=[])
        back = dict(label="return", mode="staged", accepted=True, ok=True, start=moved, end=origins,
                    settling=soak.multi.stopped_states(live),
                    terminal=dict(binding, operation_id=21,
                                  members=[dict(m, operation_id=21+m["address"], effective_native=0) for m in terminal["members"]]))
        order = []
        with tempfile.TemporaryDirectory() as folder, \
                mock.patch.object(soak.multi, "pin_original", side_effect=lambda live, a, **kw: order.append(("pin", a))), \
                mock.patch.object(soak.bench_group, "profile_fields"), \
                mock.patch.object(soak.multi, "finish_profiles", side_effect=lambda live, **kw: order.append(("restore", live.group))), \
                mock.patch.object(soak.multi, "install_coordinates", return_value=origins), \
                mock.patch.object(soak.multi, "submit", side_effect=[first, back]) as submit:
            s = self.fixture(folder)
            s.live.detail["group_declarations"] = [{a: dict(declaration=4, binding_generation=5, serial_generation=1) for a in soak.DRIVES}]
            s.live.detail["profiles"] = {a: dict(words=[30, 100, 100, 60, 0, 0]) for a in soak.DRIVES}
            self.assertEqual(s.run_group("group_stop_fast", ("absolute", "staged", "fast"))[1], [])
            self.assertEqual(submit.call_count, 2)
            self.assertEqual(order, [("pin", a) for a in soak.DRIVES] + [("restore", False)])

    def test_interrupted_group_preserves_the_failed_stop_without_sending_it_twice(self):
        with tempfile.TemporaryDirectory() as folder, \
                mock.patch.object(soak.bench_switch, "headroom_problem", return_value=None), \
                mock.patch.object(soak.multi, "prepared_stops") as stops:
            s = self.fixture(folder)
            s.names = ["group_stop_fast"]

            def interrupted(name, argument):
                s.live.detail["last_trial"] = {"label": name, "stop_problems": ["drift"],
                                               "prepared_stops_attempted": True}
                raise soak.probe.BenchError("uncertain stop")

            s.runners["group"] = interrupted
            self.assertEqual(s.loop(), 3)
            stops.assert_not_called()
            incident = json.loads((Path(folder) / s.anomalies[0]["file"]).read_text(encoding="utf-8"))
            self.assertEqual(incident["detail"]["trials"][0]["stop_problems"], ["drift"])

    def test_session_does_not_convert_incomplete_work_to_success(self):
        with tempfile.TemporaryDirectory() as folder:
            s = self.fixture(folder)
            s.live.args = types.SimpleNamespace(port="offline", case_id="smoke", firmware="example")
            record = {}
            with mock.patch.object(soak, "run_recorded", side_effect=lambda **kw: kw["run"](object(), record)):
                soak.session(Path(folder), s.live, lambda _: 3, 32)
                self.assertFalse(record["workload_verified"])
                soak.session(Path(folder), s.live, lambda _: 0, 32)
                self.assertTrue(record["workload_verified"])

    def test_failure_sends_the_prepared_stops_before_the_incident_and_ends(self):
        order = []

        def failing(name, argument):
            raise soak.probe.BenchError("console lost")
        for runner in ({"run": failing}, {"restore": lambda: ["drive 4 io x3: different"]}):
            with self.subTest(runner=sorted(runner)), tempfile.TemporaryDirectory() as folder, \
                    mock.patch.object(soak.bench_switch, "headroom_problem", return_value=None), \
                    mock.patch.object(soak.multi, "prepared_stops", side_effect=lambda live: order.append("stops")):
                s = self.fixture(folder, **runner)
                incident = s.incident
                s.incident = lambda *a: order.append("incident") or incident(*a)
                self.assertEqual(s.loop(), 3)
                self.assertEqual(order[-2:], ["stops", "incident"])
                index = [json.loads(line) for line in (Path(folder) / "incidents.jsonl").read_text(encoding="utf-8").splitlines()]
                self.assertEqual(index[0]["case"], "velocity")
                self.assertTrue((Path(folder) / index[0]["file"]).exists())
                self.assertEqual((s.completed, s.ended), (0, "anomaly"))

    def test_trim_bounds_host_memory(self):
        with tempfile.TemporaryDirectory() as folder:
            s = self.fixture(folder)
            s.live.events, s.live.views = list(range(5000)), [1, 2]
            s.trim(keep=10)
            self.assertEqual((s.live.events, s.live.views), (list(range(4990, 5000)), []))


class RelationTests(unittest.TestCase):
    class Console:
        def __init__(self, members, set_ok=True):
            self.members, self.set_ok, self.calls = members, set_ok, []

        def command(self, name, host_args=(), timeout_s=None):
            self.calls.append(name)
            if name == "group-set":
                return {"ok": self.set_ok, "result": "done" if self.set_ok else "busy",
                        "declaration": 2, "binding_generation": 3}
            if name == "group-show":
                return {"ok": True, "members": self.members, "declaration": 2, "binding_generation": 3}
            return {"ok": True}

    def test_group_cases_read_the_relation_and_clear_the_group(self):
        console = self.Console([{"address": 1, "start_speed_relation_required": False},
                                {"address": 2, "start_speed_relation_required": True},
                                {"address": 4}])
        self.assertEqual(soak.revoked_relation(console, ["velocity", "group_stop_armed"], 5), [2, 4])
        self.assertEqual(console.calls, ["group-set", "group-show", "group-clear"])
        clear = self.Console([{"address": a, "start_speed_relation_required": False} for a in (1, 2, 4)])
        self.assertEqual(soak.revoked_relation(clear, ["group_relative_staged"], 5), [])

    def test_runs_without_group_cases_send_nothing(self):
        console = self.Console([])
        for names in (["velocity", "pt_trigger"], ["start_relative", "stop_input", "interrupt"]):
            self.assertEqual(soak.revoked_relation(console, names, 5), [])
        self.assertEqual(console.calls, [])
        self.assertEqual(soak.GROUP_CASES, {"start_group", "group_stop_armed", "group_relative_staged",
                                            "group_relative_sequential", "group_absolute_staged",
                                            "group_absolute_sequential", "group_stop_normal", "group_stop_fast"})

    def test_a_refused_group_set_still_clears(self):
        console = self.Console([], set_ok=False)
        with self.assertRaises(soak.probe.BenchError):
            soak.revoked_relation(console, ["start_group"], 5)
        self.assertEqual(console.calls, ["group-set", "group-clear"])

    def test_preflight_has_no_install_or_stop_and_requires_an_inverse_for_the_next_case(self):
        names = ["group_relative_staged"]
        rows = [{"address": a, "start_speed_relation_required": a == 4} for a in soak.DRIVES]
        for supplied, count, error in (((), 1, "4"), ((4,), 1, None), ((4,), 2, "1, 2"),
                                       (soak.DRIVES, 2, None)):
            args = types.SimpleNamespace(group_relations=dict.fromkeys(supplied), cases=count)
            console = self.Console(rows)
            with self.subTest(supplied=supplied, count=count):
                if error:
                    with self.assertRaisesRegex(soak.probe.BenchError, error):
                        soak.group_preflight(console, names, 5, args)
                else:
                    soak.group_preflight(console, names, 5, args)
                self.assertEqual(console.calls, ["group-set", "group-show", "group-clear"])

    def test_incomplete_preflight_or_unverified_mixed_cases_cannot_enter_base(self):
        names = ["group_relative_staged"]
        rows = [{"address": a, "start_speed_relation_required": False} for a in soak.DRIVES]
        for members, selected in ((rows[:-1], names), (rows + rows[:1], names),
                                  (rows, names + ["start_group"]), (rows, names + ["start_relative"])):
            with self.subTest(names=selected, members=members), self.assertRaises(soak.probe.BenchError):
                soak.group_preflight(self.Console(members), selected, 5,
                                     types.SimpleNamespace(group_relations=None, cases=1))


class ScenarioTests(unittest.TestCase):
    def test_budget_exit_allows_checked_cleanup_but_an_anomaly_holds_selection(self):
        for reason in ("relay budget", "evidence headroom: limited", "anomaly", "interrupted"):
            def finish(soak_run):
                if reason == "interrupted":
                    raise KeyboardInterrupt
                if reason == "anomaly":
                    soak_run.anomalies.append({})
                soak_run.ended = reason
                return 3

            def record(**kwargs):
                kwargs["run"](mock.Mock(synchronized=True, evidence_budget=None), {})

            with self.subTest(reason=reason), tempfile.TemporaryDirectory() as tmp, \
                    mock.patch.object(soak, "run_recorded", record), mock.patch.object(soak.records, "check_board"), \
                    mock.patch.object(soak.multi, "baseline_before"), mock.patch.object(soak.starts, "enter_state"), \
                    mock.patch.object(soak.inputs, "standstill"), \
                    mock.patch.object(soak.records, "check_declarations", return_value={"verdict": "PASS"}), \
                    mock.patch.object(soak.Soak, "loop", finish), mock.patch.object(soak, "finish_soak") as cleanup, \
                    mock.patch.object(soak.records, "check_run", return_value={"integrity": {"verdict": "FAIL"}}), \
                    mock.patch("builtins.print"):
                path = Path(tmp) / "2026-12-19_wb20_budget"
                code = soak.main(["--run-dir", str(path), "--firmware", __file__, "--commit", "offline",
                                  "--relay-used", "relay1=0,relay2=0", "--case-id", "smoke", "--only", "velocity"])
                self.assertNotEqual(code, 0)
                self.assertEqual(cleanup.call_args.args[1], reason not in ("anomaly", "interrupted"))

    def test_command_propagates_record_check_after_successful_work(self):
        def finish(soak_run):
            soak_run.completed, soak_run.ended = 1, "case limit"
            return 0

        def record(**kwargs):
            result = {}
            kwargs["run"](mock.Mock(synchronized=True, evidence_budget=None), result)
            self.assertTrue(result["workload_verified"])
            return dict(result, port_closed=True)

        with tempfile.TemporaryDirectory() as tmp, mock.patch.object(soak, "run_recorded", record), \
                mock.patch.object(soak.records, "check_board"), mock.patch.object(soak.multi, "baseline_before"), \
                mock.patch.object(soak.inputs, "standstill"), \
                mock.patch.object(soak.records, "check_declarations", return_value={"verdict": "PASS"}), \
                mock.patch.object(soak.starts, "enter_state"), mock.patch.object(soak.Soak, "loop", finish), \
                mock.patch.object(soak.records, "restore", return_value=[]), mock.patch.object(soak, "_finish"), \
                mock.patch.object(soak.records, "check_run") as check, mock.patch("builtins.print"):
            for expected, integrity, session in ((1, "FAIL", "NOT RUN"), (2, "PASS", "FAIL"), (0, "PASS", "PASS")):
                check.return_value = {"integrity": {"verdict": integrity}, "session": {"verdict": session}}
                path = Path(tmp) / f"2026-12-19_wb20_mock{expected}"
                with self.subTest(expected=expected):
                    code = soak.main(["--run-dir", str(path), "--firmware", __file__, "--commit", "offline",
                                      "--relay-used", "relay1=0,relay2=0", "--case-id", "smoke",
                                      "--only", "velocity", "--cases", "1"])
                    self.assertEqual(code, expected)

    def test_scenario_record_is_valid_and_restorable(self):
        baseline = soak.records.load_baseline()
        args = types.SimpleNamespace(commit="c", port="COM13", case_id="K1", duration=60.0, cases=None,
                                     image_level="20", only=["velocity"])
        record = json.loads(json.dumps(soak.scenario_record(args, {"path": "f.bin", "sha256": "0" * 64}, baseline)))
        data = dict(schema=soak.records.SCENARIO_SCHEMA, prompt="20", slug="soak", date="2026-11-25",
                    run="2026-11-25_wb20_soak", **copy.deepcopy(record))
        self.assertEqual(soak.records.check_scenario(data), [])
        self.assertEqual(list(record["bounds"]["weights"]), ["velocity"])
        self.assertTrue(record["restoration_plan"]["admissible"])
        keys = {(e["drive"], e["key"]) for e in record["write_list"]}
        self.assertTrue({(2, "jog.speed"), (4, "io.y0"), (1, "io.x0"), (1, "profile.target"), (2, "io.x1"),
                         (4, "records.position.target")} <= keys)
        self.assertEqual(len([e for e in record["write_list"] if e["drive"] == 1 and e["key"].startswith("records.")]), 32)
        for address in soak.PT_DRIVES:
            plan = soak.pt_plan(baseline, address, "20")
            self.assertTrue(plan["admissible"])
            self.assertEqual(len([s for s in plan["steps"] if s["key"].startswith("io.")]), 4)
            self.assertEqual(len([s for s in plan["steps"] if soak.records.stage_step(s)]), 1)

    def test_merge_facts_is_a_union(self):
        merged = soak.merge_facts({"4": {"assign": {"x0": ["a"]}}, "n": 1}, {"4": {"assign": {"x0": ["a", "b"], "x1": ["c"]}}})
        self.assertEqual(merged, {"4": {"assign": {"x0": ["a", "b"], "x1": ["c"]}}, "n": 1})


def pt_trial(**changes):
    trial = {"run": {"verdict": ("PASS", None)}, "trigger": {"admitted": False, "reason": soak.SHORT_HOLD},
             "ons_before": 7, "ons_after": 7, "continued_motion": []}
    trial.update(changes)
    return trial


class PtTests(unittest.TestCase):
    """The PT trigger case: plan roles, verdict, relay accounting and in-case restoration."""

    def test_plan_admits_the_pt_layout_on_each_drive_over_baseline_others(self):
        steps = soak.plan_steps(["pt_trigger"])
        self.assertEqual(len(steps), 2 * len(soak.PT_DRIVES))
        self.assertEqual({(s["role"], s["output"], s["function"]) for s in steps},
                         {("selector", "relay2", 14), ("attributed_start", "mosfet1", 12)})
        self.assertEqual(stress.plan_check(steps, USED, {"relay2": 100}), [])
        self.assertRegex(stress.plan_check(steps, None)[0], "not stated")
        self.assertRegex(stress.plan_check(steps, {"relay1": 0, "relay2": 9950}, {"relay2": 100})[0], "budget")
        for terminal, function in (("x1", 14), ("x0", 7), ("x1", 4)):
            with self.subTest(terminal=terminal, function=function):
                bad = copy.deepcopy(steps[:2])  # Drive 1's case; drive 2 outside it.
                for step in bad:
                    step["assignments"][2][terminal] = function
                self.assertTrue(stress.plan_check(bad, USED))

    def test_pt_problems(self):
        self.assertEqual(soak.pt_problems("pt", pt_trial()), [])
        self.assertRegex(soak.pt_problems("pt", None)[0], "no trial")
        for change, text in ((dict(run={"verdict": ("FAIL", "change 790, expected 800")}), "expected 800"),
                             (dict(trigger={"admitted": True}), "short PIN hold"), (dict(ons_after=8), "short PIN hold"),
                             (dict(continued_motion=[4]), "continued motion")):
            with self.subTest(text):
                self.assertRegex(" ".join(soak.pt_problems("pt", pt_trial(**change))), text)

    def test_relay_problems(self):
        self.assertEqual(soak.relay_problems("pt", 2, 10.0), [])
        self.assertRegex(soak.relay_problems("pt", 4, 60.0)[0], "planned at most 3")
        self.assertRegex(soak.relay_problems("pt", 3, 3.0)[0], "3 relay2 operations in 3.0 s")

    def fixture(self, folder, ons_after=12):
        args = types.SimpleNamespace(seed=1, only=["pt_trigger"], relay_used=dict(USED), duration=1e6, cases=None,
                                     health_every=100)
        ptlive = FakeLive()
        ptlive.call = lambda name, **kwargs: {"ok": True, "outputs": [{"name": "relay2", "ons": ons_after}]}
        s = soak.Soak(FakeLive(), FakeLive(), args, Path(folder), ptlive)
        s.pt_plans = {a: {"steps": ["plan %d" % a]} for a in soak.PT_DRIVES}
        s.relays.observe([{"name": "relay2", "ons": 10}])
        return s

    def test_layout_records_and_mode_are_restored_on_the_same_drive_even_when_the_trial_fails(self):
        order = []

        @contextmanager
        def scope(live, cid, detail, members):
            self.assertEqual(members, [detail["address"]])
            self.assertEqual(live.pt_plan, s.pt_plans[members[0]])
            self.assertEqual(live.pt_entries, soak.pt_entries(members[0]))
            order.append(cid)
            try:
                yield
            finally:
                order.append("cleanup")
                detail["cleanup"] = [{"restored": False}]

        with tempfile.TemporaryDirectory() as folder:
            s = self.fixture(folder)
            s.relays.last_on["relay2"] = soak.time.monotonic()
            s.live.run = mock.Mock()
            with mock.patch.object(soak.pt, "setup_table", side_effect=lambda live, a, mode: order.append("setup")), \
                    mock.patch.object(soak.pt, "run_regression", side_effect=soak.probe.BenchError("lost")), \
                    mock.patch.object(soak.pt, "case_scope", scope), mock.patch.object(soak.records, "restore") as restore, \
                    mock.patch.object(soak.time, "sleep", side_effect=lambda s_: order.append("wait %.0f" % s_)), \
                    mock.patch.object(soak.multi, "prepared_stops") as stops, mock.patch.object(soak, "_finish"):
                with self.assertRaises(soak.probe.BenchError):
                    s.run_pt("pt_trigger", None)
                soak.finish_soak(s.live, False)
                stops.assert_not_called()
                restore.assert_not_called()
                self.assertTrue(s.live.run.hold_selection)
                s.live.run.folder.write_json.assert_called_once()
            self.assertEqual(order, ["wait 2", "G1", "setup", "cleanup"])
            self.assertEqual(s.relays.total("relay2"), 2)

    def test_pt_interrupted_after_losing_framing_keeps_case_without_console_calls(self):
        for member in soak.PT_DRIVES:
            with self.subTest(member=member), tempfile.TemporaryDirectory() as folder:
                s = self.fixture(folder)
                s.live.run = mock.Mock()
                s.live.console = s.ptlive.console
                s.random.choice = lambda _: member

                @contextmanager
                def interrupted(live, cid, detail, members):
                    yield
                    detail["cleanup"] = [dict(verified=[], restored=False, cleanup_error="lost inverse")]
                    live.console.synchronized = False
                    raise KeyboardInterrupt

                with mock.patch.object(soak.pt, "case_scope", interrupted), mock.patch.object(soak.pt, "setup_table"), \
                        mock.patch.object(soak.pt, "run_regression", side_effect=lambda p, a, r, out: out.update(pt_trial())), \
                        mock.patch.object(soak.multi, "prepared_stops") as stops:
                    with self.assertRaises(KeyboardInterrupt):
                        s.run_pt("pt_trigger", None)
                    soak.finish_soak(s.live, False)
                    stops.assert_not_called()
                self.assertTrue(s.live.run.hold_selection)
                s.live.run.folder.write_json.assert_called_once_with("pt_interrupted.json", s.live.detail["pt_case"])
                recorded = s.live.detail["pt_case"]
                self.assertEqual(recorded["address"], member)
                self.assertEqual(recorded["trial"], pt_trial())
                self.assertEqual(recorded["cleanup"][0]["cleanup_error"], "lost inverse")

    def test_a_passing_case_counts_its_relay_operations(self):
        with tempfile.TemporaryDirectory() as folder:
            s = self.fixture(folder, ons_after=16)
            with mock.patch.object(soak.pt, "setup_table"), mock.patch.object(soak.pt, "case_scope"), \
                    mock.patch.object(soak.pt, "run_regression", side_effect=lambda p, a, r, out: out.update(pt_trial())):
                detail, problems = s.run_pt("pt_trigger", None)
            self.assertEqual(detail["relay_operations"], 6)
            self.assertRegex(problems[0], "6 relay2 operations, planned at most 3")

    def test_pt_refuses_to_start_outside_the_baseline_state(self):
        with tempfile.TemporaryDirectory() as folder:
            s = self.fixture(folder)
            s.live.current = "NB"
            with mock.patch.object(soak.pt, "setup_table") as setup, self.assertRaises(soak.probe.BenchError):
                s.run_pt("pt_trigger", None)
            setup.assert_not_called()

    def test_relay_budget_ends_the_soak_before_a_pt_case(self):
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(soak.bench_switch, "headroom_problem",
                                                                        return_value=None):
            s = self.fixture(folder)
            s.relays.used["relay2"] = stress.RELAY_BUDGET - soak.PT_RELAY_OPS_MAX + 1  # One more case would overrun.
            s.runners["pt"] = mock.Mock()
            self.assertNotEqual(s.loop(), 0)
            self.assertEqual((s.ended, s.completed), ("relay budget", 0))
            s.runners["pt"].assert_not_called()

    def test_case_limited_plan_states_its_worst_case_relay_operations(self):
        with tempfile.TemporaryDirectory() as folder:
            s = self.fixture(folder)
            s.names, s.args.cases = list(soak.CASES), 1000
            share = soak.CASES["pt_trigger"][1] / sum(c[1] for c in soak.CASES.values())
            self.assertEqual(s.relay_planned(), {"relay2": soak.math.ceil(2 * 1000 * share * soak.PT_RELAY_OPS_MAX)})
            self.assertRegex(s.plan_check()[0], "mixed position layouts")
            s.args.relay_used = {"relay1": 0, "relay2": stress.RELAY_BUDGET}
            self.assertRegex(s.plan_check()[0], "exceed the budget")


class DeclarationTests(unittest.TestCase):
    """Wired bench 20 A7: no selection change or profile forget inside an armed session."""

    def soak(self, folder):
        args = types.SimpleNamespace(seed=1, only=None, relay_used=dict(USED), duration=1, cases=None, health_every=1)
        return soak.Soak(FakeLive(), FakeLive(), args, Path(folder), FakeLive())

    def test_declarations_are_shared_before_any_arm(self):
        for live in (FakeLive(),):
            live.record = {}
        with tempfile.TemporaryDirectory() as folder:
            s = self.soak(folder)
            for live in (s.live, s.vlive, s.ptlive):
                live.record = {}
            declarations = {"verdict": "PASS", "rows": [], "problems": []}
            s.share_declarations(declarations)
            self.assertTrue(all(live.record["declarations"] is declarations for live in (s.live, s.vlive, s.ptlive)))
            with self.assertRaises(soak.probe.BenchError):
                s.share_declarations({"verdict": "FAIL", "problems": ["drive 4 board differs"]})

    def test_interlock_with_shared_declarations_never_reads_them_again(self):
        """The regression: with the session's declarations the interlock selects no drive."""
        records = soak.records
        console = types.SimpleNamespace(command=mock.Mock(side_effect=AssertionError("no console traffic expected")))
        scenario = {"declarations": {"verdict": "PASS", "rows": [], "problems": []}, "max_age_ms": 300,
                    "running_members": []}
        with mock.patch.object(records, "check_declarations", side_effect=AssertionError("selection change")) as check, \
                mock.patch.object(records, "use_drive", side_effect=AssertionError("selection change")), \
                mock.patch.object(records, "check_input_agreement",
                                  return_value={"verdict": "FAIL", "problems": ["stop here"]}):
            entry = records.interlock(console, "mosfet2", scenario)
        check.assert_not_called()
        console.command.assert_not_called()
        self.assertEqual(entry["row"], "L1")

    def test_case_records_carry_duration_and_evidence(self):
        with tempfile.TemporaryDirectory() as folder:
            s = self.soak(folder)
            s.live.console = types.SimpleNamespace(evidence_budget=types.SimpleNamespace(bytes=2500000, records=4000))
            s.live.snapshots["cleanup_stops"] = {2: {"execution": "unknown"}}
            s.case_record("stop_input", {"verdicts": {"drive-reported": ["PASS", None]}}, [], None, soak.time.monotonic())
            line = json.loads((Path(folder) / "cases.jsonl").read_text(encoding="utf-8"))
            self.assertEqual(line["cleanup_stops"]["2"]["execution"], "unknown")
            self.assertEqual((line["case"], line["evidence_bytes"], line["verdicts"]["drive-reported"][0]),
                             ("stop_input", 2500000, "PASS"))

    def test_evidence_budget_option(self):
        base = ["--run-dir", "x", "--firmware", "f.bin", "--commit", "c", "--relay-used", "relay1=1,relay2=2"]
        self.assertEqual(soak.arguments(base).evidence_mib, 512)
        with mock.patch("sys.stderr"), self.assertRaises(SystemExit):
            soak.arguments(base + ["--evidence-mib", "8"])


class StartToleranceTests(unittest.TestCase):
    """Wired bench 20: drive 1's steady +1 increment B1 endpoint; never wider than the measured +-2."""

    def trial(self, error):
        members = {a: {"outcome": "attributed", "further": "none_seen", "bracket_us": [1, 2], "position_matches": e == 0,
                       "endpoint_error": e, "position_change": 2000 + (e or 0), "expected_change": 2000}
                   for a, e in ((1, error), (2, 0), (4, 0))}
        return {"index": 1, "analysis": {"members": members, "d_us": 10}}

    def test_prompt_09_keeps_no_tolerance_and_the_soak_admits_the_steady_offset(self):
        level = "drive-reported"
        self.assertEqual(soak.starts.start_verdicts([self.trial(1)], [1, 2, 4])[level][0], "FAIL")
        self.assertEqual(soak.starts.start_verdicts([self.trial(1)], [1, 2, 4], soak.START_TOLERANCE)[level],
                         ("PASS", None))
        self.assertEqual(soak.starts.start_verdicts([self.trial(-2)], [1, 2, 4], soak.START_TOLERANCE)[level][0], "PASS")
        for error in (3, -3, None):
            with self.subTest(error=error):
                verdict = soak.starts.start_verdicts([self.trial(error)], [1, 2, 4], soak.START_TOLERANCE)[level]
                self.assertEqual(verdict[0], "FAIL")
                self.assertIn("tolerance 2 increments", verdict[1])
        self.assertEqual(soak.START_TOLERANCE, 2)

    def test_soak_start_problems_use_the_tolerance(self):
        detail = {"trials": [self.trial(1)], "runs": 1}
        self.assertEqual(soak.start_problems("start_group", "B1", detail), [])
        detail = {"trials": [self.trial(3)], "runs": 1}
        self.assertRegex(soak.start_problems("start_group", "B1", detail)[0], "drive-reported FAIL")


class PreparedStopTests(unittest.TestCase):
    def test_finalization_holds_after_an_interrupted_or_partial_restore(self):
        for completed, started, restored in ((False, True, False), (False, False, False),
                                            (True, False, False), (True, False, True)):
            live = FakeLive()
            live.run = types.SimpleNamespace(scenario={"restoration_plan": {"steps": [{"key": "io.x0"}]}},
                                             field=mock.Mock())
            live.console = types.SimpleNamespace(synchronized=True)
            live.detail["cleanup_started"] = started
            rows = [dict(restored=restored, uncertain=not restored, baseline=1, ending=1, reason=None)]
            with self.subTest(completed=completed, started=started, restored=restored), \
                    mock.patch.object(soak.records, "restore", return_value=rows) as restore, \
                    mock.patch.object(soak, "_finish") as finish:
                with self.assertRaises(soak.probe.BenchError) if completed and not restored else nullcontext():
                    soak.finish_soak(live, completed)
                self.assertEqual(restore.called, completed)
                if completed:
                    self.assertTrue(restore.call_args.args[1]["steps"][0]["verify_only"])
                self.assertEqual(live.run.hold_selection, not restored)
                finish.assert_called_once()
                soak.multi.prepared_stops(live)  # Outer session's exception handler.
                self.assertEqual(live.events, [] if completed or started else ["group-stop"])

    def test_an_unavailable_drive_is_bound_by_one_read_then_stopped(self):
        """Wired bench 20 b4: a stop to a drive with no checked reply since the last selection is refused."""
        live = FakeLive()
        live.detail = {}
        sent = []

        def call(name, **kwargs):
            sent.append((name, kwargs.get("address")))
            if name == "group-stop":
                return {"ok": False, "result": "unavailable"}
            if name == "stop" and kwargs["address"] == 4 and sent.count(("stop", 4)) == 1:
                return {"ok": False, "result": "unavailable"}
            return {"ok": True, "result": "accepted"}
        live.call = call
        soak.multi.prepared_stops(live)
        self.assertEqual(sent, [("group-stop", None), ("stop", 1), ("stop", 2), ("stop", 4), ("read-state", 4), ("stop", 4)])
        self.assertTrue(live.detail["cleanup_started"])


class LiveConstructionTests(unittest.TestCase):
    def test_pt_and_velocity_runs_build_from_the_soak_arguments(self):
        # The soak crashed before any traffic when pt.Live read an address the soak arguments lack.
        args = soak.arguments(["--run-dir", "build/bench/2026-12-10_wb20_x", "--firmware", "f.bin",
                               "--commit", "c", "--relay-used", "relay1=0,relay2=0"])
        vlive = soak.velocity.Live(None, None, None, soak.drive_args(args, soak.VELOCITY_DRIVES[0]), 1.0)
        ptlive = soak.pt.Live(None, None, None, soak.drive_args(args, soak.PT_DRIVES[0]), 1.0)
        self.assertEqual((vlive.address, ptlive.address), (soak.VELOCITY_DRIVES[0], soak.PT_DRIVES[0]))
        self.assertFalse(hasattr(args, "address"))


class HostWatchTests(unittest.TestCase):
    def test_full_collections_over_the_limit_are_kept_largest_first(self):
        now = [0.0]
        watch = soak.HostWatch(clock=lambda: now[0])
        for seconds in (0.1, 0.3, 0.25):
            watch.collected("start", {"generation": 2})
            now[0] += seconds
            watch.collected("stop", {"generation": 2})
        watch.collected("start", {"generation": 0})
        now[0] += 5.0
        watch.collected("stop", {"generation": 0})  # Young generations are not timed.
        self.assertEqual([p["seconds"] for p in watch.snapshot()["gc_pauses"]], [0.3, 0.25])

    def test_kept_gaps_are_bounded(self):
        watch = soak.HostWatch()
        for index in range(soak.HostWatch.KEEP + 5):
            watch.keep(watch.gaps, 0.5 + index)
        gaps = watch.snapshot()["gaps"]
        self.assertEqual(len(gaps), soak.HostWatch.KEEP)
        self.assertEqual(gaps[0]["seconds"], 0.5 + soak.HostWatch.KEEP + 4)

    def test_thread_reports_a_process_gap(self):
        now = [0.0]

        def clock():
            now[0] += 0.1
            return now[0]

        watch = soak.HostWatch(clock=clock)
        waits = iter([False, False, True])

        def wait(_period):
            if len(watch.gaps) == 0 and now[0] > 0.1:
                now[0] += 2.0  # The process did not run for 2 s.
            return next(waits)

        watch.halt.wait = wait
        watch.run()
        self.assertEqual(len(watch.snapshot()["gaps"]), 1)
        self.assertGreaterEqual(watch.snapshot()["gaps"][0]["seconds"], 2.0)


if __name__ == "__main__":
    unittest.main()
