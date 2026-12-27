#!/usr/bin/env python3
"""Wired bench 20: a K1 wired segment or smoke check on drives 1, 2 and 4.

One run folder (``build/bench/<date>_wb20_<slug>/``), one console session
(``bench_probe.Console``) and the existing case runners, so the shared-line
checks, the arm-trigger isolation and the restorations are the qualified ones:

- input starts through prompt 08's route (``bench_input_starts.run_case``,
  one trial per case): A2 relative and A1 absolute starts on drive 4 with the
  Y0 = 2 / ``aux1`` bracket, B1 the group start with per-member results, B2
  group stops of an armed group, A7 the X3 stop input (function 5,
  ``mosfet2``) of an input-started move, I1 the serial stored-profile interrupt;
- group moves (``bench_multi.submit``) include staged and sequential plans and
  normal or fast stops during a long absolute plan. Only a verified first
  trial permits the return plan.
- the PT trigger with its PIN selector (``bench_pt.run_regression``, prompt 13
  G1) sets records 1-8 to the drive's table and 9-16 to sentinel values.
  The layout uses X0 = 12 and X1-X3 = PIN0-PIN2. PIN0 (``relay2``) selects
  record 2 for the trigger. A short PIN hold must refuse a second trigger.
  The case restores the layout, targets and speeds of all sixteen records,
  and position mode on the same drive. The relay
  rate (one ON per 2 s) and budget apply; each case's ``relay2`` operations are
  counted from ``bench`` views;
- velocity inside prompt 14's envelope (``bench_velocity.velocity_run`` with
  the qualified 100/100 ms cell at subdivision 1000, 120-600 rpm, 2 s) on
  drives 2 and 4. Each case restores its velocity snapshot on the same drive.

Before the soak the plan check (``bench_stress.plan_check``) validates every
edge's role against the planned assignments of all three drives. After every
case: group clear, the baseline I/O state through the ordinary setters with
readback (``enter_state BASE``), a per-field diff of the I/O words of 1, 2
and 4 against the 01 baseline and fresh stopped, alarm-free reads. Serial
group plans pin and restore each drive's profile in the same case. Other
profile-changing cases still require same-drive proof before selection.
Check every member before setup. A profile inverse can revoke readiness.
Require independent evidence for every affected member, installed on the
declaration used for the move or arm. The temporary preflight never installs.
Failed cases end the soak and retain the selection. Only
members without a prior stop transmission receive an addressed fallback.
Relay operations are counted from ``bench`` views; only the PT case
switches a relay. NOT RUN for K1, not in the soak driver: the limit-switch
pulse (prompt 11) and prompt 07's own stop-input procedure (A7 is the stop
input). K2 uses the standard and extended mixes in bench_stress.py.
Exit 0 requires a completed segment or case count and a passing run check.
Headroom and relay cutoffs leave an incomplete run. A segment never certifies
a campaign or proves restoration before a drive change.
"""
import argparse
import gc
import json
import math
import random
import sys
import threading
import time
from pathlib import Path

import bench_group
import bench_input_starts as starts
import bench_multi as multi
import bench_probe as probe
import bench_pt as pt
import bench_records as records
import bench_stop_inputs as stops
import bench_stress as stress
import bench_switch
import bench_velocity as velocity
from bench_scenarios import _Run, _finish, _stop_restore
from bench_session import run_recorded

DRIVES = tuple(records.FIXTURE["input_drives"])
VELOCITY_DRIVES = (2, 4)
VELOCITY_RPM = (120, 300, 600)     # Inside 14's C1 cells: ramps 100 ms, subdivision 1000, 2 s.
VELOCITY_MS = 2000
RELATIVE = {1: 1000, 2: -800, 4: 500}
PT_DRIVES = tuple(sorted(pt.TABLES))      # The soak uses prompt 13's non-negative tables.
PT_RECORD = pt.CASES["G1"]["record"]      # Record 2: PIN0 on, the others off.
PT_RELAY = pt.PIN_OUTPUTS[0]              # relay2 on X1.
PT_RELAY_OPS_MAX = 3                      # relay2 ONs one regression may make (two selections, one renewal).
SHORT_HOLD = "a PIN output's hold ends before the trigger pulse and its margin"
TOLERANCE = 2                      # Endpoint increments; drive 4's recorded feedback offset is 1-2.
# Armed-start endpoints (A1/A2/B1) in the soak: the documented steady feedback
# offset of 1-2 increments (wired bench 09 E1; the +-2 rule of bench_multi
# (19) and bench_pt (13)). Wired bench 20 measured drive 1 at +1 in four B1
# starts (K1 segment 1 and three reruns), unchanged over 2 s of back-to-back
# reads after the session ended: a steady offset, not settling.
START_TOLERANCE = 2
EVIDENCE_RECORDS_PER_MIB = 4096   # Measured 27,659 records in 17.7 MB (b2 smoke): about 1,600 per MiB.
SNAPSHOTS = {"snapshots": {"velocity": True}}  # Velocity words: velocity restore of the case's own snapshot.
# name: (family, weight, runner argument). Starts name their prompt 09 case.
CASES = {
    "start_relative": ("starts", 12, "A2"), "start_absolute": ("starts", 8, "A1"),
    "start_group": ("starts", 10, "B1"), "group_stop_armed": ("starts", 4, "B2"),
    "stop_input": ("starts", 6, "A7"), "interrupt": ("starts", 6, "I1"),
    "group_relative_staged": ("group", 6, ("relative", "staged", None)),
    "group_relative_sequential": ("group", 6, ("relative", "sequential", None)),
    "group_absolute_staged": ("group", 6, ("absolute", "staged", None)),
    "group_absolute_sequential": ("group", 6, ("absolute", "sequential", None)),
    "group_stop_normal": ("group", 3, ("absolute", "staged", "normal")),
    "group_stop_fast": ("group", 3, ("absolute", "staged", "fast")),
    "velocity": ("velocity", 10, None),
    "pt_trigger": ("pt", 6, None),
}

