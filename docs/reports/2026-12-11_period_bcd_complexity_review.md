# Period B, C and D complexity review

Date: 11 December 2026, after release 1.1.0. Unattended queue rows 20 (period B:
ESS core, application, console and harness since `a308b89`), 34 (period C: Lichuan
shared integration and LC57BK) and 47 (period D: TL57 stages 01-06). Owner direction
of the same day: wiring and hardware changes are deferred; the bench regression ran
on the existing wiring. Status: eleven agreed items done with no behavior change
except the documented `caps` correction; review fixes applied. Full
verification, both firmware builds and CI pass on `cb42414`; the short bench
regression passed on its Arduino and IDF images, final 573/573 equal.

## Review summary

Three independent read-only reviewers (one per period) listed candidates against
`bdadc1c`; the lead agreed eleven, split by disjoint file sets for three
implementers. The step request change used existing exact-frame and echo tests (F1 below).

| Item | Period | Change | Commit |
| --- | --- | --- | --- |
| B-D1 | B | `Console::startTracked`: the shared ending (slot check, `beginWork`, host start, `track`, reply) of nine ESS console routes | `db55d40` |
| B-D2 | B | `Console::action` takes its reply kinds from `ADMITTED[]`, `SETTING_REFUSALS[]` and `readKindField`, replacing three long `strcmp` chains | `db55d40` |
| B-D3 | B | `essStepRequest` fills the bus request of a prepared action, move, velocity, home, driver or communication step | `f3ea4dd` |
| B-D4 | B | `caps`: `persistence_operations` lists only `save`; `persistence_refused_operations` names `factory_restore` (behavior change, documented) | `db55d40` |
| B-D5 | B | Input-start preflight refusal test also rejects added reads (period A audit F1) | `f3ea4dd` |
| C-D1 | C | `Console::trailingAddress` for six LC57 and two TL57 routes | `db55d40` |
| C-D2 | C | LC57 position, home, settings and velocity routes use `startTracked` with the profile id and, for position and home, the refusal mapping | `db55d40` |
| C-D3 | C | `lc57BindFacts` binds the LC57 position, velocity, home and settings prerequisites | `db55d40` |
| D-D1 | D | The fifteen programmatic TL57 copy, acknowledge and cancel functions call three templates through per-kind accessors | `f3ea4dd`, test `66752a1` |
| D-D2 | D | TL57 `Binding.h`: `invalidEnvelope`, `sampleState`; `decodeState` without the position copy | `69303f6`, `cb42414` |
| D-D3 | D | TL57 named registers, control bits and auxiliary words; one `saturatingAdd` | `69303f6` |

Left out of the helpers because their endings differ: `releaseAfterStopRoute`,
`simpleMotionRoute`, `actionRoute` (stop slot), the broadcast, unconfirmed and entry
routes, `lc57ActionRoute` and `lc57ReadRoute` (unconditional `beginWork`), the ESS
optional-address forms (they reply `invalid_arguments`), `tl57-jog`, `tl57-read` and
the family probe; `admitStep` (typed read work has no `reg`, `write` or `value`).

