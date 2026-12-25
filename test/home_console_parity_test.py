"""Validate actual core/console homing terminals and reject forged provenance."""
import copy
import json
from pathlib import Path
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from bench_probe import ADMISSION_FAILURES, BenchError, Console, MAX_LINE, QUALIFICATION_ROUTES, unique_object, wire_crc
from bench_probe_test import check_fixture_routes

expected = {"current_origin", "index_origin", "stale_homed", "lost_trigger_ack", "cancelled", "deadline", "unconfirmed_trigger", "exception", "late_trigger_echo",
            "timing_unqualified", "drive_fault", "unexpected_activity", "nonzero_position", "delayed_completion_deadline", "wrong_function_exception"}
seen = set()
for line in subprocess.check_output([sys.argv[1], "--home-fixtures"], text=True, timeout=10).splitlines():
    fixture = json.loads(line, object_pairs_hook=unique_object)
    name, record = fixture["case"], fixture["record"]
    assert name in expected and name not in seen
    assert len(json.dumps(record, separators=(",", ":"))) < MAX_LINE
    Console._check_home(record, 1, None)
    check_fixture_routes(record)
    if name == "exception":
        assert record["status"] == "EXCEPTION" and record["execution"] == "rejected"
    if name == "wrong_function_exception":
        assert record["status"] == "FRAME_ERROR" and record["execution"] == "unknown"
    if record["ok"]:
        # A final zero reply closed on time can be delivered after the retained
        # request deadline. Its delivery never changes the physical outcome.
        delayed = copy.deepcopy(record)
        delayed["serviced_us"] = delayed["zero_evidence"][11] = record["deadline_us"] + 20
        Console._check_home(delayed, 1, None)
    for mutate in (lambda r: r.update(address=2), lambda r: r.update(configuration_generation=0),
                   lambda r: r["prerequisites"]["qualified_parameters"].__setitem__(0, 34),
                   lambda r: r["prerequisites"]["qualified_parameters"].__setitem__(1, 61),
                   lambda r: r["prerequisites"]["qualified_parameters"].__setitem__(2, 31),
                   lambda r: r["prerequisites"]["qualified_parameters"].__setitem__(3, 101),
                   lambda r: r["staging_words"].__setitem__(4, 1), lambda r: r["staging_evidence"].__setitem__(4, 8)):
        broken = copy.deepcopy(record); mutate(broken)
        try: Console._check_home(broken, 1, None)
        except BenchError: pass
        else: raise AssertionError((name, "forged homing accepted"))
    if record["ok"]:
        for mutate in (lambda r: r.update(homed_low_observed=False), lambda r: r["zero_evidence"].__setitem__(6, False),
                       lambda r: r["staging_evidence"].__setitem__(11, r["trigger_evidence"][11] + 1),
                       lambda r: r.update(ok=False, state="failed", completion="not_observed", outcome="deadline", uncertain=True)):
            broken = copy.deepcopy(record); mutate(broken)
            try: Console._check_home(broken, 1, None)
            except BenchError: pass
            else: raise AssertionError((name, "false transition accepted"))
        if record["method"] != 35:
            for field in ("activity_evidence", "low_evidence"):
                for index, value in ((3, 1), (6, 0x78)):
                    broken = copy.deepcopy(record)
                    raw = bytearray.fromhex(broken[field][2]); raw[index] = value
                    raw[-2:] = wire_crc(raw[:-2]).to_bytes(2, "little")
                    broken[field][2] = raw.hex()
                    try: Console._check_home(broken, 1, None)
                    except BenchError: pass
                    else: raise AssertionError((name, "faulted transition accepted", field))
            for field in ("activity_evidence", "low_evidence", "completion_evidence", "zero_evidence"):
                broken = copy.deepcopy(record); broken[field][0] = 1
                try: Console._check_home(broken, 1, None)
                except BenchError: pass
                else: raise AssertionError((name, "uncorrelated transition accepted", field))
    seen.add(name)
assert seen == expected
print(f"PASS: {len(seen)} actual core/console homing terminals accepted by Python")

