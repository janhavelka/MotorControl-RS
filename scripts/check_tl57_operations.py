"""Validate TL57 source coverage, codec policy, fixtures and installed functions."""

from collections import Counter
import json
from pathlib import Path
import re

from _lichuan_reference_tools import (
    check_citations, check_fields, check_issue_ids, check_research_status, has_text, read_ledger, unique_object,
)
from _profile_surface import public_functions


ROOT = Path(__file__).resolve().parents[1]
PROFILE = "lichuan_tl57_rs485"
CODEC_HEADER = f"include/MotorControlRS/profiles/{PROFILE}/Codec.h"
CODEC_TEST = "test/tl57_codec_test.cpp"
READ_HEADER = f"include/MotorControlRS/profiles/{PROFILE}/Reads.h"
READ_TEST = "test/tl57_reads_test.cpp"
READS = {"versions", "working_status", "alarm_code", "terminal_states", "position_feedback", "speed_feedback"}
CONFIG_WINDOWS = [[16, 6], [26, 4], [31, 8], [40, 1], [48, 9], [64, 11], [256, 8], [265, 17]]
NATIVE_ACTIONS = {"normal_stop", "emergency_stop", "enable", "release", "clear_alarm", "clear_position"}
IMPLEMENTED = {
    "software_serial": ("10", "COMMISSIONING", f"include/MotorControlRS/profiles/{PROFILE}/Communication.h",
                        "test/tl57_commissioning_test.cpp"),
    "save": ("10", "ACTION", f"include/MotorControlRS/profiles/{PROFILE}/Persistence.h", "test/tl57_commissioning_test.cpp"),
    **{name: ("09", access, f"include/MotorControlRS/profiles/{PROFILE}/Settings.h", "test/tl57_settings_test.cpp")
       for name, access in (("input_polarity", "CONFIG"), ("input_functions", "CONFIG"), ("input_filter", "CONFIG"),
                            ("output_polarity", "CONFIG"), ("output_function", "CONFIG"),
                            ("forced_output", "OUTPUT"), ("direction_scale", "CONFIG"))},
    **{name: ("08", access, f"include/MotorControlRS/profiles/{PROFILE}/{header}.h", f"test/tl57_{test}_test.cpp")
       for name, access, header, test in (("homing_setup", "CONFIG", "Settings", "settings"),
                                          ("limit_settings", "CONFIG", "Settings", "settings"),
                                          ("home_start", "ACTION", "Homing", "homing"))},
    **{name: ("07", access, f"include/MotorControlRS/profiles/{PROFILE}/Settings.h", "test/tl57_settings_test.cpp")
       for name, access in (("path_policy", "CONFIG"), ("position_slots", "CONFIG"), ("speed_slots", "CONFIG"),
                            ("position_di_start", "EXTERNAL"), ("speed_di_start", "EXTERNAL"))},
    **{name: ("06", access, f"include/MotorControlRS/profiles/{PROFILE}/Velocity.h", "test/tl57_velocity_test.cpp")
       for name, access in (("jog_setup", "CONFIG"), ("jog_start", "ACTION"))},
    **{name: ("05", access, f"include/MotorControlRS/profiles/{PROFILE}/Position.h", "test/tl57_position_test.cpp")
       for name, access in (("position_setup", "CONFIG"), ("position_start", "ACTION"))},
    **{name: ("04", "ACTION", f"include/MotorControlRS/profiles/{PROFILE}/Actions.h", "test/tl57_actions_test.cpp")
       for name in NATIVE_ACTIONS},
    "bounded_scan": ("11", "HOST", f"include/MotorControlRS/profiles/{PROFILE}/Discovery.h", "test/tl57_scan_test.cpp"),
    "wire_codec": ("02", "HOST", CODEC_HEADER, CODEC_TEST),
    "responder_probe": ("02b", "HOST", f"include/MotorControlRS/profiles/{PROFILE}/Discovery.h",
                        "test/tl57_discovery_test.cpp"),
    "configuration_snapshot": ("03", "HOST", READ_HEADER, READ_TEST),
    **{name: ("03", "READ", READ_HEADER, READ_TEST) for name in READS},
}
ACCESS = f"src/profiles/{PROFILE}/Access.inc"
BENCH_ACCESS = "scripts/_bench_tl57_access.py"
FIXTURES = "test/tl57_published_vectors.inc"
OP_FIELDS = {
    "id", "stage", "fields", "access", "sources", "read_effect", "behavior", "activation",
    "failure_evidence", "api_plan", "availability", "implementation", "hardware", "issues",
}
FIELD_COLUMNS = [
    "parameter", "name_en", "source_id", "pdf_pages", "word_width_bits", "semantic_type", "units", "value_range",
    "definition", "pair_start", "pair_order", "access_evidence", "default", "semantic_sources", "default_sources",
    "allowed_values", "documented_values",
]
# Stage 12 closeout: every operation without an API is unresolved (missing
# evidence named) or unsupported; NOT_STARTED is no longer accepted.
STATES = {"UNSUPPORTED", "UNRESOLVED"}
ACCESSES = {"READ", "CONFIG", "RAW_ONLY", "COMMISSIONING", "OUTPUT", "ACTION", "EXTERNAL", "GUARDED", "HOST"}
ACTIONS = {
    "position_start": (78, [1, 3, 5, 7]), "jog_start": (78, [8]), "home_start": (78, [16]),
    "normal_stop": (78, [32]), "emergency_stop": (78, [64]),
    "factory_restore": (79, [256]), "save": (79, [512]), "clear_alarm": (79, [768]),
    "clear_position": (79, [1024]), "enable": (79, [1280]), "release": (79, [1536]),
}
NON_REGISTER_OPERATIONS = {
    "wire_codec", "responder_probe", "configuration_snapshot", "physical_dip", "alarm_led", "position_di_start", "speed_di_start",
    "polarity_trigger", "direct_serial_path", "pause_resume_queue", "torque_control", "identity_mapping", "bounded_scan",
}


