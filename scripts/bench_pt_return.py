"""PT serial returns. Keep the host original across layouts and the owner snapshot across each move."""
from copy import deepcopy

import bench_group as group
import bench_motion as motion
import bench_position as position
import bench_probe as probe
import bench_pt_settings as settings
import bench_pt_stop as stops
import bench_records as records
import bench_stop_inputs as feedback


def _check_profile(live, address, pin, profile, expected):
    case = live.pt_case
    binding = position._binding(address, profile)
    if (case["selected"] != address or binding["binding_generation"] != case["binding"]
            or binding["serial_generation"] != case["serial"] or case["serial"] != pin["serial_generation"]
            or pin["address"] != address or profile["original"] != pin["words"] or profile["current"] != expected):
        raise probe.BenchError("drive %d PT profile, source or binding changed" % address)
    return binding


def pin_profile(live, address, inputs, returning, max_rpm):
    """Prove the six baseline words and the intended return route before any change."""
    settings.require_known(live)
    reads = live.baseline["drives"][str(address)]["reads"]
    expected = reads["motion-profile"]["raw"]
    plan = live.pt_plan
    steps = [s for s in plan["steps"] if s["drive"] == address and records.stage_step(s)]
    if returning and (not plan["admissible"] or len(steps) != 1 or reads["config"]["raw"]["word_order"] != 0
                      or list(map(int, steps[0]["write"]["kwargs"]["host_args"])) != [*expected[1:], 0, address]):
        raise probe.BenchError("drive %d has no exact PT profile inverse" % address)
    live.profile_unsettled = True
    group.require_closed_profile(live)
    profile, binding, check = position.checked_profile(live, address)
    if profile["original"] != expected or profile["current"] != expected:
        raise probe.BenchError("drive %d PT profile differs from baseline" % address)
    pins = live.snapshots.setdefault("pt_profiles", {})
    pin = pins.setdefault(address, dict(binding, source_id=profile["id"], words=list(expected), source=check))
    _check_profile(live, address, pin, profile, expected)
    # The firmware's saved session requires identical raw configuration.
    # The unchanged source above survives X0..X3 changes and deliberate selection.
    position._release(live, address)
    live.profile_unsettled = False
    facts = live.facts[str(address)]
    relation = facts.get("position_relation")
    required = profile.get("start_speed_relation_required") is not False or facts.get("position_relation_required")
    if returning:
        if relation is None:
            if required or expected[0] > max_rpm:
                position._refuse(address, "independent evidence required before PT setup")
        elif (not position.matches(relation, address, expected[0], reads["config"]["raw"], inputs)
              or relation["minimum_rpm"] > max_rpm):
            position._refuse(address, "PT evidence does not cover return configuration, layout or speed")
    live.pt_case.setdefault("profiles", {})[address] = dict(
        source_id=pin["source_id"], before=check, inputs=list(inputs), returning=returning,
        required=bool(required), relation=deepcopy(relation), max_rpm=max_rpm)
    return pin


def verify_profile(live, address):
    """Close the case on a separate selected baseline read, including the unwritable start word."""
    settings.require_known(live)
    pin = live.snapshots["pt_profiles"][address]
    live.profile_unsettled = True
    group.require_closed_profile(live)
    profile, _, check = position.checked_profile(live, address)
    live.pt_case["profiles"][address]["ending"] = check
    _check_profile(live, address, pin, profile, pin["words"])
    position._release(live, address)
    live.profile_unsettled = False
    return check


def _positions(live, address, reads):
    positions = []
    for read in reads:
        settings.checked_id(live.pt_case, address, read)
        value = feedback.position(feedback.sample(read) or {})
        if value is None or not probe.drive_reported_stopped(read):
            raise probe.BenchError("missing stationary PT position on drive %d" % address)
        positions.append(value)
    return positions


