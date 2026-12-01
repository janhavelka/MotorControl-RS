"""Check evidence from the non-changing LC57BK probe."""
import re

from _bench_evidence import BenchError, wire_crc

PROFILE = "lichuan_lc57bk_rs485"
COMMAND = "lc57-probe"
READ_PLANS = {
    "config": ((0x0008, 1), (0x0010, 8), (0x001E, 11), (0x0300, 1), (0x2413, 2)),
    "state": ((0x0015, 1), (0x030B, 1), (0x030D, 1), (0x0312, 4), (0x0317, 1), (0x0319, 1), (0x2401, 1), (0x2403, 1)),
    "jog": ((0x2409, 3),),
    "home": ((0x240C, 7),),
}


def check_cached_probe(value):
    if not isinstance(value, dict) or type(value.get("known")) is not bool or type(value.get("responsive")) is not bool:
        raise BenchError("lc57 probe: invalid cached status")
    for key, maximum in (("address", 247), ("generation", 0xFFFFFFFF), ("operation_id", 0xFFFFFFFF)):
        if type(value.get(key)) is not int or not 0 <= value[key] <= maximum or bool(value[key]) != value["known"]:
            raise BenchError("lc57 probe: invalid cached " + key)
    if value["responsive"] and not value["known"]:
        raise BenchError("lc57 probe: unknown cache claims a responder")


def check_probe(item, address, pending):
    def require(condition, message):
        if not condition:
            raise BenchError("lc57 probe: " + message)

    def bounded(value, high):
        return type(value) is int and 0 <= value <= high

    require(item.get("profile") == PROFILE and item.get("pending") is pending, "wrong family or lifecycle")
    target = item.get("address")
    require(bounded(target, 247) and target and address in (None, target), "wrong address")
    serial = item.get("host_serial")
    require(isinstance(serial, dict) and serial.get("known") is True
            and serial.get("baud") in (9600, 19200, 38400) and serial.get("format") == "8N1",
            "tuple outside the admitted probe policy")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending" and "raw_subdivision" not in item,
                "pending operation publishes a terminal result")
        return
    require(item.get("first") == 16 and item.get("count") == 1 and
            item.get("exact_model_confirmed") is False and item.get("manufacturer_confirmed") is False,
            "incorrect query or identity claim")
    outcome, execution, status = (item.get(key) for key in ("outcome", "execution", "status"))
    require(outcome in ("responder", "exception", "malformed", "mismatch", "no_response", "cancelled",
                        "deadline", "transport_error", "timing_unqualified") and
            execution in ("not_transmitted", "acknowledged", "rejected", "unknown"), "invalid disposition")
    require(type(item.get("stale")) is bool and item.get("ok") is (outcome == "responder" and not item["stale"]),
            "success inconsistent with observation")
    require(item.get("owner_outcome") in ("success", "device_rejected", "checked_exception", "invalid_reply",
                                         "queue_expired", "dispatch_expired", "transport", "cancelled")
            and item.get("cancellation") in ("none", "request", "generation", "recovery"),
            "unknown owner disposition")
    raw_hex = item.get("rx_hex")
    require(isinstance(raw_hex, str) and re.fullmatch(r"(?:[a-fA-F0-9]{2}){0,7}", raw_hex), "invalid retained bytes")
    raw = bytes.fromhex(raw_hex)
    received = item.get("received_length")
    require(bounded(received, 65535) and len(raw) == min(received, 7) and bounded(item.get("tx_accepted"), 8),
            "bad frame lengths")
    checked = outcome in ("responder", "exception")
    require(item.get("confidence") == ("responder_only" if checked else "none"), "excess confidence")
    require("raw_subdivision" in item and (outcome == "responder" or item["raw_subdivision"] is None),
            "unexpected subdivision")
    if checked:
        require(raw and raw[0] == target and wire_crc(raw) == 0 and item["tx_accepted"] == 8
                and item.get("reason") == "FRAME" and item.get("timing_qualified") is True,
                "missing checked reply to this request")
    if outcome == "responder":
        require(received == 7 and raw[1:3] == b"\x03\x02" and status == "OK" and item.get("frame_error") == 0
                and item["owner_outcome"] == "success"
                and execution in ("acknowledged", "unknown") and bounded(item["raw_subdivision"], 65535)
                and item["raw_subdivision"] == int.from_bytes(raw[3:5], "big"), "wrong checked word")
    elif outcome == "exception":
        require(received == 5 and raw[1] == 0x83 and raw[2] == item.get("detail") and status == "EXCEPTION"
                and item["owner_outcome"] == ("device_rejected" if raw[2] in (2, 3, 4) else "checked_exception")
                and item.get("frame_error") == 10 and (execution == "unknown" or
                execution == "rejected" and raw[2] in (2, 3, 4)), "exception is uncorrelated or overclaims rejection")
    else:
        require(execution in ("not_transmitted", "unknown"), "failed exchange asserts execution")


