# ESS bounded actions and priority stop

After the ACK, stop polls `0x0006/2` for alarm and RUNNING. An observed
stop does not sample speed or position. Before renewing a reference, use
fresh state reads and check for repeated zero speed at the same position.
A later nonzero sample breaks the sequence even if the first speed was zero.
Retain uncertainty about the interrupted move. See the [signed stop
comparisons](reports/2026-12-20_ess_02.md).

The regular API follows a fully transmitted, valid, timely FC06 frame with
read-only observations even when the caller cannot confirm its source. That
case retains UNKNOWN execution. The ordinary board uses its declared combined
DE/~RE wiring and checked post-release receive intervals for acknowledgement;
no analyzer or special firmware mode is required. See [motion checks](functional_bench.md).

The installed `ActionOperation.h` and `profiles/ess_rs/Actions.h` define the
action contract. Applications own `ActionContext`, the
clock, transport, scheduling, reservation and retained results. Core functions
perform no I/O, allocation, retries or clock reads. Include the ESS header to
use the common `MotorControlRS::prepareEnable`, `prepareRelease`,
`prepareClearAlarm`, `prepareSetDevicePosition` and `prepareStop` overloads. They call the same implementation
as the native ESS preparations, including `prepareNormalStop` and
`prepareEmergencyStop`.

| Action | Prepared FC06 | Reported completion after acknowledgement |
| --- | --- | --- |
| Enable | `0x002D = 0x0012` | RELEASED bit clear |
| Release | `0x002D = 0x0011` | RELEASED bit set |
| Clear resettable alarm | `0x002D = 0x0021` | Alarm word zero and ALARM bit clear |
| Clear device position (zero only) | `0x002D = 0x0031` | New checked current-position pair reads zero |
| Normal stop | `0x0027 = 0x0100` | RUNNING bit clear |
| Direct stop (native emergency command) | `0x0027 = 0x0200` | RUNNING bit clear |

