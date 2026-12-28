"""Selected-drive position evidence for an ordinary wired-bench run.

A plan states the physical source and exact intended layout. The controller
owns the install clock. Reads during the run can check that install, never
renew it. The original host restore record survives all refreshes.
"""
import bench_motion as motion
import bench_probe as probe
import bench_records as records


def needs_activation(address, word):
    return address == records.FIXTURE["y0_owner"] and word == 30


def matches(relation, address, word, config, functions):
    """Same explicit raw facts as V1, independent of V1's restore procedure."""
    return (records.start_speed_matches(relation, address, word, config, functions)
            and set(relation) <= {"address", "raw_word", "minimum_rpm", "config", "input_functions", "evidence",
                                  "measured_at", "activation_evidence"}
            and (not needs_activation(address, word) or activation_known(relation))
            and ("measured_at" not in relation or
                 isinstance(relation["measured_at"], str) and bool(relation["measured_at"].strip())))


def activation_known(relation):
    source = (relation or {}).get("activation_evidence")
    return isinstance(source, str) and bool(source.strip())


def _refuse(address, reason):
    raise probe.BenchError("drive %d start_speed_relation: %s" % (address, reason))


def _words(raw):
    return isinstance(raw, list) and len(raw) == 6 and all(type(v) is int and 0 <= v <= 65535 for v in raw)


def _binding(address, profile):
    keys = ("address", "binding_generation", "configuration_generation", "serial_generation")
    if (profile.get("address") != address or any(type(profile.get(k)) is not int or profile[k] <= 0 for k in keys)
            or type(profile.get("id")) is not int or profile["id"] <= 0
            or profile.get("closure_qualified") is not True or profile.get("saved") is not True
            or profile.get("restore_unsettled") or profile.get("execution_unknown") or profile.get("write_execution_unknown")
            or not _words(profile.get("original")) or not _words(profile.get("current"))):
        _refuse(address, "incomplete or uncertain profile")
    return {k: profile[k] for k in keys}


def preflight(live, address, profile):
    """Called after matching the fresh original to the planned restoration, before any layout write."""
    stated = live.facts[str(address)]
    relation = stated.get("position_relation")
    if relation is None and (stated["position_relation_required"] or
                             profile.get("start_speed_relation_required") is not False):
        _refuse(address, "independent evidence required before setup")
    if relation is not None:
        live.snapshots["position_relation"] = {"evidence": relation, "checks": []}
    if stated["position_layout_change"]:
        # A saved firmware session only accepts its own raw configuration.
        # Release the unchanged session before the planned X3/limit transition.
        # The host still owns the original and verifies the next session against it.
        _release(live, address)
        live.snapshots["layout_release"] = profile["id"]


def _release(live, address):
    released = live.checked("motion-profile", host_args=("forget",))
    if released.get("pending") is not False or released.get("saved") is not False:
        _refuse(address, "profile still held before layout transition")


def before_disable(live):
    """A mixed startup-policy run can position both with and without soft limits."""
    address = live.address
    if not live.facts.get(str(address), {}).get("position_after_disable"):
        return
    live.checked("read-config", address=address)
    profile = refresh(live, address)
    if profile["current"][0] != profile["original"][0] or profile.get("start_speed_relation_required") is not False:
        _refuse(address, "qualification required before changing layout")
    _release(live, address)
    live.snapshots["before_disable"] = profile


def refresh(live, address):
    """Read once. A failed refresh never authorizes forgetting the restore source."""
    profile = motion.profile_snapshot(live.console, timeout_s=live.timeout)
    pin = live.snapshots.get("action_profile")
    if pin:
        _binding(address, profile)
        expected = live.snapshots.get("before_disable", pin)["current"]
        if (profile["original"] != expected or profile["binding_generation"] != pin["binding_generation"]
                or profile["serial_generation"] != pin["serial_generation"]):
            _refuse(address, "profile binding or original changed")
        if "layout_release" in live.snapshots and "profile" not in live.snapshots and profile["current"] != pin["original"]:
            _refuse(address, "first profile after layout transition differs from original")
    live.snapshots.setdefault("profile", {k: profile.get(k) for k in ("id", "original", "current")})
    return profile


