#!/usr/bin/env python3
"""Autonomous finite-motion stress run for the free-shaft ESS bench.

Runs randomized finite cases through the ordinary console, within the default
PositionLimits, and classifies every result. A console timeout runs a bounded
USB check, reopens the port and sends one new normal stop if communication
returns. A stall always ends the run, even after a confirmed stop. Signs of
continued motion trigger an immediate safety stop. Other case failures end the
workload after read-only diagnosis. ``--recover`` permits an interlocked reset,
alarm clear if needed, release/enable and verification moves.
Never replays an uncertain write. A motor power cycle is not available here.
With --addresses, each case runs on one drive chosen at random and selected
with useaddr; --cross-reads also reads the other drives while one moves and
fails the run if any of them runs, alarms or changes position.

USB modes (wired bench 18): ``--usb slow-reader`` pauses host reads for
0.5-5 s inside some result waits while output flows (each wait is extended by
its pause); ``--usb saturate`` sends ``--count`` numbered no-motor commands at
the maximum rate, idle and then during a finite move with one ``stop fast``
among them, and reports the uncounted loss (sent - replied - input_dropped).
The host OS, pyserial and USB driver versions go into the summary and every
stall record.

Exit code 0 means the requested work completed, 3 an anomaly or incomplete
run, 4 a USB stall and 5 a failed or unverified recovery.
"""
import argparse
import collections
import ctypes
import gzip
import json
import math
import pathlib
import platform
import random
import subprocess
import sys
import time
from types import SimpleNamespace

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import bench_stress_home as home  # noqa: E402
import bench_records as records  # noqa: E402  (no pyserial import)
import bench_probe as probe  # noqa: E402
from _bench_evidence import check_typed_read  # noqa: E402

IDENTITY = (0x303A, 0x1001, "3C:0F:02:CD:6B:98")
HOME_FACTS = "mechanics rates ramp zero-offset auxiliary inputs"
RUNNING, HOMED, ALARM_BIT, RELEASED = 4, 2, 8, 16

# Soak plan (wired bench 20 item 3). Every bench edge names its role; the plan
# check compares the role with the input functions planned for drives 1, 2
# and 4 at that step (COMMON "Shared outputs"). Function codes: InputFunction.
DRIVES = tuple(records.FIXTURE["input_drives"])
OUTPUTS = dict(records.FIXTURE["outputs"])
TERMINALS = records.TERMINALS
MOTION_FUNCTIONS = frozenset(range(7, 18))  # Start, trigger, speed, JOG, PV, PT, home and selector (COMMON).
STOP_FUNCTIONS = frozenset({5, 6})          # Stop, emergency stop.
SWITCH_FUNCTIONS = frozenset({1, 2, 3})     # Origin, positive limit, negative limit.
INERT = frozenset({0})
# Functions that command no motion on an idle drive: none, origin and limit
# sensors, stops. Release (4) and 7-17 are never admitted outside the case
# (prompt 13 ran its PIN and trigger edges over the baseline origin and limit
# inputs of the other drives).
PASSIVE = INERT | SWITCH_FUNCTIONS | STOP_FUNCTIONS
# Role: (route of the edge, functions admitted on a member's switched terminal,
# functions admitted on every other drive on that line).
ROLES = {
    "attributed_start": ("arm_trigger", MOTION_FUNCTIONS, PASSIVE),
    "selector": ("bench_on", MOTION_FUNCTIONS, PASSIVE),
    "switch": ("bench_on", SWITCH_FUNCTIONS, PASSIVE),
    "stop": ("bench_on", STOP_FUNCTIONS, PASSIVE),
    "negative": ("bench_on", PASSIVE, PASSIVE),
}
RELAYS = ("relay1", "relay2")
RELAY_BUDGET = 10000         # Per relay for the whole set: 10 % of the FTR-B4 rated electrical minimum.
RELAY_MIN_INTERVAL_S = 2.0   # Per relay, no faster than the rated test rate (0.5 Hz).
RESET_CASES = ("mcu_reset", "simple_boot")


def plan_check(steps, relay_used=None, relay_planned=None):
    """Rejections of a soak plan before it starts; an empty list admits it.

    A step has ``case`` and ``role``. ``serial`` steps switch no output. A
    ``reset`` step needs ``interlock`` True. An edge step names ``output``,
    ``route`` (``arm_trigger`` or ``bench_on``), ``members``, the members'
    ``function`` for starts and selectors, and ``assignments``
    {drive: {terminal: function}} of drives 1, 2 and 4 at that step.
    ``relay_used`` (operations since prompt 01) plus ``relay_planned`` must stay
    within RELAY_BUDGET per relay; a plan that switches a relay needs
    ``relay_used``.
    """
    problems = []
    for step in steps:
        name, role = step.get("case"), step.get("role")
        if role == "reset":
            if step.get("interlock") is not True:
                problems.append(f"{name}: reset without the before-reset interlock")
            continue
        if role == "serial":
            continue
        if role not in ROLES:
            problems.append(f"{name}: unknown edge role {role}")
            continue
        route, member_functions, other_functions = ROLES[role]
        if role == "attributed_start" and step.get("route") != "arm_trigger":
            problems.append(f"{name}: raw edge used as the start of an attributed operation")
            continue
        if step.get("route") != route:
            problems.append(f"{name}: route {step.get('route')} does not match role {role}")
            continue
        terminal = OUTPUTS.get(step.get("output"))
        assignments = step.get("assignments") or {}
        if terminal is None or any(set(assignments.get(d) or {}) != set(TERMINALS) for d in DRIVES):
            problems.append(f"{name}: output or planned assignments of drives {DRIVES} incomplete")
            continue
        members = set(step.get("members") or ())
        if role in ("attributed_start", "selector", "switch", "stop") and not members:
            problems.append(f"{name}: {role} edge without members")
            continue
        for drive in DRIVES:
            function = assignments[drive][terminal]
            if drive in members:
                admitted = function in member_functions and (
                    role not in ("attributed_start", "selector") or function == step.get("function"))
            else:
                admitted = function in other_functions
            if not admitted:
                problems.append(f"{name}: drive {drive} {terminal} = {function} does not match role {role}")
    relays = {s.get("output") for s in steps if s.get("output") in RELAYS} | set(relay_planned or ())
    if relays and relay_used is None:
        problems.append("relay operations since prompt 01 not stated")
    for relay in RELAYS:
        total = (relay_used or {}).get(relay, 0) + (relay_planned or {}).get(relay, 0)
        if total > RELAY_BUDGET:
            problems.append(f"{relay}: {total} operations exceed the budget of {RELAY_BUDGET}")
    return problems


def mix_plan(names):
    """Plan steps of a mix: resets carry the interlock this harness always runs."""
    return [dict(case=n, role="reset", interlock=True) if n in RESET_CASES else dict(case=n, role="serial")
            for n in names]


STANDARD = dict(interrupt_finish=50, plain=20, interrupt_stop=10, stop_moving=10, home=7, release_enable=3)
MIXES = {
    "standard": STANDARD,
    "extended": dict(STANDARD, interrupt_finish=25, plain=10, fast_plain=12, fast_interrupt=12,
                     double_interrupt=10, mcu_reset=1, simple=15, simple_boot=2, position_clear=3),
    "limit": dict(limit_plain=30, limit_interrupt=30, limit_stop=15, interrupt_stop=7, home=5,
                  release_enable=3, simple=10),
}


def workload_plan(args, addresses):
    """Resolve the actual draw before opening the console. Keep the seed's case order."""
    excluded, selected = {}, {}
    for name, weight in MIXES[args.mix].items():
        if args.only and args.only != name:
            excluded[name] = "--only"
        elif name in getattr(args, "skip", ()):
            excluded[name] = "--skip"
        elif name == "simple_boot" and 1 not in addresses:
            excluded[name] = "boot zero belongs to node 1"
        else:
            selected[name] = weight
    names = list(selected)
    problems = plan_check(mix_plan(names), getattr(args, "relay_used", None))
    unknown = set(getattr(args, "skip", ())) - MIXES[args.mix].keys()
    if unknown:
        problems.append("unknown --skip cases for this mix: " + ", ".join(sorted(unknown)))
    if getattr(args, "subdivision", None) is not None and set(names).intersection(RESET_CASES):
        problems.append("subdivision trials cannot include controller resets")
    if not names:
        problems.append("no runnable cases in the selected mix")
    return dict(mix=args.mix, cases=names, weights=list(selected.values()), excluded=excluded, problems=problems)


class RelayCounter:
    """Relay operations (``bench`` view ``ons``) of this run, on top of the
    operations recorded before it. ``ons`` counts from boot, so a lower count
    is a controller restart and the earlier session's count is kept."""

    def __init__(self, used=None):
        self.used = dict(used or {})
        self.run = {r: 0 for r in RELAYS}
        self.seen = {}
        self.last_on = {}

    def observe(self, outputs):
        for output in outputs or ():
            name, ons = output.get("name"), output.get("ons")
            if name not in RELAYS or type(ons) is not int:
                continue
            previous = self.seen.get(name)
            if previous is not None:
                self.run[name] += ons - previous if ons >= previous else ons
            self.seen[name] = ons

    def total(self, relay):
        return self.used.get(relay, 0) + self.run[relay]

    def admit(self, relay, now):
        """Seconds to wait before the next ON of ``relay``; Anomaly when the budget is spent."""
        if self.total(relay) + 1 > RELAY_BUDGET:
            raise Anomaly("RELAY_BUDGET", {"relay": relay, "total": self.total(relay)})
        return max(0.0, self.last_on.get(relay, float("-inf")) + RELAY_MIN_INTERVAL_S - now)

    def totals(self):
        return {r: dict(before=self.used.get(r, 0), run=self.run[r], total=self.total(r)) for r in RELAYS}


def declared_wiring_problem(reply, address):
    """Prompt 02's board declaration in force for ``address``: the table
    applied, its masks equal to the fixture, the bench output map applied and
    no host override. Returns the first problem, or None."""
    expected = records._expected_board(address)
    if any(key not in reply for key in ("board", "sources", "fixture", "bench_outputs")):
        return "wiring reply lacks the board declaration or the bench output map"
    if reply["fixture"] != "applied":
        return "board fixture table %s" % reply["fixture"]
    if reply["board"] != expected:
        return "board declaration %s differs from the fixture %s" % (reply["board"], expected)
    if reply.get("bench_output_map") != "applied" or reply["bench_outputs"] != records.expected_bench_outputs():
        return "bench output map differs from the fixture"
    if (reply.get("inputs") or []) + (reply.get("outputs") or []) != expected["inputs"] + expected["outputs"]:
        return "session declarations differ from the board table"
    return None


def option_problems(args):
    """Option combinations refused before the port opens."""
    problems = []
    if getattr(args, "declare_unconnected", False) and getattr(args, "wiring", "as-found") == "declared":
        problems.append("--declare-unconnected contradicts the declared wiring of prompt 02")
    if getattr(args, "cases", None) is not None and args.cases < 1:
        problems.append("--cases needs a positive count")
    if getattr(args, "subdivision", None) is not None:
        if len(args.addresses) != 1 or args.usb == "saturate":
            problems.append("--subdivision needs one drive and a case workload")
        if not 400 <= args.subdivision <= 51200:
            problems.append("--subdivision must be 400..51200")
    if getattr(args, "restore", None) is not None and (
            args.subdivision is None or not 400 <= args.restore <= 51200):
        problems.append("--restore needs --subdivision and an original value in 400..51200")
    return problems


def _serial():
    """pyserial, imported where a port opens, so the tests run without it."""
    import serial
    import serial.tools.list_ports  # noqa: F401  (binds serial.tools)
    return serial


def _pyserial_version():
    try:
        return _serial().__version__
    except ImportError:
        return None


class Anomaly(Exception):
    def __init__(self, kind, detail):
        super().__init__(f"{kind}: {detail}")
        self.kind, self.detail = kind, detail


class Unresponsive(Exception):
    pass


