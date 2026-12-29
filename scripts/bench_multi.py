#!/usr/bin/env python3
"""Wired bench 19: discovery past a silent address, group absolute targets and
the short per-drive regression.

One run folder per invocation (``build/bench/<date>_wb19_<slug>/``), one
console session, ordinary console routes only (``bench_probe.Console``):

- D1 probe and identity of drives 1, 2 and 4 with ``debug raw``: one checked
  reply per request; the runner's received bytes grow by exactly the expected
  reply lengths and nothing is discarded (no foreign bytes).
- D2 ``discover addresses 1 8 past-silent identity requests 32``: responders
  1, 2, 4 with identity, silent 3 and 5-8, five settles with no late bytes;
  the scan ends in INTERLOCK with the boundary required;
  ordinary traffic and ``discover restore`` are refused until the operator's
  ``recover``; then restore and finish.
- D3 the same scan without ``past-silent``: today's interlock at address 3.
- MOTION (G1-G4 by default, R1 in its own run): per-member host coordinates
  (command scale 1000, a caller-qualified reference at the read position, the
  origin there) and absolute group plans; R1 per drive with all drives powered.
  Pin each drive's six words before the group changes them. R1 also keeps
  the later selected snapshot. Check its restore and the original profile
  separately on that drive before selecting the next one.

Every move is finite. The case may also request an explicit stop. On failure
the runner attempts ``group stop fast`` and ``stop fast`` to each drive while
the console remains synchronized. No uncertain write is replayed.
Deferred and NOT RUN cases (B1-B5, K1, E1) are recorded in the report.
"""
import argparse
import json
import statistics
import sys
import time

from pathlib import Path

import bench_group as group
from bench_group import (_policy_stops, _refused_before_tx, checked_profile, group_state, pin_original, prepared_stops,
                         require_closed_profile, restore_original, signed_position, stale_members)
import bench_input_starts as starts
import bench_motion as motion
import bench_position as position
import bench_probe as probe
from bench_pt_stop import stop_confirmed
import bench_records as records
import bench_stop_inputs as stops
from bench_stop_inputs import require_stationary, stopped_states
import bench_switch
from bench_scenarios import _Run, _finish, _preflight
from bench_session import run_recorded

DRIVES = tuple(records.FIXTURE["input_drives"])  # 1, 2, 4
SCAN = ("addresses", "1", "8", "identity", "requests", "32")
PAST_SILENT = SCAN + ("past-silent",)
EXPECTED_SILENT = [3, 5, 6, 7, 8]
PROBE_REPLY, IDENTITY_REPLY = 7, 13         # FC03 replies of one and four words.
OFFSETS = {1: 2000, 2: -1500, 4: 500}       # G1 host targets (steps, motor frame, origin at the start).
LONG = {1: 6000, 2: -6000, 4: 6000}         # G3 targets: about 6 s at 60 rpm, stopped at 1.5 s.
MIXED = {1: ("absolute", 1000), 2: ("relative", -800), 4: ("absolute", 300)}  # G4.
RPM = 60
SCALE = "1000"                              # Host command steps per motor turn (ASSUMED, member only).
G1_RUNS = 10                                # Per start mode, alternating target and origin.
STOP_AFTER_S = 1.5
R1_MOVE, R1_STOP_MOVE, R1_GROUP = 1000, 3000, 500
STARTED = "started"                         # `stats`: runner transactions started.

CASES = {
    "D1": dict(levels=["drive-reported"], assertion="probe and read identity at 1, 2 and 4 with debug raw: one checked "
               "reply per request from the addressed drive; runner rx_bytes grow by exactly 7 per probe and 13 per "
               "identity read; no discarded byte, failed transaction or timeout"),
    "D2": dict(levels=["drive-reported"], assertion="discover addresses 1 8 past-silent identity: responders 1, 2, 4 with "
               "identity, silent 3 and 5-8, one settle per silence, no late byte, outcome complete, INTERLOCK with the boundary "
               "required; probe and discover restore refused before the operator recover; then restore (tuple and "
               "selection as before) and finish; a probe afterwards is admitted"),
    "D3": dict(levels=["drive-reported"], assertion="the same scan without past-silent: responders 1 and 2, no response at "
               "3, transport fault, INTERLOCK as today; restore refused until recover; then restore and finish"),
    "G1": dict(levels=["drive-reported"], assertion="host-coordinate absolute group plans (1: +2000, 2: -1500, 4: +500 "
               "steps from each member's origin), 10 staged and 10 sequential alternating with the origin: every member "
               "completes and ends at its own target; per member the start TX end, the first RUNNING bound and an "
               "observed completion, reported as distributions per start mode"),
    "G2": dict(levels=["sent"], assertion="one member's absolute target equal to its current position with a current "
               "reference: the plan is refused invalid at that member before any frame (zero displacement, operation "
               "0), as documented"),
    "G3": dict(levels=["drive-reported"], assertion="group stop normal and group stop fast 1.5 s into a long absolute plan; "
               "every member stops short; the same absolute plan then brings every member to its own target"),
    "G4": dict(levels=["drive-reported"], assertion="mixed plan (1 absolute +1000, 2 relative -800, 4 absolute +300) and its "
               "return: each member ends where requested"),
    "R1": dict(levels=["drive-reported"], assertion="per drive with all drives powered: probe, identity, config and state "
               "reads; a one-member group move of +500 completes; +1000 completes; +3000 stopped by stop fast 1 s in, "
               "standstill; the profile words restored from the drive's snapshot and read back equal before the next "
               "drive"),
}
GROUPS = {"D1": ["D1"], "D2": ["D2"], "D3": ["D3"], "MOTION": ["G1", "G2", "G3", "G4", "R1"]}
EXPOSURE = {"D1": "none: reads only", "D2": "none: reads only", "D3": "none: reads only",
            "MOTION": "each finite move's own end (at most about 8 s at 60 rpm); the prepared group stop fast and "
                      "stop fast to every drive on any harness failure"}


# --------------------------------------------------------------------------
# Pure checks (unit-tested)

def stats_delta(before: dict, after: dict) -> dict:
    keys = ("started", "frames", "failed", "timeouts", "rx_bytes", "discarded")
    return {k: after[k] - before[k] for k in keys}


def d1_verdict(delta: dict, replies: list) -> tuple[str, str]:
    """PASS when every request has its own checked reply and the bus carried nothing else."""
    expected = {"started": 2 * len(DRIVES), "frames": 2 * len(DRIVES), "failed": 0, "timeouts": 0,
                "rx_bytes": (PROBE_REPLY + IDENTITY_REPLY) * len(DRIVES), "discarded": 0}
    problems = ["%s %+d, expected %+d" % (k, delta[k], v) for k, v in expected.items() if delta[k] != v]
    for reply in replies:
        if not reply["ok"] or reply["address"] != reply["answered"]:
            problems.append("%s at %d: ok %s, answered %s" % (reply["command"], reply["address"], reply["ok"], reply["answered"]))
    return ("PASS" if not problems else "FAIL"), "; ".join(problems) or "one checked reply per request; %s" % delta


def scan_summary(scan: dict) -> dict:
    return {"phase": scan["phase"], "outcome": scan["outcome"], "requests": scan["requests"],
            "findings": [{"address": f["target"][1], "outcome": f["outcome"], "raw_model": f["raw_model"],
                          "identity_known": f["identity_known"], "identity_ambiguous": f["identity_ambiguous"],
                          "identity": f["identity"]} for f in scan["findings"]],
            "silent": scan.get("silent"), "settles": scan.get("settles"), "settle": scan.get("settle"),
            "late_bytes": scan.get("late_bytes"), "boundary_required": scan.get("boundary_required"),
            "boundary_crossed": scan.get("boundary_crossed"), "restored": scan["restored"]}


