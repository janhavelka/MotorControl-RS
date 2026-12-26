# Standalone 04: paired values and wire forms, 30 November 2026

[Prompt 04](../archive/prompts/standalone/04_paired_values.md) under the standalone
[execution contract](../archive/prompts/standalone/execution_contract.md), findings Q01
and N06, run as unattended queue prompt 5. State: **Partial**. This is a
disposition with a native-test gap check. No serial port was opened.
The tables describe the November implementation and test suite.
[Wired bench 21](2026-12-10_wired_bench_21_signed_records.md) later
qualified negative stored targets at order 0. [Session 2](2026-12-05_owner_session_2.md)
observed swapped position words after a save and restart at order 1.

## Scope

Wired bench 10 and 13 already did the stage's work under wired bench decisions
D4 and D10 ([pair policy](../ess_pair_writes.md)). The D4 `0x0060/2` experiment
ran as wired bench 10 P2-P4; wired bench 13 removed its experiment route, and
this stage did not rebuild it. This report:

1. recounts the writable pairs and gives the disposition of each;
2. maps the prompt's acceptance list to native tests and adds the missing
   ones;
3. keeps raw readback, drive-reported meaning and atomicity separate.

## Recount

The ledger (`docs/reference/ess_rs_registers.json`) has 21 pairs. `0x000A/0B`
(current position) is read-only, which leaves **20 writable pairs**: the active
target `0x0024/25`, the home offset `0x0035/36`, two soft limits and sixteen
stored PT targets. The **18 guarded setters** named by Q01 were the two limits
and the sixteen stored targets. In this build all 18 had typed setters at
`0x0019` = 0. Its stored target setters admitted only non-negative
values. [Pair policy](../ess_pair_writes.md) covers the signed update.

## Per-pair disposition

Order means the `0x0019` value. "Raw" means the words read back exactly.
"Drive-reported" means a drive result that depends on how the drive interprets
the words.

