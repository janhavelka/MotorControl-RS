# Finite ESS positioning

For a user-facing ESP32 function, see [moveBy / moveTo](move_example.md).
It submits the same observed move sequence; no console-string parsing is needed.

The standalone [group route](console.md#different-member-targets) accepts a
copied `GroupMemberMoves` request with one addressed intent per member. It uses
these same relative/absolute preparations and completion rules. Member scales,
origins and references stay separate. Wrapped group requests remain unsupported.
Checked staging and start acknowledgement never prove completion by themselves.
Stop-on-failure admission checks room for each member's stop result and allocates
fallback stop/recovery IDs before writes. It preserves undelivered older results.
An explicit stop takes over that member's stop obligation. The move keeps its
recovery reservation until those stops settle; their results remain separate.

Selected axes and group members share the [input-function policy](ess_io.md).
Inactive release/stop inputs permit finite moves. Position/home/PT triggers
and PIN selectors also require a separately installed source-inhibition policy;
PV and JOG assignments remain excluded. The caller's qualification age and the
live IO sample have independent expiry. `MovePrerequisites::inputEvidenceDeadlineUs`
caps setup and trigger writes without changing MOTION age or the completion
budget. Prepared staging carries that same deadline.

**Known motor limitations:** some high-subdivision speed/ramp combinations leave
firmware `0x0029` reporting RUNNING after expected travel. See the
[measured cases](reports/2026-10-07_position_completion.md) and
[manual, FAQ and forum review](reference/12_ess_rs_motion_web_review.md).
Above about 60,000 command increments/s, a `stop normal` sent late in the
acceleration ramp can leave the same firmware creeping until intervention; the default
ceiling below refuses those rates ([stop normal study](reports/2026-11-04_stop_normal_rate_ceiling.md)).
The exact RS hardware manual lists an unexplained 200 kHz pulse-frequency limit;
its applicability to serial motion remains unresolved. Legal individual fields
do not qualify all combinations. The default policy below is a conservative
operating envelope, not a claimed repair to the drive firmware.

The regular API and firmware implement these operations without a functional
mode. [Short motion checks](functional_bench.md) use the same preparations as
applications. Activity/completion reports remain separate from acknowledgement,
calibrated feedback and independent electrical/shaft measurement.

The installed common intent is in
[MoveOperation.h](../include/MotorControlRS/MoveOperation.h) and the concrete ESS
sequence in [Position.h](../include/MotorControlRS/profiles/ess_rs/Position.h).
It supports `prepareMoveAbsolute`, `prepareMoveAngle` and
`prepareMoveRelative`. Common `MotorControlRS` and native `ESS_RS` routes invoke
the same implementation and reuse `nextMove`/`advanceMove`; there is one staging,
trigger and completion sequence. Construction and advancement perform no I/O, read no
clock and allocate nothing. Short bench tests establish drive-reported activity
and stopping for the recorded subset; independent shaft timing remains unmeasured.

## Default position operating limits

`prepareMoveRelative`, `prepareMoveAbsolute`, `prepareMoveAngle` and
`PositionCommand::prepare*` apply the same `PositionLimits` by default:

- Requested speed <=2,000 rpm **and** subdivision x rpm / 60 <=50,000 command
  increments/s. Maximum integer speed: `min(2000, 3000000 / subdivision)`.
- Each native acceleration/deceleration ramp word: 100..2,000 ms.
- Supply the active drive subdivision in `MovePrerequisites::subdivision` or
  `PositionCommand::subdivision`. Unknown/invalid values reject before work is
  published. Host origin, gear ratio and linear lead are not needed for this check.

| Drive subdivision | Default maximum rpm |
| ---: | ---: |
| 400..1,500 | 2,000 |
| 1,600 | 1,875 |
| 2,000 | 1,500 |
| 3,200 | 937 |
| 4,000 | 750 |
| 5,000 | 600 |
| 6,000 | 500 |
| 6,400 | 468 |
| 10,000 | 300 |
| 12,800 | 234 |
| 25,600 | 117 |
| 51,200 | 58 |

The factory subdivision 1,000 keeps the full 2,000 rpm (33,333 increments/s).

Wired bench 14 (19 November 2026) kept this position ceiling at 50,000
increments/s: the stop-normal report's late-stop position matrix was not
rerun on this firmware, which is the condition for raising it. Its velocity
results (serial velocity up to 3000 rpm at subdivision 1000 and the C3 creep
runs at subdivision 6000) are recorded in the
[velocity guide](ess_velocity.md#velocity-limits-jog-setter-and-input-velocity-wired-bench-14);
they do not qualify position moves above the ceiling.

### Why the rate ceiling is 50,000 increments/s

Until 4 November 2026 the default was 200,000 increments/s. Then the
[stop normal study](reports/2026-11-04_stop_normal_rate_ceiling.md) found a
firmware `0x0029` defect. A `stop normal` sent while a move is still
accelerating, near the moment its braking ramp would end at the target, is
acknowledged. In failing cases the drive reported continued motion,
about 52 to 56 increments/s, for up to 100 s before intervention.
The follow-up `stop fast` ended those cases. A later [camera trial](reports/2026-12-16_camera_campaign_2.md)
confirmed physical overshoot. All tested moves in the study were positive.

- Failures tracked command rate across the tested speeds. They occurred at subdivisions
  2,000 to 51,200, at binary and decimal values alike, and at 51,200 already at
  234 rpm. It also failed with 200 ms ramps.
- No failure occurred at or below 60,000 increments/s, in 400 trials. Failures
  began at 66,667 increments/s. At the new ceiling the same stop geometry gave
  0 failed stops in 190 attempts across six configurations and five subdivisions.
  This count concerns stopping. It does not imply 190 exact displacements.
- Every setting involved was inside its documented range. The function manual
  documents subdivision as a continuous range 400..51,200 and states no rate limit
  for serial positioning. The only rate figure, the hardware manual's 200 kHz pulse
  frequency, does not say that it applies to serial positioning.

50,000 is the selected default. The 53,333 row also had no failures in
30 trials. The default keeps 2,000 rpm up to subdivision 1,500. The ceiling limits the requested peak rate,
which is what admission controls.

What it does not cover:

- An explicit caller `PositionLimits` above 50,000 keeps its value. The caller then
  owns this defect: treat a `stop normal` that ends `observation_limit` with RUNNING
  still set as possible endless motion, and send `stop fast`. Nothing escalates
  automatically.
- Velocity runs and homing speeds gain no physical qualification from these
  position tests. The standalone [home policy](ess_homing.md) separately applies
  the same nominal 50,000 increments/s ceiling to both native rate words.
- Raw codecs, other motors and other firmware.

`positionSpeedLimit` returns the integer ceiling; `checkPositionLimits` is the
shared pure validator. The standalone uses configuration readback and reports
the ceiling through `settings`. Contexts retain the policy/subdivision.
Rejection leaves the output unchanged and does not stage, start or clamp the
request. Correct a rejected simple move's speed/ramp and issue a new move;
no result release or recovery is required for this no-write rejection.

The other defaults follow the [four-hour experiment](reports/2026-10-07_rate_boundary.md)
and [boundary follow-up](reports/2026-10-07_position_limits.md) on the secured,
free-shaft ESS23-RS20, raw firmware `0x0029`. They are not universal motor ratings
or proof of absolute reliability. A 2,700 rpm reset-like failure occurred at only
180,000 increments/s, which is why the rpm cap stays alongside the rate cap. The
boundary follow-up sent its stops about 0.2 s into ten-turn moves, well before
the late-ramp band, so it could not see the `stop normal` defect. Supply transients,
loaded mechanics and the internal failure cause remain unresolved. Very small
moves can still be unobservable at the feedback resolution. Negative motion,
continuous velocity and homing gain no qualification from this position policy.

A caller may explicitly change `limits` under its own qualification; manual
wire ranges still apply. With `USE_STORED`, supplied values must match the active
profile; preparation cannot discover unknown settings. Raw
`buildWritePositionProfile`, `buildStartPosition` and register codecs retain their
wire/field contracts: they are low-level access, not policy-checked movement.
`buildWritePositionProfile` also rejects targets beyond +/-0x0FFFFFFF; see
[Target range](#target-range).
A drive reset can invalidate volatile settings; applications still own
configuration freshness, stop/recovery and no uncertain replay.

### Named position limits in the standalone application (wired bench 16)

The standalone application reaches limits other than the defaults only through
one explicit, named call (decisions D6 and D12): `position limits set RPM RATE
RAMP case NAME` on the console, `installPositionLimits` in the API
(`ProbeApp.h`). Without it every move keeps the defaults above.

- Wire ranges stay enforced: rpm 1..3000, rate 1..2,560,000 increments/s
  (3000 rpm at subdivision 51,200), minimum ramp 0..2000 ms. The case name is
  1..15 characters of `a-z`, `0-9`, `-` and `_`. A refusal sends nothing and
  keeps the previous install.
- The install is RAM only and binds the selected target, its binding
  generation, the configuration generation and the host serial generation.
  `recover`, `useaddr`, a configuration change (a settings write such as
  subdivision, a wiring declaration, a release), a host tuple change,
  `position limits default` (`revokePositionLimits`) and a restart end it.
  Install after the subdivision write it depends on.
- It applies to selected-axis finite moves (`move`, `moveby`, `moveto`, the
  API) and staging. An interrupt keeps the limits of its original move. Group
  moves, input-started moves and homing keep the defaults.
- Each admitted `move` result echoes `position_limits` (`source`, `case`,
  `max_rpm`, `max_rate`, `min_ramp`). `settings` reports the active ceiling at
  the checked subdivision (`maximum_position_rpm`), the default ceiling and the
  source. `position limits` alone shows the active limits and sends nothing.

The install does not repair the firmware defects above the defaults. Wired
bench 16 used it for the reproduction attempts and both reproduced on drive 4
(model `0x4EEA`, firmware `0x0029`, 19 November 2026,
[report](reports/2026-11-19_wired_bench_16_alarms_and_failures.md)):

- Case `hw14` (2000 rpm, 133,334/s, 100): subdivision 4000, ramps 500/500,
  +40,000 at 2000 rpm. The fifth `stop normal`, sent 371.1 ms after the start
  frame, was echoed and then the drive kept RUNNING at speed word 0, creeping
  about 60-80 increments/s, 3,361 increments past the target. The release
  after the failed stop ended the creep.
- Case `q05` (2000 rpm, 1,706,667/s, 100): subdivision 51,200, ramps 100/100,
  +12,800. At 900 rpm RUNNING persisted 6 of 6 times (about 370 increments past
  the target after 3 s, rising about 100 increments/s) until `stop fast`; at
  2000 rpm 3 of 3 completed.

## Native commands and remembered intent

`ESS_RS::PositionCommand` holds caller intent: endpoint/binding, word order,
desired native RPM and raw acceleration/deceleration words. Each preparation
copies those settings and the supplied exact 32-bit target bits into a separate
`MoveContext`. Later edits affect future commands only.

```cpp
#include <MotorControlRS/profiles/ess_rs/Position.h>
namespace ESS = MotorControlRS::ESS_RS;

ESS::PositionCommand motor;
motor.target.id = 1;
motor.target.address = 1;
motor.target.generation = 1; // Application's current endpoint binding.
motor.subdivision = 1000; // Supply the established active drive value.
motor.speedRpm = 60;
motor.accelerationTime = motor.decelerationTime = 100; // Native ramp words.

ESS::MoveContext operation;
const auto status = motor.prepareRelative(operation, 7, 100, 1000, 1001000);
// On success, execute nextMove/advanceMove through the existing owner.
// prepareAbsolute has the same arguments and preserves the supplied target bits.
```

This native route does not require prior state observations, host origin or
engineering-unit conversion. By default it stages `0x0021/5`, then yields the
relative/absolute start only after checked, confirmed staging acknowledgement.
Both native intent and observed moves expose `MoveSetup`: `WRITE_ALL` retains
that default, `VERIFY_AND_UPDATE` compares a new `0x0021/5` read and writes only
a changed scalar (FC06), target pair (`0x0024/2`) or full block for mixed changes;
`USE_STORED` explicitly relies on existing drive settings and sends start only.
No read failure yields a write. No failed write yields start or a retry.
See [repeat usage](move_example.md#repeating-a-move) and the
[measured comparison](archive/reports/2026-10-05_repeat_motion_timing.md).
The application uses its existing owner and holds the same-axis reservation
across verification, setup and start, preserving deadlines, uncertainty and explicit stop handling.
Successful start ends with outcome `ACKNOWLEDGED`
and completion `NOT_OBSERVED`; it does not poll for completion without a prior
stationary baseline. Use separate typed state reads for feedback or the
observation-aware preparations below for correlated completion.

Native target bits do not qualify negative-motion encoding, calibration or
starting-speed compatibility. There is no implicit enable, I/O change, save,
stop or retry. `buildStartPosition(address, relative, buffer, capacity)` builds
only the eight-byte FC06 start for the drive's already stored target/profile;
it does not stage parameters or observe the result. Raw builders remain API-only.
Ordinary CLI moves use `prepareMove*`; the restricted `position interrupt`
route below uses native intent with an independently retained original witness.

For an ordinary `USE_STORED` request, qualify the exact stored values
independently. The interrupt-only binding checks below do not run on an
ordinary start. The [signed endpoint and interruption checks](reports/2026-12-20_ess_02.md)
show why to record observed error separately. A one-count miss remains
a miss even when the drive reports arrival.

## Isolated target pair

For a parameter change with no start, use the [active pair procedure](ess_pair_writes.md#active-target-without-a-start).
The example owner admits signed native pulses only on the identified
order-0 drive. The [November HW-13 evidence](reports/2026-11-02_standalone_promptset_audit.md)
covers two's complement for active targets on firmware `0x0029`.
Both directions use `0x0024/2`. A successful inverse restores the two
parameter words only. Obtain fresh move evidence before another start.
Selective move setup still continues to its trigger after acknowledgement.

## Candidate profile staging

`submitProfileCandidate`, `copyProfileCandidate` and `releaseProfileCandidate`
in `ProbeApp.h` stage untrusted raw values through the same owner as prepared
moves. One dedicated result slot remains occupied until explicit release, even
after failure or UNKNOWN execution. `releaseOperation` also handles this slot.
The console uses the same API path:

```text
motion-profile stage ACC DEC RPM TARGET_W0 TARGET_W1 ORDER ADDRESS [model firmware]
result ID
cancel ID
release ID
```

ORDER is 0 (high word first) or 1 (low word first). Both optional identity words
must be supplied together. The address, known word order and optional raw
model/firmware must match live session evidence before traffic. Imports contain
no generations or readiness. Admission uses the ordinary start-speed input
policy below: fresh configuration, stopped state, zero speed, inactive logical
inputs, passive assignments and declared unconnected nonzero input functions.
A saved, fresh six-word profile read is required too.

Each candidate takes its own fresh `0x0020/6` read within one three-second
deadline. Equal five-word values finish `unchanged`, with that read and no write.
Otherwise the shared staging path writes exactly `0x0021/5` and reads back those
five words. There is no start, EEPROM save or automatic rollback. `0x0020` is
unchanged; the archive's start word is advisory. Ramps 0..2000 and RPM 0..3000
are wire-valid, even when a later move's `PositionLimits` rejects them. The typed
target range remains +/-`0x0FFFFFFF`. Out-of-range readable words stay visible;
candidate or original-snapshot restore returns `target_range` before TX.
Unknown word order cannot authorize a typed write.

A possible write revokes remembered move/interruption words and the start-speed
relation, and invalidates configuration/state/profile readiness. Refresh these
reads and explicitly install the relation before a move that needs it. Candidate
success does not publish a prepared-move witness. The saved drive-read original,
raw read/restore evidence and its wire qualification remain historical evidence.
Relation revocation is retained by address across group clear/redeclaration and
recovery. Install a new relation after fresh reads on the selected axis or
on the [current group declaration](console.md#group-start-speed-evidence).
Each route needs its own evidence. Unrelated members keep their own
readiness. A fresh prior read that contradicts the known start word
also revokes the relation, even when the candidate itself is unchanged.
Imported bytes never set the snapshot's `saved`, `original`, `ok` or
`closureQualified` fields. `motion-profile restore` still uses the original read
from the drive, independently of the candidate.

Stop, cancel, recovery or rebinding ends unsent work. An in-flight frame settles
and its evidence remains copied. Cancellation wins over a matching final
readback. A late queued stage gets no new budget. Ordinary reads and snapshot
replacement are blocked while the candidate owns its session; urgent stop stays
available. Lost or partial writes remain UNKNOWN and are never resent.
Pending `result ID` replies report cancellation immediately while the in-flight
transaction settles, retaining its later write/readback evidence.

The Python host owns files; firmware stores none. See the
[archive commands](../scripts/README.md#position-profile-archives) and
[implementation report](reports/2026-11-15_standalone_02_profile_staging.md).

<a id="planned-start-speed-setting-and-interruption-not-implemented"></a>

## Native position start-speed setting

The start-speed setting is implemented. Physical scaling, activation and
persistence remain unqualified. The restricted interruption route is described below.
The [stage 08 records](reports/2026-12-27_ess_08.md#ordinary-position-start-speed)
show drive 1 stored 40, 31 and 0 in separate trials and read back 30
after each restore. The shared PT/PV words at `0x0130–0x013F` use a
different signed domain. They supply no evidence for this conversion.

For drive 4 word 30 the [bench evidence](bench_scenarios.md#selected-position-evidence)
must identify both the independently measured minimum rpm and when the
setting takes effect. Verify the exact raw configuration, polarity and
input functions again before dispatch. A startup flag, stored readback
or restored profile cannot provide these observations.

The start-speed setter uses `DriverContext`, a one-field
`DriverGroup::POSITION_START_SPEED`, group-local selection bit 0 and a named
`DriverRequest::positionStartSpeed` value. The
`preparePositionStartSpeed(DriverRequest&, uint32_t native)` selector validates
0..3000 before narrowing. This is a native word domain from function p70;
the conflicting default `30 (60 r/min)` does not establish a physical conversion.
Use the existing `prepareDriverRead`/`getDriver` prior observation and
`prepareDriverSettings`/`nextDriver`/`advanceDriver` update engine. The read is
FC03 `0x0020/1`, the write FC06 `0x0020`, then a separate single-word readback.
This does not widen the position-profile write `0x0021/5`.

Require exact target/configuration, prior observation, current stopped/alarm-free
state, and explicitly qualified interfering-input/trigger policy before the
write. Unknown prior raw values stay evidence rather than becoming legal
candidates. The group explicitly validates its own range, selection,
register, input policy and effects, separately from DRIVE and tuning groups. Retain prior value, write transmission/confirmed
echo and readback separately. This group rejects the optional unconfirmed-echo/readback
policy. An uncertain write is never replayed or rolled back.

As soon as the write may have applied, invalidate dependent position readiness,
stored-profile matching and prepared unsent moves, preserving historical results.
Parameter changes do not establish a new coordinate zero: preserve the fixed
host origin where its existing interpretation remains valid, while expiring the
current readiness/reference witness and advancing the applicable generation.
Matching readback establishes stored state only. A later move must re-establish
the start-speed relationship; the setter does not silently lower/raise its speed.
The existing six-word motion-profile snapshot remains historical evidence under
its original binding; a generation change makes its applicability stale. Legacy
`motion-profile restore` still writes only `0x0021/5` and cannot restore `0x0020`.
Restoring start speed requires its explicit setter and renewed prerequisites,
not a hidden combined restore or a widened FC10 window.

The `submitPositionStartSpeed(native, id)` app wrapper and
`motion-profile start-speed <native>` route perform a bounded prior-read then
update session through the same engine, with one frozen candidate, axis
reservation and immutable deadline. The successful update retains its prior in
`DriverPrerequisites`; a failed prior read ends the session without a write and
retains that read context. If the prior read succeeds but changed prerequisites
or an expired budget reject the update, `UPDATE_NOT_ADMITTED` retains its
successful frame and separate admission status without inventing a transport
failure. No write follows it. `copySettingsResult(id, DriverContext&)` exposes the
current/terminal context (`kind` distinguishes prior-read from update), and
`releaseOperation` releases only a terminal result. Caller-owned result storage
must accommodate the full context without a large transient MCU-stack copy.

The ordinary standalone session uses an immutable three-second deadline and
requires checked configuration, stopped state and zero-speed feedback.
The passive route requires inactive inputs and functions 0..3. Nonzero
functions require declared unconnected wiring on that route. Connected
inputs can instead use four current `CONFIGURE` records with no active
limit, stop or control input. The owner checks again after the prior read.
Refresh the records for restoration. Neither route changes polarity or assignment.
Pending profile transfers, motion, unsettled restores and full retained-result
storage reject before traffic. Programmatic results require explicit terminal
`releaseOperation` and are not recycled as human-command successes. A new
configuration/state/I/O/profile transfer must rebuild live evidence after a
possible write. Fresh stored reads alone cannot qualify the changed start-speed
relationship. Firmware must also supply independent qualification through
`installPositionStartSpeedRelation(const PositionStartSpeedRelation&)` or the console's
[start-speed relation command](cli_contract.md#qualification-routes).
The controller retains a revocation bit per address in RAM. Leaving a drive
discards its installed relation. Reselecting a revoked drive requires a new
install. An explicit install on a previously untouched drive sets the
requirement for that selection only. It leaves the revocation bit clear.
[Group members](console.md#group-start-speed-evidence) take separate
evidence for the lifetime of a single declaration. A contradictory checked
word in either view invalidates the other view on that drive. Checked
identity, configuration and state reads can also disprove readiness
across bindings. Reading a different address does not erase the selected
identity comparison. A host serial change discards the install, even
if the original tuple is restored.
Callers requiring independent evidence must fail on a changed binding,
including selection away and back. Never reset to clear a refusal.
No physical RPM conversion is inferred by the library.
The relation retains exact `target`, `configurationGeneration`, `rawStartSpeed`
(0..3000), `minimumPositionSpeedRpm` (1..3000 in the existing move-request units)
and original monotonic `qualifiedUs`. Install it from the service task while
idle, after a checked matching full profile read. Invalid/stale/busy installs
preserve the previous witness and generate no traffic. Its minimum is supplied
by independent evidence, not computed from the raw word. A requested speed below
that minimum rejects; the selected speed is never adjusted. This applies to both
advanced/programmatic and simple console moves, including cached prerequisites.

`ApplicationOptions::observationMaxAgeMs` bounds the original qualification
and the full profile read independently.
Zero disables timed expiry. A future timestamp is invalid. With a nonzero
limit both deadlines must still be ahead at serial dispatch, including
qualified moves with cached prerequisites and selected staging. The
simple scale and origin step can carry a valid
relation across its own generation change without retiming it. The same
check applies at position input arm and again before ON.

Possible writes through the start-speed setter or five-word profile
candidate revoke the relation, even if the candidate leaves `0x0020`
unchanged. A conflicting checked prior has the same effect even after
cancellation during FC03 and before any FC10. Simple `settings` and
[function 7](ess_input_start.md) also invalidate a contradicted witness.
For `USE_STORED`, compare later reads with the latest verified stage.
The original restore words can differ from that stage. A conflicting
read ends permission to use the staged words. Retain the original
restore words and checked results. A matching read,
recovery, rebinding or five-word restoration cannot renew or recreate
evidence. The [bench procedure](bench_scenarios.md#selected-position-evidence)
keeps the original and the current profile separate. PT/PV settings at
`0x0130–0x013F` do not establish this relation.

The standalone's existing startup native-word policy is retained before a start
word has been changed or contradicted in that application session. That policy
is an existing assumption, not universal physical qualification or persistent
proof across host restarts. Firmware may install an explicit relation from the
start; this setter adds no conversion formula, physical calibration or automatic
qualification command.

A newer checked state/I/O/feedback observation can also invalidate the setting's
live stopped/input policy while FC06 waits in the owner queue. The app cancels
an unsent write before dispatch; after any accepted write bytes it retains the
original execution/effects and separate readback without replay or rollback.

Restore compares exactly the five words it writes. The observed current and
original start-speed words remain visible separately; a deliberately changed
start word does not prevent settlement of the five-word restoration.

## Native stored-profile interruption

For interruption, function p16 defines serial `0x0027` bit 3 as 0 = ignore a new
position command while moving, 1 = interrupt and execute it immediately. This
is independent of external PV trigger mode. Bit 0 starts positioning and bit 2
selects absolute mode. Preserve legacy values `0x0001`/`0x0005`; the derived
explicit interrupt values are `0x0009`/`0x000D`. No wire queue is documented.

`PositionCommand::interruption` is a profile-specific `PositionInterruption`
choice: `IGNORE` (default) or `INTERRUPT_CURRENT`. The checked `buildStartPosition(address, relative,
interruption, out, capacity)` overload also exposes that wire choice. The core
copies it into `MoveContext`; the old builder and ordinary observed preparations
retain their current behavior. The implemented core subset is limited:

| Request while an owned position operation may be moving | Core disposition |
| --- | --- |
| `WRITE_ALL` or `VERIFY_AND_UPDATE` | Reject before any profile/target write: active staging effects are unresolved |
| Native `USE_STORED`, exact qualified stored-profile match | One explicit interrupt trigger; terminal ACKNOWLEDGED, completion NOT_OBSERVED |
| Changed target/profile supplied with `USE_STORED` | Reject; start-only does not stage the supplied values |
| Observed/generic replacement, wrapped angle or moving reference-dependent endpoint | Reject before TX; no attributable replacement-completion contract is established |

`PositionCommand::stored` is a `StoredPositionQualification`: exact `ReadTarget`
(ID/address/binding generation), nonzero `configurationGeneration`, nonzero
`originalOperationId` distinct from the new ID, active subdivision, word order,
relative/absolute mode, all six `PositionProfile` words, and independent
`qualified`/`qualifiedUs`/`maximumAgeUs` evidence. Preparation matches the command's
nonzero configuration generation, subdivision, order, coordinate mode and all
five requested profile/target words. The retained start word must be in raw
0..3000; qualification owns its compatible interpretation, not an inferred
raw-to-RPM conversion. Normal speed/ramp/subdivision limits still apply.

The application retains provenance independently of incoming intent. Readback
alone does not prove activation or absence of an unseen reset. Qualification
includes native coordinates/sign/bounds, applicable input/limit policy and
start-speed compatibility. Changed settings/target, reset or contradicted facts
invalidate the witness before dispatch. Relative retriggering retains native
displacement intent but no known absolute endpoint; an old endpoint or moving
sample cannot supply a stationary baseline. Absolute retriggering retains native
target intent but still cannot claim a newly observed arrival.

The immutable copied witness is separate from `MovePrerequisites` stationary
readiness. Future qualification timestamps reject even when age expiry is off.
Nonzero maximum age caps the trigger deadline at the saturating sum of
`qualifiedUs + maximumAgeUs`; zero disables age expiry. Preparation and new work
reject at expiry. Qualified response closure at the deadline is accepted, even
if delivered later; late closure fails with possible execution retained. The
overall operation deadline never moves. No observation request follows the
trigger: a confirmed checked echo ends `ACKNOWLEDGED`/`NOT_OBSERVED`, a lost or
unconfirmed reply after TX retains `UNKNOWN`, and local cancellation sends no
stop. Old RUNNING/HOMED/ARRIVED cannot certify replacement execution or completion.
Wrong host target/ID/step envelopes reject unchanged. Those tokens are not on
the wire: a bit-identical late FC06 echo still needs the owner's timing/source
qualification and cannot be identified by core IDs alone.

See the [core evidence](reports/2026-10-29_ess_position_interrupt_core.md) and
[application evidence](reports/2026-10-29_ess_position_interrupt_owner.md).
The raw `buildStartPosition` builder validates wire shape/intent only; it does not perform application admission.

### Measured retrigger meaning (wired bench 09)

Drive 4, model `0x4EEA`, firmware `0x0029`, 60 rpm, 100 ms ramps, 19 November
2026 ([report](reports/2026-11-19_wired_bench_09_input_and_serial_starts.md)):

| Case | Result |
| --- | --- |
| Relative ±3000, `position interrupt` about 1 s in (I1, 10 runs; I4, 5) | Every run ended 3102-3110 increments past the last sample before the interrupt (4048-4133 from the start): the stored displacement restarts from the position at the retrigger. The about 100 extra increments are the travel between that sample and the write |
| Absolute T = P0 ± 3000, interrupt about 1 s in (I2, 5; I4, 5) | Ended at T in 4 of 10 and at T - 1 in 6 (the forward runs); plain serial absolute moves on drive 4 end at T - 1 too (E1, 6/6) |
| Relative ±1000, interrupt at 0.85, 0.95, 1.05 s (I3) | 0.85 and 0.95 s: restart from the current position (+1101, -1076 from the interrupt sample). 1.05 s: the original had already arrived (ARRIVED set 72-157 ms before the interrupt TX) but its observer had not concluded, so the route admitted the write and it ran as an ordinary new start (+1000 more, 2000 in total) |
| Completion witness (I1, I2, I4 with Y0 = 4) | ARRIVED (`0x0007` bit 0) and Y0 arrival are set once, at the final endpoint; nothing changes at the retrigger while the original is moving |

The original ended `cancelled` and the replacement `acknowledged` /
`not_observed` in every run; no write was resent. ARRIVED therefore does not
separate the replacement from the original: the original never arrives, and an
absolute replacement has the original's endpoint. The route stays ACK-only.

### Remaining replacement work

N05 remains PARTIAL. The implemented route retriggers the exact qualified stored
profile and reports ACK, not arrival. Wired bench 09 measured the retrigger
meaning above. At I3's 1.05 s point the original had physically arrived before
its own observer polled again, and the admitted write ran as an ordinary new
start. The route now refuses that case before TX as `original_stopped`. Only
the application's state cache decides, which only an explicit `read state`
(console, harness or application) fills. The rule is RUNNING clear in a
checked motion sample (0x0006/7) for the original's target, current and newer
than the start ACK (its read began after the ACK). No speed word and no ARRIVED
flag is required. `original_stopped` does not prove arrival: a sample taken
between the ACK and the drive starting also refuses, and nothing is sent. The
same sample cancels a replacement that has not reached the wire yet. Motion
samples that are older than the ACK, invalidated by a later action TX, beyond
the observation age, or never checked do not decide.

Image K first required speed word 0 as well. The drive (0x0029, closed loop)
reports a residual speed word for about 100 ms after ARRIVED with RUNNING
clear. The speed-0 condition was therefore too narrow: three of four late I3K
interrupts became new starts. It was fixed by refusing on RUNNING clear alone. On
image L both late I3K points that had a RUNNING-clear sample were refused with no
motion ([queue prompt 4](reports/2026-11-29_standalone_03_n05_evidence.md)).

The original observer's own polls do not decide. As soon as a poll shows the
end, the observer concludes and the route returns `already_terminal`. Without
explicit reads, the race therefore stays open for the time since the
observer's last RUNNING poll, which no held sample covers.

A checked state read immediately before the trigger narrows this window but
cannot close it. The route already decides on any newer checked sample, so an
application that issues `read state` right before `position interrupt` gets the
narrower window without new sequencing. The remaining race is then the time
from the drive capturing that sample to the trigger frame reaching it. Since
7 December 2026 `read state` is one FC03 `0x0006/7` request, so the window
holds the rest of that one transaction (the 19-byte reply and its closure),
the owner turnaround, the 8-byte trigger frame (about 0.7 ms at 115200 baud)
and the queue wait. On image S a whole `read state` took 9.75-9.96 ms (18
reads without raw debug), which bounds the part before the trigger
([report](reports/2026-12-07_state_one_read.md)). Image N (`9147703`,
4 December), with three requests per read, took 26.6-34.7 ms per read and
gave a window of roughly 20-30 ms ([report](reports/2026-12-04_ess_core_gaps.md)).
The 19-byte reply alone is about 1.7 ms at 115200; the rest of a read is
owner and application time. This is still far inside the 500 ms
replacement budget, against 83-184 ms since the last observer poll in the
[standalone 03 runs](reports/2026-11-29_standalone_03_n05_evidence.md). The
drive can still arrive inside it, and no sample can be newer than the last one
read before the trigger, so the race remains open after the last sample. The
production route does not add an automatic pre-trigger read: it would not
attribute completion, and the owner already accepts an explicit one.

Native owner tests cover the `original_stopped` refusal and cancel paths: a
stopped sample before owner admission and while queued (both cancel with
nothing sent), a sample for another target id or address (does not decide),
the original's trigger evidence, relation and `axisReserved` interlock kept
after the cancel, and the freshness boundary. A motion sample begins after the
start ACK, so it is always younger than the stored-position witness qualified
before the trigger. With the same age policy the witness expires first
(`unavailable`), so the sample's own age limit never decides admission.

New targets or profiles during motion
still need two kinds of evidence:

- When each profile/target write takes effect, and whether the drive can hold
  those values until the new trigger. Bit 3 does not prove staging isolation.
- A completion witness that distinguishes the replacement from old RUNNING,
  ARRIVED and late replies, with a defined coordinate basis while moving.

Function p16's staging example and p25's pre-motion stop-ramp rule do not settle
either point. Keep active setup
writes, changed stored candidates and reference-dependent replacement rejected
until exact source or firmware evidence supports them. Then extend the existing
core/owner path and its transport tests. Do not add a second scheduler or infer
completion from ACK. The [backlog N05 item](backlog.md#replacing-a-move-already-in-progress-n05)
owns this evidence work; [standalone 03](archive/prompts/standalone/03_position_interrupt.md)
records the finished evidence stage.

### Application admission and retained results

`submitPositionInterrupt(originalId, command, targetBits, relative, replacementId)`
and `position interrupt <original-id>` use the same application admission and owner.
The console constructs only the exact retained stored candidate; it accepts no
new target or setup policy. The public API checks the supplied target, binding,
configuration, subdivision, word order, mode, limits and five candidate words.
It replaces the supplied `command.stored` with independently retained evidence.
Rejection preserves the original and output ID and sends no traffic.

The original must be an active ordinary observed move with a confirmed trigger,
native unwrapped steps, actual-relative basis, no consumed coordinate reference
and no host or drive soft limits. Programmatic `moveBy`/`moveTo`/`submitMove`
and advanced `move relative|absolute` commands can supply this original.
Simple `moveby`/`moveto` parent/child sessions are outside this initial subset.
Pre-trigger or uncertain originals, other motion kinds, duplicate replacement,
stale generations and pending stops reject. At most one replacement is admitted
per original. Its separate ordinary result slot is reserved before cancelling
the old continuation; the original and urgent-stop slots remain reserved.

Qualification combines checked configuration, logical I/O, original readiness,
the full six-word profile snapshot and confirmed original setup/trigger evidence.
It preserves the existing native-unit/input/start-speed qualification policy.
Its timestamp is the earliest of original readiness, I/O and profile evidence;
its age bound is the tighter enabled original/application limit. Configuration
uses generation and invalidation, without claiming a new device observation.
No new read renews this witness. Contradictory checked state/profile/I/O,
generation changes and expiry revoke unsent work. The replacement has one
immutable 500 ms application budget; its core trigger budget also respects
witness expiry. It waits in its reserved frontend record until the existing
owner is settled, and retains all admission checks under owner-result pressure.

Settle an in-flight frame before replacing its continuation. If the original
completes during that settlement, retain a cancelled/no-TX replacement and require
a deliberate new submission; do not turn it into an idle start. An admitted
urgent stop cancels an unsent replacement, or settles its transmitted uncertainty
before stopping. Retain original, replacement and stop results independently.
ACK-only terminal publication and result release do not clear the possible-motion
interlock. A checked observed stop settles it before conflicting ordinary work;
local cancellation/recovery is not that stop.

`copyMoveResult(id, context, relation)` copies a programmatic move's current or
terminal context and `MoveRelation`; missing, released or wrong-kind IDs leave
both outputs unchanged. Related original/replacement records are never recycled
automatically. Explicit terminal release refuses while the peer remains active.
`relation` retains both operation IDs; `observationSuperseded` means the old
observer was locally cancelled, not that the drive physically interrupted.
Cancelling an active original also cancels its pending replacement. Once the
original is terminal, cancel the replacement by its own ID. Cancelling the
replacement never resumes the original observer and never sends a motor stop.

This rejects a completion race known to the host, not every physical race: a
known completed original, or a newer checked stopped state sample
(`original_stopped`, see Remaining replacement work). Bit 3
is not an atomic only-if-busy command. The original motion can finish between
the last sample and the trigger, making the same write an ordinary new start.
The native caller must explicitly accept that start-or-interrupt meaning; the
ACK proves neither that interruption occurred nor that the old move was running.

`moveProgress` remains a compact projection and never reports an ACK-only
replacement as observed success. Urgent stop keeps its independent result;
no later result overwrites the old one.

## Observation-aware preparation

Here “fresh” means correctly bound, checked and not invalidated; age is checked
only when explicitly enabled. `maximumAgeUs=0` disables age expiry by default.
The standalone application's matching option is `observationMaxAgeMs=0`;
set it to `5000` to opt into a five-second policy. Missing/contradicted evidence,
future timestamps and generation mismatches still reject. Retained evidence
does not establish uninterrupted motor power or unchanged physical state.

`MoveRequest` contains the existing exact `PositionRequest`, positive native
motor `speedRpm`, and explicit `VERIFIED_CONFIGURED` ramp policy. Preparation
calls `preparePosition`; there is no CLI conversion path. Native relative
requests without endpoint limits need no unrelated origin, gearing or lead.
EXACT is the default; public requests retain the existing explicit rounding and
radian error policies. Zero effective displacement rejects without traffic.
When endpoint preparation consumes an established native reference, an enabled
age policy is checked at the operation's supplied admission time and must cover
the earlier readiness/operation write deadline. A caller can refresh the
reference or choose a smaller readiness/deadline budget; an old cached `nowUs`
cannot authorize a stale endpoint. Unestablished optional feedback remains
irrelevant to native displacement preparation without endpoint limits.

Finite absolute-move preparation preserves the complete target: `720 deg` and `2 turn`
mean two turns from the selected host origin. Native absolute steps need no host
origin or current-position reference when conversion and applicable limits need
neither. The endpoint is known while displacement remains unknown in that case.
A supplied established reference must be fresh and stationary; the admitted
context retains it. Engineering coordinates still require their applicable
origin/scales, and wrapped paths require a fresh native reference. Commanded and
queued relative bases remain unsupported by this ESS operation.

Wrapped preparation sets `PositionRequest::wrapped` and uses the same public
`preparePosition` arithmetic. It accepts motor/load turns, degrees or radians,
a known host origin and fresh multi-turn native reference. `AnglePath` selects
POSITIVE, NEGATIVE or SHORTEST; the exact half-turn tie defaults to REJECT, with
explicit POSITIVE/NEGATIVE alternatives. Matching orientation produces zero for
every path, and the mover rejects that zero without traffic. Limits are checked
on the chosen requested/effective target; failure never chooses another turn.
Radians retain explicit approximation/error bounds and reject unresolved path
or quantization intervals. Ordinary absolute and relative inputs are never
normalized as orientations.

`MovePrerequisites` binds the exact target and host configuration generation.
The caller must supply qualified command-unit semantics (and actual-relative-
basis semantics for relative moves),
word order, native starting-speed relationship, configured ramp words, fresh
enabled/stationary/alarm-free readiness and permission from the actual input
and drive-limit configuration. Plain raw readback is insufficient for unresolved
firmware semantics. Starting speed must be known in compatible native RPM units
and no greater than selected speed; ambiguous raw `0x0020` is not promoted.
The manual wire ranges are 1..3000 RPM and 0..2000 raw ramp values;
the default preparation policy above deliberately admits a narrower envelope.
These ramp words are reused verbatim, never labelled physical acceleration.
The implemented mathematical target subset is signed32; negative targets also
require explicit qualified two's-complement encoding. A caller must establish
applicable device bounds; the malformed manual range is not qualification. The
standalone states it for firmware `0x0029`: on 3 November 2026, targets of -100
to -100,000 moved backwards by the commanded amount and feedback read back in
the same encoding below zero.

Serial positioning needs no home switch or output load. Unconnected inputs
remain assigned inputs. An affected limit, stop, release or external trigger
must be accounted for by qualification; this operation changes no assignments,
polarity, soft limits or saved settings. Required I/O changes use the separate
[typed I/O API](ess_io.md).

The caller owns `MoveContext`, retains it read-only between API calls, and feeds
copied transaction evidence through `ActionEvent`. Preparation snapshots the
request, effective target and prerequisites. Borrowed frame memory is consumed
only during `advanceMove`, with bounded 19-byte reply copies and a
separate full fifteen-byte verification-read frame. The
application must correlate its retained owner transaction before supplying an
event and must independently qualify FC06 response source against local echo.

Default `WRITE_ALL` tokens:

| Step | Yielded work and requirement |
| --- | --- |
| 0 | FC10 `0x0021/5`: acceleration, deceleration, RPM, target pair in retained word order |
| 1 | Only after checked, qualified, confirmed staging acknowledgement: FC06 `0x0027=0x0001` relative or `0x0005` absolute/wrapped, both finite and noninterrupting |
| 2 onward | Bounded FC03 `0x0006/2` observations (`0x0006/7` with qualified feedback), separated by waits which hold no bus transaction |
| Completion | Fresh RUNNING then stopped/ARRIVED without faults, or two exact stopped endpoint reports under the qualified feedback policy below |

`VERIFY_AND_UPDATE` uses token 0 for the read, optional token 1 for its selected
write, token 2 for start and token 3 onward for observations. `USE_STORED` begins
at token 1, with no setup evidence. `triggerStep` records the selected boundary;
`setupOffset`/`setupCount` describe the actual write (zero count means skipped).
`verificationKnown`/words describe checked readback, separately from desired
words and any acknowledged write. Failed verification publishes no decoded words.

The operation retains one immutable absolute deadline. With age expiry enabled,
staging and trigger transactions also retain the earlier readiness cutoff
(saturating observation time plus maximum age); queueing, UART setup and TX
cannot renew it. With age expiry disabled, writes use the operation deadline. New writes
require time strictly before that cutoff. Qualified physical closure at the
cutoff can be accepted when delivered later, but delayed staging delivery at or
after it cannot authorize a trigger. An expired deferred write settles locally;
accepted setup bytes retain uncertainty. Observation reads use the original
operation deadline. On-time final closure may be delivered later; a late
framing gap cannot become success.
Repeated `nextMove` returns the same token; the application admits it once.
Wrong target/generation/operation/step or malformed event envelopes preserve the
context. Correlated bad frames, cancellation and transport/deadline failures
consume a terminal event and retain original diagnostics. No phase retries.

`setupExecution`, `stagingApplied`, trigger `execution`, `completion` and
`uncertain` have separate meanings. FC10 atomic application is undocumented:
any accepted setup bytes on terminal failure conservatively retain possibly
changed parameters, even when the trigger was not sent. A checked rejected FC06
trigger with no setup TX keeps `execution=REJECTED` and `uncertain=false`.
Its reply remains retained. This cannot clear an interrupted original move's
possible motion. Lost ACKs, late replies and partial staging retain uncertainty.
A trigger echo is only
acknowledgement. Old arrival or unqualified target equality alone does not
establish completion. The default policy requires the RUNNING transition; the
qualified feedback alternative below can confirm a move missed between polls. The retained activity and final
evidence prove checked drive reports, not exact internal sample times or
independently measured shaft motion.

The standalone application extends the existing action service loop and axis
reservation; it adds no scheduler or second queue. Admission starts on a
quiescent bus so an earlier producer's queued write cannot cross staging.
An active origin/function-1 level alone does not block an ordinary move; shared
group-member readiness follows the same rule. Active limits and unsupported
external trigger/velocity assignments still reject. A known reference held
non-idle by monitoring returns `reference_not_ready`; settle monitoring and
refresh the reference before retrying. Earlier admission guards keep precedence.
Unrelated reads/other-target work may join afterward. Other cooperative ordinary
writers use `checkAxisWrite`; stale target bindings reject before admission.
Each producer invalidates affected observations and configuration/qualification
when its first write byte is accepted. Reservation rejects same-axis target, speed
and configuration writes between staging and trigger. Host configuration rejects
while reserved. Changed configuration readback invalidates move continuations,
including input assignments/polarity and soft/over-limit settings. An admitted
priority stop cancels only unsent continuation work and settles in-flight TX.
Interrupted and stop results remain separate under output/result pressure.
Uncertainty survives result release and host recovery; no queued trigger resumes.

Motion invalidates the current position sample, while preserving the fixed
counter-to-host origin. A later move needs a new stationary observation; arrival
flags alone cannot establish an exact endpoint. Enabled age expiry also expires
the sample, not the origin. Release, device-position clear, unexplained external
movement and relevant scale/decoding changes can invalidate coordinate knowledge.
Historical raw evidence keeps its original context.

Host `axis origin` changes no motor counter and requires idle stationary
reference evidence. The simple console establishes a RAM-only boot/session zero
from checked stationary feedback under its explicit coordinate convention.
That convention is not a physical calibration or persistent home reference.

Host preference and limit edits preserve unchanged coordinate interpretation
through `configureAxis`'s optional retained-reference output, including its
original observation time and age limit. Actual interpretation changes clear
that reference. A same-axis reservation does not hide observed external motion:
only an active move with accepted trigger bytes suppresses its own movement
invalidation until terminal settlement.

CLI grammar is:

```text
move relative <value> <unit> <native|motor|load> <native_rpm> configured [address]
move absolute <value> <unit> <native|motor|load> <native_rpm> configured [address]
move angle <value> <turn|deg|rad> <motor|load> <positive|negative|shortest> <reject|positive|negative> <native_rpm> configured [address]
```

All units (`steps`, `fullsteps`, `counts`, `turn`, `deg`, `rad`, `mm`) share public
preparation for relative/absolute requests, rejecting missing scales only when
needed. Relative commands may add `basis actual|commanded|queued`; unsupported
bases fail before work. Every move may add `round exact|nearest|zero|floor|ceil
<maximum_native_error>` and radians additionally `approx <maximum_native_error>`
before the optional address. Numbers use `parseExactNumber`, explicit frames
and EXACT quantization by default.
These routes use the same common/native API and active host generation. Nine
ordinary correlations plus one stop correlation remain bounded; moves use the
eight ordinary application result slots, with explicit `result`/`release`.
Accepted records use `move-relative`, `move-absolute` or `move-angle`, followed
by one `type=move` terminal. Requested path/tie, resolved target/displacement,
quantization and copied reference provenance are retained. Context lookup is
non-consuming. Maximum output is 8192 bytes, including bounded reference and
numerical provenance.

The application uses the shared position operating policy above; the earlier
250-increment/60-rpm experiment was a historical test envelope, not a current
console cap. `ApplicationOptions::moveTimeoutMs` defaults to 30,000 ms and accepts
1..30,000 ms. Each move also has at most 64 observations, requested 20 ms apart;
either the observation limit or the deadline can end an unconfirmed move.
These bounds do not promise every legal target completes within that budget.
Direct submissions need checked configuration/state/profile caches. Simple
console commands perform missing preparatory reads. Neither path adds implicit
enable, motor commissioning or an analyzer admission flag.

Python `move-relative`, `move-absolute` and `move-angle` with explicit
`--cleanup-stop normal|fast` perform one attempt,
retained inspection, explicit cleanup stop, checked final state/health, and
local result releases. A malformed session becomes unusable and cannot replay
the move. An interrupted acceptance/result wait also makes the session unusable,
including interruption before the move's accepted record arrives. Cleanup
evidence remains unknown when commands cannot be delivered;
reported non-running does not supply missing independent shaft observation.
See [the relative-motion audit](archive/reports/ess_release_09_audit_2026-10-04.md) and
[implementation report](archive/reports/ess_release_09_2026-10-04.md) for tests,
actual image/bench evidence and outstanding physical gates.
The [absolute/wrapped-motion implementation report](archive/reports/ess_release_10_2026-10-04.md)
records the initial software and read-only/gate evidence. Physical absolute/wrapped
motion had not run in that historical image; the later short campaign records
native absolute returns. Equivalent-unit shaft comparisons and linear travel
remain NOT RUN;
free-shaft arithmetic is not machine-travel qualification.

## Exact final-position completion

A caller may set `MovePrerequisites::positionFeedbackMatchesCommand` only when
feedback scale, sign and coordinate relation are established for the selected
configuration. Supply a stationary actual-position `AxisReference`; admission
checks its binding, freshness and changed signed-32-bit endpoint. Ordinary native
relative requests still need no unrelated origin/reference.

The same sequencer reads the reviewed seven-word alarm/motion/I/O/position/speed
window. If RUNNING was missed, an acknowledged trigger followed by two consecutive
checked reports of the exact prepared endpoint, ARRIVED, not-RUNNING, zero speed
and no fault establishes completion. A mismatch resets the first witness. No
arbitrary displacement, tolerance, lost trigger acknowledgement or persistent
RUNNING is accepted. A missed-RUNNING move that stops one increment short (as
plain serial moves on drive 4 sometimes do) therefore ends `OBSERVATION_LIMIT`
with completion `NOT_OBSERVED`; its last checked report stays in
`observedPosition`/`lastObservation` (native test). The [camera results](reports/2026-12-15_camera_campaign.md#endpoint-offset-e1)
do not establish an acceptable tolerance. Exact matching stays in effect. The usual RUNNING path also requires zero reported speed
when feedback is available. The window is not documented as an atomic internal
snapshot; the two reports do not claim exact drive sample timing.

The RUNNING path has no such exact requirement, because physically tested moves
report raw delta 99 for 100 commands. When it completes with a final report that
differs from the known endpoint, `MoveContext::positionMismatch` is set, JSON
`position_mismatch` is `true` and the human report says so. Completion stays
`OBSERVED` and `positionConfirmed` keeps its meaning: this exposes the difference
without judging it. No tolerance is applied, since the `0x010B` window (function
manual p78, default 5) has no documented unit. Python accepts and retains the field,
checking only that it agrees with the checked feedback.

`positionConfirmed`, `positionMismatch`, `observedPosition`, `observedSpeed` and
`positionMatchEvidence` preserve this proof. `ActionEvidence` retains up to 19
bytes, covering the full reply. JSON exposes the policy, confirmation and both
reports; Python checks CRC, correlation, ordering and endpoint agreement.
Historical nine-byte evidence remains readable. The public default stays off.
The simple CLI `moveby`/`moveto` preparation session enables it only with the
standalone's boot-coordinate convention and a known stationary reference.
Direct C++ `moveBy`/`moveTo`/`submitMove` and advanced CLI moves leave this
fallback disabled; they require the observed RUNNING transition. Direct users
of the core may explicitly supply the qualified prerequisites described above.

## Post-stop settling

Bench, 12 November 2026, firmware `0x0029`: after a stop, mainly `stop fast`, the
reported position can still change by one increment (four encoder counts, about
0.36 degrees) for up to about 1.5 s, without RUNNING, speed or alarm. Another
drive's motion does not cause it. A comparison that reads a position right after
a stop must wait for an unchanged position (the stress tool waits 2 s) or allow
for this change. The motion word's in-position bit stays clear after a mid-move
stop because the target was not reached. See the
[three-drive report](reports/2026-11-12_multi_drive_write_motion_stress.md#post-stop-settling).

The probe console allows for it. After its own move or stop, the selected axis
and each group member keep their coordinates while the position stays within one
increment of the first stationary sample (RUNNING clear, speed 0), decoded in
the checked word order. A larger change, a speed word, RUNNING or a release after
that sample is still motion the console did not command and revokes them. An idle
drive without a stop or move of ours has no such baseline. Soak of 14 December
2026: with reads about 28 ms apart, the stationary sample came before the
settling and members 1 and 2 lost their origins
([report](reports/2026-12-14_group_stop_settling.md)).

## Target range

Typed preparation, `PositionCommand` and `buildWritePositionProfile` reject a target
magnitude above `0x0FFFFFFF` before any traffic. Function manual p70, p73 and p75 print
that bound as the range, though p70's upper bound is malformed (`-0xFFFFFFF ~ 0xFFFFFFFF`),
and p12 answers out-of-range data with exception 07. The bound is not a measured limit,
and it narrows the signed 32-bit encoding. Generic FC10 to `0x0024/2` remains raw: it
validates wire shape only.

Any established reference supplied to a relative or absolute preparation must be idle,
stationary ACTUAL evidence. A relative request can still omit it when it needs no endpoint.

The [firmware 0x0029 investigation](reports/2026-10-07_position_completion.md)
records short-move success and remaining high-subdivision failures. Exact
matching leaves ambiguous/quantized endpoints unconfirmed; no encoder tolerance
or universal firmware qualification is invented.

## Limit inputs and soft limits (wired bench 11)

Measured on drive 4 (`0x4EEA`/`0x0029`): a limit input (X1 = 2, X2 = 3) toward the
motion stops a move short without a flag or alarm; a move away runs to its
endpoint. The standalone refuses a move while an assigned limit input reads
active, in both directions (`limit_input_active`), and adds the limit terminals
declared connected to the observation (`limitInputMask`; 0x0008 read). A move
that stops after a report with such an input active ends `LIMIT_INPUT` (26). A
report with `0x0007` bit 5 or 6 ends `SOFT_LIMIT` (27); alarm and release stay
`DRIVE_FAULT`. A set bit 5 or 6 still refuses preparation. With soft limits
bound the host axis soft limits check the endpoint before TX
(`soft_limit_endpoint`); unknown soft-limit state refuses every start
([state](ess_driver_settings.md#soft-limit-enable-route-and-state-wired-bench-11)).
