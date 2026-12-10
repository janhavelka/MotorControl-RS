# 18 - Application API for console-only operations

Read the [execution contract](../../../prompts/standalone/execution_contract.md), the [audit](../../../prompts/standalone/audit.md),
`examples/probe_cli/ProbeApp.h` and the console dispatch for each route below.

AGENTS requires that console commands call the same public API that upper
firmware can call. `ProbeApp.h` exports stop, release after a failed stop,
moves, position interrupt, parameter reads, driver settings, start speed,
homing auxiliary, home, groups, profile candidates and discovery. Several
console routes that send frames have no exported function. This stage closes
that gap without changing behavior. Run it before [17](17_application_cleanup.md),
so the cleanup works on the final call structure.

## Small blocks

1. **Inventory.** List every console verb that sends a frame or changes
   application state, the internal function it calls and whether `ProbeApp.h`
   exports it. Expected gaps (check, do not assume): enable, ordinary release,
   alarm clear, position clear, serial velocity start, host recovery, typed
   state and identity reads, stated communication and persistence facts,
   explicit save, the home and velocity restore routes, and the input-start
   `arm`, `trigger`, inspect and `disarm` routes. Record the table in the report.
2. **Actions.** Export enable, ordinary release, alarm clear and position clear
   with the existing `copyActionResult` result where the shape is the same.
   Position clear keeps its exact qualification fact.
3. **Velocity and reads.** Export the serial velocity start under the named
   velocity limits, and the typed state and identity reads with
   `copyReadResult`. `read state` stays one FC03 `0x0006/7` request.
4. **Recovery, facts and save.** Export host recovery (never a motor command),
   the stated communication and persistence fact install/revoke (sends
   nothing) and the explicit save. Restore routes return the same restore
   session data as the console.
5. **Input start.** Export arm, trigger, inspect and disarm over the existing
   `InputStartRoute.h` types. This answers the open wired bench 08 decision.
   If the owner declines it before this block starts, record the console route
   as the delivered interface, close the backlog row and skip the block.

Rules for every block:

- The console calls the new function; one admission path, one result owner.
- Same frames, admission order, refusal reasons, protocol-3 fields and console
  output. Write characterization tests of the console output first.
- Call from the `serviceApplication` task; a rejection preserves `operationId`;
  results are copied; `releaseOperation` releases terminal results.
- No automatic retry, no replay of an uncertain write, no new scheduler or
  generic session framework, no experiment flag.
- Doxygen on each export: units, admission, result lifetime, what the result
  does not prove (an acknowledgement is not completion).

## Tests and bench

Native tests per export: success, each refusal reason, output unchanged on
error, console/API parity for one shared case, and both Arduino and native
ESP-IDF builds. Measure object size and stack watermarks when storage or
call depth changes.

Bench (G2, drive 4 unless a case needs another drive): through the console,
which now calls the exports, run enable, a 30 rpm velocity run of 1 s with
`stop normal`, `alarm-clear` with no alarm present, a qualified position
clear, `read state`, `recover`, a fact install and revoke, and one input-start
arm, trigger and disarm of a function 7 record if block 5 ran. A save follows
wired bench COMMON D19 (before-values recorded and restored). End with
`baseline-compare` 573/573 equal and wired bench 01's short regression.

## Acceptance

The inventory table shows every console route calling an export, or a
recorded reason (for example a console-only display verb). Frames, refusals,
fields and results are unchanged; characterization and new tests pass; quick
verification, both firmware builds, `check_repository.py` and exact-commit CI
pass. Update the [console guide](../../../console.md), the
[CLI contract](../../../cli_contract.md), README's application paragraph, the
[backlog](../../../backlog.md) rows for the headless API and the 08 decision, and
CHANGELOG. Report: `docs/reports/DATE_standalone_18_application_api.md`.