def scan_problems(ended: dict, restored: dict, responders: tuple) -> list:
    problems = []
    for finding in ended["findings"]:
        address = finding["address"]
        if address not in responders or finding["outcome"] != 1:
            continue
        if finding["identity_known"] is not True:
            problems.append("address %d identity missing" % address)
        elif (finding["identity_ambiguous"] is not False or finding["raw_model"] != 0x4EEA
              or finding["identity"] != [0x4EEA, 0x0029, address, address]):
            problems.append("address %d identity contradicts probe or wired fixture" % address)
    # Recovery changes ownership, not the completed observations.
    for key in ("outcome", "requests", "findings", "silent", "settles", "settle", "late_bytes", "boundary_required"):
        if restored[key] != ended[key]:
            problems.append("%s changed during restoration" % key)
    return problems


def d2_problems(ended: dict, refusals: dict, restored: dict) -> list:
    problems = scan_problems(ended, restored, DRIVES)
    found = [(f["address"], f["outcome"]) for f in ended["findings"]]
    if found != [(a, 1) for a in DRIVES]:
        problems.append("findings %s" % found)
    if ended["silent"] != EXPECTED_SILENT:
        problems.append("silent %s" % ended["silent"])
    if ended["requests"] != 16:
        problems.append("requests %s, expected 16" % ended["requests"])
    if (ended["settles"], ended["settle"], ended["late_bytes"]) != (len(EXPECTED_SILENT), "recovered", 0):
        problems.append("settles %s %s late %s" % (ended["settles"], ended["settle"], ended["late_bytes"]))
    if (ended["phase"], ended["outcome"], ended["boundary_required"], ended["boundary_crossed"], ended["restored"]) != \
            (4, 1, True, False, False):
        problems.append("end phase %s outcome %s boundary %s/%s restored %s" % (
            ended["phase"], ended["outcome"], ended["boundary_required"], ended["boundary_crossed"], ended["restored"]))
    for name, result in (("probe", "busy"), ("restore", "recovery_required")):
        if refusals.get(name) != result:
            problems.append("%s before the boundary: %s" % (name, refusals.get(name)))
    if refusals.get("frames") != 0:
        problems.append("frames during the refusals: %s" % refusals.get("frames"))
    if (restored["phase"], restored["restored"], restored["boundary_crossed"]) != (5, True, True):
        problems.append("after the boundary phase %s restored %s crossed %s" % (
            restored["phase"], restored["restored"], restored["boundary_crossed"]))
    return problems


def d3_problems(ended: dict, refusals: dict, restored: dict) -> list:
    problems = scan_problems(ended, restored, (1, 2))
    found = [(f["address"], f["outcome"]) for f in ended["findings"]]
    if found != [(1, 1), (2, 1), (3, 5)]:
        problems.append("findings %s" % found)
    if (ended["phase"], ended["outcome"], ended["silent"], ended["settles"]) != (4, 6, [], 0):
        problems.append("end phase %s outcome %s silent %s settles %s" % (
            ended["phase"], ended["outcome"], ended["silent"], ended["settles"]))
    if (ended["requests"], ended["late_bytes"], ended["settle"], ended["boundary_required"],
            ended["boundary_crossed"], ended["restored"]) != (5, 0, "none", False, False, False):
        problems.append("unexpected request, late-byte or silence-boundary state")
    if refusals.get("restore") != "recovery_required":
        problems.append("restore before recover: %s" % refusals.get("restore"))
    if (restored["phase"], restored["restored"], restored["boundary_crossed"]) != (5, True, False):
        problems.append("after recover phase %s restored %s" % (restored["phase"], restored["restored"]))
    return problems


def endpoint_errors(targets: dict, positions: dict) -> dict:
    """Read position minus target, as a signed 32-bit difference: the drive's
    feedback is a raw 32-bit word, so a member crossing zero (raw 0 - 800 reads
    4294966496) is 0 off, not 2**32 (wired bench 20 K1 on image H)."""
    return {a: ((positions[a] - targets[a] + 0x80000000) & 0xFFFFFFFF) - 0x80000000 for a in targets}


def member_targets(origins: dict, intents: dict, starts_at: dict) -> dict:
    """Native endpoint per member: origin + host value (absolute) or start + value (relative)."""
    out = {}
    for a, (kind, value) in intents.items():
        out[a] = origins[a] + value if kind == "absolute" else starts_at[a] + value
    return out


def g_verdict(trials: list, tolerance: int) -> tuple[str, str]:
    """PASS when every trial completed for every member within ``tolerance`` increments."""
    if not trials:
        return "FAIL", "no endpoint trial"
    bad = []
    for t in trials:
        if not t.get("ok"):
            bad.append("%s: %s" % (t.get("label"), t.get("error") or t.get("state")))
            continue
        for a, e in t["errors"].items():
            if abs(e) > tolerance:
                bad.append("%s: drive %s error %+d" % (t["label"], a, e))
    spread = sorted(abs(e) for t in trials if t.get("ok") for e in t["errors"].values())
    return ("PASS" if not bad else "FAIL"), ("; ".join(bad) if bad else "%d trials, endpoint |error| max %d" %
                                              (len(trials), spread[-1] if spread else 0))


def distribution(values: list) -> dict:
    return {"n": len(values), "min": min(values), "median": statistics.median(values), "max": max(values)} \
        if values else {"n": 0}


def g1_timing(trials: list) -> dict:
    """Audit F9: G1 timing evidence per start mode from the group terminals
    (controller clock, not physical skew). Per completed plan: the start TX
    spread (last minus first member start TX end), the first RUNNING bound
    spread (latest bound minus earliest, the firmware's definition) and the
    group duration; per member the interval from its start TX end to its
    latest first-RUNNING bound. ``missing`` names each member of a completed
    plan without a complete start TX, an observed RUNNING bound or an observed
    completion; such a plan adds no timing sample."""
    modes, missing = {}, []
    for t in trials:
        if not t.get("ok"):
            continue
        terminal = t.get("terminal") or {}
        members = {m.get("address"): m for m in terminal.get("members") or [] if isinstance(m, dict)}
        gaps = []
        for a in DRIVES:
            m = members.get(a) or {}
            lacking = [name for name, held in (
                ("start TX", m.get("start_tx_complete") is True and type(m.get("start_tx_end_us")) is int),
                ("first RUNNING", m.get("running_observed") is True and type(m.get("running_earliest_us")) is int
                 and type(m.get("running_latest_us")) is int),
                ("completion", m.get("completion") == "observed")) if not held]
            if lacking:
                gaps.append("%s drive %d: %s" % (t.get("label"), a, ", ".join(lacking)))
        missing += gaps
        if gaps:
            continue
        row = modes.setdefault(t.get("mode"), {"start_tx_spread_us": [], "running_bound_spread_us": [],
                                               "duration_us": [], "running_after_tx_us": {a: [] for a in DRIVES}})
        ends = [members[a]["start_tx_end_us"] for a in DRIVES]
        row["start_tx_spread_us"].append(max(ends) - min(ends))
        row["running_bound_spread_us"].append(max(members[a]["running_latest_us"] for a in DRIVES) -
                                              min(members[a]["running_earliest_us"] for a in DRIVES))
        if type(terminal.get("started_us")) is int and type(terminal.get("finished_us")) is int:
            row["duration_us"].append(terminal["finished_us"] - terminal["started_us"])
        for a in DRIVES:
            row["running_after_tx_us"][a].append(members[a]["running_latest_us"] - members[a]["start_tx_end_us"])
    summary = {mode: {"plans": len(row["start_tx_spread_us"]),
                      "start_tx_spread_us": distribution(row["start_tx_spread_us"]),
                      "running_bound_spread_us": distribution(row["running_bound_spread_us"]),
                      "duration_us": distribution(row["duration_us"]),
                      "running_after_tx_us": {str(a): distribution(v) for a, v in row["running_after_tx_us"].items()}}
               for mode, row in modes.items()}
    return {"modes": summary, "missing": missing}


