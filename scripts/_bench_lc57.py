"""Validate LC57BK console evidence."""
import re

from _bench_evidence import BenchError, _reply_status, wire_crc

PROFILE = "lichuan_lc57bk_rs485"
COMMAND = "lc57-probe"
SCAN_BAUDS = (9600, 19200, 38400)
READ_PLANS = {
    "config": ((0x0008, 1), (0x0010, 8), (0x001E, 11), (0x0300, 1), (0x2413, 2)),
    "state": ((0x0015, 1), (0x030B, 1), (0x030D, 1), (0x0312, 4), (0x0317, 1), (0x0319, 1), (0x2401, 1), (0x2403, 1)),
    "jog": ((0x2409, 3),),
    "home": ((0x240C, 7),),
}
READ_FIELDS = {
    "config": {"raw_subdivision": 0x0010, "raw_encoder_lines": 0x0013, "raw_loop_mode": 0x0015,
               "raw_default_enable": 0x0008, "home_timeout_ms": 0x0016, "raw_power_on_home": 0x0017,
               "raw_clear_on_enable": 0x001E, "raw_fault_detection_mask": 0x0300, "raw_input_polarity": 0x001F,
               "raw_stop_time": 0x2413, "raw_emergency_stop_time": 0x2414},
    "state": {"raw_loop_mode": 0x0015, "raw_inputs": 0x030B, "raw_outputs": 0x030D, "raw_speed": 0x0317,
              "raw_absolute_speed": 0x0319, "raw_status_2401": 0x2401, "raw_status_2403": 0x2403},
    "jog": {"raw_speed": 0x2409, "acceleration_ms": 0x240A, "deceleration_ms": 0x240B},
    "home": {"raw_method": 0x240C, "search_speed_rpm": 0x240F, "return_speed_rpm": 0x2410,
             "acceleration_ms": 0x2411, "deceleration_ms": 0x2412},
    # Relative to the selected record's seven-word window.
    "segment": {"raw_mode": 0, "speed_rpm": 3, "raw_acceleration_time": 4, "raw_deceleration_time": 5, "raw_delay": 6},
}


def check_cached_probe(value):
    if not isinstance(value, dict) or type(value.get("known")) is not bool or type(value.get("responsive")) is not bool:
        raise BenchError("lc57 probe: invalid cached status")
    for key, maximum in (("address", 247), ("generation", 0xFFFFFFFF), ("operation_id", 0xFFFFFFFF)):
        if type(value.get(key)) is not int or not 0 <= value[key] <= maximum or bool(value[key]) != value["known"]:
            raise BenchError("lc57 probe: invalid cached " + key)
    if value["responsive"] and not value["known"]:
        raise BenchError("lc57 probe: unknown cache claims a responder")
    raw = value.get("raw_subdivision")
    if raw is not None and (type(raw) is not int or not 0 <= raw <= 65535 or not value["responsive"]):
        raise BenchError("lc57 probe: invalid cached subdivision evidence")


