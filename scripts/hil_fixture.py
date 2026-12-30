"""Fixture admission for the shared campaign runner. Planning never opens a port."""

from datetime import date
from pathlib import Path
import re
import time

import hil_candidate
import hil_rehearsal as runner


HOLDS = {
    **{f"ESS/wb13+21/{name}": "offline PT comparison only" for name in runner.scenarios.bench_pt.COMPARISONS},
    "ESS/wb07/S5/function-4": "release refusal reason not reproduced",
    "ESS/wb09/A5": "report-only observation",
    "ESS/wb09/B1p": "missing spacing evidence",
    "ESS/wb09/I3": "missing RUNNING observation",
    "ESS/wb09/I3K": "missing original stopped observation",
    "ESS/wb09/I3N": "missed race",
    **{f"ESS/workload/K2/{mix}": "stress cannot reinstall drive 4 word 30 minimum and activation evidence"
       for mix in runner.hil_stress.MIXES},
}


def checked_file(name):
    item = runner.artifact(name)
    if not item["bytes"]:
        raise ValueError("empty fixture evidence")
    return item


def relay_reserve(step):
    """Bound ON attempts, including renewals, across one reviewed step."""
    route = runner.ROUTES[step["id"]]
    if route.owner == "soak":
        return step["relay_reserve"]
    if route.procedure == "input-map":
        outputs = step["procedure_plan"]["bounds"]["outputs"]
        return {name: outputs.count(name) for name in runner.stress.RELAYS if name in outputs}
    if route.procedure == "limits":
        spec = runner.scenarios.bench_lim.CASES[route.case]
        counts = {}
        for side, _ in spec["trials"]:
            relay = runner.scenarios.bench_lim.LIMITS[side]["output"]
            counts[relay] = counts.get(relay, 0) + spec["runs"]
        return counts
    if route.procedure == "input-timing":
        bounds = step["procedure_plan"]["bounds"]
        return {"relay2": bounds["delay_trials"]} if bounds["compare_relay"] else {}
    if route.procedure == "status-mapping" and route.case == "M01":
        return dict.fromkeys(runner.stress.RELAYS, 3)  # Normal, inverted, PIN.
    if route.procedure == "switch":
        spec = runner.scenarios.bench_sw.CASES[route.case]
        auxiliary = step["procedure_plan"]["bounds"]["auxiliary_trials"].get(route.case)
        if auxiliary:
            trials = len(auxiliary["choices"]) * len(auxiliary["offsets"])
        else:
            methods = 1 if "--methods" in route.options else len(spec["methods"])
            trials = max(1, methods * len(spec["branches"]))
        # A 30 s search can renew a level every 880 ms. Bound reassertions too.
        return dict.fromkeys(runner.stress.RELAYS, 64 * trials)
    if route.procedure in ("pt-segments", "velocity-jog-pv"):
        # Allow a full selector table, repeated selections and renewals.
        return dict.fromkeys(runner.stress.RELAYS, 64)
    return {}


