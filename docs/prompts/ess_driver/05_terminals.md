# 05 Terminal functions and limits

Apply [COMMON.md](COMMON.md). Prerequisites: [01](../../archive/prompts/ess_driver/01_coverage.md), [03](../../archive/prompts/ess_driver/03_actions.md), [13](../../archive/prompts/ess_driver/13_position_readiness.md). Gate: **G2**.

**Retained case specification.** Preserve this stage's [recorded outcome](README.md#status).
Resolve remaining implementation and offline checks in [19](19_driver_closeout.md)
and [20](20_hil_runner.md). Only [12](12_qualification.md) can select
these physical cases. Do not dispatch this file or repeat a blocked run.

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

Use the [L1 and S4 controls](../../reports/2026-12-27_ess_prompt_review.md#trigger-and-limit-checks)
in `test/bench_scenarios_test.py`. The limits runner executes S4
before L1 regardless of argument order. Prevent a drive 4 mode 1
run from using an L1 case in that same selection as its prerequisite.
Require a prior qualifying run before mode 1. Check the plan and the
actual setup path before changes. A pilot PASS grades only the supplied
trials. Keep the existing other-drive controls.

Keep wired 11 L9 plan-only. Verify the live refusal in
`scripts/bench_scenarios.py` before port access. Exercise the group path
in `scripts/bench_limits.py` offline with a moving member and an uncertain
group stop. Require no automatic repeat or inverse. Record the missing
per-member readiness and original-profile checks for [14](../../archive/prompts/ess_driver/14_group_readiness.md)
and [11](11_bus.md). A wired 19 result cannot clear L9 by itself.
Report the exclusion now. The later checks do not block the rest of 05.

## Bench procedure

Use the [27 December record](../../reports/2026-12-27_offline_followup.md#bench-regression)
as the starting evidence. The failed S4 restore was reconciled. The
repeat of mode 0 passed. Never repeat the original inverse. Drive 4
still refused L1 before the move or pulse. Inspect the current state
and test the [13](../../archive/prompts/ess_driver/13_position_readiness.md) refusal and positive
control offline first. A refused start earns no limit-response credit.

Drive 4 L1 requires an independent minimum rpm and activation evidence
for the actual word, drive and configuration even if a controller reset
or flash cleared the RAM guard. Missing evidence blocks this case.
Record the 05 outcome so unrelated work can proceed under COMMON.
With evidence, repeat the baseline and three stop checks. Run drive 4
L1 alone at `--over-limit 0` with the default three trials. Verify the
setup, first move, X1 pulse, stop and cleanup. Require all three distinct
trials to pass at both evidence levels, including serial Y0 and both
aux1 edges, with no lost window. Link the completed run and verified
restoration before a separate S4 mode 1 run. Recheck mode 0 on a changed
image. Record the six-count shift after enabling separately from the
observed limit stop.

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
tests. Reuse the [19/20 ms trigger checks](../../../test/input_start_app_test.cpp#L621-L651)
and [limit refusals](../../../test/input_start_app_test.cpp#L534-L538).
The enabled setting alone does not reproduce S5. Test each overtravel
flag (motion bit 5 or 6) on a stationary, homed baseline and separately
after arming in [the observer](../../../test/input_start_test.cpp).
Distinguish baseline rejection from a later drive fault. Verify no start
TX or ON on denied paths.

**Acceptance.** Verify that a lost binding or missing first home or
velocity read prevents an unsafe restore. Verify the pinned sources,
the independent readbacks and repeated standstill before reselection.
Give each terminal interaction an effect, refusal or
unresolved result. Report timing bounds separately from fixture margins.
Keep L5b and S5 drive responses unobserved while the host refuses the
start. Preserve the difference between serial readback and Y0.

**Blockers.** Y1, external loads and the reserved-bit interpretation of
output function 11 remain unqualified. Input function 11 is homing.
Defer restart evidence to stage 09.

## Documentation

Update the terminal matrix with supported combinations, required evidence,
stop behavior and limits of each fixture observation.
