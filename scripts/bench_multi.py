#!/usr/bin/env python3
"""Wired bench 19: discovery past a silent address, group absolute targets and
the short per-drive regression.

One run folder per invocation (``build/bench/<date>_wb19_<slug>/``), one
console session, ordinary console routes only (``bench_probe.Console``):

- D1 probe and identity of drives 1, 2 and 4 with ``debug raw``: one checked
  reply per request; the runner's received bytes grow by exactly the expected
  reply lengths and nothing is discarded (no foreign bytes).
- D2 ``discover addresses 1 8 past-silent identity requests 32``: responders
  1, 2, 4 with identity, silent 3 and 5-8, one settle per silence except the
  last, no late byte; the scan ends in INTERLOCK with the boundary required;
  ordinary traffic and ``discover restore`` are refused until the operator's
  ``recover``; then restore and finish.
- D3 the same scan without ``past-silent``: today's interlock at address 3.
- MOTION (one session, cases G1-G4 and R1): per-member host coordinates
  (command scale 1000, a caller-qualified reference at the read position, the
  origin there) and absolute group plans; R1 per drive with all drives powered.
  R1 restores each drive's profile words from that drive's own snapshot, reads
  them back and compares them before it forgets the snapshot or selects the
  next drive; its group move runs first, since a restore can revoke the
  drive's start-speed relation for group moves until a restart (audit F3).
  The words the group plans changed (0x0021/5) are restored at the end through
  the stage route.

Every motion case is finite. What ends motion is the move's own end, the
prepared ``group stop fast`` and ``stop fast`` to every drive (sent if a trial
raises or loses the console), or a group stop of the case itself. No write is
replayed. Deferred and NOT RUN cases (B1-B5, K1, E1) are recorded in the
report; this tool sends nothing for them.
"""
import argparse
import json
import statistics
import sys
import time

from pathlib import Path

import bench_input_starts as starts
import bench_motion as motion
import bench_probe as probe
import bench_records as records
import bench_stop_inputs as stops
import bench_switch
from bench_scenarios import _Run, _finish, _preflight, _stop_restore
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
# Stop evidence after a group stop (wired bench 20 G3): 78 ms after the stop
# terminal drive 1 reported RUNNING clear but speed word 33, 0 by the next read
# (0.3 s), its position unchanged throughout 3 s of back-to-back reads.
STOP_SETTLE_S = 2.0
G3_LATER = 5                                # G3 diagnostic admissions after a refusal, 1 s apart.
R1_MOVE, R1_STOP_MOVE, R1_GROUP = 1000, 3000, 500
RUNNING_BIT = 4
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
                          "identity_known": f["identity_known"], "identity": f["identity"]} for f in scan["findings"]],
            "silent": scan.get("silent"), "settles": scan.get("settles"), "settle": scan.get("settle"),
            "late_bytes": scan.get("late_bytes"), "boundary_required": scan.get("boundary_required"),
            "boundary_crossed": scan.get("boundary_crossed"), "restored": scan["restored"]}


def d2_problems(ended: dict, refusals: dict, restored: dict) -> list:
    problems = []
    found = [(f["address"], f["outcome"], f["identity_known"], f["identity"][2]) for f in ended["findings"]]
    if found != [(a, 1, True, a) for a in DRIVES]:
        problems.append("findings %s" % found)
    if ended["silent"] != EXPECTED_SILENT:
        problems.append("silent %s" % ended["silent"])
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
    problems = []
    found = [(f["address"], f["outcome"]) for f in ended["findings"]]
    if found != [(1, 1), (2, 1), (3, 5)]:
        problems.append("findings %s" % found)
    if (ended["phase"], ended["outcome"], ended["silent"], ended["settles"]) != (4, 6, [], 0):
        problems.append("end phase %s outcome %s silent %s settles %s" % (
            ended["phase"], ended["outcome"], ended["silent"], ended["settles"]))
    if refusals.get("restore") != "recovery_required":
        problems.append("restore before recover: %s" % refusals.get("restore"))
    if (restored["phase"], restored["restored"]) != (5, True):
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
    """Why a group stop mid-plan is not shown: the stop result not observed for
    every member, a member still running or at speed, or a member that never
    moved (its stop proves nothing). Empty means the stop evidence holds."""
    problems = []
    members = {m.get("address"): m for m in (stop_terminal or {}).get("members", [])}
    if not stop_terminal or stop_terminal.get("ok") is not True:
        problems.append("group stop %s" % ((stop_terminal or {}).get("state") or (stop_terminal or {}).get("result")))
    for a in DRIVES:
        m = members.get(a)
        if not m or m.get("completion") != "observed":
            problems.append("drive %d stop %s" % (a, m and m.get("completion")))
        st = states.get(a)
        if not st or st["motion"] & RUNNING_BIT or st["speed"]:
            problems.append("drive %d not reported stopped" % a)
        if start.get(a) is None or end.get(a) is None or start[a] == end[a]:
            problems.append("drive %d did not move" % a)
    return problems


