"""Fingerprint and execute bounded HIL rehearsals on scripted byte transports."""

from collections import deque
from contextlib import contextmanager, redirect_stdout
from dataclasses import dataclass, replace
import hashlib
import gzip
import json
import math
from pathlib import Path
import re
import shutil
import subprocess
import sys

import bench_probe as probe
import bench_clock
import bench_records as records
import bench_multi as multi
import bench_link as link
import bench_pairs as pairs
import bench_scenarios as scenarios
import bench_soak_wired as soak
import bench_stress as stress
import hil_stress
import hil_soak

ROOT = Path(__file__).resolve().parents[1]
FRAMEWORKS = ("arduino", "idf")
FIXTURES = {"sim-ess": "ESS", "sim-lc57bk": "LC57BK", "sim-tl57": "TL57"}
MAX_TAPE_BYTES = 64 * 1024 * 1024
MAX_CASES = 256
MAX_EXCHANGES = 200000
CROSSWALK = "docs/reports/2026-12-28_ess_19.md"
B01_COUNT = 10
SMOKE_SECONDS = 30
RELAY_FLOOR = {"relay1": 120, "relay2": 500}  # Wired 20 final upper bounds.


@dataclass(frozen=True)
class Route:
    profile: str
    case: str
    owner: str
    address: int
    procedure: str
    level: str = "read back"
    wired: str = ""
    options: tuple = ()
    action: bool = False


ROUTES = {
    **{f"ESS/B01/{a}": Route("ESS", "B01", "probe", a, "probe-model") for a in (1, 2, 4)},
    **{f"ESS/standstill/{a}": Route("ESS", "standstill", "standstill", a, "two-checked-state-reads",
                                   "drive-reported") for a in (1, 2, 4)},
    **{f"ESS/stop-check/{a}": Route("ESS", "stop-check", "stop", a, "addressed-fast-stop-and-state",
                                   "drive-reported") for a in (1, 2, 4)},
    "ESS/wb01/B05": Route("ESS", "B05", "phase", 1, "actions", "drive-reported", "01", action=True),
    **{f"ESS/02/{phase}/{form}-{direction}": Route(
        "ESS", phase, "phase", 1, phase, "drive-reported", "02", (form, sign), True)
       for phase in ("forward", "stop-normal", "stop-fast") for form in ("relative", "absolute")
       for direction, sign in (("positive", 1), ("negative", -1))},
    "ESS/wb04/H06": Route("ESS", "H06", "folder", 1, "baseline-compare", wired="04"),
    "ESS/wb04/H09": Route("ESS", "H09", "folder", 1, "baseline-capture", wired="04",
                          options=("--reason", "check", "--prompt", "04")),
    "ESS/wb17/S0": Route("ESS", "S0", "folder", 1, "comm-persistence", wired="17"),
    "ESS/wb18/RV": Route("ESS", "RV", "link", 4, "link-loss", "drive-reported", "18", action=True),
    "ESS/wb10/R10": Route("ESS", "R10", "pair", 4, "paired-values", "per required level", "10", action=True),
    "ESS/15/active-pair": Route("ESS", "active-pair", "target", 1, "target-pair", action=True),
    "ESS/wb15/start-speed": Route("ESS", "start-speed", "setting", 1, "profile.start-speed", action=True),
    **{f"ESS/wb19/{case}": Route("ESS", case, "multi", 1, case, "drive-reported", "19")
       for case in ("D1", "D2", "D3")},
    **{f"ESS/wb19/{case}": Route("ESS", case, "multi", 1, "MOTION", "drive-reported", "19",
                                ("--cases", case), True) for case in ("G1", "G2", "G3", "G4", "R1")},
    "ESS/workload/smoke": Route("ESS", "smoke", "soak", 1, "velocity", "drive-reported", "20", action=True),
    **{f"ESS/workload/K2/{mix}": Route("ESS", f"K2/{mix}", "stress", 1, mix,
                                      "synthetic observations", action=True) for mix in hil_stress.MIXES},
    "LC57BK/12A/Q1": Route("LC57BK", "Q1", "probe", 2, "probe-subdivision"),
    "LC57BK/12A/Q2": Route("LC57BK", "Q2", "reads", 2, "initial-state", options=("config", "state")),
    "LC57BK/12A/Q6": Route("LC57BK", "Q6", "reads", 2, "windows", options=("config", "state", "jog", "home")),
    "LC57BK/12B/1": Route("LC57BK", "1", "probe", 2, "probe-subdivision"),
    "LC57BK/12B/2": Route("LC57BK", "2", "reads", 2, "baseline", options=("config", "state", "home", "jog")),
    "TL57/12/3": Route("TL57", "3", "probe", 2, "probe-version"),
    "TL57/12/4": Route("TL57", "4", "reads", 2, "baseline", options=("versions", "config", "state")),
}


HOLDS = {
    ("06", "O9"): "Err5 silence requires recovery. The original selected profile is unavailable for restoration.",
    ("09", "A11e"): "Stage 12 needs switch time, position and following error at the switch. "
                    "The reference console lacks that observation. Keep the two +100 failures.",
    ("09", "E1"): "Serial endpoint switches members without restoring the individual profile on each member.",
    ("09", "E1S"): "Wired 19 E1 requires a separate short enable-wait measurement image.",
    ("16", "A1"): "No pinned drive 4 return and renewed position evidence after Err5 and alarm clear.",
    ("16", "A2"): "Err5 silence loses the selected motion profile. No confirmed same-binding return after recovery.",
    ("16", "G1"): "The conflict clear needs motion 28. The stopped Err5 interlock rejects its RUNNING bit.",
    ("16", "A3"): "Requires A1 latched on the same drive, including its qualified return.",
    ("16", "A4"): "The inverted Y0 trial requires the same qualified alarm return as A1.",
    **{("16", name): "Stage 02 retains the 50000 increment/s ceiling. No separate boundary or creep observation."
       for name in ("F1", "F3", "R2")},
}


def folder_routes():
    """Use only the original typed selectors. No replay field supplies CLI options."""
    def folder(wired, case, procedure, address, *options):
        key = f"ESS/wb{wired}/{case}"
        if key in ROUTES:
            raise ValueError(f"duplicate wired case {key}")
        ROUTES[key] = Route("ESS", case, "folder", address, procedure, "per required level",
                            wired.split("+")[0], options, case != "P2r")

    for case, member, field, target in (
            ("S04", 1, "homing.auxiliary", 7), ("S05", 1, "drive.subdivision", 2000),
            ("S06", 1, "drive.position-mode", 1), ("S07", 1, "filters.input-filter", 3),
            ("S08", 1, "filters.deviation-threshold", 3999), ("S10", 1, "control.lock-delay", 201),
            ("S12", 4, "homing.auxiliary", 7)):
        facts = () if case == "S10" else ("--input-facts", "configure")
        folder("03", case, "restore", member, "--change", str(member), field, str(target), *facts)
    folder("04", "H01", "input-map", 1)
    folder("04", "H02", "y0-map", 4)
    folder("04", "H04", "restore", 1, "--change", "1", "filters.input-filter", "3", "--input-facts", "configure")
    folder("04", "H05", "restore", 4, "--change", "4", "io.y0", "9", "--assign-facts", "y0", "indicator", "either")
    folder("04", "H08", "input-map", 2, "--change", "2", "io.x3", "7", "--assign-facts", "x3",
           "triggers-inhibited", "--outputs", "mosfet2", "--expect-refusal", "mosfet2")
    for case, mode in (("M01", "map"), ("M05", "record")):
        folder("05", case, "status-mapping", 1, "--mapping-cases", mode,
               "--evidence-mib", "64", "--evidence-records", "200000")
    for case, value in (("F01", 3), ("F02", 2), ("F04", 2)):
        relay = ("--compare-relay", "--width-trials", "0") if case == "F04" else ()
        folder("05", case, "input-timing", 1, "--filter-value", str(value), *relay,
               "--traffic", "off", "--poll-depth", "1", "--evidence-mib", "64", "--evidence-records", "200000")
    for case in scenarios.bench_out.CASES:
        if ("06", case) not in HOLDS:
            folder("06", case, "outputs", 4, "--evidence-mib", "64", "--evidence-records", "200000")
    for case, spec in scenarios.bench_stop.CASES.items():
        extra = ("--deceleration", "100", "--stimulus", "input") if case == "S8" else ()
        if case == "S9":
            extra = ("--evidence-mib", "64", "--evidence-records", "200000")
        folder("07", case, "stop-inputs", 4, "--function", str(spec["functions"][0]), *extra)
    families = {v: k for k, v in scenarios.bench_starts.FAMILIES.items()}
    for case, spec in scenarios.bench_starts.CASES.items():
        if case != "R" and ("09", case) not in HOLDS:
            folder("09", case, families[spec["family"]], scenarios.bench_starts.OWNER,
                   "--evidence-mib", "64", "--evidence-records", "200000")
    for case in scenarios.bench_lim.CASES:
        if case not in ("L4", "L9"):
            folder("11", case, "limits", 4, "--over-limit", str(scenarios.bench_lim.CASES[case].get("over_limit", 0)))
    for case in scenarios.bench_sw.CASES:
        # Wired bench 12 measured bounds, with H0 retained as its own trial.
        folder("12", case, "switch", 4 if case in ("H12", "H13") else 1, "--search", "16",
               "--return-speed", "12", "--budget-gap-ms", "180", "--budget-decision-ms", "700",
               "--evidence-mib", "64", "--evidence-records", "200000")
    for case in scenarios.bench_pt.CASES:
        if case not in ("W0a", "P2", "P9", "P9s", "P10"):
            folder("13+21", case, "pt-segments", 4 if case == "P7" else 1,
                   "--evidence-mib", "64", "--evidence-records", "200000")
    for wired, procedure, module in (("14", "velocity-jog-pv", scenarios.bench_velocity),
                                     ("15", "control-tuning", scenarios.bench_tuning),
                                     ("16", "alarms-failures", scenarios.bench_alarms)):
        for case, spec in module.CASES.items():
            if ((wired, case) not in HOLDS and not spec.get("reason")
                    and spec["kind"] not in ("not-run", "in-f1", "collision")):
                address = 2 if wired == "16" or case.startswith("C") or case in ("T3", "T9") else 1
                if (wired == "15" and (case == "B" or spec.get("y0"))) or wired == "16":
                    address = 4
                folder(wired, case, procedure, address, "--evidence-mib", "64", "--evidence-records", "200000")


