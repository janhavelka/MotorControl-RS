"""Exercise wired 20's actual case loop against independent, mutable drive images."""
import copy
import json
from pathlib import Path
from types import SimpleNamespace
from bench_multi_test import DeclarationConsole
import tempfile
import unittest
from unittest.mock import Mock, patch

import bench_soak_wired as soak
from bench_scenarios_test import POSITION_RELATION
from pt_returns import ReturnBench, words as position_words


class Fixture(ReturnBench):
    def __init__(self):
        super().__init__(4)
        self.synchronized = True
        self.fault = None
        self.writes = []
        self.moves = []
        self.inverse = []
        self.before = copy.deepcopy(self.settings)
        self.group = DeclarationConsole()
        self.group.required = set()
        self.position = dict.fromkeys(soak.DRIVES, 100)
        for address, position in self.position.items():
            self.state[address]["position"] = position_words(position)
        self.plans = []
        self.after_stage = False
        self.stop_id = 0

    def begin(self, name, **kwargs):
        self.calls.append((name, kwargs))
        handle = SimpleNamespace(accepted=True, operation_id=self._next(), name=name)
        if name == "move-relative":
            self.settings[4]["motion-profile"][1:] = [100, 100, 60, 0, 3000]
            handle.terminal = dict(ok=True, operation_id=handle.operation_id, execution="acknowledged",
                                   setup_execution="acknowledged", staging_applied=True, address=4,
                                   generation=self.binding, staging_words=[100, 100, 60, 0, 3000])
        elif name == "position-interrupt":
            raise TimeoutError("interrupt admission lost")
        elif name == "velocity":
            address = kwargs["address"]
            speed = int(kwargs["velocity_args"][0])
            self.settings[address]["velocity"]["raw_speed"] = speed
            self.moves.append(address)
            if self.fault == "admission":
                raise TimeoutError("velocity admission lost")
            handle.terminal = dict(ok=True, operation_id=handle.operation_id, state="succeeded",
                                   host_serial=dict(generation=self.serial + (self.fault == "wrong serial")),
                                   generation=self.binding, address=address, target=address, uncertain=False,
                                   setup_execution="acknowledged", execution="acknowledged",
                                   staging_applied=True, staging_words=[speed, 100, 100],
                                   stop_execution="acknowledged", stop_completion="observed")
        elif name == "group-plan-submit":
            handle.members = []
            for a, (kind, target) in self.plans[-1].items():
                words = self.settings[a]["motion-profile"]
                value = target if kind == "relative" else target + 100
                words[4:] = [value >> 16 & 65535, value & 65535]
                handle.members.append(dict(address=a, operation_id=self._next(), effective_native=value,
                                           setup_execution="acknowledged", stage_execution="acknowledged",
                                           stage_readback="match"))
                if self.fault == "profile drift" and len(self.plans) == 2 and a == 1:
                    words[1] += 1
                self.position[a] = target + (self.position[a] if kind == "relative" else 100)
            self.stop_id = 0
            if self.fault == "endpoint":
                self.position[2] += 10
            for address, position in self.position.items():
                self.state[address]["position"] = position_words(position)
            if self.fault == "admission":
                raise TimeoutError("group admission lost")
        elif name == "group-stop":
            handle.reply = self.stop_group(kwargs["host_args"][0], handle.operation_id)
        else:
            raise AssertionError(name)
        return handle

    def wait(self, handle, release=True):
        if handle.name in ("velocity", "move-relative"):
            return handle.terminal
        if handle.name == "group-stop":
            return handle.reply
        members = [dict(row, start="started", execution="acknowledged",
                        outcome="cancelled" if self.stop_id else "observed", interrupted_by_stop=bool(self.stop_id))
                   for row in handle.members]
        if self.fault == "wrong target":
            members[1]["effective_native"] += 1
        if self.fault == "old move":
            members[1]["operation_id"] = 1
        return dict(ok=not self.stop_id, operation_id=handle.operation_id, members=members,
                    declaration=self.group.declaration, binding_generation=self.binding,
                    host_serial=dict(generation=self.serial + (self.fault == "wrong serial")))

    def stop_group(self, policy, operation):
        if self.fault == "lost stop":
            raise TimeoutError("lost stop")
        if self.fault == "unavailable":
            return dict(ok=False, result="unavailable", execution="not_transmitted")
        self.stop_id = operation
        members = [dict(address=a, operation_id=self._next(), state="succeeded", outcome="observed",
                        execution="acknowledged", completion="observed", admission="admitted", uncertain=False)
                   for a in soak.DRIVES if not (a == 2 and self.fault == "missing member")]
        if self.fault == "old child":
            members[1]["operation_id"] = 1
        if self.fault == "not attempted":
            members[1].update(operation_id=0, admission="not_attempted")
        if hasattr(self, "session"):
            for m, observed in zip(members, self.session["members"]):
                observed.update(stop_id=m["operation_id"] if self.fault != "stale stop" else 1, stop_result="confirmed")
                result = observed.get("result")
                if result:
                    outcome = self.fault if self.fault in ("transport_error", "deadline", "cancelled") else "stopped"
                    result.update(outcome=outcome, stop_requested=True, stopped_after_stop=self.fault != "no standstill",
                                  stop_id=1 if self.fault == "stale result" else m["operation_id"])
        return dict(ok=True, group_kind="stop", state="succeeded", stop_policy=policy,
                    operation_id=1 if self.fault == "old stop" else operation,
                    host_serial=dict(generation=self.serial + (self.fault == "wrong stop serial")),
                    declaration=self.group.declaration + (self.fault == "wrong declaration"),
                    binding_generation=self.binding + (self.fault == "wrong binding"), count=len(members), members=members)


    def _command(self, name, address, host, driver, kwargs):
        if name == "velocity-read":
            reply = super()._command(name, address, host, driver, kwargs)
            if self.fault == "old velocity read" and self.inverse:
                reply["operation_id"] = self.velocity_inverse_id
            reply.update(address=address, generation=self.binding, target=address,
                         host_serial=dict(generation=self.serial))
            return reply
        if name == "velocity-restore":
            self.inverse.append(self.selected)
            if self.fault == "lost":
                raise TimeoutError("velocity inverse lost")
            self.settings[self.selected]["velocity"]["raw_speed"] = 120
            self.velocity_inverse_id = self._next()
            return dict(ok=True, operation_id=self.velocity_inverse_id, execution="acknowledged", session_ok=True,
                        target_generation=self.binding, serial_generation=self.serial, address=self.selected,
                        words=[120, 100, 100], readback=[120, 100, 100], snapshot_id=int(host[0]))
        if name == "segment" and driver[2] == "set":
            assert self.selected == address
            number, value = int(driver[1]), int(driver[4])
            raw = self.settings[address]["segment.position.%d" % number]
            register = 0x0060 + 6 * (number - 1)
            if driver[3] == "target":
                new = [value >> 16 & 65535, value & 65535]
                pair = [[1, *raw[3:5], *new, *new]]
                prior, current = raw[3], new[0]
                raw[3:5] = new
            else:
                register += 2
                prior, current, pair = raw[0], value, []
                raw[0] = value
            self.writes.append((address, name, number, value))
            return dict(ok=True, operation_id=self._next(), state="succeeded", address=address,
                        target=address, generation=self.binding, host_serial=dict(generation=self.serial),
                        progress_columns=soak.probe.DRIVER_PROGRESS_COLUMNS, pair_words=pair,
                        progress=[[1, register, prior, current, True, True, current, False, 0, "acknowledged"]])
        if name == "stop":
            if self.fault == "interrupt first stop" and address == 1:
                raise KeyboardInterrupt
            if self.fault == "lost stop":
                raise TimeoutError("lost stop")
            reply = super()._command(name, address, host, driver, kwargs)
            reply.update(generation=self.binding, target=address)
            if self.fault == "old stop":
                reply["operation_id"] = 1
            if self.fault == "wrong stop serial":
                reply["host_serial"]["generation"] += 1
            return reply
        if name == "read-state" and self.fault == "drift" and self.after_stage:
            self.state[address]["position"][-1] += 1
        if (name == "read-state" and len(self.plans) == 1 and address == 2
                and self.fault in ("stale settling", "settling binding", "settling serial")):
            reply = super()._command(name, address, host, driver, kwargs)
            if self.fault == "stale settling":
                reply["operation_id"] = 1
            if self.fault == "settling binding":
                reply["generation"] += 1
            if self.fault == "settling serial":
                reply["host_serial"]["generation"] += 1
            return reply
        if name == "read-state" and self.fault == "old state" and any(
                cmd in ("stop", "group-stop", "velocity") for cmd, _ in self.calls):
            reply = super()._command(name, address, host, driver, kwargs)
            reply["operation_id"] -= 100
            return reply
        if name == "motion-profile" and host == ("read",) and self.inverse and self.fault == "drift inverse":
            self.settings[self.selected]["motion-profile"][-1] += 1
        if name == "stats":
            return dict(ok=True, started=self.operation)
        if name == "group-stop":
            return self.stop_group(host[0], self._next())
        if name.startswith("group-"):
            if name == "group-set":
                self.group.binding = self.binding
                self.group.functions = self.io(4)[1:5]
            elif name == "group-plan-begin":
                self.plans.append({})
            elif name == "group-plan-add":
                self.plans[-1][int(host[0])] = (host[1], int(host[2]))
            reply = self.group.command(name, host_args=host)
            if name == "group-read-state":
                reply.update(operation_id=self._next(), host_serial=dict(generation=self.serial))
                for m in reply["members"]:
                    m["operation_id"] = self._next()
                    self.group.state_ids[m["address"]] = m["operation_id"]
                    m["raw_position"] = self.position[m["address"]] & 0xffffffff
            if name.startswith("group-start-speed"):
                reply["serial_generation"] = self.serial
                if self.fault == "revoked" and self.after_stage and int(host[0]) == 2:
                    reply["start_speed_relation_required"] = True
            return reply
        if name in ("io", "driver") and driver[0] == "set":
            assert self.selected == address
            if name == "io":
                raw = self.io(address)
                index = soak.probe.IO_FIELDS.index(driver[1])
                register = soak.probe.IO_REGISTERS[index]
            else:
                raw = self.settings[address]["driver"]["raw"]
                index = 6
                register = 0x0050
            old = raw[index]
            raw[index] = value = int(driver[2])
            self.writes.append((address, name, index, value))
            self.configuration += 1
            reply = dict(ok=True, operation_id=self._next(), state="succeeded", address=address,
                         target=address, generation=self.binding, host_serial=dict(generation=self.serial),
                         progress_columns=soak.probe.DRIVER_PROGRESS_COLUMNS,
                         progress=[[1, register, old, value, True, True, value, False, 0, "acknowledged"]])
            if self.fault == "lost setting":
                raise KeyboardInterrupt
            return reply
        if name == "arm-position":
            if self.fault == "admission":
                raise TimeoutError("admission lost")
            members = []
            for a in soak.DRIVES if "group" in host else [4]:
                words = self.settings[a]["motion-profile"]
                base = soak.stops.position({"position_words": self.state[a]["position"]})
                target = int(host[2]) + (base if host[1] == "absolute-by" else 0)
                if self.fault == "target":
                    target = 100
                if self.fault == "rpm":
                    words[3] = 900
                if self.fault == "ramp":
                    words[1] += 1
                words[4:] = [target >> 16 & 65535, target & 65535]
                self.moves.append(a)
                members.append(dict(address=a, staged_words=words[1:], stage_execution="acknowledged",
                                    stage_operation_id=self._next(), staged=True, baseline_position=base,
                                    expected_displacement=target if host[1] == "relative" else 0,
                                    expected_endpoint=target if host[1] != "relative" else 0,
                                    position_mode=self.settings[a]["driver"]["raw"][6]))
            self.after_stage = True
            self.session = dict(operation_id=self._next(), phase="armed", members=members)
            if "group" in host:
                for member in members:
                    member["stage_operation_id"] = self.session["operation_id"]
            if self.fault == "stale stage":
                members[-1]["stage_operation_id"] = 1
            return dict(ok=True, session=copy.deepcopy(self.session))
        if name == "arm-trigger":
            rows = [dict(address=a, io=self.io(a)[:5], io_started_us=self.now_us) for a in soak.DRIVES]
            if self.fault == "binding":
                self.binding += 1
            self.session.update(phase="done", isolation=dict(admitted=True, rows=rows),
                                source=dict(on_us=self.now_us, off_us=self.now_us + 50))
            for member in self.session["members"]:
                delta = member["expected_displacement"] or member["expected_endpoint"] - member["baseline_position"]
                if len(self.session["members"]) == 3:
                    address = member["address"]
                    self.position[address] = member["baseline_position"] + (100 if delta == 3000 else delta)
                    self.state[address]["position"] = position_words(self.position[address])
                outcome = self.fault if self.fault in ("transport_error", "deadline", "cancelled") else "attributed"
                member["result"] = dict(known=True, outcome=outcome, further="none_seen", state="succeeded",
                                        completion="finite_stopped", execution="observed", start="observed",
                                        position_known=True, missing=[],
                                        stop_input_observed=self.fault != "no X3", stop_input_us=20400000 if self.fault == "late X3" else 20000000,
                                        completed_us=20100000,
                                        position_change=100 if delta == 3000 else delta,
                                        expected_change=delta, expected_known=True,
                                        change_observed=True, running_observed=True,
                                        change_start_us=self.now_us, change_end_us=self.now_us + 1)
            final = self.session["members"][-1]["result"]
            if self.fault == "different expectation":
                final.update(expected_change=0, position_change=0)
            if self.fault == "incomplete":
                final["completion"] = "not_observed"
            if self.fault == "unknown position":
                final["position_known"] = False
            if self.fault == "trigger":
                raise TimeoutError("lost trigger")
            return dict(ok=True)
        if name == "arm-inspect":
            return dict(ok=True, session=copy.deepcopy(self.session))
        if name in ("velocity-limits", "velocity-qualification-install", "group-clear", "disarm"):
            return dict(ok=True)
        if name == "motion-profile" and host == ("restore",):
            self.inverse.append(self.selected)
            if self.fault == "lost":
                raise TimeoutError("lost inverse")
        if name == "motion-profile-stage":
            self.inverse.append(self.selected)
            if self.fault == "lost":
                raise TimeoutError("lost inverse")
            words = self.settings[self.selected]["motion-profile"]
            before = list(words)
            words[1:] = list(map(int, host[:5]))
            return dict(ok=True, address=self.selected, before=before, readback=words[1:],
                        serial_generation=self.serial, target_generation=self.binding)
        return super()._command(name, address, host, driver, kwargs)


