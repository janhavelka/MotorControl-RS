# Velocity acceleration ramp on the bench (16 December 2026)

Bench check of `ce946be`: the velocity ACCELERATION ramp
([velocity guide](../ess_velocity.md#acceleration-ramp)) and the
`settings_stale` refusal reason. Image `ce946be` (Arduino `bench_s3_load_timer`,
SHA-256 `A2B593C0…057A5B4C`) was flashed on COM13. Free shafts, no load,
existing wiring. Drives 1, 2 and 4: model `0x4EEA`, firmware `0x0029`,
subdivision 1000. Evidence is in `build/bench/2026-12-16_imgce9*` and
`build/bench/2026-12-16_wb21_ce9_compare`. The camera was not used.

## Results

| Check | Drive | Result |
| --- | --- | --- |
| `quick` | 1, 2, 4 | PASS |
| ACCELERATION without the `ramp-time` fact | 2 | `qualification_required`, no operation |
| `accel 70 30 rpm/s` at 30 rpm (428.57 ms, EXACT) | 2 | `invalid`, no operation |
| `velocity 30 rpm native 1000 accel 120 60 rpm/s normal` | 2 | Staged and read back [30, 250, 500]; run observed. Ramp fit from drive positions before the timed stop: 0.25 s. Travel 557 (about 555 expected with a 500 ms deceleration) |
| `velocity -60 rpm native 1000 accel 100 70 rpm/s normal ramp-round nearest` | 2 | [65476, 600, 857], `requested_ramp_ms` [600, 857.14]; read back equal; observed. Fit 0.59 s. Travel -1115 (about -1108 expected) |
| `velocity 180 deg/s motor 1000 accel 720 360 deg/s2 normal` | 2 | [30, 250, 500]; read back equal; observed. Fit 0.23 s. Travel 556 |
| `velocity restore 53` | 2 | Wrote back the first read of the boot, [120, 100, 100]; `velocity read` equal |
| `driver set subdivision 1000` after a controller reset, no `driver read` | 2 | `invalid`, `reason` `settings_stale`, `purpose` `configure`, `read_first` `driver read`, operation 0, no frame |
| `baseline-compare` | 1, 2, 4 | 573 fields, 0 different, 0 unknown |

The fits use `bench_velocity.ramp_fit` on `read state` samples taken about
45 ms apart, with the start bound to the trigger acknowledgement. They agree
with the staged acceleration words within one sample interval. This supports
the camera rule of the [second camera day](2026-12-16_camera_campaign_2.md);
it is not a separate shaft measurement.

## Harness error during the first attempt

The first script (`imgce9_accel`) did not release its read results. After
the first mapped run the console's result table was full: every later read
and run was refused `results_full`, and the restore `unavailable` because its
fresh state read had been refused; each before any frame. Drive
2 kept the run's words [30, 250, 500] until the second script restored
[120, 100, 100]. The script was fixed to release each result after reading
it (`release ID`; the console keeps 12 results). No firmware change was
needed.

## Writes and ending state

Writes: four JOG stagings on drive 2 (three runs and the first attempt's
run), their starts and normal stops, and one `velocity restore`. No settings,
save or communication write. One interlocked controller reset. Ending state:
baseline, 573/573 equal; drives 1, 2 and 4 at addresses 1, 2 and 4, 115200
8N1, enabled, stopped and alarm-free; outputs off; COM13 closed.
