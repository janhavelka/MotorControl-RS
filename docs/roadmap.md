# Delivery roadmap

## Maintenance and integration

The [findings and qualification backlog](backlog.md) records the current
bench state, software defects and evidence needed to close each issue.
The [ESS driver plan](prompts/ess_driver/README.md#status) assigns the work.
Use the [AgentCore handoff](prompts/ess_driver/README.md#agentcore-handoff).
The [07 review](reports/2026-12-28_ess_07.md#independent-review) and
[19 driver and recovery review](reports/2026-12-28_ess_19.md#independent-review)
passed at G0. The [stage 20 rehearsal](reports/2026-12-29_ess_20.md#current-g0-evidence)
verified both host owners with the [case checks and exclusions](reports/2026-12-28_ess_19.md#inputs-for-stage-20).
The [stage 21 audit](reports/2026-12-30_ess_21.md) completed the
software queue at G0. Stage 12 requires separate selection. The
[stage 09 record](reports/2026-12-27_ess_09.md) carries forward the route,
SAVE and restart limits. The [preparation review](reports/2026-12-27_ess_prompt_review.md)
maps open software work to later hardware checks. The
[individual findings](reports/2026-12-27_ess_prompt_review.md#individual-findings)
identify the existing controls to preserve.
[Selected readiness](reports/2026-12-27_ess_13.md) and
[group readiness](reports/2026-12-27_ess_14.md) have offline coverage.
Use the [audited evidence and stop checks](reports/2026-12-27_ess_13_14_audit.md)
for L1 and each eligible group trial. Keep mode 1 deferred until L1 passes.
[Active target update and inverse](reports/2026-12-27_ess_15.md)
passed offline. Carry the [isolated G2 trial](ess_pair_writes.md#stage-12-offline-plan-for-g2)
into 12. [PT restoration](reports/2026-12-27_ess_16.md) passed in the
simulator. Keep the [15 and 16 audit](reports/2026-12-27_ess_15_16_audit.md) checks on
arm sources, stops and exact restoration for 06 and K1.
[Endurance cleanup](reports/2026-12-27_ess_17.md) covers the K1
and K2 host paths offline. Stage 12 needs the [segmented K1 plan](bench_scenarios.md#k1-segments-and-case-evidence)
and both non-home K2 runs on each eligible image. Stage 06 retains physical
endpoint and selection checks. [Stage 18](reports/2026-12-27_ess_18.md)
tested both parent confirmations and the optional JOG witness offline.
Carry the [17 and 18 audit](reports/2026-12-27_ess_17_18_audit.md)
checks for per-case restoration into 12. Stage 09 verified endpoint
changes during failed captures offline and checked baseline RAM on
the retained Arduino image. Physical restart work stays deferred.
[Stage 10](reports/2026-12-28_ess_10.md) supplies the discovery identity,
recovery and timing controls to 11 and 12. Keep the simulated late-byte
fix separate from the retained image's active-tuple scans. Electrical timing and
consumer adapter qualification remain open. L9 remains plan-only under 05.
[Stage 11](reports/2026-12-28_ess_11.md) supplies offline interruption,
readiness and restoration controls. G2 work on the fixture needs a
compatible image and independent start-speed evidence for drive 4.

Use the [stage 01 inventory](reports/2026-12-20_ess_01.md) for each image.
The [drive 4 recovery](reports/2026-12-27_offline_followup.md#bench-recovery)
is complete. L1 still needs independent start-speed evidence.
Use the [drive](reference/16_ess_driver_reaudit.md) and
[transport](reference/15_ess_transport_reaudit.md) reviews alongside the
original manuals. Keep supported behavior available through the installed
C++ API. Use the reference firmware and harness to exercise every procedure
that the hardware permits.

| Milestone | Deliverable |
| --- | --- |
| 01–03 | [Image inventory](backlog.md#coverage-by-release-image), position and stop behavior, actions and enable timing |
| 16–18 | PT restoration, workload cleanup and restart evidence tested offline. Require new physical evidence at the consuming stages. |
| 04–05 | Keep homing and terminal gates separate. [05 is blocked](reports/2026-12-28_ess_05_review.md#resume-conditions) on independent minimum rpm and activation evidence for drive 4 word 30. Require three mode 0 L1 trials and verified cleanup before separate S4 mode 1. |
| 06–08 | [Stored motion and tuning](backlog.md#stored-motion-and-tuning). Prove [PT return restoration](reports/2026-12-26_ess_06.md#return-and-cleanup-gates) and qualify each affected member on the motion declaration. [08](reports/2026-12-27_ess_08.md) remains blocked on bounded returns and independent start-speed evidence. |
| 09–11 | [Persistence, transport](backlog.md#transport-endurance-and-platform-qualification), discovery and [multi-drive behavior](backlog.md#multi-drive-broadcast-and-input-triggered-motion) |
| 19–21 | [Close implementation gaps](prompts/ess_driver/19_driver_closeout.md), [complete and rehearse the HIL runner](prompts/ess_driver/20_hil_runner.md), [verify and freeze the candidate](prompts/ess_driver/21_candidate.md) |
| 12 | [One physical campaign](prompts/ess_driver/12_qualification.md), image-specific regression and endurance, separate profile and fixture evidence, limits and handoff |

The [stage 20 rehearsal](reports/2026-12-29_ess_20.md) covers synthetic
ESS, LC57BK and TL57 selections. Stage 21 repeated smoke, K1, both K2
mixes and negative controls for each S3 image. The [case table](reports/2026-12-30_ess_21/routes.md)
retains exclusions and failed observations. Both physical matrices
remain NOT_RUN. Recheck any changed inputs before handoff.
Use the [fixture plan checks](verification.md#fixture-plan-review)
only with the matching candidate. Drive 4 word 30, the three prior
L1 trials and the separate manufacturer authorizations remain gates.

Close a driver gap with a tested operation, a measured limit or an explicit
refusal. Track unresolved failures and missing physical evidence independently.
After qualification, maintain this subset and add further behavior only for
a concrete caller. The Lichuan sets keep their own hardware gates.

FieldCore and MachineCore own production bus scheduling, machine sequences,
coordinated trajectories, interlocks, recovery decisions and qualification
under load. Use the [firmware adapter](architecture.md#firmware-adapter)
and [RodTester handoff](fieldcore_handoff.md) to check that boundary.

The current version is **1.2.0**, with the bounded ESS subset and the two
software-only Lichuan profiles described in its
[release scope](releases/1.2.0.md); the first release, 1.0.0, keeps its
[own scope](releases/1.0.0.md). Implementation, native validation and physical
qualification are separate milestones. The [backlog](backlog.md) records limits
and the [prompt index](prompts/README.md) preserves procedures. The
[dated reports](reports/README.md) and the [archive](archive/README.md)
retain successful and failed experiments.

## Delivered foundation

| Area | Current implementation | Evidence boundary |
| --- | --- | --- |
| Portable core | Exact units/coordinates, typed targets and checked ESS, LC57BK and TL57 FC03/06/10 codecs | No framework, transport, clock, heap or retry ownership |
| Bounded operations | Typed reads/settings, actions, relative/absolute/wrapped position, finite velocity, homing 1-14/17-30/33-35, discovery and explicit communication/persistence sequences | Unsupported and unresolved operations fail explicitly; four native-family gaps remain; stored PT records run relative only |
| Application reference | Cooperative owner, retained results, immutable deadlines, urgent stop, runner/capture, ordinary API/console and passive traffic observation | Software timing observations do not establish exact wire timing; no uncertain write replay |
| Groups and terminal commissioning | Up to 15 independent member requests, checked staging, per-terminal I/O facts and shared finite-move rules | Three-drive unicast evidence with wired inputs and outputs (wired bench 05-09, 13, 19); camera observations bound spread on tested cases only |
| Consumers and tooling | Shared Arduino/native ESP-IDF S3 application, S2 compile-only fixtures, strict host tools, source/install packages and CI | S3 functional evidence belongs to the exact tested image, motor and fixture; S2 hardware is unqualified |
| Documentation | Current contracts and operation coverage, source-backed FieldCore handoff, preserved manuals and bench reports | Old numbered prompts are historical delivery instructions, not current missing-feature lists |

The seven [maintainability stages](archive/prompts/maintainability/README.md)
are complete at their bounded seams and independently audited. The
[changelog](../CHANGELOG.md) records the delivered changes; the
[completion audit](archive/reports/2026-10-12_maintainability_completion.md)
and archived handoffs retain verification and remaining dependencies.
Further console-family, application-session and host settings-validator
extraction requires a new dependency/policy review. Necessary timing, exact
arithmetic and operation-specific uncertainty remain explicit. Completed prompts
do not close the native-coverage or hardware gates below.

Native velocity and homing parameter reads have checked core, application and
console results. Their ordinary routes passed on the
[2 November bench regression](reports/2026-11-02_standalone_14_bench_regression.md).
Qualified nonzero offsets use the order 0 home window. Separate offset
writes and order 1 remain refused ([paired values](ess_pair_writes.md)).

## Current bench evidence

Use the [bench guide](hardware_bench.md#latest-recorded-image-and-settings)
for the last recorded state, [open drive findings](backlog.md#exact-drive-behavior-and-motion-evidence)
for qualification limits and [reports by date](reports/README.md) for individual trials.

## Delivery record and deferred work

The table preserves completed work and the prerequisites for deferred items.
Its numbering records the earlier plan and carries no execution priority.

| Block | Prompts | State |
| --- | --- | --- |
| 1. Signed stored PT targets and PV speeds | [Wired bench 21](archive/prompts/ess_wired_bench/21_signed_stored_records.md) | Done (10 December 2026): W0b, W0c and PV4 PASS on drives 1, 2 and 4; promoted; on the promoted image P11, P9s, P3s and PV3n PASS |
| 2. One application API for console and firmware | [Standalone 18](reports/2026-12-09_standalone_18_application_api.md) | Done (10 December 2026): software complete; bench G2 PASS on image U (`3b4fb17`) |
| 3. Cleanup and complexity reviews | [Standalone 17](reports/2026-12-10_standalone_17_application_cleanup.md); period B, C and D reviews (rows 20, 34, 47 of the [unattended queue](archive/prompts/unattended_queue.md)) | 17 done (10 December 2026, image Q regression PASS). Period B, C and D reviews done (11 December 2026, [report](reports/2026-12-11_period_bcd_complexity_review.md)); R-13 diagnostics done the same day on owner agreement; [maintenance follow-ups](backlog.md#maintenance-and-fieldcore-integration) |
| 4. Owner-attended items | [Earlier procedure](archive/prompts/ess_wired_bench/owner_attended_session.md) | P0 and DIP mapping completed [9 December](reports/2026-12-09_owner_session_3.md), D1/D2 [10 December](reports/2026-12-10_owner_session_4.md). Absolute PT after restart, collision homing and broadcast research remain deferred. |
| 5. Transport timing, platforms, shaft measurement | [Standalone 09](archive/prompts/standalone/09_transport_timing.md), [12](archive/prompts/standalone/12_platforms.md), [08](archive/prompts/standalone/08_motion_measurement.md) | 09's FC03 exception route is done and 12's flash-read check (Q15) was not reproduced (10 December); 09's F9/E5 and adapter items remain; 08 is blocked on a shaft instrument; the rest needs an analyzer, S2 hardware or a shaft instrument |
| 6. Broadcast | [Multi-drive 07 and 03](archive/prompts/ess_multi_drive/broadcast_status.md) | 07 waits for its trial route; 03 does not apply while broadcast is NO-GO |
| 7. Closeout and release 1.1.0 | [Standalone 13](reports/2026-12-10_standalone_closeout.md), then [19](archive/prompts/standalone/19_release.md) | 13 done (10 December 2026). 19 done (11 December 2026): no source break after `d3e9cea` ([compatibility](reports/2026-12-10_release_compatibility.md)); tag `v1.1.0` on `73d937c` after split local verification, exact-commit CI and the bench regression ([report](reports/2026-12-11_release_1.1.0.md), [scope](releases/1.1.0.md)). |
| 8. Lichuan LC57BK-R / RC | [12A first contact, 12B closeout](prompts/lichuan_lc57bk_rs485/README.md) | 12B software closeout done (14 December 2026, [report](reports/2026-12-14_lc57bk_12b_software_closeout.md)): no LC57BK hardware tested. 12A and the 12B physical items need a fixture and stay NOT RUN |
| 9. Lichuan TLO57R / TLC57R | [Stage 12](prompts/lichuan_tl57_rs485/README.md) | Stages 10 and 11 software done (14 December 2026, host tests only, hardware NOT RUN; stage 10 `5a9a794` CI 49379531677 PASS, stage 11 `9cc1c77` CI 49389003821 PASS). Stage 12 software closeout done (14 December 2026, `75dbda1`, CI 49391554244 PASS, [report](reports/2026-12-14_tl57_12_software_closeout.md)): no TL57 hardware tested. The stage 12 physical items need a fixture and stay NOT RUN |
| 10. FieldCore consumer qualification | [Handoff](fieldcore_handoff.md) | Consumer work in FieldCore-node, read-only here |

The [ESS assignments](prompts/ess_driver/README.md) supersede the
older queue. Hands-on work remains deferred. Check the [bench state](backlog.md#drive-4-and-the-bench)
before live work.

### Lichuan profiles

The [LC57BK](prompts/lichuan_lc57bk_rs485/progress.md) and
[TL57](prompts/lichuan_tl57_rs485/progress.md) records cover separate
software profiles. The [shared prerequisite review](reports/2026-12-01_lichuan_shared_prerequisite.md)
describes their common owner contracts. The [profile backlog](backlog.md#release-and-future-profiles)
tracks physical qualification. The [TL57 JOG correction](backlog.md#tl57-jog-speed-limit)
checks admission in software. Hardware qualification remains open.

## Verification when work resumes

The [integration review](reports/2026-12-27_audit_integration.md) covers
the seven offline fixes and their regression tests. The
[follow-up](reports/2026-12-27_offline_followup.md) records the remaining
software checks and the limits of the restoration evidence. Run remote verification
on the exact revision when CI is available. The [stage 08 checks](reports/2026-12-27_ess_08.md)
bound tuning returns in software. Physical verification still requires
checked returns and independent evidence for the start-speed relation.

Implement one usable behavior through the ordinary public API, then exercise
meaningful failure/interruption paths and source/package/build checks. Inspect
the affected FieldCore boundary read-only. Record deliberate differences and
update current contracts, coverage and remaining work.

When new behavior reaches the bench, run a short regression and focused feature
checks, retain failed scenarios and the evidence needed to explain them, and
record settings restoration. Hardware not performed must remain explicit.
Read-only/documentation cleanup does not require flashing a working board.
Commit and push each tested block. Major changes need terminal CI results for
the exact commit; small documentation changes use local checks under the
[verification policy](verification.md). Native checks never substitute for
physical qualification.
