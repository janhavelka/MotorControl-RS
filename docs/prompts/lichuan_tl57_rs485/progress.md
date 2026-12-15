# TL57-R progress

| Stage | Software | Physical evidence |
| --- | --- | --- |
| 01 | SOFTWARE COMPLETE | NOT RUN |
| 02 | SOFTWARE COMPLETE | NOT RUN |
| 02b | SOFTWARE COMPLETE | NOT RUN |
| 03 | SOFTWARE COMPLETE | NOT RUN |
| 04 | SOFTWARE COMPLETE | NOT RUN |
| 05 | SOFTWARE COMPLETE | NOT RUN |
| 06 | SOFTWARE COMPLETE | NOT RUN |
| 07 | SOFTWARE COMPLETE (`07b0f65`, CI 49340665826 PASS) | NOT RUN |
| 08 | SOFTWARE COMPLETE (`1abafb8`, CI 49357496727 PASS) | NOT RUN |
| 09 | SOFTWARE COMPLETE (`cf6d74f`, CI 49366334002 PASS) | NOT RUN |
| 10 | SOFTWARE COMPLETE (`5a9a794`, CI 49379531677 PASS) | NOT RUN |
| 11 | SOFTWARE COMPLETE (`9cc1c77`, CI 49389003821 PASS) | NOT RUN |
| 12 | SOFTWARE CLOSEOUT DONE (`75dbda1`, CI 49391554244 PASS) | NOT RUN (items 3-6; no TL57 fixture) |

## Stage 01 handoff

The [source review](../../reference/14_lichuan_tl57_rs485.md) and
[operation ledger](../../reference/lichuan_tl57_rs485_operations.json) freeze
the initial host policy. The four preserved snapshots, 203 documented
register words, 79 gaps through `0x0119`, 53 published frames and six model
candidates were checked. The original TL-USER pp. 8–26, TL-OP pp. 8–13 and
TL-EX pp. 4–12 were reopened against the field and operation tables. The
five DI function rows now retain the printed 0–17 range separately from
their sparse definition.

The field join resolves the exact source types, ranges, units, defaults,
pair members and raw labels. All 16 position and speed slots are accounted
for. The operation layer has 49 named records. It tracks 41 unstarted, five
unresolved and three unsupported operations and keeps implementation and
physical evidence independent. TL-D01–TL-D15 retain their specific open
qualification questions. No motor code, source snapshots, or discovery
inventory entries changed. No manufacturer contact or fixture traffic.

### Stage 02-ready codec subset

- FC03 unicast 1–247 and contiguous reviewed windows of up to 48 words.
  The longest is `0x00B0/48`, with a 101-byte reply. Raw half reads are
  valid. A typed 32-bit value requires both high-first words from one
  checked reply. There are 21 typed pairs, including read-only position.
- FC10 admits 20 complete two-word windows at `0x0037`, `0x0044`, `0x0046`,
  `0x0048` and `0x0050 + 6k` for `k = 0..15`. A full request is 13 bytes.
  This wire policy establishes no atomic write or sampling guarantee.
- FC06 admits the 123 ordinary unpaired settings and separate explicit
  output, commissioning and action classes. The codec stage checks wire
  shape and access. Typed operations own the full logical domain and
  fixture admission. Pair halves, holes, action reads, unrelated control
  bit combinations and factory setters remain excluded.
- Preserve raw exception codes. `TL-V02`, `TL-V44` and `TL-V52` remain
  rejection fixtures. `TL-V14`, `TL-V15`, `TL-V42`, `TL-V50` and `TL-V51`
  retain their valid bytes but violate the initial TL57 host policy or
  its request expectation. The polarity frames remain configuration
  examples with no ordinary trigger API. Use the independent ±1000
  printed target frames and separate derived integer-limit fixtures.

Start the codec under `MotorControlRS::Lichuan_TL57_RS485`. The checked
envelope and correlation helpers, ESS and LC57BK validators and operation
contexts, owner and common units were inspected at `7976d86`. A real
`0x0001/1` responder-only probe and inventory entry belong to 02b. The current
standalone 64-byte RX scratch covers the probe. Longer requests need an
explicit application size check or a capacity change. FieldCore `b5ab02a9`
remains read-only with an ESS implementation, 21-byte TX, 192-byte RX and
an 8N1-only motor admission policy. No FieldCore types enter the codec.

T1/T3 already run both offline bundles and exercise their required files,
semantic fields and provenance. The existing TL57 offline phase now also
checks the operation ledger and compares the reviewed access tables with
the register rows and published frame dispositions. Negative fixtures cover
gaps, partial pairs, unsupported windows, missing words, false qualification
and invalid citations. Workflow triggers and test registration stay unchanged.

### Verification

The policy commit `9ce69fea0def6c04bc104f46d7304c89a6798a6f` passed both
Lichuan offline source checks, the repository check, 36 reference tests and
17 verifier self-tests. Local quick verification passed all 159 native
tests and both source and installed package consumers, including the
codec symbol checks.

[Exact-commit CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46886438810)
passed native GCC, native Clang, Arduino and ESP-IDF. Physical qualification
was **NOT RUN**.

## Stage 02 handoff

The [public codec](../../../include/MotorControlRS/profiles/lichuan_tl57_rs485/Codec.h)
implements FC03 contiguous reads through 48 words, 20 exact FC10 pairs and
four explicit FC06 classes. The 123 ordinary FC06 words retain raw values.
Commissioning, output and action classes enforce the reviewed wire domains.
The installed APIs use distinct TL57 request types for each function.
Checked replies use the original metadata and preserve raw exception codes.
FC03 omits the register echo. The owner must bind the copied TX and reply
to the admitted profile, serial tuple and request. Echoes and exceptions
carry wire evidence. A failed or timed-out pair write may have applied words.

High-first signed packing and decoding cover the full signed 32-bit domain.
A raw half read publishes one word. Typed field observations need a complete
pair and field identity from their own checked request. The 53 printed frames
have source-tagged tests, including three malformed frames and five wire-valid
frames excluded by access or echo policy. Derived boundary and malformed
frames supplement the printed corpus.

The [operation ledger](../../reference/lichuan_tl57_rs485_operations.json)
tracks one installed host operation, 40 unstarted, five unresolved and
three unsupported operations. Its checker compares installed declarations
with their ledger entry and checks the generated compact access tables and
fixture bytes. ESS retains its common and ESS header scope and passes its
unclassified-function regression. The package codec consumer links ESS,
LC57BK and TL57 and checks for catalogue strings and symbols.

The codec reuses `src/rtu/Frame.h`. The current ESS and LC57BK codecs,
owner validators, shared discovery and consumer builds were inspected at
`78decda`. FieldCore `b5ab02a9` uses ESS and fixed 21-byte TX and 192-byte
RX storage. TL57's 13-byte request and 101-byte reply fit those raw buffers.
FieldCore's motor owner allows 8N1 at selected 9600–115200 baud rates. TL57
other framing and owner integration need a separate consumer review.
The standalone 64-byte RX scratch fits the seven-byte probe. It needs
explicit admission for longer reads or a separate capacity change.

Stage 02b starts with the `0x0001/1` read-only responder probe and the
profile-checked owner validator. Then it adds the `tl57 probe` CLI and
routes retained results by the admitted profile. Initial inventory still
covers ESS and LC57BK. TL57 motion, settings, discovery and CLI remain
unstarted. The backlog and roadmap track those separately. Physical
qualification was **NOT RUN**.

### Stage 02 verification

Codec commit `4843fb1d67bc64d055a22e06a4cfcef665c31cdd` passed the focused
TL57, LC57BK, ESS and standalone ESS codec tests, both offline Lichuan checks
and the repository check. Local quick verification passed all 160 native tests
and the source and installed package consumers, including the codec symbol
checks.

[Exact-commit CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46894103374)
passed native GCC, native Clang, Arduino and ESP-IDF.

## Stage 02b handoff