def _check_reads(binding, expected, config, io, reads):
    address = binding["address"]
    previous = 0
    for row in reads:
        serial = row.get("host_serial") or {}
        if (row.get("ok") is not True or type(row.get("address")) is not int or row["address"] != address
                or type(row.get("operation_id")) is not int or row["operation_id"] <= 0
                or row.get("target") != address or type(row.get("generation")) is not int
                or row["generation"] != binding["binding_generation"] or serial.get("known") is not True
                or type(serial.get("generation")) is not int or serial["generation"] != binding["serial_generation"]
                or type(row.get("started_us")) is not int or type(row.get("serviced_us")) is not int
                or not previous <= row["started_us"] <= row["serviced_us"]):
            _refuse(address, "read time, selection or serial binding changed")
        previous = row["serviced_us"]
        if row.get("command") == "read-state":
            blocks = records._blocks(row)
            if (set(blocks) != {0, 1, 2}
                    or any(block.get("config_operation_id") != config["operation_id"] for block in blocks.values())):
                _refuse(address, "state refers to a different configuration")
    if (type(io.get("configuration_generation")) is not int
            or io["configuration_generation"] != binding["configuration_generation"]
            or records.input_agreement(address, io, config)
            or not records._same_raw_words(expected["config"], config["config"]["raw"])
            or io["observation"]["raw"][0] != expected["config"]["input_polarity"]
            or expected["input_functions"] != io["observation"]["raw"][1:5]):
        _refuse(address, "configuration or inputs changed")
    state = reads[-1]
    blocks = records._blocks(state)
    flags = blocks.get(0, {})
    if (not probe.drive_reported_stopped(state) or flags.get("enabled") is not True or flags.get("released") is not False
            or flags.get("unknown_motion_bits") != 0 or blocks.get(1, {}).get("unknown_input_bits") != 0
            or flags.get("positive_soft_limit") or flags.get("negative_soft_limit")):
        _refuse(address, "missing standstill, enable or known inputs, or active overtravel")


def _check_age(receipt, now):
    age = now - receipt["qualified_us"]
    if age < 0 or receipt["maximum_age_us"] and age >= receipt["maximum_age_us"]:
        _refuse(receipt["address"], "future or expired install")


def checked_profile(live, address, relation=None, *, input_functions=None):
    """Verify the baseline before setup or the intended layout after setup."""
    identity = live.checked("read-identity", address=address)
    drive = live.baseline["drives"][str(address)]
    expected = drive["live"]["identity"]["raw"]
    if not identity.get("identity") or not records._same_raw_words(expected, records.raw_of("identity", identity)):
        _refuse(address, "identity differs from baseline")
    config = live.checked("read-config", address=address)
    io = live.checked("io", driver_args=("read",), address=address)
    reads = [identity, config, io]
    probe.observe_stopped(live.console, address=address, timeout_s=live.timeout, stable=True, on_sample=reads.append)
    if relation is None:
        profile = motion.profile_snapshot(live.console, timeout_s=live.timeout)
        layout = dict(config=drive["reads"]["config"]["raw"],
                      input_functions=drive["reads"]["io"]["raw"][1:5] if input_functions is None else input_functions)
    else:
        profile = refresh(live, address)
        layout = relation
    binding = _binding(address, profile)
    _check_reads(binding, layout, config, io, reads)
    current = live.checked("wiring")
    if (current.get("target") != address or current.get("address") != address
            or current.get("generation") != binding["binding_generation"]
            or current.get("configuration_generation") != binding["configuration_generation"]
            or relation is not None and not matches(relation, address, profile["current"][0],
                                                   config["config"]["raw"], io["observation"]["raw"][1:5])):
        _refuse(address, "selection, generation or start word changed")
    now = live.checked("bench", host_args=()).get("now_us")
    clocks = [profile.get(k) for k in ("closure_earliest_us", "closure_latest_us", "delivered_us", "deadline_us")]
    if (type(now) is not int or not all(type(v) is int for v in clocks)
            or not reads[-1]["serviced_us"] <= clocks[0] <= clocks[1] <= clocks[2] <= min(now, clocks[3])
            or now - identity["started_us"] > records.MAX_AGE_MS * 1000):
        _refuse(address, "stale or unordered profile and prerequisite reads")
    check = dict(binding, profile_id=profile["id"], current=profile["current"], now_us=now, started_us=identity["started_us"],
                 operation_ids=[row["operation_id"] for row in reads])
    if relation is None:
        live.snapshots["position_preflight"] = check
    else:
        live.snapshots["position_relation"]["checks"].append(check)
    return profile, binding, check