# Cases that move or arm the group 1, 2, 4: they need each member's start-speed relation.
GROUP_CASES = frozenset(n for n, (family, _weight, argument) in CASES.items()
                        if family == "group" or argument in ("B1", "B2"))


def revoked_relation(console, names, timeout):
    """Members whose start-speed relation is revoked (or not reported), read before any write.

    An earlier profile inverse can revoke it. This temporary declaration
    reads the requirement only. It cannot provide a subsequent qualification.
    Returns [] when no selected case uses the group."""
    if not GROUP_CASES.intersection(names):
        return []
    joined = console.command("group-set", host_args=tuple(str(a) for a in DRIVES), timeout_s=max(timeout, 10))
    try:
        if not joined.get("ok"):
            raise probe.BenchError("relation check: group set refused: %s %s" % (joined.get("result"),
                                                                                joined.get("reason")))
        show = console.command("group-show", timeout_s=timeout)
        members = show.get("members") or []
        if (show.get("ok") is not True or [m.get("address") for m in members] != list(DRIVES)
                or any(type(show.get(k)) is not int or show[k] <= 0 or show[k] != joined.get(k)
                       for k in ("declaration", "binding_generation"))):
            raise probe.BenchError("relation check: changed or incomplete group declaration")
    finally:
        if not console.command("group-clear", timeout_s=timeout).get("ok"):
            raise probe.BenchError("relation check: group clear failed")
    seen = {m.get("address"): m.get("start_speed_relation_required") for m in members}
    return [a for a in DRIVES if seen.get(a) is not False]


def group_preflight(console, names, timeout, args):
    """Keep the original refusal before setup, including after a prior inverse."""
    if not GROUP_CASES.intersection(names):
        return
    required = revoked_relation(console, names, timeout)
    if args.cases != 1:
        # A previous case can have staged a different target on any member.
        required = DRIVES
    missing = [a for a in required if a not in (args.group_relations or {})]
    if missing:
        raise probe.BenchError("start_speed_relation: supply independent --group-relations for drives %s "
                               "or exclude the group cases before setup" % missing)
    if ("group_stop_armed" in names or any(CASES[n][0] == "starts" and n != "start_group" for n in names)
            or "start_group" in names and any(CASES[n][0] == "group" for n in names)):
        raise probe.BenchError("mixed position layouts or unverified per-case stop and inverse, "
                               "run a single qualified group layout")


# --------------------------------------------------------------------------
# Pure parts (unit-tested)

def assignments(state_name):
    """Planned input functions of drives 1, 2 and 4 in a prompt 09 named state:
    X0/X3 from the state, X1/X2 as the 01 baseline (positive, negative limit)."""
    state = starts.STATES[state_name]
    return {a: {"x0": state["x0"][a], "x1": 2, "x2": 3, "x3": state["x3"][a]} for a in DRIVES}


def pt_assignments(address):
    """Prompt 13's layout on ``address``; the other drives keep the 01 baseline words."""
    planned = assignments("BASE")
    planned[address] = dict(pt.LAYOUT)
    return planned


def plan_steps(names):
    """``bench_stress.plan_check`` steps: each edge of each case with its role."""
    steps = []
    for name in names:
        family, _, argument = CASES[name]
        if family == "pt":
            for address in PT_DRIVES:  # The case picks one of them.
                planned = pt_assignments(address)
                steps.append(dict(case=name, role="selector", route="bench_on", output=PT_RELAY, members=[address],
                                  function=pt.LAYOUT["x1"], assignments=planned))
                steps.append(dict(case=name, role="attributed_start", route="arm_trigger", output=pt.TRIGGER_OUTPUT,
                                  members=[address], function=pt.LAYOUT["x0"], assignments=planned))
            continue
        if family != "starts":
            steps.append(dict(case=name, role="serial"))
            continue
        case = starts.CASES[argument]
        state = starts.STATES[starts.case_states(case)[0]]
        planned = assignments(starts.case_states(case)[0])
        if case["kind"] == "interrupt":
            steps.append(dict(case=name, role="serial"))
            continue
        steps.append(dict(case=name, role="attributed_start", route="arm_trigger", output=starts.START_OUTPUT,
                          members=list(state["members"]), function=7, assignments=planned))
        if case["kind"] in ("input-stop", "group-input-stop"):
            steps.append(dict(case=name, role="stop", route="bench_on", output=starts.STOP_OUTPUT,
                              members=[a for a in DRIVES if planned[a]["x3"] == 5], assignments=planned))
    return steps


def start_problems(name, cid, detail, error=None):
    """Every non-PASS level of the prompt 09 verdicts of one start case, endpoints within START_TOLERANCE."""
    verdicts = starts.case_verdicts(cid, detail, error, START_TOLERANCE)
    return ["%s %s %s: %s" % (name, level, verdict, reason) for level, (verdict, reason) in verdicts.items()
            if verdict != "PASS"]


