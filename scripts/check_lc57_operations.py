#!/usr/bin/env python3
"""Check the LC57BK native operation inventory and initial host wire policy."""

import json
from itertools import product
from pathlib import Path
import re
import sys

from _lichuan_reference_tools import (
    check_citations, check_fields, check_issue_ids, check_sources, has_text, read_ledger, review_issue_ids,
)
from _lichuan_sources import ORIGINALS
from _profile_surface import public_functions, source_text
from prepare_lichuan_references import PREFIX, check_published_vectors, check_registers


ROOT = Path(__file__).resolve().parents[1]
LEDGER = ROOT / "docs/reference" / f"{PREFIX}_operations.json"
REVIEW = "13_lichuan_lc57bk_rs485.md"
SEGMENTS = range(0x2600, 0x2640, 8)
PUBLIC = ROOT / "include/MotorControlRS/profiles" / PREFIX

# These are distinct wire contracts. A parser from a different function or a
# catalogue lookup cannot implement a read, write or exception disposition.
CODEC_OPERATIONS = {
    "read_words": "validateReadRegistersRequest buildReadRegisters validateReadResponseExpected parseRegisters",
    "write_word": "validateWriteSingleRegisterRequest buildWriteSingleRegister parseWriteSingleRegister",
    "write_words": "validateWriteMultipleRegistersRequest buildWriteMultipleRegisters parseWriteMultipleRegisters",
    "exception_codes": "isDocumentedRejection",
}
HOST_HELPERS = {"crc": "calcCrc16", "position_words": "joinPositionWords",
                "register_catalogue": "registerCount registerAt findRegister"}
READ_SURFACE = {
    "read_sequence": ("readCapabilities validateReadBinding sameReadBinding prepareRead nextRead advanceRead",
                      ["configuration", "rejectionAndDeadlines", "capabilities"]),
    "read_config": ("getConfig", ["configuration"]),
    "read_state": ("getState encoderIndexCandidate positionCompletion homeComplete", ["configuration", "statusAndVariant"]),
    "read_segment": ("getSegment", ["positionProfiles"]),
    "read_jog": ("getVelocityParameters", ["positionProfiles"]),
    "read_home": ("getHomingParameters", ["positionProfiles"]),
    "stationary": ("stationaryEvidence", ["statusAndVariant"]),
}
READ_OPERATIONS = {
    "default_enable": ("PARTIAL", "read_config", "lc57 read config [address]", "typedReadConsoleParity"),
    **dict.fromkeys(("feedback_position",),
                    ("PARTIAL", "read_state", "lc57 read state [address]", "typedReadQualifications")),
    **dict.fromkeys(("status", "command_position", "speed_feedback"),
                    ("IMPLEMENTED", "read_state", "lc57 read state [address]", "typedReadQualifications")),
    "stationary": ("IMPLEMENTED", "stationary", "lc57 qualify ADDRESS stationary set|clear", "typedReadQualifications"),
}
ACTION_SURFACE = {
    "action_sequence": ("actionCapabilities nextAction advanceAction", ["policies", "stopEvidence", "correlationAndCancellation"]),
    "emergency_stop": ("prepareStop", ["policies"]),
    "alarm_reset": ("prepareAlarmReset", ["resetSequence"]),
    "zero_position": ("prepareClearPosition", ["positionZero"]),
}
ACTION_OPERATIONS = {
    "emergency_stop": ("lc57 stop emergency [address]", "actionParity"),
    "alarm_reset": ("lc57 alarm reset [allow-enable-change] [address]", "resetAndZeroRoutes"),
    "zero_position": ("lc57 position zero [address]", "resetAndZeroRoutes"),
}
POSITION_SURFACE = {
    "position_sequence": ("nextMove advanceMove", ["nativePlan", "uncertaintyAndCancellation", "qualifiedCompletion"]),
    "position_native": ("prepareNativeMove", ["nativePlan", "preparationGuards"]),
    "position_common": ("prepareMove", ["exactTargets", "endpointEvidence"]),
}
POSITION_NATIVE_SYNTAX = ("lc57 position native SLOT abs|rel VALUE RPM ACCEL_MS DECEL_MS MAX_RPM MIN_RAMP_MS "
                          "ack|observe triggers-inhibited [inputs MASK VALUE] [ADDRESS]")
POSITION_COMMON_SYNTAX = ("lc57 position common SLOT abs|cmd|angle VALUE UNIT FRAME RPM ACCEL_MS DECEL_MS "
                          "MAX_RPM MIN_RAMP_MS SUBDIV SCALE qualified triggers-inhibited [KEY=VALUE...] [ADDRESS]")
