# 21 Signed stored PT targets and PV speeds

Apply [COMMON.md](COMMON.md). Prerequisites: [13 PT segment execution with PIN selection](13_pt_segments.md), [14 Velocity envelope, JOG, speed inputs and PV segments](14_velocity_jog_pv.md). Gate: **G2**.

## Objective and boundaries

Measure how drives 1, 2 and 4 decode negative stored PT targets
(`0x0060 + 6(n-1)`/2) and negative PV speed words, and promote signed values
only where every drive passes. Then run the cases that waited for the signed
claim: 13 W0b, P11, drive 2's −400·N table and the negative sentinels, and
14 PV4.

Why this can run now: COMMON's safeguard for 13 needs a drive-side stop on a
free terminal. A two-selector PT layout frees X3 for a stop input (function 5,
polarity 1, held by `mosfet2`), as `pv2-deadman` does for PV; 14 R4-R6 credit
that dead-man. The wiring stays as found (D2); only RAM function assignments
change. No owner step, save or communication-setting write is needed, so the
prompt runs under D15 as well as D16.

Phases, in this order:

- **A. Software (G0).** The `pt2-deadman` layout, committed as a normal change.
  Then the signed candidate (D18), kept uncommitted.
- **B. Witness (G2).** Dead-man credit for PT on the committed image; W0b, W0c
  and PV4 on the candidate image.
- **C. Promotion or rollback.** PT and PV are decided separately.
- **D. Signed cases (G2)** on the promoted image, then restoration and a short
  regression.

Non-goals: negative segment start speeds (stay `SEGMENT_SIGN_UNRESOLVED`), PT
speed sign (direction comes from the target), absolute PT (13 P2; the deferred
`0x0050` row), word order 1, `arm home`/H10, collision homing, live speed
updates and records 5-8 under the dead-man (two selectors reach records 1-4).

## Read and audit

- [COMMON](COMMON.md): the D15/D16 state, the safeguards for 13 and 14, the
  before-flash check, relay budget and evidence layout.
- [README](README.md) decisions D2, D7, D10, D11, D13, D14 and D18, and rows 13
  and 14 of the status table.
- Prompt [13](13_pt_segments.md) items 2-3 and its
  [report](../../reports/2026-11-19_wired_bench_13_pt_segments.md) (W0a,
  deviation 1, path guard, tables); prompt [14](14_velocity_jog_pv.md) and its
  [report](../../reports/2026-11-19_wired_bench_14_velocity_jog_pv.md)
  (R4-R6, PV3, PV4).
- `src/profiles/ess_rs/DriverSettings.cpp`: the PT target check
  (`SEGMENT_SIGN_UNRESOLVED`, `DRIVER_LIMIT_MAGNITUDE`) and the segment speed
  sign checks, with their native tests.
- `examples/probe_cli/InputStartRoute.h` (layouts, negative-target refusal),
  `examples/probe_cli/InputStartApp.h` (`pvLayout`, the PT arm, the
  `record_sign_unqualified` refusal) and the `arm segment` grammar in
  [CLI contract](../../cli_contract.md).
- `scripts/bench_pt.py`, `scripts/bench_velocity.py` and their tests (path
  band, guard, dead-man hooks, W0 verdicts).
- [Segments](../../ess_segments.md), [input start](../../ess_input_start.md),
  [pair writes](../../ess_pair_writes.md),
  [API/CLI coverage](../../ess_api_cli_coverage.md) and the PT and PV entries in
  `docs/reference/ess_rs_registers.json` and `ess_rs_operations.json`.
- Function manual PT pulse words (p22, p75) and PV speed range (p76, the
  malformed `-3000 -3000`). Check the PDF pages, not the text extract.

### Primary evidence to recheck

- 13 W0a rows: order 0 on drives 1, 2 and 4 (+65538, +65536, +65536 from
  `[0x0001,0x0000]`). W0b NOT RUN for lack of a drive-side stop.
- 14 R4 and R6: X3 = 5 with polarity 1 stopped the run when `mosfet2` renewals
  ended (`STOP_INPUT`). PV4 NOT RUN for lack of a write route.
- The 16 November measurement that `0x001D` (JOG speed) is two's complement.
  It is a different word; it does not establish the PV or PT encoding.
- The latest ending state: 7 December `baseline-compare` 573/573 equal.

## Files and interfaces

- Core: `src/profiles/ess_rs/DriverSettings.cpp`, the Doxygen on the PT target
  and segment speed fields, and the native DriverSettings tests.