def group_problems(name, trials, tolerance=TOLERANCE):
    """A refused or failed plan, an endpoint off target, or uncertain stop evidence."""
    out = []
    for t in trials:
        if t.get("stopped_by_case"):
            out.extend("%s %s: stop %s" % (name, t["label"], problem)
                       for problem in multi.stopped_plan_problems(t))
        elif not t.get("ok"):
            out.append("%s %s: plan %s %s" % (name, t["label"], t.get("state"), t.get("error")))
        bad = {a: e for a, e in (t.get("errors") or {}).items() if abs(e) > tolerance}
        if bad:
            out.append("%s %s: endpoint errors %s" % (name, t["label"], bad))
    return out


def velocity_problems(name, detail):
    run = detail.get("run") or {}
    out = []
    if run.get("refused"):
        out.append("%s: refused %s" % (name, run["refused"]))
    elif (run.get("terminal") or {}).get("ok") is not True:
        out.append("%s: terminal %s" % (name, run.get("terminal")))
    if (run.get("settle") or {}).get("moving"):
        out.append("%s: still moving after the run" % name)
    return out + restored_problems(name, detail.get("restored", []))


def pt_problems(name, trial):
    """The record run (prompt 13 run verdict) and the refused short-hold trigger."""
    if not trial:
        return ["%s: no trial" % name]
    out = []
    verdict, reason = (trial.get("run") or {}).get("verdict") or ("FAIL", "no run")
    if verdict != "PASS":
        out.append("%s record %d: %s" % (name, PT_RECORD, reason))
    trigger = trial.get("trigger") or {}
    if not (trigger.get("admitted") is False and trigger.get("reason") == SHORT_HOLD and
            trial.get("ons_before") is not None and trial.get("ons_before") == trial.get("ons_after")):
        out.append("%s: short PIN hold trigger %s, mosfet1 ons %s -> %s" % (
            name, trigger, trial.get("ons_before"), trial.get("ons_after")))
    if trial.get("continued_motion"):
        out.append("%s: continued motion %s" % (name, trial["continued_motion"]))
    return out


def relay_problems(name, operations, seconds):
    """More relay ONs than the case plans, or faster than one per RELAY_MIN_INTERVAL_S."""
    out = []
    if operations > PT_RELAY_OPS_MAX:
        out.append("%s: %d %s operations, planned at most %d" % (name, operations, PT_RELAY, PT_RELAY_OPS_MAX))
    if operations > 1 and seconds < stress.RELAY_MIN_INTERVAL_S * (operations - 1):
        out.append("%s: %d %s operations in %.1f s" % (name, operations, PT_RELAY, seconds))
    return out


def restored_problems(name, results):
    return ["%s: %s %s not restored (%s)" % (name, r.get("key"), r.get("index"), r.get("reason")) for r in results
            if not r.get("restored") or r.get("uncertain")]


def restoration_problems(diff, states):
    """Per-field I/O differences from the baseline and drives not stopped or alarmed."""
    out = ["drive %s %s %s: %s" % (d.get("drive"), d.get("group"), d.get("key"), d.get("status"))
           for d in diff if d.get("status") != "equal"]
    out += ["drive %d not read stopped and alarm-free" % a for a, s in states.items()
            if not s or stops.moving(s) or s.get("alarm")]
    return out


# --------------------------------------------------------------------------
# Soak

class HostWatch:
    """Host scheduling gaps over a long run (soak of 14 December 2026: a 22 ms
    reply failed after the host stalled for 5 s or more inside an evidence write).

    A daemon thread wakes every 0.1 s. A gap it sees means the whole process
    did not run (system suspension or a GC pause). Full collections are timed
    through gc.callbacks. Only the largest KEEP gaps and pauses are kept. The
    evidence writer's slow disk writes are reported beside them."""

    PERIOD_S, GAP_S, GC_S, KEEP = 0.1, 0.5, 0.2, 16

    def __init__(self, clock=time.monotonic):
        self.clock = clock
        self.lock = threading.Lock()
        self.halt = threading.Event()
        self.gaps, self.pauses, self.gc_began = [], [], None
        self.thread = None

    def start(self):
        gc.callbacks.append(self.collected)
        self.thread = threading.Thread(target=self.run, name="host-watch", daemon=True)
        self.thread.start()

    def stop(self):
        self.halt.set()
        if self.collected in gc.callbacks:
            gc.callbacks.remove(self.collected)

    def keep(self, entries, seconds):
        with self.lock:
            entries.append({"when": time.strftime("%H:%M:%S"), "seconds": round(seconds, 3)})
            entries.sort(key=lambda e: -e["seconds"])
            del entries[self.KEEP:]

    def run(self):
        last = self.clock()
        while not self.halt.wait(self.PERIOD_S):
            now = self.clock()
            if now - last >= self.GAP_S:
                self.keep(self.gaps, now - last)
            last = now

    def collected(self, phase, info):
        if info.get("generation") != 2:
            return
        if phase == "start":
            self.gc_began = self.clock()
        elif self.gc_began is not None:
            if self.clock() - self.gc_began >= self.GC_S:
                self.keep(self.pauses, self.clock() - self.gc_began)
            self.gc_began = None

    def snapshot(self):
        with self.lock:
            return {"gaps": list(self.gaps), "gc_pauses": list(self.pauses)}


