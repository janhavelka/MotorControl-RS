"""Wired bench 13: PT segment execution with PIN selection (function 12).

The named layout on an armed drive is X0 = 12 PT trigger (``mosfet1``), X1 =
14 PIN0 (``relay2``), X2 = 15 PIN1 (``relay1``), X3 = 16 PIN2 (``mosfet2``);
the relays are swapped against the plan (D2). Record = PIN2*4 + PIN1*2 + PIN0
+ 1 (function manual p22-23), so records 1-8 are selectable.

The ``pt2-deadman`` layout (wired bench 21) keeps X0 = 12, X1 = 14 and X2 =
15 (records 1-4) and makes X3 a dead-man: function 5 with input polarity 1,
held inactive by ``mosfet2`` on a renewed hold, set up and restored through
``bench_velocity``'s dead-man route (prompt 14). When renewals stop, the drive
stops itself (``STOP_INPUT``). B1 lets it lapse; the signed witnesses W0b
(record 1 = -200) and W0c (-70000) hold it for the whole run, under the signed
path guard.

Every trial: the selection-consequence check over all sixteen stored records
(no trigger while any endpoint the drive could start lies outside the travel
bound), the PIN outputs through ``bench_records.bench_on`` (D14 interlock with
named selection members), at least ``SETTLE_S`` after the last PIN change, a
``read state`` that shows the PIN levels, the fresh reads and FINITE_MOVE
records the arm needs, ``arm segment``, the firmware's own trigger, and an
observation loop that sends the prepared ``stop fast`` (``group stop fast`` for
a group) when the position leaves the expected path band, when the evidence
budget runs low, or when the loop raises. The PINs are held until every armed
drive stops; a stop request drops every bench output in the firmware.

Pure analysis functions are unit-tested (``test/bench_pt_test.py``).
"""
import time

import bench_input_starts as starts
import bench_probe as probe
import bench_records as records
import bench_stop_inputs as stops
import bench_switch
import bench_velocity as velocity

DRIVES = list(records.FIXTURE["input_drives"])
TRIGGER_OUTPUT, TRIGGER_TERMINAL = "mosfet1", "x0"
PIN_OUTPUTS = ("relay2", "relay1", "mosfet2")       # PIN0, PIN1, PIN2 (FIXTURE outputs, D2).
PIN_TERMINALS = ("x1", "x2", "x3")
LAYOUTS = {"pin3": {"x0": 12, "x1": 14, "x2": 15, "x3": 16}, "pt2-deadman": {"x0": 12, "x1": 14, "x2": 15, "x3": 5}}
LAYOUT = LAYOUTS["pin3"]
SELECTORS = {"pin3": 3, "pt2-deadman": 2}
POLARITY = {"pin3": 0, "pt2-deadman": 8}   # Input polarity word: X3 inverted for the dead-man.
DEADMAN_OUTPUT = velocity.DEADMAN_OUTPUT
# B1 (wired bench 21): record 1 = +4000 at 60 rpm (about 4 s); the dead-man lapses 0.5 s after the trigger decision.
B1_TARGET, B1_RPM, B1_LAPSE_S = 4000, 60, 0.5
SELECTION = {"outputs": list(PIN_OUTPUTS), "trigger": TRIGGER_OUTPUT}
# Settle after the last PIN change: relay operate about 3 ms plus bounce, the
# 10 ms level rule (hardware manual p9) and the input delay up to 32.4 ms
# measured at filter 2 (wired bench 05), rounded up to 60 ms (Implement 5: >= 50).
SETTLE_S = 0.06
TRIGGER_WIDTH_MS = 50
SUBDIVISION = 1000
MAX_RPM = 300
REL_BOUND, ABS_BOUND = 4000, 8000
# W0 (bench step 2): record 1 = [0x0001,0x0000] at 300 rpm; records 2-16 = +100 at 15 rpm.
W0_WORDS, W0_OTHER_WORDS = [0x0001, 0x0000], [0x0000, 0x0064]
W0_RPM, W0_OTHER_RPM, W0_GUARD = 300, 15, 400
W0_ORDER0, W0_SWAPPED = 65536, 1
BASE_TARGET_WORDS = [0x0000, 0x1388]
# The path band (W0 guard): the drive may start without delay and reach full
# speed at once (upper edge), or run up to PATH_LAG_S behind (function 7 start
# delay 13-15 ms, wired bench 09; function 12's is unmeasured; a 100 ms ramp of
# unknown reference speed; margin; lower edge); each edge +-W0_GUARD. A 15 rpm
# mis-selection (250 increments/s) leaves the band within about 0.6 s.
PATH_LAG_S = 0.4
ENDPOINT_TOLERANCE = 2   # P1 rule: within +-2 increments (drive feedback offsets of 1-2, wired bench 09 E1).

CASES = {
    "W0a": dict(kind="w0a", levels=["drive-reported"],
                assertion="record 1 [0x0001,0x0000] started by its trigger moves +65536 (word order 0) or +1 (swapped)"),
    "W0b": dict(kind="signed", record1=(-200, 60), levels=["drive-reported"],
                assertion="pt2-deadman, dead-man held, selectors off: record 1 [0xFFFF,0xFF38] at 60 rpm moves -200 +-2 "
                          "once to standstill; a guard stop, a dead-man lapse or a positive excursion above +2 fails"),
    "W0c": dict(kind="signed", record1=(-70000, 300), levels=["drive-reported"],
                assertion="after W0b: record 1 [0xFFFE,0xEE90] at 300 rpm moves -70000 +-2 (a 16-bit decode would give "
                          "-4464)"),
    "B1": dict(kind="deadman", record=1, levels=["drive-reported"],
               assertion="pt2-deadman, record 1 = +4000 at 60 rpm: the trigger starts it and the dead-man lapse at 0.5 s "
                         "stops it (STOP_INPUT) at standstill before the target, with no further start"),
    "P1": dict(kind="table", mode=0, levels=["drive-reported"],
               assertion="records 1-8 relative each move their own target within +-2"),
    # P2 ran on image C (wired bench 13): with 0x0050 = 1 every record moved its
    # target from the trigger position, so the arm now refuses absolute (P2r).
    "P2": dict(kind="table", mode=1, repeat=3, levels=["drive-reported"],
               assertion="records 1-8 reach absolute endpoints, including slot 3 reselected after slot 8"),
    "P2r": dict(kind="absolute", levels=["sent"],
                assertion="arm segment absolute refuses pt_absolute_unresolved before any frame or pulse"),
    "P3": dict(kind="sentinel", sources=("P1", "P2"), levels=["drive-reported"], assertion="no record 9-16 executes in P1/P2"),
    "P5": dict(kind="held", record=2, width_ms=2000, levels=["drive-reported"],
               assertion="a 2000 ms trigger starts one run or recorded repeats"),
    "P8": dict(kind="stop", record=8, levels=["drive-reported", "controller-timestamped"],
               assertion="stop normal and stop fast mid-record stop it; PINs and trigger drop; nothing restarts"),
    "P9": dict(kind="group", mode=0, levels=["drive-reported"],
               assertion="records 1-8 on 1, 2, 4 at once reach each drive's own table"),
    "P10": dict(kind="group-stop", record=8, levels=["drive-reported"],
                assertion="group stop mid-record stops every member; PINs drop; nothing restarts"),
    "P12": dict(kind="ceiling", levels=["sent"], assertion="a record at 2500 rpm refuses the arm before any frame or pulse"),
    # Wired bench 14's first flash carries prompt 13's post-audit changes (image F):
    # one PT record still runs, and a trigger whose PIN hold ends too early refuses.
    # Wired bench 21 phase D (promoted signed image): negative tables, records 9-16
    # as signed sentinels at 15 rpm that no run may execute.
    "P11": dict(kind="table", mode=0, tables={1: {"step": -400, "rpm": 60}}, sentinels={1: -1500},
                levels=["drive-reported"], assertion="drive 1 records 1-8 = -400*N at 60 rpm, relative: each moves its own "
                                                     "target within +-2"),
    "P9s": dict(kind="group", mode=0, tables={1: {"step": 400, "rpm": 60}, 2: {"step": -400, "rpm": 90},
                                              4: {"step": 300, "rpm": 120}},
                sentinels={1: -1500, 2: 1500, 4: -1500}, levels=["drive-reported"],
                assertion="records 1-8 on 1, 2, 4 at once (drive 2 at -400*N, 90 rpm) reach each drive's own table"),
    "P3s": dict(kind="sentinel", sources=("P11", "P9s"), levels=["drive-reported"],
                assertion="no record 9-16 sentinel (-1500 on 1 and 4, +1500 on 2, 15 rpm) executes in P11/P9s"),
    "G1": dict(kind="regression", record=2, levels=["drive-reported", "sent"],
               assertion="record 2 runs +800 once; a trigger whose PIN0 hold ends before the 3000 ms pulse plus 50 ms "
                         "refuses before the ON"),
}
# Tables on the D10 path (bench step 3), non-negative: drive 2 gets +200*N
# (its -400*N table, P9s, runs only on the promoted signed image).
TABLES = {1: {"step": 400, "rpm": 60}, 2: {"step": 200, "rpm": 90}, 4: {"step": 300, "rpm": 120}}


# --------------------------------------------------------------------------
# Analysis (pure; unit-tested)

def signed(words) -> int:
    value = (int(words[0]) << 16) | int(words[1])
    return value - (1 << 32) if value & 0x80000000 else value


def pin_levels(record: int, count: int = 3) -> dict:
    """PIN output -> level for record 1..2**count (bit b of record-1 on PIN b)."""
    if not 1 <= record <= 1 << count:
        raise ValueError("records 1..%d only (%d selectors)" % (1 << count, count))
    return {o: bool(((record - 1) >> b) & 1) for b, o in enumerate(PIN_OUTPUTS[:count])}


