"""Check TL57 console observations and passive copied requests."""
import re

from _bench_evidence import BenchError, _reply_status, check_cached_word, check_family_probe, wire_crc
from _bench_evidence import check_scan_finding as check_family_scan_finding
import _bench_tl57_access as access

PROFILE = "lichuan_tl57_rs485"
COMMAND = "tl57-probe"
PROBE_FIRST = 0x0001
PROBE_BAUDS = (9600, 19200, 38400, 115200)
PROBE_FORMATS = ("8N1", "8N2", "8E1", "8O1")
REJECTIONS = (1, 2, 3, 4)
READ_WINDOWS = {
    "versions": [(1, 2)],
    "state": [(4, 7)],
    "config": [(0x10, 6), (0x1A, 4), (0x1F, 8), (0x28, 1),
               (0x30, 9), (0x40, 11), (0x100, 8), (0x109, 17)],
}


def check_cached_probe(value):
    check_cached_word(value, "raw_version")


def check_probe(item, address, pending):
    check_family_probe(item, address, pending, PROFILE, 1, "raw_version", PROBE_BAUDS, PROBE_FORMATS, REJECTIONS, 0)


# TL57 FrameError numbers the codec's checks from LENGTH = 0; frame_error stays zero.
_FRAME_DETAIL = {2: 0, 3: 1, 4: 2, 5: 3, 6: 4}


def _scan_reply_status(raw, received, address):
    status, detail, error = _reply_status(raw, received, address, 3, 7)
    if status == "EXCEPTION":
        return status, detail, 0, False
    return status, _FRAME_DETAIL.get(error, 0), 0, error == 3


def check_scan_finding(finding, evidence, raw):
    """Apply TL57 interpretation to the shared scan envelope: a raw version word only."""
    check_family_scan_finding(finding, evidence, raw, "tl57", "raw_version", REJECTIONS, _scan_reply_status)


def check_jog(item, pending):
    """Match finite JOG execution and stopped-state claims to the retained RTU replies."""
    def require(ok, why):
        if not ok:
            raise BenchError("tl57 jog: " + why)

    def wire(value):
        require(isinstance(value, str) and re.fullmatch(r"(?:[a-fA-F0-9]{2}){0,23}", value), "invalid wire hex")
        return bytes.fromhex(value)

    address, rpm = item.get("address"), item.get("jog_rpm")
    require(item.get("profile") == PROFILE and item.get("pending") is pending and type(address) is int and
            0 < address <= 247 and type(rpm) is int and 0 < abs(rpm) <= 3000, "invalid target or speed")
    duration, due, dispatch, deadline = (item.get(k) for k in
                                         ("duration_us", "stop_due_us", "stop_dispatch_deadline_us", "deadline_us"))
    require(all(type(x) is int for x in (duration, due, dispatch, deadline)) and
            0 < duration <= due < dispatch < deadline, "invalid finite deadlines")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending" and "stop_steps" not in item, "invalid pending JOG")
        return
    setup, stops = item.get("setup"), item.get("stop_steps")
    require(isinstance(setup, list) and len(setup) <= 6 and isinstance(stops, list) and len(stops) <= 2,
            "invalid sequence length")
    require(all(isinstance(s, dict) for s in setup + stops), "invalid wire evidence")
    execution = setup[5].get("execution") if len(setup) == 6 else "not_transmitted"
    require(item.get("execution") == execution and type(item.get("stale")) is bool and
            item.get("ok") is (item.get("outcome") == "observed" and not item["stale"]), "invalid run disposition")
    last_time = 0
    values = []
    for i, step in enumerate(setup):
        require(isinstance(step, dict) and step.get("reg") == (48, 49, 50, 48, 4, 78)[i], "wrong JOG step")
        rx = wire(step.get("rx_hex"))
        reg, val = step["reg"], step.get("value")
        if i < 3 or i == 5:
            require(type(val) is int and (val == (rpm & 65535) if i == 0 else
                    val == 8 if i == 5 else 0 < val <= 2000), "invalid JOG word")
            values.append(val)
        if i + 1 < len(setup) or step.get("execution") == "acknowledged" or item["outcome"] == "observed":
            require(step.get("confirmed") is True and step.get("hi", 0) > last_time and wire_crc(rx) == 0, "unchecked setup")
            last_time = step["hi"]
            if i < 3 or i == 5:
                require(step["execution"] == "acknowledged" and len(rx) == 8 and
                        rx[:6] == bytes((address, 6, 0, reg)) + val.to_bytes(2, "big"), "wrong write echo")
            elif i == 3:
                require(len(rx) == 11 and rx[:-2] == bytes((address, 3, 6)) +
                        b"".join(v.to_bytes(2, "big") for v in values), "JOG readback differs")
            else:
                require(len(rx) == 19 and rx[:3] == bytes((address, 3, 14)) and
                        not rx[4] & 108 and rx[5:7] == rx[15:17] == bytes(2), "invalid pre-start state")
    if item.get("running_observed"):
        raw = wire(item.get("activity_hex"))
        require(len(setup) == 6 and execution == "acknowledged" and len(raw) == 19 and wire_crc(raw) == 0 and
                raw[:3] == bytes((address, 3, 14)) and raw[4] & 4 and
                rpm * int.from_bytes(raw[15:17], "big", signed=True) > 0 and
                setup[5]["hi"] < item["activity_lo"] <= item["activity_hi"], "missing signed running evidence")
    if item.get("stopped_observed"):
        require(len(stops) == 2 and item.get("stop_execution") == "acknowledged" and item["stop_outcome"] == "observed",
                "stop outcome differs")
        ack, state = (wire(s.get("rx_hex")) for s in stops)
        require(all(s.get("confirmed") is True and s.get("tx_accepted") == 8 for s in stops) and
                len(ack) == 8 and ack[:6] == bytes((address, 6, 0, 78, 0, 32)) and wire_crc(ack) == 0 and
                len(state) == 19 and state[:3] == bytes((address, 3, 14)) and wire_crc(state) == 0 and
                not state[4] & 4 and state[15:17] == bytes(2) and stops[0]["hi"] < stops[1]["lo"] <= stops[1]["hi"] <= deadline,
                "invalid stopped-state evidence")
    if item["outcome"] == "observed":
        require(item.get("running_observed") is True and item.get("stopped_observed") is True and
                item.get("stop_required") is False and item.get("service_missed") is False, "unobserved finite completion")


