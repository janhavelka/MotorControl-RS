# Input-started motion (ESS)

Wired bench 08, 19 November 2026. This guide is the contract of the route that
lets a drive input start motion the host staged: arm a host observation
session, pulse one owned bench output once, observe and attribute the result,
disarm. Wired bench 08 delivered it as software; wired bench 09
([prompt](archive/prompts/ess_wired_bench/09_input_and_serial_starts.md)) ran it on the
bench: see [measured on the bench](#measured-on-the-bench-wired-bench-09).
Wired bench 13 added stored PT records started by function 12: see
[PT records](#pt-records-function-12-wired-bench-13).

## What is delivered

| Part | Where | State |
| --- | --- | --- |
| Attribution core | `include/MotorControlRS/profiles/ess_rs/InputStart.h` | Implemented: effects DISPLACEMENT, ENDPOINT, HOME_COMPLETION, VELOCITY_RUN; `InputStartResult::lastRequestUs`/`lastReplyEndUs` bracket the latest sample (wired bench 13) |
| Application route | `examples/probe_cli/InputStartApp.h`, `InputStartRoute.h`; the `inputStartSession` export in `ProbeApp.h`, which the console and harness call | Function 7 (position start) and function 12 (PT record, relative only) on the selected axis or every declared group member |
| Console | `arm`, `disarm` (protocol 3) | The delivered interface for every function above |
| Harness | `scripts/bench_probe.py` `arm-position`, `arm-segment`, `arm-trigger`, `arm-inspect`, `disarm`; `scripts/bench_scenarios.py --scenario input-start`, `pt-segments` | Reply validators; scenarios on run folders |
| Speed input and JOG (8, 9, 10) | `arm velocity xN` | Stored JOG words from a fresh `velocity read`, speed within the input velocity limit; the level lasts the trigger width (wired bench 14) |
| PV records (13) | `arm pv xN RECORD pin3\|pv2-deadman\|pv-pt-mix [group]` | A named selector layout, a fresh `segment speed N read [ADDRESS]` and `0x0051` per drive; level mode ends with the trigger, edge mode only with a stop (wired bench 14); `group` on every declared member (F5) |
| Home (11) staging | `arm home` | Refused before any traffic with `unsupported` |

The core is framework-independent: no clock, I/O or heap. It yields only the
existing non-changing seven-word sample read (FC03 `0x0006/7`: alarm, motion,
inputs, outputs, position pair, speed) and consumes caller-noted source edges
and samples. It never yields a write, a retrigger or a retry.

## Manual facts and their status

| Claim | Source (physical page) | Status |
| --- | --- | --- |
| Function 7: "when a valid level signal is given ... completes the action according to the given motion parameters" | Function manual p17 | documented (level wording) |
| Functions 7, 11, 12 "the edge is valid"; 13 level | p27 | documented (edge wording); contradicts p17's level wording. The route depends on neither. Measured (wired bench 09): a 2000 ms held assertion started one move in each mode and nothing after the release; this fits an edge-started drive and a level drive that rearms only after release, and is no general verdict. Function 12 (wired bench 13): a 2000 ms held trigger started one run |
| `0x0050` 0 relative, 1 absolute "when using IO to control positioning motion"; `0x0051` PV trigger level/edge | p75 | documented. The staged target words mean a displacement or an endpoint only through `0x0050`, not through the serial start bit. Contradicted for PT records on `0x4EEA`/`0x0029` within a power cycle (wired bench 13 P2): with `0x0050` = 1 they ran as displacements |
| X input pulse | Hardware manual p9 | Prose says >10 ms, drawing ≥10 ms. Drive 4, filter 2, A3 measured 0/3 at 5 ms and 3/3 at 10 ms. [A3n](reports/2026-12-15_existing_bench_leftovers.md) measured 0/10 at 6 and 7 ms, 3/10 at 8 ms and 5/10 at 9 ms. No guaranteed threshold. |
| Interrupt fixed length (function 7 during motion) | p29 | documented; not used by this route |

The owner refuses 19 ms and admits 20 ms through the width check.
For PT the selector must be stable for 5 ms on each side of the trigger
(function p. 23). The fixture waits 60 ms before checking the selection
and requires 50 ms of remaining selector hold beyond the entire trigger
pulse. Neither margin changes the 20 ms trigger minimum.

## Starting away from a limit

- **L5b.** A held X1 or X2 refuses the position arm in either direction
  (`limit_input_active`). If the relay comes on after arm, a function 7
  trigger refuses the second ON (`output_already_on`). No selector
  exception applies. L2/L3 observed travel that was already underway.
- **S5.** The state after S4 has HOMED and motion bit 5 or 6 set.
  No held relay is required. Function 7 requires known disabled soft
  limits even if a serial move could use bound limits. Separately,
  `prepareInputStart` rejects a stationary flagged baseline with
  `NOT_STATIONARY`. A flag first sampled after preparation ends the
  observer with `DRIVE_FAULT`. The trigger checks the pre-edge sample
  before ON. Neither refusal measures the drive's response to a start.

Keep both protections. A failed ON may already have produced an edge.
Require confirmed OFF, fresh drive observations and an independent stop
when needed. See [stage 05](reports/2026-12-26_ess_05.md).

## Arm

`arm position xN relative STEPS RPM [group] [poll-ms 20..500] [window-ms 100..30000]`,
`arm position xN absolute TARGET RPM ...` (selected axis only) and
`arm position xN absolute-by STEPS RPM [group] ...` (each armed drive's target
is its fresh position plus `STEPS`; a sum outside signed 64 bits refuses
`target_out_of_range` before any frame). The console builds one `MoveRequest` per
member, the type `submitGroupMoves` takes. Firmware calls the same route through
`inputStartSession` (standalone 18) with an `InputStartCommand`; the console
is one caller of it. The older `armInputStart` declarations were never defined
and were removed on 2026-11-28 (period A complexity review).

Before any frame, for the selected axis or every declared group member:

- a checked configuration of the current generation with function 7 on the
  terminal, and the terminal declared connected;
- a DRIVE settings read of the current generation (`driver read [ADDRESS]`)
  whose `0x0050` matches the request (`relative` needs 0, `absolute` and
  `absolute-by` need 1); unknown or mismatching refuses;
- fresh state: stopped, alarm-free, enabled, feedback pair known, speed 0, the
  input inactive under the stated mapping;
- a current FINITE_MOVE input record for the terminal with `triggers-inhibited`
  (`io qualification install [member] A xN 7 POLARITY finite-move MAPPING
  triggers-inhibited`); an inverted polarity needs a stated mapping;
- the ordinary move readiness for each `MoveRequest` (profile read, start-speed
  relation, stop/release inputs, limits), and for absolute targets the native
  absolute admission (`absoluteMoveReady`);
- a bench port with an output mapped to the terminal (`wiring`
  `bench_outputs`), that output off, and the board fixture table applied. One
  of the mapped outputs must be a MOSFET, the only output `arm trigger` takes;
  a terminal reached only through a relay refuses `no_mosfet_for_terminal`
  before staging (every arm kind).

Then each drive's five `0x0021` words are written and read back with no start
word and no `0x0020` write: the selected axis through `stagePositionMove`, group
members as the group STAGED phase without its start. Any staging failure ends
the arm for all members; nothing is resent. Only after every readback matches is
the session ARMED, and sampling begins. A source edge on an owned output before
ARMED ends the arm (`trigger_during_staging`).

While staging and until the session is done the armed drives are reserved: a
move, velocity, home, group move or settings write to them refuses
`axis_conflict`; stops stay admitted. The outputs mapped to the terminal are
owned: `bench on` for them answers `busy` with no port call; `bench off` always
works.

### Absolute reference after configuration writes

A wiring, assignment or mode write bumps the configuration generation, which
expires the configuration, DRIVE and profile reads, the input record and the
state cache. A native absolute target needs no host origin, only fresh reads
after the last write, in this order:

1. `read config A`
2. `driver read A` (the `0x0050` mode)
3. `motion-profile read`, leaving its profile session open
4. `read state A`
5. `io qualification install A x3 7 0 finite-move MAPPING triggers-inhibited`

Keep step 3's session open until the arm. Forgetting the profile loses
readiness. Wired bench 09 recorded the older generic `move_readiness`
refusal. If the selected axis needs a new
[start-speed relation](ess_position.md#native-position-start-speed-setting),
install the independently measured minimum for that drive and configuration
after step 3. Missing evidence gives `start_speed_relation`. A requested
speed below the minimum gives `start_speed_above_request`.
The harness cannot derive it from a profile read. An arm refusal leaves
the interlock in effect.

For group members the reads come from `group set` (identity, configuration,
profile), then `group read state`, then `driver read ADDRESS` for each member,
then the member records (`io qualification install member ADDRESS ...`). A
member record captures the member's checked state: before `group read state`
it is refused `reads_required` (measured, wired bench 09). An installed `group
reference` that went stale refuses the member (`member_reference_stale`):
revoke it or install it again with the current read IDs. `absolute-by`
computes each target from the fresh feedback of step 4 (members: `group read
state`). For function 7, inspect and [qualify each affected
member](console.md#group-start-speed-evidence) on this declaration
after configuring the axes and before arming. Recheck the declaration
after a return. A selected-axis statement cannot cover a group arm.
The owner's last check before ON includes every original qualification.
The trigger compares all four input functions and polarities on each
member. A changed assignment ends the arm at the I/O read. The final
state must still pass the finite-move input policy. A stale or changed
member suppresses the entire pulse and names the drive and check.
Inspect retained staging before a same-drive inverse. The two-member
simulation uses 12 interlock reads and sends no extra traffic
between final state and ON. Stored PT and PV retain their own record rules.
An admitted trigger expires the members' cached state (the input may move the
drive outside any host record), so the next arm needs a fresh `read state`.

### PT records (function 12, wired bench 13)

`arm segment xN relative RECORD [pin3|pt2-deadman] [group] [poll-ms ...] [window-ms ...]` arms a
stored PT record instead of staging words. It differs from function 7 in
these points:

- **No write.** Nothing is staged: the drive executes its stored record
  (speed, ramps, target), so the arm needs a fresh checked read of that record
  (`segment position N read [ADDRESS]`) instead of a profile stage. The record
  words are kept in the member view. A record write to an armed drive is
  refused before TX (the drive is reserved), and a lost record-write ACK
  refuses the next arm (`record_stale`).
- **Layout.** The armed terminal holds 12; with `pin3` (default) the other
  three hold PIN0-PIN2 (14, 15, 16) once each, polarity 0, each with a
  FINITE_MOVE record with `triggers-inhibited`. The PIN levels are set on
  bench outputs before the arm, and the fresh input status must show the
  record's bits. Records 1-8 only; 9-16 refuse `record_unreachable`. With
  `pt2-deadman` (wired bench 21) X1/X2 are PIN0/PIN1 (records 1-4) and X3 is
  a dead-man stop (5, polarity 1) held inactive by `mosfet2`.
- **Execution checks.** The record's target is decoded at word order 0 as
  two's complement (wired bench 21) and the expected displacement takes its
  sign; its speed must be nonzero and inside the position
  speed limit (`record_rate_ceiling`); the endpoint (fresh position plus
  target) must be inside the native and bound soft limits.
- **Relative only.** `absolute` refuses `pt_absolute_unresolved`: on
  `0x4EEA`/`0x0029` records ran as displacements with `0x0050` = 1 (P2). The
  context arms with the DISPLACEMENT effect and `0x0050` = 0 read fresh.
- **Group.** One record for every member, since the members share one
  selector state; each member has its own table and its own record read.

At the trigger a member is admitted (row `M`) only with function 12, the
selectors and their armed PIN levels unchanged in the trigger's own reads and
the armed record read still the latest. Unlike function 7, outputs already on
are admitted: the selector outputs stay on through the run, provided none is
the trigger's output and no participant holds a start function 7-13 on a
terminal they drive. A stop request still turns every output off first, so
the selectors drop with the stop. Observation and outcomes are the same as for
function 7; the expected change is the record's target. Reasons and fields are
in the [CLI contract](cli_contract.md#pt-records-wired-bench-13); selection,
timing and the measured runs are in
[segments](ess_segments.md#pt-arm-wired-bench-13).

Measured in [wired bench 13](reports/2026-11-19_wired_bench_13_pt_segments.md)
(19 November 2026, `0x4EEA`/`0x0029`): records 1-8 on drive 1 (P1) and on
drives 1, 2 and 4 at once (P9) each moved their own target within ±1 with one
start per edge; a 2000 ms trigger started one run (P5); serial and group stops
ended runs with no further start (P8, P10); with `0x0050` = 1 records still ran
as displacements (P2); a record over the rate ceiling was refused before any
frame (P12).

### Speed input, JOG and PV (functions 8-10, 13, wired bench 14)

`arm velocity xN` arms the selected axis for the function its trigger
terminal holds (8 speed input, 9 JOG+, 10 JOG-); `arm pv xN RECORD LAYOUT`
arms a PV record (13, [segments](ess_segments.md#pv-arm-wired-bench-14)).
Neither writes. The velocity arm needs a fresh checked `velocity read` of the
binding (the stored `0x001D/3`), a nonzero stored speed within the input
velocity limit (60 rpm; raised limits are serial-only) and ramp words up to
2000. A PV arm in edge mode (`0x0051` = 1) needs the `pv2-deadman` layout. Both need a
current configuration with the terminal declared connected, a FINITE_MOVE
record with triggers inhibited on the trigger and every terminal holding 7-17,
fresh stopped alarm-free state, the trigger and every other start input
inactive, no stop or limit input active, the soft limits known disabled, and
the trigger output off. The member view reports `stored_rpm` and
`expected_direction` (9: +1, 10: -1, 8 and 13: the sign of the stored speed).
The core context (`prepareInputStart`) arms 8-10 as `VELOCITY_RUN`, like 13;
a velocity run is never reported finite. At the trigger the member row needs
the function and polarity unchanged and the read the arm used still the
latest; outputs already on are admitted under the PT rules (held selectors, a
dead-man stop on a terminal with no start function). `arm pv ... group` arms
every declared member on one record with the group PT arm's member facts
(`driver read ADDRESS`, `segment speed N read ADDRESS`, member FINITE_MOVE
records); each member runs its own stored speed. A group velocity arm (8-10)
is refused `velocity_group_unsupported`: the JOG words have no per-member read.

Measured on drive 1, 19 November 2026 (`0x4EEA`/`0x0029`, 1000 ms trigger,
`0x001D` +60 then -60): JOG+ on X0 moved +996 and +998 (J0, no dead-man) and
+996 twice (J1, dead-man), JOG- on X3 moved -995 and -998 (J2), and the speed
input moved +996/-997 (J3, dead-man) and +997/-997 (J3n). JOG+ also ran with
X3 = 5 at polarity 0 (J0b) and with X3 = 0 at polarity 1 (J0c). In the
dead-man layout a JOG+ run with a 3000 ms trigger stopped at the dead-man
lapse (about 1.0 s) before the width ended, +593 and +590 at 30 rpm (R5); the
first R5 attempt, right after R4 in the same session, did not start at all
(`no_start`, input observed active, dead-man held) and was not reproduced in
two deliberate repeats, R4 then R5 included. The cause is unresolved; the
missing measurement is the raw `0x0008`/`0x0007` words of every session sample
in that attempt.

## Trigger and line isolation

`arm trigger ID mosfet1|mosfet2 WIDTH_MS` (20..5000 ms) requires an ARMED
session that has not triggered, a MOSFET output mapped to the armed terminal
(a relay output refuses), no output already on (a PT session admits held
selector outputs, [above](#pt-records-function-12-wired-bench-13)) and no
other accepted operation pending (D14). The final FC03 reads before
ON run in two passes, as in `InputStartApp.h` function `triggerRead`.

1. For each member, read its mode (`0x0050/1` for position and PT,
   `0x0051/1` for PV, none for velocity), then the words its input runs
   (`0x0020/6`, the PT record `0x0060+6(n-1)/5`, `0x001D/3` or the PV record
   `0x00C0+3(n-1)/3`). Finish all members before the second pass.
2. For every connected drive, non-members first and members last, each
   in address order, read `0x0040/5` (input polarity and X0..X3 functions)
   then `0x0006/7` (alarm, motion, inputs, outputs, position and speed).

The [December change](reports/2026-12-15_camera_campaign.md#regression-and-the-input-start-fix)
keeps stored reads out of the interval between a member's pre-edge
state and ON. For functions 7 and 12 the installed observer interprets
mode 1 as an endpoint. This does not authorize an absolute PT arm.

The member reads close audit A2-F2 (15 December 2026): D14 ownership keeps
host writes off a reserved drive, but a drive restart reloads its stored
values with no host traffic. Each member's mode word and run words must equal
the armed values (the staged words, the record or JOG read the arm used, the
mode and PV trigger mode of the arm), otherwise L4. They add one or two FC03
round trips per member, all before the ON.

For function 7 the stage and console `stored` array remain five words.
The first pass requires exactly six words. Compare the first to the bound
`0x0020` separately and copy only `0x0021–0x0025` into the row. A short
or long reply fails L1. Drift fails L4 with the member and cause. A start
word contradiction revokes the relation. A changed target invalidates
the stored profile. Even a checked reply drained after disarm can
invalidate readiness. Keep the original snapshot and staged effects.
For selected and group arms, compare the polarity word and all four
functions again. Check the final input levels against the move policy
on each member. A changed assignment invalidates configuration for that
address. A conflicting state expires cached observations on both paths.

The first pass, I/O and final state each retain the 1000 ms interlock
bound. At the ON decision recheck the original qualification for every
member under the application's observation limit. Fresh trigger reads
cannot extend it. Drift, lost evidence or expiry means no pulse.
[Stage 13](reports/2026-12-27_ess_13.md) checked both simulated frontends.
Group qualification and physical checks remain separate.

Non-members follow the shared truth table rows L1-L7 of
[`test/line_isolation_cases.json`](../test/line_isolation_cases.json), the same
table as the harness interlock: silent or unreadable, or a read older than
1000 ms at the decision (L1); alarm (L2); running (L4); a start function 7-13
on the terminal (L5); a selector 14-17 on it while any terminal of that drive
holds 12 or 13 (L6); otherwise admitted (L7). Members are admitted (row `M`)
only while they match their armed facts: function 7 and the armed polarity on
the terminal, stopped, alarm-free, not released, the staged-word witness
still current and the trigger-time member reads equal to the armed values;
otherwise L4. A new operation admitted during the reads, or any
pending one, refuses. A failed interlock prevents ON and keeps the
evaluated rows in the view. A changed function 7 layout ends the session
as invalidated. An ordinary interlock refusal leaves it ARMED.
On admission each member
gets the isolation witness and its trigger-step state read as the pre-edge
sample, then one `BenchIo` ON with the hold; the port's `onUs`/`offUs` become
the source edges. A second trigger is refused. There is no retrigger.

The firmware's read set differs from the harness: its `io` read is the five
words the decision uses (the harness reads all nine). Its reads are back
to back, so the first
participant's reads are the oldest; the 1000 ms bound is a backstop, never a
relaxed deadline.

## Observation and attribution

Every armed drive is sampled at `poll-ms` (default 50) round-robin through the
ordinary owner, from ARMED until its context ends after the post-release window
(default 2 s and at least four samples after the falling edge, or after a later
stop) or the armed window closes. Sampling pauses during the trigger reads.

The count and duration both apply from OFF or the later stop. A stop
before ON starts its own window. After ON, a stop cannot substitute for
a confirmed OFF, even if the drive already reports standstill. A qualified
stopped sample must be requested at or after the end of that interval.
A read spanning the end may still describe earlier motion. Until the
window is covered, keep asking `nextInputStart` for work. If the armed
deadline arrives first, a time event ends the observation with `deadline`.
Cancellation keeps its own outcome and any valid initial observation.
Neither early termination nor a gap in coverage can rule out a further start.

The owner settles an outstanding read before asking for the next one.
`nextInputStart` schedules no new read at or after the armed deadline.
`advanceInputStart` checks the request and qualified reply times too.
A request must start before the deadline and its latest closure must be
at or before it. Late delivery of an on-time reply is allowed. A sample
requested too late or closing too late cannot supply start, completion or
post-release evidence.

A change is normally RUNNING, a nonzero speed word or a position different
from the baseline. At a repeated absolute target a speed word alone cannot
establish execution. A drive is at standstill only when it reports RUNNING clear and speed
word 0: after a serial, group or input stop the drive clears RUNNING while its
speed word still decays and the position settles by up to about 30 increments
(measured in wired bench 09, A6d), so completion, "stopped after the stop" and
the conclusion wait for that standstill. Even then, after some group and
serial stops the session's own samples showed a further change after the
reported standstill (on the image with the standstill rule: 12 of 30 member
results of B2, all on drives 1 and 2, 2 of 9 of B3 and 1 of 12 A6 trials on
drive 4), while those members
ended as far as in the other trials and drive 4 gave no further Y0 running
edge: no second move took place. A further start is therefore RUNNING reported
again after the completion; a later position or speed change without RUNNING
sets `further` to `not_excluded` (settling, or a start that completed between
samples) and is never reported as a start. Before these corrections stop tails were reported as `second_start`
(wired bench 09 B2, B3, A6). A change is `ATTRIBUTED` only when every witness
holds:

- exactly one source ON noted inside the armed window;
- a pre-edge sample taken by the trigger step that matched the baseline
  (stopped, same position, input inactive, speed 0);
- the first changed sample was requested after the edge;
- the line isolation was decided and held at the ON;
- no lost sample, no gap between sample requests or request-to-reply
  interval above twice `poll-ms` through the final sample, no debug-copy
  overwrite since the pre-edge sample, and no `aux1` edge recorded since
  arming that the 32-edge ring no longer retains (more than 32 edges since
  arming, or `bench clear`). The ring is never drained, so its own
  `overwritten` counter grows with every edge once it is full; that
  wrap-around is not a lost session witness (wired bench 09 found every
  session INDETERMINATE from the 17th two-edge trial after `bench clear`
  before this was corrected);
- no serial start reached the drive and the configuration generation did not
  change (a change cancels the session).

If one cannot be shown, the outcome is `INDETERMINATE` with the missing witness
named (`missing`). The result reports the first-change bracket: from the
request start of the last sample that still showed the baseline to the reply
end of the first changed sample. It is not a start time. A finite move that
completes between samples is judged from the fresh stopped state and the
position change, with onset unknown (`running_observed` false). The position
change is reported against the expected displacement or endpoint without a
tolerance (`position_matches`). The match is judged at the completion, the
first standstill sample after the change (`completed_us`, `completed_change`);
`position_change` is the latest sample's. The result also reports `arrived`
(`arrived_us`, the first standstill sample with IN_POSITION) and `settled`
(`settled_us`, a position change after the completion). These are evidence
only and do not change the outcome rules (wired bench 13 F7, 15 December 2026).

| Outcome | Meaning |
| --- | --- |
| `attributed` | A change after the edge with every witness |
| `indeterminate` | A witness is missing; never counts as passed |
| `no_start` | No change through the hold, the release and the post-release window |
| `unattributed_motion` | A change before the edge, or with the edge outside the armed window |
| `second_start` | RUNNING reported again after the first completion (during the hold or after the falling edge) |
| `stopped` | A stop was recorded by its stop ID; a stopped sample and the post-release window followed. The start evidence is in `start`, not implied |
| `drive_fault` | A sample reported alarm, release or a soft limit |
| `transport_error` | Sampling could not continue (bus recovery required) |
| `deadline` | The armed window closed first |
| `cancelled` | Disarm, a settings or wiring change, `useaddr`, a group change, rebinding or recovery |

Execution (start observed) and completion (`finite_stopped`, `homed`,
`velocity_stopped`) are separate fields. `start` judges the start evidence from
the witnesses whatever the outcome (review A2-F8): `observed` (a change after
the ON with every witness), `unconfirmed` (sampled after the ON, but a witness is
missing or a stop or the deadline ended the window before a change),
`not_evaluated` (no ON, or no sample after it) and `none_seen` (only with
`no_start`). A `stopped` result therefore keeps a valid stop observation without
claiming the start. `stop_input_observed` records that a stop input of the
arm's stop check (release, stop or emergency stop, after polarity) read
active in a sample requested at or after the ON, with that sample's request
start (`stop_input_us`). It is evidence, not an outcome: the drive stops
itself, so a dead-man lapse during a finite run ends `attributed` with
`finite_stopped` and `position_matches` false. A stop input active in the
arm's baseline refuses the arm (`INPUT_ACTIVE`). Standstill needs RUNNING clear and speed word 0: a speed
tail after RUNNING clears delays the completion to the first speed-0 sample,
and an armed window that closes inside the tail ends `deadline` with `start`
kept and no completion. `further` says whether a further start
is excluded: `none_seen`, `seen`, or `not_excluded` for an endpoint already
reached, where a repeated start shows no position change, and for a position
change at standstill after the completion. Without a complete observation,
`further` stays `not_evaluated` unless a second start or ambiguous settling
was observed or the endpoint itself prevents exclusion. A repeated absolute
target the drive already holds reports `indeterminate`
(`running_not_sampled`) unless RUNNING was sampled. With speed alone at
that position, `start` is `unconfirmed`, and both `execution` and
`completion` are `not_observed`. A velocity run is never
reported finite. A missing sample, a timeout or a transport error never yields
another trigger or write.

## Stop and disarm

A stop request quiesces every bench output before its admission, as every stop
does. A stop of an armed drive is recorded by its stop ID; the context ends
`stopped` once a stopped state is read and the post-release window has passed,
not at the stop acknowledgement. A stop recorded before the trigger ends the
start's eligibility: the trigger is refused (`L4`, member stopped since arming)
before any port call, the context refuses a later ON, and the result is
`stopped` with `start` `not_evaluated`. `disarm ID` closes observation (contexts
`cancelled`), releases the reservation and turns the owned output off if it is
still on. It neither stops a drive nor changes an assignment, so it does not
prevent a later start from another source or a later `bench on`; removing
function 7 stays an explicit `io set xN none` on a stopped drive. The view
reports the source (`active`, `hold_elapsed`, `quiesced_by_stop`,
`quiesced_by_disarm`, `quiesced_by_cancel`, `off_requested`, `port_failed`),
the latest stop ID and result and the terminal's assignment as separate fields.
A port that cannot quiesce keeps `active`; nothing claims prevention. Only an
OFF that returns OK with a port view showing the output off counts as the
quiesce. A failed `SHOW` is no evidence: the OFF is still sent, and no release
or aux1 loss is recorded from that view (debug-ring overwrites still degrade
the observation). An arm commits from the ready `SHOW` its preflight checked
and takes no second one; a position arm leaves staging only after a ready view
shows no edge. Any ON that does not return OK with a ready view showing the
output on is an uncertain attempt, also when its view shows the output on: the
session ends `trigger_port_failed` with source `port_failed` (a confirmed OFF
records `off_us` only), never pulses again, and expires every member's cached
state and position reference, as a pulse does. Neither the failed call nor the
output going off proves that no edge reached the drives or that an
edge-started PV run stopped; the next admission reads fresh state.

Cancellation, the armed-window deadline and a second start during the hold turn
the owned output off; the hold timer is the backstop.

## Capacity

One `0x0006/7` transaction is an 8-byte request and a 19-byte reply, about 2.4 ms
of wire time at 115200 baud plus the drive's turnaround and the owner's
inter-frame silence; the earlier three-window `read state` took about 24 ms
(wired bench 04), so about 8-9 ms per transaction is expected (inferred, not
measured). With three armed drives one round takes about 27 ms: `poll-ms 50`
leaves about half the bus for the console and stops; `poll-ms 20` saturates the
ordinary queue (per-member spacing about 27 ms, still under the 40 ms
degradation bound, but other ordinary commands wait). Stops use the urgent path
and are not starved. The view reports per-member spacing (min, median of the
last 64, max), late and lost samples, debug-copy and `aux1` overwrites and the
stop-service delay. Measured with three armed drives at `poll-ms 50` (wired
bench 09): per-member spacing median 51 ms and maximum 59.6 ms, no late or lost
sample, and a `group stop` reached its first accepted TX byte 20.6-28.7 ms after
its admission while the session sampled (`stop_service_delay_max_us`, ten
group stops). `poll-ms 20` was not run. Contexts
and results for four members live in the App block in PSRAM: 11,232 bytes per
session on the ESP32-S3 build (720 bytes per context; compiler-reported for the
native IDF image's flags), a fixed block that three armed members share.

## Evidence levels

The ON and OFF times are controller GPIO-write times (`evidence`
`controller_gpio_write`), not electrical edges; a sample is a drive report
bracketed by its request start and reply end; the drive's own start time is
never claimed. Native tests use a simulated drive; they establish the software
contract only.

## Measured on the bench (wired bench 09)

Model `0x4EEA`, firmware `0x0029`, drives 1, 2 and 4, X0 = 7 driven by
`mosfet1`, input filter 2, 60 rpm, 100 ms ramps, poll 50 ms, 19 November 2026
([report](reports/2026-11-19_wired_bench_09_input_and_serial_starts.md)).
These are results for this fixture and firmware, not family-wide claims.

| Quantity | Result |
| --- | --- |
| Single starts, drive 4 | A1 absolute 20/20 and A2 relative 10/10 `attributed`, one start per edge |
| Shared starts, drives 1, 2, 4 | B1 50/50 `attributed` on every member (image B), 10/10 on the final image |
| D (`mosfet1` ON to drive 4 Y0 running on, `aux1`) | 12.99 / 14.37 / 15.46 ms (min/median/max, n = 50, B1); 13.0 / 14.2 / 15.4 ms single (A1) |
| First-change brackets after the ON | drive 1 +2..+63 ms, drive 2 -31..+30 ms, drive 4 -11..+50 ms (medians); the shared-start spread is bounded only to below about 95 ms by the 50 ms round-robin sampling, not measured |
| A3 pulse samples | 10, 12, 15, 20, 30, 50 and 200 ms each started 3/3, 5 ms 0/3. See A3n above for shorter successes. |
| Held level, 2000 ms | relative +500: one start, none during the rest of the hold or 2 s after the release; absolute +1000: one start, no RUNNING sample or Y0 edge after it (a zero-length restart at the reached target cannot be excluded) |
| Capacity, three armed members at poll 50 ms | per-member spacing median 51 ms, max 59.6 ms, no late or lost sample in 150 sessions; `memory` while armed: internal free 341,484 bytes (minimum 336,336), PSRAM free 7,108,140, stack free 3,844 bytes |
| Final feedback against the staged target | drive 1 exact or +1, drive 2 exact or +1, drive 4 0 to -2 (direction dependent); relative +500 alternated 501/499 with exact pair sums, so the command advances exactly and the feedback differs by about one increment; plain serial absolute moves show the same (drive 4 at T - 1 6/6 with IN_POSITION set, drives 1 and 2 exact 12/12) |
## Related

[ESS I/O](ess_io.md#console-and-external-trigger-handoff),
[positioning](ess_position.md), [bench I/O](bench_io.md#input-start-trigger-ownership),
[segments](ess_segments.md#external-selection-and-execution),
[CLI contract](cli_contract.md#input-started-motion-wired-bench-08),
[report](reports/2026-11-19_wired_bench_08_input_start_software.md),
[PT report](reports/2026-11-19_wired_bench_13_pt_segments.md).
