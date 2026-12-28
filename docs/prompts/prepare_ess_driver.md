# Prepare the ESS driver assignments for execution

Use this as one standalone prompt for the lead in a fresh chat outside
AgentCore. Work in MotorControl-RS. Reconcile the current findings,
write missing prompts, correct existing ones and deliver a checked,
committed handoff. Finish the preparation in this session. Keep the
runner paused. Do not start the assignments, open a port, change a live
record, flash firmware or dispatch a hardware campaign.

## Establish the starting point

1. Follow [AGENTS.md](../../AGENTS.md) outside AgentCore. Fetch, compare
   the branch and upstream, record the base and inspect pending edits.
   Preserve unrelated work and keep this prompt outside the numbered set.
   Verify that no running or quota-waiting session owns the checkout
   before editing. AgentCore stages all changes even on cancellation.
   A paused schedule with a released checkout is sufficient. If ownership
   is unclear, continue read-only review. Reconcile unfinished work from
   Git and dated records before changing its assignment.
2. Read the [index](ess_driver/README.md), [manifest](ess_driver/SEQUENCE.json),
   [contract](ess_driver/COMMON.md), [backlog](../backlog.md),
   [roadmap](../roadmap.md), [bench state](../hardware_bench.md),
   [verification guide](../verification.md) and current workflow.
   Read the [preparation record](../reports/2026-12-27_ess_prompt_review.md),
   [audit integration](../reports/2026-12-27_audit_integration.md),
   [follow-up](../reports/2026-12-27_offline_followup.md) and later
   reports. Recheck what has changed since each record. Never use an
   old bench result as a present interlock.
3. Inspect the active assignments, actual callers, core, both firmware
   frontends, Python tools, tests, coverage map and CTest registration.
   Compare the relevant current FieldCore-node code read-only and record
   its revision. Check original vendor pages for disputed facts. Keep
   inaccessible measurements and documents explicit. Do not guess.

## Audit the claims before adding work

Use as many independent agents as available for separate areas. Assign
one writer per file. Use separate read-only auditors who did not write
the items they review. Reuse freed slots for later reviews. The lead
adjudicates findings and owns integration, shared Git and verification.

For each claim link its source, affected caller or test, observable
failure or missing evidence, and present disposition. Distinguish an
open software defect, a missing test, an implemented fix due for
regression, an intentional refusal, a missing measurement and a false
or overstated claim. Preserve contrary evidence. Require source or a
reproducible check for each correction. Assign one primary owner and
name each consuming stage. Keep earlier failures and reports intact.

Check at least the following areas, using the current assignment IDs.

| Area | What to reconcile |
| --- | --- |
| 01–03 | Coverage, deadlines, cancellation, stop evidence, completion and the limits of the active pair route |
| 13–14 | Selected and group readiness, L1 diagnosis, source, binding, freshness and revocation of independent speed evidence |
| 15–16 | Two-word update and inverse without a start, PT snapshots, return, abort and same-drive verification |
| 17–18 | K1 and K2 cleanup, controller resets, USB saturation, restart evidence and verified saved fields |
| 04–08 | Homing, limits, PT and PV variants, trigger and feedback ambiguity, ordinary and shared start speeds, tuning exclusions |
| 09–11 | Communication and persistence, transport faults, discovery and per-member evidence |
| 19–21 | Resolve software gaps across profiles, implement and rehearse the campaign runner and verify frozen images |
| 12 | Run the approved physical cases, grade workloads, record gaps and hand off evidence |

## Repair the execution plan

- Keep one [ESS set](ess_driver/README.md). Preserve stable IDs,
  archived evidence, case names, dated outcomes and current ownership
  of ledger gaps. Reuse a suitable assignment where possible. Add a
  focused prompt when the issue needs its own implementation, review
  or dependency. Do not duplicate the six offline assignments if they
  already exist. Repeating this preparation without new findings
  should leave the same work and order.
- Write the actual files. For every changed assignment identify its
  caller, source paths, existing behavior, acceptance test, failure and
  abort paths, required evidence, exclusions and next owner. Require
  implementation where the contract permits it. A design or an
  untested refusal does not close required software. Name the specific
  missing input for a blocked feature and continue independent work.
- Keep this preparation and 13–18 strictly offline. G1 and G2 also
  require local checks. Preserve their interlocks and deferred G3
  cases. Never lower a motion threshold, substitute a guessed speed,
  retry an uncertain write or treat restored settings as proof of
  readiness. Keep active changes in the normal API and reference owner.
  Leave product policy and hardware decisions with their owners.
- Reconcile the manifest, preambles, README tables, COMMON, index,
  backlog, roadmap and verification guide. Keep the manifest in execution
  order. Dependencies must appear earlier even when IDs are larger.
  Schedule only 07, 19, 20 and 21 at G0. Keep all implementation,
  offline tests and runner work there. Keep 12 separately selected
  and last with all other IDs as direct prerequisites. Preserve
  [archived sources](../archive/prompts/ess_driver/README.md), flags
  and dated prerequisites, including in-place case specifications.
  Keep historical blockers distinct from completed work. Do not reset
  progress or mark a stage complete for writing its instructions.
- Repair validator and test assumptions where the intended graph changes.
  Preserve checks against missing, duplicate, self and later dependencies,
  stale titles, bad gates, archive misuse and missing handoffs.
  Do not weaken existing acceptance checks. Keep runner configuration,
  unrelated profiles and CI triggers unchanged.

## Review, verify and deliver

Have independent auditors challenge the revised plan against code and
evidence. Review whether a fresh executor can find the first eligible
file, tell a prior correction from pending work, stop on a real blocker
and resume independent cases. Resolve findings, rerun affected checks
and record rejected claims with reasons.

Run these checks from the repository root.

```text
python scripts/check_promptset.py docs/prompts/ess_driver
python test/promptset_check_test.py
python scripts/check_repository.py
git diff --check
```

Check new links and anchors. Where the local AgentCore source is
available, use its read-only set loader to compare the active file order
with the manifest after archive filtering. Do not launch the extension.
For tooling changes run quick verification and the applicable repository
checks. Follow the current CI policy. Record unavailable checks honestly.

Keep the findings, decisions, checks and handoff in one dated report
under `docs/reports/`. Update the same record for the same preparation.
Link it from the index. Commit and push only your changes after checks,
then verify the exact upstream revision. State the prompt folder,
first eligible filename, offline stopping point, remaining dependencies,
blocked or deferred cases and the conditions for the first live run.
Report any unfinished verification. Leave execution to a separate run.
