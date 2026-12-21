"""Wired bench 16: alarms, failed stops and drive failures.

Alarm 5 (position tolerance) is provoked with a lowered deviation threshold
on drives 2 and 4 by default. Drive 1 requires ``--owner-present``. Drive 4's
Y0 is wired to the board input ``aux1``, read inverted (Y0 on -> aux1
inactive). While it latches alarm 5, firmware 0x0029 does not answer Modbus
for 1.0-1.9 s; the move or velocity result then ends ``transport_error`` with
the start acknowledged and completion unknown. The reporting rule
(``classify_silence``): one explicit ``recover``, a ``read state`` at least
2.0 s after the last acknowledged write, alarm nonzero -> ``alarm_after_silence``,
no reply -> ``drive_silent``.

The HW-14 (F1) and Q05 (R2) reproduction attempts run above the default
position limits through the named install (``position limits set ... case``,
D6). Every failed stop is classified by the eligibility predicate of prompt
16 step 5 and fresh state; a moving eligible stop runs the release after stop
(F2). F3 repeats F1 with X3 = 6 on drive 4 and pulses ``mosfet2`` once on the
creep through the interlock's failed-stop member (row S), then sends the
prepared ``stop fast``. Every trial loop sends the prepared ``stop fast`` when
it raises. Pure analysis functions are unit-tested (``test/bench_alarms_test.py``).

R1 (HW-01) and R3 (Q04) run on drive 4 only with the owner at the bench
(``--owner-present``). Without it they stay NOT RUN. R1 repeats the
interrupted move and classifies each try with ``hw01_class``; R3 runs the Q04
move with Y0 = 9 and custom bit 0 on as a RAM canary and classifies each try
with ``q04_class``. Both stop at the first reproduction, which needs an owner
power cycle: no later motion case runs in the same invocation.
"""
import random
import re
import time

import bench_probe as probe
import bench_records as records
import bench_stop_inputs as stops
import bench_tuning as tuning
import bench_velocity as velocity

OWNER = records.FIXTURE["y0_owner"]
ALARM_DRIVES = (2, 4)              # Default targets for the alarm 5 cases.
OWNER_ALARM_DRIVES = (1, 2, 4)     # The attended route also admits drive 1.
IN_POSITION, RUNNING, ALARM, RELEASED = 1, 4, 8, 16  # 0x0007 motion word bits (p68).
THRESHOLD_KEY = "filters.deviation-threshold"
ALARM_THRESHOLD = 1                # Prompt 15's lowest admitted value (A1, A2, A4, A5).
ALARM_STEPS, ALARM_RPM = 2000, 60
SILENCE_READS_S = (1.4, 1.7, 2.0)  # After the start ACK; each failed read needs one recovery (at most three).
CLASSIFY_AFTER_S = 2.0             # Implement 3: the deciding read is at least this long after the last ACK.
A3_DELAYS_S = (0.2, 0.5, 1.0)
POLL_S = 0.05                      # Implement 2: fixed read-state interval of the failure scenarios.
HW14 = {"subdivision": 4000, "rpm": 2000, "steps": 40000, "ramp": 500, "band_s": (0.362, 0.392), "trials": 30,
        "limits": (2000, 133334, 100), "case": "hw14"}
# F3: X3 = 6 (emergency stop input) on drive 4, one mosfet2 pulse on the creep.
# The pulse is skipped later than pulse_by_s after the failed stop's terminal;
# the watch ends by stop_by_s, so the stop fast goes out within 2 s (step 2).
# apart_us: rows this far apart show a 52-56 increments/s creep (HW-14).
F3 = {"function": 6, "hold_ms": 200, "watch_s": 0.6, "pulse_by_s": 1.0, "stop_by_s": 1.8, "apart_us": 200_000}
Q05 = {"subdivision": 51200, "steps": 12800, "ramp": 100, "rpm": 900, "control_rpm": 2000, "attempts": 3,
       "limits": (2000, 1706667, 100), "case": "q05", "watch_s": 3.0}
# R1: the HW-01 sequence of the 2 November report (60 rpm at subdivision 1000 is
# 1,000 increments/s, inside the default limits). frozen_s: the end of the wait
# that must show RUNNING at speed 0 with one position.
HW01 = {"subdivision": 1000, "y0": 2, "ramp": 100, "steps": 3000, "rpm": 60, "interrupt_s": 1.75, "wait_s": 6.0,
        "frozen_s": 1.0, "attempts": 20}
# R3: the Q04 case of the 7 October rate boundary report (180,000 increments/s).
# Y0 = 9 with custom bit 0 on is a RAM canary: a reset-like event drops Y0 (an
# aux1 active edge, aux1 read inverted).
Q04 = {"subdivision": 4000, "y0": 9, "custom": 1, "rpm": 2700, "steps": 20000, "ramp": 100, "control_ramp": 500,
       "attempts": 3, "limits": (2700, 180000, 100), "case": "q04", "watch_s": 3.0}
MOTION_KINDS = ("regression", "alarm", "clear-start", "velocity-alarm", "hw14", "hw14-input-stop", "q05", "hw01", "q04")
POWER_CYCLE = "power cycle required after a reproduction"
STOP_NORMAL_HEX, STOP_FAST_HEX = "0600270100", "0600270200"
TRAFFIC = re.compile(r'"kind":"TX","at_us":(\d+).*?"raw_hex":"([0-9A-Fa-f]*)"')

CASES = {
    "G1": dict(kind="regression", levels=["drive-reported", "sent"],
               assertion="prompt 15 hand-on: threshold 8, +2000 at 120 rpm: alarm 5 mid-move (motion 28); alarm-clear "
                         "after stop fast and one read refused axis_conflict with no frame; after two fresh reads at speed 0 "
                         "and the same position admitted and observed; enable and a tuning write refused until a stop "
                         "fast observes completion, then admitted; threshold back to 4000"),
    "A1": dict(kind="alarm", owner=True, levels=["drive-reported", "controller-timestamped"],
               assertion="drive 4, Y0 = 1, threshold 1, +2000 at 60 rpm x3: alarm 5; first poll 0 RX; aux1 inactive "
                         "(Y0 on) inside the silence bracket; alarm 5 read >= 2 s after the start ACK"),
    "A2": dict(kind="alarm", owner=False, levels=["drive-reported"],
               assertion="drive 2, or drive 1 with the owner present, threshold 1, the same move x2: alarm 5, "
                         "silence bracketed"),
    "A3": dict(kind="clear-start", levels=["drive-reported", "controller-timestamped"],
               assertion="A1 latched: stop fast, alarm-clear, a start 0.2, 0.5, 1.0 s after the clear's ACK; Y0 off "
                         "edge; whether each start is acted on (threshold 1 re-latches alarm 5 only when motion begins)"),
    "A4": dict(kind="alarm", owner=True, polarity=1, levels=["controller-timestamped"],
               assertion="drive 4, 0x004B bit 0 = 1: A1 once; the alarm edge is inverted (aux1 active at the alarm)"),
    "A5": dict(kind="velocity-alarm", levels=["sent", "drive-reported"],
               assertion="drive 4, threshold 1, velocity 60 rpm 1000 ms normal: the poll fails, the run's end stop is "
                         "held for one recovery and sent once; no resend; the sequence is retained in the result"),
    "F1": dict(kind="hw14", levels=["acknowledged", "drive-reported"],
               assertion="drive 4, subdivision 4000, limits 2000/133334/100 case hw14: +40000 at 2000 rpm, ramps 500, "
                         "stop normal swept through 0.362-0.392 s after the start, at most 30 tries; a creep that is "
                         "eligible and moving is a reproduction"),
    "F2": dict(kind="in-f1", levels=["drive-reported"],
               assertion="F1 reproduced: motor-release after-stop ID mechanics-permit-release triggers-inhibited; enable "
                         "and alarm-clear refused; stop fast; enable; +200 move exact"),
    "F3": dict(kind="hw14-input-stop", levels=["controller-timestamped", "drive-reported"],
               assertion="drive 4, X3 = 6 (drives 1 and 2 keep their X3), F1's setup: an eligible, moving failed stop "
                         "(at most 30 tries), then bench on mosfet2 200 through the interlock's failed-stop member "
                         "(row S); read state for 0.6 s; stop fast within 2 s of the failed stop's terminal; the "
                         "input stop ends the creep or not, recorded either way; X3 read back equal to its baseline"),
    "F4": dict(kind="not-run", levels=["drive-reported"], reason="deferred: cable pull requires hands-on work",
               assertion="owner pulls drive 4's RS485 plug during a long run; stop fast; reconnect; step 5"),
    "R1": dict(kind="hw01", levels=["drive-reported", "controller-timestamped"],
               reason="deferred: R1 requires --owner-present for possible HW-01 restart",
               assertion="drive 4, owner present, subdivision 1000, Y0 = 2, ramps 100/100: +3000 at 60 rpm, "
                         "position interrupt at about 1.75 s, read state every 50 ms for 6 s, stop normal, three reads; "
                         "at most 20 tries, stop at the first reproduction (RUNNING at speed 0 with the position frozen, "
                         "or stop normal observation_limit with RUNNING), then stop fast once and a power cycle"),
    "R2": dict(kind="q05", levels=["drive-reported", "controller-timestamped"],
               assertion="drive 4, subdivision 51200, limits 2000/1706667/100 case q05: 51200/100/900/12800 x3 with Y0 = 2 "
                         "and x3 with Y0 = 4, control 51200/100/2000/12800 x3; persistent RUNNING ended by stop fast"),
    "R3": dict(kind="q04", levels=["drive-reported", "controller-timestamped"],
               reason="deferred: R3 requires --owner-present for possible loss of RAM settings",
               assertion="drive 4, owner present, subdivision 4000, limits 2700/180000/100 case q04, Y0 = 9 with "
                         "custom bit 0 on, ramps 100/100: +20000 at 2700 rpm at most 3 times, stop at the first "
                         "reproduction (a missing reply, a RAM word not as written, or the Y0 drop on aux1); 500/500 "
                         "control once; cause unresolved without supply data"),
    "N1": dict(kind="not-run", levels=["drive-reported"],
               reason="Err1 needs a phase fault; Err2 exceeds the 24 V input and 36 V TVS ratings; Err3 needs lowering the "
                      "shared supply that also feeds the board and inputs",
               assertion="Err1, Err2, Err3 not provoked"),
}


# --------------------------------------------------------------------------
# Analysis (pure; unit-tested)

def silent_poll(terminal: dict) -> dict | None:
    """The failing poll of a move or velocity result that ended without a reply
    after an acknowledged start, or None: the trigger reply confirmed, the
    failure step transmitted with 0 RX bytes, completion not observed."""
    if not isinstance(terminal, dict):
        return None
    trigger, failure = terminal.get("trigger_evidence") or {}, terminal.get("failure_evidence") or {}
    if (terminal.get("outcome") != "transport_error" or terminal.get("execution") != "acknowledged" or
            terminal.get("completion") != "not_observed" or not trigger.get("response_confirmed") or
            not failure.get("tx_accepted") or failure.get("received_length") != 0):
        return None
    return {"ack_us": trigger.get("latest_us"), "failed_us": failure.get("delivered_us"),
            "polls": terminal.get("polls"), "first_poll": terminal.get("polls") == 0, "step": failure.get("step")}


