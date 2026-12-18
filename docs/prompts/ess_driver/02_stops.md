# 02 Stop failures, position evidence and interruption

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md). Gate: **G2**.

## Objective and boundaries

Establish when a position command, interrupt or stop is confirmed, failed
or inconclusive. Keep independent stop results and prior uncertainty.
Machine recovery and choosing whether to resume remain consumer decisions.

## Read and audit

Review [position](../../ess_position.md), [actions](../../ess_actions.md),
the [rate ceiling](../../reports/2026-11-04_stop_normal_rate_ceiling.md)
and [wired 16](../../reports/2026-11-19_wired_bench_16_alarms_and_failures.md).
Recheck function pp. 13–16, 25, 68–71 and the 200 kHz entry in the drawings.

### Primary evidence to recheck

Keep HW-01, Q04, Q05 and HW-14 separate. The [camera](../../reports/2026-12-16_camera_campaign_2.md)
confirmed physical overshoot after normal stop, creep during R2 and a later
8–10 count absolute offset. In F3 a direct input stopped creep. Neither result
identifies the internal cause. Recheck [N05](../../reports/2026-11-29_standalone_03_n05_evidence.md)
and [settling](../../reports/2026-12-14_group_stop_settling.md).

## Files and interfaces

Trace `Position.cpp`, `Actions.cpp`, `PositionInterruptApp.h`, the owner,
`position_interrupt_test.cpp`, `position_interrupt_app_test.cpp`,
`stop_path_app_test.cpp` and `scripts/bench_alarms.py` through the ordinary
API. Inspect RodTester's stop lane and independent result histories.

## Implement

1. Make a failure table with subdivision, direction, rate, ramps, stop
   command, first conflicting feedback, settled endpoint and reference
   validity. Separate failed stops from lagging speed and settling.
2. Pin K-01 short moves with and without observed RUNNING. Preserve the
   exact fallback and report observed error separately. Free-shaft ±1 or
   ±2 readings do not set a universal tolerance.
3. For N05 test loss of RUNNING between polls and acceptance. Keep the
   exact stored retrigger ACK-only unless staging isolation and attribution
   of both outcomes are demonstrated. Do not implement trajectory blending.

## Bench procedure

Start with bounded relative and absolute moves in both directions inside the
existing limits. Compare normal and direct stops, fresh repeated state reads
and a known endpoint. Use `position-interrupt` I1–I4 and the wired 16
`alarms-failures` evidence for F1–F3 and R2. Run an anomaly case again only
if the specific missing observation can be captured with the present setup.
Keep the 50,000 increments/s default. Record stop readiness and actual exposure
before any separately admitted boundary case.

## Error cases and negative tests

Exercise stale arrival, lost stop reply, stopped original, busy bus, partial
staging and contradictory speed. A late reply cannot satisfy a new move.
A drive that remains RUNNING cannot supply a new trusted reference.

## Verify and exit

**Checks.** Run the named suites and alarm harness tests. Repeat the failing
case after a correction and a short ordinary position regression.

**Acceptance.** Each anomaly has a cause and verified correction or an explicit
remaining limit and missing measurement. No unproven completion is promoted.

**Blockers.** HW-01 and Q04 lack correlated supply evidence. Internal command
position and firmware causes can remain unavailable. Defer those cases.

## Documentation

Report tested limits, uncertainty, retained stop evidence and what consumers
must verify before a new command. Keep the historical FAIL entries.