def _ms(d: dict) -> str:
    return "%.1f/%.1f/%.1f ms" % (d["min"] / 1000.0, d["median"] / 1000.0, d["max"] / 1000.0) if d.get("n") else "none"


def g1_verdict(trials: list, tolerance: int) -> tuple[str, str, dict]:
    """G1: the endpoint check (``g_verdict``) and the timing evidence apart. An
    endpoint FAIL stays FAIL; complete endpoints with timing evidence missing
    for a member, or a start mode with no timed plan, are indeterminate."""
    verdict, reason = g_verdict(trials, tolerance)
    timing = g1_timing(trials)
    modes = sorted({t.get("mode") for t in trials if t.get("mode")})
    untimed = [m for m in modes if not (timing["modes"].get(m) or {}).get("plans")]
    if timing["missing"] or untimed or not modes:
        notes = timing["missing"][:6] + ["%s: no timed plan" % m for m in untimed] + ([] if modes else ["no plan"])
        return ("FAIL" if verdict == "FAIL" else "indeterminate"), "%s; timing evidence missing: %s" % (
            reason, "; ".join(notes)), timing
    text = "; ".join("%s (%d plans): start TX spread %s, first RUNNING bound spread %s (min/median/max)" % (
        mode, row["plans"], _ms(row["start_tx_spread_us"]), _ms(row["running_bound_spread_us"]))
        for mode, row in sorted(timing["modes"].items()))
    return verdict, "%s; %s" % (reason, text), timing


def g2_verdict(g2: dict, origins: dict) -> tuple[str, str]:
    """Audit F9: G2 passes only for the documented cause: member 1's absolute
    target equal to the position its reference was installed from, and the
    plan refused ``invalid`` at member 1 with operation 0 and no frame. Another
    refusal (``busy``, a readiness ``unavailable``) or an admitted plan fails;
    a target that no longer equals the reference position is indeterminate."""
    start = g2.get("start") or {}
    position = start.get(1, start.get("1"))
    kind, value = (g2.get("intents") or {}).get("1") or (None, None)
    target = None if kind != "absolute" or value is None or origins.get(1) is None else origins[1] + value
    terminal = g2.get("terminal") or {}
    cause = "plan %s %s at member %s, operation %s, %s frames; member 1 target %s, reference position %s" % (
        g2.get("state"), g2.get("error"), terminal.get("address"), terminal.get("operation_id"), g2.get("frames"),
        target, position)
    if target is None or position is None or target != position:
        return "indeterminate", "zero displacement not set up: " + cause
    refused = (g2.get("state"), g2.get("error"), terminal.get("address"), terminal.get("operation_id"), g2.get("frames"))
    return ("PASS" if refused == ("refused", "invalid", 1, 0, 0) else "FAIL"), cause


def stop_problems(stop_terminal: dict, states: dict, start: dict, end: dict) -> list:
    """Every member must have moved, reported an observed stop and settled."""
    problems = group.stop_terminal_problems(stop_terminal)
    for a in DRIVES:
        if not stops.is_settled(states.get(a), a):
            problems.append("drive %d not settled" % a)
        if start.get(a) is None or end.get(a) is None or start[a] == end[a]:
            problems.append("drive %d did not move" % a)
    return problems


def stopped_plan_problems(trial: dict) -> list[str]:
    """A deliberate stop interrupts the move. Check admission and independent stop evidence."""
    if trial.get("stop_problems"):
        return trial["stop_problems"]
    if trial.get("accepted") is not True:
        return ["initial plan not accepted: %s" % (trial.get("error") or trial.get("state"))]
    # A successful stop can follow an unrelated move failure. Check both terminals.
    move = trial.get("terminal") or {}
    members = move.get("members") or []
    stop = trial.get("stop")
    if [m["address"] for m in members] != list(DRIVES):
        return ["interrupted plan has missing or reordered members"]
    if (not stop_confirmed(stop, DRIVES) or stop["operation_id"] != trial.get("stop_id")
            or stop.get("stop_policy") != trial.get("stop_policy")
            or stop.get("declaration") != move.get("declaration")
            or stop.get("binding_generation") != move.get("binding_generation")
            or stop.get("host_serial") != move.get("host_serial")
            or stop["operation_id"] <= stops.last_operation(move)
            or any(m["operation_id"] <= stop["operation_id"] for m in stop["members"])):
        return ["stop does not match the requested policy, move or declaration"]
    previous = move.get("operation_id", 0)
    for member in members:
        if (not previous or member["operation_id"] <= previous or member.get("stop_operation_id")
                or member.get("stage_execution") != "acknowledged" or member.get("stage_readback") != "match"):
            return ["drive %d lacks its own checked stage and explicit interruption" % member["address"]]
        previous = member["operation_id"]
        outcome = tuple(member.get(key) for key in ("start", "execution", "outcome", "interrupted_by_stop"))
        if outcome != ("started", "acknowledged", "cancelled", True):
            return ["drive %d move %s lacks a confirmed start and interruption by stop" % (member["address"], outcome)]
    return stop_problems(trial.get("stop"), trial.get("settling") or {}, trial.get("start") or {}, trial.get("end") or {})


# --------------------------------------------------------------------------
# Session helpers

class Live(starts.Live):
    def __init__(self, run, baseline, args):
        starts.Live.__init__(self, None, run, baseline, args, args.timeout)
        self.detail = {}

    def stats(self):
        return self.checked("stats")

    def inspect(self, limit_s=30.0):
        """Local scan inspection until INTERLOCK or TERMINAL (bounded)."""
        deadline = self.console.clock() + limit_s
        while True:
            scan = self.checked("discover", host_args=("inspect",))["scan"]
            if scan["phase"] in (4, 5) or self.console.clock() >= deadline:
                return scan
            self.console.sleep(0.05)


def session(folder, live, work, *, debug=None, **transport):
    def run(console, record):
        live.console = console
        work(console)
        if live.args.group in ("D2", "D3"):
            detail = live.detail[live.args.group]
            record["scan"] = detail["scan_restored"]
            record["scan_recovery"] = detail["recover"]
            record["workload_verified"] = detail["verdict"] == "PASS"
        else:
            record["workload_verified"] = True

    return run_recorded(port=live.args.port, scenario="multi-drive", inputs={"group": live.args.group}, run=run,
                        address=1, timeout_s=live.timeout, firmware=live.args.firmware, refresh=False, debug=debug,
                        paths=dict(summary=folder / "summary.json", jsonl=folder / "session.jsonl",
                                   console=folder / "console.log"),
                        max_records=200000, max_bytes=64 * 1024 * 1024, **transport)


