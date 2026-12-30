"""Replay the stress client's checked Console interface without opening serial."""
from collections import Counter, defaultdict, deque
import gzip
import io
import json
import math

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
    args.check_health = check_health
    plan = stress.workload_plan(args, args.addresses)
    if plan["problems"] or len(plan["cases"]) != count:
        raise ValueError("K2 mix or relay admission failed")
    return args, dict(plan=plan, duration_s=args.duration, seed=seed, addresses=args.addresses,
                      wiring=args.wiring, cross_reads=True, relay_used=relays, reset="simulated interlock only",
                      fixture_limit="Separate simulated RAM with start word 29. No evidence for drive 4 word 30.")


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


def check_health(sample):
    """Reject the first contaminated sample, including a stall that has ended."""
    drv = sample["drv"]
    stats, memory = sample["stats"], sample["memory"]
    stall = drv["usb_stall"]
    outputs = sample["bench"]
    if (not isinstance(stall, dict) or stall.get("active") is not False
            or type(stall.get("count")) is not int or stall["count"] != 0
            or drv.get("ok") is not True or drv["busy"] is not False or drv["recovery_required"] is not False
            or any(type(drv[k]) is not int or drv[k] != 0 for k in ("pending", "retained", "reserved"))
            or any(type(drv[k]) is not int or drv[k] != 0 for k in (
                "output_blocked", "output_short_writes", "input_dropped", "stop_evidence_overwritten"))
            or stats.get("ok") is not True or memory.get("ok") is not True or memory.get("valid") is not True
            or any(type(memory[k]) is not int or memory[k] <= 0 for k in ("internal_min", "stack_free_bytes"))
            or any(type(stats[k]) is not int or stats[k] != 0 for k in ("capture_faults", "rx_errors", "timeouts"))
            or any(type(stats[k]) is not int or stats[k] < 0 for k in ("max_poll_gap_us", "trace_overwritten"))
            or stats["sample_gap_exceeded"] is not False or stats["cache_interrupted"] is not False
            or set(outputs) != {"relay1", "relay2", "mosfet1", "mosfet2"}
            or any(out["active"] is not False for out in outputs.values())):
        raise probe.BenchError("missing or contaminated workload health evidence")


def grade_health(root, completed, interval, last=None, *, relays=None):
    with (root / "health.jsonl").open("rb") as stream:
        samples = []
        for expected in [*range(interval, completed + 1, interval), completed]:
            sample = line(stream)
            if type(sample["cases"]) is not int or sample.pop("cases") != expected:
                raise probe.BenchError("missing workload health sample")
            sample.pop("when")
            check_health(sample)
            if relays is not None:
                for name in stress.RELAYS:
                    row = sample["relay_ops"][name]
                    prior = samples[-1]["relay_ops"][name]["run"] if samples else 0
                    if (any(type(row[k]) is not int for k in ("before", "run", "total"))
                            or row["before"] != relays[name]["before"] or row["total"] != row["before"] + row["run"]
                            or not prior <= row["run"] <= relays[name]["run"]
                            or row["total"] > stress.RELAY_BUDGET):
                        raise probe.BenchError("workload relay totals changed or regressed")
            samples.append(sample)
        if stream.read(1) or last is not None and encode(last) != encode(samples[-1]):
            raise probe.BenchError("workload health summary differs from samples")
        if relays is not None and encode(samples[-1]["relay_ops"]) != encode(relays):
            raise probe.BenchError("last health sample lacks final relay totals")
    return dict(samples=len(samples), min_stack_bytes=min(s["memory"]["stack_free_bytes"] for s in samples),
                min_internal_bytes=min(s["memory"]["internal_min"] for s in samples),
                max_poll_gap_us=max(s["stats"]["max_poll_gap_us"] for s in samples),
                trace_overwritten=max(s["stats"]["trace_overwritten"] for s in samples))


