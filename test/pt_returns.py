"""PT serial returns through a simulated three-drive console, no ports."""
from copy import deepcopy
from types import SimpleNamespace
import unittest
from unittest.mock import Mock

import bench_pt as pt
import bench_pt_settings as settings
from bench_scenarios_test import PositionBench, fakes


class ReturnBench(PositionBench):
    def __init__(self, address):
        super().__init__(address)
        self.required = False
        self.saved = False
        self.after = 0
        self.offset = 0
        self.fail_at = None
        self.feedback_reads = 0

    def _command(self, name, address, host, driver, kwargs):
        if name == "release":
            if self.fail_at == "release":
                raise TimeoutError("release lost")
            return dict(ok=True)
        if name == "read-state" and self.after and self.selected == address:
            self.feedback_reads += 1
            if self.feedback_reads == {"drift": 3, "late-drift": 6}.get(self.fail_at):
                self.state[address]["position"][-1] += 1
        if name == "useaddr":
            self.binding += 1
        if name == "motion-profile":
            current = self.settings[self.selected][name]
            if host == ("read",) and not self.saved:
                self.saved = True
                self.original = list(current)
            if host == ("read",) and self.after and self.fail_at == "replaced":
                self.original = list(current)
            if host == ("read",) and self.after and self.fail_at == "start-word":
                current[0] += 1
            if host == ("read",) and self.after and self.fail_at == "final" and self.restored:
                current[3] += 1
            if host == ("forget",):
                self.saved = False
            if host == ("restore",):
                current[1:] = self.original[1:]
                self.configuration += 1
                self.restored = True
                if self.fail_at == "inverse":
                    raise KeyboardInterrupt
        row = super()._command(name, address, host, driver, kwargs)
        if name in ("driver", "control", "segment"):
            row.update(address=address, generation=self.binding, host_serial=dict(generation=self.serial))
        if name == "segment":
            row["segment_index"] = int(driver[1])
        if name == "stop":
            row.update(address=address, target=address, generation=self.binding, host_serial=dict(generation=self.serial),
                       state="succeeded", completion="observed", stop_policy=kwargs["stop_policy"])
            if self.fail_at == "stop":
                row["ok"] = False
        if name == "motion-profile":
            row.update(saved=self.saved)
            if host == ("restore",):
                ack = bytes([self.selected, 0x90, 2] if self.fail_at == "exception" else [self.selected, 16, 0, 0x21, 0, 5])
                row["write_reply_hex"] = (ack + pt.probe.wire_crc(ack).to_bytes(2, "little")).hex()
                row.update(restored=True, phase=3, write_tx_complete=True, write_closure_qualified=True,
                           write_tx_accepted=19, write_binding_generation=self.binding,
                           write_serial_generation=self.serial, write_configuration_generation=self.configuration-1)
                if self.fail_at == "ack":
                    row["write_closure_qualified"] = False
        return row

    def begin(self, name, **kwargs):
        self.calls.append((name, kwargs))
        assert name == "move-absolute" and self.selected == kwargs["address"]
        if self.fail_at == "admission":
            raise TimeoutError("admission lost")
        if self.fail_at in ("refusal", "known-refusal"):
            return SimpleNamespace(accepted=False, operation_id=0, address=self.selected)
        self.after = int(kwargs["move_args"][0])
        self.restored = False
        self.rpm = int(kwargs["move_args"][3])
        return SimpleNamespace(accepted=True, operation_id=self._next(), address=self.selected)

    def wait(self, handle, **kwargs):
        address = handle.address
        if not handle.accepted:
            return dict(ok=False, result="unavailable", operation_id=0, reason="start_speed_relation",
                        bus_traffic=False if self.fail_at == "known-refusal" else None)
        self.state[address]["position"] = words(self.after + self.offset)
        profile = self.settings[address]["motion-profile"]
        profile[3:] = [self.rpm, *words(self.after)]
        if self.fail_at == "terminal":
            raise KeyboardInterrupt
        ok = self.fail_at != "failed"
        return dict(ok=ok, state="succeeded" if ok else "failed", outcome="observed" if ok else "observation_limit",
                    status="OK", detail=0, completion="observed" if ok else "not_observed",
                    staging_applied=True, setup_execution="acknowledged",
                    uncertain=self.fail_at == "uncertain", operation_id=handle.operation_id, target=address, address=address,
                    generation=self.binding, configuration_generation=self.configuration,
                    host_serial=dict(generation=self.serial), staging_words=profile[1:], endpoint_native=self.after,
                    endpoint_known=True, move_kind="absolute", execution="acknowledged")


def words(value):
    return [(value >> 16) & 65535, value & 65535]


