"""Fingerprint and execute bounded HIL rehearsals on scripted byte transports."""

from contextlib import redirect_stdout
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re
import subprocess

import bench_probe as probe
import bench_records as records

ROOT = Path(__file__).resolve().parents[1]
FRAMEWORKS = ("arduino", "idf")
FIXTURES = {"sim-ess": "ESS", "sim-lc57bk": "LC57BK", "sim-tl57": "TL57"}
MAX_TAPE_BYTES = 64 * 1024 * 1024
MAX_CASES = 256


@dataclass(frozen=True)
class Route:
    profile: str
    case: str
    owner: str
    address: int
    procedure: str
    level: str = "read back"


ROUTES = {
    **{f"ESS/B01/{a}": Route("ESS", "B01", "probe", a, "probe-model") for a in (1, 2, 4)},
    "LC57BK/12A/Q1": Route("LC57BK", "Q1", "probe", 2, "probe-subdivision"),
    "TL57/12/3": Route("TL57", "3", "probe", 2, "probe-version"),
}
PROBE = {"ESS": ("probe", "ess_rs", "raw_model"), "LC57BK": (
    "lc57-probe", probe.lc57.PROFILE, "raw_subdivision"), "TL57": (
    "tl57-probe", probe.tl57.PROFILE, "raw_version")}


def read_json(path, limit=MAX_TAPE_BYTES):
    with Path(path).open("rb") as stream:
        raw = stream.read(limit + 1)
    if len(raw) > limit:
        raise ValueError(f"{Path(path).name}: input exceeds size bound")
    return json.loads(raw, object_pairs_hook=probe.unique_object, parse_constant=probe.invalid_constant)


def encoded(value):
    return (json.dumps(value, sort_keys=True, indent=2, allow_nan=False) + "\n").encode("utf-8")


def write_new(path, value):
    with path.open("xb") as stream:
        stream.write(encoded(value))


def artifact(path):
    path = Path(path).resolve(strict=True)
    return {"path": str(path), "sha256": records.sha256_file(path), "bytes": path.stat().st_size}


def source_inputs():
    """Include checked-out bytes, including unstaged runner repairs."""
    patterns = ("scripts", "include", "src", "examples", "cmake", "CMakeLists.txt", "platformio.ini",
                "library.json", "docs/prompts/ess_driver", "docs/reference/ess_rs_operations.json",
                "docs/prompts/lichuan_lc57bk_rs485", "docs/prompts/lichuan_tl57_rs485",
                "docs/archive/prompts/ess_driver", "docs/reports/2026-12-20_ess_01",
                "docs/reports/2026-12-28_ess_19.md", "docs/reports/wired_bench_baseline.json")
    names = subprocess.check_output(["git", "ls-files", "--cached", "--others", "--exclude-standard",
                                     "-z", "--", *patterns], cwd=ROOT).decode().split("\0")
    names = sorted(set(names) - {""})
    digest = hashlib.sha256()
    for name in names:
        digest.update(name.encode("utf-8") + b"\0")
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

    def __init__(self, path, *, route, framework, fixture, image):
        value = read_json(path)
        if (not isinstance(value, dict) or set(value) != {"fixture", "framework", "image", "case", "exchanges"}
                or value["fixture"] != fixture or value["framework"] != framework
                or value["image"] != image or value["case"] != route):
            raise ValueError(f"{route}: replay identity differs from plan")
        rows = value["exchanges"]
        if not isinstance(rows, list) or not rows or len(rows) > 200000:
            raise ValueError(f"{route}: replay needs a bounded nonempty set of exchanges")
        for row in rows:
            if (not isinstance(row, dict) or set(row) != {"tx", "rx"}
                    or not isinstance(row["tx"], str) or not re.fullmatch(r"@[0-9]+ [^\r\n]+", row["tx"])
                    or not isinstance(row["rx"], list) or any(
                        not isinstance(line, str) or "\n" in line or "\r" in line for line in row["rx"])):
                raise ValueError(f"{route}: invalid replay exchange")
        self.rows, self.index, self.buffer = rows, 0, bytearray()
        self.clock = Clock()
        self.closed = False

    def write(self, data):
        if self.closed or self.index >= len(self.rows):
            raise probe.BenchError("unexpected command outside the rehearsal tape")
        row = self.rows[self.index]
        if data != (row["tx"] + "\n").encode("utf-8"):
            raise probe.BenchError(f"rehearsal command differs at exchange {self.index + 1}")
        self.index += 1
        self.buffer.extend("".join(line + "\n" for line in row["rx"]).encode("utf-8"))
        return len(data)

    def read(self, size):
        data = bytes(self.buffer[:size])
        del self.buffer[:size]
        if not data:
            self.clock.sleep(.001)
        return data

    def close(self):
        self.closed = True

    def complete(self):
        return self.index == len(self.rows) and not self.buffer