POSITION_OPERATIONS = {
    "position_rearm": ("IMPLEMENTED", "position_native", POSITION_NATIVE_SYNTAX, "nativePositionParity"),
    "position_target": ("PARTIAL", "position_common", POSITION_COMMON_SYNTAX, "commonPositionRoute"),
}
VELOCITY_SURFACE = {
    "velocity_sequence": ("nextVelocity advanceVelocity serviceVelocity rebindVelocityStop ownedJog",
                          ["nativeJogFrames", "jogUncertainty", "jogDeadlinesAndRebind"]),
    "velocity_native": ("prepareNativeVelocity", ["nativeJogFrames", "jogGuards"]),
    "velocity_common": ("prepareVelocity", ["commonVelocityMapping"]),
}
VELOCITY_ACTION_SURFACE = {
    "jog_stop": ("prepareJogStop", ["pausedJog"]),
    "pause": ("preparePause", ["pausedJog"]),
}
JOG_NATIVE_SYNTAX = ("lc57 jog native pos|neg SPEED_WORD ACCEL_MS DECEL_MS DURATION_MS MAX_WORD MIN_RAMP_MS "
                     "triggers-inhibited [inputs MASK VALUE] [ADDRESS]")
VELOCITY_OPERATIONS = {
    "jog_profile": ("PARTIAL", "velocity_native", JOG_NATIVE_SYNTAX, "jogConsoleParity"),
    "jog_start": ("IMPLEMENTED", "velocity_native", JOG_NATIVE_SYNTAX, "jogConsoleParity"),
    "jog_stop": ("IMPLEMENTED", "jog_stop", "lc57 stop normal [address]", "jogPauseAndInterrupt"),
    "pause": ("PARTIAL", "pause", "lc57 pause [address]", "jogPauseAndInterrupt"),
}
SEGMENT_SURFACE = {
    "segment_candidate": ("validSegment segmentAddress encodeSegment decodeSegment", ["storedRecords"]),
    "segment_start": ("prepareStoredSegment", ["storedStartParity", "storedStop"]),
    "segment_speed": ("prepareSegmentSpeed", ["segmentSpeedParity"]),
}
SETTINGS_SURFACE = {
    "settings_sequence": ("nextSettings advanceSettings", ["settingsPartialEvidence"]),
    "segment_settings": ("prepareSegmentSettings", ["segmentSettingsParity"]),
    "segment_input_settings": ("prepareSegmentInputSettings", ["inputSettingsParity"]),
}
SEGMENT_SET_SYNTAX = ("lc57 segment set SLOT abs|rel TARGET RPM ACCEL_MS DECEL_MS DELAY_MS SUCCESSOR "
                      "triggers-inhibited [inputs MASK VALUE] [ADDRESS]")
SEGMENT_INPUT_SYNTAX = ("lc57 segment input DI1|DI2|DI3|DI4 trigger|cmd0|cmd1|cmd2 PRIOR "
                        "triggers-inhibited [inputs MASK VALUE] [ADDRESS]")
SEGMENT_START_SYNTAX = ("lc57 segment start SLOT MAX_RPM MIN_RAMP_MS ack|observe triggers-inhibited "
                        "[inputs MASK VALUE] [ADDRESS]")
SEGMENT_SPEED_SYNTAX = ("lc57 segment speed SLOT pos|neg DURATION_MS MAX_RPM ack triggers-inhibited "
                        "[inputs MASK VALUE] [ADDRESS]")
SEGMENT_TEST = "test/lc57_segments_test.cpp"
SETTINGS_TEST = "test/lc57_settings_test.cpp"
SEGMENT_OPERATIONS = {
    **dict.fromkeys(("segment_records", "segment_position_mode"),
                    ("PARTIAL", "segment_settings", SEGMENT_SET_SYNTAX, "segmentSettingsParity", SETTINGS_TEST)),
    "segment_successor": ("IMPLEMENTED", "segment_settings", SEGMENT_SET_SYNTAX, "segmentSettingsParity", SETTINGS_TEST),
    "segment_start": ("PARTIAL", "segment_start", SEGMENT_START_SYNTAX, "storedStartParity", SEGMENT_TEST),
    **dict.fromkeys(("speed_segment_positive", "speed_segment_negative"),
                    ("PARTIAL", "segment_speed", SEGMENT_SPEED_SYNTAX, "segmentSpeedParity", SEGMENT_TEST)),
    "input_functions": ("PARTIAL", "segment_input_settings", SEGMENT_INPUT_SYNTAX, "inputSettingsParity", SETTINGS_TEST),
}
HOME_TEST = "test/lc57_homing_test.cpp"
HOME_SURFACE = {
    "home_method": ("homeMethodInfo", ["methodAdmission"]),
    "home_setup": ("decodeHomingParameters buildHomingParameters", ["homingFrame", "typedHomeRead"]),
    "home_sequence": ("prepareHome nextHome advanceHome", ["methodAdmission", "homeParity", "observationBudget",
                                                           "partialAndTimeout", "fixtureAndStop"]),
}
HOME_SCOPE = "fixture-qualified triggers-inhibited MASK LEVELS NO_MASK [origin DIx] [limit DIx] [index] [ADDRESS]"
HOME_PARAMETERS = "METHOD POSITION HIGH_RPM LOW_RPM ACCEL_MS DECEL_MS"
HOME_STAGE_SYNTAX = f"lc57 home stage {HOME_PARAMETERS} {HOME_SCOPE}"
HOME_START_SYNTAX = f"lc57 home ack|detect {HOME_PARAMETERS} [DETECT_MS] {HOME_SCOPE}"
HOME_OPERATIONS = {
    "home_method": ("PARTIAL", "home_method", HOME_STAGE_SYNTAX, "homeParity", HOME_TEST),
    "home_parameters": ("PARTIAL", "home_setup", HOME_STAGE_SYNTAX, "homeParity", HOME_TEST),
    "home_start": ("PARTIAL", "home_sequence", HOME_START_SYNTAX, "homeParity", HOME_TEST),
}
MOTOR_SETTING_TEST = "test/lc57_motor_settings_test.cpp"
MOTOR_SETTING_SURFACE = {
    "native_setting_sequence": ("nativeSettingInfo prepareNativeSetting getNativeSetting",
                                ["motorDescriptors", "motorSettingParity", "commissioningGuards", "coordinateUncertainty"]),
}
NATIVE_SET = ("lc57 settings set FIELD VALUE triggers-inhibited MASK LEVELS "
              "[commissioning] [encoder-calibrated] [prior RAW] [ADDRESS]")