def selected_record(raw_inputs: int, count: int = 3) -> int:
    """Record the X1.. status bits of ``count`` selectors select (polarity 0: bit = level)."""
    return 1 + sum(((raw_inputs >> (1 + b)) & 1) << b for b in range(count))


def layout_problem(io_words: list, layout: str = "pin3") -> str | None:
    """Why a drive's I/O words are not the named layout, or None."""
    if not (isinstance(io_words, list) and len(io_words) == 9):
        return "io read lacks nine words"
    if io_words[0] != POLARITY[layout]:
        return "input polarity %d is not %d" % (io_words[0], POLARITY[layout])
    want = [LAYOUTS[layout][t] for t in records.TERMINALS]
    if list(io_words[1:5]) != want:
        return "inputs %s are not the %s layout %s" % (list(io_words[1:5]), layout, want)
    return None


def deadman_verdict(trial, address) -> tuple:
    """B1: the lapse ended the run (stop input seen after the ON, FINITE_STOPPED),
    short of the target, with no further start and no motion after the session."""
    if trial.get("refused"):
        return "FAIL", "refused: %s" % trial["refused"]
    r = (trial.get("results") or {}).get(address) or {}
    change, expected = r.get("position_change"), (trial.get("expected") or {}).get(address)
    problems = []
    if not trial.get("lapse"):
        problems.append("no lapse")
    if not r.get("stop_input_observed") or not r.get("stop_input_us") or r["stop_input_us"] < (trial.get("on_us") or 0):
        problems.append("stop input not seen after the ON (%s at %s)" % (r.get("stop_input_observed"), r.get("stop_input_us")))
    if r.get("completion") != "finite_stopped" or not r.get("running_observed"):
        problems.append("completion %s running %s" % (r.get("completion"), r.get("running_observed")))
    if change is None or expected is None or not 0 < change < expected - ENDPOINT_TOLERANCE:
        problems.append("change %s of %s is not short of the target" % (change, expected))
    if r.get("further") == "seen":
        problems.append("further start seen")
    for key in ("continued_motion", "guard_stop", "exception_stop"):
        if trial.get(key):
            problems.append("%s %s" % (key, trial[key]))
    if problems:
        return "FAIL", "; ".join(problems)
    return "PASS", "change %d of %d, stop input at %.3f s after the ON" % (
        change, expected, (r["stop_input_us"] - trial["on_us"]) / 1e6)


def endpoints(targets: dict, position: int, mode: int) -> dict:
    """Endpoint of every stored record 1..16 the drive could start."""
    return {n: (t if mode else position + t) for n, t in targets.items()}


def selection_problem(targets: dict, position: int, mode: int, bounds: dict) -> str | None:
    """The first stored record whose endpoint leaves the travel bound, or None.
    ``bounds``: record -> (low, high) displacement for relative runs, or the
    absolute (low, high) target window for absolute runs."""
    if sorted(targets) != list(range(1, 17)):
        return "not every record 1-16 is known"
    if position is None:
        return "position unknown"
    for n, end in sorted(endpoints(targets, position, mode).items()):
        if abs(end) > 0x0FFFFFFF:
            return "record %d endpoint %d outside native limits" % (n, end)
        low, high = bounds[n]
        value = end if mode else end - position
        if not low <= value <= high:
            return "record %d endpoint %d (%s %d) is outside [%d, %d]" % (
                n, end, "target" if mode else "displacement", value, low, high)
    return None


def table_bounds(mode: int) -> dict:
    return {n: ((-ABS_BOUND, ABS_BOUND) if mode else (-REL_BOUND, REL_BOUND)) for n in range(1, 17)}


def w0_bounds() -> dict:
    """W0 (bench step 3 selection consequences): record 1 within its path, records 2-16 +100."""
    out = {n: (0, 100) for n in range(2, 17)}
    out[1] = (0, W0_ORDER0 + W0_GUARD)
    return out


def rate(rpm: int) -> float:
    return rpm * SUBDIVISION / 60.0


def path_band(t_low_s: float, t_high_s: float, displacement: int, rpm: int, guard: int = W0_GUARD) -> tuple:
    """(low, high) position change allowed for a sample bracketed [t_low_s, t_high_s]
    after the trigger ON, for a finite run of ``displacement`` (either sign) at
    ``rpm``: the positive band, mirrored for a negative displacement."""
    v, size = rate(abs(rpm)), abs(displacement)
    far = min(size, v * max(0.0, t_high_s)) + guard
    near = min(size, v * max(0.0, t_low_s - PATH_LAG_S)) - guard
    return (near, far) if displacement >= 0 else (-far, -near)


def guard_problem(change: int, t_low_s: float, t_high_s: float, displacement: int, rpm: int, guard: int = W0_GUARD):
    low, high = path_band(t_low_s, t_high_s, displacement, rpm, guard)
    if change < low or change > high:
        return "position change %d outside the path band [%d, %d] at %.3f..%.3f s" % (change, low, high, t_low_s, t_high_s)
    return None


def signed_bounds(target: int) -> dict:
    """W0b/W0c selection consequences: record 1 within its signed path, the
    others (records 2-4 reachable, 5-16 checked anyway) within the table bound."""
    out = table_bounds(0)
    out[1] = (min(target, 0) - W0_GUARD, max(target, 0) + W0_GUARD)
    return out


def signed_verdict(trial, address, target) -> tuple:
    """W0b/W0c: one run of ``target`` +-2 to standstill with the dead-man held:
    no guard stop, no stop input, no excursion against the sign above +-2."""
    if trial.get("refused"):
        return "FAIL", "refused: %s" % trial["refused"]
    r = (trial.get("results") or {}).get(address) or {}
    change, expected = r.get("position_change"), (trial.get("expected") or {}).get(address)
    problems = []
    if expected != target:
        problems.append("armed expected change %s is not %d" % (expected, target))
    if r.get("outcome") != "attributed" or not r.get("running_observed"):
        problems.append("outcome %s running %s" % (r.get("outcome"), r.get("running_observed")))
    if r.get("stop_input_observed"):
        problems.append("stop input seen at %s (dead-man lapse)" % r.get("stop_input_us"))
    if r.get("further") == "seen":
        problems.append("further start seen")
    sign = 1 if target >= 0 else -1
    against = [e["change"] for e in trial.get("timeline", [])
               if e.get("address") == address and e.get("change") is not None and -sign * e["change"] > ENDPOINT_TOLERANCE]
    if against:
        problems.append("excursion against the sign: %s" % (max(against) if sign < 0 else min(against)))
    for key in ("guard_stop", "continued_motion", "exception_stop"):
        if trial.get(key):
            problems.append("%s %s" % (key, trial[key]))
    if change is None or abs(change - target) > ENDPOINT_TOLERANCE:
        low16 = target & 0xFFFF
        sixteen = low16 - 0x10000 if low16 & 0x8000 else low16
        hint = " (the 16-bit decode %d)" % sixteen if change is not None and abs(change - sixteen) <= ENDPOINT_TOLERANCE else ""
        problems.append("change %s, expected %d%s" % (change, target, hint))
    if problems:
        return "FAIL", "; ".join(problems)
    return "PASS", "change %d of %d" % (change, target)


def w0a_verdict(delta) -> tuple:
    """(verdict, order) of one W0a run from its position change."""
    if delta is None:
        return "indeterminate", None
    if abs(delta - W0_ORDER0) <= ENDPOINT_TOLERANCE:
        return "PASS", 0
    if abs(delta - W0_SWAPPED) <= ENDPOINT_TOLERANCE:
        return "PASS", 1
    return "FAIL", None


def fallback_gate(targets: dict, position: int, mode: int) -> str | None:
    """Fallback without D10 (bench step 3): every endpoint inside the bound and
    records 1-8 each moving at least 200. None when P1/P3 could run on speeds."""
    problem = selection_problem(targets, position, mode, table_bounds(mode))
    if problem:
        return problem
    short = [n for n in range(1, 9) if abs(endpoints(targets, position, mode)[n] - position) < 200]
    return "records %s move less than 200" % short if short else None


def sentinel_moves(trials) -> list:
    """Members whose run moved their records 9-16 sentinel (the trial's
    ``sentinels`` by address, +100 by default) within the endpoint tolerance."""
    bad = []
    for t in trials:
        for address in t.get("members", []):
            r = (t.get("results") or {}).get(address) or {}
            change, sentinel = r.get("position_change"), (t.get("sentinels") or {}).get(address, 100)
            if change is not None and abs(change - sentinel) <= ENDPOINT_TOLERANCE:
                bad.append("record %s drive %s moved %+d" % (t.get("record"), address, change))
    return bad


def run_verdict(run: dict) -> tuple:
    """Compare the observed change with the displacement or endpoint minus start."""
    if run.get("refused"):
        return "FAIL", "refused: %s" % run["refused"]
    r = run.get("result") or {}
    change, expected = r.get("position_change"), run.get("expected_change")
    if run.get("repeat") and expected == 0:
        if change is None or abs(change) > ENDPOINT_TOLERANCE or r.get("running_observed"):
            return "FAIL", "repeat: change %s running %s outcome %s" % (change, r.get("running_observed"), r.get("outcome"))
        return "PASS", None
    if r.get("outcome") not in ("attributed",) or change is None or expected is None:
        return "FAIL", "outcome %s change %s expected %s" % (r.get("outcome"), change, expected)
    if abs(change - expected) > ENDPOINT_TOLERANCE:
        return "FAIL", "change %d, expected %d" % (change, expected)
    return "PASS", None


# --------------------------------------------------------------------------
# Live sequencing

class Live(starts.Live):
    """Run state of one PT run."""

    def __init__(self, console, run, baseline, args, timeout):
        starts.Live.__init__(self, console, run, baseline, args, timeout)
        self.facts = pt_facts()
        self.record["selection"] = dict(SELECTION)
        self.trials = []
        self.tables = {}  # address -> {record: five words} from the full table read
        # bench_velocity's dead-man route (pt2-deadman) works on the selected drive.
        self.address = args.address
        self.deadman_on_us = None
        self.relay_operations = 0
        self.inverted = False


