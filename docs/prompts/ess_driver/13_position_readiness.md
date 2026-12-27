# 13 Position readiness and refusal diagnostics

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md), [02](02_stops.md). Gate: **G0**.

## Objective and boundaries

Let a caller supply independent minimum-rpm evidence for the selected
drive before positioning. Make an unavailable move explain which check
failed. Deliver the ordinary firmware and host paths, with wired 11 L1
as the first caller. Leave physical scaling and activation to
[08](08_tuning.md) and group admission to [14](14_group_readiness.md).

## Read and audit

Check the [position contract](../../ess_position.md#native-position-start-speed-setting),
[CLI](../../cli_contract.md#qualification-routes), [V1 evidence](../../bench_scenarios.md#velocity-jog-and-pv-wired-bench-14)
and current RodTester move prerequisites. Keep its axis configuration
and bus policy in the consumer. Separate ordinary `0x0020` from the
shared PT/PV settings at `0x0130–0x013F`.

### Primary evidence to recheck

Reproduce the [L1 refusal](../../reports/2026-12-27_offline_followup.md#why-l1-refused)
from `testBaselineStageStillGuardsMoveAfterReselection`. A candidate
write at `0x0021/5` revoked drive 4's relation even though its start
word stayed 30. The L1 reply was `unavailable`, operation ID zero.
The [stage 08 review](../../reports/2026-12-27_ess_08.md#ordinary-position-start-speed)
does not establish the minimum rpm for 30.

## Files and interfaces

Trace `installPositionStartSpeedRelation`, `prepareSelectedMove`,
`MotionReadinessApp.h`, `ProfileCandidateApp.h`, `SimpleMotionApp.h`,
`InputStartApp.h`, `ProbeConsole.cpp` and the Python parser.
Compare `bench_records.start_speed_matches`, `check_start_speed`,
`bench_scenarios.py` and both `motion_ready` helpers in `bench_limits.py`
and `bench_stop_inputs.py`. Check the other [affected clients](../../reports/2026-12-27_offline_followup.md#start-speed).

## Implement

1. Add failing tests for the L1 workflow and the missing refusal detail.
   Reuse the firmware's actual readiness decision. Return the affected
   address and a stable reason through the ordinary application and
   console paths. Distinguish an unusable relation from a requested
   speed below minimum. Preserve more specific stop, limit, reference,
   busy and stale-read refusals. Clear old reasons on a new admission.
2. Provide an explicit, reusable host evidence input. Support planning
   without a port. Preserve V1's restore-specific checks. Require the
   address, raw word, independently supplied minimum rpm, source,
   exact configuration and four input functions. Check fresh identity,
   selection, serial and configuration generations, current I/O,
   standstill and full profile on that drive before installation.
   Keep the original restore snapshot across refreshes. The V1 helper
   can forget a snapshot or require equality with the original profile.
   Neither is a general move-readiness rule.
3. Use the existing typed relation install on the current binding.
   The console timestamps an explicit install on the controller. Keep
   the source and measurement time separate from that timestamp.
   Respect the original monotonic age through write dispatch, including
   cached prerequisites. Matching reads cannot renew evidence. Preserve
   the startup policy for untouched drives, per-address revocation and
   explicit requalification after a possible change. Never derive rpm
   from the word, raise requested speed, reset or retry a refused move.
4. Wire this through L1 and the shared selected-drive callers that need
   it. Check known missing evidence before changing the layout. Recheck
   live facts after setup and before admission. On refusal after setup,
   preserve stop and restoration obligations. Inventory the remaining
   clients and test their supported path or explicit exclusion.
5. Close the [function 7 trigger gap](../../reports/2026-12-27_ess_prompt_review.md#trigger-and-limit-checks).
   In `InputStartApp.h`, `triggerRead` and `storedRowProblem` currently
   check mode and five staged words. Check the bound `0x0020` word too
   in the [first pass](../../ess_input_start.md#L234-L250). Keep the
   five-word stage and console projection unchanged. If using a six-word
   read, decode the first word separately. `InputStartRow::stored`
   holds only five words. Check payload length and age on both frontends.
   Finish all member checks before the final I/O and state pass.
   Keep state last and preserve the age bounds.
   Refuse ON for drift, missing evidence or expiry. Invalidate contradicted
   readiness and retain the member, reason and any staged changes.
   Give [14](14_group_readiness.md) the same check for every member.

## Bench procedure

None: gate G0. Supply a reproducible L1 plan to [05](05_terminals.md).
Only independently established values may be used there. Keep mode 1
deferred until L1 passes.

## Error cases and negative tests

Use synthetic raw 30 and minimum 47. At 46 refuse, at 47 and 60 allow
otherwise valid requests. Test missing source, wrong member, changed
input, stale profile, changed binding, future or expired qualification,
contradictory prior read, lost write reply and cancellation before TX.
Check simple and advanced moves, position input arming and selected
staging where they consume the relation. A failed install must preserve
a still-valid witness. Require zero move writes or input pulses on
refusal. Test expiry after function 7 staging and before ON. Fresh
trigger reads or the simple move's scale and origin step cannot
extend a qualification. Require zero pulses and retain any staged
effects. Verify independent stops remain available.
Extend `testTriggerRereadsMemberWords` in `test/input_start_app_test.cpp`.
Change only the start word between arm and trigger. Verify zero ON
calls, an unchanged positive control and the existing changed-target
refusal. Check the refusal and actual read order through both frontends.
Cover reselecting a previously unrevoked drive after explicit qualification.
A caller requiring evidence must still require it after losing the binding.

## Verify and exit

**Checks.** Run both frontend suites for motion profile, position start
speed, move, simple motion and input starts. Run console parity, probe,
records, velocity, scenarios and changed caller tests under COMMON.
Use CTest `bench_probe` with its compiled fixtures, `driver_console_parity`
and `input_start_console_parity`.

**Acceptance.** The simulated L1 case names the refusal, accepts an
independently supplied synthetic control on the correct drive and
loses readiness again on revocation. Include exact traffic assertions,
preserved snapshot IDs and the host evidence record. A diagnosis alone
leaves this assignment Partial.

**Blockers.** Missing physical calibration blocks live L1. Complete the
software and negative tests independently. Credit no measured relation.

## Documentation

Update the CLI, position and bench guides. Record the evidence schema,
source responsibility, age limits, revocation rules, callers and the
remaining measurement needed by 05 and 08.
