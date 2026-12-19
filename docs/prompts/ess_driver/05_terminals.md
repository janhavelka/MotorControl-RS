# 05 Terminal functions and limits

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md), [03](03_actions.md). Gate: **G2**.

## Objective and boundaries

Verify drive terminal behavior, input precedence and limit effects on the
existing fixture. Keep machine travel policy, external safety equipment and
mechanical stopping distances outside the driver.

## Read and audit

Read [I/O](../../ess_io.md), [input starts](../../ess_input_start.md),
[bench wiring](../../bench_io.md), hardware pp. 8–10 and function pp. 23, 27–30,
70, 73–75. Check the actual declared terminals and D14.

### Primary evidence to recheck

[Wired 11](../../reports/2026-11-19_wired_bench_11_limits.md) and
[15 December](../../reports/2026-12-15_existing_bench_leftovers.md) cover
L1, L3 and S4 on drives 1 and 2 as well as prior drive 4 results.
O8 and R2a belong to stage 03. PV after a limit belongs to stage 07.

Hardware p. 9 specifies >10 ms in prose and ≥10 ms in the drawing.
[A3](../../reports/2026-11-19_wired_bench_09_input_and_serial_starts.md)
observed 3/3 starts at 10 ms on drive 4 with filter 2. A3n saw 3/10 at
8 ms and 5/10 at 9 ms. These trials establish no guaranteed threshold.

## Files and interfaces

Trace `DriverSettings.cpp`, `IoQualificationApp.h`, `SoftLimitApp.h`,
`InputStart.cpp`, `InputStartApp.h`, `InputStartRoute.h`,
`io_qualification_app_test.cpp`, `io_test.cpp`, `input_start_app_test.cpp`,
`bench_limits.py`, `bench_outputs.py` and `bench_stop_inputs.py`.

## Implement

1. Separate connected, active, polarity, assignment and observed effect
   for each X and Y. Function zero disables assignment. Never turn off a
   limit to permit motion. Account for intermediate settings writes.
2. Map input release, normal stop, direct stop, both limits and start
   precedence by motion type. Separate `0x0017` stop behavior, `0x0018`
   soft limits after homing and `0x0019` word order.
3. Keep the owner's 20 ms trigger minimum. For PT, distinguish the 5 ms
   selector stability on each side of the trigger (function p. 23) from
   the fixture's 60 ms setup wait and 50 ms extra hold.
4. Trace the two function 7 refusals for starts away from a limit. L5b
   needs a second ON while a physical limit is held. The arm rejects an
   active limit input.
   [S5](../../archive/prompts/ess_wired_bench/11_limits_and_soft_limits.md#L194)
   starts with a soft-limit flag after S4. The arm requires soft limits
   disabled and the observer treats a soft-limit flag as a fault. Leave
   limits in place. Check any proposed overlap on all three drives. Add
   only a bounded proven harness case or retain the exclusion. No generic
   second-ON permission.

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
tests. Reuse the [19/20 ms trigger checks](../../../test/input_start_app_test.cpp#L604-L637)
and [limit refusals](../../../test/input_start_app_test.cpp#L530-L534).
The enabled setting alone does not reproduce S5. Test each overtravel
flag (motion bit 5 or 6) on a stationary, homed baseline and separately
after arming in [the observer](../../../test/input_start_test.cpp).
Distinguish baseline rejection from a later drive fault. Verify no start
TX or ON on denied paths.

**Acceptance.** Give each terminal interaction an effect, refusal or
unresolved result. Report timing bounds separately from fixture margins.
Keep L5b and S5 drive responses unobserved while the host refuses the
start. Preserve the difference between serial readback and Y0.

**Blockers.** Y1, external loads and the reserved-bit interpretation of
output function 11 remain unqualified. Input function 11 is homing.
Defer restart evidence to stage 09.

## Documentation

Update the terminal matrix with supported combinations, required evidence,
stop behavior and limits of each fixture observation.