def check_profile(profile, member, position):
    """Verify the original member, observed position and retained inverse frames."""
    address, serial, words, binding = profile["pin"]
    before = profile["before"]
    if (profile["verified"] is not True or address != member or len(words) != 6 or len(before) != 6
            or words[0] != 29 or before[0] != words[0] or profile["readback"] != words
            or any(type(n) is not int or n <= 0 for n in (
                serial, binding, profile["source_id"], profile["configuration_id"]))
            or any(type(w) is not int or not 0 <= w <= 65535 for w in words + before)):
        raise probe.BenchError("K2 profile not verified on original member")
    changed = before != words
    for key in ("write", "echo", "after_restore"):
        if (key in profile) != changed:
            raise probe.BenchError("missing or unexpected K2 inverse")
    for key in (("standstill", "after_restore") if changed else ("standstill",)):
        pair = profile[key]
        if len(pair) != 2 or any(not stress.stationary(s) or s["raw_motion"] & stress.RELEASED
                                 or s["position"] != position for s in pair):
            raise probe.BenchError("K2 profile lacks settled position")
    payload = b"".join(w.to_bytes(2, "big") for w in words)
    frames = {"rx": bytes((address, 3, 12)) + payload}
    if changed:
        echo = bytes((address, 16, 0, 0x21, 0, 5))
        frames.update(echo=echo, write=echo + bytes((10,)) + payload[2:])
    for key, expected in frames.items():
        frame = bytes.fromhex(profile[key])
        if frame[:-2] != expected or probe.wire_crc(frame):
            raise probe.BenchError("wrong K2 profile frame")
    return changed


def check_reset(row):
    """Keep the original three-drive interlock separate from post-reset reads."""
    witness = row.get("reset_witness") or {}
    if set(witness) != {"1", "2", "4"} or row["case"] == "simple_boot" and row["address"] != 1:
        raise probe.BenchError("missing K2 reset interlock")
    for drive, fields in witness.items():
        functions, states = fields["functions"], fields["states"]
        if (fields["problems"] or len(functions) != 4
                or any(type(f) is not int or 7 <= f <= 17 for f in functions)
                or len(states) != 2 or any(not stress.stationary(s) or type(s["position"]) is not int
                                           or s["position"] != states[0]["position"] for s in states)
                or not row["read_ids"][f"config {drive}"] < row["read_ids"][f"state {drive}"]):
            raise probe.BenchError("invalid K2 reset interlock")
    pins = row["reset_profiles"]
    profile = row["profile"]
    if set(pins) != set(witness) or any(
            pin["required"] is not False or str(pin["pin"][0]) != address
            or len(pin["pin"][2]) != 6 or pin["pin"][2][0] != 29
            or any(type(word) is not int or not 0 <= word <= 65535 for word in pin["pin"][2])
            or any(type(value) is not int or value <= 0 for value in
                   (pin["pin"][1], pin["pin"][3], pin["source_id"], pin["configuration_id"]))
            for address, pin in pins.items()):
        raise probe.BenchError("missing or invalid pre-reset K2 profile pin")
    if pins[str(row["address"])]["pin"][2] != profile["readback"]:
        raise probe.BenchError("K2 reset changed the selected drive's profile")
    if (type(profile["source_id"]) is not int
            or profile["source_id"] <= max(p["source_id"] for p in pins.values())
            or row["case"] == "simple_boot" and profile["source_id"] >= row["operations"][0]["command_id"]):
        raise probe.BenchError("K2 lacks a fresh post-reset profile source")