def _motion_ready(live, address, pin, route, row):
    """Read against the actual return layout. Retain the checked owner original until closure."""
    case = live.pt_case
    wiring = live.checked("wiring")
    if (wiring.get("target") != case["selected"] or wiring.get("address") != case["selected"]
            or wiring.get("generation") != case["binding"]):
        live.profile_unsettled = True
        raise probe.BenchError("lost PT selection before serial return")
    settings.select(live, address)
    stops.verify_stopped(live, records.FIXTURE["input_drives"], idle_inputs=True)
    live.profile_unsettled = True
    group.require_closed_profile(live)
    relation = route["relation"]
    if relation is None:
        profile, _, check = position.checked_profile(live, address, input_functions=route["inputs"])
        if (route["required"] or profile.get("start_speed_relation_required") is not False
                or profile["current"][0] > row["rpm"]):
            position._refuse(address, "independent PT return evidence required")
    else:
        if relation["minimum_rpm"] > row["rpm"]:
            position._refuse(address, "PT return below qualified speed")
        proof = live.snapshots["position_relation"] = row["qualification"] = dict(evidence=relation, checks=[])
        # A checked inverse or reselection invalidates the old install. Matching
        # reads on an unchanged generation must keep its original deadline.
        prior = route.get("receipt")
        if (prior and prior["binding_generation"] == case["binding"]
                and prior["configuration_generation"] == live.checked("wiring")["configuration_generation"]):
            proof["receipt"] = prior
        profile = position.qualify(live, address, proof, expected_binding=dict(
            address=address, binding_generation=case["binding"], serial_generation=pin["serial_generation"]))
        route["receipt"] = proof["receipt"]
        check = proof["checks"][-1]
    binding = _check_profile(live, address, pin, profile, pin["words"])
    row["preflight"] = check
    for terminal, function in zip(records.TERMINALS, route["inputs"]):
        live.checked("io-qualification-install", host_args=(str(address), terminal, str(function), "0",
                                                          "finite-move", "unknown", "triggers-inhibited"))
    io = live.checked("io", driver_args=("read",), address=address)
    config = live.checked("read-config", address=address)
    reads = stops.verify_stopped(live, [address], idle_inputs=True)[address]
    if relation:
        position.check_pre_start(live, address, io, config, reads[-1])
    else:
        expected = dict(config=live.baseline["drives"][str(address)]["reads"]["config"]["raw"],
                        input_functions=route["inputs"])
        position._check_reads(binding, expected, config, io, [io, config, *reads])
    row["reference"] = _positions(live, address, reads)
    view = live.view()
    now = view["now_us"]
    outputs = records._bench_view(view)["outputs"]
    if (row["reference"] != [row["expected_position"]] * 2 or view.get("ready") is not True
            or any(outputs.get(name, {}).get("active") is not False for name in probe.BENCH_OUTPUTS)
            or not check["now_us"] <= io["started_us"] <= reads[-1]["serviced_us"] <= now
            or now - check["started_us"] > records.MAX_AGE_MS * 1000):
        raise probe.BenchError("PT reference drift, active fixture or stale return evidence")
    if relation:
        position._check_age(proof["receipt"], now)
    return binding


def _close_unchanged(live, address, pin, route, row):
    """Release only after confirming the unchanged source following a pre-start refusal."""
    profile, _, row["final"] = position.checked_profile(live, address, input_functions=route["inputs"])
    _check_profile(live, address, pin, profile, pin["words"])
    position._release(live, address)
    live.profile_unsettled = False
    row["restored"] = True


def _restore(live, address, pin, route, row, binding):
    """Keep the original owner session. An unknown write or unexpected word never triggers an inverse."""
    original = pin["words"]
    profile, _, row["before_restore"] = position.checked_profile(live, address, input_functions=route["inputs"])
    if _check_profile(live, address, pin, profile, row["staged"]) != binding:
        raise probe.BenchError("PT binding changed after serial return")
    if profile["current"] != original:
        row["inverse_attempted"] = True
        reply = motion.restore_profile(live.console, timeout_s=live.timeout,
                                       on_command=lambda _, args, r: row.update(inverse=r))
        after = _check_profile(live, address, pin, reply, original)
        ack = bytes.fromhex(reply.get("write_reply_hex", ""))
        if (reply.get("phase") != 3 or reply.get("write_tx_complete") is not True
                or reply.get("write_closure_qualified") is not True or reply.get("write_tx_accepted") != 19
                or len(ack) != 8 or ack[:6] != bytes((address, 16, 0, 0x21, 0, 5)) or probe.wire_crc(ack)
                or any(reply.get("write_" + k) != binding[k] for k in
                       ("binding_generation", "configuration_generation", "serial_generation"))
                or after["configuration_generation"] != binding["configuration_generation"] + 1):
            raise probe.BenchError("missing PT profile restoration acknowledgement or binding")
        profile, _, row["final"] = position.checked_profile(live, address, input_functions=route["inputs"])
        if (_check_profile(live, address, pin, profile, original) != after
                or profile["id"] == reply["id"] or row["final"]["started_us"] < reply["delivered_us"]):
            raise probe.BenchError("PT verification binding changed")
    else:
        row["final"] = row["before_restore"]
    row["after_restore"] = _positions(live, address, stops.verify_stopped(live, [address])[address])
    position._release(live, address)
    row["restored"] = True
    live.profile_unsettled = False
    if "return_error" not in row and row["after_restore"] != [row["target"]] * 2:
        raise probe.BenchError("drive %d PT endpoint drift after profile restoration" % address)