The installed profile and validator landed in `207231d`. The ordinary owner,
console and Python client landed in `5fb96ad`. They extend the integration
from LC57BK. A full run exposed a historical LC57BK status report with
an unknown cache and no raw-word field. `045b040` restores that accepted
input while still checking any reported word. The [TL57 ledger](../../reference/lichuan_tl57_rs485_operations.json)
now records two implemented host operations, 39 unstarted, five unresolved
and three unsupported.

**Evidence.** TL-USER physical PDF p. 15 marks address 1 read-only and gives
conflicting version labels. Page 17 lists the four baud rates and four
formats. SHA-256 `92cdf9e8021b791ee74f2550181967c8702c50e0dc3b6dd49619a57c4a835f34`.
TL-D01 retains the version word without assigning a hardware or software
label. TL-D02 admits only a caller-declared current tuple and unicast 1–247.
DIP selection, communication changes, activation timing and hardware
qualification remain open. The probe adds no dispositions to TL-D03–15.

**Application.** `prepareProbe` and `checkProbe` bind the FC03 request for
`0x0001/1` to a target, generation, tuple and operation. The ordinary
firmware exposes `inspectTl57ProbeTarget`, `submitTl57Probe`,
`copyTl57ProbeResult`, `acknowledgeTl57ProbeDelivery`, `cancelTl57Probe` and
`releaseOperation`. The console uses `tl57 probe [address]`. Both paths use
the same two retained TL57 records, common operation header and third
producer on the existing bus owner. A normal reply supplies a raw version
word. Codes 05 and FF retain unknown execution. The software never confirms
a manufacturer or model from these frames. Debug observes copied traffic.
The active host supports 9600/19200/38400/115200 and 8N1/8N2/8E1/8O1.
All TL57 tuples use ordinary RTU turnaround. The firmware rejects a TL57
scan before TX. Typed reads are next in stage 03.

**Integration boundary.** FieldCore `b5ab02a9` was inspected read-only.
`Rs485MotorModule.cpp` routes ESS contexts. `Rs485OwnerTransaction.h`
provides 21-byte TX, 192-byte RX and an 8N1-only motor route. The eight-byte
probe and seven-byte normal reply fit. FieldCore additionally admits 57600
baud, outside the TL57 policy. Its narrower formats and missing TL57 route
remain consumer work. No image was flashed or motor traffic sent.

**Storage.** With the same ESP-IDF 5.5.5 S3 load/timer compiler flags,
`sizeof(App)` grew from 1,351,896 bytes at `4843fb1` to 1,354,488 bytes at
`5fb96ad` (+2,592). The console stayed at 103,656 bytes. Each TL57 record
is 288 bytes. The per-address generation table occupies 992 bytes and the
probe cache 24 bytes. The runner retains 32-byte TX and 64-byte RX scratch.
A larger read in stage 03 must fit the supplied RX capacity. Runtime heap
and stack watermarks remain unmeasured.

### Stage 02b verification

The clean local quick run on `045b040` passed 164 tests, three source consumer
tests, three installed consumer tests and both codec-only symbol checks.
All four local Arduino environments and the ordinary ESP-IDF 5.5.5 S3 image
built successfully. [Exact implementation CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46901412796)
passed GCC, Clang, all four Arduino images and all four pinned IDF images.

Compared with [stage 02 CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46894103374),
Arduino linked flash grew by 10,240 bytes for probe, 10,016 for load-poll
and 10,008 for load-timer. The units image and Arduino linked static RAM
figures stayed the same. The IDF probe image grew by 12,432 bytes and the
portable S2 image by 6,272. Both IDF core consumer images kept their size.

## Stage 03 handoff

The [typed read API](../../../include/MotorControlRS/profiles/lichuan_tl57_rs485/Reads.h)
and ordinary firmware use one bounded FC03 plan per request. Use
`tl57 read versions|state|config [address]` or `submitTl57Read` with the inspected
TL57 target. The two existing TL57 records retain results and consumed step
evidence. `result`, `cancel`, `release`, and the retained Python inspection
route check the same operation. `status` and `health` remain passive.

- Versions use `0x0001/2` and publish both raw words. The existing
  `0x0001/1` probe still establishes responsiveness only. The inventory
  still has three compiled candidates. Full TL57 scan routing is stage 11.
- State uses `0x0004/7`. All seven status bits are decoded independently.
  Five DI states and two DO states are exposed. Unmapped bits and alarm words
  remain raw. Alarm codes 4 and 5 stay unknown on the wire. The 32-bit position
  and 16-bit rpm are signed. The API can bind caller-declared open-loop
  command position or unscaled closed-loop feedback to this observation.
  The ordinary console supplies no fixture declaration.
- Configuration uses `0x0010/6`, `0x001A/4`, `0x001F/8`, `0x0028/1`,
  `0x0030/9`, `0x0040/11`, `0x0100/8` and `0x0109/17`. The output
  includes documented DI assignments, the subdivision word with a range
  check, and a decoded configured loop mode. DIP selection and active
  subdivision still require evidence. The loop word is restart-dependent.
  Neither the loop word nor the raw encoder setting identifies the drive.
  Raw factory words and unknown I/O settings remain inspectable. The
  `0x0108` gap stays out of the plan.

Each observation retains the admitted target, active tuple,
configuration and reference generations, and the closing-time bounds for
each read. The enclosing span describes sequential acquisition. A failed
later frame leaves the successful prefix inspectable, and availability of a
typed snapshot requires every step. Writes picked up by the shared owner at
the same endpoint conservatively advance both TL57 generations. A retained
result with a superseded binding is marked stale.

For readiness, `stationaryEvidence` requires a current binding, a positive
caller age budget, no running/fault flags, raw alarm zero and speed zero.
This is native evidence. It does not qualify external trigger inhibition
or prove shaft rest. Later completion logic must correlate a fresh state
after the admitted trigger. In-position and home bits are individual
observations. Closed-loop endpoint or common-unit comparisons need
established feedback scaling.

Rechecked TL-USER physical pp. 14–17 and 22–23 against the source tables.
TL-D01, TL-D04, TL-D06, TL-D09, TL-D10, TL-D11 and TL-D12 retain their
identity, I/O, status, scale or activation limits. The ledger records nine
implemented operations, 33 unstarted, five unresolved and three
unsupported. Configuration read coverage is recorded separately from setters.

Inspected the landed ESS and LC57BK reads, discovery and console owner
routes at `8b06ae0`. FieldCore `b5ab02a9` remains an ESS consumer with
21-byte TX, 192-byte RX and an 8N1-only motor route. The eight-byte request
and largest Stage 03 reply of 39 bytes also fit the standalone 32/64-byte
runner scratch and copied traffic. No image was flashed. Physical
qualification was **NOT RUN**.

### Stage 03 verification

The implementation commit `03f9e72abde34f1f32510bfa9c1122284c0946ff`
passed eight focused read, probe and console checks and the repository and
offline reference checks. Local quick verification passed all 165 native
tests, the source and installed package consumers, and the codec symbol checks.
[Exact-commit CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46912646942)
passed GCC, Clang, all four Arduino images and all four pinned ESP-IDF images.

## Stage 04 handoff