class Soak:
    """One soak session: the case loop, bookkeeping and per-case restoration."""

    def __init__(self, live, vlive, args, folder, ptlive=None):
        self.live, self.vlive, self.ptlive, self.args, self.folder = live, vlive, ptlive, args, folder
        self.random = random.Random(args.seed)
        self.names = [n for n in CASES if not args.only or n in args.only]
        self.relays = stress.RelayCounter(args.relay_used)
        self.counts, self.anomalies, self.health = {}, [], []
        self.completed, self.ended, self.active_s = 0, None, 0.0
        self.velocity_plans, self.pt_plans = {}, {}
        self.velocity_drives = set()  # Drives whose velocity words a case wrote (and restored at once).
        self.runners = {"starts": self.run_start, "group": self.run_group, "velocity": self.run_velocity,
                        "pt": self.run_pt}
        self.host = HostWatch()

    def relay_planned(self):
        """Worst case relay2 operations of a case-limited soak: its PT share at PT_RELAY_OPS_MAX each."""
        if self.args.cases is None or "pt_trigger" not in self.names:
            return {}
        share = CASES["pt_trigger"][1] / sum(CASES[n][1] for n in self.names)
        # Twice the expected share, as a margin for the random draw; the loop also stops at the budget.
        return {PT_RELAY: math.ceil(2 * self.args.cases * share * PT_RELAY_OPS_MAX)}

    def plan_check(self):
        return stress.plan_check(plan_steps(self.names), self.args.relay_used, self.relay_planned())

    # Runners: each returns (detail, problems).
    def share_declarations(self, declarations):
        """Board declarations for every interlock of the session, read once before any arm.

        ``bench_records.interlock`` otherwise reads them on its first ON: inside an
        armed session that selects other drives and forgets the armed drive's
        profile snapshot (wired bench 20 A7: ``motion-profile forget`` busy, the
        X3 stop pulse never sent).
        """
        if declarations.get("verdict") != "PASS":
            raise probe.BenchError("declaration agreement failed: %s" % declarations.get("problems"))
        for live in (self.live, self.vlive, self.ptlive):
            if live is not None:
                live.record["declarations"] = declarations

    def run_start(self, name, cid):
        if cid == "B1":
            bench_group.pin_setup(self.live, DRIVES)
        detail = starts.run_case(self.live, cid)
        detail["verdicts"] = {level: list(v) for level, v in
                              starts.case_verdicts(cid, detail, None, START_TOLERANCE).items()}
        return detail, start_problems(name, cid, detail)

    def run_group(self, name, argument):
        form, mode, stop = argument
        live = self.live
        if live.current != "BASE":
            starts.enter_state(live, "BASE")
        for address in DRIVES:
            multi.pin_original(live, address)
        origins = multi.install_coordinates(live)
        live.group = True
        if form == "relative":
            plans = [({a: ("relative", v) for a, v in RELATIVE.items()}, None),
                     ({a: ("relative", -v) for a, v in RELATIVE.items()}, None)]
        else:
            target = multi.LONG if stop else multi.OFFSETS
            plans = [({a: ("absolute", v) for a, v in target.items()}, stop), ({a: ("absolute", 0) for a in DRIVES}, None)]
        trials = []
        for index, (intents, stop_policy) in enumerate(plans):
            live.detail.pop("last_trial", None)
            t = multi.submit(live, intents, mode, "%s %d" % (name, index + 1), stop=stop_policy)
            t["stopped_by_case"] = bool(stop_policy)
            if t.get("ok") and not stop_policy:
                t["errors"] = multi.endpoint_errors(multi.member_targets(origins, intents, t["start"]), t["end"])
            trials.append(t)
            problems = group_problems(name, [t])
            if problems:
                return {"trials": trials}, problems
        live.checked("group-clear")
        live.group = False
        multi.finish_profiles(live)
        live.detail.pop("cleanup_started", None)
        return {"trials": trials}, []

    def run_velocity(self, name, _argument):
        v = self.vlive
        v.address = self.random.choice(VELOCITY_DRIVES)
        self.velocity_drives.add(v.address)
        v.snapshots.pop("velocity", None)
        records.use_drive(v.console, v.address, timeout_s=v.timeout)
        velocity.qualify_velocity(v)
        rpm = self.random.choice(VELOCITY_RPM)
        detail = {"address": v.address, "rpm": rpm}
        try:
            run = velocity.velocity_run(v, rpm, VELOCITY_MS, cell=(100, 100, velocity.SUBDIVISION))
            run["settle"] = velocity.settle(v)
            detail["run"] = run
        finally:
            # Restore the snapshot on the same drive before another selection.
            if getattr(v, "stop_unconfirmed", False):
                self.live.detail["last_trial"] = {"stop_attempted": True, "address": v.address}
            velocity.require_settled(v)
            detail["restored"] = [{k: r.get(k) for k in ("key", "restored", "uncertain", "reason")} for r in
                                  self.restore_member(v, v.address, self.velocity_plans[v.address])]
            v.snapshots.pop("velocity", None)
        return detail, velocity_problems(name, detail)

    def restore_member(self, member, address, plan):
        """A lost per-case cleanup must not start another cleanup on the shared bus."""
        self.live.detail["cleanup_started"] = True
        rows = _stop_restore(member.console, member, member.run, plan, member.timeout, owner=address)
        if all(r.get("restored") and not r.get("uncertain") for r in rows):
            del self.live.detail["cleanup_started"]
        return rows

    def run_pt(self, name, _argument):
        """One prompt 13 G1 regression; layout, records and mode restored on the same drive."""
        p = self.ptlive
        if self.live.current != "BASE" or self.live.group:
            raise probe.BenchError("the PT layout starts only from the baseline I/O state without a group")
        address = self.random.choice(PT_DRIVES)
        time.sleep(self.relays.admit(PT_RELAY, time.monotonic()))
        before = self.relays.total(PT_RELAY)
        began = time.monotonic()
        detail = self.live.detail["pt_case"] = {"address": address, "record": PT_RECORD, "trial": {}}
        p.pt_plan, p.pt_entries = self.pt_plans[address], pt_entries(address)
        # Keep the first profile sources. Stream the per-case evidence to cases.jsonl.
        for key in ("pt_stops", "pt_returns", "pt_standstill"):
            p.snapshots.pop(key, None)
        try:
            with pt.case_scope(p, "G1", detail, [address]):
                pt.setup_table(p, address, 0)
                pt.run_regression(p, address, PT_RECORD, detail["trial"])
        finally:
            detail["snapshots"] = dict(p.snapshots)
            if p.console.synchronized:
                self.relays.observe(p.call("bench", host_args=()).get("outputs"))
                self.relays.last_on[PT_RELAY] = time.monotonic()  # Upper bound of the last ON.
            detail["relay_operations"] = self.relays.total(PT_RELAY) - before
        return detail, (pt_problems(name, detail["trial"]) +
                        relay_problems(name, detail["relay_operations"], time.monotonic() - began))

    # Bookkeeping.
    def trim(self, keep=2000):
        """Bounded host memory over hours: recent events and samples only; the
        bench views (aux1 edges) belong to the finished case."""
        for live in (self.live, self.vlive, self.ptlive):
            if live is None:
                continue
            del live.events[:-keep]
            del live.samples[:-keep]
            live.views.clear()

    def restore_case(self):
        """Group clear, the baseline I/O state with readback, then the per-field diff and fresh reads."""
        live = self.live
        if live.group:
            live.checked("group-clear")
            live.group = False
        if live.current != "BASE":
            starts.enter_state(live, "BASE")
        if live.snapshots.get("original_profiles"):
            multi.finish_profiles(live)
            live.snapshots.pop("original_profiles")
            live.detail.pop("cleanup_started", None)
        reads = {a: records.read_drive(live.console, a, ("io",), select=False, timeout_s=live.timeout) for a in DRIVES}
        diff = records.diff_fields(live.baseline, {a: records.raws_from(r) for a, r in reads.items()}, ("io",))
        states = {a: live.read_state(a) for a in DRIVES}
        return restoration_problems(diff, states)

    def sample_health(self):
        sample = {"when": time.strftime("%H:%M:%S"), "cases": self.completed}
        for name in ("stats", "memory", "drv"):
            reply = self.live.call(name)
            sample[name] = {k: v for k, v in reply.items() if k not in ("type", "id", "profile")}
        view = self.live.call("bench", host_args=())
        self.relays.observe(view.get("outputs"))
        sample["bench"] = {o.get("name"): {k: o.get(k) for k in ("active", "ons", "off_reason")}
                           for o in view.get("outputs") or ()}
        sample["relay_ops"] = self.relays.totals()
        sample["host"] = self.host_snapshot()
        self.health.append(sample)
        with open(self.folder / "health.jsonl", "a", encoding="utf-8") as f:
            f.write(json.dumps(sample) + "\n")

    def host_snapshot(self):
        snapshot = self.host.snapshot()
        console = getattr(self.live, "console", None)
        stream = getattr(getattr(console, "evidence_budget", None), "stream", None)
        snapshot["slow_writes"] = stream.slow_writes() if hasattr(stream, "slow_writes") else None
        return snapshot

    def incident(self, name, detail, problems, error=None):
        """Written as it happens: the case, its problems and the recent session evidence."""
        index = len(self.anomalies) + 1
        path = self.folder / ("incident_%02d_%s.json" % (index, name))
        path.write_text(json.dumps({"case": name, "problems": problems, "error": error, "detail": detail,
                                    "host": self.host_snapshot(),
                                    "events": self.live.events[-300:], "samples": self.live.samples[-300:]},
                                   default=str, indent=1), encoding="utf-8")
        entry = {"when": time.strftime("%H:%M:%S"), "case": name, "problems": problems, "error": error,
                 "file": path.name}
        with open(self.folder / "incidents.jsonl", "a", encoding="utf-8") as f:
            f.write(json.dumps(entry) + "\n")
        self.anomalies.append(entry)
        return entry

    def loop(self):
        """Only completed cases count. End before the next case on any failure."""
        weights = [CASES[n][1] for n in self.names]
        self.relays.observe(self.live.call("bench", host_args=()).get("outputs"))
        self.live.checked("velocity-limits", host_args=("reset",))
        started = time.monotonic()
        while True:
            self.active_s = time.monotonic() - started
            if self.args.cases is not None and self.completed >= self.args.cases:
                self.ended = "case limit"
                break
            if self.active_s >= self.args.duration:
                self.ended = "duration"
                break
            headroom = bench_switch.headroom_problem(self.live.console)
            if headroom:
                self.ended = "evidence headroom: " + headroom
                break
            name = self.random.choices(self.names, weights)[0]
            family, _, argument = CASES[name]
            if family == "pt" and self.relays.total(PT_RELAY) + PT_RELAY_OPS_MAX > stress.RELAY_BUDGET:
                self.ended = "relay budget"
                break
            detail, problems, error = None, [], None
            self.live.detail.pop("pt_case", None)
            self.live.detail.pop("last_trial", None)
            self.live.detail.pop("profiles", None)
            self.live.detail.pop("group_declarations", None)
            self.live.snapshots.pop("cleanup_stops", None)
            began = time.monotonic()
            try:
                detail, problems = self.runners[family](name, argument)
                if not problems:
                    problems = self.restore_case()
            except Exception as caught:  # noqa: BLE001 - every failure ends the soak with its evidence.
                error = "%s: %s" % (type(caught).__name__, caught)
            if error or problems:
                # The group runner may already have sent the independent stops.
                trial = self.live.detail.get("last_trial") if family == "group" else None
                if self.live.detail.get("pt_case"):
                    detail = self.live.detail["pt_case"]
                elif not trial or not trial.get("prepared_stops_attempted"):
                    multi.prepared_stops(self.live)
                if detail is None and trial:
                    detail = {"trials": [trial]}
            self.case_record(name, detail, problems, error, began)
            if error or problems:
                self.incident(name, detail, problems, error)
                self.ended = "anomaly"
                return 3
            self.completed += 1
            self.counts[name] = self.counts.get(name, 0) + 1
            self.trim()
            if self.completed % self.args.health_every == 0:
                self.sample_health()
        self.sample_health()
        expected = "duration" if self.args.cases is None else "case limit"
        return 0 if self.completed and self.ended == expected else 3

    def case_record(self, name, detail, problems, error, began):
        """One line per case in ``cases.jsonl``: duration, problems, start verdicts and the evidence used."""
        budget = getattr(self.live.console, "evidence_budget", None)
        entry = {"when": time.strftime("%H:%M:%S"), "case": name, "seconds": round(time.monotonic() - began, 1),
                 "problems": problems, "error": error, "verdicts": (detail or {}).get("verdicts"),
                 "evidence_bytes": getattr(budget, "bytes", None), "evidence_records": getattr(budget, "records", None)}
        if self.live.detail.get("pt_case"):
            entry["pt_case"] = self.live.detail["pt_case"]
        if self.live.detail.get("profiles"):
            entry["profiles"] = self.live.detail["profiles"]
        if self.live.detail.get("group_declarations"):
            entry["group_declarations"] = self.live.detail["group_declarations"]
        if self.live.snapshots.get("cleanup_stops"):
            entry["cleanup_stops"] = self.live.snapshots["cleanup_stops"]
        with open(self.folder / "cases.jsonl", "a", encoding="utf-8") as f:
            f.write(json.dumps(entry, default=str) + "\n")

    def summary(self):
        return {"completed": self.completed, "counts": self.counts, "ended": self.ended, "anomalies": self.anomalies,
                "relay_ops": self.relays.totals(), "health_samples": len(self.health), "seed": self.args.seed,
                "case_limit": self.args.cases, "duration_s": self.args.duration, "cases": self.names,
                "scope": "segment", "active_s": self.active_s,
                "duration_met": self.completed > 0 and self.active_s >= self.args.duration,
                "host": self.host_snapshot()}


