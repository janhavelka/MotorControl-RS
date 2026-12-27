"""Wired 20 start cases. Retain the layout, staging and stop evidence until verified."""
import bench_group as group
import bench_input_starts as starts
import bench_motion as motion
import bench_position as position
import bench_probe as probe
import bench_pt as pt
import bench_pt_settings as settings
import bench_pt_stop as stops
import bench_records as records

DRIVES = starts.DRIVES
OWNER = starts.OWNER


def standstill(live, *, after=0, serial=None):
    """Two immediate zero-speed samples at the same raw position on every drive."""
    samples = live.detail["standstill"] = {}
    wiring = live.checked("wiring")
    binding = {"binding": wiring["generation"]}
    if serial:
        binding["serial"] = serial
    for address in DRIVES:
        rows = samples[address] = []

        def capture(row):
            nonlocal after
            sample = starts.stops.sample(row)
            rows.append(dict(sample or {}, operation_id=row.get("operation_id"), binding=row.get("generation"),
                             serial=(row.get("host_serial") or {}).get("generation")))
            operation = settings.checked_id(binding, address, row, selected=False)
            if (operation <= after
                    or not sample or sample.get("address") != address or row.get("target") != address
                    or not probe.drive_reported_stopped(row) or not records._blocks(row)[0].get("enabled")
                    or records._blocks(row)[0].get("released") is not False):
                raise probe.BenchError("drive %d not enabled and stationary" % address)
            after = operation

        probe.observe_stopped(live.console, address=address, timeout_s=live.timeout,
                              stable=True, attempts=2, on_sample=capture)


def check_layout(live, case, address, dest):
    """Pin or verify the source of each layout write on this binding."""
    drive = live.baseline["drives"][str(address)]
    dest[address] = row = dict(binding=case["binding"], reads={})
    for key in ("identity", "io", "driver"):
        read = records.read_group(live.console, address, key, timeout_s=live.timeout)
        reply = read.get("reply") or {}
        operation = settings.checked_id(case, address, reply)
        row["serial"] = case["serial"]
        row["reads"][key] = dict(operation_id=operation, raw=read["raw"])
        if key == "identity":
            expected = drive["live"][key]["raw"]
        else:
            expected = drive["reads"][key]["raw"]
        if read["raw"] != expected:
            raise probe.BenchError("drive %d %s differs from baseline" % (address, key))


def current_group(live, reply):
    # A failed readiness refresh invalidates motion admission. The last declaration
    # still identifies which binding the independent cleanup stop must cover.
    receipts = (live.detail.get("group_declarations") or [{}])[-1]
    serial = (reply.get("host_serial") or {}).get("generation")
    return (serial and set(receipts) == set(DRIVES)
            and all(serial == r["serial_generation"] for r in receipts.values())
            and all(reply.get(key) and reply[key] == receipt[key] for receipt in receipts.values()
                    for key in ("declaration", "binding_generation")))


def current_group_stop(live, reply, policy, after):
    return (stops.stop_confirmed(reply, DRIVES) and reply.get("stop_policy") == policy
            and reply["operation_id"] > after and current_group(live, reply)
            and all(m["operation_id"] > reply["operation_id"] for m in reply["members"]))


def stop_results(trial, grouped):
    """Match the terminal observer to the actual stop. X3 has no serial stop ID."""
    session = trial.get("session") or {}
    members = session.get("members") or []
    if (session.get("phase") != "done" or not trial.get("session_id")
            or session.get("operation_id") != trial["session_id"]
            or [m.get("address") for m in members] != (list(DRIVES) if grouped else [OWNER])):
        return False
    if grouped:
        terminal = trial.get("stop_terminal")
        if not stops.stop_confirmed(terminal, DRIVES) or terminal.get("stop_policy") != trial.get("policy"):
            return False
        ids = {m["address"]: m["operation_id"] for m in terminal["members"]}
    for member in members:
        result = member.get("result") or {}
        if result.get("known") is not True or not pt.observed_run(result, "stopped" if grouped else "attributed"):
            return False
        if grouped:
            operation = ids[member["address"]]
            if (member.get("stop_id") != operation or member.get("stop_result") != "confirmed"
                    or result.get("stop_id") != operation or result.get("stop_requested") is not True
                    or result.get("stopped_after_stop") is not True):
                return False
        else:
            pulse = (trial.get("stop_pulse") or {}).get("on_us")
            seen, completed = result.get("stop_input_us"), result.get("completed_us")
            if (result.get("stop_input_observed") is not True
                    or any(type(t) is not int for t in (pulse, seen, completed))
                    or not 0 < pulse <= seen <= completed):
                return False
    return True


