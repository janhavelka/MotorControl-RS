# 08 Drive configuration and tuning

Apply [COMMON.md](COMMON.md). Prerequisites: [01](../../archive/prompts/ess_driver/01_coverage.md), [13](../../archive/prompts/ess_driver/13_position_readiness.md). Gate: **G2**.

**Retained case specification.** Preserve this stage's [recorded outcome](README.md#status).
Resolve remaining implementation and offline checks in [19](19_driver_closeout.md)
and [20](20_hil_runner.md). Only [12](12_qualification.md) can select
these physical cases. Do not dispatch this file or repeat a blocked run.

## Objective and boundaries

Determine which native settings can be read, safely changed, observed and
restored on this revision. Do not choose tuning values for a loaded machine
or infer physical torque from register percentages.

## Read and audit

Check ESS appendix pp. 69–70, 73 and 77–79 against [control](../../ess_control_settings.md),
[driver settings](../../ess_driver_settings.md), [tuning](../../ess_tuning.md),
[encoder units](../../reference/06_encoder_units.md) and
[position start speed](../../ess_position.md#native-position-start-speed-setting).

### Primary evidence to recheck

[Wired 15](../../reports/2026-11-19_wired_bench_15_control_tuning.md)
bounds tested candidate rows. [T14](../../reports/2026-12-04_ess_core_gaps.md)
read 200 and 50 at `0x003B/2`. These values cannot establish an alias with
`0x0122/2` or authorize a write. [T12](../../reports/2026-12-05_owner_session_2.md)
caused hunting at encoder resolution 2000. Preserve that failure and refusal.

## Files and interfaces

Trace `ControlSettings.cpp`, `DriverSettings.cpp`, `Tuning.cpp`,
`SettingCandidatesApp.h`, `control_settings_test.cpp`, `driver_app_test.cpp`,
`tuning_app_test.cpp`, `position_start_speed_app_test.cpp` and
`scripts/bench_tuning.py`.

## Implement

1. Classify each setting by documented domain, actual prior value,
   activation point, allowed update, verifiable effect and restoration.
   Preserve raw algorithm 3 and collision values 0/0. Review T10/T11 without
   changing algorithm until the target-mode current tuple is qualified.
2. Identify missing evidence for effective current, percentage denominator,
   lock behavior, input filter, deviation threshold, current-loop and LA gains.
   The example accepts a measured filter candidate even from a stored value
   outside the set. Keep [F9](../../backlog.md#filter-review) open for the owner's
   decision. Readback or a null result on a free shaft cannot prove an effect.
3. Check D7 exact restoration from a pinned, drive-specific read. A successful
   verified update changes the comparison baseline. Require the original
   source operation ID for an exact restore outside normal candidates.
   The [pinned source](../../../test/control_settings_test.cpp#L374-L405)
   can predate a binding generation change. Check drive, group, words and
   timing. Apply freshness to current admission facts, including the latest
   prior read. Age alone does not invalidate the pin.
4. Assess scaling, activation timing and persistence of ordinary position
   start speed `0x0020` (function p. 70) separately from shared PT/PV start
   speeds `0x0130–0x013F`. Check loss of move readiness after a possible
   write. Trace [submitPositionStartSpeed](../../../examples/probe_cli/ProbeApp.h#L681-L716)
   for passive inputs and for the wired fixture with four current CONFIGURE
   records and no active limit, stop or control input. Restore the word
   through its own setter. Profile restoration covers only `0x0021/5`.
   Before moving again require a fresh profile read and an independently
   qualified `RAW_WORD MIN_RPM` relation for this drive and configuration.
   [The corrected tools](../../reports/2026-12-27_offline_followup.md#start-speed)
   removed guessed minima. Reuse 13's checked input and distinguish
   synthetic tests from independent measurements. Verify requalification
   for each selected-drive return. A selected-axis installation cannot
   supply a relation to a group.

## Bench procedure

The [27 December recovery](../../reports/2026-12-27_offline_followup.md#bench-recovery)
supersedes the earlier 05 hold. Keep the separate tuning exclusions.
Prove bounded returns and abort cleanup on the original drive offline
before live motion. Missing speed evidence excludes dependent returns.

Use `control-tuning` for already admitted candidates. It has no `0x0020`
case. Check the ordinary setter separately and retain the effect gap if
the speed relation cannot be established. Record fresh control,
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

**Acceptance.** Apply the [stage 08 return and tuning exclusions](../../reports/2026-12-27_ess_08.md)
on the current image. Check the bounded return and same-drive cleanup on
abort. Hand an independently supported relation and its activation
conditions to 05 when available. Otherwise identify the exact missing
measurement. Do not infer it from L1 or make 13 depend on a live run.
Distinguish every accepted write, restored value and observed
physical effect. For `0x0020` give evidence or a specific gap for scaling,
activation and persistence. Matching readback establishes the stored word
only. Unknown algorithm and collision values stay raw.

**Blockers.** Vendor definitions, loaded current and collision effects are
deferred. No speculative field aliases or unrestricted writes.

## Documentation

Update setting tables and the vendor evidence list. State the tested motor,
mode, candidate domain, untouched fields and any limits on reversibility.
