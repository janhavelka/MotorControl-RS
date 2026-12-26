# MotorControl-RS evidence and open findings

## Bench status on 26 December 2026

**Live work is suspended.** COM13 access returned after the blocked
[homing preflight](2026-12-26_ess_04.md). The subsequent [limits S4 run](2026-12-26_ess_05.md#recovery-gate)
failed cleanup on drive 4. The restore requested the evicted second
read (3815) and was refused before transmission. The first read (3807)
had captured `[24,120,60,100,0,0]`. The last two reads still showed
`[35,60,30,100,0,0]` in RAM. The present state and availability of the
original read are unknown. Keep the recovery record open until the
bench owner reconciles the session and verifies restoration. The drive 1
H0/H7/H8/H9 regression remains outstanding.

## Findings checked against `fa68a24`

| Area | What the evidence supports |
| --- | --- |
| [Host defects](../functional-audit-2026-12-25.md) | Late service can hide an earlier deadline or cancellation in the transmit-only runner. TL57 JOG can accept a speed interval crossing either configured limit. Both reproduced in host fixtures. No overspeed or drive acknowledgement was observed. |
| [Position and stop](2026-12-20_ess_02.md) | Keep the three B08v first-sample failures despite later standstill. A RUNNING sample alone does not establish an exact endpoint. Replacement completion still needs attribution. |
| [Enable and brake](2026-12-21_ess_03.md) | Drive 4 home and velocity starts used the default 1000 ms wait. Keep both R2a failures and the indeterminate O8 setup. No mechanical brake load was measured. |
| [Limits](2026-12-26_ess_05.md) | Drive 4 reported short travel in 11 toward trials and completion in four away trials. Eight held-input starts were refused locally. These are distinct from the failed S4 restore. |
| [Camera](2026-12-15_camera_campaign.md) and [day two](2026-12-16_camera_campaign_2.md) | Free-shaft measurements support physical HW-14 overshoot and q05 creep in the tested cases. Camera resolution, frame gaps and missing command-position data limit conclusions about one-count differences, timing and the post-R2 offset. |
| [Communication](2026-12-07_bus_faults.md) | Mismatched rates reproduced unexpected bytes. Their sender remains unknown. Later matched-format checks at 115200 covered [8E1](2026-12-09_owner_session_3.md), [8O1 and 8N2](2026-12-10_owner_session_4.md). |
| [LC57BK](2026-12-14_lc57bk_12b_software_closeout.md) and [TL57](2026-12-14_tl57_12_software_closeout.md) | The closeouts describe software coverage. Neither profile has device qualification from these checks. |

## Coverage by release image

The [crosswalk](2026-12-20_ess_01/crosswalk.csv) has **1,700 distinct keys**
per [1.2.0 image](2026-12-16_release_1.2.0.md) at stage 05. The software
classifications are 1,480 implemented, 70 partial, 119 unsupported and
31 unresolved. Hardware rows include
repeated observations and shared evidence. PASS applies to the recorded
case and evidence level. A refusal or a reproduced fault can be the
expected result of a check.

| Matrix | Rows | PASS | NOT_RUN | FAIL | REFUSED | INDETERMINATE |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [Arduino](2026-12-20_ess_01/arduino_matrix.md) | 2,517 | 1,639 | 828 | 21 | 17 | 12 |
| [ESP-IDF](2026-12-20_ess_01/idf_matrix.md) | 1,700 | 695 | 1,005 | 0 | 0 | 0 |

The [stage 01 plans and extracts](2026-12-20_ess_01.md#files-and-counts)
are updated in place. Counts in earlier dated records describe their
own revisions. The [November matrix](2026-11-26_wired_bench_20_coverage_matrix.md)
inherited operation verdicts and cannot establish per-choice coverage.

## How to read the records

Use the [backlog](../backlog.md) for open work, the [bench guide](../hardware_bench.md)
for recorded fixture state, and [1.2.0 scope](../releases/1.2.0.md) with
the [operation inventory](../ess_api_cli_coverage.md) for supported behavior.
The [transport](../reference/15_ess_transport_reaudit.md) and
[drive](../reference/16_ess_driver_reaudit.md) reviews trace claims to
the manuals. Earlier audits and evidence are in the [archive](../archive/README.md).

These are dated observations. A later pass leaves an earlier failure in
its original scope. Some reports retain ZIPs, tables or extracts only.
Local `build/bench/` paths and full camera tracks are not part of this
checkout. The records cannot establish a fresh device state.

## Release archive checks

Two local exports from each tag gave the same core ZIP on Windows. The
independent check used each tag's `scripts/verify.py` (`export_core`) on
a fresh `git archive` with CRLF text, Python 3.13.12 and zlib 1.3.1.
All three ZIPs passed CRC checks.

| Tag | Core ZIP bytes | Local SHA-256 | Comparison with recorded local build |
| --- | ---: | --- | --- |
| `v1.0.0` | 154,028 | `59afe425eb3e0904c7b72ce664be27cd9ee0c03e1be12904cdfb3dd55f57c5dd` | Differs from [release preparation](../releases/1.0.0.md#release-preparation-checks) |
| `v1.1.0` | 323,782 | `04cac616fa47641637cac6976eec83bd255d13cbe07de245041fd63b70a97141` | Differs from [both verifier summaries](2026-12-11_release_1.1.0.md#verification-of-the-release-commit) |
| `v1.2.0` | 369,474 | `3e5ec97498a0bf17cef33bb00691482df5ee15183f6e1ed2832ce12cbbae14a8` | Matches the [release report](2026-12-16_release_1.2.0.md) |

Using LF text also failed to reproduce the first two recorded hashes.
The original local ZIPs were unavailable for comparison. The hashes
alone cannot identify the cause or establish that any source file
changed. Check a distributed ZIP against its own manifest.

## December 2026

### 26 December

- [ESS driver 05](2026-12-26_ess_05.md)
- [ESS driver 04 acceptance](2026-12-26_ess_04.md)

### 25 December

- [ESS driver 04 review](2026-12-25_ess_04.md)

### 21 December

- [ESS driver 04](2026-12-21_ess_04.md)
- [ESS driver 03](2026-12-21_ess_03.md)

### 20 December

- [ESS driver 02](2026-12-20_ess_02.md)
- [ESS driver 01](2026-12-20_ess_01.md)

### 16 December

- [1.2.0 verification](2026-12-16_release_1.2.0.md)
- [Velocity acceleration ramp](2026-12-16_acceleration_ramp_bench.md)
- [Camera campaign, second day](2026-12-16_camera_campaign_2.md)

### 15 December

- [Camera campaign](2026-12-15_camera_campaign.md)
- [Existing-bench leftovers](2026-12-15_existing_bench_leftovers.md)

### 14 December

- [TL57 stage 12 software closeout](2026-12-14_tl57_12_software_closeout.md)
- [Soak host stall](2026-12-14_soak_host_stall.md)
- [Group stop settling](2026-12-14_group_stop_settling.md)
- [Configured stops and named refusals](2026-12-14_d21_named_refusals_bench.md)
- [LC57BK 12B software closeout](2026-12-14_lc57bk_12b_software_closeout.md)

### 11 December

- [Named home refusals (R-13)](2026-12-11_r13_home_refusals.md)
- [Raw debug drops](2026-12-11_debug_drops.md)
- [Period B-D complexity review](2026-12-11_period_bcd_complexity_review.md)
- [Release 1.1.0](2026-12-11_release_1.1.0.md)

### 10 December

- [Release compatibility check](2026-12-10_release_compatibility.md)
- [Standalone closeout](2026-12-10_standalone_closeout.md)
- [Standalone 08 · disposition](2026-12-10_standalone_08_disposition.md)
- [Standalone 09 · FC03 exception examples](2026-12-10_standalone_09_exception_examples.md)
- [Standalone 12 · bootloader flash read](2026-12-10_standalone_12_flash_read.md)
- [Standalone 17 · application cleanup](2026-12-10_standalone_17_application_cleanup.md)
- [Wired bench 21 · signed stored records](2026-12-10_wired_bench_21_signed_records.md)
- [Owner session 4](2026-12-10_owner_session_4.md)

### 9 December

- [Standalone 18 application API](2026-12-09_standalone_18_application_api.md)
- [Owner session 3](2026-12-09_owner_session_3.md)

### 7 December

- [One-request state read](2026-12-07_state_one_read.md)
- [Bus faults](2026-12-07_bus_faults.md)

### 5 December

- [Owner session 2](2026-12-05_owner_session_2.md)
- [Post-save silence](2026-12-05_post_save_silence.md)

### 4 December

- [Owner session](2026-12-04_owner_session.md)
- [ESS core gaps](2026-12-04_ess_core_gaps.md)

### 1 December

- [Shared Lichuan prerequisites](2026-12-01_lichuan_shared_prerequisite.md)
- [Standalone 05 · homing](2026-12-01_standalone_05_homing.md)

## November 2026

### 30 November

- [Standalone 04 · paired values](2026-11-30_standalone_04_paired_values.md)

### 29 November

- [Standalone 03 · N05 evidence](2026-11-29_standalone_03_n05_evidence.md)

### 28 November

- [Period A complexity review](2026-11-28_period_a_complexity_review.md)

### 26 November

- [Wired bench 20 · soak, regression and closeout](2026-11-26_wired_bench_20_soak_regression_closeout.md)
- [Wired bench 20 · historical coverage matrix](2026-11-26_wired_bench_20_coverage_matrix.md)

### 23 November

- [Wired bench 19 · discovery past a silent address and remaining multi-drive work](2026-11-23_wired_bench_19_multi_drive_remaining.md)

### 20 November

- [Wired bench 18 · link loss, controller reset and USB faults](2026-11-20_wired_bench_18_link_loss_and_host_faults.md)

### 19 November

- [Wired bench 17 · communication changes and persistence](2026-11-19_wired_bench_17_communication_and_persistence.md)
- [Wired bench 16 · alarms, failed stops and drive failures](2026-11-19_wired_bench_16_alarms_and_failures.md)
- [Wired bench 15 · control and tuning settings with measured effects](2026-11-19_wired_bench_15_control_tuning.md)
- [Wired bench 14 · velocity limits, JOG, speed inputs and PV records](2026-11-19_wired_bench_14_velocity_jog_pv.md)
- [Wired bench 13 · PT segment execution with PIN selection](2026-11-19_wired_bench_13_pt_segments.md)
- [Wired bench 12 · switch homing with host-driven switches](2026-11-19_wired_bench_12_switch_homing.md)
- [Wired bench 11 · limit inputs and soft limits](2026-11-19_wired_bench_11_limits.md)
- [Wired bench 10 · paired-value encodings](2026-11-19_wired_bench_10_paired_value_encodings.md)
- [Wired bench 09 · input-started and serially interrupted moves](2026-11-19_wired_bench_09_input_and_serial_starts.md)
- [Wired bench 08 · input-start software](2026-11-19_wired_bench_08_input_start_software.md)
- [Wired bench 07 · stop, emergency stop and release inputs](2026-11-19_wired_bench_07_stop_release_inputs.md)
- [Wired bench 06 · output functions on drive 4 Y0](2026-11-19_wired_bench_06_outputs.md)
- [Wired bench 05 · input status mapping and input timing](2026-11-19_wired_bench_05_status_mapping_input_timing.md)
- [Wired bench 04 · bench harness](2026-11-19_wired_bench_04_harness.md)

### 18 November

- [Wired bench 03 · settings routes with connected terminals](2026-11-18_wired_bench_03_connected_setters.md)
- [Wired bench 02 · board fixture wiring](2026-11-18_wired_bench_02_fixture_wiring.md)
- [Wired bench 01 · baseline and fixture regression](2026-11-18_wired_bench_01_baseline.md)
- [Bench I/O relay check](2026-11-18_bench_io_relay_check.md)

### 16 November

- [Multi-drive 04/09 independent audit](2026-11-16_multi_drive_04_09_audit.md)
- [Multi-drive 04 · terminal commissioning](2026-11-16_multi_drive_04_input_programming.md)
- [Unattended bench tests](2026-11-16_unattended_bench_tests.md)
- [HIL regression of the current image](2026-11-16_hil_regression.md)

### 15 November

- [Multi-drive 09 · independent member requests](2026-11-15_multi_drive_09_member_motion_requests.md)
- [Multi-drive 08 / standalone 02 independent audit](2026-11-15_multi_drive_08_standalone_02_audit.md)
- [Standalone 02 · profile candidates and archives](2026-11-15_standalone_02_profile_staging.md)
- [Multi-drive 08 · enable-wait lifetime](2026-11-15_multi_drive_08_enable_wait_lifetime.md)
- [Standalone 15/16 independent audit](2026-11-15_standalone_15_16_audit.md)
- [Standalone 16 · evidence and qualification](2026-11-15_standalone_16_evidence_qualification.md)
- [Standalone 15 · stop delivery](2026-11-15_standalone_15_stop_recovery.md)
- [Standalone audit revalidation](2026-11-15_standalone_audit_revalidation.md)
- [Multi-drive promptset revalidation](2026-11-15_ess_multi_drive_promptset_audit.md)

### 13 November

- [Multi-drive 02 · drive group](2026-11-13_multi_drive_02_drive_group.md)
- [Multi-drive 01 · broadcast acceptance](2026-11-13_multi_drive_01_broadcast_acceptance.md)
- [Settings on all drives and a 4-hour soak](2026-11-13_multi_drive_settings_and_soak.md)

### 12 November

- [Three-drive write, motion and stress tests](2026-11-12_multi_drive_write_motion_stress.md)
- [Three-drive bus check](2026-11-12_multi_drive_bus_check.md)
- [Broadcast and multi-drive start review](2026-11-12_broadcast_and_sync_review.md)

### 4 November

- [Stop normal rate ceiling](2026-11-04_stop_normal_rate_ceiling.md)

### 2 November

- [Delivered-software bench regression](2026-11-02_standalone_14_bench_regression.md)
- [Code and standalone promptset audit](2026-11-02_standalone_promptset_audit.md)
- [ESS software final audit](2026-11-02_ess_final_audit.md)
- [Independent stage14 portability audit](2026-11-02_ess_portability_audit.md)
- [ESS portable consumers and storage bounds](2026-11-02_ess_portability.md)

### 1 November

- [ESS cross-operation faults and parity](2026-11-01_ess_integration_faults.md)
- [Independent homing stages10–12 audit](2026-11-01_ess_homing_10_12_audit.md)
- [ESS origin plus negative-limit homing11–14/27–30](2026-11-01_ess_negative_limit_homing.md)
- [ESS origin plus positive-limit homing7–10/23–26](2026-11-01_ess_positive_limit_homing.md)
- [ESS origin-reference homing3–6/19–22](2026-11-01_ess_origin_homing.md)

## October 2026

### 31 October

- [Independent stage09 limit-homing audit](2026-10-31_ess_limit_homing_audit.md)
- [ESS limit-reference homing1/2/17](2026-10-31_ess_limit_homing.md)

### 29 October

- [Independent interruption/homing audit, prompts06-08](2026-10-29_ess_06_08_audit.md)
- [ESS homing qualification foundation](2026-10-29_ess_homing_foundation.md)
- [ESS position interruption owner](2026-10-29_ess_position_interrupt_owner.md)
- [ESS position interruption core](2026-10-29_ess_position_interrupt_core.md)
- [Independent settings audit, prompts04/05](2026-10-29_ess_settings_audit.md)
- [ESS homing auxiliary configuration](2026-10-29_ess_homing_auxiliary.md)
- [ESS position start-speed setting](2026-10-29_ess_position_start_speed.md)
- [Independent velocity/homing read audit](2026-10-29_ess_reads_audit.md)
- [ESS homing parameter reads](2026-10-29_ess_homing_reads.md)
- [ESS velocity parameter reads](2026-10-29_ess_velocity_reads.md)
- [ESS software stage 01 contracts](2026-10-29_ess_software_contracts.md)

### 7 October

- [Default position boundaries](2026-10-07_position_limits.md)
- [Rate-boundary experiment](2026-10-07_rate_boundary.md)
- [Position-completion investigation](2026-10-07_position_completion.md)
- [Later overnight failure and USB diagnosis](2026-10-07_overnight_hil.md)

### 6 October

- [Earlier firmware-health investigation](2026-10-06_firmware_health.md)

### 5 October

- [First overnight failure](2026-10-05_overnight_hil.md)
