"""Reconcile wired K1 segments without pooling smoke, trials or images."""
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


def ending_states(row, previous=0):
    states = row["standstill"]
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
        cleanup = detail["cleanup"][-1]
        count = detail["relay_operations"]
        require(address in soak.PT_DRIVES and detail["record"] == soak.PT_RECORD
                and not soak.pt_problems(name, detail["trial"]) and cleanup["restored"] is True
                and cleanup["verified"] == [address] and type(count) is int and count > 0
                and not soak.relay_problems(name, count, row["seconds"]), "K1 PT trial or return missing")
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
        start = row["start_case"]
        levels = soak.starts.CASES[argument]["levels"]
        require(start["id"] == argument and start["verified"] is True
                and all(row["verdicts"][k][0] == "PASS" for k in levels), "K1 start evidence missing")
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
    members, relays, last, seconds = set(), 0, 0, 0
    with (path / "cases.jsonl").open("rb") as stream:
        for _ in range(count):
            raw = stream.readline(MAX_ROW + 1)
            require(len(raw) <= MAX_ROW and raw.endswith(b"\n"), "missing or truncated K1 case")
            row = json.loads(raw, object_pairs_hook=probe.unique_object, parse_constant=probe.invalid_constant)
            current = ending_states(row, last)
            require(current > last and type(row["seconds"]) in (int, float)
                    and 0 < row["seconds"] <= active + .05, "stale K1 case")
            last = current
            seconds += row["seconds"]
            observed, operations = observation(name, row)
            members.update(observed)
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
                members=sorted(members), relay_ops=expected, health=health)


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
