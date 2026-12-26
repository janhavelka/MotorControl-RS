# Standalone 05: homing semantics, 1 December 2026

[Prompt 05](../archive/prompts/standalone/05_homing.md) under the standalone
[execution contract](../archive/prompts/standalone/execution_contract.md), findings N06,
N08 and Q07, run as unattended queue prompt 6. The method 18 experiment is
[wired bench 12](../archive/prompts/ess_wired_bench/12_switch_homing.md) item 4 (H11).
State: **Partial**. Method 18 is implemented on the positive limit. Collision
methods −1..−4 and physical switch qualification (Q07) remain open.

## Method 18

The heading, the prose and the drawn trajectory say positive limit; only the
figure captions say negative limit. The experiment tested which input the
firmware samples.

**Experiment image X** (commit `949a829`, Arduino, flag
`MOTORCONTROLRS_METHOD18_EXPERIMENT=1`, SHA-256
`C18D2067D3243EF3A527D7E2C40012B2696855B72AB9EAFBC1A358C5B457164D`). The flag
admits method 18 with both limit roles required (mask 6), so neither line
revokes the home. No production build or CI job set it. The host checker
mirrored it through the same environment variable.

**Setup**: drive 1 (`0x4EEA`/`0x0029`), baseline I/O `[0,1,2,3,0,…]`, so X1 = 2
(relay2) and X2 = 3 (relay1) as found, with no I/O write. The harness placed one
line 3000 increments ahead in the positive direction (approaching branch) or
500 behind the start (active branch), active on the positive side of its
threshold. The other line was never asserted. Native words were 16/12/100,
auxiliary 9 and the travel guard ±6000. Window-mode emulation had G = 180 ms
and D = 700 ms; the measured loop gap was at most 169 ms and the decision at
most 661 ms.

**Result** (`2026-12-01_wb12_q6h11_x_b`):

| Line | Branch | Run 1 | Run 2 |
| --- | --- | --- | --- |
| Positive (X1, function 2) | approaching | `+-`, HOMED, PASS | `+-`, HOMED, PASS |
| Positive (X1, function 2) | active | `-`, HOMED, PASS | `-`, HOMED, PASS |
| Negative (X2, function 3) | approaching | `+` through the line to the guard | same |
| Negative (X2, function 3) | active | `+` at search speed with X2 active, to the guard | same |

Both branches of the positive hypothesis passed twice. On the negative line the
drive never reversed, so the captions are a caption error.

The session checker reported FAIL: the guard-stopped trials are indeterminate
at the controller-timestamped level, and the case verdict counted them. That
rule belonged to the experiment harness, which is now removed. The trial data
gives the decision above.

**Promotion** (commit `cc767f6`):

- descriptor IMPLEMENTED with positive limit (mask 2), no index, moving, the
  mirror of method 17;
- console reason 33 `positive_limit_release`, and 18 in `caps`;
- host checkers, the operations inventory and switch case H1;
- native source vector `{…,18,0,60,0,30,0,100,0,0,0,0,0x0E,0xE3}`, and method
  18 in the admission, forbidden-input, console-parity and qualification matrices.

The experiment flag, its test and the H11 case were removed.

**Production image P** (commit `cc767f6`, SHA-256
`F41D5A33BAA307BECEB4E4C1861563303CDEACEF27BE09BBACF3A610C8D196B2`). The
ordinary route `home 18 16 12 100 zero` ran in case H1 with `--methods 18`,
twice (`2026-12-01_wb12_q6h1m18_p`). All four trials passed: approaching `+-`
and active `-`, with HOMED. Both evidence levels passed, the session verdict was
PASS, and restoration completed.

Limits: the switches are emulated from polled positions (bounded edge error, no
bounce, no electrical timing). The experiment had no drive-side dead-man stop;
the host guard ended every negative trial with `stop fast`.

## Deviations