expected_reads = {"success", "unknown", "implemented", "method18", "exception", "cancelled", "deadline"}
seen_reads = set()
for line in subprocess.check_output([sys.argv[1], "--home-read-fixtures"], text=True, timeout=10).splitlines():
    fixture = json.loads(line, object_pairs_hook=unique_object)
    name, record = fixture["case"], fixture["record"]
    assert name in expected_reads and name not in seen_reads, name
    assert len(json.dumps(record, separators=(",", ":"))) < MAX_LINE
    Console._check_typed_read(record, "homing_parameters", 1)
    check_fixture_routes(record, live_command="home-read")
    if record["ok"]:
        value = record["homing_parameters"]
        assert value["offset_word_order_resolution"] == 9
        assert value["offset_signed_resolution"] == 7
        assert value["offset_scale_resolution"] == 5
        assert value["method_support"] == {"success": "implemented", "unknown": "unknown",
                                            "implemented": "implemented", "method18": "implemented"}[name]
        for mutate in (lambda r: r["homing_parameters"].update(raw_offset_words=[1, 2]),
                       lambda r: r["homing_parameters"].update(offset_word_order_resolution=0),
                       lambda r: r["homing_parameters"].update(offset_signed_resolution=0),
                       lambda r: r["homing_parameters"].update(offset_scale_resolution=0),
                       lambda r: r["homing_parameters"].update(method_support="unsupported"),
                       lambda r: r.update(configuration_generation=0)):
            broken = copy.deepcopy(record); mutate(broken)
            try: Console._check_typed_read(broken, "homing_parameters", 1)
            except BenchError: pass
            else: raise AssertionError((name, "forged homing read accepted"))
    seen_reads.add(name)
assert seen_reads == expected_reads, (seen_reads, expected_reads)
print(f"PASS: {len(seen_reads)} actual core/console homing-parameter read terminals accepted by Python")