def pt_facts() -> dict:
    """Facts the scenario record states per drive and purpose. X3's protection
    removal covers restoring the pt2-deadman stop (5) to its baseline word."""
    assign = {"x0": ["triggers-inhibited"], "x1": ["triggers-inhibited", "protection-removal"],
              "x2": ["triggers-inhibited", "protection-removal"], "x3": ["triggers-inhibited", "protection-removal"],
              "y0": ["indicator", "either"]}
    segment = {t: ["triggers-inhibited"] for t in records.TERMINALS}
    return {str(a): {"assign": dict(assign), "segment": dict(segment), "configure": dict(segment)} for a in DRIVES}


def write_field(live, address, key, value, index=None):
    """One ordinary write with its planned facts, read back; raises on anything else."""
    entry = {"drive": address, "key": key, "index": index, "candidate": value}
    steps, refusal = records.plan_entry(live.baseline, entry, live.args.image_level, live.facts, restore=False)
    if refusal:
        raise probe.BenchError("no ordinary route for %s: %s" % (key, refusal["reason"]))
    step = dict(steps[0], target=value, candidate=value)
    command, kwargs, text = records.write_call({"key": key, "index": index}, value, address)
    step["write"] = {"command": command, "kwargs": kwargs, "text": text}
    records.use_drive(live.console, address, timeout_s=live.timeout)
    outcome = records.apply_write(live.console, step, timeout_s=live.timeout)
    live.run.field(entry, baseline=step["baseline"])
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


def read_records(live, address) -> dict:
    """segment position 1..16 read; returns record -> raw words (speed, acc, dec, hi, lo)."""
    out = {}
    for n in range(1, 17):
        reply = live.checked("segment", driver_args=("position", str(n), "read"), address=address)
        out[n] = list(reply["observation"]["raw"][:5])
    live.tables[address] = out
    return out


def experiment_target(live, address, n, words):
    """W0 image only: one experiment pair write of record n (D4/D10 exception), read back."""
    records.use_drive(live.console, address, timeout_s=live.timeout)
    live.checked("read-config", address=address)
    state = live.checked("read-state", address=address)
    if not probe.drive_reported_stopped(state):
        raise probe.BenchError("drive %d is not reported stopped" % address)
    first = 0x0060 + 6 * (n - 1)
    reply = live.call("driver-experiment", host_args=("pair", str(first), str(words[0]), str(words[1])))
    row = {"record": n, "words": list(words), "admitted": reply.get("ok"), "result": reply.get("result")}
    if not reply.get("ok"):
        raise probe.BenchError("experiment write of record %d %s refused: %s" % (n, words, reply.get("result")))
    deadline = time.monotonic() + 5
    final = reply
    while final.get("pending") and time.monotonic() < deadline:
        time.sleep(.02)
        final = live.call("driver-experiment", host_args=("inspect",))
    row.update(final={k: final.get(k) for k in ("operation_id", "first", "words", "readback", "execution", "error",
                                                 "session_ok", "unsettled")})
    entry = {"drive": address, "key": "records.position.target", "index": n, "candidate": list(words)}
    live.run.field(entry, baseline=BASE_TARGET_WORDS)
    if final.get("pending") or final.get("unsettled") or final.get("execution") == "unknown" or not final.get("session_ok"):
        live.run.field(entry, uncertain=True, reason="experiment write of record %d uncertain or failed; not replayed" % n)
        raise probe.BenchError("experiment write of record %d %s: %s" % (n, words, row["final"]))
    live.run.field(entry, ending=list(final.get("readback") or []))
    live.events.append({"command": "experiment record %d" % n, **row})
    return row


def promoted_target(live, address, n, value):
    """Production image (after the W0 promotion): segment position N set target VALUE, read back."""
    entry = {"drive": address, "key": "records.position.target", "index": n,
             "candidate": [(value >> 16) & 0xFFFF, value & 0xFFFF]}
    steps, refusal = records.plan_entry(live.baseline, entry, live.args.image_level, live.facts, restore=False)
    if refusal:
        raise probe.BenchError("no route for record %d target: %s" % (n, refusal["reason"]))
    step = dict(steps[0], target=entry["candidate"], candidate=entry["candidate"])
    command, kwargs, text = records.write_call({"key": entry["key"], "index": n}, entry["candidate"], address)
    step["write"] = {"command": command, "kwargs": kwargs, "text": text}
    records.use_drive(live.console, address, timeout_s=live.timeout)
    outcome = records.apply_write(live.console, step, timeout_s=live.timeout)
    live.run.field(entry, baseline=step["baseline"])
    ending, _ = records.readback(live.console, step, timeout_s=live.timeout)
    live.events.append({"command": text, "ok": outcome["written"], "readback": ending})
    if outcome["uncertain"] or not outcome["written"] or ending != entry["candidate"]:
        live.run.field(entry, uncertain=outcome["uncertain"], reason="target write %s read back %s" % (value, ending))
        raise probe.BenchError("record %d target %d on %d: written %s uncertain %s readback %s" % (
            n, value, address, outcome["written"], outcome["uncertain"], ending))
    live.run.field(entry, ending=ending)


def io_words(live, address) -> list:
    return list(live.checked("io", driver_args=("read",), address=address)["observation"]["raw"])


def assign_layout(live, address):
    """Step 4: X1/X2 limits to 14/15 (protection removal), X0 1 -> 12, X3 0 -> 16, read back."""
    words = io_words(live, address)
    for terminal in ("x1", "x2", "x0", "x3"):
        if words[1 + records.TERMINALS.index(terminal)] != LAYOUT[terminal]:
            write_field(live, address, "io." + terminal, LAYOUT[terminal])
    problem = layout_problem(io_words(live, address))
    if problem:
        raise probe.BenchError("drive %d after assignment: %s" % (address, problem))
    # The interlock's session-level io/config agreement after the assignment.
    live.record["input_agreement"] = records.check_input_agreement(live.console, timeout_s=live.timeout)


def deadman_layout(live, address):
    """pt2-deadman through bench_velocity's route: X3 polarity 1 with X3 = 0,
    mosfet2 on (60 s setup hold), X3 = 5, then X1, X2 and the trigger X0 last."""
    live.address = address
    records.use_drive(live.console, address, timeout_s=live.timeout)
    velocity.set_layout(live, "pt2-deadman")
    problem = layout_problem(io_words(live, address), "pt2-deadman")
    if problem:
        raise probe.BenchError("drive %d after assignment: %s" % (address, problem))


def restore_layout(live, address):
    """The trigger first (12 -> baseline), then X3, X1, X2 back to the baseline
    words. An inverted X3 (pt2-deadman) goes back through bench_velocity's route:
    X3 with mosfet2 on, polarity last."""
    words = io_words(live, address)
    if words[0] or words[4] == 5:
        live.address = address
        records.use_drive(live.console, address, timeout_s=live.timeout)
        velocity.restore_layout(live)
        return
    for terminal in ("x0", "x3", "x1", "x2"):
        field = records.baseline_field(live.baseline, address, "io." + terminal)
        if words[1 + records.TERMINALS.index(terminal)] != field["value"]:
            write_field(live, address, "io." + terminal, field["value"])
    live.record["input_agreement"] = records.check_input_agreement(live.console, timeout_s=live.timeout)


def outputs_off(live):
    live.call("bench", host_args=("off",))
    live.deadman_on_us = None  # mosfet2 is off: a dead-man stop now reads active.


def select_record(live, record, members, count=3):
    """PIN outputs for ``record`` through the interlock, named selection members,
    then at least SETTLE_S and a read state of every member showing the levels.
    With two selectors mosfet2 (the dead-man) is left as it is.
    Returns {"changed": [...], "last_change_us": int|None, "levels": {...}}."""
    want = pin_levels(record, count)
    view = live.view()
    current = {o["name"]: o["active"] for o in view["outputs"]}
    if current.get(TRIGGER_OUTPUT):
        raise probe.BenchError("the PT trigger output is on")
    out = {"record": record, "changed": [], "last_change_us": None}
    for output in PIN_OUTPUTS[:count]:
        if current.get(output) and not want[output]:
            reply = live.checked("bench", host_args=("off", output))
            live.views.append(reply)
            out["changed"].append({"output": output, "on": False, "at_us": reply.get("now_us")})
            out["last_change_us"] = reply.get("now_us")
    for b, output in enumerate(PIN_OUTPUTS[:count]):
        if want[output] and not current.get(output):
            named = [{"address": a, "output": output, "terminal": PIN_TERMINALS[b], "function": 14 + b, "polarity": 0,
                      "effect": records.SELECT_EFFECT, "trigger_terminal": TRIGGER_TERMINAL} for a in members]
            live.record["running_members"] = named
            try:
                reply = records.bench_on(live.console, output, 60000, live.record, timeout_s=live.timeout)
            finally:
                live.record["running_members"] = []
            live.views.append(reply)
            on_us = records._bench_view(reply)["outputs"][output]["on_us"]
            out["changed"].append({"output": output, "on": True, "at_us": on_us})
            out["last_change_us"] = on_us
    time.sleep(SETTLE_S)
    out["levels"] = {}
    for address in members:
        s = live.read_state(address)
        got = selected_record(s["inputs"], count) if s else None
        out["levels"][address] = {"inputs": s["inputs"] if s else None, "record": got}
        if got != record:
            raise probe.BenchError("drive %d PIN levels select record %s, want %d (inputs %s); no trigger" % (
                address, got, record, s["inputs"] if s else None))
    return out


