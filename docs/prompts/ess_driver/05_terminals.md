# 05 Terminal functions and limits

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md), [03](03_actions.md). Gate: **G2**.

## Objective and boundaries

Verify drive terminal behavior, input precedence and limit effects on the
existing fixture. Keep machine travel policy, external safety equipment and
mechanical stopping distances outside the driver.

## Read and audit

Read [I/O](../../ess_io.md), [input starts](../../ess_input_start.md),
[bench wiring](../../bench_io.md), hardware pp. 8–10 and function pp. 27–30,
70, 73–75. Check the actual declared terminals and D14.

### Primary evidence to recheck

[Wired 11](../../reports/2026-11-19_wired_bench_11_limits.md) and
[15 December](../../reports/2026-12-15_existing_bench_leftovers.md) cover
L1, L3 and S4 on drives 1 and 2 as well as prior drive 4 results. A3n
measured inconsistent starts at 8 and 9 ms. Keep the 10 ms requirement.
O8 and R2a belong to stage 03. PV after a limit belongs to stage 07.

## Files and interfaces

Trace `DriverSettings.cpp`, `IoQualificationApp.h`, `SoftLimitApp.h`,
`InputStartApp.h`, `io_qualification_app_test.cpp`, `io_test.cpp`,
`bench_limits.py`, `bench_outputs.py` and `bench_stop_inputs.py`.

## Implement

1. Separate connected, active, polarity, assignment and observed effect
   for each X and Y. Function zero disables assignment. Never turn off a
   limit to permit motion. Account for intermediate settings writes.
2. Map input release, normal stop, direct stop, both limits and start
   precedence by motion type. Separate `0x0017` stop behavior, `0x0018`
   soft limits after homing and `0x0019` word order.
3. For L5b and S5 distinguish the drive deciding whether to start away from
   a held limit from host refusal. Review the exact multi-output combination
   across all three drives. Add only a bounded proven harness case or retain
   the exclusion. No generic second-ON permission.

## Bench procedure

Use `limits` controls and a fresh reference before soft limits. Compare
toward versus away motion already in progress, then distinguish a held input
at start. Preserve the refusal if the host prevents the experiment. Record
drive position, speed, flags, Y0 when applicable, distance after the edge,
and restoration. Only Y0 of drive 4 has an independent fixture observation.

## Error cases and negative tests

Test stale peer assignments, changed polarity, missing session checks,
contradictory samples, a held relay, expired input facts, failed SHOW and
lost OFF confirmation. A failed trigger may have produced an edge.
Do not infer standstill from OFF alone.

## Verify and exit

**Checks.** Run I/O, terminal qualification, input-start and limit harness
tests. Verify no TX or port change on denied paths as applicable.

**Acceptance.** Give each terminal interaction an effect, refusal or
unresolved result. Preserve the difference between serial readback and Y0.

**Blockers.** Y1, external loads and the reserved-bit interpretation of
function 11 remain unqualified. Defer restart evidence to stage 09.

## Documentation

Update the terminal matrix with supported combinations, required evidence,
stop behavior and limits of each fixture observation.
