# Camera campaign, second day (16 December 2026)

The camera tests that stopped at dusk on 15 December, run in daylight on image
`b3571ab` (Arduino `bench_s3_load_timer`, SHA-256 `080D0374…629D38`, flashed
on 15 December). A `driver set` refusal found in D5 was fixed in `9195812`,
whose image was flashed at the end and regressed (below). Method and limits are in
[bench camera](../bench_camera.md); the first day is in the
[camera campaign](2026-12-15_camera_campaign.md). Free shafts, no load,
existing wiring. Drives 1, 2 and 4: model `0x4EEA`, firmware `0x0029`,
subdivision 1000 unless a case says otherwise.

Start: `baseline-compare` (`wb21_cam2_start`) 573 fields, 0 different. Run
folders are `build/bench/2026-12-16_*`; tracks are
`build/bench/camera/track-*.csv` with `run-<tag>/` beside them.

The camera had moved overnight by (6.6, -11.2) px. With the old correction
tables the first velocity run read 65 rpm for 60. The tables were rebuilt
(`cal16`; the old file is kept as `calib-2026-12-15.json`): residual RMS
0.50-0.52 degrees on the three shafts. Tracks recorded before that (`v1`,
`c1v`) were analysed with a correction table fitted to their own
constant-speed windows.

## Results

| Case | Drive | Result |
| --- | --- | --- |
| V1 velocity ramps (`wb14_cam_v1b`) | 1 | PASS. Camera: cruise 59.5-60.3 rpm for 60; ramp word 100: 100-141 ms up, 106-139 down; 300: 284-361 / 279-346; 500: 459-540 / 440-540 |
| C1 velocity table (`wb14_cam_c1`, resumed in `wb14_cam_c5`) | 2 | 24 of 24 cells passed (120-3000 rpm, ramps 100 and 500, both signs, 3 runs each). The first run stopped on evidence headroom before the last cell (-3000 rpm, ramp 500) and was resumed with that row alone. Camera up to 2000 rpm: 0.996-0.998 of the command (drive 2 runs about 0.3 % slow, as on 15 December), ramp 100: 84-165 ms, ramp 500: 447-562 ms, every sign right. At 3000 rpm the shaft turns 150 degrees per frame and the camera aliases; those runs rest on the drive's report |
| C5 velocity ramp words (`wb14_cam_c5`, new) | 2 | 12 of 12 passed. Below |
| J1, J2, J3n JOG (`wb14_cam_jpv`) | 1 | PASS. Camera turns per 1 s input at the stored 60 rpm: J1 +0.996, +0.998; J2 -0.999, -0.999; J3n +0.997, -0.997 |
| PV1, PV4 | 1 | PASS. PV1 records 12-54 rpm: 0.201-0.884 turn per 1 s input; PV4 -0.488 / +0.490 at 30 rpm |
| PV6 group PV | 1, 2, 4 | PASS (20, 30, 40 rpm). Camera: the three shafts left rest within 17 ms of each other at a 3-degree threshold; at different speeds that threshold alone delays the slower members |
| F1 failed stop, HW-14 (`wb16_cam_f1r2`) | 4 | Creep on try 3 (stop normal 383 ms in, failed while moving). The drive reported +45079 at subdivision 4000 (11.27 turns) for +40000; the camera shows +11.230 turns. Tries 1 and 2: +10.003 turns. The overshoot is physical |
| R2 persistent RUNNING, q05 | 4 | 900 rpm at subdivision 51200 stayed RUNNING 6 of 6 until `stop fast`; 2000 rpm completed 3 of 3. Below |
| A11e fixed length after velocity (`wb09_cam_a11e`) | 4 | drive-reported FAIL as on 15 December: travel from the edge [103, 198], [101, 200], [106, 197] against +100. Below |
| B1 group input start (`wb09_cam_b1b`) | 1, 2, 4 | controller-timestamped PASS. Across 50 starts the estimated camera spread had a median of 3.6 ms and a maximum of 12 ms. The median is below one frame (8.3 ms) and cannot establish sub-frame synchrony. Drive-reported FAIL on drive 4 only: the R2 offset below |
| G1 group plans (`wb19_cam_motion3`) | 1, 2, 4 | PASS, 20 plans, endpoint error at most 1. Start TX spread staged 18.0-19.1 ms, sequential 44.4-46.4 ms; camera first-motion spread staged 15.5-27.7 ms, sequential 46.5-57.6 ms, always in member order 1, 2, 4 |
| G2, G4, R1 (`wb19_cam_motion2`) | 1, 2, 4 | PASS |
| G3 group stops (`wb19_cam_motion3`) | 1, 2, 4 | PASS: stopped short by 4559-4613 steps, then each member reached its target; camera first-motion spread 15.6-22.0 ms |
| Soak K1 (`wb20_cam_soak`) | 1, 2, 4 | PASS: 60 minutes, 403 cases of 14 kinds, 0 anomalies, no host gap or slow write; integrity and session PASS. Camera (436,859 frames, 120.2 fps) against standstill reads: shafts 1 and 4 within 0.004 and 0.006 turn on all 272 and 466 position changes; shaft 2 within 0.004 turn on 340 of 341. The other change, 19.777 turns, read 18.778: the interval included a 40.6 ms frame gap at about 650 rpm. The one-turn discrepancy is consistent with a tracking error. The missing frames cannot resolve the cause. `compare` now marks such changes (`gap_ms`) |