MOTOR_SETTING_OPERATIONS = {
    name: ("IMPLEMENTED", "native_setting_sequence", NATIVE_SET, "motorSettingParity", MOTOR_SETTING_TEST)
    for name in ("half_current", "motor_identification", "direction_level", "subdivision",
                 "motor_currents", "encoder_lines", "loop_mode")
}
TUNING_TEST = "test/lc57_tuning_test.cpp"
TUNING_OPERATIONS = {
    name: ("IMPLEMENTED", "native_setting_sequence", NATIVE_SET, "tuningParity", TUNING_TEST)
    for name in ("loop_gains", "fir_filter", "vibration", "arrival_threshold")
}
IO_TEST = "test/lc57_io_test.cpp"
IO_SET = ("lc57 settings set FIELD VALUE triggers-inhibited MASK LEVELS "
          "[input-wiring] [output DOx no|nc LOAD] [prior RAW] [ADDRESS]")
IO_OPERATIONS = {
    **{name: ("IMPLEMENTED", "native_setting_sequence", IO_SET, "ioParity", IO_TEST)
       for name in ("input_polarity", "output_polarity", "input_filters", "output_functions", "output_extension")},
    "input_functions": ("IMPLEMENTED", "native_setting_sequence", IO_SET, "ioParity", IO_TEST),
    **{name: ("PARTIAL", "native_setting_sequence", "lc57 settings read FIELD [ADDRESS]", "terminalStates", IO_TEST)
       for name in ("input_states", "output_states")},
}
PROTECTION_TEST = "test/lc57_protection_test.cpp"
PROTECTION_SET = ("lc57 settings set FIELD VALUE triggers-inhibited MASK LEVELS [commissioning] "
                  "[output DOx no|nc LOAD] [future-home METHOD NO_MASK] [home-origin DIx] "
                  "[home-limit DIx] [home-index] [prior RAW] [ADDRESS]")
PROTECTION_OPERATIONS = {
    **{name: ("IMPLEMENTED", "native_setting_sequence", PROTECTION_SET, "protectionParity", PROTECTION_TEST)
       for name in ("home_timeout", "stop_times", "clear_alarm_on_enable")},
    "power_on_home": ("IMPLEMENTED", "native_setting_sequence", PROTECTION_SET, "futureHomeAdmission", PROTECTION_TEST),
    "brake_delays": ("IMPLEMENTED", "native_setting_sequence", PROTECTION_SET, "brakeScope", PROTECTION_TEST),
    "fault_detection": ("PARTIAL", "native_setting_sequence", PROTECTION_SET, "protectionParity", PROTECTION_TEST),
    "following_error": ("PARTIAL", "native_setting_sequence", PROTECTION_SET, "deviationGuards", PROTECTION_TEST),
}
PERSISTENCE_TEST = "test/lc57_persistence_test.cpp"
COMMUNICATION_TEST = "test/lc57_communication_test.cpp"
COMMISSIONING_SURFACE = {
    "persistence_sequence": ("preparePersistence", ["persistenceFrames", "persistenceParity", "persistenceAdmission", "restorePartialEvidence"]),
    "address_change": ("prepareAddressChange", ["addressTiming", "addressParity", "addressGuards", "unknownActivation"]),
}
ADDRESS_SYNTAX = ("lc57 settings address NEW BAUD CHECK_DELAY_MS BUDGET_MS software-dip endpoint-vacant "
                  "route-back triggers-inhibited MASK LEVELS OLD")
