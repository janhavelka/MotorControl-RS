"""Wired bench 09: input-started and serially interrupted moves (function 7).

Prompt 09 qualifies prompt 08's input-start route on the bench: single starts
on drive 4 (X0 = 7, ``mosfet1``) in both ``0x0050`` modes, the held level, the
shortest start pulse, stops of input-started motion (serial, group, X3),
disarm, shared starts of drives 1, 2 and 4, the start delay ``mosfet1`` ON ->
drive 4 Y0 running (``aux1``, read inverted), and the serial stored-profile
interruption (``position interrupt``, ``0x0027`` bit 3).

Every case row starts from a named state (``STATES``) entered by its write
list through the ordinary setters with stated facts and read back, then the
documented fresh-read sequence. Every ON goes through the firmware's own
trigger (``arm trigger``) or ``bench_records.bench_on`` (D14 interlock) after
the shared line check against the named state. Nothing is retried or
replayed; continued motion gets the prepared stop at once.

The analysis functions are pure and unit-tested with recorded replies. They
keep the evidence levels apart: the session result is drive-reported (its
samples), source and ``aux1`` edges are controller-timestamped GPIO and
interrupt times, and an interval is a bracket on the controller clock.
"""
import json
import re
import statistics
import bench_clock as time

import bench_group
import bench_motion as motion
import bench_position as position_evidence
import bench_probe as probe
from bench_pt_stop import stop_confirmed
import bench_records as records
import bench_stop_inputs as stops

OWNER = records.FIXTURE["y0_owner"]
DRIVES = list(records.FIXTURE["input_drives"])
RUNNING, IN_POSITION, ALARM, RELEASED = 4, 1, 8, 16
POST_RELEASE_S = 2.0
POST_GAP_US = 500_000      # Longest gap between post-request reads that still covers the window.
POST_COVER_US = 2_000_000  # Post-request reads must reach this far past the request marker.
STALE_US = 300_000         # A newest pre-request read older than this at the marker is stale.
RACE_MARGIN = 2            # Increments: a relative endpoint this close to start + 2 x steps fits a start after
                           # the end (the measured endpoint error on drive 4 is 1-2 increments, wired bench 09 E1).
START_OUTPUT, START_TERMINAL = "mosfet1", "x0"
STOP_OUTPUT, STOP_TERMINAL = "mosfet2", "x3"
FINITE_RPM = 60
# Prompt 09 bounds: moves at most 3000 steps at 60 rpm, velocity 30 rpm for at
# most 1000 ms, holds at most 5000 ms.
MAX_STEPS, MAX_HOLD_MS = 3000, 5000

# Named states (prompt 09 bench procedure step 3). x0/x3: input function per
# drive; mode: 0x0050 per drive (absent: left as read); y0: drive 4 Y0;
# members: drives the case may start through function 7.
_NA = {"x0": {1: 0, 2: 0, 4: 7}, "x3": {1: 0, 2: 0, 4: 0}, "y0": 2, "group": False, "members": [OWNER]}
STATES = {
    "NA-abs": dict(_NA, mode={4: 1}),
    "NA-rel": dict(_NA, mode={4: 0}),
    "NA-X3": dict(_NA, mode={4: 1}, x3={1: 0, 2: 0, 4: 5}),
    "NB": {"x0": {1: 7, 2: 7, 4: 7}, "x3": {1: 0, 2: 0, 4: 0}, "mode": {1: 1, 2: 1, 4: 1}, "y0": 2, "group": True,
           "members": list(DRIVES)},
    "NB-X3": {"x0": {1: 7, 2: 7, 4: 7}, "x3": {1: 5, 2: 5, 4: 5}, "mode": {1: 1, 2: 1, 4: 1}, "y0": 2, "group": True,
              "members": list(DRIVES)},
    "NC": {"x0": {1: 0, 2: 0, 4: 1}, "x3": {1: 0, 2: 0, 4: 0}, "mode": {}, "y0": 2, "group": False, "members": []},
    # The baseline I/O words: the short regression runs with no case assignment.
    "BASE": {"x0": {1: 1, 2: 1, 4: 1}, "x3": {1: 0, 2: 0, 4: 0}, "mode": {1: 0, 2: 0, 4: 0}, "y0": 0, "group": False,
             "members": []},
    "NC-Y4": {"x0": {1: 0, 2: 0, 4: 1}, "x3": {1: 0, 2: 0, 4: 0}, "mode": {}, "y0": 4, "group": False, "members": []},
    # Wired bench 19 E1: drive 2 alone starts on X0 (mosfet1 also reaches X0 of 1 and 4).
    "NA2-rel": {"x0": {1: 0, 2: 7, 4: 0}, "x3": {1: 0, 2: 0, 4: 0}, "mode": {2: 0}, "y0": 2, "group": False,
                "members": [2]},
}
# Facts stated for every state write and its restoration (scenario record).
ASSIGN_FACTS = {"x0": ["triggers-inhibited"], "x3": ["triggers-inhibited", "protection-removal"]}
CONFIGURE_FACTS = {"x0": ["triggers-inhibited"], "x3": ["triggers-inhibited"]}
Y0_FACTS = ["indicator", "either"]

# Case table (prompt 09 step 5). family selects the scenario; kind the runner.
CASES = {
    "A1": dict(family="single", state="NA-abs", kind="start", form="absolute", steps=2000, width_ms=50, runs=20,
               levels=["controller-timestamped", "drive-reported"]),
    "A2": dict(family="single", state="NA-rel", kind="start", form="relative", steps=500, width_ms=50, runs=10,
               levels=["controller-timestamped", "drive-reported"]),
    "A3": dict(family="single", state="NA-rel", kind="width", steps=200, widths=(5, 10, 12, 15, 20, 30, 50, 200),
               runs=3, levels=["controller-timestamped", "drive-reported"]),
    # Wired bench 09 left 5-10 ms open (10 ms 3/3, 5 ms 0/3): A3's route, a fixed 10 pulses per width.
    "A3n": dict(family="single", state="NA-rel", kind="width", steps=200, widths=(6, 7, 8, 9), runs=10,
                levels=["controller-timestamped", "drive-reported"]),
    "A4": dict(family="single", state="NA-rel", kind="held", form="relative", steps=500, width_ms=2000, runs=1,
               levels=["controller-timestamped", "drive-reported"]),
    "A5": dict(family="single", state="NA-abs", kind="held", form="absolute", steps=1000, width_ms=2000, runs=1,
               levels=["controller-timestamped", "drive-reported"]),
    "A6": dict(family="single", state="NA-abs", states=("NA-abs", "NA-rel"), kind="serial-stop", steps=3000,
               width_ms=50, runs=3, policies=("normal", "fast"), stop_at_s=1.0,
               levels=["controller-timestamped", "drive-reported"]),
    # Diagnostic (wired bench 09, B2 SECOND_START after stops): back-to-back
    # read state of drive 4 for 1.5 s from the serial stop, so RUNNING, the
    # speed word and the position after the stop are visible sample by sample.
    "A6d": dict(family="single", state="NA-abs", states=("NA-abs",), kind="serial-stop", steps=3000, width_ms=50,
                runs=2, policies=("fast", "normal"), stop_at_s=1.0, diagnose_s=1.5, levels=["drive-reported"]),
    "A7": dict(family="single", state="NA-X3", kind="input-stop", steps=3000, width_ms=50, runs=5, stop_hold_ms=200,
               stop_at_s=1.0, levels=["controller-timestamped", "drive-reported"]),
    "A8": dict(family="single", state="NA-rel", kind="held-stop", steps=3000, width_ms=3000, runs=1, stop_at_s=1.0,
               levels=["controller-timestamped"]),
    "A9": dict(family="single", state="NA-abs", kind="disarm", steps=1000, width_ms=50, runs=1,
               levels=["sent", "drive-reported"]),
    "A10": dict(family="single", state="NA-abs", kind="disarm-inhibit", steps=1000, width_ms=50, runs=1,
                levels=["drive-reported"]),
    "A11": dict(family="single", state="NA-rel", kind="fixed-length", steps=300, rpm=30, duration_ms=1000,
                width_ms=50, at_s=0.3, runs=3, levels=["drive-reported"]),
    # A11 again with the ON as early as the interlock allows (about 0.5 s in, after the
    # RUNNING witness) and +100 staged: at 60 rpm and subdivision 1000 the positioning
    # (about 0.2 s) can end before the run's timed stop at 1000 ms. In A11 that stop
    # came 182-202 ms after the ON, during the positioning (wired bench 09).
    "A11e": dict(family="single", state="NA-rel", kind="fixed-length", steps=100, rpm=30, duration_ms=1000,
                 width_ms=50, at_s=0.0, runs=3, levels=["drive-reported"]),
    # Review A2-F8: a serial stop recorded while armed concludes the session.
    "A12": dict(family="single", state="NA-abs", kind="armed-stop", steps=1000, width_ms=50, runs=1,
                levels=["sent", "drive-reported"]),
    # L4 race: the trigger follows the stop reply while the session is still armed.
    "A13": dict(family="single", state="NA-abs", kind="armed-stop-race", steps=1000, width_ms=50, runs=1,
                levels=["sent", "drive-reported"]),
    "B1": dict(family="shared", state="NB", kind="group-start", steps=2000, width_ms=50, runs=50,
               levels=["controller-timestamped", "drive-reported"]),
    # B1 at the shortest sample interval with three armed members (wired bench 09 did not run it).
    "B1p": dict(family="shared", state="NB", kind="group-start", steps=2000, width_ms=50, runs=10, poll_ms=20,
                levels=["controller-timestamped", "drive-reported"]),
    "B2": dict(family="shared", state="NB", kind="group-stop", steps=3000, width_ms=50, runs=5,
               policies=("normal", "fast"), stop_at_s=1.0, levels=["drive-reported"]),
    # Diagnostic (wired bench 09, B2 on image C: drives 1 and 2 still reported a
    # further change after standstill): back-to-back read state of drives 1 and 2
    # for 2 s from the group stop.
    "B2d": dict(family="shared", state="NB", kind="group-stop", steps=3000, width_ms=50, runs=2, policies=("fast", "normal"),
                stop_at_s=1.0, diagnose_s=2.0, diagnose_members=(1, 2), levels=["drive-reported"]),
    "B3": dict(family="shared", state="NB-X3", kind="group-input-stop", steps=3000, width_ms=50, runs=3,
               stop_hold_ms=200, stop_at_s=1.0, levels=["controller-timestamped", "drive-reported"]),
    "I1": dict(family="interrupt", state="NC", kind="interrupt", form="relative", steps=3000, at_s=1.0, runs=10,
               levels=["drive-reported"]),
    "I2": dict(family="interrupt", state="NC", kind="interrupt", form="absolute", steps=3000, at_s=1.0, runs=5,
               levels=["drive-reported"]),
    "I3": dict(family="interrupt", state="NC", kind="interrupt", form="relative", steps=1000,
               at_s=(0.85, 0.95, 1.05), runs=3, levels=["sent", "drive-reported"]),
    # Queue prompt 4 (standalone 03): I3 again on the original_stopped image. Read
    # state runs until each interrupt, so a checked sample newer than the ACK exists;
    # running points retrigger, points after the end are refused with 0 start frames.
    "I3K": dict(family="interrupt", state="NC", kind="interrupt", form="relative", steps=1000,
                at_s=(0.85, 0.95, 1.05, 1.15, 1.05, 1.15), runs=6, expect="refuse_after_end",
                levels=["sent", "drive-reported"]),
    # The documented open race: no read after the RUNNING witness, interrupt late.
    "I3N": dict(family="interrupt", state="NC", kind="interrupt", form="relative", steps=1000,
                at_s=1.15, runs=1, read_before=False, expect="open_race", levels=["sent", "drive-reported"]),
    # One ordinary retrigger for the short regression.
    "I1R": dict(family="interrupt", state="NC", kind="interrupt", form="relative", steps=3000, at_s=1.0, runs=1,
                expect="retrigger", levels=["drive-reported"]),
    "I4": dict(family="interrupt", state="NC-Y4", kind="interrupt", forms=("relative", "absolute"), steps=3000,
               at_s=1.0, runs=5, levels=["controller-timestamped", "drive-reported"]),
    # Short regression (prompt 09 step 7): quick reads of 1, 2, 4, one serial
    # finite move and stop fast on each, one staged group move.
    "R": dict(family="shared", state="BASE", kind="regression", steps=1000, stop_at_s=0.5, levels=["drive-reported"]),
    # Restoration only: the baseline I/O state, no motion; the run's restoration
    # restores the 0x0021/5 words of 1, 2, 4 (the last run of a controller session).
    "Z": dict(family="shared", state="BASE", kind="restore-only", levels=["read back"]),
    # Diagnostic (wired bench 09): final feedback of plain serial absolute moves
    # against their target on each drive, to separate a drive positioning or
    # feedback offset from the input start (B1 endpoints differed by 1-2).
    "E1": dict(family="interrupt", state="NC", kind="serial-endpoint", steps=2000, runs=6, levels=["drive-reported"]),
    # Wired bench 19 E1 (HW-15), on a measurement image only (MOTORCONTROLRS_ENABLE_WAIT_MS
    # at or below the smallest delay): input-started relative moves at each delay after
    # the enable ACK, per drive, after a release and as an enable to an enabled drive.
    # Its own ID: E1 above is wired bench 09's serial-endpoint diagnostic.
    "E1S": dict(family="single", state="NA2-rel", states=("NA2-rel", "NA-rel"), kind="enable-wait", steps=500,
                width_ms=50, drives=(2, 4), variants=("released", "enabled"),
                delays_s=(0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1.0), runs=1,
                levels=["controller-timestamped", "drive-reported"]),
}
FAMILIES = {"input-start-single": "single", "input-start-shared": "shared", "position-interrupt": "interrupt"}


def case_states(case: dict) -> list:
    return list(case.get("states") or [case["state"]])


def expected_io(state: dict, address: int, current: list | None = None) -> list:
    """The nine I/O words a drive reads in ``state``; X1/X2 and the rest keep
    the baseline functions (2, 3) and zero polarity."""
    words = list(current) if current else [0, 1, 2, 3, 0, 0, 0, 0, 0]
    words[0], words[2], words[3] = 0, 2, 3
    words[1], words[4] = state["x0"][address], state["x3"][address]
    words[5], words[7], words[8] = 0, 0, 0
    words[6] = state["y0"] if address == OWNER else 0
    return words


def write_list(cases: list) -> list:
    """Every field the selected cases' states change, with the most demanding candidate."""
    out = {}
    def add(address, key, value):
        ident = (address, key)
        if ident not in out:
            out[ident] = {"drive": address, "key": key, "index": None, "candidate": value}
        elif key.startswith("io.x") and value >= 4:
            out[ident]["candidate"] = max(out[ident]["candidate"], value)
    for cid in cases:
        case = CASES[cid]
        for name in case_states(case):
            state = STATES[name]
            for address in DRIVES:
                add(address, "io.x0", state["x0"][address])
                add(address, "io.x3", state["x3"][address])
                if address in state["mode"]:
                    add(address, "drive.position-mode", state["mode"][address])
            add(OWNER, "io.y0", state["y0"])
        moving = case.get("drives") or (DRIVES if case["family"] == "shared" or case["kind"] == "serial-endpoint" else [OWNER])
        for address in moving:
            for key in stops.PROFILE_KEYS:
                add(address, key, None)
        if case["kind"] == "fixed-length":
            for key in records.SNAPSHOT_ROUTES["velocity"]["keys"]:
                add(OWNER, key, None)
    return list(out.values())


def facts() -> dict:
    """Facts the scenario record states per drive and purpose (static for the set)."""
    out = {}
    for address in DRIVES:
        assign = {t: list(f) for t, f in ASSIGN_FACTS.items()}
        if address == OWNER:
            assign["y0"] = list(Y0_FACTS)
        out[str(address)] = {"assign": assign, "configure": {t: list(f) for t, f in CONFIGURE_FACTS.items()}}
    return out


# --------------------------------------------------------------------------
# Analysis (pure; unit-tested)

def stats(values: list, scale: float = 1.0) -> dict | None:
    values = [v for v in values if v is not None]
    if not values:
        return None
    return {"n": len(values), "min": min(values) / scale, "median": statistics.median(values) / scale,
            "max": max(values) / scale}


def running_on_edges(edges: list, after_us: int, before_us: int | None = None) -> list:
    """drive 4 Y0 running-on edges (``aux1`` read inverted: Y0 on -> inactive)."""
    return [e for e in sorted(edges, key=lambda e: e["at_us"])
            if e["at_us"] >= after_us and not e["active"] and (before_us is None or e["at_us"] < before_us)]


def start_delay_us(edges: list, on_us: int, limit_us: int = 1000000) -> int | None:
    """D = first Y0 running-on edge after the source ON minus the ON, within ``limit_us``."""
    found = running_on_edges(edges, on_us, on_us + limit_us)
    return found[0]["at_us"] - on_us if found else None


