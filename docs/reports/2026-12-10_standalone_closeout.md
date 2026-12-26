# Standalone closeout, 10 December 2026

Scope: [standalone 13](../archive/prompts/standalone/13_closeout.md). It covers every N
and Q finding of the [audit map](../archive/prompts/standalone/audit.md), the retained
runtime-audit findings of the
[15 November revalidation](2026-11-15_standalone_audit_revalidation.md), and the
FieldCore correction.

Baseline: `main` at `0eafc67`. This stage changed only documentation and the
operation ledger JSON. No code changed, no image was built or flashed, and no
serial port was opened. Every bench result below comes from the linked dated
report and applies only to its recorded image, drive and fixture.

## Changes after this snapshot

The table and its 75 dispositions are dated **10 December**. Keep the
original failures when comparing later work. Use the [backlog](../backlog.md)
for current decisions.

| Area | Later evidence |
| --- | --- |
| R-13 and maintenance | [Named home refusals](2026-12-11_r13_home_refusals.md) replaced the diagnostic discrepancies. See the [period B–D review](2026-12-11_period_bcd_complexity_review.md) for the remaining deferrals. |
| Q09 and the soak harness | [Exception examples](2026-12-14_d21_named_refusals_bench.md), [group settling](2026-12-14_group_stop_settling.md) and [host write delays](2026-12-14_soak_host_stall.md) received separate checks. The older HW-12 USB stall remains unattributed. |
| Q05–Q07, K-01 and HW-09 | [Camera observations](2026-12-15_camera_campaign.md) and [day two](2026-12-16_camera_campaign_2.md) cover selected free-shaft movements. [Velocity acceleration](2026-12-16_acceleration_ramp_bench.md) is available with the required fact. Exact matching for missed RUNNING is unchanged. |
| H-02, C8 and HW-15 | [O7h and E1S](2026-12-15_existing_bench_leftovers.md) measured the output pulse and sampled start delays. [Stage 03](2026-12-21_ess_03.md) added drive 4 starts with the default wait. [Stage 04](2026-12-26_ess_04.md) leaves serial renewal open. |
| Stage 19 | [1.1.0](2026-12-11_release_1.1.0.md) and [1.2.0](2026-12-16_release_1.2.0.md) have separate release records. The latest bench restriction is the [stage 05 recovery gate](2026-12-26_ess_05.md#recovery-gate). |

## Evidence terms

- **Implemented:** production code in the library or the standalone
  application, reachable through the ordinary API (and the console where one
  exists).
- **Tested:** native or host tests in the registered suites.
- **Physically qualified:** PASS on the bench (ESS23-RS20, `0x4EEA`/`0x0029`,
  free shafts, the wired I/O fixture) for the named cases only. This does not
  cover other firmware, loads, mechanisms or electrical timing.
- **Unresolved:** open, with a named missing input such as a fixture, an
  instrument, a vendor answer or an owner decision.
- **Deferred:** open by choice and owned by a backlog row. No missing input
  blocks it.

## Coverage counts

Method:

- Run `python scripts/check_ess_operations.py` (summary) and `--details`.
  Check the generated tables with
  `python scripts/generate_ess_registers.py --check`.
- Counts come from the checker's per-record and per-choice dispositions. No
  categories were subtracted by hand.
- Raw codecs, catalogue metadata, the no-operation choice and fixtures are not
  counted as implemented. The checker does not credit them, and it requires
  the owning API and lifecycle symbols in their reviewed source files.

| Item | Count |
| --- | --- |
| Register records / words | 221 / 242 (`ESS catalogue checked: 221 descriptors, 242 words`) |
| Reserved records / unspecified-access records | 16 / 2 |
| Operation rows | 57: 55 IMPLEMENTED, 1 IN_PROGRESS (`home_zero_offset`), 1 UNSUPPORTED (`io_custom2_unresolved`) |
| Operation hardware state | 52 PASS, 4 NOT_RUN (`io_settings_write`, `io_custom2_unresolved`, `control_settings_update`, `restore_factory`), 1 FAIL (`stored_start_speed_write`, record 1) |
| Named choices | 135: 122 IMPLEMENTED (12 of them READ decoders), 11 NOT_IMPLEMENTED, 1 UNSUPPORTED, 1 NOT_APPLICABLE |
| Not implemented choices | `DipStatusBit.SOURCE_SW1`..`SW7` (raw DIP interpretation unresolved), `HomingMethod.COLLISION_MINUS_4`..`_1` |
| Unsupported / no-operation choice | `OutputFunction.CUSTOM_2` / `AuxiliaryCommand.INVALID` |
| Named gaps | 4: `homing_methods_remaining`, `homing_nonzero_offset`, `earlier_collision_access`, `position_interrupt` |
| Read obligations | 201 IMPLEMENTED, 2 NOT_APPLICABLE (write-only), 2 UNRESOLVED_ACCESS, 16 reserved; 0 missing |
| Write obligations | 190 IMPLEMENTED, 3 IN_PROGRESS, 10 NOT_APPLICABLE (read-only), 2 UNRESOLVED_ACCESS, 16 reserved; 0 missing |
| Action obligations | 2 IN_PROGRESS, 201 NOT_APPLICABLE, 2 UNRESOLVED_ACCESS, 16 reserved |
| Classified public functions / host-only routes | 159 / 15 |

Cross-checks:

- Reads: 221 − 16 reserved − 2 unresolved − 2 write-only = 201.
- Writes: 203 records that are neither reserved nor unresolved, minus 10
  read-only, = 193 = 190 implemented + 3 in progress.
- The three IN_PROGRESS writes are the two command registers, `0x0027`
  (motion command) and `0x002D` (auxiliary command), and `0x0035/2` (homing
  offset, order 1 and the standalone form). The two IN_PROGRESS actions are
  the two command registers. By design the checker never marks a whole command
  register implemented from per-choice coverage.

Corrections made here:

- [API/CLI coverage](../ess_api_cli_coverage.md):
  - "55 producing operation rows" now reads 57 rows with their states.
  - The choice totals were 121/12. They are now 122/11: method 18 was
    implemented on 1 December.
  - "Ten checked host-only qualification routes" now reads fifteen.
  - The qualification-routes table row now lists the I/O, position-limits,
    communication and persistence routes.
- `homing_nonzero_offset` gap and `home_zero_offset` operation: both reasons
  said order 1 waits for prompt 17. Prompt 17 ran (owner session 2,
  5 December), so the gap reason now states the open decision and the missing
  write witness, and the operation reason points to the gap.
- `communication_setting` hardware state: NOT_RUN to PASS. Its own reason
  kept it NOT_RUN only until D1, D2, 8E1, 8O1 and 8N2 ran. All of them passed
  in owner sessions 3 and 4 (9 and 10 December), and the evidence list now
  includes both reports. Foreign-tuple discovery (S3) stays incomplete.

## Stage dispositions

| Stage | Disposition | Evidence |
| --- | --- | --- |
| 01 | COMPLETE | [Reads guide](../ess_reads.md); [2 November regression](2026-11-02_standalone_14_bench_regression.md) |
| 02 | COMPLETE | [Report](2026-11-15_standalone_02_profile_staging.md); [16 November regression](2026-11-16_hil_regression.md) |
| 03 | COMPLETE; the N05 remainder is a backlog row | [Report](2026-11-29_standalone_03_n05_evidence.md) |
| 04 | COMPLETE | [Report](2026-11-30_standalone_04_paired_values.md) |
| 05 | COMPLETE | [Report](2026-12-01_standalone_05_homing.md) |
| 06, 07, 10, 11 | SUPERSEDED by wired bench 05, 06, 13, 15 / 16 / 17, 18 / 18, 20 | [Wired bench status](../archive/prompts/ess_wired_bench/README.md#status) |
| 08 | BLOCKED: no independent shaft instrument or mechanism | [Disposition](2026-12-10_standalone_08_disposition.md) |
| 09 | PARTIAL: FC03 exception route done; F9/E5, adapter review, electrical rows and FC10 timing open | [Report](2026-12-10_standalone_09_exception_examples.md) |
| 12 | PARTIAL: Q15 not reproduced; Q14 needs ESP32-S2 hardware | [Report](2026-12-10_standalone_12_flash_read.md) |
| 13 | COMPLETE (this report) | |
| 14 | COMPLETE; HW-01 open | [2 November](2026-11-02_standalone_14_bench_regression.md), [16 November](2026-11-16_hil_regression.md), [wired bench 01](2026-11-18_wired_bench_01_baseline.md), [wired bench 20](2026-11-26_wired_bench_20_soak_regression_closeout.md) |
| 15, 16 | COMPLETE (software); exact-commit CI passed | [15](2026-11-15_standalone_15_stop_recovery.md), [16](2026-11-15_standalone_16_evidence_qualification.md), [audit](2026-11-15_standalone_15_16_audit.md) |
| 17 | COMPLETE: blocks 1-6, image Q regression PASS 573/573 | [Report](2026-12-10_standalone_17_application_cleanup.md) |
| 18 | COMPLETE: exports, bench G2 PASS on image U (`3b4fb17`) | [Report](2026-12-09_standalone_18_application_api.md) |
| 19 | NOT STARTED; needs the owner's release instruction before tagging | [Prompt](../archive/prompts/standalone/19_release.md) |

## Evidence table

Report links are relative to this folder.

| Finding | State | Evidence | Unmet dependency |
| --- | --- | --- | --- |
| N01 velocity parameter reads | Implemented, tested, physically qualified | `prepareVelocityParameters`, `velocity read`; `reads_test`, `velocity_app_test`, `probe_console_test`; [2 November](2026-11-02_standalone_14_bench_regression.md) | None |
| N02 homing parameter reads | Implemented, tested, physically qualified | `prepareHomingParameters`, `home read`; `reads_test`, `home_app_test`; [2 November](2026-11-02_standalone_14_bench_regression.md) | None (offset meaning: N06) |
| N03 profile candidate staging | Implemented, tested, physically qualified | `submitProfileCandidate`, `motion-profile stage`; `motion_profile_app_test`, `group_app_test`; [stage 02](2026-11-15_standalone_02_profile_staging.md), [16 November](2026-11-16_hil_regression.md) equal/changed/restore | None |
| N04 position start-speed write | Implemented, tested, physically qualified (write, readback, restore, relation latch); unresolved (meaning) | `preparePositionStartSpeed`; `driver_settings_test`, `position_start_speed_app_test`; [2 November](2026-11-02_standalone_14_bench_regression.md), [wired bench 03](2026-11-18_wired_bench_03_connected_setters.md) | Scaling and activation timing need an independent shaft instrument (stage 08). Persistence after a restart is not measured |
| N05 delivered subset | Implemented, tested, physically qualified (drive 4) | `PositionCommand`, `submitPositionInterrupt`, `position interrupt ORIGINAL_ID`; ACK-only result; `original_stopped` refusal on RUNNING clear; `position_interrupt_test`, `position_interrupt_app_test`; [wired bench 09](2026-11-19_wired_bench_09_input_and_serial_starts.md), [stage 03](2026-11-29_standalone_03_n05_evidence.md) (image L: late points refused, no motion) | See the next row |
| N05 remainder | Unresolved | Gap `position_interrupt` PARTIAL; [remaining work](../ess_position.md#remaining-replacement-work); [core gaps](2026-12-04_ess_core_gaps.md); [one-request state read](2026-12-07_state_one_read.md): an explicit `read state` cuts the window to about 10 ms plus the trigger frame | (1) Staging isolation while moving: the production route refuses `0x0021`-`0x0025` writes during motion. There is no raw-write route, and AGENTS forbids a bench-only bypass, so an experiment route needs a new owner decision. (2) Completion witness: p13, p16 and p25 document none, and ARRIVED sets once at the end, so this needs a vendor witness. (3) The race after the last sample is inherent to polling; the backlog lists the choice between stop-then-move and qualifying live replacement |
| N06 nonzero homing offset | Implemented (word order 0), tested, physically qualified; unresolved (order 1) | Gap `homing_nonzero_offset`; `home_zero_offset` IN_PROGRESS; `paired_values_app_test`, `homing_test`; [wired bench 10](2026-11-19_wired_bench_10_paired_value_encodings.md) E1 (method 35, auxiliary 6, ±500), [wired bench 12](2026-11-19_wired_bench_12_switch_homing.md) H9 (method 20, ±2000) | Order 1 needs an owner decision and a write witness after a restart. On 5 December drive 1 read its position words low word first after a save and restart ([owner session 2](2026-12-05_owner_session_2.md)). The standalone `0x0035/2` form is unreviewed. Auxiliary 3 contradicts end = offset (E2) and stays refused |
| N07 homing auxiliary write | Implemented, tested, physically qualified | `prepareHomingAuxiliary`, `home auxiliary`; `driver_settings_test`, `homing_auxiliary_app_test`; all twelve choices written and read back on drives 1, 2 and 4 ([16 November](2026-11-16_unattended_bench_tests.md)); 0-11 with method 20 ([wired bench 12](2026-11-19_wired_bench_12_switch_homing.md)) | None |
| N08 remaining homing methods | Implemented (31 methods), tested, physically qualified (host-driven switches); unresolved (4 collision methods) | `homing_test` (incl. `METHOD_18`), `home_app_test`; [wired bench 12](2026-11-19_wired_bench_12_switch_homing.md), [stage 05](2026-12-01_standalone_05_homing.md) H11 | Collision methods -4..-1 need the vendor's trajectory and negative encoding, plus a hard stop (owner, G3). Real switches are not qualified |
| N09 earlier collision registers | Unresolved (read access only) | Gap `earlier_collision_access`; T14 `0x003B/2` read 200, 50 on drives 1, 2 and 4 ([core gaps](2026-12-04_ess_core_gaps.md)); [wired bench 15](2026-11-19_wired_bench_15_control_tuning.md) | Meaning and relation to `0x0122/0x0123` need a mechanical stop (owner, G3). A write needs a new D decision. Vendor |
| Q01 paired writes | Implemented, tested, physically qualified (order 0); unresolved (order 1, atomicity) | 20 writable pairs disposed ([stage 04](2026-11-30_standalone_04_paired_values.md)); soft limits ([wired bench 10](2026-11-19_wired_bench_10_paired_value_encodings.md), [11](2026-11-19_wired_bench_11_limits.md)); PT targets ([wired bench 13](2026-11-19_wired_bench_13_pt_segments.md), signed by [21](2026-12-10_wired_bench_21_signed_records.md)) | Order 1: owner decision (see N06). FC10 atomicity: vendor answer. Minor pair items are in the backlog |
| Q02 shared start and custom outputs | Unresolved; FAIL retained | `stored_start_speed_write` hardware FAIL: record 1 (`0x0130`) echoes and reads back 0 ([16 November](2026-11-16_unattended_bench_tests.md)); records 2 and 16 store. Function 11 measured on Y0, production refusal kept (`io_custom2_unresolved`, [wired bench 06](2026-11-19_wired_bench_06_outputs.md)) | Record 1: vendor answer. Records 2-8 start-speed effect: P7 not run (needs drive 4 Y0 = 2 timing). Function 11: a documented bit, plus Y1 or another firmware |
| Q03 collision values and control effects | Unresolved | [Wired bench 15](2026-11-19_wired_bench_15_control_tuning.md) (`0x0122`/`0x0123` 200/50 with exact restore; no serial-move effect of the tested gains); T12 encoder change FAIL ([owner session 2](2026-12-05_owner_session_2.md)); [08 disposition](2026-12-10_standalone_08_disposition.md) item 3 | Load or brake fixture with a current or torque measurement; a mechanical stop for collision; vendor percent base |
| Q04 reset-like loss of settings | Unresolved | [Rate boundary](2026-10-07_rate_boundary.md); wired bench 16 R3 NOT REPRODUCED in 3 moves plus control ([owner session 2](2026-12-05_owner_session_2.md)) | Supply measurement at a recurrence; vendor answer (bundle prepared, not sent) |
| Q05 persistent RUNNING at high speed | Unresolved; reproduced | R2 6 of 6 at 51200/100/900 rpm/12800 ([wired bench 16](2026-11-19_wired_bench_16_alarms_and_failures.md)); [position defaults](2026-10-07_position_limits.md) bound preparation | Vendor firmware mapping or update and the meaning of the 200 kHz row |
| Q06 feedback, algorithm 3, ramps | Unresolved (blocked) | [08 disposition](2026-12-10_standalone_08_disposition.md); negative velocity two's complement on drives 1, 2 and 4 ([16 November](2026-11-16_unattended_bench_tests.md)); ramp word measured from drive-reported speed ([wired bench 14](2026-11-19_wired_bench_14_velocity_jog_pv.md)) | Independent shaft instrument: 0.09 degree or finer, at least 1 kHz, on the RS485 timebase |
| Q07 travel, origins, mechanism | Unresolved (blocked) | [08 disposition](2026-12-10_standalone_08_disposition.md); host-driven switch homing ([wired bench 12](2026-11-19_wired_bench_12_switch_homing.md)) | The actual mechanism, real switches and an instrument; RodTester tests stay in FieldCore |
| Q08 electrical transport timing | Unresolved | [Runner contract](../runner.md); software timing only in [stage 09](2026-12-10_standalone_09_exception_examples.md) | Logic analyzer; a decision on the capture CPU budget |
| Q09 exception and FC10 frames | Implemented, tested, physically observed (software timing); unresolved (electrical) | `buildExceptionRead`/`parseExceptionRead`, `read exception 3\|5\|6`; `exception_read_app_test`, `codec_test`; code 05 for `0x0020/32` on drives 1, 2 and 4; `0x001C/1` and `0x0027/1` answer normally on `0x0029` ([stage 09](2026-12-10_standalone_09_exception_examples.md)); FC10 windows run in ordinary routes | Analyzer for frame timing of the exception reply and the FC10 windows |
| Q10 F9/E5, tuples, responders | Unresolved | 7 December mixed-rate observations ([bus faults](2026-12-07_bus_faults.md)); S3 foreign-tuple sweeps stopped on first faults ([owner session 4](2026-12-10_owner_session_4.md)); drive 4 reported RUNNING after 60.7 s of silence ([wired bench 18](2026-11-20_wired_bench_18_link_loss_and_host_faults.md)) | An analyzer or an RX capture that keeps errored bytes and the UART error bitmap; a duplicate-responder fixture. Stage 09 item 4 needs no analyzer to start |
| Q11 faults, restart, persistence | Implemented, tested, physically qualified (named cases); unresolved (rest) | L2, L4, U1 ([bus faults](2026-12-07_bus_faults.md)); saves and restart survival ([owner session](2026-12-04_owner_session.md), [2](2026-12-05_owner_session_2.md)); communication changes (owner sessions [3](2026-12-09_owner_session_3.md), [4](2026-12-10_owner_session_4.md)); [wired bench 18](2026-11-20_wired_bench_18_link_loss_and_host_faults.md) | Factory restore stays refused until the restricted recommissioning (item 6) is implemented. `0x0018` persistence and `0x0050` after a restart need an experiment route (new decision). P4b/P4c drive reaction is not observed. L1, L3 and F4 need separate power and RS485 plugs |
| Q12 overnight and USB stall | Tested, physically qualified (soaks); unresolved (cause) | 8 h soak, 4,269 cases ([16 November](2026-11-16_unattended_bench_tests.md)); K1 8.53 h ([wired bench 20](2026-11-26_wired_bench_20_soak_regression_closeout.md)); 4 h plus 30 min with no stall ([wired bench 18](2026-11-20_wired_bench_18_link_loss_and_host_faults.md)) | A recurrence of HW-12 with the stall capture. The earlier stalls stay unattributed |
| Q13 incoming USB saturation | Unresolved | Wired bench 18 Q1: 5 lines neither answered nor counted during a move; a `stop fast` among them dispatched | A USB RX overflow count; the pinned SDK exposes none |
| Q14 ESP32-S2 and other SDKs | Implemented (compile-only fixtures), tested (builds); unresolved (hardware) | [Stage 12](2026-12-10_standalone_12_flash_read.md); CI builds | ESP32-S2 hardware |
| Q15 bootloader flash read | Tested (not reproduced); unresolved (cause) | Stub reads at 460800 and 921600 (x3) and a ROM read at 921600 matched hashes ([stage 12](2026-12-10_standalone_12_flash_read.md)); the backlog item is closed as not reproduced | A recurrence: keep `--trace`, repeat with `--no-stub`, capture USB at the failing packet |
| Q16 delivered-software regression | Physically qualified (routes); unresolved (HW-01) | [2 November](2026-11-02_standalone_14_bench_regression.md): routes pass, one persistent RUNNING at 1,000 increments/s | See HW-01 |
| Bench regression after stage 14 | Physically qualified for each recorded image | [16 November](2026-11-16_hil_regression.md); [wired bench 01](2026-11-18_wired_bench_01_baseline.md), [20](2026-11-26_wired_bench_20_soak_regression_closeout.md) (57-row [matrix](2026-11-26_wired_bench_20_coverage_matrix.md), K1); image Q (`e64313c`) 573/573 ([stage 17](2026-12-10_standalone_17_application_cleanup.md)); G2 on image U (`3b4fb17`, [stage 18](2026-12-09_standalone_18_application_api.md)); image V (`c7699d0`) baseline 573/573 before and after ([stage 09](2026-12-10_standalone_09_exception_examples.md)) | The release commit needs its own image and short regression (stage 19 block 5). The IDF image was built in CI only for stage 09 |
| FieldCore correction | Implemented in FieldCore (consumer); pin unchanged | `origin/rodtester` `ada4482e` pins v1.0.0 = `4125a09` (`config/build_profiles.json`, `scripts/prepare_rodtester_host_dependencies.py`); main `0eafc67` is 363 commits after it; [handoff](../fieldcore_handoff.md) | Consumer work in FieldCore: a pin update, `SAVE_QUIET_US` when RodTester adds a save, RT-LIB-04 reply timing, the selected backend's RX closure timing, and physical qualification (18b/19b/20b, 21/22) |
| A-04 home poll budget | Implemented, tested, physically qualified (tested methods) | Home uses `moveTimeoutMs` and `runningPollIntervalUs`; 10 s search fixture; every moving branch sampled RUNNING in [wired bench 12](2026-11-19_wired_bench_12_switch_homing.md) | None. A delayed or missing RUNNING still uses the initial poll budget; this was not seen and stays a documented limit |
| A-08 qualification routes | Implemented, tested, physically qualified | 15 host-only routes; `qualification_routes_app_test`; velocity and position-clear routes on drives 1, 2 and 4 ([16 November](2026-11-16_hil_regression.md)) | None |
| A-09 start-speed relation | Implemented, tested, physically qualified | `installPositionStartSpeedRelation`; `startSpeedRelationRestoresMoves`; [2 November](2026-11-02_standalone_14_bench_regression.md) | None. Boot keeps the raw-word policy and a profile restore revokes the relation (documented). Scaling: N04 |
| A-10 bench constants | Implemented | Stage 17 block 5: `ACTION_POLL_US`, `SETTINGS_UPDATE_US`, refused-bit masks with `static_assert` | None |
| H-02 home completion assumptions | Implemented, tested, physically qualified (tested methods); unresolved (named cases) | [Stage 05 H-02 recheck](2026-12-01_standalone_05_homing.md) | The input level for a home input (partial), the X0 and X3 power-up functions, and `home 35` completion from a homed state ([O7h on 15 December](2026-12-15_existing_bench_leftovers.md) measured about 13 ms on Y0, serial duration unknown). Physical switches |
| H-04 method 18 captions | Implemented, tested, physically qualified (host-driven switches) | Positive limit, function 2, no index ([stage 05](2026-12-01_standalone_05_homing.md) H11) | None on `0x0029` |
| K-01 endpoint tolerance | Implemented (exact matching), tested; unresolved | `positionMismatch`; `testRunningCompletionReportsEndpointMismatch`; [08 disposition](2026-12-10_standalone_08_disposition.md) | Independent shaft instrument (stage 08 BLOCKED) |
| K-04 target range | Implemented, tested | `targetInRange`/`targetBitsInRange` (`Position.cpp`); [target range](../ess_position.md#target-range) | None. The symmetric bound is a conservative reading of the malformed p70 row; a change needs a vendor answer |
| V-01 power-up input functions | X1 observed on drives 1, 2 and 4 and X2 on drive 4. X0 and X3 unresolved | Wired bench 11 L1/L3; [owner session 3](2026-12-09_owner_session_3.md): X1 stopped moves after a power cycle with no I/O write | X0 and X3 power-up functions not observed |
| R-08 profile target refusal | Implemented, tested | `target_range` named before TX for candidate and restore ([stage 02](2026-11-15_standalone_02_profile_staging.md)); raw words stay readable | None |
| R-13 home diagnostics | Tested (pinned); deferred | `homeInstallRowsWithoutNamedReads` in `qualification_routes_app_test` pins five differences ([stage 17](2026-12-10_standalone_17_application_cleanup.md)) | A fix changes console diagnostics and needs its own decision (backlog) |
| R-14 stack measurement | Tested, physically measured; deferred | Group report 1,108/1,220 bytes; image Q 8,452 bytes of 16 KiB free after a soak smoke and PV3n | Large console frames (`reportTraffic` 1,264 bytes and others) and the changed worst-case pressure paths are not measured; a 12 KiB stack stays deferred (backlog) |
| R-16 home rate policy | Implemented, tested; unresolved (physical rate) | Stage 16b: `word * subdivision <= 50000 * 60` | Physical rate qualification needs a shaft instrument (stage 08) |
| R-17 release after a failed stop | Implemented, tested, physically qualified (one case) | Stage 15b; wired bench 16 F2 (19 November, drive 4): release observed, enable and alarm clear refused `axis_conflict` until `stop fast`, check move 199 of 200 ([report](2026-11-19_wired_bench_16_alarms_and_failures.md)) | F3 (input stop of a creeping drive) not run: the interlock has no row for it. Audit item F3 (negative-test isolation) is in the backlog |
| R-18 retained results | Implemented (documented bounded storage) | Correlated results need an explicit release; harness scripts release each result | None |
| C2 home budget | As A-04 | As A-04 | As A-04 |
| C7 exact-zero home guard | Implemented, tested, physically qualified | Methods 33/34/35 ([2 November](2026-11-02_standalone_14_bench_regression.md)); auxiliary 7 10/10 ([wired bench 12](2026-11-19_wired_bench_12_switch_homing.md)) | None. No tolerance is qualified, and none is inferred by analogy |
| C8 HOMED observation | Implemented, tested, physically qualified; unresolved (homed-state repeat) | HW-11 fix; [stage 05](2026-12-01_standalone_05_homing.md) | `home 35` completion from a homed state: the later [15 December output pulse](2026-12-15_existing_bench_leftovers.md) cannot establish serial renewal |
| C12 internal-only callbacks | Implemented, tested, physically qualified (G2); deferred (console callers) | [Stage 18](2026-12-09_standalone_18_application_api.md) exports; G2 on image U | Deferred: console `move`, `home`, `position interrupt` and `motion-profile stage` still call the internal admissions (new backlog row) |
| C13 input facts | Implemented, tested, physically qualified | `driverInputsQualified` removed in `469791c`; per-terminal I/O facts and connected-terminal setters ([wired bench 03](2026-11-18_wired_bench_03_connected_setters.md) S01-S13) | None |
| C13 timing fields | Implemented (compatibility field kept by design) | `ProbeApp.cpp` publishes `timingQualified = false`; `TIMING_UNQUALIFIED` stays reserved; protocol 3 unchanged in [stage 17](2026-12-10_standalone_17_application_cleanup.md) | None. The field does not show qualified wire timing; removing it changes protocol 3 and needs a separate contract decision |
| M-02 console dispatch length | Implemented, tested | `genericRoute` split; image Q regression | None |
| M-03 action and delivery branches | Implemented, tested | `absorbTypedRead`, `absorbProbe`, `txAcceptedEffects` | None |
| M-04 readiness and simple motion | Implemented (bounded), tested | `inputActive` template; splits at operation boundaries | None |
| M-05 request and capacity checks | Implemented where equal; deferred | `freeRecord`, `passiveInputEvidence` | `BusRequest` fill sites differ (backlog) |
| M-06 console reporting and slots | Implemented where equal; deferred | `reportSlot`, `reportFamilyResult` | `motionProfileRoute`/`homeRoute` start pattern differs (backlog) |
| M-07 constants | Implemented | Named constants (A-10) | None |
| M-08 test fixtures and CRC | Implemented, tested; deferred | `test/TestCrc.h`. Before the change, 19 of 23 converted suites still passed with a wrong production CRC; after it, all 23 fail | Remaining production-CRC sites move when those suites are touched (backlog) |
| M-09 parameter wrappers | Implemented where equal | `parameterRead` uses `selectedAddress()`; frame 768 to 80 bytes | None |
| M-10 host and CMake repetition | Implemented, tested | `APP_SUITES`, `APP_SOURCES`, `SHARED_NATIVE`; identical `ctest -N -V` list | None |
| M-11 prose | Implemented | `architecture.md`, `esp_idf_probe.md` | None |
| M-12 local readability | Partly implemented; deferred | [Stage 17](2026-12-10_standalone_17_application_cleanup.md) | The rest of M-12 (backlog) |
| HW-01 low-rate persistent RUNNING | Unresolved; FAIL retained | [2 November](2026-11-02_standalone_14_bench_regression.md#the-failure); R1 NOT REPRODUCED in 24 tries on drive 4 ([owner session 2](2026-12-05_owner_session_2.md)) | Supply voltage and continuous status at a recurrence |
| HW-02 controller reset did not clear the drive | Retained observation | 2 November | None. A controller reset is not motor recovery |
| HW-03 power cycle cleared the drive | Retained observation | 2 November | None. No general recovery recipe from one event |
| HW-04 release/enable on a healthy drive | Physically qualified (stated envelope) | 1 s enable guard; wired bench 16 | None |
| HW-05 stored relative retrigger | Physically qualified (ACK-only) | [Wired bench 09](2026-11-19_wired_bench_09_input_and_serial_starts.md) | See N05 remainder |
| HW-06 home 33/34/35 | Physically qualified | [2 November](2026-11-02_standalone_14_bench_regression.md); [wired bench 12](2026-11-19_wired_bench_12_switch_homing.md) | None |
| HW-07 stop during a home search | Physically qualified (serial stop); unresolved (input stop, timing) | Method 34 (2 November); wired bench 12 H7 | A home whose polls miss a short stop input polls to its deadline (backlog row). Electrical stop latency needs an analyzer |
| HW-08 serial alarm clear | Physically qualified (alarm 5); unresolved (alarms 1-3) | Wired bench 16 G1, A1-A3 | Alarms 1-3 not run: a phase fault, overvoltage beyond the TVS rating, a separate supply |
| HW-09 ramp units | Physically qualified (ramp word = ms to full speed, drives 1 and 2); unresolved (ACCELERATION policy) | [Wired bench 14](2026-11-19_wired_bench_14_velocity_jog_pv.md) | The ACCELERATION policy needs a shaft instrument |
| HW-10 restart control | Retained boundary | No software restart command and no remote power control | The owner power-cycles on request |
| HW-12 USB output stall | Unresolved | See Q12 | A recurrence with the stall capture |
| HW-13 negative values | Implemented, tested, physically qualified | Direct targets (3 November), PT targets ([wired bench 21](2026-12-10_wired_bench_21_signed_records.md)), home offsets (wired bench 10, 12), velocity (16 November) | None on `0x0029` |
| HW-14 late stop-normal creep | Implemented (50,000 increments/s ceiling), physically qualified; unresolved (drive defect) | [Stop normal study](2026-11-04_stop_normal_rate_ceiling.md); F1 reproduction ([wired bench 16](2026-11-19_wired_bench_16_alarms_and_failures.md)) | Vendor answer (bundle prepared, not sent); F3 not run |
| HW-15 enable settling | Implemented (1 s guard, alarm-clear wait), physically qualified (one drive, A3); unresolved (other starts) | Wired bench 16 A3; [wired bench 19](2026-11-23_wired_bench_19_multi_drive_remaining.md) E1 NOT RUN | Home and velocity starts and other drives or firmware. E1 needs a boot-time wait option in `ApplicationOptions` and a second image |
| Fixed, no remainder | Implemented, tested | A-01, A-02, A-03, A-05, A-06, A-07, the other four A-10 items (default image, interrupt recycling, dropped second stop, poll option), A-11, H-01 (conservative policy kept, R-11), H-03, K-02, K-03, K-05..K-10, R-01..R-07, R-09..R-12, R-15, C1, C3..C6, C9, C10, C11, C14, M-01, HW-11 ([revalidation](2026-11-15_standalone_audit_revalidation.md)) | None |

Counts (a row can carry several states):

- 75 rows: 9 N, the N05 remainder, 16 Q, the bench regression, the FieldCore
  correction, 46 runtime-audit rows and one row for the fixed findings.
- No row marks blocked work complete.
- Unresolved, with the exact dependency in the row (33): N04, N05 remainder,
  N06, N08, N09, Q01-Q16 (Q12 and Q15 for their cause only), H-02, K-01,
  V-01, R-16, C8, HW-01, HW-07, HW-08, HW-09, HW-12, HW-14 and HW-15.
- Deferred, with a backlog row (7): R-13, R-14, C12 (console callers), M-05,
  M-06, M-08 and M-12.
- The bench regression row is physically qualified for each recorded image.
  See the stage 19 verification above for the release regression.

Historical results that stay as recorded: the record 1 shared-start FAIL, the
P3 FAIL at order 1 (wired bench 10), the HW-01 failure, the C2 38400 FAIL
before D17, the 8E1 FAIL on image S, the T12 encoder FAIL, the R2A brake FAIL,
and every failed aggregate in the wired bench set.

## FieldCore check (read-only)

- No FieldCore ref was fetched. The commands were `git --no-optional-locks`
  `log`, `grep`, `rev-list` and `diff --stat`. One earlier plain `git status`
  could refresh its index stat cache; no tracked content changed.
- The sibling checkout is on `main` (`34592b5f`, 8 December). `main` has no
  motor integration: `Rs485MotorModule` is absent there.
- The local `rodtester` ref is at `bb9d9178` (7 December) and `origin/rodtester`
  at `ada4482e` (10 December). Both pin
  `https://github.com/janhavelka/MotorControl-RS.git#v1.0.0` with commit
  `4125a092d91b4b6423d1664ee51fff209110006f`, in `config/build_profiles.json`
  and `scripts/prepare_rodtester_host_dependencies.py`.
- `v1.0.0` resolves to `4125a09` here, which is an ancestor of `0eafc67`, 363
  commits earlier. None of the standalone main changes after 1.0.0 are in the
  pin. Examples: `ba36fa3` and `d6bd1cd` (post-save quiet time), `e57ea1e` and
  `ec30d01` (first-reply gap, example adapter), `11b8ef3` (one-request state
  read), signed PT targets and the stage 09 exception route.
- Since `82866a9`, the last recorded check, `origin/rodtester` has five
  commits and none touches `src`, `include`, `config` or `scripts`. RodTester
  still has no save, factory restore or communication write, so the quiet-time
  rule is not yet needed there. RT-LIB-04 (reply timing and one speed per bus)
  is recorded in its `docs/guidelines/open_questions.md`.

## Contradictions found and fixed

- Backlog:
  - The header said "reviewed on 15 November" and listed standalone 17 as
    active. 17 was complete; the active list now names 08, 09, 12 and 19.
  - "release after a genuinely failed stop remains NOT RUN (wired bench 16)".
    Wired bench 16 F2 ran it on 19 November; the row now records the result.
  - "Stage 14 remains PARTIAL". The stage README records 14 as COMPLETE and
    archived, with HW-01 in its own row; the backlog now says the same.
  - The stage 18 handoff to 17 (console calls to the exports) was tracked
    nowhere. It is now a backlog row.
  - The stage 09 bench tools lacked `read-exception` at this checkpoint.
    The backlog records the subsequent host and decoder work.
- Roadmap: block 2 said G2 "waits" and block 3 linked the 17 prompt as
  pending. Both are done (10 December).
- Prompt index: the standalone row named 18 as "ready now" and the wired bench
  row named 21 as "ready now". Both had finished.
- Unattended queue: rows 15 (17) and 19 (13) are now COMPLETE. Rows 9 (08) and
  13 (12) are now Blocked and row 10 (09) In progress, each with its evidence.
- [1.0.0 scope](../releases/1.0.0.md): added a dated note that method 18 and
  signed stored targets came after 1.0.0. The earlier text is unchanged.
- FieldCore handoff: the recheck date, the branch note (the motor sources are
  on `rodtester`, not `main`), and that the pin lacks the main changes.

Noted, not changed:

- At closeout the audit map's "Current routing" paragraph and N06/N09 rows named owners
  from before the 8 December archive (standalone 03 and 06, "prompt 17"). The
  map was left as written during closeout. Its subsequent annotations
  distinguish the later assignments.
- `58c9046` changed one catalogue description string in the generated
  `src/profiles/ess_rs/Registers.cpp`. The generator check passes, and
  exact-commit CI passed on `58c9046` (run 48593911385) and `0eafc67` (run
  48594127771), all four jobs.
- Gap owners in `ess_rs_operations.json` were ambiguous between sets.
  The [20 December inventory](2026-12-20_ess_01.md) maps the four IDs
  to the current ESS driver assignments.

## Release follow-up

Stage 19 was awaiting the owner's version and release decision on
10 December. The [compatibility review](2026-12-10_release_compatibility.md#resolution-11-december-2026)
records the decision and the two interface repairs. The
[1.1.0 scope](../releases/1.1.0.md) and [release verification](2026-12-11_release_1.1.0.md)
record the release, its bench checks and exclusions. Later evidence
does not extend the qualification of that tag. FieldCore pin updates
belong to the consumer.

## Checks

Run on the final tree of this stage (`0eafc67` plus the uncommitted
documentation and JSON changes):

| Command | Result |
| --- | --- |
| `python scripts/check_ess_operations.py` | PASS, exit 0 (summary above) |
| `python scripts/generate_ess_registers.py --check` | PASS: `ESS catalogue checked: 221 descriptors, 242 words` |
| `python scripts/check_repository.py` | PASS: `references: PASS`, `docs: PASS`, `metadata: PASS` |
| `python scripts/check_promptset.py` | PASS: `ess_wired_bench: PASS (0 problems)` |
| `git diff --check` | PASS: no whitespace errors (line-ending warnings only). The three new untracked files were checked separately: no trailing whitespace, final newline present |
| `python test/operations_inventory_test.py`, `python test/coverage_matrix_test.py` | PASS: 40 and 6 tests |

`scripts/verify.py --mode quick` was not run. No code, build, test or
generated file changed. CI was not dispatched for this documentation and
ledger change.