assert len(sys.argv) == 4, "both real application frontends are required"
frontend_records = []
origin_methods = (3, 4, 5, 6, 19, 20, 21, 22)
positive_methods = (7, 8, 9, 10, 23, 24, 25, 26)
negative_methods = (11, 12, 13, 14, 27, 28, 29, 30)
assisted_methods = positive_methods + negative_methods
for executable in sys.argv[2:]:
    records = [json.loads(line, object_pairs_hook=unique_object) for line in
               subprocess.check_output([executable, "--emit-console-results"], text=True, timeout=20).splitlines() if line.startswith("{")]
    records = [r for r in records if r.get("home") is True and r.get("command") == "result"]
    assert len(records) == 34 and [r["method"] for r in records] == [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 33, 34, 35, 24, 35, 35]
    for record in records:
        Console._check_home(record, 1, None)
        if record["ok"]:
            interrupted = copy.deepcopy(record)
            interrupted["interrupted_by_stop"] = True
            try: Console._check_home(interrupted, 1, None)
            except BenchError: pass
            else: raise AssertionError((record["method"], "interrupted home accepted as successful"))
            # Only auxiliary 7 with two zero words is independent of order.
            zero = copy.deepcopy(record)
            zero["prerequisites"]["offset_order"] = 1
            Console._check_home(zero, 1, None)
            for mutate in (lambda r: r["prerequisites"].update(auxiliary=6, offset_qualified=True, offset_order=1),
                           lambda r: r["zero_evidence"].__setitem__(3, 10),
                           lambda r: r.update(completion_observed_us=r["started_us"]),
                           lambda r: r.update(completion_observed_us=max(r[k][11] for k in
                                    ("trigger_evidence", "activity_evidence", "low_evidence"))),
                           lambda r: r.update(expected_position=1),
                           lambda r: r.update(end_known=False),
                           lambda r: r.update(end_position=1)):
                broken = copy.deepcopy(record); mutate(broken)
                try: Console._check_home(broken, 1, None)
                except BenchError: pass
                else: raise AssertionError((record["method"], "contradictory home evidence accepted"))
            if record["method"] != 35:
                # Auxiliary 7 still needs order 0 to stage a nonzero offset.
                moved = copy.deepcopy(record)
                moved["prerequisites"].update(offset_qualified=True, offset_order=0)
                moved["offset"] = -2000
                moved["staging_words"][4:] = [65535, 63536]
                Console._check_home(moved, 1, None)
                moved["prerequisites"]["offset_order"] = 1
                moved["staging_words"][4:] = [63536, 65535]
                try: Console._check_home(moved, 1, None)
                except BenchError: pass
                else: raise AssertionError("order-1 nonzero home accepted")
                # The same poll cannot report two different status words.
                broken = copy.deepcopy(record)
                assert broken["low_evidence"] == broken["activity_evidence"]
                raw = bytearray.fromhex(broken["low_evidence"][2])
                raw[6] = 0
                raw[-2:] = wire_crc(raw[:-2]).to_bytes(2, "little")
                broken["low_evidence"][2] = raw.hex()
                try: Console._check_home(broken, 1, None)
                except BenchError: pass
                else: raise AssertionError("contradictory low and activity from one poll accepted")
                # Split the witnesses into two steps with overlapping times.
                broken["polls"] += 1
                for field in ("activity_evidence", "completion_evidence", "last_observation", "zero_evidence"):
                    broken[field][0] += 1
                try: Console._check_home(broken, 1, None)
                except BenchError: pass
                else: raise AssertionError("out-of-order polls accepted")
        # JSON booleans/floats compare equal to Python integer method IDs.
        # Only an actual integer can identify the admitted native method.
        for method in (True, float(record["method"]), str(record["method"])):
            broken = copy.deepcopy(record); broken["method"] = method
            try: Console._check_home(broken, 1, None)
            except BenchError: pass
            else: raise AssertionError((record["method"], type(method).__name__, "non-integer method accepted"))
        assert record["qualification"]["observe_inputs"] and record["inputs_observed"]
        assert len(json.dumps(record, separators=(",", ":"))) < MAX_LINE
        if record["ok"] and record["method"] in (1, 2, 17, 18) + origin_methods + assisted_methods:
            # Required origin/limit activation is expected. These altered
            # samples test host evidence validation, not a physical edge trace.
            for level in ((1, 2, 3) if record["method"] in assisted_methods else (1,)):
                active = copy.deepcopy(record)
                active["qualification"]["raw_inputs"] = level
                active["raw_inputs"] = level
                for field in ("activity_evidence", "low_evidence", "completion_evidence", "last_observation"):
                    raw = bytearray.fromhex(active[field][2]); raw[8] = level
                    raw[-2:] = wire_crc(raw[:-2]).to_bytes(2, "little")
                    active[field][2] = raw.hex()
                Console._check_home(active, 1, None)
            # Keep the role summary consistent to reach method-specific checks.
            failures = ("wrong_function", "unwired", "absent_qualification")
            if record["method"] in assisted_methods:
                failures += ("missing_limit", "wrong_limit", "limit_unwired", "missing_origin")
            for failure in failures:
                broken = copy.deepcopy(record)
                if failure == "wrong_function":
                    wrong = 3 if record["method"] in (2, 18) else 2
                    broken["qualification"]["input_functions"][0] = wrong
                elif failure == "unwired":
                    broken["qualification"]["input_wiring"][0] = 1
                elif failure == "missing_limit": broken["qualification"]["input_functions"][1] = 0
                elif failure == "wrong_limit": broken["qualification"]["input_functions"][1] = 2 if record["method"] in negative_methods else 3
                elif failure == "limit_unwired": broken["qualification"]["input_wiring"][1] = 1
                elif failure == "missing_origin": broken["qualification"]["input_functions"][0] = 0
                else: del broken["qualification"]
                if "qualification" in broken:
                    q = broken["qualification"]; q["available_inputs"] = 0
                    for function, wiring in zip(q["input_functions"], q["input_wiring"]):
                        if function and wiring == 2: q["available_inputs"] |= 1 << (function - 1)
                try: Console._check_home(broken, 1, None)
                except BenchError: pass
                else: raise AssertionError((record["method"], failure, "invalid switch qualification accepted"))
            # Add a connected but initially inactive unexpected function,
            # then make it active only in a post-trigger witness.
            for field in ("activity_evidence", "low_evidence", "completion_evidence"):
                broken = copy.deepcopy(record)
                # Only a limit outside the path is a contradiction; an assigned origin never is.
                unexpected = 3 if record["method"] in positive_methods + (2, 18) else 2
                slot = 2 if record["method"] in assisted_methods else 1
                broken["qualification"]["input_functions"][slot] = unexpected
                broken["qualification"]["input_wiring"][slot] = 2
                broken["qualification"]["available_inputs"] |= 1 << (unexpected - 1)
                raw = bytearray.fromhex(broken[field][2]); raw[8] = 1 << slot
                raw[-2:] = wire_crc(raw[:-2]).to_bytes(2, "little")
                broken[field][2] = raw.hex()
                if field == "completion_evidence":
                    broken["last_observation"] = copy.deepcopy(broken[field])
                    broken["raw_inputs"] = 1 << slot
                try: Console._check_home(broken, 1, None)
                except BenchError: pass
                else: raise AssertionError((record["method"], field, "unexpected assigned sample accepted"))
        for mutate in (lambda r: r["qualification"].update(qualified_us=r["started_us"] + 1),
                       lambda r: r["qualification"].update(readback_observed_us=r["started_us"] + 1),
                       lambda r: r["qualification"].update(observe_inputs=False),
                       lambda r: r["prerequisites"].update(raw_motion=r["prerequisites"]["raw_motion"] | 0x8000),
                       lambda r: r.update(qualification_revoked=not r["qualification_revoked"])):
            broken = copy.deepcopy(record); mutate(broken)
            try: Console._check_home(broken, 1, None)
            except BenchError: pass
            else: raise AssertionError("forged application qualification accepted")
        if record["ok"]:
            fields = ("completion_evidence",) if record["method"] == 35 else ("activity_evidence", "low_evidence", "completion_evidence")
            for field in fields:
                for contradiction in ("unknown_motion", "assigned_input", "unknown_input"):
                    broken = copy.deepcopy(record)
                    raw = bytearray.fromhex(broken[field][2])
                    if contradiction == "unknown_motion": raw[5] |= 0x80
                    else:
                        raw[8] = 1 if contradiction == "assigned_input" else 16
                        if contradiction == "assigned_input":
                            broken["qualification"]["input_functions"][0] = 5 # An active stop input contradicts every method.
                    raw[-2:] = wire_crc(raw[:-2]).to_bytes(2, "little")
                    broken[field][2] = raw.hex()
                    if field == "completion_evidence":
                        broken["last_observation"] = copy.deepcopy(broken[field])
                        broken["raw_motion"] = int.from_bytes(raw[5:7], "big")
                        broken["raw_inputs"] = int.from_bytes(raw[7:9], "big")
                    try: Console._check_home(broken, 1, None)
                    except BenchError: pass
                    else: raise AssertionError((field, contradiction, "contradictory transition accepted"))
    assert [r["ok"] for r in records] == [True] * 31 + [False] * 3
    stopped = records[-3]
    assert stopped["interrupted_by_stop"] and stopped["running_observed"] and stopped["outcome"] == "cancelled"
    assert stopped["low_evidence"] == stopped["activity_evidence"]
    def set_motion(poll, value):
        raw = bytearray.fromhex(poll[2])
        raw[6] = value
        raw[-2:] = wire_crc(raw[:-2]).to_bytes(2, "little")
        poll[2] = raw.hex()
    # A stop can interrupt RUNNING before the first HOMED low.
    early = copy.deepcopy(stopped)
    set_motion(early["activity_evidence"], 6)
    early.update(raw_motion=6, homed_low_observed=False, low_evidence=copy.deepcopy(early["zero_evidence"]))
    Console._check_home(early, 1, None)
    for mutate in (lambda r: r.update(activity_evidence=copy.deepcopy(r["zero_evidence"])),
                   lambda r: set_motion(r["low_evidence"], 0), lambda r: r.update(homed_low_observed=False),
                   lambda r: r.update(low_evidence=copy.deepcopy(r["zero_evidence"])),
                   lambda r: r["low_evidence"].__setitem__(6, False),
                   lambda r: r["activity_evidence"].__setitem__(0, r["polls"] + 2),
                   lambda r: r["activity_evidence"].__setitem__(6, False)):
        broken = copy.deepcopy(stopped); mutate(broken)
        try: Console._check_home(broken, 1, None)
        except BenchError: pass
        else: raise AssertionError("interrupted search without checked RUNNING accepted")
    assert records[-2]["qualification_revoked"] and records[-2]["zero_evidence"] == records[-2]["failure_evidence"]
    assert records[-1]["outcome"] == "reply_error" and records[-1]["detail"] == 15 and records[-1]["raw_motion"] == 0x8003
    # Checked unknown status precedes input/activity failure classification.
    for detail, motion, inputs in ((13, 0x8003, 16), (31, 0x8004, 0)):
        broken = copy.deepcopy(records[-1]); broken["detail"] = detail
        raw = bytearray.fromhex(broken["failure_evidence"][2])
        raw[5:7] = motion.to_bytes(2, "big"); raw[7:9] = inputs.to_bytes(2, "big")
        raw[-2:] = wire_crc(raw[:-2]).to_bytes(2, "little")
        broken["failure_evidence"][2] = raw.hex()
        broken["last_observation"] = copy.deepcopy(broken["failure_evidence"])
        broken.update(raw_motion=motion, raw_inputs=inputs)
        try: Console._check_home(broken, 1, None)
        except BenchError: pass
        else: raise AssertionError("unknown status relabelled as a lower-priority failure")
    for outcome, detail in (("observation_limit", 26), ("deadline", 20)):
        broken = copy.deepcopy(records[-1]); broken.update(outcome=outcome, detail=detail)
        if outcome == "deadline": broken["deadline_us"] = broken["serviced_us"]
        try: Console._check_home(broken, 1, None)
        except BenchError: pass
        else: raise AssertionError("checked unknown status relabelled as exhausted observation budget")
    frontend_records.append(records)