SAVE_SYNTAX = "lc57 settings save effects-qualified triggers-inhibited MASK LEVELS [ADDRESS]"
RESTORE_SYNTAX = ("lc57 settings factory-restore effects-qualified isolated restart-controlled route-back backup TOKEN "
                  "triggers-inhibited MASK LEVELS [ADDRESS]")
COMMISSIONING_OPERATIONS = {
    "software_address": ("PARTIAL", "address_change", ADDRESS_SYNTAX, "addressParity", COMMUNICATION_TEST),
    "save": ("PARTIAL", "persistence_sequence", SAVE_SYNTAX, "persistenceParity", PERSISTENCE_TEST),
    "factory_restore": ("PARTIAL", "persistence_sequence", RESTORE_SYNTAX, "persistenceParity", PERSISTENCE_TEST),
}
SCAN_OPERATIONS = {
    "scan": ("IMPLEMENTED", "probe", "discover profile lichuan_lc57bk_rs485 [bounds...]", "lcScanParity", "test/lc57_scan_test.cpp"),
}
OPERATION_ROUTES = READ_OPERATIONS | POSITION_OPERATIONS | VELOCITY_OPERATIONS
TYPED_SURFACES = (READ_SURFACE | ACTION_SURFACE | POSITION_SURFACE | VELOCITY_SURFACE |
                  VELOCITY_ACTION_SURFACE | SEGMENT_SURFACE | SETTINGS_SURFACE | HOME_SURFACE | MOTOR_SETTING_SURFACE |
                  COMMISSIONING_SURFACE)


def check_public_surface(surface):
    groups = {**CODEC_OPERATIONS, **HOST_HELPERS, "probe": "probeCapabilities prepareProbe checkProbe",
              **{name: fields[0] for name, fields in TYPED_SURFACES.items()}}
    check_fields(surface, groups.keys(), set(), "LC57BK public surface")
    declared = {(path.relative_to(PUBLIC).as_posix(), symbol)
                for path in PUBLIC.rglob("*.h") for symbol in public_functions(path)}
    classified = set()
    tests = {}
    for name, symbols in groups.items():
        entry = surface[name]
        check_fields(entry, {"header", "symbols", "test", "cases"}, set(), name)
        header, test = {
            "probe": ("Discovery.h", "test/lc57_discovery_test.cpp"),
            "register_catalogue": ("Registers.h", "test/lc57_registers_test.cpp"),
        }.get(name, ("Codec.h", "test/lc57_codec_test.cpp"))
        if name in READ_SURFACE:
            header, test = "Reads.h", "test/lc57_reads_test.cpp"
        if name in ACTION_SURFACE:
            header, test = "Actions.h", "test/lc57_actions_test.cpp"
        if name in POSITION_SURFACE:
            header, test = "Position.h", "test/lc57_position_test.cpp"
        if name in VELOCITY_SURFACE:
            header, test = "Velocity.h", "test/lc57_velocity_test.cpp"
        if name in VELOCITY_ACTION_SURFACE:
            header, test = "Actions.h", "test/lc57_velocity_test.cpp"
        if name in SEGMENT_SURFACE:
            header = {"segment_candidate": "Segments.h", "segment_start": "Position.h", "segment_speed": "Velocity.h"}[name]
            test = SEGMENT_TEST
        if name in SETTINGS_SURFACE:
            header, test = "Settings.h", SETTINGS_TEST
        if name in HOME_SURFACE:
            header, test = "Homing.h", HOME_TEST
        if name in MOTOR_SETTING_SURFACE:
            header, test = "NativeSettings.h", MOTOR_SETTING_TEST
        if name == "persistence_sequence":
            header, test = "Persistence.h", PERSISTENCE_TEST
        if name == "address_change":
            header, test = "Communication.h", COMMUNICATION_TEST
        expected = symbols.split()
        if (entry["header"] != header or not isinstance(entry["symbols"], list)
                or sorted(entry["symbols"]) != sorted(expected)):
            raise ValueError(f"{name}: wrong producing LC57BK API")
        classified.update((header, symbol) for symbol in expected)
        cases = entry["cases"]
        if (entry["test"] != test or not isinstance(cases, list) or not cases
                or not all(isinstance(case, str) and re.fullmatch(r"[a-zA-Z_]\w*", case) for case in cases)
                or len(cases) != len(set(cases))):
            raise ValueError(f"{name}: missing or invalid native test evidence")
        required = TYPED_SURFACES.get(name)
        if required and cases != required[1]:
            raise ValueError(f"{name}: missing required operation evidence")
        if test not in tests:
            tests[test] = source_text(ROOT / test)
        source = tests[test]
        main = source.partition("int main()")[2]
        bodies = []
        for case in cases:
            body = re.search(rf"^(?:void|int) {case}\(\)\s*\{{(.*?)^\}}", source, re.MULTILINE | re.DOTALL)
            if not body or (case != "main" and not re.search(rf"\b{case}\(\);", main)):
                raise ValueError(f"{name}: no executed native test case {case} in {test}")
            bodies.append(body.group(1))
        if not any(re.search(rf"\b{symbol}\s*\(", body) for symbol in expected for body in bodies):
            raise ValueError(f"{name}: cited cases do not exercise the named public API")
    if classified != declared:
        raise ValueError(f"unclassified or missing LC57BK public functions: {sorted(classified ^ declared)}")