def baseline_before(live, recovery=False):
    """Refuse unless every drive's I/O words equal the baseline and the declarations agree.

    A recovery run records the difference as a deviation instead: its BASE entry and ending
    restoration return the drives from a stopped run's state. Active bench outputs still refuse."""
    _preflight(live.console, live.run, live.timeout)
    if getattr(live.args, "group", None) == "MOTION" or getattr(live.args, "case_id", None) in ("K1", "smoke"):
        require_closed_profile(live)  # Checking declarations can change the selection.
    declarations = records.check_declarations(live.console, timeout_s=live.timeout)
    before = {a: records.read_drive(live.console, a, ("io", "state", "config"), select=False, timeout_s=live.timeout)
              for a in DRIVES}
    diff = records.diff_fields(live.baseline, {a: records.raws_from(r) for a, r in before.items()}, ("io",))
    live.run.folder.write_json("baseline_before.json", {"declarations": declarations, "diff": diff})
    if declarations["verdict"] != "PASS" or any(d["status"] != "equal" for d in diff):
        reason = "I/O words differ from the baseline or declarations disagree"
        if not recovery:
            raise probe.BenchError(reason + "; no write")
        live.run.deviations.append("recovery run: started from a stopped run's state (%s); the BASE entry and "
                                   "the ending restoration return it" % reason)


def frames(live):
    return live.stats()[STARTED]


# --------------------------------------------------------------------------
# Discovery cases (reads only)

def case_d1(live):
    before = live.stats()
    replies = []
    for a in DRIVES:
        r = live.call("probe", address=a)
        replies.append({"command": "probe", "address": a, "ok": r.get("ok") and r.get("outcome") == "success",
                        "answered": int(r["rx_hex"][:2], 16) if r.get("rx_hex") else None, "raw_model": r.get("raw_model")})
        r = live.call("read-identity", address=a)
        node = ((r.get("identity") or {}).get("raw_active_node") if isinstance(r.get("identity"), dict) else
                r.get("raw_active_node"))
        replies.append({"command": "read-identity", "address": a, "ok": bool(r.get("ok")), "answered": node})
    after = live.stats()
    delta = stats_delta(before, after)
    verdict, reason = d1_verdict(delta, replies)
    live.detail.update(replies=replies, stats_before=before, stats_after=after, delta=delta)
    live.run.verdict("D1", "drive-reported", verdict, reason, ["multi.json"])


def boundary(live, scan_tokens, cid):
    """One scan, its end, the refusals before the operator boundary, recover, restore, finish."""
    before = live.stats()
    refusals = {}
    detail = {"tokens": list(scan_tokens), "frames_before": before[STARTED], "refusals": refusals}
    live.detail[cid] = detail
    begun = live.checked("discover", host_args=scan_tokens)
    detail["begin_result"] = begun.get("result")
    ended = live.inspect()
    detail.update(scan_end=ended, ended=scan_summary(ended))
    if cid == "D2":
        mark = frames(live)
        refusals["probe"] = live.call("probe", address=4).get("result")
        refusals["frames"] = frames(live) - mark
    refusals["restore"] = live.call("discover", host_args=("restore",)).get("result")
    recovered = live.call("recover")
    detail["recover"] = {k: recovered.get(k) for k in ("ok", "result", "outcome")}
    for attempt in range(41):
        if attempt:
            getattr(live.console, "sleep", time.sleep)(0.05)
        restore = live.call("discover", host_args=("restore",))
        detail.update(restore=restore.get("result"), restore_ok=restore.get("ok"))
        if restore.get("ok") or restore.get("result") != "recovery_required":
            break
    restored = live.inspect()
    detail.update(scan_restored=restored, restored=scan_summary(restored))
    finished = live.call("discover", host_args=("finish",))
    detail.update(finish=finished.get("result"), finish_ok=finished.get("ok"))
    after_probe = live.call("probe", address=1)
    detail.update(probe_after=after_probe.get("outcome"), probe_after_ok=after_probe.get("ok"))
    problems = (d2_problems if cid == "D2" else d3_problems)(detail["ended"], refusals, detail["restored"])
    # Include the post-restore probe. Settles and refusals must send nothing.
    # Count bytes rejected at timeout or drained during recovery as well.
    responses, timeouts = (3, 5) if cid == "D2" else (2, 1)
    expected = {"started": 2 * responses + timeouts + 1, "frames": 2 * responses + 1,
                "failed": timeouts, "timeouts": timeouts, "discarded": 0,
                "rx_bytes": responses * (PROBE_REPLY + IDENTITY_REPLY) + PROBE_REPLY}
    detail["delta"] = stats_delta(before, live.stats())
    if detail["delta"] != expected:
        problems.append("unexpected discovery traffic %s, expected %s" % (detail["delta"], expected))
    if not recovered.get("ok") or recovered.get("outcome") != "recovered":
        problems.append("recover %s" % (recovered.get("outcome") or recovered.get("result")))
    if not restore.get("ok"):
        problems.append("restore %s" % restore.get("result"))
    if not finished.get("ok") or not after_probe.get("ok") or after_probe.get("outcome") != "success":
        problems.append("finish %s, probe after %s" % (finished.get("result"), after_probe.get("outcome")))
    detail["verdict"] = "FAIL" if problems else "PASS"
    live.run.verdict(cid, "drive-reported", detail["verdict"],
                     "; ".join(problems) or "findings %s, silent %s, settles %s" % (
                         [f["address"] for f in detail["ended"]["findings"]], detail["ended"]["silent"],
                         detail["ended"]["settles"]), ["multi.json"])


# --------------------------------------------------------------------------
# Motion cases

def install_coordinates(live, *, preflight=False):
    """Member scale, then a caller-qualified reference at the read position and the origin there."""
    live.snapshots.pop("member_relations", None)
    joined = live.checked("group-set", host_args=tuple(str(a) for a in DRIVES), timeout_s=max(live.timeout, 10))
    if preflight:
        group.qualify(live, joined, preflight=True)
        return {}
    group_state(live)
    for a in DRIVES:
        live.checked("group-axis", host_args=(str(a), "config", "set", "command", SCALE))
    origins = reference(live)
    for a in DRIVES:
        live.checked("group-axis", host_args=(str(a), "origin", str(origins[a])))
    group.qualify(live, joined)
    return origins


def reference(live, *, trial=None):
    """Reinstall each member's command-coordinate reference from a fresh group read."""
    reply, positions = group_state(live)
    if trial is not None:
        trial["start_read"] = reply
    show = live.checked("group-show")
    if (show["declaration"] != reply["declaration"] or show["binding_generation"] != reply["binding_generation"]
            or [m["address"] for m in show["members"]] != list(DRIVES)
            or any(m.get("current") is not True or m.get("motion_operation_id") != read["operation_id"]
                   or m.get("feedback_operation_id") != read["operation_id"]
                   for m, read in zip(show["members"], reply["members"]))):
        live.snapshots.pop("member_relations", None)
        live.detail["failed_group_reference"] = {"read": reply, "show": show}
        raise probe.BenchError("group reference does not match the member state reads")
    for m in show["members"]:
        a = m["address"]
        live.checked("group-reference", host_args=(
            str(a), str(show["declaration"]), str(show["binding_generation"]), str(m["configuration_generation"]),
            str(m["configuration_operation_id"]), str(m["motion_operation_id"]), str(positions[a]), "0",
            "command-coordinate-qualified"))
    return positions


def plan(live, intents, mode):
    group.check(live)
    live.checked("group-plan-begin", host_args=("start", mode, "on-failure", "stop", "fast"))
    for a in DRIVES:
        kind, value = intents[a]
        frame = "motor" if kind == "absolute" else "native"
        live.checked("group-plan-add", host_args=(str(a), kind, str(value), "steps", frame, str(RPM), "configured"))


