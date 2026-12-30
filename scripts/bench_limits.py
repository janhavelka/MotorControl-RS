"""Wired bench 11: limit inputs and soft limits (`limits` scenario).

Hardware limits: X1 (``relay2``) holds the power-up function 2 (positive
limit) and X2 (``relay1``) function 3 (negative limit) on drives 1, 2 and 4.
Each relay drives the same X pin of all three drives. One run folder runs one
or more cases (``--cases``) on drive 4, or on drives 1, 2 and 4 for the group
and stationary cases. Drives 1 and 2 (``--address``) run L1, L3 and S4 with
polls only (prompt 11 bench step 1); ``Live.address`` is the run's drive. Every ON goes through ``bench_records.bench_on`` (D14
interlock); a running member is named with its pre-start ``io read`` and the
effect ``limit``. Drive 4's Y0 = 2 (running) gives the controller-timestamped
edge unless ``--polls-only`` (the V-01 run: no I/O write reaches drive 4).

The analysis reuses prompt 07's witnesses (``bench_stop_inputs.classify``)
with the limit's own status bit: a move toward the limit is "input-stopped"
when it stopped short after the assertion with nothing else to explain it; a
move away is "not stopped" when it ran to its endpoint. Every trial records the
motion word bits 4-6, the alarm word and the position at the end of the hold,
after the release and after the prepared stop. An unexpected flag ends the
physical trial. Only S4 uses the planned soft-limit exit.

Soft-limit cases use the production enable route. S5 remains excluded.
"""
import random
import bench_clock as time

import bench_group
import bench_position as readiness
import bench_probe as probe
import bench_records as records
import bench_stop_inputs as stop

OWNER = records.FIXTURE["y0_owner"]
LIMITS = {"positive": {"output": "relay2", "terminal": "x1", "function": 2, "bit": 2},
          "negative": {"output": "relay1", "terminal": "x2", "function": 3, "bit": 4}}
RUNNING, IN_POSITION, HOMED, ALARM, RELEASED, POSITIVE_FLAG, NEGATIVE_FLAG = 4, 1, 2, 8, 16, 32, 64
POST_RELEASE_S = 2.0
MOVE_STEPS = 4000
OTHER_DRIVE_CASES = ("L1", "L3", "S4")  # Drives 1 and 2, polls only (prompt 11 bench step 1).
Y0_FACTS = list(stop.Y0_FACTS)
PROFILE_KEYS = stop.PROFILE_KEYS

# Case table (prompt 11 bench step 4). trials: (limit, signed steps or rpm);
# runs repeat the trial list. kind selects the runner.
CASES = {
    "L1": dict(kind="move", trials=[("positive", MOVE_STEPS)], runs=3, hold_ms=3000, delay_s=1.0, over_limit=0,
               levels=["drive-reported", "controller-timestamped"],
               assertion="0x0017 = 0, +4000 move at 60 rpm, relay2 (X1, function 2) 3000 ms at ~1/3 travel: the drive "
                         "stops short; bits 4-6, alarm, position and recovery recorded"),
    "L2": dict(kind="move", trials=[("positive", -MOVE_STEPS)], runs=2, hold_ms=3000, delay_s=1.0, over_limit=0,
               levels=["drive-reported"],
               assertion="0x0017 = 0, -4000 move, X1 asserted mid-move (away from the positive limit): effect recorded, "
                         "reproduced twice"),
    "L3": dict(kind="move", trials=[("negative", -MOVE_STEPS), ("negative", MOVE_STEPS)], runs=2, hold_ms=3000,
               delay_s=1.0, over_limit=0, levels=["drive-reported"],
               assertion="0x0017 = 0, -4000 (toward) and +4000 (away) moves with relay1 (X2, function 3) mid-move: "
                         "mirror of L1/L2"),
    "L4": dict(kind="move", trials=[("positive", MOVE_STEPS), ("negative", -MOVE_STEPS)], runs=3, hold_ms=3000,
               delay_s=1.0, over_limit=1, levels=["drive-reported"],
               assertion="0x0017 = 1: L1 and the L3 toward case, 3 runs each; stop distance, bit 4 and alarm against L1"),
    "L6": dict(kind="recovery", trials=[("positive", MOVE_STEPS), ("negative", -MOVE_STEPS)], runs=1, hold_ms=3000,
               delay_s=1.0, over_limit=0, levels=["drive-reported"],
               assertion="after a toward stop with the limit held: deassert, then a 1000-step move toward and one away; "
                         "the recovery steps the drive needed recorded"),
    "L7": dict(kind="velocity", trials=[("positive", 60), ("negative", -60)], runs=2, hold_ms=1500, delay_s=0.0,
               over_limit=0, levels=["drive-reported"],
               assertion="velocity +60 rpm 1000 ms with relay2 at ~0.5 s, mirror -60 rpm with relay1: the drive stops; "
                         "the velocity result names the reason"),
    "L9": dict(kind="group", trials=[("positive", MOVE_STEPS)], runs=1, hold_ms=3000, delay_s=1.0, over_limit=0,
               levels=["drive-reported"],
               assertion="staged group 1, 2, 4, +4000, relay2 mid-move: every member stops short"),
    "L10": dict(kind="stationary", trials=[("positive", None), ("negative", None)], runs=1, hold_ms=2000,
                over_limit=0, levels=["drive-reported"],
                assertion="drives 1, 2, 4 stopped: relay2 then relay1 held 2 s each; status and alarm per drive, no motion"),
    "L5a": dict(kind="held", trials=[("positive", None), ("negative", None)], runs=1, hold_ms=4000, over_limit=0,
                levels=["sent"],
                assertion="drive 4 stopped, the limit line held: moves +500 and -500 and velocity +60 and -60 rpm "
                          "refused before TX (limit_input_active, no operation, debug traffic unchanged)"),
    # Soft limits through the production enable route (one flow per run; S4 its own run per 0x0017 value).
    "S1": dict(kind="soft", trials=[], runs=1, over_limit=0, levels=["read back"],
               assertion="home 35 (auxiliary 7, reference and soft-limits facts), pairs +500/-500, driver set soft-limit 1: "
                         "read back 1, host soft limits [-500, 500] installed only after the readback, flags clear"),
    "S2": dict(kind="soft", trials=[], runs=1, over_limit=0, levels=["drive-reported"],
               assertion="bound: absolute moves to +400 and -400 complete at their targets"),
    "S3": dict(kind="soft", trials=[], runs=1, over_limit=0, levels=["sent"],
               assertion="bound: absolute move to +700 refused before TX (soft_limit_endpoint, no operation, no traffic)"),
    "S4": dict(kind="soft-velocity", trials=[], runs=1, over_limit=0, levels=["drive-reported"],
               assertion="bound at the run's 0x0017: velocity +60 rpm 1000 ms from 0 stops near +500 with bit 5, then -60 rpm "
                         "near -500 with bit 6; result SOFT_LIMIT (29); final positions and flags recorded"),
    "S6": dict(kind="soft", trials=[], runs=1, over_limit=0, levels=["sent"],
               assertion="bound: position-clear makes the state unknown; the next move refused before TX "
                         "(soft_limit_state_unknown); disable, home and enable recover"),
    "S7": dict(kind="soft", trials=[], runs=1, over_limit=0, levels=["drive-reported"],
               assertion="disable read back (known disabled, host limits removed); absolute move to +700 completes"),
}


def flags(s: dict | None) -> dict | None:
    """Motion word bits 3-6, the alarm word, the X status and the position of one sample."""
    if not s:
        return None
    m = s["motion"]
    return {"motion": m, "alarm": s["alarm"], "alarm_bit": bool(m & ALARM), "released": bool(m & RELEASED),
            "positive_flag": bool(m & POSITIVE_FLAG), "negative_flag": bool(m & NEGATIVE_FLAG),
            "running": bool(m & RUNNING), "homed": bool(m & HOMED), "inputs": s["inputs"], "speed": s["speed"],
            "position": stop.position(s), "address": s.get("address")}


class Live(stop.Live):
    """Run state of one limits run; the prompt 07 helpers use the same fields."""

    def __init__(self, console, run, baseline, args, facts, timeout, cid):
        self.console, self.run, self.baseline, self.args, self.facts = console, run, baseline, args, facts
        self.timeout = timeout
        self.case = dict(CASES[cid], y0=None if args.polls_only else 2)
        self.address = getattr(args, "address", None) or OWNER
        self.samples, self.views, self.events, self.trials = [], [], [], []
        self.snapshots = {}
        self.source_ids = {}
        self.detail = {}
        self.prior_l1 = None
        self.record = {"running_members": [], "max_age_ms": records.MAX_AGE_MS, "read_last": self.address,
                       "limit_stimulus": True}
        self.rng = random.Random(11)
        self.written = set()
        self.over_limit = None
        self.pending_setting = None

    def select(self, cid):
        self.case = dict(CASES[cid], y0=None if self.args.polls_only else 2)

    def state(self, address=OWNER):
        state = super().state(address)
        if self.case["kind"] in ("held", "stationary"):
            check_idle_motion(self, state, address)
        if not state or state["address"] != address or stop.position(state) is None:
            raise probe.BenchError("missing limit sample on drive %d" % address)
        if state["alarm"] or state["motion"] & (ALARM | RELEASED | POSITIVE_FLAG | NEGATIVE_FLAG):
            raise probe.BenchError("unexpected alarm, release or overtravel on drive %d" % address)
        return state


def motion_ready(live):
    return stop.motion_ready(live, live.address)


def named(address, limit, operation_id, pre, console_id=None, console_address=None):
    spec = LIMITS[limit]
    member = {"output": spec["output"], "terminal": spec["terminal"], "effect": "limit", "function": spec["function"],
              "polarity": 0, "operation_id": operation_id, "address": address, "io_read": pre["io_read"],
              "between": list(pre["between"])}
    if console_id is not None:
        member.update(console_operation_id=console_id, console_address=console_address)
    return member


def pulse(live, limit, hold_ms, members):
    """One interlocked relay ON (the limit's line) with the named running members."""
    output = LIMITS[limit]["output"]
    live.record["running_members"] = members
    try:
        reply = records.bench_on(live.console, output, hold_ms, live.record)
    finally:
        live.record["running_members"] = []
    on = records._bench_view(reply)["outputs"][output]
    live.views.append(reply)
    return on["on_us"], on["on_us"] + hold_ms * 1000