def start_trial(session: dict, edges: list, owner: int = OWNER) -> dict:
    """Per-member summary of one armed start: outcome, missing witnesses,
    first-change bracket relative to the ON, position change against the
    expectation, spacing; D for the Y0 owner; second starts from Y0 edges."""
    source = session.get("source") or {}
    on_us, off_us = source.get("on_us") or 0, source.get("off_us") or 0
    out = {"on_us": on_us, "off_us": off_us, "source": source.get("state"), "members": {},
           "isolation_rows": [(r.get("address"), r.get("row")) for r in (session.get("isolation") or {}).get("rows", [])],
           "admitted": (session.get("isolation") or {}).get("admitted"), "error": session.get("error"),
           "capacity": session.get("capacity")}
    for member in session.get("members", []):
        r = member.get("result") or {"known": False}
        a = member.get("address")
        entry = {"known": r.get("known"), "outcome": r.get("outcome"), "missing": r.get("missing"),
                 "further": r.get("further"), "completion": r.get("completion"), "running_observed": r.get("running_observed"),
                 "position_change": r.get("position_change"), "expected_change": r.get("expected_change"),
                 "position_matches": r.get("position_matches"), "samples": r.get("samples"),
                 "lost": r.get("lost_samples"), "late": r.get("late_samples"), "spacing_us": r.get("spacing_us"),
                 "stop_id": r.get("stop_id"), "stopped_after_stop": r.get("stopped_after_stop")}
        if r.get("known") and r.get("change_observed") and on_us:
            entry["bracket_us"] = [r["change_start_us"] - on_us, r["change_end_us"] - on_us]
        if r.get("known") and r.get("expected_known") and type(r.get("position_change")) is int:
            # Final feedback against the staged endpoint or displacement, no tolerance.
            entry["endpoint_error"] = r["position_change"] - r["expected_change"]
        out["members"][a] = entry
    if on_us:
        out["d_us"] = start_delay_us(edges, on_us)
        hold_end = off_us or on_us
        out["y0_on_during_hold"] = len(running_on_edges(edges, on_us, hold_end + 1))
        out["y0_on_after_release"] = len(running_on_edges(edges, hold_end + 1, hold_end + int(POST_RELEASE_S * 1e6) + 1))
    return out


def spread(trial: dict) -> dict | None:
    """Bounds of the first-change spread between members of one shared start:
    each member's start lies in its bracket [s, e]; the spread is at most
    max(e) - min(s) and at least max(0, max(s) - min(e)). Sampling bounds it;
    it is not a physical skew measurement."""
    brackets = [m["bracket_us"] for m in trial["members"].values() if m.get("bracket_us")]
    if len(brackets) < 2 or len(brackets) != len(trial["members"]):
        return None
    upper = max(b[1] for b in brackets) - min(b[0] for b in brackets)
    lower = max(0, max(b[0] for b in brackets) - min(b[1] for b in brackets))
    return {"lower_us": lower, "upper_us": upper}


def summarize_starts(trials: list) -> dict:
    """D, per-member first-change brackets, position change per start, outcome
    counts and the achieved sample spacing over a set of start trials."""
    outcomes, per_member, d = {}, {}, []
    spreads = []
    for t in trials:
        a = t.get("analysis")
        if not a:
            continue
        if a.get("d_us") is not None:
            d.append(a["d_us"])
        s = spread(a)
        if s:
            spreads.append(s)
        for address, m in a["members"].items():
            outcomes.setdefault(str(address), {})
            outcomes[str(address)][m.get("outcome")] = outcomes[str(address)].get(m.get("outcome"), 0) + 1
            pm = per_member.setdefault(str(address), {"bracket_start": [], "bracket_end": [], "change": [], "error": [],
                                                      "spacing_min": [], "spacing_median": [], "spacing_max": [],
                                                      "late": 0, "lost": 0, "samples": 0})
            if m.get("bracket_us"):
                pm["bracket_start"].append(m["bracket_us"][0]); pm["bracket_end"].append(m["bracket_us"][1])
            pm["change"].append(m.get("position_change"))
            pm["error"].append(m.get("endpoint_error"))
            sp = m.get("spacing_us") or {}
            if sp.get("count"):
                pm["spacing_min"].append(sp["min"]); pm["spacing_median"].append(sp["median"]); pm["spacing_max"].append(sp["max"])
            pm["late"] += m.get("late") or 0
            pm["lost"] += m.get("lost") or 0
            pm["samples"] += m.get("samples") or 0
    members = {}
    for address, pm in per_member.items():
        members[address] = {"bracket_start_ms": stats(pm["bracket_start"], 1000.0),
                            "bracket_end_ms": stats(pm["bracket_end"], 1000.0),
                            "changes": sorted(set(c for c in pm["change"] if c is not None)),
                            "endpoint_errors": {str(e): pm["error"].count(e) for e in sorted(set(
                                e for e in pm["error"] if e is not None))},
                            "spacing_ms": {"min": stats(pm["spacing_min"], 1000.0), "median": stats(pm["spacing_median"], 1000.0),
                                           "max": stats(pm["spacing_max"], 1000.0)},
                            "late_samples": pm["late"], "lost_samples": pm["lost"], "samples": pm["samples"]}
    return {"trials": len(trials), "outcomes": outcomes, "d_ms": stats(d, 1000.0), "members": members,
            "spread_upper_ms": stats([s["upper_us"] for s in spreads], 1000.0),
            "spread_lower_ms": stats([s["lower_us"] for s in spreads], 1000.0)}


def start_verdicts(trials: list, members: list, tolerance: int = 0) -> dict:
    """A1/A2/B1 per evidence level.

    controller-timestamped: one source ON after an admitted isolation decision,
    the first-change bracket ending after the ON, and (Y0 owner) the running-on
    edge D. drive-reported: every member ``attributed`` with no further start
    and its final feedback equal to the staged endpoint or displacement, within
    ``tolerance`` increments (prompt 09: none; the wired soak passes its
    measured steady offset). A second start, unattributed motion or no start is
    FAIL at both levels; a missing witness is indeterminate."""
    out = {}
    if not trials:
        return {lv: ("NOT RUN", "no trial") for lv in ("controller-timestamped", "drive-reported")}
    fails, open_, endpoint = [], [], []
    controller_open = []
    for t in trials:
        if t.get("endpoint_problem"):
            endpoint.append("trial %s: %s" % (t.get("index"), t["endpoint_problem"]))
        if t.get("continued_motion"):
            fails.append("trial %s: motion continued after the session; prepared stop sent" % t.get("index"))
        if t.get("refused"):
            open_.append("trial %s refused before the ON: %s" % (t.get("index"), t["refused"]))
            continue
        a = t.get("analysis")
        if not a:
            open_.append("trial %s has no session result" % t.get("index"))
            continue
        if OWNER in members and a.get("d_us") is None:
            controller_open.append("trial %s: no Y0 running-on edge within 1 s of the ON" % t.get("index"))
        for address in members:
            m = a["members"].get(address) or a["members"].get(str(address)) or {}
            outcome = m.get("outcome")
            if outcome == "attributed":
                if m.get("further") == "seen":
                    fails.append("trial %s drive %s: further start" % (t.get("index"), address))
                error = m.get("endpoint_error")
                if (error is None or abs(error) > tolerance) if tolerance else \
                        (error not in (0, None) or not m.get("position_matches")):
                    endpoint.append("trial %s drive %s: change %s, expected %s" % (
                        t.get("index"), address, m.get("position_change"), m.get("expected_change")))
                if not m.get("bracket_us") or m["bracket_us"][1] <= 0:
                    controller_open.append("trial %s drive %s: no change bracket after the ON" % (t.get("index"), address))
            elif outcome in ("indeterminate", "deadline"):
                open_.append("trial %s drive %s: %s %s" % (t.get("index"), address, outcome, m.get("missing")))
            else:
                fails.append("trial %s drive %s: %s %s" % (t.get("index"), address, outcome, m.get("missing")))
    if fails:
        return {lv: ("FAIL", "; ".join(fails)) for lv in ("controller-timestamped", "drive-reported")}
    if open_:
        return {lv: ("indeterminate", "; ".join(open_)) for lv in ("controller-timestamped", "drive-reported")}
    out["controller-timestamped"] = ("indeterminate", "; ".join(controller_open)) if controller_open else ("PASS", None)
    out["drive-reported"] = ("FAIL", "attributed, single start; final feedback differs from the staged target "
                             "(%s): " % ("tolerance %d increments" % tolerance if tolerance else "no tolerance") +
                             "; ".join(endpoint)) if endpoint else ("PASS", None)
    return out


def count_starts(samples: list, before: int | None, after: int | None, steps: int, y0_edges: int | None = None) -> dict:
    """A3: starts of one unarmed pulse with a +steps relative move staged.

    ``starts`` counts RUNNING episodes in the samples (drive-reported); when
    ``y0_edges`` (Y0 running-on edges, controller-timestamped) is given the two
    must agree, else the count is unclear. The position change is reported, not
    judged: drive 4's feedback alternates by one increment around the commanded
    position (wired bench 09, A2/A3: +201/+199 pairs summing exactly)."""
    episodes, running = 0, False
    for s in samples:
        now = bool(s["motion"] & RUNNING)
        if now and not running:
            episodes += 1
        running = now
    change = None if before is None or after is None else after - before
    starts = episodes if y0_edges is None or y0_edges == episodes else None
    if starts == 0 and change not in (0, None):
        starts = None  # A position change without a RUNNING sample or edge: a start completed unseen.
    return {"running_episodes": episodes, "y0_edges": y0_edges, "position_change": change, "starts": starts}


def width_table(trials: list) -> dict:
    """Starts per width; the shortest width from which every longer tested
    width gave a single start in every trial."""
    table = {}
    for t in trials:
        row = table.setdefault(t["width_ms"], {"trials": 0, "single": 0, "none": 0, "multiple": 0, "unclear": 0,
                                               "changes": []})
        row["trials"] += 1
        count = t.get("count") or {}
        n = count.get("starts")
        key = "single" if n == 1 else "none" if n == 0 else "multiple" if isinstance(n, int) and n > 1 else "unclear"
        row[key] += 1
        row["changes"].append(count.get("position_change"))
    reliable = [w for w in sorted(table) if table[w]["single"] == table[w]["trials"] and table[w]["trials"]]
    floor = None
    for w in sorted(table, reverse=True):
        if w in reliable:
            floor = w
        else:
            break
    return {"widths": {str(w): table[w] for w in sorted(table)}, "single_widths": reliable, "reliable_floor_ms": floor}


def held_analysis(trial: dict) -> dict:
    """A4/A5: starts during the hold and after the falling edge, from the
    session's samples (further start) and the Y0 running-on edges."""
    a = trial.get("analysis") or {}
    m = (a.get("members") or {}).get(OWNER) or (a.get("members") or {}).get(str(OWNER)) or {}
    return {"width_ms": trial.get("width_ms"), "outcome": m.get("outcome"), "further": m.get("further"),
            "missing": m.get("missing"), "position_change": m.get("position_change"),
            "expected_change": m.get("expected_change"), "y0_on_during_hold": a.get("y0_on_during_hold"),
            "y0_on_after_release": a.get("y0_on_after_release"), "source": a.get("source"),
            "on_us": a.get("on_us"), "off_us": a.get("off_us")}


def stop_classification(trial: dict, steps: int, stimulus_us: int | None, owner_edges: bool = True) -> dict:
    """Input-started motion stopped by a serial, group or X3 stop: moving
    witnessed before the stimulus, stopped short of the expected change, no
    further start through the window (session) and no second Y0 running-on
    edge after the stimulus. Otherwise indeterminate with the missing witness."""
    a = trial.get("analysis") or {}
    out = {}
    for address, m in (a.get("members") or {}).items():
        missing = []
        moving_before = bool(trial.get("moving_witness", {}).get(str(address)) or
                             trial.get("moving_witness", {}).get(address))
        if not moving_before:
            missing.append("no moving witness before the stop")
        change = m.get("position_change")
        short = change is not None and abs(change) < abs(steps) - 20
        if not short:
            missing.append("not stopped short (change %s of %s)" % (change, steps))
        further = m.get("further") == "seen" or m.get("outcome") == "second_start"
        if owner_edges and str(address) == str(OWNER) and stimulus_us:
            later = running_on_edges(trial.get("edges", []), stimulus_us + 1)
            further = further or bool(later)
        if further:
            missing.append("a further start followed")
        # A witnessed move that ran to its end, or any further start, is FAIL; a
        # missing moving witness alone leaves the cause open (indeterminate).
        cls = "stopped" if not missing else "fail" if further or (moving_before and not short) else "indeterminate"
        out[address] = {"class": cls, "missing": missing, "outcome": m.get("outcome"), "change": change}
    return out


def post_request_evidence(samples: list, tx: int, baseline, address: int = OWNER) -> dict:
    """Drive-reported evidence after the request marker ``tx``, at the sampling
    resolution. True when a post-request motion read of ``address`` reports
    RUNNING, or any usable post-request position differs from ``baseline``.
    False only when post-request reads cover the window: the first within
    POST_GAP_US of the marker, no gap above POST_GAP_US, the last at least
    POST_COVER_US after it. None (unknown) otherwise, including no baseline."""
    own = sorted((s for s in samples if s.get("address", address) == address), key=lambda s: s["windows"]["motion"][0])
    motion = [s for s in own if s["windows"]["motion"][0] > tx]
    positions = [(s["windows"].get("feedback", s["windows"]["motion"])[0], stops.position(s)) for s in own]
    positions = [(t, v) for t, v in positions if t > tx and v is not None]

    def covered(times):
        if not times:
            return False
        gaps = [times[0] - tx] + [b - a for a, b in zip(times, times[1:])]
        return max(gaps) <= POST_GAP_US and times[-1] - tx >= POST_COVER_US

    running = any(stops.running(s) for s in motion)
    moved = baseline is not None and any(v != baseline for _, v in positions)
    times = [s["windows"]["motion"][0] for s in motion]
    return {"post_motion_reads": len(motion), "post_positions": len(positions),
            "post_window_us": [times[0] - tx, times[-1] - tx] if times else None,
            "running_after_tx": True if running else (False if covered(times) else None),
            "moved_after_tx": True if moved else
            (False if baseline is not None and covered([t for t, _ in positions]) else None)}


def stationary_endpoint(samples, marker, end):
    """Two separate post-request arrivals at the same drive-reported position."""
    if not marker or len(samples) < 2:
        return False
    first, last = samples[-2:]
    for s in (first, last):
        if (s.get("address") != OWNER or s.get("alarm") != 0 or s.get("speed") != 0
                or s["motion"] & (RUNNING | ALARM | RELEASED) or not s["motion"] & IN_POSITION
                or not s["windows"].get("feedback") or s["windows"]["motion"][0] <= marker
                or s["windows"]["feedback"][0] <= marker):
            return False
    if not 0 < last["windows"]["motion"][0] - first["windows"]["feedback"][1] <= POST_GAP_US:
        return False
    if end is not None and not 0 <= end - last["windows"]["feedback"][1] <= POST_GAP_US:
        return False
    return stops.position(first) is not None and stops.position(first) == stops.position(last)


def interrupt_analysis(trial: dict) -> dict:
    """I1-I4: final position against start + steps (relative: the original
    displacement), against the interrupt sample position + steps (a restart of
    the stored displacement) and against the absolute target. Report Y0 edges
    after the pre-request marker and ARRIVED (0x0007 bit 0) transitions."""
    samples = trial.get("samples") or []
    final = next((stops.position(s) for s in reversed(samples) if stops.position(s) is not None), None)
    start, at_interrupt, steps = trial.get("start_position"), trial.get("interrupt_position"), trial.get("steps")
    out = {"final": final, "start": start, "interrupt_position": at_interrupt}
    if trial.get("form") == "relative":
        if final is not None and start is not None:
            out["minus_start"] = final - start
            out["ends_at_start_plus_steps"] = final - start == steps
        if final is not None and at_interrupt is not None:
            out["minus_interrupt"] = final - at_interrupt
            out["ends_at_interrupt_plus_steps"] = final - at_interrupt == steps
    else:
        out["target"] = trial.get("target")
        out["ends_at_target"] = final is not None and final == trial.get("target")
    tx = trial.get("interrupt_tx_us")
    end = trial.get("window_end_us")
    out["stationary_endpoint"] = stationary_endpoint(samples, tx, end)
    arrived, previous = [], None
    for s in sorted(samples, key=lambda s: s["windows"]["motion"][0]):
        bit = bool(s["motion"] & IN_POSITION)
        if previous is not None and bit != previous[0]:
            arrived.append({"to": int(bit), "bracket_us": [previous[1], s["windows"]["motion"][1]]})
        previous = (bit, s["windows"]["motion"][0])
    out["arrived_transitions"] = arrived
    if tx:
        out.update(post_request_evidence(samples, tx, at_interrupt))
        before = [s for s in sorted(samples, key=lambda s: s["windows"]["motion"][0]) if s["windows"]["motion"][0] < tx]
        if before:
            b = before[-1]
            out["newest_before"] = {"motion": b["motion"], "speed": b.get("speed"), "running": stops.running(b),
                                    "age_at_marker_us": tx - b["windows"]["motion"][0]}
    edges = trial.get("edges") or []
    if tx:
        out["edges_after_interrupt"] = [{"at_us": e["at_us"] - tx, "active": e["active"]} for e in edges
                                        if tx < e["at_us"] and (end is None or e["at_us"] <= end)]
    out["running_episodes"] = count_starts(samples, None, None, 1)["running_episodes"]
    return out