folder_routes()
VARIANTS = {}
VARIANT_REFUSALS = {}
for key, route in list(ROUTES.items()):
    if route.procedure == "input-timing" and route.case != "F04":
        for value in scenarios.TIMING_CANDIDATES:
            if (value == 2) != (route.case == "F02"):
                continue
            for member in (1, 2, 4):
                if member == 1 and str(value) == route.options[1]:
                    continue
                variant = f"{key}/member-{member}-filter-{value}"
                if value == 100:
                    VARIANT_REFUSALS[variant] = "Wired 05 N01 dropped filter 100. The checked setter rejects it."
                    continue
                VARIANTS[variant] = replace(
                    route, address=member, options=("--filter-value", str(value), *route.options[2:]))
    elif route.procedure == "switch":
        if route.case in ("H8", "H9"):
            option, choices = "--choices", range(12)
        else:
            option, choices = "--methods", scenarios.bench_sw.CASES[route.case]["methods"]
        for choice in choices:
            VARIANTS[f"{key}/{option[2:]}-{choice}"] = replace(route, options=(*route.options, option, str(choice)))
    elif route.procedure == "stop-inputs":
        for function in scenarios.bench_stop.CASES[route.case]["functions"]:
            VARIANTS[f"{key}/function-{function}"] = replace(route, options=("--function", str(function), *route.options[2:]))
    elif route.procedure == "limits" and route.case in scenarios.bench_lim.OTHER_DRIVE_CASES:
        for member in (1, 2):
            VARIANTS[f"{key}/member-{member}"] = replace(route, address=member, options=(*route.options, "--polls-only"))
VARIANTS["ESS/wb11/S4/mode-1"] = replace(ROUTES["ESS/wb11/S4"], options=("--over-limit", "1"))
ROUTES.update(VARIANTS)
# All 24 H9 trials exceed one 64 MiB trace. Keep both offsets together
# and require a verified return before opening the next choice.
H9 = "ESS/wb12/H9"
H9_CHOICES = tuple(f"{H9}/choices-{choice}" for choice in range(12))
del ROUTES[H9]


def expand_choices(cases):
    if H9 not in cases:
        return cases
    if set(cases).intersection(H9_CHOICES):
        raise ValueError("select either H9 or individual choices")
    index = cases.index(H9)
    return [*cases[:index], *H9_CHOICES, *cases[index+1:]]


for key, name in zip(hil_soak.SEGMENTS, soak.CASES):
    ROUTES[key] = Route("ESS", name, "soak", soak.starts.OWNER, name, "drive-reported", "20", action=True)
for key, name in zip(hil_soak.CONTROLS, soak.CASES):
    ROUTES[key] = Route("ESS", name, "soak", soak.starts.OWNER, "control", "drive-reported", "20", action=True)
REQUIRED = {"ESS": tuple(f"ESS/B01/{a}" for a in (1, 2, 4)),
            "LC57BK": ("LC57BK/12A/Q1",), "TL57": ("TL57/12/3",)}
PROBE = {"ESS": ("probe", "ess_rs", "raw_model"), "LC57BK": (
    "lc57-probe", probe.lc57.PROFILE, "raw_subdivision"), "TL57": (
    "tl57-probe", probe.tl57.PROFILE, "raw_version")}


def read_bounded(path, limit):
    with Path(path).open("rb") as stream:
        raw = stream.read(limit + 1)
    if len(raw) > limit:
        raise ValueError(f"{Path(path).name}: input exceeds size bound")
    return raw


def decode(raw):
    return json.loads(raw, object_pairs_hook=probe.unique_object, parse_constant=probe.invalid_constant)


def read_json(path, limit=MAX_TAPE_BYTES):
    return decode(read_bounded(path, limit))


def encoded(value):
    return (json.dumps(value, sort_keys=True, indent=2, allow_nan=False) + "\n").encode("utf-8")


def write_new(path, value):
    data = encoded(value)
    with path.open("xb") as stream:
        if stream.write(data) != len(data):
            raise OSError("short evidence write")


def artifact(path):
    path = Path(path).resolve(strict=True)
    return {"path": str(path), "sha256": records.sha256_file(path), "bytes": path.stat().st_size}


def source_inputs():
    """Include checked-out bytes, including unstaged runner repairs."""
    patterns = ("scripts", "include", "src", "examples", "test", "cmake", "boards", "CMakeLists.txt", "platformio.ini",
                "library.json", "library.properties", "README.md", "CHANGELOG.md", "LICENSE",
                ".github/workflows/verify.yml", "docs/reference/ess_rs_registers.json",
                "docs/prompts/ess_driver", "docs/reference/ess_rs_operations.json",
                "docs/prompts/lichuan_lc57bk_rs485", "docs/prompts/lichuan_tl57_rs485",
                "docs/archive/prompts/ess_driver", "docs/reports/2026-12-20_ess_01",
                "docs/archive/prompts/ess_wired_bench", "docs/ess_pair_writes.md",
                "docs/reports/2026-11-26_wired_bench_20_soak_regression_closeout.md",
                CROSSWALK, "docs/reports/2026-12-20_ess_01.md", "docs/reports/wired_bench_baseline.json", "docs/bench_io.md",
                "docs/bench_scenarios.md", "docs/hardware_bench.md", "docs/ess_api_cli_coverage.md",
                "docs/reports/2026-12-26_ess_06.md", "docs/reports/2026-12-27_offline_followup.md",
                "docs/reports/2026-12-28_ess_11.md")
    names = subprocess.check_output(["git", "ls-files", "--cached", "--others", "--exclude-standard",
                                     "-z", "--", *patterns], cwd=ROOT).decode().split("\0")
    names = sorted(set(names) - {""})
    digest = hashlib.sha256()
    for name in names:
        digest.update(name.encode("utf-8") + b"\0")
        if name == "docs/prompts/ess_driver/README.md":
            # The two downstream progress rows report on this payload.
            # Keep their specifications and the prerequisite reviews in scope.
            content = (ROOT / name).read_bytes()
            content = re.sub(rb"^\| (?:21|12) \| (?:Pending|Partial|Complete|Blocked) \| .*?$",
                             b"", content, flags=re.M)
            digest.update(hashlib.sha256(content).digest())
        else:
            digest.update(bytes.fromhex(records.sha256_file(ROOT / name)))
    head = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT).decode().strip()
    return {"commit": head, "sha256": digest.hexdigest(), "files": len(names)}


class Clock:
    def __init__(self):
        self.seconds = 0.0

    def __call__(self):
        return self.seconds

    def sleep(self, seconds):
        self.seconds += seconds


