#!/usr/bin/env python3
"""Wired bench 18: link loss, controller reset, reflash and host faults.

One case per run folder (``build/bench/<date>_wb18_<slug>/``), several
console sessions per case where a controller reset, a reflash or a killed
harness process splits it. Every live step uses the ordinary console routes
through ``bench_probe.Console`` sessions (``bench_session.run_recorded``); the
fault itself happens between sessions, with the port closed:

- ``rts_reset``: a new handle with DTR low and RTS high for 150 ms resets the
  ESP32-S3 through its USB-Serial/JTAG (the bench_stress sequence);
- ``reflash``: the exact esptool command of the running image (G2);
- a child process that starts a velocity run and is killed (H2).

Cases (drive 4, drives 1 and 2 idle and read before and after):

- R0 regression on a new image: one finite move, the withdrawn persistence
  routes refuse before TX (runner frame count unchanged), `velocity limits`
  reports the stop budget.
- RV explicit ``recover`` during a velocity run: refused ``busy`` before any
  frame, the run ends with its own stop (item 3).
- H1 long finite move; the harness stops reading for 10 s, then resumes.
- H2 velocity run (baseline JOG words through a one-run cell); the harness
  process is killed mid-run; the run's own stop, read after reconnect.
- W1 velocity at the baseline JOG words, soft limits bound after home 35
  (the drive-side end if the controller never returns); RTS reset 0.3 s after
  the start; no traffic for T s; probe, read state, stop fast.
- W2 long finite move; RTS reset mid-move; the drive reaches the target alone.
- W3 drive stopped; RTS reset; a move before fresh reads (refused, zero TX);
  stop fast 4 (admitted without a probe); fresh reads.
- G1 finite move with X0-X3 = 5 (stop); RTS reset; motion or standstill.
- G2 G1 with a reflash of the same image instead of the reset.
- PR profile words of drives 1, 2 and 4 back to the baseline after the
  stress and saturation runs (stage route, read back).

Cable pulls need hands-on work and are deferred. Without ``--owner-present``
these cases record NOT RUN before any traffic. The attended route prints one
line, ``PULL NOW: <what>, hold <N> s, then reconnect``:

- L1 drive 4 velocity 60 rpm, 12 s (one-run cell); drive 4's RS485 plug out
  about 10 s; one explicit ``stop fast 4`` while it is out (prompt 16 F4),
  then step 5 after the reconnect.
- L2 the same run with the trunk pulled at the controller; after the
  reconnect one ``stop fast`` (moving or reconciling the failed end stop).
- L3 drive 4 +20000 at 60 rpm; drive 4's plug out about 5 s.
- L4 group move +20000 at 60 rpm on drives 1, 2 and 4; the trunk out about
  5 s after every start resolved. A refused group route is BLOCKED.
- U1 drive 4 +20000 at 60 rpm; the session closes; the controller's USB is
  unplugged about 10 s; after the port returns, clock continuity and
  ``result ID``.

Loss and return come from host traffic: ``read state`` every 0.25 s until the
first unanswered read (or the operation's failed poll); after the operation's
terminal, one explicit ``recover`` before each read until one is answered.
``link_bracket`` gives both as controller-clock brackets. No start, stop or
write is resent; the only stops are the planned ones and the prepared
``stop fast``. A pull not seen before the motion ends is NOT RUN (pull missed).

Before every reset or reflash the session runs ``before_flash_check`` (all
three drives stopped, no input function 7-17); the drive under test then
starts its motion, which is the deliberate deviation of W1, W2, G1 and G2
(D11). Exposure and what ends motion are in each scenario record. No
uncertain write is replayed; every trial sends the prepared ``stop fast`` if
it raises.
"""
import argparse
import json
import subprocess
import sys
import time
from pathlib import Path

import bench_alarms as alarms
import bench_limits as limits
import bench_multi as multi
import bench_probe as probe
import bench_records as records
import bench_stop_inputs as stops
import bench_velocity as velocity
from bench_scenarios import _Run, _finish, _preflight, _stop_restore
from bench_session import run_recorded

OWNER = records.FIXTURE["y0_owner"]
DRIVES = tuple(records.FIXTURE["input_drives"])
RUNNING, HOMED, ALARM, RELEASED, SOFT_POSITIVE, SOFT_NEGATIVE = 4, 2, 8, 16, 32, 64
JOG = (120, 100, 100)               # Drive 4 baseline 0x001D/3: the run stages exactly these words.
CELL_MS = 5000                      # Run duration of the one-run cells; the reset comes long before.
RESET_AFTER_S = 0.3                 # W1/G1 reset delay after the start reply.
SOFT_LIMIT = 150000                 # W1 bound: 75 s at 2000 increments/s, beyond the 60 s window.
HOME35 = ("35", "120", "60", "100")  # Search, return and ramp equal the baseline words; only 0x0031 differs.
HOME24 = ("24", "120", "60", "100")  # Stages the baseline homing words 24/120/60/100/0/0 exactly.
HOME_FACTS = ("mechanics", "rates", "ramp", "zero-offset", "auxiliary", "inputs")
STOP_INPUT = 5
MOVES = {"R0": (2000, 60), "H1": (15000, 60), "W2": (10000, 60), "G1": (12000, 60), "G2": (40000, 60),
         "L3": (20000, 60), "L4": (20000, 60), "U1": (20000, 60)}
FRAME_COUNTER = "started"           # `stats` runner frames started (wired bench 17 refusals).
OWNER_ABSENT = "deferred: cable pull requires --owner-present"
PROFILE_KEYS = ("profile.acceleration", "profile.deceleration", "profile.speed", "profile.target")
JOG_KEYS = records.SNAPSHOT_ROUTES["velocity"]["keys"]
LINK_RPM = 60
LINK_JOG = (LINK_RPM, JOG[1], JOG[2])  # L1/L2 0x001D/3: 60 rpm with the baseline ramp words.
LINK_VELOCITY_MS = 12000            # The console's longest run (one-run cell, D6).
JOG_RESTORE_MS = 300                # restore_jog: a run at the baseline words writes them back.
PULLS = {"L1": ("drive 4's RS485 plug", 10), "L2": ("the RS485 trunk at the controller", 10),
         "L3": ("drive 4's RS485 plug", 5), "L4": ("the RS485 trunk at the controller", 5),
         "U1": ("the controller's USB cable", 10)}
POLL_S = 0.25                       # read state spacing while waiting for the loss and the return.
LOSS_LIMIT_S = 60.0                 # Bounded wait for the loss (the motion ends long before).
RETURN_LIMIT_S = 60.0               # Bounded wait for the first answered read after the loss.
PORT_BACK_S = 120.0                 # U1: bounded wait for COM13 to return.
RESET_TOLERANCE_S = 2.0             # U1: controller clock lag that counts as a restart.
CHECK_STEPS = 200                   # Step 5 check move (bench_alarms.check_move).
PULL_MISSED = "pull missed: no loss seen before the motion ended on its own"

CASES = {
    "R0": dict(levels=["drive-reported", "sent"], assertion="new image: +2000 at 60 rpm completes; `persistence marker read` "
               "replies marker_setter_unavailable and `persistence begin factory-restore` recommissioning_unavailable "
               "with the runner frame count unchanged; velocity limits report the stop budget"),
    "RV": dict(levels=["sent", "drive-reported"], assertion="velocity 60 rpm 1000 ms normal: `recover` while it runs "
               "replies busy with no frame and the binding unchanged; the run ends with its own stop, observed"),
    "H1": dict(levels=["drive-reported", "controller-timestamped"], assertion="+15000 at 60 rpm; no host reads for 10 s; the terminal "
               "arrives intact after the pause; output counters before and after"),
    "H2": dict(levels=["drive-reported", "sent"], assertion="velocity 120 rpm 5000 ms normal (cell) started by a child "
               "process killed 1.5 s later; after reconnect the run's terminal shows one acknowledged stop and standstill"),
    "W1": dict(levels=["drive-reported"], assertion="velocity 120 rpm (cell), soft limits +-150000 bound after home 35; "
               "RTS reset 0.3 s after the start; no traffic for T s; probe and read state show whether the drive still "
               "runs (the watchdog answer for T); stop fast; standstill"),
    "W2": dict(levels=["drive-reported"], assertion="+10000 at 60 rpm; RTS reset about 3 s in; final position equals the "
               "target within 2 increments; no alarm"),
    "W3": dict(levels=["sent", "drive-reported"], assertion="drive 4 stopped, interlock passed; RTS reset; the first "
               "request, a move, is refused before any frame; stop fast 4 is admitted without a probe; standstill"),
    "G1": dict(levels=["drive-reported"], assertion="X0-X3 = 5 on drive 4; +12000 at 60 rpm; RTS reset 0.3 s in; "
               "motion or standstill as observed; a pulse is credited only when natural completion, a drive fault and "
               "loss of communication are excluded"),
    "G2": dict(levels=["drive-reported"], assertion="X0-X3 = 5 on drive 4; +40000 at 60 rpm; reflash the same image with "
               "esptool; motion or standstill as observed over the download-mode window"),
    "PR": dict(levels=["read back"], assertion="profile words 0x0021/5 of drives 1, 2 and 4 written back to the baseline "
               "through the stage route after the stress and saturation runs, each read back"),
    "L1": dict(levels=["sent", "drive-reported"], owner=True, assertion="velocity 60 rpm 12000 ms normal on drive 4 "
               "(one-run cell); the owner pulls drive 4's RS485 plug for about 10 s; the run's poll fails, its end stop "
               "is held, one recovery runs and the stop goes once or not at all; one explicit stop fast 4 while the plug "
               "is out (F4); loss and return bracketed on the controller clock; no stop resent; after the reconnect "
               "step 5 and standstill; every drive stopped, enabled and alarm-free, fields read back at the baseline"),
    "L2": dict(levels=["sent", "drive-reported"], owner=True, assertion="as L1 with the RS485 trunk pulled at the "
               "controller for about 10 s and no explicit stop while it is out; after the reconnect one stop fast "
               "(moving, or reconciling the failed end stop) and standstill; drives 1 and 2 read"),
    "L3": dict(levels=["drive-reported"], owner=True, assertion="drive 4 +20000 at 60 rpm; the owner pulls drive 4's "
               "plug for about 5 s; the move result ends without completion; the drive reaches the target alone "
               "within 2 increments with no alarm; loss and return bracketed"),
    "L4": dict(levels=["drive-reported"], owner=True, assertion="group move +20000 at 60 rpm on drives 1, 2 and 4 "
               "(staged, on-failure stop fast); the owner pulls the trunk for about 5 s after every start resolved; "
               "each member reaches its target alone; loss and return bracketed; a refused group route is BLOCKED "
               "(precondition, no workaround)"),
    "U1": dict(levels=["drive-reported", "controller-timestamped"], owner=True, assertion="drive 4 +20000 at 60 rpm; "
               "the session closes; the owner unplugs the controller's USB for about 10 s; the controller clock "
               "continues (no restart, board on 24 V) and `result ID` returns the move's intact result; the drive "
               "reaches the target alone"),
}
# L1 and prompt 16 F4 share a single-drive cable pull and run folder.
F4_CASE = dict(levels=["drive-reported"], assertion="prompt 16 F4 inside L1: one explicit stop fast 4 while drive 4's "
               "plug is out; after the reconnect the stop record and two fresh reads decide step 5 (eligible and "
               "moving: release after stop, refused enable and alarm-clear, stop fast, enable, +200; not eligible and "
               "moving: stop fast at once; stopped: one reconciling stop fast, enable, +200); a confirmed stop is "
               "NOT REPRODUCED")