def arm_reads(live, address, record, group=False, layout="pin3"):
    """The fresh reads and FINITE_MOVE records of one member (the arm needs them);
    the pt2-deadman X3 is recorded as function 5, polarity 1, recorded mapping.
    Returns the record words and the feedback position."""
    if not group:
        records.use_drive(live.console, address, timeout_s=live.timeout)
    live.checked("driver", driver_args=("read",), address=address)
    if not group:
        live.checked("read-config", address=address)
    words = live.checked("segment", driver_args=("position", str(record), "read"), address=address)["observation"]["raw"][:5]
    s = live.read_state(address)
    for i, terminal in enumerate(records.TERMINALS):
        inverted = (POLARITY[layout] >> i) & 1
        tokens = (("member",) if group else ()) + (str(address), terminal, str(LAYOUTS[layout][terminal]), str(inverted),
                                                   "finite-move", "recorded" if inverted else "unknown", "triggers-inhibited")
        live.checked("io-qualification-install", host_args=tokens)
    return list(words), stops.position(s) if s else None


# Wired bench 21 (2026-12-10_wb21_w0bc2): W0b on drives 1, 2 and 4 in one
# session exhausted the 20000-record session evidence while restoring the third
# table. Measured: writing a 16-record table took about 4500 records and its
# restoration up to 240 records per field; B1 used 10323 records on one drive
# and 18648 on two. The B1/W0b/W0c drive loop runs only when it fits.
DRIVE_TABLE_RECORDS = 12000  # One drive's table write and restoration.
DRIVE_TRIAL_RECORDS = 1500   # One trial, the layout restore and the return.
RECORD_BYTES = 700           # About 600 bytes per session record were measured.


def evidence_problem(args) -> str | None:
    """Why the session evidence limits cannot hold the B1/W0b/W0c drive loop and
    the table and group cases (one table per drive and case, one trial per member
    and record), or None. Other cases are not estimated."""
    loop = [c for c in args.cases if CASES[c]["kind"] in ("deadman", "signed")]
    tables = [c for c in args.cases if CASES[c]["kind"] in ("table", "group")]
    if not loop and not tables:
        return None
    drives = len(set(args.drives or [args.address]))
    need = drives * (DRIVE_TABLE_RECORDS + len(loop) * DRIVE_TRIAL_RECORDS) if loop else 0
    for c in tables:
        members = len(DRIVES) if CASES[c]["kind"] == "group" else 1
        runs = 8 + (1 if CASES[c].get("repeat") else 0)
        need += members * (DRIVE_TABLE_RECORDS + runs * DRIVE_TRIAL_RECORDS)
    if need > args.evidence_records or need * RECORD_BYTES > args.evidence_mib * 1024 * 1024:
        return ("%s needs about %d evidence records (%.1f MiB); the limits are %d records and %d MiB: "
                "run fewer drives or cases per session or raise --evidence-records/--evidence-mib" %
                ("/".join(loop + tables), need, need * RECORD_BYTES / 1048576, args.evidence_records, args.evidence_mib))
    return None


headroom = bench_switch.require_headroom


def prepared_stop(live, members, group):
    """The prepared stop: group stop fast, or stop fast per member; every output drops first."""
    live.deadman_on_us = None
    if group:
        return live.call("group-stop", host_args=("fast",), timeout_s=max(live.timeout, 10))
    return [live.call("stop", stop_policy="fast", address=a) for a in members]


def pt_trial(live, record, mode, members, *, group=False, width_ms=TRIGGER_WIDTH_MS, bounds=None, guard=None,
             window_ms=10000, hook=None, poll_ms=50, layout="pin3", lapse_at_s=None):
    """One PT run of ``record`` on ``members``; returns the trial record.
    ``guard`` = (displacement, rpm) turns on the W0 path guard for the first member.
    ``layout`` pt2-deadman: the dead-man is renewed every loop pass, or lapses
    ``lapse_at_s`` after the trigger decision."""
    headroom(live)
    deadman = layout == "pt2-deadman"
    if deadman and live.deadman_on_us is None:
        raise probe.BenchError("pt2-deadman trial without the dead-man held")
    trial = {"record": record, "mode": mode, "members": list(members), "group": group, "width_ms": width_ms, "layout": layout}
    trial["selection"] = select_record(live, record, members, SELECTORS[layout])
    reads, positions = {}, {}
    if group:
        live.checked("group-read-state", timeout_s=max(live.timeout, 10))
    for address in members:
        reads[address], positions[address] = arm_reads(live, address, record, group=group, layout=layout)
        table = live.tables[address]
        if reads[address] != table[record]:
            raise probe.BenchError("drive %d record %d changed before arm: %s -> %s" %
                                   (address, record, table[record], reads[address]))
        targets = {n: signed(w[3:5]) for n, w in table.items()}
        problem = selection_problem(targets, positions[address], mode, bounds or table_bounds(mode))
        if problem:
            trial["refused"] = "selection consequence on drive %d: %s" % (address, problem)
            return trial
    trial["record_words"], trial["start"] = reads, positions
    tokens = [TRIGGER_TERMINAL, "absolute" if mode else "relative", str(record)] + (["group"] if group else []) + \
        ([layout] if layout != "pin3" else []) + ["poll-ms", str(poll_ms), "window-ms", str(window_ms)]
    reply = live.call("arm-segment", host_args=tuple(tokens))
    if not reply.get("ok"):
        trial["refused"] = "arm %s %s (drive %s)" % (reply.get("result"), reply.get("reason"), reply.get("refused_address"))
        return trial
    session = reply["session"]["operation_id"]
    trial["session_id"] = session
    trial["armed"] = [{k: m.get(k) for k in ("address", "record", "record_words", "record_target", "expected_displacement",
                                             "expected_endpoint", "baseline_position", "selector_terminals")}
                      for m in reply["session"].get("members", [])]
    trial["expected"] = {m["address"]: (m["expected_displacement"] if not mode else m["expected_endpoint"] - m["baseline_position"])
                         for m in reply["session"].get("members", [])}
    lapse = velocity.deadman_lapse_at(lapse_at_s) if deadman and lapse_at_s is not None else None
    try:
        live.view()
        if deadman:
            velocity.deadman_renew(live, 3000)  # Covers the trigger's interlock reads; the loop renews or lapses.
        trigger = live.call("arm-trigger", host_args=(str(session), TRIGGER_OUTPUT, str(width_ms)))
        trial["trigger"] = {k: trigger.get(k) for k in ("ok", "result", "reason")}
        decided = starts.wait_phase(live, session, lambda s: s["phase"] != "triggering", 5.0)
        isolation = decided.get("isolation") or {}
        trial["isolation"] = {"admitted": isolation.get("admitted"), "row": isolation.get("row"),
                              "reason": isolation.get("reason"),
                              "rows": [{k: r.get(k) for k in ("address", "member", "row", "reason", "io", "state")}
                                       for r in isolation.get("rows", [])]}
        if not trigger.get("ok") or not isolation.get("admitted"):
            trial["refused"] = "trigger %s %s (%s %s)" % (trigger.get("result"), trigger.get("reason"),
                                                          isolation.get("row"), isolation.get("reason"))
            return trial
        on_us = (decided.get("source") or {}).get("on_us")
        trial["on_us"] = on_us
        if trial["selection"].get("last_change_us") and on_us:
            trial["pin_to_trigger_ms"] = round((on_us - trial["selection"]["last_change_us"]) / 1000.0, 1)
        began, timeline, s = time.monotonic(), [], decided
        limit = window_ms / 1000.0 + 5.0
        while True:
            if deadman and lapse is None and live.deadman_on_us is not None:
                velocity.deadman_renew(live)
            s = starts.inspect(live, session)
            for m in s.get("members", []):
                r = m.get("result") or {}
                timeline.append({"address": m["address"], "change": r.get("position_change"),
                                 "request_us": r.get("last_request_us"), "reply_us": r.get("last_reply_us"),
                                 "outcome": r.get("outcome")})
                if guard and m["address"] == members[0] and r.get("known") and r.get("last_request_us", 0) >= on_us:
                    problem = guard_problem(r["position_change"], (r["last_request_us"] - on_us) / 1e6,
                                            (r["last_reply_us"] - on_us) / 1e6, guard[0], guard[1])
                    if problem:
                        trial["guard_stop"] = {"problem": problem, "stop": prepared_stop(live, members, group),
                                               "at_s": round(time.monotonic() - began, 3)}
                        raise probe.BenchError("path guard: " + problem)
            if lapse is not None:
                lapse(live, time.monotonic() - began, trial)
            if hook is not None:
                hook(live, s, time.monotonic() - began, trial)
            if s["phase"] == "done" or time.monotonic() - began > limit:
                break
            time.sleep(0.12)
        trial["timeline"] = timeline
        final = starts.inspect(live, session)
        trial["session"] = final
        trial["results"] = {m["address"]: m.get("result") for m in final.get("members", [])}
    except BaseException:
        # A harness failure must never leave a drive moving (wired bench 12 deviation 1).
        if "guard_stop" not in trial:
            try:
                trial["exception_stop"] = prepared_stop(live, members, group)
            except Exception as error:  # noqa: BLE001 - keep the original error
                trial["exception_stop"] = "failed: %s" % error
        raise
    finally:
        trial["finish"] = starts.finish_session(live, session)
        outputs_off(live)
        moving, after = starts.settle_stopped(live, members, group=group)
        if moving:
            trial["continued_motion"] = moving
        trial["after"] = {a: (stops.position(x) if x else None) for a, x in after.items()}
    return trial


def return_to(live, address, target, rpm=300):
    """Serial absolute move back to the trial start (bench step 3)."""
    records.use_drive(live.console, address, timeout_s=live.timeout)
    _motion_ready(live, address)
    handle = live.console.begin("move-absolute", move_args=(str(target), "steps", "native", str(rpm), "configured"),
                                address=address, timeout_s=max(live.timeout, 40))
    row = {"target": target, "admitted": handle.accepted}
    t = live.console.wait(handle, release=True)
    row["terminal"] = {k: t.get(k) for k in ("ok", "state", "outcome", "status", "detail", "completion", "uncertain")}
    s = live.read_state(address)
    row["position"] = stops.position(s) if s else None
    if not handle.accepted or not (t.get("ok")):
        raise probe.BenchError("return move of drive %d to %s failed: %s" % (address, target, row))
    return row


