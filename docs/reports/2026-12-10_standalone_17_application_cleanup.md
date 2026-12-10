# Standalone 17: application cleanup, 10 December 2026

Scope: [standalone 17](../archive/prompts/standalone/17_application_cleanup.md),
M-02..M-12 and R-13 of the
[revalidation](2026-11-15_standalone_audit_revalidation.md), and the open
items of the [period A complexity review](2026-11-28_period_a_complexity_review.md).
The stage removes duplication without changing behavior. Frames, protocol-3
fields, accepted commands, error precedence and results stay the same. No
hardware claim comes from this refactor. The bench regression below checks
that the refactored image still behaves as before.

Commits:

| Commit | Content | CI |
| --- | --- | --- |
| `fc22ba1` | Harness duplication, unused names, required IDF app suites, two text fixes | with `09a0151` |
| `09a0151` | Slice 1: equal report, record and input-evidence code | 48559669798, 4/4 pass |
| `e64313c` | Slice 2: long handlers split, shared constants named | 48570549834, 4/4 pass |
| `7600216` | Soak harness fix found on the bench (below) | 48572653903, 4/4 pass |
| `8047acc` | Slice 3: independent test CRC, CMake suite lists | 48577557609, 4/4 pass |

## Blocks

**1. M-01 kept.** `admitAxisWrite` does not exist anywhere in the tree. Policy
tests use `checkAxisWrite`. Production writers still invalidate at TX
acceptance: `txAcceptedEffects` holds the TX-accepted block of
`advanceActions`, moved without changes and called from the same place.

**2. Repeated setup (M-05, M-06, M-09).** Merged only where the contracts are
equal:

- `freeRecord(App&)` replaces eight copies of the free-record search.
- `passiveInputEvidence` replaces the two copies of the unconnected-input
  evidence in `startDriverFor`.
- `reportFamilyResult` serves six LC57 result reports.
- `Console::reportSlot` serves the result-slot reports.
- `parameterRead` uses `selectedAddress()` instead of copying a snapshot.
  Its frame went from 768 to 80 bytes.
- `groupAddress` and `groupMoveWords` parse the group plan and move
  arguments.
- `commitSession` replaces the session commit block of the three arm forms
  (`armSegmentIn`, `armVelocityIn`, `armInputStartIn`). No early return and
  no read comes after it.

Left as they are, because the copies differ:

- The prerequisite fill of the arm forms (the group form copies the
  stop-input mask from its checks).
- The console driver-start pattern of `motionProfileRoute` and `homeRoute`
  (guard and reply order differ).
- The `BusRequest` fill sites.

**3. Tests and qualification (M-08, R-13).**

- **R-13:** `homeInstallRowsWithoutNamedReads` in
  `qualification_routes_app_test` compares the `homeFirstRead` diagnostics with
  `homeReadiness` admission. It pins the current results, including these five
  findings. They are not fixed here, because changing a diagnostic changes
  console output:
  1. An active release/stop input or a non-required limit gives
     `qualification_rejected` without a named read.
  2. Unknown motion bits (0x80, 0x100) and input bit 0x10 give
     `qualification_rejected`, while ALARM or RUNNING give `drive_not_ready`
     with `read_first` "read state".
  3. With word order 2 and a stored auxiliary other than 7, the diagnostic
     keeps naming "read config", although a fresh read returns the same value.
  4. `homeFirstRead` does not check `unknownPolarityBits`.
  5. Minor: `homeFirstRead` lacks the attempted <= earliest <= latest check.
- **M-08:** `test/TestCrc.h` is one independent bitwise CRC-16/Modbus
  (0xFFFF, 0xA001, low byte first). It replaces 16 bitwise copies and 23
  copies that called the production `calcCrc16`. A self-test in `codec_test`
  pins it to the check value 0x4B37 and a hand-written FC03 frame. The golden
  vectors in `codec_test` and `lc57_codec_test` are unchanged.
  - With a wrong production polynomial (0xA003, scratch copy only), 19 of
    the 23 converted suites still passed before the change. After it, all 23
    fail.
  - `probe_app`'s experiment read now also checks the two CRC bytes.
  - Production-CRC expectations remain in other suites (host_app, the
    probe_app inline sites, traffic, runner, the lc57/tl57 core suites and
    others). They are listed in the backlog.
- **Fixture helpers:** not shared. The `step`, `pump`, `runUntil`, `command`,
  `waitTx` and `reply` copies have the same text but call each file's own
  `step()` or `serveBus()`, and those differ (`loop()` or
  `serviceApplication()`, 10 or 20 µs). The truly identical helpers are one
  to five lines each.