def check_move(item, pending):
    """Check finite-position disposition against the retained wire transactions."""
    def require(ok, message):
        if not ok:
            raise BenchError("tl57 move: " + message)

    address = item.get("address")
    require(item.get("profile") == PROFILE and item.get("position_kind") == "finite" and
            item.get("pending") is pending and type(address) is int and 1 <= address <= 247, "invalid target")
    require(all(type(item.get(k)) is int and -(2**31) <= item[k] < 2**31
                for k in ("effective_pulses", "endpoint_pulses")), "invalid target conversion")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending" and "steps" not in item, "invalid pending move")
        return
    steps = item.get("steps")
    success = item.get("outcome") == "observed"
    require(isinstance(steps, list) and len(steps) <= 17 and type(item.get("stale")) is bool and
            item.get("ok") is (success and not item["stale"]), "invalid terminal state")
    started = None
    state = None
    ran = False
    for step in steps:
        require(isinstance(step, dict), "missing wire evidence")
        encoded = [step.get(key) for key in ("tx_hex", "rx_hex")]
        require(all(isinstance(value, str) and re.fullmatch(r"(?:[a-fA-F0-9]{2}){0,23}", value)
                    for value in encoded), "invalid wire hex")
        tx, rx = (bytes.fromhex(value) for value in encoded)
        require(len(tx) in (8, 13) and tx[0] == address and wire_crc(tx) == 0, "invalid request")
        fc, reg = tx[1], int.from_bytes(tx[2:4], "big")
        require(fc == step.get("function") and reg == step.get("reg") and
                ((fc == 16 and reg == 55 and tx[4:7] == bytes((0, 2, 4))
                  and int.from_bytes(tx[7:11], "big", signed=True) == item["effective_pulses"])
                 or (fc == 6 and reg in (51, 52, 53, 54, 78))
                 or (fc == 3 and (reg, tx[5]) in ((4, 7), (48, 9)) and tx[4] == 0)), "unexpected position frame")
        if success or step.get("execution") == "acknowledged":
            require(wire_crc(rx) == 0 and rx[:2] == tx[:2] and step.get("qualified") is True and
                    step.get("response_confirmed") is True and step.get("tx_accepted") == len(tx), "unqualified reply")
            if fc == 3:
                require(len(rx) == 5 + 2 * tx[5] and rx[2] == 2 * tx[5], "invalid state or parameter reply")
            else:
                require(len(rx) == 8 and rx[:6] == tx[:6] and step.get("execution") == "acknowledged", "wrong write echo")
        if reg == 78:
            require(started is None and int.from_bytes(tx[4:6], "big") ==
                    1 + 2 * (not item["relative"]) + 4 * (item["busy_policy"] == "interrupt"), "wrong or repeated trigger")
            started = step
        elif started is not None:
            require(fc == 3 and reg == 4, "write after trigger")
            if success:
                require(step["earliest_us"] > started["latest_us"], "stale post-trigger state")
                state = rx
                ran |= bool(rx[4] & 4)
    require(item.get("execution") == (started["execution"] if started else "not_transmitted"), "wrong trigger disposition")
    if not success:
        require(item.get("completion") == "unobserved", "failed move claims completion")
        return
    require(state and item["execution"] == "acknowledged" and item["setup_verified"] is True and
            item["state_operation_id"] == item["operation_id"], "missing fresh completion evidence")
    status = int.from_bytes(state[3:5], "big")
    raw = int.from_bytes(state[11:15], "big", signed=True)
    require(status & 1 and not status & 108 and state[5:7] == bytes(2) and state[15:17] == bytes(2) and
            (item.get("raw_status"), item.get("raw_position"), item.get("speed_rpm"), item.get("raw_alarm")) ==
            (status, raw, 0, 0) and item.get("running_observed") is ran, "invalid completion state")
    if item["loop"] == "open":
        require(item["completion"] == "commanded_endpoint" and raw == item["endpoint_pulses"], "wrong commanded endpoint")
    elif item.get("native_cycle_requested") is True:
        require(item["completion"] == "native_cycle" and ran and item["busy_policy"] == "ignore", "missing status cycle")
    else:
        n, d = item["feedback_ratio"]
        require(item["completion"] == "feedback_endpoint" and n and d > 0 and
                abs((raw - item["feedback_origin"]) * d - (item["endpoint_pulses"] - item["command_origin"]) * n)
                <= item["feedback_tolerance"] * d, "wrong feedback endpoint")