class Console:
    def __init__(self, port, out, ring=6000):
        found = [p for p in _serial().tools.list_ports.comports() if p.device == port]
        if not found or (found[0].vid, found[0].pid, found[0].serial_number) != IDENTITY:
            raise SystemExit(f"{port} is not the recorded bench device")
        self.name, self.out = port, out
        self.ring = collections.deque(maxlen=ring)
        self.buffer = b""
        self.next_id = 1
        self.terminals = {}
        self.replies = {}
        self.retained = []
        self.port = None
        self.pauses = []       # Slow-reader pauses: (host time, seconds).
        self.pause_chance = 0.0
        self.rng = random.Random(0)
        self.open()

    def open(self):
        self.port = _serial().Serial()
        self.port.port = self.name
        self.port.baudrate = 115200
        self.port.timeout = 0.005
        self.port.dtr = self.port.rts = False
        self.port.exclusive = True
        self.port.open()
        self.buffer = b""

    def close(self):
        if self.port:
            self.port.close()

    def reset_mcu(self):
        self.close()
        s = _serial().Serial()
        s.port = self.name
        s.baudrate = 115200
        s.dtr = False
        s.rts = True
        s.open()
        time.sleep(0.15)
        s.rts = False
        time.sleep(0.05)
        s.close()
        for _ in range(40):
            time.sleep(0.25)
            if any(p.device == self.name and p.serial_number == IDENTITY[2] for p in _serial().tools.list_ports.comports()):
                break
        time.sleep(3.0)
        self.terminals.clear()
        self.replies.clear()
        self.retained.clear()
        self.open()

    def pump(self, seconds=0.0):
        end = time.time() + seconds
        while True:
            data = self.port.read(8192)
            if data:
                self.buffer += data
                while b"\n" in self.buffer:
                    line, self.buffer = self.buffer.split(b"\n", 1)
                    text = line.decode("utf-8", "replace").rstrip()
                    if text:
                        self.feed(text)
            if time.time() >= end:
                return

    def feed(self, text):
        self.ring.append((round(time.time(), 3), text))
        if not text.startswith("{"):
            return
        try:
            item = json.loads(text)
        except ValueError:
            return
        ident = item.get("id")
        if ident is None:
            return
        if item.get("type") == "reply":
            self.replies[ident] = item
        else:
            self.terminals[ident] = item

    def send(self, command, wait=1.5):
        ident = self.next_id
        self.next_id += 1
        self.ring.append((round(time.time(), 3), f">> @{ident} {command}"))
        self.port.write(f"@{ident} {command}\n".encode())
        end = time.time() + wait
        while ident not in self.replies:
            self.pump(0.002)
            if time.time() > end:
                raise Unresponsive(command)
        reply = self.replies.pop(ident)
        reply["_id"] = ident
        op = reply.get("operation_id")
        # Selection discards the presence probe. Keep write results on the
        # controller until terminal() has copied the matching record.
        if command == "probe" and op and reply.get("result") == "accepted" and op not in self.retained:
            self.retained.append(op)
        return reply

    def simple(self, command, wait):
        """Wait for one terminal. Subdivision first emits a pending result reply."""
        ident = self.next_id
        self.next_id += 1
        subdivision = command.startswith("subdivision ")
        admitted = None
        self.ring.append((round(time.time(), 3), f">> @{ident} {command}"))
        self.port.write(f"@{ident} {command}\n".encode())
        end = time.time() + wait
        while time.time() < end:
            self.pump(0.002)
            if ident in self.replies:
                reply = self.replies.pop(ident)
                if not subdivision or reply.get("pending") is not True:
                    return reply
                if (admitted or reply.get("command") != "result" or reply.get("ok") is not True or
                        reply.get("command_id") != ident or not probe.Console._operation_id(reply.get("operation_id")) or
                        reply.get("requested") != int(command.split()[1])):
                    raise Anomaly("SUBDIVISION", reply)
                admitted = reply["operation_id"]
            item = self.terminals.get(ident)
            if item and not item.get("pending"):
                if subdivision and (not admitted or admitted != item.get("operation_id")):
                    raise Anomaly("SUBDIVISION", dict(admitted=admitted, terminal=item))
                del self.terminals[ident]
                # Releasing the wrapper also releases its child.
                op = item.get("operation_id")
                if op and item.get("command_id") == ident and op not in self.retained:
                    self.retained.append(op)
                return item
        return None

    def pause(self):
        """Slow reader: no host read for 0.5-5 s; returns the pause length."""
        seconds = round(self.rng.uniform(0.5, 5.0), 2)
        self.pauses.append((round(time.time(), 3), seconds))
        self.ring.append((round(time.time(), 3), f"-- host reads paused {seconds} s"))
        time.sleep(seconds)
        return seconds

    def terminal(self, reply, wait):
        ident = reply["_id"]
        end = time.time() + wait
        if self.pause_chance and self.rng.random() < self.pause_chance:
            end += self.pause()  # The wait is extended by its own pause.
        while ident not in self.terminals:
            self.pump(0.002)
            if time.time() > end:
                return None
        item = self.terminals.pop(ident)
        op = reply.get("operation_id")
        if (op and item.get("operation_id") == op and item.get("command_id") == ident and
                item.get("address") == reply.get("address") and item.get("command") == reply.get("command") and
                op not in self.retained):
            self.retained.append(op)
        return item

    def release_all(self):
        for op in list(self.retained):
            try:
                result = self.send(f"release {op}", 1.0).get("result")
            except Unresponsive:
                return
            if result in ("done", "invalid", "invalid_operation_id"):  # invalid: not retained, nothing to release
                self.retained.remove(op)


def host_info():
    """Host OS, Python, pyserial and the board's USB driver (Windows PnP), for stall records."""
    info = dict(os=platform.platform(), python=platform.python_version(),
                pyserial=_pyserial_version(), driver=None)
    if sys.platform == "win32":
        query = ("Get-CimInstance Win32_PnPSignedDriver | Where-Object { $_.HardwareID -like '*VID_303A&PID_1001*' } | "
                 "Select-Object DeviceName,DriverVersion,DriverProviderName,InfName | ConvertTo-Json -Compress")
        try:
            info["driver"] = subprocess.run(["powershell", "-NoProfile", "-Command", query], capture_output=True,
                                            text=True, timeout=30).stdout.strip() or None
        except (OSError, subprocess.SubprocessError) as error:
            info["driver"] = "unavailable: %s" % error
    return info


def saturation_loss(sent: int, replied: int, dropped_before, dropped_after):
    """Only monotonic uint64 firmware counters can account for unanswered lines."""
    valid = (all(type(v) is int and 0 <= v < 2**64 for v in (dropped_before, dropped_after))
             and dropped_after >= dropped_before)
    dropped = dropped_after - dropped_before if valid else None
    return dict(sent=sent, replied=replied, input_dropped=dropped,
                uncounted=None if dropped is None else sent - replied - dropped)


def keep_awake():
    """Holds off system sleep for this process only; changes no power setting."""
    if sys.platform == "win32":
        ctypes.windll.kernel32.SetThreadExecutionState(0x80000000 | 0x00000001)


def offset(delta, expected):
    """Distance between two 32-bit positions, so negative moves compare like positive ones."""
    d = (delta - expected) & 0xFFFFFFFF
    return min(d, 0x100000000 - d)


def state_fields(item):
    """Flatten one read-state terminal."""
    out = {}
    for block in item.get("state_blocks", []):
        for key in ("raw_motion", "raw_alarm", "raw_inputs", "raw_speed", "position_words", "raw_position"):
            if key in block:
                out[key] = block[key]
    words = out.get("position_words")
    if words:
        out["position"] = (words[0] << 16) | words[1]
    return out


def alarm_free(fields):
    alarm, motion = fields.get("raw_alarm"), fields.get("raw_motion")
    return (type(alarm) is int and alarm == 0 and type(motion) is int
            and 0 <= motion <= 0xFFFF and not motion & ALARM_BIT)


def stationary(fields):
    speed = fields.get("raw_speed")
    return alarm_free(fields) and not fields["raw_motion"] & RUNNING and type(speed) is int and speed == 0


def stop_reply_matches(reply, attempt):
    return (reply.get("id") == reply.get("_id") == attempt["command_id"] and
            reply.get("address") == attempt["address"] and reply.get("command") == "stop")


def stop_unavailable(reply, attempt):
    """Only a matching refusal before admission can leave a fresh stop available."""
    return (stop_reply_matches(reply, attempt) and reply.get("ok") is False and
            reply.get("result") == "unavailable" and reply.get("operation_id") == 0 and
            not records._uncertain(reply))


def stop_confirmed(reply, item, address, policy="normal"):
    """A checked stop of the requested drive and policy with RUNNING clear."""
    if not item or item.get("ok") is not True:
        return False
    try:
        probe.Console._check_action(item, "stop", address, policy)
        probe.Console._check_host_serial(item)
    except probe.BenchError:
        return False
    return bool(
        reply.get("ok") is True and reply.get("result") == "accepted"
        and item.get("type") == "action" and (item.get("host_serial") or {}).get("known") is True
        and item.get("id") == reply.get("_id") and item.get("command_id") == reply.get("_id")
        and reply.get("operation_id") and item.get("operation_id") == reply["operation_id"]
        and item.get("action_kind") == "stop" and item.get("stop_policy") == policy
        and item.get("target") == address and item.get("address") == address
        and item.get("state") == "succeeded" and item.get("outcome") == "observed"
        and item.get("execution") == "acknowledged" and item.get("completion") == "observed"
        and item.get("observation_known") is True and alarm_free(item) and not item["raw_motion"] & RUNNING)