LINKED = {"L1": {"F4": F4_CASE}}
EXPOSURE = {
    "R0": "finite move's own end (2 s)", "RV": "the run's own timed stop (1 s plus its budget)",
    "H1": "finite move's own end (15 s)",
    "H2": "the controller's own end stop at 5 s; if it fails, until the next explicit stop",
    "W1": "rotation at 120 rpm until the rebooted controller's stop fast (boot + T + about 1 s); if it never "
          "returns, the drive's own soft limit at +150000 (75 s at 2000 increments/s)",
    "W2": "finite move's own end (10 s)", "W3": "none: the drive is stopped", "PR": "none: no motion",
    "G1": "finite move's own end (12 s)",
    "G2": "finite move's own end (40 s, outlasting the flash and boot); a failed flash leaves only the move's end",
    "L1": "free shaft at 60 rpm on drive 4 for at most the 12 s run; with the plug out the drive has no watchdog (W1), "
          "so rotation lasts until the owner reconnects and the explicit stop or step 5 (release, then stop fast) "
          "ends it: pull time (about 10 s) plus reconnection and that stop; restoration adds one 0.3 s run at the "
          "baseline JOG words (120 rpm)",
    "L2": "free shaft at 60 rpm on drive 4 until the owner reconnects the trunk and one stop fast ends the run (pull "
          "time about 10 s plus reconnection and that stop); drives 1 and 2 idle; restoration adds one 0.3 s run at "
          "120 rpm",
    "L3": "finite move's own end (+20000 at 60 rpm, about 20 s, free shaft); the drive completes alone while the "
          "plug is out",
    "L4": "each member's finite move end (+20000 at 60 rpm, about 20 s, free shafts on drives 1, 2 and 4)",
    "U1": "finite move's own end (+20000 at 60 rpm, about 20 s, free shaft); no motor traffic depends on USB",
}


# --------------------------------------------------------------------------
# Pure analysis (unit-tested)

def position(sample: dict | None):
    return None if not sample else stops.position(sample)


def watchdog_answer(window_s: float, after: dict | None, before: dict | None) -> dict:
    """W1 reading at the end of a silent window: running (with travel) or stopped,
    and whether a soft-limit flag explains a stop."""
    if not after:
        return {"window_s": window_s, "answer": "unreadable"}
    motion = after["motion"]
    travel = None if before is None or position(after) is None or position(before) is None else \
        position(after) - position(before)
    flags = bool(motion & (SOFT_POSITIVE | SOFT_NEGATIVE))
    if motion & RUNNING:
        answer = "running"
    elif flags:
        answer = "stopped_at_soft_limit"
    else:
        answer = "stopped"
    return {"window_s": window_s, "answer": answer, "travel": travel, "motion": motion, "alarm": after["alarm"],
            "speed": after["speed"]}


def move_outcome(start: int | None, steps: int, samples: list, tolerance: int = 2) -> dict:
    """Finite move across a controller fault: did it run to its target alone?"""
    finals = [s for s in samples if s]
    if start is None or not finals:
        return {"class": "unreadable"}
    last = finals[-1]
    travel = position(last) - start
    moving_seen = any(s["motion"] & RUNNING for s in finals)
    stopped = not last["motion"] & RUNNING and not last["speed"]
    if last["alarm"] or last["motion"] & ALARM:
        cls = "drive_fault"
    elif not stopped:
        cls = "still_running"
    elif abs(travel - steps) <= tolerance:
        cls = "completed"
    else:
        cls = "stopped_short"
    return {"class": cls, "travel": travel, "steps": steps, "moving_after_fault": moving_seen,
            "final_motion": last["motion"], "final_alarm": last["alarm"]}


def refusals_pass(rows: list) -> bool:
    """R0: both withdrawn routes refused with their named reason (in ``result``
    or ``reason``) and the runner frame count unchanged."""
    want = {"marker read": "marker_setter_unavailable", "factory restore begin": "recommissioning_unavailable"}
    return len(rows) == 2 and all(r.get("ok") is False and want.get(r["name"]) in (r.get("result"), r.get("reason")) and
                                  r["frames"][0] == r["frames"][1] for r in rows)


def pulse_credit(outcome: dict, marker_intact: bool, watchdog_ruled_out: bool) -> dict:
    """Item 4 rule: credit a stop-input pulse only when natural completion, a
    drive fault and loss of communication are all excluded."""
    cls = outcome.get("class")
    if cls == "completed":
        return {"verdict": "no_pulse_detected", "reason": "the move ran to its target: no pulse above the detection "
                "limit stopped it"}
    if cls == "stopped_short":
        if not marker_intact:
            return {"verdict": "indeterminate", "reason": "stopped short but the RAM marker changed (drive restart?)"}
        if not watchdog_ruled_out:
            return {"verdict": "indeterminate", "reason": "stopped short; loss of communication not excluded"}
        return {"verdict": "pulse_credited", "reason": "stopped short with alarm 0 and the RAM marker intact; W2 shows a "
                "move continues across a reset"}
    return {"verdict": "indeterminate", "reason": "move %s" % cls}


def owner_line(cid: str) -> str:
    """The one owner instruction of a cable or USB pull case."""
    what, hold = PULLS[cid]
    return "PULL NOW: %s, hold %d s, then reconnect" % (what, hold)


def move_s(steps: int, rpm: int, subdivision: int = 1000) -> float:
    """Nominal duration of a finite move without its ramps."""
    return abs(steps) / (rpm * subdivision / 60.0)


def link_bracket(rows) -> dict:
    """Controller-clock brackets of one link loss from timed request rows
    ``{ok, start_us, end_us}`` (``bench_alarms.read_window`` and the failed
    polls or stops of the operation records). Rows without times (refused
    before TX) carry no evidence. The loss began after the end of the last
    answered request before the first unanswered one, and by that request's
    end. The link was back after the start of the last unanswered request
    before the first later answer, and by that answer's end. Durations in ms:
    [shortest, longest]."""
    timed = sorted((r for r in rows or () if r.get("start_us") is not None and r.get("end_us") is not None),
                   key=lambda r: r["start_us"])
    out = {"lost": False, "returned": False, "bracketed": False, "loss_us": [None, None], "return_us": [None, None],
           "duration_ms": [None, None]}
    lost = next((r for r in timed if not r.get("ok")), None)
    if lost is None:
        return out
    before = [r["end_us"] for r in timed if r.get("ok") and r["start_us"] < lost["start_us"]]
    out.update(lost=True, loss_us=[max(before) if before else None, lost["end_us"]])
    back = next((r for r in timed if r.get("ok") and r["start_us"] > lost["start_us"]), None)
    if back is None:
        return out
    silent = max(r["start_us"] for r in timed if not r.get("ok") and r["start_us"] < back["start_us"])
    out.update(returned=True, return_us=[silent, back["end_us"]])
    loss, ret = out["loss_us"], out["return_us"]
    out["duration_ms"] = [round(max(0, ret[0] - loss[1]) / 1000.0, 1),
                          None if loss[0] is None else round((ret[1] - loss[0]) / 1000.0, 1)]
    out["bracketed"] = loss[0] is not None
    return out


def failure_rows(terminal: dict | None, keys=("failure_evidence", "stop_failure_evidence")) -> list:
    """Unanswered request rows from an operation record: each named evidence
    with TX accepted and no byte received. Evidence without a reply has
    ``earliest_us`` 0: the start is unknown (None), so ``link_bracket`` skips
    the row instead of ordering it before every timed read."""
    out = []
    for key in keys:
        e = (terminal or {}).get(key)
        if isinstance(e, dict) and e.get("tx_accepted") and e.get("received_length") == 0:
            out.append({"ok": False, "start_us": e.get("attempted_us") or e.get("earliest_us") or None,
                        "end_us": e.get("delivered_us") or e.get("latest_us"), "source": key})
    return out


def step5_action(eligible: bool, branch: str) -> str:
    """Prompt 16 step 5 after a failed stop, from the record's eligibility
    (``bench_alarms.stop_eligible``) and the fresh-read branch
    (``bench_alarms.fresh_branch``): 'release' (F2's sequence), 'stop_now'
    (one new stop fast at once), 'reconcile' (one new stop whose stopped report
    settles the conflict, then enable and a short move) or 'end' (unavailable or
    conflicting state)."""
    if branch == "moving":
        return "release" if eligible else "stop_now"
    if branch == "stopped":
        return "reconcile"
    return "end"


def ending_ok(drives: list, fields: list) -> tuple:
    """Every scenario drive stopped, enabled and alarm-free in the ending reads,
    and every recorded field restored without uncertainty."""
    if not drives:
        return False, "no ending reads"
    bad = [d["address"] for d in drives if not d.get("stopped") or d.get("alarm") or not d.get("enabled")]
    open_ = ["%d %s" % (f["drive"], f["key"]) for f in fields if not f.get("restored") or f.get("uncertain")]
    if bad or open_:
        return False, "ending: drives %s not stopped, enabled and alarm-free; fields not restored %s" % (bad, open_)
    return True, "ending: drives %s stopped, enabled, alarm-free; %d fields at the baseline" % (
        [d["address"] for d in drives], len(fields))


def link_verdict(missed: bool, bracket: dict | None, checks: list, note: str = "") -> tuple:
    """Drive-reported verdict of one pull: NOT RUN when it was missed; PASS
    when loss and return are bracketed and every named check holds."""
    if missed:
        return "NOT RUN", PULL_MISSED
    b = bracket or {}
    if not b.get("bracketed"):
        return "FAIL", "loss and return not bracketed: %s%s" % (b or None, note)
    reason = "loss %s us, return %s us, silent %s ms%s" % (b["loss_us"], b["return_us"], b["duration_ms"], note)
    failed = [name for name, ok in checks if not ok]
    return ("FAIL", reason + "; failed: " + "; ".join(failed)) if failed else ("PASS", reason)


def sent_verdict(missed: bool, counts: dict | None, planned: int, address: int = OWNER) -> tuple:
    """'sent': stop frames to ``address`` in raw traffic from the start to the
    return: the run's end stop once or not at all plus ``planned`` explicit
    stops, none resent."""
    if missed:
        return "NOT RUN", PULL_MISSED
    if counts is None:
        return "indeterminate", "no raw traffic window (start or return time missing)"
    normal, fast = counts.get("%d:normal" % address, 0), counts.get("%d:fast" % address, 0)
    reason = ("stop frames to drive %d from the start to the return: %d normal, %d fast; planned: the run's end stop "
              "once or not sent, %d explicit stop fast" % (address, normal, fast, planned))
    return ("PASS" if normal + fast <= 1 + planned else "FAIL"), reason


def f4_verdict(f4: dict | None, missed: bool) -> tuple:
    """Prompt 16 F4 per step 5. A confirmed explicit stop means the pull missed
    the window: NOT REPRODUCED (indeterminate)."""
    if missed:
        return "NOT RUN", PULL_MISSED
    if not f4:
        return "NOT RUN", "no explicit stop was sent"
    stop = f4.get("stop") or {}
    if stop.get("refused"):
        return "indeterminate", "explicit stop fast 4 refused before TX: %s" % stop["refused"]
    if stop.get("ok"):
        return "indeterminate", "NOT REPRODUCED: the explicit stop fast 4 was confirmed (the link was back)"
    action, r = f4.get("action"), f4.get("step5") or {}
    head = "stop %s/%s/%s, eligible %s, branch %s, action %s" % (stop.get("state"), stop.get("execution"),
                                                               stop.get("completion"), f4.get("eligible"),
                                                               f4.get("branch"), action)
    check = r.get("check_move") or {}
    if action == "release":
        ok = bool((r.get("release") or {}).get("ok")) and \
            (r.get("enable_refused") or {}).get("result") == "axis_conflict" and \
            (r.get("alarm_clear_refused") or {}).get("result") == "axis_conflict" and bool(r.get("stopped")) and \
            check.get("delta") == CHECK_STEPS
    elif action == "stop_now":
        ok = bool(r.get("stopped"))
    elif action == "reconcile":
        ok = bool(r.get("stopped")) and check.get("delta") == CHECK_STEPS
    elif action is None:
        return "indeterminate", head + ": step 5 not reached"
    else:
        return "indeterminate", head + ": drive 4 unavailable after the return; live work ended"
    detail = {k: r.get(k) for k in ("release", "creep_after_release", "enable_refused", "alarm_clear_refused",
                                    "stop_fast", "stopped", "enable", "check_move") if k in r}
    return ("PASS" if ok else "FAIL"), "%s; %s" % (head, detail)