def all_stopped(states: dict) -> bool:
    return all(states.get(a) and not states[a]["motion"] & RUNNING_BIT and not states[a]["speed"] for a in DRIVES)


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
        deadline = time.monotonic() + limit_s
        while True:
            scan = self.checked("discover", host_args=("inspect",))["scan"]
            if scan["phase"] in (4, 5) or time.monotonic() > deadline:
                return scan
            time.sleep(0.05)


def prepared_stops(live):
    """Group stop fast, then stop fast to every drive; never retried here.

    Since D21 the firmware admits a stop to any configured drive (selected,
    group member or board-table address) without a checked reply. A stop refused
    ``unavailable`` was refused before TX: an older image or an unconfigured address
    (wired bench 20 b4). One ``read state`` binds that drive and one new stop fast
    follows; nothing sent is ever replayed.
    """
    for name, kwargs in (("group-stop", {"host_args": ("fast",)}),
                         *(("stop", {"stop_policy": "fast", "address": a}) for a in DRIVES)):
        try:
            reply = live.call(name, **kwargs)
            if name == "stop" and reply.get("result") == "unavailable":
                live.call("read-state", address=kwargs["address"])
                live.call(name, **kwargs)
        except Exception as error:  # noqa: BLE001 - recorded, not retried.
            live.detail.setdefault("prepared_stop_errors", []).append("%s: %s" % (name, error))


def session(folder, live, work, *, debug=None):
    def run(console, record):
        live.console = console
        try:
            work(console)
        except BaseException:
            if console.synchronized and live.detail.get("motion"):
                prepared_stops(live)
            raise
        record["workload_verified"] = True

    return run_recorded(port=live.args.port, scenario="multi-drive", inputs={"group": live.args.group}, run=run,
                        address=1, timeout_s=live.timeout, firmware=live.args.firmware, refresh=False, debug=debug,
                        paths=dict(summary=folder / "summary.json", jsonl=folder / "session.jsonl",
                                   console=folder / "console.log"),
                        max_records=200000, max_bytes=64 * 1024 * 1024)


def baseline_before(live, recovery=False):
    """Refuse unless every drive's I/O words equal the baseline and the declarations agree.

    A recovery run records the difference as a deviation instead: its BASE entry and ending
    restoration return the drives from a stopped run's state. Active bench outputs still refuse."""
    _preflight(live.console, live.run, live.timeout)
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
    before = frames(live)
    begun = live.checked("discover", host_args=scan_tokens)
    ended = live.inspect()
    refusals = {}
    if cid == "D2":
        mark = frames(live)
        refusals["probe"] = live.call("probe", address=4).get("result")
        refusals["frames"] = frames(live) - mark
    refusals["restore"] = live.call("discover", host_args=("restore",)).get("result")
    recovered = live.call("recover")
    restore = live.call("discover", host_args=("restore",))
    for _ in range(40):
        if restore.get("ok") or restore.get("result") != "recovery_required":
            break
        time.sleep(0.05)
        restore = live.call("discover", host_args=("restore",))
    restored = live.inspect()
    finished = live.call("discover", host_args=("finish",))
    after_probe = live.call("probe", address=1)
    detail = {"tokens": list(scan_tokens), "frames_before": before, "begin_result": begun.get("result"),
              "ended": scan_summary(ended), "refusals": refusals, "recover": {k: recovered.get(k) for k in ("ok", "result", "outcome")},
              "restore": restore.get("result"), "restored": scan_summary(restored), "finish": finished.get("result"),
              "probe_after": after_probe.get("outcome"), "scan_end": ended, "scan_restored": restored}
    live.detail[cid] = detail
    problems = (d2_problems if cid == "D2" else d3_problems)(detail["ended"], refusals, detail["restored"])
    if not finished.get("ok") or after_probe.get("outcome") != "success":
        problems.append("finish %s, probe after %s" % (finished.get("result"), after_probe.get("outcome")))
    live.run.verdict(cid, "drive-reported", "PASS" if not problems else "FAIL",
                     "; ".join(problems) or "findings %s, silent %s, settles %s" % (
                         [f["address"] for f in detail["ended"]["findings"]], detail["ended"]["silent"],
                         detail["ended"]["settles"]), ["multi.json"])