def submit(live, intents, mode, label, *, stop=None):
    """One plan from fresh reads; optional group stop ``stop`` STOP_AFTER_S after acceptance."""
    bench_switch.require_headroom(live)
    live.detail["last_label"] = label
    trial = {"label": label, "mode": mode, "intents": {str(a): list(v) for a, v in intents.items()}}
    trial["start"] = reference(live, trial=trial)
    plan(live, intents, mode)
    mark = frames(live)
    live.detail["last_trial"] = trial  # A previous stop cannot cover a lost new admission.
    handle = live.console.begin("group-plan-submit", host_args=(), timeout_s=max(live.timeout, 40))
    trial["accepted"] = handle.accepted
    if not handle.accepted:
        terminal = live.console.wait(handle)
        trial.update(ok=False, state="refused", error=terminal.get("result"), frames=frames(live) - mark,
                     terminal=terminal, status=live.call("group-status"))  # Member freshness, waits, reservations.
        live.call("group-plan-clear")
        return trial
    if stop:
        getattr(live.console, "sleep", time.sleep)(STOP_AFTER_S)
        trial["stop_policy"] = stop
        trial["stop_attempted"] = True
        stop_handle = live.console.begin("group-stop", host_args=(stop,), timeout_s=max(live.timeout, 10))
        trial["stop_id"] = getattr(stop_handle, "operation_id", None)
        trial["stop"] = live.console.wait(stop_handle, release=True)
        problems = group.stop_terminal_problems(trial["stop"])
        if problems:
            trial["stop_problems"] = problems
            end_on_uncertain_stop(live, problems, pending=handle)
    terminal = live.console.wait(handle, release=True)
    trial.update(terminal=terminal, ok=terminal.get("ok") is True, state=terminal.get("state"))
    read_group_end(live, trial, DRIVES)
    if stop:
        trial["stop_problems"] = stopped_plan_problems(trial)
        if trial["stop_problems"]:
            end_on_uncertain_stop(live, trial["stop_problems"])
    return trial


def check_settling(live, trial, drives):
    terminal = trial.get("stop_terminal") or trial.get("stop") or trial["terminal"]
    trial["settling"] = stopped_states(
        live, drives=drives, after=stops.last_operation(terminal),
        binding=terminal.get("binding_generation", terminal.get("generation")),
        serial=(terminal.get("host_serial") or {}).get("generation"))
    try:
        require_stationary(trial["settling"], drives)
    except probe.BenchError as error:
        trial["stop_problems"] = [str(error)]
        end_on_uncertain_stop(live, trial["stop_problems"])


def read_group_end(live, trial, drives):
    check_settling(live, trial, drives)
    last = max(row["operation_id"] for row in trial["settling"].values())
    trial["end_read"], trial["end"] = group_state(live, drives, after=last)
    for member in trial["end_read"]["members"]:
        address = member["address"]
        end = trial["end"][address]
        settled = trial["settling"][address]
        if (member["raw_alarm"] or member["raw_motion"] & (starts.RUNNING | starts.ALARM | starts.RELEASED)
                or any(abs(end - stops.position(sample)) > stops.SETTLE_COUNTS for sample in (settled["first"], settled))):
            trial["stop_problems"] = ["drive %d group read contradicts standstill" % address]
            end_on_uncertain_stop(live, trial["stop_problems"])


def end_on_uncertain_stop(live, problems, *, pending=None):
    """Prepared stop fast to every member, standstill from fresh reads, then end the case."""
    trial = live.detail["last_trial"]
    trial["prepared_stops_attempted"] = True
    prepared_stops(live)
    if pending is not None:
        trial["terminal"] = live.console.wait(pending, release=True)
    try:
        for a in DRIVES:
            probe.observe_stopped(live.console, address=a, timeout_s=live.timeout, stable=True)
    except probe.BenchError as error:
        raise probe.BenchError("standstill not shown after the prepared stops (%s): live motion ends" % error)
    raise probe.BenchError("group stop evidence uncertain: %s; prepared stops sent, case ends" % "; ".join(problems))


def _at_targets(trial, targets, tolerance):
    """Keep the endpoint evidence before deciding whether to submit another move."""
    trial["targets"] = targets
    if trial.get("ok") is not True:
        return False
    trial["errors"] = endpoint_errors(targets, trial["end"])
    return all(abs(error) <= tolerance for error in trial["errors"].values())


def run_g1(live, origins):
    trials = live.detail["G1"] = []
    targets = {a: ("absolute", v) for a, v in OFFSETS.items()}
    home = {a: ("absolute", 0) for a in DRIVES}
    for mode in ("staged", "sequential"):
        for index in range(live.args.g1_runs):
            intents = targets if index % 2 == 0 else home
            t = submit(live, intents, mode, "G1 %s %d" % (mode, index + 1))
            trials.append(t)
            if not _at_targets(t, member_targets(origins, intents, t["start"]), live.args.tolerance):
                return trials
    return trials


def run_g2(live, origins):
    """Member 1's absolute target is its read position while 2 and 4 would move: refused before any frame."""
    _, positions = group_state(live)
    intents = {1: ("absolute", positions[1] - origins[1]), 2: ("absolute", OFFSETS[2]), 4: ("absolute", OFFSETS[4])}
    return submit(live, intents, "staged", "G2")


def run_g3(live, origins):
    trials = live.detail["G3"] = []
    target = {a: ("absolute", v) for a, v in LONG.items()}
    for policy in ("normal", "fast"):
        stopped = submit(live, target, "staged", "G3 %s stopped" % policy, stop=policy)
        trials.append(stopped)
        stopped["stop_problems"] = stopped_plan_problems(stopped)
        if stopped["stop_problems"]:
            break
        native = member_targets(origins, target, stopped["start"])
        stopped["short"] = endpoint_errors(native, stopped["end"])
        if any(abs(v) <= 100 for v in stopped["short"].values()):
            break
        resumed = submit(live, target, "staged", "G3 %s resumed" % policy)
        trials.append(resumed)
        if not _at_targets(resumed, native, live.args.tolerance):
            break
        back = submit(live, {a: ("absolute", 0) for a in DRIVES}, "staged", "G3 %s return" % policy)
        trials.append(back)
        if not _at_targets(back, origins, live.args.tolerance):
            break
    return trials


def run_g4(live, origins):
    trials = live.detail["G4"] = []
    back = {1: ("absolute", 0), 2: ("relative", -MIXED[2][1]), 4: ("absolute", 0)}
    for label, intents in (("G4 mixed", MIXED), ("G4 return", back)):
        t = submit(live, intents, "sequential", label)
        trials.append(t)
        if not _at_targets(t, member_targets(origins, intents, t["start"]), live.args.tolerance):
            break
    return trials


def selected_ready(live, address, *, moving=False):
    """Keep R1's post-group snapshot distinct from the original profile."""
    pin = live.detail["profiles"][address]
    relation = group.evidence(live, address) if moving else None
    if relation:
        proof = pin.setdefault("selected_relation", {"evidence": relation, "checks": []})
        live.snapshots["position_relation"] = proof
        expected = dict(binding_generation=pin["binding"], serial_generation=pin["serial"])
        p = position.qualify(live, address, proof, expected_binding=expected)
    else:
        p, _ = checked_profile(live, address, binding=pin["binding"], serial=pin["serial"])
        if moving and (records.needs_activation(address, p["current"][0]) or p.get("start_speed_relation_required") is not False):
            position._refuse(address, "independent selected evidence required")
    if "selected" not in pin:
        expected = [*pin["words"][:3], RPM, 0, R1_GROUP]
        if p["current"] != expected:
            pin["unexpected_selected"] = p["current"]
            raise probe.BenchError("drive %d selected snapshot differs from the group stage" % address)
        pin["selected"] = list(p["current"])
    if p["current"][0] != pin["words"][0] or p["original"] != pin["selected"]:
        raise probe.BenchError("drive %d selected profile snapshot changed" % address)


