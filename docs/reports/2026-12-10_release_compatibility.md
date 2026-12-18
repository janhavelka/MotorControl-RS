# Release compatibility check, 10 December 2026

Scope: [standalone 19](../archive/prompts/standalone/19_release.md) block 1. It compares
`v1.0.0` (`4125a092d91b4b6423d1664ee51fff209110006f`) with `main` at `5fde46d`,
364 commits later. Compared: the public headers under `include/`,
`CMakeLists.txt`, `library.json`, and the console protocol (JSON output of
`examples/probe_cli/` and `examples/common/`, and
[the CLI contract](../cli_contract.md)).

Result: **2 breaks**. Stage 19 stops after block 1, as the prompt requires. The
version stays 1.0.0 and no other file changed. The owner chooses 2.0.0 or a fix.

Later result (11 December): the owner chose the fix. `d3e9cea` restores both
interfaces, so 0 breaks remain and the version is 1.1.0; see
[Resolution](#resolution-11-december-2026). The findings below are unchanged.

| Class | Count |
| --- | --- |
| Break | 2 (one console field, one core signature) |
| Borderline, counted as behavior change | 1 (console factory restore no longer performed, C12) |
| Documented behavior change | 24 (12 core, 12 console, including C12) |
| Addition | 21 new headers, new functions/types/fields/enum values in 13 existing headers, 20 new core sources, 10 new console commands, new sub-forms and 609 new JSON key names |

## Method

- `git diff v1.0.0 -- include/ CMakeLists.txt library.json`: 42 files, 21
  added headers, 19 changed headers. Every removed header line was checked
  (`git diff -U0 v1.0.0 -- include/ | grep '^-'`). No header and no public
  declaration was removed or renamed.
- Console command table (`COMMANDS[]` in `ProbeConsole.cpp`): 51 entries at
  `v1.0.0`, 61 at HEAD. All 51 remain. Each usage string was compared.
- JSON keys were extracted from every format string in `examples/probe_cli/` and
  `examples/common/` at both commits: 732 names at `v1.0.0`, 1,340 at HEAD.
  731 remain; the missing one is the map key `"2"` of the `home methods`
  `reasons` table. Each key's value type (number, string, array, object) was
  compared, and keys that gained a type were traced to their reply.
- Each `v1.0.0` reply literal that names its command was matched with a HEAD
  literal of the same command that keeps all its keys. Only `wiring` had none,
  and its `bus_traffic` key moved to the end of the same reply.
- Quoted string values (error codes, outcome and capability names) were
  compared: 7 of 1,050 distinct `v1.0.0` strings no longer occur. Six are
  `caps` and `home methods` values (rows C7, C8). The seventh, `stepperonline`,
  was a parser literal in 1.0.0 `discover`; HEAD takes it from the discovery
  table and still accepts `discover manufacturer stepperonline`.

Limits: this is a static source comparison. No `v1.0.0` client was run
against a HEAD image. Replies built across several functions were compared by
key name and value type, not by a full schema per reply. Human-format console
output and the FieldCore consumer were not compared.

## Breaks

| ID | Where | Change | Effect | Documented |
| --- | --- | --- | --- | --- |
| B1 | Console `home methods` reply, field `auxiliary` ([`HomeConsoleFormat.cpp`](../../examples/probe_cli/HomeConsoleFormat.cpp)) | `v1.0.0`: the integer `7`, the one admitted auxiliary choice. HEAD: the array `[0,1,...,11]`, the choices the moving methods admit; method 35's choices moved to the new field `auxiliary_method_35` `[7,6]`. Changed in `f2f2ddf` (wired bench 12, 19 November) | A protocol-3 client that reads `auxiliary` as a number fails or misreads it. The protocol number stays 3 | In the [CLI contract](../cli_contract.md) and [homing guide](../ess_homing.md); not in the CHANGELOG |
| B2 | Core `TrafficCapture::begin` ([`Traffic.h`](../../include/MotorControlRS/Traffic.h)) | `void begin(uint64_t atUs) noexcept` became `void begin(uint64_t atUs, DriveProfile profile = DriveProfile::UNKNOWN) noexcept` | Changed signature under the stated rule. Existing calls compile unchanged. Code that takes `&TrafficCapture::begin` as `void (TrafficCapture::*)(uint64_t) noexcept` does not compile | No |

Fix options for the owner (no code was changed here):

- B1: keep `auxiliary` as an integer with its 1.0.0 meaning and publish the
  choice lists under new keys. This changes console code and the contract.
- B2: keep the one-argument declaration and add the two-argument form as a
  separate overload.
- C12, if counted as a break: release as 2.0.0, or record the refusal as an
  intended safety restriction; a console route back to factory restore needs
  the missing recommissioning sequence.
- Or release as 2.0.0 with all of these recorded.

## Documented behavior changes: core

"CHANGELOG" means the Unreleased section of [CHANGELOG.md](../../CHANGELOG.md).

| ID | Symbol | Change | Documented in |
| --- | --- | --- | --- |
| D1 | `ESS_RS::PositionLimits::maximumCommandRate` | Default 200,000 to 50,000 increments/s | CHANGELOG Changed |
| D2 | `ESS_RS::prepareState`, `getStateBlock` | One FC03 `0x0006/7` request instead of three. Only a complete read publishes the three blocks; a failed read keeps the previous console values | CHANGELOG Changed |
| D3 | `PositionCommand`, `prepareMove*`, `buildWritePositionProfile`, soft-limit, PT-target and home-offset writes | Word order 1 is refused before TX | CHANGELOG Changed |
| D4 | `PositionCommand`, `prepareMove*`, `buildWritePositionProfile`, `ReadEvent::txAccepted` | Target magnitude above `0x0FFFFFFF` refused; a relative move needs an idle, stationary ACTUAL reference; typed read and probe FRAME needs full transmission | CHANGELOG Changed |
| D5 | `ESS_RS::prepareVelocity` | A duration that `maxPolls * pollIntervalUs` cannot cover is refused (`INVALID_OPTIONS`) | CHANGELOG Changed |
| D6 | `ESS_RS::prepareHome`, `advanceHome` | Completion on HOMED low-to-high with RUNNING clear; IN_POSITION no longer required. Unknown MOTION bits fail READINESS. Auxiliary choices other than 7 and nonzero offsets are admitted with new qualifications; the end position follows `homeEndRule` | CHANGELOG Changed and Added |
| D7 | ESS write engines (`ActionExecution`) | Exception 05 is UNKNOWN, not REJECTED; one inclusive closure deadline | CHANGELOG Changed |
| D8 | `advanceMove`, `serviceVelocity` (`MoveError`, `VelocityError`) | A move that ran and then reports stopped twice without arrival ends `STOPPED_SHORT` (1.0.0 polled to the deadline). With input masks set, `STOP_INPUT`, `LIMIT_INPUT`, `SOFT_LIMIT`; velocity also `STOPPED_EARLY` | CHANGELOG Added |
| D9 | `ESS_RS::prepareSegmentSettings`, `getSegment`, `SegmentObservation::unresolved` | `SEGMENT_PULSE_TARGET` is admitted, signed within +-`0x0FFFFFFF` (1.0.0: UNSUPPORTED before TX). PV speeds are signed -3000..3000. The `unresolved` default text changed. A negative start speed stays `SEGMENT_SIGN_UNRESOLVED` | CHANGELOG Added (signed stored records) |
| D10 | `ESS_RS::prepareDriverSettings` (IO group) | A connected terminal needs supplied `IoInputFacts`/`IoOutputFacts` for every change and a confirmed FC06 reply. Echo-readback verification of a polarity-word write needs every terminal in that word UNCONNECTED. Each intermediate FC06 state is checked. With an UNKNOWN status mapping, input polarity is admitted when the terminal's previous and final function are both 0, and output polarity only for a load that permits either level | CHANGELOG Changed; `DriverSettings.h` |
| D11 | `discoveryProfileCount`, `getDiscoveryProfile`, `getDiscoveryCapabilities` | The inventory holds 3 profiles (1.0.0: 1); the two Lichuan profiles return capabilities. The ESS `prepareProbe` common route refuses other profiles explicitly | CHANGELOG Added (Lichuan profiles) |
| D12 | `ESS_RS::advanceCommunication` | A later readback mismatch after a confirmation makes the write uncertain | CHANGELOG Changed |

## Documented behavior changes: console (protocol 3)

| ID | Route | Change | Documented in |
| --- | --- | --- | --- |
| C1 | `home`, `velocity`, `position-clear`, settings routes | A missing qualification is refused `qualification_required` (1.0.0: `unavailable` or `invalid`), with `reason`, `read_first` and `terminal` on settings routes | CHANGELOG Changed |
| C2 | `control set`, `tuning GROUP set` | One field per request; the multi-field form left the syntax. The 1.0.0 console admitted only lock delay and input filter 2/3 on address 1, so no multi-field request could pass then | CHANGELOG Changed |
| C3 | `stop` | A never-sent stop may use one bounded recovery; a sent stop with a lost reply stays `unknown`. Separate stop and escalation reply slots; `stop fast` can escalate `stop normal` | CHANGELOG Changed |
| C4 | `moveby`, `moveto`, other motion routes | Starts wait 1 s after `enable` or an accepted `alarm-clear`; other routes answer `busy`, the input-start trigger `enable_settling` | CHANGELOG Changed |
| C5 | Moves, `velocity`, `enable` | Refused before TX while an assigned limit, stop, emergency-stop or release input reads active; `velocity` needs a fresh input status | CHANGELOG Added and Changed |
| C6 | `read state`, `monitor` | One request; the record has one step; a failed read keeps the previous values | CHANGELOG Changed |
| C7 | `caps` | `velocity_unsupported` drops `external_jog`. `unimplemented` is empty (was `position_start_speed_write`, `switch_homing`, `jog_parameter_access`, `homing_parameter_access`). `home_methods` lists 31 methods; `limit_pair_writes` is `true`; `unresolved` adds `collision_homing` | CHANGELOG Changed (`external_jog`) and Added |
| C8 | `home methods` | `offset` `zero_only` became `zero_or_measured_encoding`. The `reasons` table drops key `"2"` (`limit_prose_diagram_conflict`; method 18 is resolved) and adds 6..33. Switch methods report `implemented` with new reasons | CLI contract, homing guide; CHANGELOG Added (switch methods) |
| C9 | `recover` | Answers `busy` while a serial velocity run may be moving (1.0.0 cancelled the run) | CHANGELOG Fixed |
| C10 | `home` admission | Replies `accepted` | CHANGELOG Changed |
| C11 | `debug decoded` | Traffic records carry the admitted transaction's profile; unassociated RX bytes carry `unknown` and stay raw | CLI contract |
| C12 | `persistence begin` | The 1.0.0 console admitted `save` and `factory-restore` under the commissioning token. HEAD admits `save` only after `persistence qualification install` and refuses ESS `factory-restore` before TX (`recommissioning_unavailable`, `PersistenceApp.h`). The core `prepareFactoryRestore` is unchanged. Borderline: the command is still parsed but no longer performs a factory restore, so the owner may count it as a break | CHANGELOG Added |

The CHANGELOG Fixed entries that change console results (release
observation window, velocity stop budget, alarm-clear after a conflict, the
first-reply gap at 115200 8E1 and 38400 8N1) are covered by its own text and
not repeated here.

## Additions

Core:

- 21 new headers: `profiles/ess_rs/InputStart.h`, 14 under
  `profiles/lichuan_lc57bk_rs485/` and 6 under `profiles/lichuan_tl57_rs485/`.
- New functions and types in existing headers: `validateExperimentReadRequest`,
  `buildExperimentRead`, `ExceptionRead`, `exceptionReadWindow`,
  `expectedExceptionReadLen`, `buildExceptionRead`, `parseExceptionRead`
  (`Codec.h`); `preparePositionStartSpeed`, `prepareHomingAuxiliary`,
  `IoStatusMapping`, `IoInputFacts`, `IoOutputFacts`,
  `DRIVER_LIMIT_MAGNITUDE`, `DRIVER_MAX_REQUEST_BYTES` (`DriverSettings.h`);
  `HomeEndRule`, `homeEndRule`, `checkHomeQualification`, `revokeHome`
  (`Homing.h`); `SAVE_QUIET_US`, `persistenceQuietUntilUs` (`Persistence.h`);
  `PositionInterruption`, `StoredPositionQualification`, a
  `buildStartPosition` overload, `STOPPED_SHORT_POLLS` (`Position.h`);
  `prepareVelocityParameters`, `prepareHomingParameters`,
  `getVelocityParameters`, `getHomingParameters` and their observations
  (`Reads.h`); `rebindVelocityStop` (`Velocity.h`).
- Enum values appended, none renumbered: `StopBehavior`, `Manufacturer`,
  `DriveProfile` (including `UNKNOWN = 0xFF`), `MoveError`, `ReadError`,
  `VelocityError`, `ReadKind`, `DriverGroup`, `DriverOutcome`, `DriverError`,
  `HomeError`.
- New struct fields, for example `ActionOptions::runningPollIntervalUs`,
  `MoveContext::positionMismatch`, `ActionContext::rawPositionWords`
  (`rawPosition` kept), `DriverPrerequisites::exactRestore`.
- CMake: 20 core sources added to the same static target. Target
  `MotorControlRS::MotorControlRS`, install layout, `cxx_std_11` and the
  `SameMinorVersion` package policy are unchanged.
- `library.json`: authors and homepage only.

Source-compatibility notes, not counted as breaks:

- Some fields were inserted before existing ones, not appended:
  `ReadCapabilities`, `TrafficRecord`, `ESS_RS::ActionContext`, `ReadContext`,
  `DriverRequest`, `DriverObservation`, `DriverPrerequisites`,
  `DriverProgress`, `PreparedDriver`, `HomePrerequisites`, `HomeContext`,
  `MoveContext`, `VelocityContext`. Named member access is unchanged. These
  types have default member initializers, so they are not aggregates in C++11
  and positional brace initialization is possible only from C++14; such code
  would shift. Object layout changes; the package is a static library built
  from source and promises no binary compatibility.
- `PreparedDriver::bytes` grew from `READ_REQUEST_LEN` (8) to
  `DRIVER_MAX_REQUEST_BYTES` (13). Requests that 1.0.0 could produce are still
  at most 8 bytes; only the new pair writes use 13. Code that relies on
  `sizeof(bytes)` sees the new size.
- Appended enum values make a `switch` without `default` fail under
  `-Werror=switch`.
- The new `buildStartPosition` overload makes an untyped
  `&ESS_RS::buildStartPosition` ambiguous.
- `Reads.h` now includes `Homing.h`; `Traffic.h` includes `Discovery.h`.

Console:

- 10 new commands: `arm`, `bench`, `broadcast`, `disarm`, `experiment-read`,
  `group`, `lc57`, `position`, `tl57`, `unconfirmed`.
- New sub-forms of existing commands, for example `home read|restore|auxiliary`,
  `home ... OFFSET`, `velocity read|restore|jog|limits`, `motion-profile
  stage|start-speed`, `communication qualification ...`, `persistence
  qualification|node ...`, `motor-release after-stop ...`, `tuning candidates`,
  `read exception 3|5|6`, `discover ... past-silent` and the Lichuan profile
  options.
- 609 JSON key names that `v1.0.0` did not emit. The protocol number stays 3.

## For the version choice

- The installed package uses `SameMinorVersion`, so a consumer that asks for
  `find_package(MotorControlRS 1.0 ...)` does not accept 1.1.0 or 2.0.0. It
  must ask for the new version. This holds for either choice.
- FieldCore was not inspected. Whether it uses `TrafficCapture::begin` or the
  `home methods` reply is not established here.

## Noticed, not changed

- `DriverRequest::segmentPulseTarget` is commented "0..DRIVER_LIMIT_MAGNITUDE
  (wired bench 13)", while the `DriverRequest` block comment and
  `Segments.h` state the signed range from wired bench 21.
- `caps` still lists `factory_restore` under `persistence_operations` while the
  console refuses it before TX (C12).

## State after this block

Only this report was written. `library.json`, generated files, the scope
record, CHANGELOG and the status pointers are unchanged, and this report is
not yet indexed in the [reports index](README.md). Blocks 2-4 wait for the
owner's choice between 2.0.0 and a fix; blocks 5-6 also need the owner's
release instruction. `python scripts/check_repository.py` passed (references,
docs, metadata). No build, native test, serial port or bench was used.

## Resolution, 11 December 2026

The owner instructed "do the fixes with new release" on 11 December. Commit
`d3e9cea` changed:

- B2: `TrafficCapture::begin(uint64_t atUs) noexcept` is again a separate
  declaration, identical to `v1.0.0`, and records an UNKNOWN profile. The
  profile form is a second overload, `begin(uint64_t, DriveProfile)`, with no
  default argument. `test/traffic_test.cpp` (`beginSignatures`) binds member
  pointers of both types and checks the profile each one records.
- B1: `home methods` again reports `"auxiliary":7`, the `v1.0.0` integer
  (method 35, zero offset). The list `[0..11]` moved to the new key
  `auxiliary_choices`; `auxiliary_method_35` `[7,6]` is unchanged.
  `test/probe_console_test.cpp` checks the reply text. The
  [CLI contract](../cli_contract.md) and [homing guide](../ess_homing.md)
  describe the restored field.
- C12: the CHANGELOG records the console refusal of `persistence begin
  factory-restore` as an intended restriction until restricted
  recommissioning exists. The core `prepareFactoryRestore` is unchanged.
  C12 stays a documented behavior change.
- The stale `DriverRequest::segmentPulseTarget` comment now states the signed
  range (wired bench 21).

After `d3e9cea`, the `v1.0.0` header lines that block 1 found removed are 80
instead of 81: the one-argument `begin` declaration is back unchanged. No
other interface changed between `5fde46d` and `d3e9cea`.

Result: **0 breaks**. The changes are additions and documented behavior
changes, so the version is **1.1.0**. The `caps` listing of `factory_restore`
under `persistence_operations` stays a minor [backlog](../backlog.md) item.
Blocks 2-4 followed on 11 December ([1.1.0 scope](../releases/1.1.0.md)).