def board_reset(before: dict | None, after: dict | None, tolerance_s: float = RESET_TOLERANCE_S):
    """Whether the controller restarted between two clock reads
    ``{now_us, host_s}``: its clock advanced less than the host clock by more
    than the tolerance. None when a read is missing."""
    values = [(x or {}).get(k) for x in (before, after) for k in ("now_us", "host_s")]
    if None in values:
        return None
    expected = before["now_us"] + (after["host_s"] - before["host_s"]) * 1e6
    return after["now_us"] < expected - tolerance_s * 1e6


def u1_verdicts(u1: dict, ending: tuple) -> dict:
    """U1 per level: drive-reported from the move outcome and the ending;
    controller-timestamped PASS on a continuous clock and an intact result."""
    if u1.get("missed"):
        reason = PULL_MISSED if u1.get("gone_host_s") else PULL_MISSED + " (COM13 stayed)"
        return {"drive-reported": ("NOT RUN", reason), "controller-timestamped": ("NOT RUN", reason)}
    outcome, (ok_end, end_reason) = u1.get("outcome") or {}, ending
    out = {"drive-reported": ("PASS" if outcome.get("class") == "completed" and ok_end else "FAIL",
                              "move %s; %s" % (outcome, end_reason))}
    reset, result = u1.get("reset"), u1.get("result") or {}
    port = "COM13 gone %s s after the owner line, back %s s later" % (u1.get("gone_after_s"), u1.get("back_after_s"))
    if reset is None:
        out["controller-timestamped"] = ("FAIL", "%s; controller clock not read after the reconnect" % port)
    elif reset:
        out["controller-timestamped"] = ("FAIL", "%s; the board restarted while USB was out (USB-powered, not case A): "
                                         "continuation and result retention not claimed" % port)
    elif not u1.get("inherited"):
        out["controller-timestamped"] = ("FAIL", "%s; no restart, but the move's terminal line was not delivered "
                                         "after the reconnect" % port)
    elif result.get("ok") and not result.get("pending"):
        out["controller-timestamped"] = ("PASS", "%s; no restart (clock continuous); result %s intact: %s/%s; "
                                         "terminal line delivered after the reconnect" % (
            port, u1.get("operation_id"), result.get("outcome"), result.get("completion")))
    else:
        out["controller-timestamped"] = ("FAIL", "%s; no restart, result not intact: %s" % (port, result))
    return out


# --------------------------------------------------------------------------
# Live state shared by the sessions of one case

class Live(velocity.Live):
    """One case on drive 4: the sessions share run, events, samples and snapshots."""

    def __init__(self, run, baseline, args):
        args.address = OWNER
        velocity.Live.__init__(self, None, run, baseline, args, args.timeout)
        self.facts = _facts()
        self.detail = {}
        self.timeline = []

    def mark(self, event, **fields):
        self.timeline.append(dict(event=event, host_s=round(time.time(), 3), **fields))

    def stats(self):
        return self.console.command("stats", timeout_s=self.timeout).get(FRAME_COUNTER)


def session(folder: records.RunFolder, label: str, live: Live, work, *, after_snapshot=True, debug=None, stop=None,
            inherit=()):
    """One console session of the case; ``work(console)`` runs inside it.
    The first session's files are the run folder's session files. ``stop``
    (default ``prepared_stop``) runs once if the work raises. ``inherit``
    names operations an earlier session left running (run_recorded)."""
    first = label == "session"
    paths = dict(summary=folder / ("summary.json" if first else label + "_summary.json"),
                 jsonl=folder / ("session.jsonl" if first else label + ".jsonl"),
                 console=folder / ("console.log" if first else label + "_console.log"))

    def run(console, record):
        live.console = console
        try:
            work(console)
        except BaseException:
            if console.synchronized:
                (stop or prepared_stop)(live)
            raise
        record["workload_verified"] = True

    summary = run_recorded(port=live.args.port, scenario="link-loss", inputs={"case": live.args.case, "session": label},
                        run=run, address=OWNER, timeout_s=live.timeout, firmware=live.args.firmware, refresh=False,
                        debug=debug, paths=paths, after_snapshot=after_snapshot, inherit=inherit,
                        max_records=200000, max_bytes=64 * 1024 * 1024, **getattr(live, "transport", {}))
    live.port_closed = summary["port_closed"]
    return summary


def prepared_stop(live):
    try:
        return live.call("stop", stop_policy="fast", address=OWNER)
    except Exception as error:  # A failed prepared stop is recorded; it is never retried here.
        live.mark("prepared stop failed", error=str(error))
        return {"ok": False}


def wait_port(port: str, present: bool, limit_s: float) -> float:
    """Seconds until the board's port is (or is no longer) enumerated."""
    from serial.tools import list_ports  # pyserial is needed only on the bench host.
    began = time.monotonic()
    serial_number = records.FIXTURE["board"]["serial"]
    while time.monotonic() - began < limit_s:
        found = any(p.device == port and (p.serial_number or "").upper() == serial_number for p in list_ports.comports())
        if found == present:
            return time.monotonic() - began
        time.sleep(0.05)
    raise probe.BenchError("%s did not %s within %.0f s" % (port, "return" if present else "disappear", limit_s))


def rts_reset(live) -> dict:
    """Controller reset: DTR low, RTS high for 150 ms on a new handle (bench_stress)."""
    import serial  # pyserial is needed only on the bench host.
    port = serial.Serial()
    port.port, port.baudrate = live.args.port, 115200
    port.dtr, port.rts = False, True
    t0 = time.time()
    port.open()
    time.sleep(0.15)
    port.rts = False
    time.sleep(0.05)
    try:
        port.close()
    except serial.SerialException:
        pass
    live.mark("rts reset", at=round(t0, 3))
    time.sleep(0.5)  # The port drops while the chip re-enumerates.
    back = wait_port(live.args.port, True, 15.0)
    time.sleep(2.0)  # Boot banner and console start (bench_stress waits 3 s).
    return {"reset_host_s": round(t0, 3), "port_back_s": round(back, 2)}


def reflash(live) -> dict:
    """The prepared esptool command of the running image (G2); its log stays in the folder."""
    flash = Path(live.args.flash_dir)
    files = {"0x0000": flash / "bootloader.bin", "0x8000": flash / "partitions.bin", "0xe000": flash / "boot_app0.bin",
             "0x10000": flash / live.args.firmware.name}
    command = [live.args.esptool, "--chip", "esp32s3", "--port", live.args.port, "--baud", "921600",
               "--before", "default-reset", "--after", "hard-reset", "write-flash", "-z", "--flash-mode", "dio",
               "--flash-freq", "80m", "--flash-size", "detect"]
    for offset, path in files.items():
        command += [offset, str(path)]
    t0 = time.time()
    live.mark("reflash start", command=command)
    with open(live.run.folder / "reflash.log", "w", encoding="utf-8") as log:
        code = subprocess.call(command, stdout=log, stderr=subprocess.STDOUT, timeout=180)
    done = time.time()
    live.mark("reflash end", code=code)
    back = wait_port(live.args.port, True, 30.0)
    time.sleep(1.0)
    return {"command": command, "code": code, "flash_s": round(done - t0, 2), "start_host_s": round(t0, 3),
            "port_back_s": round(back, 2)}


# --------------------------------------------------------------------------
# Steps inside a session

def baseline_before(live, console):
    _preflight(console, live.run, live.timeout)
    declarations = records.check_declarations(console, timeout_s=live.timeout)
    before = {a: records.read_drive(console, a, ("io", "state", "config"), select=False, timeout_s=live.timeout)
              for a in DRIVES}
    diff = records.diff_fields(live.baseline, {a: records.raws_from(r) for a, r in before.items()}, ("io",))
    live.run.folder.write_json("baseline_before.json", {
        "declarations": declarations, "diff": diff,
        "drives": {str(a): {k: {x: e.get(x) for x in ("command", "operation_id", "raw", "error")} for k, e in r.items()}
                   for a, r in before.items()}})
    if declarations["verdict"] != "PASS" or any(d["status"] != "equal" for d in diff):
        raise probe.BenchError("I/O words differ from the baseline or declarations disagree; no write")


def interlock(live, label):
    check = records.before_flash_check(live.console, timeout_s=live.timeout)
    live.detail.setdefault("interlock", {})[label] = check
    if check["verdict"] != "PASS":
        raise probe.BenchError("before_flash_check %s: %s" % (label, [r["problems"] for r in check["rows"]]))
    return check


def state(live, address=OWNER):
    return live.read_state(address)


def start_move(live, steps, rpm):
    """Selected drive 4: config, profile snapshot, pre-start reads, one move."""
    stops.motion_ready(live)
    stops.pre_start(live)
    before = live.samples[-1] if live.samples else None
    handle = live.console.begin("move-relative", move_args=(str(steps), "steps", "native", str(rpm), "configured"),
                                address=OWNER, timeout_s=max(live.timeout, steps / (rpm * 1000 / 60) + 10))
    live.mark("move begin", steps=steps, rpm=rpm, accepted=handle.accepted, operation_id=handle.operation_id)
    if not handle.accepted:
        raise probe.BenchError("move refused: %s" % live.console.wait(handle).get("result"))
    return handle, before


def start_velocity(live, duration_ms=CELL_MS, words=JOG):
    """Velocity through a one-run cell (D6); the run stages ``words`` as 0x001D/3
    (default the baseline JOG words)."""
    rpm, acc, dec = words
    velocity.qualify_velocity(live, negative=False)
    sub = records.baseline_field(live.baseline, OWNER, "drive.subdivision")["value"]
    live.checked("velocity-limits", host_args=velocity.cell_tokens(rpm, acc, dec, sub, duration_ms, "normal"))
    stops.pre_start(live)
    before = live.samples[-1] if live.samples else None
    handle = live.console.begin("velocity", velocity_args=(str(rpm), "rpm", "native", str(duration_ms), "configured", "normal"),
                                address=OWNER, timeout_s=max(live.timeout, duration_ms / 1000 + 8))
    live.mark("velocity begin", accepted=handle.accepted, operation_id=handle.operation_id)
    if not handle.accepted:
        raise probe.BenchError("velocity refused: %s" % live.console.wait(handle).get("result"))
    return handle, before


def set_inputs(live, value_of):
    """X3 first, then X0-X2 (ASSIGN facts), each read back."""
    for terminal in ("x3", "x0", "x1", "x2"):
        velocity.write_field(live, "io." + terminal, value_of(terminal))


def soft_setup(live):
    """Auxiliary 7 and the pairs +-SOFT_LIMIT while 0x0018 reads 0 (prompt 11)."""
    live.checked("read-config", address=OWNER)
    h = live.checked("home-read", address=OWNER)["homing_parameters"]
    if h["raw_auxiliary"] != 7:
        limits.setting(live, "homing.auxiliary", 7)
    limits.setting(live, "drive.positive-limit", [SOFT_LIMIT >> 16, SOFT_LIMIT & 0xFFFF])
    negative = (-SOFT_LIMIT) & 0xFFFFFFFF
    limits.setting(live, "drive.negative-limit", [negative >> 16, negative & 0xFFFF])


def home(live, words, *, soft_limits):
    """One home with the stated facts; returns the terminal row."""
    limits.homed_low(live)
    live.checked("read-config", address=OWNER)
    live.checked("read-state", address=OWNER)
    live.checked("home-read", address=OWNER)
    facts = HOME_FACTS + (("reference", "soft-limits") if soft_limits else ())
    live.checked("home-qualification-install", host_args=(*words, *facts))
    return live.console.begin("home", home_args=(*words, "zero"), address=OWNER, timeout_s=max(live.timeout, 40))


