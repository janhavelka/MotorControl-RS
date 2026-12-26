# Three ESS core gaps on the existing bench, 4 December 2026

Scope: the framework-independent ESS core, with the standalone owner, console
and harness changed only to exercise it. Drives 1, 2 and 4 on COM13
(ESS23-RS20, `0x4EEA`/`0x0029`). FieldCore-node was not touched. Rules: root
AGENTS and the wired bench
[COMMON contract](../archive/prompts/ess_wired_bench/COMMON.md), including the owner
absence rules (no save, factory restore or communication write).

| Block | Commit | Code | Bench |
| --- | --- | --- | --- |
| 1. Input-start result (A2-F8 remainder) | `739323c` | Done | A12 and regression PASS |
| 2. N05 position replacement | `66b030f` | Tests and determinations | Interrupt regression PASS; timing measured |
| 3. T14 read of `0x003B/2` (D8) | `9147703` | Done | Read on drives 1, 2, 4 |

## 1. Input-start result

A `STOPPED` result kept the stop observation but could hide that the start was
never observed. The result now reports `start` (`observed`, `unconfirmed`,
`not_evaluated`, `none_seen`) from the attribution witnesses, whatever the
outcome. A stop recorded while armed now ends the context `STOPPED` with start
`not_evaluated` instead of running to the armed deadline. The core refuses an
ON after a recorded stop, and the owner refuses such a trigger before any port
call. Native tests cover a stop before any start evidence, after a witnessed
start and during an incomplete window, and the speed tail (RUNNING clear while
the speed word is nonzero): completion waits for the first speed-0 sample, and a
window closing inside the tail ends `DEADLINE` with the start evidence kept.

Bench on image N:

- **A12** (new wired case, serial `stop fast` while armed on drive 4, NA-abs,
  arm P0+1000): session `done`, outcome `stopped`, start `not_evaluated`,
  execution `not_observed`. The later `arm trigger` was refused `unavailable`
  `not_armed` with no bus traffic and no `mosfet1` ON; drive 4 stayed at
  3,855,970. Sent PASS, drive-reported PASS.
- **B2** rerun (`group_stop_armed`, group stop about 1 s into an
  input-started group move): `stopped` with start `observed`, the case the
  change targets. PASS.
- `start_relative` (A2) and `stop_input` (A7): PASS, outcome `attributed`,
  start `observed`.

Not covered on the bench: the L4 refusal of a trigger that races the
conclusion (session still armed when the stop is recorded). A12 met the
already-concluded session, so the refusal was `not_armed`. The race path is
native-tested only.

## 2. N05 position replacement

Code is unchanged; the route stays ACK-only with exact final-position matching.
Added native coverage:

- `original_stopped` at every waiting point, and target id/address variants;
- the witness freshness boundary: the witness expires before the sample age
  decides (`storedPositionCurrent` true at `expires-1`, false at `expires`);
- a final position one increment short stays `OBSERVATION_LIMIT` /
  `NOT_OBSERVED` with the observed position kept.

Determination: an explicit `read state` right before `position interrupt`
narrows the race, and the route already decides on that newer sample. No
automatic pre-trigger read is added: it cannot close the race after the last
sample and does not attribute completion.

Measured on image N for that window: MOTION is the first of the three FC03
steps of `read state`. A whole `read state` took 26.6-34.7 ms (median 27.1 ms,
84 reads in the interrupt session; request start to service), and one 2-word
FC03 owner transaction took 6.1-6.3 ms (T14 below). The window after an
explicit read is therefore about 20-30 ms, against 83-184 ms since the last
observer poll in [standalone 03](2026-11-29_standalone_03_n05_evidence.md).
The earlier estimate in [ess_position.md](../ess_position.md) (reply plus
trigger, about 2-3 ms) left out the two later steps and is corrected there.

Interrupt regression (`interrupt`, I1, relative 3000, interrupt at about 1 s):
drive-reported PASS, recorded.

## 3. T14: D8 read of `0x003B/2`

