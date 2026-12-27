# 14 Per-drive start-speed qualification for groups

Apply [COMMON.md](../../../prompts/ess_driver/COMMON.md). Prerequisites: [01](01_coverage.md), [13](13_position_readiness.md). Gate: **G0**.

## Objective and boundaries

Allow an application to supply independent start-speed evidence for a
specific current group member after revocation. Make every member pass
its own checks before a group move or shared position arm. Keep motor
requests unicast and machine coordination in the consumer.

## Read and audit

Review [group moves](../../../console.md#different-member-targets),
[shared inputs](../../../ess_input_start.md), the [bus owner](../../../bus_owner.md)
and [11](../../../prompts/ess_driver/11_bus.md). Compare RodTester's selected-axis prerequisites
read-only. Keep group membership and fixture sequencing out of the codec.

### Primary evidence to recheck

The [27 December group inspection](../../../reports/2026-12-27_offline_followup.md#why-l1-refused)
showed identical six-word profiles on 1, 2 and 4. Only 4 required a
relation. Reproduce this state offline. Verify what the per-address
revocation bits survive and what a new group declaration discards.
Separate candidate writes, unchanged candidates and contradictory reads.
The [group checks](../../../reports/2026-12-27_ess_prompt_review.md#14-group-members)
already refuse a revoked member before writes. The missing capability
is requalification on the current declaration.

## Files and interfaces

Trace `GroupApp.h` from `memberFacts` and `NO_START_SPEED_RELATION`
through declaration, plan submission and staging. Check `DriveGroup.h`,
`ProbeApp.h`, `ProbeApp.cpp`, `ProbeConsole.cpp`, `MotionReadinessApp.h`,
`InputStartApp.h` and `PositionStageApp.h`. Follow member evidence
through `bench_probe.py`, `bench_multi.py`, `bench_input_starts.py` and
`bench_soak_wired.revoked_relation`.

## Implement

1. Reproduce the current refusal in `group_app_test.cpp`. Implement a
   bounded, typed per-member installation and inspection route through
   the ordinary shared application, CLI and Python client. Reuse 13's
   evidence and age rules. Keep required and currently satisfied as
   separate facts. Installing a relation issues no drive traffic.
2. Require an idle owner, current group declaration, exact member and
   target, known identity, binding, serial and configuration generations,
   matching fresh profile and supported word and rpm. Bind the witness
   to this declaration. Keep the original qualification time. A read,
   reordering, recovery or clear cannot manufacture a new witness.
   Preserve the address's underlying revocation across group replacement.
   A selected-axis install cannot satisfy a member or vice versa.
   Trace `serviceMotionProfile` in `MotionProfileApp.h`. Its drift
   check currently runs only for the selected profile. Install synthetic
   10/47 on selected drive 1, then read 61 for that drive during group
   declaration. The selected check still accepts the cached 10/47.
   Reverse the read order under startup policy and repeat with a
   member install once available. Invalidate contradicted readiness
   without revoking unrelated members or copying qualifications
   between bindings.
3. Apply the same rule to staged and sequential moves, individual
   member intents, saved plans and shared function 7 position arms.
   Check every member before the first write. Bound use by the oldest
   required fact, including the relation, through setup and start.
   Check expiry or invalidation while queued, during staging and
   before an input pulse. Keep separate PT/PV record semantics.
   Name the failing member and check. If work already reached a drive,
   retain its exact outcome and apply the existing stop policy.
4. Integrate the host checks with wired 19 G1–G4 and R1, shared B1 and
   the K1 preflight. Verify the actual declaration used for motion.
   A temporary `group set` followed by `group clear` cannot qualify
   the next group. Check each renewed declaration after returns.
   Preserve per-drive original snapshots and independent stop evidence.
   Replace the K1 restart advice in `bench_soak_wired.py`. Preserve its
   refusal before changes. In `bench_scenarios.py` cover the remaining
   `--leave-profile` paths for group stop-input and non-interrupt
   input-start series. Limits and interrupts already reject this option.
   Prevent live use from skipping cleanup.
   Require a verified inverse when changed, then requalify as needed
   or exclude the case before changing anything. Update the scenario
   guide. Preserve old records. No reset, automatic retry or broadcast.

## Bench procedure

None: gate G0. Give [11](../../../prompts/ess_driver/11_bus.md) and [12](../../../prompts/ess_driver/12_qualification.md) the
preflight and explicit exclusions for members lacking measured evidence.

## Error cases and negative tests

Use distinct synthetic minima on 1, 2 and 4 with the same raw word.
Check one revoked member, multiple revocations, wrong drive, duplicate
address, missing or stale facts, drift, future time, mismatched generation,
busy install and capacity bounds. Reject a speed below one member's
minimum before any member write or ON. Exercise valid installation,
expiration, clear and redeclaration in a different order. Check that
an unrelated member keeps its own policy. Test a partial stage, lost
ACK and independent stop on one member. Retain uncertainty without
replay. A failed refresh must never restore stale readiness. Include
an explicit install on a previously unrevoked member. Either reject
an unsupported install or apply its stated minimum. Never silently
substitute the raw word after accepting a qualification.

Repeat [13's trigger test](13_position_readiness.md#error-cases-and-negative-tests)
with only a later member's `0x0020` changed. The current two-member
fixture admits that pulse. Require zero pulses for the group, the correct
member diagnosis, retained staging and no extra traffic between final
state and ON. Include a clean control and recheck the read budget.

## Verify and exit

**Checks.** Run both frontend group, position start-speed and input-start
suites, CTest `bench_probe` with both compiled group fixtures,
`driver_console_parity`, `input_start_console_parity`, multi-drive,
shared input and wired soak tests. Check storage, group reply size and both firmware
builds under COMMON.

**Acceptance.** Show the initial refusal, a successful qualified group
plan and shared position arm in simulation, and refusal after revocation.
Verify exact per-member frames and result ownership, including no later
start after invalidation. An inspection flag or an always-refused route
alone leaves this assignment Partial.

**Blockers.** Unmeasured speed relations keep affected physical cases
excluded. A simulated pass cannot qualify synchronized motion or an
endurance workload.

## Documentation

Document the public route, declaration lifetime, diagnostic fields and
requalification sequence. Update group, input-start, bench and CLI guides
and record the interfaces needed by PT return and endurance callers.