def off_us(live, limit, on_us, hold_ms):
    output = LIMITS[limit]["output"]
    view = live.views[-1] if live.views else {}
    o = records._bench_view(view)["outputs"].get(output, {})
    off = o.get("off_us")
    if (view.get("ok") and o.get("on_us") == on_us and o.get("active") is False and
            o.get("hold_ms") == hold_ms and o.get("off_reason") == "hold_elapsed" and
            type(off) is int and on_us + hold_ms * 1000 <= off <= view["now_us"]):
        return off
    raise probe.BenchError("%s OFF not confirmed after %d ms hold" % (output, hold_ms))


def phase_flags(samples: list, on_us: int, off_us_: int) -> dict:
    """Last sample of the drive while the limit was held and the last one after the release."""
    held = [s for s in samples if s and on_us <= s["windows"]["motion"][0] and s["windows"]["motion"][1] <= off_us_]
    after = [s for s in samples if s and s["windows"]["motion"][0] >= off_us_]
    flagged = [s for s in samples if s and s["windows"]["motion"][0] >= on_us and s["motion"] & (POSITIVE_FLAG | NEGATIVE_FLAG)]
    return {"held_last": flags(held[-1]) if held else None, "released_last": flags(after[-1]) if after else None,
            "first_flag": flags(flagged[0]) if flagged else None,
            "flag_us": None if not flagged else flagged[0]["windows"]["motion"][1] - on_us,
            "released_seen": any(s["motion"] & RELEASED for s in samples if s and s["windows"]["motion"][0] >= on_us),
            "alarm_seen": sorted({s["alarm"] for s in samples if s and s["alarm"]})}


def recover(live, address=OWNER):
    """A physical limit trial must end idle without clearing an unexpected fault."""
    s = flags(stop.sample(records.enabled_idle(live, address)))
    if not s or s["inputs"] or s["motion"] & (POSITIVE_FLAG | NEGATIVE_FLAG):
        raise probe.BenchError("drive %d still reports an input or overtravel" % address)
    return {"steps": [{"step": "start", "flags": s}], "needed": ["none"], "final": s}


def move_trial(live, limit, steps, hold_ms, delay_s, *, stimulus=True):
    """One finite move of the run's drive with the limit line ON at ``delay_s``
    after the start acceptance (``stimulus``), observed through the hold, the
    release and POST_RELEASE_S; the prepared stop if still moving; then the
    recovery."""
    spec = LIMITS[limit]
    address = live.address
    motion_ready(live)
    pre = stop.pre_start(live, address=address)
    start_position = stop.position(pre["state"]) if pre["state"] else None
    handle = live.console.begin("move-relative", move_args=(str(steps), "steps", "native", "60", "configured"),
                                address=address, timeout_s=max(live.timeout, 40))
    toward = (steps > 0) == (limit == "positive")
    trial = {"limit": limit, "function": spec["function"], "input_bit": spec["bit"], "steps": steps, "toward": toward,
             "hold_ms": hold_ms, "y0": live.case.get("y0"), "start_position": start_position,
             "over_limit": live.over_limit, "stimulus": stimulus, "address": address}
    if not handle.accepted:
        trial["refused"] = live.console.wait(handle)
        return trial
    accepted = time.monotonic()
    first = len(live.samples)
    # L6 follow-ups have no pulse. A 1000-step move may finish by the pulse delay.
    if not stop.wait_running(live, accepted, delay_s if stimulus else 0.0, address=address):
        raise probe.BenchError("no RUNNING witness before limit stimulus" if stimulus else
                               "no RUNNING witness on recovery move")
    trial["operation_id"] = handle.operation_id
    if stimulus:
        try:
            on, off = pulse(live, limit, hold_ms, [named(address, limit, handle.operation_id, pre)])
            trial["on_us"] = on
            stop.observe(live, [address], hold_ms / 1000.0 + POST_RELEASE_S)
            trial["off_us"] = off_us(live, limit, on, hold_ms)
        except records.InterlockRefused as error:
            trial["interlock_refused"] = error.entry.get("reason")
            stop.observe(live, [address], 5.0)
    else:
        stop.observe(live, [address], abs(steps) / 1000.0 + 1.5)
    return finish_trial(live, trial, handle, first, [address])


def finish_trial(live, trial, handle, first, addresses):
    last = live.samples[-1] if live.samples else None
    if last and stop.moving(last):
        trial["continued_motion"] = True
        trial["safety_stop_us"] = live.view()["now_us"]
        trial["safety"] = stop.reconcile(live, addresses)
    trial["terminal"] = t = live.console.wait(handle, release=True)
    trial["start_us"] = (t.get("trigger_evidence") or {}).get("latest_us")
    trial["samples"] = live.samples[first:]
    if trial.get("on_us"):
        trial["phases"] = phase_flags([s for s in trial["samples"] if s.get("address") in (live.address, None)],
                                      trial["on_us"], trial["off_us"])
    found, _ = stop.edges(live)
    trial["edges"] = [e for e in found if e["at_us"] >= (trial.get("on_us") or 0) - 3000000]
    trial["analysis"] = stop.classify(trial) if trial.get("on_us") else None
    trial["terminal_summary"] = {k: t.get(k) for k in ("ok", "state", "outcome", "status", "detail", "completion",
                                                       "polls", "raw_motion", "uncertain", "stop_inputs",
                                                       "stop_completion", "stop_due_us", "limit_inputs")}
    # The prepared stop reconciles an uncertain or failed operation; the state
    # before it is in the samples, the state after it in the recovery.
    trial["before_reconcile"] = flags(live.state(live.address))
    trial["reconcile"] = trial.get("safety") or stop.reconcile(live, [live.address])
    trial["recovery"] = recover(live, live.address)
    return trial


def selected_binding(live):
    wiring = live.checked("wiring")
    binding = records.read_binding(live.checked("read-config", address=live.address), live.address)
    records.check_selection(wiring, binding)
    return binding


def pin_window(live, name, binding, reply, words, **extra):
    records.read_binding(reply, live.address, binding)
    if name not in live.source_ids:
        if words != records.snapshot_words(live.baseline, live.address, name):
            raise probe.BenchError("%s restore source differs from the baseline" % name)
        live.source_ids[name] = reply["operation_id"]
        live.snapshots[name] = dict(operation_id=reply["operation_id"], address=live.address,
                                    binding_generation=binding[1], serial_generation=binding[2], words=words, **extra)
    check_source(live, name, binding, records.snapshot_words(live.baseline, live.address, name))


def check_source(live, name, binding, words):
    source = live.snapshots.get(name) or {}
    if ((source.get("address"), source.get("binding_generation"), source.get("serial_generation")) != binding
            or not live.source_ids.get(name) or source.get("operation_id") != live.source_ids[name]
            or source.get("words") != words):
        raise probe.BenchError("%s first restore source missing or binding changed" % name)


def check_sources(live, plan):
    """Check all pins before the first inverse, including on an aborted run."""
    steps = plan["steps"]
    if not any(step.get("snapshot") or records.stage_step(step) for step in steps):
        return None
    binding = selected_binding(live)
    for step in steps:
        if step["drive"] != live.address:
            raise probe.BenchError("limits restore would change binding")
        if step.get("snapshot"):
            check_source(live, step["snapshot"], binding, step["words"])
        if records.stage_step(step):
            profile = live.snapshots.get("action_profile") or {}
            original = live.baseline["drives"][str(live.address)]["reads"]["motion-profile"]["raw"]
            if ((profile.get("address"), profile.get("binding_generation"), profile.get("serial_generation")) != binding
                    or profile.get("original") != original or profile.get("current") != original
                    or records._target(step) != original[1:]):
                raise probe.BenchError("profile restore source or binding changed")
    return binding


def pin_velocity(live, binding=None):
    binding = binding or selected_binding(live)
    snap = live.checked("velocity-read", address=live.address)
    v = snap["velocity_parameters"]
    pin_window(live, "velocity", binding, snap,
               [v["raw_speed"], v["raw_acceleration_time"], v["raw_deceleration_time"]])


def velocity_trial(live, limit, rpm, hold_ms):
    spec = LIMITS[limit]
    records.use_drive(live.console, OWNER, timeout_s=live.timeout)
    pin_velocity(live)
    live.checked("velocity-qualification-install",
                 host_args=("rpm", "ramp", "inputs") + (("negative",) if rpm < 0 else ()))
    pre = stop.pre_start(live)
    handle = live.console.begin("velocity", velocity_args=(str(rpm), "rpm", "native", "1000", "configured", "normal"),
                                address=OWNER, timeout_s=max(live.timeout, 10))
    trial = {"limit": limit, "function": spec["function"], "input_bit": spec["bit"], "steps": None, "rpm": rpm,
             "toward": (rpm > 0) == (limit == "positive"), "hold_ms": hold_ms, "y0": live.case.get("y0"),
             "address": OWNER, "over_limit": live.over_limit,
             "start_position": stop.position(pre["state"]) if pre["state"] else None}
    if not handle.accepted:
        trial["refused"] = live.console.wait(handle)
        return trial
    accepted = time.monotonic()
    first = len(live.samples)
    if not stop.wait_running(live, accepted, 0.0, consecutive=2):
        raise probe.BenchError("no RUNNING witness before velocity limit stimulus")
    trial["operation_id"] = handle.operation_id
    try:
        on, off = pulse(live, limit, hold_ms, [named(OWNER, limit, handle.operation_id, pre)])
        trial["on_us"] = on
        stop.observe(live, [OWNER], hold_ms / 1000.0 + POST_RELEASE_S)
        trial["off_us"] = off_us(live, limit, on, hold_ms)
    except records.InterlockRefused as error:
        trial["interlock_refused"] = error.entry.get("reason")
        stop.observe(live, [OWNER], 2.0)
    trial = finish_trial(live, trial, handle, first, [OWNER])
    trial["competing_end_us"] = (trial.get("terminal") or {}).get("stop_due_us")
    if trial.get("on_us"):
        trial["analysis"] = stop.classify(trial)
    return trial