def bind(live):
    """Disable if enabled, home 35 (120/60/100), driver read, the enable route (prompt 11)."""
    out = {"unbind": limits.unbind(live)}
    handle = home(live, HOME35, soft_limits=True)
    t = live.console.wait(handle, release=True)
    out["home"] = {k: t.get(k) for k in ("ok", "outcome", "completion", "uncertain")}
    s = limits.soft_state(live)
    if not t.get("ok") or not s or not s["homed"]:
        raise probe.BenchError("home 35 did not complete with HOMED: %s" % out["home"])
    live.checked("read-config", address=OWNER)
    live.checked("driver", driver_args=("read",), address=OWNER)
    out["enable"] = limits.setting(live, "drive.soft-limit", 1)
    live.checked("read-config", address=OWNER)
    out["axis"] = limits.axis_limits(live)
    return out


def restore_homing_words(live) -> dict:
    """home 24 120 60 100 stages the baseline homing words; the search is stopped
    at once (no origin edge is wanted). Read back with `home read`."""
    out = {}
    handle = home(live, HOME24, soft_limits=False)
    if not handle.accepted:
        raise probe.BenchError("home 24 refused: %s" % live.console.wait(handle).get("result"))
    began = time.monotonic()
    while time.monotonic() - began < 3.0:  # Until the trigger is on the wire (RUNNING) or the home ends.
        s = state(live)
        if handle.terminal is not None or (s and s["motion"] & RUNNING):
            break
    out["stop"] = prepared_stop(live).get("outcome")
    t = live.console.wait(handle, release=True)
    out["home"] = {k: t.get(k) for k in ("ok", "outcome", "completion", "status")}
    live.checked("read-config", address=OWNER)
    h = live.checked("home-read", address=OWNER)["homing_parameters"]
    out["words"] = [h["raw_method"], h["raw_search_speed"], h["raw_return_speed"], h["raw_ramp_time"], *h["raw_offset_words"]]
    out["stopped"] = probe.drive_reported_stopped(probe.observe_stopped(live.console, address=OWNER, timeout_s=live.timeout))
    return out


def raw_refusals(live, commands) -> list:
    """Console lines outside the harness grammar (the withdrawn marker route),
    through bench_stress's identity-checked raw console: `stats` runner frames
    before and after each line."""
    import bench_stress
    console = bench_stress.Console(live.args.port, live.run.folder.path)
    out = []
    try:
        console.pump(0.5)
        for name, line in commands:
            before = console.send("stats", 2.0).get(FRAME_COUNTER)
            reply = console.send(line, 2.0)
            after = console.send("stats", 2.0).get(FRAME_COUNTER)
            out.append({"name": name, "line": line, "ok": reply.get("ok"), "result": reply.get("result"),
                        "reason": reply.get("reason"), "frames": [before, after], "reply": reply})
    finally:
        console.close()
        with open(live.run.folder / "raw_console.log", "w", encoding="utf-8") as log:
            for when, text in console.ring:
                log.write("%.3f %s\n" % (when, text))
    return out


def post_boot(live):
    """After a reset or reflash: select drive 4 (no traffic), probe, read state."""
    records.use_drive(live.console, OWNER, timeout_s=live.timeout)
    live.checked("probe", address=OWNER)
    return state(live)


def sample_until_stopped(live, limit_s):
    out = []
    began = time.monotonic()
    while time.monotonic() - began < limit_s:
        s = state(live)
        out.append(s)
        if s and not s["motion"] & RUNNING and not s["speed"]:
            break
        time.sleep(0.25)
    return out


# --------------------------------------------------------------------------
# Owner pull steps (L1-L4, U1)

def announce(live, text):
    """One line for the owner (stdout, flushed) and the timeline."""
    print(text, flush=True)
    live.mark("owner line", line=text)


def read_row(live, address=OWNER):
    """One read state: (reply, sample, timed row for ``link_bracket``)."""
    reply, s = alarms.read_raw(live, address)
    return reply, s, dict(alarms.read_window(reply), address=address, host_s=round(time.time(), 3))


def wait_running(live, handle, addresses, rows, limit_s=10.0) -> bool:
    """Read state until every address reports RUNNING (the start is on the wire
    and every start resolved), the operation ends or ``limit_s``. Replies
    'busy' (a group start sequence) are skipped."""
    seen, n = set(), 0
    began = time.monotonic()
    while time.monotonic() - began < limit_s and handle.terminal is None:
        address = addresses[n % len(addresses)]
        n += 1
        reply, s, row = read_row(live, address)
        if reply.get("result") != "busy":
            rows.append(row)
            if not reply.get("ok"):
                return False
            if s and s["motion"] & RUNNING:
                seen.add(address)
            if seen >= set(addresses):
                return True
        time.sleep(0.05)
    return False


def watch_loss(live, handle, rows, addresses=(OWNER,), limit_s=LOSS_LIMIT_S) -> str:
    """Read state every POLL_S (addresses in turn) until the first unanswered
    read ('lost'), the operation's terminal ('lost' when it failed, else
    'missed') or ``limit_s`` ('missed'). No recover while the operation runs:
    it would cancel a finite move locally and is refused during velocity."""
    n = 0
    began = time.monotonic()
    while time.monotonic() - began < limit_s:
        if handle.terminal is not None:
            return "missed" if handle.terminal.get("ok") else "lost"
        address = addresses[n % len(addresses)]
        n += 1
        reply, _, row = read_row(live, address)
        if reply.get("result") != "busy":
            rows.append(row)
            if not reply.get("ok"):
                live.mark("first unanswered read", address=address, result=reply.get("result"),
                          start_us=row["start_us"], end_us=row["end_us"])
                return "lost"
        time.sleep(POLL_S)
    return "missed"


def wait_return(live, rows, cid, address=OWNER):
    """After the operation's terminal: one explicit recover before each read
    state, every POLL_S, until a read is answered or RETURN_LIMIT_S. Raises
    when the link does not return (the session's prepared stop follows)."""
    what, hold = PULLS[cid]
    recoveries = live.detail.setdefault("recoveries", [])
    reminded = False
    began = time.monotonic()
    while time.monotonic() - began < RETURN_LIMIT_S:
        recoveries.append(alarms.recover(live))
        reply, s, row = read_row(live, address)
        rows.append(row)
        if reply.get("ok"):
            live.mark("first answered read", address=address, start_us=row["start_us"], end_us=row["end_us"])
            return s
        if not reminded and time.monotonic() - began > hold + 10:
            announce(live, "RECONNECT NOW: %s (no reply yet)" % what)
            reminded = True
        time.sleep(POLL_S)
    raise probe.BenchError("no reply from drive %d within %.0f s; the link did not return" % (address, RETURN_LIMIT_S))


def explicit_stop(live) -> dict:
    """F4: one explicit stop fast 4 while the plug is out. With recovery needed
    it is held, one recovery runs and it is sent once. The record is kept
    (not released) for step 5."""
    handle = live.console.begin("stop", stop_policy="fast", address=OWNER, timeout_s=max(live.timeout, 10))
    if not handle.accepted:
        return {"stop": {"refused": live.console.wait(handle).get("result")}, "stop_id": None, "terminal": None}
    t = live.console.wait(handle)
    live.mark("explicit stop", ok=t.get("ok"), operation_id=handle.operation_id, execution=t.get("execution"))
    return {"stop": alarms.slim_terminal(t), "stop_id": handle.operation_id, "terminal": t}


def fresh_reads(live) -> list:
    """Two fresh reads of drive 4, 0.2 s apart (step 5's branch)."""
    first = alarms.read_raw(live)[1]
    time.sleep(0.2)
    return [first, alarms.read_raw(live)[1]]


def enable_if_released(live):
    """The documented enable after a stopped report, only when RELEASED."""
    s = state(live)
    if not s or not s["motion"] & RELEASED:
        return None
    out = alarms.pick(live.call("enable", address=OWNER), ("ok", "outcome", "result"))
    time.sleep(1.1)  # The drive's 1 s post-enable wait.
    return out


def step5(live, f4, fresh, branch) -> dict:
    """F4 after the return (prompt 16 step 5): the explicit stop's record and
    two fresh reads choose the action. A confirmed stop needs none. Updates
    ``f4`` in place, so a raise leaves the steps reached for the verdict."""
    stop = f4.get("stop") or {}
    out = f4
    out.update(fresh=[s and {k: s[k] for k in ("motion", "speed", "position_words")} for s in fresh], branch=branch)
    if stop.get("ok"):
        out["action"] = "none"
        live.call("release", operation_id=f4["stop_id"])
        if branch == "moving":  # Not expected after a confirmed stop: the prepared stop at once.
            out["stop_fast"] = prepared_stop(live).get("outcome")
        return out
    out["eligible"] = alarms.stop_eligible(stop, OWNER)
    out["action"] = action = step5_action(out["eligible"], branch)
    if action == "end":
        raise probe.BenchError("drive 4 state %s after the return; live work ends" % branch)
    trial = {"stop_id": f4.get("stop_id"), "branch": branch}
    if action == "release":
        out["step5"] = alarms.release_sequence(live, trial)
        return out
    out["step5"] = r = alarms.stop_branch(live, trial)
    r["enable"] = enable_if_released(live)
    if action == "reconcile":
        r["check_move"] = alarms.check_move(live, CHECK_STEPS)
    return out


def jog_words(live) -> list:
    v = live.checked("velocity-read", address=OWNER)["velocity_parameters"]
    return [v["raw_speed"], v["raw_acceleration_time"], v["raw_deceleration_time"]]


def restore_jog(live) -> dict:
    """JOG words back to the baseline after the LINK_RPM run. The snapshot
    restore needs the binding of its velocity read, which a recovery replaces,
    and `velocity jog set` admits at most 60 rpm; a short run at the baseline
    words (one-run cell) writes them. Read back with `velocity read`."""
    out = {"before": jog_words(live)}
    if out["before"] != list(JOG):
        handle, _ = start_velocity(live, JOG_RESTORE_MS, JOG)
        t = live.console.wait(handle, release=True)
        out["run"] = {k: t.get(k) for k in ("ok", "outcome", "completion", "stop_completion")}
        out["stopped"] = probe.drive_reported_stopped(probe.observe_stopped(live.console, address=OWNER,
                                                                            timeout_s=live.timeout))
    out["after"] = jog_words(live)
    return out


def stop_counts(folder, window):
    """Stop frames per address and policy in the raw traffic of console.log
    inside the controller-time window, or None without a window."""
    path = folder / "console.log"
    if not window or None in window or not path.exists():
        return None
    return alarms.stop_frames(path.read_text(encoding="utf-8", errors="replace").splitlines(), *window)


def clock(live) -> dict:
    """Controller clock (``bench`` now_us) with the host time of the read."""
    return {"now_us": live.view().get("now_us"), "host_s": round(time.time(), 3)}


def group_begin(live, steps, rpm):
    """group set 1 2 4, group read state, a read of each member, then the group
    move (staged, on-failure stop fast). A refusal is recorded as the L4
    precondition and returns None; nothing moved."""
    d = live.detail
    for name, kwargs in (("group-set", {"host_args": tuple(str(a) for a in DRIVES)}), ("group-read-state", {})):
        reply = live.call(name, timeout_s=max(live.timeout, 10), **kwargs)
        if not reply.get("ok"):
            d["refused"] = dict(command=name, **alarms.pick(reply, ("result", "reason", "outcome")))
            return None
    d["before"] = {str(a): state(live, a) for a in DRIVES}
    handle = live.console.begin("group-move", host_args=("relative", str(steps), "steps", "native", str(rpm),
                                                         "configured", "start", "staged", "on-failure", "stop", "fast"),
                                timeout_s=max(live.timeout, move_s(steps, rpm) + 15))
    live.mark("group move begin", accepted=handle.accepted, operation_id=handle.operation_id)
    if not handle.accepted:
        d["refused"] = dict(command="group-move", **alarms.pick(live.console.wait(handle), ("result", "reason", "outcome")))
        return None
    return handle


