# 21 Verify and freeze the software candidate

Apply [COMMON.md](COMMON.md). Prerequisites: [19](19_driver_closeout.md), [20](20_hil_runner.md). Gate: **G0**.

## Objective and boundaries

Deliver the tested software, runner, immutable campaign inputs and
integration contract before live qualification. Require reviewed G0
passes for 07, 19 and 20. Simulate all expected outcomes. Leave actual
device identity and measured values explicitly unconfirmed until 12.
No hardware session, automatic CI activation, publication or tag.

## Read and audit

Use the stage 01 expected keys, case map, companion and matrix, the
reports for 02–11 and 13–18, including the archived 04 outcome,
[verification](../../verification.md), [hardware bench](../../hardware_bench.md),
[handoff](../../fieldcore_handoff.md) and [1.2.0 scope](../../releases/1.2.0.md).
Recheck the FieldCore pin and calls and MachineCore's design references
read-only. Record both revisions and the minimum installed API needed.

### Primary evidence to recheck

Compare [wired 20](../../reports/2026-11-26_wired_bench_20_soak_regression_closeout.md),
the [camera soak](../../reports/2026-12-16_camera_campaign_2.md) and
[release regression](../../reports/2026-12-16_release_1.2.0.md). The 8.53 h
and 60 minute runs covered earlier images. B08v replaced staged B08 in
the short release regression. B12 on IDF does not cover the Arduino matrix.

## Files and interfaces

Use `scripts/verify.py`, `coverage_matrix.py`, `bench_records.py`,
`bench_soak_wired.py`, `bench_stress.py`, `bench_scenarios.py`, their offline
tests, `test/installed_consumer`, the shared application API and both ESP32-S3
builds. Preserve host-only S2 checks and independent Lichuan evidence.

## Implement

1. Freeze the source, dependencies, firmware hashes, board configuration,
   drive identity, case list, mix and duration. Identify missing cases and
   historical-only cells. Keep a separate expected refusal for each disputed
   operation. Use existing tooling, no second test firmware implementation.
2. Confirm current host clients can consume results, including per-member
   [settling checks](11_bus.md). Rerun the [discovery grading controls](10_transport.md#error-cases-and-negative-tests)
   offline. Do not count an ambiguous identity as a confirmed fixture
   member. Reserve run storage, relay budget, retained
   IDs and trace headroom for restoration. Quantify observer drops and
   resource limits.
3. Use [17](../../archive/prompts/ess_driver/17_endurance_cleanup.md) to admit only proved mixes. Rerun
   its success, abort and target-change regressions on the frozen host
   before smoke. The [earlier corrections](../../reports/2026-12-27_offline_followup.md#multiple-drives)
   cover K1 serial plans and K2 position profiles. Check the additional
   paths separately. Missing cleanup excludes the affected case. A
   reduced mix cannot pass the full workload. If a fix changes the
   frozen inputs, restart qualification for the affected evidence.

   - K1 requires all affected profiles, layouts and records restored
     on the original members before switching. Recheck the return
     gates in 16, confirmed stops and settling on every drive. Verify
     actual member readiness after any stage that revokes it.
   - For `simple_boot` and `mcu_reset`, restore and verify all changes
     before reset. Run the three-drive interlock. Discard old bindings
     and pin fresh checked sources before any post-reset change.
     Require no unresolved change on exit. Check home, auxiliary, subdivision
     and USB saturation separately from the comparison mixes. See the
     [stress guide](../../bench_scenarios.md#stress-tool).
4. Run the [offline workload checks](../../bench_scenarios.md#wired-soak-and-stress-results).
   Verify a nonempty mix and finite positive duration before opening the
   port. Record measured workload time with a monotonic clock. Keep
   preflight, scheduled rests, interruptions and cleanup separate. Check
   actual case counts by type and drive against the plan. Do not count
   skipped cases, such as `simple_boot` without node 1, as completed.

5. Exercise the [campaign runner](../../../scripts/hil.py) against both
   built firmware contracts and each model's simulated route. Include
   all negative controls from 19 and 20. Diff expected, planned and
   graded case sets. Verify ordinary clients need no bench-only API.
   Confirm that the runner fails closed when any mandatory case lacks
   a route or explicit exclusion. Keep simulated observations isolated
   from the physical evidence store.
6. Assemble the final candidate record with source commit, dependency
   pins, host and firmware binaries and hashes, tool versions, board,
   configuration, limits, case IDs, budgets and expected results.
   Separate the immutable software payload from the later evidence
   reports. Verify the record on a clean checkout before handoff.
   Keep the record invalid after any change to code, runner, case
   specification or firmware until the affected checks are repeated.
   Provide the integration contract, working runbook and report
   template before 12. Do not self-attest a future commit or CI result.

## Bench procedure

None: gate G0. Confirm smoke, K1, K2, first contact and abort paths
with recorded or synthetic input. Prepare exact selectors and bounds
before handoff. Do not open a port, flash, move a drive or assign real
qualification credit.

## Error cases and negative tests

Keep a failed run and its diagnostic rerun separate. Include lost responses,
stale state, stop priority, malformed input, trace pressure and inability to
restore. Missing physical evidence cannot be replaced with native results.

Simulate zero cases, case limits, low evidence headroom, relay exhaustion,
interruption, a recovered USB stall, wrong mix or image and failed cleanup.
Test a successful segment and a complete campaign separately. Zero cases
cannot pass. A clean short run cannot earn full-duration credit.
Require both integrity and session PASS from `bench_records.py check` for
compatible records. Check that the runner propagates either failure even
when the case loop returned 0. Check cleanup separately for stress logs.
Neither exit status nor a requested duration proves workload completion.

## Verify and exit

**Checks.** Run full local verification, including package checks. For each
new or changed installed procedure link a terminal success and a relevant failure
in both staged-source and installed-package clients under C++11 and C++17.
Check event status and retained outcome. Verify that the owner copies
results before release. Apply exact-commit CI rules for major changes.
Recheck affected cases after any fix on the resulting image.

Rerun stage 01 strict validation of the map and companion against the
expected keys for each final image. Reject missing companions, unknown
keys, omitted variants, stale or conflicting exclusions and inherited
hardware passes. Match each credited observation to the procedure,
variant, case and step, evidence
level, date, drive, firmware, image and record. Preserve earlier results,
refusals and indeterminate outcomes separately.

**Acceptance.** Independently verify the frozen software, both S3 builds,
the single runner, simulated complete and failed campaigns and the exact
scope for the operator. Every item from the archive and active cases has
an implementation and test or an explicit source-backed refusal and
negative test. No remaining driver work, test construction, ad hoc
configuration edits or grading code is assigned to 12.

**Blockers.** Hardware observations are expected to remain open.
Missing required local tooling, firmware builds, supported routes,
safety checks or simulation results block the freeze. Carry all earlier
physical limits forward without assigning a pass.

## Documentation

Record the frozen candidate and exact commands in the dated report.
Publish the verified software matrix per image, exclusions, source
revisions, replay results and planned physical evidence requirements.
The lead checks the exact pushed revision outside AgentCore.