def check_action(item, pending):
    """Match retained TL57 execution and completion claims to their wire evidence."""
    def require(ok, message):
        if not ok:
            raise BenchError("tl57 action: " + message)

    address, reg, word = (item.get(k) for k in ("address", "action_register", "action_word"))
    require(item.get("profile") == PROFILE and item.get("pending") is pending and type(address) is int
            and 1 <= address <= 247, "invalid target")
    require((reg == 78 and word in (32, 64)) or (reg == 79 and word in (768, 1024, 1280, 1536)),
            "unknown action word")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending" and "steps" not in item,
                "invalid pending result")
        return
    steps, execution, outcome = (item.get(k) for k in ("steps", "execution", "outcome"))
    plan = ([False] if word == 1024 else []) + [True, False]
    require(isinstance(steps, list) and len(steps) <= len(plan) and type(item.get("stale")) is bool
            and execution in ("not_transmitted", "acknowledged", "rejected", "unknown")
            and outcome in ("observed", "reply_error", "transport_error", "cancelled", "deadline",
                            "unconfirmed_response", "timing_unqualified", "observation_limit"), "invalid disposition")
    observed = outcome == "observed"
    require(item.get("ok") is (observed and not item["stale"]) and
            item.get("completion") == ("observed" if observed else "not_observed"), "inconsistent completion")
    write_reply = bytes((address, 6, 0, reg, word >> 8, word & 255))
    ack_end = None
    for i, step in enumerate(steps):
        write = plan[i]
        require(isinstance(step, dict) and step.get("write") is write and step.get("reg") == (reg if write else 4)
                and step.get("value") == (word if write else 0), "unexpected action step")
        encoded = step.get("rx_hex")
        require(isinstance(encoded, str) and re.fullmatch(r"(?:[0-9a-fA-F]{2}){0,19}", encoded), "invalid wire evidence")
        raw = bytes.fromhex(encoded)
        if observed or (write and execution in ("acknowledged", "rejected")):
            require(step.get("tx_accepted") == 8 and all(step.get(k) is True for k in
                    ("tx_complete", "qualified", "response_confirmed")) and len(raw) >= 5 and wire_crc(raw) == 0,
                    "missing checked reply")
            if write and execution == "rejected":
                require(len(raw) == 5 and raw[:2] == bytes((address, 0x86)) and raw[2] in (1, 2, 3, 4), "invalid rejection")
            elif write:
                require(len(raw) == 8 and raw[:-2] == write_reply, "wrong echo")
                ack_end = step["latest_us"]
            else:
                require(len(raw) == 19 and raw[:3] == bytes((address, 3, 14)), "wrong state frame")
                status, alarm = (int.from_bytes(raw[n:n+2], "big") for n in (3, 5))
                speed = int.from_bytes(raw[15:17], "big", signed=True)
                position = int.from_bytes(raw[11:15], "big", signed=True)
                if i == len(plan) - 1:
                    require(ack_end is not None and step["earliest_us"] > ack_end and
                            (status, alarm, position, speed) == tuple(item.get(k) for k in
                            ("raw_status", "raw_alarm", "raw_position", "speed_rpm")), "stale or inconsistent state")
                    effect = {32: not status & 4 and speed == 0, 64: not status & 4 and speed == 0,
                              768: not status & 8 and not alarm, 1024: not position and not status & 4 and not speed,
                              1280: bool(status & 16), 1536: not status & 16}
                    require(effect[word], "unobserved effect")
                else:
                    require(not status & 12 and not alarm and not speed, "unqualified position zero")
    if execution in ("acknowledged", "rejected"):
        require(any(s["write"] for s in steps), "missing write disposition")
    if observed:
        require(len(steps) == len(plan) and execution == "acknowledged", "incomplete action")


