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
import bench_clock as time
from contextlib import contextmanager

import bench_pt_settings as settings

import bench_group
import bench_input_starts as starts
import bench_probe as probe
from bench_pt_stop import current_group, prepared_stop, request_stop, reset_stops, stop_and_verify, stop_confirmed, verify_stopped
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
    "P4": dict(kind="comparison", levels=["drive-reported"], assertion="synthetic stable and changed PIN2 controls"),
    "P6": dict(kind="comparison", levels=["drive-reported"], assertion="single start and simulated second edge only"),
    "P7": dict(kind="comparison", levels=["drive-reported"], assertion="synthetic START readback and return by slot"),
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
COMPARISONS = ("P4", "P6", "P7")


def comparison_order(cid):
    if cid == "P4":
        return [(n, 0) for n in (1, 5, 5, 1)]
    if cid == "P6":
        return [(8, 0)]
    if cid == "P7":
        return [(1, 0), (1, 0)] + [(n, w) for n in range(2, 9) for w in (0, 60, 180, 180, 60, 0)]
    raise ValueError("unknown PT comparison")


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


def comparison_table(cid, address, position, stop_margin):
    """Offline P4/P6/P7 controls. Budget the worst unintended selection before a return."""
    if cid not in ("P4", "P6", "P7") or type(address) is not int or address != (4 if cid == "P7" else 1):
        raise probe.BenchError("comparison belongs to a different case or member")
    if (type(position) is not int or abs(position) + REL_BOUND > 0x0FFFFFFF
            or type(stop_margin) is not int or stop_margin <= 0):
        raise probe.BenchError("missing PT reference or stopping margin")
    table = {}
    for slot in range(1, 17):
        if slot > 8:
            target, rpm, ramp = 100, W0_OTHER_RPM, 100
        elif cid == "P7":
            target, rpm, ramp = 3000, 300, 500
        else:
            target, rpm, ramp = 200 * slot, 60, 100
        table[slot] = [rpm, ramp, ramp, 0, target]
    distance = max(signed(words[3:]) for words in table.values()) * (2 if cid == "P6" else 1)
    if distance + stop_margin > REL_BOUND:
        raise probe.BenchError("PT comparison exceeds travel including stop")
    return table


def selector_timing(setup_us, hold_after_off_us, change, trigger, release):
    """P4 fixture waits and contact intervals in microseconds, including filter uncertainty."""
    if (type(setup_us) is not int or setup_us < int(SETTLE_S * 1e6)
            or type(hold_after_off_us) is not int or hold_after_off_us < 50000):
        return "FAIL"
    if not all(_interval(pair) for pair in (change, trigger, release)):
        return "indeterminate"
    if trigger[1] - change[0] < 5000 or release[1] - trigger[0] < 5000:
        return "FAIL"
    if trigger[0] - change[1] < 5000 or release[0] - trigger[1] < 5000:
        return "indeterminate"
    return "PASS"


def _interval(pair):
    return (isinstance(pair, (list, tuple)) and len(pair) == 2 and
            all(type(t) is int for t in pair) and 0 <= pair[0] <= pair[1])


def simulated_second_edge(off_us, running, edge, watch_us, delta, episodes, stopped):
    """P6 simulated observations only. An uninterrupted run cannot prove a restart."""
    if (type(off_us) is not int or off_us < 0 or not _interval(running) or not _interval(edge)
            or not max(off_us, running[0]) < edge[0] <= edge[1] < running[1]
            or type(watch_us) is not int or watch_us < 2000000 or type(delta) is not int
            or type(episodes) is not int or episodes < 1 or stopped is not True):
        return "indeterminate"
    if episodes == 2 and abs(delta - 3200) <= ENDPOINT_TOLERANCE:
        return "queued"
    if episodes == 1 and abs(delta - 1600) <= ENDPOINT_TOLERANCE:
        return "no further start observed"
    if episodes == 1 and 0 < delta < 1600 - ENDPOINT_TOLERANCE:
        return "stopped short"
    return "indeterminate"


def start_speed_intervals(slot, rows, measure):
    """P7 compare uncertainty bounds across both orders for one slot and one metric."""
    if (type(slot) is not int or not 1 <= slot <= 8 or measure not in ("on_to_running", "duration")
            or not isinstance(rows, list) or not all(isinstance(row, dict) for row in rows)):
        return "FAIL"
    order = [0, 0] if slot == 1 else [0, 60, 180, 180, 60, 0]
    if [row.get("word") for row in rows] != order:
        return "FAIL"
    original = rows[0].get("original")
    if type(original) is not int or not 0 <= original <= 180 or slot == 1 and original != 0:
        return "FAIL"
    previous = 0
    for row in rows:
        operation = row.get("operation_id")
        if (any(type(row.get(k)) is not int for k in ("address", "slot", "word", "readback", "original", "ending"))
                or row["address"] != 4 or row["slot"] != slot or row["readback"] != row["word"]
                or row["original"] != original or row["ending"] != original or row.get("restored") is not True
                or type(operation) is not int or operation <= previous
                or type(row.get("written")) is not bool
                or slot == 1 and row["written"]
                or row["word"] != original and not row["written"]):
            return "FAIL"
        previous = operation
    for row in rows:
        if (any(type(row.get(k)) is not int for k in ("lost_edges", "y0_function", "transitions"))
                or row["lost_edges"] != 0 or row.get("running_bracketed") is not True
                or row.get("y0_function") != 2 or row.get("aux1_inverted") is not True
                or row.get("transitions") != 2
                or not _interval(row.get(measure))):
            return "indeterminate"
    if slot == 1:
        return "read-only control"
    ranges = []
    for word in (0, 60, 180):
        first, second = [r[measure] for r in rows if r["word"] == word]
        ranges.append((min(first[0], second[0]), max(first[1], second[1])))
    if all(a[1] < b[0] for a, b in zip(ranges, ranges[1:])):
        return "increasing"
    if all(a[0] > b[1] for a, b in zip(ranges, ranges[1:])):
        return "decreasing"
    ordered = sorted(ranges)
    return "non-monotone" if all(a[1] < b[0] for a, b in zip(ordered, ordered[1:])) else "indeterminate"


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


def observed_run(result, outcome="attributed"):
    """Keep the terminal separate from earlier RUNNING and first standstill samples."""
    return (result.get("state") == "succeeded" and result.get("outcome") == outcome and
            result.get("execution") == "observed" and result.get("start") == "observed" and
            result.get("running_observed") and result.get("position_known") and
            result.get("completion") == "finite_stopped" and result.get("missing") == [] and
            result.get("further") in ("none_seen", "not_excluded"))


def deadman_verdict(trial, address) -> tuple:
    """B1: the lapse ended the run (stop input seen after the ON, FINITE_STOPPED),
    short of the target, with no further start and no motion after the session."""
    if trial.get("refused"):
        return "FAIL", "refused: %s" % trial["refused"]
    r = (trial.get("results") or {}).get(address) or {}
    change, expected = r.get("position_change"), (trial.get("expected") or {}).get(address)
    problems = []
    if (trial.get("lapse") or {}).get("lapse_at_s") != B1_LAPSE_S:
        problems.append("no lapse")
    if (not trial.get("on_us") or not r.get("stop_input_observed") or not r.get("stop_input_us")
            or r["stop_input_us"] < trial["on_us"] + B1_LAPSE_S * 1e6
            or (r.get("completed_us") is not None and r["stop_input_us"] > r["completed_us"])):
        problems.append("stop input missing between lapse and standstill (%s at %s)" %
                        (r.get("stop_input_observed"), r.get("stop_input_us")))
    if not observed_run(r):
        problems.append("terminal %s with completion %s" % (r.get("outcome"), r.get("completion")))
    if change is None or expected != B1_TARGET or not 0 < change < expected - ENDPOINT_TOLERANCE:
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
    if not observed_run(r):
        problems.append("outcome %s running %s" % (r.get("outcome"), r.get("running_observed")))
    if r.get("stop_input_observed") is not False:
        problems.append("dead-man input active or unknown at %s" % r.get("stop_input_us"))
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
        if getattr(args, "position_relation", None):
            self.facts[str(args.address)]["position_relation"] = args.position_relation
        self.pt_attempts = {}
        self.pt_case = self.pt_plan = self.pending_write = None
        self.pt_entries = []
        self.profile_unsettled = False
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


def write_field(live, address, key, value, index=None, mappings=None):
    return settings.write(live, address, key, value, index, mappings)


def _layout_write(live, key, value, **kwargs):
    return write_field(live, live.address, key, value, **kwargs)


def read_records(live, address) -> dict:
    """segment position 1..16 read; returns record -> raw words (speed, acc, dec, hi, lo)."""
    out = {}
    for n in range(1, 17):
        reply = live.checked("segment", driver_args=("position", str(n), "read"), address=address)
        settings.receipt(live, address, reply)
        if reply.get("segment_index") != n:
            raise probe.BenchError("wrong PT record in table read")
        out[n] = list(reply["observation"]["raw"][:5])
    live.tables[address] = out
    return out


def promoted_target(live, address, n, value):
    write_field(live, address, "records.position.target", [(value >> 16) & 0xFFFF, value & 0xFFFF], index=n)


