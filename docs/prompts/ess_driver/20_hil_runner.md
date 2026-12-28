# 20 Build and rehearse the HIL runner

Apply [COMMON.md](COMMON.md). Prerequisites: [19](19_driver_closeout.md). Gate: **G0**.

## Objective and boundaries

Finish automation before any physical campaign. Extend the single
[HIL entry point](../../../scripts/hil.py) to plan, validate, execute
and grade admitted cases. Preserve the read-only, offline default.
A tested plan alone does not close this assignment. Execution and
evaluation must work end to end against simulated transports. Keep one
implementation of each operation.

## Read and audit

Require 19's reviewed crosswalk. Read [COMMON](COMMON.md#gates-and-live-work),
the [bench guide](../../hardware_bench.md), [scenario guide](../../bench_scenarios.md),
[coverage map](../../ess_api_cli_coverage.md) and each consuming stage's
bench and failure procedures, including [12](12_qualification.md).

### Primary evidence to recheck

Use [PT return observations](../../reports/2026-12-26_ess_06.md#return-and-cleanup-gates),
[deadline and cleanup cases](../../reports/2026-12-27_offline_followup.md)
and [11's negative controls](../../reports/2026-12-28_ess_11.md).
Preserve the [LC57BK Q1–Q12](../lichuan_lc57bk_rs485/12a_first_contact.md),
[12B](../lichuan_lc57bk_rs485/12_qualification_and_release.md) and
[TL57 items 3–6](../lichuan_tl57_rs485/12_qualification_and_release.md)
as separate fixture scopes.

## Files and interfaces

Use `scripts/bench_scenarios.py`, its dedicated `bench_*.py` helpers,
`bench_multi.py`, `bench_records.py`, `bench_soak_wired.py`,
`bench_stress.py` and the LC57/TL57 console clients. Verify actual
CLI arguments and result schemas. Reuse existing record validation and
`coverage_matrix.py`. Keep one port owner and an independent emergency
stop route. Keep simulation below the normal command and grading logic.

## Implement

1. Expand the offline plan into stable per-profile, image, member, case,
   variant and step IDs, including every exclusion. Consume 19's crosswalk
   and the stage 01 expected set. Reconcile all earlier wired case names.
   Generate a deterministic human and machine plan with exact prerequisites,
   measured bounds, stop routes, ordered setup, inverse, cleanup and
   observation criteria. List unsupported cases and reasons. Unknown or
   missing mandatory routes fail preparation.
2. Connect every admissible route through typed, bounded dispatch. One
   explicit campaign selection must run its eligible steps, grade results
   and preserve skipped and failed steps. Bind a reviewed plan to the
   exact inputs and recompute identity before execution. Refuse default
   live actions, free-form commands from records, mismatched profiles,
   unapproved fixtures and stale state. Require the exclusive open record
   before device access. No automatic replay, convenience reset, guessed
   minimum, generic output override or recovery by reselection.
3. Exercise discovery, baseline and three stop checks before actions.
   Reuse readiness, exact source and end-state tests from 13–18. Implement
   any missing [P4/P6/P7 controls](06_position_records.md#implement),
   H and L trial selection, input/JOG and PV6 failure capture, independent
   stop and per-member refusal logic. Route the [ordinary start word](08_tuning.md#implement)
   through its own checked setter and inverse. Automate separate G1–G4,
   R1 and shared B1 cases with the [11 controls](11_bus.md#bench-procedure).
   Keep wired case names independent of the G0–G3 gate labels.
   Require explicit refusals for plan-only and ambiguous cases. Include
   bounded trials, independent observations and same-drive restoration
   for all admitted terminal, tuning, discovery and communication cases.
4. Integrate both frameworks, segmented K1 and both K2 mixes with separate
   smoke controls. Enforce the complete [workload contract](12_qualification.md#workloads)
   and the original relay totals. Grade measured active time, case counts,
   station coverage, observations, interruption and cleanup independently.
   Preserve image boundaries, first failure and raw evidence. Implement the
   offline stress, reset, contamination and cleanup controls listed in
   [21](21_candidate.md). Exercise the actual nested exits in each runner.
5. Wire distinct LC57BK and TL57 plan, validation, execution and reporting
   adapters where supported. Test them with their own simulated devices.
   Reject the ESS fixture and cross-profile substitutions before port access.
   Require separate fixture and case authorization, retain unresolved native
   questions and model-specific interlocks. Do not invent capabilities.
6. Implement trace capture, result aggregation and one campaign report
   keyed by run, fixture, exact software and original case IDs. Check
   compatible records with `bench_records.py check`, stress cleanup with
   its own verifier and each image's matrix and companion separately.
   Preserve partial evidence on crash or storage exhaustion. A restart
   must re-admit from a verified state and a fresh plan, never repeat a
   pending command. Report actual exclusions and explicit unknowns.

## Bench procedure

None: gate G0. Test complete execution paths on fake devices and injected
clocks with a transport spy that fails on any attempt to open hardware.
The live path must remain locked until a reviewed 21 candidate and
the separately selected 12 campaign meet every applicable gate.

## Error cases and negative tests

Cover an empty selection, omitted required case, duplicate IDs, tampered
plan, incompatible image, stale trial, unexpected start, lost stop,
relay exhaustion, disk pressure, timeout, communication loss and failed
cleanup. Exercise a first failure followed by a clean diagnostic run.
Do not erase a FAIL, count a shortened workload, reuse an old result
or dispatch the next action before confirmed restoration.

## Verify and exit

**Checks.** Run simulated campaign, parser, transcript, inventory, fail-stop,
interruption and report tests. Register tests with CTest and check inventory.
Run COMMON checks and exercise both entry points of each changed consumer.

**Acceptance.** From a clean checkout the same runner handles every planned
case as an implemented route or a tested, evidenced exclusion. Verify
full successful and failed campaigns on synthetic inputs. Hand off a
single documented invocation and its manifest, refusals and exit codes.

**Blockers.** No direct script detours, manual patching or missing grader
may be left for 12. Retain external blockers separately from local work.

## Documentation

Update `hil.py --help`, the bench and verification guides and the dated
report. Publish a reproducible offline replay and a mapping from every
case to its runner, input contract, result and follow-up evidence.