# --------------------------------------------------------------------------
# Live sequencing

class Live:
    """Run state: console, scenario record facts, events, samples, bench views."""

    def __init__(self, console, run, baseline, args, timeout):
        self.console, self.run, self.baseline, self.args, self.timeout = console, run, baseline, args, timeout
        self.facts = facts()
        self.events, self.samples, self.views = [], [], []
        self.record = {"running_members": [], "max_age_ms": records.MAX_AGE_MS}
        self.current = None  # Name of the named state the drives are in.
        self.snapshots = {}
        self.detail = {}
        self.written = set()
        self.group = False
        self.stop_unconfirmed = False
        self.start_guard = None  # Wired 20 retains each case's sources until verified.

    def call(self, name, **kwargs):
        reply = self.console.command(name, timeout_s=kwargs.pop("timeout_s", self.timeout), **kwargs)
        self.events.append({"command": name, "arguments": {k: v for k, v in kwargs.items()}, "ok": reply.get("ok"),
                            "result": reply.get("result"), "reason": reply.get("reason"),
                            "operation_id": reply.get("operation_id"), "started_us": reply.get("started_us")})
        return reply

    def checked(self, name, **kwargs):
        reply = self.call(name, **kwargs)
        if not reply.get("ok"):
            raise probe.BenchError("%s refused/failed: %s %s" % (name, reply.get("result", reply.get("outcome")),
                                                                 reply.get("reason") or ""))
        return reply

    def read_state(self, address):
        reply = self.call("read-state", address=address)
        s = stops.sample(reply)
        if (self.snapshots.get("interrupt") or {}).get("pending"):
            if not s or s["alarm"] or s["motion"] & (ALARM | RELEASED) or s["address"] != OWNER:
                raise probe.BenchError("lost valid drive state during interrupt")
        if s:
            s.update(binding=reply.get("generation"), serial=(reply.get("host_serial") or {}).get("generation"),
                     target=reply.get("target"))
            self.samples.append(s)
        return s

    def state(self, address=OWNER):
        """bench_stop_inputs helpers (wait_running) read state through this name."""
        return self.read_state(address)

    def view(self):
        v = self.checked("bench", host_args=())
        self.views.append(v)
        return v

    def edges(self):
        found, lost = records._merge_edges([records._bench_view(v) for v in self.views if v.get("ok")])
        return found, lost


def write_setting(live, address, key, value):
    """One state write through its planned ordinary route with the stated facts; read back."""
    entry = {"drive": address, "key": key, "index": None, "candidate": value}
    steps, refusal = records.plan_entry(live.baseline, entry, live.args.image_level, live.facts, restore=False)
    if refusal:
        raise probe.BenchError("no ordinary route for %s: %s" % (key, refusal["reason"]))
    step = dict(steps[0], target=value, candidate=value)
    command, kwargs, text = records.write_call({"key": key, "index": None}, value, address)
    step["write"] = {"command": command, "kwargs": kwargs, "text": text}
    records.use_drive(live.console, address, timeout_s=live.timeout)
    outcome = records.apply_write(live.console, step, timeout_s=live.timeout)
    live.run.field(entry, baseline=step["baseline"])
    live.written.add((address, key))
    reply = outcome["reply"]
    ending, _ = records.readback(live.console, step, timeout_s=live.timeout)
    live.events.append({"command": text, "ok": reply.get("ok"), "operation_id": reply.get("operation_id"),
                        "outcome": reply.get("outcome"), "readback": ending})
    if outcome["uncertain"] or not outcome["written"]:
        live.run.field(entry, uncertain=outcome["uncertain"], reason="write %s %s refused or uncertain; not replayed" % (key, value))
        raise probe.BenchError("write %s %s on %d refused or uncertain: %s" % (key, value, address, outcome["result"]))
    if ending != value:
        live.run.field(entry, uncertain=True, reason="write %s %s read back %s" % (key, value, ending))
        raise probe.BenchError("write %s %s on %d read back %s" % (key, value, address, ending))
    live.run.field(entry, ending=ending)
    return ending


def read_line(live, addresses=None):
    """Fresh io read (nine words) and the 0x0050 mode of each drive."""
    out = {}
    for address in (DRIVES if addresses is None else addresses):
        io = live.checked("io", driver_args=("read",), address=address)
        out[address] = {"io": list(io["observation"]["raw"])}
    return out


def read_modes(live):
    out = {}
    for address in DRIVES:
        reply = live.checked("driver", driver_args=("read",), address=address)
        out[address] = reply["observation"]["raw"][6]
    return out


def enter_state(live, name, *, verify_only=False):
    """Write the differing fields of the named state in a safe order: start
    functions removed first, X3, Y0, the position mode, function 7 last; each
    read back. Ends with a line check and clears the cached input agreement."""
    state = STATES[name]
    if live.group and not state["group"]:
        live.call("group-clear")
        live.group = False
    current = read_line(live)
    modes = read_modes(live)
    guard = vars(live).get("start_guard")
    plan = []
    for address in DRIVES:
        words = current[address]["io"]
        if words[1] == 7 and state["x0"][address] != 7:
            plan.append((address, "io.x0", state["x0"][address]))
    for address in DRIVES:
        if current[address]["io"][4] != state["x3"][address]:
            plan.append((address, "io.x3", state["x3"][address]))
    if current[OWNER]["io"][6] != state["y0"]:
        plan.append((OWNER, "io.y0", state["y0"]))
    for address, mode in sorted(state["mode"].items()):
        if modes[address] != mode:
            plan.append((address, "drive.position-mode", mode))
    for address in DRIVES:
        words = current[address]["io"]
        if words[1] != state["x0"][address] and not (words[1] == 7 and state["x0"][address] != 7):
            plan.append((address, "io.x0", state["x0"][address]))
    if verify_only and plan:
        raise probe.BenchError("initial layout or position mode differs from BASE")
    done = []
    for address, key, value in plan:
        if guard:
            guard.write(address, key, value)
        else:
            write_setting(live, address, key, value)
        done.append({"drive": address, "key": key, "value": value})
    # The session-level io/config agreement, while no drive is reserved: an
    # armed member refuses its io read (axis_conflict), so a later interlock
    # during a session could not compute it.
    live.record["input_agreement"] = records.check_input_agreement(live.console, timeout_s=live.timeout)
    live.current = name
    line = line_check(live, name)
    if any(w["drive"] == OWNER and w["key"] == "drive.position-mode" for w in done):
        proof = live.snapshots.get("position_relation")
        if proof and proof.get("receipt"):
            proof.setdefault("before_mode_change", []).append(proof.pop("receipt"))
            proof.pop("attempt", None)
    if guard:
        if live.record["input_agreement"].get("verdict") != "PASS":
            raise probe.BenchError("input agreement failed for " + name)
        after = read_modes(live)
        if any(after[a] != state["mode"].get(a, 0) for a in DRIVES):
            raise probe.BenchError("position modes differ from " + name)
        guard.select(OWNER)
    else:
        # A selection change invalidates all member bindings.
        records.use_drive(live.console, OWNER, timeout_s=live.timeout)
    if state["group"]:
        joined = live.checked("group-set", host_args=tuple(str(a) for a in DRIVES), timeout_s=max(live.timeout, 10))
        live.group = True
        for address in DRIVES:
            live.checked("group-reference", host_args=(str(address), "revoke"))
        bench_group.qualify(live, joined, functions=expected_io(state, OWNER)[1:5])
    entry = {"state": name, "writes": done, "line": line, "modes_before": modes}
    live.events.append({"command": "enter state", **entry})
    return entry


def line_check(live, name, skip=(), rows=None):
    """Step 4: fresh assignments, polarity and outputs of drives 1, 2 and 4
    equal the named state; no drive outside the state's members holds 7-13 on
    X0 or X3. ``skip`` (reserved armed members) are compared from the
    firmware trigger's isolation rows instead (``rows``)."""
    state = STATES[name]
    reads = read_line(live, [a for a in DRIVES if a not in skip])
    problems = []
    for address in DRIVES:
        want = expected_io(state, address)
        if address in reads:
            got = reads[address]["io"]
            if got != want:
                problems.append("drive %d io %s, state %s wants %s" % (address, got, name, want))
        elif rows is not None:
            row = next((r for r in rows if r.get("address") == address), None)
            if row is None or row.get("io") != want[:5]:
                problems.append("drive %d trigger row io %s, state %s wants %s" % (
                    address, None if row is None else row.get("io"), name, want[:5]))
        for terminal, index in (("x0", 1), ("x3", 4)):
            function = (reads.get(address) or {}).get("io", want)[index]
            if 7 <= function <= 13 and address not in state["members"]:
                problems.append("drive %d outside the case holds %d on %s" % (address, function, terminal))
    out = {"state": name, "reads": {a: r["io"] for a, r in reads.items()}, "problems": problems}
    live.events.append({"command": "line check", **out})
    if problems:
        raise probe.BenchError("shared line check: " + "; ".join(problems))
    return out


def reference_reads(console, address, timeout):
    """The documented fresh sequence after the last write (docs/ess_input_start.md),
    selected axis: read config, driver read (0x0050), motion-profile read,
    read state. A read cannot qualify a speed relation. The profile session
    stays open because ``bench_records.read_group`` forgets the snapshot
    after its read. This campaign supplies no start-speed evidence. A
    revoked drive must refuse the arm. Raises on a refused read."""
    records.use_drive(console, address, timeout_s=timeout)
    out = {}
    for name, kwargs in (("read-config", {}), ("driver", {"driver_args": ("read",)})):
        reply = console.command(name, address=address, timeout_s=timeout, **kwargs)
        if not reply.get("ok"):
            raise probe.BenchError("%s refused/failed: %s" % (name, reply.get("result", reply.get("outcome"))))
        out[name] = {"operation_id": reply.get("operation_id"),
                     "raw": (reply.get("observation") or {}).get("raw") if name == "driver" else None}
    console.command("motion-profile", host_args=("forget",), timeout_s=timeout)
    profile = motion.profile_snapshot(console, "read", timeout_s=timeout)
    out["motion-profile"] = list(profile["current"])
    state = console.command("read-state", address=address, timeout_s=timeout)
    if not state.get("ok"):
        raise probe.BenchError("read state refused/failed: %s" % state.get("result", state.get("outcome")))
    out["read-state"] = state
    return out


def selected_reference(live, address=OWNER):
    """reference_reads, then the FINITE_MOVE record with triggers inhibited
    (installed last: a later record for the terminal replaces it)."""
    profile = None
    if vars(live).get("start_guard"):
        profile = live.start_guard.reference()
    elif getattr(vars(live).get("args"), "group_relations", None) and not live.group:
        proof = live.snapshots.setdefault("position_relation", dict(
            evidence=bench_group.evidence(live, address), checks=[]))
        pin = live.detail["profiles"][address]
        records.use_drive(live.console, address, timeout_s=live.timeout)
        profile = position_evidence.qualify(live, address, proof, expected_binding={"serial_generation": pin["serial"]})
        if profile["original"] != pin["words"]:
            raise probe.BenchError("selected start profile source changed")
    if profile is not None:
        driver = live.checked("driver", driver_args=("read",), address=address)["observation"]
        if driver["raw"][6] != STATES[live.current]["mode"][address]:
            raise probe.BenchError("selected position mode changed")
        reads = {"motion-profile": profile["current"], "driver": driver,
                 "read-state": live.checked("read-state", address=address)}
    else:
        reads = reference_reads(live.console, address, live.timeout)
    live.events.append({"command": "reference reads", "address": address, "driver": reads["driver"]["raw"],
                        "profile": reads["motion-profile"]})
    s = stops.sample(reads["read-state"])
    if s:
        live.samples.append(s)
    out = {"driver": reads["driver"]["raw"], "profile": reads["motion-profile"],
           "position": stops.position(s) if s else None, "state": s}
    live.checked("io-qualification-install",
                 host_args=(str(address), START_TERMINAL, "7", "0", "finite-move", "unknown", "triggers-inhibited"))
    return out


def group_reference(live):
    """Members after group set: group read state, driver read (0x0050) per
    member, then the member FINITE_MOVE records. A member record captures the
    member's checked state: before group read state it is refused
    ``reads_required`` (measured, wired bench 09)."""
    out = {"driver": {}}
    reply, positions = bench_group.group_state(live)
    out["group_read_state"] = reply.get("operation_id")
    out["start_read"] = reply
    for address in DRIVES:
        out["driver"][address] = live.checked("driver", driver_args=("read",), address=address)["observation"]["raw"][6]
    for address in DRIVES:
        live.checked("io-qualification-install", host_args=("member", str(address), START_TERMINAL, "7", "0", "finite-move",
                                                            "unknown", "triggers-inhibited"))
    out["positions"] = positions
    out["samples"] = {}
    after = stops.last_operation(reply)
    for address in DRIVES:
        s = out["samples"][address] = live.read_state(address)
        if (not stops.current_sample(s, address, after, reply["binding_generation"], reply["host_serial"]["generation"])
                or stops.moving(s) or s["alarm"] or s["motion"] & (ALARM | RELEASED)
                or stops.position(s) != positions[address]):
            live.detail["failed_group_reference"] = out
            live.snapshots.pop("member_relations", None)
            raise probe.BenchError("drive %d state contradicts the group reference" % address)
        after = s["operation_id"]
    bench_group.check(live)
    return out


def inspect(live, session):
    return live.checked("arm-inspect", host_args=(str(session),))["session"]


def wait_phase(live, session, done, limit_s):
    clock = time.monotonic
    deadline = clock() + limit_s
    while True:
        s = inspect(live, session)
        if done(s) or clock() >= deadline:
            return s
        time.sleep(0.05)


def compact(session):
    return {"phase": session.get("phase"), "error": session.get("error"), "source": (session.get("source") or {}).get("state"),
            "members": {m["address"]: {k: (m.get("result") or {}).get(k) for k in ("outcome", "running_observed",
                                                                                     "change_observed", "position_change")}
                        for m in session.get("members", [])}}


def arm(live, form, value, group=False, rpm=FINITE_RPM, poll_ms=50, window_ms=10000):
    tokens = [START_TERMINAL, form, str(value), str(rpm)] + (["group"] if group else []) + \
        ["poll-ms", str(poll_ms), "window-ms", str(window_ms)]
    reply = live.call("arm-position", host_args=tuple(tokens))
    if not reply.get("ok"):
        return None, reply
    session = reply["session"]["operation_id"]
    armed = wait_phase(live, session, lambda s: s["phase"] != "staging", 5.0)
    return session, armed


def finish_session(live, session):
    """Disarm if still active, then release; both results recorded."""
    out = {}
    s = inspect(live, session)
    if s["phase"] != "done":
        out["disarm"] = live.call("disarm", host_args=(str(session),)).get("result")
    out["release"] = live.call("release", operation_id=session).get("ok")
    return out


def settle_stopped(live, members, group=False):
    """After a session: fresh stopped reads of the members; if one still
    moves, the prepared stop at once (``group stop fast`` in NB) and a fresh
    stopped read. Returns (continued, reads)."""
    moving = []
    reads = {}
    for address in members:
        s = live.read_state(address)
        reads[address] = s
        if s is None or stops.moving(s):
            moving.append(address)
    if moving:
        if vars(live).get("start_guard"):
            live.start_guard.stop()
        elif group and live.snapshots.get("member_relations"):
            bench_group.fast_stop(live)
        elif group:
            live.call("group-stop", host_args=("fast",), timeout_s=max(live.timeout, 10))
        else:
            for address in moving:
                live.call("stop", stop_policy="fast", address=address)
        for address in members:
            probe.observe_stopped(live.console, address=address, timeout_s=live.timeout,
                                  on_sample=lambda r: live.samples.append(stops.sample(r)) if stops.sample(r) else None)
    return moving, reads


# Evidence left before each armed trial or unarmed pulse: an input-start trial
# used up to about 2800 records and 1.8 MB (wired bench 09, 10 December); the
# margin keeps one trial, the restoration and the ending reads. It stays below
# the soak's per-case check (bench_switch, 4 MiB and 6000 records), so a soak
# case admitted by that check is not refused here after its setup reads.
TRIAL_EVIDENCE_BYTES = 3 * 1024 * 1024
TRIAL_EVIDENCE_RECORDS = 5000


def require_headroom(live):
    """Refuse the next trial before any traffic unless it and the restoration fit the evidence budget."""
    problem = probe.headroom_problem(live.console, TRIAL_EVIDENCE_BYTES, TRIAL_EVIDENCE_RECORDS,
                                     "one trial and the restoration")
    if problem:
        raise probe.BenchError(problem + "; no further trial")