def check_scan_finding(finding, evidence, raw):
    """Apply LC57BK interpretation to the shared scan envelope."""
    def require(condition, message):
        if not condition:
            raise BenchError("lc57 discovery: " + message)

    address = finding["target"][1]
    outcome, confidence = finding.get("outcome"), finding.get("confidence")
    require(type(outcome) is int and 1 <= outcome <= 9 and type(confidence) is int and confidence in (0, 1)
            and all(finding.get(key) is False for key in ("manufacturer_confirmed", "exact_model_confirmed", "collision_excluded"))
            and not any(key.startswith(("identity", "raw_model")) for key in finding), "invalid confidence or identity claim")
    require(evidence["attempted_us"] == finding["started_us"], "attempt time differs")
    checked = evidence["event"] == 0 and evidence["qualified"] and evidence["latest_us"] <= finding["deadline_us"]
    execution = "unknown" if evidence["tx_accepted"] or evidence["execution_unknown"] else "not_transmitted"
    expected_subdivision = None
    if checked:
        require(evidence["tx_accepted"] == 8, "checked reply lacks full request")
        status, detail, error = _reply_status(raw, evidence["received_length"], address, 3, 7)
        require((evidence["status"], evidence["detail"], evidence["frame_error"]) == (status, detail, error), "checked reply differs from wire bytes")
        expected_outcome = 1 if status == "OK" else 2 if status == "EXCEPTION" else 4 if error == 3 else 3
        require(outcome == expected_outcome, "checked reply has wrong outcome")
        if outcome == 1:
            expected_subdivision = int.from_bytes(raw[3:5], "big")
            if not evidence["execution_unknown"]:
                execution = "acknowledged"
        if outcome == 2 and not evidence["execution_unknown"] and detail in (2, 3, 4):
            execution = "rejected"
    elif evidence["event"] == 0:
        detail = 10 if evidence["qualified"] else 13
        require((evidence["status"], evidence["detail"], evidence["frame_error"]) == ("ILLEGAL_VALUE", detail, 0)
                and outcome == (7 if evidence["qualified"] else 9), "late or unqualified frame was promoted")
    elif evidence["event"] == 2:
        require(outcome == 6, "cancelled finding has wrong outcome")
    elif evidence["event"] == 3:
        require(evidence["delivered_us"] >= finding["deadline_us"] and outcome == (7 if raw else 5), "invalid deadline outcome")
    require(confidence == int(outcome in (1, 2)) and (outcome not in (1, 2) or checked)
            and finding.get("execution") == execution, "invalid responsiveness or execution")
    word = finding.get("raw_subdivision")
    require("raw_subdivision" in finding and (word is None if expected_subdivision is None else
            type(word) is int and word == expected_subdivision), "subdivision differs from checked reply")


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
    typed = set().union(*READ_FIELDS.values(), ("segment", "status_flags", "target_raw", "home_position_raw",
                        "commanded_position_raw", "feedback_position_raw", "status_word_qualified", "encoder_feedback_selected",
                        "measured_position_known", "variant", "loop_mode", "subdivision_in_documented_range",
                        "encoder_lines_in_documented_range", "default_enable", "power_on_home", "clear_on_enable", "inputs",
                        "relative", "successor", "automatic_successor"))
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
    words = {}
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
                    and clocks == sorted(clocks) and received == 5 + 2 * count
                    and raw[:3] == bytes((target, 3, 2 * count)) and wire_crc(raw) == 0,
                    "completed step lacks checked reply evidence")
            for offset in range(count):
                start = 3 + 2 * offset
                words[first + offset] = int.from_bytes(raw[start:start + 2], "big")
    if not ok:
        return
    base = plan[0][0] if kind == "segment" else 0
    for field, reg in READ_FIELDS[kind].items():
        require(type(item.get(field)) is int and item[field] == words[base + reg], f"{field} differs from checked reply")

    def check_pair(field, reg):
        low, high = words[reg], words[reg + 1]
        pair = item.get(field)
        require(isinstance(pair, dict) and all(type(value) is int for value in pair.values()) and
                pair == {"low": low, "high": high, "bits": (high << 16) | low},
                f"{field} differs from its checked word pair")

    if kind in ("config", "state"):
        require(item.get("loop_mode") == {0: "open", 1: "closed"}.get(words[0x0015], "unknown"),
                "loop mode differs from the checked word")
    if kind == "config":
        require(item.get("subdivision_in_documented_range") is (200 <= words[0x0010] <= 60000) and
                item.get("encoder_lines_in_documented_range") is (1000 <= words[0x0013] <= 30000),
                "scale range differs from checked words")
        for field, reg in (("default_enable", 8), ("power_on_home", 0x17), ("clear_on_enable", 0x1E)):
            require(field in item and item[field] is {0: False, 1: True}.get(words[reg]), "invalid binary setting")
        inputs = item.get("inputs")
        require(isinstance(inputs, list) and len(inputs) == 4, "four input assignments required")
        for i, entry in enumerate(inputs):
            fn = words[0x22 + 2 * i]
            require(isinstance(entry, dict) and type(entry.get("raw_function")) is int and entry["raw_function"] == fn and
                    entry.get("function_documented") is (32 <= fn <= 42 or fn in (44, 45)) and
                    entry.get("polarity") == ("normally_open" if words[0x1F] & (1 << i) else "normally_closed"),
                    "input assignment differs from checked configuration")
    elif kind == "state":
        qualified = item.get("status_word_qualified")
        status = words[0x2401]
        check_pair("commanded_position_raw", 0x0312)
        check_pair("feedback_position_raw", 0x0314)
        require(type(qualified) is bool and qualified == ("status_flags" in item)
                and item.get("variant") in ("r", "rc", "undeclared")
                and item.get("measured_position_known") is False
                and item.get("encoder_feedback_selected") is (item.get("variant") == "rc" and item.get("loop_mode") == "closed"),
                "unsupported status or encoder claim")
        if qualified:
            flags = item["status_flags"]
            names = ("ready", "alarm", "position_complete_bit", "home_complete_bit", "speed_reached", "limit")
            require(isinstance(flags, dict) and set(flags) == set(names) and
                    all(flags[name] is bool(status & (1 << bit)) for bit, name in enumerate(names)),
                    "status flags differ from the qualified word")
    elif kind == "segment":
        check_pair("target_raw", base + 1)
        mode = words[base]
        require(item.get("relative") is bool(mode & 0x80) and item.get("automatic_successor") is bool(mode & 0x8000)
                and type(item.get("successor")) is int and item["successor"] == (mode >> 8) & 7,
                "segment flags differ from the checked mode")
    elif kind == "home":
        check_pair("home_position_raw", 0x240D)


def check_write_disposition(step, address, function, reg, reply_word, tx_length, deadline, require):
    execution = step["execution"]
    if execution == "not_transmitted":
        require(step["tx_accepted"] == 0, "accepted bytes contradict an unsent write")
    if execution not in ("acknowledged", "rejected"):
        return
    earliest, latest = step.get("earliest_us"), step.get("latest_us")
    require(step["tx_accepted"] == tx_length and
            all(step.get(key) is True for key in ("tx_complete", "qualified", "response_confirmed")) and
            type(earliest) is int and type(latest) is int and 0 <= earliest <= latest <= deadline,
            "write lacks an attributed response within its deadline")
    raw = bytes.fromhex(step["rx_hex"])
    status, detail, _ = _reply_status(raw, step["received_length"], address, function, 8, (reg, reply_word))
    require((step.get("status"), step.get("detail")) == (status, detail) and
            (status == "OK" if execution == "acknowledged" else status == "EXCEPTION" and detail in (2, 3, 4)),
            "write disposition does not match the retained reply")