def group_summary(t: dict) -> dict:
    keys = ("address", "operation_id", "start", "state", "outcome", "status", "detail", "execution", "completion",
            "stage", "start_tx_end_us", "failure_evidence", "stop_operation_id", "stop_execution", "stop_completion")
    out = {k: t.get(k) for k in ("ok", "state", "outcome", "status", "detail", "start_tx_spread_us",
                                 "running_bound_spread_us")}
    out["members"] = [{k: m.get(k) for k in keys} for m in t.get("members") or [] if isinstance(m, dict)]
    return out


def members_until_stopped(live, addresses, limit_s) -> dict:
    """Read state of every address in turn until each reports stopped (RUNNING
    clear, speed 0) or ``limit_s``."""
    out = {a: [] for a in addresses}
    began = time.monotonic()
    while time.monotonic() - began < limit_s:
        for a in addresses:
            out[a].append(state(live, a))
        if all(s and not s["motion"] & RUNNING and not s["speed"] for s in (out[a][-1] for a in addresses)):
            break
        time.sleep(0.25)
    return out


# --------------------------------------------------------------------------
# Cases

def case_r0(folder, live):
    d = live.detail

    def work(console):
        baseline_before(live, console)
        records.use_drive(console, OWNER, timeout_s=live.timeout)
        steps, rpm = MOVES["R0"]
        handle, before = start_move(live, steps, rpm)
        t = console.wait(handle, release=True)
        after = state(live)
        d["move"] = {"ok": t.get("ok"), "outcome": t.get("outcome"), "completion": t.get("completion"),
                     "travel": None if not before or not after else position(after) - position(before)}
        d["velocity_limits"] = {k: console.command("velocity-limits", host_args=(), timeout_s=live.timeout).get(k)
                                for k in ("source", "max_rpm", "poll_ms", "stop_budget_ms")}
        _stop_restore(console, live, live.run, live.plan, live.timeout, owner=OWNER)
        _finish(console, live.run, live.timeout)

    session(folder, "session", live, work)
    d["refusals"] = raw_refusals(live, (("marker read", "persistence marker read"),
                                        ("factory restore begin", "persistence begin factory-restore")))
    move = d.get("move") or {}
    live.run.verdict("R0", "drive-reported", "PASS" if move.get("ok") and move.get("travel") in range(MOVES["R0"][0] - 2, MOVES["R0"][0] + 3)
                     else "FAIL", "move %s" % move, ["link.json"])
    r = d.get("refusals") or []
    sent = refusals_pass(r)
    live.run.verdict("R0", "sent", "PASS" if sent else "FAIL", "refusals %s; limits %s" % (
        [(x["name"], x["result"], x["reason"], x["frames"]) for x in r], d.get("velocity_limits")), ["link.json"])


def case_rv(folder, live):
    d = live.detail

    def emergency_stop(live):
        # An unconfirmed automatic stop or cleanup write cannot be replayed.
        if "run" not in d and not live.run.hold_selection:
            prepared_stop(live)

    def work(console):
        baseline_before(live, console)
        records.use_drive(console, OWNER, timeout_s=live.timeout)
        if velocity.velocity_snapshot(live, pin=True) != list(JOG):
            raise probe.BenchError("RV velocity words differ from baseline")
        velocity.qualify_velocity(live, negative=False)
        stops.pre_start(live)
        handle = console.begin("velocity", velocity_args=("60", "rpm", "native", "1000", "configured", "normal"),
                               address=OWNER, timeout_s=max(live.timeout, 10))
        if not handle.accepted:
            raise probe.BenchError("velocity refused: %s" % console.wait(handle).get("result"))
        console.sleep(0.4)
        frames = live.stats()
        wiring = console.command("wiring", timeout_s=live.timeout)
        reply = console.command("recover", timeout_s=live.timeout)
        d["recover"] = {"ok": reply.get("ok"), "result": reply.get("result"), "frames": [frames, live.stats()],
                        "generation": [wiring.get("generation"), console.command("wiring", timeout_s=live.timeout).get("generation")]}
        t = console.wait(handle, release=True)
        d["run"] = {k: t.get(k) for k in ("ok", "outcome", "execution", "completion", "needs_stop", "stop_execution",
                                          "stop_completion", "stop_outcome")}
        d["after"] = state(live)
        if t.get("ok") is not True or t.get("stop_completion") != "observed":
            raise probe.BenchError("RV velocity or stop unconfirmed")
        _stop_restore(console, live, live.run, live.plan, live.timeout, owner=OWNER, velocity_layout=True)
        _finish(console, live.run, live.timeout)

    session(folder, "session", live, work, stop=emergency_stop)
    rec, run = d.get("recover") or {}, d.get("run") or {}
    # The run's own 50 ms polls continue around the call, so the runner frame
    # count is no witness here; a recovery would bump the binding generation.
    sent = rec.get("result") == "busy" and rec.get("ok") is False and len(set(rec.get("generation") or [1, 2])) == 1
    live.run.verdict("RV", "sent", "PASS" if sent else "FAIL", "recover %s" % rec, ["link.json"])
    drive = run.get("ok") and run.get("stop_completion") == "observed" and d.get("after") and not d["after"]["motion"] & RUNNING
    live.run.verdict("RV", "drive-reported", "PASS" if drive else "FAIL", "run %s" % run, ["link.json"])


def case_h1(folder, live):
    d = live.detail

    def work(console):
        baseline_before(live, console)
        records.use_drive(console, OWNER, timeout_s=live.timeout)
        d["drv_before"] = {k: console.command("drv", timeout_s=live.timeout).get(k)
                           for k in ("output_blocked", "output_short_writes", "input_dropped", "usb_stall")}
        steps, rpm = MOVES["H1"]
        handle, before = start_move(live, steps, rpm)
        live.mark("pause reads", seconds=10)
        time.sleep(10.0)  # No read of the port: the board's output backs up.
        live.mark("resume reads")
        t = console.wait(handle, release=True)
        after = state(live)
        d["move"] = {"ok": t.get("ok"), "outcome": t.get("outcome"), "completion": t.get("completion"),
                     "travel": None if not before or not after else position(after) - position(before)}
        d["drv_after"] = {k: console.command("drv", timeout_s=live.timeout).get(k)
                          for k in ("output_blocked", "output_short_writes", "input_dropped", "usb_stall")}
        _stop_restore(console, live, live.run, live.plan, live.timeout, owner=OWNER)
        _finish(console, live.run, live.timeout)

    session(folder, "session", live, work, debug="raw")
    move = d.get("move") or {}
    live.run.verdict("H1", "drive-reported", "PASS" if move.get("ok") and abs((move.get("travel") or 0) - MOVES["H1"][0]) <= 2
                     else "FAIL", "move %s" % move, ["link.json"])
    live.run.verdict("H1", "controller-timestamped", "PASS" if d.get("drv_after") else "FAIL",
                     "drv before %s after %s" % (d.get("drv_before"), d.get("drv_after")), ["link.json"])


CHILD = r'''
import sys
sys.path.insert(0, %(scripts)r)
import bench_link as link
link.child_velocity(%(folder)r, %(args)r)
'''


def child_velocity(folder_path, argv):
    """H2 child: one session that starts the velocity run, writes a marker and waits to be killed."""
    args = arguments(argv)
    folder = records.RunFolder.from_path(folder_path)
    run = _Run(json.loads((folder / "scenario.json").read_text(encoding="utf-8")), folder)
    live = Live(run, records.load_baseline(), args)

    def work(console):
        records.use_drive(console, OWNER, timeout_s=live.timeout)
        handle, before = start_velocity(live)
        (folder / "child_started.json").write_text(json.dumps({"operation_id": handle.operation_id, "before": before,
                                                               "host_s": time.time()}), encoding="utf-8")
        time.sleep(60)  # Killed before this ends.

    session(folder, "child", live, work, after_snapshot=False)


def case_h2(folder, live):
    d = live.detail

    def setup(console):
        baseline_before(live, console)
        interlock(live, "before")

    session(folder, "session", live, setup)
    code = CHILD % {"scripts": str(Path(__file__).resolve().parent), "folder": str(folder.path),
                    "args": sys.argv[1:]}
    child = subprocess.Popen([sys.executable, "-c", code])
    marker = folder / "child_started.json"
    began = time.monotonic()
    while not marker.exists() and time.monotonic() - began < 60 and child.poll() is None:
        time.sleep(0.05)
    if not marker.exists():
        child.kill()
        raise probe.BenchError("H2 child did not start the run (exit %s)" % child.poll())
    started = json.loads(marker.read_text(encoding="utf-8"))
    time.sleep(1.5)
    child.kill()
    killed = time.time()
    child.wait(10)
    live.mark("child killed", at=round(killed, 3), after_start_s=round(killed - started["host_s"], 2))
    d["started"] = started
    time.sleep(max(0.0, started["host_s"] + CELL_MS / 1000 + 7.0 - time.time()))  # Past the run's end and budget.

    def after(console):
        records.use_drive(console, OWNER, timeout_s=live.timeout)
        result = console.command("result", operation_id=started["operation_id"], timeout_s=live.timeout)
        d["run"] = {k: result.get(k) for k in ("ok", "pending", "outcome", "execution", "completion", "needs_stop",
                                               "stop_execution", "stop_completion", "stop_outcome", "steps_sent")}
        d["after"] = state(live)
        _stop_restore(console, live, live.run, live.plan, live.timeout, owner=OWNER)
        _finish(console, live.run, live.timeout)

    session(folder, "after", live, after)
    run, s = d.get("run") or {}, d.get("after")
    live.run.verdict("H2", "drive-reported", "PASS" if s and not s["motion"] & RUNNING and not s["speed"] and
                     run.get("stop_completion") == "observed" else "FAIL", "run %s; after %s" % (run, s), ["link.json"])
    live.run.verdict("H2", "sent", "PASS" if run.get("stop_execution") == "acknowledged" else "FAIL",
                     "stop execution %s (one FC06; the run never resends)" % run.get("stop_execution"), ["link.json"])


def case_w1(folder, live, windows):
    d = live.detail
    d["windows"] = []

    def setup(console):
        baseline_before(live, console)
        records.use_drive(console, OWNER, timeout_s=live.timeout)
        soft_setup(live)

    session(folder, "session", live, setup)
    for n, window in enumerate(windows):
        row = {"window_s": window}
        d["windows"].append(row)

        def start(console, row=row):
            records.use_drive(console, OWNER, timeout_s=live.timeout)
            interlock(live, "w1_%d" % window)
            row["bind"] = bind(live)
            handle, before = start_velocity(live)
            row["before"] = before
            row["start_host_s"] = time.time()
            time.sleep(RESET_AFTER_S)

        session(folder, "start_%d" % n, live, start, after_snapshot=False)
        row["reset"] = rts_reset(live)
        time.sleep(max(0.0, row["reset"]["reset_host_s"] + window - time.time()))

        def end(console, row=row):
            row["end_host_s"] = time.time()
            s = post_boot(live)
            row["answer"] = watchdog_answer(window, s, row.get("before"))
            row["stop"] = prepared_stop(live).get("outcome")
            row["stopped"] = probe.drive_reported_stopped(probe.observe_stopped(console, address=OWNER, timeout_s=live.timeout))
            row["after"] = state(live)

        session(folder, "end_%d" % n, live, end)

    def restore(console):
        records.use_drive(console, OWNER, timeout_s=live.timeout)
        d["unbind"] = limits.unbind(live)
        try:  # A refused or failed staging still lets the plan restore every other field.
            d["homing_words"] = restore_homing_words(live)
        except probe.BenchError as error:
            d["homing_words"] = {"error": str(error)}
            live.run.deviations.append("homing words not restored: %s" % error)
            prepared_stop(live)
        _stop_restore(console, live, live.run, live.plan, live.timeout, owner=OWNER)
        _finish(console, live.run, live.timeout)

    session(folder, "restore", live, restore)
    words = (d.get("homing_words") or {}).get("words")
    live.run.field({"drive": OWNER, "key": "homing.method", "index": None},
                   baseline=24, ending=words[0] if words else None, restored=bool(words) and words[0] == 24,
                   reason="home 35 staged 35/120/60/100/0/0 for the soft-limit bound; home 24 120 60 100 staged the "
                          "baseline words back (search stopped at once); read back %s" % words)
    notes, ok = [], bool(d["windows"])
    for row in d["windows"]:
        a = row.get("answer") or {}
        ok = ok and a.get("answer") in ("running", "stopped", "stopped_at_soft_limit") and row.get("stopped")
        notes.append("%s s: %s, travel %s (motion %s, alarm %s)" % (row["window_s"], a.get("answer"), a.get("travel"),
                                                                  a.get("motion"), a.get("alarm")))
    live.run.verdict("W1", "drive-reported", "PASS" if ok else "FAIL", "; ".join(notes), ["link.json"])


