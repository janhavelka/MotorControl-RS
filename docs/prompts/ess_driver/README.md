# ESS driver completion

Run one stage at a time under the
[execution contract](COMMON.md). The target is a typed, hardware-tested
ESS driver and reproducible procedures for firmware authors. The deliverable
is a supported subset with explicit limits on each tested model and revision.
A documented refusal is a valid result for a disputed operation.

## Where to start

Stages 13–18 are complete offline. Physical qualification remains open.
Stage IDs stay attached to their reports. **Follow manifest order** in
the table below. The numbers in the runner's list can differ from these IDs.

- [05](05_terminals.md) is the first unfinished, unarchived stage.
  Keep L1 gated on independent start-speed evidence for drive 4.
  [09](09_persistence.md) and [10](10_transport.md) have independent
  G1 controls. Check the applicable gate before selecting any live work.
  Use the [preparation prompt](../prepare_ess_driver.md) outside the
  queue when updating this plan.
- [13](13_position_readiness.md) supplies selected-drive evidence to
  05, 07 and 08. [14](14_group_readiness.md) handles group members.
  [16](16_pt_restoration.md) and [17](17_endurance_cleanup.md) use those
  interfaces before 06, 11 and 12 exercise the affected cases.
- [15](15_target_pair.md) supplies the [active pair procedure](../../ess_pair_writes.md#stage-12-offline-plan-for-g2)
  for 12. [18](18_persistence_evidence.md) supplies the simulated restart
  and quiet-period checks for 09.
- The [implementation and evidence map](../../reports/2026-12-27_ess_prompt_review.md)
  records which changes are already in the code and which are assignments.
  Use the [individual findings for 13–18](../../reports/2026-12-27_ess_prompt_review.md#individual-findings)
  for corrected inputs, existing controls and limits of each simulation.

## AgentCore handoff

1. Reconcile the [status table](#status), Git checkpoints and dated reports.
   The scheduled review of [04](04_homing.md) ended
   [blocked](../../reports/2026-12-26_ess_04.md). Its archive flag in
   [SEQUENCE.json](SEQUENCE.json) skips the interrupted review and keeps
   the stage 12 prerequisite. Remove the flag before reopening 04.
2. Keep the old scheduled runner stopped. A run waiting for usage to
   reset can retain its original selection. Confirm it has ended before
   starting a new run. Confirm exclusive ownership of
   clean, synchronized `main` and account for any unfinished work or push.
   Inspect the last handoff, [current bench state](../../hardware_bench.md#latest-recorded-image-and-settings)
   and any open live record.
3. For an authorized run load `docs/prompts/ess_driver` afresh with pushes
   enabled. In **Choose prompts…** clear the preselected entries.
   Choose one eligible unfinished stage by filename.
   Check the filename and count. **All remaining prompts** includes
   live stages. Never reuse a previous selection by list position.
4. After a blocker wait for the checkout to be released. Reconcile
   the local blocker commit with upstream before a new synchronized
   run. Check review checkpoints by filename. Select only unfinished
   eligible files. The picker can rerun completed entries and does
   not add missing prerequisites.
   AgentCore can start at review when an implementation commit already
   exists. The status table and actual prerequisites still govern scope.
   Recheck assignments modified since their earlier checkpoint.
   Respect each stage's live prerequisites.
   Keep blocked rows and their exclusions visible. See the
   [work and review instructions](COMMON.md#agentcore-work-and-review).

## Assignments

| Stage | Assignment | Depends on | Earlier wired cases or set | Gate |
| --- | --- | --- | --- | --- |
| [01](01_coverage.md) | Reconcile the driver inventory and physical evidence | None | 01–04, 20, 21 | G0 |
| [02](02_stops.md) | Stop failures, position evidence and interruption | 01 | 09, 16, 18, standalone 04 | G2 |
| [03](03_actions.md) | Enable, release, brake, alarms and position clear | 01 | 06, 07, 16, 19, standalone 18 | G2 |
| [13](13_position_readiness.md) | Position readiness and refusal diagnostics | 01, 02 | L1, V1 and position callers | G0 |
| [14](14_group_readiness.md) | Per-drive start-speed qualification for groups | 01, 13 | G1–G4, R1, shared starts | G0 |
| [15](15_target_pair.md) | Verify and restore the active target pair without a start | 01, 02 | Standalone 04, active target | G0 |
| [16](16_pt_restoration.md) | Restore stored position trials on the original drive | 01, 13, 14 | PT returns and aborts | G0 |
| [17](17_endurance_cleanup.md) | Verify cleanup for endurance workloads | 01, 13, 14, 16 | K1 and K2 | G0 |
| [18](18_persistence_evidence.md) | Restart evidence and verified persistence fields | 01 | Wired 17 | G0 |
| [04](04_homing.md) | Homing and reference evidence | 01, 03 | 07, 10, 12, standalone 05 | G2 |
| [05](05_terminals.md) | Terminal functions and limits | 01, 03, 13 | 02–07, 11 | G2 |
| [06](06_position_records.md) | Stored position records and selection | 01, 05, 13, 14, 16 | 09, 10, 13, 21 | G2 |
| [07](07_velocity.md) | Velocity, JOG and stored speed records | 01, 05, 13 | 09, 14, 18 F2, 21 | G2 |
| [08](08_tuning.md) | Drive configuration and tuning | 01, 13 | 10, 15, 16 | G2 |
| [09](09_persistence.md) | Communication settings, save and restart | 01, 18 | 17 | G1 |
| [10](10_transport.md) | RTU framing, failures and discovery | 01 | 17–19, standalone 09 | G1 |
| [11](11_bus.md) | Independent drives on a shared bus | 01, 10, 13, 14 | 09, 19, multi-drive 03/07 | G2 |
| [12](12_qualification.md) | Regression, soak and firmware handoff | 01, 02, 03, 04, 05, 06, 07, 08, 09, 10, 11, 13, 14, 15, 16, 17, 18 | 20, standalone 08/12/13/19 | G2 |

[SEQUENCE.json](SEQUENCE.json) records the dependency graph. G0 is offline,
G1 excludes motion and G2 includes bounded motion. G3 cases need external
help or hardware and remain deferred. A prerequisite supplies its recorded
result, including any exclusions. Carry those exclusions forward and skip
only dependent cases. A failed stop or unsafe ending state blocks further
live work until resolved.

## Status

Existing evidence stays credited to the images on which it was obtained.
Retain previous report links and add each dated result and remaining limit.
Revisit Blocked rows only when the recorded blocker changes. In particular,
05 must reach a reviewed Complete or Blocked outcome before 06 or 07.
If only the independent speed measurement is missing after local work,
record that blocker. Continue independent cases with explicit exclusions.

| Stage | State | Expected result |
| --- | --- | --- |
| 01 | Complete | [20 December inventory](../../reports/2026-12-20_ess_01.md) · 1,675 keys per image. The count is for stage 01. Keep the three B08v first-sample failures. Staged B08 and endurance remain open. |
| 02 | Complete | [20 December stops](../../reports/2026-12-20_ess_02.md) · G2 qualification remains partial. Retain cleanup, endpoint and I3K failures, incomplete frame counts and the original pair-only NOT RUN. See 15 for the offline inverse. |
| 03 | Complete | [21 December actions](../../reports/2026-12-21_ess_03.md) · Drive 4 measured. Retain R2a failures, timing limits and deferred brake force and other alarms. |
| 13 | Complete | [Selected readiness](../../reports/2026-12-27_ess_13.md) · [G0 audit](../../reports/2026-12-27_ess_13_14_audit.md) passed after fixes to profile deadlines and stale bindings. L1 still needs a measured minimum for drive 4. |
| 14 | Complete | [Group readiness](../../reports/2026-12-27_ess_14.md) · [G0 audit](../../reports/2026-12-27_ess_13_14_audit.md) passed after fixes to queued starts, shared input refusal and independent stops. Physical group checks remain open. |
| 15 | Complete | [Active pair](../../reports/2026-12-27_ess_15.md) · [G0 audit](../../reports/2026-12-27_ess_15_16_audit.md) passed after fixes to ownership, identity and retained results. Physical trial remains NOT RUN for 12. |
| 16 | Complete | [PT restoration](../../reports/2026-12-27_ess_16.md) · [G0 audit](../../reports/2026-12-27_ess_15_16_audit.md) passed after fixes to arm, stop and inverse checks. Stage 06 retains physical checks and group exclusions. |
| 17 | Complete | [Endurance cleanup](../../reports/2026-12-27_ess_17.md) · [G0 audit](../../reports/2026-12-27_ess_17_18_audit.md) passed after fixes to case credit, peer stops and restoration evidence. Stage 12 retains physical runs. |
| 18 | Complete | [Restart evidence](../../reports/2026-12-27_ess_18.md) · [G0 audit](../../reports/2026-12-27_ess_17_18_audit.md) passed after fixes to partial captures and host evidence. Stage 09 retains G1 controls and the G3 restart deferral. |
| 04 | Blocked | [26 December acceptance](../../reports/2026-12-26_ess_04.md) · COM13 access returned in 05. Fresh baseline, stop checks and H0/H7/H8/H9 still needed for 04. H10 refused. |
| 05 | Partial | [26 December terminals](../../reports/2026-12-26_ess_05.md) · [27 December recovery](../../reports/2026-12-27_offline_followup.md#bench-recovery) and S4 mode 0 passed. L1 refused before transmission. Require independent speed evidence and successful L1 before mode 1. |
| 06 | Blocked | [PT records reviewed 27 December](../../reports/2026-12-26_ess_06.md) · Offline checks passed. Prove same-drive return restoration, abort cleanup and group readiness before live trials. |
| 07 | Pending | PV, transitions and limit interactions |
| 08 | Blocked | [27 December tuning](../../reports/2026-12-27_ess_08.md) · Qualify returns, start speed and setting effects separately. Keep T12 FAIL. |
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