class StartCase:
    """One K1 input or interruption case. Only confirmed changes may be undone."""

    def __init__(self, live, cid):
        self.live = live
        self.state = starts.STATES[starts.CASES[cid]["state"]]
        self.members = DRIVES if self.state["group"] else (OWNER,)
        self.case = live.detail["start_case"] = dict(id=cid, before={}, writes=[], arms=[], verified=False)
        live.pending_write = None

    def select(self, address):
        live, case = self.live, self.case
        if not live.console.synchronized or live.pending_write or live.stop_unconfirmed or case.get("pending"):
            raise probe.BenchError("unresolved start operation, no selection")
        wiring = live.checked("wiring")
        if "selected" in case and (wiring["address"], wiring["generation"]) != (case["selected"], case["binding"]):
            raise probe.BenchError("lost selection or binding during input case")
        wiring, _ = records.use_drive(live.console, address, timeout_s=live.timeout)
        if wiring.get("address") != address or not wiring.get("generation"):
            raise probe.BenchError("wrong input drive")
        case.update(selected=address, binding=wiring["generation"])

    def begin(self):
        live, case = self.live, self.case
        plan = live.run.scenario["restoration_plan"]
        if not plan["admissible"]:
            raise probe.BenchError("no supported restoration plan")
        standstill(live)
        case["idle_before_setup"] = True
        group.pin_setup(live, self.members)
        case["serial"] = live.detail["profiles"][OWNER]["serial"]
        if any(pin["serial"] != case["serial"] for pin in live.detail["profiles"].values()):
            raise probe.BenchError("serial changed during start preflight")
        for address in DRIVES:
            self.select(address)
            check_layout(live, case, address, case["before"])
            expected = starts.expected_io(self.state, address)
            changes = {"io." + terminal: expected[index] for index, terminal in enumerate(probe.IO_FIELDS)}
            changes["drive.position-mode"] = self.state["mode"].get(address, 0)
            for key, candidate in changes.items():
                source = records.baseline_field(live.baseline, address, key)
                if not source:
                    raise probe.BenchError("missing input baseline for drive %d %s" % (address, key))
                if candidate == source["value"]:
                    continue
                steps = [s for s in plan["steps"] if s["drive"] == address and s["key"] == key]
                if len(steps) != 1 or steps[0]["target"] != source["value"]:
                    raise probe.BenchError("missing input inverse on drive %d %s" % (address, key))
                step = steps[0]
                cmd, kwargs, _ = records.write_call(step, source["value"], address)
                if cmd != step["write"]["command"] or kwargs != records._tuples(step["write"]["kwargs"]):
                    raise probe.BenchError("incorrect input inverse on drive %d %s" % (address, key))
        case["started"] = True

    def write(self, address, key, value):
        self.select(address)
        return settings.write_setting(self.live, self.case, address, key, value)

    def reference(self):
        live, case = self.live, self.case
        self.select(OWNER)
        pin = live.detail["profiles"][OWNER]
        case["pending"] = "selected profile reference"
        relation = group.evidence(live, OWNER)
        if relation:
            proof = case.setdefault("position_relation", dict(evidence=relation, checks=[]))
            live.snapshots["position_relation"] = proof
            profile = position.qualify(live, OWNER, proof, expected_binding=dict(
                binding_generation=case["binding"], serial_generation=case["serial"]))
        else:
            profile, _, case["reference"] = position.checked_profile(
                live, OWNER, input_functions=starts.expected_io(self.state, OWNER)[1:5])
            if profile.get("start_speed_relation_required") is not False:
                position._refuse(OWNER, "relation revoked before start")
        if (profile["original"] != pin["words"] or profile["current"] != pin["words"]
                or profile["serial_generation"] != pin["serial"] or profile["binding_generation"] != case["binding"]):
            raise probe.BenchError("selected start profile or binding changed")
        case["pending"] = None
        pin["selected_id"] = profile["id"]
        pin["selected_binding"] = case["binding"]
        return profile

    def staged(self, session, armed, trial):
        """The arm result must identify every checked, acknowledged five-word stage."""
        live, case = self.live, self.case
        members = armed.get("members") or []
        case["arms"].append(dict(id=session, members=members))
        if armed.get("operation_id") != session or [m["address"] for m in members] != list(self.members):
            raise probe.BenchError("wrong arm or members")
        for member in members:
            address = member["address"]
            pin = live.detail["profiles"][address]
            words = [pin["words"][0], *member["staged_words"]]
            reference = trial["reference"]
            baseline = reference["positions"][address] if self.state["group"] else reference["position"]
            if type(baseline) is not int or member.get("baseline_position") != baseline:
                raise probe.BenchError("changed stage baseline on %d" % address)
            relative = trial["form"] == "relative"
            target = trial["value"] + (baseline if trial["form"] == "absolute-by" else 0)
            expected = [*pin["words"][:3], starts.FINITE_RPM, target >> 16 & 65535, target & 65535]
            if (not -0x0fffffff <= target <= 0x0fffffff or words != expected
                    or member.get("expected_endpoint") != (0 if relative else target)
                    or member.get("expected_displacement") != (target if relative else 0)):
                raise probe.BenchError("armed words differ from request on %d" % address)
            # Group staging shares the session ID. A selected stage immediately precedes it.
            stage_id = session if self.state["group"] else session - 1
            if (member.get("stage_execution") != "acknowledged" or not member.get("staged")
                    or not stage_id or member.get("stage_operation_id") != stage_id or not position._words(words)
                    or member.get("position_mode") != self.state["mode"][address]):
                raise probe.BenchError("unverified arm stage on %d" % address)
            pin["staged"] = words
        case["pending"] = None
        if self.state["group"]:
            group.check(live)
        live.detail.pop("last_trial", None)

    def check_completion(self, trial):
        """Compare the terminal expectation with the checked stage before grading travel."""
        arm = self.case["arms"][-1]
        session = trial.get("session") or {}
        results = arm["results"] = session.get("members") or []
        if (session.get("phase") != "done" or session.get("operation_id") != arm["id"]
                or [row["address"] for row in results] != list(self.members)):
            raise probe.BenchError("incomplete or different input session")
        for staged, row in zip(arm["members"], results):
            change = (staged["expected_displacement"] if trial["form"] == "relative"
                      else staged["expected_endpoint"] - staged["baseline_position"])
            result = row.get("result") or {}
            if (row.get("stage_operation_id") != staged["stage_operation_id"]
                    or row.get("staged_words") != staged["staged_words"]
                    or result.get("completion") != "finite_stopped" or result.get("position_known") is not True
                    or result.get("expected_known") is not True or result.get("expected_change") != change):
                raise probe.BenchError("unconfirmed input endpoint on drive %d" % row["address"])

    def check_policy_stop(self, trial):
        """Short travel is inconclusive. The arm observer must name each actual unicast."""
        reply = trial["stop_terminal"]
        self.case["arms"][-1]["results"] = trial["session"]["members"]
        if not current_group_stop(self.live, reply, trial["policy"], trial["session_id"]) or not stop_results(trial, True):
            self.live.stop_unconfirmed = True
            raise probe.BenchError("group terminal differs from the armed members' stop IDs")

    def stop(self):
        """Record attempts before dispatch. A policy stop already covers its members."""
        live = self.live
        trial = live.detail.setdefault("last_trial", {})
        if trial.get("stop_attempted"):
            if live.stop_unconfirmed:
                raise probe.BenchError("prior stop unconfirmed, no replay")
            return trial["stop"]
        interrupt = self.case.get("interrupt") or {}
        after = self.case["arms"][-1]["id"] if self.case["arms"] else interrupt.get("original_id", 0)
        if self.state["group"] and live.group:
            reply = group.fast_stop(live)
            if not current_group_stop(live, reply, "fast", after):
                live.stop_unconfirmed = True
                raise probe.BenchError("unconfirmed group cleanup stop")
            return reply
        trial.update(stop_attempted=True, address=OWNER)
        live.stop_unconfirmed = True
        reply = trial["stop"] = live.call("stop", stop_policy="fast", address=OWNER)
        if (not stops.stop_confirmed(reply, [OWNER]) or reply.get("stop_policy") != "fast"
                or reply.get("target") != OWNER or settings.checked_id(self.case, OWNER, reply) <= after):
            raise probe.BenchError("unconfirmed drive 4 stop")
        live.stop_unconfirmed = False
        return reply

    def restore_selected(self, pin):
        """Restore through the still-open owner session and check the independent FC03."""
        live = self.live
        inputs = starts.expected_io(self.state, OWNER)[1:5]
        before, binding, pin["before_restore"] = position.checked_profile(live, OWNER, input_functions=inputs)
        if (binding["binding_generation"] != pin["selected_binding"] or binding["serial_generation"] != pin["serial"]
                or before["original"] != pin["words"] or before["current"] != pin.get("staged", pin["words"])):
            raise probe.BenchError("drive 4 source, staging or binding changed")
        if before["current"] != pin["words"]:
            pin["attempted"] = True
            result = motion.restore_profile(live.console, timeout_s=live.timeout,
                                            on_command=lambda _, args, r: pin.update(inverse=r))
            after = position._binding(OWNER, result)
            if (not motion.profile_inverse_confirmed(result, OWNER, binding)
                    or after != dict(binding, configuration_generation=binding["configuration_generation"] + 1)):
                raise probe.BenchError("unconfirmed drive 4 inverse")
            final, check, pin["final"] = position.checked_profile(live, OWNER, input_functions=inputs)
            if (check != after or final["id"] == result["id"] or final["original"] != pin["words"]
                    or final["current"] != pin["words"] or pin["final"]["started_us"] < result["delivered_us"]):
                raise probe.BenchError("drive 4 profile verification failed")
        pin["verified"] = True
        group.profile_fields(live, OWNER, pin)
        position._release(live, OWNER)

    def cleanup(self):
        live, case = self.live, self.case
        live.run.hold_selection = True
        try:
            if not live.console.synchronized:
                raise probe.BenchError("console framing lost during start")
            if case.get("idle_before_setup") and not case.get("started"):
                live.detail["cleanup_started"] = True
                return
            after = 0
            if case.get("arms") or case.get("pending") in ("arm-position", "arm-trigger") or case.get("interrupt"):
                stop = self.stop()
                after = max(row["operation_id"] for row in stop.get("members", [stop]))
            if live.pending_write or case.get("pending") or live.stop_unconfirmed or not case.get("started"):
                raise probe.BenchError("unresolved start or setting, no replay or selection")
            standstill(live, after=after, serial=case["serial"])
            if live.group:
                live.checked("group-clear")
                live.group = False
            live.detail["cleanup_started"] = True
            pins = live.detail["profiles"]
            if self.state["group"]:
                for address in DRIVES:
                    self.select(address)
                    group.restore_original(live, address, verify_only="staged" not in pins[address])
            elif pins[OWNER].get("selected_id"):
                self.restore_selected(pins[OWNER])
            elif case["arms"]:
                raise probe.BenchError("no selected profile source")
            starts.enter_state(live, "BASE")
            case["after"] = {}
            for address in DRIVES:
                self.select(address)
                check_layout(live, case, address, case["after"])
            case["verified"] = True
            live.run.hold_selection = False
            live.snapshots.pop("original_profiles", None)
        finally:
            live.start_guard = None
            if live.console.synchronized:
                off = records.outputs_off(live.console, timeout_s=live.timeout)
                case["outputs_off"] = off["off"] and off["outputs_off"]
                if not case["outputs_off"]:
                    raise probe.BenchError("bench outputs not confirmed off")