def reset_move_case(folder, live, cid, *, inputs=False, flash=False):
    """W2, G1, G2: a finite move across a reset or reflash."""
    d = live.detail
    steps, rpm = MOVES[cid]

    def start(console):
        baseline_before(live, console)
        records.use_drive(console, OWNER, timeout_s=live.timeout)
        if inputs:
            set_inputs(live, lambda t: STOP_INPUT)
        interlock(live, "before")
        handle, before = start_move(live, steps, rpm)
        d["before"] = before
        d["start_host_s"] = time.time()
        time.sleep(3.0 if cid == "W2" else RESET_AFTER_S)

    session(folder, "session", live, start, after_snapshot=False)
    d["fault"] = reflash(live) if flash else rts_reset(live)

    def after(console):
        d["first"] = post_boot(live)
        d["first_host_s"] = time.time()
        d["samples"] = [d["first"]] + sample_until_stopped(live, steps / (rpm * 1000 / 60) + 10)
        io = live.checked("io", driver_args=("read",), address=OWNER)["observation"]["raw"]
        d["io_marker"] = io
        _stop_restore(console, live, live.run, live.plan, live.timeout, owner=OWNER)
        _finish(console, live.run, live.timeout)

    session(folder, "after", live, after)
    outcome = move_outcome(position(d.get("before")), steps, d.get("samples") or [])
    d["outcome"] = outcome
    if cid == "W2":
        live.run.verdict(cid, "drive-reported", "PASS" if outcome["class"] == "completed" else "FAIL",
                         "%s; first read %.1f s after the fault" % (outcome, d["first_host_s"] - d["fault"].get(
                             "reset_host_s", d["fault"].get("start_host_s", 0))), ["link.json"])
        return
    marker = d.get("io_marker") == [0, STOP_INPUT, STOP_INPUT, STOP_INPUT, STOP_INPUT, 0, 0, 0, 0] or \
        (isinstance(d.get("io_marker"), list) and d["io_marker"][1:5] == [STOP_INPUT] * 4)
    credit = pulse_credit(outcome, marker, watchdog_ruled_out=True)
    d["credit"] = credit
    verdict = "PASS" if credit["verdict"] in ("no_pulse_detected", "pulse_credited") else "indeterminate"
    live.run.verdict(cid, "drive-reported", verdict, "%s: %s; %s; I/O marker %s" % (
        credit["verdict"], credit["reason"], outcome, d.get("io_marker")), ["link.json"])


def case_pr(folder, live):
    """Profile words back to the baseline on 1, 2, 4 (stage route, read back).
    A stress run leaves `debug raw` on and its last profile session open (it
    never restores profiles); both are cleared first, with no bus traffic."""
    def work(console):
        console.command("debug", host_args=("off",), timeout_s=live.timeout)
        console.command("motion-profile", host_args=("forget",), timeout_s=live.timeout)
        baseline_before(live, console)
        _stop_restore(console, live, live.run, live.plan, live.timeout, owner=OWNER)
        _finish(console, live.run, live.timeout)

    session(folder, "session", live, work)
    # One stage step per drive writes and compares the whole 0x0021/5 window.
    fields = [f for f in live.run.fields.values() if f["key"].startswith("profile.")]
    ok = sorted(f["drive"] for f in fields) == sorted(DRIVES) and all(f["restored"] and not f["uncertain"] for f in fields)
    live.run.verdict("PR", "read back", "PASS" if ok else "FAIL",
                     "; ".join("%d %s %s" % (f["drive"], f["key"], f["ending"]) for f in fields), ["link.json"])


def case_w3(folder, live):
    d = live.detail

    def start(console):
        baseline_before(live, console)
        records.use_drive(console, OWNER, timeout_s=live.timeout)
        interlock(live, "before")
        d["before"] = state(live)

    session(folder, "session", live, start, after_snapshot=False)
    d["fault"] = rts_reset(live)

    def after(console):
        records.use_drive(console, OWNER, timeout_s=live.timeout)
        frames = live.stats()
        handle = console.begin("move-relative", move_args=("1000", "steps", "native", "60", "configured"),
                               address=OWNER, timeout_s=live.timeout)
        refused = console.wait(handle) if not handle.accepted else None
        if handle.accepted:
            prepared_stop(live)
        d["move"] = {"accepted": handle.accepted, "result": (refused or {}).get("result"),
                     "frames": [frames, live.stats()]}
        frames = live.stats()
        stop = console.command("stop", stop_policy="fast", address=OWNER, timeout_s=live.timeout)
        d["stop"] = {k: stop.get(k) for k in ("ok", "outcome", "execution", "completion")}
        d["stop"]["frames"] = [frames, live.stats()]
        d["after"] = state(live)
        _stop_restore(console, live, live.run, live.plan, live.timeout, owner=OWNER)
        _finish(console, live.run, live.timeout)

    session(folder, "after", live, after)
    m, s = d.get("move") or {}, d.get("stop") or {}
    sent = m.get("accepted") is False and m.get("frames", [0, 1])[0] == m.get("frames", [0, 1])[1] and s.get("ok")
    live.run.verdict("W3", "sent", "PASS" if sent else "FAIL", "move %s; stop %s" % (m, s), ["link.json"])
    a = d.get("after")
    live.run.verdict("W3", "drive-reported", "PASS" if a and not a["motion"] & RUNNING and not a["speed"] and not a["alarm"]
                     else "FAIL", "after %s" % a, ["link.json"])


def _early(error) -> str:
    return "; stopped early: %s" % error if error else ""


def velocity_link(folder, live, cid):
    """L1 (with F4) and L2: drive 4 velocity at LINK_RPM across a cable pull."""
    d = live.detail
    rows = d.setdefault("reads", [])

    def work(console):
        baseline_before(live, console)
        records.use_drive(console, OWNER, timeout_s=live.timeout)
        velocity.headroom(live)
        handle, _ = start_velocity(live, LINK_VELOCITY_MS, LINK_JOG)
        if not wait_running(live, handle, (OWNER,), rows):
            raise probe.BenchError("drive 4 did not report RUNNING after the velocity start")
        announce(live, owner_line(cid))
        seen = watch_loss(live, handle, rows)
        t = console.wait(handle, release=True)
        d["run"] = alarms.slim_terminal(t)
        d["window_us"] = [alarms.started(t), None]
        d["missed"] = seen != "lost"
        if d["missed"]:
            announce(live, "PULL MISSED: the run ended before any loss; keep every cable connected")
        else:
            rows.extend(failure_rows(t))
            if cid == "L1":
                d["f4"] = explicit_stop(live)
                rows.extend(failure_rows(d["f4"].pop("terminal"), ("write_evidence",)))
            wait_return(live, rows, cid)
            d["bracket"] = link_bracket(rows)
            d["window_us"][1] = d["bracket"]["return_us"][1]
            d["config"] = alarms.pick(live.call("read-config", address=OWNER), ("ok", "result", "operation_id"))
            fresh = fresh_reads(live)
            branch = alarms.fresh_branch(fresh)
            if cid == "L1":
                step5(live, d["f4"], fresh, branch)
            else:
                if branch == "unavailable":
                    raise probe.BenchError("drive 4 unreadable after the return; live work ends")
                d["after"] = alarms.stop_branch(live, {"branch": branch})  # The ineligible end stop: one stop fast.
                d["others"] = {str(a): state(live, a) for a in DRIVES if a != OWNER}
        d["standstill"] = probe.drive_reported_stopped(probe.observe_stopped(console, address=OWNER,
                                                                             timeout_s=live.timeout))
        d["enable"] = enable_if_released(live)
        try:  # A failed JOG run still lets the plan restore every other field.
            d["jog"] = restore_jog(live)
        except probe.BenchError as error:
            d["jog"] = {"error": str(error)}
            live.run.deviations.append("JOG words not written back by the baseline-word run: %s" % error)
            prepared_stop(live)
        _stop_restore(console, live, live.run, live.plan, live.timeout, owner=OWNER)
        _finish(console, live.run, live.timeout)

    error = None
    try:
        session(folder, "session", live, work, debug="raw")
    except BaseException as caught:
        error = caught
        raise
    finally:
        if "missed" in d:
            velocity_verdicts(live, cid, error)


def velocity_verdicts(live, cid, error=None):
    d, run = live.detail, live.run
    missed = bool(d.get("missed"))
    d["stop_frames"] = None if missed else stop_counts(run.folder, d.get("window_us"))
    note = _early(error)
    verdict, reason = sent_verdict(missed, d["stop_frames"], 1 if cid == "L1" else 0)
    run.verdict(cid, "sent", verdict, reason + note, ["link.json", "console.log"])
    r = d.get("run") or {}
    ok, ending = ending_ok(run.drives, list(run.fields.values()))
    checks = [("the run failed with the loss", r.get("ok") is False),
              ("drive 4 reported stopped after the return", bool(d.get("standstill"))), (ending, ok)]
    stop = "; run end stop %s/%s/%s, recovery %s" % (r.get("stop_execution"), r.get("stop_completion"),
                                                     r.get("stop_outcome"), (r.get("stop_recovery") or {}).get("outcome")
                                                     if isinstance(r.get("stop_recovery"), dict) else r.get("stop_recovery"))
    verdict, reason = link_verdict(missed, d.get("bracket"), checks, stop + note)
    run.verdict(cid, "drive-reported", verdict, reason, ["link.json"])
    if cid == "L1":
        verdict, reason = f4_verdict(d.get("f4"), missed)
        run.verdict("F4", "drive-reported", verdict, reason + note, ["link.json"])


def case_l3(folder, live):
    """L3: drive 4's plug out about 5 s during +20000 at 60 rpm."""
    d = live.detail
    rows = d.setdefault("reads", [])
    steps, rpm = MOVES["L3"]

    def work(console):
        baseline_before(live, console)
        records.use_drive(console, OWNER, timeout_s=live.timeout)
        velocity.headroom(live)
        handle, before = start_move(live, steps, rpm)
        d["before"] = before
        if not wait_running(live, handle, (OWNER,), rows):
            raise probe.BenchError("drive 4 did not report RUNNING after the move start")
        announce(live, owner_line("L3"))
        seen = watch_loss(live, handle, rows)
        t = console.wait(handle, release=True)
        d["move"] = alarms.slim_terminal(t)
        d["missed"] = seen != "lost"
        if d["missed"]:
            announce(live, "PULL MISSED: the move ended before any loss; keep every cable connected")
        else:
            rows.extend(failure_rows(t))
            wait_return(live, rows, "L3")
            d["bracket"] = link_bracket(rows)
        d["samples"] = sample_until_stopped(live, move_s(steps, rpm) + 10)
        d["outcome"] = move_outcome(position(before), steps, d["samples"])
        if d["outcome"]["class"] == "still_running":
            d["late_stop"] = prepared_stop(live).get("outcome")
            probe.observe_stopped(console, address=OWNER, timeout_s=live.timeout)
        _stop_restore(console, live, live.run, live.plan, live.timeout, owner=OWNER)
        _finish(console, live.run, live.timeout)

    error = None
    try:
        session(folder, "session", live, work, debug="raw")
    except BaseException as caught:
        error = caught
        raise
    finally:
        if "missed" in d:
            o, m = d.get("outcome") or {}, d.get("move") or {}
            ok, ending = ending_ok(live.run.drives, list(live.run.fields.values()))
            checks = [("the move result ended without completion", m.get("ok") is False),
                      ("drive 4 reached the target alone: %s" % o, o.get("class") == "completed"), (ending, ok)]
            verdict, reason = link_verdict(d["missed"], d.get("bracket"), checks, "; move result %s/%s%s" % (
                m.get("outcome"), m.get("completion"), _early(error)))
            live.run.verdict("L3", "drive-reported", verdict, reason, ["link.json"])