# --------------------------------------------------------------------------
# Motion cases

def stale_members(reply: dict) -> list:
    """Members whose own read succeeded but whose state the application did not keep as current."""
    return [m["address"] for m in reply.get("members", [])
            if m.get("read_state") == "succeeded" and m.get("status") == "OK" and not m.get("state_known")]


def group_state(live):
    """One group read; a read that succeeded on the wire but left a member's
    state not current (seen after a group stop, G3) is recorded and followed by
    one more explicit read. Any other failure stops the case."""
    reply = live.call("group-read-state", timeout_s=max(live.timeout, 10))
    if not reply.get("ok") and stale_members(reply):
        live.detail.setdefault("stale_reads", []).append({"after": live.detail.get("last_label"), "members": stale_members(reply),
                                                          "reply": reply})
        reply = live.call("group-read-state", timeout_s=max(live.timeout, 10))
    if not reply.get("ok"):
        raise probe.BenchError("group-read-state failed: %s" % [(m["address"], m.get("read_state"), m.get("state_known"))
                                                                for m in reply.get("members", [])])
    return reply, {m["address"]: signed_position(m["raw_position"]) for m in reply["members"]}


def signed_position(raw: int) -> int:
    """The raw 32-bit feedback word as the signed position the reference and
    origin take (a caller fact). Unsigned, drive 2 at -225624 gave an origin
    of 4294741672 and every absolute plan was refused invalid (16 December)."""
    return raw - (1 << 32) if raw & 0x80000000 else raw


def install_coordinates(live):
    """Member scale, then a caller-qualified reference at the read position and the origin there."""
    live.checked("group-set", host_args=tuple(str(a) for a in DRIVES), timeout_s=max(live.timeout, 10))
    group_state(live)
    for a in DRIVES:
        live.checked("group-axis", host_args=(str(a), "config", "set", "command", SCALE))
    origins = dict(reference(live))
    for a in DRIVES:
        live.checked("group-axis", host_args=(str(a), "origin", str(origins[a])))
    return origins


def reference(live, positions=None):
    """Reinstall each member's command-coordinate reference from a fresh group read."""
    if positions is None:
        _, positions = group_state(live)
    show = live.checked("group-show")
    for m in show["members"]:
        a = m["address"]
        live.checked("group-reference", host_args=(
            str(a), str(show["declaration"]), str(show["binding_generation"]), str(m["configuration_generation"]),
            str(m["configuration_operation_id"]), str(m["motion_operation_id"]), str(positions[a]), "0",
            "command-coordinate-qualified"))
    return positions


def plan(live, intents, mode):
    live.checked("group-plan-begin", host_args=("start", mode, "on-failure", "stop", "fast"))
    for a in DRIVES:
        kind, value = intents[a]
        frame = "motor" if kind == "absolute" else "native"
        live.checked("group-plan-add", host_args=(str(a), kind, str(value), "steps", frame, str(RPM), "configured"))