def group_trial(live, limit, steps, hold_ms, delay_s):
    """L9: one staged group move of drives 1, 2, 4 and one ON of the limit line,
    every member named with its pre-start io read (prompt 07 G1 shape)."""
    spec = LIMITS[limit]
    members = list(records.FIXTURE["input_drives"])
    live.checked("group-read-state", timeout_s=max(live.timeout, 10))
    pres = {}
    for address in members:
        io = live.checked("io", driver_args=("read",), address=address)
        pres[address] = {"io_read": {"ok": True, "operation_id": io["operation_id"], "started_us": io.get("started_us"),
                                     "raw": io["observation"]["raw"]}}
    positions = {}
    for address in members:
        s = live.state(address)
        positions[address] = stop.position(s) if s else None
    handle = live.console.begin("group-move", host_args=("relative", str(steps), "steps", "native", "60", "configured",
                                                         "start", "staged", "on-failure", "leave"),
                                timeout_s=max(live.timeout, 40))
    trial = {"limit": limit, "function": spec["function"], "input_bit": spec["bit"], "steps": steps,
             "toward": (steps > 0) == (limit == "positive"), "hold_ms": hold_ms, "start_positions": positions}
    if not handle.accepted:
        trial["refused"] = live.console.wait(handle)
        return trial
    group_id = handle.operation_id
    accepted = time.monotonic()
    first = len(live.samples)
    index = 0
    while time.monotonic() - accepted < delay_s:
        live.state(members[index % len(members)])
        index += 1
    read_ids = [pres[a]["io_read"]["operation_id"] for a in members]
    named_members = []
    for index, address in enumerate(members):
        own = group_id + 1 + index
        between = [{"command": "io", "operation_id": i, "read": True} for i in read_ids if i > pres[address]["io_read"]["operation_id"]]
        between += [{"command": "read-state", "operation_id": i} for i in range(read_ids[-1] + 1, group_id)]
        between += [{"command": "group-move", "operation_id": i, "motion": True} for i in range(group_id, own)]
        named_members.append(named(address, limit, own, {"io_read": pres[address]["io_read"], "between": between},
                                   console_id=group_id, console_address=handle.address))
    try:
        on, off = pulse(live, limit, hold_ms, named_members)
        trial["on_us"] = on
        stop.observe(live, members, hold_ms / 1000.0 + POST_RELEASE_S + 1.0)
        trial["off_us"] = off_us(live, limit, on, hold_ms)
    except records.InterlockRefused as error:
        trial["interlock_refused"] = error.entry.get("reason")
        stop.observe(live, members, 5.0)
    moving_members = [a for a in members if any(s["address"] == a and stop.moving(s) for s in live.samples[-6:])]
    if moving_members:
        trial["continued_motion"] = moving_members
        trial["safety"] = bench_group.fast_stop(live)
    trial["terminal"] = t = live.console.wait(handle, release=True)
    trial["samples"] = live.samples[first:]
    trial["members"] = [{k: m.get(k) for k in ("address", "operation_id", "start", "state", "outcome", "status", "detail",
                                                "completion", "start_tx_end_us", "running_observed")}
                        for m in (t.get("members") or []) if isinstance(m, dict)]
    trial["reconcile"] = stop.reconcile(live, members)
    if trial.get("on_us"):
        trial["per_member"] = {}
        for address in members:
            mine = [s for s in trial["samples"] if s["address"] == address]
            member = next((m for m in trial["members"] if m.get("address") == address), {})
            trial["per_member"][address] = dict(stop.classify({
                "on_us": trial["on_us"], "off_us": trial["off_us"], "samples": mine, "steps": steps,
                "start_position": positions[address], "start_us": member.get("start_tx_end_us"), "terminal": member,
                "edges": [], "y0": None, "function": spec["function"], "input_bit": spec["bit"]}),
                phases=phase_flags(mine, trial["on_us"], trial["off_us"]))
        trial["recovery"] = {a: recover(live, a) for a in members}
    return trial


def stationary_trial(live, limit, hold_ms):
    """L10: every drive stopped; the limit line held; status, alarm and speed per drive; no motion."""
    members = list(records.FIXTURE["input_drives"])
    before = {a: flags(live.state(a)) for a in members}
    first = len(live.samples)
    trial = {"limit": limit, "hold_ms": hold_ms, "before": before}
    try:
        on, off = pulse(live, limit, hold_ms, [])
        trial["on_us"] = on
        stop.observe(live, members, hold_ms / 1000.0 + 1.0)
        trial["off_us"] = off_us(live, limit, on, hold_ms)
    except records.InterlockRefused as error:
        trial["interlock_refused"] = error.entry.get("reason")
    trial["samples"] = live.samples[first:]
    bit = LIMITS[limit]["bit"]
    trial["per_drive"] = {}
    for a in members:
        mine = [s for s in trial["samples"] if s["address"] == a]
        trial["per_drive"][a] = {"input_seen": any(s["inputs"] & bit for s in mine),
                                 "moved": any(stop.moving(s) for s in mine),
                                 "phases": phase_flags(mine, trial.get("on_us") or 0, trial.get("off_us") or 0)
                                 if trial.get("on_us") else None}
    trial["recovery"] = {a: recover(live, a) for a in members}
    return trial


def stop_unexpected_start(live, handle, row):
    """Keep the original handle while the independent stop takes priority."""
    row["operation_id"] = handle.operation_id
    live.events.append(row)
    row["reconcile"] = stop.reconcile(live, [live.address])
    row["terminal"] = live.console.wait(handle, release=True)
    raise probe.BenchError("unexpected admission during limit refusal check")


def held_refusal(r, limit):
    return (r.get("ok") is False and r.get("result") == "unavailable" and
            r.get("reason") == "limit_input_active" and r.get("purpose") == "motion" and
            r.get("address") == OWNER and r.get("terminal") == LIMITS[limit]["terminal"] and
            type(r.get("operation_id")) is int and r["operation_id"] == 0 and
            r.get("debug_modes") == ["decoded", "decoded"] and r.get("tx_records") == 0 and
            type(r.get("observed_before")) is int and type(r.get("observed_after")) is int and
            r["observed_before"] == r.get("observed_after"))


def held_trial(live, limit, hold_ms):
    """L5a: the limit line held on stopped drives; each motion kind refused
    before TX, counted by the debug decoded traffic records (prompt 07 S5)."""
    trial = {"limit": limit, "hold_ms": hold_ms, "refusals": []}
    stop.motion_ready(live)
    pin_velocity(live)
    live.checked("velocity-qualification-install", host_args=("rpm", "ramp", "inputs", "negative"))
    baseline = trial["baseline"] = flags(stop.pre_start(live)["state"])
    check_idle_motion(live, baseline)
    if not baseline or not stationary(baseline, OWNER, baseline["position"]) or baseline["inputs"]:
        raise probe.BenchError("no stationary baseline with clear inputs before held limit")
    first = len(live.samples)
    previous = live.checked("debug", host_args=())["mode"]
    live.checked("debug", host_args=("decoded",))
    try:
        try:
            on, _ = pulse(live, limit, hold_ms, [])
        except records.InterlockRefused as error:
            trial["interlock_refused"] = error.entry.get("reason")
            return trial
        trial["on_us"] = on
        trial["state"] = flags(live.state(OWNER))
        if (not trial["state"] or trial["state"]["inputs"] != LIMITS[limit]["bit"] or
                not stationary(trial["state"], OWNER, baseline["position"])):
            raise probe.BenchError("held limit input not confirmed")
        for label, name, kwargs in (
                ("move +500", "move-relative", {"move_args": ("500", "steps", "native", "60", "configured")}),
                ("move -500", "move-relative", {"move_args": ("-500", "steps", "native", "60", "configured")}),
                ("velocity +60", "velocity", {"velocity_args": ("60", "rpm", "native", "1000", "configured", "normal")}),
                ("velocity -60", "velocity", {"velocity_args": ("-60", "rpm", "native", "1000", "configured", "normal")})):
            held = records._bench_view(live.view())["outputs"][LIMITS[limit]["output"]]
            if not held["active"] or held["on_us"] != on:
                raise probe.BenchError("limit hold ended before refusal check")
            before = live.checked("debug", host_args=())
            if before.get("mode") != "decoded" or type(before.get("observed")) is not int:
                raise probe.BenchError("no decoded traffic count before held limit check")
            r = {"label": label, "command": name, "observed_before": before["observed"]}
            trial["refusals"].append(r)
            handle = live.console.begin(name, address=OWNER, timeout_s=live.timeout, **kwargs)
            if handle.accepted:
                stop_unexpected_start(live, handle, r)
            reply = live.console.wait(handle)
            r.update({k: reply.get(k) for k in ("ok", "result", "reason", "terminal", "purpose", "address", "operation_id")})
            live.events.append(r)
            after = live.checked("debug", host_args=())
            count = after.get("observed")
            r.update(observed_after=count, debug_modes=[before["mode"], after.get("mode")],
                     tx_records=count - before["observed"] if type(count) is int else None)
            if not held_refusal(r, limit):
                raise probe.BenchError("held limit did not refuse %s before TX" % label)
        view = live.view()
        o = next(x for x in view["outputs"] if x["name"] == LIMITS[limit]["output"])
        trial["still_held"] = o["active"] and o["on_us"] == on
        if not trial["still_held"]:
            raise probe.BenchError("lost relay hold during refusal checks")
        remaining = (on + hold_ms * 1000 - view["now_us"]) / 1e6
        stop.observe(live, [OWNER], max(0.0, remaining) + 1.0)
        trial["off_us"] = off_us(live, limit, on, hold_ms)
    finally:
        if live.console.synchronized:
            live.checked("debug", host_args=(previous,))
    trial["state_after"] = flags(stop.sample(records.enabled_idle(live, OWNER)))
    trial["samples"] = live.samples[first:]
    if (not stationary(trial["state_after"], OWNER, baseline["position"]) or trial["state_after"]["inputs"] or
            not limit_samples(trial, OWNER, baseline["position"])):
        raise probe.BenchError("position changed or limit still active after held trial")
    return trial


def recovery_trial(live, limit, steps, hold_ms, delay_s, trials, index):
    """L6: a toward stop (L1 shape), then after the release a 1000-step move toward and one away."""
    trial = move_trial(live, limit, steps, hold_ms, delay_s)
    trial["index"] = index
    trials.append(trial)
    check_trial(trial)
    sign = 1 if steps > 0 else -1
    trial["follow"] = []
    for label, delta in (("toward", 1000 * sign), ("away", -1000 * sign)):
        follow = move_trial(live, limit, delta, hold_ms, delay_s, stimulus=False)
        follow["label"] = label
        trial["follow"].append(follow)
        check_trial(follow)
        follow["travel"] = follow["before_reconcile"]["position"] - follow["start_position"]


def set_over_limit(live, value):
    """0x0017 through `driver set over-limit` with CONFIGURE records, read back."""
    address = live.address
    records.use_drive(live.console, address, timeout_s=live.timeout)
    live.checked("read-config", address=address)
    live.state(address)
    config = live.checked("read-config", address=address)["config"]["raw"]
    if config["over_limit_stop"] == value:
        return config["over_limit_stop"]
    setting(live, "drive.over-limit", value)
    return live.checked("read-config", address=address)["config"]["raw"]["over_limit_stop"]