def io_words(live, address) -> list:
    return list(live.checked("io", driver_args=("read",), address=address)["observation"]["raw"])


def assign_layout(live, address):
    """Set the selector functions before assigning X0 as the trigger."""
    words = io_words(live, address)
    for terminal in ("x1", "x2", "x3", "x0"):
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
    velocity.set_layout(live, "pt2-deadman", write=_layout_write)
    problem = layout_problem(io_words(live, address), "pt2-deadman")
    if problem:
        raise probe.BenchError("drive %d after assignment: %s" % (address, problem))


def restore_layout(live, address):
    """Remove the trigger first. Release an inverted X3 under the dead-man, polarity last."""
    settings.require_known(live)
    layouts = live.pt_case.setdefault("layouts", {})
    original = live.pt_case["before"][address]["reads"]["io"]["raw"]
    words = io_words(live, address)
    if address in layouts:
        if not layouts[address] or words != original:
            raise probe.BenchError("PT layout inverse unconfirmed or changed")
        return
    layouts[address] = False
    if words[0] or words[4] == 5:
        live.address = address
        velocity.restore_layout(live, write=_layout_write)
    else:
        for terminal in ("x0", "x3", "x1", "x2"):
            index = 1 + records.TERMINALS.index(terminal)
            if words[index] != original[index]:
                write_field(live, address, "io." + terminal, original[index])
    live.record["input_agreement"] = records.check_input_agreement(live.console, timeout_s=live.timeout)
    if io_words(live, address) != original or live.record["input_agreement"]["verdict"] != "PASS":
        raise probe.BenchError("PT layout not restored")
    layouts[address] = True
    live.record["selection"] = dict(SELECTION)


