# 07 Velocity, JOG and stored speed records

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md), [05](05_terminals.md). Gate: **G2**.

## Objective and boundaries

Finish drive-specific velocity, JOG, stored speed (PV) and fixed-length
transitions. Keep production motion finite. Do not design a machine cycle,
continuous controller or automatic restart strategy.

## Read and audit

Check function pp. 17–19, 23–24, 27–29, 70 and 75–77 against
[velocity](../../ess_velocity.md), [segments](../../ess_segments.md) and
[wired 14](../../reports/2026-11-19_wired_bench_14_velocity_jog_pv.md).

### Primary evidence to recheck

[PV6 after L1](../../reports/2026-12-15_existing_bench_leftovers.md)
missed the first level start on the affected drive. A controller reset,
serial stop or PT start did not clear it. Ordinary PV6 subsequently passed.
Keep the first R5 no-start separate. [A11e](../../reports/2026-12-16_camera_campaign_2.md)
still fails the exact fixed-length check. The camera cannot resolve the
difference. [Velocity acceleration](../../reports/2026-12-16_acceleration_ramp_bench.md)
already maps each ramp independently.

## Files and interfaces

Inspect `Velocity.cpp`, `Segments.cpp`, `InputStartApp.h`, `VelocityLimitsApp.h`,
`velocity_test.cpp`, `velocity_app_test.cpp`, `input_start_app_test.cpp`,
`bench_velocity.py` and `bench_input_starts.py`.

## Implement

1. Preserve input 8 signed speed, 9 positive JOG and 10 negative JOG.
   Separate trigger level and edge at `0x0051`. For edge motion require an
   independently owned stop. Verify per-member PV snapshots and ±3000 rpm
   storage separately from permitted run speeds and selector reachability.
2. Review J4 precedence and limits, PV2 live selection, PV3 second edge
   and PV5 mixed mode. The unrun cases need safe ownership of every output
   and possible start. Never turn a stub into a pass.
3. Examine the measured velocity cells by sign, speed, duration, subdivision,
   ramp and stop. Keep one-shot opt-in and defaults until evidence justifies
   a table change. The camera aliased at 3000 rpm.

## Bench procedure

Use `velocity-jog-pv` J1/J2/J3n and PV1/PV4 as controls. Run PV6 alone.
Compare a fresh control with a previous positive or negative limit stop,
an idle limit press, both directions, JOG and speed input as admissible.
Track the first attempted start per drive without automatic repetition.
Use `input-start-single` A11e only with evidence that can distinguish the
switch time, observed position and following error. Bound every run and
check the stop and restored words.

## Error cases and negative tests

Exercise sign inversion, stale arm data, ambiguous first edge, failed trigger
after possible ON, no start, missed stop and late speed samples. A measured
dead-man case cannot justify an unguarded mixed-mode start.

## Verify and exit

**Checks.** Run velocity, input-start, group and harness tests. Verify both
effective ramp words, end reason and restored state.

**Acceptance.** Each transition has a result or specific evidence limit.
No hidden second pulse, tolerance change or inferred first-start success.

**Blockers.** Internal command position at A11e and some overlapping inputs
remain unavailable. Retain the FAIL or exclusion as applicable.

## Documentation

Publish trigger semantics, prior-state dependencies, signed ranges, ramp
mapping and measured cells separately from the allowed default envelope.
