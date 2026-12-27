# Audit follow-up and drive 4 recovery

27 December 2026. Started from synchronized `main` at
`4ad23ca15d02eee619366db65691b7f40cfca475`. This is the single
record for the seven remaining items after the
[first integration](2026-12-27_audit_integration.md).
The observations below distinguish failures of the host tools from
missing tests and physical limits. No historical trial was regraded.

**Result.** All seven software and test items were addressed. The
[authorized recovery](#bench-recovery) restored drive 4. The
[regression](#bench-regression) passed S4 mode 0 and failed L1 before
motion. All 573 fields matched at closure. Stage 05 is Partial.
Drive 4 still needs independent start-speed evidence before positioning.

| Item | Finding | Disposition |
| --- | --- | --- |
| 1 | [Start speed](#start-speed) | Removed guessed minimum speeds from nine scripts. V1 now requires independent evidence. |
| 2 | [Pair restoration](#pair-restoration) | Tested lost requests, lost replies and mismatches on admitted setters. The isolated active-target inverse remains unavailable. |
| 3 | [Recovery deadline](#recovery-deadline) | Tested the exact boundary for normal and direct velocity stops. |
| 4 | [Multiple drives](#multiple-drives) | Checked the original profile separately from the later selected-drive snapshot. |
| 5 | [Input assignments](#input-assignments) | Exhaustive host coverage of the three-selector layouts and the velocity input matrix. |
| 6 | [Independent CRCs](#independent-crcs) | Removed production-generated expected checksums from the native test fixtures. |
| 7 | [Test precision](#test-precision) | Tests require exact scheduled traffic and zero-length terminal work. |

## Start speed

The [position contract](../ess_position.md#native-position-start-speed-setting)
requires independent evidence for the minimum rpm of a changed start-speed
word. A matching read of `0x0020` establishes the stored value. It cannot
establish conversion, activation or survival across a restart. The
[stage 08 evidence](2026-12-27_ess_08.md#ordinary-position-start-speed)
records the ambiguity on ESS function manual V1.0 p. 70. Shared PT/PV
start speeds at `0x0130–0x013F` are separate.

The affected tools were `bench_motion`, `bench_input_starts`,
`bench_limits`, `bench_outputs`, `bench_multi`, `bench_pt`,
`bench_stop_inputs`, `bench_velocity` and `bench_stress`. The last
used a direct console string. The tools passed the word twice or
substituted one for zero. A valid command syntax could therefore pass
off a guessed speed as a qualification. No physical overspeed was shown.

`db15e6f` removes the fabricated relations from the motion, I/O and
velocity clients. The multi-drive and stress changes complete that
removal. Neither the old default of 30 in velocity and link facts nor
the stress client's direct command survives. Ordinary reads can still
support the existing startup policy. A revoked relation stays revoked.
No retry, reset or speed adjustment can repair missing evidence.

The [V1 plan](../bench_scenarios.md#velocity-jog-and-pv-wired-bench-14)
requires `--v1-restore-relation PATH`. Missing or incompatible evidence
blocks a live run before opening a port. Use the actual drive address,
original word 30, measured minimum rpm, source, full configuration and
four input functions. The old raw configuration omitted the input
functions used by the firmware to detect a change. The new check
compares both the I/O and configuration reads and matches the live
model, version, node and DIP words against the baseline. It also checks
the selected profile, standstill and the setter's own FC03 prior.

V1 compares native settings 0 and 30. It installs no position relation
for zero. It can restore a confirmed change once. Only the verified
baseline word can receive the supplied qualification. The tests use
30 and 47 as **synthetic, deliberately different** values. Neither
number establishes a physical conversion. A source string identifies
the evidence. The tool cannot validate its contents. The normal
address, binding, configuration and age restrictions still apply.

Review reproduced two misleading outcomes in the fake console.
A lost response after dispatch looked like a refusal before transmission.
An applied inverse with a lost ACK subsequently read 30 and appeared
restored. The results now retain the uncertainty in both cases.
An uncertain setting or stop blocks further cleanup writes and
reselection. The velocity cleanup also used to ignore an initial stop
result before restoring the layout and issuing cleanup stops. It now
checks the stops first. See [planning and receipts](../../test/bench_records_test.py),
[V1 execution](../../test/bench_velocity_test.py) and
[scenario tests](../../test/bench_scenarios_test.py).

## Pair restoration

`9e2d183` adds [testPairRestore](../../test/paired_values_app_test.cpp).
The simulated drive starts with two distinct words, 1 and 2. Change
the pair to 0 and 300. Use the original two words from the checked
change for the explicit inverse. Run both a positive soft limit
(`0x0037/2`) and a stored PT target (`0x0060/2`) through the console.

| Simulated inverse | Required evidence |
| --- | --- |
| Success | One FC10, one exact two-word FC03, both words equal, uncertainty clear |
| Request lost at the drive | One transmission, changed words still present, execution unknown |
| Acknowledgement lost | One transmission, original words present in the simulator, execution still unknown to the application |
| Second word differs | Checked acknowledgement, mismatch on readback, unresolved change |

Neither loss permits an automatic retry. On both host frontends
[testTargetPairInProfileRestore](../../test/motion_profile_app_test.cpp)
changes only the target and checks the five-word no-start stage and
inverse. A mismatch in either half or a missing acknowledgement holds
the axis and prevents forgetting the snapshot, retrying or reselecting.
The [pair-only experiment](../ess_pair_writes.md#qualification-and-further-experiments)
still requires an admitted no-start `0x0024/2` path in both directions.
The full profile uses `0x0021/5`. No new write route, order-1 permission
or FC10 atomicity claim follows from these tests.

## Recovery deadline

Wired 18 F2 was a coverage gap. `9e2d183` extends
[lateFailedPollStopAfterFullRecovery](../../test/velocity_app_test.cpp).
With the last velocity poll unanswered, delay owner service until one
microsecond before recovery expiry, exactly at expiry or one microsecond
after it. The original noisy-bus case remains. The fake clock initially
advanced five microseconds during the service turn, missing the intended
instant. Hold it fixed for that turn and assert the actual recovery
finish time against the owner's deadline.

Both stop policies recover and transmit a single stop just before expiry.
At and after expiry, the stop remains unsent, the axis reserved and the
stop obligation unresolved. No automatic replay. This differs from the
earlier transmit-only window defect. No new runner defect was shown.

## Multiple drives

The [stage 11 procedure](../prompts/ess_driver/11_bus.md#bench-procedure)
requires verification of each original profile. R1's selected-axis
snapshot is taken after a one-member group move. It can differ from the
original profile. Checking only that later snapshot could incorrectly
certify cleanup.

The 15 December wired 19 R1 transcript confirms the distinction.
Drive 1's post-group target was 500. Reply 715 read back that later
snapshot and 716 forgot it. The original target was 5000.
This is evidence of a gap in the order of verification. It does
not show that the drive was left changed at the end of the run.

`19e4084` pins the six original words on each drive before G1–G4 or
its R1 group move. R1 verifies the selected restore against its own
post-group words. If needed, a single baseline stage writes
`0x0021/5`. It must have the expected prior, binding, serial generation,
acknowledgement and readback. A separate `0x0020/6` read must match
the original on that member before forgetting the snapshot or selecting
the next drive. A later snapshot never substitutes for the first.
The [offline cases](../../test/bench_multi_test.py) cover addresses
1, 2 and 4, missing or substituted receipts, drift, interrupted plans,
wrong member, selection change, reset, failed restoration and lost ACK.

A group stop consists of unicast writes. An acknowledgement alone
cannot establish standstill. Check each outcome and the two state
samples. Suppress duplicate stops after a policy stop or an uncertain
attempt. Only members known not to have received a stop remain eligible
for an addressed fallback. `5278480` records the new trial before
submission so a lost admission cannot borrow an earlier stop.
An abort preserves the evidence and ends the trial. It does not certify
cleanup or authorize a second inverse.

The same checks apply to [L4](../../test/bench_link_test.py) and
[K1 serial group plans](../../test/bench_soak_wired_test.py). K1
records the profiles in `cases.jsonl`. A clean budget exit between
cases still requires cleanup. An interrupted case cannot start
another generic restoration. L4 needs hands-on work and remains
deferred. A profile stage can still revoke readiness for the next group.

### Stress selection and resets

The [K2 client](../../scripts/bench_stress.py) used to forget a saved
profile before changing addresses. A normal completed move can change
the target, so checking for a match only when switching would block the
next drive. `c9a8e40` retains the address, binding, serial generation
and six original words. It includes the first post-reset `moveto`
and every successful step in the recovery sequence. It checks the
profile before crediting a completed position case. For a change
confined to `0x0021/5`, require two stationary samples at the same
position, one explicit restore with a checked echo and readback,
then a separate six-word read. Matching words skip the write.

Before forgetting or resetting, check the pinned profile again.
A change to `0x0020`, lost snapshot or ambiguous result ends the case.
Retain the current pin, pending state and latest per-drive evidence
in `summary.json`. A failed case cannot earn workload credit.
The [stress tests](../../test/bench_stress_test.py) cover missing
or wrong receipts, changed words under a previously clean snapshot,
reset, reselection, drift and a lost restore. An unconfirmed trial
stop blocks another attempt by the incident handler or final cleanup.

Review reproduced an incorrect admission with a stopped sample from
another drive. Selected reads now check the request and operation IDs,
address, target, typed fields, FC03 frames and CRC. The independent
reviewer replayed archived wired 19 profile replies offline. Matching
samples passed. A changed drive, ID, configuration address or stale
receipt blocked restoration. All 22 retained stops from wired 16 and
19 passed with the recorded policy and failed with the other policy.
These checks use existing evidence only. Older wired 14 velocity
and wired 18 state lines lack fields required by today's parser.

**Still excluded from qualification.** K1 input-start changes that
depend on deferred cleanup, K2 home and auxiliary settings, subdivision
on abort and USB saturation still require separate same-drive evidence.
Neither tool establishes readiness for a full endurance run. PT returns
and group readiness after a revoked relation remain separate gates.

## Input assignments

`9325818` tests all 24 permutations of trigger and PIN0–2 for eight
records in each of PT and level-mode PV. Per frontend this gives 384
admissions and 192 relay-only refusals. Functions 8, 9 and 10 cover
both signs on all four terminals with 24 admissions and 12 relay-only
refusals. X1 and X2 use a second simulated MOSFET map for the positive
controls. Real wiring is unchanged. See
[the input fixture](../../test/input_start_app_test.cpp) and ESS function
manual V1.0 pp. 18, 22–24 and 27. This covers the software mapping.
External edges, selector bounce, held levels and physical timing still
need separate evidence.

## Independent CRCs

`8886474` and `9325818` address M-08. Native scripted responses and
expected frames use [TestCrc.h](../../test/TestCrc.h) or fixed vectors.
Two installed consumer responses now carry literal CRCs `63 48` and
`BB D5` in wire order. The three codec suites retain their independent
golden checks. Consumer checks that explicitly exercise the exported
CRC API remain. No production codec changed.

## Test precision

`9325818` checks the single busy FC03 and counts scheduled reads around
refused position, segment, velocity and PV arms. A second identical FC03
is now detectable. In disposable copies the old tests passed three
injected errors. The new tests caught a duplicate FC03, a reversed
function 8 direction on X3 and swapped PV PIN0/PIN1 on X2. The injected
changes were never applied to the library.

`9e2d183` also requires DONE with zero bytes of work after malformed
replies in [soft limits](../../test/driver_settings_test.cpp) and
[PT target updates](../../test/segments_test.cpp). These were weaknesses
in test assertions. No matching production failure was established.

## Bench recovery

The owner separately authorized the [stage 05 recovery](2026-12-26_ess_05.md#recovery-gate)
and gated HIL. The offline checks ran independently. The bench host
used `c9a8e40`. COM13 matched USB `303A:1001`, serial `3C:0F:02:CD:6B:98`.
All three ESS23-RS20 drives at 1, 2 and 4 reported `4EEA/0029`.
The controller reported Arduino 1.2.0, protocol 3 and 1000 ms enable wait.
The retained image is `83204477707fb56f09cee184f50b3ed3a6194dbd`,
`build/bench/2026-12-16_r120/flash/firmware.bin`, SHA-256
`af272f9fadef75a760714bdfea83d116855ea503ab8202ffdca8ea6f92f8482d`.
The hash covers the retained artifact. Firmware identity relied on the
deployment record and controller continuity. No flash readback, reset,
image change, save, power cycle or rewiring.

The failed `build/bench/2026-12-26_wb11_ess05_s0` session is intact.
Its first home read on binding 21 was operation 3807. A second read,
3815, had been evicted before cleanup. Firmware refused that request
before TX. The pinned first slot and all twelve recorded home reads
were checked against the owner code and captured replies.

The Windows reboot left the controller running. Its clock advanced
from 246298.575 to 365999.218 seconds, within one second of elapsed
wall time. Operation 4075 and frame count 5327 matched the previous
exit. Selection was still 4, binding 21, configuration generation 40,
serial generation 1, 115200 8N1 with a 304 µs reply gap. No pending
work or recovery. The retained velocity restore was 4053 from 3816.

Before any selection change, 39 addressed reads checked the members.
All were enabled, stationary and alarm-free at 176468, 260231 and −558.
Inputs were inactive, X0–X3 assigned 1/2/3/0, polarity and Y settings
zero, bench outputs off. Drive 4 had both software limit pairs zero,
limits disabled, auxiliary 0 and velocity [120,100,100]. Its home
words still matched the failed session [35,60,30,100,0,0].

After repeating the prerequisites, `home restore 3807` ran once.
Operation 4115 wrote [24,120,60,100,0,0] to drive 4 RAM at `0x0031/6`
on the original binding. Only one of the 48 transactions was a write.
There was no start command.

| Frame | Captured bytes including CRC |
| --- | --- |
| FC10 | `0410003100060C00180078003C006400000000E2F6` |
| Acknowledgement | `0410003100061191` |
| FC03 | `0403003100069452` |
| Readback | `04030C00180078003C006400000000A71A` |

**Retained host failure.** The recovery script counted 19 accepted
bytes in its postcondition, the size for five words. The terminal
reported 21. The script stopped with `write_evidence` after the
successful inverse. The separate verifier used `9 + 2 × 6`, checked
the recorded traffic, CRCs, receipt, ordered response windows and
deadline, then inspected the retained result. An independent addressed
read at 4117 confirmed all six original words. Standstill, RAM and
binding were checked again. No write was replayed. Only then did a
selecting comparison verify 573 fields with zero differences or
unknowns. The original live record was archived intact after closure.

## Bench regression

Each row had a separate live record. Paths below are relative to
`build/bench/2026-12-27_`. The recovery folder retains the plan,
controller checks, JSONL, raw frames, scripts and receipts. Other
folders retain the command, settings, diagnostics and closure evidence.

| Folder suffix | Result |
| --- | --- |
| `wb11_ess05_recovery` | `member_check` passed. `single_inverse` failed its host length assertion. `verify_only` confirmed restoration. |
| `wb21_ess05_recovered` | First baseline comparison passed. Original incident record archived here. |
| `wb21_ess05_again` | Fresh pre-motion comparison passed, 573/573. |
| `wb11_ess05_stops` | Fast stops 4541–4543 acknowledged and observed on 1, 2 and 4. Repeated standstill checks passed. |
| `wb11_ess05_s0` | S4 mode 0 passed in both directions. All 12 restoration fields verified. |
| `wb11_ess05_l1` | L1 failed at both evidence levels. Integrity and all five cleanup fields passed. |
| `wb21_ess05_final` | Final comparison passed, 573/573. Outputs off, owner idle, COM13 closed. |
| `wb11_ess05_guard` | Read-only diagnostic stopped before the group check. The host expected an earlier frame count. |
| `wb11_ess05_guard2` | Read-only diagnostic confirmed the restriction on 4 alone. Empty group restored and port closed. |

The standard scenarios used `scripts/bench_scenarios.py` with the
recorded image, commit, `--image-level 21 --evidence-mib 64 --evidence-records 200000`
and a unique run directory. The comparisons used `--scenario baseline-compare`.
The idle stops used the normal stop commands and terminal checks.

**S4.** `--scenario limits --address 4 --cases S4 --polls-only --over-limit 0`.
With separate zero homes, limits ±500 and requests of +60 and −60 rpm
for 1000 ms, the drive reported +564 and −564, motion words 34 and 66,
zero speed and no alarm. The positions held through fast stop, alarm
clear and release. Enabling again gave +558 and −558. This repeats
the six-count shift. Its cause still needs synchronized independent
position evidence. No relay or independent shaft measurement.
On binding 33 the first home read
4584 preceded the auxiliary checks. Cleanup used velocity 4585 → 4831
and home 4584 → 4838, both acknowledged with exact readback. The
final independent home read was 4848.

**L1.** `--scenario limits --address 4 --cases L1`. The first
`move relative 4000 steps native 60 configured 4` returned
`unavailable` at @130, operation ID zero. No move TX or relay pulse.
The plan stopped. Fast stops 4903–4905 were observed on all three.
Y0 returned from 2 to 0 at 4917. Original profile [30,100,100,60,0,5000]
was verified without another stage. The failure record includes
192 completed transactions and no transport errors. The final
comparison found the original addresses, link and settings. Enabled,
stopped, alarm-free feedback remained 176468, 260231 and −558.
The comparison's @423 statistics showed 7227 frames, zero timeouts,
receive errors or capture faults.

### Why L1 refused

The first diagnostic expected 7227 frames. The comparison transcript
shows three final drive 1 reads after @423. Operations 5118–5120 took
one, five and one FC03s, accounting for the observed 7234. The
diagnostic stopped before declaring a group. Its 57 transactions were
all reads. The standard wiring check selected 1, 2 and 4 in turn and
ended on 4 at binding 42. The next check verified that binding and
the reconciled count of 7291 before reading any member.

On the retained firmware, `group set 1 2 4` (5157) read the members.
At @48, `group show` reported the same [30,100,100,60,0,5000] on
every drive. **Only drive 4 had `start_speed_relation_required` set.**
The [group owner](../../examples/probe_cli/GroupApp.h) reads that
flag from the per-address revocation bits. The group was empty before
the check and again after `group clear`. All 87 transactions were FC03
with complete frames and valid CRCs. Selection and binding held.
The three stationary positions, enables, alarms, I/O and settings
were unchanged. Final count 7378 frames with zero transport failures,
timeouts, receive errors or capture faults. Outputs off, owner idle,
COM13 closed and no open record.

The reply gives no detailed reason. The prior session and code establish
a sufficient cause. In `2026-12-26_wb11_ess05_l`, @7297 operation 3401
restored the target from −4000 to 5000 by staging `0x0021/5` on 4.
The FC10 accepted 19 bytes and read back [100,100,60,0,5000].
[candidateEffects](../../examples/probe_cli/ProfileCandidateApp.h)
revokes the address's relation on accepted write bytes even when
`0x0020` is untouched. [Reselection](../../examples/probe_cli/ProbeApp.cpp)
keeps that requirement and drops any previous witness. The new
@123 profile read confirms word 30. It cannot provide the missing
[minimum rpm](../../examples/probe_cli/MotionReadinessApp.h).

`f13aff9` reproduces this sequence on both simulated frontends at
address 1 in [testBaselineStageStillGuardsMoveAfterReselection](../../test/motion_profile_app_test.cpp).
The same five-word stage, selection away and back and fresh reads
lead to an unavailable reply with ID zero and no TX. A synthetic
minimum of 47 for raw 30 admits the request. The test cancels it
before transmission. This isolates the guard without inventing a
hardware calibration. The check required no live motion retry, reset
or inferred relation.

**Next gate.** Establish the minimum rpm and activation of word 30
independently, then supply that evidence for the fresh drive 4 profile
and binding at L1 admission. The current L1 harness has no evidence
input for this case. Repeat the baseline and stop checks before L1.
Require a successful L1 before S4 mode 1. No mode 1, V1, K1/K2, new
fault injection, endurance, persistence or electrical timing trial
was run here. The other exclusions above still apply.

## Consumer boundary

FieldCore-node was inspected read-only at `61ac6429`. RodTester owns
its selected-axis moves, stops and state reads. It uses RUNNING for
its stopped state. The bench also requires speed and position evidence
for stable standstill. The consumer's serial timing and loaded machine
qualification remain separate.

## Verification

The pass changed host tools, tests and documentation. No code in
`include`, `src` or `examples` changed. The starting checkout matched
`origin/main`. The paused AgentCore runner was left alone.

- The first integrated test run passed 177 of 179. A velocity guard
  also blocked tuning writes, and the multi-drive fake lacked the new
  write serial generation. `db15e6f` scopes the guard to the velocity
  client and `19e4084` supplies the actual receipt fields. Both
  suites passed on rerun.
- All 34 focused checks passed together. A separate review build
  passed 37 selected checks. The final stress suite passed 64 tests.
  The independent review also used retained replies and negative
  controls described above.
- The V1 command-line planner with the newly built ESP-IDF probe
  image refused missing evidence at each of 1, 2 and 4. Wired 14 R1
  remained admissible on all three. These were `--plan-only` checks.
- Strict coverage regeneration matched both committed JSON and Markdown
  outputs byte for byte. Arduino had 2,517 rows and ESP-IDF 1,700, each
  with 1,700 distinct keys. No change in image coverage is claimed.
  The optimized GCC traffic fixture, repository checks, ESS catalogue,
  operation inventory, scenario listing, prompt checks and nine prompt
  checker tests passed.
- `python scripts/verify.py --mode full` passed 22 checks, including
  four Arduino builds and four ESP-IDF 5.5.5 builds. The full run
  began before the last host-only changes. Quick verification passed
  on `c9a8e40` and again with the L1 regression at `f13aff9` and
  the updated README. The last run passed all 17 checks, including
  179/179 registered tests, 3/3 source clients, 3/3 installed clients
  and both codec symbol checks. Logs are in `C:/esp/build/mcrs-27b`
  under `full2`, `quick-final` and `quick-bench`.
- Each local `MotorControl-RS-1.2.0.zip` contained 120 files.
  The first two had SHA-256
  `61a9924956887b3ea4706f814380832c96ec252df4d912988edd1982655603a2`.
  The final package differs only in README content, SHA-256
  `646facdd836af3936a9ec42e53e27935e5de717eadf8079c77aa543e68976050`.
  All final members matched the checkout byte for byte and passed
  CRC checks. No release was published.
- GitHub Actions reported `verify.yml` as `disabled_manually`.
  Remote verification remains outstanding. The workflow was left unchanged.
