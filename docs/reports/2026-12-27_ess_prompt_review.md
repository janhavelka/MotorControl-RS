# ESS assignments and evidence review

## AgentCore queue after the audits

27 December 2026. Prepared from synchronized `main` at
`140be71e33b852f21b6f30f2c7bf16abdac2af32`. The
[13–14](2026-12-27_ess_13_14_audit.md), [15–16](2026-12-27_ess_15_16_audit.md)
and [17–18](2026-12-27_ess_17_18_audit.md) audits closed the six offline
assignments. Their commits were outside AgentCore. Its picker still
offered them as new work. The [archive](../archive/prompts/ess_driver/README.md)
now retains these six, completed 01–03 and blocked 04. All 18 IDs,
dependencies, gates and verdicts are preserved. Stage 12 still requires
all other outcomes.

The installed AgentCore 0.9.0 loader, Git history and work and review
prompt builders gave this order for `docs/prompts/ess_driver`.

| Selection | Entry point | Condition |
| --- | --- | --- |
| 09, 10 | New work | Independent G1 controls first. Start with `09_persistence.md` and S0. Fix the discovery grading before D2 or D3 on the bench. |
| 05 | Review from `1af0a50`, checkpoint `d7892b5` | Read the later recovery before acting. Recheck the offline controls. Missing drive 4 speed evidence still excludes L1 and S4 mode 1. |
| 06, 07 | Review from `e8f81b8` for 06, new work for 07 | Require the reviewed 05 disposition. Preserve the blocked 06 checkpoint `3cf9c07` and retest the stage 16 return path before any dependent trial. |
| 08 | Review from `3cf9c07`, checkpoint `3eefd02` | The interrupted review predates the tuning disposition. Check the recorded exclusions before resuming. |
| 11, 12 | New work | Require 10 and per-member readiness for 11. Keep 12 last and separate hardware credit by image. |