def operation_object(pairs):
    record = unique_object(pairs)
    # Keep the source bundles and every other record subject to the research gate.
    if record.get("id") not in IMPLEMENTED or record.get("stage") != IMPLEMENTED[record["id"]][0]:
        check_research_status(record, required=())
    return record


def read_operations():
    return read_ledger(PROFILE, "operations", object_pairs_hook=operation_object)


def contiguous_runs(addresses):
    runs = []
    for address in sorted(addresses):
        if runs and address == sum(runs[-1]):
            runs[-1][1] += 1
        else:
            runs.append([address, 1])
    return runs


def check_operations(ledger, registers, vectors, by_id, issues):
    check_fields(ledger, {"schema_version", "profile", "field_source", "evidence_status", "wire_policy",
                          "fixture_policy", "operations", "issue_dispositions"}, set(), "TL57 operation ledger")
    prefix = PROFILE
    if ledger["profile"] != dict(id=prefix, namespace="MotorControlRS::Lichuan_TL57_RS485",
                                 headers=f"include/MotorControlRS/profiles/{prefix}/", registration_stage="02b",
                                 models_ledger=f"{prefix}_models.json"):
        raise ValueError("invalid independent TL57 profile plan")
    if ledger["field_source"] != dict(ledger=f"{prefix}_registers.json", join="address", columns=FIELD_COLUMNS,
                                      definitions_key="definitions", gap_key="missing_addresses_through_0x0119"):
        raise ValueError("invalid TL57 field source join")
    check_fields(ledger["evidence_status"], {"implementation", "hardware"}, set(), "TL57 evidence status")
    check_research_status(ledger["evidence_status"])
    dispositions = ledger["issue_dispositions"]
    if not isinstance(dispositions, dict) or set(dispositions) != issues:
        raise ValueError("missing TL57 issue disposition")
    for issue, disposition in dispositions.items():
        check_fields(disposition, {"sources", "reviewed", "qualification"}, set(), issue)
        check_citations(disposition["sources"], by_id)
        if not has_text(disposition["reviewed"]) or disposition["qualification"] != "OPEN":
            raise ValueError(f"invalid Stage 01 issue disposition: {issue}")

    rows = {r["address"]: r for r in registers["registers"]}
    coverage, operations, observed_actions = {}, {}, {}
    if not isinstance(ledger["operations"], list):
        raise ValueError("invalid TL57 operations list")
    expected_api = set()
    for operation in ledger["operations"]:
        check_fields(operation, OP_FIELDS, {"command", "api", "observation", "windows", "guards"}, "operation")
        id_ = operation["id"]
        if not isinstance(id_, str) or not re.fullmatch(r"[a-z][a-z0-9_]*", id_) or id_ in operations:
            raise ValueError("invalid or duplicate TL57 operation ID")
        operations[id_] = operation
        states = {"IMPLEMENTED"} if id_ in IMPLEMENTED else STATES
        if (operation["availability"] not in states or operation["access"] not in ACCESSES or
                operation["stage"] not in {"02", "02b", "03", "04", "05", "06", "07", "08", "09", "10", "11"}):
            raise ValueError(f"invalid operation disposition: {id_}")
        if id_ in IMPLEMENTED:
            stage, access, header, test = IMPLEMENTED[id_]
            if (operation["implementation"], operation["hardware"], operation["stage"], operation["access"]) != (
                    "IMPLEMENTED", "NOT_TESTED", stage, access):
                raise ValueError("invalid TL57 implementation evidence")
            expected_api.update(check_api(operation.get("api"), header, test))
        else:
            check_research_status(operation)
            if "api" in operation:
                raise ValueError(f"unimplemented operation claims an installed API: {id_}")
        if not all(has_text(operation[key]) for key in ("api_plan", "read_effect", "behavior", "activation", "failure_evidence")):
            raise ValueError(f"missing operation semantics: {id_}")
        # Each guarded factory word names its own missing evidence.
        guards = operation.get("guards")
        if (operation["access"] == "RAW_ONLY") != (guards is not None) or guards is not None and (
                not isinstance(guards, dict) or list(guards) != [f"0x{a:04X}" for a in operation["fields"]] or
                not all(has_text(text) for text in guards.values())):
            raise ValueError(f"invalid factory field guards: {id_}")
        check_citations(operation["sources"], by_id)
        check_issue_ids(operation["issues"], issues)
        citations = {(c["source_id"], c["pdf_page"]) for c in operation["sources"]}
        fields = operation["fields"]
        if not isinstance(fields, list) or not all(type(a) is int and a in rows for a in fields):
            raise ValueError(f"invalid field or gap in {id_}")
        for address in fields:
            row = rows[address]
            if address in coverage or any((row["source_id"], page) not in citations for page in row["pdf_pages"]):
                raise ValueError(f"duplicate field or missing table citation at {address:#06x}")
            if not set(row["issue_ids"]).issubset(operation["issues"]):
                raise ValueError(f"missing dependent issue at {address:#06x}")
            coverage[address] = operation["access"]
        if "command" in operation:
            command = operation["command"]
            check_fields(command, {"address", "values"}, set(), "command")
            if (operation["access"] != "ACTION" or fields or type(command["address"]) is not int or
                    not isinstance(command["values"], list) or not all(type(v) is int for v in command["values"])):
                raise ValueError(f"invalid isolated command: {id_}")
            observed_actions[id_] = (command["address"], command["values"])
    header_dir = (ROOT / CODEC_HEADER).parent
    actual = {(file, symbol) for file in header_dir.rglob("*.h") for symbol in public_functions(file)}
    if actual != expected_api:
        mismatch = ", ".join(sorted(f"{file.relative_to(ROOT)}:{symbol}" for file, symbol in actual ^ expected_api))
        raise ValueError(f"TL57 installed API differs from ledger: {mismatch}")
    if set(coverage) != set(rows):
        raise ValueError("missing TL57 register coverage")
    if not IMPLEMENTED.keys() <= operations.keys():
        raise ValueError("missing implemented TL57 operation")
    observed_config = {a for start, count in CONFIG_WINDOWS for a in range(start, start + count)}
    for id_, operation in operations.items():
        fields = set(operation["fields"])
        observed = "configuration_snapshot" if fields and fields <= observed_config else None
        if (operation.get("observation") != observed or
                operation.get("windows") != (CONFIG_WINDOWS if id_ == "configuration_snapshot" else None)):
            raise ValueError(f"incorrect configuration observation coverage: {id_}")
    if observed_actions != ACTIONS or not NON_REGISTER_OPERATIONS <= operations.keys():
        raise ValueError("missing or changed named TL57 operation or isolated command")
    if (operations.get("position_slots", {}).get("fields") != [80 + 6 * slot + offset for slot in range(16) for offset in range(5)] or
            operations.get("speed_slots", {}).get("fields") != list(range(176, 224))):
        raise ValueError("incorrect 16-slot position or speed layout")
    for access, required in (("RAW_ONLY", set(range(256, 282)) - {264}), ("ACTION", {78, 79}),
                             ("READ", {a for a, row in rows.items() if row["access_evidence"] == "RO"}),
                             ("COMMISSIONING", {32, 33, 40}), ("OUTPUT", {31})):
        if {a for a, actual in coverage.items() if actual == access} != required:
            raise ValueError(f"incorrect wire access class: {access}")
    if any(access not in {"RAW_ONLY", "ACTION", "READ", "COMMISSIONING", "OUTPUT", "CONFIG"} for access in coverage.values()):
        raise ValueError("non-register operation owns a register word")

    policy = ledger["wire_policy"]
    isolated = {str(a): sorted(v for command_address, words in ACTIONS.values() if command_address == a for v in words)
                for a in (78, 79)}
    expected = dict(
        unicast=[1, 247], fc03_max_words=48, fc03_max_reply_bytes=101,
        fc03_runs=contiguous_runs(set(rows) - {78, 79}), fc10_max_request_bytes=13,
        typed_pairs=[[a, 2] for a in sorted(rows) if rows[a].get("pair_start") == a],
        fc10_pairs=[[a, 2] for a in sorted(rows) if rows[a].get("pair_start") == a and coverage[a] == "CONFIG"],
        fc06_settings=[a for a in sorted(rows) if coverage[a] == "CONFIG" and "pair_start" not in rows[a]],
        fc06_commissioning={"32": {"range": [1, 247]}, "33": {"values": [0, 1, 2, 3]}, "40": {"values": [0, 1, 2, 3]}},
        fc06_outputs={"31": {"range": [0, 3]}}, fc06_actions=isolated, unread_action_words=[78, 79],
        exceptions={"TL-EX": [1, 2, 3], "TL-USER": [2, 3, 4], "TL-OP": [2, 3, 4]}, factory_setters="GUARDED",
    )
    check_fields(policy, expected.keys() | {"typed_pair_rule"}, set(), "wire policy")
    if not has_text(policy["typed_pair_rule"]) or any(json.dumps(policy[k], sort_keys=True) != json.dumps(v, sort_keys=True)
                                                       for k, v in expected.items()):
        raise ValueError("wire policy differs from reviewed runs, pairs or single-write classes")
    if len(policy["fc10_pairs"]) != 20 or max(n for _, n in policy["fc03_runs"]) != 48:
        raise ValueError("wire policy bounds differ from source review")
    check_fixture_policy(ledger["fixture_policy"], policy, vectors)
    return Counter(op["availability"] for op in operations.values())


