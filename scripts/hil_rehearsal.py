"""Fingerprint and execute bounded HIL rehearsals on scripted byte transports."""

from contextlib import contextmanager, redirect_stdout
from dataclasses import dataclass
import hashlib
import json
import math
from pathlib import Path
import re
import subprocess
import sys

import bench_probe as probe
import bench_records as records
import bench_multi as multi
import bench_scenarios as scenarios
import bench_soak_wired as soak
import bench_stress as stress

ROOT = Path(__file__).resolve().parents[1]
FRAMEWORKS = ("arduino", "idf")
FIXTURES = {"sim-ess": "ESS", "sim-lc57bk": "LC57BK", "sim-tl57": "TL57"}
MAX_TAPE_BYTES = 64 * 1024 * 1024
MAX_CASES = 256
MAX_EXCHANGES = 200000
CROSSWALK = "docs/reports/2026-12-28_ess_19.md"
B01_COUNT = 10
SMOKE_SECONDS = 30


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
    **{f"ESS/standstill/{a}": Route("ESS", "standstill", "standstill", a, "two-checked-state-reads",
                                   "drive-reported") for a in (1, 2, 4)},
    **{f"ESS/stop-check/{a}": Route("ESS", "stop-check", "stop", a, "addressed-fast-stop-and-state",
                                   "drive-reported") for a in (1, 2, 4)},
    "ESS/wb04/H06": Route("ESS", "H06", "folder", 1, "baseline-compare"),
    "ESS/wb13+21/P2r": Route("ESS", "P2r", "folder", 1, "pt-segments", "sent"),
    "ESS/wb17/S0": Route("ESS", "S0", "folder", 1, "comm-persistence"),
    **{f"ESS/wb19/{case}": Route("ESS", case, "multi", 1, case, "drive-reported")
       for case in ("D1", "D2", "D3")},
    "ESS/workload/smoke": Route("ESS", "smoke", "soak", 1, "velocity", "drive-reported"),
    "LC57BK/12A/Q1": Route("LC57BK", "Q1", "probe", 2, "probe-subdivision"),
    "TL57/12/3": Route("TL57", "3", "probe", 2, "probe-version"),
}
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
    patterns = ("scripts", "include", "src", "examples", "cmake", "CMakeLists.txt", "platformio.ini",
                "library.json", "docs/prompts/ess_driver", "docs/reference/ess_rs_operations.json",
                "docs/prompts/lichuan_lc57bk_rs485", "docs/prompts/lichuan_tl57_rs485",
                "docs/archive/prompts/ess_driver", "docs/reports/2026-12-20_ess_01",
                CROSSWALK, "docs/reports/wired_bench_baseline.json", "docs/bench_io.md",
                "docs/bench_scenarios.md", "docs/hardware_bench.md", "docs/ess_api_cli_coverage.md",
                "docs/reports/2026-12-26_ess_06.md", "docs/reports/2026-12-27_offline_followup.md",
                "docs/reports/2026-12-28_ess_11.md")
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

    def __init__(self, raw, *, route, framework, fixture, image):
        value = decode(raw)
        if (not isinstance(value, dict) or set(value) != {"fixture", "framework", "image", "case", "exchanges"}
                or value["fixture"] != fixture or value["framework"] != framework
                or value["image"] != image or value["case"] != route):
            raise ValueError(f"{route}: replay identity differs from plan")
        rows = value["exchanges"]
        if not isinstance(rows, list) or not rows or len(rows) > MAX_EXCHANGES:
            raise ValueError(f"{route}: replay needs a bounded nonempty set of exchanges")
        for row in rows:
            if (not isinstance(row, dict) or set(row) != {"tx", "rx"}
                    or not isinstance(row["tx"], str) or not re.fullmatch(r"@[0-9]{1,10} [^\r\n]{1,1024}", row["tx"])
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


RECORD_OWNERS = ("folder", "multi", "soak")


def folder_arguments(route, image_path, commit, path, relay_used=None):
    common = ["--firmware", image_path, "--commit", commit, "--run-dir", str(path),
              "--image-level", "21", "--timeout", "3"]
    if route.owner == "multi":
        return multi.arguments(common + ["--group", route.case])
    if route.owner == "soak":
        relay_arg = ",".join(f"{r}={relay_used[r]}" for r in stress.RELAYS)
        return soak.arguments(common + ["--case-id", "smoke", "--cases", "1", "--only", route.procedure,
                                        "--duration", str(SMOKE_SECONDS), "--relay-used", relay_arg])
    selector = ["--case" if route.case == "H06" else "--cases", route.case]
    return scenarios.arguments(common + ["--scenario", route.procedure, *selector])


def nested_plan(route, image, commit, relay_used):
    wired = {"H06": "04", "P2r": "13", "S0": "17", "D1": "19", "D2": "19", "D3": "19", "smoke": "20"}[route.case]
    path = f"2000-01-01_wb{wired}_rehearsal"
    args = folder_arguments(route, image["path"], commit, path, relay_used)
    baseline = records.load_baseline()
    if route.owner == "multi":
        plan = multi.scenario_record(args, image, commit, baseline)
    elif route.owner == "soak":
        plan = soak.scenario_record(args, image, baseline)
        problems = stress.plan_check(soak.plan_steps(args.only), relay_used)
        if problems:
            raise ValueError("; ".join(problems))
    else:
        plan = scenarios.folder_plan(args, baseline)
    restore = plan["restoration_plan"]
    if "position_hold" in plan["bounds"] or restore["admissible"] is not True or restore["refused"]:
        raise ValueError(f"{route.case}: nested plan has an unresolved prerequisite or inverse")
    # Normalize integer keys the same way as the record writer.
    procedure = json.loads(json.dumps(plan, allow_nan=False))
    return {"record": path, "procedure_plan": procedure, "relay_used": relay_used}


def make_plan(selection, inventory):
    if not isinstance(selection, dict) or set(selection) - {"relay_used"} != {
            "fixture", "framework", "image", "cases", "tapes"}:
        raise ValueError("selection needs fixture, framework, image, cases and tapes")
    fixture, framework = selection["fixture"], selection["framework"]
    if not isinstance(fixture, str) or fixture not in FIXTURES or framework not in FRAMEWORKS:
        raise ValueError("unknown synthetic fixture or framework")
    if any(n in inventory["pending_software"] for n in (7, 19)):
        raise ValueError("reviewed stages 07 and 19 must precede rehearsal")
    profile = FIXTURES[fixture]
    ids, paths = selection["cases"], selection["tapes"]
    if (not isinstance(ids, list) or not 1 <= len(ids) <= MAX_CASES or
            not all(isinstance(k, str) for k in ids) or len(set(ids)) != len(ids)
            or not isinstance(paths, dict) or set(paths) != set(ids)):
        raise ValueError("select distinct cases and one tape for each case")
    for key in ids:
        info = inventory["cases"].get(key)
        if info is None or info["profile"] != profile:
            raise ValueError(f"{key}: unknown case or wrong fixture profile")
        if key not in ROUTES:
            raise ValueError(f"{key}: {info['reason']}")
    required = list(REQUIRED[profile])
    if profile == "ESS" and any(ROUTES[key].owner in RECORD_OWNERS for key in ids):
        required.extend(f"ESS/standstill/{a}" for a in (1, 2, 4))
    with_smoke = any(ROUTES[key].owner == "soak" for key in ids)
    relay_used = selection.get("relay_used")
    if with_smoke:
        required.extend(f"ESS/stop-check/{a}" for a in (1, 2, 4))
        if (not isinstance(relay_used, dict) or set(relay_used) != set(stress.RELAYS)
                or any(type(n) is not int or not 0 <= n < stress.RELAY_BUDGET for n in relay_used.values())):
            raise ValueError("smoke requires stated relay totals with remaining budget")
    elif "relay_used" in selection:
        raise ValueError("relay totals require a smoke selection")
    if ids[:len(required)] != required:
        raise ValueError("required initial steps in order: " + ", ".join(required))
    if not isinstance(selection["image"], str) or any(not isinstance(path, str) for path in paths.values()):
        raise ValueError("image and tape paths must be strings")
    image = artifact(selection["image"])
    if not image["bytes"]:
        raise ValueError("empty image artifact")
    source = source_inputs()
    steps, tapes = [], []
    remaining = MAX_TAPE_BYTES
    for index, key in enumerate(ids, 1):
        route = ROUTES[key]
        path = Path(paths[key]).resolve(strict=True)
        raw = read_bounded(path, remaining)
        remaining -= len(raw)
        tape = {"path": str(path), "sha256": hashlib.sha256(raw).hexdigest(), "bytes": len(raw)}
        tapes.append(Tape(raw, route=key, framework=framework, fixture=fixture, image=image["sha256"]))
        extra = (nested_plan(route, image, source["commit"], relay_used if route.owner == "soak" else None)
                 if route.owner in RECORD_OWNERS else {})
        steps.append(dict(id=key, case=route.case, profile=profile, framework=framework, address=route.address,
                          step_id=f"{profile}/{framework}/{image['sha256']}/{index:03d}/{key}",
                          owner=route.owner, procedure=route.procedure, level=route.level, **extra,
                          setup=(["identify console", "two stable reads on this member"]
                                 if route.owner == "stop" else ["identify console"]),
                          cleanup=["release retained result", "close synthetic transport"],
                          repetitions=B01_COUNT if route.case == "B01" else 1, timeout_s=3, tape=tape))
    normalized = dict(fixture=fixture, framework=framework, image=image["path"], cases=ids,
                      tapes={s["id"]: s["tape"]["path"] for s in steps})
    if with_smoke:
        normalized["relay_used"] = relay_used
    plan = dict(schema=2, mode="synthetic", fixture=fixture, profile=profile, framework=framework,
                image=image, steps=steps, source=source, selection=normalized, live_authorized=False,
                omitted=[dict(info, id=key, reason=info["reason"] or "Not selected for this run.")
                         for key, info in inventory["cases"].items()
                         if info["profile"] == profile and key not in ids])
    return {**plan, "plan_sha256": hashlib.sha256(encoded(plan)).hexdigest()}, tapes


def prepare(selection, inventory):
    return make_plan(selection, inventory)[0]


def run_probe(route, step, tape, publish):
    console = probe.Console(tape, clock=tape.clock, sleeper=tape.clock.sleep, on_event=publish)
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
        readings.append({"raw": reply[field], "operation_id": reply["operation_id"]})
    return {"observation": field, "readings": readings, "identity": "responder only"}


def checked_standstill(console, address, timeout, prior=None):
    samples = []
    binding = records.read_binding(prior, address) if prior else None

    def check(sample):
        nonlocal binding
        if not sample.get("ok"):
            raise probe.BenchError("selected drive state read failed")
        binding = records.read_binding(sample, address, binding)
        motion = sample["state_blocks"][0]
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
    samples = checked_standstill(console, address, timeout)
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
    if (summary["completed"] != 1 or summary["case_limit"] != 1 or summary["duration_s"] != SMOKE_SECONDS
            or summary["ended"] != "case limit" or summary["scope"] != "segment" or summary["error"] is not None
            or summary["counts"] != {"velocity": 1} or summary["cases"] != ["velocity"] or summary["anomalies"]
            or type(summary["active_s"]) not in (int, float) or not math.isfinite(summary["active_s"])
            or summary["active_s"] < soak.VELOCITY_MS / 1000):
        raise probe.BenchError("smoke did not complete its one bounded velocity trial")
    for relay, before in relay_used.items():
        if summary["relay_ops"].get(relay) != {"before": before, "run": 0, "total": before}:
            raise probe.BenchError(f"smoke relay count differs for {relay}")
    lines = read_bounded(path / "cases.jsonl", MAX_TAPE_BYTES).splitlines()
    if len(lines) != 1:
        raise probe.BenchError("expected exactly one smoke case record")
    case = decode(lines[0])
    if (case["credited"] is not True or case["error"] is not None or case["problems"]
            or case["case"] != "velocity" or case["velocity_case"]["address"] not in soak.VELOCITY_DRIVES):
        raise probe.BenchError("smoke lacks member or observed case evidence")
    return {"completed": 1, "active_s": summary["active_s"], "member": case["velocity_case"]["address"],
            "relay_ops": summary["relay_ops"], "workload_credit": False}


def run_recorded_case(route, step, tape, out, index, image, commit):
    path = out / f"{index:03d}" / step["record"]
    args = folder_arguments(route, image["path"], commit, path, step["relay_used"])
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
    with (out / f"{index:03d}.runner.log").open("x", encoding="utf-8") as log, redirect_stdout(log):
        if route.owner == "folder":
            code = scenarios.run_folder(args, check_board=board, port_opener=opening,
                                        clock=tape.clock, sleeper=tape.clock.sleep)
        else:
            run = {"multi": multi.run_folder, "soak": soak.run_folder}[route.owner]
            code = run(args, check_board=board, port_opener=session_port,
                       clock=tape.clock, sleeper=tape.clock.sleep)
    checked = records.check_run(path)
    result = {"record": path.relative_to(out).as_posix(), "nested_exit": code,
            "record_check_exit": records.check_exit(checked),
            "integrity": checked["integrity"], "session": checked["session"]}
    if code == 0 and result["record_check_exit"] == 0:
        evidence = read_json(path / "scenario.json")
        if evidence["image"]["sha256"] != image["sha256"] or evidence["commit"] != commit:
            result["identity_problem"] = "Runner record has a different image or source commit."
        if route.case == "H06":
            diff = read_json(path / "baseline_diff.json")
            if not diff["compared"] or diff["differs"] or diff["unknown"]:
                result["baseline_problem"] = "Fresh field comparison did not match the baseline."
    return result


def run_step(step, tape, out, index, plan, row):
    route = ROUTES[step["id"]]
    if route.owner in RECORD_OWNERS:
        row["trace"] = f"{index:03d}.runner.log"
        row["record"] = f"{index:03d}/{step['record']}"
        row["result"] = run_recorded_case(route, step, tape, out, index, plan["image"], plan["source"]["commit"])
        if row["result"]["nested_exit"] or row["result"]["record_check_exit"]:
            raise probe.BenchError("nested runner or record check failed")
        for key in ("identity_problem", "baseline_problem"):
            if key in row["result"]:
                raise probe.BenchError(row["result"][key])
        if route.owner == "soak":
            row["result"]["smoke"] = grade_smoke(out / row["record"], step["relay_used"])
    else:
        path = out / f"{index:03d}.jsonl"
        row["trace"] = path.name
        with path.open("x", encoding="utf-8", newline="\n") as stream:
            publish = probe.Evidence(stream, clock=tape.clock, max_records=MAX_EXCHANGES, max_bytes=MAX_TAPE_BYTES)
            run = run_probe if route.owner == "probe" else run_standstill
            row["result"] = run(route, step, tape, publish)
            if publish.exhausted:
                raise probe.BenchError("exhausted trace")
    if not tape.complete():
        raise probe.BenchError("unconsumed exchanges")


def execute(plan, out, inventory):
    """Never open a port. A failed step halts the campaign and leaves its evidence."""
    if not isinstance(plan, dict) or plan.get("mode") != "synthetic" or plan.get("live_authorized") is not False:
        raise ValueError("only a synthetic rehearsal plan is accepted")
    current, tapes = make_plan(plan["selection"], inventory)
    if encoded(current) != encoded(plan):
        raise ValueError("plan fields or frozen inputs changed")
    out = Path(out).resolve()
    if out.is_relative_to((ROOT / "build/bench").resolve()):
        raise ValueError("synthetic results belong outside the physical evidence store")
    out.mkdir(parents=True, exist_ok=False)
    marker = out / "rehearsal-open.json"
    write_new(marker, plan)
    rows = [dict(id=step["id"], step_id=step["step_id"], case=step["case"], address=step["address"],
                 verdict="NOT RUN", reason="previous step failed") for step in plan["steps"]]
    status = 0
    try:
        for index, (step, tape, row) in enumerate(zip(plan["steps"], tapes, rows), 1):
            progress = out / f"{index:03d}.started.json"
            row["verdict"] = "FAIL"
            try:
                row.pop("reason")
                write_new(progress, {"step_id": step["step_id"], "plan_sha256": plan["plan_sha256"]})
                run_step(step, tape, out, index, plan, row)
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
                      profile=plan["profile"], mode="synthetic", plan_sha256=plan["plan_sha256"],
                      source=plan["source"], image=plan["image"], physical_credit=False,
                      ok=status == 0 and len(rows) == len(plan["steps"]) and all(r["verdict"] == "PASS" for r in rows),
                      first_failed_step=next((r["step_id"] for r in rows if r["verdict"] == "FAIL"), None),
                      steps=rows, omitted=plan["omitted"])
        try:
            write_new(out / "campaign.json", report)
        except OSError as error:
            print(f"Campaign report write failed: {error}", file=sys.stderr)
            status = 2
        if status == 0 and report["ok"]:
            try:
                marker.rename(out / "rehearsal-closed.json")
            except OSError as error:
                print(f"Campaign close marker failed: {error}", file=sys.stderr)
                status = 2
    return status