def outputs_off(live):
    live.checked("bench", host_args=("off",))
    active = {o["name"]: o["active"] for o in live.view()["outputs"]}
    if any(active.get(name) is not False for name in probe.BENCH_OUTPUTS):
        raise probe.BenchError("PT outputs not confirmed off")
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
    Returns the record words, feedback position and selected record read ID."""
    def check(reply):
        return settings.receipt(live, address, reply, selected=not group)

    if not group:
        settings.select(live, address)
    driver = live.checked("driver", driver_args=("read",), address=address)
    check(driver)
    if driver["observation"]["raw"][6] != 0:
        raise probe.BenchError("PT relative mode changed before arm")
    if not group:
        check(live.checked("read-config", address=address))
    segment = live.checked("segment", driver_args=("position", str(record), "read"), address=address)
    source = check(segment)
    state = live.checked("read-state", address=address)
    check(state)
    s = stops.sample(state)
    if (segment.get("segment_index") != record or not s or stops.position(s) is None
            or not probe.drive_reported_stopped(state)):
        raise probe.BenchError("wrong PT record or missing stationary position before arm")
    words = segment["observation"]["raw"][:5]
    live.samples.append(s)
    for i, terminal in enumerate(records.TERMINALS):
        inverted = (POLARITY[layout] >> i) & 1
        tokens = (("member",) if group else ()) + (str(address), terminal, str(LAYOUTS[layout][terminal]), str(inverted),
                                                   "finite-move", "recorded" if inverted else "unknown", "triggers-inhibited")
        live.checked("io-qualification-install", host_args=tokens)
    return list(words), stops.position(s), source


def check_arm(reply, trial, record, reads, positions, sources, layout):
    """Keep the session for cleanup before checking whether it can be triggered."""
    session = reply["session"]
    operation = trial["session_id"] = session["operation_id"]
    fields = ("address", "function", "position_mode", "layout", "record", "record_operation_id", "record_words",
              "record_target", "expected_displacement", "expected_endpoint", "baseline_position", "selector_terminals")
    armed = trial["armed"] = [{k: m.get(k) for k in fields} for m in session.get("members", [])]
    if (not operation or operation <= max(sources.values()) or operation != reply.get("operation_id")
            or session.get("phase") != "armed"
            or session.get("kind") != "segment" or session.get("terminal") != TRIGGER_TERMINAL
            or session.get("mode") != "relative" or session.get("group") != (len(reads) > 1)
            or [m["address"] for m in armed] != list(reads)):
        raise probe.BenchError("unexpected PT arm session or members")
    for m in armed:
        a = m["address"]
        target = signed(reads[a][3:5])
        if (m["function"] != 12 or m["position_mode"] != 0 or m["layout"] != layout
                or m["selector_terminals"] != ([1, 2, 3] if layout == "pin3" else [1, 2, 0])
                or m["record"] != record or m["record_operation_id"] != sources[a] or m["record_words"] != reads[a]
                or m["record_target"] != target or m["expected_displacement"] != target
                or m["baseline_position"] != positions[a] or m["expected_endpoint"] != positions[a] + target):
            raise probe.BenchError("drive %d armed a different PT record or endpoint" % a)
    return operation


# Wired bench 21 (2026-12-10_wb21_w0bc2): W0b on drives 1, 2 and 4 in one
# session exhausted the 20000-record session evidence while restoring the third
# table. Measured: writing a 16-record table took about 4500 records and its
# restoration up to 240 records per field; B1 used 10323 records on one drive
# and 18648 on two. The B1/W0b/W0c drive loop runs only when it fits.
DRIVE_TABLE_RECORDS = 12000  # One drive's table write and restoration.
DRIVE_TRIAL_RECORDS = 1500   # One trial, the layout restore and the return.
RECORD_BYTES = 700           # About 600 bytes per session record were measured.


def case_records(cid, members):
    """Include each full setup, the observations and the independent inverse."""
    kind = CASES[cid]["kind"]
    if kind == "sentinel":
        return 0
    if kind == "absolute":
        return DRIVE_TRIAL_RECORDS
    trials = 9 if cid == "P2" else 8 if kind in ("table", "group") else 2 if cid in ("P8", "G1") else 1
    if cid in COMPARISONS:
        trials = len(comparison_order(cid))
    return members * (DRIVE_TABLE_RECORDS + trials * DRIVE_TRIAL_RECORDS)


def evidence_problem(args) -> str | None:
    drives = len(set(args.drives or [args.address]))
    need = sum(case_records(c, len(DRIVES) if c in ("P9", "P9s", "P10") else drives) for c in args.cases)
    if need > args.evidence_records or need * RECORD_BYTES > args.evidence_mib * 1024 * 1024:
        return ("%s needs about %d evidence records (%.1f MiB); the limits are %d records and %d MiB: "
                "run fewer drives or cases per session or raise --evidence-records/--evidence-mib" %
                ("/".join(args.cases), need, need * RECORD_BYTES / 1048576, args.evidence_records, args.evidence_mib))
    return None


headroom = bench_switch.require_headroom


def _finish_trial(live, trial, members, group):
    """Release the session and verify rest without starting another stop sequence."""
    if not live.console.synchronized:
        raise probe.BenchError("lost PT framing, outputs and session unresolved")
    try:
        if trial.get("session_id"):
            trial["finish"] = starts.finish_session(live, trial["session_id"])
            if not trial["finish"]["release"]:
                raise probe.BenchError("PT session release refused")
    finally:
        if live.console.synchronized:
            outputs_off(live)
    if live.stop_unconfirmed:
        raise probe.BenchError("PT stop unconfirmed")
    first = trial["after"] = {}
    for address in members:
        sample = live.read_state(address)
        if not sample or sample.get("address") != address or sample.get("alarm"):
            raise probe.BenchError("invalid post-PT state on drive %d" % address)
        if stops.moving(sample):
            trial.setdefault("continued_motion", []).append(address)
            prepared_stop(live, members, group)
        first[address] = stops.position(sample)
    reads = verify_stopped(live, members)
    for address in members:
        position = stops.position(records._blocks(reads[address][-1])[2])
        if address not in trial.get("continued_motion", []) and first[address] != position:
            raise probe.BenchError("PT feedback drift on drive %d" % address)


def _abort_trial(live, trial, members, group):
    if all(address in live.pt_attempts for address in members):
        return
    try:
        trial["exception_stop"] = prepared_stop(live, members, group)
    except BaseException as error:
        trial["stop_error"] = repr(error)


def pt_trial(live, record, mode, members, *, group=False, width_ms=TRIGGER_WIDTH_MS, bounds=None, guard=None,
             window_ms=10000, hook=None, poll_ms=50, layout="pin3", lapse_at_s=None):
    """One PT run of ``record`` on ``members``; returns the trial record.
    ``guard`` = (displacement, rpm) turns on the W0 path guard for the first member.
    ``layout`` pt2-deadman: the dead-man is renewed every loop pass, or lapses
    ``lapse_at_s`` after the trigger decision."""
    if live.stop_unconfirmed is True:
        raise probe.BenchError("prior PT stop unconfirmed")
    headroom(live)
    deadman = layout == "pt2-deadman"
    if deadman and live.deadman_on_us is None:
        raise probe.BenchError("pt2-deadman trial without the dead-man held")
    trial = getattr(live, "active_trial", None)
    if not isinstance(trial, dict):
        trial = {}
    trial.update(record=record, mode=mode, members=list(members), group=group, width_ms=width_ms, layout=layout)
    trial["selection"] = select_record(live, record, members, SELECTORS[layout])
    reads, positions, sources = {}, {}, {}
    if group:
        state = live.checked("group-read-state", timeout_s=max(live.timeout, 10))
        if not current_group(live.pt_case, state):
            raise probe.BenchError("PT group changed before arm")
    for address in members:
        reads[address], positions[address], sources[address] = arm_reads(live, address, record, group=group, layout=layout)
        table = live.tables[address]
        if reads[address] != table[record]:
            raise probe.BenchError("drive %d record %d changed before arm: %s -> %s" %
                                   (address, record, table[record], reads[address]))
        targets = {n: signed(w[3:5]) for n, w in table.items()}
        problem = selection_problem(targets, positions[address], mode, bounds or table_bounds(mode))
        if problem:
            trial["refused"] = "selection consequence on drive %d: %s" % (address, problem)
            return trial
    trial.update(record_words=reads, start=positions, record_sources=sources)
    tokens = [TRIGGER_TERMINAL, "absolute" if mode else "relative", str(record)] + (["group"] if group else []) + \
        ([layout] if layout != "pin3" else []) + ["poll-ms", str(poll_ms), "window-ms", str(window_ms)]
    reset_stops(live, members)
    trial["arm_attempted"] = True
    try:
        reply = live.call("arm-segment", host_args=tuple(tokens))
        if not reply.get("ok"):
            trial["refused"] = "arm %s %s (drive %s)" % (reply.get("result"), reply.get("reason"), reply.get("refused_address"))
            return trial
        session = check_arm(reply, trial, record, reads, positions, sources, layout)
        trial["expected"] = {m["address"]: m["expected_displacement"] for m in trial["armed"]}
        lapse = velocity.deadman_lapse_at(lapse_at_s) if deadman and lapse_at_s is not None else None
        live.view()
        if deadman:
            velocity.deadman_renew(live, 3000)  # Covers the trigger's interlock reads; the loop renews or lapses.
        trial["trigger_attempted"] = True
        trigger = live.call("arm-trigger", host_args=(str(session), TRIGGER_OUTPUT, str(width_ms)))
        trial["trigger"] = {k: trigger.get(k) for k in ("ok", "result", "reason")}
        decided = starts.wait_phase(live, session, lambda s: s["phase"] != "triggering", 5.0)
        isolation = decided.get("isolation") or {}
        trial["isolation"] = {"admitted": isolation.get("admitted"), "row": isolation.get("row"),
                              "reason": isolation.get("reason"),
                              "rows": [{k: r.get(k) for k in ("address", "member", "row", "reason", "io", "state")}
                                       for r in isolation.get("rows", [])]}
        if decided["phase"] == "triggering":
            raise probe.BenchError("PT trigger decision overdue")
        if not trigger.get("ok") or not isolation.get("admitted"):
            trial["refused"] = "trigger %s %s (%s %s)" % (trigger.get("result"), trigger.get("reason"),
                                                          isolation.get("row"), isolation.get("reason"))
            return trial
        on_us = (decided.get("source") or {}).get("on_us")
        trial["on_us"] = on_us
        if trial["selection"].get("last_change_us") and on_us:
            trial["pin_to_trigger_ms"] = round((on_us - trial["selection"]["last_change_us"]) / 1000.0, 1)
        began = time.monotonic()
        trial["timeline"] = []
        limit = window_ms / 1000.0 + 5.0
        while True:
            if deadman and lapse is None and live.deadman_on_us is not None:
                velocity.deadman_renew(live)
            s = starts.inspect(live, session)
            for m in s.get("members", []):
                r = m.get("result") or {}
                trial["timeline"].append({"address": m["address"], "change": r.get("position_change"),
                                          "request_us": r.get("last_request_us"), "reply_us": r.get("last_reply_us"),
                                          "outcome": r.get("outcome")})
                if guard and m["address"] == members[0] and r.get("known") and r.get("last_request_us", 0) >= on_us:
                    problem = guard_problem(r["position_change"], (r["last_request_us"] - on_us) / 1e6,
                                            (r["last_reply_us"] - on_us) / 1e6, guard[0], guard[1])
                    if problem:
                        trial["guard_stop"] = {"problem": problem, "at_s": round(time.monotonic() - began, 3)}
                        trial["guard_stop"]["stop"] = prepared_stop(live, members, group)
                        raise probe.BenchError("path guard: " + problem)
            if lapse is not None:
                lapse(live, time.monotonic() - began, trial)
            if hook is not None:
                hook(live, s, time.monotonic() - began, trial)
            if s["phase"] == "done":
                break
            if time.monotonic() - began > limit:
                raise probe.BenchError("PT observation overdue")
            time.sleep(0.12)
        final = starts.inspect(live, session)
        trial["session"] = final
        trial["results"] = {m["address"]: m.get("result") for m in final.get("members", [])}
    except BaseException as error:
        trial["error"] = repr(error)
        _abort_trial(live, trial, members, group)
        raise
    finally:
        try:
            _finish_trial(live, trial, members, group)
        except BaseException as error:
            trial["cleanup_error"] = repr(error)
            if "error" not in trial:
                _abort_trial(live, trial, members, group)
                raise
    return trial


def pin_profile(live, address, *, layout="pin3", returning=True):
    """Keep the original host read while the firmware changes from baseline to the return layout."""
    import bench_pt_return as back
    inputs = (live.baseline["drives"][str(address)]["reads"]["io"]["raw"][1:5]
              if layout == "baseline" else [LAYOUTS[layout][t] for t in records.TERMINALS])
    return back.pin_profile(live, address, inputs, returning, MAX_RPM)


def verify_profile(live, address):
    import bench_pt_return as back
    return back.verify_profile(live, address)


def return_to(live, address, target, rpm=MAX_RPM, *, expected_position=None,
              max_displacement=REL_BOUND + ENDPOINT_TOLERANCE):
    """One absolute return from the measured endpoint, including its same-drive inverse."""
    import bench_pt_return as back
    return back.return_to(live, address, target, rpm, expected_position, max_displacement)


# --------------------------------------------------------------------------
# Cases

def _case_fields(live, address, restored, reason=None):
    for entry in live.pt_entries:
        if entry["drive"] != address:
            continue
        original = records.baseline_field(live.baseline, address, entry["key"], entry.get("index"))["value"]
        live.run.field(entry, baseline=original, ending=original if restored else None,
                       restored=restored, uncertain=not restored, reason=reason)


def _cleanup_case(live):
    """Stop every outstanding member before any inverse. Never replay a failed attempt."""
    case = live.pt_case
    try:
        if live.console.synchronized:
            outputs_off(live)
    finally:
        stop_and_verify(live, DRIVES)
    settings.require_known(live)
    if live.group:
        live.checked("group-clear")
        live.group = False
    for address in case["addresses"]:
        settings.select(live, address)
        restore_layout(live, address)
        for step in live.pt_plan["steps"]:
            if step["drive"] == address and not step["key"].startswith(("io.", "profile.")):
                write_field(live, address, step["key"], settings.original(live, step), index=step["index"])
        settings.read_settings(live, address, case["after"].setdefault(address, {}))
        verify_profile(live, address)
        _case_fields(live, address, True)
        case["verified"].append(address)
    verify_stopped(live, DRIVES)
    outputs_off(live)
    case["restored"] = True


@contextmanager
def case_scope(live, cid, out, addresses):
    """Own setup, trial and cleanup, including partial setup and interruptions."""
    if live.run.hold_selection or live.pt_case is not None:
        raise probe.BenchError("prior PT cleanup incomplete")
    need = case_records(cid, len(addresses))
    problem = probe.headroom_problem(live.console, need * RECORD_BYTES, need, "PT setup through cleanup")
    if problem:
        raise probe.BenchError(problem)
    if live.pt_plan is None:
        live.pt_plan = live.run.scenario["restoration_plan"]
        live.pt_entries = live.run.scenario["write_list"]
    case = live.pt_case = dict(id=cid, addresses=list(addresses), before={}, after={}, writes=[],
                               started=False, verified=[], restored=False)
    out.setdefault("cleanup", []).append(case)
    live.run.hold_selection = True
    try:
        reset_stops(live, DRIVES)
        case["binding"] = live.checked("wiring")["generation"]
        verify_stopped(live, DRIVES, idle_inputs=True)
        for address in addresses:
            settings.select(live, address)
            settings.read_settings(live, address, case["before"].setdefault(address, {}))
            settings.validate_plan(live, address)
            layout = "baseline" if cid in ("B1", "W0b", "W0c") else "pin3"
            pin_profile(live, address, layout=layout, returning=cid != "P12")
        case["started"] = True
        yield
    except BaseException as error:
        case["error"] = repr(error)
        if not case["started"]:
            for address in addresses:
                _case_fields(live, address, False, case["error"])
        raise
    finally:
        if case["started"]:
            try:
                _cleanup_case(live)
            except BaseException as error:
                case["cleanup_error"] = repr(error)
                for address in addresses:
                    if address not in case["verified"]:
                        _case_fields(live, address, False, case["cleanup_error"])
                raise
            live.pt_case = None
            live.run.hold_selection = False


def setup_table(live, address, mode, layout="pin3", record1=None, table=None, sentinel=100, comparison=None):
    """D10 path tables: records 1-8 = step*N at the drive's speed (promoted setter);
    records 9-16 = ``sentinel`` at 15 rpm (W0's +100 by default; read and checked);
    0x0050; layout. ``record1`` = (target, rpm) replaces record 1's table row (B1);
    ``table`` replaces the drive's TABLES row (P11, P9s)."""
    settings.select(live, address)
    table = table or TABLES[address]
    before = read_records(live, address)
    source = live.pt_case["before"][address]["reads"]
    for n in range(1, 17):
        if before[n] != source["segment.position.%d" % n]["raw"]:
            raise probe.BenchError("drive %d record %d changed before setup" % (address, n))
    planned = {}
    for n in range(1, 17):
        target = table["step"] * n if n <= 8 else sentinel
        rpm = table["rpm"] if n <= 8 else W0_OTHER_RPM
        if n == 1 and record1:
            target, rpm = record1
        planned[n] = [rpm, *before[n][1:3], (target >> 16) & 0xFFFF, target & 0xFFFF]
        if comparison is not None:
            planned[n] = comparison[n]
            rpm = planned[n][0]
            target = signed(planned[n][3:])
            for i, ramp in enumerate(("acceleration", "deceleration"), 1):
                if before[n][i] != planned[n][i]:
                    write_field(live, address, "records.position." + ramp, planned[n][i], index=n)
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
    if live.record["input_agreement"]["verdict"] != "PASS":
        raise probe.BenchError("PT inputs disagree after setup")


def observe_trial(live, trial, *args, **kwargs):
    """Retain even a partial session on a raised read, stop or cleanup error."""
    live.active_trial = trial
    try:
        trial.update(pt_trial(live, *args, **kwargs))
    except BaseException as error:
        trial["error"] = repr(error)
        raise
    finally:
        live.active_trial = None


def require_trial(cid, trial, address, index=None):
    """No serial return or next arm until the requested observation is established."""
    problem = table_trial_problem(cid, trial, address, index)
    trial["verdict"] = ("FAIL", problem) if problem else ("PASS", None)
    if problem:
        raise probe.BenchError(problem)


def return_member(live, trial, address, **limits):
    return return_to(live, address, trial["start"][address],
                     expected_position=trial["after"][address], **limits)


def comparison_start(live, address, slot, expected):
    reply = live.checked("segment", driver_args=("start", str(slot), "read"), address=address)
    operation = settings.receipt(live, address, reply)
    if reply.get("segment_index") != slot or reply["observation"]["raw"][0] != expected:
        raise probe.BenchError("selected PT START changed")
    return operation


def run_comparison(live, cid, address, out):
    """G0 controls. Each trial uses the original one-pulse owner and exact return."""
    state = live.read_state(address)
    if not state or stops.moving(state) or state["alarm"]:
        raise probe.BenchError("PT comparison needs a stopped reference")
    origin = stops.position(state)
    table = comparison_table(cid, address, origin, W0_GUARD)
    out.update(origin=origin, stop_margin=W0_GUARD)
    setup_table(live, address, 0, comparison=table)
    for i, (n, word) in enumerate(comparison_order(cid)):
        trial = dict(record=n, word=word, index=i+1)
        out["trials"].append(trial)
        original = live.pt_case["before"][address]["reads"]["segment.start.%d" % n]["raw"][0]
        if original != 0:
            raise probe.BenchError("comparison requires the recorded zero START baseline")
        if cid == "P4":
            # Only PIN2 changes. Repeat both directions with stable selection.
            trial["preset"] = select_record(live, (1, 1, 5, 5)[i], [address])
        if word:
            write_field(live, address, "records.start", word, index=n)
        trial["start_read"] = comparison_start(live, address, n, word)
        observe_trial(live, trial, n, 0, [address])
        require_trial(cid, trial, address, n-1)
        if trial["start"][address] != origin:
            raise probe.BenchError("comparison origin changed")
        if cid == "P6":
            watch = trial["watch"] = []
            began = time.monotonic()
            for _ in range(42):
                sample = live.read_state(address)
                if (not sample or sample["alarm"] or stops.moving(sample)
                        or stops.position(sample) != trial["after"][address]):
                    raise probe.BenchError("unexpected restart after PT completion")
                watch.append(dict(elapsed_s=time.monotonic()-began, sample=sample))
                if watch[-1]["elapsed_s"] >= 2:
                    break
                time.sleep(.05)
            if watch[-1]["elapsed_s"] < 2:
                raise probe.BenchError("short post-stop watch")
        trial["return"] = return_member(live, trial, address)
        if word:
            write_field(live, address, "records.start", original, index=n)
        trial["ending_read"] = comparison_start(live, address, n, original)
        if cid == "P7":
            # No contact timestamps in this fixture. Never infer them from polls.
            trial["speed"] = dict(address=address, slot=n, word=word, operation_id=trial["start_read"],
                                  original=original, readback=word, ending=original, written=bool(word),
                                  restored=True, running_bracketed=False)
    if cid == "P7":
        out["intervals"] = {n: {metric: start_speed_intervals(n, [t["speed"] for t in out["trials"]
                                                                if t["record"] == n], metric)
                                for metric in ("on_to_running", "duration")} for n in range(1, 9)}
    if cid == "P6":
        # A hypothetical second contact is never sent to the owner.
        out["simulated"] = [simulated_second_edge(50000, [60000, 900000], [80000, 81000],
                                                  2000000, delta, episodes, True)
                            for delta, episodes in ((1600, 1), (3200, 2))]


def comparison_problem(cid, address, out):
    order, trials = comparison_order(cid), out["trials"]
    if len(trials) != len(order) or len(out.get("cleanup", [])) != 1:
        return "missing comparison trial or cleanup"
    cleanup = out["cleanup"][0]
    if (not cleanup["restored"] or cleanup["verified"] != [address]
            or any(w["key"] == "records.start" and w["index"] == 1 for w in cleanup["writes"])):
        return "missing comparison inverse or changed slot 1"
    previous = 0
    for t, (slot, word) in zip(trials, order):
        error = table_trial_problem(cid, t, address, slot-1)
        if error:
            return error
        end = t["return"]
        result = t["results"][address]
        if (t["word"] != word or not previous < t["start_read"] < t["session_id"] < t["ending_read"]
                or end["address"] != address or end["restored"] is not True or end["position"] != out["origin"]
                or result["lost_samples"] or result["late_samples"] or result["further"] != "none_seen"
                or t["session"]["finished_us"] - result["off_us"] < 50000):
            return "wrong or stale PT comparison source, observation or return"
        previous = t["ending_read"]
        if cid == "P4":
            selection = t["selection"]
            changed = t["preset"]["record"] != slot
            if ([r["output"] for r in selection["changed"]] != (["mosfet2"] if changed else [])
                    or changed and t["on_us"] - selection["last_change_us"] < 60000):
                return "wrong PIN2 transition or setup interval"
        if cid == "P6" and (not t["watch"] or t["watch"][-1]["elapsed_s"] < 2
                            or out["simulated"] != ["no further start observed", "queued"]):
            return "short post-stop watch or ambiguous simulated edge"
    if cid == "P7" and any(v == "FAIL" for row in out["intervals"].values() for v in row.values()):
        return "unverified START comparison"
    return None


def run_deadman(live, address, out):
    """B1 leaves X3 in its original configuration before a serial return."""
    out["address"] = address
    headroom(live)
    setup_table(live, address, 0, layout="pt2-deadman", record1=(B1_TARGET, B1_RPM))
    trial = out["trial"] = {}
    observe_trial(live, trial, 1, 0, [address], layout="pt2-deadman", lapse_at_s=B1_LAPSE_S)
    out["verdict"] = deadman_verdict(trial, address)
    require_trial("B1", trial, address)
    restore_layout(live, address)
    out["return"] = return_member(live, trial, address)
    return out


def run_signed(live, address, out, target, rpm):
    """A signed witness must finish cleanly with the dead-man held."""
    out.update(address=address, target=target, rpm=rpm)
    headroom(live)
    setup_table(live, address, 0, layout="pt2-deadman", record1=(target, rpm))
    window_ms = min(30000, int(abs(target) / rate(rpm) * 1000) + 10000)
    trial = out["trial"] = {}
    observe_trial(live, trial, 1, 0, [address], layout="pt2-deadman", bounds=signed_bounds(target),
                  guard=(target, rpm), window_ms=window_ms)
    out["verdict"] = signed_verdict(trial, address, target)
    require_trial("W0b" if target == CASES["W0b"]["record1"][0] else "W0c", trial, address)
    restore_layout(live, address)
    out["return"] = return_member(live, trial, address, max_displacement=abs(target) + ENDPOINT_TOLERANCE)
    return out


def run_table(live, address, cid, runs):
    """Keep each trial even if its return or the next selection fails."""
    case = CASES[cid]
    order = list(range(1, 9)) + ([case["repeat"]] if "repeat" in case else [])
    for index, n in enumerate(order):
        trial = {"index": index + 1, "record": n, "repeat": index == 8}
        runs.append(trial)
        observe_trial(live, trial, n, case["mode"], [address])
        trial["expected_change"] = (trial.get("expected") or {}).get(address)
        require_trial(cid, trial, address, index)
        if case["mode"] == 0:
            trial["return"] = return_member(live, trial, address)


def held_observation(trial, address):
    """One reported start, a reported further start and ambiguous settling are distinct."""
    r = (trial.get("results") or {}).get(address) or {}
    return {"outcome": r.get("outcome"), "change": r.get("position_change"),
            "expected": (trial.get("expected") or {}).get(address), "start": r.get("start"),
            "further": r.get("further"), "repeat_observed": r.get("further") == "seen",
            "ambiguous": r.get("further") not in ("none_seen", "seen") or r.get("start") != "observed"}


def run_held(live, address, record, width_ms, trial=None):
    trial = {} if trial is None else trial
    observe_trial(live, trial, record, 0, [address], width_ms=width_ms, window_ms=12000)
    trial["held"] = held_observation(trial, address)
    require_trial("P5", trial, address)
    trial["return"] = return_member(live, trial, address)
    return trial


def stop_hook(policy, at_s, members, group):
    """A stop request at ``at_s`` after the observation began, once a RUNNING sample was seen."""
    def hook(live, s, since, trial):
        if trial.get("stop_sent") or since < at_s:
            return
        rows = s.get("members") or []
        seen = ({m.get("address") for m in rows} == set(members) and
                all((m.get("result") or {}).get("running_observed") for m in rows))
        if not seen and since < at_s + 1.0:
            return
        view = live.view()
        trial["stop_sent"] = {"at_s": round(since, 3), "running_seen": seen, "view_us": view.get("now_us")}
        request_stop(live, members, policy, trial["stop_sent"])
        after = live.view()
        trial["stop_sent"]["outputs_after"] = {
            o["name"]: {"active": o["active"], "off_reason": o.get("off_reason"), "off_us": o.get("off_us")}
            for o in after.get("outputs", [])}
    return hook


def stop_verdict(trial, members) -> tuple:
    """An interrupted run needs the actual stop terminal and the matching member sample."""
    sent = trial.get("stop_sent") or {}
    reply = sent.get("reply")
    if (trial.get("refused") or trial.get("continued_motion") or not sent.get("running_seen") or
            not stop_confirmed(reply, members) or sent.get("policy") not in ("normal", "fast") or
            reply.get("stop_policy") != sent["policy"]):
        return "FAIL", "PT interruption or stop not confirmed"
    view, started = sent.get("view_us") or 0, reply.get("started_us") or 0
    if not trial.get("on_us") or not trial["on_us"] <= view <= started:
        return "FAIL", "stop timing does not follow the PT trigger"
    outputs = sent.get("outputs_after") or {}
    for output in (TRIGGER_OUTPUT, *PIN_OUTPUTS):
        if (outputs.get(output) or {}).get("active") is not False:
            return "FAIL", "%s not confirmed off after stop" % output
    for pin, selected in pin_levels(trial["record"]).items():
        if selected and (outputs[pin].get("off_reason") != "motor_stop" or (outputs[pin].get("off_us") or 0) < view):
            return "FAIL", "%s did not drop with the PT stop" % pin
    ids = {row["address"]: row["operation_id"] for row in (reply["members"] if len(members) > 1 else [reply])}
    observed = (trial.get("session") or {}).get("members") or []
    if len(observed) != len(members) or {m.get("address") for m in observed} != set(members):
        return "FAIL", "missing stop member"
    for m in observed:
        address = m["address"]
        r = (trial.get("results") or {}).get(address) or {}
        change, expected = r.get("position_change"), (trial.get("expected") or {}).get(address)
        if (m.get("stop_result") != "confirmed" or m.get("stop_id") != ids[address] or
                m.get("result") != r or not observed_run(r, "stopped") or r.get("stop_id") != ids[address] or
                not r.get("stop_requested") or not r.get("stopped_after_stop") or
                started >= (r.get("completed_us") or 0) or change is None or expected is None
                or not 0 < change < expected - ENDPOINT_TOLERANCE):
            return "FAIL", "drive %d lacks a confirmed stop short of %s" % (address, expected)
    return "PASS", None


def probe_refusal(live, mode, out):
    """P2r and P12 never trigger. Retain the reply and disarm an unexpected session."""
    out["ons_before"] = {o["name"]: o["ons"] for o in live.view()["outputs"]}
    out["latest_before"] = live.checked("drv").get("operation_id")
    out["arm_attempted"] = True
    reply = live.call("arm-segment", host_args=(TRIGGER_TERMINAL, mode, "1"))
    out["reply"] = {k: reply.get(k) for k in ("ok", "result", "reason", "bus_traffic", "operation_id")}
    if reply.get("ok"):
        session = (reply.get("session") or {}).get("operation_id")
        if not session or session != reply.get("operation_id"):
            raise probe.BenchError("unexpected PT arm without a matching session")
        out["finish"] = starts.finish_session(live, session)
        if not out["finish"].get("release"):
            raise probe.BenchError("unexpected PT arm release refused")
    out["latest_after"] = live.checked("drv").get("operation_id")
    out["ons_after"] = {o["name"]: o["ons"] for o in live.view()["outputs"]}
    return out


def run_ceiling(live, address, out=None):
    """P12: store 2500 rpm and check refusal before any frame or pulse."""
    out = {} if out is None else out
    write_field(live, address, "records.position.speed", 2500, index=1)
    out["selection"] = select_record(live, 1, [address])
    words, _, source = arm_reads(live, address, 1)
    out.update(record_words=words, record_source=source)
    if words != [2500, *live.tables[address][1][1:]]:
        raise probe.BenchError("drive %d PT ceiling record changed before arm" % address)
    out["debug_mode"] = live.checked("debug", host_args=()).get("mode")
    return probe_refusal(live, "relative", out)


def declare_group(live):
    """group set 1 2 4 with the member references revoked. The return moves select
    each drive in turn, which ends the declaration's binding: declare it per trial."""
    live.group = True
    reply = live.checked("group-set", host_args=tuple(str(a) for a in DRIVES), timeout_s=max(live.timeout, 10))
    live.pt_case["declaration"] = reply.get("declaration")
    if not current_group(live.pt_case, reply) or [m["address"] for m in reply["members"]] != list(DRIVES):
        raise probe.BenchError("PT group declaration does not match the fixture")
    for address in DRIVES:
        live.checked("group-reference", host_args=(str(address), "revoke"))


def run_group(live, records_order, trials, hook=None, cid=None):
    """Check all member observations before returning the first member."""
    cid = cid or ("P10" if hook is not None else "P9")
    for n in records_order:
        trial = {"record": n}
        trials.append(trial)
        declare_group(live)
        observe_trial(live, trial, n, 0, DRIVES, group=True, hook=hook, window_ms=12000)
        if hook is None:
            trial["verdicts"] = {a: run_verdict(dict(trial, expected_change=(trial.get("expected") or {}).get(a),
                                                     result=(trial.get("results") or {}).get(a))) for a in DRIVES}
        require_trial(cid, trial, None, n - 1 if hook is None else None)
        live.checked("group-clear")
        live.group = False
        trial["returns"] = {}
        for address in DRIVES:
            trial["returns"][address] = return_member(live, trial, address)
    return trials


def run_absolute(live, address, out=None):
    """P2r: an absolute PT arm refuses before any frame or trigger pulse."""
    bench_group.require_closed_profile(live)
    records.use_drive(live.console, address, timeout_s=live.timeout)
    return probe_refusal(live, "absolute", {} if out is None else out)


def run_regression(live, address, record, out=None):
    """G1: a completed record and verified return precede the short PIN hold refusal."""
    out = {} if out is None else out
    trial = out["run"] = {}
    observe_trial(live, trial, record, 0, [address])
    trial["expected_change"] = (trial.get("expected") or {}).get(address)
    require_trial("G1", trial, address)
    trial["return"] = return_member(live, trial, address)
    headroom(live)
    select_record(live, record, [address])
    words, position, source = arm_reads(live, address, record)
    if words != trial["record_words"][address] or position != trial["start"][address]:
        raise probe.BenchError("G1 record or position changed before the short hold")
    reset_stops(live, [address])
    out["arm_attempted"] = True
    try:
        reply = live.call("arm-segment", host_args=(TRIGGER_TERMINAL, "relative", str(record)))
        out["arm"] = {k: reply.get(k) for k in ("ok", "result", "reason")}
        if not reply.get("ok"):
            raise probe.BenchError("G1 short hold arm refused")
        session = check_arm(reply, out, record, {address: words}, {address: position}, {address: source}, "pin3")
        view = records._bench_view(live.checked("bench", host_args=()))
        out["ons_before"] = view["outputs"][TRIGGER_OUTPUT]["ons"]
        # The PIN0 hold now ends 2 s from here: inside the interlock reads, before 3000 ms + 50 ms.
        records.bench_renew(live.console, PIN_OUTPUTS[0], 2000, view["outputs"][PIN_OUTPUTS[0]]["on_us"], timeout_s=live.timeout)
        out["trigger_attempted"] = True
        trigger = live.call("arm-trigger", host_args=(str(session), TRIGGER_OUTPUT, "3000"))
        decided = starts.wait_phase(live, session, lambda s: s["phase"] != "triggering", 5.0)
        isolation = decided.get("isolation") or {}
        out["trigger"] = {"ok": trigger.get("ok"), "admitted": isolation.get("admitted"), "row": isolation.get("row"),
                          "reason": isolation.get("reason"), "source": (decided.get("source") or {}).get("state")}
        out["ons_after"] = records._bench_view(live.checked("bench", host_args=()))["outputs"][TRIGGER_OUTPUT]["ons"]
        if not short_hold_refused(out):
            raise probe.BenchError("G1 short hold refusal unconfirmed")
    except BaseException as error:
        out["error"] = repr(error)
        _abort_trial(live, out, [address], False)
        raise
    finally:
        try:
            _finish_trial(live, out, [address], False)
        except BaseException as error:
            out["cleanup_error"] = repr(error)
            if "error" not in out:
                raise
    if out.get("continued_motion"):
        raise probe.BenchError("motion after G1 short hold")
    return out


def short_hold_refused(out):
    trigger = out.get("trigger") or {}
    return (trigger.get("ok") is True and trigger.get("admitted") is False and
            trigger.get("row") == "L4" and trigger.get("source") == "not_commanded" and
            trigger.get("reason") == "a PIN output's hold ends before the trigger pulse and its margin" and
            out.get("ons_before") is not None and out["ons_before"] == out.get("ons_after") and
            not out.get("continued_motion"))


def arm_refused(trial, kind):
    reply = trial.get("reply") or {}
    want = "record_rate_ceiling" if kind == "ceiling" else "pt_absolute_unresolved"
    ons = trial.get("ons_before") or {}
    return (reply.get("ok") is False and reply.get("reason") == want and reply.get("bus_traffic") is False
            and reply.get("operation_id") == 0 and trial.get("latest_before") is not None
            and trial["latest_before"] == trial.get("latest_after")
            and all(type(ons.get(k)) is int for k in probe.BENCH_OUTPUTS) and ons == trial.get("ons_after"))


def run_cases(live, args, cases):
    detail = {"cases": {}, "address": args.address}
    live.partial = detail["cases"]
    live.record["input_agreement"] = records.check_input_agreement(live.console, timeout_s=live.timeout)
    if live.record["input_agreement"]["verdict"] != "PASS":
        raise probe.BenchError("PT inputs disagree before setup")
    for cid in cases:
        out = detail["cases"][cid] = {"trials": []}
        try:
            run_case(live, args, cid, out, detail)
        except BaseException as error:
            out["error"] = repr(error)
            raise
    return detail


def run_case(live, args, cid, out, detail):
    case, trials = CASES[cid], out["trials"]
    kind = case["kind"]
    if kind == "comparison":
        with case_scope(live, cid, out, [args.address]):
            run_comparison(live, cid, args.address, out)
        return
    if kind == "sentinel":
        trials.extend(sentinel_trials(case, detail))
        problem = sentinel_problem(case, detail, trials)
        if problem:
            raise probe.BenchError(problem)
        return
    if kind == "absolute":
        if live.run.hold_selection:
            raise probe.BenchError("prior PT cleanup incomplete")
        trials.append({})
        live.run.hold_selection = True
        run_absolute(live, args.address, trials[0])
        if not arm_refused(trials[0], kind):
            raise probe.BenchError("absolute arm refusal unconfirmed")
        live.run.hold_selection = False
        return
    if cid in ("P2", "W0a"):
        raise probe.BenchError("%s is historical only" % cid)
    if kind in ("deadman", "signed"):
        for address in args.drives or [args.address]:
            trial = {"address": address}
            trials.append(trial)
            prior = (detail["cases"].get("W0b") or {}).get("trials", [])
            if cid == "W0c" and any(t.get("address") == address and
                                    (t.get("verdict") or ("FAIL",))[0] != "PASS" for t in prior):
                trial["skipped"] = "W0b did not pass on this drive"
                continue
            with case_scope(live, cid, out, [address]):
                if kind == "deadman":
                    run_deadman(live, address, trial)
                else:
                    run_signed(live, address, trial, *case["record1"])
        return

    addresses = DRIVES if kind in ("group", "group-stop") else [args.address]
    with case_scope(live, cid, out, addresses):
        for address in addresses:
            setup_table(live, address, 0, table=(case.get("tables") or {}).get(address),
                        sentinel=(case.get("sentinels") or {}).get(address, 100))
        if kind == "table":
            run_table(live, args.address, cid, trials)
        elif kind == "group":
            run_group(live, range(1, 9), trials, cid=cid)
        elif kind == "group-stop":
            run_group(live, [case["record"]], trials, hook=stop_hook("fast", 0.6, DRIVES, True), cid=cid)
        elif kind == "stop":
            for policy in ("normal", "fast"):
                trial = {"requested_policy": policy}
                trials.append(trial)
                observe_trial(live, trial, case["record"], 0, addresses, hook=stop_hook(policy, 1.2, addresses, False))
                require_trial(cid, trial, args.address)
                trial["return"] = return_member(live, trial, args.address)
        elif kind == "ceiling":
            trials.append({})
            run_ceiling(live, args.address, trials[0])
            if not arm_refused(trials[0], kind):
                raise probe.BenchError("speed ceiling arm refusal unconfirmed")
        elif kind in ("regression", "held"):
            trial = {}
            trials.append(trial)
            if kind == "regression":
                run_regression(live, args.address, case["record"], trial)
            else:
                run_held(live, args.address, case["record"], case["width_ms"], trial)
        else:
            raise probe.BenchError("unsupported PT case %s" % cid)


def sentinel_trials(case, detail):
    return [dict(t, source=c, sentinels=CASES[c].get("sentinels") or {}) for c in case["sources"]
            for t in (detail["cases"].get(c) or {}).get("trials", [])]


def sentinel_problem(case, detail, trials):
    if not trials or trials != sentinel_trials(case, detail):
        return "missing or mismatched sentinel source trials"
    for source in case["sources"]:
        if source in detail["cases"]:
            run = detail["cases"][source]
            problem = run.get("error") or table_problem(source, run.get("trials", []), detail.get("address"))
            if problem:
                return problem
    return "; ".join(sentinel_moves(trials)) or None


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


def table_source_matches(t, session, width_ms=TRIGGER_WIDTH_MS, *, pin2=False):
    """Tie the selected record to one completed controller pulse."""
    source = session.get("source") or {}
    selection = t.get("selection") or {}
    on = t["on_us"]
    change = selection.get("last_change_us")
    changes = selection.get("changed")
    armed = session.get("armed_us") or 0
    # Only the P4 control may have a checked PIN2 preset.
    initial = 1
    previous = 0
    if pin2:
        preset = t.get("preset") or {}
        initial = preset.get("record")
        if initial not in (1, 5) or t["record"] not in (1, 5):
            return False
        first = preset.get("changed")
        if not isinstance(first, list) or len(first) != (initial == 5):
            return False
        if first:
            previous = first[0].get("at_us") or 0
            if (first[0].get("on") is not True or first[0].get("output") != "mosfet2"
                    or previous != preset.get("last_change_us") or not 0 < previous <= armed):
                return False
    levels = pin_levels(t["record"])
    pins = [pin for pin, active in levels.items() if active != pin_levels(initial)[pin]]
    if not isinstance(changes, list) or [c.get("output") for c in changes] != pins:
        return False
    for event in changes:
        at = event.get("at_us") or 0
        if event.get("on") is not levels[event["output"]] or not previous < at <= armed:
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
            and source.get("output") == TRIGGER_OUTPUT and source.get("width_ms") == width_ms
            and source.get("on_us") == on and (source.get("off_us") or 0) >= on + width_ms * 1000)