def check_operations(row, last):
    """Reconcile the case label with its original requests, replies and terminal evidence."""
    name, member, ops = row["case"], row["address"], row["operations"]
    expected = {"mcu_reset": [], "position_clear": ["position-clear"],
                "release_enable": ["motor-release", "enable"], "simple": ["moveby"],
                "simple_boot": ["moveto"] * 3}.get(name, ["move"])
    if "interrupt" in name:
        count = len(ops) - 1
        if not 1 <= count <= (3 if name == "double_interrupt" else 1):
            raise probe.BenchError("missing or extra K2 interrupt")
        expected += ["position"] * count
    if [op["command"].split()[0] for op in ops] != expected:
        raise probe.BenchError("wrong or incomplete K2 operation list")
    original = None
    for index, op in enumerate(ops):
        ident, verb = op["command_id"], expected[index]
        if op["address"] != member or type(ident) is not int or ident <= last:
            raise probe.BenchError("stale or foreign K2 operation")
        last = ident
        item = op.get("terminal") or {}
        if verb in ("moveby", "moveto"):
            if (item.get("type") != "simple_move" or item.get("command") != verb
                    or item.get("ok") is not True or item.get("uncertain") is not False
                    or item.get("completion") != "observed" or item.get("pending") is not False
                    or item.get("execution") != ("not_transmitted" if item["already_at_target"] else "acknowledged")):
                raise probe.BenchError("unconfirmed K2 simple move")
        else:
            reply = op.get("reply") or {}
            command = {"move": "move-relative", "position": "position-interrupt"}.get(verb, verb)
            if (reply.get("id") != ident or reply.get("_id") != ident or reply.get("address") != member
                    or reply.get("command") != command or verb == "position"
                    and op["command"] != f"position interrupt {original}"):
                raise probe.BenchError("unmatched K2 admission")
            if (verb == "position" and index == len(ops) - 1 and not item and reply.get("ok") is False
                    and reply.get("operation_id") == 0 and not stress.records._uncertain(reply)):
                continue
            if (not item or reply.get("ok") is not True or reply.get("result") != "accepted"
                    or not probe.Console._operation_id(reply.get("operation_id"))
                    or item.get("operation_id") != reply["operation_id"] or item.get("target") != member
                    or item.get("command") != command or item.get("execution") != "acknowledged"):
                raise probe.BenchError("unconfirmed K2 terminal")
            probe.Console._check_host_serial(item)
            if verb == "move":
                probe.Console._check_move(item, member, tuple(op["command"].split()[2:]))
                replaced = len(ops) > 1 and (ops[1].get("reply") or {}).get("ok") is True
                if (item["setup_execution"] != "acknowledged" or item["staging_applied"] is not True
                        or replaced and item["outcome"] != "cancelled"
                        or not (item["ok"] or item["outcome"] == "cancelled" and
                                (replaced or row["stop"] and item["interrupted_by_stop"]))):
                    raise probe.BenchError("unverified K2 move")
            elif verb == "position":
                probe.Console._check_position_interrupt(item, member, original)
                if not item["relation"]["observation_superseded"]:
                    raise probe.BenchError("unconfirmed K2 interrupt")
            else:
                probe.Console._check_action(item, command, member, None)
                if item["ok"] is not True:
                    raise probe.BenchError("unconfirmed K2 action")
            original = item["operation_id"]
        if item.get("id") != ident or item.get("command_id") != ident or item.get("address") != member:
            raise probe.BenchError("foreign K2 terminal")
    return last


