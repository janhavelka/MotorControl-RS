"""Position evidence for one declaration on the wired ESS bench.

The host retains the independent source per address. The controller checks
the current binding and owns the time of each explicit installation.
"""
import argparse
from functools import partial

import bench_motion as motion
import bench_position as position
import bench_probe as probe
import bench_records as records


DRIVES = tuple(records.FIXTURE["input_drives"])
FIELDS = ("address", "declaration", "binding_generation", "configuration_generation", "serial_generation")


def relations(path):
    """The same independent records as selected positioning, keyed once per member."""
    try:
        rows = records._load_json(path)
    except (ValueError, OSError, probe.BenchError) as error:
        raise argparse.ArgumentTypeError(str(error)) from error
    if not isinstance(rows, list) or not 1 <= len(rows) <= len(DRIVES):
        raise argparse.ArgumentTypeError("expected a list of one to three member records")
    out = {}
    for row in rows:
        address = row.get("address") if isinstance(row, dict) else None
        if type(address) is not int or address not in DRIVES or address in out:
            raise argparse.ArgumentTypeError("supply each fixture address at most once")
        out[address] = row
    return out


def plan_relations(args, baseline, facts, functions=None):
    """Reject an incompatible source before opening the port or changing an input."""
    for address, relation in (getattr(args, "group_relations", None) or {}).items():
        reads = baseline["drives"][str(address)]["reads"]
        inputs = functions if functions is not None else reads["io"]["raw"][1:5]
        if not position.matches(relation, address, reads["motion-profile"]["raw"][0], reads["config"]["raw"], inputs):
            position._refuse(address, "source differs from the planned drive, word, configuration or inputs")
        if relation["minimum_rpm"] > 60:
            position._refuse(address, "start_speed_above_request: trials use 60 rpm")
        facts[str(address)]["group_relation"] = relation


def evidence(live, address):
    return live.run.scenario["facts"][str(address)].get("group_relation")


def _validate(live, address, row, expected, functions):
    drive = live.baseline["drives"][str(address)]
    words = drive["reads"]["motion-profile"]["raw"]
    identity = drive["live"]["identity"]["raw"]
    inputs = drive["reads"]["io"]["raw"][1:5] if functions is None else functions
    if (row.get("bus_traffic") is not False or type(row.get("target")) is not int or row["target"] != address
            or any(row.get(k) is not True for k in ("current", "identity_known", "config_known", "profile_known",
                                                    "profile_fresh"))
            or any(type(row.get(k)) is not int or row[k] <= 0 for k in FIELDS)
            or any(row.get(k) != v for k, v in expected.items())):
        position._refuse(address, "missing or changed member, declaration or binding")
    if (not records._same_raw_words(identity, {key: row.get(key) for key in identity})
            or not records._same_raw_words(drive["reads"]["config"]["raw"], row.get("config"))
            or row.get("input_functions") != inputs or any(type(v) is not int for v in row["input_functions"])
            or not position._words(row.get("profile_words")) or row["profile_words"] != words
            or row.get("raw_word") != words[0]):
        position._refuse(address, "identity, configuration, layout or profile differs")
    if (type(row.get("start_speed_relation_required")) is not bool
            or type(row.get("start_speed_relation_valid")) is not bool
            or any(type(row.get(k)) is not int or row[k] < 0 for k in
                   ("profile_observed_us", "now_us", "qualified_us", "maximum_age_us", "minimum_rpm"))):
        position._refuse(address, "missing relation or clock fields")
    position._check_age(dict(row, qualified_us=row["profile_observed_us"]), row["now_us"])


def _local(live, address, install=None):
    command = "group-start-speed-install" if install else "group-start-speed-inspect"
    row = live.call(command, host_args=install or (str(address),))
    if row.get("ok") is not True:
        position._refuse(address, row.get("reason") or row.get("result") or "local check failed")
    return row