def classify_silence(terminal: dict, recovered, reply: dict, ack_us=None) -> dict:
    """Implement 3 rule. ``terminal``: the move or velocity result; ``recovered``:
    whether the one explicit recovery succeeded; ``reply``: the read state taken
    at least CLASSIFY_AFTER_S after ``ack_us`` (the last acknowledged write).
    Returns a new dict; the terminal and reply are never changed."""
    poll = silent_poll(terminal)
    out = {"silent_poll": poll, "recovered": recovered}
    if poll is None:
        return dict(out, **{"class": "not_silence", "reason": "result is not a silent poll after an acknowledged start"})
    ack = poll["ack_us"] if ack_us is None else ack_us
    if not isinstance(reply, dict) or "ok" not in reply:
        return dict(out, **{"class": "malformed", "reason": "no read state reply"})
    started = _read_started(reply)
    if reply.get("ok") and (started is None or ack is None or started - ack < CLASSIFY_AFTER_S * 1e6):
        return dict(out, **{"class": "too_early", "reason": "the deciding read began less than 2.0 s after the ACK"})
    if not reply.get("ok"):
        return dict(out, **{"class": "drive_silent", "reason": reply.get("result") or reply.get("outcome")})
    s = stops.sample(reply)
    if s is None:
        return dict(out, **{"class": "malformed", "reason": "read state reply without its blocks"})
    if s["alarm"] or s["motion"] & ALARM:
        return dict(out, **{"class": "alarm_after_silence", "alarm": s["alarm"], "motion": s["motion"]})
    return dict(out, **{"class": "no_alarm", "motion": s["motion"]})


def _read_started(reply: dict):
    steps = reply.get("steps") or []
    return steps[0].get("attempted_us") if steps and isinstance(steps[0], dict) else None


def read_window(reply: dict) -> dict:
    """Request start of the first step and reply end (or failure time) of the last."""
    steps = reply.get("steps") or []
    if not steps:
        return {"ok": bool(reply.get("ok")), "start_us": None, "end_us": None, "result": reply.get("result")}
    last = steps[-1]
    return {"ok": bool(reply.get("ok")), "start_us": steps[0].get("attempted_us"),
            "end_us": last.get("latest_us") or last.get("delivered_us"), "result": reply.get("result") or reply.get("outcome")}


def silence_bracket(poll: dict | None, reads: list) -> dict | None:
    """Controller-clock bracket of the no-reply interval: it began after the ACK
    reply (ack_us) and by the failing poll's timeout (failed_us); it ended after
    the last unanswered request start and by the first answer's end. Durations
    in ms: [last unanswered - failed, first answer - ack]."""
    if not poll or poll.get("ack_us") is None:
        return None
    unanswered = [r["start_us"] for r in reads if not r["ok"] and r.get("start_us")]
    answered = [r["end_us"] for r in reads if r["ok"] and r.get("end_us")]
    last_silent = max([poll["failed_us"]] + unanswered) if poll.get("failed_us") else (max(unanswered) if unanswered else None)
    first_answer = min(answered) if answered else None
    out = {"ack_us": poll["ack_us"], "failed_us": poll.get("failed_us"), "last_silent_us": last_silent,
           "first_answer_us": first_answer}
    ms = lambda a, b: None if a is None or b is None else round((a - b) / 1000.0, 1)
    out["end_after_ack_ms"] = [ms(last_silent, poll["ack_us"]), ms(first_answer, poll["ack_us"])]
    out["duration_ms"] = [ms(last_silent, poll.get("failed_us")), ms(first_answer, poll["ack_us"])]
    return out


def edge_in(edges: list, active: bool, lo, hi):
    """The first aux1 edge with ``active`` in [lo, hi], or None."""
    if lo is None or hi is None:
        return None
    return next((e for e in sorted(edges, key=lambda e: e["at_us"]) if e["active"] == active and lo <= e["at_us"] <= hi),
                None)


def stop_eligible(terminal: dict, address: int) -> bool:
    """Prompt 16 step 5 eligibility of a stop result (``records.failed_stop_eligible``)."""
    return records.failed_stop_eligible(terminal, address)


def fresh_branch(samples: list) -> str:
    """Only a changing position with RUNNING qualifies the moving failure branch."""
    if len(samples) < 2 or not all(samples[-2:]):
        return "unavailable"
    a, b = samples[-2:]
    pa, pb = stops.position(a), stops.position(b)
    if pa is None or pb is None:
        return "unavailable"
    if any(s["motion"] & ALARM or s.get("alarm") for s in (a, b)):
        return "unsettled"
    if b["motion"] & RUNNING:
        return "moving" if pa != pb else "running"
    if pa != pb or any(s["motion"] & RUNNING or s.get("speed") != 0 for s in (a, b)):
        return "unsettled"
    return "stopped"


def stop_frames(lines: list, start_us: int, end_us: int) -> dict:
    """Stop writes (FC06 0x0027 = 0x0100 or 0x0200) in raw TX traffic lines, by address."""
    out = {}
    for line in lines:
        m = TRAFFIC.search(line)
        if not m or not start_us <= int(m.group(1)) <= end_us:
            continue
        raw = m.group(2).upper()
        if len(raw) == 16 and raw[2:12] in (STOP_NORMAL_HEX, STOP_FAST_HEX):
            key = "%d:%s" % (int(raw[:2], 16), "normal" if raw[2:12] == STOP_NORMAL_HEX else "fast")
            out[key] = out.get(key, 0) + 1
    return out


def hw14_delay(rng, band_s, correction_s):
    """A host delay whose stop request should leave inside ``band_s`` after the
    start frame: a uniform target minus the measured host-to-wire correction."""
    return max(0.0, rng.uniform(*band_s) - correction_s)


def started(terminal: dict):
    """Controller time the start request began (trigger evidence) or None."""
    e = (terminal or {}).get("trigger_evidence") or {}
    return e.get("earliest_us") if e.get("tx_accepted") else None


def state_row(t, s) -> dict:
    """One timed read state row (R1, R3); None fields when the read failed."""
    if not s:
        return {"t": t, "motion": None, "speed": None, "position": None}
    return {"t": t, "motion": s["motion"], "speed": s["speed"], "position": stops.position(s)}


def hw01_class(samples, stop_terminal, after) -> str:
    """R1 outcome from the rows of the 6 s wait (``state_row``), the stop normal
    terminal and the fresh rows after it. 'reproduced' is the HW-01 signature:
    RUNNING at speed 0 with one position through the last HW01 frozen_s of the
    wait, or stop normal ending observation_limit while every fresh row reports
    RUNNING. 'normal' needs arrival, a successful stop, no further RUNNING
    and two stationary reads at one position. Otherwise 'indeterminate'."""
    good = [r for r in samples or () if r and r.get("motion") is not None]
    rows = list(after or ())
    fresh = [r for r in rows if r and r.get("motion") is not None]
    stop = stop_terminal if isinstance(stop_terminal, dict) else {}
    if good:
        tail = [r for r in good if r["t"] >= good[-1]["t"] - HW01["frozen_s"]]
        if len(tail) >= 3 and all(r["motion"] & RUNNING and r["speed"] == 0 and r["position"] is not None and
                                  r["position"] == tail[0]["position"] for r in tail):
            return "reproduced"
    if stop.get("outcome") == "observation_limit" and fresh and all(r["motion"] & RUNNING for r in fresh):
        return "reproduced"
    if (good and len(fresh) == len(rows) >= 2 and good[-1]["motion"] & IN_POSITION and
            not good[-1]["motion"] & (RUNNING | ALARM | RELEASED) and probe.stop_observed(stop)
            and not any(r["motion"] & (RUNNING | ALARM | RELEASED) for r in fresh)
            and fresh[-1]["position"] is not None and fresh[-1]["position"] == fresh[-2]["position"]
            and fresh[-1]["speed"] == fresh[-2]["speed"] == 0):
        return "normal"
    return "indeterminate"


def q04_signature(attempt: dict) -> dict:
    """What one R3 try shows: a missing reply, RAM words that differ from the
    written values (``lost``) or were not read (``unread``), the Y0 canary drop
    (an aux1 active edge in the window, or aux1 inactive before and active
    after) and an alarm on the reads after the move."""
    expected, got = attempt.get("expected") or {}, attempt.get("settings") or {}
    edges = attempt.get("edges") or ()
    return {"missing_reply": bool(attempt.get("missing_reply")),
            "lost": sorted(k for k, v in expected.items() if got.get(k) is not None and got.get(k) != v),
            "unread": sorted(k for k in expected if got.get(k) is None),
            "canary_drop": any(e.get("active") for e in edges) or (
                attempt.get("aux1_before") is False and attempt.get("aux1_after") is True),
            "alarm": bool(attempt.get("alarm"))}


def q04_class(attempt: dict) -> str:
    """R3 outcome of one try. 'reproduced': a RAM word lost, the canary dropped,
    or a missing reply without an alarm (alarm 5's silence keeps RAM, so a
    missing reply with an alarm and every word kept is 'indeterminate').
    'normal': the move ended ok with every reply, word and the canary kept.
    Otherwise 'indeterminate' (refused, words unread, failed move)."""
    if not isinstance(attempt, dict) or attempt.get("refused"):
        return "indeterminate"
    sig = q04_signature(attempt)
    if sig["lost"] or sig["canary_drop"]:
        return "reproduced"
    if sig["missing_reply"]:
        return "indeterminate" if sig["alarm"] else "reproduced"
    if sig["unread"] or not (attempt.get("terminal") or {}).get("ok"):
        return "indeterminate"
    return "normal"


# --------------------------------------------------------------------------
# Live helpers

class Live(tuning.Live):
    """Run state of one alarms-and-failures run on one drive (``address``)."""

    def __init__(self, console, run, baseline, args, timeout):
        tuning.Live.__init__(self, console, run, baseline, args, timeout)
        self.rng = random.Random(args.seed if getattr(args, "seed", None) is not None else 16)
        self.correction_s = -0.02  # Stop request minus requested delay, after the start frame (measured per trial).
        self.reproductions = 0
        self.power_cycle_required = False  # An R1/R3 reproduction: no further motion in this invocation.

        self.stop_unconfirmed = False
        self.action_unconfirmed = None
        self.last_stop = None

    def call(self, name, **kwargs):
        # A lost fast stop must also block the outer cleanup handlers.
        if self.stop_unconfirmed and name not in ("read-state", "release", "position-limits"):
            raise probe.BenchError("fast stop unconfirmed; no further writes")
        if name != "stop":
            return records.trial_command(self, super().call, name, **kwargs)
        self.stop_unconfirmed = True
        self.last_stop = None
        reply = super().call(name, **kwargs)
        self.last_stop = slim_terminal(reply)
        if not probe.stop_observed(reply):
            raise probe.BenchError("fast stop unconfirmed; no replay")
        self.stop_unconfirmed = False
        return reply

    def offset_us(self):
        """Controller minus host clock (us), from one bench view."""
        v = self.view()
        return v["now_us"] - time.monotonic() * 1e6

    def wait_until(self, controller_us, offset_us):
        delay = (controller_us - offset_us) / 1e6 - time.monotonic()
        if delay > 0:
            time.sleep(delay)


def prepared_stop(live):
    return tuning.prepared_stop(live)


def abort_stop(live):
    if not getattr(live, "stop_unconfirmed", False):
        prepared_stop(live)


def pick(reply: dict, keys) -> dict:
    """Selected fields of one reply (the call is made once)."""
    return {k: reply.get(k) for k in keys}


def write(live, key, value):
    return tuning.write(live, key, value)


def recover(live):
    handle = live.console.begin("recover", timeout_s=max(live.timeout, 10))
    if not handle.accepted:
        return {"ok": False, "result": live.console.wait(handle).get("result")}
    t = live.console.wait(handle, release=True)
    return {"ok": bool(t.get("ok")), "outcome": t.get("outcome") or t.get("result")}


def read_raw(live, address=None):
    """One read state reply (kept as raw for the bracket) and its sample."""
    reply = live.call("read-state", address=address or live.address)
    s = stops.sample(reply)
    if s:
        live.samples.append(s)
    return reply, s