def grade(root, spec, load):
    """Independently reconcile actual case rows, cleanup and elapsed active time."""
    data = load(root / "summary.json")
    active = data["active_s"]
    if (type(data["final"]) is not int or data["final"] or data["ended"] != "duration"
            or data["duration_met"] is not True or data["duration_s"] != spec["duration_s"]
            or data["case_limit"] is not None or data["seed"] != spec["seed"]
            or type(active) not in (int, float) or not math.isfinite(active) or active < 3600
            or encode(data["plan"]) != encode(spec["plan"]) or data["addresses"] != spec["addresses"]
            or type(data["completed"]) is not int or not 1 <= data["completed"] <= 10000
            or any(type(data[k]) not in (int, float) or not math.isfinite(data[k]) or data[k] < 0
                   for k in ("rest_s", "elapsed_s"))
            or data["elapsed_s"] + .5 < data["rest_s"] + active
            or data["pauses"] or data["saturation"] or data["safety_stops"]
            or data["anomalies"] or data["usb_stalls"] or data["cleanup_errors"] or data["subdivision"]
            or data["counts"].get("cross_read", 0) <= 0 or data["usb"] != "off"
            or any(data[k] is not False for k in ("profile_due", "restore_pending", "home_due", "release_due"))
            or any(data[k] is not None for k in ("pending_stop", "pending_write", "home_pending"))):
        raise probe.BenchError("incomplete or contaminated K2 session")
    expected = {r: dict(before=n, run=0, total=n) for r, n in spec["relay_used"].items()}
    if encode(data["relay_ops"]) != encode(expected):
        raise probe.BenchError("K2 relay accounting changed")
    by_case, by_member, by_case_member = Counter(), Counter(), defaultdict(Counter)
    last_request = peers = inverses = 0
    spent = 0.0
    with (root / "cases.jsonl").open("rb") as rows:
        for i, raw in enumerate(rows, 1):
            if i > 10000 or len(raw) > MAX_LINE:
                raise probe.BenchError("stress record bound")
            row = json.loads(raw, object_pairs_hook=probe.unique_object, parse_constant=probe.invalid_constant)
            member, name = row["address"], row["case"]
            if (any(type(row[k]) not in (int, float) or not math.isfinite(row[k]) for k in ("seconds", "gap_s"))
                    or row["seconds"] < 0 or not .1 <= row["gap_s"] <= 1.2):
                raise probe.BenchError("invalid stress trial duration")
            spent += row["seconds"] + row["gap_s"]
            if (type(row["number"]) is not int or row["number"] != i or type(member) is not int or member not in spec["addresses"]
                    or name not in spec["plan"]["cases"] or row["home"] or row["subdivision"]
                    or type(row["position"]) is not int or not row["read_ids"].get("state")
                    or name != "mcu_reset" and not row["operations"]
                    or (name == "stop_moving" or "interrupt" in name) and not row["stop"]
                    or row["stop"] and (row["stop"]["confirmed"] is not True
                                        or row["stop"]["address"] != member
                                        or not stress.stop_reply_matches(row["stop"]["reply"], row["stop"])
                                        or not stress.stop_confirmed(row["stop"]["reply"], row["stop"]["terminal"],
                                                                     member, row["stop"]["policy"]))):
                raise probe.BenchError("wrong K2 case, address or stop")
            last_request = check_operations(row, last_request)
            profile = row["profile"]
            previous = 0
            for peer in row["peer_reads"]:
                other, ident = peer["address"], peer["operation_id"]
                if (type(other) is not int or other not in spec["addresses"] or other == member
                        or type(ident) is not int or ident <= previous
                        or ident > row["read_ids"][f"state {other}"] or not stress.stationary(peer["fields"])
                        or type(peer["fields"]["position"]) is not int):
                    raise probe.BenchError("missing or stale K2 peer observation")
                previous = ident
                peers += 1
            if name not in ("position_clear", "release_enable"):
                inverses += check_profile(profile, member, row["position"])
            if name in stress.RESET_CASES:
                check_reset(row)
            by_case[name] += 1
            by_member[str(member)] += 1
            by_case_member[name][str(member)] += 1
    # Inter-case pacing counts toward the workload. Scheduled 60 s rests are excluded.
    if not math.isclose(spent, active, rel_tol=0, abs_tol=1e-6):
        raise probe.BenchError("K2 active time differs from measured trials and gaps")
    if (set(by_case) != set(spec["plan"]["cases"]) or sum(by_case.values()) != data["completed"]
            or peers != data["counts"]["cross_read"]
            or inverses != data["counts"].get("profile_restores", 0)
            or set(by_member) != {"1", "2", "4"} or by_member != data["per_drive"]
            or any(data["counts"].get(name) != n for name, n in by_case.items())
            or sum(by_case[k] for k in stress.RESET_CASES) != data["counts"].get("reset_interlock", 0)):
        raise probe.BenchError("K2 case or station counts differ")
    health = grade_health(root, data["completed"], 100, data["health"], relays=expected)
    return dict(active_s=active, rest_s=data["rest_s"], elapsed_s=data["elapsed_s"],
                counts=by_case, per_drive=by_member, per_case_drive=by_case_member, peer_reads=data["counts"]["cross_read"],
                completed=data["completed"], relay_ops=data["relay_ops"], health=health, physical_credit=False)
