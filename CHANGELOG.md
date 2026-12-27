# Changelog

All notable changes are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Fixed

- Bench tools no longer derive a minimum position speed from the raw
  start-speed word. Wired 14 V1 requires independent evidence for the
  restored setting. Multi-drive runs check each original profile before
  accepting restoration. See the [offline audit follow-up](docs/reports/2026-12-27_offline_followup.md).

- Transmit-only windows honor earlier deadlines and captured cancellations
  even on a late poll. A stalled capture after unexpected bytes now faults.
  Each fault requires explicit recovery.
- ESS input starts require observation through the post-release window.
  A speed indication alone at a repeated absolute target cannot prove a start.
  Reusing a context preserves the requested timing, including at the clock limit.
- TL57 and ESS velocity preparation compare conversion uncertainty with
  the remaining speed margin. The example rejects unknown velocity-limit commands.
- The Python console client accepts its documented `tl57-probe` command.
- Interrupt grading preserves observed starts across incomplete traffic and
  requires complete, checked TX records for exact counts. The passive decoder
  fixture builds its reply and CRC before copying the frame.
- The ESS tuning harness checks the original setting, restore source and
  terminal readback. It bounds returns to measured travel and requires
  timing evidence for brake results. Tuning and alarm cleanup stop after
  an unconfirmed fast stop and never repeat an uncertain setting restore.
  The tuning harness no longer assumes the raw start-speed word is in rpm.
  Physical tuning checks remain blocked.

## [1.2.0] - 2026-12-16

**ESS velocity ramps and TL57 operations**

See [scope and upgrade notes](docs/releases/1.2.0.md).

### Added