def silence(live, terminal, offset_us):
    """Bounded diagnostics after a silent poll: reads at SILENCE_READS_S after
    the start ACK, each failed one followed by one recovery (at most three in
    all), the last read deciding by the Implement 3 rule."""
    poll = silent_poll(terminal)
    out = {"poll": poll, "reads": [], "recoveries": []}
    if poll is None or poll.get("ack_us") is None:
        return out
    need = True
    last = None
    for at_s in SILENCE_READS_S:
        live.wait_until(poll["ack_us"] + at_s * 1e6, offset_us)
        if need:
            out["recoveries"].append(recover(live))
        last, _ = read_raw(live)
        out["reads"].append(dict(read_window(last), at_s=at_s))
        need = not last.get("ok")
    if need and len(out["recoveries"]) < 3:
        out["recoveries"].append(recover(live))
    out["bracket"] = silence_bracket(poll, out["reads"])
    first = out["recoveries"][0]["ok"] if out["recoveries"] else None
    out["classification"] = classify_silence(terminal, first, last or {}, poll["ack_us"])
    return out


def clear_alarm(live) -> dict:
    """stop fast, two fresh reads (the alarm-clear witness), alarm-clear, one
    read, enable when released. An alarm that alarm-clear does not clear raises."""
    out = {"stop": prepared_stop(live).get("outcome")}
    time.sleep(0.3)
    reads = [read_raw(live)[1], read_raw(live)[1]]
    records.require_stopped_err5(reads, live.address)
    out["before"] = [{k: s[k] for k in ("motion", "alarm", "speed", "position_words")} for s in reads]
    reply = live.checked("alarm-clear", address=live.address)
    out["clear"] = {k: reply.get(k) for k in ("ok", "result", "outcome", "completion", "operation_id")}
    out["clear_ack_us"] = (reply.get("write_evidence") or {}).get("latest_us")
    out["clear_tx_us"] = (reply.get("write_evidence") or {}).get("earliest_us")
    _, s = read_raw(live)
    out["after"] = {k: s.get(k) for k in ("motion", "alarm", "speed")} if s else None
    if s is None or s["alarm"] or s["motion"] & ALARM:
        prepared_stop(live)
        raise probe.BenchError("alarm on drive %d not cleared by alarm-clear; the run stops (a restart may be needed)"
                               % live.address)
    time.sleep(1.1)  # HW-15 (wired bench 16 A3): accepted alarm-clear bytes start the 1 s enable wait.
    if s["motion"] & RUNNING:
        out["reconcile"] = prepared_stop(live).get("outcome")
    if s["motion"] & RELEASED:
        out["enable"] = live.checked("enable", address=live.address).get("outcome")
        time.sleep(1.1)
    out["settled"] = stops.sample(records.enabled_idle(live, live.address))
    return out


def reconcile(live) -> dict:
    """The prepared stop fast and a fresh stopped read (an uncertain result's conflict)."""
    return tuning.reconcile(live)


def move(live, steps, rpm, *, wait_terminal=True, timeout_s=30):
    """One finite relative move (ordinary advanced route); returns (handle, terminal or None)."""
    handle = live.console.begin("move-relative", move_args=(str(steps), "steps", "native", str(rpm), "configured"),
                                address=live.address, timeout_s=max(live.timeout, timeout_s))
    if not handle.accepted:
        return handle, {"refused": live.console.wait(handle).get("result")}
    if not wait_terminal:
        return handle, None
    return handle, live.console.wait(handle, release=True)


def settled_move(live, steps, rpm):
    """move() after the enable wait: a "busy" refusal (before any frame) is retried
    every 0.1 s for at most 1.5 s, since accepted enable or alarm-clear bytes hold
    starts for 1 s (HW-15)."""
    deadline = time.monotonic() + 1.5
    handle, terminal = move(live, steps, rpm)
    while terminal.get("refused") == "busy" and time.monotonic() < deadline:
        time.sleep(0.1)
        handle, terminal = move(live, steps, rpm)
    return handle, terminal


def alarm_trial(live) -> dict:
    """One alarm-5 latch: +ALARM_STEPS at ALARM_RPM with the lowered threshold,
    the silence diagnostics, Y0 edges (drive 4) and the clear."""
    tuning.headroom(live)
    tuning.motion_ready(live)
    offset = live.offset_us()
    v0 = live.view()
    try:
        _, terminal = settled_move(live, ALARM_STEPS, ALARM_RPM)
        trial = {"terminal": slim_terminal(terminal), "t0_us": v0["now_us"]}
        trial["silence"] = silence(live, terminal, offset)
        trial["clear"] = clear_alarm(live)
    except BaseException:
        abort_stop(live)
        raise
    v1 = live.view()
    trial["t1_us"] = v1["now_us"]
    found, lost = live.edges()
    trial["edges"] = [e for e in found if trial["t0_us"] <= e["at_us"] <= trial["t1_us"]]
    trial["lost_edges"] = [w for w in lost if w.get("to_us") and w["to_us"] >= trial["t0_us"]]
    return trial


def slim_terminal(t: dict) -> dict:
    keys = ("ok", "state", "outcome", "status", "detail", "execution", "completion", "polls", "started_us",
            "trigger_evidence", "failure_evidence", "last_observation", "refused", "raw_alarm", "raw_motion",
            "position_limits", "operation_id", "uncertain", "running_observed", "stop_execution", "stop_completion",
            "stop_outcome", "stop_recovery", "write_evidence", "action_kind", "address", "needs_stop", "stop_due_us",
            "stop_write_evidence", "stop_failure_evidence", "interrupted_by_stop")
    return {k: t.get(k) for k in keys if k in (t or {})}


def alarm_edges(trial: dict, polarity: int) -> dict:
    """The alarm edge inside the silence bracket and the clear edge, for Y0 = 1."""
    bracket = (trial.get("silence") or {}).get("bracket") or {}
    on_active = polarity == 1  # Polarity 0: Y0 on at the alarm -> aux1 inactive.
    alarm = edge_in(trial.get("edges") or [], on_active, bracket.get("ack_us"), bracket.get("first_answer_us"))
    clear_tx = (trial.get("clear") or {}).get("clear_tx_us")
    clear = edge_in(trial.get("edges") or [], not on_active, clear_tx, trial.get("t1_us")) if clear_tx else None
    return {"alarm_edge_us": alarm and alarm["at_us"],
            "alarm_after_ack_ms": alarm and round((alarm["at_us"] - bracket["ack_us"]) / 1000.0, 1),
            "inside": alarm is not None,
            "clear_edge_after_tx_ms": clear and round((clear["at_us"] - clear_tx) / 1000.0, 1)}


# --------------------------------------------------------------------------
# Cases

def owner_present(args) -> bool:
    """--owner-present: the owner is at the bench for a possible restart."""
    return bool(getattr(args, "owner_present", False))


def alarm_drives(args) -> tuple:
    """Drives that may latch alarm 5: drive 1 has no alarm-clear record, so it
    needs the owner present for a possible restart."""
    return OWNER_ALARM_DRIVES if owner_present(args) else ALARM_DRIVES


def case_regression(live, out):
    if live.address not in alarm_drives(live.args):
        out["not_run"] = "alarm 5 only on drives %s" % (alarm_drives(live.args),)
        return out
    base = tuning.baseline_value(live, THRESHOLD_KEY)
    write(live, THRESHOLD_KEY, 8)
    try:
        tuning.motion_ready(live)
        terminal, samples = tuning.relative(live, 2000, 120)
        out["move"] = slim_terminal(terminal)
        _, s = read_raw(live)
        out["after_move"] = s and {k: s[k] for k in ("motion", "alarm", "speed")}
        out["stop_1"] = prepared_stop(live).get("outcome")
        _, s = read_raw(live)
        latest = live.checked("drv").get("operation_id")
        reply = live.call("alarm-clear", address=live.address)
        out["clear_after_one_read"] = {"ok": reply.get("ok"), "result": reply.get("result"),
                                       "latest_before": latest, "latest_after": live.checked("drv").get("operation_id")}
        if reply.get("result") != "axis_conflict" or out["clear_after_one_read"]["latest_after"] != latest:
            raise probe.BenchError("clear after one read was not refused before TX")
        records.require_stopped_err5([s, read_raw(live)[1]], live.address)
        reply = live.checked("alarm-clear", address=live.address)
        out["clear_after_two_reads"] = {k: reply.get(k) for k in ("ok", "result", "outcome", "completion")}
        _, s = read_raw(live)
        out["after_clear"] = s and {k: s[k] for k in ("motion", "alarm", "speed")}
        out["enable_held"] = pick(live.call("enable", address=live.address), ("ok", "result"))
        try:
            out["tuning_held"] = tuning.refused_write(live, THRESHOLD_KEY, base)
        except probe.BenchError as refused:  # The setter's own prior read refuses first.
            out["tuning_held"] = {"accepted": False, "result": "axis_conflict" if "axis_conflict" in str(refused) else None,
                                  "error": str(refused)}
        out["stop_2"] = prepared_stop(live).get("outcome")
        out["stopped"] = probe.drive_reported_stopped(probe.observe_stopped(live.console, address=live.address,
                                                                            timeout_s=live.timeout, stable=True))
        out["enable_after"] = pick(live.call("enable", address=live.address), ("ok", "outcome"))
        time.sleep(1.1)
    except BaseException:
        abort_stop(live)
        raise
    finally:
        if not live.stop_unconfirmed:
            out["threshold_restored"] = write(live, THRESHOLD_KEY, base)
    return out


def case_alarm(live, cid, out):
    case = CASES[cid]
    if live.address not in alarm_drives(live.args):
        out["not_run"] = "alarm 5 only on drives %s" % (alarm_drives(live.args),)
        return out
    if case.get("owner") and live.address != OWNER:
        out["not_run"] = "Y0 timing needs drive 4"
        return out
    if not case.get("owner") and live.address == OWNER and cid == "A2":
        out["not_run"] = "A2 runs on drive 2 or on drive 1 with --owner-present"
        return out
    base = tuning.baseline_value(live, THRESHOLD_KEY)
    polarity = case.get("polarity", 0)
    try:
        if live.address == OWNER:
            tuning.set_y0(live, 1)
            if polarity:
                write(live, "io.output-polarity", polarity)
        write(live, THRESHOLD_KEY, ALARM_THRESHOLD)
        out["trials"] = []
        trials = live.args.repetitions or (3 if cid == "A1" else 2 if cid == "A2" else 1)
        for _ in range(trials):
            out["trials"].append(alarm_trial(live))
            if live.address == OWNER:
                out["trials"][-1]["y0"] = alarm_edges(out["trials"][-1], polarity)
        if cid == "A1" and "A3" in live.args.cases:
            out["a3"] = clear_start_series(live)
    finally:
        if not live.stop_unconfirmed:
            write(live, THRESHOLD_KEY, base)
            if live.address == OWNER:
                if polarity:
                    write(live, "io.output-polarity", tuning.baseline_value(live, "io.output-polarity"))
                tuning.set_y0(live, tuning.baseline_value(live, "io.y0"))
    out["check_move"] = check_move(live)
    return out


def check_move(live, steps=200):
    """A confirming +steps at 60 rpm after the threshold is back; drive-reported delta."""
    tuning.motion_ready(live)
    before = read_raw(live)[1]
    terminal, _ = tuning.relative(live, steps, 60)
    after = read_raw(live)[1]
    out = {"ok": terminal.get("ok"), "outcome": terminal.get("outcome")}
    if before and after:
        out["delta"] = stops.position(after) - stops.position(before)
        out["alarm"] = after["alarm"]
    if not terminal.get("ok"):
        out["reconcile"] = reconcile(live)
    return out


