"""Rehearse the public HIL entry point through checked synthetic console bytes."""
import copy
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

from bench_probe_test import Serial, reply

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import hil
import hil_rehearsal as rehearsal


def exchanges(key):
    route = rehearsal.ROUTES[key]
    profile, address = route.profile, route.address
    version = Serial.normal(1, "version", []).decode().splitlines()
    if profile == "ESS":
        rows = [json.loads(line) for line in Serial.normal(2, "probe", [str(address)]).decode().splitlines()]
        raw = bytes((address, 3, 2, 0x4E, 0xEA))
        rows[1].update(raw_model=0x4EEA, rx_hex=(raw + hil.rehearsal.probe.wire_crc(raw).to_bytes(2, "little")).hex(),
                       identity="model_match", confidence="manufacturer", manufacturer_confirmed=True)
        command = f"probe {address}"
        retained = rows[0]["operation_id"]
        wire_profile = "ess_rs"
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
        spy.start()

    def selection(self, fixture, cases, framework="arduino", alter=None):
        result = dict(fixture=fixture, framework=framework, image=str(self.image), cases=list(cases), tapes={})
        for key in cases:
            path = self.root / (key.replace("/", "-") + ".json")
            rows = exchanges(key)
            if alter:
                alter(key, rows)
            rehearsal.write_new(path, dict(fixture=fixture, framework=framework,
                                          image=rehearsal.artifact(self.image)["sha256"], case=key, exchanges=rows))
            result["tapes"][key] = str(path)
        return result

    def test_successful_profile_specific_campaigns(self):
        for fixture, cases, framework in (
            ("sim-ess", ("ESS/B01/1", "ESS/B01/2", "ESS/B01/4"), "arduino"),
            ("sim-lc57bk", ("LC57BK/12A/Q1",), "idf"),
            ("sim-tl57", ("TL57/12/3",), "arduino"),
        ):
            with self.subTest(fixture=fixture):
                plan = rehearsal.prepare(self.selection(fixture, cases, framework), self.inventory)
                out = self.root / fixture
                self.assertEqual(rehearsal.execute(plan, out, self.inventory), 0)
                result = rehearsal.read_json(out / "campaign.json")
                self.assertFalse(result["physical_credit"])
                self.assertEqual([r["verdict"] for r in result["steps"]], ["PASS"] * len(cases))
                self.assertTrue((out / "rehearsal-closed.json").exists())

    def test_lost_terminal_stops_later_cases_and_preserves_failure(self):
        def loss(key, rows):
            if key.endswith("/1"):
                del rows[1]["rx"][1:]
                del rows[2:]

        cases = ("ESS/B01/1", "ESS/B01/2")
        plan = rehearsal.prepare(self.selection("sim-ess", cases, alter=loss), self.inventory)
        failed = self.root / "failed"
        self.assertEqual(rehearsal.execute(plan, failed, self.inventory), 2)
        result = rehearsal.read_json(failed / "campaign.json")
        self.assertEqual([r["verdict"] for r in result["steps"]], ["FAIL", "NOT RUN"])
        self.assertTrue((failed / "rehearsal-open.json").exists())
        self.assertFalse((failed / "002.jsonl").exists())
        with self.assertRaises(FileExistsError):
            rehearsal.execute(plan, failed, self.inventory)
        before = (failed / "campaign.json").read_bytes()
        for path in plan["selection"]["tapes"].values():
            Path(path).unlink()
        clean = rehearsal.prepare(self.selection("sim-ess", cases), self.inventory)
        self.assertEqual(rehearsal.execute(clean, self.root / "diagnostic", self.inventory), 0)
        self.assertEqual((failed / "campaign.json").read_bytes(), before)

    def test_tampering_and_cross_profile_rejected_before_output(self):
        selection = self.selection("sim-ess", ("ESS/B01/1",))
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

    def test_cli_builds_and_rehearses_a_plan(self):
        selection = self.root / "selection.json"
        rehearsal.write_new(selection, self.selection("sim-tl57", ("TL57/12/3",), "idf"))
        plan = self.root / "plan.json"
        out = self.root / "run"
        self.assertEqual(hil.main(["--prepare", str(selection), "--out", str(plan)]), 0)
        self.assertEqual(hil.main(["--rehearse", str(plan), "--out", str(out)]), 0)


if __name__ == "__main__":
    unittest.main()
