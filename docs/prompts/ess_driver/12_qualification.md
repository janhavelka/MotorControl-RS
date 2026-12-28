# 12 Regression, soak and firmware handoff

Apply [COMMON.md](COMMON.md). Prerequisites: [01](../../archive/prompts/ess_driver/01_coverage.md), [02](../../archive/prompts/ess_driver/02_stops.md), [03](../../archive/prompts/ess_driver/03_actions.md), [04](../../archive/prompts/ess_driver/04_homing.md), [05](05_terminals.md), [06](06_position_records.md), [07](07_velocity.md), [08](08_tuning.md), [09](09_persistence.md), [10](10_transport.md), [11](11_bus.md), [13](../../archive/prompts/ess_driver/13_position_readiness.md), [14](../../archive/prompts/ess_driver/14_group_readiness.md), [15](../../archive/prompts/ess_driver/15_target_pair.md), [16](../../archive/prompts/ess_driver/16_pt_restoration.md), [17](../../archive/prompts/ess_driver/17_endurance_cleanup.md), [18](../../archive/prompts/ess_driver/18_persistence_evidence.md), [19](19_driver_closeout.md), [20](20_hil_runner.md), [21](21_candidate.md). Gate: **G2**.

## Objective and boundaries

Qualify the frozen candidate through one [HIL runner](../../../scripts/hil.py)
and publish one evidence report with separate fixture and image sections.
This is the only physical assignment. Execute approved cases, collect
observations and grade results. Never implement, build a missing harness,
change thresholds, edit firmware or repair code during this assignment.
Stop affected cases on a defect. Preserve failures, return fixes to G0
and require a new verified candidate before any diagnostic rerun.
Do not publish a release or tag.

## Read and audit