- Application: `examples/probe_cli/InputStartRoute.h`,
  `examples/probe_cli/InputStartApp.h`, the console grammar
  `arm segment xN relative RECORD [pin3|pt2-deadman] ...` (`pin3` stays the
  default) and the input-start app tests, built for Arduino and native ESP-IDF.
- Harness: `scripts/bench_pt.py`, `scripts/bench_velocity.py` and tests.
- Ledger: `ess_rs_registers.json` and `ess_rs_operations.json`, regenerated
  with `scripts/generate_ess_registers.py`; `caps` keys `negative_pv_speed` and
  a matching PT key.
- Report: `docs/reports/YYYY-MM-DD_wired_bench_21_signed_records.md`.

## Implement

1. **`pt2-deadman` layout.** The PT arm accepts X0 = 12 (trigger), X1 = 14
   (PIN0), X2 = 15 (PIN1), X3 = 5 with polarity 1, records 1-4. It keeps every
   check of the `pin3` arm (selector polarity 0, wiring, qualification,
   inactive inputs, fresh record read, interlock). The dead-man is held and
   renewed as in prompt 14; while the stop reads active the arm refuses
   `stop_input_active`; a lapse ends the run with `STOP_INPUT`. Records 5-16
   are refused `record_unreachable`. Commit this item with its tests and docs
   before building the candidate.
2. **Signed candidate (D18).** One uncommitted change that is exactly the
   promotion:
   - PT target −0x0FFFFFFF..+0x0FFFFFFF at word order 0; values outside, and
     order 1, refused before TX with outputs unchanged.
   - PV speed −3000..+3000 rpm. PT speed stays non-negative; negative start
     speeds stay `SEGMENT_SIGN_UNRESOLVED`.
   - Console setters take negative values in the existing grammar.
   - PT arm: negative targets admitted; expected displacement and path band
     take the sign; `absolute` stays refused (`pt_absolute_unresolved`).
   - PV arm: negative words admitted; function 13 follows the sign (p18-19);
     the magnitude stays within the input velocity limit.
   - Harness: signed path band and guard; W0b, W0c and PV4 verdicts.
   Save the patch and its SHA-256 with the evidence. Every candidate case
   records the base commit, patch hash and image hash in `scenario.json`.
3. **Native tests** for items 1 and 2 pass before any flash (see Error cases).
4. **Rollback.** If a kind fails, revert that kind's part of the candidate.
   Item 1 and the harness verdict code stay.

## Bench procedure

Setup:

- Run COMMON's before-flash check, then `baseline-compare` against wired bench
  01. D15 applies unless the owner's presence is recorded (D16).
- Snapshot through each field's own restore route before changing it:
  `0x0041`-`0x0044` functions, input polarity, `0x0050`, `0x0051`, and every
  record touched. Prepare `stop fast` and the restoration list (D7).
- One target drive at a time. The shared-output interlock (D14) must admit
  every ON; non-target drives carry no start or stop function on X0 and X3
  unless a case names them.
- Speeds come from the actual subdivision (1000 on the bench). Ramps 100 ms.

Cases:

| Case | Image | Setup | Action | Expected | Verdict rule |
| --- | --- | --- | --- | --- | --- |
| B1 | Item 1 committed | `pt2-deadman`, record 1 = +4000 at 60 rpm | Trigger; dead-man lapse at 0.5 s | `STOP_INPUT`, standstill before the target | PASS credits the PT dead-man on that drive |
| W0b | Candidate | Record 1 = −200 as `[0xFFFF,0xFF38]`, 60 rpm, selectors off, dead-man held | One 50 ms trigger | Δ = −200 ±2, one run, standstill | Guard stop, dead-man lapse or any positive excursion beyond +2: FAIL |
| W0c | Candidate, after W0b | Record 1 = −70000 as `[0xFFFE,0xEE90]`, 300 rpm as W0a | One trigger | Δ = −70000 ±2 | A 16-bit low-word decode gives −4464: FAIL |
| PV4 | Candidate | `pv2-deadman`, `0x0051` = 0, record 2 speed −30 (`0xFFE2`) | 1000 ms level, dead-man held | Negative slope −30 rpm within 5 %; standstill after the level | Then +30 as a control; magnitudes agree within 5 % |
| P11 | Promoted | `pin3`, drive 1 records 1-8 = −400·N, 60 rpm | Each record once, relative | Δ = −400·N each | 8/8 match; `absolute` refused |
| P9s | Promoted | Prompt 13 tables; drive 2 −400·N at 90 rpm | Group arm, records 1-8 | Each drive reaches its own value | 8 × 3 match |
| P3s | Promoted | Records 9-16 sentinels: −1500 on 1 and 4, +1500 on 2, 15 rpm | Check every P9s and P11 run | No sentinel move, no 15 rpm slope | Any sentinel execution: FAIL |
| PV3n | Promoted PV | `pv2-deadman`, `0x0051` = 1, record 2 = −30 | 50 ms edge; dead-man lapse at 0.5 s | Negative run ended by `STOP_INPUT` | As 14 R6 |

