# MotorControl-RS architecture

The installed C++11 core supplies units, exact target preparation, checked ESS
codecs, typed observations/settings and bounded operation contexts. Applications
provide time, transport, scheduling and result storage; the core performs no I/O
and allocates no heap memory. [API/CLI coverage](ess_api_cli_coverage.md) lists
actual operations and unresolved native-family gaps.

Arduino and native ESP-IDF ESP32-S3 examples compile the same `ProbeApp.cpp`,
console, owner, UART/capture adapter and core operations. Small example-only
platform functions handle startup, USB, idle scheduling and diagnostics. Board
pins and memory placement remain application configuration. The [IDF guide](esp_idf_probe.md)
and [verification guide](verification.md) cover the reproducible consumers.

[1.2.0 scope](releases/1.2.0.md) distinguishes software support, measured finite
motion and unqualified physical cases. The [position study](reports/2026-10-07_position_limits.md)
and [stop tests](reports/2026-11-04_stop_normal_rate_ceiling.md) explain
the current example limit of 50,000 command increments per second.

This is the accepted design baseline for a general, framework-independent
serial motion library. ESS23-RS is its first implementation target. A common
axis interface provides the same motion vocabulary across selected drive
profiles. Typed extensions expose the supported native operations for each
drive. Arduino, native ESP-IDF, desktop/native consumers and
FieldCore are separate applications of the same library.

The reference application demonstrates an RS485 transaction workflow, not a
FieldCore product. Its RodTester motor module lives in FieldCore-node. MCU-specific
UART/DE capture and memory choices stay in example adapters; the application
supplies board pins explicitly. Other platforms can use the same core and
portable runner with their own callbacks. The reviewed Lichuan promptsets
authorize candidate implementation from preserved sources before hardware is
available. Advertised support still requires a named model/firmware scope and
its own fixture evidence; a compiled candidate is not a qualified profile.

External drive I/O is optional for operations that do not depend on it.
Profiles must expose their documented disabled/no-function assignments.
Unconnected wiring is separate from a disabled assignment; neither may be
inferred from an inactive signal. See the [profile I/O contract](profile_contract.md).

The [application bus owner](bus_owner.md) provides copied admission,
per-producer fairness, deadlines, urgent-stop capacity, retained results,
cancellation and explicit recovery. The [runner](runner.md) and
[ESP32-S3 adapter](esp32_probe.md) execute its transactions. Bounded discovery,
commissioning and motion reuse that owner; no second UART engine is introduced.
FieldCore's existing RodTester integration uses its own owner; selected-target
and physical qualification remain consumer work.

The [source map](source_map.md) locates the implemented layers and
their tests. Historical audit reports remain linked there as dated evidence.

The [axis contract](axis_contract.md) defines common operations and units;
the [profile contract](profile_contract.md) defines native command coverage;
the [CLI contract](cli_contract.md) maps both into the standalone console.
The [discovery contract](discovery_contract.md) defines minimal non-changing
probes and bounded per-profile/manufacturer scans. Work and remaining questions
are tracked in [the backlog](backlog.md); available test hardware is recorded
in [the bench note](hardware_bench.md).
The [ecosystem review](reference/02_ecosystem_review.md) records sibling
conventions, and the [manufacturer review](reference/03_multi_vendor_feasibility.md)
supports the chosen abstraction. Device facts and unresolved register
questions remain in the [implementation reference](reference/01_implementation_reference.md).

## Scope and compatibility

For shared fixes, check `parseExactNumber` in `src/Axis.cpp` against
the CAN library's exact parser. Compare signed decimals, reduction,
overflow and unchanged output on invalid text. Keep a single source
and regression for identical rules when each independent build can
consume an exact revision. Retain the public error mapping here.

Apply the same test to RTU code. The checksum in `src/rtu/Frame.h`
is an internal implementation. A separately consumable helper would
need a supported interface, fixed independent vectors and C++11
coverage. Keep profile-specific reply checks in each codec. Firmware
owns its UART, scheduling and decisions about replay.

Use `MotorControl-RS` as the package name, `MotorControlRS` as the namespace
and CMake identity, and `MotorControlRS/MotorControlRS.h` as the entry header.
The recommended repository/folder name is `MotorControl-RS`; a checkout rename
does not change these identities. See [rename steps](archive/reports/2026-10-11_repository_rename.md).
The ESS family lives under `MotorControlRS::ESS_RS`.
Consumers must update old includes/names; no legacy alias layer is supplied.