def selected_move(live, address, steps, *, stop_after=None):
    selected_ready(live, address, moving=True)
    io = live.checked("io", driver_args=("read",), address=address)
    pin = live.detail["profiles"][address]
    if "selected_relation" in pin:
        config = live.checked("read-config", address=address)
        state = live.checked("read-state", address=address)
        position.check_pre_start(live, address, io, config, state)
        sample = dict(stops.sample(state), target=state["target"], binding=state["generation"],
                      serial=state["host_serial"]["generation"])
    else:
        sample = live.read_state(address)
    if (not stops.current_sample(sample, address, 0, pin["binding"], pin["serial"]) or stops.position(sample) is None
            or stops.moving(sample) or sample["alarm"] or sample["motion"] & (starts.ALARM | starts.RELEASED)):
        raise probe.BenchError("drive %d lacks a current stationary start position" % address)
    start = stops.position(sample)
    out = live.detail["last_trial"] = {"address": address, "steps": steps, "start": start, "start_read": sample}
    handle = live.console.begin("move-relative", move_args=(str(steps), "steps", "native", str(RPM), "configured"),
                                address=address, timeout_s=max(live.timeout, steps / (RPM * 1000 / 60) + 10))
    out["accepted"] = handle.accepted
    if stop_after and handle.accepted:
        getattr(live.console, "sleep", time.sleep)(stop_after)
        out["stop_attempted"] = True
        stop = out["stop_terminal"] = live.call("stop", stop_policy="fast", address=address)
        out["stop"] = stop.get("outcome")
        if (not stop_confirmed(stop, [address]) or stop.get("stop_policy") != "fast"
                or stop["operation_id"] <= handle.operation_id or stop.get("target") != address
                or stop.get("generation") != pin["binding"]
                or (stop.get("host_serial") or {}).get("generation") != pin["serial"]):
            out["stop_refused"] = stop.get("result") == "unavailable" and _refused_before_tx(stop)
            out["stop_problems"] = ["drive %d stop %s" % (address, out["stop"])]
            end_on_uncertain_stop(live, out["stop_problems"], pending=handle)
    terminal = out["terminal"] = live.console.wait(handle, release=True)
    if handle.accepted and (terminal.get("operation_id") != handle.operation_id or handle.operation_id <= sample["operation_id"]
                            or terminal.get("address") != address or terminal.get("target") != address
                            or terminal.get("generation") != pin["binding"]
                            or (terminal.get("host_serial") or {}).get("generation") != pin["serial"]):
        raise probe.BenchError("drive %d move differs from the selected start" % address)
    out.update(outcome=terminal.get("outcome"), ok=terminal.get("ok"), execution=terminal.get("execution"),
               interrupted_by_stop=terminal.get("interrupted_by_stop"))
    check_settling(live, out, (address,))
    end = stops.position(out["settling"][address])
    out.update(end=end, travel=None if start is None else end - start, settled=True)
    return out


def r1_group_move(live, address):
    """One-member group move of R1_GROUP on ``address``, then group clear."""
    joined = live.checked("group-set", host_args=(str(address),), timeout_s=max(live.timeout, 10))
    try:
        group.qualify(live, joined, (address,))
        start_read, before = group_state(live, (address,))
        group.check(live, (address,))
        out = live.detail["last_trial"] = {"address": address, "start_read": start_read}
        handle = live.console.begin("group-move", host_args=("relative", str(R1_GROUP), "steps", "native", str(RPM),
                                                             "configured", "start", "staged", "on-failure", "stop", "fast"),
                                    timeout_s=max(live.timeout, 20))
        out["accepted"] = handle.accepted
        terminal = live.console.wait(handle, release=True)
        out.update(ok=terminal.get("ok"), state=terminal.get("state"), terminal=terminal)
        if out["ok"] and ([m["address"] for m in terminal["members"]] != [address]
                          or not group.same_declaration(terminal, live.snapshots["member_relations"][address])
                          or terminal["members"][0]["effective_native"] != R1_GROUP):
            raise probe.BenchError("drive %d one-member group result differs from the plan" % address)
        read_group_end(live, out, (address,))
    finally:
        live.checked("group-clear")
    out["travel"] = out["end"][address] - before[address]
    return out


def restore_selected(live, address):
    """Restore the post-group snapshot once, leaving it open for the baseline check."""
    pin = live.detail["profiles"][address]
    if "selected" not in pin or pin.get("selected_restore_attempted"):
        raise probe.BenchError("drive %d has no pending selected restore" % address)
    pin["selected_restore_attempted"] = True
    selected_ready(live, address)
    restored = motion.restore_profile(live.console, timeout_s=live.timeout)
    if (restored["address"] != address or restored["write_binding_generation"] != pin["binding"]
            or restored["write_serial_generation"] != pin["serial"]
            or restored["serial_generation"] != pin["serial"] or restored["write_execution_unknown"]
            or restored["restore_unsettled"] or restored["original"] != pin["selected"]):
        raise probe.BenchError("drive %d selected restore differs from its pin" % address)
    read, _ = checked_profile(live, address, binding=pin["binding"], serial=pin["serial"])
    return {"address": address, "original": pin["selected"], "restored": restored["current"],
            "readback": read["current"], "equal": read["current"] == read["original"] == pin["selected"]}


def _r1_reads_ok(row):
    return row["probe"] == "success" and row["identity"] and row["config"] and row["state"]


def _r1_move_ok(move, target):
    if target == R1_MOVE and (move.get("outcome") != "observed" or move.get("execution") != "acknowledged"):
        return False
    return (move.get("accepted") is True and move["ok"] and move["travel"] is not None
            and abs(move["travel"] - target) <= 2)


def _r1_stop_ok(stop):
    return (stop.get("accepted") is True and stop.get("execution") == "acknowledged"
            and stop.get("outcome") == "cancelled" and stop.get("interrupted_by_stop") is True
            and stop.get("stop") == "observed" and stop.get("settled") is True
            and stop.get("travel") is not None and 0 < stop["travel"] < R1_STOP_MOVE)


def run_r1(live, rows):
    """Per drive: reads; the independently qualified one-member group move;
    the selected moves on one snapshot; that snapshot restored, read back and
    compared on the same drive before the next drive is selected. Rows go to
    the caller's list as they start, so an error keeps the evidence."""
    for a in DRIVES:
        row = {"address": a}
        rows.append(row)
        row["probe"] = live.call("probe", address=a).get("outcome")
        row["identity"] = live.call("read-identity", address=a).get("ok")
        row["config"] = live.call("read-config", address=a).get("ok")
        row["state"] = live.call("read-state", address=a).get("ok")
        if not _r1_reads_ok(row):
            raise probe.BenchError("drive %d initial reads failed" % a)
        pin_original(live, a)
        row["group"] = r1_group_move(live, a)
        if not _r1_move_ok(row["group"], R1_GROUP):
            raise probe.BenchError("drive %d group move failed or missed its target" % a)
        row["move"] = selected_move(live, a, R1_MOVE)
        if not _r1_move_ok(row["move"], R1_MOVE) or not row["move"]["settled"]:
            raise probe.BenchError("drive %d selected move failed or did not settle at the target" % a)
        row["stop_fast"] = selected_move(live, a, R1_STOP_MOVE, stop_after=1.0)
        if not _r1_stop_ok(row["stop_fast"]):
            raise probe.BenchError("drive %d move interruption or stop not confirmed" % a)
        row["profile"] = restore_selected(live, a)
        if not row["profile"]["equal"]:
            raise probe.BenchError("drive %d profile words read back %s after the restore of %s; no other drive selected"
                                   % (a, row["profile"]["readback"], row["profile"]["original"]))
        row["baseline"] = restore_original(live, a, selected=True)
    return rows


