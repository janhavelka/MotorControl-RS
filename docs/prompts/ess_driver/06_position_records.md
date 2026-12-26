# 06 Stored position records and selection

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md), [05](05_terminals.md). Gate: **G2**.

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
at slots 2 and 16 and the separate [PT target 1 evidence](../../ess_segments.md#L53-L62).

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
3. Design missing P4 late selection, P6 retrigger during motion and P7
   start-speed effect cases. Respect [selector timing](05_terminals.md),
   firmware interlocks and an independent stop. Bound travel for every
   reachable record, including unintended selection.

## Bench procedure

Use `pt-segments` P1 and P2r as controls. P11 needs drive 1 and image
level 21 or later. P9s uses all three members. Before repeating P9s, check
the [serial returns](../../../scripts/bench_pt.py#L970-L989) against COMMON.
They change profiles and select the next drive before session cleanup.
Use historical evidence until same-drive restoration and later group
readiness are proven. P3s checks P11 or P9s in the same session.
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
the [start-speed tests](../../../test/segments_test.cpp#L113-L125) for
−1 (unsupported) and 181 (out of range).

**Acceptance.** Separate storage coverage from physical selection. Record
start-speed and absolute-mode failures alongside successful relative cases.
P2r earns refusal credit only. P4, P6 and P7 are absent from
[`bench_pt.py`](../../../scripts/bench_pt.py#L71-L117). Record each design
and its remaining constraints. Credit execution only after an admitted run.

**Blockers.** Absolute PT after restart is deferred to 09. Maintain its
refusal. Four inputs cannot select records 9–16 with the documented trigger.

## Documentation

Update the record table with reachable layouts, signed bounds, restoration
and timing evidence. Preserve the vendor questions for disputed fields.