assert frontend_records[0] == frontend_records[1], "Arduino/IDF home evidence differs"
print("PASS: both application frontends, all 31 methods, interrupted search, revoked final-zero and unqualified status")

qualification_replies = []
for executable in sys.argv[2:]:
    records = [json.loads(line, object_pairs_hook=unique_object) for line in
               subprocess.check_output([executable, "--emit-qualification-replies"], text=True, timeout=20).splitlines() if line.startswith("{")]
    records = [r for r in records if r.get("id", 0) >= 800]
    assert [r["id"] for r in records] == list(range(800, 816))
    assert [r["result"] for r in records] == ["qualification_required"] * 3 + ["reads_required", "reads_required", "reads_required",
        "missing_fact", "unknown_fact", "duplicate_fact", "fact_not_applicable", "stated_offset_required", "done", "done", "done", "done", "done"]
    for record in records[:3]:
        assert record["result"] in ADMISSION_FAILURES and record["operation_id"] == 0 and record["ok"] is False
    for record in records[3:]:
        assert record["command"] in QUALIFICATION_ROUTES, record
        assert len(json.dumps(record, separators=(",", ":"))) < MAX_LINE
        Console._check_qualification(record)
    assert records[3]["read_first"] == "read config" and records[5]["read_first"] == "read config"
    assert records[6]["fact"] == "rates" and records[7]["fact"] == "bogus" and records[9]["fact"] == "index"
    Console._check_qualification(dict(ok=False, result="stop_input_active", read_first="read state", terminal="x0"))
    Console._check_qualification(dict(ok=False, result="word_order_unsupported"))
    for reply in (dict(ok=True, result="accepted"), dict(ok=False, result="missing_fact"), dict(ok=False, result="reads_required"),
                  dict(ok=False, result="invented"), dict(ok=True, result="done", operation_id=4),
                  dict(ok=False, result="stop_input_active", read_first="read state"),
                  dict(ok=False, result="limit_input_active", read_first="read state", terminal="x9"),
                  dict(ok=False, result="drive_not_ready", read_first="read state", terminal="x0")):
        try: Console._check_qualification(reply)
        except BenchError: pass
        else: raise AssertionError((reply, "forged qualification reply accepted"))
    qualification_replies.append(records)