def table_result_matches(r, source, expected, *, serial_stop=False, interrupted=False):
    """First standstill and subsequent feedback are separate observations."""
    on, end = source["on_us"], r.get("last_reply_us") or 0
    completed = r.get("completed_us") or 0
    first, final = r.get("completed_change"), r.get("position_change")
    if (r.get("on_us") != on or r.get("off_us") != source["off_us"] or source["off_us"] > end
            or r.get("source_commanded") is not True or r.get("source_active") is not False
            or r.get("execution") != "observed" or r.get("start") != "observed" or r.get("missing") != []
            or not r.get("known") or not r.get("expected_known") or r.get("effect") != "displacement"
            or not r.get("change_observed") or r.get("stop_requested") is not serial_stop
            or r.get("state") != "succeeded" or not r.get("position_known") or r.get("expected_change") != expected
            or r.get("completion") != "finite_stopped" or not on < completed <= end
            or first is None or final is None):
        return False
    if interrupted:
        if not (0 < first < expected - ENDPOINT_TOLERANCE and 0 < final < expected - ENDPOINT_TOLERANCE):
            return False
    elif (abs(first - expected) > ENDPOINT_TOLERANCE or not r.get("arrived")
          or not on <= (r.get("arrived_us") or 0) <= end):
        return False
    if r.get("settled"):
        return r.get("further") == "not_excluded" and completed <= (r.get("settled_us") or 0) <= end
    return (r.get("settled") is False and r.get("settled_us") == 0
            and r.get("further") == "none_seen" and final == first)