Order: B1 on drives 1, 2 and 4; flash the candidate; W0b, W0c and PV4 on each
drive; restore; decide promotion (phase C); commit and push the promotion;
exact-commit CI; flash the promoted commit, confirming its source equals the
candidate; then P11, P9s, P3s and PV3n. A kind that did not promote leaves its
phase D cases NOT RUN.

Path guard for W0b and W0c: ±400 increments of the expected path, as in 13.
If the harness, link or controller fails during a phase D run without the
dead-man, motion continues until one recovers (D11).

Restoration and regression: restore every touched record (promoted setter, or
D7 raw words), functions, polarity, `0x0050` and `0x0051`. Then
`baseline-compare` must show 573/573 equal. Run 01's short regression (probe,
reads, one finite move per drive, `stop fast`) and prompt 20's M2 refusal
check on the final image. Record relay operations added.

## Error cases and negative tests

Native, before any flash:

- PT target −0x0FFFFFFF and +0x0FFFFFFF build the documented words; INT32_MIN,
  −0x10000000 and +0x10000000 refused before TX; outputs unchanged, count 0.
- PV speed −3000 and +3000 accepted; −3001 and +3001 refused. PT speed −1
  refused; negative start speed still `SEGMENT_SIGN_UNRESOLVED`.
- Word order 1 refused for PT targets.
- `pt2-deadman`: wrong X1/X2/X3 functions, X3 polarity 0 or a selector with
  polarity 1 refuse `selector_layout` or `selector_polarity`; records 5-16
  refuse `record_unreachable`; an active stop refuses the arm; a lapse ends a
  run with `STOP_INPUT` and no further start.
- The arm's expected direction follows the target sign; `absolute` with a
  negative target refused `pt_absolute_unresolved`.
- PV arm: a negative word gives expected direction −1; above the input
  velocity limit refused `outside_velocity_limits`.
- Until the promoting commit, the committed tests keep the refusals of
  negative values.

Bench negatives: B1 runs before any candidate case; a failed B1 on a drive
leaves W0b, W0c and PV4 NOT RUN on that drive. A W0b failure stops that
drive's candidate cases. Never re-send an uncertain record write or trigger;
read back instead.

## Verify and exit

**Checks.** `python scripts/verify.py --mode quick`; Arduino and native ESP-IDF
firmware builds; `python scripts/check_ess_operations.py`;
`python scripts/generate_ess_registers.py --check`;
`python scripts/check_repository.py`;
`python scripts/check_promptset.py docs/prompts/ess_wired_bench`; harness
tests; exact-commit CI for item 1 and for the promotion commit.

**Acceptance.** B1 PASS on drives 1, 2 and 4. For each kind: all three drives
PASS and that kind promoted with ledger, tables, tests, docs and the AGENTS
scope line changed together (D10); or a FAIL with raw evidence and the kind
still refused. P11, P9s, P3s and PV3n PASS for the promoted kinds. Final
`baseline-compare` 573/573 equal and the short regression PASS.

**Blockers.** A drive unreachable or ending in a restart-only state (D15
rule 3). A missing or failed B1. Candidate source that differs from the
promoted commit. If W0b fails, PT stays non-negative only and the report names
the measured Δ and the competing decodes.

## Documentation

- Report with per-case evidence folders, the candidate patch hash, image
  hashes, relay counts and the D15/D16 state.
- [Segments](../../ess_segments.md), [input start](../../ess_input_start.md),
  [pair writes](../../ess_pair_writes.md),
  [API/CLI coverage](../../ess_api_cli_coverage.md),
  [CLI contract](../../cli_contract.md) (`pt2-deadman`, signed values, `caps`).
- Repository README and [AGENTS](../../../AGENTS.md) scope line ("non-negative
  values only") and FC10 window text, only if PT promotes.
- [Backlog](../../backlog.md) rows for W0b, PT promotion and negative PV;
  CHANGELOG; README rows 13, 14 and 21; COMMON's safeguard for 13.