# Evidence left before each trial or soft flow. On 15 December a polls-only
# L1/L3 trial on drive 1 used about 2700 records and 1.6 MB; the default 20000
# records ran out during the restoration (wired bench 11 rerun). The margin
# keeps one trial, the restoration and the ending reads.
TRIAL_EVIDENCE_BYTES = 4 * 1024 * 1024
TRIAL_EVIDENCE_RECORDS = 6000


def require_headroom(live):
    """Refuse the next trial unless it and the run's restoration fit the evidence budget."""
    problem = probe.headroom_problem(live.console, TRIAL_EVIDENCE_BYTES, TRIAL_EVIDENCE_RECORDS,
                                     "one trial and the restoration")
    if problem:
        raise probe.BenchError(problem + "; no further trial")


def check_trial(trial):
    """Reconciliation cannot grant permission to start another trial."""
    terminal = trial.get("terminal") or {}
    if (trial.get("interlock_refused") or trial.get("refused") or
            "unknown" in (terminal.get("execution"), terminal.get("setup_execution")) or
            (terminal.get("trigger_evidence") or {}).get("execution_unknown")):
        raise probe.BenchError("limit trial refused or execution unknown; no further trial")
    if trial.get("continued_motion"):
        raise probe.BenchError("motion continued after the stimulus; prepared stop sent; case ended")
    if trial.get("stimulus") is False:
        end = trial.get("before_reconcile") or {}
        if (not terminal.get("ok") or terminal.get("completion") != "observed" or
                not trial.get("operation_id") or terminal.get("operation_id") != trial["operation_id"] or
                terminal.get("address") != trial.get("address") or
                terminal.get("execution") != "acknowledged" or terminal.get("uncertain") or
                not limit_samples(trial, trial["address"]) or
                not stationary(end, trial["address"], end.get("position")) or end["inputs"] or
                trial.get("start_position") is None or end["position"] - trial["start_position"] != trial["steps"]):
            raise probe.BenchError("unconfirmed recovery move after release")
        return
    verify = (group_verdict if "per_member" in trial else stationary_verdict if "per_drive" in trial
              else move_verdict if "analysis" in trial or "steps" in trial else None)
    if verify:
        verdict, reason = verify([trial])
        if verdict != "PASS":
            raise probe.BenchError(reason)


def needs_l1(address, cases, over_limit):
    return address == OWNER and any(
        (CASES[c]["over_limit"] if over_limit is None else over_limit) == 1
        for c in cases if CASES[c]["kind"] not in ("soft", "stationary", "group"))


def run_cases(live, args, cases):
    if live.address != OWNER and (not args.polls_only or set(cases) - set(OTHER_DRIVE_CASES)):
        raise probe.BenchError("drive %d runs %s with polls only" % (live.address, ", ".join(OTHER_DRIVE_CASES)))
    if "L9" in cases:
        raise probe.BenchError("L9 is plan-only")
    if needs_l1(live.address, cases, args.over_limit) and (cases != ["S4"] or not live.prior_l1):
        raise probe.BenchError("mode 1 requires a separate qualifying drive 4 L1 run")
    if live.address == OWNER and "L1" in cases and (cases != ["L1"] or not live.snapshots.get("position_relation")):
        raise probe.BenchError("drive 4 L1 requires independent evidence before setup")
    detail = {"cases": {}, "polls_only": args.polls_only, "address": live.address}
    live.partial = detail["cases"]  # Kept by the runner when a case stops early.
    if not args.polls_only:
        stop.write_setting(live, OWNER, "io.y0", 2)
    # The interlock's session-level input agreement (io read against read
    # config) cannot run on a moving drive (axis_conflict, prompt 07 deviation 1).
    records.use_drive(live.console, live.address, timeout_s=live.timeout)
    live.record["input_agreement"] = records.check_input_agreement(live.console, timeout_s=live.timeout)
    if live.record["input_agreement"]["verdict"] != "PASS":
        raise probe.BenchError("input assignments or polarity disagree before limits trials")
    soft = [c for c in cases if CASES[c]["kind"] == "soft"]
    if soft:
        require_headroom(live)
        detail["soft"] = run_soft(live, soft)
    if "S4" in cases:
        over = args.over_limit if args.over_limit is not None else 0
        require_headroom(live)
        detail["soft_velocity"] = run_soft_velocity(live, over)
    for cid in cases:
        if CASES[cid]["kind"] in ("soft", "soft-velocity"):
            continue
        live.select(cid)
        case = live.case
        over = args.over_limit if args.over_limit is not None else case["over_limit"]
        live.over_limit = set_over_limit(live, over) if case["kind"] not in ("group", "stationary") else over
        if live.over_limit != over:
            raise probe.BenchError("0x0017 read back %s, expected %s" % (live.over_limit, over))
        live.view()
        runs = args.repetitions or case["runs"]
        out = {"over_limit": live.over_limit, "trials": []}
        if case["kind"] == "recovery":
            out["runs"] = runs
        detail["cases"][cid] = out
        try:
            for index in range(runs):
                for limit, amount in case["trials"]:
                    require_headroom(live)
                    if case["kind"] == "move":
                        trial = move_trial(live, limit, amount, case["hold_ms"], case["delay_s"])
                    elif case["kind"] == "recovery":
                        recovery_trial(live, limit, amount, case["hold_ms"], case["delay_s"], out["trials"], index + 1)
                        continue
                    elif case["kind"] == "velocity":
                        trial = velocity_trial(live, limit, amount, case["hold_ms"])
                    elif case["kind"] == "held":
                        trial = held_trial(live, limit, case["hold_ms"])
                    else:
                        trial = stationary_trial(live, limit, case["hold_ms"])
                    out["trials"].append(dict(trial, index=index + 1))
                    check_trial(trial)
        except probe.BenchError as error:
            out["error"] = str(error)
            raise
        out["summary"] = summarize(out["trials"])
    return detail


# --------------------------------------------------------------------------
# Analysis and verdicts (pure)

def summarize(trials: list) -> dict:
    rows = []
    for t in trials:
        a = t.get("analysis") or {}
        w = a.get("witnesses") or {}
        rows.append({"index": t.get("index"), "limit": t.get("limit"), "toward": t.get("toward"),
                     "steps": t.get("steps"), "rpm": t.get("rpm"), "class": a.get("class"),
                     "travel": w.get("travel"), "y0_edge_ms": None if w.get("y0_edge_us") is None else w["y0_edge_us"] / 1000.0,
                     "stop_bracket_ms": None if not w.get("stop_bracket_us") else [v / 1000.0 for v in w["stop_bracket_us"]],
                     "phases": t.get("phases"), "terminal": t.get("terminal_summary"),
                     "recovery": (t.get("recovery") or {}).get("needed") if isinstance(t.get("recovery"), dict) and
                     "needed" in t.get("recovery", {}) else None})
    return {"trials": len(trials), "rows": rows}


def stationary(s, address, position):
    return bool(s and s.get("address") == address and position is not None and s.get("position") == position
                and s.get("speed") == 0 and s.get("alarm") == 0 and not s.get("running")
                and not s["motion"] & (RUNNING | ALARM | RELEASED | POSITIVE_FLAG | NEGATIVE_FLAG))


def limit_samples(trial, address, fixed_position=None):
    """Follow a single input through release. L6 return moves have no pulse."""
    pulse_sent = trial.get("stimulus") is not False
    bit = LIMITS[trial["limit"]]["bit"] if pulse_sent else 0
    active = cleared = moving = stopped = False
    for s in trial["samples"]:
        if s["address"] != address:
            if "per_drive" in trial:
                continue
            return False
        if (s["alarm"] or s["motion"] & (ALARM | RELEASED | POSITIVE_FLAG | NEGATIVE_FLAG)
                or s["inputs"] not in (0, bit) or stop.position(s) is None):
            return False
        begin, end = s["windows"]["motion"]
        if pulse_sent:
            if end <= trial["on_us"]:
                if s["inputs"]:
                    return False
                continue
            if s["inputs"]:
                if cleared:
                    return False
                active |= begin >= trial["on_us"] and end <= trial["off_us"]
            elif active:
                if end < trial["off_us"]:
                    return False
                cleared |= begin >= trial["off_us"]
        if fixed_position is not None:
            if stop.moving(s) or stop.position(s) != fixed_position:
                return False
        elif stop.moving(s):
            if stopped:
                return False
            moving |= stop.running(s)
        elif pulse_sent or moving:
            stopped = True
    return active and cleared if pulse_sent else moving and stopped


def physical_stop_problem(trial):
    """Distinguish a reported limit stop from a fault, a restart or an unrelated endpoint."""
    t = trial.get("terminal") or {}
    address = trial.get("address")
    if (not address or t.get("address") != address or not trial.get("operation_id") or
            t.get("operation_id") != trial["operation_id"] or
            t.get("execution") != "acknowledged" or t.get("setup_execution") != "acknowledged" or
            (t.get("trigger_evidence") or {}).get("execution_unknown") or
            t.get("raw_alarm") != 0 or type(t.get("raw_motion")) is not int or
            t["raw_motion"] & (ALARM | RELEASED | POSITIVE_FLAG | NEGATIVE_FLAG) or
            (t.get("limit_inputs") or {}).get("observed") is not True):
        return "missing or contradictory limit terminal"
    velocity = trial.get("rpm") is not None
    if t.get("ok") is False:
        if (t.get("outcome") != "reply_error" or t.get("detail") != (28 if velocity else 26) or
                (velocity and t.get("stop_completion") != "observed")):
            return "terminal did not identify a limit input stop"
    elif (t.get("ok") is not True or t.get("completion") != "observed" or
          t.get("outcome") != "observed" or t.get("detail") != 0):
        return "unconfirmed endpoint"
    phases = trial.get("phases") or {}
    held, released = phases.get("held_last") or {}, phases.get("released_last") or {}
    if held.get("inputs") != trial.get("input_bit") or released.get("inputs") != 0:
        return "missing held input or release"
    before = trial.get("before_reconcile")
    position = released.get("position")
    if (not stationary(released, address, position) or not stationary(before, address, position) or
            before["inputs"] != 0):
        return "no stable released position before the independent stop"
    if not limit_samples(trial, address):
        return "unexpected input, drive state or renewed motion"
    return None


