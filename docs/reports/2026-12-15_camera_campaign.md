# Camera campaign and images c31eb41 and b3571ab (15 December 2026)

A camera facing the three shaft ends gives the first shaft measurement that
does not come from the drives' own reports. Method and limits are in
[bench camera](../bench_camera.md). Free shafts, no load, existing wiring
(owner direction of 11 December: no rewiring). Drives 1, 2 and 4: model
`0x4EEA`, firmware `0x0029`, subdivision 1000, encoder 4000 lines.

- C1-C5: image `84db225` (SHA-256 `B3077ACA…C2421F`).
- D1-D3 and the regression: image `c31eb41` (Arduino `bench_s3_load_timer`,
  SHA-256 `D6787680…C2A04681`), flashed after a `baseline-compare` of 573
  fields, 0 different (`wb21_cam_preflash`), and checked with `quick` on drives
  1, 2 and 4 (PASS).
- The fix and its rerun: image `b3571ab` (Arduino `bench_s3_load_timer`,
  1,071,104 bytes, SHA-256 `080D0374…629D38`), checked with `quick` on drives
  1, 2 and 4 (PASS).

Run folders are `build/bench/2026-12-15_cam_*`, `_d2_clear`, `_d3_endpoint`,
`_imgc31*`, `_imgb35*`, `_wb09_cam_a1`, `_wb*_c31_*` and `_wb*_b35_*`; tracks are
`build/bench/camera/track-*.csv`. Each camera run was a host script around
the ordinary console commands, with the tracker running beside it.

## Results

| Case | Drives | Result |
| --- | --- | --- |
| C1 scale and sign | 1, 2, 4 | 12 moves each, 37 to 2000 steps at 60 rpm. Camera against drive: slope 0.9995-1.0004 degrees per reported degree, residual at most 1.37 degrees. A positive position change turns the shaft counter-clockwise, seen facing the shaft end. Each move's camera turns match the drive within 0.005 turn (1.5 degrees) |
| C2 ramps | 1, 2, 4 | Acceleration word 300, 500, 1000 and 2000 at 60, 300, 1000 and 2000 rpm. The word is the time in ms from standstill to the commanded speed, whatever the speed. Measured 293-359, 466-526, 954-1060 and 1840-2053 ms. Cruise speed 0.992-0.9998 of the command; drive 2 runs about 0.25 % slower than drives 1 and 4. Camera distance equals drive distance within 0.001 turn up to 100 turns. First camera motion 47-108 ms after the host sent the move; this includes the camera's own delay |
| C3 stops | 1, 2, 4 | 1000 rpm, deceleration word 1000. `stop normal`: deceleration 940-1090 ms, 9.26-9.31 turns. `stop fast`: deceleration 40-82 ms, standstill 128-153 ms after the stop was sent, 0.85-1.03 turns |
| C3b escalation | 1, 2, 4 | `stop fast` sent 330 ms into a normal stop: standstill 87-122 ms after the fast stop, 0.60-0.69 turn, 3.7 turns shorter than a normal stop. Totals match the drive within 0.004 turn |
| C4 release and enable | 1, 2, 4 | Six cycles per drive. Release lets the shaft relax 0.10-0.26 degrees; enable pulls it 0.18-0.29 degrees back to the same place each cycle. The first enable after moves jumped drive 1 +1.91 degrees (+5 steps reported), drive 4 +2.59 degrees (+7) and drive 2 -0.93 degrees (-2). The reported position follows the shaft: drive 2 reported 130780 then 130779 at each enable |
| C5 homing | 1, 2, 4 | Methods 33 and 34, four homes each per drive, all ending at position 0 (table below). Homing words restored to `[24, 120, 60, 100, 0, 0]` and read back equal |
| D1 endpoint | 4 | Serial ±2000 at 300 rpm, 12 moves: reported endpoints alternate -1 and 2000 (each change ±2001). Camera, comparing rest positions at the same shaft angle: each move turned 720 degrees minus 0.02-0.16 degrees (mean -0.10, n = 11) |
| D2 endpoint after clear | 4 | `position-clear` at -1, then the D1 moves: 0 and 2001. The span is still 2001 |
| D3 endpoint, drive-reported | 1, 2, 4 | Below |

Homing, shaft angle of the home position:

| Drive | Method 33 spread | Mean | Method 34 spread | Mean |
| --- | --- | --- | --- | --- |
| 2 | 0.66° | 332.19° | 0.48° | 336.84° |
| 1 | 0.22° | 292.95° | 0.52° | 297.16° |
| 4 | 0.25° | 305.49° | 0.36° | 309.32° |

Method 34 homes 3.8-4.6 degrees past method 33 on every drive. `home 35` was
refused `stored_auxiliary_differs` (it needs `home auxiliary 7`); method 35 was
already measured in wired bench 10 and the 15 December leftovers.

## Endpoint offset (E1)

Wired bench 09 recorded drives resting one or two increments off the commanded
target (E1) and left open whether the shaft or the report is off. D3 repeated
it on all three drives with plain relative moves:

