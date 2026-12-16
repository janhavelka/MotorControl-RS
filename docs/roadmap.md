# Delivery roadmap

## Maintenance and integration

The reusable ESS library and standalone examples cover the current integration
goal. No further library feature is scheduled. Start the next machine integration
with the [firmware adapter](architecture.md#firmware-adapter) in the consumer.
FieldCore's [RodTester](fieldcore_handoff.md) already has a software adapter.
Its board timing and physical qualification remain open.

| What triggers work | Where it belongs |
| --- | --- |
| A supported operation fails, regresses or stops building | Fix it here and test the failing case. Preserve existing compatibility and evidence checks. |
| A consumer needs a drive operation the public API cannot express | Name the caller and acceptance case. Add the smallest typed operation or correction here, verify it and stop. |
| A machine needs scheduling, interlocks, coordinated workflows, recovery policy or board qualification | Implement and test those decisions in the consuming firmware. |
| An unused vendor command, another profile or a broader bench campaign remains open | Keep the gap recorded. Revisit it when a consumer depends on it. |

The current version is **1.1.0**, with the bounded ESS subset and the two
software-only Lichuan profiles described in its
[release scope](releases/1.1.0.md); the first release, 1.0.0, keeps its
[own scope](releases/1.0.0.md). Implementation, native validation and physical
qualification are separate milestones. The [backlog](backlog.md) records limits
and the [prompt index](prompts/README.md) preserves procedures. The
[current reports](reports/README.md) and the [archive](archive/README.md)
retain successful and failed experiments.

## Delivered foundation

| Area | Current implementation | Evidence boundary |
| --- | --- | --- |
| Portable core | Exact units/coordinates, typed targets and checked ESS and LC57BK FC03/06/10 codecs | No framework, transport, clock, heap or retry ownership |
| Bounded operations | Typed reads/settings, actions, relative/absolute/wrapped position, finite velocity, homing 1-14/17-30/33-35, discovery and explicit communication/persistence sequences | Unsupported and unresolved operations fail explicitly; four native-family gaps remain; stored PT records run relative only |
| Application reference | Cooperative owner, retained results, immutable deadlines, urgent stop, runner/capture, ordinary API/console and passive traffic observation | Software timing observations do not establish exact wire timing; no uncertain write replay |
| Groups and terminal commissioning | Up to 15 independent member requests, checked staging, per-terminal I/O facts and shared finite-move rules | Three-drive unicast evidence with wired inputs and outputs (wired bench 05-09, 13, 19); independent start timing remains unmeasured |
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

The bench has three ESS23-RS20 drives (raw model `0x4EEA`, firmware word
`0x0029`) at addresses 1, 2 and 4 on one bus, with free shafts, and a
relay/MOSFET fixture on inputs X0-X3 and drive 4's Y0 ([bench I/O](bench_io.md)).

- **Position envelope.** The [position boundary checks](reports/2026-10-07_position_limits.md)
  verify at most 2,000 rpm and 100..2,000 ms ramps. The rate ceiling has been
  50,000 command increments/s since the
  [stop normal study](reports/2026-11-04_stop_normal_rate_ceiling.md). The
  [rate experiment](reports/2026-10-07_rate_boundary.md) records about four
  hours of active testing in its narrower envelope.
- **Wired bench 01-20** (18-26 November, unattended under D15): wired inputs
  and outputs, stop and release inputs, input-started motion on one and three
  drives, limit inputs and soft limits, switch homing with host-driven
  switches, PT records (word order 0, signed targets), velocity, JOG and
  PV, control and tuning, alarms, link loss, and the K1 soak of 8.53 h with no
  anomaly. Status per prompt is in the [set README](prompts/ess_wired_bench/README.md#status).
- **Camera** on [15](reports/2026-12-15_camera_campaign.md) and
  [16 December](reports/2026-12-16_camera_campaign_2.md): shaft angles from a
  USB camera; the ramp words are ms from standstill to the commanded speed,
  now used by the velocity acceleration ramp. Not a calibrated instrument.
- **Owner sessions** on [4](reports/2026-12-04_owner_session.md),
  [5](reports/2026-12-05_owner_session_2.md) and
  [7 December](reports/2026-12-07_bus_faults.md) (D16): saves and persistence
  across shared-supply power cycles, communication changes, bus faults (L2,
  L4, U1), ten-minute soaks at 115200, 38400, 19200 and 9600 8N1, and the D17
  first-reply rule at 38400.

Still open: the drive-side causes of HW-01, Q04 and Q05, the USB stall HW-12,
real switches and loads, electrical timing, calibrated shaft measurement and
S2 hardware. Historical failed aggregates remain FAIL. The
[backlog](backlog.md) lists every item with its source report.

## Delivery record and deferred work

The table preserves completed work and the prerequisites for deferred items.
Its numbering records the earlier plan and carries no execution priority.

| Block | Prompts | State |
| --- | --- | --- |
| 1. Signed stored PT targets and PV speeds | [Wired bench 21](prompts/ess_wired_bench/21_signed_stored_records.md) | Done (10 December 2026): W0b, W0c and PV4 PASS on drives 1, 2 and 4; promoted; on the promoted image P11, P9s, P3s and PV3n PASS |
| 2. One application API for console and firmware | [Standalone 18](reports/2026-12-09_standalone_18_application_api.md) | Done (10 December 2026): software complete; bench G2 PASS on image U (`3b4fb17`) |
| 3. Cleanup and complexity reviews | [Standalone 17](reports/2026-12-10_standalone_17_application_cleanup.md); period B, C and D reviews (rows 20, 34, 47 of the [unattended queue](prompts/unattended_queue.md)) | 17 done (10 December 2026, image Q regression PASS). Period B, C and D reviews done (11 December 2026, [report](reports/2026-12-11_period_bcd_complexity_review.md)); R-13 diagnostics done the same day on owner agreement; minor items are backlog rows |
| 4. Owner-attended items | [Owner-attended session](prompts/ess_wired_bench/owner_attended_session.md) and the [deferred table](prompts/ess_wired_bench/README.md#deferred-to-owner-return): drive 2 restart by plug pull (17 P0), DIP inspection, absolute PT after a restart, collision homing, 19 B1-B5 and K1 | Needs the owner at the bench; collision homing also needs a hard stop and the vendor's encoding |
| 5. Transport timing, platforms, shaft measurement | [Standalone 09](prompts/standalone/09_transport_timing.md), [12](prompts/standalone/12_platforms.md), [08](prompts/standalone/08_motion_measurement.md) | 09's FC03 exception route is done and 12's flash-read check (Q15) was not reproduced (10 December); 09's F9/E5 and adapter items remain; 08 is blocked on a shaft instrument; the rest needs an analyzer, S2 hardware or a shaft instrument |
| 6. Broadcast | [Multi-drive 07 and 03](prompts/ess_multi_drive/README.md) | 07 waits for its trial route; 03 does not apply while broadcast is NO-GO |
| 7. Closeout and release 1.1.0 | [Standalone 13](reports/2026-12-10_standalone_closeout.md), then [19](prompts/standalone/19_release.md) | 13 done (10 December 2026). 19 done (11 December 2026): no source break after `d3e9cea` ([compatibility](reports/2026-12-10_release_compatibility.md)); tag `v1.1.0` on `73d937c` after full verification, exact-commit CI and the bench regression ([report](reports/2026-12-11_release_1.1.0.md), [scope](releases/1.1.0.md)). GitHub Release published 11 December 2026 |
| 8. Lichuan LC57BK-R / RC | [12A first contact, 12B closeout](prompts/lichuan_lc57bk_rs485/README.md) | 12B software closeout done (14 December 2026, [report](reports/2026-12-14_lc57bk_12b_software_closeout.md)): no LC57BK hardware tested. 12A and the 12B physical items need a fixture and stay NOT RUN |
| 9. Lichuan TLO57R / TLC57R | [Stage 12](prompts/lichuan_tl57_rs485/README.md) | Stages 10 and 11 software done (14 December 2026, host tests only, hardware NOT RUN; stage 10 `5a9a794` CI 49379531677 PASS, stage 11 `9cc1c77` CI 49389003821 PASS). Stage 12 software closeout done (14 December 2026, `75dbda1`, CI 49391554244 PASS, [report](reports/2026-12-14_tl57_12_software_closeout.md)): no TL57 hardware tested. The stage 12 physical items need a fixture and stay NOT RUN |
| 10. FieldCore consumer qualification | [Handoff](fieldcore_handoff.md) | Consumer work in FieldCore-node, read-only here |

On 11 December 2026 the owner deferred all wiring and hardware changes. Blocks 4, 5
and 6, LC57BK 12A and the TL57 fixture items wait for that to be lifted; bench runs
on the existing wiring stay authorized.

Blocks 1 and 2 finished on 10 December 2026: block 1 removed the
"non-negative stored PT targets" limit, and block 2's bench G2 passed on image
U. The [standalone closeout](reports/2026-12-10_standalone_closeout.md) listed
what remained before 1.1.0; the [1.1.0 scope](releases/1.1.0.md) states the
limits that remain.

### Lichuan profiles

The [LC57BK-R / RC set](prompts/lichuan_lc57bk_rs485/README.md) delivered
stages 01-11 in software: checked codecs, probe, typed reads, actions, finite
positioning, JOG and pause, stored segments, homing, native settings, address
commissioning, explicit save and factory restore, and bounded discovery with
mixed-family scheduling. The [progress record](prompts/lichuan_lc57bk_rs485/progress.md)
keeps each stage handoff and the [audit of stages 01-11](prompts/lichuan_lc57bk_rs485/progress.md#independent-audit-of-stages-01-through-11).
The 12B [software closeout](reports/2026-12-14_lc57bk_12b_software_closeout.md)
(14 December 2026, no hardware) reconciled the ledger with the callable API,
console routes and tests: 39 implemented, 20 partial and 17 not implemented
entries, with no missing code that software alone can add. Exact-revision
resolution, durability after restart and physical qualification remain open.

The [TLO57R / TLC57R set](prompts/lichuan_tl57_rs485/README.md) is a distinct
profile, not a model alias of LC57BK. Stages 01-11 are software complete:
codecs, probe, typed reads, actions, finite signed positioning, finite JOG
and velocity, stored path configuration, homing and soft limits, I/O,
direction and subdivision settings, serial commissioning and save (factory
restore refused) and the bounded scan, with host tests only
([progress](prompts/lichuan_tl57_rs485/progress.md)). The stage 12
[software closeout](reports/2026-12-14_tl57_12_software_closeout.md)
(14 December 2026, no hardware) reconciled the ledger with the callable API,
console routes and tests: 37 implemented, 6 unresolved and 7 unsupported
operations, none unstarted, with no missing code that software alone can add.
Physical qualification needs a TL57 fixture and remains open.

Both sets received the [October source/code audit](reports/2026-10-23_lichuan_promptset_audit.md)
and independent November audits; the
[shared prerequisite review](reports/2026-12-01_lichuan_shared_prerequisite.md)
records the ESS sequence and owner contracts each family uses. Advertised
hardware support requires a qualified fixture.

Other RS485 profiles require a consumer, a concrete target and reviewed sources.
CANopen lives in [MotorControl-CAN](https://github.com/janhavelka/MotorControl-CAN).

## Verification when work resumes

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
