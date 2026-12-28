# 19 Close driver and recovery gaps offline

Apply [COMMON.md](COMMON.md). Prerequisites: [01](../../archive/prompts/ess_driver/01_coverage.md), [02](../../archive/prompts/ess_driver/02_stops.md), [03](../../archive/prompts/ess_driver/03_actions.md), [04](../../archive/prompts/ess_driver/04_homing.md), [05](05_terminals.md), [06](06_position_records.md), [07](07_velocity.md), [08](08_tuning.md), [09](09_persistence.md), [10](10_transport.md), [11](11_bus.md), [13](../../archive/prompts/ess_driver/13_position_readiness.md), [14](../../archive/prompts/ess_driver/14_group_readiness.md), [15](../../archive/prompts/ess_driver/15_target_pair.md), [16](../../archive/prompts/ess_driver/16_pt_restoration.md), [17](../../archive/prompts/ess_driver/17_endurance_cleanup.md), [18](../../archive/prompts/ess_driver/18_persistence_evidence.md). Gate: **G0**.

## Objective and boundaries

Finish supported driver, application and recovery work before a fixture
is reserved. Keep each earlier outcome intact. A historical Blocked row
can supply a failed example and its exclusions. It grants no evidence for
a positive operation. Require a reviewed G0 pass for [07](07_velocity.md).
Do not revive an unsupported command to fill a matrix cell.

## Read and audit

Compare the [status table and dated reports](README.md#status), all
implementation and negative-test sections of stages 01–11 and 13–18,
the [backlog](../../backlog.md), [public operations](../../README.md)
and [original source review](../../reference/16_ess_driver_reaudit.md)
against the current installed headers and both reference frontends.

### Primary evidence to recheck

Reconcile the [individual findings](../../reports/2026-12-27_ess_prompt_review.md#individual-findings)
with the [follow-up](../../reports/2026-12-27_offline_followup.md), [05](../../reports/2026-12-28_ess_05_review.md),
[08](../../reports/2026-12-27_ess_08.md), [10](../../reports/2026-12-28_ess_10.md)
and [11](../../reports/2026-12-28_ess_11.md). Retain first failures and the
original model, image and logs. Verify a fix in source and regression tests
before classifying it as present. Do not duplicate the G0 work of 13–18.

## Files and interfaces

Trace the profile codecs through `examples/common`, `examples/probe_cli`,
the [installed clients](../../../test/installed_consumer/main.cpp) and the
[operation ledger](../../reference/ess_rs_operations.json). Follow the file
and symbol lists in each source stage for its producer, caller and tests.
Use the normal API and owner. Keep snapshots, stops, interlocks and
jitter-aware deadlines with their existing owners.

## Implement

Finish the following checks offline and repair actual gaps. For each
supported route missing in a caller, reproduce the failure first. Supply
the smallest implementation, counterpart tests and documentation now.

1. **01–03, 15.** Map each operation and variant to public routes. Verify
   late stop response, lost RUNNING, settling, K-01, N05, interrupted
   move attribution and the isolated two-word target update and inverse.
   Cover action ACK loss, alarm clear, position clear, enable wait and
   subsequent home or velocity starts. Refuse an unproven pair restoration.
2. **04–05, 13–14.** Verify every admitted home method, offset and renewal
   rule, six-word restore, input overlap and deadline. Check H10's missing
   trigger and dead-man interlock. Preserve the refusal without a proved
   route. Test trigger timing, polarity and word order, loss of qualification
   after a write and revoked members. Reject missing minimum or activation
   evidence for drive 4 word 30. Require three qualifying mode 0 L1 trials
   in an earlier run before separate S4 mode 1. Keep L5b/S5 excluded under
   the existing conflicts and L9 plan-only.
3. **06–08, 16.** Test slots, signs, selectors and bounds for PT/PV.
   Finish P4/P6/P7 admission, timing and grading with 20. Simulate the
   prohibited second edge. Preserve absolute PT and PV5 refusals.
   Recheck 07's F2 and PV6 cleanup and every return, including tuning,
   with failed stop, lost response, drift and replacement of a member.
   Verify the original pinned restore, readiness on every return and
   cleanup before switching selection. Keep the T12 failure. Separate
   the ordinary `0x0020` setter and inverse from the shared PT/PV
   `0x0130–0x013F` words. Check activation and persistence separately.
   Preserve raw values, the unresolved F9 decision and algorithm/current
   exclusions. Do not retry T12 to establish a setting effect.
4. **09–11, 17–18.** Verify SAVE quiet time and both parent paths,
   restart witness, endpoint retention, backups, exact field masks and
   rollback. Keep unsafe factory or restart operations refused. Check UART
   diagnostics, late-byte timing, discovery ambiguity and per-member
   freshness, stop and restoration. Regress partial staging, stale starts,
   uncertain trigger and settling failures. Broadcast stays NO-GO.
5. **Other profiles.** Revisit the [LC57BK](../lichuan_lc57bk_rs485/progress.md)
   and [TL57](../lichuan_tl57_rs485/progress.md) software closeouts against
   both consumers. Resolve supported gaps in checked operations, command
   and stop guards, finite moves, status attribution and restoration.
   Preserve explicit model, encoding, rearm and unknown-field limits.
   Implement missing test adapters with 20. Never infer ESS compatibility.

## Bench procedure

None: gate G0. Use synthetic responses and read-only copies of prior
evidence. Do not import a live entry point for testing if it opens a port.

## Error cases and negative tests

Exercise prior read loss, binding or source replacement, delayed action,
wrong target, missing stop evidence and uncertain execution through the
actual owner. Reject success borrowed from another member, profile or
older image. Prove no automatic repetition and no inverse from an unknown
state. Use the source stage's negative controls even for refused routes.

## Verify and exit

**Checks.** Run affected native and harness tests plus the COMMON checks.
Exercise success and failure for every changed installed operation in
C++11 and C++17, with staged sources and installed packages. Check both
firmware consumers where impacted.

**Acceptance.** Deliver an independently reviewed crosswalk from each
earlier requirement to exact file, symbol, regression and case IDs.
Distinguish verified implementation, a tested refusal with reason, and
missing hardware observations. No required software gap can move to 12.

**Blockers.** Missing fixture facts stay explicit. Retain blocked cases
when vendor evidence, an independent witness or restoration is absent.
A required implementation or local test still missing keeps 19 Partial.

## Documentation

Link the report from the status table. Update the operation, application
and consumer guides for changed behavior. Hand 20 the actionable per-case
crosswalk, exclusions and machine-checkable preconditions.