**Manual.** Function manual physical page 73 (printed 71) lists `0x003B`
collision return threshold (50-4000, default 200) and `0x003C` collision return
current percentage (20-100, default 50), with no access marker. Documented
range and default; access unknown before this run.

**Admission.** The ledger gained `experiment_reads: [0x003B/2, D8, page 73]`.
The generator requires D8, a documented non-reserved row with unspecified
access for every word, and no split pair, and emits `isExperimentRead`, the
harness window and a catalogue table. `canRead`, `isReadRangeValid`, the
ordinary FC03/FC06/FC10 builders and every write still refuse both words.
`buildExperimentRead` builds exactly that request; replies use the ordinary
checked `parseRegisters` (address, function, byte count, CRC, exception).
The passive traffic decoder accepts the exact window only.

**Route.** `experiment-read [address]` in the standalone console runs through
the ordinary owner with its own request check. It reports raw TX/RX and the
words or the exception code, sends no retry and leaves the model cache alone.
The harness checks the window, both frames and the decoded words. Native tests:
exact frame, refused neighbours and subsets, broadcast and 248, output
untouched on refusal, words, wrong count, wrong address, exceptions 1-4, the
owner route with words, exception 2 and a wrong count, console parity.

**Result** (`t14_n`, after the post-flash check and baseline compare, one read
per drive, preceded by `read-identity` and `probe`):

| Drive | Identity | TX | RX | Words | Duration |
| --- | --- | --- | --- | --- | --- |
| 1 | `0x4EEA`, `0x0029`, node 1 = DIP 1 | `0103003B0002B5C6` | `01030400C80032FA18` | 200, 50 | 6,265 µs |
| 2 | `0x4EEA`, `0x0029`, node 2 = DIP 2 | `0203003B0002B5F5` | `02030400C80032C918` | 200, 50 | 6,268 µs |
| 4 | `0x4EEA`, `0x0029`, node 4 = DIP 4 | `0403003B0002B593` | `04030400C80032AF18` | 200, 50 | 6,126 µs |

All three answered with normal replies, no exception; the words equal the
printed defaults, while `0x0122/0x0123` read 0/0 in wired bench 15. This is
read access evidence for this model, firmware and settings only. It does not
establish the words' meaning, their write access or any relation to
`0x0122/0x0123`. No write was sent.

## Bench record

**Image N**: Arduino `bench_s3_load_timer`, built from the tree committed as
`9147703`, SHA-256
`68FB06D2992E4C5B549363EA330987999D53EDEDA28E5E354F7915B8C457BFD2`. The native
IDF image of the same commit was built by CI only and not flashed.

| Step | Result |
| --- | --- |
| Running image before the flash | LC57BK stage 02b candidate (`d604d1c`, `9161938C…89772`), version 1.0.0; see the note below |
| Baseline compare before the flash | 573/573 equal |
| `before_flash_check` | PASS; drives 1, 2, 4 stopped, I/O `[0,1,2,3,0,…]` |
| Flash (esptool, MAC `3c:0f:02:cd:6b:98`) | four regions written and verified |
| Post-flash check, baseline compare | PASS, 573/573 |
| M2 (six `io set` refusals, `started` unchanged) | PASS |
| M3 at boot | stack free 11,140 bytes, internal minimum 331,872 |
| T14 | as above |
| `group_stop_fast` x1 (seed 8405) | PASS, 0 anomalies |
| A12 | PASS (sent, drive-reported) |
| `start_relative` x1 (8401), `stop_input` x1 (8402) | PASS |
| `group_stop_armed` x1 (8403) | Refused before TX, see deviation |
| Interlocked reset (compare 573/573, check PASS, RTS) | uptime 3,300 ms, stack free 11,664 |
| `group_stop_armed` x1 (8413) | PASS |
| `interrupt` x1 (8404) | PASS (recorded) |
| M3 after the regression | stack free 9,348 bytes, 0 failed |
| Final baseline compare | 573/573 equal |
| `bench_records.py check` | PASS for every run folder except the refused B2 run (FAIL as recorded) |