class Tape:
    """One memory-only connection. Match each emitted line before delivering its RX."""

    def __init__(self, raw, *, route, framework, fixture, image):
        value = decode(raw)
        if (not isinstance(value, dict) or set(value) != {"fixture", "framework", "image", "case", "exchanges"}
                or value["fixture"] != fixture or value["framework"] != framework
                or value["image"] != image or value["case"] != route):
            raise ValueError(f"{route}: replay identity differs from plan")
        rows = value["exchanges"]
        if not isinstance(rows, list) or not rows or len(rows) > MAX_EXCHANGES:
            raise ValueError(f"{route}: replay needs a bounded nonempty set of exchanges")
        self.validate_rows(route, rows)
        self.initialize(rows)

    @staticmethod
    def validate_rows(route, rows):
        for row in rows:
            if (not isinstance(row, dict) or set(row) - {"ticks"} != {"tx", "rx"}
                    or not isinstance(row["tx"], str) or not re.fullmatch(r"@[0-9]{1,10} [^\r\n]{1,1024}", row["tx"])
                    or not isinstance(row["rx"], list) or any(
                        not isinstance(line, str) or "\n" in line or "\r" in line for line in row["rx"])):
                raise ValueError(f"{route}: invalid replay exchange")
            if "ticks" in row:
                # Each native service interval ends at a cumulative RX line count.
                ticks = row["ticks"]
                if not isinstance(ticks, list) or not 1 <= len(ticks) <= 3000:
                    raise ValueError(f"{route}: invalid replay timing")
                last = 0
                for tick in ticks:
                    if (not isinstance(tick, list) or len(tick) not in (2, 3) or any(type(n) is not int for n in tick)
                            or not 0 < tick[0] <= 2500000 or not last <= tick[1] <= len(row["rx"])
                            or (len(tick) == 3 and not 0 < tick[2] <= 2000000)):
                        raise ValueError(f"{route}: invalid replay tick")
                    last = tick[1]
                if last != len(row["rx"]):
                    raise ValueError(f"{route}: incomplete replay ticks")

    def initialize(self, rows):
        self.rows, self.index, self.buffer = rows, 0, bytearray()
        self.ticks = deque()
        self.clock = Clock()
        self.closed = False

    def write(self, data):
        if self.closed or self.index >= len(self.rows):
            raise probe.BenchError("unexpected command outside the rehearsal tape")
        row = self.rows[self.index]
        if data != (row["tx"] + "\n").encode("utf-8"):
            raise probe.BenchError(f"rehearsal command differs at exchange {self.index + 1}")
        if self.ticks:
            raise probe.BenchError("command overtook a recorded device interval")
        self.index += 1
        self.lines = row["rx"]
        self.ticks = deque(row.get("ticks", [[0, len(self.lines)]]))
        self.sent = 0
        self.advance()
        return len(data)

    def sleep(self, seconds):
        delay = round(seconds * 1e6)
        if 1 <= delay <= 2000000 and self.ticks and len(self.ticks[0]) == 3:
            self.advance(delay)
        else:
            self.clock.sleep(seconds)

    def advance(self, delay=None):
        if not self.ticks:
            self.clock.sleep(.001)
            return
        tick = self.ticks[0]
        if (tick[2] if len(tick) == 3 else None) != delay:
            raise probe.BenchError("device sleep differs from recorded interval")
        elapsed, count = self.ticks.popleft()[:2]
        self.clock.sleep(elapsed / 1e6)
        self.buffer.extend("".join(line + "\n" for line in self.lines[self.sent:count]).encode("utf-8"))
        self.sent = count

    def read(self, size):
        if not self.buffer:
            self.advance()
        data = bytes(self.buffer[:size])
        del self.buffer[:size]
        return data

    def close(self):
        self.closed = True

    def complete(self):
        return self.index == len(self.rows) and not self.buffer and not self.ticks


class SegmentTape(Tape):
    """K1 has one gzip stream per segment, with one bounded exchange per line."""
    def __init__(self, artifact_info, *, route, framework, fixture, image):
        self.initialize([])
        self.file = artifact_info
        self.identity = dict(case=route, framework=framework, fixture=fixture, image=image)
        self.stream = None
        self.count = 0
        self.finished = False
        with gzip.open(self.file["path"], "rb") as stream:
            self.header(stream)

    def header(self, stream):
        if hil_stress.line(stream) != self.identity:
            raise ValueError("K1 tape identity differs")

    def write(self, data):
        if self.closed or self.count >= MAX_EXCHANGES or self.buffer or self.ticks:
            raise probe.BenchError("outside K1 tape or incomplete prior interval")
        if self.stream is None:
            if artifact(self.file["path"]) != self.file:
                raise probe.BenchError("K1 segment changed after admission")
            self.stream = gzip.open(self.file["path"], "rb")
            self.header(self.stream)
        raw = self.stream.readline(hil_soak.MAX_ROW + 1)
        if (len(raw) > hil_soak.MAX_ROW or not raw.endswith(b"\n")
                or self.stream.tell() > 2 * 1024**3):
            raise probe.BenchError("missing or oversized K1 exchange")
        row = decode(raw)
        if not isinstance(row, dict) or not row.get("ticks"):
            raise probe.BenchError("missing K1 device clock")
        self.rows = [row]
        self.validate_rows(self.identity["case"], self.rows)
        self.count += 1
        self.index = 0
        return super().write(data)

    def close(self):
        if self.stream and not self.closed:
            try:
                self.finished = self.stream.read(1) == b"" and super().complete()
            finally:
                self.stream.close()
                self.closed = True
        super().close()

    def complete(self):
        return self.finished and self.count > 0


RECORD_OWNERS = ("folder", "multi", "soak", "link", "pair")


def setting_plan(route, relations, *, fixture=False):
    baseline = records.load_baseline()
    if (not isinstance(relations, list) or len(relations) != 1 or not isinstance(relations[0], dict)
            or str(relations[0].get("evidence")).startswith("synthetic:") == fixture):
        raise ValueError("the ordinary start word requires one matching source on the same drive")
    entry = dict(drive=route.address, key=route.procedure, index=None, candidate=0)
    facts = {str(route.address): dict(configure={}, start_speed_relation=relations[0])}
    steps, refusal = records.plan_entry(baseline, entry, "21", facts, restore=False)
    inverse = records.restoration_plan(baseline, [entry], "21", facts)
    if refusal or not inverse["admissible"] or len(inverse["steps"]) != 2 or steps[0]["expected_prior"] != 30:
        raise ValueError("start word requires a checked prior, exact inverse and matching relation")
    return dict(relations=relations, procedure_plan=json.loads(encoded(dict(
        forward=steps[0], inverse=inverse, prepared_stop="addressed fast stop", motion=False,
        evidence="native 0x0020 prior, readback, inverse and renewed relation only"))))


def target_plan(address):
    words = records.load_baseline()["drives"][str(address)]["reads"]["motion-profile"]["raw"]
    candidate = [1, 2]
    original = int.from_bytes(b"".join(w.to_bytes(2, "big") for w in words[-2:]), "big", signed=True)
    if original == 65538 or not probe.active_target_in_range(*words[-2:], 0):
        raise ValueError("unqualified inverse or unchanged active pair")
    return dict(original=words, candidate=words[:4] + candidate, expected=original, requested=65538,
                setup="verify 1,2,4 idle with baseline inputs and outputs off, then select 1",
                inverse="restore original by update source ID after standstill and full readback",
                evidence="two checked FC10 and paired FC03 readbacks, six-word snapshots and zero pulses",
                starts=0, stop="one addressed fast stop on unexpected motion, no write replay")


def run_phase(route, step, tape, publish):
    console = probe.Console(tape, clock=tape.clock, sleeper=tape.sleep, on_event=publish)
    record = {}
    scenarios.motion.run_phase(console, route.procedure, record, route.address, comparison=route.options or None)
    ending = checked_standstill(console, route.address, step["timeout_s"], prior=record["stop"])[-1]
    if route.options and (record["cleanup"] != "stopped_and_restored"
                          or record["restoration"]["current"] != record["profile"]["original"]):
        raise probe.BenchError("motion cleanup differs from the original profile")
    return dict(stop=record["stop"], comparison=record.get("comparison"), ending=ending["operation_id"],
                restoration=record.get("restoration"), physical_effect="unknown")


