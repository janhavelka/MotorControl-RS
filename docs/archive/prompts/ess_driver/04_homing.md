# 04 Homing and reference evidence

Apply [COMMON.md](../../../prompts/ess_driver/COMMON.md). Prerequisites: [01](01_coverage.md), [03](03_actions.md). Gate: **G2**.

## Objective and boundaries

Close the observable gaps in drive homing. Report the resulting reference
and its evidence. Machine homing order, collision policy, travel calibration
and axis coordination belong to the consumer.

## Read and audit

Check the [method table](../../../ess_homing_methods.md), [homing guide](../../../ess_homing.md),
[pair rules](../../../ess_pair_writes.md), function pp. 19–20, 27, 30,
32–68 and 72–73.
Inspect the specific method drawing before changing any trajectory claim.

### Primary evidence to recheck

[Wired 12](../../../reports/2026-11-19_wired_bench_12_switch_homing.md)
used simulated switches. H8/H9 measured method 20 and auxiliary choices on
drive 1. [Method 18](../../../reports/2026-12-01_standalone_05_homing.md)
used the positive limit despite the conflicting drawing label.
[O7h](../../../reports/2026-12-15_existing_bench_leftovers.md) observed a
roughly 12.7 ms Y0 pulse on drive 4 for method 35 from homed. Serial
polling reached its observation limit. The duration of the HOMED
register transition remains unknown.

## Files and interfaces

Inspect `Homing.cpp`, `InputStart.cpp`, `InputStartApp.h`, `ProbeApp.h`,
`QualificationApp.h`, `ParameterWriteApp.h`, `homing_test.cpp`,
`home_app_test.cpp`, `input_start_test.cpp`, `home_console_parity_test.py` and
`scripts/bench_switch.py`. Use the existing home prerequisites and
`inputStartSession`. Keep serial and terminal starts distinct.

## Implement

1. Map all 31 admitted methods to required input, index, auxiliary, position
   and renewed completion evidence. Moving methods admit qualified
   auxiliaries 0–11. Method 35 admits 7 with zero offset or 6 with offset
   qualification. Require order 0 for nonzero offsets in `0x0031/6`
   and for every auxiliary except 7 even when the offset is zero.
   The zero pair itself is order-independent. Check the end coordinate
   against offset (0/6), zero (1/7) or negative offset (2/8). For
   3–5 and 9–11 retain the observed coordinate. Keep nonzero order-1
   offsets and isolated writes refused.
2. Resolve a stop pulse between home polls. Qualify how an already homed
   drive can demonstrate a new reference. Retain the inconclusive outcome
   when a caller lacks an independent witness.
   Serial homing requires HOMED low then high, RUNNING clear at completion
   and a fresh position pair. Only method 35 can use the pre-start low.
   Moving methods must also show RUNNING during the search.
   The input observer captures HOMED at the first stationary completion
   sample after a change. That flag alone cannot establish renewal.
3. For H10 identify the missing function 11 arm procedure. Add a typed path
   only if staging, readback, expiry, one trigger, independent stop and disarm
   are representable. Keep `arm home` refused until then. H10 assigns X3
   to input 11. D0 uses X3 for a dead-man stop. Require a verified
   interlock for each actual output overlap.
4. Compare the installed API with the owner's exact home restore and H10
   setup needs. Verify six-word staging and readback at `0x0031/6` without writing
   `0x0027`. Keep auxiliary `0x0030` separate. Keep snapshots, peer checks
   and fixture outputs in the owner. Add a typed operation only for a
   demonstrated caller gap.

## Bench procedure

Use `switch` with the measured speed and travel budget from wired 12.
Choose H0, H8/H9 offset examples and `outputs` O7h as relevant. Compare
H7 (serial stop, method 24) with [wired 07 S4](../../../reports/2026-11-19_wired_bench_07_stop_release_inputs.md#deviations-and-dispositions)
(`stop-inputs`, function 5, methods 33/34). In S4 the harness read saw
the pulse and revoked qualification. It did not test a missed pulse.
For any admitted input start record all peers, the actual edge and renewed
state. Restore X3 immediately. Credit only the tested simulated branches.

## Error cases and negative tests

Reject stale HOMED, wrong polarity, changed auxiliary, missing index,
out-of-order evidence and ambiguous offsets. Simulate an entire stop pulse
between polls without the S4 extra read. Without a renewed witness, require
no new reference and verify stop separately. Exercise stop before the edge,
failed ON and loss of state during homing. For H10 test HOMED already
high through a position change and a delayed clear. Reuse home restore
tests for wrong binding, mismatched readback and lost ACK. Unknown
execution requires a fresh checked read before reuse, with no replay.

## Verify and exit

**Checks.** Run the named tests and input-start parity tests. Verify each
newly admitted operation through C++ and the reference console.

**Acceptance.** Each trajectory, completion rule and input start is linked
to an actual observation or an explicit refusal with its missing fact.
Distinguish parameter-only readback, observed activity and renewed
reference. Credit H8/H9 only to the tested method and conditions.

**Blockers.** Collision −1 through −4 lack encoding and trajectory evidence.
Real switches, mechanical reference and hard-stop tests stay deferred.

## Documentation

Reconcile the method table, [raw reads](../../../ess_reads.md), homing guide
and [CLI facts](../../../cli_contract.md#qualification-routes) with the
[parser](../../../../examples/probe_cli/QualificationConsole.h) and help.
Check the required `zero-offset` fact even when `offset` is supplied.
`soft-limits` requires `reference`. The [owner](../../../../examples/probe_cli/SoftLimitApp.h#L122-L135)
retains it after a published reference from method 35 or a moving method
with auxiliary 7.
Check the [ledger](../../../reference/ess_rs_operations.json) coverage notes,
`home_start` and `home qualification install`. Verify the generated
catalogue against `HOMING_OFFSET`. Keep the O7h Y0 timing separate from
any serial renewal evidence.
Distinguish renewed device reference from a calibrated machine origin.
