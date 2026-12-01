# Source audit and finding map, 2026-10-23

**Status: PROCESSED - 15 November 2026.** Findings were rechecked in the
[revalidation report](../../reports/2026-11-15_standalone_audit_revalidation.md).
Corrections are applied and remaining work has prompt owners. The promptset
remains PARTIAL; processed does not mean all findings are resolved.

Current routing: N01, N02, N03, N04, N07 and the 27 planned switch methods are
implemented; see the [coverage guide](../../ess_api_cli_coverage.md). Broader
N05 remains PARTIAL under standalone 03. N06, N09, unresolved homing and
physical work retain their owners below. The 2026-10-23 columns are historical;
the [standalone index](README.md) records current stage status. The
[15 November revalidation](../../reports/2026-11-15_standalone_audit_revalidation.md)
checks each remaining software and qualification finding against current code.
N03's candidate/archive route is now software complete; the
[standalone 02 report](../../reports/2026-11-15_standalone_02_profile_staging.md)
retains its checks and pending physical regression. HW-13 qualifies negative active-position
targets and feedback on firmware `0x0029`, not the other paired fields.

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

This is not a claim of physical readiness: current
`ArduinoRs485Backend::readRtu` explicitly leaves closure timing unqualified.
RodTester's selected board/backend and physical qualification remain its
18b/19b/20b and 21/22 work. Do not recreate the module or carry these tasks as
missing standalone-library implementation. The
[consumer handoff](../../fieldcore_handoff.md) records source links and limits.

## Nine gaps at 2026-10-23

> Current: four gaps (`homing_methods_remaining`, `homing_nonzero_offset`, `earlier_collision_access`, `position_interrupt`). N03 candidate staging is implemented.

The [checked ledger](../../reference/ess_rs_operations.json) and
[coverage guide](../../ess_api_cli_coverage.md) retained then nine named gaps, nine
missing read records, two missing write records, three partial write records
and 18 guarded paired writes. These categories overlap; do not add them into a
single count of distinct missing features. Raw codecs/catalogue metadata do
not count as a typed operation or console route.

| ID / ledger gap | Verified behavior and source at 2026-10-23 | Next stage | Current disposition / owner (at `363255a`) |
| --- | --- | --- | --- |
| N01 `velocity_parameter_reads` | [Reads.cpp](../../../src/profiles/ess_rs/Reads.cpp) exposes identity/config/state; [Velocity.cpp](../../../src/profiles/ess_rs/Velocity.cpp) stages supplied JOG words. No standalone typed read of JOG_SPEED/ACCELERATION/DECELERATION. | 01 | Closed: `Reads.cpp:342`; ESS software 02 |
| N02 `homing_parameter_reads` | [Homing.cpp](../../../src/profiles/ess_rs/Homing.cpp) uses supplied prerequisites and staged values, not an independent typed read of auxiliary/method/speeds/ramp/offset. Six missing records, including a two-word offset. | 01 | Closed: `Reads.cpp:355`; ESS software 03 |
| N03 `position_profile_candidate_staging` | [Position.cpp](../../../src/profiles/ess_rs/Position.cpp) already has a caller-supplied typed profile builder. [MotionProfileApp.h](../../../examples/probe_cli/MotionProfileApp.h) restored only its saved original RAM snapshot; arbitrary checked candidate/archive import was absent. | 02 | Closed in software (15 November): `submitProfileCandidate`, ordinary console and host archive route; retained result and fresh prior/write/readback evidence. Hardware remains separate. Historical ledger owner `09/11` is preserved in the operation/report. |
| N04 `position_start_speed_write` | `buildWritePositionProfile` writes 0x0021/5; start speed at 0x0020 is read but not restored/set. [Position.h](../../../include/MotorControlRS/profiles/ess_rs/Position.h) explicitly treats it as an existing qualified prerequisite. | 02 | Closed: setter exists (`DriverSettings.h:266`); ESS software 04. Restore is still five words |
| N05 `position_interrupt` | [Position.cpp](../../../src/profiles/ess_rs/Position.cpp) emits noninterrupting position starts; no typed finite-operation/CLI option for MOTION_COMMAND bit 3. Urgent stop is a different operation. | 03 | PARTIAL: `Position.cpp:33`, `:81-85`; `position interrupt ORIGINAL_ID`. Remainder: standalone 03, dispatched as "N05 evidence" |
| N06 `homing_nonzero_offset` | Resolved at `0x0019` = 0 on `0x0029`: wired bench 10 E1 measured high word first, two's complement; production nonzero offset through containing `0x0031/6` for method 35 + auxiliary 6 and the moving methods (wired bench 12). Order 1 refused (prompt 17); standalone `0x0035/2` stays unreviewed; switch-method offsets ran in wired bench 12 H9 (method 20, ±2000), settled in [stage 05](../../reports/2026-12-01_standalone_05_homing.md). [Standalone 04 report](../../reports/2026-11-30_standalone_04_paired_values.md) | 04,05 | PARTIAL: order 1 after restart (17) remains |
| N07 `homing_auxiliary_write` | Existing home preparation requires independently qualified active auxiliary value 7. No typed setter/CLI route; a HomingContext is not setter coverage. | 05 | Closed: `DriverSettings.h:275`; `home auxiliary`; ESS software 05 |
| N08 `homing_methods_remaining` | `METHODS` implements 33/34/35, marks 27 switch methods UNIMPLEMENTED and five collision/diagram methods UNRESOLVED. Method 18 conflict is retained. External wiring alone would not implement the sequences. | 05 | 31 IMPLEMENTED, 4 UNRESOLVED: method 18 implemented on the positive limit ([stage 05](../../reports/2026-12-01_standalone_05_homing.md)); collision methods and physical work remain |
| N09 `earlier_collision_access` | [Tuning.cpp](../../../src/profiles/ess_rs/Tuning.cpp) rejects unspecified 0x003B/0x003C access. They are not proven aliases of 0x0122/0x0123. | 06 | Unresolved: standalone 06 |