def run_target(route, step, tape, publish):
    console = probe.Console(tape, clock=tape.clock, sleeper=tape.sleep, on_event=publish)
    timeout, address = step["timeout_s"], route.address
    plan = step["procedure_plan"]
    baseline = records.load_baseline()
    console.identify(timeout_s=timeout)
    if records.check_declarations(console, timeout_s=timeout)["verdict"] != "PASS":
        raise probe.BenchError("active pair requires known wiring")
    origin = {}
    pulses = None
    binding = None
    snapshots = []

    def gate(expected):
        nonlocal binding, pulses
        for member in (2, 4, address):
            drive = baseline["drives"][str(member)]
            identity, config = [
                console.command(name, address=member, timeout_s=timeout, **kwargs)
                for name, kwargs in (("read-identity", {}), ("read-config", {}))]
            raw = drive["reads"]["io"]["raw"]
            # The owner interlocks the selected I/O operation while the inverse is due.
            # The fresh configuration still supplies all four assignments and polarity.
            if member != address or console.target_pair_pin is None:
                io = console.command("io", address=member, driver_args=("read",), timeout_s=timeout)
                if records.input_agreement(member, io, config) or io["observation"]["raw"] != raw:
                    raise probe.BenchError("active pair wiring differs from baseline")
            if (not records._same_raw_words(drive["live"]["identity"]["raw"], records.raw_of("identity", identity))
                    or not records._same_raw_words(drive["reads"]["config"]["raw"], config["config"]["raw"])
                    or config["config"]["raw"]["word_order"] or any(7 <= f <= 17 for f in raw[1:5])
                    or config["config"]["raw"]["input_polarity"] != raw[0]
                    or [e["function"] if e["known"] else None for e in config["config"]["inputs"]] != raw[1:5]):
                raise probe.BenchError("identity, layout or inhibition changed")
            state = checked_standstill(console, member, timeout, stop_on_motion=True)[-1]
            pos = state["state_blocks"][2]["position_words"]
            if state["state_blocks"][1]["raw_inputs"] or origin.setdefault(member, pos) != pos:
                raise probe.BenchError("active input or position change during target check")
        binding = records.read_binding(state, address, binding)
        view = records._bench_view(console.command("bench", host_args=(), timeout_s=timeout))
        outputs = view["outputs"]
        counts = {k: v["ons"] for k, v in outputs.items()}
        if (set(counts) != set(probe.BENCH_OUTPUTS) or any(v["active"] for v in outputs.values())
                or pulses is not None and counts != pulses):
            raise probe.BenchError("output active or pulsed during target check")
        pulses = counts
        profile = scenarios.motion.profile_snapshot(console, timeout_s=timeout)
        fields = scenarios.position._binding(address, profile)
        if ((address, fields["binding_generation"], fields["serial_generation"]) != binding
                or profile["current"] != expected or profile["original"] != plan["original"]):
            raise probe.BenchError("six-word active profile differs")
        snapshots.append(profile)

    records.use_drive(console, address, timeout_s=timeout)
    gate(plan["original"])
    results = []
    for kind, before, after in (("update", "original", "candidate"), ("restore", "candidate", "original")):
        probe.install_input_facts(console, address, "configure", timeout_s=timeout)
        values = (str(plan["expected"]), str(plan["requested"])) if not results else (str(results[0]["source_id"]),)
        reply = console.command("target-pair", address=address, timeout_s=timeout,
                                host_args=(kind, str(address), *values, "triggers-inhibited"))
        if (reply.get("ok") is not True or reply["pair_state"] != ("restore_due" if not results else "restored")
                or reply["before"] != plan[before][-2:] or reply["readback"] != plan[after][-2:]
                or reply["execution"] != "acknowledged" or reply["unchanged"]):
            raise probe.BenchError("target pair unresolved, no replay")
        results.append(reply)
        gate(plan[after])
    if console.command("motion-profile", host_args=("forget",), timeout_s=timeout).get("ok") is not True:
        raise probe.BenchError("active profile closure unconfirmed")
    return dict(terminals=results, snapshots=snapshots, pulses=0, physical_effect="unknown")


def run_setting(route, step, tape, publish):
    console = probe.Console(tape, clock=tape.clock, sleeper=tape.sleep, on_event=publish)
    timeout, address = step["timeout_s"], route.address
    console.identify(timeout_s=timeout)
    records.use_drive(console, address, timeout_s=timeout)
    initial = checked_standstill(console, address, timeout, stop_on_motion=True)[-1]
    binding = records.read_binding(initial, address)
    # Check the prior and both directions again before issuing the setting.
    plan = setting_plan(route, step["relations"], fixture=step.get("fixture_step", False))["procedure_plan"]
    if plan != step["procedure_plan"]:
        raise probe.BenchError("changed setter plan")
    forward = plan["forward"]
    attempt = records.apply_write(console, forward, timeout_s=timeout, binding=binding)
    reply = attempt["reply"]
    if not attempt["written"] or attempt["uncertain"] or reply["operation_id"] <= initial["operation_id"]:
        raise probe.BenchError("start word unresolved, no replay")
    records.read_binding(reply, address, binding)
    current, read = records.readback(console, forward, timeout_s=timeout)
    records.check_profile_read(read, binding)
    if current != forward["target"]:
        raise probe.BenchError("ordinary start word readback differs")
    stopped = checked_standstill(console, address, timeout, prior=reply, stop_on_motion=True)[-1]
    returned = records.restore(console, plan["inverse"], binding=binding, timeout_s=timeout)
    if (len(returned) != 2 or not returned[0]["written"] or returned[0]["before"] != current
            or any(r["drive"] != address or r["restored"] is not True or r["uncertain"]
                   or r["ending"] != forward["expected_prior"] for r in returned)):
        raise probe.BenchError("ordinary start word restoration or relation unconfirmed")
    final = checked_standstill(console, address, timeout, prior=stopped, stop_on_motion=True)[-1]
    if initial["state_blocks"][2]["position_words"] != final["state_blocks"][2]["position_words"]:
        raise probe.BenchError("position changed during setting trial")
    return dict(readback=current, source=initial["operation_id"], setter=reply["operation_id"],
                restoration=returned, ending=final["operation_id"], activation="unknown", persistence="unknown")


def folder_arguments(route, image_path, commit, path, relay_used=None, relations=None, prior_l1=None, *, fixture=False):
    common = ["--firmware", image_path, "--commit", commit, "--run-dir", str(path),
              "--image-level", "21", "--timeout", "3"]
    if route.owner == "multi":
        args = multi.arguments(common + ["--group", route.procedure, *route.options])
    elif route.owner == "link":
        args = link.arguments(common + ["--case", route.case])
    elif route.owner == "pair":
        args = pairs.arguments(["--firmware", image_path, "--commit", commit, "--run-dir", str(path),
                                "--timeout", "3", "--case", route.case])
    elif route.owner == "soak":
        relay_arg = ",".join(f"{r}={relay_used[r]}" for r in stress.RELAYS)
        if route.case == "smoke":
            args = soak.arguments(common + ["--case-id", "smoke", "--cases", "1", "--only", route.procedure,
                                            "--duration", str(SMOKE_SECONDS), "--relay-used", relay_arg])
            args.check_health = hil_stress.check_health
        else:
            args = hil_soak.arguments(common, route.case, relay_arg, control=route.procedure == "control")
    else:
        selector = ["--case" if route.wired in ("03", "04", "06", "07") else "--cases", route.case]
        if route.wired == "05":
            selector = []
        if route.procedure == "pt-segments" and route.case in ("P3", "P3s"):
            selector.insert(1, "P1" if route.case == "P3" else "P11")
        if route.procedure == "velocity-jog-pv" and route.case == "C4":
            selector.insert(1, "C1")
        args = scenarios.arguments(common + ["--scenario", route.procedure, "--address", str(route.address),
                                             *selector, *route.options], synthetic_pt=not fixture)
        if prior_l1:
            args.l1_run = Path(prior_l1["folder"])
    if route.owner == "soak" and relations is None:
        hil_soak.set_relations(args, {})
    if relations is not None:
        if not isinstance(relations, list) or not 1 <= len(relations) <= 3:
            raise ValueError("use one relation per qualified member")
        members = {}
        for row in relations:
            address = row.get("address") if isinstance(row, dict) else None
            if (type(address) is not int or address not in (1, 2, 4) or address in members
                    or str(row.get("evidence")).startswith("synthetic:") == fixture
                    or records.needs_activation(address, row.get("raw_word"))
                    and str(row.get("activation_evidence")).startswith("synthetic:") == fixture):
                raise ValueError("invalid or duplicate member evidence")
            members[address] = row
        if route.owner == "soak":
            hil_soak.set_relations(args, members)
        elif (route.procedure == "input-start-single" or
              route.procedure == "position-interrupt" and scenarios.bench_starts.CASES[route.case]["kind"] == "interrupt"
              ) and set(members) == {route.address}:
            args.group_relations = members
        elif (route.procedure in ("MOTION", "input-start-shared") or
                (route.procedure == "stop-inputs" and args.case in ("G1", "G2"))):
            args.group_relations = members
        elif len(members) == 1 and route.address in members:
            if route.procedure == "velocity-jog-pv" and route.case == "V1":
                args.v1_restore_relation = members[route.address]
            elif (route.procedure in ("limits", "stop-inputs", "control-tuning", "pt-segments")
                  and scenarios._position_cases(args) or route.procedure == "switch" and route.case == "H13"
                  or route.procedure == "outputs" and route.case in scenarios.MOTION_CASES):
                args.position_relation = members[route.address]
            else:
                raise ValueError("no relation accepted for this trial")
        else:
            raise ValueError("selected relation belongs to another member")
    return args