Read [21's handoff](21_candidate.md), the [qualification contract](COMMON.md#gates-and-live-work),
the [bench guide](../../hardware_bench.md), [prior results](README.md#status)
and the [coverage inventory](../../ess_api_cli_coverage.md). Keep all
physical exclusions and earlier failures. Verify software and firmware
identity separately from actual fixture and drive identity.

### Primary evidence to recheck

Compare [wired 20](../../reports/2026-11-26_wired_bench_20_soak_regression_closeout.md),
the [camera soak](../../reports/2026-12-16_camera_campaign_2.md) and
[release regression](../../reports/2026-12-16_release_1.2.0.md). The 8.53 h
and 60 minute runs covered earlier images. B08v replaced staged B08 in
the short release regression. B12 on IDF does not cover the Arduino matrix.

## Files and interfaces

Use only the command and frozen plan delivered by [20](20_hil_runner.md)
and [21](21_candidate.md). The component commands below describe runner
contracts, never authorization to invoke live tools separately. Produce
compatible run folders, per-image coverage and a campaign summary.

## Candidate verification

Require all four software stages Complete with independent reviews. Verify
the source, tool, runner, plan, firmware and board configuration against
the candidate. Recheck all G1/G2 limits before every affected action.
Retain all G3 exclusions. If the single runner lacks a route or refuses
a required case, report it and keep the case closed to execution.
Never substitute a direct command.

## Bench procedure

Partition the frozen plan by fixture, image and actual bounds. Within
each fixture use one exclusive owner. Require the live-open record and
all [common gates](COMMON.md#gates-and-live-work). Prove the route back
and independent stop before any change, including between segments.
Preserve first failures, stop on a USB stall or unexpected result,
and verify final settings and cleanup before releasing a fixture.

### ESS cases

Start with baseline, three stop checks and quick regression. Review [15](../../archive/prompts/ess_driver/15_target_pair.md)
against the [02 pair procedure](../../archive/prompts/ess_driver/02_stops.md#bench-procedure) and the
[offline G2 plan](../../ess_pair_writes.md#stage-12-offline-plan-for-g2).
Use the [stage 15 evidence](../../reports/2026-12-27_ess_15.md) to check
the image and result contract. Only
if both directions are admitted and all external starts inhibited,
run its isolated order-0 change and inverse with zero starts, exact
two-word readbacks and verified closure. Exclude the trial if the
route or a prerequisite is missing. Keep fault injection offline.
Do not substitute a five-word stage or claim atomicity.

Exercise affected families including
stops, partial failures and restoration through the normal API. Check the
staged B08 where supported or name its exclusion. Run representative probe,
read, finite move and stop paths on both frameworks.

Use the [case register](README.md#assignments) as specification inputs.
Apply the original identifiers, exact role and image limits, expected
refusals, observations and cleanup for every eligible case in 02–11 and
13–18. Start with identity, non-changing and baseline controls, then
stop and action evidence before bounded motion. Never assume a blocked
case has become admissible. In particular retain H10 refusal, unresolved
minimum rpm and activation of drive 4 word 30, the [three prior L1 trials](05_terminals.md#bench-procedure)
before S4 mode 1, plan-only L9, absolute PT and PV5 refusals, T12 FAIL
and the broadcast NO-GO. Require new per-member qualification after any
revoking operation. Exclude cases without a safe return or stop route.
Never replay the original failed S4 inverse. Keep [wired 19 G1–G4](11_bus.md#bench-procedure)
separate from gate names. Their physical admission requires G2.

### Velocity comparisons

Use the [07](07_velocity.md) selector, signed-input and V1 restore controls.
Require independent evidence for the original word on the selected drive.
Use `velocity-jog-pv` J1/J2/J3n and PV1/PV4 as controls. Retain
[PV3n](../../reports/2026-12-10_wired_bench_21_signed_records.md#phase-d-image-p)
as a negative-speed edge control. Run PV6 alone.
Compare a fresh control with a previous positive or negative limit stop,
an idle limit press, both directions, JOG and speed input as admissible.
Track the first attempted start per drive without automatic repetition.
Use `input-start-single` A11e only with evidence that can distinguish the
switch time, observed position and following error. Bound every run and
check the stop and restored words.

### Workloads

Before K1 and K2 use `bench_soak_wired.py` with `--case-id smoke --cases 1`, one
eligible case named with `--only`, a short explicit `--duration` in
seconds and the case's own stop bounds. Supply the verified port, new
run directory, firmware, commit, image level and cumulative relay totals.
The smoke label alone retains the default 3600 seconds and full mix.
Omit `--recover`. Verify one completed case and cleanup. Exclude smoke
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

### Other profiles

[LC57BK first contact](../lichuan_lc57bk_rs485/12a_first_contact.md),
[LC57BK qualification](../lichuan_lc57bk_rs485/12_qualification_and_release.md)
and [TL57 qualification](../lichuan_tl57_rs485/12_qualification_and_release.md)
are distinct branches in this campaign. Require separate authorization
and exact matching fixtures. Never use the ESS bench. Record NOT RUN
where absent. Apply each execution contract and do not pool profiles.
Treat each first-contact item as an evidence gate for the affected
operation. Do not enable a disputed encoding or unsupported command
during qualification, even after a favorable observation.

## Error cases and negative tests

Keep the original failed run and diagnostic reruns separate. Check
actual response loss, timing ambiguity, interrupted steps, stop outcomes,
observer drops and cleanup. Fault injections stay offline. No retry
after uncertain execution. A failed cleanup fails the session. Preserve
the record and any missing evidence for the operator.

## Verify and exit

**Checks.** Require both record integrity and session PASS for compatible
results. Check stress cleanup separately. Reject zero work, skipped
or truncated mixes and missing samples. Compare measured time, case counts,
member coverage and outcomes against the frozen plan. Repeat stage 01
strict validation of expected keys, case map and companion per image.
Match every observation to procedure, variant, case and step, evidence
level, date, drive, firmware, image and record. Reject inherited credit.

**Acceptance.** Reconcile each G0 delivery against the actual consuming
image and retain the G3 exclusions. A software pass cannot close a
physical check. Each workload must match the planned mix, duration and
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