## Velocity ramp block (`0x001D`)

C5 runs drive 2 at 60, 300 and 1000 rpm for the acceleration word plus
1000 ms, with the ramp pairs (1000, 1000), (2000, 2000), (100, 1000) and
(1000, 100). Camera, time from standstill to the commanded speed and back:

| Words (acc, dec) | Acceleration, ms | Deceleration, ms |
| --- | --- | --- |
| 1000, 1000 | 934-981 | 1000-1035 |
| 2000, 2000 | 1901-1988 | 1880-2005 |
| 100, 1000 | 99-105 | 920-962 |
| 1000, 100 | 960-1001 | 87-160 |

The `0x001D/3` block holds speed at `0x001D`, then acceleration
and deceleration at `0x001E` and `0x001F` ([registers](../../include/MotorControlRS/profiles/ess_rs/Registers.h)).
Each duration tracked its own ramp word, including for unequal pairs.
See also [position acceleration](2026-12-15_camera_campaign.md).
The camera covered selected profiles up to 2000 rpm on drives 1 and 2.

## R2 and the drive 4 absolute offset

In R2 each 900 rpm move at subdivision 51200 (12800 increments, 90 degrees)
overshoots to 91.7 degrees, settles at 90.7 degrees within 0.3 s, then keeps
creeping forward at about 160 increments/s (1 degree/s) while the drive
reports RUNNING and a speed of 900 rpm. `stop fast` ends it 3 s after the
start, at 13145-13159 increments. The camera agrees: 89.7-91.5 degrees, then
about 1.3 degrees in the next 1.7 s.

After R2, drive 4's absolute targets land short. B1 (absolute-by targets) ended
each +2000 move 9 below its target and each -2000 move 8 below, so the
position fell 17 steps per cycle; the camera estimates were near +1991 and
−2008 step equivalents. Deliberate reruns on drive 4 (D4, D5, `abs_*`):

| Step | Relative ±2000 | Absolute, reported ±2000 |
| --- | --- | --- |
| After the morning's F1 and R2 | ±2001 (E1 only) | 8-9 below the target |
| Release, then enable (shaft moved -0.8 degrees, report -1) | ±2000/2001 | 0 or 1 below |
| R2 alone (`wb16_cam_r2b`) | - | 9-10 below |
| Release, enable | - | 0 or 1 below |
| Subdivision 1000 to 51200 to 1000, no move | - | 0 or 1 below |

Drives 1 and 2, which did not run R2, landed 0–1 off. In these
drive 4 trials, absolute moves landed 8–10 counts low after R2. The
discrepancy fell to 0–1 after release and enable. The subdivision
round trip alone did not reproduce it. No sample of the internal
command position was available. The mechanism and a reliable recovery
procedure remain open. The [position policy](../ess_position.md#exact-final-position-completion)
requires exact feedback for missed-RUNNING confirmation. With RUNNING
observed, completion can still be reported with `position_mismatch`.
The two policies explain why a terminal status and the recorded
endpoint can answer different questions.

## A11e on the camera

Each run: the shaft accelerates to 30 rpm, runs about 0.15 s, switches at the
input edge to the positioning speed and rests. Total travel 198-200 steps,
equal to the drive's upper bound. From the switch (where the speed starts to
rise) to rest the camera measures 94-106 steps; locating that point costs
about ±5 steps, so the camera cannot settle the 1-6 steps by which the drive's
lower bound exceeds +100. A plausible cause is that the drive counts the
fixed length from its command position, which leads the encoder at 30 rpm. It
is not established; missing is the command position or the following error at
the switch. The verdict stays FAIL without a tolerance.