# Parameter rows alone miss terminal choices, prose-only actions, and commands
# sharing a single register. Keep those reviewed denominators explicit.
NATIVE_CHOICES = {
    **dict.fromkeys(("motor_identification", "direction_level", "default_enable", "loop_mode",
                     "power_on_home", "clear_alarm_on_enable", "output_polarity",
                     "output_states", "output_extension"), (0, 1)),
    **dict.fromkeys(("input_polarity", "input_states"), range(4)),
    **dict.fromkeys(("external_segment_select", "segment_records", "segment_successor"), range(8)),
    "home_method": set(range(4, 20)),
    "input_functions": {*range(32, 43), 44, 45},
    "output_functions": {1, 2, 4, 8, 16, 17, 18, 19},
    "fault_detection": {0, 1, 3, 7, 13, 14},
    "status": set(range(6)),
    "exception_codes": (2, 3, 4), "fault_led": ("steady_or_1", 2, 3, 4, 7, 8, 9, 10),
    "position_n": (0, 0x80), "start_position_n": (0x18,), "segment_position_mode": (7, 15),
    "segment_start": range(0x10, 0x18), "position_rearm": (0,), "jog_stop": (0,),
    "jog_start": (0x38, 0x58), "speed_segment_positive": range(0x30, 0x38),
    "speed_segment_negative": range(0x50, 0x58), "pause": (0x80,), "emergency_stop": (0x40,),
    "home_start": (0x20,), "zero_position": (0x21,), "save": (1,), "factory_restore": (1,),
    "dip_address": {"/".join(states) for states in product(("ON", "OFF"), repeat=3)},
    "dip_baud": {"/".join(states) for states in product(("ON", "OFF"), repeat=2)},
}
ADDITIONAL_OPERATIONS = {
    "probe", "scan", "identity", "read_words", "write_word", "write_words", "half_current",
    "enable_release", "loop_gains", "subdivision", "motor_currents", "encoder_lines", "fir_filter",
    "home_timeout", "following_error", "vibration", "arrival_threshold", "brake_delays",
    "alarm_reset", "input_filters", "external_input_events", "command_position", "feedback_position",
    "speed_feedback", "stationary", "digital_no_function", "automatic_path", "position_target",
    "jog_profile", "indefinite_jog", "stop_times", "resume", "home_parameters", "software_address",
    "software_baud", "manual_fault_recovery", "common_stop_modes", "torque_control",
}


def word(number):
    return type(number) is int and 0 <= number <= 0xFFFF


def words(values, label):
    if not isinstance(values, list) or not all(word(n) for n in values) or len(values) != len(set(values)):
        raise ValueError(f"{label}: expected distinct 16-bit integers")
    return set(values)


def windows(values, label):
    if not isinstance(values, list) or not values:
        raise ValueError(f"{label}: missing windows")
    result = set()
    for window in values:
        if not isinstance(window, list) or len(window) != 2 or not all(word(n) for n in window):
            raise ValueError(f"{label}: invalid start/count")
        start, count = window
        if count == 0 or start + count > 0x10000 or (start, count) in result:
            raise ValueError(f"{label}: empty, overflowing or duplicate window")
        result.add((start, count))
    return result


