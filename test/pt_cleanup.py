"""Simulated ordinary PT setup, inverse and outer session boundaries."""
import copy
import json
from contextlib import ExitStack
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

import bench_pt as pt
import bench_probe as probe
import bench_records as records
import bench_scenarios as scenarios


class DriveConsole:
    """Return checked-terminal shapes and keep each drive's actual words separate."""
    def __init__(self, baseline):
        self.selected = 2
        self.synchronized = True
        self.generation = 1
        self.calls, self.writes, self.stops = [], [], []
        self.now = 0.
        self.drives = {int(a): {k: copy.deepcopy(v["raw"]) for k, v in {**d["reads"], **d["live"]}.items()}
                       for a, d in baseline["drives"].items()}
        self.stop_error = self.write_error = None

    def clock(self):
        return self.now

    def sleep(self, delay):
        self.now += delay

    def command(self, name, **kwargs):
        assert self.synchronized, name
        address = kwargs.get("address", self.selected)
        args = kwargs.get("driver_args", kwargs.get("host_args", ()))
        self.calls.append((name, address, args))
        data = self.drives[address]
        row = dict(ok=True, address=address, target=address, generation=self.generation, operation_id=len(self.calls),
                   configuration_generation=1, host_serial=dict(known=True, generation=1, baud=115200, format="8N1"))
        if name == "stop":
            self.stops.append(address)
            row.update(state="succeeded", outcome="observed", execution="acknowledged", completion="observed",
                       stop_policy="fast", uncertain=False)
            if self.stop_error:
                self.stop_error(address, row)
        elif name == "group-set":
            row.update(declaration=len(self.calls), binding_generation=self.generation,
                       members=[dict(address=a) for a in pt.DRIVES])
        elif name == "useaddr":
            self.selected = address
            self.generation += 1
            row.update(generation=self.generation)
        elif name == "motion-profile":
            row.update(saved=False, pending=False, restore_unsettled=False)
        elif name == "bench":
            row.update(outputs=[dict(name=n, active=False, ons=0) for n in probe.BENCH_OUTPUTS])
        elif name == "read-identity":
            row["identity"] = data["identity"]
        elif name == "read-state":
            row["steps"] = [dict(first=6, attempted_us=10, latest_us=20)]
            row["state_blocks"] = copy.deepcopy(data["state"])
            row["state_blocks"][0].update(running=False, alarm_flag=False, enabled=True, released=False)
        elif name == "read-config":
            row["config"] = dict(raw=dict(data["config"], input_polarity=data["io"][0]),
                                 inputs=[dict(known=True, function=v) for v in data["io"][1:5]])
        elif name == "driver":
            row.update(observation=copy.deepcopy(data["driver"]))
        elif name in ("io", "control", "segment"):
            key = name
            if name == "segment":
                key = "segment.%s.%s" % args[:2]
                row.update(segment_index=int(args[1]), driver_group=args[0] + "_segment")
            row["observation"] = dict(raw=list(data[key]))
        return row

    def apply(self, step, *, timeout_s, check=None):
        address, name, value = step["drive"], step["key"], step["target"]
        assert self.selected == address
        data = self.drives[address]
        raw = data[step["read"]]
        before = records.field_value(step, raw)
        reads = dict(io=self.command("io", driver_args=("read",)), config=self.command("read-config"),
                     identity=self.command("read-identity"), state=self.command("read-state"))
        if step["read"] != "io":
            command, kwargs = records._read_call(step["read"])
            reads["group"] = self.command(command, **kwargs)
        if check:
            check(reads)
        self.writes.append((address, name, step.get("index"), value))
        if name.startswith("io."):
            raw[probe.IO_FIELDS.index(name[3:])] = value
        elif name == "drive.position-mode":
            raw["raw"][6] = value
        elif name.endswith(".speed") or name == "records.start":
            raw[0] = value
        else:
            assert name == "records.position.target"
            raw[3:5] = value
        pair = type(value) is list
        entry = [1, int(step["register"], 16), before[0] if pair else before, value[0] if pair else value,
                 True, True, value[0] if pair else value, False, 0, "acknowledged"]
        self.calls.append(("setting", address, name))
        reply = dict(ok=True, address=address, operation_id=len(self.calls), generation=self.generation,
                     host_serial=dict(known=True, generation=1, baud=115200, format="8N1"), uncertain=False,
                     progress_columns=probe.DRIVER_PROGRESS_COLUMNS, progress=[entry],
                     pair_words=[[1, *before, *value, *value]] if pair else [], outcome="success", state="succeeded")
        if self.write_error:
            self.write_error(self.writes[-1], reply)
        return dict(written=reply["ok"], uncertain=reply["uncertain"], reply=reply, result=dict(ok=reply["ok"]))