def check_api(api, header, test):
    check_fields(api, {"header", "symbols", "test"}, set(), "installed TL57 API")
    if api["header"] != header or api["test"] != test or not (ROOT / test).is_file():
        raise ValueError("invalid TL57 API or missing native test source")
    symbols = api["symbols"]
    if (not isinstance(symbols, list) or not symbols or
            any(not isinstance(s, str) or not re.fullmatch(r"[a-zA-Z_]\w*", s) for s in symbols)
            or len(symbols) != len(set(symbols))):
        raise ValueError("invalid TL57 API symbols")
    return {(ROOT / header, symbol) for symbol in symbols}


def render_access(policy):
    lines = ["// SPDX-License-Identifier: MIT",
             "// Generated from the reviewed TL57 wire policy. See prepare_lichuan_tl57_references.py.", ""]
    for name, runs in (("READ_RUNS", policy["fc03_runs"]),
                       ("SETTING_RUNS", contiguous_runs(policy["fc06_settings"]))):
        lines += [f"constexpr Window {name}[] = {{"]
        lines += [f"    {{{start:#06x}, {count}}}," for start, count in runs]
        lines += ["};", ""]
    lines += ["constexpr uint16_t WRITE_PAIRS[] = {"]
    lines += ["    " + ", ".join(f"{start:#06x}" for start, _ in policy["fc10_pairs"][i:i+8]) + ","
              for i in range(0, len(policy["fc10_pairs"]), 8)]
    lines += ["};", ""]
    for name, key in (("COMMISSIONING", "fc06_commissioning"), ("OUTPUT", "fc06_outputs"),
                      ("ACTION", "fc06_actions")):
        lines += [f"constexpr WriteRule {name}_RULES[] = {{"]
        for reg, rule in sorted(policy[key].items(), key=lambda pair: int(pair[0])):
            if isinstance(rule, dict) and "range" in rule:
                bounds = [rule["range"]]
            else:
                values = rule["values"] if isinstance(rule, dict) else rule
                bounds = [(first, first + count - 1) for first, count in contiguous_runs(values)]
            lines += [f"    {{{int(reg):#06x}, {low:#06x}, {high:#06x}}}," for low, high in bounds]
        lines += ["};", ""]
    return "\n".join(lines)