def check_action(item, pending):
    """Validate retained action evidence without treating an echo as completion."""
    def require(condition, message):
        if not condition:
            raise BenchError("lc57 action: " + message)

    def bounded(value, high):
        return type(value) is int and 0 <= value <= high

    plans = {
        "emergency_stop": ((0x2402, 0x40, True),),
        "normal_stop": ((0x2402, 0, True),),
        "pause": ((0x2402, 0x80, True),),
        "position_zero": ((0x2402, 0x21, True),),
        "alarm_reset": ((0x0008, 0, False), (0x001E, 0, False), (0x0008, 0, True), (0x0008, 1, True), (0x2401, 0, False)),
    }
    kind, address = item.get("action_kind"), item.get("address")
    require(item.get("profile") == PROFILE and item.get("pending") is pending
            and bounded(address, 247) and address and isinstance(kind, str) and kind in plans,
            "wrong family, address, kind or lifecycle")
    if kind in ("pause", "normal_stop"):
        interrupted = item.get("interrupted_operation_id")
        require(bounded(interrupted, 0xFFFFFFFF) and interrupted
                and interrupted != item.get("operation_id"), "missing owned-motion correlation")
    for key in ("binding_generation", "configuration_generation"):
        require(bounded(item.get(key), 0xFFFFFFFF) and item[key], "missing binding")
    dispatch, deadline = item.get("dispatch_deadline_us"), item.get("deadline_us")
    require(bounded(dispatch, 0xFFFFFFFFFFFFFFFF) and bounded(deadline, 0xFFFFFFFFFFFFFFFF)
            and 0 < dispatch <= deadline, "invalid deadline bounds")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending" and "steps" not in item
                and "execution" not in item, "pending action publishes execution")
        return
    require(item.get("completion") == "not_observed" and type(item.get("stale")) is bool,
            "unsupported completion claim")
    execution_names = ("not_transmitted", "acknowledged", "rejected", "unknown")
    outcome = item.get("outcome")
    require(outcome in ("acknowledged", "reply_error", "transport_error", "cancelled", "deadline",
                       "timing_unqualified", "unconfirmed_response") and item.get("execution") in execution_names
            and item.get("ok") is (outcome == "acknowledged" and not item["stale"]), "invalid action disposition")
    steps = item.get("steps")
    require(isinstance(steps, list) and len(steps) <= len(plans[kind]), "wrong action plan length")
    acked = 0
    for step, (reg, value, write) in zip(steps, plans[kind]):
        require(isinstance(step, dict) and step.get("reg") == reg and step.get("value") == value
                and step.get("write") is write, "wrong command word or register")
        raw_hex, received = step.get("rx_hex"), step.get("received_length")
        require(isinstance(raw_hex, str) and re.fullmatch(r"(?:[a-fA-F0-9]{2}){0,8}", raw_hex)
                and bounded(received, 65535) and len(raw_hex) == 2 * min(received, 8)
                and bounded(step.get("tx_accepted"), 8) and step.get("execution") in execution_names,
                "invalid frame or execution evidence")
        if write:
            check_write_disposition(step, address, 6, reg, value, 8, deadline, require)
            acked += step["execution"] == "acknowledged"
        else:
            require(step["execution"] == "not_transmitted", "read step claims a write disposition")
    require(item.get("acknowledged_writes") == acked and
            (outcome != "acknowledged" or (item["execution"] == "acknowledged" and
                                           acked == (2 if kind == "alarm_reset" else 1))), "wrong write disposition")
    if kind == "position_zero":
        before, after = (item.get(f"coordinate_generation_{suffix}") for suffix in ("before", "after"))
        changed = item.get("coordinate_may_have_changed")
        require(type(changed) is bool and bounded(before, 0xFFFFFFFF) and bounded(after, 0xFFFFFFFF)
                and before and after == before + int(changed), "wrong coordinate invalidation")


def check_motion_writes(item, execution_states, plan, require):
    """Validate the retained FC10/FC06 replies in wire order."""
    def bounded(value, low, high):
        return type(value) is int and low <= value <= high

    writes = item.get("writes")
    require(isinstance(writes, list) and len(writes) == len(plan), "missing write evidence")
    for step, execution, (function, first, count, value, tx_length) in zip(writes, execution_states, plan):
        if step is None:
            require(execution == "not_transmitted" or (execution == "unknown" and item["outcome"] == "reply_error"),
                    "write disposition lacks evidence")
            continue
        require(isinstance(step, dict) and (step.get("function"), step.get("first"), step.get("count"), step.get("value"))
                == (function, first, count, value) and step.get("execution") == execution,
                "write evidence mismatches the planned request")
        raw_hex, received = step.get("rx_hex"), step.get("received_length")
        require(isinstance(raw_hex, str) and re.fullmatch(r"(?:[a-fA-F0-9]{2}){0,8}", raw_hex)
                and bounded(received, 0, 65535) and len(raw_hex) == 2 * min(received, 8)
                and bounded(step.get("tx_accepted"), 0, tx_length), "invalid write frame or transfer length")
        check_write_disposition(step, item["address"], function, first, count if function == 16 else value,
                                tx_length, item["deadline_us"], require)