def r1_problems(rows):
    problems = []
    for r in rows:
        a = r["address"]
        if not _r1_reads_ok(r):
            problems.append("%d reads %s/%s/%s/%s" % (a, r["probe"], r["identity"], r["config"], r["state"]))
        m = r["move"]
        if not _r1_move_ok(m, R1_MOVE) or not m.get("settled"):
            problems.append("%d move %s travel %s" % (a, m["outcome"], m["travel"]))
        s = r["stop_fast"]
        if not _r1_stop_ok(s):
            problems.append("%d move %s interrupted %s stop fast %s travel %s settled %s" %
                            (a, s.get("outcome"), s.get("interrupted_by_stop"), s.get("stop"), s.get("travel"), s.get("settled")))
        g = r["group"]
        if not _r1_move_ok(g, R1_GROUP):
            problems.append("%d group %s travel %s" % (a, g["state"], g["travel"]))
        p = r.get("profile") or {}
        if (p.get("address") != a or p.get("equal") is not True or not p.get("original")
                or p.get("original") != p.get("restored") or p.get("original") != p.get("readback")):
            problems.append("%d profile read back %s, snapshot %s" % (a, p.get("readback"), p.get("original")))
        pin = r.get("baseline") or {}
        if (pin.get("address") != a or pin.get("verified") is not True or not pin.get("words")
                or pin["words"] != pin.get("readback") or pin.get("selected") != p.get("original")):
            problems.append("%d original profile not verified" % a)
    return problems


def group_verdict(live, case, level, verdict, reason):
    """Keep the attempted case verdict and prevent a later case on failure."""
    live.run.verdict(case, level, verdict, reason, ["multi.json"])
    if verdict != "PASS":
        raise probe.BenchError("%s %s: %s" % (case, verdict, reason))


def case_motion(live):
    selected = selected_cases(live.args)
    live.detail["motion"] = False
    try:
        origins = install_coordinates(live, preflight="R1" in selected)
    except BaseException:
        if live.console.synchronized:
            live.checked("group-clear")
        raise
    live.detail["origins"] = origins
    live.detail["motion"] = True
    if "G1" in selected:
        g1 = run_g1(live, origins)
        verdict, reason, live.detail["G1_timing"] = g1_verdict(g1, live.args.tolerance)
        group_verdict(live, "G1", "drive-reported", verdict, reason)
    if "G2" in selected:
        run_g2_case(live, origins)
    if "G3" in selected:
        run_g3_case(live, origins)
    if "G4" in selected:
        g4 = run_g4(live, origins)
        group_verdict(live, "G4", "drive-reported", *g_verdict(g4, live.args.tolerance))
    live.checked("group-clear")
    if "R1" in selected:
        rows = live.detail["R1"] = []
        run_r1(live, rows)
        problems = r1_problems(rows)
        live.run.verdict("R1", "drive-reported", "PASS" if not problems else "FAIL", "; ".join(problems) or
                         "reads, group +%d, +%d, stop fast, profile restored and read back equal on each drive"
                         % (R1_GROUP, R1_MOVE), ["multi.json"])
    live.detail["motion"] = False


def motion_session(live):
    """Keep the current selection on any failed stop, trial or restoration."""
    live.run.hold_selection = True
    r1 = "R1" in selected_cases(live.args)
    if not r1:
        for address in DRIVES:
            pin_original(live, address)
    try:
        case_motion(live)
    except BaseException:
        # A partial plan may have changed a profile. No generic stage or
        # second restore can reconcile a lost write or an interrupted run.
        trial = live.detail.get("last_trial", {})
        if live.console.synchronized and live.detail.get("motion", True) and not trial.get("prepared_stops_attempted"):
            trial["prepared_stops_attempted"] = True
            prepared_stops(live)
            for address in DRIVES:
                probe.observe_stopped(live.console, address=address, timeout_s=live.timeout, stable=True)
        raise
    finish_profiles(live, restored=r1)


def finish_profiles(live, *, restored=False, check_stops=None):
    """A single final cleanup. Leave selection unchanged if a stop or inverse fails."""
    live.run.hold_selection = True
    if _policy_stops(live.detail.get("last_trial", {})):
        raise probe.BenchError("prior stop on an aborted plan, no replay or restoration writes")
    group.cleanup_stops(live)
    if check_stops:
        check_stops(live)
    else:
        for address in DRIVES:
            probe.observe_stopped(live.console, address=address, timeout_s=live.timeout, stable=True)
    if not restored:
        for address in DRIVES:
            restore_original(live, address)
    live.run.hold_selection = False


def run_g2_case(live, origins):
    live.detail["G2"] = {}
    g2 = run_g2(live, origins)
    live.detail["G2"] = g2
    group_verdict(live, "G2", "sent", *g2_verdict(g2, origins))


def run_g3_case(live, origins):
    g3 = run_g3(live, origins)
    stopped = [t for t in g3 if t["label"].endswith("stopped")]
    others = [t for t in g3 if not t["label"].endswith("stopped")]
    verdict, reason = g_verdict(others, live.args.tolerance)
    problems = [problem for t in stopped for problem in stopped_plan_problems(t)]
    if problems or len(stopped) != 2 or len(others) != 4:
        verdict = "FAIL"
        reason += "; " + ("; ".join(problems) or "incomplete stop, resume and return sequence")
    group_verdict(live, "G3", "drive-reported", verdict, reason + "; stopped short by %s" % [t.get("short") for t in stopped])


# --------------------------------------------------------------------------
# Scenario record and main

def selected_cases(args):
    cases = GROUPS[args.group]
    return [c for c in cases if not args.cases or c in args.cases]


def write_list(group):
    if group != "MOTION":
        return []
    keys = ("profile.acceleration", "profile.deceleration", "profile.speed", "profile.target")
    return [{"drive": a, "key": k, "index": None, "candidate": None} for a in DRIVES for k in keys]


def scenario_record(args, image, commit, baseline):
    cases = [{"id": c, "required": True, "assertion": CASES[c]["assertion"], "required_levels": CASES[c]["levels"]}
             for c in selected_cases(args)]
    entries = write_list(args.group)
    facts = starts.facts()
    group.plan_relations(args, baseline, facts)
    plan_ = records.restoration_plan(baseline, entries, args.image_level, facts)
    group_steps = ("per plan: group read state, group show, group reference per member, group plan begin start MODE "
                   "on-failure stop fast, group plan add N absolute V steps motor 60 configured (or relative V steps "
                   "native), group plan submit, [group stop normal|fast 1.5 s in], check settling, group read state")
    r1_steps = ("R1 per drive: probe, read identity/config/state, pin original six words; group set N; group move relative 500 steps native "
                "60 configured start staged on-failure stop fast; group clear; motion-profile read (the drive's "
                "snapshot); move relative 1000; move relative 3000 and stop fast 1 s in; motion-profile restore; "
                "motion-profile read (compared with the snapshot); stage and verify the original baseline before reselection")
    commands = {
        "D1": ["debug raw; stats; per drive 1, 2, 4: probe, read identity; stats"],
        "D2": ["stats; discover %s; discover inspect until INTERLOCK; stats; probe 4 (refused); stats; discover restore "
               "(refused); recover; discover restore; discover inspect; discover finish; probe 1" % " ".join(PAST_SILENT)],
        "D3": ["stats; discover %s; discover inspect until INTERLOCK; discover restore (refused); recover; discover "
               "restore; discover inspect; discover finish; probe 1" % " ".join(SCAN)],
        "MOTION": ["inspect every member after group set and axis changes, install supplied minima on this declaration "
                   "and recheck before every plan. R1 checks all drives before motion, then binds each single member "
                   "and the selected axis separately.",
                   "before G1-G4 pin six baseline profile words per member; group set 1 2 4; "
                   "group read state; group axis N config set command 1000; group read state; group "
                   "show; group reference N ... command-coordinate-qualified; group axis N origin POSITION",
                   r1_steps if "R1" in selected_cases(args) else group_steps,
                   "after each completed move or stop: two stationary state reads per member within one count",
                   "stop fast 1, 2, 4; after G1-G4 restore each pinned profile and verify all six words before reselection"],
    }[args.group]
    bounds = {"exposure": EXPOSURE[args.group], "rpm": RPM, "offsets": OFFSETS, "long": LONG,
              "mixed": {str(a): list(v) for a, v in MIXED.items()}, "g1_runs_per_mode": args.g1_runs,
              "stop_after_s": STOP_AFTER_S, "r1": [R1_MOVE, R1_STOP_MOVE, R1_GROUP], "tolerance": args.tolerance}
    return dict(image=image, commit=commit, port=args.port,
                drives=[{"address": a, "required_enabled": True} for a in DRIVES], terminals=[],
                commands=commands, cases=cases, running_members=[], write_list=entries, bounds=bounds,
                prepared_stop=["group stop fast; addressed fast only on members with no prior stop TX"],
                restoration_plan=plan_, left_changed=[],
                expected_evidence={c: "multi.json and the session logs" for c in selected_cases(args)},
                abort_conditions=["an alarm in any read", "an unexpected refusal, failed or uncertain write (no replay)",
                                  "a member without two stable zero-speed reads with RUNNING clear",
                                  "a member that does not complete (failure policy stop fast)",
                                  "console framing or evidence failure"],
                cleanup=["prepared stops", "on failure hold selection and pins for reconciliation, no replay",
                         "verify every restored profile before reselection", "group clear", "bench outputs off",
                         "ending reads", "close COM13"],
                max_age_ms=records.MAX_AGE_MS, facts=facts, image_level=args.image_level)


