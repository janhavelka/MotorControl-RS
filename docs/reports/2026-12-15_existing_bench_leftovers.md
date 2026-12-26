# Existing-bench leftovers and enable timing (15 December 2026)

Bench runs on the existing wiring (owner direction of 11 December: no rewiring).
Image `84db225` (Arduino, SHA-256 `B3077ACA…C2421F`, 1,067,984 bytes, enable
wait 1000 ms) for every run except E1S, which used the measurement image
`84db225` built with `MOTORCONTROLRS_ENABLE_WAIT_MS=200` (SHA-256
`F17A69D0…2EEA37`). Harness revisions `84db225` to `01a6c47`; the later
commits change harness files only. Run folders are under `build/bench/2026-12-15_*`.

Verification of `84db225` before the bench: full `verify.py` (native, package,
Arduino and ESP-IDF 5.5.5) PASS, CI success. Start: quick on drives 1, 2, 4,
forward move and normal stop on drive 1, `baseline-compare` 573/573 equal.

## Results

| Case | Run | Verdict | Result |
| --- | --- | --- | --- |
| wb16 F1 | `wb16_f3_input_stop` | PASS | Failed stop with the drive still moving reproduced at try 1 (377 ms) |
| wb16 F3 | `wb16_f3_rerun` | PASS | Creep reproduced at try 4. Input stop X3 = 6 (`mosfet2`, 200 ms) ON 0.532 s after the failed stop's terminal. Before the ON, RUNNING set and position rising about 50-55 steps/s (last read 46 ms before the ON); first read 6-7 ms after the ON: RUNNING clear, position held. `stop fast` 1.141 s after the terminal, standstill; X3 back to 0 |
| wb11 L1, L3, S4, drive 1 | `wb11_d1_polls2` | PASS | Polls only. L1 +4000 toward X1: input-stopped after about 1218 steps, stop bracket about 97-137 ms (controller-timestamped NOT RUN, no Y0 edge). L3 -4000 toward X2: stopped at about -1201 to -1221. S4 ±60 rpm into soft limits ±500: stopped at +563/-565 (`0x0017` = 0), terminal `reply_error` detail 29 |
| wb11 L1, L3, S4, drive 2 | `wb11_d2_polls2` | PASS | Same as drive 1 |
| S4 over-limit 1 | `wb11_d1_s4ol1`, `wb11_d2_s4ol1` | PASS | `0x0017` = 1 stopped at +512/+513 and -515 |
| wb09 A3n | `wb09_widths_a11e` | PASS (recorded) | Drive 4, 10 pulses per width: 6 ms 0/10, 7 ms 0/10, 8 ms 3/10, 9 ms 5/10 single starts; every other pulse no start (no double start). With wb09's 10 ms 3/3 and 5 ms 0/3, both 8 and 9 ms gave mixed results. No guaranteed minimum follows |
| wb09 A11e | `wb09_widths_a11e` | FAIL (open) | p29 method 1 fixed length +100 after the PT edge: travel from the edge bracketed [104,205], [105,206], [105,203] |
| wb09 B1p | `wb09_b1p_poll20r` | indeterminate | `poll-ms 20` with three members: every member moved ±2000 in 10 of 10 trials; achieved spacing median about 27.7 ms per member (max 64.0/45.0/39.3 ms on drives 1/2/4); drive 1 late 10, drive 2 late 9, lost 0 |
| wb06 O7h | `wb06_o7h_rerun` | PASS | `home 35` from homed on drive 4, five homes: Y0 off pulse 12.70-12.73 ms in every home; HOMED set and stationary at 0; serial terminal `observation_limit` |
| wb14 PV6 | `wb14_pv6_group` (FAIL), `wb14_pv6_rerun`, `wb14_pv6_repro` | PASS on listed reruns | Group PV arm, record 2 at 20/30/40 rpm, one 2000 ms level: see below |
| wb19 G1, G2, R1 | `wb19_r1_reorder` | PASS | G1 20 trials, endpoint error max 1; start TX spread median 46.7 ms sequential, 19.0 ms staged. G2 refused `invalid` before TX. R1 per drive: reads, group +500 first, +1000, `stop fast`, profile words restored and read back equal |
| HW-15 E1S | `wb19_e1s` | PASS (recorded) | Below |

## Enable timing (HW-15, E1S)

Drives 2 (position mode relative, NA2-rel) and 4 (NA-rel), input-started
relative ±500 after `enable`. The delay is measured from the enable
acknowledgement to the trigger ON, nominal delays 0.2-1.0 s in 0.1 s steps.

| Drive | Enabled from released | Enable sent to an enabled drive |
| --- | --- | --- |
| 2 | ignored up to 588 ms (0.2-0.5 s nominal), started from 676 ms (0.6-1.0 s) | started at every delay (smallest 368 ms) |
| 4 | ignored up to 581 ms, started from 680 ms | started at every delay (smallest 369 ms) |

The sampled starts bracket the transition separately on drives 2 and 4.
The default 1000 ms wait is 320 ms above the later first success.
That difference is specific to these runs. The already-enabled case
does not cover delays below 368 ms. [Stage 03](2026-12-21_ess_03.md)
later observed home and finite velocity on drive 4 with the default wait.
It did not measure a minimum wait.

## PV6 after a positive-limit stop

