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
Keep the [record 1 failure](../../reports/2026-11-16_unattended_bench_tests.md)
at `0x0130` visible.

## Files and interfaces

Trace `Segments.cpp`, `InputStart.cpp`, `InputStartApp.h`,
`segments_test.cpp`, `input_start_app_test.cpp`, `input_start_test.cpp`
and `scripts/bench_pt.py`. Keep the actual arm and trigger APIs shared.

## Implement

1. For slots 1–16 map the target pair, speed, ramps, reserved sixth word
   and shared start speed. Test signed limits ±0x0FFFFFFF, order 0, whole
   pair FC10 only, prior read, readback and restoration. Record 1 echoes
   writes but reads zero. Compare records 2 and 16 without repeated attempts
   to force a mismatch through.
2. Check three selector bits plus trigger for records 1–8, and two plus
   trigger and dead-man for 1–4. Use upper slots for storage and sentinel
   checks. Require `record_unreachable` where appropriate.
3. Design missing P4 late selection, P6 retrigger during motion and P7
   start-speed effect cases. Respect selector setup and hold, firmware
   interlocks and an independent stop. Bound possible travel for every
   reachable record, including unintended selection.

## Bench procedure

Use `pt-segments` P1, P2r, P11 and P9s as relevant controls on the promoted
image. Compare the selected record, mode and state reread just before ON,
observed movement, first completion, arrival and later settling. Use drive
4 Y0 timing for P7 where the speed effect is distinguishable. Present any
timing interval that crosses the decision point as indeterminate.

## Error cases and negative tests

Exercise changed selectors, stale stored words, lost scalar or pair ACK,
unsafe endpoint, interrupted trigger and premature selector release.
Never synthesize a serial record trigger or split a failed pair.

## Verify and exit

**Checks.** Run segment, input-start, parity and PT harness suites.

**Acceptance.** Separate storage coverage from physical selection. Record
start-speed and absolute-mode failures alongside successful relative cases.

**Blockers.** Absolute PT after restart is deferred to 09. Maintain its
refusal. Four inputs cannot select records 9–16 with the documented trigger.

## Documentation

Update the record table with reachable layouts, signed bounds, restoration
and timing evidence. Preserve the vendor questions for disputed fields.