def armed_trial(live, form, value, width_ms, *, group=False, hook=None, limit_s=None, poll_ms=50, settle=True):
    """One armed start: references, arm, line check, firmware trigger, observation
    to done with bench views (aux1 edges), optional hook(live, session_view,
    seconds_since_on, trial) for stops, then settle, release."""
    require_headroom(live)
    trial = {"form": form, "value": value, "width_ms": width_ms, "group": group}
    trial["reference"] = group_reference(live) if group else selected_reference(live)
    guard = vars(live).get("start_guard")
    if guard:
        guard.case["pending"] = "arm-position"
    session, armed = arm(live, form, value, group=group, poll_ms=poll_ms)
    if session is None:
        if guard and bench_group._refused_before_tx(armed):
            guard.case["pending"] = None
        trial["refused"] = "arm %s %s" % (armed.get("result"), armed.get("reason"))
        trial["arm_reply"] = {k: armed.get(k) for k in ("result", "reason", "refused_address")}
        return trial
    trial["session_id"] = session
    try:
        if armed["phase"] != "armed":
            trial["refused"] = "session %s: %s" % (armed["phase"], armed.get("error"))
            trial["refused_session"] = armed
            return trial
        trial["armed"] = {"members": [{k: m.get(k) for k in ("address", "staged_words", "expected_displacement",
                                                             "expected_endpoint", "baseline_position", "position_mode")}
                                      for m in armed.get("members", [])]}
        if guard:
            guard.staged(session, armed, trial)
        if group and not live.snapshots.get("memory_three_armed"):
            mem = live.call("memory")
            live.snapshots["memory_three_armed"] = {k: v for k, v in mem.items() if k not in ("type", "profile", "id")}
        state = STATES[live.current]
        trial["line"] = line_check(live, live.current, skip=state["members"])
        live.view()
        if guard:
            guard.case["pending"] = "arm-trigger"
        trigger = live.call("arm-trigger", host_args=(str(session), START_OUTPUT, str(width_ms)))
        trial["trigger"] = {k: trigger.get(k) for k in ("ok", "result", "reason", "refused_address")}
        decided = wait_phase(live, session, lambda s: s["phase"] != "triggering", 5.0)
        if guard:
            if decided.get("operation_id") != session or decided.get("phase") == "triggering":
                raise probe.BenchError("unresolved input trigger")
            guard.case["pending"] = None
        isolation = decided.get("isolation") or {}
        trial["isolation"] = {"admitted": isolation.get("admitted"), "row": isolation.get("row"),
                              "address": isolation.get("address"), "reason": isolation.get("reason"),
                              "rows": [{k: r.get(k) for k in ("address", "member", "row", "reason", "io", "state",
                                                               "io_age_us", "state_age_us", "io_started_us")}
                                       for r in isolation.get("rows", [])]}
        if not trigger.get("ok") or not isolation.get("admitted"):
            trial["refused_session"] = decided
            trial["refused"] = "trigger %s %s (%s %s)" % (trigger.get("result"), trigger.get("reason"),
                                                          isolation.get("row"), isolation.get("reason"))
            return trial
        # Members' I/O words as the firmware read them just before the ON (step 4).
        trial["line_rows"] = line_rows_check(live.current, trial["isolation"]["rows"])
        on_us = (decided.get("source") or {}).get("on_us")
        trial["on_us"] = on_us
        clock = time.monotonic
        began = clock()
        timeline = []
        limit = limit_s or (width_ms / 1000.0 + 10.0)
        # A bench view every ~0.2 s (16 recent aux1 edges per view; a trial makes
        # at most a few) and the session view every other turn: the session
        # replies of three members are ~5 kB and the run's evidence store is
        # bounded (wired bench 09: 10 Hz inspection filled 16 MiB in 3.5 min).
        turn, s = 0, decided
        while True:
            v = live.view()
            if turn % 2 == 0:
                s = inspect(live, session)
                timeline.append(dict(compact(s), now_us=v.get("now_us")))
            if hook is not None:
                hook(live, s, clock() - began, trial)
            if s["phase"] == "done" or clock() - began > limit:
                break
            turn += 1
            time.sleep(0.15)
        trial["timeline"] = timeline
        final = inspect(live, session)
        trial["session"] = final
        found, lost = live.edges()
        trial["edges"] = [e for e in found if e["at_us"] >= (on_us or 0) - 2000000]
        trial["lost_edge_windows"] = lost
        trial["analysis"] = start_trial(final, trial["edges"])
    except BaseException as error:
        if guard:
            guard.case["first_error"] = repr(error)
            if live.console.synchronized and not live.stop_unconfirmed:
                guard.stop()
        raise
    finally:
        trial["finish"] = finish_session(live, session)
        if guard and trial["finish"]["release"] is not True:
            guard.case["pending"] = "release"
            raise probe.BenchError("start session release failed")
        if settle:
            members = STATES[live.current]["members"] if group else [OWNER]
            moving, reads = settle_stopped(live, members, group=group)
            if moving:
                trial["continued_motion"] = moving
            trial["after"] = {a: (stops.position(s) if s else None) for a, s in reads.items()}
    return trial


def line_rows_check(name, rows):
    state = STATES[name]
    problems = []
    for row in rows:
        want = expected_io(state, row["address"])[:5]
        if row.get("io") != want:
            problems.append("drive %s trigger row io %s, state %s wants %s" % (row["address"], row.get("io"), name, want))
    if problems:
        raise probe.BenchError("shared line check at the trigger: " + "; ".join(problems))
    return {"rows": len(rows), "problems": problems}


def unarmed_pulse(live, output, width_ms, named):
    """One deliberate unarmed ON through the D14 interlock (bench_records.bench_on)."""
    require_headroom(live)
    live.record["running_members"] = named
    try:
        reply = records.bench_on(live.console, output, width_ms, live.record)
    finally:
        live.record["running_members"] = []
    live.views.append(reply)
    o = records._bench_view(reply)["outputs"][output]
    return o["on_us"]


def start_member(address=OWNER):
    return {"address": address, "output": START_OUTPUT, "terminal": START_TERMINAL, "function": 7, "polarity": 0,
            "effect": records.START_EFFECT}


def sample_for(live, address, seconds, every=3, pause_s=0.04):
    """read state about every 70 ms for ``seconds`` and a bench view every
    ``every`` reads. The pause bounds the evidence volume: back-to-back reads
    filled the 64 MiB store during I3 (wired bench 09)."""
    began, index = time.monotonic(), 0
    while time.monotonic() - began < seconds:
        live.read_state(address)
        index += 1
        if index % every == 0:
            live.view()
        time.sleep(pause_s)
    live.view()


def stage_only(live, form, value):
    """Stage the 0x0021 words through the arm (no start word), then disarm untriggered.
    The documented fresh reads come first (the arm needs 0x0050 from a current driver read)."""
    selected_reference(live)
    session, armed = arm(live, form, value)
    if session is None:
        raise probe.BenchError("staging arm refused: %s %s" % (armed.get("result"), armed.get("reason")))
    words = [m.get("staged_words") for m in armed.get("members", [])]
    finish = finish_session(live, session)
    if armed["phase"] != "armed":
        raise probe.BenchError("staging arm ended %s: %s" % (armed["phase"], armed.get("error")))
    return {"session": session, "staged_words": words, "finish": finish}


# ----------------------------------------------------------------- cases

def run_start(live, case):
    trials = []
    p0 = None
    for index in range(case["runs"]):
        if case["form"] == "absolute":
            if p0 is None:
                p0 = selected_reference(live)["position"]
            value = p0 + case["steps"] if index % 2 == 0 else p0
        else:
            value = case["steps"]
        trial = armed_trial(live, case["form"], value, case["width_ms"])
        trial["index"] = index + 1
        trials.append(trial)
        if trial.get("continued_motion"):
            raise probe.BenchError("motion continued after an input start; prepared stop sent; case ended")
    return {"trials": trials, "summary": summarize_starts(trials), "p0": p0}


def run_width(live, case):
    live.snapshots.setdefault("stage", []).append(stage_only(live, "relative", case["steps"]))
    trials = []
    for width in case["widths"]:
        for index in range(case["runs"]):
            records.use_drive(live.console, OWNER, timeout_s=live.timeout)
            line_check(live, live.current)
            before = live.read_state(OWNER)
            first = len(live.samples)
            live.view()
            trial = {"width_ms": width, "index": index + 1, "before": stops.position(before) if before else None}
            try:
                trial["on_us"] = unarmed_pulse(live, START_OUTPUT, width, [start_member()])
            except records.InterlockRefused as error:
                trial["interlock_refused"] = error.entry.get("reason")
                trials.append(trial)
                continue
            sample_for(live, OWNER, width / 1000.0 + 1.0 + POST_RELEASE_S)
            moving, reads = settle_stopped(live, [OWNER])
            after = reads[OWNER]
            trial["after"] = stops.position(after) if after else None
            trial["continued_motion"] = moving or None
            trial["samples"] = live.samples[first:]
            found, _ = live.edges()
            trial["y0_on_edges"] = len(running_on_edges(found, trial["on_us"], trial["on_us"] + 3000000))
            trial["count"] = count_starts(trial["samples"], trial["before"], trial["after"], case["steps"],
                                          trial["y0_on_edges"])
            trial["d_us"] = start_delay_us(found, trial["on_us"])
            trials.append(trial)
    return {"trials": trials, "table": width_table(trials)}


def run_held(live, case):
    trials = []
    for index in range(case["runs"]):
        if case["form"] == "absolute":
            value = selected_reference(live)["position"] + case["steps"]
        else:
            value = case["steps"]
        trial = armed_trial(live, case["form"], value, case["width_ms"], limit_s=case["width_ms"] / 1000.0 + 12.0)
        trial["index"] = index + 1
        trial["held"] = held_analysis(trial)
        trials.append(trial)
    return {"trials": trials, "summary": summarize_starts(trials)}


def _moving_witness(s, trial):
    """A RUNNING sample of the session or a Y0 running-on edge after the ON."""
    w = trial.setdefault("moving_witness", {})
    for m in s.get("members", []):
        r = m.get("result") or {}
        if r.get("running_observed"):
            w[m["address"]] = w.get(m["address"]) or "running_sample"
    return w


def run_serial_stop(live, case):
    trials = []
    for name in case_states(case):
        if live.current != name:
            enter_state(live, name)
        for policy in case["policies"]:
            for index in range(case["runs"]):
                sent = {}

                def hook(live_, s, since_on, trial, policy=policy, sent=sent):
                    w = _moving_witness(s, trial)
                    if not sent and since_on >= case["stop_at_s"]:
                        found, _ = live_.edges()
                        if trial.get("on_us") and running_on_edges(found, trial["on_us"]):
                            w[OWNER] = w.get(OWNER) or "y0_running_edge"
                        view = live_.view()
                        if case.get("diagnose_s"):
                            # The stop runs while drive 4 is read back to back from its admission on.
                            handle = live_.console.begin("stop", stop_policy=policy, address=OWNER,
                                                         timeout_s=max(live_.timeout, 10))
                            first = len(live_.samples)
                            began = time.monotonic()
                            while time.monotonic() - began < case["diagnose_s"]:
                                live_.read_state(OWNER)
                            trial["diagnostic_samples"] = live_.samples[first:]
                            sent["reply"] = live_.console.wait(handle, release=True)
                        else:
                            sent["reply"] = live_.call("stop", stop_policy=policy, address=OWNER)
                        sent["at_us"] = view.get("now_us")
                        trial["stop"] = {"policy": policy, "result": sent["reply"].get("result"),
                                         "operation_id": sent["reply"].get("operation_id"), "at_us": sent["at_us"],
                                         "witness_before": dict(w)}

                if name == "NA-abs":
                    p = selected_reference(live)["position"]
                    value = p + (case["steps"] if index % 2 == 0 else -case["steps"])
                    form = "absolute"
                else:
                    value, form = case["steps"] if index % 2 == 0 else -case["steps"], "relative"
                trial = armed_trial(live, form, value, case["width_ms"], hook=hook)
                trial.update(index=index + 1, policy=policy, state=name)
                trial["moving_witness"] = (trial.get("stop") or {}).get("witness_before", {})
                trial["classification"] = stop_classification(trial, case["steps"], (trial.get("stop") or {}).get("at_us"))
                trials.append(trial)
                if trial.get("continued_motion"):
                    raise probe.BenchError("motion continued after the serial stop; prepared stop sent; case ended")
    return {"trials": trials}


def session_member(session_view, address, terminal_function=5):
    row = next((r for r in (session_view.get("isolation") or {}).get("rows", []) if r.get("address") == address), None)
    if row is None:
        return None
    return {"address": address, "output": STOP_OUTPUT, "terminal": STOP_TERMINAL, "function": terminal_function,
            "polarity": 0, "effect": "stop",
            "session_io": {"session": session_view["operation_id"], "raw": list(row["io"]), "started_us": row["io_started_us"]},
            "session_phase": session_view.get("phase")}


def _input_stop_hook(case, members):
    def hook(live, s, since_on, trial):
        w = _moving_witness(s, trial)
        found, _ = live.edges()
        if trial.get("on_us") and running_on_edges(found, trial["on_us"]):
            w[OWNER] = w.get(OWNER) or "y0_running_edge"
        if trial.get("stop_pulse") is None and since_on >= case["stop_at_s"]:
            named = [session_member(s, a) for a in members]
            trial["witness_before"] = dict(w)
            try:
                on = unarmed_pulse(live, STOP_OUTPUT, case["stop_hold_ms"], [n for n in named if n])
                trial["stop_pulse"] = {"on_us": on, "hold_ms": case["stop_hold_ms"]}
            except records.InterlockRefused as error:
                trial["stop_pulse"] = {"refused": error.entry.get("reason"), "row": error.entry.get("row")}
    return hook


def run_input_stop(live, case, group=False):
    trials = []
    members = DRIVES if group else [OWNER]
    for index in range(case["runs"]):
        if group:
            form, value = "absolute-by", case["steps"] if index % 2 == 0 else -case["steps"]
        else:
            p = selected_reference(live)["position"]
            form, value = "absolute", p + (case["steps"] if index % 2 == 0 else -case["steps"])
        trial = armed_trial(live, form, value, case["width_ms"], group=group, hook=_input_stop_hook(case, members))
        trial["index"] = index + 1
        trial["moving_witness"] = trial.get("witness_before", {})
        trial["classification"] = stop_classification(trial, case["steps"], (trial.get("stop_pulse") or {}).get("on_us"))
        trials.append(trial)
        if trial.get("continued_motion"):
            raise probe.BenchError("motion continued after the X3 stop input; prepared stop sent; case ended")
        if group and trial.get("refused"):
            break
    return {"trials": trials}


def run_held_stop(live, case):
    trials = []
    for index in range(case["runs"]):
        sent = {}

        def hook(live_, s, since_on, trial):
            w = _moving_witness(s, trial)
            if not sent and since_on >= case["stop_at_s"]:
                found, _ = live_.edges()
                if trial.get("on_us") and running_on_edges(found, trial["on_us"]):
                    w[OWNER] = w.get(OWNER) or "y0_running_edge"
                view = live_.view()
                sent["reply"] = live_.call("stop", stop_policy="fast", address=OWNER)
                after = live_.view()
                out = next((o for o in after.get("outputs", []) if o.get("name") == START_OUTPUT), {})
                trial["stop"] = {"policy": "fast", "result": sent["reply"].get("result"), "at_us": view.get("now_us"),
                                 "witness_before": dict(w), "output_after": {k: out.get(k) for k in
                                                                             ("active", "off_us", "off_reason")}}
        trial = armed_trial(live, "relative", case["steps"], case["width_ms"], hook=hook,
                            limit_s=case["width_ms"] / 1000.0 + 10.0)
        trial["index"] = index + 1
        trial["moving_witness"] = (trial.get("stop") or {}).get("witness_before", {})
        trial["classification"] = stop_classification(trial, case["steps"], (trial.get("stop") or {}).get("at_us"))
        trials.append(trial)
    return {"trials": trials}


def run_disarm(live, case):
    out = {}
    # (a) Disarm before the trigger, then the trigger: refused with no port call.
    p = selected_reference(live)["position"]
    session, armed = arm(live, "absolute", p + case["steps"])
    if session is None:
        raise probe.BenchError("A9 arm refused: %s %s" % (armed.get("result"), armed.get("reason")))
    before = live.view()
    disarm = live.call("disarm", host_args=(str(session),))
    trigger = live.call("arm-trigger", host_args=(str(session), START_OUTPUT, str(case["width_ms"])))
    after = live.view()
    ons = lambda v: next((o.get("ons") for o in v.get("outputs", []) if o.get("name") == START_OUTPUT), None)
    s = inspect(live, session)
    out["before_trigger"] = {"disarm": disarm.get("result"), "trigger": {k: trigger.get(k) for k in ("ok", "result", "reason")},
                             "bus_traffic": trigger.get("bus_traffic"), "ons_before": ons(before), "ons_after": ons(after),
                             "phase": s.get("phase"), "source": (s.get("source") or {}).get("state")}
    live.call("release", operation_id=session)
    moving, reads = settle_stopped(live, [OWNER])
    out["before_trigger"]["position_after"] = stops.position(reads[OWNER]) if reads[OWNER] else None
    out["before_trigger"]["position_before"] = p
    # (b) Disarm while moving: the move continues to its target.
    p = selected_reference(live)["position"]
    target = p + case["steps"]
    trial = {"target": target, "start": p}
    disarmed = {}

    def hook(live_, s, since_on, trial_):
        w = _moving_witness(s, trial_)
        if not disarmed and w:
            disarmed["reply"] = live_.call("disarm", host_args=(str(s["operation_id"]),)).get("result")
            disarmed["at_s"] = since_on
    # No settle: a disarm is not a stop, and the move must end at its target by itself.
    t = armed_trial(live, "absolute", target, case["width_ms"], hook=hook, settle=False)
    first = len(live.samples)
    sample_for(live, OWNER, 2.5)
    probe.observe_stopped(live.console, address=OWNER, timeout_s=live.timeout,
                          on_sample=lambda r: live.samples.append(stops.sample(r)) if stops.sample(r) else None)
    end = live.read_state(OWNER)
    t.update(disarm=disarmed, final=stops.position(end) if end else None, after_samples=live.samples[first:])
    t["reached_target"] = t["final"] == target
    out["while_moving"] = t
    return out