def submit(live, intents, mode, label, *, stop=None):
    """One plan from fresh reads; optional group stop ``stop`` STOP_AFTER_S after acceptance."""
    bench_switch.require_headroom(live)
    live.detail["last_label"] = label
    starts_at = reference(live)
    plan(live, intents, mode)
    mark = frames(live)
    handle = live.console.begin("group-plan-submit", host_args=(), timeout_s=max(live.timeout, 40))
    trial = {"label": label, "mode": mode, "intents": {str(a): list(v) for a, v in intents.items()},
             "start": starts_at, "accepted": handle.accepted}
    if not handle.accepted:
        terminal = live.console.wait(handle)
        trial.update(ok=False, state="refused", error=terminal.get("result"), frames=frames(live) - mark,
                     terminal=terminal, status=live.call("group-status"))  # Member freshness, waits, reservations.
        live.call("group-plan-clear")
        return trial
    stop_handle = None
    if stop:
        time.sleep(STOP_AFTER_S)
        stop_handle = live.console.begin("group-stop", host_args=(stop,), timeout_s=max(live.timeout, 10))
    terminal = live.console.wait(handle, release=True)
    trial["terminal"] = terminal
    if stop:
        # Audit F2: no later plan unless the stop result and fresh reads show every member stopped.
        trial["stop"] = live.console.wait(stop_handle, release=True) if stop_handle.accepted else {"ok": False, "result": "refused"}
        states = stopped_states(live)
        _, positions = group_state(live)
        trial["end"] = positions
        trial["stop_problems"] = stop_problems(trial["stop"], states, starts_at, positions)
        if trial["stop_problems"]:
            end_on_uncertain_stop(live, trial["stop_problems"])
    else:
        states = stopped_states(live)
        if terminal.get("ok") is True:
            require_stationary(states)
        _, positions = group_state(live)
        trial["end"] = positions
    trial["ok"] = terminal.get("ok") is True
    trial["state"] = terminal.get("state")
    return trial


SETTLE_COUNTS = 1  # A stopped drive can settle by one feedback count (wired bench 20 H: 0.2-0.45 s after the stop).


def _near(a, b) -> bool:
    return a is not None and b is not None and abs(a - b) <= SETTLE_COUNTS


def stopped_states(live, limit_s=STOP_SETTLE_S) -> dict:
    """Member states after a stop or a completed plan, each member judged on
    its own reads, at most ``limit_s``. The speed word lags: with RUNNING clear
    it can stay nonzero, decaying or held, for about 260 ms while the position
    does not move, and a stopped drive can move one count (soak of 14 December
    2026, cases 12 and 14). A
    member is done after two reads in a row with RUNNING clear, speed 0 and
    positions within one count. A position more than one count from the
    member's first read is continued motion and ends the wait at once, so the
    prepared stops follow without delay. Reads only; the last sample of each
    member is returned for ``stop_problems``."""
    deadline = time.monotonic() + limit_s
    first, last, done = {}, {}, set()
    while True:
        for a in DRIVES:
            if a in done:
                continue
            s, prev = live.read_state(a), last.get(a)
            last[a] = s
            if not s:
                continue
            first.setdefault(a, stops.position(s))
            if first[a] is not None and stops.position(s) is not None and not _near(stops.position(s), first[a]):
                return last
            if (prev and not s["motion"] & RUNNING_BIT and not s["speed"] and not prev["motion"] & RUNNING_BIT
                    and not prev["speed"] and _near(stops.position(s), stops.position(prev))):
                done.add(a)
        if len(done) == len(DRIVES) or time.monotonic() > deadline:
            return last


def require_stationary(states: dict) -> None:
    """After a completed plan, every member's last sample must be stationary.
    The move terminal follows RUNNING; the speed word of the last member to
    finish stays nonzero for 110 ms or more after it (soak of 14 December 2026,
    case 12), and the application installs a reference only from a sample with
    speed 0. ``stopped_states`` waits for that; a member still not stationary
    at its limit ends the case."""
    moving = [a for a in DRIVES if not states.get(a) or states[a]["motion"] & RUNNING_BIT or states[a]["speed"]]
    if moving:
        raise probe.BenchError("members %s not stationary %.1f s after the completed plan" % (moving, STOP_SETTLE_S))


def member_states(live) -> dict:
    """Fresh read state of every member: {address: sample or None}."""
    return {a: live.read_state(a) for a in DRIVES}