def case_l4(folder, live):
    """L4: the trunk out about 5 s during a group move on drives 1, 2 and 4."""
    d = live.detail
    rows = d.setdefault("reads", [])
    steps, rpm = MOVES["L4"]

    def move(handle):
        if not wait_running(live, handle, DRIVES, rows):
            raise probe.BenchError("not every member reported RUNNING after the group start")
        announce(live, owner_line("L4"))
        seen = watch_loss(live, handle, rows, DRIVES)
        t = live.console.wait(handle, release=True)
        d["group"] = group_summary(t)
        d["last_trial"] = {"terminal": d["group"]}
        d["missed"] = seen != "lost"
        if d["missed"]:
            announce(live, "PULL MISSED: the group move ended before any loss; keep every cable connected")
        else:
            for m in t.get("members") or []:
                rows.extend(failure_rows(m))
            wait_return(live, rows, "L4")
            d["bracket"] = link_bracket(rows)
        samples = members_until_stopped(live, DRIVES, move_s(steps, rpm) + 10)
        d["outcomes"] = {str(a): move_outcome(position(d["before"][str(a)]), steps, samples[a]) for a in DRIVES}
        if any(o["class"] == "still_running" for o in d["outcomes"].values()):
            multi.prepared_stops(live)
            d["late_stop"] = multi.stopped_states(live)

    def work(console):
        live.run.hold_selection = True
        multi.require_closed_profile(live)
        baseline_before(live, console)
        velocity.headroom(live)
        for address in DRIVES:
            multi.pin_original(live, address)
        handle = group_begin(live, steps, rpm)
        if handle is not None:
            move(handle)
        live.checked("group-clear")
        multi.finish_profiles(live)
        _finish(console, live.run, live.timeout)

    error = None
    try:
        session(folder, "session", live, work, debug="raw", stop=multi.prepared_stops)
    except BaseException as caught:
        error = caught
        raise
    finally:
        if d.get("refused"):
            r = d["refused"]
            live.run.verdict("L4", "drive-reported", "BLOCKED", "precondition: %s refused before any motion: %s %s%s" % (
                r.get("command"), r.get("result"), r.get("reason") or "", _early(error)), ["link.json"])
        elif "missed" in d:
            outcomes = d.get("outcomes") or {}
            ok, ending = ending_ok(live.run.drives, list(live.run.fields.values()))
            g = d.get("group") or {}
            checks = [("the group result ended without completion", g.get("ok") is False)] + [
                ("member %d reached its target alone: %s" % (a, outcomes.get(str(a))),
                 (outcomes.get(str(a)) or {}).get("class") == "completed") for a in DRIVES] + [(ending, ok)]
            note = "; group %s/%s, members %s%s" % (g.get("outcome"), g.get("state"), [
                (m.get("address"), m.get("start"), m.get("outcome"), m.get("completion")) for m in g.get("members") or []],
                _early(error))
            verdict, reason = link_verdict(d["missed"], d.get("bracket"), checks, note)
            live.run.verdict("L4", "drive-reported", verdict, reason, ["link.json"])


def case_u1(folder, live):
    """U1: the controller's USB out about 10 s during +20000 at 60 rpm. The
    session closes before the owner line; COM13 is watched with the port shut."""
    d = live.detail
    steps, rpm = MOVES["U1"]

    def start(console):
        baseline_before(live, console)
        records.use_drive(console, OWNER, timeout_s=live.timeout)
        velocity.headroom(live)
        handle, before = start_move(live, steps, rpm)
        d.update(before=before, operation_id=handle.operation_id, request_id=handle.id, command=handle.command,
                 start_host_s=round(time.time(), 3))
        if not wait_running(live, handle, (OWNER,), d.setdefault("reads", [])):
            raise probe.BenchError("drive 4 did not report RUNNING after the move start")
        d["clock_before"] = clock(live)

    session(folder, "session", live, start, after_snapshot=False)
    announce(live, owner_line("U1"))
    line_s = time.time()
    try:
        wait_port(live.args.port, False, LOSS_LIMIT_S)
        d["gone_host_s"] = round(time.time(), 3)
        d["gone_after_s"] = round(d["gone_host_s"] - line_s, 2)
    except probe.BenchError as error:
        d["port"] = str(error)
    d["missed"] = "gone_host_s" not in d or d["gone_host_s"] - d["start_host_s"] > move_s(steps, rpm)
    if d["missed"]:
        announce(live, "PULL MISSED: the move had ended before USB was removed; keep every cable connected")
    if "gone_host_s" in d:
        wait_port(live.args.port, True, PORT_BACK_S)
        d["back_after_s"] = round(time.time() - d["gone_host_s"], 2)
        time.sleep(2.0)  # Boot banner and console start if the board restarted.

    def after(console):
        d["clock_after"] = clock(live)
        d["reset"] = board_reset(d.get("clock_before"), d["clock_after"])
        if d["reset"]:
            post_boot(live)  # Fresh selection, probe and read; the old operation ID means nothing now.
        else:
            records.use_drive(console, OWNER, timeout_s=live.timeout)
        d["samples"] = sample_until_stopped(live, move_s(steps, rpm) + 10)
        d["outcome"] = move_outcome(position(d.get("before")), steps, d["samples"])
        if d["outcome"]["class"] == "still_running":
            d["late_stop"] = prepared_stop(live).get("outcome")
            probe.observe_stopped(console, address=OWNER, timeout_s=live.timeout)
        if d["reset"] is False:
            # The move still runs when this session opens (20 s against about 10 s
            # out); the firmware keeps its terminal line until a host reads it.
            line = console.wait_inherited(d["operation_id"], timeout_s=live.timeout)
            d["inherited"] = alarms.pick(line, ("type", "ok", "state", "outcome", "operation_id", "command_id")) if line else None
            result = console.command("result", operation_id=d["operation_id"], timeout_s=live.timeout)
            d["result"] = alarms.pick(result, ("ok", "pending", "state", "outcome", "execution", "completion",
                                               "operation_id", "result"))
            live.call("release", operation_id=d["operation_id"])
        _stop_restore(console, live, live.run, live.plan, live.timeout, owner=OWNER)
        _finish(console, live.run, live.timeout)

    error = None
    try:
        session(folder, "after", live, after, inherit=[(d["request_id"], d["command"], d["operation_id"])])
    except BaseException as caught:
        error = caught
        raise
    finally:
        ending = ending_ok(live.run.drives, list(live.run.fields.values()))
        for level, (verdict, reason) in u1_verdicts(d, ending).items():
            live.run.verdict("U1", level, verdict, reason + _early(error), ["link.json"])


# --------------------------------------------------------------------------
# Plan, scenario record and main

def write_list(cid):
    def entries(drives, keys):
        return [{"drive": a, "key": k, "index": None, "candidate": None} for a in drives for k in keys]
    if cid in ("PR", "L4"):  # L4 stages 0x0021/5 on every member.
        return entries(DRIVES, PROFILE_KEYS)
    out = []
    if cid in MOVES or cid == "L1":  # L1: step 5's +200 check move.
        out += entries((OWNER,), PROFILE_KEYS)
    if cid in ("RV", "L1", "L2"):  # The 60 rpm run rewrites 0x001D/3.
        out += entries((OWNER,), JOG_KEYS)
    if cid in ("G1", "G2"):
        out += [{"drive": OWNER, "key": "io." + t, "index": None, "candidate": STOP_INPUT} for t in records.TERMINALS]
    if cid == "W1":
        out += [{"drive": OWNER, "key": k, "index": None, "candidate": None}
                for k in ("homing.auxiliary", "drive.positive-limit", "drive.negative-limit", "drive.soft-limit")]
    return out


def owner_commands(cid, subdivision) -> list:
    """Scenario commands of the owner cases (one line per phase)."""
    line = "owner line '%s'; " % owner_line(cid)
    watch = "read state every %.2f s until the first unanswered read or the operation's failed poll (%.0f s at most); " \
            "the operation terminal" % (POLL_S, LOSS_LIMIT_S)
    back = "per attempt: recover, read state, every %.2f s until answered (%.0f s at most)" % (POLL_S, RETURN_LIMIT_S)
    velocity_ = ("debug raw; baseline reads; useaddr 4; read config; velocity read; velocity qualification install rpm "
                 "ramp inputs; velocity limits qualify %d %d %d %s %d normal; pre-start reads; velocity %d rpm native %d "
                 "configured normal; read state until RUNNING" % (LINK_RPM, JOG[1], JOG[2], subdivision,
                                                                   LINK_VELOCITY_MS, LINK_RPM, LINK_VELOCITY_MS))
    jog = ("JOG words back: velocity read; if not %d %d %d: velocity limits qualify %d %d %d %s %d normal; velocity %d "
           "rpm native %d configured normal; read state until stopped; velocity read" % (
               *JOG, *JOG, subdivision, JOG_RESTORE_MS, JOG[0], JOG_RESTORE_MS))
    move = ("debug raw; baseline reads; useaddr 4; read config; motion-profile read; pre-start "
            "reads; move relative %d steps native %d configured; read state until RUNNING" % MOVES.get(cid, (0, 0)))
    return {
        "L1": [velocity_, line + watch, "stop fast 4 (F4, record kept for step 5); " + back,
               "read config; two read state 0.2 s apart; step 5: eligible and moving: release after stop, enable and "
               "alarm-clear (refused), stop fast, enable, move relative %d; not eligible and moving: stop fast; "
               "stopped: stop fast, enable if released, move relative %d; unavailable: end; read state until stopped; "
               "enable if released" % (CHECK_STEPS, CHECK_STEPS), jog],
        "L2": [velocity_, line + watch, back, "read config; two read state 0.2 s apart; moving or stopped: one stop "
               "fast; read state until stopped; read state 1, 2; enable if released", jog],
        "L3": [move, line + watch, back, "read state until stopped (move end + 10 s); stop fast only if still running"],
        "L4": ["debug raw; baseline reads; group set 1 2 4; group read state; read state 1, 2, 4; group move relative "
               "%d steps native %d configured start staged on-failure stop fast; read state of 1, 2, 4 until each "
               "reports RUNNING" % MOVES["L4"], line + "read state of 1, 2, 4 in turn, " + watch[len("read state "):],
               back, "read state of 1, 2, 4 until stopped; group stop fast, stop fast 1, 2, 4 only if one still "
               "runs; group clear"],
        "U1": [move + "; bench (controller clock)", "session closed; " + line + "COM13 watched for removal (%.0f s) "
               "and return (%.0f s)" % (LOSS_LIMIT_S, PORT_BACK_S),
               "new session: bench (clock continuity); after a restart useaddr 4, probe, read state; read state until "
               "stopped; without a restart result ID, release ID; stop fast only if still running"],
    }[cid]