def run_armed_stop(live, case):
    """A12: a serial stop while armed ends the session STOPPED with start
    not_evaluated; a later trigger is refused before any port call and the
    drive stays at its position. No trigger reaches the bus.

    A13 (``armed-stop-race``): the trigger is sent at once after the stop
    reply. The session stays armed until the post-release interval after the
    stop (2 s), so the trigger reaches the isolation decision, which refuses
    it (L4, member stopped since arming) with no ON."""
    race = case["kind"] == "armed-stop-race"
    label = "A13" if race else "A12"
    p = selected_reference(live)["position"]
    session, armed = arm(live, "absolute", p + case["steps"])
    if session is None:
        raise probe.BenchError("%s arm refused: %s %s" % (label, armed.get("result"), armed.get("reason")))
    out = {"race": race, "position_before": p, "armed_phase": armed.get("phase")}
    before = live.view()
    ons = lambda v: next((o.get("ons") for o in v.get("outputs", []) if o.get("name") == START_OUTPUT), None)
    stop = live.call("stop", stop_policy="fast", address=OWNER)
    if race:
        trigger = live.call("arm-trigger", host_args=(str(session), START_OUTPUT, str(case["width_ms"])))
        decided = wait_phase(live, session, lambda s: s["phase"] != "triggering", 5.0)
        isolation = decided.get("isolation") or {}
        out.update(phase_after_trigger=decided.get("phase"),
                   isolation={k: isolation.get(k) for k in ("decided", "admitted", "row", "address", "reason")},
                   source_triggered=(decided.get("source") or {}).get("triggered"))
    s = wait_phase(live, session, lambda s: s["phase"] == "done", 4.0)
    member = next((m for m in s.get("members", []) if m.get("address") == OWNER), {})
    result = member.get("result") or {}
    if not race:
        trigger = live.call("arm-trigger", host_args=(str(session), START_OUTPUT, str(case["width_ms"])))
    after = live.view()
    out.update(stop={k: stop.get(k) for k in ("ok", "result", "outcome")}, phase=s.get("phase"),
               outcome=result.get("outcome"), start=result.get("start"), execution=result.get("execution"),
               trigger={k: trigger.get(k) for k in ("ok", "result", "reason")}, bus_traffic=trigger.get("bus_traffic"),
               ons_before=ons(before), ons_after=ons(after))
    live.call("release", operation_id=session)
    moving, reads = settle_stopped(live, [OWNER])
    out["continued_motion"] = moving or None
    out["position_after"] = stops.position(reads[OWNER]) if reads[OWNER] else None
    return out


def armed_stop_verdicts(detail):
    concluded = (detail.get("phase") == "done" and detail.get("outcome") == "stopped" and
                 detail.get("start") == "not_evaluated" and detail.get("ons_before") == detail.get("ons_after"))
    if detail.get("race"):
        # The interlock reads are allowed traffic; the refusal is the decision's, not the command's.
        isolation = detail.get("isolation") or {}
        refused = (isolation.get("decided") is True and isolation.get("admitted") is False and
                   isolation.get("row") == "L4" and isolation.get("reason") == "member stopped since arming" and
                   detail.get("phase_after_trigger") == "armed" and detail.get("source_triggered") is False)
    else:
        refused = (detail.get("trigger") or {}).get("ok") is False and not detail.get("bus_traffic")
    sent_ok = concluded and refused
    drive_ok = (not detail.get("continued_motion") and detail.get("position_after") is not None and
                detail.get("position_after") == detail.get("position_before"))
    return {"sent": ("PASS" if sent_ok else "FAIL" if detail else "NOT RUN", None if sent_ok else "armed stop %s" % detail),
            "drive-reported": ("PASS" if drive_ok else "FAIL" if detail else "NOT RUN",
                               None if drive_ok else "position %s -> %s" % (detail.get("position_before"),
                                                                           detail.get("position_after")))}


def run_disarm_inhibit(live, case):
    """A10: disarm is not inhibition; removing function 7 is."""
    out = {}
    p0 = selected_reference(live)["position"]
    out["p0"] = p0
    out["stage1"] = stage_only(live, "absolute", p0 + case["steps"])
    line_check(live, live.current)
    first = len(live.samples)
    live.read_state(OWNER)
    on = unarmed_pulse(live, START_OUTPUT, case["width_ms"], [start_member()])
    sample_for(live, OWNER, 2.5 + POST_RELEASE_S)
    moving, reads = settle_stopped(live, [OWNER])
    out["first_pulse"] = {"on_us": on, "label": "deliberate unarmed start (D13)", "continued_motion": moving or None,
                          "final": stops.position(reads[OWNER]) if reads[OWNER] else None,
                          "samples": live.samples[first:]}
    out["first_pulse"]["reached"] = out["first_pulse"]["final"] == p0 + case["steps"]
    out["first_pulse"]["in_position"] = bool(reads[OWNER] and reads[OWNER]["motion"] & IN_POSITION)
    out["first_pulse"]["running_seen"] = any(stops.running(s) for s in out["first_pulse"]["samples"])
    # Stage P0, remove function 7, pulse again: the drive must stay.
    out["stage2"] = stage_only(live, "absolute", p0)
    write_setting(live, OWNER, "io.x0", 0)
    live.record["input_agreement"] = records.check_input_agreement(live.console, timeout_s=live.timeout)
    state = dict(STATES[live.current], x0={**STATES[live.current]["x0"], OWNER: 0}, members=[])
    STATES["A10-x0-none"] = state
    try:
        line_check(live, "A10-x0-none")
        first = len(live.samples)
        before = live.read_state(OWNER)
        on = unarmed_pulse(live, START_OUTPUT, case["width_ms"], [])
        sample_for(live, OWNER, 1.0 + POST_RELEASE_S)
        moving, reads = settle_stopped(live, [OWNER])
        final = stops.position(reads[OWNER]) if reads[OWNER] else None
        out["second_pulse"] = {"on_us": on, "label": "deliberate unarmed pulse with X0 = 0", "final": final,
                               "continued_motion": moving or None, "samples": live.samples[first:],
                               "before": stops.position(before) if before else None,
                               # Unchanged against the read just before this pulse, no RUNNING
                               # (wired bench 09: drive 4 rests one increment short of its targets).
                               "stayed": before is not None and final == stops.position(before) and not any(
                                   stops.running(s) for s in live.samples[first:])}
    finally:
        write_setting(live, OWNER, "io.x0", 7)  # Cleanup: the state's function 7 again.
        STATES.pop("A10-x0-none", None)
        live.record["input_agreement"] = records.check_input_agreement(live.console, timeout_s=live.timeout)
    return out


def fixed_length_analysis(trial: dict, steps: int, rpm: int) -> dict:
    """A11/A11e: the p29 method 1 length from drive-reported samples.

    The edge position lies between the last sample before the ON and the first
    sample after it whose speed word exceeds the velocity run's ``rpm`` (the
    drive has switched to the staged positioning speed by then); the forward
    run is monotonic. The length is measured only when the drive rests (speed
    0, two samples at one position) before the velocity route's timed stop
    (``stop_due_us``); otherwise that stop may have ended the positioning."""
    on_us = trial.get("on_us")
    due = (trial.get("terminal") or {}).get("stop_due_us")
    samples = [s for s in trial.get("samples") or [] if s.get("address") in (None, OWNER)]
    out = {"steps": steps, "length_bracket": None, "rest_before_stop": False, "consistent": None, "missing": None}
    if not on_us or type(due) is not int:
        out["missing"] = "no ON" if not on_us else "no timed stop due time"
        return out
    before = [s for s in samples if s["windows"]["feedback"][1] <= on_us]
    after = [s for s in samples if s["windows"]["feedback"][0] >= on_us]
    switched = next((s for s in after if 0 < s["speed"] < 0x8000 and s["speed"] > rpm), None)
    rest = None
    for first, second in zip(after, after[1:]):
        if second["windows"]["feedback"][1] >= due:
            break
        if not first["speed"] and not second["speed"] and stops.position(first) == stops.position(second):
            rest = second
            break
    out["switched_us"] = switched["windows"]["feedback"] if switched else None
    out["stop_due_after_on_ms"] = round((due - on_us) / 1000.0, 1)
    if not before or rest is None:
        out["missing"] = "no sample before the ON" if not before else \
            "no rest before the timed stop (due %.1f ms after the ON)" % out["stop_due_after_on_ms"]
        return out
    end = stops.position(rest)
    high = end - stops.position(before[-1])
    low = end - stops.position(switched) if switched else None
    out.update(rest_before_stop=True, end=end, length_bracket=[low, high],
               consistent=(low is None or low <= steps) and steps <= high)
    return out


def run_fixed_length(live, case):
    """A11: function 7 during serial speed mode (p29 method 1)."""
    out = {"trials": []}
    records.use_drive(live.console, OWNER, timeout_s=live.timeout)
    live.checked("read-config", address=OWNER)
    snap = live.checked("velocity-read", address=OWNER)
    v = snap["velocity_parameters"]
    live.snapshots["velocity"] = {"operation_id": snap["operation_id"], "address": OWNER,
                                  "words": [v["raw_speed"], v["raw_acceleration_time"], v["raw_deceleration_time"]],
                                  "baseline_words": records.snapshot_words(live.baseline, OWNER, "velocity")}
    for index in range(case["runs"]):
        out.setdefault("stages", []).append(stage_only(live, "relative", case["steps"]))
        records.use_drive(live.console, OWNER, timeout_s=live.timeout)
        live.checked("read-config", address=OWNER)
        live.checked("velocity-read", address=OWNER)
        live.checked("velocity-qualification-install", host_args=("rpm", "ramp", "inputs"))
        line_check(live, live.current)  # Before the pre-start io read: only reads may follow it (row L3).
        pre = stops.pre_start(live)
        handle = live.console.begin("velocity", velocity_args=(str(case["rpm"]), "rpm", "native", str(case["duration_ms"]),
                                                               "configured", "normal"),
                                    address=OWNER, timeout_s=max(live.timeout, 10))
        trial = {"index": index + 1, "rpm": case["rpm"], "duration_ms": case["duration_ms"]}
        if not handle.accepted:
            trial["refused"] = live.console.wait(handle)
            out["trials"].append(trial)
            continue
        accepted = time.monotonic()
        first = len(live.samples)
        stops.wait_running(live, accepted, case["at_s"])
        named = {"address": OWNER, "output": START_OUTPUT, "terminal": START_TERMINAL, "function": 7, "polarity": 0,
                 "effect": "fixed-length", "operation_id": handle.operation_id, "io_read": pre["io_read"],
                 "between": list(pre["between"])}
        try:
            trial["on_us"] = unarmed_pulse(live, START_OUTPUT, case["width_ms"], [named])
            trial["label"] = "deliberate unarmed pulse during serial velocity (p29 method 1)"
        except records.InterlockRefused as error:
            trial["interlock_refused"] = error.entry.get("reason")
        sample_for(live, OWNER, 2.0 + POST_RELEASE_S)
        trial["terminal"] = {k: v for k, v in live.console.wait(handle, release=True).items()
                             if k in ("ok", "state", "outcome", "status", "detail", "completion", "stop_completion",
                                      "stop_due_us", "stop_inputs")}
        moving, reads = settle_stopped(live, [OWNER])
        trial["continued_motion"] = moving or None
        samples = live.samples[first:]
        trial["samples"] = samples
        edge = None
        if trial.get("on_us"):
            edge = next((s for s in samples if s["windows"]["feedback"][1] <= trial["on_us"]), None)
            before = [s for s in samples if s["windows"]["feedback"][1] <= trial["on_us"]]
            edge = before[-1] if before else None
        trial["position_at_edge"] = stops.position(edge) if edge else None
        trial["final"] = stops.position(reads[OWNER]) if reads[OWNER] else None
        if trial["position_at_edge"] is not None and trial["final"] is not None:
            trial["after_edge"] = trial["final"] - trial["position_at_edge"]
        trial["length"] = fixed_length_analysis(trial, case["steps"], case["rpm"])
        out["trials"].append(trial)
    return out


def group_endpoint_problem(trial, tolerance):
    """Compare the final session and fresh feedback with each armed target."""
    session = trial.get("session") or {}
    armed = trial["armed"]["members"]
    members = session.get("members") or []
    if (session.get("phase") != "done" or session.get("operation_id") != trial["session_id"]
            or any([row["address"] for row in rows] != list(DRIVES) for rows in (armed, members))):
        return "incomplete or different shared start session"
    errors = trial["settled_errors"] = {}
    problems = []
    for stage, member in zip(armed, members):
        address = stage["address"]
        result = member.get("result") or {}
        target = trial["reference"]["positions"][address] + trial["value"]
        errors[address] = trial["after"][address] - target
        if (stage["expected_endpoint"] != target or stage["baseline_position"] != target - trial["value"]
                or result.get("completion") != "finite_stopped" or result.get("position_known") is not True
                or result.get("expected_known") is not True or result.get("expected_change") != trial["value"]
                or abs(errors[address]) > tolerance):
            problems.append("drive %d expected %d, settled at %d" % (address, target, trial["after"][address]))
    return "; ".join(problems) or None


def settle_group_trial(live, trial):
    """Keep the original observations even when a separate stop is needed."""
    guard = vars(live).get("start_guard")
    start = trial["reference"]["start_read"]
    prior = trial.get("stop_terminal")
    after = stops.last_operation(prior) if prior else trial["session_id"]
    trial["settling"] = stops.stopped_states(live, after=after, binding=start["binding_generation"],
                                             serial=start["host_serial"]["generation"])
    try:
        stops.require_stationary(trial["settling"])
    except probe.BenchError as error:
        trial["settling_error"] = str(error)
        if prior:
            live.stop_unconfirmed = True
            return str(error)
        stop = trial["fallback_stop"] = guard.stop() if guard else bench_group.fast_stop(live)
        live.stop_unconfirmed = True
        settled = trial["fallback_settling"] = stops.stopped_states(
            live, after=stops.last_operation(stop), binding=start["binding_generation"],
            serial=start["host_serial"]["generation"])
        if all(stops.is_settled(settled.get(a), a) for a in DRIVES):
            live.stop_unconfirmed = False
        return str(error)
    trial["after"] = {a: stops.position(sample) for a, sample in trial["settling"].items()}
    return None


def run_group_start(live, case):
    trials = []
    live.interrupt_detail = {"trials": trials, "runs": case["runs"]}
    guard = vars(live).get("start_guard")
    blocked = None
    for index in range(case["runs"]):
        value = case["steps"] if index % 2 == 0 else -case["steps"]
        trial = armed_trial(live, "absolute-by", value, case["width_ms"], group=True,
                            poll_ms=case.get("poll_ms", 50), settle=False)
        trial["index"] = index + 1
        trials.append(trial)
        if "session_id" in trial:
            blocked = settle_group_trial(live, trial)
            if blocked:
                break
        verdict, reason = start_verdicts([trial], DRIVES, case.get("tolerance", 0))["drive-reported"]
        if verdict != "PASS":
            blocked = reason
        elif (trial.get("finish") or {}).get("release") is not True:
            blocked = "shared start session release failed"
        elif not trial.get("settling"):
            blocked = "shared start lacks checked standstill"
        else:
            blocked = group_endpoint_problem(trial, case.get("tolerance", 0))
            if blocked:
                trial["endpoint_problem"] = blocked
            if guard:
                guard.check_completion(trial)
        if blocked:
            break
    return {"trials": trials, "summary": summarize_starts(trials), "poll_ms": case.get("poll_ms", 50),
            "continuation_blocked": blocked}


def matched_group_stop(trial):
    """Require each arm observer to name the unicast that stopped it."""
    session = trial.get("session") or {}
    members = session.get("members") or []
    terminal = trial.get("stop_terminal")
    if (session.get("phase") != "done" or not trial.get("session_id")
            or session.get("operation_id") != trial["session_id"]
            or [m.get("address") for m in members] != DRIVES
            or not stop_confirmed(terminal, DRIVES) or terminal.get("stop_policy") != trial.get("policy")
            or terminal["operation_id"] <= trial["session_id"]):
        return False
    return matched_stop_members(members, terminal)


def matched_stop_members(members, terminal):
    """Compare the arm results with a confirmed group stop, including each member ID."""
    ids = {m["address"]: m["operation_id"] for m in terminal["members"]}
    for member in members:
        operation = ids[member["address"]]
        result = member.get("result") or {}
        if (operation <= terminal["operation_id"] or member.get("stop_id") != operation
                or member.get("stop_result") != "confirmed" or result.get("known") is not True
                or result.get("outcome") != "stopped" or result.get("stop_id") != operation
                or result.get("stop_requested") is not True or result.get("stopped_after_stop") is not True):
            return False
    return True


