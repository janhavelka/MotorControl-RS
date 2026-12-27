"""Checked, selected-drive homing for bench_stress. Selection itself never writes."""
import time
from types import SimpleNamespace

import bench_probe as probe
from _bench_evidence import check_typed_read


def _check(run, kind, validator, *args):
    try:
        validator(*args)
    except probe.BenchError as error:
        raise run.home_error(kind, str(error)) from error


def _accepted(run, reply, command, kind):
    if (reply.get("ok") is not True or reply.get("result") != "accepted" or
            reply.get("command") != command or reply.get("id") != reply.get("_id") or
            not probe.Console._operation_id(reply.get("_id")) or
            not probe.Console._operation_id(reply.get("operation_id")) or reply.get("address") != run.address):
        raise run.home_error(kind, reply)


def _terminal(run, reply, kind, wait, pin=None):
    item = run.console.terminal(reply, wait)
    _check(run, kind, probe.Console._check_host_serial, item or {}, pin and pin["serial"])
    if (not item or item.get("command") != reply["command"] or item.get("id") != reply["_id"] or
            item.get("command_id") != reply["_id"] or item.get("operation_id") != reply["operation_id"] or
            item.get("target") != run.address or item.get("address") != run.address or
            run.selected != run.address or (item.get("host_serial") or {}).get("known") is not True or
            (pin and (item.get("generation") != pin["binding"] or pin["address"] != run.address))):
        raise run.home_error(kind, {"reply": reply, "terminal": item})
    return item


def _read(run, pin=None):
    reply = run.console.send("home read")
    _accepted(run, reply, "home-read", "AUX_READ")
    item = _terminal(run, reply, "AUX_READ", 2, pin)
    if item.get("type") != "read" or item.get("ok") is not True:
        raise run.home_error("AUX_READ", item)
    _check(run, "AUX_READ", check_typed_read, item, "homing_parameters", run.address)
    h = item["homing_parameters"]
    if h["auxiliary_known"] is not True or h["raw_offset_words"] != [0, 0]:
        # This stress plan has no facts authorizing a nonzero stored offset.
        raise run.home_error("AUX_READ", h)
    run.console.release_all()
    if run.profile_binding() != item["generation"]:
        raise run.home_error("HOME_BINDING", item)
    return dict(address=run.address, operation_id=item["operation_id"], binding=item["generation"], rx=item["steps"][0]["rx"],
                command_id=item["command_id"], serial=item["host_serial"], auxiliary=h["raw_auxiliary"],
                words=[h["raw_method"], h["raw_search_speed"], h["raw_return_speed"], h["raw_ramp_time"],
                       *h["raw_offset_words"]])


def pin_selected(run):
    """Keep the first read in slot zero across later reads on this binding."""
    if getattr(run, "home_due", False):
        raise run.home_error("HOME_PENDING", run.home_pending)
    source = _read(run)
    old = run.home_pins.get(run.address)
    if old:
        if old["words"] != source["words"] or old["auxiliary"] != source["auxiliary"]:
            raise run.home_error("HOME_CHANGED", source)
        # A controller reset can reuse both generation numbers but clears all snapshots.
        if run.address in run.auxiliary_ready:
            if old["serial"] != source["serial"]:
                raise run.home_error("HOME_BINDING", source)
            if old["binding"] == source["binding"]:
                return
        if "last_verified" in old:
            source["last_verified"] = old["last_verified"]
    run.home_pins[run.address] = source


def _verify(run, pin, words, auxiliary):
    previous = pin.get("last_read", pin)["operation_id"]
    actual = _read(run, pin)
    pin["last_read"] = actual
    if actual["operation_id"] <= previous or actual["words"] != words or actual["auxiliary"] != auxiliary:
        raise run.home_error("HOME_CHANGED", actual)
    return actual["operation_id"]


