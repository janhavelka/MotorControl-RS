# TL57 stage 12 software closeout

Date: 14 December 2026, on `9cc1c77` (stage 11) plus the changes listed
below. Owner decision D23
([wired bench decisions](../archive/prompts/ess_wired_bench/README.md)): this closeout
runs as software work without a TL57 fixture.

**No TL57 hardware was tested.** Every operation is hardware NOT RUN. Stage 12
items 3-6 and the 20 fixture questions in
[reference 14](../reference/14_lichuan_tl57_rs485.md#questions-for-a-future-tl57-fixture)
stay open backlog obligations. No serial port was opened and no firmware was
built or flashed; COM13 and the ESS drives are not a TL57 fixture.

Status: item 1 done. Item 2 ran the native suites and the offline checks
locally (see [checks](#checks)); firmware builds and exact-commit CI belong to
the commit that carries this record. Items 3-6 are NOT RUN: no fixture.

## Matrix by operation

Scope: TLO57R-36V and TLC57R-36V RS485 drives as documented in TL-USER, TL-OP
and TL-EX; no exact model, firmware or image has been identified on hardware.
Source: the [operation ledger](../reference/lichuan_tl57_rs485_operations.json),
checked by `scripts/check_tl57_operations.py`.

| State | Operations | Callable API | Console route | Native tests | Hardware |
| --- | ---: | ---: | ---: | --- | --- |
| Implemented | 37 | 37 | 36 | PASS (37) | NOT RUN |
| Unresolved | 6 | 0 | 0 | guards tested | NOT RUN |
| Unsupported | 7 | 0 | 0 | refusals tested where a route exists | NOT RUN |
| Total | 50 | 37 | 36 | 37 | 0 |

Before this closeout the ledger held 37 implemented, 3 not started, 5
unresolved and 5 unsupported operations.

The one implemented operation without a console route is `wire_codec`, the raw
FC03/FC06/FC10 builders and parsers in `Codec.h`. Every other implemented
operation has an owner-backed route on both firmware frontends:

| Route | Operations |
| --- | --- |
| `tl57 probe` | `responder_probe` |
| `tl57 read versions\|state\|config` | `versions`, `working_status`, `alarm_code`, `terminal_states`, `position_feedback`, `speed_feedback`, `configuration_snapshot` |
| `tl57 enable\|release\|clear-alarm\|clear-position`, `tl57 stop normal\|emergency` | `enable`, `release`, `clear_alarm`, `clear_position`, `normal_stop`, `emergency_stop` |
| `tl57 move` | `position_setup`, `position_start` |
| `tl57 jog`, `tl57 velocity` | `jog_setup`, `jog_start` |
| `tl57 path` | `path_policy`, `position_slots`, `speed_slots`, `position_di_start`, `speed_di_start` (configured arming only) |
| `tl57 home`, `tl57 limits` | `homing_setup`, `home_start`, `limit_settings` |
| `tl57 io`, `tl57 direction` | `input_polarity`, `input_functions`, `input_filter`, `output_polarity`, `output_function`, `forced_output`, `direction_scale` |
| `tl57 serial`, `tl57 persistence save` | `software_serial`, `save` |
| `discover profile lichuan_tl57_rs485` | `bounded_scan` |

Each implemented operation names its header, public symbols and native test in
the ledger. The checker requires the 76 public functions in the 10 installed
TL57 headers to equal the ledger's symbols. The cited suites are all
registered in CMake for Arduino and IDF where they have an app layer, and
`tl57_console_parity` compares both frontends' transcripts.

### Why the 13 open operations are open

No open operation is missing code that software alone can add. Each waits for
device or document evidence, a fixture, or is unsupported.

| Reason | Operations | Guard in code |
| --- | --- | --- |
| Unresolved device or document behavior (6) | `control_word` (TL-D05, TL-D06), `factory_loop_mode`, `factory_encoder_current_hold` (TL-D09, TL-D12), `factory_filters_gains` (TL-D12), `polarity_trigger` (TL-D03, TL-D04, TL-D07), `identity_mapping` (TL-D01, TL-D13) | Codec ACTION class admits only the named control words; factory words have no setter and no write class; contact changes on start inputs are refused `TRIGGER_POLARITY`; scans and probes report the raw version word only |
| External only: no serial command (2) | `physical_dip` (TL-D02), `alarm_led` (TL-D10) | Serial changes need SW1..SW5 declarations; the alarm word `0x0005` and `clear_alarm` are the serial path |
| Unsupported by design or by the manuals (5) | `auxiliary_word` (every documented opcode has its own row), `factory_restore` (restored set, route and restart rule unknown), `direct_serial_path` (no serial path trigger), `pause_resume_queue` (not documented), `torque_control` (not documented) | Factory restore returns `UNSUPPORTED` before any write; no path, pause or torque API exists |

### Changed dispositions

The three operations left NOT_STARTED by stage 11 were closed. None became
implemented: the sources do not give a safe, complete typed operation for any
of them.

| Operation | Before | After | Reason |
| --- | --- | --- | --- |
| `control_word` (`0x004E`) | NOT_STARTED | UNRESOLVED | Each documented bit is already a named isolated write: position start 1/3/5/7, JOG 8, home 16, stop 32, emergency stop 64. A zero or combined write needs effects the sources do not give: whether writing 0 or clearing bit 3 ends JOG, whether bits 3/5/6 latch, the internal rearm of bits 0/4 and the priority of combined bits (TL-D05, TL-D06; fixture questions 2 and 4). |
| `auxiliary_word` (`0x004F`) | NOT_STARTED | UNSUPPORTED | Every documented opcode has its own row: save, clear alarm, clear position, enable and release are implemented, factory restore is unsupported. `0x0000` is documented as ineffective and no other value is documented, so a word-level write adds nothing. |
| `alarm_led` | NOT_STARTED | UNSUPPORTED | TL-USER p. 23 blink counts per 5 s (1 overcurrent, 2 overvoltage, 3 undervoltage, 4 memory error, 5 position deviation) have no serial word. Observing them needs a person or camera at a fixture; relating them to alarm word values (TL-D10) needs induced faults. |

`scripts/check_tl57_operations.py` now accepts only UNRESOLVED or UNSUPPORTED
for an operation without an API, and `test/lichuan_reference_test.py` checks
the new counts, the three dispositions and the `NOT_STARTED` refusal. The
TL-D05, TL-D06 and TL-D10 review texts record the stage 12 decision; their
qualification stays OPEN.

## Reconciliation

| Item | Result |
| --- | --- |
| 203 register rows | Every row is owned by exactly one operation that cites its page. 176 reach an implemented operation, 26 an unresolved one (the 25 factory words `0x0100..0x0107` and `0x0109..0x0119`, and `0x004E`), 1 an unsupported one (`0x004F`); none uncovered. The 79 gaps through `0x0119` are not registers |
| Field-less operations | 24 operations own no register word: 11 isolated commands (10 implemented, `factory_restore` unsupported), the codec, probe, snapshot and scan (host), and 9 external or guarded rows |
| Isolated commands | The checker pins the 11 command words and the wire policy; `tl57_codec_test` checks every 16-bit value at `0x004E` and `0x004F` against the admitted set |
| TL-D01..TL-D15 | All 15 stay OPEN and each is linked to the operations it limits (1 for TL-D13 and TL-D15 to 11 for TL-D04 and TL-D06). This closeout adds no device evidence |
| Public API | 76 public functions in 10 headers equal the ledger's symbols |
| Tests | Every cited test exists, is registered and passes. The TL57 app and scan suites run every console route word on Arduino and IDF, and the parity test compares the transcripts. Only the `tl57 velocity` alias of `tl57 jog` (same branch) has no case of its own; one was added on 15 December 2026 ([minor items](#minor-open-items)) |
| Counts | Ledger, reference 14, promptset README, progress, backlog, roadmap and CHANGELOG agree: 37 implemented, 6 unresolved, 7 unsupported |

## Native status and target arrival

Native status and checked arrival are separate results. A position move
reports `MoveCompletion`: `COMMANDED_ENDPOINT` (open loop) or
`FEEDBACK_ENDPOINT` (closed loop) when a fresh idle, zero-speed, in-position
sample shows the endpoint within tolerance; `NATIVE_CYCLE` only when the caller
chose the native witness and running was observed before that idle sample. A
native idle short of the endpoint fails `STOPPED_SHORT`. Homing needs a renewed
homed bit; method 35 also needs position 0 before it publishes a native zero.
JOG has no arrival. Settings writes report an effect from readback (`verified`)
separately from the write acknowledgement. A write acknowledgement is never
completion.

## Reuse audit

Shared seams were in place before later stages added contexts: the stage 02b
probe and owner route, the stage 03 read context, the stage 04 action context,
and one `SettingsContext` used by paths (07), homing setup and soft limits (08),
I/O and direction (09), and serial changes and save (10). Each stage landed its
API, console route and parity case in the same change. The private TL57 core
shares the envelope check, state sampling and register names (`Binding.h`), and
the neutral RTU helpers are shared with ESS and LC57BK.

Two small duplicates remain and are listed as minor items, not refactored here:

- The local `failure()` helper is repeated in `Communication.cpp`,
  `Homing.cpp`, `Persistence.cpp`, `Position.cpp` and `Settings.cpp`.
- The FC03/FC06/FC10 step builds in position, homing and settings are similar;
  LC57BK moved its equivalent into `StepFrame.h`.

Both were removed on 15 December 2026; see [minor open items](#minor-open-items).

## Checks

Native build `build/tl57_12_native` (WinLibs GCC 15.1.0, CMake 4.0.1, Ninja,
Release, `BUILD_TESTING=ON`, the CI configure options) on `9cc1c77` plus these
changes:

- Build: no new warning. The only warning is the existing `-Warray-bounds`
  note in `test/traffic_test.cpp`.
- `ctest`: 175/175 passed, including `tl57_console_parity` and
  `lichuan_reference_failures`. `verify.check_inventory` accepts the CTest
  listing (175 tests).
- `tl57_console_parity_test.py` with the four TL57 app and scan executables,
  `lichuan_reference_test.py` (40 tests), `check_tl57_operations.py`,
  `prepare_lichuan_tl57_references.py --check`, `check_repository.py`,
  `check_promptset.py` and `generate_ess_registers.py --check` pass.
- Mutation check: the new checker refuses the `9cc1c77` ledger with
  `invalid operation disposition: control_word`, so the reference test fails
  on the old data.

Not run here: quick and full `verify.py` (package and consumer builds),
PlatformIO and ESP-IDF firmware builds, and remote CI. No code changed, so the
firmware images are those of `9cc1c77`.

## Deviations

- No code refactor. The LC57BK closeout consolidated duplicates; the TL57
  duplicates above are small and are listed instead.
- The operations checker refuses `NOT_STARTED` from now on, so a later edit
  cannot reopen an unstarted row without a test change.
- Prompt 12 stays active, as LC57BK 12B did, because its physical items remain.
  Its question count now points to the reference's 20 questions instead of
  "eleven".
- Status text outside the listed files was stale and was updated: the top
  README TL57 row, `docs/README.md`, the prompt index, the archive index and the
  reference 14 header.

## Fixture questions by gate

Each question belongs to the gate that can answer it; none blocks unrelated
software.

| Gate | Questions |
| --- | --- |
| Identity and first contact: nameplate, options, firmware, tuple, I/O assignments, non-changing reads | 6 (scale at rest), 20 (scan replies at each tuple) |
| Bounded actions and small finite moves on a free shaft, stop and restoration prepared | 1, 3, 4, 6, 7 (pair coherence, write activation) |
| Finite JOG | 2 |
| Homing and limits with wired switches | 12, 13 |
| I/O with wiring and output loads | 9, 10, 14, 15, 16 |
| Direction and subdivision | 11, 17 |
| Restart and persistence with owner restart control | 5, 7 (restart need), 8, 13 (survival), 18, 19 |
| Electrical timing with an analyzer | 20 (reply timing at 115200) |

## Minor open items

Listed in the [backlog](../backlog.md); none changes behavior.

- The two duplicates in the [reuse audit](#reuse-audit).
- The scan's per-profile finding arrays could share storage, since a scan runs
  one profile.
- The ledger's top-level `evidence_status` reads `NOT_IMPLEMENTED`; it is the
  research default, and each operation carries its own implementation state.
- The `tl57 velocity` alias of `tl57 jog` has no console test case of its own.

Follow-up, 15 December 2026, without behavior change: one `Detail::failure`
in `Binding.h` replaces the five local helpers; position, homing and settings
build and check their steps through the TL57-local `StepFrame.h` (frames,
refusals and results unchanged); the ledger has no top-level `evidence_status`
and the checker refuses one; `velocityAlias` in `tl57_app_test.cpp` checks that
`tl57 velocity` sends the common velocity request, `tl57 jog` the native
command, and that both refuse the same bad input before any start. The scan's
finding arrays stay separate: sharing them needs a union of three finding
types with default member initializers and manual lifetime handling, which is
not simpler than three bounded arrays.

## Remaining obligations

- Stage 12 items 3-6 on an identified TL57 fixture: identity and wiring record,
  read-only first contact, enable, release, stops and small finite moves, then
  the gated items above, with failure reproduction and competing-cause
  diagnostics.
- The 15 TL-D items and the 13 open ledger operations above.
- Exact-commit CI for stage 11 (`9cc1c77`) and for the commit that carries this
  closeout, including package and both framework consumers. Stage 10
  (`5a9a794`) passed CI run 49379531677.
- FieldCore consumption is separate consumer work: its owner admits 8N1 only.