First run (`wb14_pv6_group`): every member armed record 2 with its words checked.
The interlock admitted every member at row M, and `mosfet1` was ON for 2000 ms.
Drive 4 ran at +40 rpm (+1329). Drives 1 and 2 reported X0 active
(`input_observed`) with PIN0 active, but did not start (`no_start`, change 0).
I/O functions, configuration and alarm words were equal on all three drives.
Drive 4 had been homed during O7h. Prior limit histories also differed.

Deliberate reruns:

| Run | Before PV6 | Drive 1 | Drive 2 | Drive 4 |
| --- | --- | --- | --- | --- |
| `wb14_pv6_rerun` | the failed PV6, controller reset | +662 | +996 | +1331 |
| `wb14_pv6_repro` | B1p, controller reset | +665 | +997 | +1330 |
| `wb14_pv6_after_l1` | L1 on drive 1 only, reset | no start | +997 | +1327 |
| `wb14_pv6_after_l1_b` | the failed PV6, reset | +664 | +997 | +1329 |
| `wb14_pv6_after_stop` | L1 on drive 1, reset, serial `stop normal 1` (`wb14_pv6_stop_only`) | no start | +996 | +1330 |

Drive 1 showed no start on both first PV6 attempts after L1. Drive 2
started in both controls. The next documented attempt after the first
reproduction passed. One reproduction included a serial stop, both
included a controller reset. Neither prevented the observed no-start.
The original group failure followed earlier L1/L3 trials on drives 1
and 2 with intervening PT starts. The run did not isolate those effects.

The [next camera campaign](2026-12-16_camera_campaign_2.md) recorded
a successful PV6 start on all three drives. That case supplies a group
comparison. It did not repeat the drive 1 L1 sequence.

The successful runs included unhomed drives. The firmware reported
`no_start` without attributing a start. Check the observed outcome
after a limit stop. The internal cause and conditions for recovery
are unknown.

Open:
- whether the reverse direction, JOG, speed input or a limit press without motion has the same effect;
- whether a negative-limit stop does the same;
- the vendor's explanation.

Wired bench 14's first R5 no-start (JOG+ right after R4's dead-man stop) has
not been linked to L1; a repeat of R4 then R5 passed.

## A11e: open

Drive 4 has subdivision 1000, encoder 4000 and closed-loop position in
subdivision units. Samples are about 70 ms apart and the speed is about 620
steps/s. The lower travel bound (104-105) exceeds the staged +100 in all three
trials. The [later camera check](2026-12-16_camera_campaign_2.md#a11e-on-the-camera)
could not distinguish a small endpoint discrepancy from uncertainty in
the switch time. Following error remains a hypothesis.
Missing measurement: the command position or following error at the switch
sample. A11e stays open.

## B1p polling with three members

At 115200 baud, three members' `0x0006/7` FC03 reads take about 28 ms per
round, so the achieved spacing median is about 27.7 ms per member. The case is
indeterminate on drives 1 and 2 (late samples), with no lost samples and every
start attributed by position. The samples exceeded the requested 20 ms interval on this image.
These runs establish no minimum sustainable interval.

## Defects found and fixed

| Defect | Evidence | Fix | Verification |
| --- | --- | --- | --- |
| F3 verdict read the entry row (first participant, L7) instead of the failed-stop member's own row S | `wb16_f3_input_stop` controller-timestamped FAIL with a correct sequence | `124fead`: `f3_verdicts` uses `member_row` | `bench_alarms_test` 38 OK; `wb16_f3_rerun` PASS |
| wb11 polls-only sessions hit the 20,000-record evidence limit during restoration; limit fields and `profile.target` left unverified | `wb11_d1_polls`, `wb11_d2_polls` (`evidence_limit` at 19,999 records) | `4d26aeb`: each limits trial and soft flow needs 4 MiB and 6000 records left; series run with `--evidence-records 200000` | `test_trials_need_evidence_headroom`; `wb11_d*_polls2` PASS with restoration complete |
| Same headroom gap in input-start trials | review of the limits fix | `2144c7c`: 3 MiB / 5000 records before each armed trial or unarmed pulse | `HeadroomTest` 13 OK |
| O7h session FAIL: `homing.method` restoration compared the whole home window as each field's ending | `wb06_o7h_home35_homed` | `01a6c47`: `_outputs_restore` splits the window per field | `test_outputs_restore_splits_the_home_window`; `wb06_o7h_rerun` session PASS |

`profile.target` was left at [0, 4000] on drives 1 and 2 by the capped runs; the
`restore` scenario refuses a drive already differing from the baseline, so the
soak `--recover` route restored it (`wb20_recover_target` PASS, compare 573/573).
B1p's first attempt was refused `unavailable move_readiness` because earlier profile
stages in the same controller session had revoked the group start-speed relation;
a controller reset before the group run is required, as documented.

## Ending state

Default image `84db225` reflashed, quick PASS (`enable_wait_ms` 1000), final
`baseline-compare` 573/573 equal (`wb20_final_baseline_compare`). Drives 1, 2, 4
at addresses 1, 2, 4, 115200 8N1, enabled, stopped, alarm-free; outputs off;
COM13 closed. No save or communication write. Relay totals: relay1 236, relay2
1122 (+16/+24 today).

A11e, the PV-after-limit questions and work needing a different fixture
remain open. The later drive 4 starts leave shorter waits and other
drives unqualified.