assert qualification_replies[0] == qualification_replies[1], "Arduino/IDF qualification replies differ"
print("PASS: both real application frontends, every qualification route refusal and acceptance")

integration_records = []
for executable in sys.argv[2:]:
    records = [json.loads(line, object_pairs_hook=unique_object) for line in
               subprocess.check_output([executable, "--emit-integration-results"], text=True, timeout=20).splitlines() if line.startswith("{")]
    records = [r for r in records if r.get("command") == "result"]
    assert len(records) == 11
    for record in records:
        if record.get("driver"):
            Console._check_driver(record, record["address"], None, record["driver_group"])
            check_fixture_routes(record, live_command="home-auxiliary" if record["driver_group"] == "homing_auxiliary" else "motion-profile-start-speed")
        else:
            Console._check_typed_read(record, record["read_kind"], record["address"])
            check_fixture_routes(record, live_command="home-read" if record["read_kind"] == "homing_parameters" else "velocity-read")
    # These actual results were inspected after settings, recovery and rebind.
    # Successful reconciliation must not relabel the historical unknown write.
    assert all(r["ok"] for r in records[:8])
    assert records[8]["driver_group"] == "homing_auxiliary" and not records[8]["ok"] and records[8]["uncertain"]
    assert records[9]["ok"] and records[9]["address"] == 1
    assert not records[10]["ok"] and records[10]["address"] == 2
    assert records[9]["generation"] < records[10]["generation"]
    integration_records.append(records)