- Velocity acceleration ramp: `VelocityRamp::ACCELERATION` maps a physical
  acceleration and deceleration to the ESS ramp words (word = ms from
  standstill to the commanded speed, measured by the camera on 16 December
  2026). New `VelocityRequest::rampRounding`, `prepareVelocityAcceleration`,
  `ESS_RS::rampWord`, `VelocityPrerequisites::rampTimeVerified` and
  `VelocityContext::requestedRampMs`; the velocity qualification fact
  `ramp-time`; console `velocity ... accel ACC DEC UNIT ... [ramp-round MODE]`
  with `ramp` and `requested_ramp_ms` in the reply; `caps`
  `acceleration_mapping` `velocity`
  ([velocity guide](docs/ess_velocity.md#acceleration-ramp)).
- Settings writes refused for stale settings name the cause: `reason`
  `settings_stale`, `purpose` `configure` and the group's read in
  `read_first`; `control set` refusals now print these fields too.
- Bench camera: `scripts/bench_camera.py` records the three shaft angles from
  a USB camera and compares them with the drives' standstill reports
  ([guide](docs/bench_camera.md), [campaign](docs/reports/2026-12-15_camera_campaign.md));
  the analysis is tested without a camera (`test/bench_camera_test.py`).
- Build-time post-enable wait `MOTORCONTROLRS_ENABLE_WAIT_MS` (100-2000 ms,
  default 1000; `ApplicationOptions::enableWaitMs`) on Arduino and ESP-IDF;
  `version` reports `enable_wait_ms`. Harness case `input-starts --cases E1S`
  (wired bench 19 E1) sweeps start delays on a measurement image.
- Group PV arm: `arm pv xN RECORD LAYOUT group` arms every declared group
  member on one record, with per-member record reads. Harness case PV6.
- `MoveProgress::positionLimitsCase` reports the position-limits install a move
  was admitted under.
- Bench harness cases: wired bench 16 F3 (input stop of the HW-14 creep through
  a named failed-stop member), 11 L1/L3/S4 on drives 1 and 2 (polls only), 09
  A3n/A11e/B1p (trigger widths 6-9 ms, fixed length of method 1, `poll-ms 20`
  with three members) and 06 O7h (`home 35` from a homed state).
- Bench harness case `velocity-jog-pv` C5 (drive 2): velocity ramp words
  (1000, 1000), (2000, 2000), (100, 1000) and (1000, 100) at 60, 300 and
  1000 rpm, measured with the camera
  ([second camera day](docs/reports/2026-12-16_camera_campaign_2.md)).
- TL57 stage 07, stored path configuration (software only; no TL57 hardware
  tested). `Settings.h` adds one settings context for the path policy
  (`0x0026`, `0x004A`), position slots 0..15 (`0x0050 + 6n`, gap word never
  touched) and speed slots 0..15 (`0x00B0 + 3n`): checked prior read, writes of
  changed fields only (FC10 target pair, FC06 scalars), readback and an explicit
  effect (`not_written` to `verified`). Edits need a stationary state sample of
  the same configuration generation and a caller inhibition bound to the exact
  candidate; `revokeInhibition` stops an edit without replay. `getPathArming`
  and `pathArmed` report the configured trigger/selector mapping only. No
  serial path trigger is sent. Console: `tl57 path read|policy|position|speed`,
  `tl57_path` in `caps`, and `path_arming` in `tl57 read config`; app API
  `submitTl57Settings` and `submitTl57SettingsRead`.
- TL57 stage 08, homing and soft limits (software only; no TL57 hardware
  tested). The settings context adds `HOMING` (methods 17/18/24/29/35, search
  and creep rpm, ramp, signed offset pair `0x0044/45`) and `SOFT_LIMITS`
  (signed pairs `0x0046/47` and `0x0048/49` by FC10 only, `0x0024`, `0x0025`).
  `Homing.h` adds one home start: checked config, input and state reads, one
  `0x004E = 0x0010` write with no pre-clear and no resend, and bounded polls.
  Completion needs a renewed homed bit; method 35 also needs position 0 and
  publishes a native zero under a new generation. Switched methods need the
  documented switch assignment and a wiring declaration and publish native
  evidence only. A possibly started moving method keeps the axis reserved
  until completion or a separate stop. Console: `tl57 home read|config|start`,
  `tl57 limits read|stop|emergency`, `tl57_home` and `tl57_limits` in `caps`;
  app API `submitTl57Home` and its copy, acknowledge and cancel calls.
- TL57 stage 09, I/O, direction and subdivision (software only; no TL57
  hardware tested). The settings context adds `INPUTS` (DI0..DI4 functions
  0..6 and 9..17, contact bits 0..4), `INPUT_FILTER` (raw 0..1024), `OUTPUTS`
  (DO0/DO1 functions 0..5, 9, 10, contact bits and force bits 0/1 written in
  the OUTPUT class) and `DIRECTION_SCALE` (direction, 400..51200 pulses/rev).
  Stored bits that name no port are kept. After the prior read an edit stops
  before any write for a contact change on a JOG, home or path start input,
  an undeclared change of an origin, limit, release, stop or brake function,
  or a force write that would carry stored bit 2 (`SettingsCheck`). Output
  edits need `outputLoadsQualified`. `referenceMayHaveChanged` reports a
  direction or subdivision write that may have executed. `getFactoryWords`
  names the raw manufacturer words; they have no setter and each stays
  guarded in the operation ledger. Console: `tl57 io read|inputs|filter|outputs`,
  `tl57 direction read|normal|reversed`, `check` and
  `reference_may_have_changed` in settings terminals, `tl57_io` and
  `tl57_direction` in `caps`.
- TL57 stage 10, serial commissioning and save (software only; no TL57
  hardware tested). `Communication.h` changes one serial word (address
  `0x0020` 1..247, format `0x0021` or baud code `0x0028` 0..3) with caller
  declarations for SW1..SW4 OFF, SW5 ON, a vacant endpoint and a route back.
  It reads the word, stops with `SERIAL_SOURCE` when the stored word is not
  the active route's value, then writes once at the active route and ends.
  `SerialTransition` bounds at most four check reads at the before or
  requested route, after a declared delay and before a deadline, and reports
  stored-unchanged, stored-inactive, active or conflict. `Persistence.h` sends
  save `0x004F = 0x0200` once with a configuration backup of the same binding;
  `saveDurability` stays unverified after an acknowledgement. Factory restore
  returns unsupported before any write. Console: `tl57 serial
  read|address|format|baud|check|status`, `tl57 persistence
  save|factory-restore`, `tl57_serial`, `tl57_persistence` and
  `tl57_factory_restore` in `caps`; app API `submitTl57SerialChange`,
  `submitTl57SerialRead`, `submitTl57SerialCheck`, `copyTl57SerialTransition`
  and `submitTl57Persistence`.
- TL57 stage 11, bounded discovery (software only; no TL57 hardware tested).
  `discover profile lichuan_tl57_rs485` runs the `0x0001/1` probe at up to
  four declared tuples (9600..115200 with 8N1, 8N2, 8E1 or 8O1) with its own
  prepared request, `Rtu::tl57Validator` and finding slots, reports
  `raw_version` and the execution only and restores the host tuple. `identity`
  and other tuples are refused before TX. An urgent `tl57 stop` at the scan's
  original tuple preempts the scan. `caps` lists the profile in
  `scan_profiles`; the Python client checks TL57 scan evidence.

### Changed

- Rebuild consumers with the updated headers. New ESS velocity and input-start
  fields follow the original fields to preserve C++17 positional initializers.
- Exact control and tuning restores now require `restoreSourceId` to match
  the chosen read. A missing or mismatched ID refuses the write before TX.
- `prepareVelocity`: acceleration or deceleration values with the CONFIGURED
  ramp return INVALID_REQUEST (was UNSUPPORTED); jerk, blending and live
  updates stay UNSUPPORTED. The velocity run's ramp words for the limits check
  are the staged words.
- A setting change on a drive without a free pin slot refuses `pin_required`;
  the input-start arm preflight refuses `no_mosfet_for_terminal` when no owned
  output is a MOSFET; `absolute-by` overflow refuses `target_out_of_range`.
- Bench harness: the shared-output interlock refuses an ON with
  `session_checks_missing` instead of a misleading `busy` read. Wired bench 19
  G1 and G2 verdicts carry their timing and refusal cause; R1 restores and
  checks each drive's profile before moving to the next drive.
- TL57 cleanup without behavior change: one refusal helper and TL57-local
  FC03/FC06/FC10 step helpers for position, homing and settings; the operation
  ledger drops its top-level status and the checker refuses one; a console test
  pins `tl57 velocity` to the common velocity request. The README profile table
  lists ESS-RS, LC57BK and TL57 with their hardware state.
- `discover manufacturer lichuan` is refused with `ambiguous_profile` before
  TX, in the firmware and the Python client, because it now names LC57BK and
  TL57. Select `profile lichuan_lc57bk_rs485` or `lichuan_tl57_rs485`.
- `caps` lists only `save` under `persistence_operations` and adds
  `persistence_refused_operations` with `factory_restore` refused
  `recommissioning_unavailable`, matching the console, which refuses
  `persistence begin factory-restore` before TX.
- Period B, C and D complexity reviews: shared helpers in the console
  (admission ending, trailing address, reply-kind lists), the application
  (ESS step request, LC57 prerequisite binding, TL57 copy/acknowledge/cancel)
  and the private TL57 core (envelope check, state sampling, register names).
  No behavior change. The existing app, parity and transcript tests cover
  them; new tests cover the busy, refusal, invalid-address, prerequisite
  binding, TL57 envelope and wrong-kind paths.
- `home qualification install` names each refusal it previously reported as
  `qualification_rejected`: `unknown_state_bits`, `release_input_active`,
  `stop_input_active`, `limit_input_active`, `trigger_input_active`,
  `trigger_input_wired`, `word_order_unsupported` and `input_polarity_unknown`.
  `read_first` now appears only when a fresh read could change the answer,
  and input refusals add `terminal` (`x0`-`x3`). Admission is unchanged
  (backlog R-13).
- D21: a stop to a configured address (the selected axis, a `group set`
  member or a board-table address) is admitted without a checked reply since
  the last selection change or restart. It was refused `unavailable` before
  TX unless the address was selected or a group-stop child. Other actions and
  other addresses keep that gate; the stop is still never replayed.
- `io set` refused on a connected terminal now names the cause: `reason`
  `wiring_unknown`, `assign_facts_required`, `assign_facts_stale` or
  `assign_facts_differ`, with `purpose` `assign`, `read_first` and
  `terminal` (`x0`-`x3`, `y0`, `y1`). The result stays `invalid` (wired
  bench 02 W05).
- A move, `velocity` or `home` refused `busy` inside the 1 s enable or
  alarm-clear wait adds `reason` `enable_settling`, `purpose` `motion`,
  `read_first` `none`. `position-clear` to an address other than the
  selected axis adds `reason` `not_selected`, `purpose` `action`,
  `read_first` `useaddr` (standalone 18 G2).
- The `alarm-clear` exception for a historical axis conflict (wired bench 15
  F3) is narrowed to the measured state: alarm 5, motion word exactly 28,
  speed 0, two equal positions, and an uncertain finite move among the
  conflict's causes. A conflict left only by a failed stop or another action
  stays `axis_conflict` (wired bench 20 F1).
- `debug decoded` adds `exception_example` to an ESS TX that is exactly one
  `read exception` frame and to its correlated RX. The decoder status,
  `decoded` null and raw bytes are unchanged. `scripts/bench_probe.py` adds the
  `read-exception CODE` mode and checks the `exception_read` reply and the
  new traffic key (standalone 09).
- ESS cleanup, no behavior change: one segment-cache check for the position
  and PV record reads, one programmatic settings helper for the start-speed
  and homing auxiliary writes, `routeStatus` for matching refusals, one
  `motion-profile` reply chain and `ProbeDetail::sameTuple` in the ESS
  communication and persistence code. Traffic and stop-recovery replies hex
  their raw bytes straight into the output: `reportTraffic` 1,600 to 528
  bytes of stack, `stopRecoveryEvidence` 928 to 256 (native `-Os`); the
  replies are byte-identical.
- LC57BK 12B software closeout, without hardware (D23): the
  [report](docs/reports/2026-12-14_lc57bk_12b_software_closeout.md) matches the
  operation ledger with the callable API, console routes and tests. No LC57BK
  hardware was tested; physical qualification stays open.
- LC57BK coordinate generation after an acknowledged `position zero` clear now
  saturates at `UINT32_MAX`, as home and settings already did. Before, it
  wrapped to generation 1 and could match an old binding; now later clears and
  homes are refused `ids_exhausted`. Only the wrap edge changes.
- LC57BK reuse cleanup: one FC03/FC06/FC10 step build and reply check for
  position, velocity and settings, one origin/limit input coverage check for
  homing and the power-on home setting, and shared application helpers for stop
  settling, prerequisite inspection and the 21 programmatic copy, acknowledge
  and cancel functions. No behavior change; console transcripts are unchanged.
  The LC57 binding test now also covers a stale read binding and a missing
  owner declaration, and the homing test pins the first DETECT poll interval.
- TL57 stage 12 software closeout, without hardware (D23): the
  [report](docs/reports/2026-12-14_tl57_12_software_closeout.md) matches the
  operation ledger with the callable API, console routes and tests. The last
  three unstarted rows are closed: `control_word` UNRESOLVED (zero and combined
  writes undocumented), `auxiliary_word` and `alarm_led` UNSUPPORTED. The ledger
  is 37 implemented, 6 unresolved and 7 unsupported, and
  `scripts/check_tl57_operations.py` now refuses `NOT_STARTED`. No API or
  console change. No TL57 hardware was tested; physical qualification stays open.

### Fixed

- Settings writes: a single word whose checked readback equals the request now
  becomes the retained comparison baseline (configuration and the group's
  settings cache; freshness stays revoked). Before, the next `read config`
  compared with the words from before our own write, reported a drive change
  and made a `driver read` done in between stale. On the bench,
  `driver set subdivision 51200`, `driver read`, `read config`, `read state`,
  then the restoring `driver set subdivision 1000` was refused `invalid` with
  no reason (16 December). Native regression in `driver_app_test`.
- Bench harness, from the 16 December camera runs
  ([report](docs/reports/2026-12-16_camera_campaign_2.md)):
  - `velocity-jog-pv` refuses PV6 with other cases. PV6 selects every drive,
    so the run's `velocity restore` of the JOG words was refused and drive 1
    kept JOG speed -60 rpm.
  - `bench_multi` passes signed positions to `group reference` and the origin.
    A drive at a negative position got an unsigned origin, and every absolute
    plan with it was refused `invalid` before any frame.
  - `bench_camera compare` marks a position change whose interval holds a
    frame gap over 21 ms (`gap_ms`). In the soak a 40.6 ms gap at about
    650 rpm lost one camera turn.
- Input-start trigger: every member's mode and stored words are read before any
  io or state read. Reading them row by row (since `c31eb41`) left drive 1's
  pre-edge sample eight reads before the ON in a three-member group, and every
  wired bench 09 B1 trial ended indeterminate on spacing.
- Bench harness, from the 15 December runs
  ([report](docs/reports/2026-12-15_existing_bench_leftovers.md)):
  - The wired bench 16 F3 verdict checks the failed-stop member's own interlock
    row. Before, it checked the entry row, which names the first participant.
  - Limits trials and soft flows each need 4 MiB and 6000 evidence records
    left. Input-start trials and unarmed pulses each need 3 MiB and 5000. A
    series no longer runs out of evidence during its restoration.
  - The outputs restoration compares each homing field with its own ending
    from the home window.
- Input-start port failures: an ON that is not confirmed by a ready view
  showing the output on (also a failed ON whose view shows it on) ends the
  session `trigger_port_failed` with no second ON and expires the members'
  state; arms commit from the preflight's ready SHOW, position staging waits for
  a ready view, and debug overwrites degrade the observation even while SHOW
  fails. A refused node restore keeps the previous attempt's result.
- Group members keep their latest PT and PV record reads apart, so a PV read no
  longer makes a group PT arm refuse `record_stale`.
- The runner and bus-owner byte counters document where they count
  ([runner](docs/runner.md)).
- `debug raw` no longer drops records under ordinary read and probe load. The
  ESP32 consoles wrote one 64-byte USB chunk per loop (about 50 KB/s); they now
  offer up to 1024 bytes per loop in writes of at most 64 bytes and stop the
  turn at the first short or refused write. See the
  [report](docs/reports/2026-12-11_debug_drops.md).
- The `bench_motion.py` motion phases (the legacy `position` and `stop`
  scenarios) state the start-speed relation from their own profile read.
  After an earlier profile stage in the controller session their moves were
  refused before TX (standalone 18 G2).

## [1.1.0] - 2026-12-11

**Wired bench features and Lichuan profiles**

Released 11 December 2026 as tag `v1.1.0` (`73d937c`), after full
verification, exact-commit CI and the bench regression. This section lists
everything since `v1.0.0`. The
[compatibility check](docs/reports/2026-12-10_release_compatibility.md) found
no source break against `v1.0.0` after the two fixes under Fixed, and lists
each behavior change with its entry here. The full checkout's
`docs/releases/1.1.0.md` gives scope and evidence.

**Known limits**

Hardware evidence is ESS23-RS20 raw model `0x4EEA`, firmware word `0x0029`, on
the recorded free-shaft bench and wired I/O fixture. Four named native-family
gaps remain (`homing_methods_remaining`, `homing_nonzero_offset`,
`earlier_collision_access`, `position_interrupt`). Signed stored PT targets
are measured on `0x0029` only; `absolute` PT and word order 1 stay refused.
The record 1 shared-start FAIL stays. The Lichuan profiles are software only.
Real switches, loads, electrical timing, calibrated shaft measurement and
ESP32-S2 hardware are not qualified. The drive defects HW-01, Q04, Q05 and
HW-14 stay open.

### Added

**Lichuan profiles**

- LC57BK-R / RC profile `lichuan_lc57bk_rs485`: register catalogue, checked
  FC03/FC06/FC10 codecs and access policy, the non-changing `lc57 probe`, typed
  configuration, state, segment, JOG and homing reads, emergency stop, ordered
  alarm reset and position zero. Arduino and native ESP-IDF run it through the
  shared bus owner and console. LC hardware NOT RUN.
- LC57BK motion and commissioning: finite segment positioning (`lc57 position
  native|common`), bounded JOG and pause, stored segments, native homing, native
  settings (motor and current, tuning, terminals and outputs, protection and
  timing), address commissioning, explicit save and factory restore, and bounded
  discovery (`discover profile lichuan_lc57bk_rs485`) at 9600, 19200 and 38400
  8N1. LC hardware NOT RUN.
- Lichuan TLO57R / TLC57R profile `lichuan_tl57_rs485`, software only: checked
  FC03/FC06/FC10 codecs and RTU validator, `tl57 probe`, typed reads, enable,
  release, alarm and position clear, normal and emergency stop with a checked
  stopped sample, finite signed positioning, and finite JOG and velocity through
  the shared owner on Arduino and native ESP-IDF. No segments, homing, I/O,
  settings, commissioning, persistence or discovery; no TL57 hardware tested.
- Quick and full verification check the LC57BK and TL57 source bundles, PDF
  extracts and research ledgers offline.

**ESS library**

- Switch homing methods 1–14 and 17–30 through the qualified core, application
  and console route; method 18 uses the positive limit. All 28 ran on the bench
  with host-driven switches. Moving methods admit every stored auxiliary choice
  0–11 with a zero or stated offset (`homeEndRule` gives the end coordinate), and
  method 35 takes a nonzero offset with auxiliary 6. Collision methods −1..−4
  remain unresolved.
- Homing qualification install, inspect and revoke, with retained submit and
  result APIs, checked configuration, logical inputs and parameter readback, and
  bounded combined status and input observation. A stored nonzero offset needs a
  stated offset (`stated_offset_required`).
- Typed, non-changing reads of the seven homing-parameter words (`home read`)
  and the JOG speed and ramps (`velocity read`). Raw words and unresolved
  interpretation stay explicit.
- Setters for the native position start speed (0..3000, `motion-profile
  start-speed`) and the homing auxiliary choice (0..11, `home auxiliary`), each
  with a retained prior read, checked FC06 echo and independent readback. No
  motion or save.
- Position interruption: `submitPositionInterrupt` and `position interrupt
  ORIGINAL_ID` retrigger the exact stored native move with one checked bit-3
  trigger. It is refused before TX as `original_stopped` when a checked `read
  state` sample taken after the original's start ACK shows RUNNING clear; the
  same sample cancels a replacement not yet sent. Results stay ACK-only.
- Input-started motion core (`InputStart.h`, `prepareInputStart`): attributes a
  start caused by a drive input from fresh state samples and noted source edges
  (`ATTRIBUTED`, `INDETERMINATE`, `NO_START`, `UNATTRIBUTED_MOTION`,
  `SECOND_START`, `STOPPED`, ...). A drive is at standstill only with RUNNING
  clear and speed word 0; `STOPPED` also reports whether the start was seen. No
  write, retrigger or retry.
- Paired-value writes: the soft-limit pairs `0x0037/2` and `0x0039/2` (`driver
  set positive-limit|negative-limit`) and the sixteen stored PT target pairs
  `0x0060 + 6(n-1)/2` (`segment position N set target VALUE`, signed within
  +-`0x0FFFFFFF` since wired bench 21) are reviewed FC10 windows. Each pair is written alone at word order 0 and read
  back. Measured high word first on three ESS23-RS20 drives. `driver experiment
  ...` is refused `unsupported` before TX.
- Move and velocity observers read the inputs (`0x0008`) and end `STOP_INPUT`,
  `STOPPED_SHORT` or `STOPPED_EARLY`, `LIMIT_INPUT` or `SOFT_LIMIT` instead of
  polling to the deadline. None of these is a completion.
- `MoveContext::positionMismatch` (JSON `position_mismatch`): a RUNNING-path
  completion whose final feedback differs from the known endpoint stays
  OBSERVED. `ActionContext::rawPositionWords` (JSON `raw_position_words`) keeps
  position-clear words in wire order. `ActionOptions::runningPollIntervalUs`
  spaces move and home polls after RUNNING.
- Control settings admit one listed current candidate
  (`DriverPrerequisites::listedCurrentQualified`; `0x0103` and `0x0106` at
  algorithm 3) and the exact restore of one field to the word of an earlier
  complete checked read of the same drive (`exactRestore`, `restoreSource`,
  `DriverError::RESTORE_SOURCE_REQUIRED`).
- An experiment read of the collision words `0x003B/2` (`buildExperimentRead`,
  console `experiment-read [address]`). Ordinary reads and all writes of these
  words stay refused; a readback is access evidence only.
- The three FC03 exception examples of function manual p11 (`ExceptionRead`,
  `buildExceptionRead`, `parseExceptionRead`), console `read exception 3|5|6
  [address]` and `submitExceptionRead`/`copyExceptionReadResult`. Each sends
  one frame and reports the answer: an exception code and whether it is the
  documented one, or a normal reply of the requested size. The ordinary read
  policy still refuses these windows. Bus receive storage grows from 64 to 72
  bytes so a 69-byte normal reply to `0x0020/32` arrives whole. On firmware
  `0x0029` only `0x0020/32` answers with its documented code (05); `0x001C/1`
  reads `0x0000` and `0x0027/1` returns the last written motion command.
- `ESS_RS::SAVE_QUIET_US` (2 s) and `persistenceQuietUntilUs()`. The drive
  ignores requests for about 1.1 s after a save echo, so the persistence
  verification read is scheduled once after the quiet time, not retried.

**Standalone application and console**

- Drive group: `group set` declares 1..15 unicast members, each checked by an
  identity, configuration and profile read before any write; `group move
  relative ... [start staged|sequential] on-failure leave|stop normal|stop fast`,
  `group stop normal|fast`, `group read state` and the cached `group status`.
  Staged starts write and read back every member first and send no start if any
  staging fails. Bench-tested on three drives
  ([console](docs/console.md#drive-group)).
- Independent member requests: `group plan` relative and absolute moves with
  per-member coordinates (`group axis`) and references (`group reference`). All
  members are checked before any write; each keeps its own evidence and result.
- Per-terminal I/O qualification for assignment, drive settings, segment
  settings and finite moves, with recorded input and output status mappings
  (`recorded`) for model `0x4EEA`, firmware `0x0029`. Settings routes on
  connected terminals take current input records.
- Board-declared terminal wiring (`examples/common/FixtureWiring.h`,
  `ApplicationOptions::fixtureWiring`): a validated table from `BoardPins.h` or
  `menuconfig` applies at boot, after `useaddr` and to new group members.
  `wiring` and `group wiring` override it for the session.
- `bench` command for the bench board's relays, MOSFETs and isolated input on
  Arduino and native ESP-IDF. Each on has a 1..60000 ms hold, any stop turns
  all outputs off, and input edges are timed. The fixture was wired and checked
  on 18 November 2026 ([bench I/O](docs/bench_io.md)).
- Input-started motion: `arm position|segment|velocity|pv`, `arm trigger`, `arm
  inspect` and `disarm` stage a function 7, stored PT record (12), speed or JOG
  (8-10) or PV (13) start with no start word, pulse one owned bench output once
  after line-isolation reads and attribute the start. `arm home` is refused
  before traffic. Bench-tested on three drives ([guide](docs/ess_input_start.md)).
- PT layout `pt2-deadman` (`arm segment xN relative RECORD pt2-deadman`): X1/X2
  select records 1-4 and X3 is a stop (function 5, polarity 1) held inactive
  by `mosfet2`. The arm keeps every `pin3` check and refuses
  `stop_input_active` while the stop reads active; records 5-16 refuse
  `record_unreachable`. The core reports `stopInputObserved` (JSON
  `stop_input_observed`, `stop_input_us`) when a stop input of the arm's stop
  check reads active after the ON, and refuses an arm whose baseline shows it
  active. The trigger refuses L4 when a member's stop input reads active.
  Bench B1 passed ([wired bench 21](docs/reports/2026-12-10_wired_bench_21_signed_records.md)).
- Signed stored records: stored PT targets take -`0x0FFFFFFF`..`0x0FFFFFFF`
  (two's complement, outside refused `invalid`) and PV record speeds
  -3000..3000. The arm and execution checks decode the sign; the
  `record_sign_unqualified` refusals are removed. A negative START (start speed)
  is still refused `SEGMENT_SIGN_UNRESOLVED`. `caps` reports
  `segment_pulse_claim` `order_0_signed`, `negative_pv_speed` `twos_complement`
  and `negative_segment_speed_encoding` `start_speed_unresolved`. Measured by
  wired bench 21 W0b/W0c and PV4 on three ESS23-RS20 drives; P11, P9s, P3s
  and PV3n passed on the promoted image.
- Standalone moves, velocity, group members and arms are refused before TX
  while an assigned limit, stop, emergency-stop or release input reads active;
  `enable` is refused while a release input is active. Stops are never refused
  by an input. `driver set soft-limit 1` is admitted after the application's own
  home with the stated `soft-limits` fact.
- Position-profile candidates: validated five-word staging with readback, no
  start or save, and host archive export and import.
- Named limits through explicit calls: `position limits set RPM RATE RAMP case
  NAME` for the selected axis, and `velocity limits qualify|raise|reset` beyond
  the default serial velocity envelope (|rpm| <= 60, 1..1000 ms; now up to
  12000 ms). `velocity jog set SPEED ACCEL DECEL` writes the JOG words with no
  start and reads them back.
- `tuning candidates [check ... | threshold VALUE | reset]` shows and checks the
  candidate row of each control and tuning field.
- Typed qualification routes with no bus traffic: `home`, `velocity` and
  `position-clear qualification install|revoke` and `motion-profile start-speed
  relation`. `caps` lists them under `qualification_routes`.
- `home restore` and `velocity restore SNAPSHOT_ID|inspect` write the exact
  words of an earlier checked `home read` or `velocity read` of the same drive,
  with no start, and read them back. A lost acknowledgement is never resent.
- Stop results: public `submitStop` and copied action results, two primary and
  two protected fast-stop escalation slots; `stop fast` can escalate a running
  `stop normal`. `motor-release after-stop ID ...` releases after a failed stop
  and keeps its motion uncertainty.
- Communication and persistence facts: `communication qualification install
  ...` and `persistence qualification install ...` (with `inspect` and
  `revoke`) bind one exact request for 60 s, and each begin needs one.
  `persistence node record|restore` restores a recorded custom node word.
  Factory restore is refused before TX (`recommissioning_unavailable`).
- Discovery `past-silent`: one tuple, silent addresses recorded beside the
  findings, one bounded settle per silence, and an end that needs `recover`,
  `discover restore` and `discover finish`.
- Bench-fixture routes that no drive confirms: `broadcast accel 300|301 | start
  relative | stop normal|fast` sends one address-0 frame and listens 200 ms
  (broadcast stays out of production use); `unconfirmed ADDRESS probe | baud
  115200 stationary route-back | save stationary route-back` sends one unicast
  frame and keeps the 200 ms window unread.
- `drv` reports `usb_stall` (count, nudges, longest stall, USB registers); a
  stalled console output gets one IN-packet nudge after 1 s.
- Local Doxygen configuration (`docs/Doxyfile`). CI does not run it.
- Application API for the console-only operations (standalone 18):
  `submitAction` (enable, ordinary release, alarm clear, position clear),
  `submitRead` (identity, configuration, state), `submitVelocity` and
  `copyVelocityResult`, `submitRecovery` and `copyRecoveryResult`,
  `communicationSession`, `persistenceSession` (explicit save),
  `inputStartSession` (arm, trigger, inspect, disarm; wired bench 08's
  programmatic route), `selectAxis`, `hostAxis`, `cancelOperation`,
  `hostSerialSetting` and `motionProfileSession`. The console verbs call these
  functions, so frames, refusals and fields are unchanged; API results are
  copied and never reported on the console. Bench G2 passed on 10 December
  (image U, `3b4fb17`).

**Bench and verification tools**

- Bench harness for the wired fixture ([tools](scripts/README.md)): one
  `scripts/bench_*.py` runner per scenario and `coverage_matrix.py`; the
  shared-output interlock (`test/line_isolation_cases.json`); run folders with
  `result.json` and an offline checker; baseline comparison and restoration
  through ordinary setters; `Console.inherit` for an operation left running by
  an earlier session. pyserial is imported only where a port opens.

### Changed

- `persistence begin factory-restore` is parsed but refused before TX
  (`recommissioning_unavailable`); 1.0.0 performed it under the commissioning
  token. This is an intended restriction until restricted recommissioning is
  implemented. The core `prepareFactoryRestore` is unchanged.
- Standalone 17 cleanup, no behavior change: equal console and application
  setup code is shared, long console and service functions are split at
  operation boundaries, shared refusal bits and poll intervals are named, test
  frames use one independent CRC (`test/TestCrc.h`) instead of the production
  CRC, and CMake lists the console app suites and host-tool tests once.
  `verify.py` now also requires the IDF builds of `fixture_wiring_app` and
  `connected_setters_app`.
- `prepareState` reads the state in one FC03 `0x0006/7` request (19-byte reply)
  instead of three. Only a complete read publishes the three `StateBlock`s; a
  failed read keeps all previous console values. A `read state` or monitor poll
  is one bus transaction.
- Every typed pair write refuses word order 1 (`0x0019` = 1) before TX:
  position moves, the profile candidate, soft limits, PT targets and the home
  offset. Reads still decode either order.
- The default position ceiling is 50,000 command increments/s, down from
  200,000. Above about 60,000/s firmware `0x0029` can turn a late `stop normal`
  into endless creep. At subdivision 51,200 the ceiling is 58 rpm, was 234
  ([report](docs/reports/2026-11-04_stop_normal_rate_ceiling.md)).
- Negative targets work on firmware `0x0029`: `moveby -N`, `moveto` below zero
  and negative advanced targets. The RAM boot zero reads feedback as signed.
- Motion starts wait 1 s after an `enable` or an accepted `alarm-clear`; the
  drive ignored starts sent up to 0.6 s after either. `moveby`/`moveto` wait,
  other motion routes answer `busy` and the input-start trigger
  `enable_settling`. The wait is per address and survives selection, group
  changes, recovery and rebinding.
- Refusals for a missing qualification are `qualification_required`, in place
  of `unavailable` or `invalid`: `home`, `velocity` and `position-clear`, and
  settings routes refused for connected or unknown wiring, which also name a
  `reason`, `read_first` and `terminal`.
- Homing completes on HOMED after a witnessed low with RUNNING clear and
  position 0; IN_POSITION is no longer required. Supervision uses
  `moveTimeoutMs` (30 s) with 500 ms polls after RUNNING. Input checks are per
  method on every poll, and unknown MOTION bits are unqualified readiness. The
  stored method, rates and ramp need not match, since staging overwrites them.
  Admission replies `accepted`.
- Write replies are classified in one place, with one inclusive closure
  deadline in every ESS engine. Exception 05 is UNKNOWN, not REJECTED, so a
  velocity start answered with 05 stops. A late reply or supplied execution
  uncertainty stays UNKNOWN and never leads to a start.
- Stops: a never-transmitted stop may use one bounded recovery and is sent once
  under its admission deadline; a sent stop whose reply is lost stays `unknown`
  and is never resent. Stops need no prior probe or ordinary result capacity;
  overwritten stop evidence is counted. `cancel` and `monitor off` let an
  in-flight frame settle.
- Control and tuning setters admit one field per request, and only that field's
  candidate row or the exact restore, on any drive whose fresh identity read
  shows `0x4EEA`/`0x0029` (1.0.0: address 1, lock delay and input filter 2/3).
  Encoder resolution changes are refused (`encoder_change_refused`): 2000 in RAM
  made a drive hunt violently.
- The input-filter candidates are {0, 1, 2, 3, 5, 10, 20, 50}, from and to any
  value in the set; 100 suppressed 200 ms pulses.
- The Arduino loop task and the native ESP-IDF owner task have 16 KiB of stack
  (1.0.0: 8 KiB).
- Input polarity with an UNKNOWN status mapping is admitted on any terminal
  whose previous and final function are both 0; output polarity for a load
  stated with either level. I/O settings check each intermediate FC06 state.
- Serial velocity needs a fresh checked input status, like a move. With a
  speed, JOG or PV input on a connected terminal it also needs triggers
  inhibited and the input inactive. `caps` no longer lists `external_jog` as
  unsupported.
- Typed position targets above `0x0FFFFFFF` in magnitude, relative moves from a
  reference that is not idle stationary ACTUAL evidence, and velocity durations
  the poll budget cannot cover are refused before traffic. Typed read and probe
  frames require full transmission.
- After a confirmation, a later readback mismatch makes a communication write
  uncertain.
- `bench_probe.py` follows exact firmware stop replacement IDs with separate
  ordinary, recovery, stop, escalation and group result quotas. Its cleanup
  answers a refused stop with one `recover` and one fresh stop.
- `platformio.ini` defaults to the console image `bench_s3_load_timer`.
- Package metadata names THYMOS Solution s.r.o., Jan Havelka and
  info@thymos.cz, and the GitHub page as homepage.
- Refactors without behavior change: a shared transport-evidence copier, HOME
  grammar and formatting units, a debug-session unit, pure host validation
  modules, private settings-admission validators, explicit operation-kind
  dispatch, shared RTU reply envelopes, `Console::dispatch` route functions and
  bus scheduling cleanup. The unused `admitAxisWrite` wrapper was removed.

### Fixed

- Two source breaks against 1.0.0 found by the release compatibility check:
  - `TrafficCapture::begin(uint64_t)` is again a separate function next to
    `begin(uint64_t, DriveProfile)`, so a member pointer of the 1.0.0 type
    binds. It records an UNKNOWN profile, as before.
  - `home methods` again reports `auxiliary` as the integer 7 (method 35,
    zero offset), as 1.0.0 did. The full list is the new `auxiliary_choices`
    `[0..11]`; `auxiliary_method_35` `[7,6]` is unchanged.
- The wired soak driver stopped before opening the port: the PT run read a
  drive address the soak arguments lack (since `2b5f62a`). Found in the
  standalone 17 bench regression.
- After `communication finish` moved the selected drive to another address,
  `wiring` kept the old address's board sources but showed no board row. The
  moved drive now starts from its new address's board entry, or UNKNOWN
  without one, as after `useaddr`; a baud or format change keeps the
  declarations. Found in wired bench 17 D1 (owner session 4).
- `bench_probe.py communication` stopped after an address write's designed
  `ADDRESS_ACK_UNRESOLVED` outcome (detail 19); it now continues to the
  confirmation read when the exact echo was checked. Nothing is resent.
- ESS replies at 115200 8E1 were refused as `EARLY_REPLY` (measured 0.42-0.58
  ms after TX end). Every format at 115200 now uses the 35-bit first-reply gap
  (304 µs), as 8N1 did; 38400 keeps it for 8N1 only (D20).
- ESS replies at 38400 8N1 were refused as `EARLY_REPLY`. The first-reply gap
  there is now 35 bit periods (912 µs), as at 115200 (304 µs); admission and
  frame closure keep t3.5.
- The `release` action is observed as long as a configured stop. With a brake
  output assigned, firmware `0x0029` reports RELEASED about 1.34 s after the
  release, past the old 500 ms window. The write is never repeated.
- A serial velocity run's stop budget after its timed stop is 4.5 s (direct)
  and 5.5 s (normal), including the recovery allowance. With 2 s and 3 s a stop
  could expire unsent or lose the end of a 2000 ms deceleration.
- `recover` replies `busy` while a serial velocity run may be moving; it used
  to cancel the run and leave the drive running. Velocity keeps a sent poll's
  evidence when the overall deadline expires.
- `alarm-clear` is admitted against an address's earlier conflict when fresh
  reads show the alarm, RELEASED, speed 0 and a steady position. Alarm 5
  latched during a move could otherwise be cleared only after a controller
  restart.
- A cancelled ordinary probe settles without faulting the bus. Discovery
  restoration failures and post-ACK stop bus faults end promptly with their
  evidence.
- The start-speed move lock follows the drive whose start word may have
  changed; other drives no longer inherit it after `useaddr`. The simple
  route's own setup no longer revokes a start-speed relation stated just before.
- An input-start trigger is refused before any port call when a member's
  context changed since arming.
- A group member keeps its origin through the settling tail of its own stop; a
  lagging speed word no longer revoked its coordinates.
- The bus owner accepts a sequence step whose deadline lies within the
  operation's budget, including an earlier readiness expiry; work outside it is
  still rejected.
- The units preview no longer names an obsolete ramp register, the `?` help
  hint is correct, and C++11 and volatile build warnings are resolved.
- Verification rejects empty or incomplete CTest evidence and coverage claims
  without the actual producing API. Host result validation rejects malformed or
  contradictory records, such as a non-integer home method or homing success
  after a stop.

## [1.0.0] - 2026-10-07

**First release**

All earlier 0.x numbers were development versions, not published releases.
This entry combines that work and the subsequent fixes into one release history.

**Known limits**

ESS23-RS20 raw model `0x4EEA`, firmware word `0x0029` is the tested fixture.
Other models, external-input mechanics and all native families are not fully
qualified. Nine named native-family gaps and 18 guarded paired setters remain.
High-speed drive reset-like and persistent-RUNNING behavior remains unresolved
outside the conservative tested envelope. No motor firmware update was applied.
The four-hour run and boundary tests are finite evidence, not a guarantee of
absolute reliability. See the full checkout's `docs/releases/1.0.0.md` and
`docs/ess_api_cli_coverage.md` for scope and evidence.

### Added

- Framework-independent C++11 core with caller-owned buffers and bounded
  operation state. No UART, heap allocation, clocks or automatic retries.
- Exact integer/rational targets, coordinate frames, origins, limits, wrapped
  angles and explicit rounding. Independent position, velocity and acceleration
  units; conversions require the relevant scale and reference information.
- Generated ESS-RS register catalogue and access policy from one reviewed
  ledger. Checked FC03/FC06/FC10 codecs, exceptions, paired values and probes.
- Typed identity, configuration, state, alarm and I/O observations with separate
  validity, configuration context and age.
- Finite position, bounded velocity, action/stop and supported homing sequences.
  Acknowledgement, completion, interruption and unknown execution are distinct.
- Typed driver, optional I/O, stored-record, control and tuning settings.
  Checked readback retains partial updates and invalidates affected references.
- Explicit host serial selection, communication commissioning, persistence
  preparations and bounded non-changing discovery.
- Shared Arduino and native ESP-IDF ESP32-S3 application: one bus owner,
  priority stop, bounded queues/results, passive traffic diagnostics and console.
- Simple `moveby`, `moveto`, `speed`, `accel`, `decel`, `subdivision` and
  `settings` commands alongside the detailed API-oriented console.
- Finite Python feature/load/motion scenarios with strict reply correlation,
  incremental evidence, explicit cleanup and no uncertain motion replay.
- Quick/full verifier, GCC/Clang and firmware CI, isolated public-header builds,
  C++11/C++17 consumers and clean source/install packages.

### Changed

- Package identity is `MotorControl-RS`; C++ namespace, include directory and
  CMake target use `MotorControlRS`.
- Platform startup, USB, tasks, allocation and pins stay outside the core.
  Arduino and native IDF reuse the same application and USB console driver.
- Default position policy combines 2,000 rpm, 200,000 command increments/s and
  100..2,000 ms native ramps. Active subdivision is required; no silent clamp.
- Simple moves use nearest-step rounding and a RAM-only session origin.
  Detailed APIs retain explicit rounding, reference and generation contracts.
- Human console commands recycle delivered successful results. Retained
  failure details do not keep motor ownership after a confirmed stop.

### Fixed

- Exact conversion overflow/cancellation cases and unnecessary gearing or lead
  requirements for conversions that do not cross those coordinate boundaries.
- Delayed observation delivery, stale generations, recovery settlement and
  old queued work incorrectly surviving recovery.
- Partial settings reconciliation, lost origin context and stale prepared work.
- Stop/resume ownership, rejected-move cleanup and successful-result pressure
  that could leave ordinary commands unusable.
- Short moves missed between polls: two fresh exact stopped endpoint readings
  can establish completion under the documented shared mover conditions.
- Stop observation budgeting and strict handling of interleaved serial replies.
- USB output lost-event failure: both firmware consumers use the existing IDF
  USB driver; bounded backpressure remains separate from motor traffic.

### Removed

- Superseded direct admission paths and duplicated application workflows.
- Product-specific board names from reusable interfaces.
- The implication that catalogue coverage, a write echo or a successful build
  establishes full motor functionality or physical qualification.
