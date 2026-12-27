"""Validate coverage links and prevent source evidence from becoming API qualification."""
import copy
import csv
import json
from pathlib import Path
import sys
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import check_ess_operations as operations
INVENTORY = json.loads(operations.INVENTORY.read_text(encoding="utf-8"))
LEDGER = json.loads(operations.catalogue.LEDGER.read_text(encoding="utf-8"))
IMPLEMENTED_HOME_METHODS = {f"HomingMethod.METHOD_{method}"
                            for method in (*range(1, 15), *range(17, 31), 33, 34, 35)}


class Coverage(unittest.TestCase):
    def test_tuning_coverage_keeps_unresolved_access_and_effects_separate(self):
        result = operations.check(INVENTORY, LEDGER)
        records = {row["id"]: row for row in result["records"]}
        tuning = [group for group in INVENTORY["operations"] if group["id"].startswith("tuning_")]
        reads = {record for group in tuning if "read" in group["id"] for record in group["records"]}
        writes = {record for group in tuning if "update" in group["id"] for record in group["records"]}
        self.assertEqual(len(reads), 20)
        self.assertEqual(writes, reads)
        for record in reads:
            self.assertEqual(records[record]["obligations"]["read"], "IMPLEMENTED")
            self.assertEqual(records[record]["obligations"]["write"], "IMPLEMENTED")
        for record in ("COLLISION_THRESHOLD_003B", "COLLISION_CURRENT_003C"):
            self.assertNotIn(record, reads)
            self.assertEqual(records[record]["obligations"]["write"], "UNRESOLVED_ACCESS")
        # Wired bench 15 exercised every tuning update group on the bench (stored
        # words, restores and the effects the bench can observe).
        for group in tuning:
            if "update" in group["id"] and group["id"] != "tuning_input_filter_update":
                self.assertEqual(group["hardware"]["state"], "PASS")
                self.assertIn("docs/reports/2026-11-19_wired_bench_15_control_tuning.md", group["hardware"]["evidence"])

    def test_qualification_routes_are_real_producing_routes(self):
        routes = {route["wire_command"]: route for route in INVENTORY["host_routes"]}
        self.assertEqual(len(routes), 17)
        self.assertEqual(operations.check(INVENTORY, LEDGER)["summary"]["host_routes"], 17)
        self.assertEqual(routes["group-start-speed-install"]["api"], "installGroupStartSpeedRelation")
        self.assertEqual(routes["group-start-speed-inspect"]["api"], "inspectGroup")
        self.rejected(lambda value: next(row for row in value["host_routes"] if row["wire_command"] ==
                                         "group-start-speed-install").update(api="installPositionStartSpeedRelation"))
        # Wired bench 17: the stated communication and persistence facts.
        self.assertEqual(routes["communication-qualification-install"]["api"], "installCommunicationFacts")
        self.assertEqual(routes["persistence-qualification-install"]["api"], "installPersistenceFacts")
        self.rejected(lambda value: next(row for row in value["host_routes"] if row["wire_command"] ==
                                         "communication-qualification-install")["facts"].append("all"))
        self.rejected(lambda value: next(row for row in value["host_routes"] if row["wire_command"] ==
                                         "persistence-qualification-install").update(api="installHomeQualification"))
        # Wired bench 16: the named position-limits install calls its public API.
        self.assertEqual(routes["position-limits"]["api"], "installPositionLimits")
        self.rejected(lambda value: next(row for row in value["host_routes"] if row["wire_command"] == "position-limits").update(api="velocityLimits"))
        home = routes["home-qualification-install"]
        self.assertEqual(home["api"], "installHomeQualification")
        self.assertEqual(home["facts"], ["mechanics", "rates", "ramp", "zero-offset", "auxiliary",
                                         "inputs", "index", "reference", "offset", "soft-limits"])
        self.assertEqual(routes["io-qualification-install"]["api"], "installIoQualification")
        self.assertEqual(routes["io-qualification-inspect"]["api"], "copyIoQualification")
        self.rejected(lambda value: next(row for row in value["host_routes"] if row["wire_command"] == "io-qualification-install")["facts"].append("all"))
        self.rejected(lambda value: next(row for row in value["host_routes"] if row["wire_command"] == "io-qualification-install").update(api="prepareDriverSettings"))
        self.rejected(lambda value: value["host_routes"].pop())
        self.rejected(lambda value: value["host_routes"].append(dict(value["host_routes"][0], wire_command="home-qualification-all", route="home qualification all")))
        self.rejected(lambda value: value["host_routes"].append(copy.deepcopy(value["host_routes"][0])))
        self.rejected(lambda value: value["host_routes"][0].update(syntax="home qualification install all"))
        self.rejected(lambda value: value["host_routes"][0].update(api="installEverything"))
        self.rejected(lambda value: value["host_routes"][0]["facts"].append("all"))
        self.rejected(lambda value: value["host_routes"][0].update(reason=""))
        self.rejected(lambda value: value["host_routes"][0].update(unexpected=True))
        # Each route changes only host state, so it cannot claim register coverage.
        for route in INVENTORY["host_routes"]:
            self.assertFalse({"records", "choices", "implementation", "hardware"} & set(route))

    def test_pair_write_dispositions_do_not_create_implementation_credit(self):
        records = {row["id"]: row for row in operations.check(INVENTORY, LEDGER)["records"]}
        pairs = [row for row in records.values() if "pair_write_policy" in row]
        self.assertEqual(len(pairs), 20)
        home = records["HOMING_OFFSET"]
        self.assertEqual(home["pair_write_policy"]["reviewed_windows"],
                         [dict(start="0x0031", count=6, pages=[20])])
        self.assertEqual(home["obligations"]["write"], "IN_PROGRESS")
        # Wired bench 10 (D10) promoted the two soft-limit pairs and wired bench 13
        # W0a the sixteen stored PT target pairs: each has exactly its own window.
        promoted = [("POSITIVE_SOFT_LIMIT", "0x0037"), ("NEGATIVE_SOFT_LIMIT", "0x0039")]
        promoted += [("POSITION_SEGMENT_%02d_PULSES" % n, "0x%04X" % (0x0060 + 6 * (n - 1))) for n in range(1, 17)]
        for name, start in promoted:
            self.assertEqual([(w["start"], w["count"]) for w in records[name]["pair_write_policy"]["reviewed_windows"]],
                             [(start, 2)])
            self.assertEqual(records[name]["obligations"]["write"], "IMPLEMENTED")
        for row in pairs:
            policy = row["pair_write_policy"]
            self.assertTrue(policy["reason"])
            self.assertEqual(policy["partial_application"], "UNSPECIFIED")
            self.assertEqual(policy["split_fc06"], "UNAVAILABLE")
            self.assertTrue(policy["reviewed_windows"])  # No guarded pair remains.
            self.assertNotEqual(row["obligations"]["write"], "UNSUPPORTED")

    def rejected(self, change):
        inventory = copy.deepcopy(INVENTORY)
        change(inventory)
        with self.assertRaises(ValueError):
            operations.check(inventory, LEDGER)

    def test_complete_independent_obligations(self):
        result = operations.check(INVENTORY, LEDGER)
        summary = result["summary"]
        self.assertEqual((summary["records"], summary["reserved"], summary["unresolved_access"], summary["named_choices"]),
                         (221, 16, 2, 135))
        self.assertEqual(sum(count for state, count in summary["read"].items() if state in operations.IMPLEMENTATION), 201)
        self.assertEqual(summary["write"].get("NOT_IMPLEMENTED", 0), 0)
        # Wired bench 10 promoted the soft limits and wired bench 13 the PT targets: no guarded pair write.
        self.assertEqual(summary["write"].get("UNSUPPORTED", 0), 0)
        self.assertEqual(summary["write"]["IMPLEMENTED"], 190)
        self.assertEqual(summary["action"]["IN_PROGRESS"], 2)
        linked = {record for group in INVENTORY["operations"] for record in group["records"]}
        self.assertEqual(len(linked), 203)
        self.assertEqual(len(result["records"]), len({record["id"] for record in result["records"]}))
        self.assertTrue(all(choice["default_disposition"] == operations.DEFAULT for choice in result["named_choices"]))

    def test_only_exact_action_setting_and_decoded_choices_implemented(self):
        result = operations.check(INVENTORY, LEDGER)
        implemented = {choice["id"] for choice in result["named_choices"]
                       if choice["disposition"]["implementation"] == "IMPLEMENTED"}
        groups = {"InputFunction", "OutputFunction", "InputBit", "OutputBit", "BaudRateCode",
                  "SerialFormatCode", "MotionStatusBit", "AlarmCode", "HomingAuxiliary"}
        named_choices = {group["name"] + "." + value["name"] for group in LEDGER["enums"]
                         if group["name"] in groups for value in group["values"]
                         if not (group["name"] == "OutputFunction" and value["value"] == 11)}
        self.assertEqual(implemented, IMPLEMENTED_HOME_METHODS | named_choices | {
            "AuxiliaryCommand.ENABLE", "AuxiliaryCommand.RELEASE",
            "AuxiliaryCommand.SAVE_PARAMETERS", "AuxiliaryCommand.RESTORE_FACTORY",
            "AuxiliaryCommand.CLEAR_ALARM", "AuxiliaryCommand.CLEAR_POSITION", "MotionCommandBit.STOP",
            "MotionCommandBit.EMERGENCY_STOP", "MotionCommandBit.START_POSITION", "MotionCommandBit.ABSOLUTE_POSITION",
            "MotionCommandBit.START_SPEED", "MotionCommandBit.INTERRUPT_POSITION", "DefaultDirection.NORMAL", "DefaultDirection.REVERSED",
            "WordOrder.HIGH_WORD_FIRST", "WordOrder.LOW_WORD_FIRST", "SoftLimitEnable.LIMITS_OFF",
            "SoftLimitEnable.AFTER_HOMING", "OverLimitStop.FREE_PARKING", "OverLimitStop.EMERGENCY_STOP",
            "PvTriggerMode.LEVEL", "PvTriggerMode.RISING_EDGE", "PositionMode.RELATIVE", "PositionMode.ABSOLUTE",
            "MotionCommandBit.START_HOMING", "ControlAlgorithm.OPEN_LOOP", "ControlAlgorithm.ALGORITHM_1"})
        self.assertEqual(result["summary"]["choice_implementation"], {"NOT_IMPLEMENTED": 11, "IMPLEMENTED": 122, "UNSUPPORTED": 1, "NOT_APPLICABLE": 1})
        for record in result["records"]:
            if record["id"] in ("AUXILIARY_COMMAND", "MOTION_COMMAND"):
                self.assertEqual(record["obligations"]["write"], "IN_PROGRESS")
                self.assertEqual(record["obligations"]["action"], "IN_PROGRESS")

    def test_remaining_home_methods_and_offset_stay_open(self):
        result = operations.check(INVENTORY, LEDGER)
        choices = {row["id"]: row["disposition"] for row in result["named_choices"]}
        for choice, disposition in choices.items():
            if choice.startswith("HomingMethod.") and choice not in IMPLEMENTED_HOME_METHODS:
                self.assertEqual(disposition, operations.DEFAULT)
        offset = next(row for row in result["records"] if row["id"] == "HOMING_OFFSET")
        self.assertEqual(offset["obligations"]["write"], "IN_PROGRESS")
        self.assertIn("WORD_ORDER_UNRESOLVED", offset["issues"])

    def test_io_assignments_do_not_claim_all_physical_function_qualification(self):
        result = operations.check(INVENTORY, LEDGER)
        choices = {row["id"]: row["disposition"] for row in result["named_choices"]}
        self.assertEqual(choices["InputFunction.UNDEFINED"]["implementation"], "IMPLEMENTED")
        self.assertEqual(choices["OutputFunction.UNDEFINED"]["hardware"], "NOT_RUN")
        self.assertEqual(choices["InputFunction.START_HOMING"]["hardware"], "NOT_RUN")
        self.assertEqual(choices["OutputFunction.CUSTOM_2"]["implementation"], "UNSUPPORTED")
        records = {row["id"]: row for row in result["records"]}
        self.assertEqual(records["INPUT_STATUS"]["obligations"]["write"], "NOT_APPLICABLE")
        self.assertEqual(records["OUTPUT_STATUS"]["obligations"]["write"], "NOT_APPLICABLE")

    def test_all_stored_records_have_independent_access_dispositions(self):
        records = {row["id"]: row for row in operations.check(INVENTORY, LEDGER)["records"]}
        for index in range(1, 17):
            with self.subTest(index=index):
                prefix = f"POSITION_SEGMENT_{index:02}_"
                pair = records[prefix + "PULSES"]
                self.assertEqual(pair["obligations"]["read"], "IMPLEMENTED")
                self.assertEqual(pair["obligations"]["write"], "IMPLEMENTED")  # Wired bench 13 W0a.
                self.assertEqual([(w["start"], w["count"]) for w in pair["pair_write_policy"]["reviewed_windows"]],
                                 [("0x%04X" % (0x0060 + 6 * (index - 1)), 2)])
                reserved = records[prefix + "RESERVED"]
                self.assertEqual(set(reserved["obligations"].values()), {"ACCOUNTED_RESERVED"})
                self.assertEqual(reserved["read_operations"], [])
                for family in ("POSITION_SEGMENT", "SPEED_SEGMENT"):
                    for field in ("SPEED", "ACCELERATION_TIME", "DECELERATION_TIME"):
                        record = records[f"{family}_{index:02}_{field}"]
                        self.assertEqual(record["obligations"]["read"], "IMPLEMENTED")
                        self.assertEqual(record["obligations"]["write"], "IMPLEMENTED")
                        self.assertEqual(record["obligations"]["action"], "NOT_APPLICABLE")
                start = records[f"SEGMENT_START_SPEED_{index:02}_VALUE"]
                self.assertEqual(start["obligations"]["read"], "IMPLEMENTED")
                self.assertEqual(start["obligations"]["write"], "IMPLEMENTED")
                self.assertIn("SIGNED_ENCODING_UNRESOLVED", start["issues"])

    def test_stored_configuration_is_not_external_execution_qualification(self):
        result = operations.check(INVENTORY, LEDGER)
        choices = {row["id"]: row["disposition"] for row in result["named_choices"]}
        for function in ("PT_TRIGGER", "PV_TRIGGER", "SEGMENT_PIN0", "SEGMENT_PIN1", "SEGMENT_PIN2", "SEGMENT_PIN3"):
            self.assertEqual(choices["InputFunction." + function]["hardware"], "NOT_RUN")
        self.assertFalse(any(operation["kind"] == "ACTION" and
                             operation["id"].startswith("stored_") for operation in INVENTORY["operations"]))

    def test_control_settings_preserve_model_and_source_uncertainty(self):
        result = operations.check(INVENTORY, LEDGER)
        records = {row["id"]: row for row in result["records"]}
        ids = ("CONTROL_ALGORITHM", "ENCODER_RESOLUTION", "MAXIMUM_CURRENT",
               "CLOSED_LOOP_CURRENT_PERCENT", "BASE_CURRENT_PERCENT",
               "OPEN_LOOP_CURRENT_PERCENT", "LOCK_CURRENT_PERCENT", "LOCK_TIME")
        for name in ids:
            with self.subTest(record=name):
                record = records[name]
                self.assertEqual(record["obligations"]["read"], "IMPLEMENTED")
                self.assertEqual(record["obligations"]["write"], "IMPLEMENTED")
                self.assertEqual(record["obligations"]["action"], "NOT_APPLICABLE")
                self.assertIn("control_settings_read", record["read_operations"])
                self.assertIn("control_lock_delay_update" if name == "LOCK_TIME" else
                              "control_settings_update", record["write_operations"])
        self.assertIn("MODEL_APPLICABILITY", records["MAXIMUM_CURRENT"]["issues"])
        for name in ids[3:7]:
            self.assertIn("SOURCE_CONFLICT", records[name]["issues"])
        algorithms = {row["id"] for row in result["named_choices"]
                      if row["id"].startswith("ControlAlgorithm.")}
        self.assertEqual(algorithms, {"ControlAlgorithm.OPEN_LOOP", "ControlAlgorithm.ALGORITHM_1"})
        self.assertFalse(any(operation["kind"] == "ACTION" and
                             operation["id"].startswith("control_settings")
                             for operation in INVENTORY["operations"]))
        update = next(operation for operation in INVENTORY["operations"]
                      if operation["id"] == "control_settings_update")
        self.assertEqual(update["hardware"]["state"], "NOT_RUN")
        delay = next(operation for operation in INVENTORY["operations"]
                     if operation["id"] == "control_lock_delay_update")
        self.assertEqual(delay["records"], ["LOCK_TIME"])
        self.assertEqual(delay["hardware"]["state"], "PASS")
        self.assertIn("stored", delay["hardware"]["reason"])
        self.assertEqual(INVENTORY["model_availability"]["qualification"], "UNQUALIFIED")

    def test_action_choices_must_match_ledger_record(self):
        def operation(value, name):
            return next(group for group in value["operations"] if group["id"] == name)
        for choices in ([], ["AuxiliaryCommand.MISSING"], ["MotionCommandBit.STOP"],
                        ["AuxiliaryCommand.ENABLE", "AuxiliaryCommand.ENABLE"]):
            self.rejected(lambda value: operation(value, "enable").update(choices=choices))
        self.rejected(lambda value: value["operations"][0].update(choices=["AuxiliaryCommand.ENABLE"]))
        self.rejected(lambda value: operation(value, "release").update(choices=["AuxiliaryCommand.ENABLE"]))
        self.rejected(lambda value: operation(value, "enable")["records"].append("MOTION_COMMAND"))

    def test_setting_choices_are_separate_from_reads_and_actions(self):
        def update(value):
            return next(group for group in value["operations"] if group["id"] == "driver_settings_update")
        for choices in (["AuxiliaryCommand.ENABLE"], ["DefaultDirection.NORMAL"] * 2, ["DefaultDirection.MISSING"]):
            self.rejected(lambda value: update(value).update(choices=choices))
        result = operations.check(INVENTORY, LEDGER)
        records = {row["id"]: row for row in result["records"]}
        self.assertEqual(records["DEFAULT_DIRECTION"]["obligations"]["action"], "NOT_APPLICABLE")
        self.assertEqual(records["DEFAULT_DIRECTION"]["obligations"]["write"], "IMPLEMENTED")

    def test_unresolved_and_reserved_never_disappear(self):
        records = {record["id"]: record for record in operations.check(INVENTORY, LEDGER)["records"]}
        self.assertEqual(records["COLLISION_THRESHOLD_003B"]["obligations"]["read"], "UNRESOLVED_ACCESS")
        reserved = [record for record in records.values() if record["source_certainty"] == "EXPLICIT_RESERVED"]
        self.assertEqual(len(reserved), 16)
        self.assertTrue(all(record["obligations"]["write"] == "ACCOUNTED_RESERVED" for record in reserved))
        self.assertEqual(records["SUBDIVISION"]["issues"], ["SCALE_UNRESOLVED"])
        self.assertEqual(records["DRIVER_MODEL"]["source_certainty"], "DOCUMENTED_NO_RECORDED_ISSUES")
        self.assertEqual(INVENTORY["model_availability"]["qualification"], "UNQUALIFIED")

    def test_moved_evidence_without_the_json_rejected(self):
        """Wired bench 20: a report moved (archived) while the inventory still names its old path."""
        moved = next(r for o in INVENTORY["operations"] for r in o["hardware"]["evidence"]
                     if r.startswith("docs/reports/"))
        original = operations.local_file

        def after_move(reference):
            path = original(reference)
            return path.with_name(path.name + ".moved") if reference == moved else path
        with mock.patch.object(operations, "local_file", after_move):
            with self.assertRaisesRegex(ValueError, "missing hardware evidence: " + moved):
                operations.check(INVENTORY, LEDGER)
        operations.check(INVENTORY, LEDGER)  # The unmoved tree passes.

    def test_unknown_record_rejected(self):
        self.rejected(lambda value: value["operations"][1]["records"].append("UNKNOWN_REGISTER"))

    def test_no_duplicate_address_source(self):
        self.rejected(lambda value: value["operations"][1].update(address=0))
        self.rejected(lambda value: value["operations"][1]["api"].update(address=0))

    def test_duplicate_record_and_operation_rejected(self):
        self.rejected(lambda value: value["operations"][1]["records"].append("DRIVER_VERSION"))
        self.rejected(lambda value: value["operations"].append(copy.deepcopy(value["operations"][0])))

    def test_unreadable_and_unspecified_records_rejected(self):
        for name in ("MOTION_COMMAND", "COLLISION_THRESHOLD_003B", "POSITION_SEGMENT_01_RESERVED"):
            with self.subTest(name=name):
                self.rejected(lambda value: value["operations"][1]["records"].append(name))

    def test_accidental_overlap_rejected(self):
        self.rejected(lambda value: value["operations"][2]["records"].append("DRIVER_VERSION"))
        self.rejected(lambda value: value.update(shared_records=[]))
        self.rejected(lambda value: value["shared_records"].append("DRIVER_VERSION"))

    def test_future_states_cannot_claim_implementation(self):
        for column, state in (("implementation", "IMPLEMENTED"), ("cli", "REACHABLE"), ("native", "PASS"), ("hardware", "PASS")):
            with self.subTest(column=column):
                self.rejected(lambda value: value["default_disposition"].update({column: state}))

    def test_reachability_needs_real_api(self):
        self.rejected(lambda value: value["operations"][1].update(implementation="IN_PROGRESS", cli="REACHABLE"))
        self.rejected(lambda value: value["operations"][0]["api"].update(symbols=["missingDeclaration"]))
        self.rejected(lambda value: value["operations"][0]["api"].update(header="examples/common/RtuBusOwner.h"))

    def test_delivered_operations_require_producing_api(self):
        # A declared decoder or raw frame builder cannot stand in for the
        # operation that prepares, advances and publishes checked evidence.
        for operation in ("velocity_parameter_read", "homing_parameter_read",
                          "position_start_speed_write", "homing_auxiliary_write"):
            for header, symbol in (("Reads.h", "getVelocityParameters"),
                                   ("Codec.h", "buildReadRegisters")):
                with self.subTest(operation=operation, symbol=symbol):
                    def substitute(value):
                        row = next(row for row in value["operations"] if row["id"] == operation)
                        row["api"] = {"header": "include/MotorControlRS/profiles/ess_rs/" + header,
                                      "symbols": [symbol]}
                    self.rejected(substitute)

    def test_producer_declaration_cannot_replace_definition(self):
        # Change only the checker's read of the implementation. The actual
        # source and installed declaration remain intact for other tests.
        source = ROOT / "src/profiles/ess_rs/Reads.cpp"
        read_text = Path.read_text
        text = read_text(source, encoding="utf-8")
        signature = "Status prepareVelocityParameters("
        self.assertEqual(text.count(signature), 1)
        start = text.index(signature)
        end = text.index("\nStatus prepareHomingParameters(", start)
        body = text[start:end]
        declaration = body.split("{", 1)[0].rstrip() + ";\n"
        self.assertIn(signature, read_text(ROOT / "include/MotorControlRS/profiles/ess_rs/Reads.h", encoding="utf-8"))
        for replacement in (body.replace("prepareVelocityParameters", "removedVelocityParameters", 1),
                            declaration, "/*\n" + body + "\n*/\n"):
            with self.subTest(replacement=replacement.splitlines()[0]):
                inspected = []
                def missing_definition(path, *args, **kwargs):
                    if path.resolve() == source.resolve():
                        inspected.append(path)
                        return text[:start] + replacement + text[end:]
                    return read_text(path, *args, **kwargs)
                with mock.patch.object(Path, "read_text", missing_definition):
                    with self.assertRaises(ValueError):
                        operations.check(INVENTORY, LEDGER)
                self.assertTrue(inspected, "producer validation did not inspect its owning source")

    def test_velocity_read_closes_only_three_read_obligations(self):
        result = operations.check(INVENTORY, LEDGER)
        records = {row["id"]: row for row in result["records"]}
        read = next(row for row in INVENTORY["operations"] if row["id"] == "velocity_parameter_read")
        self.assertEqual(read["cli_commands"], ["velocity read"])
        self.assertEqual(read["api"]["symbols"], ["prepareVelocityParameters", "nextRead", "advanceRead", "getVelocityParameters"])
        self.assertEqual(read["hardware"]["state"], "PASS")
        for name in ("JOG_SPEED", "JOG_ACCELERATION_TIME", "JOG_DECELERATION_TIME"):
            self.assertEqual(records[name]["obligations"]["read"], "IMPLEMENTED")
            self.assertEqual(records[name]["read_operations"], ["velocity_parameter_read"])
            self.assertEqual(records[name]["write_operations"], ["velocity_parameters", "velocity_parameters_restore"])
        self.assertNotIn("velocity_parameter_reads", {gap["id"] for gap in INVENTORY["gaps"]})
        self.assertNotIn("homing_parameter_reads", {gap["id"] for gap in INVENTORY["gaps"]})
        for route in ("velocity", "velocity inspect", "velocity read extra", "read velocity"):
            self.rejected(lambda value: next(row for row in value["operations"]
                if row["id"] == "velocity_parameter_read").update(cli_commands=[route]))
        for kind in ("WRITE", "ACTION"):
            with self.assertRaisesRegex(ValueError, "invalid operation CLI prefix"):
                operations.check_cli_route("velocity read", operations.console_commands(), kind)

    def test_homing_read_closes_only_six_read_obligations(self):
        result = operations.check(INVENTORY, LEDGER)
        records = {row["id"]: row for row in result["records"]}
        read = next(row for row in INVENTORY["operations"] if row["id"] == "homing_parameter_read")
        self.assertEqual(read["cli_commands"], ["home read"])
        self.assertEqual(read["api"]["symbols"], ["prepareHomingParameters", "nextRead", "advanceRead", "getHomingParameters"])
        self.assertEqual(read["hardware"]["state"], "PASS")
        self.assertEqual(len(read["records"]), 6)
        for name in read["records"]:
            self.assertEqual(records[name]["obligations"]["read"], "IMPLEMENTED")
            self.assertEqual(records[name]["read_operations"], ["homing_parameter_read"])
        self.assertEqual(records["HOMING_AUXILIARY"]["obligations"]["write"], "IMPLEMENTED")
        self.assertEqual(records["HOMING_OFFSET"]["obligations"]["write"], "IN_PROGRESS")
        choices = {row["id"]: row for row in result["named_choices"]}
        self.assertEqual(choices["HomingMethod.COLLISION_MINUS_1"]["disposition"], operations.DEFAULT)
        self.assertEqual(choices["HomingAuxiliary.KEEP_POSITION_SET_ZERO"]["coverage_kind"], "WRITE")
        self.assertNotIn("homing_auxiliary_write", {gap["id"] for gap in INVENTORY["gaps"]})
        self.assertEqual(result["summary"]["read"].get("NOT_IMPLEMENTED", 0), 0)
        for route in ("home", "home methods", "home qualification", "home inspect", "home read extra", "read home"):
            self.rejected(lambda value: next(row for row in value["operations"]
                if row["id"] == "homing_parameter_read").update(cli_commands=[route]))
        for kind in ("WRITE", "ACTION"):
            with self.assertRaisesRegex(ValueError, "invalid operation CLI prefix"):
                operations.check_cli_route("home read", operations.console_commands(), kind)

    def test_reachability_requires_a_real_producing_route(self):
        for command in ("missing-command", "missing", "profile other identity",
                        "tuning filters start", "driver read extra",
                        "segment position 17 read", "version", "profile list",
                        "monitor", "discover inspect", "config", "status", "release",
                        "wiring", "wiring x0 unconnected"):
            with self.subTest(command=command):
                self.rejected(lambda value: value["operations"][0].update(cli_commands=[command]))
        update = lambda value: next(row for row in value["operations"] if row["id"] == "driver_settings_update")
        self.rejected(lambda value: update(value).update(cli_commands=["driver read"]))
        self.rejected(lambda value: update(value).update(cli_commands=["driver set invented garbage"]))
        self.rejected(lambda value: update(value).update(cli_commands=["driver set invented INTEGER"]))

    def test_move_routes_use_the_command_prefix_instead_of_the_reply_name(self):
        commands = operations.console_commands()
        for kind in ("WRITE", "ACTION"):
            for mode in ("relative", "absolute", "angle"):
                with self.subTest(kind=kind, mode=mode):
                    operations.check_cli_route("move " + mode, commands, kind)
                    with self.assertRaises(ValueError):
                        operations.check_cli_route("move-" + mode, commands, kind)

    def test_group_plan_only_submit_produces_motion(self):
        for kind in ("WRITE", "ACTION"):
            operations.check_cli_route("group plan submit", operations.console_commands(), kind)
            operations.check_cli_route("group move relative", operations.console_commands(), kind)
            for command in ("group plan begin", "group plan add", "group plan show", "group axis", "group reference",
                            "group plan submit extra", "group move absolute", "group invented"):
                with self.subTest(kind=kind, command=command):
                    with self.assertRaises(ValueError):
                        operations.check_cli_route(command, operations.console_commands(), kind)

    def test_only_explicit_start_speed_route_claims_its_write(self):
        result = operations.check(INVENTORY, LEDGER)
        rows = {row["id"]: row for row in result["records"]}
        self.assertEqual(rows["POSITION_START_SPEED"]["obligations"]["read"], "IMPLEMENTED")
        self.assertEqual(rows["POSITION_START_SPEED"]["obligations"]["write"], "IMPLEMENTED")
        self.assertEqual(rows["POSITION_START_SPEED"].get("gaps", []), [])
        setter = next(row for row in INVENTORY["operations"] if row["id"] == "position_start_speed_write")
        self.assertEqual(setter["cli_commands"], ["motion-profile start-speed NATIVE"])
        self.assertEqual(setter["hardware"]["state"], "PASS")
        for route in ("motion-profile restore", "driver set", "home",
                      "motion-profile inspect", "motion-profile forget", "motion-profile start-speed",
                      "motion-profile start-speed INTEGER extra", "motion-profile start-speed garbage"):
            self.rejected(lambda value: next(row for row in value["operations"]
                if row["id"] == "position_start_speed_write").update(cli_commands=[route]))
        restored = next(row for row in INVENTORY["operations"] if row["id"] == "position_profile_restore")
        self.assertNotIn("POSITION_START_SPEED", restored["records"])
        self.assertEqual(restored["cli_commands"], ["motion-profile restore"])
        self.rejected(lambda value: next(row for row in value["operations"]
            if row["id"] == "position_profile_restore").update(cli_commands=["motion-profile start-speed NATIVE"]))
        candidate = next(row for row in INVENTORY["operations"] if row["id"] == "position_profile_candidate_staging")
        self.assertEqual(set(candidate["records"]), set(restored["records"]))
        self.assertIn("owner09/11", candidate["reason"])
        self.assertNotIn("position_profile_candidate_staging", {g["id"] for g in INVENTORY["gaps"]})
        self.assertEqual(result["summary"]["named_gaps"], 4)

    def test_candidate_staging_requires_the_producing_application_route(self):
        def candidate(value):
            return next(row for row in value["operations"] if row["id"] == "position_profile_candidate_staging")
        for route in ("motion-profile restore", "motion-profile read", "motion-profile stage", "motion-profile stage INTEGER extra"):
            self.rejected(lambda value: candidate(value).update(cli_commands=[route]))
        self.rejected(lambda value: candidate(value)["records"].append("POSITION_START_SPEED"))
        self.rejected(lambda value: candidate(value)["api"].update(symbols=["parsePositionProfile"]))
        read_text = Path.read_text
        def missing_definition(path, *args, **kwargs):
            text = read_text(path, *args, **kwargs)
            if path.resolve() == (ROOT / "examples/probe_cli/ProbeApp.cpp").resolve():
                text = text.replace("Status submitProfileCandidate(", "Status missingCandidate(")
            return text
        with mock.patch.object(Path, "read_text", missing_definition):
            with self.assertRaises(ValueError): operations.check(INVENTORY, LEDGER)
        def commented_definition(path, *args, **kwargs):
            text = missing_definition(path, *args, **kwargs)
            if path.resolve() == (ROOT / "examples/probe_cli/ProbeApp.cpp").resolve():
                text += "\n/*\nMotorControlRS::Status submitProfileCandidate() { return Ok(); }\n*/\n"
            return text
        with mock.patch.object(Path, "read_text", commented_definition):
            with self.assertRaises(ValueError): operations.check(INVENTORY, LEDGER)

    def test_active_pair_requires_exact_owner_routes_and_checked_codecs(self):
        def pair(value, suffix=""):
            return next(row for row in value["operations"] if row["id"] == "position_target_pair" + suffix)
        self.rejected(lambda value: pair(value)["records"].append("POSITION_SPEED"))
        self.rejected(lambda value: pair(value)["cli_commands"].pop())
        self.rejected(lambda value: pair(value).update(cli_commands=["motion-profile restore"]))
        self.rejected(lambda value: pair(value)["api"]["symbols"].remove("parseWriteMultipleRegisters"))
        self.rejected(lambda value: pair(value, "_settle").update(kind="WRITE"))
        self.rejected(lambda value: pair(value, "_settle")["api"]["symbols"].remove("parseRegisters"))
        read_text = Path.read_text
        def missing_owner(path, *args, **kwargs):
            text = read_text(path, *args, **kwargs)
            if path.name == "ProbeApp.cpp":
                text = text.replace("copyTargetPair(", "missingTargetPair(")
            return text
        with mock.patch.object(Path, "read_text", missing_owner):
            with self.assertRaises(ValueError):
                operations.check(INVENTORY, LEDGER)

    def test_auxiliary_choices_close_only_stored_setting_coverage(self):
        result = operations.check(INVENTORY, LEDGER)
        choices = [row for row in result["named_choices"] if row["id"].startswith("HomingAuxiliary.")]
        self.assertEqual({row["value"] for row in choices}, set(range(12)))
        for row in choices:
            self.assertEqual(row["coverage_kind"], "WRITE")
            # 16 November 2026: every choice written and read back on the bench (stored setting only).
            self.assertEqual(row["disposition"], dict(implementation="IMPLEMENTED", cli="REACHABLE", native="PASS", hardware="PASS"))
        for home in INVENTORY["operations"]:
            if "prepareHome" in home.get("api", {}).get("symbols", []):
                self.assertTrue(all(not choice.startswith("HomingAuxiliary.") for choice in home.get("choices", [])))
        def setter(value):
            return next(row for row in value["operations"] if row["id"] == "homing_auxiliary_write")
        for route in ("home", "home read", "home auxiliary", "home auxiliary 7 extra", "home methods", "home qualification"):
            self.rejected(lambda value: setter(value).update(cli_commands=[route]))
        self.rejected(lambda value: setter(value).update(choices=["HomingAuxiliary.MISSING"]))

    def test_profile_snapshot_inspection_and_forget_do_not_produce_device_coverage(self):
        restored = lambda value: next(row for row in value["operations"] if row["id"] == "position_profile_restore")
        for leaf in ("inspect", "forget", "set", "restore extra"):
            with self.subTest(leaf=leaf):
                self.rejected(lambda value: restored(value).update(cli_commands=["motion-profile " + leaf]))

    def test_gap_owners_and_unlinked_source_entries_are_mandatory(self):
        self.rejected(lambda value: value.update(gaps=[]))
        for owner in ("00", "28", "29", "1", "09/28", "09/"):
            self.rejected(lambda value: value["gaps"][0].update(owner=owner))
        self.rejected(lambda value: value["gaps"][0].update(disposition="IMPLEMENTED"))
        self.rejected(lambda value: value["gaps"][0]["records"].append("invented_record"))
        self.rejected(lambda value: value["gaps"][-1].update(choices=["HomingMethod.invented"]))

    def test_decoded_read_choices_do_not_claim_setting_or_physical_effects(self):
        result = operations.check(INVENTORY, LEDGER)
        choices = {row["id"]: row for row in result["named_choices"]}
        decoded = [row for row in choices.values() if row["coverage_kind"] == "READ"]
        self.assertEqual(len(decoded), 12)
        for row in decoded:
            self.assertEqual(row["operations"], ["read_state"])
            self.assertEqual(row["disposition"], dict(implementation="IMPLEMENTED", cli="REACHABLE", native="PASS", hardware="NOT_RUN"))
            self.assertTrue(row["hardware_reason"])
        self.assertEqual(choices["DipStatusBit.SOURCE_SW1"]["disposition"], operations.DEFAULT)
        read = lambda value, name: next(row for row in value["operations"] if row["id"] == name)
        # These choices belong to real readable settings, but reading their raw
        # values cannot complete setter obligations even without a linked writer.
        self.rejected(lambda value: read(value, "read_config").update(choices=["DefaultDirection.NORMAL"]))
        self.rejected(lambda value: read(value, "read_state").update(choices=["AuxiliaryCommand.CLEAR_ALARM"]))
        self.rejected(lambda value: read(value, "read_state")["choices"].append("AlarmCode.NORMAL"))
        self.rejected(lambda value: read(value, "probe").update(choices=["AlarmCode.NORMAL"]))

    def test_no_operation_metadata_cannot_hide_a_real_action(self):
        result = operations.check(INVENTORY, LEDGER)
        choice = next(row for row in result["named_choices"] if row["id"] == "AuxiliaryCommand.INVALID")
        self.assertEqual(choice["coverage_kind"], "METADATA")
        self.assertEqual(choice["operations"], [])
        self.assertEqual(choice["disposition"], dict(implementation="NOT_APPLICABLE", cli="NOT_REACHABLE", native="NOT_APPLICABLE", hardware="NOT_APPLICABLE"))
        self.rejected(lambda value: value["non_operation_choices"][0].update(id="AuxiliaryCommand.ENABLE"))
        self.rejected(lambda value: value["non_operation_choices"][0].update(reason=""))
        self.rejected(lambda value: value["non_operation_choices"].append(copy.deepcopy(value["non_operation_choices"][0])))
        self.rejected(lambda value: next(row for row in value["operations"] if row["id"] == "enable").update(choices=["AuxiliaryCommand.INVALID"]))
        self.rejected(lambda value: value.update(non_operation_choices=[]))

    def test_missing_writable_choice_has_an_owner_even_when_register_is_linked(self):
        gap = next(row for row in INVENTORY["gaps"] if row["id"] == "position_interrupt")
        self.assertEqual(gap["owner"], "02")
        self.assertEqual(gap["choices"], ["MotionCommandBit.INTERRUPT_POSITION"])
        self.assertEqual(gap["disposition"], "PARTIAL")
        self.rejected(lambda value: value.update(gaps=[row for row in value["gaps"] if row["id"] != "position_interrupt"]))
        self.rejected(lambda value: next(row for row in value["gaps"] if row["id"] == "position_interrupt").update(choices=["MotionCommandBit.START_POSITION"]))
        self.rejected(lambda value: next(row for row in value["gaps"] if row["id"] == "position_interrupt").update(records=["DRIVER_MODEL"]))
        self.rejected(lambda value: next(row for row in value["gaps"] if row["id"] == "position_interrupt").update(kinds=["READ"]))
        self.assertEqual({gap["id"]: gap["owner"] for gap in INVENTORY["gaps"]}, {
            "homing_methods_remaining": "04", "homing_nonzero_offset": "04",
            "earlier_collision_access": "08", "position_interrupt": "02"})
        for owner in ("01", "13", "13/16", "27"):
            self.rejected(lambda value: value["gaps"][0].update(owner=owner))

    def test_crosswalk_accounts_for_non_operation_obligations(self):
        matrix = operations.coverage_matrix
        rows = matrix.crosswalk(INVENTORY)
        for suffix in ("#DipStatusBit.SOURCE_SW1", "#HomingMethod.COLLISION_MINUS_4",
                       "#POSITION_SEGMENT_16_RESERVED", "#COLLISION_CURRENT_003C",
                       "#AuxiliaryCommand.INVALID", "#host-home-qualification-install"):
            with self.subTest(suffix=suffix):
                remaining = {key: row for key, row in rows.items() if not key.endswith(suffix)}
                with self.assertRaises(ValueError):
                    matrix.check_inventory_keys(INVENTORY, remaining)

    def test_helper_table_matches_installed_surface(self):
        table = (ROOT / INVENTORY["coverage_crosswalk"]).with_name("helpers.csv")
        with table.open(encoding="utf-8", newline="") as stream:
            actual = list(csv.DictReader(stream))
        expected = [dict(header=item["header"], symbols=", ".join(item["symbols"]),
                         role=item["classification"], topics=", ".join(item.get("cli_topics", [])) or "none",
                         boundary=item["reason"]) for item in INVENTORY["public_surface"]]
        self.assertEqual(actual, expected)

    def test_read_and_probe_producers_need_the_checked_path(self):
        for name in ("probe", "bounded_discovery", "read_identity", "read_state", "read_config"):
            with self.subTest(operation=name):
                def incomplete(value):
                    op = next(row for row in value["operations"] if row["id"] == name)
                    op["api"]["symbols"].pop()
                self.rejected(incomplete)

    def test_stored_interrupt_route_keeps_broader_gap_open(self):
        operation = next(row for row in INVENTORY["operations"] if row["id"] == "position_interrupt_stored")
        self.assertEqual(operation["cli_commands"], ["position interrupt ORIGINAL_ID"])
        self.assertEqual(operation["hardware"]["state"], "PASS")
        for route in ("position", "position interrupt", "position interrupt ORIGINAL_ID extra",
                      "position interrupt TARGET", "stop normal", "move relative", "profile position"):
            self.rejected(lambda value: next(row for row in value["operations"]
                if row["id"] == "position_interrupt_stored").update(cli_commands=[route]))
        self.rejected(lambda value: next(row for row in value["operations"]
            if row["id"] == "position_interrupt_stored")["api"].update(symbols=["buildStartPosition"]))
        self.rejected(lambda value: next(row for row in value["gaps"]
            if row["id"] == "position_interrupt").update(disposition="NOT_IMPLEMENTED"))

    def test_helpers_have_explicit_roles_without_device_credit(self):
        surface = INVENTORY["public_surface"]
        conversion = next(row for row in surface if "convertDisplacement" in row["symbols"])
        self.assertEqual(conversion["classification"], "CONVERSION")
        codec = next(row for row in surface if "buildWriteSingleRegister" in row["symbols"])
        self.assertEqual(codec["classification"], "CODEC")
        self.rejected(lambda value: value["public_surface"].pop())
        self.rejected(lambda value: value["public_surface"][0]["symbols"].append("inventedFunction"))
        self.rejected(lambda value: value["public_surface"].append(copy.deepcopy(value["public_surface"][0])))
        self.rejected(lambda value: value["public_surface"][0].update(classification="SUPPORTED"))
        self.rejected(lambda value: value["public_surface"][0].update(cli_topics=["invented-command"]))
        self.rejected(lambda value: value["public_surface"][0].update(cli_topics=["invented_no_handler"]))

    def test_unclassified_common_and_ess_functions_fail_and_other_profiles_are_independent(self):
        public = ROOT / "include/MotorControlRS"
        read_text = Path.read_text
        for header, owned in (("Units.h", True), ("profiles/ess_rs/Codec.h", True),
                              ("profiles/lichuan_lc57bk_rs485/Codec.h", False),
                              ("profiles/lichuan_tl57_rs485/Codec.h", False)):
            with self.subTest(header=header):
                def with_declaration(path, *args, **kwargs):
                    source = read_text(path, *args, **kwargs)
                    if path == public / header:
                        return source + "\nbool unclassifiedPublicFunction() noexcept;\n"
                    return source

                with mock.patch.object(Path, "read_text", with_declaration):
                    if owned:
                        with self.assertRaisesRegex(ValueError, "unclassifiedPublicFunction"):
                            operations.check(INVENTORY, LEDGER)
                    else:
                        self.assertTrue((public / header).is_file())
                        operations.check(INVENTORY, LEDGER)

    def test_evidence_needs_file_and_explicit_reason(self):
        self.rejected(lambda value: value["operations"][0]["hardware"].update(evidence=[]))
        self.rejected(lambda value: value["operations"][0]["native"].update(evidence=["missing.cpp"]))
        self.rejected(lambda value: value["operations"][0]["hardware"].update(state="NOT_APPLICABLE"))
        self.rejected(lambda value: value["operations"][0]["native"].update(evidence=["../FieldCore-node/AGENTS.md"]))

    def test_documented_model_is_not_qualified_hardware(self):
        self.rejected(lambda value: value["model_availability"].update(qualification="QUALIFIED"))
        self.assertEqual(INVENTORY["model_availability"]["exact_model"], "ESS23-RS20")
        self.rejected(lambda value: value["model_availability"].update(exact_model="UNREVIEWED_MODEL"))


if __name__ == "__main__":
    unittest.main()
