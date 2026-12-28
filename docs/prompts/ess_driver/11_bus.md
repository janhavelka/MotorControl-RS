# 11 Independent drives on a shared bus

Apply [COMMON.md](COMMON.md). Prerequisites: [01](../../archive/prompts/ess_driver/01_coverage.md), [10](10_transport.md), [13](../../archive/prompts/ess_driver/13_position_readiness.md), [14](../../archive/prompts/ess_driver/14_group_readiness.md). Gate: **G2**.

**Retained case specification.** Preserve this stage's [recorded outcome](README.md#status).
Resolve remaining implementation and offline checks in [19](19_driver_closeout.md)
and [20](20_hil_runner.md). Only [12](12_qualification.md) can select
these physical cases. Do not dispatch this file or repeat a blocked run.

## Objective and boundaries

Qualify independent ESS requests on a shared bus, including per-drive
outcomes when a group is interrupted. Keep coordinated paths, synchronized
motion promises and the product scheduler in consuming firmware.

## Read and audit

Check the [multi-drive findings](../../archive/prompts/ess_multi_drive/broadcast_status.md),
[shared trigger contract](../../ess_input_start.md), [bus owner](../../bus_owner.md)
and [standards review](../../reference/15_ess_transport_reaudit.md).
Keep wired case IDs distinct from old multi-drive stage numbers.

### Primary evidence to recheck

[Wired 19](../../reports/2026-11-23_wired_bench_19_multi_drive_remaining.md)
and [G3 settling](../../reports/2026-12-14_group_stop_settling.md) cover
independent staging and stop observations. In the [camera runs](../../reports/2026-12-16_camera_campaign_2.md)
G1 passed. B1 passed controller timing but failed the drive 4 endpoint
after R2. Keep the [B1p spacing result](../../reports/2026-12-15_existing_bench_leftovers.md#b1p-polling-with-three-members)
indeterminate. [Broadcast acceptance](../../reports/2026-11-13_multi_drive_01_broadcast_acceptance.md)
remains NO-GO. Four of 113 effects were missed, including a stop.

## Files and interfaces

Trace `GroupApp.h`, `GroupCoordinatesApp.h`, `ProbeApp.cpp` member
reconciliation, `InputStartApp.h`, `group_app_test.cpp`,
`input_start_app_test.cpp`, `bench_multi.py` and `bench_input_starts.py`.

## Implement

1. Map every admitted group path to per-address preparation, staging,
   readback, freshness, start, stop and retained outcome. Keep independent
   origins and prevent a stale member from borrowing another's success.
2. Review mixed results after a failed trigger or partial staging. Verify
   whether individual state invalidates a cached member and how a checked
   group refresh re-establishes evidence. Keep late speed distinct from
   position change and stopped state.
3. Review the unresolved first-byte loss and broadcast evidence offline.
   Keep the production refusal and negative tests. Do not add a broadcast
   trial command, synthetic ACK or unverified group stop.
4. Consume the [selected-drive](../../archive/prompts/ess_driver/13_position_readiness.md) and
   [per-member](../../archive/prompts/ess_driver/14_group_readiness.md) results on the tested image.
   Replay the [one revoked member](../../reports/2026-12-27_offline_followup.md#why-l1-refused)
   control offline. Verify one missing fact prevents the first group
   write or pulse. Qualify the actual declaration for a positive control.
   Test expiry, reordering and replacement between setup and start.
   Do not infer eligibility from matching profiles or a selected-axis
   install. Never reset a controller or leave changed words to allow reuse.
   Repeat the changed-start-word control from 14 offline on a simulated
   shared B1 start. Never inject drift on an armed physical drive.
   Return the member checks and stop outcomes to [05](05_terminals.md)
   for its separate, plan-only L9 procedure.

## Bench procedure

Check the stage 10 identity findings against the current fixture.
Exclude an ambiguous responder from motion. Repeat the
[per-member restoration controls](../../reports/2026-12-27_offline_followup.md#multiple-drives)
on the current host. Establish evidence for every required minimum
rpm before the affected cases. If it is absent, keep those cases
excluded and verify refusals offline.

Use `bench_multi.py --group MOTION` for G1–G4 and `--group MOTION --cases R1`
separately. G1–G4 here are wired 19 case names. The assignment gate
is G2. Wired 19 G2 expects a no-frame refusal with member 1 already at
its target. G3 tests interrupted motion. An unexpected refusal in a
motion trial must prevent the next move.
Verify the group's original profiles before R1. Its selected
snapshot follows its own one-member group move. Check that snapshot and
the original baseline separately. Check start-speed readiness again before
the next group or B1.
Compare independent unicast requests with `input-start-shared` B1.
Retain each first and last state sample, TX spread, trigger, observed
arrival and post-stop settling. Compare one failed
member with healthy peers offline. The three-drive trial missed its requested
20 ms interval. Report achieved intervals and missing samples.

## Error cases and negative tests

Reuse [group tests](../../../test/group_app_test.cpp#L636-L692) for no
starts on a staging mismatch, no replay or later start after an uncertain
start, and per-member stop policy. Cover duplicate addresses in a request,
a silent member, stale mode, partial staging, input already active, late
state, stop during setup and one failed stop. Never infer every member
stopped from a group response.

Test [settling](../../../scripts/bench_multi.py#L615-L685) offline before
wired 19 G3 or the [K1 soak](12_qualification.md). After a stop or completed
plan, require two consecutive samples per member with RUNNING clear, zero speed
and position stable within one count. Reproduce drift from 900 to 902
with speed zero, and timeout with only one sample per member. Both must
fail even if the last samples appear stationary. For G3, R1 and the
interrupted K1 plans, check the move and stop terminals separately.
Require an acknowledged start, cancellation by the requested stop and
observed standstill. A refused initial plan, failed member or unconfirmed
stop must prevent a resume, return move or move on another drive. Retain
the failed evidence and the independent stop path. Keep K-01 unchanged.

## Verify and exit

**Checks.** Run group, input-start, discovery and multi-drive harness tests.
Verify independent results, restoration and no unsafe retry.

**Acceptance.** Give each member an outcome, qualification source,
evidence interval and verified final words or explicit uncertainty. Prove
that a refused initial plan, uncertain stop or failed settling prevents
a resume or return move. Compare sampled and camera spread separately.
No synchronized-start claim.

**Blockers.** Broadcast investigation 07 and wired 19 B1–B5/K1 remain
deferred. Multi-drive 03 stays inapplicable. These are distinct from
shared input B1 and the soak K1.

## Documentation

Record timing bounds and admission limits. Distinguish the three bench
drives from the software capacity of 15. The consumer decides whether
the measured spread suits its application.
