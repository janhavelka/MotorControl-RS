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
