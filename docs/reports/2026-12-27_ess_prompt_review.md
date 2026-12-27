# ESS assignments and evidence review

27 December 2026. Preparation started at `ceece1cf0a52934980c3f6a8b66512b786b50af0`
on synchronized `main`. This is the handoff for the [active ESS set](../prompts/ess_driver/README.md).
The [standalone lead prompt](../prompts/prepare_ess_driver.md) describes how
to repeat preparation. This review changed assignments and their validation.
It did not implement the assigned motor or harness changes. No port, flash,
runner session, live record or historical verdict was changed.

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
05 separately with a fresh baseline and stop checks before live work.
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

The prompt checker, all 11 prompt regression tests, repository checks
and whitespace checks passed. Independent review checked links and
anchors and found three stale test ranges in 05 and 07. The corrected
ranges point to the trigger, limit and mixed-layout assertions.
Quick verification passed all 17 steps, including 179 registered tests,
three source consumer tests, three installed consumer tests and both
codec symbol checks. The verification workflow was manually disabled.
No remote CI, firmware builds or bench runs were performed for this
preparation.