def check_position(item, pending):
    """Keep retained segment writes, trigger execution and completion distinct."""
    def require(condition, message):
        if not condition:
            raise BenchError("lc57 position: " + message)

    def bounded(value, low, high):
        return type(value) is int and low <= value <= high

    kind, policy, address, slot = (item.get(field) for field in
                                   ("position_kind", "completion_policy", "address", "segment"))
    require(item.get("profile") == PROFILE and item.get("pending") is pending
            and bounded(address, 1, 247) and bounded(slot, 0, 7), "wrong family, address, slot or lifecycle")
    require((kind in ("native", "stored") and policy in ("acknowledged", "native_complete")) or
            (kind == "common" and policy in ("native_complete", "target_arrival")), "invalid completion contract")
    require(all(bounded(item.get(key), 1, 0xFFFFFFFF)
                for key in ("binding_generation", "configuration_generation", "coordinate_generation"))
            and bounded(item.get("deadline_us"), 1, 0xFFFFFFFFFFFFFFFF), "invalid binding or deadline")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending"
                and "execution" not in item and "completion" not in item,
                "pending operation publishes terminal evidence")
        return

    stored = kind == "stored"
    has_candidate = not stored or item.get("stage_verified") is True
    require(not has_candidate or (bounded(item.get("mode"), 0, 0x0780)
            and (item["mode"] & ~0x0780) == 0 and bounded(item.get("native_target"), 0, 0x7FFFFFFF)
            and bounded(item.get("speed_rpm"), 1, 3000)
            and all(bounded(item.get(key), 1, 32767) for key in ("acceleration_ms", "deceleration_ms"))),
            "invalid finite segment")
    execution_names = ("not_transmitted", "acknowledged", "rejected", "unknown")
    setup, clear, start = (item.get(field) for field in ("setup_execution", "clear_execution", "execution"))
    setup_valid = setup == ("not_transmitted" if stored else "acknowledged")
    require(all(value in execution_names for value in (setup, clear, start))
            and (not stored or setup_valid)
            and (clear == "not_transmitted" or setup_valid)
            and (start == "not_transmitted" or clear == "acknowledged"), "invalid write order or disposition")
    verified, delay = (item.get(field) for field in ("stage_verified", "raw_delay"))
    require(type(verified) is bool and (delay is None or bounded(delay, 0, 65535))
            and (not verified or (setup_valid and delay is not None))
            and (clear == "not_transmitted" or verified), "clear lacks verified staging")
    admission_status, admission_word = (item.get(field) for field in ("admission_status_known", "raw_admission_status"))
    require(type(admission_status) is bool and
            (bounded(admission_word, 0, 65535) if admission_status else admission_word is None),
            "invalid admission status")
    post_word, post_low = (item.get(field) for field in ("raw_completion_status", "post_start_complete_low_observed"))
    require((post_word is None or bounded(post_word, 0, 65535)) and type(post_low) is bool
            and (not post_low or post_word is not None), "invalid post-start status evidence")
    outcome, completion, stale = (item.get(field) for field in ("outcome", "completion", "stale"))
    require(type(stale) is bool and outcome in ("acknowledged", "observed", "reply_error", "transport_error",
                                                 "cancelled", "deadline", "timing_unqualified",
                                                 "unconfirmed_response", "observation_limit")
            and item.get("ok") is (outcome in ("acknowledged", "observed") and not stale),
            "invalid sequence disposition")
    plan = ((16, 0x2600 + 8 * slot, 6, 0, 21), (6, 0x2402, 1, 0, 8), (6, 0x2402, 1, 0x10 + slot, 8))
    check_motion_writes(item, (setup, clear, start), plan, require)
    if outcome == "observed":
        require(start == "acknowledged" and admission_status and (admission_word & 0x23) == 1
                and post_word is not None and (post_word & 0x26) == 4
                and (post_low or completion == "qualified_endpoint")
                and bounded(item.get("polls"), 1, 64) and
                ((policy == "target_arrival" and completion == "qualified_endpoint") or
                 (policy == "native_complete" and completion in ("native_complete", "qualified_endpoint"))),
                "completion is incompatible with trigger or requested evidence")
        if completion == "qualified_endpoint":
            require(item.get("endpoint_matched") is True and bounded(item.get("endpoint_native"), 0, 0x7FFFFFFF)
                    and item.get("endpoint_source") in ("commanded", "encoder"), "arrival lacks a qualified match")
    elif outcome == "acknowledged":
        require(policy == "acknowledged" and start == "acknowledged" and completion == "unobserved",
                "acknowledgement publishes unsupported completion")
    else:
        require(completion == "unobserved" or
                (completion == "native_complete" and policy == "target_arrival"
                 and start == "acknowledged" and post_low),
                "failed move publishes excessive completion")