def _dispatch(live, row, binding):
    address, target = row["address"], row["target"]
    stops.reset_stops(live, [address])
    row["attempted"] = True
    handle = live.console.begin("move-absolute", move_args=(str(target), "steps", "native", str(row["rpm"]), "configured"),
                                address=address, timeout_s=max(live.timeout, 40))
    row.update(admitted=handle.accepted, operation_id=handle.operation_id)
    terminal = row["terminal"] = live.console.wait(handle)
    if not handle.accepted:
        row["refused"] = (terminal.get("ok") is False and terminal.get("operation_id") == 0
                          and terminal.get("bus_traffic") is False)
        raise probe.BenchError("PT return refused on drive %d" % address)
    row["release_attempted"] = True
    row["release"] = live.checked("release", operation_id=handle.operation_id)
    if (not handle.operation_id or terminal["operation_id"] != handle.operation_id
            or terminal.get("target") != address or terminal.get("address") != address
            or terminal.get("generation") != binding["binding_generation"]
            or (terminal.get("host_serial") or {}).get("generation") != binding["serial_generation"]
            or terminal.get("configuration_generation") != binding["configuration_generation"]
            or terminal.get("move_kind") != "absolute" or terminal.get("uncertain") is not False
            or terminal.get("endpoint_known") is not True or terminal.get("endpoint_native") != target
            or terminal.get("staging_words") != row["staged"][1:] or terminal.get("staging_applied") is not True
            or terminal.get("setup_execution") != "acknowledged"):
        raise probe.BenchError("unconfirmed PT return staging on drive %d" % address)
    row["staging_confirmed"] = True
    if (terminal.get("ok") is not True or terminal.get("state") != "succeeded"
            or terminal.get("completion") != "observed" or terminal.get("outcome") != "observed"
            or terminal.get("execution") != "acknowledged" or terminal.get("status") != "OK"):
        raise probe.BenchError("unconfirmed PT return on drive %d" % address)
    first = row["feedback"] = live.checked("read-state", address=address)
    settings.receipt(live, address, first)
    row["position"] = _positions(live, address, [first])[0]
    row["stable"] = _positions(live, address, stops.verify_stopped(live, [address])[address])
    if row["position"] != target or row["stable"] != [target, target]:
        raise probe.BenchError("drive %d PT return feedback differs from requested %d" % (address, target))


def return_to(live, address, target, rpm, expected_position, max_displacement):
    """One bounded absolute return and at most one same-drive restoration."""
    row = dict(address=address, target=target, rpm=rpm, expected_position=expected_position,
               max_displacement=max_displacement, attempted=False, inverse_attempted=False, restored=False)
    live.snapshots.setdefault("pt_returns", []).append(row)
    try:
        settings.require_known(live)
        pin = live.snapshots.get("pt_profiles", {}).get(address)
        route = live.pt_case.get("profiles", {}).get(address)
        if (not pin or not route or not route["returning"] or route["source_id"] != pin["source_id"]
                or type(target) is not int or type(expected_position) is not int or type(rpm) is not int
                or not 1 <= rpm <= route["max_rpm"] or max(abs(target), abs(expected_position)) > 0x0FFFFFFF
                or not 0 < abs(target - expected_position) <= max_displacement):
            raise probe.BenchError("PT return lacks a valid source, reference or bounded displacement")
        row.update(source_id=pin["source_id"], measured_displacement=expected_position - target,
                   staged=[*pin["words"][:3], rpm, (target >> 16) & 65535, target & 65535])
        try:
            binding = _motion_ready(live, address, pin, route, row)
        except BaseException as error:
            row["readiness_error"] = repr(error)
            if row.get("preflight") and live.console.synchronized:
                _close_unchanged(live, address, pin, route, row)
            raise
        try:
            _dispatch(live, row, binding)
        except BaseException as error:
            row["return_error"] = repr(error)
            stops.stop_and_verify(live, [address])
            if row.get("staging_confirmed"):
                _restore(live, address, pin, route, row, binding)
            elif row.get("refused"):
                _close_unchanged(live, address, pin, route, row)
            raise
        _restore(live, address, pin, route, row, binding)
    except BaseException as error:
        row["error"] = repr(error)
        raise
    return row