These are status reports, not independent measurements of winding current,
shaft standstill or stopping latency. Already-matching flags do not establish
that the action caused a transition. Hardware manual p12 lists a power cycle
for Err5. On the tested ESS23-RS20 revision (`0x4EEA`/`0x0029`), `alarm-clear`
cleared alarm 5 on [drives 2 and 4](reports/2026-11-19_wired_bench_16_alarms_and_failures.md)
and later on [drive 1](reports/2026-12-04_owner_session.md#a2-drive-1).
Check the alarm word and ALARM bit in a fresh `0x0006/2` reply after the ACK.
This result gives no reset guarantee for other faults or firmware.

Enable does not override an assigned external release input. On drive 4
(`0x4EEA`/`0x0029`, wired bench 07
R3) an acknowledged enable left the drive released for as long as X3 = 4 was
active, and the drive re-enabled by itself at the first sample after the input
went inactive. The standalone application therefore refuses `enable` before TX
while a fresh input status shows an assigned release input active
(`release_input_active`, caps `external_enable_precedence` `release_input`);
with no fresh input status it is admitted as before, and stops are never
refused by an input. The implementation changes no input function,
polarity, ramp or persistent setting. Device position clear is an explicit
coordinate change, separate from these other actions and host origin updates.

For Y0 function 5, distinguish the [brake signal](ess_io.md) from RELEASED.
In the [drive 4 comparison](reports/2026-12-21_ess_03.md), Y0 went inactive
within 5 ms of the release reply end. The first matching RELEASED observation
came about 1.28 s after ACK closure. With Y0 restored to 0 it came at the
first poll, about 61 ms. Neither observation establishes brake force.

The original function manual physical pages 25–26 and 70–71 establish these
commands. The stop page has inconsistent copied table descriptions; its prose,
wire examples, graph and register appendix agree on the two stop values.
Normal stop uses deceleration established before motion; fast stop does not
use that deceleration. `StopPolicy` requires an explicit behavior.
Custom deceleration and device queue PRESERVE/DISCARD reject before yielding
traffic. `DeviceQueue::UNSPECIFIED` explicitly requests no device queue guarantee.
Host continuation cancellation is a separate application effect. A serial fast
stop is not a qualified independent emergency-stop mechanism.

Input stops against serial stops, measured on drive 4 (`0x4EEA`/`0x0029`,
wired bench 07, 3000-step moves at 60 rpm): input function 5 behaves like
`stop normal` (configured deceleration: Y0 running-off about 110 ms after the
input at 100 ms deceleration, 935 ms at 1000 ms) and function 6 like `stop
fast` (about 22 ms at either setting). An emergency-stop input during a
1000 ms `stop normal` ramp ended it about 23 ms after the input. In the bench
firmware every stop request turns all bench outputs off first, so a `stop fast`
while `mosfet2` holds X3 also ends that input (`off_reason` `motor_stop`). No
input function latched an alarm, and nothing restarted after an input went
inactive. Input-stopped moves fail `STOP_INPUT` or `STOPPED_SHORT` and keep the
axis reserved until an explicit stop reconciles it, as any failure after an
acknowledged start.

## Standalone enable wait

The standalone application holds each address for 1 s by default. The timer
starts at the first service that sees accepted enable or alarm-clear bytes.
It does not wait for a reply or completion. Possible or incomplete writes also hold
the address. A lost ACK leaves execution UNKNOWN. Cancelling before the first
accepted byte leaves any earlier wait unchanged.

The wait is host policy. Two measurements use different timing points.

- Wired bench 16 A3 on drive 4 (`0x4EEA`/`0x0029`) measured from alarm-clear ACK
  to start ACK. The drive re-enabled itself but ignored three starts at 0.59 s
  (no RUNNING, no position change, motion word 0). Starts at 0.91, 1.15 and
  1.40 s took effect.
- [E1S](reports/2026-12-15_existing_bench_leftovers.md) used the 200 ms
  measurement image and timed from enable ACK to the relative position input
  trigger. After release, drives 2 and 4 ignored starts through 588 and
  581 ms respectively. The earliest observed starts were at 676 and 680 ms.
  When already enabled, both drives started at every tested delay, down to
  368 and 369 ms respectively. These trials did not measure home or velocity.

[Stage 03](reports/2026-12-21_ess_03.md) measured serial starts on drive 4
with the 1000 ms policy. After release and enable, the home 33 and finite
velocity trigger ACKs came 1097 and 1093 ms after the enable ACK. After
clearing alarm 5, they came 2028 and 2066 ms after the clear ACK, including
restoration and fresh checks. All four showed RUNNING and completed.
These are observed successes. No lower bound was established. Check idle
and position again after re-enable. The reported position shifted by nine
increments in one enable trial and one alarm-clear trial.

The App keeps one fixed slot for each unicast address 1..247 on its bus. Each
slot retains the original target/binding, host tuple/generation, operation ID,
time and settled write evidence. There is no active-slot eviction. Only a new
transmitted enable or alarm clear to the same address replaces that slot and
starts a later wait. Other addresses keep their own times. Ordinary action results remain
independent and may be released without erasing the wait.

Selection, group clear/redeclare, failed declarations, cache invalidation,
recovery and host tuple changes never clear these slots. New readiness evidence
is still required after invalidation. Drive-address commissioning is refused
while the source address has an unexpired wait; its identity cannot be moved
to an unproven endpoint. A new binding at the same address inherits the remaining
hold, not the old readiness. At `now >= untilUs` the wait no longer blocks.

Selected moves, selected staging, group moves, home, velocity, the input-start
arm and its trigger, the JOG setter and profile candidates use the same fact
(native tests after an accepted alarm-clear: `move_app_test`,
`velocity_app_test`, `group_app_test`, `input_start_app_test`; armed members
are reserved, so the trigger's own check guards a state the routes cannot
reach). Simple console moves wait; other submissions return BUSY before traffic.
Stops, release and reads remain available. Host reset loses the table, and
external enables or drive power-up are not observed. This correction does not
qualify the duration for every drive/mode or close HW-15. See the
[implementation and verification record](reports/2026-11-15_multi_drive_08_enable_wait_lifetime.md).

The wait is `ApplicationOptions::enableWaitMs`, set once at boot: default 1000,
accepted 100..2000 ms. `beginApplication` refuses a value outside that range
before it allocates or installs anything. The maximum keeps the simple
`moveby`/`moveto` 5 s preparation deadline 3 s beyond the wait. Every route
above reads the one per-address slot, whose length comes from this option
(`App::enableWaitUs()`). `version` reports the running value as `enable_wait_ms`.
A measurement image for wired bench 19 E1 sets it through one build define,
`MOTORCONTROLRS_ENABLE_WAIT_MS`, read by both the Arduino and the ESP-IDF entry;
a value outside the range fails the build:

```powershell
$env:PLATFORMIO_BUILD_FLAGS='-DMOTORCONTROLRS_ENABLE_WAIT_MS=200'
$env:PLATFORMIO_BUILD_DIR="$PWD\build\pio_e1"
.\scripts\pio.cmd run -e bench_s3_load_timer
C:\esp\idf.cmd 5.5.5 -C examples\probe_idf -B C:\esp\build\mcrs_fw_e1 -D MOTORCONTROLRS_ENABLE_WAIT_MS=200 build
```

Use a separate build folder for the measurement image (the IDF value stays in
that folder's CMake cache), clear both variables afterwards and flash the
ordinary image again after the measurement. A shorter
wait admits starts the drive may ignore; it is for measurement, not ordinary
use. Native tests: `probe_app_test` (default, range refusal, `version`, slot
length and boundary), `move_app_test`, `velocity_app_test`, `group_app_test`
and `input_start_app_test` (each route with the default and another value),
and `host_app_enable_wait`/`idf_app_enable_wait` (both entries' fixtures built
with the define at 200).

## Explicit device position clear

`prepareSetDevicePosition(context, target, operationId,
nativePosition, qualified, nowUs, deadlineUs, options)` through common and native
ESS routes. Only zero is supported; any nonzero value rejects without yielding
traffic. The command is auxiliary value `0x0031` at `0x002D`, documented on
physical PDF pages 26 and 71. Register `0x0031` itself is the separate homing
mode; the current-position pair `0x000A/0x000B` is read-only (page69).

The caller must qualify the clear semantics and stopped-state prerequisites;
this is a conservative application policy. The manual's explicit stopped-state
note on pages26/71 applies to factory restore/save, not position clear. The
standalone also requires new, matching, enabled/stopped/alarm-free readiness
and, when age expiry is enabled, caps the request deadline by that retained
readiness age. Its separate `PositionClearQualification` starts absent,
so `position-clear` replies `qualification_required` until it is stated with
`position-clear qualification install clear-semantics` or
`installPositionClearQualification`. Installation binds the exact selected target,
binding and configuration generation. Recovery, rebinding and configuration changes
expire it; later reads cannot restore it. `inspectPositionClearQualification` and
`position-clear qualification` inspect the retained fact without traffic.
`position-clear qualification revoke` clears it and cancels unsent clears.
Transmitted clears settle with their evidence. The fresh state above is still
required for every clear and rechecked before its first byte.

The checked, source-confirmed acknowledgement is followed by bounded new FC03
`0x000A/2` observations. Both words must be zero; old cached zero and the echo
alone do not establish completion. The context retains `rawPosition` as raw
unsigned bits. Zero verification needs no guessed signed decoding or word order
and establishes neither homing, host origin nor feedback-to-command mapping.
No arbitrary counter write or motion is substituted for this command.

Accepted clear TX invalidates origins, reference confidence and dependent host
limits. The application advances the axis generation without wrapping. At
exhaustion the generation becomes invalid. A prior stage cannot authorize
`USE_STORED` until matching current evidence is available. A lost ACK leaves
execution UNKNOWN and a coordinate conflict. Never replay the write
automatically. Result release or host recovery cannot restore the old origin.
Unsent cancellation preserves previous confidence. Use
`invalidateAxisReference` in other consumers to apply the same explicit host
invalidation to caller-owned configuration/reference state.

## Preparation and event lifetime

`prepareAction` validates target/address/generation, nonzero operation ID,
absolute deadline and bounded observation options without changing output on
rejection. `nextAction` yields the same step token until the caller consumes an
event: one eight-byte FC06 write, then WAIT or an eight-byte FC03 `0x0006/2`
read (`0x000A/2` for device position clear). A read returns nine bytes. The default observation policy is 10 ms between
reads, at most 20 polls; configurable limits are positive interval and 1–64 polls.
These are scheduling choices, not vendor latency guarantees. DONE yields no work.

`ActionEvent` contains the existing public `ReadEvent` transport envelope plus
physical `txComplete` and `responseConfirmed` evidence. The latter means the
application has excluded local echo and foreign/late-response ambiguity. An
identical FC06 frame alone is insufficient. The core validates source/address,
function, length, CRC and echoed register/value using the existing codec.

Wrong operation/step/target/generation, duplicate terminal events, backward time
and malformed envelopes reject without changing context. A correlated transport
failure, malformed frame, exception, cancellation or deadline instead consumes
the event into a retained failure. Payload decoding only updates observations
after all frame/source/timing checks succeed. Delayed delivery may use an on-time
qualified closure; no new transaction is yielded beyond the absolute deadline.

Admission belongs to the application. `writeEvidence.txAccepted` and `txComplete`
retain transmission independently of `execution` (NOT_TRANSMITTED,
ACKNOWLEDGED, REJECTED or UNKNOWN). An acknowledged command still has
NOT_OBSERVED completion until a later checked status matches the requested
effect. Partial/full TX without a confirmed reply remains UNKNOWN. Later read
failure preserves write acknowledgement and the last valid raw observation.
Only documented ESS exception codes 01–07 other than 05 establish rejection. Code
05 is a read-range error (function manual p12), so on a write it remains UNKNOWN.
An undocumented exception also retains its raw byte and codec status with UNKNOWN
execution, as does a matching echo with supplied execution uncertainty, keeping
the application's conflict reservation. The bus owner's checked-response evidence
does not itself supply that profile-specific interpretation.
All seven write engines require closure at or before the yielded write deadline
for ACKNOWLEDGED or REJECTED. A later closure remains UNKNOWN, even with valid
bytes. On-time closure delivered late retains its evidence; it cannot renew the
operation budget or permit another step after expiry. Supplied execution
uncertainty also prevents acknowledgement. Raw reply evidence remains copied.

Contexts copy bounded write, last-observation and failure evidence; borrowed
event bytes are not retained. No timeout, cancellation, recovery or poll replays
the write.

## Application reservation and stop admission

The standalone `App` shares one action reservation across common, native and
console routes. Active records retain it through the write, observation waits
and reads. A wait holds no bus transaction. Compatible non-consuming reads and
other addresses can use the same existing `BusOwner`.

A physical-address uncertainty bit survives result release, the console
`reset` and host recovery. A controller reset loses it with the rest of the
application state (enable waits, conflicts and checked targets; only the
runtime witness survives): after a reset readiness refuses motion until fresh
reads, and a move sent before them is refused with no frame (wired bench 18
W3, 20 November 2026). The drive itself keeps executing whatever it was
doing. An uncertain command or acknowledged command without observed effect
blocks another ordinary action on that address. Explicit stop can reconcile the
conflict after a checked stopped-state report, without changing the historical
interrupted outcome. Releasing a failed stop's result frees its dedicated stop
record; it does not clear the uncertainty bit.

The first actual or possible action TX invalidates earlier cached state with an
explicit `invalidated_us` watermark while preserving raw observations. Release
and device position clear also invalidate host origin/reference generation. Rejected admission and
unsent cancellation leave those assumptions intact. Fresh explicit reads can
restore current state; action result observations keep their own provenance.

Stop policy and all capacity checks precede supersession. Two primary stop
records and two fast-escalation reserves have their own console correlations
and owner capacity. Normal stops retained for two addresses cannot block either
address's first fast escalation. Group stops keep their separate member pools.
Rejected/unsupported/full admission leaves active work and its queue intact.
Accepted stop cancels only unsent same-address action work, including an older
stop's unsent write and polls, through `cancelUnsent`; an in-flight transaction
settles and its evidence remains retained. Its unsent continuation is then cancelled.
Stop uses priority admission without a readiness refresh.

Stop storage does not depend on ordinary result capacity. The next stop replaces a
oldest delivered confirmed stop, then uses a free stop record, then overwrites the oldest
delivered failed stop and increments `stop_evidence_overwritten`. A running or
undelivered stop is never replaced. If the primary pool is full, a fast stop may
use an escalation reserve only with a retained normal stop for that address.
Only one active or undelivered escalation per address is allowed. The same
replacement order applies within each pool; exhausted capacity returns
`results_full` without changing earlier work. Ordinary stop admission and result
JSON carry `replaced_operation_id` (zero when none) and `stop_escalation`.

Under [D21](reports/2026-12-14_d21_named_refusals_bench.md), an ordinary stop
can target the selected axis, a declared group member or a listed address
in the applied board table before first contact. The Arduino and ESP-IDF
entries both pass the fixture table to the shared owner. An unconfigured
address still needs checked target evidence. This exception grants no other
action. Require the stop's own checked completion and separate stable
feedback even on the first transaction after restart.

A transport fault can hold an ordinary never-transmitted stop. This covers
a stop submitted while recovery is needed, a stop queued when an in-flight transaction
faults, and a stop submitted during a running recovery. The application runs the
existing recovery path once, with its usual invalidations, then prepares the stop
against the new binding and sends it once after `RECOVERED`. `started_us` reports that
preparation; the deadline stays the one fixed at admission, which includes
`REQUEST_US + 2 s` for recovery. Failed or expired recovery ends the stop with
`execution=not_transmitted` and `outcome=transport_error` or `deadline`, without a
retry. Sending it afterwards is a first transmission, not a replay. A stop whose TX was
accepted is never held or resent: a lost reply stays `execution=unknown` until a new
explicit stop. Nothing else resumes, and an interrupted operation's result, uncertainty
and raw evidence stay independent. The copied zero-byte owner attempt and recovery
result remain attached to the stop. A second recovery cannot replace that attempt.

During discovery, only the known original target can accept a stop. The scan
settles its current query and restores its original tuple before the first stop
byte. A restoration interlock ends an accepted stop as untransmitted transport
failure. A new stop while the scan is faulted returns `recovery_required`;
commissioning ownership returns `busy`. Neither guesses an address or tuple.
Use explicit host recovery, scan restoration and a new stop after those gates.

If the bus faults after the stop ACK, observation ends as transport failure.
The ACK remains retained; stopped completion stays unobserved. Cancelling an
ordinary probe lets its in-flight transaction settle and preserves its result;
it does not fault the bus merely to end a non-changing read.

`interrupted_by_stop` remains explicit even if an already in-flight final
observation establishes completion before settlement; actual completion and the
accepted interruption are both retained.

Stop does not depend on host origin, scales, fresh position, idle state,
alarm-free state or a home switch. Unconnected, disabled and unknown inputs remain
different observations; no input changes occur implicitly. Use the explicit
[I/O settings API](ess_io.md) for input configuration.

## Console and bench restriction

| Console command | Requested action |
| --- | --- |
| `enable [address]` | Enable windings, then observe flags |
| `motor-release [address]` | Release windings, then observe flags |
| `motor-release after-stop ID mechanics-permit-release triggers-inhibited` | Qualified release after an exact retained failed stop |
| `alarm-clear [address]` | Clear resettable alarms |
| `position-clear [address]` | Explicitly zero the device counter, once [qualified](cli_contract.md#qualification-routes) |
| `stop normal [address]` | Stop using configured deceleration |
| `stop fast [address]` | ESS emergency stop without the ramp |

`release operation_id` remains explicit host result release. `cancel` remains
local cancellation, `recover` host transport recovery and `stats reset` local counters.
Admission replies and terminal `action` JSON lines have independent command and
operation IDs. `result` inspects retained evidence without consuming it. The
console retains stop admission replies under output pressure as compact fields,
then emits them after the currently blocked line and before terminal delivery.
Ordinary output/correlation pressure cannot consume their reserved slots or erase
either action outcome. The bounded reply queue covers four ordinary stops, two
group stops and one refusal. Accepted replies are never displaced by refusals;
excess input is counted in `drv.input_dropped`.

## Programmatic stop and explicit release

`ProbeApp.h::submitStop(address, policy, id)` uses the same application path as
the console. `copyActionResult` copies action, recovery and pre-recovery evidence.
A terminal copy acknowledges delivery; it does not erase the result. Call
`releaseOperation` to free it, or let the documented stop replacement policy
reuse a delivered slot. Wrong IDs, wrong kinds and console-owned IDs preserve
the output. Call these functions from the application's service task.

The application result stays pending until its attached recovery finishes,
even if cancellation has already ended the core action. Pending copies do not
acknowledge delivery or permit slot reuse. Console action results and `result ID`
include `stop_recovery` when recovery was used: its operation ID, copied outcome
and any zero-byte attempt before recovery. Later recovery cannot replace these
copies. Group results also wait for their children's recovery evidence.

After a transmitted stop fails with motion unresolved, only a separately
qualified release has an exception to ordinary action admission. Inspect the
exact failed stop with `inspectReleaseAfterStop`, supply actual
`mechanicsPermitRelease` and `externalTriggersInhibited` facts, then call
`submitReleaseAfterStop`. The snapshot binds current target, configuration and
qualification time. Stale facts cancel unsent work; an in-flight frame settles.
With an age limit, facts expire at the limit, including before queued TX.
Active work, commissioning and transport faults still block release.

Only an explicit stop record is eligible: a non-group ACTION stop on the
selected target and tuple, full TX accepted, FAILED with execution UNKNOWN or
ACKNOWLEDGED, completion NOT_OBSERVED, with the address conflict held. A
velocity run's own end stop lives in its VELOCITY record and a held stop whose
recovery failed ends `not_transmitted`; neither is eligible. After a failed
velocity end stop, send one explicit stop first; if that stop fails
transmitted, it is the eligible record. Native tests: `stop_path_app_test`
(`settledZeroTxStopRecoveryFailure`), `velocity_app_test`
(`lostOwnedStopNeverReplays`).

After a failed transmitted stop, decide from a fresh state read (wired bench
16 step 5); the retained stop record is never changed:

- **Moving** (RUNNING with the position changing between two reads): an
  eligible stop runs the release after stop, then `stop fast` and enable once
  the stop reports standstill. An ineligible one gets one new explicit
  `stop fast` at once (a first transmission).
- **Stopped:** no release. Keep the execution uncertainty and reconcile the
  conflict with one new explicit stop whose checked stopped report settles it;
  then enable and a short move.
- **Unavailable** (reads fail): end live work and keep the evidence.

Measured on drive 4 (wired bench 16 F1/F2, subdivision 4000, 2000 rpm): the
HW-14 creep after a late `stop normal` was eligible and moving. The release
was observed (motion word 16: RELEASED, RUNNING cleared) and the position
stopped changing; `enable` and `alarm-clear` were refused `axis_conflict`;
`stop fast` then observed completion, `enable` was admitted and a +200 move
completed with a drive-reported change of 199.

Release removes winding drive. Its RELEASED observation does not prove
standstill, reset the drive or clear the old motion conflict. Enable and alarm
clear remain blocked while motion is unresolved. There is no automatic release,
enable, alarm clear or motion restart. Function-manual physical pages 26 and 71
give these separate commands, not a combined recovery sequence. Loaded mechanics
need their own release qualification; the free-shaft authorization is not general.

## Alarm 5 on firmware `0x0029`

Bench, 16 November 2026, drives 2 and 4 ([report](reports/2026-11-16_unattended_bench_tests.md#latched-alarm-and-alarm-clear-image-b-drives-4-and-2)):

- **Latch.** A lowered position-error threshold latched alarm 5 (position
  tolerance) on the next move.
- **Silence.** While latching it, the drive did not answer Modbus for 1.0 to 1.9 s.
  It did not restart, and other drives answered in that time.
- **How the application ends the move.** The first poll times out, so the move ends
  `transport_error`. The start stays acknowledged and completion unknown, and the
  bus owner needs explicit recovery.
- **What the next read shows:** alarm 5, motion word 24 (alarm and released), and
  the address conflict still held.
- **Clearing.** `stop fast` reconciled the conflict. `alarm-clear` then cleared alarm
  5 and the drive re-enabled, although hardware manual p12 lists alarm 5 as
  "re-power reset".

After no reply right after a start, read state again after at least 2 s before
treating the drive as lost.

**Reporting rule for API callers** (wired bench 16, decided: no new firmware
state). The move or velocity result keeps `transport_error`, execution
ACKNOWLEDGED, completion NOT_OBSERVED. It already identifies the failing poll:
`failure_evidence` names its step with `received_length` 0 and accepted TX,
`trigger_evidence` holds the confirmed start reply, and `polls` counts the
answered polls (0 when the first poll failed). The caller then runs one
explicit `recover`, waits until at least 2.0 s after the last acknowledged
write, and reads state:

| Read at >= 2.0 s | Class |
| --- | --- |
| Reply with alarm nonzero or the alarm flag | `alarm_after_silence` |
| No reply | `drive_silent`: treat the drive as lost |
| Reply without alarm | `no_alarm`: the silence had another cause |

Nothing is resent; the conflict stays until a checked stop. The harness
applies the rule in `bench_alarms.classify_silence` (tests: alarm found, no
reply, reply without alarm, malformed terminal, read too early; each keeps the
original result).

Wired bench 16 measurements (19 November, threshold 1, +2000 at 60 rpm,
[report](reports/2026-11-19_wired_bench_16_alarms_and_failures.md)): drive 4
latched alarm 5 seven times (first poll 0 RX each time) and drive 2 twice
(first poll once, second poll once); every read at >= 2.0 s classified
`alarm_after_silence` with alarm 5, motion word 24. Drive 4's Y0 (function 1,
alarm) switched on 1.108-1.112 s after the start acknowledgement, inside the
no-reply interval; with output polarity 1 the edge inverted. The explicit
recovery took 0.50 s, so the first answered read came 1.93-1.98 s after the
acknowledgement; the end of the silence lies between the failing poll
(+0.23 s) and that answer. Y0 switched off 5-8 ms after the `alarm-clear`
request. A velocity run under alarm 5 (A5, 60 and 120 rpm) ended
`transport_error`; its own end stop was held for one recovery and sent once
(one `stop normal` frame in the raw traffic), ending UNKNOWN; no resend.

Wired bench 15 (19 November, drive 4, [report](reports/2026-11-19_wired_bench_15_control_tuning.md)):
alarm 5 latched **during** a move (threshold 8 at 120 rpm, after 258
increments) left motion word 28: RUNNING, alarm and released, speed 0 and a
constant position. RUNNING stayed set, so no `stop fast` observed completion
(`observation_limit`), the address conflict could not reconcile and the
application refused `alarm-clear` with `axis_conflict` until a controller
restart. Since then `alarm-clear` is admitted against the historical conflict
only in that witnessed state, on the selected axis: a fresh motion read taken
after the conflict began shows alarm 5 and motion word exactly 28, a fresh
feedback read shows speed 0, the feedback read before it (also after the
conflict began) shows the same position, and an uncertain finite move is among
the open conflict's causes. Otherwise, and while work is active on the address,
the conflict refuses it as before; a conflict left only by a failed stop or
another action keeps the old rule (narrowed 14 December 2026, wired bench 20
F1). After it the drive read motion word 0 and alarm 0; the conflict and any
failed-stop result stay until a following `stop fast` observes completion and
reconciles them. Other actions still refuse while the conflict is held.

Application API (standalone 18): `submitAction` covers enable, ordinary
release, alarm clear and position clear with the console's admission;
`submitStop` and `submitReleaseAfterStop` stay as before. `copyActionResult`
copies the result and marks a terminal result delivered; `releaseOperation`
releases it. An API action is never reported on the console, and a console
action is never copied. `submitVelocity`/`copyVelocityResult` start the serial
velocity run under the named limits, and `submitRecovery`/`copyRecoveryResult`
run host recovery, which is never a motor command. The console verbs call these
functions, so frames, refusals and protocol-3 fields are the same.

The Python harness offers explicit one-attempt action commands and strict
terminal validation. It does not add actions to read/load campaigns or retry
writes. `caps` distinguishes implemented write preparations from
the configured response-source contract on the actual application.

There is no analyzer admission gate. Actual framing, configuration, readiness
and operation-specific requirements still apply. The short motion campaign
records enable/release and moving-stop behavior separately from electrical
measurement and independent shaft observation.

Device position clear is an explicit, one-attempt Python `position-clear`
command. Read/load campaigns omit it. The [initial report](archive/reports/ess_release_10_2026-10-04.md)
covers software tests and refusals before TX. Later trials checked the drive counter.

- The [November regression](reports/2026-11-16_hil_regression.md) recorded
  16,903 to 0 on drive 1 (`e56d4c0`) and 34,005 to 0 and 34,309 to 0 on
  drives 2 and 4 respectively (`baa91c9`).
- [Standalone 18 G2](reports/2026-12-09_standalone_18_application_api.md#bench-g2)
  on image U (`3b4fb17`) ran `g2` at zero, so it showed no change. A second
  attempt was refused while drive 1 was selected. With drive 4 selected,
  `g2p_b` recorded 3961 to 0 and qualification revoked.
- [Stage 03](reports/2026-12-21_ess_03.md) on Arduino 1.2.0 (`8320447`)
  recorded drive 4 pair [0,37758] to [0,0]. The installed qualification was
  invalid before explicit revoke. The separate native tests check both
  origins, dependent limits, generation exhaustion and stored-start refusal.

The counter readings establish neither a machine origin nor shaft position.

## Finite-move integration

[Finite relative, absolute and wrapped positioning](ess_position.md) reuse the existing action event,
observation scheduling and application reservation/stop path. An admitted stop
settles the current move frame and invalidates unsent staging/trigger/observation
continuations; retained partial setup/trigger uncertainty stays unchanged.

The `alarm-clear` exception for a historical axis conflict (wired bench 15 F3) is deliberate and tested: it is admitted on the selected axis only with fresh reads, after the conflict began, that show alarm 5, motion word 28, speed 0 and the same position in two consecutive feedback samples, and only when an uncertain finite move is among the conflict's causes. Wired bench 20 review F1 narrowed it to that measured state on 14 December 2026; a conflict left only by a failed stop is refused.
