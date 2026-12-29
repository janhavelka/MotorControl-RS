#!/usr/bin/env python3
"""Bounded read tests and explicit one-attempt actions for the standalone MotorControl-RS JSONL console.

Reviewed probes, typed reads and explicitly selected actions create motor-bus traffic. Status, health and memory are cached
host reports. A lost or malformed reply stops the run; nothing is replayed and
host recovery is never automatic. Python 3.10+; pyserial is needed only for a
real port. See ``--help`` for finite probe, stress, watch and load runs. Load
settings change the host fixture only; they never change motor settings.
The Console API also exposes explicit result/release/cancel/recover/stats-reset host
controls. Sequential probes release their retained result with a logged command;
begin/wait permit bounded interleaving and caller-controlled result retention.
"""

from __future__ import annotations

import argparse
import copy
from collections.abc import Callable
from contextlib import contextmanager
from datetime import datetime, timezone
from fractions import Fraction
import json
import math
from pathlib import Path
import queue
import re
import sys
import threading
import time

import _bench_evidence as _evidence
import _bench_ess_access as ess_access
import _bench_tl57 as tl57
import _bench_lc57 as lc57
import _bench_lc57_access as lc57_access
from _bench_evidence import (
    BenchError, HOST_BAUDS, TYPED_WINDOWS, check_counts, unique_object,
    invalid_constant, evidence_age_valid, evidence_age_deadline, wire_crc,
    _reply_status, ACTION_KINDS, HOME_EVIDENCE_COLUMNS,
    home_arguments, move_arguments, velocity_arguments,
)


# Firmware OUTPUT_CAPACITY: 3072 bytes per group member plus common fields, at
# least 8192. A complete 15-member group line stays below it.
MAX_LINE = 49152
MAX_INPUT = 98304
MAX_TRAFFIC_INPUT = 1048576  # Independent finite diagnostic budget per command/drain.
TYPED_READS = {"read-identity": "identity", "read-config": "config", "read-state": "state",
               "velocity-read": "velocity_parameters", "home-read": "homing_parameters"}
FAMILY_READS = {"lc57-read": (lc57, lc57.READ_PLANS), "tl57-read": (tl57, tl57.READ_WINDOWS)}
READ_COMMANDS = ("probe", lc57.COMMAND, tl57.COMMAND, *FAMILY_READS, "capture-read", "experiment-read", "read-exception", *TYPED_READS)
COMMANDS = frozenset({"version", "config", *READ_COMMANDS, "status", "health", "memory", "stats", "load",
                      "drv", "result", "release", "cancel", "recover", "caps", "host", "useaddr", "wiring", "bench", "communication", "persistence", "motion-profile", "motion-profile-stage", "target-pair", "motion-profile-start-speed", "motion-profile-start-speed-relation", "home-auxiliary", "debug",
                      "home-restore", "velocity-restore", "velocity-jog", "velocity-limits", "position-limits", "tuning-candidates", "driver-experiment",
                      "home-qualification-install", "home-qualification-revoke", "velocity-qualification-install", "velocity-qualification-revoke",
                      "position-clear-qualification", "position-clear-qualification-install", "position-clear-qualification-revoke",
                      "io-qualification-install", "io-qualification-inspect", "io-qualification-revoke",
                      "communication-qualification-install", "communication-qualification-inspect", "communication-qualification-revoke",
                      "persistence-qualification-install", "persistence-qualification-inspect", "persistence-qualification-revoke",
                      "persistence-node",
                      "monitor", "axis", "prepare", "enable", "motor-release", "alarm-clear", "stop", "position-clear", "position-interrupt", "move-relative", "move-absolute", "move-angle", "velocity", "driver", "io", "segment", "control", "tuning", "home", "discover", "profile-list",
                      "group-show", "group-status", "group-clear", "group-wiring", "group-set", "group-move", "group-stop", "group-read-state",
                      "group-axis", "group-reference", "group-start-speed-inspect", "group-start-speed-install",
                      "group-plan-begin", "group-plan-add", "group-plan-show", "group-plan-clear", "group-plan-submit",
                      "arm-position", "arm-home", "arm-segment", "arm-velocity", "arm-pv", "arm-trigger", "arm-inspect", "disarm"})
MAX_COMMANDS = 11  # Eight ordinary operations, recovery, reserved stop and local query.
MAX_OPERATIONS = 10  # Eight ordinary operations, one recovery and one reserved stop.
MAX_STOPS = 4  # Two primary stops and two reserved cross-address escalations.
STOP_POOL_CAPACITY = 2
LEGACY_MAX_STOPS = 2  # Protocol-3 images without explicit stop-retention metadata.
STOP_TERMINAL_S = 6.0  # Firmware's fixed stop budget, including one bounded recovery.
# Drive group (multi-drive 02). Group operations report one terminal line each.
GROUP_CAPACITY = 15
GROUP_START_SPEED = {"group-start-speed-inspect": "group start-speed inspect",
                     "group-start-speed-install": "group start-speed install"}
GROUP_LOCAL = ("group-show", "group-status", "group-clear", "group-wiring", "group-reference",
               "group-plan-begin", "group-plan-add", "group-plan-show", "group-plan-clear")
GROUP_START_MODES = ("staged", "sequential")
GROUP_STAGE_STATES = ("not_attempted", "staged", "failed", "active")
GROUP_STAGE_READBACKS = ("not_read", "match", "mismatch")
GROUP_OPERATIONS = ("group-set", "group-move", "group-stop", "group-read-state")
GROUP_KINDS = {"group-set": "set", "group-move": "move", "group-stop": "stop", "group-read-state": "read_state"}
MAX_GROUP_STOPS = 2  # A group stop and its escalation, beyond the protocol-3 advertised capacity.
GROUP_TERMINAL_S = {"group-set": 8.0, "group-read-state": 8.0, "group-stop": STOP_TERMINAL_S, "group-move": 32.0}
GROUP_POLICIES = {("leave",): "leave", ("stop", "normal"): "stop_normal", ("stop", "fast"): "stop_fast"}
ACTION_STATES = ("empty", "active", "succeeded", "failed")
EXECUTIONS = ("not_transmitted", "acknowledged", "rejected", "unknown")
MOTOR_OUTCOMES = ("none", "observed", "reply_error", "transport_error", "cancelled", "deadline",
                  "timing_unqualified", "unconfirmed_response", "acknowledged", "observation_limit")
HOME_TERMINAL_S = 32.0  # Firmware's largest home deadline (moveTimeoutMs) plus settlement.
MAX_PROBES = 8
HOST_FORMATS = ("8N1", "8N2", "8E1", "8O1")
ADMISSION_FAILURES = frozenset({"busy", "recovery_required", "unavailable", "failed", "queue_full", "results_full",
    "ids_exhausted", "invalid", "already_terminal", "timing_unqualified", "unsupported", "axis_conflict",
    "unresolved", "unimplemented", "qualification_required", "reference_not_ready", "operating_limit", "invalid_arguments", "invalid_address", "invalid_value", "invalid_field",
    "unsupported_policy", "invalid_axis_configuration", "output_full", "output_capacity",
    "failure_policy_required", "duplicate_address", "target_range", "original_stopped"})


# The operator states each commissioning fact by name; this harness never supplies one.
HOME_FACTS = ("mechanics", "rates", "ramp", "zero-offset", "auxiliary", "inputs", "index", "reference", "offset",
              "soft-limits")  # Wired bench 11: method 35 with reference may bind 0x0018 = 1.
VELOCITY_FACTS = ("rpm", "ramp", "inputs", "negative")
POSITION_CLEAR_FACTS = ("clear-semantics",)
QUALIFICATION_ROUTES = {"home-qualification-install": "home qualification install",
                        "home-qualification-revoke": "home qualification revoke",
                        "velocity-qualification-install": "velocity qualification install",
                        "velocity-qualification-revoke": "velocity qualification revoke",
                        "position-clear-qualification-install": "position-clear qualification install",
                        "position-clear-qualification-revoke": "position-clear qualification revoke",
                        "motion-profile-start-speed-relation": "motion-profile start-speed relation"}
IO_QUALIFICATION_ROUTES = {"io-qualification-" + action: "io qualification " + action
                           for action in ("install", "inspect", "revoke")}
IO_PURPOSES = ("assign", "configure", "finite-move", "segment")
IO_MAPPINGS = ("unknown", "before", "after")
# Installs may defer the mapping to the application record (inputs: wired bench
# 05; outputs: wired bench 06); inspection always reports the resolved mapping.
IO_INSTALL_MAPPINGS = (*IO_MAPPINGS, "recorded")
INPUT_TERMINALS = ("x0", "x1", "x2", "x3")
# Settings routes whose input policy uses stated selected-axis records (wired bench 03).
SETTINGS_INPUT_PURPOSES = ("configure", "segment")
SETTINGS_REFUSAL_REASONS = ("input_facts_required", "input_facts_stale", "input_active")
SETTINGS_REFUSAL_COMMANDS = ("driver", "segment", "tuning", "home-auxiliary", "motion-profile-start-speed", "motion-profile-stage", "target-pair")
# Wired bench 02 W05: an `io set` terminal without matching assign facts keeps
# `invalid` and names the cause and the command to run first.
ASSIGN_REFUSALS = {"wiring_unknown": "wiring", "assign_facts_required": "io read",
                   "assign_facts_stale": "io read", "assign_facts_differ": "io qualification install"}
IO_TERMINALS = (*INPUT_TERMINALS, "y0", "y1")
# Standalone 18 G2: a start in the 1 s enable wait (busy) and a position clear
# to an address other than the selected axis (unavailable).
SETTLING_REFUSAL_COMMANDS = ("move-relative", "move-absolute", "move-angle", "velocity", "home")
# Wired bench 07: motion refusals the shared stop/release rule decided (purpose motion).
# Wired bench 11 adds the limit-input and soft-limit-state reasons.
# Wired bench 19: the member check that refused a group move (GroupApp noteGroupRefusal).
POSITION_READ_FIRST = {
    "profile_unbound": "motion-profile read", "profile_stale": "motion-profile read",
    "start_speed_relation": "motion-profile read", "ramp_out_of_range": "motion-profile read",
    "start_speed_above_request": "none", "request_basis": "none",
    "motion_not_stationary": "read state", "io_stale": "read state", "released": "read state",
    "stop_input": "read state", "limit_input": "read state", "absolute_not_ready": "read state",
    "soft_limit_unbound": "read config", "word_order_unknown": "read config", "input_policy": "io qualification install",
}
GROUP_REFUSAL_REASONS = ("member_binding", "member_identity", "member_configuration", "member_profile",
                         "member_reference_stale", *POSITION_READ_FIRST)
SELECTED_READ_FIRST = {
    **POSITION_READ_FIRST, "target_unknown": "read identity", "not_selected": "useaddr",
    "configuration_stale": "read config", "platform_unavailable": "none",
    "command_polarity_unknown": "axis config", "stored_setup_mismatch": "motion-profile read",
}
MOTION_REFUSAL_REASONS = ("stop_input_active", "release_input_active", "input_state_stale", "input_mapping_unknown",
                          "limit_input_active", "soft_limit_state_unknown", "soft_limit_endpoint", "soft_limits_enabled",
                          "triggers_inhibited_required", "input_active")
# Wired bench 14: velocity refusals with a speed, JOG or PV input (8-10, 13) on a
# connected terminal, and runs outside the active velocity limits.
VELOCITY_INPUT_REASONS = ("triggers_inhibited_required", "input_active")
MOTION_REFUSAL_COMMANDS = ("move-relative", "move-absolute", "move-angle", "velocity", "home", "group-move", "enable")
UPDATE_NOT_ADMITTED_REASONS = (*SETTINGS_REFUSAL_REASONS, "binding_changed", "prerequisites_expired", "update_refused")
QUALIFICATION_FACT_REFUSALS = frozenset({"missing_fact", "unknown_fact", "duplicate_fact", "fact_not_applicable"})
# Home install refusals caused by one input; the reply names its terminal (R-13).
QUALIFICATION_INPUT_REFUSALS = frozenset({"release_input_active", "stop_input_active", "limit_input_active",
                                          "trigger_input_active", "trigger_input_wired"})
QUALIFICATION_REFUSALS = QUALIFICATION_FACT_REFUSALS | QUALIFICATION_INPUT_REFUSALS | frozenset({
    "reads_required", "stored_auxiliary_differs", "stated_offset_required", "drive_not_ready",
    "unknown_state_bits", "word_order_unsupported", "input_polarity_unknown",
    "mapping_not_recorded", "mapping_contradicts_record",
    "stored_ramp_out_of_range", "stored_word_differs", "axis_configuration_unknown", "qualification_rejected", "qualification_required",
    "busy", "axis_conflict", "unavailable", "invalid", "unresolved", "unimplemented", "invalid_arguments", "invalid_address", "failed"})
SWITCH_HOME_METHODS = (1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30)


def qualification_arguments(command: str, tokens: tuple[str, ...]) -> None:
    """Exact console grammar for one route; the firmware names any missing fact."""
    if not isinstance(tokens, tuple) or any(type(token) is not str for token in tokens):
        raise ValueError("qualification requires a tuple of tokens")
    if command.endswith("-revoke"):
        if tokens:
            raise ValueError("qualification revoke takes no arguments")
        return
    if command == "motion-profile-start-speed-relation":
        if (len(tokens) not in (2, 6) or any(not re.fullmatch(r"[0-9]+", token) for token in tokens) or
                int(tokens[0]) > 3000 or not 1 <= int(tokens[1]) <= 3000):
            raise ValueError("start-speed relation requires a raw word 0..3000 and a minimum rpm 1..3000")
        if len(tokens) == 6 and (not 1 <= int(tokens[2]) <= 247 or
                                 any(not 1 <= int(value) <= 0xFFFFFFFF for value in tokens[3:])):
            raise ValueError("invalid address, binding, configuration or serial generation")
        return
    if command == "home-qualification-install":
        home_arguments((*tokens[:4], "zero"))
        facts, known = tokens[4:], HOME_FACTS
    else:
        facts, known = tokens, VELOCITY_FACTS if command == "velocity-qualification-install" else POSITION_CLEAR_FACTS
    if len(facts) != len(set(facts)) or any(fact not in known for fact in facts):
        raise ValueError("qualification facts must be distinct names from " + ", ".join(known))


def io_qualification_arguments(command: str, tokens: tuple[str, ...]) -> dict:
    """One exact terminal and purpose; every installation fact is supplied by the caller."""
    if (command not in IO_QUALIFICATION_ROUTES or not isinstance(tokens, tuple) or
            any(type(token) is not str for token in tokens)):
        raise ValueError("I/O qualification requires a known route and tuple of tokens")
    member = tokens[:1] == ("member",)
    if member:
        tokens = tokens[1:]
    def integer(token, low, high):
        if not token.isascii() or not token.isdigit() or not low <= int(token) <= high:
            raise ValueError("I/O qualification value is outside its range")
        return int(token)
    if len(tokens) < 3 or not re.fullmatch(r"x[0-3]|y[0-1]", tokens[1]):
        raise ValueError("I/O qualification requires ADDRESS TERMINAL and an explicit purpose")
    result = dict(member=member, address=integer(tokens[0], 1, 247), terminal=tokens[1])
    input_terminal = tokens[1][0] == "x"
    if command != "io-qualification-install":
        if len(tokens) != 3:
            raise ValueError("I/O qualification inspect/revoke requires ADDRESS TERMINAL PURPOSE")
        result["purpose"] = tokens[2]
    elif input_terminal:
        if len(tokens) < 6:
            raise ValueError("input qualification requires FUNCTION POLARITY PURPOSE MAPPING")
        result.update(function=integer(tokens[2], 0, 17), polarity=integer(tokens[3], 0, 1),
                      purpose=tokens[4], mapping=tokens[5])
        facts = tokens[6:]
        if (len(facts) != len(set(facts)) or any(fact not in ("triggers-inhibited", "protection-removal") for fact in facts) or
                ("protection-removal" in facts and result["purpose"] != "assign")):
            raise ValueError("input qualification facts are duplicate, unknown or not applicable")
        result.update(triggers_inhibited="triggers-inhibited" in facts, protection_removal="protection-removal" in facts)
    else:
        if len(tokens) != 9:
            raise ValueError("output qualification requires FUNCTION POLARITY CUSTOM assign MAPPING LOAD LEVELS")
        result.update(function=integer(tokens[2], 0, 10), polarity=integer(tokens[3], 0, 1), custom=integer(tokens[4], 0, 1),
                      purpose=tokens[5], mapping=tokens[6], load=tokens[7], levels=tokens[8])
        if result["function"] not in (*range(6), 9, 10) or result["load"] not in ("none", "indicator", "control") or result["levels"] not in ("inactive", "active", "either"):
            raise ValueError("output qualification function, load or levels are unsupported")
    if (result["purpose"] not in IO_PURPOSES or (not input_terminal and result["purpose"] != "assign") or
            (member and (not input_terminal or result["purpose"] != "finite-move")) or
            ("mapping" in result and result["mapping"] not in IO_INSTALL_MAPPINGS)):
        raise ValueError("I/O qualification purpose or status mapping is unsupported")
    return result


def install_input_facts(console, address: int, purpose: str, mapping: str = "unknown",
                        facts: dict | None = None, *, timeout_s: float = 5.0) -> dict:
    """State four selected-axis input records of one settings purpose.

    Reads ``read config`` and ``read state`` fresh, takes each input's current
    function and polarity from that config read, and adds only the facts the
    caller names per terminal, for example ``{"x3": ("triggers-inhibited",)}``.
    It never adds ``triggers-inhibited`` or ``protection-removal`` on its own,
    installs no ASSIGN record and changes no drive setting; the firmware
    decides each installation and every later admission. A refused install
    raises after the earlier records stay installed; nothing is retried.
    Returns the two reads and the four install replies.
    """
    if type(address) is not int or not 1 <= address <= 247:
        raise ValueError("ESS address must be an integer within 1..247")
    if purpose not in SETTINGS_INPUT_PURPOSES or mapping not in IO_INSTALL_MAPPINGS:
        raise ValueError("input facts need purpose configure or segment and a known status mapping")
    facts = dict(facts or {})
    for terminal, names in facts.items():
        if (terminal not in INPUT_TERMINALS or not isinstance(names, (tuple, list)) or
                len(set(names)) != len(names) or any(name != "triggers-inhibited" for name in names)):
            raise ValueError("per-terminal facts for configure/segment records are triggers-inhibited only")
    positive(timeout_s, "input facts timeout")
    config = console.command("read-config", address=address, timeout_s=timeout_s)
    if not config["ok"]:
        raise BenchError("read config refused/failed before input facts: " + str(config.get("result", config.get("outcome"))))
    state = console.command("read-state", address=address, timeout_s=timeout_s)
    if not state["ok"]:
        raise BenchError("read state refused/failed before input facts: " + str(state.get("result", state.get("outcome"))))
    observed = config["config"]
    inputs, polarity = observed["inputs"], observed["raw"]["input_polarity"]
    if len(inputs) != 4 or not all(entry.get("known") is True for entry in inputs):
        raise BenchError("input facts need four known input functions from the config read")
    records = []
    for index, terminal in enumerate(INPUT_TERMINALS):
        tokens = (str(address), terminal, str(inputs[index]["function"]), str((polarity >> index) & 1),
                  purpose, mapping, *facts.get(terminal, ()))
        io_qualification_arguments("io-qualification-install", tokens)
        reply = console.command("io-qualification-install", host_args=tokens, timeout_s=timeout_s)
        records.append(dict(tokens=list(tokens), reply=reply))
        if not reply["ok"]:
            raise BenchError(f"{terminal} {purpose} facts refused: {reply.get('result')}" +
                             (f" (read first: {reply['read_first']})" if reply.get("read_first") else ""))
    console.emit("input_facts", address=address, purpose=purpose, mapping=mapping,
                 facts={k: list(v) for k, v in facts.items()}, records=records)
    return dict(config=config, state=state, records=records)


def traffic_window_allowed(profile, function, first, count, request):
    """Check a complete copied request against the decoder's register policy."""
    end = first + count
    if profile == "ess_rs":
        if function == 16:
            return (first, count) in ess_access.FC10
        if function == 3 and (first, count) in ess_access.EXPERIMENT_READS:
            return True  # D8 read-only experiment window, exact start and count.
        flag = 1 if function == 3 else 2
        return end <= len(ess_access.ACCESS) and all(ess_access.ACCESS[reg] & flag for reg in range(first, end))
    if profile == tl57.PROFILE:
        return tl57.traffic_window(function, first, count, request)
    if profile != lc57.PROFILE:
        return False
    if function == 3:
        return (any(start <= first and end <= start + size for start, size in lc57_access.FC03)
                and all(first != low + 1 and end != low + 1 for low in lc57_access.PAIRS))
    if function == 6:
        value = int.from_bytes(request[4:6], "big")
        return (first in lc57_access.FC06_SETTINGS or value in lc57_access.FC06_ACTIONS.get(first, ())
                or (first in lc57_access.FC06_COMMISSIONING and 1 <= value <= 247))
    if (first, count) not in lc57_access.FC10:
        return False
    # LC position pairs keep the high word below 0x8000, including in longer records.
    return all(request[7 + 2 * (high - first)] < 0x80 for high in (low + 1 for low in lc57_access.PAIRS)
               if first <= high < end)


def discovery_arguments(tokens: tuple[str, ...]) -> dict:
    """Explicit compiled candidates and finite scan budgets."""
    if not isinstance(tokens, tuple) or len(tokens)>18 or any(type(v) is not str for v in tokens):
        raise ValueError("discovery arguments require a tuple of strings")
    if tokens in (("inspect",), ("cancel",), ("restore",), ("finish",)):
        return dict(action=tokens[0])
    result = dict(action="begin", profile="ess_rs", tuples=[], identity=False, past_silent=False)
    seen = set()
    index = 0
    while index < len(tokens):
        key = tokens[index]
        index += 1
        if key != "tuple" and key in seen:
            raise ValueError("duplicate discovery option")
        seen.add(key)
        def take(count):
            nonlocal index
            if index + count > len(tokens):
                raise ValueError("incomplete discovery option")
            values = tokens[index:index + count]
            index += count
            return values
        def integer(raw, low, high):
            if not raw.isascii() or not raw.isdigit() or not low <= int(raw) <= high:
                raise ValueError("discovery numeric option outside its finite range")
            return int(raw)
        if key in ("profile", "manufacturer"):
            value, = take(1)
            profiles = {"ess_rs": "ess_rs", lc57.PROFILE: lc57.PROFILE, tl57.PROFILE: tl57.PROFILE} if key == "profile" else {
                "stepperonline": "ess_rs"}
            if key == "manufacturer" and value == "lichuan":
                raise ValueError("manufacturer lichuan names two reviewed scan profiles; select the profile")
            if value not in profiles:
                raise ValueError("discovery profile has no installed scan route")
            result["profile"] = profiles[value]
            if {"profile", "manufacturer"} <= seen:
                raise ValueError("select profile or manufacturer, not both")
        elif key == "addresses":
            first, last = take(2)
            result["first"] = integer(first, 1, 247)
            result["last"] = integer(last, result["first"], 247)
        elif key == "tuple":
            baud, fmt = take(2)
            candidate = dict(baud=integer(baud, 9600, 115200), format=fmt)
            if candidate["baud"] not in HOST_BAUDS or fmt not in HOST_FORMATS or candidate in result["tuples"] or len(result["tuples"]) == 4:
                raise ValueError("unsupported, duplicate or excessive discovery tuple")
            result["tuples"].append(candidate)
        elif key in ("query-ms", "overall-ms", "requests", "results"):
            raw, = take(1)
            bounds = {"query-ms": (1, 5000), "overall-ms": (1, 60000), "requests": (1, 256), "results": (1, 8)}
            result[key] = integer(raw, *bounds[key])
        elif key == "identity":
            result["identity"] = True
        elif key == "past-silent":
            result["past_silent"] = True
        else:
            raise ValueError("unknown discovery option")
    if result["past_silent"] and len(result["tuples"]) > 1:
        raise ValueError("past-silent scans one tuple: a late reply must never match a reused request context")
    if result["profile"] == lc57.PROFILE and (result["identity"] or any(
            t["baud"] not in lc57.SCAN_BAUDS or t["format"] != "8N1" for t in result["tuples"])):
        raise ValueError("LC57BK scans support probe-only queries at 9600/19200/38400 8N1")
    if result["profile"] == tl57.PROFILE and result["identity"]:
        raise ValueError("TL57 scans support probe-only queries")
    return result


DISCOVERY_SETTLES = ("none", "recovered", "late_bytes", "expired", "read_error", "transport_error")
DISCOVERY_EVIDENCE_COLUMNS = ["first", "count", "event", "raw_hex", "received_length", "qualified", "attempted_us",
                              "earliest_us", "latest_us", "delivered_us", "transport_detail", "tx_accepted",
                              "execution_unknown", "status", "detail", "frame_error"]


def debug_arguments(tokens: tuple[str, ...]) -> str | None:
    if not isinstance(tokens, tuple) or len(tokens) > 1 or (tokens and tokens[0] not in ("off", "raw", "decoded")):
        raise ValueError("debug accepts off, raw, decoded or no arguments")
    return tokens[0] if tokens else None


@contextmanager
def debug_session(console, mode: str | None, timeout_s: float):
    """Observe ordinary commands on their existing connection; restore display only."""
    evidence = {}
    if mode is None:
        yield evidence
        return
    debug_arguments((mode,))
    def command(tokens=()):
        result = console.command("debug", host_args=tokens, timeout_s=timeout_s)
        if not result["ok"]:
            raise BenchError("debug selection/query failed: " + str(result.get("result")))
        return result
    evidence["before"] = command()
    original = evidence["before"]["mode"]
    changed = False
    failed = False
    try:
        evidence["selected"] = command((mode,))
        changed = original != mode
        yield evidence
    except BaseException:
        failed = True
        raise
    finally:
        cleanup_error = None
        if not console.synchronized:
            evidence["cleanup"] = "skipped_unsynchronized"
        else:
            try:
                evidence["after"] = command()
            except BaseException as error:
                evidence["cleanup_error"] = str(error)
                cleanup_error = error
            # A refused local query does not imply lost framing. Restoring the
            # prior display remains a separate one-attempt, host-only command.
            if changed and console.synchronized:
                try:
                    evidence["restored"] = command((original,))
                except BaseException as error:
                    evidence["restore_error"] = str(error)
                    if cleanup_error is None:
                        evidence["cleanup_error"] = str(error)
                        cleanup_error = error
            evidence["cleanup"] = ("failed" if cleanup_error is not None else
                                   "restored" if "restored" in evidence else
                                   "skipped_unsynchronized" if changed else "unchanged")
        try:
            console.emit("debug_session", **evidence)
        except BaseException as error:
            evidence["evidence_error"] = str(error)
            if cleanup_error is None:
                cleanup_error = error
        if cleanup_error is not None and not failed:
            raise cleanup_error


# Wired bench 06: snapshot restores, one session each (synchronous admission,
# `... inspect` until it is not pending).
PARAMETER_WRITE_COMMANDS = {"home-restore": "home restore", "velocity-restore": "velocity restore",
                            "velocity-jog": "velocity jog", "driver-experiment": "driver experiment"}
PARAMETER_WRITE_KINDS = {"home-restore": "home_restore", "velocity-restore": "velocity_restore",
                         "velocity-jog": "velocity_jog_set"}
PARAMETER_WRITE_WINDOWS = {"home_restore": (0x31, 6), "velocity_restore": (0x1D, 3), "velocity_jog_set": (0x1D, 3)}
# Wired bench 14 (D6/D12): the velocity limits of the selected axis. The legacy
# envelope, the longest run a cell names, and the stop policies a cell takes.
VELOCITY_LEGACY_MAX_RPM, VELOCITY_LEGACY_MAX_DURATION_MS = 60, 1000
VELOCITY_MAX_DURATION_MS = 12000
VELOCITY_LIMIT_SOURCES = ("legacy", "cell", "raised")


def velocity_limits_arguments(tokens: tuple[str, ...]) -> dict:
    """``velocity limits`` [qualify RPM ACCEL DECEL SUBDIVISION DURATION_MS normal|fast | raise | reset]."""
    if not isinstance(tokens, tuple) or any(type(t) is not str for t in tokens):
        raise ValueError("velocity limits requires a tuple of tokens")
    if not tokens:
        return {"request": "show"}
    if tokens in (("raise",), ("reset",)):
        return {"request": tokens[0]}
    number = r"(?:0|[1-9][0-9]{0,4})"
    if (len(tokens) == 7 and tokens[0] == "qualify" and re.fullmatch(r"-?" + number, tokens[1]) and
            all(re.fullmatch(number, t) for t in tokens[2:6]) and tokens[6] in ("normal", "fast")):
        rpm, acc, dec, sub, ms = int(tokens[1]), *(int(t) for t in tokens[2:6])
        if not (rpm and abs(rpm) <= 3000 and acc <= 2000 and dec <= 2000 and 400 <= sub <= 51200 and
                1 <= ms <= VELOCITY_MAX_DURATION_MS):
            raise ValueError("velocity limits qualify values are outside the cell ranges")
        return {"request": "qualify", "cell": {"rpm": rpm, "acceleration": acc, "deceleration": dec, "subdivision": sub,
                                               "duration_ms": ms, "stop": tokens[6]}}
    raise ValueError("velocity limits requires qualify RPM ACCEL DECEL SUBDIVISION DURATION_MS normal|fast, raise or reset")


# Wired bench 15 (D6/D12/D7): `tuning candidates`. The deviation threshold is
# ordinary up to 4000; above it only the value one call names for the session.
DEVIATION_THRESHOLD_ORDINARY_MAX = 4000
CANDIDATE_RULES = ("none", "row", "listed_current", "exact_restore")


def tuning_candidates_arguments(tokens: tuple[str, ...]) -> dict:
    """``tuning candidates`` [check control|GROUP FIELD VALUE [address] | threshold VALUE | reset]."""
    if not isinstance(tokens, tuple) or any(type(t) is not str for t in tokens):
        raise ValueError("tuning candidates requires a tuple of tokens")
    if not tokens:
        return {"request": "show"}
    if tokens == ("reset",):
        return {"request": "reset"}
    number = r"(?:0|[1-9][0-9]{0,4})"
    if len(tokens) == 2 and tokens[0] == "threshold" and re.fullmatch(number, tokens[1]):
        value = int(tokens[1])
        if not DEVIATION_THRESHOLD_ORDINARY_MAX < value <= 65535:
            raise ValueError("tuning candidates threshold is 4001..65535")
        return {"request": "threshold", "value": value}
    if len(tokens) in (4, 5) and tokens[0] == "check" and re.fullmatch(number, tokens[3]):
        group = "control_settings" if tokens[1] == "control" else TUNING_GROUPS.get(tokens[1])
        names = CONTROL_FIELDS if group == "control_settings" else TUNING_FIELDS.get(group, ())
        value = int(tokens[3])
        if group is None or tokens[2] not in names or value > 65535:
            raise ValueError("tuning candidates check needs control|GROUP FIELD VALUE")
        address = None
        if len(tokens) == 5:
            if not re.fullmatch(number, tokens[4]) or not 1 <= int(tokens[4]) <= 247:
                raise ValueError("tuning candidates check address is 1..247")
            address = int(tokens[4])
        return {"request": "check", "group": group, "field": tokens[2], "value": value, "address": address}
    raise ValueError("tuning candidates requires check control|GROUP FIELD VALUE [address], threshold VALUE or reset")


# Wired bench 16 (D6/D12): the named position-limits install of the selected axis.
POSITION_LIMITS_DEFAULTS = {"max_rpm": 2000, "max_rate": 50000, "min_ramp": 100}
POSITION_LIMITS_MAX_RATE = 2560000  # 3000 rpm at subdivision 51200.
POSITION_LIMITS_SOURCES = ("default", "installed")
POSITION_LIMITS_CASE = r"[a-z0-9][a-z0-9_-]{0,14}"


def position_limits_arguments(tokens: tuple[str, ...]) -> dict:
    """``position limits`` [set RPM RATE RAMP case NAME | default]."""
    if not isinstance(tokens, tuple) or any(type(t) is not str for t in tokens):
        raise ValueError("position limits requires a tuple of tokens")
    if not tokens:
        return {"request": "show"}
    if tokens == ("default",):
        return {"request": "default"}
    number = r"(?:0|[1-9][0-9]{0,6})"
    if (len(tokens) == 6 and tokens[0] == "set" and tokens[4] == "case" and
            all(re.fullmatch(number, t) for t in tokens[1:4]) and re.fullmatch(POSITION_LIMITS_CASE, tokens[5])):
        rpm, rate, ramp = (int(t) for t in tokens[1:4])
        if not (1 <= rpm <= 3000 and 1 <= rate <= POSITION_LIMITS_MAX_RATE and ramp <= 2000):
            raise ValueError("position limits set values are outside the wire ranges")
        return {"request": "set", "limits": {"max_rpm": rpm, "max_rate": rate, "min_ramp": ramp}, "case": tokens[5]}
    raise ValueError("position limits requires set RPM RATE RAMP case NAME or default")


def position_speed_limit(subdivision: int, limits: dict) -> int:
    """The core's positionSpeedLimit: min(max_rpm, floor(max_rate x 60 / subdivision)), 0 when invalid."""
    if not 400 <= subdivision <= 51200 or not 1 <= limits["max_rpm"] <= 3000 or not limits["max_rate"] or \
            limits["min_ramp"] > 2000:
        return 0
    return min(limits["max_rpm"], limits["max_rate"] * 60 // subdivision)


def velocity_cell_rate(cell: dict) -> int:
    """|rpm| x subdivision / 60, rounded up (increments per second)."""
    return (abs(cell["rpm"]) * cell["subdivision"] + 59) // 60
# Wired bench 10 (D4): the PT pair experiment windows of an experimental image
# only; the production image refuses the route `unsupported` before TX.
EXPERIMENT_KINDS = ("pair_experiment",)
EXPERIMENT_WINDOWS = tuple(0x60 + 6 * n for n in range(16))
PARAMETER_WRITE_ERRORS = ("none", "cancelled", "readback_mismatch", "readback_failed", "write_rejected",
                          "write_not_transmitted", "write_unknown", "deadline", "readback_admission")
# Wired bench 08: input-start route. Every reply is synchronous: the call's
# result and reason, and the current session; poll with ``arm-inspect``.
INPUT_START_COMMANDS = {"arm-position": "arm position", "arm-home": "arm home", "arm-segment": "arm segment",
                        "arm-velocity": "arm velocity", "arm-pv": "arm pv", "arm-trigger": "arm trigger",
                        "arm-inspect": "arm inspect", "disarm": "disarm"}
INPUT_START_LAYOUTS = ("none", "pin3", "pv2-deadman", "pv-pt-mix", "pt2-deadman")
PV_LAYOUTS = ("pin3", "pv2-deadman", "pv-pt-mix")
PT_LAYOUTS = ("pin3", "pt2-deadman")
INPUT_START_PHASES = ("none", "staging", "armed", "triggering", "observing", "done")
INPUT_START_SOURCES = ("not_commanded", "active", "hold_elapsed", "quiesced_by_stop", "quiesced_by_disarm",
                       "quiesced_by_cancel", "off_requested", "port_failed")
INPUT_START_OUTCOMES = ("none", "attributed", "indeterminate", "no_start", "unattributed_motion", "second_start",
                        "stopped", "drive_fault", "transport_error", "deadline", "cancelled")
INPUT_START_EFFECTS = ("displacement", "endpoint", "home_completion", "velocity_run")
INPUT_START_COMPLETIONS = ("not_observed", "finite_stopped", "homed", "velocity_stopped")
INPUT_START_FURTHER = ("not_evaluated", "none_seen", "seen", "not_excluded")
INPUT_START_EVIDENCE = ("not_evaluated", "observed", "unconfirmed", "none_seen")
INPUT_START_MISSING = ("pre_edge_sample", "sample_lost", "spacing", "overwrite", "serial_start", "isolation",
                       "generation", "source_edge", "change_after_edge", "input_before_edge", "running_not_sampled")
INPUT_START_ROWS = ("L1", "L2", "L3", "L4", "L5", "L6", "L7", "M")
INPUT_START_WIDTH_MS = (20, 5000)
INPUT_START_POLL_MS = (20, 500)
INPUT_START_WINDOW_MS = (100, 30000)
INPUT_START_MAX_READ_AGE_MS = 1000


def input_start_arguments(command: str, tokens: tuple[str, ...]) -> dict:
    """Grammar of one input-start call, as the console checks it."""
    if command not in INPUT_START_COMMANDS or not isinstance(tokens, tuple) or any(type(t) is not str for t in tokens):
        raise ValueError("input start requires a tuple of tokens")
    ident = r"[1-9][0-9]{0,9}"
    if command in ("arm-inspect", "disarm"):
        if len(tokens) != 1 or not re.fullmatch(ident, tokens[0]) or int(tokens[0]) > 0xFFFFFFFF:
            raise ValueError(command + " requires one session ID")
        return {"action": "inspect" if command == "arm-inspect" else "disarm", "operation_id": int(tokens[0])}
    if command == "arm-trigger":
        if (len(tokens) != 3 or not re.fullmatch(ident, tokens[0]) or int(tokens[0]) > 0xFFFFFFFF or
                tokens[1] not in BENCH_OUTPUTS or not re.fullmatch(r"[0-9]{1,10}", tokens[2]) or int(tokens[2]) > 0xFFFFFFFF):
            raise ValueError("arm-trigger requires ID OUTPUT WIDTH_MS")
        return {"action": "trigger", "operation_id": int(tokens[0]), "output": tokens[1], "width_ms": int(tokens[2])}
    if command == "arm-segment":
        # Wired bench 13: arm segment xN relative|absolute RECORD [pin3|pt2-deadman] [group] [poll-ms N]
        # [window-ms N]; pin3 is the default (wired bench 21).
        if (len(tokens) < 3 or tokens[0] not in ("x0", "x1", "x2", "x3") or tokens[1] not in ("relative", "absolute") or
                not re.fullmatch(r"[1-9][0-9]?", tokens[2]) or int(tokens[2]) > 16):
            raise ValueError("arm-segment requires xN relative|absolute RECORD (1..16)")
        out = {"action": "arm", "kind": "segment", "terminal": tokens[0], "form": tokens[1], "record": int(tokens[2]),
               "layout": "pin3", "group": False, "poll_ms": 50, "window_ms": 10000}
        rest = list(tokens[3:])
    elif command in ("arm-velocity", "arm-pv"):
        # Wired bench 14: arm velocity xN | arm pv xN RECORD LAYOUT [group], then [poll-ms N] [window-ms N];
        # velocity is selected axis only.
        pv = command == "arm-pv"
        if (not tokens or tokens[0] not in ("x0", "x1", "x2", "x3") or
                (pv and (len(tokens) < 3 or not re.fullmatch(r"[1-9][0-9]?", tokens[1]) or int(tokens[1]) > 16 or
                         tokens[2] not in PV_LAYOUTS))):
            raise ValueError(command + " requires xN" + (" RECORD (1..16) pin3|pv2-deadman|pv-pt-mix" if pv else ""))
        out = {"action": "arm", "kind": "pv" if pv else "velocity", "terminal": tokens[0], "group": False,
               "poll_ms": 50, "window_ms": 10000}
        if pv:
            out.update(record=int(tokens[1]), layout=tokens[2])
        rest = list(tokens[3 if pv else 1:])
    elif command != "arm-position":
        if len(tokens) != 1 or tokens[0] not in ("x0", "x1", "x2", "x3"):
            raise ValueError(command + " requires one terminal")
        return {"action": "arm", "kind": command[4:], "terminal": tokens[0]}
    else:
        if (len(tokens) < 4 or tokens[0] not in ("x0", "x1", "x2", "x3") or tokens[1] not in ("relative", "absolute", "absolute-by")
                or not re.fullmatch(r"-?[0-9]{1,9}", tokens[2]) or abs(int(tokens[2])) > 0x0FFFFFFF or
                not re.fullmatch(r"[1-9][0-9]{0,3}", tokens[3]) or int(tokens[3]) > 3000):
            raise ValueError("arm-position requires xN relative|absolute|absolute-by VALUE RPM")
        out = {"action": "arm", "kind": "position", "terminal": tokens[0], "form": tokens[1], "value": int(tokens[2]),
               "rpm": int(tokens[3]), "group": False, "poll_ms": 50, "window_ms": 10000}
        rest = list(tokens[4:])
    seen = set()
    while rest:
        token = rest.pop(0)
        if token in seen or (token in PT_LAYOUTS and seen & set(PT_LAYOUTS)):
            raise ValueError("duplicate " + token)
        seen.add(token)
        if token in PT_LAYOUTS and out["kind"] == "segment":
            out["layout"] = token
        elif token == "group" and (out["kind"] in ("segment", "pv") or (out["kind"] == "position" and tokens[1] != "absolute")):
            out["group"] = True
        elif token in ("poll-ms", "window-ms") and rest and re.fullmatch(r"[0-9]{1,5}", rest[0]):
            low, high = INPUT_START_POLL_MS if token == "poll-ms" else INPUT_START_WINDOW_MS
            value = int(rest.pop(0))
            if not low <= value <= high:
                raise ValueError(token + " out of range")
            out[token.replace("-", "_")] = value
        else:
            raise ValueError("unexpected token " + token)
    return out


def parameter_write_arguments(command: str, tokens: tuple[str, ...]) -> dict:
    """``home restore SNAPSHOT_ID``, ``velocity restore SNAPSHOT_ID`` or ``... inspect``;
    ``driver experiment pair FIRST W0 W1 | pair FIRST restore SNAPSHOT_ID |
    inspect`` (PT pair windows of an experimental image, wired bench 10)."""
    if command not in PARAMETER_WRITE_COMMANDS or not isinstance(tokens, tuple) or \
            any(type(t) is not str for t in tokens):
        raise ValueError("parameter write requires a tuple of tokens")
    if tokens == ("inspect",):
        return {"action": "inspect"}
    if command == "velocity-jog":
        # Wired bench 14: velocity jog set SPEED ACCEL DECEL (0x001D/3, no start).
        number = r"(?:0|[1-9][0-9]{0,3})"
        if (len(tokens) == 4 and tokens[0] == "set" and re.fullmatch(r"-?" + number, tokens[1]) and
                abs(int(tokens[1])) <= 3000 and all(re.fullmatch(number, t) and int(t) <= 2000 for t in tokens[2:])):
            speed = int(tokens[1])
            return {"action": "write", "kind": "velocity_jog_set", "words": [speed & 0xFFFF, int(tokens[2]), int(tokens[3])]}
        raise ValueError("velocity jog requires set SPEED ACCEL DECEL or inspect")
    if command == "driver-experiment":
        number = r"(?:0|[1-9][0-9]{0,4})"
        if len(tokens) == 4 and tokens[0] == "pair" and re.fullmatch(number, tokens[1]) and \
                int(tokens[1]) in EXPERIMENT_WINDOWS:
            if tokens[2] == "restore" and re.fullmatch(r"[1-9][0-9]{0,9}", tokens[3]) and int(tokens[3]) <= 0xFFFFFFFF:
                return {"action": "write", "kind": "pair_experiment", "first": int(tokens[1]), "snapshot_id": int(tokens[3])}
            if re.fullmatch(number, tokens[2]) and re.fullmatch(number, tokens[3]) and \
                    int(tokens[2]) <= 0xFFFF and int(tokens[3]) <= 0xFFFF:
                return {"action": "write", "kind": "pair_experiment", "first": int(tokens[1]), "snapshot_id": 0,
                        "words": [int(tokens[2]), int(tokens[3])]}
        raise ValueError("driver experiment requires pair FIRST W0 W1, pair FIRST restore ID or inspect")
    if len(tokens) != 1 or not re.fullmatch(r"[1-9][0-9]{0,9}", tokens[0]) or int(tokens[0]) > 0xFFFFFFFF:
        raise ValueError("restore requires the operation ID of an earlier checked read")
    return {"action": "write", "snapshot_id": int(tokens[0])}


def motion_profile_arguments(tokens: tuple[str, ...]) -> str:
    """One explicit profile operation; inspection never repeats a motor write."""
    if not isinstance(tokens, tuple) or len(tokens) != 1 or tokens[0] not in ("read", "inspect", "restore", "forget"):
        raise ValueError("motion-profile requires read, inspect, restore or forget")
    return tokens[0]


PROFILE_ARCHIVE_SCHEMA = "MotorControlRS.position-profile.v1"
PROFILE_ARCHIVE_BYTES = 4096


def target_pair_arguments(tokens: tuple[str, ...]) -> dict:
    """Explicit native values for an update, or the pinned update ID for restore and settlement."""
    if (not isinstance(tokens, tuple) or len(tokens) not in (4, 5)
            or any(type(t) is not str for t in tokens) or tokens[-1] != "triggers-inhibited"
            or not re.fullmatch(r"[0-9]+", tokens[1]) or not 1 <= int(tokens[1]) <= 247):
        raise ValueError("target-pair requires a drive address and confirmed trigger inhibition")
    args = dict(pair_kind=tokens[0], address=int(tokens[1]))
    if tokens[0] == "update" and len(tokens) == 5:
        if any(not re.fullmatch(r"-?[0-9]+", t) or abs(int(t)) > 0x0FFFFFFF for t in tokens[2:4]):
            raise ValueError("target-pair requires expected and requested native pulses within the active range")
        return dict(args, expected=int(tokens[2]), requested=int(tokens[3]))
    if (tokens[0] not in ("restore", "settle") or len(tokens) != 4
            or not re.fullmatch(r"[0-9]+", tokens[2]) or not 1 <= int(tokens[2]) <= 0xFFFFFFFF):
        raise ValueError("target-pair restore or settle requires the original update ID")
    return dict(args, source_id=int(tokens[2]))


def active_target_in_range(w0: int, w1: int, order: int) -> bool:
    bits = (w0 << 16 | w1) if order == 0 else (w1 << 16 | w0)
    target = bits if bits < 0x80000000 else bits - 0x100000000
    return -0x0FFFFFFF <= target <= 0x0FFFFFFF


def profile_stage_arguments(tokens: tuple[str, ...]) -> dict:
    """Five raw candidate words, explicit order/address and optional raw identity."""
    if (not isinstance(tokens, tuple) or len(tokens) not in (7, 9) or
            any(type(token) is not str or not token.isascii() or not token.isdigit() for token in tokens)):
        raise ValueError("motion-profile stage requires ACC DEC RPM W0 W1 ORDER ADDRESS [MODEL FIRMWARE]")
    values = [int(token) for token in tokens]
    if any(value > limit for value, limit in zip(values, (2000, 2000, 3000, 65535, 65535, 1, 247, 65535, 65535))):
        raise ValueError("motion-profile stage value is outside its native range")
    if values[6] < 1:
        raise ValueError("motion-profile stage address must be within 1..247")
    if not active_target_in_range(*values[3:6]):
        raise ValueError("motion-profile stage target_range")
    result = dict(words=values[:5], order=values[5], address=values[6])
    if len(values) == 9:
        result.update(model=values[7], firmware=values[8])
    return result


def profile_archive(data: dict, *, stage: bool = False) -> dict:
    """Validate file data without treating it as current drive evidence."""
    required = {"schema", "address", "order", "words"}
    if (not isinstance(data, dict) or set(data) not in (required, required | {"model", "firmware"}) or
            data.get("schema") != PROFILE_ARCHIVE_SCHEMA):
        raise ValueError("invalid position-profile archive schema or fields")
    if type(data["address"]) is not int or not 1 <= data["address"] <= 247:
        raise ValueError("invalid position-profile archive address")
    if type(data["order"]) is not int or data["order"] not in (0, 1):
        raise ValueError("invalid position-profile archive order")
    if (not isinstance(data["words"], list) or len(data["words"]) != 6 or
            any(type(word) is not int or not 0 <= word <= 65535 for word in data["words"])):
        raise ValueError("position-profile archive needs six raw uint16 words")
    for key in ("model", "firmware"):
        if key in data and (type(data[key]) is not int or not 0 <= data[key] <= 65535):
            raise ValueError("invalid position-profile archive " + key)
    result = dict(data, words=list(data["words"]))
    if stage:
        profile_stage_arguments(profile_archive_arguments(result))
    return result


def profile_archive_arguments(data: dict) -> tuple[str, ...]:
    """The archived start word is advisory and never sent in the candidate leaf."""
    values = [*data["words"][1:], data["order"], data["address"]]
    if "model" in data:
        values.extend((data["model"], data["firmware"]))
    return tuple(str(value) for value in values)


def load_profile_archive(path: Path) -> dict:
    with Path(path).open("rb") as stream:
        raw = stream.read(PROFILE_ARCHIVE_BYTES + 1)
    if len(raw) > PROFILE_ARCHIVE_BYTES:
        raise ValueError("position-profile archive exceeds 4096 bytes")
    return profile_archive(json.loads(raw.decode("utf-8"), object_pairs_hook=unique_object,
                                      parse_constant=invalid_constant), stage=True)


def save_profile_archive(path: Path, data: dict) -> None:
    data = profile_archive(data)  # Raw reads remain exportable outside typed target range.
    with Path(path).open("x", encoding="utf-8", newline="\n") as stream:
        json.dump(data, stream, indent=2)
        stream.write("\n")


def wiring_arguments(tokens: tuple[str, ...]) -> tuple[str, int] | None:
    """Declared host wiring only; no drive assignment or observed level changes."""
    if not isinstance(tokens, tuple) or any(type(token) is not str for token in tokens):
        raise ValueError("wiring requires a tuple of exact terminal/disposition tokens")
    if not tokens:
        return None
    terminals = ("x0", "x1", "x2", "x3", "y0", "y1")
    dispositions = ("unknown", "unconnected", "connected")
    if len(tokens) != 2 or tokens[0] not in terminals or tokens[1] not in dispositions:
        raise ValueError("wiring requires x0..x3|y0..y1 unknown|unconnected|connected")
    return tokens[0], dispositions.index(tokens[1])


# Board fixture declaration (examples/common/FixtureWiring.h). Values are the
# console's wiring codes: 0 unknown, 1 unconnected, 2 connected.
WIRING_SOURCES = ("default", "board", "host", "invalid_table")
FIXTURE_STATES = ("absent", "applied", "invalid")
WIRING_CONNECTED = 2


def check_wiring_sources(values: list, sources, board, *, fixture: str | None = None) -> str | None:
    """Return the first inconsistency between declarations, their sources and
    the board declaration, or None. values lists X0..X3 then Y0..Y1."""
    if not isinstance(sources, list) or len(sources) != len(values) or any(s not in WIRING_SOURCES for s in sources):
        return "missing or unknown declaration source"
    if board is not None:
        if (not isinstance(board, dict) or set(board) != {"inputs", "outputs"} or
                not all(isinstance(board[k], list) and len(board[k]) == n and
                        all(type(v) is int and v in (1, 2) for v in board[k]) for k, n in (("inputs", 4), ("outputs", 2)))):
            return "invalid board declaration"
    expected = None if board is None else board["inputs"] + board["outputs"]
    for index, (value, source) in enumerate(zip(values, sources)):
        if source == "board" and (expected is None or value != expected[index]):
            return "board source without the board value"
        if source == "invalid_table" and value != 0:
            return "invalid table source with a declared value"
        if source == "default" and value not in (0, 1):
            return "default source with a connected value"
    if fixture is not None:
        if fixture == "invalid" and (board is not None or any(s not in ("invalid_table", "host") for s in sources)):
            return "invalid table with board or default declarations"
        if fixture == "absent" and (board is not None or any(s in ("board", "invalid_table") for s in sources)):
            return "absent table with board or invalid-table declarations"
        if fixture == "applied" and "invalid_table" in sources:
            return "applied table with invalid-table declarations"
        if fixture == "applied" and board is not None and "default" in sources:
            return "listed address with default declarations"
    return None


def board_declares_connected(reply: dict) -> bool:
    """True when the board declaration of the replying address marks any terminal
    CONNECTED, whatever the current session declaration or its source."""
    board = reply.get("board")
    return isinstance(board, dict) and WIRING_CONNECTED in (board.get("inputs", []) + board.get("outputs", []))


# Bench fixture outputs and input (docs/bench_io.md). Local GPIO only.
BENCH_OUTPUTS = ("relay1", "relay2", "mosfet1", "mosfet2")
BENCH_MAX_HOLD_MS = 60000
BENCH_OFF_REASONS = ("none", "boot", "hold_elapsed", "hold_elapsed_late", "request", "motor_stop", "timer_fault")
BENCH_RECENT_EDGES = 16


def bench_arguments(tokens: tuple[str, ...]) -> dict:
    """Bench outputs/input request; local GPIO only, never motor traffic."""
    if not isinstance(tokens, tuple) or any(type(token) is not str for token in tokens):
        raise ValueError("bench requires a tuple of exact tokens")
    if not tokens:
        return {"op": "show"}
    hold = tokens[2] if len(tokens) == 3 else ""
    if (tokens[0] == "on" and len(tokens) == 3 and tokens[1] in BENCH_OUTPUTS and hold.isascii() and
            hold.isdigit() and hold == str(int(hold)) and 1 <= int(hold) <= BENCH_MAX_HOLD_MS):
        return {"op": "on", "output": tokens[1], "hold_ms": int(hold)}
    if tokens == ("off",):
        return {"op": "off_all"}
    if len(tokens) == 2 and tokens[0] == "off" and tokens[1] in BENCH_OUTPUTS:
        return {"op": "off", "output": tokens[1]}
    if tokens == ("clear",):
        return {"op": "clear"}
    raise ValueError("bench requires no arguments, on relay1|relay2|mosfet1|mosfet2 1..60000, off [OUTPUT] or clear")


def communication_arguments(tokens: tuple[str, ...]) -> dict:
    """Finite exact-candidate operations, never raw register writes or scans."""
    if not isinstance(tokens, tuple) or any(type(v) is not str for v in tokens):
        raise ValueError("communication arguments require a tuple of strings")
    if tokens in ((), ("inspect",), ("finish",)):
        return {"action": 6 if tokens == ("finish",) else -1}
    if len(tokens) == 2 and tokens[0] in ("host", "confirm") and tokens[1] in ("before", "requested"):
        return {"action": (2 if tokens[0] == "host" else 4) + (tokens[1] == "requested")}
    if len(tokens) not in (3, 4) or tokens[0] not in ("plan", "begin"):
        raise ValueError("communication requires inspect, plan/begin FIELD VALUE [address], host/confirm before/requested or finish")
    field, raw = tokens[1:3]
    if field == "address" and raw.isascii() and raw.isdigit() and 1 <= int(raw) <= 247:
        value, reg = int(raw), 0x13
    elif field == "baud" and raw.isascii() and raw.isdigit() and int(raw) in HOST_BAUDS:
        value, reg = (115200, 38400, 19200, 9600).index(int(raw)), 0x14
    elif field == "format" and raw in HOST_FORMATS:
        value, reg = HOST_FORMATS.index(raw), 0x15
    else:
        raise ValueError("invalid communication field or value")
    result = dict(action=0 if tokens[0] == "plan" else 1, field=field, value=value, register=reg)
    if len(tokens) == 4:
        if not tokens[3].isascii() or not tokens[3].isdigit() or not 1 <= int(tokens[3]) <= 247:
            raise ValueError("communication target address must be 1..247")
        result["address"] = int(tokens[3])
    return result


PERSISTENCE_WITNESS = {"baseline": 6, "marker": 7, "restart": 8, "restore": 9}
SAVE_QUIET_US = 2_000_000


def _witness_arguments(tokens: tuple[str, ...]) -> dict:
    """A stored observation or an explicit action on this SAVE and marker."""
    def decimal(index, high=0xFFFFFFFF, low=1):
        if not re.fullmatch(r"[0-9]{1,20}", tokens[index]) or not low <= int(tokens[index]) <= high:
            raise ValueError(f"invalid persistence {verb} argument {index}")
        return int(tokens[index])

    verb = tokens[0]
    if len(tokens) != {"baseline": 10, "marker": 5, "restart": 8, "restore": 8}[verb]:
        raise ValueError("invalid persistence " + verb + " arguments")
    args = dict(action=PERSISTENCE_WITNESS[verb], address=decimal(1, 247), boot_id=decimal(-1, 0xFFFFFFFFFFFFFFFF))
    if verb == "baseline":
        if tokens[3] != "stored" or decimal(4) == decimal(2):
            raise ValueError("baseline requires distinct stored SOURCE US SPEED ACCEL DECEL BOOT")
        return dict(args, snapshot_id=decimal(2), baseline_source=decimal(4), baseline_us=decimal(5, 0xFFFFFFFFFFFFFFFF),
                    stored=[decimal(6, 3000), decimal(7, 2000, 0), decimal(8, 2000, 0)])
    if verb == "marker":
        return dict(args, save_id=decimal(2), speed=decimal(3, VELOCITY_LEGACY_MAX_RPM))
    if decimal(5) in (decimal(2), decimal(3)):
        raise ValueError("power observation source must differ from the SAVE and marker")
    if tokens[4] != ("power-cycle" if verb == "restart" else "no-restart"):
        raise ValueError("restart requires power-cycle and restore requires no-restart")
    return dict(args, save_id=decimal(2), marker_id=decimal(3), power_cycle=verb == "restart",
                observation_source=decimal(5), observed_us=decimal(6, 0xFFFFFFFFFFFFFFFF))


def witness_matches(expected: dict, witness: dict) -> bool:
    """The setter receipt appears only after the owner has checked the prior."""
    marker = witness.get("marker") or {}
    return (isinstance(marker, dict) and
            all(witness.get(k) == v for k, v in expected.items() if k not in ("action", "speed", "marker_id"))
            and ("marker_id" not in expected or marker.get("operation_id") == expected["marker_id"])
            and ("speed" not in expected or not marker or
                 isinstance(marker.get("words"), list) and marker["words"][:1] == [expected["speed"]]))


def persistence_arguments(tokens: tuple[str, ...]) -> dict:
    """Explicit bounded save/restore workflow; snapshot and verify only read."""
    if not isinstance(tokens, tuple) or any(type(v) is not str for v in tokens):
        raise ValueError("persistence arguments require a tuple of strings")
    if tokens in ((), ("inspect",), ("verify",), ("finish",), ("snapshot",)):
        return {"action": {"verify": 2, "finish": 3, "snapshot": 4}.get(tokens[0] if tokens else "inspect", -1)}
    if tokens == ("host", "before"):
        return {"action": 5}
    if tokens[0] in PERSISTENCE_WITNESS:
        return _witness_arguments(tokens)
    if len(tokens) != 2 or tokens[0] not in ("plan", "begin") or tokens[1] not in ("save", "factory-restore"):
        raise ValueError("persistence requires inspect, snapshot, plan/begin save/factory-restore, verify, host before or finish")
    return dict(action=0 if tokens[0] == "plan" else 1, kind=tokens[1], register=45,
                value=66 if tokens[1] == "save" else 65)


# Wired bench 17: stated communication and persistence facts (local, no bus
# traffic) and the custom node record and restore (0x0013) of a persistence
# snapshot's lease. JOG witness steps use the persistence session itself.
COMMISSIONING_ROUTES = {**{"communication-qualification-" + a: "communication qualification " + a
                           for a in ("install", "inspect", "revoke")},
                        **{"persistence-qualification-" + a: "persistence qualification " + a
                           for a in ("install", "inspect", "revoke")},
                        "persistence-node": "persistence node"}
COMMUNICATION_FACTS = ("stationary", "effects", "route-back", "dip-off")
PERSISTENCE_FACTS = ("stationary", "effects", "route-back", "complete-backup")
FACT_VALIDITIES = ("none", "valid", "expired", "binding_changed", "configuration_changed", "host_changed")
FACT_REFUSALS = QUALIFICATION_FACT_REFUSALS | frozenset({
    "invalid_token", "invalid_kind", "invalid_baud", "invalid_format", "invalid_field", "invalid_address",
    "invalid_arguments", "busy", "invalid", "unavailable", "axis_configuration_unknown", "recommissioning_unavailable"})
NODE_ERRORS = ("none", "readback_mismatch", "readback_failed", "write_rejected", "write_not_transmitted",
               "write_unknown", "deadline", "readback_admission")
NODE_REFUSALS = ADMISSION_FAILURES | frozenset({
    "lease_required", "snapshot_required", "node_record_required", "wrong_target", "record_mismatch",
    "source_mismatch", "dip_fact_required", "dip_evidence_stale", "dip_not_governing", "word_unchanged",
    "already_attempted"})


def _hex_token(token: str) -> int:
    if not re.fullmatch(r"[0-9a-fA-F]{1,8}", token) or not int(token, 16):
        raise ValueError("a token is 1..8 hex digits, nonzero")
    return int(token, 16)


def commissioning_arguments(command: str, tokens: tuple[str, ...]) -> dict:
    """Exact grammar of the wired bench 17 routes; the firmware names any missing fact."""
    if command not in COMMISSIONING_ROUTES or not isinstance(tokens, tuple) or any(type(t) is not str for t in tokens):
        raise ValueError("commissioning route requires a known command and a tuple of strings")
    def integer(token, low, high):
        if not token.isascii() or not token.isdigit() or not low <= int(token) <= high:
            raise ValueError("commissioning value is outside its range")
        return int(token)
    if command.endswith(("-inspect", "-revoke")):
        if tokens:
            raise ValueError("qualification inspect/revoke take no arguments")
        return dict(action=command.rsplit("-", 1)[1])
    if command == "communication-qualification-install":
        if len(tokens) < 3:
            raise ValueError("communication qualification install requires FIELD VALUE FACT...")
        field, raw, facts = tokens[0], tokens[1], tokens[2:]
        if field == "address":
            value, register = integer(raw, 1, 247), 0x13
        elif field == "baud" and raw.isascii() and raw.isdigit() and int(raw) in HOST_BAUDS:
            value, register = (115200, 38400, 19200, 9600).index(int(raw)), 0x14
        elif field == "format" and raw in HOST_FORMATS:
            value, register = HOST_FORMATS.index(raw), 0x15
        else:
            raise ValueError("invalid communication field or value")
        if len(facts) != len(set(facts)) or any(f not in COMMUNICATION_FACTS for f in facts):
            raise ValueError("communication facts must be distinct names from " + ", ".join(COMMUNICATION_FACTS))
        return dict(action="install", field=field, value=value, register=register, facts=tuple(facts))
    if command == "persistence-qualification-install":
        if not tokens or tokens[0] not in ("save", "factory-restore"):
            raise ValueError("persistence qualification install requires save or factory-restore")
        rest = list(tokens[1:])
        if rest.count("backup") != 1 or rest.index("backup") + 1 >= len(rest):
            raise ValueError("persistence facts require exactly one backup TOKEN")
        at = rest.index("backup")
        token = _hex_token(rest[at + 1])
        facts = rest[:at] + rest[at + 2:]
        if len(facts) != len(set(facts)) or any(f not in PERSISTENCE_FACTS for f in facts):
            raise ValueError("persistence facts must be distinct names from " + ", ".join(PERSISTENCE_FACTS))
        return dict(action="install", kind=tokens[0], backup_token=token, facts=tuple(facts))
    if tokens in (("inspect",), ("record",)):
        return dict(action=tokens[0])
    if len(tokens) not in (3, 4) or tokens[0] != "restore" or tokens[3:] not in ((), ("dip-observed",)):
        raise ValueError("persistence node requires inspect, record or restore WORD SOURCE [dip-observed]")
    return dict(action="restore", value=integer(tokens[1], 0, 255), source=integer(tokens[2], 1, 0xFFFFFFFF),
                dip_observed=len(tokens) == 4)


def host_arguments(arguments: tuple[str, ...]) -> dict:
    """Only reviewed host tuples; no device configuration or recovery is implied."""
    if not isinstance(arguments, tuple) or any(type(t) is not str for t in arguments):
        raise ValueError("host arguments require ASCII tokens")
    if arguments in ((), ("caps",), ("restore",)):
        return {"restore": arguments == ("restore",)}
    if len(arguments) == 2 and arguments[0] == "baud":
        candidate = {"baud": arguments[1]}
    elif len(arguments) == 2 and arguments[0] == "fmt":
        candidate = {"format": arguments[1]}
    elif len(arguments) == 3 and arguments[0] == "set":
        candidate = {"baud": arguments[1], "format": arguments[2]}
    else:
        raise ValueError("host requires baud RATE, fmt FORMAT, set RATE FORMAT, restore or caps")
    if "baud" in candidate:
        value = candidate["baud"]
        if not re.fullmatch(r"[0-9]+", value) or len(value) > 6 or int(value) not in HOST_BAUDS:
            raise ValueError("host baud is outside reviewed tuples")
        candidate["baud"] = int(value)
    if "format" in candidate and candidate["format"] not in HOST_FORMATS:
        raise ValueError("host format is outside reviewed tuples")
    return candidate


def host_timing(baud: int, fmt: str) -> dict:
    """Independent integer bounds for the reviewed host policy, not qualification."""
    if baud not in HOST_BAUDS or fmt not in HOST_FORMATS:
        raise ValueError("unreviewed host tuple")
    bits = 10 if fmt == "8N1" else 11
    ceil = lambda numerator, denominator: (numerator + denominator - 1) // denominator
    gap15 = 750 if baud > 19200 else ceil(bits * 3000000, baud * 2)
    gap35 = 1750 if baud > 19200 else ceil(bits * 7000000, baud * 2)
    maximum = ceil(bits * 100000000, baud * 98)
    return dict(character_min_us=bits * 100000000 // (baud * 102), character_max_us=maximum,
                stop_guard_us=ceil((2 if fmt == "8N2" else 1) * 100000000, baud * 98) + 2, capture_period_us=20,
                gap15_us=gap15, gap35_us=gap35,
                reply_gap_us=304 if baud == 115200 else 912 if (baud, fmt) == (38400, "8N1") else gap35,  # D17, D20.
                response_timeout_us=200000, request_timeout_us=500000,
                recovery_guard_us=500000, tx_timeout_us=max(20000, 32 * maximum + 10040))
ACTION_COMMANDS = ("enable", "motor-release", "alarm-clear", "stop", "position-clear")
MOVE_COMMANDS = ("move-relative", "move-absolute", "move-angle")


def position_interrupt_arguments(tokens: tuple[str, ...]) -> int:
    """Select one existing operation; no target/profile or setup changes are allowed."""
    if (not isinstance(tokens, tuple) or len(tokens) != 1 or type(tokens[0]) is not str or
            re.fullmatch(r"[0-9]{1,10}", tokens[0]) is None or not 1 <= int(tokens[0]) <= 0xFFFFFFFF):
        raise ValueError("position-interrupt requires one original operation ID within 1..4294967295")
    return int(tokens[0])
DRIVER_FIELDS = ("direction", "subdivision", "word-order", "soft-limit", "over-limit", "interruption", "position-mode", "positive-limit", "negative-limit")
DRIVER_REGISTERS = (0x10, 0x11, 0x19, 0x18, 0x17, 0x51, 0x50)
PAIR_FIELDS = (128, 256)  # Soft-limit pairs 0x0037/2 and 0x0039/2 (wired bench 10, D10).
PT_TARGET_FIELD = 1 << 22  # Stored PT target pair 0x0060 + 6(n-1)/2 (wired bench 13 W0a, 21 W0b/W0c, D10): alone, order 0, signed.
IO_FIELDS = ("input-polarity", "x0", "x1", "x2", "x3", "output-polarity", "y0", "y1", "custom")
IO_REGISTERS = (0x40, 0x41, 0x42, 0x43, 0x44, 0x4B, 0x4C, 0x4D, 0x4F)
CONTROL_FIELDS = ("algorithm", "encoder-resolution", "maximum-effective-current", "closed-maximum-current", "closed-base-current", "open-maximum-current", "lock-current", "lock-delay")
CONTROL_REGISTERS = tuple(range(0x100, 0x108))
CONTROL_WINDOWS = ((0x100, 4), (0x104, 4))
TUNING_GROUPS = {"filters": "filters", "current-loop": "current_loop", "la": "la", "collision": "collision"}
TUNING_FIELDS = {"filters": ("input-filter", "pulse-low-pass", "deviation-threshold", "arrival-window", "arrival-time", "pulse-mean"),
                 "current_loop": ("multiplier", "kp", "ki", "kc"),
                 "la": ("kp1", "kv1", "node1", "kp2", "kv2", "node2", "kvf", "position-ki"),
                 "collision": ("threshold", "current")}
TUNING_REGISTERS = {"filters": tuple(range(0x108, 0x10E)), "current_loop": tuple(range(0x10E, 0x112)),
                    "la": tuple(range(0x112, 0x11A)), "collision": (0x122, 0x123)}
TUNING_WINDOWS = {"filters": ((0x108, 4), (0x10C, 2)), "current_loop": ((0x10E, 4),),
                  "la": ((0x112, 4), (0x116, 4)), "collision": ((0x122, 2),)}
TUNING_RANGES = {"filters": ((0, 65535), (0, 1024), (1, 65535), (1, 256), (0, 200), (0, 512)),
                 "current_loop": ((0, 65535),) * 4, "la": ((0, 65535),) * 8,
                 "collision": ((200, 4000), (20, 100))}
IO_WINDOWS = ((0x40, 5), (0x4B, 3), (0x4F, 1))
DRIVER_PROGRESS_COLUMNS = ["field", "register", "previous", "requested", "acknowledged", "readback_known", "readback", "active_known", "active", "execution"]
DRIVER_EVIDENCE_COLUMNS = ["step", "register", "count", "write", "event", "raw_hex", "received_length", "tx_accepted", "tx_complete", "response_confirmed", "qualified", "execution_unknown", "earliest_us", "latest_us", "delivered_us", "transport_detail", "status", "detail", "frame_error", "attempted_us"]


SEGMENT_GROUPS = {"position": "position_segment", "speed": "speed_segment", "start": "segment_start_speed"}


def position_start_speed_arguments(arguments: tuple[str, ...]) -> int:
    """One native 0..3000 word; selected-axis command, without unit conversion."""
    if (not isinstance(arguments, tuple) or len(arguments) != 1 or
            type(arguments[0]) is not str or re.fullmatch(r"[0-9]{1,10}", arguments[0]) is None or
            int(arguments[0]) > 3000):
        raise ValueError("position start speed requires one native integer within 0..3000")
    return int(arguments[0])


def homing_auxiliary_arguments(arguments: tuple[str, ...]) -> int:
    """One enumerated auxiliary choice 0..11, never a set of independent flags."""
    if (not isinstance(arguments, tuple) or len(arguments) != 1 or
            type(arguments[0]) is not str or re.fullmatch(r"[0-9]{1,10}", arguments[0]) is None or
            int(arguments[0]) > 11):
        raise ValueError("homing auxiliary requires one enumerated choice within 0..11")
    return int(arguments[0])


def segment_arguments(arguments: tuple[str, ...]) -> tuple[str, int, dict]:
    """Bounded record configuration; no execution command exists."""
    if not isinstance(arguments, tuple) or len(arguments) < 3 or arguments[0] not in SEGMENT_GROUPS or not re.fullmatch(r"[0-9]+", arguments[1]):
        raise ValueError("segment requires position|speed|start INDEX read|set")
    index = int(arguments[1])
    if not 1 <= index <= 16: raise ValueError("segment index outside 1..16")
    group = SEGMENT_GROUPS[arguments[0]]
    return group, index, driver_arguments(arguments[2:], group)


def tuning_arguments(arguments: tuple[str, ...]) -> tuple[str, dict]:
    """Named native groups only; physical scales and legacy access stay guarded."""
    if not isinstance(arguments, tuple) or len(arguments) < 2 or arguments[0] not in TUNING_GROUPS:
        raise ValueError("tuning requires filters|current-loop|la|collision read|set")
    group = TUNING_GROUPS[arguments[0]]
    return group, driver_arguments(arguments[1:], group)


def driver_arguments(arguments: tuple[str, ...], group: str = "drive") -> dict:
    """Strict typed profile grammar; value semantics remain in the public API."""
    if (not isinstance(arguments, tuple) or not 1 <= len(arguments) <= 19 or
            any(type(token) is not str or not token or any(ord(c) < 33 or ord(c) > 126 for c in token) for token in arguments)):
        raise ValueError("driver requires bounded ASCII tokens")
    if group not in ("drive", "io", "control_settings", *SEGMENT_GROUPS.values(), *TUNING_FIELDS):
        raise ValueError("unknown settings group")
    if arguments == ("read",):
        return {}
    if arguments[0] != "set" or len(arguments) < 3 or len(arguments) % 2 != 1:
        raise ValueError("driver requires read or complete set field/integer pairs")
    names = TUNING_FIELDS[group] if group in TUNING_FIELDS else CONTROL_FIELDS if group == "control_settings" else IO_FIELDS if group == "io" else ("value",) if group == "segment_start_speed" else ("speed", "acceleration", "deceleration", "target") if group == "position_segment" else ("speed", "acceleration", "deceleration") if group == "speed_segment" else DRIVER_FIELDS
    result = {}
    for index in range(1, len(arguments), 2):
        field, value = arguments[index:index + 2]
        if group == "io" and field in ("x0", "x1", "x2", "x3", "y0", "y1") and value == "none":
            value = "0"
        if group == "control_settings" and field == "algorithm":
            value = {"open-loop": "1", "algorithm-1": "2"}.get(value, value)
        if field not in names or field in result or not re.fullmatch(r"-?[0-9]+", value):
            raise ValueError("driver field is unknown, repeated or not an integer")
        number = int(value)
        if not (-2**63 <= number < 2**63 if field in ("positive-limit", "negative-limit", "target") else -2**31 <= number < 2**31 if field in ("speed", "value") else 0 <= number <= 65535):
            raise ValueError("driver integer exceeds installed API storage")
        result[field] = number
    return result


PROFILE_OPERATIONS = ("motion-profile-stage", "target-pair")


def operation_quota(command):
    return command if command in ("stop", "recover", "group-stop", *PROFILE_OPERATIONS) else "ordinary"


def group_arguments(command: str, tokens: tuple[str, ...]) -> dict:
    """Exact drive-group grammar, checked before transmission. Never raw frames."""
    if (command not in GROUP_KINDS and command not in (*GROUP_LOCAL, *GROUP_START_SPEED, "group-axis", "group-plan-submit") or
            not isinstance(tokens, tuple) or any(type(token) is not str or not token or
            any(ord(char) < 33 or ord(char) > 126 for char in token) for token in tokens)):
        raise ValueError("group arguments require a tuple of bounded ASCII tokens")
    if command in ("group-show", "group-status", "group-clear", "group-read-state", "group-plan-show", "group-plan-clear", "group-plan-submit"):
        if tokens:
            raise ValueError(f"{command} takes no arguments")
        return {}
    if command in GROUP_START_SPEED:
        fields = ("address", "declaration", "binding_generation", "configuration_generation",
                  "serial_generation", "raw_word", "minimum_rpm")
        if command == "group-start-speed-inspect":
            fields = fields[:1]
        if len(tokens) != len(fields) or any(not re.fullmatch(r"[0-9]{1,10}", t) for t in tokens):
            raise ValueError(f"{command} requires " + " ".join(fields))
        values = dict(zip(fields, map(int, tokens)))
        if (not 1 <= values["address"] <= 247 or any(not 1 <= values[k] <= 0xFFFFFFFF for k in fields[1:5])
                or values.get("raw_word", 0) > 3000 or not 1 <= values.get("minimum_rpm", 1) <= 3000):
            raise ValueError("invalid group address, declaration, generation, word or minimum rpm")
        return values
    if command == "group-plan-begin":
        core = tokens
        start = "staged"
        if core[:1] == ("start",):
            if len(core) < 2 or core[1] not in GROUP_START_MODES:
                raise ValueError("group plan start requires staged or sequential")
            start, core = core[1], core[2:]
        if core[:1] != ("on-failure",) or core[1:] not in GROUP_POLICIES:
            raise ValueError("group plan requires an explicit on-failure policy")
        return dict(start=start, on_failure=GROUP_POLICIES[core[1:]])
    if command == "group-plan-add":
        if (len(tokens) not in (7, 9) or re.fullmatch(r"[1-9][0-9]{0,2}", tokens[0]) is None or
                int(tokens[0]) > 247 or tokens[1] not in ("relative", "absolute")):
            raise ValueError("group plan add requires ADDRESS relative|absolute VALUE UNIT FRAME RPM configured [setup write|verify]")
        parsed = move_arguments(tokens[1], tokens[2:])
        if parsed["setup"] not in ("write", "verify") or (len(tokens) == 9 and tokens[7] != "setup"):
            raise ValueError("group plan add supports write or verify setup")
        return dict(address=int(tokens[0]), relative=tokens[1] == "relative", value=parsed["value"], unit=parsed["unit"],
                    frame=parsed["frame"], speed_rpm=int(Fraction(parsed["speed"])), setup=parsed["setup"])
    if command in ("group-axis", "group-reference"):
        if not tokens or re.fullmatch(r"[1-9][0-9]{0,2}", tokens[0]) is None or int(tokens[0]) > 247:
            raise ValueError("member command requires an explicit address")
        if command == "group-axis":
            if not 2 <= len(tokens) <= 11 or tokens[1] not in ("config", "origin", "prepare"):
                raise ValueError("group axis requires config, origin or prepare")
            return dict(address=int(tokens[0]), prepare=tokens[1] == "prepare")
        if tokens[1:] == ("revoke",):
            return dict(address=int(tokens[0]), revoke=True)
        if (len(tokens) != 9 or tokens[-1] != "command-coordinate-qualified" or
                any(re.fullmatch(r"[1-9][0-9]{0,9}", token) is None or int(token) > 0xFFFFFFFF for token in tokens[1:6]) or
                re.fullmatch(r"-?[0-9]+", tokens[6]) is None or not -2**63 <= int(tokens[6]) < 2**63 or
                re.fullmatch(r"[0-9]{1,10}", tokens[7]) is None or int(tokens[7]) > 0xFFFFFFFF):
            raise ValueError("group reference requires declaration, binding, config generation, config/read IDs, native position, max age and explicit coordinate qualification")
        return dict(address=int(tokens[0]), revoke=False, declaration=int(tokens[1]), binding_generation=int(tokens[2]),
                    configuration_generation=int(tokens[3]), configuration_operation_id=int(tokens[4]), state_operation_id=int(tokens[5]),
                    native_position=int(tokens[6]), maximum_age_us=int(tokens[7]))
    if command == "group-set":
        if not 1 <= len(tokens) <= GROUP_CAPACITY or any(re.fullmatch(r"[1-9][0-9]{0,2}", t) is None or int(t) > 247 for t in tokens):
            raise ValueError(f"group-set requires 1..{GROUP_CAPACITY} addresses within 1..247")
        addresses = [int(t) for t in tokens]
        if len(set(addresses)) != len(addresses):
            raise ValueError("group-set addresses must be distinct")
        return dict(addresses=addresses)
    if command == "group-wiring":
        terminals = ("x0", "x1", "x2", "x3", "y0", "y1")
        dispositions = ("unknown", "unconnected", "connected")
        if (len(tokens) != 3 or re.fullmatch(r"[1-9][0-9]{0,2}", tokens[0]) is None or int(tokens[0]) > 247 or
                tokens[1] not in terminals or tokens[2] not in dispositions):
            raise ValueError("group-wiring requires ADDRESS x0..x3|y0..y1 unknown|unconnected|connected")
        return dict(address=int(tokens[0]), terminal=tokens[1], disposition=dispositions.index(tokens[2]))
    if command == "group-stop":
        if tokens not in (("normal",), ("fast",)):
            raise ValueError("group-stop requires an explicit normal or fast policy")
        return dict(stop_policy=tokens[0])
    # group-move: relative value unit frame rpm configured [setup write|verify]
    # [start staged|sequential] on-failure POLICY
    if len(tokens) < 8 or tokens[0] != "relative":
        raise ValueError("group-move requires one relative displacement and an explicit failure policy")
    try:
        marker = tokens.index("on-failure")
    except ValueError:
        raise ValueError("group-move requires an explicit on-failure policy") from None
    policy = GROUP_POLICIES.get(tokens[marker + 1:])
    if policy is None:
        raise ValueError("group-move on-failure requires leave, stop normal or stop fast")
    core = tokens[1:marker]
    start = "staged"
    if len(core) >= 2 and core[-2] == "start":
        if core[-1] not in GROUP_START_MODES:
            raise ValueError("group-move start requires staged or sequential")
        start, core = core[-1], core[:-2]
    parsed = move_arguments("relative", core)
    if len(core) not in (5, 7) or parsed["setup"] not in ("write", "verify") or (len(core) == 7 and core[5] != "setup"):
        raise ValueError("group-move accepts only an optional write or verify setup")
    if start == "staged" and parsed["setup"] == "verify":
        raise ValueError("staged group starts always write all five words; verify needs start sequential")
    if re.fullmatch(r"[1-9][0-9]{0,4}", parsed["speed"]) is None or int(parsed["speed"]) > 65535:
        raise ValueError("group-move speed must be a positive integer rpm")
    return dict(value=parsed["value"], unit=parsed["unit"], frame=parsed["frame"], speed_rpm=int(parsed["speed"]),
                setup=parsed["setup"], start=start, on_failure=policy)

LOAD_FIELDS = ("workload_us", "owner_delay_us", "console_bytes")
LOAD_LIMITS = (5000, 20000, 256)
LOAD_COUNTERS = (
    "elapsed_us", "work_us", "work_iterations", "console_lines", "console_dropped",
    "capture_us", "capture_samples", "timer_callbacks", "sample_gap_limit_us",
    "capture_high_water", "owner_gap_max_us", "capture_gap_max_us", "work_stack_free_bytes",
)
MEMORY_FIELDS = (
    "internal_free", "internal_min", "internal_largest", "psram_free", "psram_min",
    "psram_largest", "stack_free_bytes",
)
FAULT_TEXT = re.compile(
    r"Guru Meditation|stack canary|\bwatchdog\b.*(?:trigger|timeout)|assert failed|"
    r"abort\(\) was called|brownout detector|backtrace:|(?:^|\s)rst:0x",
    re.IGNORECASE,
)


TERMINAL_TYPES = {"probe": "probe", lc57.COMMAND: "lc57_probe", tl57.COMMAND: "tl57_probe", "capture-read": "capture_read",
                  "lc57-read": "lc57_read", "tl57-read": "tl57_read",
                  "experiment-read": "experiment_read", "read-exception": "exception_read", "recover": "recovery", **dict.fromkeys(TYPED_READS, "read"),
                  **dict.fromkeys(ACTION_COMMANDS, "action"), **dict.fromkeys(MOVE_COMMANDS, "move"),
                  "position-interrupt": "move", "velocity": "velocity", "driver": "driver", "io": "io", "segment": "segment",
                  "control": "control", "tuning": "tuning", "home": "home",
                  "motion-profile-start-speed": "motion-profile-start-speed", "home-auxiliary": "home-auxiliary",
                  "motion-profile-stage": "profile_stage", "target-pair": "target_pair", **dict.fromkeys(GROUP_OPERATIONS, "group")}


def terminal_type(command: str) -> str | None:
    """Record type of an asynchronous command's terminal line; None for other commands."""
    return TERMINAL_TYPES.get(command)


def positive(value: float, label: str) -> float:
    if not math.isfinite(value) or value <= 0:
        raise ValueError(f"{label} must be finite and greater than zero")
    return value


def check_load(settings: tuple[int, int, int]) -> None:
    """Check the fixture's explicit, motor-independent workload limits."""
    if not isinstance(settings, tuple) or len(settings) != len(LOAD_LIMITS):
        raise ValueError("load settings must be (work_us, owner_delay_us, console_bytes)")
    for name, value, maximum in zip(LOAD_FIELDS, settings, LOAD_LIMITS):
        if type(value) is not int or not 0 <= value <= maximum:
            raise ValueError(f"{name} must be an integer within 0..{maximum}")


def check_load_reply(response: dict, settings: tuple[int, int, int] | None) -> None:
    """Validate cached fixture evidence, including the applied configuration."""
    values = tuple(response.get(name) for name in LOAD_FIELDS)
    try:
        check_load(values)
    except ValueError as exc:
        raise BenchError("load reply has invalid configuration") from exc
    if settings is not None and values != settings:
        raise BenchError("load reply configuration does not match request")
    if (response.get("ready") is not True
            or response.get("capture_mode") not in ("poll", "timer")):
        raise BenchError("load fixture is not ready or capture mode is unknown")
    check_counts(response, LOAD_COUNTERS, "load")
    if type(response.get("cpu_valid")) is not bool:
        raise BenchError("load reply lacks CPU measurement availability")
    for field in ("cpu0_busy_pct", "cpu1_busy_pct"):
        value = response.get(field)
        if response["cpu_valid"]:
            if type(value) is not int or not 0 <= value <= 100:
                raise BenchError("load CPU measurement exceeds percentage bounds")
        elif field not in response or value is not None:
            raise BenchError("unavailable load CPU measurement must be null")
    if type(response.get("sample_gap_exceeded")) is not bool:
        raise BenchError("load reply lacks a valid sample_gap_exceeded")
    if response["timer_callbacks"] > response["capture_samples"]:
        raise BenchError("load timer callbacks exceed capture samples")
    if (response["sample_gap_limit_us"] > 0) != (response["capture_mode"] == "timer"):
        raise BenchError("load sample gap limit does not match capture mode")


HOST_STALL_S = 1.0  # An evidence record that took this long gets a host_stall record.


class BackgroundFile:
    """Write a text file from one background thread.

    Single synchronous evidence and transcript writes blocked the harness for
    up to 8.5 s on host disk I/O while replies were pending (14 December 2026).
    write() and flush() only queue text, so serial reads and deadline checks
    no longer wait for the disk. A failed write latches: the next write, flush
    or close raises, so no further work follows lost evidence. close() writes
    everything queued. The queue is bounded; a full queue makes write() wait.
    The largest write times of SLOW_S or more are kept for diagnostics."""

    SLOW_S, KEEP = 1.0, 16

    def __init__(self, stream, *, capacity: int = 65536,
                 clock: Callable[[], float] = time.monotonic):
        self.stream, self.clock = stream, clock
        self.queue: queue.Queue = queue.Queue(maxsize=capacity)
        self.lock = threading.Lock()
        self.error: BaseException | None = None
        self.slow: list[dict] = []
        self.closed = False
        self.thread = threading.Thread(target=self._run, name="evidence-writer", daemon=True)
        self.thread.start()

    def _check(self) -> None:
        if self.error is not None:
            raise BenchError("evidence write failed; no further work permitted") from self.error
        if self.closed:
            raise BenchError("evidence file already closed")

    def write(self, text: str) -> int:
        self._check()
        self.queue.put(text)
        return len(text)

    def flush(self) -> None:
        self._check()  # The writer flushes after every batch.

    def _run(self) -> None:
        done = False
        while not done:
            batch = [self.queue.get()]
            while True:  # Write what is already queued in one call.
                try:
                    batch.append(self.queue.get_nowait())
                except queue.Empty:
                    break
            done = batch[-1] is None
            text = "".join(t for t in batch if t is not None)
            if not text or self.error is not None:
                continue
            began = self.clock()
            try:
                if self.stream.write(text) != len(text):
                    raise OSError("short evidence write")
                self.stream.flush()
            except BaseException as exc:  # noqa: BLE001 - latched for the main thread.
                self.error = exc
                continue
            took = self.clock() - began
            if took >= self.SLOW_S:
                with self.lock:
                    self.slow.append({"utc": datetime.now(timezone.utc).isoformat(timespec="milliseconds"),
                                      "seconds": round(took, 3), "bytes": len(text)})
                    self.slow.sort(key=lambda e: -e["seconds"])
                    del self.slow[self.KEEP:]

    def slow_writes(self) -> list[dict]:
        with self.lock:
            return list(self.slow)

    def close(self) -> None:
        """Write everything queued and stop the thread; raise a latched failure."""
        if not self.closed:
            self.closed = True
            self.queue.put(None)
            self.thread.join()
        if self.error is not None:
            raise BenchError("evidence write failed; no further work permitted") from self.error


class Evidence:
    """Stream evidence to an exclusive new file; do not retain a growing list."""

    def __init__(self, stream, clock: Callable[[], float] = time.monotonic, *,
                 max_records: int = 200000, max_bytes: int = 64 * 1024 * 1024,
                 max_record_bytes: int = 1024 * 1024):
        if (type(max_records) is not int or max_records < 2 or
                type(max_bytes) is not int or max_bytes < 512 or
                type(max_record_bytes) is not int or max_record_bytes < 256):
            raise ValueError("evidence requires finite record/byte capacities")
        self.stream = stream
        self.clock = clock
        self.started = clock()
        self.max_records, self.max_bytes = max_records, max_bytes
        self.max_record_bytes = max_record_bytes
        self.records = self.bytes = 0
        self.exhausted = False

    def _write(self, line: str) -> None:
        try:
            if self.stream.write(line) != len(line):
                raise BenchError("short evidence write; no further work permitted")
            self.stream.flush()
        except BaseException:
            # This can fail outside Console.begin/wait (for example while
            # streaming a campaign summary). Latch it before cleanup can send
            # another command into an experiment whose evidence was lost.
            self.exhausted = True
            raise

    def __call__(self, event: str, **fields) -> None:
        if self.exhausted:
            raise BenchError("evidence capacity exhausted; new work must stop")
        began = self.clock()
        record = {
            "event": event,
            "utc": datetime.now(timezone.utc).isoformat(timespec="milliseconds"),
            "elapsed_s": round(self.clock() - self.started, 6),
            **fields,
        }
        line = json.dumps(record, ensure_ascii=True, allow_nan=False) + "\n"
        # Reserve one small terminal record. Do not silently drop experiment
        # evidence or continue issuing writes after its finite budget is full.
        if (self.records >= self.max_records - 1 or len(line) > self.max_record_bytes or
                self.bytes + len(line) > self.max_bytes - 256):
            self.exhausted = True
            limit = json.dumps(dict(event="evidence_limit", ok=False,
                records=self.records, bytes=self.bytes, rejected_event=event[:64])) + "\n"
            self._write(limit)
            self.records += 1
            self.bytes += len(limit)
            raise BenchError("evidence capacity exhausted; new work must stop")
        encoded = self.clock()
        self._write(line)
        self.records += 1
        self.bytes += len(line)
        written = self.clock()
        if written - began >= HOST_STALL_S and event != "host_stall":
            # Diagnostics only: a slow encode points at the process (CPU, GC),
            # a slow write at file I/O. The record counts against the budget.
            self("host_stall", where="evidence", stalled_event=event[:64],
                 encode_s=round(encoded - began, 6), write_s=round(written - encoded, 6))


def headroom_problem(console, min_bytes: int, min_records: int, what: str) -> str | None:
    """Why the session evidence cannot hold ``what`` (``min_bytes`` and
    ``min_records`` left), or None when the console has no evidence budget."""
    budget = getattr(console, "evidence_budget", None)
    if budget is None:
        return None
    left_bytes, left_records = budget.max_bytes - budget.bytes, budget.max_records - budget.records
    if budget.exhausted or left_bytes < min_bytes or left_records < min_records:
        return "evidence headroom %d bytes, %d records is below %s (%d, %d)" % (
            left_bytes, left_records, what, min_bytes, min_records)
    return None


class Command:
    """One bounded Console.begin/wait handle; IDs are host correlation only."""

    def __init__(self, owner, request_id, command, started, deadline, address, load, operation_id):
        self.owner = owner
        self.id = request_id
        self.command = command
        self.started = started
        self.deadline = deadline
        self.address = address
        self.load = load
        self.operation_id = operation_id
        self.accepted = False
        self.terminal = None
        self.input_bytes = 0
        self.traffic_bytes = 0
        self.released = False
        self.stop_policy = None
        self.stop_retention: tuple[int, bool] | None = None
        self.move_args = None
        self.velocity_args = None
        self.driver_args = None
        self.home_args = None
        self.host_args = None
        self.group_plan = None  # Frozen expected intent; never refreshed from a terminal result.
        self.serial = None


class Console:
    """One cooperative owner, bounded interleaved commands, strict correlation.

    The port must supply nonblocking ``read(size)`` and a bounded ``write``.
    Once command framing fails this object cannot issue another command. Open
    a fresh, explicitly inspected session instead of retrying an uncertain one.
    ``on_event`` receives bounded raw lines, commands and decoded responses.
    """

    def __init__(
        self,
        port,
        *,
        on_event: Callable[..., None] | None = None,
        clock: Callable[[], float] = time.monotonic,
        sleeper: Callable[[float], None] = time.sleep,
    ):
        self.port = port
        self.emit = on_event or (lambda *_args, **_kwargs: None)
        self.clock = clock
        self.sleep = sleeper
        self.buffer = bytearray()
        self.next_id = 1
        self.synchronized = True
        self.identified = False
        self.last_input: float | None = None  # Host clock when the bytes being consumed were read.
        self.uptime_ms: int | None = None
        self.pending: dict[int, Command] = {}
        self.operations: dict[int, Command] = {}
        self.last_operation_id = 0
        self.serial = None
        self.communication = None
        self.persistence = None
        self.persistence_witness = None
        self.persistence_baseline = None
        self.persistence_boot = None
        self.persistence_marker = None
        self.persistence_finished = False
        self.persistence_invocations = 0
        self.persistence_attempts = 0
        self.communication_candidate = None
        self.motion_profile = None
        self.target_pair_pin = None  # The source survives release of the terminal result.
        self.target_pair_terminal = None
        self.group_plan = None
        self.group_addresses = None
        self.group_context = None
        self.debug_mode = None
        self.debug_snapshot = None
        self.discovery = None
        self.discovery_profile = None
        self.traffic_sequence = 0
        # Operations an earlier session accepted, by operation ID: their
        # terminal lines can arrive in this session (inherit()).
        self.inherited: dict[int, dict] = {}

    def inherit(self, request_id: int, command: str, operation_id: int) -> None:
        """Expect the terminal line of an operation an earlier session accepted.

        The firmware keeps unsent console output until a host reads it, so an
        operation still running when its session closed reports its terminal
        in whichever session reads next (wired bench 18 U1). Declare it before
        the first command: the line is then matched on its original request ID,
        command and operation ID, new request IDs skip that ID, and a partial
        line is allowed while the terminal is outstanding. It is evidence only;
        ``result`` stays the checked way to read the retained outcome.
        """
        if not self.synchronized or self.next_id != 1:
            raise BenchError("inherited operations are declared before the first command")
        if (type(request_id) is not int or not 1 <= request_id <= 0xFFFFFFFF
                or not self._operation_id(operation_id) or terminal_type(command) is None):
            raise ValueError("inherited operation needs a request ID, an operation command and an operation ID")
        if operation_id in self.inherited or any(e["id"] == request_id for e in self.inherited.values()):
            raise ValueError("operation is already inherited")
        self.inherited[operation_id] = {"id": request_id, "command": command, "terminal": None}

    def _inherited_outstanding(self) -> bool:
        return any(entry["terminal"] is None for entry in self.inherited.values())

    def _take_inherited(self, item: dict) -> bool:
        """Route an inherited operation's terminal line; False for every other line."""
        operation_id = item.get("operation_id")
        entry = self.inherited.get(operation_id) if type(operation_id) is int else None
        if (entry is None or item.get("id") != entry["id"] or item.get("command") != entry["command"]
                or item.get("type") == "reply"):
            return False
        if (item.get("type") != terminal_type(entry["command"]) or item.get("profile") != "ess_rs"
                or type(item.get("ok")) is not bool or type(item.get("command_id")) is not int
                or item["command_id"] != entry["id"]):
            raise BenchError("inherited terminal does not match its operation")
        if entry["terminal"] is not None:
            raise BenchError("duplicate inherited terminal")
        entry["terminal"] = item
        self.emit("inherited", response=item)
        return True

    def wait_inherited(self, operation_id: int, *, timeout_s: float) -> dict | None:
        """Read until an inherited terminal arrives or ``timeout_s`` passes; None when absent."""
        positive(timeout_s, "inherited terminal wait")
        entry = self.inherited[operation_id]
        if not self.synchronized:
            raise BenchError("console framing failed; session cannot be reused")
        deadline = self.clock() + timeout_s
        try:
            while entry["terminal"] is None and self.clock() < deadline:
                self._check_deadlines()
                data = self._read()
                self._consume(data)
                if not data:
                    self.sleep(0.005)
        except BaseException:
            self.synchronized = False
            raise
        return entry["terminal"]

    def _lines(self, data: bytes) -> list[bytes]:
        self.buffer.extend(data)
        lines = []
        while b"\n" in self.buffer:
            offset = self.buffer.index(b"\n")
            if offset > MAX_LINE:
                raise BenchError("console line exceeds input limit")
            lines.append(bytes(self.buffer[:offset]).rstrip(b"\r"))
            del self.buffer[:offset + 1]
        if len(self.buffer) > MAX_LINE:
            raise BenchError("unterminated console line exceeds input limit")
        return lines

    def _decode(self, raw: bytes, *, startup: bool = False) -> dict | None:
        self.emit("line", text=raw.decode("utf-8", errors="backslashreplace"))
        try:
            text = raw.decode("utf-8")
        except UnicodeError as exc:
            raise BenchError("console returned invalid UTF-8") from exc
        if FAULT_TEXT.search(text) and not startup:
            raise BenchError("console reported reset, panic or watchdog fault")
        if not text.lstrip().startswith("{"):
            return None
        try:
            item = json.loads(
                text, object_pairs_hook=unique_object, parse_constant=invalid_constant
            )
        except (ValueError, RecursionError) as exc:
            raise BenchError("malformed JSON console line") from exc
        if not isinstance(item, dict):
            raise BenchError("console JSON must be an object")
        if item.get("type") == "boot" and startup:
            return None
        return item

    def _read(self) -> bytes:
        data = self.port.read(256)
        if not isinstance(data, bytes) or len(data) > 256:
            raise BenchError("serial read violated its byte limit")
        return data

    def drain_startup(self, duration_s: float) -> None:
        """Collect bounded boot diagnostics before identifying the console."""
        positive(duration_s, "startup duration")
        if not self.synchronized or self.next_id != 1:
            raise BenchError("startup drain is only allowed before the first command")
        total = 0
        deadline = self.clock() + duration_s
        try:
            while self.clock() < deadline:
                data = self._read()
                total += len(data)
                if total > MAX_INPUT:
                    raise BenchError("startup diagnostics exceed input limit")
                for raw in self._lines(data):
                    item = self._decode(raw, startup=True)
                    if item is not None:
                        if item.get("type") == "traffic":
                            self._check_traffic(item)
                        elif not self._take_inherited(item):
                            raise BenchError("unexpected structured reply during startup")
                if not data:
                    self.sleep(0.005)
            if self.buffer and not self._diagnostic_line_pending() and not self._inherited_outstanding():
                raise BenchError("startup ended with an incomplete line")
        except BaseException:
            self.synchronized = False
            raise

    def _diagnostic_line_pending(self) -> bool:
        if self._load_line_pending():
            return True
        compact = re.sub(rb"\s+", b"", bytes(self.buffer))
        prefix = b'{"type":"traffic"'
        return bool(compact) and (compact.startswith(prefix + b",") or
            ((self.debug_mode in ("raw", "decoded") or self.traffic_sequence > 0) and prefix.startswith(compact)))

    def _load_line_pending(self) -> bool:
        """Recognize the bounded load fixture text stream."""
        prefix = b"# load "
        return bool(self.buffer) and (prefix.startswith(self.buffer)
                                      or self.buffer.startswith(prefix))

    def _check_deadlines(self) -> None:
        for handle in self.pending.values():
            if handle.terminal is None and self.clock() >= handle.deadline:
                self._deadline_expired(handle, "waiting")

    def _deadline_expired(self, handle: Command, phase: str) -> None:
        """Record what distinguishes device silence from a host stall, then stop."""
        now = self.clock()
        self.emit("deadline_expired", id=handle.id, command=handle.command, phase=phase,
                  accepted=handle.accepted, waited_s=round(now - handle.started, 6),
                  timeout_s=round(handle.deadline - handle.started, 6),
                  since_input_s=None if self.last_input is None else round(now - self.last_input, 6))
        raise BenchError("command response deadline expired; command was not replayed")

    # Existing static entry points share one pure implementation.
    _operation_id = staticmethod(_evidence.operation_id)
    _check_probe = staticmethod(_evidence.check_probe)
    _check_read_evidence = staticmethod(_evidence.check_read_evidence)
    _check_capture_read = staticmethod(_evidence.check_capture_read)
    _check_experiment_read = staticmethod(_evidence.check_experiment_read)
    _check_exception_read = staticmethod(_evidence.check_exception_read)
    _check_typed_read = staticmethod(_evidence.check_typed_read)
    _check_state_values = staticmethod(_evidence.check_state_values)
    _check_state_block = staticmethod(_evidence.check_state_block)
    _check_cached_state = staticmethod(_evidence.check_cached_state)
    _check_action = staticmethod(_evidence.check_action)
    _check_move = staticmethod(_evidence.check_move)
    _check_position_interrupt = staticmethod(_evidence.check_position_interrupt)
    _check_velocity = staticmethod(_evidence.check_velocity)
    _check_home = staticmethod(_evidence.check_home)

    @staticmethod
    def _check_stop_retention(item: dict, stop_policy: str | None) -> tuple[int, bool] | None:
        """Old images omit both fields; new images identify the exact reused slot."""
        fields = ("replaced_operation_id", "stop_escalation")
        if not any(key in item for key in fields):
            return None
        if not all(key in item for key in fields):
            raise BenchError("stop retention metadata is incomplete")
        replaced, escalation = (item[key] for key in fields)
        if type(replaced) is not int or not 0 <= replaced <= 0xFFFFFFFF or type(escalation) is not bool:
            raise BenchError("stop retention metadata has invalid types or range")
        if escalation and stop_policy != "fast":
            raise BenchError("only a fast stop may use reserved escalation storage")
        return replaced, escalation

    @staticmethod
    def _check_driver(item: dict, address: int | None, arguments: tuple[str, ...] | None, expected_group: str | None = "drive") -> None:
        """Retain exact partial progress; acknowledgement is not activation."""
        def require(condition, message):
            if not condition: raise BenchError("driver " + message)

        def integer(value, maximum=2**64 - 1):
            return type(value) is int and 0 <= value <= maximum

        group = item.get("driver_group", "drive")
        require(type(group) is str, "group differs from command")
        position = group == "position_start_speed"
        auxiliary = group == "homing_auxiliary"
        single = position or auxiliary
        single_maximum = 3000 if position else 11
        segment = group in SEGMENT_GROUPS.values()
        tuning = group in TUNING_FIELDS
        require(group in ("drive", "io", "control_settings", "position_start_speed", "homing_auxiliary", *SEGMENT_GROUPS.values(), *TUNING_FIELDS) and (expected_group is None or group == expected_group or expected_group == "segment" and segment or expected_group == "tuning" and tuning), "group differs from command")
        if segment:
            require(integer(item.get("segment_index"), 16) and item["segment_index"] >= 1, "record index differs")
            require(item.get("execution_path") == "external_input" and item.get("storage_capacity") == 16 and item.get("maximum_input_selections") == 8, "invented segment execution")
            if arguments is not None:
                requested_group, requested_index, _ = segment_arguments(arguments)
                require(group == requested_group and item["segment_index"] == requested_index, "record correlation differs")
                arguments = arguments[2:]
        if tuning and arguments is not None:
            requested_group, _ = tuning_arguments(arguments)
            require(group == requested_group, "tuning group correlation differs")
            arguments = arguments[1:]
        io = group == "io"
        control = group == "control_settings"
        stored = io or segment or control or tuning
        # The soft-limit pairs (masks 128, 256; 0x0037/0x0039) were promoted by wired bench 10.
        names = TUNING_FIELDS[group] if tuning else CONTROL_FIELDS if control else IO_FIELDS if io else DRIVER_FIELDS
        registers = (TUNING_REGISTERS[group] if tuning else CONTROL_REGISTERS if control else IO_REGISTERS if io else
                     DRIVER_REGISTERS + (0x37, 0x39))
        masks = tuple(1 << (index + (23 if control else 9 if io else 0)) for index in range(len(names)))
        windows = TUNING_WINDOWS[group] if tuning else CONTROL_WINDOWS if control else IO_WINDOWS if io else ((0x10, 2), (0x17, 3), (0x37, 4), (0x50, 2))
        if single:
            register = 0x20 if position else 0x30
            names, registers, windows, masks = ("native" if position else "choice",), (register,), ((register, 1),), (1,)
        if segment:
            record_index = item["segment_index"]
            if group == "position_segment":
                base = 0x60 + 6 * (record_index - 1)
                names, registers, windows = ("speed", "acceleration", "deceleration", "target"), \
                    (base + 2, base + 3, base + 4, base), ((base, 5),)
                masks = (1 << 18, 1 << 19, 1 << 20, PT_TARGET_FIELD)
            elif group == "speed_segment":
                base = 0xC0 + 3 * (record_index - 1)
                names, registers, windows = ("speed", "acceleration", "deceleration"), (base, base + 1, base + 2), ((base, 3),)
                masks = (1 << 18, 1 << 19, 1 << 20)
            else:
                base = 0x130 + record_index - 1
                names, registers, windows, masks = ("value",), (base,), ((base, 1),), (1 << 21,)
        by_field = dict(zip(masks, zip(names, registers)))
        pair_fields = PAIR_FIELDS if group == "drive" else (PT_TARGET_FIELD,) if group == "position_segment" else ()
        read_steps, update_steps, raw_limit = len(windows), 2 * len(names), 15 if stored or single else 13
        echo_policy = item.get("echo_readback_policy", False)
        require(type(echo_policy) is bool and (stored or not echo_policy), "echo readback policy differs")
        if stored:
            require(type(item.get("echo_readback_policy")) is bool, "IO verification policy is missing")
            require(item.get("settlement") == "stored_readback", "IO activation settlement was fabricated")
        elif "settlement" in item:
            require(item["settlement"] == "checked_ack_readback", "drive settlement differs")

        # Wired bench 15: a D7 exact restore names its source read and may carry
        # any word; a listed current candidate is flagged. Both only on
        # control/tuning updates.
        restore_source = item.get("exact_restore_source", 0)
        listed = item.get("listed_current", False)
        require(type(restore_source) is int and 0 <= restore_source <= 0xFFFFFFFF and type(listed) is bool, "candidate fields differ")
        require((not restore_source and not listed) or ((control or tuning) and item.get("driver_kind") == "update"),
                "candidate fields on another group or a read")

        def legal(field, value):
            name = by_field[field][0]
            if restore_source: return True  # The pinned word, whatever its documented range.
            if single: return value <= single_maximum
            if segment and name == "target": return True  # The high word of the signed pair (checked below).
            if group == "speed_segment" and name == "speed":  # 16-bit two's complement (wired bench 21 PV4).
                return value <= 3000 or 0x10000 - 3000 <= value <= 0xFFFF
            if segment: return value <= (180 if name == "value" else 3000 if name == "speed" else 2000)
            if tuning:
                minimum, maximum = TUNING_RANGES[group][names.index(name)]
                return minimum <= value <= maximum
            if control:
                index = CONTROL_FIELDS.index(name)
                return value in (1, 2) if index == 0 else 1 <= value <= 65535 if index == 1 else value <= (5600, 150, 75, 100, 100, 20000)[index - 2]
            if io:
                if name.startswith("x"): return value <= 17
                if name.startswith("y"): return value in (*range(6), 9, 10)
                return value <= (15 if name == "input-polarity" else 3)
            if group == "drive" and field in PAIR_FIELDS: return True  # The high word of a signed limit.
            return 400 <= value <= 51200 if field == 2 else value <= 1

        require(item.get("driver") is True and item.get("driver_kind") in ("read", "update") and
                item.get("velocity", False) is False and all(item.get(k) is None for k in ("read_kind", "move_kind", "action_kind")) and
                item.get("recovery", False) is False and item.get("capture_read", False) is False, "kind differs")
        require(integer(item.get("address"), 247) and item["address"] >= 1 and (address is None or item["address"] == address), "target differs")
        require(all(Console._operation_id(item.get(k)) for k in ("target", "generation", "configuration_generation")), "generation is invalid")
        require(all(integer(item.get(k)) for k in ("started_us", "deadline_us", "stationary_valid_until_us", "serviced_us", "completed_steps", "fields", "effects")) and
                item["started_us"] < item["deadline_us"] and item["serviced_us"] >= item["started_us"] and
                item["started_us"] < item["stationary_valid_until_us"] <= item["deadline_us"] and
                item["completed_steps"] <= update_steps and item["fields"] & ~sum(masks) == 0 and item["effects"] & ~item["fields"] == 0, "budget or field mask differs")
        require(type(item.get("uncertain")) is bool and item.get("atomic") is False and item.get("active_settings_known") is False, "activation/rollback claim is invalid")
        transition_refused = single and item.get("driver_kind") == "read" and item.get("outcome") == "update_not_admitted"
        outcomes = {"reply_error", "transport_error", "cancelled", "deadline", "timing_unqualified", "unconfirmed_response", "readback_mismatch"}
        if transition_refused:
            outcomes.add("update_not_admitted")
        require("reason" not in item or (transition_refused and item["reason"] in UPDATE_NOT_ADMITTED_REASONS),
                "revalidation reason differs")
        require(item.get("state") == ("succeeded" if item["ok"] else "failed") and
                item.get("outcome") in ({"success"} if item["ok"] else outcomes) and
                item.get("status") in {"OK", "INVALID_CONFIG", "ILLEGAL_VALUE", "UNSUPPORTED", "CRC_ERROR", "FRAME_ERROR", "EXCEPTION"} and
                (item["ok"] == (item["status"] == "OK")) and type(item.get("detail")) is int, "terminal result differs")
        if single:
            requested = item.get("requested_native" if position else "requested_choice")
            require(integer(requested, single_maximum), "single setting candidate is invalid")
            if position:
                require(item.get("physical_scaling_known") is False, "position start-speed meaning differs")
            else:
                require(item.get("active_policy_qualified") is False, "homing auxiliary readback fabricated active-policy qualification")
            if arguments is not None:
                expected = position_start_speed_arguments(arguments) if position else homing_auxiliary_arguments(arguments)
                require(expected == requested, "single setting candidate changed")
            parsed = {names[0]: requested} if item["driver_kind"] == "update" else {}
        else:
            parsed = None if arguments is None else driver_arguments(arguments, group)
        if parsed is not None:
            require(all(k in names for k in parsed), "unavailable field was admitted")
            mask = sum(masks[names.index(k)] for k in parsed)
            require(item["fields"] == mask and item["driver_kind"] == ("update" if parsed else "read"), "candidate differs from command")
        require(item.get("progress_columns") == DRIVER_PROGRESS_COLUMNS and item.get("evidence_columns") == DRIVER_EVIDENCE_COLUMNS, "evidence schema differs")
        progress, evidence = item.get("progress"), item.get("evidence")
        require(isinstance(progress, list) and len(progress) <= len(names) and isinstance(evidence, list) and len(evidence) <= update_steps, "storage bounds exceeded")
        fields = {}
        for row in progress:
            require(isinstance(row, list) and len(row) == len(DRIVER_PROGRESS_COLUMNS), "progress row is invalid")
            p = dict(zip(DRIVER_PROGRESS_COLUMNS, row)); field = p["field"]
            require(type(field) is int and field in by_field and field not in fields and item["fields"] & field and
                    p["register"] == by_field[field][1], "progress field differs")
            require(all(integer(p[k], 65535) for k in ("previous", "requested", "readback", "active")) and
                    all(type(p[k]) is bool for k in ("acknowledged", "readback_known", "active_known")) and
                    p["active_known"] is False and p["execution"] in ("not_transmitted", "acknowledged", "rejected", "unknown"), "progress values are invalid")
            require(legal(field, p["requested"]), "candidate is outside reviewed range")
            if parsed is not None and field not in pair_fields:
                value = parsed[by_field[field][0]]
                signed_speed = group == "speed_segment" and by_field[field][0] == "speed" and -3000 <= value < 0
                require(p["requested"] == (value & 0xFFFF if signed_speed else value), "requested value changed")
            fields[field] = p
        require(sum(fields) == item["fields"], "selected field progress is missing")
        # Soft-limit pairs: both words per selected pair (wired bench 10).
        pair_rows = item.get("pair_words", [])
        require(isinstance(pair_rows, list) and all(isinstance(r, list) and len(r) == 7 and all(integer(w, 65535) for w in r[1:])
                                                    for r in pair_rows), "pair words are invalid")
        pairs = {r[0]: {"previous": r[1:3], "requested": r[3:5], "readback": r[5:7]} for r in pair_rows}
        require(set(pairs) == {f for f in fields if f in pair_fields}, "pair rows differ from the selected pairs")
        if PT_TARGET_FIELD in fields:  # Two's complement at order 0 (wired bench 13 W0a, 21 W0b/W0c).
            high, low = pairs[PT_TARGET_FIELD]["requested"]
            target = (high << 16 | low) - (1 << 32 if high & 0x8000 else 0)
            require(set(fields) == {PT_TARGET_FIELD} and -0x0FFFFFFF <= target <= 0x0FFFFFFF,
                    "a PT target is not alone or outside -0x0FFFFFFF..0x0FFFFFFF")
        for field, words in pairs.items():
            p = fields[field]
            require(words["requested"][0] == p["requested"] and words["previous"][0] == p["previous"] and
                    (not p["readback_known"] or words["readback"][0] == p["readback"]), "pair words differ from progress")
            if parsed is not None:
                value = parsed[by_field[field][0]] & 0xFFFFFFFF
                require(words["requested"] == [value >> 16, value & 0xFFFF], "pair candidate differs from command")
        steps = []
        for index, row in enumerate(evidence):
            require(isinstance(row, list) and len(row) == len(DRIVER_EVIDENCE_COLUMNS), "evidence row is invalid")
            e = dict(zip(DRIVER_EVIDENCE_COLUMNS, row))
            pair_step = item["driver_kind"] == "update" and (
                (e.get("register") in (0x37, 0x39) and group == "drive") or
                (group == "position_segment" and PT_TARGET_FIELD in fields and e.get("register") == fields[PT_TARGET_FIELD]["register"]))
            request_length = 13 if pair_step and e.get("write") else 8
            require(e["step"] == index and all(integer(e[k], limit) for k, limit in (("register", 65535), ("count", 5 if io or segment else 4), ("event", 3), ("received_length", 2**32 - 1), ("tx_accepted", request_length), ("frame_error", 255))) and e["count"] >= 1 and
                    all(type(e[k]) is bool for k in ("write", "tx_complete", "response_confirmed", "qualified", "execution_unknown")) and
                    all(integer(e[k]) for k in ("earliest_us", "latest_us", "delivered_us", "attempted_us")) and
                    all(type(e[k]) is int and -2**31 <= e[k] < 2**31 for k in ("detail", "transport_detail")) and
                    e["status"] in {"OK", "INVALID_CONFIG", "ILLEGAL_VALUE", "UNSUPPORTED", "CRC_ERROR", "FRAME_ERROR", "EXCEPTION"}, "evidence values are invalid")
            require(isinstance(e["raw_hex"], str) and re.fullmatch(r"(?:[0-9a-fA-F]{2}){0," + str(raw_limit) + r"}", e["raw_hex"]) is not None, "raw frame is malformed")
            raw = bytes.fromhex(e["raw_hex"])
            require(len(raw) == min(e["received_length"], raw_limit) and item["started_us"] <= e["attempted_us"] <= e["delivered_us"] <= item["serviced_us"] and
                    (not e["tx_complete"] or e["tx_accepted"] == request_length) and (e["event"] == 0 or not e["response_confirmed"]), "transport evidence differs")
            require((e["qualified"] and e["event"] == 0 and e["attempted_us"] <= e["earliest_us"] <= e["latest_us"] <= e["delivered_us"]) or
                    (not e["qualified"] and e["earliest_us"] == e["latest_us"] == 0), "closure bounds differ")
            if item["driver_kind"] == "read":
                require(index < read_steps and not e["write"] and (e["register"], e["count"]) == windows[index], "read window differs")
            else:
                selected = sorted(fields.values(), key=lambda p: p["field"])
                if group == "drive" and 8 in fields and fields[8]["requested"] == 0:
                    selected = [fields[8]] + [p for p in selected if p["field"] != 8]
                require(index // 2 < len(selected) and e["register"] == selected[index // 2]["register"] and
                        e["count"] == (2 if selected[index // 2]["field"] in pair_fields else 1) and
                        e["write"] == (index % 2 == 0), "update sequence differs")
            if e["event"] == 0:
                require(e["tx_complete"] and e["tx_accepted"] == request_length, "frame lacks completed request")
                echo = None
                if e["write"]:
                    p = next(p for p in fields.values() if p["register"] == e["register"])
                    echo = (e["register"], 2) if pair_step else (e["register"], p["requested"])
                expected = _reply_status(raw, e["received_length"], item["address"],
                                         (16 if pair_step else 6) if e["write"] else 3, 8 if e["write"] else 5 + 2 * e["count"], echo)
                require((e["status"], e["detail"], e["frame_error"]) == expected,
                        "codec evidence differs from retained reply")
            else:
                require((e["status"], e["detail"], e["frame_error"]) ==
                        ("ILLEGAL_VALUE", {1: 14, 2: 15, 3: 13}[e["event"]], 0),
                        "local event codec evidence differs")
            steps.append((e, raw))
        effects = 0
        uncertain = False
        for p in fields.values():
            rows = [(e, raw) for e, raw in steps if e["register"] == p["register"]]
            acknowledged = any(e["write"] and _evidence.write_execution(e, item["stationary_valid_until_us"]) == "acknowledged" for e, raw in rows)
            readbacks = [(e, raw) for e, raw in rows if not e["write"] and e["event"] == 0 and e["status"] == "OK" and e["qualified"] and e["response_confirmed"] and e["latest_us"] <= item["deadline_us"]]
            require(p["acknowledged"] == acknowledged and p["readback_known"] == bool(readbacks), "acknowledgement/readback provenance differs")
            if readbacks: require(p["readback"] == int.from_bytes(readbacks[-1][1][3:5], "big"), "readback value differs")
            if readbacks and p["field"] in pairs:
                require(pairs[p["field"]]["readback"] == [int.from_bytes(readbacks[-1][1][3:5], "big"),
                                                          int.from_bytes(readbacks[-1][1][5:7], "big")], "pair readback differs")
            matches = p["readback"] == p["requested"] and (p["field"] not in pairs or
                                                           pairs[p["field"]]["readback"] == pairs[p["field"]]["requested"])
            writes = [e for e, raw in rows if e["write"]]
            execution = "not_transmitted"
            for e in writes:
                if e["tx_accepted"] or e["execution_unknown"]:
                    effects |= p["field"]; execution = "unknown"
                execution = _evidence.write_execution(e, item["stationary_valid_until_us"])
            require(p["execution"] == execution, "execution differs from write evidence")
            stored_settled = stored and echo_policy and p["readback_known"] and matches
            uncertain |= (execution == "unknown" and not stored_settled) or (execution == "acknowledged" and (not p["readback_known"] or not matches))
        require(item["effects"] == effects and item["uncertain"] == uncertain, "changed-setting mask or uncertainty differs")
        total = read_steps if item["driver_kind"] == "read" else 2 * len(fields)
        successful_steps = 0
        for index, (e, raw) in enumerate(steps):
            deadline = item["stationary_valid_until_us"] if e["write"] else item["deadline_us"]
            good = e["event"] == 0 and e["qualified"] and ((e["response_confirmed"] and
                not (e["write"] and e["execution_unknown"])) or (stored and echo_policy and e["write"])) and e["latest_us"] <= deadline and e["status"] == "OK"
            if good and item["driver_kind"] == "update" and not e["write"]:
                p = next(p for p in fields.values() if p["register"] == e["register"])
                good = int.from_bytes(raw[3:5], "big") == p["requested"]
                if p["field"] in pairs:
                    good = good and int.from_bytes(raw[5:7], "big") == pairs[p["field"]]["requested"][1]
            if index + 1 < len(steps):
                require(good and e["delivered_us"] <= steps[index + 1][0]["attempted_us"] and
                        e["delivered_us"] < item["deadline_us"], "sequence continued after failure or without causal budget")
            successful_steps += good
        require(item["completed_steps"] == successful_steps and len(steps) <= total and
                (item["ok"] or item["completed_steps"] < total or transition_refused), "completed progress contradicts terminal state")
        if transition_refused:
            require(item["ok"] is False and item["status"] == "INVALID_CONFIG" and
                    item["completed_steps"] == len(steps) == 1 and successful_steps == 1 and
                    item["fields"] == item["effects"] == 0 and not fields and not item["uncertain"],
                    "update refusal lacks a complete checked prior read without writes")
        if item["ok"]:
            require(not item["uncertain"] and item["detail"] == 0 and item["completed_steps"] == len(steps) == (read_steps if item["driver_kind"] == "read" else 2 * len(fields)) and
                    all(e["qualified"] and (e["response_confirmed"] or (stored and echo_policy and e["write"])) and e["status"] == "OK" and e["latest_us"] <= item["deadline_us"] for e, raw in steps), "success lacks complete checked evidence")
            require(all(p["readback_known"] and p["requested"] == p["readback"] and
                        (p["field"] not in pairs or pairs[p["field"]]["readback"] == pairs[p["field"]]["requested"]) and ((p["acknowledged"] and p["execution"] == "acknowledged") or (stored and echo_policy and not p["acknowledged"] and p["execution"] == "unknown")) for p in fields.values()), "success lacks matching readback")
        if item["driver_kind"] == "read" and item["ok"]:
            require(all(not e["execution_unknown"] for e, raw in steps),
                    "successful read retains execution uncertainty")
            v = item.get("observation")
            require(isinstance(v, dict), "complete read observation is missing")
            words = [[int.from_bytes(raw[i:i+2], "big") for i in range(3, len(raw) - 2, 2)] for e, raw in steps]
            if single:
                values = words[0]
                require(v.get("raw") == values and v.get("known_fields") == (1 if values[0] <= single_maximum else 0), "single setting raw observation differs")
            elif io:
                values = words[0] + words[1] + words[2]
                require(v.get("raw") == values and not any(k in v for k in ("positive_words", "negative_words", "pair_known", "positive_bits", "negative_bits", "signed_limits", "native_scale")), "IO observation invents drive limits")
                known = sum(mask for mask, value in zip(masks, values) if legal(mask, value))
                require(v.get("known_fields") == known, "unknown IO enums were normalized")
                require(v.get("unknown_input_polarity_bits") == values[0] & ~15 and
                        v.get("unknown_output_polarity_bits") == values[5] & ~3 and
                        v.get("unknown_custom_output_bits") == values[8] & ~3, "reserved IO bits were lost")
            elif tuning:
                values = [value for window in words for value in window]
                require(v.get("raw") == values and v.get("known_fields") == sum(mask for mask, value in zip(masks, values) if legal(mask, value)), "native tuning observation differs")
                require(v.get("native_units_only") is True and v.get("physical_scaling_known") is False and v.get("active_settings_known") is False, "tuning physical meaning fabricated")
                require(not any(k in v for k in ("arrival_time_ms", "position_error_counts", "node_rpm", "filter_delay_us", "current_ma", "pair_known")), "unknown tuning units fabricated")
            elif control:
                values = words[0] + words[1]
                require(v.get("raw") == values and v.get("known_fields") == sum(mask for mask, value in zip(masks, values) if legal(mask, value)), "unknown control values were normalized")
                require(v.get("algorithm_known") is (values[0] in (1, 2)) and v.get("encoder_scale_usable") is (values[1] != 0), "control scale/algorithm differs")
                labels = ("encoder_resolution", "maximum_effective_current_ma", "closed_maximum_percent", "closed_base_percent", "open_maximum_percent", "lock_percent", "lock_delay_ms")
                require(all(v.get(label) == value for label, value in zip(labels, values[1:])), "native control units differ")
                require(v.get("current_percent_base") == "unresolved" and v.get("active_settings_known") is False, "current formula or activation fabricated")
                require(not any(k in v for k in ("maximum_peak_current_ma", "physical_encoder_resolution", "current_ma", "torque", "positive_words", "signed_encoding")), "control observation invents physical meaning")
            elif segment:
                payload = words[0]
                values = payload[2:] + payload[:2] if group == "position_segment" else payload + [0] * (5 - len(payload))
                scalar_masks = [m for m in masks if m != PT_TARGET_FIELD]  # The pulse pair is raw words, not a known field.
                require(v.get("raw") == values and v.get("known_fields") == sum(mask for mask, value in zip(scalar_masks, values) if legal(mask, value)), "record raw observation differs")
                require(v.get("paired_write_supported") is False and v.get("signed_encoding") == "unresolved" and v.get("active_settings_known") is False, "record semantics fabricated")
            else:
                values = [words[0][0], words[0][1], words[1][2], words[1][1], words[1][0], words[3][1], words[3][0]]
                # Signed limits only for the promoted claim: order 0 (wired bench 10 E3).
                # Images before wired bench 10 report no decoded fields.
                decoded = values[2] == 0 and "limits_decoded" in v
                signed = lambda w: (w[0] << 16 | w[1]) - (1 << 32 if w[0] & 0x8000 else 0)
                require(v.get("signed_limits") == ("measured_order_0" if decoded else "unresolved") and
                        v.get("native_scale") == ("position_increments" if decoded else "unresolved") and
                        v.get("limits_decoded", False) is decoded and
                        (not decoded or (v.get("positive_limit") == signed(words[2][:2]) and
                                         v.get("negative_limit") == signed(words[2][2:]))), "limit resolution was fabricated")
            if not stored and not single:
                require(v.get("raw") == values and v.get("positive_words") == words[2][:2] and v.get("negative_words") == words[2][2:], "observation differs from raw replies")
                known = sum(1 << i for i, value in enumerate(values) if (400 <= value <= 51200 if i == 1 else value <= 1))
                require(v.get("known_fields") == known, "unknown enums were normalized")
                require(v.get("pair_known") == (values[2] in (0, 1)), "pair word order differs")
                if v["pair_known"]:
                    pair = lambda w: (w[0] << 16 | w[1]) if values[2] == 0 else (w[1] << 16 | w[0])
                    require(v.get("positive_bits") == pair(words[2][:2]) and v.get("negative_bits") == pair(words[2][2:]), "paired bits differ")
                else: require(v.get("positive_bits") == v.get("negative_bits") == 0, "unknown word order was decoded")
        else: require(item.get("observation") is None, "partial update publishes a whole observation")
        if single:
            prior = item.get("prior")
            require(isinstance(prior, dict) and all(integer(prior.get(k)) for k in
                ("operation_id", "raw", "known_fields", "attempted_us", "earliest_us", "latest_us", "delivered_us")), "single setting prior evidence is missing")
            require(integer(prior["raw"], 65535) and type(prior.get("raw_hex")) is str, "single setting prior word is invalid")
            if item["driver_kind"] == "update":
                require(prior["operation_id"] == item["operation_id"] and prior["known_fields"] == (1 if prior["raw"] <= single_maximum else 0), "single setting prior correlation differs")
                require(re.fullmatch(r"[0-9a-fA-F]{14}", prior["raw_hex"]) is not None, "single setting prior frame differs")
                raw_prior = bytes.fromhex(prior["raw_hex"])
                require(raw_prior[:3] == bytes((item["address"], 3, 2)) and wire_crc(raw_prior) == 0 and
                    int.from_bytes(raw_prior[3:5], "big") == prior["raw"], "single setting prior checked word differs")
                require(prior["attempted_us"] <= prior["earliest_us"] <= prior["latest_us"] <= prior["delivered_us"] <= item["started_us"], "single setting prior time differs")
                require(all(p["previous"] == prior["raw"] for p in fields.values()), "single setting previous word changed")
            else:
                require(all(prior[k] == 0 for k in prior if k != "raw_hex") and prior["raw_hex"] == "", "unfinished prior read invents a published baseline")
        if not item["ok"] and not transition_refused:
            require(bool(steps), "failure lacks terminal evidence")
            e, raw = steps[-1]
            deadline = item["stationary_valid_until_us"] if e["write"] else item["deadline_us"]
            if e["event"] != 0:
                expected_outcome = {1: "transport_error", 2: "cancelled", 3: "deadline"}[e["event"]]
            elif not e["qualified"]:
                expected_outcome = "timing_unqualified"
            elif e["latest_us"] > deadline:
                expected_outcome = "deadline"
            elif e["status"] != "OK":
                expected_outcome = "reply_error"
            elif (not e["response_confirmed"] or (e["write"] and e["execution_unknown"])) and not (stored and echo_policy and e["write"]):
                expected_outcome = "unconfirmed_response"
            elif item["driver_kind"] == "update" and not e["write"] and any(
                    p["register"] == e["register"] and p["requested"] != int.from_bytes(raw[3:5], "big")
                    for p in fields.values()):
                expected_outcome = "readback_mismatch"
            else:
                require(item["completed_steps"] < total and e["delivered_us"] >= item["deadline_us"],
                        "checked frame does not establish failure")
                expected_outcome = "deadline"
            require(item["outcome"] == expected_outcome, "failure priority contradicts terminal evidence")
        if item["outcome"] == "readback_mismatch":
            require(item["status"] == "ILLEGAL_VALUE" and item["detail"] == 18 and steps and not steps[-1][0]["write"] and
                    any(p["readback_known"] and p["readback"] != p["requested"] for p in fields.values()), "mismatch lacks readback disagreement")
        if item["outcome"] in ("transport_error", "cancelled"):
            require(steps and steps[-1][0]["event"] == (1 if item["outcome"] == "transport_error" else 2) and
                    item["status"] == steps[-1][0]["status"] == "ILLEGAL_VALUE" and
                    item["detail"] == steps[-1][0]["detail"] == (14 if item["outcome"] == "transport_error" else 15), "local failure lacks evidence")
        if item["outcome"] == "reply_error":
            require(steps and steps[-1][0]["event"] == 0 and steps[-1][0]["status"] != "OK" and
                    item["status"] == steps[-1][0]["status"] and item["detail"] == steps[-1][0]["detail"], "reply failure lacks evidence")
        if item["outcome"] == "timing_unqualified":
            require(item["status"] == "ILLEGAL_VALUE" and item["detail"] == 16 and steps and
                    steps[-1][0]["event"] == 0 and not steps[-1][0]["qualified"], "timing failure lacks unqualified frame")
        if item["outcome"] == "unconfirmed_response":
            require(item["status"] == "ILLEGAL_VALUE" and item["detail"] == 17 and steps and
                    steps[-1][0]["event"] == 0 and steps[-1][0]["status"] == "OK" and
                    steps[-1][0]["qualified"] and (not steps[-1][0]["response_confirmed"] or
                        (steps[-1][0]["write"] and steps[-1][0]["execution_unknown"])) and
                    steps[-1][0]["latest_us"] <= (item["stationary_valid_until_us"] if steps[-1][0]["write"] else item["deadline_us"]), "unconfirmed failure lacks ambiguous response")
        if item["outcome"] == "deadline":
            require(item["status"] == "ILLEGAL_VALUE" and item["detail"] == 13 and steps, "deadline result is invalid")
            e = steps[-1][0]; deadline = item["stationary_valid_until_us"] if e["write"] else item["deadline_us"]
            require((e["event"] == 3 and e["delivered_us"] >= deadline) or
                    (e["event"] == 0 and e["qualified"] and e["latest_us"] > deadline) or
                    (len(steps) == item["completed_steps"] and item["completed_steps"] < total and e["delivered_us"] >= item["deadline_us"]), "deadline lacks expired budget evidence")

    @staticmethod
    def _check_recovery(item: dict) -> None:
        outcome = item.get("outcome")
        if (item.get("recovery") is not True
                or item.get("capture_read", False) is not False
                or item.get("read_kind") is not None
                or outcome not in ("recovered", "expired", "read_error", "transport_error")
                or item["ok"] != (outcome == "recovered")
                or not isinstance(item.get("transport"), str)
                or (item["ok"] and item["transport"] != "NONE")):
            raise BenchError("recovery terminal lacks consistent result evidence")
        check_counts(item, ("requested_us", "deadline_us", "finished_us"), "recovery")
        if (item["requested_us"] >= item["deadline_us"]
                or item["finished_us"] < item["requested_us"]
                or (item["ok"] and item["finished_us"] >= item["deadline_us"])):
            raise BenchError("recovery terminal deadlines are inconsistent")

    @staticmethod
    def _check_axis(item: dict, preparation: bool) -> None:
        """Validate host preparation evidence without implementing conversion."""
        def require(condition, message):
            if not condition:
                raise BenchError("host axis " + message)

        def integer(value, low, high):
            return type(value) is int and low <= value <= high

        require(item.get("bus_traffic") is False and item.get("motion_command") is False,
                "reply claims a device action")
        require(item.get("code") in ("OK", "INVALID_CONFIG", "ILLEGAL_VALUE", "UNSUPPORTED")
                and type(item.get("detail")) is int and item["ok"] == (item["code"] == "OK"),
                "validation outcome is inconsistent")
        if not item["ok"]:
            return
        require(item.get("wire_motion") == "not_requested", "host preview claims a wire motion request")
        require(integer(item.get("configuration_generation"), 1 if preparation else 0, 0xFFFFFFFF),
                "configuration generation is invalid")
        for name in ("target", "binding_generation"):
            require(integer(item.get(name), 1, 0xFFFFFFFF), "generation or target is invalid")
        require(integer(item.get("address"), 1, 247), "selected ESS address is invalid")
        if not preparation:
            scales = item.get("operator_scales")
            require(isinstance(scales, list) and len(scales) == 5, "scale inventory is incomplete")
            for scale in scales:
                require(isinstance(scale, dict) and integer(scale.get("numerator"), 0, 0xFFFFFFFF)
                        and integer(scale.get("denominator"), 1, 0xFFFFFFFF)
                        and integer(scale.get("source"), 0, 4), "scale provenance is invalid")
                require((scale["numerator"] == 0 and scale["denominator"] == 1) if scale["source"] == 0
                        else scale["numerator"] > 0, "known/unknown scale is contradictory")
            return
        requested = item.get("requested")
        require(isinstance(requested, dict) and integer(requested.get("numerator"), -2**63, 2**63 - 1)
                and integer(requested.get("denominator"), 1, 2**64 - 1)
                and requested.get("unit") in ("steps", "fullsteps", "counts", "turn", "deg", "rad", "mm")
                and integer(requested.get("frame"), 0, 2) and integer(requested.get("basis"), 0, 2)
                and integer(requested.get("rounding"), 0, 4) and type(requested.get("relative")) is bool
                and type(requested.get("wrapped")) is bool and integer(requested.get("angle_path"), 0, 2)
                and integer(requested.get("half_turn_tie"), 0, 2),
                "exact request is incomplete")
        require(not requested["wrapped"] or (not requested["relative"] and requested["frame"] != 0 and
                requested["unit"] in ("turn", "deg", "rad")), "wrapped preview lacks an explicit angular frame")
        for name in ("effective_native", "endpoint_native", "displacement_native"):
            require(integer(item.get(name), -2**63, 2**63 - 1), "native integer is invalid")
        for name in ("endpoint_known", "displacement_known", "zero_displacement", "exact_arithmetic"):
            require(type(item.get(name)) is bool, "validity is missing")
        require(item["zero_displacement"] == (item["displacement_known"] and item["displacement_native"] == 0),
                "zero displacement is inconsistent")
        require(not requested["relative"] or (item["displacement_known"]
                and item["displacement_native"] == item["effective_native"]), "relative displacement changed")
        require(requested["relative"] or (item["endpoint_known"]
                and item["endpoint_native"] == item["effective_native"]), "absolute endpoint changed")
        for name in ("rounding_error", "approximation_error_bound"):
            require(type(item.get(name)) in (int, float) and math.isfinite(item[name]), "error provenance is invalid")
        require(item["approximation_error_bound"] >= 0, "negative approximation bound")
        native = item.get("requested_native")
        if item["exact_arithmetic"]:
            require(isinstance(native, dict) and integer(native.get("integral"), -2**63, 2**63 - 1)
                    and integer(native.get("denominator"), 1, 2**64 - 1)
                    and integer(native.get("numerator"), 0, native["denominator"] - 1)
                    and type(native.get("negative")) is bool and item.get("requested_native_approximate") is None
                    and item["approximation_error_bound"] == 0, "exact native provenance is invalid")
        else:
            value = item.get("requested_native_approximate")
            require(native is None and requested["unit"] == "rad" and type(value) in (int, float)
                    and math.isfinite(value), "approximate native provenance is invalid")

    @staticmethod
    def _check_host_serial(item: dict, expected: dict | None = None) -> None:
        serial = item.get("host_serial")
        if serial is None and expected is None:
            return  # Older fake/consumer hooks do not supply serial provenance.
        if not isinstance(serial, dict) or type(serial.get("known")) is not bool:
            raise BenchError("host serial provenance is missing or invalid")
        if serial["known"]:
            valid = (type(serial.get("baud")) is int and serial["baud"] in HOST_BAUDS
                     and serial.get("format") in HOST_FORMATS
                     and Console._operation_id(serial.get("generation")))
        else:
            valid = (type(serial.get("baud")) is int and serial["baud"] == 0
                     and serial.get("format") == "unknown"
                     and type(serial.get("generation")) is int and serial["generation"] == 0)
        if not valid or (expected is not None and serial != expected):
            raise BenchError("host serial provenance does not match operation admission")
        active = item.get("active_serial")
        if isinstance(active, dict) and serial["known"]:
            parity, stops = {"8N1": (1, 1), "8N2": (1, 2), "8E1": (2, 1), "8O1": (3, 1)}[serial["format"]]
            if active != dict(known=True, baud=serial["baud"], data_bits=8, parity=parity, stop_bits=stops):
                raise BenchError("typed-read active serial differs from historical host tuple")

    def _check_host(self, handle: Command, item: dict) -> None:
        def require(condition, message):
            if not condition:
                raise BenchError("host " + message)

        if "active" not in item:
            require(item["ok"] is False and item.get("result") in
                    {"unavailable", "invalid_tuple", "unsupported", "active_tuple_unknown", "invalid_arguments", "output_full"},
                    "reply lacks tuple state")
            return
        for name in ("original", "requested", "active"):
            value = item.get(name)
            require(isinstance(value, dict) and set(value) == {"baud", "format"}
                    and type(value["baud"]) is int and value["baud"] in HOST_BAUDS
                    and value["format"] in HOST_FORMATS, "tuple is unreviewed")
        for name in ("active_known", "blocked", "configuring"):
            require(type(item.get(name)) is bool, "state flags are invalid")
        require(item["configuring"] is False and Console._operation_id(item.get("serial_generation")), "change is unsettled")
        require(item.get("device_settings_changed") is False, "claims device settings changed")
        require(item.get("failure") in {"none", "adapter", "runner", "restore"}, "failure is invalid")
        require(type(item.get("actual_baud")) is int and 0 <= item["actual_baud"] <= 4000000,
                "programmed baud is invalid")
        require((item["active_known"] and not item["blocked"] and item["failure"] == "none")
                or (not item["active_known"] and item["blocked"] and item["failure"] != "none"),
                "failure and active state disagree")
        require(item["active_known"] or item["actual_baud"] == 0, "unknown tuple claims a programmed baud")
        require(not item["active_known"] or item["active"]["baud"] * 98 <= item["actual_baud"] * 100 <= item["active"]["baud"] * 102,
                "programmed baud is unknown or outside character timing tolerance")
        rates, formats = item.get("supported_bauds"), item.get("supported_formats")
        require(isinstance(rates, list) and 1 <= len(rates) <= 4
                and all(type(rate) is int and rate in HOST_BAUDS for rate in rates)
                and len(set(rates)) == len(rates), "baud capabilities are invalid")
        require(isinstance(formats, list) and 1 <= len(formats) <= 4
                and all(type(fmt) is str and fmt in HOST_FORMATS for fmt in formats)
                and len(set(formats)) == len(formats), "format capabilities are invalid")
        require(all(item[name]["baud"] in rates and item[name]["format"] in formats
                    for name in ("original", "requested", "active")), "tuple exceeds adapter capabilities")
        timing = item.get("timing")
        require(isinstance(timing, dict) and all(type(value) is int and 0 <= value <= 0xFFFFFFFF
                                               for value in timing.values()), "timing is invalid")
        require(timing == host_timing(item["active"]["baud"], item["active"]["format"]), "timing does not match active tuple")
        old = self.serial
        args = host_arguments(handle.host_args)
        changes = handle.host_args not in ((), ("caps",))
        selected = dict(item["original"] if args.get("restore") else
                        (old["active"] if old is not None else item["active"]))
        selected.update({key: value for key, value in args.items() if key != "restore"})
        if old is not None:
            require(item["original"] == old["original"] and item["serial_generation"] >= old["serial_generation"],
                    "original tuple or serial generation changed")
            require(item["supported_bauds"] == old["supported_bauds"]
                    and item["supported_formats"] == old["supported_formats"], "adapter capabilities changed")
        if item["ok"]:
            require(item.get("result") == "done", "success result is not explicit")
            if changes:
                require(item["active_known"] and not item["blocked"]
                        and item["active"] == item["requested"] == selected, "success differs from requested tuple")
                if old is not None:
                    changed = not old["active_known"] or old["blocked"] or selected != old["active"]
                    require(item["serial_generation"] == old["serial_generation"] + int(changed), "generation differs from settled change")
                    if not changed:
                        require(all(item[key] == value for key, value in old.items()), "unchanged selection altered host state")
            elif old is not None:
                require(all(item[key] == value for key, value in old.items()), "query changed saved host state")
        else:
            require(item.get("result") in {"busy", "recovery_required", "unavailable", "unsupported", "failed", "ids_exhausted"}, "failure result is invalid")
            if item["result"] == "failed":
                require(changes and item["requested"] == selected and item["blocked"] and not item["active_known"],
                        "failed attempt differs from requested tuple")
                require(item["failure"] == "restore" if args.get("restore") else item["failure"] in {"adapter", "runner"},
                        "failed attempt reason differs from request")
                if old is not None:
                    require(item["active"] == old["active"] and item["serial_generation"] == old["serial_generation"] + 1,
                            "failed attempt tuple or generation differs")
            elif old is not None:
                require(all(item[key] == value for key, value in old.items()), "refused change altered host state")
        self.serial = {key: item[key].copy() if isinstance(item[key], (dict, list)) else item[key]
                       for key in ("original", "requested", "active", "active_known", "blocked", "serial_generation",
                                   "failure", "actual_baud", "supported_bauds", "supported_formats")}

    def _check_persistence(self, handle: Command, item: dict) -> None:
        expected = persistence_arguments(handle.host_args)
        if "action" not in item:
            if item["ok"]:
                raise BenchError("persistence reply omitted action")
            return
        def require(condition, message):
            if not condition:
                raise BenchError("persistence: " + message)
        require(type(item["action"]) is int and item["action"] == expected["action"], "wrong action")
        boot = item.get("boot_id")
        if "boot_id" in item:
            require(type(boot) is int and 0 <= boot <= 0xFFFFFFFFFFFFFFFF, "invalid boot ID")
        require(self.persistence_boot is None or boot == self.persistence_boot, "controller boot changed")
        for key in ("pending", "owned", "route_ready", "snapshot_known", "snapshot_failed", "parent_session", "finished", "restart_performed", "write_replayed"):
            require(type(item.get(key)) is bool, "invalid " + key)
        require(not item["restart_performed"] and not item["write_replayed"], "unexpected restart or replay")
        require(not item["pending"] or item["owned"], "pending work has no owner")
        require(type(item.get("invocations")) is int and 0 <= item["invocations"] <= 2 and item.get("invocation_limit") == 2, "unbounded nonvolatile invocations")
        require(item["invocations"] >= self.persistence_invocations, "invocation budget disappeared")
        require(type(item.get("verification_attempts")) is int and 0 <= item["verification_attempts"] <= 2, "unbounded verification attempts")
        plan = item.get("plan")
        if expected["action"] in (0, 1):
            require(isinstance(plan, dict) and all(plan.get(k) == v for k, v in expected.items() if k != "action"), "wrong plan")
            require(plan.get("writes") == 1 and plan.get("scope") == "all_parameters" and plan.get("stopped_required") is True and
                    plan.get("completion") == "unresolved" and plan.get("durability") == "unverified" and
                    plan.get("restart") == "required_for_proof" and plan.get("backup") == "partial_standard_config", "false source claims")
        else:
            require(plan is None, "unexpected plan")
        host = item.get("host")
        require(isinstance(host, dict) and isinstance(host.get("active"), dict) and type(host.get("active_known")) is bool and
                type(host.get("blocked")) is bool and self._operation_id(host.get("serial_generation")), "invalid host")
        if host["active_known"]:
            require(not host["blocked"] and host["active"].get("baud") in HOST_BAUDS and host["active"].get("format") in HOST_FORMATS, "invalid active tuple")
        if self.serial is not None and host["serial_generation"] != self.serial["serial_generation"]:
            self.serial = None
        regs = (16,17,19,20,21,23,24,25,64,65,66,67,68,256,257)
        windows = ((16,2),(19,3),(23,3),(64,5),(256,2),(0,4),(6,7))  # State: one 0x0006/7 read (image S, 11b8ef3).
        def snapshot(value, *, stationary=False, capture=False):
            require(isinstance(value, dict), "missing partial snapshot")
            endpoint = value.get("endpoint")
            require(isinstance(endpoint, dict) and self._operation_id(endpoint.get("target")) and self._operation_id(endpoint.get("generation")) and
                    type(endpoint.get("address")) is int and 1 <= endpoint["address"] <= 247 and endpoint.get("serial_known") is True and
                    endpoint.get("baud") in HOST_BAUDS and endpoint.get("data_bits") == 8 and
                    ((endpoint.get("parity") == 1 and endpoint.get("stop_bits") in (1,2)) or
                     (endpoint.get("parity") in (2,3) and endpoint.get("stop_bits") == 1)), "invalid snapshot endpoint")
            require(self._operation_id(value.get("configuration_generation")) and isinstance(value.get("operation_ids"), list) and
                    len(value["operation_ids"]) == 3 and all(self._operation_id(v) for v in value["operation_ids"]), "invalid snapshot IDs")
            for key, count in (("config_words",15),("identity_words",4),("motion_words",2)):
                require(isinstance(value.get(key), list) and len(value[key]) == count and
                        all(type(v) is int and 0 <= v <= 65535 for v in value[key]), "invalid " + key)
            if stationary:
                require(value["motion_words"][0] == 0 and not value["motion_words"][1] & ~0x73,
                        "invocation requires known alarm-free stopped state")
            evidence = value.get("provenance")
            require(isinstance(evidence, list) and len(evidence) == 7, "missing snapshot provenance")
            words = []
            for index, (p, window) in enumerate(zip(evidence, windows)):
                require(isinstance(p, list) and len(p) == 7 and p[:2] == list(window), "wrong read window")
                require(type(p[2]) is str and re.fullmatch(r"[0-9a-fA-F]*",p[2]) is not None and len(p[2])%2 == 0, "bad raw read")
                require(all(type(t) is int and 0 <= t <= 0xFFFFFFFFFFFFFFFF for t in p[3:]) and p[3] <= p[4] <= p[5] <= p[6], "bad read interval")
                raw=bytes.fromhex(p[2]);count=window[1]
                require(len(raw) == 5+count*2 and raw[:3] == bytes([endpoint["address"],3,count*2]) and
                        wire_crc(raw[:-2]) == int.from_bytes(raw[-2:],"little"), "invalid checked read")
                decoded=[int.from_bytes(raw[offset:offset+2],"big") for offset in range(3,3+2*count,2)]
                if index < 5: words.extend(decoded)
                elif index == 5: require(decoded == value["identity_words"], "snapshot differs from raw read")
                else: require(decoded[:2] == value["motion_words"], "snapshot differs from raw read")  # Alarm, motion.
            require(words == value["config_words"], "config differs from raw reads")
            if capture:
                # The owner sends identity first, then config and state. Ordinary
                # cached prerequisites can come from independent operations.
                ordered = [evidence[5], *evidence[:5], evidence[6]]
                require(len(set(value["operation_ids"])) == 1 and
                        all(a[6] <= b[3] for a, b in zip(ordered, ordered[1:])),
                        "mixed or out-of-order persistence capture")
            return value
        baseline=item.get("baseline")
        witness = item.get("witness")
        if baseline is not None:
            snapshot(baseline, capture=bool(witness))
            require(item["snapshot_known"], "unknown baseline was published")
        c=item.get("context");old=self.persistence
        # A new snapshot can replace a finished witness, never an open invocation.
        if expected["action"] == 4 and item["ok"] and self.persistence_finished and c is None:
            old = None
        if old or (item["ok"] and expected["action"] in (1,2)):
            require(isinstance(c,dict), "retained context disappeared")
        if c is not None:
            require(item["invocations"] and isinstance(c,dict) and self._operation_id(c.get("operation_id")), "invalid context ID")
            new = old is None or c["operation_id"] != old["operation_id"]
            require(new and old is None or not new or expected["action"] == 1, "session replaced without begin")
            require(c.get("kind") in ("save","factory-restore") and c.get("register") == 45 and
                    c.get("value") == (66 if c["kind"] == "save" else 65), "wrong command encoding")
            for key in ("effects","uncertain","snapshot_complete","verification_known","live_readback_known","restart_required_for_proof",
                        "manual_intervention_required","communication_changed","configuration_invalidated","complete_backup","restart_observed"):
                require(type(c.get(key)) is bool, "invalid context " + key)
            require(not c["snapshot_complete"], "partial snapshot claimed complete")
            require(type(c.get("state")) is int and c["state"] in (1,2,3) and type(c.get("outcome")) is int and 0 <= c["outcome"] <= 7 and
                    type(c.get("execution")) is int and 0 <= c["execution"] <= 3 and c.get("persistence") in (0,1), "invalid operation state")
            require((c["state"] == 1 and c["outcome"] == 0) or (c["state"] == 2 and c["outcome"] == 1) or
                    (c["state"] == 3 and 2 <= c["outcome"] <= 7), "state/outcome mismatch")
            require(c["uncertain"] == (c["execution"] == 3) and c["configuration_invalidated"] == c["effects"], "lost execution uncertainty/effects")
            require(type(c.get("verification_count")) is int and 0 <= c["verification_count"] <= item["verification_attempts"] and
                    bool(c["verification_count"]) == c["verification_known"],
                    "unbounded verification or missing owner attempt")
            for key in ("matching_fields","verified_fields"):
                require(type(c.get(key)) is int and 0 <= c[key] <= 32767, "invalid field mask")
            require(all(type(c.get(k)) is int and 0 <= c[k] <= 0xFFFFFFFFFFFFFFFF for k in ("started_us","deadline_us","restart_us")) and
                    c["started_us"] < c["deadline_us"], "invalid write budget")
            witnessed = isinstance(witness, dict) and bool(witness.get("save_id"))
            before=snapshot(c.get("before"), stationary=True, capture=witnessed);after=c.get("verification")
            if witnessed and baseline is not None:
                require(baseline == before, "conflicting witness baseline")
            if c["verification_known"]:
                snapshot(after, stationary=True, capture=True)
                require(c["verification_count"] > 0 and c["live_readback_known"], "missing verification")
                require(after["endpoint"] == before["endpoint"] and after["identity_words"][:2] == before["identity_words"][:2] and
                        after["configuration_generation"] >= before["configuration_generation"], "verification changed binding/identity")
            else:
                require(after is None and not c["live_readback_known"] and not c["matching_fields"] and not c["verified_fields"], "fabricated readback")
            wire=c.get("write_evidence")
            require(isinstance(wire,dict), "missing write evidence")
            for key in ("step","event","received_length","tx_accepted","earliest_us","latest_us","delivered_us","frame_error"):
                require(type(wire.get(key)) is int and 0 <= wire[key] <= 0xFFFFFFFFFFFFFFFF, "invalid wire " + key)
            for key in ("tx_complete","response_confirmed","qualified","execution_unknown"):
                require(type(wire.get(key)) is bool, "invalid wire " + key)
            require(wire["step"] == 0 and wire["event"] in (0,1,2,3) and wire["tx_accepted"] <= 8 and
                    (not wire["tx_complete"] or wire["tx_accepted"] == 8), "invalid TX/event")
            raw_hex=wire.get("raw_hex")
            require(type(raw_hex) is str and re.fullmatch(r"[0-9a-fA-F]*",raw_hex) is not None and len(raw_hex)%2 == 0, "bad raw write")
            raw=bytes.fromhex(raw_hex)
            require(len(raw) == min(9,wire["received_length"]), "lost raw write bytes")
            if c["state"] != 1:
                require(c["effects"] == bool(wire["tx_accepted"] or wire["execution_unknown"]), "lost effects")
            if wire["qualified"]:
                require(wire["event"] == 0 and c["started_us"] <= wire["earliest_us"] <= wire["latest_us"] <= wire["delivered_us"], "invalid write interval")
            else:
                require(wire["earliest_us"] == wire["latest_us"] == 0, "unqualified write bounds")
            if wire["delivered_us"]:
                if wire["event"] == 0:
                    require(wire["tx_complete"] and wire["tx_accepted"] == 8, "FRAME lacks completed TX")
                else:
                    require(not wire["qualified"] and not wire["response_confirmed"], "local event claims a response")
            if c["verification_known"]:
                eligible = wire["delivered_us"] + (SAVE_QUIET_US if c["effects"] else 0)
                require(all(p[3] >= max(c["restart_us"], eligible) for p in after["provenance"]), "verification reused stale reads")
            if c["restart_observed"]:
                require(c["kind"] == "save" and c["effects"] and c["verification_known"] and
                        self._operation_id(c.get("restart_source")) and wire["delivered_us"] < c["restart_us"],
                        "restart lacks a post-SAVE observation")
            else:
                require(c["restart_us"] == 0 and c.get("restart_source") == 0, "source without an observed restart")
            if wire["delivered_us"] and wire["event"] == 0:
                require((wire.get("status"), wire.get("detail"), wire["frame_error"]) ==
                        _evidence._reply_status(raw, wire["received_length"], before["endpoint"]["address"],
                                                6, 8, (c["register"], c["value"])), "write status differs from raw reply")
            if c["state"] != 1:
                require(EXECUTIONS[c["execution"]] == _evidence.write_execution(wire, c["deadline_us"]),
                        "execution differs from write evidence")
            if c["execution"] == 1 or c["state"] == 2:
                require(c["state"] == 2 and c["outcome"] == 1 and c["execution"] == 1 and c.get("status") == wire.get("status") == "OK" and
                        wire["qualified"] and wire["response_confirmed"] and wire["tx_complete"] and not wire["execution_unknown"] and
                        wire["latest_us"] <= c["deadline_us"], "false acknowledgement")
            if c["execution"] == 2:
                require(len(raw) == 5 and raw[:2] == bytes([before["endpoint"]["address"],0x86]) and raw[2] in (1,2,3,4,6,7) and
                        wire.get("status") == "EXCEPTION" and wire.get("detail") == raw[2] and wire_crc(raw[:-2]) == int.from_bytes(raw[-2:],"little") and
                        wire["qualified"] and wire["response_confirmed"] and not wire["execution_unknown"] and
                        wire["latest_us"] <= c["deadline_us"], "false rejected execution")
            fields=c.get("fields")
            require(isinstance(fields,list) and len(fields) == 15, "missing field uncertainty")
            matching=verified=0
            for index,(f,reg) in enumerate(zip(fields,regs)):
                require(isinstance(f,list) and len(f) == 6 and f[0] == reg and f[1] == before["config_words"][index] and
                        type(f[2]) is int and 0 <= f[2] <= 65535 and f[3] == ("RW/S" if reg >= 256 else "RW") and
                        type(f[4]) is bool and type(f[5]) is bool, "invalid per-field evidence")
                require(f[4] == c["verification_known"] and (not f[4] or f[2] == after["config_words"][index]), "field differs from readback")
                if f[4] and f[1] == f[2]:matching |= 1 << index
                if f[5]:
                    require(f[4] and f[1] == f[2] and c["kind"] == "save" and c["restart_observed"] and
                            self._operation_id(c.get("restart_source")) and wire["delivered_us"] < c["restart_us"] <= min(p[3] for p in after["provenance"]), "false durability proof")
                    verified |= 1 << index
            require(c["matching_fields"] == matching and c["verified_fields"] == verified and
                    verified == (matching if c["restart_observed"] else 0) and c["persistence"] == bool(verified),
                    "wrong persistence masks")
            require(c["restart_required_for_proof"] == (not bool(verified)), "false restart proof requirement")
            if item["ok"] and expected["action"] == 1:
                require(new and c["kind"] == expected["kind"] and item["owned"] and item["route_ready"] and c["verification_count"] == 0, "invalid begin")
            if old and not new:
                require(item["verification_attempts"] >= self.persistence_attempts, "verification attempt disappeared")
                for key in ("kind","register","value","before","started_us","deadline_us","backup_source","complete_backup"):
                    require(c.get(key) == old.get(key), "immutable context changed: " + key)
                require(not old["effects"] or c["effects"], "effects disappeared")
                if old["state"] != 1:
                    require(all(c[k] == old[k] for k in ("state","outcome","execution","write_evidence","uncertain")), "write result changed")
                require(c["verification_count"] >= old["verification_count"], "verification disappeared")
                if c["verification_count"] == old["verification_count"]:
                    require(c["verification"] == old["verification"] and c["restart_observed"] == old["restart_observed"],
                            "comparison changed without a new verification")
                elif old["verification_known"]:
                    previous = old["verification"]
                    require(after["operation_ids"][0] > previous["operation_ids"][0] and
                            after["provenance"][5][3] >= previous["provenance"][6][6],
                            "verification reused the previous capture")
        self._check_persistence_witness(expected, item, require)
        if item["ok"] and expected["action"] == 3:
            require(not item["pending"] and item["owned"] == item["parent_session"] and item["finished"] and host["active_known"] and not host["blocked"], "finish did not settle host/ownership")
            require(c is None or not c["effects"] or c["verification_known"], "finish lacks post-write verification")
        if item["ok"] and expected["action"] == 5:
            before = c["before"] if c is not None and not item["finished"] else baseline
            require(before is not None and item["owned"] and host["active_known"] and not host["blocked"], "host restore lacks retained context")
            endpoint=before["endpoint"]
            fmt="8N2" if endpoint["stop_bits"] == 2 else {1:"8N1",2:"8E1",3:"8O1"}[endpoint["parity"]]
            require(host["active"] == dict(baud=endpoint["baud"],format=fmt), "host differs from before tuple")
        self.persistence = json.loads(json.dumps(c))
        self.persistence_witness = json.loads(json.dumps(item.get("witness")))
        self.persistence_baseline = json.loads(json.dumps(baseline))
        if item["ok"] and expected["action"] in (1, 4):
            self.persistence_marker = None
        elif item["ok"] and expected["action"] == PERSISTENCE_WITNESS["marker"]:
            self.persistence_marker = expected["speed"]
        self.persistence_finished = item["finished"]
        self.persistence_boot = boot
        self.persistence_invocations=item["invocations"]
        self.persistence_attempts = item["verification_attempts"]

    @staticmethod
    def _check_witness_write(write, witness, kind, earliest, require):
        """Check the same parameter-write session, including its FC10 echo and FC03 readback."""
        Console._check_parameter_session(write, require)
        require(write["kind"] == kind and write["address"] == witness["address"] and
                write["target_generation"] == witness["binding"] and
                write["serial_generation"] == witness["serial_generation"] and
                write["configuration_generation"] == witness["configuration_generation"] + (2 if kind == "velocity_restore" else 1) and
                write["snapshot_id"] < write["operation_id"] <= 0xFFFFFFFF and
                earliest <= write["started_us"] < write["deadline_us"], "wrong JOG source, target or interval")
        if not write["session_ok"]:
            return  # Keep the actual failed or incomplete attempt visible.
        require(not write["cancelled"], "cancelled JOG write claimed success")
        start = write["started_us"]
        for key, size, function, length, echo in (("write_evidence", 15, 16, 8, (29, 3)),
                                                   ("read_evidence", 8, 3, 11, None)):
            e = write[key]
            raw = bytes.fromhex(e["rx_hex"])
            require(e["event"] == 0 and e["tx_accepted"] == size and e["tx_complete"] and e["qualified"] and
                    e["response_confirmed"] and not e["execution_unknown"] and e["status"] == "OK" and
                    start <= e["earliest_us"] <= e["latest_us"] <= e["delivered_us"] <= write["finished_us"] and
                    e["latest_us"] <= write["deadline_us"] and
                    _evidence._reply_status(raw, len(raw), write["address"], function, length, echo) == ("OK", 0, 0),
                    "unconfirmed JOG " + key)
            start = e["delivered_us"]
        require(raw[3:-2] == b"".join(v.to_bytes(2, "big") for v in write["words"]), "JOG readback differs")

    def _check_persistence_witness(self, expected, item, require):
        w, c = item.get("witness"), item.get("context")
        old = self.persistence_witness
        admitted = item["ok"] and expected["action"] in PERSISTENCE_WITNESS.values()
        if w is None:
            require(not admitted and not (c and c["restart_observed"]), "missing JOG witness")
            if old:
                closing = item["ok"] and expected["action"] == 3 and not old["save_id"]
                replacing = old["save_id"] and item["ok"] and expected["action"] in (1, 4) and self.persistence_finished
                require(closing or replacing, "open witness disappeared")
            return
        require(isinstance(w, dict) and w.get("phase") in ("baseline", "ready", "saved", "marking", "marked",
                "restarting", "restarted", "restoring", "restored", "failed"), "invalid witness phase")
        phase = w["phase"]
        require(type(w.get("boot_id")) is int and w["boot_id"] and w["boot_id"] == item.get("boot_id"),
                "witness belongs to another controller boot")
        require(type(w.get("error")) is str and (w["error"] != "none") == (phase == "failed") and
                type(w.get("power_cycle")) is bool and "marker" in w and "restore" in w, "invalid witness result")
        if phase in ("baseline", "marking", "restarting", "restoring"):
            require(item["pending"], "incomplete witness lost its pending operation")
        for key in ("address", "binding", "serial_generation", "configuration_generation", "snapshot_id", "baseline_source"):
            require(self._operation_id(w.get(key)), "invalid witness " + key)
        for key in ("save_id", "prior_id", "after_id", "observation_source"):
            require(type(w.get(key)) is int and 0 <= w[key] <= 0xFFFFFFFF, "invalid witness " + key)
        for key in ("baseline_us", "prior_us", "observed_us", "after_us"):
            require(type(w.get(key)) is int and 0 <= w[key] <= 0xFFFFFFFFFFFFFFFF, "invalid witness " + key)
        for key in ("stored", "prior", "after"):
            require(isinstance(w.get(key), list) and len(w[key]) == 3 and
                    all(type(v) is int and 0 <= v <= 65535 for v in w[key]), "invalid witness " + key)
        stored, marker, restore = w["stored"], w["marker"], w["restore"]
        require(w["baseline_us"] and w["baseline_source"] != w["snapshot_id"] and 1 <= stored[0] <= 3000 and
                max(stored[1:]) <= 2000, "invalid stored JOG")
        if phase in ("baseline", "ready", "saved", "marking", "marked"):
            require(not (w["power_cycle"] or w["observation_source"] or w["observed_us"] or
                         w["after_id"] or w["after_us"] or restore), "premature power evidence")
        if admitted:
            require(item["pending"] and item["owned"] and not item["parent_session"] and
                    phase == {6: "baseline", 7: "marking", 8: "restarting", 9: "restoring"}[expected["action"]] and
                    witness_matches(expected, w), "admitted witness differs from request")
        before = (c or {}).get("before") if w["save_id"] else item.get("baseline")
        require(before and w["address"] == before["endpoint"]["address"] == before["identity_words"][2] and
                w["binding"] == before["endpoint"]["generation"] and w["snapshot_id"] == before["operation_ids"][0] and
                w["configuration_generation"] == before["configuration_generation"], "witness differs from snapshot")
        endpoint, words = before["endpoint"], before["config_words"]
        fmt = "8N2" if endpoint["stop_bits"] == 2 else {1: "8N1", 2: "8E1", 3: "8O1"}[endpoint["parity"]]
        state = bytes.fromhex(before["provenance"][6][2])
        require(before["identity_words"][:2] == [0x4EEA, 0x0029] and words[2] in (0, w["address"]) and
                words[3] < 4 and (115200, 38400, 19200, 9600)[words[3]] == endpoint["baud"] and
                words[4] == HOST_FORMATS.index(fmt) and not words[8] and max(words[9:13]) <= 3 and
                not before["motion_words"][0] and not before["motion_words"][1] & ~0x13 and
                state[7:9] == state[15:17] == bytes(2) and w["baseline_us"] >= before["provenance"][6][6],
                "unsupported endpoint or unsafe JOG baseline")
        if not w["save_id"] or not item["finished"]:
            require(item["owned"] and not item["parent_session"], "witness lost its standalone lease")
            if phase != "failed":
                require(item["host"]["active_known"] and item["host"]["active"] == dict(baud=endpoint["baud"], format=fmt) and
                        item["host"]["serial_generation"] == w["serial_generation"], "witness changed host")
        if phase == "ready" or w["save_id"]:
            require(w["prior_id"] > w["snapshot_id"] and w["prior"] == stored and w["prior_us"] >= w["baseline_us"],
                    "RAM differs from the stated stored baseline")
        if old:
            require(old["snapshot_id"] == w["snapshot_id"] and
                    (old["save_id"] or before == self.persistence_baseline), "changed witness snapshot")
            require(old["phase"] != "failed" or w == old, "failed witness changed")
            require(not old["save_id"] or old["save_id"] == w["save_id"], "lost witness invocation")
            for key in ("baseline_source", "baseline_us", "stored", "serial_generation"):
                require(w[key] == old[key], "changed witness " + key)
            if old["prior_id"]:
                for key in ("prior_id", "prior_us", "prior"):
                    require(w[key] == old[key], "changed JOG prior " + key)
            if old["marker"] and old["marker"]["session_ok"]:
                require(marker == old["marker"], "confirmed marker changed")
            if old["observation_source"]:
                for key in ("observation_source", "observed_us", "power_cycle"):
                    require(w[key] == old[key], "changed power observation " + key)
            if old["after_id"]:
                for key in ("after_id", "after_us", "after", "restore"):
                    require(w[key] == old[key], "changed JOG result " + key)
        if not w["save_id"]:
            require(phase in ("baseline", "ready", "failed") and marker is None and restore is None and
                    not (c and c["restart_observed"]), "unbound marker or restart")
            return
        require(c["kind"] == "save" and not c["communication_changed"] and
                c["operation_id"] == w["save_id"] > w["prior_id"] and
                w["prior_us"] <= c["started_us"] < before["provenance"][5][3] + 60_000_000,
                "wrong or stale SAVE invocation")
        if item["finished"]:
            require(not item["snapshot_failed"] and phase in ("saved", "restored", "restarted"),
                    "finished an unsettled witness")
        # A later endpoint failure leaves the completed JOG check and any earlier
        # comparison intact. Check that evidence without clearing the failure.
        if phase == "failed" and w["error"] == "endpoint_changed" and w["after_id"]:
            require(item["snapshot_failed"] and item["owned"], "lost failed capture")
            phase = "restarted" if w["power_cycle"] else "restored"
        if marker is not None:
            require(isinstance(marker, dict) and c["effects"] and c["execution"] in (1, 3) and phase != "saved",
                    "invalid marker or SAVE")
            self._check_witness_write(marker, w, "velocity_jog_set", c["write_evidence"]["delivered_us"] + SAVE_QUIET_US, require)
            speed = marker["words"][0]
            requested = expected.get("speed", self.persistence_marker) if item["ok"] else self.persistence_marker
            require(w["save_id"] < marker["snapshot_id"] and 0 < speed <= VELOCITY_LEGACY_MAX_RPM and
                    speed != stored[0] and marker["words"][1:] == stored[1:] and requested in (None, speed),
                    "wrong marker source, speed or ramps")
        if phase in ("marked", "restarting", "restoring", "restarted", "restored"):
            require(marker and marker["session_ok"], "missing confirmed marker")
        if phase in ("restarting", "restoring", "restarted", "restored"):
            require(w["observation_source"] not in (0, w["baseline_source"], w["snapshot_id"], w["save_id"], marker["operation_id"]) and
                    w["observed_us"] > marker["finished_us"] and
                    w["power_cycle"] == (phase in ("restarting", "restarted")), "invalid power observation")
        if restore is not None:
            require(isinstance(restore, dict) and not w["power_cycle"], "restore cannot prove a restart")
            self._check_witness_write(restore, w, "velocity_restore", w["observed_us"], require)
            require(restore["words"] == stored and restore["snapshot_id"] == w["prior_id"], "wrong JOG inverse")
        if phase in ("restarted", "restored"):
            require(w["after_id"] > marker["operation_id"] and w["after_us"] > w["observed_us"] and
                    w["after"] == stored, "missing fresh stored JOG comparison")
            if phase == "restored":
                require(restore and restore["session_ok"] and restore["operation_id"] == w["after_id"] and
                        restore["finished_us"] == w["after_us"], "missing confirmed JOG inverse")
        if c["restart_observed"]:
            require(phase == "restarted" and w["observation_source"] == c["restart_source"] and
                    w["observed_us"] == c["restart_us"], "restart differs from the witnessed drive cycle")
        after = c["verification"]
        if not after:
            require(not (item["finished"] and c["effects"]), "finished without a verification")
            return
        require(after["identity_words"] == before["identity_words"] and after["config_words"][2:5] == words[2:5] and
                not after["motion_words"][1] & ~0x13 and bytes.fromhex(after["provenance"][6][2])[15:17] == bytes(2),
                "verification changed endpoint or stationary feedback")
        operation = after["operation_ids"][0]
        if marker and after["provenance"][6][6] > marker["started_us"]:
            require(phase in ("restarted", "restored") and c["restart_observed"] == w["power_cycle"] and
                    after["provenance"][5][3] >= w["after_us"] and operation > w["after_id"] and
                    after["configuration_generation"] == w["configuration_generation"] + 3,
                    "missing fresh verification after the marker")
        else:
            require(not c["restart_observed"] and operation > w["save_id"] and
                    (not marker or (not item["finished"] and operation < marker["snapshot_id"])) and
                    after["configuration_generation"] == w["configuration_generation"] + int(c["effects"]),
                    "invalid live verification before the marker")

    @staticmethod
    def _check_commissioning(handle: Command, item: dict) -> None:
        """Wired bench 17 replies: local statements and the custom node route back."""
        request = commissioning_arguments(handle.command, handle.host_args or ())
        def require(condition, message):
            if not condition:
                raise BenchError(handle.command + ": " + message)
        def integer(value, low=0, high=0xFFFFFFFFFFFFFFFF):
            return type(value) is int and low <= value <= high
        def token(value):
            return type(value) is str and re.fullmatch(r"[0-9a-f]{8}", value) is not None
        result, fact = item.get("result"), item.get("fact")
        if handle.command == "persistence-node":
            require(result == "done" if item["ok"] else result in NODE_REFUSALS, "invalid disposition")
            require(item.get("request") == request["action"] and type(item.get("pending")) is bool and
                    integer(item.get("operation_id"), 0, 0xFFFFFFFF) and item.get("error") in NODE_ERRORS,
                    "invalid session header")
            record, restore = item.get("record"), item.get("restore")
            require(isinstance(record, dict) and isinstance(restore, dict), "missing record or restore state")
            require(type(record.get("present")) is bool and integer(record.get("word"), 0, 255) and
                    integer(record.get("source"), 0, 0xFFFFFFFF) and integer(record.get("address"), 0, 247) and
                    (record["present"] or (not record["source"] and not record["address"])), "invalid record")
            for key in ("attempted", "readback_known", "ok"):
                require(type(restore.get(key)) is bool, "invalid restore " + key)
            require(restore.get("execution") in EXECUTIONS and integer(restore.get("word"), 0, 255) and
                    integer(restore.get("previous"), 0, 0xFFFF), "invalid restore state")
            require(not restore["ok"] or (restore["readback_known"] and restore["readback"] == restore["word"] and
                                          restore["execution"] == "acknowledged"), "restore claimed without its readback")
            if item["ok"] and request["action"] == "restore":
                require(restore["attempted"] and restore["word"] == request["value"] and restore["source"] == request["source"],
                        "accepted restore differs from the request")
            for name in ("write_evidence", "read_evidence"):
                require(isinstance(item.get(name), dict), "missing " + name)
            return
        if request["action"] in ("install", "revoke") or not item["ok"]:
            valid = (result == "done" and fact is None) if item["ok"] else \
                (result in FACT_REFUSALS and (result in QUALIFICATION_FACT_REFUSALS) == (fact is not None))
            require(valid and "operation_id" not in item, "not an exact local disposition")
            return
        require(result == "done" and type(item.get("present")) is bool and item.get("validity") in FACT_VALIDITIES and
                item.get("bus_traffic") is False, "invalid inspection")
        require(item["present"] or item["validity"] == "none", "absent statement reported valid")
        for key in ("target", "generation", "binding_generation", "configuration_generation", "serial_generation",
                    "installed_us", "now_us", "maximum_age_us"):
            require(integer(item.get(key)), "invalid " + key)
        for key in ("stationary", "effects", "route_back"):
            require(type(item.get(key)) is bool, "invalid " + key)
        if handle.command.startswith("communication"):
            require(item.get("field") in ("none", "address", "baud", "format") and type(item.get("dip_off")) is bool and
                    (item["field"] == "none") == (not item["present"]), "invalid communication statement")
        else:
            require(item.get("kind") in ("none", "save", "factory-restore") and token(item.get("backup_token")) and
                    type(item.get("complete_backup")) is bool, "invalid persistence statement")

    def _check_communication(self, handle: Command, item: dict) -> None:
        expected = communication_arguments(handle.host_args)
        # Syntax/availability errors have no session snapshot. Other refusals
        # retain exactly the same diagnostics as inspection.
        if "action" not in item:
            if item["ok"]:
                raise BenchError("communication reply omitted action")
            return
        def require(condition, message):
            if not condition:
                raise BenchError("communication: " + message)
        require(type(item["action"]) is int and item["action"] == expected["action"], "wrong requested action")
        for key in ("pending", "owned", "route_ready", "save_sent", "restart_performed", "write_replayed"):
            require(type(item.get(key)) is bool, "invalid " + key)
        require(not any(item[k] for k in ("save_sent", "restart_performed", "write_replayed")), "unexpected persistence/replay")
        require(not item["pending"] or item["owned"], "pending transaction has no owner")
        plan = item.get("plan")
        if expected["action"] in (0, 1):
            require(isinstance(plan, dict), "missing candidate plan")
            require(all(plan.get(k) == v for k, v in expected.items() if k != "action"), "plan differs from request")
            require(type(plan.get("address")) is int and 1 <= plan["address"] <= 247, "invalid target")
            address = expected["field"] == "address"
            require(plan.get("writes") == 1 and plan.get("activation") == "unresolved" and
                    plan.get("save") == ("required" if address else "unresolved") and
                    plan.get("restart") == ("unresolved" if address else "required"), "false source requirements")
        else:
            require(plan is None, "unexpected plan")
        host = item.get("host")
        require(isinstance(host, dict) and isinstance(host.get("active"), dict), "missing host context")
        require(type(host.get("active_known")) is bool and type(host.get("blocked")) is bool, "invalid host state")
        require(type(host.get("serial_generation")) is int and 1 <= host["serial_generation"] <= 0xFFFFFFFF, "invalid host generation")
        if host["active_known"]:
            require(not host["blocked"] and host["active"].get("baud") in HOST_BAUDS and
                    host["active"].get("format") in HOST_FORMATS, "unsettled known host")
        # A communication session can explicitly change UART settings. The
        # compact nested view is not the full HostSnapshot; refresh it through
        # `host` before applying full-snapshot immutability checks again.
        if self.serial is not None and host["serial_generation"] != self.serial["serial_generation"]:
            self.serial = None
        c = item.get("context")
        old = self.communication
        if item["owned"] or (item["ok"] and expected["action"] in (1, 2, 3, 4, 5, 6)) or old:
            require(isinstance(c, dict), "session lost retained context")
        candidate_check = self.communication_candidate
        if c is not None:
            require(isinstance(c, dict) and self._operation_id(c.get("operation_id")), "invalid context")
            new_session = old is None or c["operation_id"] != old["operation_id"]
            if old and new_session:
                require(expected["action"] == 1, "session changed without begin")
            if new_session:
                candidate_check = None
            for key in ("readback_known", "observed_active_known", "activation_unknown", "effects", "uncertain"):
                require(type(c.get(key)) is bool, "invalid context " + key)
            require(c["activation_unknown"], "readback cannot establish activation")
            require(type(c.get("confirmations")) is int and 0 <= c["confirmations"] <= 2, "unbounded confirmations")
            require(type(c.get("state")) is int and c["state"] in (1, 2, 3) and type(c.get("execution")) is int and c["execution"] in (0, 1, 2, 3), "invalid operation state")
            require(type(c.get("step")) is int and c["step"] == c["confirmations"], "step/confirmation mismatch")
            require(type(c.get("outcome")) is int and 0 <= c["outcome"] <= 10 and type(c.get("write_outcome")) is int and 0 <= c["write_outcome"] <= 10, "invalid outcome")
            require((c["state"] == 1 and c["outcome"] == 0) or (c["state"] == 2 and c["outcome"] in (1, 3)) or
                    (c["state"] == 3 and c["outcome"] in (2, 4, 5, 6, 7, 8, 9, 10)), "state/outcome mismatch")
            require(c.get("field") in ("address", "baud", "format") and c.get("register") == {"address":19,"baud":20,"format":21}[c["field"]], "wrong field/register")
            address_setting = c["field"] == "address"
            require(c.get("save") == ("required" if address_setting else "unresolved") and
                    c.get("restart") == ("unresolved" if address_setting else "required"), "false retained source requirements")
            require(type(c.get("requested")) is int and (1 <= c["requested"] <= 247 if c["field"] == "address" else 0 <= c["requested"] <= 3), "invalid candidate value")
            require(c["step"] > 0 or c["write_outcome"] == c["outcome"], "write outcome mismatch")
            require(c["step"] == 0 or c["write_outcome"] != 0, "confirmation lacks completed write")
            for name in ("before", "requested_endpoint", "observed_active"):
                require(isinstance(c.get(name), dict), "missing " + name)
            for name in ("before", "requested_endpoint"):
                endpoint = c[name]
                require(self._operation_id(endpoint.get("target")) and self._operation_id(endpoint.get("generation")) and
                        type(endpoint.get("address")) is int and 1 <= endpoint["address"] <= 247 and endpoint.get("serial_known") is True and
                        endpoint.get("baud") in HOST_BAUDS and endpoint.get("data_bits") == 8 and
                        ((endpoint.get("parity") == 1 and endpoint.get("stop_bits") in (1,2)) or
                         (endpoint.get("parity") in (2,3) and endpoint.get("stop_bits") == 1)), "invalid candidate endpoint")
            candidate = dict(c["before"])
            if c["field"] == "address":candidate["address"] = c["requested"]
            elif c["field"] == "baud":candidate["baud"] = (115200,38400,19200,9600)[c["requested"]]
            else:
                candidate["parity"] = (1,1,2,3)[c["requested"]]
                candidate["stop_bits"] = 2 if c["requested"] == 1 else 1
            require(candidate == c["requested_endpoint"], "requested tuple differs from exact candidate")
            require(isinstance(c.get("confirmation_evidence"), list) and len(c["confirmation_evidence"]) == c["confirmations"], "missing confirmation evidence")
            observations = [c.get("write_evidence"), *c["confirmation_evidence"]]
            for index, evidence in enumerate(observations):
                require(isinstance(evidence, dict), "missing wire observation")
                for key in ("eligible_us", "deadline_us"):
                    require(type(evidence.get(key)) is int and 0 <= evidence[key] <= 0xFFFFFFFFFFFFFFFF, "invalid retained " + key)
                require(isinstance(evidence.get("wire"), dict), "missing wire diagnostics")
                if evidence["deadline_us"]:
                    require(evidence["eligible_us"] < evidence["deadline_us"], "invalid transaction budget")
                else:
                    require(evidence["eligible_us"] == 0 and not evidence["wire"].get("delivered_us", 0), "published evidence lost its budget")
                if index == 0 and c.get("write_outcome", 0) != 0:
                    require(evidence["deadline_us"] > 0, "terminal write lost its budget")
                if not evidence["deadline_us"]:
                    require(index == c["step"] and c["state"] == 1, "terminal observation has no budget")
                    continue
                require(evidence.get("endpoint") == c["before"] if index == 0 else evidence.get("endpoint") in (c["before"],c["requested_endpoint"]), "foreign evidence endpoint")
                wire = evidence["wire"]
                require(type(wire.get("step")) is int and wire["step"] == index and wire.get("event") in (0,1,2,3), "wrong wire step/event")
                for key in ("tx_accepted","received_length","earliest_us","latest_us","delivered_us","frame_error"):
                    require(type(wire.get(key)) is int and 0 <= wire[key] <= 0xFFFFFFFFFFFFFFFF, "invalid wire " + key)
                for key in ("tx_complete","response_confirmed","qualified","execution_unknown"):
                    require(type(wire.get(key)) is bool, "invalid wire flag " + key)
                require(wire["tx_accepted"] <= 8 and (not wire["tx_complete"] or wire["tx_accepted"] == 8), "invalid TX evidence")
                raw_hex=wire.get("raw_hex")
                require(type(raw_hex) is str and re.fullmatch(r"[0-9a-fA-F]*",raw_hex) is not None and len(raw_hex)%2 == 0, "invalid raw frame")
                raw=bytes.fromhex(raw_hex)
                require(len(raw) == min(9,wire["received_length"]), "raw frame retention mismatch")
                if wire["qualified"]:
                    require(wire["event"] == 0 and evidence["eligible_us"] <= wire["earliest_us"] <= wire["latest_us"] <= wire["delivered_us"], "invalid qualified interval")
                else:require(wire["earliest_us"] == wire["latest_us"] == 0, "unqualified interval has bounds")
                if wire["event"] == 0:
                    require(wire["tx_accepted"] == 8 and wire["tx_complete"], "FRAME without completed request")
                else:require(not wire["qualified"] and not wire["response_confirmed"], "local event claims response")
                if wire["event"] == 0:
                    require((wire.get("status"), wire.get("detail"), wire["frame_error"]) ==
                            _evidence._reply_status(raw, wire["received_length"], evidence["endpoint"]["address"],
                                6 if index == 0 else 3, 8 if index == 0 else 7,
                                (c["register"], c["requested"]) if index == 0 else None), "wire status differs from raw reply")
                else:
                    require(wire.get("status") != "OK", "local event claims successful codec status")
                require(type(evidence.get("readback_known")) is bool and type(evidence.get("readback")) is int and
                        0 <= evidence["readback"] <= 65535, "invalid retained readback")
                if evidence.get("readback_known"):
                    require(index > 0 and wire.get("status") == "OK" and wire["qualified"] and wire["response_confirmed"] and
                            not wire["execution_unknown"] and wire["latest_us"] <= evidence["deadline_us"] and evidence.get("readback") == int.from_bytes(raw[3:5],"big"), "unproven readback")
            if c["state"] == 2:
                latest=observations[c["step"]];wire=latest["wire"]
                require(c.get("status") == "OK" and wire.get("status") == "OK" and wire["qualified"] and wire["response_confirmed"] and
                        not wire["execution_unknown"] and wire["latest_us"] <= latest["deadline_us"], "false terminal success")
                if c["step"] == 0:
                    require(c["outcome"] == 1 and c["execution"] == 1 and c["field"] != "address", "unproven acknowledgement")
                else:
                    require(c["outcome"] == 3 and latest.get("readback_known") is True and c["readback_known"] and
                            c["readback"] == latest["readback"] == c["requested"] and not c["uncertain"] and c["observed_active_known"], "false confirmed success")
            write=observations[0]["wire"]
            if c["write_outcome"]:
                require(c["effects"] == bool(write["tx_accepted"] or write["execution_unknown"]), "lost write effects")
                execution = _evidence.write_execution(write, observations[0]["deadline_us"])
                if c["field"] == "address" and execution == "acknowledged":
                    execution = "unknown"  # The address activation rule remains unresolved.
                require(EXECUTIONS[c["execution"]] == execution, "execution differs from write evidence")
                uncertain = execution in ("acknowledged", "unknown")
                previous_readback = None
                for evidence in c["confirmation_evidence"]:
                    if not evidence.get("readback_known"):
                        continue
                    readback = evidence["readback"]
                    if readback == c["requested"]:
                        uncertain = False
                    elif c["effects"] and (execution != "rejected" or readback != c["previous"] or
                            (previous_readback is not None and readback != previous_readback)):
                        uncertain = True
                    previous_readback = readback
                require(c["uncertain"] == uncertain, "uncertainty differs from write and readback evidence")
                require(c["readback_known"] == (previous_readback is not None) and
                        (previous_readback is None or c["readback"] == previous_readback), "readback differs from retained evidence")
                if c["execution"] == 1 or c["write_outcome"] in (1,2):
                    require(write.get("status") == "OK" and write["qualified"] and write["response_confirmed"] and
                            not write["execution_unknown"] and write["latest_us"] <= observations[0]["deadline_us"] and
                            ((c["field"] == "address" and c["execution"] == 3 and c["write_outcome"] == 2) or
                             (c["field"] != "address" and c["execution"] == 1 and c["write_outcome"] == 1)), "false retained acknowledgement")
            if c["observed_active_known"]:
                latest=observations[c["step"]]
                require(c["step"] > 0 and latest.get("readback_known") is True and c["observed_active"] == latest.get("endpoint"), "foreign or unproven observed interface")
            if expected["action"] == 1 and (item["ok"] or (old is not None and new_session)):
                require(new_session and c["step"] == 0, "begin did not start a new write attempt")
                require(c.get("field") == expected["field"] and c.get("requested") == expected["value"] and c.get("register") == expected["register"], "begun candidate differs")
                require(c["before"]["address"] == plan["address"], "begun target differs")
                require(item["owned"] and item["route_ready"], "begin lacks ownership/route")
            if item["ok"] and expected["action"] in (2, 3, 4, 5):
                require(item["owned"], "session action lost ownership")
                selected = c["before"] if expected["action"] in (2, 4) else c["requested_endpoint"]
                fmt = "8N2" if selected["stop_bits"] == 2 else {1:"8N1", 2:"8E1", 3:"8O1"}[selected["parity"]]
                require(host["active_known"] and not host["blocked"] and
                        host["active"] == dict(baud=selected["baud"], format=fmt), "selected host differs from requested candidate")
                if expected["action"] in (4, 5):
                    require(c["step"] > 0 and (old is None or c["step"] == old["step"] + 1), "confirmation did not start a new attempt")
                    candidate_check = (c["operation_id"], c["step"], dict(selected))
            if candidate_check is not None:
                operation_id, step, selected = candidate_check
                require(c["operation_id"] == operation_id and c["step"] >= step, "selected confirmation disappeared")
                observation = c["confirmation_evidence"][step - 1]
                if observation["deadline_us"]:
                    require(observation["endpoint"] == selected, "confirmation differs from selected candidate")
            if old and c["operation_id"] == old["operation_id"]:
                for key in ("field", "register", "previous", "requested", "before", "requested_endpoint"):
                    require(c.get(key) == old.get(key), "retained candidate changed: " + key)
                require(not old["effects"] or c["effects"], "write effects disappeared")
                require(c["confirmations"] >= old["confirmations"], "confirmation evidence disappeared")
                if old.get("write_outcome", 0) != 0:
                    require(c.get("write_evidence") == old.get("write_evidence") and c.get("write_outcome") == old.get("write_outcome"), "write evidence changed")
                for index, retained in enumerate(old["confirmation_evidence"]):
                    if retained["deadline_us"]:
                        require(c["confirmation_evidence"][index] == retained, "confirmation evidence or budget changed")
        if item["ok"] and expected["action"] == 6:
            require(not item["owned"] and not item["pending"] and host["active_known"] and not host["blocked"], "finish did not settle ownership")
            require(c is not None, "finish lost retained context")
            no_write=c["execution"] == 0 and not c["effects"]
            require(no_write or c["observed_active_known"], "finish lacks confirmed endpoint")
            settled=c["before"] if no_write else c["observed_active"]
            fmt="8N2" if settled["stop_bits"] == 2 else {1:"8N1",2:"8E1",3:"8O1"}[settled["parity"]]
            require(host["active"] == dict(baud=settled["baud"],format=fmt), "finish host differs from confirmed endpoint")
        if c is not None:
            self.communication = json.loads(json.dumps(c))
            self.communication_candidate = candidate_check

    def _check_debug(self, handle: Command, item: dict) -> None:
        if not item["ok"]:
            return
        desired = debug_arguments(handle.host_args)
        if item.get("mode") not in ("off", "raw", "decoded") or (desired is not None and desired != item["mode"]):
            raise BenchError("debug mode differs from requested mode")
        check_counts(item, ("observed", "emitted", "dropped", "missed", "skipped", "cursor", "overwritten", "capture_dropped", "retained", "capacity"), "debug")
        if (item["retained"] > item["capacity"] or item["capacity"] > 64 or
                min(0xFFFFFFFFFFFFFFFF,item["emitted"] + item["dropped"]) != item["observed"] or
                min(0xFFFFFFFFFFFFFFFF,item["observed"] + item["missed"] + item["skipped"]) != item["cursor"]):
            raise BenchError("debug counters are inconsistent")
        if self.debug_snapshot is not None and any(item[k] < self.debug_snapshot[k] for k in
                ("observed", "emitted", "dropped", "missed", "skipped", "cursor", "overwritten", "capture_dropped")):
            raise BenchError("debug counters regressed without a reset")
        owner, capture, memory = (item.get(k) for k in ("owner", "capture", "memory"))
        if not all(isinstance(v, dict) for v in (owner, capture, memory)):
            raise BenchError("debug cached diagnostics missing")
        if (owner.get("phase") not in ("IDLE", "WAIT_BUS", "SETUP", "DRAIN", "HOLD", "RECEIVE", "DONE", "FAULT") or
                any(type(owner.get(k)) is not bool for k in ("busy", "recovery_required")) or
                capture.get("mode") not in ("poll", "timer") or type(memory.get("valid")) is not bool):
            raise BenchError("debug cached diagnostics invalid")
        check_counts(owner, ("pending", "retained"), "debug owner")
        check_counts(capture, ("faults", "max_poll_gap_us"), "debug capture")
        check_counts(memory, ("stack_free_bytes", "internal_free", "psram_free"), "debug memory")
        self.debug_snapshot = dict(item)
        self.debug_mode = item["mode"]

    def _check_traffic(self, item: dict) -> None:
        """Validate observational copies without consuming or satisfying a command."""
        def require(value, message):
            if not value:
                raise BenchError("traffic: " + message)
        def integer(value, high=0xFFFFFFFFFFFFFFFF):
            return type(value) is int and 0 <= value <= high
        profile = item.get("profile")
        require(item.get("type") == "traffic" and profile in ("ess_rs", lc57.PROFILE, tl57.PROFILE, "unknown") and
                item.get("mode") in ("raw", "decoded") and "id" not in item and "operation_id" not in item,
                "invalid diagnostic envelope")
        require(all(integer(item.get(k)) for k in ("sequence", "transaction", "at_us", "start_us", "end_us", "expected_request_sequence")) and
                item["sequence"] > self.traffic_sequence, "invalid sequence or timestamps")
        require(integer(item.get("uncertainty_us"), 0xFFFFFFFF) and integer(item.get("length"), 256) and
                integer(item.get("code"), 65535) and type(item.get("complete")) is bool,
                "invalid record shape")
        kind = item.get("kind")
        require(kind in ("TX", "RX", "TX_END", "DIRECTION", "END"), "unknown event")
        require(item["start_us"] <= item["end_us"] <= item["at_us"], "invalid interval")
        frames = {}
        for key in ("raw_hex", "expected_request_hex"):
            value = item.get(key)
            require(isinstance(value, str) and re.fullmatch(r"(?:[0-9A-Fa-f]{2}){0,256}", value) is not None,
                    "invalid " + key)
            frames[key] = bytes.fromhex(value)
        raw, expected = frames["raw_hex"], frames["expected_request_hex"]
        require(len(raw) == item["length"], "raw length differs")
        metadata = kind not in ("TX", "RX")
        require(not metadata or (not raw and not item["complete"]), "metadata invents frame bytes")
        require(kind != "DIRECTION" or item["code"] <= 1, "invalid direction")
        status, decoded = item.get("decode_status"), item.get("decoded")
        require(type(item.get("decode_detail")) is int and -(2**31) <= item["decode_detail"] < 2**31 and
                integer(item.get("frame_error"), 255), "invalid decode evidence")
        # A documented exception example is named exactly when the copied
        # request (the TX itself, or the RX's correlated request) is its frame.
        copied = raw if kind == "TX" else expected
        example = next((name for name in _evidence.EXCEPTION_READS if len(copied) == 8 and 1 <= copied[0] <= 247 and
                        copied == _evidence.exception_read_request(copied[0], name)), None) if (
            profile == "ess_rs" and item["mode"] == "decoded" and kind in ("TX", "RX")) else None
        require(("exception_example" in item) == (example is not None) and item.get("exception_example") == example,
                "exception example label differs")
        if item["mode"] == "raw" or metadata or profile == "unknown":
            require(status is None and decoded is None and not expected and not item["expected_request_sequence"] and
                    item["decode_detail"] == item["frame_error"] == 0, "raw or metadata contains translation")
        else:
            require(status in ("OK", "INVALID_CONFIG", "ILLEGAL_VALUE", "UNSUPPORTED", "CRC_ERROR", "FRAME_ERROR", "EXCEPTION"),
                    "invalid decoder status")
            if status not in ("OK", "EXCEPTION"):
                require(decoded is None, "failed translation publishes values")
            else:
                require(item["complete"] and isinstance(decoded, dict) and len(raw) >= 5 and wire_crc(raw) == 0,
                        "translation lacks a complete CRC-valid frame")
                request = raw if kind == "TX" else expected
                require(len(request) >= 8 and wire_crc(request) == 0 and 1 <= request[0] <= 247 and request[1] in (3, 6, 16),
                        "translation lacks checked request")
                address, function = request[0], request[1]
                first = int.from_bytes(request[2:4], "big")
                count = 1 if function == 6 else int.from_bytes(request[4:6], "big")
                maximum = (18 if function == 3 else 7) if profile == lc57.PROFILE else 16
                if profile == tl57.PROFILE:
                    maximum = 48 if function == 3 else 2
                require(1 <= count <= maximum and first + count <= 65536, "invalid request window")
                if function in (3, 6):
                    require(len(request) == 8, "invalid request length")
                else:
                    require(len(request) == 9 + 2 * count and request[6] == 2 * count, "invalid FC10 shape")
                require(traffic_window_allowed(profile, function, first, count, request),
                        "copied request outside the profile's wire policy")
                exception = kind == "RX" and raw[1] == (function | 128)
                require(all(integer(decoded.get(k), 65535) for k in ("address", "function", "register_start", "register_count", "exception_code")) and
                        decoded.get("address") == address and decoded.get("function") == function and
                        decoded.get("register_start") == first and decoded.get("register_count") == count and
                        decoded.get("exception") is exception and decoded.get("exception_code") == (raw[2] if exception else 0),
                        "translated request fields differ")
                require(status == ("EXCEPTION" if exception else "OK") and item["decode_detail"] == (raw[2] if exception else 0) and
                        item["frame_error"] == (10 if exception and profile != tl57.PROFILE else 0),
                        "exception evidence differs")
                if kind == "RX":
                    require(item["transaction"] > 0 and 0 < item["expected_request_sequence"] < item["sequence"] and raw[0] == address, "unbound response")
                    if exception:
                        require(len(raw) == 5, "exception length differs")
                        values = []
                    elif function == 3:
                        require(raw[1] == 3 and len(raw) == 5 + 2 * count and raw[2] == 2 * count, "read response shape differs")
                        values = [int.from_bytes(raw[i:i+2], "big") for i in range(3, 3 + 2 * count, 2)]
                    else:
                        require(raw == request if function == 6 else raw[:-2] == request[:6] and len(raw) == 8,
                                "write echo differs")
                        values = [int.from_bytes(request[4:6], "big")] if function == 6 else []
                else:
                    require(not expected and not item["expected_request_sequence"] and not exception, "TX invents response provenance")
                    values = [] if function == 3 else [int.from_bytes(request[4:6], "big")] if function == 6 else [
                        int.from_bytes(request[i:i+2], "big") for i in range(7, 7 + 2 * count, 2)]
                require(decoded.get("words") == values and all(type(v) is int for v in decoded["words"]),
                        "translated values differ")
                require(decoded.get("function_name") == {3:"read_registers", 6:"write_register", 16:"write_registers"}[function],
                        "function name differs")
                names = decoded.get("register_names")
                name_pattern = r"[ -~]{1,128}" if profile == lc57.PROFILE else r"[A-Z][A-Z0-9_]*"
                require(isinstance(names, list) and len(names) == count and all(name is None or
                        (isinstance(name, str) and re.fullmatch(name_pattern, name)) for name in names),
                        "invalid register names")
        self.traffic_sequence = item["sequence"]
        self.emit("traffic", response=item)

    @staticmethod
    def _check_input_start(handle: Command, item: dict) -> None:
        """One input-start reply: the call's result and the current session (wired bench 08)."""
        request = input_start_arguments(handle.command, handle.host_args)
        def require(condition, message):
            if not condition:
                raise BenchError(handle.command + ": " + message)
        def integer(value, low=0, high=0xFFFFFFFFFFFFFFFF):
            return type(value) is int and low <= value <= high
        def name(value):
            return type(value) is str and re.fullmatch(r"[a-z0-9_]{1,40}", value) is not None
        asynchronous = request["action"] in ("arm", "trigger")
        require(item.get("result") == ("accepted" if asynchronous else "done") if item["ok"] else
                item.get("result") in ADMISSION_FAILURES, "invalid disposition")
        require(item.get("request") == request["action"], "request differs")
        require(name(item.get("reason")) and (item["reason"] == "none") == item["ok"], "reason does not name the refusal")
        require(integer(item.get("refused_address"), 0, 247) and integer(item.get("operation_id"), 0, 0xFFFFFFFF),
                "invalid refused address or operation ID")
        require(item.get("bus_traffic") is (item["ok"] and asynchronous), "bus traffic claim differs from the call")
        if not item["ok"]:
            require(item["refused_address"] == 0 or request["action"] in ("arm", "trigger"), "refusal names a drive")
            require(item["operation_id"] == 0, "a refusal carries an operation ID")
        session = item.get("session")
        require(isinstance(session, dict), "reply lacks the session")
        require(integer(session.get("operation_id"), 0, 0xFFFFFFFF), "invalid session ID")
        if item["ok"] and "operation_id" in request:
            require(session["operation_id"] == request["operation_id"] == item["operation_id"], "session ID differs")
        if item["ok"] and request["action"] == "arm":
            require(session["operation_id"] == item["operation_id"] and session.get("phase") in ("staging", "armed", "done"),
                    "accepted arm without its session")
        require(session.get("kind") in ("position", "home", "segment", "velocity", "pv") and
                session.get("terminal") in ("x0", "x1", "x2", "x3") and session.get("mode") in ("relative", "absolute") and
                type(session.get("group")) is bool and session.get("phase") in INPUT_START_PHASES and name(session.get("error")),
                "invalid session header")
        for key in ("poll_ms", "window_ms", "started_us", "armed_us", "finished_us"):
            require(integer(session.get(key)), "invalid " + key)
        live = session["phase"] != "none"
        if live:
            require(INPUT_START_POLL_MS[0] <= session["poll_ms"] <= INPUT_START_POLL_MS[1] and
                    INPUT_START_WINDOW_MS[0] <= session["window_ms"] <= INPUT_START_WINDOW_MS[1], "poll or window out of range")
        require((session["phase"] == "done") == (session["finished_us"] > 0), "finish time differs from the phase")
        source = session.get("source")
        require(isinstance(source, dict) and source.get("state") in INPUT_START_SOURCES and type(source.get("triggered")) is bool,
                "invalid source")
        require(source.get("evidence") == "controller_gpio_write", "source edges claim more than GPIO-write times")
        for key in ("width_ms", "on_us", "off_us"):
            require(integer(source.get(key)), "invalid source " + key)
        if source["triggered"]:
            require(source.get("output") in ("mosfet1", "mosfet2") and
                    INPUT_START_WIDTH_MS[0] <= source["width_ms"] <= INPUT_START_WIDTH_MS[1] and source["on_us"] > 0,
                    "triggered source without a MOSFET output, width or ON time")
            require(source["off_us"] == 0 or source["off_us"] >= source["on_us"], "OFF before ON")
            require(source["state"] != "active" or source["off_us"] == 0, "active source with an OFF edge")
            require(source["state"] in ("active", "port_failed") or source["off_us"] > 0, "released source without an OFF edge")
        else:
            require(source["state"] == "not_commanded" and source["on_us"] == 0, "untriggered source claims an edge")
        isolation = session.get("isolation")
        require(isinstance(isolation, dict) and type(isolation.get("decided")) is bool and type(isolation.get("admitted")) is bool
                and isolation.get("max_read_age_ms") == INPUT_START_MAX_READ_AGE_MS and isinstance(isolation.get("rows"), list) and
                len(isolation["rows"]) <= 4, "invalid isolation")
        require(not isolation["admitted"] or isolation["decided"], "admitted without a decision")
        require(isolation["admitted"] or not source["triggered"], "triggered without an admitted isolation decision")
        require(isolation.get("row") in ("",) + INPUT_START_ROWS and integer(isolation.get("address"), 0, 247) and
                type(isolation.get("reason")) is str, "invalid decision row")
        limit = INPUT_START_MAX_READ_AGE_MS * 1000
        for row in isolation["rows"]:
            require(isinstance(row, dict) and integer(row.get("address"), 1, 247) and type(row.get("member")) is bool and
                    type(row.get("admit")) is bool and row.get("row") in ("",) + INPUT_START_ROWS and type(row.get("reason")) is str,
                    "invalid isolation row")
            for key, size in (("io", 5), ("state", 7)):
                require(isinstance(row.get(key), list) and len(row[key]) == size and all(integer(w, 0, 0xFFFF) for w in row[key]),
                        "invalid row " + key)
            for key in ("io_started_us", "state_started_us", "state_reply_us", "io_age_us", "state_age_us"):
                require(integer(row.get(key)), "invalid row " + key)
            if row["admit"]:
                require(row["row"] == ("M" if row["member"] else "L7") and row.get("io_known") is True and
                        row.get("state_known") is True, "admitted row outside M/L7 or without reads")
                require(row["member"] or not 7 <= row["io"][1 + int(session["terminal"][1])] <= 13,
                        "non-member admitted with a start function on the terminal")
            if isolation["admitted"]:
                require(row["admit"] and row["io_age_us"] <= limit and row["state_age_us"] <= limit,
                        "admitted decision with a refused row or a read over the age backstop")
        capacity = session.get("capacity")
        require(isinstance(capacity, dict) and all(integer(capacity.get(k)) for k in
                ("debug_overwrites", "aux1_overwrites", "stop_service_delay_max_us")), "invalid capacity")
        members = session.get("members")
        require(isinstance(members, list) and len(members) <= 4 and (not live or members), "invalid members")
        for member in members:
            require(isinstance(member, dict) and integer(member.get("address"), 1, 247) and member.get("function") in (7, 8, 9, 10, 11, 12, 13)
                    and member.get("polarity") in (0, 1) and member.get("position_mode") in (0, 1) and type(member.get("staged")) is bool
                    and member.get("stage_execution") in EXECUTIONS and member.get("stop_result") in
                    ("none", "pending", "confirmed", "failed", "unknown"), "invalid member")
            require(isinstance(member.get("staged_words"), list) and len(member["staged_words"]) == 5 and
                    all(integer(w, 0, 0xFFFF) for w in member["staged_words"]), "invalid staged words")
            for key in ("configuration_generation", "stage_operation_id", "stop_id", "stop_service_delay_us", "assignment"):
                require(integer(member.get(key)), "invalid member " + key)
            for key in ("expected_displacement", "expected_endpoint", "baseline_position", "record_target"):
                require(type(member.get(key)) is int, "invalid member " + key)
            # Wired bench 13: a PT member names its record, the checked read it armed on and PIN0..PIN2's terminals.
            require(integer(member.get("record"), 0, 16) and integer(member.get("record_operation_id")) and
                    isinstance(member.get("record_words"), list) and len(member["record_words"]) == 5 and
                    all(integer(w, 0, 0xFFFF) for w in member["record_words"]) and
                    isinstance(member.get("selector_terminals"), list) and len(member["selector_terminals"]) == 3 and
                    all(integer(t, 0, 3) for t in member["selector_terminals"]), "invalid member record")
            # Wired bench 14: the stored speed a velocity or PV member runs at, its direction and layout.
            require(member.get("layout") in INPUT_START_LAYOUTS and integer(member.get("selector_count"), 0, 3) and
                    type(member.get("stored_rpm")) is int and -3000 <= member["stored_rpm"] <= 3000 and
                    member.get("expected_direction") in (-1, 0, 1), "invalid member speed fields")
            if session["kind"] in ("velocity", "pv") and live:
                pv = session["kind"] == "pv"
                require(member["function"] == 13 if pv else member["function"] in (8, 9, 10), "velocity member function")
                require(member["record_operation_id"] > 0 and member["expected_direction"] in (-1, 1) and member["stored_rpm"] and
                        member["staged_words"][0] == member["stored_rpm"] & 0xFFFF and not member["staged"],
                        "velocity member without its stored speed read or direction")
                require(member["expected_direction"] == (1 if member["function"] == 9 else -1 if member["function"] == 10 else
                                                          (1 if member["stored_rpm"] > 0 else -1)), "direction differs from the function")
                if pv:
                    require(1 <= member["record"] <= 8 and member["layout"] != "none" and
                            member["selector_count"] == (3 if member["layout"] == "pin3" else 2) and
                            member["record_words"][:3] == member["staged_words"][:3], "PV member without its record or layout")
            if session["kind"] == "segment" and live:
                require(member["function"] == 12 and 1 <= member["record"] <= 8 and member["record_operation_id"] > 0 and
                        member["record_words"] == member["staged_words"] and not member["staged"],
                        "PT member without its record, read or function 12")
                # Wired bench 21: pin3 (three selectors, records 1-8) or pt2-deadman (two, records 1-4).
                require(member["layout"] in PT_LAYOUTS and member["selector_count"] == (3 if member["layout"] == "pin3" else 2)
                        and member["record"] <= (8 if member["layout"] == "pin3" else 4), "PT member without its layout")
                target = (member["record_words"][3] << 16) | member["record_words"][4]
                require(member["record_target"] == (target - (1 << 32) if target & 0x80000000 else target),
                        "PT record target differs from its words")
            require(not member["staged"] or member["stage_execution"] == "acknowledged", "staged without an acknowledged write")
            result = member.get("result")
            require(isinstance(result, dict) and type(result.get("known")) is bool, "invalid member result")
            if not result["known"]:
                require(set(result) == {"known"}, "unknown result carries fields")
                continue
            require(result.get("effect") in INPUT_START_EFFECTS and result.get("state") in ("active", "succeeded", "failed") and
                    result.get("outcome") in INPUT_START_OUTCOMES and result.get("execution") in ("observed", "not_observed") and
                    result.get("completion") in INPUT_START_COMPLETIONS and result.get("further") in INPUT_START_FURTHER and
                    result.get("start") in INPUT_START_EVIDENCE, "invalid result vocabulary")
            missing = result.get("missing")
            require(isinstance(missing, list) and len(set(missing)) == len(missing) and all(m in INPUT_START_MISSING for m in missing),
                    "invalid missing witnesses")
            outcome = result["outcome"]
            require((result["state"] == "active") == (outcome == "none"), "result state differs from its outcome")
            require((result["state"] == "succeeded") == (outcome in ("attributed", "no_start", "stopped")),
                    "only attributed, no-start and stopped results succeed")
            if outcome in ("attributed", "no_start"):
                require(not missing and result.get("source_commanded") is True, "attribution with a missing witness or no edge")
            # Review A2-F8: start evidence is reported apart from the outcome.
            require((result["start"] == "observed") <= (not missing and result["execution"] == "observed"),
                    "observed start with a missing witness or no change")
            require((outcome == "attributed") <= (result["start"] == "observed") and
                    (result["start"] == "none_seen") == (outcome == "no_start"), "start evidence differs from its outcome")
            if outcome == "attributed":
                require(result["execution"] == "observed" and result.get("change_observed") is True and
                        result["change_start_us"] <= result["change_end_us"] and result["change_end_us"] > result["on_us"],
                        "attribution without a change bracket after the edge")
            if outcome == "no_start":
                require(result["execution"] == "not_observed", "no start with an observed execution")
            if outcome == "indeterminate":
                require(missing, "indeterminate result names no missing witness")
            if outcome == "stopped":
                require(result.get("stop_requested") is True and result.get("stopped_after_stop") is True and
                        integer(result.get("stop_id"), 1, 0xFFFFFFFF), "stopped without a stop record and a stopped sample")
            if result["effect"] == "velocity_run":
                require(result["completion"] != "finite_stopped" and result.get("expected_known") is False,
                        "velocity reported as a finite move")
            # Wired bench 13 F7: the match is judged at the completion (the first
            # stopped sample); position_change is the latest sample's.
            if "completed_change" in result:
                require(all(integer(result.get(k)) for k in ("completed_us", "arrived_us", "settled_us")) and
                        type(result["completed_change"]) is int and type(result.get("arrived")) is bool and
                        type(result.get("settled")) is bool, "invalid completion evidence")
            if result.get("position_matches"):
                require(result.get("expected_known") is True and result["completion"] != "not_observed" and
                        result.get("completed_change", result.get("position_change")) == result.get("expected_change"),
                        "position match not shown")
            spacing = result.get("spacing_us")
            require(isinstance(spacing, dict) and all(integer(spacing.get(k)) for k in ("min", "median", "max", "count")) and
                    (not spacing["count"] or spacing["min"] <= spacing["median"] <= spacing["max"]), "invalid spacing")
            for key in ("on_us", "off_us", "change_start_us", "change_end_us", "samples", "lost_samples", "late_samples", "stop_id",
                        "last_request_us", "last_reply_us", "stop_input_us"):
                require(integer(result.get(key)), "invalid result " + key)
            require(result["last_request_us"] <= result["last_reply_us"] or not result["last_reply_us"],
                    "latest sample reply before its request")
            for key in ("source_commanded", "source_active", "input_observed", "stop_input_observed", "change_observed",
                        "running_observed",
                        "stop_requested", "stopped_after_stop", "position_known", "expected_known", "position_matches"):
                require(type(result.get(key)) is bool, "invalid result " + key)
            require(type(result.get("position_change")) is int and type(result.get("expected_change")) is int and
                    type(result.get("code")) is str and type(result.get("detail")) is int, "invalid result values")
            require(not result["late_samples"] or "spacing" in missing or outcome not in ("attributed", "no_start"),
                    "late samples without a spacing witness")

    @staticmethod
    def _check_tuning_candidates(handle, item: dict) -> None:
        """Wired bench 15: one local candidates call; a check sends no frame."""
        request = tuning_candidates_arguments(handle.host_args or ())
        def require(condition, message):
            if not condition:
                raise BenchError("tuning-candidates: " + message)
        def integer(value, high=0xFFFFFFFF):
            return type(value) is int and 0 <= value <= high
        require(item.get("result") == "done" if item["ok"] else item.get("result") in ADMISSION_FAILURES, "invalid disposition")
        require(item.get("request") == request["request"] and item.get("bus_traffic") is False, "request or traffic claim differs")
        require(integer(item.get("address"), 247) and type(item.get("threshold_active")) is bool and
                integer(item.get("threshold_value"), 65535) and
                item.get("threshold_ordinary_max") == DEVIATION_THRESHOLD_ORDINARY_MAX, "invalid threshold state")
        require(item["threshold_active"] == (item["threshold_value"] > DEVIATION_THRESHOLD_ORDINARY_MAX), "threshold flag differs")
        if item["ok"] and request["request"] == "threshold":
            require(item["threshold_active"] and item["threshold_value"] == request["value"], "call differs from the request")
        if item["ok"] and request["request"] == "reset":
            require(not item["threshold_active"], "reset left the call active")
        if request["request"] != "check":
            require("admitted" not in item, "check fields on another request")
            return
        require(item.get("group") == request["group"] and item.get("field") == request["field"] and
                item.get("value") == request["value"], "checked field differs from the request")
        require(integer(item.get("checked_address"), 247) and item["checked_address"] >= 1 and
                (request["address"] is None or item["checked_address"] == request["address"]), "checked drive differs")
        require(type(item.get("admitted")) is bool and item.get("rule") in CANDIDATE_RULES and
                type(item.get("reason")) is str and type(item.get("pin_known")) is bool and
                integer(item.get("pin_operation_id")) and integer(item.get("pin_word"), 65535) and
                type(item.get("core_status")) is str and type(item.get("core_detail")) is int and
                type(item.get("effect")) is str, "invalid check fields")
        require(not item["admitted"] or (item["rule"] != "none" and item["core_status"] == "OK"), "admission without a rule")
        require(item["pin_known"] == bool(item["pin_operation_id"]), "pin flag differs")
        if item["admitted"] and item["rule"] == "exact_restore":
            require(item["pin_known"] and item["pin_word"] == request["value"], "exact restore without its pinned word")

    @staticmethod
    def _check_position_limits(handle, item: dict) -> None:
        """Wired bench 16: the active position limits after one local call."""
        request = position_limits_arguments(handle.host_args or ())
        def require(condition, message):
            if not condition:
                raise BenchError("position-limits: " + message)
        def integer(value, low=0, high=0xFFFFFFFF):
            return type(value) is int and low <= value <= high
        require(item.get("result") == "done" if item["ok"] else item.get("result") in ADMISSION_FAILURES, "invalid disposition")
        require(item.get("request") == request["request"] and item.get("bus_traffic") is False, "request or traffic claim differs")
        require(type(item.get("reason")) is str and (item["reason"] == "none") == item["ok"], "reason does not name the refusal")
        require(item.get("source") in POSITION_LIMITS_SOURCES and integer(item.get("address"), 0, 247), "invalid source")
        require(item.get("defaults") == POSITION_LIMITS_DEFAULTS, "core defaults differ")
        limits = {k: item.get(k) for k in POSITION_LIMITS_DEFAULTS}
        require(all(integer(v) for v in limits.values()), "invalid limits")
        case = item.get("case")
        require(type(case) is str and (case == "") == (item["source"] == "default") and
                (case == "" or re.fullmatch(POSITION_LIMITS_CASE, case)), "case does not match the source")
        require(item["source"] == "installed" or limits == POSITION_LIMITS_DEFAULTS, "defaults reported with other values")
        subdivision = item.get("subdivision")
        require(integer(subdivision, 0, 51200) and integer(item.get("maximum_position_rpm"), 0, 3000) and
                integer(item.get("default_maximum_position_rpm"), 0, 3000), "invalid ceilings")
        require(item["maximum_position_rpm"] == (position_speed_limit(subdivision, limits) if subdivision else 0) and
                item["default_maximum_position_rpm"] ==
                (position_speed_limit(subdivision, POSITION_LIMITS_DEFAULTS) if subdivision else 0),
                "ceilings differ from the limits and subdivision")
        require(integer(item.get("install_binding")) and integer(item.get("install_configuration")) and
                (item["install_binding"] == 0) == (item["source"] == "default"), "invalid install generations")
        if item["ok"] and request["request"] == "set":
            require(item["source"] == "installed" and limits == request["limits"] and case == request["case"],
                    "installed limits differ from the request")
        if item["ok"] and request["request"] == "default":
            require(item["source"] == "default", "default left an install")

    @staticmethod
    def _check_velocity_limits(handle, item: dict) -> None:
        """Wired bench 14: the active velocity limits after one local call."""
        request = velocity_limits_arguments(handle.host_args or ())
        def require(condition, message):
            if not condition:
                raise BenchError("velocity-limits: " + message)
        def integer(value, low=0, high=0xFFFFFFFF):
            return type(value) is int and low <= value <= high
        require(item.get("result") == "done" if item["ok"] else item.get("result") in ADMISSION_FAILURES, "invalid disposition")
        require(item.get("request") == request["request"] and item.get("bus_traffic") is False, "request or traffic claim differs")
        require(type(item.get("reason")) is str and (item["reason"] == "none") == item["ok"], "reason does not name the refusal")
        require(item.get("source") in VELOCITY_LIMIT_SOURCES and integer(item.get("address"), 0, 247), "invalid source")
        for key in ("max_rpm", "max_duration_ms", "subdivision", "max_rate", "poll_ms", "stop_budget_ms",
                    "consumed_operation_id", "promoted_count"):
            require(integer(item.get(key)), "invalid " + key)
        require(item.get("legacy") == {"max_rpm": VELOCITY_LEGACY_MAX_RPM, "max_duration_ms": VELOCITY_LEGACY_MAX_DURATION_MS},
                "legacy envelope differs")
        require(item["max_rpm"] >= VELOCITY_LEGACY_MAX_RPM and item["max_duration_ms"] >= VELOCITY_LEGACY_MAX_DURATION_MS,
                "active envelope below the legacy one")
        require(type(item.get("cell_armed")) is bool and type(item.get("raised")) is bool, "invalid flags")
        require(item["source"] == ("cell" if item["cell_armed"] else "raised" if item["raised"] else "legacy"), "source differs from the flags")
        require(("cell" in item) == item["cell_armed"], "cell shown without being armed")
        if item["cell_armed"]:
            c = item["cell"]
            require(isinstance(c, dict) and type(c.get("rpm")) is int and c.get("stop") in ("normal", "fast") and
                    all(integer(c.get(k)) for k in ("acceleration", "deceleration", "subdivision", "duration_ms", "rate")) and
                    c["rate"] == velocity_cell_rate(c), "invalid cell")
        if item["ok"] and request["request"] == "qualify":
            require(item["cell_armed"] and {k: item["cell"][k] for k in request["cell"]} == request["cell"], "armed cell differs from the request")
        if item["ok"] and request["request"] == "reset":
            require(item["source"] == "legacy", "reset left raised limits")

    @staticmethod
    def _check_parameter_write(handle, item: dict) -> None:
        """One restore or D9 session reply: admission result and the current session."""
        request = parameter_write_arguments(handle.command, handle.host_args)
        def require(condition, message):
            if not condition:
                raise BenchError(handle.command + ": " + message)
        if "kind" not in item:
            require(not item["ok"] and item.get("result") in ADMISSION_FAILURES, "reply omitted the session without a refusal")
            return
        require(item.get("result") == "accepted" if item["ok"] else item.get("result") in ADMISSION_FAILURES,
                "invalid command disposition")
        require(item.get("request") == request["action"], "request differs")
        Console._check_parameter_session(item, require)
        kind = item["kind"]
        if request["action"] == "write" and item["ok"]:
            expected_kind = request.get("kind") or PARAMETER_WRITE_KINDS[handle.command]
            require(kind == expected_kind and item["pending"], "admitted write is not this session")
            if kind == "velocity_jog_set":
                require(item["words"] == request["words"], "JOG words differ from the request")
            else:
                require(item["snapshot_id"] == request["snapshot_id"], "snapshot differs from the request")
            if kind == "pair_experiment":
                require(item["first"] == request["first"] and
                        ("words" not in request or item["words"] == request["words"]), "experiment words differ from the request")

    @staticmethod
    def _check_parameter_session(item: dict, require) -> None:
        """Shared parameter evidence in ordinary and commissioning sessions."""
        def integer(value, low=0, high=0xFFFFFFFFFFFFFFFF):
            return type(value) is int and low <= value <= high
        kind = item.get("kind")
        require(kind in ("none", *PARAMETER_WRITE_KINDS.values(), *EXPERIMENT_KINDS), "unknown session kind")
        for key in ("operation_id", "snapshot_id", "target_generation", "configuration_generation", "serial_generation",
                    "started_us", "deadline_us", "finished_us"):
            require(integer(item.get(key)), "invalid " + key)
        require(integer(item.get("address"), 0, 247) and integer(item.get("first"), 0, 0xFFFF) and
                integer(item.get("count"), 0, 6), "invalid address or window")
        for key in ("pending", "session_ok", "readback_known", "cancelled", "unsettled"):
            require(type(item.get(key)) is bool, "invalid " + key)
        require(item.get("execution") in EXECUTIONS and item.get("error") in PARAMETER_WRITE_ERRORS,
                "invalid execution or error")
        words, readback = item.get("words"), item.get("readback")
        require(isinstance(words, list) and len(words) == item["count"] and all(integer(w, 0, 0xFFFF) for w in words),
                "words differ from the window")
        require(isinstance(readback, list) and len(readback) == (item["count"] if item["readback_known"] else 0) and
                all(integer(w, 0, 0xFFFF) for w in readback), "readback differs from the window")
        for name in ("write_evidence", "read_evidence"):
            e = item.get(name)
            require(isinstance(e, dict) and integer(e.get("event"), 0, 3) and integer(e.get("tx_accepted"), 0, 256) and
                    all(type(e.get(k)) is bool for k in ("tx_complete", "qualified", "response_confirmed", "execution_unknown")) and
                    all(integer(e.get(k)) for k in ("earliest_us", "latest_us", "delivered_us")) and
                    isinstance(e.get("status"), str) and type(e.get("detail")) is int and
                    isinstance(e.get("rx_hex"), str) and re.fullmatch(r"(?:[0-9A-F]{2})*", e["rx_hex"]),
                    "invalid " + name)
        if kind == "none":
            require(item["operation_id"] == 0 and not item["pending"] and not item["unsettled"] and item["count"] == 0,
                    "an empty session carries state")
            return
        require(item["operation_id"] > 0 and 1 <= item["address"] <= 247 and item["count"] >= 1, "session lacks identity")
        if kind == "pair_experiment":
            require(item["first"] in EXPERIMENT_WINDOWS and item["count"] == 2, "experiment window differs")
        else:
            require((item["first"], item["count"]) == PARAMETER_WRITE_WINDOWS[kind] and item["snapshot_id"] > 0,
                    "restore window or source differs")
        if item["pending"]:
            require(not item["session_ok"] and not item["unsettled"] and item["error"] == "none", "pending session has a result")
            return
        require(item["finished_us"] >= item["started_us"], "terminal session lacks its finish time")
        if item["session_ok"]:
            require(item["error"] == "none" and item["execution"] == "acknowledged" and item["readback_known"] and
                    readback == words and not item["unsettled"], "session success without its checked readback")
        else:
            require(item["error"] != "none", "failed session without an error")
        require(item["unsettled"] == (item["execution"] == "unknown" and not item["readback_known"]),
                "unsettled differs from the write evidence")
        if item["error"] == "readback_mismatch":
            require(item["readback_known"] and readback != words, "mismatch without differing words")

    def _check_motion_profile(self, handle: Command, item: dict) -> None:
        """Check the position-parameter snapshot and its explicit checked restoration."""
        action = motion_profile_arguments(handle.host_args)
        self.motion_profile = self.checked_motion_profile(action, item, self.motion_profile)
        pair = self.target_pair_pin
        terminal = self.target_pair_terminal
        if (pair and item.get("session_ok") and item["address"] == terminal["address"]
                and item["serial_generation"] == terminal["serial_generation"]
                and item["delivered_us"] > terminal["finished_us"]):
            pair["last"] = tuple(item["current"][4:])
            if item["current"][4:] != terminal["candidate"]:
                pair["state"] = "unresolved"

    @staticmethod
    def checked_motion_profile(action: str, item: dict, old: dict | None = None) -> dict | None:
        """Validate one snapshot reply, including retained write evidence when present."""
        def require(condition, message):
            if not condition:
                raise BenchError("motion-profile: " + message)
        def integer(value, low=0, high=0xFFFFFFFFFFFFFFFF):
            return type(value) is int and low <= value <= high
        if "phase" not in item:
            require(not item["ok"] and item.get("result") in ("unavailable", "invalid_arguments", "output_capacity"),
                    "reply omitted profile evidence without an explicit refusal")
            return old
        require(item.get("result") == "accepted" if item["ok"] else
                item.get("result") in ("busy", "recovery_required", "unavailable", "failed", "invalid", "target_range"),
                "invalid command disposition")
        require(item.get("request") == action, "request differs")
        for key in ("pending", "saved", "restored", "session_ok",
                    "tx_complete", "closure_qualified", "execution_unknown", "write_tx_complete",
                    "write_closure_qualified", "write_execution_unknown", "restore_unsettled"):
            require(type(item.get(key)) is bool, "invalid " + key)
        require(integer(item.get("phase"), 0, 3) and integer(item.get("address"), 0, 247), "invalid phase/target")
        # Older images have no selected relation telemetry. Keep their saved records readable.
        fields = ("binding_generation", "start_speed_relation_required", "start_speed_relation_valid", "relation_qualified_us")
        if any(key in item for key in fields):
            require(integer(item.get("binding_generation"), 0, 0xFFFFFFFF) and
                    bool(item["binding_generation"]) == bool(item["address"]) and
                    type(item.get("start_speed_relation_required")) is bool and
                    type(item.get("start_speed_relation_valid")) is bool and integer(item.get("relation_qualified_us")),
                    "invalid selected relation binding")
            if item["start_speed_relation_valid"]:
                require(item["start_speed_relation_required"] and item["session_ok"] and item["saved"] and
                        item["closure_qualified"] and not item["pending"], "relation without current checked profile")
            else:
                require(not item["relation_qualified_us"], "unusable relation claims qualification")
        for key in ("configuration_generation", "serial_generation", "write_configuration_generation",
                    "write_serial_generation", "write_binding_generation"):
            require(integer(item.get(key), 0, 0xFFFFFFFF), "invalid " + key)
        for key in ("deadline_us", "delivered_us", "tx_accepted", "closure_earliest_us", "closure_latest_us",
                    "write_tx_accepted", "write_closure_earliest_us", "write_closure_latest_us", "write_delivered_us", "write_deadline_us"):
            require(integer(item.get(key)), "invalid " + key)
        require(item.get("error") in ("none", "admission", "transaction", "readback_admission", "decode", "word_order", "target_range", "readback_mismatch", "stationary_required"),
                "invalid session error")
        for key in ("original", "current"):
            require(isinstance(item.get(key), list) and len(item[key]) == 6 and
                    all(integer(word, 0, 65535) for word in item[key]), "invalid " + key + " words")
        frames = {}
        for key, capacity in (("tx_hex", 19), ("rx_hex", 64), ("write_tx_hex", 19), ("write_reply_hex", 8)):
            value = item.get(key)
            require(isinstance(value, str) and re.fullmatch(r"(?:[0-9a-fA-F]{2})*", value) is not None and
                    len(value) <= capacity * 2, "invalid " + key)
            frames[key] = bytes.fromhex(value)
        phase = item["phase"]
        require(not item["pending"] or (phase in (1, 2, 3) and not item["session_ok"] and not item["restored"]),
                "invalid pending session")
        require(not item["session_ok"] or (not item["pending"] and item["saved"] and phase in (1, 3) and item["error"] == "none"),
                "invalid successful session")
        require(item["restored"] == (item["session_ok"] and phase == 3), "restoration flag differs")
        if item["ok"] and action in ("read", "restore"):
            require(item["pending"] and (phase in (1, 3) if action == "read" else phase == 2),
                    "accepted request did not start its explicit phase")
        forgotten = item["ok"] and action == "forget"
        if forgotten:
            require(phase == 0 and item["address"] == 0 and item["error"] == "none" and
                    item["original"] == item["current"] == [0] * 6 and not any(frames.values()) and
                    all(item[key] == 0 for key in ("configuration_generation", "serial_generation", "deadline_us",
                        "delivered_us", "tx_accepted", "closure_earliest_us", "closure_latest_us", "write_tx_accepted",
                        "write_closure_earliest_us", "write_closure_latest_us", "write_delivered_us", "write_deadline_us",
                        "write_configuration_generation", "write_serial_generation", "write_binding_generation")) and
                    not any(item[key] for key in ("pending", "saved", "restored", "session_ok", "tx_complete",
                        "closure_qualified", "execution_unknown", "write_tx_complete", "write_closure_qualified", "write_execution_unknown", "restore_unsettled")),
                    "forgotten snapshot retained state or wire evidence")
        address = item["address"]
        read_prefix = bytes((address, 3, 0, 0x20, 0, 6))
        write_prefix = bytes((address, 16, 0, 0x21, 0, 5, 10)) + b"".join(word.to_bytes(2, "big") for word in item["original"][1:])
        if phase:
            require(address >= 1 and item["configuration_generation"] and item["serial_generation"] and item["deadline_us"],
                    "session lacks endpoint/budget")
            tx = frames["tx_hex"]
            require(tx[:-2] == (write_prefix if phase == 2 else read_prefix) and wire_crc(tx) == 0, "request frame differs")
            require(phase == 1 or item["saved"], "restore lost its original snapshot")
        else:
            require(not item["pending"] and not item["saved"] and not item["session_ok"] and
                    not any(frames.values()), "empty profile publishes wire evidence")
        for prefix, tx_key in (("", "tx_hex"), ("write_", "write_tx_hex")):
            accepted, complete = item[prefix + "tx_accepted"], item[prefix + "tx_complete"]
            require(accepted <= len(frames[tx_key]) and (not complete or accepted == len(frames[tx_key]) > 0), "invalid accepted TX")
            first, last, delivered = (item[prefix + key] for key in ("closure_earliest_us", "closure_latest_us", "delivered_us"))
            if item[prefix + "closure_qualified"]:
                require(complete and 0 < first <= last <= delivered, "invalid closure interval")
            else:
                require(first == last == 0, "unqualified interval has bounds")
        write_context = ("write_deadline_us", "write_configuration_generation", "write_serial_generation", "write_binding_generation")
        require(all(item[key] > 0 for key in write_context) if phase == 2 or frames["write_tx_hex"] else
                all(item[key] == 0 for key in write_context), "invalid retained write context")
        if frames["write_tx_hex"]:
            write = frames["write_tx_hex"]; response = frames["write_reply_hex"]
            require(write[:-2] == write_prefix and wire_crc(write) == 0, "retained restoration request differs")
            if not item["write_execution_unknown"] and item["write_tx_accepted"]:
                echo = response[:-2] == bytes((address, 16, 0, 0x21, 0, 5)) and len(response) == 8
                exception = len(response) == 5 and response[:2] == bytes((address, 0x90))
                require((echo or exception) and wire_crc(response) == 0 and item["write_tx_complete"] and
                        item["write_closure_qualified"] and item["write_closure_latest_us"] <= item["write_deadline_us"],
                        "known restoration outcome lacks checked on-time reply")
            if phase == 3 and item["closure_qualified"]:
                require(item["write_delivered_us"] <= item["closure_earliest_us"], "readback precedes restoration")
        if phase == 3:
            require(frames["write_tx_hex"] and item["write_tx_accepted"], "readback lacks retained restoration attempt")
        elif phase == 2 and frames["write_tx_hex"]:
            require(not item["pending"] and not item["session_ok"] and item["error"] == "transaction" and
                    frames["write_tx_hex"] == frames["tx_hex"] and
                    frames["write_reply_hex"] == frames["rx_hex"][:8], "failed restoration lost its write evidence")
            for key in ("tx_accepted", "tx_complete", "closure_qualified", "closure_earliest_us", "closure_latest_us",
                        "delivered_us", "execution_unknown"):
                require(item["write_" + key] == item[key], "failed restoration evidence differs")
        elif not frames["write_tx_hex"]:
            require(not frames["write_tx_hex"] and not frames["write_reply_hex"] and
                    not item["write_tx_accepted"] and not item["write_tx_complete"] and not item["write_closure_qualified"] and
                    not item["write_delivered_us"] and not item["write_execution_unknown"], "unexpected retained restoration proof")
        require(not item["restore_unsettled"] or (item["saved"] and
                (item["write_tx_accepted"] > 0 or (phase == 2 and item["pending"]))),
                "unsettled restoration lacks transmitted write")
        require(not item["write_execution_unknown"] or item["execution_unknown"],
                "historical unknown write was relabelled known")
        if phase == 2 and not item["pending"] and item["write_tx_accepted"]:
            require(item["restore_unsettled"], "failed transmitted restoration lost its interlock")
        if item["session_ok"] or item["error"] == "stationary_required":
            rx = frames["rx_hex"]
            require(item["tx_complete"] and item["closure_qualified"] and
                    (not item["execution_unknown"] or item["write_execution_unknown"]) and
                    item["closure_latest_us"] <= item["deadline_us"] and len(rx) == 17 and
                    rx[:3] == bytes((address, 3, 12)) and wire_crc(rx) == 0 and
                    item["current"] == [int.from_bytes(rx[i:i+2], "big") for i in range(3, 15, 2)],
                    "successful snapshot lacks checked FC03 payload")
            require(not item["restored"] or item["current"][1:] == item["original"][1:], "restoration differs from original")
            if item["error"] == "stationary_required":
                require(phase == 3 and not item["session_ok"] and not item["restored"] and item["restore_unsettled"] and
                        item["current"][1:] == item["original"][1:], "stationary refusal lacks matching readback/interlock")
        if old and old["saved"] and not forgotten:
            require(item["saved"] and item["original"] == old["original"] and item["address"] == old["address"] and
                    ((item["serial_generation"] == old["serial_generation"] and
                      item.get("binding_generation") == old.get("binding_generation")) or
                     (old["restore_unsettled"] and item["ok"] and action == "read" and phase == 3)),
                    "retained original/binding changed")
        if old and old["restore_unsettled"]:
            require(not forgotten and not (item["ok"] and action == "restore"), "unsettled restoration was forgotten or replayed")
            require(not (item["ok"] and action == "read") or phase == 3,
                    "unsettled restoration bypassed read-only reconciliation")
            require(item["restore_unsettled"] or (item["session_ok"] and phase == 3 and
                    item["current"][1:] == item["original"][1:] and item["closure_earliest_us"] >= old["write_delivered_us"]),
                    "restoration interlock cleared without fresh matching readback")
        if old and (old["write_tx_hex"] or (old["phase"] == 2 and old["pending"])) and not forgotten and not (item["ok"] and action == "restore"):
            require(all(item[key] == old[key] for key in write_context), "immutable restoration context changed")
        if old and old["write_tx_hex"] and not (old["phase"] == 2 and old["pending"]) and not forgotten and not (item["ok"] and action == "restore"):
            keys = (*write_context, "write_tx_hex", "write_reply_hex", "write_tx_accepted", "write_tx_complete",
                    "write_closure_qualified", "write_closure_earliest_us", "write_closure_latest_us",
                    "write_delivered_us", "write_execution_unknown")
            require(all(item[key] == old[key] for key in keys), "immutable restoration evidence changed")
        return json.loads(json.dumps(item))

    @staticmethod
    def _profile_frames(item, pending, require, integer, *, first, prior_count, count):
        """Check each bounded prior, FC10 acknowledgement and readback against its own window."""
        evidence = {}
        for name, size, function, reply_size in (("prior_evidence", 8, 3, 5 + 2 * prior_count),
                                                ("write_evidence", 9 + 2 * count, 16, 8),
                                                ("readback_evidence", 8, 3, 5 + 2 * count)):
            entry = item.get(name)
            require(isinstance(entry, dict), "missing " + name)
            for key, maximum in (("step", 255), ("event", 3), ("received_length", 0xFFFFFFFF), ("tx_accepted", size),
                                 ("frame_error", 255), ("earliest_us", 0xFFFFFFFFFFFFFFFF),
                                 ("latest_us", 0xFFFFFFFFFFFFFFFF), ("delivered_us", 0xFFFFFFFFFFFFFFFF)):
                require(integer(entry.get(key), 0, maximum), name + " invalid " + key)
            for key in ("tx_complete", "response_confirmed", "qualified", "execution_unknown"):
                require(type(entry.get(key)) is bool, name + " invalid " + key)
            require(entry.get("status") in ("OK", "INVALID_CONFIG", "ILLEGAL_VALUE", "UNSUPPORTED", "CRC_ERROR", "FRAME_ERROR", "EXCEPTION") and
                    all(integer(entry.get(key), -0x80000000, 0x7FFFFFFF) for key in ("detail", "transport_detail")), name + " invalid status")
            raw = entry.get("raw_hex")
            require(type(raw) is str and re.fullmatch(r"(?:[0-9a-fA-F]{2}){0,19}", raw) is not None, name + " invalid raw frame")
            raw = bytes.fromhex(raw)
            require(len(raw) == min(entry["received_length"], 19), name + " lost raw evidence")
            require(not entry["tx_complete"] or entry["tx_accepted"] == size, name + " incomplete TX")
            if entry["qualified"]:
                require(entry["event"] == 0 and item["started_us"] <= entry["earliest_us"] <= entry["latest_us"] <= entry["delivered_us"],
                        name + " invalid closure interval")
            else:
                require(entry["earliest_us"] == entry["latest_us"] == 0, name + " unqualified closure bounds")
            if entry["delivered_us"]:
                require(entry["delivered_us"] >= item["started_us"] and
                        (pending or entry["delivered_us"] <= item["finished_us"]), name + " invalid delivery")
                if entry["event"] == 0:
                    require(entry["tx_complete"], name + " FRAME lacks physical TX")
                    require((entry["status"], entry["detail"], entry["frame_error"]) ==
                            _reply_status(raw, entry["received_length"], item["address"], function, reply_size,
                                          (first, count) if function == 16 else None), name + " codec result differs")
                else:
                    require(not entry["qualified"] and not entry["response_confirmed"], name + " local event claims response")
            evidence[name] = (entry, raw)
        return evidence

    @staticmethod
    def _profile_frame_ok(item, entry):
        return (entry["delivered_us"] and entry["event"] == 0 and entry["status"] == "OK" and
                entry["qualified"] and entry["response_confirmed"] and entry["tx_complete"] and
                not entry["execution_unknown"] and entry["latest_us"] <= item["deadline_us"])

    def _check_target_pair(self, item: dict, original: Command | None, *, pending: bool = False) -> None:
        """Bind the two FC03s and FC10 echo to a single update or explicit inverse."""
        def require(condition, message):
            if not condition:
                raise BenchError("target pair: " + message)
        def integer(value, low=0, high=0xFFFFFFFFFFFFFFFF):
            return type(value) is int and low <= value <= high
        def words(value):
            return [(value >> 16) & 65535, value & 65535]
        kind, state = item.get("pair_kind"), item.get("pair_state")
        require(kind in ("update", "restore", "settle") and state in ("none", "restore_due", "unresolved", "restored"),
                "invalid operation or settlement")
        require(item.get("pending") is pending and item.get("result") == ("pending" if pending else "done") and
                item.get("recovery") is False and not any(item.get(k) for k in ("profile_stage", "group", "capture_read",
                    "home", "driver", "velocity", "position_interrupt", "move_kind", "action_kind", "read_kind")),
                "mixed operation kinds or lifecycle")
        require(integer(item.get("address"), 1, 247) and integer(item.get("target"), 1, 247) and
                item["target"] == item["address"] and integer(item.get("word_order"), 0, 0) and
                item.get("triggers_inhibited") is True, "invalid target or trigger confirmation")
        for key in ("target_generation", "configuration_generation", "serial_generation"):
            require(self._operation_id(item.get(key)), "invalid " + key)
        require(isinstance(item.get("host_serial"), dict) and item["host_serial"].get("generation") == item["serial_generation"],
                "serial binding differs")
        for key in ("original", "candidate", "before", "readback", "last"):
            require(isinstance(item.get(key), list) and len(item[key]) == 2 and
                    all(integer(word, 0, 65535) for word in item[key]), "invalid " + key)
        for key in ("unchanged", "cancelled", "prior_known", "readback_known", "last_known"):
            require(type(item.get(key)) is bool, "invalid " + key)
        for key in ("started_us", "deadline_us", "finished_us"):
            require(integer(item.get(key)), "invalid " + key)
        require(item["started_us"] < item["deadline_us"] and
                (item["finished_us"] == 0 if pending else item["finished_us"] >= item["started_us"]), "invalid budget")
        error = item.get("error")
        require(error in ("none", "cancelled", "deadline", "prior_read", "prior_mismatch", "admission", "write",
                          "readback_mismatch", "readback_failed", "binding_changed", "prerequisites_expired",
                          "original_not_confirmed") and item["ok"] == (pending or error == "none") and
                (pending or not item["cancelled"] or error in ("cancelled", "deadline", "binding_changed", "prerequisites_expired")),
                "invalid outcome")
        require(integer(item.get("source_id"), 0, 0xFFFFFFFF) and
                all(integer(item.get(key), -0x0FFFFFFF, 0x0FFFFFFF) for key in ("expected", "requested")), "invalid request")
        if original is not None:
            supplied = target_pair_arguments(original.host_args)
            require(all(item[key] == value for key, value in supplied.items()), "request differs from admission")
        # The owner retains one pair result. An inspection without a local
        # command handle must not roll back or rewrite its settlement either.
        terminal = {k: v for k, v in item.items() if k not in ("type", "id", "command")}
        previous = self.target_pair_terminal
        if previous is not None:
            require(item["operation_id"] >= previous["operation_id"], "stale result")
            if item["operation_id"] == previous["operation_id"]:
                require(terminal == previous, "retained result changed")
                return
        evidence = self._profile_frames(item, pending, require, integer, first=0x24, prior_count=2, count=2)
        prior, _ = evidence["prior_evidence"]
        write, _ = evidence["write_evidence"]
        readback, _ = evidence["readback_evidence"]
        for step, entry in enumerate((prior, write, readback)):
            if entry["delivered_us"]:
                require(entry["step"] == step, "frame belongs to another step")
            else:
                require(not any(entry[k] for k in ("tx_accepted", "received_length", "qualified", "response_confirmed",
                                                    "execution_unknown")), "frame without delivery")
        for name, known, pair in (("prior_evidence", "prior_known", "before"), ("readback_evidence", "readback_known", "readback")):
            entry, raw = evidence[name]
            require(item[known] == bool(self._profile_frame_ok(item, entry)), "unverified or lost " + pair)
            observed = [int.from_bytes(raw[i:i+2], "big") for i in (3, 5)] if item[known] else [0, 0]
            require(item[pair] == observed, pair + " differs from FC03")
        if item["prior_known"]:
            require(item["last_known"] and item["last"] == (item["readback"] if item["readback_known"] else item["before"]),
                    "last observation changed")

        update = kind == "update"
        source, saved, candidate = item["source_id"], item["original"], item["candidate"]
        pin = (source, item["address"], item["serial_generation"], item["host_serial"]["baud"],
               item["host_serial"]["format"], tuple(saved), tuple(candidate))
        binding = (item["target_generation"], item["configuration_generation"])
        old = self.target_pair_pin
        if update:
            require(candidate == words(item["requested"]), "candidate differs from request")
            require(item["last_known"] == item["prior_known"], "update lacks a checked observation")
            require(old is None, "update replaced outstanding source")
            if source:
                require(source == item["operation_id"] and item["prior_known"] and saved == item["before"] == words(item["expected"]),
                        "wrong original or source")
            else:
                require(saved == [0, 0] and state == "none", "original claimed without source")
        else:
            require(0 < source < item["operation_id"] and item["expected"] == item["requested"] == 0 and saved != candidate and
                    all(active_target_in_range(*pair, 0) for pair in (saved, candidate)), "invalid inverse pin")
            require(item["last_known"] and (old is None or pin == old["pin"]), "retained pin changed")
            # A read-only settlement can observe a new generation after transport recovery.
            if old and kind == "restore":
                require(binding == old["binding"] and old["state"] == "restore_due",
                        "inverse used stale binding or unresolved source")
            if old and not item["prior_known"]:
                require(tuple(item["last"]) == old["last"], "lost last observation")
        expected, desired = (words(item["expected"]), candidate) if update else (candidate, saved)
        matched = item["prior_known"] and item["before"] == expected
        execution = item.get("execution")
        require(execution in EXECUTIONS and (pending or execution == _evidence.write_execution(write, item["deadline_us"])),
                "execution differs from write evidence")
        for entry, earlier in ((write, prior), (readback, write)):
            require(not entry["qualified"] or entry["earliest_us"] >= earlier["delivered_us"], "out-of-order response")
        if write["delivered_us"]:
            require(kind != "settle" and source and matched and expected != desired, "write lacks matching prior")
        if readback["delivered_us"]:
            require(self._profile_frame_ok(item, write), "readback lacks checked FC10 acknowledgement")
        if pending:
            require(not item["unchanged"] and state != "restored" and not readback["delivered_us"]
                    and error in ("none", "binding_changed", "deadline", "prerequisites_expired"),
                    "pending operation claims completion")
            return
        if item["unchanged"]:
            require(update and item["ok"] and source and matched and expected == desired and execution == "not_transmitted"
                    and state == "none", "false unchanged result")
        elif item["ok"]:
            if kind == "settle":
                require(item["prior_known"] and item["before"] == saved and execution == "not_transmitted", "false settlement")
            else:
                require(execution == "acknowledged" and item["readback_known"] and item["readback"] == desired,
                        "missing verified change")
            require(state == ("restore_due" if update else "restored"), "wrong settlement state")
        else:
            if execution != "not_transmitted" or (not update and item["prior_known"] and not matched):
                require(state == "unresolved", "possible execution lost uncertainty")
            elif kind == "settle":
                require(state in ("unresolved", "restore_due") and (not old or old["state"] == state),
                        "settlement changed an unconfirmed pin")
            else:
                require(state == ("none" if update else "restore_due"), "failure changed restoration obligation")
            if error == "prior_mismatch":
                require(kind != "settle" and item["prior_known"] and not matched, "false prior mismatch")
            if error == "original_not_confirmed":
                require(kind == "settle" and item["prior_known"] and item["before"] != saved, "false settlement failure")
            if error == "readback_mismatch":
                require(item["readback_known"] and item["readback"] != desired, "false readback mismatch")
        if state in ("restore_due", "unresolved"):
            require(source, "missing source")
            self.target_pair_pin = dict(pin=pin, state=state, last=tuple(item["last"]),
                                        binding=old["binding"] if old else binding)
        elif state == "restored":
            self.target_pair_pin = None
        self.target_pair_terminal = copy.deepcopy(terminal)

    def _check_profile_stage(self, item: dict, original: Command | None, *, pending: bool = False) -> None:
        """Validate candidate results from their copied prior/write/readback frames."""
        def require(condition, message):
            if not condition:
                raise BenchError("profile stage: " + message)
        def integer(value, low=0, high=0xFFFFFFFFFFFFFFFF):
            return type(value) is int and low <= value <= high
        require(item.get("profile_stage") is True and item.get("pending") is pending, "invalid operation kind/lifetime")
        require(not any(item.get(key) for key in ("group", "recovery", "capture_read", "home", "driver", "velocity", "position_interrupt")) and
                all(item.get(key) is None for key in ("read_kind", "action_kind", "move_kind")), "mixed operation kinds")
        require(integer(item.get("address"), 1, 247), "invalid target")
        for key in ("target_generation", "configuration_generation", "serial_generation"):
            require(integer(item.get(key), 1, 0xFFFFFFFF), "invalid " + key)
        require(type(item.get("word_order")) is int and item["word_order"] in (0, 1), "invalid word order")
        for key, count in (("candidate", 5), ("original", 6), ("before", 6), ("readback", 5)):
            require(isinstance(item.get(key), list) and len(item[key]) == count and
                    all(integer(word, 0, 65535) for word in item[key]), "invalid " + key)
        for key in ("staged", "unchanged", "cancelled", "readback_known"):
            require(type(item.get(key)) is bool, "invalid " + key)
        for key in ("started_us", "deadline_us", "finished_us"):
            require(integer(item.get(key)), "invalid " + key)
        require(item["started_us"] < item["deadline_us"] and
                (item["finished_us"] == 0 if pending else item["finished_us"] >= item["started_us"]), "invalid immutable budget")
        require(item.get("execution") in EXECUTIONS, "invalid execution")
        require(item.get("error") in ("none", "cancelled", "deadline", "prior_read", "admission", "write", "readback_mismatch", "readback_failed"),
                "invalid error")
        require(not item["staged"] or (not pending and item["ok"] and not item["cancelled"] and item["error"] == "none"), "false staged result")
        require(pending or item["ok"] == item["staged"], "terminal success differs from staged result")
        require(pending or (item["error"] == "none") == item["staged"], "terminal error differs from staged result")
        require(not item["cancelled"] or (not item["staged"] and item["error"] in ("cancelled", "deadline")), "cancellation lost precedence")
        try:
            expected = profile_stage_arguments(tuple(map(str, [*item["candidate"], item["word_order"], item["address"]])))
        except ValueError as error:
            raise BenchError("profile stage: invalid admitted candidate") from error
        if original is not None:
            supplied = profile_stage_arguments(original.host_args)
            require(all(expected[key] == supplied[key] for key in ("words", "order", "address")), "candidate differs from admission")
            saved = getattr(original, "profile_original", None)
            require(saved is None or item["original"] == saved, "candidate changed drive-read original")
        evidence = self._profile_frames(item, pending, require, integer, first=0x21, prior_count=6, count=5)
        prior, prior_raw = evidence["prior_evidence"]
        write, _ = evidence["write_evidence"]
        readback, readback_raw = evidence["readback_evidence"]
        if self._profile_frame_ok(item, prior):
            require(item["before"] == [int.from_bytes(prior_raw[i:i+2], "big") for i in range(3, 15, 2)], "before differs from fresh read")
        require(not write["tx_accepted"] or self._profile_frame_ok(item, prior), "write lacks checked fresh prior read")
        require(not write["qualified"] or write["earliest_us"] >= prior["delivered_us"], "write precedes prior read")
        if not pending:
            require(item["execution"] == _evidence.write_execution(write, item["deadline_us"]), "execution differs from raw write evidence")
        if item["readback_known"] and not item["unchanged"]:
            require(self._profile_frame_ok(item, readback) and item["readback"] == [int.from_bytes(readback_raw[i:i+2], "big") for i in range(3, 13, 2)] and
                    readback["earliest_us"] >= write["delivered_us"], "readback lacks checked later frame")
        if item["unchanged"]:
            require(item["staged"] and item["readback_known"] and self._profile_frame_ok(item, prior) and item["before"][1:] == item["candidate"] == item["readback"] and
                    not write["tx_accepted"] and not write["execution_unknown"] and not readback["tx_accepted"], "false unchanged result")
        elif item["staged"]:
            require(item["execution"] == "acknowledged" and item["readback_known"] and item["readback"] == item["candidate"], "staged values lack matching readback")
        if item["error"] == "readback_mismatch":
            require(item["readback_known"] and item["readback"] != item["candidate"], "mismatch lacks distinct readback")

    @staticmethod
    def _check_useaddr(handle: Command, item: dict) -> None:
        """Local selection returns no bus operation or admitted transaction."""
        if item["ok"]:
            if (item.get("result") != "done" or type(item.get("address")) is not int or
                    item["address"] != handle.address or type(item.get("operation_id")) is not int or item["operation_id"] != 0):
                raise BenchError("useaddr local selection reply differs from request")
        elif item.get("result") not in ("busy", "invalid", "unavailable", "ids_exhausted"):
            raise BenchError("useaddr refusal result is invalid")
        if (("address" in item and (type(item["address"]) is not int or item["address"] != handle.address)) or
                ("operation_id" in item and (type(item["operation_id"]) is not int or item["operation_id"] != 0)) or
                any(key in item for key in ("command_id", "tx_bytes", "rx_bytes", "tx_hex", "rx_hex")) or
                ("bus_traffic" in item and item["bus_traffic"] is not False)):
            raise BenchError("useaddr reply claims a bus operation or different target")

    @staticmethod
    def _check_position_clear_qualification(item: dict) -> None:
        """Inspect supplied facts without granting qualification or issuing traffic."""
        if not item["ok"]:
            if item.get("error") not in ADMISSION_FAILURES:
                raise BenchError("invalid qualification inspection refusal")
            return
        flags = ("present", "valid", "semantics_qualified")
        fields = ("target", "address", "generation", "configuration_generation")
        if (any(type(item.get(key)) is not bool for key in flags) or
                any(type(item.get(key)) is not int or not 0 <= item[key] <= (247 if key == "address" else 0xFFFFFFFF)
                    for key in fields) or
                (item["present"] and not all(item[key] > 0 for key in fields)) or
                (not item["present"] and (any(item[key] for key in fields) or item["semantics_qualified"])) or
                (item["valid"] and not (item["present"] and item["semantics_qualified"])) or
                any(key in item for key in ("operation_id", "command_id", "tx_hex", "rx_hex"))):
            raise BenchError("position-clear qualification inspection is inconsistent")

    @staticmethod
    def _check_qualification(item: dict, *, bound_relation=False) -> None:
        """A local statement: accepted, or refused naming the fact or read it lacks."""
        result, fact, read = item.get("result"), item.get("fact"), item.get("read_first")
        terminal = item.get("terminal")
        if item["ok"]:
            valid = result == "done" and fact is None and read is None  # I/O inspection names its terminal
        elif bound_relation and result == "binding_changed":
            valid = fact is None and read is None and terminal is None
        else:
            valid = (result in QUALIFICATION_REFUSALS and (result in QUALIFICATION_FACT_REFUSALS) == (fact is not None) and
                     (fact is None or (type(fact) is str and bool(fact))) and
                     (read is None or (type(read) is str and bool(read))) and (result != "reads_required" or read is not None) and
                     (result in QUALIFICATION_INPUT_REFUSALS) == (terminal is not None) and
                     (terminal is None or terminal in INPUT_TERMINALS))
        if not valid or item.get("operation_id") is not None:
            raise BenchError("qualification reply is not an exact local disposition")

    @staticmethod
    def _check_start_speed_install(handle: Command, item: dict) -> None:
        tokens = handle.host_args
        Console._check_qualification(item, bound_relation=len(tokens) == 6)
        fields = ("raw_word", "minimum_rpm", "address", "binding_generation", "configuration_generation", "serial_generation")
        if (any(k in item for k in ("terminal", "operation_id", "command_id", "tx_hex", "rx_hex", "tx_bytes",
                                     "rx_bytes", "tx_accepted")) or item.get("bus_traffic", False) is not False):
            raise BenchError("start-speed qualification claims a drive operation")
        receipt = any(k in item for k in (*fields, "qualified_us", "maximum_age_us"))
        if not item["ok"]:
            if receipt:
                raise BenchError("invalid start-speed qualification refusal")
            return
        if len(tokens) == 2 and not receipt:  # Legacy local statement, no evidence of binding.
            return
        if (item.get("bus_traffic") is not False or
                any(type(item.get(k)) is not int or not 0 <= item[k] <= 0xFFFFFFFF for k in fields) or
                not 1 <= item["address"] <= 247 or not all(item[k] for k in fields[3:]) or
                any(type(item.get(k)) is not int or not 0 <= item[k] <= 0xFFFFFFFFFFFFFFFF
                    for k in ("qualified_us", "maximum_age_us")) or
                any(item[k] != int(value) for k, value in zip(fields, tokens))):
            raise BenchError("start-speed qualification receipt differs from request")

    @staticmethod
    def _check_io_qualification(handle: Command, item: dict) -> None:
        Console._check_qualification(item)
        if (any(key in item for key in ("operation_id", "command_id", "tx_hex", "rx_hex", "tx_bytes", "rx_bytes", "tx_accepted")) or
                ("bus_traffic" in item and item["bus_traffic"] is not False)):
            raise BenchError("I/O qualification claims a drive operation")
        if not item["ok"] or handle.command != "io-qualification-inspect":
            return
        requested = io_qualification_arguments(handle.command, handle.host_args)
        def require(condition):
            if not condition:
                raise BenchError("I/O qualification inspection has an invalid binding or fact")
        def integer(value, high=0xFFFFFFFF):
            return type(value) is int and 0 <= value <= high
        flags = ("present", "valid", "member", "facts_supplied", "triggers_inhibited", "protection_removal")
        identifiers = ("target", "generation", "configuration_generation", "settings_operation_id", "state_operation_id")
        words = ("previous_function", "previous_polarity", "previous_custom", "function", "polarity", "custom", "reported_inputs", "reported_outputs")
        times = ("observed_earliest_us", "observed_latest_us", "qualified_us", "maximum_age_us")
        require(all(type(item.get(key)) is bool for key in flags) and item.get("bus_traffic") is False)
        require(all(item.get(key) == requested[key] and type(item.get(key)) is type(requested[key]) for key in ("address", "terminal", "purpose", "member")))
        require(all(integer(item.get(key)) for key in identifiers) and all(integer(item.get(key), 65535) for key in words) and
                all(integer(item.get(key), 0xFFFFFFFFFFFFFFFF) for key in times))
        require(integer(item.get("wiring"), 2) and integer(item.get("allowed_levels"), 3) and item.get("mapping") in IO_MAPPINGS and
                item.get("load") in ("undeclared", "none", "indicator", "control"))
        require(not item["valid"] or (item["present"] and item["facts_supplied"]))
        if not item["present"]:
            require(not any(item[key] for key in (*identifiers, *words, *times, "wiring", "allowed_levels", "facts_supplied", "triggers_inhibited", "protection_removal")) and
                    item["mapping"] == "unknown" and item["load"] == "undeclared")
            return
        require(all(item[key] > 0 for key in identifiers) and item["wiring"] != 0 and
                item["observed_earliest_us"] <= item["observed_latest_us"] and
                all(item[key] <= 1 for key in ("previous_polarity", "previous_custom", "polarity", "custom")))
        if requested["terminal"][0] == "x":
            require(item["function"] <= 17 and item["load"] == "undeclared" and item["allowed_levels"] == 0 and
                    (not item["protection_removal"] or requested["purpose"] == "assign"))
        else:
            require(item["function"] in (*range(6), 9, 10) and item["load"] != "undeclared" and item["allowed_levels"] > 0 and
                    not item["triggers_inhibited"] and not item["protection_removal"])

    @staticmethod
    def _check_bench(handle: Command, item: dict) -> None:
        """Bench fixture state is local GPIO evidence, never a motor observation."""
        requested = bench_arguments(handle.host_args or ())
        def require(condition, message):
            if not condition:
                raise BenchError("bench: " + message)
        def integer(value, low, high):
            return type(value) is int and low <= value <= high
        require(item.get("result") == "done" if item["ok"] else
                item.get("result") in ("unavailable", "invalid", "failed"), "invalid disposition")
        if not item["ok"] and item["result"] == "unavailable" and "outputs" not in item:
            return  # Image or application without a bench fixture.
        require(item.get("bus_traffic") is False and item.get("motion_command") is False, "local command claims motor traffic")
        require(type(item.get("ready")) is bool and integer(item.get("now_us"), 0, 2**64 - 1), "invalid readiness or time")
        outputs = item.get("outputs")
        require(isinstance(outputs, list) and [o.get("name") if isinstance(o, dict) else None for o in outputs] == list(BENCH_OUTPUTS),
                "outputs must be relay1, relay2, mosfet1, mosfet2")
        for output in outputs:
            require(integer(output.get("gpio"), -1, 48) and type(output.get("active")) is bool and
                    integer(output.get("hold_ms"), 0, BENCH_MAX_HOLD_MS) and integer(output.get("ons"), 0, 0xFFFFFFFF) and
                    all(integer(output.get(key), 0, 2**64 - 1) for key in ("on_us", "off_us", "due_us")) and
                    output.get("off_reason") in BENCH_OFF_REASONS, "invalid output " + str(output.get("name")))
            require(output["active"] == (output["off_reason"] == "none"), "active state and off reason disagree")
            require(output["gpio"] >= 0 or (not output["active"] and output["ons"] == 0), "absent output reports activity")
            if output["active"]:
                require(output["on_us"] < output["due_us"] <= item["now_us"] + output["hold_ms"] * 1000,
                        "active output lacks a bounded due time")
            else:
                require(output["due_us"] == 0, "inactive output keeps a due time")
        sensed = item.get("input")
        require(isinstance(sensed, dict) and sensed.get("name") == "aux1" and integer(sensed.get("gpio"), -1, 48) and
                type(sensed.get("known")) is bool and type(sensed.get("active")) is bool and
                integer(sensed.get("edges"), 0, 0xFFFFFFFF) and integer(sensed.get("overwritten"), 0, 0xFFFFFFFF), "invalid input")
        require(sensed["known"] or not sensed["active"], "unknown input reported active")
        recent = sensed.get("recent")
        require(isinstance(recent, list) and len(recent) <= min(BENCH_RECENT_EDGES, sensed["edges"]) and
                all(isinstance(edge, list) and len(edge) == 2 and integer(edge[0], 0, 2**64 - 1) and type(edge[1]) is bool
                    for edge in recent), "invalid recent edges")
        require(all(a[0] <= b[0] for a, b in zip(recent, recent[1:])), "recent edges are not in time order")
        if not item["ok"]:
            return
        require(item["ready"], "successful command on an unready fixture")
        if requested["op"] == "on":
            output = outputs[BENCH_OUTPUTS.index(requested["output"])]
            require(output["active"] and output["hold_ms"] == requested["hold_ms"], "requested output is not on with its hold")
        elif requested["op"] == "off":
            require(not outputs[BENCH_OUTPUTS.index(requested["output"])]["active"], "requested output is still on")
        elif requested["op"] == "off_all":
            require(not any(output["active"] for output in outputs), "an output is still on")
        elif requested["op"] == "clear":
            require(sensed["edges"] == 0 and sensed["overwritten"] == 0 and not recent, "edges were not cleared")

    @staticmethod
    def _check_wiring(handle: Command, item: dict) -> None:
        """A local declaration/query carries bounded context and never an operation."""
        requested = wiring_arguments(handle.host_args)
        def require(condition, message):
            if not condition:
                raise BenchError("wiring: " + message)
        def integer(value, low, high):
            return type(value) is int and low <= value <= high
        require(item.get("result") == "done" if item["ok"] else
                item.get("result") in ("busy", "invalid", "ids_exhausted"), "invalid disposition")
        require(item.get("bus_traffic") is False, "local command claims bus traffic")
        require(integer(item.get("target"), 1, 0xFFFFFFFF) and integer(item.get("address"), 1, 247) and
                integer(item.get("generation"), 1, 0xFFFFFFFF) and
                integer(item.get("configuration_generation"), 0, 0xFFFFFFFF), "invalid target/generation")
        for key, capacity in (("inputs", 4), ("outputs", 2)):
            values = item.get(key)
            require(isinstance(values, list) and len(values) == capacity and
                    all(integer(value, 0, 2) for value in values), "invalid " + key + " declarations")
        require(not any(key in item for key in ("operation_id", "command_id", "tx_bytes", "rx_bytes",
                    "tx_hex", "rx_hex", "read_kind", "tx_accepted")), "local command claims wire/admission evidence")
        # Images before wired bench 02 lack the fixture keys; never accept them silently.
        require(all(key in item for key in ("sources", "board", "fixture")),
                "reply lacks sources/board/fixture (image older than the board fixture table)")
        require(item["fixture"] in FIXTURE_STATES, "unknown fixture state")
        if item["fixture"] == "invalid":
            require(type(item.get("fixture_error")) is str and re.fullmatch(r"[a-z_]{1,40}", item["fixture_error"]),
                    "invalid table without its validation error")
        else:
            require("fixture_error" not in item, "validation error without an invalid table")
        problem = check_wiring_sources(item["inputs"] + item["outputs"], item["sources"], item["board"],
                                       fixture=item["fixture"])
        require(problem is None, problem or "")
        # Wired bench 08: the bench output -> terminal map; images before 08 lack it.
        if "bench_outputs" in item or "bench_output_map" in item:
            outputs = item.get("bench_outputs")
            require(isinstance(outputs, list) and len(outputs) == 4 and all(integer(t, -1, 3) for t in outputs) and
                    len([t for t in outputs if t >= 0]) == len({t for t in outputs if t >= 0}),
                    "invalid bench output map")
            require(item.get("bench_output_map") in FIXTURE_STATES, "unknown bench output map state")
            require(("bench_output_map_error" in item) == (item["bench_output_map"] == "invalid"),
                    "bench output map error differs from its state")
            require(item["bench_output_map"] == "applied" or outputs == [-1, -1, -1, -1],
                    "an unapplied bench output map names terminals")
        if item["ok"] and requested:
            terminal, disposition = requested
            values = item["inputs" if terminal[0] == "x" else "outputs"]
            require(values[int(terminal[1])] == disposition, "declaration differs from requested terminal")

    @staticmethod
    def _check_group_intent(item: dict, expected: dict | None = None, *, detailed: bool = True) -> None:
        def require(condition):
            if not condition:
                raise BenchError("group member intent is invalid or differs from the submitted request")
        def integer(value, low=0, high=0xFFFFFFFF):
            return type(value) is int and low <= value <= high
        require(isinstance(item, dict) and type(item.get("relative")) is bool and
                isinstance(item.get("value"), list) and len(item["value"]) == 2 and
                integer(item["value"][0], -2**63, 2**63 - 1) and integer(item["value"][1], 1, 2**64 - 1) and
                item.get("unit") in ("steps", "fullsteps", "counts", "turn", "deg", "rad", "mm") and
                integer(item.get("frame"), 0, 2) and integer(item.get("speed_rpm"), 1, 65535) and
                item.get("setup") in ("write", "verify"))
        if detailed:
            require(integer(item.get("configuration_generation"), 1) and
                    all(type(item.get(k)) is bool for k in ("wrapped", "approximate", "rational_radians")) and
                    integer(item.get("basis"), 0, 2) and integer(item.get("path"), 0, 2) and integer(item.get("tie"), 0, 2) and
                    integer(item.get("rounding"), 0, 4) and item.get("ramp") == 1 and
                    all(type(item.get(k)) in (int, float) and math.isfinite(item[k]) for k in
                        ("maximum_quantization_error", "radians", "maximum_approximation_error")) and
                    item["maximum_quantization_error"] >= 0 and item["maximum_approximation_error"] >= 0)
        if expected:
            value = expected["value"]
            exact = Fraction(*value) if isinstance(value, list) else Fraction(value)
            require(Fraction(*item["value"]) == exact)
            for key in ("relative", "unit", "frame", "speed_rpm", "setup", "configuration_generation", "wrapped", "basis", "path", "tie",
                        "rounding", "maximum_quantization_error", "approximate", "rational_radians", "radians", "maximum_approximation_error", "ramp"):
                if key in expected:
                    value = expected[key]
                    if key == "frame" and isinstance(value, str):
                        value = ("native", "motor", "load").index(value)
                    require(item.get(key) == value)

    def _check_group_start_speed(self, handle: Command, item: dict) -> None:
        """One local statement on this declaration. Inspection cannot renew a qualification."""
        def unsigned(value, maximum=0xFFFF):
            return type(value) is int and 0 <= value <= maximum
        def words(values, count):
            return isinstance(values, list) and len(values) == count and all(unsigned(v) for v in values)
        requested = group_arguments(handle.command, handle.host_args)
        common = {"id", "type", "profile", "command", "ok", "result", "address", "bus_traffic"}
        if (item.get("bus_traffic") is not False or not unsigned(item.get("address"))
                or item["address"] != requested["address"]):
            raise BenchError("group start-speed address or traffic differs")
        if not item["ok"]:
            reasons = ("invalid_member", "group_not_declared", "not_a_member", "declaration_changed",
                       "binding_changed", "identity_unbound", "configuration_stale", "profile_unbound",
                       "profile_stale", "stored_word_differs", "invalid_relation", "qualification_age",
                       "busy", "recovery_required", "axis_conflict")
            if (item.keys() != common | {"reason"} or item["result"] not in ADMISSION_FAILURES
                    or item["reason"] not in reasons):
                raise BenchError("invalid group start-speed refusal")
            return
        flags = {"current", "identity_known", "config_known", "profile_known", "profile_fresh",
                 "start_speed_relation_required", "start_speed_relation_valid"}
        times = {"now_us", "maximum_age_us", "profile_observed_us", "qualified_us"}
        generations = {"declaration", "binding_generation", "configuration_generation", "serial_generation"}
        raw = {"target", "raw_model", "raw_version", "raw_active_node", "raw_dip", "raw_word", "minimum_rpm"}
        fields = {"direction", "subdivision", "custom_node", "baud", "format", "over_limit_stop", "soft_limit_enable",
                  "word_order", "input_polarity", "algorithm", "encoder_resolution"}
        if (item.keys() != common | flags | times | generations | raw | {"config", "input_functions", "profile_words"}
                or item["result"] != "done" or any(type(item[k]) is not bool for k in flags)
                or any(not unsigned(item[k], 2**64 - 1) for k in times)
                or any(not unsigned(item[k], 0xFFFFFFFF) or not item[k] for k in generations)
                or any(not unsigned(item[k]) for k in raw) or item["target"] != item["address"]
                or not isinstance(item["config"], dict) or item["config"].keys() != fields
                or any(not unsigned(v) for v in item["config"].values())
                or not words(item["input_functions"], 4) or not words(item["profile_words"], 6)
                or item["profile_words"][0] != item["raw_word"] or item["minimum_rpm"] > 3000
                or any(item[k] != v for k, v in requested.items())):
            raise BenchError("invalid or mismatched group start-speed receipt")
        if self.group_context and (self.group_context != (item["declaration"], item["binding_generation"])
                                   or item["address"] not in self.group_addresses):
            raise BenchError("group start-speed declaration differs from inspected group")
        def fresh(key):
            return evidence_age_valid(item[key], item["now_us"], item["maximum_age_us"])
        if (item["profile_fresh"] and not (item["profile_known"] and fresh("profile_observed_us"))
                or item["identity_known"] and item["raw_active_node"] != item["address"]
                or not item["minimum_rpm"] and item["qualified_us"]
                or item["minimum_rpm"] and not item["start_speed_relation_required"]):
            raise BenchError("inconsistent group start-speed observations")
        if item["start_speed_relation_valid"]:
            if (not all(item[k] for k in flags) or not item["minimum_rpm"] or item["raw_word"] > 3000
                    or not fresh("qualified_us")):
                raise BenchError("group start-speed qualification lacks fresh evidence")
        elif handle.command == "group-start-speed-install":
            raise BenchError("group start-speed installation did not qualify the member")

    def _check_group_view(self, handle: Command, item: dict) -> None:
        """Local group declaration or cached view: no operation and no bus traffic."""
        def require(condition, message):
            if not condition:
                raise BenchError(handle.command + ": " + message)
        def integer(value, low=0, high=0xFFFFFFFF):
            return type(value) is int and low <= value <= high
        require(item.get("result") == "done" if item["ok"] else item.get("result") in ADMISSION_FAILURES, "invalid disposition")
        require(item.get("bus_traffic") is False, "local command claims bus traffic")
        require(not any(key in item for key in ("operation_id", "command_id", "tx_hex", "rx_hex", "tx_accepted")),
                "local command claims wire or admission evidence")
        if "members" not in item:
            require(not item["ok"], "successful reply lacks the group view")
            return
        require(item.get("capacity") == GROUP_CAPACITY and integer(item.get("count"), 0, GROUP_CAPACITY) and
                integer(item.get("declaration")) and integer(item.get("binding_generation")) and
                type(item.get("sequencing")) is bool, "invalid group context")
        operations = item.get("operations")
        require(isinstance(operations, dict) and all(integer(operations.get(k)) for k in ("set", "read_state", "move")) and
                isinstance(operations.get("stops"), list) and len(operations["stops"]) == MAX_GROUP_STOPS and
                all(integer(v) for v in operations["stops"]), "invalid group operation identifiers")
        members = item["members"]
        require(isinstance(members, list) and len(members) == item["count"], "member count differs")
        addresses = []
        for member in members:
            require(isinstance(member, dict) and integer(member.get("address"), 1, 247) and type(member.get("current")) is bool,
                    "invalid member")
            addresses.append(member["address"])
            if handle.command == "group-status":
                require(all(type(member.get(k)) is bool for k in ("motion_fresh", "io_fresh", "feedback_fresh", "position_known", "settling", "reserved")) and
                        all(integer(member.get(k), 0, 0xFFFF) for k in ("raw_alarm", "raw_motion", "raw_inputs")) and
                        integer(member.get("raw_position")) and integer(member.get("settle_until_us"), 0, 0xFFFFFFFFFFFFFFFF) and
                        (member.get("age_ms") is None or integer(member.get("age_ms"), 0, 0xFFFFFFFFFFFFFFFF)), "invalid cached member state")
            else:
                require(all(integer(member.get(k)) for k in ("target", "generation", "configuration_generation")) and
                        all(type(member.get(k)) is bool for k in ("identity_known", "config_known", "profile_known", "start_speed_relation_required")) and
                        all(integer(member.get(k), 0, 0xFFFF) for k in ("raw_model", "raw_version", "raw_active_node")) and
                        isinstance(member.get("profile"), list) and len(member["profile"]) == 6 and
                        all(integer(v, 0, 0xFFFF) for v in member["profile"]), "invalid member facts")
                if "start_speed_relation_valid" in member:  # Older records expose only the requirement.
                    require(type(member["start_speed_relation_valid"]) is bool and
                            (not member["start_speed_relation_valid"] or all(member[k] for k in
                             ("current", "identity_known", "config_known", "profile_known", "start_speed_relation_required"))),
                            "invalid member qualification")
                for key, capacity in (("inputs", 4), ("outputs", 2)):
                    values = member.get(key)
                    require(isinstance(values, list) and len(values) == capacity and all(integer(v, 0, 2) for v in values),
                            "invalid member wiring")
                require(all(key in member for key in ("input_sources", "output_sources", "board")),
                        "member lacks wiring sources/board (image older than the board fixture table)")
                require(isinstance(member["input_sources"], list) and len(member["input_sources"]) == 4 and
                        isinstance(member["output_sources"], list) and len(member["output_sources"]) == 2,
                        "invalid member wiring sources")
                problem = check_wiring_sources(member["inputs"] + member["outputs"],
                                               member["input_sources"] + member["output_sources"], member["board"])
                require(problem is None, "member " + (problem or ""))
                if "axis" in member:
                    self._check_axis(member["axis"], False)
                    require(member["axis"]["address"] == member["address"] and
                            member["axis"]["configuration_generation"] == member["configuration_generation"] and
                            member["axis"]["binding_generation"] == member["generation"], "member axis binding differs")
                    reference = member.get("reference")
                    require(all(integer(member.get(k)) for k in ("configuration_operation_id", "motion_operation_id", "feedback_operation_id")) and
                            type(member.get("reference_current")) is bool and isinstance(reference, dict) and
                            all(integer(reference.get(k)) for k in ("target", "generation", "configuration_generation")) and
                            integer(reference.get("address"), 0, 247) and type(reference.get("native_known")) is bool and
                            integer(reference.get("native_position"), -2**63, 2**63 - 1) and integer(reference.get("basis"), 0, 2) and
                            integer(reference.get("source"), 0, 4) and all(integer(reference.get(k), 0, 2**64 - 1) for k in ("observed_us", "maximum_age_us")),
                            "invalid member reference")
                    if member["reference_current"]:
                        require(reference["native_known"] and reference["target"] == member["target"] and reference["address"] == member["address"] and
                                reference["generation"] == member["generation"] and reference["configuration_generation"] == member["configuration_generation"],
                                "current reference binding differs")
        require(len(set(addresses)) == len(addresses), "duplicate member addresses")
        if handle.command == "group-clear" and item["ok"]:
            require(item["count"] == 0, "cleared group still lists members")
        if handle.command == "group-wiring" and item["ok"]:
            requested = group_arguments(handle.command, handle.host_args or ())
            member = next((m for m in members if m["address"] == requested["address"]), None)
            require(member is not None, "declared member is missing")
            values = member["inputs" if requested["terminal"][0] == "x" else "outputs"]
            require(values[int(requested["terminal"][1])] == requested["disposition"], "declaration differs from request")
        plan = item.get("plan")
        if plan is not None:
            require(isinstance(plan, dict) and type(plan.get("active")) is bool and
                    integer(plan.get("declaration")) and integer(plan.get("binding_generation")) and integer(plan.get("count"), 0, GROUP_CAPACITY) and
                    plan.get("start") in GROUP_START_MODES and plan.get("on_failure") in ("none", "leave", "stop_normal", "stop_fast") and
                    isinstance(plan.get("members"), list) and len(plan["members"]) == plan["count"], "invalid inert plan")
            seen = set()
            for member in plan["members"]:
                require(isinstance(member, dict) and integer(member.get("address"), 1, 247) and member["address"] not in seen, "invalid plan member")
                seen.add(member["address"])
                self._check_group_intent(member.get("request"))
            if plan["active"]:
                # Declaration changes retain the inert plan for inspection. Only
                # explicit submission requires its binding and membership now.
                require(plan["on_failure"] != "none", "active plan lacks its failure policy")
        if handle.command.startswith("group-plan-") and item["ok"]:
            require(plan is not None, "plan command lacks builder evidence")
            if handle.command == "group-plan-begin":
                requested = group_arguments(handle.command, handle.host_args or ())
                require(plan["active"] and not plan["count"] and all(plan[k] == requested[k] for k in ("start", "on_failure")), "begin differs from requested plan")
            elif handle.command == "group-plan-clear":
                require(not plan["active"] and not plan["count"], "clear retained an active plan")
            elif handle.command == "group-plan-add":
                requested = group_arguments(handle.command, handle.host_args or ())
                found = next((m for m in plan["members"] if m["address"] == requested["address"]), None)
                require(plan["active"] and found is not None, "added member missing")
                self._check_group_intent(found["request"], requested)
                require(all(found["request"].get(k) == v for k, v in dict(wrapped=False, basis=0, path=2, tie=0, rounding=0,
                        maximum_quantization_error=0, approximate=False, rational_radians=True, radians=0, maximum_approximation_error=0, ramp=1).items()),
                        "add changed an implicit motion policy")
                if self.group_plan is not None and self.group_plan["active"]:
                    require(plan["count"] == self.group_plan["count"] + 1 and
                            plan["members"][:-1] == self.group_plan["members"] and all(plan[k] == self.group_plan[k] for k in
                                ("declaration", "binding_generation", "start", "on_failure")), "add changed a previous intent")
        if handle.command == "group-reference" and item["ok"]:
            requested = group_arguments(handle.command, handle.host_args or ())
            member = next((m for m in members if m["address"] == requested["address"]), None)
            require(member is not None and "reference" in member, "reference reply lacks member evidence")
            if requested["revoke"]:
                require(not member["reference_current"] and not member["reference"]["native_known"], "revoked reference is still usable")
            else:
                require(member["reference_current"] and item["declaration"] == requested["declaration"] and
                        item["binding_generation"] == requested["binding_generation"] and
                        all(member["reference"][k] == requested[k] for k in ("configuration_generation", "native_position", "maximum_age_us")) and
                        member["reference"]["source"] == 4 and member["configuration_operation_id"] == requested["configuration_operation_id"] and
                        member["motion_operation_id"] == member["feedback_operation_id"] == requested["state_operation_id"], "installed reference differs")

    def _check_group(self, item: dict, original: Command | None, *, pending: bool = False) -> None:
        """One group terminal: each member's own child evidence, never a merged success."""
        def require(condition, message):
            if not condition:
                raise BenchError("group: " + message)
        def integer(value, low=0, high=0xFFFFFFFF):
            return type(value) is int and low <= value <= high
        def timestamp(value):
            return integer(value, 0, 0xFFFFFFFFFFFFFFFF)
        kind = item.get("group_kind")
        require(kind in GROUP_KINDS.values(), "unknown group kind")
        require(original is None or GROUP_KINDS.get(original.command) == kind, "group kind differs from request")
        if pending:
            require(not item.keys() - {"type", "profile", "id", "command", "command_id", "operation_id", "ok", "result",
                                       "recovery", "group_kind", "host_serial"}, "pending group contains terminal evidence")
            return
        expected_plan = original.group_plan if original is not None else None
        arguments = group_arguments(original.command, original.host_args or ()) if original is not None and expected_plan is None else {}
        ok = item.get("ok")
        require(item.get("state") in ("succeeded", "failed") and (item["state"] == "succeeded") == ok, "state and ok disagree")
        require(integer(item.get("declaration")) and integer(item.get("binding_generation")) and
                integer(item.get("failed_address"), 0, 247) and type(item.get("aborted")) is bool and
                timestamp(item.get("started_us")) and timestamp(item.get("finished_us")) and
                item["finished_us"] >= item["started_us"] and integer(item.get("count"), 1, GROUP_CAPACITY), "invalid group context")
        require(not (ok and (item["aborted"] or item["failed_address"])), "an aborted group cannot succeed")
        members = item.get("members")
        require(isinstance(members, list) and len(members) == item["count"], "member count differs")
        addresses = [m.get("address") if isinstance(m, dict) else None for m in members]
        require(all(integer(a, 1, 247) for a in addresses) and len(set(addresses)) == len(addresses), "invalid member addresses")
        failed = item.get("failed_check", "none")
        require(failed == "none" or (not ok and kind == "move" and item["failed_address"] in addresses and
                failed in (*GROUP_REFUSAL_REASONS, "input_state_stale", "state_stale", "staged_words",
                           "interrupted", "stage_failed", "start_failed")), "invalid member failure")
        if "addresses" in arguments:
            require(addresses == arguments["addresses"], "members differ from the declaration request")
        admissions = {"admitted", "not_attempted"} | ADMISSION_FAILURES
        if kind == "stop":
            require(item.get("stop_policy") in ("normal", "fast") and
                    (not arguments or item["stop_policy"] == arguments["stop_policy"]), "stop policy differs")
        else:
            require("stop_policy" not in item, "stop policy on another group operation")
        if kind == "move":
            request, policy = item.get("request"), item.get("on_failure")
            individual = item.get("individual", False)
            require(type(individual) is bool and isinstance(request, dict) and request.get("start") in GROUP_START_MODES, "invalid move request")
            if not individual:
                self._check_group_intent(request, arguments or None, detailed=False)
                require(request["relative"] is True, "common request is not relative")
            if original is not None:
                require(individual == (expected_plan is not None), "move request kind differs from submission")
            require(policy in ("stop_normal", "stop_fast", "leave"), "invalid failure policy")
            if arguments:
                require(policy == arguments["on_failure"] and request["speed_rpm"] == arguments["speed_rpm"] and
                        request["unit"] == arguments["unit"] and request["setup"] == arguments["setup"] and
                        request["start"] == arguments["start"], "move differs from request")
            if expected_plan is not None:
                require(item["declaration"] == expected_plan["declaration"] and item["binding_generation"] == expected_plan["binding_generation"] and
                        policy == expected_plan["on_failure"] and request["start"] == expected_plan["start"] and
                        addresses == expected_plan["addresses"], "member plan binding, policy or start order differs")
            for key in ("start_tx_spread_us", "running_bound_spread_us"):
                require(item.get(key) is None or timestamp(item.get(key)), "invalid measured spread")
        for member in members:
            require(integer(member.get("operation_id")) and member.get("admission") in admissions and
                    (member["operation_id"] != 0) == (member["admission"] == "admitted") and
                    type(member.get("status")) is str and type(member.get("detail")) is int, "invalid member admission")
            if kind == "set":
                require(member.get("join") in ("not_read", "joined", "absent", "unexpected") and
                        member.get("read_state") in ("empty", "active", "succeeded", "failed") and
                        all(integer(member.get(k), 0, 0xFFFF) for k in ("raw_model", "raw_version", "raw_active_node")) and
                        type(member.get("config_known")) is bool and type(member.get("profile_known")) is bool, "invalid declaration evidence")
                require(not ok or member["join"] == "joined", "accepted declaration has a member that did not join")
            elif kind == "read_state":
                require(member.get("read_state") in ("empty", "active", "succeeded", "failed") and
                        type(member.get("state_known")) is bool and type(member.get("position_known")) is bool and
                        all(integer(member.get(k), 0, 0xFFFF) for k in ("raw_alarm", "raw_motion", "raw_inputs")) and
                        integer(member.get("raw_position")), "invalid state evidence")
                require(not ok or member["state_known"], "successful read lacks a member state")
            elif kind == "stop":
                require(member.get("state") in ACTION_STATES and member.get("outcome") in MOTOR_OUTCOMES and
                        member.get("execution") in EXECUTIONS and member.get("completion") in ("observed", "not_observed") and
                        type(member.get("uncertain")) is bool and
                        all(integer(member.get(k), 0, 0xFFFF) for k in ("raw_alarm", "raw_motion")), "invalid stop evidence")
                require(not ok or (member["completion"] == "observed" and member["state"] == "succeeded"), "unconfirmed member stop in a successful group")
            else:
                if item.get("individual", False):
                    expected = next((m["request"] for m in expected_plan["members"] if m["address"] == member["address"]), None) if expected_plan else None
                    self._check_group_intent(member.get("request"), expected)
                require(member.get("start") in ("not_sent", "started", "unknown", "rejected") and
                        member.get("state") in ACTION_STATES and member.get("outcome") in MOTOR_OUTCOMES and
                        member.get("execution") in EXECUTIONS and member.get("setup_execution") in EXECUTIONS and
                        member.get("completion") in ("observed", "not_observed") and member.get("stop_state") in ACTION_STATES and
                        member.get("stop_execution") in EXECUTIONS and member.get("stop_completion") in ("observed", "not_observed") and
                        all(type(member.get(k)) is bool for k in ("uncertain", "interrupted_by_stop", "start_tx_complete", "running_observed")) and
                        type(member.get("effective_native")) is int and integer(member.get("start_tx_uncertainty_us")) and
                        all(timestamp(member.get(k)) for k in ("start_tx_end_us", "running_earliest_us", "running_latest_us")) and
                        integer(member.get("stop_operation_id")) and member.get("stop_admission") in admissions and
                        (member["stop_operation_id"] != 0) == (member["stop_admission"] == "admitted"), "invalid member move evidence")
                start, execution = member["start"], member["execution"]
                require((start == "started") == (execution == "acknowledged") and (start == "not_sent") == (execution == "not_transmitted") and
                        (start != "rejected" or execution == "rejected"), "start classification differs from its execution")
                require(not (item["on_failure"] == "leave" and member["stop_operation_id"]), "leave policy sent a stop")
                require(not member["stop_operation_id"] or start in ("started", "unknown"), "policy stop for a start never sent")
                require(not ok or (start == "started" and member["completion"] == "observed" and not member["uncertain"]),
                        "successful group has an unconfirmed member")
                require(member.get("stage") in GROUP_STAGE_STATES and member.get("stage_execution") in EXECUTIONS and
                        member.get("stage_readback") in GROUP_STAGE_READBACKS and type(member.get("stage_tx_complete")) is bool and
                        timestamp(member.get("stage_tx_end_us")) and timestamp(member.get("stage_read_latest_us")) and
                        type(member.get("stage_status")) is str and type(member.get("stage_detail")) is int, "invalid member stage evidence")
                if request["start"] == "sequential":
                    require(member["stage"] == "not_attempted", "a sequential start reports staging")
                else:
                    require(member["setup_execution"] == "not_transmitted", "a staged start wrote setup in its move")
                    require(member["stage"] != "staged" or (member["stage_readback"] == "match" and
                            member["stage_execution"] == "acknowledged"), "staged member lacks its checked readback")
                    require(not ok or member["stage"] == "staged", "successful staged group has an unstaged member")
        if kind == "move" and item["request"]["start"] == "staged" and any(m["stage"] == "failed" for m in members):
            # All or nothing: a failed stage means no member was started.
            require(all(m["start"] == "not_sent" for m in members), "a start followed a failed stage")

    @staticmethod
    def _check_admission_refusal(handle: Command, item: dict) -> None:
        if type(item.get("result")) is not str or item["result"] not in ADMISSION_FAILURES:
            raise BenchError("admission refusal lacks a documented disposition")
        if any(key in item for key in ("reason", "purpose", "read_first", "terminal")) and item.get("purpose") == "velocity_limits":
            if (handle.command != "velocity" or item["result"] != "invalid" or item.get("reason") != "outside_velocity_limits" or
                    item.get("read_first") != "velocity limits" or "terminal" in item):
                raise BenchError("velocity limits refusal names no documented cause")
        elif any(key in item for key in ("reason", "purpose", "read_first", "terminal")) and item.get("purpose") == "assign":
            if (handle.command != "io" or item["result"] != "invalid" or
                    ASSIGN_REFUSALS.get(item.get("reason")) != item.get("read_first") or
                    item.get("terminal") not in IO_TERMINALS):
                raise BenchError("io refusal names no documented assign cause")
        elif any(key in item for key in ("reason", "purpose", "read_first", "terminal")) and item.get("purpose") == "action":
            if (handle.command != "position-clear" or item["result"] != "unavailable" or
                    item.get("reason") != "not_selected" or item.get("read_first") != "useaddr" or "terminal" in item):
                raise BenchError("position-clear refusal names no documented cause")
        elif (any(key in item for key in ("reason", "purpose", "read_first", "terminal")) and item.get("purpose") == "motion"
              and item.get("reason") == "enable_settling"):
            if (handle.command not in SETTLING_REFUSAL_COMMANDS or item["result"] != "busy" or
                    item.get("read_first") != "none" or "terminal" in item):
                raise BenchError("enable-settling refusal names no documented cause")
        elif any(key in item for key in ("reason", "purpose", "read_first", "terminal")) and item.get("purpose") == "motion":
            # Motion refusals the shared stop/release rule decided (wired bench 07).
            velocity_input = handle.command == "velocity" and item.get("reason") in VELOCITY_INPUT_REASONS
            # A group refusal may instead name the member check (wired bench 19).
            group_check = (handle.command in ("group-move", "group-plan-submit") and item["result"] == "unavailable" and
                           item.get("reason") in GROUP_REFUSAL_REASONS and item.get("read_first") == "group read state" and
                           "terminal" not in item)
            if handle.command in MOVE_COMMANDS and isinstance(item.get("reason"), str) and item["reason"] in SELECTED_READ_FIRST:
                if (item["result"] != "unavailable" or item.get("read_first") != SELECTED_READ_FIRST[item["reason"]]
                        or "terminal" in item or "address" not in item or "operation_id" not in item):
                    raise BenchError("invalid selected move readiness refusal")
            elif group_check:
                pass
            elif (handle.command not in MOTION_REFUSAL_COMMANDS or
                    item["result"] != ("qualification_required" if velocity_input and item.get("reason") ==
                                       "triggers_inhibited_required" else "unavailable") or
                    (item.get("reason") in VELOCITY_INPUT_REASONS and not velocity_input) or
                    item.get("reason") not in MOTION_REFUSAL_REASONS or
                    item.get("read_first") not in ("read state", "io qualification install", "read config") or
                    ("terminal" in item and item["terminal"] not in INPUT_TERMINALS)):
                raise BenchError("motion refusal names no documented stop/release cause")
        elif any(key in item for key in ("reason", "purpose", "read_first", "terminal")):
            # Settings refusals the selected axis's input facts decided (wired bench 03).
            if (handle.command not in SETTINGS_REFUSAL_COMMANDS or item["result"] != "qualification_required" or
                    item.get("reason") not in SETTINGS_REFUSAL_REASONS or item.get("purpose") not in SETTINGS_INPUT_PURPOSES or
                    item.get("read_first") not in ("read config", "read state") or
                    ("terminal" in item and item["terminal"] not in INPUT_TERMINALS)):
                raise BenchError("settings refusal names no documented input-facts cause")
        if "operation_id" in item and (type(item["operation_id"]) is not int or item["operation_id"] != 0):
            raise BenchError("admission refusal claims an admitted operation")
        qualified_release = (handle.command == "motor-release" and handle.host_args is not None and
                             handle.host_args[0] == "after-stop")
        if handle.command in GROUP_OPERATIONS:
            # Zero, or the one member that caused the refusal.
            members = handle.group_plan["addresses"] if handle.group_plan else group_arguments(handle.command, handle.host_args or ()).get("addresses")
            if "address" in item and (type(item["address"]) is not int or not 0 <= item["address"] <= 247 or
                    (members is not None and item["address"] and item["address"] not in members)):
                raise BenchError("group admission refusal names no requested member")
        elif "address" in item and handle.command != "recover" and (
                type(item["address"]) is not int or not (0 if qualified_release else 1) <= item["address"] <= 247 or
                (handle.address is not None and item["address"] != handle.address)):
            raise BenchError("admission refusal target differs from request")

    def _check_discovery(self, handle: Command, item: dict) -> None:
        expected = discovery_arguments(handle.host_args or ())
        def require(condition, message):
            if not condition:
                raise BenchError("discovery: " + message)
        def number(value, low=0, high=0xFFFFFFFFFFFFFFFF):
            return type(value) is int and low <= value <= high
        action = {"begin": 0, "cancel": 1, "restore": 2, "finish": 3, "inspect": -1}[expected["action"]]
        if item.get("profile") == "unknown":
            require(item["ok"] is False and item.get("result") in ("unsupported_profile", "ambiguous_profile") and
                    "action" not in item and "scan" not in item and
                    any(token in ("manufacturer", "profile") for token in handle.host_args or ()),
                    "unknown profile lacks a selector refusal")
            return
        if "action" not in item and not item["ok"]:
            require("scan" not in item, "grammar refusal publishes unattributed scan state")
            if action == 0 and item.get("result") != "output_capacity":
                require(item.get("profile") == expected["profile"], "refusal names a different profile")
            return  # Explicit unavailable/grammar refusal has no invented scan state.
        require(type(item.get("action")) is int and item["action"] == action, "action correlation differs")
        scan = item.get("scan")
        if scan is None:
            require(not item["ok"] or action == -1, "successful action lacks retained context")
            return
        require(isinstance(scan, dict), "context is invalid")
        require(all(number(scan.get(k)) for k in ("operation_id", "phase", "outcome", "requests", "count", "tuple_index", "address",
                                                 "started_us", "deadline_us", "finished_us", "original_serial_generation")), "progress fields invalid")
        require(scan["phase"] <= 6 and scan["outcome"] <= 9 and scan["operation_id"] <= 0xFFFFFFFF,
                "unknown phase/outcome or operation ID")
        require(all(type(scan.get(k)) is bool for k in ("owned", "restored", "released", "cancel_requested")), "state flags invalid")
        if scan["phase"] == 0:
            require(scan["operation_id"] == scan["requests"] == scan["count"] == 0 and not scan["owned"], "empty state carries operations")
            require(action == -1 or not item["ok"], "successful scan command lacks an admitted operation")
            if action == 0:
                require(item.get("profile") == expected["profile"], "empty scan refusal names a different profile")
            return
        profile = item.get("profile")
        require(profile in ("ess_rs", lc57.PROFILE, tl57.PROFILE), "unknown admitted scan profile")
        lc_scan, tl_scan = profile == lc57.PROFILE, profile == tl57.PROFILE
        if action == 0 and item["ok"]:
            require(profile == expected["profile"], "accepted profile differs from requested candidate")
        require(scan["operation_id"] > 0 and scan["deadline_us"] > scan["started_us"], "missing immutable deadline/correlation")
        target = scan.get("original_target")
        require(isinstance(target, list) and len(target) == 3 and number(target[0], 1, 0xFFFFFFFF) and
                number(target[1], 1, 247) and number(target[2], 1, 0xFFFFFFFF), "original binding invalid")
        original = scan.get("original_tuple")
        def tuple_valid(value):
            return (isinstance(value, dict) and type(value.get("baud")) is int and value["baud"] in HOST_BAUDS
                    and value.get("format") in HOST_FORMATS)
        require(tuple_valid(original) and scan["original_serial_generation"] > 0, "original host evidence invalid")
        settings = scan.get("settings")
        require(isinstance(settings, dict) and number(settings.get("first"), 1, 247) and number(settings.get("last"), settings["first"], 247), "address range invalid")
        require(number(settings.get("query_ms"), 1, 5000) and number(settings.get("overall_ms"), 1, 60000) and
                number(settings.get("request_limit"), 1, 256) and number(settings.get("result_limit"), 1, 8) and
                type(settings.get("identity")) is bool and type(settings.get("past_silent")) is bool, "budgets invalid")
        tuples = settings.get("tuples")
        require(isinstance(tuples, list) and 1 <= len(tuples) <= 4 and all(tuple_valid(t) for t in tuples) and
                len({(t["baud"], t["format"]) for t in tuples}) == len(tuples), "tuple candidates invalid")
        if lc_scan:
            require(not settings["identity"] and scan["phase"] != 2 and
                    all(t["baud"] in lc57.SCAN_BAUDS and t["format"] == "8N1" for t in tuples), "unreviewed LC57BK query plan")
        if tl_scan:
            require(not settings["identity"] and scan["phase"] != 2 and
                    all(t["baud"] in tl57.PROBE_BAUDS and t["format"] in tl57.PROBE_FORMATS for t in tuples),
                    "unreviewed TL57 query plan")
        require(scan["deadline_us"] - scan["started_us"] == settings["overall_ms"] * 1000, "overall deadline differs from budget")
        if action == 0 and item["ok"]:
            for key, field in (("first", "first"), ("last", "last"), ("query-ms", "query_ms"), ("overall-ms", "overall_ms"), ("requests", "request_limit"), ("results", "result_limit")):
                require(key not in expected or settings[field] == expected[key], "accepted candidate/budget differs")
            require(settings["identity"] == expected["identity"] and settings["past_silent"] == expected["past_silent"] and
                    (not expected["tuples"] or tuples == expected["tuples"]), "accepted tuple/refinement/past-silent differs")
        require(scan["requests"] <= settings["request_limit"] and scan["count"] <= settings["result_limit"] and
                scan["count"] <= scan["requests"] and scan["tuple_index"] <= len(tuples), "count exceeds retained budgets")
        require(scan.get("evidence_columns") == DISCOVERY_EVIDENCE_COLUMNS, "wire columns differ")
        # Past-silent record (wired bench 19): silence beside the findings, settles
        # counted as requests, and the explicit operator boundary before restoration.
        silent = scan.get("silent")
        require(isinstance(silent, list) and all(number(a, settings["first"], settings["last"]) for a in silent) and
                silent == sorted(set(silent)) and scan.get("silent_count") == len(silent), "silent record invalid")
        require(number(scan.get("settles"), 0, 255) and number(scan.get("late_bytes"), 0, 65535) and
                scan.get("settle") in DISCOVERY_SETTLES and
                all(type(scan.get(k)) is bool for k in ("boundary_required", "boundary_crossed")), "settle record invalid")
        if not settings["past_silent"]:
            require(not silent and scan["settles"] == 0 and scan["late_bytes"] == 0 and scan["settle"] == "none" and
                    not scan["boundary_required"] and not scan["boundary_crossed"], "default scan carries past-silent state")
        else:
            require(len(tuples) == 1 and scan["settles"] <= len(silent), "past-silent tuple or settle count invalid")
            require(scan["boundary_required"] == bool(silent) and (scan["boundary_required"] or not scan["boundary_crossed"]),
                    "silence without the explicit boundary")
            if scan["phase"] == 5:
                require(not silent or scan["boundary_crossed"], "silent scan restored without the operator boundary")
        findings = scan.get("findings")
        require(isinstance(findings, list) and len(findings) == scan["count"], "retained findings count differs")
        ids = set()
        def evidence(row, count, *, unused=False, first=0, maximum=37):
            require(isinstance(row, list) and len(row) == len(DISCOVERY_EVIDENCE_COLUMNS), "wire evidence shape invalid")
            e = dict(zip(DISCOVERY_EVIDENCE_COLUMNS, row))
            require(all(number(e[k]) for k in ("first", "count", "event", "received_length", "attempted_us", "earliest_us", "latest_us", "delivered_us", "tx_accepted", "frame_error")) and
                    all(type(e[k]) is bool for k in ("qualified", "execution_unknown")) and
                    type(e["transport_detail"]) is int and type(e["detail"]) is int and isinstance(e["status"], str), "wire evidence fields invalid")
            require(e["event"] <= 3 and e["tx_accepted"] <= 8 and isinstance(e["raw_hex"], str) and
                    re.fullmatch(r"(?:[0-9a-fA-F]{2}){0,37}", e["raw_hex"]) is not None, "wire bounds invalid")
            raw = bytes.fromhex(e["raw_hex"])
            require(len(raw) == min(e["received_length"], maximum), "copied prefix length differs")
            if unused:
                require(row == [0,0,0,"",0,False,0,0,0,0,0,0,False,"OK",0,0],
                        "pending/unattempted identity carries settled evidence")
            else:
                require(e["first"] == first and e["count"] == count, "query uses unreviewed register window")
                require(e["attempted_us"] <= e["delivered_us"], "service precedes attempt")
                if e["qualified"]:
                    require(e["event"] == 0 and e["attempted_us"] <= e["earliest_us"] <= e["latest_us"] <= e["delivered_us"], "closure bounds invalid")
                else:
                    require(e["earliest_us"] == e["latest_us"] == 0, "unqualified event invents closure bounds")
                if e["event"] != 0:
                    require((e["status"],e["detail"],e["frame_error"]) == ("ILLEGAL_VALUE",{1:11,2:12,3:10}[e["event"]],0),
                            "local event status differs from public read failure")
            return e, raw
        for f in findings:
            require(isinstance(f, dict) and f.get("profile") == profile and f.get("collision_excluded") is False, "unreviewed profile or uniqueness claim")
            endpoint = f.get("target")
            require(isinstance(endpoint, list) and len(endpoint) == 3 and number(endpoint[0], 1, 0xFFFFFFFF) and endpoint[0] == endpoint[1] and endpoint[2] == target[2] and
                    number(endpoint[1], settings["first"], settings["last"]), "finding binding outside candidate set")
            op = f.get("operation_id")
            require(number(op, 1, 0xFFFFFFFF) and op not in ids, "attempt correlation reused")
            ids.add(op)
            serial = f.get("serial")
            require(isinstance(serial, list) and len(serial) == 5 and serial[0] is True and number(serial[1], 1, 115200) and type(serial[2]) is int and serial[2] == 8 and
                    number(serial[3], 1, 3) and number(serial[4], 1, 2), "actual host tuple invalid")
            fmt = "8N2" if serial[3:] == [1, 2] else {1: "8N1", 2: "8E1", 3: "8O1"}.get(serial[3]) if serial[4] == 1 else None
            require(dict(baud=serial[1], format=fmt) in tuples, "finding tuple outside candidate set")
            first = 0x10 if lc_scan else tl57.PROBE_FIRST if tl_scan else 0
            prefix = bytes((endpoint[1], 3, 0, first, 0, 1))
            require(isinstance(f.get("tx_hex"), str) and f["tx_hex"].lower() == (prefix + wire_crc(prefix).to_bytes(2, "little")).hex(), "emitted query differs from public minimal probe")
            require(number(f.get("started_us"), scan["started_us"], scan["deadline_us"]) and
                    number(f.get("deadline_us"), f["started_us"] + 1, scan["deadline_us"]), "attempt deadline outside scan")
            if lc_scan or tl_scan:
                require(f["deadline_us"] == min(scan["deadline_us"], f["started_us"] + 1000 * settings["query_ms"]),
                        "Lichuan attempt deadline differs from admission budget")
                e, raw = evidence(f.get("probe"), 1, first=first, maximum=7)
                (lc57 if lc_scan else tl57).check_scan_finding(f, e, raw)
                continue
            require(number(f.get("outcome"), 1, 9) and number(f.get("confidence"), 0, 2) and type(f.get("raw_model_known")) is bool and number(f.get("raw_model"), 0, 65535), "probe outcome invalid")
            e, raw = evidence(f.get("probe"), 1)
            require(e["attempted_us"] == f["started_us"], "probe request/evidence correlation differs")
            if f["outcome"] in (1, 2):
                require(e["event"] == 0 and e["qualified"] and e["tx_accepted"] == 8 and
                        e["latest_us"] <= f["deadline_us"] and wire_crc(raw) == 0, "responder lacks checked on-time frame")
            if e["event"] == 0 and e["qualified"] and e["latest_us"] <= f["deadline_us"]:
                status, detail, frame_error = _reply_status(raw, e["received_length"], endpoint[1], 3, 7)
                require((e["status"], e["detail"], e["frame_error"]) == (status, detail, frame_error), "checked wire failure/status differs")
                expected_outcome = 1 if status == "OK" else 2 if status == "EXCEPTION" else 4 if frame_error == 3 else 3
                require(f["outcome"] == expected_outcome, "checked mismatch/malformed classification differs")
            elif e["event"] == 0:
                detail = 10 if e["qualified"] else 13
                require((e["status"],e["detail"],e["frame_error"]) == ("ILLEGAL_VALUE",detail,0) and
                        f["outcome"] == (7 if e["qualified"] else 9), "late/unqualified probe classification differs")
            elif e["event"] == 1:
                # ProbeApp maps only Rtu::Reason::NO_RESPONSE (2) to this
                # transport outcome. A partial reply or TX is never silence.
                require((f["outcome"] == 5) == (e["transport_detail"] == 2),
                        "no-response transport reason differs")
                if f["outcome"] == 5:
                    require(e["tx_accepted"] == 8 and not raw, "no response with partial TX or received bytes")
            elif e["event"] == 2:
                require(f["outcome"] == 6, "cancelled probe classification differs")
            elif e["event"] == 3:
                require(e["delivered_us"] >= f["deadline_us"] and f["outcome"] == (7 if raw else 5),
                        "deadline probe classification differs")
            if f["outcome"] == 1:
                require(len(raw) == 7 and raw[:3] == bytes((endpoint[1], 3, 2)) and e["status"] == "OK" and
                        f["confidence"] == 2 and f["raw_model_known"] and f["raw_model"] == int.from_bytes(raw[3:5], "big"), "model evidence differs")
            elif f["outcome"] == 2:
                require(len(raw) == 5 and raw[:2] == bytes((endpoint[1], 0x83)) and e["status"] == "EXCEPTION" and
                        e["detail"] == raw[2] and f["confidence"] == 1 and not f["raw_model_known"], "checked exception differs")
            else:
                require(f["confidence"] == 0 and not f["raw_model_known"], "failed probe claims responsiveness")
            require(all(type(f.get(k)) is bool for k in ("identity_attempted", "identity_known", "identity_ambiguous")), "identity flags invalid")
            values = f.get("identity")
            require(isinstance(values, list) and len(values) == 4 and all(number(v, 0, 65535) for v in values), "identity values invalid")
            identity_row = f.get("identity_evidence")
            pending_identity = (f["identity_attempted"] and not f["identity_known"] and isinstance(identity_row, list) and
                                len(identity_row) == 16 and identity_row[1] == identity_row[4] == 0)
            ie, iraw = evidence(identity_row, 4, unused=not f["identity_attempted"] or pending_identity)
            if pending_identity:
                require(scan["phase"] == 2 and f is findings[-1], "pending refinement outside active identity phase")
            if f["identity_attempted"]:
                require(settings["identity"] and f["outcome"] == 1, "identity refinement lacks successful probe")
                admission=f.get("identity_admission")
                require(isinstance(admission,list) and len(admission)==2 and number(admission[0], op + 1, 0xFFFFFFFF) and admission[0] not in ids and
                        number(admission[1], f["started_us"] + 1, scan["deadline_us"]), "identity correlation/deadline invalid")
                ids.add(admission[0])
                if not pending_identity:
                    require(admission[1] == min(scan["deadline_us"], ie["attempted_us"] + settings["query_ms"] * 1000), "identity immutable deadline differs from preparation")
                    if ie["event"] == 0:
                        require((ie["status"],ie["detail"],ie["frame_error"]) ==
                                _reply_status(iraw,ie["received_length"],endpoint[1],3,13),
                                "identity codec evidence differs from retained RX")
                    elif ie["event"] == 3:
                        require(ie["delivered_us"] >= admission[1], "identity deadline event precedes deadline")
                    known = ie["event"] == 0 and ie["qualified"] and ie["status"] == "OK" and ie["latest_us"] <= admission[1]
                    require(f["identity_known"] == known, "identity success classification differs from checked closure")
            else:
                require(f.get("identity_admission") == [0,0], "unattempted identity has admission correlation")
            if f["identity_known"]:
                require(f["identity_attempted"] and ie["event"] == 0 and ie["qualified"] and ie["status"] == "OK" and
                        len(iraw) == 13 and iraw[:3] == bytes((endpoint[1], 3, 8)) and wire_crc(iraw) == 0 and
                        values == [int.from_bytes(iraw[i:i+2], "big") for i in range(3, 11, 2)] and
                        f["identity_ambiguous"] == (values[0] != f["raw_model"] or values[2] != endpoint[1]), "identity evidence or mismatch ambiguity differs")
                require(ie["attempted_us"] < scan["deadline_us"] and ie["latest_us"] <= f["identity_admission"][1] and ie["tx_accepted"] == 8,
                        "identity closure exceeds its immutable query/scan deadline")
            else:
                require(values == [0, 0, 0, 0] and not f["identity_ambiguous"], "failed/unattempted refinement publishes identity")
        require(scan["requests"] >= len(findings) + sum(f.get("identity_attempted", False) for f in findings) + len(silent) + scan["settles"],
                "identity attempts, silent probes and settles exceed admitted request budget")
        require(not {f["target"][1] for f in findings} & set(silent), "an address is both silent and a finding")
        if scan["phase"] == 5:
            require(scan["outcome"] != 0 and not scan["owned"] and scan["restored"] and scan["finished_us"] >= scan["started_us"], "terminal scan lacks restoration")
        if scan["phase"] == 4:
            require(scan["owned"] and not scan["restored"], "interlock lost ownership")
        if scan["released"]:
            require(scan["phase"] == 5, "released unfinished scan")
        old = self.discovery
        if old and old["operation_id"] == scan["operation_id"]:
            require(self.discovery_profile == profile, "admitted scan profile changed")
            for key in ("started_us", "deadline_us", "settings", "original_target", "original_tuple", "original_serial_generation"):
                require(scan[key] == old[key], "retained immutable scan context changed")
            require(scan["requests"] >= old["requests"] and scan["count"] >= old["count"] and
                    set(old["silent"]) <= set(scan["silent"]) and scan["settles"] >= old["settles"], "partial progress disappeared")
            for before, after in zip(old["findings"], findings):
                if lc_scan or tl_scan:
                    require(before == after, "retained Lichuan attempt evidence changed")
                    continue
                for key in ("profile", "target", "operation_id", "serial", "tx_hex", "started_us", "deadline_us", "outcome", "confidence", "raw_model_known", "raw_model", "probe"):
                    require(before[key] == after[key], "retained attempt evidence changed")
                if before["identity_attempted"]:
                    require(after["identity_attempted"], "identity attempt disappeared")
                    require(before["identity_admission"] == after["identity_admission"],
                            "retained identity correlation changed")
                    if before["identity_evidence"][1]:
                        require(before == after, "settled identity evidence changed")
        elif old and item["ok"]:
            require(action == 0 and old["released"] and scan["operation_id"] > old["operation_id"], "new scan replaced retained findings")
        self.discovery = json.loads(json.dumps(scan))
        self.discovery_profile = profile
        # The scan owns host reconfiguration and restoration; its historical
        # original generation is not the restored adapter's current generation.
        # Until an explicit host query refreshes that evidence, do not carry a
        # prior generation into admission checks for the next ordinary request.
        self.serial = None

    def _complete(self, handle: Command, item: dict) -> None:
        # The deadline bounds the reply's arrival, checked in _dispatch. Host
        # time spent recording evidence after arrival does not make an in-time
        # reply late (soak of 14 December 2026: a 22 ms reply failed after a
        # host stall of 5 s or more inside the evidence write).
        if handle.command == "load" and item["ok"]:
            check_load_reply(item, handle.load)
        if handle.command == "memory" and item["ok"]:
            if item.get("valid") is not True:
                raise BenchError("memory measurements are unavailable")
            check_counts(item, MEMORY_FIELDS, "memory")
        if handle.command in ("status", "health") and item["ok"]:
            self._check_cached_state(item)
        if handle.command in ("axis", "prepare") and (item["ok"] or "code" in item):
            self._check_axis(item, handle.command == "prepare")
        if handle.command == "host":
            self._check_host(handle, item)
        if handle.command == "communication":
            self._check_communication(handle, item)
        if handle.command == "persistence":
            self._check_persistence(handle, item)
        if handle.command in COMMISSIONING_ROUTES:
            self._check_commissioning(handle, item)
        if handle.command == "debug":
            self._check_debug(handle, item)
        if handle.command == "motion-profile":
            self._check_motion_profile(handle, item)
        if handle.command in PARAMETER_WRITE_COMMANDS:
            self._check_parameter_write(handle, item)
        if handle.command == "velocity-limits":
            self._check_velocity_limits(handle, item)
        if handle.command == "position-limits":
            self._check_position_limits(handle, item)
        if handle.command == "tuning-candidates":
            self._check_tuning_candidates(handle, item)
        if handle.command in INPUT_START_COMMANDS:
            self._check_input_start(handle, item)
        if handle.command == "useaddr":
            self._check_useaddr(handle, item)
        if handle.command == "wiring":
            self._check_wiring(handle, item)
        if handle.command == "bench":
            self._check_bench(handle, item)
        if handle.command in GROUP_START_SPEED:
            self._check_group_start_speed(handle, item)
        if handle.command in GROUP_LOCAL:
            self._check_group_view(handle, item)
            if item["ok"]:
                self.group_addresses = [m["address"] for m in item["members"]]
                self.group_context = (item["declaration"], item["binding_generation"])
                self.group_plan = json.loads(json.dumps(item.get("plan")))
        if handle.command == "group-axis":
            if item["ok"]:
                requested = group_arguments(handle.command, handle.host_args or ())
                self._check_axis(item, requested["prepare"])
                if item["address"] != requested["address"]:
                    raise BenchError("member axis reply names another member")
                if (handle.host_args or ())[1:] != ("config",) and not requested["prepare"]:
                    self.group_plan = None
            else:
                self._check_group_view(handle, item)
        if item["ok"] and handle.command in ("useaddr", "recover", "group-set", "host"):
            self.group_plan = None
            self.group_addresses = None
            self.group_context = None
        if handle.command == "motion-profile-start-speed-relation":
            self._check_start_speed_install(handle, item)
        elif handle.command in QUALIFICATION_ROUTES:
            self._check_qualification(item)
        if handle.command in IO_QUALIFICATION_ROUTES:
            self._check_io_qualification(handle, item)
        if handle.command == "position-clear-qualification":
            self._check_position_clear_qualification(item)
        if handle.command == "profile-list" and item["ok"]:
            expected = dict(manufacturer="stepperonline", manufacturer_name="STEPPERONLINE", profile="ess_rs", name="ESS-RS",
                            probe=True, identity=True, nonchanging=True, exact_model=False, firmware=False,
                            minimum_address=1, maximum_address=247, probe_first=0, probe_count=1, identity_first=0, identity_count=4)
            legacy = [expected]
            expected = dict(expected, compiled=True, qualified_release_subset=True, probe_hardware_tested=True)
            candidate = dict(expected, manufacturer="lichuan", manufacturer_name="Lichuan", profile=lc57.PROFILE,
                             name="LC57BK-R/RC RS485", identity=False, probe_first=16, identity_count=0,
                             qualified_release_subset=False, probe_hardware_tested=False)
            tl = dict(candidate, profile=tl57.PROFILE, name="TL57-R RS485", probe_first=1)
            if item.get("bus_traffic") is not False or item.get("profiles") not in (legacy, [expected, candidate], [expected, candidate, tl]):
                raise BenchError("local discovery inventory differs from implemented profile capabilities")
        if handle.command == "discover":
            self._check_discovery(handle, item)
            if (item["ok"] and item.get("action") == 0 and isinstance(item.get("scan"), dict) and
                    item["scan"].get("settings", {}).get("past_silent")):
                for earlier, original in list(self.operations.items()):  # Settles need the recovery slot.
                    if original.command == "recover" and original.terminal is not None:
                        original.released = True
                        del self.operations[earlier]
        if handle.command in ("status", "config") and item["ok"]:
            self._check_host_serial(item, handle.serial)
            if handle.command == "config" and handle.serial is not None and handle.serial["known"]:
                if item.get("baud") != handle.serial["baud"] or item.get("format") != handle.serial["format"]:
                    raise BenchError("config differs from current host tuple")
        if handle.command == "monitor" and item["ok"]:
            if type(item.get("enabled")) is not bool:
                raise BenchError("monitor enabled state is invalid")
            check_counts(item, ("interval_ms", "count", "remaining", "operation_id", "next_due_us", "admitted", "rejected", "cancelled"), "monitor")
            if item["remaining"] > item["count"] or item["count"] > 1000 or (item["enabled"] and not 100 <= item["interval_ms"] <= 60000):
                raise BenchError("monitor finite budget is inconsistent")
        if handle.command == "status" and item["ok"]:
            if "tl57_probe" in item:
                tl57.check_cached_probe(item["tl57_probe"])
            if "lc57_probe" in item:
                lc57.check_cached_probe(item["lc57_probe"])
            uptime = item.get("uptime_ms")
            if type(uptime) is not int or not 0 <= uptime <= 0xFFFFFFFFFFFFFFFF:
                raise BenchError("status lacks a valid monotonic uptime")
            if self.uptime_ms is not None and uptime < self.uptime_ms:
                raise BenchError("device uptime regressed; possible reset")
            self.uptime_ms = uptime
        if handle.command == "release" and item["ok"]:
            original = self.operations.get(handle.operation_id)
            if original is not None:
                if original.terminal is None:
                    raise BenchError("release succeeded before operation terminal")
                original.released = True
                del self.operations[handle.operation_id]
        handle.terminal = item
        self.emit("complete", id=handle.id, command=handle.command,
                  operation_id=handle.operation_id,
                  duration_s=round(self.clock() - handle.started, 6), ok=item["ok"])

    def _check_operation_payload(self, item: dict, original: Command | None, *, pending: bool = False) -> None:
        """Check the complete kind combination before selecting one payload validator.

        Live terminals and inspected results use the same closed classification.
        A retained request supplies expectations; only unknown historical results
        may derive them from the checked kind. Pending inspections have no terminal
        payload, but must satisfy the same kind and original-command correlation.
        """
        if original is not None and original.command in FAMILY_READS:
            family, _ = FAMILY_READS[original.command]
            if (item.get("address") != original.address or item.get("read_kind") != original.host_args[0]
                    or any(key in item for key in ("position_kind", "action_word", "action_kind", "home_kind",
                                                   "velocity_kind", "jog_rpm", "settings_kind", "path_kind"))):
                raise BenchError("profile read differs from its accepted request")
            family.check_read(item, pending)
            return
        if item.get("profile") == tl57.PROFILE:
            if "jog_rpm" in item:
                if original is not None or any(k in item for k in ("position_kind", "action_word", "read_kind", "path_kind",
                                                                   "settings_kind", "home_kind")):
                    raise BenchError("TL57 JOG result belongs to another operation")
                tl57.check_jog(item, pending)
                return
            if "home_kind" in item:
                if original is not None or any(k in item for k in ("position_kind", "action_word", "read_kind", "path_kind",
                                                                   "settings_kind")):
                    raise BenchError("TL57 home result belongs to another operation")
                tl57.check_home(item, pending)
                return
            if "path_kind" in item or "settings_kind" in item:
                if original is not None or any(k in item for k in ("position_kind", "action_word", "read_kind")):
                    raise BenchError("TL57 settings result belongs to another operation")
                tl57.check_path(item, pending)
                return
            if "position_kind" in item:
                if original is not None or "read_kind" in item or "action_word" in item:
                    raise BenchError("TL57 move result belongs to another operation")
                tl57.check_move(item, pending)
                return
            if "action_word" in item:
                if original is not None or "read_kind" in item:
                    raise BenchError("TL57 action result belongs to another operation")
                tl57.check_action(item, pending)
                return
            if "read_kind" in item:
                if original is not None:
                    raise BenchError("TL57 read result belongs to another operation")
                tl57.check_read(item, pending)
                return
            if original is not None and original.command != tl57.COMMAND:
                raise BenchError("TL57 result belongs to another operation")
            tl57.check_probe(item, original.address if original else None, pending)
            return
        if item.get("profile") == lc57.PROFILE:
            kinds = [key for key in ("velocity_kind", "position_kind", "settings_kind", "home_kind", "action_kind", "read_kind") if key in item]
            if len(kinds) > 1 or (kinds and original is not None):
                raise BenchError("LC57BK result does not match the retained operation kind")
            if kinds == ["velocity_kind"]:
                lc57.check_velocity(item, pending)
            elif kinds == ["position_kind"]:
                lc57.check_position(item, pending)
            elif kinds == ["home_kind"]:
                lc57.check_home(item, pending)
            elif kinds == ["settings_kind"]:
                lc57.check_settings(item, pending)
            elif kinds == ["action_kind"]:
                lc57.check_action(item, pending)
            elif kinds == ["read_kind"]:
                lc57.check_read(item, pending)
            else:
                lc57.check_probe(item, original.address if original else None, pending)
            return
        pair = item.get("target_pair", False)
        if type(pair) is not bool or (original is not None and pair != (original.command == "target-pair")):
            raise BenchError("target-pair result kind differs from retained operation")
        if pair:
            self._check_target_pair(item, original, pending=pending)
            return
        candidate = item.get("profile_stage", False)
        if type(candidate) is not bool or (original is not None and candidate != (original.command == "motion-profile-stage")):
            raise BenchError("result candidate kind differs from retained operation")
        if candidate:
            self._check_profile_stage(item, original, pending=pending)
            return
        if any(key in item for key in ("replaced_operation_id", "stop_escalation")) and item.get("action_kind") != "stop":
            raise BenchError("ordinary stop retention metadata on another operation kind")
        if "group_kind" in item or (original is not None and original.command in GROUP_OPERATIONS):
            self._check_group(item, original, pending=pending)
            return
        recovery = item.get("recovery", False)
        capture_read = item.get("capture_read", False)
        experiment_read = item.get("experiment_read", False)
        if (type(experiment_read) is not bool or
                (experiment_read and (capture_read or recovery or item.get("read_kind") is not None or
                    item.get("action_kind") is not None or item.get("move_kind") is not None)) or
                (original is not None and experiment_read != (original.command == "experiment-read"))):
            raise BenchError("result experiment-read kind does not match retained operation")
        exception_read = item.get("exception_read", False)
        if (type(exception_read) is not bool or
                (exception_read and (capture_read or experiment_read or recovery or item.get("read_kind") is not None or
                    item.get("action_kind") is not None or item.get("move_kind") is not None or
                    item.get("request") not in _evidence.EXCEPTION_READS)) or
                (original is not None and exception_read != (original.command == "read-exception"))):
            raise BenchError("result read-exception kind does not match retained operation")
        read_kind = item.get("read_kind")
        action_kind = item.get("action_kind")
        move_kind = item.get("move_kind")
        position_interrupt = item.get("position_interrupt", False)
        velocity = item.get("velocity", False)
        driver = item.get("driver", False)
        home = item.get("home", False)
        if (type(position_interrupt) is not bool or
                (position_interrupt and (move_kind not in ("relative", "absolute") or home or driver or velocity or
                    action_kind is not None or recovery or capture_read or read_kind is not None)) or
                (original is not None and position_interrupt != (original.command == "position-interrupt"))):
            raise BenchError("result position interruption kind does not match retained operation")
        if (type(home) is not bool or
                (home and (driver or velocity or move_kind is not None or action_kind is not None
                           or recovery or capture_read or read_kind is not None)) or
                (original is not None and home != (original.command == "home"))):
            raise BenchError("result home kind does not match retained operation")
        if (type(driver) is not bool or
                (driver and (velocity or move_kind is not None or action_kind is not None
                             or recovery or capture_read or read_kind is not None)) or
                (original is not None and driver != (original.command in ("driver", "io", "segment", "control", "tuning", "motion-profile-start-speed", "home-auxiliary")))):
            raise BenchError("result driver kind does not match retained operation")
        if (type(velocity) is not bool or
                (velocity and (move_kind is not None or action_kind is not None
                               or recovery or capture_read or read_kind is not None)) or
                (original is not None and velocity != (original.command == "velocity"))):
            raise BenchError("result velocity kind does not match retained operation")
        stop_policy = item.get("stop_policy")
        if action_kind == "stop":
            retention = self._check_stop_retention(item, stop_policy)
            if original is not None and retention != original.stop_retention:
                raise BenchError("stop retention metadata changed after admission")
        if (move_kind is not None and (type(move_kind) is not str or "move-" + move_kind not in MOVE_COMMANDS)) or (
                move_kind is not None and (action_kind is not None or recovery or capture_read or read_kind is not None)) or (
                original is not None and not position_interrupt and
                move_kind != (original.command[5:] if original.command in MOVE_COMMANDS else None)):
            raise BenchError("result move kind does not match retained operation")
        if (action_kind is not None and action_kind not in ACTION_KINDS.values()) or (
                action_kind == "stop" and stop_policy not in ("normal", "fast")) or (
                velocity and pending and stop_policy is not None) or (
                action_kind != "stop" and not velocity and stop_policy is not None) or (
                action_kind is not None and (recovery or capture_read or read_kind is not None)) or (
                original is not None and action_kind != ACTION_KINDS.get(original.command)) or (
                not velocity and stop_policy != (original.stop_policy if original else stop_policy)):
            raise BenchError("result action kind or policy does not match retained operation")
        if (type(recovery) is not bool or
                type(capture_read) is not bool or (recovery and capture_read) or
                (read_kind is not None and (type(read_kind) is not str or read_kind not in TYPED_WINDOWS)) or
                (read_kind is not None and (recovery or capture_read)) or
                (original is not None and (recovery != (original.command == "recover") or
                 capture_read != (original.command == "capture-read") or
                 read_kind != TYPED_READS.get(original.command)))):
            raise BenchError("result kind does not match retained operation")
        original_interrupt_id = (position_interrupt_arguments(original.host_args)
            if position_interrupt and original is not None and original.host_args is not None else None)
        if position_interrupt or (move_kind is not None and "relation" in item):
            _evidence.check_move_relation(item, original_interrupt_id, replacement=position_interrupt)
        elif "relation" in item:
            raise BenchError("move relation appears on an unrelated operation family")
        if pending:
            if position_interrupt and item.keys() - {
                    "type", "profile", "id", "command", "command_id", "operation_id", "ok", "result", "host_serial",
                    "recovery", "capture_read", "experiment_read", "exception_read", "read_kind", "action_kind", "stop_policy", "move_kind",
                    "velocity", "driver", "home", "position_interrupt", "relation"}:
                raise BenchError("pending position interruption contains terminal evidence")
            if action_kind == "stop" or velocity:
                _evidence.check_stop_recovery(item)
            return

        # Every discriminator has now been checked, including inactive flags.
        # Prefer the original request over claimed expectations in the payload.
        address = original.address if original else None
        if home:
            self._check_home(item, address, original.home_args if original else None)
        elif driver:
            expected_group = None
            if original is not None:
                if original.command == "driver":
                    expected_group = "drive"
                elif original.command == "control":
                    expected_group = "control_settings"
                elif original.command == "motion-profile-start-speed":
                    expected_group = "position_start_speed"
                elif original.command == "home-auxiliary":
                    expected_group = "homing_auxiliary"
                else:
                    expected_group = original.command  # io, segment or tuning
            arguments = original.host_args if original and original.command in ("motion-profile-start-speed", "home-auxiliary") else original.driver_args if original else None
            self._check_driver(item, address, arguments, expected_group)
        elif velocity:
            self._check_velocity(item, address, original.velocity_args if original else None)
        elif position_interrupt:
            self._check_position_interrupt(item, address, original_interrupt_id)
        elif move_kind is not None:
            kind = original.command[5:] if original else move_kind
            self._check_move(item, address, original.move_args if original else None, kind)
        elif action_kind is not None:
            action_command = original.command if original else next(
                name for name, kind in ACTION_KINDS.items() if kind == action_kind)
            self._check_action(item, action_command, address, original.stop_policy if original else stop_policy)
        elif recovery:
            self._check_recovery(item)
        elif capture_read:
            self._check_capture_read(item, address)
        elif experiment_read:
            self._check_experiment_read(item, address)
        elif exception_read:
            self._check_exception_read(item, address, int(original.host_args[0]) if original else None)
        elif read_kind is not None:
            kind = TYPED_READS[original.command] if original else read_kind
            self._check_typed_read(item, kind, address)
        else:
            # Probe has no positive kind flag. Without the original request,
            # require its identifying window even on failure; absent flags alone
            # must not turn another family's failed terminal into a raw probe.
            if original is None and (
                    type(item.get("register_start")) is not int or item["register_start"] != 0 or
                    type(item.get("register_count")) is not int or item["register_count"] != 1):
                raise BenchError("result probe kind lacks its identifying register window")
            self._check_probe(item, address)

    def _dispatch(self, item: dict) -> None:
        if item.get("type") == "traffic":
            self._check_traffic(item)
            return
        if self._take_inherited(item):
            return
        request_id = item.get("id")
        handle = self.pending.get(request_id) if type(request_id) is int else None
        allowed = {"ess_rs"}
        if handle and handle.command in FAMILY_READS:
            allowed = {FAMILY_READS[handle.command][0].PROFILE}
        elif handle and handle.command == tl57.COMMAND:
            allowed = {tl57.PROFILE}
        elif handle and handle.command == lc57.COMMAND:
            allowed = {lc57.PROFILE}
        elif handle and handle.command == "discover":
            allowed.update((lc57.PROFILE, tl57.PROFILE, "unknown"))  # The scan validator also checks selector refusals.
        elif handle and handle.command in ("result", "cancel", "release"):
            original = self.operations.get(handle.operation_id)
            if original is None:
                allowed.update((lc57.PROFILE, tl57.PROFILE))  # A previous session or ordinary application may own this record.
            elif original.command in FAMILY_READS:
                allowed = {FAMILY_READS[original.command][0].PROFILE}
            elif original.command == tl57.COMMAND:
                allowed = {tl57.PROFILE}
            elif original.command == lc57.COMMAND:
                allowed = {lc57.PROFILE}
        if (handle is None or item.get("command") != handle.command
                or item.get("profile") not in allowed or type(item.get("ok")) is not bool):
            raise BenchError("unsolicited reply ID, command, profile or result does not match request")
        if handle.terminal is not None:
            raise BenchError("duplicate or unsolicited terminal response")
        # Judge arrival by the read that delivered the line. Recording earlier
        # lines can block on disk I/O (14 December 2026: up to 4.7 s during
        # parallel builds); that host time does not make the reply late.
        if (self.clock() if self.last_input is None else self.last_input) >= handle.deadline:
            self._deadline_expired(handle, "reply")
        self.emit("reply", response=item)
        if handle.command in TERMINAL_TYPES:
            if item.get("type") == "reply" and not handle.accepted:
                if not item["ok"]:
                    self._check_admission_refusal(handle, item)
                    self._complete(handle, item)
                    return
                if item.get("result") != "accepted":
                    raise BenchError(f"{handle.command} acceptance is not explicit")
                if handle.command in MOVE_COMMANDS and any(k in item for k in ("reason", "purpose", "read_first", "terminal")):
                    raise BenchError("move admission carries stale refusal detail")
                if handle.command in (*READ_COMMANDS, *ACTION_COMMANDS, *MOVE_COMMANDS, "velocity", "driver", "io", "segment", "control", "tuning", "home", *PROFILE_OPERATIONS, "motion-profile-start-speed", "home-auxiliary", "position-interrupt"):
                    address = item.get("address")
                    if (type(address) is not int or not 1 <= address <= 247
                            or (handle.address is not None and address != handle.address)):
                        raise BenchError("probe acceptance address does not match request")
                    handle.address = address
                if item.get("read_kind") != TYPED_READS.get(handle.command):
                    raise BenchError("typed-read acceptance kind does not match request")
                operation_id = item.get("operation_id")
                if not self._operation_id(operation_id) or operation_id <= self.last_operation_id:
                    raise BenchError("accepted operation ID is missing, reused or not monotonic")
                quota = operation_quota(handle.command)
                stop_retention = None
                replaced_stop = None
                if quota == "stop":
                    stop_retention = self._check_stop_retention(item, handle.stop_policy)
                    if stop_retention is not None:
                        replaced_id, escalation = stop_retention
                        if escalation:
                            if not any(o.command == "stop" and o.stop_policy == "normal" and
                                       o.address == handle.address for o in self.operations.values()):
                                raise BenchError("stop escalation lacks a retained same-address normal stop")
                            if any(o.command == "stop" and o.address == handle.address and
                                   o.stop_retention is not None and o.stop_retention[1] and
                                   o.terminal is None for o in self.operations.values()):
                                raise BenchError("duplicate pending stop escalation for one address")
                        if replaced_id:
                            replaced_stop = self.operations.get(replaced_id)
                            if (replaced_stop is None or replaced_stop.command != "stop" or
                                    replaced_stop.terminal is None):
                                raise BenchError("stop replaced an unknown, pending or non-stop operation")
                            old_escalation = bool(replaced_stop.stop_retention and replaced_stop.stop_retention[1])
                            if old_escalation != escalation:
                                raise BenchError("stop replacement changed its storage pool")
                        in_pool = sum(o.command == "stop" and o is not replaced_stop and
                                      bool(o.stop_retention and o.stop_retention[1]) == escalation
                                      for o in self.operations.values())
                        if in_pool >= STOP_POOL_CAPACITY:
                            raise BenchError("accepted stop exceeds its primary or escalation pool")
                elif any(key in item for key in ("replaced_operation_id", "stop_escalation")):
                    raise BenchError("ordinary stop retention metadata on another operation kind")
                if quota == "recover":  # Firmware released the delivered earlier recovery result.
                    for earlier, original in list(self.operations.items()):
                        if original.command == "recover" and original.terminal is not None:
                            original.released = True
                            del self.operations[earlier]
                if handle.command in ("group-set", "group-read-state"):  # Firmware replaced the delivered earlier one.
                    for earlier, original in list(self.operations.items()):
                        if original.command == handle.command and original.terminal is not None:
                            original.released = True
                            del self.operations[earlier]
                if quota == "group-stop":  # As the firmware: a confirmed one first, else the oldest delivered.
                    retained = [o for o in self.operations.values() if o.command == "group-stop"]
                    if len(retained) >= MAX_GROUP_STOPS:
                        done = [o for o in retained if o.terminal is not None]
                        replaced = next((o for o in done if o.terminal.get("ok")), done[0] if done else None)
                        if replaced is None:
                            raise BenchError("group stop accepted while both group stops are pending")
                        replaced.released = True
                        del self.operations[replaced.operation_id]
                if len(self.operations) - int(replaced_stop is not None) >= MAX_OPERATIONS + MAX_STOPS - 1 + MAX_GROUP_STOPS + len(PROFILE_OPERATIONS):
                    raise BenchError("accepted operation exceeds retained result limit")
                same_kind = sum(operation_quota(original.command) == quota for original in self.operations.values()) - int(replaced_stop is not None)
                stop_limit = MAX_STOPS if stop_retention is not None else LEGACY_MAX_STOPS
                if same_kind >= {"ordinary": MAX_PROBES, "stop": stop_limit, "group-stop": MAX_GROUP_STOPS}.get(quota, 1):
                    raise BenchError("accepted operation exceeds its retained result quota")
                if replaced_stop is not None:
                    replaced_stop.released = True
                    del self.operations[replaced_stop.operation_id]
                    self.emit("result_replaced", command="stop", operation_id=replaced_stop.operation_id,
                              replacement_operation_id=operation_id, stop_escalation=stop_retention[1])
                handle.stop_retention = stop_retention
                handle.operation_id = operation_id
                handle.accepted = True
                if handle.group_plan is not None:
                    self.group_plan = None
                self.operations[operation_id] = handle
                self.last_operation_id = operation_id
                return
            if item.get("type") != TERMINAL_TYPES[handle.command] or not handle.accepted:
                raise BenchError(f"{handle.command} response sequence is invalid")
            if (not self._operation_id(item.get("operation_id"))
                    or item["operation_id"] != handle.operation_id
                    or type(item.get("command_id")) is not int or item["command_id"] != handle.id):
                raise BenchError("terminal operation ID or original command ID does not match acceptance")
            self._check_host_serial(item, handle.serial)
            self._check_operation_payload(item, handle)
        else:
            if item.get("type") != "reply":
                raise BenchError("unexpected structured console event")
            if handle.command in ("result", "release", "cancel"):
                operation_id = item.get("operation_id")
                if (item["ok"] or operation_id is not None) and (
                        not self._operation_id(operation_id) or operation_id != handle.operation_id):
                    raise BenchError("host control operation ID does not match request")
                if handle.command == "result" and operation_id is not None:
                    original = self.operations.get(operation_id)
                    self._check_host_serial(item, original.serial if original else None)
                    original_id = item.get("command_id")
                    # Programmatic application submissions have no console
                    # command and retain command_id=0. A locally admitted
                    # console handle still requires its exact nonzero ID.
                    if (type(original_id) is not int or not 0 <= original_id <= 0xFFFFFFFF
                            or (original is not None and (original_id == 0 or original_id != original.id))):
                        raise BenchError("result original command ID does not match retained operation")
                    pending = item.get("result") == "pending"
                    self._check_operation_payload(item, original, pending=pending)
                    if pending:
                        if item["ok"] is not True or (item.get("profile") == "ess_rs" and type(item.get("recovery")) is not bool):
                            raise BenchError("pending result lacks a valid lifecycle")
                        if original is not None and original.terminal is not None:
                            raise BenchError("completed retained operation regressed to pending")
                    if original is not None and original.terminal is not None:
                        routing = {"type", "id", "command", "recovery"}
                        retained = {key: value for key, value in original.terminal.items() if key not in routing}
                        inspected = {key: value for key, value in item.items() if key not in routing}
                        if inspected != retained:
                            raise BenchError("result changed immutable retained terminal")
        self._complete(handle, item)

    def _consume(self, data: bytes) -> None:
        if data:
            self.last_input = self.clock()
        for raw in self._lines(data):
            item = self._decode(raw)
            traffic = item is not None and item.get("type") == "traffic"
            for handle in self.pending.values():
                if handle.terminal is None:
                    if traffic:
                        handle.traffic_bytes += len(raw) + 1
                        if handle.traffic_bytes > MAX_TRAFFIC_INPUT:
                            raise BenchError("traffic exceeds command diagnostic limit")
                    elif item is None or item.get("id") == handle.id:
                        # Interleaved checked replies belong to their own command.
                        # Unframed noise still consumes every pending budget;
                        # _dispatch independently rejects unknown/stale IDs.
                        handle.input_bytes += len(raw) + 1
                        if handle.input_bytes > MAX_INPUT:
                            raise BenchError("command response exceeds input limit")
            if item is not None:
                self._dispatch(item)

    def _check_pending(self, deadline: float) -> None:
        total = 0
        first_traffic = self.traffic_sequence
        while True:
            if self.clock() >= deadline:
                raise BenchError("command deadline expired while collecting pending diagnostics")
            self._check_deadlines()
            data = self._read()
            total += len(data)
            if total > (MAX_TRAFFIC_INPUT if self.traffic_sequence != first_traffic else MAX_INPUT):
                raise BenchError("pending diagnostics exceed input limit")
            self._consume(data)
            if not data:
                active = (any(handle.terminal is None for handle in self.pending.values())
                          or self._inherited_outstanding())
                if self._diagnostic_line_pending() and not active:
                    self.sleep(0.005)
                    continue
                if self.buffer and not active:
                    raise BenchError("incomplete pending line before command")
                return

    def begin(self, command: str, *, timeout_s: float = 3.0,
              address: int | None = None, load: tuple[int, int, int] | None = None,
              operation_id: int | None = None, monitor: tuple[int, int] | bool | None = None,
              host_args: tuple[str, ...] | None = None, stop_policy: str | None = None,
              move_args: tuple[str, ...] | None = None, velocity_args: tuple[str, ...] | None = None,
              driver_args: tuple[str, ...] | None = None, home_args: tuple[str, ...] | None = None) -> Command:
        """Send once and collect admission/local reply; bus completion can stay pending.

        Eleven base handles include eight ordinary operations, recovery, stop and
        a local query. Additional stop/group-stop reservations are counted separately.
        Results stay retained until explicit release or a checked firmware replacement.
        No command, including recovery, is retried after any framing failure.
        """
        positive(timeout_s, "command timeout")
        group_submit = command == "group-plan-submit"
        if command not in COMMANDS:
            raise ValueError("command is not in the explicit harness inventory")
        if (command == "stop" and stop_policy not in ("normal", "fast")) or (command != "stop" and stop_policy is not None):
            raise ValueError("stop requires explicit normal or fast policy")
        if command == "stop":
            timeout_s = max(timeout_s, STOP_TERMINAL_S)
        if command in GROUP_TERMINAL_S or group_submit:
            timeout_s = max(timeout_s, GROUP_TERMINAL_S["group-move" if group_submit else command])
        if command == "home":
            timeout_s = max(timeout_s, HOME_TERMINAL_S)
        if command == "host":
            host_args = () if host_args is None else host_args
            host_arguments(host_args)
        elif command == "communication":
            host_args = () if host_args is None else host_args
            communication_arguments(host_args)
        elif command == "persistence":
            host_args = () if host_args is None else host_args
            persistence_arguments(host_args)
        elif command == "debug":
            host_args = () if host_args is None else host_args
            debug_arguments(host_args)
        elif command == "motion-profile":
            motion_profile_arguments(host_args)
        elif command in PARAMETER_WRITE_COMMANDS:
            parameter_write_arguments(command, host_args)
        elif command == "velocity-limits":
            host_args = () if host_args is None else host_args
            velocity_limits_arguments(host_args)
        elif command == "position-limits":
            host_args = () if host_args is None else host_args
            position_limits_arguments(host_args)
        elif command == "tuning-candidates":
            host_args = () if host_args is None else host_args
            tuning_candidates_arguments(host_args)
        elif command in PROFILE_OPERATIONS:
            candidate = target_pair_arguments(host_args) if command == "target-pair" else profile_stage_arguments(host_args)
            if address is not None and (type(address) is not int or address != candidate["address"]):
                raise ValueError(f"{command} address differs from supplied address")
            address = candidate["address"]
        elif command == "motion-profile-start-speed":
            position_start_speed_arguments(host_args)
        elif command == "home-auxiliary":
            homing_auxiliary_arguments(host_args)
        elif command == "position-interrupt":
            position_interrupt_arguments(host_args)
        elif command == "motor-release" and host_args is not None:
            if (not isinstance(host_args, tuple) or len(host_args) != 4 or
                    host_args[0] != "after-stop" or
                    type(host_args[1]) is not str or not host_args[1].isascii() or
                    not host_args[1].isdigit() or not 1 <= int(host_args[1]) <= 0xFFFFFFFF or
                    host_args[2:] != ("mechanics-permit-release", "triggers-inhibited") or address is not None):
                raise ValueError("release after stop requires an exact stop ID and both explicit facts, without an address")
        elif command in QUALIFICATION_ROUTES:
            host_args = () if host_args is None else host_args
            qualification_arguments(command, host_args)
        elif command in IO_QUALIFICATION_ROUTES:
            host_args = () if host_args is None else host_args
            io_qualification_arguments(command, host_args)
        elif command in COMMISSIONING_ROUTES:
            host_args = () if host_args is None else host_args
            commissioning_arguments(command, host_args)
        elif command == "wiring":
            host_args = () if host_args is None else host_args
            wiring_arguments(host_args)
        elif command == "bench":
            host_args = () if host_args is None else host_args
            bench_arguments(host_args)
        elif command in INPUT_START_COMMANDS:
            host_args = () if host_args is None else host_args
            input_start_arguments(command, host_args)
        elif command.startswith("group-"):
            host_args = () if host_args is None else host_args
            group_arguments(command, host_args)
        elif command == "discover":
            host_args = () if host_args is None else host_args
            discovery_arguments(host_args)
        elif command == "stats" and host_args is not None:
            if host_args != ("reset",):
                raise ValueError("stats accepts only reset")
        elif command in FAMILY_READS:
            if (address is None or not isinstance(host_args, tuple) or len(host_args) != 1
                    or not isinstance(host_args[0], str) or host_args[0] not in FAMILY_READS[command][1]):
                raise ValueError("profile read requires an address and one reviewed read kind")
        elif command == "read-exception":
            if not isinstance(host_args, tuple) or len(host_args) != 1 or host_args[0] not in ("3", "5", "6"):
                raise ValueError("read-exception requires one documented code 3, 5 or 6")
        elif host_args is not None:
            if (command not in ("axis", "prepare") or not isinstance(host_args, tuple) or
                    not 1 <= len(host_args) <= (9 if command == "prepare" else 8) or any(type(token) is not str or not token or
                    any(ord(char) < 33 or ord(char) > 126 for char in token) for token in host_args)):
                raise ValueError("host preparation requires bounded ASCII tokens without whitespace")
        elif command in ("axis", "prepare"):
            raise ValueError("axis/prepare require explicit host-only arguments")
        if command in MOVE_COMMANDS:
            move_arguments(command[5:], move_args)
        elif move_args is not None:
            raise ValueError("move arguments are only valid for finite moves")
        if command == "velocity":
            velocity_arguments(velocity_args)
        elif velocity_args is not None:
            raise ValueError("velocity arguments require velocity command")
        if command in ("driver", "io", "segment", "control", "tuning"):
            tuning_arguments(driver_args) if command == "tuning" else segment_arguments(driver_args) if command == "segment" else driver_arguments(driver_args, "control_settings" if command == "control" else "io" if command == "io" else "drive")
        elif driver_args is not None:
            raise ValueError("driver arguments require driver command")
        if command == "home":
            home_arguments(home_args)
        elif home_args is not None:
            raise ValueError("home arguments require home command")
        if monitor is not None:
            if command != "monitor" or (monitor is not False and
                (not isinstance(monitor, tuple) or len(monitor) != 2 or
                 type(monitor[0]) is not int or type(monitor[1]) is not int or
                 not 100 <= monitor[0] <= 60000 or not 1 <= monitor[1] <= 1000)):
                raise ValueError("monitor requires off or interval 100..60000/count 1..1000")
        if command == "useaddr" and address is None:
            raise ValueError("useaddr requires an explicit ESS address within 1..247")
        if address is not None and (command not in (*READ_COMMANDS, *ACTION_COMMANDS, *MOVE_COMMANDS, "velocity", "driver", "io", "segment", "control", "tuning", "home", "useaddr", *PROFILE_OPERATIONS) or type(address) is not int
                                    or not 1 <= address <= 247):
            raise ValueError("an ESS probe address must be an integer within 1..247")
        if load is not None:
            if command != "load":
                raise ValueError("load settings are only valid for the load command")
            check_load(load)
        controls = command in ("result", "release", "cancel")
        if controls != (operation_id is not None) or (controls and not self._operation_id(operation_id)):
            raise ValueError("result/release/cancel require an integer operation ID within 1..4294967295")
        if not self.synchronized:
            raise BenchError("console framing failed; session cannot be reused")
        if not self.identified and command != "version":
            raise BenchError("identify the standalone firmware before issuing commands")
        stop_extra = MAX_STOPS - 1 if command == "stop" else min(MAX_STOPS - 1,
            max(0, sum(h.command == "stop" for h in self.pending.values()) - 1))
        group_extra = MAX_GROUP_STOPS if command == "group-stop" else min(MAX_GROUP_STOPS,
            sum(h.command == "group-stop" for h in self.pending.values()))
        candidate_extra = sum(command == name or any(h.command == name for h in self.pending.values())
                              for name in PROFILE_OPERATIONS)
        if len(self.pending) >= MAX_COMMANDS + stop_extra + group_extra + candidate_extra:
            raise BenchError("outstanding command limit reached; wait for a retained handle")
        while any(entry["id"] == self.next_id for entry in self.inherited.values()):
            self.next_id += 1  # An inherited terminal keeps its earlier session's request ID.
        if self.next_id > 0xFFFFFFFF:
            raise BenchError("request IDs exhausted; start a new inspected session")
        if host_args is not None and len(f"@{self.next_id} {command} {' '.join(host_args)}") >= 128:
            raise ValueError("host command exceeds the console line bound")
        if move_args is not None and len(f"@{self.next_id} move {command[5:]} {' '.join(move_args)}" + ("" if address is None else f" {address}")) >= 128:
            raise ValueError("move command exceeds the console line bound")
        if velocity_args is not None and len(f"@{self.next_id} velocity {' '.join(velocity_args)}" + ("" if address is None else f" {address}")) >= 128:
            raise ValueError("velocity command exceeds the console line bound")
        if driver_args is not None and len(f"@{self.next_id} {command} {' '.join(driver_args)}" + ("" if address is None else f" {address}")) >= 128:
            raise ValueError("driver command exceeds the console line bound")
        expected_group_plan = None
        if group_submit:
            if (not self.group_plan or not self.group_plan["active"] or not self.group_addresses or
                    (self.group_plan["declaration"], self.group_plan["binding_generation"]) != self.group_context or
                    self.group_plan["count"] != len(self.group_addresses) or
                    {m["address"] for m in self.group_plan["members"]} != set(self.group_addresses)):
                raise ValueError("group plan submit requires a complete inspected plan")
            expected_group_plan = json.loads(json.dumps(self.group_plan))
            expected_group_plan["addresses"] = list(self.group_addresses)
            command = "group-move"  # The firmware returns the ordinary group move outcome.
        request_id = self.next_id
        self.next_id += 1
        started = self.clock()
        deadline = started + timeout_s
        try:
            self._check_pending(deadline)
            if self.clock() >= deadline:
                raise BenchError("command deadline expired before transmission")
            handle = Command(self, request_id, command, started, deadline, address, load, operation_id)
            handle.stop_policy = stop_policy
            handle.move_args = move_args
            handle.velocity_args = velocity_args
            handle.driver_args = driver_args
            handle.home_args = home_args
            handle.host_args = host_args
            handle.group_plan = expected_group_plan
            if command == "motion-profile-stage" and self.motion_profile and self.motion_profile["saved"] and self.motion_profile["address"] == address:
                handle.profile_original = list(self.motion_profile["original"])
            if self.serial is not None:
                known = self.serial["active_known"] and not self.serial["blocked"]
                handle.serial = dict(known=known, baud=self.serial["active"]["baud"] if known else 0,
                                     format=self.serial["active"]["format"] if known else "unknown",
                                     generation=self.serial["serial_generation"] if known else 0)
            self.pending[request_id] = handle
            suffix = "" if address is None else f" {address}"
            if load is not None:
                suffix = " " + " ".join(str(value) for value in load)
            if operation_id is not None:
                suffix = f" {operation_id}"
            if monitor is not None:
                suffix = " off" if monitor is False else f" {monitor[0]} {monitor[1]}"
            if host_args is not None:
                suffix = " " + " ".join(host_args)
            if command == "read-exception":
                suffix = f" {host_args[0]}" + ("" if address is None else f" {address}")
            if stop_policy is not None:
                suffix = " " + stop_policy + suffix
            if move_args is not None:
                suffix = " " + " ".join(move_args) + suffix
            if velocity_args is not None:
                suffix = " " + " ".join(velocity_args) + suffix
            if home_args is not None:
                suffix = " " + " ".join(home_args) + suffix
            if driver_args is not None:
                suffix = " " + " ".join(driver_args) + suffix
            wire_command = "read " + TYPED_READS[command] if command in TYPED_READS else command
            if command in FAMILY_READS:
                wire_command = command.replace("-", " ")
                suffix = f" {host_args[0]} {address}"
            if command == "velocity-read": wire_command = "velocity read"
            if command == "home-read": wire_command = "home read"
            if command == "read-exception": wire_command = "read exception"
            if command == "motion-profile-start-speed": wire_command = "motion-profile start-speed"
            if command == "motion-profile-stage": wire_command = "motion-profile stage"
            if command in QUALIFICATION_ROUTES: wire_command = QUALIFICATION_ROUTES[command]
            if command in IO_QUALIFICATION_ROUTES: wire_command = IO_QUALIFICATION_ROUTES[command]
            if command in COMMISSIONING_ROUTES: wire_command = COMMISSIONING_ROUTES[command]
            if command == "position-clear-qualification": wire_command = "position-clear qualification"
            if command == "home-auxiliary": wire_command = "home auxiliary"
            if command in PARAMETER_WRITE_COMMANDS: wire_command = PARAMETER_WRITE_COMMANDS[command]
            if command == "velocity-limits": wire_command = "velocity limits"
            if command == "position-limits": wire_command = "position limits"
            if command == "tuning-candidates": wire_command = "tuning candidates"
            if command in INPUT_START_COMMANDS: wire_command = INPUT_START_COMMANDS[command]
            if command == "position-interrupt": wire_command = "position interrupt"
            if command == "profile-list": wire_command = "profile list"
            if command == tl57.COMMAND: wire_command = "tl57 probe"
            if command == lc57.COMMAND: wire_command = "lc57 probe"
            if command in MOVE_COMMANDS: wire_command = "move " + command[5:]
            if command in GROUP_START_SPEED: wire_command = GROUP_START_SPEED[command]
            elif command.startswith("group-"): wire_command = "group " + ("read state" if command == "group-read-state" else command[6:].replace("-", " "))
            if group_submit: wire_command = "group plan submit"
            payload = f"@{request_id} {wire_command}{suffix}\n".encode("ascii")
            if len(payload) > 128:
                raise ValueError("command exceeds the console line bound")
            if len(payload.split()) > 22:
                raise ValueError("command exceeds the console token bound")
            self.emit("send", id=request_id, command=command, address=address,
                      load=load, operation_id=operation_id)
            if self.port.write(payload) != len(payload):
                raise BenchError("short serial command write; command was not replayed")
            while not handle.accepted and handle.terminal is None:
                self._check_deadlines()
                data = self._read()
                self._consume(data)
                if not data:
                    self.sleep(0.005)
            self._trailing()
            return handle
        except BaseException:
            self.synchronized = False
            raise

    def _trailing(self) -> None:
        active = (any(handle.terminal is None for handle in self.pending.values())
                  or self._inherited_outstanding())
        if self.buffer and not active and not self._diagnostic_line_pending():
            raise BenchError("terminal response has an incomplete trailing line")

    def wait(self, handle: Command, *, release: bool = False) -> dict:
        """Collect a handle's original terminal while routing other admitted records.

        Default retention supports result/cancel/release scenarios. release=True
        sends one separate correlated release after completion, never motor I/O.
        """
        if not isinstance(handle, Command) or handle.owner is not self:
            raise ValueError("command handle belongs to another console")
        if not self.synchronized:
            raise BenchError("console framing failed; session cannot be reused")
        interrupt_safe = False
        try:
            while handle.terminal is None:
                self._check_deadlines()
                data = self._read()
                self._consume(data)
                if not data:
                    # An idle pause has no read/write in progress and all bytes
                    # are retained. A finite campaign can issue its explicit
                    # cleanup stop while routing this admitted operation.
                    interrupt_safe = True
                    self.sleep(0.005)
                    interrupt_safe = False
            self._trailing()
            self.pending.pop(handle.id, None)
            if release and handle.accepted and not handle.released:
                remaining = handle.deadline - self.clock()
                if remaining <= 0:
                    raise BenchError("command deadline expired before result release")
                acknowledgement = self.command("release", operation_id=handle.operation_id, timeout_s=remaining)
                if not acknowledgement["ok"]:
                    raise BenchError("explicit result release was rejected")
            return handle.terminal
        except KeyboardInterrupt:
            if not interrupt_safe:
                self.synchronized = False
            raise
        except BaseException:
            self.synchronized = False
            raise

    def command(self, command: str, *, timeout_s: float = 3.0,
                address: int | None = None, load: tuple[int, int, int] | None = None,
                operation_id: int | None = None, monitor: tuple[int, int] | bool | None = None,
                host_args: tuple[str, ...] | None = None, stop_policy: str | None = None,
                move_args: tuple[str, ...] | None = None, velocity_args: tuple[str, ...] | None = None,
                driver_args: tuple[str, ...] | None = None, home_args: tuple[str, ...] | None = None) -> dict:
        """Send once, wait for its terminal, then explicitly release admitted results."""
        handle = self.begin(command, timeout_s=timeout_s, address=address, load=load,
                            operation_id=operation_id, monitor=monitor, host_args=host_args, stop_policy=stop_policy, move_args=move_args, velocity_args=velocity_args, driver_args=driver_args, home_args=home_args)
        return self.wait(handle, release=True)

    def release_after_stop(self, stop_id: int, *, mechanics_permit_release: bool,
                           triggers_inhibited: bool, timeout_s: float = 3.0) -> dict:
        """Attempt release for an exact retained stop using explicit caller facts.

        The firmware checks the stop evidence and target. This is never automatic
        cleanup, a stop retry, or permission inferred from a failed stop.
        """
        if not self._operation_id(stop_id) or mechanics_permit_release is not True or triggers_inhibited is not True:
            raise ValueError("release after stop requires an exact stop ID and both explicit facts")
        return self.command("motor-release", host_args=("after-stop", str(stop_id),
                            "mechanics-permit-release", "triggers-inhibited"), timeout_s=timeout_s)

    def set_position_start_speed(self, native: int, *, timeout_s: float = 3.0) -> dict:
        """One explicit selected-axis native setting attempt; retain evidence in
        the returned terminal and explicitly release its application result.
        No motion, physical-unit conversion, save, retry or rollback is implied.
        Use begin/wait without release when continued device retention is needed.
        """
        if type(native) is not int or not 0 <= native <= 3000:
            raise ValueError("position start speed must be a native integer within 0..3000")
        return self.command("motion-profile-start-speed", host_args=(str(native),), timeout_s=timeout_s)

    def set_homing_auxiliary(self, choice: int, *, timeout_s: float = 3.0) -> dict:
        """One explicit enumerated auxiliary setting attempt and result release.
        Stored readback never qualifies the active homing policy, offset motion,
        coordinate effects or persistence. No home, replay or rollback follows.
        Use begin/wait without release to retain the application result.
        """
        if type(choice) is not int or not 0 <= choice <= 11:
            raise ValueError("homing auxiliary must be an enumerated integer within 0..11")
        return self.command("home-auxiliary", host_args=(str(choice),), timeout_s=timeout_s)

    def identify(self, *, timeout_s: float = 3.0) -> dict:
        response = self.command("version", timeout_s=timeout_s)
        if (not response["ok"] or response.get("product") != "MotorControl-RS"
                or type(response.get("protocol")) is not int
                or response["protocol"] != 3
                or type(response.get("outstanding_capacity")) is not int
                or response["outstanding_capacity"] != MAX_OPERATIONS):
            self.synchronized = False
            raise BenchError("port is not the supported MotorControl-RS probe console")
        self.identified = True
        return response


def successful(console: Console, command: str, timeout_s: float,
               address: int | None = None,
               load: tuple[int, int, int] | None = None) -> dict:
    result = console.command(command, timeout_s=timeout_s, address=address, load=load)
    if not result["ok"]:
        raise BenchError(f"{command} failed: {result.get('result', result.get('transport'))}")
    return result


def campaign(
    console: Console,
    mode: str,
    *,
    count: int,
    interval_s: float,
    timeout_s: float,
    address: int = 1,
    load: tuple[int, int, int] | None = None,
    read_command: str = "probe",
    typed_kind: str = "both",
    sleeper: Callable[[float], None] = time.sleep,
) -> None:
    """Finite work, no recovery and no replay. Watch never issues a probe.

    Load campaigns retain cached diagnostics after a complete failed probe,
    then stop. A framing failure ends communication immediately. Fixture load
    stays explicitly configured, including after a failure or interruption;
    the harness never sends cleanup or recovery commands behind the operator.
    """
    if mode == "state-health":
        if load is not None or read_command != "probe":
            raise ValueError("state-health uses only its reviewed state reads")
        state_health_campaign(console, count=count, interval_s=interval_s, timeout_s=timeout_s, address=address)
        return
    if mode == "typed-read":
        if type(count) is not int or count != 1 or interval_s != 0 or load is not None or read_command != "probe":
            raise ValueError("typed-read is one explicit configuration/identity scenario")
        typed_read_campaign(console, kind=typed_kind, timeout_s=timeout_s, address=address)
        return
    if mode not in {"probe", "capture-read", "stress", "watch", "load"}:
        raise ValueError("unknown campaign mode")
    if mode == "capture-read":
        read_command = "capture-read"
    if read_command not in ("probe", "capture-read") or (read_command != "probe" and mode not in ("capture-read", "load")):
        raise ValueError("capture-read requires its named campaign or load mode")
    if type(count) is not int or not 1 <= count <= 1_000_000 or (mode in READ_COMMANDS and count != 1):
        raise ValueError("invalid campaign count")
    if not math.isfinite(interval_s) or not 0 <= interval_s <= 60:
        raise ValueError("interval must be finite and within 0..60 seconds")
    positive(timeout_s, "command timeout")
    if type(address) is not int or not 1 <= address <= 247:
        raise ValueError("ESS probe address must be within 1..247")
    if mode == "load":
        check_load(load)
    elif load is not None:
        raise ValueError("load settings require a load campaign")

    attempted = passed = completed = 0
    latency_total = 0
    latency_min = latency_max = None
    latest_load = latest_memory = None
    failure = None
    try:
        if mode == "load":
            latest_load = successful(console, "load", timeout_s, load=load)
        successful(console, "stats", timeout_s)
        if latest_load is not None and latest_load["sample_gap_exceeded"]:
            raise BenchError("capture sample gap exceeded; load qualification failed")
        for iteration in range(count):
            console.emit("iteration", number=iteration + 1, mode=mode)
            probe = None
            if mode != "watch":
                attempted += 1
                probe = console.command(read_command, timeout_s=timeout_s, address=address)
                if probe["ok"]:
                    passed += 1
                    latency = probe["duration_us"]
                    latency_total += latency
                    latency_min = latency if latency_min is None else min(latency_min, latency)
                    latency_max = latency if latency_max is None else max(latency_max, latency)
                elif mode != "load":
                    raise BenchError(f"probe failed: {probe.get('result', probe.get('transport'))}")
            for command in ("status", "health", "memory"):
                report = successful(console, command, timeout_s)
                if command == "memory":
                    latest_memory = report
            if mode == "load":
                latest_load = successful(console, "load", timeout_s)
                check_load_reply(latest_load, load)
                if latest_load["sample_gap_exceeded"]:
                    successful(console, "stats", timeout_s)
                    raise BenchError("capture sample gap exceeded; load qualification failed")
                if probe is not None and not probe["ok"]:
                    successful(console, "stats", timeout_s)
                    raise BenchError(f"probe failed: {probe.get('result', probe.get('transport'))}")
            completed += 1
            if iteration + 1 < count and interval_s:
                sleeper(interval_s)
        successful(console, "stats", timeout_s)
        if mode == "load" and latest_load is not None:
            if (load[0] or load[2]) and not latest_load["work_iterations"]:
                raise BenchError("load window contained no competing task iterations")
            if load[0] and not latest_load["work_us"]:
                raise BenchError("requested CPU workload performed no measured work")
            if load[2] and not latest_load["console_lines"]:
                raise BenchError("console workload produced no complete lines")
            if load[1] and latest_load["owner_gap_max_us"] < load[1]:
                raise BenchError("requested owner delay was not observed during active service")
    except BaseException as exc:
        failure = str(exc) or "interrupted"
        raise
    finally:
        console.emit("summary", mode=mode, read_command=read_command, iterations=completed, requested_count=count,
                     probes_attempted=attempted, probes_passed=passed,
                     probes_failed=attempted - passed,
                     latency_us={"min": latency_min, "max": latency_max,
                                 "mean": latency_total / passed if passed else None},
                     load_settings=load, last_load=latest_load, last_memory=latest_memory,
                     ok=failure is None and completed == count, error=failure)


def typed_read_campaign(console: Console, *, kind: str, timeout_s: float, address: int) -> None:
    """One reviewed read per selected kind, retained inspection, explicit release.

    A missing/malformed response ends the session without retry or recovery.
    Inspection does not refresh observations, change settings or send motor traffic.
    """
    if kind not in (*TYPED_WINDOWS, "both"):
        raise ValueError("typed read kind must be a reviewed TYPED_WINDOWS kind or both")
    positive(timeout_s, "command timeout")
    if type(address) is not int or not 1 <= address <= 247:
        raise ValueError("ESS read address must be within 1..247")
    kinds = ("identity", "config") if kind == "both" else (kind,)
    attempted = completed = 0
    failure = None
    try:
        successful(console, "caps", timeout_s)
        successful(console, "stats", timeout_s)
        for selected in kinds:
            attempted += 1
            command = next(command for command, read_kind in TYPED_READS.items() if read_kind == selected)
            handle = console.begin(command, timeout_s=timeout_s, address=address)
            terminal = console.wait(handle)
            if not terminal["ok"]:
                raise BenchError(f"typed {selected} failed: {terminal.get('outcome', terminal.get('result'))}")
            # Each control uses the same remaining host budget; diagnostic queries
            # cannot renew the original operation's deadline.
            remaining = handle.deadline - console.clock()
            positive(remaining, "remaining typed-read inspection budget")
            inspected = console.command("result", operation_id=handle.operation_id, timeout_s=remaining)
            if not inspected["ok"]:
                raise BenchError("typed read retained inspection was rejected")
            remaining = handle.deadline - console.clock()
            positive(remaining, "remaining typed-read release budget")
            released = console.command("release", operation_id=handle.operation_id, timeout_s=remaining)
            if not released["ok"]:
                raise BenchError("explicit typed read release was rejected")
            completed += 1
        for command in ("status", "health", "memory", "drv", "stats"):
            successful(console, command, timeout_s)
    except BaseException as exc:
        failure = str(exc) or "interrupted"
        raise
    finally:
        console.emit("summary", mode="typed-read", read_kind=kind, reads_attempted=attempted,
                     reads_passed=completed, reads_failed=attempted - completed,
                     ok=failure is None and completed == len(kinds), error=failure)


def persistence_campaign(console: Console, *, kind: str, timeout_s: float,
                         execute: bool = False, verify: bool = False, finish: bool = False) -> dict:
    """Finite explicit workflow. Failure leaves retained state without cleanup writes."""
    persistence_arguments(("plan",kind))
    positive(timeout_s,"persistence deadline")
    if (verify or finish) and not execute or finish and not verify:
        raise ValueError("verification requires execution; finish requires explicit verification")
    deadline=console.clock()+timeout_s
    writes=reads=0
    failure=None
    operation_id=None
    def command(tokens):
        nonlocal operation_id
        remaining=deadline-console.clock()
        if remaining <= 0:
            raise BenchError("persistence procedure deadline; retained session requires inspection")
        result=console.command("persistence",host_args=tokens,timeout_s=remaining)
        if not result["ok"]:
            raise BenchError("persistence command refused: "+str(result.get("result")))
        context=result.get("context") or {}
        if tokens[0] == "begin":
            operation_id=context.get("operation_id")
            if not Console._operation_id(operation_id):
                raise BenchError("persistence begin omitted session identity")
        elif operation_id is not None and context.get("operation_id") != operation_id:
            raise BenchError("persistence session changed; no further work attempted")
        return result
    def settled(result):
        # 100 polls at 50 ms cover the firmware's post-save quiet hold (2 s)
        # before the first verification read; the deadline still bounds it.
        for _ in range(100):
            if not result["pending"]:return result
            remaining=deadline-console.clock()
            if remaining <= 0:break
            console.sleep(min(.05,remaining))
            result=command(("inspect",))
        raise BenchError("persistence pending bound reached; no replay or automatic cleanup")
    try:
        result=command(("plan",kind))
        console.emit("persistence_plan",plan=result.get("plan"),route_ready=result.get("route_ready"),execute=execute)
        if not execute:return result
        if not result["route_ready"]:
            raise BenchError("persistence backup/recommissioning route unavailable; no write attempted")
        reads+=1
        result=settled(command(("snapshot",)))
        if not result["snapshot_known"]:raise BenchError("persistence snapshot failed; no write attempted")
        writes+=1
        result=settled(command(("begin",kind)))
        c=result.get("context") or {}
        if c.get("state") not in (2,3) or c.get("outcome") not in (1,7):
            raise BenchError("persistence write failed/unknown; inspect and direct recovery explicitly")
        if verify:
            reads+=1
            result=settled(command(("verify",)))
            if not (result.get("context") or {}).get("verification_known"):
                raise BenchError("persistence verification failed; retained state requires explicit recovery")
            if finish:result=command(("finish",))
        return result
    except BaseException as exc:
        failure=str(exc)
        raise
    finally:
        console.emit("summary",mode="persistence-check",ok=failure is None,failure=failure,
                     write_attempts=writes,read_sequences=reads,auto_recovery=False,
                     restart_performed=False,write_replayed=False,all_parameter_durability=False)


def address_write_echoed(context: dict) -> bool:
    """An address write settles ADDRESS_ACK_UNRESOLVED (detail 19) by design:
    the exact echo came from the old address, which does not show activation.
    The next step is a confirmation read, never a resend (wired bench 17 D1)."""
    wire = (context.get("write_evidence") or {}).get("wire") or {}
    return (context.get("step") == 0 and context.get("field") == "address" and context.get("state") == 3
            and context.get("status") == "ILLEGAL_VALUE" and context.get("detail") == 19
            and wire.get("response_confirmed") is True and wire.get("qualified") is True
            and wire.get("execution_unknown") is False)


def communication_campaign(console: Console, *, field: str, value: str, address: int,
                           timeout_s: float, execute: bool = False,
                           confirm: str | None = None, finish: bool = False) -> dict:
    """Preview first, optionally one write and one explicitly selected read.

    Failed/uncertain writes retain the session for separately directed recovery.
    Polls inspect cached session state only, with both count and elapsed bounds.
    No cleanup operation is invented on timeout, interruption or failed setup.
    """
    tokens = ("plan", field, value, str(address))
    communication_arguments(tokens)
    positive(timeout_s, "communication deadline")
    if confirm not in (None, "before", "requested") or (finish and confirm is None):
        raise ValueError("finish requires an explicit before/requested confirmation")
    if not execute and (confirm is not None or finish):
        raise ValueError("confirmation/finish require explicit execution")
    deadline = console.clock() + timeout_s
    writes = reads = 0
    failure = None
    operation_id = None
    def command(args):
        nonlocal operation_id
        remaining = deadline - console.clock()
        if remaining <= 0:
            raise BenchError("communication procedure deadline; retained session requires inspection")
        result = console.command("communication", host_args=args, timeout_s=remaining)
        if not result["ok"]:
            raise BenchError("communication command refused: " + str(result.get("result")))
        context = result.get("context") or {}
        if args[0] == "begin":
            operation_id = context.get("operation_id")
            if not Console._operation_id(operation_id):
                raise BenchError("communication begin omitted session identity")
        elif operation_id is not None and context.get("operation_id") != operation_id:
            raise BenchError("communication procedure session changed; no further work attempted")
        return result
    def settled(result):
        step = (result.get("context") or {}).get("step")
        for _ in range(100):
            if not result["pending"]:
                return result
            remaining = deadline - console.clock()
            if remaining <= 0:
                break
            console.sleep(min(0.01, remaining))
            result = command(("inspect",))
            if (result.get("context") or {}).get("step") != step:
                raise BenchError("communication procedure attempt changed; no further work attempted")
        raise BenchError("communication pending bound reached; no command replay or automatic cleanup")
    try:
        result = command(tokens)
        console.emit("communication_plan", plan=result.get("plan"), route_ready=result.get("route_ready"), execute=execute)
        if not execute:
            return result
        if not result.get("route_ready"):
            raise BenchError("communication route/restart fixture is unavailable; no write attempted")
        writes += 1  # Counts attempts even when the console response is lost.
        result = settled(command(("begin", field, value, str(address))))
        context = result.get("context") or {}
        written = context.get("step") == 0 and context.get("state") == 2 and context.get("status") == "OK"
        if not written and not (field == "address" and address_write_echoed(context)):
            raise BenchError("write outcome is not confirmed success; inspect retained context and direct recovery explicitly")
        if confirm is not None:
            command(("host", confirm))
            reads += 1
            result = settled(command(("confirm", confirm)))
            context = result.get("context") or {}
            if context.get("state") != 2 or context.get("status") != "OK" or not context.get("observed_active_known"):
                raise BenchError("confirmation failed; retained endpoint candidates require explicit recovery")
            if finish:
                result = command(("finish",))
        return result
    except BaseException as exc:
        failure = str(exc)
        raise
    finally:
        console.emit("summary", mode="communication-check", ok=failure is None, failure=failure,
                     write_attempts=writes, read_attempts=reads, auto_recovery=False,
                     save_sent=False, restart_performed=False, write_replayed=False)


def host_check_campaign(console: Console, *, baud: int, fmt: str, timeout_s: float, address: int) -> None:
    """Explicit finite host mismatch, one read, recovery, restore and one final read.

    Recovery is a declared step only after the expected no-response terminal.
    An unexpected failure never causes a read retry or automatic bus recovery.
    """
    tokens = ("set", str(baud), fmt)
    host_arguments(tokens)
    positive(timeout_s, "host check timeout")
    changed = False; restored = False; restoration_attempted = False; failure = None; mismatch = None
    reads = 0; recoveries = 0

    def read_once():
        nonlocal reads
        reads += 1
        handle = console.begin("probe", timeout_s=timeout_s, address=address)
        try:
            terminal = console.wait(handle)
            if handle.accepted:
                console.command("result", operation_id=handle.operation_id, timeout_s=timeout_s)
            return terminal
        finally:
            if handle.accepted and handle.terminal is not None and not handle.released and console.synchronized:
                release = console.command("release", operation_id=handle.operation_id, timeout_s=timeout_s)
                if not release["ok"]:
                    raise BenchError("host check result release failed")

    try:
        initial = console.command("host", timeout_s=timeout_s)
        if (not initial["ok"] or not initial.get("active_known") or initial.get("blocked")
                or initial["active"] != initial["original"]):
            raise BenchError("host check requires the original working tuple active")
        if initial["active"] == dict(baud=baud, format=fmt):
            raise ValueError("host check requires a deliberate different tuple")
        if baud not in initial["supported_bauds"] or fmt not in initial["supported_formats"]:
            raise ValueError("host check tuple is unsupported by selected adapter")
        if not read_once()["ok"]:
            raise BenchError("host check baseline probe failed; mismatch was not attempted")
        selected = console.command("host", host_args=tokens, timeout_s=timeout_s)
        changed = selected.get("active") != initial["original"] or not selected.get("active_known", False)
        if not selected["ok"]:
            raise BenchError("host check tuple setup failed")
        mismatch = read_once()
        if (mismatch["ok"] is not False or mismatch.get("transport") != "NO_RESPONSE"
                or mismatch.get("outcome") != "transport" or mismatch.get("codec") != "NOT_CHECKED"
                or mismatch.get("execution_unknown") is not True
                or type(mismatch.get("tx_bytes")) is not int or mismatch["tx_bytes"] != 8
                or type(mismatch.get("rx_bytes")) is not int or mismatch["rx_bytes"] != 0
                or mismatch.get("raw_model") is not None or mismatch.get("timing_valid") is not False):
            raise BenchError("host mismatch did not produce the expected read-only no-response evidence")
        console.emit("host_recovery_step", reason="expected_mismatch_no_response", automatic_retry=False)
        recoveries += 1
        recovered = console.command("recover", timeout_s=timeout_s)
        if not recovered["ok"]:
            raise BenchError("explicit host mismatch recovery failed")
        restoration_attempted = True
        restoration = console.command("host", host_args=("restore",), timeout_s=timeout_s)
        restored = restoration["ok"] and restoration.get("active") == initial["original"]
        if not restored:
            raise BenchError("host original tuple restoration failed")
        if not read_once()["ok"]:
            raise BenchError("host restored probe failed; read was not replayed")
    except BaseException as exc:
        failure = str(exc) or "interrupted"
        raise
    finally:
        if changed and not restoration_attempted and console.synchronized:
            try:
                restoration_attempted = True
                restoration = console.command("host", host_args=("restore",), timeout_s=timeout_s)
                restored = restoration["ok"] and restoration.get("active") == initial["original"]
                if not restored and failure is None:
                    raise BenchError("host original tuple cleanup failed")
            except BaseException as exc:
                console.emit("host_restore_failure", error=str(exc) or "interrupted")
                if failure is None:
                    failure = str(exc) or "interrupted"
                    raise
        console.emit("summary", mode="host-check", ok=failure is None, reads_attempted=reads,
                     recoveries_attempted=recoveries, restored=restored,
                     restoration_attempted=restoration_attempted,
                     requested_host=dict(baud=baud, format=fmt), mismatch_result=mismatch,
                     motor_writes=0, automatic_retries=0, error=failure)


def driver_read_campaign(console: Console, *, timeout_s: float, address: int, command: str = "driver",
                         driver_args: tuple[str, ...] = ("read",)) -> None:
    """One settings attempt, immutable inspection and release; never replay/rollback."""
    if command not in ("driver", "io", "segment", "control", "tuning"): raise ValueError("unknown settings command")
    candidate = tuning_arguments(driver_args)[1] if command == "tuning" else segment_arguments(driver_args)[2] if command == "segment" else driver_arguments(driver_args, "control_settings" if command == "control" else "io" if command == "io" else "drive")
    positive(timeout_s, "driver read timeout")
    handle = None; terminal = None; inspected = None; failure = None
    try:
        handle = console.begin(command, driver_args=driver_args, address=address, timeout_s=timeout_s)
        terminal = console.wait(handle)
        if handle.accepted:
            inspected = console.command("result", operation_id=handle.operation_id, timeout_s=timeout_s)
            if not inspected["ok"]:
                raise BenchError("driver retained result inspection failed")
        if not terminal["ok"]:
            raise BenchError("driver read rejected or failed: " + str(terminal.get("result", terminal.get("outcome"))))
    except BaseException as exc:
        failure = str(exc) or "interrupted"
        raise
    finally:
        release_error = None
        try:
            if handle is not None and handle.accepted and handle.terminal is not None and not handle.released and console.synchronized:
                release = console.command("release", operation_id=handle.operation_id, timeout_s=timeout_s)
                if not release["ok"]: raise BenchError("driver result release rejected")
        except BaseException as exc:
            release_error = str(exc) or "interrupted"
            if failure is None: failure = release_error; raise
        finally:
            console.emit("summary", mode=command + ("-set" if candidate else "-read"),
                         reads_attempted=0 if candidate else 1, settings_fields_requested=len(candidate), ok=failure is None,
                         driver_result=terminal, inspected_result=inspected,
                         motor_writes=(sum(row[3] and row[7] > 0 for row in terminal.get("evidence", [])) if candidate and terminal else None if candidate else 0), error=failure,
                         release_error=release_error)


def action_observed(result: dict) -> bool:
    """Require both the checked write and the action's matching observation."""
    return (result.get("ok") is True and result.get("execution") == "acknowledged"
            and result.get("outcome") == "observed")


def stop_observed(result: dict) -> bool:
    """A checked stop write followed by RUNNING clear. Speed is a separate read."""
    return action_observed(result)


def drive_reported_stopped(state: dict) -> bool:
    """Checked drive reports, not an independent shaft or exact sample time."""
    blocks = {block.get("block"): block for block in state.get("state_blocks", [])}
    motion, feedback = blocks.get(0, {}), blocks.get(2, {})
    return (state.get("ok") is True and motion.get("running") is False and
            motion.get("raw_alarm") == 0 and motion.get("alarm_flag") is False and
            type(feedback.get("raw_speed")) is int and feedback["raw_speed"] == 0)


def observe_stopped(console: Console, *, address: int, timeout_s: float,
                    attempts: int = 10, interval_s: float = .05, on_sample=None, stable=False) -> dict:
    """Optional stable check needs two consecutive stopped reads at one raw position."""
    previous = None
    if type(attempts) is not int or not 1 <= attempts <= 10:
        raise ValueError("standstill observation budget must be within 1..10")
    if not math.isfinite(interval_s) or not 0 <= interval_s <= .05:
        raise ValueError("standstill observation interval must be within 0...05s")
    positive(timeout_s, "standstill observation timeout")
    deadline = console.clock() + timeout_s
    for index in range(attempts):
        remaining = deadline - console.clock()
        if remaining <= 0:
            break
        state = console.command("read-state", address=address, timeout_s=remaining)
        if on_sample is not None:
            on_sample(state)
        if not state["ok"]:
            raise BenchError("standstill observation was rejected or failed")
        if drive_reported_stopped(state):
            if not stable:
                return state
            # raw_position is a placeholder zero until the word order is known.
            words = next(b.get("position_words") for b in state["state_blocks"] if b.get("block") == 2)
            if not (isinstance(words, list) and len(words) == 2 and
                    all(type(word) is int and 0 <= word <= 0xffff for word in words)):
                raise BenchError("missing or invalid position words during standstill check")
            position = tuple(words)
            if position == previous:
                return state
            previous = position
        else:
            previous = None
        if index + 1 < attempts:
            console.sleep(min(interval_s, max(0, deadline - console.clock())))
    raise BenchError("zero-speed/non-running observation bound exhausted")


def cleanup_stop_attempts(console: Console, *, policy: str, address: int, timeout_s: float) -> list[dict]:
    """One stop; only a refused stop gets one bounded recover and one fresh stop.

    Firmware recovers by itself for a transport fault, so a refusal means something
    else held the bus. An accepted stop is never resent and the original operation
    is never replayed. Every result is returned for retention, in order.
    """
    results = [console.command("stop", stop_policy=policy, address=address, timeout_s=timeout_s)]
    if results[-1]["ok"] or results[-1].get("type") != "reply":
        return results
    results.append(console.command("recover", timeout_s=timeout_s))
    if results[-1]["ok"]:
        results.append(console.command("stop", stop_policy=policy, address=address, timeout_s=timeout_s))
    return results


def move_campaign(console: Console, *, move_args: tuple[str, ...] | None, cleanup_stop: str,
                  timeout_s: float, address: int, command: str = "move-relative",
                  velocity_args: tuple[str, ...] | None = None, home_args: tuple[str, ...] | None = None) -> None:
    """One finite motion attempt, explicit stop, final reports and local release.

    Cleanup never replays the move or converts an uncertain outcome to success.
    Broken framing prevents further commands and leaves cleanup explicitly unknown.
    Drive status is not an independent physical shaft observation.
    """
    label = "home" if command == "home" else "velocity" if command == "velocity" else "move"
    if cleanup_stop not in ("normal", "fast"):
        raise ValueError(f"finite {label} requires an explicit cleanup stop policy")
    positive(timeout_s, f"{label} timeout")
    handle = None
    request_id = console.next_id
    terminal = inspected = stopped = final_state = final_health = None
    cleanup_attempts: list[dict] = []
    cleanup = "not_required"
    failure = None
    try:
        handle = console.begin(command, move_args=move_args, velocity_args=velocity_args, home_args=home_args, address=address, timeout_s=timeout_s)
        if handle.accepted:
            cleanup = "unknown"
        terminal = console.wait(handle)
        if not terminal["ok"]:
            raise BenchError(f"{label} rejected or failed: " + str(terminal.get("result", terminal.get("outcome"))))
        inspected = console.command("result", operation_id=handle.operation_id, timeout_s=timeout_s)
        if not inspected["ok"]:
            raise BenchError(f"retained {label} inspection failed")
    except BaseException as exc:
        failure = str(exc) or "interrupted"
        raise
    finally:
        cleanup_error = None
        if handle is None:
            handle = console.pending.get(request_id)
        if handle is not None and (handle.accepted or (handle.terminal is None and not console.synchronized)):
            cleanup = "unknown"
            if console.synchronized and handle.accepted:
                try:
                    cleanup_attempts = cleanup_stop_attempts(console, policy=cleanup_stop, address=address, timeout_s=timeout_s)
                    stopped = cleanup_attempts[-1]
                    if not stopped["ok"]:
                        raise BenchError("cleanup stop was rejected or failed")
                    final_state = observe_stopped(console, address=address, timeout_s=timeout_s)
                    final_health = console.command("health", timeout_s=timeout_s)
                    if not final_state["ok"] or not final_health["ok"]:
                        raise BenchError("cleanup state/health read failed")
                    cleanup = "drive_reported_standstill"
                    if handle.terminal is not None and not handle.released:
                        released = console.command("release", operation_id=handle.operation_id, timeout_s=timeout_s)
                        if not released["ok"]:
                            raise BenchError(f"local {label} result release failed")
                except BaseException as exc:
                    cleanup_error = str(exc) or "cleanup interrupted"
            else:
                cleanup_error = "framing unavailable; no cleanup command sent"
        if terminal is None and handle is not None:
            terminal = handle.terminal  # It may have arrived interleaved with cleanup.
        console.emit("summary", mode=command,
                     **({"homes_attempted": 1, "home_result": terminal} if command == "home" else
                        {"velocities_attempted": 1, "velocity_result": terminal} if command == "velocity" else
                        {"moves_attempted": 1, "move_result": terminal}),
                     retained_inspection=inspected, cleanup_policy=cleanup_stop, cleanup=cleanup,
                     stop_result=stopped, cleanup_attempts=cleanup_attempts, final_state=final_state, final_health=final_health,
                     physical_observation="not_supplied", ok=failure is None and cleanup_error is None,
                     error=failure, cleanup_error=cleanup_error)
        if failure is None and cleanup_error is not None:
            raise BenchError(cleanup_error)


def home_campaign(console: Console, *, home_args: tuple[str, ...], facts: tuple[str, ...],
                  wiring: tuple[tuple[str, str], ...], cleanup_stop: str, timeout_s: float, address: int) -> None:
    """Declare wiring, take the reads, install exactly the stated facts, then one home.

    Facts come only from the caller. With none stated nothing is installed, and the
    firmware answers the home itself. A refused install stops here with no motion.
    """
    for terminal, state in wiring:
        if not console.command("wiring", host_args=(terminal, state), timeout_s=timeout_s)["ok"]:
            raise BenchError(f"wiring {terminal} {state} rejected")
    if facts:
        for read in ("read-config", "read-state", "home-read"):
            result = console.command(read, address=address, timeout_s=timeout_s)
            if not result["ok"]:
                raise BenchError(f"{read} failed before home qualification: " + str(result.get("result", result.get("outcome"))))
        result = console.command("home-qualification-install", host_args=(*home_args[:4], *facts), timeout_s=timeout_s)
        if not result["ok"]:
            raise BenchError("home qualification refused: " + str(result.get("result")) +
                             "".join(f" {name}={result[name]}" for name in ("fact", "read_first") if name in result))
    move_campaign(console, command="home", move_args=None, home_args=home_args,
                  cleanup_stop=cleanup_stop, timeout_s=timeout_s, address=address)


def velocity_campaign(console: Console, *, velocity_args: tuple[str, ...], cleanup_stop: str,
                      timeout_s: float, address: int) -> None:
    """One finite velocity attempt; explicit stop cleanup on success or failure.

    Firmware owns the admitted duration; this host never sends a replay or a
    keepalive loop. Broken framing retains unknown stop and prevents more I/O.
    """
    parsed = velocity_arguments(velocity_args)
    if timeout_s * 1000000 <= parsed["duration_us"]:
        raise ValueError("velocity command timeout must exceed finite duration and leave stop time")
    move_campaign(console, command="velocity", move_args=None, velocity_args=velocity_args,
                  cleanup_stop=cleanup_stop, timeout_s=timeout_s, address=address)


def state_health_campaign(console: Console, *, count: int, interval_s: float, timeout_s: float, address: int) -> None:
    """Stationary non-consuming checks; no motor setting/action or hidden replay."""
    if type(count) is not int or not 1 <= count <= 1_000_000:
        raise ValueError("invalid campaign count")
    if not math.isfinite(interval_s) or not 0 <= interval_s <= 60:
        raise ValueError("interval must be finite and within 0..60 seconds")
    positive(timeout_s, "command timeout")
    if type(address) is not int or not 1 <= address <= 247:
        raise ValueError("ESS read address must be within 1..247")
    polling = console.command("monitor", timeout_s=timeout_s)
    if not polling["ok"] or polling["enabled"]:
        raise BenchError("disable observation polling explicitly before this stationary campaign")
    typed_read_campaign(console, kind="config", timeout_s=timeout_s, address=address)
    passed = 0
    failure = None
    try:
        for index in range(count):
            handle = console.begin("read-state", address=address, timeout_s=timeout_s)
            terminal = console.wait(handle)
            if not terminal["ok"]:
                raise BenchError("health check failed: " + str(terminal.get("outcome")))
            for control in ("result", "release"):
                remaining = handle.deadline - console.clock()
                positive(remaining, "remaining state-read " + control + " budget")
                result = console.command(control, operation_id=handle.operation_id, timeout_s=remaining)
                if not result["ok"]:
                    raise BenchError("state-read " + control + " was rejected")
            status = successful(console, "status", timeout_s)
            health = successful(console, "health", timeout_s)
            if "state_blocks" not in status or "state_blocks" not in health:
                raise BenchError("state observation cache is unavailable")
            for block_index, (previous, later) in enumerate(zip(status["state_blocks"], health["state_blocks"])):
                step = terminal["steps"][0]  # one 0x0006/7 reply carries every block
                expected = terminal["state_blocks"][block_index]
                for cached in (previous, later):
                    if (not cached["valid"] or cached["value"] != expected
                            or any(cached[key] != terminal[key] for key in ("target", "address", "generation"))
                            or cached["operation_id"] != handle.operation_id
                            or cached["last_success_us"] != step["latest_us"]
                            or cached["observed_latest_us"] != step["latest_us"]
                            or cached["delivered_us"] != step["delivered_us"]
                            or not step["attempted_us"] <= cached["observed_earliest_us"] <= step["earliest_us"]):
                        raise BenchError("state observation cache does not match completed refresh")
                for key in ("value", "last_success_us", "observed_earliest_us", "observed_latest_us", "delivered_us"):
                    if previous[key] != later[key]:
                        raise BenchError("passive health query changed observation evidence")
                if later["age_us"] < previous["age_us"]:
                    raise BenchError("passive health query rejuvenated observation age")
            passed += 1
            if index + 1 < count:
                console.sleep(interval_s)
    except BaseException as exc:
        failure = str(exc) or "interrupted"
        raise
    finally:
        console.emit("summary", mode="state-health", checks_attempted=passed + (failure is not None),
                     checks_passed=passed, ok=failure is None and passed == count, error=failure)


def discovery_campaign(console, *, tokens: tuple[str, ...], timeout_s: float, cross_boundary: bool = False) -> dict:
    """One scan, finite local inspections, no retry or automatic recovery.

    ``cross_boundary`` is the operator's explicit choice to run the documented
    reuse boundary after a past-silent scan that recorded silence: one
    ``recover``, ``discover restore``, then ``discover finish``. Any other
    interlock still ends the campaign for explicit repair."""
    selected = discovery_arguments(tokens)
    if selected["action"] != "begin":
        raise ValueError("discovery campaign requires bounded scan candidates")
    limit = selected.get("overall-ms", 5000) / 1000 + timeout_s
    deadline = console.clock() + limit
    scans = 0
    result = console.command("discover", host_args=tokens, timeout_s=timeout_s)
    if not result["ok"]:
        raise BenchError("discovery admission refused: " + str(result.get("result")))
    scan = result["scan"]
    # Polls are local cached inspection, bounded independently of motor requests.
    # A runner/restore interlock needs the operator's explicit repair sequence.
    while scan["phase"] not in (4, 5):
        if console.clock() >= deadline or scans >= 1500:
            if console.synchronized:
                console.command("discover", host_args=("cancel",), timeout_s=timeout_s)
            raise BenchError("discovery inspection budget exhausted; cancellation requested without replay")
        console.sleep(.05)
        result = console.command("discover", host_args=("inspect",), timeout_s=min(timeout_s, max(.001, deadline-console.clock())))
        if not result["ok"]:
            raise BenchError("discovery inspection failed")
        scan = result["scan"]
        scans += 1
    console.emit("discovery_summary", scan=scan, inspections=scans, restored=scan["restored"],
                 interlocked=scan["phase"] == 4, ok=scan["phase"] == 5 and scan["outcome"] == 1)
    if scan["phase"] == 4 and cross_boundary and scan.get("boundary_required") and scan["outcome"] == 1:
        recovered = console.command("recover", timeout_s=timeout_s)
        console.emit("discovery_boundary", recovery=recovered, automatic_retry=False)
        if not recovered["ok"]:
            raise BenchError("discovery boundary recovery failed; partial findings retained")
        restored = console.command("discover", host_args=("restore",), timeout_s=timeout_s)
        while restored["ok"] is False and restored.get("result") == "recovery_required" and scans < 1500:
            # Restoration waits for the boundary recovery to be observed; inspect, never resend recover.
            console.sleep(.05); scans += 1
            restored = console.command("discover", host_args=("inspect",), timeout_s=timeout_s)
            if restored["scan"]["phase"] == 4 and restored["scan"].get("boundary_crossed"):
                restored = console.command("discover", host_args=("restore",), timeout_s=timeout_s)
        scan = restored["scan"]
        while scan["phase"] != 5 and scans < 1500 and console.clock() < deadline + timeout_s:
            console.sleep(.05); scans += 1
            scan = console.command("discover", host_args=("inspect",), timeout_s=timeout_s)["scan"]
        console.emit("discovery_restored", scan=scan, inspections=scans)
    if scan["phase"] == 4:
        raise BenchError("discovery stopped with retained partial results and host/transport interlock; explicit repair required")
    if scan["outcome"] != 1:
        raise BenchError("discovery did not complete its requested candidates; partial findings retained: " + str(scan["outcome"]))
    finished = console.command("discover", host_args=("finish",), timeout_s=timeout_s)
    if not finished["ok"]:
        raise BenchError("discovery findings release refused")
    return scan


def open_port(name: str, baud: int, timeout_s: float):
    try:
        import serial
    except ImportError as exc:
        raise BenchError("pyserial is required: python -m pip install pyserial") from exc
    port = serial.Serial()
    port.port = name
    port.baudrate = baud
    port.timeout = 0
    port.write_timeout = min(timeout_s, 2.0)
    port.rtscts = False
    port.dsrdtr = False
    port.dtr = False
    port.rts = False
    port.open()
    return port


def profile_archive_campaign(console: Console, *, action: str, path: Path, address: int,
                             timeout_s: float, wiring: tuple[tuple[str, str], ...] = (),
                             candidate: dict | None = None, input_facts: str | None = None) -> dict:
    """Export checked raw data, or stage one file candidate after fresh live reads.

    input_facts="configure" states four CONFIGURE records from fresh reads just
    before the stage, as connected terminals require; never for export."""
    if action not in ("export", "stage") or type(address) is not int or not 1 <= address <= 247:
        raise ValueError("invalid position-profile archive action/address")
    positive(timeout_s, "profile archive timeout")
    if action == "stage":
        candidate = load_profile_archive(path) if candidate is None else profile_archive(candidate, stage=True)
        if candidate["address"] != address:
            raise ValueError("position-profile archive address differs from --address")
    elif wiring or input_facts or Path(path).exists():
        raise ValueError("profile export needs a new file and takes no wiring declarations or input facts")
    if input_facts not in (None, "configure"):
        raise ValueError("profile stage input facts are CONFIGURE records")
    for pair in wiring:
        wiring_arguments(tuple(pair))
    deadline = console.clock() + timeout_s
    def remaining():
        value = deadline - console.clock()
        if value <= 0:
            raise BenchError("profile archive deadline expired; no write replay")
        return value
    def command(name, **kwargs):
        result = console.command(name, timeout_s=remaining(), **kwargs)
        if not result["ok"]:
            raise BenchError(name + " refused before profile archive transfer: " + str(result.get("result", result.get("outcome"))))
        return result
    command("useaddr", address=address)
    for pair in wiring:
        command("wiring", host_args=tuple(pair))
    config = command("read-config", address=address)["config"]
    identity = command("read-identity", address=address)["identity"]
    if not config["known"]["word_order"]:
        raise BenchError("profile archive requires known current word order")
    order = config["raw"]["word_order"]
    if candidate is not None and (candidate["order"] != order or
            ("model" in candidate and (candidate["model"] != identity["raw_model"] or
                                       candidate["firmware"] != identity["raw_version"]))):
        raise BenchError("profile archive order/model/firmware differs from fresh read")
    # Reuse the existing bounded read/inspect loop; it never repeats a write.
    from bench_motion import profile_snapshot
    snapshot = profile_snapshot(console, "read", remaining())
    if snapshot["address"] != address:
        raise BenchError("profile snapshot address differs from requested archive target")
    if action == "export":
        archive = dict(schema=PROFILE_ARCHIVE_SCHEMA, address=address, order=order,
                       words=list(snapshot["current"]), model=identity["raw_model"], firmware=identity["raw_version"])
        save_profile_archive(path, archive)
        console.emit("profile_archive", action=action, path=str(path), archive=archive, start_word_advisory=True, ok=True)
        return archive
    command("read-state", address=address)
    if input_facts:
        install_input_facts(console, address, input_facts, timeout_s=remaining())
    handle = console.begin("motion-profile-stage", host_args=profile_archive_arguments(candidate), timeout_s=remaining())
    result = console.wait(handle)  # Caller consumes/releases the retained result explicitly.
    console.emit("profile_archive", action=action, path=str(path), archive=candidate, start_word_advisory=True,
                 operation_id=handle.operation_id, result=result, ok=result["ok"])
    if not result["ok"]:
        raise BenchError("profile candidate failed: " + str(result.get("error", result.get("result"))))
    return result


def arguments(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True, help="standalone console port, e.g. COM13")
    parser.add_argument("--baud", type=int, default=115200, help="USB console baud, not motor baud")
    parser.add_argument("--address", type=int, default=1, help="target unicast address 1..247")
    parser.add_argument("--log", type=Path, required=True, help="new JSONL evidence file")
    parser.add_argument("--timeout", type=float, default=3.0, help="each command deadline in seconds")
    parser.add_argument("--startup", type=float, default=0.5, help="bounded boot-log collection in seconds")
    parser.add_argument("--debug", choices=("off", "raw", "decoded"), default=None,
                        help="observe the ordinary campaign on this connection, then restore the previous display mode")
    sub = parser.add_subparsers(dest="mode", required=True)
    sub.add_parser("profile-list", help="compiled manufacturer/profile inventory; no motor traffic")
    sub.add_parser(tl57.COMMAND, help="one TL57 responder probe on the active serial tuple")
    sub.add_parser(lc57.COMMAND, help="one LC57BK responsiveness probe on the active serial tuple")
    discovery_help = ("[profile ess_rs|lichuan_lc57bk_rs485|lichuan_tl57_rs485 | manufacturer stepperonline] [addresses FIRST LAST] "
                      "[tuple BAUD FORMAT] (up to four distinct reviewed tuples) [query-ms 1..5000] "
                      "[overall-ms 1..60000] [requests 1..256] [results 1..8] [identity] [past-silent]. "
                      "Defaults: selected endpoint/current tuple, 500 ms/query, 5000 ms overall, "
                      "16 requests, 8 results, no identity refinement or retries. Console input is "
                      "128 bytes/22 tokens including correlation and command. past-silent: one tuple, "
                      "records zero-RX addresses, one settle per silence; silence ends needing recover, restore, finish. "
                      "Controls: inspect, cancel, restore, finish. Interlocks require explicit repair.")
    discover = sub.add_parser("discover", help="one bounded scan action; inspect/cancel/restore/finish retain evidence", description=discovery_help)
    discover.add_argument("discovery_tokens", nargs="*")
    discovery_check = sub.add_parser("discovery-check", help="one finite ESS scan, bounded inspection and explicit result release", description=discovery_help)
    discovery_check.add_argument("--cross-boundary", action="store_true",
                                 help="after a past-silent scan with silence, run recover, discover restore, finish")
    discovery_check.add_argument("discovery_tokens", nargs="*")
    sub.add_parser("probe", help="one model-register read and cached observations")
    host = sub.add_parser("host", help="one host-only serial query or explicit tuple change; no motor writes")
    host.add_argument("host_tokens", nargs="*")
    bench = sub.add_parser("bench", help="bench fixture outputs/input: show | on OUTPUT HOLD_MS | off [OUTPUT] | clear; "
                                         "on runs the shared-output interlock first (fresh reads of drives 1, 2, 4)")
    bench.add_argument("bench_tokens", nargs="*")
    bench.add_argument("--max-age-ms", type=int, default=1000,
                       help="on: interlock read-age backstop in ms (default 1000, decision D14)")
    communication = sub.add_parser("communication", help="one explicit communication session action; no retries/save/restart")
    communication.add_argument("communication_tokens", nargs="*")
    persistence = sub.add_parser("persistence", help="one explicit SAVE session action or witness step, no retries or power control")
    persistence.add_argument("persistence_tokens", nargs="*")
    persistence_check = sub.add_parser("persistence-check", help="finite plan, optional one persistence write and explicit read verification")
    persistence_check.add_argument("persistence_kind", choices=("save","factory-restore"))
    persistence_check.add_argument("--execute", action="store_true")
    persistence_check.add_argument("--verify", action="store_true")
    persistence_check.add_argument("--finish", action="store_true")
    debug = sub.add_parser("debug", help="query or select non-consuming traffic display")
    debug.add_argument("debug_mode", nargs="?", choices=("off", "raw", "decoded"))
    motion_profile = sub.add_parser("motion-profile", help="read/restore a live snapshot or export/stage a host archive; never start motion")
    motion_profile.add_argument("motion_profile_action", choices=("read", "inspect", "restore", "forget", "export", "stage"))
    motion_profile.add_argument("archive_file", nargs="?", type=Path, help="new export file or existing stage file; start word is advisory")
    motion_profile.add_argument("--wiring", action="append", default=[], nargs=2, metavar=("TERMINAL", "STATE"),
                                help="explicit wiring declaration for stage; never imported from the archive")
    motion_profile.add_argument("--input-facts", choices=SETTINGS_INPUT_PURPOSES[:1],
                                help="stage: state four CONFIGURE records from fresh reads before the stage (connected terminals)")
    commissioning = sub.add_parser("communication-check", help="finite preview, optional one write and explicitly selected confirmation")
    commissioning.add_argument("field", choices=("address", "baud", "format"))
    commissioning.add_argument("value")
    commissioning.add_argument("--execute", action="store_true", help="attempt the previewed write when actual prerequisites and route exist")
    commissioning.add_argument("--confirm", choices=("before", "requested"), help="explicit host selection and one read after successful write")
    commissioning.add_argument("--finish", action="store_true", help="release commissioning ownership only after successful chosen confirmation")
    host_check = sub.add_parser("host-check", help="finite deliberate host mismatch/read/recover/restore; no read replay")
    host_check.add_argument("--baud", dest="host_baud", type=int, required=True, choices=HOST_BAUDS)
    host_check.add_argument("--fmt", required=True, choices=HOST_FORMATS)
    sub.add_parser("capture-read", help="one fixed 0x0130/16-word timing-fixture read")
    sub.add_parser("experiment-read", help="D8: one read of 0x003B/2 (collision words); access evidence only, no write")
    exception_read = sub.add_parser("read-exception", help="one documented exception example read (3, 5 or 6); no write")
    exception_read.add_argument("code", choices=("3", "5", "6"))
    for name in ACTION_COMMANDS:
        action = sub.add_parser(name, help="one explicit action attempt; never retried")
        if name == "stop":
            action.add_argument("stop_policy", choices=("normal", "fast"))
        if name == "motor-release":
            action.add_argument("--after-stop", type=int, help="exact retained stop ID; its target overrides --address")
            action.add_argument("--mechanics-permit-release", action="store_true")
            action.add_argument("--triggers-inhibited", action="store_true")
    typed = sub.add_parser("typed-read", help="typed identity/configuration/state/velocity/homing-parameter reads, retained inspection and release")
    typed.add_argument("--kind", choices=(*TYPED_WINDOWS, "both"), default="both")
    interrupt = sub.add_parser("position-interrupt", help="one qualified stored-profile retrigger of an existing operation; ACK-only, never replayed")
    interrupt.add_argument("original_operation_id")
    for name in MOVE_COMMANDS:
        move = sub.add_parser(name, help="one finite move with explicit stop cleanup; never replayed")
        move.add_argument("value", help="exact integer/decimal/fraction coordinate")
        move.add_argument("unit", choices=("turn", "deg", "rad") if name == "move-angle" else ("steps", "fullsteps", "counts", "turn", "deg", "rad", "mm"))
        move.add_argument("frame", choices=("motor", "load") if name == "move-angle" else ("native", "motor", "load"))
        if name == "move-angle":
            move.add_argument("path", choices=("positive", "negative", "shortest"))
            move.add_argument("tie", choices=("reject", "positive", "negative"))
        move.add_argument("native_rpm", help="positive exact integer native motor rpm")
        move.add_argument("ramp", choices=("configured",))
        move.add_argument("--setup", choices=("write", "verify", "stored"), help="write all parameters (default), read and update differences, or trust stored parameters")
        move.add_argument("--round", choices=("exact", "nearest", "zero", "floor", "ceil"))
        move.add_argument("--maximum-error", default="0", help="exact maximum native quantization error")
        move.add_argument("--approximation-error", help="explicit positive native error allowance for radians")
        if name == "move-relative": move.add_argument("--basis", choices=("actual", "commanded", "queued"))
        move.add_argument("--cleanup-stop", required=True, choices=("normal", "fast"))
    home = sub.add_parser("home", help="one home attempt with explicit stop cleanup: methods 33, 34, 35; switch methods need --fact inputs and --wiring")
    home.add_argument("method")
    home.add_argument("search_native")
    home.add_argument("return_native")
    home.add_argument("ramp_native")
    home.add_argument("offset", choices=("zero",))
    home.add_argument("--cleanup-stop", required=True, choices=("normal", "fast"))
    home.add_argument("--fact", dest="facts", action="append", default=[], choices=HOME_FACTS,
                      help="commissioning fact you state for this installation; repeat for each. None is ever assumed")
    home.add_argument("--wiring", action="append", default=[], nargs=2, metavar=("TERMINAL", "STATE"),
                      help="declare one terminal's wiring first, for example x0 connected")
    velocity = sub.add_parser("velocity", help="one finite signed velocity with explicit stop cleanup; never replayed")
    sub.add_parser("driver-read", help="one checked four-window drive-settings read with retained inspection; no writes")
    segment = sub.add_parser("segment", help="indexed stored record read/update; no external execution")
    segment.add_argument("segment_tokens", nargs="+")
    tuning = sub.add_parser("tuning", help="one named native tuning read or exact qualified setting attempt; no gain sweep or replay")
    tuning.add_argument("tuning_tokens", nargs="+", help="filters|current-loop|la|collision read|set FIELD INTEGER ...")
    control = sub.add_parser("control", help="one explicit stopped native control read or settings attempt; never replayed")
    control.add_argument("control_tokens", nargs="+", help="read | set FIELD INTEGER ...; algorithm open-loop|algorithm-1")
    io = sub.add_parser("io", help="one explicit typed IO read or settings attempt with retained inspection; never replayed")
    io.add_argument("io_tokens", nargs="+", help="read | set FIELD VALUE ...; none assigns documented function zero")
    velocity.add_argument("value", help="exact integer/decimal/fraction velocity")
    velocity.add_argument("unit", choices=("rpm", "steps/s", "fullsteps/s", "counts/s", "turn/s", "turns/s", "deg/s", "rad/s", "mm/s"))
    velocity.add_argument("frame", choices=("native", "motor", "load"))
    velocity.add_argument("duration_ms", type=int)
    velocity.add_argument("ramp", choices=("configured", "accel"))
    velocity.add_argument("stop", choices=("normal", "fast"))
    velocity.add_argument("--acceleration", nargs=3, metavar=("ACC", "DEC", "UNIT"),
                          help="with ramp accel: positive magnitudes and rpm/s or UNIT/s2; the core maps them to ramp words")
    velocity.add_argument("--ramp-round", choices=("exact", "nearest", "zero", "floor", "ceil"))
    velocity.add_argument("--round", choices=("exact", "nearest", "zero", "floor", "ceil"))
    velocity.add_argument("--maximum-error", default="0")
    velocity.add_argument("--approximation-error")
    velocity.add_argument("--cleanup-stop", required=True, choices=("normal", "fast"))
    for mode, default_count, default_interval, description in (
        ("stress", 100, 0.1, "explicit repeated probes"),
        ("state-health", 5, 0.1, "stationary state/health refresh, retained checks and passive cache age"),
        ("watch", 60, 1.0, "cached status/health/memory only; no motor traffic"),
        ("load", 100, 0.1, "read-only probes with explicit competing host workload"),
    ):
        child = sub.add_parser(mode, help=description)
        child.add_argument("--count", type=int, default=default_count)
        child.add_argument("--interval", type=float, default=default_interval)
        if mode == "load":
            child.add_argument("--capture-read", action="store_true",
                               help="use fixed 37-byte read replies instead of model probes")
            child.add_argument("--work-us", type=int, default=0,
                               help="competing task work per 10 ms period, 0..5000 us")
            child.add_argument("--owner-delay-us", type=int, default=0,
                               help="active transaction service delay, 0..20000 us")
            child.add_argument("--console-bytes", type=int, default=0,
                               help="competing console payload per 10 ms, 0..256 bytes")
    result = parser.parse_args(argv)
    if result.mode == "debug" and result.debug is not None:
        parser.error("use either the debug command or --debug with an ordinary campaign")
    if not 1 <= result.baud <= 4_000_000:
        parser.error("baud must be within 1..4000000")
    if not 1 <= result.address <= 247:
        parser.error("address must be within 1..247")
    if not math.isfinite(result.timeout) or not 0.1 <= result.timeout <= 60:
        parser.error("timeout must be finite and within 0.1..60 seconds")
    if not math.isfinite(result.startup) or not 0.01 <= result.startup <= 60:
        parser.error("startup must be finite and within 0.01..60 seconds")
    result.count = getattr(result, "count", 1)
    result.interval = getattr(result, "interval", 0.0)
    if not 1 <= result.count <= 1_000_000:
        parser.error("count must be within 1..1000000")
    if not math.isfinite(result.interval) or not 0 <= result.interval <= 60:
        parser.error("interval must be finite and within 0..60 seconds")
    result.move_args = None
    result.host_args = None
    if result.mode == "motor-release":
        qualified = result.after_stop is not None
        if (qualified and (not 1 <= result.after_stop <= 0xFFFFFFFF or
                          not result.mechanics_permit_release or not result.triggers_inhibited)) or (
                not qualified and (result.mechanics_permit_release or result.triggers_inhibited)):
            parser.error("--after-stop requires an exact stop ID and both explicit fact flags")
    if result.mode == "debug":
        result.host_args = (result.debug_mode,) if result.debug_mode else ()
    if result.mode == "motion-profile":
        result.profile_candidate = None
        action = result.motion_profile_action
        if (action in ("export", "stage")) != (result.archive_file is not None):
            parser.error("motion-profile export/stage require a file; other actions take none")
        if result.wiring and action != "stage":
            parser.error("motion-profile --wiring applies only to stage")
        if result.input_facts and action != "stage":
            parser.error("motion-profile --input-facts applies only to stage")
        try:
            for pair in result.wiring:
                wiring_arguments(tuple(pair))
            if action == "stage":
                result.profile_candidate = load_profile_archive(result.archive_file)
                if result.profile_candidate["address"] != result.address:
                    raise ValueError("position-profile archive address differs from --address")
            elif action == "export" and result.archive_file.exists():
                raise ValueError("profile export will not replace an existing file")
        except (OSError, ValueError, UnicodeError) as exc:
            parser.error(str(exc))
        result.host_args = (action,) if action not in ("export", "stage") else None
    if result.mode == "communication":
        result.host_args = tuple(result.communication_tokens)
        try: communication_arguments(result.host_args)
        except ValueError as exc: parser.error(str(exc))
    if result.mode in ("discover", "discovery-check"):
        result.host_args=tuple(result.discovery_tokens)
        try:
            selected=discovery_arguments(result.host_args)
            if result.mode == "discovery-check" and selected["action"] != "begin":
                raise ValueError("discovery-check starts one scan; controls use discover")
        except ValueError as exc:parser.error(str(exc))
    if result.mode == "persistence":
        result.host_args=tuple(result.persistence_tokens)
        try:persistence_arguments(result.host_args)
        except ValueError as exc:parser.error(str(exc))
    if result.mode == "persistence-check":
        if (result.verify or result.finish) and not result.execute or result.finish and not result.verify:
            parser.error("--verify requires --execute; --finish requires --verify")
    if result.mode == "communication-check":
        try: communication_arguments(("plan", result.field, result.value, str(result.address)))
        except ValueError as exc: parser.error(str(exc))
        if (result.confirm or result.finish) and not result.execute:
            parser.error("--confirm/--finish require --execute")
        if result.finish and not result.confirm:
            parser.error("--finish requires --confirm")
    if result.mode == "host":
        result.host_args = tuple(result.host_tokens)
        try: host_arguments(result.host_args)
        except ValueError as exc: parser.error(str(exc))
    if result.mode == "bench":
        result.host_args = tuple(result.bench_tokens)
        try: bench_arguments(result.host_args)
        except ValueError as exc: parser.error(str(exc))
    if result.mode == "position-interrupt":
        result.host_args = (result.original_operation_id,)
        try: position_interrupt_arguments(result.host_args)
        except ValueError as exc: parser.error(str(exc))
    if result.mode in MOVE_COMMANDS:
        tokens = [result.value, result.unit, result.frame]
        if result.mode == "move-angle": tokens.extend((result.path, result.tie))
        tokens.extend((result.native_rpm, result.ramp))
        if result.setup: tokens.extend(("setup", result.setup))
        if getattr(result, "basis", None): tokens.extend(("basis", result.basis))
        if result.round: tokens.extend(("round", result.round, result.maximum_error))
        elif result.maximum_error != "0" or result.approximation_error:
            parser.error("numerical allowances require an explicit --round policy")
        if result.approximation_error: tokens.extend(("approx", result.approximation_error))
        result.move_args = tuple(tokens)
        try: move_arguments(result.mode[5:], result.move_args)
        except ValueError as exc: parser.error(str(exc))
    result.home_args = None
    if result.mode == "home":
        result.home_args = (result.method, result.search_native, result.return_native, result.ramp_native, result.offset)
        result.home_facts = tuple(result.facts)
        result.home_wiring = tuple(tuple(pair) for pair in result.wiring)
        try:
            method = home_arguments(result.home_args)[0]
            qualification_arguments("home-qualification-install", (*result.home_args[:4], *result.home_facts))
            for pair in result.home_wiring: wiring_arguments(pair)
        except ValueError as exc: parser.error(str(exc))
        if method not in (33, 34, 35) and method not in SWITCH_HOME_METHODS:
            parser.error("home supports methods 33, 34, 35 and explicitly wired switch methods")
        if method in SWITCH_HOME_METHODS and ("inputs" not in result.home_facts or not result.home_wiring):
            parser.error("a switch method needs --fact inputs and an explicit --wiring declaration")
    result.velocity_args = None
    if result.mode == "velocity":
        if (result.ramp == "accel") != (result.acceleration is not None) or (result.ramp_round and result.ramp != "accel"):
            parser.error("ramp accel needs --acceleration ACC DEC UNIT; --ramp-round needs ramp accel")
        tokens = [result.value, result.unit, result.frame, str(result.duration_ms), result.ramp,
                  *(result.acceleration or ()), result.stop]
        if result.round: tokens.extend(("round", result.round, result.maximum_error))
        elif result.maximum_error != "0" or result.approximation_error:
            parser.error("numerical allowances require explicit --round policy")
        if result.approximation_error: tokens.extend(("approx", result.approximation_error))
        if result.ramp_round: tokens.extend(("ramp-round", result.ramp_round))
        result.velocity_args = tuple(tokens)
        try:
            parsed = velocity_arguments(result.velocity_args)
            if result.timeout * 1000000 <= parsed["duration_us"]: raise ValueError("timeout must exceed velocity duration and leave stop time")
        except ValueError as exc: parser.error(str(exc))
    result.driver_args = None
    if result.mode == "segment":
        result.driver_args = tuple(result.segment_tokens)
        try: segment_arguments(result.driver_args)
        except ValueError as exc: parser.error(str(exc))
    if result.mode == "tuning":
        result.driver_args = tuple(result.tuning_tokens)
        try: tuning_arguments(result.driver_args)
        except ValueError as exc: parser.error(str(exc))
    if result.mode == "control":
        result.driver_args = tuple(result.control_tokens)
        try: driver_arguments(result.driver_args, "control_settings")
        except ValueError as exc: parser.error(str(exc))
    if result.mode == "io":
        result.driver_args = tuple(result.io_tokens)
        try: driver_arguments(result.driver_args, "io")
        except ValueError as exc: parser.error(str(exc))
    result.load = None
    if result.mode == "load":
        result.load = (result.work_us, result.owner_delay_us, result.console_bytes)
        try:
            check_load(result.load)
        except ValueError as exc:
            parser.error(str(exc))
    return result


def main(argv: list[str] | None = None) -> int:
    args = arguments(argv)
    port = None
    try:
        with args.log.open("x", encoding="utf-8", newline="\n") as stream:
            evidence = Evidence(stream)
            evidence("session", port=args.port, console_baud=args.baud, mode=args.mode,
                     address=args.address, requested_count=args.count, timeout_s=args.timeout,
                     load_settings=args.load)
            try:
                port = open_port(args.port, args.baud, args.timeout)
                console = Console(port, on_event=evidence)
                console.drain_startup(args.startup)
                console.identify(timeout_s=args.timeout)
                with debug_session(console, args.debug, args.timeout):
                    if args.mode == "debug":
                        result = console.command("debug", host_args=args.host_args, timeout_s=args.timeout)
                        if not result["ok"]:
                            raise BenchError("debug command failed")
                    elif args.mode == "motion-profile":
                        if args.motion_profile_action in ("export", "stage"):
                            profile_archive_campaign(console, action=args.motion_profile_action, path=args.archive_file,
                                address=args.address, timeout_s=args.timeout, wiring=tuple(map(tuple, args.wiring)),
                                candidate=args.profile_candidate, input_facts=args.input_facts)
                        else:
                            result = console.command("motion-profile", host_args=args.host_args, timeout_s=args.timeout)
                            if not result["ok"]:
                                raise BenchError("motion-profile command failed: " + str(result.get("result")))
                    elif args.mode == "experiment-read":
                        result = console.command("experiment-read", address=args.address, timeout_s=args.timeout)
                        if not result["ok"]:
                            raise BenchError("experiment-read failed: " + str(result.get("outcome", result.get("result"))))
                    elif args.mode == "read-exception":
                        result = console.command("read-exception", host_args=(args.code,), address=args.address,
                                                 timeout_s=args.timeout)
                        if not result["ok"]:
                            raise BenchError("read-exception got no reply: " + str(result.get("outcome", result.get("result"))))
                    elif args.mode in (lc57.COMMAND, tl57.COMMAND):
                        result = console.command(args.mode, address=args.address, timeout_s=args.timeout)
                        if not result["ok"]:
                            raise BenchError(args.mode + " failed: " + str(result.get("outcome", result.get("result"))))
                    elif args.mode in ("discover", "profile-list"):
                        result = console.command(args.mode, host_args=args.host_args if args.mode=="discover" else None, timeout_s=args.timeout)
                        if not result["ok"]:
                            raise BenchError("discovery command refused: " + str(result.get("result")))
                    elif args.mode == "discovery-check":
                        discovery_campaign(console,tokens=args.host_args,timeout_s=args.timeout,
                                           cross_boundary=args.cross_boundary)
                    elif args.mode == "communication":
                        result = console.command("communication", host_args=args.host_args, timeout_s=args.timeout)
                        if not result["ok"]:
                            raise BenchError("communication command failed: " + str(result.get("result")))
                    elif args.mode == "persistence":
                        if args.host_args and args.host_args[0] in PERSISTENCE_WITNESS:
                            import bench_persistence
                            bench_persistence.witness_step(console, args.host_args, args.timeout)
                        else:
                            result = console.command("persistence", host_args=args.host_args, timeout_s=args.timeout)
                            if not result["ok"]:
                                raise BenchError("persistence command refused")
                    elif args.mode == "persistence-check":
                        persistence_campaign(console,kind=args.persistence_kind,timeout_s=args.timeout,
                            execute=args.execute,verify=args.verify,finish=args.finish)
                    elif args.mode == "communication-check":
                        communication_campaign(console, field=args.field, value=args.value, address=args.address,
                                               timeout_s=args.timeout, execute=args.execute, confirm=args.confirm, finish=args.finish)
                    elif args.mode == "host":
                        result = console.command("host", host_args=args.host_args, timeout_s=args.timeout)
                        if not result["ok"]:
                            raise BenchError("host command failed: " + str(result.get("result")))
                    elif args.mode == "bench":
                        if args.host_args[:1] == ("on",):
                            # Every harness ON goes through the shared-output interlock (wired bench 04).
                            import bench_records
                            interlock_record = {"max_age_ms": args.max_age_ms, "running_members": []}
                            try:
                                result = bench_records.bench_on(console, args.host_args[1], int(args.host_args[2]),
                                                                interlock_record, timeout_s=args.timeout)
                            finally:
                                console.emit("interlock", entries=interlock_record.get("interlock", []))
                        else:
                            result = console.command("bench", host_args=args.host_args, timeout_s=args.timeout)
                        if not result["ok"]:
                            raise BenchError("bench command failed: " + str(result.get("result")))
                    elif args.mode == "host-check":
                        host_check_campaign(console, baud=args.host_baud, fmt=args.fmt,
                                            timeout_s=args.timeout, address=args.address)
                    elif args.mode in ACTION_COMMANDS:
                        if args.mode == "motor-release" and args.after_stop is not None:
                            result = console.release_after_stop(args.after_stop,
                                mechanics_permit_release=args.mechanics_permit_release,
                                triggers_inhibited=args.triggers_inhibited, timeout_s=args.timeout)
                        else:
                            result = console.command(args.mode, timeout_s=args.timeout, address=args.address,
                                                     stop_policy=getattr(args, "stop_policy", None))
                        if not result["ok"]:
                            raise BenchError("action rejected or failed: " + str(result.get("result", result.get("outcome"))))
                    elif args.mode == "home":
                        home_campaign(console, home_args=args.home_args, facts=args.home_facts, wiring=args.home_wiring,
                                      cleanup_stop=args.cleanup_stop, timeout_s=args.timeout, address=args.address)
                    elif args.mode == "driver-read":
                        driver_read_campaign(console, timeout_s=args.timeout, address=args.address)
                    elif args.mode in ("io", "segment", "control", "tuning"):
                        driver_read_campaign(console, timeout_s=args.timeout, address=args.address, command=args.mode, driver_args=args.driver_args)
                    elif args.mode == "velocity":
                        velocity_campaign(console, velocity_args=args.velocity_args, cleanup_stop=args.cleanup_stop,
                                          timeout_s=args.timeout, address=args.address)
                    elif args.mode in MOVE_COMMANDS:
                        move_campaign(console, command=args.mode, move_args=args.move_args,
                                      cleanup_stop=args.cleanup_stop, timeout_s=args.timeout, address=args.address)
                    elif args.mode == "position-interrupt":
                        result = console.wait(console.begin(args.mode, host_args=args.host_args, timeout_s=args.timeout))
                        if result.get("outcome") != "acknowledged":
                            raise BenchError("position interruption rejected or failed: " + str(result.get("result", result.get("outcome"))))
                    else:
                        campaign(console, args.mode, count=args.count, interval_s=args.interval,
                                 timeout_s=args.timeout, address=args.address, load=args.load,
                                 typed_kind=getattr(args, "kind", "both"),
                                 read_command="capture-read" if getattr(args, "capture_read", False) else "probe")
            except (Exception, KeyboardInterrupt) as exc:
                evidence("failure", error=str(exc) or "interrupted", ok=False)
                raise
            finally:
                if port is not None:
                    port.close()
    except KeyboardInterrupt:
        print("Interrupted; no recovery or command replay was attempted.", file=sys.stderr)
        return 130
    except Exception as exc:
        print(f"Bench run stopped: {exc}", file=sys.stderr)
        return 1
    print(f"Completed {args.mode}: {args.count} iteration(s). Evidence: {args.log}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
