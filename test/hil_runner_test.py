"""Rehearse the public HIL entry point through checked synthetic console bytes."""
import copy
import errno
import io
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

from bench_probe_test import Serial, action_terminal, reply, typed_terminal

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import hil
import hil_rehearsal as rehearsal


def exchanges(key):
    route = rehearsal.ROUTES[key]
    profile, address = route.profile, route.address
    version = Serial.normal(1, "version", []).decode().splitlines()
    if route.owner in ("standstill", "stop"):
        tape = [{"tx": "@1 version", "rx": version}]
        serial = dict(known=True, baud=115200, format="8N1", generation=3)
        requests = (2, 4, 6, 8, 10) if route.owner == "stop" else (2, 4)
        for request in requests:
            if route.owner == "stop" and request == 6:
                terminal = action_terminal(request, "stop", "fast")
                terminal.update(address=address, target=address, host_serial=serial)
                for field in ("write_evidence", "last_observation"):
                    section = terminal[field]
                    raw = bytes((address,)) + bytes.fromhex(section["raw_hex"])[1:-2]
                    section["raw_hex"] = (raw + rehearsal.probe.wire_crc(raw).to_bytes(2, "little")).hex()
                accepted = reply(request, "stop", result="accepted", address=address, operation_id=106)
                release = reply(request+1, "release", operation_id=106, result="done")
                tape.extend([{"tx": f"@{request} stop fast {address}", "rx": list(map(json.dumps, (accepted, terminal)))},
                             {"tx": f"@{request+1} release 106", "rx": [json.dumps(release)]}])
                continue
            item = typed_terminal(request, "state")
            item.update(address=address, target=address, host_serial=serial)
            for step in item["steps"]:
                for field in ("tx", "rx"):
                    raw = bytes((address,)) + bytes.fromhex(step[field])[1:-2]
                    if field == "rx" and step["first"] == 6:
                        raw = bytes.fromhex(f"{address:02x}030e0000000100000000123456780000")
                    step[field] = (raw + rehearsal.probe.wire_crc(raw).to_bytes(2, "little")).hex()
            motion, status, feedback = item["state_blocks"]
            motion.update(raw_motion=1, unknown_motion_bits=0, released=False, enabled=True)
            status.update(raw_inputs=0, raw_outputs=0, unknown_input_bits=0, inputs=[False] * 4, outputs=[False] * 2)
            feedback["raw_speed"] = 0
            accepted = reply(request, "read-state", result="accepted", address=address, read_kind="state",
                             operation_id=request+100)
            release = reply(request+1, "release", operation_id=request+100, result="done")
            tape.extend([{"tx": f"@{request} read state {address}", "rx": list(map(json.dumps, (accepted, item)))},
                         {"tx": f"@{request+1} release {request+100}", "rx": [json.dumps(release)]}])
        return tape
    if route.owner in rehearsal.RECORD_OWNERS:
        # Fail at the first missing reply, inside the actual owner/session.
        return [{"tx": "@1 version", "rx": []}]
    if profile == "ESS":
        tape = [{"tx": "@1 version", "rx": version}]
        raw = bytes((address, 3, 2, 0x4E, 0xEA))
        frame = (raw + rehearsal.probe.wire_crc(raw).to_bytes(2, "little")).hex()
        for request in range(2, 2 + 2 * rehearsal.B01_COUNT, 2):
            rows = [json.loads(line) for line in Serial.normal(request, "probe", [str(address)]).decode().splitlines()]
            rows[1].update(raw_model=0x4EEA, rx_hex=frame)
            operation = rows[0]["operation_id"]
            release = reply(request+1, "release", operation_id=operation, result="done")
            tape.extend([{"tx": f"@{request} probe {address}", "rx": list(map(json.dumps, rows))},
                         {"tx": f"@{request+1} release {operation}", "rx": [json.dumps(release)]}])
        return tape
    else:
        command, wire_profile, field = rehearsal.PROBE[profile]
        accepted = reply(2, command, profile=wire_profile, result="accepted", operation_id=102, address=address)
        raw = bytes((address, 3, 2, 3, 232))
        frame = raw + rehearsal.probe.wire_crc(raw).to_bytes(2, "little")
        terminal = dict(accepted, command_id=2, type=command.replace("-", "_"),
                        host_serial=dict(known=True, baud=38400, format="8N1", generation=1),
                        pending=False, stale=False, first=16 if profile == "LC57BK" else 1, count=1,
                        tx_accepted=8, reason="FRAME", timing_qualified=True, owner_outcome="success", cancellation="none",
                        manufacturer_confirmed=False, exact_model_confirmed=False, confidence="responder_only",
                        rx_hex=frame.hex(), received_length=7,
                        outcome="responder", status="OK", detail=0, frame_error=0, execution="acknowledged")
        terminal[field] = 1000
        del terminal["result"]
        rows = [accepted, terminal]
        command = command.replace("-", " ") + f" {address}"
        retained = accepted["operation_id"]
    release = reply(3, "release", operation_id=retained, result="done", profile=wire_profile)
    return [{"tx": "@1 version", "rx": version},
            {"tx": "@2 " + command, "rx": [json.dumps(row) for row in rows]},
            {"tx": f"@3 release {retained}", "rx": [json.dumps(release)]}]


class CampaignTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.inventory = hil.plan()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.image = self.root / "synthetic.bin"
        self.image.write_bytes(b"synthetic console image identity")
        spy = patch.object(rehearsal.probe, "open_port", side_effect=AssertionError("hardware called"))
        self.addCleanup(spy.stop)
        self.addCleanup(spy.start().assert_not_called)
        denied = Mock(side_effect=AssertionError("serial device access attempted"))
        ports = SimpleNamespace(comports=denied)
        modules = patch.dict(sys.modules, {"serial": SimpleNamespace(Serial=denied, tools=SimpleNamespace(list_ports=ports)),
                                           "serial.tools.list_ports": ports})
        modules.start()
        self.addCleanup(modules.stop)
        self.addCleanup(denied.assert_not_called)

    def selection(self, fixture, cases, framework="arduino", alter=None, prefix=""):
        result = dict(fixture=fixture, framework=framework, image=str(self.image), cases=list(cases), tapes={})
        if fixture != "sim-ess":
            result["authorization"] = rehearsal.profile_authorization(
                fixture, rehearsal.artifact(self.image)["sha256"], list(cases))
        for key in cases:
            path = self.root / (prefix + key.replace("/", "-") + ".json")
            rows = exchanges(key)
            if alter:
                alter(key, rows)
            rehearsal.write_new(path, dict(fixture=fixture, framework=framework,
                                          image=rehearsal.artifact(self.image)["sha256"], case=key, exchanges=rows))
            result["tapes"][key] = str(path)
        return result

    def test_candidate_maps_bind_new_images_without_inheriting_trials(self):
        image = rehearsal.artifact(self.image)["sha256"]
        for framework in rehearsal.FRAMEWORKS:
            maps = hil.hil_candidate.image_coverage(framework, image)
            self.assertEqual(maps["expected"]["image"], image)
            self.assertEqual(maps["cases"]["image"], image)
            self.assertEqual(maps["companion"], {})
            self.assertEqual(len(maps["matrix"]["rows"]),
                             self.inventory["profiles"]["ESS"]["historical_evidence"][framework]["variant_count"])
            self.assertEqual({row["verdict"] for row in maps["matrix"]["rows"]}, {"NOT_RUN"})
            self.assertTrue(any(row["historical"] for row in maps["matrix"]["rows"]))
            # The saved key order must reproduce the published rows exactly.
            saved = rehearsal.decode(rehearsal.encoded(maps))
            self.assertEqual(list(saved["expected"]["variants"]),
                             [row["variant"] for row in saved["matrix"]["rows"]])

    def test_fixture_plan_is_separate_locked_and_exclusive(self):
        fixture = hil.hil_fixture
        image = rehearsal.artifact(self.image)
        declaration = self.root / "declaration.json"
        cases = list(rehearsal.REQUIRED["ESS"])
        selection = dict(framework="arduino", fixture="ess", cases=cases)
        request = dict(candidate=str(self.image), declaration=str(declaration), selection=selection)
        today = fixture.date.today().isoformat()
        installation = self.root / "installed.txt"
        installation.write_text(image["sha256"])
        facts = dict(**selection, date=today, candidate_sha256=image["sha256"], installed_image_sha256=image["sha256"],
                     installed_image_record=str(installation), board=rehearsal.records.FIXTURE["board"],
                     members=[1, 2, 4], serial="115200 8N1", authorization="test", gate="G1",
                     known_state="test", wiring="test", bounds="test", independent_stop="test",
                     restore="test", abort="test", relay_used=rehearsal.RELAY_FLOOR)
        rehearsal.write_new(declaration, facts)
        out = self.root / (today + "_wb12_test")
        marker = self.root / "live-open.md"
        with patch.object(fixture.hil_candidate, "verify", return_value=dict(images={"arduino": image})), \
                patch.object(rehearsal.records, "DEFAULT_RUN_ROOT", self.root):
            plan = fixture.prepare(request, self.inventory)
            self.assertTrue(all("tape" not in step for step in plan["steps"]))
            timing = [*cases, *(f"ESS/standstill/{a}" for a in (1, 2, 4)),
                      "ESS/wb19/D1", "ESS/wb04/H06", *(f"ESS/stop-check/{a}" for a in (1, 2, 4)),
                      "ESS/wb05/F04"]
            limited = dict(facts, cases=timing, gate="G2", relay_used={"relay1": 120, "relay2": 9999})
            declaration.write_bytes(rehearsal.encoded(limited))
            with self.assertRaisesRegex(ValueError, "relay2"):
                fixture.prepare(dict(request, selection=dict(selection, cases=timing)), self.inventory)
            limited["relay_used"]["relay2"] = 9980
            declaration.write_bytes(rehearsal.encoded(limited))
            fit = fixture.prepare(dict(request, selection=dict(selection, cases=timing)), self.inventory)
            self.assertEqual(fit["steps"][-1]["relay_reserve"], {"relay2": 20})
            with self.assertRaisesRegex(ValueError, "one transport"):
                rehearsal.run_campaign(fit, out, [])
            declaration.write_bytes(rehearsal.encoded(facts))
            with self.assertRaises(ValueError):
                rehearsal.validate_plan(plan, self.inventory)
            with self.assertRaisesRegex(ValueError, "locked"):
                fixture.execute(plan, out, dict(self.inventory, pending_software=[21]), plan["plan_sha256"])
            self.assertFalse(marker.exists())
            for key, reason in fixture.HOLDS.items():
                with self.subTest(key=key), self.assertRaises(ValueError) as error:
                    fixture.prepare(dict(request, selection=dict(selection, cases=cases+[key])), self.inventory)
                self.assertIn(reason, str(error.exception))
            ready = dict(self.inventory, pending_software=[], stages=[dict(id=12, state="Partial")])
            with self.assertRaisesRegex(ValueError, "inputs changed"):
                fixture.execute(plan, out, ready, "0"*64)
            with patch.object(rehearsal.records, "source_commit", return_value=plan["source"]["commit"]), \
                    patch.object(rehearsal.records, "check_board") as board:
                marker.write_text("unresolved")
                with self.assertRaises(FileExistsError):
                    fixture.execute(plan, out, ready, plan["plan_sha256"])
                board.assert_not_called()
                self.assertEqual(marker.read_text(), "unresolved")
                marker.unlink()
                tapes = []
                for key in cases:
                    tape = rehearsal.Tape.__new__(rehearsal.Tape)
                    tape.initialize(exchanges(key))
                    tapes.append(tape)
                with patch.object(rehearsal.probe, "open_port", side_effect=tapes):
                    self.assertEqual(fixture.execute(plan, out, ready, plan["plan_sha256"]), 0)
                self.assertEqual(board.call_count, 3)
                self.assertTrue(all(t.closed and t.complete() for t in tapes))
                self.assertTrue((out / marker.name).is_file())
                self.assertFalse(rehearsal.read_json(out / "campaign.json")["physical_credit"])
                declaration.write_bytes(rehearsal.encoded(dict(facts, abort="different")))
                with self.assertRaisesRegex(ValueError, "inputs changed"):
                    fixture.execute(plan, out, ready, plan["plan_sha256"])

    def test_fixture_counts_uncertain_relay_attempt_but_allows_off_and_stop(self):
        fixture = hil.hil_fixture
        connection = fixture.Connection({}, {"relay2": 1})
        connection.port = Mock()
        connection.port.write.side_effect = [OSError("lost"), 20, 15]
        with self.assertRaises(OSError):
            connection.write(b"@7 bench on relay2 3000\n")
        for relay in ("relay1", "relay2"):
            with self.assertRaisesRegex(rehearsal.probe.BenchError, "exhausted"):
                connection.write(f"@8 bench on {relay} 3000\n".encode())
        self.assertEqual(connection.relay_attempts, dict(relay1=0, relay2=1))
        connection.write(b"@9 bench off relay2\n")
        connection.write(b"@10 stop fast 4\n")
        self.assertEqual(connection.port.write.call_count, 3)
        self.assertEqual(fixture.relay_reserve(dict(id="ESS/wb11/L1")), {"relay2": 3})
        for case, expected in (("H01", {"relay1": 1, "relay2": 1}), ("H08", {})):
            key = "ESS/wb04/" + case
            step = rehearsal.nested_plan(rehearsal.ROUTES[key], rehearsal.artifact(self.image),
                                         "a" * 40, None, run_date="2026-12-30")
            self.assertEqual(fixture.relay_reserve(dict(step, id=key)), expected)

    def test_candidate_rejects_stale_verifier_and_changed_artifacts(self):
        candidate = hil.hil_candidate
        summary = self.root / "summary.json"
        checks = [dict(check=name, exit=0, log=name + ".log") for name in candidate.FULL_CHECKS]
        package = rehearsal.artifact(self.image)
        document = dict(status="PASS", mode="full", firmware="all", checks=checks,
                        package=dict(file=self.image.name, sha256=package["sha256"].lower()),
                        python="test python", ctest="test ctest")
        selection = dict(verification=str(summary))
        rehearsal.write_new(summary, document)
        with self.assertRaisesRegex(ValueError, "passing full local verification"):
            candidate.build_payload(selection, self.inventory)

        source = rehearsal.source_inputs()
        other = self.root / "idf.bin"
        other.write_bytes(b"synthetic IDF artifact")
        artifacts = dict(arduino={"firmware.bin": package},
                         idf={"motorcontrol_probe.bin": rehearsal.artifact(other), "sdkconfig": package})
        for step in checks:
            (self.root / step["log"]).write_text(step["check"], encoding="utf-8")
        with patch.object(candidate, "build_artifacts", return_value=artifacts):
            document["candidate_build"] = candidate.build_receipt(source, self.root, checks)
            summary.write_bytes(rehearsal.encoded(document))
            self.assertEqual(candidate.build_payload(selection, self.inventory)["payload"]["images"]["arduino"], package)
            self.image.write_bytes(b"changed")
            with self.assertRaisesRegex(ValueError, "package changed"):
                candidate.build_payload(selection, self.inventory)
            self.image.write_bytes(b"synthetic console image identity")
            with self.assertRaisesRegex(ValueError, "reviewed G0"):
                candidate.build_payload(selection, dict(self.inventory, pending_software=[20]))
            with self.assertRaisesRegex(ValueError, "missing full verifier"):
                candidate.build_receipt(source, self.root, checks[1:])
            with patch.object(rehearsal, "source_inputs", return_value=dict(source, commit="0" * 40)):
                with self.assertRaisesRegex(ValueError, "source changed"):
                    candidate.build_receipt(source, self.root, checks)
                with patch.object(candidate.subprocess, "run", return_value=SimpleNamespace(returncode=0)):
                    self.assertEqual(candidate.build_receipt(source, self.root, checks, recheck=True)["source"], source)
            with patch.object(rehearsal, "source_inputs", return_value=dict(source, sha256="stale")):
                with self.assertRaisesRegex(ValueError, "source changed"):
                    candidate.build_payload(selection, self.inventory)
            (self.root / checks[0]["log"]).write_text("replaced", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "artifacts or logs changed"):
                candidate.build_payload(selection, self.inventory)

    def test_successful_profile_specific_campaigns(self):
        for fixture, cases, framework in (
            ("sim-ess", (*rehearsal.REQUIRED["ESS"], *(f"ESS/stop-check/{a}" for a in (1, 2, 4))), "arduino"),
            ("sim-lc57bk", ("LC57BK/12A/Q1",), "idf"),
            ("sim-tl57", ("TL57/12/3",), "arduino"),
        ):
            with self.subTest(fixture=fixture):
                plan = rehearsal.prepare(self.selection(fixture, cases, framework), self.inventory)
                out = self.root / fixture
                code = rehearsal.execute(plan, out, self.inventory)
                result = rehearsal.read_json(out / "campaign.json")
                self.assertEqual(code, 0, [r.get("reason") for r in result["steps"] if r["verdict"] == "FAIL"])
                self.assertFalse(result["physical_credit"])
                self.assertEqual([r["verdict"] for r in result["steps"]], ["PASS"] * len(cases))
                self.assertTrue((out / "rehearsal-closed.json").exists())

    def test_lost_stop_reply_keeps_other_members_unrun(self):
        cases = (*rehearsal.REQUIRED["ESS"], "ESS/stop-check/1", "ESS/stop-check/2")

        def loss(key, rows):
            if key == "ESS/stop-check/1":
                del rows[5]["rx"][1:]
                del rows[6:]

        plan = rehearsal.prepare(self.selection("sim-ess", cases, "idf", alter=loss), self.inventory)
        out = self.root / "lost-stop"
        self.assertEqual(rehearsal.execute(plan, out, self.inventory), 2)
        result = rehearsal.read_json(out / "campaign.json")
        self.assertEqual([r["verdict"] for r in result["steps"]], ["PASS", "PASS", "PASS", "FAIL", "NOT RUN"])
        trace = map(json.loads, (out / "004.jsonl").read_text().splitlines())
        commands = [row.get("command") for row in trace if row["event"] == "send"]
        self.assertEqual(commands.count("stop"), 1)

    def test_lost_terminal_stops_later_cases_and_preserves_failure(self):
        def loss(key, rows):
            if key.endswith("/1"):
                del rows[1]["rx"][1:]
                del rows[2:]

        cases = rehearsal.REQUIRED["ESS"]
        plan = rehearsal.prepare(self.selection("sim-ess", cases, alter=loss), self.inventory)
        failed = self.root / "failed"
        self.assertEqual(rehearsal.execute(plan, failed, self.inventory), 2)
        result = rehearsal.read_json(failed / "campaign.json")
        self.assertEqual([r["verdict"] for r in result["steps"]], ["FAIL", "NOT RUN", "NOT RUN"])
        self.assertTrue((failed / "rehearsal-open.json").exists())
        self.assertFalse((failed / "002.jsonl").exists())
        with self.assertRaises(FileExistsError):
            rehearsal.execute(plan, failed, self.inventory)
        before = (failed / "campaign.json").read_bytes()
        for path in plan["selection"]["tapes"].values():
            Path(path).unlink()
        clean = rehearsal.prepare(self.selection("sim-ess", cases), self.inventory)
        diagnostic = self.root / "diagnostic"
        code = rehearsal.execute(clean, diagnostic, self.inventory)
        self.assertEqual(code, 0, rehearsal.read_json(diagnostic / "campaign.json")["steps"])
        self.assertEqual((failed / "campaign.json").read_bytes(), before)

    def test_tampering_and_cross_profile_rejected_before_output(self):
        selection = self.selection("sim-ess", rehearsal.REQUIRED["ESS"])
        plan = rehearsal.prepare(selection, self.inventory)
        for wrong in (dict(selection, cases=[]), dict(selection, cases=["ESS/B01/1"] * 2),
                      dict(selection, fixture="sim-lc57bk"), dict(selection, framework="idf")):
            with self.subTest(wrong=wrong), self.assertRaises(ValueError):
                rehearsal.prepare(wrong, self.inventory)
        out = self.root / "refused"
        tampered = copy.deepcopy(plan)
        tampered["steps"][0]["procedure"] = "reset"
        with self.assertRaisesRegex(ValueError, "changed"):
            rehearsal.execute(tampered, out, self.inventory)
        self.assertFalse(out.exists())
        self.image.write_bytes(b"replacement")
        with self.assertRaises(ValueError):
            rehearsal.execute(plan, out, self.inventory)
        self.assertFalse(out.exists())

    def test_missing_mandatory_and_source_refusal(self):
        incomplete = self.selection("sim-ess", ("ESS/B01/1",))
        with self.assertRaisesRegex(ValueError, "required initial steps"):
            rehearsal.prepare(incomplete, self.inventory)
        for key in ("ESS/wb19/D1", "ESS/02/stop-normal/absolute-negative"):
            with patch.dict(rehearsal.ROUTES):
                del rehearsal.ROUTES[key]
                with self.assertRaisesRegex(ValueError, "missing mandatory route"):
                    hil.case_inventory(self.inventory["profiles"])
        self.assertIn("following error", self.inventory["cases"]["ESS/wb09/A11e"]["reason"])
        for member in (1, 2, 4):
            key = f"ESS/wb05/F01/member-{member}-filter-100"
            self.assertIn("N01", self.inventory["cases"][key]["reason"])
            self.assertNotIn(key, rehearsal.ROUTES)
        for key, info in self.inventory["cases"].items():
            if info["state"] != "source refusal":
                continue
            fixture = next(k for k, v in rehearsal.FIXTURES.items() if v == info["profile"])
            excluded = dict(incomplete, fixture=fixture, cases=[key], tapes={key: "unused"})
            with self.subTest(key=key), self.assertRaises(ValueError) as error:
                rehearsal.prepare(excluded, self.inventory)
            self.assertIn(info["reason"], str(error.exception))

    def test_insufficient_evidence_space_prevents_first_exchange(self):
        plan = rehearsal.prepare(self.selection("sim-ess", rehearsal.REQUIRED["ESS"]), self.inventory)
        with patch.object(rehearsal, "write_new", side_effect=OSError(errno.ENOSPC, "marker")), \
                patch.object(rehearsal.Tape, "write") as send:
            self.assertEqual(rehearsal.execute(plan, self.root / "no-marker", self.inventory), 2)
            send.assert_not_called()
        out = self.root / "no-space"
        with patch.object(rehearsal.shutil, "disk_usage", return_value=SimpleNamespace(free=0)), \
                patch.object(rehearsal.Tape, "write") as send:
            self.assertEqual(rehearsal.execute(plan, out, self.inventory), 2)
            send.assert_not_called()
        report = rehearsal.read_json(out / "campaign.json")
        self.assertIn("insufficient evidence space", report["steps"][0]["reason"])
        self.assertEqual([s["verdict"] for s in report["steps"]], ["FAIL", "NOT RUN", "NOT RUN"])
        self.assertTrue((out / "rehearsal-open.json").exists())

    def test_h9_requires_all_twelve_separate_choices(self):
        initial = [*rehearsal.REQUIRED["ESS"], *(f"ESS/standstill/{a}" for a in (1, 2, 4)),
                   "ESS/wb19/D1", "ESS/wb04/H06", *(f"ESS/stop-check/{a}" for a in (1, 2, 4))]
        choices = [f"ESS/wb12/H9/choices-{n}" for n in range(12)]
        selection = self.selection("sim-ess", initial + choices)
        selection["cases"] = initial + ["ESS/wb12/H9"]
        plan = rehearsal.prepare(selection, self.inventory)
        self.assertEqual([s["id"] for s in plan["steps"]], initial + choices)
        with self.assertRaisesRegex(ValueError, "individual choices"):
            rehearsal.prepare(dict(selection, cases=selection["cases"] + choices[:1]), self.inventory)
        del selection["tapes"][choices[-1]]
        with self.assertRaisesRegex(ValueError, "one tape"):
            rehearsal.prepare(selection, self.inventory)
        with patch.dict(rehearsal.ROUTES):
            del rehearsal.ROUTES[choices[0]]
            with self.assertRaisesRegex(ValueError, "mandatory H9"):
                hil.case_inventory(self.inventory["profiles"])

    def test_close_failure_and_evidence_separation(self):
        plan = rehearsal.prepare(self.selection("sim-ess", rehearsal.REQUIRED["ESS"]), self.inventory)
        with self.assertRaisesRegex(ValueError, "physical evidence"):
            rehearsal.synthetic_output(rehearsal.ROOT / "build/bench/rehearsal/plan.json")
        out = self.root / "no-close"
        with patch.object(Path, "rename", side_effect=OSError("close refused")):
            self.assertEqual(rehearsal.execute(plan, out, self.inventory), 2)
        report = rehearsal.read_json(out / "campaign.json")
        self.assertFalse(report["ok"])
        self.assertIn("close refused", report["close_error"])
        self.assertTrue((out / "rehearsal-open.json").exists())

        write_new = rehearsal.write_new

        def pressure(path, payload):
            if path.name == "campaign.pending.json":
                raise OSError(errno.ENOSPC, "simulated out of space")
            return write_new(path, payload)

        out = self.root / "no-report"
        with patch.object(rehearsal, "write_new", side_effect=pressure):
            self.assertEqual(rehearsal.execute(plan, out, self.inventory), 2)
        self.assertTrue((out / "rehearsal-open.json").exists())
        self.assertFalse((out / "rehearsal-closed.json").exists())
        self.assertFalse((out / "campaign.json").exists())

    def test_missing_earlier_wired_and_reviewed_rows(self):
        cases = dict(self.inventory["cases"])
        self.assertEqual(self.inventory["earlier_wired"]["01/B08"]["related_cases"], ["ESS/wb01/B08"])
        for key in ("ESS/wb01/B08", "ESS/wb01/B08v"):
            self.assertEqual(cases[key]["state"], "source refusal")
        del cases["ESS/wb03/S12"]
        with self.assertRaisesRegex(ValueError, "03/S12"):
            hil.earlier_wired(cases)
        document = (ROOT / rehearsal.CROSSWALK).read_text(encoding="utf-8")
        for line in ("| 13/14 ", "| 05/08/11/17 "):
            with self.subTest(line=line), self.assertRaisesRegex(ValueError, "crosswalk"):
                hil.reviewed_cases(document.replace(line, "missing ", 1))

    def test_ending_samples_require_same_binding_and_new_observations(self):
        samples = {str(a): [dict(address=a, speed=0, motion=1, alarm=0, operation_id=10*a+i,
                                 position_words=[0, 0], binding=1, serial=3) for i in range(2)]
                   for a in (1, 2, 4)}
        self.assertEqual(rehearsal.hil_soak.ending_states(dict(standstill=samples)), 41)
        with self.assertRaises(rehearsal.probe.BenchError):
            rehearsal.hil_soak.ending_states(dict(standstill=samples), 10)
        for field in ("binding", "serial"):
            rows = copy.deepcopy(samples)
            rows["2"][1][field] += 1
            with self.assertRaises(rehearsal.probe.BenchError):
                rehearsal.hil_soak.ending_states(dict(standstill=rows))
        for invalid in ([True, 0], [65536, 0], [0], [0, -1]):
            rows = copy.deepcopy(samples)
            for sample in rows["2"]:
                sample["position_words"] = invalid
            with self.assertRaises(rehearsal.probe.BenchError):
                rehearsal.hil_soak.ending_states(dict(standstill=rows))

    def test_signed_sequence_and_pt_relay_reservation(self):
        key = "ESS/wb13+21/W0c"
        with self.assertRaisesRegex(ValueError, "preceding W0b"):
            rehearsal.prepare(self.selection("sim-ess", [key]), self.inventory)
        route = rehearsal.ROUTES["ESS/wb20/pt_trigger"]
        soak = rehearsal.hil_soak
        relays = dict(rehearsal.RELAY_FLOOR)
        relay = soak.soak.PT_RELAY
        reserve = soak.relay_reserve("pt_trigger", False)[relay]
        self.assertGreater(reserve, soak.relay_reserve("pt_trigger", True)[relay])
        relays[relay] = rehearsal.stress.RELAY_BUDGET - reserve + 1
        self.assertTrue(rehearsal.stress.plan_check(soak.soak.plan_steps([route.case]), relays, {relay: reserve}))

    def test_record_grade_failure_overrides_zero_nested_exit(self):
        step = dict(id="ESS/wb19/D1", record="record")
        for code in (1, 2):
            result = dict(nested_exit=0, record_check_exit=code)
            row = {}
            with patch.object(rehearsal, "run_recorded_case", return_value=result), self.assertRaisesRegex(
                    rehearsal.probe.BenchError, "record check failed"):
                rehearsal.run_step(step, None, self.root, 1, dict(image={}, source=dict(commit="")), row)
            self.assertEqual(row["result"], result)

    def test_unexpected_motion_uses_addressed_stop_and_halts(self):
        tape = exchanges("ESS/stop-check/1")
        moving = json.loads(tape[3]["rx"][1])
        stopped = json.loads(tape[5]["rx"][1])
        moving["state_blocks"][0].update(running=True, raw_motion=4)
        for confirmed in (False, True):
            console = Mock()
            console.command.return_value = stopped if confirmed else {}
            def observe(*args, on_sample, **kwargs):
                for i in ((3, 5) if not console.command.called else (7, 9)):
                    on_sample(moving if i == 3 else json.loads(tape[i]["rx"][1]))
            with patch.object(rehearsal.probe, "observe_stopped", side_effect=observe), self.assertRaisesRegex(
                    rehearsal.probe.BenchError, "addressed stop " + ("confirmed" if confirmed else "unconfirmed")):
                rehearsal.checked_standstill(console, 1, 3, stop_on_motion=True)
            console.command.assert_called_once_with("stop", stop_policy="fast", address=1, timeout_s=3)

    def test_profile_authorization(self):
        selection = self.selection("sim-lc57bk", ["LC57BK/12A/Q1"])
        authorization = selection.pop("authorization")
        with self.assertRaisesRegex(ValueError, "authorization"):
            rehearsal.prepare(selection, self.inventory)
        for override in (dict(model="TL57"), dict(fixture="sim-ess"), dict(image="old"),
                         dict(cases=[]), dict(baud=4800), dict(address=1)):
            with self.assertRaisesRegex(ValueError, "authorization"):
                rehearsal.prepare(dict(selection, authorization={**authorization, **override}), self.inventory)

    def test_nested_runners_propagate_actual_record_exits(self):
        required = (*rehearsal.REQUIRED["ESS"], *(f"ESS/standstill/{a}" for a in (1, 2, 4)))
        for framework, key in (("idf", "ESS/wb04/H06"), ("arduino", "ESS/wb19/D1"),
                               ("idf", "ESS/wb17/S0"), ("arduino", "ESS/wb13+21/P2r")):
            with self.subTest(key=key):
                prefix = key.replace("/", "-") + "_"
                plan = rehearsal.prepare(self.selection("sim-ess", (*required, key), framework, prefix=prefix),
                                         self.inventory)
                out = self.root / key.replace("/", "-")
                self.assertEqual(rehearsal.execute(plan, out, self.inventory), 2)
                results = rehearsal.read_json(out / "campaign.json")["steps"]
                self.assertEqual([row["verdict"] for row in results[:-1]], ["PASS"] * len(required), results)
                row = results[-1]
                self.assertEqual(row["verdict"], "FAIL", row)
                self.assertNotEqual(row["result"]["nested_exit"], 0)
                self.assertNotEqual(row["result"]["record_check_exit"], 0)
                summary = rehearsal.read_json(out / row["record"] / "summary.json")
                self.assertFalse(summary["ok"])
                self.assertTrue(row["transport_closed"])

    def test_interrupt_and_storage_failure_close_and_skip(self):
        plan = rehearsal.prepare(self.selection("sim-ess", rehearsal.REQUIRED["ESS"]), self.inventory)
        with patch.object(rehearsal.Tape, "write", side_effect=KeyboardInterrupt):
            self.assertEqual(rehearsal.execute(plan, self.root / "interrupted", self.inventory), 2)
        report = rehearsal.read_json(self.root / "interrupted/campaign.json")
        self.assertEqual(report["first_failed_step"], plan["steps"][0]["step_id"])
        self.assertTrue(report["steps"][0]["transport_closed"])
        write_new = rehearsal.write_new

        def pressure(path, payload):
            if path.name.endswith(".result.json") or path.name == "campaign.json":
                raise OSError(errno.ENOSPC, "simulated out of space")
            return write_new(path, payload)

        out = self.root / "disk-pressure"
        with patch.object(rehearsal, "write_new", side_effect=pressure):
            self.assertEqual(rehearsal.execute(plan, out, self.inventory), 2)
        self.assertTrue((out / "rehearsal-open.json").exists())
        self.assertTrue((out / "001.started.json").exists())
        self.assertTrue((out / "001.jsonl").exists())
        self.assertFalse((out / "002.started.json").exists())

    def test_smoke_requires_stated_relay_budget_discovery_and_baseline(self):
        controls = [f"ESS/{check}/{a}" for check in ("standstill", "stop-check") for a in (1, 2, 4)]
        cases = (*rehearsal.REQUIRED["ESS"], *controls, "ESS/workload/smoke")
        selection = self.selection("sim-ess", cases)
        with self.assertRaisesRegex(ValueError, "stated relay totals"):
            rehearsal.prepare(selection, self.inventory)
        selection["relay_used"] = {"relay1": 9999, "relay2": 10000}
        with self.assertRaisesRegex(ValueError, "remaining budget"):
            rehearsal.prepare(selection, self.inventory)
        selection["relay_used"] = {"relay1": 2, "relay2": 3}
        with self.assertRaisesRegex(ValueError, "upper bounds"):
            rehearsal.prepare(selection, self.inventory)
        selection["relay_used"] = rehearsal.RELAY_FLOOR
        with self.assertRaisesRegex(ValueError, "wb19/D1"):
            rehearsal.prepare(selection, self.inventory)
        cases = (*cases[:6], "ESS/wb19/D1", "ESS/wb04/H06", *cases[6:])
        selection = self.selection("sim-ess", cases, prefix="complete")
        selection["relay_used"] = rehearsal.RELAY_FLOOR
        plan = rehearsal.prepare(selection, self.inventory)
        self.assertEqual(plan["steps"][-1]["procedure_plan"]["bounds"]["weights"].keys(), {"velocity"})

    def test_smoke_grades_measured_count_duration_and_relays(self):
        path = self.root
        relays = {"relay1": 4, "relay2": 5}
        totals = {r: {"before": n, "run": 0, "total": n} for r, n in relays.items()}
        summary = dict(completed=1, case_limit=1, duration_s=rehearsal.SMOKE_SECONDS, ended="case limit",
                       scope="segment", error=None, counts={"velocity": 1}, cases=["velocity"], anomalies=[],
                       active_s=2.5, relay_ops=totals)
        (path / "cases.jsonl").write_text(json.dumps(dict(credited=True, error=None, problems=[],
            case="velocity", velocity_case={"address": 2})) + "\n", encoding="utf-8")
        for update in (dict(completed=0), dict(active_s=1.99), dict(ended="relay budget"),
                       dict(counts={"plain": 1}), dict(relay_ops={})):
            (path / "soak.json").write_bytes(rehearsal.encoded(dict(summary, **update)))
            with self.subTest(update=update), self.assertRaises(rehearsal.probe.BenchError):
                rehearsal.grade_smoke(path, relays)
        (path / "soak.json").write_bytes(rehearsal.encoded(summary))
        with self.assertRaisesRegex(rehearsal.probe.BenchError, "observed case evidence"):
            rehearsal.grade_smoke(path, relays)

    def test_cli_builds_and_rehearses_a_plan(self):
        selection = self.root / "selection.json"
        rehearsal.write_new(selection, self.selection("sim-tl57", ("TL57/12/3",), "idf"))
        plan = self.root / "plan.json"
        out = self.root / "run"
        self.assertEqual(hil.main(["--prepare", str(selection), "--out", str(plan)]), 0)
        with patch("sys.stdout", new_callable=io.StringIO) as display:
            self.assertEqual(hil.main(["--describe", str(plan)]), 0)
            self.assertIn("TL57/12/3", display.getvalue())
            self.assertIn("Omitted cases", display.getvalue())
        self.assertEqual(hil.main(["--rehearse", str(plan), "--out", str(out)]), 0)

    def test_return_binding_change_refuses_before_next_stop(self):
        cases = (*rehearsal.REQUIRED["ESS"], "ESS/stop-check/1", "ESS/stop-check/2")

        def replace(key, rows):
            if key == "ESS/stop-check/1":
                terminal = json.loads(rows[7]["rx"][1])
                terminal["host_serial"]["generation"] += 1
                rows[7]["rx"][1] = json.dumps(terminal)

        plan = rehearsal.prepare(self.selection("sim-ess", cases, alter=replace), self.inventory)
        out = self.root / "replacement"
        self.assertEqual(rehearsal.execute(plan, out, self.inventory), 2)
        result = rehearsal.read_json(out / "campaign.json")
        self.assertIn("changed binding", result["steps"][3]["reason"])
        self.assertEqual(result["steps"][4]["verdict"], "NOT RUN")


