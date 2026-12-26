# Wired bench 21: signed stored PT targets and PV speeds, 10 December 2026

[Prompt 21](../archive/prompts/ess_wired_bench/21_signed_stored_records.md) under
[COMMON](../archive/prompts/ess_wired_bench/COMMON.md) and the unattended rules after
the owner's return (D19). Gate G2. State: **Done**. The `pt2-deadman` PT
layout gave X3 to a drive-side dead-man stop, and B1 credited it on drives 1,
2 and 4. On the uncommitted D18 candidate, W0b, W0c and PV4 passed on all
three drives, so both kinds are promoted (`ceeecab`, CI green): stored PT
targets are two's complement within -`0x0FFFFFFF`..`0x0FFFFFFF` at word order
0, and PV record speeds two's complement within -3000..3000. On the promoted
image P11, P9s, P3s and PV3n passed, the short regression and M2 passed and the
final `baseline-compare` was 573/573.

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

Promotion commit `ceeecab`; exact-commit CI run 48546864655: success (idf,
arduino, native gcc, native clang). Its firmware sources (`src`, `include`,
`examples`) equal candidate patch v1 file for file.

## Phase D (image P)

Image P: Arduino `bench_s3_load_timer` built from the `ceeecab` sources,
SHA-256 `0354396ddf44b85438c2a9be09792b4f0408bfe4f6cccace43628278d1ade451`
(native ESP-IDF build `0b162df1cb5dd2bb6d92080446632de2299f6e0f8442926482b8900cfe022e77`,
built, not flashed). The hash differs from image C because the build embeds
its time; the sources are equal. Before-flash check on C and after-flash check
on P passed. The phase D cases came with harness commit `7ee41c3` (P11, P9s,
P3s and PV3n, evidence estimate for table and group cases).

| Case | Setup | Result | Folder |
| --- | --- | --- | --- |
| P11 | `pin3`, drive 1 records 1-8 = -400·N at 60 rpm, records 9-16 = -1500 at 15 rpm | PASS 8/8: -399, -801, -1201, -1600, -2000, -2401, -2801, -3201; each one run, no further start | `build/bench/2026-12-10_wb21_p11` |
| P2r | Same session | PASS: `arm segment ... absolute` refused `pt_absolute_unresolved`, no operation, no trigger ON | `build/bench/2026-12-10_wb21_p11` |
| P9s | Group of 1, 2, 4: +400·N (60 rpm), -400·N (90 rpm), +300·N (120 rpm); sentinels -1500, +1500, -1500 | PASS 24/24; drive 2 moved -400 to -3200 exactly, drive 1 +2401 on record 6 | `build/bench/2026-12-10_wb21_p9s` |
| P3s | Every P11 and P9s run | PASS: no run moved a sentinel | both folders |
| PV3n | `pv2-deadman`, `0x0051` = 1, record 2 = -30 rpm, 50 ms edge, dead-man lapse at 0.5 s | PASS on drives 1, 2, 4: -355, -354, -352, stop input observed, `velocity_stopped` before the prepared stop at 2 s | `build/bench/2026-12-10_wb21_pv3n_d1`, `_d2`, `_d4` |

Restoration: each session restored every field it planned (41, 123 and
17 × 3) and checked it equal to the baseline. Evidence used: 12535 records
(P11) and 31913 (P9s, at the 100000-record / 64 MiB limit).

Regression on image P:

- `baseline-compare` after phase D (`2026-12-10_wb21_dcompare`): 573/573.
- 01's short regression R (`2026-12-10_wb21_dshort`): the three single-drive
  +1000 moves stopped at about +480 with `stop fast`, but the staged group move
  was refused before TX, `start_speed_relation`. The PT sessions' restoration
  of the profile words revokes each drive's start-speed relation until a
  controller restart, and a group move cannot state one. This is the known
  behavior in the backlog ("Wired soak") and standalone 18 G2, not a
  regression. Interlocked reset: `baseline-compare` 573/573
  (`2026-12-10_wb21_rcompare`), before-flash check PASS, RTS reset (uptime
  3.3 s). Rerun `2026-12-10_wb21_dshort2`: R PASS (stops at +472, +493, +488;
  group move observed on all three), 22/22 restored.
- Prompt 20's M2 (`2026-12-10_wb21_m2m3`): `io set y0|y1 11` on drives 1, 2
  and 4 refused `unresolved`, runner `started` 448 before and after each.
  M3: loop task stack free 9,972 bytes, internal heap minimum 331,872.
- Final `baseline-compare` (`2026-12-10_wb21_final`): 573 compared, 0 differ,
  0 unknown.

## Relay operations

From the bench `ons` counters since each image's boot: image V (B1) none
(selectors off); image C `relay2` 3 (one PV4 run per drive); image P before
the reset `relay1` 8 and `relay2` 11 (P11 and P9s select records 1-8 on PIN0
and PIN1; PV3n uses PIN0 once per drive), none after the reset. Total added by
wired bench 21: `relay1` 8, `relay2` 14.

## Ending state

Image P on COM13 (after the RTS reset). Drives 1, 2 and 4 at addresses 1, 2
and 4, 115200 8N1; enabled, stopped and alarm-free; `baseline-compare` 573/573
equal; bench outputs off; COM13 closed. No save or communication-setting write
was made. The phase D restorations revoked the start-speed relations again
(R's own restoration included), so the next group move needs a controller
restart first.

## Open items

- At `fa68a24` the [segment report](../../examples/probe_cli/ProbeConsole.cpp)
  still emits `"paired_write_supported":false` and
  `"signed_encoding":"unresolved"` for the raw record. As general PT
  capability statements these conflict with the order-0 pair setter
  from wired bench 13 and signed target support from wired bench 21.
  A raw record alone cannot establish the active word order.
- Absolute PT, word order 1 and the START speed sign remain unmeasured and
  refused.
