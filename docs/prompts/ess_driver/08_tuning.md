# 08 Drive configuration and tuning

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md). Gate: **G2**.

## Objective and boundaries

Determine which native settings can be read, safely changed, observed and
restored on this revision. Do not choose tuning values for a loaded machine
or infer physical torque from register percentages.

## Read and audit

Check ESS appendix pp. 69–70, 73 and 77–79 against [control](../../ess_control_settings.md),
[driver settings](../../ess_driver_settings.md), [tuning](../../ess_tuning.md)
and [encoder units](../../reference/06_encoder_units.md).

### Primary evidence to recheck

[Wired 15](../../reports/2026-11-19_wired_bench_15_control_tuning.md)
bounds tested candidate rows. [T14](../../reports/2026-12-04_ess_core_gaps.md)
read 200 and 50 at `0x003B/2`. These values cannot establish an alias with
`0x0122/2` or authorize a write. [T12](../../reports/2026-12-05_owner_session_2.md)
caused hunting at encoder resolution 2000. Preserve that failure and refusal.

## Files and interfaces

Trace `ControlSettings.cpp`, `DriverSettings.cpp`, `Tuning.cpp`,
`SettingCandidatesApp.h`, `control_settings_test.cpp`, `driver_app_test.cpp`,
`tuning_app_test.cpp` and `scripts/bench_tuning.py`.

## Implement

1. Classify each setting by documented domain, actual prior value,
   activation point, allowed update, verifiable effect and restoration.
   Preserve raw algorithm 3 and collision values 0/0. Review T10/T11 without
   changing algorithm until the target-mode current tuple is qualified.
2. Identify missing evidence for effective current, percentage denominator,
   lock behavior, input filter, deviation threshold, current-loop and LA gains.
   Keep the input filter starting-value policy explicit. Do not treat
   readback or a null result on a free shaft as proof of tuning effect.
3. Check D7 exact restoration from a pinned, drive-specific read. A successful
   verified update changes the comparison baseline. Require the original
   source operation ID for an exact restore outside normal candidates.

## Bench procedure

Use `control-tuning` for already admitted candidates. Record fresh control,
one isolated change, checked readback, applicable bounded effect check and
exact restoration before the next change. Use existing arrival and lock
observations to choose discriminating comparisons. Do not repeat T12 or
attempt an earlier collision write. Route restart questions to 09.

## Error cases and negative tests

Test stale snapshots, pin exhaustion, wrong drive or source ID, invalid
timing, partial updates, lost ACK and out-of-range candidates. A lost
reply invalidates reuse until explicit recovery and fresh evidence.

## Verify and exit

**Checks.** Run control, driver, tuning, console parity and tuning harness
suites. Verify the catalogue generator if the source ledger changes.

**Acceptance.** Distinguish every accepted write, restored value and observed
physical effect. Unknown algorithm and collision values stay raw.

**Blockers.** Vendor definitions, loaded current and collision effects are
deferred. No speculative field aliases or unrestricted writes.

## Documentation

Update setting tables and the vendor evidence list. State the tested motor,
mode, candidate domain, untouched fields and any limits on reversibility.
