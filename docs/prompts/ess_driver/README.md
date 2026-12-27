# ESS driver completion

Run one stage at a time under the
[execution contract](COMMON.md). The target is a typed, hardware-tested
ESS driver and reproducible procedures for firmware authors. The deliverable
is a supported subset with explicit limits on each tested model and revision.
A documented refusal is a valid result for a disputed operation.

## AgentCore handoff

1. Finish the scheduled review and acceptance of [04](04_homing.md).
   Verify the checks, CI results or recorded deferral on the exact revision,
   the dated report and its Complete or Blocked [status](#status).
   Confirm the final commit is on the upstream branch. Keep a Blocked
   outcome and its resume condition visible. It earns no completion credit.
2. Stop the scheduled runner before 05. Confirm no worker, pending push,
   interrupted turn or unresolved live session remains. Check the last
   handoff and any `live-open.md` beside it. Preserve all bench evidence
   and carry forward unknowns, access denials and restoration limits.
3. Only after these checks may the lead set `"archived": true` on 04
   in [SEQUENCE.json](SEQUENCE.json). AgentCore still sees its interrupted
   review in Git. This flag skips that review while retaining the assignment,
   report and stage 12 prerequisite. Remove the flag before reopening 04.
4. On clean, synchronized `main`, choose **AgentCore: Run Prompts** and
   `docs/prompts/ess_driver` with pushes enabled. At handoff, 01–03 have
   completed reviews and the eight remaining prompts start with
   [05](05_terminals.md). If the selection differs, reconcile Git history
   and the reports before starting. On later runs follow the
   [work and review instructions](COMMON.md#agentcore-work-and-review).

## Assignments

| Stage | Assignment | Depends on | Earlier wired cases or set | Gate |
| --- | --- | --- | --- | --- |
| [01](01_coverage.md) | Reconcile the driver inventory and physical evidence | None | 01–04, 20, 21 | G0 |
| [02](02_stops.md) | Stop failures, position evidence and interruption | 01 | 09, 16, 18, standalone 04 | G2 |
| [03](03_actions.md) | Enable, release, brake, alarms and position clear | 01 | 06, 07, 16, 19, standalone 18 | G2 |
| [04](04_homing.md) | Homing and reference evidence | 01, 03 | 07, 10, 12, standalone 05 | G2 |
| [05](05_terminals.md) | Terminal functions and limits | 01, 03 | 02–07, 11 | G2 |
| [06](06_position_records.md) | Stored position records and selection | 01, 05 | 09, 10, 13, 21 | G2 |
| [07](07_velocity.md) | Velocity, JOG and stored speed records | 01, 05 | 09, 14, 18 F2, 21 | G2 |
| [08](08_tuning.md) | Drive configuration and tuning | 01 | 10, 15, 16 | G2 |
| [09](09_persistence.md) | Communication settings, save and restart | 01 | 17 | G1 |
| [10](10_transport.md) | RTU framing, failures and discovery | 01 | 17–19, standalone 09 | G1 |
| [11](11_bus.md) | Independent drives on a shared bus | 01, 10 | 09, 19, multi-drive 03/07 | G2 |
| [12](12_qualification.md) | Regression, soak and firmware handoff | 01, 02, 03, 04, 05, 06, 07, 08, 09, 10, 11 | 20, standalone 08/12/13/19 | G2 |

[SEQUENCE.json](SEQUENCE.json) records the dependency graph. G0 is offline,
G1 excludes motion and G2 includes bounded motion. G3 cases need external
help or hardware and remain deferred. A prerequisite supplies its recorded
result, including any exclusions. Carry those exclusions forward and skip
only dependent cases. A failed stop or unsafe ending state blocks further
live work until resolved.

## Status

These states track the new assignments. Existing evidence stays credited
to the images on which it was obtained. Replace the last cell with a
dated report link and remaining limits as each stage runs.

| Stage | State | Expected result |
| --- | --- | --- |
| 01 | Complete | [20 December inventory](../../reports/2026-12-20_ess_01.md) · 1,675 keys per image. The count is for stage 01. Keep the three B08v first-sample failures. Staged B08 and endurance remain open. |
| 02 | Complete | [20 December stops](../../reports/2026-12-20_ess_02.md) · G2 qualification remains partial. Retain cleanup, endpoint and I3K failures, incomplete frame counts and missing pair-only restore. |
| 03 | Complete | [21 December actions](../../reports/2026-12-21_ess_03.md) · Drive 4 measured. Retain R2a failures, timing limits and deferred brake force and other alarms. |
| 04 | Blocked | [26 December acceptance](../../reports/2026-12-26_ess_04.md) · COM13 access returned in 05. Resolve the 05 restoration hold before fresh baseline, stop checks and H0/H7/H8/H9. H10 refused. |
| 05 | Blocked | [26 December terminals](../../reports/2026-12-26_ess_05.md) · S4 cleanup failed. Owner reconciliation of drive 4 home RAM and verified restoration required before new trials. |
| 06 | Blocked | [PT records reviewed 27 December](../../reports/2026-12-26_ess_06.md) · Offline checks passed. Resolve the 05 hold and prove same-drive return restoration, abort cleanup and group readiness before live trials. |
| 07 | Pending | PV, transitions and limit interactions |
| 08 | Blocked | [27 December tuning](../../reports/2026-12-27_ess_08.md) · Resolve the 05 cleanup hold. Qualify returns, start speed and setting effects separately. Keep T12 FAIL. |
| 09 | Pending | Route, durability and refusal matrix |
| 10 | Pending | Protocol and reference adapter limits |
| 11 | Pending | Per-address outcomes and broadcast decision |
| 12 | Pending | Image-specific qualification and workload results |

## How to read old records

The [wired index](../../archive/prompts/ess_wired_bench/README.md) retains
the original case definitions and decisions. The [standalone](../../archive/prompts/standalone/README.md)
and [multi-drive](../../archive/prompts/ess_multi_drive/broadcast_status.md)
sets retain older reviews. Keep their case IDs, firmware levels and run folder
names. For example, `wb16 F3` belongs to new stage 02. New stage numbers
never replace old IDs in a log or harness. Maintain delivered features in
place, including the shared application API, signed records and passive
debugging. No release, CI dispatch or live run follows from opening this index.

Read the [drive source review](../../reference/16_ess_driver_reaudit.md),
[transport review](../../reference/15_ess_transport_reaudit.md) and
[backlog](../../backlog.md) before choosing cases. Check the December
[existing-bench results](../../reports/2026-12-15_existing_bench_leftovers.md),
[camera observations](../../reports/2026-12-16_camera_campaign_2.md) and
[release regression](../../reports/2026-12-16_release_1.2.0.md) before
treating any earlier open item as untested. Other profiles have their
[own qualification procedures](../README.md).