# --------------------------------------------------------------------------
# Session

def write_list():
    """Every field the soak changes: the start states' I/O words, mode and profile
    words (prompt 09), the group members' profile words and the velocity words."""
    cids = sorted({CASES[n][2] for n in CASES if CASES[n][0] == "starts"})
    entries = {(e["drive"], e["key"]): e for e in starts.write_list(cids) + multi.write_list("MOTION")}
    for a in VELOCITY_DRIVES:
        for key in records.SNAPSHOT_ROUTES["velocity"]["keys"]:
            entries.setdefault((a, key), {"drive": a, "key": key, "index": None, "candidate": None})
    out = list(entries.values())
    for a in PT_DRIVES:
        out += [e for e in pt_entries(a) if (e["drive"], e["key"]) not in entries or e["index"] is not None]
    return out


def pt_entries(address):
    """Use the same G1 candidates and inverse as a stand-alone PT case."""
    return pt.table_entries("G1", address)


def pt_plan(baseline, address, image_level):
    return records.restoration_plan(baseline, pt_entries(address), image_level, pt.pt_facts())


def final_plan(plan):
    """Each velocity case handles its snapshot on its own drive before the final restoration."""
    return dict(plan, steps=[s for s in plan["steps"] if not s.get("snapshot")])


def finish_soak(live, between_cases):
    """Keep the current selection on an interrupted case or incomplete restoration."""
    run, console = live.run, live.console
    run.hold_selection = True
    detail = live.detail.get("pt_case")
    if detail and (not between_cases or not console.synchronized):
        run.folder.write_json("pt_interrupted.json", detail)
    elif console.synchronized:
        if detail:
            if not detail["cleanup"][-1]["restored"]:
                raise probe.BenchError("unverified PT cleanup")
            # PT already stopped the fixture. The remaining session check is read-only.
            plan = final_plan(run.scenario["restoration_plan"])
            rows = records.restore(console, dict(plan, steps=[dict(s, verify_only=True) for s in plan["steps"]]),
                                   timeout_s=live.timeout)
            for row in rows:
                run.field(row, baseline=row["baseline"], ending=row["ending"], restored=row["restored"],
                          uncertain=row["uncertain"], reason=row["reason"])
            run.hold_selection = any(not row["restored"] or row["uncertain"] for row in rows)
        elif not between_cases or live.detail.get("cleanup_started"):
            multi.prepared_stops(live)
        else:
            live.checked("group-clear")
            live.detail["cleanup_started"] = True
            rows = _stop_restore(console, live, run, final_plan(run.scenario["restoration_plan"]), live.timeout)
            run.hold_selection = any(not r["restored"] or r["uncertain"] for r in rows)
    _finish(console, run, live.timeout)