## Other retained findings

“Recorded” below means supported by retained evidence, not reproduced on
2026-10-23. Hardware/source uncertainty is not labelled a proven library bug.

| ID | Finding, evidence and limit | Next stage |
| --- | --- | --- |
| Q01 | All 20 writable pairs have a disposition and the 18 formerly guarded setters are promoted at `0x0019` = 0 (D10): soft limits `0x0037/2`, `0x0039/2` signed (wired bench 10 P1, P4, E3) and sixteen stored PT targets non-negative only (wired bench 13 W0a); [Codec.cpp](../../../src/profiles/ess_rs/Codec.cpp) still rejects other FC10 windows and every paired FC06 half. Order 1 is refused for every pair. Open: stored-target sign (W0b, owner), order 1 after restart (prompt 17), FC10 atomicity (vendor). [Standalone 04 report](../../reports/2026-11-30_standalone_04_paired_values.md), [paired policy](../../ess_pair_writes.md) | 04 |
| Q02 | Shared-start 0-to-1 read back 0 in the [stored-record experiment](../../archive/reports/ess_release_16_2026-10-04.md). Output function 11 and crossmapped actuation remain unresolved in the [I/O contract](../../ess_io.md): p28 ties functions 9-11 to `0x004F`, but p74 defines only terminal bits 0-1 (Bit0 Y0, Bit1 Y1), so how function 11 ('User defined 2') selects a bit is undocumented. No serial settings path creates external selector/trigger edges. | 06 |
| Q03 | [Tuning evidence](../../archive/reports/ess_release_18_2026-10-04.md) records later collision values 0/0 outside documented ranges on firmware 0x0029. [Control evidence](../../archive/reports/ess_release_17_2026-10-04.md) does not qualify current-percentage denominator or physical lock/filter/gain/collision effects. Unknown raw values must survive decoding. | 06,08 |
| Q04 | Reset-like loss of volatile settings occurred above and below 200,000 command increments/s in the [rate investigation](../../reports/2026-10-07_rate_boundary.md). Supply transient versus drive firmware remains unproven. The datasheet's "MAX. INPUT FREQUENCY 200KHZ" row names no input and this product has no step/dir port, so the row neither establishes nor excludes a serial-motion limit. | 07 |
| Q05 | Persistent RUNNING and normal-stop failure have recorded high-speed/subdivision cases in the [completion investigation](../../reports/2026-10-07_position_completion.md). [Conservative defaults](../../reports/2026-10-07_position_limits.md) bound preparation; they are not a firmware repair or universal qualification. | 07 |
| Q06 | Algorithm 3, feedback source/sign/scale, arrival precision, physical speed/ramp and negative-velocity interpretation need independent shaft evidence. [Cross-platform audit](../../archive/reports/ess_release_25_26_audit_2026-10-05.md) records two 100-command moves with raw delta 99; this alone is not a conversion bug. [Velocity.cpp](../../../src/profiles/ess_rs/Velocity.cpp) explicitly guards unqualified sign/ramp inputs. | 08 |
| Q07 | Physical angle/travel equivalence, origins/clear, loaded motion and external homing/I/O need an actual mechanism/fixture. Pure conversions and free-shaft runs cannot prove them. RodTester-specific product testing stays in FieldCore. | 05,08 |
| Q08 | [Runner contract](../../runner.md), [UART adapter](../../../examples/common/Esp32S3Uart.cpp) and [capture report](../../archive/reports/ess_release_04_2026-10-04.md) retain electrical TX/RX/DE, final stop-bit, FIFO/watermark, echo, turnaround and load/CPU qualification gates. Cache-off capture is explicitly unsupported. | 09 |
| Q09 | [Frame matrix](../../archive/reports/ess_release_29_2026-10-05.md#frame-size-qualification-matrix) leaves five-byte exceptions and FC10 0x0024/2, 0x001D/3, 0x0031/6 without complete physical frame/timing qualification. A later 0x0024/2 selective-update functional pass exists in the [repeat-motion report](../../archive/reports/2026-10-05_repeat_motion_timing.md); “never worked on hardware” would be false. | 09 |
| Q10 | [Mismatched-tuple audit](../../archive/reports/ess_release_19_audit_2026-10-04.md), [`ess_release_26`](../../archive/reports/ess_release_26_2026-10-05.md) and [`ess_release_25_26_audit`](../../archive/reports/ess_release_25_26_audit_2026-10-05.md) retain F9/E5/raw UART-error questions. Alternate tuples, duplicate physical responders and watchdog interactions need exact-fixture evidence; a valid reply cannot rule out duplicate responders. | 09,10 |
| Q11 | Controlled wire faults, lost ACK, late replies, partial setup and reconnect/restart remain physical gates. [Communication](../../ess_communication.md) and [persistence](../../ess_persistence.md) have bounded software; actual restart durability needs restart control, full backup and verified restoration. Do not report these APIs as absent. | 10 |
| Q12 | [Overnight investigation](../../reports/2026-10-07_overnight_hil.md) captures a lost-TX-wakeup stall, proves one matching HWCDC race in a deterministic experiment and replaces HWCDC with the shared IDF driver. The actual trigger was not traced and the replacement is not overnight-qualified. The earlier no-dump stall remains unattributed. Renewed overnight qualification is due; four accumulated active hours in a narrower envelope are not that rerun. | 11 |
| Q13 | Incoming USB saturation remains unqualified: the pinned SDK exposes no RX-ring overflow indication, so console discard counts do not establish loss-free transport. Keep explicit inconclusive outcomes. | 11 |
| Q14 | S2 core/portable application builds are compile evidence; S2 physical UART and other SDKs remain unqualified. [Platform report](../../archive/reports/ess_release_26_2026-10-05.md) qualifies only the recorded S3 paths. | 12 |
| Q15 | [Platform-scope audit](../../archive/reports/2026-10-03_platform_scope_audit.md) records esptool 5.3.0 flash-read truncation at 188,416 bytes. Firmware is not running in bootloader mode; no MotorControl runtime defect is established. | 12 |
| Q16 | Added 2 November 2026. The short regression of delivered software that AGENTS requires [ran the same day](../../reports/2026-11-02_standalone_14_bench_regression.md). Its routes pass; one persistent RUNNING failure at 1,000 increments/s stays unresolved. | 14 |

## Findings not carried as unfinished implementation

The seven archived maintainability stages are complete at their documented
seams. Further console/session/host-validator refactoring is optional new work.
Native-IDF S3, portable packages, motion/stop and bounded communication/persistence
already exist; retain their tests rather than rewrite them. Same-endpoint live
velocity changes, queued paths, blending and coordinated axes remain unsupported
capabilities, not promises in this set. New motors/profiles and a separate
CANopen library need an explicit future target. Release publication requires
its own scope and exact-artifact checks; this audit does not request a new tag.

The source-backed correction and all retained gaps above are reflected in the
[backlog](../../backlog.md), [roadmap](../../roadmap.md) and numbered stages.
