# 11 Independent drives on a shared bus

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md), [10](10_transport.md). Gate: **G2**.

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
independent staging and stop observations. Compare [camera G1/B1](../../reports/2026-12-16_camera_campaign_2.md)
and B1p late samples. [Broadcast acceptance](../../reports/2026-11-13_multi_drive_01_broadcast_acceptance.md)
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

## Bench procedure

Use `bench_multi.py --group MOTION` G1/G2/G3/G4/R1 as applicable, with
the required image and run options. Compare independent unicast requests
with `input-start-shared` B1. Retain each first and last state sample, TX
spread, trigger, observed arrival and post-stop settling. Compare one failed
member with healthy peers offline. The measured three-drive 20 ms polling
request was unsustainable. Report achieved intervals and missing samples.

## Error cases and negative tests

Reuse [group tests](../../../test/group_app_test.cpp#L636-L692) for no
starts on a staging mismatch, no replay or later start after an uncertain
start, and per-member stop policy. Cover duplicate addresses in a request,
a silent member, stale mode, partial staging, input already active, late
state, stop during setup and one failed stop. Never infer every member
stopped from a group response.

## Verify and exit

**Checks.** Run group, input-start, discovery and multi-drive harness tests.
Verify independent results, restoration and no unsafe retry.

**Acceptance.** Give each member an outcome and evidence interval. Compare
sampled and camera spread separately. No synchronized-start claim.

**Blockers.** Broadcast investigation 07 and wired 19 B1–B5/K1 remain
deferred. Multi-drive 03 stays inapplicable. These are distinct from
shared input B1 and the soak K1.

## Documentation

Record timing bounds and admission limits. Distinguish the three bench
drives from the software capacity of 15. The consumer decides whether
the measured spread suits its application.