def demo(root):
    root = root.resolve()
    root.mkdir(parents=True, exist_ok=False)
    image = root / "synthetic.bin"
    image.write_bytes(b"synthetic console image identity")
    cases = [*rehearsal.REQUIRED["ESS"], *(f"ESS/stop-check/{a}" for a in (1, 2, 4))]
    for mode in ("success", "lost-stop"):
        folder = root / mode
        folder.mkdir()
        tapes = {}
        for key in cases:
            path = folder / (key.replace("/", "-") + ".json")
            rows = exchanges(key)
            if mode == "lost-stop" and key == "ESS/stop-check/1":
                del rows[5]["rx"][1:]
                del rows[6:]
            rehearsal.write_new(path, dict(fixture="sim-ess", framework="arduino", case=key,
                                          image=rehearsal.artifact(image)["sha256"], exchanges=rows))
            tapes[key] = str(path)
        selection, plan = folder / "selection.json", folder / "plan.json"
        rehearsal.write_new(selection, dict(fixture="sim-ess", framework="arduino", image=str(image),
                                            cases=cases, tapes=tapes))
        code = hil.main(["--prepare", str(selection), "--out", str(plan)])
        if code:
            return code
        code = hil.main(["--rehearse", str(plan), "--out", str(folder / "run")])
        print(f"{mode}: rehearsal exit {code}, report {folder / 'run/campaign.json'}")
        if code != (0 if mode == "success" else 2):
            return 1
    return 0


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--replay-out":
        sys.exit(demo(Path(sys.argv[2])))
    unittest.main()
