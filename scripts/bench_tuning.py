"""Wired bench 15: control and tuning settings with measured effects.

Reference move M: relative +2000 native steps at 120 rpm with the configured
ramps (100 ms), then a relative return to the position read before it. Drive
4's Y0 is wired to the board input ``aux1``, read inverted (Y0 on -> aux1
inactive): Y0 = 2 (running) brackets the move, Y0 = 4 (in position) the
arrival, Y0 = 5 (brake) the enable/release and lock transitions. Each case
changes one field through its ordinary setter (``control set`` or ``tuning
GROUP set``; wired bench 15 candidate rows, SettingCandidates.h), runs M,
restores the field through the same setter (the candidate row or the D7 exact
restore of the pinned read, whose admission is first checked without a frame
by ``tuning candidates check``), reads it back and runs M again.

Alarm 5 (deviation) is a stop condition except in T3 and T9, and only on drives
2 and 4. After silence, recheck after 2 s and recover only when needed.
Before clearing Err5 require an observed fast stop and two equal stopped
positions. Reconcile with another checked stop before enabling. An
unconfirmed stop ends the series without replay.

T12 requires ``--owner-present``. The current encoder admission guard refuses
the change before a write. The original trial needs the live algorithm word equal to the baseline word and not 1
(open loop), the D7 restore proof and the admission of encoder resolution 2000
from ``tuning candidates check``, both without a frame. Then: the write (RAM,
never saved) and its readback, three reads (alarm, drift), one +200 move at
30 rpm read every 50 ms for at most 3 s, the restore in ``finally``, enable if
released, and a +200 check move. Runaway (position more than 400 increments
from the start, speed word above 60, RUNNING after 3 s, or drift after the
write): ``stop fast``, ``motor-release``. Alarm: ``stop fast``, two fresh
reads, ``alarm-clear`` once. The state read has one position (``0x000A``),
the encoder feedback in closed loop (p69); there is no separate command
position, so the move's feedback change is compared with the +200 command.
"""
import bench_clock as time

import bench_input_starts as starts
import bench_motion as motion
import bench_position as position
import bench_probe as probe
import bench_records as records
import bench_stop_inputs as stops
import bench_switch
import bench_velocity as velocity

OWNER = records.FIXTURE["y0_owner"]
ALARM_DRIVES = (2, 4)          # The tuning alarm cases run only on these drives.
M_STEPS, M_RPM, M_FAST_RPM = 2000, 120, 600
MOVES, RETURNS = 5, 2          # Per candidate: M five times, restore, M twice.
BASELINE_MOVES = 10
RUNNING, IN_POSITION, RELEASED, ALARM = 4, 1, 16, 8
BRAKE_WATCH_S = 1.5            # After a stop: aux1 watched this long beyond the lock time.
THRESHOLD_STEPS = 12           # T3 bisection bound per speed.
POLL_PAUSE_S = 0.02            # Between read-state polls of a move: bounds the evidence of long series.
SILENT_S = 1.0                 # Failed reads this long during a move: alarm 5 silence, recover before waiting.

# T12 (owner present): encoder resolution in RAM and one watched move.
T12_KEY = "control.encoder-resolution"
T12_VALUE, T12_STEPS, T12_RPM = 2000, 200, 30
T12_POLL_S, T12_WATCH_S = 0.05, 3.0       # Read state every 50 ms for at most 3 s.
T12_RUNAWAY = 2                           # Runaway: position or speed word beyond this multiple of the command.
T12_TOLERANCE = 20                        # Increments (10 % of the move): a larger change is a scale effect.
T12_SETTLE_READS, T12_SETTLE_S = 3, 0.2   # Reads after the write, before the move.
T12_PASS = ("scale change", "alarm", "no effect")
OPEN_LOOP = 1                             # p77: algorithm word 1 is open loop; the bench's 3 is undocumented.
TERMINAL_KEYS = ("ok", "outcome", "status", "detail", "completion", "polls", "started_us", "refused",
                 "recovered_while_silent", "interrupted_by_stop")

# Field keys (planner keys) and the case values of prompt 15's table.
GAIN_KEYS = [("current-loop", n) for n in ("multiplier", "kp", "ki", "kc")]
LA_KEYS = [("la", n) for n in ("kp1", "kv1", "node1", "kp2", "kv2", "node2", "kvf", "position-ki")]

CASES = {
    "B": dict(kind="baseline", levels=["controller-timestamped", "drive-reported"],
              assertion="M x10 with Y0 = 2 and x10 with Y0 = 4 (move time, arrival after the running edge, final "
                        "position, IN_POSITION polls); Y0 = 5 around enable, release and a stop (lock delay)"),
    "T1": dict(kind="candidates", key="filters.arrival-window", values=(1, 50, 256), y0=4,
               levels=["controller-timestamped"], assertion="arrival window 1, 50, 256: arrival edge against the baseline spread"),
    "T2": dict(kind="candidates", key="filters.arrival-time", values=(0, 50, 200), y0=4,
               levels=["controller-timestamped"], assertion="arrival time 0, 50, 200: edge delay against the word"),
    "T3": dict(kind="threshold", levels=["drive-reported", "sent"],
               assertion="lowest deviation threshold with no alarm 5 for M at 120 and 600 rpm (<= 12 steps each); "
                         "8000 and 65535 once each after the D6 call; above 4000 refused without it, zero TX"),
    # Pulse mean 1 for the prompt's 0: a written 0 reads back 1 (twice on drive 4); the row starts at 1.
    "T4": dict(kind="candidates", keys=(("filters.pulse-low-pass", (1, 1024)), ("filters.pulse-mean", (1, 256))), y0=2,
               levels=["controller-timestamped"], assertion="pulse low-pass 1, 1024 and pulse mean 1, 256: serial moves "
                                                            "against the baseline spread"),
    "T5": dict(kind="gains", keys=GAIN_KEYS, y0=2, levels=["controller-timestamped"],
               assertion="each current-loop gain -25 % then +25 % of the pinned word: M completes; timing"),
    "T6": dict(kind="gains", keys=LA_KEYS, y0=2, levels=["controller-timestamped"],
               assertion="each LA field -25 % then +25 % of the pinned word: M completes; timing"),
    "T7": dict(kind="candidates", key="control.lock-delay", values=(1000, 3000), y0=5, brake=True,
               levels=["controller-timestamped"], assertion="lock time 1000, 3000: brake edge after the stop against the word"),
    "T8": dict(kind="candidates", key="control.lock-current", values=None, y0=5, brake=True, listed=(50,),
               levels=["drive-reported"], assertion="lock current 50 % of the pinned word (listed row), restore proven "
                                                    "first: nothing observable expected"),
    "T9": dict(kind="closed-loop", levels=["drive-reported"],
               assertion="closed-loop maximum 50, 25, 10 % of the pinned word, restore proven before each: M at 600 rpm, "
                         "ramp 100; lag or alarm 5 as the word falls; lowest passing word"),
    "T10": dict(kind="not-run", levels=["drive-reported"], reason="needs T11 (open-loop maximum under algorithm 1)",
                assertion="open-loop maximum under algorithm 1"),
    "T11": dict(kind="algorithm", levels=["sent"],
                assertion="control set algorithm 1 and 2 refuse before TX (no qualified forward transition)"),
    "T12": dict(kind="encoder", levels=["drive-reported"], reason="deferred: T12 requires --owner-present for encoder change supervision",
                assertion="owner present: encoder resolution 4000 -> 2000 in RAM (never saved) at the baseline "
                          "algorithm word, one +200 move at 30 rpm read every 50 ms for <= 3 s: feedback scale change, "
                          "alarm or no effect; runaway: stop fast, motor-release (after a failed stop: release after it, stop fast); "
                          "restore, read back, +200 check move exact"),
    "T13": dict(kind="collision", levels=["read back"],
                assertion="collision 200 and 50 written and read back, then the D7 exact restore of 0/0, proven first"),
    "T14": dict(kind="not-run", levels=["read back"],
                reason="D8 experiment-read measured 200/50 on 4 December. No ordinary access or alias established",
                assertion="FC03 0x003B/2 on drives 1, 2, 4"),
}


# --------------------------------------------------------------------------
# Analysis (pure; unit-tested)

def edge_pair(edges, t0, t1, first_active):
    """The first edge with ``active == first_active`` in [t0, t1] and the first
    opposite edge after it, as (first_us, second_us); None for a missing one."""
    first = next((e["at_us"] for e in edges if t0 <= e["at_us"] <= t1 and e["active"] == first_active), None)
    if first is None:
        return None, None
    second = next((e["at_us"] for e in edges if first < e["at_us"] <= t1 and e["active"] != first_active), None)
    return first, second


def y0_interval(trial: dict, y0: int):
    """Controller-clock interval of one move from aux1 (inverted): Y0 = 2 ON
    (aux1 inactive) to OFF, Y0 = 4 OFF (aux1 active) to ON again, in ms."""
    if y0 not in (2, 4):
        return None
    first, second = edge_pair(trial.get("edges") or [], trial["t0_us"], trial["t1_us"], y0 == 4)
    return None if first is None or second is None else (second - first) / 1000.0


def percent(word: int, value: int) -> int:
    """round(word x value / 100) half up, as the application's candidatePercent."""
    return (word * value + 50) // 100


def spread(values):
    v = [x for x in values if x is not None]
    if not v:
        return None
    return {"n": len(v), "min": round(min(v), 2), "max": round(max(v), 2), "mean": round(sum(v) / len(v), 2)}


def beyond(values, base) -> str:
    """'earlier', 'later' or 'within' the baseline [min, max]; 'unknown' without data."""
    s = spread(values)
    if s is None or base is None:
        return "unknown"
    if s["max"] < base["min"]:
        return "earlier"
    if s["min"] > base["max"]:
        return "later"
    return "within"


def bisect_next(passing: int, alarming: int):
    """Next candidate between the highest alarming and the lowest passing word, or None when adjacent."""
    if passing - alarming <= 1:
        return None
    return (passing + alarming) // 2


def first_in_position(samples, after_us):
    """Controller time (reply end) of the first sample with IN_POSITION and not
    RUNNING that follows a sample, after ``after_us``, that showed RUNNING or
    no IN_POSITION (the move left its position); None if never seen."""
    left = False
    for s in samples:
        end = s["windows"]["motion"][1]
        if end < after_us:
            continue
        if s["motion"] & RUNNING or not s["motion"] & IN_POSITION:
            left = True
        elif left:
            return end
    return None