def table_trial_problem(cid, t, address, index=None):
    """Check the same pre-edge and terminal evidence for every PT return."""
    case = CASES[cid]
    kind = case["kind"]
    members = list(DRIVES) if kind in ("group", "group-stop") else [address]
    deadman = kind in ("deadman", "signed")
    stop = kind in ("stop", "group-stop")
    interrupted = stop or kind == "deadman"
    mode, n = case.get("mode", 0), t.get("record")
    planned_record = index + 1 if index is not None else case.get("record", 1)
    if type(n) is not int or not 1 <= n <= 8:
        return "%s missing or invalid record" % cid
    if t.get("mode") != mode or bool(t.get("repeat")) != (index == 8):
        return "%s record %d wrong mode or repeat" % (cid, n)
    if (t.get("members") != members or t.get("continued_motion") or t.get("refused") or
            t.get("guard_stop") or t.get("exception_stop") or t.get("error")):
        return "%s record %d missing member, continued motion or refusal" % (cid, n)
    session = t.get("session") or {}
    isolation = session.get("isolation") or {}
    rows = isolation.get("rows") or []
    if (not (t.get("trigger") or {}).get("ok") or not t.get("on_us") or not isolation.get("admitted")
            or len(rows) != len(DRIVES) or {m.get("address") for m in rows if m.get("admit")} != set(DRIVES)):
        return "%s record %d missing trigger or peer checks" % (cid, n)
    if mode == 0:
        armed = t.get("armed") or []
        observed = session.get("members") or []
        if n != planned_record or not table_source_matches(t, session, case.get("width_ms", TRIGGER_WIDTH_MS),
                                                          pin2=cid == "P4"):
            return "%s record %d inconsistent selection or trigger pulse" % (cid, n)
        if any(len(group) != len(members) or {x.get("address") for x in group} != set(members)
               for group in (armed, observed)):
            return "%s record %d missing armed member" % (cid, n)
        # The owner reads stored records first, then idle peers and finally
        # the members. No later stored read may age a pre-edge state sample.
        if [m["address"] for m in rows] != [a for a in DRIVES if a not in members] + members:
            return "%s record %d wrong trigger read order" % (cid, n)
        previous = session["armed_us"]
        for m in rows:
            if m["address"] in members:
                if (m.get("stored_started_us") or 0) < previous:
                    return "%s record %d stale or reordered stored read" % (cid, n)
                previous = m["stored_started_us"]
        for m in rows:
            member = m["address"] in members
            state = m.get("state") or []
            # Shared X0..3. Only IN_POSITION and HOMING_COMPLETE may be set at rest.
            if (m.get("member") != member or not fresh_trigger_row(m, member, t["on_us"])
                    or m["io_started_us"] < previous
                    or len(state) != 7 or state[0] or state[1] & ~3 or state[6]
                    or state[2] != (n - 1) * 2 + (8 if deadman and not member else 0)
                    or (not member and m.get("io") != [0, 1, 2, 3, 0])):
                return "%s record %d drive %d invalid trigger row" % (cid, n, m["address"])
            previous = m["state_reply_us"]
    for a in members:
        r = (t.get("results") or {}).get(a) or {}
        expected = (t.get("expected") or {}).get(a)
        if mode == 0:
            row = case.get("tables", TABLES).get(a)
            final = next(x for x in observed if x["address"] == a)
            if not row:
                return "%s missing planned table for drive %s" % (cid, a)
            target, rpm = (B1_TARGET, B1_RPM) if kind == "deadman" else case.get("record1", (row["step"] * n, row["rpm"]))
            if kind == "comparison":
                planned = comparison_table(cid, a, 0, W0_GUARD)[n]
                target, rpm = signed(planned[3:]), planned[0]
                if (t.get("record_words") or {}).get(a) != planned:
                    return "%s slot %d comparison words changed" % (cid, n)
            if (expected != target or final.get("result") != r
                    or not table_result_matches(r, session["source"], expected, serial_stop=stop, interrupted=interrupted)):
                return "%s record %d drive %s missing planned displacement or completion" % (cid, n, a)
            m = next(x for x in rows if x["address"] == a)
            arm = next(x for x in armed if x["address"] == a)
            level = (t["selection"].get("levels") or {}).get(a) or {}
            words = (t.get("record_words") or {}).get(a) or []
            state = m.get("state") or []
            start = (t.get("start") or {}).get(a)
            after = (t.get("after") or {}).get(a)
            if (level.get("record") != n or level.get("inputs") != state[2]
                    or arm.get("selector_terminals") != ([1, 2, 0] if deadman else [1, 2, 3])
                    or final.get("layout") != ("pt2-deadman" if deadman else "pin3")
                    or final.get("function") != 12 or final.get("position_mode") != 0
                    or any(final.get(k) != v for k, v in arm.items())
                    or arm.get("record") != n or arm.get("record_words") != words or arm.get("record_target") != expected
                    or start is None or arm.get("expected_displacement") != expected
                    or arm.get("expected_endpoint") != start + expected
                    or arm.get("baseline_position") != start or not m.get("stored_known") or m.get("mode") != 0
                    or m.get("io") != ([8, 12, 14, 15, 5] if deadman else [0, 12, 14, 15, 16])
                    or len(words) != 5 or words[0] != rpm or signed(words[3:]) != expected
                    or m.get("stored") != words[3:] + words[:3]
                    or signed(state[4:6]) != start):
                return "%s record %d drive %s missing or inconsistent trigger reread" % (cid, n, a)
            if (after != start + r["position_change"] or
                    (not interrupted and abs(after - start - expected) > ENDPOINT_TOLERANCE)):
                return "%s record %d drive %s missing or unexpected settled position" % (cid, n, a)
        if stop:
            continue
        if kind == "deadman":
            status, why = deadman_verdict(t, a)
        elif kind == "signed":
            status, why = signed_verdict(t, a, expected)
        else:
            if kind in ("held", "regression") and not observed_run(r):
                return "%s missing start or terminal observation" % cid
            if kind == "held" and r["further"] != "none_seen":
                return "held trigger has a repeat or ambiguous start count"
            status, why = run_verdict(dict(t, expected_change=expected, result=r))
        if status != "PASS":
            return "%s record %d drive %s: %s" % (cid, n, a, why)
    if stop:
        policy = "fast" if kind == "group-stop" else t.get("requested_policy")
        if not policy or (t.get("stop_sent") or {}).get("policy") != policy:
            return "%s missing or incorrect stop policy" % cid
        status, why = stop_verdict(t, members)
        if status != "PASS":
            return why
    return None


