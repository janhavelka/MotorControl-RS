# ESS driver completion

Run one stage at a time under the
[execution contract](COMMON.md). The target is a typed, hardware-tested
ESS driver and reproducible procedures for firmware authors. The deliverable
is a supported subset with explicit limits on each tested model and revision.
A documented refusal is a valid result for a disputed operation.

## Where to start

Load `docs/prompts/ess_driver`. For a fresh selection choose **Only the
next prompt** and check for [09_persistence.md](09_persistence.md).
The first two assignments are independent G1 procedures. Start offline
and apply the [live gates](COMMON.md#gates-and-live-work) before any
bench access. No G0 implementation remains in the picker.

| Runner order | Stage and disposition |
| --- | --- |
| 1–2 | [09](09_persistence.md) rechecks the [SAVE witness and quiet interval](../../reports/2026-12-27_ess_17_18_audit.md) before S0. [10](10_transport.md) covers transport and discovery. Neither requires L1. |
| 3 | [05](05_terminals.md) is [blocked on drive 4 L1 evidence](../../reports/2026-12-28_ess_05_review.md#resume-conditions). Preserve the [recovery](../../reports/2026-12-27_offline_followup.md#bench-recovery) and [readiness audit](../../reports/2026-12-27_ess_13_14_audit.md). Never repeat the original inverse. Require three qualifying L1 trials before separate S4 mode 1. |
| 4–5 | [06](06_position_records.md) and [07](07_velocity.md) need a reviewed disposition for 05. Recheck the [PT return and abort path](../../reports/2026-12-27_ess_15_16_audit.md) before reopening affected trials. |
| 6–7 | [08](08_tuning.md) retains the tuning exclusions and interrupted review. [11](11_bus.md) needs the 10 results and the group readiness evidence. |
| 8 | [12](12_qualification.md) runs last. Check all 17 prerequisite outcomes, including the exclusions from 04 and the physical work left by the G0 audits. |

## AgentCore handoff

1. Keep the old scheduled tasks disabled. A runner waiting for usage can
   retain an old selection. Verify the checkout lock is free, the prior
   session has ended and `main` is clean and synchronized. Check the
   [bench state](../../hardware_bench.md#latest-recorded-image-and-settings)
   and `build/bench/live-open.md` before planning any live work.
2. Run `python scripts/check_promptset.py` from the repository root.
   Load the folder afresh with pushes enabled. Check the filename at
   confirmation. The original stage IDs differ from picker positions.
   **All remaining prompts** includes blocked reviews and G2 motion.
   Choose one eligible stage at a time.
3. For a later independent stage use **Choose prompts…**, clear the
   preselection and select just that file. The picker does not enforce
   prerequisites. Compare the [status table](#status), dated reports
   and [Git checkpoints](../../reports/2026-12-27_ess_prompt_review.md#agentcore-queue-after-the-audits).
   The current assignments apply even when the
   runner resumes directly at review.
4. A blocker stops the queue with a local commit. After AgentCore
   releases the checkout, reconcile and push that commit before a new
   run. Preserve the first failure and skip dependent cases.
   See the [review rules](COMMON.md#agentcore-work-and-review).

The [archive](../../archive/prompts/ess_driver/README.md) keeps 01–03
and 13–18 complete and 04 blocked. Their filenames and dependencies
remain in [SEQUENCE.json](SEQUENCE.json). Physical qualification stays
open where recorded. Use the [lead preparation prompt](../prepare_ess_driver.md)
outside the queue for later updates.

## Assignments

| Stage | Assignment | Depends on | Earlier wired cases or set | Gate |
| --- | --- | --- | --- | --- |
| [01](../../archive/prompts/ess_driver/01_coverage.md) | Reconcile the driver inventory and physical evidence | None | 01–04, 20, 21 | G0 |
| [02](../../archive/prompts/ess_driver/02_stops.md) | Stop failures, position evidence and interruption | 01 | 09, 16, 18, standalone 04 | G2 |
| [03](../../archive/prompts/ess_driver/03_actions.md) | Enable, release, brake, alarms and position clear | 01 | 06, 07, 16, 19, standalone 18 | G2 |
| [13](../../archive/prompts/ess_driver/13_position_readiness.md) | Position readiness and refusal diagnostics | 01, 02 | L1, V1 and position callers | G0 |
| [14](../../archive/prompts/ess_driver/14_group_readiness.md) | Per-drive start-speed qualification for groups | 01, 13 | G1–G4, R1, shared starts | G0 |
| [15](../../archive/prompts/ess_driver/15_target_pair.md) | Verify and restore the active target pair without a start | 01, 02 | Standalone 04, active target | G0 |
| [16](../../archive/prompts/ess_driver/16_pt_restoration.md) | Restore stored position trials on the original drive | 01, 13, 14 | PT returns and aborts | G0 |
| [17](../../archive/prompts/ess_driver/17_endurance_cleanup.md) | Verify cleanup for endurance workloads | 01, 13, 14, 16 | K1 and K2 | G0 |
| [18](../../archive/prompts/ess_driver/18_persistence_evidence.md) | Restart evidence and verified persistence fields | 01 | Wired 17 | G0 |
| [04](../../archive/prompts/ess_driver/04_homing.md) | Homing and reference evidence | 01, 03 | 07, 10, 12, standalone 05 | G2 |
| [09](09_persistence.md) | Communication settings, save and restart | 01, 18 | 17 | G1 |
| [10](10_transport.md) | RTU framing, failures and discovery | 01 | 17–19, standalone 09 | G1 |
| [05](05_terminals.md) | Terminal functions and limits | 01, 03, 13 | 02–07, 11 | G2 |
| [06](06_position_records.md) | Stored position records and selection | 01, 05, 13, 14, 16 | 09, 10, 13, 21 | G2 |
| [07](07_velocity.md) | Velocity, JOG and stored speed records | 01, 05, 13 | 09, 14, 18 F2, 21 | G2 |
| [08](08_tuning.md) | Drive configuration and tuning | 01, 13 | 10, 15, 16 | G2 |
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
| 09 | Complete | [Communication, SAVE and restart](../../reports/2026-12-27_ess_09.md#independent-review) · Both frontend simulations and G1 S0 passed. Host checks reject partial tables. Physical restart and factory cases remain deferred. |
| 10 | Complete | [28 December transport review](../../reports/2026-12-28_ess_10.md#independent-review) · D2 drive evidence with host FAIL and verified offline restoration, D3 PASS on retained Arduino. Late-byte fix verified in simulation. Electrical timing, unknown senders and consumer backend qualification remain open. |
| 05 | Blocked | [26 December terminals](../../reports/2026-12-26_ess_05.md) · [27 December recovery](../../reports/2026-12-27_offline_followup.md#bench-recovery) and S4 mode 0 passed. [28 December review](../../reports/2026-12-28_ess_05_review.md) · L1 refused before TX. Need independent minimum rpm and activation evidence for drive 4 word 30, then three L1 passes before S4 mode 1. L9 stays plan-only. |
| 06 | Blocked | [PT records reviewed 27 December](../../reports/2026-12-26_ess_06.md) · Offline checks passed. Prove same-drive return restoration, abort cleanup and group readiness before live trials. |
| 07 | Pending | PV, transitions and limit interactions |
| 08 | Blocked | [27 December tuning](../../reports/2026-12-27_ess_08.md) · Qualify returns, start speed and setting effects separately. Keep T12 FAIL. |
| 11 | Blocked | [28 December independent review](../../reports/2026-12-28_ess_11.md#independent-review-findings) · Offline checks passed. G2 needs drive 4 minimum rpm and activation evidence for word 30 on the exact layout, a compatible image and fresh per-member checks. L9 stays plan-only. |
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