CANopen lives in [MotorControl-CAN](https://github.com/janhavelka/MotorControl-CAN),
starting with Lichuan CL86-C. Both libraries follow the documented axis
semantics, while retaining independent protocol engines, native APIs and
application-owned transports. Extract shared units/types when the second
implementation demonstrates reuse; do not add a universal transport engine
or CANopen dependency here. See the [decision and evidence](reference/07_canopen_feasibility.md).

Implement ESS23-RS20 first and account for ESS23-RS10 using their shared
hardware manual. Design the common contracts against Leadshine iEM-RS as the
contrasting family before freezing the API. Leadshine is a documented design
comparison, not an implemented or qualified profile. Other manufacturers in
the research report remain candidates.

A supported profile identifies family/model, protocol and firmware scope.
Full native command coverage means the documented surface for that scope,
not all products from a manufacturer. Treat identity as observed data and
track protocol evidence, implementation coverage and hardware qualification
separately. No arbitrary Modbus register map establishes motion compatibility.

Use free functions, fixed-size value types, `camelCase` functions/fields,
`PascalCase` types and `CAPS_CASE` constants and enum values. Keep profile
selection finite and explicit, using static dispatch or a small constant
function table. Build-time selection can omit unused profiles; no dynamic
plugin loader or heap-allocated driver hierarchy is required.

The initial scope is drive-managed position, velocity, homing and related
commands. Unit-oriented positioning in steps/counts, turns, degrees, radians
and linear travel is part of the public axis design, not a CLI convenience.
Advanced features stay accessible through typed native extensions even when
they cannot map to the common interface. Synchronized multi-axis trajectories
and a host servo loop are separate future scopes.

## Three reusable layers and their consumers

1. The common axis layer validates intent, resolves explicit unit conversion
   and capability requirements, and projects validated observations with
   explicit quality and qualification. Common
   motion requests are independent of manufacturer register addresses.
2. Drive profiles define exact wire values, stateless codecs, command
   sequences, completion evidence and native extensions. A reusable finite
   sequencer may advance caller-owned operation state from supplied events
   and time. It yields transaction/wait/result descriptions without I/O.
3. Application integration owns the transport and executes yielded work.
   Standalone Arduino and native ESP-IDF examples, other firmware, native
   tests and FieldCore can each supply their own integration.

The shared sequencer is a deliberate addition above the sibling-style codec.
It prevents each consumer from reimplementing device handshakes. It does not
schedule itself, retry autonomously or choose machine workflows. Applications
still decide which motions to perform and own interlocks, scheduling and
recovery policy. Consumers may also use a profile codec directly.

## Firmware adapter

Link [the installed core](../README.md#build-and-use-the-core) to a small
device module in the consumer. It translates product requests into library
calls and returns results through the firmware's existing bus owner.
The console, UART driver and standalone scheduler are optional examples.

| What the firmware needs | Installed ESS API | What the adapter supplies |
| --- | --- | --- |
| Read state | [`prepareState`, `nextRead`, `advanceRead`](../include/MotorControlRS/profiles/ess_rs/Reads.h) | Target, operation ID, deadline and fresh bus observations |
| Enable or stop | [`prepareEnable`, `prepareStop`, `nextAction`, `advanceAction`](../include/MotorControlRS/profiles/ess_rs/Actions.h) | Explicit intent, stop policy and an independent stop result |
| Move and observe completion | [`prepareMoveRelative` or `prepareMoveAbsolute`, `nextMove`, `advanceMove`](../include/MotorControlRS/profiles/ess_rs/Position.h) | Axis configuration, units, reference when required, limits and readiness evidence |

Submit each yielded transaction once, respect its deadline and feed the
matching observation back. Check the context's terminal state and completion
evidence. An accepted event or a write acknowledgement alone cannot establish
motion completion.

For a first integration, exercise a state read, a finite move, a stop during
the move and loss of a write reply. Settle the in-flight transaction before
dispatching the stop. Retain the original outcome separately, including any
uncertainty. Never replay an uncertain write automatically.

[RodTester](fieldcore_handoff.md) implements this pattern for state, moves
and urgent stops. A future MachineCore adapter belongs with its own scheduler
and board backend. Each consumer qualifies timing, resource use and behavior
under its actual load. Extend the library only if that work exposes a missing
drive operation or reusable protocol behavior.

## Ownership

| Concern | Reusable library | Standalone or other application | FieldCore integration |
| --- | --- | --- | --- |
| Axis intent, units, capabilities | Pure validation/conversion and common value types | Supplies scale, origin and limits | Module translates product settings |
| Registers, framing, checksums and validation | Stateless per-profile codecs | Calls profile API | Device module calls profile API |
| Device command sequence and completion evidence | Bounded advancement of caller-owned operation state | Owns context, feeds results/time, schedules work | Module owns context and uses existing owner |
| TX/RX storage | Borrows during a call; retains no frame pointers | Owns fixed buffers | Bus owner owns transaction/receive storage |
| UART, pins, DE/RE, TX drain and receive framing | No ownership | Application transport | Existing RS485 owner/backend |
| Address, serial tuple, word order, scale and selected profile | Explicit immutable operation inputs | Owns configuration | Product settings and module |
| Polling, timeouts, retries and recovery | Describes deadlines/replay constraints; makes no autonomous attempts | Executes application policy | Owner and module under product policy |
| Last valid readings, freshness, health and counters | Supplies decoded observations and pure projections | Owns cache, timestamps and health policy | Module and health projection |
| Logs, CLI, persistence and discovery | No services or side effects | Application features | Existing application services |

```mermaid
flowchart TD
  Standalone[Standalone Arduino or ESP-IDF application] --> Axis[Common axis API and explicit units]
  Other[Other firmware or native consumer] --> Axis
  FieldCore[FieldCore motor device module] --> Axis
  Axis --> Profile[Selected drive profile and caller-owned sequence]
  Native[Typed family command API] --> Profile
  Profile --> Codec[Stateless family codec]
  Profile --> Work[Yielded transaction or wait or result]
  Work --> Owner[Consumer bus owner executes work and returns observations]
  Owner --> Profile
```

The consumers are alternatives, not separate masters on the same UART.
Exactly one application bus owner arbitrates a physical port. The stateless
codec has no lifecycle, background task or transaction-performing `read` or
`moveTo`. A builder only writes bytes; the common API and sequencer also
produce data and transitions, never transport side effects.

All work is bounded by explicit frame, command and operation-state limits.
No heap, Arduino/ESP-IDF headers, GPIO, clock reads, sleeping, logging,
FreeRTOS objects or hidden mutable globals enter `include/` or `src/`.
Time is an explicit input where needed. Contexts contain bounded copied
values, not borrowed frame or transient request pointers. Independent
contexts are reentrant; applications synchronize shared buffers and contexts.

## Source responsibilities

These are implemented locations. Public headers define the actual signatures;
the [API inventory](ess_api_cli_coverage.md) records remaining coverage gaps.

| Path | Responsibility |
| --- | --- |
| `include/MotorControlRS/MotorControlRS.h` | Common public entry point, without forcing all profile headers into every consumer |
| `include/MotorControlRS/Axis.h` | Exact target preparation, coordinate/reference configuration, quantization and host limits |
| `include/MotorControlRS/Units.h` | Explicit quantities, coordinate configuration and checked conversion |
| `include/MotorControlRS/Discovery.h` | Compiled profile identity, discovery capabilities and probe outcomes |
| `include/MotorControlRS/ReadOperation.h`, `ActionOperation.h`, `MoveOperation.h`, `VelocityOperation.h` | Shared targets, supplied events, requests, evidence and operation policies |
| `include/MotorControlRS/Status.h` | Shared validation result and parser error categories |
| `include/MotorControlRS/profiles/ess_rs/Codec.h` | Implemented bounded builders, validators, checked parsers, probe and word conversion |
| `src/rtu/Frame.h` | Private byte packing, CRC and frame helpers without device policy |
| `examples/common/RtuRunner.h`, `RtuRunner.cpp` | Implemented bounded application transaction runner with caller-owned buffers/traces and native fake tests |
| `include/MotorControlRS/profiles/ess_rs/Reads.h`, `Actions.h`, `Position.h`, `Velocity.h`, `Homing.h` | Typed observations and bounded caller-owned motor operation contexts |
| `include/MotorControlRS/profiles/ess_rs/DriverSettings.h`, `Segments.h`, `ControlSettings.h`, `Tuning.h`, `Communication.h`, `Persistence.h` | Typed settings, commissioning and persistence operations |
| `include/MotorControlRS/profiles/ess_rs/Discovery.h` | Checked probe preparation and observation |
| `include/MotorControlRS/profiles/ess_rs/Registers.h` | Verified ESS register definitions and value enums |
| `include/MotorControlRS/profiles/ess_rs/Types.h` | Exact ESS values, raw flags, alarms and word order |
| `include/MotorControlRS/Version.h` | Implemented generated version constants from package metadata |
| `src/Axis.cpp`, `src/Units.cpp`, `src/Discovery.cpp`, `src/Traffic.cpp` | Common preparation, conversion, discovery inventory and passive traffic storage |
| `src/profiles/ess_rs/` | ESS codec, native command mapping and bounded sequencing |
| `examples/probe_cli/` | Shared application/console, operation executors and Arduino entry point |
| `examples/common/` | Board pins, platform adapters, shared console inventory/dispatch and application support |
| `examples/probe_idf/` | Native ESP-IDF consumer of the same core and console semantics |
| `test/` | Native codec, units, sequence, adapter, console and consumer tests |

There is no generic `Profiles.h`, `Sequence.h` or ESS `Commands.h` facade.
Operation-specific contexts keep concrete bounds and evidence visible. Add a
shared abstraction only when implemented consumers demonstrate useful reuse.

Every public header must compile alone and include only public or standard
headers. Doxygen must state units, input limits, buffer lifetimes, failures,
output mutation and absence of I/O. Keep public structures small; do not copy
sensor channel arrays, historical compatibility aliases or unused status
members from siblings.

## Codec function vocabulary and buffer contract

The raw codec families below are implemented in `profiles/ess_rs/Codec.h`.
Typed observations and bounded actions/motion/settings use their separate
installed profile headers (typed reads: `prepareIdentity`, `prepareState`,
`nextRead` and `advanceRead` in `Reads.h`); the [API inventory](ess_api_cli_coverage.md) names
the producing operations and remaining gaps. Codec headers record the callable
signatures and validation precedence.
Common axis names are specified separately in the [axis contract](axis_contract.md).
Non-Modbus profiles retain suitable native framing and address types; these
register-oriented helpers are not mandatory public operations for every drive.

| Family | Names and behavior |
| --- | --- |
| Request validation | `validateReadRegistersRequest`, `validateWriteSingleRegisterRequest`, `validateWriteMultipleRegistersRequest`; return diagnostic `Status` |
| Generic builders | `buildReadRegisters`, `buildWriteSingleRegister`, `buildWriteMultipleRegisters`; return frame length or zero |
| D8 experiment read | `validateExperimentReadRequest`, `buildExperimentRead`: only the ledger's exact read-only windows (`0x003B/2`); the ordinary read map is unchanged |
| Exception examples | `ExceptionRead`, `buildExceptionRead`, `parseExceptionRead`: only the three FC03 frames of function p11 (`0x001C/1`, `0x0020/32`, `0x0027/1`); the ordinary read policy still refuses them |
| Full response validation | `validateReadResponseExpected` with expected address/count and structured failure reason |
| Checked generic parsing | `parseRegister`, `parseRegisters`, `parseWriteSingleRegister`, `parseWriteMultipleRegisters` |
| Pure conversions | `encodeUint32`, `decodeUint32`, `encodeInt32`, `decodeInt32`, explicit `WordOrder` for register pairs |
| Domain checks | `isValidAddress`, `isReadRangeValid`; use only the reviewed ESS map |
| Sizing and CRC | `expectedReadRegistersLen`, `expectedWriteSingleRegisterLen`, `expectedWriteMultipleRegistersLen`, `calcCrc16` |

Use the agreed generic names directly and simple private helper names such as
`readWord`, `writeHeader` and `checkReply`. All ESS frame parsers are checked;
there is no need for an unchecked compatibility variant or a second identical
`Checked` alias in a fresh API. A payload decoder is distinctly named
`decode...` and operates on an already validated register block.

Builders accept the target address, request values, writable byte buffer and
capacity. Validators and builders share validation logic. Validate the whole
request before writing: on failure return zero and preserve the buffer. A
successful build reports exactly how many bytes are valid. Never transmit a
zero-length result.

Parsers accept immutable frame bytes and length, expected request information,
and caller-owned output/capacity. All payload outputs, including scalar values,
remain unchanged on error. An explicit output-count parameter resets to zero
on entry and is published only on success; diagnostic-reason outputs may be
updated on failure. Complete all fallible checks before publishing decoded
values; use bounded temporary storage when decoding can still fail.
Document byte capacities versus register counts. Reject unsupported overlap
between input and output buffers rather than relying on accidental aliasing.

Reject unsupported frame lengths before CRC iteration or payload indexing.
Check counts and register endpoints before overflow-safe size arithmetic;
an arbitrary caller length must not turn bounded validation into an unbounded
scan. Size helpers distinguish request and response sizes in their comments.

No codec function retains a caller pointer after return. A consumer which queues
work must own or copy its frame/request until completion. Timestamps and last
valid cache updates happen in the consumer after successful parsing.

## Status and diagnostics

Adopt the common `Status { Err code; int32_t detail; const char* msg; }` shape,
`isOk()`, free `Ok()`, `errToString()` and explicit Boolean conversion. Every
message is a static string. Do not require consumers to parse messages or
assume enum numeric compatibility with another library.

Use SHZK-style codec categories: `OK`, `INVALID_CONFIG`, `CRC_ERROR`,
`FRAME_ERROR`, `EXCEPTION`, `ILLEGAL_VALUE`, `UNSUPPORTED`. An optional
structured response-error output distinguishes address, function, length,
byte count, CRC and write-echo mismatch without reparsing the frame in an
application. Define the precedence of validation errors in tests.

`detail` carries the raw device exception byte for `EXCEPTION`. ESS vendor
exception descriptions conflict with conventional Modbus labels; preserve
unknown codes and identify the label source. Do not copy a sibling's generic
exception text and present it as confirmed ESS behavior.

Keep four separate meanings of status:

| Result or state | Owner and meaning |
| --- | --- |
| Codec `Status` | Whether this frame/value is valid for the expected operation |
| Motor status/alarm | Successfully decoded device data, including raw status word and alarm code |
| Transaction/workflow result | Application admission/transport facts plus profile sequence progress, completion evidence and execution uncertainty in caller-owned state |
| Health/presence/freshness | Application judgement over observations and elapsed time |

A valid alarm-bearing reply is codec success and communication evidence. It
can still make the motor unusable for a requested movement. A CRC failure
cannot publish a new position or alarm. No reply gives no evidence that the
motor is stopped. Preserve the last valid observation with its age and the
latest attempt error separately for each independently refreshed data block.
A successful identity read cannot refresh an older position or alarm value.

Profiles classify read side effects as well as write effects. A read-to-clear
completion word or event FIFO has one declared consumer; background polling,
diagnostics and native getters must not independently consume sequence
evidence. Cached queries stay passive. Explicit consuming reads participate
in operation coordination and retain the consumed observation for callers.

For the standalone example, use application health labels
`unknown`, `initializing`, `ok`, `degraded`, `fault`,
`disabled`. `disabled` means monitoring/module selection is disabled, not
that the motor windings are released. Track motor enabled/released state
separately. Thresholds for stale data and consecutive failures are explicit
application configuration, not copied sensor constants. Initial state is
unknown; a zero-initialized status word is never evidence of readiness.

Counters belong to the transport/application: submissions, successful
responses, no-byte timeouts, partial frames, CRC/shape errors, exceptions,
retries, recoveries and uncertain writes. Polling statistics do not replace
the retained result of an explicit command. Resetting counters does not clear
motor alarms, cached safety-relevant observations or an uncertain operation.

## ESS protocol decisions and unresolved limits

Use FC03, FC06 and FC10 only where the ESS pages support the operation. The
documented FC03 limit is 16 registers (function PDF p7). A normal maximum
FC03 response is consequently 37 bytes. FC06 requests/replies and FC10
acknowledgements are 8 bytes; an exception reply is 5 bytes. FC10 requests
need `9 + 2 * count` bytes, including 13 bytes for the documented two-register
example (p8). These frame sizes do not establish a device FC10 count limit.

The general ESS write limit is unresolved. The implementation admits four
documented FC10 start/count windows: 0x0024/2 (p8), 0x0021/5 (p16), 0x001D/3
(p18) and 0x0031/6 (p20). These are supported windows, not a device maximum.
Other windows await evidence. FC06 rejects paired
halves as a library policy; the manual does not explicitly prohibit them. Do not
split a 32-bit target into unrelated FC06 writes as a capacity workaround.
Do not assume a multi-register write is internally atomic without evidence.

Access checks use a compact private table generated from the same JSON ledger
as the descriptive catalogue. Basic codec use does not require the catalogue's
strings. The generator accounts for all documented words and explicit gaps;
missing documentation does not authorize probing arbitrary register holes.

The [timing audit](reference/09_timing_and_gap_audit.md) distinguishes vendor
facts, RTU standard timing and calculated wire times. The application owns
those timers. ESS supplies no documented maximum response or save-completion
time; do not turn host defaults into device guarantees.

Use explicit unicast addresses 1-247 for the initial supported surface.
Broadcast motion and extended vendor address values are deferred. No ESS
document describes broadcast; [ESS stage 11](prompts/ess_driver/11_bus.md)
retains the NO-GO decision ([review](reports/2026-11-12_broadcast_and_sync_review.md)). Never
borrow a sensor's default address. Device serial settings and host settings
are distinct; documented ESS defaults are commissioning hints, not detected
facts. Word order must be read/selected explicitly, not guessed from plausible
position values. The public common API includes turns/degrees and other
engineering units, but an ESS operation using them is admissible only when
its signedness, drive scale and configured axis conversion are established.
Unresolved conversion returns a clear pre-transmission failure. Preserve raw
integer access without claiming those integers are already physical units.

Validate expected slave, function, exact frame length, exact byte count, CRC,
and write echoes before publishing results. FC06 must echo register and value;
FC10 must echo start register and quantity. Validate the exception function
against the expected function as well as its exact five-byte frame and CRC.
Reject trailing data and truncation. The transport must finish framing before
calling the codec; passing only a matching prefix is not exact validation.

FC03 does not echo the requested start register. The owner associates the
response with its one in-flight request and handles late replies, RTU gaps
and receive boundaries. The codec cannot invent transaction IDs or prove
that same-shaped delayed data belongs to a new request.

Read identity and telemetry from documented contiguous windows. Do not read
through undefined gaps just to reduce transactions. Retain raw flags and
unknown bits, and avoid claiming a snapshot assembled from separate reads is
atomic. In particular, the status enable bit has inverted semantics in the
ESS table: bit 4 clear means enabled, set means released (function PDF p68).

The implemented `buildProbe`/`parseProbe` path reads one model word at 0x0000
(p68): eight request bytes, seven normal reply bytes. Unknown model codes stay
raw, and parser success is not confirmed identity. Generic read/write codecs
check raw access and frame shape, not typed value ranges or motion prerequisites.
Pure signed word helpers declare two's complement without resolving the
catalogue's field-specific signedness questions. The implemented common discovery
header owns only inventory/capabilities and generic outcomes. Concrete request,
observation and wire handling live in `profiles/ess_rs/Discovery.h`; that header
also exposes common forwarding overloads, as for the action and motion APIs.
The application owns bounded scanning and endpoint restoration.

The [serial comparison](reference/08_serial_protocol_review.md) demonstrates
why limits, read effects, representation and exception meaning stay in each
profile. ESS, LC57BK and TL57 use the private `src/rtu/Frame.h` to check address,
function, length, FC03 byte count, CRC and write echoes. Each codec validates
its own register windows and maps the neutral envelope result to its diagnostics.
LC57BK checks the original FC10 words before accepting a reply.

## Explicit native commands and shared sequences

Typed action, position, velocity, homing, settings, communication and persistence
preparations are implemented in their respective ESS headers. Their `next...`
and `advance...` functions yield and consume bounded work; raw builders such as
`buildStartPosition` construct frames only. Do not introduce a generic drive
reboot/reset command without documented ESS semantics. The
[profile contract](profile_contract.md) separates documented commands from
typed support and hardware evidence. Keep unresolved fields explicit.

Reusable profile sequences describe parameter writes, readback, start,
status polling and completion; the application owns their context and
execution. It supplies deadlines/time, interlocks, limits and operator intent.
If a prerequisite write/readback fails or is uncertain, the sequence must not
yield a start trigger. Retain partial-configuration evidence and require
reconciliation before continuing. Direct native commands pass the same
validation, arbitration and uncertainty handling as common axis commands.

Common positioning, speed and coordinate conversion are public API features,
not code hidden inside the example console. Typed native extensions preserve
family features that have no common equivalent. A profile distinguishes
unsupported device capability, unresolved mapping, missing implementation
and absent qualification. None may be silently treated as a successful move.

Arrival/homing flags must be interpreted in the context of the submitted
operation and fresh observations; an old completion bit is not proof a new
move completed. Saving/restoring requires the documented stopped-state
precondition (function PDF p26); an acknowledgement alone does not prove the
firmware applied a command it may ignore.

Track command admission, transmission, validated acknowledgement, and observed
completion separately. A post-transmit timeout leaves execution unknown.
Do not automatically replay relative moves, homing, enable, save or reset
operations using a sensor retry loop. Only explicitly classified operations
may be retried under application policy. Reconnection must not replay motion.

Cancelling a queued request can prevent transmission. Cancelling a sent
request stops local waiting; it does not stop the motor. Stopping needs its
own explicit transaction and observation. Before admitting another transfer,
the transport must settle queued TX, direction control and receive framing;
cancellation cannot bypass those interlocks. A software emergency-stop command
still depends on bus access and a responding drive. Application bus scheduling
must account for urgent stop requests and bound time spent on other devices;
the codec cannot guarantee a stop latency. Stop can supersede an active move,
homing, velocity or native operation and must not be rejected solely because
that operation is busy. Retain both the interrupted operation's evidence and
the stop's result. An in-flight transaction still needs bounded settlement.

Profiles yield service deadlines for required handshakes and periodic refresh
commands. The bus owner admits only work whose timing it can support, reports
missed deadlines, and reserves capacity for stop handling. A timeout or missed
refresh does not prove that an unreachable drive physically stopped. Device
command queues require an explicit retain/flush policy on stop.

## Standalone transport and example boundary

The standalone console and all reusable code must run without FieldCore
headers/services. Native ESP-IDF is a first-class consumer, independent of
Arduino. No Arduino compatibility layer is required to use the public API.
Follow the peers' fixed-buffer cooperative example design: one transport owner,
bounded RX/console work per iteration, wrap-safe deadlines, TX-drain-aware
DE release, documented DE/RE polarity, and explicit idle-only recovery/flush.
Pins, UART instance, host defaults and feature switches live in
`examples/common/`, never in codec constants. Common console semantics may be
shared there while platform I/O stays in separate adapters. With equivalent
build features and profile coverage, Arduino and ESP-IDF expose the same
commands, units and result semantics. Any deliberate feature omission must
be advertised by capabilities/help, not implied by framework choice.

Audit any copied transport before use. VibWire's helper is restricted to FC04
reads. Both request capacity and completion logic must handle ESS read/write
frames and short exceptions. Local echo policy must follow the adapter
topology: FC06 acknowledgements are byte-identical to requests, so stripping
all matching received frames loses valid acknowledgements; accepting local
echo as an acknowledgement can falsely report success.

Startup configures the host and offers explicit non-changing probes and
identity/status checks. Applications own bounded discovery using profile
metadata and prepared queries. Manufacturer grouping does not supply a
universal detection command; ambiguous matches and unsupported probes stay
explicit. A successful probe does not refresh position, alarms or readiness.
Startup performs no automatic enable, movement, alarm clear, homing, save, restore
or device communication change. Host persistence, if added, stores explicitly
selected host settings and never replays commands after boot. Implemented drive
save/factory-restore operations remain explicit, separately qualified requests.

Logical profile/address rebinding and changes to scale, origin, word order or
observed drive settings invalidate the affected identity, decoding and readiness
assumptions. Ordinary UART tuple selection is transport configuration: it does
not rebind the motor or invalidate coordinates solely because another request
uses a different baud rate. Explicit host-session changes invalidate current
communication applicability while retaining motor configuration generations;
see [host serial context](host_serial.md). Retain historical observations and
uncertain results under their original target/tuple and decoding context; never
reinterpret old words using a new word order or make another motor inherit them.

## FieldCore integration boundary

FieldCore's RodTester motor module calls the public axis/profile API through
its existing RS485 owner. The [current handoff](fieldcore_handoff.md) maps its
typed commands/results, 21-byte transactions, RTU/echo policy and native tests.
Selected-target binding, qualified backend timing and physical product/load
tests remain in FieldCore-node; its release pin is independent of main here.

Status snapshots remain passive, and borrowed RX bytes are consumed within the
observation callback. Device waits release the bus for other modules. The
library has no FieldCore service, task, health or settings dependency. Keep
sensor protocols intact; do not tunnel motion through Measure, equate module
enable/cancel with physical drive enable/stop, or import sensor replay policy.

## Implementation stages and verification

1. Completed foundation: pure units, the ESS register catalogue, native tests,
   package/build metadata and the offline ESP32-S3 preview. Metadata coverage is
   distinct from operational command coverage and hardware qualification.
2. Completed codec block: bounded ESS FC03/FC06 and four reviewed FC10 windows,
   checked responses, raw exceptions, word helpers, minimal probe and native
   tests. General FC10 limits and typed field/motion ambiguities remain open.
   Wire support does not establish permission to write every register.
3. The runner, owner, ESP32-S3 adapter and shared console have native tests and
   bench evidence. Typed identity/configuration/state reads are implemented;
   raw-model/firmware interpretation and independent electrical timing remain
   unresolved. Preserve the observed turnaround exception and checked framing.
4. Exact target preparation and bounded actions, relative/absolute/wrapped
   positioning, velocity and homing1-14/17-30/33-35 are implemented through the same
   common/profile APIs and console. Selected finite positive moves and both
   moving stops have S3 functional evidence. Velocity/homing, calibrated units
   and wider motion cases retain their own unperformed qualification gates.
5. Arduino and native ESP-IDF S3 consumers share the application and implemented
   command semantics. S2 core/portable fixtures compile without claiming a
   physical adapter. Complete native ESS coverage remains open: four named
   gaps remain in the inventory. Obtain concrete
   hardware and model/firmware evidence before advertising another profile.
6. FieldCore's RodTester has a software adapter. Board and product qualification
   remain with the consumer. See the [handoff](fieldcore_handoff.md).

The initial pure units/catalogue tests use CMake/CTest standalone executables
with assertions enabled in Release, without a test-framework dependency.
As behavior grows, add native protocol/sequence tests, self-contained-header compilation,
framework-boundary checks, example command-contract checks, Arduino S2/S3
builds, native IDF builds and a clean package consumer. VTN/VibWire provide
CMake/IDF packaging examples; package claims must match tested consumption.
Keep downloaded PDFs, software and CAD out of the distributed source package
and do not relicense them. `library.json` is the version authority;
`scripts/generate_version.py` maintains the public version header. Record
implemented changes and qualification limits in the changelog.

Tests must establish independent golden frames/CRCs, count/capacity boundaries,
invalid pointers/arguments, exact normal and exception shapes, wrong slave/FC,
bad echoes, both word orders, signed boundaries, raw unknown flags/exceptions,
and unchanged codec/value/preparation payload outputs on validation failure.
Sequence tests separately verify that valid timeout/failure events update
caller-owned state and retain the failed or uncertain operation outcome;
invalid event envelopes/correlation leave the context unchanged.
Add unit conversion, quantization,
overflow, scale revision, wrapped-angle direction/tie, reference validity,
capability rejection and sequence interruption cases from the axis/profile
contracts. Verify unsupported or unresolved requests yield no transaction.
Do not use the same encoder as the sole oracle for its decoder.
Add transport tests for partial/local echo,
no-echo FC06 acknowledgement, late/overlong frames, short exceptions, deadline
wrap, DE failure and uncertain writes. CLI tests must prove diagnostic commands
do not emit writes and startup/recovery do not replay motor commands.

Native/build success is distinct from hardware qualification. The
[quick/full verifier](verification.md) builds clean core ZIP/install consumers,
isolated public headers, all configured Arduino environments and native IDF
firmware/core/portable fixtures. Available Arduino/native-IDF S3 campaigns
exercise checked reads, finite positive moves, both stops and reversible stored
settings. S2 remains compile-only; electrical/shaft measurements, physical fault
injection, endurance and the remaining native-family cases stay open in the
[qualification matrix](archive/reports/ess_release_29_2026-10-05.md).
