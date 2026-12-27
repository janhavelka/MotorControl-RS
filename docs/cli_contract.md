# MotorControl-RS standalone CLI contract

Arduino and native ESP-IDF compile the same
[console](../examples/probe_cli/ProbeConsole.cpp) and
[application](../examples/probe_cli/ProbeApp.cpp). `help` lists callable commands
once; `help COMMAND` supplies exact syntax and examples. The
[console guide](console.md) explains ordinary use, and the
[API/CLI inventory](ess_api_cli_coverage.md) records coverage and explicit gaps.
These sources replace the earlier speculative `motor ...` and
`profile ess-rs ...` grammar.

Plain commands produce human-readable output. An explicit `@ID` prefix selects
correlated JSONL; command IDs and admitted operation IDs are distinct. Output
format is retained for asynchronous completion and deferred stop replies.
Protocol 3 uses `stats reset` for local counters, `stop fast` for the ESS
emergency-stop request and `probe` for presence. The former `?`, `ver`, `ping`,
`reset`, `health check`, `help advanced` and `profile ess_rs` operation aliases
are unavailable. Automation must use the matching protocol-3 client.

The LC57BK family uses the same `@ID`, `result`, `cancel`, `release`, `status`
and `recover` services. Its JSON profile is `lichuan_lc57bk_rs485`. The top-level
`probe` and motion verbs still address ESS. Plain `discover` also defaults to
ESS. `discover profile lichuan_lc57bk_rs485` or `lichuan_tl57_rs485` selects
that Lichuan candidate for one scan. `discover manufacturer lichuan` names both
and is refused with `ambiguous_profile` before TX. Use `profile list`
to inspect compiled candidates, their qualified release subsets and their
fixture-specific probe evidence.
Decoded debug output uses the admitted transaction profile. Unassociated
receive bytes carry profile `unknown` and remain raw. The [LC operation
ledger](reference/lichuan_lc57bk_rs485_operations.json) records callable coverage.

## TL57 responder probe, reads and actions

`tl57 probe [address]` submits one FC03 read at `0x0001/1` through the shared
owner. Omitting the address uses the selected endpoint. The active tuple must
be 9600, 19200, 38400 or 115200 baud with 8N1, 8N2, 8E1 or 8O1. The probe
uses ordinary RTU turnaround on all tuples. A normal reply reports
`raw_version` and responder confidence. Checked exceptions retain the raw code.
Neither reply identifies a manufacturer, firmware revision or exact model.