def _motion_ready(live, address):
    """Config, state, a profile read and the start-speed relation of the selected drive."""
    import bench_motion as motion
    live.checked("read-config", address=address)
    live.read_state(address)
    live.checked("motion-profile", host_args=("forget",))
    profile = motion.profile_snapshot(live.console, "read", timeout_s=live.timeout)
    word = str(profile["current"][0])
    live.call("motion-profile-start-speed-relation", host_args=(word, word))
    # FINITE_MOVE records for the functions the drive holds now (the layout or the baseline words).
    words = io_words(live, address)
    for i, terminal in enumerate(records.TERMINALS):
        live.checked("io-qualification-install", host_args=(str(address), terminal, str(words[1 + i]), "0",
                                                            "finite-move", "unknown", "triggers-inhibited"))


# --------------------------------------------------------------------------
# Cases

def w0a(live, address, out):
    """W0a on one drive into ``out`` (kept if a later step raises): snapshot, W0
    words through the experiment builder (X0 not 12 yet), speeds, layout, one
    guarded run, layout restored, return to the start."""
    out["address"] = address
    records.use_drive(live.console, address, timeout_s=live.timeout)
    out["before"] = read_records(live, address)
    out["driver"] = live.checked("driver", driver_args=("read",), address=address)["observation"]["raw"]
    if out["driver"][1] != SUBDIVISION or out["driver"][2] != 0 or out["driver"][3] != 0:
        raise probe.BenchError("drive %d subdivision/0x0019/0x0018 %s are not 1000/0/0" % (address, out["driver"][1:4]))
    if out["driver"][6] != 0:
        write_field(live, address, "drive.position-mode", 0)
    for n in range(1, 17):
        want = W0_WORDS if n == 1 else W0_OTHER_WORDS
        if out["before"][n][3:5] != want:
            experiment_target(live, address, n, want)
        rpm = W0_RPM if n == 1 else W0_OTHER_RPM
        if out["before"][n][0] != rpm:
            write_field(live, address, "records.position.speed", rpm, index=n)
    out["after_writes"] = read_records(live, address)
    assign_layout(live, address)
    try:
        trial = pt_trial(live, 1, 0, [address], bounds=w0_bounds(), guard=(W0_ORDER0, W0_RPM), window_ms=25000)
        out["trial"] = trial
        r = (trial.get("results") or {}).get(address) or {}
        out["delta"] = r.get("position_change")
        out["verdict"], out["order"] = w0a_verdict(out["delta"]) if not trial.get("refused") else ("FAIL", None)
    finally:
        restore_layout(live, address)
        for n in range(1, 17):
            entry = {"drive": address, "key": "records.position.target", "index": n}
            if (address, "records.position.target", n) in live.run.fields:
                live.run.field(entry, reason="left changed (RAM): W0 words; restored after the promotion by the promoted "
                                             "setter, or by the experiment baseline candidate if W0 fails (bench step 2)")
    start = (out.get("trial") or {}).get("start", {}).get(address)
    if start is not None and not out["trial"].get("refused"):
        out["return"] = return_to(live, address, start)
    return out


def setup_table(live, address, mode, layout="pin3", record1=None, table=None, sentinel=100):
    """D10 path tables: records 1-8 = step*N at the drive's speed (promoted setter);
    records 9-16 = ``sentinel`` at 15 rpm (W0's +100 by default; read and checked);
    0x0050; layout. ``record1`` = (target, rpm) replaces record 1's table row (B1);
    ``table`` replaces the drive's TABLES row (P11, P9s)."""
    table = table or TABLES[address]
    before = read_records(live, address)
    planned = {}
    for n in range(1, 17):
        target = table["step"] * n if n <= 8 else sentinel
        rpm = table["rpm"] if n <= 8 else W0_OTHER_RPM
        if n == 1 and record1:
            target, rpm = record1
        planned[n] = [rpm, *before[n][1:3], (target >> 16) & 0xFFFF, target & 0xFFFF]
        if signed(before[n][3:5]) != target:
            promoted_target(live, address, n, target)
        if before[n][0] != rpm:
            write_field(live, address, "records.position.speed", rpm, index=n)
    words = live.checked("driver", driver_args=("read",), address=address)["observation"]["raw"]
    if words[6] != mode:
        write_field(live, address, "drive.position-mode", mode)
    after = read_records(live, address)
    for n, words in planned.items():
        if after[n] != words:
            raise probe.BenchError("drive %d record %d read %s, planned %s" % (address, n, after[n], words))
    if layout == "pt2-deadman":
        deadman_layout(live, address)
    else:
        assign_layout(live, address)


def run_deadman(live, address, out):
    """B1 on one drive into ``out`` (kept if a later step raises): the table with
    record 1 = +4000 at 60 rpm, pt2-deadman, one trigger with the dead-man lapse
    at 0.5 s, the layout restored (the stop released), return to the start."""
    out["address"] = address
    headroom(live)  # Before the table, so a table is not written for a trial that cannot run.
    setup_table(live, address, 0, layout="pt2-deadman", record1=(B1_TARGET, B1_RPM))
    try:
        trial = pt_trial(live, 1, 0, [address], layout="pt2-deadman", lapse_at_s=B1_LAPSE_S)
        out["trial"] = trial
        out["verdict"] = deadman_verdict(trial, address)
    finally:
        restore_layout(live, address)
    start = (out.get("trial") or {}).get("start", {}).get(address)
    if start is not None and not out["trial"].get("refused"):
        out["return"] = return_to(live, address, start)
    return out


def run_signed(live, address, out, target, rpm):
    """W0b/W0c on one drive into ``out`` (kept if a later step raises): the table
    with record 1 = ``target`` at ``rpm``, pt2-deadman with the dead-man held for
    the whole run under the signed path guard, the layout restored, return to
    the start."""
    out.update(address=address, target=target, rpm=rpm)
    headroom(live)  # Before the table, so a table is not written for a trial that cannot run.
    setup_table(live, address, 0, layout="pt2-deadman", record1=(target, rpm))
    window_ms = min(30000, int(abs(target) / rate(rpm) * 1000) + 10000)
    try:
        trial = pt_trial(live, 1, 0, [address], layout="pt2-deadman", bounds=signed_bounds(target), guard=(target, rpm),
                         window_ms=window_ms)
        out["trial"] = trial
        out["verdict"] = signed_verdict(trial, address, target)
    finally:
        restore_layout(live, address)
    start = (out.get("trial") or {}).get("start", {}).get(address)
    if start is not None and not out["trial"].get("refused"):
        out["return"] = return_to(live, address, start)
    return out


def run_table(live, address, cid, runs):
    """Keep each trial even if its return or the next selection fails."""
    case = CASES[cid]
    order = list(range(1, 9)) + ([case["repeat"]] if "repeat" in case else [])
    for index, n in enumerate(order):
        trial = pt_trial(live, n, case["mode"], [address])
        runs.append(trial)
        trial["index"] = index + 1
        trial["expected_change"] = (trial.get("expected") or {}).get(address)
        trial["repeat"] = index == 8
        problem = table_trial_problem(cid, trial, address, index)
        trial["verdict"] = ("FAIL", problem) if problem else ("PASS", None)
        if problem:
            raise probe.BenchError(problem)
        if case["mode"] == 0:
            trial["return"] = return_to(live, address, trial["start"][address])


def move_near_zero(live, addresses):
    """Absolute runs: bring each drive within 1000 of 0 first (serial absolute move, 300 rpm)."""
    rows = []
    for address in addresses:
        records.use_drive(live.console, address, timeout_s=live.timeout)
        s = live.read_state(address)
        position = stops.position(s) if s else None
        if position is None:
            raise probe.BenchError("drive %d position unknown" % address)
        if abs(position) > 1000:
            rows.append(dict(return_to(live, address, 0), address=address, start=position))
    return rows


def run_held(live, address, record, width_ms):
    """P5: one trigger held ``width_ms``; runs are counted from RUNNING episodes."""
    trial = pt_trial(live, record, 0, [address], width_ms=width_ms, window_ms=12000)
    trial["expected_change"] = (trial.get("expected") or {}).get(address)
    r = (trial.get("results") or {}).get(address) or {}
    trial["held"] = {"outcome": r.get("outcome"), "further": r.get("further"), "change": r.get("position_change"),
                     "expected": trial["expected_change"],
                     "repeats": None if r.get("position_change") is None or not trial["expected_change"] else
                     round(r["position_change"] / trial["expected_change"], 2)}
    if trial.get("start", {}).get(address) is not None and not trial.get("refused"):
        trial["return"] = return_to(live, address, trial["start"][address])
    return trial


def stop_hook(policy, at_s, members, group):
    """A stop request at ``at_s`` after the observation began, once a RUNNING sample was seen."""
    def hook(live, s, since, trial):
        if trial.get("stop_sent") or since < at_s:
            return
        seen = all(((m.get("result") or {}).get("running_observed")) for m in s.get("members", []))
        if not seen and since < at_s + 1.0:
            return
        view = live.view()
        if group:
            reply = live.call("group-stop", host_args=(policy,), timeout_s=max(live.timeout, 10))
        else:
            reply = live.call("stop", stop_policy=policy, address=members[0])
        after = live.view()
        trial["stop_sent"] = {"policy": policy, "at_s": round(since, 3), "running_seen": seen, "view_us": view.get("now_us"),
                              "reply": {k: (reply.get(k) if isinstance(reply, dict) else None)
                                        for k in ("ok", "result", "outcome", "operation_id")},
                              "outputs_after": {o["name"]: {"active": o["active"], "off_reason": o.get("off_reason"),
                                                            "off_us": o.get("off_us")} for o in after.get("outputs", [])}}
    return hook


