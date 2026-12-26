# LC57BK stage 12B software closeout

Date: 14 December 2026, on `b802091` plus the changes listed below. Owner
decision D23 ([wired bench decisions](../archive/prompts/ess_wired_bench/README.md)):
this closeout runs as software work without a Lichuan fixture.

**No LC57BK hardware was tested.** Every operation is hardware NOT RUN. The
12A first-contact questions Q1–Q12 and the physical part of 12B stay open
backlog obligations. No serial port was opened; COM13 and the ESS drives are
not a Lichuan fixture.

Software items 1, 3 and 4 were complete at handoff. Item 2 ran the
[native suites and offline checks](#checks). The combined commit
`07b0f65` subsequently passed [all four CI jobs](https://github.com/janhavelka/MotorControl-RS/actions/runs/49340665826)
and [local full verification](2026-12-14_d21_named_refusals_bench.md)
including the TL57 check that failed during development.

## Matrix by operation

Scope: LC57BK-R / RC as documented in LC-USER and LC-OP; no exact model,
firmware or image has been identified on hardware. Source: the
[operation ledger](../reference/lichuan_lc57bk_rs485_operations.json), checked by
`scripts/check_lc57_operations.py`.

| State | Operations | Callable API | Console route | Native tests | Hardware |
| --- | ---: | ---: | ---: | --- | --- |
| Implemented | 39 | 39 | 35 | PASS (39) | NOT RUN |
| Partial | 20 | 20 | 20 | PASS (20) | NOT RUN |
| Not implemented | 17 | 0 | 0 | none in the ledger | NOT RUN |
| Total | 76 | 59 | 55 | 59 | 0 |

The four entries with an API but no console route are the raw codec entries
`read_words`, `write_word`, `write_words` and `exception_codes`. Every other
callable operation has an owner-backed console route on both firmware
frontends.

### Why the 37 open entries are open

The ledger groups the outstanding work by the evidence needed or the
limit of the supported interface.

| Reason | Partial | Not implemented |
| --- | --- | --- |
| Unresolved device or document behavior (19) | `default_enable` (D11), `following_error` (D01, D18), `input_states`, `output_states` (D08), `fault_detection` (D15, D18), `segment_records`, `segment_position_mode` (bit 15 automatic transition refused, D07), `jog_profile` (D16), `speed_segment_positive`, `speed_segment_negative` (D07), `pause` (D07), `home_parameters` (negative position encoding, D04) | `enable_release` (D11, D17), `digital_no_function` (D08), `position_n`, `start_position_n` (D02, D03), `automatic_path` (D02, D07, D17), `resume` (D07), `software_baud` (PA_049, D06) |
| Needs a fixture or restart control (8) | `feedback_position`, `segment_start`, `position_target`, `home_method`, `home_start`, `software_address`, `save`, `factory_restore` | — |
| External only: no serial command (5) | — | `external_input_events`, `external_segment_select`, `fault_led`, `dip_address`, `dip_baud` |
| Unsupported by design or by the manuals (5) | — | `identity` (no documented register), `indefinite_jog` (finite host policy), `manual_fault_recovery` (operator procedure), `common_stop_modes`, `torque_control` (not documented) |

The fixture-bound partial entries also carry open LC-D items, for example the
position units and sign (D04, D16) and the status address (D02).

## Reconciliation

| Item | Result |
| --- | --- |
| 127 register rows | Every row is named by an operation that cites its page. 60 rows reach an implemented operation, 62 only partial ones, 5 only a not-implemented one (`0x2404`–`0x2408`, Position N), none uncovered |
| Operations without enumerated choices | The checker's `ADDITIONAL_OPERATIONS` set contains 38 entries (21 implemented, 6 partial, 11 unimplemented). Only 12 have empty `addresses` lists (4 implemented, 8 unimplemented) |
| Native choices | 38 operations list 161 documented values (methods, codes, bits, DIP states); each choice is linked |
| LC-D01..LC-D19 | All 19 stay open and each is linked to the operations it limits (from 3 for D10 to 25 for D07). This closeout adds no device evidence, so no disposition changed |
| Public API | The checker matches the ledger's public surface to every public LC57 header function |
| Tests | Every cited test case exists and runs; every console route has an owner-backed case |
| Release claim | `release_support` stays false in the ledger |

## Reuse audit (item 4)

The profile already shares the neutral RTU frame helpers (`src/rtu/Frame.h`,
also used by ESS and TL57), the read-event correlation check
(`ProbeDetail::checkReadEvent`), the action evidence helpers and one settings
context (`Detail::prepareSettings`) for segments, homing, native settings,
communication and persistence. This closeout removed the remaining duplicates
without changing behavior or any public signature:

- `StepFrame.h`: one FC03/FC06/FC10 step build and reply check for position,
  velocity and settings. The FC06 kind and the read capacity stay per caller.
- `InputPolicy.h`: one origin/limit terminal coverage check for homing and the
  power-on home setting.
- Application: one stop-settle helper for velocity, position and home; one
  "record has an LC57 operation" predicate; one template behind the three
  prerequisite inspectors; three templates behind the 21 programmatic copy,
  acknowledge and cancel functions (per-kind accessors keep the old predicates;
  reads and settings keep their extra stale check).
- One saturating coordinate-generation advance for clear, home and settings.

Kept separate on purpose: the action and homing step tables (no function code),
the per-family codecs and validators, and the distinct velocity and move
refusal mappings.

## Cleanup items

| Item | Result |
| --- | --- |
| Homing first DETECT wait | Intended. The CLI contract, added with the code in `90a5efe`, says the first poll uses the requested interval and later polls the spread interval. No code change; a comment and a timing assertion in `observationBudget` pin it |
| Coordinate bump after a clear | Now saturates at `UINT32_MAX` like home and settings. Behavior change at the wrap edge only: a clear that settles after the generation reached `UINT32_MAX` no longer wraps to generation 1; later clears and homes are refused `ids_exhausted`. New case in `resetAndZeroRoutes` fails on the old code |
| Binding test (audit F4) | `prerequisiteBinding` now also refuses a stale read binding and shows that caller evidence without an owner declaration is refused (`READINESS`) with no TX, for position, velocity, home and settings |
| Small duplicates, programmatic functions | Done, see the reuse audit |

Console transcripts are unchanged: `lc57_console_parity` and the existing app
suites pass without edits to their expectations.

## Checks

Agent build `build/agent_lc57` (MinGW, Release, testing on):

- Baseline before the changes: 170/170 tests passed.
- After the changes: 170 of 171 tests passed, including all 35 LC57 suites
  (`lc57_app`, `idf_lc57_app`, `lc57_homing`, `lc57_console_parity` and the
  core suites). The one failure, `lichuan_reference_failures`, is the TL57
  ledger check against TL57 settings headers being added at the same time in
  this working tree; it does not involve LC57 files.
- Mutation checks: restoring the old unguarded clear bump fails the new
  `resetAndZeroRoutes` case; using the spread interval for the first DETECT
  poll fails `observationBudget`.
- `prepare_lichuan_references.py --check`, `check_lc57_operations.py`,
  `generate_lc57_registers.py --check` and `check_repository.py` pass.

The development run did not complete quick verification or run firmware
builds, full verification or remote CI. The combined commit's results
above supersede this development failure.

## Remaining obligations

- 12A Q1–Q12 on an identified LC57BK fixture (backlog).
- 12B physical items 1–6: identity and wiring record, read-only first contact,
  finite moves and stops, open- and closed-loop qualification, homing, I/O,
  brake and restart-dependent persistence.
- The 19 LC-D items and the 37 open ledger entries above.
- PA_049 and address activation after restart.