def brake_edges(edges, stop_us, end_us):
    """aux1 edges after a stop (Y0 = 5), as ms after the stop with their level."""
    return [{"after_ms": round((e["at_us"] - stop_us) / 1000.0, 1), "active": e["active"]}
            for e in edges if stop_us <= e["at_us"] <= end_us]


def owner_present(args) -> bool:
    """Return whether the operator supplied the T12 attendance flag."""
    return bool(getattr(args, "owner_present", False))


def alarmed(s) -> bool:
    """A sample or brief with an alarm word or the ALARM motion bit."""
    return bool(s["alarm"] or s["motion"] & ALARM)


def brief(s):
    """The T12 record of one sample: the feedback position (0x000A, the only
    position the state read has), motion, alarm and raw speed words."""
    if s is None:
        return None
    return {"position": stops.position(s), "motion": s["motion"], "alarm": s["alarm"], "speed": s["speed"]}


def runaway(s, start, steps=T12_STEPS, rpm=T12_RPM):
    """T12 runaway rule for one sample: 'position' when the position is more
    than T12_RUNAWAY x steps from ``start`` either way, 'speed' when the signed
    speed word is above T12_RUNAWAY x rpm (read as rpm: p69 gives no unit), or None."""
    p = stops.position(s)
    if p is not None and start is not None and abs(p - start) > T12_RUNAWAY * abs(steps):
        return "position"
    if abs(velocity.signed16(s["speed"])) > T12_RUNAWAY * rpm:
        return "speed"
    return None


def settle_decision(samples):
    """The reads after the encoder write, before any move: 'silent' (a failed
    read or no position), 'alarm', 'runaway-speed', 'drift' (RUNNING, a speed
    word, or the position changing by more than T12_TOLERANCE between reads),
    or None (still). A steady jump from the read before the write is a scale
    effect, not drift."""
    if not samples or any(s is None or stops.position(s) is None for s in samples):
        return "silent"
    for s in samples:
        if alarmed(s):
            return "alarm"
        if runaway(s, None) == "speed":
            return "runaway-speed"
        if stops.moving(s):
            return "drift"
    positions = [stops.position(s) for s in samples]
    if any(abs(b - a) > T12_TOLERANCE for a, b in zip(positions, positions[1:])):
        return "drift"
    return None


def watch_decision(s, start, elapsed_s, terminal_seen):
    """One poll of the T12 move: 'runaway-position', 'runaway-speed', 'alarm',
    'runaway-time' (still moving after T12_WATCH_S), 'done' (stopped after the
    terminal, or after T12_WATCH_S), or None (keep polling)."""
    away = runaway(s, start)
    if away:
        return "runaway-" + away
    if alarmed(s):
        return "alarm"
    if stops.moving(s):
        return "runaway-time" if elapsed_s > T12_WATCH_S else None
    return "done" if terminal_seen or elapsed_s > T12_WATCH_S else None


def _briefs(value):
    """Every sample brief inside a T12 record part."""
    if isinstance(value, list):
        return [b for v in value for b in _briefs(v)]
    if isinstance(value, dict):
        if {"position", "motion", "alarm", "speed"} <= set(value):
            return [value]
        return [b for v in value.values() for b in _briefs(v)]
    return []


def t12_outcome(out) -> dict:
    """Outcome of a T12 record: kind ('runaway', 'alarm', 'scale change', 'no
    effect' or 'incomplete'), the position jump at the write, the move's
    feedback change and its ratio to the +200 command, and the first alarm."""
    before = (out.get("before") or {}).get("position")
    settle = [s for s in out.get("after_write") or [] if s]
    written = settle[-1]["position"] if settle else None
    move = out.get("move") or {}
    start, end = move.get("start"), (move.get("end") or {}).get("position")
    jump = None if before is None or written is None else written - before
    delta = None if start is None or end is None else end - start
    seen = _briefs([out.get("after_write"), out.get("settle"), move])
    alarm = next((s["alarm"] or "flag" for s in seen if alarmed(s)), None)
    decision = out.get("settle_decision") or move.get("decision")
    if decision and (decision.startswith("runaway") or decision == "drift"):
        kind = "runaway"
    elif alarm is not None:
        kind = "alarm"
    elif jump is not None and abs(jump) > T12_TOLERANCE:
        kind = "scale change"
    elif delta is None:
        kind = "incomplete"
    elif abs(delta - T12_STEPS) > T12_TOLERANCE:
        kind = "scale change"
    else:
        kind = "no effect"
    return {"kind": kind, "decision": decision, "jump": jump, "delta": delta,
            "ratio": None if delta is None else round(delta / T12_STEPS, 3), "alarm": alarm}


def t12_verdict(out) -> tuple:
    """(passed, reason) of a T12 record: a recorded outcome in T12_PASS, the
    restore read back equal to the baseline word and an exact check move."""
    o = t12_outcome(out)
    restore = out.get("restore") or {}
    check = out.get("check_move") or {}
    move = out.get("move") or {}
    restored = "readback" in restore and restore["readback"] == out.get("baseline")
    exact = check.get("ok") is True and check.get("delta") == T12_STEPS and check.get("alarm") == 0
    reason = ("outcome %s (decision %s): write %s read back %s, position jump %s at the write; move feedback change %s "
              "for +%d commanded (ratio %s), terminal %s; alarm %s; algorithm word %s; restore to %s read back %s%s; "
              "check move +%d: %s, change %s, alarm %s" % (
                  o["kind"], o["decision"], out.get("value"), out.get("readback"), o["jump"], o["delta"], T12_STEPS,
                  o["ratio"], (move.get("terminal") or {}).get("outcome") or move.get("refused"), o["alarm"],
                  out.get("algorithm"), out.get("baseline"), restore.get("readback"),
                  " (%s)" % restore["error"] if restore.get("error") else "", T12_STEPS, check.get("outcome"),
                  check.get("delta"), check.get("alarm")))
    return o["kind"] in T12_PASS and restored and exact, reason


# --------------------------------------------------------------------------
# Live helpers

class Live(starts.Live):
    """Run state of one control-and-tuning run on one drive (``address``)."""

    def __init__(self, console, run, baseline, args, timeout):
        starts.Live.__init__(self, console, run, baseline, args, timeout)
        self.facts = velocity.facts()
        self.address = args.address
        self.inverted = False
        self.relay_operations = 0
        self.alarms = []
        self.stop_unconfirmed = False
        self.action_unconfirmed = None
        self.last_stop = None
        self.pending_write = None
        self.expected_profile = None
        self.move_configuration = None

    def call(self, name, **kwargs):
        if self.stop_unconfirmed and name not in ("read-state", "release", "position-limits"):
            raise probe.BenchError("fast stop unconfirmed; no further writes")
        return records.trial_command(self, self._send, name, **kwargs)

    def _send(self, name, **kwargs):
        # Retain the stop reply even when trial_command rejects it.
        if name == "stop":
            self.last_stop = None
        reply = super().call(name, **kwargs)
        if name == "stop":
            self.last_stop = reply
        if self.expected_profile is not None and name in (
                "stop", "read-state", "motor-release", "enable", "alarm-clear") and reply.get("ok"):
            address = kwargs["address"]
            if name == "stop":
                check_stop(self, address, reply)
            else:
                records.read_binding(reply, address, self.binding(address))
        return reply

    def binding(self, address):
        pin = self.snapshots["action_profile"]
        return (address, pin["binding_generation"], pin["serial_generation"])


def check_stop(live, address, reply):
    records.read_binding(reply, address, live.binding(address))
    if (not probe.stop_observed(reply) or reply.get("stop_policy") != "fast"
            or reply.get("completion") != "observed" or reply.get("state") != "succeeded"
            or reply.get("uncertain", False) is not False or reply.get("action_kind", "stop") != "stop"):
        raise probe.BenchError("unconfirmed tuning stop on drive %d" % address)


headroom = bench_switch.require_headroom


def prepared_stop(live):
    return live.call("stop", stop_policy="fast", address=live.address)


def baseline_value(live, key):
    return records.baseline_field(live.baseline, live.address, key)["value"]


def check_setter(live):
    if live.stop_unconfirmed or live.action_unconfirmed:
        raise probe.BenchError("unconfirmed action; no setting writes")
    velocity.require_settled(live)
    if vars(live).get("expected_profile") is not None:
        profile_wiring(live)
        return live.binding(live.address)


def write(live, key, value):
    """One ordinary write with its planned facts, read back (bench_velocity.write_field)."""
    binding = check_setter(live)
    prior = None if key in ("io.y0", T12_KEY) else baseline_value(live, key)
    ending = velocity.write_field(live, key, value, expected_prior=prior, binding=binding)
    if binding:
        profile_wiring(live, after_setting=True)
    return ending


def setter_step(live, key, value):
    """The planned ordinary step of one field write (its route, facts and reads)."""
    entry = {"drive": live.address, "key": key, "index": None, "candidate": value}
    steps, refusal = records.plan_entry(live.baseline, entry, live.args.image_level, live.facts, restore=False)
    if refusal:
        raise probe.BenchError("no ordinary route for %s: %s" % (key, refusal["reason"]))
    return dict(steps[0], target=value, candidate=value)


def restore_check(live, key, value):
    """``tuning candidates check`` of one field and value after the same fresh
    reads and stated facts as the setter: the admission without a frame."""
    pinned = vars(live).get("expected_profile") is not None
    if pinned:
        profile_wiring(live)
    else:
        records.use_drive(live.console, live.address, timeout_s=live.timeout)
    reads = records._prerequisites(live.console, setter_step(live, key, value), timeout_s=live.timeout)
    if pinned:
        records.check_restore_reads(reads, live.binding(live.address))
    group, _, name = key.partition(".")
    tokens = ("check", "control" if group == "control" else group, name, str(value), str(live.address))
    reply = live.call("tuning-candidates", host_args=tokens)
    return {k: reply.get(k) for k in ("ok", "result", "admitted", "rule", "reason", "pin_known", "pin_operation_id",
                                      "pin_word", "core_status", "core_detail")}


def proven_restore(proof, base, *, exact=False):
    """The check names the original application pin, possibly older than this run."""
    source = proof.get("pin_operation_id")
    return (proof.get("ok") is True and proof.get("admitted") is True and proof.get("pin_known") is True
            and type(source) is int and 0 < source <= 0xFFFFFFFF and proof.get("pin_word") == base
            and (proof.get("rule") == "exact_restore" or (not exact and proof.get("rule") == "row")))