def check_read(item, pending):
    """Validate retained typed reads and their checked wire evidence."""
    def require(ok, message):
        if not ok:
            raise BenchError("tl57 read: " + message)

    def bounded(value, limit):
        return type(value) is int and 0 <= value <= limit

    address, kind, serial = (item.get(key) for key in ("address", "read_kind", "host_serial"))
    require(item.get("profile") == PROFILE and item.get("pending") is pending and bounded(address, 247) and address,
            "wrong family, address or lifecycle")
    require(isinstance(kind, str) and kind in READ_WINDOWS, "unexpected read kind")
    require(all(bounded(item.get(key), 0xFFFFFFFF) and item[key] for key in
                ("binding_generation", "configuration_generation", "reference_generation")), "missing generations")
    require(isinstance(serial, dict) and serial.get("known") is True
            and serial.get("baud") in (9600, 19200, 38400, 115200)
            and serial.get("format") in ("8N1", "8N2", "8E1", "8O1"), "unsupported tuple")
    observation_keys = ("raw_version_1", "raw_version_2", "raw_position", "subdivision",
                        "earliest_us", "latest_us")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending" and "steps" not in item
                and not any(key in item for key in observation_keys), "pending result has terminal evidence")
        return
    windows, steps = READ_WINDOWS[kind], item.get("steps")
    outcome, stale = item.get("outcome"), item.get("stale")
    require(isinstance(steps, list) and len(steps) <= len(windows) and type(stale) is bool
            and outcome in ("success", "reply_error", "transport_error", "cancelled", "deadline", "timing_unqualified")
            and item.get("ok") is (outcome == "success" and not stale), "invalid terminal state")
    if outcome == "success":
        require(len(steps) == len(windows), "incomplete success")
    else:
        require(not steps or isinstance(steps[-1], dict) and steps[-1].get("status") != "OK",
                "failed sequence reports successful final step")
    words = {}
    previous_delivery = 0
    for index, (step, (first, count)) in enumerate(zip(steps, windows)):
        require(isinstance(step, dict) and step.get("first") == first and step.get("count") == count,
                "unexpected read window")
        encoded = step.get("rx_hex")
        require(isinstance(encoded, str) and re.fullmatch(r"(?:[a-fA-F0-9]{2}){0,39}", encoded),
                "invalid retained bytes")
        raw = bytes.fromhex(encoded)
        received = step.get("received_length")
        require(bounded(received, 0xFFFF) and len(raw) == min(received, 39)
                and bounded(step.get("tx_accepted"), 8), "invalid byte counts")
        lo, hi, delivery = (step.get(key) for key in ("earliest_us", "latest_us", "delivered_us"))
        require(all(bounded(t, 0xFFFFFFFFFFFFFFFF) for t in (lo, hi, delivery)), "invalid sample times")
        if outcome != "success" and index == len(steps) - 1:
            break
        require(step.get("status") == "OK" and step.get("detail") == 0 and step.get("qualified") is True
                and step.get("response_confirmed") is True and step["tx_accepted"] == 8
                and previous_delivery <= lo <= hi <= delivery and received == 5 + 2 * count
                and raw[:3] == bytes((address, 3, 2 * count)) and wire_crc(raw) == 0,
                "accepted observation differs from its reply")
        previous_delivery = delivery
        words.update({first + i: int.from_bytes(raw[3 + 2*i:5 + 2*i], "big") for i in range(count)})
    if not item["ok"]:
        require(not any(key in item for key in observation_keys), "failed or stale read publishes an observation")
        return
    require(item.get("earliest_us") == steps[0]["earliest_us"] and item.get("latest_us") == steps[-1]["latest_us"],
            "acquisition span differs from replies")
    if kind == "versions":
        require((item.get("raw_version_1"), item.get("raw_version_2")) == (words[1], words[2]),
                "version words differ from reply")
    elif kind == "state":
        position = (words[8] << 16) | words[9]
        require(item.get("raw_position") == position - (0x100000000 if position & 0x80000000 else 0)
                and item.get("speed_rpm") == words[10] - (0x10000 if words[10] & 0x8000 else 0)
                and (item.get("raw_status"), item.get("raw_alarm"), item.get("raw_inputs"), item.get("raw_outputs"))
                == tuple(words[i] for i in (4, 5, 6, 7)), "state differs from reply")
    else:
        require(item.get("subdivision") == words[0x23]
                and item.get("configured_loop") == {1: "open", 2: "closed"}.get(words[0x100], "unknown")
                and item.get("factory_0100") == [words[i] for i in range(0x100, 0x108)]
                and item.get("factory_0109") == [words[i] for i in range(0x109, 0x11A)]
                and item.get("path_arming") == path_arming([words[0x11 + i] for i in range(5)]),
                "configuration differs from replies")


def path_arming(functions):
    """Mirror getPathArming: inputs holding path functions 12..17 and the reachable slot mask."""
    triggers, selectors = {12: -1, 13: -1}, [-1] * 4
    for index, function in enumerate(functions):
        if function in triggers:
            if triggers[function] >= 0:
                return "unresolved"
            triggers[function] = index
        elif 14 <= function <= 17:
            if selectors[function - 14] >= 0:
                return "unresolved"
            selectors[function - 14] = index
    reachable = sum(1 << slot for slot in range(16)
                    if all(selectors[bit] >= 0 for bit in range(4) if slot >> bit & 1))
    return {"position_trigger": triggers[12], "speed_trigger": triggers[13], "selectors": selectors,
            "reachable_slots": reachable}


