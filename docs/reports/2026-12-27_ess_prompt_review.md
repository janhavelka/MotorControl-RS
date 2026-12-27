# ESS assignments and evidence review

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

## What to run

In a new selection for `docs/prompts/ess_driver`, use **Choose prompts…**,
clear the preselected entries and select only the six filenames below.
Verify the selection before starting. The next batch ends at 18.
Each assignment needs its own work and independent review. An unresolved
external prerequisite can stop the queue. Inspect the result and continue
only independent work under [COMMON](../prompts/ess_driver/COMMON.md).

| Offline file | Evidence at the preparation base | Required delivery and consumer |
| --- | --- | --- |
| [13_position_readiness.md](../prompts/ess_driver/13_position_readiness.md) | The selected-drive API already accepts a relation. V1 accepts an evidence file. L1 does not. Its reply omitted the failed check. | Check supplied evidence in selected-drive clients and explain refusals. Hand off L1 to 05, V1 controls to 07 and calibration questions to 08. |
| [14_group_readiness.md](../prompts/ess_driver/14_group_readiness.md) | Group moves can name a missing relation. The owner supplies no member witness. A selected-axis install cannot satisfy a group. | Implement declaration-bound evidence on each affected member. Exercise moves, shared position starts and revocation. Feed 16, 17 and 11. |
| [15_target_pair.md](../prompts/ess_driver/15_target_pair.md) | Selective move setup uses the active pair. The existing five-word inverse covers a different window. | Verify an isolated order-0 update and inverse with zero starts, or demonstrate the precise safety blocker. Stage 12 uses the 02 procedure. |
| [16_pt_restoration.md](../prompts/ess_driver/16_pt_restoration.md) | PT return setup can discard the earlier profile. The simulated failures below expose other return and cleanup gaps. | Verify original settings and same-member cleanup on success and abort before 06 and K1. |
| [17_endurance_cleanup.md](../prompts/ess_driver/17_endurance_cleanup.md) | K1 serial plans and K2 position cases gained profile checks. Other workload paths still need proof. | Resolve K1 input starts, K2 home, auxiliary and subdivision handling, and separate USB saturation failures before 12. |
| [18_persistence_evidence.md](../prompts/ess_driver/18_persistence_evidence.md) | The core evaluates supplied restart facts. The owner clears them. The host marker was outside the lease. | Verify the in-lease application procedure and per-field results in simulation. Stage 09 retains the G1 limit. Real power cycles stay deferred. |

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
| 16 | [PT group and regression](../../scripts/bench_pt.py) received a valid start and a failed displacement on 4 (+500 vs +200). `run_group` attempted returns on 1, 2 and 4. `run_regression` attempted a return and the next arm. | Gate the return and subsequent arm on the applicable trial verdict for every member. Keep P9/P10/P9s excluded from live execution. Table trials already check `table_trial_problem`. |
| 16 | P8 with an arm refusal and retained start attempted a return for each stop policy. A short stopped result with a recorded but unavailable stop reply could pass `stop_verdict`. | Verify the stop terminal and expected interruption independently of the final position. A refused start authorizes no return. |
| 16 | [Scenario cleanup](../../scripts/bench_scenarios.py) with unconfirmed stop replies and a synchronized console attempted stops on all three, group clear, layout restoration and a second pass of stops. | Exercise `_pt`, `_stop_restore` and `_finish` together. Track every attempt before dispatch. Preserve selection and block duplicate cleanup. |
| 07 | [PV6](../../scripts/bench_velocity.py) with a failed observation after trigger and an uncertain group stop reached [settle_stopped](../../scripts/bench_input_starts.py). Missing or moving feedback led to a second group stop. Outer cleanup reached unicast stops. With a simulated X0 difference, layout restoration attempted writes on all three. | Retain per-member stop outcomes through exceptions and cleanup. Test with idle, moving and unreadable feedback. Require no automatic replay or inverse on uncertainty. Resolve before live PV6. |
| 17 | [USB saturation](../../scripts/bench_stress.py) with a missing embedded stop reply and terminal issued another fast stop when RUNNING remained set. With RUNNING clear it returned normally with missing evidence. | Track the embedded request before dispatch. Check the terminal, repeated standstill, cleanup and nonzero failure exit. Keep emergency stop ownership explicit. |

These simulations do not establish drive execution or explain the
physical PV6 missed starts. Reproduce the original cases on the current
code and preserve the first failure if cleanup succeeds.

The recheck at `980fdef` extended the controls in
[16](../prompts/ess_driver/16_pt_restoration.md) and
[17](../prompts/ess_driver/17_endurance_cleanup.md).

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
  facts. This is a coverage requirement. Transfer of a valid qualification
  between drives was never demonstrated.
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
