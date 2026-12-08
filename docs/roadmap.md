# Delivery roadmap

The first release is **1.0.0**, with the bounded ESS subset described in
[release scope](releases/1.0.0.md). Implementation, native validation and physical
qualification are separate milestones. The [backlog](backlog.md) owns remaining
work, with executable tasks in the [prompt index](prompts/README.md);
[current reports](reports/README.md) and the [archive](archive/README.md)
retain successful and failed experiments.

## Delivered foundation

| Area | Current implementation | Evidence boundary |
| --- | --- | --- |
| Portable core | Exact units/coordinates, typed targets and checked ESS and LC57BK FC03/06/10 codecs | No framework, transport, clock, heap or retry ownership |
| Bounded operations | Typed reads/settings, actions, relative/absolute/wrapped position, finite velocity, homing 1-14/17-30/33-35, discovery and explicit communication/persistence sequences | Unsupported and unresolved operations fail explicitly; four native-family gaps remain; stored PT targets accept non-negative values only |
| Application reference | Cooperative owner, retained results, immutable deadlines, urgent stop, runner/capture, ordinary API/console and passive traffic observation | Software timing observations do not establish exact wire timing; no uncertain write replay |
| Groups and terminal commissioning | Up to 15 independent member requests, checked staging, per-terminal I/O facts and shared finite-move rules | Three-drive unicast and unconnected-register evidence; wired effects, independent start timing and restart persistence remain open |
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
Nonzero homing offset interpretation remains unresolved.

## Current bench evidence

The free-shaft ESS23-RS20 has finite position, normal/fast stop, selected settings,
read/discovery and Arduino/native-IDF functional evidence. The
[position boundary checks](reports/2026-10-07_position_limits.md) verify the
conservative preparation policy: at most 2,000 rpm and 100..2,000 ms ramps. The
rate ceiling has been 50,000 command increments/s since the
[stop normal study](reports/2026-11-04_stop_normal_rate_ceiling.md); it was 200,000. The [rate experiment](reports/2026-10-07_rate_boundary.md)
records four hours and eight seconds of accumulated active testing, 4,145 finite
moves and 435 planned stop interruptions in its narrower tested envelope.

