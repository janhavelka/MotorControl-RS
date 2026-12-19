# 12 Regression, soak and firmware handoff

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md), [02](02_stops.md), [03](03_actions.md), [04](04_homing.md), [05](05_terminals.md), [06](06_position_records.md), [07](07_velocity.md), [08](08_tuning.md), [09](09_persistence.md), [10](10_transport.md), [11](11_bus.md). Gate: **G2**.

## Objective and boundaries

Close the ESS campaign against one identified source revision and its
recorded reference images. Deliver a repeatable regression and a concise
firmware integration contract. Do not tag a release or extend the machine
application as part of this assignment.

## Read and audit

Use the stage 01 expected keys, case map, companion and matrix, reports for 02–11,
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
   [settling checks](11_bus.md). Reserve run storage, relay budget, retained
   IDs and trace headroom for restoration. Quantify observer drops and
   resource limits.
3. Before the wired smoke or either workload, prove cleanup offline for
   each selected mix on success, abort and target change. Pin fresh
   before-values per drive. Restore and verify home, velocity, JOG and
   profile words before switching drives, resetting or flashing. Check
   every changed field by segment end. For confirmed defects add a failing
   test and fix the existing runner. Exclude any mix that still cannot
   meet COMMON.

   - K1 checks I/O and state and restores velocity and PT per case. It
     defers `0x0021/5` restoration to session end. Verify exact profile
     readback for every affected member before switching targets. An accepted
     candidate write or start-speed drift can revoke the start-speed relation.
     An unchanged candidate alone does not. Group members cannot supply a
     replacement. Verify requalification after any revocation before reuse.
     Exercise `run_group` with a refused first plan, missing stop evidence,
     a failed member and a valid interrupted plan. Requesting a stop
     cannot prove it happened. In a stop trial, require a checked stop
     and settling on every member before the return move.
   - K2 selection forgets saved profiles. Verify restoration of each changed
     profile, home parameter, auxiliary word and subdivision. Home preparation
     can set auxiliary 7. The subdivision option restores only on clean exit.
     Check `mcu_reset` and `simple_boot` before they discard snapshots.
     Check the [stress guide](../../bench_scenarios.md#stress-tool) and
     verify all three drives pass the interlock before controller resets.
4. Run the [offline workload checks](../../bench_scenarios.md#wired-soak-and-stress-results).
   Verify a nonempty mix and finite positive duration before opening the
   port. Record measured workload time with a monotonic clock. Keep
   preflight, scheduled rests, interruptions and cleanup separate. Check
   actual case counts by type and drive against the plan. Do not count
   skipped cases, such as `simple_boot` without node 1, as completed.

## Bench procedure

Run baseline and quick checks first. Exercise affected families including
stops, partial failures and restoration through the normal API. Check the
staged B08 where supported or name its exclusion. Run representative probe,
read, finite move and stop paths on both frameworks. Run a short
`bench_soak_wired.py --case-id smoke` before K1 and K2. Exclude smoke
and recovery cases from both workloads.

For comparison with [wired 20](../../archive/prompts/ess_wired_bench/20_soak_regression_closeout.md#L184-L194)
use the declared wiring on 1, 2 and 4 and the following workloads.

- K1 uses `bench_soak_wired.py --case-id K1` for at least eight active
  hours in bounded segments. Compare all 14 wired cases with image H,
  including input starts, serial group plans and stops, velocity and PT.
- K2 uses `bench_stress.py` for one hour each with `--mix standard` and
  `--mix extended`. The retained image H summaries (seeds 5001 and 5002)
  show 5 and 12 case types, 504 and 526 completions and 1,295 and 1,117
  peer reads respectively. Both omitted home. Match the mixes with
  `--addresses 1,2,4 --wiring declared --cross-reads --skip home`.
  This reproduces the comparison mix. Report any home-enabled run
  separately. The wired runner now rejects `--case-id K2`. Older versions
  changed the label only.

End the workload at the first anomaly or USB stall, even if communication
recovers. Follow COMMON for immediate stops, incident records and cleanup.
Keep the failure in the campaign result. Do not pool across images.
For each segment verify image and baseline before and after. Log actual mix,
skips, active time, end reason, duty, service gaps, errors, cumulative relay
use and memory. Identify the final restored image.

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

**Acceptance.** Each workload must match the planned mix, duration and
frozen image, with verified restoration, no anomalies and no USB stalls.
Every supported procedure has named software and physical
evidence or a visible qualification gap. Record unresolved causes, excluded
cases, firmware bounds and consumer obligations. No blanket hardware PASS.

**Blockers.** Keep S2 hardware, real switches and loads, electrical and
calibrated measurements and other manufacturers separate. Carry any open
mandatory case as Partial or Blocked.

## Documentation

Publish the final matrix, map, companion table, regression commands, test
images, failures and limits. Update the integration guide, roadmap and
backlog. Return the verified subset to maintenance and archive only
completed work.
