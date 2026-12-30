"""Reconcile wired K1 segments without pooling smoke, trials or images."""
from collections import Counter
import json
import math

import bench_probe as probe
import bench_soak_wired as soak
import bench_stress as stress
import hil_stress


SEGMENT_SECONDS = 2100
HEALTH_EVERY = 25
SEGMENTS = tuple("ESS/wb20/" + name for name in soak.CASES)
CONTROLS = tuple("ESS/workload/control/" + name for name in soak.CASES)
CONTROL_SECONDS = 120
CAMPAIGN = "ESS/workload/K1"
MAX_ROW = 4 * 1024 * 1024


def arguments(common, name, relay_arg, *, control=False):
    selection = ["--case-id", "smoke", "--cases", "1"] if control else ["--case-id", "K1"]
    duration = CONTROL_SECONDS if control else SEGMENT_SECONDS
    args = soak.arguments(common + selection + ["--only", name,
                           "--duration", str(duration), "--health-every", str(HEALTH_EVERY),
                           "--relay-used", relay_arg, "--evidence-mib", "2048"])
    args.check_health = hil_stress.check_health
    return args


def relay_reserve(name, control):
    """Reserve each possible PT trial, including one starting just before the deadline."""
    if name != "pt_trigger":
        return {}
    trials = 1 if control else math.ceil(SEGMENT_SECONDS / stress.RELAY_MIN_INTERVAL_S)
    return {soak.PT_RELAY: trials * soak.PT_RELAY_OPS_MAX}


def require(condition, reason):
    if not condition:
        raise probe.BenchError(reason)


def set_relations(args, members):
    name = args.only[0]
    if name == "pt_trigger":
        required = set(soak.PT_DRIVES)
        args.pt_relations = members
    elif soak.position_layouts([name]):
        required = set(soak.DRIVES) if name in soak.GROUP_CASES else {soak.starts.OWNER}
        args.group_relations = members
    else:
        required = set()
    require(set(members) == required, f"{name} needs exactly the qualified members {sorted(required)}")


def check_stations(states, previous):
    require(set(states) == {"1", "2", "4"}, "missing ending station")
    for address in soak.DRIVES:
        pair = states[str(address)]
        require(len(pair) == 2 and all(pair[0][field] == pair[1][field]
                                       for field in ("position_words", "binding", "serial")),
                "missing or unstable ending position")
        for sample in pair:
            require(all(type(sample[k]) is int for k in ("address", "operation_id", "speed", "alarm", "motion",
                                                         "binding", "serial"))
                    and isinstance(sample["position_words"], list) and len(sample["position_words"]) == 2
                    and all(type(w) is int and 0 <= w <= 65535 for w in sample["position_words"])
                    and sample["address"] == address and sample["operation_id"] > previous
                    and sample["speed"] == sample["alarm"] == 0 and not sample["motion"] & (4 | 8 | 16)
                    and sample["binding"] > 0 and sample["serial"] > 0, "stale or moving station")
            previous = sample["operation_id"]
    return previous


def ending_states(row, previous=0):
    states = row["standstill"]
    if "case" in row and row["case"] != "pt_trigger":
        before = row.get("stopped_before_restore") or {}
        previous = check_stations(before, previous)
        if row["case"] == "velocity":
            previous = max(previous, row["velocity_case"]["final"]["operation_id"])
        require(all(states.get(a) and before[a][-1]["position_words"] == states[a][0]["position_words"]
                    and before[a][-1]["serial"] == states[a][0]["serial"] for a in before),
                "K1 station moved or serial changed during restoration")
    return check_stations(states, previous)


def check_layout(row, baseline):
    layout = row.get("layout") or {}
    require(set(layout) == {"1", "2", "4"} and all(layout.values())
            and not soak.restoration_problems(soak.records.diff_fields(baseline, layout, ("io", "driver")), {}),
            "K1 ending layout missing or changed")


