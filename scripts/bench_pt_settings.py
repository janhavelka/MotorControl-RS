"""PT fixture receipts. Only an observed change has an automatic inverse."""

import bench_group
import bench_probe as probe
import bench_records as records


# Never use read_group("motion-profile") here. It releases the firmware snapshot.
SETTINGS = ("identity", "config", "driver", "io", "control",
            *("segment.%s.%d" % (group, n) for group in ("position", "start") for n in range(1, 17)))


def require_known(live):
    if (not live.console.synchronized or live.stop_unconfirmed or live.pending_write
            or live.profile_unsettled or live.pt_case is None):
        raise probe.BenchError("PT cleanup or selection blocked by unresolved work")


def select(live, address):
    """Only deliberate selection between verified profiles may change the binding."""
    require_known(live)
    current = live.checked("wiring")
    case = live.pt_case
    if "selected" in case and (current.get("address") != case["selected"]
                               or current.get("generation") != case["binding"]):
        raise probe.BenchError("lost PT selection or binding")
    if current["address"] == address:
        bound = current
    else:
        if len(case["addresses"]) == 1 and case.get("started"):
            raise probe.BenchError("selected PT drive changed")
        bench_group.require_closed_profile(live)
        bound, _ = records.use_drive(live.console, address, timeout_s=live.timeout)
    generation = bound.get("generation")
    if bound.get("address") != address or not generation:
        raise probe.BenchError("wrong PT selection")
    if "selected" in case and len(case["addresses"]) == 1 and case["binding"] != generation:
        raise probe.BenchError("PT binding changed")
    case["binding"] = generation
    case["selected"] = address


def receipt(live, address, reply, *, selected=True):
    """New PT reads and stops have increasing operation IDs across all members."""
    case = live.pt_case
    operation = checked_id(case, address, reply, selected=selected)
    if operation <= case.get("last_id", 0):
        raise probe.BenchError("stale PT receipt on drive %d" % address)
    case["last_id"] = operation
    return operation


def checked_id(case, address, reply, *, selected=True):
    """All replies share the bus binding. Peer observations need no reselection."""
    serial = (reply.get("host_serial") or {}).get("generation")
    if (reply.get("ok") is not True or reply.get("address") != address or reply.get("target", address) != address
            or type(reply.get("operation_id")) is not int or reply["operation_id"] <= 0
            or (selected and address != case["selected"]) or reply.get("generation") != case["binding"]
            or not serial or serial != case.setdefault("serial", serial)):
        raise probe.BenchError("drive %d reply has wrong member, binding or serial generation" % address)
    return reply["operation_id"]


def read_settings(live, address, dest):
    """Compare every affected word and retain the operation that supplied it."""
    drive = live.baseline["drives"][str(address)]
    dest.update(address=address, binding=live.pt_case["binding"], reads={})
    for key in SETTINGS:
        entry = records.read_group(live.console, address, key, timeout_s=live.timeout)
        reply = entry.get("reply") or {}
        dest["reads"][key] = {k: entry.get(k) for k in ("operation_id", "raw", "error")}
        receipt(live, address, reply)
        dest["serial"] = live.pt_case["serial"]
        if key == "config":
            config = reply
        if key == "io" and records.input_agreement(address, reply, config):
            raise probe.BenchError("drive %d PT configuration and I/O differ" % address)
        if key.startswith("segment.") and reply.get("segment_index") != int(key.split(".")[2]):
            raise probe.BenchError("wrong PT record for " + key)
        expected = drive["live" if key == "identity" else "reads"][key]["raw"]
        if entry.get("raw") != expected:
            raise probe.BenchError("drive %d %s differs from baseline" % (address, key))


def original(live, step):
    source = live.pt_case["before"][step["drive"]]["reads"][step["read"]]
    return records.field_value(step, source["raw"])


def validate_plan(live, address):
    """Every setting must have the ordinary typed route back to its exact value."""
    if not live.pt_plan["admissible"]:
        raise probe.BenchError("PT restoration plan refused")
    member = [s for s in live.pt_plan["steps"] if s["drive"] == address]
    steps = {(s["key"], s["index"]): s for s in member}
    if len(steps) != len(member):
        raise probe.BenchError("duplicate PT inverse")
    fields = [("io." + terminal, None) for terminal in records.TERMINALS] + [("drive.position-mode", None)]
    fields.extend(("records.position." + name, n) for n in range(1, 17) for name in ("speed", "target"))
    if live.pt_case["id"] in ("B1", "W0b", "W0c"):
        fields.append(("io.input-polarity", None))
    fields.extend(key for key in steps if key[0] in
                  ("records.start", "records.position.acceleration", "records.position.deceleration"))
    for key in fields:
        step = steps.get(key)
        if not step or step["target"] != original(live, step) or step["baseline"] != step["target"]:
            raise probe.BenchError("no exact PT inverse for drive %d %s" % (address, key))
        command, kwargs, _ = records.write_call(step, step["target"], address)
        if command != step["write"]["command"] or kwargs != records._tuples(step["write"]["kwargs"]):
            raise probe.BenchError("PT inverse route changed for %s" % step["key"])
    live.pt_case.setdefault("verified_inverses", {})[address] = fields