def nested_plan(route, image, commit, relay_used, relations=None, prior_l1=None, *, run_date=None):
    path = f"{run_date}_wb{route.wired}_campaign" if run_date else f"2000-01-01_wb{route.wired}_rehearsal"
    args = folder_arguments(route, image["path"], commit, path, relay_used, relations, prior_l1,
                            fixture=bool(run_date))
    baseline = records.load_baseline()
    if route.owner == "multi":
        plan = multi.scenario_record(args, image, commit, baseline)
        if args.group == "MOTION":
            multi.check_motion_evidence(plan, baseline)
    elif route.owner == "link":
        plan = link.scenario_record(args, image, commit, baseline)
    elif route.owner == "pair":
        plan = pairs.scenario_record(args, route.case, image, commit)
    elif route.owner == "soak":
        plan = soak.scenario_record(args, image, baseline)
        reserve = hil_soak.relay_reserve(route.case, route.procedure == "control")
        problems = stress.plan_check(soak.plan_steps(args.only), relay_used, reserve)
        if problems:
            raise ValueError("; ".join(problems))
    else:
        plan = scenarios.folder_plan(args, baseline)
    restore = plan["restoration_plan"]
    refused = [*restore["refused"], *(w["refusal"] for w in plan.get("case_writes", []) if w.get("refusal"))]
    if "position_hold" in plan["bounds"] or restore["admissible"] is not True or refused:
        reason = plan["bounds"].get("position_hold") or "; ".join(r["reason"] for r in refused)
        raise ValueError(f"{route.case}: unresolved prerequisite or inverse: {reason}")
    # Normalize integer keys the same way as the record writer.
    procedure = json.loads(json.dumps(plan, allow_nan=False))
    return {"record": path, "procedure_plan": procedure, "relay_used": relay_used, "relations": relations,
            "prior_l1": prior_l1, "relay_reserve": reserve if route.owner == "soak" else {}}


def trial_files(folder):
    """Include the raw session and console transcript as well as the decoded trial."""
    return [artifact(path) for path in sorted(folder.iterdir()) if path.is_file()]


def prior_run(path, image, framework, source, *, fixture=False):
    root = Path(path).resolve(strict=True)
    report = read_json(root / "campaign.json")
    prefix = "fixture" if fixture else "rehearsal"
    marker = root / f"{prefix}-closed.json"
    plan = read_json(marker)
    last = report["steps"][-1]
    original = plan.pop("plan_sha256")
    index = len(plan["steps"])
    if (report["mode"] != ("fixture" if fixture else "synthetic")
            or report["fixture"] != ("ess" if fixture else "sim-ess") or report["framework"] != framework
            or report["physical_credit"] is not False or report["run"] != root.name
            or last["record"] != f"{index:03d}/{plan['steps'][-1]['record']}"
            or encoded(last) != encoded(read_json(root / f"{index:03d}.result.json"))
            or report["image"] != image or report["source"] != source or report["ok"] is not True
            or original != hashlib.sha256(encoded(plan)).hexdigest() or report["plan_sha256"] != original
            or any(plan[k] != report[k] for k in ("framework", "fixture", "source", "image", "mode", "profile"))
            or (root / f"{prefix}-open.json").exists() or len(report["steps"]) != len(plan["steps"])
            or any(r["verdict"] != "PASS" or r["transport_closed"] is not True or r["step_id"] != s["step_id"]
                   or r["id"] != s["id"] for r, s in zip(report["steps"], plan["steps"]))
            or last["id"] != "ESS/wb11/L1"
            or last["verdict"] != "PASS" or last["step_id"] != plan["steps"][-1]["step_id"]):
        raise ValueError("S4 requires a separate completed L1 campaign on this image")
    folder = (root / last["record"]).resolve(strict=True)
    if not folder.is_relative_to(root):
        raise ValueError("prior record outside its campaign")
    if (last["result"].get("files") != trial_files(folder)
            or any(encoded(row) != encoded(read_json(root / f"{i:03d}.result.json"))
                   or (not fixture and artifact(step["tape"]["path"]) != dict(step["tape"], sha256=step["tape"]["sha256"].upper()))
                   for i, (row, step) in enumerate(zip(report["steps"], plan["steps"]), 1))):
        raise ValueError("prior L1 inputs or evidence changed")
    return dict(folder=str(folder), result=artifact(root / f"{index:03d}.result.json"),
                inputs=last["result"]["files"],
                report=artifact(root / "campaign.json"), plan=artifact(marker))


def profile_authorization(fixture, image, cases):
    return dict(fixture=fixture, model=FIXTURES[fixture], address=2, baud=38400, format="8N1",
                image=image, cases=cases, scope="synthetic reads only")