def check_pt(detail, address, cleanup):
    """Regrade the trigger, serial return and inverses on the original member."""
    key = str(address)
    trial = detail["trial"]["run"]
    # JSON object keys are strings. The ordinary PT grader expects member numbers.
    decoded = {k: {int(a): x for a, x in trial[k].items()}
               for k in ("results", "expected", "record_words", "start", "after")}
    selection = trial["selection"]
    decoded["selection"] = dict(selection, levels={int(a): x for a, x in selection["levels"].items()})
    problem = soak.pt.table_trial_problem("G1", dict(trial, **decoded), address)
    require(not problem, problem)
    pin = cleanup["profiles"][key]
    source = detail["snapshots"]["pt_profiles"][key]
    move = trial["return"]
    original = pin["before"]["current"]
    inverse = move["inverse"]
    probe.Console.checked_motion_profile("inspect", inverse)
    require(cleanup["addresses"] == [address] and cleanup["layouts"] == {key: True}
            and move["restored"] is True and move["address"] == address and move["inverse_attempted"] is True
            and move["source_id"] == pin["source_id"] == source["source_id"] == source["source"]["profile_id"]
            and source["words"] == original and source["serial_generation"] == cleanup["serial"]
            and source["source_id"] <= pin["before"]["profile_id"] < pin["ending"]["profile_id"]
            and move["position"] == move["target"] == decoded["start"][address]
            and move["stable"] == move["after_restore"] == [move["target"]] * 2
            and inverse["restored"] is True and inverse["session_ok"] is True
            and inverse["current"] == inverse["original"] == move["final"]["current"]
            == pin["ending"]["current"] == original
            and all((v["address"], v["binding_generation"], v["serial_generation"])
                    == (address, cleanup["binding"], cleanup["serial"])
                    for v in (pin["before"], inverse, move["final"], pin["ending"])),
            "K1 PT return or profile differs")
    stops = detail["snapshots"].get("pt_stops") or []
    require(len(stops) == len(soak.DRIVES), "missing PT stop")
    last = move["operation_id"]
    for member, stop in zip(soak.DRIVES, stops):
        reply = stop["reply"]
        require(stop["addresses"] == [member] and stop["confirmed"] is True and probe.stop_observed(reply)
                and reply["operation_id"] > last and reply["host_serial"]["generation"] == cleanup["serial"],
                "missing or stale PT stop")
        probe.Console._check_action(reply, "stop", member, "fast")
        last = reply["operation_id"]
    before = cleanup["before"].get(key, {})
    after = cleanup["after"].get(key, {})
    reads = {"identity", "config", "driver", "io", "control"}
    reads.update(f"segment.{kind}.{n}" for kind in ("position", "start") for n in range(1, 17))
    require(all(v.get("address") == address and v["serial"] == cleanup["serial"]
                and v["binding"] == cleanup["binding"] and set(v["reads"]) == reads for v in (before, after))
            and all(before["reads"][k]["raw"] is not None
                    and before["reads"][k]["raw"] == after["reads"][k]["raw"]
                    and before["reads"][k]["operation_id"] < last < after["reads"][k]["operation_id"]
                    for k in reads), "K1 PT ending reads missing or changed")
    check_fields(cleanup, [address], cleanup["binding"])


def check_inverse(address, pin):
    """Reconcile the selected or group inverse with its own original and fresh readback."""
    words = pin["words"]
    require(pin["verified"] is True and type(pin["required"]) is bool and pin["address"] == address
            and all(type(pin[k]) is int and pin[k] > 0 for k in ("serial", "binding", "source_id"))
            and len(words) == 6 and all(type(w) is int and 0 <= w <= 65535 for w in words)
            and len(pin["staged"]) == 6 and pin["staged"][0] == words[0], "invalid K1 profile source")
    if "selected_id" in pin:
        before, final, inverse = pin["before_restore"], pin["final"], pin["inverse"]
        probe.Console.checked_motion_profile("inspect", inverse)
        require(pin["attempted"] is True and inverse["restored"] is True and inverse["session_ok"] is True
                and all(v["address"] == address and v["serial_generation"] == pin["serial"]
                        and v["binding_generation"] == pin["selected_binding"] for v in (before, inverse, final))
                and pin["selected_id"] < before["profile_id"] < inverse["id"] < final["profile_id"]
                and before["current"] == pin["staged"] and inverse["original"] == inverse["current"]
                == final["current"] == words, "K1 selected profile inverse differs")
    else:
        stage = pin["stage"]
        require(pin["attempted"] is True and pin["before_restore"] == pin["staged"]
                and stage["ok"] is True and stage["result"] == "done" and not stage["uncertain"]
                and stage["operation_id"] > 0 and pin.get("readback") == words,
                "K1 group profile inverse differs")


