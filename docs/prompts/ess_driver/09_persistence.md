# 09 Communication settings, save and restart

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md). Gate: **G1**.

## Objective and boundaries

Close commissioning and persistence evidence without stranding a drive.
Keep live work to non-motion cases that can return to baseline on this
fixture. The consumer owns its settings store and commissioning workflow.

## Read and audit

Read [communication](../../ess_communication.md), [persistence](../../ess_persistence.md),
the [transport review](../../reference/15_ess_transport_reaudit.md),
function pp. 5–6, 26, 68–69, 71 and hardware p. 11.

### Primary evidence to recheck

Reconcile [wired 17](../../reports/2026-11-19_wired_bench_17_communication_and_persistence.md)
with [C1 and P2–P5](../../reports/2026-12-05_owner_session_2.md),
[D1/D2 and C2](../../reports/2026-12-10_owner_session_4.md) and the
[save silence study](../../reports/2026-12-05_post_save_silence.md).
A controller reset does not witness a drive restart. Distinguish the old
D1 run from the later software correction to the wiring view.

## Files and interfaces

Inspect `Communication.cpp`, `Persistence.cpp`, `CommunicationApp.h`,
`PersistenceApp.h`, `communication_app_test.cpp`, `persistence_test.cpp`,
`persistence_app_test.cpp` and `scripts/bench_persistence.py`.

## Implement

1. Tabulate each stored word, switch override, before route, echo route,
   effective route, save, observed restart and rollback. Preserve the active
   address and evidence across host changes. Account for D1, D2, C2, P0
   and S3 results separately. Stage 10 owns foreign-format faults.
2. Track remaining `0x0018` durability, `0x0050` absolute PT after restart,
   startup under held inputs P4b/P4c and wiring after address change.
   Keep host refusals separate from drive responses. Order 1 stays refused.
3. Audit factory restore F1/F2 against backup completeness, restored fields,
   known endpoint, restricted recommissioning and independent confirmation.
   The core primitive and partial configuration snapshot cannot satisfy all
   prerequisites. Test application refusal until the full route is proven.

## Bench procedure

Use `comm-persistence` S0 for the existing non-changing control. Exercise
route transitions and lost replies offline first. For any separately
admissible save record the saved baseline, quiet interval and evidence of
readiness. Respect `SAVE_QUIET_US` for 2 s after possible execution, even
on a lost reply. Do not time a power removal from this bound. Defer cases
requiring restart, access to switches or an unverified route back.

## Error cases and negative tests

Cover an occupied address, partial backup, refused route, first reply at
the old endpoint, stale lease, lost save ACK and unknown durability. No
automatic second write or guessed scan at mixed speeds.

## Verify and exit

**Checks.** Run communication and persistence core, app, console and harness
suites. Verify pending save quiet time in the owner.

**Acceptance.** Every setting has distinct RAM, saved and active evidence
or an explicit unknown. Baseline route and retained settings are accounted for.

**Blockers.** Mark restart and factory cases deferred with the precise missing
precondition. Do not promote the application route from native tests alone.

## Documentation

Update activation and durability tables, host quiet requirements and recovery
limits in both guides and the integration handoff.
