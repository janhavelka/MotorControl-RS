"""Check TL57 console observations and passive copied requests."""
import re

from _bench_evidence import BenchError, check_cached_word, check_family_probe, wire_crc
import _bench_tl57_access as access

PROFILE = "lichuan_tl57_rs485"
COMMAND = "tl57-probe"
READ_WINDOWS = {
    "versions": [(1, 2)],
    "state": [(4, 7)],
    "config": [(0x10, 6), (0x1A, 4), (0x1F, 8), (0x28, 1),
               (0x30, 9), (0x40, 11), (0x100, 8), (0x109, 17)],
}


def check_cached_probe(value):
    check_cached_word(value, "raw_version")


def check_probe(item, address, pending):
    check_family_probe(item, address, pending, PROFILE, 1, "raw_version", (9600, 19200, 38400, 115200),
                       ("8N1", "8N2", "8E1", "8O1"), (1, 2, 3, 4), 0)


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
                and item.get("factory_0109") == [words[i] for i in range(0x109, 0x11A)],
                "configuration differs from replies")


def traffic_window(function, first, count, request):
    if function == 3:
        return any(start <= first and first + count <= start + size for start, size in access.FC03)
    if function == 16:
        return (first, count) in access.FC10
    value = int.from_bytes(request[4:6], "big")
    return function == 6 and (first in access.SETTINGS or value in access.SPECIAL.get(first, ()))