**4. Long handlers (M-02..M-04).** Split at existing operation boundaries, with
statement order, buffer lifetimes, result reservations and deadlines unchanged:

- `genericRoute` became `commandCallable`, `helpRoute`, `capsRoute`,
  `resultRoute` and `snapshotRoute`.
- `deliver` became `absorbTypedRead` and `absorbProbe`.
- `advanceActions` became `txAcceptedEffects`.
- `armRoute`'s three `poll-ms`/`window-ms` loops became one `timing` lambda.
- `MotionReadinessApp.h`: the stop and limit terminal loops became one
  `inputActive` template.

No scheduler, session framework or file split was added.

**5. Constants and host tools (M-07, M-10).**

- **Named constants:** `ACTION_POLL_US` (20 ms) and `SETTINGS_UPDATE_US`
  (3 s). `motionBit()` builds `HOME_REFUSED_BITS`,
  `HOME_SEARCH_REFUSED_BITS` and `STATIONARY_REFUSED_BITS`, which
  `static_assert` pins to 0x7C, 0x78 and 0xFFEC. The raw input indexes are
  named too.
- **Harness, `bench_scenarios.py`:** the seven `plan_entry` loops and the
  three `left = [...]` blocks of `folder_plan` now use `_staged`, `_forward`
  and `_left_profile`. A snapshot of 17 scenario plans is identical before and
  after.
- **Harness, other scripts:** `require_headroom` replaces three `headroom`
  copies. Eleven unused names were removed.
- **`verify.py`:** `SHARED_NATIVE` names the shared native suites once. It
  adds `fixture_wiring_app` and `connected_setters_app` to the required IDF
  app suites.
- **CMake:** one `APP_SUITES` list and one `APP_SOURCES` list replace four
  loops and three repeated source lists. One loop registers the 16
  argument-free Python tests. `ctest -N -V` (168 tests) and
  `compile_commands.json` (1,357 entries) are identical before and after; only
  the link order of the 41 app executables changed. The relative order of the
  objects with static constructors is unchanged.
- **Protocol 3:** `timing_qualified=false` and `TIMING_UNQUALIFIED` are
  unchanged.

**6. Text (M-11, M-12).**

- `docs/architecture.md`: the codec table names the actual functions
  (`encodeUint32`, `decodeInt32`, `prepareIdentity`, `nextRead`,
  `advanceRead`).
- `docs/esp_idf_probe.md`: no longer recommends an installer and no longer
  names a stale build path.

No dated evidence was rewritten.

Not done:

- The `checked` method of `bench_outputs`, `bench_pairs` and
  `bench_stop_inputs`. The three copies are equal, but each belongs to its own
  `Live` class, and `bench_input_starts.Live.checked` adds the reason. Sharing
  them needs a common base class to save about eight lines.
- The `run()` closure of `bench_link`, `bench_multi` and `bench_soak_wired`.
  Each has its own stop rule after a failure: `bench_multi` stops only while
  motion is recorded, `bench_link` uses the case's own stop, and the soak
  always stops. A shared closure would turn that rule into a parameter.
- The rest of M-12.

## Tests

Each slice added characterization tests before its change:

- `probe_console_test`: report slots.
- `home_app_test` and `tuning_app_test`: records.
- `probe_app_test`: passive evidence.
- `qualification_routes_app_test`: R-13 rows.
- `move_app_test`: `testInputActiveLowMasks`.
- `input_start_app_test`: `committed()`.
- `group_app_test`: a 21-row refusal table of `group plan add` and
  `group move`.

Fresh quick verification of `8047acc`: 168/168 native suites (gcc), with the one
existing warning in `traffic_test.cpp`. The CI runs in the commit table are on
the exact commits: native gcc and clang, Arduino and IDF 5.5.5 firmware. This
documentation commit changes no code.

## Independent audit

One OpenAI audit (`aud-20261210-151352-50af3c`, gpt-6.2-sol) covered
`785720c..8047acc`. Its input was limited to `examples/probe_cli`, the CMake
and harness diffs and `TestCrc.h`, without full files. Outcome by finding:

- **F1, missing R-13 parity cases:** false positive. The rows are in
  `qualification_routes_app_test` (`e64313c`), and `test/` was outside the
  diff sent.
- **F2, `commitSession` publishes the operation ID before the member setup:**
  the statement order did change. No effect is observable: after the call the
  arms make no early return, and the only call is `positionMode(const App&)`,
  which only reads. `benchView` reads bench I/O state, not the session view,
  and all of this runs in one task.
- **F3, the PT run gets a copied argument namespace:** the copy is the fix.
  `args` is changed only in `arguments()`, before the copy, and the old call
  crashed.