def make_plan(selection, inventory, *, admission=None):
    fields = {"fixture", "framework", "image", "cases"}
    if not admission:
        fields.add("tapes")
    if not isinstance(selection, dict) or set(selection) - {"relay_used", "relations", "authorization", "prior_l1"} != fields:
        raise ValueError("selection needs fixture, framework, image, cases and tapes")
    fixture, framework = selection["fixture"], selection["framework"]
    fixtures = {k.removeprefix("sim-"): v for k, v in FIXTURES.items()} if admission else FIXTURES
    if not isinstance(fixture, str) or fixture not in fixtures or framework not in FRAMEWORKS:
        raise ValueError("unknown fixture or framework")
    if any(n in inventory["pending_software"] for n in (7, 19)):
        raise ValueError("reviewed stages 07 and 19 must precede rehearsal")
    profile = fixtures[fixture]
    ids, paths = selection["cases"], selection.get("tapes", {})
    if (not isinstance(ids, list) or not 1 <= len(ids) <= MAX_CASES or
            not all(isinstance(k, str) for k in ids) or len(set(ids)) != len(ids)):
        raise ValueError("select distinct cases and one tape for each case")
    selected = ids
    ids = expand_choices(ids)
    if hil_soak.CAMPAIGN in ids:
        if ids[-1] != hil_soak.CAMPAIGN or "ESS/workload/smoke" not in ids:
            raise ValueError("K1 requires a preceding smoke and must end this selection")
        ids = [*ids[:-1], *hil_soak.SEGMENTS]
    elif set(ids).intersection(hil_soak.SEGMENTS):
        raise ValueError("select K1 with all fourteen segments")
    if hil_soak.CONTROLS[-1] in ids and ids[-1] != hil_soak.CONTROLS[-1]:
        raise ValueError("end the selection after the PT control and carry forward measured relay totals")
    if not isinstance(paths, dict) or (not admission and set(paths) != set(ids)) or len(set(ids)) != len(ids):
        raise ValueError("select distinct cases and one tape for each case")
    relations = selection.get("relations", {})
    if not isinstance(relations, dict) or relations.keys() - set(ids):
        raise ValueError("relation for an unselected trial")
    for key in ids:
        info = inventory["cases"].get(key)
        if info is None or info["profile"] != profile:
            raise ValueError(f"{key}: unknown case or wrong fixture profile")
        if key not in ROUTES:
            raise ValueError(f"{key}: {info['reason']}")
    if "ESS/wb13+21/W0c" in ids and "ESS/wb13+21/W0b" not in ids[:ids.index("ESS/wb13+21/W0c")]:
        raise ValueError("signed W0c requires a preceding W0b on this image and drive")
    required = list(REQUIRED[profile])
    if profile == "LC57BK":
        if any("/12B/" in key for key in ids):
            required = ["LC57BK/12B/1"]
            if any("/12A/" in key for key in ids):
                raise ValueError("use a separate selection for LC57BK first contact")
        elif "LC57BK/12A/Q6" in ids:
            required.append("LC57BK/12A/Q2")
    if profile == "ESS" and any(ROUTES[key].action or ROUTES[key].owner in RECORD_OWNERS for key in ids):
        required.extend(f"ESS/standstill/{a}" for a in (1, 2, 4))
    with_smoke = "ESS/workload/smoke" in ids
    if any(ROUTES[key].owner == "stress" for key in ids):
        if not with_smoke or any(ids.index(key) < ids.index("ESS/workload/smoke")
                                 for key in ids if ROUTES[key].owner == "stress"):
            raise ValueError("K2 requires a preceding smoke on the same image")
    relay_used = selection.get("relay_used")
    if any(ROUTES[key].action for key in ids):
        required.extend(("ESS/wb19/D1", "ESS/wb04/H06"))
        required.extend(f"ESS/stop-check/{a}" for a in (1, 2, 4))
    uses_relays = with_smoke or bool(set(ids).intersection(hil_soak.CONTROLS))
    if uses_relays:
        if (not isinstance(relay_used, dict) or set(relay_used) != set(stress.RELAYS)
                or any(type(n) is not int or not 0 <= n < stress.RELAY_BUDGET for n in relay_used.values())):
            raise ValueError("smoke requires stated relay totals with remaining budget")
        if any(relay_used[name] < floor for name, floor in RELAY_FLOOR.items()):
            raise ValueError("relay totals below wired 20 final upper bounds")
    elif "relay_used" in selection:
        raise ValueError("relay totals require a smoke selection")
    if ids[:len(required)] != required:
        raise ValueError("required initial steps in order: " + ", ".join(required))
    for isolated in ("ESS/wb14/PV6", "ESS/wb11/L1", "ESS/15/active-pair"):
        if isolated in ids and ids != [*required, isolated]:
            raise ValueError(f"{isolated} runs alone after the initial checks")
    if not isinstance(selection["image"], str) or any(not isinstance(path, str) for path in paths.values()):
        raise ValueError("image and tape paths must be strings")
    image = artifact(selection["image"])
    if not image["bytes"]:
        raise ValueError("empty image artifact")
    if profile != "ESS" and not admission:
        if encoded(selection.get("authorization")) != encoded(profile_authorization(fixture, image["sha256"], ids)):
            raise ValueError("require separate authorization for this synthetic fixture, model, image and case list")
    elif "authorization" in selection:
        raise ValueError("Lichuan fixture declarations cannot authorize the ESS fixture")
    source = source_inputs()
    mode_one = "ESS/wb11/S4/mode-1"
    if (mode_one in ids) != ("prior_l1" in selection) or (
            mode_one in ids and ids != [*required, mode_one]):
        raise ValueError("S4 mode 1 runs alone after a separate verified L1 campaign")
    prior = prior_run(selection["prior_l1"], image, framework, source, fixture=bool(admission)) if mode_one in ids else None
    steps, tapes = [], []
    remaining = MAX_TAPE_BYTES
    for index, key in enumerate(ids, 1):
        route = ROUTES[key]
        identity = dict(route=key, framework=framework, fixture=fixture, image=image["sha256"])
        if admission:
            tape = None
        elif key in hil_soak.SEGMENTS:
            path = Path(paths[key]).resolve(strict=True)
            if path.stat().st_size > 512 * 1024**2:
                raise ValueError("oversized K1 recording")
            tape = artifact(path)
            tapes.append(SegmentTape(tape, **identity))
        else:
            path = Path(paths[key]).resolve(strict=True)
            raw = read_bounded(path, remaining)
            remaining -= len(raw)
            tape = {"path": str(path), "sha256": hashlib.sha256(raw).hexdigest(), "bytes": len(raw)}
            adapter = hil_stress.Console if route.owner == "stress" else Tape
            tapes.append(adapter(raw, **identity))
        extra = (nested_plan(route, image, source["commit"], relay_used if route.owner == "soak" else None,
                             relations.get(key), prior if key == mode_one else None,
                             run_date=admission["date"] if admission else None)
                 if route.owner in RECORD_OWNERS else {})
        if route.owner == "setting":
            extra = setting_plan(route, relations.get(key), fixture=bool(admission))
        if route.owner == "target":
            extra = dict(procedure_plan=target_plan(route.address))
        if route.owner == "phase":
            extra = dict(procedure_plan=dict(commands=scenarios.motion.phase_plan(
                route.procedure, route.address, route.options or None), observation="stable endpoint after stop"))
        if route.owner == "reads":
            extra = dict(procedure_plan=dict(reads=route.options, address=2, baud=38400, format="8N1",
                                             writes=[], stop="no motion admitted", inverse="no changes"))
        if route.owner in ("standstill", "stop"):
            extra = dict(procedure_plan=dict(
                observation="two fresh same-binding samples with zero speed, enabled, alarm-free and position stable",
                stop="one addressed fast stop on unexpected motion, confirm standstill and fail",
                stationary_stop=route.owner == "stop", inverse="no settings changed"))
        if key in relations and not extra.get("relations"):
            raise ValueError("unexpected relation")
        if route.owner == "stress":
            _, spec = hil_stress.arguments(route.procedure, "stress", relay_used)
            extra = dict(procedure_plan=spec, relay_used=relay_used)
        # Allow space for both the incremental trace and the transcript, plus cleanup records.
        trace_limit = (2048 * 1024**2 if route.owner == "soak" and route.case != "smoke"
                       else hil_stress.MAX_BYTES if route.owner == "stress" else MAX_TAPE_BYTES)
        steps.append(dict(id=key, case=route.case, profile=profile, framework=framework, address=route.address,
                          evidence_headroom_bytes=2 * trace_limit + MAX_TAPE_BYTES,
                          step_id=f"{profile}/{framework}/{image['sha256']}/{index:03d}/{key}",
                          owner=route.owner, procedure=route.procedure, level=route.level, **extra,
                          setup=(["identify console", "two stable reads on this member"]
                                 if route.owner == "stop" else ["identify console"]),
                          cleanup=["release retained result", "close synthetic transport"],
                          repetitions=B01_COUNT if route.case == "B01" else 1, timeout_s=3, tape=tape))
    normalized = dict(fixture=fixture, framework=framework, image=image["path"], cases=selected)
    if not admission:
        normalized["tapes"] = {s["id"]: s["tape"]["path"] for s in steps}
    if uses_relays:
        normalized["relay_used"] = relay_used
    if relations:
        normalized["relations"] = relations
    if prior:
        normalized["prior_l1"] = str(Path(selection["prior_l1"]).resolve())
    if profile != "ESS" and not admission:
        normalized["authorization"] = selection["authorization"]
    plan = dict(schema=2, mode="synthetic", fixture=fixture, profile=profile, framework=framework,
                image=image, steps=steps, source=source, selection=normalized, live_authorized=False,
                omitted=[dict(info, id=key, reason=info["reason"] or "Not selected for this run.")
                         for key, info in inventory["cases"].items()
                         if info["profile"] == profile and key not in ids and key not in selected])
    if admission:
        plan.update(mode="fixture", admission=admission)
        for step in steps:
            step.pop("tape")
            step.update(fixture_step=True, cleanup=["release retained result", "verify cleanup", "close port"])
        return plan, tapes  # Fixture admission adds relay bounds before sealing.
    return seal_plan(plan), tapes


def seal_plan(plan):
    return {**plan, "plan_sha256": hashlib.sha256(encoded(plan)).hexdigest()}


def prepare(selection, inventory):
    return make_plan(selection, inventory)[0]


def run_probe(route, step, tape, publish):
    console = probe.Console(tape, clock=tape.clock, sleeper=tape.sleep, on_event=publish)
    console.identify(timeout_s=step["timeout_s"])
    command, profile, field = PROBE[route.profile]
    expected = None
    if route.profile == "ESS":
        drive = records.load_baseline()["drives"][str(route.address)]
        expected = drive["live"]["identity"]["raw"]["raw_model"]
    readings = []
    for _ in range(step["repetitions"]):
        reply = console.command(command, address=route.address, timeout_s=step["timeout_s"])
        if (reply.get("profile") != profile or reply.get("address") != route.address
                or reply.get("ok") is not True or type(reply.get(field)) is not int):
            raise probe.BenchError("probe did not return qualified profile and member evidence")
        if expected is not None and reply[field] != expected:
            raise probe.BenchError("probe model differs from baseline")
        if route.profile != "ESS":
            check_tuple(reply)
        if readings and reply["operation_id"] <= readings[-1]["operation_id"]:
            raise probe.BenchError("probe repeated a stale operation ID")
        readings.append({"raw": reply[field], "operation_id": reply["operation_id"]})
    return {"observation": field, "readings": readings, "identity": "responder only"}