def run_group_stop(live, case):
    trials = []
    live.interrupt_detail = {"trials": trials}
    for policy in case["policies"]:
        for index in range(case["runs"]):
            sent = {}

            def hook(live_, s, since_on, trial, policy=policy, sent=sent):
                w = _moving_witness(s, trial)
                if not sent and since_on >= case["stop_at_s"]:
                    view = live_.view()
                    bench_group.begin_stop(live_)
                    if case.get("diagnose_s"):
                        handle = live_.console.begin("group-stop", host_args=(policy,), timeout_s=max(live_.timeout, 10))
                        first = len(live_.samples)
                        began, turn = time.monotonic(), 0
                        members = case["diagnose_members"]
                        while time.monotonic() - began < case["diagnose_s"]:
                            live_.read_state(members[turn % len(members)])
                            turn += 1
                        trial["diagnostic_samples"] = live_.samples[first:]
                        sent["reply"] = live_.console.wait(handle, release=True)
                    else:
                        sent["reply"] = live_.call("group-stop", host_args=(policy,), timeout_s=max(live_.timeout, 10))
                    bench_group.end_stop(live_, sent["reply"])
                    trial["stop_terminal"] = sent["reply"]
                    trial["stop"] = {"policy": policy, "result": sent["reply"].get("result"), "at_us": view.get("now_us"),
                                     "witness_before": dict(w),
                                     "members": [{k: m.get(k) for k in ("address", "state", "outcome", "completion")}
                                                 for m in (sent["reply"].get("members") or [])]}
            value = case["steps"] if index % 2 == 0 else -case["steps"]
            trial = armed_trial(live, "absolute-by", value, case["width_ms"], group=True, hook=hook, settle=False)
            trial.update(index=index + 1, policy=policy)
            trial["moving_witness"] = (trial.get("stop") or {}).get("witness_before", {})
            trial["classification"] = stop_classification(trial, case["steps"], (trial.get("stop") or {}).get("at_us"))
            trials.append(trial)
            blocked = settle_group_trial(live, trial) if "session_id" in trial else None
            if blocked or trial.get("refused") or not trial.get("stop_terminal") or trial["finish"]["release"] is not True:
                return {"trials": trials, "continuation_blocked": blocked or "incomplete group stop trial"}
            if vars(live).get("start_guard"):
                live.start_guard.check_policy_stop(trial)
            elif (not matched_group_stop(trial) or any(
                    not bench_group.same_declaration(trial["stop_terminal"], r)
                    for r in live.snapshots["member_relations"].values())):
                live.stop_unconfirmed = True
                return {"trials": trials, "continuation_blocked": "group stop differs from the armed session"}
            if (set(trial["classification"]) != set(DRIVES)
                    or any(row["class"] != "stopped" for row in trial["classification"].values())):
                return {"trials": trials, "continuation_blocked": "unconfirmed group stop observation"}
    return {"trials": trials}


def run_interrupt(live, case):
    out = live.interrupt_detail = {"trials": [], "runs": case["runs"]}
    forms = case.get("forms") or [case["form"]]
    delays = case["at_s"] if isinstance(case["at_s"], tuple) else None
    # The passive observer may drop records. Keep its completeness separate.
    prior = live.checked("debug", host_args=()).get("mode")
    out["debug_before"] = prior
    try:
        live.checked("debug", host_args=("raw",))
        for form in forms:
            for index in range(case["runs"]):
                at_s = delays[index % len(delays)] if delays else case["at_s"]
                steps = case["steps"] if index % 2 == 0 else -case["steps"]
                out["trials"].append(interrupt_trial(live, form, steps, at_s, index + 1,
                                                     read_before=case.get("read_before", True)))
                t = out["trials"][-1]
                if t.get("continued_motion"):
                    raise probe.BenchError("motion continued after the interruption trial; prepared stop sent; case ended")
                # Cancellation preserves uncertainty about completion even with both ACKs.
                original = t.get("original") or {}
                if (t.get("refused") or original.get("execution") == "unknown"
                        or original.get("setup_execution") == "unknown" or interrupt_execution(t) == "unknown"):
                    raise probe.BenchError("original refused or execution uncertain; no further trial")
    finally:
        out["debug_after"] = restore_debug(live, prior, out)
    return out


def restore_debug(live, prior, out):
    """Restore and verify the debug mode; a failure is a recorded cleanup
    deviation, never an exception that would mask the trial result."""
    target = prior if prior in ("off", "raw", "decoded") else "off"
    mode, why = None, None
    try:
        if not getattr(live.console, "synchronized", True):
            raise probe.BenchError("console not synchronized")
        live.call("debug", host_args=(target,))
        mode = live.call("debug", host_args=()).get("mode")
        if mode != target:
            why = "mode %s after the restore, expected %s" % (mode, target)
    except Exception as caught:  # noqa: BLE001 - recorded, the trial error stays primary
        why = "restore not confirmed: %s" % caught
    if why is None and target != prior:
        why = "prior mode unknown (%r); set %s" % (prior, target)
    if why:
        out["debug_cleanup"] = "debug mode cleanup: " + why
        deviations = getattr(getattr(live, "run", None), "deviations", None)
        if isinstance(deviations, list):
            deviations.append(out["debug_cleanup"])
    return mode


def _interrupt_request(record: dict) -> bytes | None:
    """Return a complete ESS request from a passive TX copy."""
    # Compact test records omit both labels. A tagged TX must identify both.
    if ("mode" in record or "profile" in record) and (
            record.get("mode") != "raw" or record.get("profile") != "ess_rs"):
        return None
    raw = record.get("raw_hex")
    if (record.get("complete") is not True
            or type(record.get("length")) is not int or not isinstance(raw, str)
            or not re.fullmatch(r"(?:[0-9A-Fa-f]{2}){8,256}", raw)):
        return None
    frame = bytes.fromhex(raw)
    if len(frame) != record["length"] or not 1 <= frame[0] <= 247 or probe.wire_crc(frame):
        return None
    function = frame[1]
    first = int.from_bytes(frame[2:4], "big")
    count = 1 if function == 6 else int.from_bytes(frame[4:6], "big")
    if function not in (3, 6, 16) or not 1 <= count <= 16:
        return None
    if function == 16:
        if len(frame) != 9 + 2 * count or frame[6] != 2 * count:
            return None
    elif len(frame) != 8:
        return None
    if not probe.traffic_window_allowed("ess_rs", function, first, count, frame):
        return None
    return frame


def start_frames(lines: list, address: int, start_us: int, end_us: int) -> dict:
    """FC06 0x0027 writes with the start bit (start or interrupt, not stop) to
    ``address`` in raw TX traffic inside the window, as {"observed": n,
    "complete": bool}. ``observed`` is a lower bound. ``complete`` is False
    without traffic in the window, without a record on each side of it, with a
    gap in the traffic sequence from the record before the window to the one
    after (the raw observer drops records under read-state load), or with a TX
    record in the window that cannot be decoded."""
    records = []
    starts = set()
    for line in lines:
        if '"traffic"' not in line:
            continue
        try:
            item = json.loads(line[line.index("{"):], object_pairs_hook=probe.unique_object,
                              parse_constant=probe.invalid_constant)
        except ValueError:
            records.append(None)  # Keep a damaged record as a break in coverage.
            continue
        if not isinstance(item, dict) or item.get("type") != "traffic":
            continue
        seq, at, kind = item.get("sequence"), item.get("at_us"), item.get("kind")
        if (type(seq) is not int or not 0 < seq < 2**64 or type(at) is not int or not 0 <= at < 2**64
                or kind not in ("TX", "RX", "TX_END", "DIRECTION", "END")):
            records.append(None)
            continue
        if kind == "TX" and start_us <= at <= end_us:
            frame = _interrupt_request(item)
            if frame is None:
                records.append(None)
                continue
            if frame[0] == address and frame[1:4] == b"\x06\x00\x27" and frame[5] & 1:
                starts.add(seq)
        records.append((seq, at))

    inside = [i for i, item in enumerate(records) if item and start_us <= item[1] <= end_us]
    complete = bool(inside) and inside[0] > 0 and inside[-1] < len(records) - 1
    if complete:
        bounded = records[inside[0] - 1:inside[-1] + 2]
        complete = all(a and b and b[0] == a[0] + 1 and a[1] <= b[1] for a, b in zip(bounded, bounded[1:]))
    return {"observed": len(starts), "complete": complete}


def interrupt_stage(plan):
    steps = [s for s in plan["steps"] if s["drive"] == OWNER and records.stage_step(s)]
    if (not plan["admissible"] or len(steps) != 1 or
            tuple(steps[0]["write"]["kwargs"]["host_args"][5:]) != ("0", str(OWNER))):
        raise probe.BenchError("interrupt needs one admitted profile restore on drive 4")
    return steps[0]


def pin_interrupt_profile(live, plan):
    stage = interrupt_stage(plan)
    guard = vars(live).get("start_guard")
    proof = None
    if guard:
        profile = guard.reference()
    elif getattr(vars(live).get("args"), "group_relations", None):
        # A successful stage inverse revokes the previous receipt.
        if live.snapshots.get("interrupt", {}).get("pending"):
            raise probe.BenchError("interrupt restore still pending")
        proof = live.snapshots["position_relation"] = dict(evidence=bench_group.evidence(live, OWNER), checks=[])
        profile = position_evidence.qualify(live, OWNER, proof)
    else:
        profile = motion.profile_snapshot(live.console, "read", timeout_s=live.timeout)
    start_word = (live.detail["profiles"][OWNER]["words"][0] if guard else
                  proof["evidence"]["raw_word"] if proof else 30)
    words = [start_word, *map(int, stage["write"]["kwargs"]["host_args"][:5])]
    if (profile["address"] != OWNER or profile["original"] != words or profile["current"] != words
            or profile.get("restore_unsettled") or profile.get("write_execution_unknown")):
        raise probe.BenchError("interrupt profile differs from the original baseline")
    pin = {"words": words, "address": OWNER, "closure_earliest_us": profile["closure_earliest_us"]}
    if proof:
        pin["position_relation"] = proof
    live.snapshots["interrupt"] = pin
    return pin


def restore_interrupt_profile(live, plan):
    pin = live.snapshots["interrupt"]
    stage = interrupt_stage(plan)
    if pin["address"] != OWNER or pin["words"][1:] != list(map(int, stage["write"]["kwargs"]["host_args"][:5])):
        raise probe.BenchError("interrupt restoration does not match the pinned words")
    result, = records.restore(live.console, dict(plan, steps=[stage]), timeout_s=live.timeout)
    pin["restore"] = result
    if not result["restored"] or result["uncertain"]:
        raise probe.BenchError("interrupt profile restore failed or uncertain")
    pin["pending"] = False


def settle_interrupt(live, plan, trial, handles=()):
    """Stop once even on abort. Never select another drive after uncertain cleanup."""
    if not live.console.synchronized:
        raise probe.BenchError("console lost during interrupt")
    guard = vars(live).get("start_guard")
    stop = guard.stop() if guard else live.call("stop", stop_policy="fast", address=OWNER)
    trial["stop"] = stop
    if not probe.stop_observed(stop):
        raise probe.BenchError("interrupt stop not observed")
    state = probe.observe_stopped(live.console, address=OWNER, timeout_s=live.timeout, stable=True)
    trial["settle"] = {OWNER: {"stop": stop["outcome"], "stopped": True,
                               "position": stops.position(stops.sample(state))}}
    # An abort can precede either terminal. Copy both before releasing either ID.
    for name, handle in handles:
        if name not in trial:
            trial[name] = live.console.wait(handle, release=False)
    trial["release_ids"] = [handle.operation_id for _, handle in reversed(handles)]
    for operation in trial["release_ids"]:
        live.checked("release", operation_id=operation)
    if guard:
        original = trial.get("original", {})
        if (trial.get("interrupt_pending") or original.get("operation_id") != trial.get("original_id")
                or not original.get("operation_id")
                or original.get("setup_execution") != "acknowledged" or original.get("execution") != "acknowledged"
                or not original.get("staging_applied") or interrupt_execution(trial) == "unknown"):
            raise probe.BenchError("unconfirmed interrupt execution")
        pin = live.detail["profiles"][OWNER]
        target = trial.get("target", trial["steps"])
        words = [*pin["words"][1:3], FINITE_RPM, target >> 16 & 65535, target & 65535]
        terminals = [original]
        if trial.get("interrupt_accepted"):
            if not original["operation_id"] < trial["interrupt"]["operation_id"] < stop["operation_id"]:
                raise probe.BenchError("stale interrupt or stop terminal")
            terminals.append(trial["interrupt"])
        for result in terminals:
            if (result.get("address") != OWNER or result.get("target") != OWNER
                    or result.get("generation") != pin["selected_binding"]
                    or (result.get("host_serial") or {}).get("generation") != pin["serial"]
                    or result.get("staging_words") != words):
                raise probe.BenchError("different drive, binding or words during interrupt")
        pin["staged"] = [pin["words"][0], *words]
        guard.case["pending"] = None
        live.snapshots["interrupt"]["pending"] = False
    else:
        restore_interrupt_profile(live, plan)


def interrupt_trial(live, form, steps, at_s, index, read_before=True):
    """One serial move, ``position interrupt`` at ``at_s``, observation to rest
    and 2 s after; the prepared stop fast settles the possible-motion interlock.
    ``read_before`` False reads state only until the RUNNING witness and then
    waits, so only the original's observer polls before the interrupt."""
    require_headroom(live)
    records.use_drive(live.console, OWNER, timeout_s=live.timeout)
    config = live.checked("read-config", address=OWNER)["config"]["raw"]
    if (config["word_order"], config["subdivision"], config["algorithm"]) != (0, 1000, 3):
        raise probe.BenchError("interrupt requires the baseline scale and order")
    plan = live.run.scenario["restoration_plan"]
    pin = pin_interrupt_profile(live, plan)
    before = probe.observe_stopped(live.console, address=OWNER, timeout_s=live.timeout, stable=True)
    start = stops.position(stops.sample(before))
    if start is None or abs(start) + 2 * abs(steps) > 0x0fffffff:
        raise probe.BenchError("interrupt outside the measured position range")
    trial = {"index": index, "form": form, "steps": steps, "at_s": at_s, "start_position": start,
             "profile": pin}
    handles = []
    first = len(live.samples)
    pin["pending"] = True
    if vars(live).get("start_guard"):
        live.start_guard.case.update(interrupt=trial, pending="position interrupt")
    try:
        try:
            run_retrigger(live, trial, read_before, handles)
        except BaseException as error:
            if vars(live).get("start_guard"):
                live.start_guard.case["first_error"] = repr(error)
            raise
        finally:
            settle_interrupt(live, plan, trial, handles)
    except BaseException:
        trial.setdefault("samples", live.samples[first:])
        live.interrupt_detail["trials"].append(trial)
        raise
    return trial


def run_retrigger(live, trial, read_before, handles):
    form, steps, start, at_s = (trial[k] for k in ("form", "steps", "start_position", "at_s"))
    line_check(live, live.current)
    if form == "absolute":
        trial["target"] = start + steps
        handle = live.console.begin("move-absolute", move_args=(str(start + steps), "steps", "native", str(FINITE_RPM),
                                                                "configured"), address=OWNER, timeout_s=max(live.timeout, 40))
    else:
        handle = live.console.begin("move-relative", move_args=(str(steps), "steps", "native", str(FINITE_RPM), "configured"),
                                    address=OWNER, timeout_s=max(live.timeout, 40))
    if not handle.accepted:
        trial["refused"] = live.console.wait(handle)
        return trial
    handles.append(("original", handle))
    trial["original_id"] = handle.operation_id
    accepted = time.monotonic()
    first = len(live.samples)
    live.view()
    trial["read_before"] = read_before
    if not stops.wait_running(live, accepted, at_s if read_before else 0.0):
        raise probe.BenchError("no RUNNING witness for interrupt")
    if not read_before:
        time.sleep(max(0.0, at_s - (time.monotonic() - accepted)))
    last = live.samples[-1] if live.samples else None
    trial["interrupt_position"] = stops.position(last) if last else None
    trial["interrupt_sample_running"] = bool(last and stops.running(last))
    view = live.view()
    # Retain the log key. This clock sample precedes the request, even on refusal.
    trial["interrupt_tx_us"] = view.get("now_us")
    trial["interrupt_pending"] = True
    interrupt = live.console.begin("position-interrupt", host_args=(str(handle.operation_id),),
                                   timeout_s=max(live.timeout, 10))
    trial["interrupt_accepted"] = interrupt.accepted
    if interrupt.accepted:
        handles.append(("interrupt", interrupt))
        trial["interrupt_pending"] = False
    else:
        refusal = interrupt.terminal if isinstance(interrupt.terminal, dict) else {}
        trial["interrupt_refusal"] = {k: refusal.get(k) for k in ("ok", "result", "reason")}
        trial["interrupt_pending"] = not bench_group._refused_before_tx(refusal)
    sample_for(live, OWNER, abs(steps) / 1000.0 + 1.5 + POST_RELEASE_S)
    trial["window_end_us"] = live.view().get("now_us")
    trial["original"] = {k: v for k, v in live.console.wait(handle, release=False).items()
                         if k in ("ok", "state", "outcome", "status", "detail", "completion", "execution", "relation",
                                  "uncertain", "polls", "setup_execution", "staging_words", "staging_applied",
                                  "target", "address", "generation", "host_serial", "trigger_evidence", "operation_id")}
    trial["interrupt"] = {k: v for k, v in (live.console.wait(interrupt, release=False) if interrupt.accepted
                                            else trial.get("interrupt_refusal") or {}).items()
                          if k in ("ok", "result", "state", "outcome", "status", "detail", "completion", "execution",
                                   "target", "address", "generation", "host_serial", "staging_words",
                                   "relation", "uncertain", "operation_id", "trigger_evidence")}
    trial["samples"] = live.samples[first:]
    found, _ = live.edges()
    trial["edges"] = [e for e in found if e["at_us"] >= trial["interrupt_tx_us"] - 4000000]
    trial["analysis"] = interrupt_analysis(trial)
    # The prepared stop settles the possible-motion interlock of an ACK-only replacement.
    if trial["samples"] and stops.moving(trial["samples"][-1]):
        trial["continued_motion"] = True


