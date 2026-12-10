# Wired bench 21: signed stored PT targets and PV speeds, 10 December 2026

[Prompt 21](../prompts/ess_wired_bench/21_signed_stored_records.md) under
[COMMON](../prompts/ess_wired_bench/COMMON.md) and the unattended rules after
the owner's return (D19). Gate G2. State: **Partial**. The `pt2-deadman` PT
layout gave X3 to a drive-side dead-man stop, and B1 credited it on drives 1,
2 and 4. On the uncommitted D18 candidate, W0b, W0c and PV4 passed on all
three drives, so both kinds are promoted: stored PT targets are two's
complement within -`0x0FFFFFFF`..`0x0FFFFFFF` at word order 0, and PV record
speeds two's complement within -3000..3000. Phase D (P11, P9s, P3s, PV3n and
the final regression) is pending at the time of the promotion commit.

## Scope and sources

- Model `0x4EEA`, version `0x0029`, three ESS23-RS20 drives at addresses 1, 2
  and 4, 115200 8N1, subdivision 1000, ramps 100 ms, free shafts. Bench outputs:
  `mosfet1` → X0 (trigger), `relay2` → X1 (PIN0), `relay1` → X2 (PIN1),
  `mosfet2` → X3 (dead-man) ([bench I/O](../bench_io.md)).
- Baseline I/O: polarity 0, X0..X3 = 1, 2, 3, 0. The PT and PV layouts set the
  functions in RAM and the harness restores them after each session.
- Positions and speeds are drive-reported. Shaft observation and electrical
  timing are unmeasured.

## Facts checked against the PDFs

Rendered pages: `build/bench/2026-11-19_wb14_pdf/` (function manual).

| Claim | Source (physical page) | Status |
| --- | --- | --- |
| PT pulse command is a 32-bit pair, range -0xFFFFFFF..0xFFFFFFF; 100000 = high 0x0001, low 0x86A0 | p75 (`0x0060`/`0x0061`) | documented; order 0 measured in wired bench 13 W0a; **sign measured** here (W0b, W0c) |
| PT positioning speed 0..3000 r/min | p75 (`0x0062`) | documented; negative PT speed stays refused |
| PV running speed range printed as "-3000 -3000 r/min" | p76 (`0x00C0`) | malformed in the PDF; read as -3000..3000; **sign measured** here (PV4) |

## Item 1: `pt2-deadman` layout (committed)

- Commit `2b5f62a`, exact-commit CI run 48534519628: success (idf, arduino,
  native gcc, native clang).
- Image V: Arduino `bench_s3_load_timer` from `2b5f62a`, SHA-256
  `093a79ad374464fd2d73ddc9a4696725d3a9bcbbe5908fb193d74134fcac3719`.
  Before-flash check on image U and after-flash check on V passed.

B1 (record 1 = +4000 at 60 rpm, selectors off, dead-man lapse 0.5 s after the
trigger ON):

| Drive | Change | Stop input after ON | Result | Folder |
| --- | --- | --- | --- | --- |
| 1 | +718 of +4000 | 0.752 s | PASS, `finite_stopped`, no further start | `build/bench/2026-12-10_wb21_b1d1` |
| 2 | +720 of +4000 | 0.750 s | PASS | `build/bench/2026-12-10_wb21_b1d24` |
| 4 | +731 of +4000 | 0.748 s | PASS | `build/bench/2026-12-10_wb21_b1d24` |

39 and 84 fields restored. `baseline-compare` after B1
(`2026-12-10_wb21_b1compare`): 573 compared, 0 differ, 0 unknown.

## Item 2: the D18 candidate

The candidate admits signed stored targets and PV speeds in the ordinary
setter, arm and execution checks; it adds no experiment flag or raw route.

- Patch v1 on `2b5f62a` (14 files): `candidate_d18_v1.patch`, SHA-256
  `2fabdd1e4283599bf43b029e638c74f61b1d668dcd398f1df8937ce589b952a2`.
- Patch v2: `1a4a0b067da878c4925296130b6b960a0a7d5ba5e102eb984ddbfe82aee445d3`.
- Patch v3: `candidate_d18_v3.patch`,
  `6aa49f602faec4ca398631e9f6c2a52741a14b67785789400812f7f69ea21893`.
- v2 and v3 differ from v1 only in host scripts and tests; the firmware
  sources are equal. Patches and hashes are in `build/bench/2026-12-10_wb21/`.
- Image C: Arduino `bench_s3_load_timer`, SHA-256
  `f2f4b25a02a0f05bd140acfa06c12d5b4f306e860eff834adcf591bdf5c4b405`; native
  ESP-IDF build `motorcontrol_probe.bin`
  `32d3529dab5d7f9d5def56770f85fd7f3486c0aad6e008a63646fec49d9f5015` (built,
  not flashed). Before-flash check on V and after-flash check on C passed.
- Quick verify on v1 first failed: `paired_values_app` still expected the old
  refusal of target -500. The test was updated to the signed contract and the
  rerun passed (17 steps).

### Harness failures before the passing runs

Neither failure was a motor verdict. Both were fixed at the cause with
regressions, and no write was replayed.

