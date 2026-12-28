# How to run an ESS driver assignment

Read [AGENTS.md](../../../AGENTS.md), the [roadmap](../../roadmap.md),
[architecture](../../architecture.md), [public operations](../../README.md),
[bench guide](../../hardware_bench.md), [wiring](../../bench_io.md) and
[verification guide](../../verification.md). Use the [source review](../../reference/16_ess_driver_reaudit.md)
and [transport review](../../reference/15_ess_transport_reaudit.md) to
locate the original pages. Compare the current checkout, callers, tests
and FieldCore-node sources read-only with the recorded evidence. An old
prompt is a case specification. Its priorities and permissions have expired.

## AgentCore work and review

Remote CI is deferred through this prompt set while the verification workflow
is disabled. Record deferred checks and the exact implementation SHA. Preserve
known failures and run all local checks and reviews. Do not request or wait
for disabled jobs or report them as passed. This deferral alone does not
require `CI_PENDING`. At prompt set completion, restore the normal verification
policy and verify the final revision.

Follow the [handoff](README.md#agentcore-handoff). Work only on the
selected assignment in this [sequence](SEQUENCE.json). Use the filename
and stable manifest ID. The runner displays a separate list position. Check the
[status table](README.md#status) and read each prerequisite's dated
report. Follow the [assignment links](README.md#assignments) to archived
prerequisites. A dated Complete or Blocked result supplies historical
context. Carry all exclusions forward. For the new queue require Complete
and reviewed software dependencies. Finish independent work within the
assignment when external facts prevent a particular trial.

AgentCore owns Git on `main`. Use read-only Git, inspect the actual diff
and run the required checks yourself. Keep the row Partial during work.
Before long checks give one cumulative `CHECKPOINT:` line of at most
700 characters with evidence paths, verified scopes and outstanding work.
Keep the dated report current. After interruption check the saved base,
later edits, evidence and bench state before continuing. A checkpoint
cannot establish safe device state.

Review in a fresh session against the original base. Verify the callers,
failure cases and evidence. At G0 fix confirmed defects and repeat
affected checks. At 12 review the recorded run and its grading offline,
retain failures and refer fixes to G0. Review never repeats live steps.
Link the dated report from the row. End the review with one line.

- `RESULT: INCOMPLETE: <reason>` keeps the row Partial for remaining
  local work or failed checks.
- `RESULT: BLOCKED: <missing input>` stops the queue with a local commit.
  Record the external blocker, evidence and exact resume condition. Mark
  the row Blocked. Reopen it as Partial when the input is available.
- `RESULT: CI_PENDING` applies when only required post-push CI remains.
  Keep the row Partial. The lead verifies the exact pushed SHA and all
  required jobs before choosing **Record CI pass**, then records the
  revision, run link and final disposition in the repository. That button
  changes only local AgentCore state. Use **Review fixes** for failures.
- `RESULT: COMPLETE` requires all acceptance checks and a Complete row.

After a blocker the lead reconciles the local commit under the
[handoff](README.md#agentcore-handoff) before selecting later
independent work. A blocked prerequisite earns no success credit.

### Offline implementation and later qualification

The automatic queue is **07 → 19 → 20 → 21**. Keep the software work
and review at G0, including every local fix, simulated negative case,
runner adapter and grader needed by the retained procedures. Treat old
implementation sections as requirements for that queue. Historical
bench instructions never authorize hardware in an offline assignment.

Select **12** separately after the candidate passes 21. It is the only
physical assignment. Run and grade the frozen plan by fixture and image.
Require separate authorization and matching equipment for each Lichuan
profile. The existing ESS authorization does not cover either profile.
If a prerequisite, runner path or diagnostic is missing, keep the case
closed and send the gap back to G0.

Stages 13–18 completed at G0. Recheck their software and negative
tests on the consuming revision. During offline checks use labelled
simulated inputs. Do not open a port or run a command that defaults
to live execution. A passing software stage does not close a physical
case. Record the first consuming stage, tested
revision, eligible cases, required evidence and remaining exclusions.
Use the [preparation findings](../../reports/2026-12-27_ess_prompt_review.md)
for the simulated failures and positive controls. Reproduce each on the
current code before assigning a cause.
Read the [audit follow-up](../../reports/2026-12-27_offline_followup.md)
for the separation between restored words and renewed readiness.

When a required local implementation is still missing, keep it Partial.
Where a prompt permits a blocked route, show the refusal with a failing
or negative case and identify the specific external fact needed. A
missing measurement alone must not block unrelated software work.
Keep the independent review separate from the author. Resolve disputed
claims against source and retained evidence before assigning credit.

## Scope and evidence

- The installed library owns checked frames, units, typed drive requests,
  bounded protocol steps and evidence. Keep it independent of the UART, OS,
  clocks, heap, logging, bus scheduling and recovery policy. Preserve the
  package and public names.
- Arduino and ESP-IDF examples demonstrate a bus owner and exercise the same
  operations as ordinary C++ callers. Keep the console thin. Use the Python
  harness for fixture sequencing, measurements, controlled failure injection
  and restoration. Debug traffic is a bounded passive copy. Do not fork
  motor behavior or require debug mode to issue an ordinary command.
- FieldCore and MachineCore own production adapters, scheduling, interlocks,
  machine coordinates, trajectory planning, job logic, automatic recovery,
  application storage and product qualification. Leave both repositories
  unchanged. Record the information their callers need.
- Start with a concrete missing procedure, defect or evidence question.
  Reuse the production path. If it cannot express the supported operation,
  identify its caller, add a failing test, and make the smallest typed
  correction. Refuse unsupported requests before TX. No raw workaround,
  new experimental write window, hidden retry, alarm masking or relaxed
  threshold to obtain a pass. Recheck ambiguous tables in the actual ESS
  PDF. Preserve original bytes, failed trials, and all historical reports.
- Separate a valid frame, echo, readback, drive-reported effect, controller
  observation and independent physical effect. A stopped shaft, an origin
  and a persisted setting each require their own evidence. Report unknown
  execution after an uncertain write. Never replay it automatically.
  Cancellation, release, loss of a link and elapsed time do not prove a stop.

## Gates and live work

G0 runs offline. G1 allows checked reads and explicitly planned non-motion
settings or output cases. G2 allows bounded motion. G3 cases need hands-on
work, changed hardware or unavailable measurement. List them as deferred
under the 11 December direction. Do not plan physical changes or wait for
them. No power control is available. If activation or safe restoration
requires a restart, keep that write deferred. The November authorization
and December D19 apply to the existing fixture. The archived unattended
queue and absence rules have expired. See the [decision record](../../archive/prompts/ess_wired_bench/README.md#decisions).

Before opening the port, create `build/bench/live-open.md` exclusively.
Record the plan, known state, bounds, evidence folder, stop and restore
routes there. Allow time for cleanup. If the record already exists or a
session was interrupted, suspend live work until actual state is reconciled.
Never resume a pending write. Do not bypass an access denial or interlock.
Retain the record in the unique run folder after verified cleanup and
port close or documented denial before device access. Otherwise leave it
in place, report the uncertainty to the owner and continue only offline.
Keep these local records out of Git and preserve them across build cleanup.

1. One process owns COM13. Confirm USB `303A:1001`, serial `3C:0F:02:CD:6B:98`,
   board, image, protocol, effective settings and drive identities before
   proceeding. Only the three free-shaft ESS23-RS20 drives at 1, 2 and 4,
   shared 24 V, normally 115200 8N1, belong to this bench. Check the
   [baseline](../../reports/wired_bench_baseline.json) with fresh reads.
   Investigate drift before writing. Never use this bench for Lichuan.
2. Before any flash or controller reset, check all three for RUNNING clear,
   zero speed, no alarm and no input function 7–17 assigned. Use the
   [before-flash check](../../../scripts/bench_records.py#L1035-L1071).
   It requires three readable drives. The separate D19 flash exception
   for one silent drive requires a recorded check in this session meeting
   those conditions and no subsequent write reaching it. Otherwise do not
   flash. Record commit and image SHA-256.
3. For each run record exact commands, drive and terminal mapping, every
   intended write and its prior value, travel/speed/time bounds, end condition,
   abort criteria, independent stop and restoration commands, and expected
   evidence before TX. Start with a read-only check and verify stop readiness
   before motion. Use fresh per-drive snapshots from each restore route.
   Pin the source read for exact restores. Restore and verify every changed
   home, velocity, JOG and profile word on the same drive before changing
   selection, resetting or flashing. Test this offline first, including
   aborts, group members and any return moves the harness issues. A later
   snapshot of a changed profile cannot replace the original. If the route
   cannot do this, exclude the affected cases and return any defect
   to G0. For communication or
   persistent changes prove the route back first, including the saved state.
4. X0–X3 are shared in order across all three drives by `mosfet1`, `relay2`,
   `relay1`, `mosfet2`. Only drive 4 Y0 reaches `aux1`, inverted. Check
   assignment, polarity, state and pending work on **all** members and
   non-members just before ON. Keep the D14 ordering and freshness checks,
   trigger rereads, output interlock and pulse bounds. Do not bypass an
   overlap refusal. Never leave X3 assigned 11 between home-start trials.
   Count relay operations and retain the wired soak budget of 10,000 per relay.
5. On unexpected motion use the prepared independent stop immediately,
   retain in-flight data and verify standstill on every affected drive.
   If unconfirmed, end live work and tell the owner. For other anomalies
   preserve raw TX/RX, timing bounds, gaps, errors, memory and settings.
   Reproduce deliberately only from verified state with bounded diagnostics
   that distinguish causes. At most three explicit recovery attempts per
   scenario. The same error twice ends it. Keep unresolved failures and the
   missing measurement visible. For confirmed defects return to G0, add
   a regression, correct the cause and repeat the candidate checks. Only
   after a new freeze and admission rerun the original case and a short
   baseline in 12, retaining all prior failures.
6. End with outputs off, verified stopped and alarm-free drives, original
   enable state, addresses, serial settings and checked per-field restoration.
   Record RAM and saved differences, unknowns, reasons and required owner
   action if any. Close the port. A failed cleanup fails the session.

## Commands and delivery

Run `python scripts/hil.py --plan` offline to review pending stages,
registered components and fixture branches. Verify the inventory with
`python scripts/hil.py --check`. Stage 20 must complete and rehearse
the execution path. Use only its reviewed entry point for 12. Follow
the [scenario guide](../../bench_scenarios.md) for image level, drive,
arguments and headroom. Dedicated tools may go live immediately.
Copy retained results before releasing their IDs.
Keep one unique `build/bench/YYYY-MM-DD_wbNN_slug` folder per run, with
original wired IDs, JSONL, image, baseline, traces and results. Run
`python scripts/bench_records.py check FOLDER` for compatible records.
Report polling intervals and clock limits. Camera and filtered edges have
finite resolution. Never infer synchronized motion from host send times.

For a new or changed installed library procedure, use the existing
[consumer](../../../test/installed_consumer/main.cpp) to show a terminal
success and a relevant failure through public headers. Supply time and
matching replies, check both the event status and retained outcome, and
verify no replay after uncertain writes. Quick verification runs the
staged-source and installed clients under C++11 and C++17. Keep variant
tests in the native suites. Test application-only exports, result copying
and release in the owner. Keep example headers out of package clients.

Run focused tests, `python scripts/check_promptset.py`,
`python test/promptset_check_test.py` and
`python scripts/check_repository.py`. For implementation changes run
`python scripts/verify.py --mode quick` and relevant firmware checks under
[verification](../../verification.md). Check `git diff --check` and follow
the exact-commit CI rules in AGENTS. No tag or release by default.

Write a dated report under `docs/reports/` for each assignment. Update the
[status table](README.md#status), guides, coverage, backlog and roadmap.
For every follow-up stage, update the [stage 01 map and companion](../../archive/prompts/ess_driver/01_coverage.md)
for affected variants and repeat joint validation against the expected
keys. If those checks are still blocked, preserve individual records for
reconciliation and withhold aggregate credit. Record new evidence
against the exact step and image. Preserve old verdicts and explain changes.
Separate software status from PASS, FAIL, NOT RUN, BLOCKED or indeterminate
for each evidence level. Name the case, revision, fixture, limits, proof,
missing observation and next owner. A tested refusal earns refusal credit
only. Complete means every required deliverable has passed or received
its explicitly allowed disposition. Keep unmet required work Partial or
Blocked. Continue independent stages without treating an exclusion as success.
