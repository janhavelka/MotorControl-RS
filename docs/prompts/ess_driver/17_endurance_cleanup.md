# 17 Verify cleanup for endurance workloads

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md), [13](13_position_readiness.md), [14](14_group_readiness.md), [16](16_pt_restoration.md). Gate: **G0**.

## Objective and boundaries

Fix the wired 20 runners so a case cannot count as completed while
its drive still has unverified changes. Prove what survives an abort,
selection change, lost reply or controller reset. Keep workload policy
in the existing host tools. [12](12_qualification.md) owns the smoke
run, physical campaigns and final qualification.

## Read and audit

Read [wired soak and stress](../../bench_scenarios.md#wired-soak-and-stress-results),
[stress options](../../bench_scenarios.md#stress-tool), [homing](../../ess_homing.md)
and [bench I/O](../../bench_io.md). Trace the original source for each
inverse, including setup before the first case. Compare RodTester stop
evidence read-only. Keep repeated position and zero speed checks in the
fixture even when RUNNING is clear.

### Primary evidence to recheck

Repeat the [USB stop and PT reproductions](../../reports/2026-12-27_ess_prompt_review.md#offline-cleanup-reproductions)
with the current code. Use 16's corrected PT path for K1.

Verify the [multi-drive fixes](../../reports/2026-12-27_offline_followup.md#multiple-drives)
and [stress changes](../../reports/2026-12-27_offline_followup.md#stress-selection-and-resets)
before adding work. At the audit base, serial group plans already
pin member profiles. R1 checks its later snapshot separately. The
stress loop checks successful position cases before counting them.
Keep those regressions. Reproduce remaining failures with simulated
traffic. The [S4 recovery](../../reports/2026-12-27_offline_followup.md#bench-recovery)
shows why the first home read matters.

## Files and interfaces

Trace `Soak.run_start`, `run_group`, `restore_case`, `loop` and
`finish_soak` in [bench_soak_wired.py](../../../scripts/bench_soak_wired.py).
Check `bench_input_starts.py`, `bench_multi.py`, `bench_pt.py`,
`bench_velocity.py`, `bench_records.py` and `bench_scenarios.py` for
selection and cleanup side effects. Trace `Run.select`,
`prepare_auxiliary`, `case_home`, `finish_profile`, `saturate`,
`safety_stop`, `loop` and `main` in [bench_stress.py](../../../scripts/bench_stress.py).
Check `ParameterWriteApp.h`, `MotionProfileApp.h` and the checked
reply parsers in `bench_probe.py`.

## Implement

1. For each enabled case trace every write, including preparatory
   changes, intermediate returns and abort paths. Reproduce gaps before
   editing. Pin the verified original per device, source read, binding
   and serial generation. Require a supported inverse and sufficient
   evidence and stop budget before changing anything.
2. K1 input starts and interruptions. Trace A1, A2, A7, B1, B2 and I1
   through their actual changes. Verify each profile, mode and I/O layout.
   The I/O and stopped-state checks in `restore_case` cannot alone verify
   staged profile words. Reuse existing protections for interrupt,
   velocity, serial group and PT cases. Require verified restoration
   on each affected member before losing its source, switching away
   or crediting the case. Verify group readiness again after staging.
   Remove any guidance to reset the controller to regain readiness.
   Refuse an unsupported mix before writes. Do not silently drop cases.
3. Stress homing. Selection can prepare auxiliary 7 before a home is
   drawn. Pin the first checked home parameters and auxiliary word
   before any change. Account for all six words at `0x0031/6` and the
   separate auxiliary setting. Restore known changes through the proper
   routes and verify both independently. Cover interrupted homes,
   repeated selections, an evicted later read and reset boundaries.
   A mix excluding home must leave those fields alone.
4. Subdivision. Preserve the single-drive restriction. Bind the original
   value to a checked configuration read. Validate requested restoration
   against it before TX. Verify clean exit and safe abort handling,
   including interruption before the loop starts. Check readback and
   recomputed motion bounds. Preserve the three-drive reset interlock.
   No reset, selection or recovery move may discard an unresolved change.
5. USB saturation. Test the separate idle and moving phases through
   `main`. In `Run.saturate`, one unanswered idle request with no
   corresponding discard can still reach `start_move`. Before preparing
   a move, require complete idle accounting with valid counters. Test
   unexplained loss, unavailable counters and a clean control. On
   failure retain the idle record and unanswered IDs, exit unsuccessfully
   and assert zero motion requests in `test/bench_stress_test.py`.
   Retain admission, stop ID, terminal and settling evidence
   even under reply loss. Verify original profile restoration after a
   settled, known change. A missing stop terminal, unexplained loss
   or unverified cleanup must remain visible in the result and exit
   status. Inspect the stop embedded in `flood`. Track its attempt
   before the first possible stop byte. Simulate a lost reply and a
   later RUNNING sample. Neither `saturate` nor `safety_stop` may
   silently duplicate that stop. Require a nonzero exit on unverified
   cleanup. Keep saturation separate from K2.
6. On every exit stop unexpected motion immediately, record attempts
   before dispatch and reconcile each affected member. Prevent duplicate
   stops or inverses from nested handlers. Keep the independent emergency
   stop path. On uncertainty retain selection, original values and the
   unresolved operation. Block automatic restoration, replay and further
   cases. For confirmed changes verify each permitted inverse with
   checked replies and a separate read before releasing its source.
   Preserve the first failure even after successful cleanup.

## Bench procedure

None: gate G0.

Use fake consoles and retained logs. Exercise K1's 14 cases and the
standard and extended K2 comparison mixes with declared wiring,
addresses 1, 2 and 4, cross-reads and `--skip home`. Keep home-enabled,
subdivision and saturation controls separate. No live runner or reset.

## Error cases and negative tests

Inject a failed member, wrong binding, stale stop, drift after a stopped
sample, revoked speed evidence, lost admission, failed inverse, wrong
readback, USB stall, evidence or relay exhaustion, exception and
keyboard interruption. Cover stops before and after transmission.
Check actual command order, exact counts, output shutdown, retained
pins and absence of unsafe reselection. Exercise clean budget exit
between cases and failure inside a case separately.

## Verify and exit

**Checks.** Run `bench_soak_wired`, `bench_stress`, `bench_input_starts`,
`bench_multi`, `bench_pt`, `bench_velocity`, `bench_records` and
`bench_scenarios` tests and applicable native owner suites. Apply COMMON.

**Acceptance.** Deliver working changes and end-to-end offline tests.
Each credited case has per-drive restoration evidence. Verify case
counts, failed segment status and summary contents. Reject incomplete
or incompatible plans explicitly. A successful short simulation earns
no endurance credit.

**Blockers.** Record any case without a supported restoration path and
test its exclusion. Keep incomplete software work Partial or Blocked.
Missing physical speed evidence cannot be replaced with a guessed value.

## Documentation

Update the workload guide and evidence formats. Give 12 a list of
admissible mixes, tested exits, unresolved changes and required live
checks. Keep historical image H results separate.