def prepare(selection, inventory):
    if not isinstance(selection, dict) or set(selection) != {"fixture", "framework", "image", "cases", "tapes"}:
        raise ValueError("selection needs fixture, framework, image, cases and tapes")
    fixture, framework = selection["fixture"], selection["framework"]
    if fixture not in FIXTURES or framework not in FRAMEWORKS:
        raise ValueError("unknown synthetic fixture or framework")
    if any(n in inventory["pending_software"] for n in (7, 19)):
        raise ValueError("reviewed stages 07 and 19 must precede rehearsal")
    profile = FIXTURES[fixture]
    ids, paths = selection["cases"], selection["tapes"]
    if (not isinstance(ids, list) or not 1 <= len(ids) <= MAX_CASES or
            not all(isinstance(k, str) for k in ids) or len(set(ids)) != len(ids)
            or not isinstance(paths, dict) or set(paths) != set(ids)):
        raise ValueError("select distinct cases and one tape for each case")
    image = artifact(selection["image"])
    if not image["bytes"]:
        raise ValueError("empty image artifact")
    steps = []
    for key in ids:
        route = ROUTES.get(key)
        if route is None or route.profile != profile:
            raise ValueError(f"{key}: missing route or wrong fixture profile")
        tape = artifact(paths[key])
        Tape(tape["path"], route=key, framework=framework, fixture=fixture, image=image["sha256"])
        steps.append(dict(id=key, case=route.case, profile=profile, framework=framework, address=route.address,
                          owner=route.owner, procedure=route.procedure, level=route.level,
                          setup=["identify console"], cleanup=["release retained result", "close synthetic transport"],
                          timeout_s=3, tape=tape))
    normalized = dict(fixture=fixture, framework=framework, image=image["path"], cases=ids,
                      tapes={s["id"]: s["tape"]["path"] for s in steps})
    plan = dict(schema=1, mode="synthetic", fixture=fixture, profile=profile, framework=framework,
                image=image, steps=steps, source=source_inputs(), selection=normalized, live_authorized=False)
    return {**plan, "plan_sha256": hashlib.sha256(encoded(plan)).hexdigest()}


def run_probe(route, step, tape, publish):
    console = probe.Console(tape, clock=tape.clock, sleeper=tape.clock.sleep, on_event=publish)
    console.identify(timeout_s=step["timeout_s"])
    command, profile, field = PROBE[route.profile]
    reply = console.command(command, address=route.address, timeout_s=step["timeout_s"])
    if (reply.get("profile") != profile or reply.get("address") != route.address
            or reply.get("ok") is not True or type(reply.get(field)) is not int):
        raise probe.BenchError("probe did not return qualified profile and member evidence")
    if route.profile == "ESS":
        drive = records.load_baseline()["drives"][str(route.address)]
        if reply[field] != drive["live"]["identity"]["raw"]["raw_model"]:
            raise probe.BenchError("probe model differs from baseline")
    return {"observation": field, "raw": reply[field], "operation_id": reply["operation_id"]}


def execute(plan, out, inventory):
    """Never open a port. A failed step halts the campaign and leaves its evidence."""
    if not isinstance(plan, dict) or plan.get("mode") != "synthetic" or plan.get("live_authorized") is not False:
        raise ValueError("only a synthetic rehearsal plan is accepted")
    current = prepare(plan["selection"], inventory)
    if encoded(current) != encoded(plan):
        raise ValueError("plan fields or frozen inputs changed")
    out = Path(out).resolve()
    if out.is_relative_to((ROOT / "build/bench").resolve()):
        raise ValueError("synthetic results belong outside the physical evidence store")
    out.mkdir(parents=True, exist_ok=False)
    marker = out / "rehearsal-open.json"
    write_new(marker, plan)
    rows = []
    status = 0
    try:
        for index, step in enumerate(plan["steps"], 1):
            row = dict(id=step["id"], case=step["case"], address=step["address"], verdict="NOT RUN")
            rows.append(row)
            if status:
                row["reason"] = "previous step failed"
                continue
            path = out / f"{index:03d}.jsonl"
            row["trace"] = path.name
            row["verdict"] = "FAIL"
            tape = Tape(step["tape"]["path"], route=step["id"], framework=plan["framework"],
                        fixture=plan["fixture"], image=plan["image"]["sha256"])
            try:
                with path.open("x", encoding="utf-8", newline="\n") as stream:
                    publish = probe.Evidence(stream, clock=tape.clock, max_records=200000, max_bytes=MAX_TAPE_BYTES)
                    row["result"] = run_probe(ROUTES[step["id"]], step, tape, publish)
                    if not tape.complete() or publish.exhausted:
                        raise probe.BenchError("unconsumed exchanges or exhausted trace")
                row["verdict"] = "PASS"
            except (OSError, ValueError, probe.BenchError, KeyboardInterrupt) as error:
                status = 2
                row["reason"] = str(error) or type(error).__name__
            finally:
                tape.close()
                row["transport_closed"] = tape.closed
    finally:
        report = dict(schema=1, run=out.name, fixture=plan["fixture"], framework=plan["framework"],
                      profile=plan["profile"], mode="synthetic", plan_sha256=plan["plan_sha256"],
                      source=plan["source"], image=plan["image"], physical_credit=False,
                      ok=status == 0 and len(rows) == len(plan["steps"]) and all(r["verdict"] == "PASS" for r in rows),
                      steps=rows)
        write_new(out / "campaign.json", report)
        if report["ok"]:
            marker.rename(out / "rehearsal-closed.json")
    return status
