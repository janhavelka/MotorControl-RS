# ESS driver completion

Run one stage at a time under the
[execution contract](COMMON.md). The target is a typed, hardware-tested
ESS driver and reproducible procedures for firmware authors. The deliverable
is a supported subset with explicit limits on each tested model and revision.
A documented refusal is a valid result for a disputed operation.

## Where to start

Run `python scripts/hil.py --plan` at the repository root. This offline
command lists qualification groups, outstanding software stages and
historical case IDs by image. It checks the stage 01 expected keys,
map and observations together. The recorded verdicts belong only to
the original images. Use `python scripts/hil.py --check` for a short check.
It never imports device drivers, opens a port or grants qualification.
Stage 20 must deliver the execution and grading paths before stage 21
can freeze a candidate. Reuse the existing individual tools as components.

| Order | Work | Output |
| --- | --- | --- |
| 1 | [07](07_velocity.md) · offline | Velocity, JOG, PV, F2 and PV6 software and regressions |
| 2 | [19](19_driver_closeout.md) · offline | Close remaining driver, owner and restoration gaps for every retained assignment and both Lichuan profiles |
| 3 | [20](20_hil_runner.md) · offline | One campaign runner with bounded dispatch, grading and simulated rehearsal |
| 4 | [21](21_candidate.md) · offline | Verify consumers, both firmware builds, exclusions and candidate identity |
| 5 | [12](12_qualification.md) · separately selected HIL | Execute the frozen cases and publish evidence by fixture and image |

## AgentCore handoff