| Moves | Drive 1 | Drive 2 | Drive 4 |
| --- | --- | --- | --- |
| ±2000 alternating, 300 rpm, 6 moves | every change ±2001 | every change ±2001 | - |
| +2000 three times, then -2000 three times, 300 rpm | - | - | +2001, +2000, +2000, -2001, -2000, -2000 |
| ±1000 alternating, 60 rpm, 4 moves | - | - | every change ±1001 |
| ±100 alternating, 300 rpm, 6 moves | - | - | every change ±101 |

Every move ended `succeeded`/`observed` with the reported position unchanged
1.5 s later. In D3 the first move after a direction change reported one step
more than commanded, and further moves in the same direction reported exactly.
The pattern is not fixed: in C1 (image `84db225`, before the homing runs) drive 1
reported 249 for +250 and -349 for -350 and the other changes exactly, and in
wired bench 09 drives 1 and 2 were exact while drive 4 rested one step short.

The camera (D1) shows the shaft travels the commanded distance, less than half
a step short, while the report says one step more. The offset is in the drive's
reported position (`0x000A`), not in the shaft. How the drive forms that report
is not documented.

Effects:

- K-01: for a free shaft at subdivision 1000, the reported endpoint can differ
  from the shaft by one step in either direction. The library keeps exact
  matching (decision of 4 December), so such a move found idle without a
  `RUNNING` report stays unconfirmed. A one-step tolerance is now a measured
  option for the owner rather than an unknown. A1's -2002 shows that an
  input-started return can be off by two.
- The `input-start-single` A1 drive-reported FAIL on `c31eb41`
  (`wb09_cam_a1`, returns -2001/-2002 against -2000) is this offset. Its
  controller-timestamped level passed with 20 attributed single starts. The
  no-tolerance endpoint rule stays.

## Regression and the input-start fix

| Image | Run | Result |
| --- | --- | --- |
| `c31eb41` | `quick` 1, 2, 4 | PASS |
| `c31eb41` | A1 `wb09_cam_a1` | controller-timestamped PASS; drive-reported FAIL by E1 (above) |
| `c31eb41` | P1 `wb13_c31_p1b`, J1 and PV1 `wb14_c31_j1pv1b` | PASS (first attempts were refused before any write: D3's saved profile snapshot was still open; restored and forgotten first) |
| `c31eb41` | B1 `wb09_c31_b1b` | every arm refused `move_readiness` before any write: the profile stages earlier in the same controller session revoke the group start-speed relation. Interlocked controller reset |
| `c31eb41` | B1 `wb09_c31_b1c` | every trial indeterminate on `spacing`, drive 1: one late sample, spacing 105.9 ms against a 50 ms poll |
| `b3571ab` | `quick` 1, 2, 4 | PASS |
| `b3571ab` | B1 `wb09_b35_b1` | controller-timestamped PASS, single attributed starts; late samples 0, spacing at most 68 ms over 300 member results. Drive-reported FAIL by E1 only (2001, -2001, 1999) |
| `b3571ab` | A1 `wb09_b35_a1` | controller-timestamped PASS; drive-reported FAIL in trial 18 only (drive 4 -2001, E1) |
| `b3571ab` | P1 `wb13_b35_p1`, J1 and PV1 `wb14_b35_j1pv1` | PASS |

Cause of the B1 spacing failure: `c31eb41` reread each member's stored words
row by row at the trigger, so eight reads fell between drive 1's last state
read (its pre-edge sample) and the input ON. The gap exceeded twice the poll
interval and the firmware marked the spacing missing. Fix (`b3571ab`): the
trigger reads every member's mode and stored words first, then io and state
for each participant, so each pre-edge state read stays next to the edge.
`testGroupMembers` now checks that order and the frame count from the last
state read to the ON; it fails on the old order.

## Not done

Camera tests stopped at dusk: creep and failed stops under the camera, A11e
(p29 fixed length), start spread of group moves, a soak, JOG and PV speed and
ramps under the camera. They need only the camera and daylight. The
velocity-mode ramp (`0x001D`) was not measured with the camera, so the
ACCELERATION policy stays unsupported. Loaded mechanisms, linear travel,
electrical timing and power cycles need hardware that is not on the bench.

## Ending state

Image `b3571ab` is flashed. Final `baseline-compare`
(`wb21_b35_final_compare`): 573 fields, 0 different, 0 unknown. Drives 1, 2
and 4 at addresses 1, 2 and 4, 115200 8N1, enabled, stopped and alarm-free;
outputs off; COM13 closed.

Writes: case moves, stops, profile and homing-word changes with their
restorations, homing runs, `position-clear` on drive 4, input function
installs and restorations on drives 1, 2 and 4. No save and no communication
write. One interlocked controller reset and two flashes. Relays: 12 relay1 and
16 relay2 ONs added (6 and 8 per image), totals relay1 248, relay2 1138.
