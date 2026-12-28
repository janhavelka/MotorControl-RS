# 12 — Qualify the exact TL57 scope and close implementation handoffs

Use these cases within the [RS campaign](../ess_driver/12_qualification.md#other-profiles)
under the [execution contract](execution_contract.md). Audit all stage handoffs,
code, callers, tests and outstanding TL-D issues in [19–21](../ess_driver/README.md#where-to-start)
and complete automation and offline verification before candidate selection.

Items 1 and 2 closed on 14 December 2026 under owner decision D23.
The [software review](../../reports/2026-12-14_tl57_12_software_closeout.md)
covers the API, console, guards and tests. The [handoff](progress.md)
records passing CI for `75dbda1`. Recheck the exact commit, packaging and
both framework consumers after any software change.

Items 3–6 remain open. No TL57 fixture has been identified. Do not send
TL57 commands to the COM13 ESS bench.

3. Identify an actual authorized TL57 fixture, exact nameplate/options/firmware,
   serial tuple, I/O assignments, free-shaft/load state and stop/restoration contract.
   If unavailable, finish the software audit and record physical work as NOT RUN;
   never send TL57 commands to the recorded ESS bench by assumption.
4. Start with non-changing reads, then bounded explicit actions and small finite
   positive/negative position moves after prerequisites are established. Verify
   scale/reference and fresh completion evidence; retain raw traffic and settings.
   Run a short existing-function regression for every new image on the board.
5. Separate switched homing, output/brake loads, controlled restart/persistence,
   electrical timing, independent shaft measurements and broader stress into their
   actual fixture gates. Do not substitute unattended unbounded velocity or moving
   link-loss tests. A long soak requires its own authorized scope.
6. Preserve failures and competing-cause diagnostics. Return defects
   to G0 and require a new verified candidate and admission before
   rerunning the original scenario and regression. Leave an unknown cause
   open with the missing measurement named. Never hide it with retries.

Publish a dated report and updated scope/backlog/roadmap: exact images/commits,
models, operations, limits, passes, failures, unrun checks and remaining issues.
Archive only completed prompt work. Release publication and FieldCore integration
remain subject to their existing workflows and separately authorized scope; no
automatic tag, release, broad family support or hardware-complete claim follows.

Review the fixture questions in the reference under their actual fixture gates;
they are not a blanket admission checklist for unrelated operations. Record
native status evidence separately from checked target arrival. Confirm shared
helpers and per-stage API/CLI routes were implemented before duplicate contexts
grew; closeout must not defer the first integration seam to this stage.