1. Keep the old scheduled tasks disabled. Check the checkout lock,
   runner state and clean synchronized `main` before starting. A parked
   selection may predate this order. Resume a pending host review before
   choosing the next prompt. Never resume a parked bench selection. Use
   `python scripts/check_promptset.py` and compare the [ledger](#status)
   with current Git checkpoints, reports and actual implementation.
2. Load `docs/prompts/ess_driver` with pushes enabled. Select the eligible
   **host** assignments in order. The first is 07. Use **Choose prompts…**
   to exclude the physical stage. The picker can include 12 and does not
   enforce the dependencies. **All remaining prompts** would cross the bench
   boundary. Verify the filename and stage number.
3. Accept the recorded outcomes for the archived case specifications
   as inputs, including the unresolved limits of 04, 05, 06, 08 and 11.
   The original archive holds 01–04 and 13–18. `case_spec` marks 05, 06,
   08–11 retained here at their cited paths. Each remains excluded from
   dispatch. Complete each new software prerequisite, including its
   independent review, before proceeding. A new blocker stops the queue.
   Once the checkout is released the lead reconciles and pushes the local
   checkpoint and reviews the [resume rules](COMMON.md#agentcore-work-and-review).
4. End automatic work at 21. Select 12 separately for a frozen candidate
   with the required authorization, fixture and [live gates](COMMON.md#gates-and-live-work).
   Check [bench state](../../hardware_bench.md#latest-recorded-image-and-settings)
   and the exclusive `build/bench/live-open.md` record. No hardware runs during preparation.
   A defect or missing software route during HIL returns to offline work
   and a new freeze. Keep previous failures and never replay uncertain writes.

The [lead preparation prompt](../prepare_ess_driver.md) remains outside
this queue.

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
| [07](07_velocity.md) | Velocity, JOG and stored speed records | 01, 05, 13 | 09, 14, 18 F2, 21 | G0 |
| [08](08_tuning.md) | Drive configuration and tuning | 01, 13 | 10, 15, 16 | G2 |
| [11](11_bus.md) | Independent drives on a shared bus | 01, 10, 13, 14 | 09, 19, multi-drive 03/07 | G2 |
| [19](19_driver_closeout.md) | Close driver and recovery gaps offline | 01, 02, 03, 04, 05, 06, 07, 08, 09, 10, 11, 13, 14, 15, 16, 17, 18 | 02–19, 21 and profile cases | G0 |
| [20](20_hil_runner.md) | Build and rehearse the HIL runner | 19 | All retained case families | G0 |
| [21](21_candidate.md) | Verify and freeze the software candidate | 19, 20 | Candidate builds and simulated campaigns | G0 |
| [12](12_qualification.md) | Regression, soak and firmware handoff | 01, 02, 03, 04, 05, 06, 07, 08, 09, 10, 11, 13, 14, 15, 16, 17, 18, 19, 20, 21 | All approved cases and workloads | G2 |

[SEQUENCE.json](SEQUENCE.json) records the dependency graph. G0 is offline,
G1 excludes motion and G2 includes bounded motion. G3 cases need external
help or hardware and remain deferred. A prerequisite supplies its recorded
result, including any exclusions. Carry those exclusions forward and skip
only dependent cases. A failed stop or unsafe ending state blocks further
live work until resolved.

### Where to close each gap

The earlier assignments contain both code requirements and bench
instructions. Keep their IDs in every case record. Use 21 to verify the
handoff for all rows before selecting any part of 12.

| Source | Software and simulation | Evidence in 12 |
| --- | --- | --- |
| 01–03, 15 | 19 checks public callers, action failures and the two-word inverse. 20 checks case attribution and stops. | Baseline, stop, actions, eligible pair trials and per-image coverage |
| 04–05, 13–14 | 19 checks homing, start-speed and membership guards. 20 enforces independent evidence and trial order. | H cases, terminals, L1 before separate S4 mode 1 where admitted |
| 06–08, 16 | 07 owns velocity, JOG, F2 and PV6. 19 closes PT returns and tuning. 20 grades selectors, restoration and exclusions. | Admitted PT/PV, limit interactions and setting effects |
| 09–11, 18 | 19 checks persistence, timing, discovery and group cleanup. 20 handles independent outcomes. | Eligible G1 controls and bounded multi-drive trials |
| 17, original 12 | 20 completes workload accounting. 21 verifies both frameworks, consumers, strict coverage and fault simulations. | Smoke, segmented K1, both K2 comparisons and restoration per image |
| LC57BK 12A/12B, TL57 12 | 19 rechecks supported operations. 20 implements separate fixture branches. | Authorized first contact and supported procedures per actual fixture |

## Status

Existing evidence stays credited to the images on which it was obtained.
Retain previous report links and add each dated result and remaining limit.
Treat the Blocked rows of retained specifications as historical
outcomes. Revisit their evidence at 19 and preserve every exclusion.
Blocked means no pass. A missing measurement alone does not block
verified software and simulated controls. A missing implementation does.
Record later physical results in 12 with the original case IDs.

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
| 07 | Complete | [Velocity, JOG and PV review](../../reports/2026-12-28_ess_07.md#independent-review) · G0 only. F2, PV6 cleanup and selector checks passed. First PV6 and R5 failures, A11e and unowned input transitions remain open. |
| 08 | Blocked | [27 December tuning](../../reports/2026-12-27_ess_08.md) · Qualify returns, start speed and setting effects separately. Keep T12 FAIL. |
| 11 | Blocked | [28 December independent review](../../reports/2026-12-28_ess_11.md#independent-review-findings) · Offline checks passed. G2 needs drive 4 minimum rpm and activation evidence for word 30 on the exact layout, a compatible image and fresh per-member checks. L9 stays plan-only. |
| 19 | Complete | [29 December independent review](../../reports/2026-12-28_ess_19.md#independent-review) · G0 only. Return, stop, inverse and PT controls passed. Drive 4 word 30 still needs independent minimum rpm and activation evidence. [Inputs for 20](../../reports/2026-12-28_ess_19.md#inputs-for-stage-20). |
| 20 | Complete | [30 December independent review](../../reports/2026-12-29_ess_20.md#current-g0-evidence) · G0 only. Both simulated owners exercised success and failure, segmented K1, both K2 mixes and separate profile fixtures. Keep exclusions and failed observations. Candidate verification remains with 21. |
| 21 | Complete | [31 December independent audit](../../reports/2026-12-30_ess_21.md#independent-audit-of-7ca5b62) · G0 only. Full local verification, both S3 builds, strict joins and simulated campaigns checked. Keep [six failed observations, refusals and fixture holds](../../reports/2026-12-30_ess_21/routes.md). No physical credit. Remote CI deferred and unverified. |
| 12 | Pending | Physical campaign, exclusions and image-specific workload results |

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
treating any earlier open item as untested. Other profiles have [separate fixture procedures](../README.md)
within the campaign. Do not mix fixtures or observations.