def end_on_uncertain_stop(live, problems):
    """Prepared stop fast to every member, standstill from fresh reads, then end the case."""
    prepared_stops(live)
    try:
        for a in DRIVES:
            probe.observe_stopped(live.console, address=a, timeout_s=live.timeout)
    except probe.BenchError as error:
        raise probe.BenchError("standstill not shown after the prepared stops (%s): live motion ends" % error)
    raise probe.BenchError("group stop evidence uncertain: %s; prepared stops sent, case ends" % "; ".join(problems))


def run_g1(live, origins):
    trials = []
    targets = {a: ("absolute", v) for a, v in OFFSETS.items()}
    home = {a: ("absolute", 0) for a in DRIVES}
    for mode in ("staged", "sequential"):
        for index in range(live.args.g1_runs):
            intents = targets if index % 2 == 0 else home
            t = submit(live, intents, mode, "G1 %s %d" % (mode, index + 1))
            native = member_targets(origins, intents, t["start"])
            t["targets"] = native
            if t.get("ok"):
                t["errors"] = endpoint_errors(native, t["end"])
            trials.append(t)
            if not t.get("ok"):
                break
    return trials


def run_g2(live, origins):
    """Member 1's absolute target is its read position while 2 and 4 would move: refused before any frame."""
    _, positions = group_state(live)
    intents = {1: ("absolute", positions[1] - origins[1]), 2: ("absolute", OFFSETS[2]), 4: ("absolute", OFFSETS[4])}
    return submit(live, intents, "staged", "G2")


def run_g3(live, origins):
    trials = []
    target = {a: ("absolute", v) for a, v in LONG.items()}
    for policy in ("normal", "fast"):
        stopped = submit(live, target, "staged", "G3 %s stopped" % policy, stop=policy)
        native = member_targets(origins, target, stopped["start"])
        stopped["short"] = {a: stopped["end"][a] - native[a] for a in DRIVES} if stopped.get("end") else None
        trials.append(stopped)
        resumed = submit(live, target, "staged", "G3 %s resumed" % policy)
        resumed["targets"] = native
        if resumed.get("ok"):
            resumed["errors"] = endpoint_errors(native, resumed["end"])
        # Diagnostic after a refusal before any frame: new admissions 1 s apart,
        # each from fresh reads, measure how long the member stays refused.
        # The first refusal keeps the case FAIL.
        later = []
        latest = resumed
        # Each repeat only on the latest attempt's evidence: refused with no frame
        # and every member read stopped since.
        while latest.get("state") == "refused" and not latest.get("frames") and len(later) < G3_LATER:
            time.sleep(1.0)
            states = member_states(live)
            if not all_stopped(states):
                end_on_uncertain_stop(live, ["a member is not reported stopped before a repeat"])
            latest = submit(live, target, "staged", "G3 %s later %d" % (policy, len(later) + 1))
            later.append(latest)
        if later:
            resumed["later"] = later
        trials.append(resumed)
        back = submit(live, {a: ("absolute", 0) for a in DRIVES}, "staged", "G3 %s return" % policy)
        back["targets"] = dict(origins)
        if back.get("ok"):
            back["errors"] = endpoint_errors(origins, back["end"])
        trials.append(back)
    return trials


def run_g4(live, origins):
    trials = []
    back = {1: ("absolute", 0), 2: ("relative", -MIXED[2][1]), 4: ("absolute", 0)}
    for label, intents in (("G4 mixed", MIXED), ("G4 return", back)):
        t = submit(live, intents, "sequential", label)
        native = member_targets(origins, intents, t["start"])
        t["targets"] = native
        if t.get("ok"):
            t["errors"] = endpoint_errors(native, t["end"])
        trials.append(t)
    return trials


def selected_ready(live, address):
    """Selected drive: config and state, a profile read and the stated start-speed
    relation. The first read of a drive is its snapshot; later reads keep it."""
    records.use_drive(live.console, address, timeout_s=live.timeout)
    live.checked("read-config", address=address)
    live.read_state(address)
    profile = motion.profile_snapshot(live.console, "read", timeout_s=live.timeout)
    word = str(profile["current"][0])
    live.call("motion-profile-start-speed-relation", host_args=(word, word))
    return profile