def acknowledged(reply, step, prior, value):
    """An echo-only settlement or a stored value without an ACK cannot pass."""
    progress = reply.get("progress") or []
    if len(progress) != 1 or reply.get("progress_columns") != probe.DRIVER_PROGRESS_COLUMNS:
        return False
    field = dict(zip(reply["progress_columns"], progress[0]))
    if (field.get("execution") != "acknowledged" or field.get("acknowledged") is not True
            or field.get("readback_known") is not True or field.get("register") != int(step["register"], 16)):
        return False
    if isinstance(value, list):
        return reply.get("pair_words") == [[field["field"], *prior, *value, *value]]
    return field["previous"] == prior and field["requested"] == field["readback"] == value


def write(live, address, key, value, index=None, mappings=None):
    """Check prior and binding before dispatch. Leave any unconfirmed write latched."""
    require_known(live)
    if (key, index) not in live.pt_case.get("verified_inverses", {}).get(address, ()):
        raise probe.BenchError("no checked PT inverse for drive %d %s" % (address, key))
    return write_setting(live, live.pt_case, address, key, value, index, mappings)


def write_setting(live, case, address, key, value, index=None, mappings=None):
    """The PT and soak input layouts share the same prior, ACK and independent read checks."""
    if not case.get("started") or case["selected"] != address or live.pending_write:
        raise probe.BenchError("settings require the selected original and no unresolved write")
    entry = dict(drive=address, key=key, index=index, candidate=value)
    steps, refusal = records.plan_entry(live.baseline, entry, live.args.image_level, live.facts, restore=False)
    if refusal:
        raise probe.BenchError("setting route refused for %s: %s" % (key, refusal["reason"]))
    step = dict(steps[0], target=value, candidate=value, mappings=mappings or {})
    command, kwargs, text = records.write_call(entry, value, address)
    step["write"] = dict(command=command, kwargs=kwargs, text=text)
    source = records.field_value(step, case["before"][address]["reads"][step["read"]]["raw"])
    previous = next((w for w in reversed(case["writes"]) if w["drive"] == address
                     and w["key"] == key and w["index"] == index and w["confirmed"]), None)
    prior = previous["candidate"] if previous else source
    if prior == value:
        return value
    row = dict(entry, original=source, prior=prior, binding=case["binding"], serial=case["serial"],
               command=text, inverse=value == source, confirmed=False)
    case["writes"].append(row)
    field = live.run.field(entry, baseline=source, restored=False, uncertain=True, ending=None,
                           reason="setting write not confirmed")
    live.pending_write = row

    def check(reads):
        group = reads["io"] if step["read"] == "io" else reads["group"]
        row["prior_id"] = checked_id(case, address, group)
        if records.field_value(step, records.raw_of(step["read"], group)) != prior:
            raise probe.BenchError("prior drift on %d %s" % (address, key))
        if "identity" in reads:
            checked_id(case, address, reads["identity"])
            if records.raw_of("identity", reads["identity"]) != case["before"][address]["reads"]["identity"]["raw"]:
                raise probe.BenchError("responder changed")
        row["ready"] = True

    try:
        outcome = records.apply_write(live.console, step, timeout_s=live.timeout, check=check)
        reply = outcome["reply"]
        row["reply"] = {k: reply.get(k) for k in ("operation_id", "outcome", "state", "progress", "pair_words", "uncertain")}
        if (not outcome["written"] or outcome["uncertain"] or not row.get("ready")
                or not acknowledged(reply, step, prior, value)):
            raise probe.BenchError("unconfirmed setting write on %d %s" % (address, key))
        row["write_id"] = checked_id(case, address, reply)
        ending, read = records.readback(live.console, step, timeout_s=live.timeout)
        row["readback"] = ending
        row["read_id"] = checked_id(case, address, read.get("reply") or {})
        if ending != value or row["read_id"] <= row["write_id"] or row["write_id"] <= row["prior_id"]:
            raise probe.BenchError("readback differs or out of sequence on %d %s" % (address, key))
    except BaseException as error:
        row["error"] = repr(error)
        # A qualification refusal after valid prior checks cannot have sent the setter.
        if isinstance(error, records.PrerequisiteError) and row.get("ready") and live.console.synchronized:
            row["unsent"] = True
            live.pending_write = None
        raise
    row["confirmed"] = True
    field.update(ending=ending, restored=ending == source, uncertain=False, reason=None)
    live.pending_write = None
    return ending
