# 09 Communication settings, save and restart

Apply [COMMON.md](COMMON.md). Prerequisites: [01](../../archive/prompts/ess_driver/01_coverage.md), [18](../../archive/prompts/ess_driver/18_persistence_evidence.md). Gate: **G1**.

**Retained case specification.** Preserve this stage's [recorded outcome](README.md#status).
Resolve remaining implementation and offline checks in [19](19_driver_closeout.md)
and [20](20_hil_runner.md). Only [12](12_qualification.md) can select
these physical cases. Do not dispatch this file or repeat a blocked run.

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
with [S1/S2 and the first saves](../../reports/2026-12-04_owner_session.md),
[C1 and P2–P5](../../reports/2026-12-05_owner_session_2.md),
[C2 at 38400](../../reports/2026-12-07_bus_faults.md),
[P0 and 8E1](../../reports/2026-12-09_owner_session_3.md),
[D1/D2 and C2](../../reports/2026-12-10_owner_session_4.md) and the
[save silence study](../../reports/2026-12-05_post_save_silence.md).
A controller reset does not witness a drive restart. Distinguish the old
D1 run from the later software correction to the wiring view. The
[host restart witness](../../../scripts/bench_persistence.py#L199-L205)
uses a JOG marker after the session. Reconcile this history with the
[in-app witness](../../backlog.md#restart-witness) and the results of
[18](../../reports/2026-12-27_ess_18.md#stage-09-handoff). Keep the
external and in-lease evidence separate. Retest the
[failed capture and endpoint checks](../../reports/2026-12-27_ess_17_18_audit.md#18--failed-captures-and-field-proof)
against both compiled frontends.

## Files and interfaces

Inspect `Communication.cpp`, `Persistence.cpp`, `CommunicationApp.h`,
`PersistenceApp.h`, `communication_test.cpp`, `communication_app_test.cpp`,
`persistence_test.cpp`, `persistence_app_test.cpp` and `scripts/bench_persistence.py`.

## Implement

1. Tabulate each stored word, switch override, before route, echo route,
   effective route, save, observed restart and rollback. Preserve the active
   address and evidence across host changes. Account for D1, D2, C2, P0
   and S3 results separately. Stage 10 owns foreign-format faults.
   Reconcile the seven raw bits of `0x0003` (function p. 68) with SW1
   termination and SW2–SW5 addressing (hardware p. 11). The [photos](../../reports/2026-12-09_owner_session_3.md#dip-switches)
   identify physical settings. Leave unverified bit mappings raw.
2. Track remaining `0x0018` durability, `0x0050` absolute PT after restart,
   startup under held inputs P4b/P4c and wiring after address change.
   Keep host refusals separate from drive responses. Order 1 stays refused.
3. Audit factory restore F1/F2 against backup completeness, restored fields,
   known endpoint, restricted recommissioning and independent confirmation.
   The core primitive and partial configuration snapshot cannot satisfy all
   prerequisites. Test application refusal until the full route is proven.
4. Repeat the stage 18 simulation on both firmware frontends. Verify the marker,
   independent drive power-cycle observation, lease, post-restart
   comparison and exact field masks. Test a controller reset, a missing
   witness and a marker restored without a cycle. Require no false
   persistence credit. Keep unresolved integration explicit.
   Recheck [both parent confirmations](../../reports/2026-12-27_ess_prompt_review.md#nested-save-quiet-period)
   after a checked SAVE reply and after a lost reply and host recovery.
   Verify the exact earliest FC03 dispatch and remaining confirmation
   allowance. An ordinary VERIFY waiting correctly cannot close this gap.

## Bench procedure

Exercise route transitions and lost replies offline first. Inspect the
non-changing S0 plan from the repository root with the candidate image.

```text
python scripts/bench_scenarios.py --scenario comm-persistence --cases S0 --drives 1 2 4 --image-level 21 --firmware IMAGE --commit SHA --plan-only
```

Use the actual image level (at least 17), binary path and source SHA.
For G1 verify the running image and apply COMMON before replacing
`--plan-only` with `--run-dir build/bench/YYYY-MM-DD_wb17_slug`.
Use a unique folder. S0 has no motor writes. For any separately
admissible save record the saved baseline, quiet interval and evidence of
readiness. Exclude nested live SAVE until the parent quiet-period
regressions pass on the candidate implementation. After possible
execution, even on a lost reply, hold traffic to
that drive until `writeEvidence.deliveredUs + SAVE_QUIET_US` (2 s).
Do not time a power removal from this bound. Defer cases
requiring restart, access to switches or an unverified route back.

## Error cases and negative tests

Use existing tests for occupied or excluded address candidates, partial
backup, refused routes, old and new address echoes, lost save ACK and
unknown durability. Check one communication write and at most two explicit
confirmation reads. Expired facts prevent dispatch. The commissioning
token requires explicit release. No automatic second write or guessed
scan at mixed speeds.

## Verify and exit

**Checks.** Run communication and persistence core, app, console and harness
suites. Verify pending save quiet time in the owner.

**Acceptance.** Every setting has distinct RAM, saved and active evidence
or an explicit unknown. Baseline route and retained settings are accounted for.
Only correlated restart evidence can support verified field claims.
The host history, native simulations and G1 controls earn separate results.

**Blockers.** Mark restart and factory cases deferred with the precise missing
precondition. Do not promote the application route from native tests alone.

## Documentation

Update activation and durability tables, host quiet requirements and recovery
limits in both guides and the integration handoff.