def restored_source(proof, receipt):
    expected = proof["pin_operation_id"] if proof["rule"] == "exact_restore" else 0
    return receipt.get("exact_restore_source") == expected


def restore_field(live, key, base, proof, row):
    """Recheck the original pin before the inverse and verify the setter's own source afterwards."""
    binding = check_setter(live)
    receipt = row.setdefault("restore", {})
    live.pending_write = key  # A lost admission read must also block the outer finally path.
    current = receipt["admission"] = restore_check(live, key, base)
    if (not proven_restore(proof, base) or not proven_restore(current, base)
            or current["pin_operation_id"] != proof["pin_operation_id"] or current["rule"] != proof["rule"]):
        raise probe.BenchError("restore source changed before inverse for %s" % key)
    live.pending_write = None
    receipt["readback"] = velocity.write_field(live, key, base, receipt=receipt, expected_prior=row["value"], binding=binding)
    if not restored_source(proof, receipt):
        live.pending_write = key
        raise probe.BenchError("restore source differs for %s" % key)
    if binding:
        profile_wiring(live, after_setting=True)
    return receipt["readback"]


def check_profile_source(live, profile):
    pin = live.snapshots["action_profile"]
    if (any(profile.get(key) != pin[key] for key in ("address", "binding_generation", "serial_generation", "original"))
            or profile.get("current") != live.expected_profile):
        live.pending_write = "tuning profile source"
        raise probe.BenchError("tuning profile, source or binding changed")


def profile_wiring(live, *, after_setting=False):
    pin = live.snapshots["action_profile"]
    if after_setting:
        live.pending_write = "tuning setting generation"
    wiring = live.checked("wiring")
    if (wiring.get("target") != pin["address"] or wiring.get("address") != pin["address"]
            or wiring.get("generation") != pin["binding_generation"]):
        live.pending_write = "tuning profile binding"
        raise probe.BenchError("tuning selection or binding changed")
    generation = wiring.get("configuration_generation")
    expected = live.snapshots.get("setting_generation", pin.get("configuration_generation"))
    if (type(generation) is not int or generation <= 0 or
            (not after_setting and generation != expected)):
        live.pending_write = "tuning configuration generation"
        raise probe.BenchError("tuning configuration changed outside the checked setter")
    if after_setting:
        live.snapshots["setting_generation"] = generation
        live.pending_write = None
    return wiring


def motion_ready(live, rpm=M_RPM):
    """Refresh the selected drive. Only the owner can qualify a speed relation."""
    address = live.address
    if live.expected_profile is not None:
        pin = live.snapshots["action_profile"]
        velocity.require_settled(live)
        live.move_configuration = None
        # A failed refresh must also inhibit the candidate's finally-block inverse.
        live.pending_write = "tuning profile source"
        wiring = profile_wiring(live)
        proof = live.snapshots.get("position_relation")
        if proof:
            if proof["evidence"]["minimum_rpm"] > rpm:
                position._refuse(address, "tuning move below qualified speed")
            receipt = proof.get("receipt")
            if receipt and receipt["configuration_generation"] != wiring["configuration_generation"]:
                proof.setdefault("previous_receipts", []).append(proof.pop("receipt"))
                proof.pop("attempt", None)
            profile = position.qualify(live, address, proof, expected_binding={
                key: pin[key] for key in ("address", "binding_generation", "serial_generation")})
        else:
            profile, _, _ = position.checked_profile(live, address)
        check_profile_source(live, profile)
        if profile["configuration_generation"] != wiring["configuration_generation"]:
            raise probe.BenchError("tuning configuration changed during refresh")
        if proof:
            io = live.checked("io", driver_args=("read",), address=address)
            config = live.checked("read-config", address=address)
            state = live.checked("read-state", address=address)
            position.check_pre_start(live, address, io, config, state)
        elif (records.needs_activation(address, profile["current"][0])
              or profile.get("start_speed_relation_required") is not False or profile["current"][0] > rpm):
            position._refuse(address, "independent tuning return evidence required")
        live.move_configuration = profile["configuration_generation"]
        live.pending_write = None
        return profile
    records.use_drive(live.console, live.address, timeout_s=live.timeout)
    live.checked("read-config", address=live.address)
    live.read_state(live.address)
    profile = motion.profile_snapshot(live.console, "read", timeout_s=live.timeout)
    live.snapshots.setdefault("profile", {k: profile.get(k) for k in ("original", "current")})


def recover_alarm(live, allow_err5=False) -> dict:
    """Only clear a planned Err5 with two fresh stopped samples after the stop."""
    out = {}
    reply = live.call("read-state", address=live.address)
    if not reply.get("ok"):
        out["silent"] = reply.get("result")
        time.sleep(2.0)
        reply = live.call("read-state", address=live.address)
        if not reply.get("ok"):
            handle = live.console.begin("recover", timeout_s=max(live.timeout, 10))
            out["recover"] = live.console.wait(handle, release=True).get("ok") if handle.accepted else "refused"
            reply = live.call("read-state", address=live.address)
    s = stops.sample(reply)
    if not s or s["address"] != live.address:
        raise probe.BenchError("missing alarm read for drive %d" % live.address)
    live.samples.append(s)
    out["alarm"] = 0
    if alarmed(s):
        out["alarm"] = s["alarm"] or "flag"
        out["stop"] = prepared_stop(live).get("outcome")
        if not allow_err5 or live.address not in ALARM_DRIVES or out["alarm"] != 5:
            raise probe.BenchError("unexpected alarm %s on drive %d" % (out["alarm"], live.address))
        time.sleep(0.5)
        records.require_stopped_err5([live.read_state(live.address) for _ in range(2)], live.address)
        out["alarm_clear"] = live.checked("alarm-clear", address=live.address).get("outcome")
        time.sleep(1.1)  # Wired bench 16: accepted alarm-clear bytes start the 1 s enable wait (HW-15).
        s = stops.sample(live.call("read-state", address=live.address))
        if not s or s["address"] != live.address or alarmed(s) or stops.moving(s):
            prepared_stop(live)
            raise probe.BenchError("alarm on drive %d not cleared by alarm-clear; tuning stops" % live.address)
        # Clearing an alarm need not release a held motion conflict.
        out["reconcile"] = reconcile(live)
        if not out["reconcile"]["stopped"]:
            raise probe.BenchError("drive not stopped after alarm-clear")
        if s["motion"] & RELEASED:
            out["enable"] = live.checked("enable", address=live.address).get("outcome")
            time.sleep(1.1)
        live.alarms.append(dict(out, at_us=live.view()["now_us"]))
    return out


def relative(live, steps, rpm):
    """One finite relative move with read-state polling to its end; the prepared stop if anything raises."""
    expected = getattr(live, "expected_profile", None)
    attempt = None
    if expected is not None:
        velocity.require_settled(live)
        pin = live.snapshots["action_profile"]
        configuration = live.move_configuration
        if configuration is None:
            raise probe.BenchError("missing fresh tuning readiness")
        live.move_configuration = None
        words = [*expected[1:3], rpm, (steps >> 16) & 0xFFFF, steps & 0xFFFF]
        live.pending_write = "tuning move staging"
        attempt = dict(address=live.address, configuration_generation=configuration, steps=steps,
                       rpm=rpm, prior=expected, staged=words)
        live.snapshots.setdefault("tuning_moves", []).append(attempt)
    handle = live.console.begin("move-relative", move_args=(str(steps), "steps", "native", str(rpm), "configured"),
                                address=live.address, timeout_s=max(live.timeout, 20))
    if not handle.accepted:
        reply = live.console.wait(handle)
        if attempt is not None:
            attempt["refusal"] = reply
            if reply.get("operation_id") == 0 and reply.get("bus_traffic") is False:
                live.pending_write = None
        return {"refused": reply.get("result")}, []
    if attempt is not None:
        attempt["operation_id"] = handle.operation_id
    first = len(live.samples)
    silent_since = None
    try:
        for _ in range(1500):
            s = live.read_state(live.address)
            if handle.terminal is not None and (s is None or (not s["motion"] & RUNNING and s["speed"] == 0)):
                break
            # Alarm 5 silences the drive for 1.0-1.9 s and the bus owner then
            # needs recovery before the move can end (wired bench 15: waiting
            # for the move's terminal instead lost the console).
            silent_since = (silent_since or time.monotonic()) if s is None else None
            if silent_since is not None and time.monotonic() - silent_since > SILENT_S:
                break
            time.sleep(POLL_PAUSE_S)
        recovered = None
        if handle.terminal is None and silent_since is not None:
            time.sleep(2.0)
            recovery = live.console.begin("recover", timeout_s=max(live.timeout, 10))
            recovered = live.console.wait(recovery, release=True).get("ok") if recovery.accepted else "refused"
        terminal = live.console.wait(handle, release=True)
        if attempt is not None:
            attempt["terminal"] = {key: terminal.get(key) for key in
                                   ("profile", "operation_id", "target", "address", "generation", "host_serial",
                                    "configuration_generation", "move_kind", "effective_native", "uncertain",
                                    "execution", "setup_execution", "staging_applied", "staging_words", "outcome")}
            if (terminal.get("profile") == "ess_rs" and (terminal.get("host_serial") or {}).get("known") is True
                    and terminal.get("operation_id") == handle.operation_id and handle.operation_id > 0
                    and terminal.get("target") == terminal.get("address") == pin["address"]
                    and terminal.get("generation") == pin["binding_generation"]
                    and (terminal.get("host_serial") or {}).get("generation") == pin["serial_generation"]
                    and terminal.get("configuration_generation") == configuration
                    and terminal.get("move_kind") == "relative"
                    and terminal.get("effective_native") == steps
                    and terminal.get("uncertain") is False
                    and terminal.get("setup_execution") == terminal.get("execution") == "acknowledged"
                    and terminal.get("staging_applied") is True and terminal.get("staging_words") == words):
                live.expected_profile = [expected[0], *words]
                live.pending_write = None
        if recovered is not None:
            terminal = dict(terminal, recovered_while_silent=recovered)
    except BaseException:
        if live.console.synchronized:
            if attempt is not None:
                attempt["stop_attempted"] = True
            prepared_stop(live)
        raise
    return terminal, live.samples[first:]