def qualify(live, joined, addresses=DRIVES, functions=None, *, preflight=False):
    """Check all members before installation. Only the motion declaration can retain receipts."""
    live.snapshots.pop("member_relations", None)
    if [m["address"] for m in joined["members"]] != list(addresses):
        raise probe.BenchError("group-set returned different or reordered members")
    receipts = {}
    for address in addresses:
        row = _local(live, address)
        expected = dict(address=address, declaration=joined["declaration"], binding_generation=joined["binding_generation"])
        pin = live.detail.get("profiles", {}).get(address)
        if pin:
            expected["serial_generation"] = pin["serial"]
        _validate(live, address, row, expected, functions)
        relation = evidence(live, address)
        if not relation:
            if (records.needs_activation(address, row["raw_word"]) or row["start_speed_relation_required"]
                    or row["start_speed_relation_valid"]):
                position._refuse(address, "independent evidence required before setup")
            if row["raw_word"] > 60:
                position._refuse(address, "start_speed_above_request")
        elif (not position.matches(relation, address, row["raw_word"], row["config"], row["input_functions"])
              or relation["minimum_rpm"] > 60):
            position._refuse(address, "independent evidence missing, mismatched or above 60 rpm")
        receipts[address] = row
    if preflight:
        return
    for address, row in receipts.items():
        relation = evidence(live, address)
        if not relation:
            continue
        expected = {key: row[key] for key in FIELDS}
        expected.update(raw_word=relation["raw_word"], minimum_rpm=relation["minimum_rpm"])
        tokens = tuple(str(expected[k]) for k in (*FIELDS, "raw_word", "minimum_rpm"))
        receipt = _local(live, address, tokens)
        _validate(live, address, receipt, expected, functions)
        if (not receipt["start_speed_relation_required"] or not receipt["start_speed_relation_valid"]
                or receipt["qualified_us"] < row["now_us"]
                or receipt["maximum_age_us"] != row["maximum_age_us"]):
            position._refuse(address, "invalid install receipt")
        position._check_age(receipt, receipt["now_us"])
        receipts[address] = receipt
    live.snapshots["member_relations"] = receipts
    live.detail.setdefault("group_declarations", []).append(receipts)


def check(live, addresses=DRIVES):
    """No reinstall on a return, failed refresh or expired witness."""
    receipts = live.snapshots.pop("member_relations", {})
    if list(receipts) != list(addresses):
        raise probe.BenchError("current group declaration has no matching member checks")
    for address, receipt in receipts.items():
        row = _local(live, address)
        expected = {k: receipt[k] for k in (*FIELDS, "minimum_rpm", "qualified_us", "maximum_age_us", "profile_observed_us",
                                            "start_speed_relation_required", "start_speed_relation_valid")}
        _validate(live, address, row, expected, receipt["input_functions"])
        if row["now_us"] < receipt["now_us"]:
            position._refuse(address, "controller clock moved backwards")
        if receipt["start_speed_relation_valid"]:
            position._check_age(receipt, row["now_us"])
    live.snapshots["member_relations"] = receipts


def stale_members(reply: dict) -> list:
    """Members whose own read succeeded but whose state the application did not keep as current."""
    return [m["address"] for m in reply.get("members", [])
            if m.get("read_state") == "succeeded" and m.get("status") == "OK" and not m.get("state_known")]


def same_declaration(reply, receipt):
    return (reply.get("declaration") == receipt["declaration"]
            and reply.get("binding_generation") == receipt["binding_generation"]
            and (reply.get("host_serial") or {}).get("generation") == receipt["serial_generation"])


def group_state(live, drives=DRIVES, *, after=0):
    """Require checked positions for exactly the declared members."""
    reply = live.call("group-read-state", timeout_s=max(live.timeout, 10))
    members = reply.get("members") or []
    receipts = live.snapshots.get("member_relations", {})
    after = max(after, live.snapshots.get("last_group_read_id", 0))
    ids = [after, reply.get("operation_id", 0)] + [m.get("operation_id", 0) for m in members]
    if not reply.get("ok") and stale_members(reply):
        live.detail.setdefault("stale_reads", []).append({"after": live.detail.get("last_label"), "members": stale_members(reply),
                                                          "reply": reply})
    if (reply.get("ok") is not True or [m["address"] for m in members] != list(drives)
            or any(type(n) is not int for n in ids) or any(left >= right for left, right in zip(ids, ids[1:]))
            or any(not same_declaration(reply, r) for r in receipts.values())
            or any(m.get("read_state") != "succeeded" or m.get("status") != "OK"
                   or m.get("state_known") is not True or m.get("position_known") is not True for m in members)):
        live.snapshots.pop("member_relations", None)
        live.detail["failed_group_state"] = reply
        raise probe.BenchError("group-read-state lacks checked positions for %s: %s" % (list(drives), [
            (m["address"], m.get("read_state"), m.get("state_known"), m.get("position_known")) for m in members]))
    live.snapshots["last_group_read_id"] = ids[-1]
    return reply, {m["address"]: signed_position(m["raw_position"]) for m in members}


