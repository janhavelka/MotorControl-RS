# 03 Enable, release, brake, alarms and position clear

Apply [COMMON.md](../../../prompts/ess_driver/COMMON.md). Prerequisites: [01](01_coverage.md). Gate: **G2**.

## Objective and boundaries

Identify what enable, release, brake output, alarm clear, device position
clear and explicit stops do. Report readiness intervals and unknowns.
Do not implement automatic alarm recovery or machine restart.

## Read and audit

Check function pp. 25–28, 68–69, 71 and 73–74, hardware pp. 8 and 12,
[actions](../../../ess_actions.md), [outputs](../../../reports/2026-11-19_wired_bench_06_outputs.md)
and [stop inputs](../../../reports/2026-11-19_wired_bench_07_stop_release_inputs.md).

### Primary evidence to recheck

[Wired 16](../../../reports/2026-11-19_wired_bench_16_alarms_and_failures.md)
measured alarm 5 silence and the first effective start after alarm clear.
Hardware p. 12 calls for a power cycle for Err5. Preserve the observed serial
clear on drives 2 and 4 and [later on drive 1](../../../reports/2026-12-04_owner_session.md#a2-drive-1).
Keep this result specific to the tested fault and revision.
[E1S](../../../reports/2026-12-15_existing_bench_leftovers.md) measured
the delay from enable ACK to the position input trigger on drives 2 and 4.
A redundant enable differed from enable after release. These measurements
do not cover home or velocity.
The brake signal and RELEASED indication can differ by about 1.3 seconds.

The [November regression](../../../reports/2026-11-16_hil_regression.md)
recorded nonzero counters clearing on drives 1, 2 and 4. In
[standalone 18](../../../reports/2026-12-09_standalone_18_application_api.md)
on image U, `g2` at zero showed no change. The wrong selection was refused.
With drive 4 selected, `g2p_b` recorded 3961 to 0 and qualification revoked.
Keep each trial and image separate.

## Files and interfaces

Trace `Actions.cpp`, `ProbeApp.cpp`, `Axis.cpp`, `PositionStageApp.h`,
`ApplicationOptions::enableWaitMs`, `bench_outputs.py`, `bench_stop_inputs.py`,
`bench_alarms.py` and their tests.
Check the configured-address stop exception D21 against both firmware paths.

## Implement

1. Separate ACK time, first checked RELEASED or enabled state, alarm word,
   brake edge and first observed start. Retain the pre-command state.
   Measure the owner's wait from the first service that sees accepted
   enable or alarm-clear bytes, even if the reply is lost.
2. Compare Y0 function 5 against a restored control configuration. Distinguish
   brake output delay from motor release and the lock delay at `0x0107`.
3. Fill missing home and finite velocity start checks after enable and
   alarm clear. Exercise each with a fresh prerequisite set and a separate
   terminal result. Keep the default 1000 ms wait unless evidence warrants
   a reviewed change. Give measurement images separate identities.
4. Trace qualified position clear through `submitAction` and the console.
   After an ACK for `0x002D = 0x0031`, require a fresh `0x000A/2` read
   with both words zero. Stopped-state admission is owner policy. A
   cleared counter establishes no machine origin.

## Bench procedure

On drive 4 recheck O8 with `outputs` and R2a/R2b/R2d/R1s with `stop-inputs`
function 4 as applicable. Include a short release pulse and a bounded held
case, with all other members checked. Compare input versus serial release.
Use known recoverable cases for alarm checks. Verify idle and position
after re-enable before the next case. Leave any reference shift visible.
For a new position-clear trial, retain the nonzero starting pair, qualification,
write evidence, final pair and resulting reference state.

## Error cases and negative tests

Distinguish a host refusal during the wait from an admitted early start
ignored by the drive on a measurement image. Test a clear with no alarm, silence
after accepted bytes, a stale address, a failed output and failed stop.
Require explicit completion evidence after any stop, even before first contact.
Reuse position-clear tests for both words, lost ACK and revocation. Check
that accepted TX invalidates the reference and dependent host limits,
advances the axis generation without wrap and prevents an old stage from
authorizing a start. Invalidation still applies at [generation exhaustion](../../../axis_contract.md#homing-and-coordinate-changes).
Refresh unrelated prerequisites and test [stored-move admission](../../../../examples/probe_cli/ProbeApp.cpp#L2025-L2034)
before a profile reread can replace the stale evidence. Add a focused
owner regression if this sequence lacks coverage.

## Verify and exit

**Checks.** Run the action, stop-path, input-start and alarm harness suites.
Include `move_app_test.cpp` and `qualification_routes_app_test.cpp`.
Check `enable_wait_ms` through `version` and measure the actual wait from
service and TX timestamps. Verify the restored image against the build
and flash records and SHA-256. The version reply carries no image hash.

**Acceptance.** Publish a timing table per drive, action and start type with
minimum observed success, ignored cases, uncertainty and applicable guards.
Give counter change and invalidation separate verdicts. A lost position-clear ACK
leaves execution unknown and the old reference unusable.

**Blockers.** Y0 measures a signal only. Mechanical brake force, missing
alarm modes and restart-only recovery stay unqualified.

## Documentation

Update the action and I/O guides with the observed distinction between
terminal timing, reported state and physical motion. Check the action
guide's counter-clear evidence and Err5 exception against new trials.