SETTINGS_KINDS = {"path_kind": ("policy", "position", "speed"),
                  "settings_kind": ("homing", "soft_limits", "inputs", "input_filter", "outputs", "direction",
                                    "serial", "save")}
HOME_METHODS = (17, 18, 24, 29, 35)
# Reviewed DI and DO function codes (TL-USER pp. 16-17; host whitelist for outputs).
INPUT_FUNCTIONS = set(range(7)) | set(range(9, 18))
OUTPUT_FUNCTIONS = set(range(6)) | {9, 10}
SETTINGS_CHECKS = ("none", "trigger_polarity", "protected_change", "reserved_bits", "serial_source")
# Serial words (TL-USER p. 17) and the save command word (0x004F = 0x0200).
SERIAL_WORDS = {"address": 0x20, "format": 0x21, "baud": 0x28}
SERIAL_ACTIVATIONS = ("unobserved", "stored_unchanged", "stored_inactive", "active", "conflict")
TRANSITION_STATES = ("none", "active", "succeeded", "failed")
SAVE_WORD, SAVE_COMMAND = 0x4F, 0x0200


def reviewed_functions(functions, allowed):
    nonzero = [f for f in functions if f]
    return all(f in allowed for f in functions) and len(nonzero) == len(set(nonzero))


def path_layout(kind, slot, serial_field=None):
    """Return the (register, count) fields and read windows of one settings record."""
    if kind == "serial":
        reg = SERIAL_WORDS[serial_field]
        return [(reg, 1)], [(reg, 1)]
    if kind == "save":
        return [(SAVE_WORD, 1)], []
    if kind == "policy":
        return [(38, 1), (74, 1)], [(38, 1), (74, 1)]
    if kind == "homing":
        return [(0x40, 1), (0x41, 1), (0x42, 1), (0x43, 1), (0x44, 2)], [(0x40, 6)]
    if kind == "soft_limits":
        return [(0x46, 2), (0x48, 2), (0x24, 1), (0x25, 1)], [(0x46, 4), (0x24, 2)]
    if kind == "inputs":
        return [(0x10 + i, 1) for i in range(6)], [(0x10, 6)]
    if kind == "input_filter":
        return [(0x1A, 1)], [(0x1A, 1)]
    if kind == "outputs":
        return [(0x1B, 1), (0x1C, 1), (0x1D, 1), (0x1F, 1)], [(0x1B, 3), (0x1F, 1)]
    if kind == "direction":
        return [(0x22, 1), (0x23, 1)], [(0x22, 2)]
    if kind == "position":
        base = 0x50 + 6 * slot
        return [(base, 2), (base + 2, 1), (base + 3, 1), (base + 4, 1)], [(base, 5)]
    base = 0xB0 + 3 * slot
    return [(base, 1), (base + 1, 1), (base + 2, 1)], [(base, 3)]


def signed32(high, low):
    value = high << 16 | low
    return value - (1 << 32 if value & 1 << 31 else 0)


def check_serial_extras(item, kind, read_only, fields):
    """Check the serial transition fields or the save backup and durability of a terminal record."""
    def require(ok, message):
        if not ok:
            raise BenchError("tl57 path: " + message)

    if kind == "serial":
        check = item.get("serial_check")
        require(type(check) is bool and (read_only or not check) and
                item.get("activation") in SERIAL_ACTIVATIONS and item.get("transition_state") in TRANSITION_STATES and
                item.get("restart") == "not_performed" and item.get("save") == "not_sent", "invalid serial transition")
        # A plain read never belongs to a transition.
        require(check or not read_only or (item["activation"], item["transition_state"]) == ("unobserved", "none"),
                "serial read claims a transition")
        return
    execution = fields[0].get("execution") if fields else None
    durability = {"acknowledged": "unverified", "unknown": "unknown"}.get(execution, "not_saved")
    require(item.get("durability") == durability and item.get("uncovered") == "0x0050..0x00DF" and
            item.get("restart") == "not_performed" and type(item.get("backup_operation_id")) is int and
            item["backup_operation_id"] > 0 and type(item.get("serial_route_change")) is bool and
            all(type(item.get(k)) is int for k in ("stored_address", "stored_format", "stored_baud")),
            "invalid save evidence")


