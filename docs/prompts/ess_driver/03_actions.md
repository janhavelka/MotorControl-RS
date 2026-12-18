# 03 Enable, release, brake and alarms

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md). Gate: **G2**.

## Objective and boundaries

Identify what enable, release, brake output, alarm clear and explicit stops
actually do. Give callers the measured readiness intervals and unknowns.
Do not implement automatic alarm recovery or machine restart.

## Read and audit

Check function pp. 25–28, 68, 71 and 73–74, hardware pp. 8 and 12,
[actions](../../ess_actions.md), [outputs](../../reports/2026-11-19_wired_bench_06_outputs.md)
and [stop inputs](../../reports/2026-11-19_wired_bench_07_stop_release_inputs.md).

### Primary evidence to recheck

[Wired 16](../../reports/2026-11-19_wired_bench_16_alarms_and_failures.md)
measured alarm 5 silence and the first effective start after alarm clear.
[E1S](../../reports/2026-12-15_existing_bench_leftovers.md) measured
input-started position on drives 2 and 4. A redundant enable differed
from enable after release. These measurements do not cover home or velocity.
The brake signal and RELEASED indication can differ by about 1.3 seconds.

## Files and interfaces

Trace `Actions.cpp`, `ProbeApp.cpp`, `ApplicationOptions::enableWaitMs`,
`bench_outputs.py`, `bench_stop_inputs.py`, `bench_alarms.py` and their tests.
Check the configured-address stop exception D21 against both firmware paths.

## Implement

1. Separate ACK time, first checked RELEASED or enabled state, alarm word,
   brake edge and first observed start. Retain the pre-command state.
2. Compare Y0 function 5 against a restored control configuration. Distinguish
   brake output delay from motor release and the lock delay at `0x0107`.
3. Fill missing home and finite velocity start checks after enable and
   alarm clear. Exercise each with a fresh prerequisite set and a separate
   terminal result. Keep the default 1000 ms wait unless evidence warrants
   a reviewed change. Give measurement images separate identities.

## Bench procedure

On drive 4 recheck O8 with `outputs` and R2a/R2b/R2d/R1s with `stop-inputs`
function 4 as applicable. Include a short release pulse and a bounded held
case, with all other members checked. Compare input versus serial release.
Use known recoverable cases for alarm checks. Verify idle and position
after re-enable before the next case. Leave any reference shift visible.

## Error cases and negative tests

Test ignored starts inside the wait, a clear with no latched alarm, silence
after accepted bytes, a stale address, a failed output and failed stop.
Require explicit completion evidence after any stop, even before first contact.

## Verify and exit

**Checks.** Run the action, stop-path, input-start and alarm harness suites.
Check actual wait and restored image through `version`.

**Acceptance.** Publish a timing table per drive, action and start type with
minimum observed success, ignored cases, uncertainty and applicable guards.

**Blockers.** Y0 measures a signal only. Mechanical brake force, missing
alarm modes and restart-only recovery stay unqualified.

## Documentation

Update the action and I/O guides with the observed distinction between
terminal timing, reported state and physical motion.