def check_velocity(item, pending):
    """Validate timed JOG records without converting an echo or status bit to rest."""
    def require(condition, message):
        if not condition:
            raise BenchError("lc57 jog: " + message)

    def bounded(value, low, high):
        return type(value) is int and low <= value <= high

    address, kind, direction = (item.get(key) for key in ("address", "velocity_kind", "direction"))
    require(item.get("profile") == PROFILE and item.get("pending") is pending
            and bounded(address, 1, 247) and kind in ("native", "common", "stored_segment")
            and direction in ("positive", "negative"), "wrong family, address, direction or lifecycle")
    segment = kind == "stored_segment"
    if segment:
        slot, rpm = item.get("segment"), item.get("stored_speed_rpm")
        require(bounded(slot, 0, 7) and (rpm is None or bounded(rpm, 0, 65535))
                and item.get("segment_stop_word") == 0x40 and item.get("segment_stop_qualified") is False,
                "invalid stored speed or stop contract")
    duration, due, dispatch, deadline = (item.get(key) for key in
                                          ("duration_us", "stop_due_us", "stop_dispatch_deadline_us", "deadline_us"))
    require(bounded(duration, 1, 0xFFFFFFFF)
            and all(bounded(value, duration, 0xFFFFFFFFFFFFFFFF) for value in (due, dispatch, deadline))
            and due < dispatch < deadline, "invalid timed-stop window")
    require(all(bounded(item.get(key), 1, 0xFFFFFFFF) for key in
                ("binding_generation", "configuration_generation", "coordinate_generation", "poll_interval_us")),
            "invalid binding or observation interval")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending" and
                not any(key in item for key in ("outcome", "completion", "writes")), "pending record has terminal evidence")
        return
    require(bounded(item.get("polls"), 0, 64), "invalid observation count")
    if not segment:
        require(bounded(item.get("speed_word"), 1, 3000)
                and all(bounded(item.get(key), 1, 32767) for key in ("acceleration_ms", "deceleration_ms")),
                "invalid native jog profile")
    outcomes = ("acknowledged", "reply_error", "transport_error", "cancelled", "deadline", "timing_unqualified",
                "unconfirmed_response", "observation_limit")
    outcome, stop_outcome, stale = (item.get(key) for key in ("outcome", "stop_outcome", "stale"))
    require(outcome in outcomes and stop_outcome in ("none", *outcomes)
            and type(stale) is bool and item.get("ok") is (outcome == "acknowledged" and not stale)
            and item.get("completion") == "not_observed", "unsupported terminal claim")
    setup, start, stop = (item.get(key) for key in ("setup_execution", "execution", "stop_execution"))
    executions = ("not_transmitted", "acknowledged", "rejected", "unknown")
    require(all(value in executions for value in (setup, start, stop))
            and (segment or start == "not_transmitted" or setup == "acknowledged")
            and (stop == "not_transmitted" or start in ("acknowledged", "unknown")),
            "invalid setup, start or stop order")
    verified = item.get("stage_verified")
    if segment:
        require(verified is False and setup == "not_transmitted" and
                (start == "not_transmitted" or bounded(rpm, 1, 3000)), "start lacks reviewed stored RPM")
    else:
        require(type(verified) is bool and (not verified or setup == "acknowledged")
                and (start == "not_transmitted" or verified), "start lacks verified setup")
    needs_stop, required, missed = (item.get(key) for key in ("needs_stop", "stop_required", "service_missed"))
    settled = item.get("settled_stop_id")
    require(type(needs_stop) is bool and type(required) is bool and type(missed) is bool
            and bounded(settled, 0, 0xFFFFFFFF)
            and needs_stop == (start in ("acknowledged", "unknown") and stop != "acknowledged")
            and required == (needs_stop and not settled), "invalid stop obligation")
    require((stop_outcome != "acknowledged" or stop == "acknowledged")
            and (stop != "acknowledged" or stop_outcome in ("acknowledged", "cancelled"))
            and (outcome != "acknowledged" or (start == stop == "acknowledged" and not missed)),
            "success lacks attributed start and stop replies")
    admission_status, raw_status, reached = (item.get(key) for key in
                                              ("raw_admission_status", "raw_status", "speed_reached"))
    require(all(value is None or bounded(value, 0, 65535) for value in (admission_status, raw_status))
            and (reached is None or (type(reached) is bool and admission_status is not None
                 and raw_status is not None and reached == bool(raw_status & 0x10))),
            "invalid qualified speed-reached claim")
    offset = slot if segment else 8
    start_word = (0x30 if direction == "positive" else 0x50) + offset
    stop_word = 0x40 if segment else 0
    plan = ((16, 0x2409, 3, 0, 15), (6, 0x2402, 1, start_word, 8), (6, 0x2402, 1, stop_word, 8))
    check_motion_writes(item, (setup, start, stop), plan, require)
    before, recovery, rebound = (item.get(key) for key in ("stop_before_recovery", "recovery", "stop_rebound"))
    require(before is None or (isinstance(before, dict) and bounded(before.get("tx_accepted"), 0, 0)
            and before.get("tx_complete") is False and before.get("execution_unknown") is False),
            "recovered stop already had a possible transmission")
    initial_generation, stop_generation = item["binding_generation"], item.get("stop_binding_generation")
    require(type(rebound) is bool and bounded(stop_generation, initial_generation, 0xFFFFFFFF)
            and rebound == (stop_generation != initial_generation), "invalid stop binding")
    if rebound:
        require(isinstance(recovery, dict) and recovery.get("ok") is True
                and bounded(item.get("recovery_operation_id"), 1, 0xFFFFFFFF)
                and bounded(recovery.get("finished_us"), 0, dispatch - 1), "stop rebound lacks bounded recovery")
        if stop == "acknowledged":
            require(item["writes"][2]["earliest_us"] >= recovery["finished_us"], "stop reply predates recovery")


