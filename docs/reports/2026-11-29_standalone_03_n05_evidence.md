# Standalone 03: N05 evidence (queue prompt 4)

Date: 29 November 2026. Scope: the remaining position replacement evidence of
[standalone 03](../archive/prompts/standalone/03_position_interrupt.md). The work had three
parts: (1) refuse an interrupt once a newer checked sample shows the original ended
(wired bench 09 I3 at 1.05 s); (2) staging isolation while moving; (3) a completion
witness. Bench: drive 4 (`0x4EEA`/`0x0029`) on COM13, under the owner-absence rules (D15).

Result: PARTIAL. Part 1 is implemented. On image L it is qualified at the
drive-reported level for the case where the application holds a newer RUNNING-clear
`read state` sample. The wire level is indeterminate because raw traffic was lossy.
Parts 2 and 3 have no source or route, so they remain N05 work.

Authorization: standalone 03 asks for explicit user confirmation before writes
during motion. That confirmation is the owner's 2026-11-18 authorization recorded in
AGENTS.md ("velocity, JOG and input-started motion ... any test the work needs
without asking again"), within the D15 owner-absence limits.

## Source review (function manual, physical pages)

| Page | Content | Effect on the plan |
| --- | --- | --- |
| p13 | `0x0027` bit 3: "1: interrupt the current motion and execute it"; bit 8 stop | none |
| p16 | Bit 3 is "only valid in positioning mode", for "the current drive is in motion"; the relative 1000 example stages 0x0021/5 and starts with the drive idle | No staging-while-moving statement |
| p25 (printed 23) | "The deceleration time parameter needs to be set before the motor runs. If the driver receives the command after the motor starts running, it will execute the command according to the deceleration time set before the motor runs." | Covers only the stop ramp. Says nothing about whether staged 0x0021-0x0025 values are held for a retrigger. No completion witness |

## The change

`examples/probe_cli/PositionInterruptApp.h` `originalStopped`. Admission of
`position interrupt` and `submitPositionInterrupt` returns `Probe::Action::ORIGINAL_STOPPED`
(console `original_stopped`, API status detail) before TX. The final rule:

- RUNNING is clear in the application's MOTION-block sample (0x0006/7) for the
  original's stored target;
- the sample passes `Probe::fresh`: checked, same target id/address/generation, not
  invalidated by a later action TX, within the observation age;
- its read began after the original's trigger ACK (`triggerEvidence.latestUs`).

The same condition cancels an admitted replacement that is still waiting or queued
and has not reached the wire. The rule does not prove arrival: a sample between the
ACK and the drive starting also refuses, and nothing is sent. Only explicit
`read state` calls fill this cache. The original observer's polls do not, and once
one shows the end the observer concludes, so the route returns `already_terminal`.
Without an explicit read, the start-or-interrupt race stays open. A read immediately
before the trigger would narrow the non-atomic read-to-trigger interval but would not
remove it: the original can still end after the read. That read is not implemented.

Image K first also required the FEEDBACK block to be newer, with speed word 0 (see
the anomaly below). The fix dropped both conditions.

## Tests (`test/position_interrupt_app_test.cpp`)

`testNewerStoppedSampleRefuses`, both variants. Run order is 0, 7, 1-6, then 8 and 9
(added in stage c).

| Case | Sample | Rule |
| --- | --- | --- |
| 0 | wire `read state`: ARRIVED, speed 0 | refuses |
| 7 | wire `read state`: ARRIVED, RUNNING clear, speed word 52 (the image K failure) | refuses |
| 5 | motion block only | refuses |
| 6 | speed word 7 | refuses |
| 1 | running | admits |
| 2 | at the ACK, not newer | admits |
| 3 | invalidated by a later action TX | admits |
| 4 | never checked | admits |
| 8 | wire `read state` before any observed RUNNING: RUNNING and ARRIVED clear | refuses (documented over-refusal) |
| 9 | newer RUNNING-clear sample of another target generation | admits |

On refusal: no TX, no new operation, the original is unchanged and pending, and the
console prints `original_stopped`. `testInvalidationBeforeDispatch` case 4: a stopped
sample that arrives while the replacement is queued cancels it, with outcome
CANCELLED, execution NOT_TRANSMITTED and no TX, before its deadline.

Fail-first, both variants:
- On the pre-change code, case 0 failed at the admission assertion and the dispatch
  case failed at its no-TX assertion.
- On the a66df4f (speed-0) predicate, case 7 failed at the admission assertion (line 816).

Harness (`test/bench_scenarios_test.py`, rewritten in stage c):
- `InterruptRefusalTest` covers start frames as a lower bound with a completeness
  flag (sequence gap, undecodable record) and post-request evidence (empty,
  pre-request only, too short, missing position, changed then returned). It also
  covers execution, sent and physical classes separately, the planned trial count,
  the qualifying refusal, the image K admission shape, a stale sample, and the I1R
  retrigger expectation.
- `InterruptDebugCleanupTest` covers a refused restore, a lost restore reply that
  keeps the trial error, and a lost switch reply.

## Images

Bootloader, partitions and boot_app0 are equal to image J. Each flash followed
baseline-compare 573/573 and a passing `before_flash_check`, and used PlatformIO's
`tool-esptoolpy` v4.8.9, every region hash-verified (MAC 3c:0f:02:cd:6b:98).

| Image | Commit | Arduino `firmware.bin` | IDF 5.5.5 (built, not flashed) |
| --- | --- | --- | --- |
| K | `a66df4f` (speed-0 rule) | `80D0B56F0E123FBF562D1D15898F9CBCF42CC474F57BB5BE2A8E5F6D0C1BC4DB`, 831,520 B | `72C534F041CFB8748D11CD1F65C3787D70CF56CA2A09581432D7D648516AAC4C` |
| L | `f0dab08` (RUNNING clear) | `02762438244FB6886BA6A96FB08C246A7F50E54EE8332953D3A396F8656CBF9E`, 831,440 B | `915657C700D700AB1052D3907E40BF96FE334A00B28CDE902BFC35A90F11F68F` |

## Image K anomaly: late points admitted

I3K on image K, relative ±1000, 60 rpm, with `read state` up to each interrupt.
Re-evaluated with the stage c classifier (`reeval_k.json`). There was no raw traffic,
so `sent` is indeterminate throughout.

| # | Time | Newest read (motion / speed word, age at request marker) | Admission | Displacement from start / from last feedback | Physical |
| --- | --- | --- | --- | --- | --- |
| 1 | 0.85 s | RUNNING / 60, 106 ms | accepted | +1988 / +1125 | retrigger |
| 2 | 0.95 s | RUNNING / -60, 108 ms | accepted | -2001 / -1083 | consistent with the open race |
| 3 | 1.05 s | ARRIVED, RUNNING clear / **52**, 116 ms | **accepted** | +2001 / +1000 | consistent with a start after the end |
| 4 | 1.15 s | ARRIVED, RUNNING clear / 0, 111 ms | refused `original_stopped` | -1001 / 0, no motion | refused |
| 5 | 1.05 s | ARRIVED, RUNNING clear / **59**, 110 ms | **accepted** | +2001 / +1000 | consistent with a start after the end |
| 6 | 1.15 s | ARRIVED, RUNNING clear / **65519 (-17)**, 113 ms | **accepted** | -2001 / -1000 | consistent with a start after the end |

- **Verdict:** I3K drive-reported FAIL. Trials 3, 5 and 6 were admitted after a fresh
  RUNNING-clear read.
- **Cause, from the retained samples:** in the newest read before the request marker,
  RUNNING was clear and the speed word was nonzero. The motion step began about
  110-116 ms before the marker and the feedback step about 90 ms before it. The
  speed-0 condition was too narrow, so the route admitted the interrupt as
  specified. How long the residual speed word lasts was not measured.
- **Fix:** refuse on RUNNING clear alone (b2x, `f0dab08`), with native regression case 7.
- **Not affected:** I3N (open race) and I1R (retrigger, +4147 from start) both PASS
  on image K.

## Image L I3 rerun (run `2026-11-29_wb20_q4i3_l`)

Re-evaluated with the stage c classifier from the saved run folder (`reeval_l.json`).
"Request marker" is the controller time read just before the `position interrupt`
command, not a correlated trigger TX time. Post-request reads: 27-28 per trial over
about 4 s (51 for I1R).

| # | Time | Read state | Newest read (motion / speed word, age at marker) | Admission / execution | Start frames (observed, complete) | Displacement from start / from last feedback | Physical |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | 0.85 s | yes | RUNNING / 60, 121 ms | accepted / transmitted | 1, no | +1951 / +1152 | retrigger |
| 2 | 0.95 s | yes | RUNNING / -60, 184 ms | accepted / transmitted | 1, no | -2000 / -1037 | consistent with the open race |
| 3 | 1.05 s | yes | RUNNING / 60, 119 ms | accepted / transmitted | 1, no | +2000 / +999 | consistent with the open race |
| 4 | 1.15 s | yes | RUNNING clear / 65530 (-6), 133 ms | **refused `original_stopped`** | 0, no | -1000 / 0; no RUNNING, no position change | refused |
| 5 | 1.05 s | yes | RUNNING / 60, 151 ms | accepted / transmitted | 1, no | +2000 / +999 | consistent with the open race |
| 6 | 1.15 s | yes | RUNNING clear / 0, 130 ms | **refused `original_stopped`** | 0, no | -1000 / 0; no RUNNING, no position change | refused |
| I3N | 1.15 s | no | RUNNING / 60, 1,104 ms (stale) | accepted / transmitted | 1, no | +2000 / +1986 | consistent with the open race |
| I1R | 1.0 s, 3000 | yes | RUNNING / 60, 83 ms | accepted / transmitted | not counted (raw debug off) | +4101 / +3109 | retrigger |

Case verdicts (sent / drive-reported):

| Case | Sent | Drive-reported | Note |
| --- | --- | --- | --- |
| I3K | indeterminate | PASS | Qualifying refusals 4 and 6; trial 4 is the image K failure shape (residual speed word), now refused |
| I3N | indeterminate | PASS | Open race allowed |
| I1R | (level not planned) | PASS | Retrigger expectation |

- **Physical classes** come from the relative endpoint: between start + steps and
  start + 2 x steps (more than 2 increments short) is a retrigger. Within 2
  increments of start + 2 x steps (the measured endpoint error on drive 4) is
  consistent with a start after the end, which is the open race.
- **Trials 2, 3, 5 and I3N** are consistent with the open race: the newest read
  still showed RUNNING 119-184 ms before the marker (I3N's was stale), and no held
  sample showed the end. This is not a predicate failure.
- **Accepted trials:** each replacement's retained result is `acknowledged` with its
  own trigger evidence (one transmitted FC06), and each original is `cancelled`. A
  wire-level no-replay claim is indeterminate, because traffic was lossy. The
  firmware has no replay path (native tests; the stage c review found none).

**Start-frame caveat.** The raw-debug observer dropped records under the read-state
sampling load: observed 5,592, emitted 2,906, dropped 2,686, with sequence gaps in
every trial window. Start frames are now reported as an observed lower bound with a
completeness flag. An observed start beyond the expected count still fails; none was
seen. An exact count needs complete traffic, so `sent` is indeterminate here. The
evidence that the refused trials executed nothing is drive-reported: 27 post-request
reads over about 4 s, no RUNNING and no position change. It is backed by the
refusal before any operation was allocated (native tests).

## Regression

| Step | Image K | Image L |
| --- | --- | --- |
| Baseline compare after flash | 573/573 | 573/573 |
| M2 (six refusals, `started` unchanged) | PASS | PASS |
| M3 at boot (image J 11,332) | stack free 11,348, internal minimum 331,872 | 11,348, 331,872 |
| Ordinary retrigger (I1R, retrigger expectation, drive-reported) | PASS (+4147 from start) | PASS (+4101) |
| Input start (`start_relative` x1) | PASS, seed 7401 | PASS, seed 7501 |
| Interlocked reset | compare, check, RTS (3,316 ms, 11,908 B) | same |
| `group_stop_fast` x2 | PASS, seed 7402 | PASS, seed 7502 |
| M3 after the regression | 10,868, 0 failed | 10,868, 0 failed |
| Final baseline compare | 573/573 | 573/573, records checks all PASS |

## Harness incident and recovery

- **What happened:** while adding the raw-debug switch on image K, one of two edits to
  `bench_scenarios.py` did not apply. The I3 run's `finally` then raised NameError,
  and its restoration was skipped.
- **What it left in RAM:** drives 1 and 2 `io.x0` 0; drive 4 `io.y0` 2 and
  `profile.target` 3000.
- **Recovery:** the `restore` scenario refuses when a drive already differs, so the
  wired bench 09 `restore_c_i` route was reused with the run's recorded
  `restoration_plan`: stop fast, outputs off, group clear, ordinary setters, each read
  back. 8 fields were restored, and baseline-compare afterwards was 573/573 equal.
- **Fix:** the edit was reverted, and the switch now lives in `run_interrupt` with
  try/finally. On image L every run reported no deviations and its restoration completed.

## Dispositions

- **Part 2, staging isolation while moving: NOT RUN.** Writes of 0x0021-0x0025 during
  motion are rejected by the production route, there is no raw-write console route,
  and AGENTS.md forbids a bench-only bypass. Stays in N05.
- **Part 3, completion witness: keep the route ACK-only, and keep replacements that
  depend on a new target, profile or coordinate reference rejected.** p13, p16 and p25
  document no witness, and wired bench 09 I4 showed ARRIVED and Y0 firing once at the
  end and nothing at the retrigger.

## Relay operations and ending state

Relay operations: 0 added. Totals since prompt 01: relay1 120, relay2 512.

Ending state: image L on COM13, port closed; bench outputs off (ending check PASS);
drives 1, 2 and 4 enabled, stopped and alarm-free, RAM only, nothing saved;
baseline-compare 573/573 equal; positions changed by the moves. The interlocked reset
before `group_stop_fast` refreshed the start-speed relation; reset again before the
next group session.

Evidence (gitignored): `build/bench/2026-11-29_q4_imagek/` (image K, the anomaly
run `2026-11-29_wb20_q4i3b_k`, recovery `restore_i3b/`) and
`build/bench/2026-11-29_q4_imagel/` (image L, `2026-11-29_wb20_q4i3_l`, regression,
`ending_l`).

## Open items

- The race without a newer RUNNING-clear sample (I3N, image L trials 2, 3, 5). A read
  immediately before the trigger would narrow it, not remove it.
- Staging isolation while moving, and a completion witness (parts 2 and 3).
- Input-start standstill rule (RUNNING clear and speed 0): check against the residual
  speed word.
- Raw debug drops records under read-state load. Wire frame counts there are
  indeterminate, so the `sent` level needs complete traffic or an independent TX record.
- The remaining F6 test variants (backlog): the stopped sample before owner admission
  as well as while queued; target id and address variants; the motion-sample age
  boundary at the freshness helper; retained original evidence and the interlock
  state after the cancel.

## Independent review (stage c)

OpenAI audit `aud-20261129-065614-d68c46` (read-only, on the firmware refusal,
harness, tests and report). It found no write or replay path in the firmware
refusal. It also observed that the refusal can fire while the drive is moving, if
the held sample was taken after the ACK but before motion started; that conservative
behavior is documented. Dispositions (firmware unchanged):

| Finding | Disposition |
| --- | --- |
| F1 (high): a refusal could pass with no post-request observation | Fixed. `post_request_evidence` returns None (unknown) unless post-request reads of the drive cover the window (first within 0.5 s of the marker, no gap above 0.5 s, the last at least 2 s after it). Every usable post-request position is compared with the baseline. Tests: empty, pre-request only, short, missing position, changed then returned |
| F2 (high): a traffic gap discarded positive evidence and still passed `sent` | Fixed. `start_frames` returns an observed lower bound with a completeness flag; an undecodable TX record makes it incomplete. `sent` is decided apart from `drive-reported`: an observed start beyond the expected count fails, and an exact count needs complete traffic. Image L `sent` is now indeterminate |
| F3 (high): admission and the last RUNNING bit were taken as a retrigger | Fixed. Execution comes from the retained replacement result and trigger evidence (transmitted, not transmitted, unknown). The physical class comes from the drive-reported relative endpoint (retrigger, consistent with the open race, unsent). I1R has an explicit retrigger expectation. Tests: admitted but unsent, lost ACK (unknown), stale sample |
| F4 (medium): a partial I3K could pass without exercising the refusal | Fixed. The planned trial count (with a `runs` override) and the stopped-early error are checked. `refuse_after_end` needs a qualifying `original_stopped` refusal (newest read fresh and RUNNING clear, no motion after); otherwise indeterminate, with no retry demanded. An admission after a fresh RUNNING-clear read fails (the image K shape). The two-of-six test now expects indeterminate |
| F5 (medium): pre-command markers and earlier feedback were labelled as TX measurements | Fixed in this report: request marker, age at marker, displacement from start and from last feedback; the open-race wording; the image K speed claim narrowed to the samples; a preceding read narrows the interval but does not remove it |
| F6 (medium): the dispatch test proved no TX, not cancellation for the stopped sample | Partly fixed (native tests only). The dispatch case asserts CANCELLED, NOT_TRANSMITTED and termination before the deadline. New case 8: a RUNNING-clear, ARRIVED-clear sample before any RUNNING refuses. New case 9: another target generation does not decide. The other variants are in the backlog |
| F7 (medium): the raw-debug restore was not verified | Fixed. The prior mode is captured and the switch is inside the protected scope. `restore_debug` restores and re-reads the mode when the console is synchronized, and records a cleanup deviation on failure without masking the trial error. Tests: refused restore, lost restore reply, lost switch reply |
| Q1: do the cache producer and `Probe::fresh` enforce target, invalidation and age, and is `observedEarliestUs` the read-start bound? | Yes, from the code. `Probe::current` (`examples/probe_cli/StateCache.h`) requires a valid block, the same target id, address and generation, and `observedEarliestUs > invalidatedUs`, which an action TX on the address sets. `Probe::fresh` adds the age bound from `observedEarliestUs` (0 disables it, the bench default). `stateResult` publishes only checked, decoded blocks of STATE reads of the selected axis's generation (`ProbeApp.cpp`). It sets `observedEarliestUs` to the owner's transaction start and rejects a transaction start later than the request's TX earliest bound, so it is a conservative read-start bound. Requiring it to be later than the ACK's latest bound means the read was dispatched after the ACK closed |
| Q2: which explicit confirmation covered writes during motion? | The owner's 2026-11-18 authorization in AGENTS.md (see Authorization above) |

## Commits and CI

The lead owns Git and CI.

| Commit | Content | CI |
| --- | --- | --- |
| `a66df4f` | `original_stopped` refusal (speed-0 rule) and native tests | 46224395049, green |
| `f0dab08` | RUNNING-clear rule, image K regression test, harness cases | 46228908254, green |
| `0af063d` | b3: `start_frames` gap handling, cleanup, this report | 46232558111, green |
| `2fa567e` | stage c: audit fixes F1-F7 (harness and native tests), re-evaluated verdicts, this review | 46237141941, green |

The closeout commit that adds the `2fa567e` row and marks queue row 4 complete is documentation only.
