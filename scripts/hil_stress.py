"""Replay the stress client's checked Console interface without opening serial."""
from collections import Counter, deque
import gzip
import io
import json
import math
from pathlib import Path

import bench_probe as probe
import bench_stress as stress

MIXES = {"standard": (5001, 5), "extended": (5002, 12)}
MAX_LINE = 128 * 1024
MAX_BYTES = 256 * 1024 * 1024


def arguments(mix, root, relays):
    seed, count = MIXES[mix]
    args = stress.arguments(["--out", str(root), "--duration", "3600", "--seed", str(seed),
                             "--mix", mix, "--addresses", "1,2,4", "--wiring", "declared", "--cross-reads",
                             "--skip", "home", "--relay-used", ",".join(f"{r}={relays[r]}" for r in stress.RELAYS)])
    plan = stress.workload_plan(args, args.addresses)
    if plan["problems"] or len(plan["cases"]) != count:
        raise ValueError("K2 mix or relay admission failed")
    return args, dict(plan=plan, duration_s=args.duration, seed=seed, addresses=args.addresses,
                      wiring=args.wiring, cross_reads=True, relay_used=relays, reset="simulated interlock only")


def encode(value):
    return json.dumps(value, separators=(",", ":"), sort_keys=True, allow_nan=False).encode() + b"\n"


def line(stream):
    data = stream.readline(MAX_LINE + 1)
    if not data.endswith(b"\n") or len(data) > MAX_LINE or stream.tell() > MAX_BYTES:
        raise ValueError("truncated or oversized stress tape")
    return json.loads(data, object_pairs_hook=probe.unique_object, parse_constant=probe.invalid_constant)


class Console:
    """One deterministic stream of typed requests. A reset consumes only a simulated event."""
    def __init__(self, raw, *, route, framework, fixture, image):
        self.stream = gzip.GzipFile(fileobj=io.BytesIO(raw))
        if line(self.stream) != dict(case=route, framework=framework, fixture=fixture, image=image):
            raise ValueError("stress replay identity differs from plan")
        self.elapsed = 0.0
        self.closed = False
        self.next_id = 1
        self.pauses = []
        self.ring = deque(maxlen=256)
        self.index = 0
        self.retained = []
        self.trace = None

    def time(self):
        return self.elapsed

    monotonic = time

    def exchange(self, verb, *params):
        self.index += 1
        if self.closed or self.index > 200000:
            raise probe.BenchError("outside stress session")
        row = line(self.stream)
        if (encode(row["request"]) != encode([verb, *params]) or type(row["next_id"]) is not int
                or row["next_id"] < self.next_id):
            raise probe.BenchError(f"stress command differs at {self.index}")
        if self.trace is not None:
            self.trace.write(encode(row))
        self.next_id = row["next_id"]
        return row["reply"]

    def send(self, command, wait=None):
        return self.exchange("send", command, wait)

    def simple(self, command, wait):
        return self.exchange("simple", command, wait)

    def terminal(self, reply, wait):
        return self.exchange("terminal", reply, wait)

    def release_all(self):
        self.exchange("release_all")

    def reset_mcu(self):
        self.exchange("reset_mcu")

    def pump(self, seconds=0):
        self.exchange("pump", seconds)
        self.elapsed += seconds

    def close(self):
        self.closed = True

    def complete(self):
        return self.closed and self.stream.read(1) == b""


def grade(root, spec, load):
    """Independently reconcile actual case rows, cleanup and elapsed active time."""
    data = load(root / "summary.json")
    active = data["active_s"]
    if (type(data["final"]) is not int or data["final"] or data["ended"] != "duration"
            or data["duration_met"] is not True or data["duration_s"] != spec["duration_s"]
            or data["case_limit"] is not None or data["seed"] != spec["seed"]
            or type(active) not in (int, float) or not math.isfinite(active) or active < 3600
            or data["plan"] != spec["plan"] or data["addresses"] != spec["addresses"]
            or data["anomalies"] or data["usb_stalls"] or data["cleanup_errors"] or data["subdivision"]
            or data["counts"].get("cross_read", 0) <= 0 or data["usb"] != "off"
            or any(data[k] is not False for k in ("profile_due", "restore_pending", "home_due", "release_due"))
            or any(data[k] is not None for k in ("pending_stop", "pending_write", "home_pending"))):
        raise probe.BenchError("incomplete or contaminated K2 session")
    expected = {r: dict(before=n, run=0, total=n) for r, n in spec["relay_used"].items()}
    if encode(data["relay_ops"]) != encode(expected):
        raise probe.BenchError("K2 relay accounting changed")
    by_case, by_member = Counter(), Counter()
    with (root / "cases.jsonl").open("rb") as rows:
        for i, raw in enumerate(rows, 1):
            if i > 10000 or len(raw) > MAX_LINE:
                raise probe.BenchError("stress record bound")
            row = json.loads(raw, object_pairs_hook=probe.unique_object, parse_constant=probe.invalid_constant)
            member, name = row["address"], row["case"]
            if (row["number"] != i or type(member) is not int or member not in spec["addresses"]
                    or name not in spec["plan"]["cases"] or row["home"] or row["subdivision"]
                    or row["stop"] and row["stop"]["confirmed"] is not True):
                raise probe.BenchError("wrong K2 case, address or stop")
            profile = row["profile"]
            if name not in ("position_clear", "release_enable") and (
                    not profile or profile["verified"] is not True or profile["pin"][0] != member
                    or profile["readback"] != profile["pin"][2]):
                raise probe.BenchError("K2 profile not verified on original member")
            if name in stress.RESET_CASES:
                pins = row["reset_profiles"]
                if (set(pins) != {"1", "2", "4"} or any(
                        pin["required"] is not False or str(pin["pin"][0]) != address
                        for address, pin in pins.items())):
                    raise probe.BenchError("missing reset interlock or post-reset pin")
            by_case[name] += 1
            by_member[str(member)] += 1
    if (set(by_case) != set(spec["plan"]["cases"]) or sum(by_case.values()) != data["completed"]
            or set(by_member) != {"1", "2", "4"} or by_member != data["per_drive"]
            or any(data["counts"].get(name) != n for name, n in by_case.items())
            or sum(by_case[k] for k in stress.RESET_CASES) != data["counts"].get("reset_interlock", 0)):
        raise probe.BenchError("K2 case or station counts differ")
    health = data["health"]
    if (not health or not health["stats"].get("ok") or not health["memory"].get("ok")
            or any(health[k] != 0 for k in ("output_blocked", "output_short_writes", "input_dropped",
                                           "stop_evidence_overwritten", "usb_stall"))
            or not set(stress.RELAYS).issubset(health["bench"])
            or any(out["active"] is not False for out in health["bench"].values())):
        raise probe.BenchError("missing or contaminated K2 health evidence")
    return dict(active_s=active, counts=by_case, per_drive=by_member, peer_reads=data["counts"]["cross_read"],
                completed=data["completed"], relay_ops=data["relay_ops"], physical_credit=False)