def case_verdicts(run, cid, detail, error):
    case = CASES[cid]
    out = (detail.get("cases") or {}).get(cid)
    if out and out.get("error"):
        for level in case["levels"]:
            run.verdict(cid, level, "FAIL", out["error"], ["pt.json"])
        return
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
    if kind == "comparison":
        problem = comparison_problem(cid, detail["address"], out)
        run.verdict(cid, "drive-reported", "FAIL" if problem else "PASS",
                    problem or "synthetic controls only, no physical timing credit", ["pt.json"])
        return
    if kind == "w0a":
        values = [t.get("verdict") for t in trials]
        verdict = "PASS" if values and all(v == "PASS" for v in values) and len({t.get("order") for t in trials}) == 1 else \
            "FAIL" if "FAIL" in values else "indeterminate"
        run.verdict(cid, "drive-reported", verdict, "; ".join("drive %s delta %s order %s" % (
            t.get("address"), t.get("delta"), t.get("order")) for t in trials), ["pt.json"])
        return
    if kind in ("signed", "deadman"):
        values = []
        for t in trials:
            if t.get("skipped"):
                values.append(("NOT RUN", t["skipped"]))
                continue
            problem = table_trial_problem(cid, t.get("trial") or {}, t.get("address"))
            values.append(("FAIL", problem) if problem else t.get("verdict") or ("FAIL", "no verdict"))
        verdict = "PASS" if all(v[0] == "PASS" for v in values) else \
            "FAIL" if any(v[0] == "FAIL" for v in values) else "NOT RUN"
        run.verdict(cid, "drive-reported", verdict, "; ".join("drive %s: %s" % (t.get("address"), v[1])
                                                              for t, v in zip(trials, values)), ["pt.json"])
        return
    if kind == "sentinel":
        problem = sentinel_problem(case, detail, trials)
        run.verdict(cid, "drive-reported", "FAIL" if problem else "PASS",
                    problem or "%d runs, no sentinel move" % len(trials), ["pt.json"])
        return
    if kind == "held":
        t = trials[0]
        held = held_observation(t, detail.get("address"))
        problem = table_trial_problem(cid, t, detail.get("address"))
        ok = len(trials) == 1 and not problem and t.get("held") == held
        run.verdict(cid, "drive-reported", "PASS" if ok else "FAIL",
                    "held 2000 ms: %s, %s" % (held, problem or "checked"), ["pt.json"])
        return
    if kind in ("stop", "group-stop"):
        problems = [table_trial_problem(cid, t, detail.get("address")) for t in trials]
        policies = [(t.get("stop_sent") or {}).get("policy") for t in trials]
        if policies != (["normal", "fast"] if kind == "stop" else ["fast"]):
            problems.append("missing or incorrect stop sequence")
        notes = "; ".join(p for p in problems if p)
        verdict = "FAIL" if notes else "PASS"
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
        problem = table_trial_problem(cid, t.get("run") or {}, detail.get("address"))
        run_v = ("FAIL", problem) if problem else ("PASS", None)
        run.verdict(cid, "drive-reported", run_v[0], "record %d: %s" % (case["record"], run_v[1] or "ran its target"), ["pt.json"])
        tr = t.get("trigger") or {}
        ok = not problem and short_hold_refused(t)
        run.verdict(cid, "sent", "PASS" if ok else "FAIL", "short PIN hold: %s; mosfet1 ons %s -> %s" % (
            tr, t.get("ons_before"), t.get("ons_after")), ["pt.json"])
        return
    if kind in ("ceiling", "absolute"):
        t = trials[0]
        reply = t.get("reply") or {}
        ok = arm_refused(t, kind)
        run.verdict(cid, "sent", "PASS" if ok else "FAIL", "arm %s %s; latest operation %s -> %s; mosfet1 ons %s -> %s" % (
            reply.get("result"), reply.get("reason"), t.get("latest_before"), t.get("latest_after"),
            t.get("ons_before", {}).get(TRIGGER_OUTPUT), t.get("ons_after", {}).get(TRIGGER_OUTPUT)), ["pt.json"])
        return
    values = [t.get("verdict", ("FAIL", "no verdict"))[0] for t in trials]
    notes = ["record %s: %s" % (t["record"], t.get("verdict", ("", ""))[1]) for t in trials if t.get("verdict", ("FAIL",))[0] != "PASS"]
    verdict = "PASS" if values and all(v == "PASS" for v in values) else "FAIL"
    for level in case["levels"]:
        run.verdict(cid, level, verdict, "; ".join(notes) if notes else "%d runs" % len(trials), ["pt.json"])