def stop_verdict(trial, members) -> tuple:
    """Stopped short with the stop recorded, every output off after the stop, no further start."""
    sent = trial.get("stop_sent")
    if trial.get("refused") or not sent:
        return "FAIL", "no stop sent: %s" % trial.get("refused")
    problems = []
    for address in members:
        r = (trial.get("results") or {}).get(address) or {}
        change, expected = r.get("position_change"), (trial.get("expected") or {}).get(address)
        if r.get("outcome") != "stopped" or r.get("further") == "seen":
            problems.append("drive %d outcome %s further %s" % (address, r.get("outcome"), r.get("further")))
        if change is None or expected is None or not 0 < change < expected:
            problems.append("drive %d change %s of %s is not short" % (address, change, expected))
    on = [n for n, o in sent["outputs_after"].items() if o["active"]]
    if on:
        problems.append("outputs still on after the stop: %s" % on)
    if trial.get("continued_motion"):
        problems.append("continued motion %s" % trial["continued_motion"])
    return ("FAIL", "; ".join(problems)) if problems else ("PASS", None)


def run_ceiling(live, address):
    """P12: record 1 at 2500 rpm (storage admitted 0..3000); the arm refuses before
    any frame or pulse; record 1 back to its table speed."""
    out = {}
    before = read_records(live, address)[1][0]
    write_field(live, address, "records.position.speed", 2500, index=1)
    try:
        out["selection"] = select_record(live, 1, [address])
        arm_reads(live, address, 1)
        debug = live.checked("debug", host_args=())
        view = live.view()
        ons = {o["name"]: o["ons"] for o in view["outputs"]}
        drv = live.checked("drv")
        reply = live.call("arm-segment", host_args=(TRIGGER_TERMINAL, "relative", "1"))
        drv_after = live.checked("drv")
        view_after = live.view()
        out.update(reply={k: reply.get(k) for k in ("ok", "result", "reason", "bus_traffic", "operation_id")},
                   latest_before=drv.get("operation_id"), latest_after=drv_after.get("operation_id"),
                   ons_before=ons, ons_after={o["name"]: o["ons"] for o in view_after["outputs"]},
                   debug_mode=debug.get("mode"))
    finally:
        outputs_off(live)
        write_field(live, address, "records.position.speed", before, index=1)
    return out


def declare_group(live):
    """group set 1 2 4 with the member references revoked. The return moves select
    each drive in turn, which ends the declaration's binding: declare it per trial."""
    live.checked("group-set", host_args=tuple(str(a) for a in DRIVES), timeout_s=max(live.timeout, 10))
    for address in DRIVES:
        live.call("group-reference", host_args=(str(address), "revoke"))


def run_group(live, records_order, trials, hook=None):
    """P9/P10 into ``trials`` (kept if a later trial raises): drives 1, 2, 4 as one
    group, one relative record per trial for every member, each member returned
    to its start by a serial absolute move."""
    for n in records_order:
        declare_group(live)
        trial = pt_trial(live, n, 0, DRIVES, group=True, hook=hook, window_ms=12000)
        trial["verdicts"] = {a: run_verdict(dict(trial, expected_change=(trial.get("expected") or {}).get(a),
                                                 result=(trial.get("results") or {}).get(a))) for a in DRIVES}
        trials.append(trial)
        if hook is not None:
            trial["verdict"] = stop_verdict(trial, DRIVES)
        if trial.get("continued_motion"):
            raise probe.BenchError("motion continued after a group PT run; prepared stop sent")
        if not trial.get("refused"):
            live.call("group-clear")
            trial["returns"] = {a: return_to(live, a, trial["start"][a]).get("position") for a in DRIVES
                                if (trial.get("start") or {}).get(a) is not None}
    return trials


def run_absolute(live, address):
    """P2r: an absolute PT arm refuses before any frame or trigger pulse."""
    records.use_drive(live.console, address, timeout_s=live.timeout)
    view = live.view()
    ons = {o["name"]: o["ons"] for o in view["outputs"]}
    drv = live.checked("drv")
    reply = live.call("arm-segment", host_args=(TRIGGER_TERMINAL, "absolute", "1"))
    drv_after = live.checked("drv")
    after = live.view()
    return {"reply": {k: reply.get(k) for k in ("ok", "result", "reason", "bus_traffic", "operation_id")},
            "latest_before": drv.get("operation_id"), "latest_after": drv_after.get("operation_id"),
            "ons_before": ons, "ons_after": {o["name"]: o["ons"] for o in after["outputs"]}}


def run_regression(live, address, record):
    """G1: one record arm and trigger, then a trigger refused for a short PIN hold."""
    out = {}
    trial = pt_trial(live, record, 0, [address])
    trial["expected_change"] = (trial.get("expected") or {}).get(address)
    trial["verdict"] = run_verdict(dict(trial, result=(trial.get("results") or {}).get(address)))
    out["run"] = trial
    if trial.get("start", {}).get(address) is not None and not trial.get("refused"):
        trial["return"] = return_to(live, address, trial["start"][address])
    headroom(live)
    select_record(live, record, [address])
    arm_reads(live, address, record)
    reply = live.call("arm-segment", host_args=(TRIGGER_TERMINAL, "relative", str(record)))
    out["arm"] = {k: reply.get(k) for k in ("ok", "result", "reason")}
    if not reply.get("ok"):
        return out
    session = reply["session"]["operation_id"]
    try:
        view = records._bench_view(live.checked("bench", host_args=()))
        out["ons_before"] = view["outputs"][TRIGGER_OUTPUT]["ons"]
        # The PIN0 hold now ends 2 s from here: inside the interlock reads, before 3000 ms + 50 ms.
        records.bench_renew(live.console, PIN_OUTPUTS[0], 2000, view["outputs"][PIN_OUTPUTS[0]]["on_us"], timeout_s=live.timeout)
        trigger = live.call("arm-trigger", host_args=(str(session), TRIGGER_OUTPUT, "3000"))
        decided = starts.wait_phase(live, session, lambda s: s["phase"] != "triggering", 5.0)
        isolation = decided.get("isolation") or {}
        out["trigger"] = {"ok": trigger.get("ok"), "admitted": isolation.get("admitted"), "row": isolation.get("row"),
                          "reason": isolation.get("reason"), "source": (decided.get("source") or {}).get("state")}
        out["ons_after"] = records._bench_view(live.checked("bench", host_args=()))["outputs"][TRIGGER_OUTPUT]["ons"]
    finally:
        out["finish"] = starts.finish_session(live, session)
        outputs_off(live)
        moving, _ = starts.settle_stopped(live, [address])
        out["continued_motion"] = moving
    return out


def run_cases(live, args, cases):
    detail = {"cases": {}, "address": args.address}
    live.partial = detail["cases"]
    live.record["input_agreement"] = records.check_input_agreement(live.console, timeout_s=live.timeout)
    for cid in cases:
        case = CASES[cid]
        out = detail["cases"][cid] = {"trials": []}
        kind = case["kind"]
        if kind == "w0a":
            for address in (args.drives or [args.address]):
                trial = {}
                out["trials"].append(trial)
                w0a(live, address, trial)
        elif kind == "table":
            setup_table(live, args.address, case["mode"], table=(case.get("tables") or {}).get(args.address),
                        sentinel=(case.get("sentinels") or {}).get(args.address, 100))
            try:
                if case["mode"] == 1:
                    out["approach"] = move_near_zero(live, [args.address])
                run_table(live, args.address, cid, out["trials"])
            finally:
                restore_layout(live, args.address)
        elif kind == "sentinel":
            out["trials"] = sentinel_trials(case, detail)
        elif kind == "held":
            setup_table(live, args.address, 0)
            try:
                out["trials"] = [run_held(live, args.address, case["record"], case["width_ms"])]
            finally:
                restore_layout(live, args.address)
        elif kind == "stop":
            setup_table(live, args.address, 0)
            try:
                for policy in ("normal", "fast"):
                    t = pt_trial(live, case["record"], 0, [args.address], hook=stop_hook(policy, 1.2, [args.address], False))
                    t["verdict"] = stop_verdict(t, [args.address])
                    out["trials"].append(t)
                    if t.get("start", {}).get(args.address) is not None:
                        t["return"] = return_to(live, args.address, t["start"][args.address])
            finally:
                restore_layout(live, args.address)
        elif kind in ("group", "group-stop"):
            for address in DRIVES:
                setup_table(live, address, 0, table=(case.get("tables") or {}).get(address),
                            sentinel=(case.get("sentinels") or {}).get(address, 100))
            try:
                if kind == "group":
                    run_group(live, range(1, 9), out["trials"])
                else:
                    run_group(live, [case["record"]], out["trials"], hook=stop_hook("fast", 0.6, DRIVES, True))
            finally:
                live.call("group-clear")
                for address in DRIVES:
                    restore_layout(live, address)
        elif kind == "absolute":
            out["trials"] = [run_absolute(live, args.address)]
        elif kind == "deadman":
            for address in (args.drives or [args.address]):
                trial = {}
                out["trials"].append(trial)
                run_deadman(live, address, trial)
        elif kind == "signed":
            for address in (args.drives or [args.address]):
                trial = {}
                out["trials"].append(trial)
                prior = [t for t in (detail["cases"].get("W0b") or {}).get("trials", []) if t.get("address") == address]
                if cid == "W0c" and prior and (prior[0].get("verdict") or ("FAIL",))[0] != "PASS":
                    trial.update(address=address, skipped="W0b did not pass on this drive")
                    continue
                run_signed(live, address, trial, *case["record1"])
        elif kind == "regression":
            setup_table(live, args.address, 0)
            try:
                out["trials"] = [run_regression(live, args.address, case["record"])]
            finally:
                restore_layout(live, args.address)
        elif kind == "ceiling":
            setup_table(live, args.address, 0)
            try:
                out["trials"] = [run_ceiling(live, args.address)]
            finally:
                restore_layout(live, args.address)
        else:
            out["note"] = "NOT RUN in this prompt"
    return detail