def reconcile(live) -> dict:
    """The prepared stop fast and a fresh stopped read: an uncertain move leaves
    an address conflict that only a checked stop settles (wired bench 15 T3)."""
    out = {"stop": prepared_stop(live).get("outcome")}
    st = probe.observe_stopped(live.console, address=live.address, timeout_s=live.timeout)
    out["stopped"] = probe.drive_reported_stopped(st)
    return out


def stopped_position(live):
    s = live.read_state(live.address)
    if (not s or s["address"] != live.address or alarmed(s) or stops.moving(s)
            or s["motion"] & RELEASED or stops.position(s) is None):
        raise probe.BenchError("no stopped position for drive %d" % live.address)
    if vars(live).get("expected_profile") is not None:
        pin = live.snapshots["action_profile"]
        if (s.get("target") != pin["address"] or s.get("binding") != pin["binding_generation"]
                or s.get("serial") != pin["serial_generation"]):
            live.pending_write = "tuning position binding"
            raise probe.BenchError("tuning position belongs to a different binding")
    return stops.position(s)


def move_result(terminal):
    keys = (*TERMINAL_KEYS, "setup_execution", "execution", "uncertain")
    return {k: terminal[k] for k in keys if k in terminal}


def observed_move(terminal):
    return (probe.action_observed(terminal) and terminal.get("setup_execution") == "acknowledged"
            and terminal.get("completion") == "observed" and terminal.get("uncertain") is False
            and not terminal.get("refused"))


def alarm_move(terminal):
    return (terminal.get("ok") is False and not terminal.get("refused")
            and terminal.get("setup_execution") == terminal.get("execution") == "acknowledged"
            and terminal.get("outcome") in ("transport_error", "cancelled", "observation_limit"))


def move_m(live, rpm=M_RPM, *, watch_brake_s=None, before_return=None, allow_err5=False):
    """M: +2000 at ``rpm``, then the return to the position read before it.
    ``before_return(live)`` runs between them (T3 restores the threshold, so
    the return never runs at a tested word). A forward or return move that did
    not end checked is reconciled by the prepared stop. Returns the forward
    trial (edges, interval bounds, terminal summary, final position, first
    IN_POSITION sample) and the return summary."""
    steps = M_STEPS
    headroom(live)
    motion_ready(live, rpm)
    start = stopped_position(live)
    if live.expected_profile is not None and live.snapshots.get("return_position", start) != start:
        live.pending_write = "tuning return drift"
        raise probe.BenchError("position changed after the previous tuning return")
    v0 = live.view()
    terminal, samples = relative(live, steps, rpm)
    if vars(live).get("pending_write"):
        raise probe.BenchError("unconfirmed tuning move staging; no return")
    for _ in range(3):
        s = live.read_state(live.address)
        if s:
            samples.append(s)
    trial = {"rpm": rpm, "steps": steps, "start_position": start, "t0_us": v0["now_us"]}
    if watch_brake_s:
        stop_us = live.view()["now_us"]
        deadline = time.monotonic() + watch_brake_s
        while time.monotonic() < deadline:
            live.read_state(live.address)
            time.sleep(0.1)
        trial["stop_view_us"] = stop_us
    v1 = live.view()
    trial["t1_us"] = v1["now_us"]
    trial["terminal"] = move_result(terminal)
    found, lost = live.edges()
    trial["edges"] = [e for e in found if trial["t0_us"] <= e["at_us"] <= trial["t1_us"]]
    trial["lost_edges"] = [w for w in lost if w["to_us"] and w["to_us"] >= trial["t0_us"]]
    good = [s for s in samples if s]
    trial["final_position"] = stops.position(good[-1]) if good else None
    started = (terminal.get("started_us") or trial["t0_us"])
    trial["in_position_us"] = first_in_position(good, started)
    trial["in_position_ms"] = None if trial["in_position_us"] is None else round((trial["in_position_us"] - started) / 1000.0, 1)
    trial["alarm"] = recover_alarm(live, allow_err5)
    if trial["alarm"]["alarm"]:
        trial["reconcile"] = trial["alarm"]["reconcile"]
        if not alarm_move(terminal):
            raise probe.BenchError("unexpected alarm move result; no return")
    elif not observed_move(terminal):
        trial["reconcile"] = reconcile(live)
        raise probe.BenchError("unconfirmed forward move; no return")
    if before_return is not None:
        trial["before_return"] = before_return(live)
    # A partial alarm move may only retrace the measured outbound travel.
    motion_ready(live)
    here = trial["return_start"] = stopped_position(live)
    if not 0 <= here - start <= steps or (not trial["alarm"]["alarm"] and
                                         (here != start + steps or trial["final_position"] != here)):
        raise probe.BenchError("unexpected displacement %d for +%d; no return" % (here - start, steps))
    trial["return"] = None
    if here != start:
        back, _ = relative(live, start - here, M_RPM)
        trial["return"] = dict(move_result(back), steps=start - here)
        if vars(live).get("pending_write"):
            raise probe.BenchError("unconfirmed tuning return staging; end tuning series")
        trial["return_alarm"] = recover_alarm(live)
        if not observed_move(back):
            trial["return_reconcile"] = reconcile(live)
            raise probe.BenchError("unconfirmed return; end tuning series")
        trial["returned_to"] = stopped_position(live)
        if live.expected_profile is not None:
            first = live.samples[-1]["operation_id"]
            trial["return_settled"] = stopped_position(live)
            if (trial["returned_to"] != start or trial["return_settled"] != start
                    or first <= live.snapshots["tuning_moves"][-1]["operation_id"]
                    or first >= live.samples[-1]["operation_id"]):
                live.pending_write = "tuning return settlement"
                raise probe.BenchError("tuning return did not settle at the original position")
        if trial["returned_to"] != start:
            raise probe.BenchError("return position differs; end tuning series")
    if live.expected_profile is not None:
        live.snapshots["return_position"] = start
    return trial


def reserve_edges(live):
    """Keep the previous view and clear the controller ring between completed watches."""
    view = live.view()
    if view["input"]["edges"] < 24:
        return
    if (view["input"]["overwritten"] or any(o["active"] for o in view["outputs"])):
        raise probe.BenchError("cannot reserve tuning edges after loss or with an active output")
    clear = live.checked("bench", host_args=("clear",))
    if clear["input"]["edges"] or clear["input"]["overwritten"]:
        raise probe.BenchError("tuning edge clear unconfirmed")
    live.views.append(clear)


def moves(live, count, y0, rpm=M_RPM, brake=False, *, allow_err5=False):
    out = []
    for _ in range(count):
        if y0 is not None and getattr(live, "expected_profile", None) is not None:
            reserve_edges(live)
        delay = lock_delay_ms(live) if brake else None
        watch = delay / 1000.0 + BRAKE_WATCH_S if brake else None
        t = move_m(live, rpm, watch_brake_s=watch, allow_err5=allow_err5)
        t["interval_ms"] = y0_interval(t, y0)
        if brake:
            t["lock_delay_ms"] = delay
            t["brake_edges"] = brake_edges(t["edges"], t["stop_view_us"], t["t1_us"])
        out.append(t)
        if allow_err5 and t["alarm"]["alarm"]:
            break
    return out


def lock_delay_ms(live):
    reply = live.checked("control", driver_args=("read",), address=live.address)
    words = (reply.get("observation") or {}).get("raw") or []
    if reply.get("address") != live.address or len(words) != 8 or type(words[7]) is not int or not 0 <= words[7] <= 20000:
        raise probe.BenchError("invalid lock delay read")
    return words[7]


def set_y0(live, function):
    if velocity.io_words(live)[6] != function:
        write(live, "io.y0", function)


def summary(trials):
    return {"interval_ms": spread([t.get("interval_ms") for t in trials]),
            "in_position_ms": spread([t.get("in_position_ms") for t in trials]),
            "final_position": sorted({t.get("final_position") for t in trials}, key=lambda v: (v is None, v)),
            "alarms": sum(1 for t in trials if (t.get("alarm") or {}).get("alarm")),
            "refused": sum(1 for t in trials if t["terminal"].get("refused"))}


def slim(trial):
    return {k: v for k, v in trial.items() if k not in ("samples",)}


# --------------------------------------------------------------------------
# Cases

def case_baseline(live, out):
    if live.address == OWNER:
        for y0 in (2, 4):
            set_y0(live, y0)
            out["y0_%d" % y0] = [slim(t) for t in moves(live, BASELINE_MOVES, y0)]
        set_y0(live, 5)
        rows = []
        # Assigned while enabled, function 5 leaves Y0 off until the next enable
        # (wired bench 06 O8): the first cycle sets it, the second is measured.
        for label in ("motor-release", "enable", "motor-release", "enable"):
            v0 = live.view()["now_us"]
            reply = brake_action(live, label)
            for _ in range(3):
                live.read_state(live.address)
            time.sleep(1.1 if label == "enable" else 0.3)
            v1 = live.view()["now_us"]
            found, lost = live.edges()
            rows.append({"command": label, "started_us": reply.get("started_us"),
                         "lost_edges": [w for w in lost if w["to_us"] and w["to_us"] >= v0],
                         "edges": [e for e in found if v0 <= e["at_us"] <= v1]})
        out["brake_commands"] = rows
        out["brake_stop"] = [slim(t) for t in moves(live, 2, 5, brake=True)]
        set_y0(live, baseline_value(live, "io.y0"))
    else:
        out["polls"] = [slim(t) for t in moves(live, 3, None)]
    return out


def candidate_series(live, key, values, y0, rows, rpm=M_RPM, brake=False):
    """One field through its values into ``rows`` (kept when a later step
    raises): proof, change, M x5, restore, read back, M x2."""
    base = baseline_value(live, key)
    for value in values:
        proof = restore_check(live, key, base)
        row = {"key": key, "value": value, "baseline": base, "restore_proof": proof}
        rows.append(row)
        if not proven_restore(proof, base, exact=key == "control.lock-current"):
            row["not_run"] = "restore not proven: %s" % proof.get("reason")
            continue
        row["readback"] = write(live, key, value)
        try:
            row["changed"] = [slim(t) for t in moves(live, MOVES, y0, rpm, brake)]
        finally:
            restore_field(live, key, base, proof, row)
        row["returned"] = [slim(t) for t in moves(live, RETURNS, y0, rpm, brake)]
        row["summary"] = summary(row["changed"])
        if any((t.get("alarm") or {}).get("alarm") for t in row["changed"]):
            row["stopped"] = "alarm during the candidate; series ends"
            break
    return rows