- **F4, `capsRoute` takes the snapshot before `readCapabilities()`:** the
  capability read takes no arguments and only reads, so the order has no
  effect.

## Size and stack

`-fstack-usage` Arduino builds of `ceeecab` and `e64313c`
(`bench_s3_load_timer`):

| Function | `ceeecab` | `e64313c` |
| --- | ---: | ---: |
| `Console::genericRoute` | 1,344 | 1,008 |
| `Console::parameterRead` | 768 | 80 |
| `serviceApplication` | 1,296 | 1,312 |
| `Console::armRoute` (+ `timing` lambda) | 128 | 160 (+32) |
| `Console::group` (+ `groupMoveWords`) | 128 | 144 (+80) |
| new: `snapshotRoute`, `capsRoute`, `helpRoute`, `resultRoute` | - | 512, 240, 144, 112 |
| new: `passiveInputEvidence`, `commitSession` | - | 48, 48 |

The arm and group paths are at most about 200 bytes deeper. The console
paths through `genericRoute` are shallower.

On the bench, the application task (16 KiB) had 8,452 bytes free after the
soak smoke and PV3n below. Image P read 9,972 after wired bench 21, which did
not include the soak. Image J read 8,736 after a K1 soak. A same-workload run
on image P was not made.

## Bench regression, image Q

Image Q:

- Arduino build of the `e64313c` firmware sources.
- `firmware_q.bin` SHA-256
  `75FB652CCC62997938B4906815F1D915D3B6F0CC93F357A3A0146BAC4C296AD2`.
- Bootloader and partitions equal to image P's.
- Four "Hash of data verified" lines in the flash log.

Evidence is under `build/bench/2026-12-10_s17/`.

| Step | Result |
| --- | --- |
| Before the flash (image P) | The first read-only check failed to open COM13 (`PermissionError 31`, before any traffic). The retry passed. `baseline-compare` 573/573 (`2026-12-10_wb21_s17before`) |
| After the flash | Declarations check PASS on 1, 2, 4 |
| Route smoke | 29 routes: version, help, caps, profiles, status, health, config, drv, memory, stats, wiring, host, lc57 caps, home qualification and methods, position limits, group show, probes 1/2/4, `read identity\|config\|state`, `velocity read 1`. 10 refusals before TX (started stayed 38): `result 999999` unavailable; arm grammar, `group plan add 0\|248` and `group move abc` invalid_arguments; `velocity read 0` and `home read 248` invalid_address. `home read 2` is `invalid`: homing and velocity parameter reads are refused at any address except the selected axis, as on `ceeecab` |
| Soak smoke (`2026-12-10_wb20_s17soak2`, seed 1710) | PASS: 10 cases (3 `start_relative`, 2 `pt_trigger`, 2 `group_relative_staged`, `velocity`, `stop_input`, `group_stop_fast`), 0 anomalies, record check PASS |
| PV3n, drive 1 (`2026-12-10_wb21_s17pv3n`) | PASS: change -365, stopped at the dead-man lapse (0.5 s) before the prepared stop. 17/17 fields restored |
| M2 / M3 | M2: `io set y0\|y1 11` refused before TX on 1, 2, 4 (6/6). M3: 0 failed frames, 0 timeouts. Internal heap minimum 331,872, stack free 8,452 |
| Final `baseline-compare` (`2026-12-10_wb21_s17final`) | 573/573 equal |

**Harness defect found and fixed.** The first soak attempt stopped before it
opened the port (`2026-12-10_wb20_s17soak` holds only `scenario.json`).

- **Cause:** since `2b5f62a`, `bench_pt.Live` reads `args.address`, which
  the soak arguments do not have. The soak driver had not run since that
  commit.
- **Fix:** `7600216` gives the PT and velocity runs the soak arguments plus
  a first drive (`drive_args`). Each case still selects its own drive.
- **Regression test:** `LiveConstructionTests` in
  `test/bench_soak_wired_test.py`.

NOT RUN:

- Home qualification on the bench. Native tests and the `static_assert` on
  the refused-bit constants cover it.
- `start_group`: the seed did not draw it.
- A K1-length soak.
- The IDF image on the bench. It is built in CI only.

Relays: relay1 +0, relay2 +5 (the output counter since the image Q boot).

## Ending state

- Drives 1, 2 and 4: enabled, stopped, alarm-free, RAM only, nothing saved.
- `baseline-compare`: 573/573 equal.
- Bench outputs off. The group is cleared. COM13 is closed.
- Image Q is on the board.
- The soak's final profile restore revoked the start-speed relation:
  `group set 1 2 4` read `start_speed_relation_required` true on all three
  once their profiles were known. Run an interlocked reset before the next
  group session.
