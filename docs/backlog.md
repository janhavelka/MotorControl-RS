# MotorControl-RS findings and qualification backlog

The [software queue](prompts/ess_driver/README.md#where-to-start) has
completed [07](reports/2026-12-28_ess_07.md#independent-review),
[19](reports/2026-12-28_ess_19.md#independent-review),
[20](reports/2026-12-29_ess_20.md#current-g0-evidence) and
[21](reports/2026-12-30_ess_21.md#independent-audit-of-7ca5b62) at G0.
The tuning and output paths now retain their original restore sources.
Drive 4 word 30 still needs independent minimum rpm and activation
evidence. The [stage 20 inputs](reports/2026-12-28_ess_19.md#inputs-for-stage-20)
cover PT controls, case dispatch, grading and separate profile adapters.
The [stage 20 rehearsal](reports/2026-12-29_ess_20.md) checks discovery,
standstill, addressed stops, the ordinary start setter, group cases,
and K1 and K2 accounting offline. Keep the staged B08 and B08v evidence
separate. Both candidate simulations checked all 12 H9 choices at both offsets.
Require verified same-member inverses, fresh stops and original health
samples for every workload. The [stage 21 report](reports/2026-12-30_ess_21.md)
tracks the candidate receipt, image joins and remaining gates.
Both reset cases now compare a fresh profile with the original before
credit. [Fixture selection](verification.md#fixture-plan-review) stays
locked during G0. Keep the [six simulated failures and 98 refusals
per image](reports/2026-12-30_ess_21/routes.md). K2 cannot reinstall
the qualification required by drive 4. Earlier assignments remain
case references with dated results. Only the [final campaign](prompts/ess_driver/12_qualification.md)
can run admitted physical cases, with separate evidence for each profile.

**27 December 2026 · Drive 4 restored.** The [follow-up](reports/2026-12-27_offline_followup.md)
records all seven software and test items and the three-drive regression.
L1 still needs independent start-speed evidence.

The [implementation handoff](reports/2026-12-27_ess_prompt_review.md)
assigns the remaining gaps. [Selected](reports/2026-12-27_ess_13.md) and
[group](reports/2026-12-27_ess_14.md) position checks have offline
coverage. [Active target restoration](reports/2026-12-27_ess_15.md)
passed on both simulated frontends. [PT restoration](reports/2026-12-27_ess_16.md)
and [endurance cleanup](reports/2026-12-27_ess_17.md) have offline
runner tests. [SAVE restart verification](reports/2026-12-27_ess_18.md)
passed on both simulated frontends. Physical field survival remains open.
The [individual review](reports/2026-12-27_ess_prompt_review.md#individual-findings)
separates premature PT returns, repeated host stop calls and actual
console writes. Preserve the [PV6 cases](reports/2026-12-27_ess_prompt_review.md#offline-cleanup-reproductions)
as regressions. Stage 07 verified addressed stops, stable standstill
and same-drive restoration with fakes. Keep PV6 offline until the
frozen campaign.
Both simulated frontends now refuse [function 7](reports/2026-12-27_ess_13.md)
on start-word drift or expiry. Group installations bind to one
declaration. Stages 11 and 12 need a compatible firmware image,
[measured minima](bench_scenarios.md#group-position-evidence) for
affected members, verified inverses and separate stop evidence.
Stage 18 fixed [early parent reads after SAVE](reports/2026-12-27_ess_prompt_review.md#nested-save-quiet-period).
[Stage 09](reports/2026-12-27_ess_09.md#verification) checks both routes after
acknowledgement and loss. Stage 10 owns
[D2/D3 contradictory discovery identities](reports/2026-12-27_ess_prompt_review.md#discovery-identity).

| Where to start | What remains |
| --- | --- |
| [Drive 4 and the bench](#drive-4-and-the-bench) | Resolve the L1 refusal before mode 1. |
| [Reproduced software defects](#reproduced-software-defects) | Seven corrections integrated. Remote CI and physical qualification remain open. |
| [ESS motion](#native-ess-coverage) and [drive behavior](#exact-drive-behavior-and-motion-evidence) | Distinguish application refusals, observed failures and missing physical measurements. |
| [Stored motion and tuning](#stored-motion-and-tuning) | Resolve PT and PV starts, velocity limits and disputed settings. |
| [Transport and persistence](#transport-endurance-and-platform-qualification) | Trace unexplained replies, loss and timing. Verify restart effects field by field. |
| [Multiple drives](#multi-drive-broadcast-and-input-triggered-motion) | Keep production broadcast disabled. Check per-member timing and restoration. |
| [Release evidence](#coverage-by-release-image) and [ZIP hashes](#release-archive-checks) | Keep image results separate. Two earlier ZIP hashes could not be reproduced. |
| [Lichuan](#release-and-future-profiles) and [integration](#maintenance-and-fieldcore-integration) | Qualify each fixture and consumer separately. |

Maintain each current finding here. The [ESS plan](prompts/ess_driver/README.md#assignments)
sets execution order. The [reports](reports/README.md) and [archive](archive/README.md)
retain the trial records, including failed attempts. The
[previous checklist](https://github.com/janhavelka/MotorControl-RS/blob/1372b7f1d6654319d2588e76391b79705b19badd/docs/backlog.md)
preserves the full delivery history and earlier audit dispositions.
A completed assignment can still have open qualification work.

## Drive 4 and the bench

**[Stage 05 · Blocked](reports/2026-12-28_ess_05_review.md).** [Recovery](reports/2026-12-27_offline_followup.md#bench-recovery)
verified binding 21 and restored drive 4 home RAM once from the first
read, 3807. The [failed S4 session](reports/2026-12-26_ess_05.md)
had requested the evicted second read, 3815. The fresh comparison,
three stops and S4 mode 0 passed. The final check matched all 573 fields.

**Open · L1 refused before transmission.** The earlier five-word
profile stage revoked drive 4's start-speed qualification. Obtain
independent evidence for the minimum rpm and activation of word 30
on this drive and configuration, even if the RAM guard clears. Use the
[checked install](bench_scenarios.md#selected-position-evidence) on the
current binding with the exact layout. Require three drive 4 L1 mode 0
passes at both levels and verified cleanup before separate S4 mode 1. See the
[regression](reports/2026-12-27_offline_followup.md#bench-regression).
Keep S3 and S6 traffic and standstill checks open on hardware.
Stage 04 still needs the drive 1
[H0/H7/H8/H9 regression](reports/2026-12-25_ess_04.md). Hands-on work
remains deferred under the [bench guidance](hardware_bench.md#fixture-and-standing-authorization).

## Reproduced software defects

The [26 December corrections](reports/2026-12-26_audit_corrections.md)
cover the two cases below, two input-start evidence defects, unknown
velocity-limit requests, interrupt grading and the decoder fixture.
The fixes were integrated after the stage 08 handoff at `3eefd02`.
The [integration review](reports/2026-12-27_audit_integration.md)
records the additional boundary cases. Remote verification remains
disabled. The tables below preserve the original failures. No drive
results changed.

The [offline follow-up](reports/2026-12-27_offline_followup.md) collects
the next seven items. It covers the host tools' start-speed assumptions,
restoration checks, stop timing, input assignments and test evidence.
Physical qualification remains open beyond the recorded checks.

The [13 and 14 audit](reports/2026-12-27_ess_13_14_audit.md) reproduced
stale position evidence across selected and group reads, input changes
after arming, serial dispatch past profile expiry and later group starts
after an earlier member failed. The fixes and independent stop checks
are software only. Drive 4 still needs a measured minimum for word 30.

The 25 December audit reviewed [`f79b579`](https://github.com/janhavelka/MotorControl-RS/commit/f79b579c7967d02f98ca47bc4be1950df65383e1).
Both cases reproduced on 26 December at
[`fa68a24`](https://github.com/janhavelka/MotorControl-RS/commit/fa68a242d51957145eacb2a88465e3132de41970)
with C++17 and the [runner](../test/runner_test.cpp) and
[TL57 velocity](../test/tl57_velocity_test.cpp) fixtures. The probes sent
no device traffic. Fresh host probes at `86863e8` reproduced both cases,
including the early poll controls and positive and negative JOG inputs.

### Transmit-only deadline and cancellation

**Medium · Runner.** At `86863e8` and `41128bd`, the `!closed` guards
skipped both cutoffs on a late empty poll. A delayed poll could return
`SILENT` and suppress recovery even when the request expired or was
cancelled before the window closed. No missed physical stop was shown.

[`examples/common/RtuRunner.cpp:654-668`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/examples/common/RtuRunner.cpp#L654-L668) · [`examples/common/RtuRunner.h:109-117`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/examples/common/RtuRunner.h#L109-L117) · [`examples/common/RtuBusOwner.cpp:167-170`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/examples/common/RtuBusOwner.cpp#L167-L170) · [`docs/runner.md:185-202`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/docs/runner.md#L185-L202) · [`test/runner_test.cpp:1368-1384`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/test/runner_test.cpp#L1368-L1384)

Use the broadcast fixture with a 200000 µs silent window. Complete TX
at 2160 µs and release DE normally. With an empty RX watermark, compare
a poll at the earlier cutoff with the first poll at window closure.

| Deadline (µs) | Captured cancellation (µs) | Next poll (µs) | Runner result | Recovery required |
| ---: | ---: | ---: | --- | --- |
| 100000 | none | 100000 | `REQUEST_DEADLINE` | yes |
| 100000 | none | 202160 | `SILENT` | no |
| 300000 | 100000 | 100000 | `CANCELLED` | yes |
| 300000 | 100000 | 202160 | `SILENT` | no |

The window ends at 202160 µs. A poll at 301000 µs also returned `SILENT`
for deadlines of 202159, 202160, 202161 and 300000 µs. Only the first
of those four deadlines clearly precedes closure. The later watermark
set `closed` and skipped both earlier cutoffs in [the runner](../examples/common/RtuRunner.cpp).
The [owner](../examples/common/RtuBusOwner.cpp) maps `SILENT` to `SENT`
and retains execution uncertainty for a transmitted request. The probe
exercised the runner directly. `SENT` gives no drive acknowledgement.

**Correction.** The earliest cutoff strictly before closure wins.
Expiry wins a tie with cancellation. A qualified window ending at
the cutoff still closes normally, even if observed late.
`testTransmitOnlyWindow` covers the ordering, overflow and recovery.
Noise followed by t3.5 silence cannot satisfy a transmit-only window
or mask a stalled capture.

### TL57 JOG speed limit

**Low · Admission.** At `86863e8` and `41128bd`, the TL57 profile
accepted an approximate speed whose uncertainty crossed either
configured limit. The encoded speed stayed within the limit.

[`src/profiles/lichuan_tl57_rs485/Velocity.cpp:95-115`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/src/profiles/lichuan_tl57_rs485/Velocity.cpp#L95-L115) · [`src/Axis.cpp:701-729`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/src/Axis.cpp#L701-L729) · [`docs/axis_contract.md:254-261`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/docs/axis_contract.md#L254-L261) · [`src/profiles/ess_rs/Velocity.cpp:161-169`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/src/profiles/ess_rs/Velocity.cpp#L161-L169) · [`test/tl57_velocity_test.cpp:82-99`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/test/tl57_velocity_test.cpp#L82-L99)

Use the TL57 JOG fixture with `maximumRpm` set to 3000. Request
1884955592153875/100000000000 radians per minute in the `MOTOR` frame
with `NEAREST` rounding. Enable approximation and set both approximation
and quantization allowances to 1e-8 rpm.

Both signs gave the same decisions. The table shows magnitudes using the
same denominator of 100000000000 for each numerator.

| Absolute numerator | Approximate rpm | Outer bound in rpm | JOG preparation |
| ---: | ---: | ---: | --- |
| 1884955592153775 | 2999.9999999998395 | 2999.9999999998822 | accepted |
| 1884955592153875 | 2999.9999999999986 | 3000.0000000000414 | accepted |
| 1884955592153975 | 3000.0000000001578 | 3000.0000000002005 | refused |

At the middle value, [the profile](../src/profiles/lichuan_tl57_rs485/Velocity.cpp)
checked the center estimate without its 4.2632564145605992e-11 rpm error
bound. It prepared +3000 or −3000 rpm. The [axis contract](axis_contract.md)
requires refusal when uncertainty crosses the limit. The prepared word
itself remains within the limit. No overspeed was measured.

**Correction.** Admission checks both signed bounds against the
configured maximum. Only the first row passes for either sign.
Exact rational and rounded-word checks still apply.

## Native ESS coverage

The [operation inventory](ess_api_cli_coverage.md#coverage-and-explicit-gaps)
has four gaps. They concern position replacement, negative homing methods,
offset writes and the earlier collision registers. The [drive review](reference/16_ess_driver_reaudit.md)
and [transport review](reference/15_ess_transport_reaudit.md) trace the
underlying manual and firmware discrepancies.

### Confirming a move that finishes between polls (K-01)

Keep [exact matching](ess_position.md#exact-final-position-completion)
when the polls miss `RUNNING`. A short move one increment off stays
unconfirmed. A `RUNNING` sample alone cannot prove the final position.
[Stage 02](reports/2026-12-20_ess_02.md) recorded one-count misses on
three short moves and two I4 trials. The [camera](reports/2026-12-15_camera_campaign.md#endpoint-offset-e1)
saw near-target travel on drive 4 with reported changes of ±2001 for ±2000.
Input-started returns differed by up to two counts. Rest resolution was
roughly 0.2°. A tolerance needs an owner decision, settled measurements
and enough separation from the old endpoint to reject stale feedback.

### Replacing a move already in progress (N05)

The qualified [stored retrigger](ess_position.md#remaining-replacement-work)
is ACK-only. A newer checked sample with `RUNNING` clear refuses the
interrupt as `original_stopped`. The original can still finish after
the last sample. In [wired 09](reports/2026-11-19_wired_bench_09_input_and_serial_starts.md)
one arrival flag covered the final endpoint. The faster
[state read](reports/2026-12-07_state_one_read.md) narrows the race.
[Stage 02](reports/2026-12-20_ess_02.md) recorded one start in each of
34 incomplete transmitted interrupt windows. Exact counts remain unknown.
I3K trials 4 and 6 returned `already_terminal` with complete zero-start
windows, then drifted by one count. The [earlier refusals](reports/2026-11-29_standalone_03_n05_evidence.md)
were `original_stopped` on image L. Require staging isolation while moving, a fresh end
witness and independent attribution of replacement completion. Where
a pause is acceptable, stop, confirm standstill and issue a new move.

### Paired writes and homing

- <a id="pair-restore"></a>**Pair restoration.** [Standalone 04](reports/2026-11-30_standalone_04_paired_values.md#open-items)
  and [stage 02](reports/2026-12-20_ess_02.md) left the isolated
  `0x0024/2` inverse open. [Stage 15](reports/2026-12-27_ess_15.md)
  adds the update, explicit inverse, read-only settlement and fault
  checks on both simulated frontends. The [15 and 16 audit](reports/2026-12-27_ess_15_16_audit.md)
  covers exclusive dispatch, contradictory reads and stale terminals.
  Earlier [inverse tests](reports/2026-12-27_offline_followup.md#pair-restoration)
  cover soft limits, stored PT and the five-word profile. The physical
  [asymmetric trial](ess_pair_writes.md#stage-12-offline-plan-for-g2)
  remains NOT RUN for stage 12 on both release images.
  FC10 atomicity and partial failure remain unknown. Never replay an
  unconfirmed pair write. [Stage 02](reports/2026-12-20_ess_02.md)
  tightened endpoint, retrigger, stop and snapshot checks offline.
  Recheck them on the relevant bench cases.
- **Offsets and methods.** Qualified nonzero offsets use the order 0
  [home window](ess_pair_writes.md) at `0x0031/6`. Isolated writes and
  nonzero order 1 remain refused. The 31 [implemented methods](ess_homing_methods.md)
  exclude −4 through −1 pending negative encoding, trajectory and a
  mechanical stop. Keep the method 18 caption discrepancy visible.
- **Search and interruption.** [Stage 04](reports/2026-12-21_ess_04.md)
  recorded two completed method 33 searches on 4, one interruption and
  three restores. A sampled interruption differs from a pulse between
  polls. Both native owners withheld a reference when simulated HOMED
  stayed low. Keep state reads clear of staging. X0 hold and H13 cleanup
  changes have offline evidence only. Preserve the [H11 failure and guarded repeats](reports/2026-12-01_standalone_05_homing.md).
  [Wired 12](reports/2026-11-19_wired_bench_12_switch_homing.md) used
  host-driven edges. Real switches, index behavior, D0 and a fully missed
  stop pulse still need evidence. H10 remains refused pending verified
  arming, one edge, renewal, independent stop and disarm.

## Exact-drive behavior and motion evidence

These observations apply to the free-shaft ESS23-RS20 fixture at
addresses 1, 2 and 4, model word `0x4EEA` and firmware `0x0029`.
The [position defaults](reports/2026-10-07_position_limits.md) are at
most 2,000 rpm and 50,000 command increments/s, with ramps of
100–2,000 ms. The camera can resolve large free-shaft motion. Frame
gaps, angle resolution and missing command position limit timing and
small-offset conclusions. Calibration, linear travel, origins, torque
and a loaded mechanism require separate evidence.

<a id="diagnosing-a-drive-that-remains-running-after-stop"></a>
### Position completion, volatile settings and stop failures

| Case | What happened | What could resolve it |
| --- | --- | --- |
| [HW-01](reports/2026-11-02_standalone_14_bench_regression.md#the-failure) | After an interrupt at 1,000 increments/s, both stops left `RUNNING` set. Release and enable cleared it temporarily. Abnormal moves and `RUNNING` recurred. Checks passed after a power cycle. [R1](reports/2026-12-05_owner_session_2.md) did not reproduce it in 24 attempts. | Capture continuous status, shaft motion and supply voltage together. Keep the outcome unresolved while state is unknown. |
| [Q04](reports/2026-10-07_rate_boundary.md) | Volatile settings were lost both above and below 200,000 increments/s. Three [R3 attempts and a control](reports/2026-12-05_owner_session_2.md) were negative. | Distinguish a supply transient from internal failure. The applicability of the 200 kHz specification to serial positioning is unclear. |
| [Q05 / R2](reports/2026-11-19_wired_bench_16_alarms_and_failures.md) | At subdivision 51200 and 900 rpm, six of six trials stayed `RUNNING` until fast stop. [Camera day two](reports/2026-12-16_camera_campaign_2.md) showed creep near 1°/s while the report said 900 rpm. | All six fast stops succeeded. Investigate completion and firmware dependence. The later [absolute offset](reports/2026-12-16_camera_campaign_2.md#r2-and-the-drive-4-absolute-offset) of 8–10 counts fell to 0–1 after release and enable. Command position was unavailable. |
| [Normal-stop timeout](reports/2026-10-07_position_completion.md) | In a separate trial at subdivision 25600, 2000 rpm and +64000 with 500/500 ramps, normal stop expired after 3 s and 52 polls. A separate fast stop succeeded. | Keep the timeout unresolved. The host had requested 100 ramps. The staged words establish 500/500 for this trial. |
| [HW-14](reports/2026-11-04_stop_normal_rate_ceiling.md) | A late normal stop during positioning left the shaft creeping. [F1](reports/2026-12-16_camera_campaign_2.md) measured 11.23 turns for a ten-turn move. | Retain the 50,000 ceiling. The [vendor bundle](reports/2026-11-19_wired_bench_16_vendor_bundle.zip) is prepared. Raising it needs a demonstrated fix or new late-stop evidence. Velocity trials cover another mode. |

[Stage 02](reports/2026-12-20_ess_02.md) observed all eight signed stop
combinations on 1. One cleanup failed with zero followed by −10.
Restoration was verified separately. Require consecutive standstill
samples. In B08v the first speed sample after group stop was nonzero
on 1 and 4, then on 2 after refresh. Retain all three failures separately
from later standstill and the outstanding staged B08 case.

### Enable, brake and alarms

- **HW-15.** Keep the 1000 ms default. In [E1S](reports/2026-12-15_existing_bench_leftovers.md)
  after release then enable, drives 2 and 4 ignored position starts
  through 588 and 581 ms respectively. First successes were at 676 and
  680 ms. Enabling an already enabled drive and clearing Err5 have
  separate observations. [Stage 03](reports/2026-12-21_ess_03.md)
  saw home and velocity starts on 4 at the default. Shorter waits and
  the equivalent starts on 1 and 2 remain unqualified.
- **O8 and R2a.** On 4 with Y0 set to function 5, O8 setup was
  indeterminate. In O8r, Y0 switched off about 4 ms after passive RX end. The first
  released report came about 1.28 s after the acknowledgement. Both
  short R2a pulses failed the release check. The output dropped while
  the move completed. The [timings](reports/2026-12-21_ess_03.md)
  leave the internal delay, position shifts and physical brake force
  unresolved. [O7h](reports/2026-12-15_existing_bench_leftovers.md)
  observed Y0 pulses while serial observation reached its limit.
- **Faults.** Keep [alarm 5 silence](ess_actions.md#alarm-5-on-firmware-0x0029)
  distinct from a confirmed alarm. The failed poll stays visible after
  recovery. Check the revised cleanup and alarm guards in the next
  applicable qualification. Other faults and restart-only recovery
  require separate evidence.

### Terminals and limits

[Stage 05](reports/2026-12-26_ess_05.md) recorded 11 short toward
moves and four completed away moves on 4. Eight held-input starts
were refused locally. S4 mode 0 observed both overtravel flags in
separate trials. The six-count shift after enable needs synchronized
position evidence. L4 used `0x0017 = 1` on the stage 05 image. Earlier
[S4 mode 1 runs](reports/2026-11-19_wired_bench_11_limits.md) used
other images. The [review](reports/2026-12-28_ess_05_review.md#offline-repairs)
checks the prior run, first source IDs, target and serial generations,
exact readbacks and repeated idle positions in software. Requalify on
the actual image. L9 stays plan-only until stage 11 verifies per-member
readiness and six-word profile restoration, including aborts.

- [L5b and S5](ess_input_start.md#starting-away-from-a-limit) have no
  drive response evidence. One requires a second ON while a limit is
  held, the other a flagged baseline incompatible with arming. Keep
  the existing protections.
- [Y0 measurements](reports/2026-11-19_wired_bench_06_outputs.md)
  showed function 10 following `0x004F` bit 1 and 11 following reserved
  bit 2. Keep crossmapped and reserved-bit actuation refused. O2, O3 and
  O5 checked selected Y0 polarity combinations. Y1, other loads and
  polarity combinations, precedence and physical latency remain open.
  Distinguish wiring, assignment, logical state and switching. The
  [named refusals](reports/2026-12-14_d21_named_refusals_bench.md)
  supersede the old W05 console issue.

## Stored motion and tuning

### Reverse and absolute stored position records

- **PT.** [Wired 21](reports/2026-12-10_wired_bench_21_signed_records.md)
  supports signed relative targets within ±`0x0FFFFFFF` at order 0.
  Only slots 1–8 of 16 are selectable with the four inputs. In
  [P2](reports/2026-11-19_wired_bench_13_pt_segments.md) `0x0050 = 1`
  still produced relative travel. Absolute PT remains refused. Its
  restart case needs a separate experiment route. A normal serial
  absolute move requires its own reference.
- **Shared start speed.** [Slot 1](reports/2026-11-16_unattended_bench_tests.md#shared-start-speed-record-1-the-4-october-fail-reproduced)
  echoed writes at `0x0130` and read zero. Keep the failure, request
  vendor clarification and keep negative START refused. PT P4 (late
  selector change), P6 (second edge) and P7 (speed effect on 2–8)
  need harness work. Position start-speed scaling, activation timing
  and persistence also lack qualification.
- **Trigger evidence.** [Stage 06](reports/2026-12-26_ess_06.md)
  checked 24 P1 trials from 15–16 December. Six changed by a count after first
  completion. P11 and P9s lack the later pre-edge stored reads.
  [Stage 16](reports/2026-12-27_ess_16.md) verifies serial returns, stops,
  and restoration on simulated drives 1, 2 and 4. The [15 and 16 audit](reports/2026-12-27_ess_15_16_audit.md)
  checks arm sources, ordered pre-edge reads, stop timing, fresh
  standstill and the exact profile inverse echo. In all eight P11
  returns the first feedback was one increment above the requested
  endpoint. Preserve the successful terminals. Stage 06 needs synchronized
  feedback, shaft observation and timing to distinguish causes. P2,
  P9, P10, P9s and multi-drive runs
  are plan-only. The [A2-F5 tests](reports/2026-12-27_offline_followup.md#input-assignments)
  cover selector and velocity terminal permutations on simulated wiring.
  Edge timing and physical qualification remain open.

### Velocity, JOG and PV

- The [ramp evidence](reports/2026-12-16_acceleration_ramp_bench.md)
  supports the time-to-commanded-speed mapping in the velocity
  acceleration path. [Wired 14](reports/2026-11-19_wired_bench_14_velocity_jog_pv.md)
  passing cells need separate review before promotion. Do not infer
  smooth in-motion updates or an execution limit from ±3000 rpm PV
  storage. Reverse-speed PV4 and dead-man PV3n passed on their
  [respective images](reports/2026-12-10_wired_bench_21_signed_records.md).
- **PV6.** [The initial group run](reports/2026-12-15_existing_bench_leftovers.md#pv6-after-a-positive-limit-stop)
  missed starts on 1 and 2. Drive 1 missed both first attempts after a
  positive-limit stop (L1), once with an intervening serial stop.
  Repeats passed. Check direction, negative limits, a stationary press,
  JOG and speed inputs separately. The mechanism and what clears it
  remain unknown. The [stage 07 host regression](reports/2026-12-28_ess_07.md#pv6-cleanup)
  covers the separate stop replay and premature layout restoration defects.
- **Other transitions.** Keep J4 precedence, PV2 held selector changes,
  PV3 second edge after disarm, PV5 mixed method and the first R5
  no-start after a dead-man stop open. R5 has no established link to
  PV6. [A11e](reports/2026-12-15_existing_bench_leftovers.md#a11e-open)
  exceeded the staged +100 in all three trials. The [camera](reports/2026-12-16_camera_campaign_2.md#a11e-on-the-camera)
  could not resolve the excess. Command position or following error
  at the switch is missing.

### Collision, current and filter settings

- **[Stage 08](reports/2026-12-27_ess_08.md) blocked.**
  Reconcile drive 2 T9 feedback (+2001 then one
  count short), gain and pulse trial offsets and Y0 edge warnings before
  endpoint or timing credit. Verify the software return bounds and
  same-drive cleanup on abort on the fixture. Qualify `0x0020` scaling and
  activation independently. Persistence belongs to 09.

- **T14.** The [experimental read](reports/2026-12-04_ess_core_gaps.md)
  of `0x003B/2` returned 200/50 on all three drives. Meaning, write
  access and any alias to `0x0122/2` remain unknown. Keep ordinary
  access to the earlier pair refused. The later pair read back
  200/50 during [wired 15](reports/2026-11-19_wired_bench_15_control_tuning.md).
  Its original 0/0 and algorithm 3 remain raw observations.
- **T10–T12.** [T12](reports/2026-12-05_owner_session_2.md) made
  drive 4 hunt at encoder setting 2000. The reference application refuses
  encoder changes except exact restoration. Algorithm changes, the effective-current
  ceiling and percentage base, torque, bandwidth, lock, gain, filter and
  collision effects still need evidence. Peak current gives no conversion.
- <a id="filter-review"></a>**Wired 15 F9.** The owner decision on
  requiring a listed starting input-filter value remains open. The
  [restore-source and pin checks](reports/2026-11-19_wired_bench_15_control_tuning.md#after-the-audit)
  for F6–F8 have software coverage.

## Transport, endurance and platform qualification

### Finding drives on a bus with gaps in its addresses

The normal scan stops at silence. [`past-silent`](ess_discovery.md)
can continue on one tuple after bounded closure. Silence cannot prove
absence. A valid reply cannot exclude another responder.
[Stage 10](reports/2026-12-28_ess_10.md#g1-discovery-controls) checked
late traffic and exhaustion in simulation and D2/D3 on the retained
Arduino image. The corrected owner stops the scan if the timeout poll
consumes a late byte. That path has simulation evidence only. Preserve
D2's host FAIL and the offline restoration replay. A native IDF run and
physical duplicate-responder tests remain open.

- **Matched settings.** Keep one serial tuple per bus. [D17](reports/2026-12-07_bus_faults.md)
  sets a minimum first-reply gap of 912 µs at 38400 8N1. [D20](reports/2026-12-09_owner_session_3.md)
  sets the minimum to 304 µs at 115200, including the [8O1 and 8N2 trials](reports/2026-12-10_owner_session_4.md).
  These exceptions leave RTU frame closure unchanged. Ten-minute 8N1
  soaks at 115200, 38400, 19200 and 9600 leave longer runs open.
- **Mismatched settings.** Keep the original [failed C2 step](reports/2026-12-05_owner_session_2.md)
  separate from the matched rerun. [F9/E5](archive/reports/ess_release_19_audit_2026-10-04.md),
  the [early E2 and stream without host TX](reports/2026-12-07_bus_faults.md)
  and [S3 foreign-tuple faults](reports/2026-12-10_owner_session_4.md)
  need errored bytes, UART flags, wire timing and sender identification.
  A termination discrepancy alone cannot establish cause.

### Link loss and timing

- <a id="moving-link-loss"></a>**Motion through silence.** The first
  [drive 4 reads](reports/2026-11-20_wired_bench_18_link_loss_and_host_faults.md)
  after 10.7, 30.7 and 60.7 s still showed `RUNNING` at 120 rpm. No
  automatic stop was observed. Longer windows and drives 1 and 2
  remain untested. Keep the [trunk and USB trials](reports/2026-12-07_bus_faults.md)
  separate. L2 was unrun, L2b passed the sent check and failed the
  drive check. U1 had a harness failure. Preserve later offline passes
  and L4 completion. There were no speed samples inside the break.
  Individual L1/L3 and wired 16 F4 need a different connection.
- <a id="wb18-recovery"></a>**Wired 18 F2 and W1.** The [F2 regression](reports/2026-12-27_offline_followup.md#recovery-deadline)
  covers both stop policies just before, at and after recovery expiry.
  [W1](reports/2026-11-20_wired_bench_18_link_loss_and_host_faults.md#deviations-and-dispositions)
  lost its pinned read across reset. Same-binding home restoration does
  not resolve that case. Verify delayed replies, lost acknowledgements,
  partial setup, reconnect and restart with uncertainty retained and
  no automatic replay.
- **Electrical evidence.** Qualify [TX/RX/DE, FIFO and idle timing](reference/09_timing_and_gap_audit.md),
  echo source, last stop bit, service gaps, turnaround and capture CPU
  budget independently. Cache-off capture remains unsupported.
  Include [FC10 frame sizes](archive/reports/ess_release_29_2026-10-05.md#frame-size-qualification-matrix)
  for `0x0024/2`, `0x001D/3`, `0x0031/6`, `0x0037/2` and `0x0039/2`.
  The [five-byte FC03 exception](reports/2026-12-10_standalone_09_exception_examples.md)
  showed code 05. Examples 03 and 06 returned ordinary data. Electrical
  timing and a 69-byte normal response remain unverified.

### Saves, restart and commissioning

- [Post-save silence](reports/2026-12-05_post_save_silence.md) lasted
  1.03–1.13 s after the echo. Keep `SAVE_QUIET_US` (2 s) after possible
  execution, including a lost reply. Safe power-removal time is unknown.
  Credit only fields compared after a witnessed restart. The
  [save comparison](reports/2026-12-04_owner_session.md) lives in the harness.
- <a id="restart-witness"></a>**Restart witness.** The [wired 17](reports/2026-11-19_wired_bench_17_communication_and_persistence.md)
  witness used a host-side JOG marker. [Stage 18](reports/2026-12-27_ess_18.md)
  now binds a checked marker, external power observation and verification
  to one standalone invocation. Tested offline on Arduino and ESP-IDF.
  The [17 and 18 audit](reports/2026-12-27_ess_17_18_audit.md) confirmed
  that an endpoint change during a failed capture blocks further credit
  and finish. Keep the lease and reconcile the endpoint independently.
  Require a known stored JOG baseline and a continuous controller clock.
  [Stage 09](reports/2026-12-27_ess_09.md#gates-and-disposition) records the
  non-motion controls. A real drive restart remains G3 and deferred.
  The [example](ess_persistence.md#standalone-save-witness)
  refuses factory restore pending complete backup and verified recommissioning.
  The [host table checks](reports/2026-12-27_ess_09.md#findings-and-corrections)
  reject incomplete or mixed-drive backups. S0 leaves stored values
  unknown and the start-record 1 inverse unresolved.
  F1/F2 remain blocked. Hand off unresolved routes when confirmation
  slots run out.
- **Activation.** [Owner session 2](reports/2026-12-05_owner_session_2.md)
  observed a position feedback word swap at order 1 after restart.
  [Target interpretation](ess_pair_writes.md) remains unverified.
  Order-dependent typed pair writes refuse order 1. Methods 33 and 35
  can stage a zero home offset with auxiliary 7 in either order. Stored X3 stopped
  a move in P4a. P4b/P4c were host refusals. Held-input behavior at
  power-up, `0x0018` persistence, absolute PT after restart, unsaved
  format and unsaved custom-address activation remain unknown.
  [D1/D2](reports/2026-12-10_owner_session_4.md) saw the old-address
  echo, saved node 20 with switches off after restart, then DIP 2.
  The wiring fix has native tests only. A D1 hardware rerun is outstanding.

### USB, diagnostics and platforms

| Case | Finding and remaining test |
| --- | --- |
| [HW-12](reports/2026-11-02_standalone_promptset_audit.md#overnight-stress-run-2-3-november-2026) | One USB output stall in 9,212 cases remains unexplained. Keep [October captures](reports/2026-10-07_overnight_hil.md) and [earlier health failures](reports/2026-10-06_firmware_health.md) distinct. The [later 8-hour run](reports/2026-11-16_unattended_bench_tests.md#8-hour-soak-image-b) and slow-reader tests were clean. Repeat overnight on the relevant shared-driver image with host and driver diagnostics. |
| [K1 host writes](reports/2026-12-14_soak_host_stall.md#remaining) | The initial delay remains unexplained. A diagnostic run recorded an 8.469 s write to the evidence file. The background writer has only unit coverage for stalls of this duration. A late host read still leaves reply time unknown. |
| [Wired 18 Q1](reports/2026-11-20_wired_bench_18_link_loss_and_host_faults.md) | Five of 10,000 incoming lines during motion had neither a reply nor a discard count. The stop dispatched. Need driver RX overflow counts to attribute loss. |
| [Raw debug](reports/2026-12-11_debug_drops.md#owner-pass-length) | At depth 8 the reader [missed](reports/2026-12-11_debug_drops_results.json) 163 and 169 of 1,680 records in two runs on Y. A further 21 and 19 copied records were dropped. On Z, 149 of 1,674 were missed and 24 dropped. The maximum owner gap reached 11.1 ms under flood and grew about 0.3 ms at matched load. Pace commands and release results. Define required capture rate, owner gap and stop latency before qualification. |
| [Platform coverage](archive/reports/ess_release_26_2026-10-05.md) | S3 results apply to the tested image and adapter. S2 builds are compile-only. Its UART, hardware and other SDKs require independent tests. |

## Multi-drive, broadcast and input-triggered motion

### Choosing how a group starts

Use addressed starts for production bus commands. A shared wired edge
needs verified arming, held-input behavior and independent stopping.
Neither method establishes shaft-to-shaft timing.

- **Broadcast remains NO-GO.** [All 75 windows](reports/2026-11-13_multi_drive_01_broadcast_acceptance.md)
  showed RX activity or error. Four of 113 per-drive effects were
  missed, including a fast stop on 4. Responders and cause remain
  unresolved. [Multi-drive 07](archive/prompts/ess_multi_drive/07_broadcast_misses.md)
  requires the wired 19 F6 trial route, read-only link check and owner
  access for B1–B5 and K1. Independent drive power is unavailable.
  Reopening 03 requires new command-specific evidence. Keep the
  [vendor questions](reports/2026-11-12_broadcast_and_sync_review.md#questions-for-the-vendor)
  on address 0, function 7, edge timing and startup assignments with
  the owner. Include the later PV6 missed starts.
- **Address 3.** [Extra exceptions](reports/2026-11-12_multi_drive_bus_check.md)
  were consistent with a missed first byte. Moving the drive to 4
  gave 12,000 clean transactions. Preserve the 3, 6 and 16 exclusions
  on this bus pending bias measurement and a controlled recheck.
  Wiring changes remain deferred.
- **Shared start.** [Wired 09](reports/2026-11-19_wired_bench_09_input_and_serial_starts.md)
  attributed 50/50 starts on each member. Sampling bounded the spread,
  without measuring physical skew. Keep the [camera endpoint failures](reports/2026-12-15_camera_campaign.md)
  and [later timing results](reports/2026-12-16_camera_campaign_2.md)
  separate. [B1p](reports/2026-12-15_existing_bench_leftovers.md#b1p-polling-with-three-members)
  missed 20 ms polls with three members (median about 27.7 ms).
  Mixed response at 8–9 ms in A3n leaves the 20 ms minimum trigger
  width unchanged. Do not equate pulse width with poll interval.
- **Restoration.** The [offline checks](reports/2026-12-27_offline_followup.md#multiple-drives)
  distinguish the original profile from R1's later snapshot on each drive.
  [Stage 11](reports/2026-12-28_ess_11.md) repeats the per-member controls
  offline. Physical qualification still needs drive 4's independent minimum
  rpm and activation evidence for word 30 on the exact layout, a compatible
  image and physical evidence of
  member-specific stops, freshness and readback after each
  change. Verify [per-drive profile restoration](bench_scenarios.md#wired-soak-and-stress-results)
  on success, abort and selection changes before affected group and
  endurance work. A reset or change of selection can lose snapshots.
  [Stage 17](reports/2026-12-27_ess_17.md) exercised 14 K1 cases and the
  two K2 mixes offline. For [12](prompts/ess_driver/12_qualification.md)
  retain actual member stop IDs, per-drive readbacks, relay totals,
  timing distributions and measured readiness. Use separate K1 layouts.
  Apply the [audited abort checks](reports/2026-12-27_ess_17_18_audit.md)
  to interrupted stops and drift during restoration. A prior case's
  readback cannot settle the current change.
  Keep home, single-drive subdivision and wired 18 USB saturation outside
  the two K2 comparison totals. Neither the old image H counts nor these
  simulations qualify a new campaign.

## Coverage by release image

The [crosswalk](reports/2026-12-20_ess_01/crosswalk.csv) has **1,720 distinct keys**
per [1.2.0 image](reports/2026-12-16_release_1.2.0.md) through stage 18. The software
classifications are 1,503 implemented, 67 partial, 119 unsupported and
31 unresolved. Hardware rows include repeated observations and shared
evidence. PASS applies to the recorded case and evidence level. A refusal or a reproduced fault can be the
expected result of a check.

| Matrix | Rows | PASS | NOT_RUN | FAIL | REFUSED | INDETERMINATE |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [Arduino](reports/2026-12-20_ess_01/arduino_matrix.md) | 2,540 | 1,649 | 840 | 21 | 18 | 12 |
| [ESP-IDF](reports/2026-12-20_ess_01/idf_matrix.md) | 1,720 | 695 | 1,025 | 0 | 0 | 0 |

These totals include the stage 09 and 10 observations and three
[27 December S4 observations](reports/2026-12-28_ess_05_records.json).
Keep the original S4 and home restore failures.
The five new pair cases per image remain NOT_RUN. Two existing pair
keys gained software implementations. The three stage 14 Arduino passes record only the address guard flags
in [one historical inspection](reports/2026-12-27_ess_14_records.json).
No live member installs, group starts or workload runs were added.

The [stage 01 plans and extracts](reports/2026-12-20_ess_01.md#files-and-counts)
are updated in place. Counts in earlier dated records describe their
own revisions. The [November matrix](reports/2026-11-26_wired_bench_20_coverage_matrix.md)
inherited operation verdicts and cannot establish per-choice coverage.

[Stage 12](prompts/ess_driver/12_qualification.md) needs separate
smoke, wired K1 and both K2 stress mixes on the applicable images.
Neither the [November soak](reports/2026-11-26_wired_bench_20_soak_regression_closeout.md)
nor the [one-hour camera run](reports/2026-12-16_camera_campaign_2.md)
qualifies these binaries. Start new binaries with fresh plans and empty
trial maps. Keep every failure tied to its image. Some local bench
logs and full camera tracks are unavailable in this checkout.

## Release archive checks

Two local exports from each tag gave the same core ZIP on Windows. The
independent check used each tag's `scripts/verify.py` (`export_core`) on
a fresh `git archive` with CRLF text, Python 3.13.12 and zlib 1.3.1.
All three ZIPs passed CRC checks.

| Tag | Core ZIP bytes | Local SHA-256 | Comparison with recorded local build |
| --- | ---: | --- | --- |
| `v1.0.0` | 154,028 | `59afe425eb3e0904c7b72ce664be27cd9ee0c03e1be12904cdfb3dd55f57c5dd` | Differs from [release preparation](releases/1.0.0.md#release-preparation-checks) |
| `v1.1.0` | 323,782 | `04cac616fa47641637cac6976eec83bd255d13cbe07de245041fd63b70a97141` | Differs from [both verifier summaries](reports/2026-12-11_release_1.1.0.md#verification-of-the-release-commit) |
| `v1.2.0` | 369,474 | `3e5ec97498a0bf17cef33bb00691482df5ee15183f6e1ed2832ce12cbbae14a8` | Matches the [release report](reports/2026-12-16_release_1.2.0.md) |

Using LF text also failed to reproduce the first two recorded hashes.
The original local ZIPs were unavailable for comparison. The hashes
alone cannot identify the cause or establish that any source file
changed. Check a distributed ZIP against its own manifest.

## Release and future profiles

Use the [1.2.0 scope](releases/1.2.0.md) and [verification policy](verification.md).
Release checks belong to the exact commit and tag. Neither Lichuan
profile has hardware qualification. Operation counts describe software
coverage. The [TL57 admission correction](#tl57-jog-speed-limit) has
host coverage only.

- **LC57BK-R / RC.** [12B software review](reports/2026-12-14_lc57bk_12b_software_closeout.md)
  counted 39 implemented, 20 partial and 17 unimplemented entries.
  [LC-D01–LC-D19](reference/13_lichuan_lc57bk_rs485.md#unresolved-evidence-register)
  remain open.
  [12A Q1–Q12](prompts/lichuan_lc57bk_rs485/12a_first_contact.md)
  and [12B physical items 1–6](prompts/lichuan_lc57bk_rs485/12_qualification_and_release.md#physical-qualification-when-the-fixture-exists)
  remain unrun. Identify the exact model and firmware. Check wiring,
  initial state, status, units, encoder and pairs before motion. Resolve
  PA_049, signed motion, busy and rearm, stops, pause, home, brake,
  open/closed loop, I/O, address activation, saved fields and restart.
- **TLO57R / TLC57R.** [Stage 12](reports/2026-12-14_tl57_12_software_closeout.md)
  counted 37 implemented, 6 unresolved and 7 unsupported operations.
  [TL-D01–TL-D15](reference/14_lichuan_tl57_rs485.md#evidence-issues-and-dependent-behavior)
  remain open.
  [Physical items 3–6](prompts/lichuan_tl57_rs485/12_qualification_and_release.md)
  and [20 fixture questions](reference/14_lichuan_tl57_rs485.md#questions-for-a-future-tl57-fixture)
  remain open. Check identity, scan timing and wrong-format effects,
  power-up bit 4, stop ramps, finite moves and JOG, control-word
  latching, busy replies, pair coherence, direction and subdivision.
  Check switched homing and method 35, offsets and soft limits after
  homing. Whether `0x0024` governs those limits remains unresolved. Test
  stored path triggers and selectors, TL-D07 polarity, filter units, loaded
  outputs and brake behavior. Establish switch overrides, address and
  format activation, save timing and survival of path slots and
  homed state. Factory restore stays unsupported.
- **New capabilities.** Require a concrete caller, reviewed target
  and device/bus guarantees for additional profiles, framing, mixed
  protocols, queued paths, blending, online updates, advanced ramps
  or coordination. CANopen belongs in [MotorControl-CAN](https://github.com/janhavelka/MotorControl-CAN).

## Maintenance and FieldCore integration

[RodTester](fieldcore_handoff.md) owns its bus, stop priority, product
workflows and board qualification. The inspected FieldCore-node
`d7cc94cd` pins v1.0.0. It uses ESS move, stop and read preparations
with its own deadlines. Keep backend RX timing, resource checks and
loaded product tests with that consumer. RT-LIB-04 covers early replies
and one speed per bus. Apply the [save quiet time](fieldcore_handoff.md#pending-consumer-change-quiet-time-after-a-save)
if save operations are added. TL57 integration requires separate scope,
including 8N2, 8E1, 8O1 and refusal of 57600 for TL57.

### Period A complexity review

The [console review](reports/2026-11-28_period_a_complexity_review.md)
and [subsequent cleanup](reports/2026-12-10_standalone_17_application_cleanup.md)
reduced several frames. Native `-Os` results cannot justify lowering
the 16 KiB task stacks. Measure Arduino stack usage and the deepest
armed path before reconsidering 12 KiB.

### Period B-D complexity review

The [review](reports/2026-12-11_period_bcd_complexity_review.md) and
[14 December dispositions](https://github.com/janhavelka/MotorControl-RS/blob/1372b7f1d6654319d2588e76391b79705b19badd/docs/backlog.md#period-b-d-complexity-review)
record completed changes. [M-08](reports/2026-12-27_offline_followup.md#independent-crcs)
uses [TestCrc.h](../test/TestCrc.h) or independent wire vectors for
scripted replies and expected frames.
Further console and application extraction needs its own behavior
and dependency review. Keep communication and persistence together.