def merge_facts(*sources):
    """Union of scenario facts ({drive: {purpose: {terminal: [facts]}}}), lists in first-seen order."""
    out = {}
    for source in sources:
        for key, value in source.items():
            if isinstance(value, dict):
                out[key] = merge_facts(out.get(key, {}), value)
            elif isinstance(value, list):
                out[key] = list(out.get(key, [])) + [v for v in value if v not in out.get(key, [])]
            else:
                out.setdefault(key, value)
    return out


def soak_facts():
    """The facts of the prompt 09 states and of prompt 13's layout and segments."""
    return merge_facts(starts.facts(), pt.pt_facts())


def scenario_record(args, image, baseline):
    entries = write_list()
    cid = args.case_id
    facts = soak_facts()
    names = args.only or CASES
    functions = [7, 2, 3, 0] if "start_group" in names or "group_stop_armed" in names else None
    bench_group.plan_relations(args, baseline, facts, functions)
    return dict(image=image, commit=args.commit, port=args.port,
                drives=[{"address": a, "required_enabled": True} for a in DRIVES], terminals=["x0", "x1", "x2", "x3", "y0"],
                commands=["check per-member requirements on a temporary declaration before setup, qualify and "
                          "recheck the actual declaration for every plan and arm. "
                          "per case: bench_input_starts.run_case (enter state, arm position/trigger/inspect, disarm), "
                          "bench_multi.submit (pin profiles, group plans, group stop, restore each profile), "
                          "bench_velocity.velocity_run (velocity cell, "
                          "velocity restore on the same drive), bench_pt.case_scope with setup_table + run_regression (records 1-8, "
                          "sentinels 9-16, layout, PIN0 on relay2, arm segment, arm trigger, verify return and profile, "
                          "layout, records and mode on the same drive), then group clear, enter state BASE, io diff, read state 1 2 4",
                          "restore: stop fast 1, 2, 4; restoration plan (profile stage, I/O words, PT records and position mode)"],
                cases=[{"id": cid, "required": True, "assertion": "wired segment: requested count or time, zero anomalies, restoration clean",
                        "required_levels": ["drive-reported", "controller-timestamped"]}],
                running_members=[], write_list=entries,
                bounds={"duration_s": args.duration, "cases": args.cases,
                        "weights": {n: c[1] for n, c in CASES.items() if not args.only or n in args.only},
                        "velocity": {"drives": VELOCITY_DRIVES, "rpm": VELOCITY_RPM, "ms": VELOCITY_MS},
                        "relative": RELATIVE, "offsets": multi.OFFSETS, "long": multi.LONG,
                        "exposure": "finite moves end themselves; velocity ends by the controller's stop after 2 s; if "
                                    "the controller or harness dies during velocity, rotation continues until a "
                                    "restarted controller stops it (D11)"},
                prepared_stop=["group stop fast; addressed fast only on members with no prior stop TX"],
                restoration_plan=records.restoration_plan(baseline, entries, args.image_level, soak_facts(),
                                                         context=SNAPSHOTS),
                left_changed=[], expected_evidence={cid: "soak.json, health.jsonl, incident files, session logs"},
                abort_conditions=["any non-PASS case verdict or exception", "an I/O word differing from the baseline after "
                                  "a case", "a drive not read stopped and alarm-free after a case"],
                cleanup=["prepared stops", "restoration plan, read back", "group clear", "bench outputs off",
                         "ending reads", "close COM13"],
                max_age_ms=records.MAX_AGE_MS, facts=facts, image_level=args.image_level)