def check_path(item, pending):
    """Match a stored path, homing, soft-limit, I/O, direction or serial read or edit, or a
    save, to its retained frames."""
    def require(ok, message):
        if not ok:
            raise BenchError("tl57 path: " + message)

    def wire(value):
        require(isinstance(value, str) and re.fullmatch(r"(?:[a-fA-F0-9]{2}){0,23}", value), "invalid wire hex")
        return bytes.fromhex(value)

    keys = [key for key in SETTINGS_KINDS if key in item]
    kind = item.get(keys[0]) if len(keys) == 1 else None
    address, slot, read_only = (item.get(k) for k in ("address", "slot", "read_only"))
    require(item.get("profile") == PROFILE and item.get("pending") is pending and type(address) is int and
            1 <= address <= 247 and len(keys) == 1 and kind in SETTINGS_KINDS[keys[0]] and type(slot) is int and
            0 <= slot < 16 and (kind in ("position", "speed") or slot == 0) and type(read_only) is bool,
            "invalid target or record")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending" and "steps" not in item, "invalid pending path")
        return
    serial_field = item.get("serial_field")
    require((kind == "serial") is (serial_field is not None) and (kind == "serial") is ("serial_check" in item) and
            (kind != "serial" or serial_field in SERIAL_WORDS) and (kind == "save") is ("durability" in item) and
            (kind != "save" or not read_only), "invalid serial or save record")
    layout, windows = path_layout(kind, slot, serial_field)
    fields, steps, outcome, stale = (item.get(k) for k in ("fields", "steps", "outcome", "stale"))
    require(isinstance(fields, list) and all(isinstance(f, dict) for f in fields) and
            [(f.get("reg"), f.get("count")) for f in fields] == layout, "wrong path fields")
    # A serial change and a save end at their write: acknowledged is their success.
    ends_at_write = kind in ("serial", "save") and not read_only
    require(isinstance(steps, list) and len(steps) <= 18 and type(stale) is bool and
            (outcome != "acknowledged" or ends_at_write) and
            item.get("ok") is (outcome in ("observed", "acknowledged") and not stale), "invalid terminal state")
    prior, readback, written = {}, {}, {}
    reads, last = 0, 0
    for step in steps:
        require(isinstance(step, dict), "missing wire evidence")
        tx, rx = wire(step.get("tx_hex")), wire(step.get("rx_hex"))
        require(len(tx) in (8, 13) and tx[0] == address and wire_crc(tx) == 0, "invalid request")
        fc, reg = tx[1], int.from_bytes(tx[2:4], "big")
        require(fc == step.get("function") and reg == step.get("reg"), "request differs from step")
        replied = (step.get("qualified") is True and step.get("response_confirmed") is True and len(rx) >= 5 and
                   rx[0] == address and rx[1] in (fc, fc | 0x80) and wire_crc(rx) == 0 and
                   step.get("tx_accepted") == len(tx))
        if replied:
            lo, hi = step.get("earliest_us"), step.get("latest_us")
            require(type(lo) is int and type(hi) is int and last <= lo <= hi, "unordered reply interval")
            last = hi
        if fc == 3:
            count = int.from_bytes(tx[4:6], "big")
            require(len(tx) == 8 and reads < 2 * len(windows) and (reg, count) == windows[reads % len(windows)] and
                    step.get("count") == count and (reads < len(windows)) is (not written), "unexpected read window")
            if replied and rx[1] == 3 and len(rx) == 5 + 2 * count and rx[2] == 2 * count:
                (prior if reads < len(windows) else readback).update(
                    {reg + i: int.from_bytes(rx[3 + 2 * i:5 + 2 * i], "big") for i in range(count)})
            reads += 1
            continue
        require(not read_only and reads == len(windows) and reg not in written, "write outside the edit phase")
        if fc == 16:
            require((reg, 2) in layout and len(tx) == 13 and tx[4:7] == bytes((0, 2, 4)), "unexpected pair write")
            words = [int.from_bytes(tx[7:9], "big"), int.from_bytes(tx[9:11], "big")]
        else:
            require(fc == 6 and (reg, 1) in layout, "unexpected scalar write")
            words = [int.from_bytes(tx[4:6], "big")]
            # Only the save word: never factory restore 0x0100 or clear alarm 0x0300.
            require(kind != "save" or words == [SAVE_COMMAND], "save writes another command")
            require(not ends_at_write or len(steps) == len(windows) + 1, "serial or save continues after its write")
        execution = step.get("execution")
        if execution == "acknowledged":
            require(replied and len(rx) == 8 and rx[:6] == tx[:6], "wrong write echo")
        elif execution == "rejected":
            require(replied and len(rx) == 5 and rx[1] == fc | 0x80 and rx[2] in (1, 2, 3, 4), "invalid rejection")
        else:
            require(execution in ("not_transmitted", "unknown"), "invalid write execution")
        written[reg] = (words, execution)
    prior_known, readback_known = item.get("prior_known"), item.get("readback_known")
    total = sum(count for _, count in layout)
    require(type(prior_known) is bool and type(readback_known) is bool and
            (not prior_known or len(prior) == total) and (not readback_known or len(readback) == total),
            "known words without replies")
    changed = acknowledged = 0
    unknown = False
    for (reg, count), field in zip(layout, fields):
        span = range(reg, reg + count)
        require(field.get("prior") == ([prior[r] for r in span] if prior_known else []) and
                field.get("readback") == ([readback[r] for r in span] if readback_known else []),
                "field words differ from replies")
        desired = field.get("desired")
        require(("desired" not in field) if read_only else
                (isinstance(desired, list) and len(desired) == count and
                 all(type(w) is int and 0 <= w <= 0xFFFF for w in desired)), "invalid desired words")
        # A save has no prior read: its one field is always a change.
        require(field.get("changed") is (not read_only and (kind == "save" or (prior_known and field["prior"] != desired))),
                "wrong change flag")
        execution = field.get("execution")
        if reg in written:
            require(field["changed"] and written[reg] == (desired, execution), "write differs from its field")
        else:
            require(execution == "not_transmitted" or (execution == "unknown" and outcome != "observed"),
                    "unwritten field claims execution")
        changed += field["changed"]
        acknowledged += execution == "acknowledged"
        unknown |= execution == "unknown"
    if unknown:
        effect = "unknown"
    elif not read_only and prior_known and not changed:
        effect = "unchanged"
    elif not acknowledged:
        effect = "not_written"
    elif acknowledged < changed:
        effect = "partial"
    else:
        effect = "verified" if readback_known and all(f["readback"] == f["desired"] for f in fields) else "written"
    require(item.get("effect") == effect, "effect differs from field evidence")
    if outcome == "observed":
        require(prior_known and effect in (("not_written",) if read_only else ("unchanged", "verified")),
                "observed path without verified words")
    if outcome == "acknowledged":
        require(effect == "written" and prior_known is (kind == "serial") and not readback_known,
                "acknowledged serial or save without its write")
    # An I/O or serial refusal follows the complete prior read and precedes every write.
    check = item.get("check")
    require(check in SETTINGS_CHECKS and (check != "none") is (
        kind in ("inputs", "outputs", "serial") and not read_only and prior_known and not written and
        outcome == "reply_error") and (check != "serial_source" or kind == "serial") and
        (kind != "serial" or check in ("none", "serial_source")), "invalid settings check")
    if kind in ("serial", "save"):
        check_serial_extras(item, kind, read_only, fields)
    require(item.get("reference_may_have_changed") is (
        kind == "direction" and any(f.get("execution") in ("acknowledged", "unknown") for f in fields)),
        "reference change differs from write evidence")
    words = readback if readback_known else prior
    base = layout[0][0]
    if kind == "policy":
        value = ({"busy_policy": "ignore" if words.get(38) else "interrupt",
                  "coordinate": "absolute" if words.get(74) else "relative"}
                 if prior_known and words[38] <= 1 and words[74] <= 1 else None)
    elif kind == "position" and prior_known:
        value = {"target": signed32(words[base], words[base + 1]), "rpm": words[base + 2],
                 "acceleration_ms": words[base + 3], "deceleration_ms": words[base + 4]}
        value = value if value["rpm"] <= 3000 and max(words[base + 3], words[base + 4]) <= 2000 else None
    elif kind == "homing" and prior_known:
        value = {"method": words[0x40], "search_rpm": words[0x41], "creep_rpm": words[0x42], "ramp_ms": words[0x43],
                 "offset": signed32(words[0x44], words[0x45])}
        value = (value if words[0x40] in HOME_METHODS and max(words[0x41], words[0x42]) <= 3000 and
                 words[0x43] <= 2000 else None)
    elif kind == "soft_limits" and prior_known:
        # Stored limits are published as read, even when reversed.
        positive, negative = signed32(words[0x46], words[0x47]), signed32(words[0x48], words[0x49])
        value = ({"limit_stop": "emergency" if words[0x24] else "stop", "enabled": words[0x25] == 1,
                  "positive": positive, "negative": negative, "ordered": positive >= negative}
                 if words[0x24] <= 1 and words[0x25] <= 1 else None)
    elif kind == "inputs" and prior_known:
        functions = [words[0x11 + i] for i in range(5)]
        value = ({"normally_closed": words[0x10] & 0x1F, "functions": functions}
                 if reviewed_functions(functions, INPUT_FUNCTIONS) else None)
    elif kind == "input_filter" and prior_known:
        value = {"filter": words[0x1A]} if words[0x1A] <= 1024 else None
    elif kind == "outputs" and prior_known:
        functions = [words[0x1C], words[0x1D]]
        value = ({"normally_closed": words[0x1B] & 3, "functions": functions, "forced": words[0x1F]}
                 if reviewed_functions(functions, OUTPUT_FUNCTIONS) and words[0x1F] <= 3 else None)
    elif kind == "direction" and prior_known:
        value = ({"reversed": words[0x22] == 1, "subdivision": words[0x23]}
                 if words[0x22] <= 1 and 400 <= words[0x23] <= 51200 else None)
    elif kind == "serial" and prior_known:
        word = words[layout[0][0]]
        value = {"stored": word} if word <= (254 if serial_field == "address" else 3) else None
    elif kind == "speed" and prior_known:
        rpm = words[base] - (0x10000 if words[base] & 0x8000 else 0)
        value = {"rpm": rpm, "acceleration_ms": words[base + 1], "deceleration_ms": words[base + 2]}
        value = value if abs(rpm) <= 3000 and max(words[base + 1], words[base + 2]) <= 2000 else None
    else:
        value = None
    known = outcome == "observed" and value is not None
    require(item.get("value_known") is known and (not known or all(item.get(k) == v for k, v in value.items())),
            "typed value differs from replies")