def run_regression(live, case):
    out = {"reads": {}, "moves": [], "group": None}
    for address in DRIVES:
        r = {k: live.call(name, address=address).get("ok") for k, name in
             (("identity", "read-identity"), ("config", "read-config"), ("state", "read-state"))}
        out["reads"][address] = r
    for address in DRIVES:
        reads = reference_reads(live.console, address, live.timeout)
        s = stops.sample(reads["read-state"])
        start = stops.position(s) if s else None
        handle = live.console.begin("move-relative", move_args=(str(case["steps"]), "steps", "native", str(FINITE_RPM),
                                                                "configured"), address=address, timeout_s=max(live.timeout, 40))
        trial = {"address": address, "start": start, "accepted": handle.accepted}
        if handle.accepted:
            began = time.monotonic()
            seen = False
            while time.monotonic() - began < case["stop_at_s"] or not seen:
                x = live.read_state(address)
                seen = seen or bool(x and stops.running(x))
                if time.monotonic() - began > case["stop_at_s"] + 1.0:
                    break
            stop = live.call("stop", stop_policy="fast", address=address)
            trial["stop"] = {k: stop.get(k) for k in ("ok", "result", "outcome", "completion")}
            trial["running_seen"] = seen
            t = live.console.wait(handle, release=True)
            trial["terminal"] = {k: t.get(k) for k in ("ok", "state", "outcome", "completion", "detail")}
            end = probe.observe_stopped(live.console, address=address, timeout_s=live.timeout)
            x = stops.sample(end)
            trial["final"] = stops.position(x) if x else None
            trial["travel"] = None if trial["final"] is None or start is None else trial["final"] - start
            trial["stopped"] = probe.drive_reported_stopped(end)
        else:
            trial["refused"] = live.console.wait(handle)
        out["moves"].append(trial)
    live.checked("group-set", host_args=tuple(str(a) for a in DRIVES), timeout_s=max(live.timeout, 10))
    live.group = True
    live.checked("group-read-state", timeout_s=max(live.timeout, 10))
    handle = live.console.begin("group-move", host_args=("relative", str(case["steps"]), "steps", "native", str(FINITE_RPM),
                                                         "configured", "start", "staged", "on-failure", "stop", "fast"),
                                timeout_s=max(live.timeout, 40))
    t = live.console.wait(handle, release=True) if handle.accepted else live.console.wait(handle)
    out["group"] = {"accepted": handle.accepted, "ok": t.get("ok"), "state": t.get("state"),
                    "members": [{k: m.get(k) for k in ("address", "state", "outcome", "completion")}
                                for m in (t.get("members") or [])]}
    live.call("group-clear")
    live.group = False
    return out


def run_serial_endpoint(live, case):
    """E1: plain serial absolute moves of +/-steps on each drive; the final
    feedback after the move's own completion and 1 s at rest, against the target."""
    out = {"trials": []}
    for address in DRIVES:
        for index in range(case["runs"]):
            reads = reference_reads(live.console, address, live.timeout)
            s = stops.sample(reads["read-state"])
            start = stops.position(s) if s else None
            target = start + (case["steps"] if index % 2 == 0 else -case["steps"])
            handle = live.console.begin("move-absolute", move_args=(str(target), "steps", "native", str(FINITE_RPM),
                                                                    "configured"), address=address,
                                        timeout_s=max(live.timeout, 40))
            trial = {"address": address, "index": index + 1, "start": start, "target": target}
            if not handle.accepted:
                trial["refused"] = live.console.wait(handle)
                out["trials"].append(trial)
                continue
            t = live.console.wait(handle, release=True)
            trial["terminal"] = {k: t.get(k) for k in ("ok", "state", "outcome", "completion", "raw_motion", "polls")}
            first = live.read_state(address)
            time.sleep(1.0)
            last = live.read_state(address)
            trial["final_at_completion"] = stops.position(first) if first else None
            trial["final"] = stops.position(last) if last else None
            trial["error"] = None if trial["final"] is None else trial["final"] - target
            trial["in_position"] = bool(last and last["motion"] & IN_POSITION)
            out["trials"].append(trial)
            if last is None or stops.moving(last):
                live.call("stop", stop_policy="fast", address=address)
                raise probe.BenchError("drive %d still moving after a serial endpoint trial; stop fast sent" % address)
    errors = {}
    for t in out["trials"]:
        if t.get("error") is not None:
            key = "%d %s" % (t["address"], "+" if t["target"] > t["start"] else "-")
            errors.setdefault(key, {}).setdefault(str(t["error"]), 0)
            errors[key][str(t["error"])] += 1
    out["errors"] = errors
    return out


# ----------------------------------------------------------------- E1S (wired bench 19 E1, HW-15)

E1S_STATES = {2: "NA2-rel", OWNER: "NA-rel"}


def enable_wait_admission(live, case) -> int:
    """E1S, before any state write: the image's post-enable wait (``version``
    ``enable_wait_ms``) must not exceed the smallest requested delay; the
    ordinary 1 s image cannot place a start below 1 s."""
    reply = live.checked("version")
    wait = reply.get("enable_wait_ms")
    smallest = round(min(case["delays_s"]) * 1000)
    if type(wait) is not int:
        raise probe.BenchError("E1S: the image reports no enable_wait_ms; build the measurement image "
                               "(MOTORCONTROLRS_ENABLE_WAIT_MS)")
    if wait > smallest:
        raise probe.BenchError("E1S: the image waits %d ms after an enable, longer than the smallest requested delay "
                               "%d ms; nothing written" % (wait, smallest))
    return wait


def enable_wait_trial(live, address, variant, delay_s, steps, width_ms, wait_ms):
    """One E1S start: [release,] the fresh reads and the record install, enable,
    read state, arm a relative move once the image's wait has passed (the arm
    stages 0x0021/5 again), arm trigger at ``delay_s`` after the enable ACK on
    the host clock. The ON and the ACK are controller-timestamped; the measured
    delay is the bracket [ON - ACK latest, ON - ACK earliest]."""
    trial = {"address": address, "variant": variant, "delay_s": delay_s, "value": steps, "image_wait_ms": wait_ms}
    if variant == "released":
        reply = live.call("motor-release", address=address)
        trial["release"] = {k: reply.get(k) for k in ("ok", "outcome", "completion")}
        if not reply.get("ok"):
            raise probe.BenchError("E1S: release of drive %d failed: %s" % (address, reply.get("outcome") or reply.get("result")))
    # Before the enable: the release clears the input records, so they are installed after it.
    trial["reference"] = {k: v for k, v in selected_reference(live, address).items() if k != "state"}
    line_check(live, live.current)
    view = live.view()
    offset = view["now_us"] - time.monotonic() * 1e6  # Controller minus host clock.
    def wait_until(controller_us):
        pause = (controller_us - offset) / 1e6 - time.monotonic()
        if pause > 0:
            time.sleep(pause)
    reply = live.call("enable", address=address)
    e = reply.get("write_evidence") or {}
    trial["enable"] = {"ok": reply.get("ok"), "outcome": reply.get("outcome"), "operation_id": reply.get("operation_id"),
                       "tx_accepted": e.get("tx_accepted"), "ack_earliest_us": e.get("earliest_us"),
                       "ack_latest_us": e.get("latest_us")}
    if not reply.get("ok") or not e.get("latest_us") or not e.get("earliest_us"):
        raise probe.BenchError("E1S: enable of drive %d without a checked ACK: %s; not replayed" % (
            address, reply.get("outcome") or reply.get("result")))
    live.read_state(address)  # The enable expired the cached state.
    wait_until(e["latest_us"] + wait_ms * 1000 + 5000)
    session, armed = arm(live, "relative", steps)
    if session is None:
        trial["refused"] = "arm %s %s" % (armed.get("result"), armed.get("reason"))
        return trial
    trial["session_id"] = session
    try:
        if armed["phase"] != "armed":
            trial["refused"] = "session %s: %s" % (armed["phase"], armed.get("error"))
            return trial
        wait_until(e["latest_us"] + delay_s * 1e6)
        trigger = live.call("arm-trigger", host_args=(str(session), START_OUTPUT, str(width_ms)))
        trial["trigger"] = {k: trigger.get(k) for k in ("ok", "result", "reason", "refused_address")}
        decided = wait_phase(live, session, lambda s: s["phase"] != "triggering", 5.0)
        isolation = decided.get("isolation") or {}
        trial["isolation"] = {k: isolation.get(k) for k in ("admitted", "row", "reason")}
        on_us = (decided.get("source") or {}).get("on_us")
        if not trigger.get("ok") or not isolation.get("admitted") or not on_us:
            trial["refused"] = "trigger %s %s (%s %s)" % (trigger.get("result"), trigger.get("reason"),
                                                          isolation.get("row"), isolation.get("reason"))
            return trial
        trial["on_us"] = on_us
        trial["after_ack_us"] = [on_us - e["latest_us"], on_us - e["earliest_us"]]
        final = wait_phase(live, session, lambda s: s["phase"] == "done", width_ms / 1000.0 + 10.0)
        live.view()
        found, _ = live.edges()
        analysis = start_trial(final, [x for x in found if x["at_us"] >= on_us - 2000000])
        member = analysis["members"].get(address) or {}
        trial["outcome"] = member.get("outcome")
        trial["position_change"] = member.get("position_change")
        trial["d_us"] = analysis.get("d_us")
        trial["class"] = {"attributed": "moved", "no_start": "ignored"}.get(member.get("outcome"), "other")
    finally:
        trial["finish"] = finish_session(live, session)
        moving, reads = settle_stopped(live, [address])
        if moving:
            trial["continued_motion"] = moving
        if trial.get("class") == "ignored":
            # An ignored start left the drive in status 0 until a stop (HW-15, 3 November 2026).
            trial["reconcile"] = live.call("stop", stop_policy="fast", address=address).get("outcome")
        trial["after"] = {a: (stops.position(s) if s else None) for a, s in reads.items()}
    return trial


def run_enable_wait(live, case):
    """E1S: per drive, variant and delay, ``runs`` starts; the relative sign
    alternates on the drive's net reported change so the shaft stays near its start."""
    wait = live.record["enable_wait_ms"]
    trials = []
    for address in case["drives"]:
        if live.current != E1S_STATES[address]:
            enter_state(live, E1S_STATES[address])
        net = 0
        for variant in case["variants"]:
            for delay in case["delays_s"]:
                for index in range(case["runs"]):
                    value = case["steps"] if net <= 0 else -case["steps"]
                    trial = enable_wait_trial(live, address, variant, delay, value, case["width_ms"], wait)
                    trial["index"] = len(trials) + 1
                    trials.append(trial)
                    if type(trial.get("position_change")) is int:
                        net += trial["position_change"]
                    if trial.get("continued_motion"):
                        raise probe.BenchError("motion continued after an E1S start; prepared stop sent; case ended")
    return {"trials": trials, "image_wait_ms": wait, "table": enable_wait_table(trials)}


def enable_wait_table(trials: list) -> dict:
    """Per drive and variant: each trial's requested and measured delay after the
    enable ACK and its class; the threshold bracket (latest ignored, earliest
    moved] in ms. An ignored start bounds it from below by its lower delay, a
    moved one from above by its upper delay; ``ordered`` is False when they overlap."""
    out = {}
    for t in trials:
        row = out.setdefault("%s %s" % (t["address"], t["variant"]),
                             {"trials": [], "latest_ignored_ms": None, "earliest_moved_ms": None, "other": 0})
        bracket = t.get("after_ack_us")
        cls = t.get("class") if bracket and not t.get("refused") else "other"
        row["trials"].append({"requested_s": t["delay_s"], "after_ack_ms": bracket and [round(b / 1000.0, 1) for b in bracket],
                              "class": cls, "outcome": t.get("outcome"), "refused": t.get("refused")})
        if cls == "ignored":
            row["latest_ignored_ms"] = max(x for x in (row["latest_ignored_ms"], bracket[0] / 1000.0) if x is not None)
        elif cls == "moved":
            row["earliest_moved_ms"] = min(x for x in (row["earliest_moved_ms"], bracket[1] / 1000.0) if x is not None)
        else:
            row["other"] += 1
    for row in out.values():
        low, high = row["latest_ignored_ms"], row["earliest_moved_ms"]
        row["ordered"] = low is None or high is None or low < high
    return out


def enable_wait_verdicts(detail, levels, stopped_early):
    """Report-only: every trial needs its ON and ACK times (controller-timestamped)
    and an attributed or no-start session result (drive-reported). A second start,
    unattributed motion, a drive fault or continued motion fails; overlapping
    ignored and moved delays on one drive leave the bracket indeterminate."""
    trials = detail.get("trials") or []
    if not trials:
        return {lv: ("NOT RUN", stopped_early or "no trial") for lv in levels}
    fails = ["trial %s drive %s: %s" % (t.get("index"), t["address"], t.get("outcome") or "continued motion")
             for t in trials if t.get("continued_motion") or t.get("outcome") in
             ("second_start", "unattributed_motion", "drive_fault")]
    if fails:
        return {lv: ("FAIL", "; ".join(fails)) for lv in levels}
    timing = ["trial %s: %s" % (t.get("index"), t.get("refused") or "no ON or ACK time")
              for t in trials if t.get("refused") or not t.get("after_ack_us")]
    drive = ["trial %s drive %s: %s" % (t.get("index"), t["address"], t.get("outcome"))
             for t in trials if not t.get("refused") and t.get("class") not in ("moved", "ignored")]
    table = detail.get("table") or enable_wait_table(trials)
    drive += ["drive/variant %s: ignored up to %.1f ms, moved from %.1f ms" % (k, r["latest_ignored_ms"], r["earliest_moved_ms"])
              for k, r in table.items() if not r["ordered"]]
    brackets = "; ".join("%s (%s, %s] ms" % (k, r["latest_ignored_ms"], r["earliest_moved_ms"]) for k, r in sorted(table.items()))
    out = {"controller-timestamped": ("indeterminate", "; ".join(timing)) if timing else ("PASS", "recorded: " + brackets),
           "drive-reported": ("indeterminate", "; ".join(timing + drive)) if timing or drive else
           ("PASS", "recorded (report only): " + brackets)}
    if stopped_early:
        out = {lv: (v if v != "PASS" else "indeterminate", r if v != "PASS" else stopped_early) for lv, (v, r) in out.items()}
    return {lv: out[lv] for lv in levels}


RUNNERS = {"restore-only": lambda live, case: {"note": "no motion; the run's restoration restores the profile words"},
           "regression": run_regression, "serial-endpoint": run_serial_endpoint, "start": run_start, "width": run_width, "held": run_held, "serial-stop": run_serial_stop,
           "input-stop": run_input_stop, "held-stop": run_held_stop, "disarm": run_disarm, "armed-stop": run_armed_stop, "armed-stop-race": run_armed_stop,
           "disarm-inhibit": run_disarm_inhibit, "fixed-length": run_fixed_length, "group-start": run_group_start,
           "group-stop": run_group_stop, "group-input-stop": lambda live, case: run_input_stop(live, case, group=True),
           "interrupt": run_interrupt, "enable-wait": run_enable_wait}


def run_case(live, cid, *, group_start_tolerance=0):
    live.interrupt_detail = {}
    case = dict(CASES[cid])
    if case["kind"] == "group-start":
        case["tolerance"] = group_start_tolerance
    if getattr(live.args, "repetitions", None):
        case["runs"] = live.args.repetitions  # A pilot or a shortened rerun; recorded in the scenario bounds.
    if case["kind"] == "enable-wait":
        live.record["enable_wait_ms"] = enable_wait_admission(live, case)  # Before any state write.
    if live.current != case_states(case)[0]:
        enter_state(live, case_states(case)[0])
    detail = RUNNERS[case["kind"]](live, case)
    detail["runs"] = case.get("runs")
    # Row cleanup: no session left, bench outputs off, every drive read stopped.
    off = records.outputs_off(live.console, timeout_s=live.timeout)
    stopped = {}
    for address in DRIVES:
        s = live.read_state(address)
        stopped[address] = bool(s) and not stops.moving(s) and not s["alarm"]
    detail["cleanup"] = {"outputs_off": off["outputs_off"], "stopped": stopped}
    if case["kind"] in ("group-start", "group-stop") and not (off["outputs_off"] and all(stopped.values())):
        detail["continuation_blocked"] = detail.get("continuation_blocked") or "shared start cleanup unconfirmed"
    return detail