def session(folder, live, work, evidence_mib):
    """``bench_multi.session`` with the soak's evidence budget: the console streams
    every line to the JSONL and keeps none in host memory, and the soak trims its
    own events, so the budget bounds disk use only (about 2.5 MB per case)."""
    def run(console, record):
        live.console = console
        try:
            record["workload_verified"] = work(console) == 0
        except BaseException:
            if console.synchronized and live.detail.get("motion") and not live.detail.get("pt_case"):
                multi.prepared_stops(live)
            raise

    return run_recorded(port=live.args.port, scenario="wired-soak", inputs={"case": live.args.case_id}, run=run,
                        address=1, timeout_s=live.timeout, firmware=live.args.firmware, refresh=False,
                        paths=dict(summary=folder / "summary.json", jsonl=folder / "session.jsonl",
                                   console=folder / "console.log"),
                        max_records=evidence_mib * EVIDENCE_RECORDS_PER_MIB, max_bytes=evidence_mib * 1024 * 1024)


def arguments(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", default="COM13")
    parser.add_argument("--run-dir", type=Path, required=True)
    parser.add_argument("--firmware", type=Path, required=True, help="running image (SHA-256 recorded)")
    parser.add_argument("--commit", required=True)
    parser.add_argument("--case-id", choices=("K1", "smoke"), default="K1",
                        help="K1 segment or short smoke check. For K2 use bench_stress.py.")
    parser.add_argument("--image-level", default="20")
    parser.add_argument("--timeout", type=float, default=5.0)
    parser.add_argument("--duration", type=float, default=3600.0)
    parser.add_argument("--cases", type=int, help="end after this many completed cases")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--only", nargs="+", choices=tuple(CASES), help="only these cases")
    parser.add_argument("--group-relations", type=bench_group.relations, metavar="PATH",
                        help="JSON list of start-speed records for one group layout, all members for repeated cases")
    parser.add_argument("--health-every", type=int, default=25)
    parser.add_argument("--evidence-mib", type=int, default=512,
                        help="session evidence budget; about 2.5 MB per case, so 512 MiB is about 2 h")
    parser.add_argument("--relay-used", type=stress.relay_totals, required=True,
                        help="relay operations since prompt 01, relay1=N,relay2=N")
    parser.add_argument("--recover", action="store_true",
                        help="after a stopped run: start from I/O words that differ from the baseline (recorded "
                             "as a deviation); the BASE entry and ending restoration return them. Needs "
                             "--case-id smoke --cases 1; check with baseline-compare afterwards")
    args = parser.parse_args(argv)
    if args.group_relations and not GROUP_CASES.intersection(args.only or CASES):
        parser.error("--group-relations requires a group case")
    if not math.isfinite(args.duration) or args.duration <= 0:
        parser.error("--duration must be finite and positive")
    if args.port != records.FIXTURE["board"]["port"]:
        parser.error("the wired bench is on %s" % records.FIXTURE["board"]["port"])
    if args.cases is not None and args.cases < 1 or args.health_every < 1 or not 16 <= args.evidence_mib <= 2048:
        parser.error("--cases and --health-every need positive counts; --evidence-mib 16..2048")
    if args.recover and (args.case_id != "smoke" or args.cases != 1):
        parser.error("--recover runs one smoke case: --case-id smoke --cases 1")
    args.repetitions = 1  # One trial per start case (bench_input_starts.run_case).
    return args


def drive_args(args, address):
    """The soak arguments plus the first drive of a one-drive Live; each case selects its own drive."""
    return argparse.Namespace(**vars(args), address=address)


def main(argv=None):
    args = arguments(argv)
    folder = records.RunFolder.from_path(args.run_dir)
    if folder.prompt != "20":
        raise SystemExit("soak run folders are wired bench 20 (YYYY-MM-DD_wb20_slug)")
    image = {"path": args.firmware.as_posix(), "sha256": records.sha256_file(args.firmware)}
    baseline = records.load_baseline()
    folder.create()
    scenario = records.write_scenario(folder, **json.loads(json.dumps(scenario_record(args, image, baseline))))
    run = _Run(scenario, folder)
    live = multi.Live(run, baseline, args)
    vlive = velocity.Live(None, run, baseline, drive_args(args, VELOCITY_DRIVES[0]), args.timeout)
    ptlive = pt.Live(None, run, baseline, drive_args(args, PT_DRIVES[0]), args.timeout)
    soak = Soak(live, vlive, args, folder.path, ptlive)
    problems = soak.plan_check()
    folder.write_json("plan_check.json", {"steps": plan_steps(soak.names), "problems": problems})
    if problems:
        raise SystemExit("plan check refused: " + "; ".join(problems))
    code, error = 3, None

    def work(console):
        nonlocal code
        live.console = vlive.console = ptlive.console = console
        if GROUP_CASES.intersection(soak.names):
            multi.require_closed_profile(live)
        multi.baseline_before(live, recovery=args.recover)
        group_preflight(console, soak.names, live.timeout, args)
        soak.share_declarations(records.check_declarations(console, timeout_s=live.timeout))
        live.detail["motion"] = True
        starts.enter_state(live, "BASE")
        soak.velocity_plans = {a: records.restoration_plan(
            baseline, [e for e in scenario["write_list"] if e["drive"] == a and records.snapshot_route(e["key"])],
            args.image_level, starts.facts(), context=SNAPSHOTS) for a in VELOCITY_DRIVES}
        soak.pt_plans = {a: pt_plan(baseline, a, args.image_level) for a in PT_DRIVES}
        soak.host.start()
        between_cases = False
        try:
            code = soak.loop()
            # A relay or evidence budget ends a segment between cases. It
            # still needs checked cleanup even though it cannot pass.
            between_cases = not soak.anomalies
        finally:
            soak.host.stop()
            finish_soak(live, between_cases)
        return code

    try:
        records.check_board(args.port)
        session(folder, live, work, args.evidence_mib)
    except (Exception, KeyboardInterrupt) as caught:
        error = caught
        run.deviations.append("run stopped: %s" % caught)
    folder.write_json("soak.json", dict(soak.summary(), error=str(error) if error else None))
    verdict = "PASS" if code == 0 and error is None and not soak.anomalies else "FAIL"
    reason = "segment: %d cases, %.3f active s, ended by %s, %d anomalies" % (
        soak.completed, soak.active_s, soak.ended, len(soak.anomalies))
    for level in scenario["cases"][0]["required_levels"]:
        run.verdict(args.case_id, level, verdict, reason)
    for entry in scenario["write_list"]:  # One stage restores 0x0021-0x0025 together (as bench_multi).
        if entry["key"].startswith("profile.") and (entry["drive"], entry["key"], entry.get("index")) not in run.fields:
            window = run.fields.get((entry["drive"], "profile.acceleration", None))
            if window and window["restored"]:
                value = (records.baseline_field(baseline, entry["drive"], entry["key"]) or {}).get("value")
                run.field(entry, baseline=value, ending=value, restored=True,
                          reason="restored and read back with the drive's 0x0021/5 stage window")
    for entry in scenario["write_list"]:  # Velocity words change only in a velocity case on that drive.
        if (records.snapshot_route(entry["key"]) == "velocity" and entry["drive"] not in soak.velocity_drives and
                (entry["drive"], entry["key"], entry.get("index")) not in run.fields):
            value = (records.baseline_field(baseline, entry["drive"], entry["key"]) or {}).get("value")
            run.field(entry, baseline=value, ending=value, restored=True,
                      reason="not written: no velocity case ran on this drive in this run")
    state = run.cases[args.case_id]
    cases = [{**scenario["cases"][0], "verdicts": state["verdicts"], "reason": state["reason"],
              "evidence": [p for p in ["soak.json", "health.jsonl", "plan_check.json"] if (folder / p).exists()]}]
    records.write_result(folder, commit=args.commit, image=image, cases=cases,
                         restoration={"outputs_off": run.outputs_off, "fields": list(run.fields.values()),
                                      "drives": run.drives, "port_closed": True},
                         deviations=run.deviations)
    report = records.check_run(folder.path)
    print(json.dumps({"soak": soak.summary(), "check": report}, indent=1, default=str))
    return 3 if error is not None else code or records.check_exit(report)


if __name__ == "__main__":
    sys.exit(main())