def arguments(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", default="COM13")
    parser.add_argument("--group", choices=tuple(GROUPS), required=True)
    parser.add_argument("--group-relations", type=group.relations, metavar="PATH",
                        help="MOTION: JSON list of independent per-drive start-speed records")
    parser.add_argument("--run-dir", type=Path, required=True)
    parser.add_argument("--firmware", type=Path, required=True, help="running image (SHA-256 recorded)")
    parser.add_argument("--commit", required=True)
    parser.add_argument("--image-level", default="19")
    parser.add_argument("--timeout", type=float, default=5.0)
    parser.add_argument("--cases", nargs="+", choices=GROUPS["MOTION"], help="MOTION: G1-G4 (default) or R1 alone")
    parser.add_argument("--g1-runs", type=int, default=G1_RUNS,
                        help="G1 plans per start mode, alternating target and origin (even, 2..%d)" % G1_RUNS)
    parser.add_argument("--tolerance", type=int, default=2,
                        help="endpoint tolerance in increments (drive 4's recorded feedback offset is 1-2)")
    args = parser.parse_args(argv)
    if args.group_relations and args.group != "MOTION":
        parser.error("--group-relations requires MOTION")
    if args.port != records.FIXTURE["board"]["port"]:
        parser.error("the wired bench is on %s" % records.FIXTURE["board"]["port"])
    if not 2 <= args.g1_runs <= G1_RUNS or args.g1_runs % 2:
        parser.error("--g1-runs is even, 2..%d, so every member ends at its origin" % G1_RUNS)
    if args.cases and args.group != "MOTION":
        parser.error("--cases selects MOTION cases")
    if args.group == "MOTION":
        if not args.cases:
            args.cases = ["G1", "G2", "G3", "G4"]
        if "R1" in args.cases and len(args.cases) != 1:
            parser.error("run --cases R1 separately after group profile restoration")
    return args


def check_motion_evidence(record, baseline):
    """Require the fixture's independent speed source before reserving a run."""
    owner = records.FIXTURE["y0_owner"]
    start_word = baseline["drives"][str(owner)]["reads"]["motion-profile"]["raw"][0]
    if records.needs_activation(owner, start_word) and not record["facts"][str(owner)].get("group_relation"):
        position._refuse(owner, "word 30 needs independent minimum and activation evidence")


def run_folder(args, *, check_board=None, **transport):
    folder = records.RunFolder.from_path(args.run_dir)
    if folder.prompt != "19":
        raise SystemExit("multi-drive run folders are wired bench 19 (YYYY-MM-DD_wb19_slug)")
    image = {"path": args.firmware.as_posix(), "sha256": records.sha256_file(args.firmware)}
    baseline = records.load_baseline()
    record = scenario_record(args, image, args.commit, baseline)
    if args.group == "MOTION":
        check_motion_evidence(record, baseline)
    folder.create()
    scenario = records.write_scenario(folder, **json.loads(json.dumps(record)))
    run = _Run(scenario, folder)
    live = Live(run, baseline, args)
    error, port_closed = None, False

    def work(console):
        baseline_before(live)
        try:
            if args.group == "D1":
                case_d1(live)
            elif args.group in ("D2", "D3"):
                boundary(live, PAST_SILENT if args.group == "D2" else SCAN, args.group)
            else:
                motion_session(live)
        finally:
            _finish(console, run, live.timeout)

    try:
        (check_board or records.check_board)(args.port)
        summary = session(folder, live, work, debug="raw" if args.group == "D1" else None, **transport)
        port_closed = summary["port_closed"]
    except (Exception, KeyboardInterrupt) as caught:
        error = caught
        run.deviations.append("run stopped: %s" % caught)
        if args.group in ("D2", "D3") and live.detail.get(args.group, {}).get("verdict") == "PASS":
            run.verdict(args.group, "drive-reported", "FAIL", "scan passed but session failed: %s" % caught,
                        ["multi.json", "summary.json"])
    folder.write_json("multi.json", {"group": args.group, "detail": live.detail, "events": live.events[-800:],
                                     "samples": live.samples[-2000:], "error": str(error) if error else None})
    for name in ("baseline_before.json", "ending_reads.json"):
        if not (folder / name).exists():
            folder.write_json(name, {"recorded": False, "reason": "no session reached it: %s" % error})
    cases = []
    for case in scenario["cases"]:
        state = run.cases[case["id"]]
        for level in case["required_levels"]:
            if level not in state["verdicts"]:
                if case["id"] in live.detail:
                    run.verdict(case["id"], level, "FAIL", "interrupted: %s" % (error or "no verdict"))
                else:
                    run.verdict(case["id"], level, "NOT RUN", "not reached: %s" % (error or "no verdict"))
        cases.append({**case, "verdicts": state["verdicts"], "reason": state["reason"],
                      "evidence": [p for p in state["evidence"] + ["multi.json"] if (folder / p).exists()]})
    for entry in scenario["write_list"]:
        if (entry["drive"], entry["key"], entry.get("index")) not in run.fields:
            value = (records.baseline_field(baseline, entry["drive"], entry["key"]) or {}).get("value")
            window = run.fields.get((entry["drive"], "profile.acceleration", None))
            if window and window["restored"]:
                run.field(entry, baseline=value, ending=value, restored=True,
                          reason="restored and read back with the drive's 0x0021/5 stage window")
    records.write_result(folder, commit=args.commit, image=image, cases=cases,
                         restoration={"outputs_off": run.outputs_off, "fields": list(run.fields.values()),
                                      "drives": run.drives, "port_closed": port_closed},
                         deviations=run.deviations)
    report = records.check_run(folder.path)
    print(json.dumps({"cases": {c["id"]: c["verdicts"] for c in cases}, "check": report}, indent=1))
    return records.check_exit(report)


def main(argv=None):
    return run_folder(arguments(argv))


if __name__ == "__main__":
    sys.exit(main())