# --------------------------------------------------------------------------
# Verdicts

def interrupt_execution(trial: dict) -> str:
    """refused, transmitted, not_transmitted or unknown, from the retained
    replacement result (execution and trigger evidence), never from admission."""
    if trial.get("refused") or not trial.get("interrupt_accepted"):
        return "refused"
    r = trial.get("interrupt") or {}
    e = r.get("trigger_evidence") or {}
    if (r.get("execution") == "acknowledged" and r.get("outcome") == "acknowledged"
            and e.get("tx_accepted") == 8 and e.get("tx_complete") is True and e.get("qualified") is True
            and e.get("response_confirmed") is True and e.get("execution_unknown") is False):
        return "transmitted"
    if r.get("execution") == "not_transmitted" and e.get("tx_accepted") == 0:
        return "not_transmitted"
    return "unknown"


def interrupt_class(trial: dict) -> str:
    """Drive-reported physical interpretation. refused / refused_terminal: no
    RUNNING and no position change after the marker over a covered window;
    retrigger: a relative endpoint between start + steps and start + 2 x steps
    (the original was interrupted before its end); open_race: an endpoint
    within RACE_MARGIN of start + 2 x steps (consistent with a start after the
    end; the state at TX is unresolved); unsent: admitted, not transmitted, the
    original's endpoint only; fail on a contradiction; indeterminate otherwise."""
    a = trial.get("analysis") or {}
    execution = interrupt_execution(trial)
    if execution == "refused":
        result = (trial.get("interrupt_refusal") or {}).get("result")
        if trial.get("refused") or result not in ("original_stopped", "already_terminal"):
            return "fail"
        if a.get("running_after_tx") or a.get("moved_after_tx"):
            return "fail"
        if a.get("running_after_tx") is not False or a.get("moved_after_tx") is not False:
            return "indeterminate"
        return "refused" if result == "original_stopped" else "refused_terminal"
    if execution == "unknown" or trial.get("form") != "relative" or not a.get("stationary_endpoint"):
        return "indeterminate"
    d, steps = a.get("minus_start"), trial.get("steps")
    if d is None or not steps or d * steps <= 0:
        return "indeterminate"
    d, n = abs(d), abs(steps)
    if execution == "not_transmitted":
        return "unsent" if abs(d - n) <= RACE_MARGIN else ("fail" if abs(d - 2 * n) <= RACE_MARGIN else "indeterminate")
    if abs(d - 2 * n) <= RACE_MARGIN:
        return "open_race"
    return "retrigger" if n + RACE_MARGIN < d < 2 * n - RACE_MARGIN else "indeterminate"


def sent_class(trial: dict) -> str:
    """ok, fail or indeterminate for the start frames on the wire: 0 expected
    for a refused or untransmitted interrupt, 1 for a transmitted one. Any
    observed start beyond that fails even in a lossy window; an exact count
    needs complete traffic."""
    expected = {"refused": 0, "not_transmitted": 0, "transmitted": 1}.get(interrupt_execution(trial))
    frames = trial.get("start_frames")
    observed = frames.get("observed") if isinstance(frames, dict) else None
    if expected is None or type(observed) is not int or observed < 0:
        return "indeterminate"
    complete = frames.get("complete") is True
    if observed > expected or (complete and observed != expected):
        return "fail"
    return "ok" if complete else "indeterminate"


def interrupt_expectation(case, detail, trials, levels, stopped_early):
    """Per-level verdicts for an interrupt case with an expectation.
    refuse_after_end: retriggers, open races, refusals and untransmitted
    replacements are allowed; an admission after a fresh RUNNING-clear sample
    (the image K failure) fails; PASS needs at least one qualifying
    original_stopped refusal (newest read RUNNING clear, no motion after),
    otherwise indeterminate (no retry is demanded). open_race: retriggers and
    open races allowed. retrigger: every trial must retrigger. Every case needs
    its planned trial count and no stopped-early error."""
    expect = case["expect"]
    planned = detail.get("runs", case["runs"]) * len(case.get("forms") or [case.get("form")])
    allowed = {"retrigger"}
    if expect != "retrigger":
        allowed.add("open_race")
    if expect in ("refuse_after_end", "observe"):
        allowed.update(("refused", "refused_terminal", "unsent"))
    rows, qualifying, residual = [], [], False
    for t in trials:
        a = t.get("analysis") or {}
        newest = a.get("newest_before") or {}
        fresh_clear = (t.get("read_before", True) and newest.get("running") is False and
                       0 <= newest.get("age_at_marker_us", STALE_US + 1) <= STALE_US)
        execution, physical, sent = interrupt_execution(t), interrupt_class(t), sent_class(t)
        admission = "fail" if (expect == "refuse_after_end" and execution != "refused" and fresh_clear) else "ok"
        if physical == "refused" and fresh_clear and (t.get("interrupt_refusal") or {}).get("result") == "original_stopped":
            qualifying.append(t.get("index"))
            residual = residual or bool(newest.get("speed"))
        drive = "fail" if admission == "fail" or physical == "fail" else (
            "ok" if physical in allowed else ("fail" if expect == "retrigger" and physical != "indeterminate" else
                                             "indeterminate"))
        rows.append((t.get("index"), t.get("at_s"), execution, physical, sent, drive))
    text = "; ".join("%s@%ss %s/%s sent:%s" % r[:5] for r in rows)
    notes = []
    if len(trials) != planned:
        notes.append("%d of %d trials" % (len(trials), planned))
    if stopped_early:
        notes.append(stopped_early)
    if expect == "refuse_after_end":
        notes.append("qualifying refusals %s%s" % (qualifying or "none",
                                                    " (residual-speed shape exercised)" if residual else ""))

    def verdict(kind):
        values = [r[4] if kind == "sent" else r[5] for r in rows]
        if any(v == "fail" for v in values):
            return "FAIL"
        if len(trials) != planned or stopped_early or any(v != "ok" for v in values):
            return "indeterminate"
        if kind == "drive" and expect == "refuse_after_end" and not qualifying:
            return "indeterminate"
        return "PASS"
    reason = text + ("; " + "; ".join(notes) if notes else "")
    return {level: (verdict("sent" if level == "sent" else "drive"), reason) for level in levels}


def poll_spacing(summary: dict, poll_ms: int) -> str:
    """B1p: the session's achieved sample spacing per member (median of the
    per-trial medians, and the largest per-trial maximum) and the late and
    lost sample counts, against the requested ``poll_ms``. Reported, not judged."""
    parts = []
    for address, m in sorted((summary.get("members") or {}).items()):
        median = ((m.get("spacing_ms") or {}).get("median") or {}).get("median")
        largest = ((m.get("spacing_ms") or {}).get("max") or {}).get("max")
        parts.append("drive %s %s/%s ms, late %s, lost %s" % (address, median, largest, m.get("late_samples"),
                                                              m.get("lost_samples")))
    return "poll-ms %d, achieved spacing median/max per member: %s" % (poll_ms, "; ".join(parts) or "none")


def fixed_length_verdict(trials: list, steps: int) -> dict:
    """A11/A11e drive-reported: PASS when every trial rested before the timed
    stop with the staged length inside its bracket; FAIL on continued motion or
    a bracket that excludes it; indeterminate when a pulse is missing or the
    timed stop came first (the length is then not measured)."""
    fails, open_, brackets = [], [], []
    for t in trials:
        n = t.get("index")
        if t.get("continued_motion"):
            fails.append("trial %s: motion continued; prepared stop sent" % n)
        if t.get("refused") or t.get("interlock_refused"):
            open_.append("trial %s: %s" % (n, t.get("interlock_refused") or "velocity refused"))
            continue
        length = t.get("length") or {}
        if not length.get("rest_before_stop"):
            open_.append("trial %s: %s" % (n, length.get("missing") or "no length analysis"))
        elif not length.get("consistent"):
            fails.append("trial %s: travel from the edge %s excludes the staged %+d" % (n, length["length_bracket"], steps))
        else:
            brackets.append(length["length_bracket"])
    if fails:
        return {"drive-reported": ("FAIL", "; ".join(fails + open_))}
    if open_:
        return {"drive-reported": ("indeterminate", "length not measured: %s; after-edge travel %s" % (
            "; ".join(open_), [t.get("after_edge") for t in trials]))}
    return {"drive-reported": ("PASS", "rested before the timed stop; travel from the edge within %s for the staged %+d"
                               % (brackets, steps))}


def case_verdicts(cid, detail, error, tolerance=0):
    """(level -> verdict, reason) per the prompt 09 case table; ``tolerance``
    (increments) applies to the A1/A2/B1 endpoint only."""
    case = CASES[cid]
    levels = case["levels"]
    stopped_early = "stopped early: %s" % error if error else None
    def all_levels(verdict, reason):
        return {level: (verdict, reason) for level in levels}
    trials = detail.get("trials", [])
    kind = case["kind"]
    if kind in ("start", "group-start"):
        out = start_verdicts(trials, DRIVES if kind == "group-start" else [OWNER], tolerance)
        runs = detail.get("runs", case["runs"])
        if len(trials) < runs or error or detail.get("continuation_blocked"):
            reason = stopped_early or detail.get("continuation_blocked") or "stopped early"
            out = {lv: (v if v != "PASS" else "indeterminate", r or "%d of %d trials; %s" % (len(trials), runs, reason))
                   for lv, (v, r) in out.items()}
        if case.get("poll_ms"):  # B1p: the achieved sample spacing per member beside the verdict.
            spacing = poll_spacing(detail.get("summary") or {}, case["poll_ms"])
            out = {lv: (v, "; ".join(x for x in (r, spacing) if x)) for lv, (v, r) in out.items()}
        return {lv: out[lv] for lv in levels}
    if kind == "width":
        table = detail.get("table") or {}
        if not trials:
            return all_levels("NOT RUN", stopped_early or "no trial")
        unclear = [t for t in trials if t.get("interlock_refused") or (t.get("count") or {}).get("starts") is None]
        if unclear:
            return all_levels("indeterminate", "%d trials without a start count" % len(unclear))
        multiple = [t for t in trials if (t.get("count") or {}).get("starts", 0) > 1]
        if multiple:
            return all_levels("PASS", "recorded; %d pulses gave more than one start" % len(multiple))
        per_width = ", ".join("%s ms %d/%d" % (w, row["single"], row["trials"]) for w, row in (table.get("widths") or {}).items())
        return all_levels("PASS", "recorded; single starts per width: %s; shortest width with every pulse a single start "
                                  "from it up: %s ms" % (per_width, table.get("reliable_floor_ms")))
    if kind == "held":
        if not trials or not trials[0].get("analysis"):
            return all_levels("NOT RUN" if not trials else "indeterminate", stopped_early or "no session result")
        held = trials[0]["held"]
        out = all_levels("PASS", "recorded (report-only): %s" % held)
        if held.get("further") == "not_excluded" and "drive-reported" in out:
            # Prompt 09 A5: a second start at a reached target shows only as RUNNING or a Y0 edge.
            out["drive-reported"] = ("indeterminate", "a repeated start at the reached endpoint is not excluded by "
                                     "position; no RUNNING sample or Y0 running edge showed one: %s" % held)
        return out
    if kind in ("serial-stop", "input-stop", "group-stop", "group-input-stop", "held-stop"):
        if not trials:
            return all_levels("NOT RUN", stopped_early or "no trial")
        fails, open_ = [], []
        if detail.get("continuation_blocked"):
            open_.append(detail["continuation_blocked"])
        for t in trials:
            if t.get("refused"):
                open_.append("trial %s refused: %s" % (t.get("index"), t["refused"]))
                continue
            if t.get("continued_motion"):
                fails.append("trial %s continued" % t.get("index"))
            if kind == "group-stop":
                open_.extend(bench_group.stop_terminal_problems(t.get("stop_terminal")))
                if set(t.get("classification") or {}) != set(DRIVES):
                    open_.append("incomplete group stop classification")
            for address, c in (t.get("classification") or {}).items():
                if c["class"] == "fail":
                    fails.append("trial %s drive %s: %s" % (t.get("index"), address, c["missing"]))
                elif c["class"] != "stopped":
                    open_.append("trial %s drive %s: %s" % (t.get("index"), address, c["missing"]))
            if kind == "held-stop":
                o = (t.get("stop") or {}).get("output_after") or {}
                if o.get("off_reason") != "motor_stop" or o.get("active"):
                    fails.append("trial %s: output after the stop %s" % (t.get("index"), o))
            if kind in ("input-stop", "group-input-stop") and not (t.get("stop_pulse") or {}).get("on_us"):
                open_.append("trial %s: no X3 pulse (%s)" % (t.get("index"), t.get("stop_pulse")))
        if fails:
            return all_levels("FAIL", "; ".join(fails))
        if open_:
            return all_levels("indeterminate", "; ".join(open_))
        return all_levels("PASS", stopped_early)
    if kind == "disarm":
        a, b = detail.get("before_trigger") or {}, detail.get("while_moving") or {}
        sent_ok = a.get("trigger", {}).get("ok") is False and a.get("ons_before") == a.get("ons_after") and \
            not a.get("bus_traffic") and a.get("position_after") == a.get("position_before")
        drive_ok = bool(b.get("reached_target")) and bool((b.get("disarm") or {}).get("reply"))
        return {"sent": ("PASS" if sent_ok else "FAIL", None if sent_ok else "refusal %s" % a),
                "drive-reported": ("PASS" if drive_ok else "FAIL" if b else "NOT RUN",
                                   None if drive_ok else "disarm while moving: %s, final %s, target %s" % (
                                       b.get("disarm"), b.get("final"), b.get("target")))}
    if kind in ("armed-stop", "armed-stop-race"):
        return armed_stop_verdicts(detail)
    if kind == "disarm-inhibit":
        first, second = detail.get("first_pulse") or {}, detail.get("second_pulse") or {}
        ok = bool(first.get("reached")) and bool(second.get("stayed"))
        return all_levels("PASS" if ok else "FAIL" if second else "NOT RUN",
                          None if ok else "first %s, second %s" % (first.get("final"), second.get("final")))
    if kind == "fixed-length":
        if not trials:
            return all_levels("NOT RUN", stopped_early or "no trial")
        return fixed_length_verdict(trials, case["steps"])
    if kind == "restore-only":
        return all_levels("PASS" if not error else "FAIL", "restoration result in the run record" if not error else stopped_early)
    if kind == "regression":
        moves, group = detail.get("moves") or [], detail.get("group") or {}
        reads_ok = all(all(v for v in r.values()) for r in (detail.get("reads") or {}).values()) and detail.get("reads")
        moves_ok = len(moves) == len(DRIVES) and all(m.get("accepted") and m.get("stopped") and m.get("running_seen")
                                                     for m in moves)
        group_ok = bool(group.get("ok"))
        ok = bool(reads_ok and moves_ok and group_ok)
        return all_levels("PASS" if ok else "FAIL" if moves or group else "NOT RUN",
                          None if ok else "reads %s, moves %s, group %s" % (bool(reads_ok), moves, group))
    if kind == "enable-wait":
        return enable_wait_verdicts(detail, levels, stopped_early)
    if kind == "serial-endpoint":
        if not trials:
            return all_levels("NOT RUN", stopped_early or "no trial")
        refused = [t for t in trials if t.get("refused") or not (t.get("terminal") or {}).get("ok")]
        if refused:
            return all_levels("indeterminate", "%d moves refused or failed" % len(refused))
        return all_levels("PASS", "recorded (diagnostic): final - target per drive and direction %s" % detail.get("errors"))
    if kind == "interrupt":
        if not trials:
            return all_levels("NOT RUN", stopped_early or "no trial")
        if case.get("expect"):
            return interrupt_expectation(case, detail, trials, levels, stopped_early)
        if case.get("form") == "relative":
            expectation = "observe" if "sent" in levels else "retrigger"
            return interrupt_expectation(dict(case, expect=expectation), detail, trials, levels, stopped_early)
        forms = case.get("forms") or [case["form"]]
        runs = detail.get("runs", case["runs"])
        complete = not stopped_early and [t.get("form") for t in trials] == [f for f in forms for _ in range(runs)]
        drive = "PASS" if complete else "indeterminate"
        edges = complete
        for t in trials:
            analysis = t.get("analysis") or {}
            transmitted = interrupt_execution(t) == "transmitted"
            # Drive 4 Y0 is inverted on aux1. An active edge is not arrival.
            edges = edges and transmitted and any(e.get("active") is False
                                                 for e in analysis.get("edges_after_interrupt", []))
            if not transmitted or not analysis.get("stationary_endpoint"):
                verdict = "indeterminate"
            elif t.get("form") == "absolute":
                verdict = "PASS" if analysis.get("ends_at_target") else (
                    "FAIL" if analysis.get("final") is not None else "indeterminate")
            else:
                verdict = {"fail": "FAIL", "retrigger": "PASS"}.get(interrupt_class(t), "indeterminate")
            if drive == "PASS" or verdict == "FAIL":
                drive = verdict
        out = {"drive-reported": (drive, "relative restart displacement or exact absolute endpoint")}
        if "controller-timestamped" in levels:
            out["controller-timestamped"] = ("PASS" if edges else "indeterminate", "aux1 arrival after each marker")
        return out
    return all_levels("NOT RUN", "unknown case kind")