def check_tuple(reply):
    serial = reply["host_serial"]
    if (serial["known"] is not True or serial["baud"] != 38400 or serial["format"] != "8N1"
            or type(serial["generation"]) is not int or serial["generation"] <= 0):
        raise probe.BenchError("reply outside authorized fixture tuple")
    return serial["generation"]


def run_reads(route, step, tape, publish):
    console = probe.Console(tape, clock=tape.clock, sleeper=tape.sleep, on_event=publish)
    console.identify(timeout_s=step["timeout_s"])
    command = {"LC57BK": "lc57-read", "TL57": "tl57-read"}[route.profile]
    samples, binding, last = {}, None, 0
    for kind in route.options:
        before = tape.clock()
        item = console.command(command, address=route.address, host_args=(kind,), timeout_s=step["timeout_s"])
        current = (check_tuple(item), item["binding_generation"], item["configuration_generation"])
        if (item["ok"] is not True or item["stale"] is not False or item["outcome"] != "success"
                or type(item["operation_id"]) is not int or item["operation_id"] <= last
                or binding is not None and current != binding):
            raise probe.BenchError("unconfirmed or stale fixture read")
        last = item["operation_id"]
        binding = current
        samples[kind] = dict(reply=item, elapsed_s=tape.clock()-before)
    config = samples["config"]["reply"]
    if route.profile == "LC57BK":
        observation = config["raw_subdivision"]
        limits = ["unqualified status address, encoder and activation", "no switch, restart or negative trial"]
    else:
        observation = samples["versions"]["reply"]["raw_version_1"]
        limits = ["position meaning unresolved", "no load, motion or restart trial"]
    return dict(samples=samples, observed_probe_word=observation, limits=limits,
                motion_admitted=False, identity="responder only")


def checked_standstill(console, address, timeout, prior=None, *, stop_on_motion=False):
    samples = []
    binding = records.read_binding(prior, address) if prior else None

    def check(sample):
        nonlocal binding
        if not sample.get("ok"):
            raise probe.BenchError("selected drive state read failed")
        binding = records.read_binding(sample, address, binding)
        motion = sample["state_blocks"][0]
        if stop_on_motion and (motion["running"] or sample["state_blocks"][2]["raw_speed"] != 0):
            stop = console.command("stop", stop_policy="fast", address=address, timeout_s=timeout)
            if not probe.stop_observed(stop):
                raise probe.BenchError("unexpected movement, addressed stop unconfirmed")
            records.read_binding(stop, address, binding)
            checked_standstill(console, address, timeout, prior=stop)
            raise probe.BenchError("unexpected movement, addressed stop confirmed")
        if (not probe.drive_reported_stopped(sample) or motion.get("enabled") is not True
                or motion.get("released") is not False):
            raise probe.BenchError("selected drive did not report enabled, alarm-free standstill")
        parent = samples[-1] if samples else prior
        if parent and sample["operation_id"] <= parent["operation_id"]:
            raise probe.BenchError("standstill read has a stale operation ID")
        samples.append(sample)

    probe.observe_stopped(console, address=address, timeout_s=timeout, attempts=2, stable=True, on_sample=check)
    return samples


def run_standstill(route, step, tape, publish):
    console = probe.Console(tape, clock=tape.clock, sleeper=tape.clock.sleep, on_event=publish)
    timeout, address = step["timeout_s"], route.address
    console.identify(timeout_s=timeout)
    samples = checked_standstill(console, address, timeout, stop_on_motion=True)
    result = {"before_ids": [s["operation_id"] for s in samples], "physical_stop": "unmeasured"}
    if route.owner == "stop":
        terminal = console.command("stop", stop_policy="fast", address=address, timeout_s=timeout)
        if not probe.stop_observed(terminal) or terminal["operation_id"] <= samples[-1]["operation_id"]:
            raise probe.BenchError("addressed stop not confirmed")
        records.read_binding(terminal, address, records.read_binding(samples[-1], address))
        ending = checked_standstill(console, address, timeout, prior=terminal)
        if ending[-1]["state_blocks"][2]["position_words"] != samples[-1]["state_blocks"][2]["position_words"]:
            raise probe.BenchError("position changed across the stationary stop check")
        result.update(stop_id=terminal["operation_id"], after_ids=[s["operation_id"] for s in ending])
    return result


def grade_smoke(path, relay_used):
    summary = read_json(path / "soak.json")
    if (any(type(summary[k]) is not int for k in ("completed", "case_limit"))
            or summary["completed"] != 1 or summary["case_limit"] != 1 or summary["duration_s"] != SMOKE_SECONDS
            or summary["ended"] != "case limit" or summary["scope"] != "segment" or summary["error"] is not None
            or summary["counts"] != {"velocity": 1} or summary["cases"] != ["velocity"] or summary["anomalies"]
            or type(summary["active_s"]) not in (int, float) or not math.isfinite(summary["active_s"])
            or type(summary["counts"]["velocity"]) is not int
            or not soak.VELOCITY_MS / 1000 <= summary["active_s"] <= SMOKE_SECONDS):
        raise probe.BenchError("smoke did not complete its one bounded velocity trial")
    for relay, before in relay_used.items():
        if encoded(summary["relay_ops"].get(relay)) != encoded({"before": before, "run": 0, "total": before}):
            raise probe.BenchError(f"smoke relay count differs for {relay}")
    lines = read_bounded(path / "cases.jsonl", MAX_TAPE_BYTES).splitlines()
    if len(lines) != 1:
        raise probe.BenchError("expected exactly one smoke case record")
    case = decode(lines[0])
    member = hil_soak.velocity_member(case)
    hil_soak.ending_states(case)
    hil_soak.check_layout(case, records.load_baseline())
    if (summary["health_samples"] != 1 or summary["interval_health_s"] != 0
            or not math.isclose(case["seconds"], summary["active_s"], abs_tol=.050001)):
        raise probe.BenchError("smoke observation count or measured time differs")
    health = hil_stress.grade_health(path, 1, hil_soak.HEALTH_EVERY, relays=summary["relay_ops"])
    return {"completed": 1, "active_s": summary["active_s"], "member": member, "health": health,
            "relay_ops": summary["relay_ops"], "workload_credit": False}


def run_recorded_case(route, step, tape, out, index, image, commit):
    path = out / f"{index:03d}" / step["record"]
    args = folder_arguments(route, image["path"], commit, path, step["relay_used"], step["relations"], step["prior_l1"],
                            fixture=step.get("fixture_step", False))
    opened = False

    def board(port):
        if port != records.FIXTURE["board"]["port"]:
            raise ValueError("unexpected fixture alias")

    def opening(*_):
        nonlocal opened
        if opened:
            raise probe.BenchError("second transport owner requested")
        opened = True
        return tape

    @contextmanager
    def session_port(*args):
        connection = opening(*args)
        try:
            yield connection
        finally:
            connection.close()

    # The nested clients use their normal preflight, report and exit graders.
    with ((out / f"{index:03d}.runner.log").open("x", encoding="utf-8") as log, redirect_stdout(log),
          bench_clock.using(tape.clock, tape.sleep)):
        if route.owner == "folder":
            code = scenarios.run_folder(args, check_board=board, port_opener=opening,
                                        clock=tape.clock, sleeper=tape.sleep)
        else:
            run = {"multi": multi.run_folder, "soak": soak.run_folder, "link": link.run_folder,
                   "pair": pairs.run_folder}[route.owner]
            code = run(args, check_board=board, port_opener=session_port,
                       clock=tape.clock, sleeper=tape.sleep)
    checked = records.check_run(path)
    result = {"record": path.relative_to(out).as_posix(), "nested_exit": code,
            "record_check_exit": records.check_exit(checked),
            "integrity": checked["integrity"], "session": checked["session"]}
    if code == 0 and result["record_check_exit"] == 0:
        evidence = read_json(path / "scenario.json")
        if (evidence["image"]["sha256"] != image["sha256"] or evidence["commit"] != commit
                or evidence["run"] != step["record"]
                or any(encoded(evidence[k]) != encoded(value) for k, value in step["procedure_plan"].items()
                       if k != "image")):
            result["identity_problem"] = "Runner record has a different image or source commit."
        if route.case == "H06":
            diff = read_json(path / "baseline_diff.json")
            expected = sum(len(d["fields"]) for d in records.load_baseline()["drives"].values())
            if not expected or diff["compared"] != expected or diff["differs"] or diff["unknown"]:
                result["baseline_problem"] = "Fresh field comparison did not match the baseline."
        if route.wired == "11" and route.case == "L1":
            result["files"] = trial_files(path)
    return result


