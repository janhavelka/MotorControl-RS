# 04 Homing and reference evidence

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md), [03](03_actions.md). Gate: **G2**.

## Objective and boundaries

Close the observable gaps in drive homing. Report the resulting reference
and its evidence. Machine homing order, collision policy, travel calibration
and axis coordination belong to the consumer.

## Read and audit

Check the [method table](../../ess_homing_methods.md), [homing guide](../../ess_homing.md),
[pair rules](../../ess_pair_writes.md), function pp. 19–20, 32–67 and 72–73.
Inspect the specific method drawing before changing any trajectory claim.

### Primary evidence to recheck

[Wired 12](../../reports/2026-11-19_wired_bench_12_switch_homing.md)
used simulated switches. H8/H9 measured method 20 and auxiliary choices on
drive 1. [Method 18](../../reports/2026-12-01_standalone_05_homing.md)
used the positive limit despite the conflicting drawing. O7h on drive 4
observed a roughly 12.7 ms Y0 pulse for method 35 from homed. The serial
observer correctly reported an observation limit.

## Files and interfaces

Inspect `Homing.cpp`, `InputStart.cpp`, `InputStartApp.h`, `ProbeApp.h`,
`homing_test.cpp`, `home_app_test.cpp`, `home_console_parity_test.py` and
`scripts/bench_switch.py`. Use the existing home prerequisites and
`inputStartSession`. Keep serial and terminal starts distinct.

## Implement

1. Map all 31 admitted methods to required input, index, auxiliary, position
   and renewed completion evidence. Preserve order 0 nonzero offset staging
   in `0x0031/6`, including method 35 auxiliary 6. Keep order 1 and an
   isolated offset write refused.
2. Resolve a stop pulse between home polls. Qualify how an already homed
   drive can demonstrate a new reference. Retain the inconclusive outcome
   when a caller lacks an independent witness.
3. For H10 identify the missing function 11 arm procedure. Add a typed path
   only if staging, readback, expiry, one trigger, independent stop and disarm
   are representable. D0 needs a verified overlapping-output interlock.
   Keep the existing refusal until those requirements hold per case.

## Bench procedure

Use `switch` with the measured speed and travel budget from wired 12.
Choose H0/H7 controls, H8/H9 offset examples and `outputs` O7h as relevant.
Compare serial stop against the short input case. For any admitted input
start record all peers, the actual edge and renewed state. Restore X3
immediately. Credit only the tested simulated branches.

## Error cases and negative tests

Reject stale HOMED, wrong polarity, changed auxiliary, missing index,
out-of-order evidence and ambiguous offsets. Exercise stop before the edge,
failed ON and loss of state during homing.

## Verify and exit

**Checks.** Run the named tests and input-start parity tests. Verify each
newly admitted operation through C++ and the reference console.

**Acceptance.** Each trajectory, completion rule and input start is linked
to an actual observation or an explicit refusal with its missing fact.

**Blockers.** Collision −1 through −4 lack encoding and trajectory evidence.
Real switches, mechanical reference and hard-stop tests stay deferred.

## Documentation

Update the method table, arm prerequisites and offset limits. Distinguish
renewed device reference from a calibrated machine origin.