def brake_action(live, label):
    """Release invalidates the selected axis once. Enable must preserve the new generation."""
    if vars(live).get("expected_profile") is None:
        return live.checked(label, address=live.address)
    before = profile_wiring(live)["configuration_generation"]
    live.pending_write = label
    reply = live.checked(label, address=live.address)
    released = label == "motor-release"
    if (reply["action_kind"] != ("release" if released else "enable")
            or reply["state"] != "succeeded" or reply["completion"] != "observed"
            or reply["execution"] != "acknowledged" or reply["observation_known"] is not True
            or reply["raw_alarm"] or reply["raw_motion"] & 0x1D != (16 if released else 1)):
        raise probe.BenchError("unconfirmed brake action")
    after = profile_wiring(live, after_setting=released)["configuration_generation"]
    if after != before + int(released):
        live.pending_write = "unexpected brake configuration"
        raise probe.BenchError("unexpected configuration change during brake action")
    live.pending_write = None
    return reply


def brake_setup(live):
    """Y0 = 5 assigned while enabled stays off until the next enable (wired bench
    06 O8): one release/enable cycle, then aux1 must read inactive (Y0 on)."""
    for label, wait_s in (("motor-release", 0.3), ("enable", 1.1)):
        brake_action(live, label)
        time.sleep(wait_s)
    view = live.view()
    if view["input"]["active"]:
        raise probe.BenchError("Y0 = 5 not on after the enable (aux1 active); brake edges cannot be observed")
    return {"aux1_active": view["input"]["active"], "now_us": view["now_us"]}


def case_candidates(live, cid, out):
    case = CASES[cid]
    if live.address != OWNER and case.get("y0"):
        out["not_run"] = "Y0 timing needs drive 4"
        return out
    set_y0(live, case["y0"])
    if case.get("brake"):
        out["brake_setup"] = brake_setup(live)
    out["baseline"] = [slim(t) for t in moves(live, MOVES, case["y0"], brake=case.get("brake", False))]
    try:
        if case.get("keys"):
            for key, values in case["keys"]:
                candidate_series(live, key, values, case["y0"], out.setdefault(key, []))
        else:
            values = case["values"]
            if values is None:
                pin = restore_check(live, case["key"], baseline_value(live, case["key"]))
                values = [percent(pin["pin_word"], p) for p in case["listed"]] if pin.get("pin_known") else []
            candidate_series(live, case["key"], values, case["y0"], out.setdefault(case["key"], []),
                             brake=case.get("brake", False))
    finally:
        set_y0(live, baseline_value(live, "io.y0"))
    return out


def gain_fields(case, args):
    fields = getattr(args, "fields", None)
    return [name for _, name in case["keys"] if not fields or name in fields]


def case_gains(live, cid, out):
    case = CASES[cid]
    out["fields"] = gain_fields(case, live.args)
    if live.address != OWNER or not out["fields"]:
        out["not_run"] = "gain timing needs drive 4 and a selected field"
        return out
    set_y0(live, case["y0"])
    out["baseline"] = [slim(t) for t in moves(live, MOVES, case["y0"])]
    try:
        for group, name in case["keys"]:
            key = "%s.%s" % (group, name)
            if name not in out["fields"]:
                continue
            base = baseline_value(live, key)
            values = [percent(base, 75), percent(base, 125)]  # Decrease first.
            candidate_series(live, key, values, case["y0"], out.setdefault(key, []))
            if any(r.get("stopped") for r in out[key]):
                out["stopped"] = key
                break
    finally:
        set_y0(live, baseline_value(live, "io.y0"))
    return out


def threshold_move(live, value, rpm, base, proof):
    """M at ``rpm`` with the threshold ``value``; the baseline word is back before the return."""
    key = "filters.deviation-threshold"
    row = {"value": value, "rpm": rpm, "baseline": base, "readback": write(live, key, value), "restore": {}}
    t = move_m(live, rpm, before_return=lambda l: restore_field(l, key, base, proof, row), allow_err5=True)
    row.update(alarm=(t.get("alarm") or {}).get("alarm"), trial=slim(t))
    return row


def case_threshold(live, out):
    if live.address not in ALARM_DRIVES:
        out["not_run"] = "alarm 5 only on drives 2 and 4"
        return out
    key = "filters.deviation-threshold"
    base = baseline_value(live, key)
    out.update(restore_proof=restore_check(live, key, base), brackets={})
    proof = out["restore_proof"]
    if base != 4000 or not proven_restore(proof, base):
        out["not_run"] = "threshold baseline or restoration pin differs"
        return out
    try:
        for rpm in (M_RPM, M_FAST_RPM):
            passing, alarming, steps = base, 0, []
            out["brackets"][rpm] = {"steps": steps}
            first = threshold_move(live, base, rpm, base, proof)
            steps.append(first)
            if first["alarm"]:
                out["brackets"][rpm] = {"steps": steps, "note": "alarm at the baseline word"}
                continue
            candidate = 1
            while len(steps) < THRESHOLD_STEPS and candidate is not None:
                row = threshold_move(live, candidate, rpm, base, proof)
                steps.append(row)
                if row["alarm"]:
                    alarming = candidate
                else:
                    passing = candidate
                candidate = bisect_next(passing, alarming)
            out["brackets"][rpm].update(lowest_passing=passing, highest_alarming=alarming)
        # D6/D12: above 4000 refuses without the call, before any frame.
        out["without_call"] = refused_write(live, key, 8000)
        out["raised"] = []
        for value in (8000, 65535):
            call = live.checked("tuning-candidates", host_args=("threshold", str(value)))
            row = threshold_move(live, value, M_RPM, base, proof)
            row["call"] = {k: call.get(k) for k in ("threshold_active", "threshold_value")}
            out["raised"].append(row)
        live.checked("tuning-candidates", host_args=("reset",))
        out["after_reset"] = refused_write(live, key, 65535)
    finally:
        live.call("tuning-candidates", host_args=("reset",))
    return out


def refused_write(live, key, value):
    """A setter expected to refuse before any frame, after the setter's own
    fresh reads and facts; the latest operation is taken right around it."""
    check_setter(live)
    group, _, name = key.partition(".")
    records.use_drive(live.console, live.address, timeout_s=live.timeout)
    records._prerequisites(live.console, setter_step(live, key, value), timeout_s=live.timeout)
    command = "control" if group == "control" else "tuning"
    args = ("set", name, str(value)) if group == "control" else (group, "set", name, str(value))
    latest = live.checked("drv").get("operation_id")
    live.pending_write = key
    handle = live.console.begin(command, driver_args=args, address=live.address, timeout_s=live.timeout)
    if handle.accepted:
        live.snapshots["unexpected_setter"] = live.console.wait(handle, release=True)
        raise probe.BenchError("unexpected setter acceptance for %s" % key)
    reply = live.console.wait(handle)
    after = live.checked("drv").get("operation_id")
    if (reply.get("ok") is not False or reply.get("operation_id") != 0 or reply.get("bus_traffic") is True
            or type(latest) is not int or after != latest):
        raise probe.BenchError("setter refusal unconfirmed for %s" % key)
    live.pending_write = None
    return {"accepted": False, "result": reply.get("result"), "latest_before": latest, "latest_after": after}


def case_closed_loop(live, out):
    if live.address not in ALARM_DRIVES:
        out["not_run"] = "alarm 5 possible on this case. Drives 2 and 4 only."
        return out
    key = "control.closed-maximum-current"
    y0 = 2 if live.address == OWNER else None
    if y0:
        set_y0(live, y0)
    base = baseline_value(live, key)
    out.update(rows=[], baseline=[slim(t) for t in moves(live, MOVES, y0, M_FAST_RPM)])
    try:
        for share in (50, 25, 10):
            value = percent(base, share)
            proof = restore_check(live, key, base)
            row = {"key": key, "percent": share, "value": value, "baseline": base, "restore_proof": proof}
            out["rows"].append(row)
            if not proven_restore(proof, base, exact=True):
                row["not_run"] = "restore not proven: %s %s" % (proof.get("rule"), proof.get("reason"))
                break
            row["readback"] = write(live, key, value)
            try:
                row["changed"] = [slim(t) for t in moves(live, MOVES, y0, M_FAST_RPM, allow_err5=True)]
            finally:
                restore_field(live, key, base, proof, row)
            row["summary"] = summary(row["changed"])
            row["returned"] = [slim(t) for t in moves(live, RETURNS, y0, M_FAST_RPM)]
            if row["summary"]["alarms"]:
                row["stopped"] = "alarm 5 at %d %%; the descent ends" % share
                break
    finally:
        if y0:
            set_y0(live, baseline_value(live, "io.y0"))
    return out


def case_algorithm(live):
    out = {"checks": {}, "writes": {}}
    for value in (1, 2):
        check = out["checks"][value] = restore_check(live, "control.algorithm", value)
        if check.get("ok") is not True or check.get("admitted") is not False or check.get("reason") != "algorithm_refused":
            raise probe.BenchError("algorithm refusal not established before the negative trial")
        out["writes"][value] = refused_write(live, "control.algorithm", value)
    out["restore_proof"] = restore_check(live, "control.algorithm", baseline_value(live, "control.algorithm"))
    return out


COLLISION = {"collision.threshold": 200, "collision.current": 50}


def case_collision(live, out):
    for key, value in COLLISION.items():
        base = baseline_value(live, key)
        proof = restore_check(live, key, base)
        row = {"value": value, "baseline": base, "restore_proof": proof}
        out[key] = row
        if base != 0 or not proven_restore(proof, base, exact=True):
            row["not_run"] = "D7 restore not proven: %s %s" % (proof.get("rule"), proof.get("reason"))
            continue
        row["readback"] = write(live, key, value)
        row["restored"] = restore_field(live, key, base, proof, row)
    return out


def control_words(live) -> list:
    """A fresh control read: the eight raw words (algorithm, encoder, ...)."""
    return list(live.checked("control", driver_args=("read",), address=live.address)["observation"]["raw"])


def terminal_summary(terminal: dict) -> dict:
    return {k: terminal.get(k) for k in TERMINAL_KEYS if k in (terminal or {})}