def signed_position(raw: int) -> int:
    """The raw 32-bit feedback word as the signed position the reference and
    origin take (a caller fact). Unsigned, drive 2 at -225624 gave an origin
    of 4294741672 and every absolute plan was refused invalid (16 December)."""
    return raw - (1 << 32) if raw & 0x80000000 else raw


def _refused_before_tx(reply):
    return (reply.get("ok") is False and reply.get("result") in probe.ADMISSION_FAILURES
            and reply.get("execution") in (None, "not_transmitted") and not records._uncertain(reply))


def _unsent_stops(reply):
    """A group stop consists of unicast stops. Never repeat an unconfirmed one."""
    if not isinstance(reply, dict):
        return []
    if _refused_before_tx(reply) and "members" not in reply:
        return list(DRIVES)
    members = reply.get("members") or []
    if not members or len(members) != reply.get("count"):
        return []
    # Missing, duplicate or uncertain outcomes cannot authorize a second TX.
    unsent = []
    for address in DRIVES:
        rows = [m for m in members if m.get("address") == address]
        if len(rows) == 1 and rows[0].get("execution") == "not_transmitted" and rows[0].get("uncertain") is False:
            unsent.append(address)
    return unsent


def _policy_stops(trial):
    """The group's on-failure policy may have issued its own stop."""
    return {m["address"] for m in (trial.get("terminal") or {}).get("members") or []
            if m.get("stop_operation_id") and m.get("stop_execution") != "not_transmitted"}


def prepared_stops(live, *, addressed=None):
    """Attempt each prepared stop once, even if a second cleanup handler runs."""
    if live.detail.get("cleanup_started"):
        return
    live.detail["cleanup_started"] = True
    trial = live.detail.setdefault("last_trial", {})
    if addressed is None:
        addressed = live.call
    trial["prepared_stops_attempted"] = True
    sent = _policy_stops(trial)
    if trial.get("stop_attempted") and "address" not in trial:
        addresses = _unsent_stops(trial.get("stop"))
    elif trial.get("stop_attempted") or sent:
        addresses = [a for a in DRIVES if a != trial.get("address") or trial.get("stop_refused")]
    else:
        try:
            trial["prepared_group_stop"] = live.call("group-stop", host_args=("fast",))
            addresses = _unsent_stops(trial["prepared_group_stop"])
        except Exception as error:  # noqa: BLE001 - any member may have received the stop.
            live.detail.setdefault("prepared_stop_errors", []).append("group-stop: %s" % error)
            return
    for address in addresses:
        if address in sent:
            continue
        if not live.console.synchronized:
            break
        attempts = trial.setdefault("addressed_stops", {})
        attempts[address] = None
        try:
            if address == trial.get("address") and trial.get("stop_refused"):
                live.call("read-state", address=address)
                attempts[address] = addressed("stop", stop_policy="fast", address=address)
                continue
            reply = attempts[address] = addressed("stop", stop_policy="fast", address=address)
            # A pre-TX refusal on older images can need a binding read (WB20 b4).
            if reply.get("result") == "unavailable" and _refused_before_tx(reply):
                live.call("read-state", address=address)
                attempts[address] = addressed("stop", stop_policy="fast", address=address)
        except (Exception, KeyboardInterrupt) as error:  # Preserve first attempts on the other drives.
            live.detail.setdefault("prepared_stop_errors", []).append("stop %d: %r" % (address, error))


def begin_stop(live):
    """Latch transmission before dispatch so a missing terminal cannot cause a second stop."""
    if live.stop_unconfirmed:
        raise probe.BenchError("group stop unconfirmed, no replay")
    live.stop_unconfirmed = True
    trial = live.detail["last_trial"] = {"stop_attempted": True}
    live.snapshots.setdefault("group_stops", []).append(trial)