def selected_move(live, address, steps, *, stop_after=None):
    selected_ready(live, address)
    live.checked("io", driver_args=("read",), address=address)
    start = stops.position(live.read_state(address))
    handle = live.console.begin("move-relative", move_args=(str(steps), "steps", "native", str(RPM), "configured"),
                                address=address, timeout_s=max(live.timeout, steps / (RPM * 1000 / 60) + 10))
    out = {"steps": steps, "start": start, "accepted": handle.accepted}
    if stop_after and handle.accepted:
        time.sleep(stop_after)
        out["stop"] = live.call("stop", stop_policy="fast", address=address).get("outcome")
    terminal = live.console.wait(handle, release=True)
    settled = probe.observe_stopped(live.console, address=address, timeout_s=live.timeout)
    end = stops.position(live.read_state(address))
    out.update(outcome=terminal.get("outcome"), ok=terminal.get("ok"), end=end,
               travel=None if end is None or start is None else end - start, settled=settled.get("ok"))
    return out


def r1_group_move(live, address):
    """One-member group move of R1_GROUP on ``address``, then group clear."""
    live.checked("group-set", host_args=(str(address),), timeout_s=max(live.timeout, 10))
    try:
        _, before = group_state(live)
        handle = live.console.begin("group-move", host_args=("relative", str(R1_GROUP), "steps", "native", str(RPM),
                                                             "configured", "start", "staged", "on-failure", "stop", "fast"),
                                    timeout_s=max(live.timeout, 20))
        terminal = live.console.wait(handle, release=True) if handle.accepted else {"ok": False, "result": "refused"}
        _, after = group_state(live)
    finally:
        live.call("group-clear")
    return {"ok": terminal.get("ok"), "state": terminal.get("state"), "travel": after[address] - before[address]}


def restore_selected(live, address):
    """Audit F3: restore the selected drive's profile words from its own snapshot
    (one restore, never repeated), read them back and compare them with the
    snapshot, then forget the snapshot. Runs before another drive is selected."""
    restored = motion.restore_profile(live.console, timeout_s=live.timeout)
    read = motion.profile_snapshot(live.console, "read", timeout_s=live.timeout)
    out = {"address": address, "original": restored.get("original"), "restored": restored.get("current"),
           "readback": read.get("current"), "equal": read.get("current") == restored.get("original")}
    live.checked("motion-profile", host_args=("forget",))
    return out