def run_step(step, tape, out, index, plan, row):
    route = ROUTES[step["id"]]
    if route.owner == "stress":
        path = out / f"{index:03d}" / "stress"
        row["stress"] = path.relative_to(out).as_posix()
        row["trace"] = f"{index:03d}.stress.jsonl"
        args, spec = hil_stress.arguments(route.procedure, path, step["relay_used"])
        path.mkdir(parents=True)
        write_new(path / "manifest.json", step)
        with ((out / row["trace"]).open("xb") as trace,
              (path / "runner.log").open("x", encoding="utf-8") as log, redirect_stdout(log)):
            tape.trace = trace
            code = stress.run_workload(args, console=tape, timer=tape)
        row["result"] = {"nested_exit": code}
        if code or not tape.closed:
            raise probe.BenchError("stress workload or cleanup failed")
        row["result"].update(hil_stress.grade(path, spec, read_json))
    elif route.owner in RECORD_OWNERS:
        row["trace"] = f"{index:03d}.runner.log"
        row["record"] = f"{index:03d}/{step['record']}"
        row["result"] = run_recorded_case(route, step, tape, out, index, plan["image"], plan["source"]["commit"])
        if row["result"]["nested_exit"] or row["result"]["record_check_exit"]:
            raise probe.BenchError("nested runner or record check failed")
        for key in ("identity_problem", "baseline_problem"):
            if key in row["result"]:
                raise probe.BenchError(row["result"][key])
        if step["id"] in hil_soak.SEGMENTS:
            row["result"]["segment"] = hil_soak.grade(out / row["record"], route.case, step["relay_used"], read_json)
        elif step["id"] in hil_soak.CONTROLS:
            row["result"]["control"] = hil_soak.grade(out / row["record"], route.case, step["relay_used"],
                                                       read_json, control=True)
        elif route.owner == "soak":
            row["result"]["smoke"] = grade_smoke(out / row["record"], step["relay_used"])
    else:
        path = out / f"{index:03d}.jsonl"
        row["trace"] = path.name
        with path.open("x", encoding="utf-8", newline="\n") as stream:
            publish = probe.Evidence(stream, clock=tape.clock, max_records=MAX_EXCHANGES, max_bytes=MAX_TAPE_BYTES)
            run = {"probe": run_probe, "reads": run_reads, "setting": run_setting, "target": run_target, "phase": run_phase,
                   "standstill": run_standstill,
                   "stop": run_standstill}[route.owner]
            row["result"] = run(route, step, tape, publish)
            if publish.exhausted:
                raise probe.BenchError("exhausted trace")
    if not tape.complete():
        raise probe.BenchError("unconsumed exchanges")


def synthetic_output(path):
    out = Path(path).resolve()
    if out.is_relative_to((ROOT / "build/bench").resolve()):
        raise ValueError("synthetic results belong outside the physical evidence store")
    return out


def validate_plan(plan, inventory):
    """Rebuild the plan from its original inputs before inspection or execution."""
    if not isinstance(plan, dict) or plan.get("mode") != "synthetic" or plan.get("live_authorized") is not False:
        raise ValueError("only a synthetic rehearsal plan is accepted")
    current, tapes = make_plan(plan["selection"], inventory)
    if encoded(current) != encoded(plan):
        changed = sorted(k for k in current.keys() | plan.keys() if encoded(current.get(k)) != encoded(plan.get(k)))
        raise ValueError("plan fields or frozen inputs changed in " + ", ".join(changed))
    return tapes


def describe(plan, inventory):
    validate_plan(plan, inventory)
    print(f"{plan['profile']}  {plan['fixture']}  {plan['framework']}  synthetic only")
    print("Image", plan["image"]["sha256"], "Plan", plan["plan_sha256"])
    for step in plan["steps"]:
        print("\n", step["step_id"], sep="")
        print("Owner", step["owner"], "Member", step["address"], "Evidence", step["level"])
        print("Required free bytes", step["evidence_headroom_bytes"])
        print("Setup", " -> ".join(step["setup"]))
        print("Procedure", step["procedure"], "Repetitions", step["repetitions"])
        if "procedure_plan" in step:
            print(json.dumps(step["procedure_plan"], indent=2, sort_keys=True))
        if step.get("relations"):
            print("Required evidence", json.dumps(step["relations"], indent=2, sort_keys=True))
        print("Cleanup", " -> ".join(step["cleanup"]))
    print("\nOmitted cases")
    for row in plan["omitted"]:
        print(row["id"], row["reason"])


def execute(plan, out, inventory):
    """Never open a port. A failed step halts the campaign and leaves its evidence."""
    tapes = validate_plan(plan, inventory)
    out = synthetic_output(out)
    return run_campaign(plan, out, tapes)


def run_campaign(plan, out, tapes):
    """Run validated steps in order, preserving the first failure and every unreached step."""
    if not plan["steps"] or len(tapes) != len(plan["steps"]):
        raise ValueError("one transport required for every planned step")
    prefix = "fixture" if plan["mode"] == "fixture" else "rehearsal"
    marker = out / f"{prefix}-open.json"
    closed = out / f"{prefix}-closed.json"
    try:
        out.mkdir(parents=True, exist_ok=False)
        write_new(marker, plan)
    except FileExistsError:
        raise  # Never reuse a previous run directory.
    except OSError as error:
        print(f"Campaign reservation failed: {error}", file=sys.stderr)
        return 2
    rows = [dict(id=step["id"], step_id=step["step_id"], case=step["case"], address=step["address"],
                 verdict="NOT RUN", reason="previous step failed") for step in plan["steps"]]
    status = 0
    segments, workloads = [], {}
    try:
        for index, (step, tape, row) in enumerate(zip(plan["steps"], tapes, rows), 1):
            progress = out / f"{index:03d}.started.json"
            row["verdict"] = "FAIL"
            if prefix == "fixture" and hasattr(tape, "relay_attempts"):
                row["relay_attempts"] = tape.relay_attempts
            try:
                row.pop("reason")
                write_new(progress, {"step_id": step["step_id"], "plan_sha256": plan["plan_sha256"]})
                if shutil.disk_usage(out).free < step["evidence_headroom_bytes"]:
                    raise probe.BenchError("insufficient evidence space before step")
                run_step(step, tape, out, index, plan, row)
                if step["owner"] == "reads" and (
                        row["result"]["observed_probe_word"] != rows[0]["result"]["readings"][0]["raw"]):
                    raise probe.BenchError("read does not match first-contact responder")
                if step["id"] in hil_soak.SEGMENTS:
                    segments.append(row["result"]["segment"])
                    if step["id"] == hil_soak.SEGMENTS[-1]:
                        workloads["K1"] = hil_soak.aggregate(segments)
                elif step["owner"] == "stress":
                    workloads[step["case"]] = row["result"]
                tape.close()
                row["transport_closed"] = tape.closed
                write_new(out / f"{index:03d}.result.json", dict(row, verdict="PASS"))
                row["verdict"] = "PASS"
            except (Exception, KeyboardInterrupt, SystemExit) as error:
                status = 2
                row["reason"] = str(error) or type(error).__name__
            finally:
                tape.close()
                row["transport_closed"] = tape.closed
            if status:
                try:
                    write_new(out / f"{index:03d}.result.json", row)
                except OSError:
                    pass  # The open marker and trace remain if the disk is full.
                break
    finally:
        report = dict(schema=2, run=out.name, fixture=plan["fixture"], framework=plan["framework"],
                      profile=plan["profile"], mode=plan["mode"], plan_sha256=plan["plan_sha256"],
                      source=plan["source"], image=plan["image"], physical_credit=False,
                      ok=status == 0 and len(rows) == len(plan["steps"]) and all(r["verdict"] == "PASS" for r in rows),
                      first_failed_step=next((r["step_id"] for r in rows if r["verdict"] == "FAIL"), None),
                      selected=plan["selection"]["cases"], steps=rows, omitted=plan["omitted"], workloads=workloads)
        try:
            if status == 0 and report["ok"]:
                # Persist the report before closing. An interrupted publish leaves the open marker.
                pending = out / "campaign.pending.json"
                write_new(pending, report)
                try:
                    marker.rename(closed)
                except OSError as error:
                    report.update(ok=False, close_error=str(error))
                    status = 2
                    write_new(out / "campaign.json", report)
                else:
                    try:
                        pending.rename(out / "campaign.json")
                    except OSError:
                        closed.rename(marker)
                        raise
            else:
                write_new(out / "campaign.json", report)
        except OSError as error:
            print(f"Campaign report write failed: {error}", file=sys.stderr)
            status = 2
    return status