def stop_terminal_problems(stop_terminal: dict) -> list:
    problems = []
    members = (stop_terminal or {}).get("members") or []
    if not stop_terminal or stop_terminal.get("ok") is not True or len(members) != len(DRIVES):
        problems.append("group stop %s" % ((stop_terminal or {}).get("state") or (stop_terminal or {}).get("result")))
    for a in DRIVES:
        outcomes = [(m.get("execution"), m.get("outcome"), m.get("completion"), m.get("uncertain") is False)
                    for m in members if m.get("address") == a]
        if outcomes != [("acknowledged", "observed", "observed", True)]:
            problems.append("drive %d stop %s" % (a, outcomes))
    return problems


def end_stop(live, reply):
    live.detail["last_trial"]["stop"] = reply
    problems = stop_terminal_problems(reply)
    if problems:
        # Leave the trial latched. Dispatch only stops proven unsent by the
        # member results, under the separate, one-shot cleanup guard.
        prepared_stops(live, addressed=partial(live.console.command, timeout_s=live.timeout))
        raise probe.BenchError("group stop unconfirmed, no replay: " + ", ".join(problems))
    live.stop_unconfirmed = False


def fast_stop(live):
    begin_stop(live)
    reply = live.call("group-stop", host_args=("fast",), timeout_s=max(live.timeout, 10))
    end_stop(live, reply)
    return reply


def addressed_stops(live, addresses, replies, detail):
    """Keep each stop reply and continue with other drives while synchronized."""
    observed = {}
    for address in addresses:
        if not live.console.synchronized:
            break
        observed[address] = False
        replies[address] = None
        try:
            reply = live.console.command("stop", stop_policy="fast", address=address, timeout_s=live.timeout)
            replies[address] = reply
            observed[address] = probe.stop_observed(reply)
        except (Exception, KeyboardInterrupt) as error:  # Never repeat this address.
            detail.setdefault("prepared_stop_errors", []).append("stop %d: %r" % (address, error))
    return observed


def cleanup_stops(live):
    if live.detail.get("cleanup_started") or live.stop_unconfirmed:
        raise probe.BenchError("prior stop on an aborted plan, no replay or restoration writes")
    live.detail["cleanup_started"] = True
    replies = live.snapshots["cleanup_stops"] = {}
    observed = live.detail["cleanup_stops"] = addressed_stops(live, DRIVES, replies, live.detail)
    failed = [a for a in DRIVES if not observed.get(a)]
    if failed:
        raise probe.BenchError("unconfirmed cleanup stop on %s, no replay or restoration writes" % failed)


def checked_profile(live, address, *, binding=None, serial=None):
    """Read all six words on the selected, stationary drive without dropping the snapshot."""
    wiring = live.checked("wiring")
    if wiring["address"] != address or (binding is not None and wiring["generation"] != binding):
        raise probe.BenchError("selected drive or binding changed before profile check")
    live.checked("read-config", address=address)
    state = probe.observe_stopped(live.console, address=address, timeout_s=live.timeout, stable=True)
    flags = records._blocks(state)[0]
    if state["address"] != address or flags.get("enabled") is not True or flags.get("released") is not False:
        raise probe.BenchError("drive %d not confirmed enabled and idle" % address)
    profile = motion.profile_snapshot(live.console, "read", timeout_s=live.timeout)
    facts = position._binding(address, profile)
    if (facts["binding_generation"] != wiring["generation"]
            or serial is not None and facts["serial_generation"] != serial):
        raise probe.BenchError("drive %d profile binding or serial generation changed" % address)
    return profile, wiring["generation"]


def require_closed_profile(live):
    inspected = live.checked("motion-profile", host_args=("inspect",))
    if inspected["saved"] or inspected["pending"] or inspected["restore_unsettled"]:
        raise probe.BenchError("a prior profile session is still open")


