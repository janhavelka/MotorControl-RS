# 15 Verify and restore the active target pair without a start

Apply [COMMON.md](../../../prompts/ess_driver/COMMON.md). Prerequisites: [01](01_coverage.md), [02](02_stops.md). Gate: **G0**.

## Objective and boundaries

Give the [stage 02 pair check](02_stops.md#bench-procedure) a typed
parameter-only route for the active position target. Implement both
the update and a separately requested inverse through the ordinary
application and console. Neither may start motion. Keep the existing
move setup and the five-word profile route compatible.

## Read and audit

Check the ESS function manual, physical pages 8, 16, 30 and 70, against
[paired writes](../../../ess_pair_writes.md#qualification-and-further-experiments)
and [positioning](../../../ess_position.md). Verify the limits, encoding,
word order, read policy and the reviewed FC10 window in the catalogue.
Keep order 1 refused. Do not add a new window or a raw register command.

### Primary evidence to recheck

[Stage 02](../../../reports/2026-12-20_ess_02.md) found that selective
move setup can use `0x0024/2` and then advance to a start. The
[inverse tests](../../../reports/2026-12-27_offline_followup.md#pair-restoration)
exercise other pairs and a target change through `0x0021/5`. Trace
both claims. Neither establishes an isolated active-pair inverse.
Keep the [existing controls](../../../reports/2026-12-27_ess_prompt_review.md#15-active-target-pair).
`codec_test.cpp` already checks the pair frame and echo.
`position_command_test.cpp` covers uncertain setup and the transition
to start after acknowledgement. The missing step is an ordinary
parameter-only update with exact readback and an explicit inverse.

## Files and interfaces

Inspect `src/profiles/ess_rs/Position.cpp`, the checked codecs,
`PositionStageApp.h`, `ProfileCandidateApp.h`, `MotionProfileApp.h`,
`ProbeApp.h`, `ProbeConsole.cpp` and the Python client. Trace
`testTargetPairInProfileRestore` and `testPairRestore`. Compare the
RodTester move path read-only. Its motion command is a separate caller.

## Implement

1. Write a failing transaction test first. Reuse typed frame and
   admission checks. If an equivalent route already exists, exercise
   it end to end and close its gaps. Never simulate a no-start operation
   by cancelling a move before its trigger. Add a bounded core step
   only where the existing public API cannot express the procedure.
2. Require exclusive ownership, no pending motion or arm, confirmed
   external trigger inhibition, checked I/O, fresh stopped and alarm-free
   evidence and known order 0. Check the drive, selection, configuration
   and serial generations through dispatch. Preserve active limits and
   stop priority. Refuse when either direction cannot meet these conditions.
3. Pin both original words from a checked read before any write. Retain
   the source ID, binding, order and before-values across later reads.
   Validate both the candidate and the return value against the existing
   target domain and sign qualifications. Reject drift from the expected
   prior. Use one FC10 at `0x0024/2` for a change and check the response,
   then one FC03 of exactly those two words. Report an unchanged request
   separately without a write.
4. Require the same gates and confirmed candidate words for the explicit
   inverse. Restore the pinned original through that same pair and verify
   both words. Keep the write and readback results distinct and retained
   until copied. Invalidate affected stored-move, interruption and group
   readiness on possible execution. Never recreate revoked speed evidence.
5. On uncertain execution or failed verification, preserve the original,
   the last observed words and the unresolved outcome. Prevent automatic
   inverse, repeat write, rearming or loss of the source on reselection.
   Define settlement for the pair itself. Test forget, release and
   reselection during a pending write, after a confirmed change awaiting
   its inverse and after an uncertain inverse. Losing the pinned source
   must never be treated as settlement. A five-word profile flag alone
   cannot track these obligations.

## Bench procedure

None: gate G0. Supply an offline plan for the G2 check in
[12](../../../prompts/ess_driver/12_qualification.md) using the stage 02 criteria.
Include a bounded positive asymmetric candidate,
the exact inverse, trigger inhibition, standstill checks, independent stop,
abort evidence and final comparison. Use actual qualified values only
in the future live case. No hardware result follows from this assignment.

## Error cases and negative tests

Run both directions with distinct high and low words. Assert the exact
frames, counts, order and CRCs. Inspect adjacent profile words before
and after. Exclude FC06 halves, five-word substitutes, save, start and
output pulses. Test stale or wrong pins, swapped words, invalid order,
range and sign, active trigger, changed binding, expired facts in queue,
busy owner and stop during staging. Inject request loss, lost ACK,
wrong echo, bad CRC, late reply, failed readback and either word differing.
Distinguish zero accepted bytes from possible execution. Prove no replay.

## Verify and exit

**Checks.** Run codec, position, position command, paired-value, profile,
interrupt, console, Python client and owner tests. The paired-values
fixture covers Arduino.
Add the pair checks to both `motion_profile_app` variants or register
an equivalent IDF case. Use CTest `bench_probe` with the compiled
fixtures. Apply COMMON package checks to any new public procedure
and verify the installed consumer.

**Acceptance.** Demonstrate one complete update and inverse with stable
originals, exact two-word readbacks and zero starts. Verify failures at
each step through the same exported path. Keep a missing implementation
Partial. An existing five-word success cannot satisfy this check.

**Blockers.** If the sources or owner cannot establish a necessary safety
condition, test refusal before TX and identify the precise missing fact
or capability. Keep that route Blocked. Readback alone cannot establish
target interpretation, physical motion or FC10 atomicity.

## Documentation

Update the pair guide, API and CLI coverage, example procedure and
[backlog](../../../backlog.md#pair-restore). Link the new evidence beside
the stage 02 result and carry outstanding physical checks into
[12](../../../prompts/ess_driver/12_qualification.md). Preserve earlier NOT RUN entries.