NATIVE_SETTING_FIELDS = {
    "half-current-time": (0x0002, 0, 15000), "half-current-ratio": (0x0003, 0, 100),
    "motor-identification": (0x0006, 0, 1), "direction-level": (0x0007, 0, 1),
    "subdivision": (0x0010, 200, 60000), "open-current": (0x0011, 1000, 6000),
    "closed-current": (0x0012, 1000, 6000), "encoder-lines": (0x0013, 1000, 30000),
    "loop-mode": (0x0015, 0, 1),
    "current-kp": (0x0009, 50, 5000), "current-ki": (0x000A, 1, 500),
    "position-kp": (0x000B, 10, 5000), "velocity-feedforward": (0x000C, 10, 5000),
    "velocity-kp": (0x000D, 10, 5000), "velocity-ki": (0x000E, 10, 5000),
    "acceleration-feedforward": (0x000F, 10, 5000), "fir-filter": (0x0014, 1, 512),
    "vibration": (0x001A, 0, 1000), "arrival-threshold": (0x001B, 0, 1000),
    **{f"di{i + 1}-polarity": (0x001F, 0, 1, 1 << i) for i in range(4)},
    **{f"di{i + 1}-filter": (0x0021 + 2 * i, 0, 65535) for i in range(4)},
    **{f"di{i + 1}-function": (0x0022 + 2 * i, 32, 45) for i in range(4)},
    **{f"do{i + 1}-polarity": (0x0020, 0, 1, 1 << i) for i in range(2)},
    **{f"do{i + 1}-function": (0x002F + i, 1, 19) for i in range(2)},
    **{f"do{i + 1}-level": (0x2400, 0, 1, 1 << i) for i in range(2)},
    **{f"di{i + 1}-state": (0x030B, 0, 1, 1 << i) for i in range(4)},
    **{f"do{i + 1}-state": (0x030D, 0, 1, 1 << i) for i in range(2)},
    "home-timeout": (0x0016, 0, 65535), "power-on-home": (0x0017, 0, 1),
    "following-error": (0x0019, 1, 60000), "brake-apply-delay": (0x001C, 0, 3000),
    "brake-release-delay": (0x001D, 0, 3000), "clear-alarm-on-enable": (0x001E, 0, 1),
    "fault-detection": (0x0300, 1, 0x608B, 0x608B), "stop-time": (0x2413, 1, 32767),
    "emergency-stop-time": (0x2414, 1, 32767), "default-enable": (0x0008, 0, 1),
    "stored-address": (0x0036, 1, 255),
}


def check_native_setting(item, pending):
    def require(condition, message):
        if not condition:
            raise BenchError("lc57 native setting: " + message)

    def word(value):
        return type(value) is int and 0 <= value <= 65535

    field = item.get("field")
    spec = NATIVE_SETTING_FIELDS.get(field) if isinstance(field, str) else None
    address = item.get("address")
    require(spec and item.get("register") == spec[0] and item.get("count") == 1 and
            item.get("profile") == PROFILE and item.get("pending") is pending and word(address) and 1 <= address <= 247
            and type(item.get("deadline_us")) is int and 0 < item["deadline_us"] <= 0xFFFFFFFFFFFFFFFF,
            "invalid field, binding or lifecycle")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending" and
                not any(key in item for key in ("write", "previous", "readback", "verified")),
                "pending result has terminal evidence")
        return

    read = item["settings_kind"] == "native_read"
    require(read or field != "stored-address", "stored address requires the commissioning sequence")
    candidate, previous, readback = (item.get(key) for key in ("candidate", "previous", "readback"))
    for values in (candidate, previous, readback):
        require(values is None or (isinstance(values, list) and len(values) == 1 and word(values[0])),
                "invalid scalar evidence")
    mask = spec[3] if len(spec) == 4 else 65535

    def interpreted(raw):
        selected = raw & mask
        return int(bool(selected)) if mask in (1, 2, 4, 8) else selected

    def reviewed(value):
        if field.startswith("di") and field.endswith("-function"):
            return value in (*range(32, 43), 44, 45)
        if field.startswith("do") and field.endswith("-function"):
            return value in (1, 2, 4, 8, 16, 17, 18, 19)
        return spec[1] <= value <= spec[2]

    require((candidate is None if read else candidate is not None and reviewed(interpreted(candidate[0]))),
            "invalid native candidate")
    require(read or (not field.endswith("-state") and field != "default-enable"),
            "read-only field has a write candidate")
    write = item.get("write")
    require(write is None or (not read and isinstance(write, dict) and previous is not None),
            "invalid write evidence")
    if not read:
        execution = write.get("execution") if write is not None else "not_transmitted"
        require(execution in ("not_transmitted", "acknowledged", "rejected", "unknown"), "invalid write disposition")
        check_motion_writes(dict(item, writes=[write]), (execution,), ((6, spec[0], 1, candidate[0], 8),), require)
    verified, stale, outcome = (item.get(key) for key in ("verified", "stale", "outcome"))
    require(type(verified) is bool and type(stale) is bool and item.get("ok") is (verified and not stale)
            and outcome in ("observed", "reply_error", "transport_error", "cancelled", "deadline",
                            "timing_unqualified", "unconfirmed_response")
            and verified == (outcome == "observed"), "unsupported settings result")
    require(not verified or (readback is not None and (readback == previous if read else readback == candidate)),
            "missing matching readback")
    if not read and (verified or write is not None):
        require(previous is not None and (candidate[0] & ~mask) == (previous[0] & ~mask),
                "candidate changes bits outside the selected field")
    if not read and readback is not None:
        require(previous is not None and (execution == "acknowledged" or
                (write is None and previous == readback == candidate)), "readback lacks an update or matching prior")
    if readback is not None:
        raw = readback[0]
        value = interpreted(raw)
        require(item.get("raw") == raw and item.get("value") == value and
                item.get("value_known") is reviewed(value), "incorrect native interpretation")
    else:
        require(item.get("value_known") is False and "raw" not in item and "value" not in item, "missing raw provenance")


