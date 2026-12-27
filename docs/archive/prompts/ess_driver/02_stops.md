# 02 Stop failures, position evidence and interruption

Apply [COMMON.md](../../../prompts/ess_driver/COMMON.md). Prerequisites: [01](01_coverage.md). Gate: **G2**.

## Objective and boundaries

Establish when a position command, interrupt or stop is confirmed, failed
or inconclusive. Keep independent stop results and prior uncertainty.
Machine recovery and choosing whether to resume remain consumer decisions.

## Read and audit

Review [position](../../../ess_position.md), [actions](../../../ess_actions.md),
the [rate ceiling](../../../reports/2026-11-04_stop_normal_rate_ceiling.md)
and [wired 16](../../../reports/2026-11-19_wired_bench_16_alarms_and_failures.md).
Check [pair writes](../../../ess_pair_writes.md#qualification-and-further-experiments),
function pp. 8, 13–16, 25, 30 and 68–71, and Modbus Application Protocol
§6.12. The drawings' 200 kHz input rating sets no serial motion ceiling.

### Primary evidence to recheck

Keep HW-01, Q04, Q05 and HW-14 separate. The [camera](../../../reports/2026-12-16_camera_campaign_2.md)
confirmed physical overshoot after normal stop, creep during R2 and a later
8–10 count absolute offset. Wired 16 left F3 unrun. In the [15 December
rerun](../../../reports/2026-12-15_existing_bench_leftovers.md) X3 function 6
cleared RUNNING and position held before the separate `stop fast`.
The internal cause remains open. Recheck [N05](../../../reports/2026-11-29_standalone_03_n05_evidence.md)
and [settling](../../../reports/2026-12-14_group_stop_settling.md).

## Files and interfaces

Trace `Position.cpp`, `Actions.cpp`, `PositionStageApp.h`, `PositionInterruptApp.h`,
`position_command_test.cpp`, `paired_values_app_test.cpp`,
`position_interrupt_test.cpp`, `position_interrupt_app_test.cpp`,
`stop_path_app_test.cpp` and `scripts/bench_alarms.py` through the ordinary
API. Inspect RodTester's stop lane and independent result histories.

## Implement

1. Make a failure table with subdivision, direction, rate, ramps, stop
   command, first conflicting feedback, settled endpoint and reference
   validity. Separate failed stops from lagging speed and settling.
   After ACK the stop action reads `0x0006/2`. Distinguish RUNNING clear
   from repeated zero speed with stable position and from physical rest.
2. Pin K-01 short moves with and without observed RUNNING. Preserve the
   exact fallback and report observed error separately. Free-shaft ±1 or
   ±2 readings do not set a universal tolerance.
3. For N05 test loss of RUNNING between polls and acceptance. Keep the
   exact stored retrigger ACK-only unless staging isolation and attribution
   of both outcomes are demonstrated. Do not implement trajectory blending.
4. Trace the selective `0x0024/2` update under `VERIFY_AND_UPDATE`.
   Distinguish the caller's evidence for `USE_STORED` from the explicit
   binding checks for interruption. Identify how the owner can verify and
   restore both target words without starting a move.

## Bench procedure

Start with bounded relative and absolute moves in both directions inside the
existing limits. Compare normal and direct stops, fresh repeated state reads
and a known endpoint. Use `position-interrupt` I1–I4, compare the existing
I3K/I3N/I1R controls and review the wired 16
`alarms-failures` evidence for F1–F3 and R2. Run an anomaly case again only
if the specific missing observation can be captured with the present setup.
Keep the 50,000 increments/s default. Record stop readiness and actual exposure
before any separately admitted boundary case.

The [02 record](../../../reports/2026-12-20_ess_02.md) retains the missing
pair-only route. [15](15_target_pair.md) owns the software and tests.
[12](../../../prompts/ess_driver/12_qualification.md) owns the gated trial below after that handoff.
Keep 02's recorded result separate from later implementation credit.

For the order-0 pair check, require a stopped drive, inhibited triggers
and an admitted parameter-only route both ways. Pin both original words,
write one qualified asymmetric target, read both words back, then restore
and verify the original pair. Send no start. If the route is missing,
record the gap. A raw round trip alone cannot prove target interpretation.

## Error cases and negative tests

Exercise stale arrival, lost stop reply, stopped original, busy bus, partial
staging and contradictory speed. A late reply cannot satisfy a new move.
A drive that remains RUNNING cannot supply a new trusted reference.
Repeat the [existing restore controls](../../../reports/2026-12-27_offline_followup.md#pair-restoration)
for soft limits, stored PT and the five-word profile. Apply mismatch and
lost reply cases to the active pair in 15. Require failed cleanup on mismatch and unknown execution
without replay on lost ACK. A five-word profile restore cannot prove a
pair-only route. Keep [missing pair checks](../../../backlog.md#pair-restore)
open if that route is unavailable. Keep D22 order-1 typed writes refused
before TX. Recheck the reported `invalid` versus `unsupported` discrepancy
at each public entry point, including [candidate staging](../../../../test/motion_profile_app_test.cpp).

## Verify and exit

**Checks.** Run the named suites and alarm harness tests. Repeat the failing
case after a correction and a short ordinary position regression.

**Acceptance.** Each anomaly has a cause and verified correction or an explicit
remaining limit and missing measurement. No unproven completion is promoted.
Report pair readback and restoration separately. The FC10 address/count
echo cannot establish atomicity.

**Blockers.** HW-01 and Q04 lack correlated supply evidence. Internal command
position and firmware causes can remain unavailable. Defer those cases.

## Documentation

Report tested limits, uncertainty, retained stop evidence and what consumers
must verify before a new command. RodTester maps RUNNING clear to
`ConfirmedStopped`. Its optional reference renewal also checks fresh
feedback and zero speed. Keep the historical FAIL entries.