def move_verdict(trials: list) -> tuple[str, str | None]:
    """Toward trials input-stopped (stopped short after the assertion, not
    complete, no further start); away trials recorded (either class)."""
    if not trials:
        return "NOT RUN", "no trial"
    if any(t.get("continued_motion") for t in trials):
        return "FAIL", "motion continued after the stimulus; prepared stop sent"
    if any(t.get("refused") for t in trials):
        return "FAIL", "a trial was refused before transmission"
    if any(t.get("interlock_refused") for t in trials):
        return "indeterminate", "an interlock refused the stimulus"
    for trial in trials:
        analysis = trial.get("analysis") or {}
        w = analysis.get("witnesses") or {}
        if w.get("further_start") or w.get("faults") or w.get("released_seen"):
            return "FAIL", "restart, alarm or release after limit"
        problem = physical_stop_problem(trial)
        if problem:
            return "FAIL", problem
        if not w.get("input_seen") or not w.get("motion_before") or w.get("standstill_us") is None:
            return "indeterminate", "missing input, motion or stopped sample"
        if w.get("travel") is None or w["travel"] * (trial.get("rpm") or trial["steps"]) <= 0:
            return "FAIL", "missing travel or wrong direction"
        if analysis.get("class") == "input-stopped":
            continue
        if (trial.get("toward") or not w.get("reported_complete") or w.get("travel") is None or
                abs(w["travel"] - trial["steps"]) > 2):
            return "indeterminate", "neither input stop nor observed away endpoint"
    return "PASS", None


def group_verdict(trials: list) -> tuple[str, str | None]:
    if not trials:
        return "NOT RUN", "no trial"
    for t in trials:
        if t.get("refused") or t.get("interlock_refused"):
            return "indeterminate", "trial %s: refused or no stimulus" % t.get("index")
        if t.get("continued_motion"):
            return "FAIL", "members %s kept moving" % t["continued_motion"]
        if set(map(int, t.get("per_member") or {})) != set(records.FIXTURE["input_drives"]):
            return "indeterminate", "missing group participant"
        for address, member in t["per_member"].items():
            w = member["witnesses"]
            if member["class"] != "input-stopped" or w["further_start"] or not w["input_seen"] or w["standstill_us"] is None:
                return "indeterminate", "member %s: %s" % (address, ", ".join(member["missing"]) or member["class"])
    return "PASS", None


def stationary_verdict(trials: list) -> tuple[str, str | None]:
    if not trials:
        return "NOT RUN", "no trial"
    for t in trials:
        if t.get("interlock_refused"):
            return "indeterminate", "interlock refused %s" % t["limit"]
        if set(map(int, t["per_drive"])) != set(records.FIXTURE["input_drives"]):
            return "indeterminate", "missing stationary participant"
        for address, row in t["per_drive"].items():
            before = t["before"][address]
            if (row["moved"] or not before or before["position"] is None or
                    not limit_samples(t, int(address), before["position"])):
                return "FAIL", "drive %s changed position, flags or input unexpectedly" % address
            if not row["input_seen"]:
                return "indeterminate", "drive %s did not report the %s input" % (address, t["limit"])
    return "PASS", None


def case_levels(case, polls_only):
    return [level for level in case["levels"] if not (polls_only and level == "controller-timestamped")]


def y0_observed(trial):
    """Pair serial RUNNING with inverted aux1 on the wired drive."""
    if trial.get("address") != OWNER or trial.get("y0") != 2 or not trial.get("start_us"):
        return False
    on = trial["on_us"]
    samples = trial["samples"]
    end = samples[-1]["windows"]["motion"][1]
    edges = [e for e in trial.get("edges", []) if trial["start_us"] <= e["at_us"] <= end]
    if (len(edges) != 2 or edges[0]["active"] is not False or edges[1]["active"] is not True
            or not edges[0]["at_us"] < on <= edges[1]["at_us"]):
        return False
    before = [s for s in samples if s["windows"]["motion"][1] <= on]
    if not before or any(type(s.get("outputs")) is not int for s in samples):
        return False
    return bool(before[-1]["outputs"] & 1 and not samples[-1]["outputs"] & 1)


def l1_interlock(interlock, operation_id):
    """Recheck the D14 decision for this X1 pulse and all three addresses."""
    named_member = dict(address=OWNER, operation_id=operation_id, output="relay2", terminal="x1",
                        function=2, polarity=0, effect="limit")
    peers = records.FIXTURE["input_drives"]
    if (interlock["decision"] != "admit" or interlock["output"] != "relay2" or interlock["terminal"] != "x1"
            or interlock["declaration_agreement"] != "PASS" or interlock["input_agreement"] != "PASS"
            or interlock["ordering"]["problems"] or interlock.get("off_after_age")
            or any(interlock["named"][k] != v for k, v in named_member.items())
            or sorted((p["address"], p["decision"]) for p in interlock["participants"]) !=
            [(a, "admit") for a in peers]):
        return False
    for address in peers:
        ages = interlock["age_at_on_ms"][str(address)]
        if not 0 <= ages["read-state"] <= records.MAX_AGE_MS:
            return False
        if address == OWNER:
            if not 0 <= ages["io (pre-start)"] <= records.NAMED_IO_MAX_AGE_MS:
                return False
        elif not 0 <= ages["io"] <= records.MAX_AGE_MS:
            return False
    return True


def qualifying_l1(detail, relation, original, ending):
    """Regrade three distinct trials from samples. A pilot verdict covers only its own trial."""
    out = detail["cases"]["L1"]
    trials = out["trials"]
    pins = detail["snapshots"]
    proof = pins["position_relation"]
    receipt = proof["receipt"]
    if (detail["cases_requested"] != ["L1"] or detail["address"] != OWNER or detail["polls_only"] is not False
            or detail.get("error") or out.get("error") or out["over_limit"] != 0 or detail["lost_edge_windows"] != []
            or len(trials) != 3 or len(proof["checks"]) != 3 or len(detail["interlock"]) != 3
            or proof["evidence"] != relation or receipt["ok"] is not True or receipt["bus_traffic"] is not False
            or any(receipt[k] != relation[k] for k in ("address", "raw_word", "minimum_rpm"))
            or type(receipt["maximum_age_us"]) is not int or receipt["maximum_age_us"] < 0
            or receipt["qualified_us"] < proof["checks"][0]["now_us"]):
        return False
    binding = ("address", "binding_generation", "serial_generation")
    for name in ("action_profile", "action_readback"):
        profile = pins[name]
        facts = readiness._binding(OWNER, profile)
        if (any(facts[k] != receipt[k] for k in binding) or profile["original"] != original
                or profile["current"] != original):
            return False
    previous_end = previous_id = 0
    previous_position = None
    for index, (t, check, interlock) in enumerate(zip(trials, proof["checks"], detail["interlock"]), 1):
        terminal = t["terminal"]
        trigger = terminal["trigger_evidence"]
        on, off, start = t["on_us"], t["off_us"], t["start_us"]
        relay = interlock["on"]["outputs"]["relay2"]
        end = t["samples"][-1]["windows"]["motion"][1]
        stopped = t["reconcile"][str(OWNER)]
        if (t["index"] != index or t["address"] != OWNER or t["over_limit"] != 0
                or t["limit"] != "positive" or t["function"] != 2 or t["input_bit"] != 2
                or t["steps"] != MOVE_STEPS or t["toward"] is not True or t["stimulus"] is not True
                or t["hold_ms"] != 3000 or not previous_end < start < on < off < end or off - on < 3000000
                or previous_position is not None and t["start_position"] != previous_position
                or not previous_id < t["operation_id"] or terminal["generation"] != receipt["binding_generation"]
                or terminal["host_serial"]["known"] is not True
                or terminal["host_serial"]["generation"] != receipt["serial_generation"]
                or terminal["command"] != "move-relative" or terminal["native_rpm"] != 60
                or any(check[k] != receipt[k] for k in (*binding, "configuration_generation"))
                or check["current"][0] != original[0] or not previous_end < check["now_us"] <= start
                or receipt["qualified_us"] > start or trigger["latest_us"] != start
                or receipt["maximum_age_us"] and start - receipt["qualified_us"] >= receipt["maximum_age_us"]
                or trigger["execution_unknown"] is not False or trigger["response_confirmed"] is not True
                or not l1_interlock(interlock, t["operation_id"]) or relay["on_us"] != on
                or relay["active"] is not True or relay["hold_ms"] != 3000
                or stopped["stop"] != "observed" or stopped["stopped"] is not True
                or t["recovery"]["final"]["inputs"] != 0
                or not stationary(t["recovery"]["final"], OWNER, t["before_reconcile"]["position"])):
            return False
        replay = dict(t, edges=detail["edges"], phases=phase_flags(t["samples"], on, off))
        replay["analysis"] = stop.classify(replay)
        if move_verdict([replay])[0] != "PASS" or not y0_observed(t) or not y0_observed(replay):
            return False
        previous_end, previous_id, previous_position = end, t["operation_id"], t["recovery"]["final"]["position"]
    for address in records.FIXTURE["input_drives"]:
        stop_reply = pins["cleanup_stops"][str(address)]
        settled = pins["after_restore"][str(address)]
        final = ending[str(address)]["state"]
        expected = (address, receipt["binding_generation"], receipt["serial_generation"])
        try:
            records.read_binding(stop_reply, address, expected)
        except probe.BenchError:
            return False
        if (not probe.stop_observed(stop_reply) or settled["binding"] != list(expected)
                or not previous_id < stop_reply["operation_id"] < settled["operation_id"] < final["operation_id"]
                or settled["position_words"] != final["position_words"]
                or final["raw_inputs"] != 0 or final["released"] is not False):
            return False
    return stop.position(ending[str(OWNER)]["state"]) == previous_position


