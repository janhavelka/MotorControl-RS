"""Check evidence from the non-changing LC57BK probe."""
import re

from _bench_evidence import BenchError, wire_crc

PROFILE = "lichuan_lc57bk_rs485"
COMMAND = "lc57-probe"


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