HOME_STEPS = {"config": (3, 0x40, 6), "inputs": (3, 0x10, 6), "state": (3, 4, 7), "start": (6, 0x4E, 1), "poll": (3, 4, 7)}


def check_home(item, pending):
    """Match a native home start to its frames: one start word, fresh homed evidence and the stop obligation."""
    def require(ok, message):
        if not ok:
            raise BenchError("tl57 home: " + message)

    def wire(value):
        require(isinstance(value, str) and re.fullmatch(r"(?:[a-fA-F0-9]{2}){0,23}", value), "invalid wire hex")
        return bytes.fromhex(value)

    address, method, loop = (item.get(k) for k in ("address", "method", "loop"))
    require(item.get("profile") == PROFILE and item.get("pending") is pending and type(address) is int and
            1 <= address <= 247 and item.get("home_kind") == "start" and method in HOME_METHODS and loop in ("open", "closed", "unknown") and
            type(item.get("max_polls")) is int and 1 <= item["max_polls"] <= 200, "invalid target or record")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending" and "steps" not in item, "invalid pending home")
        return
    moves = method != 35
    steps, outcome, stale, completed = (item.get(k) for k in ("steps", "outcome", "stale", "completed"))
    require(isinstance(steps, list) and all(isinstance(s, dict) for s in steps) and type(stale) is bool and
            completed is (outcome == "observed") and item.get("ok") is (completed and not stale), "invalid terminal state")
    order = ["config"] + (["inputs"] if moves else []) + ["state", "start", "poll"]
    require([s.get("phase") for s in steps] == order[:len(steps)], "steps out of order")
    replies, last = {}, 0
    for step in steps:
        tx, rx = wire(step.get("tx_hex")), wire(step.get("rx_hex"))
        fc, reg, count = HOME_STEPS[step["phase"]]
        require(len(tx) == 8 and tx[0] == address and wire_crc(tx) == 0 and tx[1] == fc and
                int.from_bytes(tx[2:4], "big") == reg and tx[4:6] == (count if fc == 3 else 0x10).to_bytes(2, "big") and
                (step.get("function"), step.get("reg"), step.get("count")) == (fc, reg, count), "unexpected request")
        replied = (step.get("qualified") is True and step.get("response_confirmed") is True and len(rx) >= 5 and
                   rx[0] == address and rx[1] in (fc, fc | 0x80) and wire_crc(rx) == 0 and
                   step.get("tx_accepted") == len(tx))
        if replied:
            lo, hi = step.get("earliest_us"), step.get("latest_us")
            require(type(lo) is int and type(hi) is int and last <= lo <= hi, "unordered reply interval")
            last = hi
        execution = step.get("execution")
        if fc == 3:
            require(execution == "not_transmitted", "read claims execution")
            if replied and rx[1] == 3 and len(rx) == 5 + 2 * count and rx[2] == 2 * count:
                replies[step["phase"]] = [int.from_bytes(rx[3 + 2 * i:5 + 2 * i], "big") for i in range(count)]
        elif execution == "acknowledged":
            require(replied and rx == tx, "wrong start echo")
        elif execution == "rejected":
            require(replied and len(rx) == 5 and rx[1] == 0x86 and rx[2] in (1, 2, 3, 4), "invalid rejection")
        else:
            require(execution in ("not_transmitted", "unknown"), "invalid start execution")
    trigger = steps[order.index("start")]["execution"] if len(steps) > order.index("start") else "not_transmitted"
    started = trigger in ("acknowledged", "unknown")
    config = item.get("config")
    require(item.get("execution") == trigger and item.get("coordinate_may_have_changed") is started,
            "start execution differs from its step")
    require(config in ([], replies.get("config")) and item.get("inputs") in ([], replies.get("inputs")) and
            (moves or item.get("inputs") == []), "words differ from replies")
    poll = replies.get("poll")
    if completed:
        require(trigger == "acknowledged" and poll is not None and poll[0] & 2 and not poll[0] & 0x0C and
                not poll[1] and not poll[6] and item.get("homed_low_observed") is True and
                (moves or poll[4] == poll[5] == 0), "completion without fresh homed evidence")
    require(item.get("needs_stop") is (moves and started and not completed and item.get("settled_stop_id") == 0),
            "stop obligation differs from the start")
    reference = item.get("reference_generation")
    zero = (not moves and completed and trigger == "acknowledged" and config[4:6] == [0, 0] and loop == "open" and
            not stale and type(reference) is int and reference not in (0, item.get("configuration_generation")))
    require(item.get("native_zero_reference") is zero, "native zero without its evidence")


def traffic_window(function, first, count, request):
    if function == 3:
        return any(start <= first and first + count <= start + size for start, size in access.FC03)
    if function == 16:
        return (first, count) in access.FC10
    value = int.from_bytes(request[4:6], "big")
    return function == 6 and (first in access.SETTINGS or value in access.SPECIAL.get(first, ()))