Record error: the part A run folders (`2026-12-04_wb20_gapscompare_before_n`,
`flash_n/preflight*`) name image P (`cc767f6`) as the running image. The board
actually ran the LC57BK stage 02b candidate installed on 1 December
([progress](../prompts/lichuan_lc57bk_rs485/progress.md#controller-memory-and-ess-regression));
the `version` reply carries no commit. Both checks read the drives, so their
verdicts do not depend on the image; only the image label in those records is
wrong.

Stack free after the regression (9,348 bytes) is lower than image L's 10,868,
with a different case set (A12, `stop_input`, two group sessions); K1 on image
J ended at 8,736. The 16 KiB task stack has not been exceeded.

**Deviation: B2 refused before TX.** The first `group_stop_armed` arm was
refused `unavailable` `move_readiness` (drive 1) twice, with no frame sent and
all drives stopped. Diagnosis by reads only (`relation_diag.py`, `group set`,
`group show`, `group clear`):

- the first session, `group_stop_fast`, ended by restoring the profiles of
  drives 1, 2 and 4 (`motion-profile stage 100 100 60 0 5000 0 N`);
- after the refusal, `group show` reported `start_speed_relation_required`
  true on all three members; group arms cannot supply that relation;
- after the interlocked reset all three read false and B2 passed; after B2's
  own end they read true again.

Cause: run order. A wired soak session that ends with profile restores revokes
the start-speed relation of every restored drive, including a group session's
own end. This answers the open question in
[hardware_bench.md](../hardware_bench.md) from 29 November. The firmware
refused by design; no code change. The backlog item on the soak driver's
relation check carries this evidence.

**Ending state**: drives 1, 2 and 4 enabled, stopped and alarm-free; baseline
compare 573/573; bench outputs off; nothing saved; no communication-setting
write; RAM only. The start-speed relation of 1, 2 and 4 is revoked (the last
group and interrupt sessions restored profiles), so the next group session needs
an interlocked reset first. Relay operations added: 0 (relay1 124, relay2
521). COM13 closed.

Evidence folder: `build/bench/2026-12-04_ess_gaps/` (scripts `run_a.sh`,
`run_c.sh`, `run_d.sh`, `t14.py`, `relation_diag.py`; outputs `run_c.out`,
`run_d.out`, `t14_n/`, `diag_b2/`, `flash_n/` and one run folder per case).

## Checks

- Focused native and Python tests per block, then
  `python scripts/verify.py --mode quick` on the final tree: PASS (offline
  bundles, native build and tests, package, source and installed consumers,
  codec symbol checks).
- `python test/generator_test.py`, `scripts/generate_ess_registers.py --check`
  (in quick verify), `bench_probe_test`, `bench_scenarios_test`: PASS.
- CI "Verify core and firmware" run 47345209143 on `9147703` (the head of the
  three code commits): arduino, idf, native gcc and native clang success. The
  report commit changes documentation only.
- `repository_check_test`, `promptset_check_test`, `coverage_matrix_test`,
  `operations_inventory_test` on the documentation update: PASS.

## Follow-up

| Item | Missing measurement or prerequisite |
| --- | --- |
| Meaning of `0x003B/0x003C` and relation to `0x0122/0x0123` | A mechanical hard stop on one shaft for collision homing (owner, G3, deferred until return) |
| Write access of `0x003B/0x003C` | A new D-decision for a bounded write experiment with a restore route; none tried |
| N05 race after the last sample | Not closable by reads; needs a drive-side completion witness for the replacement (none documented) |
| N05 staging isolation while moving | A witness that staging during motion does not change the running move |
| L4 trigger-race refusal on hardware | [A13](2026-12-04_owner_session.md) later refused the trigger on drive 4 without an ON edge. |
| Exact final-position matching (K-01) | The [camera](2026-12-15_camera_campaign.md#endpoint-offset-e1) later measured free-shaft travel. Exact matching remains the missed-RUNNING rule. |
| Soak driver relation check | Added in `5493fbc` and [checked on the bench](2026-12-04_owner_session.md) before the first group write. |
