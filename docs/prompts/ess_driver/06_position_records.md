# 06 Stored position records and selection

Apply [COMMON.md](COMMON.md). Prerequisites: [01](../../archive/prompts/ess_driver/01_coverage.md), [05](05_terminals.md), [13](../../archive/prompts/ess_driver/13_position_readiness.md), [14](../../archive/prompts/ess_driver/14_group_readiness.md), [16](../../archive/prompts/ess_driver/16_pt_restoration.md). Gate: **G2**.

**Retained case specification.** Preserve this stage's [recorded outcome](README.md#status).
Resolve remaining implementation and offline checks in [19](19_driver_closeout.md)
and [20](20_hil_runner.md). Only [12](12_qualification.md) can select
these physical cases. Do not dispatch this file or repeat a blocked run.

## Objective and boundaries

Qualify the drive's stored position records (PT), selector timing and
retrigger behavior. Keep the distinction between configuring a record,
selecting it with terminals and doing an ordinary serial move.

## Read and audit

Check function pp. 20–24, 27, 29–30 and 73–77 against
[segments](../../ess_segments.md), [pair writes](../../ess_pair_writes.md)
and [input starts](../../ess_input_start.md).

### Primary evidence to recheck

[Wired 13](../../reports/2026-11-19_wired_bench_13_pt_segments.md) and
[wired 21](../../reports/2026-12-10_wired_bench_21_signed_records.md)
establish signed relative targets at order 0. P2 observed displacements
even with `0x0050 = 1`. P2r is the refusal check. Reconcile P1 and
trigger rereads on the [December image](../../reports/2026-12-15_camera_campaign.md).
The [slot 1 failure](../../reports/2026-11-16_unattended_bench_tests.md#shared-start-speed-record-1-the-4-october-fail-reproduced)
concerns only the shared PT/PV starting speed at `0x0130`. Writes of 1, 10,
60 and 180 echoed but read back zero. Compare the successful readbacks
at slots 2 and 16 and the separate [PT target 1 evidence](../../ess_segments.md#L88-L96).

## Files and interfaces

Trace `Segments.cpp`, `DriverSettings.cpp`, `InputStart.cpp`, `InputStartApp.h`,
`segments_test.cpp`, `input_start_app_test.cpp`, `input_start_test.cpp`
and `scripts/bench_pt.py`. Keep the actual arm and trigger APIs shared.

## Implement

1. For slots 1–16 map the target pair, speed, ramps, reserved sixth word
   and shared start speed. Test the signed bounds ±0x0FFFFFFF offline.
   Check order 0, whole-pair FC10, prior read, readback and restoration.
   Function p. 77 gives ±180 rpm for shared start speed. Keep the 0–180
   setter while negative encoding remains unresolved. Preserve any
   mismatch without retry.
2. Check three selector bits plus trigger for records 1–8, and two plus
   trigger and dead-man for 1–4. Use upper slots for storage and sentinel
   checks. Require `record_unreachable` where appropriate. Separate the
   observer's endpoint interpretation of `0x0050 = 1` for functions 7
   and 12 from arm admission. Keep absolute PT refused before TX or ON.
3. Implement plans, preflight, execution for admitted controls and
   grading for the [P4, P6 and P7 designs](../../reports/2026-12-26_ess_06.md#missing-trials).
   Register the cases in the existing runner, CLI and evidence checks.
   Bound every reachable record including unintended selections, stop
   margin and cumulative travel. Require an independent stop and respect
   [selector timing](05_terminals.md).
   - P4 compares stable selection with the latest safe change before
     arm. Simulate transitions that violate setup or hold.
   - P6 compares a single start with a simulated second edge. One arm
     admits one pulse. Keep a live retrigger refused until there is an
     admitted procedure with independent stop ownership.
   - P7 uses slot 1 as a read-only control. On 2–8 compare matched
     trials with checked START words and restoration per slot. Missing
     edges or overlapping timing bounds cannot prove a speed effect.
4. Consume [16](../../archive/prompts/ess_driver/16_pt_restoration.md) for all changes and serial returns.
   Prove the original profile, table, START and I/O words remain recoverable
   across each trial. Check the return endpoint independently. Restore
   and verify each member before leaving it. Refresh the necessary
   references and readiness before the next trigger. Do not apply a
   serial positioning relation to the PT record's own START field.

## Bench procedure

Check the reviewed 05 outcome. The [27 December recovery](../../reports/2026-12-27_offline_followup.md#bench-recovery)
closed the earlier S4 incident. Keep the L1 restriction. Recheck
the [audited PT path](../../reports/2026-12-27_ess_15_16_audit.md)
and verify the [return and cleanup gates](../../reports/2026-12-26_ess_06.md#return-and-cleanup-gates)
for each case, including single-drive trials. Keep unproven paths
plan-only. Use `pt-segments` P1 and P3 as controls. Run P2r alone to
check refusal without any setting writes. P11 needs drive 1
and image level 21 or later. Keep P9s on all three members excluded
until same-drive restoration, later group readiness and its runner
interlock are addressed and tested. P3s checks P11 or P9s in the same session.
Compare the selected record, mode and state reread just before ON,
observed movement, first completion, arrival and later settling. Use drive
4 Y0 timing for P7 where the speed effect is distinguishable. Present any
timing interval that crosses the decision point as indeterminate.

## Error cases and negative tests

Exercise changed selectors, stale stored words, lost scalar or pair ACK,
unsafe endpoint, interrupted trigger and premature selector release.
Never synthesize a serial record trigger or split a failed pair.

## Verify and exit

**Checks.** Run segment, input-start, parity and PT harness suites. Reuse
the [start-speed tests](../../../test/segments_test.cpp#L117-L129) for
−1 (unsupported) and 181 (out of range).

**Acceptance.** Separate storage coverage from physical selection. Record
start-speed and absolute-mode failures alongside successful relative cases.
P2r earns refusal credit only. For each of P4, P6 and P7 require a tested
plan, control, negative test and evidence verdict. Check an unsupported
variant refuses without TX or ON before setup. A design alone leaves the
implementation open. Credit live execution only after an admitted run.

**Blockers.** Absolute PT after restart is deferred to 09. Maintain its
refusal. Four inputs cannot select records 9–16 with the documented trigger.

## Documentation

Update the record table with reachable layouts, signed bounds, restoration
and timing evidence. Preserve the vendor questions for disputed fields.