def render_fixtures(policy, vectors):
    invalid = set(policy["malformed"])
    excluded = set(policy["policy_rejected_requests"]) | set(policy["excluded_echoes"])
    lines = ["// SPDX-License-Identifier: MIT",
             "// Generated from the original TL57 frame ledger. All bytes are as printed.", ""]
    for vector in vectors:
        id_ = vector["id"]
        disposition = "MALFORMED" if id_ in invalid else "EXCLUDED" if id_ in excluded else "ADMITTED"
        sources = ", ".join(f"{source['source_id']} p. {source['pdf_page']}" for source in vector["sources"])
        frame = bytes.fromhex(vector["published_hex"])
        data = ", ".join(f"{byte:#04x}" for byte in frame)
        lines += [f"    // {sources}", f'    {{"{id_}", Shape::{vector["shape"].upper()}, Disposition::{disposition},',
                  f"     {len(frame)}, {{{data}}}}},"]
    return "\n".join(lines) + "\n"


def render_bench_access(policy):
    special = {}
    for key in ("fc06_actions", "fc06_outputs", "fc06_commissioning"):
        for reg, domain in policy[key].items():
            if isinstance(domain, list):
                values = repr(tuple(domain))
            elif "range" in domain:
                low, high = domain["range"]
                values = f"range({low}, {high + 1})"
            else:
                values = repr(tuple(domain["values"]))
            special[int(reg)] = values
    return ("# Generated from the TL57 wire policy by check_tl57_operations.py.\n"
            f"FC03 = {tuple(map(tuple, policy['fc03_runs']))!r}\n"
            f"FC10 = {tuple(map(tuple, policy['fc10_pairs']))!r}\n"
            f"SETTINGS = {tuple(policy['fc06_settings'])!r}\n"
            "SPECIAL = {\n" + "".join(f"    {reg}: {special[reg]},\n" for reg in sorted(special)) + "}\n")