def t12_silence(live) -> dict:
    """After failed reads (alarm 5 silences the drive 1.0-1.9 s): 2 s, a read,
    one host recovery only when that read fails, a read."""
    time.sleep(2.0)
    out = {}
    s = live.read_state(live.address)
    if s is None:
        handle = live.console.begin("recover", timeout_s=max(live.timeout, 10))
        out["recover"] = live.console.wait(handle, release=True).get("ok") if handle.accepted else "refused"
        s = live.read_state(live.address)
    out["after"] = brief(s)
    return out


def runaway_stop(live) -> tuple:
    """Runaway: stop fast with its result kept. Returns (outcome, ID of a failed
    stop for the qualified release, or None)."""
    stop = live.console.begin("stop", stop_policy="fast", address=live.address, timeout_s=max(live.timeout, 10))
    terminal = live.console.wait(stop)
    if not stop.accepted:
        return terminal.get("result"), None
    if terminal.get("ok"):
        live.call("release", operation_id=stop.operation_id)
        return terminal.get("outcome"), None
    return terminal.get("outcome"), stop.operation_id


def t12_release(live, stop_id=None) -> dict:
    """Runaway, after its stop fast and the move's terminal. A hunting closed
    loop stays RUNNING, so stop fast can fail, and the host conflict then refuses
    plain motor-release (T12, 5 December 2026). After a failed stop: the
    qualified release after it (free shaft, triggers inhibited), then one stop
    fast to reconcile; the restore needs that. One read."""
    out = {}
    try:
        if stop_id:
            reply = live.console.release_after_stop(stop_id, mechanics_permit_release=True, triggers_inhibited=True,
                                                    timeout_s=max(live.timeout, 5))
        else:
            reply = live.call("motor-release", address=live.address)
        out["release"] = {k: reply.get(k) for k in ("ok", "result", "outcome")}
        if stop_id:
            time.sleep(0.3)
            out["reconcile_stop"] = prepared_stop(live).get("outcome")
    finally:
        if stop_id:
            live.call("release", operation_id=stop_id)
    out["after"] = brief(live.read_state(live.address))
    return out


def t12_clear(live) -> dict:
    """Alarm, after its stop fast: two fresh reads (the alarm-clear witness of a
    held conflict), alarm-clear once when both are stopped, one read."""
    time.sleep(0.3)
    reads = [live.read_state(live.address), live.read_state(live.address)]
    out = {"before": [brief(s) for s in reads]}
    if any(s is None or stops.moving(s) for s in reads):
        out["not_cleared"] = "no fresh stopped read"
        return out
    reply = live.call("alarm-clear", address=live.address)
    out["clear"] = {k: reply.get(k) for k in ("ok", "result", "outcome", "completion")}
    time.sleep(1.1)  # HW-15: accepted alarm-clear bytes start the 1 s enable wait.
    out["after"] = brief(live.read_state(live.address))
    return out


def t12_settle(live, decision) -> dict:
    """The action for a deciding read after the write (no move follows)."""
    out = {}
    if decision == "silent":
        out["silence"] = t12_silence(live)
        if out["silence"]["after"] is None:
            raise probe.BenchError("drive %d silent after the encoder write and one recovery" % live.address)
        if not alarmed(out["silence"]["after"]):
            return out
    if decision in ("drift", "runaway-speed"):
        out["stop"], stop_id = runaway_stop(live)
        out.update(t12_release(live, stop_id))
    else:
        out["stop"] = prepared_stop(live).get("outcome")
        out["clear"] = t12_clear(live)
    return out


def t12_move(live, out):
    """The watched T12 move into ``out``: +T12_STEPS at T12_RPM, read state
    every T12_POLL_S; the first deciding sample (watch_decision) ends the
    watch. Runaway: stop fast, the terminal, t12_release. Alarm: stop fast,
    the terminal, t12_clear. A failed terminal otherwise is reconciled."""
    headroom(live)
    motion_ready(live)
    s = live.read_state(live.address)
    out.update(start=stops.position(s) if s else None, samples=[])
    if out["start"] is None:
        raise probe.BenchError("no position read on drive %d before the T12 move" % live.address)
    handle = live.console.begin("move-relative", move_args=(str(T12_STEPS), "steps", "native", str(T12_RPM), "configured"),
                                address=live.address, timeout_s=max(live.timeout, 20))
    if not handle.accepted:
        out["refused"] = live.console.wait(handle).get("result")
        return out
    t0 = time.monotonic()
    decision, silent_since, polls = None, None, 0
    while decision is None:
        s = live.read_state(live.address)
        now = time.monotonic()
        out["samples"].append(brief(s))
        if s is None:
            silent_since = silent_since or now
            decision = "silent" if now - silent_since > SILENT_S else None
        else:
            silent_since = None
            decision = watch_decision(s, out["start"], now - t0, handle.terminal is not None)
        polls += 1
        if decision is None:
            time.sleep(max(0.0, t0 + polls * T12_POLL_S - time.monotonic()))
    out.update(decision=decision, elapsed_s=round(time.monotonic() - t0, 3))
    alarm = decision == "alarm"
    if decision == "silent":
        out["silence"] = t12_silence(live)
        if out["silence"]["after"] is None:
            raise probe.BenchError("drive %d silent during the T12 move after one recovery" % live.address)
        alarm = alarmed(out["silence"]["after"])
    stop_id = None
    if decision.startswith("runaway"):
        out["stop"], stop_id = runaway_stop(live)
    elif alarm:
        out["stop"] = prepared_stop(live).get("outcome")
    out["terminal"] = terminal_summary(live.console.wait(handle, release=True))
    out["end"] = brief(live.read_state(live.address))
    if decision.startswith("runaway"):
        out.update(t12_release(live, stop_id))
    elif alarm:
        out["clear"] = t12_clear(live)
    elif not out["terminal"].get("ok"):
        out["reconcile"] = reconcile(live)
    return out


def t12_trial(live, out):
    """The encoder write and readback, the reads after it and the watched
    move, into ``out``; the prepared stop if anything raises."""
    try:
        out["readback"] = write(live, T12_KEY, T12_VALUE)
        settle = []
        for n in range(T12_SETTLE_READS):
            if n:
                time.sleep(T12_SETTLE_S)
            settle.append(live.read_state(live.address))
        out["after_write"] = [brief(s) for s in settle]
        out["settle_decision"] = settle_decision(settle)
        if out["settle_decision"] is not None:
            out["settle"] = t12_settle(live, out["settle_decision"])
            return
        t12_move(live, out.setdefault("move", {}))
    except BaseException:
        prepared_stop(live)
        raise


def t12_restore(live, base) -> dict:
    """The D7 exact restore of the encoder word after a fresh state read. A
    refusal or readback mismatch is recorded (with a fresh control word), not raised."""
    out = {"before": brief(live.read_state(live.address))}
    try:
        out["readback"] = write(live, T12_KEY, base)
    except probe.BenchError as refused:
        out["error"] = str(refused)
        try:
            out["word"] = control_words(live)[1]
        except probe.BenchError as unread:
            out["word_error"] = str(unread)
    out["after"] = brief(live.read_state(live.address))
    return out


def stopped_sample(live):
    """A fresh stopped, alarm-free read as a sample (probe.observe_stopped raises otherwise)."""
    s = stops.sample(probe.observe_stopped(live.console, address=live.address, timeout_s=live.timeout))
    if s:
        live.samples.append(s)
    return s


def t12_check(live) -> dict:
    """+T12_STEPS at T12_RPM with the baseline resolution: drive-reported change."""
    headroom(live)
    motion_ready(live)
    before = live.read_state(live.address)
    terminal, _ = relative(live, T12_STEPS, T12_RPM)
    after = live.read_state(live.address)
    out = {"ok": terminal.get("ok"), "outcome": terminal.get("outcome") or terminal.get("refused")}
    if before and after and stops.position(before) is not None and stops.position(after) is not None:
        out["delta"] = stops.position(after) - stops.position(before)
        out["alarm"] = after["alarm"]
    if not terminal.get("ok"):
        out["reconcile"] = reconcile(live)
    return out


def case_encoder(live, out):
    """T12 with the owner present: encoder resolution T12_VALUE in RAM,
    never saved. Gates without a frame first: the algorithm word equal to the
    baseline word and not open loop, the live encoder word equal to the
    baseline, the D7 restore proof and the admission of T12_VALUE. Then the
    trial, the restore in ``finally``, enable when released and the check move."""
    base = baseline_value(live, T12_KEY)
    algorithm = baseline_value(live, "control.algorithm")
    words = control_words(live)
    out.update(baseline=base, value=T12_VALUE, algorithm=words[0], live_word=words[1])
    if words[0] != algorithm or words[0] == OPEN_LOOP:
        out["not_run"] = "algorithm word %s (baseline %s): not the baseline closed-loop word" % (words[0], algorithm)
        return out
    if words[1] != base:
        out["not_run"] = "encoder word %s differs from the baseline %s" % (words[1], base)
        return out
    out["restore_proof"] = restore_check(live, T12_KEY, base)
    if not out["restore_proof"].get("admitted"):
        out["not_run"] = "restore not proven: %s %s" % (out["restore_proof"].get("rule"), out["restore_proof"].get("reason"))
        return out
    out["admission"] = restore_check(live, T12_KEY, T12_VALUE)
    if not out["admission"].get("admitted"):
        out["not_run"] = "encoder-resolution %d refused before TX: %s" % (T12_VALUE, out["admission"].get("reason"))
        return out
    headroom(live)
    s = live.read_state(live.address)
    out["before"] = brief(s)
    if s is None or alarmed(s) or stops.moving(s):
        out["not_run"] = "drive %d not stopped and alarm-free before the write" % live.address
        return out
    try:
        t12_trial(live, out)
    finally:
        out["restore"] = t12_restore(live, base)
    if out["restore"].get("readback") != base:
        raise probe.BenchError("encoder resolution on drive %d not restored: %s" % (live.address, out["restore"]))
    s = stopped_sample(live)
    out["stopped"] = brief(s)
    if s is not None and s["motion"] & RELEASED:
        out["enable"] = live.call("enable", address=live.address).get("outcome")
        time.sleep(1.1)  # HW-15: accepted enable bytes hold starts for 1 s.
    out["check_move"] = t12_check(live)
    return out