def sentinel_trials(case, detail):
    return [dict(t, source=c, sentinels=CASES[c].get("sentinels") or {}) for c in case["sources"]
            for t in (detail["cases"].get(c) or {}).get("trials", [])]


def table_problem(cid, trials, address):
    """Require one observation per planned record and member before awarding table credit."""
    case = CASES[cid]
    order = list(range(1, 9)) + ([case["repeat"]] if "repeat" in case else [])
    if [t.get("record") for t in trials] != order:
        return "%s incomplete record sequence" % cid
    for index, trial in enumerate(trials):
        problem = table_trial_problem(cid, trial, address, index)
        if problem:
            return problem
    return None


def fresh_trigger_row(row, member, on):
    """Recheck the owner's read order and 1000 ms limit at the recorded ON."""
    if not row.get("io_known") or not row.get("state_known"):
        return False
    names = ("stored", "io", "state") if member else ("io", "state")
    previous = 0
    for name in names:
        started = row.get(name + "_started_us")
        if not started or started < previous or not 0 <= on - started <= 1000000:
            return False
        if row.get(name + "_age_us") != on - started:
            return False
        previous = started
    return previous <= (row.get("state_reply_us") or 0) <= on


def table_source_matches(t, session):
    """Tie the selected record to one completed controller pulse."""
    source = session.get("source") or {}
    selection = t.get("selection") or {}
    on = t["on_us"]
    change = selection.get("last_change_us")
    changes = selection.get("changed")
    armed = session.get("armed_us") or 0
    # Each table trial starts with all selectors off.
    pins = [pin for pin, active in pin_levels(t["record"]).items() if active]
    if not isinstance(changes, list) or [c.get("output") for c in changes] != pins:
        return False
    previous = 0
    for event in changes:
        at = event.get("at_us") or 0
        if event.get("on") is not True or not previous < at <= armed:
            return False
        previous = at
    if changes:
        if change != previous or change > on - SETTLE_S * 1e6:
            return False
    elif change is not None:
        return False
    return (bool(t.get("session_id")) and session.get("operation_id") == t["session_id"]
            and session.get("kind") == "segment" and session.get("terminal") == TRIGGER_TERMINAL
            and session.get("group") == (len(t["members"]) > 1) and 0 < armed < on
            and session.get("phase") == "done" and session.get("mode") == "relative"
            and selection.get("record") == t["record"]
            and source.get("triggered") and source.get("state") == "hold_elapsed"
            and source.get("output") == TRIGGER_OUTPUT and source.get("width_ms") == TRIGGER_WIDTH_MS
            and source.get("on_us") == on and (source.get("off_us") or 0) >= on + TRIGGER_WIDTH_MS * 1000)


def table_result_matches(r, source, expected):
    """First standstill and subsequent feedback are separate observations."""
    on, end = source["on_us"], r.get("last_reply_us") or 0
    completed = r.get("completed_us") or 0
    first, final = r.get("completed_change"), r.get("position_change")
    if (r.get("on_us") != on or r.get("off_us") != source["off_us"] or source["off_us"] > end
            or not r.get("known") or not r.get("expected_known") or r.get("effect") != "displacement"
            or not r.get("change_observed") or r.get("stop_requested") is not False
            or r.get("state") != "succeeded" or not r.get("position_known") or r.get("expected_change") != expected
            or r.get("completion") != "finite_stopped" or not on < completed <= end
            or first is None or abs(first - expected) > ENDPOINT_TOLERANCE
            or not r.get("arrived") or not on <= (r.get("arrived_us") or 0) <= end):
        return False
    if r.get("settled"):
        return r.get("further") == "not_excluded" and completed <= (r.get("settled_us") or 0) <= end
    return (r.get("settled") is False and r.get("settled_us") == 0
            and r.get("further") == "none_seen" and final == first)


def table_trial_problem(cid, t, address, index):
    """Validate a table observation before a serial return or another trigger."""
    case = CASES[cid]
    members = list(DRIVES) if case["kind"] == "group" else [address]
    n = t["record"]
    if t.get("mode") != case["mode"] or bool(t.get("repeat")) != (index == 8):
        return "%s record %d wrong mode or repeat" % (cid, n)
    if t.get("members") != members or t.get("continued_motion") or t.get("refused"):
        return "%s record %d missing member, continued motion or refusal" % (cid, n)
    session = t.get("session") or {}
    isolation = session.get("isolation") or {}
    rows = isolation.get("rows") or []
    if (not (t.get("trigger") or {}).get("ok") or not t.get("on_us") or not isolation.get("admitted")
            or len(rows) != len(DRIVES) or {m.get("address") for m in rows if m.get("admit")} != set(DRIVES)):
        return "%s record %d missing trigger or peer checks" % (cid, n)
    if case["mode"] == 0:
        armed = t.get("armed") or []
        observed = session.get("members") or []
        if n != index + 1 or not table_source_matches(t, session):
            return "%s record %d inconsistent selection or trigger pulse" % (cid, n)
        if any(len(group) != len(members) or {x.get("address") for x in group} != set(members)
               for group in (armed, observed)):
            return "%s record %d missing armed member" % (cid, n)
        previous = session["armed_us"]
        for m in rows:
            member = m["address"] in members
            state = m.get("state") or []
            # Shared X0..3. Only IN_POSITION and HOMING_COMPLETE may be set at rest.
            if (m.get("member") != member or not fresh_trigger_row(m, member, t["on_us"])
                    or m["io_started_us"] < previous
                    or (member and m["stored_started_us"] < session["armed_us"])
                    or len(state) != 7 or state[0] or state[1] & 0x7C or state[6]
                    or (state[2] & 15) != (n - 1) * 2
                    or (not member and m.get("io") != [0, 1, 2, 3, 0])):
                return "%s record %d drive %d invalid trigger row" % (cid, n, m["address"])
            previous = m["state_reply_us"]
    for a in members:
        r = (t.get("results") or {}).get(a) or {}
        expected = (t.get("expected") or {}).get(a)
        if case["mode"] == 0:
            row = case.get("tables", TABLES).get(a)
            final = next(x for x in observed if x["address"] == a)
            if (not row or expected != row["step"] * n or final.get("result") != r
                    or not table_result_matches(r, session["source"], expected)):
                return "%s record %d drive %s missing planned displacement or completion" % (cid, n, a)
            m = next(x for x in rows if x["address"] == a)
            arm = next(x for x in armed if x["address"] == a)
            level = (t["selection"].get("levels") or {}).get(a) or {}
            words = (t.get("record_words") or {}).get(a) or []
            state = m.get("state") or []
            start = (t.get("start") or {}).get(a)
            after = (t.get("after") or {}).get(a)
            if (level.get("record") != n or level.get("inputs") != state[2]
                    or arm.get("selector_terminals") != [1, 2, 3] or final.get("layout") != "pin3"
                    or final.get("function") != 12 or final.get("position_mode") != 0
                    or any(final.get(k) != v for k, v in arm.items())
                    or arm.get("record") != n or arm.get("record_words") != words or arm.get("record_target") != expected
                    or start is None or arm.get("expected_displacement") != expected
                    or arm.get("expected_endpoint") != start + expected
                    or arm.get("baseline_position") != start or not m.get("stored_known") or m.get("mode") != 0
                    or m.get("io") != [0, 12, 14, 15, 16]
                    or len(words) != 5 or words[0] != row["rpm"] or signed(words[3:]) != expected
                    or m.get("stored") != words[3:] + words[:3]
                    or signed(state[4:6]) != start):
                return "%s record %d drive %s missing or inconsistent trigger reread" % (cid, n, a)
            if after is None or abs(after - start - expected) > ENDPOINT_TOLERANCE:
                return "%s record %d drive %s missing or unexpected settled position" % (cid, n, a)
        status, why = run_verdict(dict(t, expected_change=expected, result=r))
        if status != "PASS":
            return "%s record %d drive %s: %s" % (cid, n, a, why)
    return None