The installed core at `e525d6d` implements six explicit actions. The shared
Arduino and ESP-IDF owner exposes `submitTl57Action` and the
[TL57 commands](../../cli_contract.md#tl57-responder-probe-reads-and-actions).
Both stop variants use reserved queue, correlation and result capacity.
Admission settles the in-flight frame and cancels unsent same-address TL57
work. Other families retain their reservations. All writes are isolated
FC06 commands. A confirmed acknowledgement permits one checked state read.
The result retains the write disposition even if observation fails.

Clear-position requires explicit zero, caller exclusion of external triggers
and a fresh stationary, fault-free pre-read. Selecting a write expires prior
endpoint qualification and references even if the acknowledgement is lost.
After clear-position the raw counter can report zero without establishing
a mechanical origin. The core shares evidence copying and wire disposition
with ESS and LC57BK. Each family supplies its own exception policy. Existing
ESS stop policies and request bytes are preserved.

Rechecked TL-USER physical pp. 10–11, 19, 23 and TL-EX pp. 7, 12 against the
[preserved source hashes](../../reference/lichuan_tl57_rs485_sources.json).
TL-D05/06 retain the open questions on rearm, latching, ramp and torque.
TL-D10 distinguishes restart-remedy faults from resettable LED indications.
TL-D11 retains open activation and persistence questions. The ledger now
tracks 15 implemented operations, 27 unstarted, five unresolved and three
unsupported. No image was flashed. TL57 physical verification was **NOT RUN**.

FieldCore `b5ab02a9` was inspected read-only. Its `Rs485MotorModule.cpp`
uses ESS actions and urgent stops through its own 8N1 bus owner. The standalone
owner retains separate TL57 evidence and uses only the intersecting host tuple.
Stage 05 must interrupt every new position setup and trigger phase, retain
already-transmitted work and keep bit 4 out of ordinary motion admission.

Focused native checks passed for TL57 actions, Arduino and IDF owner simulations,
cross-platform console parity, ESS actions and LC57BK actions. Tests interrupted
the configuration read, position-zero pre-read, write and post-read, including
an in-flight write losing its acknowledgement before the stop could dispatch.
Both retained operation IDs link the interruption to its independently settled stop.

### Stage 04 verification

Recorded on 8 December 2026 from the CI history. The core commit `e525d6d`
([CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46920574202))
and the owner and console commit `1146c68`
([CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46921292594))
passed GCC, Clang, Arduino and ESP-IDF. No local quick-verification log was
kept for this stage.

## Stage 05 handoff

The installed core at `17c6247` prepares signed finite targets with the
common axis/reference API and explicit native start speed and ramp times.
Rechecked TL-OP p. 8, TL-EX p. 7 and TL-USER p. 10 against their preserved
PDFs. The positive and negative 1000-pulse FC10 requests reproduce the
published bytes. The trigger uses a newly constructed whole word.
[Source hashes](../../reference/lichuan_tl57_rs485_sources.json).

FieldCore `b5ab02a9` was inspected read-only. Its `Rs485MotorModule.cpp`
calls ESS relative/absolute preparation and retains ESS feedback and urgent
stop behavior. The TL57 owner uses a 13-byte target write, a 23-byte setup
snapshot and a 19-byte state sample. FieldCore's 21/192-byte scratch fits
those frames. Its supported serial formats and independent module remain
consumer constraints.

`submitTl57Move` and the [ordinary console](../../cli_contract.md#finite-tl57-positioning)
use the same sequence, with individual retained setup and trigger dispositions.
A checked state observation and fresh command reference are required before
the first request. The axis generation identifies that coordinate reference.
The owner also compares the serial generation, including after a change away
from and back to the same tuple. The final state read before start checks
fault, alarm, soft limits, current base and busy policy. External-trigger
inhibition spans the whole operation through start.

WRITE_ALL stages all settings. VERIFY_AND_UPDATE uses a checked live snapshot.
USE_STORED requires an exact match. A changed setup gets checked readback before
the trigger. VERIFIED_CONFIGURED also checks the declared native ramp words
before any write. The software accepts positive run speed and positive native
ramp times within explicit application limits. The meaning of a zero ramp and
a generic acceleration conversion remain open.

TL-D05 keeps starts free of control-word pre-clears. TL-D06 retains unknown
stop latch, ramp and torque behavior. TL-D09 requires an established feedback
scale and tolerance for a closed-loop endpoint. Native status-cycle evidence
retains uncompared feedback. Open-loop endpoint evidence is commanded position.
TL-D14 leaves feedback latching and timing for physical measurement. The ledger
now records 17 implemented operations, 25 unstarted, five unresolved and three
unsupported.

Seven focused tests passed for the core, axis, Arduino and IDF owners and
console parity. They cover setup failures, stop preemption at each phase, lost
start acknowledgement, an unusable reply interval and all three completion
witnesses. The ordinary ESP32-S3 Arduino and pinned IDF 5.5.5 images built
locally.

The pinned ESP32-S3 IDF compiler measured the standalone PSRAM App at 1,362,520
bytes before this stage and 1,368,032 bytes after. Each of the two ordinary TL57
slots has a 2,608-byte move result. The urgent stop slots keep separate capacity.
Live memory watermarks and physical motion were **NOT RUN**. An identified TL57
fixture, established scale/limits, small travel and prepared stop/restoration
remain prerequisites for first motion checks. Stage 06 adds its finite JOG
duration, stop-dispatch and observation rules.

### Stage 05 verification

Recorded on 8 December 2026 from the CI history. The core commit `17c6247`
([CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46934547198))
and the owner and console commit `280021d`
([CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46934926502))
passed GCC, Clang, Arduino and ESP-IDF. No local quick-verification log was
kept for this stage.

## Stage 06 handoff

The core at `a6959cd` adds `prepareJog` and the common `prepareVelocity`
adapter. The ordinary application calls both through `submitTl57Jog`.
[CLI syntax and service limits](../../cli_contract.md#finite-tl57-jog-and-velocity).
The owner uses one previously checked stationary observation, three FC06
setting writes, a checked FC03 readback, a fresh stationary check and the
isolated FC06 start. Running feedback must show the requested sign. The
prepared stage 04 normal stop retains its ACK and a later checked
not-running/zero-speed sample separately from the original run result.

Reviewed the original TL-USER physical pp. 10, 17–19 and TL-OP p. 9.
[Exact PDF hashes](../../reference/lichuan_tl57_rs485_sources.json).
TL-USER documents signed RPM, millisecond ramps and the control bits. The
whole-word JOG/stop sequence is a software construction. TL-D06 still needs
fixture evidence for latch, ramp and torque behavior. TL-D07 keeps the
worked DI0 polarity trigger under the external path in stages 07/09. TL-D14
keeps feedback sampling and physical timing open. The operation ledger now
tracks 19 implemented, 23 unstarted, five unresolved and three unsupported
operations. The application rejects live updates and requires a newly
observed stationary axis before a new command.

Reviewed ESS stop recovery, LC57BK finite velocity and TL57 action, position,
owner, validator and console sources. FieldCore `b5ab02a9` was read-only.
Its RodTester `Rs485MotorModule.cpp` uses ESS motion and normal/direct urgent
stops. Its 21-byte TX and 192-byte RX storage fit these 8-byte requests and
19-byte state replies. Its ESS stopped predicate and serial-format support
remain consumer-specific. Implementing a FieldCore JOG backend is separate work.

Nine focused tests passed for the core, axis, Arduino and IDF owners, console
parity and operation inventory. The mock owner exercises native and common
routes, refused admission, linked
priority stops during every setup/trigger phase, an in-flight poll at expiry,
lost start/poll/stop replies, bus noise before the first stop byte, a stuck
transmitter and a missed dispatch window. A run can fail while its stop
succeeds. The request keeps its original deadlines across the one permitted
recovery. Releasing a result with an outstanding stop obligation is refused.

The pinned ESP32-S3 IDF compiler measured the standalone App at 1,368,032
bytes before this stage and 1,371,168 bytes after. Each of the two ordinary
JOG results occupies 1,568 bytes. The per-profile record remains 1,744 bytes.
Hardware and live memory watermarks were **NOT RUN**. Future physical velocity
work needs an identified, authorized TL57 fixture, a finite speed/duration
envelope, retained stop and restoration evidence, and separate direction and
stopping observations. Stage 07 covers stored position/speed slots and their
external trigger boundaries.

### Stage 06 verification

Recorded on 8 December 2026 from the CI history. CI failed on the core commit
`a6959cd` ([run](https://github.com/janhavelka/MotorControl-RS/actions/runs/46939535555)):
a ledger-count assertion still expected 17 implemented and 25 unstarted
operations instead of 19 and 23. The owner and console commit `1aebb59`
corrected it and passed GCC, Clang, Arduino and ESP-IDF
([CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46942535365)).
No local quick-verification log was kept for this stage.

## Stage 07 handoff

Recorded on 14 December 2026. The work was uncommitted at handoff; the lead
commits it and runs exact-commit CI. The period B-D TL57 cleanup row was done
first. The probe, read, action, JOG and move transcripts of both TL57 app
tests stayed byte-identical. Stage 07 then changed only the two config read
lines, which gain `path_arming`.

Checked against the preserved TL-USER text extract (pp. 11–13, 17–22) and
the register and operation ledgers. PA_026 is 0 interrupt / 1 ignore, PA_04A
is 0 relative / 1 absolute, position slot speed is 0..3000 rpm, speed slot
speed is -3000..3000 rpm and all slot ramps are 0..2000 ms. The PDF page
images were not re-rendered in this stage. FieldCore `10e4d6ed` was inspected
read-only: `Rs485MotorModule.cpp` has no stored path, segment or Lichuan
use, so there is nothing to match.

[Settings.h](../../../include/MotorControlRS/profiles/lichuan_tl57_rs485/Settings.h)
adds one settings context for the path policy (`0x0026`, `0x004A`), position
slot n at `0x0050 + 6n` (five words; the sixth stride word is never read or
written) and speed slot n at `0x00B0 + 3n`, n = 0..15. `checkSettings`
validates the whole candidate before any request. An edit reads a checked
prior window, writes only changed fields (FC10 for the target pair, FC06 for
each scalar), then reads back. Each field keeps its own execution. The effect
is `NOT_WRITTEN`, `UNCHANGED`, `PARTIAL`, `UNKNOWN`, `WRITTEN` or `VERIFIED`;
a readback mismatch fails as stale configuration with the written words
retained. `prepareSettingsRead` reads without prerequisites.

`prepareSettings` requires a checked stationary state sample of the same
binding and configuration generation, within the caller's age limit, and a
`TriggerInhibition` naming the exact candidate until at least the readback
deadline. A momentary inactive input cannot supply it, and the library never
changes an input to obtain it. `revokeInhibition` cancels before the next
request; an in-flight write settles first. Nothing is replayed.

Configured, armed and executed stay separate. `getPathPolicy`,
`getPositionSlot` and `getSpeedSlot` publish stored words from a completed
context. `getPathArming` derives from a configuration snapshot which of the
five inputs carry functions 12..17 and which slots the selectors reach (a
function on two inputs fails). `pathArmed` says a trigger input and the
slot's selectors are assigned. Neither observes input state, wiring or a run.
Execution is visible only through later state reads. No API sends a path
trigger or a `0x004E`/`0x004F` word.

`submitTl57Settings` and `submitTl57SettingsRead` and the console
[`tl57 path` route](../../cli_contract.md#stored-tl57-paths) use the same
context through the shared owner on Arduino and IDF. The console edit uses the
latest checked state sample (five-second limit) and `triggers-inhibited` as
the inhibition for that candidate. Each TL57 write supersedes the state
sample, so the next edit needs a new state read. `tl57 stop` and `cancel`
interrupt every phase. `tl57 read config` adds `path_arming`; `caps` adds
`tl57_path`.

The ledger now records 24 implemented, 18 unstarted, five unresolved and
three unsupported operations (before: 19, 23, 5, 3). Implemented in stage 07:
`path_policy`, `position_slots`, `speed_slots` (CONFIG) and
`position_di_start`, `speed_di_start` (EXTERNAL: the configuration and
arming observation API; the physical trigger stays with the caller).
`polarity_trigger` stays UNRESOLVED and `direct_serial_path` UNSUPPORTED.

TL-D04: only five inputs exist; TL-EX p. 8's DI5/6 words and its `0x0011`
write to `0x0010` stay flawed evidence. TL-D07: no polarity change is used
or offered. TL-D08: all 16 slots, the gap word excluded, configuration and
triggering separate. TL-D14: no FC10 atomicity claim; partial and unknown
writes stay explicit. TL-D05 and TL-D06 are unaffected.

Tests: `tl57_settings_test` covers slot 0/15 windows, slot 16, signed
extremes, gap-crossing reads, pair-half FC06 refusal, wrong policy encoding,
changed-field-only writes, rejected, unconfirmed and mismatched writes,
absent, short, foreign-generation and foreign-candidate inhibition, state
prerequisites, dispatch deadline, revocation during a partial update and
arming. The Arduino and IDF app tests cover the CLI and direct routes, stop
in each phase, cancellation after the pair write and a lost scalar
acknowledgement. The console parity test compares both transcripts and
rejects forged path evidence; the reference test checks the ledger counts.
No firmware image was built in this stage, so App size is not measured. On
the x64 host one `SettingsContext` is 2,816 bytes; the App holds two.

Hardware: **NOT RUN**. No TL57 fixture exists. Physical external-trigger
qualification (position rising edge, speed level, selector decoding, busy
policy and coordinate mode) needs wired inputs and stays open.

Stage 08 can reuse the settings context: add a kind and its field layout,
raise `SETTINGS_MAX_FIELDS` if needed, keep each read window within the
nine-word `MoveStep` reply and use FC10 only for admitted pairs. Homing
inputs must be checked against `getPathArming`, because a DI0 path trigger
displaces the default origin input.

## Stage 08 handoff

Recorded on 14 December 2026 under owner decision D23: software only, no
fixture, no COM port opened. The work was uncommitted at handoff; the lead
commits it and runs exact-commit CI. Two cleanups came first: stage 07's
prompt moved to the archive, and the LC57BK and TL57 read binding checks use
`ProbeDetail::sameTuple` instead of inline tuple comparisons.

Checked against the preserved TL-USER text extract (pp. 10, 13-18) and the
register and operation ledgers: PA_040 methods 17, 18, 24, 29 and 35, search
and creep speed 0..3000 rpm, ramp 0..2000 ms, signed offset pair `0x0044/45`
(high word first), PA_024 0 stop / 1 forced emergency stop, PA_025 enable and
the signed pairs `0x0046/47` and `0x0048/49`; start bit 4 of `0x004E`. The PDF
page images were not re-rendered. FieldCore was not changed; this stage adds
no type FieldCore consumes.

[Settings.h](../../../include/MotorControlRS/profiles/lichuan_tl57_rs485/Settings.h)
adds two kinds to the stage 07 context. `HOMING` reads `0x0040/6`, writes the
four scalars with FC06 and the offset pair with FC10. `SOFT_LIMITS` reads
`0x0046/4` and `0x0024/2`, writes the pairs with FC10 first, then stop mode and
enable with FC06. `checkSettings` refuses any method other than the five, a
speed or ramp out of range, an unknown stop mode and positive < negative
before TX. A stored undocumented method, speed, stop or enable word is not
published; stored reversed limits are published as read. `getHomingSettings`
and `getSoftLimits` publish from a completed context. No pair half is ever
written alone; an uncertain pair write stops the edit as `UNKNOWN`.

[Homing.h](../../../include/MotorControlRS/profiles/lichuan_tl57_rs485/Homing.h)
adds one home context: CONFIG `0x0040/6`, INPUTS `0x0010/6` (switched methods
only), STATE `0x0004/7`, START `0x004E = 0x0010` with FC06, then POLL
`0x0004/7`. `prepareHome` checks before TX: a documented method, a poll count
1..200 and interval, a checked stationary state of the binding within the
caller's age, external triggers inhibited and, for a switched method, a
nonzero speed/ramp envelope and the switch declaration. The checked reads then
require the stored method to equal the request, stored words in domain, for
method 35 a zero offset, for switched methods speeds and ramp inside the
envelope, the method's function (1 origin, 2 positive limit, 3 negative
limit) on DI0/DI1/DI2, no path trigger or selector on that terminal, no
duplicate assignment and a polarity bit matching the declared contact type.
The pre-start state must show no fault or alarm and no motion. Each refusal
names a `HomeCheck`.

There is no pre-clear, setting, input or polarity write and no second start.
A lost or rejected start reply settles once and is never replayed; an
unanswered start is `UNKNOWN`. Moving methods complete on a homed bit seen low
(pre-start or later) and then high while stopped without fault. Method 35
completes on homed, stopped and position 0 after a low homed bit or from a
nonzero start; a homed axis already at 0 is refused (`ALREADY_ZERO`). A homed
bit already high is never completion. A fault or alarm ends the home;
reaching the poll count ends it as `HOMED_NOT_RENEWED`. Caller time is budgeted
explicitly: the state age bounds the start dispatch and the caller deadline
bounds the polls. No ESS exact-zero check, ARRIVED gate or fixed poll budget is
used.

`needsStop` is set once a moving method may have started and cleared only by
completion. A timeout, cancellation or lost acknowledgement does not stop the
drive. `getHomeReference` publishes native position 0 only for a completed
method 35 with an acknowledged start, zero offset and declared open loop, and
only under a coordinate generation newer than admission. Switched methods
publish native evidence only; their final coordinates and the offset effect
are not documented. Clear-position `0x0400` stays a separate action.

The ordinary owner path: `submitTl57Home`, `copyTl57HomeResult`,
`acknowledgeTl57HomeDelivery` and `cancelTl57Home` on Arduino and IDF, and the
console [`tl57 home` and `tl57 limits` routes](../../cli_contract.md#tl57-homing-and-soft-limits).
The start write invalidates TL57 coordinates for that address (new
generation). While `needsStop` holds, the axis stays reserved and release is
refused; an observed `tl57 stop` settles the reservation (`settled_stop_id`).
`tl57 stop` and `cancel` interrupt every phase. `caps` adds `tl57_home` and
`tl57_limits`. The settings JSON terminals use `settings_kind` and the home
terminal `home_kind`; the bench validators and the parity test check both.

The ledger now records 27 implemented, 15 unstarted, five unresolved and
three unsupported operations (before: 24, 18, 5, 3); 23 remain
`NOT_IMPLEMENTED`. Implemented in stage 08: `homing_setup`, `limit_settings`
(CONFIG) and `home_start` (ACTION). All 50 stay `hardware: NOT_TESTED`.
TL-D05: documented start write only, no pre-clear or replay. TL-D06: stop
kinds unchanged. TL-D09: no switched-method coordinate or scale claimed.
TL-D14: no FC10 atomicity claim; partial and unknown writes stay explicit.

Tests: `tl57_settings_test` covers the method whitelist across 17..35,
signed offset extremes, the single read window, a partial edit after a
rejected pair, undocumented stored words, reversed and equal limits, write
order, changed-pair-only writes, an uncertain pair write and FC06 pair-half
refusal. `tl57_homing_test` covers method facts, request frames,
prerequisites, every config/input/state check, completion with old and renewed
homed bits, method 35 position and `ALREADY_ZERO`, the reference generation
and loop rules, cancellation in each phase, an unknown and a rejected start
and dispatch deadlines. The Arduino and IDF app tests cover the CLI refusals,
homing and limit edits, method 35 with a native zero, a switched method with
a stale homed bit, stop in phases 0-5, cancel after the start, a lost start
acknowledgement and a method mismatch. The console parity test compares both
transcripts and rejects forged home and settings evidence. No firmware image
was built, so App size is not measured. On the x64 host `HomeContext` is
1,232 bytes, `SettingsContext` 2,840 (was 2,816) and `Tl57HomeResult` 1,256;
the App holds two home results.

Hardware: **NOT RUN**. No TL57 fixture exists. Open physical checks: method 35
zeroing and its homed bit; switched methods 17/18/24/29 with real switches,
including search travel, back-off and creep bounds (the manual gives none);
repeated or busy home starts; the offset effect on the final reference;
soft-limit effect after homing; whether `0x0024` governs soft limits; restart
survival of homing and limit settings and of the homed state.

Stage 09 notes. `0x0024` is already written by the `SOFT_LIMITS` kind; a
stage 09 limit-stop setter must reuse that field or become its only writer,
not add a second path. Input function or polarity edits change home
admission: the home rechecks `0x0010/6` itself, but stage 09 must refuse or
invalidate while a home or path is reserved and must not reassign DI0/1/2
silently. `Binding.h` now names `INPUT_FIRST/INPUT_WORDS` for that window.
`SETTINGS_MAX_FIELDS` is 6; an I/O record wider than that needs it raised and
the reply kept within the nine-word `MoveStep`.

## Stage 09 handoff

Recorded on 14 December 2026 under owner decision D23: software only, no
fixture, no COM port opened, no firmware built or flashed. The work was
uncommitted at handoff; the lead commits it and runs exact-commit CI. Stage
08's prompt moved to the archive first.

Checked against the preserved TL-USER text extract, pp. 8 (factory defaults,
DO forced-output functions 9/10/11, 0 open / 1 closed), 16 (PA_010 contact
bits 0..4, range 0~127; PA_011..015 functions 0..6, 9..17), 17 (PA_01A filter
0~1024, PA_01B bits 0/1, PA_01C/01D printed 0~3 listing 0..5, PA_01F force
bits for functions 0x09/0x0A with "set the function first", PA_022 direction,
PA_023 400~51200, PA_024) and 22-23 (factory words, `0x0108` gap, speed node 2
text), plus TL-EX p. 4 (subdivision 1000 example). The PDF page images were
not re-rendered. FieldCore was not changed; this stage adds no type FieldCore
consumes.

[Settings.h](../../../include/MotorControlRS/profiles/lichuan_tl57_rs485/Settings.h)
adds four kinds to the stage 07 context; `SETTINGS_MAX_FIELDS` stays 6 and
every window fits the nine-word `MoveStep`:

- `INPUTS`: `0x0010/6`, one window, FC06 per changed word. `InputSettings`
  holds contact bits and five `InputFunction` values.
- `INPUT_FILTER`: `0x001A`, raw coefficient 0..1024.
- `OUTPUTS`: windows `0x001B/3` and `0x001F/1`; polarity and functions are
  written before the force word. `OutputFunction` is the host whitelist 0..5,
  9, 10. `0x001F` uses the OUTPUT write class (0..3).
- `DIRECTION_SCALE`: `0x0022/2`; `DirectionScale` holds reversed and
  400..51200 pulses per revolution.

`checkSettings` refuses before TX: input functions 7, 8, 18+; output functions
6..8, 11+; contact bits for DI5..7 or DO2+; force bit 2+; a nonzero function
on two ports; a force bit whose function 9/10 is not on an output of the same
candidate; a filter above 1024; a subdivision outside 400..51200. After the
prior read the context keeps stored contact bits 5..15 (inputs) and 2..15
(outputs) and stored force bit 2, then may stop before any write with a
`SettingsCheck`: `TRIGGER_POLARITY` for a contact change on an input whose
stored or new function is 9..13 (always refused), `PROTECTED_CHANGE` for moving,
removing or inverting functions 1..6 or a brake output without
`SettingsPrerequisites::protectedChange`, and `RESERVED_BITS` for a force write
that would carry stored bit 2. `prepareSettings` also needs
`outputLoadsQualified` for every `OUTPUTS` edit. Getters `getInputSettings`,
`getInputFilter`, `getOutputSettings` and `getDirectionScale` refuse stored
values outside the reviewed domains. `referenceMayHaveChanged` is true once a
direction or subdivision write was acknowledged or is unknown.

The limit stop `0x0024` stays in `SOFT_LIMITS`, its only writer. No edit saves,
writes loop mode or touches `0x0100..0x0119`. [Reads.h](../../../include/MotorControlRS/profiles/lichuan_tl57_rs485/Reads.h)
adds `FactoryWords` and `getFactoryWords`, which name the raw manufacturer
words of a completed configuration snapshot without units or domains (only
`0x0102` is printed in mA). The operation ledger keeps the three factory
operations UNRESOLVED and gives each word its own `guards` text; the check
script requires one guard per field for every RAW_ONLY operation.

Application and console: the existing `startTl57Settings` path now passes
`protectedChange` and `outputLoadsQualified`, and `queueTl57` writes `0x001F`
in the OUTPUT class. The axis reservation already refuses any settings edit
while a home, move or other edit holds the address (`axis_conflict`), and
every TL57 write expires the address's configuration and coordinate
generation. New [console routes](../../cli_contract.md#tl57-io-direction-and-subdivision):
`tl57 io read|inputs|filter|outputs` and `tl57 direction read|normal|reversed`
on Arduino and IDF. Edits need `triggers-inhibited`; outputs also need
`loads-qualified`; `protected-change` is optional and explicit. Settings
terminals add `check` and `reference_may_have_changed`; `caps` adds `tl57_io`
and `tl57_direction`. The bench validator checks both keys, the new layouts
and typed values.

The ledger now records 34 implemented, 8 unstarted, five unresolved and three
unsupported operations (before: 27, 15, 5, 3). Implemented in stage 09:
`input_polarity`, `input_functions`, `input_filter`, `output_polarity`,
`output_function`, `direction_scale` (CONFIG) and `forced_output` (OUTPUT).
`configuration_snapshot` adds `getFactoryWords`. All 50 stay
`hardware: NOT_TESTED`. TL-D04: no DI5/6 or DO2, whitelisted functions, raw
bits kept. TL-D07: polarity is never a trigger; limit and stop assignments
change only by declaration. TL-D08: path functions stay configuration facts.
TL-D09: direction and subdivision change no host scale; they expire the
references. TL-D12: no factory setter; every word guarded.

Tests: `tl57_settings_test` covers the sparse input and output maps across
0..31, port masks, duplicates, force bits without functions, filter and
subdivision bounds, codec refusal of every factory word and of `0x001F` as a
setting or above 3, single-word input writes with kept reserved bits, trigger
polarity refusals (stored and new start function, even when declared),
protected input and brake changes with and without declaration, stale
generation and inhibition mismatch, readback mismatch, a partial output edit,
the force-bit 2 refusal, unknown stored values and `referenceMayHaveChanged`
for acknowledged, unchanged, unknown and read-only cases. `tl57_reads_test`
covers `getFactoryWords`. The Arduino and IDF app tests cover the CLI
refusals, an input edit, an undeclared origin removal stopped after the prior
read, an output edit with the OUTPUT-class force write, a direction edit that
expires the coordinate generation, a direction read and `axis_conflict` for
I/O and direction edits during a reserved home. The parity test compares the
new I/O transcript and rejects forged check, reference, value and step
evidence. On the x64 host `SettingsContext` is 2,864 bytes (was 2,840),
`SettingsCandidate` 64 and `Tl57SettingsResult` 2,880. No firmware image was
built, so App size is not measured.

Hardware: **NOT RUN**. No TL57 fixture exists. Open physical checks: input
functions 4/5/6/9/10/11 with real wiring (edge or level, release behavior) and
the drive's handling of duplicate functions; contact-type changes with wired
inputs; the `0x001A` filter unit and debounce; output functions with real loads,
including brake release; the force-bit sense (p. 8 open/closed against p. 17
NO/NC) and the meaning of stored bit 2; when direction and subdivision writes
take effect, their effect on soft limits and homing, and the SW1..4 subdivision
clue; restart survival of every stage 09 word; the raw factory words of a real
drive.

Stage 10 notes. Save (`0x004F = 0x0200`) is the only persistence path; no stage
09 edit saves, so a save must name what it persists and when. A restart test
needs the owner (no remote power control). `software_serial` (`0x0020/21`,
`0x0028`) changes the reply tuple: reuse the generation expiry above and the
settings context's prior/readback evidence, but keep the communication change
a separate, explicit operation. Factory restore also resets the I/O,
direction and limit words: record a backup with the stage 09 reads first and
expire the generations after it.

## Stage 10 handoff

Recorded on 14 December 2026 under owner decision D23: software only, no
fixture, no COM port opened, no firmware built or flashed. The work was
uncommitted at handoff; the lead commits it and runs exact-commit CI. Stage
09's prompt moved to the archive first.

Checked against the preserved TL-USER text extract, pp. 4 (intro: address
1..31 by SW1..SW4, baud by SW5), 9 (DIP table: SW1..SW4 give 1..15 and all OFF
the software address; SW5 OFF 115200, ON `0x0028` codes 0..3; SW6 termination),
17 (`0x0020` 0..254, `0x0021` codes 0..3 = 8N1/8N2/8E1/8O1, `0x0028`) and 19
(`0x004F`: `0x0100` restore, `0x0200` save, `0x0300` clear alarm), and TL-EX
p. 12 (frame `01 06 00 4F 02 00 B9 7D`; written communication-control values
are lost at power-off without the save; auto-zeroing words cannot be saved).
The intro's 1..31 is not used. The PDF page images were not re-rendered.
FieldCore was not changed; this stage adds no type FieldCore consumes.

[Communication.h](../../../include/MotorControlRS/profiles/lichuan_tl57_rs485/Communication.h)
adds serial commissioning, [Persistence.h](../../../include/MotorControlRS/profiles/lichuan_tl57_rs485/Persistence.h)
the save. Both reuse the stage 07 `SettingsContext` with two new kinds,
`SERIAL` and `SAVE`; `prepareSettings` and `prepareSettingsRead` refuse both.

- `prepareSerialChange`: one `SerialSetting` (address writes 1..247, format or
  baud code 0..3). Needs the edit prerequisites and `SerialChange`
  declarations: `routeBackQualified` always, `addressSwitchesOff` and
  `endpointVacant` for the address, `baudSwitchOn` for the baud. The value of
  the active route (address, or the host tuple's format/baud code) is refused
  before TX. The context reads the word, stops with `SERIAL_SOURCE` when the
  stored word is not the active route's value, then sends one FC06
  (COMMISSIONING class) at the active route and ends: ACKNOWLEDGED, a
  documented rejection or unknown execution. No readback, save or restart.
- `prepareSerialRead` and `getSerialSetting`: one FC03 word; address 0..254 and
  codes 0..3 are published as stored, other values fail.
- `SerialTransition`, `beginSerialTransition`, `prepareSerialCheck`,
  `recordSerialCheck`, `serialActivation`: fixed caller-owned state after an
  acknowledged or unknown write. At most `SERIAL_MAX_CHECKS` (4) checks, none
  before the declared delay, none after the deadline, one pending at a time,
  each at the before or the requested route. Before and requested evidence stay
  separate; a reply acquired before the delay records no word. Activation is
  UNOBSERVED, STORED_UNCHANGED, STORED_INACTIVE, ACTIVE or CONFLICT; ACTIVE ends
  SUCCEEDED, exhausted checks or the deadline FAILED.
- `preparePersistence` (SAVE): one FC06 `0x004F = 0x0200` with no read. Needs
  the edit prerequisites and a completed configuration read of the same
  binding, generations included and acquired before the save, as backup. When
  the backup's stored serial words differ from the active route,
  `serialRouteChange` must be declared. `SaveBackup` keeps the backup's
  operation, time bounds and stored serial words; `SAVE_UNCOVERED_FIRST/LAST`
  name the path slots `0x0050..0x00DF` that are not in it. `saveDurability` is
  UNVERIFIED after an acknowledgement, UNKNOWN after an uncertain send and
  NOT_SAVED otherwise. FACTORY_RESTORE returns UNSUPPORTED before any write.

Application and console: `submitTl57SerialChange`, `submitTl57SerialRead`,
`submitTl57SerialCheck`, `copyTl57SerialTransition` and `submitTl57Persistence`
call the same library path as the new [console routes](../../cli_contract.md#tl57-serial-commissioning-and-save)
`tl57 serial ...` and `tl57 persistence save|factory-restore`, on Arduino and
IDF. The app keeps one transition: a change is refused while one is active and
before its deadline, and a check while a change is in flight. Checks use the
host tuple current at submission; the caller switches it with `host baud` or
`host fmt`. A save takes the app's last successful configuration read as its
backup; the library refuses it unless it matches the binding. A TL57 write of
`0x0020` also expires the requested address's cached ESS, LC57BK and TL57
facts. `caps` adds `tl57_serial`, `tl57_persistence` and
`tl57_factory_restore` `unsupported`. Serial terminals add `serial_field`, `serial_check`,
`activation`, `transition_state`, `restart` `not_performed` and `save`
`not_sent`; the save terminal adds `durability`, the backup fields,
`serial_route_change` and `uncovered`. The bench validator accepts the
acknowledged outcome only for a serial change or save and checks the new
fields.

The ledger now records 36 implemented, 4 unstarted, five unresolved and five
unsupported operations (before: 34, 8, 5, 3). Implemented: `software_serial`
(COMMISSIONING) and `save` (ACTION). `factory_restore` and `physical_dip` are
UNSUPPORTED. All 50 stay `hardware: NOT_TESTED`. TL-D02: switch, vacancy and
route-back declarations, write at the active route, bounded checks; the
intro's 1..31 is not used. TL-D11: save with backup and unverified durability,
restore refused. TL-D10: clear alarm stays the stage 04 action, neither a
restart nor a restore. TL-D14: serial words and save are single FC06 writes;
no pair rule applies.

Tests: `tl57_commissioning_test` covers the domains, the refused generic
paths, serial reads at each word with out-of-domain stored values, every
missing declaration, the active route's own value, foreign inhibition and
missing stationary state, the acknowledged writes and their frames,
`SERIAL_SOURCE` for each field, ACK loss, an unconfirmed echo and a documented
rejection with no replay, transitions refused for rejected, unsettled and read
contexts, checks refused too early, at a third route, at a wrong tuple, with a
late deadline and while one is pending, stored-inactive then active evidence,
exhausted checks, the deadline, both conflict cases, a stale reply before the
delay, the save frame, its ACK loss and rejection, backup mismatch (binding,
generation, time and serial route), missing prerequisites, the unsupported
restore and the separate clear-alarm action. The Arduino and IDF app tests run
the CLI and API: refusals, an address change 2 to 5, a too-early check, a
check at 2 (stored_inactive) and 5 (active), refusal after success, status, a
save with a configuration backup and `serial-route-change`, a baud read, a
format change stopped by `SERIAL_SOURCE`, and a lost echo that leaves the
write unknown and is never resent. The parity test compares the serial
transcript and rejects forged activation, durability, restart and step
evidence. On the x64 host `SettingsContext` is 2,904 bytes (was 2,864),
`SettingsCandidate` 68, `SerialTransition` 136, `PersistenceRequest` 216 and `Tl57SettingsResult`
2,920 (was 2,880). No firmware image was built, so App size is not measured.

Hardware: **NOT RUN**. No TL57 fixture exists. Open physical checks: when a
written address, format or baud takes effect; which route acknowledges the
write; whether a restart or save is needed; how SW1..SW5 override the stored
words; a format change, which has no switch; stored address 0 and 248..254;
save completion, duration and reply timing; the saved set, including the path
slots `0x0050..0x00DF`; durability over an owner restart; what factory restore
resets and the route after it. Remote power control does not exist; a
restart needs the owner.

Stage 11 notes. `bounded_scan` (stage 11) is the only remaining route search:
keep it separate from serial checks, which stay at two declared routes, and
never fold a scan or retry into a transition. The app's single transition and
the save's last-read backup are console conveniences; a consumer that needs
several drives or an explicit backup should hold its own `SerialTransition`
and `PersistenceRequest`. FieldCore admits 8N1 only, so formats 8N2, 8E1 and
8O1 remain consumer work.

## Stage 11 handoff

Recorded on 14 December 2026 under owner decision D23: software only, no
fixture, no COM port opened, no firmware built or flashed. The work was
uncommitted at handoff; the lead commits it and runs exact-commit CI. Stage
10 (`5a9a794`, CI pending) moved to the archive first.

Inspected: the profile inventory (`profile list`, `caps`),
[DiscoveryScan.h](../../../examples/probe_cli/DiscoveryScan.h),
[DiscoveryApp.h](../../../examples/probe_cli/DiscoveryApp.h), the console
`discover` route, LC57BK and TL57 admission in `Lc57App.h` and `Tl57App.h`,
the owner's producers and validators, the app capacities in `ProbeApp.cpp`,
the installed TL57 headers, `bench_probe.py` with `_bench_lc57.py` and
`_bench_tl57.py`, and the discovery, LC57BK scan, TL57 app and both parity
tests. The stage 02b seam and the stage 03..10 routes reach the bus through
`admitTl57Action` and `profileAdmission` with TL57 producer 2,
`Rtu::tl57Validator`, TL57-typed targets and the TL57 cache; none reuses ESS
or LC57BK state. The only missing route was the scan:
`discover profile lichuan_tl57_rs485` returned `unsupported_profile`.

FieldCore-node `10e4d6ed` was inspected read-only. `Rs485MotorModule.cpp`
uses ESS contexts only; no Lichuan profile is consumed.
`Rs485OwnerTransaction.h` keeps 21-byte TX and 192-byte RX, and
`rs485SerialFormatValid` admits 8N1 only at 9600, 19200, 38400, 57600 and
115200. Deliberate differences: the standalone app admits TL57 8N2, 8E1 and
8O1 and refuses 57600 for TL57 before TX. A consumer needs both changes and
the TL57 profile itself. FieldCore was not changed.

Implemented:

- The scan admits `LICHUAN_TL57` as one profile per scan. `Tl57DiscoveryFinding`
  keeps the prepared probe and observation in eight slots of its own. The
  request uses `App::discoveryTl57Prepared`, producer 2 and
  `Rtu::tl57Validator`. Checked outcomes go to the TL57 cache through
  `noteTl57Probe` at the address's current generation; a `past-silent`
  silence is dropped as for ESS and LC57BK.
- Tuples are 9600, 19200, 38400 or 115200 with 8N1, 8N2, 8E1 or 8O1; others
  return `invalid_tuple`, and `identity` returns `unsupported`, before TX.
- An urgent `tl57 stop` at the scan's original tuple ends the scan
  `PREEMPTED` and cancels the unsent probe, as the LC57BK and ESS stops do.
  `lc57ScanStop` became `lichuanScanStop` and serves both Lichuan profiles.
- The console prints `raw_version`, `execution` and the probe evidence, with
  `manufacturer_confirmed`, `exact_model_confirmed` and `collision_excluded`
  always `false`. TL57 evidence has no frame-error field, so `frame_error`
  is 0 and the status detail names the failed check. `caps` lists the profile
  in `scan_profiles`.
- `manufacturer lichuan` now names two scan profiles and is refused with
  `ambiguous_profile` in the firmware and in `bench_probe.py`.
- Python: `_bench_evidence.check_scan_finding` holds the shared finding check;
  LC57BK delegates to it and `_bench_tl57.check_scan_finding` adds the TL57
  word and documented exception codes 1..4. `bench_probe.py` accepts TL57
  scans, refuses TL57 identity and other tuples, and compares retained TL57
  evidence. It never resends a probe.
- The ledger marks `bounded_scan` IMPLEMENTED (stage 11, HOST) with
  `Discovery.h` `prepareProbe`/`checkProbe` and `test/tl57_scan_test.cpp`:
  37 implemented, 3 unstarted, 5 unresolved, 5 unsupported (before: 36, 4, 5,
  5). All 50 stay `hardware: NOT_TESTED`.
- CMake and `scripts/verify.py` register `tl57_scan` and `idf_tl57_scan`;
  `tl57_console_parity` takes both scan fixtures.

TL-D dispositions: TL-D01, the scan reports the raw version word only and
claims no manufacturer, model or firmware. TL-D02, the scan reads only;
addresses outside 1..247 are refused, the host tuple is restored, and a scan
is never part of a `SerialTransition`. TL-D15, exception codes stay raw.
TL-D14 does not apply (one FC03 word). Other TL-D rows are unchanged.

Tests: `tl57_scan_test` (Arduino and IDF) runs the API and CLI: a scan of 2
and 3 at 38400 with blocked console output and decoded debug, a documented
rejection and a raw version, refused TL57, LC57BK and ESS work during the
scan, empty ESS and LC57BK slots, the cache at the current generation and its
expiry on a baud change, refusals of identity, 57600, address 0 and
`manufacturer lichuan`, a 19200 8E1 scan with tuple restoration, a wrong
responder (INTERLOCK, cached as no responder), a `past-silent` scan with a
late reply after the last transaction, and a priority stop that preempts the
scan. Static checks keep LC57BK and TL57 targets and findings distinct. The
parity test compares both transcripts and rejects forged profile, word,
confirmation, identity, execution and TX evidence. Updated: the LC57BK scan,
discovery console, TL57 app and LC57BK parity tests for the ambiguous
manufacturer, and the reference test for the ledger counts.

Local results: native CMake/Ninja Release build in `build/tl57_11_native`
(WinLibs GCC) with no new warning; the only warning is the existing
`-Warray-bounds` note in `test/traffic_test.cpp`, which this stage did not
touch. `ctest` 175/175 passed. Passed: `tl57_console_parity_test.py` with
the four fixtures, `lichuan_reference_test.py` (40 tests),
`prepare_lichuan_tl57_references.py --check`, `check_repository.py`,
`generate_ess_registers.py --check`, `check_tl57_operations.py`,
`check_promptset.py`, and `verify.check_inventory` on the build's CTest
listing. Arduino and ESP-IDF firmware builds were not run; the IDF variant
compiled only in the host `idf_*` tests. Exact-commit CI is pending.

Capacity: the runner gets 32-byte TX and 72-byte RX. The largest TL57 request
the app sends is the 13-byte pair write and the largest reply the 39-byte
typed read; the scan sends 8 bytes and accepts 7. The codec's 48-word,
101-byte maximum is not reachable through the app's typed plans and fits
FieldCore's 192-byte RX. On the x64 host `DiscoveryScan` grew from 7,424 to
9,344 bytes (8 x 240-byte TL57 findings), App gained a 72-byte prepared
probe and is 1,510,064 bytes. Target sizes, stack frames and watermarks were
not measured.

Hardware: **NOT RUN**. No TL57 fixture exists. Open physical checks: scan
replies at each admitted tuple, reply timing at 115200, whether a probe at a
wrong tuple draws a reply or alarm, and behavior with several responders,
plus every earlier stage's open check.

API/CLI coverage: `requestDiscovery` with `DiscoverySettings.profile =
LICHUAN_TL57` and `discover profile lichuan_tl57_rs485` share one path;
`status` stays cached, `discover inspect` reads the retained scan, `recover`
is host recovery and `tl57 stop` the motor action. The
[CLI contract](../../cli_contract.md#tl57-discovery) and
[reference 14](../../reference/14_lichuan_tl57_rs485.md#operation-policies-for-implementation)
record the route, the model and firmware assumptions and the external-trigger
limits.

Deviations: `manufacturer lichuan` is refused instead of selecting LC57BK;
`bench_probe.py` was edited for that and for TL57 scans; a checked mismatch
or timeout in a scan is cached as no responder, as an ordinary probe is.

Stage 12 notes. Reconcile the three unstarted ledger rows (`control_word`,
`auxiliary_word`, `alarm_led`) and the unresolved and unsupported ones against
callable API and CLI. Verify the exact final commit with CI, including package
and both framework consumers; firmware images and target memory were not
built or measured here. The per-profile finding arrays could share storage,
since a scan runs one profile. Do not send TL57 frames to the COM13 ESS bench
(D23); without a TL57 fixture, record all physical work as NOT RUN.

## Stage 12 handoff

Recorded on 14 December 2026 under owner decision D23: software only, no
fixture, no COM port opened, no firmware built or flashed. The work is
based on `9cc1c77` (stage 11) and was uncommitted at handoff; the lead
commits it and runs exact-commit CI. Stage 11 moved to the archive first. The
[closeout report](../../reports/2026-12-14_tl57_12_software_closeout.md)
holds the operation matrix, reconciliation, reuse audit and fixture gates.

Inspected: the operation ledger and its checker, the ten installed TL57
headers and their sources, the console dispatch in `Tl57Console.cpp`, the
CLI contract, CMake test registration, `tl57_codec_test` (the exhaustive
`0x004E`/`0x004F` value check), the TL-USER alarm LED table (p. 23) and every
stage handoff above.

Item 1, reconciliation:

- The three NOT_STARTED rows were closed without new code: `control_word`
  UNRESOLVED (zero and combined writes need JOG-clear, latch, rearm and
  bit-priority evidence, TL-D05/TL-D06), `auxiliary_word` UNSUPPORTED at word
  level (every documented opcode has its own row; `0x0000` is documented as
  ineffective), `alarm_led` UNSUPPORTED (no serial word; TL-D10).
- Ledger: 37 implemented, 6 unresolved, 7 unsupported (before: 37, 3 not
  started, 5, 5). All 50 stay `hardware: NOT_TESTED`. 203 register rows: 176
  implemented, 26 unresolved, 1 unsupported. 76 public functions in 10 headers
  match the ledger; 36 of the 37 implemented operations have a console route
  (`wire_codec` is the raw codec).
- `check_tl57_operations.py` now refuses `NOT_STARTED`;
  `lichuan_reference_test.py` checks the new counts, the three dispositions
  and that refusal. TL-D05, TL-D06 and TL-D10 record the stage 12 decision;
  all 15 TL-D items stay OPEN.
- No API, console or behavior change. No ESS or LC57BK file changed.

Item 2: local checks below. Exact-commit CI, the package and both framework
consumers, and firmware builds belong to the lead.

Items 3-6: **NOT RUN**. No TL57 fixture exists and the COM13 ESS bench is
not one (D23). The fixture questions are mapped to their gates in the report.

Local results: native CMake/Ninja Release build in `build/tl57_12_native`
(WinLibs GCC 15.1.0, CI configure options) with no new warning; the only
warning is the existing `-Warray-bounds` note in `test/traffic_test.cpp`.
`ctest` 175/175 passed. Passed: `tl57_console_parity_test.py` with the four
fixtures, `lichuan_reference_test.py` (40 tests), `check_tl57_operations.py`,
`prepare_lichuan_tl57_references.py --check`, `check_repository.py`,
`check_promptset.py`, `generate_ess_registers.py --check` and
`verify.check_inventory` on the CTest listing. Not run: `verify.py` package
and consumer builds, Arduino and ESP-IDF firmware builds, remote CI. No code
changed, so the firmware images are those of `9cc1c77`.

Minor open items (backlog): the local `failure()` helper in five sources and
the similar step builds in position, homing and settings; the scan's
per-profile finding arrays could share storage; the ledger's top-level
`evidence_status` reads `NOT_IMPLEMENTED` as the research default; the
`tl57 velocity` alias of `tl57 jog` has no console test case of its own.

Deviations: no refactor; the checker refuses `NOT_STARTED`; prompt 12 stays
active for its physical items, with a status line, and its question count
now points to the reference's 20 questions; stale TL57 status in the top
README, `docs/README.md`, the prompt index, the archive index and the
reference 14 header was updated.

Minor items, 15 December 2026 (no behavior change): one `Detail::failure` in
`Binding.h` replaces the five local helpers; position, homing and settings use
the TL57-local `StepFrame.h` for step builds and reply checks; the ledger's
top-level `evidence_status` is removed and the checker refuses it
(`lichuan_reference_test.py`, 41 tests); `velocityAlias` in `tl57_app_test.cpp`
checks the common request of `tl57 velocity` and the shared refusals. The
scan's finding arrays stay separate: a shared union needs manual lifetime
handling and is not simpler. The top README profile table now lists ESS-RS,
LC57BK and TL57 with their hardware state.