def clear_start_series(live) -> list:
    """A3: from a latched alarm 5 (threshold 1), stop fast, two reads, alarm-clear,
    one read, then a start at each delay after the clear's ACK. A start the drive
    acts on re-latches alarm 5 at once (threshold 1); one it ignores ends without
    RUNNING or alarm and is reconciled by stop fast."""
    rows = []
    latched = False
    for delay in live.args.delays or A3_DELAYS_S:
        if not latched:
            trial = alarm_trial_latched(live)
            if trial is None:
                rows.append({"delay_s": delay, "not_run": "no latched alarm"})
                continue
        tuning.motion_ready(live)
        out = {"delay_s": delay, "stop": prepared_stop(live).get("outcome")}
        time.sleep(0.3)
        records.require_stopped_err5([read_raw(live)[1], read_raw(live)[1]], live.address)
        offset = live.offset_us()
        v0 = live.view()
        reply = live.call("alarm-clear", address=live.address)
        e = reply.get("write_evidence") or {}
        out["clear"] = {"ok": reply.get("ok"), "outcome": reply.get("outcome"), "tx_us": e.get("earliest_us"),
                        "ack_us": e.get("latest_us")}
        _, s = read_raw(live)
        out["after_clear"] = s and {k: s[k] for k in ("motion", "alarm", "speed")}
        if not reply.get("ok") or s is None or s["alarm"]:
            prepared_stop(live)
            raise probe.BenchError("A3: alarm-clear did not clear drive %d" % live.address)
        live.wait_until(e["latest_us"] + delay * 1e6, offset)
        try:
            # Refusals are host decisions before any frame: the ordinary readiness
            # needs fresh reads after the clear (unavailable), and from image Q the
            # enable wait holds starts for 1 s (busy). The actual delay is recorded.
            refusals = []
            _, terminal = move(live, ALARM_STEPS, ALARM_RPM)
            while terminal.get("refused") and len(refusals) < 20:
                refusals.append({"result": terminal["refused"], "after_ack_ms": round(
                    ((time.monotonic() * 1e6 + offset) - e["latest_us"]) / 1000.0, 1)})
                if terminal["refused"] == "busy":
                    time.sleep(0.1)
                else:
                    tuning.motion_ready(live)
                _, terminal = move(live, ALARM_STEPS, ALARM_RPM)
            out["refusals"] = refusals
            out["refused_first"] = refusals[0]["result"] if refusals else None
            if terminal.get("refused"):
                out["acted"] = None
                rows.append(out)
                latched = False  # The clear stands; the next row latches again.
                continue
            out["terminal"] = slim_terminal(terminal)
            begin = started(terminal)
            out["start_after_ack_ms"] = None if begin is None else round((begin - e["latest_us"]) / 1000.0, 1)
            poll = silent_poll(terminal)
            out["acted"] = poll is not None or bool(terminal.get("running_observed"))
            if poll is not None:
                out["silence"] = silence(live, terminal, offset)
                latched = True
            else:
                out["reconcile"] = reconcile(live)
                latched = False
        except BaseException:
            abort_stop(live)
            raise
        v1 = live.view()
        found, _ = live.edges()
        out["clear_edge_after_tx_ms"] = None
        edge = edge_in([x for x in found if v0["now_us"] <= x["at_us"] <= v1["now_us"]], True, e.get("earliest_us"),
                       v1["now_us"])
        if edge and e.get("earliest_us"):
            out["clear_edge_after_tx_ms"] = round((edge["at_us"] - e["earliest_us"]) / 1000.0, 1)
        rows.append(out)
    if latched:
        rows.append({"final_clear": clear_alarm(live)})
    return rows


def alarm_trial_latched(live):
    """Latch alarm 5 without clearing it (the next A3 row clears it)."""
    tuning.motion_ready(live)
    offset = live.offset_us()
    try:
        _, terminal = settled_move(live, ALARM_STEPS, ALARM_RPM)
        if silent_poll(terminal) is None:
            reconcile(live)
            return None
        silence(live, terminal, offset)
    except BaseException:
        abort_stop(live)
        raise
    return terminal


def case_velocity_alarm(live, out):
    if live.address != OWNER:
        out["not_run"] = "A5 runs on drive 4"
        return out
    base = tuning.baseline_value(live, THRESHOLD_KEY)
    # The run uses the baseline JOG words (0x001D/3): a serial velocity start stages
    # them, and the alarm's recoveries end the binding of the velocity restore
    # snapshot, so running at the baseline words is what leaves them unchanged.
    rpm, acc, dec = (tuning.baseline_value(live, k) for k in records.SNAPSHOT_ROUTES["velocity"]["keys"])
    rpm = rpm - 65536 if rpm & 0x8000 else rpm
    try:
        out["snapshot"] = velocity.qualify_velocity(live, negative=False)  # Its velocity read is the restore snapshot.
        write(live, THRESHOLD_KEY, ALARM_THRESHOLD)
        out["words"] = velocity.qualify_velocity(live, negative=False)
        if out["words"][1:] != [acc, dec]:
            raise probe.BenchError("A5: stored JOG ramps %s differ from the baseline %s" % (out["words"][1:], [acc, dec]))
        if abs(rpm) > probe.VELOCITY_LEGACY_MAX_RPM:  # The D6 cell of prompt 14 names this one run.
            out["cell"] = live.checked("velocity-limits", host_args=velocity.cell_tokens(
                rpm, acc, dec, tuning.baseline_value(live, "drive.subdivision"), 1000, "normal"))
        live.read_state(live.address)
        offset = live.offset_us()
        v0 = live.view()
        handle = live.console.begin("velocity", velocity_args=(str(rpm), "rpm", "native", "1000", "configured", "normal"),
                                    address=live.address, timeout_s=max(live.timeout, 12))
        if not handle.accepted:
            out["refused"] = live.console.wait(handle).get("result")
            return out
        terminal = live.console.wait(handle, release=True)
        out["terminal"] = slim_terminal(terminal)
        out["silence"] = silence(live, terminal, offset)
        out["clear"] = clear_alarm(live)
        out["window_us"] = [v0["now_us"], live.view()["now_us"]]
    except BaseException:
        abort_stop(live)
        raise
    finally:
        if not live.stop_unconfirmed:
            write(live, THRESHOLD_KEY, base)
    return out


# --- F1-F3: HW-14 ---------------------------------------------------------

def stage_profile(live, acceleration, deceleration, speed=60):
    """Stage the 0x0021/5 words (ramps, speed, target 0) through `motion-profile stage`."""
    tuning.motion_ready(live)
    plan = records.restoration_plan(live.baseline, [{"drive": live.address, "key": "profile.acceleration", "index": None,
                                                     "candidate": None}], live.args.image_level, live.facts)
    step = dict(plan["steps"][0])
    words = [str(acceleration), str(deceleration), str(speed), "0", "0", "0", str(live.address)]
    step["write"] = {"command": "motion-profile-stage", "kwargs": {"host_args": tuple(words)},
                     "text": "motion-profile stage " + " ".join(words)}
    step["target"] = [acceleration, deceleration, speed, 0, 0]
    outcome = records.apply_write(live.console, step, timeout_s=live.timeout)
    # One stage writes the whole window; the planner keys its restore on profile.acceleration.
    live.run.field({"drive": live.address, "key": "profile.acceleration", "index": None},
                   baseline=(records.baseline_field(live.baseline, live.address, "profile.acceleration") or {}).get("value"))
    ending, _ = records.readback(live.console, step, timeout_s=live.timeout)
    if outcome["uncertain"] or not outcome["written"] or ending != step["target"]:
        raise probe.BenchError("profile stage %s: written %s uncertain %s readback %s" % (
            words, outcome["written"], outcome["uncertain"], ending))
    return ending


def install_limits(live, spec) -> dict:
    rpm, rate, ramp = spec["limits"]
    return live.checked("position-limits", host_args=("set", str(rpm), str(rate), str(ramp), "case", spec["case"]))


def ensure_limits(live, spec) -> dict | None:
    """Reinstall the named limits if an expiry event (a configuration change) ended them; None when current."""
    view = live.checked("position-limits")
    if view.get("source") == "installed" and view.get("case") == spec["case"]:
        return None
    return install_limits(live, spec)


def hw14_trial(live, n, member=False) -> dict:
    """One F1 try: +40000 at 2000 rpm, stop normal at a random host delay; on a
    failed stop, step 5 (eligibility, two fresh reads, the branch). ``member``
    (F3): the try begins with ``pre_start``'s io read and records every
    operation from it to the end of the try (the failed-stop member's chain)."""
    spec = HW14
    tuning.headroom(live)
    tuning.motion_ready(live)
    reinstalled = ensure_limits(live, spec)
    chain = None
    if member:
        pre = stops.pre_start(live, address=live.address)
        before = pre["state"]
        chain = {"io_read": pre["io_read"], "between": list(pre["between"]), "after": []}
    else:
        before = read_raw(live)[1]
    delay = hw14_delay(live.rng, spec["band_s"], live.correction_s)
    trial = {"n": n, "delay_s": round(delay, 4), "reinstalled": bool(reinstalled)}
    if chain is not None:
        trial["member"] = chain

    def fresh():
        reply, s = read_raw(live)
        if chain is not None:
            chain["after"].append({"command": "read-state", "operation_id": reply.get("operation_id")})
        return s
    t0 = time.monotonic()
    handle, _ = move(live, spec["steps"], spec["rpm"], wait_terminal=False)
    if not handle.accepted:
        trial["refused"] = live.console.wait(handle).get("result")
        return trial
    if chain is not None:
        chain["between"].append({"command": "move-relative", "operation_id": handle.operation_id, "motion": True})
    try:
        while time.monotonic() - t0 < delay:
            time.sleep(0.001)
        stop = live.console.begin("stop", stop_policy="normal", address=live.address, timeout_s=max(live.timeout, 10))
        stop_terminal = live.console.wait(stop) if stop.accepted else {"refused": live.console.wait(stop).get("result")}
        trial["stop_seen_s"] = time.monotonic()  # Host time of the stop's terminal (prompt 16 step 2's 2 s rule).
        move_terminal = live.console.wait(handle, release=True)
        trial["move"] = slim_terminal(move_terminal)
        trial["stop"] = slim_terminal(stop_terminal)
        trial["stop_id"] = stop.operation_id if stop.accepted else None
        begin = started(move_terminal)
        stop_tx = ((stop_terminal or {}).get("write_evidence") or {}).get("earliest_us")
        if begin and stop_tx:
            trial["stop_after_start_ms"] = round((stop_tx - begin) / 1000.0, 1)
            live.correction_s = 0.7 * live.correction_s + 0.3 * ((stop_tx - begin) / 1e6 - delay)
        trial["stop_ok"] = probe.stop_observed(stop_terminal)
        if trial["stop_ok"]:
            probe.observe_stopped(live.console, address=live.address, timeout_s=live.timeout, stable=True)
        else:
            trial["eligible"] = stop_eligible(stop_terminal, live.address)
            reads = [fresh()]
            time.sleep(0.2)
            reads.append(fresh())
            trial["fresh"] = [s and {k: s[k] for k in ("motion", "speed", "position_words")} for s in reads]
            trial["branch"] = fresh_branch(reads)
        after = fresh()
        if before and after:
            trial["delta"] = stops.position(after) - stops.position(before)
    except BaseException:
        abort_stop(live)
        raise
    return trial


def release_sequence(live, trial) -> dict:
    """F2: the release after the eligible, moving failed stop, then the documented reconciliation."""
    out = {}
    stop_id = trial.get("stop_id")
    try:
        reply = live.console.release_after_stop(stop_id, mechanics_permit_release=True, triggers_inhibited=True,
                                                timeout_s=max(live.timeout, 5))
        out["release"] = {k: reply.get(k) for k in ("ok", "result", "outcome", "completion", "raw_motion")}
        reads = [read_raw(live)[1]]
        time.sleep(0.3)
        reads.append(read_raw(live)[1])
        out["after_release"] = [s and {k: s[k] for k in ("motion", "speed", "position_words")} for s in reads]
        out["creep_after_release"] = fresh_branch(reads)
        out["enable_refused"] = pick(live.call("enable", address=live.address), ("ok", "result"))
        out["alarm_clear_refused"] = pick(live.call("alarm-clear", address=live.address), ("ok", "result"))
        out["stop_fast"] = prepared_stop(live).get("outcome")
        out["stopped"] = probe.drive_reported_stopped(probe.observe_stopped(live.console, address=live.address,
                                                                            timeout_s=live.timeout, stable=True))
        out["enable"] = pick(live.call("enable", address=live.address), ("ok", "outcome"))
        time.sleep(1.1)
        out["check_move"] = check_move(live)
    except BaseException:
        abort_stop(live)
        raise
    finally:
        if stop_id:
            live.call("release", operation_id=stop_id)
    return out


