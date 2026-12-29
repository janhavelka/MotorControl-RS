# FieldCore RS485 motor integration status and handoff

**RodTester already integrates MotorControl-RS in software.** Its module
adapts state reads, relative and absolute moves and urgent stops to the
existing RS485 task. A new consumer can follow the same
[adapter pattern](architecture.md#firmware-adapter) with its own bus owner.

On 16 December 2026 the read-only review of FieldCore-node at `6cdcfb66`
(`sleep-promptset`) confirmed these routes, the v1.0.0 pin and the open
Arduino receive timing limit. The earlier review used `origin/rodtester`
at `ada4482e` on 10 December. No FieldCore tests were rerun.

The [19 closeout](reports/2026-12-28_ess_19.md) rechecked the module at
`4745f1a6`. The module and bus task are unchanged since `1e46e253`.
The reference bench harness now checks a pinned position
profile through tuning returns and restoration. The device module and its
bus owner still own product motion and recovery evidence.

The [RodTester index](../../FieldCore-node/docs/prompts/rodtester/README.md)
records 01..17, native applications 18a/19a, software audit 20a and offline
campaign preparation 21a/22a as implemented. Selected-target stages 18b/19b/20b
and physical 21/22 remain its work. See the
[standalone audit](archive/prompts/standalone/audit.md) for this repository's own gaps.

## Implemented consumer surfaces

| Current source | Observed implementation |
| --- | --- |
| [Motor module](../../FieldCore-node/src/devices/rs485_motor/Rs485MotorModule.cpp), [header](../../FieldCore-node/include/TunnelMonitor/device/Rs485MotorModule.h) | Owns installed ESS read/action/move contexts; prepares work, maps owner observations, handles urgent stop and retains distinct outcomes. |
| [Motor contracts](../../FieldCore-node/include/TunnelMonitor/contracts/MotorControl.h) | Typed intent, exact motion/evidence results, admission, wire settlement and execution state; motor writes are not float measurements. |
| [Owner transactions](../../FieldCore-node/include/TunnelMonitor/rs485/Rs485OwnerTransaction.h) | 21 TX bytes, 192 RX bytes, RTU completion, explicit echo policy, microsecond eligibility/deadline and target/operation/step identity. RTU admission excludes legacy StripRequest echo handling. |
| [RS485 owner](../../FieldCore-node/src/rs485/Rs485Task.cpp) | RTU collection, physical settlement, motor control servicing and independent stop/result handling coexist with sensor protocols. |
| [Runtime ingress](../../FieldCore-node/src/rs485/Rs485RuntimeIngress.h) | Motor dispatch and retained delivery use the existing worker boundary. |
| [Owner/runtime tests](../../FieldCore-node/test/native/test_owner_rs485/test_rs485_task_fake.cpp) | Maximum request/DE order, cancellation, interrupted operation/stop, full normal queue, wrong terminals, exact result take and retained uncertainty have actual test cases. Their presence is source evidence; this audit did not rerun them. |
| [Dependency manifest](../../FieldCore-node/config/build_profiles.json), [host pins](../../FieldCore-node/scripts/prepare_rodtester_host_dependencies.py) | Uses MotorControl-RS v1.0.0 at `4125a092d91b4b6423d1664ee51fff209110006f`. Later features such as `SAVE_QUIET_US`, the one-request state read and signed stored PT targets are outside this pin. |

## Remaining consumer work

The selected production/calibration electrical design, board binding, actual
task/resource behavior and product/load/mechanism qualification remain in
FieldCore-node. Its current
[Arduino backend](../../FieldCore-node/src/rs485/ArduinoRs485Backend.cpp)
`readRtu` exposes buffered bytes/error bits but deliberately leaves closure
timing unqualified. A motor module and host tests therefore do not prove that
this backend can supply a qualified physical reply. Do not mark that gate
closed from the 21-byte capacity change or a successful host run.

Keep board/backend work, RodTester load tests and any dependency pin update in
the consumer repository. Standalone bench evidence is useful input, not proof
of the selected RodTester image. RodTester currently requires no homing workflow;
do not make completing all standalone homing families a fabricated prerequisite
for its existing product scope.

The standalone owner/application remains independent. Do not start it on the
same UART beside FieldCore's owner, embed its CLI in the device module, replace
sensor semantics globally or import FieldCore types into the installed core.

### Standalone transport evidence

The [stage 10 review](reports/2026-12-28_ess_10.md) checked current
FieldCore-node `4a27885e` read-only. The owner accepts late delivery only
with a qualified closure inside the deadline. The Arduino backend leaves
closure unqualified. Qualify physical TX completion, DE release and RX
watermarks on the selected backend before granting a reply that timing credit.

The standalone uses full t3.5 for RTU admission and closure. Its ESS
first-reply allowance applies only at 115200 on reviewed formats and at
38400 8N1. Keep that device policy separate from the RTU timers.
A passive copy can lose records while the actual transaction succeeds.
An adapter RX error can lose bytes or timing even with a complete-looking
trace. Check rejected bytes as well as payload length before treating a
timeout as silence. A delayed poll can consume the first late byte before
recovery starts. Preserve checked parser errors, transport loss and possible write
execution separately. An explicit recovery drains the owner and invalidates
the old binding generation. Check the original route with fresh reads
before admitting new work. Maintain the consumer's independently prepared
stop path.

## Library execution rules the adapter must preserve

- Include the actual ESS headers (`Position.h`, `Actions.h`, `Reads.h`, and any
  selected extension); `MotorControlRS.h` does not include the ESS profile.
  `moveBy`/`moveTo` in the standalone example are application conveniences,
  not installed transport-owning functions.
- `prepare*` success means prepared work, and `advance*` success means the event
  was consumed. An accepted event can leave the context FAILED because of CRC,
  exception, timeout or cancellation. Inspect `state`, `outcome`, `status`,
  execution and completion independently; do not publish success from the
  returned `Status` alone. A rejected envelope leaves the context unchanged.
  Resolve the adapter/correlation fault using the retained transaction; do not
  blindly call `next*` and transmit the same step again.
- `next*` inspects context without marking a transaction sent. Track one pending
  transaction per operation/step until its observation is consumed. Publish one
  terminal result and preserve raw evidence before releasing transport storage.
- Use a monotonic 64-bit microsecond clock for core time and evidence. Do not
  widen a wrapping 32-bit `micros()` result or qualify a frame from `nowMs*1000`.
  For a millisecond worker wake, round an eligibility time upward and a deadline
  downward, then recheck actual microsecond deadlines before TX; reject expired
  or unrepresentable conversions. The scheduler may wake late, but retained
  qualified closure bounds can establish that a reply completed on time.
- Keep the operation deadline immutable and apply each yielded `deadlineUs` to
  the complete transaction, including queueing, setup, TX and RX. Readiness expiry
  can make it earlier than the operation deadline. A dispatch cutoff alone does
  not cover time spent inside the backend. The reference owner's sequence token
  now accepts these earlier step deadlines without allowing operation extension.
- `ReadEvent::frame` must address at least `length` accessible bytes. When only a
  prefix was retained, supply its actual stored length in a failure event; retain
  total observed length/truncation separately in the firmware result. Never pass
  a larger wire count as the borrowed buffer length, or parse a truncated prefix
  as a complete FRAME. Qualified bounds describe closure, not the first RX byte
  or the time the worker dequeues it.

For common `prepareMoveRelative/Absolute/Angle`, supply actual subdivision, the
axis/configuration generation and qualified word order, ramps, readiness, inputs,
units and any consumed reference. The default position limits combine 2,000 rpm,
50,000 command increments/s and 100..2,000-ms native ramp words; subdivision
51,200 therefore permits at most 58 rpm. The rate was 200,000 until 4 November
2026; a consumer that sets its own `PositionLimits` keeps its own value and must
qualify the [stop normal defect](reports/2026-11-04_stop_normal_rate_ceiling.md). Do not feed encoder resolution into the
command-subdivision field. Exact endpoint completion is optional and requires the
qualified feedback-to-command relation and reference; otherwise use the documented
activity/arrival evidence. Raw algorithm 3 does not become a known algorithm merely
because the bench reports it.

`ESS_RS::PositionCommand` is a separate native-intent route. It terminates at
ACKNOWLEDGED with completion NOT_OBSERVED and does not establish motion readiness
or arrival. `USE_STORED` starts the drive's existing profile/target; validation of
requested values does not read or verify those stored values. Use common observed
motion with `WRITE_ALL` initially, or its fresh `VERIFY_AND_UPDATE` path when
needed. No API route silently enables the drive or disables assigned inputs.

Give stop an explicit policy and observation budget. `ActionOptions` defaults
to 20 polls at 10,000 us; a three-second outer deadline alone does not lengthen
that poll budget. The ordinary example's configured-deceleration stop uses a
3,000,000-us budget, 50,000-us interval and 64 polls (see
[normal-stop correction](archive/reports/2026-10-06_normal_stop_budget.md)). Port the
policy deliberately, then qualify it with the selected workload/controller.
Direct stop has separate behavior/evidence. Local cancel, runtime disable,
watchdog restart and transport recovery send no implicit stop.

## Pending consumer change: quiet time after a save

Added 5 December 2026; not yet in FieldCore. Checked read-only against
FieldCore-node `rodtester` at `82866a929d7c17b3e9279d7c3beabe5d92122e50`:
RodTester has no save, factory restore or communication-setting write, so
nothing there needs it today. Rechecked on 10 December at `origin/rodtester`
`ada4482e`: the five commits since `82866a9` change no file under `src`,
`include`, `config` or `scripts`. Implement it in RodTester when it adds one of
those routes.

[Stage 09](reports/2026-12-27_ess_09.md) rechecked the local checkout at
`4a27885eed18bc3b25ed947f806608099aa8f0fe`. The RodTester device module
and bus owner still have no motor persistence or commissioning write.
Future integration needs to retain the selected physical drive, active
tuple, checked before and requested routes, write evidence, deadline and
confirmation budget through host reconfiguration or recovery.

| Word | Evidence to keep for each physical drive |
| --- | --- |
| Custom node `0x0013` | Keep the serving address, raw DIP, saved original, requested node and echo address separate. Check the active node after the owner restart with SW2–SW5 OFF. D2 required the original DIP address and a pinned node inverse. Refresh the wiring view after rebinding. |
| Baud `0x0014` | The unsaved 38400 change reverted on restart. The saved rate changed after a shared drive power cycle. Keep one bus speed and verify every responder on return. |
| Format `0x0015` | Saved formats took effect after a drive cycle. Unsaved activation is unknown. Retain the active tuple until a checked response establishes the new one. |

This is drive-specific behavior of the ESS-RS profile (ESS23-RS20, firmware
`0x0029`), not a bus or common-API rule. The save (`FC06 0x002D = 0x0042`)
reply is the echo only, sent before the drive's internal write ends. The
drive then ignores requests for 1.03-1.13 s; requests sent in that time were
dropped or, once, answered 74 ms late
([measurement](reports/2026-12-05_post_save_silence.md)).

What RodTester must do:

- After a save that may have executed (echo confirmed, or a timeout after
  TX), send nothing to that drive for `ESS_RS::SAVE_QUIET_US` (2 s) after the
  write's outcome. `ESS_RS::persistenceQuietUntilUs(context)` returns that
  time when the core persistence sequencer is used. Calculate
  `writeEvidence.deliveredUs + SAVE_QUIET_US` if the consumer manages
  the save directly. Gate every route to that drive, including both
  commissioning parent confirmations. Early refusals preserve the
  confirmation budget. Keep the same hold and UNKNOWN execution when
  the host recovers from a lost reply.
- Do not cover the silence with retries or a longer timeout. FieldCore's
  sensor backoff (75/150/300 ms) ends inside it, and a late reply can match a
  retried request.
- Use the same hold for factory restore (unmeasured). A communication-setting
  write that needs a save also needs it.
- Other devices on the same bus were not tested during the silence. The
  simplest safe rule is to hold the whole RS485 bus for the 2 s; a save is a
  rare commissioning step. Relax this only after a bench test with sensor
  traffic during the silence.
- Require standstill before a SAVE (function manual p. 26). Keep the
  independent stop route available. The drive may drop an in-band stop
  during the silence.

The rule needs MotorControl-RS at or after `ba36fa3` for the constant and
helper. The RodTester pin cited in the December review (`4125a09`) predates it.
The standalone restart witness also needs an independent stored-value
baseline and drive-cycle observation on one continuous controller clock.
The consumer owns those observations, storage and route back. Retain the
lease on unresolved endpoint or write outcomes. A controller reset or
UART repair earns zero field survival credit. Factory restore needs a
complete independent backup and a verified recommissioning path.
Check every expected field on one drive and keep unknowns explicit.
The fifteen-word comparison cannot prove full-image durability.
Even the 191-field S0 table lacks a verified start-record 1 inverse.
Keep factory restore disabled until the endpoint, restricted restoration,
restart and full comparison are proven.

## Verification and continued integration

Use FieldCore's current workflows, motor runtime checks and native owner/product
tests for consumer changes; preserve legacy sensor tests alongside motor tests.
Measure actual stack/memory/service limits and physical timing for the selected
target. Source compatibility, a header compile or standalone CI cannot establish
integrated target or mechanical qualification.

Follow each repository's current AGENTS.md impact-based verification policy.
Major integration changes require exact-final-commit CI; small documentation
updates need appropriate local checks without an extra CI dispatch/wait.
This repository's current work is read-only with respect to FieldCore.

The [11 October audit](archive/reports/2026-10-11_fieldcore_audit.md) and earlier
reference reviews retain their historical sources and findings. Their eight-byte
TX and missing-module observations describe those older commits. Use this page
for current consumer status, and recheck actual sources before future changes.