def check_codec_tables(ledger, vectors, *, generate=False, root=ROOT):
    for relative, expected in ((BENCH_ACCESS, render_bench_access(ledger["wire_policy"])),
                               (ACCESS, render_access(ledger["wire_policy"])),
                               (FIXTURES, render_fixtures(ledger["fixture_policy"], vectors))):
        path = root / relative
        if generate:
            path.write_text(expected, encoding="utf-8", newline="\n")
        elif not path.is_file() or path.read_text(encoding="utf-8") != expected:
            raise ValueError(f"stale TL57 codec table: {relative}. Run prepare_lichuan_tl57_references.py --generate-codec-tables")


def check_fixture_policy(fixtures, policy, vectors):
    expected = dict(malformed=["TL-V02", "TL-V44", "TL-V52"],
                    policy_rejected_requests=["TL-V14", "TL-V15", "TL-V42", "TL-V50"],
                    excluded_echoes=["TL-V51"], config_only=["TL-V24", "TL-V25", "TL-V26", "TL-V27", "TL-V31"])
    if fixtures != expected:
        raise ValueError("invalid TL57 fixture dispositions")
    bad_frames, excluded_requests, excluded_echoes, polarity = [], [], [], []
    writes = set(policy["fc06_settings"]) | {int(a) for key in ("fc06_commissioning", "fc06_outputs", "fc06_actions")
                                           for a in policy[key]}
    for vector in vectors:
        id_, shape = vector["id"], vector["shape"]
        if not vector["crc_matches"] or not vector["shape_valid"]:
            bad_frames.append(id_)
            continue
        raw = bytes.fromhex(vector["published_hex"])
        address = int.from_bytes(raw[2:4], "big")
        count = int.from_bytes(raw[4:6], "big")
        if shape == "fc03_request" and not any(first <= address and address + count <= first + size
                                              for first, size in policy["fc03_runs"]):
            excluded_requests.append(id_)
        if shape == "fc06_request_or_echo":
            if address not in writes:
                excluded_requests.append(id_)
            elif address == 16:
                polarity.append(id_)
            elif str(address) in policy["fc06_actions"] and count not in policy["fc06_actions"][str(address)]:
                raise ValueError("published action conflicts with the isolated FC06 policy")
        if shape in ("fc10_request", "fc10_reply") and [address, count] not in policy["fc10_pairs"]:
            (excluded_requests if shape == "fc10_request" else excluded_echoes).append(id_)
    if (bad_frames, excluded_requests, excluded_echoes, polarity) != tuple(expected.values()):
        raise ValueError("published fixtures differ from checked wire policy")
