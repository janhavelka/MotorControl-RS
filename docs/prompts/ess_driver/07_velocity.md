# 07 Velocity, JOG and stored speed records

Apply [COMMON.md](COMMON.md). Prerequisites: [01](../../archive/prompts/ess_driver/01_coverage.md), [05](05_terminals.md), [13](../../archive/prompts/ess_driver/13_position_readiness.md). Gate: **G0**.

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
missed the first level start on the affected drive. Both reproductions included a controller reset,
one also included a serial stop. The original run followed PT starts.
Other PV6 runs passed.
Keep the first R5 no-start separate. [A11e](../../reports/2026-12-16_camera_campaign_2.md)
still fails the exact fixed-length check. The camera cannot resolve the
difference. [Velocity acceleration](../../reports/2026-12-16_acceleration_ramp_bench.md)
already maps each ramp independently.

## Files and interfaces

Inspect `Velocity.cpp`, `Segments.cpp`, `ParameterWriteApp.h`, `InputStartApp.h`,
`VelocityLimitsApp.h`, `ProbeApp.cpp`, `RtuBusOwner.cpp`,
`velocity_test.cpp`, `velocity_app_test.cpp`, `input_start_app_test.cpp`,
`bench_velocity.py` and `bench_input_starts.py`.

## Implement

1. Preserve input 8 signed speed, 9 positive JOG and 10 negative JOG.
   Separate trigger level and edge at `0x0051`. For edge motion require an
   independently owned stop. Verify per-member PV snapshots and ±3000 rpm
   storage separately from permitted run speeds and selector reachability.
2. Review J4 precedence and limits, PV2 live selection, PV3 second edge
   and PV5 mixed mode. J4, PV2 and PV5 are `not-run` entries in
   [the runner](../../../scripts/bench_velocity.py#L93-L116). PV3 leaves
   the second edge after disarm untested. The missing cases need safe
   ownership of every output and possible start.
3. Examine the measured velocity cells by sign, speed, duration, subdivision,
   ramp and stop. Keep one-shot opt-in and defaults until evidence justifies
   a table change. The camera aliased at 3000 rpm.
4. Trace JOG setup and exact velocity restoration for a firmware caller.
   Check the prior velocity read and its binding. The example writes
   `0x001D/3` by FC10 and checks all three words by FC03 after
   acknowledgement. Neither operation writes `0x0027`. Compare the
   installed API with that procedure. `prepareVelocity` includes a start.
   Add a typed operation only for a demonstrated gap. Keep snapshots,
   peer isolation and trigger control in the owner.
5. Serial duration starts at admission and includes setup. The caller must
   service the stop. Rerun the [F2 regression](../../reports/2026-12-27_offline_followup.md#recovery-deadline)
   in [the velocity owner tests](../../../test/velocity_app_test.cpp). For normal and direct
   stops, make recovery ready 1 µs before, exactly at and 1 µs after its
   deadline. Supply a quiet, fully drained bus at each exact service time.
   Check [the owner's expiry comparison](../../../examples/common/RtuBusOwner.cpp#L356-L373).
   Distinguish the recovery deadline from `stopDueUs` and the overall
   operation deadline.
6. Fix [PV6 exception cleanup](../../reports/2026-12-27_ess_prompt_review.md#offline-cleanup-reproductions)
   before any live PV6 trial. Start with a failing offline regression.
   Trace `pv_group_trial`, `settle_stopped`, `case_pv6` and the outer
   `_stop_restore`. Inject a lost stop reply and one member still moving
   or unreadable. Exercise the actual nested handlers. Preserve the
   original failure, per-address stop attempts and verified outcomes.
   Check for an attempted layout write when a baseline input differs.
   Prevent automatic repeat and premature inverse. Keep independent
   emergency stops available. Require stable standstill and same-drive
   restoration before another trial.
7. Retain the [selector and signed input controls](../../reports/2026-12-27_offline_followup.md#input-assignments)
   and the V1 restore evidence checks. Test the missing or incompatible
   `--v1-restore-relation` refusal offline before considering V1. Require
   independent evidence for the original word on the selected drive. Keep
   PT/PV and JOG controls independent of ordinary position calibration
   unless a separate position command actually needs that evidence.
8. Build and verify each admissible case, its planner and grader with
   fakes. Require machine-checked refusals for unsafe or unsupported routes.
   Retain the PV3 second-edge gap and disarm evidence. Hand off executable
   selectors and result fields to [20](20_hil_runner.md).

## Bench procedure

None: gate G0. Run the [physical comparisons](12_qualification.md#velocity-comparisons)
only through the frozen campaign after 21. Accept this stage on verified
implementation, host tests and explicit exclusions. Preserve earlier
hardware failures and missing measurements as open in the handoff.

## Error cases and negative tests

Exercise sign inversion, stale arm data, ambiguous first edge, failed trigger
after possible ON, no start, missed stop and late speed samples.
Mixed PT/PV needs edge mode (function pp. 29, 75). The edge route requires
a different dead-man layout. Keep PV5 refused before TX or ON in both
modes. Reuse the [existing tests](../../../test/input_start_app_test.cpp#L1883-L1896).
For JOG setup and restore, check wrong binding, readback mismatch and lost
reply. Require a fresh checked read after unknown execution before reuse.

## Verify and exit

**Checks.** Run velocity, input-start, group and harness tests. Verify both
effective ramp words, end reason and restored state using simulated inputs.

**Acceptance.** Show setup and restoration without a start. For PV6
require tracked stop attempts per drive. On unknown execution, no
repeat stop for the same attempt, layout inverse or reselection by
any automatic handler. Preserve the independent stop route.
In F2 expect
`RECOVERED` at −1 µs and one stop write. At equality and at +1 µs expect
`EXPIRED`, no stop TX and retained `needsStop`. Preserve the poll failure,
stop execution and observation separately. No replay. Each transition has
a result or specific evidence limit. No hidden second pulse, tolerance
change or inferred first-start success.

**Blockers.** Internal command position at A11e and some overlapping inputs
remain unavailable. Retain the FAIL or exclusion as applicable.

## Documentation

Publish trigger semantics, prior-state dependencies, signed ranges, ramp
mapping and measured cells separately from the allowed default envelope.
