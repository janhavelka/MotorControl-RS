# Standalone 04: paired values and wire forms, 30 November 2026

[Prompt 04](../prompts/standalone/04_paired_values.md) under the standalone
[execution contract](../prompts/standalone/execution_contract.md), findings Q01
and N06, run as unattended queue prompt 5. State: **Partial**. This is a
disposition with a native-test gap check. No bench run: the owner is absent
(D15) and no serial port was opened.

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
and the sixteen stored targets. All 18 now have a promoted typed setter at
`0x0019` = 0. None is still guarded.

## Per-pair disposition

Order means the `0x0019` value. "Raw" means the words read back exactly.
"Drive-reported" means a drive result that depends on how the drive interprets
the words.

| Pair / window | Order | Storage (raw) | Order witness (drive-reported) | Sign witness (drive-reported) | Atomicity | Decision | Evidence |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `0x000A/0B` current position | n/a | read only | p8/p30 inference; moves agree | HW-13: negative feedback as two's complement on `0x0029` | n/a | No write form (read-only) | [pair policy](../ess_pair_writes.md) |
| `0x0024/25` active target, FC10 `0x0024/2` or containing `0x0021/5` | 0 | repeat-motion `0x0024/2` case | Moves land on the target (p8, p70 example; routine bench moves) | HW-13 (`0x0029`) | Not documented, not measured | Production (typed move sequence) | [positioning](../ess_position.md), [Nov audit HW-13](2026-11-02_standalone_promptset_audit.md) |
| same | 1 | P3: not applied within a power cycle (P3D) | none | none | as above | Refused before TX for every pair write; after save and restart: prompt 17 | [wired bench 10](2026-11-19_wired_bench_10_paired_value_encodings.md) |
| `0x0035/36` home offset, in containing `0x0031/6` only | 0 | E1 staged words acknowledged | E1: +500 end coordinate `[0,500]`; swapped would be `0x01F40000` | E1: -500 end `[65535,65036]` | as above | Production: method 35 + aux 6; moving methods with aux 0-11 (wired bench 12) | wired bench 10 E1, [homing](../ess_homing.md#nonzero-home-offset) |
| same | 1 | E1 staged `[500,0]` | Offset does not follow `0x0019` = 1 | none | as above | Refused (prompt 17) | wired bench 10 E1 |
| standalone `0x0035/2` | any | none | none | none | as above | Unreviewed; refused (no standalone offset write) | [pair policy](../ess_pair_writes.md) |
| `0x0037/38`, `0x0039/3A` soft limits, FC10 `0x0037/2`, `0x0039/2` | 0 | P1 (drive 4), P4 (drives 1, 2) | E3: stopped at +332 against +300; swapped would be `0x012C0000` | E3: stopped at -332 against -300 | as above | Production, signed, native position increments (D10) | wired bench 10 P1, P4, E3, R10 |
| same | 1 | P3 (drive 4) | none (P3D) | none | as above | Refused (prompt 17) | wired bench 10 P3 |
| 16 stored PT targets `0x0060 + 6(n-1)/2` | 0 | P2 (all 16, record 1 also -500), P4 record 1 | W0a: record 1 `[1,0]` moved +65536..+65538 on drives 1, 2, 4 | **none: W0b not run** | as above | Production for 0..`0x0FFFFFFF` (D10); negative refused before TX | wired bench 10 P2, P4; [wired bench 13](2026-11-19_wired_bench_13_pt_segments.md) W0a |
| same | 1 | P3 record 1 | none | none | as above | Refused (prompt 17) | wired bench 10 P3 |
| Spans: four-word limit span, five- or six-word record, halves, FC06 on any half | any | none | none | none | n/a | Refused by codec policy | `testWritePolicyBoundaries`, `testPromotedPairWindows` |

Raw readback proves storage only. The drive-reported witnesses (E1, E3, W0a)
cover only image `0x4EEA`/`0x0029`, order 0, and the cases listed. FC10
atomicity, rollback and partial-failure behavior are not documented and not
measured for any window. After an exception, timeout or bad echo the library
treats the parameters as unknown and never replays the write.

## N06 disposition

N06 (`homing_nonzero_offset`) is resolved for order 0 on firmware `0x0029`:
E1 measured high word first and two's complement, and production supports a
nonzero offset for method 35 with auxiliary 6 and, since wired bench 12, for
the moving methods. Still open: order 1 after a save and restart (prompt 17).
Offsets with switch methods need the switch fixture (stage 05). The standalone
`0x0035/2` window stays unreviewed. Stage 05 owns any further implementation.

## Acceptance-list test map

| Acceptance item | Soft limits | Stored targets | Home offset |
| --- | --- | --- | --- |
| Byte-exact asymmetric values | `testSoftLimitPairs` (`0x00010002`, -500); codec `testPromotedPairWindows` | `ptTargets` (100000 = `0x0001`/`0x86A0`, record 3); codec `testPromotedPairWindows` | `testNonzeroOffset` (+500, -500, ±`0x0FFFFFFF`, staged bytes 15-18) |
| Order 0 accepted; order 1 and unknown refused before TX | `testSoftLimitPairs` (order 1 snapshot); `testReadAndPairOrder`; `paired_values_app_test` | `ptTargets` (order 1, `wordOrderKnown` false); `paired_values_app_test` | `testNonzeroOffset` (order 2 refused; the library still encodes order 1 low word first); `paired_values_app_test` refuses order 1 in the application |
| Bounds | `testSoftLimitPairs` (±`0x10000000` refused) | `ptTargets` (0 and `0x0FFFFFFF` admitted, above refused) | `testNonzeroOffset` (±`0x10000000` refused) |
| Negative accepted where proven, refused where not | -500 accepted | `ptTargets` (-200 refused `UNSUPPORTED`) | -500 and -`0x0FFFFFFF` accepted |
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
- `test/segments_test.cpp` `ptTargetReplyFailures`: the same exception,
  wrong-echo and short-reply cases on the stored target of record 3.

Before this stage the codec parser covered these cases, but the sequence level
covered them only for FC06 writes.

## Checks

| Command | Result |
| --- | --- |
| `python scripts/verify.py --mode quick --build-dir build/verify/q5_b1` | PASS, 124/124 native tests, package/source/installed consumers |
| `python scripts/generate_ess_registers.py --check` | PASS |
| `python scripts/check_ess_operations.py` | PASS |
| `python scripts/check_repository.py` | PASS |
| `python scripts/check_promptset.py` | PASS |
| Arduino and IDF firmware builds | Not run: nothing under `src/`, `include/` or `examples/` changed |
| Bench | Not run (D15, none needed) |

## Remaining gates

- **W0b (owner):** sign witness for stored targets. It needs a drive-side stop
  on a free terminal, so it is deferred to the owner's return (wired bench
  README, row 13). Negative stored targets stay refused until then.
- **Prompt 17 (restart, owner):** whether `0x0019` = 1 takes effect after a
  save and restart. Order 1 stays refused for every pair write.
- **Vendor:** FC10 atomicity and partial-failure semantics; the meaning of
  order 1; the home offset missing from p30.
- **Stage 05:** offsets with switch methods (switch fixture).

## Open items

- `0x0024/25` at order 0 has no deliberate asymmetric order witness like E3 or
  W0a. Routine moves and HW-13 already depend on it. Minor.
- Pair restoration has no dedicated harness test for a failed restore; it
  relies on the setter's mismatch and failure reporting. Minor.
- The home offset's order-1 encoding (low word first) is still reachable
  through `offsetOrder` in the library. It is refused only by the application
  and qualification facts, not by `prepareHome`. Minor; prompt 17 decides.

## Commits and CI

The lead owns Git and CI; this session made no commit, push or dispatch.
