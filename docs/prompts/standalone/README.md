# Standalone ESS completion and qualification

Prepared 2026-10-23; status reviewed 2026-12-10. **Stages 01-05 and 13-18 are
COMPLETE; 06, 07, 10 and 11 are SUPERSEDED. Fourteen are
[archived](../../archive/README.md#archived-instructions) (13 stays here until
19 uses it). 09 and 12 are PARTIAL, 08 is BLOCKED and 19 is NOT STARTED.** The
[closeout](../../reports/2026-12-10_standalone_closeout.md) traces every finding
to its evidence or unmet dependency. Every open item of the archived stages has a row in the
[backlog](../../backlog.md) or a case in the active
[wired bench set](../ess_wired_bench/README.md).

The [15 November revalidation](../../reports/2026-11-15_standalone_audit_revalidation.md)
checks the old findings against current code; a historical finding is not
proof that the defect still exists. N01, N02, N03, N04, N07 and the 28 switch
methods (method 18 since stage 05) are implemented; the N05 remainder (race without a
fresh sample, staging isolation, completion witness) is a backlog item. The [delivery reports](../../reports/README.md) retain tests
and CI evidence.

Read the [audit](audit.md) and [execution contract](execution_contract.md) with
each dispatched prompt. This set covers the reusable MotorControl-RS library,
standalone owner/application, Arduino/native-IDF examples and their tools.
RodTester already integrates the library in FieldCore-node; its selected board,
backend qualification and loaded product tests belong there. See the
[current consumer handoff](../../fieldcore_handoff.md).