def prepare(request, inventory):
    """Bind the operator's declaration to the exact candidate, selection and supporting files."""
    if set(request) != {"candidate", "declaration", "selection"}:
        raise ValueError("fixture plan needs candidate, declaration and selection")
    selection = request["selection"]
    if not {"framework", "fixture", "cases"} <= selection.keys() or selection.keys() - {
            "framework", "fixture", "cases", "relations", "relay_used", "prior_l1"}:
        raise ValueError("unexpected fixture selection fields")
    framework, fixture, cases = (selection[k] for k in ("framework", "fixture", "cases"))
    if not isinstance(cases, list) or not cases or not all(isinstance(k, str) for k in cases):
        raise ValueError("empty or malformed fixture selection")
    for key in cases:
        if key in HOLDS:
            raise ValueError(f"{key}: {HOLDS[key]}")
        if key not in inventory["cases"] or inventory["cases"][key]["reason"]:
            raise ValueError(f"{key}: unknown or excluded fixture case")
    candidate = checked_file(request["candidate"])
    payload = hil_candidate.verify(Path(candidate["path"]), inventory)
    image = payload["images"][framework]
    declaration = checked_file(request["declaration"])
    facts = runner.read_json(declaration["path"])
    identity = dict(fixture=fixture, framework=framework, cases=cases, candidate_sha256=candidate["sha256"],
                    installed_image_sha256=image["sha256"])
    if any(facts.get(k) != v for k, v in identity.items()):
        raise ValueError("declaration does not cover this fixture, image and selection")
    for field in ("authorization", "installed_image_record", "known_state", "wiring", "bounds",
                  "independent_stop", "restore", "abort"):
        if not isinstance(facts.get(field), str) or not facts[field].strip() or "synthetic" in facts[field].lower():
            raise ValueError(f"missing fixture declaration: {field}")
    proof = checked_file(facts["installed_image_record"])
    board = facts["board"]
    ess = runner.records.FIXTURE["board"]
    if fixture == "ess":
        if board != ess or facts["members"] != [1, 2, 4] or facts["serial"] != "115200 8N1":
            raise ValueError("ESS requires the recorded board, members and serial settings")
        if any(key.startswith("ESS/stop-check/") for key in cases) and not (
                cases[:11] == [*runner.REQUIRED["ESS"], *(f"ESS/standstill/{a}" for a in (1, 2, 4)),
                               "ESS/wb19/D1", "ESS/wb04/H06", *(f"ESS/stop-check/{a}" for a in (1, 2, 4))]):
            raise ValueError("fixture stops require discovery, standstill and baseline first")
        # A new selection requires a new review of actual relay use, even outside soak.
        used = facts["relay_used"]
        if (set(used) != set(runner.RELAY_FLOOR) or selection.get("relay_used", used) != used
                or any(type(n) is not int or not runner.RELAY_FLOOR[k] <= n < runner.stress.RELAY_BUDGET
                       for k, n in used.items())):
            raise ValueError("invalid cumulative relay totals")
        actions = [key for key in cases if key in runner.ROUTES and runner.ROUTES[key].action]
        actions.extend(k for k in cases if k in (runner.H9, runner.hil_soak.CAMPAIGN))
        if (actions or any(key.startswith("ESS/stop-check/") for key in cases)) and facts.get("gate") != "G2":
            raise ValueError("explicit G2 admission required")
        if actions and actions not in (["ESS/workload/smoke", runner.hil_soak.CAMPAIGN],
                                      ["ESS/wb13+21/W0b", "ESS/wb13+21/W0c"]) and len(actions) > 1:
            raise ValueError("review one action and its required predecessors per fixture selection")
    elif (fixture not in ("lc57bk", "tl57") or facts["members"] != [2] or facts["serial"] != "38400 8N1"
          or not re.fullmatch(r"COM[1-9][0-9]*", board["port"]) or board["port"] == ess["port"]
          or not re.fullmatch(r"[A-F0-9]{4}:[A-F0-9]{4}", board["usb"])
          or not board["serial"].strip() or board["serial"].upper() == ess["serial"]):
        raise ValueError("separate matching Lichuan fixture required")
    if facts.get("gate") not in ("G1", "G2"):
        raise ValueError("fixture gate must be G1 or G2")
    witnesses = []
    for rows in selection.get("relations", {}).values():
        for row in rows:
            for key in ("evidence", "activation_evidence"):
                if key == "activation_evidence" and not runner.records.needs_activation(row["address"], row["raw_word"]):
                    continue
                if not isinstance(row.get(key), str) or row[key].lower().startswith("synthetic:"):
                    raise ValueError("independent minimum rpm and activation records required")
                witnesses.append(checked_file(row[key]))
    if "prior_l1" in selection:
        prior = Path(selection["prior_l1"]).resolve(strict=True)
        if prior.parent != runner.records.DEFAULT_RUN_ROOT.resolve() or not (prior / "live-open.md").is_file():
            raise ValueError("S4 requires the original closed fixture run")
    admission = dict(request=request, date=date.fromisoformat(facts["date"]).isoformat(), facts=facts,
                     candidate=candidate, declaration=declaration, installed=proof, witnesses=witnesses)
    plan, _ = runner.make_plan(dict(selection, image=image["path"]), inventory, admission=admission)
    if fixture == "ess":
        totals = used.copy()
        for step in plan["steps"]:
            step["relay_reserve"] = relay_reserve(step)
            for relay, count in step["relay_reserve"].items():
                totals[relay] += count
                if totals[relay] > runner.stress.RELAY_BUDGET:
                    raise ValueError(f"{relay}: insufficient budget for {step['id']} and cleanup")
    return runner.seal_plan(plan)