1. **W0b attempt 1** (`2026-12-10_wb21_w0bc`). `segment position 1 set target
   -200 1` on drive 1 was acknowledged and read back [`0xFFFF`,`0xFF38`].
   The host checker in `bench_probe.py` still applied wired bench 13's rule
   (high word at most `0x0FFF`), refused the correct reply and closed the
   session as a framing failure. No output was switched and nothing was armed.
   Replaying the recorded reply through the old checker gave the same message;
   the fixed checker accepts it. Fix: the checker takes a signed pair within
   ±`0x0FFFFFFF` and a PV speed word within ±3000, and compares requested
   negative PV words as 16-bit words. Regressions: `SignedPtTargetReplyTests`
   (the recorded reply), a C++ `signed_update` segment fixture and the
   segment console parity test (19 rows).
2. **W0b attempt 2** (`2026-12-10_wb21_w0bc2`, patch v2). W0b passed on drives
   1 and 2 (-200 each). Drive 4's table was written with 5552 records of
   evidence left, and the end-of-run restoration exhausted the 20000-record
   session limit after 23 fields; the session closed without ending reads.
   Cause: about 4500 records per drive for table setup and 800 per trial, not
   checked against the limit for three drives. Fix: `bench_pt.evidence_problem`
   refuses the B1/W0b/W0c drive loop at plan time when drives × (12000 + 1500
   per case) exceeds the limits, and headroom is checked before each table
   write. The following runs used one drive per session at 40000 records /
   32 MiB; each session restored that drive's leftover table.

## Candidate cases (image C)

W0b: record 1 = [`0xFFFF`,`0xFF38`] (-200) at 60 rpm, selectors off, dead-man
held, one 50 ms trigger. W0c: record 1 = [`0xFFFE`,`0xEE90`] (-70000) at
300 rpm. Path guard ±400 increments of the expected path.

| Drive | W0b change | W0c change | Fields restored | Evidence records | Folder |
| --- | --- | --- | --- | --- | --- |
| 1 | -201 | -70002 | 42 | 12754 | `build/bench/2026-12-10_wb21_w0bc_d1` |
| 2 | -200 | -70001 | 42 | 9284 | `build/bench/2026-12-10_wb21_w0bc_d2` |
| 4 | -200 | -70001 | 42 | 8444 | `build/bench/2026-12-10_wb21_w0bc_d4` |

All six PASS: no guard stop, no stop input, one run each, standstill, largest
excursion against the path -26. A 16-bit low-word decode of the W0c target
would have moved -4464. So the stored target is two's complement at `0x0019`
= 0.

PV4: `pv2-deadman`, `0x0051` = 0, record 2 speed -30 rpm (`0xFFE2`) for a
1000 ms level with the dead-man held, then +30 rpm as the control. Expected
slope ±500 counts/s.

| Drive | -30 rpm slope | +30 rpm slope | Fields restored | Folder |
| --- | --- | --- | --- | --- |
| 1 | -492 | +502 | 17 | `build/bench/2026-12-10_wb21_pv4_d1` |
| 2 | -499 | +500 | 17 | `build/bench/2026-12-10_wb21_pv4_d2` |
| 4 | -505 | +495 | 17 | `build/bench/2026-12-10_wb21_pv4_d4` |

All three PASS: negative slope within 5 %, standstill after the level,
magnitudes agree within 5 %. The PV speed word is two's complement.

`baseline-compare` on image C (`2026-12-10_wb21_ccompare`): 573 compared,
0 differ, 0 unknown.

Every `scenario.json` records image `F2F4B25A…`, the base commit `2b5f62a` and
patch v3 (firmware sources equal to v1).

## Promotion (phase C)

Both kinds passed on drives 1, 2 and 4 and are promoted together (D10, D18):

- Code: `segment position N set target VALUE` takes -`0x0FFFFFFF`..
  `0x0FFFFFFF`; outside is `invalid` before TX; word order 1 or unknown stays
  `unsupported`. PV record speed takes -3000..3000. PT speed stays
  non-negative, and a negative START word is still refused
  `SEGMENT_SIGN_UNRESOLVED`. The `record_sign_unqualified` arm refusals are
  removed; the arm takes the expected direction from the stored sign.
  `absolute` PT stays refused `pt_absolute_unresolved`.
- `caps`: `segment_pulse_claim` `order_0_signed`, `negative_pv_speed`
  `twos_complement`, `negative_segment_speed_encoding` `start_speed_unresolved`.
- Ledgers: the PT pulse `write_constraint` and the sixteen FC10 window evidence
  entries in `ess_rs_registers.json`, and `stored_position_pair_write` and
  `stored_speed_write` in `ess_rs_operations.json`. The generated C++ tables
  are unchanged (`generate_ess_registers.py --check`).
- Docs: segments, input start, pair writes, API/CLI coverage, CLI contract,
  README, AGENTS scope line and FC10 window text, backlog, roadmap, CHANGELOG.

The promotion commit's firmware sources equal the candidate's; its image is
flashed before phase D.

## Phase D

Pending: P11, P9s, P3s, PV3n, restoration, `baseline-compare`, 01's short
regression and prompt 20's M2 refusal check on the promoted image.

## Relay operations

From the bench `ons` counters since each image's boot: image V (B1) added none
(selectors off); image C added 3 `relay2` operations (one PV4 run per drive)
and none on `relay1`. Total added so far: 3.

## Open items

- The segment read reply still reports `"paired_write_supported":false` and
  `"signed_encoding":"unresolved"` for PT records. Both are stale since wired
  bench 13; they were left unchanged so that the promoted image equals the
  candidate. Fix in a later change with its own image.
- Absolute PT, word order 1 and the START speed sign remain unmeasured and
  refused.