def table_entries(cid, address):
    """Exact typed candidates for one table. The return target comes from idle feedback."""
    case = CASES[cid]
    if case["kind"] in ("sentinel", "absolute"):
        return []
    entries = []

    def add(key, candidate, index=None):
        entries.append(dict(drive=address, key=key, index=index, candidate=candidate))

    layout = "pt2-deadman" if cid in ("B1", "W0b", "W0c") else "pin3"
    for terminal, value in LAYOUTS[layout].items():
        add("io." + terminal, value)
    if POLARITY[layout]:
        add("io.input-polarity", POLARITY[layout])
    add("drive.position-mode", case.get("mode", 0))
    table = case.get("tables", TABLES)[address]
    sentinel = case.get("sentinels", {}).get(address, 100)
    for n in range(1, 17):
        target, rpm = (table["step"] * n, table["rpm"]) if n <= 8 else (sentinel, W0_OTHER_RPM)
        if cid in COMPARISONS:
            words = comparison_table(cid, address, 0, W0_GUARD)[n]
            target, rpm = signed(words[3:]), words[0]
            add("records.position.acceleration", words[1], n)
            add("records.position.deceleration", words[2], n)
            if cid == "P7" and 2 <= n <= 8:
                add("records.start", 60, n)
                add("records.start", 180, n)
        if cid == "W0a":
            target, rpm = (W0_ORDER0, W0_RPM) if n == 1 else (100, W0_OTHER_RPM)
        if n == 1:
            target, rpm = case.get("record1", (B1_TARGET, B1_RPM) if cid == "B1" else (target, rpm))
        add("records.position.target", [(target >> 16) & 65535, target & 65535], n)
        add("records.position.speed", rpm, n)
    if cid == "P12":
        add("records.position.speed", 2500, 1)
    else:
        for key in ("profile.acceleration", "profile.deceleration", "profile.speed", "profile.target"):
            add(key, MAX_RPM if key == "profile.speed" else None)
    return entries