def stop_branch(live, trial) -> dict:
    """Reconcile a failed normal stop independently. Unreadable state ends live work."""
    branch = trial.get("branch")
    out = {"branch": branch}
    if branch == "unavailable":
        prepared_stop(live)
        raise probe.BenchError("failed stop with drive %d unreadable; live work ends" % live.address)
    out["stop_fast"] = prepared_stop(live).get("outcome")
    out["stopped"] = probe.drive_reported_stopped(probe.observe_stopped(live.console, address=live.address,
                                                                        timeout_s=live.timeout, stable=True))
    if trial.get("stop_id"):
        live.call("release", operation_id=trial["stop_id"])
    return out


def case_hw14(live, detail):
    """F1 with F2 at the first reproduction (F3 is ``case_hw14_input_stop``)."""
    f1 = detail.setdefault("F1", {})
    if live.address != OWNER:
        f1["not_run"] = "F1 runs on drive 4"
        return
    spec = HW14
    base_sub = tuning.baseline_value(live, "drive.subdivision")
    trials = f1.setdefault("trials", [])
    try:
        write(live, "drive.subdivision", spec["subdivision"])
        f1["profile"] = stage_profile(live, spec["ramp"], spec["ramp"])
        f1["limits"] = install_limits(live, spec)
        for n in range(spec["trials"]):
            trial = hw14_trial(live, n)
            trials.append(trial)
            if trial.get("refused"):
                break
            if trial.get("stop_ok"):
                if trial.get("stop_id"):
                    live.call("release", operation_id=trial["stop_id"])
                continue
            reproduced = trial.get("eligible") and trial.get("branch") == "moving"
            if reproduced:
                live.reproductions += 1
                detail["F2"] = release_sequence(live, trial)
                break  # Stop at the first reproduction (Implement 2).
            trial["step5"] = stop_branch(live, trial)
    finally:
        live.call("position-limits", host_args=("default",))
        if not live.stop_unconfirmed:
            write(live, "drive.subdivision", base_sub)


def failed_stop_member(live, trial) -> dict:
    """The named failed-stop member of an F3 try (``records.FAILED_STOP_EFFECT``)."""
    chain = trial["member"]
    return {"output": "mosfet2", "terminal": "x3", "effect": records.FAILED_STOP_EFFECT, "function": F3["function"],
            "polarity": 0, "address": live.address, "operation_id": trial.get("stop_id"), "failed_stop": trial.get("stop"),
            "io_read": chain["io_read"], "between": list(chain["between"]), "after": list(chain["after"])}


def input_stop_sequence(live, trial) -> dict:
    """F3 on an eligible, moving failed stop: one interlocked mosfet2 pulse
    (X3 = 6, emergency stop) with the failed-stop member, read state for F3
    watch_s, then always the prepared stop fast: it ends any remaining motion
    and its observed completion reconciles the stop's conflict. The pulse is
    skipped after pulse_by_s and the watch ends by stop_by_s, so the stop fast
    goes out within 2 s of the failed stop's terminal (prompt 16 step 2)."""
    spec = F3
    seen = trial["stop_seen_s"]
    out, rows = {}, []
    try:
        if time.monotonic() - seen > spec["pulse_by_s"]:
            out["skipped"] = "more than %.1f s after the failed stop's terminal" % spec["pulse_by_s"]
            return out
        live.record["running_members"] = [failed_stop_member(live, trial)]
        try:
            reply = records.bench_on(live.console, "mosfet2", spec["hold_ms"], live.record, timeout_s=live.timeout)
        finally:
            live.record["running_members"] = []
        live.views.append(reply)
        on_host = time.monotonic()
        on = records._bench_view(reply)["outputs"]["mosfet2"]
        entry = live.record["interlock"][-1]
        out.update(on_us=on["on_us"], on_after_terminal_s=round(on_host - seen, 3),
                   interlock={k: entry.get(k) for k in ("row", "reason", "age_at_on_ms")},
                   member_row=next((p for p in entry.get("participants") or [] if p.get("address") == live.address), None))
        while time.monotonic() - on_host < spec["watch_s"] and time.monotonic() - seen < spec["stop_by_s"] - 0.1:
            reply, s = read_raw(live)
            rows.append(dict(state_row(round(time.monotonic() - on_host, 3), s), started_us=_read_started(reply)))
        view = live.view()
        o = next((x for x in view.get("outputs", []) if x.get("name") == "mosfet2"), {})
        out["off_us"] = o.get("off_us") if o.get("on_us") == on["on_us"] and not o.get("active") else None
    except records.InterlockRefused as error:
        out.update(interlock_refused=error.entry.get("reason"), interlock_row=error.entry.get("row"),
                   refusal=error.entry.get("refusal"))
    finally:
        out["rows"] = rows
        out["stop_fast_after_terminal_s"] = round(time.monotonic() - seen, 3)
        out["stop_fast"] = prepared_stop(live).get("outcome")
        try:
            out["stopped"] = probe.drive_reported_stopped(probe.observe_stopped(live.console, address=live.address,
                                                                                timeout_s=live.timeout, stable=True))
        finally:
            if trial.get("stop_id"):
                live.call("release", operation_id=trial["stop_id"])
    out["outcome"] = input_stop_outcome(rows, out.get("on_us"))
    return out


def input_stop_outcome(rows: list, on_us) -> str:
    """F3 from the read state rows after the ON (``state_row`` plus ``started_us``):
    the last row and the latest row that began at least F3 apart_us before it.
    'ended': RUNNING clear in both at one position; 'frozen': RUNNING at one
    position; 'creeping': the position changed; 'indeterminate': no such pair."""
    good = [r for r in rows or () if r and r.get("motion") is not None and r.get("position") is not None and
            type(r.get("started_us")) is int and type(on_us) is int and r["started_us"] > on_us]
    if not good:
        return "indeterminate"
    last = good[-1]
    earlier = [r for r in good[:-1] if last["started_us"] - r["started_us"] >= F3["apart_us"]]
    if not earlier:
        return "indeterminate"
    first = earlier[-1]
    if first["position"] != last["position"]:
        return "creeping"
    return "frozen" if (first["motion"] | last["motion"]) & RUNNING else "ended"


def case_hw14_input_stop(live, detail):
    """F3: F1's creep reproduced again with X3 = 6 on drive 4, then one
    interlocked mosfet2 pulse (``input_stop_sequence``). X3, the subdivision,
    the profile words and the limits go back; X3 is read back against its
    baseline word. A failed stop that is not eligible and moving takes step 5
    (``stop_branch``), as in F1."""
    out = detail.setdefault("F3", {})
    if live.address != OWNER:
        out["not_run"] = "F3 runs on drive 4"
        return
    spec = HW14
    base_sub = tuning.baseline_value(live, "drive.subdivision")
    base_x3 = tuning.baseline_value(live, "io.x3")
    trials = out.setdefault("trials", [])
    try:
        out["x3"] = write(live, "io.x3", F3["function"])
        # Session checks on the idle bus after the I/O write: the interlock
        # refuses to compute them during the creep (session_checks_missing).
        live.record["declarations"] = records.check_declarations(live.console, timeout_s=live.timeout)
        live.record["input_agreement"] = records.check_input_agreement(live.console, timeout_s=live.timeout)
        out["session_checks"] = {k: live.record[k]["verdict"] for k in ("declarations", "input_agreement")}
        if set(out["session_checks"].values()) != {"PASS"}:
            raise probe.BenchError("F3 session checks failed: %s" % out["session_checks"])
        records.use_drive(live.console, live.address, timeout_s=live.timeout)
        write(live, "drive.subdivision", spec["subdivision"])
        out["profile"] = stage_profile(live, spec["ramp"], spec["ramp"])
        out["limits"] = install_limits(live, spec)
        for n in range(spec["trials"]):
            trial = hw14_trial(live, n, member=True)
            trials.append(trial)
            if trial.get("refused"):
                break
            if trial.get("stop_ok"):
                if trial.get("stop_id"):
                    live.call("release", operation_id=trial["stop_id"])
                continue
            if trial.get("eligible") and trial.get("branch") == "moving":
                live.reproductions += 1
                out["input_stop"] = input_stop_sequence(live, trial)
                break  # Stop at the first reproduction.
            trial["step5"] = stop_branch(live, trial)
    finally:
        live.call("position-limits", host_args=("default",))
        if not live.stop_unconfirmed:
            try:
                out["x3_restored"] = write(live, "io.x3", base_x3)
                out["x3_baseline"] = base_x3
            finally:
                write(live, "drive.subdivision", base_sub)


# --- R2: Q05 --------------------------------------------------------------

def q05_attempt(live, rpm) -> dict:
    """One Q05 move at ``rpm``: read-state sampling at POLL_S until the move ends or
    watch_s; persistent RUNNING past the move's end is ended by stop fast."""
    spec = Q05
    tuning.headroom(live)
    tuning.motion_ready(live)
    reinstalled = ensure_limits(live, spec)
    before = read_raw(live)[1]
    v0 = live.view()
    out = {"rpm": rpm, "reinstalled": bool(reinstalled)}
    handle, _ = move(live, spec["steps"], rpm, wait_terminal=False)
    if not handle.accepted:
        out["refused"] = live.console.wait(handle).get("result")
        return out
    samples = []
    began = time.monotonic()
    try:
        while handle.terminal is None and time.monotonic() - began < spec["watch_s"]:
            s = read_raw(live)[1]
            samples.append((round(time.monotonic() - began, 3), s))
            if not out.get("aux1_while_running") and time.monotonic() - began > 1.0 and s and s["motion"] & RUNNING:
                out["aux1_while_running"] = live.view()["input"]["active"]  # The Y0 level during the stuck RUNNING.
            time.sleep(POLL_S)
        stuck = handle.terminal is None
        late = [s for at, s in samples if at > 1.0 and s]
        out["stuck_running"] = stuck and bool(late) and all(s["motion"] & RUNNING for s in late)
        if stuck:
            out["stop"] = slim_terminal(live.call("stop", stop_policy="fast", address=live.address))
        terminal = live.console.wait(handle, release=True)
        out["terminal"] = slim_terminal(terminal)
        if not terminal.get("ok") and not stuck:
            out["reconcile"] = reconcile(live)
        after = [read_raw(live)[1] for _ in range(3)]
        out["after"] = [s and {k: s[k] for k in ("motion", "speed", "position_words")} for s in after]
        out["branch"] = fresh_branch(after)
        if out["branch"] != "stopped":
            extra = []
            probe.observe_stopped(live.console, address=live.address, timeout_s=live.timeout, stable=True,
                                  on_sample=lambda reply: extra.append(stops.sample(reply)))
            out["settled"] = extra
        if before and after[-1]:
            out["delta"] = stops.position(after[-1]) - stops.position(before)
    except BaseException:
        abort_stop(live)
        raise
    v1 = live.view()
    found, _ = live.edges()
    out["edges"] = [e for e in found if v0["now_us"] <= e["at_us"] <= v1["now_us"]]
    out["samples"] = [(at, s and {k: s[k] for k in ("motion", "speed", "position_words", "outputs", "windows")})
                      for at, s in samples]
    return out


def case_q05(live, out):
    if live.address != OWNER:
        out["not_run"] = "R2 runs on drive 4"
        return out
    spec = Q05
    base_sub = tuning.baseline_value(live, "drive.subdivision")
    try:
        write(live, "drive.subdivision", spec["subdivision"])
        out["profile"] = stage_profile(live, spec["ramp"], spec["ramp"])
        out["limits"] = install_limits(live, spec)
        out["rows"] = []
        for y0 in (2, 4):
            tuning.set_y0(live, y0)
            for _ in range(spec["attempts"]):
                out["rows"].append(dict(q05_attempt(live, spec["rpm"]), y0=y0))
        tuning.set_y0(live, 2)
        for _ in range(spec["attempts"]):
            out["rows"].append(dict(q05_attempt(live, spec["control_rpm"]), y0=2, control=True))
    finally:
        live.call("position-limits", host_args=("default",))
        if not live.stop_unconfirmed:
            tuning.set_y0(live, tuning.baseline_value(live, "io.y0"))
            write(live, "drive.subdivision", base_sub)
    return out