def check_policy(policy, rows, vectors):
    required = {
        "unicast", "functions", "word_order", "pair_starts", "fc03_windows", "fc03_example_windows",
        "fc06_settings", "fc06_actions", "fc06_commissioning", "guarded_writes",
        "fc10_example_windows", "fc10_table_windows", "max_tx_bytes", "max_rx_bytes",
    }
    check_fields(policy, required, set(), "wire policy")
    if (words(policy["functions"], "function codes") != {3, 6, 16} or policy["unicast"] != [1, 247]
            or not all(word(n) for n in policy["unicast"]) or policy["word_order"] != "low_word_first"):
        raise ValueError("invalid LC57BK function codes, unicast range or position word order")

    addresses = {r["address"] for r in rows}
    writable = {r["address"] for r in rows if r["access"] == "RW"}
    pairs = words(policy["pair_starts"], "pairs")
    if pairs != {0x0312, 0x0314, 0x2404, 0x240D, *(start + 1 for start in SEGMENTS)}:
        raise ValueError("position pair map differs from the parameter tables")
    halves = pairs | {low + 1 for low in pairs}
    guarded = words(policy["guarded_writes"], "guarded writes")
    if guarded != set(range(0x2403, 0x2409)):
        raise ValueError("LC-D02 must guard the complete Position N setup")

    # LC-USER pp8,11 and 15–16 distinguish explicit commands from scalar settings.
    commands = {0x0008: {0, 1}, 0x03F0: {1}, 0x03F1: {1},
                0x2402: {0, *range(0x10, 0x18), 0x20, 0x21, *range(0x30, 0x39),
                         0x40, *range(0x50, 0x59), 0x80}}
    actions = {}
    for entry in policy["fc06_actions"]:
        check_fields(entry, {"address", "values"}, set(), "FC06 action")
        address = entry["address"]
        if not word(address) or address in actions:
            raise ValueError("invalid or duplicate explicit action address")
        actions[address] = words(entry["values"], "action values")
    if actions != commands or words(policy["fc06_commissioning"], "commissioning") != {0x0036}:
        raise ValueError("unreviewed or missing explicit action/commissioning operation")
    settings = words(policy["fc06_settings"], "FC06 settings")
    # These scalar settings were reviewed against LC-USER pp6–10. An RW
    # annotation on another row cannot add it to ordinary FC06 access.
    scalars = {2, 3, 6, 7, *range(0x0009, 0x0018), *range(0x0019, 0x0029),
               0x002F, 0x0030, 0x0300, 0x2400, *range(0x2409, 0x240D), *range(0x240F, 0x2415)}
    for base in SEGMENTS:
        scalars.update(base + offset for offset in (0, 3, 4, 5, 6))
    if settings != scalars or not settings <= writable - guarded - halves - actions.keys() - {0x0036}:
        raise ValueError("FC06 scalar coverage differs from the reviewed unpaired settings")

    # Identify literal request shapes independently from the example/table classification.
    literals = {3: set(), 16: set()}
    for v in vectors:
        if v["shape"] in ("fc03_request", "fc10_request") and v["crc_matches"]:
            frame = bytes.fromhex(v["published_hex"])
            literals[frame[1]].add((int.from_bytes(frame[2:4], "big"), int.from_bytes(frame[4:6], "big")))
    reads = windows(policy["fc03_windows"], "FC03")
    # Keep adjacent concerns (e.g. status, output control, jog and home)
    # in their separate reviewed blocks. Physical contiguity is insufficient.
    read_groups = {
        (0x0010, 1), (0x0002, 2), (0x0006, 18), (0x0019, 16), (0x002F, 2),
        (0x0036, 1), (0x0300, 1), (0x030B, 1), (0x030D, 1), (0x0312, 4),
        (0x0317, 1), (0x0319, 1), (0x2400, 1), (0x2401, 1), (0x2403, 1),
        (0x2409, 3), (0x240C, 7), (0x2413, 2),
    }
    if reads != read_groups | {(start, 7) for start in SEGMENTS}:
        raise ValueError("FC03 windows differ from the separately reviewed read groups")
    examples = windows(policy["fc10_example_windows"], "FC10 examples")
    if windows(policy["fc03_example_windows"], "FC03 examples") != literals[3] or examples != literals[16]:
        raise ValueError("literal window classifications differ from the published frames")
    for start, count in literals[3] | {(0x0010, 1)}:
        if not any(base <= start and start + count <= base + size for base, size in reads):
            raise ValueError("documented FC03 request or minimal probe missing from the read policy")
    table_writes = windows(policy["fc10_table_windows"], "FC10 table")
    writes = examples | table_writes
    segment_writes = {(base + offset, size) for base in SEGMENTS for offset, size in ((0, 6), (0, 7), (1, 2))}
    if examples & table_writes or writes != segment_writes | {(0x2409, 3), (0x240C, 7), (0x240D, 2)}:
        raise ValueError("FC10 window crosses a reviewed jog, home, pair or segment boundary")
    for start, count in reads | writes:
        covered = set(range(start, start + count))
        if not covered <= addresses or start - 1 in pairs or start + count - 1 in pairs:
            raise ValueError("window includes a hole or partial pair")
        if (start, count) in writes and not covered <= writable - guarded - actions.keys() - {0x0036}:
            raise ValueError("FC10 includes an ineligible word")
        if (start, count) in reads and covered & ({0x2402, 0x03F0, 0x03F1} | (guarded - {0x2403})):
            raise ValueError("FC03 includes an unreviewed trigger or disputed setup word")
    tx = 9 + 2 * max(count for _, count in writes)
    rx = 5 + 2 * max(count for _, count in reads)
    if (not word(policy["max_tx_bytes"]) or not word(policy["max_rx_bytes"])
            or (tx, rx) != (policy["max_tx_bytes"], policy["max_rx_bytes"]) or (tx, rx) != (23, 41)):
        raise ValueError("host frame bounds differ from the reviewed policy")