def check_fields(cleanup, addresses, binding=None):
    """Match each write and inverse on the same station and serial route."""
    changed = {}
    for w in cleanup["writes"]:
        field = (w["drive"], w["key"], w.get("index"))
        require(w["confirmed"] is True and w["candidate"] == w["readback"] and w["drive"] in addresses
                and w["serial"] == cleanup["serial"] and (binding is None or w["binding"] == binding)
                and w["prior_id"] < w["write_id"] < w["read_id"] and w["reply"]["uncertain"] is False,
                "unconfirmed K1 field")
        if w["inverse"]:
            require(field in changed and w["readback"] == w["original"] == changed[field], "wrong K1 inverse")
            del changed[field]
        else:
            changed.setdefault(field, w["original"])
    require(cleanup["writes"] and not changed, "missing K1 field or inverse")


def check_start(row, cid, addresses):
    """Match the actual arm, stop and layout receipts before counting an input case."""
    start = row["start_case"]
    levels = soak.starts.CASES[cid]["levels"]
    require(start["id"] == cid and start["verified"] is True and start["outputs_off"] is True
            and start["pending"] is None and all(row["verdicts"][k][0] == "PASS" for k in levels),
            "K1 start evidence missing")
    for member in ("1", "2", "4"):
        before = start["before"].get(member, {})
        after = start["after"].get(member, {})
        require(before.get("serial") == after.get("serial") == start["serial"]
                and all(before["reads"][k]["operation_id"] < after["reads"][k]["operation_id"]
                        and before["reads"][k]["raw"] is not None
                        and before["reads"][k]["raw"] == after["reads"][k]["raw"]
                        for k in ("identity", "driver", "io")), "missing K1 start layout readback")
    check_fields(start, soak.DRIVES)
    arms = start["arms"]
    grouped = len(addresses) > 1
    policies = soak.starts.CASES[cid].get("policies", ["fast"])
    require(len(arms) == (0 if cid == "I1" else len(policies)), "missing K1 arm")
    if grouped:
        require(len(row.get("group_stops", [])) == len(row["shared_trials"]) == len(arms),
                "missing K1 group stop")
    if cid == "I1":
        trial = start["interrupt"]
        require(trial["interrupt_accepted"] is True and trial["original"]["operation_id"] == trial["original_id"]
                and trial["original"]["outcome"] == "cancelled" and trial["interrupt"]["execution"] == "acknowledged"
                and trial["analysis"]["stationary_endpoint"] is True and trial["stop"] == row["last_trial"]["stop"],
                "incomplete K1 interrupt")
    previous = 0
    for i, arm in enumerate(arms):
        require(arm["id"] > previous and [m["address"] for m in arm["members"]] == sorted(addresses)
                and [m["address"] for m in arm["results"]] == sorted(addresses), "missing K1 arm member")
        previous = arm["id"]
        for staged, member in zip(arm["members"], arm["results"]):
            address = member["address"]
            result = member["result"]
            stage_id = staged["stage_operation_id"]
            require(stage_id == member["stage_operation_id"]
                    and (stage_id == arm["id"] if grouped else 0 < stage_id < arm["id"])
                    and staged["staged"] is True and staged["stage_execution"] == "acknowledged"
                    and staged["staged_words"] == member["staged_words"]
                    and (i < len(arms) - 1 or staged["staged_words"] == row["profiles"][str(address)]["staged"][1:])
                    and result["expected_known"] is True and soak.pt.observed_run(
                        result, "stopped" if cid == "B2" else "attributed"), "unconfirmed K1 arm or endpoint")
            if cid == "A7":
                require(result["stop_input_observed"] is True and
                        0 < arm["stop_pulse"]["on_us"] <= result["stop_input_us"] <= result["completed_us"],
                        "missing K1 stop pulse")
        if grouped:
            trial, stop = row["shared_trials"][i], row["group_stops"][i]["stop"]
            require(trial["session_id"] == arm["id"] and trial["finish"]["release"] is True
                    and soak.starts.stop_confirmed(stop, list(soak.DRIVES)) and stop["stop_policy"] == policies[i]
                    and stop["operation_id"] > arm["id"], "K1 group stop or release differs")
            soak.multi.require_stationary({int(k): v for k, v in trial["settling"].items()}, soak.DRIVES)
            previous = stop["operation_id"]
            if cid == "B2":
                require(trial["stop_terminal"] == stop and soak.starts.matched_stop_members(arm["results"], stop),
                        "unmatched K1 member stop")
    if not grouped:
        stop = row["last_trial"]["stop"]
        require(probe.stop_observed(stop) and stop["operation_id"] > previous, "missing K1 selected stop")
        probe.Console._check_action(stop, "stop", soak.starts.OWNER, "fast")