The admitted JSON profile is `lichuan_tl57_rs485`. Use the shared `result`,
`cancel`, `release` and `recover` services. The `tl57_probe` field in `status`
is cached. Copied debug traffic uses the admitted profile from the first TX.
`profile list` includes this software candidate. The bounded scan is in
[TL57 discovery](#tl57-discovery). [Public API and evidence](prompts/lichuan_tl57_rs485/progress.md#stage-02b-handoff).

| Command | Effect |
| --- | --- |
| `tl57 read versions [address]` | Read the raw pair at `0x0001/2` with unresolved version labels. |
| `tl57 read state [address]` | Read status, alarm, DI/DO state, raw signed position and signed rpm at `0x0004/7`. |
| `tl57 read config [address]` | Read eight bounded windows for I/O, stored serial settings, subdivision, motion and homing parameters, configured loop mode and raw factory values. |
| `tl57 enable [address]` / `tl57 release [address]` | Send shaft lock/release and report status bit 4 from a new state sample. |
| `tl57 clear-alarm [address]` | Request alarm clear and check the fault bit and raw alarm word. |
| `tl57 clear-position triggers-inhibited [address]` | Declare external triggers inhibited. Check stationary, fault-free state, request zero, then check zero position and stationary state. |
| `tl57 stop normal` / `tl57 stop emergency` (optional address) | Interrupt TL57 work at that address. Send only `0x0020` or `0x0040` to `0x004E` and check stopped state. |

A stop requires a confirmed acknowledgement followed by one fresh FC03 sample
with the running bit clear and speed zero. `observation_limit` retains an
unmet predicate. Lost acknowledgement retains unknown execution. The owner
expires cached qualifications at write dispatch. A retained result can be
inspected after cancellation, deadline or recovery. Raw bit 4 reports the
drive indication. Electrical disable, holding torque and shaft motion require
independent evidence.


Omitted addresses use the selected endpoint. The JSON terminal is
`tl57_read` and includes step evidence and binding generations. A failed or
stale result retains its wire evidence. A successful configuration result
covers several transactions with an enclosing acquisition span.
[Public API and evidence](prompts/lichuan_tl57_rs485/progress.md#stage-03-handoff).

### Finite TL57 JOG and velocity

Read `tl57 read state [ADDRESS]` first. The ordinary owner requires a fresh
stationary sample from the same endpoint, serial tuple and configuration.
The external-trigger declaration applies through setup and start. Both commands
stage signed motor RPM and positive native ramp times, verify the readback
and check stationary state again before starting.

```text
tl57 jog SIGNED_RPM ACCEL_MS DECEL_MS DURATION_MS MAX_RPM MIN_RAMP_MS triggers-inhibited [ADDRESS]
tl57 velocity SIGNED_RPM ACCEL_MS DECEL_MS DURATION_MS MAX_RPM MIN_RAMP_MS triggers-inhibited [ADDRESS]
```

`jog` uses the native command. `velocity` uses the common finite request with
verified native ramps and a profile-normal stop. The application API also accepts
checked common velocity units. The full conversion interval and the
rounded speed must fit within ±`MAX_RPM`. A radian request that straddles
a limit fails before staging. Neither route supports continuous operation, live
speed changes, reversal while moving, blending, pause/resume, a device queue,
a drive watchdog or generic acceleration mapping. Run a separate finite command
after a new stationary read to change direction. `tl57 release` is a distinct action.

Duration starts at admission and includes setup. Console limits are 1–6400 ms,
with up to 64 polls at 100 ms intervals. CLI freshness is five seconds. The
prepared stop has a 1500 ms dispatch window after expiry. The owner must keep
servicing the sequence, including settling an already-transmitted frame. A lost
start or poll can bring the stop forward. The stop may take one bounded bus
recovery if it has sent zero bytes. A partially transmitted stop keeps an unknown
outcome. An outstanding stop obligation keeps the axis reserved. An explicit
`tl57 stop normal|emergency` can interrupt the run or settle that obligation.

`result ID` reports setup evidence, signed running feedback, stop
acknowledgement and the fresh post-stop state separately. The actual run speed
may differ from requested RPM. Success requires observed running in the requested
direction and a checked post-stop sample with running clear and speed zero.
Expiry alone establishes neither. `health` remains the host's cached report.

## Finite TL57 positioning

Use `tl57 read state ADDRESS` before `tl57 move`. The console uses its latest
checked TL57 state sample. The address, tuple and generations must match.
The sample has a five-second admission and start-dispatch age limit.
`tl57 move help` prints the syntax.

```text
tl57 move rel|abs PULSES RPM START_RPM ACCEL_MS DECEL_MS write|update|stored ignore|interrupt MAX_RPM MIN_RAMP_MS MAX_TRAVEL open|closed-actual|closed-commanded [BASE_PULSES COUNTS_PER_PULSE TOLERANCE target|cycle] [poll-ms N] triggers-inhibited [ADDRESS]
```

The optional four feedback arguments are required for either closed-loop mode.
Declare the established base in command pulses, signed feedback counts per pulse
(integer or fraction), and tolerance in raw counts. The console uses coincident
command and feedback origins. The application API also accepts calibrated
offsets, common units, axis limits, rounding and wrapped-angle policies.
Use a zero ratio only for a closed-loop relative `ignore` move requesting a
native status cycle with an independently established base. The caller must
keep external triggers inhibited through setup and start.

`MAX_TRAVEL` bounds the displacement in pulses. Both speeds are limited by
`MAX_RPM` and 3000 rpm. Start speed may be zero. Run speed and both ramp times
must be positive. Ramp times must be at least `MIN_RAMP_MS` and at most
2000 ms. Mechanical limits and the feedback calibration come from the caller.
The console samples at 100 ms by default, up to eight times. Select an interval
appropriate to the commanded travel. Observation exhaustion retains the last
state and the independent trigger disposition.

- `write` stages the target pair, speed, start speed and ramp words, then checks
  the setup readback. `update` reads the settings and writes only differences.
  `stored` requires all six words to match before starting.
- `ignore` requires a fresh stationary state. `interrupt` explicitly selects
  control bit 2 on the drive. The owner reserves the endpoint for each sequence.
  `tl57 stop normal|emergency` can interrupt every phase of that sequence.
- Inspect `execution` for the trigger and `steps` for individual writes.
  `commanded_endpoint` reports open-loop command position. `feedback_endpoint`
  reports a calibrated comparison. `native_cycle` reports running followed by
  stopped, in-position status with raw feedback left uncompared.

## Stored TL57 paths

`tl57 path help` prints the syntax. Reads need no state sample. An edit uses
the latest checked `tl57 read state` sample (stationary, same address, tuple
and generations, at most five seconds old) and the `triggers-inhibited`
declaration. The declaration covers that exact candidate through readback.

```text
tl57 path read policy|position SLOT|speed SLOT [ADDRESS]
tl57 path policy interrupt|ignore relative|absolute triggers-inhibited [ADDRESS]
tl57 path position SLOT TARGET RPM ACCEL_MS DECEL_MS triggers-inhibited [ADDRESS]
tl57 path speed SLOT SIGNED_RPM ACCEL_MS DECEL_MS triggers-inhibited [ADDRESS]
```

Slots are 0..15. Position speed is 0..3000 rpm, speed-slot speed is -3000..3000
rpm and ramps are 0..2000 ms. Out-of-domain values return
`invalid_path_parameters` before any request. The edit reads the record, writes
only changed fields (FC10 for the target pair, FC06 for each scalar) and reads
the record back. The JSON terminal is `tl57_path`. `effect` is `not_written`,
`unchanged`, `partial`, `unknown`, `written` or `verified`; `fields` holds
prior, desired and readback words with each write's execution, and `steps`
holds every frame. Every TL57 write supersedes the state sample, so read state
again before the next edit. `tl57 stop` or `cancel` ends an edit after its
in-flight step; nothing is replayed.

These commands store configuration only. They send no trigger and do not show
that a path is armed or ran. `tl57 read config` adds `path_arming`: the inputs
holding the position (12) and speed (13) triggers and selectors 0..3 (14..17),
and the bit mask of slots those selectors reach, or `unresolved` when a
function is assigned twice. Physical input state and wiring stay unobserved.

## TL57 homing and soft limits

`tl57 home help` and `tl57 limits help` print the syntax. Reads and edits use
the stored-path rules above: the same state sample, `triggers-inhibited`
declaration and `effect` values. Their JSON terminal is `tl57_settings` with
`settings_kind` `homing` or `soft_limits`.

```text
tl57 home read [ADDRESS]
tl57 home config METHOD SEARCH_RPM CREEP_RPM RAMP_MS OFFSET triggers-inhibited [ADDRESS]
tl57 home start 35 POLL_MS MAX_POLLS open|closed|unknown triggers-inhibited [ADDRESS]
tl57 home start 17|18|24|29 POLL_MS MAX_POLLS open|closed|unknown MAX_RPM MIN_RAMP_MS no|nc switch-qualified triggers-inhibited [ADDRESS]
tl57 limits read [ADDRESS]
tl57 limits stop|emergency on|off POSITIVE NEGATIVE triggers-inhibited [ADDRESS]
```

METHOD is 17, 18, 24, 29 or 35; any other value, speeds above 3000 rpm, ramps
above 2000 ms or a non-integer offset return `invalid_home_parameters` before
any request. Limits are signed native pulses with POSITIVE >= NEGATIVE, or
`invalid_limit_parameters`. The offset pair and both limit pairs are written
whole with FC10, never as FC06 halves. The drive applies soft limits only
after homing; host limits stay separate.

`tl57 home start` uses the latest checked state sample (at most five seconds
old). It reads the homing record, for methods 17/18/24/29 the input
assignments, then state, writes `0x004E = 0x0010` once and polls state every
POLL_MS (1..60000) up to MAX_POLLS (1..200). It never writes a setting, input,
polarity or pre-clear word and never resends the start. The stored method must
equal METHOD. A switched method needs the stored speeds and ramp inside
MAX_RPM/MIN_RAMP_MS, its function on DI0 (origin), DI1 (positive limit) or DI2
(negative limit) with a polarity bit matching `no|nc`, and the
`switch-qualified` declaration that the switch is wired and reachable. A
missing declaration returns `qualification_required`. Method 35 needs a zero
stored offset and refuses a homed axis already at 0.

The JSON terminal is `tl57_home` with `home_kind` `start`. It reports `phase`,
`check` (the first refusal, or `homed_not_renewed` when polls end), `execution`
of the start, `completed`, `needs_stop`, `homed_low_observed`, `polls`,
`last_state`, the raw `config` and `inputs` words and every step. A homed bit
already high is not completion. `native_zero_reference` is true only for a
completed method 35 with a zero offset and `open`. While `needs_stop` is true
the axis stays reserved: a moving method may still run after a timeout, cancel
or lost acknowledgement. `tl57 stop normal|emergency` interrupts every phase
and settles that obligation; `cancel` does not stop the drive. Hardware is not
run: no TL57 fixture exists.

## TL57 I/O, direction and subdivision

`tl57 io help` and `tl57 direction help` print the syntax. Reads and edits use
the stored-path rules above. The JSON terminal is `tl57_settings` with
`settings_kind` `inputs`, `input_filter`, `outputs` or `direction`.

```text
tl57 io read inputs|filter|outputs [ADDRESS]
tl57 io inputs NC_MASK F0 F1 F2 F3 F4 [protected-change] triggers-inhibited [ADDRESS]
tl57 io filter COEFFICIENT triggers-inhibited [ADDRESS]
tl57 io outputs NC_MASK F0 F1 FORCE_MASK [protected-change] loads-qualified triggers-inhibited [ADDRESS]
tl57 direction read [ADDRESS]
tl57 direction normal|reversed SUBDIVISION triggers-inhibited [ADDRESS]
```

Inputs DI0..DI4 take functions 0..6 and 9..17; NC_MASK bit n is DI n (0 NO,
1 NC), bits 0..4 only. Outputs DO0/DO1 take functions 0..5, 9 and 10; NC_MASK
and FORCE_MASK use bits 0 and 1, and a force bit needs function 9 (bit 0) or
10 (bit 1) on an output of the same command. A nonzero function may appear on
one port only. COEFFICIENT is 0..1024 and SUBDIVISION 400..51200 pulses per
revolution. Other values return `invalid_io_parameters` or
`invalid_direction_parameters`, an unknown kind `invalid_kind`, all before any
request. Function 0 means no function, not an unwired terminal.

`loads-qualified` declares that every load on DO0/DO1 may switch from
admission through readback; without it an output edit returns
`qualification_required`. `protected-change` declares an intended move,
removal or contact change of functions 1..6 (origin, limits, release, stop,
forced stop) or of a brake output (function 5). Without it such an edit reads
the record and stops before any write with `check` `protected_change`. A
contact change on an input whose stored or new function is 9..13 (JOG, home,
path start) always stops with `trigger_polarity`; polarity is not a trigger.
A force write that would carry a stored bit 2 stops with `reserved_bits`.
Stored bits that name no port are written back unchanged. The force word is
written last.

Every settings terminal reports `check` (`none` unless an edit stopped after
the prior read) and `reference_may_have_changed`, true once a direction or
subdivision write was acknowledged or is unknown. Every TL57 write expires the
address's configuration and coordinate generations, so prepared moves and
references must be rebuilt. An edit is refused with `axis_conflict` while a
home, move or other edit holds the axis. No command saves, changes loop mode or
writes a manufacturer word; `tl57 read config` reports those raw. The limit
stop stays in `tl57 limits`. Hardware is not run: no TL57 fixture exists.

## TL57 serial commissioning and save

`tl57 serial help` and `tl57 persistence help` print the syntax. The terminal
is `tl57_settings` with `settings_kind` `serial` or `save`.

```text
tl57 serial read address|format|baud [ADDRESS]
tl57 serial address NEW CHECKS DELAY_MS WINDOW_MS sw1-4-off endpoint-vacant route-back triggers-inhibited [ADDRESS]
tl57 serial format 8N1|8N2|8E1|8O1 CHECKS DELAY_MS WINDOW_MS route-back triggers-inhibited [ADDRESS]
tl57 serial baud 9600|19200|38400|115200 CHECKS DELAY_MS WINDOW_MS sw5-on route-back triggers-inhibited [ADDRESS]
tl57 serial check [ADDRESS]
tl57 serial status
tl57 persistence save [serial-route-change] triggers-inhibited [ADDRESS]
tl57 persistence factory-restore
```

`NEW` is 1..247, `CHECKS` 1..4, `DELAY_MS` 0..600000 and `WINDOW_MS`
1..600000; other values return `invalid_serial_parameters`. The declarations
come in the order shown; a missing one returns `qualification_required`.
`sw1-4-off` declares that SW1..SW4 are all OFF, so `0x0020` is the active
address; `sw5-on` that SW5 is ON, so `0x0028` selects the baud; no switch
selects the format. `endpoint-vacant` declares that `NEW` is free and reserved
by the caller; `route-back` that a manual route back (switches, restart)
exists. The drive reports none of these.

A change reads the stored word at the current route and stops with `check`
`serial_source` when it is not the current route's value or code. Otherwise it
sends one FC06 at the current route and ends there: outcome `acknowledged`
with effect `written`, a documented rejection, or unknown execution. No
readback, save, restart, retry, scan or host switch follows. An acknowledged
or unknown write starts the transition; `transition_state` and `activation`
report it. `tl57 serial check` reads the changed word once at `ADDRESS` with
the current host tuple, which must be the route before the change or the
requested route. Set the host tuple first with `host baud` and `host fmt`. A check is
refused (`result` `invalid`) before `DELAY_MS` after the change, after the
window, after `CHECKS` checks, while another check is pending and once the
transition has ended. `activation` is `unobserved`, `stored_unchanged`,
`stored_inactive` (the old route answered with the new word), `active` (the
requested route answered with it) or `conflict`. `active` ends the transition
`succeeded`; exhausted checks or the deadline end it `failed`. One transition
exists at a time; a new change is refused while it is active and before its
deadline. `tl57 serial status` prints it with both routes; `restart` stays
`not_performed` and `save` `not_sent`. A write of `0x0020` also expires the
requested address's cached facts.

`tl57 persistence save` needs a completed `tl57 read config` of the same
address and generations before it: that read is the backup. When its stored
serial words differ from the current route, `serial-route-change` is
required. The save sends `0x004F = 0x0200` once with no read before or after.
The terminal reports `durability` (`unverified` after an acknowledgement,
`unknown` after an uncertain send, `not_saved` otherwise), the backup
operation, its stored serial words, `uncovered` `0x0050..0x00DF` (stored path
slots not in the backup) and `restart` `not_performed`. Durability needs a
read after an owner restart. `factory-restore` returns `unsupported` before
any request: its restored set, route and restart rule are undocumented. Clear
alarm (`tl57 clear-alarm`) is neither a restart nor a restore. `caps`
reports `tl57_serial`, `tl57_persistence` and `tl57_factory_restore`
`unsupported`. Hardware is not run: no TL57 fixture exists.

## TL57 discovery

`discover profile lichuan_tl57_rs485 addresses FIRST LAST [tuple BAUD FORMAT]`
uses the same bounded scan engine as ESS and LC57BK: up to four host tuples,
eight findings and 256 requests, with the same time limits, `past-silent`
policy and `inspect`, `cancel`, `restore` and `finish`. Each address gets the
stage 02b probe, one FC03 read of `0x0001/1`. Tuples must be 9600, 19200,
38400 or 115200 baud with 8N1, 8N2, 8E1 or 8O1; other tuples return
`invalid_tuple` and `identity` returns `unsupported`, both before TX.
`manufacturer lichuan` names LC57BK and TL57 and is refused with
`ambiguous_profile`; a scan runs one profile only.

A TL57 finding reports `raw_version` (or `null`), `execution` and the probe
evidence. `manufacturer_confirmed`, `exact_model_confirmed` and
`collision_excluded` are always `false`: the version word does not identify a
manufacturer, model or firmware revision (TL-D01). A checked exception is a
responder with a documented rejection. Each checked probe outcome, a mismatch
or a timeout included, updates the cached `tl57_probe` in `status`, except a
silence skipped by `past-silent`. `status` then
reports it only while its serial, binding and configuration generations are
current. A reply at a temporary scan tuple is historical once the host tuple
is restored. While a scan owns the bus, TL57, LC57BK and ESS work is
refused. An urgent stop is the exception: `tl57 stop` is admitted at the
scan's original tuple, as the LC57BK and ESS stops are, and ends the scan
`PREEMPTED`. The scan sends no write, action, serial change or retry.
Hardware is not run: no TL57 fixture exists.

## LC57BK reads and fixture facts

| Command | Effect |
| --- | --- |
| `lc57 probe [address]` | Check responsiveness with FC03 at `0x0010/1`. |
| `lc57 read config [address]` | Read enable, subdivision, encoder lines, loop mode, home timeout and power-on home, input assignments and polarity, clear-on-enable, fault mask and two stop-time words. |
| `lc57 read state [address]` | Read loop mode, DI/DO state, commanded and feedback pairs, speed words and both status candidates. |
| `lc57 read segment INDEX [address]` | Read one seven-word stored position record at index 0–7. |
| `lc57 read jog [address]` / `lc57 read home [address]` | Read the documented JOG or homing configuration block. |
| `lc57 caps` / `lc57 alarm help` | Inspect callable operations or find the documented [alarm LED table](reference/13_lichuan_lc57bk_rs485.md#alarm-led-table). |
| `lc57 qualify ADDRESS` | Inspect caller declarations for this binding. |
| `lc57 qualify ADDRESS variant r\|rc\|clear` | Declare the fixture variant or clear the declaration. |
| `lc57 qualify ADDRESS status set\|clear` | Install or revoke fixture evidence for interpreting `0x2401`. |
| `lc57 qualify ADDRESS stationary set\|clear` | Declare observed rest on the fixture at the current host time, or revoke it. |

Use the supported active 9600/19200/38400 8N1 tuple. Omitted read addresses use
the selected address. Qualification commands require an explicit address and
send no frame. The application stores declarations for up to four endpoints.
Recovery, rebinding, host tuple changes, detected changes in the observed
configuration and writes dispatched to the endpoint revoke the facts.
Changing variant revokes status and stationary declarations. Clear stationary
evidence after external activity. The caller must redeclare facts when a
configuration change occurs outside the application's observations.

The state read assembles `0x0312/2` and `0x0314/2` low-word first as separate
raw pairs. Coherence, signedness and physical scales remain open. Encoder
feedback selection requires declared RC hardware and a read of closed-loop
mode. There is no measured position field. Status starts unqualified. A
qualified `0x2401` publishes its ready, alarm, position-complete, home-complete,
speed-reached and limit bits. The completion bits are status levels.
Post-acknowledgement transitions or independently qualified endpoint evidence
are required for completion claims. `0x2403` stays raw and Position N writes
remain guarded. `0x0300` is the stored fault-detection enable mask.
Stationary evidence comes from the caller and is never installed from speed
or position samples.

Read admission yields an operation ID and a fixed deadline. The terminal
`lc57_read` result retains each attempted window and reply. Typed fields
appear only after all steps succeed and the binding remains current.
`result`, `cancel` and `release` use the same operation ID. The
[application API](../examples/probe_cli/ProbeApp.h) exposes submission,
passive copies and explicit delivery acknowledgement and release. Serial fault
causes and identity refinement are unavailable.

## LC57BK discovery

`discover profile lichuan_lc57bk_rs485 addresses FIRST LAST [tuple BAUD 8N1]`
uses the bounded scan engine. `manufacturer lichuan` names LC57BK and TL57 and
is refused with `ambiguous_profile` before TX; select the profile. A scan
carries no identification claim. The active or explicitly
listed scan tuples must use 9600, 19200 or 38400 baud. `identity` is refused
before TX. `discover inspect`, `cancel`, `restore` and `finish` use the admitted
scan profile. LC findings report the checked subdivision word or a checked
exception, with the original target, tuple and deadline. `status` reports the
last LC probe's raw subdivision only while its binding remains current.

The original host UART tuple is restored at a clean boundary. The optional
single-tuple `past-silent` policy uses the same bounded settle and explicit
recovery boundary as ESS. Without it, silence interlocks the scan. The shared
owner retains replies and observations under console pressure. No serial
settings write, drive action, automatic family selection or retry is part of
discovery.

## LC57BK actions

| Command | Effect |
| --- | --- |
| `lc57 stop emergency [address]` | Send control word `0x0040` at `0x2402` with priority. The manual says the drive remains enabled. This command uses RS485. A safety-rated electrical stop or torque release requires separate hardware or drive behavior. |
| `lc57 alarm reset [allow-enable-change] [address]` | Read `0x0008` and `0x001E`, then write `0x0008=0` followed by `0x0008=1`. The option explicitly permits ending at 1 when the initial setting is 0. Holding torque may be lost during the sequence. |
| `lc57 position zero [address]` | Send `0x0021` at `0x2402` with current caller-qualified stationary evidence. An acknowledged or possibly executed write invalidates the device-coordinate generation. |

Use the ordinary [application API](../examples/probe_cli/ProbeApp.h) for the
same admission and retained result lifecycle. Reset retains each write and
stops on an uncertain or rejected step. If only the first write was
acknowledged, the overall execution stays unknown and the result identifies
the acknowledged enable-setting write. With a matching status declaration,
it also reads the current alarm bit at `0x2401` after both acknowledgements.
That sample reports the current alarm level. The behavior of clear-on-enable,
input precedence, and loss of torque still need fixture evidence.

An admitted emergency stop cancels local continuation on the same LC endpoint
and lets an in-flight transaction settle through the owner. Its result has a
separate operation ID. The interrupted action and the stop both retain the
correlation and execution evidence. An interlocked bus can leave the queued
stop unsent. Recovery and a subsequent stop each require a new explicit
request. Cancellation sends no stop. Ordinary actions reserve capacity for
their endpoint's priority stop. Retained stop records require delivery and
release before reuse.

The action result records protocol acknowledgement, known rejection, or
uncertainty. Physical completion remains unobserved, including after a
checked echo or an expired deadline. `lc57 stop normal` applies only to
an owned native JOG. Separate enable/release, configured or direct stop
policies, custom ramps, device-queue guarantees and resume are unavailable.
The config read retains both raw stop-time settings. Their ramp effect remains
unqualified.

## LC57BK finite positioning

| Command | Effect |
| --- | --- |
| `lc57 position native SLOT abs\|rel VALUE RPM ACCEL_MS DECEL_MS MAX_RPM MIN_RAMP_MS ack\|observe triggers-inhibited [inputs MASK VALUE] [ADDRESS]` | Replace one named segment's six command words and start it once. Native target words have unresolved physical units. |
| `lc57 position common SLOT abs\|cmd\|angle VALUE UNIT FRAME RPM ACCEL_MS DECEL_MS MAX_RPM MIN_RAMP_MS SUBDIV SCALE qualified triggers-inhibited [KEY=VALUE...] [ADDRESS]` | Prepare a common target and check the selected endpoint. `cmd` selects displacement from the caller-qualified commanded-position basis. |

Use the ordinary [application API](../examples/probe_cli/ProbeApp.h) for
typed native or common requests. Start with `inspectLc57PositionPrerequisites`
to bind the facts to the current endpoint. The caller must qualify the
endpoint as stationary and inhibit physical starts for the setup sequence.
With configured stop, pause, release or limit inputs, the caller provides
the commissioned safe input levels. Qualification is tied to the endpoint,
serial tuple and configuration generation.

The sequence stages six words, checks the readback, clears control with
`0x2402=0`, then starts once with `0x10+SLOT`. The slot stays overwritten,
its delay word is retained and automatic jumps are disabled. Keep a separate
copy if the record is needed later. The host checks a caller-set rpm cap
and minimum ramp time, plus the documented field bounds. The time words
have no established conversion to physical acceleration. Position N setup
and starts remain guarded.
The standalone route requires its transport topology to exclude local FC06
echoes. This lets the owner attribute the clear and start replies.

`ack` returns the attributed trigger acknowledgement and reports completion
as unobserved. It can run with unqualified status, in which case the drive's
ready, alarm and limit bits supply no admission evidence. `observe` requires
qualified status and a new post-acknowledgement completion cycle. A common
arrival claim additionally requires a qualified endpoint comparison. In an
open-loop fixture that compares command coordinates. It does not measure
shaft position.

The common command requires an existing status declaration. `SUBDIV` is the
expected raw value at `0x0010`. `SCALE` is the independently qualified
native steps per motor turn, expressed as an exact number or fraction.
`qualified` declares that scale and interpretation of the command pair
for this endpoint. Optional values are `origin=NATIVE`, `gear=RATIO`,
`fullsteps=RATIO`, `lead=RATIO`, `polarity=1|-1`, `inputs=MASK:VALUE`,
`path=PATH:TIE`, `round=METHOD:MAX_ERROR` and `approx=MAX_ERROR`.
Supply the scales and origin needed for the selected coordinate frame.
The default endpoint is the command coordinate. For RC encoder feedback,
declare `encoder=COUNTS_PER_UNIT` and `encoder-source=ID`. The defaults are
`encoder-basis=motor` and `encoder-polarity=1`. A `load` basis needs qualified
gearing, and a `linear` basis needs qualified gearing and travel per load turn.
Use `encoder-origin=NATIVE` for the command coordinate at encoder zero.
`endpoint=encoder:TOLERANCE` checks the measured encoder coordinate against the
target with an inclusive tolerance in native command increments. It requires a
qualified encoder origin, an RC variant declaration and confirmed closed-loop mode.

The retained `lc57_position` result distinguishes setup, clear and trigger
execution. An uncertain stage or clear ends the sequence before start. A
lost trigger acknowledgement leaves execution unknown. Use `result`,
`cancel` and `release` with the operation ID. The explicit LC emergency stop
interrupts continuation and retains a separately correlated stop result.

## LC57BK native settings

Use `lc57 settings read FIELD [ADDRESS]` for checked raw reads. Use
`lc57 settings set FIELD VALUE triggers-inhibited MASK LEVELS [commissioning]
[encoder-calibrated] [input-wiring] [output DOx no|nc LOAD] [prior RAW]
[ADDRESS]` for checked updates.
The stationary declaration and raw input policy must match the selected
address and generation. Independently inhibit external triggers throughout
the update. `prior RAW` compares the complete previously observed word.
The result retains prior, candidate, write disposition and separate readback.
A matching echo supplies acknowledgement. Settings changes never request a save.

The motor fields are `half-current-time`, `half-current-ratio`,
`motor-identification`, `direction-level`, `subdivision`, `open-current`,
`closed-current`, `encoder-lines`, and `loop-mode`. The current fields take
raw values in the documented range and require commissioning intent and
matching live loop mode. Encoder lines and selecting closed loop require
RC hardware and the actual encoder calibration. Direction level 0/1 has
no documented shaft direction mapping. A possible write to direction,
subdivision, encoder lines or loop mode advances the coordinate generation.
A possible settings write invalidates prior configuration declarations.

Tuning fields are `current-kp`, `current-ki`, `position-kp`,
`velocity-feedforward`, `velocity-kp`, `velocity-ki`,
`acceleration-feedforward`, `fir-filter`, `vibration` and
`arrival-threshold`. Each uses its native numeric range. Gains and
feedforward require explicit commissioning on a declared variant. The
arrival threshold supplies no physical target or homing tolerance.

I/O fields are `di1`?`di4` with suffixes `-polarity`, `-filter`,
`-function` and `-state`, and `do1`?`do2` with `-polarity`,
`-function`, `-level` and `-state`. Input polarity 0 is normally
closed and 1 is normally open. Output polarity uses the reverse meanings.
Polarity and function changes require the expected full prior word. Input
writes require `input-wiring` and a raw input mask that covers the terminal.
Output writes name the selected DO, current polarity and actual load
(`disconnected`, `indicator`, `control` or `brake`). Digital level writes require
function 1 and change only the requested bit. `-state` reads are read-only
and retain the complete raw word. Extra bits and unrecognized function
codes stay visible without defining another terminal or a disable code.

Protection and timing fields are `home-timeout`, `power-on-home`,
`following-error`, `brake-apply-delay`, `brake-release-delay`,
`clear-alarm-on-enable`, `fault-detection`, `stop-time`, and
`emergency-stop-time`. `default-enable` is read-only on this route.
Timeout and both stop words use milliseconds. The effect of zero timeout
and the actual ramp selected by each stop path remain unqualified. Brake
delays use native values and require commissioning and the scoped DO with
live brake function 4.

Setting `power-on-home` to 1 requires commissioning and
`future-home METHOD NO_MASK` with `home-origin DIx`, `home-limit DIx` or
`home-index` as applicable. This declares the actual fixture and the future
motion scope. The method must already match its stored word. A possible write
revokes the coordinate generation. No restart is part of the update.

The fault-detection setter takes a nonzero mask of reviewed bits and
requires explicit commissioning. Unknown bits in the raw prior word are
preserved. The following-error threshold and changes to the deviation
detector require RC in live closed loop. A detection mask is configuration.
Actual fault cause remains separate.

## LC57BK communication and persistence

| Command | Operation |
| --- | --- |
| `lc57 settings read stored-address [ADDRESS]` | Read the raw PA_054 word. Source range 1–255. |
| `lc57 settings address NEW BAUD CHECK_DELAY_MS BUDGET_MS software-dip endpoint-vacant route-back triggers-inhibited MASK LEVELS OLD` | Attempt one software-address write at `OLD` and one bounded check at `NEW` after an attributed old-address acknowledgement. Host framing is the same 8N1 tuple for both endpoints. |
| `lc57 settings save effects-qualified triggers-inhibited MASK LEVELS [ADDRESS]` | Explicit FC06 `0x03F0 = 1`. |
| `lc57 settings factory-restore effects-qualified isolated restart-controlled route-back backup TOKEN triggers-inhibited MASK LEVELS [ADDRESS]` | Explicit FC06 `0x03F1 = 1`. `TOKEN` identifies an independent backup and a manual recommissioning plan. |

All three writes require current stationary evidence, independently inhibited
triggers and exclusive bus ownership. Address change requires SW1–SW3 all ON,
an independently known vacant `NEW` endpoint and a manual route back. The
stored word must match `OLD` before the write. Both routes use the currently
configured host baud. The caller budgets the entire exchange and declares
the delay before the check. The checked new-route response and stored word
are retained separately from the write. If the check or acknowledgement
fails, activation may remain unknown. No host UART change, endpoint
selection, save, restart, retry or scan is part of the address operation.
Read `stored-address` separately at an explicitly selected endpoint during
manual reconciliation. PA_049 and serial DIP changes have no setter.

Persistence results retain the old active host tuple, raw prior PA_054 and
the write disposition. Factory restore also retains the backup reference.
`ok` with outcome `acknowledged` means the checked command acknowledgement.
`durability` stays `unverified` and `verified` stays false. Possible save
invalidates configuration evidence for that endpoint. Possible restore revokes
all LC57BK endpoint and coordinate bindings. Restore may change enable,
power-on homing, I/O and communication assumptions. The isolated fixture
and independent safeguards must cover any subsequent restart. The owner never
reapplies enable, auto-home, control words or previous motion.

## LC57BK native homing

| Command | Operation |
| --- | --- |
| `lc57 read home [ADDRESS]` | Read the seven native parameters, including the raw method and low/high position pair. |
| `lc57 home stage METHOD POSITION HIGH_RPM LOW_RPM ACCEL_MS DECEL_MS FACTS [ADDRESS]` | Read policy and prior settings, stage and check readback. |
| `lc57 home ack METHOD POSITION HIGH_RPM LOW_RPM ACCEL_MS DECEL_MS FACTS [ADDRESS]` | Check staging and send `0x20`. Report command acknowledgement. |
| `lc57 home detect METHOD POSITION HIGH_RPM LOW_RPM ACCEL_MS DECEL_MS DETECT_MS FACTS [ADDRESS]` | Require qualified status and observe a fresh Bit3 low-to-high transition after the start acknowledgement. |
| `lc57 position zero [ADDRESS]` | Set the present drive coordinate to zero with fresh stationary evidence. Advance the host coordinate generation. |

`FACTS` is `fixture-qualified triggers-inhibited MASK LEVELS NO_MASK
[origin DIx] [limit DIx] [index]`. Name each method's required terminal.
Use `index` only with a declared RC, closed-loop readback and a qualified
accessible Z signal. The readback must match the declared assignment and
polarity. `MASK` and `LEVELS` describe expected raw input bits. `NO_MASK`
selects the masked terminals expected to be normally open. Fixture
qualification includes the initial zone and motion bounds. See the
[LC57BK method table](reference/13_lichuan_lc57bk_rs485.md#lc57bk-homing-methods).

`POSITION` is a nonnegative native value through `0x7FFFFFFF`. Calibrated
units and negative encodings remain unresolved. The host detection window
uses the smaller of `DETECT_MS`, the read drive timeout and the remaining
operation budget. A first poll uses the requested interval, then the
sequencer spaces subsequent polls across that window. Unqualified status
admits only staging and command acknowledgement.

A possibly executed start revokes the old coordinate generation. A fresh
Bit3 cycle reports zero detection. Methods 6/7/10/11/14/15/18/19 can continue
travelling after detection. Those methods, acknowledged-only starts and
uncertain or incomplete runs retain stop ownership. Use `lc57 stop emergency`
to settle the command obligation. Physical rest and reference establishment
remain separate. `position zero` is a stationary coordinate action and
requires fresh facts before the new generation can be used as a host reference.

## LC57BK stored segments

| Command | Operation |
| --- | --- |
| `lc57 read segment SLOT [ADDRESS]` | Read all seven raw words at `0x2600 + 8*SLOT`. |
| `lc57 segment set SLOT abs\|rel TARGET RPM ACCEL_MS DECEL_MS DELAY_MS SUCCESSOR triggers-inhibited [inputs MASK VALUE] [ADDRESS]` | Read the prior record, stage a seven-word candidate and read it back. |
| `lc57 segment input DI1\|DI2\|DI3\|DI4 trigger\|cmd0\|cmd1\|cmd2 PRIOR triggers-inhibited [inputs MASK VALUE] [ADDRESS]` | Replace one assignment when its prior raw word equals `PRIOR`. Supported new values are 32 and 40?42. |
| `lc57 segment start SLOT MAX_RPM MIN_RAMP_MS ack\|observe triggers-inhibited [inputs MASK VALUE] [ADDRESS]` | Read and validate a stored record, clear control, then start with `0x10 + SLOT`. |
| `lc57 segment speed SLOT pos\|neg DURATION_MS MAX_RPM ack triggers-inhibited [inputs MASK VALUE] [ADDRESS]` | Check the stored RPM, issue `0x30 + SLOT` or `0x50 + SLOT`, then service the original timed `0x40` stop. |

Slots and successors are 0?7. The target is a native nonnegative integer
through `0x7FFFFFFF`, encoded low word first. Stage and input updates require
current stationary evidence and external trigger inhibition throughout the
transaction. The input mask checks raw levels. The prior DI word names the
assignment being replaced, including an unknown raw value. A serial assignment
does not actuate a physical input. The result retains previous values, candidate,
write evidence and readback. A possible settings write invalidates the earlier
configuration declarations. Use `release` after inspecting the retained result.

A stored position start with `observe` requires qualified status and a fresh
Bit2 low-to-high cycle. Its stored delay is for an automatic transition.
Automatic transitions, reserved mode bits and unresolved target signs block
the start. An acknowledged-only or uncertain stored start reserves the axis
until an attributed emergency stop if completion was unobserved. The stop
acknowledgement leaves physical rest unobserved.

Segment speed duration includes admission. Its setup and trigger exchanges
close by the original run expiry. A status read dispatched before expiry may
settle across it before the owner sends the stop. Its ramp source and physical
response to `0x40` remain unqualified. Requests for observed rest are refused
before transmission. After start dispatch use `lc57 stop emergency` to
interrupt a timed run. Local cancellation is refused while the run holds its
stop obligation.

## LC57BK bounded JOG and pause

| Command | Effect |
| --- | --- |
| `lc57 jog native pos\|neg SPEED_WORD ACCEL_MS DECEL_MS DURATION_MS MAX_WORD MIN_RAMP_MS triggers-inhibited [inputs MASK VALUE] [ADDRESS]` | Stage and verify the JOG profile, start in the selected direction and service the timed normal stop. |
| `lc57 jog rpm pos\|neg RPM ACCEL_MS DECEL_MS DURATION_MS MAX_WORD MIN_RAMP_MS WORDS_PER_RPM qualified triggers-inhibited [inputs MASK VALUE] [ADDRESS]` | Use a qualified exact ratio from motor rpm to the native speed word. |
| `lc57 stop normal [address]` | Issue `0x2402=0` for the caller-owned JOG, subject to its retained stop evidence. |
| `lc57 pause [address]` | Issue `0x2402=0x80` for an owned finite position. Retain the position and pause results and the explicit emergency-stop obligation. |

Use the [application API](../examples/probe_cli/ProbeApp.h) for the same
owner-backed routes. The caller supplies qualified stationary evidence and
inhibits physical starts during setup. The owner checks the commissioned raw
input levels when required.

The JOG speed word has an unresolved device unit. The raw route uses the word
directly. The common route requires a caller-qualified ratio and computes one
exact wire-word target before it can stage the profile. It uses the two
explicit millisecond ramp words. The ramp reference speed remains unknown.
Acceleration-unit policies and zero-speed runs are rejected.

Duration includes setup. The start transaction settles by expiry so a missing
reply leaves the stop window available. The owner reserves stop capacity in
advance. It yields
`0x2402=0` at expiry and retains separate dispatch and wire deadlines.
The CLI allows 2.5 seconds after expiry for dispatch, including bus settlement
and bounded recovery, then budgets a separate 0.5 seconds for wire settlement.
It reports late service separately. Only a
stop with zero accepted bytes and no execution uncertainty can continue after
bounded transport recovery. The result distinguishes the setup, trigger and
stop and retains any original failure. A checked stop acknowledgement closes
the stop-command obligation. Physical rest remains unobserved. A deadline or
local cancellation can leave `needs_stop` set. A separate attributed stop
clears the owner's `stop_required` interlock and retains its own operation ID.

Paused position commands retain their prior evidence. The explicit LC
emergency stop remains available. The interaction between pause and the
timed JOG's `0x00` stop is unresolved, so the owner refuses that combination.
Resume, indefinite JOG and live speed updates remain unavailable. For bounded
segment-speed triggers, use `lc57 segment speed`. The qualified speed-reached
bit reports a drive status level.

## API and application boundary

Every motor command calls the same installed common/profile preparation and
sequencing API available to firmware. Parsing adds no private register writes,
conversion formulas or motor semantics. Host utilities call application
services; all bus traffic passes through one owner. The installed core depends
on neither the CLI nor its runtime.

The command inventory drives dispatch and help. Parsing, formatting and
application code are shared; adapters supply terminal I/O, UART/capture,
startup and time. Equivalent Arduino/ESP-IDF builds expose the same operations.
Capabilities distinguish unavailable callbacks, unimplemented features,
unresolved semantics and physical qualification. Detailed help, menu descriptions
and error usage for velocity/home families reflect read, setting and motion callbacks
independently. Human parameter results name unresolved interpretations; numeric
JSON resolution codes remain unchanged. Setter capability booleans reflect
their actual driver/snapshot callbacks; `caps.qualification_routes` reports the
typed qualification routes the same way; delivered setters are not reported in
the unimplemented list.

Each ESS route that sends a frame or changes application state calls an
exported function in [`ProbeApp.h`](../examples/probe_cli/ProbeApp.h)
(standalone 18): for example `enable` calls `submitAction`, `read state`
`submitRead`, `read exception` `submitExceptionRead`, `velocity` `submitVelocity`, `recover` `submitRecovery`,
`communication`/`persistence` `communicationSession`/`persistenceSession`,
`arm`/`disarm` `inputStartSession`, `useaddr` `selectAxis` and `host`
`hostSerialSetting`. The console callback takes the result for console
delivery; an API result is copied by its `copy*` function and is never
reported on the console. Diagnostic and fixture routes (`probe`,
`capture-read`, `experiment-read`, `monitor`, `debug`, `bench`, `stats
reset`, `broadcast`, `load`) and the simple-motion shorthands stay
console-only; the [report](reports/2026-12-09_standalone_18_application_api.md)
records the reason for each.

Input/output use fixed capacities and bounded service work. Reject truncated
input, excess tokens, trailing junk, numeric overflow, unsupported units and
unresolved conversions before writes. Exact numbers retain rational or integer
precision. An `lc57` line accepts 640 bytes including NUL and up to 34 tokens
including `@ID`. Other commands accept 128 bytes and up to 22 tokens.
Each route validates the complete candidate before admission.

## Commands and effects

This table groups implemented routes. `help COMMAND` and the linked operation
guides define complete arguments and prerequisites.

| Commands | Meaning and traffic |
| --- | --- |
| `help`, `version`, `profile list`, `caps` | Local syntax, identity and coverage |
| `config`, `host`, `useaddr`, `wiring` | Host selection/configuration; no drive-setting writes. `wiring` shows and overrides the session [terminal declarations](#terminal-wiring-declarations) and their sources |
| `status`, `health`, `stats`, `drv`, `memory`, `result` | Passive cached diagnostics and retained results |
| `stats reset` | Clear local counters; preserve faults, observations and uncertainty |
| `lc57 probe [address]` | FC03 subdivision read at 0x0010 on the active 9600/19200/38400 8N1 tuple. Reports the raw word and responder confidence. |
| `probe [address]` | Minimal checked model read; no hidden identity/state sweep |
| `read identity\|config\|state [address]` | Explicit non-changing [typed reads](ess_reads.md) |
| `settings`, `subdivision [INTEGER\|options]` | Read actual settings; an explicit integer requests checked subdivision configuration |
| `moveby`, `moveto`, `speed`, `accel`, `decel`, `motion`, `stepsperturn` | Simple finite positioning and host intent; [console guide](console.md) |
| `axis config`, `axis origin`, `prepare` | Pure host coordinates and [target preview](axis_preparation.md) |
| `move relative\|absolute\|angle` | Detailed [finite moves](ess_position.md) with explicit frame/setup/rounding |
| `position limits [set RPM RATE RAMP case NAME\|default]` | Named position limits of the selected axis (wired bench 16, D6), local, [below](#position-limits-wired-bench-16) |
| `velocity read [address]` | One checked native JOG-parameter read; canonical `velocity-read`, no writes or qualification |
| `velocity restore SNAPSHOT_ID\|inspect [address]` | Writes back the three JOG words of an earlier checked `velocity read` (FC10 `0x001D/3`, no start) and reads them back; canonical `velocity-restore`; [velocity guide](ess_velocity.md) |
| `velocity` | [Finite velocity](ess_velocity.md) with explicit duration and stop policy, inside the [velocity limits](#velocity-limits-jog-setter-and-input-velocity-wired-bench-14) |
| `velocity limits [qualify ...\|raise\|reset]`, `velocity jog set SPEED ACCEL DECEL\|inspect` | Velocity limits of the selected axis and the JOG setter (wired bench 14), [below](#velocity-limits-jog-setter-and-input-velocity-wired-bench-14) |
| `home qualification install METHOD SEARCH RETURN RAMP FACT...`, `home qualification revoke`, `velocity qualification install FACT...`, `velocity qualification revoke`, `position-clear qualification install clear-semantics`, `position-clear qualification revoke` | [Named commissioning facts](#qualification-routes), local and on the ordinary image |
| `io qualification install|inspect|revoke ...` | [Exact terminal facts](#terminal-qualification), local; assignment, drive configuration, finite move and segment purposes stay separate |
| `motion-profile start-speed relation RAW_WORD MIN_RPM [ADDRESS BINDING CONFIG SERIAL]` | Install independent minimum-rpm evidence on the selected binding. See [qualification routes](#qualification-routes). |
| `enable`, `motor-release`, `alarm-clear`, `position-clear`, `stop normal\|fast` | Explicit [drive actions](ess_actions.md) |
| `home read [address]` | One checked seven-word native parameter read; canonical `home-read`, no writes or qualification |
| `home auxiliary CHOICE` | Explicit stored auxiliary choice0..11; canonical `home-auxiliary`, prior/echo/readback and independent active qualification |
| `home restore SNAPSHOT_ID\|inspect [address]` | Writes back the six words of an earlier checked `home read` (FC10 `0x0031/6`, raw offset included, no start) and reads them back; canonical `home-restore`; [restoring the homing words](ess_homing.md#restoring-the-homing-words) |
| `home methods`, `home qualification`, `home ...` | Method inventory, passive qualification inspection and qualified [homing](ess_homing.md); home acceptance replies `accepted`, then one terminal `home` line |
| `driver`, `io`, `segment`, `control`, `tuning` | Typed reads/whole-candidate updates; [driver](ess_driver_settings.md), [I/O](ess_io.md), [segments](ess_segments.md), [control](ess_control_settings.md), [tuning](ess_tuning.md) |
| `driver set positive-limit VALUE [negative-limit VALUE] [address]` | Soft-limit pairs, set alone: one FC10 `0x0037/2` or `0x0039/2` and a two-word FC03 readback each, at `0x0019` and `0x0018` known 0 ([paired values](#paired-values-wired-bench-10)) |
| `driver experiment ...` | Removed with the wired bench 13 promotion of the stored targets (`segment position N set target`); every form is refused `unsupported` before TX ([paired values](#paired-values-wired-bench-10)) |
| `motion-profile read\|inspect\|restore\|forget` / `motion-profile start-speed NATIVE` | Retained position-parameter snapshot and explicit restoration |
| `target-pair update ADDRESS EXPECTED TARGET triggers-inhibited` | [Isolated active target](ess_pair_writes.md#active-target-without-a-start) in native pulses. One retained result. Keep the update source ID after release. |
| `target-pair restore ADDRESS SOURCE_ID triggers-inhibited` | Explicit inverse on the same binding after a verified change |
| `target-pair settle ADDRESS SOURCE_ID triggers-inhibited` | Read-only original comparison after fresh checks. Never retries a write. |
| `motion-profile stage ACC DEC RPM TARGET_W0 TARGET_W1 ORDER ADDRESS [model firmware]` | [Candidate staging](ess_position.md#candidate-profile-staging), five words only, no start/save; one retained result slot |
| `communication ...`, `persistence ...` | Explicit [drive communication](ess_communication.md) and [save/restore](ess_persistence.md) workflows |
| `discover ...` | Bounded non-changing [scan](ess_discovery.md); `past-silent` continues past zero-RX addresses on one tuple and ends needing `recover`, `discover restore`, `discover finish` |
| `monitor [off\|INTERVAL_MS COUNT]` | Inspect or enable finite state polling; `off` cancels its local continuation |
| `cancel [ID]`, `release ID`, `recover` | Local cancellation, terminal-result release and explicit host transport recovery |
| `debug [off\|raw\|decoded]`, `capture-read`, `load` | Copied traffic, fixed read-only timing fixture and optional host workload |
| `experiment-read [address]` | D8 experiment: one FC03 read of `0x003B/2` (collision words with unspecified access) through the ordinary owner. Reports raw TX/RX and the words or the exception code; access evidence only. No write, retry or model refresh |
| `read exception 3\|5\|6 [address]` | One documented FC03 exception example from function manual p11, sent once to the given or selected address: `3` reads `0x001C/1` (empty address), `5` reads `0x0020/32` (count above 16), `6` reads `0x0027/1` (write-only). Canonical `read-exception`. The `exception_read` line keeps `operation_id`, `address`, `request`, `documented_code`, `reply` (`exception`, `normal_reply` or `none`), `exception_code`, `documented`, `byte_count`, raw TX/RX and the timing fields. `ok` is true for a classified exception, documented or not, and for a normal reply of the requested size (69 bytes for `0x0020/32`); its register values are not kept. Any other reply, a timeout or an overflow ends `ok` false and needs `recover`. No write, retry or model refresh; the ordinary read policy still refuses these windows |
| `group show\|status\|clear`, `group set ADDR...`, `group wiring ADDR TERMINAL STATE`, `group read state`, `group move relative VALUE UNIT FRAME RPM configured [setup write\|verify] [start staged\|sequential] on-failure leave\|stop normal\|stop fast`, `group stop normal\|fast` | [Drive group](console.md#drive-group) of up to 15 unicast members. Every member is prepared before any write. Staged mode checks every profile before any start; sequential mode stages and starts each member in order. Failure policy is explicit, with independent results and no replay. New members start from the board wiring table; `group wiring` overrides one member's session declaration. One group line is at most 49,152 bytes. |
| `group plan begin [start staged\|sequential] on-failure leave\|stop normal\|stop fast`, `group plan add ADDR relative\|absolute VALUE UNIT FRAME RPM configured [setup write\|verify]`, `group plan show\|clear\|submit` | [Member requests](console.md#different-member-targets). Assembly is inert. Submit requires exactly one current intent per declared member, then uses the same public move API. It consumes the plan only on accepted submission. |
| `group start-speed inspect ADDRESS`, `group start-speed install ADDRESS DECLARATION BINDING CONFIG SERIAL RAW_WORD MIN_RPM` | [Member receipts](#group-start-speed-receipts) for a single current declaration. Both commands are local. |
| `group axis ADDR ...`, `group reference ADDR DECL BIND CFG CFG_READ STATE_READ NATIVE MAX_AGE_US command-coordinate-qualified`, `group reference ADDR revoke` | Host-only member scale, origin and reference operations. Reference installation requires exact current read IDs and stationary observations; it never infers command coordinates from raw feedback. Commands retain the 128-byte/22-token limits. |
| `bench`, `bench on relay1\|relay2\|mosfet1\|mosfet2 HOLD_MS`, `bench off [OUTPUT]`, `bench clear` | Standalone [bench fixture](bench_io.md) only: board outputs wired to drive inputs and one sensed drive output. Local GPIO, no motor traffic, usable during motion. Every on lasts 1..60000 ms; every stop request turns all outputs off first. |
| `broadcast accel 300\|301`, `broadcast start relative`, `broadcast stop normal\|fast` | Bench fixture build only (multi-drive 01). One of five fixed address-0 FC06 frames, then a 200 ms silent window. The `broadcast` result reports `outcome` `sent` and `confirmed` false; any byte in the window is `UNEXPECTED_RX` and needs `recover`. A write or start needs an idle host; a stop passes a move's axis reservation but uses ordinary capacity, so the urgent unicast stop stays available. Each broadcast invalidates every cached drive observation and prepared move. Never resent. |
| `unconfirmed ADDRESS probe`, `unconfirmed ADDRESS baud 115200 stationary route-back`, `unconfirmed ADDRESS save stationary route-back` | Bench fixture build only (owner session 2, 5 December 2026). The route back for a drive whose replies are unreadable at the active tuple. One checked-built unicast frame (model read `0x0000/1`, baud `0x0014` = 0, or save `0x002D` = 66), sent once, then a 200 ms window. Every byte heard is kept as `UNEXPECTED_RX` evidence in `rx_hex` and needs `recover`; nothing parses it. `ok` means the frame left whole and the window closed; `confirmed` is always false. Each frame invalidates cached drive observations like a broadcast. Never resent; a checked read at the intended tuple confirms the result. |

`config` reports host settings; `settings` reads motor configuration and position
parameters and shows next-move intent. Neither implicitly enables the drive.
`release ID` frees result storage; `motor-release` sends a drive action. Local
`cancel`, `monitor off`, `stats reset` and `recover` do not stop a motor.
`recover` replies `busy`, before any traffic, while a serial velocity run may
be moving (its start on the wire, observing or stopping): cancelling it would
leave the drive running with no stop, and the run's own held stop performs the
one recovery it needs (wired bench 18). There is no raw-register write command
or serial segment-start command.

## Simple positioning and coordinates

`moveby VALUE [steps|deg|turn|mm]` and `moveto ...` use one finite application
session. It reads missing checked configuration/profile data and obtains
stationary state before admitting the ordinary move sequence. Speed/ramp
commands and `motion write|stored` retain intent for the next move. Full staging
before start is the default; stored reuse is explicit.

Boot intent is 60 rpm and 100 ms ramps with an explicitly ASSUMED scale of
1000 command increments per motor turn. A first checked stationary read can
establish a RAM-only boot-session zero under the standalone's documented
ASSUMED feedback-to-command convention. It does not home, clear the device
counter or write NVS. `stepsperturn` changes host interpretation only;
`subdivision INTEGER` is the separate typed device-setting workflow.

Simple moves use nearest-command-step quantization with ties to even and at
most half a step of error. Results retain effective native value and rounding
error; zero displacement after rounding yields no motion write. Negative
distances and targets move backwards: on firmware `0x0029` the two's-complement
target and the feedback below zero were verified on the bench. For the post-enable
wait after an enable is transmitted (1 s by default; `version` reports it as
`enable_wait_ms`), simple moves wait and other position, staging, group,
velocity and home requests answer `busy`: firmware `0x0029` echoed and ignored starts sent up to 0.6 s
after enable, and no status bit shows when it is ready. Each address retains its
original wait across selection, group changes and recovery; fresh reads do not
shorten it. The [application wait contract](ess_actions.md#standalone-enable-wait)
defines its lifetime and limits. Detailed
requests default to EXACT and expose explicit rounding/approximation choices.
Angles and travel require the corresponding scale, frame and origin.

Host speed intent accepts 0..3000 rpm and ramp intent accepts 0..2000 ms.
Position admission additionally enforces at most 2000 rpm, 50000 command
increments/s and native ramp times 100..2000 ms. Above about 60000 increments/s
firmware `0x0029` can turn a late `stop normal` into endless creep
([report](reports/2026-11-04_stop_normal_rate_ceiling.md)). A move requires nonzero speed
and actual drive subdivision. `settings` shows the subdivision-dependent speed
ceiling; excess values reject without clamping. Native ramp time is not
physical acceleration. These defaults describe the recorded bench envelope.

Completed moves preserve the fixed origin. Release, counter changes,
unexpected motion and interpretation changes invalidate dependent confidence;
enabled feedback variation alone does not reset the zero. After a move or stop
of ours, a position within one increment of the first stationary sample is
[post-stop settling](ess_position.md#post-stop-settling), not unexpected motion;
this holds for the selected axis and for group members. Uncertain execution
blocks new motion until checked stop/reconciliation. The interrupted result
remains historical evidence after that interlock settles.

`subdivision` reads settings; `subdivision options` lists accepted choices.
An explicit integer requests stopped-state checks, the public setter, readback
and the matching standalone assumed scale/zero. An unchanged value produces
no setting write. A changed scale discards the old motion-profile snapshot;
no automatic movement or nonvolatile save follows.

## Selection, observations and settings

`useaddr 1..247` is idle-only host binding, not a device-address write. Rebinding
invalidates selected-target knowledge and resets terminal wiring declarations
to the board table for a listed address, otherwise to unknown
([terminal wiring declarations](#terminal-wiring-declarations)). `wiring` is
local and changes no assignment or signal level. Queries remain passive during
faults.

[Host serial changes](host_serial.md) require settled queues, continuations,
capture and DE with monitoring off. Failure retains exclusive configuration
ownership until explicit repair; `recover` cannot clear that block. Historical
results retain their original target, tuple and generations. A routine tuple
change does not itself change device coordinates or motor configuration.

Identity, configuration and each state block have separate valid data and
attempt/success evidence. Probe success refreshes responsiveness only.
`status` and `health` generate no traffic. Age expiry defaults to disabled;
generation checks, absent evidence, transaction deadlines and operation-specific
new-event completion checks still apply.

Typed settings validate the complete candidate before writes and retain ACK,
readback, partial progress and uncertain effects separately. Matching stored
readback does not manufacture a missing acknowledgement or establish physical
activation. The soft-limit pairs (wired bench 10) and the stored PT targets
(wired bench 13, signed since wired bench 21) have typed pair setters; no guarded pair
setter remains. I/O `none` means documented
function zero; unconnected wiring never implicitly disables an input, limit or
stop. Settings do not invent torque/current modes or external triggers.

`motion-profile restore` reserves the axis until checked readback matches the
snapshot. Failed/uncertain restoration retains `restore_unsettled`, blocking
competing writes, rebinding, forget and another restore. Explicit transport
repair, configuration/state reads and `motion-profile read` can reconcile the
stored values. An uncertain write also requires stationary evidence obtained
after delivery. Original write bytes, deadline and uncertainty remain intact.

Communication, persistence and discovery use exclusive application sessions.
Planning/inspection are passive; writes are explicit. Save ACK, live readback
and restart survival are different evidence. A communication or persistence
begin needs the operator's stated facts (`communication qualification install
FIELD VALUE stationary effects route-back [dip-off]`, `persistence
qualification install KIND stationary effects route-back backup TOKEN
[complete-backup]`, each with `inspect` and `revoke`; replies
`communication-qualification-*` and `persistence-qualification-*`, local, no
bus traffic): one exact request, bound to the selected target, binding,
configuration and host generations, 60 s, consumed by one begin; without it the
begin is refused `unavailable` before TX. Factory restore facts are refused
`recommissioning_unavailable`, also at `persistence begin factory-restore`
(reply `reason`); `caps` lists only `save` under `persistence_operations` and
names that refusal in `persistence_refused_operations`. Each begin
consumes the statement even on refusal. The persistence
statement names the snapshot's endpoint. `persistence node record`
and `persistence node restore WORD SOURCE dip-observed` (reply
`persistence-node`) record the `0x0013` word of a checked snapshot and
write exactly that word back while a fresh identity read shows the DIP address.

Discovery retains findings and restores the host selection before
ordinary work resumes. A fault requires explicit recovery or restoration
and does not restart the scan.

### Persistence witness

The optional [standalone SAVE witness](ess_persistence.md#standalone-save-witness)
uses four explicit actions on the same commissioning lease. Each line
shows the arguments in order. All numbers are decimal.

```text
persistence baseline ADDRESS SNAPSHOT stored SOURCE US SPEED ACCEL DECEL BOOT
persistence marker ADDRESS SAVE SPEED BOOT
persistence restart ADDRESS SAVE MARKER power-cycle SOURCE US BOOT
persistence restore ADDRESS SAVE MARKER no-restart SOURCE US BOOT
```

Use the top-level `boot_id`, snapshot configuration operation ID, SAVE
operation ID and confirmed marker operation ID from this controller.
`SOURCE` identifies an independent stored-value or power observation.
`US` is its completion time on the same continuous microsecond clock.
The two power alternatives exclude each other. Neither performs a restart.
Keep `restart_performed` false. Read the actual observation under
`context.restart_observed`, `restart_us` and `restart_source`.

In `bench_probe.py`, use the `persistence` subcommand with the same
arguments. [The host helper](../scripts/bench_persistence.py) sends
one explicit request and polls only `inspect` while pending. It stops
at the request deadline or 100 inspections, spaced by up to 50 ms.
Keep the raw replies and the independent source record. A timeout
leaves the owner state to be inspected before any further work.

The reply's `witness` is null without a witness. Otherwise retain
`phase`, `error`, boot, binding, serial and configuration generations,
snapshot and SAVE IDs, `baseline_source`, `baseline_us`, `stored`,
`prior_id`, `prior_us`, `prior`, `marker`, `observation_source`,
`observed_us`, `power_cycle`, `after_id`, `after_us`, `after` and
`restore`. The two write objects use the parameter-write format with
target, operation and snapshot IDs, FC10 and FC03 evidence. Compare
`verification_attempts` to `context.verification_count`. The first
counts started captures including failures. The second counts
accepted comparisons. The parser checks the read windows, timestamps,
echoes, generation changes, marker, inverse, matching and verified
masks. For a witness baseline and each VERIFY, require one operation ID
across identity, five configuration windows and final state, in that
time order. The provenance array lists configuration first. A second
comparison needs a higher ID and cannot start before the first ends.
Only a fresh post-cycle comparison can set `verified_fields`.
An `endpoint_changed` failure retains the lease and any earlier
comparison. It blocks finish. Copy the completed witness before a new
session. An ordinary SAVE after finish can use separate cached source
IDs. Historical host-only marker observations stay outside this record.

### Terminal wiring declarations

The standalone application keeps one declaration per terminal (X0-X3, Y0-Y1)
of the selected axis and of each group member: unknown, unconnected or
connected. An optional board table (`ApplicationOptions::fixtureWiring`, example header
`examples/common/FixtureWiring.h`) lists up to four addresses with their
connected inputs and outputs; other terminals of a listed address are
unconnected. It is validated once at startup, stored apart from the session
declarations and never written afterwards. Its state is one of:

| `fixture` | Boot, `useaddr` and new group members | Source |
| --- | --- | --- |
| `absent` | No table supplied: selected axis unconnected at boot, unknown after `useaddr` and for new members | `default` |
| `applied` | Listed addresses take the board declaration; unlisted addresses keep the `absent` defaults. An empty table is valid | `board` or `default` |
| `invalid` | Every terminal of every address is unknown | `invalid_table` |

With an invalid table, routes that read a declaration refuse: I/O writes, I/O
facts, home methods that need inputs and the passive settings paths. Probe,
reads, `status`, `bench`, stop and `wiring` stay available, and motor control
still starts. Move admission reads no declaration in any table state.

`wiring TERMINAL STATE` and `group wiring ADDR TERMINAL STATE` change only the
session declaration and set source `host` on every accepted change, also a
change back to the board value. A request equal to the current value is a
no-op: the source and dependent evidence stay. A selected-axis change bumps the
configuration generation, clears I/O facts and expires prepared work, cached
state and the boot origin. A member change clears that member's I/O facts and
expires its cached state. The table applied at startup is part of the initial
state and does not cost the `moveto` boot zero. `useaddr` to another address
and back reapplies the board table; host overrides do not carry over. Members
that stay in a new `group set` keep their session declaration and source. A
host override to unconnected over a board-connected terminal is accepted and
recorded as `host`. A declaration sends no bus traffic and changes no drive
assignment; unconnected never disables a function and connected observes no
level.

The `wiring` reply keeps `inputs` and `outputs` (0 unknown, 1 unconnected,
2 connected) and adds:

| Key | Content |
| --- | --- |
| `sources` | Six names, X0-X3 then Y0-Y1: `default`, `board`, `host` or `invalid_table` |
| `board` | `{"inputs":[4 codes],"outputs":[2 codes]}` with 1 or 2, or `null` when the table is absent, invalid or has no entry for this address |
| `fixture` | `absent`, `applied` or `invalid` |
| `fixture_error` | Only when invalid: `count_over_capacity`, `entries_missing`, `address_out_of_range`, `input_mask_out_of_range`, `output_mask_out_of_range` or `duplicate_address` |

Group member views (`group show`, `group clear`, `group wiring` and plan
replies, not `group status`) add `input_sources`, `output_sources` and `board`
with the same values. Programmatic callers use `declareWiring` and
`copyWiring` for the selected axis, `declareGroupWiring` and `inspectGroup`
for members. Both copies return the same sources and board declaration;
`copyWiring` also returns the table state and validation error.

## Admission, stop and retained outcomes

One owner serializes UART transactions. Same-axis conflicts reject before
writes; sequences release bus time while waiting without releasing their axis
reservation. Contexts advance through operation-specific `next...`/`advance...`
APIs using supplied events/time. Admission respects operation deadlines and
any required service cadence.

Stop uses reserved urgent admission, invalidates superseded ordinary work and
waits for the in-flight frame/direction boundary to settle. Preserve both the
interrupted operation and stop outcomes. Requested deceleration and device
queue policy must be supported; bus failure cannot guarantee physical stopping.
Stop interrupts simple preparation only after urgent admission succeeds.

An action needs a checked reply from its address since the last selection
change or restart, or it is refused `unavailable` before TX. D21 (owner,
14 December 2026): a stop is exempt when its address is configured: the
selected axis, a `group set` member or an address listed in the applied board
table. Any other address still needs the checked reply. Such a stop is never
replayed; its own checked polls or a later checked read decide its outcome.

A transport fault can defer an ordinary stop. A stop that has not been transmitted is
accepted with an operation ID, starts or joins one bounded recovery and is sent once
after `RECOVERED`. Its deadline is fixed at admission and includes a recovery
allowance. If recovery fails or expires, the stop ends with
`execution=not_transmitted` and an explicit outcome, with no retry. A transmitted
stop whose reply is lost stays `execution=unknown` and only a new explicit stop sends
again. Nothing else resumes after recovery. Discovery and commissioning ownership and
host configuration blocks still refuse with their existing results. Discovery
may accept a stop only for its known original target, after restoring the tuple.
A restoration interlock ends that accepted stop without TX. A bus fault after
a stop ACK ends observation promptly with the ACK and unobserved completion retained.

Action and velocity records include optional `stop_recovery` when their stop used
recovery. It contains `operation_id`, `pending`, copied `result` and nullable
`before_attempt`. The result has the recovery ID, outcome, reason and fixed times;
the attempt retains request/target identity, deadline, raw RX and zero-TX evidence.
These copies survive a later recovery. An action that ends while recovery is still
pending remains an application `result=pending`; it cannot be released or reused
until the complete result is delivered. These are additive protocol-3 fields.

`stop fast` can escalate a running `stop normal`: the old stop's unsent write and later
polls end, and both results stay retained. `recover` releases a delivered terminal
recovery result; an undelivered one still returns `results_full`.

Cancellation ends unsent work and local waiting. An in-flight frame settles naturally.
An advanced `move` that holds an established coordinate reference needs an idle axis,
so run `monitor off` first; it is rejected before TX otherwise.

`cancel` of an ordinary probe, move, velocity, home, action, setting or typed read and `monitor off` do
not interlock the bus. Uncertain transmitted effects stay retained. It does not reverse
a write or erase evidence.
No timeout, startup, recovery, discovery or polling path automatically replays
motor commands. ACK is distinct from observed completion; old completion flags
cannot satisfy a new operation.

`version` still reports `outstanding_capacity: 10` for protocol 3, followed by
`enable_wait_ms`, the running post-enable wait (1000 unless the image was built
with `MOTORCONTROLRS_ENABLE_WAIT_MS`; `null` from a host that declares none). Nine ordinary
correlations coexist with four reserved stop correlations and two group-stop
correlations. A group stop sends one
urgent stop per member from its own pool (one stop and one escalation per member).
The owner's urgent quota covers this pool and four ordinary stop records,
so neither starves the other. `drv` adds `stop_evidence_overwritten` and
`automatic_recovery_operation_id`. An automatic recovery has no command correlation and
emits no report; `result ID` inspects it until the next recovery replaces it.

Ordinary stop acceptance, pending and terminal JSON include immutable
`replaced_operation_id` and `stop_escalation`. Zero means no replaced result.
Primary stop storage has two slots; two further slots admit only fast escalation
of retained same-address normal stops. At most one active/undelivered escalation
per address is allowed. Within each pool, reuse the oldest delivered confirmed
stop, then a free slot, then the oldest delivered failed stop. Never infer host
replacement from address or slot order when these explicit fields are present.
The Python host validates the exact terminal result and storage pool before
retiring that handle. Its terminal evidence stays in the run log. Older images
that omit both fields retain the strict two-stop/explicit-release workflow;
one missing field or changed metadata is a protocol error. Stop/group reserves
do not consume the ordinary result or local-query allowance.

`motor-release after-stop ID mechanics-permit-release triggers-inhibited` supplies
two explicit fixture facts for an exact retained failed transmitted stop on the
selected axis. It calls the same admission as `submitReleaseAfterStop`.
Missing/extra tokens reject. RELEASED does not clear motion uncertainty; enable
and alarm clear remain blocked until checked stop reconciles it. See the
[action API and limits](ess_actions.md#programmatic-stop-and-explicit-release).

`result ID` is non-consuming. Explicit correlated/API and failed/uncertain
results remain retained until released. Delivered successful human-command
results can be recycled on the next bus command only after terminal output
leaves both queues. Simple session IDs own their read/move/setting children;
child IDs expose full retained evidence. Historical failure retention alone
does not reserve the motor after checked stop/reconciliation.

Human action/motion terminals are concise; JSON inspection retains diagnostic
detail. `debug raw|decoded` copies owner traffic without consuming protocol
bytes or blocking transactions under output pressure. Dropped observations
are counted. Debug mode uses the same production operation path. Formatting
the copied traffic shares the service loop: on 16 November 2026, `debug raw`
widened the three-drive group start spread from 16.8 to 19.8 ms staged and from
41.0 to 50.6 ms sequential ([report](reports/2026-11-16_unattended_bench_tests.md#group-start-spread-and-raw-traffic-copying)).
Timing measurements must record whether copying was on.

The decoder refuses the `read exception` windows like any other read outside
the policy (`UNSUPPORTED`, or `INVALID_CONFIG` for `0x0020/32`) and publishes
`decoded` null. In `debug decoded`, an ESS TX whose bytes are exactly one
example frame, and the RX correlated with it, also carry
`exception_example` (`empty_address`, `read_count` or `write_only`). Raw
bytes are kept; other lines have no such key.

Known limits, open in the [backlog](backlog.md) (11 December 2026
[report](reports/2026-12-11_debug_drops.md)): a host that floods commands
(eight in flight) still overruns the 16-record capture, counted as `missed`;
pace the host and release results. The copied output lengthens the owner pass
(about 0.3 ms at a matched rate), and no owner-gap or stop-latency limit is
defined for debug output during motion.

## ESS completion routes and remaining plans

Stages 02, 03, 04, 05 and 07 are implemented, together with stage 08's shared
homing qualification path, stage 09's methods 1, 2 and 17, and stage 10's
origin methods 3–6 and 19–22, and stage 11's origin/positive-limit methods
7–10 and 23–26. Stage 12 adds negative-limit-assisted11–14 and27–30;
help and coverage distinguish all thirty-one implemented methods from the
unresolved collision methods. Standalone 05 added method 18 (positive limit);
all28 switch choices are implemented in software;
none of these support lists imply physical qualification.

| Stage | Command | Ordinary application path |
| --- | --- | --- |
| 02 | `velocity read` | `submitVelocityParameterRead` -> shared typed read owner |
| 03 | `home read` | `submitHomingParameterRead` -> shared typed read owner |
| 04 | `motion-profile start-speed <native>` | `submitPositionStartSpeed` -> bounded prior-read/settings update |
| 05 | `home auxiliary <0..11>` | `submitHomingAuxiliary` -> bounded prior-read/settings update |
| 07 | `position interrupt <original-id>` | `submitPositionInterrupt` -> exact retained native stored-profile start-or-interrupt |
| 08-12 | Existing `home <method> ... zero\|OFFSET` | Public `submitHome` -> current owner, using qualification from the [console route](#qualification-routes) or API |

These initial new read/setting routes use the selected axis. They do not accept
an address that would silently acquire the selected axis's configuration
generation. Explicit idle binding remains the way to select another target.
Invalid/extra tokens and invalid candidates reject before traffic. Parameter
reads are explicit transfers, whereas `copyReadResult`, `copySettingsResult`,
`copyHomeResult` and retained `result` inspection are passive. The setters
validate admission, reserve the axis/result, obtain prior evidence and execute
the existing setting engine within one unchanged deadline. Read failure emits
no write. Results expose read versus update phase and preserve prior/echo/readback.

The application header exposes the implemented wrappers and terminal-only
`releaseOperation`; anonymous `Host` callbacks alone do not provide a callable
firmware API. Programmatic records retain ownership independently of the console
and are never recycled as delivered human-command successes. Both frontends
and host parsers use the same operations and outcome semantics.
Generalizing the current `programmaticMove` ownership flag must preserve exact
kind checks in `moveProgress`/`releaseMove` and all new copy functions; another
operation family's ID cannot be accepted as a move/read/setting/home result.

The application interrupt route uses the restricted
[native core contract](ess_position.md#native-stored-profile-interruption),
with no changed target or silent staging. It accepts that a drive finishing
before TX may execute a new stored start; ACK does not certify an interruption
or arrival. Preserve original/replacement/stop result IDs and reserved stop
capacity. No observed move or wrapped-coordinate replacement is implied.
Programmatic `copyMoveResult` returns the exact MoveContext and original/
replacement relation metadata; both IDs and the separate stop result remain
inspectable. The relation describes host ownership, not physical interruption.

Only `position interrupt <original-id>` is accepted; zero, malformed IDs, extra
tokens and unsupported original/setup/coordinate states reject before TX.
RUNNING clear in a current checked `read state` motion sample taken after the
original's start ACK rejects before TX as `original_stopped`. This is not
proven arrival, and no speed word is required. The original observer's polls
do not decide.
Protocol 3 reports accepted command `position-interrupt`. Its terminal `move`
and retained `result` carry `position_interrupt:true`, `stored` qualification,
`relation` IDs, trigger/failure evidence and `completion:not_observed`.
Even confirmed `acknowledged` has `ok:false`, no known endpoint/displacement,
no observed running/arrival and no borrowed old position baseline. Pending
results retain the discriminator and relation. The interrupted original retains
its own setup/trigger/observation evidence. In a correlated JSON session related results require explicit
release after both operations settle; ACK and release do not clear possible
motion. `caps` exposes the stored subset separately from unavailable new-target
replacement and observed completion. Human help states these same limits.

In human mode a delivered pair is recycled like other successes, once a later checked stop
has settled the motion and the original's only failure is being superseded by an
acknowledged replacement. Any other failure or uncertainty keeps both.

## Qualification routes

`home`, `velocity` and `position-clear` need commissioning facts that no read can
supply. Each fact is stated by name through a typed console route on the ordinary
image, or through the same application install API. There is no all-true switch,
inferred fixture or hidden test backend, and every route is local: no bus traffic.
Missing facts leave the operation refused with `qualification_required`.

| Route | Facts | Stated fact |
| --- | --- | --- |
| `home qualification install METHOD SEARCH RETURN RAMP` | `mechanics` | Method trajectory, direction and travel suit this installation |
| | `rates`, `ramp` | The exact native search/return and ramp words |
| | `zero-offset` | Qualifies zero offset. Required on every install, even with `offset`. The home request selects the actual value. |
| | `auxiliary` | The stored choice is active. Method 35 admits 7 with zero or 6 with `offset`. Moving methods admit 0–11. All choices except 7 require order 0 even at zero offset. |
| | `inputs` | Terminal assignments and levels suit this method |
| | `index` | Internal Z is usable; required only by methods 1-14, 33, 34, refused elsewhere |
| | `reference` | The homing coordinate maps to command coordinates. Required to publish a reference. |
| | `offset` | Qualifies the measured encoding and end coordinate. Requires a known word order in `read config`. Needed for a stored or requested nonzero offset and for method 35 with auxiliary 6. Nonzero requests require order 0. |
| | `soft-limits` | Optional for every implemented method with `reference`. Only a published reference from method 35 or a moving method with auxiliary 7 can qualify the [enable route](#limit-inputs-and-soft-limits-wired-bench-11). |
| `velocity qualification install` | `rpm`, `ramp`, `inputs` | Native signed rpm, the stored ramp words, serial inputs permit motion |
| | `negative` | Optional: two's-complement negative speed. Without it negative speeds are refused |
| | `ramp-time` | Optional: each ramp word is the ms from standstill to the commanded speed (camera, 16 December 2026). Needed by `velocity ... accel` ([acceleration ramp](ess_velocity.md#acceleration-ramp)) |
| `position-clear qualification install` | `clear-semantics` | The zero-only clear's effect is understood for this axis |

Replies use the command names `home-qualification-install`,
`home-qualification-revoke` and their `velocity-` and `position-clear-` equivalents,
with `result` `done` on success. A refusal is named:

| `result` | Added field | Meaning |
| --- | --- | --- |
| `missing_fact`, `unknown_fact`, `duplicate_fact`, `fact_not_applicable` | `fact` | The offending fact, or `unprintable` for an unsafe token |
| `reads_required` | `read_first` | Run this command first: `read config`, `read state`, `home read`, `velocity read` or `motion-profile read` |
| `stored_auxiliary_differs` | | Stored choice outside 0–11, or method 35 without choice 7 or qualified choice 6. Home never writes the auxiliary. After a separate change, read again. |
| `stated_offset_required` | | A stored nonzero offset needs the `offset` fact, so that each home states the offset it stages instead of silently erasing it (replaced `stored_offset_nonzero` in wired bench 10) |
| `stored_ramp_out_of_range`, `stored_word_differs` | | The velocity ramp words exceed 2000, or the start-speed word differs from the fresh profile read |
| `drive_not_ready` | `read_first` | Fresh state shows an alarm, motion or release |
| `unknown_state_bits` | `read_first` | Fresh state has motion or input status bits this profile does not decode |
| `release_input_active`, `stop_input_active` | `read_first`, `terminal` | A release (function 4) or stop (5, 6) input is active; clear it and read state again |
| `limit_input_active` | `read_first`, `terminal` | A limit the method does not use is active (method 35 does not move and accepts it) |
| `trigger_input_active` | `read_first`, `terminal` | A motion trigger input (functions 7-13) is active |
| `trigger_input_wired` | `terminal` | A motion trigger input is not stated `unconnected`; nothing may drive it during a home. Reassign it or state the wiring |
| `word_order_unsupported` | | The stored order is unknown. The `offset` fact and every auxiliary except 7 require a known order. Order 1 is known but cannot be used for a nonzero offset or a choice other than 7. |
| `input_polarity_unknown` | | The stored input polarity has bits outside X0-X3. A re-read returns the same value |
| `axis_conflict`, `busy` | | Unresolved motion needs a checked stop, or work is still running; `alarm-clear` is admitted against the historical conflict only on the selected axis, only when an uncertain finite move is among the conflict's causes (a failed stop alone is not), with fresh reads after the conflict began showing alarm 5, motion word 28 (RUNNING, ALARM, RELEASED, no other bit), speed 0 and the same position in two consecutive feedback samples (wired bench 15, 16 G1; narrowed after wired bench 20 F1) |

`read_first` appears only when a fresh read could change the answer. Any other
refusal from the core check stays `qualification_rejected`.

Stated facts have no age: a setting or configuration change, a contradictory read,
a rebind or a revoke removes them. Live checks are unchanged: fresh checked
configuration, state and parameter reads are still required at each admission, and
own home staging consumes the home qualification, so another home needs `read state`,
`home read` and a new install. Stored home method, rates and ramp may differ from the
candidate, because staging writes them. Revoking cancels unsent home work
and never stops the motor.

`position-clear qualification` is passive inspection. Its canonical reply is
`position-clear-qualification`, with `present`, `valid`, `target`, `address`,
`generation`, `configuration_generation` and `semantics_qualified`. Validity
describes the retained exact binding, not current standstill. Recovery invalidates
the fact; reads cannot reinstall it. Revocation also cancels unsent clears.

Ordinary moves report `reference_not_ready` when a known reference is not ready
for consumption, including monitoring ownership. Stop monitoring and refresh the
reference. Home reports `operating_limit` if either
`native_rate_word * checked_subdivision / 60` exceeds the application's nominal
50,000 increments/s ceiling.
Both are admission refusals with unchanged output IDs and no traffic.

`motion-profile start-speed relation RAW_WORD MIN_RPM [ADDRESS BINDING CONFIG SERIAL]`
calls `installPositionStartSpeedRelation` after a fresh six-word profile read.
Supply the ordinary `0x0020` word (0..3000) and an independently established
minimum (1..3000 rpm). The short form uses the current selection. The
[selected-drive runner](bench_scenarios.md#selected-position-evidence)
supplies all four optional values together. They are the address and the
nonzero `binding_generation`, `configuration_generation` and
`serial_generation` from the checked profile. A mismatch refuses with
`binding_changed` before installation. No bus frame is sent.

The successful `motion-profile-start-speed-relation` reply includes
`bus_traffic: false`, those four binding fields, `raw_word`, `minimum_rpm`,
`qualified_us` and `maximum_age_us`. The controller timestamps installation.
Keep the measurement source and time in the host record. Profile views expose
`start_speed_relation_required` and `start_speed_relation_valid` separately.
`relation_qualified_us` reports the usable install time, otherwise zero.
An untouched drive may use startup policy with both flags false. Reselecting
loses the install. A caller requiring evidence must check that same receipt
even if the drive has never been revoked. A serial change clears the
install. Fresh state or a matching install cannot extend an older
profile's dispatch deadline.

A selected move refused at admission identifies the requested `address`,
`operation_id: 0` and the failed check. For a missing or expired relation,
`result` is `unavailable`, `purpose` is `motion`, `reason` is
`start_speed_relation` and `read_first` is `motion-profile read`.
Reading alone cannot qualify the word. A lower requested rpm gives
`start_speed_above_request` and `read_first: none`. Stop, limit, reference,
busy and stale-read checks retain their own refusals. An accepted move
carries no prior reason. See [revocation and deadlines](ess_position.md#native-position-start-speed-setting).

Home qualification keeps its [documented lifecycle](ess_homing.md#planned-auxiliary-setting-and-switch-method-integration-not-implemented).
Extend `home methods` and retained result presentation only alongside actual method
implementations. `home qualification` inspects the future slot without installing
facts or renewing age. Programmatic `submitHome`/`copyHomeResult` and console home use
the same owner route. Protocol3 retains independent fixture/live ages, logical
inputs and copied revocation; a settled final-zero reply cannot override a
revoked admission. Methods1–14/17–30/33–35 are the implemented subset. Switch methods require the
method-specific checked input binding and caller qualification;1–14 require Z,
17–30 do not. `caps` and `home methods` advertise the same thirty-one choices.

### Group start-speed receipts

The Python client accepts `group-start-speed-inspect` and
`group-start-speed-install` with decimal `host_args` in console order.
For example, `console.command("group-start-speed-inspect", host_args=("4",))`
returns the facts for drive 4. Both replies carry `address` and
`bus_traffic: false`. There is no operation ID or drive transaction.
Refusals include `result` and `reason` without a receipt. A stale
declaration gives `declaration_changed`. A changed target, configuration
or serial generation gives `binding_changed`.

| Receipt fields | Check |
| --- | --- |
| `target`, `declaration`, `binding_generation`, `configuration_generation`, `serial_generation` | Exact current member. Target ID equals its address. Never copy to another selection or declaration |
| `current`, `identity_known`, `raw_model`, `raw_version`, `raw_active_node`, `raw_dip` | Compare checked identity to the expected drive |
| `config_known`, `config`, `input_functions` | Eleven raw configuration fields and X0–X3 in order |
| `profile_known`, `profile_fresh`, `profile_observed_us`, `profile_words`, `raw_word` | Compare all six words. The first is the raw start-speed word |
| `start_speed_relation_required`, `start_speed_relation_valid` | Also in `group show`. An older record without the valid flag cannot prove installation |
| `minimum_rpm`, `qualified_us`, `now_us`, `maximum_age_us` | No install gives zero minimum. Expiry keeps the original values for diagnosis. Revocation clears them |

An install requires a raw word of 0–3000 and a minimum of 1–3000 rpm.
The [owner](console.md#group-start-speed-evidence) checks both again
against member evidence. Every finite age limit is exclusive. A zero
limit disables time expiry only. An admitted move can subsequently fail
with `failed_address` and `failed_check`. Retain each member's stage,
start and stop results. Older records can omit `failed_check`.
At submission a stale member generation in a saved plan gives
`unavailable`, the affected address and `member_binding` before TX.

## Terminal qualification

These protocol-3 additions call the public I/O qualification APIs. They send no
drive traffic and do not change terminal wiring declarations or settings.
`caps.qualification_routes.io` reports whether the callback is available.

```text
io qualification install [member] ADDRESS xN FUNCTION POLARITY PURPOSE MAPPING [triggers-inhibited] [protection-removal]
io qualification install ADDRESS yN FUNCTION POLARITY CUSTOM assign MAPPING LOAD LEVELS
io qualification inspect [member] ADDRESS TERMINAL PURPOSE
io qualification revoke [member] ADDRESS TERMINAL PURPOSE
```

`ADDRESS` is required. Without `member`, it must name the selected axis. With
`member`, it names a declared group member and accepts only input `finite-move`
facts. The two contexts have independent generations and do not share facts.
Inputs are X0-X3; outputs are Y0-Y1. `FUNCTION` is a decimal input code0-17 or
output code0-5/9-10. `POLARITY` and `CUSTOM` are single bits0/1, not register masks.
Output11 and unsupported output codes reject before admission.

| Token | Values and meaning |
| --- | --- |
| `PURPOSE` | `assign`, `configure`, `finite-move`, `segment`; install each purpose separately |
| `MAPPING` | `unknown`, `before`, `after`: independently established status location relative to inversion; also `recorded` (below) |
| `triggers-inhibited` | External triggering remains inhibited during the operation; an inactive sample alone does not establish this |
| `protection-removal` | Removal or polarity change of a connected protection assignment; allowed only for `assign` |
| `LOAD` | `none`, `indicator`, `control`: the declared attached output load |
| `LEVELS` | `inactive`, `active`, `either`: output levels the load permits at every intermediate write |

The install path captures the exact checked settings/state baseline and passes
the stated facts and candidate to `installIoQualification`. `unknown` mapping
does not authorize a polarity interpretation, with one exception (wired bench
05): a polarity change on a terminal whose previous and final function are both
0, connected or not. Its level has no drive effect; a connected terminal still
needs the record and a confirmed FC06 reply. For outputs (wired bench 06),
`unknown` admits a polarity change only for a load stated with `either` levels.

`recorded` takes the mapping from the application records
`RECORDED_INPUT_MAPPINGS` and `RECORDED_OUTPUT_MAPPINGS`
(`examples/probe_cli/IoStatusRecord.h`). Each holds one entry for model
`0x4EEA`, firmware `0x0029`: `after` on X0-X3, measured on drives 1, 2 and 4
([wired bench 05](reports/2026-11-19_wired_bench_05_status_mapping_input_timing.md)),
and `after` on Y0, measured on drive 4
([wired bench 06](reports/2026-11-19_wired_bench_06_outputs.md)). Y1 is not
recorded, so `recorded` on Y1 is refused with `mapping_not_recorded`. The record applies only when the target (the
selected axis, or the member's own join identity) has a fresh checked
`read identity` of that exact target and binding whose model and firmware match
an entry, as the control-settings model gate requires. Refusals, local and
without traffic:

| `result` | When | `read_first` |
| --- | --- | --- |
| `mapping_not_recorded` | `recorded` without a fresh identity of this target and binding (none, another address, or `useaddr`/`recover` since) | `read identity` |
| `mapping_not_recorded` | `recorded` with a fresh identity of a model or firmware no entry names | none |
| `mapping_contradicts_record` | an explicit `before`/`after` that differs from an applicable record | none |

`unknown` stays allowed with a record. The programmatic API is
`copyRecordedInputMapping(address, terminal, mapping, member)` and
`copyRecordedOutputMapping(address, terminal, mapping, member)`;
`installIoQualification` refuses a stated mapping that contradicts an
applicable record. The inspected record shows the resolved mapping. Missing evidence names the needed
read. No command supplies omitted facts or qualifies motion from assignment intent.
Setting writes remain explicit `io set` or `driver set` operations. Accepted
changes invalidate dependent facts; neither reads nor local recovery reinstall them.

Canonical reply names are `io-qualification-install`, `io-qualification-inspect`
and `io-qualification-revoke`. Install/revoke use the local `done`/refusal schema
above, with no operation ID. Inspection adds `present`, `valid`, `member`, the
target/configuration binding, settings/state operation IDs, wiring, previous and
candidate words, raw reported levels, observation and qualification times, and
the exact supplied facts. `bus_traffic` is false. Inspection does not refresh age.
Programmatic callers set the qualification age. The console uses the configured
observation age bound; later reads do not renew that supplied-fact age. Live
evidence keeps its separate age check.

The host uses these canonical command names with `host_args` containing exactly
the tokens after install/inspect/revoke. It checks the same128-byte/22-token bounds
and rejects unknown, duplicate, extra and inapplicable tokens before serial output.

### Settings input facts

Added by [wired bench 03](reports/2026-11-18_wired_bench_03_connected_setters.md).
Settings routes take one of two input policies on the selected axis. The passive
one: every input function 0, or at most 3 on an `UNCONNECTED` terminal, and no
input active. Otherwise four current records of one purpose, installed with
`io qualification install ADDRESS xN F P PURPOSE MAPPING` with `F`/`P` equal to
the current assignment, and no assigned limit, stop or control input (functions
2-13) active in the latest `read state`.

| Route | Purpose |
| --- | --- |
| `motion-profile start-speed`, `home auxiliary`, `motion-profile stage` | `configure` |
| `driver set` (every DRIVE field; subdivision alone also passive) | `configure` |
| `tuning filters set input-filter` in `MEASURED_INPUT_FILTERS` (wired bench 05), `tuning filters set deviation-threshold` 1..4000 | `configure` |
| `segment position\|speed\|start N set` | `segment` |
| `control set lock-delay`, `io set` | no change: no input condition, or `assign` facts per terminal (`io set` names its cause below) |

A refusal that the input facts decide is an admission refusal with
`result` `qualification_required`, `operation_id` 0 and no frame (not even the
single settings' prior read). It adds:

| Field | Values |
| --- | --- |
| `reason` | `input_facts_required`: a terminal has no record of the purpose (none installed, revoked, another purpose, or cleared by a write, a changed function in `read config`, a `wiring` change, `useaddr` or `recover`); `input_facts_stale`: a record no longer matches current reads, binding, configuration or its stated age; `input_active`: an assigned function 2-13 reads active |
| `purpose` | `configure` or `segment`: the records this route needs |
| `read_first` | `read config` (then install the records), or `read state` (the live level, or a state read the records need) |
| `terminal` | `x0`..`x3`: the first terminal that decided it |

A `driver set`, `control set`, `tuning ... set`, `segment ... set` or `io set`
without a current comparison read (none yet, another drive, or a drive change
since the read: a read showing other values, or another write) keeps `result`
`invalid` and adds `reason` `settings_stale`, `purpose` `configure` and the group's read in `read_first`:
`driver read`, `control read`, `io read`, `segment position|speed|start read`
or `tuning filters|current-loop|la|collision read`. No frame is sent. Run the
read, check the values and send the write again. The programmatic API returns
INVALID with `msg` `settings_stale` and the same `copySettingsRefusal` fields.

Other refusals keep their result code and add none of these fields. On the
passive path (no board table) a refusal names a reason only when some record of
the purpose exists. The single settings check the same policy again after their
admitted prior read: a failure ends the result with outcome `update_not_admitted`,
the prior FC03 only, no FC06, and `reason` in the terminal line (the three above,
`binding_changed`, `prerequisites_expired` or `update_refused` for a core
refusal; `detail` keeps the core error). The programmatic API returns the same
admission: detail `QUALIFICATION_REQUIRED`, `msg` the reason, and
`copySettingsRefusal` for `read_first`, `purpose` and `terminal`. Every accepted
write clears the records, so a restoration needs fresh reads and four new
records. The harness helper `bench_probe.install_input_facts` reads `read config`
and `read state`, copies each function and polarity and adds only the facts the
caller names per terminal.

`io set` (wired bench 02 W05) keeps `result` `invalid` when a terminal change
lacks matching `assign` facts, and adds `purpose` `assign` and `terminal`
(`x0`..`x3`, `y0`, `y1`, the first such terminal) with:

| `reason` | Cause | `read_first` |
| --- | --- | --- |
| `wiring_unknown` | The terminal's wiring is not declared | `wiring` |
| `assign_facts_required` | No `assign` record for the terminal | `io read` (then `read state` and install) |
| `assign_facts_stale` | The record no longer matches the latest reads, binding or its age | `io read` |
| `assign_facts_differ` | A current record states other function, polarity or custom values | `io qualification install` |

A core refusal on the content of matching records (for example an active
control input) stays `invalid` without these fields. `submitDriverSettings`
keeps detail `INVALID`, with `msg` and `copySettingsRefusal` naming the cause.

### Stop and release inputs (wired bench 07)

Every motion admission (`move relative|absolute|angle`, the selected-axis
stage, `group move`, `velocity` and `home`) is refused before any frame while
the latest checked input status, read through the terminal's move-purpose I/O
record (default polarity needs none), shows an assigned release (4), stop (5)
or emergency stop (6) input active. `enable` is refused while an assigned
release input reads active: on firmware `0x0029` an acknowledged enable left
the drive released for as long as the input was active (caps
`external_enable_precedence` is `release_input`). Stops are never refused by
an input. The refusal is `unavailable` with:

| Field | Values |
| --- | --- |
| `reason` | `stop_input_active`, `release_input_active`; `input_state_stale` (a 4-6 input is assigned, or the command is `velocity`, and no fresh checked input status exists); `input_mapping_unknown` (an assigned 4-6 input is inverted and its record states no mapping) |
| `purpose` | `motion` |
| `read_first` | `read state`, or `io qualification install` for an unknown mapping |
| `terminal` | `x0`..`x3` for the deciding terminal; absent for `input_state_stale` |

A `group move` refusal also carries the deciding member's `address`. The API
returns the same refusal through `copySettingsRefusal`. An input asserted after
the last read cannot be excluded by the host. With a 4-6 input assigned, move
and velocity observations also read `0x0008`. A move whose report shows that
input active and then a stopped drive ends `reply_error` with `detail` 24
(`STOP_INPUT`); a move stopped without arrival in two consecutive reports after
running, without that input seen, ends with `detail` 25 (`STOPPED_SHORT`). Both
are failures, never a completion, and stop polling at once instead of at the
deadline. A velocity run with that input seen before its timed stop fails
`detail` 26 (`STOP_INPUT`), or `detail` 27 (`STOPPED_EARLY`) when it stopped
without the input seen; the timed stop keeps its schedule. Move and velocity
results add `stop_inputs` (`mask`, `active_low`, `observed`, `raw_inputs`, and
`stopped_polls` or `stopped_early`) and `stop_input_evidence` (velocity also
`stopped_evidence`). A sequential `group move` sends no later start once a
started member reported its stop/release input active.

Two more named refusals (standalone 18 G2) use the same fields. A move,
`velocity` or `home` inside the post-enable wait after an accepted enable or alarm
clear (HW-15) is `busy` with `reason` `enable_settling`, `purpose` `motion`,
`read_first` `none`: wait and send it again. A `group move` in that wait stays
`busy` without a reason. `position-clear` to an address other than the selected
axis is `unavailable` with `reason` `not_selected`, `purpose` `action` and
`read_first` `useaddr`. Its readiness refusals stay unnamed.

### Input-started motion (wired bench 08)

```text
arm position x0|x1|x2|x3 relative|absolute-by STEPS RPM [group] [poll-ms 20..500] [window-ms 100..30000]
arm position xN absolute TARGET RPM [poll-ms ...] [window-ms ...]
arm segment x0|x1|x2|x3 relative RECORD [pin3|pt2-deadman] [group] [poll-ms 20..500] [window-ms 100..30000]
arm trigger ID mosfet1|mosfet2 WIDTH_MS
arm inspect ID
arm velocity xN [poll-ms ..] [window-ms ..]
arm pv xN RECORD pin3|pv2-deadman|pv-pt-mix [group] [poll-ms ..] [window-ms ..]
arm home xN
disarm ID
```

`arm home x3` returns `home_staging_prompt_12` before TX. No function 11
edge is armed. The input observer's HOMED flag records a stationary sample
and cannot publish a reference. See [H10](reports/2026-12-21_ess_04.md#h10-and-ownership).

Each call answers one synchronous reply: `command` `arm-position`,
`arm-trigger`, `arm-inspect`, `arm-home`, `arm-segment`, `arm-velocity`, `arm-pv` or
`disarm`; `result` `accepted` (arm, trigger), `done` (inspect, disarm) or the
refusal; `reason` names a refusal (for example `function_not_7`,
`position_mode_mismatch`, `triggers_inhibited_required`, `output_active`,
`width_out_of_range`, `relay_output`, `already_triggered`, `operation_pending`,
`home_staging_prompt_12`) and `refused_address` the deciding drive. `session`
is the current session, unchanged by a refusal: `phase`
(`staging`, `armed`, `triggering`, `observing`, `done`), `source` (state, output,
width, GPIO-write `on_us`/`off_us`, `evidence` `controller_gpio_write`),
`isolation` (decision, row, address, reason and one row per participant with
its `io` and `state` words, read starts and ages), `capacity` (debug and `aux1`
overwrites, stop-service delay) and `members` with the staged words, expected
displacement or endpoint, stop ID and result, assignment and the core
`result` (effect, outcome, execution, completion, further, missing witnesses,
first-change bracket, position change against the expectation, sample counts
and spacing). Malformed, duplicate or extra tokens answer `invalid_arguments`
before the application. `caps` reports `input_start`, the kinds, modes,
trigger outputs and the width, poll, window, post-release and read-age bounds.
`wiring` adds `bench_outputs` and `bench_output_map`. The API, console and
harness call one route; see [input-started motion](ess_input_start.md).

Keep the owner minimum of 20 ms. Wired bench 09 A3 and A3n on drive 4
observed 3/3 starts at 10 ms, 5/10 at 9 ms and 3/10 at 8 ms. These
trials give no guaranteed threshold. PT selector levels must be stable
5 ms before and after the trigger. The fixture uses 60 ms setup and
50 ms extra hold. `capacity.aux1_overwrites` counts `aux1` edges recorded since
arming that the 32-edge ring no longer retains, not the ring's own wrap-around
count. A member result reaches completion only at a reported standstill
(RUNNING clear and speed word 0). At an absolute target already held,
a speed indication alone cannot prove a start. A clean negative result
requires samples through the post-release window. The elapsed time on
the host cannot fill a gap in observations.

### PT records (wired bench 13)

Added by [wired bench 13](reports/2026-11-19_wired_bench_13_pt_segments.md)
(19 November 2026, model `0x4EEA`, firmware `0x0029`).

`arm segment xN relative RECORD` arms the stored PT record `RECORD` on the
selected axis, or with `group` on every declared member (one record for all:
one shared selector state). `xN` is the PT trigger terminal. It sends no frame:
every check uses cached reads, and a refusal leaves the session, the outputs
and the latest operation unchanged. `RECORD` outside 1..16, a missing form or
a malformed option answers `invalid_arguments`, as does a second layout token
or a PV layout (`pv2-deadman`, `pv-pt-mix`). The layout is `pin3` (default:
the other three terminals hold PIN0-PIN2, records 1-8) or `pt2-deadman`
(wired bench 21: X1 = 14 and X2 = 15, records 1-4, and X3 = 5 with input
polarity 1, a dead-man stop held inactive by `mosfet2`). Refusal reasons, each
from one check, with `refused_address` the deciding drive:

| Reason | Check |
| --- | --- |
| `record_unreachable` | Records 9-16 (they need PIN3; three selectors and a trigger give records 1-8, function manual p22-23); records 5-16 with `pt2-deadman` (two selectors) |
| `pt_absolute_unresolved` | `absolute` form: with `0x0050` = 1 records ran as displacements (P2) |
| `function_not_12` | The trigger terminal does not hold 12 |
| `selector_layout` | `pin3`: the other three terminals do not hold 14, 15 and 16 once each (PIN3, 17, absent). `pt2-deadman`: X1/X2 are not 14/15, or X3 is not 5 with polarity 1 |
| `terminal_not_connected` | A terminal is not declared connected |
| `selector_polarity` | A selector terminal has input polarity 1 |
| `position_mode_unknown`, `position_mode_mismatch` | No fresh DRIVE read of `0x0050`, or it is not 0 |
| `state_stale`, `alarm`, `released`, `moving` | Fresh state, no alarm, not released, stopped |
| `triggers_inhibited_required` | No current FINITE_MOVE record with `triggers-inhibited` on the trigger or on a selector |
| `input_active` | The trigger input reads active |
| `pin_levels` | The fresh input status does not show the record's PIN bits |
| `record_stale` | No fresh checked read of that record (`segment position N read [ADDRESS]`; a group member uses its own per-member read) |
| `word_order_unqualified` | `0x0019` is not known 0 |
| `record_speed_zero` | The record's speed is 0 |
| `record_rate_ceiling` | The speed exceeds the position speed limit min(2000, 3,000,000 / subdivision) rpm; storage still admits 0..3000 |
| `endpoint_outside_limits` | The endpoint (position plus target) leaves ±`0x0FFFFFFF` or the axis native limits |
| `soft_limit_state_unknown`, `soft_limit_endpoint` | Soft limits not known disabled, or (selected axis) bound with the endpoint outside them |

Stop, release and limit inputs refuse with the motion reasons above
(`stop_input_active`, `limit_input_active`, ...). The `pt2-deadman` stop is
judged through its FINITE_MOVE record's mapping (`input_mapping_unknown`
without one); with `mosfet2` off it reads active and the arm refuses
`stop_input_active`. The other shared refusals
(`not_selected`, `not_a_member`, `configuration_stale`, `reserved`,
`enable_settling`, ...) are as for `arm position`.

`arm trigger ID mosfet1 WIDTH_MS` for a PT session also requires, in each
member's row `M`, function 12 and its polarity, the selectors unchanged,
the armed PIN levels in the trigger's own state read and the armed record
read still the latest (otherwise L4, for example `PIN levels differ from the
armed record` or `record read witness ended`). Outputs already on are
admitted for a PT trigger only when none is the trigger's and no participant
holds a start function 7-13 on a terminal they drive; otherwise L4 `an output
is on at a terminal with a start function` (or `the trigger output is already
on`). A function 7 trigger still refuses any output already on. A member
whose stop input (release, stop or emergency stop, after polarity) reads active
in the trigger's own state read refuses L4 `member stop input active`.

Each member row of the session view adds `record`, `record_operation_id` (the
record read the arm used), `record_target` (decoded at order 0),
`record_words` (speed, acceleration, deceleration and the two target words in
register order) and `selector_terminals` (the terminals of PIN0, PIN1 and
PIN2); they are 0 for a function 7 session. `expected_displacement` is the
target; `expected_endpoint` is the baseline position plus the target. Every
member `result` (both kinds) adds `last_request_us` and `last_reply_us`, the
request start and reply end of the latest consumed sample, from which
`position_change` is taken (core `InputStartResult::lastRequestUs` and
`lastReplyEndUs`); a host path guard compares the position with its expected
path at that bracket. Every member `result` (all kinds) also adds
`stop_input_observed` and `stop_input_us`: a stop input of the arm's stop
check read active in a sample requested at or after the ON, and that sample's
request start (core `InputStartResult::stopInputObserved`). It is evidence
only: a dead-man lapse during a PT run ends `attributed` with completion
`finite_stopped` and `position_matches` false. `caps` adds `segment_arm`
`pt_records_1_8_three_selectors` and `pt_layouts` `["pin3","pt2-deadman"]`
beside `segment_pulse_writes` and `segment_pulse_claim` (below).

### Velocity limits, JOG setter and input velocity (wired bench 14)

Added by [wired bench 14](reports/2026-11-19_wired_bench_14_velocity_jog_pv.md)
(19 November 2026, model `0x4EEA`, firmware `0x0029`).

```text
velocity limits
velocity limits qualify RPM ACCEL DECEL SUBDIVISION DURATION_MS normal|fast
velocity limits raise
velocity limits reset
velocity jog set SPEED ACCEL DECEL
velocity jog inspect
arm velocity xN [poll-ms 20..500] [window-ms 100..30000]
arm pv xN RECORD pin3|pv2-deadman|pv-pt-mix [group] [poll-ms ..] [window-ms ..]
```

The C++ `velocityLimits` route accepts null for inspection or one of
the four named commands. An unknown kind returns `invalid_request`
without sending traffic or consuming a valid qualification.

`velocity limits` answers `velocity-limits` with `result` `done` or the
refusal, `request` (`show`, `qualify`, `raise`, `reset`), `reason`,
`bus_traffic` false, `source` (`legacy`, `cell`, `raised`), `max_rpm`,
`max_duration_ms`, `subdivision` (checked `0x0011`, 0 when unknown),
`max_rate` (increments/s at that subdivision), `poll_ms`, `stop_budget_ms`
(5500 normal, 4500 direct, each including one recovery since wired bench 18),
`legacy` `{max_rpm 60, max_duration_ms 1000}`, `cell_armed`, `raised`,
`consumed_operation_id`, `promoted_count` and, while armed, `cell` (`rpm`,
`acceleration`, `deceleration`, `subdivision`, `duration_ms`, `stop`, `rate`).
Without a call the legacy envelope applies: |rpm| <= 60 and 1..1000 ms.
`qualify` names one exact serial run; it refuses `invalid_cell` (outside
|rpm| 1..3000, ramp words 0..2000, subdivision 400..51200, 1..12000 ms),
`inside_legacy_limits`, `configuration_stale`, `subdivision_mismatch` (the cell
must name the checked `0x0011`), `cell_armed` (one at a time) and
`raise_active`. The run that matches it is admitted once and consumes it; a
refusal before any frame keeps it. `raise` admits the promoted table
(`no_promoted_cells` while it is empty) and its interpolation rule (velocity
guide; a standalone entry admits only its exact duration); it refuses
`cell_armed` and `cell_run_active` (the cell's run has not ended). Raised
limits apply to serial runs only. `reset`, `useaddr`, `recover`, a host tuple
change and a restart return to the legacy envelope.

`velocity` parses durations 1..12000 ms. A run outside the active limits
refuses `invalid` with `reason` `outside_velocity_limits`, `purpose`
`velocity_limits`, `read_first` `velocity limits` and no frame. With a speed,
JOG or PV input (8-10, 13) on a connected terminal it also needs a current
FINITE_MOVE record with `triggers-inhibited` (`qualification_required`,
`reason` `triggers_inhibited_required`) and the input inactive (`unavailable`,
`input_active`, purpose `motion`). FINITE_MOVE records now accept 8-10 and 13;
serial moves still refuse those functions.

`velocity jog set` answers `velocity-jog` with the restore session schema,
`kind` `velocity_jog_set` and the written `words`; `snapshot_id` is the checked
`velocity read` it relied on. It sends one FC10 `0x001D/3` and one FC03
readback, never a start. Refusals: `unavailable` with `reason`
`velocity_read_required` (no checked velocity read of this binding),
`input_active` or `input_state_stale` (an input 8-10); `invalid` for speed 0 or
a ramp word above 2000, or with `reason` `outside_velocity_limits` when |speed|
exceeds the input velocity limit (60 rpm, also while raised);
`qualification_required` without CONFIGURE `triggers-inhibited` records for
inputs 8-10. A refused write carries `reason` and `read_first`.

`arm velocity xN` (functions 8, 9, 10) and `arm pv xN RECORD LAYOUT`
(function 13) answer `arm-velocity` and `arm-pv` with the input-start session.
`arm velocity` is selected axis only (`group` is `invalid_arguments`; the
`inputStartSession` API refuses a group velocity request `unsupported`,
`velocity_group_unsupported`, because the JOG words have no per-member read).
`arm pv ... group` arms every declared member on one record, as the group PT
arm: each member needs its own `driver read ADDRESS` and
`segment speed N read ADDRESS` and member FINITE_MOVE records; a refusal names
the member in `refused_address` (`group_not_declared`, `not_a_member`,
`member_not_current` beside the reasons below). Neither writes: the JOG
words come from a fresh `velocity read`, a PV record from a fresh
`segment speed N read [ADDRESS]`. Refusal reasons beside the shared ones:
`function_not_8_9_10`, `function_not_13`, `selector_layout`,
`selector_polarity`, `pv_trigger_mode_unknown`, `record_unreachable`,
`pin_levels`, `velocity_read_stale`, `record_stale`,
`speed_zero`,
`ramp_out_of_range`, `outside_velocity_limits` (above 60 rpm, also while
raised), `pv_edge_needs_deadman` (`0x0051` = 1 outside the `pv2-deadman`
layout: an edge-started run ends only with a stop), `pv_pt_mix_needs_edge_mode`
(`pv-pt-mix` with `0x0051` = 0; p29), `stop_input_active`,
`soft_limit_state_unknown`. `pv-pt-mix` is therefore refused in both modes
until the route owns an edge run's end without a dead-man. The trigger admits outputs already on (PIN
selectors, a held dead-man) under the PT rules. Members add `layout`,
`selector_count`, `stored_rpm` and `expected_direction` (9 gives +1, 10 gives
-1, 8 and 13 the sign of the stored speed); `staged_words` are the checked
`0x001D/3` words (velocity) and `record_words` the record's speed and ramps
(PV). `caps` adds `velocity_limits` (route, source, envelope, legacy values,
`cell_max_duration_ms`, promoted count), `jog_setter`, `pv_layouts`,
`negative_pv_speed` `twos_complement` (wired bench 21 PV4), `input_start_kinds`
`["position","segment","velocity","pv"]` and functions `[7,8,9,10,12,13]`;
`external_jog` left `velocity_unsupported`.

### Position limits (wired bench 16)

Added by [wired bench 16](reports/2026-11-19_wired_bench_16_alarms_and_failures.md)
(19 November 2026). The explicit, named opt-in of D6 for finite moves:

```text
position limits
position limits set RPM RATE RAMP case NAME
position limits default
```

The reply `position-limits` has `result` `done` or the refusal, `request`
(`show`, `set`, `default`), `reason`, `bus_traffic` false, `source`
(`default`, `installed`), `case` (empty for the defaults), `address`,
`max_rpm`, `max_rate`, `min_ramp` (the active limits), `subdivision` (checked
`0x0011`, 0 when unknown), `maximum_position_rpm` (the active ceiling there),
`default_maximum_position_rpm`, `install_binding`, `install_configuration`
(0 for the defaults) and `defaults` `{max_rpm 2000, max_rate 50000, min_ramp
100}`. `set` refuses `invalid` with `outside_wire_ranges` (rpm outside
1..3000, rate outside 1..2,560,000, ramp above 2000) or `invalid_case` (not
1..15 characters of `a-z0-9_-` starting with a letter or digit), and
`unavailable` with `target_unknown`; a refusal keeps the previous install.
Malformed grammar (missing `case`, a 16-character name, extra tokens) is
`invalid_arguments`. API: `installPositionLimits`, `inspectPositionLimits`,
`revokePositionLimits`; operation inventory `host_routes` `position-limits`.

The install binds the selected target, binding, configuration and host serial
generations and ends with `recover`, `useaddr`, a configuration change, a host
tuple change, `default` and a restart. Selected-axis moves and staging use it;
interrupts keep their original's limits; group, input-started and home moves
keep the defaults. Every `move` terminal adds `position_limits` `{source, case,
max_rpm, max_rate, min_ramp}` (the limits it was admitted with); `settings`
reports `maximum_position_rpm` for the active limits plus
`default_maximum_position_rpm` and `position_limits` `{source, case, max_rpm,
max_rate, min_ramp}`.

### Control and tuning candidates (wired bench 15)

Added by [wired bench 15](reports/2026-11-19_wired_bench_15_control_tuning.md)
(19 November 2026, model `0x4EEA`, firmware `0x0029`).

```text
control set FIELD INTEGER [address]
tuning GROUP set FIELD INTEGER [address]
tuning candidates
tuning candidates check control|filters|current-loop|la|collision FIELD INTEGER [address]
tuning candidates threshold 4001..65535
tuning candidates reset
```

`control set` and `tuning GROUP set` admit one field per request (`help` says so; the parser still
reads several pairs and the application refuses them). The value
must match the field's candidate row (the
[control](ess_control_settings.md#admitted-candidates-wired-bench-15) and
[tuning](ess_tuning.md#admitted-candidates-wired-bench-15) guides) or, as the
D7 exact restore, equal the same field of the pinned read: the first complete
checked read of that group on that drive in this host serial session. Anything
else refuses `invalid` before any frame. Two application limits apply to the
exact restore too: a deviation threshold above 4000 needs the D6 call
(`threshold_needs_call`), and the algorithm word is written back only as 3
(`algorithm_refused`). A tuning refusal on connected inputs
without CONFIGURE records stays `qualification_required`). The console passes a
tuning word outside its documented range to the application as given, so a
pinned out-of-range word (collision 0/0) can be written back; the application
and the core refuse every other one. Control and tuning update terminals add
`exact_restore_source` (the pinned read's operation ID, 0 when the update was
not a restore) and `listed_current` (a listed current row).

`tuning candidates` answers `tuning-candidates` with `result` `done` or the
refusal, `request` (`show`, `check`, `threshold`, `reset`), `bus_traffic`
false, `address` (selected axis), `threshold_active`, `threshold_value` and
`threshold_ordinary_max` 4000. `threshold VALUE` is the D6 call for
`0x010A`: it names one value 4001..65535 for the selected address, binding and
host serial generation; only that value is then admitted above 4000.
`useaddr`, `recover`, a host tuple change, `reset` and a restart drop it.
`check` runs the ordinary admission of one field after the caller's fresh
reads and facts, prepares nothing for the bus and sends no frame; it adds
`checked_address` (the drive checked; `address` stays the selected axis),
`group`, `field`, `value`, `admitted`, `rule` (`row`, `listed_current`,
`exact_restore`, `none`), `reason` (`algorithm_refused`,
`encoder_change_refused`, `current_ceiling_unresolved`, `current_not_listed`,
`outside_candidates`, `threshold_needs_call`, `pin_required`,
`one_field_per_request`, `admission_refused` when the row admits but the core
refuses), `pin_known`, `pin_operation_id`, `pin_word`, `core_status`,
`core_detail` and the row's `effect`. Wired bench 15 runs a check of the
baseline word before every listed change (the restore proof). Encoder
resolution admits only the exact restore: 2000 made drive 4 hunt (T12).

### Paired values (wired bench 10)

Added by [wired bench 10](reports/2026-11-19_wired_bench_10_paired_value_encodings.md)
(19 November 2026, model `0x4EEA`, firmware `0x0029`).

```text
driver set positive-limit VALUE [negative-limit VALUE] [address]
home METHOD SEARCH RETURN RAMP zero|OFFSET [address]
```

- `driver set positive-limit|negative-limit` takes a signed decimal native
  value within ±`0x0FFFFFFF` and admits no other DRIVE field in the same
  candidate. The prior DRIVE read must show `0x0019` known 0 (else
  `unsupported`, order 1 is unmeasured) and `0x0018` known 0. Each limit is one
  FC10 of two words and one two-word FC03 readback
  ([soft-limit pairs](ess_driver_settings.md#soft-limit-pairs)). Enabling the
  limits (`soft-limit 1`) is the wired bench 11 enable route below.
- The driver result adds `pair_words`, rows
  `[field, previous0, previous1, requested0, requested1, readback0, readback1]`.
  A DRIVE read observation adds `limits_decoded`, `positive_limit` and
  `negative_limit`, with `signed_limits` `measured_order_0` and `native_scale`
  `position_increments` when decoded (order 0), otherwise `unresolved`.
- `home ... OFFSET` is a signed decimal native offset, nonzero, within
  ±`0x0FFFFFFF`; zero is stated as `zero`. A nonzero offset needs the `offset`
  qualification fact and `0x0019` known 0, otherwise `unresolved`. Method 35
  admits it with stored auxiliary 6 only; since wired bench 12 a moving method
  admits every stored auxiliary choice 0-11 (zero or stated offset)
  ([nonzero home offset](ess_homing.md#nonzero-home-offset),
  [auxiliary with switch methods](ess_homing.md#auxiliary-choices-and-offsets-with-moving-methods)).
  The home result adds `offset`, `expected_position`, `expected_known` (false
  for auxiliary 3-5 and 9-11: the observed end coordinate is published),
  `end_known`, `end_position` and `prerequisites.offset_qualified`/`offset_order`.
  `home methods` reports `offset` `zero_or_measured_encoding`, `auxiliary` 7
  (the 1.0.0 integer: method 35, zero offset), `auxiliary_choices` `[0..11]`
  and `auxiliary_method_35` `[7,6]`.
- `home qualification install` requires `zero-offset` even when `offset`
  is supplied. Every implemented method accepts `offset` and can also state
  `soft-limits` with `reference`.
- `caps` reports `limit_pair_writes` true, `limit_pair_word_order` 0 and
  `home_offset` `order_0_method_35_auxiliary_6_moving_any_auxiliary`.
  The legacy `unresolved` list still includes `nonzero_home_offset`.
  Use the specific field and the order and auxiliary rules above. Since
  wired bench 13 it reports `segment_pulse_writes` true, `segment_pulse_claim`
  `order_0_non_negative` and `segment_arm` `pt_records_1_8_three_selectors`.
  Since wired bench 21 `segment_pulse_claim` is `order_0_signed` and
  `negative_segment_speed_encoding` is `start_speed_unresolved`; a negative
  stored target or PV speed is no longer refused.
- `driver experiment` (command `driver-experiment`), the wired bench 10
  stored-target experiment route of `MOTORCONTROLRS_WB10_EXPERIMENT` images,
  was removed when wired bench 13 promoted the stored targets
  ([experiment windows](ess_pair_writes.md#experiment-windows-removed)). Every
  image refuses each form `unsupported` before TX. Stored targets use
  `segment position N set target VALUE` ([segments](ess_segments.md)): the
  target alone, one FC10 and a two-word FC03, -`0x0FFFFFFF`..`0x0FFFFFFF`
  (two's complement, wired bench 21) at `0x0019` known 0; outside that range
  `invalid`, order 1 `unsupported`, combined `invalid`.

### Limit inputs and soft limits (wired bench 11)

Added by [wired bench 11](reports/2026-11-19_wired_bench_11_limits.md) (19 November 2026, model `0x4EEA`,
firmware `0x0029`).

```text
home qualification install METHOD SEARCH RETURN RAMP mechanics rates ramp zero-offset auxiliary inputs [index] reference [offset] soft-limits
driver set soft-limit 1|0 [address]
```

- Every implemented method accepts `soft-limits` with `reference`. Omitting
  `reference` returns `missing_fact` naming `reference`. The owner retains
  the fact only after a published reference from method 35 or a moving
  method with auxiliary 7 ([wired bench 12 H13](reports/2026-11-19_wired_bench_12_switch_homing.md)).
- `driver set soft-limit 1` (the enable route) derives its prerequisites from
  that home's published reference (same binding and generation), a checked
  `driver read` of both pairs after the home decoded at order 0, and the
  identity `0x4EEA`/`0x0029`; otherwise the core refuses it. After the readback of
  1 the host axis soft limits are installed (`axis config` reports
  `soft_limits_known` true and `soft_limits` [negative, positive]); never before.
  `driver set soft-limit 0` stays admitted in every state
  ([enable route and state](ess_driver_settings.md#soft-limit-enable-route-and-state-wired-bench-11)).
- New motion refusal reasons (`purpose` `motion`, result `unavailable`):
  `limit_input_active` (an assigned limit input reads active; both directions;
  `terminal` named), `soft_limit_state_unknown`, `soft_limit_endpoint` (an
  endpoint outside the bound host limits) and `soft_limits_enabled` (a home while
  bound); `read_first` `read state` or `read config`.
- Move results add `limit_inputs` `{mask, active_low, observed}` and
  `limit_input_evidence`; details `LIMIT_INPUT` (26) and `SOFT_LIMIT` (27).
  Velocity results add the same object; details `LIMIT_INPUT` (28) and
  `SOFT_LIMIT` (29), with the timed stop still sent once. The witness mask holds
  only limit terminals declared connected.
- `caps` adds `soft_limit_enable` `home_35_or_switch_auxiliary_7_soft_limits_fact`
  (wired bench 12; `home_35_soft_limits_fact` before) and `limit_input_starts` `refused`.
  The legacy `switch` label also covers moving index methods 33 and 34
  with auxiliary 7 after reference publication.

## Verification and qualification

Native console/application tests cover help parity, strict parsing, direct API
equivalence, zero-traffic rejection, provenance, retained results, pressure,
stop/cancel and commissioning isolation. Adapter tests exercise shared code
against SDK fakes; firmware builds check platform boundaries. See
[verification](verification.md) for required checks.

[Named Python scenarios](bench_scenarios.md) use strict correlation and bounded
evidence. The default regression reads only; motion/settings/persistence require
explicit selection. Each result identifies firmware, target, settings and
fixture; it cannot qualify every callable route. The
[release scope](releases/1.2.0.md), [coverage inventory](ess_api_cli_coverage.md)
and original vendor PDFs retain remaining limits.

FieldCore integration uses its own device module and existing owner; it does
not embed this CLI or reuse measurement requests as motor commands. See the
[integration handoff](fieldcore_handoff.md).