def _ready(run, pin, configure=False):
    item = run.read("config")
    if item.get("generation") != pin["binding"] or item.get("host_serial") != pin["serial"]:
        raise run.home_error("HOME_BINDING", item)
    config = item["config"]
    inputs = config["inputs"]
    if (len(inputs) != 4 or config["raw"]["input_polarity"] != 0 or
            any(p.get("known") is not True or p["function"] > 3 for p in inputs)):
        raise run.home_error("HOME_INPUTS", inputs)
    _, state = run.require_standstill()
    if state.get("raw_inputs") != 0:
        raise run.home_error("HOME_INPUTS", state)
    if configure:
        run.configure_inputs(config, state)
    return state


def _dispatch(run, pin, command):
    # One home may still own a result when its independent stop is needed.
    # Start with all earlier receipts released, including setup reads.
    retained = getattr(run.console, "retained", ())
    if retained:
        raise run.home_error("HOME_CAPACITY", list(retained))
    attempt = {"command": command, "command_id": run.console.next_id, "address": run.address}
    pin["attempts"].append(attempt)
    pin["verified"] = False
    run.home_due, run.home_pending = True, attempt
    reply = run.console.send(command)
    attempt.update(operation_id=reply.get("operation_id"), result=reply.get("result"))
    return reply


def _auxiliary(run, pin, previous, value):
    _ready(run, pin, configure=True)
    reply = _dispatch(run, pin, f"home auxiliary {value}")
    _accepted(run, reply, "home-auxiliary", "AUX")
    item = _terminal(run, reply, "AUX", 3, pin)
    _check(run, "AUX", probe.Console._check_driver, item, run.address, (str(value),), "homing_auxiliary")
    if (item.get("type") != "home-auxiliary" or item["ok"] is not True or item["uncertain"] or
            item["prior"]["raw"] != previous):
        raise run.home_error("AUX", item)
    run.home_pending.update(prior=item["prior"]["raw_hex"], evidence=item["evidence"])
    run.console.release_all()
    run.home_pending["readback_id"] = _verify(run, pin, pin["words"], value)
    run.home_pending = None


def start(run, method, facts):
    if run.home_due or run.home_pending or run.pending_stop or run.pending_write or run.address not in run.home_pins:
        raise run.home_error("HOME_PENDING", run.home_pending)
    pin = run.home_pins[run.address]
    _verify(run, pin, pin["words"], pin["auxiliary"])
    pin.update(attempts=[], staged=pin["words"])
    if pin["auxiliary"] != 7:
        _auxiliary(run, pin, pin["auxiliary"], 7)
    state = _ready(run, pin)
    _verify(run, pin, pin["words"], 7)
    if method == 35 and state["raw_motion"] & 2:
        method = 34
    parameters = f"{method} 60 30 100"
    index = " index" if method != 35 else ""
    reply = run.console.send(f"home qualification install {parameters} {facts}{index}")
    _check(run, "HOME_INSTALL", probe.Console._check_qualification, reply)
    if reply.get("command") != "home-qualification-install" or reply.get("ok") is not True:
        raise run.home_error("HOME_INSTALL", reply)
    run.t0 = time.time()
    run.before_motion()
    reply = _dispatch(run, pin, f"home {parameters} zero")
    if (reply.get("ok") is False and reply.get("command") == "home" and
            reply.get("id") == reply.get("_id") == run.home_pending["command_id"] and
            reply.get("address") == run.address and type(reply.get("operation_id", 0)) is int and
            reply.get("operation_id", 0) == 0 and not reply.get("execution_unknown") and not reply.get("uncertain") and
            reply.get("result") in ("busy", "unavailable", "results_full", "qualification_required")):
        # No home transaction was admitted. Any confirmed auxiliary change is still due.
        run.home_pending = None
    _accepted(run, reply, "home", "HOME_REFUSED")
    return method, reply


