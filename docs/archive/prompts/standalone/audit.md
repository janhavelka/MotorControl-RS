# Source audit and finding map, 2026-10-23

The [15 November revalidation](../../../reports/2026-11-15_standalone_audit_revalidation.md)
checked the 23 October findings. The [10 December closeout](../../../reports/2026-12-10_standalone_closeout.md#evidence-table)
traces each N and Q item to implementation, tests and remaining limits.
The stage numbers below are historical. The [backlog](../../../backlog.md)
and [ESS driver assignments](../../../prompts/ess_driver/README.md) track
further work.

## Baseline and method

MotorControl-RS main was fetched and synchronized at
`5da4ba7f13be457ea7bf9706ffd7d546821669c7`. Read-only FieldCore-node inspection
observed rodtester at `da94ed5280ed42ee3a55e0d977f9cb6565c56b51`; that checkout
was advancing concurrently. No FieldCore files were changed and its tests were
not rerun for this audit.

Reviewed the installed API and implementation paths for reads, position,
velocity, homing, settings, segments, tuning, communication/persistence and
codecs, plus standalone profile restoration, owner/runner/UART evidence and
corresponding native/application tests. Reconciled the checked operation ledger,
paired-write policy and current backlog with those paths and dated reports.
This is a source/test audit of the reported work, not a new physical experiment
or a claim that every possible defect has been excluded. Existing manual
ambiguities remain unresolved; this audit does not newly qualify their semantics.

Fresh baseline and final documentation verification:
`python scripts/verify.py --mode quick --build-dir build/audit_20261023_final`
**PASS**, 78/78 registered tests at that commit, all 15 verifier steps, source and installed
package consumers, strict public headers, generated data, reference checks and
codec symbol checks. Logs are local under that build directory. Firmware/HIL
were NOT RUN for this documentation preparation. No new executable-core defect
was established by this review or those tests.

## Corrected finding: FieldCore integration already exists

The previous blanket claim that the FieldCore motor device did not exist was
stale. Actual sources contain `Rs485MotorModule`, typed motor commands/results,
ESS read/move/action contexts, urgent-stop handling and runtime delivery tests.
`Rs485OwnerTransaction.h` has **21 TX bytes**, 192 RX bytes, explicit RTU
completion/echo policy and immutable microsecond timing/identity fields.
`test_rs485_task_fake.cpp` covers maximum requests, cancellation, interrupted
moves/stop, exact result retrieval and uncertainty. RodTester host applications
are implemented; its dependency is v1.0.0 at
`4125a092d91b4b6423d1664ee51fff209110006f`, not this checkout's main tip.

`ArduinoRs485Backend::readRtu` leaves receive closure timing unqualified.
RodTester's selected board/backend and physical qualification remain its
18b/19b/20b and 21/22 work. Do not recreate the module or carry these tasks as
missing standalone-library implementation. The
[consumer handoff](../../../fieldcore_handoff.md) records source links and limits.

## Nine gaps at 2026-10-23

> Current: four gaps (`homing_methods_remaining`, `homing_nonzero_offset`, `earlier_collision_access`, `position_interrupt`). N03 candidate staging is implemented.

The [checked ledger](../../../reference/ess_rs_operations.json) and
[coverage guide](../../../ess_api_cli_coverage.md) then listed nine gaps, nine
missing read records, two missing write records, three partial write records
and 18 guarded paired writes. These categories overlap; do not add them into a
single count of distinct missing features. Raw codecs/catalogue metadata do
not count as a typed operation or console route.

| ID / ledger gap | Finding at 2026-10-23 | Original stage | Later evidence and remaining limits |
| --- | --- | --- | --- |
| N01 `velocity_parameter_reads` | [Reads.cpp](../../../../src/profiles/ess_rs/Reads.cpp) exposes identity/config/state; [Velocity.cpp](../../../../src/profiles/ess_rs/Velocity.cpp) stages supplied JOG words. No standalone typed read of JOG_SPEED/ACCELERATION/DECELERATION. | 01 | Implemented as `prepareVelocityParameters` in [Reads.cpp](../../../../src/profiles/ess_rs/Reads.cpp) |
| N02 `homing_parameter_reads` | [Homing.cpp](../../../../src/profiles/ess_rs/Homing.cpp) uses supplied prerequisites and staged values, not an independent typed read of auxiliary/method/speeds/ramp/offset. Six missing records, including a two-word offset. | 01 | Implemented as `prepareHomingParameters` in [Reads.cpp](../../../../src/profiles/ess_rs/Reads.cpp) |
| N03 `position_profile_candidate_staging` | [Position.cpp](../../../../src/profiles/ess_rs/Position.cpp) already has a caller-supplied typed profile builder. [MotionProfileApp.h](../../../../examples/probe_cli/MotionProfileApp.h) restored only its saved original RAM snapshot; arbitrary checked candidate/archive import was absent. | 02 | [Candidate staging](../../../reports/2026-11-15_standalone_02_profile_staging.md) uses `submitProfileCandidate`, the ordinary console and host archive. The [16 November regression](../../../reports/2026-11-16_hil_regression.md) exercised equal and changed candidates and restored the original. |
| N04 `position_start_speed_write` | `buildWritePositionProfile` writes 0x0021/5; start speed at 0x0020 is read but not restored/set. [Position.h](../../../../include/MotorControlRS/profiles/ess_rs/Position.h) explicitly treats it as an existing qualified prerequisite. | 02 | [preparePositionStartSpeed](../../../../include/MotorControlRS/profiles/ess_rs/DriverSettings.h) sets it separately. Profile restoration writes five words |
| N05 `position_interrupt` | [Position.cpp](../../../../src/profiles/ess_rs/Position.cpp) emits noninterrupting position starts; no typed finite-operation/CLI option for MOTION_COMMAND bit 3. Urgent stop is a different operation. | 03 | [Stored-profile retrigger](../../../reports/2026-11-29_standalone_03_n05_evidence.md) implemented. [Replacement isolation and completion evidence](../../../ess_position.md#remaining-replacement-work) remain open |
| N06 `homing_nonzero_offset` | No verified nonzero offset interpretation. | 04,05 | [Order-0 offsets](../../../ess_homing.md#nonzero-home-offset) use `0x0031/6`. Wired bench 10 tested method 35 with auxiliary 6 and wired bench 12 tested method 20. [Owner session 2](../../../reports/2026-12-05_owner_session_2.md) measured position reads after a restart at order 1. This did not qualify offset writes. Order 1 and standalone `0x0035/2` remain refused |
| N07 `homing_auxiliary_write` | Existing home preparation requires independently qualified active auxiliary value 7. No typed setter/CLI route; a HomingContext is not setter coverage. | 05 | Implemented as [prepareHomingAuxiliary](../../../../include/MotorControlRS/profiles/ess_rs/DriverSettings.h) and `home auxiliary` |
| N08 `homing_methods_remaining` | `METHODS` implements 33/34/35, marks 27 switch methods UNIMPLEMENTED and five collision/diagram methods UNRESOLVED. Method 18 conflict is retained. External wiring alone would not implement the sequences. | 05 | 31 IMPLEMENTED, 4 UNRESOLVED: method 18 implemented on the positive limit ([stage 05](../../../reports/2026-12-01_standalone_05_homing.md)); collision methods and physical work remain |
| N09 `earlier_collision_access` | The [tuning API](../../../../src/profiles/ess_rs/Tuning.cpp) had no typed route for `0x003B/0x003C`. Their relationship to `0x0122/0x0123` was unclear. | 06 | [T14](../../../reports/2026-12-04_ess_core_gaps.md) read 200/50 on drives 1, 2 and 4. Meaning, aliasing and write access remain unresolved |

## Other retained findings

These entries include follow-up evidence through December. A later pass
does not identify the cause of an earlier failure.

| ID | Finding, evidence and limit | Original stage |
| --- | --- | --- |
| Q01 | All 20 writable pairs have a disposition and the 18 formerly guarded setters are promoted at `0x0019` = 0 (D10): soft limits `0x0037/2`, `0x0039/2` signed (wired bench 10 P1, P4, E3) and sixteen stored PT targets (wired bench 13 W0a, signed by wired bench 21 W0b/W0c); [Codec.cpp](../../../../src/profiles/ess_rs/Codec.cpp) still rejects other FC10 windows and every paired FC06 half. Typed pair writes refuse order 1. N06 covers a position read after restart, which does not establish order-1 write interpretation or FC10 atomicity. [Standalone 04 report](../../../reports/2026-11-30_standalone_04_paired_values.md), [paired policy](../../../ess_pair_writes.md) | 04 |
| Q02 | [Record 1](../../../reports/2026-11-16_unattended_bench_tests.md#shared-start-speed-record-1-the-4-october-fail-reproduced) still read 0 after a source-confirmed write. Records 2 and 16 stored their values. [Output 11](../../../reports/2026-11-19_wired_bench_06_outputs.md) followed reserved bit 2 on Y0. Production admission remains refused. | 06 |
| Q03 | [Tuning evidence](../../reports/ess_release_18_2026-10-04.md) recorded 0/0 outside the printed collision ranges. [Wired bench 15](../../../reports/2026-11-19_wired_bench_15_control_tuning.md) verified 200/50 and exact restoration. Physical collision effects and the percentage base remain unresolved. | 06,08 |
| Q04 | Reset-like loss of volatile settings occurred above and below 200,000 command increments/s in the [rate investigation](../../../reports/2026-10-07_rate_boundary.md). Supply transient versus drive firmware remains unproven. The datasheet's "MAX. INPUT FREQUENCY 200KHZ" row names no input and this product has no step/dir port, so the row neither establishes nor excludes a serial-motion limit. | 07 |
| Q05 | Persistent RUNNING and normal-stop failure have recorded high-speed/subdivision cases in the [completion investigation](../../../reports/2026-10-07_position_completion.md). [Conservative defaults](../../../reports/2026-10-07_position_limits.md) bound preparation; they are not a firmware repair or universal qualification. | 07 |
| Q06 | [Two raw deltas of 99](../../reports/ess_release_25_26_audit_2026-10-05.md) for a request of 100 do not by themselves establish a conversion defect. [Camera trials](../../../reports/2026-12-16_camera_campaign_2.md) measured velocity sign and ramps on selected drives. At 3000 rpm the camera aliased. The results do not resolve algorithm 3 or calibrate feedback. | 08 |
| Q07 | [Device clear](../../../reports/2026-12-21_ess_03.md) and [host-driven homing](../../../reports/2026-12-01_standalone_05_homing.md) have bench evidence. Loaded travel and real switches require their own mechanism. RodTester product testing stays in FieldCore. | 05,08 |
| Q08 | [Runner contract](../../../runner.md), [UART adapter](../../../../examples/common/Esp32S3Uart.cpp) and [capture report](../../reports/ess_release_04_2026-10-04.md) retain electrical TX/RX/DE, final stop-bit, FIFO/watermark, echo, turnaround and load/CPU qualification gates. Cache-off capture is explicitly unsupported. | 09 |
| Q09 | The [October frame matrix](../../reports/ess_release_29_2026-10-05.md#frame-size-qualification-matrix) predates the [five-byte FC03 exception](../../../reports/2026-12-10_standalone_09_exception_examples.md) and functional FC10 trials. Independent electrical timing remains open. | 09 |
| Q10 | [Mixed-rate traffic](../../../reports/2026-12-07_bus_faults.md) and [failed foreign-tuple scans](../../../reports/2026-12-10_owner_session_4.md#s3-discovery) have separate evidence. They do not identify every historical F9/E5 byte or rule out duplicate responders. | 09,10 |
| Q11 | [Saved fields](../../../reports/2026-12-05_owner_session_2.md), [address and format restoration](../../../reports/2026-12-10_owner_session_4.md) and [link loss](../../../reports/2026-11-20_wired_bench_18_link_loss_and_host_faults.md) were exercised in named cases. [Factory restore](../../../ess_persistence.md) remains refused by the standalone application. | 10 |
| Q12 | The [HWCDC investigation](../../../reports/2026-10-07_overnight_hil.md) identified a lost TX wakeup and reproduced a matching race. Its actual trigger and the earlier stall remain unattributed. The [8 h test](../../../reports/2026-11-16_unattended_bench_tests.md) and [segmented K1 run](../../../reports/2026-11-26_wired_bench_20_soak_regression_closeout.md) passed. They did not explain [HW-12](../../../reports/2026-11-02_standalone_promptset_audit.md#overnight-stress-run-2-3-november-2026). | 11 |
| Q13 | Incoming USB saturation remains unqualified: the pinned SDK exposes no RX-ring overflow indication, so console discard counts do not establish loss-free transport. Keep explicit inconclusive outcomes. | 11 |
| Q14 | S2 core/portable application builds are compile evidence; S2 physical UART and other SDKs remain unqualified. [Platform report](../../reports/ess_release_26_2026-10-05.md) qualifies only the recorded S3 paths. | 12 |
| Q15 | [Platform-scope audit](../../reports/2026-10-03_platform_scope_audit.md) records esptool 5.3.0 flash-read truncation at 188,416 bytes. [Stage 12](../../../reports/2026-12-10_standalone_12_flash_read.md) did not reproduce it. No MotorControl runtime defect was established. | 12 |
| Q16 | Added 2 November 2026. The short regression of delivered software that AGENTS requires [ran the same day](../../../reports/2026-11-02_standalone_14_bench_regression.md). Its routes pass; one persistent RUNNING failure at 1,000 increments/s stays unresolved. | 14 |

## Findings not carried as unfinished implementation

The seven archived maintainability stages are complete at their documented
seams. Further console/session/host-validator refactoring is optional new work.
Native-IDF S3, portable packages, motion/stop and bounded communication/persistence
already exist. Same-endpoint live velocity changes, queuing, blending and
synchronized trajectories are outside this set. The [later release](../../../releases/1.2.0.md)
includes group operations and the two Lichuan software profiles.
CANopen belongs in MotorControl-CAN.
