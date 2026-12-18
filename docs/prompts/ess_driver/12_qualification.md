# 12 Regression, soak and firmware handoff

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md), [02](02_stops.md), [03](03_actions.md), [04](04_homing.md), [05](05_terminals.md), [06](06_position_records.md), [07](07_velocity.md), [08](08_tuning.md), [09](09_persistence.md), [10](10_transport.md), [11](11_bus.md). Gate: **G2**.

## Objective and boundaries

Close the ESS campaign against one identified source revision and its
recorded reference images. Deliver a repeatable regression and a concise
firmware integration contract. Do not tag a release or extend the machine
application as part of this assignment.

## Read and audit

Use the stage 01 matrix and reports for 02–11, [verification](../../verification.md),
[hardware bench](../../hardware_bench.md), [handoff](../../fieldcore_handoff.md)
and [1.2.0 scope](../../releases/1.2.0.md). Check each supported operation
against the installed API and current firmware calls.

### Primary evidence to recheck

Compare [wired 20](../../reports/2026-11-26_wired_bench_20_soak_regression_closeout.md),
the [camera soak](../../reports/2026-12-16_camera_campaign_2.md) and
[release regression](../../reports/2026-12-16_release_1.2.0.md). The 8.53 h
and 60 minute runs covered earlier images. B08v replaced staged B08 in
the short release regression. B12 on IDF does not cover the Arduino matrix.

## Files and interfaces

Use `scripts/verify.py`, `coverage_matrix.py`, `bench_records.py`,
`bench_soak_wired.py`, `bench_scenarios.py`, `test/installed_consumer`,
the shared application API and both ESP32-S3 builds. Preserve host-only
S2 checks and independent Lichuan evidence.

## Implement

1. Freeze the source, dependencies, firmware hashes, board configuration,
   drive identity and case list. Identify historical-only cells and missing
   cases before running. Keep a separate expected refusal for each disputed
   operation. Use existing tooling, no second test firmware implementation.
2. Confirm current host clients can consume results, including per-member
   settling. Reserve run storage, relay budget, retained IDs and trace
   headroom for restoration. Quantify observer drops and resource limits.

## Bench procedure

Run baseline and quick checks first. Exercise affected families including
stops, partial failures and restoration through the normal API. Check the
staged B08 where supported or name its exclusion. Run representative probe,
read, finite move and stop paths on both frameworks. Use a short
`bench_soak_wired.py` smoke before K1 mixed soak and K2 regression. Follow
the wired 20 durations and segmentation where applicable. Log actual active
time, duty, service gaps, errors, relay use and memory. Compare baseline at
each ending and explicitly identify the final restored image.

## Error cases and negative tests

Keep a failed run and its diagnostic rerun separate. Include lost responses,
stale state, stop priority, malformed input, trace pressure and inability to
restore. Missing physical evidence cannot be replaced with native results.

## Verify and exit

**Checks.** Run the full local verification and strict matrix, check packages
and the installed consumer. Apply exact-commit CI rules for major changes.
Recheck affected cases after any fix on the resulting image.

**Acceptance.** Every supported procedure has named software and physical
evidence or a visible qualification gap. Record unresolved causes, excluded
cases, firmware bounds and consumer obligations. No blanket hardware PASS.

**Blockers.** Keep S2 hardware, real switches and loads, electrical and
calibrated measurements and other manufacturers separate. Carry any open
mandatory case as Partial or Blocked.

## Documentation

Publish the final matrix, regression commands, test images, failures and
limits. Update the integration guide, roadmap and backlog. Return the
verified subset to maintenance and archive only completed work.