# --- R1: HW-01, R3: Q04 ----------------------------------------------------

def current(live, key):
    """Fresh value of one baseline field (its group read), or None when unread."""
    field = records.baseline_field(live.baseline, live.address, key)
    entry = records.read_group(live.console, live.address, field["read"], timeout_s=live.timeout)
    return records.field_value(field, entry.get("raw"))


def put(live, key, value):
    """write() only when the fresh value differs (a reset may have reverted it already)."""
    if current(live, key) == value:
        return value
    return write(live, key, value)


def set_custom(live, word):
    """0x004F custom output word. A set bit 0 needs Y0 = 9 (core custom
    dependency): set Y0 first and clear the bit first."""
    if velocity.io_words(live)[probe.IO_FIELDS.index("custom")] != word:
        write(live, "io.custom", word)


def reproduced(live, out):
    """Mark an R1/R3 reproduction: an owner power cycle before any further motion."""
    live.reproductions += 1
    live.power_cycle_required = True
    out["power_cycle_required"] = True


def hw01_attempt(live, out) -> dict:
    """One R1 try into ``out``: +3000 at 60 rpm, ``position interrupt`` of it at
    about 1.75 s after acceptance (interrupt_trial's calls), read state every
    POLL_S for 6 s with the aux1 level at each RUNNING read (Y0 = 2), stop normal,
    three fresh reads. A reproduction gets the prepared stop fast once and three
    reads; release and enable are not tried (the host holds the conflict).
    Otherwise the prepared stop and a stopped read settle the interlock."""
    spec = HW01
    tuning.headroom(live)
    live.call("motion-profile", host_args=("forget",))
    tuning.motion_ready(live)  # Config, state, a fresh profile read and the start-speed relation.
    before = read_raw(live)[1]
    out["position_before"] = before and stops.position(before)
    v0 = live.view()
    handle, refused = move(live, spec["steps"], spec["rpm"], wait_terminal=False, timeout_s=40)
    if not handle.accepted:
        out["refused"] = refused["refused"]
        return out
    accepted = time.monotonic()
    out["original_id"] = handle.operation_id
    held = [handle]
    try:
        out["running_seen"] = stops.wait_running(live, accepted, spec["interrupt_s"], address=live.address)
        if not out["running_seen"]:
            raise probe.BenchError("R1 lacks a RUNNING witness for interrupt")
        interrupt = live.console.begin("position-interrupt", host_args=(str(handle.operation_id),),
                                       timeout_s=max(live.timeout, 40))
        out["interrupt_at_s"] = round(time.monotonic() - accepted, 3)
        out["interrupt_accepted"] = interrupt.accepted
        if interrupt.accepted:
            held.append(interrupt)
        else:
            refusal = interrupt.terminal if isinstance(interrupt.terminal, dict) else {}
            out["interrupt_refusal"] = {k: refusal.get(k) for k in ("ok", "result", "reason")}
        began = time.monotonic()
        rows, aux1 = [], []
        while time.monotonic() - began < spec["wait_s"]:
            s = read_raw(live)[1]
            t = round(time.monotonic() - began, 3)
            rows.append(state_row(t, s))
            if s and s["motion"] & RUNNING:
                aux1.append([t, live.view()["input"]["active"]])  # Y0 = 2 on while RUNNING -> aux1 inactive.
            time.sleep(POLL_S)
        out["rows"], out["aux1_running"] = rows, aux1
        stop = live.console.begin("stop", stop_policy="normal", address=live.address, timeout_s=max(live.timeout, 10))
        if stop.accepted:
            held.append(stop)
            stop_terminal = live.console.wait(stop)
        else:
            stop_terminal = {"refused": live.console.wait(stop).get("result")}
        out["stop"] = slim_terminal(stop_terminal)
        out["after"] = [state_row(round(time.monotonic() - began, 3), read_raw(live)[1]) for _ in range(3)]
        out["original"] = slim_terminal(live.console.wait(handle))
        if interrupt.accepted:
            out["interrupt"] = slim_terminal(live.console.wait(interrupt))
        cls = hw01_class(rows, stop_terminal, out["after"])
        out["class"] = "indeterminate" if cls == "normal" and not interrupt.accepted else cls
        if out["class"] == "reproduced":
            out["stop_fast"] = slim_terminal(prepared_stop(live))
            out["after_stop_fast"] = [state_row(round(time.monotonic() - began, 3), read_raw(live)[1])
                                      for _ in range(3)]
        else:
            out["settle"] = stops.reconcile(live, [live.address])
    except BaseException:
        abort_stop(live)
        raise
    v1 = live.view()
    found, lost = live.edges()
    out["edges"] = [e for e in found if v0["now_us"] <= e["at_us"] <= v1["now_us"]]
    out["lost_edges"] = [w for w in lost if w.get("to_us") and w["to_us"] >= v0["now_us"]]
    for h in held:
        live.call("release", operation_id=h.operation_id)
    return out


def case_hw01(live, out):
    """R1: the HW-01 sequence at most 20 times; stop at the first reproduction."""
    if not owner_present(live.args):
        out["not_run"] = CASES["R1"]["reason"]
        return out
    if live.address != OWNER:
        out["not_run"] = "R1 runs on drive 4"
        return out
    spec = HW01
    base_sub = tuning.baseline_value(live, "drive.subdivision")
    attempts = out.setdefault("attempts", [])
    try:
        out["subdivision"] = put(live, "drive.subdivision", spec["subdivision"])
        tuning.set_y0(live, spec["y0"])
        out["profile"] = stage_profile(live, spec["ramp"], spec["ramp"])
        for n in range(spec["attempts"]):
            attempt = {"n": n}
            attempts.append(attempt)  # Kept when the try raises.
            hw01_attempt(live, attempt)
            if attempt.get("refused"):
                break
            if attempt.get("class") == "reproduced":
                reproduced(live, attempt)
                out["power_cycle_required"] = True
                break  # Stop at the first reproduction (Implement 2).
    finally:
        if live.stop_unconfirmed:
            out["cleanup"] = "deferred after unconfirmed fast stop"
        elif out.get("power_cycle_required"):
            # Setting writes need a stopped drive; the power cycle reverts the RAM words.
            out["cleanup"] = "deferred to the owner power cycle (Y0 and subdivision are RAM words)"
        else:
            tuning.set_y0(live, tuning.baseline_value(live, "io.y0"))
            put(live, "drive.subdivision", base_sub)
    return out


def q04_settings(live) -> dict:
    """Fresh reads of the RAM words a reset-like event reverts: subdivision, the
    I/O words (Y0 function, custom word) and the 0x0020-0x0025 profile words."""
    io = records.read_group(live.console, live.address, "io", timeout_s=live.timeout).get("raw")
    out = {"subdivision": current(live, "drive.subdivision"), "io": io,
           "y0": io[probe.IO_FIELDS.index("y0")] if io else None,
           "custom": io[probe.IO_FIELDS.index("custom")] if io else None}
    live.call("motion-profile", host_args=("forget",))
    live.call("read-config", address=live.address)
    live.read_state(live.address)
    profile = records.read_group(live.console, live.address, "motion-profile", timeout_s=live.timeout).get("raw")
    out["profile"] = profile
    # The move writes 0x0021/5 (ramps, speed, target); a reset reverts them to the stored words.
    out["ramps_speed"] = list(profile[1:4]) if isinstance(profile, list) and len(profile) == 6 else None
    return out


def q04_attempt(live, out, ramp) -> dict:
    """One R3 try into ``out``: +20000 at 2700 rpm with ramps ``ramp``, read
    state every POLL_S until the move ends or watch_s. A failed poll gets one
    explicit recover and a read state at least CLASSIFY_AFTER_S after the start
    ACK; the move is never resent. Then the alarm clear or the prepared stop,
    the RAM words read back, the aux1 edges of the window and ``q04_class``."""
    spec = Q04
    tuning.headroom(live)
    tuning.motion_ready(live)
    out["reinstalled"] = bool(ensure_limits(live, spec))
    out["expected"] = {"subdivision": spec["subdivision"], "y0": spec["y0"], "custom": spec["custom"],
                       "ramps_speed": [ramp, ramp, spec["rpm"]]}
    before = read_raw(live)[1]
    out["position_before"] = before and stops.position(before)
    offset = live.offset_us()
    v0 = live.view()
    out["aux1_before"] = v0["input"]["active"]  # Canary on: Y0 on -> aux1 inactive.
    handle, refused = move(live, spec["steps"], spec["rpm"], wait_terminal=False)
    if not handle.accepted:
        out["refused"] = refused["refused"]
        return out
    began = time.monotonic()
    rows, failed, failed_at = [], None, None
    try:
        while handle.terminal is None and time.monotonic() - began < spec["watch_s"]:
            reply, s = read_raw(live)
            rows.append(state_row(round(time.monotonic() - began, 3), s))
            if not reply.get("ok"):
                failed_at = time.monotonic()
                failed = {k: reply.get(k) for k in ("result", "outcome", "detail")}
                break
            time.sleep(POLL_S)
        out["rows"], out["failed_read"] = rows, failed
        early = handle.terminal or {}
        failed_silent = bool(failed) and (failed.get("outcome") == "transport_error" or
                                          failed.get("result") == "recovery_required")
        silent = failed_silent or early.get("outcome") == "transport_error"
        if silent:
            failed_at = failed_at or time.monotonic()
            out["recover"] = recover(live)
            terminal = live.console.wait(handle, release=True)
            ack = (terminal.get("trigger_evidence") or {}).get("latest_us")
            if ack is not None:
                live.wait_until(ack + CLASSIFY_AFTER_S * 1e6, offset)
            else:  # The ACK preceded the failure.
                time.sleep(max(0.0, CLASSIFY_AFTER_S - (time.monotonic() - failed_at)))
            reply, s = read_raw(live)
            window = read_window(reply)
            out["deciding_read"] = dict(window, row=state_row(None, s), after_ack_ms=None if ack is None or
                                        window["start_us"] is None else round((window["start_us"] - ack) / 1000.0, 1))
        else:
            terminal = live.console.wait(handle, release=True)
        out["terminal"] = slim_terminal(terminal)
        out["missing_reply"] = (failed or {}).get("outcome") == "transport_error" or \
            terminal.get("outcome") == "transport_error"
        if silent and not reply.get("ok"):
            out["unavailable"] = True
            out["class"] = q04_class(out)
            reproduced(live, out)
            raise probe.BenchError("R3: drive %d unreadable after the silence; live work ends" % live.address)
        after = read_raw(live)[1]
        out["after"] = state_row(None, after)
        out["alarm"] = bool(after and (after["alarm"] or after["motion"] & ALARM))
        if out["alarm"]:
            out["alarm_clear"] = clear_alarm(live)
        elif not terminal.get("ok"):
            out["reconcile"] = reconcile(live)
        out["settings"] = q04_settings(live)
    except BaseException:
        abort_stop(live)
        raise
    v1 = live.view()
    out["aux1_after"] = v1["input"]["active"]
    found, lost = live.edges()
    out["edges"] = [e for e in found if v0["now_us"] <= e["at_us"] <= v1["now_us"]]
    out["lost_edges"] = [w for w in lost if w.get("to_us") and w["to_us"] >= v0["now_us"]]
    out["signature"] = q04_signature(out)
    out["class"] = q04_class(out)
    if out["class"] == "reproduced":
        reproduced(live, out)
    return out