def run_cases(live, args, cases):
    detail = {"cases": {}, "address": live.address}
    live.partial = detail["cases"]
    live.record["input_agreement"] = records.check_input_agreement(live.console, timeout_s=live.timeout)
    records.use_drive(live.console, live.address, timeout_s=live.timeout)
    # Run-entry reads. The application may already hold earlier pins for this session.
    detail["pins"] = {}
    for group in ("control", "tuning.filters", "tuning.current-loop", "tuning.la", "tuning.collision"):
        entry = records.read_group(live.console, live.address, group, timeout_s=live.timeout)
        detail["pins"][group] = {"operation_id": entry.get("operation_id"), "raw": entry.get("raw")}
    live.call("tuning-candidates", host_args=("reset",))
    # Recorded before any case runs, so the reason survives a run that stops earlier.
    for cid in cases:
        if CASES[cid]["kind"] == "encoder" and not owner_present(args):
            detail["cases"][cid] = {"not_run": CASES[cid]["reason"]}
    for cid in cases:
        kind = CASES[cid]["kind"]
        try:
            if kind == "not-run":
                detail["cases"][cid] = {"note": CASES[cid]["reason"]}
            elif kind == "encoder":
                if owner_present(args):
                    case_encoder(live, detail["cases"].setdefault(cid, {}))
            elif kind == "baseline":
                case_baseline(live, detail["cases"].setdefault(cid, {}))
            elif kind == "candidates":
                case_candidates(live, cid, detail["cases"].setdefault(cid, {}))
            elif kind == "gains":
                case_gains(live, cid, detail["cases"].setdefault(cid, {}))
            elif kind == "threshold":
                case_threshold(live, detail["cases"].setdefault(cid, {}))
            elif kind == "closed-loop":
                case_closed_loop(live, detail["cases"].setdefault(cid, {}))
            elif kind == "algorithm":
                detail["cases"][cid] = case_algorithm(live)
            elif kind == "collision":
                case_collision(live, detail["cases"].setdefault(cid, {}))
        except BaseException:
            attempts = live.snapshots.get("tuning_moves", [])
            stop_attempted = attempts and attempts[-1].get("stop_attempted")
            if live.console.synchronized and not live.stop_unconfirmed and not stop_attempted:
                try:
                    prepared_stop(live)
                except (Exception, KeyboardInterrupt) as error:
                    live.detail["stop_error"] = str(error) or "interrupted"
            raise
    detail["alarms"] = live.alarms
    detail["relay_operations"] = live.relay_operations
    return detail


# --------------------------------------------------------------------------
# Plan and verdicts

def verify_trial_settings(restoration):
    """Cases own their setter and inverse. Leave profile and snapshot routes intact."""
    for step in restoration["steps"]:
        if step["route"] == "ordinary" and not records.stage_step(step):
            step["verify_only"] = True


def motion_cases(args):
    """Only these tuning trials use the selected-axis motion profile."""
    selected = []
    for cid in args.cases or ():
        case = CASES.get(cid)
        if not case or case.get("y0") and args.address != OWNER:
            continue
        if case["kind"] == "gains" and not gain_fields(case, args):
            continue
        if case["kind"] in ("baseline", "candidates", "gains", "threshold", "closed-loop") or (
                cid == "T12" and owner_present(args)):
            selected.append(cid)
    return selected


def plan(args, baseline, facts_):
    """Scenario-record fields of one control-tuning run, before any port access."""
    address = args.address
    keys = set()
    for cid in args.cases:
        case = CASES[cid]
        if case.get("y0") and address != OWNER:
            continue
        if case["kind"] == "gains":
            fields = gain_fields(case, args)
            if not fields:
                continue
            keys.update("%s.%s" % k for k in case["keys"] if k[1] in fields)
        if case.get("key"):
            keys.add(case["key"])
        for key, _ in case.get("keys", ()) if case["kind"] == "candidates" else ():
            keys.add(key)
        if case["kind"] == "threshold":
            keys.add("filters.deviation-threshold")
        if case["kind"] == "closed-loop":
            keys.add("control.closed-maximum-current")
        if case["kind"] == "collision":
            keys.update(("collision.threshold", "collision.current"))
        if case["kind"] == "encoder" and owner_present(args):
            keys.add(T12_KEY)
        if address == OWNER and (case.get("y0") or case["kind"] in ("baseline", "closed-loop")):
            keys.add("io.y0")
    write_list = [{"drive": address, "key": k, "index": None, "candidate": None} for k in sorted(keys)]
    if motion_cases(args):
        write_list += [{"drive": address, "key": k, "index": None, "candidate": None}
                       for k in ("profile.acceleration", "profile.deceleration", "profile.speed", "profile.target")]
    restoration = records.restoration_plan(baseline, write_list, args.image_level, facts_)
    verify_trial_settings(restoration)
    cases = [{"id": c, "required": True, "assertion": CASES[c]["assertion"], "required_levels": list(CASES[c]["levels"])}
             for c in args.cases]
    commands = ["control read A; tuning filters|current-loop|la|collision read A (session pins can predate these reads)",
                "tuning candidates reset",
                "between Y0 trials retain the view and bench clear at 24 edges before the next watch",
                "per candidate: tuning candidates check GROUP FIELD BASELINE A (restore proof, no frame); the setter "
                "(control set / tuning GROUP set) with its fresh reads and facts; M x5; the setter back to the "
                "baseline word; read back; M x2",
                "M only: read config, read state, motion-profile read, owner-qualified relation if required, bench, move relative 2000 "
                "steps native RPM configured, read state to the end, bench; the return move to the start position",
                "alarm 5 (T3, T9; drives 2, 4): recover only if needed, stop fast, two equal stopped Err5 reads, "
                "alarm-clear, checked stop and fresh state, enable if released",
                "T3: deviation threshold bisection at 120 and 600 rpm; tuning candidates threshold 8000|65535; reset",
                "cleanup: stop fast, check Y0 and settings without replay, check the pinned profile for motion cases"]
    if "T12" in args.cases:
        commands.insert(-1, (
            "T12 (--owner-present): control read A (algorithm word = baseline and not 1, encoder word = baseline); "
            "tuning candidates check control encoder-resolution BASELINE A and %d A (restore proof and admission, no "
            "frame); read state; control set encoder-resolution %d A, read back (RAM, never saved); read state x%d; "
            "move relative %d steps native %d configured, read state every %d ms for <= %.0f s; runaway (position "
            "more than %d from the start, speed word above %d, RUNNING after %.0f s, drift after the write): stop fast A, "
            "motor-release A; alarm: stop fast A, read state x2, alarm-clear A once; finally control set "
            "encoder-resolution BASELINE A (D7 exact restore), read back; read state (stopped), enable A if released; "
            "check move relative %d at %d rpm" % (
                T12_VALUE, T12_VALUE, T12_SETTLE_READS, T12_STEPS, T12_RPM, T12_POLL_S * 1000, T12_WATCH_S,
                T12_RUNAWAY * T12_STEPS, T12_RUNAWAY * T12_RPM, T12_WATCH_S, T12_STEPS, T12_RPM)
            if owner_present(args) else "T12: NOT RUN without --owner-present (no frame)"))
    bounds = {"address": address, "move_steps": M_STEPS, "rpm": [M_RPM, M_FAST_RPM], "moves_per_candidate": MOVES,
              "returns": RETURNS, "threshold_steps": THRESHOLD_STEPS, "alarm_drives": list(ALARM_DRIVES),
              "exposure": "M commands +2000. Return -2000 at 120 rpm. After Err5 retrace only 0..2000 observed steps"}
    if "T12" in args.cases:
        bounds["t12"] = {"owner_present": owner_present(args), "value": T12_VALUE, "steps": T12_STEPS, "rpm": T12_RPM,
                         "poll_ms": int(T12_POLL_S * 1000), "watch_s": T12_WATCH_S,
                         "runaway_position": T12_RUNAWAY * T12_STEPS, "runaway_speed_word": T12_RUNAWAY * T12_RPM,
                         "tolerance": T12_TOLERANCE, "storage": "RAM; no save"}
    expected = {"controller-timestamped": "aux1 edges of Y0 2/4/5 per move (tuning.json)",
                "drive-reported": "final positions, IN_POSITION samples, alarms and recoveries",
                "read back": "setter readbacks; the D7 restore terminals name their source read",
                "sent": "refused setters leave the latest operation unchanged"}
    return write_list, restoration, cases, commands, bounds, expected, []


def _not_reached(run, cid, reason, ev):
    for level in CASES[cid]["levels"]:
        run.verdict(cid, level, "NOT RUN", reason, ev)


def verified_change(row, proof, *, exact=False):
    base = row.get("baseline")
    receipt = row.get("restore") or {}
    return (type(base) is int and proven_restore(proof, base, exact=exact)
            and type(row.get("value")) is int and row.get("readback") == row["value"]
            and receipt.get("readback") == base and restored_source(proof, receipt))


def zero_traffic(w):
    return (w.get("accepted") is False and w.get("result") == "invalid"
            and type(w.get("latest_before")) is int and w["latest_before"] == w.get("latest_after"))


def complete_move(t, rpm):
    start = t.get("start_position")
    forward, back = t.get("terminal") or {}, t.get("return") or {}
    return (t.get("rpm") == rpm and t.get("steps") == M_STEPS and type(start) is int
            and observed_move(forward)
            and (t.get("alarm") or {}).get("alarm") == 0 and t.get("final_position") == start + M_STEPS
            and t.get("return_start") == start + M_STEPS
            and observed_move(back) and back.get("steps") == -M_STEPS
            and (t.get("return_alarm") or {}).get("alarm") == 0 and t.get("returned_to") == start)


def threshold_trial(row, proof, rpm):
    trial = row.get("trial") or {}
    alarm = trial.get("alarm") or {}
    if (not verified_change(row, proof) or row.get("rpm") != rpm or trial.get("rpm") != rpm
            or trial.get("before_return") != 4000 or row.get("alarm") != alarm.get("alarm")):
        return False
    if row["alarm"] == 0:
        return complete_move(trial, rpm)
    start, here, back = trial.get("start_position"), trial.get("return_start"), trial.get("return")
    if type(start) is not int or type(here) is not int or not 0 <= here - start <= M_STEPS:
        return False
    terminal, reconcile = trial.get("terminal") or {}, trial.get("reconcile") or {}
    returned = (here == start if back is None else
                here != start and back.get("steps") == start - here and observed_move(back)
                and trial.get("returned_to") == start and (trial.get("return_alarm") or {}).get("alarm") == 0)
    return (row["alarm"] == 5 and alarm.get("stop") == alarm.get("alarm_clear") == "observed" and returned
            and trial.get("steps") == M_STEPS and alarm_move(terminal)
            and reconcile.get("stopped") is True and reconcile.get("stop") == "observed")