def observation(name, row):
    family, _, argument = soak.CASES[name]
    require(row["case"] == name and row["credited"] is True and not row["problems"]
            and row["error"] is None and row["outputs_off"] is True and not row.get("prepared_stop_errors"),
            "incomplete K1 trial or cleanup")
    if family == "velocity":
        return {velocity_member(row)}, 0
    if family == "pt":
        detail = row["pt_case"]
        address = detail["address"]
        require(len(detail["cleanup"]) == 1, "missing or repeated K1 PT cleanup")
        cleanup = detail["cleanup"][0]
        count = detail["relay_operations"]
        require(address in soak.PT_DRIVES and detail["record"] == soak.PT_RECORD
                and not soak.pt_problems(name, detail["trial"]) and cleanup["restored"] is True
                and cleanup["verified"] == [address] and type(count) is int and count > 0
                and not soak.relay_problems(name, count, row["seconds"]), "K1 PT trial or return missing")
        check_pt(detail, address, cleanup)
        return {address}, count
    addresses = set(soak.DRIVES) if name in soak.GROUP_CASES else {soak.starts.OWNER}
    pins = row["profiles"]
    require(set(pins) == set(map(str, addresses)), "missing member inverse")
    for address in addresses:
        check_inverse(address, pins[str(address)])
    if family == "group":
        trials = row["group_trials"]
        for trial in trials:
            for key in ("settling", "start", "end"):
                trial[key] = {int(k): value for k, value in trial[key].items()}
            soak.multi.require_stationary(trial["settling"], soak.DRIVES)
        require(len(trials) == 2 and not soak.group_problems(name, trials)
                and all(set(t["settling"]) == addresses for t in trials)
                and set(row["cleanup_stops"]) == set(pins), "K1 group trial or stop missing")
        stops = {a: row["cleanup_stops"][str(a)] for a in addresses}
        soak.check_group_stops(trials[-1], stops)
        for address, stop in stops.items():
            probe.Console._check_action(stop, "stop", address, "fast")
    else:
        check_start(row, argument, addresses)
    return addresses, 0


def grade(path, name, used, load, *, control=False):
    data = load(path / "soak.json")
    count, active = data["completed"], data["active_s"]
    require(type(count) is int and 0 < count <= 10000 and data["counts"] == {name: count}
            and data["cases"] == [name] and type(active) in (int, float) and math.isfinite(active)
            and data["scope"] == "segment" and data["error"] is None and not data["anomalies"]
            and data["seed"] == 1, "short or interrupted K1 segment")
    if control:
        require(count == data["case_limit"] == 1 and data["duration_s"] == CONTROL_SECONDS
                and data["ended"] == "case limit" and 0 < active <= CONTROL_SECONDS, "short or overrun control")
    else:
        require(data["case_limit"] is None and data["duration_s"] == SEGMENT_SECONDS
                and data["duration_met"] is True and data["ended"] == "duration" and active >= SEGMENT_SECONDS,
                "short or interrupted K1 segment")
    health = hil_stress.grade_health(path, count, HEALTH_EVERY, relays=data["relay_ops"])
    require(data["health_samples"] == health["samples"], "K1 health count mismatch")
    by_member, relays, last, seconds = Counter(), 0, 0, 0
    baseline = soak.records.load_baseline()
    with (path / "cases.jsonl").open("rb") as stream:
        for _ in range(count):
            raw = stream.readline(MAX_ROW + 1)
            require(len(raw) <= MAX_ROW and raw.endswith(b"\n"), "missing or truncated K1 case")
            row = json.loads(raw, object_pairs_hook=probe.unique_object, parse_constant=probe.invalid_constant)
            current = ending_states(row, last)
            check_layout(row, baseline)
            require(current > last and type(row["seconds"]) in (int, float)
                    and 0 < row["seconds"] <= active + .05, "stale K1 case")
            last = current
            seconds += row["seconds"]
            observed, operations = observation(name, row)
            by_member.update(observed)
            relays += operations
        # Case times are rounded to tenths. Health collection is outside the individual trials.
        overhead = data["interval_health_s"]
        require(not stream.read(1) and type(overhead) in (float, int) and 0 <= overhead < active
                and abs(active - overhead - seconds) <= count * .05 + 1e-6,
                "extra K1 rows or invalid timing")
    expected = {}
    for relay, before in used.items():
        run = relays if relay == soak.PT_RELAY else 0
        require(before + run <= stress.RELAY_BUDGET, "relay budget exceeded")
        expected[relay] = dict(before=before, run=run, total=before+run)
    require(hil_stress.encode(data["relay_ops"]) == hil_stress.encode(expected), "K1 relay discrepancy")
    return dict(case=name, completed=count, active_s=active, case_seconds=seconds, control=control,
                members=sorted(by_member), per_drive=dict(sorted(by_member.items())),
                relay_ops=expected, health=health)