def observe(run, method, reply, interrupt):
    pin = run.home_pins[run.address]
    item = _terminal(run, reply, "HOME_FAILED", 2 if interrupt else 35, pin)
    args = (str(method), "60", "30", "100", "zero")
    _check(run, "HOME_FAILED", probe.Console._check_home, item, run.address, args)
    run.home_pending.update({k: item[k] for k in ("outcome", "setup_execution", "execution",
                                                 "completion", "interrupted_by_stop", "uncertain")})
    # A cancelled observation retains uncertainty about motion. Both writes
    # must be known, the explicit stop checked and the subsequent hold stable.
    cancelled = interrupt and item["interrupted_by_stop"] and item["outcome"] == "cancelled"
    if (item.get("type") != "home" or item["prerequisites"]["auxiliary"] != 7 or
            "unknown" in (item["setup_execution"], item["execution"]) or
            not (item["ok"] or cancelled or item["execution"] in ("not_transmitted", "rejected"))):
        raise run.home_error("HOME_FAILED", item)
    if item["staging_applied"]:
        pin["staged"] = item["staging_words"]
    run.home_pending = None
    run.console.release_all()
    if item["execution"] != "acknowledged":
        raise run.home_error("HOME_FAILED", item)
    return item["ok"]


def _restore_words(run, pin):
    _ready(run, pin)
    token = str(pin["operation_id"])
    view = _dispatch(run, pin, "home restore " + token)
    deadline = time.monotonic() + 5.0
    while True:
        handle = SimpleNamespace(command="home-restore", host_args=(token,))
        _check(run, "HOME_RESTORE", probe.Console._check_parameter_write, handle, view)
        if (view.get("ok") is not True or view.get("command") != handle.command or
                view.get("id") != view.get("_id") or view["kind"] != "home_restore" or
                view["snapshot_id"] != pin["operation_id"] or view["operation_id"] != run.home_pending["operation_id"] or
                view["address"] != pin["address"] or view["serial_generation"] != pin["serial"]["generation"] or
                view["target_generation"] != pin["binding"] or view["words"] != pin["words"] or view["cancelled"]):
            raise run.home_error("HOME_RESTORE", view)
        if not view["pending"]:
            break
        if time.monotonic() >= deadline:
            raise run.home_error("HOME_RESTORE", "session still pending")
        run.console.pump(.02)
        token = "inspect"
        view = run.console.send("home restore inspect")
    if not view["session_ok"]:
        raise run.home_error("HOME_RESTORE", view)
    run.home_pending.update(write=view["write_evidence"], readback=view["read_evidence"])
    readback = b"".join(w.to_bytes(2, "big") for w in pin["words"])
    earliest = view["started_us"]
    for evidence, tx, body in ((view["write_evidence"], 21, bytes((run.address, 16, 0, 0x31, 0, 6))),
                                (view["read_evidence"], 8, bytes((run.address, 3, 12)) + readback)):
        raw = bytes.fromhex(evidence["rx_hex"])
        if (evidence["event"] or evidence["status"] != "OK" or evidence["detail"] or
                evidence["execution_unknown"] or not evidence["tx_complete"] or evidence["tx_accepted"] != tx or
                not evidence["qualified"] or not evidence["response_confirmed"] or
                not earliest <= evidence["earliest_us"] <= evidence["latest_us"] <= view["deadline_us"] or
                not evidence["latest_us"] <= evidence["delivered_us"] <= view["finished_us"] or
                raw[:-2] != body or probe.wire_crc(raw)):
            raise run.home_error("HOME_RESTORE", evidence)
        earliest = evidence["delivered_us"]
    run.home_pending["readback_id"] = _verify(run, pin, pin["words"], 7)


def finish(run):
    """One reconciliation of the currently pinned drive. A failed inverse stays pending."""
    if not run.home_due:
        return
    pin = run.home_pins.get(run.address)
    if run.home_pending is not None or run.selected != run.address or not pin or pin.get("verified") is not False:
        raise run.home_error("HOME_PENDING", run.home_pending)
    run.home_pending = dict(command="verify home", address=run.address)
    run.settled_position()
    _verify(run, pin, pin["staged"], 7)
    if pin["staged"] != pin["words"]:
        _restore_words(run, pin)
    if pin["auxiliary"] != 7:
        _auxiliary(run, pin, 7, pin["auxiliary"])
    pin["last_verified"] = dict(source=pin["operation_id"], readback=pin["last_read"], attempts=pin["attempts"])
    pin["verified"] = True
    run.home_due, run.home_pending = False, None
