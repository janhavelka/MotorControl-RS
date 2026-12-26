# ESS driver source review, 18 December 2026

This review supplies the [driver assignments](../prompts/ess_driver/README.md)
with a baseline at `535bce5`. The [RTU review](15_ess_transport_reaudit.md)
covers the protocol, communication settings and standards. No new motor tests.

All nine files listed in [sources.json](sources.json) matched their SHA-256
digests. The [RS20 product page](https://www.omc-stepperonline.com/ess-series-2-2nm-311-55oz-in-nema-23-integrated-rs485-closed-loop-stepper-servo-motor-24-48vdc-1000ppr-ess23-rs20)
lists the same three PDF names. The review used the preserved originals.
Physical page numbers below count the cover as 1. This was a targeted check
of claims affecting the remaining work, not a transcription of all pages.

## What the specifications establish

Both original drawings were checked at p. 1. The [hardware manual](../vendor/ESS23-RS1020_Series_Bus_Integrated_Motor_Hardware_Manual.pdf)
pp. 5, 8, 11 and 12 was compared with the drawings and the bench records.

| Property | [RS20 A4573](../vendor/ESS23-RS20_Full_Datasheet.pdf) | [RS10 A4572](../vendor/ESS23-RS10_Full_Datasheet.pdf) |
| --- | --- | --- |
| Holding torque | 2.20 Nm | 1.20 Nm |
| Body length before rear cover | 80 mm | 56 mm |
| Step angle and non-accumulating accuracy | 1.80°, ±5% | 1.80°, ±5% |
| Supply and peak current | 24–48 V DC, 1–4 A | 24–48 V DC, 1–4 A |
| Logic | 24 V, 10–50 mA | 24 V, 10–50 mA |
| Maximum input frequency | 200 kHz | 200 kHz |

The hardware manual calls the last item pulse frequency. Neither source
identifies a serial motion rate limit. Keep the [50,000 increments/s
position default](../reports/2026-11-04_stop_normal_rate_ceiling.md)
separate. Holding torque does not determine dynamic torque. A peak rating
cannot resolve an effective-current denominator.

The bench identifies three RS20 specimens (`0x4EEA`, `0x0029`), no RS10.
There are 200 full steps per revolution. The [RS20 identity review](11_ess23_rs20_identity.md)
and [encoder guide](06_encoder_units.md) distinguish nominal 1000 PPR,
4000 decoded counts and configured command subdivision. Use the actual
scale. Closed-loop position in subdivision units cannot supply the internal
command position needed to explain A11e.

## Function manual and measured exceptions

Checked the [original function manual](../vendor/Modbus-Series-Bus-Product-Function-Manual-V1.0_1_.pdf)
pp. 13–30, 51 and 68–79. Use ESS Appendix 2. Appendix 3 covers DM-PR.
The [ledger](ess_rs_registers.json) remains the source for generated access.
The table below gives the decision for each disputed or limiting fact.

| PDF pages | Documented intent and discrepancy | Consequence for the driver |
| --- | --- | --- |
| 13–16, 25, 70–71 | `0x0027` bit 3 interrupts positioning. Bits 8 and 9 stop with configured deceleration or directly. Use p. 25 words `0100` and `0200` over its conflicting table prose. | [Position](../../src/profiles/ess_rs/Position.cpp) admits interruption only with stored setup. Its ACK cannot identify the completed move. Use fresh standstill evidence after a stop. The [camera](../reports/2026-12-16_camera_campaign_2.md) confirmed physical overshoot. |
| 17–19, 27, 70 | The p. 18 example writes positive 60 despite conflicting speed and direction prose. Input 8 follows signed speed. Inputs 9 and 10 select positive and negative JOG. | Check sign on the wire and the shaft separately. [Measured ramp words](../reports/2026-12-16_acceleration_ramp_bench.md) are ms to the commanded speed in the tested configuration. |
| 19, 51, 72–73 | Index methods include 1–14, 33 and 34. Method 18 text and drawing disagree. Negative collision methods lack an established encoding and travel description. | [Method 18](../reports/2026-12-01_standalone_05_homing.md) used the positive limit. Keep −1 through −4 unresolved. A previous HOMED bit cannot witness completion. |
| 20–24, 73–77 | Sixteen PT slots begin at `0x0060` with stride 6, sixth word reserved. PV begins at `0x00C0` with stride 3. One trigger consumes one of X0–X3. Three selector bits address eight records. P. 23 gives 5 ms selector stability on each side of the PT trigger. | Verify storage for 1–16 and only the reachable selector subset for execution. Keep selector timing separate from trigger width and stricter host interlocks. [Signed records](../reports/2026-12-10_wired_bench_21_signed_records.md) cover PT ±0x0FFFFFFF at order 0 and PV ±3000 rpm. |
| 26, 68, 71 | `0x002D` words `0011/0012` release/enable, `0021/0031` clear alarm/position and `0041/0042` restore/save, all hex. The last two require standstill. Motion bit 4 set denotes released. | Hardware p. 12 calls for power restoration on Err5. [Wired 16](../reports/2026-11-19_wired_bench_16_alarms_and_failures.md) observed alarm 5 clears after a silent interval. Do not generalize to other alarms or revisions. |
| 27–30, 70, 73–75 | P. 28 gives an inconsistent soft-limit address. `0x0017` governs over-limit stopping, `0x0018` soft limits after homing and `0x0019` word order. P. 28 mentions custom function 11 but p. 74 reserves bit 2 of `0x004F`. | [Y0 behavior](../reports/2026-11-19_wired_bench_06_outputs.md) on drive 4 does not qualify use of reserved bits. Connectivity, polarity and no-function assignment are independent. |
| 29–30, 72–73 | Auxiliary 0–5 and 6–11 distinguish travel from coordinate assignment. P. 30 omits offset `0x0035/36` from its order table. | [Homing](../../src/profiles/ess_rs/Homing.cpp) and [tests](../../test/homing_test.cpp) support qualified nonzero offsets in `0x0031/6` at order 0. Method 35 uses auxiliary 6 for nonzero. [H8/H9](../reports/2026-11-19_wired_bench_12_switch_homing.md) tested method 20. No separate pair write or order 1 admission. |
| 29, 75–77 | `0x0050 = 1` describes absolute input positioning. `0x0051` selects level 0 or rising edge 1 for PV. Shared start speeds `0x0130–013F` have a ±180 rpm range. | [P2](../reports/2026-11-19_wired_bench_13_pt_segments.md) still moved relatively. Absolute PT stays refused. [Slot 1](../reports/2026-11-16_unattended_bench_tests.md) echoed writes and read zero. A successful neighboring slot cannot clear that failure. |
| 73, 77–79 | `0x003B/3C` and `0x0122/23` list thresholds 50–4000 and 200–4000 respectively. Access for the earlier pair is unspecified. Current percentages refer to unmapped `2042h`. Algorithm values list 1/2. | [T14](../reports/2026-12-04_ess_core_gaps.md) gives read evidence only. Preserve algorithm 3 and the later pair's observed 0/0 as raw values. No inferred alias, arbitrary writes or peak-to-effective conversion. |

## Baseline for the new assignments

The three operation checkers passed. The [November table](../reports/2026-11-26_wired_bench_20_coverage_matrix.md)
has 625 rows. Joining its [map](../reports/2026-11-26_wired_bench_20_case_map.json)
to the later inventory in historical mode produces 626 rows for 57
operations, including method 18. At `fa68a24` the strict checker
requires a separate expected set and companion file for each image.
The November map alone cannot supply that check. Historical
aggregate hardware labels (52 PASS, 4 NOT_RUN, 1 FAIL) cannot qualify each
choice or the current image. The [stage 01 reconciliation](../reports/2026-12-20_ess_01.md)
separates operation coverage from dated hardware evidence.

The reference application exposes [inputStartSession](../../examples/probe_cli/ProbeApp.h)
and checks armed words [before triggering](../../test/input_start_app_test.cpp).
The FieldCore-node read-only check at `cd9b2a1f` found RodTester using the
typed move, stop and read preparations. Its bus and product tests remain
independent. No firmware or consumer behavior changed in this review.