def fixture(address=1):
    console = ReturnBench(address)
    live = pt.Live(console, Mock(), deepcopy(fakes.BASELINE), SimpleNamespace(address=address), 5)
    live.pt_plan = dict(admissible=True, steps=[dict(drive=a, write=dict(command="motion-profile-stage",
                          kwargs=dict(host_args=("100", "100", "60", "0", "5000", "0", str(a)))))
                                                for a in pt.DRIVES])
    live.pt_entries = [dict(drive=address, key="profile." + k, index=None, candidate=0)
                       for k in ("acceleration", "deceleration", "speed", "target")]
    live.pending_write = None
    live.stop_unconfirmed = live.profile_unsettled = False
    live.pt_attempts = {}
    live.pt_case = dict(id="P11", binding=console.binding, serial=console.serial, selected=address, addresses=[address])
    return live


def relation(live, address):
    reads = live.baseline["drives"][str(address)]["reads"]
    return dict(address=address, raw_word=reads["motion-profile"]["raw"][0], config=reads["config"]["raw"],
                input_functions=[12, 14, 15, 16], minimum_rpm=47, evidence="synthetic test",
                activation_evidence="synthetic activation witness")


def ready(address=1, *, required=False):
    live = fixture(address)
    if required or address == 4:
        live.facts[str(address)]["position_relation"] = relation(live, address)
        live.console.required = True
    pt.pin_profile(live, address)
    live.console.io(address)[1:5] = [12, 14, 15, 16]
    live.console.state[address]["position"] = words(1000)
    live.console.configuration += 1
    live.pt_case["started"] = True
    return live


def count(live, name, args=None):
    return sum(1 for n, kw in live.console.calls if n == name and (args is None or kw.get("host_args") == (args,)))


def signed_case(address):
    args = SimpleNamespace(address=address, drives=None, cases=["W0c"], image_level="21")
    live = pt.Live(ReturnBench(address), Mock(hold_selection=False), fakes.BASELINE, args, 5)
    if address == 4:
        live.facts["4"]["position_relation"] = dict(relation(live, address), input_functions=live.console.io(4)[1:5])
    live.pt_entries, live.pt_plan = pt.plan(args, live.baseline, live.facts)[:2]
    return live