def qualify(live, address, proof, *, expected_binding=None):
    """Issue one local install and keep the original receipt through later checks."""
    if "attempt" in proof and "receipt" not in proof:
        _refuse(address, "install unconfirmed, no replay")
    relation = proof["evidence"]
    profile, binding, check = checked_profile(live, address, relation)
    if any(binding[k] != v for k, v in (expected_binding or {}).items()):
        _refuse(address, "selected binding changed")
    now = check["now_us"]
    if "receipt" in proof:
        receipt = proof["receipt"]
        if (any(receipt[k] != value for k, value in binding.items())
                or profile.get("start_speed_relation_valid") is not True
                or profile.get("relation_qualified_us") != receipt["qualified_us"]):
            _refuse(address, "installed evidence lost or replaced")
        _check_age(receipt, now)
    else:
        fields = dict(raw_word=relation["raw_word"], minimum_rpm=relation["minimum_rpm"], **binding)
        tokens = tuple(str(fields[k]) for k in ("raw_word", "minimum_rpm", "address", "binding_generation",
                                                "configuration_generation", "serial_generation"))
        proof["attempt"] = tokens
        receipt = live.checked("motion-profile-start-speed-relation", host_args=tokens)
        if (receipt.get("bus_traffic") is not False or any(receipt.get(k) != v for k, v in fields.items())
                or type(receipt.get("maximum_age_us")) is not int or receipt["maximum_age_us"] < 0
                or type(receipt.get("qualified_us")) is not int or receipt["qualified_us"] < now):
            _refuse(address, "invalid install receipt")
        if receipt["qualified_us"] - check["started_us"] > records.MAX_AGE_MS * 1000:
            proof["late_receipt"] = receipt
            _refuse(address, "stale prerequisite reads at install")
        proof["receipt"] = receipt
    live.pending_position = proof
    return profile


def motion_ready(live, address):
    """Qualify once after setup, then require the original receipt on subsequent trials."""
    proof = live.snapshots.get("position_relation")
    if not proof and live.facts.get(str(address), {}).get("position_relation_required"):
        _refuse(address, "required evidence missing")
    if "action_profile" in live.snapshots:
        wiring = live.checked("wiring")
        pin = live.snapshots["action_profile"]
        if (wiring.get("address") != address or wiring.get("target") != address or pin.get("address") != address
                or wiring.get("generation") != pin.get("binding_generation")):
            _refuse(address, "selected binding changed")
    elif proof:
        _refuse(address, "original profile missing")
    else:
        records.use_drive(live.console, address, timeout_s=live.timeout)
    if proof:
        return qualify(live, address, proof)
    live.checked("read-config", address=address)
    live.state(address)
    profile = refresh(live, address)
    if profile.get("start_speed_relation_required") and not profile.get("start_speed_relation_valid"):
        _refuse(address, "independent evidence required")
    return profile


def check_pre_start(live, address, io, config, state):
    """Reuse the interlock's last three reads. No extra bus traffic between state and admission."""
    proof = getattr(live, "pending_position", None)
    if proof:
        live.pending_position = None
        receipt = proof["receipt"]
        if receipt["address"] != address:
            _refuse(address, "wrong drive")
        _check_reads(receipt, proof["evidence"], config, io, [io, config, state])
        if io["started_us"] < max(receipt["qualified_us"], proof["checks"][-1]["now_us"]):
            _refuse(address, "pre-start reads predate qualification")
        if state["serviced_us"] - proof["checks"][-1]["started_us"] > records.MAX_AGE_MS * 1000:
            _refuse(address, "stale pre-start reads")
        _check_age(receipt, state["serviced_us"])