def run_r1(live, rows):
    """Per drive: reads; the one-member group move first (a profile restore can
    revoke the drive's start-speed relation for group moves until a restart);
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
        row["group"] = r1_group_move(live, a)
        row["move"] = selected_move(live, a, R1_MOVE)
        row["stop_fast"] = selected_move(live, a, R1_STOP_MOVE, stop_after=1.0)
        row["profile"] = restore_selected(live, a)
        if not row["profile"]["equal"]:
            raise probe.BenchError("drive %d profile words read back %s after the restore of %s; no other drive selected"
                                   % (a, row["profile"]["readback"], row["profile"]["original"]))
    return rows


def r1_problems(rows):
    problems = []
    for r in rows:
        a = r["address"]
        if r["probe"] != "success" or not (r["identity"] and r["config"] and r["state"]):
            problems.append("%d reads %s/%s/%s/%s" % (a, r["probe"], r["identity"], r["config"], r["state"]))
        m = r["move"]
        if not m["ok"] or m["travel"] is None or abs(m["travel"] - R1_MOVE) > 2:
            problems.append("%d move %s travel %s" % (a, m["outcome"], m["travel"]))
        s = r["stop_fast"]
        if s["travel"] is None or not 0 < s["travel"] < R1_STOP_MOVE or not s["settled"]:
            problems.append("%d stop fast travel %s settled %s" % (a, s["travel"], s["settled"]))
        g = r["group"]
        if not g["ok"] or abs(g["travel"] - R1_GROUP) > 2:
            problems.append("%d group %s travel %s" % (a, g["state"], g["travel"]))
        p = r.get("profile") or {}
        if not p.get("equal"):
            problems.append("%d profile read back %s, snapshot %s" % (a, p.get("readback"), p.get("original")))
    return problems


def case_motion(live):
    selected = selected_cases(live.args)
    live.detail["motion"] = True
    origins = install_coordinates(live)
    live.detail["origins"] = origins
    if "G1" in selected:
        g1 = run_g1(live, origins)
        live.detail["G1"] = g1
        verdict, reason, live.detail["G1_timing"] = g1_verdict(g1, live.args.tolerance)
        live.run.verdict("G1", "drive-reported", verdict, reason, ["multi.json"])
    if "G2" in selected:
        run_g2_case(live, origins)
    if "G3" in selected:
        run_g3_case(live, origins)
    if "G4" in selected:
        g4 = run_g4(live, origins)
        live.detail["G4"] = g4
        live.run.verdict("G4", "drive-reported", *g_verdict(g4, live.args.tolerance), ["multi.json"])
    live.call("group-clear")
    if "R1" in selected:
        rows = live.detail["R1"] = []
        run_r1(live, rows)
        problems = r1_problems(rows)
        live.run.verdict("R1", "drive-reported", "PASS" if not problems else "FAIL", "; ".join(problems) or
                         "reads, group +%d, +%d, stop fast, profile restored and read back equal on each drive"
                         % (R1_GROUP, R1_MOVE), ["multi.json"])
    live.detail["motion"] = False


def run_g2_case(live, origins):
    g2 = run_g2(live, origins)
    live.detail["G2"] = g2
    live.run.verdict("G2", "sent", *g2_verdict(g2, origins), ["multi.json"])
    if g2.get("accepted") and g2.get("ok"):  # An admitted plan moved 2 and 4: bring them back first.
        submit(live, {a: ("absolute", 0) for a in DRIVES}, "staged", "G2 return")


def run_g3_case(live, origins):
    g3 = run_g3(live, origins)
    live.detail["G3"] = g3
    stopped = [t for t in g3 if t["label"].endswith("stopped")]
    others = [t for t in g3 if not t["label"].endswith("stopped")]
    verdict, reason = g_verdict(others, live.args.tolerance)
    short_ok = all(t.get("short") and all(abs(v) > 100 for v in t["short"].values()) for t in stopped)
    live.run.verdict("G3", "drive-reported", verdict if short_ok else "FAIL",
                     reason + "; stopped short by %s" % [t.get("short") for t in stopped], ["multi.json"])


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
    plan_ = records.restoration_plan(baseline, entries, args.image_level, starts.facts())
    commands = {
        "D1": ["debug raw; stats; per drive 1, 2, 4: probe, read identity; stats"],
        "D2": ["stats; discover %s; discover inspect until INTERLOCK; stats; probe 4 (refused); stats; discover restore "
               "(refused); recover; discover restore; discover inspect; discover finish; probe 1" % " ".join(PAST_SILENT)],
        "D3": ["stats; discover %s; discover inspect until INTERLOCK; discover restore (refused); recover; discover "
               "restore; discover inspect; discover finish; probe 1" % " ".join(SCAN)],
        "MOTION": ["group set 1 2 4; group read state; group axis N config set command 1000; group read state; group "
                   "show; group reference N ... command-coordinate-qualified; group axis N origin POSITION",
                   "per plan: group read state, group show, group reference per member, group plan begin start MODE "
                   "on-failure stop fast, group plan add N absolute V steps motor 60 configured (or relative V steps "
                   "native), group plan submit, [group stop normal|fast 1.5 s in], group read state",
                   "R1 per drive: probe, read identity/config/state; group set N; group move relative 500 steps native "
                   "60 configured start staged on-failure stop fast; group clear; motion-profile read (the drive's "
                   "snapshot); move relative 1000; move relative 3000 and stop fast 1 s in; motion-profile restore; "
                   "motion-profile read (compared with the snapshot); motion-profile forget; then the next drive",
                   "restore: stop fast 1, 2, 4; motion-profile stage of the baseline words per drive, read back"],
    }[args.group]
    bounds = {"exposure": EXPOSURE[args.group], "rpm": RPM, "offsets": OFFSETS, "long": LONG,
              "mixed": {str(a): list(v) for a, v in MIXED.items()}, "g1_runs_per_mode": args.g1_runs,
              "stop_after_s": STOP_AFTER_S, "r1": [R1_MOVE, R1_STOP_MOVE, R1_GROUP], "tolerance": args.tolerance}
    return dict(image=image, commit=commit, port=args.port,
                drives=[{"address": a, "required_enabled": True} for a in DRIVES], terminals=[],
                commands=commands, cases=cases, running_members=[], write_list=entries, bounds=bounds,
                prepared_stop=["group stop fast; stop fast 1, 2, 4 (every bench output drops first)"],
                restoration_plan=plan_, left_changed=[],
                expected_evidence={c: "multi.json and the session logs" for c in selected_cases(args)},
                abort_conditions=["an alarm in any read", "a refused, failed or uncertain write (no replay)",
                                  "a member that does not complete (failure policy stop fast)",
                                  "console framing or evidence failure"],
                cleanup=["prepared stops", "restoration plan, read back", "group clear", "bench outputs off",
                         "ending reads", "close COM13"],
                max_age_ms=records.MAX_AGE_MS, facts=starts.facts(), image_level=args.image_level)


def arguments(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", default="COM13")
    parser.add_argument("--group", choices=tuple(GROUPS), required=True)
    parser.add_argument("--run-dir", type=Path, required=True)
    parser.add_argument("--firmware", type=Path, required=True, help="running image (SHA-256 recorded)")
    parser.add_argument("--commit", required=True)
    parser.add_argument("--image-level", default="19")
    parser.add_argument("--timeout", type=float, default=5.0)
    parser.add_argument("--cases", nargs="+", choices=GROUPS["MOTION"], help="MOTION: only these cases (default all)")
    parser.add_argument("--g1-runs", type=int, default=G1_RUNS,
                        help="G1 plans per start mode, alternating target and origin (even, 2..%d)" % G1_RUNS)
    parser.add_argument("--tolerance", type=int, default=2,
                        help="endpoint tolerance in increments (drive 4's recorded feedback offset is 1-2)")
    args = parser.parse_args(argv)
    if args.port != records.FIXTURE["board"]["port"]:
        parser.error("the wired bench is on %s" % records.FIXTURE["board"]["port"])
    if not 2 <= args.g1_runs <= G1_RUNS or args.g1_runs % 2:
        parser.error("--g1-runs is even, 2..%d, so every member ends at its origin" % G1_RUNS)
    if args.cases and args.group != "MOTION":
        parser.error("--cases selects MOTION cases")
    return args


def main(argv=None):
    args = arguments(argv)
    folder = records.RunFolder.from_path(args.run_dir)
    if folder.prompt != "19":
        raise SystemExit("multi-drive run folders are wired bench 19 (YYYY-MM-DD_wb19_slug)")
    image = {"path": args.firmware.as_posix(), "sha256": records.sha256_file(args.firmware)}
    baseline = records.load_baseline()
    record = scenario_record(args, image, args.commit, baseline)
    folder.create()
    scenario = records.write_scenario(folder, **json.loads(json.dumps(record)))
    run = _Run(scenario, folder)
    live = Live(run, baseline, args)
    error = None

    def work(console):
        baseline_before(live)
        try:
            if args.group == "D1":
                case_d1(live)
            elif args.group in ("D2", "D3"):
                boundary(live, PAST_SILENT if args.group == "D2" else SCAN, args.group)
            else:
                case_motion(live)
        finally:
            if args.group == "MOTION" and console.synchronized:
                console.command("group-clear", timeout_s=live.timeout)
                _stop_restore(console, live, run, scenario["restoration_plan"], live.timeout)
            _finish(console, run, live.timeout)

    try:
        records.check_board(args.port)
        session(folder, live, work, debug="raw" if args.group == "D1" else None)
    except (Exception, KeyboardInterrupt) as caught:
        error = caught
        run.deviations.append("run stopped: %s" % caught)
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
                                      "drives": run.drives, "port_closed": True},
                         deviations=run.deviations)
    report = records.check_run(folder.path)
    print(json.dumps({"cases": {c["id"]: c["verdicts"] for c in cases}, "check": report}, indent=1))
    return records.check_exit(report)


if __name__ == "__main__":
    sys.exit(main())