def pin_original(live, address, *, before_layout=False):
    """Check the restoration route and the actual profile before any move on this member."""
    plan = live.run.scenario["restoration_plan"]
    steps = [s for s in plan["steps"] if s["drive"] == address and records.stage_step(s)]
    expected = live.baseline["drives"][str(address)]["reads"]["motion-profile"]["raw"]
    if (not plan["admissible"] or len(steps) != 1 or len(expected) != 6
            or list(map(int, steps[0]["write"]["kwargs"]["host_args"])) != [*expected[1:], 0, address]):
        raise probe.BenchError("drive %d has no exact baseline restore plan" % address)
    require_closed_profile(live)
    records.use_drive(live.console, address, timeout_s=live.timeout)
    if before_layout:
        p, facts, _ = position.checked_profile(live, address)
        binding = facts["binding_generation"]
    else:
        p, binding = checked_profile(live, address)
    if p["original"] != expected or p["current"] != expected:
        raise probe.BenchError("drive %d original profile differs from baseline" % address)
    pin = {"address": address, "binding": binding, "serial": p["serial_generation"], "source_id": p["id"],
           "required": p.get("start_speed_relation_required"),
           "words": list(p["current"]), "read_us": p["closure_earliest_us"], "verified": False}
    live.detail.setdefault("profiles", {})[address] = pin
    live.checked("motion-profile", host_args=("forget",))
    return pin


def pin_setup(live, addresses):
    """Keep the original host reads through an input layout transition."""
    if not addresses:
        raise probe.BenchError("missing profile inverse before layout changes")
    for address in addresses:
        pin = pin_original(live, address, before_layout=True)
        if (pin["required"] is not False or records.needs_activation(address, pin["words"][0])) and not evidence(live, address):
            position._refuse(address, "independent evidence required before layout changes")
    live.snapshots["original_profiles"] = live.detail["profiles"]


def profile_fields(live, address, pin):
    """A new source supersedes any earlier restoration of these fields."""
    for entry in live.run.scenario["write_list"]:
        if entry["drive"] == address and entry["key"].startswith("profile."):
            field = dict(entry, read="motion-profile")
            value = records.field_value(field, pin["words"])
            verified = pin["verified"]
            live.run.field(field, baseline=value, ending=value if verified else None, restored=verified,
                           uncertain=not verified, restoration=pin, reason=None if verified else "profile not verified")


def restore_original(live, address, *, selected=False, verify_only=False):
    """One same-drive baseline stage, if needed, then a separate six-word verification."""
    pin = live.detail["profiles"][address]
    if pin.get("attempted"):
        raise probe.BenchError("profile cleanup already attempted on drive %d" % address)
    pin["attempted"] = True
    if not selected:
        require_closed_profile(live)
        records.use_drive(live.console, address, timeout_s=live.timeout)
    p, binding = checked_profile(live, address, binding=pin["binding"] if selected else None, serial=pin["serial"])
    before = pin["before_restore"] = p["current"]
    expected = pin["words"]
    if (before[0] != expected[0] or p["original"] != before or (selected and before != pin["selected"])
            or verify_only and before != expected
            or "staged" in pin and before != pin["staged"]):
        raise probe.BenchError("drive %d profile changed before baseline restoration" % address)
    step, = [s for s in live.run.scenario["restoration_plan"]["steps"]
             if s["drive"] == address and records.stage_step(s)]
    if before != expected:
        def check(prerequisites):
            profile = prerequisites["profile"]
            wiring = live.checked("wiring")
            if (wiring["address"] != address or wiring["generation"] != binding or profile["address"] != address
                    or profile["serial_generation"] != pin["serial"] or profile["current"] != before
                    or profile["original"] != before or profile["restore_unsettled"] or profile["write_execution_unknown"]):
                raise probe.BenchError("drive %d snapshot changed before baseline write" % address)

        result = records.apply_write(live.console, step, timeout_s=live.timeout, check=check)
        reply = result["reply"]
        pin["stage"] = result["result"]
        if (result["uncertain"] or not result["written"] or reply.get("address") != address
                or reply.get("serial_generation") != pin["serial"] or reply.get("target_generation") != binding
                or reply.get("before") != before or reply.get("readback") != expected[1:]):
            raise probe.BenchError("drive %d stage unconfirmed, no replay or reselection" % address)
        p, _ = checked_profile(live, address, binding=binding, serial=pin["serial"])
    pin["readback"] = p["current"]
    if p["current"] != expected:
        raise probe.BenchError("drive %d original profile not restored" % address)
    pin["verified"] = True
    profile_fields(live, address, pin)
    live.checked("motion-profile", host_args=("forget",))
    return pin