The bench work of the superseded stages moved to the
[wired bench set](../ess_wired_bench/README.md#superseded-hardware-work) on
18 November 2026.

A missing native operation is different from an intentional unresolved guard.
A recorded drive failure is different from a proven library defect. The audit
keeps those distinctions. Use the audit's Current owner column; Next stage is historical.

## Next work

1. [09](09_transport_timing.md): the FC03 exception route is done
   ([report](../../reports/2026-12-10_standalone_09_exception_examples.md)).
   The F9/E5 investigation (work item 4) and the adapter review (item 5) need
   no analyzer; electrical claims and FC10 timing need one.
2. [19: next release](19_release.md): release 1.1.0. Block 1 found two breaks
   ([compatibility](../../reports/2026-12-10_release_compatibility.md)); the owner
   chose a fix and gave the release instruction on 11 December, and `d3e9cea`
   restored both interfaces. Blocks 2-4 (version, [scope](../../releases/1.1.0.md),
   changelog and pointers) are done; blocks 5-6 (full verification, CI, bench
   regression, tag) are in progress.
3. [12](12_platforms.md): Q15 was not reproduced on 10 December
   ([report](../../reports/2026-12-10_standalone_12_flash_read.md)); Q14 S2
   claims need S2 hardware.
4. [08](08_motion_measurement.md) is blocked on an independent shaft
   instrument and a mechanism ([disposition](../../reports/2026-12-10_standalone_08_disposition.md)
   names the minimum instrument).
5. The period B-D complexity reviews in the [unattended queue](../unattended_queue.md)
   remain; 17's R-13 diagnostics and skipped cleanups are backlog items.

## Stage status

| Stage | Deliverable | Dependencies / starting gate | Status |
| --- | --- | --- | --- |
| 01 | [Native velocity and homing parameter reads](../../ess_reads.md) | Public API and ordinary console routes delivered | COMPLETE |
| 02 | [Position candidate/archive staging](../../reports/2026-11-15_standalone_02_profile_staging.md) | Candidate staging leaves `0x0020` unchanged; original instructions [archived](../../archive/prompts/standalone/02_profile_staging.md). | COMPLETE (software): native/package/Doxygen and exact-commit CI pass. The 16 November [board regression](../../reports/2026-11-16_hil_regression.md) passes the equal, changed and restore cases. |
| 03 | [Remaining position replacement evidence](../../archive/prompts/standalone/03_position_interrupt.md) | Archived 2026-12-08 | COMPLETE: `original_stopped` refusal and N05 evidence ([report](../../reports/2026-11-29_standalone_03_n05_evidence.md)); the remaining race, staging isolation and completion witness are the backlog N05 item |
| 04 | [Paired values and wire forms](../../archive/prompts/standalone/04_paired_values.md) | Archived 2026-12-08 | COMPLETE: all 20 writable pairs have a disposition ([report](../../reports/2026-11-30_standalone_04_paired_values.md)); W0b, word order 1 and FC10 atomicity are backlog items |
| 05 | [Unresolved homing semantics and physical qualification](../../archive/prompts/standalone/05_homing.md) | Archived 2026-12-08 | COMPLETE: method 18 implemented after the H11 experiment, N06 switch offsets settled ([report](../../reports/2026-12-01_standalone_05_homing.md)); collision methods and physical switches are backlog items |
| 06 | [Stored records, optional I/O and tuning uncertainties](../../archive/prompts/standalone/06_io_and_tuning.md) | Archived 2026-12-08 | SUPERSEDED by wired bench 05, 06, 13 and 15 (T14 read on 4 December); open semantics are backlog items |
| 07 | [Drive reset and stop investigations](../../archive/prompts/standalone/07_drive_failures.md) | Archived 2026-12-08 | SUPERSEDED by wired bench 16; R1 and R3 not reproduced on 5 December; Q04, Q05 and HW-01 are backlog items |
| 08 | [Shaft calibration and mechanism qualification](08_motion_measurement.md) | Default `PositionLimits` unless 07 established a broader envelope; independent measurement / actual mechanism | BLOCKED: no independent shaft instrument or mechanism on the bench ([disposition](../../reports/2026-12-10_standalone_08_disposition.md)); no code change |
| 09 | [Physical transport timing and frame coverage](09_transport_timing.md) | Exact supported adapter/image; analyzer for electrical claims only | PARTIAL: FC03 exception route on image V (`c7699d0`); the five-byte exception shape observed with software timing, and `0x001C`/`0x0027` answer normally on `0x0029` ([report](../../reports/2026-12-10_standalone_09_exception_examples.md)). Electrical rows, FC10 timing and work items 2, 4 and 5 remain |
| 10 | [Wire faults, communication and persistence](../../archive/prompts/standalone/10_faults_and_persistence.md) | Archived 2026-12-08 | SUPERSEDED by wired bench 17 and 18 (owner sessions 4, 5 and 7 December) |
| 11 | [USB saturation and renewed overnight qualification](../../archive/prompts/standalone/11_usb_and_overnight.md) | Archived 2026-12-08 | SUPERSEDED by wired bench 18 and 20 (K1 8.53 h); HW-12 and Q13 are backlog items |
| 12 | [S2/SDK and flash-read qualification](12_platforms.md) | Actual S2 hardware for UART claims; bench S3 in bootloader mode with esptool 5.3.0 | PARTIAL: Q15 flash read not reproduced on the bench S3 ([report](../../reports/2026-12-10_standalone_12_flash_read.md)); Q14 needs S2 hardware |
| 13 | [Coverage and release-scope reconciliation](13_closeout.md) | Every other stage has an explicit disposition, with rows for the N05 remainder and stage 14 | COMPLETE: counts recomputed from the checker and generated tables, every N/Q and retained runtime finding traced, FieldCore pin rechecked (still v1.0.0), 17 and 18 archived ([report](../../reports/2026-12-10_standalone_closeout.md)). Documentation only; no code or bench change |
| 14 | [Delivered-software bench regression](../../archive/prompts/standalone/14_bench_regression.md) | Archived 2026-12-08 | COMPLETE: route matrix on [2 November](../../reports/2026-11-02_standalone_14_bench_regression.md) and [16 November](../../reports/2026-11-16_hil_regression.md), wired bench 01 and 20; HW-01 is a backlog item |
| 15 | [Stop, recovery and result handling](../../reports/2026-11-15_standalone_15_stop_recovery.md) | Owner decision D1; original instructions [archived](../../archive/prompts/standalone/15_stop_recovery.md) | COMPLETE (software): 15a/15b/15c, 94 suites, package/Doxygen checks and exact-commit GCC/Clang/Arduino/IDF CI passed. New hardware checks NOT RUN. |
| 16 | [Evidence and qualification corrections](../../reports/2026-11-15_standalone_16_evidence_qualification.md) | Independent audit verdicts; original instructions [archived](../../archive/prompts/standalone/16_evidence_qualification.md) | COMPLETE (software): 16a/16b/16c, fresh 94-suite verification and exact-commit GCC/Clang/Arduino/IDF CI pass. Hardware NOT RUN. |
| 17 | [Measured application cleanup](../../archive/prompts/standalone/17_application_cleanup.md) | Affected behavior characterized; 15/16 corrections complete; after 18 | COMPLETE: blocks 1-6 with recorded skips, 168/168 native suites, exact-commit CI per code commit; bench regression on image Q (`e64313c`) PASS, 573/573 ([report](../../reports/2026-12-10_standalone_17_application_cleanup.md)). Five R-13 diagnostic findings are backlog items |
| 18 | [Application API for console-only operations](../../archive/prompts/standalone/18_application_api.md) | None; added 8 December 2026 | COMPLETE: blocks 1-5 and the extra exports, 168/168 native suites, both firmware builds and exact-commit CI pass; bench G2 PASS on image U (`3b4fb17`, 10 December) ([report](../../reports/2026-12-09_standalone_18_application_api.md)) |
| 19 | [Next release](19_release.md) | 13 closeout report; owner's release instruction before the tag | PARTIAL: blocks 1-4 done for 1.1.0 (two breaks found and fixed in `d3e9cea`, 0 remaining, [compatibility](../../reports/2026-12-10_release_compatibility.md); version, [scope](../../releases/1.1.0.md), changelog, pointers); blocks 5-6 (verification, bench, tag) in progress |

This table is the single status record. Statuses are NOT STARTED, PARTIAL,
BLOCKED(input) and COMPLETE.

Dependencies are evidence requirements, not permission to invent missing facts.
Physical fixtures do not gate source-supported software implementation/native
tests; they gate physical claims only.
Host tests, source review and fixture preparation can proceed within a stage
before its physical gate opens. A stage with an unmet gate stays PARTIAL/BLOCKED
with the exact missing input; it must not become PASS merely because preparation
finished. A dispatched stage may run bench
work within AGENTS' standing authorization without asking again.

Optional architectural refactoring, new drive families, CANopen and RodTester
implementation are outside this set. Preserve their separate backlog entries.
Multi-drive starts, broadcast and free input programming belong to the
[multi-drive set](../ess_multi_drive/README.md). Its input-triggered starts
depend on stages 02, 04 and 06 here.