class ReturnTest(unittest.TestCase):
    def test_drive_four_refuses_unqualified_return_even_at_startup(self):
        live = fixture(4)
        with self.assertRaisesRegex(pt.probe.BenchError, "independent evidence"):
            pt.pin_profile(live, 4)
        self.assertEqual(count(live, "move-absolute"), 0)

    def test_p11_terminal_success_does_not_cover_plus_one(self):
        # 2026-12-10_wb21_p11/pt.json, each return had an observed terminal.
        for target in range(1962, 1970):
            with self.subTest(target=target):
                live = ready()
                live.console.offset = 1
                live.console.state[1]["position"] = [0, target - 400]
                with self.assertRaises(pt.probe.BenchError):
                    pt.return_to(live, 1, target, expected_position=target - 400)
                result, = live.snapshots["pt_returns"]
                self.assertTrue(result["terminal"]["ok"])
                self.assertEqual(result["position"], target + 1)
                self.assertEqual(result["stable"], [target + 1] * 2)
                self.assertTrue(result["restored"])
                self.assertEqual([n for n, _ in live.console.calls].count("move-absolute"), 1)

    def test_refresh_does_not_forget_original(self):
        live = ready()
        live.console.calls.clear()
        pt.return_to(live, 1, 2000, expected_position=1000)
        self.assertEqual([args["host_args"][0] for name, args in live.console.calls if name == "motion-profile"],
                         ["inspect", "read", "read", "restore", "read", "forget"])

    def test_exact_restore_and_fresh_return_on_each_member(self):
        for address in pt.DRIVES:
            with self.subTest(address=address):
                live = ready(address, required=True)
                pin = live.snapshots["pt_profiles"][address]
                before = deepcopy(pin)
                for target, reference in [(-50, 1000), (200, -50)]:
                    row = pt.return_to(live, address, target, expected_position=reference)
                    self.assertEqual(row["position"], target)
                    self.assertEqual(row["reference"], [reference] * 2)
                    self.assertEqual(row["stable"], [target] * 2)
                    self.assertEqual(row["qualification"]["receipt"]["address"], address)
                    self.assertEqual(row["final"]["current"], before["words"])
                    self.assertTrue(row["inverse_attempted"] and row["restored"])
                self.assertEqual(count(live, "motion-profile", "restore"), 2)
                self.assertEqual(count(live, "move-absolute"), 2)
                self.assertEqual(count(live, "release"), 2)
                live.console.io(address)[1:5] = [1, 2, 3, 0]
                pt.verify_profile(live, address)
                pt.pin_profile(live, address)
                self.assertEqual(live.snapshots["pt_profiles"][address], before)
                self.assertFalse(live.console.saved or live.profile_unsettled)

    def test_unchanged_words_need_a_read_and_no_inverse(self):
        live = ready()
        row = pt.return_to(live, 1, 5000, rpm=60, expected_position=1000)
        self.assertTrue(row["restored"])
        self.assertFalse(row["inverse_attempted"])
        self.assertEqual(row["final"]["current"], live.snapshots["pt_profiles"][1]["words"])
        self.assertEqual(count(live, "motion-profile", "restore"), 0)

    def test_preflight_validates_the_future_layout_and_exact_route(self):
        for fault in ("missing", "word", "layout", "plan", "speed", "binding", "serial"):
            with self.subTest(fault=fault):
                live = fixture()
                live.console.required = True
                proof = relation(live, 1)
                if fault != "missing":
                    live.facts["1"]["position_relation"] = proof
                if fault == "word":
                    live.console.settings[1]["motion-profile"][0] += 1
                if fault == "layout":
                    proof["input_functions"] = [1, 2, 3, 0]
                if fault == "plan":
                    live.pt_plan["steps"][0]["write"]["kwargs"]["host_args"] = ["0"] * 7
                if fault == "speed":
                    proof["minimum_rpm"] = 301
                if fault == "binding":
                    live.console.binding += 1
                if fault == "serial":
                    live.console.serial += 1
                with self.assertRaises(pt.probe.BenchError):
                    pt.pin_profile(live, 1)
                self.assertFalse(count(live, "move-absolute") or count(live, "motion-profile", "restore"))

    def test_no_return_after_bad_reference_binding_qualification_or_active_peer(self):
        for fault in ("missing", "drift", "far", "binding", "serial", "stale", "active", "peer", "lost-speed",
                      "wrong", "layout", "blocked", "profile", "disabled-peer", "active-input"):
            with self.subTest(fault=fault):
                live = ready(required=fault == "stale")
                console = live.console
                expected = 1000
                if fault == "missing":
                    expected = None
                if fault == "drift":
                    expected += 1
                if fault == "far":
                    expected = -3000
                if fault == "binding":
                    console.binding += 1
                if fault == "serial":
                    console.serial += 1
                if fault == "stale":
                    console.faults["motion-profile-start-speed-relation"] = dict(maximum_age_us=1)
                if fault == "active":
                    console.outputs["mosfet1"]["active"] = True
                if fault == "peer":
                    console.state[4]["running"] = True
                if fault == "disabled-peer":
                    console.state[4]["enabled"] = False
                if fault == "active-input":
                    console.state_faults[1] = dict(raw_inputs=1)
                if fault == "lost-speed":
                    console.required = True
                if fault == "wrong":
                    console.selected = 2
                if fault == "layout":
                    console.io(1)[1] = 1
                if fault == "blocked":
                    live.stop_unconfirmed = True
                if fault == "profile":
                    console.settings[1]["motion-profile"][-1] += 1
                with self.assertRaises(pt.probe.BenchError):
                    pt.return_to(live, 1, 2000, expected_position=expected)
                self.assertEqual(count(live, "move-absolute"), 0)
                self.assertEqual(count(live, "useaddr"), 0)
                self.assertEqual(count(live, "motion-profile", "restore"), 0)

    def test_incomplete_move_or_inverse_never_replays_or_selects(self):
        for address in pt.DRIVES:
            for fault in ("admission", "refusal", "terminal", "uncertain", "release", "stop", "replaced",
                          "start-word", "inverse", "ack", "exception", "final"):
                with self.subTest(address=address, fault=fault):
                    live = ready(address)
                    live.console.fail_at = fault
                    if fault == "stop":
                        live.console.offset = 1
                    with self.assertRaises((pt.probe.BenchError, TimeoutError, KeyboardInterrupt)):
                        pt.return_to(live, address, 2000, expected_position=1000)
                    row, = live.snapshots["pt_returns"]
                    self.assertTrue(live.profile_unsettled)
                    self.assertFalse(row["restored"])
                    self.assertIn("error", row)
                    with self.assertRaises(pt.probe.BenchError):
                        settings.select(live, 2 if address == 1 else 1)
                    with self.assertRaises(pt.probe.BenchError):
                        pt.return_to(live, address, 2000, expected_position=1000)
                    self.assertEqual(count(live, "move-absolute"), 1)
                    self.assertEqual(count(live, "motion-profile", "restore"), int(fault in ("inverse", "ack", "exception", "final")))
                    self.assertEqual(count(live, "useaddr"), 0)
                    self.assertEqual(count(live, "stop"), int(fault in ("admission", "refusal", "terminal", "uncertain",
                                                                         "release", "stop")))

    def test_later_drift_after_exact_first_read_aborts(self):
        for fault in ("drift", "late-drift"):
            with self.subTest(fault=fault):
                live = ready()
                live.console.fail_at = fault
                with self.assertRaises(pt.probe.BenchError):
                    pt.return_to(live, 1, 2000, expected_position=1000)
                row, = live.snapshots["pt_returns"]
                self.assertEqual(row["position"], 2000)
                self.assertEqual(row["after_restore"], [2001, 2001])
                self.assertTrue(row["restored"])
                self.assertEqual(count(live, "move-absolute"), 1)

    def test_confirmed_zero_traffic_refusal_and_known_staging_failure(self):
        for fault in ("known-refusal", "failed"):
            with self.subTest(fault=fault):
                live = ready()
                live.console.fail_at = fault
                with self.assertRaises(pt.probe.BenchError):
                    pt.return_to(live, 1, 2000, expected_position=1000)
                row, = live.snapshots["pt_returns"]
                self.assertEqual(count(live, "motion-profile", "restore"), int(fault == "failed"))
                self.assertEqual(count(live, "move-absolute"), 1)
                self.assertEqual(count(live, "stop"), 1)
                self.assertTrue(row["restored"])
                self.assertIn("return_error", row)
                self.assertFalse(live.console.saved or live.profile_unsettled)

    def test_matching_reads_never_renew_same_generation_expiry(self):
        live = ready(required=True)
        command = "motion-profile-start-speed-relation"
        live.console.faults[command] = dict(maximum_age_us=500_000)
        pt.return_to(live, 1, 5000, rpm=60, expected_position=1000)
        live.console.now_us += 1_000_000
        with self.assertRaisesRegex(pt.probe.BenchError, "expired"):
            pt.return_to(live, 1, 4800, expected_position=5000)
        self.assertEqual(count(live, command), 1)
        self.assertEqual(count(live, "move-absolute"), 1)

    def test_group_selection_only_after_preserving_all_owners(self):
        live = fixture()
        live.facts["4"]["position_relation"] = relation(live, 4)
        live.pt_case["addresses"] = pt.DRIVES
        for address in pt.DRIVES:
            settings.select(live, address)
            pt.pin_profile(live, address)
        pins = deepcopy(live.snapshots["pt_profiles"])
        live.pt_case["started"] = True
        for address in pt.DRIVES:
            live.console.io(address)[1:5] = [12, 14, 15, 16]
            row = pt.return_to(live, address, 7000, expected_position=7000 + address)
            self.assertEqual(row["source_id"], pins[address]["source_id"])
            self.assertEqual(row["final"]["address"], address)
            self.assertEqual(row["final"]["current"], pins[address]["words"])
        self.assertEqual(live.snapshots["pt_profiles"], pins)
        self.assertEqual(count(live, "move-absolute"), 3)
        self.assertEqual(count(live, "motion-profile", "restore"), 3)
        self.assertEqual([args["address"] for name, args in live.console.calls if name == "useaddr"], [2, 4, 1, 2, 4])

    def test_signed_return_through_case_cleanup(self):
        for address in pt.DRIVES:
            with self.subTest(address=address):
                live = signed_case(address)
                result = {}
                with pt.case_scope(live, "W0c", result, [address]):
                    live.console.state[address]["position"] = words(-65000)
                    row = pt.return_to(live, address, 5000, expected_position=-65000, max_displacement=70002)
                    self.assertEqual(row["measured_displacement"], -70000)
                case, = result["cleanup"]
                self.assertTrue(case["restored"])
                self.assertFalse(live.run.hold_selection)
                self.assertEqual(case["profiles"][address]["ending"]["current"], row["final"]["current"])

    def test_interruption_retains_member_and_one_stop_through_case_cleanup(self):
        for address in pt.DRIVES:
            for fault in ("terminal", "inverse"):
                with self.subTest(address=address, fault=fault):
                    live = signed_case(address)
                    result = {}
                    with self.assertRaises((pt.probe.BenchError, KeyboardInterrupt)):
                        with pt.case_scope(live, "W0c", result, [address]):
                            live.console.fail_at = fault
                            live.console.state[address]["position"] = words(-65000)
                            pt.return_to(live, address, 5000, expected_position=-65000, max_displacement=70002)
                    case, = result["cleanup"]
                    self.assertIn("KeyboardInterrupt", case["error"])
                    self.assertIn("cleanup_error", case)
                    self.assertTrue(live.run.hold_selection and live.profile_unsettled)
                    self.assertEqual(live.console.selected, address)
                    self.assertEqual(count(live, "move-absolute"), 1)
                    self.assertEqual(count(live, "motion-profile", "restore"), int(fault == "inverse"))
                    self.assertCountEqual([kw["address"] for name, kw in live.console.calls if name == "stop"], pt.DRIVES)