def case_q04(live, out):
    """R3: the Q04 move at most three times, stop at the first reproduction; then
    the 500/500 control once unless a power cycle is required."""
    if not owner_present(live.args):
        out["not_run"] = CASES["R3"]["reason"]
        return out
    if live.address != OWNER:
        out["not_run"] = "R3 runs on drive 4"
        return out
    spec = Q04
    base = {k: tuning.baseline_value(live, k) for k in ("drive.subdivision", "io.y0", "io.custom")}
    attempts = out.setdefault("attempts", [])
    try:
        out["subdivision"] = put(live, "drive.subdivision", spec["subdivision"])
        tuning.set_y0(live, spec["y0"])  # Y0 before the custom bit (core custom dependency).
        set_custom(live, spec["custom"])
        out["profile"] = stage_profile(live, spec["ramp"], spec["ramp"])
        out["limits"] = install_limits(live, spec)
        for n in range(spec["attempts"]):
            attempt = {"n": n, "ramp": spec["ramp"]}
            attempts.append(attempt)  # Kept when the try raises.
            q04_attempt(live, attempt, spec["ramp"])
            if attempt.get("refused") or attempt.get("class") == "reproduced":
                break
        if live.power_cycle_required:
            out["control"] = {"not_run": POWER_CYCLE}
        elif not any(a.get("refused") for a in attempts):
            # Ramp 500 is inside the q04 limits (minimum ramp 100); the stage may end the install, reinstalled per try.
            out["control_profile"] = stage_profile(live, spec["control_ramp"], spec["control_ramp"])
            out["control"] = {"n": 0, "ramp": spec["control_ramp"], "control": True}
            q04_attempt(live, out["control"], spec["control_ramp"])
    finally:
        live.call("position-limits", host_args=("default",))
        if live.stop_unconfirmed:
            out["cleanup"] = "deferred after unconfirmed fast stop"
        elif any(a.get("unavailable") for a in attempts + [out.get("control") or {}]):
            out["cleanup"] = "deferred: drive 4 unreadable; the owner power cycle reverts the RAM words"
        else:
            set_custom(live, base["io.custom"])  # The custom bit off before Y0 leaves 9.
            tuning.set_y0(live, base["io.y0"])
            put(live, "drive.subdivision", base["drive.subdivision"])
    return out


def run_cases(live, args, cases):
    detail = {"cases": {}, "address": live.address}
    live.partial = detail["cases"]
    live.record["input_agreement"] = records.check_input_agreement(live.console, timeout_s=live.timeout)
    records.use_drive(live.console, live.address, timeout_s=live.timeout)
    live.call("position-limits", host_args=("default",))
    for cid in cases:
        kind = CASES[cid]["kind"]
        try:
            if kind == "not-run":
                detail["cases"][cid] = {"note": CASES[cid]["reason"]}
            elif live.power_cycle_required and kind in MOTION_KINDS:
                detail["cases"][cid] = {"not_run": POWER_CYCLE}
            elif kind == "regression":
                case_regression(live, detail["cases"].setdefault(cid, {}))
            elif kind == "alarm":
                case_alarm(live, cid, detail["cases"].setdefault(cid, {}))
            elif kind == "clear-start" and "A1" not in cases:
                detail["cases"][cid] = {"not_run": "A3 runs inside A1"}
            elif kind == "velocity-alarm":
                case_velocity_alarm(live, detail["cases"].setdefault(cid, {}))
            elif kind == "hw14":
                case_hw14(live, detail["cases"])
            elif kind == "hw14-input-stop":
                case_hw14_input_stop(live, detail["cases"])
            elif kind == "q05":
                case_q05(live, detail["cases"].setdefault(cid, {}))
            elif kind == "hw01":
                case_hw01(live, detail["cases"].setdefault(cid, {}))
            elif kind == "q04":
                case_q04(live, detail["cases"].setdefault(cid, {}))
        except BaseException:
            abort_stop(live)
            raise
    detail["relay_operations"] = live.relay_operations
    return detail


# --------------------------------------------------------------------------
# Plan and verdicts

def plan(args, baseline, facts_):
    """Scenario-record fields of one alarms-and-failures run, before any port access."""
    address = args.address
    keys = {}  # Key -> candidate; the I/O candidates order the restoration under the custom dependency.
    for cid in args.cases:
        kind = CASES[cid]["kind"]
        if kind in ("hw01", "q04") and not (owner_present(args) and address == OWNER):
            continue  # NOT RUN: no write.
        if kind in ("regression", "alarm", "velocity-alarm"):
            keys.setdefault(THRESHOLD_KEY, None)
        if address == OWNER and kind in ("alarm", "q05", "hw01"):
            keys.setdefault("io.y0", None)
        if cid == "A4":
            keys.setdefault("io.output-polarity", None)
        if kind in ("hw14", "hw14-input-stop", "q05", "hw01", "q04"):
            keys.setdefault("drive.subdivision", None)
        if kind == "hw14-input-stop" and address == OWNER:
            keys["io.x3"] = F3["function"]
        if kind == "q04":
            keys["io.y0"], keys["io.custom"] = Q04["y0"], Q04["custom"]
    write_list = [{"drive": address, "key": k, "index": None, "candidate": keys[k]} for k in sorted(keys)]
    write_list += [{"drive": address, "key": k, "index": None, "candidate": None}
                   for k in ("profile.acceleration", "profile.deceleration", "profile.speed", "profile.target")]
    if "A5" in args.cases:
        write_list += [{"drive": address, "key": k, "index": None, "candidate": None}
                       for k in records.SNAPSHOT_ROUTES["velocity"]["keys"]]
    # A5's velocity run writes the JOG words; its first velocity read is the restore snapshot.
    restoration = records.restoration_plan(baseline, write_list, args.image_level, facts_,
                                           context={"snapshots": {"velocity": True}} if "A5" in args.cases else None)
    cases = [{"id": c, "required": True, "assertion": CASES[c]["assertion"], "required_levels": list(CASES[c]["levels"])}
             for c in args.cases]
    commands = ["position limits default (host, local)",
                "per case the setters of its fields (tuning filters set deviation-threshold, io set y0|output-polarity|x3, "
                "driver set subdivision, motion-profile stage) with their fresh reads and stated facts, each read back",
                "alarm trial: read config, read state, motion-profile read, start-speed relation, bench, move relative 2000 "
                "steps native 60 configured; recover and read state at 1.4, 1.7, 2.0 s after the start ACK (at most three "
                "recoveries); stop fast; read state x2; alarm-clear; read state; enable if released",
                "A3: alarm-clear, read state, move relative 2000 at 0.2/0.5/1.0 s after the clear ACK",
                "A5: velocity read, velocity qualification install, velocity 60 rpm native 1000 configured normal",
                "F1: position limits set 2000 133334 100 case hw14; move relative 40000 steps native 2000 configured; "
                "stop normal 4 at a random delay; failed stop: read state x2, step 5; F2 motor-release after-stop ID "
                "mechanics-permit-release triggers-inhibited, enable, alarm-clear, stop fast, enable, +200",
                "F3 (drive 4): io set x3 6 4 with its stated facts; wiring of 1, 2, 4; io read and read config of 1, 2, "
                "4; F1's setup; per try: io read 4, read config 4, read state 4, move relative 40000 steps native 2000 "
                "configured, stop normal 4; an eligible, moving failed stop: interlock (io read and read state of 1 "
                "and 2, read state of 4, drv, bench) with the failed-stop member, bench on mosfet2 200, read state 4 "
                "for 0.6 s, bench; stop fast 4 within 2 s of the failed stop's terminal; release; io set x3 0 4",
                "R2: position limits set 2000 1706667 100 case q05; move relative 12800 steps native 900|2000 configured; "
                "read state every 50 ms for 3 s; stop fast on persistent RUNNING",
                "R1 (owner present, drive 4): driver set subdivision 1000 if different, io set y0 2, motion-profile stage "
                "100 100 60 0 0 0 4; per try: motion-profile forget, read config, read state, motion-profile read, "
                "start-speed relation, move relative 3000 steps native 60 configured, read state to RUNNING, position "
                "interrupt ID at about 1.75 s, read state every 50 ms for 6 s (bench at each RUNNING read), stop normal 4, "
                "read state x3; reproduced: stop fast 4 once, read state x3, no release or enable, owner power cycle; "
                "else stop fast and a stopped read; at most 20 tries",
                "R3 (owner present, drive 4): driver set subdivision 4000, io set y0 9, io set custom 1, motion-profile "
                "stage 100 100 60 0 0 0 4, position limits set 2700 180000 100 case q04; per try: move relative 20000 "
                "steps native 2700 configured, read state every 50 ms to the end or 3 s; a failed poll: recover once, read "
                "state at least 2.0 s after the start ACK, no resend; alarm-clear or stop fast; driver read, io read, "
                "motion-profile read; at most 3 tries; control: motion-profile stage 500 500 60 0 0 0 4 and the same move "
                "once; position limits default, io set custom 0, io set y0 0, driver set subdivision 1000",
                "restoration: position limits default, stop fast, verify stable position and no alarm, "
                "enable if released and verify again, the plan"]
    bounds = {"address": address, "alarm_drives": list(alarm_drives(args)), "alarm_move": [ALARM_STEPS, ALARM_RPM],
              "silence_reads_s": list(SILENCE_READS_S), "hw14": dict(HW14), "f3": dict(F3), "q05": dict(Q05),
              "hw01": dict(HW01),
              "q04": dict(Q04), "owner_present": owner_present(args),
              "exposure": "finite moves end by themselves; a creep or persistent RUNNING ends with stop fast within 2 s "
                          "of the failed stop's terminal; R1 persistent RUNNING gets one stop fast and an owner power "
                          "cycle; an R3 reset-like event ends the 20000-increment move; free shaft (D11)"}
    expected = {"drive-reported": "alarm words, motion words, positions, stop and move terminals, R3 RAM words "
                                  "read back (alarms.json)",
                "controller-timestamped": "aux1 edges against the silence bracket and the clear; aux1 level during R1 "
                                          "RUNNING; the R3 canary edge; F3's mosfet2 on/off times against the "
                                          "failed stop's terminal",
                "sent": "refusals leave the latest operation unchanged; raw TX stop frames",
                "acknowledged": "stop normal echoes and their wire times after the start frame"}
    return write_list, restoration, cases, commands, bounds, expected, []


def _verdicts(run, cid, levels, verdict, reason, ev=("alarms.json",)):
    for i, level in enumerate(levels):  # The case reason is recorded once.
        run.verdict(cid, level, verdict, reason if i == 0 else None, list(ev))


def q05_verdicts(rows, error):
    """Score the failed moves, independent stops and controls apart from Y0."""
    planned = [(rpm, y0) for rpm, y0 in ((Q05["rpm"], 2), (Q05["rpm"], 4), (Q05["control_rpm"], 2))
               for _ in range(Q05["attempts"])]
    if error or [(r.get("rpm"), r.get("y0")) for r in rows] != planned:
        return "FAIL", "FAIL"
    drive, controller = "PASS", "PASS"
    for r in rows:
        terminal = r.get("terminal") or {}
        if terminal.get("execution") != "acknowledged" or fresh_branch(r.get("settled") or r.get("after") or []) != "stopped":
            drive = "FAIL"
        if r["rpm"] == Q05["control_rpm"]:
            if not terminal.get("ok") or r.get("stuck_running"):
                drive = "FAIL"
            if [e.get("active") for e in r.get("edges", [])] != [False, True]:
                controller = "indeterminate"
        else:
            stop = r.get("stop") or {}
            if r.get("stuck_running"):
                if not terminal.get("interrupted_by_stop") or not probe.stop_observed(stop):
                    drive = "FAIL"
            elif drive != "FAIL":
                drive = "indeterminate" if terminal.get("ok") else "FAIL"
            arrival = r["y0"] == 4
            if r.get("aux1_while_running") is not arrival:
                controller = "indeterminate"
    return drive, controller