def aggregate(segments):
    require([s["case"] for s in segments] == list(soak.CASES), "incomplete K1 comparison")
    active = sum(s["active_s"] for s in segments)
    require(active >= 28800 and all(s["control"] is False and s["completed"] > 0
                                  and s["active_s"] >= SEGMENT_SECONDS for s in segments),
            "short K1 comparison")
    for a, b in zip(segments, segments[1:]):
        for relay in stress.RELAYS:
            require(a["relay_ops"][relay]["total"] == b["relay_ops"][relay]["before"], "relay totals reset")
    require(segments[-2]["members"] == sorted(soak.VELOCITY_DRIVES)
            and segments[-1]["members"] == sorted(soak.PT_DRIVES), "K1 station missing")
    return dict(active_s=active, counts={s["case"]: s["completed"] for s in segments},
                per_case_drive={s["case"]: s["per_drive"] for s in segments},
                relay_ops=segments[-1]["relay_ops"], physical_credit=False)


def velocity_member(case):
    detail = case["velocity_case"]
    address = detail["address"]
    run = detail.get("run") or {}
    source = detail.get("source") or {}
    before = detail.get("before_restore") or {}
    final = detail.get("final") or {}
    if (case["credited"] is not True or case["error"] is not None or case["problems"]
            or case["case"] != "velocity" or address not in soak.VELOCITY_DRIVES
            or case.get("outputs_off") is not True or detail.get("verified") is not True
            or not before or before["words"] != run["terminal"]["staging_words"]
            or source["address"] != address or len(source["words"]) != 3 or source["words"] != final["words"]
            or not source["operation_id"] < run["operation_id"] < before["operation_id"] < final["operation_id"]
            or soak.velocity_problems("velocity", detail) or run["terminal"]["address"] != address
            or run["outcome"] != "observed" or run["duration_ms"] != soak.VELOCITY_MS
            or run["rpm"] != detail["rpm"] or abs(run["rpm"]) not in soak.VELOCITY_RPM
            or not any(s["address"] == address and s["speed"] == run["rpm"] for s in run["samples"])
            or len(run["settle"]["samples"]) < 2 or run["settle"]["moving"] is not False
            or set(case["stopped_before_restore"]) != {"1", "2", "4"}):
        raise probe.BenchError("velocity lacks member or observed case evidence")
    if before["words"] == source["words"]:
        require("attempted" not in detail and "inverse" not in detail, "redundant velocity inverse")
    else:
        inverse = detail.get("inverse") or {}
        reply = inverse.get("final") or {}
        require(detail.get("attempted") is True and inverse.get("ok") is True and inverse["written"] is True
                and inverse["uncertain"] is False and reply["snapshot_id"] == source["operation_id"]
                and reply["address"] == address and reply["target_generation"] == source["binding"]
                and reply["serial_generation"] == source["serial"] and reply["readback"] == source["words"]
                and before["operation_id"] < reply["operation_id"] < final["operation_id"],
                "missing or stale velocity inverse")
    return address
