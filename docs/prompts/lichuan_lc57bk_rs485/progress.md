# LC57BK-R / RC RS485 progress

| Stage | Software | Physical evidence | Handoff |
| --- | --- | --- | --- |
| 01 | SOFTWARE COMPLETE | NOT RUN | Source and operation inventory, access policy and verification |
| 02 | SOFTWARE COMPLETE | NOT RUN | [Checked codecs, register catalogue and package evidence](#stage-02-handoff) |
| 02b | SOFTWARE COMPLETE | LC hardware NOT RUN | [Owner-backed probe and both firmware frontends](#stage-02b-handoff) |
| 03 | SOFTWARE COMPLETE | NOT RUN | [Typed reads, variant and fixture declarations](#stage-03-handoff) |
| 04 | SOFTWARE COMPLETE | NOT RUN | [Explicit actions, reset and stop outcomes](#stage-04-handoff) |
| 05 | SOFTWARE COMPLETE | NOT RUN | [Finite segment staging and qualified common targets](#stage-05-handoff) |
| 06 | SOFTWARE COMPLETE | NOT RUN | [Bounded JOG, velocity, stop and pause](#stage-06-handoff) |
| 07 | SOFTWARE COMPLETE | NOT RUN | [Stored segments, bounded speed and settings context](#stage-07-handoff) |
| 08 | SOFTWARE COMPLETE | NOT RUN | [Native homing and coordinate invalidation](#stage-08-handoff) |
| 09a | SOFTWARE COMPLETE | NOT RUN | [Motor/current settings and encoder calibration](#stage-09a-handoff) |
| 09b | SOFTWARE COMPLETE | NOT RUN | [Gains, filters and arrival settings](#stage-09b-handoff) |
| 09c | SOFTWARE COMPLETE | NOT RUN | [Terminal assignments, polarity and I/O](#stage-09c-handoff) |
| 09d | SOFTWARE COMPLETE | NOT RUN | [Protection, braking and timing](#stage-09d-handoff) |
| 10 | SOFTWARE COMPLETE | NOT RUN | [Qualified address change and acknowledged save and restore](#stage-10-handoff) |
| 11 | SOFTWARE COMPLETE | NOT RUN | [Mixed-profile ownership, scanning and console integration](#stage-11-handoff) |
| 12A | NOT STARTED | NOT RUN | Fixture-specific first contact, Q1–Q12 |
| 12B | SOFTWARE COMPLETE (software closeout) | NOT RUN | [Software closeout without hardware](#stage-12b-software-closeout-handoff-2026-12-14); physical items open |

## Stage 01 handoff, 2026-12-01

Reviewed the LC-USER physical parameter, operation and protocol pages 6–19,
including the homing diagrams, against LC-OP pp3–7 and the retained product
page. Offline verification found three preserved sources, 127 distinct register
rows, 21 example frames (20 valid and one malformed) and eight listing variants.
The ledger groups the native features into 75 named entries. Each entry inherits
separate implementation, protocol-test and hardware states.
All 127 table default cells are blank. Use wire addresses when the narrative PA
labels disagree. The eight segment records each have seven documented words at
stride eight. The unused eighth word stays outside both read and write plans.
The [source review](../../reference/13_lichuan_lc57bk_rs485.md) gives the page
references and the [operations ledger](../../reference/lichuan_lc57bk_rs485_operations.json)
keeps LC-D01 through LC-D19 open alongside the affected capabilities.

The stage 01 host checks passed for the preserved bundle
(`prepare_lichuan_references.py --check`), named operations
(`check_lc57_operations.py`), generated access table
(`generate_lc57_registers.py --check`), inventory regressions
(`test/lc57_inventory_test.py`) and local documentation links
(`check_repository.py --section docs`).
An independent host comparison exercised the compiled FC03 and FC10 access
functions at every 16-bit start address for counts 0–19. All 1,310,720
start/count pairs matched the separately enumerated source-policy windows.

The candidate is LC57BK-RC-102N300 from the selected 3.0 Nm listing. The
listing records R (open-loop) and RC (closed-loop) versions of 56N100, 82N220,
102N300 and 112N350. The product page's 82N230 designation remains separate.
The listing screenshots are unavailable for fresh inspection. LC-USER filename
V1.1 (20250517) has a blank internal revision table. LC-OP gives no revision.
No delivered nameplate, firmware, encoder resolution or exact LC fixture has
been observed. The 1000 PPR, 4096 lines/16384 pulses and 16384 PPR statements
remain distinct from the configurable command subdivision.

### Stage 02 wire policy

Use the reviewed [FC03 windows and reply bounds](../../reference/13_lichuan_lc57bk_rs485.md#reviewed-wire-policy)
and the ledger-generated private access table. The first codec uses host
unicast addresses 1–247. PA_054 prints 1–255 for its stored setting. Accept
only complete pairs within a reviewed read window. The longest admitted read
is 18 words (41 reply bytes). Only `0x0312/2` has a printed read frame.
Device-wide maxima and atomic snapshots remain unknown.

Ordinary FC06 permits only listed scalar settings. Exclude pair halves,
undocumented addresses and Position N setup at `0x2403..0x2408`. Keep PA_008,
control `0x2402`, save `0x03F0` and restore `0x03F1` on explicit action paths.
Treat the stored address `0x0036` as commissioning. LC-OP mentions PA_049
without a wire address or value map. The hole at `0x0031` stays closed.
Neither DI nor DO has a documented no-function code. The alarm-reset sequence
writes PA_008 first to zero, then one. Enable/release/input precedence is open.

The four literal FC10 windows are `0x2600/6`, `0x2601/2`, `0x2409/3` and
`0x240C/7`. Across all 27 admitted FC10 windows, 23 are table-derived.
Section 6.3 and the table also support a six- or seven-word segment
record at `0x2600+8k`, its two-word target at `0x2601+8k` (k = 0..7), and
the homing-position pair at `0x240D/2`. Maximum planned TX is 23 bytes.
Transmit high byte first within each word and low word first within a position
pair. Keep the 13-byte pair fixture despite p18's CRC byte labels. Reject the
printed exception `01 06 04 10 00`. The high-bit example `01 86 04 43 A3`
is derived. Only checked exception codes 02, 03 and 04 establish rejection.
Keep other checked codes raw with execution unknown.

### Status, motion and identity gates

- **02b/03.** Reserve `Manufacturer::LICHUAN` and `DriveProfile::LICHUAN_LC57BK`
  for the real probe. FC03 `0x0010/1` can establish responsiveness only.
  Manufacturer, model and firmware have no identifying read. Stage 03 starts
  with raw reads of `0x2401` and `0x2403`. Bind `statusWordQualified` (default
  false) to target, serial tuple and configuration generation. Require the
  ordinary set/clear route and invalidate on rebinding or relevant changes.
  Use the working `0x2401` bit interpretation only with that evidence. The
  competing RW Position N mode at `0x2403` remains independently write-guarded.
  Keep commanded `0x0312/2` and feedback `0x0314/2` separate. R has no encoder
  observation. RC needs qualified hardware, loop mode and scale for measured
  position. Stationary admission also needs its own generation-bound fact.
- **05.** A native acknowledged-command request may stage the caller's named
  finite segment, clear control, then start with `0x10+k` after quiescence and
  input admission. It exposes missing readiness/alarm/completion evidence.
  Common requests need the applicable scales, origin and relative basis before
  any writes. Check the prepared native value for unsupported negatives. A
  logical absolute target may map through its origin to a nonnegative value.
  With qualified status, require Bit1/Bit5 clear and Bit2 set, plus a new
  post-ACK Bit2 clear-to-set observation or a qualified endpoint match. The
  edge alone records drive completion with endpoint unverified. Common target
  arrival requires qualified endpoint comparison and status evidence. Reject
  an unavailable guarantee before staging. Preserve unknown trigger execution.
- **08.** Home uses `0x240C/7`, then `0x2402=0x20`. Read timeout, power-on
  home, protection mask and applicable input facts first. Use native
  acknowledged-only results while status interpretation is unqualified.
  Qualified home observation requires a new post-trigger Bit3 low-to-high
  transition with no alarm. Methods 4–15 need their particular switch inputs.
  Methods 16–19 require qualified index hardware. Methods 6/7/10/11/14/15/18/19
  add post-home travel with a separate completion witness. Bit3 supplies
  neither final coordinate nor a host origin. `0x21` set-present-zero is a
  separate stationary action. Uncertain staging or start never triggers replay.

### Integration boundaries checked

At library base `c854863`, common discovery and its public enums expose ESS
only. Common axis preparation works on explicit units, reference and generation.
Private `src/rtu/Frame.h` provides word/CRC/buffer helpers. The application
owner accepts profile validators and separate dispatch deadlines. Its
`SequenceId` correlates requests for a producer. `ProbeApp.cpp::axisReserved`
enforces address-specific operation ownership in the application, which also
installs the ESS validator. The application supplies 32 TX/64 RX bytes within
the runner's 256-byte frame bound. Check each later operation's caller-owned
buffer. Use `MotorControlRS::Lichuan_LC57BK_RS485`
under `profiles/lichuan_lc57bk_rs485/` in the same package. Stage 01 adds no
public API, command, dispatch entry or drive operation.

Core CMake and native ESP-IDF share an explicit source list. Source/installed
consumers exercise C++11/C++17, standalone headers and a codec-only executable.
PlatformIO exports core paths without vendor documents. Stage 02 must register
the LC codec sources, extend codec-only consumer/symbol checks and scope ESS
coverage to ESS/common headers as its first LC public header lands.

FieldCore-node `b5ab02a9` was inspected read-only. A diff from the preparation
review at `c40ea834` showed identical motor module and owner transaction sources.
Its `Rs485MotorModule` uses ESS contexts, finite move evidence freshness and
zero motor retries.
`Rs485OwnerTransaction.h` provides 21 TX/192 RX bytes and admits 8N1 at
9600/19200/38400/57600/115200. It cannot carry the 23-byte LC homing request
or select the documented 4800 baud option. Those remain consumer integration
gaps. Hardware NOT RUN. The ESS bench supplies no LC qualification.

### Verification record

The [policy commit](https://github.com/janhavelka/MotorControl-RS/commit/108b4385d5681a314fda214c572b026d2cf3f000)
adds the operations ledger, checker, generator and private `Access.h`.
CMake registers the generated-file check, operation inventory, Python failure
tests and C++11 access test. The quick verifier checks the registration commands.

Local quick verification passed all 128 CTest suites and both source and
installed package consumers, including the codec-only symbol checks. The core
source ZIP contains the private LC access header. The manuals and descriptive
ledger remain in the repository. Stage 02 owns the first callable LC codec and
its own source/installed link tests.

The policy commit passed native GCC, native Clang, full Arduino and full
ESP-IDF 5.5.5 verification. The job summaries retain the test and build logs.
[CI run 46695085179](https://github.com/janhavelka/MotorControl-RS/actions/runs/46695085179).

## Stage 02 handoff

The C++11 [codec](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/Codec.h)
builds FC03, FC06 and FC10 requests and checks complete replies in caller-owned
storage. FC03 uses the requested start and count. FC06 takes an explicit
setting, action or commissioning kind. FC10 takes the original words, start
and count, including when checking its echo. The separate [register catalogue](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/Registers.h)
describes the 127 transcribed words in address order.

The largest request is the 23-byte homing setup. The longest reviewed FC03
reply is 41 bytes. In FC10 target pairs the low word comes first and the high
word is limited to 0x7FFF. Reads retain all raw bits. A checked exception
retains its raw code. Only 02, 03 and 04 establish device rejection. A write
echo supplies no evidence of completion or persistence.

The [shared RTU change](https://github.com/janhavelka/MotorControl-RS/commit/23db1d1323df2f540b364d5b1a804169e840ff8f)
preserves ESS error precedence and numeric diagnostics. The [LC codec commit](https://github.com/janhavelka/MotorControl-RS/commit/1bbdae0f5ad0a7672290429136025cdfd6ba9424)
adds the checked API and its source and installed package consumers. Its tests
exercise all 21 published frames, including rejection of the malformed p19
example. They check all 256 exception bytes and exercise partial pairs,
reserved gaps, bad echoes, overlapping buffers and unchanged outputs.

Stage 02b owns the binding, owner validator, discovery entry and CLI probe.
It must retain the FC06 kind and original FC10 payload. The current FieldCore
motor adapter at `b5ab02a9` uses ESS and has a 21-byte TX limit. Its 192-byte
RX capacity covers the LC reply bound. No FieldCore code changed.
LC-D01..LC-D19 stay open. Position N writes remain guarded, and the status
address, model, encoder, readiness and physical completion remain unqualified.
Hardware NOT RUN.

On 2026-12-01 local quick verification passed all 130 CTest suites and both sets of package
consumers. Public headers compiled alone under C++11 and C++17. The C++17
consumers ran with RTTI disabled. The symbol and string checks found both
codecs and neither descriptive catalogue in each codec-only executable.
The [shared-envelope run](https://github.com/janhavelka/MotorControl-RS/actions/runs/46700447673)
and [codec implementation run](https://github.com/janhavelka/MotorControl-RS/actions/runs/46701434063)
both passed native GCC, native Clang, full Arduino and full ESP-IDF 5.5.5.

## Stage 02b handoff

The [inventory and validator commit](https://github.com/janhavelka/MotorControl-RS/commit/2942984)
adds the LC57BK candidate and guards both concrete probe overloads. The installed
probe reads one subdivision word with FC03 at 0x0010. Its normal reply retains
the raw word. Its checked exceptions retain the raw code. Codes 02/03/04
establish rejection, while 05/FF retain unknown execution. FC10 validation
uses the original transmitted words, including when checking the reply.
The admitted wire bounds remain 23 bytes TX and 41 bytes RX.

The [application API](../../../examples/probe_cli/ProbeApp.h) inspects the active
binding, submits a probe and copies terminal results. Programmatic users
acknowledge delivery and explicitly release the operation. Two LC records share
the owner with ESS through a separate producer. Target reservations cover both
families on the active bus. Each record retains its binding and serial tuple.
Both firmware frontends accept `@ID lc57 probe [address]`. Host configuration
must already match the caller-declared 9600/19200/38400 8N1 tuple. No device
communication settings change. The ESS turnaround measurement applies only
to the recorded ESS tuple.

FieldCore `b5ab02a9` still binds its RodTester motor module to ESS. Its owner
uses 21 TX bytes, 192 RX bytes and 8N1 at 9600/19200/38400/57600/115200.
It would need a separate LC route and larger TX storage for the 23-byte
homing request. FieldCore remained read-only.

LC-D01..LC-D19 retain their stage 01 dispositions. Stage 03 owns typed reads
and variant/status declarations. Stage 04 owns named stop policies. Stage 11
owns LC scan scheduling. A compiled candidate and a checked reply supply no
model, firmware, readiness, scale or release qualification. LC hardware NOT RUN.

### Controller memory and ESS regression

Compared Arduino `bench_s3_load_timer` at stage 02 (`9f9b8d3`) and the
[application integration](https://github.com/janhavelka/MotorControl-RS/commit/d604d1c8925f7c4322d90bd698c6f78aae62000b).
The target compiler measured object sizes using each image's compilation
flags. COM13, ESP32-S3 USB serial `3C:0F:02:CD:6B:98`, reported runtime
watermarks through the ordinary `memory` command following the same
version, status and ESS address-1 probe sequence.

| Bytes | Stage 02 | Stage 02b |
| --- | ---: | ---: |
| Target application object in PSRAM | 1,329,584 | 1,331,504 |
| Target ESS operation record | 10,480 | 10,480 |
| Target owner object | 160 | 168 |
| Target LC record (two slots) | 0 slots | 296 per slot |
| Linked static RAM | 29,676 | 29,676 |
| Linked flash | 822,246 | 842,218 |
| Minimum free internal heap | 331,872 | 331,872 |
| Minimum free PSRAM | 7,042,604 | 7,042,604 |
| Owner task stack watermark before / after the probe | 11,908 / 11,892 | 11,828 / 11,828 |

The 72-byte target operation header fits inside each listed record. The
64-bit Windows fake-host application changed from 1,450,200 to 1,453,528
bytes and its ESS record from 12,120 to 12,128. The four ordinary pending
slots and reserved urgent capacity remain available to the shared scheduler.
The owner has two producer slots and two additional ordinary result slots.

Baseline and candidate firmware SHA-256 values were respectively
`6F7B7A8D094602186949285E9C57D73DAA3501C8DA7DE3C7046541F1C4380D3F`
and `9161938C3E5CAFA91C70B98E5249A9064307B5C422F73A5C373DD35358E89772`.
Both images sent ESS `01 03 00 00 00 01 84 0A` at 115200 8N1 and received
`01 03 02 4E EA 0C 6B`. The candidate reported 5,951 us transaction duration,
36 us between its closure bounds and 46 us maximum RX uncertainty. The local
candidate inventory reported no bus traffic. Fresh checks before each flash
and after the final run found all three ESS drives stopped, alarm-free and at
zero speed. Fixture outputs were off and both relay ON deltas were zero.
No motor setting changed. The candidate image remains on the controller.
These watermarks cover boot and the checked ESS query. Successful LC wire
exchanges were exercised on the fake port only.

### Integration verification

The Windows quick verifier passed all 135 CTest suites, both source and
installed consumer suites, and both codec-only symbol checks. Arduino and
ESP-IDF application fixtures fed 40 records apiece to the production bench
client. Checked 04 retained rejection and 05/FF retained unknown execution.
Tests also covered a silent wire deadline, stale completion after rebind,
cross-profile group reservations, urgent stop under queue pressure, passive
result copies and record reuse under blocked console output. Passive debug
fixtures cover the 23-byte FC10 request and the 41-byte FC03 reply.

The [inventory/validator run](https://github.com/janhavelka/MotorControl-RS/actions/runs/46719195959)
passed native GCC, Clang and Arduino. IDF rejected the missing switch case
for the new checked-exception outcome. The application formatter now handles
that case. The [integration run](https://github.com/janhavelka/MotorControl-RS/actions/runs/46721951633)
passed native GCC, Clang, all four Arduino environments and ESP-IDF 5.5.5
S3/S2 builds. Source, installed and firmware verification used the stage
sources independently of concurrent work on later LC operations.

The [priority and measurement follow-up](https://github.com/janhavelka/MotorControl-RS/commit/8618f493199d96df3729ddbfbad35113fb4c5cfc)
also passed native GCC, Clang, Arduino and ESP-IDF on its
[exact-commit CI run](https://github.com/janhavelka/MotorControl-RS/actions/runs/46724734423).

## Stage 03 handoff

The [installed core](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/Reads.h)
and [owner-backed application](../../../examples/probe_cli/ProbeApp.h) now read
configuration, state, stored segment, JOG and homing parameter blocks. The
five-step configuration plan reads `0x0008/1`, `0x0010/8`, `0x001E/11`,
`0x0300/1` and `0x2413/2`. The eight-step state plan keeps disjoint blocks
separate. It reads both position pairs in `0x0312/4` and emits separate raw
low/high values. Typed publication requires completion of the full plan with
checked, attributed, on-time frames. Cancelling leaves local evidence and
settles any current transaction. The 27-byte maximum typed reply applies to
these plans. The codec still admits the reviewed 41-byte frame.

Use [the LC commands](../../cli_contract.md#lc57bk-reads-and-fixture-facts)
or the matching application API. Both console frontends use the same context
and validator. The operation ledger records typed read subsets separately
from settings writes. LC status uses working address `0x2401`. Unqualified
state publishes both raw status words without interpreted flags. A caller
declaration enables bit interpretation for the specific target, tuple and
configuration generation. The completion predicates need new post-ACK
evidence. The Position N setup and start remain guarded.

LC-D01, D02, D06, D08, D09, D15, D16 and D17 remain open. The reads preserve
unknown bits and words, including the protection mask and disputed status
candidate. Only declared RC in closed loop selects feedback as an encoder
candidate. R excludes index methods 16–19. No signed or scaled native
position, wire-level alarm cause, terminal electrical state or physical standstill
is established. The preserved tables label segment speed in rpm and JOG and
homing ramp examples in ms. The segment ramp, delay and stop-time words
remain raw. Unavailable identity and LC scan routes refuse before transmission.

The selected FieldCore reference at `b5ab02a9` keeps its own ESS-only motor
module, owner, 21-byte TX, 192-byte RX and 8N1 serial support. The LC core
needs no FieldCore types. A future LC consumer there needs a profile-specific
validator and LC admission, tuple, declaration and evidence handling.

The Windows fake-port application uses 1,457,032 bytes, up from 1,453,528.
Each of the two LC records uses 1,432 bytes, including a 1,080-byte read
context. The ESS record uses 12,128 bytes. These measurements came from
the native debug build. Controller heap and stack watermarks for this stage
remain unmeasured.

Nine focused CTest suites and the Windows quick verifier passed. Quick
verification passed all 136 CTest suites, both source and installed consumers,
and both codec-only symbol checks.

The focused checks cover exact read plans, frame retention, generation
correlation, cancellation, deadlines, qualified status, ambiguous responders,
read capability metadata and API/CLI parity. The existing ESS discovery tests
check unchanged wire vectors. The verification record below tracks the pushed
implementation. Hardware **NOT RUN**. No 12A read result was available.
Stage 04 may use raw enable/reset settings and caller stationary evidence.
Physical stop observation and machine admission still need fixture evidence.

The [implementation commit](https://github.com/janhavelka/MotorControl-RS/commit/5e0b0267fee296965bffa99e387b0fcc388febe7)
passed its [exact-commit CI run](https://github.com/janhavelka/MotorControl-RS/actions/runs/46730841530)
on 2026-12-01. Native GCC and Clang, all four Arduino environments and the
ESP-IDF 5.5.5 S3/S2 firmware builds completed successfully.

## Stage 04 handoff

The [LC action API](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/Actions.h)
and [standalone routes](../../cli_contract.md#lc57bk-actions) implement
`PROFILE_EMERGENCY` at `0x2402=0x40`, ordered alarm reset, and explicit
device position zero at `0x2402=0x21`. LC-USER physical pages 6, 8, 11 and 16
and LC-OP page 6 supply the command and setting evidence. The reset reads
`0x0008` and `0x001E` before writing. It requires explicit acceptance to
change default enable from 0 to 1. An attributed write echo is an acknowledgement.
A partial reset retains each write, and a checked `0x2401` sample after both
writes can report a current alarm under a matching fixture declaration.

The application admits urgent stops through the existing owner and reserves
two LC stop records and console correlations. Each admitted ordinary action
holds stop capacity for its endpoint. Priority admission suppresses queued
continuation and retains the in-flight evidence and both operation IDs. A
faulted bus can leave a stop unsent. A possible write is never replayed.
A possible position-zero effect advances the affected coordinate generation
and revokes the earlier host facts. Its admission requires current stationary
evidence. The result retains the pre- and post-action generations.

LC-D02 still gates the working status address. LC-D07 leaves observed stop,
device-queue effects, physical ramp behavior and the `0x00` JOG stop path
unqualified or deferred. LC-D11 leaves immediate enable/release behavior,
reset dependency on PA_030, holding-torque effects and terminal precedence
open. Pause and resume stay outside this stage. ESS explicitly rejects both
appended profile stop policies. The named ledger keeps unsupported operations
and physical evidence visible.

FieldCore `b5ab02a9` retains its independent ESS owner and module. It would
need LC reset sequencing, write provenance, urgent scheduling and coordinate
invalidation in its own consumer. The core uses no FieldCore types.

The Windows fake-port application uses 1,465,360 bytes, up from 1,457,032.
Each LC record uses 2,032 bytes and includes a 584-byte action context.
The ESS record uses 12,128 bytes. These measurements came from the native
debug build. Controller heap and stack watermarks remain unmeasured.

Fourteen focused suites passed, including Arduino and ESP-IDF fake-port
cases for queued, in-flight and waiting interruption, lost replies, blocked
console output and two-axis stop capacity. The Windows quick verifier passed
all 137 CTest suites, source and installed consumers, and codec-only symbol
checks.

The [implementation commit](https://github.com/janhavelka/MotorControl-RS/commit/27396cd204e1cbd771d7113c0b6bd994244914c8)
passed its [exact-commit CI run](https://github.com/janhavelka/MotorControl-RS/actions/runs/46740641015)
on 2026-12-01. Native GCC and Clang, all four Arduino environments and the
ESP-IDF 5.5.5 S3/S2 firmware builds completed successfully.

Hardware **NOT RUN**. Stage 05 can use the explicit LC priority stop and
coordinate invalidation. It still needs its segment, scale, stationary and
completion prerequisites.

## Stage 05 handoff

The [position API](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/Position.h)
and [standalone routes](../../cli_contract.md#lc57bk-finite-positioning) stage and
start one named segment. The path uses the six-word FC10 record, the existing
seven-word FC03 window for readback, and explicit clear and start writes at
`0x2402`. LC-USER physical pages 9–12 and 16–18 and LC-OP pages 5–6 establish
the wire layout and sequence. The chosen slot stays overwritten in the
live parameter set. The delay is retained and automatic jumps are disabled.
There is no save or restoration step.

The native route uses unsigned target words and can return a checked
acknowledgement with completion unobserved, even when status is unqualified.
The common route uses the shared exact position arithmetic with explicit
units, limits and origins where applicable. It matches caller-qualified
scale and basis facts to the current binding and checks the raw command
subdivision separately. Native drive completion uses new post-ACK status.
Common arrival requires the applicable endpoint comparison. LC-D01, LC-D02,
LC-D04, LC-D09 and LC-D16 remain open for other fixtures or interpretations.
LC-D03 remains a source-label discrepancy. LC-D07 leaves busy starts,
pause/resume and the physical ramp response open. LC-D17 still requires
caller evidence for the actual input installation and inhibition.

The shared owner preserves separate setup, clear and start dispositions.
Priority stop settles an in-flight exchange, suppresses continuation and
retains a separately correlated stop result. A lost trigger reply leaves its
execution unknown. Cancellation discards local continuation and sends no
stop. Position N, automatic cycling, negative wire encodings and alternate
setup policies fail before writes.

On the Xtensa target ABI the standalone app adds two 1296-byte retained
position slots and a pointer plus alignment in each of four LC records,
for 2624 bytes of application PSRAM storage. ESS records and urgent LC stop
records carry no position context. The S3 load-timer ELF reports 1,344,736
bytes for the application object and 10,480 bytes per ESS record. Runtime
heap and stack watermarks remain unmeasured.

Seventeen focused host suites passed. They cover exact conversion and range
checks, all eight segment write plans, immutable evidence, stale completion,
partial writes, lost trigger replies, local cancel and two-axis priority stop.
Both fake-port frontends exercise the native and common CLI paths. The
installed consumers compile the public position API.

Windows quick verification passed all 138 CTest suites, both source and
installed consumers and both codec-only symbol checks. All four local Arduino
builds passed. Native ESP-IDF firmware was built in CI with the pinned 5.5.5 SDK.

The [implementation commit](https://github.com/janhavelka/MotorControl-RS/commit/f7bd2471735aa120114856d4b6bea5d8aee0624c)
passed native GCC and Clang, all four Arduino environments, and the ESP-IDF
5.5.5 S3/S2 targets in [exact-commit CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46751324087/attempts/2).
The first Arduino attempt stopped on HTTP 500 while fetching the pinned
Xtensa toolchain. Rerunning that job passed.

FieldCore `b5ab02a9` currently admits only the ESS finite-motion sequence
through its device module and its own owner. It shares the coordinate vocabulary
and arithmetic with LC57BK. Using LC57BK there would require its separate segment
sequence, fixture declarations and status/endpoint observation policy.

Hardware **NOT RUN**. No applicable 12A result is available. Stage 06 can
reuse the LC owner and guarded, correlated explicit stop path. JOG stop,
pause and position/velocity unit relationships still need their own evidence.

## Stage 06 handoff

The [velocity API](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/Velocity.h)
and [standalone JOG routes](../../cli_contract.md#lc57bk-bounded-jog-and-pause)
stage and read back `0x2409/3`, send one `0x38` or `0x58` trigger, then
service the timed `0x00` stop. LC-USER physical pages 8, 11 and 16 and
LC-OP page 5 establish these frames. The native speed word stays raw.
The common path uses exact shared unit factors and a separately qualified
words-per-motor-rpm ratio. It rounds once in wire-word space and checks the
error in rpm. The explicit ramp words are milliseconds. Their reference
speed and physical acceleration remain unresolved.

Duration starts at admission and includes setup. The shared owner settles an
in-flight exchange, gives the stop priority and preserves the original
dispatch and wire deadlines. Only a wholly unsent stop can continue after
one recovery. The result retains setup, start and stop execution separately
and keeps the first run failure. Method and transport uncertainty stay
visible when the stop reply is lost. No request is automatically replayed.
A checked stop reply acknowledges the command. No physical rest is reported.
The owner blocks another motion on the affected endpoint while an outstanding
stop obligation is unsettled. Local cancellation can leave that obligation active.

The [action API](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/Actions.h)
adds a distinct `0x80` pause. The standalone route requires an owned finite
position trigger and keeps the original motion evidence and separate
emergency-stop obligation. Timed JOG pause stays guarded because the normal
stop interaction after pause is unresolved. The current source establishes no
resume, device watchdog, live speed update, or queue-discard guarantee.
LC-D07, LC-D16 and LC-D17 remain open. LC-D02 still gates the interpretation
of Bit4 as a speed-reached level and gives no measured speed or rest claim.

The S3 load-timer ELF puts the standalone application at 1,346,552 bytes,
an increase of 1,816 bytes. The two ordinary JOG results use 872 bytes each.
The ESS record stays at 10,480 bytes. Urgent LC records carry no JOG context.
Runtime heap and stack watermarks remain unmeasured.

Twenty-one focused suites passed. They cover exact conversion, wire plans,
partial writes, lost start, poll and stop replies, expiry while a poll is
queued or in flight, zero-byte recovery and retained pause/stop results.
The Arduino and ESP-IDF fake ports exercise the ordinary routes. The
installed consumers compile the public velocity API.

Windows quick verification passed all 139 CTest suites, both source and
installed consumers and both codec-only symbol checks. All four local Arduino
builds passed.

The [implementation commit](https://github.com/janhavelka/MotorControl-RS/commit/d45f434f9e6e999695e7bdb6826e62dd371d450e)
passed native GCC and Clang, all four Arduino environments, and the ESP-IDF
5.5.5 S3/S2 targets in [exact-commit CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46827599786).

FieldCore `b5ab02a9` retains its independent ESS module and bus owner.
The LC sequence shares exact motor-unit arithmetic and owner concepts with
existing code. Adding LC to FieldCore would require its own timed stop
reservation, native profile and qualification in that consumer.

Hardware **NOT RUN**. No Lichuan fixture evidence was available.
Stage 07 can reuse the owner and closure evidence. Segment-speed triggers
still need their own stored-record preparation and stop semantics.


## Stage 07 handoff

The [segment candidates](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/Segments.h)
and [settings sequence](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/Settings.h)
cover eight records, seven words each, and trigger/selector assignment on
DI1?DI4. The sequence retains prior words, a validated candidate, checked
write disposition and a separate readback. It requires stationary evidence
and independent trigger inhibition. A possibly applied write revokes the
previous configuration declarations. There is no implicit start or save.

The [position sequence](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/Position.h)
adds a stored-read branch before the stage 05 clear/start. Observed completion
still needs qualified fresh Bit2 evidence and is independent of the stored
delay. The axis remains reserved after an acknowledged-only or uncertain
start with unobserved completion. The [velocity sequence](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/Velocity.h)
uses the selected stored RPM and sends the mode-specific start with the
existing timed owner and `0x40` expiry stop. The original run expiry also
bounds admission and trigger wire exchanges. The lost-start regression
showed that a short stop-dispatch window could expire while the old
wire deadline still allowed response settlement and recovery. The run now
settles its trigger by expiry, retains unknown execution without replay, and
uses the original stop window for recovery and priority stop. The fixtures
exercise lost start, poll and stop replies. Observed standstill is guarded.

The [source review](../../reference/13_lichuan_lc57bk_rs485.md#reviewed-procedures-and-completion-policy)
records the indexed wire derivation and PA label drift. LC-D02, LC-D03,
LC-D04, LC-D07, LC-D08, LC-D09, LC-D16 and LC-D17 keep their unresolved
status, label, sign, sequencing, I/O, readiness, units and stop details.
The named operation ledger retains automatic paths and physical input edges
as unimplemented. Position N and other DI assignments remain outside stage 07.
[API and CLI parity](../../cli_contract.md#lc57bk-stored-segments) uses the
same production owner on both firmware frontends.

FieldCore `b5ab02a9` remains read-only. Its RodTester still uses ESS and has
a 21-byte TX limit. The seven-word FC10 request needs 23 bytes.
Hardware **NOT RUN** because a Lichuan fixture has not been established.
Later homing and settings stages can reuse the settings sequence and its
23-byte request storage.

### Stage 07 verification, 2026-12-02

The [segment implementation](https://github.com/janhavelka/MotorControl-RS/commit/d1d0a82f62b9ad0dc2386ab5925f7a9f9e8283f1)
passed focused sequence, codec, access, owner and console checks. The first
CI run stopped at the coverage and verifier self-tests because their fixtures
still listed the stage 06 coverage and frontend matrix. The
[fixture correction](https://github.com/janhavelka/MotorControl-RS/commit/fd780035815193312b128ea01ae96600b4307141)
keeps the existing checks and adds the stage 07 dispositions and fixtures.

Windows quick verification passed all 143 suites, both source and installed
consumer suites, and both codec-only symbol checks. All four local Arduino
environments built. A local ESP-IDF firmware build was not run.
[Exact-commit CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46837694614)
on the fixture correction passed native GCC, native Clang, all four Arduino
environments, and pinned ESP-IDF 5.5.5 S3/S2 targets.


## Stage 08 handoff

The [native home API](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/Homing.h)
and [owner-backed console](../../cli_contract.md#lc57bk-native-homing) read
and stage all seven words through the stage 07 settings context. The
23-byte FC10 fixture matches both manuals. The [method table](../../reference/13_lichuan_lc57bk_rs485.md#lc57bk-homing-methods)
preserves the PA_068/PA_069 drift and separates switch, combined and low-speed
index searches. Applicable DI assignments, polarity and raw levels are
checked alongside timeout, power-on home and protection. The owner leaves
protection and limits configured as read.

An explicit start uses `0x20`. The acknowledged route holds the stop
obligation. A qualified fresh Bit3 low-to-high cycle reports detection only.
The eight travel variants retain stop ownership after detection.
A lost trigger reply preserves unknown execution and the same stop obligation
without replay. Home start or failure revokes position confidence. The
stationary `0x21` operation remains independent and changes the coordinate
generation without establishing a mechanical datum.

LC-D01, LC-D02, LC-D03, LC-D04, LC-D07 and LC-D16?LC-D19 remain open where
they govern identity, status, labels, sign, rearm, units, inputs, fault policy
and final travel. Negative position encoding, calibrated home targets,
post-home travel completion and physical origin establishment remain guarded.
The owner executes no restart, automatic power-on home policy change or
settings save.

FieldCore `b5ab02a9` remains read-only. Its ESS RodTester owner has a 21-byte
TX limit. This profile requires all 23 bytes for homing setup.
Both fake firmware frontends exercise the production owner, including method
admission, fresh detection after more than 64 polls, partial staging, stop
interruption and invalidated coordinates. Hardware **NOT RUN** because the
actual Lichuan drive, encoder and switch fixture have yet to be established.
Stage 09 can reuse the settings context for its separate field groups.

### Stage 08 verification, 2026-12-02

The [homing implementation](https://github.com/janhavelka/MotorControl-RS/commit/90a5efe90087ec61091236a815a69cd748db2a3b)
passed 15 focused homing, read, codec, action, settings, owner and console
checks. Windows quick verification passed all 145 suites, the source and
installed consumers, and the codec-only symbol checks.

[Exact-commit CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46842265481)
passed native GCC and Clang, all four Arduino environments, and the pinned
ESP-IDF 5.5.5 S3/S2 targets. The duplicate local Arduino sweep was stopped
after its remote check passed. A local ESP-IDF firmware build was not run.


## Stage 09a handoff

The [LC57BK native setting descriptors](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/NativeSettings.h)
cover nine LC-USER p6 words. The [owner-backed route](../../cli_contract.md#lc57bk-native-settings)
preserves unknown raw values and applies one named scalar update per
transaction. The common stage 07 context checks prior
values, write attribution and separate readback. There is no implicit
save, torque mode, or automatic motor identification for fault recovery.

LC-OP p4 identifies both current words as factory set. Updates require
explicit commissioning intent, the declared variant and the matching
current loop mode read from `0x0015`. The unit remains native.
Encoder-line changes and selection of closed loop require RC hardware and
encoder calibration. Direction level has no 0/1 shaft map. A possibly
applied change to subdivision, direction, encoder lines or loop mode
invalidates both configuration and coordinate generations. Raw unknown
levels remain readable.

FieldCore `b5ab02a9` retains its independent ESS settings and owner.
No LC configuration or scale facts are imported into that consumer.
LC-D04, LC-D05, LC-D10, LC-D11, LC-D16 and LC-D17 remain open.
Hardware **NOT RUN**.


## Stage 09b handoff

LC-USER p6 defines seven distinct gain/feedforward words plus FIR, vibration
and arrival. The [descriptors](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/NativeSettings.h)
retain the printed numeric ranges and native units. Both firmware frontends
read and update these fields through stage 07's shared context. A possibly
applied tuning change revokes configuration evidence. A mismatched readback
retains the actual word and the separate write acknowledgement.

The p19 whine remedy remains an explicit operator procedure. Firmware
does not automatically toggle identification, restart the drive or write
another gain. Native arrival settings do not supply a physical tolerance.
LC-D10, LC-D11, LC-D16 and LC-D17 remain open. FieldCore stays read-only
with its ESS adapter. Hardware **NOT RUN**.


## Stage 09c handoff

The [native settings route](../../cli_contract.md#lc57bk-native-settings)
covers four inputs and two outputs. The [source review](../../reference/13_lichuan_lc57bk_rs485.md#lc57bk-terminal-settings)
records distinct DI/DO polarity, address and state-word discrepancies.
A polarity or digital-output update writes the merged full word and
preserves the unselected bits. Input assignments 32?42, 44 and 45 and output
assignments 1, 2, 4, 8 and 16?19 are reviewed. Unassigned zero has no proven
meaning. Physical terminal events remain external.

Terminal updates require the named wiring/level or load/polarity scope.
Digital extension reads the selected DO's live assignment and requires
function 1. Guarded or uncertain writes retain separate disposition and
readback. LC-D08, LC-D11 and LC-D17 stay open. FieldCore's ESS I/O vocabulary
and consumer ownership remain independent. Hardware **NOT RUN**.


## Stage 09d handoff

The [native settings route](../../cli_contract.md#lc57bk-native-settings)
covers timeout, power-on home, following error, brake delays, enable alarm
policy, fault detection, and the two stop-time fields. The [source review](../../reference/13_lichuan_lc57bk_rs485.md#lc57bk-protection-and-timing)
records units and activation limits. The enable word remains read-only in
ordinary settings. The separately admitted stage 04 reset keeps its own
semantics.

The named fault mask takes only reviewed bits and keeps the remaining raw
bits on update. Zero is refused. The `0x4083` fixture is a documented
troubleshooting example only. Changes to deviation protection require a
declared RC and live closed loop. Brake-delay writes check the actual DO
assignment against the scoped brake. Power-on home enable checks the stored
method and selected sensor/index facts, and revokes coordinate confidence
after possible application. No reboot, save, alarm reset or physical I/O
sequence follows any update.

FieldCore remains read-only at `b5ab02a9`. Its ESS settings and ownership
contracts are independent. LC-D08, LC-D09, LC-D10, LC-D11, LC-D16, LC-D17,
LC-D18 and LC-D19 remain open where they govern actual effect and qualification.
Hardware **NOT RUN**. Stage 10 owns explicit commissioning and persistence
sequences. The stage 09 settings context is available for checked scalar
updates in that work.

### Stage 09 verification, 2026-12-02

The focused groups passed 13 motor/current, 8 tuning, 18 I/O and 10
protection checks, including tests through both firmware frontends. The
Windows quick verifier passed all 153 suites, both package-consumer suites
and both codec-only symbol checks. All four exact-commit CI runs passed native
GCC and Clang, all four Arduino environments, and the pinned ESP-IDF 5.5.5
S3/S2 targets. Local firmware builds were not run.

| Block | Implementation commit | Exact-commit CI |
| --- | --- | --- |
| 09a Motor/current | [`accbc88`](https://github.com/janhavelka/MotorControl-RS/commit/accbc88af1fc0fcebaa7b986e15eb00845f719c4) | [46845573074](https://github.com/janhavelka/MotorControl-RS/actions/runs/46845573074) |
| 09b Tuning | [`b9bdbf1`](https://github.com/janhavelka/MotorControl-RS/commit/b9bdbf1181993494bf4d1b7fbdc47676718e2393) | [46845933206](https://github.com/janhavelka/MotorControl-RS/actions/runs/46845933206) |
| 09c I/O | [`4d5c0b4`](https://github.com/janhavelka/MotorControl-RS/commit/4d5c0b4840d767cc5462fff23e21ab9e2c1753fc) | [46846881223](https://github.com/janhavelka/MotorControl-RS/actions/runs/46846881223) |
| 09d Protection/timing | [`36e6c82`](https://github.com/janhavelka/MotorControl-RS/commit/36e6c82da075069b00b1b426098aa2b86eb19304) | [46847708211](https://github.com/janhavelka/MotorControl-RS/actions/runs/46847708211) |

The scalar settings inventory covers 53 fields on 44 wire registers. The
75-operation ledger records 38 implemented, 17 partial and 20 unimplemented
operations. All 55 callable dispositions have native software evidence.
Physical LC57BK I/O, brake, current and protection checks are **NOT RUN**.

## Stage 10 handoff

The [address operation](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/Communication.h)
and [persistence API](../../../include/MotorControlRS/profiles/lichuan_lc57bk_rs485/Persistence.h)
reuse the bounded settings context. The same [standalone routes](../../cli_contract.md#lc57bk-communication-and-persistence)
use the production owner and its exclusive commissioning lease. Before writes,
the sequence checks stationary binding, retained input policy and stored PA_054.
The address route reserves both endpoints, writes the old address once, and
checks the selected new address after a checked echo and the declared delay.
Stale or failed checks leave activation unresolved. Save and restore record
command acknowledgment and never poll the self-clearing words. The prior route
record and external backup reference support manual recovery. Possible restore
revokes LC57BK configuration and coordinate evidence. No settings, startup,
motion, fault, or restore sequence implicitly saves or restarts the drive.

LC-D06, LC-D12 and LC-D14 remain open. The [source review](../../reference/13_lichuan_lc57bk_rs485.md#lc57bk-commissioning-and-persistence)
preserves the source DIP and address limits. PA_049 remains guarded. Exact
persisted fields, completion latency, factory settings and actual activation
and restart effects need fixture evidence. The operation ledger records 38
implemented, 20 partial and 17 unimplemented operations.

FieldCore `b5ab02a9` stays read-only. Its RodTester still uses ESS and a
separate host UART setup. The eight-byte LC57BK commissioning requests fit its
raw TX capacity, with no LC57BK owner or device policy there. Physical LC57BK
commissioning, durability and restart tests are **NOT RUN**. Stage 11 can use
the shared owner routes and retained outcomes for its integration checks.

### Stage 10 verification, 2026-12-02

The [implementation](https://github.com/janhavelka/MotorControl-RS/commit/dd9e9f92eae019a49f780bab968d921dc7371b91)
passed 12 focused commissioning, persistence, settings, codec, owner and
console parity checks. Windows quick verification passed all 157 suites,
both source and installed package consumers, and both codec-only symbol
checks. The LC57BK inventory and verifier self-tests also passed.

[Exact-commit CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46852771838)
passed GCC, Clang, all four Arduino environments and the pinned ESP-IDF
5.5.5 S3/S2 targets. Local firmware builds were not run. Physical address
activation, restore and save survival across a controlled restart remain
**NOT RUN** because the LC57BK fixture and restart control are unconfirmed.

## Stage 11 handoff

Both standalone frontends use the same installed family probes and one
application-owned scan. `discover profile lichuan_lc57bk_rs485` and
`manufacturer lichuan` retain an LC57BK scan with typed responder evidence.
ESS keeps its default commands, identity refinement and reply schema.
`profile list` is local. Family-prefixed operations retain the admitted
profile, binding and serial tuple across service turns and result delivery.
There is no modal family selection. TL57 remains an independent research
candidate with no callable profile in this checkout.

The owner schedules separate ESS and LC57BK producer queues, with reserved
urgent stop capacity. The app owns physical endpoint conflicts. Fake-port
tests exercise alternating producer heads, simultaneous retained results, wrong
targets, late replies, stop preemption and blocked console output. An admitted
LC operation that still owns its axis also prevents host UART changes between
requests. LC scans use reviewed tuples, no identity refinement, and the same
budget, silence and restoration boundaries as ESS. Borrowed scan inspection
and both consoles call the same application admission path. The Python client
checks each family's retained wire evidence and preserves old ESS validation.

The standalone runner uses 32-byte TX and 64-byte RX storage. The LC codec's
largest admitted request is 23 bytes and its largest accepted reply is 41
bytes. The scan has eight typed LC finding slots and up to four configured
host candidates. Descriptive registers remain separate from codec-only consumers.
Native GCC x64 reported `App` 1,473,576 → 1,475,648 bytes (+2,072) and
`DiscoveryScan` 5,440 → 7,424 bytes (+1,984). The per-function static stack
reports were 256 → 352 bytes for scan admission and 1,040 → 1,024 bytes for
scan service. The standalone service entry stayed at 672 bytes. These are
host compiler frames and do not measure the ESP32 call chain or watermarks.

Using Arduino `bench_s3_probe` compile flags with Xtensa GCC 14.2.0,
`-fstack-usage` and LTO disabled for the per-function report, target `App`
increased from 1,349,640 to 1,351,384 bytes (+1,744 in PSRAM). Target scan
storage increased from 4,608 to 6,272 bytes (+1,664). Owner pending and result
slots stayed at 376 and 488 bytes. Scan admission stayed at 256 stack bytes,
scan service increased from 832 to 928, and the standalone service entry
stayed at 416. These static frames exclude nested calls and interrupts.

FieldCore `b5ab02a9` was inspected read-only. `Rs485MotorModule` builds ESS
contexts against 21-byte TX and 192-byte RX transactions. Its compiled RTU
validator admits 8N1 at 9600, 19200, 38400, 57600 and 115200 baud. LC57BK's
documented 4800 choice and 23-byte homing request need separate consumer
integration. FieldCore code and sensor paths were left alone.

The ledger records 39 implemented, 20 partial and 17 unimplemented operations.
LC-D01, LC-D06, LC-D12 and LC-D15 remain open. No fixture or physical
timing was established. HIL, runtime heap and target stack watermarks are
**NOT RUN**. Stage 12A still needs an identified fixture and its actual tuple.

### Stage 11 verification, 2026-12-02

The [implementation](https://github.com/janhavelka/MotorControl-RS/commit/89c14085d9d6ef970a5749bd6700f12d221da42e)
passed 10 focused checks for scan admission, ESS discovery, mixed-owner
scheduling, and console and client parity. [Exact-commit CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46858166808)
passed GCC, Clang, all four Arduino environments and the pinned ESP-IDF
5.5.5 application and consumers.

Windows quick verification passed all 159 suites, both source and installed
package-consumer tests, and both codec-only symbol checks. Full linked
firmware builds ran in CI. The local Xtensa measurements above came from
compiling the application translation unit. No firmware was flashed.

The image sizes below use the same CI build commands as the
[Stage 10 baseline](https://github.com/janhavelka/MotorControl-RS/actions/runs/46852771838).
Arduino reports flash use and linked static RAM. ESP-IDF reports binary file
size, which uses a different metric. The static RAM figures exclude `App`'s
dynamic PSRAM allocation measured above.

| Target | Stage 10 image bytes | Stage 11 image bytes | Delta | Arduino static RAM bytes |
| --- | ---: | ---: | ---: | ---: |
| Arduino `bench_s3_units` | 335,016 | 335,016 | 0 | 22,800 both |
| Arduino `bench_s3_probe` | 933,298 | 935,434 | +2,136 | 24,844 both |
| Arduino `bench_s3_load_poll` | 941,262 | 943,806 | +2,544 | 29,676 both |
| Arduino `bench_s3_load_timer` | 941,374 | 943,850 | +2,476 | 29,676 both |
| ESP-IDF probe S3 | 957,728 | 960,416 | +2,688 | — |
| ESP-IDF core S3 | 181,760 | 181,760 | 0 | — |
| ESP-IDF core S2 | 152,208 | 152,208 | 0 | — |
| ESP-IDF portable S2 | 490,688 | 491,984 | +1,296 | — |

## Independent audit of stages 01 through 11

The 2026-12-02 audit started from the stage 11 handoff at `81a8ef1`. The two manuals
and preserved listing account for 127 parameter rows, 21 example frames and
eight listing variants. The operation ledger still has 39 implemented, 20
partial and 17 unimplemented entries. No hardware disposition changed.

| Area | Finding and correction |
| --- | --- |
| Stop timing | A lost JOG start acknowledgement could consume the stop budget. A stored-speed status reply just after expiry could force recovery and prevent the scheduled stop. Setup and start now settle by run expiry. A poll admitted before expiry may settle before the urgent stop. Both original failure cases now send one stop on the fake port. |
| Completion and coordinates | A rejected second alarm-reset write now preserves the acknowledged first write and the sequence's uncertain outcome. Ordered home-status polls can share one operation ID. A final active limit prevents detection. Encoder arrival requires a qualified origin and each applicable scale. |
| Ownership | The probe API rejects settings and homing IDs for cancellation, result copying and delivery. A target change waits for a reserved LC operation, including the idle bus interval before a JOG stop. A write expires the other profile's cached configuration at that endpoint. |
| Console and commissioning | A full-width restore and a common position using a qualified RC encoder endpoint both fit the LC command grammar. Capabilities reflect installed callbacks. Discovery preserves the selected or retained family on refusals. An address-change readback carries the new endpoint's binding. |
| Python evidence | Typed observations must match retained words. A changed setting needs matching write evidence. Passive FC03, FC06 and FC10 checks now use access tables generated from the same ledgers as the firmware. Tests cover promoted ESS pairs, LC holes, malformed echoes and mixed-profile scan refusals. |

On the pinned Arduino S3 load-timer compiler, `Console` grew from 103,144
to 103,656 bytes. The enclosing `App` grew by the same 512 bytes, from
1,351,384 to 1,351,896. The static dispatch frame grew from 160 to 208 bytes.
The input handler stayed at 32 bytes. Runtime stack and heap watermarks
remain unmeasured.

FieldCore `b5ab02a9` still uses ESS contexts and 21-byte TX / 192-byte RX
transactions. Its host accepts 8N1 at 9600, 19200, 38400, 57600 and 115200.
Its TX buffer cannot hold the 23-byte LC homing request. Its host excludes
the documented 4800 rate. Integration remains separate. No image was
flashed and no hardware traffic was sent. First contact and restart-dependent
qualification remain open in 12A and 12B.

The corrections landed in `81f7b0f`, `87a3ce6` and `42730d5`. On the
last implementation commit, GCC and Clang each passed 159 suites, three
source-consumer tests, three installed-consumer tests and both codec-only
symbol checks. The four Arduino environments and all four pinned ESP-IDF
5.5.5 builds passed. [CI run 46865593606](https://github.com/janhavelka/MotorControl-RS/actions/runs/46865593606).

Against the stage 11 CI baseline above, Arduino linked flash grew by 748
bytes for the probe, 736 for load-poll and 804 for load-timer. The units
image and linked static RAM figures stayed the same. The ESP-IDF probe
binary grew by 928 bytes and the portable S2 binary by 896. Both IDF core
consumer binaries retained their previous sizes.

## Stage 12B software closeout handoff, 2026-12-14

Software only, under owner decision D23: no Lichuan fixture, no serial port
opened. **No LC57BK hardware was tested; physical qualification is NOT RUN.**
The [closeout report](../../reports/2026-12-14_lc57bk_12b_software_closeout.md)
holds the matrix and reconciliation. The combined commit `07b0f65` passed
[all four CI jobs](https://github.com/janhavelka/MotorControl-RS/actions/runs/49340665826),
including the TL57 check that failed during development below.

The ledger has 76 entries: 39 implemented, 20 partial and 17 not implemented.
59 have a callable API and passing native tests, 55 a console route on both
frontends (the four raw codec entries have none) and 0 hardware evidence. Of
the 37 open entries, 19 wait for device or document evidence, 8 for a fixture
or restart control, 5 are external only and 5 are unsupported. The review found
no further software work within those classifications. All 127 register
rows, 38 operations without enumerated choices and 161 native choices
map to the ledger. LC-D01..LC-D19 stay open;
no disposition changed because no device evidence was added.

Reuse audit: private `StepFrame.h` (one FC03/06/10 step build and reply check
for position, velocity and settings) and `InputPolicy.h` (one origin/limit
coverage check for homing and the power-on home setting); application helpers
for stop settling, the operation predicate, prerequisite inspection and the
21 programmatic copy, acknowledge and cancel functions. No public signature
changed. Cleanup: the first DETECT poll interval is intended and now pinned by
a test; the clear's coordinate generation saturates at `UINT32_MAX` (behavior
change at the wrap edge only); the binding test covers a stale read binding
and a missing owner declaration.

Verification: 170 of 171 native suites passed on the agent build, all 35 LC57
suites included; `lichuan_reference_failures` failed on TL57 settings work in
progress in the same tree. The offline reference, ledger, register-generation
and repository checks passed. Firmware builds, full verification and CI were
not run here. 12A Q1–Q12 and the 12B physical items 1–6 stay open in the
[backlog](../../backlog.md).