## Harness fixes

- `velocity-jog-pv` PV6 runs alone. PV6 selects drives 2 and 4, which ends the
  binding of drive 1's velocity snapshot, so the run's `velocity restore` of
  the JOG words the J cases changed was refused `unavailable` and drive 1 kept
  JOG speed -60 rpm (65476). It was restored on the bench with one 120 rpm
  cell run (the run writes its own words: [120, 100, 100] read back). Test:
  `test_pv6_runs_alone`.
- `bench_multi.group_state` returns signed positions. Drive 2 stood at
  -225624; the unsigned word 4294741672 went into `group reference` and
  `group axis 2 origin`, so every absolute plan with drive 2 was refused
  `invalid` before any frame (G1, G3; first seen today because all earlier
  runs had positive positions). Test: `test_group_read_positions_are_signed`.
- `velocity-jog-pv` case C5 (the ramp words above), with its test.
- `bench_camera compare` marks a position change whose interval holds a frame
  gap over 21 ms (`gap_ms`): the soak's one camera mismatch above. Test:
  `test_frame_gap_marks_the_change`.

## `driver set` refused after our own write (fixed)

In D5 (drive 4), `driver set subdivision 1000` right after the 51200 change was
refused `invalid`, operation 0, no reason; a later identical command was
admitted. Each write was preceded by `driver read`, `io read`, `read config`
and `read state`.

Cause (code and native test): a settings write leaves the retained
configuration words at their values from before the write. The next
`read config` compared 51200 with that 1000, took our own confirmed write for a
drive change and invalidated the axis again, which made the `driver read` done
just before it stale. The core then refused the write for stale settings
(`STALE_SETTINGS`, shown as `invalid`). The later attempt passed because the
retained words were then 51200.

Fix (`9195812`): a single word whose checked readback equals the request is
copied into the configuration words and the group's settings cache; their
freshness stays revoked, so fresh reads are still required, and a later drive
change is still found. Native regression `confirmedWriteIsTheNextBaseline` in
`driver_app_test` fails without the fix and passes with it; 179 of 179 native
tests pass.

Bench (`sub_repro_*`, drive 4, no move, each write after the four reads):

| Image | Round trips 1000 to 51200 to 1000 | Restore |
| --- | --- | --- |
| `b3571ab` | 1 | refused `invalid` (operation 0), admitted on the second try after the same reads |
| `9195812` | 3 | admitted on the first try each time |

Image `9195812`: Arduino `bench_s3_load_timer`, 1,071,504 bytes, SHA-256
`1CE6D965…16DD3E93` (`build/bench/2026-12-16_img919`). Regression on it:
`quick` on drives 1, 2 and 4 (10 of 10 probes each), P1 (`wb13_919_p1`, 8
runs), J1 and PV1 (`wb14_919_j1pv1`) and S1 (`wb11_919_s1`: home 35, pairs
+-500, the soft-limit enable route, host limits [-500, 500] installed after
the readback) all PASS. On this image a stale `driver set` refusal
gave no reason. The [later `ce946be` check](2026-12-16_acceleration_ramp_bench.md)
recorded `settings_stale`, `configure` and `driver read` after reset,
with no frame sent.

Other refusals before any write, all by design: B1 and the first motion run were
refused `move_readiness`/`start_speed_relation` (profile stages earlier in the
same controller session revoke the group start-speed relation); each was
rerun after the interlocked controller reset (4 resets today). The first R2
attempt was refused because an ad-hoc script had left a profile snapshot open;
it was forgotten and R2 rerun.

## Not done

The camera cases were run on unloaded shafts. They do not address loaded
mechanisms, linear travel, electrical timing or restart behavior. The
post-R2 offset and A11e lower bound remain unexplained.

## Ending state

`baseline-compare` on image `9195812` (`wb21_919_compare`): 573 fields, 0
different, 0 unknown. Drives 1, 2 and 4 at addresses 1, 2 and 4, 115200 8N1,
enabled, stopped and alarm-free; outputs off; COM13 closed. Image `9195812` is
flashed. Writes today: case moves and stops, velocity, JOG and PV words,
profile and homing words, subdivision changes and position limits on drive 4,
the S1 soft-limit pairs, enable and auxiliary, home 35 on drive 4, release and
enable on drive 4, all restored. No save or communication write. Four
interlocked controller resets. Relay totals: relay1 256, relay2 1194 (today
relay1 +8, relay2 +56, of which the soak relay2 +42).