Use the [handoff](../prompts/ess_driver/README.md#agentcore-handoff)
and select one eligible filename. The prior session was cancelled,
the checkout lock was absent, the old scheduled tasks were disabled
and no open live record was present at inspection. Recheck at launch.
Provider availability, device access and present drive state remain
unverified. No provider session, port access, upload or live test here.

The S0 plan and the D2 and D3 record builders produced empty write
lists on both unflashed [audit images](2026-12-27_ess_17_18_audit.md#verification).
The prompt checker validates both source locations and dated reports.
Reproduced 38 false errors with a relative folder from inside the queue
and fixed its resolution. All 13 prompt tests, repository links, local
anchor checks and whitespace checks passed. Windows quick verification
passed 180 tests, three staged-source and three installed consumers and
the codec checks. Remote CI remains disabled and deferred under COMMON.

## Earlier preparation

27 December 2026. Preparation started at `ceece1cf0a52934980c3f6a8b66512b786b50af0`
on synchronized `main`. This is the handoff for the [active ESS set](../prompts/ess_driver/README.md).
The [standalone lead prompt](../prompts/prepare_ess_driver.md) describes how
to repeat preparation. This review changed assignments and their validation.
It did not implement the assigned motor or harness changes. No port, flash,
runner session, live record or historical verdict was changed.

The standalone recheck began on synchronized `main` at
`980fdef9c6e0bb19a157784cec276f947f5e0ae0`. The checkout was clean,
the last runner snapshot was cancelled and the checkout lock was absent.
The six assignments already existed. Their order, dependencies, progress
and report IDs remain unchanged. The new cases below belong to those
assignments and the existing stages 05, 09–11. The software fixes
remain pending. All new reproductions used fake devices or host calls.

For the current scope of 13–18 use the [individual findings](#individual-findings)
rechecked at `becb0e9`. They qualify the earlier simulations below.

## What to run

In a new selection for `docs/prompts/ess_driver`, use **Choose prompts…**,
clear the preselected entries and select only the six filenames below.
Verify the selection before starting. The next batch ends at 18.
Each assignment needs its own work and independent review. An unresolved
external prerequisite can stop the queue. Inspect the result and continue
only independent work under [COMMON](../prompts/ess_driver/COMMON.md).

| Offline file | Evidence at the preparation base | Required delivery and consumer |
| --- | --- | --- |
| [13_position_readiness.md](../archive/prompts/ess_driver/13_position_readiness.md) | The selected-drive API already accepts a relation. V1 accepts an evidence file. L1 does not. Its reply omitted the failed check. | Check supplied evidence in selected-drive clients and explain refusals. Hand off L1 to 05, V1 controls to 07 and calibration questions to 08. |
| [14_group_readiness.md](../archive/prompts/ess_driver/14_group_readiness.md) | Group moves can name a missing relation. The owner supplies no member witness. A selected-axis install cannot satisfy a group. | Implement declaration-bound evidence on each affected member. Exercise moves, shared position starts and revocation. Feed 16, 17 and 11. |
| [15_target_pair.md](../archive/prompts/ess_driver/15_target_pair.md) | Selective move setup uses the active pair. The existing five-word inverse covers a different window. | Verify an isolated order-0 update and inverse with zero starts, or demonstrate the precise safety blocker. Stage 12 uses the 02 procedure. |
| [16_pt_restoration.md](../archive/prompts/ess_driver/16_pt_restoration.md) | PT return setup can discard the earlier profile. The simulated failures below expose other return and cleanup gaps. | Verify original settings and same-member cleanup on success and abort before 06 and K1. |
| [17_endurance_cleanup.md](../archive/prompts/ess_driver/17_endurance_cleanup.md) | K1 serial plans and K2 position cases gained profile checks. Other workload paths still need proof. | Resolve K1 input starts, K2 home, auxiliary and subdivision handling, and separate USB saturation failures before 12. |
| [18_persistence_evidence.md](../archive/prompts/ess_driver/18_persistence_evidence.md) | The core evaluates supplied restart facts. The owner clears them. The host marker was outside the lease. | Verify the in-lease application procedure and per-field results in simulation. Stage 09 retains the G1 limit. Real power cycles stay deferred. |

These six can run without physical calibration. The dependency list puts
the independent persistence work before the live stages to avoid waiting
on L1. Retain the established 01–12 IDs, report links and four ledger gap
owners. The [stage 01 map](2026-12-20_ess_01.md) needs updates when actual
variants change. No new implementation or physical credit follows from
writing a prompt.

## Offline cleanup reproductions

Independent reviewers challenged the following claims using in-memory
Python fixtures with simulated state and command replies at the preparation
base. The observations concern host calls and verdicts. There was no
serial traffic. Add permanent failing regressions in the indicated
assignments before fixing the behavior.

| Owner | Control and observation | Required check |
| --- | --- | --- |
| 16 | [PT group and regression](../../scripts/bench_pt.py) received a valid start and a failed displacement. The original simulation used +500 vs +200 on 4. [Corrected P9 control](#16-pt-returns-and-cleanup) uses +300 as the expected value on 4. `run_group` attempted returns on 1, 2 and 4. `run_regression` attempted a return and the next arm. | Gate the return and subsequent arm on the applicable trial verdict for every member. Keep P9/P10/P9s excluded from live execution. Table trials already check `table_trial_problem`. |
| 16 | P8 with an arm refusal and retained start attempted a return for each stop policy. A short stopped result with a recorded but unavailable stop reply could pass `stop_verdict`. | Verify the stop terminal and expected interruption independently of the final position. A refused start authorizes no return. |
| 16 | [Scenario cleanup](../../scripts/bench_scenarios.py) with unconfirmed stop replies and a synchronized console attempted stops on all three, group clear, layout restoration and a second pass of stops. | Exercise `_pt`, `_stop_restore` and `_finish` together. Track every attempt before dispatch. Preserve selection and block duplicate cleanup. |
| 07 | [PV6](../../scripts/bench_velocity.py) with a failed observation after trigger and an uncertain group stop reached [settle_stopped](../../scripts/bench_input_starts.py). Missing or moving feedback led to a second group stop. Outer cleanup reached unicast stops. With a simulated X0 difference, layout restoration attempted writes on all three. | Retain per-member stop outcomes through exceptions and cleanup. Test with idle, moving and unreadable feedback. Require no automatic replay or inverse on uncertainty. Resolve before live PV6. |
| 17 | [USB saturation](../../scripts/bench_stress.py) with a missing embedded stop reply and terminal issued another fast stop when RUNNING remained set. With RUNNING clear it returned normally with missing evidence. | Track the embedded request before dispatch. Check the terminal, repeated standstill, cleanup and nonzero failure exit. Keep emergency stop ownership explicit. |

These simulations do not establish drive execution or explain the
physical PV6 missed starts. Reproduce the original cases on the current
code and preserve the first failure if cleanup succeeds.

The recheck at `980fdef` extended the controls in
[16](../archive/prompts/ess_driver/16_pt_restoration.md) and
[17](../archive/prompts/ess_driver/17_endurance_cleanup.md).

| Owner | Simulated input and observed result | Required disposition |
| --- | --- | --- |
| 16 | In [bench_pt.py](../../scripts/bench_pt.py#L812-L896) supply a known start at zero on 1, no refusal and `transport_error` as the observation. With and without continued motion, P5 called `return_to` and [graded PASS](../../scripts/bench_pt.py#L1340-L1344). B1 and W0b/W0c graded FAIL yet also attempted returns. | Require valid evidence before a return or next arm. Distinguish held-trigger starts and repeats from observation failure. Preserve the existing table guard for 06 and K1. |
| 16 | In [pt_trial](../../scripts/bench_pt.py#L673-L704) raise a timeout on the first fast stop after an out-of-band W0b sample or the P8 [timed stop](../../scripts/bench_pt.py#L900-L917). Both called the same stop twice even with idle settlement. | Record the attempt before dispatch. Include the inner exception and settlement paths in the no-repeat check. Retain the independent emergency stop. |
| 17 | [Run.saturate](../../scripts/bench_stress.py#L1403-L1442) saw one unanswered idle request. With the discard counter fixed at zero or unavailable, the next phase still called `start_move(20000, 60)`. | Require full accounting before motion. Preserve idle errors and exit unsuccessfully. Test separately from embedded stop loss. Keep this workload separate from K2 in 12. |

## Trigger and limit checks

- **13 and 14, function 7.** In both variants of the
  [selected](../../test/input_start_app_test.cpp#L2127-L2161)
  and [group](../../test/input_start_app_test.cpp#L1081-L1096) fixtures,
  arm at 60 rpm, then change only synthetic `0x0020` from 10 to 61.
  The selected drive 1 and a group with drive 2 changed each admitted
  one simulated ON. The unchanged controls also admitted one. Changing
  only `0x0025` refused both with zero ON calls. The
  [member read](../../examples/probe_cli/InputStartApp.h#L1536-L1547)
  and [comparison](../../examples/probe_cli/InputStartApp.h#L1234-L1257)
  cover the five staged words. The start word is outside that window.
  This reproduces a missed change under startup policy. It proves
  neither a physical speed conversion nor an expired installed relation.
  The first pass must check the bound word without altering the final
  state ordering. Stage 11 repeats the shared case before motion.
- **14, contradictory reads.** The [profile path](../../examples/probe_cli/MotionProfileApp.h#L193-L197)
  checks drift for the selected session. [Member reads](../../examples/probe_cli/GroupApp.h#L162-L178)
  use different storage. Require tests for invalidation on contradictory
  facts. The [later check](#14-group-members) reproduced stale readiness
  for the same drive. Transfer of a valid qualification between drives
  was never demonstrated.
- **05, L1 prerequisite.** The [limits planner](../../scripts/bench_scenarios.py#L609-L625)
  accepted a drive 4 plan with L1 and S4 at mode 1. In a simulated
  [run](../../scripts/bench_limits.py#L592-L612), S4 was reached first.
  A [single trial](../../test/bench_scenarios_test.py#L2541-L2560)
  can pass both evidence levels. Neither constitutes the required
  three-trial L1 result. Require a separate mode 0 L1 run with independent
  start-speed evidence, both evidence levels and verified cleanup before
  S4 mode 1. Keep L9's intentional live refusal until per-member
  qualification and restoration are proven. Stages 14 and 11 supply
  controls. The 05 disposition still governs 06 and 07.

The [inventoried ESS function manual](../reference/sources.json)
V1.0, physical p. 70, lists 30 alongside 60 r/min. That entry does
not resolve scaling or activation. Page 77 covers separate shared
PT/PV words. Page 26 identifies the SAVE command. The two-second hold
below comes from the [profile](../../include/MotorControlRS/profiles/ess_rs/Persistence.h#L115-L122)
and [bench measurements](2026-12-05_post_save_silence.md).
No separate amendment was listed in the inventory.

## Nested SAVE quiet period

**18 owns the correction.** On the Arduino fake UART, follow
[pendingAddressSaveKeepsLease](../../test/persistence_app_test.cpp#L340-L365)
through SAVE. Before VERIFY, separately request each parent confirmation.
With a lost reply, recover the host first. Measure the first fake UART
write start relative to `writeEvidence.deliveredUs`.

| SAVE outcome | CONFIRM_BEFORE, address 1 | CONFIRM_REQUESTED, address 2 | Earliest allowed |
| --- | ---: | ---: | ---: |
| Reply received | 2,845 µs | 2,845 µs | 2,000,000 µs |
| Reply lost, host recovered | 505,190 µs | 505,190 µs | 2,000,000 µs |

Both parent routes sent FC03 early. The
[scheduled capture](../../examples/probe_cli/PersistenceApp.h#L94-L100)
already waits. Standalone SAVE retained the lease. The
[communication parent](../../examples/probe_cli/CommunicationApp.h#L211-L223)
shares that lease and can issue its own confirmation when no capture
is pending. Test both routes, the boundary and confirmation budget on
both frontends. Exclude nested live SAVE until 09 verifies the correction.
No actual drive traffic, durability loss or power-removal time was measured.

## Discovery identity

**10 owns the host grading fix.** The [owner test](../../test/discovery_app_test.cpp#L189-L193)
and [parser](../../scripts/bench_probe.py#L4177-L4184) distinguish a
valid probe from contradictory identity. Use the
[D2 fixture](../../test/bench_multi_test.py#L20-L35) and
[D3 setup](../../test/bench_multi_test.py#L62-L67). Supply `target[1]`
as the address and the ambiguity flag on each raw finding. Keep the
probe model `0x4EEA`, replace the identity model with `0x1234` and
set `identity_ambiguous` on drive 4 for D2 or 2 for D3. The simulated
[boundary](../../scripts/bench_multi.py#L471-L501) returned PASS for
both conflicts and both clean controls. The full finding survives.
The [summary and grading](../../scripts/bench_multi.py#L117-L161)
omit the ambiguity flag. Preserve the five D2 settles, the D3 stop at
address 3 and the existing probe evidence. Withhold fixture identity
credit on missing or contradictory refinement in 10, 11 and 12.

The original `multi.json` records in `2026-11-24_wb19_d2_b` and
`2026-11-20_wb19_d3` have matching models and nodes on every expected
responder. D2 has five settles and D3 has zero. Replaying altered
copies in memory confirmed the grading gap. The original evidence
and verdicts stand.

## Claims checked independently

- The [first audit corrections](2026-12-27_audit_integration.md) cover
  deadlines and cancellation, observation and repeated targets, JOG
  bounds, unknown commands, interrupt grading and the decoder fixture.
  Keep the TL57 correction with that profile. Use the existing tests as
  controls in 02, 05–07 and 10. A test-fixture error cannot establish
  a production decoder fault.
- The [follow-up](2026-12-27_offline_followup.md) already covers the
  F2 boundary, selector permutations, independent CRCs, admitted inverse
  failures, exact traffic checks and parts of multi-drive restoration.
  Stage 12 previously described K1 and K2 too broadly. Preserve those
  fixes and test the remaining paths separately.
- The [L1 diagnosis](2026-12-27_offline_followup.md#why-l1-refused)
  rules out treating equal profiles as proof of equal readiness.
  [MotionReadinessApp.h](../../examples/probe_cli/MotionReadinessApp.h)
  implements the selected rule. [GroupApp.h](../../examples/probe_cli/GroupApp.h)
  exposes the member restriction. The earlier speed guesses are removed.
  A reset, a fresh profile or a synthetic minimum cannot calibrate drive 4.
  Test expiry between function 7 staging and ON. No live expiry defect
  was demonstrated.
- [P4, P6 and P7](2026-12-26_ess_06.md#missing-trials) have designs.
  Stage 06 requires runnable plans, controls, refusals and grading.
  A live second edge cannot bypass the one-pulse interlock.
- [Persistence](../../src/profiles/ess_rs/Persistence.cpp) already computes
  field masks. [The owner](../../examples/probe_cli/PersistenceApp.h)
  lacks correlated restart evidence. Preserve the existing parser and
  test stale finish authorization. The Arduino-only paired-values
  and persistence test fixtures cannot establish IDF parity. Use a
  shared suite or register equivalent coverage.
- FieldCore-node `c41c7a91` was inspected read-only. RodTester's
  `Rs485MotorModule.cpp` uses per-axis moves and RUNNING for its stopped
  result. The fixture separately requires zero speed and repeated
  position evidence. Its return and qualification procedures stay here.
  Product scheduling and recovery remain with the consumer.
  The recheck used `5c824ef2`. The motor module was unchanged since
  `c41c7a91`. The [consumer pin](../fieldcore_handoff.md) remains
  v1.0.0. No changes were made to FieldCore.

## Resuming earlier assignments

The Git checkpoints use prompt paths. The current [status table](../prompts/ess_driver/README.md#status)
also includes later standalone evidence. Reconcile both before selection.

| Stage | Earlier Git checkpoint | Current handoff |
| --- | --- | --- |
| 04 | `973801e` incomplete | Blocked and archived. Retain this prerequisite for 12. Reopen separately for the drive 1 regression after the handoff checks. |
| 05 | `d7892b5` blocked | Partial after [recovery](2026-12-27_offline_followup.md#bench-recovery). Do not repeat the inverse. Require actual drive 4 speed evidence and successful L1 before mode 1. |
| 06 | `3cf9c07` blocked | Require the 05 disposition and the 13, 14 and 16 results. Recheck the return route before any affected trial. |
| 08 | `3eefd02` incomplete | Blocked in the later review. The old 05 recovery hold is closed. Keep T12 FAIL, the remaining tuning exclusions and the independent speed question. |

Do not treat a paused selection as refreshed. Load the new manifest only
after the previous run has ended. The offline group stops at 18. Review
05 separately. Start any live work under the [current gates](../prompts/ess_driver/COMMON.md#gates-and-live-work).
Require an exclusive live record, verified COM13 USB identity, image,
fresh baseline on 1, 2 and 4, stop checks and a tested route back.
Keep power cycles, plug pulls and wiring or DIP changes deferred.
06 and 07 require a reviewed 05 disposition. Exclude cases that need
missing evidence. 10 remains independent of motion. 11 consumes 10 and
the group readiness work. 12 runs last on frozen images, with smoke and
full workloads credited separately. `--case-id smoke` alone leaves
the wired runner's one-hour, full-mix default. Set an explicit case,
one completion and a short time budget under stage 12.

## Validation

The local AgentCore source at `58758a3` loads files in manifest order
and skips archived entries. Its picker initially selects unfinished
files. The read-only loader returned 17 active files from 18 entries,
with 13–18 together after 03, 04 skipped and 12 last. The repository
checker now validates dependencies in list order and rejects drift
between the manifest and the assignment index. The regression suite
also checks the offline block, gates, required handoffs, the archived
04 result and all 17 prerequisites of 12.

At `980fdef` the read-only progress check found 01–03 reviewed complete
at `ea733e2`, `4995488` and `f78ce01`. Fourteen active files were
unfinished. The first six were 13–18 with no earlier checkpoints.
No new stage or progress reset was needed. After an interruption,
reconcile local commits and select only the remaining eligible files.
The picker does not insert prerequisites.

The prior handoff test allowed extra dependencies on 15 and 18 and
omitted some earlier stages. The revised test checks exact prerequisites.
In-memory changes adding 14 to 15 or 17 to 18, dropping 03 from 04 or
dropping 01 from 10 now fail. The operations and generated register
checks passed. Both strict joins matched the 1,700 distinct keys in
the current crosswalk. Regenerated JSON and Markdown matched the
tracked matrices for Arduino (2,517 rows) and IDF (1,700 rows).

The first preparation corrected three stale test ranges in 05 and 07.
They point to the trigger, limit and mixed-layout assertions. The
standalone recheck verified the changed links and anchors. The prompt
checker, all 11 prompt regression tests, repository checks and
whitespace checks passed. Quick verification in
`C:/esp/build/mcrs-27b/ess-prep-verification` passed all 17 steps,
including 179 registered tests,
three source consumer tests, three installed consumer tests and both
codec symbol checks. The verification workflow was manually disabled.
No remote CI, firmware builds or bench runs were performed for this
preparation.

## Individual findings

Reviewed the six pending assignments against synchronized `main`
at `becb0e96a49c8fa1ddefec0f6e2e31dbb13eb897` on 27 December.
The decisions below apply to the active prompts. Earlier run verdicts
stand. The 60 checks below split compound findings into individual
decisions. Several checks can point to the same defect. All six
assignments still have open work. No software fixes were applied.

- **Fix** marks a software failure traced in code or reproduced offline.
- **Gap** marks a missing capability or missing evidence.
- **Narrow** limits a claim to the path or observation that supports it.
- **Correct** replaces a wrong premise.
- **Control** keeps working behavior as a regression test.

| Assignment | Fix | Gap | Narrow | Correct | Control |
| --- | ---: | ---: | ---: | ---: | ---: |
| [13 Selected drive](#13-selected-drive) | 4 | 2 | 4 | 0 | 2 |
| [14 Group members](#14-group-members) | 2 | 1 | 2 | 0 | 1 |
| [15 Active target pair](#15-active-target-pair) | 0 | 1 | 1 | 0 | 1 |
| [16 PT returns and cleanup](#16-pt-returns-and-cleanup) | 8 | 0 | 7 | 1 | 1 |
| [17 Workload cleanup](#17-workload-cleanup) | 8 | 0 | 4 | 0 | 2 |
| [18 Persistence](#18-persistence) | 2 | 1 | 2 | 0 | 3 |
| **Total** | **24** | **5** | **20** | **1** | **10** |

The additional cases used temporary copies of native fixtures, fake
Python consoles and in-memory changes to recorded replies. Admission
means a request was accepted. An ON is a call to the fake output.
Neither establishes motor execution.

### 13 Selected drive

| Finding | Decision | Evidence and scope |
| --- | --- | --- |
| L1 refusal | **Narrow** | [Drive 4 @130](2026-12-27_offline_followup.md#why-l1-refused) already returned address 4, `unavailable` and ID 0. No move TX. The guard explains the refusal but the reply omitted its cause. [The regression](../../test/motion_profile_app_test.cpp#L489-L532) uses drive 1, reselects it and admits a synthetic control cancelled before TX. |
| Revocation after restoration | **Control** | [Accepted candidate write bytes](../../examples/probe_cli/ProfileCandidateApp.h#L23-L32) revoke that address even for `0x0021/5`. The start word stayed 30. A matching, unchanged [prior](../../examples/probe_cli/ProfileCandidateApp.h#L117-L131) takes the no-write branch. Keep the guard after possible execution or a lost echo. |
| Missing reason | **Narrow** | [Selected advanced moves](../../examples/probe_cli/ProbeApp.cpp#L2052-L2096) can return generic unavailability. [Position arming](../../examples/probe_cli/InputStartApp.h#L194) uses `move_readiness`. [Simple moves](../../examples/probe_cli/SimpleMotionApp.h#L354-L362) and the [group diagnostic](../../examples/probe_cli/MotionReadinessApp.h#L272-L294) already distinguish an unusable relation from too low a request. |
| Supplying evidence | **Gap** | [Typed installation](../../examples/probe_cli/ProbeApp.cpp#L5747-L5767), [console timestamping](../../examples/probe_cli/QualificationApp.h#L144-L157) and [V1 restore input](../../scripts/bench_records.py#L2056-L2099) exist. L1 lacks the reusable host input. The [nine clients](2026-12-27_offline_followup.md#start-speed) no longer fabricate minima. |
| Keeping originals | **Narrow** | [Drive 4](../../scripts/bench_limits.py#L138-L154) delegates to [the stop-input helper](../../scripts/bench_stop_inputs.py#L442-L454). Both helpers can forget on error. V1 checks equality with the original and conditionally forgets. Preserve [L1's existing pin](../../scripts/bench_scenarios.py#L3015-L3025) across refreshes. The refusal did not lose the recorded original. |
| Raw 30 | **Gap** | [08](2026-12-27_ess_08.md#ordinary-position-start-speed) leaves conversion and activation open. Function manual V1.0 p. 70 pairs 30 with 60 r/min. Neither that annotation nor p. 77's shared PT/PV settings qualify a minimum. 47 is synthetic. |
| Serial speed and age | **Control** | With 30/47 and 500 ms maximum age, simple, advanced and simulated cached prerequisites refused 46 and admitted 47 and 60 on both frontends. Scale and origin preserved the timestamp. Expiry before dispatch gave zero writes. Expiry after setup gave no start. Keep [the existing cap](../../examples/probe_cli/ProbeApp.cpp#L2087-L2096) and [failed replacement guard](../../test/position_start_speed_app_test.cpp#L315-L321). |
| Reselection | **Narrow** | [Selecting away and back](../../examples/probe_cli/ProbeApp.cpp#L4728-L4730) keeps a revoked address guarded. Installing 10/47 on a previously unrevoked 1, then selecting 2 and 1, dropped the witness and restored startup 10. Enforce an evidence-requiring caller's policy across bindings. |
| Cancellation during candidate prior | **Fix** | In [the candidate fixture](../../test/motion_profile_app_test.cpp) install 10/47, schedule a prior with 61 and cancel before processing it. [Cancellation wins before drift handling](../../examples/probe_cli/ProfileCandidateApp.h#L117-L127). After one checked FC03 and zero FC10 the owner still admitted a 60 rpm move. Cancelling after prior processing revoked correctly. A matching prior or cancellation before any TX preserved the witness. Keep the [single-setting control](../../test/position_start_speed_app_test.cpp#L492-L518). |
| Separate settings read | **Fix** | Install 30/47, then return 61 through [`settings`](../../examples/probe_cli/SimpleMotionApp.h#L150-L151) with matching configuration. [Only the main snapshot checks drift](../../examples/probe_cli/MotionProfileApp.h#L193-L197). The owner still admitted a 60 rpm move. The test cancelled it before TX. |
| Function 7 drift | **Fix** | In [the selected fixture](../../test/input_start_app_test.cpp#L2127-L2161) arm at 60 on 1. Changing only 10 to 61 at `0x0020` still gave one ON under startup policy and with 10/47 installed. Unchanged gave one ON. Changing only `0x0025` gave zero. [The five-word read](../../examples/probe_cli/InputStartApp.h#L1536-L1570) starts at `0x0021`. |
| Function 7 expiry | **Fix** | Set [observation age](../../examples/probe_cli/ProbeApp.h#L698-L710) to 500 ms. Supply 10/47 qualified 430 ms earlier, arm X3 relative 1000 at 60 and trigger immediately. The relation aged from 447,823 µs at trigger entry to 533,419 µs at ON. The profile was only 247,564 µs old. A 300 ms initial age gave ON at 403,419 µs. Both frontends also pulsed when already expired at trigger. Default zero disables timed expiry. |

### 14 Group members

| Finding | Decision | Evidence and scope |
| --- | --- | --- |
| Equal profiles, one restricted member | **Control** | [Group show @48](2026-12-27_offline_followup.md#why-l1-refused) showed the same six words on 1, 2 and 4. Only 4 required evidence. Simulating those flags gave `start_speed_relation` before any write. [The group test](../../test/group_app_test.cpp#L2241-L2253) also checks a different refusal and clears the reason after admission. |
| Supplying member evidence | **Gap** | [Member facts](../../examples/probe_cli/GroupApp.h#L12-L17) use an empty relation. [Declaration](../../examples/probe_cli/GroupApp.h#L589-L597) copies the address guard. No installed member qualification exists to renew, expire or transfer. Test those cases when adding the route. |
| Contradictory checked reads | **Fix** | With selected 1 qualified at 10/47, [group declaration](../../examples/probe_cli/GroupApp.h#L162-L178) read 61 on 1. The owner still admitted a selected move at 60 rpm. In reverse, declare at 10 then read 61 on selected 1. The owner still admitted a group move against startup 10. Both are stale facts on one drive. No cross-drive transfer was observed. |
| Function 7 on a later member | **Fix** | In the [two-member fixture](../../test/input_start_app_test.cpp#L1081-L1096) changing only drive 2's `0x0020` from 10 to 61 gave one ON. Unchanged gave one. Changing its target gave zero and named 2. Member reads were `0050/1`, `0021/5`, `0040/5`, `0006/7`. Keep state last. This case used startup policy. |
| K1 preflight | **Narrow** | [K1](../../scripts/bench_soak_wired.py#L109-L127) checks the flags on a temporary declaration, then clears it. It [refuses and suggests a restart](../../scripts/bench_soak_wired.py#L774-L781). No automatic reset occurs. Check each declaration used for motion and replace the advice once requalification exists. |
| Deferred cleanup | **Narrow** | `--leave-profile` can omit profile steps for [group stop-input](../../scripts/bench_scenarios.py#L2624-L2636) and [non-interrupt input-start](../../scripts/bench_scenarios.py#L3572-L3579) plans. [Limits](../../scripts/bench_scenarios.py#L604-L618) and [interrupts](../../scripts/bench_scenarios.py#L744-L749) reject it. Preserve those refusals. |

### 15 Active target pair

| Finding | Decision | Evidence and scope |
| --- | --- | --- |
| Pair write support | **Control** | [Codec vectors](../../test/codec_test.cpp#L25-L26) cover the FC10 pair and echo. [Selective move setup](../../src/profiles/ess_rs/Position.cpp#L441-L454) already chooses offset 3, count 2 when only the target differs. [Tests](../../test/position_command_test.cpp#L175-L196) distinguish uncertain setup from ACK followed by start. |
| Existing inverse evidence | **Narrow** | [The two-word tests](../../test/paired_values_app_test.cpp#L259-L284) cover soft limit `0037` and PT `0060`. [The active target test](../../test/motion_profile_app_test.cpp#L557-L596) changes only the target through `0021/5`. These successes stand. |
| Isolated update and inverse | **Gap** | [The no-start stage](../../examples/probe_cli/PositionStageApp.h#L3-L29) always uses five words. [02](2026-12-20_ess_02.md) needs `0024/2` both ways and an exact two-word readback after each write. No failed hardware inverse or FC10 atomicity was demonstrated. Keep the [software range and order-0 restriction](../ess_pair_writes.md#qualification-and-further-experiments). |

### 16 PT returns and cleanup

The [planner](../../scripts/bench_scenarios.py#L671-L677) already
excludes live P9, P10, P9s and multi-drive PT loops. These tests
call the helpers directly. A call to `return_to` can still fail at
selection, readiness or admission before a move reaches a drive.

| Finding | Decision | Evidence and scope |
| --- | --- | --- |
| Initial and refreshed snapshots | **Fix** | [`_pt`](../../scripts/bench_scenarios.py#L3178-L3200) reads I/O, state and config but compares only I/O to baseline. [`_motion_ready`](../../scripts/bench_pt.py#L724-L738) requests forget before a new profile read. An accepted forget loses the original restore source. No proof of a historical drive left changed follows. |
| Table checks | **Control** | [Setup](../../scripts/bench_pt.py#L782-L810) checks all 16 records, [arming](../../scripts/bench_pt.py#L606-L625) rechecks the selected record and bounds endpoints, and [`run_table`](../../scripts/bench_pt.py#L853-L868) raises on a failed verdict before returning. Keep these checks. |
| P11 returns | **Narrow** | In `2026-12-10_wb21_p11/pt.json`, targets 1962–1969 had reads 1963–1970. All eight terminals succeeded. [`return_to`](../../scripts/bench_pt.py#L708-L721) records position but checks only acceptance and terminal success. The +1 is a feedback difference. Its physical cause is unknown. |
| P9 expected displacement | **Correct** | [Slot 1](../../scripts/bench_pt.py#L118-L120) expects +400, +200, +300 on 1, 2, 4. The earlier +200 on 4 was a synthetic input. P9s changes drive 2 to −400 and keeps +300 on 4. |
| P9 and P9s failed member | **Fix** | With valid starts and +500 on 4 against +300, [`run_group`](../../scripts/bench_pt.py#L976-L994) recorded member failure yet called all three returns in both cases. It already rejects continued motion and skips returns after refusal. |
| G1 failed run | **Fix** | A failed first run with a known start and no refusal reached both the return and the [short-hold arm](../../scripts/bench_pt.py#L1011-L1026) when the mocked return succeeded. Check the first verdict before either action. |
| P8 refused arm | **Fix** | [The start is recorded before arming](../../scripts/bench_pt.py#L625-L633). On an arm refusal that retained it, [the policy loop](../../scripts/bench_pt.py#L1077-L1087) called a return for both normal and fast stops. |
| P8 and P10 stop evidence | **Narrow** | [`stop_verdict`](../../scripts/bench_pt.py#L921-L940) passed short stopped samples with an unavailable reply. That combination alone is a grader test. [The parser](../../scripts/bench_probe.py#L3000-L3002) requires a stop ID and a stopped sample. Changing an admitted stop terminal to failure also passed. Check [each actual stop outcome](../../examples/probe_cli/InputStartApp.h#L1068-L1092) before credit or return. Grade P10 against the expected interruption. |
| P5 held trigger | **Fix** | [`run_held`](../../scripts/bench_pt.py#L885-L896) reached a return and [the grader](../../scripts/bench_pt.py#L1340-L1344) passed both `transport_error` and `no_start` with a known start, no refusal and successful mocked return. Continued motion followed by settlement did not prevent that pass. |
| B1 dead-man lapse | **Fix** | A sparse fault gave FAIL but [still reached a return](../../scripts/bench_pt.py#L812-L828). Separately, retain the lapse, stop input, RUNNING and short `finite_stopped` evidence from `2026-12-10_wb21_b1d1`. Change the final result to failed with `transport_error`. [The grader](../../scripts/bench_pt.py#L155-L179) alone still passed. Adding continued motion made it fail. No historical trial was regraded. |
| W0b and W0c | **Fix** | [Both signed cases](../../scripts/bench_pt.py#L831-L850) called a return after a returned `transport_error` despite FAIL, with and without continued motion in the injected trial. [The existing W0c skip](../../scripts/bench_pt.py#L1108-L1117) after a failed W0b is separate. |
| Fault result versus exception | **Narrow** | The above returns require the trial and cleanup to return normally. In P5 a raised inspection error or failed settlement stopped the path before a return. A return exception left no appended trial and graded NOT RUN. Preserve the initial failure. |
| W0b guard stop | **Narrow** | Timeout inside [the guard](../../scripts/bench_pt.py#L673-L704) left `guard_stop` unset. The exception handler called the stop again. With the actual [console](../../scripts/bench_probe.py#L5065-L5071) and a silent fake stream, synchronization was lost and only one console line was written. |
| P8 timed stop | **Narrow** | [The hook](../../scripts/bench_pt.py#L899-L918) records the stop after another view. Both timeout and a synchronized post-stop view exception produced two host calls. The silent-stream control wrote one line. Neither test establishes two drive executions. |
| Outer cleanup | **Fix** | [`_pt`](../../scripts/bench_scenarios.py#L3214-L3223) ignored a synchronized negative first stop reply. Stops on 1, 2, 4 and group clear preceded layout handling, then [`_stop_restore`](../../scripts/bench_scenarios.py#L2717-L2735) attempted stops on all three again. The second pass already checks its replies. |
| Layout writes | **Narrow** | With X0 at baseline 1, [layout restoration](../../scripts/bench_pt.py#L475-L489) issued zero setting writes. With X0 at 12 it requested one write back to 1 despite the earlier unconfirmed stop. Repeated helper entry alone cannot establish duplicate writes. |
| Selection after failure | **Narrow** | Starting on 2 and aborting on 1, [`_finish`](../../scripts/bench_scenarios.py#L1101-L1122) could reselect 2 after a successful second pass or a synchronized interruption on the first stop. All six negative replies held selection. Lost framing prevented ending reads and reselection. |

### 17 Workload cleanup

The [14 K1 cases](../../scripts/bench_soak_wired.py#L90-L103) have
different cleanup paths. The two K2 comparison mixes use `--skip home`.
Q13 bypasses the K2 loop. The counts below are simulated host results.

| Finding | Decision | Evidence and scope |
| --- | --- | --- |
| K1 serial groups and R1 | **Control** | [Serial plans](../../scripts/bench_soak_wired.py#L361-L390) pin originals and call `finish_profiles`. [Wired 19 R1](2026-12-27_offline_followup.md#multiple-drives) checks its later snapshot separately. The older evidence gap does not establish a final changed profile. |
| K1 A1, A2 and A7 | **Fix** | With fake arm results and idle baseline I/O, each case earned credit with a changed synthetic target on 4. [Mode and I/O transitions](../../scripts/bench_input_starts.py#L629-L718) already exist. [`restore_case`](../../scripts/bench_soak_wired.py#L461-L473) misses the staged profile before [counting](../../scripts/bench_soak_wired.py#L537-L557). |
| K1 B1 and B2 | **Fix** | The same control earned credit with changed targets on all three members. [End-of-segment cleanup](../../scripts/bench_soak_wired.py#L622-L635) runs separately. The simulation establishes premature credit only. |
| B2 stop grading | **Fix** | With prior motion and short stopped displacement on each member, [both policy hooks](../../scripts/bench_input_starts.py#L1493-L1527) could report unavailable and no member results yet the case counted. [Classification](../../scripts/bench_input_starts.py#L455-L482) omits terminal validation. This is a host grading test. |
| K1 I1, velocity and PT | **Narrow** | [Interrupt restoration](../../scripts/bench_input_starts.py#L1654-L1736) and [velocity and PT cleanup](../../scripts/bench_soak_wired.py#L403-L447) have distinct routes. Keep their tests and check aborts. K1 PT uses the G1 helper from 16. The five start-case reproductions do not cover I1. |
| K2 position moves | **Control** | [Profile settlement](../../scripts/bench_stress.py#L674-L702) already precedes [case credit](../../scripts/bench_stress.py#L1536-L1546). [Selection](../../scripts/bench_stress.py#L721-L732) rechecks the saved profile. Preserve the successful and aborted case tests. |
| Home preparation | **Narrow** | [Initial selection](../../scripts/bench_stress.py#L1505-L1515) with `--only home`, addresses 1,2,4 and auxiliary 0 requested auxiliary 7 on 4, 2, 1 before the first draw. [`--skip home`](../../scripts/bench_stress.py#L1191-L1216) and saturation already bypass that setup. |
| Home restoration | **Fix** | One simulated interrupted home counted and exited 0 without a home or auxiliary inverse. [`case_home`](../../scripts/bench_stress.py#L1141-L1173) does not pin the source for cleanup. [Firmware slot 0](../../examples/probe_cli/ParameterWriteApp.h#L19-L41) already protects the first six-word read on the binding and serial generation. Auxiliary is separate. |
| Subdivision | **Fix** | [Single-drive admission](../../scripts/bench_stress.py#L1637-L1639), [readback and ceiling checks](../../scripts/bench_stress.py#L832-L846) exist. Starting at 1000, changing to 1600 and requesting 2000 restored 2000. Zero skipped restoration. Both exited 0. Interrupting before the loop also bypassed [clean-exit restoration](../../scripts/bench_stress.py#L1585-L1589). |
| Reset interlock | **Narrow** | [All three drives are checked](../../scripts/bench_stress.py#L960-L984). Unlike [selected reads](../../scripts/bench_stress.py#L539-L568), addressed config and state reads accepted a synthetic reply for 4 carrying 1's address and target with a matching command ID. The interlock returned successfully. No reset was attempted. |
| Q13 idle loss | **Fix** | Using [ScriptedConsole](../../test/bench_stress_test.py#L187-L238) and three lines per phase, one unanswered idle line with zero discard delta or unavailable counters still reached [`start_move(20000, 60)`](../../scripts/bench_stress.py#L1403-L1424). With unknown counters the unanswered IDs were also omitted. |
| Q13 stop loss | **Fix** | A missing embedded stop reply and terminal gave [exit 0](../../scripts/bench_stress.py#L1652-L1663) at rest. With RUNNING set, [the moving phase](../../scripts/bench_stress.py#L1425-L1442) requested another fast stop and also exited 0. An accepted reply without a terminal could likewise pass. |
| Q13 write exception | **Narrow** | An exception during [the embedded write](../../scripts/bench_stress.py#L1382-L1401) reached [outer safety cleanup](../../scripts/bench_stress.py#L1444-L1458) without a recorded pending stop. A second host request followed. Delivery of the first is unknown. Keep independent emergency stop capability. |
| Q13 clean control | **Fix** | With all replies and one stop, [`prepare`](../../scripts/bench_stress.py#L774-L782) set `profile_due`. Saturation returned success without calling `finish_profile`. This is missing verification even when no word changed. |

### 18 Persistence

| Finding | Decision | Evidence and scope |
| --- | --- | --- |
| Field verification | **Control** | [The core](../../src/profiles/ess_rs/Persistence.cpp#L191-L223) already checks restart facts and computes masks. [The test](../../test/persistence_test.cpp#L181-L195) goes from live matches `0x7FFF`, verified zero, to verified `0x7FFE` after supplied restart evidence with one difference. [Console output](../../examples/probe_cli/ProbeConsole.cpp#L1188-L1206) and [parser checks](../../scripts/bench_probe.py#L2389-L2420) exist. |
| Restart observation | **Gap** | [The owner](../../examples/probe_cli/PersistenceApp.h#L163-L170) clears restart fields before verification. [The console](../../examples/probe_cli/ProbeConsole.cpp#L1980-L1983) deliberately refuses marker and restart. Missing integration is confined to the in-lease procedure. |
| Historical marker | **Narrow** | [The host plan](../../scripts/bench_persistence.py#L199-L225) starts the marker after finish. [4 December](2026-12-04_owner_session.md) records the owner power cycles, continued controller uptime, 7 reverting to 120 and verified mask zero. A restore after a watch timeout was refused. Do not assume the proposed inverse succeeded. |
| Quiet period | **Control** | Function manual V1.0 p. 26 describes SAVE at standstill. The two seconds come from [the profile](../../include/MotorControlRS/profiles/ess_rs/Persistence.h#L110-L122) and [measurements](2026-12-05_post_save_silence.md). Standalone SAVE keeps its lease. [Scheduled capture](../../examples/probe_cli/PersistenceApp.h#L86-L100) already waits. |
| Parent confirms after ACK | **Fix** | Repeated [the nested case](#nested-save-quiet-period) with both fake adapters. In separate invocations [CONFIRM_BEFORE and CONFIRM_REQUESTED](../../examples/probe_cli/CommunicationApp.h#L211-L223) each sent FC03 at +2,845 µs from result delivery, consuming the remaining confirmation. |
| Parent confirms after loss | **Fix** | With the SAVE reply withheld and explicit host recovery, each route separately sent FC03 at +505,190 µs. For both loss and ACK, starting VERIFY first made both parent requests busy with no early TX or consumed confirmation. These timings describe the fake UART only. |
| Budgets and finish | **Narrow** | [The owner](../../examples/probe_cli/PersistenceApp.h#L268-L306) counts invocations and VERIFY attempts. The core counts accepted verifications. [Recovery already invalidates finish](../../test/persistence_app_test.cpp#L316-L323). Preventing stale finish after a marker is a requirement for the new route. No such marker is admitted today. |
| Factory restore and parity | **Control** | Keep [factory refusal](../../test/persistence_app_test.cpp#L275-L287). [CTest](../../CMakeLists.txt#L135-L144) registers the paired-value and persistence application fixtures for Arduino. [The IDF list](../../CMakeLists.txt#L202-L214) omits both. Temporary checks do not close permanent coverage. |

### Checks for this review

- Built the relevant native fixtures with GCC 15.1 and Ninja in
  `C:/esp/build/mcrs-27b/adjudicate-13-18`. All 45 selected CTests
  passed, including `bench_probe` with compiled fixtures, driver and
  input-start console parity, both motion frontends, PT, wired soak,
  stress, persistence and communication. The additional counterexamples
  above are outside those passing tests.
- The prompt checker, its 11 tests, repository checks and whitespace
  checks passed. Verified local link targets and anchors in the six
  prompts and this report, plus the new links in the index, roadmap
  and backlog. Checked each table total against its individual rows.
- Checked the local function and hardware PDF hashes against
  [sources.json](../reference/sources.json). Function manual V1.0
  pp. 8, 16, 26, 30, 70 and 77 distinguish parameter writes, start,
  SAVE and shared segment settings. Hardware manual V1.0 pp. 11–12
  covers addressing and revision history. No separate amendment
  appears in the inventory.
- Inspected FieldCore-node `5c824ef2` read-only. In
  `src/devices/rs485_motor/Rs485MotorModule.cpp` lines 41–43, 150–191
  and 534–575, the consumer owns the axis, finite move age, requests
  and retained effects. Its stopped flag uses RUNNING. Keep repeated
  positions and zero speed in the fixture.
- No production change, port access, firmware build, remote CI,
  qualification credit or change to the six Pending states.
