# Group stop settling after faster reads (14 December 2026)

## Result

The K1 soak on image `07b0f65` stopped at its 14th case, and the deliberate
rerun stopped at its second. The reruns support two different checks for post-stop settling.
After a stop, the speed word lags and the position can still change by one
increment ([post-stop settling](../ess_position.md#post-stop-settling)). Faster
reads now see both effects. A state read takes one FC03 request, about 10 ms
instead of 25 ms (`11b8ef3`), and the USB console drain (`dde1724`) removed the
host-side gaps. The first read after a group stop now arrives 27 to 85 ms after
the stop ends. It arrived 97 to 269 ms after on images F to I, and 106 to 218 ms
after in the 10 December soak. The harness now waits for each member, and the
firmware handles the measured one-count settling case. No timeout was changed and nothing is
retried. A later overnight soak stopped after a completed plan. Its log
lacked speed words. The rerun supports a similar explanation (section 3).

## 1. Harness: a stop check that ended on one member's settling

K1 soak `2026-12-14_wb20_k1`, case 14 `group_stop_fast`: "group stop evidence
uncertain: drive 4 not reported stopped". The group stop succeeded and every
member reported raw motion 0. The harness then read each member in turn:

| After the stop (ms) | Drive | RUNNING | Speed | Position |
| ---: | ---: | --- | ---: | ---: |
| 29 | 1 | clear | 59 | 20075 |
| 56 | 2 | clear | -43 | 46878 |
| 85 | 4 | clear | 2 | 45045 |
| 113 | 1 | clear | 10 | 20075 |
| 142 | 2 | clear | 0 | 46878 |
| 169 | 4 | clear | 2 | 45045 |
| 197 | 1 | clear | 0 | 20076 |
| 256 | all (group read) | clear | | 20076, 46878, 45044 |
| 519 | 4 | clear | 0 | 45044 |

The old `stopped_states` ended the wait as soon as any member's position
changed. Drive 1 settled by one increment at 197 ms, so the wait ended with
drive 4's last sample still showing speed 2, and the check flagged it. Drive 4
reported speed 0 at 519 ms. All reported positions stayed within one
increment. There was no independent shaft trace.

An analysis of 191 group stops on images F, G, H and I, the 10 December soak and
this run shows the speed word staying nonzero with RUNNING clear for up to about
260 ms while the reported position stayed unchanged. The value either decays (time constant
about 25 to 58 ms) or holds (drive 4: 2, then 2). One-increment settling occurs
0.2 to 0.45 s after the stop. Earlier images read late enough that the speed word
was already 0.

Fix (`scripts/bench_multi.py`): `stopped_states` judges each member on its own
reads. A member is done after two reads in a row with RUNNING clear, speed 0 and
positions within one increment. Drift beyond one increment from the
member's first sample ends the wait. Missing state or position also
ends the current check without establishing standstill. The time
limit is unchanged. `test/bench_multi_test.py` replays the case-14 trace and a
slow two-increment drift.

## 2. Firmware: settling after the stationary sample revoked member origins

Rerun `2026-12-14_wb20_gsf` (`--only group_stop_fast group_stop_normal`, same
image, controller restarted first). One `group_stop_normal` case passed. In
`group_stop_fast`, the return plan after the stop was refused
`unavailable`/`absolute_not_ready` for drive 1, and the case ended.

| Console id | Read | Drive 1 | Drive 2 | Drive 4 |
| --- | --- | --- | --- | --- |
| 210, 216 | single reads | speed 59, then 7, at 21471 | | |
| 222, 228 | single reads | speed 0 at 21471 | | |
| 230 | group read | 21471 | 45486 | 46435 |
| 232 | group read | state not current | state not current | 46435 |
| 234 | group read | 21470 | 45487 | 46435 |
| 236 | `group show` | `origin_known` false | | |

Read 222 was the first stationary sample (RUNNING clear, speed 0). It ended the
member's pending motion observation. That guard comes from wired bench 20 G3
(`6fa5512`). Drives 1 and 2 then settled by one increment. The
next group read saw a changed position with no motion of ours pending, treated
it as untriggered motion and revoked both origins. The selected-axis path uses
the same rule (it only applies when the position word order is known).

Fix (`examples/probe_cli/ProbeApp.cpp`): the sample that ends the pending
observation also records a settling baseline. A later position within one
increment of it, decoded in the checked word order, is post-stop settling and
keeps the coordinates. A larger change, a speed word, RUNNING or a release still
revokes them. An idle drive with no move or stop of ours has no baseline, so one
increment still revokes. The baseline is cleared with the coordinates. Native
regressions:

- `testPostStopSettlingKeepsMemberOrigin` (`group_app_test`): +1 across the word
  boundary and -1 keep the origin and the return plan is admitted; two
  increments from the next baseline revoke; an idle member still revokes on one.
  Without the fix the group read after the settling fails, as on the bench.
- `testSettlingAfterStationarySampleKeepsOrigin` (`simple_motion_app_test`): the
  same rule for the selected axis with explicit coordinates after a move (+1 and
  -1 keep, +2 revokes; +1 revokes without the fix). The simple commands' RAM zero
  already ignores feedback changes.

## 3. Harness: a reference from a sample before the speed word reached 0

The overnight K1 soak `2026-12-14_wb20_k1night` on image `1abafb8` (this fix
plus TL57 stage 08) stopped at its 12th case, `group_absolute_sequential`. The
plan to 2000/-1500/500 completed with every member's completion observed. The
end read and the next plan's read came 19 and 63 ms after the plan finished.
The harness then asked for drive 1's reference, and the firmware refused it
`reference_not_ready`. The group read output has no speed word, so the soak
record cannot show the cause.

Deliberate rerun `2026-12-14_refready/raw1`: the same console sequence for
eight plans with `debug raw`, so every state reply's speed word is copied.
Drive 1, which has the longest move and finishes last, read with RUNNING clear
and in-position set:

| Plan | ~50 ms after | ~110 ms after | Reference | ~300 ms after |
| ---: | ---: | ---: | --- | ---: |
| 1 | 41 | 1 | refused | 0 |
| 2 | -44 | -2 | refused | 0 |
| 3 | 2 | 2 | refused | 0 |
| 4 | -5 | -5 | refused | 0 |
| 5 | 46 | 3 | refused | 0 |
| 6 | -46 | 0 (550 ms, host pause) | admitted | |
| 7 | 6 | 6 | refused | 0 |

Drives 2 and 4 read speed 0 every time. Each refused reference was admitted
from the read 0.9 s after the plan. The firmware is right: a reference needs a
stationary sample, and speed 0 is part of that rule. The harness asked too
early. It only waited for stationary reads after a stop.

Fix (`scripts/bench_multi.py`): after a plan, `submit` runs the same
`stopped_states` wait as after a stop. The [current check](../../scripts/bench_multi.py) requires a pair
of stationary readings per member before the deadline. The final
sample alone is insufficient. `test/bench_multi_test.py` replays
plan 1 and a held speed word.

Rerun `2026-12-14_wb20_refready` (smoke, `--only` the four group plan cases,
controller restarted first): 16/16 completed (5 absolute sequential, 2 absolute
staged, 5 relative sequential, 4 relative staged), 0 anomalies, session PASS.
The wait saw 15 nonzero speed samples on drive 1 (1 to 51 counts either
way). All of them cleared before the reference.

## Verification

Commit `3864f98`:

- Native suite 171/171; full `verify.py` (package, four Arduino and four IDF
  builds) PASS; CI run 49353605882 PASS.
- Arduino image SHA-256 `DC1A8015…EB89DC` flashed to COM13.
- Rerun `2026-12-14_wb20_settlegsf` (`--only group_stop_fast group_stop_normal`,
  20 cases, controller restarted first): 20 completed (11 normal, 9 fast), ended
  by the case limit, 0 anomalies, 0 stale reads, 0 refusals, 0 stop problems.
  The drive-reported and controller-timestamped checks passed. 42
  one-increment position changes after moves occurred; none revoked a
  coordinate. No relay use (totals stay relay1=220, relay2=730).
- Short regression: `quick` on drives 1, 2 and 4, `bench_motion` forward and
  normal stop on drive 1, all exit 0.
- Ending state `2026-12-14_wb21_settleend`: 573 values compared, 0 differ,
  0 unknown.

Image `1abafb8` (this fix plus TL57 stage 08, Arduino SHA-256
`79614B34…1D566C`): the same short regression passed, with 573/573 equal
(`2026-12-14_wb21_tl57img`) before the overnight K1 soak. That soak stopped at
case 12 (section 3). The harness fix and its rerun are in section 3. The
overnight K1 soak restarts with the fixed harness and has its own record.

Evidence: [2026-12-14_group_stop_settling_evidence.zip](2026-12-14_group_stop_settling_evidence.zip)
(K1 run, both reruns, the regression, the ending state and the group-stop
analysis; flash images left out) and
[2026-12-14_reference_wait_evidence.zip](2026-12-14_reference_wait_evidence.zip)
(the overnight run to case 12, the `debug raw` rerun with its script, the
16-case rerun and the regression on `1abafb8`).

## Not measured

- Drive 4's speed word between 169 and 519 ms after the stop.
- When each member stops inside a group stop.
- The update rate of the speed word.
- Settling beyond one increment or later than 1.5 s after a stop (the 12 November
  report saw one change at an unknown time within 10 s).
