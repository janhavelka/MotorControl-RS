# 16 Restore stored position trials on the original drive

Apply [COMMON.md](../../../prompts/ess_driver/COMMON.md). Prerequisites: [01](01_coverage.md), [13](13_position_readiness.md), [14](14_group_readiness.md). Gate: **G0**.

## Objective and boundaries

Fix setup, serial returns and cleanup for the [PT runner](../../../../scripts/bench_pt.py).
Prove each restoration before losing its source or starting another trial.
Keep fixture policy in Python. Use the ordinary owner for typed requests,
stop priority, snapshot retention and checked results. [06](../../../prompts/ess_driver/06_position_records.md)
owns selection experiments, P4/P6/P7 and physical qualification.

## Read and audit

Read [PT scenarios](../../../bench_scenarios.md#pt-segments-wired-bench-13),
[input starts](../../../ess_input_start.md), [position](../../../ess_position.md)
and [paired values](../../../ess_pair_writes.md). Trace the actual calls that
select, clear a group, read a profile, forget it or release a result.
Check the installed API and RodTester move and stop paths read-only.
Keep the stronger repeated standstill checks required by this fixture.

### Primary evidence to recheck

Turn the [individual PT findings](../../../reports/2026-12-27_ess_prompt_review.md#16-pt-returns-and-cleanup)
into regression tests against the current runner before changing it.
For P9 slot 1 use +400, +200 and +300 on 1, 2 and 4. Inject +500
on 4. The earlier synthetic +200 expectation on 4 used the wrong table.

Reproduce the [return and cleanup gaps](../../../reports/2026-12-26_ess_06.md#return-and-cleanup-gates).
Each of the eight P11 return reads was one increment above its own
target. Preserve both the successful terminal and the feedback. They
do not establish the physical endpoint or the cause of the difference.
The [L1 refusal](../../../reports/2026-12-27_offline_followup.md#why-l1-refused)
shows why restoring profile words cannot certify the next start.

## Files and interfaces

Trace `_pt`, `_stop_restore` and `_finish` in
[`bench_scenarios.py`](../../../../scripts/bench_scenarios.py), `read_group`
and the restoration plan in `bench_records.py`, and the PT calls from
`bench_soak_wired.py`. Check `MotionProfileApp.h`, `ProfileCandidateApp.h`,
`InputStartApp.h`, `GroupApp.h` and their tests. Compare the per-member
pins in [wired 19](../../../reports/2026-12-27_offline_followup.md#multiple-drives).

## Implement

1. Add failing simulations first. Trace a trial through its actual outer
   cleanup. At the audit base, `_pt` compares I/O with the baseline,
   `_motion_ready` forgets the profile before the return, and both case
   and session cleanup can reach `restore_layout`. Distinguish a repeated
   check from a repeated write. Cover partial setup before a case enters
   its inner cleanup.
   Trace `_pt` into `_stop_restore` and `_finish`. Set the selection
   hold before the first change and keep it through failed cleanup.
   Test an unconfirmed first stop with the console still synchronized,
   an interruption and lost framing separately. Compare equal X0 with
   X0 changed from 1 to 12. Require no automatic second stop for that
   member, inverse or reselection by the outer handlers.
2. Before the first change require matching fresh identity, configuration,
   I/O, mode, settings, all affected PT and shared START words and the
   six serial profile words. Keep the original values and receipts by
   address, binding and serial generation. Preserve the first valid
   source through every return. A later read after a change cannot
   replace it. Avoid helpers that forget the active snapshot.
3. Keep `setup_table`'s 16-record readback and `pt_trial`'s selected
   record and endpoint checks. Preserve `run_table`'s existing refusal
   before return on a failed `table_trial_problem`.
   Keep the fresh pre-edge reads, group and idle peer interlocks and
   COMMON timing. Before each serial return require
   a valid trial result, verified standstill, fresh configuration,
   reference, speed evidence and a bounded endpoint. Retain the requested
   start, measured displacement, return terminal, actual endpoint and
   later stable readings separately. Stop the sequence on a mismatch.
   Never issue a corrective move to improve the result.
   Compare `table_trial_problem` with `run_group`, `run_regression`
   and the single-drive stop branch. Test admitted trials with a known
   start position but one failed member, failed G1 verdict or failed
   stop. No return or short-hold arm may follow. For P8 and P10 require
   the expected interruption and verified stop terminal on every
   member. Include a refused arm with a retained start and an
   unavailable stop reply despite apparent rest as a grader test.
   Also supply an admitted stop ID with a failed or uncertain terminal.
   A sent request alone is insufficient.

   Cover `run_held` (P5), `run_deadman` (wired 21 B1) and
   `run_signed` (W0b/W0c). All three can reach `return_to` when
   `pt_trial` returns a member outcome of `transport_error` and cleanup
   returns normally. Test a raised exception separately.
   In `case_verdicts` replace P5's nonempty outcome check with
   evidence of a valid held-trigger observation. Include `no_start`.
   For B1 inject a late fault after
   a valid lapse and a short `finite_stopped` sample. Earlier completion
   evidence must not hide a failed observation. Report observed starts,
   repeats and ambiguity separately.
   Missing or faulted observations cannot pass. Test each failure with
   a known start and with or without continued motion. Verify no return
   or next arm, safe output ordering and retained trial and cleanup
   results. Include a successful control for each route.
4. Give one path responsibility for cleanup across exceptions and
   interruptions. Record each attempt before dispatch. End stimulation
   safely, account for every possible start, stop affected drives
   independently and verify outcomes and repeated idle feedback. Keep
   the required dead-man output and polarity ordering. An unknown
   write or unconfirmed stop blocks automatic restoration and reselection.
   Keep independent emergency stops available. Never replay a stop or
   inverse from an outer handler. A failed trial must never trigger an
   automatic return move.
   Cover `pt_trial` itself. Its path guard and `stop_hook` record a
   stop only after a call returns. Inject a timeout on the first W0b
   guard stop and P8 timed stop, then a failure reading the post-stop
   view in a separate case. Count host calls, console writes and
   simulated drive frames separately. Lost console framing can block
   a second call before it writes. Check one attempt per affected
   member for the same stop obligation through exception handling,
   settling and outer cleanup.
5. On settled, known changes, verify each inverse against the original
   using its own route, acknowledgement, readback and separate checked
   read. Check the complete profile on the same drive before changing
   selection. A five-word restore cannot change `0x0020`. Verify layout,
   mode and record restoration before closing the case. Restore each
   group member under the same rules. Renew references, speed evidence
   and group readiness before reuse. If a sequence cannot preserve its
   sources, refuse it before the first change. Retain the live selection
   and evidence on incomplete cleanup.

## Bench procedure

None: gate G0.

Use simulated terminals and offline plans. Keep P2 historical and P2r
refusal-only. Retain the P9/P10/P9s and multi-drive live exclusions for
06. Show the planned progression from P1/P3 to P11/P3s and P9s/P3s.
Require same-session sentinel evidence. No live credit transfers.

## Error cases and negative tests

Inject a changed sentinel, wrong member, replaced snapshot, stale
qualification, active peer, failed group stop, missing return reference,
lost admission, lost scalar or pair reply, drift after apparent rest,
failed readback and interruption during each member's return or cleanup.
Include a changed profile with successful restoration and a verified
unchanged case with zero inverse writes. Check exact command order and
counts, no further start or selection after uncertainty, and preservation
of the failed case even when cleanup succeeds.

## Verify and exit

**Checks.** Run the registered `bench_pt`, `bench_scenarios`,
`bench_records` and `bench_soak_wired` tests plus applicable native
segment, input-start, group and profile suites. Apply COMMON verification.

**Acceptance.** Deliver working cleanup and regression tests through
the runner. Show success and abort paths on each simulated member of
1, 2 and 4. Every affected field has an original, attempted changes and
a verified final value or explicit uncertainty. Failed cleanup fails
the session. Safe exclusions must have tested pre-write refusals.

**Blockers.** Missing fixture measurements stay with 06. An unresolved
software return or restoration path stays Partial or Blocked under
COMMON. A design or an end-of-session comparison alone cannot close it.

## Documentation

Update the PT guide, plans, restoration evidence and handoff to 06 and
[17](17_endurance_cleanup.md). Record the remaining exclusions, caller,
failure point and required measurement. Preserve older trial verdicts.