Backlog leftovers: the `motionProfileRoute`/`homeRoute` ending, audit F1, the M-12
step requests and the `caps` row are done. The `checked` harness copies (base class
for about eight lines) and the console-versus-export admissions (one admission path
by design) are closed unchanged. The large console frames and the move of production
CRC expectations into `test/TestCrc.h` stay deferred. [R-13](2026-12-11_r13_home_refusals.md)
was subsequently resolved with named diagnostics and unchanged admission.
Rejected: merging the `advance*` outcome ladders or service events, templates for the
LC57 programmatic functions, sharing status triplets, splitting evidence formatters,
cross-family envelope or validator sharing, the rest of M-12 (mass reformatting,
`ESS::`/`Ess::` rename). Minor items are in the
[backlog](../backlog.md#period-b-d-complexity-review).

## Independent review of the diff

OpenAI audit `aud-20261211-144242-44dfe8` (Astra, complex) on `13df573..66752a1`:
`minor_issues`, no behavior regression found. It confirmed the reply-kind lists,
start ordering, refusal handling, binding rules, request fields, TL57 constants and
arithmetic against the removed code.

| Finding | Lead assessment | Action |
| --- | --- | --- |
| F1 changelog claimed new tests for the step requests | Agreed: the existing app suites check exact frames and echoes; no new test | Changelog wording fixed (`cb42414`) |
| F2 freed-slot case checks only `ok:true` | Partly: parity transcripts cover the full replies | Backlog |
| F3 valid trailing addresses not observed | Minor | Backlog |
| F4 binding test varies only the coordinate generation | Minor | Backlog |
| F5 TL57 overlap tests advertise a span past the context | Agreed: a regression would read outside the object | Span inside the context (`cb42414`) |
| F6 `decodeState` lost its compile-time bound | Agreed | `sampleState` takes an array reference and asserts `STATE_WORDS` (`cb42414`) |
| Q1 refusal string lifetime | `positionRefusal` returns static literals | None |
| Q2 `JogPhase::START` equals 5 | Yes (sixth enumerator) | None |

## Stack frames

Arduino `-Os`, `-fstack-usage`, `bench_s3_load_timer`; base `13df573`, after
`66752a1`, confirmed unchanged on `cb42414`. No frame of 256 bytes or more grew. `admitLc57Home` 1,280 to 1,232 and
`admitLc57Settings` 944 to 896 bytes; `motionProfileRoute` (960), `homeRoute` (704),
`velocityRoute` (704) and `moveRoute` (688) no longer split a `.part` clone, with the
same size. The largest console frames are unchanged: `reportTraffic` 1,424,
`debugRoute` 1,024, `genericRoute` 1,008, `stopRecoveryEvidence` 832.

## Verification

All on `cb42414`, built from its `git archive`:

- `scripts/verify.py --mode full --firmware idf`: PASS (native 170/170 tests,
  package, consumers, native ESP-IDF 5.5.5 builds).
- Arduino `bench_s3_units`, `bench_s3_probe`, `bench_s3_load_poll`,
  `bench_s3_load_timer`: PASS (pioarduino 55.03.311, framework 3.3.11).
- CI run 48806685113: success. Every commit of this work had a green run.

The first Arduino builds failed in the shared PlatformIO folder `C:\pio`:
projects pinned to pioarduino 54.03.20 and 55.03.311 replace each other's
`framework-arduinoespressif32` package, and one reinstall could not delete a
file another process held. The passing build used a private copy of the
55.03.311 packages (`PLATFORMIO_PACKAGES_DIR`) with the same versions. No
project file changed.

## Bench regression

Existing wiring, drives 1, 2 and 4, COM13. Image X: Arduino
`bench_s3_load_timer` of `cb42414`, SHA-256 `90AAE71E…4C1C20`. Native IDF
image of the same commit: `65318158…CCE1DB`.

| Case | Image | Result |
| --- | --- | --- |
| Before the flash | W | `baseline-compare` 573/573 equal (`2026-12-11_wb21_bcdbefore`) |
| B01 | X | PASS: `quick` on 1, 2, 4 |
| B04 | X | PASS: `stop normal` and `stop fast` acknowledged on 1, 2, 4; each stopped, speed 0, alarm 0 |
| B05 | X | PASS: `actions` on drive 1, ends enabled |
| B06 | X | PASS: 5/5 setters refused `qualification_required` (`input_facts_required`) before TX; observed counter unchanged |
| B07 | X | PASS: `moveby 100` complete (+100 counts), profile restored. The `stop` scenario: running seen, `stop fast`, the move ends `cancelled`; its markers equal the release run |
| B08v | X | PASS: move 1 +5000/+5000/+4999 complete; move 2 stopped by `group stop normal` after 1.7 s, every member's stop observed; +6498/+6485/+6472 over both moves; all stopped, enabled, alarm 0. The script's state summary prints `None` as in the release run |
| B09 | X | PASS (`2026-12-11_wb01_bcdiomap`) |
| B10 | X | PASS on drive 4 (`2026-12-11_wb01_bcdy0map`), Y0 and custom restored (RAM) |
| B11 | X | PASS: drive 1 archive exported and staged back `unchanged`, `not_transmitted`. The sampled frames were FC03. The raw tap listed 9 frames here and 8 in the release run; both runs observed 120 records and dropped 39, so the list is a sample (see the raw debug drops backlog row) |
| Route smoke | X | `read identity\|config\|state`, `velocity read`, `home read`: `read_kind` and terminal OK. `motion-profile read` then `inspect`: session OK, `[30,100,100,60,0,5000]`. `caps` shows the two persistence fields. LC57/TL57 trailing addresses 0, 248, 300: `invalid_address` 5/5. `lc57 position`/`lc57 home` without facts `unsupported`, `tl57 move` `invalid`; `started` stayed 706 over these eight commands |
| M3 | X | 706 frames, 0 failed, 0 timeouts; internal heap minimum 331,872 bytes; stack free 9,940 bytes (as in the release) |
| B12 | IDF | PASS: `quick` 10 on drive 1; `baseline-compare` 573/573 equal (`2026-12-11_wb21_bcdidf`) |
| Final | X (reflashed) | `baseline-compare` 573/573 equal (`2026-12-11_wb21_bcdfinal`) |

Not run: B02 and B03 (the final compare covers B02; B03 is report only), M2,
and the release's FC10 staged group moves. Writes: stops, release/enable and
profile staging/restore on drive 1, group move starts, Y0 and custom on drive 4
(RAM, restored). No save or communication write.

Ending state: image X on the board; drives 1, 2 and 4 at addresses 1, 2 and 4,
115200 8N1, enabled, stopped and alarm-free; outputs off; COM13 closed. Evidence
is under `build/bench/2026-12-11_bcd/` (not tracked).