class CleanupTest(unittest.TestCase):
    def setUp(self):
        stack = ExitStack()
        self.addCleanup(stack.close)
        stack.enter_context(patch.object(records, "check_declarations", return_value={"verdict": "PASS"}))
        stack.enter_context(patch.object(records, "check_input_agreement", return_value={"verdict": "PASS"}))
        # The real profile owner and qualification are exercised separately in pt_returns.
        stack.enter_context(patch.object(pt, "pin_profile", create=True, side_effect=self.pin))
        stack.enter_context(patch.object(pt, "verify_profile", create=True, side_effect=self.verify))
        stack.enter_context(patch.object(records, "apply_write", DriveConsole.apply))
        self.baseline = records.load_baseline()

    def pin(self, live, address, **kwargs):
        words = self.console.drives[address]["motion-profile"]
        if words != self.baseline["drives"][str(address)]["reads"]["motion-profile"]["raw"]:
            raise probe.BenchError("bad profile")
        return live.snapshots.setdefault("pt_profiles", {}).setdefault(address, dict(
            address=address, binding_generation=self.console.generation, serial_generation=1, words=list(words), source_id=14))

    def verify(self, live, address):
        self.assertEqual(self.console.selected, address)
        return self.pin(live, address)

    def start(self, address=1, cid="P1"):
        self.console = DriveConsole(self.baseline)
        self.args = SimpleNamespace(timeout=5, image_level="21", cases=[cid], address=address, drives=None)
        facts = pt.pt_facts()
        writes, plan, cases = pt.plan(self.args, self.baseline, facts)[:3]
        scenario = dict(cases=cases, facts=facts, case_writes=[], restoration_plan=plan, write_list=writes,
                        drives=[dict(address=a, required_enabled=True) for a in pt.DRIVES])
        self.run = scenarios._Run(json.loads(json.dumps(scenario)), Mock())
        self.run.folder.write_json.side_effect = self.save
        self.result = None

    def save(self, name, obj):
        if name == "pt.json":
            self.result = obj

    def run_outer(self, setup):
        with patch.object(pt, "setup_table", side_effect=setup):
            try:
                scenarios._pt(self.console, self.args, {}, self.run, self.baseline)
            except (probe.BenchError, KeyboardInterrupt):
                self.run.deviations.append("preflight or interruption")
            finally:
                scenarios._finish(self.console, self.run, 5)

    def test_outer_stop_is_one_obligation_even_if_synchronized(self):
        for fault in ("negative", "interrupt", "framing"):
            for changed in (False, True):
                with self.subTest(fault=fault, changed=changed):
                    self.start()
                    c = self.console

                    def stop_error(address, row):
                        if len(c.stops) == 1:
                            if fault == "framing":
                                c.synchronized = False
                                raise probe.BenchError("lost framing")
                            if fault == "interrupt":
                                raise KeyboardInterrupt
                            row.update(ok=False, outcome="uncertain")
                    c.stop_error = stop_error

                    def partial(live, address, *args, **kwargs):
                        records.use_drive(c, address)
                        if changed:
                            pt.write_field(live, address, "io.x0", 12)
                        raise probe.BenchError("partial layout")
                    self.run_outer(partial)
                    self.assertEqual(c.stops, [1] if fault == "framing" else [1, 2, 4])
                    self.assertEqual(c.writes, [(1, "io.x0", None, 12)] if changed else [])
                    self.assertEqual(c.selected, 1)
                    self.assertTrue(self.run.hold_selection)
                    self.assertFalse(self.run.workload_verified())

    def test_stale_stop_or_standstill_blocks_inverse_and_reselection(self):
        for member in pt.DRIVES:
            for fault in ("stop-binding", "stop-serial", "old-stop", "idle-binding", "idle-serial", "duplicate", "stale"):
                with self.subTest(member=member, fault=fault):
                    self.start()
                    c = self.console
                    send = c.command

                    def inject(name, **kwargs):
                        row = send(name, **kwargs)
                        if c.stops and row["address"] == member:
                            if name == "stop" and fault == "old-stop":
                                row["operation_id"] = 1
                            if ((name == "stop" and fault.startswith("stop")) or
                                    (name == "read-state" and fault.startswith("idle"))):
                                if fault.endswith("binding"):
                                    row["generation"] += 1
                                else:
                                    row["host_serial"]["generation"] += 1
                            if name == "read-state" and fault in ("duplicate", "stale"):
                                row["operation_id"] = 9999 if fault == "duplicate" else 1
                        return row

                    def partial(live, address, *args, **kwargs):
                        pt.write_field(live, address, "io.x0", 12)
                        raise probe.BenchError("partial layout")

                    c.command = inject
                    self.run_outer(partial)
                    self.assertEqual(c.stops, [1, 2, 4])
                    self.assertEqual(c.writes, [(1, "io.x0", None, 12)])
                    self.assertTrue(self.run.hold_selection)
                    self.assertEqual(c.selected, 1)

    def test_later_preflight_drift_revokes_earlier_restoration(self):
        self.start()
        live = pt.Live(self.console, self.run, self.baseline, self.args, 5)
        with pt.case_scope(live, "P1", {}, [1]):
            pt.write_field(live, 1, "io.x0", 12)
        self.console.drives[1]["io"][1] = 9
        with self.assertRaises(probe.BenchError), pt.case_scope(live, "P5", {}, [1]):
            self.fail("unexpected setup")
        field = self.run.fields[(1, "io.x0", None)]
        self.assertTrue(field["uncertain"])
        self.assertFalse(field["restored"])
        self.assertTrue(self.run.hold_selection)

    def test_shared_start_needs_its_own_slot_inverse(self):
        self.start(4)
        live = pt.Live(self.console, self.run, self.baseline, self.args, 5)
        with pt.case_scope(live, "P1", {}, [4]):
            with self.assertRaises(probe.BenchError):
                pt.write_field(live, 4, "records.start", 60, index=2)
        self.assertFalse(self.console.writes)

    def test_p7_cannot_plan_a_slot_one_start_write(self):
        self.start(4)
        scenario = self.run.scenario
        fields = scenario["write_list"]
        fields.append(dict(drive=4, key="records.start", index=1, candidate=60))
        scenario["restoration_plan"] = records.restoration_plan(self.baseline, fields, "21", scenario["facts"])
        live = pt.Live(self.console, self.run, self.baseline, self.args, 5)
        with self.assertRaises(probe.BenchError):
            with pt.case_scope(live, "P1", {}, [4]):
                pt.write_field(live, 4, "records.start", 60, index=1)
        self.assertFalse(self.console.writes)

    def test_p7_shared_start_round_trip_and_lost_ack(self):
        for slot in range(2, 9):
            for lost in (False, True):
                with self.subTest(slot=slot, lost=lost):
                    self.start(4)
                    scenario = self.run.scenario
                    fields = scenario["write_list"]
                    fields.append(dict(drive=4, key="records.start", index=slot, candidate=60))
                    scenario["restoration_plan"] = records.restoration_plan(self.baseline, fields, "21", scenario["facts"])
                    live = pt.Live(self.console, self.run, self.baseline, self.args, 5)
                    if lost:
                        self.console.write_error = lambda event, reply: reply.update(ok=False, uncertain=True)
                    with ExitStack() as stack:
                        if lost:
                            stack.enter_context(self.assertRaises(probe.BenchError))
                        # Exercise the existing table owner, without registering a live P7 trial.
                        with pt.case_scope(live, "P1", {}, [4]):
                            pt.write_field(live, 4, "records.start", 60, index=slot)
                            pt.write_field(live, 4, "records.start", 180, index=slot)
                    expected = [60] if lost else [60, 180, 0]
                    self.assertEqual(self.console.writes, [(4, "records.start", slot, v) for v in expected])
                    self.assertEqual(self.run.hold_selection, lost)
                    self.assertEqual(self.console.drives[4]["segment.start.1"][0], 0)

    def test_selected_record_read_is_current_and_bound_before_arm(self):
        for member in pt.DRIVES:
            for fault in ("none", "wrong-index", "mode", "old-driver", "active", "binding"):
                with self.subTest(member=member, fault=fault):
                    self.start(member)
                    live = pt.Live(self.console, self.run, self.baseline, self.args, 5)
                    with pt.case_scope(live, "P1", {}, [member]):
                        send = self.console.command

                        def inject(name, **kwargs):
                            row = send(name, **kwargs)
                            if name == "segment" and fault == "wrong-index":
                                row["segment_index"] += 1
                            if name == "driver" and fault == "mode":
                                row["observation"]["raw"][6] = 1
                            if name == "driver" and fault == "old-driver":
                                row["operation_id"] = 1
                            if name == "read-state" and fault == "active":
                                row["state_blocks"][0]["running"] = True
                            if name == "segment" and fault == "binding":
                                row["generation"] += 1
                            return row

                        with patch.object(self.console, "command", side_effect=inject):
                            if fault == "none":
                                words, position, source = pt.arm_reads(live, member, 1)
                                self.assertEqual(words, self.console.drives[member]["segment.position.1"])
                                self.assertIsNotNone(position)
                                self.assertGreater(source, 1)
                            else:
                                with self.assertRaises(probe.BenchError):
                                    pt.arm_reads(live, member, 1)

    def test_before_setup_requires_exact_originals(self):
        for key in ("driver", "config", "identity", "segment.position.16", "segment.start.9", "motion-profile"):
            with self.subTest(key=key):
                self.start()
                raw = self.console.drives[1][key]
                if key == "driver":
                    raw["raw"][6] = 1
                elif key == "config":
                    raw["subdivision"] = 2000
                elif key == "identity":
                    raw["raw_active_node"] = 4
                else:
                    raw[0] += 1
                setup = Mock(side_effect=probe.BenchError("reached setup"))
                self.run_outer(setup)
                setup.assert_not_called()
                self.assertFalse(self.console.writes)

    def table(self, address, cid, *, failure=False):
        from pt_grades import sample

        def trial(live, n, mode, members, **kwargs):
            t = sample(cid, n, drive=address)
            if failure:
                t["results"][members[-1]]["outcome"] = "transport_error"
            return t

        with patch.object(pt, "pt_trial", side_effect=trial) as attempt, \
                patch.object(pt, "return_to", return_value={"restored": True}) as returned:
            scenarios._pt(self.console, self.args, {}, self.run, self.baseline)
            scenarios._finish(self.console, self.run, 5)
        json.dumps(self.result)
        return attempt.call_count, returned.call_count

    def test_complete_table_and_abort_through_session(self):
        for cid, members in (("P1", [1]), ("P1", [2]), ("P1", [4]), ("P9", pt.DRIVES)):
            for fail in (False, True):
                with self.subTest(case=cid, members=members, fail=fail):
                    self.start(members[0], cid)
                    c = self.console
                    before = copy.deepcopy(c.drives)
                    calls = self.table(members[0], cid, failure=fail)
                    result = self.result["cases"][cid]
                    self.assertEqual(calls, (1, 0) if fail else (8, 8 * len(members)), result.get("error"))
                    case, = result["cleanup"]
                    self.assertTrue(case["restored"], case.get("cleanup_error"))
                    self.assertEqual(case["verified"], members)
                    self.assertEqual(self.run.workload_verified(), not fail)
                    self.assertEqual(c.drives, before)
                    self.assertEqual(c.selected, 2)
                    self.assertEqual(c.stops, pt.DRIVES)
                    self.assertEqual(len(case["writes"]), len(c.writes))
                    self.assertTrue(all(w["confirmed"] and w["prior_id"] < w["write_id"] < w["read_id"]
                                        for w in case["writes"]))
                    self.assertTrue(all(f["restored"] and f["baseline"] == f["ending"] and not f["uncertain"]
                                        for f in self.run.fields.values()))
                    for a in members:
                        inverses = [w["key"] for w in case["writes"] if w["drive"] == a and w["inverse"]]
                        self.assertEqual(inverses[:4], ["io.x0", "io.x3", "io.x1", "io.x2"])
                        self.assertEqual(len(inverses)*2, len([w for w in c.writes if w[0] == a]))

    def test_uncertain_write_or_interrupted_inverse_holds_affected_member(self):
        for member in pt.DRIVES:
            for failure in ("pair", "scalar", "stored_without_ack", "wrong_member", "inverse", "readback"):
                with self.subTest(member=member, failure=failure):
                    self.start(1, "P9")
                    c = self.console
                    cut = []

                    def inject(write, reply):
                        address, key, index, value = write
                        if address != member or cut:
                            return
                        if failure == "inverse":
                            if key == "io.x0" and value == 1:
                                cut.append(len(c.calls))
                                raise KeyboardInterrupt
                            return
                        if key.endswith(".speed" if failure == "scalar" else ".target"):
                            cut.append(len(c.calls))
                            if failure == "stored_without_ack":
                                reply["progress"][0][4] = False
                            elif failure == "wrong_member":
                                reply["address"] = 3
                            elif failure == "readback":
                                c.drives[member]["segment.position.1"][4] += 1
                            else:
                                raise probe.BenchError("lost reply")
                    c.write_error = inject
                    counts = self.table(1, "P9")
                    self.assertEqual(counts, (8, 24) if failure == "inverse" else (0, 0))
                    self.assertTrue(cut)
                    self.assertFalse([x for x in c.calls[cut[0]:] if x[0] in ("setting", "useaddr", "arm-segment")])
                    self.assertEqual(c.selected, member)
                    self.assertEqual(c.stops, pt.DRIVES)
                    self.assertTrue(self.run.hold_selection)
                    self.assertFalse(self.run.workload_verified())
                    case, = self.result["cases"]["P9"]["cleanup"]
                    self.assertIn("cleanup_error", case)
                    self.assertFalse(case["writes"][-1]["confirmed"])
                    self.assertTrue(any(f["uncertain"] and f["drive"] == member for f in self.run.fields.values()))

    def test_noop_cleanup_and_confirmed_partial_setup(self):
        for changed in (False, True):
            self.start()
            c = self.console

            def partial(live, address, *args, **kwargs):
                if changed:
                    pt.write_field(live, address, "io.x0", 12)
                raise KeyboardInterrupt
            self.run_outer(partial)
            self.assertEqual(c.writes, [(1, "io.x0", None, v) for v in (12, 1)] if changed else [])
            self.assertFalse(self.run.hold_selection)
            self.assertTrue(self.result["cases"]["P1"]["cleanup"][0]["restored"])
            self.assertFalse(self.run.workload_verified())

    def test_setup_ramp_drift_before_first_write(self):
        self.start()
        c = self.console
        read = pt.read_records

        def drift(live, address):
            c.drives[address]["segment.position.16"][1] += 1
            return read(live, address)
        with patch.object(pt, "read_records", side_effect=drift):
            self.assertEqual(self.table(1, "P1"), (0, 0))
        self.assertFalse(c.writes)
        self.assertTrue(self.run.hold_selection)

    def test_known_unsent_qualification_failure_allows_prior_inverse(self):
        self.start()
        c = self.console

        def refuse(console, step, *, timeout_s, check):
            if step["key"].endswith(".speed"):
                check(dict(group=c.command("segment", driver_args=("position", "1", "read")),
                           identity=c.command("read-identity")))
                raise records.PrerequisiteError("qualification refused before TX")
            return console.apply(step, timeout_s=timeout_s, check=check)
        with patch.object(records, "apply_write", side_effect=refuse):
            self.assertEqual(self.table(1, "P1"), (0, 0))
        self.assertEqual(c.writes, [(1, "records.position.target", 1, [0, v]) for v in (400, 5000)])
        self.assertFalse(self.run.hold_selection)
        self.assertFalse(self.run.workload_verified())
        self.assertTrue(self.result["cases"]["P1"]["cleanup"][0]["writes"][1]["unsent"])

    def test_deadman_restores_trigger_first_and_polarity_last(self):
        for cid in ("B1", "W0b", "W0c"):
            for failed in (False, True):
                with self.subTest(case=cid, failed=failed):
                    self.start(1, cid)
                    c = self.console
                    before = copy.deepcopy(c.drives)
                    holds = []

                    def enable(live):
                        holds.append(len(c.writes))
                        live.deadman_on_us = 100
                    with patch.object(pt.velocity, "deadman_on", side_effect=enable):
                        calls = self.table(1, cid, failure=failed)
                    case = self.result["cases"][cid]
                    self.assertEqual(calls, (1, int(not failed)), case.get("error"))
                    self.assertTrue(case["cleanup"][0]["restored"], case.get("error"))
                    self.assertEqual(len(holds), 2)
                    self.assertEqual([c.writes[i][1::2] for i in holds], [("io.x3", 5), ("io.x3", 0)])
                    io = [(key, value) for _, key, _, value in c.writes if key.startswith("io.")]
                    self.assertEqual(io[:2], [("io.input-polarity", 8), ("io.x3", 5)])
                    self.assertEqual(io[4:6], [("io.x0", 12), ("io.x0", 1)])
                    self.assertEqual(io[-2:], [("io.x3", 0), ("io.input-polarity", 0)])
                    self.assertEqual(c.drives, before)
                    self.assertEqual(self.run.workload_verified(), not failed)

    def test_no_setup_when_evidence_capacity_or_inverse_is_missing(self):
        for failure in ("records", "route", "profile"):
            with self.subTest(failure=failure):
                self.start()
                c = self.console
                if failure == "records":
                    c.evidence_budget = SimpleNamespace(max_records=24000, records=1, max_bytes=64000000,
                                                        bytes=0, exhausted=False)
                elif failure == "route":
                    self.run.scenario["restoration_plan"]["steps"][0]["write"]["kwargs"]["address"] = 4
                else:
                    call = c.command

                    def saved(name, **kwargs):
                        row = call(name, **kwargs)
                        if name == "motion-profile":
                            row["saved"] = True
                        return row
                    c.command = saved
                setup = Mock()
                self.run_outer(setup)
                setup.assert_not_called()
                self.assertFalse(c.writes)
                if failure == "profile":
                    self.assertFalse([x for x in c.calls if x[0] == "useaddr" or x[2] == ("forget",)])