def prior_l1(args, baseline):
    """Read the separate, completed mode 0 run before planning or setting up S4 mode 1."""
    folder = args.l1_run
    if args.cases != ["S4"] or not folder:
        raise probe.BenchError("mode 1 requires S4 alone and a prior drive 4 L1 mode 0 run")
    try:
        if records.check_exit(records.check_run(folder)):
            raise probe.BenchError("mode 1 requires L1 integrity, both verdicts and verified cleanup")
        scenario, result, summary, detail = (records._load_json(folder / name) for name in
                                             ("scenario.json", "result.json", "summary.json", "limits.json"))
        digest = records.sha256_file(args.firmware)
        case, = scenario["cases"]
        bounds = scenario["bounds"]
        fields = result["restoration"]["fields"]
        ending = records._load_json(folder / "ending_reads.json")["drives"]
        expected = {"io.y0", *PROFILE_KEYS}
        reads = baseline["drives"][str(OWNER)]["reads"]
        original = reads["motion-profile"]["raw"]
        relation = scenario["facts"][str(OWNER)]["position_relation"]
        if (scenario["prompt"] != "11" or scenario["run"] != folder.name or scenario["image"]["sha256"].upper() != digest
                or summary["scenario"] != "limits" or summary["inputs"]["run"] != folder.name
                or summary["ok"] is not True or summary["workload_verified"] is not True
                or summary["firmware_artifact"]["sha256"].upper() != digest or summary["evidence"]["exhausted"] is not False
                or case["id"] != "L1" or case["required"] is not True or case["required_levels"] != CASES["L1"]["levels"]
                or "limits.json" not in result["cases"][0]["evidence"] or result["deviations"] or scenario["left_changed"]
                or scenario["restoration_plan"]["admissible"] is not True or scenario["restoration_plan"]["refused"]
                or bounds["cases"] != ["L1"] or bounds["address"] != OWNER or bounds["over_limit"] != 0
                or bounds["repetitions"] not in (None, 3)
                or bounds["speed_rpm"] != 60 or bounds["subdivision"] != 1000
                or scenario["drives"] != [dict(address=a, required_enabled=True) for a in records.FIXTURE["input_drives"]]
                or any(ending[str(a)]["io"] != baseline["drives"][str(a)]["reads"]["io"]["raw"]
                       for a in records.FIXTURE["input_drives"])
                or any(len(rows) != len(expected) or {r["key"] for r in rows} != expected
                       or any(r["drive"] != OWNER for r in rows) for rows in (fields, scenario["write_list"]))
                or any(f["restored"] is not True or f["uncertain"] is not False or
                       f["ending"] != records.baseline_field(baseline, OWNER, f["key"])["value"] for f in fields)
                or not readiness.matches(relation, OWNER, original[0], reads["config"]["raw"], reads["io"]["raw"][1:5])
                or relation["minimum_rpm"] > 60 or not qualifying_l1(detail, relation, original, ending)):
            raise probe.BenchError("mode 1 requires three verified L1 mode 0 trials on this image and layout")
        return dict(run=folder.name, commit=scenario["commit"], image=digest,
                    limits_sha256=records.sha256_file(folder / "limits.json"),
                    result_sha256=records.sha256_file(folder / "result.json"))
    except (OSError, ValueError, TypeError, KeyError, IndexError, AttributeError) as error:
        raise probe.BenchError("mode 1 invalid L1 evidence: %s" % error) from error


def check_recovery(case, out):
    """Keep both L6 follow-up endpoints tied to the released stop on the same drive."""
    trials = out["trials"]
    expected = case["trials"]
    if len(trials) != len(expected) * out.get("runs", case["runs"]):
        raise probe.BenchError("missing recovery trial")
    for i, trial in enumerate(trials):
        limit, steps = expected[i % len(expected)]
        follow = trial.get("follow") or []
        if trial["limit"] != limit or trial["steps"] != steps or len(follow) != 2:
            raise probe.BenchError("missing recovery direction or move")
        previous = trial
        toward = 1000 if steps > 0 else -1000
        for move, label, delta in zip(follow, ("toward", "away"), (toward, -toward)):
            if (move.get("label") != label or move.get("stimulus") is not False or
                    move.get("limit") != limit or move.get("address") != trial["address"] or
                    move.get("steps") != delta or move.get("travel") != delta or
                    type(move.get("operation_id")) is not int or move["operation_id"] <= previous["operation_id"] or
                    move.get("start_position") != previous["before_reconcile"]["position"]):
                raise probe.BenchError("unmatched recovery move")
            check_trial(move)
            previous = move


def case_verdicts(run, cid, detail, error):
    case = CASES[cid]
    if case["kind"] in ("soft", "soft-velocity"):
        return soft_verdicts(run, cid, detail, error)
    out = (detail.get("cases") or {}).get(cid) or {}
    trials = out.get("trials", [])
    evidence = ["limits.json"]
    if case["kind"] == "held":
        bad = [(t["limit"], r.get("label"), r.get("reason"), r.get("tx_records")) for t in trials for r in t.get("refusals", [])
               if not held_refusal(r, t["limit"])]
        labels = ["move +500", "move -500", "velocity +60", "velocity -60"]
        held = ({t["limit"] for t in trials} == set(LIMITS) and
                all(t.get("still_held") and t.get("off_us") and
                    [r.get("label") for r in t.get("refusals", [])] == labels for t in trials))
        verdict = "FAIL" if error or bad else "NOT RUN" if not trials else "PASS" if held else "FAIL"
        for level in case["levels"]:
            run.verdict(cid, level, verdict, str(error) if error else "; ".join(map(str, bad)) or None, evidence)
        return
    if case["kind"] in ("move", "recovery", "velocity"):
        verdict, reason = move_verdict(trials)
        if case["kind"] == "recovery" and verdict == "PASS" and not error:
            try:
                check_recovery(case, out)
            except probe.BenchError as problem:
                verdict, reason = "indeterminate", str(problem)
    elif case["kind"] == "group":
        verdict, reason = group_verdict(trials)
    else:
        verdict, reason = stationary_verdict(trials)
    if error and verdict == "PASS":
        verdict, reason = "indeterminate", "stopped early: %s" % error
    if not trials and error:
        verdict, reason = "NOT RUN", "stopped early: %s" % error
    for level in case_levels(case, detail.get("polls_only")):
        if level == "controller-timestamped" and verdict == "PASS" and (
                detail.get("lost_edge_windows") != [] or not all(y0_observed(t) for t in trials)):
            run.verdict(cid, level, "indeterminate", "missing serial Y0, aux1 edge pair or complete window", evidence)
            continue
        run.verdict(cid, level, verdict, reason, evidence)


# --------------------------------------------------------------------------
# Soft limits (S1-S4, S6, S7) through the production enable route, on drive 4
# (S4 also on drives 1 and 2: ``live.address``)

SOFT_LIMIT = 500
HOME_FACTS = ("mechanics", "rates", "ramp", "zero-offset", "auxiliary", "inputs", "reference", "soft-limits")


def soft_state(live, address=None):
    reply = live.call("read-state", address=address or live.address)
    s = stop.sample(reply)
    if isinstance(live, Live) and (not s or s["address"] != (address or live.address) or stop.position(s) is None):
        raise probe.BenchError("missing soft-limit state")
    if s:
        live.samples.append(s)
    return flags(s)


def setting(live, key, value):
    """One ordinary DRIVE/home-auxiliary write with the run's CONFIGURE records; read back. Never retried."""
    entry = {"drive": live.address, "key": key, "index": None, "candidate": value}
    steps, refusal = records.plan_entry(live.baseline, entry, live.args.image_level, live.facts, restore=False)
    if refusal:
        raise probe.BenchError("no ordinary route for %s: %s" % (key, refusal["reason"]))
    step = dict(steps[0], target=value, candidate=value)
    command, kwargs, text = records.write_call({"key": key, "index": None}, value, live.address)
    step["write"] = {"command": command, "kwargs": kwargs, "text": text}
    binding = None
    if isinstance(live, Live):
        if live.source_ids or "action_profile" in live.snapshots:
            binding = check_sources(live, live.run.scenario["restoration_plan"])
        live.pending_setting = (key, value)
    outcome = records.apply_write(live.console, step, timeout_s=live.timeout, binding=binding)
    ending, _ = records.readback(live.console, step, timeout_s=live.timeout)
    live.run.field(entry, baseline=step["baseline"])
    reply = outcome["reply"]
    row = {"command": text, "written": outcome["written"], "uncertain": outcome["uncertain"], "readback": ending,
           "result": outcome["result"], "operation_id": reply.get("operation_id"), "reason": reply.get("reason")}
    live.events.append(row)
    if outcome["uncertain"] or not outcome["written"] or ending != value:
        live.run.field(entry, uncertain=outcome["uncertain"], reason="%s %s not confirmed; not replayed" % (key, value))
        raise probe.BenchError("%s %s: written %s, uncertain %s, readback %s" %
                               (key, value, outcome["written"], outcome["uncertain"], ending))
    if isinstance(live, Live):
        live.pending_setting = None
    return row


def axis_limits(live):
    """Host axis soft limits from `axis config` (host only, no traffic)."""
    reply = live.checked("axis", host_args=("config",))

    def find(item, key):
        if isinstance(item, dict):
            if key in item:
                return item[key]
            for v in item.values():
                found = find(v, key)
                if found is not None:
                    return found
        return None
    return {"known": find(reply, "soft_limits_known"), "limits": find(reply, "soft_limits"),
            "generation": find(reply, "configuration_generation")}


def homed_low(live):
    """A HOMED-low start makes method 35's completion observable (wired bench 06/10):
    release then enable, the 1 s settle, a fresh read."""
    s = soft_state(live)
    if not stationary(s, live.address, s.get("position") if s else None) or s["inputs"]:
        raise probe.BenchError("no stationary state before reference renewal")
    if s and s["homed"]:
        live.checked("motor-release", address=live.address)
        live.checked("enable", address=live.address)
        time.sleep(1.1)
        s = soft_state(live)
    if not s or s["homed"] or s["running"] or s["speed"] or s["alarm"] or s["motion"] & (ALARM | RELEASED | POSITIVE_FLAG | NEGATIVE_FLAG):
        raise probe.BenchError("no stationary HOMED-low baseline")
    return s


def home_35(live):
    """home 35 60 30 100 zero with the reference and soft-limits facts; the terminal."""
    baseline = homed_low(live)
    live.checked("read-config", address=live.address)
    live.checked("read-state", address=live.address)
    live.checked("home-read", address=live.address)
    live.checked("home-qualification-install", host_args=("35", "60", "30", "100", *HOME_FACTS))
    handle = live.console.begin("home", home_args=("35", "60", "30", "100", "zero"), address=live.address,
                                timeout_s=max(live.timeout, 40))
    terminal = live.console.wait(handle, release=True)
    row = {"command": "home 35 60 30 100 zero", "baseline": baseline, "admitted": handle.accepted,
           "terminal": {k: terminal.get(k) for k in ("ok", "state", "outcome", "status", "detail", "completion",
                                                     "uncertain", "result", "reason")}}
    if terminal.get("uncertain"):
        row["reconcile"] = live.call("stop", stop_policy="normal", address=live.address).get("outcome")
    row["state"] = soft_state(live)
    live.events.append(row)
    return row