def plan(args, baseline, facts):
    """Scenario-record fields of one pt-segments run (bench step 1), before any port access."""
    cases = [{"id": c, "required": True, "assertion": CASES[c]["assertion"], "required_levels": list(CASES[c]["levels"])}
             for c in args.cases]
    refusal = "P2r: arm segment x0 absolute 1 must refuse without TX, operation or any output ON"
    if list(args.cases) == ["P2r"]:
        commands = ["check declarations, I/O, config and idle state on 1, 2, 4",
                    "read all four output ON counts and latest operation before and after arm segment x0 absolute 1",
                    "verify unchanged operation and output counts, then ending reads on all drives"]
        return ([], records.restoration_plan(baseline, [], args.image_level, facts), cases, commands,
                {"trigger_count_change": 0}, {"sent": refusal}, [])
    # Each case carries the full forward sequence. Plan one inverse per field.
    fields, left = {}, []
    for case in cases:
        cid = case["id"]
        drives = DRIVES if cid in ("P9", "P10", "P9s") else args.drives or [args.address]
        case["setup"] = [entry for address in drives for entry in table_entries(cid, address)]
        for entry in case["setup"]:
            if entry["key"] == "records.position.target" and int(args.image_level) < 13:
                left.append(dict(entry, storage="RAM", reason="historical W0 experiment, no live setter"))
            else:
                fields[(entry["drive"], entry["key"], entry["index"])] = entry
    write_list = list(fields.values())
    restoration = records.restoration_plan(baseline, write_list, args.image_level, facts)
    commands = ["before setup on 1, 2, 4: declarations, I/O, config, identity and repeated idle feedback. "
                "Pin mode, settings, all 16 PT and shared START records and all six profile words on each member",
                "W0a and P2 historical only. P9/P10/P9s and multi-drive runs remain offline for 06",
                "production image: segment position N set target V (promoted, order 0; signed since wired bench 21), speed, driver set "
                "position-mode, io set x1 14 / x2 15 / x0 12 / x3 16 with ASSIGN facts, each read back",
                "triggered trials only (never P2r/P12): check records 1-16, interlocked bench on of the PIN outputs (named "
                "selection members); 60 ms; read state shows the PIN levels; driver read, read config, segment position N "
                "read, read state, io qualification install x0..x3 finite-move; arm segment x0 MODE N [group]; arm trigger "
                "ID mosfet1 50 only after matching every member, record read ID, words, start and endpoint; arm inspect loop with the path guard (W0) -> stop fast; bench off; settle",
                "B1 pt2-deadman: io set input-polarity 8 (X3 = 0), interlocked bench on mosfet2, io set x3 5 (recorded "
                "mapping), x1 14, x2 15, x0 12; arm segment x0 relative 1 pt2-deadman; renewals until 0.5 s, then the "
                "lapse asserts the stop; restore X3 with mosfet2 on, polarity last",
                "W0b/W0c pt2-deadman (promoted signed image): record 1 "
                "= -200 at 60 rpm, then -70000 at 300 rpm, segment position 1 set target V (FC10 [0xFFFF,0xFF38], "
                "[0xFFFE,0xEE90]); the dead-man renewed for the whole run; the signed path guard -> stop fast",
                "P11/P9s (promoted signed image): drive 1 -400*N at 60 rpm (P11), or +400*N, drive 2 -400*N at 90 rpm "
                "and drive 4 +300*N (P9s); records 9-16 = -1500 (1, 4) or +1500 (2) at 15 rpm as sentinels (P3s)",
                "P8/P10 require a confirmed stop requested before each first standstill, selected PINs off by motor_stop "
                "and both observed endpoints short of the completion band",
                "only after a valid run, qualify the selected drive, speed and reference for one bounded 300 rpm return. "
                "Require a successful terminal, exact feedback and two further stable reads. No corrective move",
                "check any profile inverse FC10 echo and readback, then compare all six original words before reselection. "
                "One stop per outstanding member, two idle reads, "
                "trigger first, X3 polarity last, inverse each known change and compare the entire source",
                "progression: P1/P3 before P11/P3s and P9s/P3s. Each sentinel requires its own same-session source"]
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
                "controller-timestamped": "PIN and trigger GPIO times, stop request and output-off times"}
    refusals = []
    if "P2r" in args.cases:
        refusals.append(refusal)
    if len(args.cases) == 1 and args.cases[0] in COMPARISONS:
        cid = args.cases[0]
        bounds["comparison"] = dict(synthetic_only=True, stop_margin=W0_GUARD, observation_ms=10000,
                                    watch_ms=2000, order=comparison_order(cid), max_pulses_per_arm=1,
                                    table=comparison_table(cid, args.address, 0, W0_GUARD))
        commands.extend(["check fresh selected slot and START before each arm, hold through OFF plus 50 ms",
                         "verify standstill and exact serial return, restore START before next selection"])
    if "P12" in args.cases:
        refusals.append("P12: match all five words at 2500 rpm, then require arm refusal without TX, operation or any output ON")
    if refusals:
        commands.extend(refusals)
        expected["sent"] = ". ".join(refusals)
    return write_list, restoration, cases, commands, bounds, expected, left