assert integration_records[0] == integration_records[1], "Arduino/IDF cross-operation history differs"
print("PASS: delayed reads/settings, lost ACK through reconciliation, and old reply after rebind on both frontends")

uncertain_records = []
for executable in sys.argv[2:]:
    records = [json.loads(line, object_pairs_hook=unique_object) for line in
               subprocess.check_output([executable, "--emit-uncertain-home-results"], text=True, timeout=20).splitlines()
               if line.startswith("{")]
    assert len(records) == 6
    for record in records:
        Console._check_home(record, 1, None)
        check_fixture_routes(record, live_command="home")
        assert not record["ok"] and record["execution"] == "unknown" and record["completion"] == "observed"
        assert record["uncertain"] and record["outcome"] == "unconfirmed_response"
        assert record["failure_evidence"] == record["trigger_evidence"]
        for mutate in (lambda r: r.update(ok=True, state="succeeded", outcome="observed", status="OK", detail=0),
                       lambda r: r.update(homed_low_observed=False),
                       lambda r: r["zero_evidence"].__setitem__(6, False),
                       lambda r: r.update(failure_evidence=copy.deepcopy(r["zero_evidence"])),
                       lambda r: r.update(uncertain=False)):
            forged = copy.deepcopy(record); mutate(forged)
            try: Console._check_home(forged, 1, None)
            except BenchError: pass
            else: raise AssertionError("uncertain home lost its trigger or observation evidence")
    uncertain_records.append(records)
assert uncertain_records[0] == uncertain_records[1], "Arduino/IDF uncertain home evidence differs"
print("PASS: both real application frontends retain UNKNOWN after observed home33/34/35")

# Wired bench 06: actual `home restore` replies from both application frontends.
from parameter_write_checks import check_parameter_write_replies
restore_tokens = {i: (lambda r: (str(r["snapshot_id"]) if r["snapshot_id"] else "999",)) for i in range(860, 869)}
for executable in sys.argv[2:]:
    restored = check_parameter_write_replies(executable, "--emit-restore-replies", "home-restore", restore_tokens,
                                             ("empty", "none", "readback_mismatch", "write_unknown"))
print(f"PASS: {restored} actual home restore replies accepted by Python, forged sessions refused")