| Pair / window | Order | Storage (raw) | Order witness (drive-reported) | Sign witness (drive-reported) | Atomicity | Decision | Evidence |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `0x000A/0B` current position | n/a | read only | p8/p30 inference; moves agree | HW-13: negative feedback as two's complement on `0x0029` | n/a | No write form (read-only) | [pair policy](../ess_pair_writes.md) |
| `0x0024/25` active target, FC10 `0x0024/2` or containing `0x0021/5` | 0 | [repeat-motion `0x0024/2` case](../archive/reports/2026-10-05_repeat_motion_timing.md) (raw) | Routine moves support order 0. Exact endpoints varied | HW-13 (`0x0029`) | Not documented, not measured | Production (typed move sequence) | [positioning](../ess_position.md), [Nov audit HW-13](2026-11-02_standalone_promptset_audit.md) |
| same | 1 | P3: not applied within a power cycle (P3D) | none | none | as above | Refused before TX in the library since stage 04 c1 (typed moves, native commands, `buildWritePositionProfile`, the standalone candidate); after save and restart: prompt 17 | [wired bench 10](2026-11-19_wired_bench_10_paired_value_encodings.md) |
| `0x0035/36` home offset, in containing `0x0031/6` only | 0 | E1 staged words acknowledged | E1: +500 end coordinate `[0,500]`; swapped would be `0x01F40000` | E1: -500 end `[65535,65036]` | as above | Production: method 35 + aux 6; moving methods with aux 0-11 (wired bench 12) | wired bench 10 E1, [homing](../ess_homing.md#nonzero-home-offset) |
| same | 1 | E1 staged `[500,0]` | Offset did not follow `0x0019` = 1 within that power cycle | none | as above | Refused before TX in `prepareHome`/`checkHomeQualification` since stage 04 c1 (prompt 17) | wired bench 10 E1 |
| standalone `0x0035/2` | any | none | none | none | as above | Unreviewed; refused (no standalone offset write) | [pair policy](../ess_pair_writes.md) |
| `0x0037/38`, `0x0039/3A` soft limits, FC10 `0x0037/2`, `0x0039/2` | 0 | P1 (drive 4), P4 (drives 1, 2) | E3: stopped at +332 against +300; swapped would be `0x012C0000` | E3: stopped at -332 against -300 | as above | Production, signed, native position increments (D10) | wired bench 10 P1, P4, E3, R10 |
| same | 1 | P3 (drive 4) | none (P3D) | none | as above | Refused (prompt 17) | wired bench 10 P3 |
| 16 stored PT targets `0x0060 + 6(n-1)/2` | 0 | P2 (all 16, record 1 also -500), P4 record 1 | W0a: record 1 `[1,0]` moved +65536..+65538 on drives 1, 2, 4 | W0b had not run yet | as above | Production for 0..`0x0FFFFFFF` (D10); negative refused before TX | wired bench 10 P2, P4; [wired bench 13](2026-11-19_wired_bench_13_pt_segments.md) W0a |
| same | 1 | P3 record 1 | none | none | as above | Refused (prompt 17) | wired bench 10 P3 |
| Spans: four-word limit span, five- or six-word record, halves, FC06 on any half | any | none | none | none | n/a | Refused by codec policy | `testWritePolicyBoundaries`, `testPromotedPairWindows` |

Evidence kinds per row: `0x0024/25` order 0 is raw storage plus routine
drive-reported moves; the home offset is acknowledgement only for storage (no
readback of `0x0035/36`) plus the drive-reported E1 end coordinates; the soft
limits are raw readback (P1, P4) plus the drive-reported E3 stops; the stored
targets are raw readback for all 16 records in the D4 trial (wired bench 10
P2, record 1 also at -500; P4 record 1), drive-reported order only for record 1
(W0a, drives 1, 2, 4), and records 2-16 are D10 policy promotions from the
shared layout, not individually witnessed. Order-1 rows are raw storage (P3)
with no drive-reported witness.

## Admission per route

| Route | Order | Sign and range | Other prerequisites |
| --- | --- | --- | --- |
| Typed moves `prepareMove*`, native `PositionCommand::prepare*`, `buildWritePositionProfile`, standalone profile candidate and stage | 0 only; 1 refused before TX (`UNSUPPORTED`, `STALE_CONFIGURATION`; the builder returns 0; the candidate returns `unsupported`) | ±`0x0FFFFFFF`; negative needs `negativeTwosComplementVerified` (typed moves) | Verified units, ramps, readiness |
| Home offset in `0x0031/6` (`prepareHome`, `checkHomeQualification`) | 0 wherever the order is used (nonzero offset, or a choice other than 7); 1 refused (`UNSUPPORTED`, `UNRESOLVED_OFFSET`) | ±`0x0FFFFFFF`, signed | Offset fact, method and auxiliary policy |
| Soft limits `0x0037/2`, `0x0039/2` | 0 only (`PAIR_WRITE_UNSUPPORTED`) | ±`0x0FFFFFFF`, signed | `0x0018` known 0; written alone |
| Stored PT targets | 0 only (`PAIR_WRITE_UNSUPPORTED`) | 0..`0x0FFFFFFF` in November. Signed ±`0x0FFFFFFF` since 21 | Segment trigger policy; written alone |
| Raw FC10 codec (`buildWriteMultipleRegisters`, `validateWriteMultipleRegistersRequest`) | not checked | not checked | Wire shape and the reviewed windows only |

Reply outcomes for every typed pair write: an exception reply is a confirmed
rejection (`REJECTED`, not uncertain); a bad or short echo or a lost
acknowledgement is unknown execution (`UNKNOWN`, uncertain); an acknowledged
write with a missing or different readback is acknowledged but unverified
(`READBACK_MISMATCH` or `REPLY_ERROR`, uncertain). None is replayed.

Raw readback proves storage only. The drive-reported witnesses (E1, E3, W0a)
cover only image `0x4EEA`/`0x0029`, order 0, and the cases listed. FC10
atomicity, rollback and partial-failure behavior are not documented and not
measured for any window. After an exception, timeout or bad echo the library
treats the parameters as unknown and never replays the write.

## N06 disposition

N06 (`homing_nonzero_offset`) is resolved for order 0 on firmware `0x0029`:
E1 measured high word first and two's complement, and production supports a
nonzero offset for method 35 with auxiliary 6 and, since wired bench 12, for
the moving methods. Order-1 offset writes are refused before TX. Their
interpretation after restart remains unverified. Offsets with a switch
method ran on emulated switches
in wired bench 12 H9 (method 20, ±2000) and are production; physical switch
qualification needs a real fixture (stage 05). The standalone
`0x0035/2` window stays unreviewed.

## Acceptance-list test map

| Acceptance item | Soft limits | Stored targets | Home offset |
| --- | --- | --- | --- |
| Byte-exact asymmetric values | `testSoftLimitPairs` (`0x00010002`, -500); codec `testPromotedPairWindows` | `ptTargets` (100000 = `0x0001`/`0x86A0`, record 3); codec `testPromotedPairWindows` | `testNonzeroOffset` (+500, -500, ±`0x0FFFFFFF`, staged bytes 15-18) |
| Order 0 accepted; order 1 and unknown refused before TX | `testSoftLimitPairs` (order 1 snapshot); `testReadAndPairOrder`; `paired_values_app_test` | `ptTargets` (order 1, `wordOrderKnown` false); `paired_values_app_test` | `testNonzeroOffset` (order 1 refused before TX for method 35 with auxiliary 6, a moving method with auxiliary 7 and an offset, and a moving method with auxiliary 4; order 2 refused); `position_test`, `position_command_test` (order 1 moves refused); `paired_values_app_test` refuses order 1 in the application |
| Bounds | `testSoftLimitPairs` (±`0x10000000` refused) | `ptTargets` (0 and `0x0FFFFFFF` admitted, above refused) | `testNonzeroOffset` (±`0x10000000` refused) |
| Negative accepted where proven, refused where not | -500 accepted | `ptTargets` (-200 refused in November, signed case updated in 21) | -500 and -`0x0FFFFFFF` accepted |
| FC06 halves and unreviewed windows rejected | `testSoftLimitPairs`; codec `testWritePolicyBoundaries` (whole address domain) | codec `testWritePolicyBoundaries`, `testPromotedPairWindows` | `0x0035/2` refused in `testWritePolicyBoundaries` |
| Exception, wrong echo, short reply leave outputs unchanged | **added** `testSoftLimitPairReplyFailures`; codec `testPromotedPairWindows` (parser) | **added** `ptTargetReplyFailures` | covered by the generic home write tests (`0x0031/6` acknowledgement) |
| Partial write (first pair done, second fails) | `testSoftLimitPairs` (transport failure on the second, lost ack) | single pair per request | single window |
| Readback mismatch, swapped words | `testSoftLimitPairs` | `ptTargets` (swapped readback) | `testNonzeroOffset` (swapped or off-by-one end coordinate fails the home) |
| Failed restoration reported | Restoration is the same setter with the saved words, so the mismatch, transport-failure and reply-error cases above apply; no separate pair-restoration harness test (open item) | same | n/a (staging only) |

Added in this stage (no code change):

- `test/driver_settings_test.cpp` `testSoftLimitPairReplyFailures`: covers an
  FC10 exception (REJECTED), a wrong start echo, a wrong count echo and a short
  acknowledgement (UNKNOWN, uncertain) on `0x0037/2`. Each ends REPLY_ERROR
  with no readback words and the second pair never sent. A one-word readback
  is REPLY_ERROR, not a partial readback.
- `test/segments_test.cpp` `ptTargetReplyFailures`: exception, wrong start
  echo, wrong count echo and short reply on the stored target of record 3,
  with the same acknowledgement, effects and terminal checks.
- Both tests prefill the readback words and scalar readback and check them
  unchanged; the one-word limit readback also leaves the second pair
  `NOT_TRANSMITTED` with no further work. The stored-target upper bound is
  refused from the exact out-of-range request with its range detail.

Before this stage the codec parser covered these cases, but the sequence level
covered them only for FC06 writes.

## Checks

| Command | Result |
| --- | --- |
| `python scripts/verify.py --mode quick --build-dir build/verify/q5_c1` | see Fix round c1 |
| `python scripts/generate_ess_registers.py --check` | PASS |
| `python scripts/check_ess_operations.py` | PASS |
| `python scripts/check_repository.py` | PASS |
| `python scripts/check_promptset.py` | PASS |
| Arduino and IDF firmware builds | Fix round c1 changed `src/` and `examples/`: see Fix round c1 |
| Bench | Not run (D15, none needed) |

## Remaining gates

- W0b and W0c later passed on drives 1, 2 and 4. P11 exercised
  negative records on the production image. Absolute PT remains refused.
- The order-1 position read in session 2 did not qualify typed pair writes,
  order-1 offset handling or stored-record interpretation after restart.
- **Vendor:** FC10 atomicity and partial-failure semantics; the meaning of
  order 1; the home offset missing from p30.
- **Stage 05:** physical switch qualification (real fixture); offsets with switch methods already ran on emulated switches (wired bench 12 H9).

## Open items

- Order-1 read evidence is limited to the cases measured after restart.
  Session 2 did not qualify move, profile and segment reads as a group.
- `0x0024/25` at order 0 has no deliberate asymmetric order witness like E3 or
  W0a. Routine moves and HW-13 already depend on it. Minor.
- Pair restoration: the library has no dedicated restore route for pairs
  (`exactRestore` covers one control or tuning word). A restore is an ordinary
  typed write with the same admission and the failure reporting tested above;
  an inadmissible order still blocks restoration. A negative stored target
  within the signed order-0 contract is no longer excluded by sign.
- At order 1 the profile builder returns 0. Standalone candidate staging
  returns `unsupported` before TX (`ProfileCandidateApp.h` and
  `test/motion_profile_app_test.cpp`). Snapshot restore is also refused
  before TX.

## Commits and CI

The lead owns Git and CI.

| Commit | Content | CI |
| --- | --- | --- |
| `cd82e29` | stage a: queue row in progress (no code) | 46392933323, green |
| `dd1a7b2` | stage b: per-pair disposition, pair-reply failure tests for soft limits and stored targets, this report | 46403648911, green |
| `369485f` | stage c: order 1 refused before TX for typed moves and home offset writes, evidence kinds per pair, stronger pair-reply tests | 46417680692, green |

The closeout commit that adds the `369485f` row and marks queue row 5 complete is documentation only.

## Fix round c1

Review C and the OpenAI audit found that order 1 still reached typed moves and
the home offset, although wired bench 10 P3/E1 shows the drive reads pairs high
word first within a power cycle at `0x0019` = 1. Every typed pair write now
refuses order 1 before TX (see Admission per route). Test fixtures that ran
moves at order 1 now use order 0; tests that expected order 1 success now
expect refusal with unchanged outputs.

| Command | Result |
| --- | --- |
| `python scripts/verify.py --mode quick --build-dir build/verify/q5_c2` | PASS, 124/124 native tests (q5_c1 found the app fixtures that moved at order 1; fixed) |
| `generate_ess_registers.py --check`, `check_ess_operations.py`, `check_repository.py`, `check_promptset.py` | PASS |
| Arduino `pio run -e bench_s3_load_timer` (private build dir) | SUCCESS |
| Native `C:\esp\idf.cmd 5.5.5 -C examples\probe_idf -B C:\esp\build\q5c1 build` | PASS |
| Bench | Not run (D15) |