def case_verdicts(run, cid, detail, error):
    case = CASES[cid]
    cases = detail.get("cases") or {}
    out = cases.get(cid)
    if cid == "A3":
        out = (cases.get("A1") or {}).get("a3")
    levels = case["levels"]
    if case["kind"] == "not-run":
        _verdicts(run, cid, levels, "NOT RUN", case["reason"])
        return
    if not out:
        _verdicts(run, cid, levels, "NOT RUN", "not reached: %s" % (error or "no record"))
        return
    if isinstance(out, dict) and out.get("not_run"):
        _verdicts(run, cid, levels, "NOT RUN", out["not_run"])
        return
    if cid == "G1":
        ok_drive = (out.get("after_move") or {}).get("alarm") == 5 and (out.get("clear_after_two_reads") or {}).get("ok") \
            and (out.get("after_clear") or {}).get("alarm") == 0
        c1 = out.get("clear_after_one_read") or {}
        sent = c1.get("result") == "axis_conflict" and c1.get("latest_before") == c1.get("latest_after") and \
            (out.get("enable_held") or {}).get("result") == "axis_conflict" and \
            (out.get("tuning_held") or {}).get("result") == "axis_conflict" and (out.get("enable_after") or {}).get("ok")
        reason = "after move %s; clear after one read %s; after two %s; enable/tuning held %s/%s; stop %s; enable after %s" % (
            out.get("after_move"), c1.get("result"), out.get("clear_after_two_reads"), (out.get("enable_held") or {}).get("result"),
            (out.get("tuning_held") or {}).get("result"), out.get("stop_2"), out.get("enable_after"))
        run.verdict(cid, "drive-reported", "PASS" if ok_drive else "FAIL", reason, ["alarms.json"])
        run.verdict(cid, "sent", "PASS" if sent else "FAIL", None, ["alarms.json"])
        return
    if case["kind"] == "alarm":
        trials = out.get("trials") or []
        notes, drive_ok, edge_ok = [], bool(trials) and not error, bool(trials) and not error
        for t in trials:
            s = t.get("silence") or {}
            c = s.get("classification") or {}
            b = s.get("bracket") or {}
            # A1 expects the first poll to get 0 RX; A2 and A4 only the alarm after the silence.
            drive_ok = drive_ok and c.get("class") == "alarm_after_silence" and \
                (cid != "A1" or (s.get("poll") or {}).get("first_poll") is True)
            y0 = t.get("y0")
            if y0 is not None:
                edge_ok = edge_ok and y0.get("inside")
            notes.append("%s first_poll %s end %s ms edge %s" % (c.get("class"), (s.get("poll") or {}).get("first_poll"),
                                                                 b.get("end_after_ack_ms"), y0 and y0.get("alarm_after_ack_ms")))
        for i, level in enumerate(levels):
            ok = edge_ok if level == "controller-timestamped" else drive_ok
            run.verdict(cid, level, "PASS" if ok else "FAIL", "; ".join(notes) if i == 0 else None, ["alarms.json"])
        return
    if cid == "A3":
        rows = [r for r in out if "delay_s" in r]
        notes = ["%.1f s: start +%s ms acted %s, clear edge +%s ms" % (r["delay_s"], r.get("start_after_ack_ms"),
                                                                      r.get("acted"), r.get("clear_edge_after_tx_ms"))
                 for r in rows]
        recorded = bool(rows) and all(r.get("acted") is not None for r in rows if not r.get("not_run"))
        _verdicts(run, cid, levels, "PASS" if recorded and not error else "FAIL", "; ".join(notes))
        return
    if cid == "A5":
        c = ((out.get("silence") or {}).get("classification") or {}).get("class")
        t = out.get("terminal") or {}
        run.verdict(cid, "drive-reported", "PASS" if c == "alarm_after_silence" else "FAIL",
                    "classification %s; velocity %s/%s, stop %s %s %s" % (c, t.get("outcome"), t.get("execution"),
                                                                       t.get("stop_execution"), t.get("stop_completion"),
                                                                       t.get("stop_outcome")), ["alarms.json"])
        frames = out.get("stop_frames")
        run.verdict(cid, "sent", "PASS" if frames is not None and frames.get("%d:normal" % OWNER, 0) <= 1 else
                    "indeterminate", "stop frames in the window: %s" % frames, ["alarms.json", "console.log"])
        return
    if cid == "F3":
        verdicts = f3_verdicts(out, error)
        for i, level in enumerate(levels):
            run.verdict(cid, level, verdicts[level], verdicts["reason"] if i == 0 else None, ["alarms.json"])
        return
    if cid in ("F1", "F2"):
        f1 = cases.get("F1") or {}
        trials = f1.get("trials") or []
        failed = [t for t in trials if t.get("stop_ok") is False]
        if cid == "F1":
            reproduced = [t for t in failed if t.get("eligible") and t.get("branch") == "moving"]
            reason = "%d tries, %d failed stops (%s), %d eligible and moving" % (
                len(trials), len(failed), [(t["n"], t.get("eligible"), t.get("branch"), t.get("stop_after_start_ms"))
                                           for t in failed], len(reproduced))
            # A reproduction attempt is never a pass of the drive: PASS means reproduced
            # (eligible and moving); not reproduced is indeterminate (prompt 16 step 5).
            drive = "PASS" if reproduced else "indeterminate" if trials and not error else "FAIL"
            ack = any((t.get("stop") or {}).get("execution") == "acknowledged" for t in reproduced)
            _verdicts(run, cid, ["acknowledged"], "indeterminate" if reproduced and not ack else drive,
                      ("reproduced: " if reproduced else "not reproduced: ") + reason)
            _verdicts(run, cid, ["drive-reported"], drive, None)
            return
        if cid == "F2":
            f2 = cases.get("F2")
            if not f2:
                _verdicts(run, cid, levels, "NOT RUN", "F1 not reproduced")
                return
            ok = (f2.get("release") or {}).get("ok") and (f2.get("enable_refused") or {}).get("result") == "axis_conflict" and \
                (f2.get("alarm_clear_refused") or {}).get("result") == "axis_conflict" and f2.get("stopped") and \
                f2.get("creep_after_release") == "stopped" and f2.get("stop_fast") == "observed" and \
                (f2.get("enable") or {}).get("ok") and (f2.get("check_move") or {}).get("ok") and \
                (f2.get("check_move") or {}).get("delta") == 200
            _verdicts(run, cid, levels, "PASS" if ok else "FAIL", "%s" % {k: f2.get(k) for k in (
                "release", "creep_after_release", "enable_refused", "alarm_clear_refused", "stop_fast", "check_move")})
            return
        return
    if cid == "R2":
        rows = out.get("rows") or []
        notes = ["%s rpm Y0 %s: stuck %s, %s" % (r.get("rpm"), r.get("y0"), r.get("stuck_running"),
                                                 (r.get("terminal") or {}).get("outcome")) for r in rows]
        drive, controller = q05_verdicts(rows, error)
        _verdicts(run, cid, ["drive-reported"], drive, "; ".join(notes))
        _verdicts(run, cid, ["controller-timestamped"], controller, None)
        return
    if cid in ("R1", "R3"):
        # A reproduction attempt is never a pass of the drive: PASS means reproduced;
        # not reproduced is indeterminate (NOT REPRODUCED); FAIL is a harness error.
        tries = list(out.get("attempts") or [])
        control = out.get("control") or {}
        if cid == "R3" and control and not control.get("not_run"):
            tries.append(control)
        hit = next((a for a in tries if a.get("class") == "reproduced"), None)
        notes = [(_hw01_note if cid == "R1" else _q04_note)(a) for a in tries]
        complete = bool(tries) and not any(a.get("refused") for a in tries)
        if cid == "R3":
            complete = complete and bool(control)
            if control.get("not_run"):
                notes.append("control 500/500 not run: %s" % control["not_run"])
        if hit:
            head = "reproduced at %s; power cycle required" % ("the control" if hit.get("control") else
                                                             "try %d" % (hit["n"] + 1))
        else:
            head = "NOT REPRODUCED in %d tries" % len(tries)
        tail = "; cause unresolved without supply data" if cid == "R3" else ""
        _verdicts(run, cid, levels, "PASS" if hit else "indeterminate" if complete and not error else "FAIL",
                  "%s: %s%s" % (head, "; ".join(notes), tail))
        return


def f3_verdicts(out: dict, error) -> dict:
    """F3 verdicts. Not reproduced: indeterminate (FAIL on a harness error). Reproduced:
    controller-timestamped PASS when the interlock admitted the ON with the
    failed-stop member at row S (its participant row, not the entry row), the
    pulse has its own off time and the stop fast went out within 2 s of the
    failed stop's terminal; drive-reported PASS when the outcome is recorded
    (ended, frozen or creeping: either way), the stop fast observed standstill
    and X3 read back equal to its baseline word."""
    trials = out.get("trials") or []
    x3 = "X3 read back %s, baseline %s" % (out.get("x3_restored"), out.get("x3_baseline"))
    x3_ok = out.get("x3_baseline") is not None and out.get("x3_restored") == out.get("x3_baseline")
    stop = out.get("input_stop")
    if stop is None:
        verdict = "indeterminate" if trials and not error and x3_ok else "FAIL"
        failed = [(t["n"], t.get("eligible"), t.get("branch")) for t in trials if t.get("stop_ok") is False]
        reason = "not reproduced: %d tries, failed stops %s; %s" % (len(trials), failed, x3)
        if error:
            reason += "; error: %s" % error
        return {"controller-timestamped": verdict, "drive-reported": verdict, "reason": reason}
    # The entry row names the first participant on admit; F3 needs its own member's row.
    member = stop.get("member_row") or {}
    row = member.get("row") if member.get("decision") == "admit" else None
    within = type(stop.get("stop_fast_after_terminal_s")) is float and stop["stop_fast_after_terminal_s"] <= 2.0
    timed = row == "S" and stop.get("on_us") is not None and stop.get("off_us") is not None and within
    recorded = (stop.get("outcome") in ("ended", "frozen", "creeping") and stop.get("stop_fast") == "observed"
                and stop.get("stopped") is True and x3_ok)
    if stop.get("interlock_refused") or stop.get("skipped"):
        reason = "reproduced at try %d; no pulse: %s" % (len(trials), stop.get("interlock_refused") or stop.get("skipped"))
    else:
        reason = "reproduced at try %d; interlock row %s; ON %s s after the failed stop's terminal; input stop: %s" % (
            len(trials), row, stop.get("on_after_terminal_s"), stop.get("outcome"))
    reason += "; stop fast %s s after the terminal, %s, standstill %s; %s" % (
        stop.get("stop_fast_after_terminal_s"), stop.get("stop_fast"), stop.get("stopped"), x3)
    if error:
        reason += "; error: %s" % error
    return {"controller-timestamped": "PASS" if timed and not error else "FAIL",
            "drive-reported": "PASS" if recorded and not error else
            "indeterminate" if stop.get("outcome") == "indeterminate" and timed and not error else "FAIL",
            "reason": reason}


def _hw01_note(a: dict) -> str:
    if a.get("refused"):
        return "%d refused %s" % (a["n"] + 1, a["refused"])
    last = next((r for r in reversed(a.get("rows") or []) if r.get("motion") is not None), {})
    aux1 = (a.get("aux1_running") or [[None, None]])[-1][1]
    return "%d %s: end motion %s speed %s position %s, stop normal %s, aux1 at the last RUNNING read %s" % (
        a["n"] + 1, a.get("class"), last.get("motion"), last.get("speed"), last.get("position"),
        (a.get("stop") or {}).get("outcome"), aux1)


def _q04_note(a: dict) -> str:
    label = "control %d/%d" % (a.get("ramp"), a.get("ramp")) if a.get("control") else "%d" % (a["n"] + 1)
    if a.get("refused"):
        return "%s refused %s" % (label, a["refused"])
    sig = a.get("signature") or q04_signature(a)
    return "%s %s: move %s, missing reply %s, lost %s, canary drop %s, alarm %s" % (
        label, a.get("class"), (a.get("terminal") or {}).get("outcome"), sig["missing_reply"], sig["lost"] or "none",
        sig["canary_drop"], sig["alarm"])