class FixtureClock:
    sleep = staticmethod(time.sleep)

    def __call__(self):
        return time.monotonic()


class Connection:
    """One lazy owner per step. Check the actual board before the first byte."""
    clock = FixtureClock()
    sleep = staticmethod(time.sleep)

    def __init__(self, board, reserve):
        self.board = board
        self.reserve = reserve
        self.relay_attempts = dict.fromkeys(runner.stress.RELAYS, 0)
        self.port = None
        self.closed = False

    def connect(self):
        if self.closed:
            raise runner.probe.BenchError("closed fixture transport")
        if self.port is None:
            name = self.board["port"]
            if self.board == runner.records.FIXTURE["board"]:
                runner.records.check_board(name)
            else:
                from serial.tools import list_ports
                found = [p for p in list_ports.comports() if p.device == name]
                if (len(found) != 1 or found[0].serial_number != self.board["serial"]
                        or (found[0].vid, found[0].pid) != tuple(int(x, 16) for x in self.board["usb"].split(":"))):
                    raise runner.probe.BenchError("different fixture board")
            self.port = runner.probe.open_port(name, 115200, 3)
        return self.port

    def read(self, count):
        return self.connect().read(count)

    def write(self, data):
        # Console writes one complete tagged command. Charge before sending,
        # even if the request has an unknown outcome. Never gate OFF or stop.
        fields = data.split()
        if fields[1:3] == [b"bench", b"on"] and len(fields) >= 4:
            name = fields[3].decode("ascii")
            if name in self.relay_attempts:
                if self.relay_attempts[name] >= self.reserve.get(name, 0):
                    raise runner.probe.BenchError(f"{name}: exhausted fixture relay reservation")
                self.relay_attempts[name] += 1
        return self.connect().write(data)

    def complete(self):
        return self.port is not None

    def close(self):
        if self.port is not None and not self.closed:
            self.port.close()
        self.closed = True


def execute(plan, out, inventory, reviewed):
    """Only explicit stage 12 admission can dispatch a separately reviewed fixture plan."""
    states = {row["id"]: row["state"] for row in inventory["stages"]}
    if inventory["pending_software"] or states[12] != "Partial":
        raise ValueError("fixture execution locked until reviewed G0 completion and separate stage 12 selection")
    if (plan["mode"] != "fixture" or plan["plan_sha256"] != reviewed
            or runner.encoded(prepare(plan["admission"]["request"], inventory)) != runner.encoded(plan)):
        raise ValueError("fixture plan or reviewed inputs changed")
    if runner.records.source_commit() != plan["source"]["commit"]:
        raise ValueError("fixture requires the reviewed clean revision")
    out = Path(out).resolve()
    root = runner.records.DEFAULT_RUN_ROOT.resolve()
    folder = runner.records.RunFolder.from_path(out)
    if (out.parent != root or folder.date != plan["admission"]["date"] or folder.date != date.today().isoformat()
            or folder.prompt != "12" or out.exists()):
        raise ValueError("use a new dated wb12 campaign under build/bench")
    root.mkdir(parents=True, exist_ok=True)
    marker = root / "live-open.md"
    # Leave the exclusive record in place on interruption, uncertain cleanup or failed publication.
    runner.write_new(marker, dict(run=out.name, plan=plan))
    board = plan["admission"]["facts"]["board"]
    connections = [Connection(board, step.get("relay_reserve", {})) for step in plan["steps"]]
    status = runner.run_campaign(plan, out, connections)
    if status == 0:
        marker.rename(out / marker.name)
    return status