class Run:
    timer = time
    address = 1  # Selected drive; tools built without __init__ keep node 1.
    pending_stop = None
    safety_attempted = False
    safety_confirmed = False
    home_due = profile_due = restore_pending = False
    home_pending = subdivision_pin = pending_write = None
    profile_source = None
    staged_profile = None
    release_due = False
    release_source = None
    enable_attempted = False
    cleanup_started = False
    last_operation = 0
    last_profile_us = 0
    read_binding = None
    emergency_address = None

    def __init__(self, args, *, console=None, timer=time):
        self.timer = timer
        self.args = args
        self.addresses = args.addresses
        self.address = self.addresses[0]
        self.selected = None
        self.profile_pin = None
        self.profile_checks = {}
        self.reset_profiles = {}
        self.profile_due = False
        self.restore_pending = False
        self.auxiliary_ready = set()
        self.home_pins = {}
        self.cleanup_errors = []
        self.operations = []
        self.stops = {}
        self.read_ids = {}
        self.positions = {}
        self.per_drive = collections.Counter()
        self.out = pathlib.Path(args.out)
        self.out.mkdir(parents=True, exist_ok=True)
        self.random = random.Random(args.seed)
        self.console = Console(args.port, self.out) if console is None else console
        self.cases = open(self.out / "cases.csv", "a", encoding="utf-8")
        self.counts = collections.Counter()
        self.anomalies = []
        self.usb_stalls = []
        self.health = None
        self.subdivision, self.ceiling = 1000, 2000
        self.started = self.timer.time()
        self.moved = 0
        self.host = host_info() if console is None else dict(synthetic=True)
        self.completed = 0
        self.active_s, self.rest_s, self.ended = 0.0, 0.0, "preflight"
        self.by_design = set()     # Drives that move by design in the current case.
        self.group_active = False  # A group operation of the current case may be moving.
        self.relays = RelayCounter(getattr(args, "relay_used", None))
        self.plan = None
        if getattr(args, "usb", "off") == "slow-reader":
            self.console.pause_chance = 0.3
            self.console.rng = random.Random(args.seed)

    def new_operation(self, reply, field="operation_id"):
        """Check IDs in admission order. A move terminal can arrive after its stop."""
        operation = reply.get(field)
        if not probe.Console._operation_id(operation) or operation <= self.last_operation:
            return False
        self.last_operation = operation
        return True

    # Reads
    def read(self, kind, wait=2.0):
        reply = self.console.send(f"read {kind}")
        if reply.get("result") == "results_full":
            self.console.release_all()
            reply = self.console.send(f"read {kind}")
        if reply.get("ok") is not True:
            raise Anomaly("READ_REFUSED", f"read {kind}: {reply.get('result')}")
        item = self.console.terminal(reply, wait)
        self.console.release_all()
        if item is None or item.get("ok") is not True:
            raise Anomaly("READ_FAILED", f"read {kind}: {item and item.get('outcome')}")
        parts = kind.split()
        if parts[0] in ("config", "state"):
            address = int(parts[1]) if len(parts) == 2 else self.address
            if (reply.get("result") != "accepted" or item.get("type") != "read" or
                    not self.new_operation(reply) or item.get("operation_id") != reply["operation_id"] or
                    item.get("id") != reply["_id"] or item.get("command_id") != reply["_id"] or
                    item.get("target") != address):
                raise Anomaly("READ_FAILED", f"unmatched read {kind} receipt")
            try:
                check_typed_read(item, parts[0], address)
                probe.Console._check_host_serial(item)
            except probe.BenchError as error:
                raise Anomaly("READ_FAILED", str(error)) from error
            binding = item["generation"], item.get("host_serial") or {}
            if binding[1].get("known") is not True or (self.read_binding and binding != self.read_binding):
                raise Anomaly("READ_FAILED", "binding or host serial changed")
            self.read_binding = binding
            pin = getattr(self, "profile_pin", None)
            if pin and pin[0] == address and (item["generation"] != pin[3] or
                    (item.get("host_serial") or {}).get("generation") != pin[1]):
                raise Anomaly("READ_FAILED", "profile binding or serial generation changed")
            if hasattr(self, "read_ids"):
                self.read_ids[kind] = item["operation_id"]
        return item

    def state(self, check=True):
        fields = state_fields(self.read("state"))
        if check and fields.get("raw_alarm"):
            raise Anomaly("ALARM", fields)
        return fields

    def read_other(self, address):
        return state_fields(self.read(f"state {address}"))

    def require_standstill(self, *, released=False, position=None):
        samples = []
        for _ in range(2):
            fields = self.state()
            samples.append(fields)
            if position is None:
                position = fields.get("position")
            if (not stationary(fields) or bool(fields["raw_motion"] & RELEASED) != released or
                    type(position) is not int or fields.get("position") != position):
                raise Anomaly("NOT_SETTLED", samples)
        return tuple(samples)

    def cross_read(self):
        """One read of another drive: it must stay stopped, alarm-free and in place,
        unless the current case moves it by design (then alarm-free only)."""
        others = [a for a in getattr(self, "addresses", [self.address]) if a != self.address]
        if not getattr(self.args, "cross_reads", False) or not others:
            return
        other = self.random.choice(others)
        fields = self.read_other(other)
        self.counts["cross_read"] += 1
        if hasattr(self, "peer_reads"):
            self.peer_reads.append(dict(address=other, operation_id=self.read_ids.get(f"state {other}"),
                                        fields=fields))
        known = self.positions.get(other)
        if other in getattr(self, "by_design", ()):
            if not alarm_free(fields):
                raise Anomaly("OTHER_DRIVE", {"address": other, "fields": fields, "by_design": True,
                                              "moving": self.address})
            return
        if (not stationary(fields) or type(fields.get("position")) is not int or
                (known is not None and fields["position"] != known)):
            self.emergency_address = other
            raise Anomaly("OTHER_DRIVE", {"address": other, "fields": fields, "expected_position": known,
                                          "moving": self.address})
        self.positions[other] = fields["position"]

    def settled_position(self, hold=2.0, limit=8.0):
        """Position of the selected drive once unchanged for `hold` seconds.

        After a stop, firmware 0x0029 can still change its reported position by
        one increment for about 1.5 s. Other drives are compared with this value.
        """
        first = self.timer.monotonic()
        since = position = None
        while True:
            fields = self.state()
            now = self.timer.monotonic()
            current = fields.get("position")
            if (now - first > limit or type(current) is not int or not alarm_free(fields)
                    or fields["raw_motion"] & RUNNING or type(fields.get("raw_speed")) is not int):
                raise Anomaly("NOT_SETTLED", {"address": self.address, "fields": fields})
            # A residual speed word can outlast RUNNING. Start the hold at the first zero.
            if position is not None and (current != position or fields["raw_speed"]):
                self.counts["settle_change"] += 1
            if fields["raw_speed"]:
                since = None
            elif since is None or current != position:
                since = now
            elif now - since >= hold:
                return current
            position = current
            self.console.pump(0.25)

    def profile_view(self):
        """Bounded observation of the existing request. Never retry a write."""
        for _ in range(100):
            view = self.console.send("motion-profile inspect")
            if (view.get("ok") is not True or type(view.get("pending")) is not bool or
                    type(view.get("saved")) is not bool or
                    view.get("execution_unknown") is not False or view.get("write_execution_unknown") is not False):
                raise Anomaly("PROFILE_READ", view)
            if not view["pending"]:
                if view.get("restore_unsettled") is not False:
                    raise Anomaly("PROFILE_READ", view)
                return view
            self.console.pump(0.01)
        raise Anomaly("PROFILE_READ", "profile read still pending")

    def profile_binding(self):
        wiring = self.console.send("wiring")
        if (wiring.get("ok") is not True or wiring.get("address") != self.selected or
                type(wiring.get("generation")) is not int or wiring["generation"] <= 0):
            raise Anomaly("PROFILE_BINDING", wiring)
        return wiring["generation"]

    def read_profile(self, *, restore=False):
        """Keep the original six words across all cases on this selection."""
        if restore and (not self.profile_pin or not self.profile_due or self.restore_pending):
            raise Anomaly("PROFILE_CHANGED", "no eligible inverse")
        binding = self.profile_binding()
        if self.profile_pin and self.profile_pin[3] != binding:
            raise Anomaly("PROFILE_BINDING", binding)
        action = "restore" if restore else "read"
        if restore:
            self.restore_pending = True
        reply = self.console.send("motion-profile " + action)
        if reply.get("ok") is not True or reply.get("pending") is not True:
            raise Anomaly("PROFILE_READ", reply)
        self.console.pump(0.05)
        view = self.profile_view()
        try:
            probe.Console.checked_motion_profile("inspect", view)
        except probe.BenchError as error:
            raise Anomaly("PROFILE_READ", str(error)) from error
        earliest = view["write_closure_earliest_us"] if restore else view["closure_earliest_us"]
        if (not view["session_ok"] or view["address"] != self.selected or earliest < self.last_profile_us or
                view.get("binding_generation") != binding or
                view["restored"] != restore or (restore and (
                    view["write_binding_generation"] != binding or
                    view["write_serial_generation"] != view["serial_generation"] or
                    not view["write_reply_hex"].lower().startswith(f"{self.selected:02x}1000210005")))):
            raise Anomaly("PROFILE_READ", view)
        pin = (self.selected, view["serial_generation"], tuple(view["original"]), binding)
        if self.profile_pin is None:
            if restore or view["original"] != view["current"]:
                raise Anomaly("PROFILE_CHANGED", view)
            self.profile_pin = pin
            self.profile_source = reply.get("_id")
        elif self.profile_pin != pin:
            raise Anomaly("PROFILE_CHANGED", view)
        self.last_profile_us = view["delivered_us"]
        return view

    def finish_profile(self, position=None):
        """Only a successful, settled case can restore its own five profile words."""
        if not self.profile_due:
            return
        if self.restore_pending or self.pending_write or self.pending_stop or not self.profile_pin:
            raise Anomaly("PROFILE_CHANGED", self.profile_pin)
        self.read("config")
        before = self.read_profile()
        evidence = self.profile_checks[self.address]
        evidence["before"] = before["current"]
        if before["current"][0] != before["original"][0]:
            raise Anomaly("PROFILE_CHANGED", before)
        evidence["standstill"] = self.require_standstill(position=position)
        if before["current"] != before["original"]:
            if before["current"][1:] != self.staged_profile:
                raise Anomaly("PROFILE_CHANGED", before)
            result = self.read_profile(restore=True)
            evidence.update(write=result["write_tx_hex"], echo=result["write_reply_hex"])
            if (result["current"] != result["original"] or
                    result["write_configuration_generation"] != before["configuration_generation"] or
                    result["configuration_generation"] != before["configuration_generation"] + 1):
                raise Anomaly("PROFILE_CHANGED", result)
            self.read("config")
            fresh = self.read_profile()
            if (fresh["current"] != fresh["original"] or
                    fresh["configuration_generation"] != result["configuration_generation"]):
                raise Anomaly("PROFILE_CHANGED", fresh)
            evidence["after_restore"] = self.require_standstill(position=evidence["standstill"][0]["position"])
            self.restore_pending = False
            self.counts["profile_restores"] += 1
        else:
            fresh = before
        evidence.update(readback=fresh["current"], rx=fresh["rx_hex"], verified=True)
        self.profile_due = False

    def check_saved_profile(self):
        """Require a fresh match before losing the only restoration source."""
        if self.restore_pending:
            raise Anomaly("PROFILE_CHANGED", "unconfirmed restoration")
        view = self.profile_view()
        if not view["saved"] and self.profile_pin is None:
            return False
        if (not view["saved"] or self.profile_pin is None or view.get("address") != self.selected or
                view.get("serial_generation") != self.profile_pin[1] or view.get("original") != list(self.profile_pin[2])):
            raise Anomaly("PROFILE_CHANGED", view)
        fresh = self.read_profile()
        if fresh["current"] != fresh["original"]:
            raise Anomaly("PROFILE_CHANGED", fresh)
        return True

    def release_profile(self):
        if self.check_saved_profile():
            forgotten = self.console.send("motion-profile forget")
            if forgotten.get("ok") is not True or forgotten.get("saved") is not False:
                raise Anomaly("SELECT", ("motion-profile forget", forgotten.get("result")))
            self.profile_pin = self.profile_source = None

    def select(self, address, force=False):
        """Never discard an unverified profile to select another drive."""
        if address == self.selected and not force:
            return
        self.require_clean()
        self.console.release_all()
        self.release_profile()
        reply = self.console.send(f"useaddr {address}")
        if not reply.get("ok"):
            raise Anomaly("SELECT", (f"useaddr {address}", reply.get("result")))
        self.address = self.selected = address
        self.read_binding = None
        if getattr(self.args, "wiring", "as-found") == "declared":
            # Prompt 02's board table states every X terminal and drive 4's Y0
            # connected; useaddr restores it, so it is checked, never declared.
            problem = declared_wiring_problem(self.console.send("wiring"), address)
            if problem:
                raise Anomaly("SELECT", ("wiring", f"drive {address}: {problem}"))
        elif getattr(self.args, "declare_unconnected", False):
            # useaddr resets the host's wiring declarations to the board table or
            # the default. "Nothing wired" is a stated fixture fact, never a drive
            # change; it is refused when the immutable board declaration says a
            # terminal is connected, when the table is invalid, or when the image
            # does not report the board declaration.
            current = self.console.send("wiring")
            board = current.get("board")
            if "board" not in current or "fixture" not in current:
                raise Anomaly("SELECT", ("wiring", "reply lacks the board declaration"))
            if current.get("fixture") == "invalid":
                raise Anomaly("SELECT", ("wiring", "board fixture table invalid: " + str(current.get("fixture_error"))))
            if isinstance(board, dict) and 2 in board.get("inputs", []) + board.get("outputs", []):
                raise Anomaly("SELECT", ("wiring", f"board declares connected terminals on drive {address}"))
            for terminal in ("x0", "x1", "x2", "x3", "y0", "y1"):
                declared = self.console.send(f"wiring {terminal} unconnected")
                if not declared.get("ok"):
                    raise Anomaly("SELECT", (f"wiring {terminal} unconnected", declared.get("result")))
        self.console.send("probe", 3.0)
        self.console.pump(0.05)
        self.console.release_all()
        if address not in self.auxiliary_ready or address in getattr(self, "home_pins", {}):
            self.prepare_auxiliary()
            self.auxiliary_ready.add(address)

    def require_clean(self):
        if self.pending_stop is not None or (self.safety_attempted and not self.safety_confirmed):
            raise Anomaly("RESET_INTERLOCK", "unconfirmed stop")
        if self.profile_due or self.restore_pending:
            raise Anomaly("PROFILE_CHANGED", "unverified profile")
        if self.release_due or self.home_due or self.home_pending or self.pending_write or (
                self.subdivision_pin and not self.subdivision_pin["verified"]):
            raise Anomaly("CLEANUP_PENDING", "unverified drive change")

    def after_reset(self):
        """A controller reset selects node 1 again; restore this run's selection."""
        self.require_clean()
        self.last_operation = self.last_profile_us = 0
        self.selected = None
        self.profile_pin = self.profile_source = None
        self.profile_due = False
        self.auxiliary_ready.clear()
        self.select(self.address, force=True)

    def checked_profile(self):
        config = self.read("config")
        before, _ = self.require_standstill()
        view = self.read_profile()
        if view["original"] != view["current"]:
            raise Anomaly("PROFILE_CHANGED", view)
        if (not self.profile_source or config["generation"] != view.get("binding_generation") or
                (config.get("host_serial") or {}).get("generation") != view["serial_generation"]):
            raise Anomaly("PROFILE_BINDING", config)
        return config, before, view

    def prepare(self, *, after_reset=False):
        config, before, view = self.checked_profile()
        if after_reset:
            original = self.reset_profiles[self.address]["pin"][2]
            if tuple(view["original"]) != original:
                raise Anomaly("PROFILE_CHANGED", {"before_reset": original, "after_reset": view["original"]})
            if (type(self.profile_source) is not int or
                    any(self.profile_source <= pin["source_id"] for pin in self.reset_profiles.values())):
                raise Anomaly("PROFILE_SOURCE", "stale post-reset read")
        # This standalone tool has no input for the independent activation witness.
        if records.needs_activation(self.address, view["original"][0]):
            raise Anomaly("PROFILE_READINESS", "drive 4 word 30 needs independent minimum and activation evidence")
        if view.get("start_speed_relation_required") is not False and not view.get("start_speed_relation_valid"):
            raise Anomaly("PROFILE_READINESS", "independent start-speed evidence required")
        order = config["config"]["raw"]["word_order"]
        # Match buildWritePositionProfile before changing any of its five words.
        if order != 0:
            raise Anomaly("PROFILE_ORDER", order)
        _, accel, decel, rpm, high, low = view["original"]
        if accel > 2000 or decel > 2000 or rpm > 3000:
            raise Anomaly("PROFILE_RANGE", view["original"])
        if offset((high << 16) | low, 0) > 0x0FFFFFFF:
            raise Anomaly("PROFILE_TARGET_RANGE", view["original"])
        self.staged_profile = None
        # A lost move reply must not leave the previous case marked verified.
        self.profile_checks[self.address] = dict(pin=self.profile_pin, source_id=self.profile_source,
                                                configuration_id=config["operation_id"], verified=False)
        self.profile_due = True
        return before

    def settle(self, limit):
        """Sample until not RUNNING. Returns samples; never sends a stop."""
        samples = []
        end = self.timer.time() + limit
        while True:
            fields = self.state(check=False)
            samples.append((round(self.timer.time() - self.t0, 3), fields.get("raw_motion"), fields.get("raw_speed"), fields.get("position"), fields.get("raw_alarm")))
            if fields.get("raw_alarm"):
                raise Anomaly("ALARM", samples[-8:])
            if not fields.get("raw_motion", 0) & RUNNING:
                return samples
            if self.timer.time() > end:
                raise Anomaly("RUNNING_STUCK", samples[-8:])
            self.cross_read()
            self.console.pump(self.random.uniform(0.05, 0.25))

    def before_motion(self):
        if self.pending_stop is not None or self.pending_write:
            raise Anomaly("CLEANUP_PENDING", "unresolved operation")
        if hasattr(self, "stops"):
            self.stops.pop(self.address, None)
        self.safety_attempted = self.safety_confirmed = False

    def reserve_stop(self, address, policy):
        if not hasattr(self, "stops"):
            self.stops = {}
        if address in self.stops or self.pending_stop == address:
            raise Anomaly("STOP_FAILED", "stop already attempted")
        record = self.stops[address] = dict(address=address, policy=policy, confirmed=False,
                                            command_id=getattr(self.console, "next_id", None))
        if address == self.address:
            self.pending_stop = address
        return record

    def checked_stop(self, reply, item, address, policy):
        if (not stop_reply_matches(reply, self.stops[address]) or
                not stop_confirmed(reply, item, address, policy) or not self.new_operation(reply)):
            return False
        if self.read_binding and (item["generation"], item.get("host_serial")) != self.read_binding:
            return False
        if address != self.address:
            return True
        if self.home_due:
            source = self.home_pins[address]
            return item["generation"] == source["binding"] and item.get("host_serial") == source["serial"]
        pin = getattr(self, "profile_pin", None)
        if pin:
            return item["generation"] == pin[3] and (item.get("host_serial") or {}).get("generation") == pin[1]
        if self.subdivision_pin:
            source = self.subdivision_pin["original"]
            return item["generation"] == source["binding"] and item.get("host_serial") == source["serial"]
        return True

    def stop(self, policy):
        record = self.reserve_stop(self.address, policy)
        reply = record["reply"] = self.console.send(f"stop {policy} {self.address}")
        if not reply.get("ok"):
            if stop_unavailable(reply, record):
                self.pending_stop = None
                record["before_tx"] = True
            raise Anomaly("STOP_REFUSED", reply.get("result"))
        item = record["terminal"] = self.console.terminal(reply, 7.0)
        if item is None:
            raise Anomaly("STOP_NO_TERMINAL", policy)
        if not self.checked_stop(reply, item, self.address, policy):
            raise Anomaly("STOP_FAILED", item)
        record["confirmed"] = True
        self.pending_stop = None
        if self.pending_write and self.pending_write["command"].startswith("move relative"):
            self.finish_move(2.0, stopped=True)
        self.console.pump(0.05)
        return item

    def admitted(self, reply, ident, command):
        return (reply.get("ok") is True and reply.get("result") == "accepted"
                and reply.get("id") == reply.get("_id") == ident and reply.get("command") == command
                and reply.get("address") == self.address and type(reply.get("operation_id")) is int
                and reply["operation_id"] > 0)

    def begin_write(self, command):
        op = dict(command=command, command_id=self.console.next_id, address=self.address)
        self.operations.append(op)
        self.pending_write = op
        return op

    def terminal_for(self, op, wait):
        reply = op["reply"]
        item = op["terminal"] = self.console.terminal(reply, wait)
        if (not item or item.get("command") != reply["command"] or item.get("id") != op["command_id"] or
                item.get("command_id") != op["command_id"] or item.get("operation_id") != reply["operation_id"] or
                item.get("address") != self.address or item.get("target") != self.address):
            raise Anomaly("UNMATCHED_TERMINAL", op)
        probe.Console._check_host_serial(item, self.read_binding and self.read_binding[1])
        if self.profile_pin and (item.get("generation") != self.profile_pin[3] or
                                 (item.get("host_serial") or {}).get("generation") != self.profile_pin[1]):
            raise Anomaly("PROFILE_BINDING", item)
        return item

    def start_move(self, steps, rpm):
        self.before_motion()
        self.t0 = self.timer.time()
        command = f"move relative {steps} steps native {rpm} configured"
        if getattr(self.args, "usb", None) == "saturate":
            return self.console.send(command)
        op = self.begin_write(command)
        reply = op["reply"] = self.console.send(command)
        if not self.admitted(reply, op["command_id"], "move-relative") or not self.new_operation(reply):
            raise Anomaly("MOVE_REFUSED", reply)
        return reply

    def finish_move(self, wait, *, stopped=False, replacement=None):
        op = self.pending_write
        item = self.terminal_for(op, wait)
        probe.Console._check_move(item, self.address, tuple(op["command"].split()[2:]))
        interrupted = item["outcome"] == "cancelled" and stopped and item["interrupted_by_stop"]
        if replacement:
            stored = replacement["stored"]
            if (item["outcome"] != "cancelled" or item.get("relation") != replacement["relation"] or
                    item["configuration_generation"] != replacement["configuration_generation"] or
                    replacement["move_kind"] != "relative" or stored["start_speed"] != self.profile_pin[2][0] or
                    stored["word_order"] != 0 or replacement["staging_words"] != item["staging_words"]):
                raise Anomaly("INTERRUPT_FAILED", replacement)
            interrupted = True
        if (item.get("type") != "move" or not item["staging_applied"] or
                item["setup_execution"] != "acknowledged" or item["execution"] != "acknowledged" or
                not (item["ok"] or interrupted)):
            raise Anomaly("MOVE_FAILED", item)
        self.staged_profile = item["staging_words"]
        self.pending_write = None
        return item

    def interrupt(self, original):
        move = self.pending_write
        op = self.begin_write(f"position interrupt {original}")
        reply = op["reply"] = self.console.send(op["command"])
        if (reply.get("ok") is False and not records._uncertain(reply) and not reply.get("operation_id")
                and reply.get("id") == reply.get("_id") == op["command_id"] and
                reply.get("command") == "position-interrupt" and reply.get("address") == self.address):
            self.pending_write = move
            self.counts["interrupt_refused"] += 1
            return reply
        if not self.admitted(reply, op["command_id"], "position-interrupt") or not self.new_operation(reply):
            raise Anomaly("INTERRUPT_ADMISSION", reply)
        item = self.terminal_for(op, 2.0)
        probe.Console._check_position_interrupt(item, self.address, original)
        if item["execution"] != "acknowledged" or not item["relation"]["observation_superseded"]:
            raise Anomaly("INTERRUPT_FAILED", item)
        self.pending_write = move
        if move:
            self.finish_move(2.0, replacement=item)
        return reply

    def duration(self, steps, rpm):
        return steps / (rpm * self.subdivision / 60) + 0.2

    @property
    def tolerance(self):
        """20 increments at subdivision 1000; one 4,000-count encoder count is subdivision/4000 increments."""
        return max(20, 2 * self.subdivision // 4000 + 8)

    def configure_inputs(self, config, state):
        """Install the actual four settings facts for this selected, inactive fixture."""
        inputs = config["inputs"]
        if (len(inputs) != 4 or config["raw"]["input_polarity"] or state.get("raw_inputs") != 0 or
                any(p.get("known") is not True or p["function"] > 3 for p in inputs)):
            raise Anomaly("CONFIGURE_INPUTS", inputs)
        if all(p.get("wiring") == 1 for p in inputs):
            return []
        ids = []
        for i, p in enumerate(inputs):
            args = (str(self.address), f"x{i}", str(p["function"]), "0", "configure", "unknown")
            handle = SimpleNamespace(command="io-qualification-install", host_args=args)
            reply = self.console.send("io qualification install " + " ".join(args))
            try:
                probe.Console._check_io_qualification(handle, reply)
            except probe.BenchError as error:
                raise Anomaly("CONFIGURE_INPUTS", str(error)) from error
            if (reply.get("ok") is not True or reply.get("command") != handle.command or
                    reply.get("id") != reply.get("_id")):
                raise Anomaly("CONFIGURE_INPUTS", reply)
            ids.append(reply["_id"])
        return ids

    def subdivision_read(self):
        item = self.read("config")
        serial = item.get("host_serial") or {}
        binding = self.profile_binding()
        value = item["config"]["raw"]["subdivision"]
        if (self.address != self.selected or item["generation"] != binding or
                serial.get("known") is not True or not 400 <= value <= 51200):
            raise Anomaly("SUBDIVISION_SOURCE", item)
        return dict(address=self.address, binding=binding, serial=serial, source=item["operation_id"],
                    command_id=item["command_id"], value=value, rx=item["steps"][0]["rx"], config=item["config"])

    def set_subdivision(self, value, *, restore=False):
        """One checked RAM setter. A missing terminal leaves the operation pinned."""
        if self.pending_write or self.pending_stop or self.profile_due or self.home_due:
            raise Anomaly("CLEANUP_PENDING", "subdivision")
        current = self.subdivision_read()
        pin = self.subdivision_pin
        if restore:
            if not pin or pin["verified"] or pin.get("inverse") or value != pin["original"]["value"]:
                raise Anomaly("SUBDIVISION", "no eligible inverse")
            self.check_subdivision(current, pin["requested"])
        else:
            if pin and not pin["verified"]:
                raise Anomaly("SUBDIVISION", "previous trial still unresolved")
            if pin:
                self.check_subdivision(current, pin["original"]["value"])
            if (not 400 <= value <= 51200 or len(self.addresses) != 1 or
                    self.args.restore not in (None, current["value"])):
                raise Anomaly("SUBDIVISION", dict(source=current, restore=self.args.restore))
            pin = self.subdivision_pin = dict(original=current, requested=value, verified=True)
        _, state = self.require_standstill()
        if current["value"] != value:
            facts = self.configure_inputs(current["config"], state)
            key = "inverse" if restore else "change"
            op = pin[key] = dict(command_id=self.console.next_id, value=value, configure_ids=facts)
            pin["verified"] = False
            self.pending_write = op
            item = op["terminal"] = self.console.simple(f"subdivision {value}", 8.0)
            if (not item or item.get("ok") is not True or item.get("type") != "subdivision" or
                    item.get("command") != "subdivision" or
                    item.get("pending") is not False or item.get("uncertain") is not False or
                    item.get("id") != op["command_id"] or item.get("command_id") != op["command_id"] or
                    not self.new_operation(item) or not self.new_operation(item, "driver_operation_id") or
                    item.get("status") != "OK" or item.get("requested") != value or item.get("readback") != value):
                raise Anomaly("SUBDIVISION", op)
            self.console.release_all()
            fresh = op["readback"] = self.subdivision_read()
            self.check_subdivision(fresh, value)
            self.pending_write = None
        settings_id = self.console.next_id
        settings = self.console.simple("settings", 5.0) or {}
        self.console.release_all()
        actual = settings.get("actual") or {}
        ceiling = settings.get("maximum_position_rpm")
        if (settings.get("type") != "motor_settings" or settings.get("ok") is not True or
                settings.get("command") != "settings" or settings.get("status") != "OK" or
                settings.get("command_id") != settings_id or settings.get("id") != settings_id or
                not self.new_operation(settings) or
                settings.get("address") != self.address or settings.get("pending") is not False or
                actual.get("config_known") is not True or actual.get("subdivision") != value or
                ceiling != min(2000, 3000000 // value)):
            raise Anomaly("CEILING", dict(subdivision=value, settings=settings))
        self.subdivision, self.ceiling = value, ceiling
        pin["ceiling"] = ceiling
        pin["settings_id"] = settings["operation_id"]
        if restore:
            self.require_standstill()
            pin["verified"] = True

    def check_subdivision(self, current, expected):
        source = self.subdivision_pin["original"]
        if (current["value"] != expected or
                any(current[k] != source[k] for k in ("address", "binding", "serial"))):
            raise Anomaly("SUBDIVISION_SOURCE", current)

    def finish_subdivision(self):
        pin = self.subdivision_pin
        if pin and not pin["verified"]:
            # The firmware binds the saved profile to the entire raw configuration.
            if self.profile_pin:
                self.release_profile()
            self.set_subdivision(pin["original"]["value"], restore=True)

    def limit_rpm(self):
        return self.random.choice([self.ceiling, self.ceiling, self.ceiling - 1, min(600, self.ceiling)])

    def case_limit_plain(self):
        """At the policy ceiling: min(2000 rpm, 50,000 increments/s)."""
        turns = self.random.choice([0.25, 1, 5, 20])
        steps, rpm = int(turns * self.subdivision), self.limit_rpm()
        before = self.prepare()
        self.start_move(steps, rpm)
        self.finish_move(self.duration(steps, rpm) + 5)
        after = self.state()
        delta = (after["position"] - before["position"]) & 0xFFFFFFFF
        if abs(delta - steps) > self.tolerance or after["raw_motion"] & RUNNING:
            raise Anomaly("POSITION", {"steps": steps, "rpm": rpm, "subdivision": self.subdivision, "delta": delta, "motion": after["raw_motion"], "speed": after.get("raw_speed")})
        self.moved += steps
        return f"sub={self.subdivision} steps={steps} rpm={rpm} rate={rpm * self.subdivision // 60} delta={delta}"

    def case_limit_interrupt(self):
        return f"sub={self.subdivision} " + self.interrupt_finish(5 * self.subdivision, self.limit_rpm())

    def case_limit_stop(self):
        steps, rpm = 10 * self.subdivision, self.limit_rpm()
        self.prepare()
        self.start_move(steps, rpm)
        self.console.pump(self.random.uniform(0.05, min(1.5, self.duration(steps, rpm) * 0.8)))
        policy = self.random.choice(["normal", "fast"])
        self.stop(policy)
        after = self.state()
        if after["raw_motion"] & RUNNING:
            raise Anomaly("RUNNING_AFTER_STOP", after)
        self.console.release_all()
        return f"sub={self.subdivision} policy={policy} rpm={rpm}"

    # Cases
    def case_plain(self):
        steps = self.random.choice([100, 500, 1000, 3000]) * self.random.choice([1, -1])
        rpm = self.random.choice([60, 60, 120, 300])
        before = self.prepare()
        self.start_move(steps, rpm)
        item = self.finish_move(self.duration(abs(steps), rpm) + 5)
        if item.get("position_mismatch"):
            self.counts["position_mismatch"] += 1
        after = self.state()
        delta = (after["position"] - before["position"]) & 0xFFFFFFFF
        if offset(delta, steps) > self.tolerance or after["raw_motion"] & RUNNING:
            raise Anomaly("POSITION", {"steps": steps, "delta": delta, "motion": after["raw_motion"], "speed": after.get("raw_speed")})
        self.moved += abs(steps)
        return f"steps={steps} rpm={rpm} delta={delta}"

    def case_interrupt_finish(self):
        """Interrupt the move, let it finish, then check a stop."""
        return self.interrupt_finish(self.random.choice([1000, 3000, 3000, 3000]), self.random.choice([60, 60, 60, 120]))

    def case_fast_interrupt(self):
        """The same shape near the rate limit: 2,000 rpm is 33,333 increments/s at subdivision 1000."""
        return self.interrupt_finish(self.random.choice([10000, 30000]), self.random.choice([600, 1000, 2000]))

    def case_fast_plain(self):
        steps = self.random.choice([3000, 10000, 30000]) * self.random.choice([1, -1])
        rpm = self.random.choice([600, 1000, 2000])
        before = self.prepare()
        self.start_move(steps, rpm)
        self.finish_move(self.duration(abs(steps), rpm) + 5)
        after = self.state()
        delta = (after["position"] - before["position"]) & 0xFFFFFFFF
        if offset(delta, steps) > self.tolerance or after["raw_motion"] & RUNNING:
            raise Anomaly("POSITION", {"steps": steps, "rpm": rpm, "delta": delta, "motion": after["raw_motion"], "speed": after.get("raw_speed")})
        self.moved += abs(steps)
        return f"steps={steps} rpm={rpm} delta={delta}"

    def case_double_interrupt(self):
        """Interrupts the restarted move again. Refusal is a valid outcome and is counted."""
        steps, rpm = 3000, self.random.choice([60, 120])
        duration = self.duration(steps, rpm)
        before = self.prepare()
        reply = self.start_move(steps, rpm)
        current = reply["operation_id"]
        interrupts = 0
        refused = None
        for _ in range(self.random.choice([2, 2, 3])):
            self.console.pump(self.random.uniform(0.05, duration * 0.8))
            interrupt = self.interrupt(current)
            if not interrupt.get("ok"):
                refused = interrupt.get("result")
                if self.pending_write:
                    self.finish_move(duration + 5)
                break
            interrupts += 1
            current = interrupt["operation_id"]
        self.settle(duration * (interrupts + 1) + 3)
        settled = self.state()
        delta = (settled["position"] - before["position"]) & 0xFFFFFFFF
        if not steps - 20 <= delta <= (interrupts + 1) * steps + 60:
            raise Anomaly("POSITION", {"steps": steps, "delta": delta, "interrupts": interrupts})
        self.stop("normal")
        after = self.state()
        if after["raw_motion"] & RUNNING:
            raise Anomaly("RUNNING_AFTER_STOP", after)
        self.console.release_all()
        self.moved += delta
        return f"rpm={rpm} interrupts={interrupts} delta={delta} refused={refused}"

    def check_reset_profiles(self):
        """A reset loses speed qualifications and revocations on every participant."""
        selected = self.address
        self.reset_profiles = {}
        for address in [a for a in self.addresses if a != selected] + [selected]:
            self.select(address)
            config, _, view = self.checked_profile()
            required = records.needs_activation(address, view["original"][0]) or view.get("start_speed_relation_required")
            self.reset_profiles[address] = dict(pin=self.profile_pin, source_id=self.profile_source,
                                                configuration_id=config["operation_id"], required=required)
            if required is not False:
                raise Anomaly("PROFILE_READINESS", {"reset_would_lose_speed_evidence": address})

    def reset_interlock(self):
        """COMMON "Before every flash or controller reset", read back just before
        the reset: drives 1, 2 and 4 stopped, alarm-free, at zero speed and with
        no input function 7-17. RESET_INTERLOCK otherwise; nothing is reset."""
        self.require_clean()
        self.check_saved_profile()
        self.check_reset_profiles()
        rows = {}
        for address in DRIVES:
            config = self.read(f"config {address}")
            inputs = (config.get("config") or {}).get("inputs") or []
            functions = [e.get("function") for e in inputs]
            problems = []
            if len(functions) != 4 or not all(e.get("known") is True for e in inputs):
                problems.append("input functions not known")
            elif any(type(f) is not int or 7 <= f <= 17 for f in functions):
                problems.append(f"input function 7-17 assigned: {functions}")
            samples = []
            rows[address] = dict(functions=functions, states=samples, problems=problems)
            for _ in range(2):
                fields = self.read_other(address)
                samples.append(fields)
                if (not stationary(fields) or type(fields.get("position")) is not int or
                        fields["position"] != samples[0]["position"]):
                    problems.append("standstill not verified")
                    self.emergency_address = address
                    raise Anomaly("RESET_INTERLOCK", rows)
        self.counts["reset_interlock"] += 1
        if any(r["problems"] for r in rows.values()):
            raise Anomaly("RESET_INTERLOCK", rows)
        return rows

    def case_mcu_reset(self):
        """Controller reset at standstill after the before-reset interlock; resets
        during motion stay wired bench 18's evidence."""
        before = self.prepare()
        self.closing_case = True
        self.finish_profile(before["position"])
        self.closing_case = False
        self.reset_witness = self.reset_interlock()
        self.console.reset_mcu()
        self.t0 = self.timer.time()
        self.console.send("debug " + self.args.debug, 3.0)
        self.after_reset()
        self.console.pump(0.3)
        self.prepare(after_reset=True)
        self.settle(self.duration(3000, 60) + 3)  # Keep the original observation window.
        after = self.state()
        if not stationary(after):
            raise Anomaly("NOT_SETTLED", {"address": self.address, "fields": after})
        delta = offset(after["position"], before["position"])
        if delta > 20:
            raise Anomaly("POSITION", {"expected": 0, "delta": delta, "motion": after["raw_motion"]})
        self.moved += delta
        return f"moving=False delta={delta}"

    def simple_ramps(self):
        rpm = min(self.random.choice([60, 120, 300, 600]), self.ceiling)
        accel, decel = self.random.choice([100, 200, 500, 1000, 2000]), self.random.choice([100, 200, 500, 1000, 2000])
        for command in (f"speed {rpm}", f"accel {accel}", f"decel {decel}"):
            if not self.console.send(command).get("ok"):
                raise Anomaly("SIMPLE_SETUP", command)
        return rpm, accel, decel

    def simple_move(self, command, steps, ramps):
        rpm, accel, decel = ramps
        self.t0 = self.timer.time()
        self.before_motion()
        op = self.begin_write(command)
        wait = self.duration(abs(steps), rpm) + (accel + decel) / 1000 + 5
        item = op["terminal"] = self.console.simple(command, wait)
        if (not item or item.get("type") != "simple_move" or item.get("ok") is not True or
                item.get("pending") is not False or item.get("uncertain") is not False or
                item.get("id") != op["command_id"] or item.get("command_id") != op["command_id"] or
                item.get("address") != self.address or item.get("command") != command.split()[0] or
                not self.new_operation(item) or item.get("state") != "succeeded" or item.get("status") != "OK" or
                item.get("completion") != "observed" or item.get("outcome") != "observed" or
                item.get("interrupted_by_stop") is not False or item.get("raw_alarm") != 0 or
                type(item.get("effective_native")) is not int or type(item.get("already_at_target")) is not bool or
                item.get("no_motion_sent") is not item["already_at_target"]):
            raise Anomaly("SIMPLE_FAILED", op)
        if item["already_at_target"]:
            if item.get("move_operation_id") != 0 or item.get("execution") != "not_transmitted":
                raise Anomaly("SIMPLE_FAILED", op)
        else:
            if item.get("execution") != "acknowledged" or not self.new_operation(item, "move_operation_id"):
                raise Anomaly("SIMPLE_FAILED", op)
            bits = item["effective_native"] & 0xFFFFFFFF
            self.staged_profile = [accel, decel, rpm, bits >> 16, bits & 0xFFFF]
        self.pending_write = None
        self.console.release_all()

    def case_simple(self):
        """The ordinary route: stated speed and ramps, then moveby, with ramps across the admitted range."""
        ramps = self.simple_ramps()
        before = self.prepare()  # Refresh the profile as before ordinary moves.
        steps = self.random.choice([100, 1000, 3000]) * self.random.choice([1, -1])
        self.simple_move(f"moveby {steps}", steps, ramps)
        after = self.state()
        delta = (after["position"] - before["position"]) & 0xFFFFFFFF
        expected = steps & 0xFFFFFFFF
        if offset(delta, expected) > self.tolerance or after["raw_motion"] & RUNNING:
            raise Anomaly("POSITION", {"steps": steps, "ramps": ramps, "delta": delta, "motion": after["raw_motion"]})
        self.moved += abs(steps)
        return f"moveby {steps} ramps={ramps}"

    def case_simple_boot(self):
        """The documented first use: after a controller reset, moveto relative to the RAM boot zero."""
        if 1 not in getattr(self, "addresses", [1]):
            raise Anomaly("BOOT_ZERO", "the boot zero belongs to node 1")
        self.select(1)  # The firmware sets its boot zero only for the startup drive.
        self.reset_witness = self.reset_interlock()
        self.console.reset_mcu()
        self.console.send("debug " + self.args.debug, 3.0)
        self.after_reset()
        self.prepare(after_reset=True)
        ramps = self.simple_ramps()
        zero = self.state()["position"]
        for target in sorted([self.random.randrange(-3000, 3000), self.random.randrange(-3000, 3000)]) + [0]:
            self.simple_move(f"moveto {target}", 3000, ramps)
            after = self.state()
            delta = (after["position"] - zero) & 0xFFFFFFFF
            if offset(delta, target) > 20 or after["raw_motion"] & RUNNING:
                raise Anomaly("POSITION", {"target": target, "zero": zero, "offset": delta, "ramps": ramps, "motion": after["raw_motion"]})
        return f"zero={zero} ramps={ramps}"

    def action(self, command, source):
        text = command if command == "position-clear" else f"{command} {self.address}"
        op = self.begin_write(text)
        op["source"] = source["operation_id"]
        reply = op["reply"] = self.console.send(text)
        if not self.admitted(reply, op["command_id"], command) or not self.new_operation(reply):
            raise Anomaly("ACTION_REFUSED", op)
        item = self.terminal_for(op, 3.0)
        probe.Console._check_action(item, command, self.address, None)
        if (item.get("type") != "action" or item.get("ok") is not True or
                item.get("generation") != source["generation"] or not source.get("host_serial") or
                item.get("host_serial") != source["host_serial"]):
            raise Anomaly("ACTION_FAILED", op)
        if command == "motor-release":
            self.release_due = True
        self.pending_write = None
        self.console.release_all()

    def case_position_clear(self):
        source = self.read("config")
        before, _ = self.require_standstill()
        reply = self.console.send("position-clear qualification install clear-semantics")
        if not reply.get("ok"):
            raise Anomaly("CLEAR_INSTALL", reply.get("result"))
        self.action("position-clear", source)
        after, _ = self.require_standstill()
        self.operations[-1].update(previous=before, after=after)
        if after["position"] != 0:
            raise Anomaly("CLEAR_END", after)
        return "ok"

    def interrupt_finish(self, steps, rpm):
        duration = self.duration(steps, rpm)
        delay = self.random.uniform(0.05, 0.95) * duration
        before = self.prepare()
        reply = self.start_move(steps, rpm)
        original = reply["operation_id"]
        while self.timer.time() - self.t0 < delay:
            self.console.pump(0.005)
        interrupt = self.interrupt(original)
        if not interrupt.get("ok"):
            self.finish_move(duration + 5)
            self.console.release_all()
            return f"steps={steps} refused={interrupt.get('result')}"
        wait_before = self.random.choice(["sample", "sample", "silent"])
        if wait_before == "sample":
            samples = self.settle(duration * 2 + 3)
        else:
            self.console.pump(duration + 1.2)
            samples = self.settle(3)
        extra = self.random.uniform(0, 1.0)
        self.console.pump(extra)
        settled = self.state()
        delta = (settled["position"] - before["position"]) & 0xFFFFFFFF
        if not steps - self.tolerance <= delta <= 2 * steps + 3 * self.tolerance:
            raise Anomaly("POSITION", {"steps": steps, "rpm": rpm, "delta": delta, "delay": delay, "samples": samples[-6:]})
        self.stop("normal")
        after = self.state()
        if after["raw_motion"] & RUNNING:
            raise Anomaly("RUNNING_AFTER_STOP", after)
        self.console.release_all()
        self.moved += delta
        return f"steps={steps} rpm={rpm} delay={delay:.3f} mode={wait_before} delta={delta} samples={len(samples)}"

    def case_interrupt_stop(self):
        steps, rpm = 3000, self.random.choice([60, 120])
        self.prepare()
        reply = self.start_move(steps, rpm)
        original = reply["operation_id"]
        self.console.pump(self.random.uniform(0.05, 1.5))
        self.interrupt(original)
        self.console.pump(self.random.uniform(0, 0.8))
        policy = self.random.choice(["normal", "fast"])
        self.stop(policy)
        after = self.state()
        if after["raw_motion"] & RUNNING:
            raise Anomaly("RUNNING_AFTER_STOP", after)
        self.console.release_all()
        return f"policy={policy}"

    def case_stop_moving(self):
        steps, rpm = 3000, self.random.choice([60, 120, 300])
        self.prepare()
        self.start_move(steps, rpm)
        self.console.pump(self.random.uniform(0.02, min(1.5, self.duration(steps, rpm) * 0.8)))
        policy = self.random.choice(["normal", "fast"])
        self.stop(policy)
        after = self.state()
        if after["raw_motion"] & RUNNING:
            raise Anomaly("RUNNING_AFTER_STOP", after)
        self.console.release_all()
        return f"policy={policy} rpm={rpm}"

    home_error = Anomaly

    def case_home(self):
        method, reply = home.start(self, self.random.choice([33, 34, 34, 33, 35]), HOME_FACTS)
        interrupt = self.random.random() < 0.2 and method != 35
        if interrupt:
            self.console.pump(self.random.uniform(0.05, 0.6))
            self.stop(self.random.choice(["normal", "fast"]))
        if home.observe(self, method, reply, interrupt):
            self.console.pump(0.02)
            after = self.state()
            if after["position"] != 0 or after["raw_motion"] & (RUNNING | HOMED) != HOMED:
                raise Anomaly("HOME_END", after)
        home.finish(self)
        source = self.home_pins[self.address]
        return (f"method={method} stopped={interrupt} source={source['operation_id']} "
                f"verified={source['last_read']['operation_id']}")

    def case_release_enable(self):
        source = self.read("config")
        before, _ = self.require_standstill()
        self.release_source = dict(address=self.address, operation_id=source["operation_id"],
                                   generation=source["generation"], host_serial=source["host_serial"], before=before)
        self.enable_attempted = False
        self.action("motor-release", source)
        self.finish_release()
        return "ok"

    def finish_release(self):
        pin = self.release_source
        if not self.release_due or self.enable_attempted or self.address != self.selected or self.address != pin["address"]:
            raise Anomaly("RELEASE_ENABLE", pin)
        current = self.read("config")
        if any(current.get(k) != pin[k] for k in ("generation", "host_serial", "address")):
            raise Anomaly("RELEASE_ENABLE", current)
        position = pin["before"]["position"]
        pin["released"] = self.require_standstill(released=True, position=position)
        self.enable_attempted = True
        self.action("enable", pin)
        self.operations[-1]["after"] = self.require_standstill(position=position)
        self.release_due = False
        self.console.pump(1.1)  # Starts answer busy for 1 s after an enable (HW-15).

    def prepare_auxiliary(self):
        if ("home" in getattr(self.args, "skip", ()) or getattr(self.args, "only", None) not in (None, "home")
                or getattr(self.args, "usb", None) == "saturate"):
            return  # No home in the mix. Leave its auxiliary word as found.
        home.pin_selected(self)

    # USB stall: keep the same handle first, because reconnecting hides where bytes were.
    def usb_stall(self, detail):
        c = self.console
        if self.pending_write or self.home_due or self.profile_due or self.pending_stop:
            self.safety_stop()  # No diagnostic wait ahead of a possible moving drive.
        begun = self.timer.time()
        arrivals = []
        probe_sent = False
        while self.timer.time() - begun < 20:
            count = len(c.ring)
            c.pump(0.1)
            if len(c.ring) != count:
                arrivals.append(round(self.timer.time() - begun, 2))
            if not probe_sent and self.timer.time() - begun > 8:
                # Host to device traffic alone: does input wake the stuck output?
                probe_sent = True
                c.ring.append((round(self.timer.time(), 3), ">> newline probe"))
                c.port.write(b"\n")
        stalled_only = not arrivals
        c.close()
        time.sleep(0.5)
        c.open()
        c.pump(1.5)
        try:
            reply = c.send("drv", 3.0)
            drv = {k: reply.get(k) for k in ("output_queued", "output_blocked", "output_short_writes", "reset_reason", "usb_stall")}
            status = c.send("status", 2.0)
            drv["uptime_ms"] = status.get("uptime_ms")
        except Unresponsive:
            drv = "still unresponsive after reopen"
        record = dict(when=time.strftime("%H:%M:%S"), detail=str(detail), recovered_on_same_handle=not stalled_only,
                      arrivals=arrivals[:10], drv=drv, stop_reply=None, stop_terminal=None,
                      stop_confirmed=False, host=getattr(self, "host", None))
        self.usb_stalls.append(record)
        self.counts["usb_stall"] += 1
        if not isinstance(drv, str):
            # One fresh stop per moving drive after reconnect (a group stop first
            # for group cases); never replay a request lost earlier.
            c.next_id += 1
            record["stops"] = []
            try:
                if getattr(self, "group_active", False):
                    record["group_stop"] = dict(attempted=True, confirmed=False)
                    reply = c.send("group stop normal", 10.0)
                    item = c.terminal(reply, 10.0) if reply.get("ok") else None
                    record["group_stop"] = dict(reply=reply, terminal=item,
                                                confirmed=bool(item and item.get("ok") is True))
                for address in [self.address] + sorted(set(getattr(self, "by_design", ())) - {self.address}):
                    prior = getattr(self, "stops", {}).get(address)
                    if prior or address == self.pending_stop:
                        record["stops"].append(prior or dict(address=address, confirmed=False, skipped="pending stop"))
                        continue
                    attempt = self.reserve_stop(address, "normal")
                    record["stops"].append(attempt)
                    reply = attempt["reply"] = c.send(f"stop normal {address}", 3.0)
                    item = attempt["terminal"] = c.terminal(reply, 7.0) if reply.get("ok") and reply.get("result") == "accepted" else None
                    attempt["confirmed"] = self.checked_stop(reply, item, address, "normal")
                    if address == self.address:
                        record["stop_reply"], record["stop_terminal"] = reply, item
                        if attempt["confirmed"] or stop_unavailable(reply, attempt):
                            self.pending_stop = None
                record["stop_confirmed"] = (all(s["confirmed"] for s in record["stops"]) and
                                            record.get("group_stop", {}).get("confirmed", True))
            except Unresponsive as exc:
                record["stop_error"] = str(exc)
                record["stop_confirmed"] = False
        record["file"] = self.incident("USB_STALL", record).name
        self.summary()
        return record["stop_confirmed"]

    # Diagnostics
    def incident(self, name, detail):
        stamp = time.strftime("%Y%m%d_%H%M%S")
        path = self.out / f"incident_{stamp}_{name}.jsonl.gz"
        with gzip.open(path, "wt", encoding="utf-8") as f:
            f.write(json.dumps({"incident": name, "detail": str(detail), "counts": self.counts, "moved": self.moved,
                                "address": self.address, "by_design": sorted(getattr(self, "by_design", ()))}) + "\n")
            for entry in self.console.ring:
                f.write(json.dumps(entry) + "\n")
        with open(self.out / "incidents.jsonl", "a", encoding="utf-8") as index:  # Written as it happens.
            index.write(json.dumps(dict(when=time.strftime("%H:%M:%S"), incident=name, file=path.name)) + "\n")
        return path

    def postmortem(self):
        """Read the state after the failure and any immediate safety stop."""
        samples = []
        end = self.timer.time() + 15
        while self.timer.time() < end:
            try:
                f = self.state(check=False)
                samples.append((round(self.timer.time() - self.started, 2), f.get("raw_motion"), f.get("raw_alarm"), f.get("raw_speed"), f.get("position")))
            except (Anomaly, Unresponsive) as exc:
                samples.append(str(exc))
                self.console.pump(0.5)
            self.console.pump(0.5)
        for command in ("drv", "memory", "stats"):
            try:
                self.console.send(command)
            except Unresponsive:
                pass
        self.console.pump(0.3)
        return samples

    def recover(self):
        """Bounded software recovery, then the verification ladder."""
        log = []
        # A new interlock can find a moving peer even before the first reset.
        self.require_clean()
        self.safety_attempted = False
        self.cleanup_started = False
        log.append(("interlock", self.reset_interlock()))
        self.console.reset_mcu()
        log.append("mcu_reset")
        self.after_reset()
        self.console.pump(0.3)
        source = self.read("config")
        fields = self.state(check=False)
        log.append(("after_reset", fields.get("raw_motion"), fields.get("raw_alarm"), fields.get("position")))
        if fields.get("raw_alarm"):
            self.action("alarm-clear", source)
            log.append("alarm_clear")
        self.case_release_enable()
        self.require_stop_capacity()
        ladder = []
        healthy = True
        for steps in (100, 500, 1000, 3000):
            try:
                before = self.prepare()
                self.start_move(steps, 60)
                self.finish_move(self.duration(steps, 60) + 5)
                after = self.state()
                delta = (after["position"] - before["position"]) & 0xFFFFFFFF
                ladder.append((steps, delta, after["raw_motion"]))
                if abs(delta - steps) > 20 or after["raw_motion"] & RUNNING:
                    healthy = False
                    break
                self.finish_profile(after["position"])
            except (Anomaly, Unresponsive) as exc:
                ladder.append((steps, str(exc)))
                healthy = False
                break
            finally:
                self.console.release_all()
        log.append(("ladder", ladder, healthy))
        return healthy, log

    def sample_health(self):
        """Keeps the firmware's own counters, which show trouble that caused no failed case."""
        reply = self.console.send("drv", 2.0)
        self.health = {k: reply.get(k) for k in ("output_blocked", "output_short_writes", "input_dropped", "stop_evidence_overwritten", "reset_reason", "usb_stall")}
        self.health["drv"] = reply
        self.health["memory"] = self.console.send("memory", 2.0)
        self.health["stats"] = self.console.send("stats", 2.0)
        bench = self.console.send("bench", 2.0)
        self.relays.observe(bench.get("outputs"))
        self.health["bench"] = {o.get("name"): {k: o.get(k) for k in ("active", "ons", "off_reason")}
                                for o in bench.get("outputs") or ()}
        self.health["relay_ops"] = self.relays.totals()
        with open(self.out / "health.jsonl", "a", encoding="utf-8") as f:
            f.write(json.dumps(dict(when=time.strftime("%H:%M:%S"), cases=self.completed, **self.health)) + chr(10))
        check = getattr(self.args, "check_health", None)
        if check:
            check(self.health)

    def flood(self, count, stop_at=None, *, record=None):
        """Write numbered host requests. One fast stop replaces line stop_at."""
        c = self.console
        row = record if record is not None else {}
        sent = row["sent_ids"] = []
        for n in range(count):
            ident = c.next_id
            if n == stop_at:
                # A short write or exception can leave a complete stop on the wire.
                self.reserve_stop(self.address, "fast")
                row.update(stop_id=ident, stop_attempted=True)
                line = f"@{ident} stop fast {self.address}\n"
            else:
                line = f"@{ident} version\n"
            c.next_id += 1
            row["write_pending"] = ident
            size = c.port.write(line.encode())
            if size != len(line):
                raise Unresponsive(f"short write @{ident}")
            sent.append(ident)
            row["write_pending"] = None
            if n % 16 == 0:
                c.pump(0)
        c.pump(3.0)
        return sent, row.get("stop_id")

    def require_stop_capacity(self):
        """A move and its stop need both admissions and room for a state read."""
        reply = self.console.send("drv", 3.0)
        if (reply.get("ok") is not True or reply.get("command") != "drv"
                or reply.get("busy") is not False or reply.get("recovery_required") is not False
                or any(type(reply.get(k)) is not int or reply[k] < 0
                       for k in ("pending", "reserved", "retained", "outstanding_capacity", "result_capacity"))
                or reply["pending"] or reply["reserved"] or reply["outstanding_capacity"] < 2
                or reply["result_capacity"] - reply["retained"] < 3):
            raise Anomaly("STOP_CAPACITY", reply)
        return reply

    def saturation_counter(self):
        reply = self.console.send("drv", 3.0)
        if reply.get("ok") is not True or reply.get("command") != "drv":
            return None
        return reply.get("input_dropped")

    def saturation_terminal(self, row, name):
        """Match both the admission and the terminal to the pinned selection."""
        ident = row[name + "_id"]
        c = self.console
        if name == "stop":
            reply = c.replies.get(ident)
            row["stop_reply"] = dict(reply, _id=ident) if reply else None
        reply = row[name + "_reply"] or {}
        op = reply.get("operation_id")
        accepted = self.admitted(reply, ident, "stop" if name == "stop" else "move-relative")
        if not accepted or (name == "stop" and op == row.get("move_operation_id")):
            row[name + "_terminal"] = c.terminals.get(ident)
            return False
        receipt = dict(command_id=ident, reply=reply)
        try:
            item = self.terminal_for(receipt, 7.0)
            if name == "stop":
                probe.Console._check_action(item, "stop", self.address, "fast")
                return self.checked_stop(reply, item, self.address, "fast")
            probe.Console._check_move(item, self.address, ("20000", "steps", "native", "60", "configured"))
        except (Anomaly, probe.BenchError) as error:
            row[name + "_error"] = error.kind if isinstance(error, Anomaly) else str(error)
            return False
        finally:
            row[name + "_terminal"] = receipt.get("terminal")
        # A stop can cancel observation after both setup and start were acknowledged.
        return (item.get("type") == "move" and item["setup_execution"] == item["execution"] == "acknowledged"
                and item["staging_applied"] and (item["ok"] or (
                    item["outcome"] == "cancelled" and item["interrupted_by_stop"]
                    and item["running_observed"] and alarm_free(item))))

    def finish_saturation_move(self, row):
        row["stop_confirmed"] = self.saturation_terminal(row, "stop")
        self.stops[self.address].update(confirmed=row["stop_confirmed"], reply=row["stop_reply"],
                                        terminal=row["stop_terminal"])
        row["move_confirmed"] = self.saturation_terminal(row, "move")
        after = row["after"] = self.state(check=False)
        if not alarm_free(after) or after["raw_motion"] & RUNNING:
            raise Anomaly("SATURATION_NOT_STOPPED", after)
        row["settled_position"] = self.settled_position()
        if row["stop_confirmed"]:
            self.pending_stop = None
        if not row["stop_confirmed"] or not row["move_confirmed"]:
            raise Anomaly("SATURATION_UNCONFIRMED", (row["move_id"], row["stop_id"]))
        self.staged_profile = row["move_terminal"]["staging_words"]
        self.finish_profile(row["settled_position"])

    def saturation_flood(self, row, count, stop_at):
        """A missing counter or interrupted write must leave the unanswered IDs."""
        c = self.console
        begun = self.timer.monotonic()
        try:
            self.flood(count, stop_at, record=row)
            row["seconds"] = round(self.timer.monotonic() - begun, 2)
            try:
                row["dropped_after"] = self.saturation_counter()
            except Unresponsive as error:
                row["dropped_after"] = None
                row["counter_error"] = str(error)
        finally:
            sent = row.pop("sent_ids", [])
            missing = row["unanswered_ids"] = [i for i in sent if i not in c.replies]
            row["invalid_ids"] = [i for i in sent if i in c.replies and i != row.get("stop_id")
                                  and (c.replies[i].get("command") != "version" or c.replies[i].get("ok") is not True)]
            row.update(saturation_loss(len(sent), len(sent) - len(missing),
                                       row["dropped_before"], row.get("dropped_after")))
        return sent

    def saturate(self, count):
        """Q13 requires complete idle accounting before any move preparation."""
        c = self.console
        self.saturation = {}
        for phase in ("idle", "move"):
            row = self.saturation[phase] = dict(address=self.address, unanswered_ids=[])
            moving = phase == "move"
            try:
                if not moving:
                    if count < 1 or c.send("debug off", 3.0).get("ok") is not True:
                        raise Anomaly("SATURATION_SETUP", count)
                    row["dropped_before"] = self.saturation_counter()
                else:
                    before = row["dropped_before"] = self.require_stop_capacity().get("input_dropped")
                    if type(before) is not int or before != self.saturation["idle"]["dropped_after"]:
                        raise Anomaly("SATURATION_COUNTER", before)
                    row["before"] = self.prepare()
                    row["profile_source"] = self.profile_source
                    if type(self.profile_source) is not int or self.profile_source < 1:
                        raise Anomaly("PROFILE_SOURCE", self.profile_source)
                    row.update(move_attempted=True, move_id=c.next_id, move_confirmed=False,
                               stop_attempted=False, stop_confirmed=False)
                    start = row["move_reply"] = self.start_move(20000, 60)
                    row["move_operation_id"] = start.get("operation_id")
                    if not self.admitted(start, row["move_id"], "move-relative") or not self.new_operation(start):
                        raise Anomaly("SATURATION_ADMISSION", start)
                    c.pump(1.0)
                sent = self.saturation_flood(row, count, count // 2 if moving else None)
                if moving:
                    self.finish_saturation_move(row)
                if row["uncounted"] != 0 or row["invalid_ids"]:
                    raise Anomaly("SATURATION_LOSS", (phase, row["uncounted"]))
            except (Exception, KeyboardInterrupt) as error:
                # Do not delay a still-available stop until after the ring dump.
                row["failure"] = error.kind if isinstance(error, Anomaly) else type(error).__name__
                if moving and not row.get("stop_attempted"):
                    if isinstance(error, Anomaly) and error.kind in ("NOT_SETTLED", "ALARM"):
                        samples = [error.detail] if error.kind == "ALARM" else error.detail
                        row["unexpected_motion"] = (samples[0].get("position") != samples[-1].get("position")
                                                    or any(s.get("raw_motion", 0) & RUNNING or s.get("raw_speed")
                                                           for s in samples))
                    self.safety_stop()
                raise
            finally:
                # The raw ring is bounded. Keep the two motion receipts separately
                # even if the host failed mid-flood or while waiting for a terminal.
                for name in ("move", "stop"):
                    ident = row.get(name + "_id")
                    if ident is not None:
                        if row.get(name + "_reply") is None:
                            row[name + "_reply"] = c.replies.get(ident)
                        if row.get(name + "_terminal") is None:
                            row[name + "_terminal"] = c.terminals.get(ident)
                try:
                    with (self.out / f"saturation_{phase}_ring.jsonl").open("w", encoding="utf-8") as ring:
                        for entry in c.ring:
                            ring.write(json.dumps(entry) + "\n")
                except OSError as error:
                    row["ring_error"] = str(error)
                    if "failure" not in row:
                        raise
            for ident in sent:
                c.replies.pop(ident, None)
            c.release_all()
        return self.saturation

    def stop_targets(self):
        """A reset interlock can find unexpected motion outside the workload."""
        first = self.emergency_address or self.address
        return [first] + [a for a in self.addresses if a != first]

    def safety_stop(self):
        """Stop each affected drive once. Keep the attempt even if send raises."""
        if self.safety_attempted:
            return
        self.safety_attempted = True
        self.safety_confirmed = False
        self.safety_stops = []
        if not hasattr(self, "stops"):
            self.stops = {}
        if getattr(getattr(self, 'args', None), "usb", None) == "saturate":
            move = getattr(self, "saturation", {}).get("move", {})
            if not (move.get("move_attempted") or move.get("unexpected_motion")) or move.get("stop_attempted"):
                self.safety_confirmed = bool(move.get("stop_confirmed") and "settled_position" in move)
                return
        targets = self.stop_targets()
        for address in targets:
            prior = self.stops.get(address)
            if address == self.pending_stop or (prior and not prior.get("before_tx")):
                self.safety_stops.append((address, "prior stop", (prior or {}).get("confirmed", False)))
                continue
            try:
                if prior:
                    self.stops.pop(address)
                record = self.reserve_stop(address, "fast")
                if prior:
                    record["previous"] = prior
                reply = record["reply"] = self.console.send(f"stop fast {address}", 3.0)
                if stop_unavailable(reply, record):
                    # Only an explicit pre-TX refusal permits a fresh addressed stop.
                    record["refusal"] = reply
                    self.read_other(address)
                    self.safety_stops.append((address, "unavailable, bound by read", "accepted"))
                    record["command_id"] = self.console.next_id
                    reply = record["reply"] = self.console.send(f"stop fast {address}", 3.0)
                item = record["terminal"] = self.console.terminal(reply, 7.0) if reply.get("ok") else None
                record["confirmed"] = self.checked_stop(reply, item, address, "fast")
                if record["confirmed"] and address == self.address:
                    self.pending_stop = None
                self.safety_stops.append((address, reply.get("result"), (item or {}).get("outcome")))
            except (Exception, KeyboardInterrupt) as error:
                self.safety_stops.append((address, "failed", str(error)))
        self.safety_confirmed = all(self.stops.get(a, {}).get("confirmed") for a in targets)
        try:
            self.console.release_all()
        except (Exception, KeyboardInterrupt) as error:
            self.safety_stops.append((None, "release failed", str(error)))

    def summary(self, final=None):
        data = dict(elapsed_s=round(self.timer.time() - self.started), moved_increments=self.moved, counts=dict(self.counts),
                    profile_pin=self.profile_pin, profile_due=self.profile_due, restore_pending=self.restore_pending,
                    pending_stop=self.pending_stop, latest_profile_checks=self.profile_checks,
                    reset_profiles=self.reset_profiles,
                    selected=self.selected, pending_write=self.pending_write, operations=self.operations,
                    release_due=self.release_due, release_source=self.release_source,
                    enable_attempted=self.enable_attempted,
                    stops=self.stops, safety_confirmed=self.safety_confirmed, cleanup_errors=self.cleanup_errors,
                    home_pins=self.home_pins, home_due=self.home_due, home_pending=self.home_pending,
                    subdivision=self.subdivision_pin,
                    addresses=self.addresses, per_drive=dict(self.per_drive),
                    anomalies=self.anomalies, usb_stalls=self.usb_stalls, health=self.health, final=final, seed=self.args.seed,
                    host=getattr(self, "host", None), usb=getattr(self.args, "usb", "off"),
                    pauses=len(self.console.pauses), paused_s=round(sum(p for _, p in self.console.pauses), 1),
                    saturation=getattr(self, "saturation", None), safety_stops=getattr(self, "safety_stops", None),
                    completed=getattr(self, "completed", None), case_limit=getattr(self.args, "cases", None),
                    plan=getattr(self, "plan", None), ended=self.ended, active_s=self.active_s, rest_s=self.rest_s,
                    duration_s=self.args.duration, duration_met=final == 0 and self.completed > 0 and self.active_s >= self.args.duration,
                    relay_ops=self.relays.totals() if hasattr(self, "relays") else None)
        (self.out / "summary.json").write_text(json.dumps(data, indent=1))
        return data

    def record_failure(self, error):
        kind = error.kind if isinstance(error, Anomaly) else type(error).__name__
        detail = error.detail if isinstance(error, Anomaly) else error
        self.anomalies.append(dict(when=time.strftime("%H:%M:%S"), address=self.address,
                                   case=getattr(self, "active_case", self.ended),
                                   kind=kind, detail=str(detail)))
        self.ended = "interrupted" if isinstance(error, KeyboardInterrupt) else "anomaly"

    def abort(self):
        """One exit path for setup, case and summary failures. Never retry an inverse."""
        if self.cleanup_started:
            return
        self.cleanup_started = True
        if not hasattr(self, "cleanup_errors"):
            self.cleanup_errors = []
        if not self.safety_attempted:
            self.safety_stop()
        if getattr(self.args, "usb", None) == "saturate":
            move = getattr(self, "saturation", {}).get("move", {})
            if (move.get("move_attempted") or move.get("unexpected_motion")) and "settled_position" not in move:
                try:
                    move["exit_states"] = self.require_standstill()
                except (Exception, KeyboardInterrupt) as error:
                    self.cleanup_errors.append(repr(error))
                    self.safety_confirmed = False
            return  # The flood owns its only restoration attempt.
        for address in self.stop_targets():
            try:
                first = self.read_other(address)
                second = self.read_other(address)
                if (not stationary(first) or not stationary(second) or
                        type(first.get("position")) is not int or first["position"] != second.get("position")):
                    raise Anomaly("NOT_SETTLED", (address, first, second))
                if address in self.stops:
                    self.stops[address]["settled"] = [first, second]
            except (Exception, KeyboardInterrupt) as error:
                self.safety_confirmed = False
                self.cleanup_errors.append(f"drive {address}: {error!r}")
        if (self.cleanup_errors or getattr(self, "usb_stalls", None) or not self.safety_confirmed or
                self.pending_stop or self.pending_write or
                self.home_pending or self.restore_pending or getattr(self, "closing_case", False)):
            return
        try:
            if self.release_due:
                self.finish_release()
            if self.home_due:
                home.finish(self)
            if self.profile_due:
                self.finish_profile(self.stops[self.address]["settled"][0]["position"])
            self.finish_subdivision()
        except (Exception, KeyboardInterrupt) as error:
            self.cleanup_errors.append(repr(error))

    def loop(self):
        try:
            code = self.run_cases()
        except (Exception, KeyboardInterrupt) as error:
            self.record_failure(error)
            code = 4 if isinstance(error, Unresponsive) else 3
        if code:
            self.abort()
        return code

    def run_cases(self):
        self.plan = workload_plan(self.args, self.addresses)
        if self.plan["problems"]:
            raise SystemExit("plan check refused: " + "; ".join(self.plan["problems"]))
        names, weights = self.plan["cases"], self.plan["weights"]
        table = {n: getattr(self, "case_" + n) for n in names}
        self.console.send("debug " + self.args.debug)
        self.console.pump(0.2)
        self.relays.observe(self.console.send("bench").get("outputs"))
        hold = 2.0 if getattr(self.args, "cross_reads", False) else 0.0
        for address in reversed(self.addresses):  # Probe every drive, end on the first.
            self.select(address, force=True)
            self.positions[address] = self.settled_position(hold=hold)
        self.console.pump(0.3)
        if self.args.subdivision is not None:
            self.require_stop_capacity()
            self.set_subdivision(self.args.subdivision)
        started = self.timer.monotonic()
        self.rest_s, self.ended = 0.0, "interrupted"
        rest = started + 1200
        written = 0
        limit = getattr(self.args, "cases", None)
        while True:
            now = self.timer.monotonic()
            self.active_s = now - started - self.rest_s
            if limit is not None and self.completed >= limit:
                self.ended = "case limit"
                break
            if self.active_s >= self.args.duration:
                self.ended = "duration"
                break
            if now >= rest:
                self.console.pump(60)
                resumed = self.timer.monotonic()
                self.rest_s += resumed - now
                rest = resumed + 1200
                continue
            name = self.active_case = self.random.choices(names, weights)[0]
            self.operations = []
            self.peer_reads = []
            self.reset_witness = None
            self.read_ids = {}
            # The preceding case has verified every stop and returned all sources.
            self.stops = {}
            begun = self.timer.monotonic()
            try:
                address = self.random.choice(self.addresses)
                self.select(1 if name == "simple_boot" else address)
                self.require_stop_capacity()
                self.before_motion()
                if self.completed and self.args.subdivision is not None:
                    self.set_subdivision(self.args.subdivision)
                note = table[name]()
                self.by_design.clear()
                self.group_active = False
                self.positions[self.address] = self.settled_position(hold=hold)
                self.closing_case = True
                self.finish_profile(self.positions[self.address])
                self.finish_subdivision()
                self.require_clean()
                self.closing_case = False
                gap = self.random.uniform(0.1, 1.2)
                if hasattr(self, "out"):
                    row = dict(case=name, number=self.completed + 1, address=self.address,
                               seconds=self.timer.monotonic() - begun, gap_s=gap,
                               position=self.positions[self.address], operations=self.operations,
                               stop=self.stops.get(self.address), subdivision=self.subdivision_pin,
                               profile=(self.profile_checks.get(self.address)
                                        if name not in ("home", "position_clear", "release_enable") else None),
                               reset_profiles=self.reset_profiles if name in RESET_CASES else None,
                               reset_witness=self.reset_witness,
                               read_ids=self.read_ids, peer_reads=self.peer_reads,
                               home=self.home_pins.get(self.address) if name == "home" else None)
                    with (self.out / "cases.jsonl").open("a", encoding="utf-8") as log:
                        log.write(json.dumps(row) + "\n")
                note = f"a={self.address} {note}"
                self.cases.write(f"{time.strftime('%H:%M:%S')},{name},ok,{self.timer.monotonic() - begun:.2f},{note}\n")
                self.cases.flush()
                self.completed += 1
                self.counts[name] += 1
                self.per_drive[self.address] += 1
            except (Anomaly, Unresponsive) as exc:
                kind = exc.kind if isinstance(exc, Anomaly) else "CONSOLE_UNRESPONSIVE"
                detail = exc.detail if isinstance(exc, Anomaly) else str(exc)
                self.ended = "USB stall" if kind == "CONSOLE_UNRESPONSIVE" else "anomaly"
                elapsed = self.timer.monotonic() - begun
                entry = dict(when=time.strftime("%H:%M:%S"), case=name, address=self.address,
                             kind=kind, detail=str(detail))
                self.anomalies.append(entry)
                if kind == "CONSOLE_UNRESPONSIVE" and self.usb_stall(detail):
                    self.cases.write(f"{time.strftime('%H:%M:%S')},{name},usb_stall,{elapsed:.2f},{detail}\n")
                    self.cases.flush()
                    return 4
                self.abort()
                self.counts["anomaly_" + kind] += 1
                self.cases.write(f"{time.strftime('%H:%M:%S')},{name},{kind},{elapsed:.2f},a={self.address} {detail}\n")
                self.cases.flush()
                path = self.incident(kind, detail)
                postmortem = None
                if kind != "CONSOLE_UNRESPONSIVE":
                    postmortem = self.postmortem()
                    self.incident(kind + "_post", postmortem)
                entry.update(file=path.name, postmortem=postmortem)
                self.summary()
                if (kind != "POSITION" or not self.args.recover or self.cleanup_errors or self.release_due):
                    return 4 if kind == "CONSOLE_UNRESPONSIVE" else 3
                try:
                    healthy, log = self.recover()
                except (Anomaly, Unresponsive) as err:
                    healthy, log = False, [str(err)]
                entry["recovery"] = log
                if not healthy:
                    self.abort()
                self.summary()
                return 3 if healthy else 5
            self.console.pump(gap)
            if self.completed // 100 != written:
                written = self.completed // 100
                self.sample_health()
                self.summary()
        self.sample_health()
        expected = "duration" if limit is None else "case limit"
        return 0 if self.completed and self.ended == expected else 3


def relay_totals(text):
    """``relay1=N,relay2=N``: operations of each relay before this run."""
    try:
        totals = {k: int(v) for k, v in (item.split("=", 1) for item in text.split(","))}
    except ValueError:
        raise argparse.ArgumentTypeError("relay1=N,relay2=N")
    if set(totals) != set(RELAYS) or any(v < 0 for v in totals.values()):
        raise argparse.ArgumentTypeError("relay1=N,relay2=N with non-negative counts")
    return totals


def arguments(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="COM13")
    parser.add_argument("--out", required=True)
    parser.add_argument("--duration", type=float, default=3600.0)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--debug", choices=("off", "raw", "decoded"), default="off")
    parser.add_argument("--recover", action="store_true")
    parser.add_argument("--mix", choices=tuple(MIXES), default="standard")
    parser.add_argument("--subdivision", type=int, help="drive subdivision for this run, set in RAM with readback")
    parser.add_argument("--restore", type=int, help="require this original subdivision before a trial")
    parser.add_argument("--only", help="run one case repeatedly, for a targeted reproduction")
    parser.add_argument("--addresses", default="1", help="comma-separated ESS drives; each case picks one")
    parser.add_argument("--cross-reads", action="store_true", help="read the other drives while one moves")
    parser.add_argument("--usb", choices=("off", "slow-reader", "saturate"), default="off",
                        help="wired bench 18: pause host reads in result waits, or the Q13 saturation run")
    parser.add_argument("--count", type=int, default=10000, help="--usb saturate: commands per phase")
    parser.add_argument("--skip", nargs="+", default=(), help="cases left out of the selected mix")
    parser.add_argument("--cases", type=int, help="end the run after this many completed cases")
    parser.add_argument("--wiring", choices=("as-found", "declared"), default="as-found",
                        help="declared: require prompt 02's board declaration on every selected drive")
    parser.add_argument("--relay-used", type=relay_totals, default=None,
                        help="relay operations since prompt 01, relay1=N,relay2=N (relay budget)")
    parser.add_argument("--declare-unconnected", action="store_true",
                        help="state that no drive terminal is wired; declared again after each useaddr; "
                             "refused when the board table declares a terminal of that drive connected or is invalid")
    args = parser.parse_args(argv)
    try:
        args.addresses = [int(a) for a in args.addresses.split(",")]
    except ValueError:
        parser.error("--addresses takes comma-separated integers")
    if (not args.addresses or len(set(args.addresses)) != len(args.addresses) or
            not all(1 <= a <= 247 for a in args.addresses)):
        parser.error("--addresses needs distinct drives within 1..247")
    for problem in option_problems(args):
        parser.error(problem)
    if not math.isfinite(args.duration) or args.duration <= 0:
        parser.error("--duration must be finite and positive")
    if args.usb == "saturate":
        if args.count < 1:
            parser.error("--count must be positive")
        if (len(args.addresses) != 1 or args.only or args.skip or args.cases or args.cross_reads or
                args.mix != "standard" or args.recover):
            parser.error("--usb saturate takes one drive and no case workload or recovery options")
    if args.usb != "saturate":
        for problem in workload_plan(args, args.addresses)["problems"]:
            parser.error(problem)
    return args


def run_workload(args, *, console=None, timer=time):
    if console is None:
        keep_awake()
        run = Run(args)
    else:
        run = Run(args, console=console, timer=timer)
    code = 1
    try:
        if args.usb == "saturate":
            run.select(args.addresses[0], force=True)
            run.saturate(args.count)
            run.ended = "saturation"
            code = 0
        else:
            code = run.loop()
    except (Exception, KeyboardInterrupt) as error:
        run.record_failure(error)
        code = 4 if isinstance(error, Unresponsive) else 3
    finally:
        try:
            if code:
                run.abort()
            data = run.summary(final=code)
        finally:
            run.cases.close()
            run.console.close()
    print(json.dumps({k: data[k] for k in ("elapsed_s", "moved_increments", "counts", "final")}))
    for u in data["usb_stalls"]:
        print("usb_stall", u["when"], u["detail"][:60], "same_handle=", u["recovered_on_same_handle"], u["drv"])
    for a in data["anomalies"]:
        print(a["when"], a["case"], a["kind"], a["detail"][:400])
        print("  post", (a.get("postmortem") or [])[:3], "rec", a.get("recovery"))
    return code


def main():
    return run_workload(arguments())


if __name__ == "__main__":
    sys.exit(main())