def check_commissioning(item, pending):
    def require(condition, message):
        if not condition:
            raise BenchError("lc57 commissioning: " + message)

    def bounded(value, low, high):
        return type(value) is int and low <= value <= high

    kind, address, deadline = (item.get(key) for key in ("settings_kind", "address", "deadline_us"))
    reg = {"address": 0x0036, "save": 0x03F0, "factory_restore": 0x03F1}[kind]
    require(item.get("profile") == PROFILE and item.get("pending") is pending and bounded(address, 1, 247)
            and item.get("register") == reg and item.get("count") == 1 and bounded(deadline, 1, 0xFFFFFFFFFFFFFFFF),
            "invalid binding or register")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending" and
                not any(key in item for key in ("write", "verified", "activation_observed", "durability")),
                "pending result has terminal evidence")
        return

    candidate, previous, readback = (item.get(key) for key in ("candidate", "previous", "readback"))
    for words in (candidate, previous, readback):
        require(words is None or (isinstance(words, list) and len(words) == 1 and bounded(words[0], 0, 65535)),
                "invalid retained word")
    write = item.get("write")
    require(write is None or isinstance(write, dict), "invalid write evidence")
    execution = write.get("execution") if write is not None else "not_transmitted"
    require(execution in ("not_transmitted", "acknowledged", "unknown", "rejected"), "unknown write disposition")
    verified, stale, outcome = (item.get(key) for key in ("verified", "stale", "outcome"))
    require(type(verified) is bool and type(stale) is bool and (execution == "not_transmitted" or previous is not None),
            "missing prior or terminal disposition")
    require(outcome in ("acknowledged", "observed", "reply_error", "transport_error", "cancelled", "deadline",
                        "timing_unqualified", "unconfirmed_response"), "unknown outcome")
    if kind != "address":
        require(item.get("prior_register") == 0x0036 and item.get("durability") == "unverified" and
                bounded(item.get("backup_source"), int(kind == "factory_restore"), 0xFFFFFFFF) and
                verified is False and readback is None and candidate == [1] and outcome != "observed" and
                (outcome != "acknowledged" or execution == "acknowledged") and
                item.get("ok") is (outcome == "acknowledged" and not stale), "persistence exceeds acknowledgement")
        value = 1
    else:
        value, eligible, stop = (item.get(key) for key in ("requested_address", "check_eligible_us", "check_deadline_us"))
        require(bounded(value, 1, 247) and value != address and candidate == [value] and
                bounded(stop, deadline, 0xFFFFFFFFFFFFFFFF) and bounded(eligible, 0, 0xFFFFFFFFFFFFFFFF) and
                (execution == "not_transmitted" or previous == [address]), "invalid endpoint or activation budget")
        observed = verified and not stale
        require(outcome != "acknowledged" and verified == (outcome == "observed") and
                item.get("ok") is observed and item.get("activation_observed") is observed and
                item.get("activation_unknown") is (execution in ("acknowledged", "unknown") and not observed),
                "activation claim disagrees with observation")
        check = item.get("check")
        require(check is None or (isinstance(check, dict) and execution == "acknowledged" and check.get("first") == reg
                                  and check.get("count") == 1 and check.get("function") == 3), "unattributed route check")
        if readback is not None:
            raw_hex = check.get("rx_hex") if check else None
            require(check and isinstance(raw_hex, str) and re.fullmatch(r"(?:[a-fA-F0-9]{2}){7}", raw_hex)
                    and check.get("received_length") == 7 and check.get("tx_accepted") == 8 and
                    check.get("status") == "OK" and all(check.get(key) is True for key in ("tx_complete", "response_confirmed", "qualified")) and
                    bounded(check.get("earliest_us"), eligible, stop) and bounded(check.get("latest_us"), check["earliest_us"], stop),
                    "missing timely checked route response")
            raw = bytes.fromhex(raw_hex)
            require(raw[:5] == bytes((value, 3, 2, readback[0] >> 8, readback[0] & 255)) and wire_crc(raw) == 0,
                    "wrong new endpoint or retained word")
        require(not verified or readback == candidate, "no matched route observation")
    check_motion_writes(dict(item, writes=[write]), (execution,), ((6, reg, 1, value, 8),), require)


