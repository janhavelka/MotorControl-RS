# 18 Restart evidence and verified persistence fields

Apply [COMMON.md](../../../prompts/ess_driver/COMMON.md). Prerequisites: [01](01_coverage.md). Gate: **G0**.

## Objective and boundaries

Implement the missing application path from a checked drive restart
observation to field-level SAVE verification. The caller is the
[persistence procedure](../../../prompts/ess_driver/09_persistence.md) on the shared standalone
owner. Keep host-only observations separate. Never infer a restart
from an ACK, elapsed time, silence, UART recovery or controller boot.
Leave factory restore and automatic recommissioning refused.

## Read and audit

Read [persistence](../../../ess_persistence.md), [communication](../../../ess_communication.md),
the ESS function manual, physical page 26, and the
[restart gap](../../../backlog.md#restart-witness). Check the policy for
the JOG setter at `0x001D/3` and the application commissioning lease.
Compare RodTester's ownership and retained results read-only. Product
storage and restart decisions stay with the consumer.

### Primary evidence to recheck

The [4 December session](../../../reports/2026-12-04_owner_session.md)
recorded an unsaved JOG marker followed by the stored word after a
witnessed power cycle. Controller uptime continued. Trace the host
`witness_plan` after `persistence finish`. It describes a host procedure
outside the SAVE invocation. Preserve that evidence and the recorded
refusal of the later marker restore. Check the
[post-save silence](../../../reports/2026-12-05_post_save_silence.md)
before scheduling any new read or marker.
Reproduce the [early parent confirms and controls](../../../reports/2026-12-27_ess_prompt_review.md#18-persistence)
in `test/persistence_app_test.cpp` before extending the lease.

## Files and interfaces

Trace `verifyPersistence` in the ESS `Persistence.h` and
`Persistence.cpp`, then `PersistenceApp.h`, `CommunicationApp.h`,
`ParameterWriteApp.h`, `ProbeApp.h`, `ProbeConsole.cpp`,
`scripts/bench_probe.py` and `scripts/bench_persistence.py`. Check where
the owner clears the restart fact and where the console refuses marker
and restart requests. The core already evaluates supplied evidence.

## Implement

1. Reproduce the missing marker and restart path through the owner.
   For this witness procedure start with one unchanged,
   verified responding endpoint and a known stored JOG baseline.
   Before SAVE require the three pinned RAM JOG words to match that baseline
   or refuse. An old host log cannot establish the stored value.
   Keep the same commissioning token and invocation. Bind all steps
   to the drive, model, firmware, binding, configuration, host tuple
   and serial generation. Reject ambiguous identity or route changes.
   Preserve nested communication ownership and its confirmation rules.
2. Keep the existing SAVE admission and budget of two invocations per
   controller boot. Count failed capture attempts against the owner's
   two VERIFY slots per invocation. Distinguish them from the core's
   accepted verification count. Retain the two-second quiet interval
   through `writeEvidence.deliveredUs + SAVE_QUIET_US` after possible
   execution. Use the reviewed typed reads and JOG setter within that
   lease. Restrict additional work to the named prerequisites, marker,
   explicit restoration and verification. Bound the new steps separately
   without expanding the seven-read captures. Keep other producers out.
   Require fresh stationary, alarm-free feedback, safe inputs, a pinned
   three-word prior and exact restoration available before a marker.

   Close the quiet-period gap in the existing commissioning owner.
   The scheduled verification capture already waits. The parent
   communication session can send either `CONFIRM_BEFORE` or
   `CONFIRM_REQUESTED` before VERIFY starts, after the SAVE reply or
   after transport recovery on a lost reply. Use a fresh fixture for
   each route. The initial confirmation has used one of two slots.
   Guard both routes and any new in-lease traffic.
   Preserve the lease and the remaining confirmation
   allowance on an early refusal. Verify no transmitted bytes before
   the boundary, eligibility at equality and after it when all other
   checks pass, and no new SAVE. Use actual fake UART write times.
   Include standalone, nested and already-pending VERIFY controls.
3. Use a distinct legal unsaved speed with unchanged ramps. Verify the
   written words and retain source IDs and times. No JOG trigger, motion,
   save of the marker or automatic replay. On confirmed absence of a
   restart, provide explicit checked restoration of the original RAM
   words under the same gates. On uncertainty retain the lease and
   the evidence for reconciliation. Never repeat an uncertain write.
4. Require independent evidence of an actual drive power cycle after
   the confirmed marker, on this drive, with a nonzero correlated source
   ID and completion time in the continuous controller clock domain.
   A marker reverting on its own is insufficient. Require fresh
   evidence of the expected stored words after that restart, with no
   intervening writer. A token alone or an explicit marker restore
   cannot establish a restart. Invalidate pre-restart readiness and stale
   captures. If the controller also reset, the old in-memory lease was
   lost. Preserve host evidence separately and refuse old-session credit.
5. Feed validated facts into the existing bounded verification path.
   Require fresh identity, configuration and stationary captures after
   the restart. Preserve the existing comparison masks in the owner API,
   console and Python parser. Check live matches separately from the
   newly correlated restart evidence. Only matching covered
   fields of a SAVE can earn `VERIFIED_FIELDS`. Preserve the original
   write outcome, including UNKNOWN. Field survival cannot prove which
   write caused it. Keep the fifteen-word snapshot classified as partial.

## Bench procedure

None: gate G0. Supply simulated events and retained traces only.
Hand off the non-motion controls to [09](../../../prompts/ess_driver/09_persistence.md) under G1.
Actual restart cases remain G3 under the hands-on deferral. No marker,
save, power change or factory command on the bench in this assignment.

## Error cases and negative tests

Test missing or stale facts, wrong token, member or serial generation,
held speed inputs, marker equal to the stored word, altered ramps,
lost ACK, failed inverse and contradictory readback. Test clock reversal,
restart before marker confirmation, reuse on another invocation, an MCU
reset, manual marker restoration and silence without restart. Exercise
the quiet boundary, expired queued requests, exhausted verification slots,
lease contention and explicit finish. A prior verification must not
permit finish after sending a marker, including one with a lost ACK.
Reserve the required verification capacity before marker admission.
Keep factory refusal before TX.

## Verify and exit

**Checks.** Run persistence core, app, console, harness and bench tests,
commissioning owner, communication, JOG setter and frontend parity tests.
The current `persistence_app` fixture covers Arduino. Register an IDF
equivalent or use a registered shared fixture for the same scenarios.
Apply COMMON verification for any changed installed procedure.

**Acceptance.** On both frontends demonstrate a simulated SAVE, checked
marker, independently supplied restart observation and fresh verification
with a mix of matching and differing fields. Prove the exact masks, ordered
frames, bounded attempt counts and no replay. Demonstrate the no-restart
restore path and an uncertain result retaining its original status.
Missing application integration remains Partial.

**Blockers.** Where safe marker admission or independent evidence cannot
be established, test the specific refusal and identify the missing
input. Keep unproven endpoints excluded. A physical restart is unnecessary
for software tests and remains unverified by them.

## Documentation

Update the persistence and CLI guides, host evidence format, field
coverage and backlog. State the source and lifetime of every fact and
the explicit route back. Retain the original host-only verdicts and
the exclusions for restart, lost controller state and factory restore.