def case_verdicts(run, cid, detail, error):
    case = CASES[cid]
    out = (detail.get("cases") or {}).get(cid)
    if case["kind"] == "not-run":
        for level in case["levels"]:
            run.verdict(cid, level, "NOT RUN", "no drive-side stop on a free terminal", ["pt.json"])
        return
    if not out or not out.get("trials"):
        for level in case["levels"]:
            run.verdict(cid, level, "NOT RUN", "not reached: %s" % (error or (out or {}).get("note") or "no trial"), ["pt.json"])
        return
    trials = out["trials"]
    kind = case["kind"]
    if kind == "w0a":
        values = [t.get("verdict") for t in trials]
        verdict = "PASS" if values and all(v == "PASS" for v in values) and len({t.get("order") for t in trials}) == 1 else \
            "FAIL" if "FAIL" in values else "indeterminate"
        run.verdict(cid, "drive-reported", verdict, "; ".join("drive %s delta %s order %s" % (
            t.get("address"), t.get("delta"), t.get("order")) for t in trials), ["pt.json"])
        return
    if kind == "signed":
        values = [("NOT RUN", t["skipped"]) if t.get("skipped") else
                  t.get("verdict") or ("FAIL", "not finished: %s" % (error or "no verdict")) for t in trials]
        verdict = "PASS" if all(v[0] == "PASS" for v in values) else \
            "FAIL" if any(v[0] == "FAIL" for v in values) else "NOT RUN"
        run.verdict(cid, "drive-reported", verdict, "; ".join("drive %s: %s" % (t.get("address"), v[1])
                                                              for t, v in zip(trials, values)), ["pt.json"])
        return
    if kind == "deadman":
        values = [t.get("verdict") or ("FAIL", "not finished: %s" % (error or "no verdict")) for t in trials]
        verdict = "PASS" if all(v[0] == "PASS" for v in values) else "FAIL"
        run.verdict(cid, "drive-reported", verdict, "; ".join("drive %s: %s" % (t.get("address"), v[1])
                                                              for t, v in zip(trials, values)), ["pt.json"])
        return
    if kind == "sentinel":
        bad = sentinel_moves(trials)
        if trials != sentinel_trials(case, detail):
            bad.append("sentinels do not match source trials")
        for source in case["sources"]:
            rows = [t for t in trials if t.get("source") == source]
            if rows or source in detail["cases"]:
                problem = table_problem(source, rows, detail.get("address"))
                if problem:
                    bad.append(problem)
        run.verdict(cid, "drive-reported", "FAIL" if bad else "PASS",
                    "; ".join(bad) if bad else "%d runs, no sentinel move" % len(trials), ["pt.json"])
        return
    if kind == "held":
        t = trials[0]
        run.verdict(cid, "drive-reported", "PASS" if not t.get("refused") and t.get("held", {}).get("outcome") else "FAIL",
                    "held 2000 ms: %s" % t.get("held"), ["pt.json"])
        return
    if kind in ("stop", "group-stop"):
        values = [t.get("verdict", ("FAIL", "no verdict")) for t in trials]
        verdict = "PASS" if all(v[0] == "PASS" for v in values) else "FAIL"
        notes = "; ".join("%s: %s" % ((t.get("stop_sent") or {}).get("policy"), v[1]) for t, v in zip(trials, values) if v[1])
        for level in case["levels"]:
            run.verdict(cid, level, verdict, notes or "%d stops" % len(trials), ["pt.json"])
        return
    if kind in ("table", "group"):
        problem = table_problem(cid, trials, detail.get("address"))
        run.verdict(cid, "drive-reported", "FAIL" if problem else "PASS",
                    problem or "%d records x %d drives" % (len(trials), len(trials[0]["members"])), ["pt.json"])
        return
    if kind == "regression":
        t = trials[0]
        run_v = (t.get("run") or {}).get("verdict", ("FAIL", "no run"))
        run.verdict(cid, "drive-reported", run_v[0], "record %d: %s" % (case["record"], run_v[1] or "ran its target"), ["pt.json"])
        tr = t.get("trigger") or {}
        ok = (tr.get("admitted") is False and tr.get("reason") == "a PIN output's hold ends before the trigger pulse and its margin"
              and t.get("ons_before") == t.get("ons_after") and not t.get("continued_motion"))
        run.verdict(cid, "sent", "PASS" if ok else "FAIL", "short PIN hold: %s; mosfet1 ons %s -> %s" % (
            tr, t.get("ons_before"), t.get("ons_after")), ["pt.json"])
        return
    if kind in ("ceiling", "absolute"):
        t = trials[0]
        reply = t.get("reply") or {}
        want = "record_rate_ceiling" if kind == "ceiling" else "pt_absolute_unresolved"
        ok = (reply.get("ok") is False and reply.get("reason") == want and reply.get("bus_traffic") is False
              and reply.get("operation_id") == 0 and t.get("latest_before") is not None
              and t["latest_before"] == t.get("latest_after") and t.get("ons_before", {}).get(TRIGGER_OUTPUT) is not None and
              t.get("ons_before", {}).get(TRIGGER_OUTPUT) == t.get("ons_after", {}).get(TRIGGER_OUTPUT))
        run.verdict(cid, "sent", "PASS" if ok else "FAIL", "arm %s %s; latest operation %s -> %s; mosfet1 ons %s -> %s" % (
            reply.get("result"), reply.get("reason"), t.get("latest_before"), t.get("latest_after"),
            t.get("ons_before", {}).get(TRIGGER_OUTPUT), t.get("ons_after", {}).get(TRIGGER_OUTPUT)), ["pt.json"])
        return
    values = [t.get("verdict", ("FAIL", "no verdict"))[0] for t in trials]
    notes = ["record %s: %s" % (t["record"], t.get("verdict", ("", ""))[1]) for t in trials if t.get("verdict", ("FAIL",))[0] != "PASS"]
    verdict = "PASS" if values and all(v == "PASS" for v in values) else "FAIL"
    for level in case["levels"]:
        run.verdict(cid, level, verdict, "; ".join(notes) if notes else "%d runs" % len(trials), ["pt.json"])


def plan(args, baseline, facts):
    """Scenario-record fields of one pt-segments run (bench step 1), before any port access."""
    cases = [{"id": c, "required": True, "assertion": CASES[c]["assertion"], "required_levels": list(CASES[c]["levels"])}
             for c in args.cases]
    refusal = "P2r: arm segment x0 absolute 1 must refuse without TX, operation or trigger ON"
    if list(args.cases) == ["P2r"]:
        commands = ["check declarations, I/O, config and idle state on 1, 2, 4",
                    "read trigger count and latest operation before and after arm segment x0 absolute 1",
                    "standard cleanup stops and ending reads on all drives"]
        return ([], records.restoration_plan(baseline, [], args.image_level, facts), cases, commands,
                {"trigger_count_change": 0}, {"sent": refusal}, [])
    drives = sorted(set(args.drives or []) | {args.address} | (set(DRIVES) if {"P9", "P10", "P9s"} & set(args.cases) else set()))
    write_list, left = [], []
    for address in drives:
        for terminal in records.TERMINALS:
            write_list.append({"drive": address, "key": "io." + terminal, "index": None, "candidate": LAYOUT[terminal]})
        if {"B1", "W0b", "W0c"} & set(args.cases):
            write_list.append({"drive": address, "key": "io.input-polarity", "index": None,
                               "candidate": POLARITY["pt2-deadman"]})
        write_list.append({"drive": address, "key": "drive.position-mode", "index": None, "candidate": 1})
        for n in range(1, 17):
            write_list.append({"drive": address, "key": "records.position.speed", "index": n, "candidate": 15})
            target = {"drive": address, "key": "records.position.target", "index": n, "candidate": [0, 100]}
            if int(args.image_level) >= 13:
                write_list.append(target)
            else:
                left.append(dict(target, storage="RAM", reason="W0 words through the experiment builder (D4/D10, AGENTS "
                                 "exception for 13 W0); restored after the promotion by the promoted setter, or by the "
                                 "experiment baseline candidate [0,5000] if W0 fails"))
        for key in ("profile.acceleration", "profile.deceleration", "profile.speed", "profile.target"):
            write_list.append({"drive": address, "key": key, "index": None, "candidate": 0})
    restoration = records.restoration_plan(baseline, write_list, args.image_level, facts)
    commands = ["io read, read config, read state of 1, 2, 4 (baseline I/O words required)",
                "W0 image: driver experiment pair FIRST W0 W1 per record (X0 not 12), segment position N set speed V",
                "production image: segment position N set target V (promoted, order 0; signed since wired bench 21), speed, driver set "
                "position-mode, io set x1 14 / x2 15 / x0 12 / x3 16 with ASSIGN facts, each read back",
                "per trial: selection-consequence check over records 1-16; interlocked bench on of the PIN outputs (named "
                "selection members); 60 ms; read state shows the PIN levels; driver read, read config, segment position N "
                "read, read state, io qualification install x0..x3 finite-move; arm segment x0 MODE N [group]; arm trigger "
                "ID mosfet1 50; arm inspect loop with the path guard (W0) -> stop fast; bench off; settle",
                "B1 pt2-deadman: io set input-polarity 8 (X3 = 0), interlocked bench on mosfet2, io set x3 5 (recorded "
                "mapping), x1 14, x2 15, x0 12; arm segment x0 relative 1 pt2-deadman; renewals until 0.5 s, then the "
                "lapse asserts the stop; restore X3 with mosfet2 on, polarity last",
                "W0b/W0c pt2-deadman (signed candidate image, base commit and patch hash in the commit field): record 1 "
                "= -200 at 60 rpm, then -70000 at 300 rpm, segment position 1 set target V (FC10 [0xFFFF,0xFF38], "
                "[0xFFFE,0xEE90]); the dead-man renewed for the whole run; the signed path guard -> stop fast",
                "P11/P9s (promoted signed image): drive 1 -400*N at 60 rpm (P11), or +400*N, drive 2 -400*N at 90 rpm "
                "and drive 4 +300*N (P9s); records 9-16 = -1500 (1, 4) or +1500 (2) at 15 rpm as sentinels (P3s)",
                "relative runs: serial absolute move back to the trial start (300 rpm)",
                "restoration: layout back (x0 first), then the plan: records, position mode, profile words"]
    bounds = {"subdivision": SUBDIVISION, "record_rpm_max": MAX_RPM, "relative_bound": REL_BOUND, "absolute_bound": ABS_BOUND,
              "w0_guard": W0_GUARD, "w0_path_lag_s": PATH_LAG_S, "settle_s": SETTLE_S, "trigger_width_ms": TRIGGER_WIDTH_MS,
              "b1": {"target": B1_TARGET, "rpm": B1_RPM, "lapse_s": B1_LAPSE_S, "deadman_hold_ms": velocity.DEADMAN_HOLD_MS,
                     "exposure": "the dead-man stops the drive when renewals stop (harness, link or controller failure)"},
              "signed": {c: {"target": CASES[c]["record1"][0], "rpm": CASES[c]["record1"][1], "guard": W0_GUARD,
                             "bounds_record1": list(signed_bounds(CASES[c]["record1"][0])[1])} for c in ("W0b", "W0c")},
              "exposure": "the path guard and every stop run in the harness: if the harness, link or controller fails, a "
                          "W0a run continues to its own end (+65536 at 300 rpm, about 13.2 s; or the swapped +1) and a "
                          "table run to its record's end (at most 3200 increments); D11"}
    expected = {"drive-reported": "session samples (position change, RUNNING, completion, further start) per member and run",
                "controller-timestamped": "PIN and trigger GPIO times, stop request and output-off times",
                "sent": "P12: no operation and no trigger ON after the refused arm"}
    if "P2r" in args.cases:
        commands.append(refusal)
        expected["sent"] = refusal + (". " + expected["sent"] if "P12" in args.cases else "")
    return write_list, restoration, cases, commands, bounds, expected, left