class SoakCleanupTests(unittest.TestCase):
    def fixture(self, name="start_relative"):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        args = soak.arguments(["--run-dir", folder.name, "--firmware", __file__, "--commit", "offline",
                               "--relay-used", "relay1=0,relay2=0", "--only", name, "--cases", "1"])
        baseline = soak.records.load_baseline()
        for layout in soak.position_layouts([name]):
            args.group_relations = {4: dict(POSITION_RELATION, input_functions=list(layout))}
        if name == "pt_trigger":
            args.pt_relations = {4: dict(POSITION_RELATION, input_functions=list(soak.pt.LAYOUT.values()))}
        record = soak.scenario_record(args, {}, baseline)
        live = soak.multi.Live(soak._Run(json.loads(json.dumps(record)), Mock()), baseline, args)
        live.console = console = Fixture()
        live.current = "BASE"
        live.edges = lambda: ([dict(at_us=console.session["source"]["on_us"] + 1, active=False)], [])
        vlive = soak.velocity.Live(console, live.run, baseline, soak.drive_args(args, 2), args.timeout)
        ptlive = soak.pt.Live(console, live.run, baseline, soak.drive_args(args, 1), args.timeout)
        ptlive.facts = record["facts"]
        runner = soak.Soak(live, vlive, args, Path(folder.name), ptlive)
        runner.velocity_plans = {a: soak.records.restoration_plan(
            baseline, [e for e in record["write_list"] if e["drive"] == a and soak.records.snapshot_route(e["key"])],
            args.image_level, soak.starts.facts(), context=soak.SNAPSHOTS) for a in soak.VELOCITY_DRIVES}
        runner.pt_plans = {a: soak.pt_plan(baseline, a, args.image_level) for a in soak.PT_DRIVES}
        return runner, console

    def test_selected_stage_is_restored_before_credit(self):
        for name in ("start_relative", "start_absolute", "stop_input"):
            runner, console = self.fixture(name)

            with self.subTest(case=name), patch.dict(soak.starts.CASES["A7"], stop_at_s=0), \
                    patch.object(soak.starts, "unarmed_pulse", return_value=20000000):
                self.assertEqual(runner.loop(), 0, runner.summary())
                self.assertEqual(console.settings, console.before)
                self.assertEqual(console.inverse, [4])
                self.assertTrue(runner.live.detail["profiles"][4]["verified"])
                if name == "stop_input":
                    entry = json.loads((runner.folder / "cases.jsonl").read_text())
                    arm = entry["start_case"]["arms"][-1]
                    result = arm["results"][0]["result"]
                    self.assertLessEqual(arm["stop_pulse"]["on_us"], result["stop_input_us"])
                    self.assertLessEqual(result["stop_input_us"], result["completed_us"])

    def test_short_travel_is_not_a_group_stop(self):
        for terminal in ({"ok": False, "result": "unavailable"},
                         {"ok": True, "members": [{"address": a} for a in (1, 4)]}):
            trial = dict(stop=terminal, classification={a: {"class": "stopped"} for a in soak.DRIVES})
            with self.subTest(terminal=terminal):
                self.assertTrue(soak.start_problems("group_stop_armed", "B2", dict(trials=[trial], runs=1)))

    def test_completion_must_match_the_armed_displacement(self):
        for name in ("start_relative", "start_absolute", "start_group"):
            for fault in ("different expectation", "incomplete", "unknown position"):
                runner, console = self.fixture(name)
                console.fault = fault
                with self.subTest(case=name, fault=fault):
                    self.assertEqual(runner.loop(), 3)
                    self.assertEqual(runner.completed, 0)
                    self.assertEqual(console.settings, console.before)
                    self.assertEqual(console.inverse, list(soak.DRIVES) if name == "start_group" else [4])

    def test_second_inverse_loss_cannot_reuse_first_case_restoration(self):
        for name, addresses, prefix in (("velocity", [2], "jog."), ("group_absolute_staged", soak.DRIVES, "profile."),
                                        ("start_group", soak.DRIVES, "profile."), ("start_relative", [4], "profile.")):
            runner, console = self.fixture(name)
            runner.args.cases = 2
            family = soak.CASES[name][0]
            run = runner.runners[family]

            def fault_second(*args):
                if runner.completed:
                    console.fault = "lost"
                return run(*args)

            runner.runners[family] = fault_second
            with self.subTest(case=name), patch.object(runner.random, "choice", side_effect=[2, 600, 2, 600]), \
                    patch.object(soak.velocity, "settle", return_value={"moving": False}):
                self.assertEqual(runner.loop(), 3)
                self.assertEqual(runner.completed, 1)
                self.assertEqual(console.inverse, [*addresses, addresses[0]])
                rows = [r for r in runner.live.run.fields.values() if r["key"].startswith(prefix)]
                self.assertEqual({row["drive"] for row in rows}, set(addresses))
                for row in rows:
                    self.assertFalse(row["restored"])
                    self.assertTrue(row["uncertain"])
                    self.assertIsNone(row["ending"])
                    self.assertFalse((row.get("restoration") or {}).get("verified"))

    def test_selected_inverse_requires_an_echo_even_with_matching_words(self):
        runner, console = self.fixture()
        console.fail_at = "exception"
        self.assertEqual(runner.loop(), 3)
        self.assertEqual(console.inverse, [4])
        self.assertFalse(runner.live.detail["profiles"][4]["verified"])
        self.assertTrue(runner.live.run.hold_selection)

    def test_stale_stop_or_changed_serial_blocks_profile_inverses(self):
        for name in ("start_relative", "start_group", "group_stop_armed", "group_absolute_staged"):
            for fault in ("old stop", "wrong stop serial"):
                runner, console = self.fixture(name)
                console.fault = fault
                with self.subTest(case=name, fault=fault), patch.dict(soak.starts.CASES["B2"], stop_at_s=0):
                    self.assertEqual(runner.loop(), 3)
                    self.assertEqual(runner.completed, 0)
                    self.assertFalse(console.inverse)
                    self.assertEqual([cmd for cmd, _ in console.calls].count("arm-trigger"), int(name != "group_absolute_staged"))

    def test_cleanup_stop_cannot_reuse_a_settling_operation(self):
        runner, console = self.fixture("group_absolute_staged")
        command = console._command

        def stale(name, address, host, driver, kwargs):
            reply = command(name, address, host, driver, kwargs)
            if name == "stop" and address == 1:
                settled = runner.live.detail["group_trials"][-1]["settling"]
                reply["operation_id"] = settled[1]["operation_id"]
            return reply

        console._command = stale
        self.assertEqual(runner.loop(), 3)
        self.assertEqual(len(console.plans), 2)
        self.assertFalse(console.inverse)
        self.assertTrue(runner.live.run.hold_selection)

    def test_group_plan_checks_actual_target_and_profile_before_inverse(self):
        for name in ("group_relative_staged", "group_absolute_sequential", "group_stop_fast"):
            for fault in ("wrong target", "wrong serial", "old move", "profile drift"):
                runner, console = self.fixture(name)
                console.fault = fault
                with self.subTest(case=name, fault=fault), patch.object(soak.multi, "STOP_AFTER_S", 0):
                    self.assertEqual(runner.loop(), 3)
                    self.assertEqual(len(console.plans), 2 if fault == "profile drift" else 1)
                    self.assertFalse(console.inverse)
                    self.assertEqual(runner.completed, 0)

    def test_increasing_state_ids_before_the_stop_do_not_authorize_an_inverse(self):
        for name in ("start_relative", "start_group", "group_absolute_staged", "velocity"):
            runner, console = self.fixture(name)
            console.fault = "old state"
            with self.subTest(case=name), patch.object(runner.random, "choice", side_effect=[2, 600]), \
                    patch.object(soak.velocity, "settle", return_value={"moving": False}):
                self.assertEqual(runner.loop(), 3)
                self.assertFalse(console.inverse)
                self.assertEqual(runner.completed, 0)

    def test_old_state_or_position_drift_after_verified_inverse_blocks_credit(self):
        for fault in ("old state", "drift"):
            runner, console = self.fixture()
            restore = runner.restore_case

            def changed():
                if fault == "old state":
                    console.fault = fault
                else:
                    console.state[4]["position"][-1] += 5
                return restore()

            with self.subTest(fault=fault), patch.object(runner, "restore_case", changed):
                self.assertEqual(runner.loop(), 3)
                self.assertEqual(console.inverse, [4])
                self.assertEqual(runner.completed, 0)
                self.assertIn("stopped_before_restore", runner.live.detail)

    def test_mode_drift_blocks_credit(self):
        runner, console = self.fixture("velocity")

        def drift(name, argument):
            console.settings[2]["driver"]["raw"][6] = 1
            return {}, []

        runner.runners["velocity"] = drift
        self.assertEqual(runner.loop(), 3)
        self.assertEqual((runner.completed, runner.ended), (0, "anomaly"))

    def test_group_arms_pin_qualify_restore_and_stop_each_policy_once(self):
        for name in ("start_group", "group_stop_armed"):
            runner, console = self.fixture(name)
            with self.subTest(name=name), patch.dict(soak.starts.CASES["B2"], stop_at_s=0):
                self.assertEqual(runner.loop(), 0, runner.summary())
                self.assertEqual(console.inverse, list(soak.DRIVES))
                self.assertEqual(console.before, console.settings)
                stops = [kw["host_args"][0] for cmd, kw in console.calls if cmd == "group-stop"]
                self.assertEqual(stops, ["fast"] if name == "start_group" else ["normal", "fast"])
                self.assertEqual(runner.summary()["counts"], {name: 1})
                record = json.loads((runner.folder / "cases.jsonl").read_text())
                self.assertEqual(len(record["shared_trials"]), len(stops))
                for trial in record["shared_trials"]:
                    for address in soak.DRIVES:
                        settled = trial["settling"][str(address)]
                        self.assertTrue(settled["settled"])
                        self.assertLess(settled["previous"]["operation_id"], settled["operation_id"])
                        self.assertEqual(settled["address"], address)

    def test_interrupted_arm_drift_blocks_next_policy_without_repeating_stop(self):
        runner, console = self.fixture("group_stop_armed")
        original = console._command
        samples = []

        def drift(name, address, host, driver, kwargs):
            if name == "read-state" and address == 2 and console.stop_id:
                samples.append(902 if samples else 900)
                console.state[2]["position"] = position_words(samples[-1])
            return original(name, address, host, driver, kwargs)

        with patch.object(console, "_command", drift), patch.dict(soak.starts.CASES["B2"], stop_at_s=0):
            self.assertEqual(runner.loop(), 3)
        self.assertEqual([cmd for cmd, _ in console.calls if cmd in ("arm-trigger", "group-stop", "stop")],
                         ["arm-trigger", "group-stop"])
        self.assertFalse(console.inverse)
        trial = json.loads((runner.folder / "cases.jsonl").read_text())["shared_trials"][0]
        self.assertEqual(trial["settling"]["2"]["reason"], "position drift")
        self.assertEqual(trial["stop_terminal"]["stop_policy"], "normal")

    def test_serial_group_plans_pin_and_restore_each_member(self):
        for name, (family, _, _) in soak.CASES.items():
            if family != "group":
                continue
            runner, console = self.fixture(name)
            with self.subTest(name=name), patch.object(soak.multi, "STOP_AFTER_S", 0):
                self.assertEqual(runner.loop(), 0, runner.summary())
                self.assertEqual(len(console.plans), 2)
                self.assertEqual(console.inverse, list(soak.DRIVES))
                self.assertEqual(console.before, console.settings)
                self.assertEqual(runner.summary()["counts"], {name: 1})

    def test_return_needs_current_settling_samples_on_every_member(self):
        for name in ("group_stop_fast", "group_absolute_staged"):
            for fault in ("stale settling", "settling binding", "settling serial"):
                runner, console = self.fixture(name)
                console.fault = fault
                with self.subTest(case=name, fault=fault), patch.object(soak.multi, "STOP_AFTER_S", 0):
                    self.assertEqual(runner.loop(), 3)
                    self.assertEqual(len(console.plans), 1)
                    self.assertFalse(console.inverse)
                    self.assertEqual(runner.completed, 0)

    def test_group_abort_before_arm_never_overwrites_unexplained_drift(self):
        for name in ("start_group", "group_stop_armed"):
            runner, console = self.fixture(name)

            def refuse(live):
                console.settings[1]["motion-profile"][-1] += 10
                raise soak.probe.BenchError("budget before arm")

            with self.subTest(case=name), patch.object(soak.starts, "require_headroom", refuse):
                self.assertEqual(runner.loop(), 3)
                self.assertIn("budget before arm", runner.anomalies[0]["error"])
                self.assertFalse(console.moves or console.inverse)
                self.assertEqual(console.selected, 1)
                self.assertTrue(runner.live.run.hold_selection)

    def test_interrupt_during_cleanup_stop_still_stops_other_members_once(self):
        for name in ("group_absolute_staged", "group_stop_armed"):
            runner, console = self.fixture(name)
            console.fault = "interrupt first stop"
            refused = dict(ok=False, result="unavailable", execution="not_transmitted")
            with self.subTest(case=name), patch.dict(soak.starts.CASES["B2"], stop_at_s=0), \
                    patch.object(console, "stop_group", return_value=refused):
                self.assertEqual(runner.loop(), 3)
                soak.finish_soak(runner.live, False)
                self.assertEqual([kw["address"] for cmd, kw in console.calls if cmd == "stop"], list(soak.DRIVES))
                self.assertFalse(console.inverse)
                self.assertTrue(runner.live.run.hold_selection)
                self.assertIn("KeyboardInterrupt", runner.live.detail["prepared_stop_errors"][0])

    def test_velocity_verified_on_same_drive_or_held_without_replay(self):
        for fault in (None, "admission", "lost", "wrong serial", "old velocity read"):
            runner, console = self.fixture("velocity")
            console.fault = fault
            with self.subTest(fault=fault), patch.object(runner.random, "choice", side_effect=[2, 600]), \
                    patch.object(soak.velocity, "settle", return_value={"moving": False}):
                self.assertEqual(runner.loop(), 3 if fault else 0, runner.summary())
                self.assertEqual(console.moves, [2])
                self.assertEqual(console.inverse, [] if fault in ("admission", "wrong serial") else [2])
                detail = runner.live.detail["velocity_case"]
                self.assertEqual(detail["source"]["address"], 2)
                if not fault:
                    self.assertTrue(detail["verified"])
                    self.assertEqual(console.before, console.settings)
                else:
                    soak.finish_soak(runner.live, False)
                    self.assertTrue(runner.live.run.hold_selection)
                    self.assertEqual(console.selected, 2)
                    self.assertIn("velocity", runner.vlive.snapshots)
                    self.assertEqual(console.inverse, [] if fault in ("admission", "wrong serial") else [2])

    def test_pt_runs_the_same_case_scope_and_table_cleanup_on_each_drive(self):
        def observe(live, address, number, trial):
            self.assertEqual(console.selected, address)
            self.assertEqual(console.io(address)[1:5], list(soak.pt.LAYOUT.values()))
            self.assertEqual(number, 2)
            trial.update(run={"verdict": ("PASS", None)}, ons_before=1, ons_after=1,
                         trigger={"admitted": False, "reason": soak.SHORT_HOLD})

        for member in soak.PT_DRIVES:
            runner, console = self.fixture("pt_trigger")
            with self.subTest(member=member), patch.object(runner.random, "choice", return_value=member), \
                    patch.object(soak.pt, "run_regression", observe):
                self.assertEqual(runner.loop(), 0, runner.summary())
                self.assertEqual(console.before, console.settings)
                self.assertEqual({row[0] for row in console.writes}, {member})
                self.assertEqual(runner.live.detail["pt_case"]["cleanup"][0]["verified"], [member])

    def test_interrupt_stops_once_then_verifies_same_snapshot(self):
        def retrigger(live, trial, read_before, handles):
            staged = [100, 100, 60, 0, 3000]
            console.settings[4]["motion-profile"][1:] = staged
            if console.fault == "wrong target":
                staged[-1] += 1
                console.settings[4]["motion-profile"][1:] = staged
            binding = dict(address=4, target=4, generation=console.binding, host_serial=dict(generation=console.serial))
            original = dict(binding, operation_id=123, execution="acknowledged",
                            setup_execution="acknowledged", staging_applied=True, staging_words=staged)
            trigger = dict(tx_accepted=8, tx_complete=True, qualified=True, response_confirmed=True, execution_unknown=False)
            replacement = dict(binding, operation_id=124, execution="acknowledged", outcome="acknowledged",
                               staging_words=staged, trigger_evidence=trigger)
            if console.fault == "replacement binding":
                replacement["generation"] += 1
            trial.update(original=original, original_id=123, interrupt=replacement, interrupt_accepted=True,
                         analysis=dict(stationary_endpoint=True, minus_start=4000))
            if console.fault == "abort":
                raise KeyboardInterrupt

        for fault in (None, "abort", "lost stop", "replacement binding", "wrong target"):
            runner, console = self.fixture("interrupt")
            console.fault = fault
            with self.subTest(fault=fault), patch.object(soak.starts, "run_retrigger", retrigger):
                self.assertEqual(runner.loop(), 3 if fault else 0, runner.summary())
                if fault:
                    soak.finish_soak(runner.live, False)
                self.assertEqual([kw["address"] for cmd, kw in console.calls if cmd == "stop"].count(4), 1)
                self.assertEqual(console.inverse, [4] if fault in (None, "abort") else [])
                if fault in (None, "abort"):
                    self.assertEqual(console.settings, console.before)
                else:
                    self.assertEqual(console.selected, 4)
                self.assertEqual(runner.completed, int(fault is None))

    def test_uncertainty_never_replays_or_switches_away(self):
        for fault in ("lost setting", "admission", "trigger", "binding", "drift", "lost stop", "lost", "drift inverse"):
            runner, console = self.fixture()
            console.fault = fault
            with self.subTest(fault=fault):
                self.assertEqual(runner.loop(), 3, runner.summary())
                self.assertEqual((runner.completed, runner.ended), (0, "anomaly"))
                before = list(console.writes), list(console.inverse)
                selected = console.selected
                soak.finish_soak(runner.live, False)
                soak.multi.prepared_stops(runner.live)
                self.assertEqual(before, (console.writes, console.inverse))
                self.assertEqual(console.selected, selected)
                self.assertTrue(runner.live.run.hold_selection)
                self.assertEqual(console.inverse, [4] if fault in ("lost", "drift inverse") else [])
                self.assertLessEqual([kw["address"] for cmd, kw in console.calls if cmd == "stop"].count(4), 1)
                self.assertTrue(all(not output["active"] for output in console.outputs.values()))
                record = json.loads((runner.folder / "cases.jsonl").read_text())
                self.assertFalse(record["profiles"]["4"]["verified"])
                self.assertTrue(record["error"] or record["problems"])

    def test_failed_or_revoked_group_arm(self):
        for fault in ("lost stop", "missing member", "unavailable", "revoked", "stale stop", "old child"):
            runner, console = self.fixture("group_stop_armed")
            console.fault = fault
            with self.subTest(fault=fault), patch.dict(soak.starts.CASES["B2"], stop_at_s=0):
                self.assertEqual(runner.loop(), 3)
                soak.finish_soak(runner.live, False)
                calls = [cmd for cmd, _ in console.calls]
                self.assertEqual(calls.count("arm-trigger"), 0 if fault == "revoked" else 1)
                self.assertEqual(calls.count("group-stop"), 1)
                self.assertEqual(console.inverse, list(soak.DRIVES) if fault == "revoked" else [])
                self.assertEqual(calls.count("stop"), 3 if fault == "unavailable" else 0)
                self.assertEqual(runner.completed, 0)

    def test_named_mixes_refuse_before_setup_and_repeated_selected_requalifies(self):
        runner, console = self.fixture("start_relative")
        runner.args.group_relations = None
        with self.assertRaisesRegex(soak.probe.BenchError, "mixed position"):
            soak.group_preflight(console, list(soak.CASES), 5, runner.args)
        runner.args.cases = 2
        with self.assertRaisesRegex(soak.probe.BenchError, "drives.*4"):
            soak.group_preflight(console, runner.names, 5, runner.args)
        with self.assertRaisesRegex(soak.probe.BenchError, "PT returns"):
            soak.group_preflight(console, ["pt_trigger"], 5, runner.args)
        self.assertFalse(console.calls)
        relation = dict(POSITION_RELATION, input_functions=[7, 2, 3, 0])
        runner.args.group_relations = {4: relation}
        soak.group_preflight(console, ["start_absolute", "start_relative"], 5, runner.args)
        runner.live.run.scenario["facts"]["4"]["group_relation"] = relation
        self.assertEqual(runner.loop(), 0, runner.summary())
        calls = [cmd for cmd, _ in console.calls]
        self.assertEqual(calls.count("motion-profile-start-speed-relation"), 2)
        self.assertEqual(console.inverse, [4, 4])
        self.assertEqual(runner.summary()["counts"], {"start_relative": 2})

    def test_main_publishes_case_and_segment_status_and_retains_failed_pin(self):
        for fault in (None, "lost", "mode", "revoked"):
            console = Fixture()
            console.fault = fault
            if fault == "mode":
                console.settings[2]["driver"]["raw"][6] = 1
            if fault == "revoked":
                console.required = True
            session = {}

            def record(**kwargs):
                kwargs["run"](console, session)
                return dict(session, port_closed=True)

            with self.subTest(fault=fault), tempfile.TemporaryDirectory() as root, \
                    patch.object(soak, "run_recorded", record), patch.object(soak.records, "check_board"), \
                    patch.object(soak.starts.Live, "edges", lambda _: (
                        [dict(at_us=console.session["source"]["on_us"] + 1, active=False)], [])), \
                    patch.object(soak.records, "check_run", return_value={"integrity": {"verdict": "PASS"},
                                                                          "session": {"verdict": "PASS"}}), \
                    patch("builtins.print"):
                path = Path(root) / "2026-12-27_wb20_offline"
                source = Path(root) / "synthetic.json"
                source.write_text(json.dumps([dict(POSITION_RELATION, input_functions=[7, 2, 3, 0])]), encoding="utf-8")
                evidence = [] if fault == "revoked" else ["--group-relations", str(source)]
                code = soak.main(["--run-dir", str(path), "--firmware", __file__, "--commit", "offline",
                                  "--relay-used", "relay1=0,relay2=0", "--only", "start_relative", "--cases", "1", *evidence])
                summary = json.loads((path / "soak.json").read_text())
                self.assertEqual(code, 3 if fault else 0, summary)
                self.assertEqual(summary["completed"], int(not fault))
                self.assertEqual(bool(session.get("workload_verified")), not fault)
                result = json.loads((path / "result.json").read_text())
                self.assertEqual(set(result["cases"][0]["verdicts"].values()), {"FAIL" if fault else "PASS"})
                if fault in ("mode", "revoked"):
                    self.assertFalse(console.moves or console.writes)
                else:
                    line = json.loads((path / "cases.jsonl").read_text())
                    self.assertEqual(line["profiles"]["4"]["verified"], not fault)
                    self.assertEqual(console.inverse, [4])

    def test_confirmed_group_endpoint_error_restores_without_a_recovery_move(self):
        runner, console = self.fixture("group_absolute_staged")
        console.fault = "endpoint"
        self.assertEqual(runner.loop(), 3)
        self.assertEqual(len(console.plans), 1)
        self.assertEqual(console.inverse, list(soak.DRIVES))
        self.assertEqual(console.settings, console.before)
        self.assertEqual(runner.completed, 0)
        self.assertIn("endpoint", runner.anomalies[0]["problems"][0])
        with self.assertRaisesRegex(soak.probe.BenchError, "cannot be resumed"):
            runner.loop()
        self.assertEqual(len(console.plans), 1)

    def test_budget_between_cases_or_after_known_layout_change(self):
        runner, console = self.fixture("group_stop_armed")
        console.evidence_budget = SimpleNamespace(max_records=7000, records=0, bytes=0,
                                                  max_bytes=5 * 1024 * 1024, exhausted=False)
        self.assertEqual(runner.loop(), 3)
        self.assertIn("both trials", runner.ended)
        self.assertFalse(console.moves or console.writes or runner.anomalies)
        runner, console = self.fixture()
        with patch.object(soak.starts, "require_headroom", side_effect=soak.probe.BenchError("budget inside")):
            self.assertEqual(runner.loop(), 3)
        self.assertEqual(runner.ended, "anomaly")
        self.assertTrue(console.writes)
        self.assertFalse(console.moves)
        self.assertEqual(console.settings, console.before)
        self.assertIn("budget inside", runner.anomalies[0]["error"])

    def test_malformed_inverse_has_no_layout_writes(self):
        runner, console = self.fixture()
        step = next(s for s in runner.live.run.scenario["restoration_plan"]["steps"]
                    if s["drive"] == 4 and s["key"] == "io.x0")
        step["write"]["kwargs"]["address"] = 1
        self.assertEqual(runner.loop(), 3)
        self.assertFalse(console.moves or console.writes)
        self.assertIn("incorrect input inverse", runner.anomalies[0]["error"])

    def test_short_travel_requires_a_valid_member_result(self):
        for name in ("group_stop_armed", "stop_input"):
            extra = ("stale result", "no standstill") if name == "group_stop_armed" else ("no X3", "late X3")
            for fault in ("transport_error", "deadline", "cancelled", *extra):
                runner, console = self.fixture(name)
                console.fault = fault
                with self.subTest(name=name, fault=fault), patch.dict(soak.starts.CASES["B2"], stop_at_s=0), \
                        patch.dict(soak.starts.CASES["A7"], stop_at_s=0), \
                        patch.object(soak.starts, "unarmed_pulse", return_value=20000000):
                    self.assertEqual(runner.loop(), 3)
                    self.assertEqual(runner.completed, 0)
                    self.assertEqual([cmd for cmd, _ in console.calls].count("arm-trigger"), 1)

    def test_corrupt_stage_prevents_any_start(self):
        for name in ("start_relative", "start_absolute", "start_group"):
            for fault in ("target", "rpm", "ramp", "stale stage"):
                runner, console = self.fixture(name)
                console.fault = fault
                with self.subTest(name=name, fault=fault):
                    self.assertEqual(runner.loop(), 3)
                    self.assertNotIn("arm-trigger", [cmd for cmd, _ in console.calls])
                    self.assertEqual(runner.completed, 0)

    def test_stop_for_different_group_or_without_member_admission_forbids_return(self):
        for fault in ("wrong declaration", "wrong binding", "not attempted", "old child"):
            runner, console = self.fixture("group_stop_fast")
            console.fault = fault
            with self.subTest(fault=fault), patch.object(soak.multi, "STOP_AFTER_S", 0):
                self.assertEqual(runner.loop(), 3)
                self.assertEqual(len(console.plans), 1)
                self.assertEqual(runner.completed, 0)
                self.assertFalse(console.inverse)

    def test_lost_interrupt_admission_keeps_profile_and_selection(self):
        runner, console = self.fixture("interrupt")
        with patch.object(soak.stops, "wait_running", return_value=True):
            self.assertEqual(runner.loop(), 3)
        self.assertIn("position-interrupt", [cmd for cmd, _ in console.calls])
        self.assertEqual([cmd for cmd, kw in console.calls if cmd == "stop" and kw["address"] == 4], ["stop"])
        self.assertFalse(console.inverse)
        self.assertEqual(console.selected, 4)
        self.assertTrue(runner.live.detail["start_case"]["pending"])