def bind(live):
    """S1: home, both pairs read, the enable route, its readback, then the host limits."""
    out = {"axis_before": axis_limits(live)}
    out["home"] = home_35(live)
    home = out["home"]["terminal"]
    if not (home.get("ok") and home.get("completion") == "observed" and not home.get("uncertain")
            and at_reference(out["home"]["state"])):
        raise probe.BenchError("home 35 did not complete with HOMED")
    live.checked("read-config", address=live.address)
    driver = live.checked("driver", driver_args=("read",), address=live.address)["observation"]
    out["pairs"] = {k: driver.get(k) for k in ("positive_words", "negative_words", "limits_decoded",
                                                "positive_limit", "negative_limit")}
    if not at_reference(soft_state(live)):
        raise probe.BenchError("lost home reference before soft-limit enable")
    out["axis_after_home"] = axis_limits(live)
    expected = [-SOFT_LIMIT, SOFT_LIMIT]
    if (out["axis_before"]["known"] is not False or out["axis_after_home"]["known"] is not False or
            not driver.get("limits_decoded") or [driver.get("negative_limit"), driver.get("positive_limit")] != expected):
        raise probe.BenchError("soft-limit pairs or binding differ before enable")
    out["enable"] = setting(live, "drive.soft-limit", 1)
    live.checked("read-config", address=live.address)
    out["state"] = soft_state(live)
    out["axis_after_enable"] = axis_limits(live)
    axis = out["axis_after_enable"]
    if not axis["known"] or axis["limits"] != expected or not at_reference(out["state"]):
        raise probe.BenchError("soft limits or stationary reference not confirmed after enable")
    return out


def at_reference(s):
    return bool(s and s["homed"] and s["position"] == 0 and not s["speed"] and not s["alarm"]
                and s["inputs"] == 0 and (s["motion"] & ~IN_POSITION) == HOMED)


def check_idle_motion(live, state, address=None):
    """Stop the affected drive before any further trial or debug command."""
    if isinstance(live, Live) and state and stop.moving(state):
        stop.reconcile(live, [live.address if address is None else address])
        raise probe.BenchError("unexpected motion during stationary limit check")


def unbind(live, *, initial=None):
    """Disable after a stop: the flag exit first when a soft-limit flag is set (wired bench 10)."""
    out = {"exit": []}
    s = initial if initial is not None else soft_state(live)
    check_idle_motion(live, s)
    if isinstance(live, Live) and (not s or s["alarm"] or s["alarm_bit"] or s["running"] or s["speed"]
                                   or s["inputs"] or s["released"]
                                   or (initial is None and (s["positive_flag"] or s["negative_flag"]))):
        raise probe.BenchError("no stopped, alarm-free state for limit exit")
    if s and (s["positive_flag"] or s["negative_flag"] or s["released"] or s["alarm"]):
        for name in ("stop", "alarm-clear", "motor-release", "enable"):
            reply = live.checked(name, address=live.address, **({"stop_policy": "fast"} if name == "stop" else {}))
            if name == "enable":
                time.sleep(1.1)
            after = soft_state(live)
            out["exit"].append({"step": name, "outcome": reply.get("outcome"), "state": after})
            if initial is not None:
                check_idle_motion(live, after)
                # S4 retains the flag until release. Enable can change the reported position.
                expected = {"motor-release": RELEASED, "enable": 0}.get(name, initial["motion"] & ~IN_POSITION)
                if (not probe.action_observed(reply) or after["alarm"] or after["inputs"] or after["speed"]
                        or after["motion"] & ~IN_POSITION != expected
                        or (name in ("stop", "alarm-clear") and after["position"] != initial["position"])):
                    raise probe.BenchError("unexpected state after %s during soft-limit exit" % name)
    config = live.checked("read-config", address=live.address)["config"]["raw"]
    if config["soft_limit_enable"] != 0:
        out["disable"] = setting(live, "drive.soft-limit", 0)
    out["state"] = soft_state(live)
    out["axis"] = axis_limits(live)
    if isinstance(live, Live) and (out["axis"]["known"] is not False or
                                  not stationary(out["state"], live.address, out["state"]["position"]) or
                                  out["state"]["inputs"]):
        raise probe.BenchError("soft-limit exit not confirmed")
    return out


def soft_idle(state, *, homed=True):
    return bool(state and stationary(state, OWNER, state.get("position")) and state["inputs"] == 0
                and (not homed or state["motion"] & HOMED))


def absolute_move(live, target, *, refusal=None):
    """One absolute move; the terminal, the final position, or the refusal (no operation)."""
    motion_ready(live)
    pre = stop.pre_start(live, address=live.address)
    row = refusal if refusal is not None else {}
    row.update(target=target, before=flags(pre["state"]))
    check_idle_motion(live, row["before"])
    after_clear = row.get("expected_reason") == "soft_limit_state_unknown"
    if isinstance(live, Live) and (not soft_idle(row["before"], homed=not after_clear)
                                   or (after_clear and row["before"]["position"] != 0)):
        raise probe.BenchError("missing stationary baseline before absolute move")
    debug_before = live.checked("debug", host_args=())
    if refusal is not None and (debug_before.get("mode") != "decoded" or type(debug_before.get("observed")) is not int):
        raise probe.BenchError("no decoded traffic count before the refusal check")
    handle = live.console.begin("move-absolute", move_args=(str(target), "steps", "native", "60", "configured"),
                                address=live.address, timeout_s=max(live.timeout, 40))
    row["admitted"] = handle.accepted
    if not handle.accepted:
        refused = live.console.wait(handle)
        row["refused"] = {k: refused.get(k) for k in ("ok", "address", "result", "reason", "operation_id", "purpose")}
        debug_after = live.checked("debug", host_args=())
        row["debug_observed"] = [debug_before.get("observed"), debug_after.get("observed")]
        row["debug_modes"] = [debug_before.get("mode"), debug_after.get("mode")]
    else:
        if refusal is not None:
            stop_unexpected_start(live, handle, row)
        t = live.console.wait(handle, release=True)
        row["terminal"] = {k: t.get(k) for k in ("ok", "state", "outcome", "status", "detail", "completion",
                                                 "uncertain", "execution", "setup_execution")}
        if t.get("uncertain"):
            row["reconcile"] = stop.reconcile(live, [live.address])
    row["state"] = soft_state(live)
    live.events.append(row)
    check_idle_motion(live, row["state"])
    return row


def soft_velocity(live, rpm):
    pin_velocity(live)
    live.checked("velocity-qualification-install",
                 host_args=("rpm", "ramp", "inputs") + (("negative",) if rpm < 0 else ()))
    start = stop.pre_start(live, address=live.address)["state"]
    if not at_reference(flags(start)):
        raise probe.BenchError("velocity requires a fresh stationary reference")
    first = len(live.samples)
    handle = live.console.begin("velocity", velocity_args=(str(rpm), "rpm", "native", "1000", "configured", "normal"),
                                address=live.address, timeout_s=max(live.timeout, 10))
    row = {"rpm": rpm, "admitted": handle.accepted, "start": flags(start)}
    if not handle.accepted:
        row["refused"] = live.console.wait(handle)
        return row
    began = time.monotonic()
    while handle.terminal is None and time.monotonic() - began < 3.0:
        soft_state(live)
    t = live.console.wait(handle, release=True)
    row["terminal"] = {k: t.get(k) for k in ("ok", "state", "outcome", "status", "detail", "completion", "uncertain",
                                             "execution", "setup_execution", "raw_motion", "raw_alarm", "operation_id",
                                             "address", "native_rpm", "failure_evidence", "last_observation", "stop_observation",
                                             "needs_stop", "stop_completion", "stop_outcome", "limit_inputs")}
    row["samples"] = [flags(s) for s in live.samples[first:]]
    row["end"] = soft_state(live)
    # Compare the post-terminal read with the exit read before any exit action.
    # In-flight feedback can still change by one count at zero reported speed.
    if not stop.moving(row["end"]):
        row["exit_state"] = soft_state(live)
    if stop.moving(row.get("exit_state", row["end"])):
        row["continued_motion"] = True
        row["safety"] = stop.reconcile(live, [live.address])
    live.events.append({k: v for k, v in row.items() if k != "samples"})
    return row


def soft_snapshots(live):
    """First home and velocity reads of this binding (pinned in the firmware's snapshot ring)."""
    records.use_drive(live.console, live.address, timeout_s=live.timeout)
    binding = selected_binding(live)
    h = live.checked("home-read", address=live.address)
    hp = h["homing_parameters"]
    pin_window(live, "home", binding, h, [hp["raw_method"], hp["raw_search_speed"], hp["raw_return_speed"],
                                         hp["raw_ramp_time"], *hp["raw_offset_words"]], auxiliary=hp["raw_auxiliary"])
    if hp["raw_auxiliary"] != records.baseline_field(live.baseline, live.address, "homing.auxiliary")["value"]:
        raise probe.BenchError("home auxiliary differs from the baseline")
    pin_velocity(live, binding)


def soft_setup(live):
    """Auxiliary 7, then the pairs +500/-500 while 0x0018 reads 0 (D10 windows)."""
    out = {}
    if live.snapshots["home"]["auxiliary"] != 7:
        out["auxiliary"] = setting(live, "homing.auxiliary", 7)
    out["positive"] = setting(live, "drive.positive-limit", [0, SOFT_LIMIT])
    out["negative"] = setting(live, "drive.negative-limit", [0xFFFF, (0x10000 - SOFT_LIMIT) & 0xFFFF])
    return out


def soft_restore(live):
    """0x0018 0 first, then pairs [0, 0], auxiliary 0; homing, velocity and profile
    words are left to the run's restoration plan (snapshot and stage routes)."""
    out = {"unbind": unbind(live)}
    for key in ("drive.positive-limit", "drive.negative-limit"):
        out[key] = setting(live, key, [0, 0])
    live.checked("read-config", address=live.address)
    if live.checked("home-read", address=live.address)["homing_parameters"]["raw_auxiliary"] != 0:
        out["auxiliary"] = setting(live, "homing.auxiliary", 0)
    return out


def soft_move_complete(move):
    t, s = move.get("terminal") or {}, move.get("state") or {}
    return (move.get("admitted") and probe.action_observed(t) and t.get("completion") == "observed"
            and t.get("setup_execution") == "acknowledged" and t.get("uncertain") is False
            and soft_idle(s) and near(move))


def soft_refused(move, reason):
    r = move.get("refused") or {}
    counts = move.get("debug_observed") or []
    before, after = move.get("before"), move.get("state")
    bound = reason == "soft_limit_endpoint"
    return (move.get("admitted") is False and r.get("ok") is False and r.get("result") == "unavailable"
            and soft_idle(before, homed=bound) and soft_idle(after, homed=bound)
            and before["position"] == after["position"] and (bound or before["position"] == 0)
            and r.get("reason") == reason and r.get("purpose") == "motion" and r.get("operation_id") == 0
            and move.get("debug_modes") == ["decoded", "decoded"] and len(counts) == 2
            and type(counts[0]) is int and counts[0] == counts[1])


