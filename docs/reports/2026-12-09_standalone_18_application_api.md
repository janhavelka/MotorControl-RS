# Standalone 18: application API for console-only operations, 9 December 2026

Scope: [standalone 18](../archive/prompts/standalone/18_application_api.md). Every ESS
console route that sends a frame or changes application state now calls an
exported function in `examples/probe_cli/ProbeApp.h`, or has a recorded
reason below. The stage was written without the bench, which was not at
baseline then ([owner session 3](2026-12-09_owner_session_3.md)). Bench G2 ran
on 10 December on image U (`3b4fb17`) and passed; see [Bench G2](#bench-g2).

Commits: `bc392b6` (actions, reads, velocity), `2d63927` (recovery, sessions,
restore and JOG routes), `7a46d65` (input start), `b83cd98` (axis, cancel,
host serial, motion profile) and the documentation commit with this report.

## Pattern

Each export calls the internal admission the console used before, with
command ID 0. A refusal returns `Status(INVALID_CONFIG)` with the
`Probe::Action` as detail and leaves the caller's operation ID unchanged;
before `beginApplication` the new exports return UNAVAILABLE. On success an API result is marked
programmatic. The console callback calls the export, then sets its command
ID and clears the programmatic flag, so one admission path serves both and
each result has one owner:

- a console result is reported by the delivery loop and is never copied;
- an API result is never reported; its `copy*` function copies it and marks a
  terminal result delivered; `releaseOperation` releases it;
- programmatic results are not recycled by the console's interactive work.

No retry, replay, scheduler, session framework or experiment flag was added.
Recovery stays a single slot: an uncopied API recovery holds the next one
(RESULTS_FULL), and a held stop's automatic recovery that displaces it keeps
it copyable and off the console.

## Inventory

Every console route of the ESS application. "Export" means the console
callback calls that function; "wrapper" means the export and the console call
the same internal function with the same admission.

| Console route | Export or reason |
| --- | --- |
| `enable`, `motor-release`, `alarm-clear`, `position-clear` | `submitAction`, `copyActionResult` (new) |
| `stop normal\|fast` | `submitAction` with STOP (the console route); `submitStop` is the typed form |
| `motor-release after-stop ...` | `inspectReleaseAfterStop`, `submitReleaseAfterStop` (now called by the console) |
| `read identity\|config\|state`, `home read`, `velocity read` | `submitRead` (new), `copyReadResult`; `read state` stays one FC03 `0x0006/7` |
| `velocity ...` (serial run) | `submitVelocity`, `copyVelocityResult` (new) |
| `recover` | `submitRecovery`, `copyRecoveryResult` (new); BUSY while a velocity run owes its stop |
| `communication ...` | `communicationSession` (new) |
| `persistence ...` (explicit save is `begin save`) | `persistenceSession` (new) |
| `communication\|persistence qualification ...`, `persistence node ...` | fact and node exports (already called) |
| `home restore`, `velocity restore`, `velocity jog set` | `restoreHomingParameters`, `restoreVelocityParameters`, `setJogParameters` (now called); inspect forms return the same session view |
| `arm ...`, `arm trigger`, `arm inspect`, `disarm` | `inputStartSession` (new) |
| `useaddr` | `selectAxis` (new) |
| `axis ...`, `prepare ...` | `hostAxis` (new) |
| `cancel` | `cancelOperation` (new) |
| `host baud\|fmt\|set\|restore` | `hostSerialSetting` (new) |
| `motion-profile read\|restore\|forget` | `motionProfileSession` (new) |
| `home qualification inspect` | `inspectHomeQualification` (the console lambda duplicated it; now calls it) |
| `driver\|io\|segment\|control\|tuning read\|set`, `motion-profile start-speed`, `home auxiliary` | `submitDriverRead`, `submitDriverSettings` (already called) |
| home, velocity and position-clear qualification, start-speed relation, `io qualification`, `position limits` | qualification and limit exports (already called) |
| `velocity limits`, `tuning candidates`, `wiring`, `discover`, `group ...` | wrappers: `velocityLimits`, `tuningCandidates`, `declareWiring`, `requestDiscovery`, the group exports |
| `move ...`, `home ...` | wrappers over `startMove`/`startHome` (`submitMove`, `moveBy`, `moveTo`, `submitHome`); the console also accepts an explicit address, the exports use the selected axis |
| `position interrupt ORIG` | wrapper over `admitPositionInterrupt` (`submitPositionInterrupt`); the console rebuilds the command from the original's stored words |
| `motion-profile stage ...` | wrapper over `startProfileCandidate` (`submitProfileCandidate`) |
| `release ID` | `releaseOperation` calls the same `release()`; the console verb also releases console-only simple-motion results |
| `moveby`, `moveto`, `speed`, `accel`, `decel`, `motion`, `stepsperturn`, `subdivision`, `settings` | console shorthands over the same driver, read and move admissions; firmware calls `moveBy`, `moveTo`, `submitDriverSettings` and `hostAxis` |
| `probe`, `capture-read`, `experiment-read` | bench diagnostics (fixed reads, the D8 experiment read); firmware uses `requestDiscovery` or `submitRead` |
| `monitor`, `debug` | observers of the same production path (AGENTS debug-mode rule) |
| `bench ...` | fixture GPIO, not RS485; the input-start trigger owns its own output |
| `stats reset` | local counters |
| `broadcast`, `unconfirmed`, `load` | fixture-only build (`MOTORCONTROLRS_LOAD_FIXTURE`) |
| `persistence marker\|restart`, `driver experiment` | refused in the console; never reach the application |
| `status`, `health`, `stats`, `drv`, `config`, `memory`, `result`, `caps`, `help`, `version`, inspect forms | display only |

TL57 and LC57 routes already call their own `submit*`/`copy*` exports and are
outside this stage.

The wrappers in the table share one admission path. Making the console call
`submitMove`, `submitHome`, `submitPositionInterrupt` and
`submitProfileCandidate` directly needs the explicit-address and
stored-word differences resolved first; that is left to
[standalone 17](../archive/prompts/standalone/17_application_cleanup.md).

FieldCore does not include `ProbeApp.h`; its motor module uses the core and
its own bus owner, so nothing changes there.

## Tests

Native, MinGW GCC Release, `build/verify_d20/native`: `ctest -j 8`
168/168 pass after each block. New or extended cases, each run in the Arduino
and native ESP-IDF variants:

| Suite | Cases |
| --- | --- |
| `stop_path_app` | `actionApiMatchesConsole` (enable, ordinary release, alarm clear frames equal; API result off the console; copy and release), `actionApiRefusalsMatchConsole` (UNAVAILABLE, AXIS_CONFLICT, UNSUPPORTED, no application), `readApiMatchesConsole` (`read state` frame `01 03 00 06 00 07`, cache, INVALID, no application), `recoveryApiMatchesConsole` (console reported and not copyable; API pending then RECOVERED, RESULTS_FULL before the copy for the API and the console, release, ID kept on refusal), `displacedApiRecoveryStaysCopied` |
| `move_app` | position clear through `submitAction`: frame, observation, copy and release |
| `velocity_app` | `velocityApiMatchesConsole` (same five frames; INVALID, UNSUPPORTED, QUALIFICATION_REQUIRED, no application); `submitRecovery` BUSY while the run owes its stop |
| `communication_app`, `persistence_app` | session export refusal equals the console route; inspect; no application |
| `input_start_app` | `testApiSessionMatchesConsole`: API arm sends the same frames as the console arm, writes nothing to the console, second arm refused with the session unchanged, trigger attributed, repeated trigger refused, unknown session INVALID, inspect, release, no application |
| `host_app` | `testHostApiMatchesConsole`: host tuple query, UNSUPPORTED tuple, change and restore; `selectAxis` INVALID, success and BUSY; `hostAxis`; cancel of an unsent read sends nothing; INVALID ID; no application |
| `motion_profile_app` | snapshot through `motionProfileSession`, FORGET BUSY while pending, inspect after the harvest |

Existing console tests of every changed route (restore, JOG set, sessions,
`useaddr`, `host`, `cancel`, `motion-profile`) pass unchanged through the new
exports, so their output and refusals did not change.

## Size and stack

`App` grew from 1,498,464 to 1,498,928 bytes (+464, PSRAM): `Record` grew from
12,136 to 12,144 bytes for the velocity programmatic flag, times the record
count. The recovery slot gained one flag within its padding. A copied
`InputStartView` is 1,480 bytes on the native build; the console passes no
output and reads the view in place, so the console stack is unchanged.
Firmware that asks for a copy supplies that storage.

Each changed console route adds one thin call frame. On the target (image U)
the application task (Arduino loop task, 16 KiB) kept at least 10,228 bytes
free through G2 below; at boot it reads 11,716, as on image T (11,668-11,716).

## Firmware builds

| Build | Result |
| --- | --- |
| Arduino `bench_s3_load_timer` (private `build/pio_s18`) | SUCCESS; flash 1,006,194 bytes, static RAM 29,676 bytes |
| Native ESP-IDF 5.5.5 (`C:\esp\build\s18`) | SUCCESS; `motorcontrol_probe.bin` 0xFBC70 bytes |

## Bench G2

10 December 2026, unattended under D19. Image U: Arduino
`bench_s3_load_timer` from `3b4fb17` (this stage plus the session 4 wiring
fix), SHA-256 `EC3B9095…FB48`, flash 1,006,226 bytes, static RAM 29,676.
Read-only checks before (image T) and after the flash passed. Drives 1, 2
and 4 at 115200 8N1. Work files: `build/bench/2026-12-10_g2/` (not committed).

| Step (console route, export) | Run | Result |
| --- | --- | --- |
| S1 table gate of drive 4 | `g2` | PASS, no difference |
| `enable` (`submitAction`) | `g2` | PASS: acknowledged, observed |
| `velocity 30 rpm native 1000 configured normal` (`submitVelocity`) | `g2v` | PASS: succeeded, observed; travel 495 steps; velocity words restored and read back |
| `alarm-clear` with no alarm (`submitAction`) | `g2` | PASS: acknowledged, observed; no alarm after; `enable` again |
| `position-clear` with qualification (`submitAction`) | `g2p_b` | PASS: position 3961 to 0; qualification revoked |
| `read state` (`submitRead`), `recover` (`submitRecovery`) | `g2` | PASS: recovered; no recovery required after; probe answered |
| communication facts install, inspect, revoke (no write) | `g2` | PASS: lease free after |
| save of drive 4, no change (`persistenceSession`) | `g2` | PASS: `04 06 00 2D 00 42` confirmed, verified, finished; table = S1 after |
| input start A2, A9 (`inputStartSession`) | `2026-12-10_wb09_g2a29` | PASS at all levels: one arm, trigger and +500; disarm cases; restoration clean |
| short regression R (wired bench 09) | `2026-12-10_wb09_g2r2` | PASS: identity, config and state reads of 1, 2, 4; a +1000 move with `stop fast` at 0.5 s on each; staged group move |
| wired bench 01 B01 (`quick`) | `b01_d1`, `b01_d2`, `b01_d4` | PASS: 10/10 probes on each drive |
| wired bench 01 B04, B05 (`actions`, drive 1) | `b05_d1` | PASS: `stop normal` and `stop fast` at rest, release, enable, each observed; ends enabled |
| wired bench 01 B09 (`input-map`) | `2026-12-10_wb01_g2iomap` | PASS: map and declarations |
| wired bench 01 B10 (`y0-map`, drive 4) | `2026-12-10_wb01_g2y0map` | PASS; Y0 restored |
| `baseline-compare` | `2026-12-10_wb20_g2final3` | 573/573 equal |

The save follows D19: the gate recorded the before-values (S1), the stored
image did not change, so no route back was needed. Saves of drive 4 across
sessions 3, 4 and G2: five.

Four refusals before TX. Each came from the script or the harness, not the
firmware:

- The first `velocity` came 0.47 s after `enable` and was refused `busy`:
  the 1 s HW-15 enable-settling window (`ENABLE_SETTLE_US`). Rerun after it
  (`g2v`) passed.
- The first R run (`2026-12-10_wb09_g2r`) refused the group move with
  `start_speed_relation`: the A2/A9 restoration staged drive 4's profile, which
  revokes its start-speed relation until a controller restart, and a group move
  cannot state it. After an interlocked controller reset (`r1`, compare
  573/573 first) R passed.
- The `g2` position clear ran at position 0, so it showed no change. A second
  attempt was refused `unavailable` because drive 1 was the selected axis; the
  qualification and readiness bind to the selected axis. With `useaddr 4`
  (`g2p_b`) it passed.
- The legacy `stop` scenario (B07, `b07_normal`, `b07_fast`) had its move
  refused `unavailable`. R's restoration had staged the profiles of drives 1,
  2 and 4, which revokes their start-speed relations, and that scenario never
  states the relation. R covers stops during moves on all three drives.

Not rerun from wired bench 01: B02-B03 beyond the reads above, B04 on drives 2
and 4, B06 refusals, B11 equal-archive staging and B12 native IDF parity (no
IDF image was flashed).

The `busy` and `unavailable` replies name no reason. That is minor and is in
the backlog.

## Not run

- Separate API-only firmware calls on the target (without the console): the
  console now calls the exports, so G2 exercised them through the console.