def scenario_record(args, image, commit, baseline):
    cid = args.case
    case = CASES[cid]
    deferred = case.get("owner") and not getattr(args, "owner_present", False)
    entries = write_list(cid)
    # L1/L2: the first velocity read of the run is the JOG snapshot (written back by restore_jog first).
    plan = records.restoration_plan(baseline, entries, args.image_level, _facts(),
                                    context={"snapshots": {"velocity": True}} if cid in ("RV", "L1", "L2") else None)
    subdivision = (records.baseline_field(baseline, OWNER, "drive.subdivision") or {}).get("value")
    linked = LINKED.get(cid, {})
    levels = list(dict.fromkeys(level for c in (case, *linked.values()) for level in c["levels"]))
    commands = {"R0": ["baseline_before; motion-profile read; io read, read config, read state; "
                       "move relative 2000 steps native 60 configured; read state",
                       "stats; persistence marker read; stats; persistence begin factory-restore; stats; velocity limits"],
                "RV": ["velocity read; velocity qualification install rpm ramp inputs; pre-start reads; "
                       "velocity 60 rpm native 1000 configured normal; stats; wiring; recover; stats; wiring; read state"],
                "H1": ["debug raw; drv; move relative 15000 steps native 60 configured; no host read for 10 s; "
                       "the move terminal; read state; drv"],
                "H2": ["session: before_flash_check", "child: velocity read, qualification, velocity limits qualify "
                       "120 100 100 1000 5000 normal, velocity 120 rpm native 5000 configured normal; killed 1.5 s later",
                       "after 12 s: result ID; read state"],
                "W1": ["setup: home auxiliary 7, driver set positive-limit 150000, negative-limit -150000",
                       "per window T in %s: before_flash_check; soft-limit disable if set; home 35 120 60 100 zero with "
                       "reference and soft-limits facts; driver read; driver set soft-limit 1; velocity cell 120 100 100 "
                       "1000 5000 normal; velocity; 0.3 s; RTS reset; silence until T s after the reset; useaddr 4; probe; "
                       "read state; stop fast; read state" % list(args.windows),
                       "restore: soft-limit 0; home 24 120 60 100 zero, stopped at once; plan (pairs, auxiliary, profile)"],
                "W2": ["before_flash_check; move relative 10000 steps native 60 configured; 3 s; RTS reset; "
                       "useaddr 4; probe; read state until stopped"],
                "W3": ["before_flash_check; RTS reset; useaddr 4; stats; move relative 1000 (refused); stats; stop fast; "
                       "stats; read state"],
                "G1": ["io set x3, x0, x1, x2 5 with ASSIGN facts; before_flash_check; move relative 12000 steps native "
                       "60 configured; 0.3 s; RTS reset; useaddr 4; probe; read state until stopped; io read"],
                "G2": ["io set x3, x0, x1, x2 5; before_flash_check; move relative 40000 steps native 60 configured; "
                       "0.3 s; esptool write-flash of the running image; useaddr 4; probe; read state until stopped; io read"],
                "PR": ["per drive 1, 2, 4: motion-profile stage 100 100 60 0 5000 0 A with its fresh reads, read back"],
                }.get(cid)
    if deferred:
        commands = ["none: refused before any traffic (%s)" % OWNER_ABSENT]
    elif commands is None:
        commands = owner_commands(cid, subdivision)
    bounds = {"case": cid, "exposure": "none: refused before any traffic" if deferred else EXPOSURE[cid],
              "moves": MOVES.get(cid), "jog": JOG, "cell_ms": CELL_MS, "soft_limit": SOFT_LIMIT if cid == "W1" else None,
              "windows_s": list(args.windows) if cid == "W1" else None, "reset_after_s": RESET_AFTER_S}
    if not deferred and cid != "PR":
        records.check_position_plan(bounds, baseline, entries, _facts())
    if cid in PULLS:
        bounds["pull"] = {"what": PULLS[cid][0], "hold_s": PULLS[cid][1], "owner_line": owner_line(cid),
                          "owner_present": not deferred}
        bounds["link"] = {"rpm": LINK_RPM, "jog": LINK_JOG, "velocity_ms": LINK_VELOCITY_MS,
                          "jog_restore_ms": JOG_RESTORE_MS, "poll_s": POLL_S, "loss_limit_s": LOSS_LIMIT_S,
                          "return_limit_s": RETURN_LIMIT_S, "port_back_s": PORT_BACK_S if cid == "U1" else None,
                          "reset_tolerance_s": RESET_TOLERANCE_S if cid == "U1" else None, "check_steps": CHECK_STEPS}
    stop = ("group stop fast, then stop fast 1, 2 and 4" if cid == "L4" else "stop fast 4") + \
        " (every bench output drops first); read state until stopped"
    return dict(image=image, commit=commit, port=args.port,
                drives=[{"address": a, "required_enabled": True} for a in DRIVES],
                terminals=list(records.TERMINALS) if cid in ("G1", "G2") else [],
                commands=commands,
                cases=[{"id": k, "required": True, "assertion": c["assertion"], "required_levels": c["levels"]}
                       for k, c in ((cid, case), *linked.items())],
                running_members=[], write_list=entries, bounds=bounds,
                prepared_stop=[stop],
                restoration_plan=plan, left_changed=[],
                expected_evidence={level: "link.json and the session logs" for level in levels},
                abort_conditions=["an alarm in any read", "a refused, failed or uncertain write (no replay)",
                                  "a failed before_flash_check (no reset, no flash)", "console framing or evidence failure"],
                cleanup=["stop fast 4", "restoration plan, read back", "bench outputs off", "ending reads", "close COM13"],
                max_age_ms=records.MAX_AGE_MS, facts=_facts(), image_level=args.image_level,
                fault={"reset": "RTS high 150 ms, DTR low (bench_stress)", "esptool": args.esptool,
                       "flash_dir": str(args.flash_dir) if args.flash_dir else None})


def _facts():
    both = ["triggers-inhibited", "protection-removal"]
    return {str(a): {"assign": {t: list(both) for t in records.TERMINALS} | {"y0": ["indicator", "either"]},
                     "configure": {t: ["triggers-inhibited"] for t in records.TERMINALS},
                     "segment": {t: ["triggers-inhibited"] for t in records.TERMINALS}} for a in DRIVES}


def arguments(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", default="COM13")
    parser.add_argument("--case", choices=tuple(CASES), required=True)
    parser.add_argument("--run-dir", type=Path, required=True)
    parser.add_argument("--firmware", type=Path, required=True, help="running image (SHA-256 recorded)")
    parser.add_argument("--commit", required=True)
    parser.add_argument("--image-level", default="18")
    parser.add_argument("--timeout", type=float, default=5.0)
    parser.add_argument("--windows", type=float, nargs="+", default=[10.0], help="W1 silent windows (s)")
    parser.add_argument("--flash-dir", type=Path, help="G2: folder with bootloader, partitions, boot_app0 and the image")
    parser.add_argument("--esptool", default=r"C:\pio\penv\Scripts\esptool.exe")
    parser.add_argument("--owner-present", action="store_true",
                        help="L1-L4, U1: the owner is at the bench for the pull. Without this flag the cases stay NOT RUN.")
    args = parser.parse_args(argv)
    if args.port != records.FIXTURE["board"]["port"]:
        parser.error("the wired bench is on %s" % records.FIXTURE["board"]["port"])
    if args.case == "G2" and not args.flash_dir:
        parser.error("G2 needs --flash-dir with the prepared image files")
    if any(not 1 <= w <= 120 for w in args.windows):
        parser.error("W1 windows lie within 1..120 s")
    return args


def run_folder(args, *, check_board=None, **transport):
    if transport and args.case != "RV":
        raise ValueError("only RV supports a simulated link session")
    folder = records.RunFolder.from_path(args.run_dir)
    if folder.prompt != "18":
        raise SystemExit("link-loss run folders are wired bench 18 (YYYY-MM-DD_wb18_slug)")
    image = {"path": args.firmware.as_posix(), "sha256": records.sha256_file(args.firmware)}
    baseline = records.load_baseline()
    record = scenario_record(args, image, args.commit, baseline)
    print(json.dumps({"case": args.case, "record": record}, indent=1, default=str), flush=True)
    if "position_hold" in record["bounds"]:
        raise probe.BenchError(record["bounds"]["position_hold"])
    folder.create()
    scenario = records.write_scenario(folder, **json.loads(json.dumps(record)))
    run = _Run(scenario, folder)
    live = Live(run, baseline, args)
    live.transport = transport
    live.port_closed = False
    live.plan = scenario["restoration_plan"]
    error = None
    try:
        if CASES[args.case].get("owner") and not args.owner_present:
            for entry in scenario["cases"]:
                for level in entry["required_levels"]:
                    run.verdict(entry["id"], level, "NOT RUN", OWNER_ABSENT)
        else:
            (check_board or records.check_board)(args.port)
            runners = {"R0": case_r0, "RV": case_rv, "H1": case_h1, "H2": case_h2, "W3": case_w3, "PR": case_pr,
                       "W1": lambda f, lv: case_w1(f, lv, args.windows),
                       **{c: (lambda f, lv, c=c: reset_move_case(f, lv, c, inputs=c != "W2", flash=c == "G2"))
                          for c in ("W2", "G1", "G2")},
                       **{c: (lambda f, lv, c=c: velocity_link(f, lv, c)) for c in ("L1", "L2")},
                       "L3": case_l3, "L4": case_l4, "U1": case_u1}
            runners[args.case](folder, live)
    except (Exception, KeyboardInterrupt) as caught:
        error = caught
        run.deviations.append("case stopped: %s" % caught)
    folder.write_json("link.json", {"case": args.case, "detail": live.detail, "timeline": live.timeline,
                                    "events": live.events[-600:], "samples": live.samples[-2000:],
                                    "error": str(error) if error else None})
    for name in ("baseline_before.json", "ending_reads.json", "session.jsonl", "summary.json", "console.log"):
        if not (folder / name).exists():
            if name.endswith(".json"):
                folder.write_json(name, {"recorded": False, "reason": "no session reached it: %s" % (error or OWNER_ABSENT)})
            else:
                (folder / name).write_text("", encoding="utf-8")
    cases = []
    for entry in scenario["cases"]:
        state_ = run.cases[entry["id"]]
        for level in entry["required_levels"]:
            if level not in state_["verdicts"]:
                run.verdict(entry["id"], level, "NOT RUN", "not reached: %s" % (error or "no verdict"))
        cases.append({**entry, "verdicts": state_["verdicts"], "reason": state_["reason"],
                      "evidence": [p for p in dict.fromkeys(state_["evidence"] + ["link.json"]) if (folder / p).exists()]})
    # An owner case that stopped after its start may have left a field changed.
    started = CASES[args.case].get("owner") and error is not None and any(
        t["event"] in ("velocity begin", "move begin", "group move begin") for t in live.timeline)
    for entry in scenario["write_list"]:
        ident = (entry["drive"], entry["key"], entry.get("index"))
        if ident not in run.fields:
            value = (records.baseline_field(baseline, entry["drive"], entry["key"]) or {}).get("value")
            window = run.fields.get((entry["drive"], "profile.acceleration", None))
            if entry["key"].startswith("profile.") and window and window["restored"]:
                run.field(entry, baseline=value, ending=value, restored=True,
                          reason="restored and read back with the drive's 0x0021/5 stage window")
            elif started:
                run.field(entry, baseline=value, ending=None, restored=False,
                          reason="not restored: the case stopped after a start that may have written it")
            else:
                run.field(entry, baseline=value, ending=value, restored=True, reason="not written")
    records.write_result(folder, commit=args.commit, image=image, cases=cases,
                         restoration={"outputs_off": run.outputs_off, "fields": list(run.fields.values()),
                                      "drives": run.drives, "port_closed": live.port_closed if args.case == "RV" else True},
                         deviations=run.deviations)
    report = records.check_run(folder.path)
    print(json.dumps(report, indent=1))
    return records.check_exit(report)


def main(argv=None):
    return run_folder(arguments(argv))


if __name__ == "__main__":
    sys.exit(main())