1. **First H11 run aborted** (`2026-12-01_wb12_q6h11_x`). The host evidence
   checker refused the first method 18 home ("invalid or unimplemented method
   yielded traffic"), although the drive had completed it (`observed`). The
   console session ended and the scenario could not restore. Its session check
   failed: auxiliary 9 not restored, outputs not confirmed off, no ending reads.
   - Recovery: a separate restoration script on a fresh folder (`_restore_b`)
     turned the outputs off and stopped drives 1, 2 and 4.
   - It restored the home words `[24,120,60,100,0,0]` and auxiliary 0, and read
     I/O `[0,1,2,3,0,…]` on all drives.
   - No uncertain write was replayed.
   - The fix was the host flag mirror, plus a scenario guard that refused H11
     without the flag.
2. **Item 4 differences.** Item 4 asked for X1 = 2/X2 = 0 for H+ and
   X2 = 3/X1 = 0 for H−, at 60/30/100.
   - The run left both functions as found, so there was no I/O write (D15). It
     used 16/12/100, the wired bench 12 emulation speeds within the budget.
   - The unasserted line was never active, so it could not reverse the search.
     A configuration with that function unassigned (0) was not tested.
   - There was no dead-man stop; the guard was host-side, as in wired bench 12.

## N06 disposition

Switch-method offsets do not need a separate fixture for the encoding. Wired
bench 12 H9 ran method 20 with offsets ±2000 and auxiliary 0-11 through the same
`0x0031/6` route at `0x0019` = 0. This supports that combination on
method 20. Other methods need their own evidence. Physical switch
qualification belongs to Q07. [Owner session 2](2026-12-05_owner_session_2.md)
observed the position-word swap after restart. Offset handling at
order 1 and the standalone `0x0035/2` form remain unqualified.

## H-02 recheck

| Assumption | Evidence | Disposition |
| --- | --- | --- |
| ARRIVED/IN_POSITION not required | HW-11; wired bench 12 and this run completed on HOMED | Kept; regression retained |
| RUNNING during a moving home | Wired bench 12: every moving branch sampled RUNNING | Confirmed for the tested methods |
| HOMED falls after the trigger | Wired bench 06 measured Y0 function 3. From a homed state, method 35 gave an output pulse of about 13 ms | The serial HOMED-low duration is unknown. See [O7h](2026-12-15_existing_bench_leftovers.md) |
| Position reads exactly 0 | Wired bench 12, auxiliary 7: 10/10 (HW-06) | Confirmed for auxiliary 7 |
| Bits 5/6 | Wired bench 11 S4: set for soft-limit overtravel and clear in the tested input 2/3 cases | Limited to those observations |
| INPUT_STATUS polarity | Wired bench 05: reported after polarity (polarity 1 inverts the bits) | Resolved |
| X0-X3 power-up functions (V-01) | Wired bench 11 L1/L3: power-up X1 = 2 and X2 = 3 act | Resolved for X1 and X2; X0 and X3 not observed |
| > 10 ms input level (hardware p9) | Wired bench 09: 10 ms pulses start function 7, 5 ms do not; polling does not measure a home input | Partial |
| `0x0017` limit reaction | Wired bench 11: a limit stops motion toward it, no alarm; a home reversed on its own limit | Effect of `0x0017` during reversal was not isolated |

## Method dispositions

| Methods | Software | Bench (emulated switches) | Physical switch |
| --- | --- | --- | --- |
| 1-14, 17, 19-30 | Implemented | Wired bench 12, every branch | NOT RUN (Q07) |
| 18 | Implemented (`cc767f6`) | This run: experiment and ordinary route | NOT RUN (Q07) |
| 33, 34, 35 | Implemented | Free shaft (earlier stages) | Not applicable |
| −1..−4 | Unresolved | NOT RUN: needs a mechanical stop (G3, owner, deferred) and the vendor's negative encoding | NOT RUN |

Not run here: H10 (home start input, stays with wired bench 12) and every
physical switch fixture.

## Bench record

- COM13 only, one operator, closed at the end.
- Image L (`f0dab08`) → X → P. Before each flash: baseline-compare 573/573 and
  `before_flash_check` PASS. After each flash: post-flash check PASS and
  573/573.
- Final baseline-compare on P: 573/573 equal (`2026-12-01_wb20_q6compare_end`).
- Ending state: outputs off; drives 1, 2 and 4 stopped, no alarm, I/O
  `[0,1,2,3,0,…]`; home words and auxiliary at baseline. Nothing saved; no
  communication-setting write.
- Relay switch-ons (firmware counters): 9 on image X (relay1 4, relay2 5), 4 on
  image P (relay2).
- Evidence folder: `build/bench/2026-12-01_q6_method18/`.

## Checks

- `python scripts/verify.py --mode quick` (b1, then final).
- Native ctest: 124/124 at `cc767f6`.
- `generate_ess_registers.py --check` and `check_ess_operations.py`.
- Python harness tests (`bench_switch_test`, `bench_probe_test`,
  `bench_scenarios_test`).
- Arduino `bench_s3_load_timer` build (image P).
- The final run is under Commits and CI.

## Open items

- Collision methods −1..−4 (mechanical stop, vendor encoding).
- Q07 physical switch qualification (real switch fixture).
- H10 home start input (wired bench 12).
- Method 35 from HOMED high. [O7h](2026-12-15_existing_bench_leftovers.md)
  later captured Y0 pulses. [Stage 04](2026-12-26_ess_04.md) keeps the
  serial HOMED-low window unresolved.

## Audit (stage c)

One OpenAI audit (`aud-20261201-142154-ed27fc`, gpt-6.2-astra, depth complex)
reviewed `e38378c..1250448`. Its assessment was "significant issues".

| Finding | Disposition |
| --- | --- |
| F1 `caps` listed `home_method_18` as unresolved | Agreed, fixed; the native test now checks it is absent |
| F2 a missing position sample skipped the harness travel guard; after a terminal only the last sample was checked | Agreed (existing wired bench 12 harness), fixed: no usable sample within G takes the stop path, and a missing last sample counts as unknown motion; test added |
| F3 the limit final check accepted an assertion edge | Agreed, fixed: a limit reference is its release edge; test added. Rate phases remain observations |
| F4 a refused trial had no verdict and kept the live switcher | Agreed, fixed: `refused_trial` turns outputs off and gives NOT RUN; test added |
| F5 wording broader than the evidence | Agreed: branch trajectories stated separately, conclusion scoped to the tested assignments, V-01 limited to X1/X2 |
| F6 inventory note said there was no nonzero offset encoding | Agreed: the note now names the order-0 containing window. The coverage table had no zero-only claim |
| F7 the raw method 18 typed-read fixture was deleted | Agreed: restored as `method18` (implemented); host checker simplified |
| F8 final CI and evidence links missing | Evidence arrays now cite this report; CI is below |
| F9 stale counts and case list | Agreed: `ess_io.md` count, harness docstring, scenario help `H0..H9, H12, H13, L8` |

Rejected: none. The fixes went to the harness, the console string and the
tests. Image P on the board predates the `caps` string fix; the motor behavior
is unchanged and no reflash was needed. Open questions from the audit: the
`0x0017` effect during homing is not isolated from a home's own reversal
(unchanged open item).

## Commits and CI

- `949a829`: experiment flag, test and H11 harness.
- `cc767f6`: method 18 promotion.
- `1250448`: report and docs. Its CI run 46666439500 failed in the Arduino job
  on a PlatformIO platform download (HTTP status 618), before any build.
- `69dca29`: audit fixes. CI run 46668423919 ("Verify core and firmware") on
  this exact commit passed: native (gcc), native (clang), arduino, idf.
- Local at `69dca29`: `verify.py --mode quick` PASS (`build/verify/q6_d`), ESP-IDF
  5.5.5 `examples/probe_idf` build, Arduino `bench_s3_load_timer` build, register
  generator `--check`, operations, repository and promptset checks PASS.
- The closeout commit that records this is documentation only.