Broader experiments reproduced reset-like loss of volatile settings and
persistent RUNNING/normal-stop failures; their drive-side causes remain open.
The 2-3 November overnight run found a USB output stall on the replacement
driver (HW-12). Its cause remains open; later clean segments do not close it.
The low-rate persistent RUNNING failure (HW-01) is also unresolved. See the
[current investigation](reports/2026-11-02_standalone_promptset_audit.md#overnight-stress-run-2-3-november-2026).
Historical failed aggregates remain FAIL. There is no independent shaft
calibration, electrical timing or loaded-machine claim.

The new reads, settings, stored relative retrigger and homing methods 33/34/35
have free-shaft evidence. Switch homing needs a real fixture. The 4 November
image also includes the tested negative-position route and the one-second
post-enable wait; their limits remain in the [backlog](backlog.md).

The [16 November group/I/O audit](reports/2026-11-16_multi_drive_04_09_audit.md)
adds fresh three-drive staged/sequential moves, urgent stop, unconnected I/O
updates and exact profile restoration. It also confirms the existing refusal
after candidate-write relation revocation. This bounded run does not replace
the full standalone regression or qualify wired inputs and outputs.

## Next delivery blocks

1. **Bench-check the delivered software.**
   [Standalone 02](reports/2026-11-15_standalone_02_profile_staging.md) delivers the ordinary
   candidate/archive route. [15 stop/recovery](reports/2026-11-15_standalone_15_stop_recovery.md)
   and [16 evidence/qualification](reports/2026-11-15_standalone_16_evidence_qualification.md)
   are software complete. Candidate restoration, ordinary stop and selected
   group/I/O paths have since passed on the bench. The bench regression moved
   to the [wired bench set](prompts/ess_wired_bench/README.md):
   [01](reports/2026-11-18_wired_bench_01_baseline.md) ran the short regression
   on the wired fixture and recorded the restoration baseline;
   [20](reports/2026-11-26_wired_bench_20_soak_regression_closeout.md) ran the full
   regression on frozen image H: K1 8.53 h in five segments with 0 anomalies, K2
   standard and extended, M2/M3 and the coverage matrix; the owner-deferred cases
   of 16-19 remain. The fault-specific 15/16 hardware cases remain open;
   wired bench 16 reproduced HW-14 and Q05 on drive 4 and deferred the HW-01
   and Q04 reproductions to the owner's return
   ([report](reports/2026-11-19_wired_bench_16_alarms_and_failures.md)).
   The [15 November review](reports/2026-11-15_standalone_audit_revalidation.md)
   gives each old finding a current verdict. Optional cleanup must preserve
   frames, deadlines, retained results and command syntax.
2. **Resolve evidence-backed gaps.** Investigate exact-drive failures and source
   ambiguities before extending native access, velocity/ramp semantics, homing,
   paired setters or tuning. Keep the operation inventory current.
   Native reads, scalar setters and 28 switch homing methods are implemented.
   Stored-profile retrigger remains ACK-only. Broader N05 replacement needs
   [staging and completion evidence](ess_position.md#remaining-replacement-work).
   Collision homing and order-1 offsets remain guarded; `0x003B/0x003C` are
   readable as a D8 experiment (200, 50 on all three drives), meaning unknown.
3. **Qualify remaining hardware behavior.** Repeat overnight testing; measure
   independent shaft/electrical behavior; use actual fixtures for external I/O,
   restart/persistence, wire faults and loaded mechanics. The complete list and
   source reports are in the backlog.
4. **Finish consumer qualification in FieldCore.** RodTester already has its motor
   module, typed commands, RTU owner support and native application integration.
   Its selected board/backend and physical product/load tests remain consumer
   work; see the [current handoff](fieldcore_handoff.md). FieldCore is read-only
   here, and its pinned release is distinct from standalone main.
5. **Add input-start support and finish group qualification.** The
   [multi-drive set](prompts/ess_multi_drive/README.md) owns input arming and
   observation, wired qualification and the blocked broadcast investigation.
   Group requests, enable-wait lifetime and I/O programming are delivered and
   audited. Production broadcast remains disabled after the NO-GO result.
   Independent start skew, electrical timing and restart persistence remain
   unmeasured. The current fixture already has three drives.
6. **Publish the scoped release.** Use the [verification workflow](verification.md)
   and exact source/artifact evidence. Publication does not imply full ESS native
   coverage or close the independent qualification gates.

The [Lichuan LC57BK-R / RC promptset](prompts/lichuan_lc57bk_rs485/README.md)
now supplies a concrete second-profile research target, preserved manuals and
revised delivery stages. Its [stage 02 handoff](prompts/lichuan_lc57bk_rs485/progress.md#stage-02-handoff)
records the checked codec and package verification. The
[stage 02b probe](prompts/lichuan_lc57bk_rs485/progress.md#stage-02b-handoff)
runs through the shared owner. [Stage 03](prompts/lichuan_lc57bk_rs485/progress.md#stage-03-handoff)
adds bounded typed reads and fixture-bound declarations.
[Stage 04](prompts/lichuan_lc57bk_rs485/progress.md#stage-04-handoff) adds
acknowledged emergency stop, alarm reset and position zero.
[Stage 05](prompts/lichuan_lc57bk_rs485/progress.md#stage-05-handoff) adds
single-segment finite positioning with exact common target preparation and
separate acknowledgement and observation results. Exact-revision resolution
and physical qualification remain open.
[Stage 06](prompts/lichuan_lc57bk_rs485/progress.md#stage-06-handoff) adds
host-bounded JOG with an explicit stop, qualified common velocity mapping and
an explicit pause action.
[Stage 07](prompts/lichuan_lc57bk_rs485/progress.md#stage-07-handoff) adds
checked stored-segment staging, serial single starts and bounded speed with
an explicit stop command.
Physical I/O, automatic paths and segment-speed stop effects remain unqualified.
[Stage 08](prompts/lichuan_lc57bk_rs485/progress.md#stage-08-handoff) adds
method-specific homing setup, start and qualified zero detection. Final-position
and post-home travel qualification remain open. [Stage 09a](prompts/lichuan_lc57bk_rs485/progress.md#stage-09a-handoff)
adds motor/current reads and commissioning updates.
[Stage 09b](prompts/lichuan_lc57bk_rs485/progress.md#stage-09b-handoff)
adds checked gain, feedforward, FIR, vibration and arrival settings.
[Stage 09c](prompts/lichuan_lc57bk_rs485/progress.md#stage-09c-handoff)
adds reviewed terminal assignments, polarity, input filters and scoped outputs.
[Stage 09d](prompts/lichuan_lc57bk_rs485/progress.md#stage-09d-handoff)
adds scoped protection, brake and timing updates.
[Stage 10](prompts/lichuan_lc57bk_rs485/progress.md#stage-10-handoff) adds
qualified software-address changes and explicit save and factory-restore
acknowledgements. PA_049, durability and restart evidence remain open.
[Stage 11](prompts/lichuan_lc57bk_rs485/progress.md#stage-11-handoff) adds
bounded LC57BK discovery and verifies mixed-family scheduling, priority stop
and retained results. The [stages 01–11 audit](prompts/lichuan_lc57bk_rs485/progress.md#independent-audit-of-stages-01-through-11)
records the software corrections. Fixture-specific first contact (12A) is the
next milestone; the 12B software closeout can run before a fixture exists.

The separate [TLO57R / TLC57R promptset](prompts/lichuan_tl57_rs485/README.md)
covers the requested L-type RS485 family with three preserved manuals and
register/frame/model extraction. It is a distinct profile from LC57BK, not a
model alias or a CANopen/EtherCAT extension. Stages 01-06 are software complete:
codecs, probe, typed reads, actions, finite signed positioning and finite JOG
and velocity, with host tests only. Stages 07-12 (stored paths, homing, I/O and
settings, persistence, console integration, qualification) are not started, and
no TL57 fixture exists.

Both sets received the [October source/code audit](reports/2026-10-23_lichuan_promptset_audit.md)
and independent November audits. The 15 November application records for
[LC57BK](archive/prompts/lichuan_lc57bk_rs485/audit_application.md) and
[TL57](prompts/lichuan_tl57_rs485/audit_application.md) check every finding against
current evidence. Quick and full verification check both research bundles.
The [shared prerequisite review](reports/2026-12-01_lichuan_shared_prerequisite.md)
records the ESS sequence and owner contracts available to each family.
[TL57 Stage 01](prompts/lichuan_tl57_rs485/progress.md#stage-01-handoff) freezes
its named operation ledger and host access policy.
[TL57 Stage 02](prompts/lichuan_tl57_rs485/progress.md#stage-02-handoff)
delivers checked codecs and package checks. [Stage 02b](prompts/lichuan_tl57_rs485/progress.md#stage-02b-handoff)
delivers the TL57 responder probe through the same firmware owner as ESS and
LC57BK. [Stage 03](prompts/lichuan_tl57_rs485/progress.md#stage-03-handoff)
adds typed state and configuration observations. [Stage 04](prompts/lichuan_tl57_rs485/progress.md#stage-04-handoff)
adds six explicit actions with checked state evidence and urgent stop.
[Stage 05](prompts/lichuan_tl57_rs485/progress.md#stage-05-handoff) delivers signed finite
positioning through both ordinary firmware images.
[Stage 06](prompts/lichuan_tl57_rs485/progress.md#stage-06-handoff) adds signed finite JOG with
a host-dispatched normal stop and separate running and stopped observations.
Stage 11 adds bounded TL57 scans.
Advertised hardware support requires a qualified fixture.

Other RS485 profiles require a concrete target and reviewed sources. CANopen
belongs in a separate future library with the agreed motion vocabulary; no
universal transport framework or speculative shared package is planned here.

## Completion criteria for each block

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