def check_settings(item, pending):
    """Check stored settings results without promoting an echo to a verified write."""
    if item.get("settings_kind") in ("native_read", "native_set"):
        check_native_setting(item, pending)
        return
    if item.get("settings_kind") in ("address", "save", "factory_restore"):
        check_commissioning(item, pending)
        return

    def require(condition, message):
        if not condition:
            raise BenchError("lc57 settings: " + message)

    def bounded(value, low, high):
        return type(value) is int and low <= value <= high

    address, reg, count, kind = (item.get(key) for key in ("address", "register", "count", "settings_kind"))
    require(item.get("profile") == PROFILE and item.get("pending") is pending and bounded(address, 1, 247)
            and bounded(item.get("deadline_us"), 1, 0xFFFFFFFFFFFFFFFF), "invalid binding or lifecycle")
    require((kind == "segment_input" and count == 1 and reg in range(0x22, 0x29, 2)) or
            (kind == "segment" and count == 7 and reg in range(0x2600, 0x2640, 8)), "invalid settings window")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending" and
                not any(key in item for key in ("write", "previous", "readback", "verified")),
                "pending record has terminal evidence")
        return

    candidate, previous, readback = (item.get(key) for key in ("candidate", "previous", "readback"))
    for words in (candidate, previous, readback):
        require(words is None or (isinstance(words, list) and len(words) == count and
                                  all(bounded(word, 0, 65535) for word in words)), "invalid setting words")
    require(candidate is not None, "missing candidate")
    if kind == "segment":
        require(not candidate[0] & ~0x0780 and candidate[2] <= 0x7FFF and candidate[3] <= 3000 and
                all(1 <= ramp <= 32767 for ramp in candidate[4:6]), "invalid segment candidate")
    else:
        require(candidate[0] in (32, 40, 41, 42), "unreviewed assignment")
    write = item.get("write")
    require(write is None or isinstance(write, dict), "invalid write evidence")
    execution = write.get("execution") if write is not None else "not_transmitted"
    require(execution in ("not_transmitted", "acknowledged", "unknown", "rejected"), "invalid write disposition")
    function, value, length = (6, candidate[0], 8) if count == 1 else (16, 0, 23)
    check_motion_writes(dict(item, writes=[write]), (execution,), ((function, reg, count, value, length),), require)
    outcome, verified, stale = (item.get(key) for key in ("outcome", "verified", "stale"))
    require(outcome in ("observed", "reply_error", "transport_error", "cancelled", "deadline",
                        "timing_unqualified", "unconfirmed_response") and type(stale) is bool
            and type(verified) is bool and verified == (outcome == "observed")
            and item.get("ok") is (verified and not stale), "invalid settings disposition")
    require((execution == "not_transmitted" or previous is not None) and
            (readback is None or (previous is not None and
                                 (execution == "acknowledged" or previous == readback == candidate))) and
            (not verified or readback == candidate), "readback or prior evidence does not support the result")


def check_home(item, pending):
    """Check native homing results, including the limited meaning of Bit3."""
    def require(condition, message):
        if not condition:
            raise BenchError("lc57 home: " + message)

    def bounded(value, low, high):
        return type(value) is int and low <= value <= high

    address, method, policy, travel = (item.get(key) for key in ("address", "method", "home_kind", "post_home_travel"))
    require(item.get("profile") == PROFILE and item.get("pending") is pending and bounded(address, 1, 247)
            and bounded(method, 4, 19) and policy in ("stage", "ack", "detect")
            and travel is bool(method & 2), "invalid method or lifecycle")
    require(bounded(item.get("position_bits"), 0, 0x7FFFFFFF)
            and all(bounded(item.get(key), 0, 3000) for key in ("search_rpm", "low_rpm"))
            and all(bounded(item.get(key), 1, 32767) for key in ("acceleration_ms", "deceleration_ms")),
            "invalid native parameter candidate")
    before = item.get("coordinate_generation")
    require(bounded(before, 1, 0xFFFFFFFF - 1) and bounded(item.get("configuration_generation"), 1, 0xFFFFFFFF - 1)
            and bounded(item.get("deadline_us"), 1, 0xFFFFFFFFFFFFFFFF), "invalid binding or deadline")
    if pending:
        require(item.get("ok") is True and item.get("result") == "pending" and
                not any(key in item for key in ("execution", "detected", "writes")), "pending record has terminal evidence")
        return

    setup, execution = (item.get(key) for key in ("setup_execution", "execution"))
    dispositions = ("not_transmitted", "acknowledged", "unknown", "rejected")
    verified = item.get("stage_verified")
    require(setup in dispositions and execution in dispositions and type(verified) is bool
            and (not verified or setup in ("not_transmitted", "acknowledged"))
            and (execution == "not_transmitted" or (verified and policy != "stage")), "invalid write sequence")
    check_motion_writes(item, (setup, execution), ((16, 0x240C, 7, 0, 23), (6, 0x2402, 1, 0x20, 8)), require)
    loop, timeout, power, mask, raw = (item.get(key) for key in
                                        ("raw_loop_mode", "raw_timeout_ms", "raw_power_on_home", "raw_fault_mask", "raw_status"))
    require(all(word is None or bounded(word, 0, 65535) for word in (loop, timeout, power, mask, raw))
            and (setup == "not_transmitted" or all(word is not None for word in (loop, timeout, power, mask))),
            "invalid or absent preflight evidence")
    outcome, detected, low, stale = (item.get(key) for key in ("outcome", "detected", "home_complete_low_observed", "stale"))
    require(type(detected) is bool and type(low) is bool and type(stale) is bool
            and outcome in ("observed", "acknowledged", "reply_error", "transport_error", "cancelled", "deadline",
                            "timing_unqualified", "unconfirmed_response")
            and item.get("ok") is (outcome in ("observed", "acknowledged") and not stale)
            and item.get("reference_established") is False and item.get("travel_completion_observed") is False,
            "unsupported terminal claim")
    require(bounded(item.get("polls"), 0, 255)
            and (not detected or (policy == "detect" and execution == "acknowledged" and low and item["polls"] >= 2
                                  and raw is not None and (raw & 0x2A) == 8))
            and (outcome != "observed" or (verified and (detected or policy == "stage")))
            and (outcome != "acknowledged" or (policy == "ack" and execution == "acknowledged" and not detected)),
            "detection or acknowledgement lacks evidence")
    after = item.get("coordinate_generation_after")
    invalidated = item.get("coordinate_invalidated")
    settled, required = (item.get(key) for key in ("settled_stop_id", "stop_required"))
    require(type(invalidated) is bool and after == before + int(invalidated) and
            (execution not in ("acknowledged", "unknown") or invalidated) and
            bounded(settled, 0, 0xFFFFFFFF) and
            required is (execution in ("acknowledged", "unknown") and (travel or not detected) and not settled),
            "invalid coordinate or stop disposition")