def expected_candidates(cid, out, rows):
    case = CASES[cid]
    if cid == "T9":
        return ([r.get("percent") for r in rows] == [50, 25, 10]
                and all(r.get("key") == "control.closed-maximum-current" for r in rows))
    if cid == "T8":
        return len(rows) == 1 and rows[0].get("key") == case["key"]
    if case["kind"] == "gains":
        keys = ["%s.%s" % k for k in case["keys"] if k[1] in out.get("fields", [])]
        return (bool(keys) and [r.get("key") for r in rows] == [key for key in keys for _ in range(2)]
                and all(type(r.get("baseline")) is int and r.get("value") == percent(r["baseline"], share)
                        for r, share in zip(rows, [75, 125] * len(keys))))
    pairs = case["keys"] if "keys" in case else [(case["key"], case["values"])]
    return [(r.get("key"), r.get("value")) for r in rows] == [(k, v) for k, values in pairs for v in values]


def valid_watch(trial, delay):
    start, stop, end = trial.get("t0_us"), trial.get("stop_view_us"), trial.get("t1_us")
    return (trial.get("lock_delay_ms") == delay and type(start) is int and type(stop) is int and type(end) is int and start <= stop
            and end - stop >= (delay + BRAKE_WATCH_S * 1000) * 1000 and isinstance(trial.get("edges"), list)
            and trial.get("brake_edges") == brake_edges(trial["edges"], stop, end))


def brake_timing(commands, trials):
    # First enable primes the output. Time the following release and enable.
    for row in commands[2:]:
        start = row.get("started_us")
        if type(start) is not int or row.get("lost_edges") != []:
            return False
        if not any(edge["at_us"] >= start and edge["active"] == (row["command"] == "motor-release")
                   for edge in row.get("edges", [])):
            return False
    return all(valid_watch(t, 200) and measured_interval(t, 5) for t in trials)


def threshold_bracket(b, proof, rpm):
    steps = b.get("steps") or []
    passing, alarming, expected = 4000, 0, 4000
    for i, row in enumerate(steps):
        if row.get("value") != expected or not threshold_trial(row, proof, rpm):
            return False
        if row["alarm"]:
            if not i:
                return False
            alarming = expected
        else:
            passing = expected
        expected = 1 if not i else bisect_next(passing, alarming)
    return ((len(steps) == THRESHOLD_STEPS or (len(steps) < THRESHOLD_STEPS and expected is None))
            and b.get("lowest_passing") == passing and b.get("highest_alarming") == alarming)


def measured_interval(trial, y0):
    if trial.get("lost_edges") != []:
        return False
    if y0 == 5:
        return isinstance(trial.get("edges"), list)
    return (trial.get("interval_ms") is not None and bool(trial.get("edges"))
            and "t0_us" in trial and "t1_us" in trial and y0_interval(trial, y0) == trial["interval_ms"])


def case_verdicts(run, cid, detail, error):
    case = CASES[cid]
    out = (detail.get("cases") or {}).get(cid)
    ev = ["tuning.json"]
    if case["kind"] == "not-run":
        _not_reached(run, cid, case["reason"], ev)
        return
    if not out:
        _not_reached(run, cid, "not reached: %s" % (error or "no record"), ev)
        return
    if out.get("not_run"):
        _not_reached(run, cid, out["not_run"], ev)
        return
    kind = case["kind"]
    if kind == "encoder":
        passed, reason = t12_verdict(out)
        if error and not passed:
            reason += "; run stopped: %s" % error
        run.verdict(cid, "drive-reported", "PASS" if passed else "FAIL", reason, ev)
        return
    if kind == "algorithm":
        writes = {str(v): w for v, w in out.get("writes", {}).items()}
        checks = {str(v): c for v, c in out.get("checks", {}).items()}
        ok = (writes.keys() == checks.keys() == {"1", "2"} and all(map(zero_traffic, writes.values()))
              and all(c.get("admitted") is False and c.get("reason") == "algorithm_refused" for c in checks.values()))
        run.verdict(cid, "sent", "PASS" if ok else "FAIL", "algorithm 1/2: %s" % writes, ev)
        return
    if kind == "collision":
        notes, ok = [], out.keys() == COLLISION.keys()
        pins = set()
        for key, row in out.items():
            if row.get("not_run"):
                ok = False
                notes.append("%s %s" % (key, row["not_run"]))
                continue
            proof = row.get("restore_proof") or {}
            pins.add(proof.get("pin_operation_id"))
            good = (row.get("value") == COLLISION.get(key) and row.get("baseline") == row.get("restored") == 0
                    and verified_change(row, proof, exact=True))
            ok = ok and good
            notes.append("%s %s read back %s, restore %s (source %s, expected %s)" % (
                key, row.get("value"), row.get("readback"), row.get("restored"),
                (row.get("restore") or {}).get("exact_restore_source"), proof.get("pin_operation_id")))
        run.verdict(cid, "read back", "PASS" if ok and len(pins) == 1 else "FAIL", "; ".join(notes), ev)
        return
    if kind == "baseline":
        sets = {k: v for k, v in out.items() if k.startswith("y0_") or k == "polls"}
        trials = [t for v in sets.values() for t in v]
        wired = sets.keys() == {"y0_2", "y0_4"} and all(len(v) == BASELINE_MOVES for v in sets.values())
        polls = sets.keys() == {"polls"} and len(trials) == 3
        ok = (wired or polls) and all(complete_move(t, M_RPM) for t in trials)
        notes = ["%s: %s" % (k, summary(v)) for k, v in sets.items()]
        measured = wired and all(measured_interval(t, y0) for y0 in (2, 4) for t in sets["y0_%d" % y0])
        if wired:
            commands, brake = out.get("brake_commands", []), out.get("brake_stop", [])
            ok = (ok and [r.get("command") for r in commands] == ["motor-release", "enable"] * 2
                  and len(brake) == 2 and all(complete_move(t, M_RPM) for t in brake))
            measured = measured and ok and brake_timing(commands, brake)
            notes.append("brake commands %d, stop watches %d" % (len(commands), len(brake)))
        for level in case["levels"]:
            verdict = "PASS" if ok and (measured or level != "controller-timestamped") else "FAIL" if not ok else "indeterminate"
            run.verdict(cid, level, verdict, "; ".join(notes), ev)
        return
    if kind == "threshold":
        proof = out.get("restore_proof") or {}
        notes, ok = [], not error and {str(r) for r in out.get("brackets", {})} == {"120", "600"}
        for rpm, b in (out.get("brackets") or {}).items():
            notes.append("%s rpm: lowest passing %s, highest alarming %s, %d steps" % (
                rpm, b.get("lowest_passing"), b.get("highest_alarming"), len(b.get("steps", []))))
            ok = ok and threshold_bracket(b, proof, int(rpm))
        raised = out.get("raised") or []
        notes.append("raised: %s" % [(r["value"], r["alarm"]) for r in raised])
        ok = (ok and [r["value"] for r in raised] == [8000, 65535]
              and all(threshold_trial(r, proof, M_RPM) and r["alarm"] == 0
                      and r.get("call") == {"threshold_active": True, "threshold_value": r["value"]} for r in raised))
        run.verdict(cid, "drive-reported", "PASS" if ok else "FAIL", "; ".join(notes), ev)
        w = out.get("without_call") or {}
        sent = zero_traffic(w) and zero_traffic(out.get("after_reset") or {})
        run.verdict(cid, "sent", "PASS" if sent else "FAIL", "8000 without the call %s, 65535 after reset %s" % (
            w.get("result"), (out.get("after_reset") or {}).get("result")), ev)
        return
    rows = out.get("rows") or [r for k, v in out.items() if isinstance(v, list) and k not in ("baseline", "fields") for r in v]
    base = summary(out.get("baseline") or [])
    notes, ok, missing = [], bool(rows) and not error and len(out.get("baseline", [])) == MOVES, False
    rpm = M_FAST_RPM if cid == "T9" else M_RPM
    trials = list(out.get("baseline", []))
    ok = ok and expected_candidates(cid, out, rows)
    if case.get("brake"):
        ok = ok and (out.get("brake_setup") or {}).get("aux1_active") is False
    pins = set()
    for row in rows:
        if row.get("not_run"):
            missing = True
            notes.append("%s %s NOT RUN (%s)" % (row.get("key", ""), row.get("value"), row["not_run"]))
            continue
        s = summary(row.get("changed") or [])
        trials.extend(row.get("changed") or [])
        trials.extend(row.get("returned") or [])
        pins.add((row.get("restore_proof") or {}).get("pin_operation_id"))
        restored = row.get("restore")
        readback = restored.get("readback") if isinstance(restored, dict) else restored
        trend = beyond([t.get("interval_ms") for t in row.get("changed") or []], base["interval_ms"])
        notes.append("%s %s: interval %s (%s baseline %s), in-position %s, alarms %d, restored %s" % (
            row.get("key", ""), row.get("value"), s["interval_ms"], trend, base["interval_ms"], s["in_position_ms"],
            s["alarms"], readback))
        ok = (ok and verified_change(row, row.get("restore_proof") or {}, exact=cid in ("T8", "T9"))
              and len(row.get("changed", [])) == MOVES and len(row.get("returned", [])) == RETURNS)
        if ok and cid in ("T8", "T9"):
            share = row["percent"] if cid == "T9" else 50
            ok = row["value"] == percent(row["baseline"], share)
        if ok and cid == "T7":
            ok = (all(valid_watch(t, row["baseline"]) for t in out["baseline"] + row["returned"])
                  and all(valid_watch(t, row["value"]) for t in row["changed"]))
    ok = ok and len(pins) == 1 and all(complete_move(t, rpm) for t in trials)
    verdict = "NOT RUN" if missing and not [r for r in rows if not r.get("not_run")] else "PASS" if ok and not missing else "FAIL"
    for level in case["levels"]:
        if verdict == "PASS" and level == "controller-timestamped" and not all(
                measured_interval(t, case["y0"]) for t in trials):
            verdict = "indeterminate"
        run.verdict(cid, level, verdict, "; ".join(notes) or None, ev)