def check_read(item, pending):
    """Validate a retained typed read, including the bounded original exchange."""
    def require(condition, message):
        if not condition:
            raise BenchError("lc57 read: " + message)

    def bounded(value, high):
        return type(value) is int and 0 <= value <= high

    target, kind = item.get("address"), item.get("read_kind")
    require(item.get("profile") == PROFILE and item.get("pending") is pending
            and bounded(target, 247) and target, "wrong family, address or lifecycle")
    require(all(bounded(item.get(name), 0xFFFFFFFF) and item[name]
                for name in ("binding_generation", "configuration_generation")), "missing binding")
    serial = item.get("host_serial")
    require(isinstance(serial, dict) and serial.get("known") is True
            and serial.get("baud") in (9600, 19200, 38400) and serial.get("format") == "8N1",
            "tuple outside the admitted read policy")
    require(isinstance(kind, str) and (kind in READ_PLANS or kind == "segment"), "unknown read kind")
    typed = ("raw_subdivision", "raw_status_2401", "status_flags", "target_raw", "raw_speed", "home_position_raw")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending" and "steps" not in item
                and not any(name in item for name in typed), "pending result has terminal evidence")
        return
    done, steps, stale, outcome = (item.get(name) for name in ("completed_steps", "steps", "stale", "outcome"))
    require(isinstance(steps, list) and bounded(done, 8) and done <= len(steps) <= done + 1
            and type(stale) is bool and outcome in ("success", "reply_error", "transport_error", "cancelled",
                                                   "deadline", "timing_unqualified"),
            "invalid sequence disposition")
    ok = outcome == "success" and not stale
    require(item.get("ok") is ok, "success disagrees with stale or failed evidence")
    if not ok:
        require(not any(name in item for name in typed), "failed read published typed values")
    if kind == "segment":
        segment = item.get("segment")
        if ok:
            require(bounded(segment, 7), "invalid segment")
        elif steps and isinstance(steps[0], dict) and bounded(steps[0].get("first"), 0x2638):
            first = steps[0]["first"]
            require(first >= 0x2600 and (first - 0x2600) % 8 == 0, "segment read crosses its stride")
            segment = (first - 0x2600) // 8
        else:
            segment = 0
        plan = ((0x2600 + 8 * segment, 7),)
    else:
        plan = READ_PLANS[kind]
    require(len(steps) <= len(plan) and (outcome != "success" or done == len(plan)), "wrong plan length")
    for index, (step, (first, count)) in enumerate(zip(steps, plan)):
        require(isinstance(step, dict) and step.get("first") == first and step.get("count") == count,
                "wrong register window")
        raw_hex, received = step.get("rx_hex"), step.get("received_length")
        require(isinstance(raw_hex, str) and re.fullmatch(r"(?:[a-fA-F0-9]{2}){0,27}", raw_hex)
                and bounded(received, 65535) and len(raw_hex) == 2 * min(received, 27)
                and bounded(step.get("tx_accepted"), 8), "invalid captured frame bounds")
        if index < done:
            raw = bytes.fromhex(raw_hex)
            clocks = [step.get(key) for key in ("eligible_us", "earliest_us", "latest_us")]
            require(step.get("status") == "OK" and step.get("qualified") is True
                    and step.get("response_confirmed") is True and step["tx_accepted"] == 8
                    and all(bounded(value, 0xFFFFFFFFFFFFFFFF) for value in clocks)
                    and clocks == sorted(clocks) and len(raw) == 5 + 2 * count
                    and raw[:3] == bytes((target, 3, 2 * count)) and wire_crc(raw) == 0,
                    "completed step lacks checked reply evidence")
    if ok and kind == "state":
        qualified = item.get("status_word_qualified")
        require(type(qualified) is bool and qualified == ("status_flags" in item)
                and item.get("measured_position_known") is False
                and item.get("encoder_feedback_selected") is (item.get("variant") == "rc" and item.get("loop_mode") == "closed"),
                "unsupported status or encoder claim")