def check(ledger):
    """Validate an operation ledger against the preserved LC57BK sources."""
    manifest = read_ledger(PREFIX, "sources")
    by_id = check_sources(manifest["references"], ORIGINALS[PREFIX])
    issues = review_issue_ids(REVIEW, "LC")
    registers = read_ledger(PREFIX, "registers")
    check_registers(registers, by_id, issues)
    vectors = read_ledger(PREFIX, "vectors")["vectors"]
    check_published_vectors(vectors, by_id)

    check_fields(ledger, {"schema_version", "profile", "sources", "defaults", "issue_ids",
                         "wire_policy", "wire_basis", "operations", "issue_dispositions", "public_surface"}, set(), "ledger")
    if type(ledger["schema_version"]) is not int or ledger["schema_version"] != 1:
        raise ValueError("unknown LC57BK operation ledger schema")
    expected_sources = {name: f"{PREFIX}_{name}.json" for name in ("registers", "vectors", "models")}
    expected_sources.update(manifest=f"{PREFIX}_sources.json", review=REVIEW)
    if ledger["sources"] != expected_sources:
        raise ValueError("operation ledger must reference the reviewed family sources")
    check_issue_ids(ledger["issue_ids"], issues)
    if set(ledger["issue_ids"]) != issues or issues != {f"LC-D{n:02}" for n in range(1, 20)}:
        raise ValueError("LC-D01..LC-D19 must have dispositions")
    dispositions = ledger["issue_dispositions"]
    if not isinstance(dispositions, dict) or set(dispositions) != issues or not all(has_text(v) for v in dispositions.values()):
        raise ValueError("each LC issue needs an explicit disposition")
    profile = ledger["profile"]
    models = read_ledger(PREFIX, "models")["models"]
    check_fields(profile, {"id", "namespace", "revision", "models", "listing_candidates", "release_support"},
                 set(), "profile")
    if (profile["id"] != PREFIX or profile["namespace"] != "MotorControlRS::Lichuan_LC57BK_RS485"
            or profile["release_support"] is not False or not all(has_text(profile[key]) for key in ("models", "revision"))
            or sorted(profile["listing_candidates"]) != sorted(model["model"] for model in models)):
        raise ValueError("profile namespace, revision, listing variants or release scope differs")
    defaults = ledger["defaults"]
    coverage = {"implementation": "NOT_IMPLEMENTED", "native": "NOT_TESTED", "hardware": "NOT_TESTED",
                "api": None, "cli": None, "fixture": None}
    descriptions = {"source_fields", "access_contract", "persistence", "transaction", "units", "timing", "verification"}
    check_fields(defaults, descriptions | coverage.keys(), set(), "defaults")
    for field, value in coverage.items():
        if defaults[field] != value:
            raise ValueError(f"future operations cannot inherit {field} coverage")
    check_public_surface(ledger["public_surface"])
    check_fields(ledger["wire_basis"], {"fc03", "fc06", "fc10", "exceptions", "evidence"}, set(), "wire basis")
    if not all(has_text(defaults[k]) for k in descriptions) or not all(map(has_text, ledger["wire_basis"].values())):
        raise ValueError("missing coverage default or policy basis")

    register_pages = {r["address"]: {(r["source"], p) for p in r["pdf_pages"]} for r in registers["registers"]}
    operations = {}
    covered = set()
    linked_issues = set()
    for op in ledger["operations"]:
        check_fields(op, {"id", "label", "addresses", "sources", "access", "effects", "prerequisites",
                         "completion", "stage", "documentation", "availability", "issue_ids"},
                     {"choices"} | coverage.keys(), "operation")
        name = op["id"]
        if not isinstance(name, str) or not re.fullmatch(r"[a-z][a-z0-9_]*", name) or name in operations:
            raise ValueError(f"invalid or duplicate operation ID: {name}")
        operations[name] = op
        for field in ("label", "effects", "prerequisites", "completion", "stage"):
            if not has_text(op[field]):
                raise ValueError(f"{name}: missing {field}")
        if (op["documentation"] not in ("DOCUMENTED", "AMBIGUOUS", "CONFLICTING", "NOT_DOCUMENTED")
                or op["availability"] not in ("DOCUMENTED", "CONDITIONAL", "EXTERNAL_ONLY", "UNKNOWN")
                or op["access"] not in ("READ_WRITE", "READ", "ACTION", "EXTERNAL", "UNAVAILABLE")):
            raise ValueError(f"{name}: invalid documentation, availability or access disposition")
        if op["stage"] not in {"02", "02b", "03", "04", "05", "06", "07", "08", "09a", "09b",
                               "09c", "09d", "10", "11", "12A", "12B"}:
            raise ValueError(f"{name}: unknown owning stage")
        if (name in CODEC_OPERATIONS) != (op["stage"] == "02"):
            raise ValueError(f"{name}: stage 02 implements only the checked wire operations")
        expected = dict(coverage)
        if name in CODEC_OPERATIONS or name == "probe":
            expected.update(implementation="IMPLEMENTED", native="PASS", api=name)
        if name == "probe":
            expected["cli"] = {"syntax": "lc57 probe [address]", "app_test": "test/lc57_app_test.cpp",
                               "case": "consoleParity", "bench_test": "test/lc57_console_parity_test.py"}
            route = expected["cli"]
            if not (ROOT / route["bench_test"]).is_file() or f"void {route['case']}()" not in source_text(ROOT / route["app_test"]):
                raise ValueError("LC57BK probe CLI is missing its application or bench parity test")
        if name in OPERATION_ROUTES:
            implementation, api, syntax, case = OPERATION_ROUTES[name]
            expected.update(implementation=implementation, native="PASS", api=api,
                            cli={"syntax": syntax, "app_test": "test/lc57_app_test.cpp", "case": case})
        if name in ACTION_OPERATIONS:
            syntax, case = ACTION_OPERATIONS[name]
            expected.update(implementation="IMPLEMENTED", native="PASS", api=name,
                            cli={"syntax": syntax, "app_test": "test/lc57_app_test.cpp", "case": case})
        typed_owner_routes = (SEGMENT_OPERATIONS | HOME_OPERATIONS | MOTOR_SETTING_OPERATIONS |
                              TUNING_OPERATIONS | IO_OPERATIONS | PROTECTION_OPERATIONS | COMMISSIONING_OPERATIONS |
                              SCAN_OPERATIONS)
        if name in typed_owner_routes:
            implementation, api, syntax, case, app_test = typed_owner_routes[name]
            expected.update(implementation=implementation, native="PASS", api=api,
                            cli={"syntax": syntax, "app_test": app_test, "case": case})
        if name in OPERATION_ROUTES or name in ACTION_OPERATIONS or name in typed_owner_routes:
            case = expected["cli"]["case"]
            app = source_text(ROOT / expected["cli"]["app_test"])
            if not re.search(rf"^void {case}\(\)", app, re.MULTILINE) or f"{case}();" not in app.partition("int main(")[2]:
                raise ValueError(f"{name}: LC57BK CLI is missing its executed owner-backed test")
        for field in expected:
            if op.get(field, defaults[field]) != expected[field]:
                raise ValueError(f"{name}: unjustified {field} claim")
        check_issue_ids(op["issue_ids"], issues)
        linked_issues.update(op["issue_ids"])
        check_citations(op["sources"], by_id)
        targets = words(op["addresses"], name)
        if not targets <= register_pages.keys():
            raise ValueError(f"{name}: address missing from the source register transcription")
        citations = {(c["source_id"], c["pdf_page"]) for c in op["sources"]}
        covered.update(address for address in targets if register_pages[address] & citations)
        if "choices" in op:
            options = op["choices"]
            if (not isinstance(options, dict) or not options or
                    any(not has_text(k) or not has_text(v) for k, v in options.items())):
                raise ValueError(f"{name}: invalid named choices")
    if covered != register_pages.keys():
        raise ValueError("register words missing from named operation coverage on the transcribed source page")
    if linked_issues != issues:
        raise ValueError("unlinked evidence issue")
    missing = (ADDITIONAL_OPERATIONS | NATIVE_CHOICES.keys()) - operations.keys()
    if missing:
        raise ValueError(f"missing named operations: {', '.join(sorted(missing))}")
    for name, codes in NATIVE_CHOICES.items():
        if set(operations[name].get("choices", {})) != {str(n) for n in codes}:
            raise ValueError(f"{name}: native choices differ from the manual")
    for name in ("software_baud", "resume"):
        if (operations[name]["addresses"] or operations[name]["availability"] != "UNKNOWN"
                or operations[name]["access"] != "UNAVAILABLE"):
            raise ValueError(f"{name}: no independent wire address or command is documented")
    if operations["probe"]["addresses"] != [0x0010] or operations["probe"]["access"] != "READ":
        raise ValueError("the minimal probe must be a non-changing subdivision read")
    check_policy(ledger["wire_policy"], registers["registers"], vectors)


def unique_fields(pairs):
    data = dict(pairs)
    if len(pairs) != len(data):
        raise ValueError("duplicate field in the LC57BK operation ledger")
    return data


def load_ledger():
    ledger = json.loads(LEDGER.read_text(encoding="utf-8"), object_pairs_hook=unique_fields)
    check(ledger)
    return ledger


def main():
    try:
        ledger = load_ledger()
    except (OSError, KeyError, TypeError, ValueError) as error:
        print(f"LC57BK operation inventory: {error}", file=sys.stderr)
        return 1
    print(f"LC57BK operation inventory: {len(ledger['operations'])} named entries; hardware not tested")
    return 0


if __name__ == "__main__":
    sys.exit(main())