def check_soft_refusal(live, target, reason, row):
    row["expected_reason"] = reason
    previous = live.checked("debug", host_args=())["mode"]
    live.checked("debug", host_args=("decoded",))
    try:
        absolute_move(live, target, refusal=row)
        if not soft_refused(row, reason):
            raise probe.BenchError("missing before-TX refusal: %s" % reason)
    finally:
        if live.console.synchronized:
            live.checked("debug", host_args=(previous,))


def run_soft(live, cases):
    """S1, S2, S3, S6, S7 in one flow (S4: run_soft_velocity)."""
    out = live.partial_soft = {"cases": {}}
    out["setup"] = soft_setup(live)
    s1 = out["cases"]["S1"] = bind(live)
    if "S2" in cases:
        moves = out["cases"]["S2"] = []
        for target in (400, -400):
            moves.append(absolute_move(live, target))
            if not soft_move_complete(moves[-1]):
                raise probe.BenchError("unconfirmed bound move to %d" % target)
    if "S3" in cases:
        out["cases"]["S3"] = {}
        check_soft_refusal(live, 700, "soft_limit_endpoint", out["cases"]["S3"])
    if "S6" in cases:
        s6 = out["cases"]["S6"] = {}
        live.checked("read-config", address=live.address)
        s6["before"] = soft_state(live)
        check_idle_motion(live, s6["before"])
        if not soft_idle(s6["before"]):
            raise probe.BenchError("missing stationary homed state before position clear")
        live.checked("position-clear-qualification-install", host_args=("clear-semantics",))
        clear = live.call("position-clear", address=live.address)
        s6["clear"] = {k: clear.get(k) for k in ("ok", "outcome", "execution")}
        if not probe.action_observed(clear):
            raise probe.BenchError("unconfirmed position clear")
        s6["state"] = soft_state(live)
        check_idle_motion(live, s6["state"])
        if not stationary(s6["state"], live.address, 0) or s6["state"]["inputs"]:
            raise probe.BenchError("missing stationary zero after position clear")
        s6["move"] = {}
        check_soft_refusal(live, 100, "soft_limit_state_unknown", s6["move"])
        s6["recover"] = {"unbind": unbind(live), "bind": bind(live)}
    readiness.before_disable(live)
    if "S7" in cases:
        s7 = out["cases"]["S7"] = {"unbind": unbind(live)}
        s7["move"] = absolute_move(live, 700)
        if not soft_move_complete(s7["move"]):
            raise probe.BenchError("unconfirmed move after disable")
    out["s1_ok"] = bool(s1)
    out["restore"] = soft_restore(live)
    return out


def run_soft_velocity(live, over_limit):
    """S4 at one 0x0017 value: bind, +60 rpm 1000 ms, exit and disable; bind, -60 rpm, exit and disable."""
    if live.address == OWNER and over_limit and not live.prior_l1:
        raise probe.BenchError("S4 mode 1 requires a separate qualifying drive 4 L1 run")
    out = live.partial_velocity = {"over_limit": over_limit, "runs": []}
    out["setup"] = soft_setup(live)
    if over_limit != live.checked("read-config", address=live.address)["config"]["raw"]["over_limit_stop"]:
        out["over_limit_write"] = setting(live, "drive.over-limit", over_limit)
    for rpm in (60, -60):
        run = {"bind": bind(live)}
        out["runs"].append(run)
        run["velocity"] = soft_velocity(live, rpm)
        if not limit_stop(run["velocity"], rpm):
            raise probe.BenchError("soft-limit stop not confirmed at %d rpm" % rpm)
        run["unbind"] = unbind(live, initial=run["velocity"]["exit_state"])
    if over_limit:
        out["over_limit_restore"] = setting(live, "drive.over-limit", 0)
    out["restore"] = soft_restore(live)
    return out


def soft_stop_reports(terminal, address, flag):
    """The first overtravel can precede standstill. Check each retained FC03 reply."""
    for key in ("failure_evidence", "last_observation", "stop_observation"):
        size = 4 if key == "stop_observation" else 6
        try:
            raw = bytes.fromhex((terminal.get(key) or {}).get("raw_hex", ""))
        except (TypeError, ValueError):
            return False
        if (len(raw) != size + 5 or raw[:3] != bytes((address, 3, size)) or probe.wire_crc(raw)
                or any(raw[3:5]) or any(raw[7:-2])):
            return False
        allowed = IN_POSITION | (RUNNING if key == "failure_evidence" else 0)
        if (int.from_bytes(raw[5:7], "big") & ~allowed) != (HOMED | flag):
            return False
    return True


def limit_stop(v, rpm):
    """Require the matching flag and a stopped drive, independent of the stop reply."""
    t, end = v.get("terminal") or {}, v.get("end") or {}
    flag = POSITIVE_FLAG if rpm > 0 else NEGATIVE_FLAG
    start = v.get("start")
    if not at_reference(start) or end.get("address") != start["address"]:
        return False
    exit_state = v.get("exit_state") or {}
    if (not end or exit_state.get("address") != start["address"] or
            exit_state.get("position") != end.get("position") or
            (exit_state.get("motion", 0) & ~IN_POSITION) != (HOMED | flag) or
            exit_state.get("speed") != 0 or exit_state.get("alarm") != 0 or exit_state.get("inputs") != 0):
        return False
    seen_running = stopped = flagged = False
    samples = v.get("samples") or []
    for sample in samples:
        if (not sample or sample["address"] != start["address"] or sample["alarm"] or sample["inputs"] or
                not sample["motion"] & HOMED or sample["motion"] & ~(IN_POSITION | HOMED | RUNNING | flag) or
                sample.get("position") is None or sample["position"] * rpm < 0 or
                (sample["speed"] and bool(sample["speed"] & 0x8000) != (rpm < 0))):
            return False
        if (stopped and stop.moving(sample)) or (flagged and not sample["motion"] & flag):
            return False
        flagged |= bool(sample["motion"] & flag)
        seen_running |= stop.running(sample)
        stopped |= seen_running and not stop.moving(sample)
    return (v.get("rpm") == rpm and v.get("admitted") and not v.get("continued_motion") and
            seen_running and t.get("status") == "ILLEGAL_VALUE" and t.get("native_rpm") == rpm and
            t.get("address") == start["address"] and soft_stop_reports(t, start["address"], flag) and
            t.get("execution") == t.get("setup_execution") == "acknowledged" and
            t.get("raw_alarm") == 0 and t.get("raw_motion") in (HOMED | flag, HOMED | flag | IN_POSITION) and
            t.get("outcome") == "reply_error" and (t.get("limit_inputs") or {}).get("observed") is False and
            t.get("ok") is False and t.get("detail") == 29 and t.get("needs_stop") is False and
            t.get("stop_outcome") == t.get("stop_completion") == "observed" and
            (end.get("motion", 0) & ~IN_POSITION) == (HOMED | flag) and end.get("homed") and
            end.get("positive_flag") is (rpm > 0) and end.get("negative_flag") is (rpm < 0) and
            end.get("running") is False and end.get("speed") == 0 and end.get("alarm") == 0 and
            end.get("alarm_bit") is False and end.get("released") is False and
            end.get("inputs") == 0 and end.get("position") is not None and
            SOFT_LIMIT <= end["position"] * (1 if rpm > 0 else -1) < 1000)


def near(move, tolerance=2):
    """Final position within a few increments of the target (moves report 99 for 100, Position.cpp)."""
    position = (move.get("state") or {}).get("position")
    return position is not None and abs(position - move["target"]) <= tolerance


def soft_verdicts(run, cid, detail, error):
    """Verdicts of the soft-limit cases from the recorded flow."""
    soft = detail.get("soft") or {}
    cases = soft.get("cases") or {}
    levels = CASES[cid]["levels"]
    evidence = ["limits.json"]

    def give(verdict, reason=None):
        for level in levels:
            run.verdict(cid, level, verdict, reason, evidence)
    if cid == "S4":
        runs = (detail.get("soft_velocity") or {}).get("runs") or []
        if len(runs) < 2:
            return give("NOT RUN" if not runs else "indeterminate", "stopped early: %s" % error if error else "incomplete")
        problems = []
        for r, rpm in zip(runs, (60, -60)):
            if not limit_stop(r.get("velocity") or {}, rpm):
                problems.append("missing or contradictory stop evidence at %d rpm" % rpm)
        if error or len(runs) != 2:
            problems.append(str(error or "unexpected trial count"))
        return give("PASS" if not problems else "FAIL", "; ".join(problems) or None)
    c = cases.get(cid)
    if c is None:
        return give("NOT RUN", "stopped early: %s" % error if error else "case not in this run")
    if cid in ("S1",):
        before, after = c["axis_before"], c["axis_after_enable"]
        ok = (not before.get("known") and not c["axis_after_home"].get("known") and after.get("known") and
              after.get("limits") == [-SOFT_LIMIT, SOFT_LIMIT] and c["enable"]["readback"] == 1 and
              c["state"] and not c["state"]["positive_flag"] and not c["state"]["negative_flag"])
        return give("PASS" if ok else "FAIL", None if ok else "binding or readback not as required")
    if cid == "S2":
        ok = [m.get("target") for m in c] == [400, -400] and all(soft_move_complete(m) for m in c)
        return give("PASS" if ok else "FAIL", None if ok else "a move inside the limits did not complete")
    if cid == "S3":
        r = c.get("refused") or {}
        ok = soft_refused(c, "soft_limit_endpoint")
        return give("PASS" if ok else "FAIL", None if ok else "not refused before TX by the soft-limit endpoint: %s" % r)
    if cid == "S6":
        rebound = (c.get("recover") or {}).get("bind") or {}
        ok = (probe.action_observed(c.get("clear") or {}) and soft_refused(c.get("move") or {}, "soft_limit_state_unknown")
              and (rebound.get("axis_after_enable") or {}).get("known"))
        return give("PASS" if ok else "FAIL", None if ok else "position clear did not make the state unknown or recovery failed")
    if cid == "S7":
        m = c.get("move") or {}
        ok = soft_move_complete(m) and (c["unbind"].get("axis") or {}).get("known") is False
        return give("PASS" if ok else "FAIL", None if ok else "the move beyond +500 did not complete after the disable")
