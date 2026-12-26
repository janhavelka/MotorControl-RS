# Implementation and qualification backlog

The [ESS driver plan](prompts/ess_driver/README.md) assigns the remaining
base work. Use its status table for execution order. This backlog also retains
historical case IDs, vendor questions, deferred hardware and consumer tasks.
Unchecked entries do not by themselves authorize a feature or a bench run.
See the [source review](reference/16_ess_driver_reaudit.md) and
[transport review](reference/15_ess_transport_reaudit.md) for current limits.

The [changelog](../CHANGELOG.md) and [reports](reports/README.md) record delivery.
The [release scope](releases/1.2.0.md) and [operation inventory](ess_api_cli_coverage.md)
separate implementation from native and hardware evidence.

**Open host defects at `fa68a24`.** The [functional audit](functional-audit-2026-12-25.md)
reproduces two cases outside the bench results. A late transmit-only poll
can report `SILENT` despite an earlier deadline or cancellation. TL57 JOG
can accept a radian speed whose uncertainty crosses either configured limit.
Keep both open until the focused regressions pass on corrected code.

[Stage 01](reports/2026-12-20_ess_01.md) reconciled the release images
offline. Use its [crosswalk](reports/2026-12-20_ess_01/crosswalk.csv) to
find each open observation and owner. Keep B08v separate from staged B08.
The first speed sample after the group stop was nonzero on drives 1 and 4
in the first run and on 2 after refresh. Preserve all three failures when
checking repeated standstill.
Stages 02 and 11 own repeated stop evidence and group freshness. Stage 04
owns collision methods and offset forms, 08 earlier collision access and
09 the seven raw switch bits. No hardware status changed with the audit.

[Stage 03](reports/2026-12-21_ess_03.md) verified drive 4 counter clear,
qualification expiry and successful starts after enable and Err5 clear.
Keep the 1000 ms wait. R2a failed twice with Y0 = 5. A short input pulse
can drop Y0 while the move completes. The drive's internal delay, the
observed position shifts and physical brake force remain unresolved.
Other faults and restart-only recovery need separate qualification.
The first accepted home bytes invalidate queued state reads.
The host now compares both feedback words for stable position, including
reads without known word order. The action cleanup and alarm checks passed
offline. Check them on the next applicable live run.

[Stage 04](reports/2026-12-21_ess_04.md) separates a missed stop pulse
from a sampled interruption. Keep state reads clear of staging. Both native
owners withheld the reference when the simulated stop left HOMED low.
The release image has two completed method 33 searches on 4, one interrupted
search and three exact restores. [04 stopped](reports/2026-12-26_ess_04.md)
after two COM13 denials before device access. Access returned in 05.
Resolve the open 05 session first. Then repeat the baseline and checked
stops before running H0/H7/H8/H9 on drive 1
with the [reviewed harness](reports/2026-12-25_ess_04.md).
X0 hold and H13 cleanup changes have offline evidence only.
H10 needs a verified arm, one edge, renewal,
independent stop and disarm. Collision encoding and mechanics, nonzero
order-1 offsets and isolated writes remain unresolved.

[Stage 05](reports/2026-12-26_ess_05.md#recovery-gate) is blocked at G2.
Drive 4 reported short travel on 11 toward moves and completed four away moves.
Eight starts with a limit held were refused before TX. S4 mode 0
reported both overtravel flags in separate trials. The home restore
request used the evicted second read 3815. Read 3807 was the first. Last home RAM began 35/60/30 instead of 24/120/60.
Keep the open record until the owner reconciles this binding and verifies
restoration. Retest the pinned first read, mode 0 cleanup and L1 before
mode 1. The six-count shift after enable still needs independent position
evidence. L9 stays plan-only pending per-member profile restoration.

[Stage 02](reports/2026-12-20_ess_02.md) exercised signed normal and fast
stops on 1. One zero followed by −10 failed cleanup. A separate verified
restore and a bounded consecutive-sample check followed. Keep the failed
trial, one-count misses and I3K changes. N05 still needs complete traffic,
a fresh end witness, staging isolation and independent replacement
attribution. Do not infer completion from an ACK or a common arrival edge.
Offline checks now reject stale endpoints, incomplete retriggers, lost
cleanup stops and a restore against a replaced snapshot. Recheck those
guards during the next applicable bench qualification. No new live credit.

## Open engineering choices

The options below describe possible behavior. Today's API and qualification
limits remain in the detailed backlog. See the
[current bench guidance](hardware_bench.md#fixture-and-standing-authorization)
for the available fixture and deferred hands-on work.

### Confirming a move that finishes between polls (K-01)

The host checks drive status at intervals. A short move can start and finish
between two checks, leaving the host without a `RUNNING` report. For
example, it commands +100 increments and first reads an idle drive at
+99 with `ARRIVED` set and zero
reported speed. Should that result count as completion? The
[camera campaign](reports/2026-12-15_camera_campaign.md#endpoint-offset-e1)
found drive 4 changes of ±2001 for ±2000 commands. The camera estimates
were within 0.16° of two turns at subdivision 1000, with roughly 0.2°
resolution at rest. The drive-reported difference on input-started returns
reached two counts. Its cause is unresolved.

- **Keep exact matching for the missed-`RUNNING` path.** Easier to verify and
  less likely to accept stale feedback. A valid move one increment short can
  remain unconfirmed. This is today's policy where the fallback is enabled.
- **Allow a measured tolerance on the applicable drive and configuration.**
  It could recognize short moves that finish within the verified window. It
  needs a settled position and a minimum displacement that separates arrival
  from the old endpoint. Keep the two checked reports and report the observed
  position beside the requested one. The free-shaft sample alone cannot establish
  a one-count tolerance or qualify a loaded axis.

The [completion rules](ess_position.md#exact-final-position-completion) stay
exact until the owner chooses.

### Replacing a move already in progress (N05)

Suppose a drive is moving toward +1000 and the caller changes the target to
+600. The old move could arrive between the last state poll and the new write.
The current replacement command reports the drive's acknowledgement (ACK).
It confirms a reply to the write. A single later `ARRIVED` flag cannot
tell the host which of the two moves finished.

- **Stop, confirm standstill, then issue a new move with its own result.** This
  uses the existing operations and gives each move a clear boundary. It breaks
  continuous motion and takes longer.
- **Qualify a separate live replacement operation.** This could change the
  target without stopping. It needs proof that staging does not change what the
  drive is already doing, fresh evidence that the old move is active, and a
  way to attribute acceptance and completion even if it finishes during the
  handoff. Keep the existing ACK-only result until that proof exists.

Use stop-then-move when the application can accept the pause. See the
[replacement evidence and open checks](ess_position.md#remaining-replacement-work).

### Reverse and absolute stored position records

PT records are moves stored in the drive and chosen by an input. For example, a
machine wants one record to move back 400 increments and another to go to
coordinate +400 regardless of its current position. On the tested firmware a
negative stored target moves in reverse by its amount ([wired bench 21](reports/2026-12-10_wired_bench_21_signed_records.md), 10 December 2026),
so reverse records are implemented. The tested absolute setting still moved by
the requested amount from its starting point during that power cycle.

Keep signed relative PT at order 0. Use ordinary serial absolute moves when
the application can supply a host start and the required reference.
[Stage 06](prompts/ess_driver/06_position_records.md) owns the observed
absolute PT failure. The [restart question](prompts/ess_driver/09_persistence.md)
remains deferred. The four-input layout selects up to eight records.

### Choosing how a group starts

For example, three axes need to begin a move from one command. If the process
allows the measured delay between axes, staging and starting each drive by
address can be sufficient. A process that needs tighter start timing needs
independent measurement at each drive.

- **Use individually addressed starts after staging and readback.** This keeps
  per-drive acknowledgements and works on the current bus. The drives receive
  separate start frames, so the start spread grows with the group and load.
- **Use a shared wired input after staging.** One electrical edge removes serial
  frame spacing. It needs wiring and verified arm, held-input and stop behavior.
  The edge alone cannot establish the time each shaft begins to move.

Production broadcast remains NO-GO after observed replies and receive errors.
See the [multi-drive findings](archive/prompts/ess_multi_drive/broadcast_status.md#finding-map)
and [group-start evidence](reports/2026-11-19_wired_bench_09_input_and_serial_starts.md).

### Finding drives on a bus with gaps in its addresses

A normal scan stops at silence. The existing [past-silent option](ess_discovery.md)
can continue on one tuple after bounded closure of the previous request.
[Stage 10](prompts/ess_driver/10_transport.md) checks D2/D3, late traffic
and unresolved foreign-format faults. A timeout cannot prove an address empty.

### Diagnosing a drive that remains `RUNNING` after stop

For example, after an interrupted move, the drive keeps reporting `RUNNING` even
at a rate previously treated as routine. A host timeout or another stop reply
cannot tell whether the shaft stopped or why the flag stayed set.

- **Keep the outcome unresolved and prevent a new move until state is known.**
  The application keeps its existing stop and recovery rules. This avoids
  accepting a false idle state, at the cost of interrupting service.
- **Capture drive status, shaft movement and supply voltage together on an
  attended rerun.** This can distinguish a stuck status from continuing motion
  and test whether supply disturbances accompany the failure. It needs someone
  available to observe and power-cycle the drive if the fault recurs.

See the [recorded failure](reports/2026-11-02_standalone_14_bench_regression.md#the-failure)
and the [wired bench 16 plan](archive/prompts/ess_wired_bench/16_alarms_and_failures.md).

### Adding drive features whose manuals or measurements disagree

For example, an output may read back the requested function number while the
terminal never switches as expected. An ESS position record can likewise
echo a start-speed write while still reading zero. An echo confirms the wire
exchange and leaves the device effect open.

- **Keep the supported functions and expose the observed mismatch.** This keeps
  callers on measured routes. It leaves some vendor-listed features unavailable.
- **Add a narrow profile rule once its effect is verified.** Ask the vendor for
  the exact model and firmware behavior, then use fitting evidence for the
  specific operation, such as observing the intended output on the relevant
  terminals. This can add a useful capability, but its scope follows the
  evidence. Keep unresolved homing trajectories and encodings gated.

See the [native ESS entries](#native-ess-coverage) and the
[vendor questions](reports/2026-11-12_broadcast_and_sync_review.md#questions-for-the-vendor).

## Maintenance and FieldCore integration

The seven [maintainability stages](archive/prompts/maintainability/README.md)
are complete and independently audited; their handoffs are archived. Completion
covers the specified bounded seams, including HOME console parsing/reporting and
the debug application session. Further console-family extraction requires its
own formatting/error characterization. Other application sessions retain their
cache/child-result dependencies; communication/persistence must migrate together.
Host settings-validator extraction remains optional work requiring group-policy
review. These are future refactors, not unfinished prompts from the completed set.

- RodTester in FieldCore-node already implements the motor module, typed
  commands/results, 21-byte TX capacity, RTU/echo policy, stop priority and
  native runtime integration tests. The [handoff](fieldcore_handoff.md) records
  the inspected sources and its separate v1.0.0 dependency pin.
- Consumer-owned remaining work: selected board/backend binding (including
  qualified physical RX timing), runtime/resource verification and actual
  product/load/mechanism testing. These stay in FieldCore-node's RodTester
  prompts; they are not missing standalone-library implementation.
- [ ] RodTester: hold traffic for `ESS_RS::SAVE_QUIET_US` (2 s) after a save,
  factory restore or saved communication change, once it adds one of those
  routes (none at `82866a9`). Consumer work; the rule is in the
  [handoff](fieldcore_handoff.md#pending-consumer-change-quiet-time-after-a-save).
- [ ] RodTester: listen for the drive's reply about five characters after TX
  end (435-478 µs at 115200; the 35-bit first-reply gap lives in
  `examples/common/HostSerial.h`, not the core) and keep one speed per
  physical bus, since `Rs485Task` calls `configureBaud` per transaction.
  Consumer work, recorded as RT-LIB-04 in FieldCore-node
  `docs/guidelines/open_questions.md` (7 December 2026).

### Period A complexity review

Minor items from the [period A complexity review](reports/2026-11-28_period_a_complexity_review.md) (review list
of 2026-11-27, section C, and what the implementation left). None changes behavior.

- [x] `bench_scenarios.py` `folder_plan`: `_staged`, `_forward` and `_left_profile`
  replace the seven `plan_entry` loops and three `left` blocks; 17 plans identical
  ([standalone 17](reports/2026-12-10_standalone_17_application_cleanup.md)).
- [x] `InputStartApp.h`: `commitSession` is the one session commit block of the
  three arm forms. The prerequisite fill stays per form (the group form copies
  the stop-input mask from its checks).
- [x] `ProbeApp.cpp` `startDriverFor`: `passiveInputEvidence` computes the
  unconnected-input evidence once.
- [x] `ProbeConsole.cpp` `armRoute`: one `timing` lambda for `poll-ms`/`window-ms`.
- [x] `motionProfileRoute` and `homeRoute` repeat the driver start and reply; their
  guard and reply order differ, so standalone 17 left them. Done 11 December 2026:
  `startTracked` is the shared ending of nine ESS and four LC57 routes; guards and
  replies stay per route ([period B-D review](reports/2026-12-11_period_bcd_complexity_review.md)).
- [x] `MotionReadinessApp.h`: the stop and limit terminal loops use one
  `inputActive` template.
- [x] `test/input_start_app_test.cpp` `testArmPreflightRefusals` (audit F1): the
  `bus_busy` and `session_active` cases reject added writes and output ON but not
  added reads. Done 11 December 2026: `bus_busy` sends only the one-step state read,
  `session_active` only the session's samples ([period B-D review](reports/2026-12-11_period_bcd_complexity_review.md)).
- [x] `ProbeConsole.cpp` `parameterRead` uses `selectedAddress()`; frame 768 to 80
  bytes ([standalone 17](reports/2026-12-10_standalone_17_application_cleanup.md)).
- [ ] Other large console frames: `reportTraffic` 1,264, `debugRoute` 992,
  `stopRecoveryEvidence` 832 bytes (application `communication()` 1,024);
  `genericRoute` is 1,008 after standalone 17 (was 1,344). On 11 December 2026
  (`-fstack-usage`, before and after the period B-D cleanup): `reportTraffic`
  1,424, `debugRoute` 1,024, `genericRoute` 1,008, `stopRecoveryEvidence` 832;
  the cleanup grew none. A return to a 12 KiB
  task stack stays deferred (configuration change; image Q had 8,452 bytes of
  16 KiB free after a soak smoke and PV3n). 14 December 2026: `reportTraffic`
  and `stopRecoveryEvidence` hex the raw bytes straight into the output (no
  513-byte copies): 1,600 to 528 and 928 to 256 bytes (native `-Os`; the
  Arduino figures need a firmware build). `debugRoute` stays: its frame is the
  host `Snapshot` (728 bytes) and the one reply; a split would move them to
  another frame on the same path, not remove them.
- [x] Unreferenced Python names removed (`fc22ba1`).
- [x] `headroom`: one `bench_switch.require_headroom` (`fc22ba1`).
- [x] Closed 11 December 2026, not changed (period B-D review): `checked` in `bench_outputs.py`, `bench_pairs.py` and `bench_stop_inputs.py`:
  equal, but each is a method of its own `Live` class; sharing needs a base class
  for about eight lines. The `run()` closures of `bench_link.py`, `bench_multi.py`
  and `bench_soak_wired.py` differ in their stop rule after a failure; left as is.
- [x] Wired soak: a session that ends with a profile restore revokes the
  start-speed relation, so the next group session is refused `start_speed_relation`
  until an interlocked controller restart (period A bench, incident_01). The driver
  could check the relation before its first group case and report "restart
  required" instead of an anomaly. 2026-12-04 (image N): a group session's own
  end does this too. After `group_stop_fast` restored the profiles of 1, 2 and 4,
  `group show` reported `start_speed_relation_required` true on all three and the
  next `group_stop_armed` arm was refused `move_readiness` before TX; after the
  interlocked reset all three read false, B2 passed, and its own end set them
  true again ([report](reports/2026-12-04_ess_core_gaps.md)). Done (`5493fbc`):
  `bench_soak_wired.py` checks the relation of 1, 2 and 4 before its first group
  case and stops before any write with "an interlocked controller restart is
  required"; bench check on 4 December ([owner session](reports/2026-12-04_owner_session.md)).
- [x] Wired soak on image `07b0f65` (14 December 2026): K1 case 14 `group_stop_fast`
  flagged "drive 4 not reported stopped", and the rerun refused the return plan
  `absolute_not_ready`. Cause: reads now arrive 27-85 ms after a group stop and
  see the lagging speed word and one-increment post-stop settling. Fixed in the
  harness (`stopped_states` per member) and the firmware (settling baseline at the
  first stationary sample for members and the selected axis), with native
  regressions ([report](reports/2026-12-14_group_stop_settling.md)).
  The K1 soak on image `1abafb8` then stopped at case 12 `group_absolute_sequential`
  with `reference_not_ready`: after a completed plan the last member's speed word
  is still nonzero 110 ms later. Harness fix: wait for stationary reads after a
  completed plan; rerun 16/16 cases passed.

### Period B-D complexity review

Minor items from the [period B, C and D complexity review](reports/2026-12-11_period_bcd_complexity_review.md) (11 December
2026). None changes behavior unless it says so.

- [x] Tests (audit F2-F3): the freed-slot `startTracked` case checks only `ok:true`
  (transcripts cover the full replies); the valid trailing-address cases do not
  record the forwarded address. Done 14 December 2026: the freed slot checks the
  whole accepted reply (id, command, address, operation id) and the forwarded
  id and address; with LC57/TL57 hooks present, invalid suffixes make no call
  and `247` or no suffix forward exactly 247 or the selected address.
- [x] Tests (audit F4): the LC57 binding test varied only the coordinate
  generation. Done 14 December 2026: `prerequisiteBinding` also refuses a stale
  read binding and caller evidence without an owner declaration (`READINESS`,
  no TX) for position, velocity, home and settings
  ([12B software closeout](reports/2026-12-14_lc57bk_12b_software_closeout.md)).
- [x] LC57 `Homing.cpp` ~147: the first DETECT wait uses `command.pollIntervalUs`,
  `schedulePoll` the computed interval. Done 14 December 2026: intended, as the
  CLI contract states (same commit `90a5efe`); a comment and a timing assertion
  in `observationBudget` pin it. No behavior change.
- [x] `Lc57ActionsApp.h` ~122: the coordinate bump had no `UINT32_MAX` guard, unlike
  home and settings. Done 14 December 2026: one saturating advance for clear,
  home and settings. Behavior change at the wrap edge only: the generation stays
  at `UINT32_MAX` and later clears and homes are refused `ids_exhausted`; new
  case in `resetAndZeroRoutes`.
- [x] LC57 small duplicates: the three stop-settle branches in `Lc57ActionsApp.h`,
  the "record has an LC57 operation" predicate in `Lc57App.h`, the three
  `inspectLc57*Prerequisites` bodies, `coveredInput`/`terminalCovered`, and the
  FC03/06/10 step build and parse in Position, Velocity and Settings. Done
  14 December 2026 (`StepFrame.h`, `InputPolicy.h`, application helpers). No
  behavior change.
- [x] The 28 LC57 programmatic copy/acknowledge/cancel functions could follow the
  TL57 templates; their predicates differ more. Done 14 December 2026: the 21
  copy, acknowledge and cancel functions use three templates with per-kind
  accessors that keep each predicate; reads and settings keep their stale check.
  The seven submit functions keep their own admission. No behavior change.
- [x] TL57: split `advanceJog`; one report head and tail for the four TL57 reports
  and `formatFamilyProbe` (needs byte-identical transcripts); explicit jog/move skip
  in `recycleInteractiveResults`; `stale` once in `lookup`; the `@file` header in
  `Velocity.h`; the misplaced "finite TL57 move" comment above `submitTl57Jog` in
  `ProbeApp.h`; FC10 `count != 2` and `expectedReadRegistersLen` reuse in
  `Tl57RtuValidator.cpp`; named registers in `invalidateTl57ForWrite` and for
  0x4E/0x4F in `Tl57App.h`; the stop-capacity loops in `tl57Admission`. Done
  14 December 2026, every item. The probe, read, action, JOG and move
  transcripts of both TL57 app tests stayed byte-identical. No behavior change.
- [x] ESS: one segment-cache check for `recordRead` and `pvRecordRead`; one helper
  for `submitPositionStartSpeed`/`submitHomingAuxiliary`; `routeStatus` where detail
  and text already agree; the nested `--used` appends in `motionProfileRoute`;
  `ProbeDetail::sameTuple` for the four inline tuple comparisons. Done 14 December
  2026: `segmentCacheRead`, `submitSettingsUpdate` (also used by
  `submitDriverSettings`), `routeStatus` at every matching site, one append
  chain, and `sameTuple` in ESS `Communication.cpp` and `Persistence.cpp`. The
  two Lichuan `Reads.cpp` comparisons stay with the LC57BK and TL57 owners. No
  behavior change; the app, console and parity tests pass unchanged.

## Native ESS coverage

The inventory still has **four named native-family gaps**. No paired setter
stays guarded: wired bench 10 promoted the two soft limits and wired bench 13
W0a the sixteen stored PT targets (signed by wired bench 21). Their exact membership and source restrictions are maintained in
[API coverage](ess_api_cli_coverage.md) and [paired writes](ess_pair_writes.md);
the register catalogue alone is not semantic command coverage.

Delivered software includes velocity/homing parameter reads, position start
speed and homing auxiliary setters, stored-profile interruption and all 27
planned switch homing methods. The [final audit](reports/2026-11-02_ess_final_audit.md)
records the implementation and checks. The
[November bench regression](reports/2026-11-02_standalone_14_bench_regression.md)
exercised reads, settings, home 33/34/35 and ACK-only retrigger.

- [x] One-request state read (7 December 2026): `prepareState` reads
  `0x0006/7` in one FC03 request and publishes only a complete read. Native
  tests and the bench check on image S (drives 1, 2, 4: one transaction per
  read and per monitor poll, 9.75-9.96 ms per read, velocity runs, tables,
  [report](reports/2026-12-07_state_one_read.md)).

- [ ] Resolve N05 active profile/target replacement and attributable completion.
  The existing retrigger remains ACK-only. [Wired bench 09](reports/2026-11-19_wired_bench_09_input_and_serial_starts.md)
  measured its meaning on drive 4: a relative retrigger restarts the stored
  displacement from the current position, an absolute one ends at its target
  (or one increment short, as plain serial moves on drive 4), and ARRIVED sets
  once at the final endpoint, so it cannot separate the replacement from the
  original; an interrupt after the original had arrived but before its observer
  saw it ran as a new start. RUNNING clear in a newer checked `read state`
  motion sample now refuses before TX as `original_stopped` (not proven
  arrival). Image K: the drive (0x0029, closed loop) reports a residual speed
  word for about 100 ms after ARRIVED with RUNNING clear. The speed-0 condition
  was too narrow and was fixed by refusing on RUNNING clear alone. Without explicit reads the race stays open. The observer concludes as
  soon as a poll shows the end, so the window is the time since its last RUNNING
  poll, and no held sample covers it. Determined 2026-12-04: an explicit `read state`
  immediately before the interrupt narrows the window to the rest of that read,
  owner turnaround and trigger frame: roughly 20-30 ms on image N (three FC03
  requests, 26.6-34.7 ms per `read state`, [report](reports/2026-12-04_ess_core_gaps.md)).
  Since 7 December the read is one `0x0006/7` request: 9.75-9.96 ms per `read state`
  on image S ([report](reports/2026-12-07_state_one_read.md)), so the window is
  below about 10 ms plus the trigger frame, inside the 500 ms budget. The route already uses it; no automatic pre-trigger read
  is added, and the race after the last sample stays open. Still missing: staging isolation while moving and a completion witness
  for the replacement ([remaining work](ess_position.md#remaining-replacement-work)).
  Hardware: measured (I1-I4). On image L ([queue prompt 4](reports/2026-11-29_standalone_03_n05_evidence.md))
  every I3K late point with a newer RUNNING-clear sample was refused with no motion
  (1.15 s x2). This is drive-reported; the wire level is indeterminate under lossy raw
  debug. Image K's speed-0 rule had refused 1 of 4. Implementation: ACK-only plus the RUNNING-clear `original_stopped` refusal
  (native tests). Still open: the race without such a sample (I3N, I3K 1.05 s),
  staging isolation while moving, and a completion witness.
- [x] Input-start standstill rule: completion and "stopped after the stop" in
  `InputStart.cpp` need RUNNING clear and speed word 0. Image K showed drive 4
  reporting a residual speed word for about 100 ms after ARRIVED with RUNNING clear.
  Determined 2026-12-04 (native test): the rule delays completion to the first
  speed-0 sample; if the armed window ends inside the speed tail the result is
  `deadline` with completion not observed, while `start` keeps the witnessed start.
  The guard is kept; a window shorter than move time plus about 100 ms can lose
  the completion. Admission is unaffected.
- [x] Raw debug drops records under read-state load (image L I3: 2,686 of 5,592
  dropped; B11 bracket: 39 of 120 on images W and X). Cause: the owner wrote one
  64-byte USB chunk per loop, about 50 KB/s, so a transaction's six raw lines
  filled the six usable output slots and later records were dropped. The sampled runs recorded no
  refused USB write. Fix: offer up to 1024 bytes per loop in 64-byte writes. Bench
  A/B on 11 December 2026: probe, monitor and depth-4 probe/read loads drop 0
  (before: one record per probe transaction, 989 and 719). See the
  [report](reports/2026-12-11_debug_drops.md).
- [ ] Raw debug still misses records when the host floods commands: at depth 8 with
  about 1,000 `results_full`/`queue_full` refusals in 10 s, 163-169 of 1,680
  records were overwritten before the one-record-per-loop reader copied them.
  Pace the host and release results; change the reader only if a lossless rate
  is required.
- [ ] Owner pass length with debug output: at a matched rate the maximum
  active-owner gap rose about 0.3 ms (1.5-1.6 to 1.8-1.9 ms) now that every
  record is printed; at full load it reached 8.5 ms (depth 4) and 11.1 ms
  (depth 8). Capture gaps stayed under 70 us. No owner-gap or stop-latency limit
  is defined; set one before qualifying debug output during motion.
- [x] Remaining `original_stopped` test variants from the stage c review (F6, native
  only). Cover the stopped sample both before owner admission and while queued; cached
  target id and address variants; the motion-sample age boundary at the freshness
  helper; and the retained original trigger evidence and interlock state after the
  cancel. Done 2026-12-04 in `position_interrupt_app_test`: the witness age expires
  before the sample's own age can decide ([remaining work](ess_position.md#remaining-replacement-work)).
- [x] Stage validated position-profile candidates and host archives without motion
  ([standalone 02](reports/2026-11-15_standalone_02_profile_staging.md)). Fresh session reads,
  one retained result slot and the shared owner preserve deadlines and evidence.
  `0x0020` remains separate; no automatic rollback or move replay.
  The [independent follow-up audit](reports/2026-11-15_multi_drive_08_standalone_02_audit.md)
  corrects group readiness and pending-cancellation result handling.
- [x] Run the candidate/export/import short board regression on the new image.
  16 November on `e56d4c0`: an equal archive staged unchanged with no write, a
  changed candidate read back with `0x0020` unchanged, and the original restored
  ([HIL regression](reports/2026-11-16_hil_regression.md)).
- [x] Keep the start-speed move lock with the drive that may have changed
  (`baa91c9`). One drive's revocation had blocked every move on another drive
  after `useaddr`; root cause, fix and bench rerun are in the [HIL regression](reports/2026-11-16_hil_regression.md).
- [x] Widen the loop stack margin before more group work. `f7368a2` gives the
  Arduino loop task and the IDF owner task 12 KiB. On the bench the group move
  and stop path now leaves 4,996 bytes free, against 900 before
  ([unattended bench tests](reports/2026-11-16_unattended_bench_tests.md)).
  Wired bench 20 found the armed input start deeper still (2,548 bytes free at
  12 KiB), so both tasks now have 16 KiB (6,644 bytes free on that path).
- [x] Reduce the armed-start stack path itself: `Console::dispatch` had the
  largest frame (2,464 bytes, `-fstack-usage`), on every command path (wired
  bench 20 firmware fix slice). The period A complexity review moved every branch
  into a private route: `dispatch` is 160 bytes, the arm path 288 bytes before the
  input-start helpers, the worst first-level console path 1,856 bytes. Image J
  leaves 11,332 bytes free at boot and 8,736 after the K1-mix regression (image I
  9,604 and 6,560) ([period A complexity review](reports/2026-11-28_period_a_complexity_review.md)).
- [x] Explain the wider group start spread of the 16 November regression
  (18.9/49.5 ms medians): raw traffic copying was on. The same moves give
  19.8/50.6 ms with `debug raw` and 16.8/41.0 ms without
  ([unattended bench tests](reports/2026-11-16_unattended_bench_tests.md#group-start-spread-and-raw-traffic-copying)).
  Against `b7dd6fb` (16/38.5 ms), 0.8/2.5 ms remain unattributed.
- [x] Decide how applications report the alarm 5 silence: while latching alarm 5,
  firmware `0x0029` does not answer Modbus for 1.0 to 1.9 s. Decided in wired
  bench 16 ([report](reports/2026-11-19_wired_bench_16_alarms_and_failures.md)): no new firmware state; the move or
  velocity result keeps `transport_error` and names the failing poll
  (`failure_evidence`, 0 RX, `polls`); the caller runs one `recover`, reads state
  at least 2.0 s after the last acknowledged write and classifies
  `alarm_after_silence`, `drive_silent` or `no_alarm`
  ([rule](ess_actions.md#alarm-5-on-firmware-0x0029), `bench_alarms.classify_silence`).
  Implementation and hardware: done (drives 4 and 2, 9 latches; drive 1, 2 latches
  cleared by `alarm-clear`, 4 December, [owner session](reports/2026-12-04_owner_session.md)).
- [x] Measure the paired-value encodings and promote what is measured
  ([wired bench 10](archive/prompts/ess_wired_bench/10_paired_value_encodings.md)).
  Implementation: done.
  - Ledger `experiment_windows` (D4) with generator checks,
    `Detail::canWriteExperiment` and a separate codec experiment builder and
    parser; `Rtu::essExperimentValidator()`.
  - Soft limits promoted (D10): reviewed FC10 `0x0037/2` and `0x0039/2` at
    `0x0019` = 0, typed setter `driver set positive-limit|negative-limit`,
    decoded DRIVE reads, caps `limit_pair_writes`.
  - Nonzero home offset for method 35 with stored auxiliary 6 at `0x0019` = 0
    (`home ... zero|OFFSET`, home `offset` fact); `stated_offset_required`
    replaces `stored_offset_nonzero`; auxiliary 3 refused.
  - Experimental image only: `driver experiment` for the PT experiment
    windows. Harness: `bench_pairs.py` (`paired-values`) and the soft-limit
    restoration route from image level 10.

  Hardware, 19 November ([report](reports/2026-11-19_wired_bench_10_paired_value_encodings.md)):
  P1, P2 and P4 PASS (acknowledged and read back on drives 1, 2, 4; storage
  only for the PT pairs). P3 FAIL against the expected swap at order 1: words
  store, but position and active-target words did not change within the power
  cycle (P3D). E1 unambiguous at order 0. E2: auxiliary 3 keeps the running
  coordinate, contradicting end = offset. E3: limits stop at +332/-332 with
  `0x0007` bits 5/6. R10 PASS on the production image.
  Handed on: soft-limit enable (11); auxiliary 3 and other choices, switch
  methods with an offset, method 35 completion from a homed state (12); PT
  target promotion through W0 (13); order 1 after a save and restart (17).
- [x] Promote the sixteen stored PT target pairs. Storage is measured (wired
  bench 10 P2-P4). Implementation (wired bench 13): the sixteen windows are
  reviewed FC10 windows; `segment position N set target VALUE` writes the
  target alone at `0x0019` known 0, 0..`0x0FFFFFFF`; negative targets refused
  before TX; the experiment windows, builder, validator, route and build flag
  removed. Hardware: W0a order 0 on drives 1, 2 and 4; the promoted setter
  wrote the P1/P9 tables and the [0,5000] restoration on the production images
  and the records moved their written targets
  ([wired bench 13](reports/2026-11-19_wired_bench_13_pt_segments.md)). That run left
  the sign open. W0b did not run in wired bench 13 (D15: no drive-side stop on a
  free terminal). Signed ([wired bench 21](reports/2026-12-10_wired_bench_21_signed_records.md), 10 December 2026): the `pt2-deadman` layout
  freed X3 for a dead-man stop; W0b (-200) moved -201, -200 and -200 and W0c
  (-70000) -70002, -70001 and -70001 on drives 1, 2 and 4, so the target is
  two's complement. Implementation: -`0x0FFFFFFF`..`0x0FFFFFFF` admitted,
  outside refused `invalid` before TX, the arm and execution checks take the
  sign. Phase D on the promoted image: P11 (drive 1 records -400·N) moved
  -399..-3201 8/8, P9s (drive 2 at -400·N in a group of 1, 2, 4) 24/24, no
  -1500/+1500 sentinel ran (P3s), `absolute` still refused (P2r).
- [x] Admit soft-limit enable (`0x0018` = 1) in production (prompt 11).
  Implementation: done in [wired bench 11](reports/2026-11-19_wired_bench_11_limits.md): enable route from
  a published home 35 reference or, since wired bench 12, an implemented
  moving method with auxiliary 7 (`soft-limits`, `reference` facts), a checked
  order-0 pair read and the `0x4EEA`/`0x0029` ledger record; soft-limit state
  known disabled / bound / unknown for moves, velocity, homes, arms and group
  members; host endpoint check while bound. Hardware: S1-S4, S6, S7 PASS on
  drive 4. Open: S5 and L5b, own row below.
- [ ] Wired bench 11 L5b and S5 drive responses remain unobserved.
  [Function 7 tests](ess_input_start.md#starting-away-from-a-limit)
  cover both signs on 1, 2 and 4. L5b needs a second ON while a limit
  is held. Active input and overlap checks refuse it. S5 requires a
  flagged baseline after homing. Arming requires disabled soft limits.
  A flag first observed after arming gives DRIVE_FAULT. Keep both
  exclusions and the existing protection.
- [x] D22 keeps `0x0019` = 1 refused for typed pair writes. Measured: within one power cycle
  it changed no position, target or offset interpretation (wired bench 10 P3,
  P3D, E1); after a save and restart drive 1 reported its position words low
  word first ([owner session 2](reports/2026-12-05_owner_session_2.md), 5
  December 2026). Every typed pair write (moves, native commands, profile
  builder, home offset, limits, stored targets) refuses order 1 before TX
  since standalone 04 c1. Writes and target interpretation at order 1 after a
  restart are not witnessed.
- [ ] FC10 pair atomicity and partial-failure semantics (vendor question;
  standalone 04). Not documented and not measured for any window; the library
  treats an unconfirmed pair write as unknown and never replays it.
- [ ] <a id="pair-restore"></a>Minor pair items from [standalone 04](reports/2026-11-30_standalone_04_paired_values.md#open-items):
  no deliberate asymmetric order witness for `0x0024/25`; no dedicated pair
  restore route or application failed-restore test. Stage 02 needs the
  same no-start window both ways before injecting a mismatch or lost ACK.
- [x] [D22 refusal audit](reports/2026-12-20_ess_02.md). The candidate
  console returns `unsupported`. The C++ wrapper reports INVALID_CONFIG
  with detail UNSUPPORTED. Neither transmits.
- [x] W0b stored-target sign witness. Not run in the 5 December owner session
  (fixture change). [Wired bench 21](archive/prompts/ess_wired_bench/21_signed_stored_records.md)
  gave X3 to a dead-man stop with the `pt2-deadman` layout (RAM assignments).
  Implementation of the layout: done (10 December 2026, native and harness
  tests). Hardware ([wired bench 21](reports/2026-12-10_wired_bench_21_signed_records.md)): B1 dead-man credit PASS; W0b and W0c PASS on drives
  1, 2 and 4.
- [x] Method 18's conflicting captions: implementation and bench evidence
  [standalone 05](reports/2026-12-01_standalone_05_homing.md) (1 December 2026). The firmware samples
  the positive limit; method 18 is implemented with function 2, no index.
- [ ] Collision methods -4..-1: missing trajectory and negative encoding. They
  need a mechanical stop (owner, deferred) and the vendor's negative encoding.
  The 31 implemented methods keep their qualification guards. See
  [method dispositions](ess_homing_methods.md).
- [ ] Resolve shared-start 1: firmware `0x0029` acknowledges writes to `0x0130`
  with a source-confirmed echo and keeps reading 0 (1, 10, 60 and 180 on
  16 November). Records 2 and 16 store their values. Ask the vendor; keep the
  FAIL and the setter's mismatch report. [Stored-record evidence](archive/reports/ess_release_16_2026-10-04.md),
  [rerun](reports/2026-11-16_unattended_bench_tests.md#shared-start-speed-record-1-the-4-october-fail-reproduced).
  [Wired bench 13](reports/2026-11-19_wired_bench_13_pt_segments.md) executed
  PT records 1-8 but did not run P7, so the start-speed effect on records 2-8
  is not measured (needs drive 4's Y0 = 2 timing); record 1's FAIL stands.
- [ ] Resolve output function 11 ('User defined 2'; p28 ties functions 9-11 to
  `0x004F`, but p74 defines only terminal bits 0-1) and crossmapped custom actuation. No external trigger/selector edges are synthesized by serial
  settings. [I/O contract](ess_io.md). Measured on Y0 of `0x4EEA`/`0x0029`
  (wired bench 06, D9 experiment, [report](reports/2026-11-19_wired_bench_06_outputs.md)):
  function 10 follows `0x004F` bit 1 and function 11 follows the reserved
  bit 2. Both are recorded in the ledger. Production admission was not added:
  it would need Y1 and another firmware, so both stay refused. The experiment
  admission was removed.
- [ ] Resolve the earlier collision registers 0x003B/0x003C and later collision
  values 0/0 outside documented ranges on firmware 0x0029. Keep unknown values
  raw. [Tuning evidence](archive/reports/ess_release_18_2026-10-04.md).
  Wired bench 15: `0x0122`/`0x0123` take 200 and 50 (read back) and return to
  0/0 only through the D7 exact restore of the pinned read; their effect needs
  a mechanical stop ([report](reports/2026-11-19_wired_bench_15_control_tuning.md)).
  T14 (D8) ran on 2026-12-04 through the ledger `experiment_reads` window and the
  ordinary owner (`experiment-read`): drives 1, 2 and 4 (`0x4EEA`/`0x0029`)
  answered FC03 `0x003B/2` with 200 and 50, the printed defaults, no exception
  ([report](reports/2026-12-04_ess_core_gaps.md)). That is read access evidence
  only. Still missing: the meaning of both words and their relation to
  `0x0122/0x0123` (needs a mechanical stop, owner, G3), and the write access
  (no write was tried; any write needs a new D-decision). Ordinary reads and
  writes stay refused.

## Open re-audit findings

- [x] Finish [standalone 15 software](reports/2026-11-15_standalone_15_stop_recovery.md):
  velocity poll deadlines, unsent-stop recovery, two-address escalation,
  public stop/copied results, qualified release and host accounting. All 94
  suites and exact-commit GCC/Clang/Arduino/IDF checks pass.
- [x] Run the stage 15/16 image through [standalone 14](archive/prompts/standalone/14_bench_regression.md).
  16 November: the full route matrix passes on drive 1, including stop
  escalation and a refused failed-stop release for a confirmed stop
  ([HIL regression](reports/2026-11-16_hil_regression.md)). Native faults still do not qualify real stop timing;
  release after a genuinely failed stop ran later in wired bench 16 F2
  (19 November, image Q, drive 4): release observed, enable and alarm clear
  refused `axis_conflict` until a `stop fast`, check move 199 of 200
  ([report](reports/2026-11-19_wired_bench_16_alarms_and_failures.md)).
  Later bench regressions belong to the wired bench set (01, 20).
- [x] Finish [standalone 16 software](reports/2026-11-15_standalone_16_evidence_qualification.md):
  uniform reply evidence, exact qualification lifetime, active-origin moves,
  home rate policy and bounded observation after an ambiguous trigger. Fresh
  94-suite verification and four exact-commit CI jobs pass. The nominal home
  ceiling and native range do not establish physical rate qualification.
- [x] Complete the [independent 15/16 audit](reports/2026-11-15_standalone_15_16_audit.md):
  retain deadline and recovery evidence, defer incomplete result delivery,
  enforce exact qualification expiry and check host execution/readback claims.
  Fresh 94-suite verification and all four exact-commit CI jobs pass.
- [x] Add standalone headless submission/results for velocity start, enable,
  ordinary release, alarm clear, position clear and host recovery.
  [Standalone 18](reports/2026-12-09_standalone_18_application_api.md) exports
  them with the typed reads, communication and persistence sessions, restore
  and JOG routes, input start, axis selection, host axis, cancel, host serial
  and motion profile; the console routes call the exports. 168/168 native
  suites and both firmware builds pass. Bench G2 passed on image U
  (`3b4fb17`, 10 December).
- [x] Extend per-function readiness in
  [multi-drive 04](archive/prompts/ess_multi_drive/04_input_programming.md).
  Selected axes and group members share the checked policy; verification is in its
  [report](reports/2026-11-16_multi_drive_04_input_programming.md).
  R-01's narrow active-origin refusal is corrected in standalone 16.
- [ ] Resolve K-01's endpoint/tolerance question through
  [standalone 08](archive/prompts/standalone/08_motion_measurement.md). Exact matching is
  kept (2026-12-04); a one-increment-short missed-RUNNING move stays unconfirmed
  with its last report visible (native test). Measured 15 December 2026 with
  the [bench camera](reports/2026-12-15_camera_campaign.md#endpoint-offset-e1):
  travel was near the target while the report could differ by
  one count. Open: the owner's choice between exact matching and a one-step
  tolerance (see K-01 above).
- [x] Apply the bounded cleanup in [standalone 17](archive/prompts/standalone/17_application_cleanup.md).
  Done 10 December 2026 ([standalone 17](reports/2026-12-10_standalone_17_application_cleanup.md)): blocks 1-6, no behavior change, bench regression
  on image Q PASS. Open items it left:
  - [x] R-13 `homeFirstRead` diagnostics differ from `homeReadiness`. Done
    11 December 2026 on owner agreement: each refusal below now has its own
    reason, `read_first` appears only when a fresh read could change the
    answer, and input refusals name the terminal (`homeInstallRefusalsAreNamed`;
    [CLI contract](cli_contract.md); bench check in the
    [report](reports/2026-12-11_r13_home_refusals.md)). Admission still comes from
    `homeReadiness` and the core check. Original finding (was pinned by
    `homeInstallRowsWithoutNamedReads`): an active release/stop input or a
    non-required limit gives `qualification_rejected` without a named read;
    unknown motion bits (0x80, 0x100) and input bit 0x10 give
    `qualification_rejected` while ALARM/RUNNING give `drive_not_ready` with
    "read state"; word order 2 with a stored auxiliary other than 7 keeps naming
    "read config" though a re-read returns the same value; `unknownPolarityBits`
    is not checked; minor: no attempted <= earliest <= latest check. The rule
    came from the [period B-D review](reports/2026-12-11_period_bcd_complexity_review.md).
  - [ ] Production-CRC expectations remain in host_app, the probe_app inline
    sites, probe_app_monitor_control, capture_service, traffic, runner,
    probe_console, discovery_console, discovery_test, control_settings,
    input_start_test, debug_session and the lc57/tl57 core suites; independent
    copies remain in bus_scheduling, discovery_test, reads_test and probe_console.
    Move them to `test/TestCrc.h` when those suites are touched.
  - [x] The `BusRequest` fill sites and the rest of M-12. Done 11 December 2026:
    `essStepRequest` fills the six prepared-step requests; the rest of M-12 (mass
    reformatting, the `ESS::`/`Ess::` rename) is rejected ([period B-D review](reports/2026-12-11_period_bcd_complexity_review.md)).
- [x] Closed 11 December 2026 as one admission path by design (period B-D review: the
  exports use command id 0, the selected axis only and the programmatic flag, and
  `submitPositionInterrupt` refuses a console-started original).
  Console `move`, `home`, `position interrupt` and `motion-profile stage`
  call the internal admissions (`startMove`, `startHome`,
  `admitPositionInterrupt`, `startProfileCandidate`), not the exports
  `submitMove`, `submitHome`, `submitPositionInterrupt` and
  `submitProfileCandidate`. Both use one admission path. Calling the exports
  needs the console's explicit address and the interrupt's stored-word rebuild
  resolved first. Standalone 18 handed this to 17, which did not take it
  ([standalone 18](reports/2026-12-09_standalone_18_application_api.md)).
  Owner: this backlog.

- [ ] Resolve the [2 November persistent RUNNING failure](reports/2026-11-02_standalone_14_bench_regression.md#the-failure): once in four
  interrupted moves at 1,000 increments/s, far below earlier cases. Only a
  power cycle cleared it. The [5 December R1 trials](reports/2026-12-05_owner_session_2.md)
  did not reproduce HW-01 in 24 attempts on drive 4 (image P).
  The R1 harness is in [bench_alarms.py](../scripts/bench_alarms.py).
  The cause remains open. Continuous status and supply voltage during a
  failure are missing. Additional instrumentation is deferred.
- [x] Close R-16's application home rate policy in 16. Physical rate qualification
  remains open. Stage 15's R-17 release contract permits no hidden release,
  enable or motion restart.

## Exact-drive behavior and motion evidence

The bench is user-identified ESS23-RS20, model word 0x4EEA, firmware word 0x0029.
This does not establish a universal model/firmware/DIP mapping. Small finite
positioning, normal/fast stops, selected settings and discovery have recorded
functional evidence. Since 15 December 2026 a [bench camera](bench_camera.md)
measures free-shaft angle independently of the drives; no loaded or
calibrated-torque measurement exists.

- [x] Run the short regression of delivered ESS software on the bench:
  [standalone stage 14](archive/prompts/standalone/14_bench_regression.md), finding Q16.
  [Result](reports/2026-11-02_standalone_14_bench_regression.md): routes pass; one failure below stays open.
  The recorded USB device returned on 2 November. The latest image and ending
  state are in the [bench guide](hardware_bench.md#latest-recorded-image-and-settings).
  Stage 14 is COMPLETE and archived (8 December); the low-rate persistent
  RUNNING failure (HW-01) stays open in its own row. Its bench work moved to the
  [wired bench set](archive/prompts/ess_wired_bench/README.md): 01 ran the short
  regression on the wired fixture on 18 November
  ([report](reports/2026-11-18_wired_bench_01_baseline.md)); prompt 20 owns the
  full regression and the NOT RUN stage 14 items (position interrupt, homing
  auxiliary 7 and homes 33-35, changed-candidate staging, start-speed relation).
- [x] Admit the setters and `motion-profile stage` on connected terminals
  through explicit facts ([wired bench 03](archive/prompts/ess_wired_bench/03_connected_terminal_setters.md)).
  Implementation: done. Start speed, homing auxiliary, the profile stage and
  the two tuning experiments take the passive path or four CONFIGURE records,
  DRIVE fields CONFIGURE records, segment records SEGMENT records; refusals the
  records decide name `input_facts_required`, `input_facts_stale` or
  `input_active` before TX. Harness `install_input_facts` and
  `--input-facts configure`. Hardware: 18 November
  ([report](reports/2026-11-18_wired_bench_03_connected_setters.md)), S01-S13
  PASS on drives 1 and 4 (stored-value evidence only), and 01's B11 and the
  specified B08 staged group moves PASS with restoration through the stage.
- [x] Wired-bench harness: interlock, run folders, results and restoration
  from the baseline ([wired bench 04](archive/prompts/ess_wired_bench/04_bench_harness.md)).
  Implementation: done. `scripts/bench_records.py` (interlock with the
  line-isolation truth table, declaration agreement, `before_flash_check`, run
  folders, `result.json`, the two-result checker, baseline comparison,
  restoration planning and restoration through ordinary setters, capture and
  re-baselining, correlation) and the `input-map`, `y0-map`,
  `baseline-compare`, `baseline-capture` and `restore` scenarios. Hardware:
  19 November ([report](reports/2026-11-19_wired_bench_04_harness.md)), H01-H09
  PASS on the prompt 03 Arduino image, H01 and H08 at the default after
  decision D14 (ordering as the primary guard, 1000 ms read-age backstop; the
  earlier 300 ms default was measured unreachable at 419-424 ms). Prompt 08's
  trigger applies the same rule and bound. Bench evidence of L3 (named running
  member) belongs to prompt 07: on the bench the running member's own `io read`
  is refused during its operation (`axis_conflict`), so prompt 07 named it with
  its `io read` from just before the operation (only reads or its own motion in
  between, 10 s bound) and ran every stop-input pulse through that row.
- [x] Measure the input status mapping and the input filter
  ([wired bench 05](archive/prompts/ess_wired_bench/05_status_mapping_and_input_timing.md)).
  Implementation: done. Core and application admit a polarity change with
  UNKNOWN mapping on any terminal whose previous and final function are 0
  (connected terminals still need facts and confirmed replies); the application
  record `RECORDED_INPUT_MAPPINGS` (`IoStatusRecord.h`, console token
  `recorded`, `copyRecordedInputMapping`, refusals `mapping_not_recorded` and
  `mapping_contradicts_record`); the input-filter experiment admits
  `MEASURED_INPUT_FILTERS` {0, 1, 2, 3, 5, 10, 20, 50}; harness scenarios
  `status-mapping` and `input-timing`. Hardware: 19 November
  ([report](reports/2026-11-19_wired_bench_05_status_mapping_input_timing.md)): the status bit is the
  level after inversion on X0-X3 of drives 1, 2, 4 at function 0 and PIN
  (24/24, model `0x4EEA`, firmware `0x0029`); the filter is a debounce of about
  2.5-2.6 ms per unit (100 suppressed 200 ms pulses and left the set); M05/N01
  pass on the record image; all 573 baseline fields equal at the end. Output
  status mapping stays with 06; the 10 ms rule needs a latched input function
  (07, 09); filter persistence 17.
- [x] Measure drive 4's Y0 output functions and deliver the homing/JOG
  restore routes ([wired bench 06](archive/prompts/ess_wired_bench/06_outputs.md)).
  Implementation: done.
  - An UNKNOWN-mapping output polarity change is admitted only for an
    either-level load.
  - `RECORDED_OUTPUT_MAPPINGS` (Y0 `after`) and `recorded` for output facts.
  - `home restore` and `velocity restore` (`restoreHomingParameters`,
    `restoreVelocityParameters`): exact snapshot words through `0x0031/6` and
    `0x001D/3`, no start, readback, no resend; the first snapshot is pinned.
  - A `release` is observed as long as a configured stop.
  - The `outputs` harness scenario.

  Hardware, 19 November ([report](reports/2026-11-19_wired_bench_06_outputs.md)):
  O1-O11 PASS. `0x0009` is the level after inversion. The set and clear events
  of functions 1-5 are in [ESS I/O](ess_io.md#measured-output-behavior-wired-bench-06).
  With brake function 5 the drive reports RELEASED 1.33-1.34 s after a
  release. Both restore routes made one round trip on drive 4.
  Drive 4's homing words 35/60/30 left in RAM were reloaded by the owner's
  power cycle on 19 November (`baseline-compare` 573/573 equal,
  [bench guide](hardware_bench.md)).
  Handed on: the alarm-5 no-reply interval (measured in 16); `home 35`
  completion from a homed state (12, then 20) and the brake report delay (16),
  neither run, own rows below. Y1 and the outputs of drives 1/2 are not
  measured (wired input row below).
- [ ] Find the setting behind the brake function 5 delays on drive 4
  (`0x4EEA`/`0x0029`). With Y0 = 5 the drive reports RELEASED 1.33-1.34 s
  after an acknowledged release, against the first poll without it (wired
  bench 06 O8), and acts on a release input only after about 1.3 s held: a
  200 ms pulse switched the brake output off and left the motor enabled (wired
  bench 07 R2a FAIL, [report](reports/2026-11-19_wired_bench_07_stop_release_inputs.md)).
  Wired bench 15 T7 found that the brake edge does not track the lock time
  `0x0107`. Handed to wired bench 16, which did not run it; no later session
  did. Owner: this backlog.
- [x] Observe the `home 35` Y0 output from an already-homed state. See
  [wired bench 06 O7](reports/2026-11-19_wired_bench_06_outputs.md) and
  [O7h](reports/2026-12-15_existing_bench_leftovers.md). After the first
  session failed its restoration check, the rerun on drive 4 recorded a
  12.70–12.73 ms off pulse in each of five homes. Final state was HOMED
  and stationary at 0. Serial observation ended at `observation_limit`.
  The HOMED bit duration and serial renewal remain open in
  [stage 04](prompts/ess_driver/04_homing.md).
- [x] Declare the fixture wiring at boot ([wired bench 02](archive/prompts/ess_wired_bench/02_fixture_wiring_declarations.md)).
  Implementation: done. A validated board table (`BoardPins.h`, menuconfig)
  applies at boot, after `useaddr` and to new group members, with visible
  sources and a separate immutable board declaration; an invalid table makes
  every declaration unknown. Hardware: 18 November
  ([report](reports/2026-11-18_wired_bench_02_fixture_wiring.md)), W01-W09 PASS
  on the Arduino image and the table parity check on the native IDF image, both
  built from the uncommitted prompt 02 tree on `5dbcaa1`. Named refusal reasons
  for connected-terminal setters followed in wired bench 03 (settings routes
  only; `io set`, own row below).
- [x] Name the refusal reason of `io set` on a connected terminal (wired bench
  02 W05). The core returns `IO_EFFECTS_REQUIRED`, but the console reply
  carries only `invalid`: `io` is not in the named-reason list of
  `Console::action` (`examples/probe_cli/ProbeConsole.cpp`), and wired bench
  03 named reasons for the settings routes only
  ([wired bench 02](reports/2026-11-18_wired_bench_02_fixture_wiring.md)).
  Owner: this backlog. Done 14 December 2026: the reply stays `invalid` and
  adds `reason` (`wiring_unknown`, `assign_facts_required`, `_stale`,
  `_differ`), `purpose` `assign`, `read_first` and `terminal`
  (`testConnectedTerminalNeedsAssignFacts`, `testIoSetNamesOutputTerminal`).
  Bench on image `07b0f65`: `assign_facts_required` and `_differ` on x1 of
  drive 1, no TX ([bench 14 December](reports/2026-12-14_d21_named_refusals_bench.md)).
- [ ] Distinguish supply transients from internal firmware failure in the
  reproduced reset-like loss of volatile settings (Q04). The vendor question
  remains open. Additional supply instrumentation is deferred.
  The [5 December R3 trials](reports/2026-12-05_owner_session_2.md) did not
  reproduce it in three Q04 moves or the 500/500 control. Failure occurred both above
  and below 200,000 command increments/s; ramp comparisons narrow the case but
  do not identify its cause. [Boundary experiment](reports/2026-10-07_rate_boundary.md).
- [ ] Resolve persistent RUNNING and normal-stop failure at the recorded high
  speed/subdivision combinations. Wired bench 16 R2 (drive 4, named limits case
  `q05`) reproduced it: 51200/100/900/12800 persisted RUNNING 6 of 6 times
  (Y0 running stayed on, arrival stayed off) until `stop fast`; 2000 rpm
  completed 3 of 3 ([report](reports/2026-11-19_wired_bench_16_alarms_and_failures.md)). The camera (16 December 2026) shows the
  shaft at 90 degrees, then creeping about 1 degree/s while the drive reports
  RUNNING at 900 rpm, until `stop fast`. Obtain firmware mapping/update information
  and vendor clarification of the datasheet's 'MAX. INPUT FREQUENCY 200KHZ' row,
  which names no input, and its applicability to serial positioning. [Completion investigation](reports/2026-10-07_position_completion.md).
  The conservative [position defaults](reports/2026-10-07_position_limits.md)
  do not repair or universally qualify the drive firmware.
- [x] Keep position moves out of the late `stop normal` creep of firmware `0x0029`
  (HW-14): default rate ceiling 50,000 increments/s, rechecked on the bench.
  [Stop normal study](reports/2026-11-04_stop_normal_rate_ceiling.md).
- [x] Wired bench 16 audit (aud-20261119-210004-f55a5f): F1, F3 and F4 done
  (15 December 2026). F1: `MoveProgress::positionLimitsCase` carries the
  install the move was admitted under (empty under the core defaults; an
  interrupt replacement keeps its original's case). F3: the
  release-after-failed-stop negative tests submit valid current facts and get
  `QUALIFICATION_REQUIRED` from stop eligibility alone; a positive control in
  the same fixture sends one release frame. F4: staging and moves above an
  installed ceiling are tested (`stageAndInstalledCeiling`). The route tests
  found that a selected-axis input start (`arm position xN ...` without
  `group`) staged through the selected move and took the install; it now
  keeps the core defaults as documented (`prepareSelectedMove` applies the
  install only for a selected move or `position stage`). Route tests:
  `testSelectedStageKeepsDefaultPositionLimits` (input_start_app_test),
  `testGroupMoveKeepsDefaultPositionLimits` (group_app_test) and
  `homeKeepsDefaultsUnderPositionLimits` (qualification_routes_app_test).
- [ ] Ask the vendor about that creep above about 60,000 increments/s and whether
  newer firmware fixes it. The question is prepared, not sent:
  [vendor bundle](reports/2026-11-19_wired_bench_16_vendor_bundle.zip) (wired
  bench 16 reproduced the creep on drive 4: subdivision 4000, 2000 rpm, a
  `stop normal` 371.1 ms after the start frame; the release after the failed
  stop ended it). Velocity mode (wired bench 14 C3, drive 2,
  subdivision 6000, 50,000-100,000 increments/s): 160 runs with `stop normal` at
  0.9 of a 500 ms ramp and at constant speed showed no creep and no alarm
  ([report](reports/2026-11-19_wired_bench_14_velocity_jog_pv.md)); the position
  ceiling stays 50,000 (its late-stop matrix was not rerun). Raising the ceiling needs a fix or a rerun of the
  late-stop matrix on the new firmware. Camera, 16 December 2026: the creeping
  try ended 11.23 turns out for a 10-turn move (drive +45079 at subdivision
  4000); the overshoot is physical.
- [x] Wired bench 16 F3: end the HW-14 creep (a drive still moving after a
  failed stop, with no pending operation) by an input stop, X3 = 6, then F1
  again ([report](reports/2026-11-19_wired_bench_16_alarms_and_failures.md)).
  Done 15 December 2026 on drive 4 with the interlock's failed-stop row S: F1
  reproduced the creep; in F3 the input stop ON 0.532 s after the failed
  stop's terminal ended it (RUNNING clear and position held 6-7 ms after the
  ON, rising 50-55 steps/s before it). A verdict defect (entry row instead of
  the member's row) was fixed in `124fead`
  ([report](reports/2026-12-15_existing_bench_leftovers.md)).
- [x] Discovery past a silent address: `past-silent` (one tuple, one bounded settle per silence, late bytes end the scan, explicit recover/restore/finish boundary); native and harness tests; bench PASS on 1, 2, 4 with 3 and 5-8 silent ([wired bench 19](reports/2026-11-23_wired_bench_19_multi_drive_remaining.md)).
- [x] Group absolute plan after a group stop refused `unavailable` (wired bench 19 G3). Resolved in [wired bench 20](reports/2026-11-26_wired_bench_20_soak_regression_closeout.md): the first member read about 78 ms after the stop terminal can show RUNNING clear with a late speed word; that sample revoked the member's coordinates (origin cleared, generation +1) and the return plan was refused `absolute_not_ready`. Firmware `6fa5512` gives group members the selected axis's `motionObservationPending` guard (`testLateSpeedWordAfterGroupStopKeepsMemberOrigin`); the harness waits for settled stop evidence (`6544bf7`) and compares endpoints as signed 32-bit differences (`17f13c2`). 8/8 group stop fast on image H; K1 8.53 h with every group stop case.
- [x] Review F1 (wired bench 20 stage c): the historical axis-conflict `alarm-clear` witness (wired bench 15 F3) accepts any alarm with RELEASED, speed 0 and two equal positions. Narrow it to the measured state and exclude conflicts left by a failed stop. Done 14 December 2026: the witness needs alarm 5 and motion word exactly 28 (wired bench 15 and 16 G1), and an uncertain finite move among the open conflict's causes; a conflict left only by failed stops or other actions is refused `axis_conflict`. The measured order (uncertain move, then a failed `stop fast`) is still admitted. Tests: `testAlarmClearAgainstHistoricalConflict` (failed stop alone, alarm 1, motion 24 and 30 refused), `move_app_test`, `failedStopForRelease`. Bench on image `07b0f65`: the G1 sequence on drive 4 is still admitted after the second fresh read ([bench 14 December](reports/2026-12-14_d21_named_refusals_bench.md)).
- [ ] Input-start audit (wired bench 20, aud-20261126-200547-a0cd64): A2-F6, A2-F12 and A2-F14 fixed, A2-F5 partly, A2-F2 fixed in code. [15 December](reports/2026-12-15_camera_campaign.md) covers A1, B1 and P1 on `b3571ab`. A2-F6: a failed SHOW marks the view not ready (no release or aux1 loss taken from it; debug overwrites still count); arms commit from the preflight's ready SHOW and a position arm leaves staging only after a ready view; any ON that does not return OK with a ready view showing the output on ends `trigger_port_failed` (source `port_failed`, no second ON, OFF sent, a confirmed OFF records its time only) and expires the members' state; the output going off is not taken as a stop of an edge-started run (`testPortFailures`, `testOnFailureAfterEdge`, `testShowFailureAfterPreflight`, `testDebugOverwriteWithoutShow`). A2-F12: `absolute-by` refuses `target_out_of_range` on overflow (typed API; the console caps the value). A2-F14: a refused node restore keeps the previous attempt's view, error, operation ID and evidence. A2-F5: arm preflight refuses `no_mosfet_for_terminal`; tests over selector permutations and velocity function/terminal combinations not taken (correct by construction). A2-F2 done 15 December 2026: before the ON, each member row reads its mode word (0x0050, or 0x0051 for PV; none for velocity) and its armed words (0x0021/5, the PT record 0x0060 + 6(n-1)/5, JOG 0x001D/3 or the PV record 0x00C0 + 3(n-1)/3), then 0x0040/5 and 0x0006/7 as before. A silent or unreadable read refuses L1 and a value that differs from the armed one refuses L4, both before any port change; rows report `stored_known`, `mode`, `stored` and their age (`testTriggerRereadsMemberWords`). This also covers a drive restart between arm and trigger, which D14 does not. The trigger now reads mode and stored words before the final I/O and state checks to keep the pre-edge interval bounded. Preserve the separate endpoint failures. A2-F1, A2-F3 (comment), A2-F8 (further window), A2-F10 fixed. The A2-F8 remainder is fixed in code (2026-12-04): `STOPPED` keeps the stop observation and the result reports `start` (`observed`, `unconfirmed`, `not_evaluated`, `none_seen`) from the witnesses; a stop recorded while armed refuses the trigger before any port call and concludes `stopped` instead of running to the deadline; native core, owner and console-parity tests cover a stop before any start evidence, after a witnessed start and during an incomplete window, and the speed tail at the deadline. Bench (image N, 2026-12-04): wired case A12 PASS (serial stop while armed: `stopped`, start `not_evaluated`, later trigger refused `not_armed` with no bus traffic, drive 4 unchanged); `start_relative`, `stop_input` and `group_stop_armed` PASS. The L4 refusal of a trigger racing the conclusion: wired case A13 PASS on image N ([owner session](reports/2026-12-04_owner_session.md)).
- [x] Review F6 (wired bench 20 stage c): member mode and PT record publication now require the member's admission generation and operation-ID ordering (`record.memberGeneration`), tested with a DRIVE update between a member read's steps.
- [x] Path 2 review question (wired bench 20): the firmware refuses an action, a stop included, to an address with no checked reply since the last selection change or restart (`unavailable` before TX); the harness binds such a drive with one read before a safety stop. Decide whether stops should be admitted to any configured address. Done 14 December 2026 (D21): a stop to the selected axis, a `group set` member or a board-table address needs no checked reply; other actions and other addresses keep the gate. The stop is never replayed. The harness keeps its one-read fallback for older images and unconfigured addresses. Native test `stopToConfiguredAddressWithoutReply`. Bench on image `07b0f65`: stops to 2 and 4 right after boot accepted and observed; address 3 `unavailable` ([bench 14 December](reports/2026-12-14_d21_named_refusals_bench.md)).
- [ ] Wired bench 19 audit remainder: F6 the broadcast-trial route and read-only
  link check, built before the owner-return B/K runs. Done 15 December 2026: F8,
  the counting points are documented on the counters (`RtuRunner.h`,
  `RtuBusOwner.h`) and in [runner](runner.md); F9 in the harness, G1 verdicts
  carry per-mode start-TX spread, RUNNING-bound spread, duration and per-member
  running-after-TX distributions (missing timing is indeterminate) and G2 PASS
  requires `invalid` before TX with the documented target; F3, R1 restores and
  reads back each drive's profile words before forgetting the snapshot and
  selecting the next drive. Bench 15 December 2026: G1, G2 and R1 (group move
  first) PASS ([report](reports/2026-12-15_existing_bench_leftovers.md)).
- [ ] Broadcast trial route and read-only link check (wired bench 19 items 5-6), then B1-B5 and K1 with the owner (multi-drive 07, lost first byte at address 3, fail-safe bias).
- [ ] Bound enable settling time (HW-15) across start types and firmware.
  Keep enable after release separate from enabling an already enabled
  drive and from clearing a latched alarm. Wired bench 16 A3
  (drive 4) measured a start ignored at 0.59 s after the clear's
  acknowledgement (3 of 3) and acted on from 0.91 s; accepted alarm-clear bytes
  now start the same 1 s wait (implementation and hardware done for that case). The 1 s
  window is a margin over that one measurement ([console](console.md)).
  E1S covers the position part of wired bench 19 E1.
  Implementation done 15 December 2026: `ApplicationOptions::enableWaitMs`
  (100-2000 ms, default 1000) is set at build time by
  `MOTORCONTROLRS_ENABLE_WAIT_MS` on Arduino and ESP-IDF and reported by
  `version` `enable_wait_ms`. Harness case `input-start-single --cases E1S` refuses
  before any write unless the image's wait is at most the smallest delay, then
  sweeps 0.2-1.0 s on drives 2 and 4 (released then enabled, and an enable to
  an enabled drive). E1S ran 15 December 2026 on a 200 ms image: from released,
  input-started position moves were ignored up to 588/581 ms after the enable
  acknowledgement and started from 676/680 ms (drives 2/4); an enable to an
  enabled drive started at every delay (smallest 368 ms). The 1000 ms default
  stays (about 0.32 s margin)
  ([report](reports/2026-12-15_existing_bench_leftovers.md)).
  [Stage 03](reports/2026-12-21_ess_03.md) observed drive 4 home and
  velocity starts with the default wait. Shorter waits and drives 1
  and 2 for those starts remain unqualified.
- [x] Establish feedback sign/source/scale, arrival precision and actual
  speed/ramp behavior using correlated independent shaft measurements.
  Measured 15 December 2026 with the bench camera on free shafts at subdivision
  1000 ([camera campaign](reports/2026-12-15_camera_campaign.md)): +1000 steps
  is one counter-clockwise turn facing the shaft (slope 0.9995-1.0004); the
  reported position followed the shaft at release and enable. D1 measured
  near two turns on drive 4. That does not explain the earlier delta 99 in
  the [platform audit](archive/reports/ess_release_25_26_audit_2026-10-05.md).
  Cruise speed was 0.992–0.9998 of the command. In these cases ramp time
  in ms tracked `0x0021`. Scale and completion rules are
  unchanged. Not established: what raw algorithm 3 means (vendor).
- [x] Camera tests left at dusk on 15 December 2026: velocity-mode ramps
  (`0x001E` and `0x001F`), JOG and PV speed, creep and failed stops (HW-14, q05), A11e,
  start spread of group moves and a soak. Done 16 December 2026
  ([second day](reports/2026-12-16_camera_campaign_2.md)): the `0x001E` and `0x001F` words
  tracked acceleration and deceleration time in the sampled profiles.
  The camera recorded HW-14 overshoot and q05 creep. The
  staged plans showed less start spread than sequential plans. The 60-minute K1 soak passed and
  the camera agreed with every standstill read but one frame-gap change. Found
  and fixed: `driver set` refused after our own confirmed write (`9195812`,
  native regression, bench rerun 3 of 3); in the harness, PV6 must run alone,
  `bench_multi` sent unsigned positions as origins, and camera `compare` now
  marks changes with a frame gap.
- [x] Map a physical acceleration to the ESS ramp words. Done 16 December
  2026 for velocity: `VelocityRamp::ACCELERATION` with `rampRounding`,
  `prepareVelocityAcceleration` and `ESS_RS::rampWord` (word = 1000 x |rounded
  rpm| / rpm/s, 1..2000, EXACT by default), the `ramp-time` fact and the
  console `accel ACC DEC UNIT [ramp-round MODE]`
  ([velocity guide](ess_velocity.md#acceleration-ramp)); native and harness
  tests; three runs on drive 2 ([bench](reports/2026-12-16_acceleration_ramp_bench.md)). Moves keep native ramp words: `MoveRequest` has no acceleration
  policy (open, not needed by any current consumer).
- [ ] After R2 on drive 4 at subdivision 51200, absolute moves landed
  8–10 counts low. After release and enable the measured discrepancy
  was 0–1. A subdivision round trip alone did not reproduce the larger
  error ([camera report](reports/2026-12-16_camera_campaign_2.md#r2-and-the-drive-4-absolute-offset)).
  The internal command position was unavailable. Keep the mechanism
  and recovery open under q05.
- [x] Minor: a settings write that the core refuses for stale settings
  (`STALE_SETTINGS`) replied `invalid` with no reason. Done 16 December 2026:
  it adds `reason` `settings_stale`, `purpose` `configure` and the group's read
  in `read_first` ([CLI contract](cli_contract.md#settings-input-facts));
  native regression in `driver_app_test`.
- [ ] Qualify physical angle/travel equivalence, origins/device clear
  and loaded mechanisms separately from pure conversions. Free-shaft angle and
  travel equivalence and the repeatability of homing methods 33 and 34 (within
  0.66 degrees) are measured by the camera (15 December 2026). Direct-positioning
  negative targets and signed feedback are bench-verified on firmware `0x0029`
  (3 November 2026). For signed stored targets see [wired 21](reports/2026-12-10_wired_bench_21_signed_records.md).
  Home offsets have order-0 evidence for method 35 with auxiliary 6 and
  [method 20](reports/2026-11-19_wired_bench_12_switch_homing.md). Linear travel needs a mechanism.
- [ ] Qualify switch homing on actual fixtures, dynamic stop latency and external
  input/output activation/precedence. Methods 33/34/35 and stop during a search
  have free-shaft evidence from 2 November. This does not qualify switch methods
  or independent shaft motion. Unwired terminals are not disabled assignments.
  Stop latency and precedence of input functions 4-6 were measured in
  [wired bench 07](reports/2026-11-19_wired_bench_07_stop_release_inputs.md)
  on drive 4 (and drives 1, 2, 4 for group moves): function 5 stops with the
  configured deceleration, 6 directly, 4 releases and outranks a serial enable.
  An entire stop pulse between home polls is covered in simulation only.
  A timed drive trial without extra reads is open. S4 saw the pulse and
  H7 used a serial stop. The switch methods ran in 12.
  Limit inputs 2/3 were measured in [wired bench 11](reports/2026-11-19_wired_bench_11_limits.md) on drive 4
  (V-01 observed both stored functions with no intervening I/O write)
  and group members 1, 2: a limit stops motion toward it, motion
  away runs on, `0x0017` 0 decelerates and 1 stops directly, no flag, alarm or
  recovery. Starts are refused while a limit reads active (both directions).
  Open: drive-decided away starts (L5b). [Wired bench 12](reports/2026-11-19_wired_bench_12_switch_homing.md) ran every branch
  of the switch methods 1-14, 17 and 19-30 on drive 1 with host-driven switches
  (emulated edges with a bounded position error; no real sensor) and L8. Open
  from it: the dead-man stop (D0) and the home start input (H10) were not run;
  physical switch qualification stays open.
- [x] Wired bench 11 on drives 1 and 2: bench step 1's repeats of L1, L3 and
  S4 with polls only ([wired bench 11](reports/2026-11-19_wired_bench_11_limits.md)).
  V-01 for X1 on drives 1 and 2 passed on 9 December ([owner session 3](reports/2026-12-09_owner_session_3.md)):
  after a power cycle with no I/O write, X1's stored positive-limit function
  stopped +4000-step moves at 1600 and 1610 with `LIMIT_INPUT`. Done 15 December
  2026: L1, L3 and S4 PASS on drives 1 and 2 (S4 also with `0x0017` = 1), after
  an evidence-headroom fix (`4d26aeb`). In two tests after L1, drive 1 did not
  start on the first PV trigger (PV6 below)
  ([report](reports/2026-12-15_existing_bench_leftovers.md)).
- [x] The shared-output interlock (`bench_records.interlock`) computes missing
  declaration and input-agreement reads at ON time. During an accepted move
  those reads are refused `busy`, so the relay stays off while the move runs on
  (9 December `v01_r3`, [owner session 3](reports/2026-12-09_owner_session_3.md)).
  Callers that pulse during a move must compute both first, as `v01.py` does;
  make the interlock refuse clearly instead. Minor, harness only. Done 15
  December 2026: a missing session check while an operation is pending, or while
  a named member holds the axis, refuses the ON before anything is sent (row L1,
  `session_checks_missing`, the missing check and the cause named); callers that
  compute both first are unchanged.
- [ ] Qualify position start-speed scaling, activation timing and persistence.
  Write/readback, restoration and the relation latch passed on 2 November.
- [x] Qualify the homing behavior of auxiliary choices other than 0, 6 and 7
  (prompt 12). All twelve choices are written and read back on drives 1, 2 and 4
  ([unattended bench tests](reports/2026-11-16_unattended_bench_tests.md)).
  Wired bench 10 admitted 6 with method 35. [Wired bench 12](reports/2026-11-19_wired_bench_12_switch_homing.md) admits 0-11 with
  moving methods and ran method 20 with every choice at offset 0 and ±2000 on
  drive 1; the measured coordinate per choice is in its report (H8, H9).
- [x] Record separate hardware evidence for velocity and position-clear
  qualification routes: finite +60 rpm velocity with both stop endings and the
  qualified zero clear on drives 1, 2 and 4 ([HIL regression](reports/2026-11-16_hil_regression.md)).
- [ ] Qualify physical ramp/acceleration mappings before broadening velocity
  claims. The two's-complement negative speed is verified on drives 1, 2 and 4
  ([unattended bench tests](reports/2026-11-16_unattended_bench_tests.md#negative-velocity-image-a)); the `negative` fact
  stays a caller statement. Same-endpoint in-motion speed changes remain
  unavailable; bare speed writes are not proven smooth updates. Wired bench 14
  ([report](reports/2026-11-19_wired_bench_14_velocity_jog_pv.md)): the
  velocity limits record, the qualification cell and the promoted-table raise
  are delivered (legacy +-60 rpm, 1..1000 ms by default); ramp mapping measured
  on drives 1 and 2: the ramp to full speed took the ramp word in ms at 60 rpm
  (100, 300, 500) and at 120-3000 rpm (500), with `0x0020` not used as an
  initial velocity; the camera measured the rule on 16 December 2026 and the
  velocity ACCELERATION ramp uses it. Phase C on drive 2: 120-3000 rpm x ramps
  100/500 x signs (72 runs), 300 rpm for 10 s, 160 C3 creep runs and two
  deceleration-2000 stops all passed. Open: promoting the passing cells into
  the table (a separate change with its evidence).
  [Live-speed review](archive/reports/2026-10-06_rounding_and_live_speed.md).
- [ ] <a id="filter-review"></a>Wired bench 15 audit (aud-20261119-192929-39603c): F6, F7 and F8 done (15
  December 2026); F9 open. F7: a change whose group found every pin slot
  taken refuses `pin_required` before TX. F8: a bus-owner test of a D7 exact
  restore after a lost ACK (refused before TX until recovery and a fresh
  checked read, then one FC06 with readback; the test logs every transmitted
  frame: the forward write once, the restore once, then its readback). F6:
  `DriverPrerequisites::restoreSourceId` names the read the application chose
  (the console passes its pin's operation ID); an exact restore whose source
  is another read, or whose source timing is malformed or later than now, is
  refused `RESTORE_SOURCE_REQUIRED` before TX (`exactRestore`,
  `collisionExactRestore`). No age limit applies to the source. Open: F9
  whether the input filter should again need a starting value in its set
  (owner decision)
  ([report](reports/2026-11-19_wired_bench_15_control_tuning.md#after-the-audit)).
- [ ] Resolve effective-current limits/percentage denominator and qualify
  torque, encoder, lock, filtering, gains and collision effects. Peak current
  is not an effective-current conversion; no universal tuning default follows.
  [Control evidence](archive/reports/ess_release_17_2026-10-04.md).
  Wired bench 15 ([report](reports/2026-11-19_wired_bench_15_control_tuning.md))
  admitted listed `0x0103`/`0x0106` rows and the D7 exact restore, measured the
  arrival time (about 1 ms per unit), found no serial-move effect of the arrival
  window, pulse filters, current-loop and LA gains at +-25 %, and found that the
  brake output does not follow the lock time. Still open: the percent base and
  effective-current ceiling, algorithm changes (T10, T11), the encoder change
  (T12: FAIL on 5 December, [owner session 2](reports/2026-12-05_owner_session_2.md); encoder resolution 2000 in RAM
  made drive 4 hunt with RUNNING reported; encoder changes are refused again,
  only the exact restore is admitted), current, torque and bandwidth (instruments).

## Transport, endurance and platform qualification

- [ ] Other host tuples and the 5 December bus faults
  ([owner session 2](reports/2026-12-05_owner_session_2.md),
  [bus faults](reports/2026-12-07_bus_faults.md)). Mismatched probes
  reproduced the early `E2` with all drives at 115200. Drive 1 RX errors
  were seen while drive 2 was at 38400. The sender and cause of those
  errors were not established. Keep all drives on one tuple. D17 adds
  the ESS 8N1 38400 first-reply gap (912 µs, measured
  replies at 1.28-1.30 ms). D20 (9 December) gives every format at 115200 the
  304 µs gap: at 8E1 the drives answered 420-595 µs after TX end, and t3.5
  refused every reply ([owner session 3](reports/2026-12-09_owner_session_3.md)).
  115200 8E1 PASS on drives 1, 2 and 4 (probes, tables, idle); 8O1, 8N2 and
  the route back to 8N1 PASS on 10 December, first replies 416-609 µs
  ([owner session 4](reports/2026-12-10_owner_session_4.md)). Other tuples keep t3.5 until measured. 38400 8N1 with D17 passed on drives 1, 2 and 4 together (image R:
  15/15 probes, tables, 1 s velocity runs, saves, route back; 0 RX errors).
  Ten-minute soaks at 115200, 38400, 19200 and 9600 8N1 (all drives on one
  rate) passed with 0 failed frames and 0 RX errors; replies come about five
  characters after the request, so 19200 and 9600 pass with t3.5.
  Longer matched-rate tests remain open. No capture identifies the
  source of the ten-minute stream without host TX.

- [ ] Resolve HW-12 and repeat overnight qualification on the shared USB-driver
  image. The 2-3 November run reached 9,212 cases but found one USB output stall;
  later clean segments do not close it. On 16 November an 8-hour three-drive soak
  on `f7368a2` passed 4,269 cases with no USB stall ([unattended bench tests](reports/2026-11-16_unattended_bench_tests.md#8-hour-soak-image-b));
  the earlier stall stays unexplained. See the
  [current investigation](reports/2026-11-02_standalone_promptset_audit.md#overnight-stress-run-2-3-november-2026).
  The older captured lost-TX-wakeup stall has one matching HWCDC race and a
  replacement driver; its actual trigger was not traced. The earlier no-dump
  stall is also unattributed. Keep each failed campaign.
  [Overnight investigation](reports/2026-10-07_overnight_hil.md),
  [earlier health investigation](reports/2026-10-06_firmware_health.md).
  Four hours of accumulated active testing in the narrower position envelope
  already passed; it does not replace the overnight rerun or broader failures.
  Wired bench 18 (20 November, image X): a 4-hour extended three-drive run with
  `debug raw` (3155 cases, resets and homing left out) and a 30-minute
  slow-reader run (410 read pauses of 0.5-5 s) found no stall; a host that
  stops reading for 10 s is recorded by the firmware watcher as a stall and
  recovers on the same handle. HW-12 stays NOT REPRODUCED; the stall capture
  now also records the host OS, pyserial and USB driver versions
  ([report](reports/2026-11-20_wired_bench_18_link_loss_and_host_faults.md)).
- [ ] Independently measure TX/RX/DE, final stop-bit publication, FIFO sampling,
  idle watermarks, echo source, turnaround and service/load tolerance. Decide
  the production capture CPU budget. Cache-off capture remains unsupported.
  [Timing contract](runner.md), [capture review](archive/reports/ess_release_04_2026-10-04.md).
- [ ] Complete physical frame/timing qualification for five-byte exception replies
  and FC10 windows 0x0024/2, 0x001D/3 and 0x0031/6 (13, 15 and 21 TX bytes),
  and the soft-limit windows 0x0037/2 and 0x0039/2 (13 bytes, wired bench 10).
  Keep each operation's normal prerequisites and fixture requirements; raw
  writes are not a substitute. The later
  [0x0024/2 selective-update functional pass](archive/reports/2026-10-05_repeat_motion_timing.md)
  does not close independent electrical timing. [Frame-size matrix](archive/reports/ess_release_29_2026-10-05.md#frame-size-qualification-matrix).
  FC03 exception shape observed with software timing only (stage 09,
  [10 December](reports/2026-12-10_standalone_09_exception_examples.md)): `read exception 5` (`0x0020/32`) gave
  code 05 on drives 1, 2 and 4. On firmware `0x0029`, `0x001C/1` reads `0x0000`
  and `0x0027/1` returns the last written motion command, not codes 03 and 06.
  The 69-byte normal reply did not occur. Electrical timing still needs an
  analyzer.
- [x] Minor, from standalone 09 (10 December): `scripts/bench_probe.py` and
  `_bench_evidence.py` do not know `read-exception` (the bench used the raw
  console), and the passive traffic decoder labels these requests
  `UNSUPPORTED` with raw bytes kept
  ([report](reports/2026-12-10_standalone_09_exception_examples.md)). Owner:
  standalone 09. Done 14 December 2026: `bench_probe.py read-exception CODE`
  sends `read exception` and checks the reply against the example's window,
  request frame and classification. `debug decoded` names the example
  (`exception_example`) on its TX and correlated RX; the decoder status and
  raw bytes are unchanged. Tests: `probe_console_test`, `console_text_test`,
  `bench_probe_test`. Bench on image `07b0f65`: `read-exception 3`, `5`, `6`
  rc 0; the label appears only on the three example TX/RX pairs ([bench 14 December](reports/2026-12-14_d21_named_refusals_bench.md)).
- [x] Minor, from the [release compatibility check](reports/2026-12-10_release_compatibility.md):
  `caps` lists `factory_restore` under `persistence_operations` while the
  console refuses it before TX. Done 11 December 2026: only `save` is listed and
  `persistence_refused_operations` names the refusal ([period B-D review](reports/2026-12-11_period_bcd_complexity_review.md)).
- [ ] <a id="moving-link-loss"></a>Resolve malformed F9/E5 responses and UART errors at mismatched host
  tuples using the missing raw error bitmap and wire measurements. Diagnostic
  recovery/restoration passing does not turn strict no-response experiments
  into PASS. [Host tuple evidence](archive/reports/ess_release_19_audit_2026-10-04.md).
- [ ] Qualify alternate motor tuples, duplicate physical responders and
  undocumented watchdog interactions. A valid discovery response cannot
  exclude collisions. [Discovery contract](ess_discovery.md). Wired bench 18
  (20 November, drive 4, `0x4EEA`/`0x0029`). The first reads after 10.7,
  30.7 and 60.7 s of silence showed RUNNING at 120 rpm. No automatic
  stop was observed. The same test on drives 1 and 2 and longer
  windows remain open
  ([report](reports/2026-11-20_wired_bench_18_link_loss_and_host_faults.md)).
  The 7 December trunk pull (L2b) showed evidence of continued motion
  during a 60 rpm request. No speed samples were available during link loss ([bus faults](reports/2026-12-07_bus_faults.md)).
- [ ] Qualify incoming USB saturation. The pinned SDK does not report USB RX
  ring overflow; console discard counters cannot prove loss-free transport.
  Wired bench 18 Q1 (two runs of 10,000 `version` lines): idle 0 uncounted,
  during a move 5 lines neither answered nor counted in `input_dropped`; a
  `stop fast` among them still dispatched and was observed. Attributing the 5
  needs an RX overflow count from the driver.
- [ ] Exercise controlled wire faults, lost acknowledgements, partial setup,
  late replies, reconnect and actual motor restart with retained uncertainty
  and no automatic write replay. Use the real fixture required by each case.
  Wired bench 18: a paused reader (10 s), a killed harness process, RTS
  controller resets (during velocity, a long move and at standstill) and a
  reflash during a move left every result intact and sent no stop twice; a
  controller reset loses the conflict bit and refuses motion until fresh reads;
  a same-context delayed reply needs the owner interlock or a recovery boundary
  before reuse (native test). Cable pulls and USB unplug, 7 December
  ([bus faults](reports/2026-12-07_bus_faults.md), runners `aa2b162`): L2
  (trunk pulled at the controller during velocity), L4 (during a group move)
  and U1 (USB unplugged during a move) PASS; L2 and U1 by the offline verdict
  after harness fixes (`7bcc10f`, `1bc6f39`). L1, L3 (an RS485 break at one
  drive) and wired bench 16 F4 are not possible on this fixture: each drive's
  power and RS485 share one plug.
- [ ] <a id="wb18-recovery"></a>Wired bench 18 audit follow-ups (aud-20261120-041436-4bd24b). Done 15
  December 2026: F3 (`sameContextDelayedReply` compares the old read's retained
  evidence); `recover` during an armed or triggered `arm velocity`/`arm pv` ends
  the session `invalidated`, the owned output off, with no write and no start
  (`testRecoverDuringVelocityArm`; no code change needed). Open: F2, pin the
  late-poll recovery test to the deadline boundary for both stop policies.
  [W1](reports/2026-11-20_wired_bench_18_link_loss_and_host_faults.md#deviations-and-dispositions)
  lost its pinned snapshot across reset and used stopped home staging.
  The existing no-start `home restore` route needs a valid snapshot
  in the same binding. Cross-reset restoration remains unresolved.
- [ ] Qualify physical communication changes, save/factory restore and restart
  survival with a complete backup and a verified restoration route. Actual
  motor restart control is unavailable; acknowledgement is not durability.
  [Communication](ess_communication.md), [persistence](ess_persistence.md).
  Exhausted confirmation slots require explicit handoff, not automatic scans.
  Wired bench 17 (19 November): the stated-facts routes, the custom node route
  back and the native handoff test done; the restart marker and fact withdrawn
  after the audit (the marker needs prompt 14's JOG setter inside the lease, so
  restarts are proven host-side); S0 live snapshots PASS on drives 1, 2, 4. The
  hardware cases went to the owner with the [run plan](reports/2026-11-19_wired_bench_17_communication_and_persistence.md#owner-return-run-plan).
  Owner session (4 December, [report](reports/2026-12-04_owner_session.md)):
  S1 and S2 PASS (two saves on drive 4, stored images of 1, 2, 4 equal S1 at
  the end), P2 revert for `0x0107`/`0x0108`, P3 for `0x0107`; restarts proven
  by the host-side JOG witness on every drive. Post-save silence (5 December,
  [report](reports/2026-12-05_post_save_silence.md)): the drive answers nothing
  for 1.03-1.13 s after the save echo on 1, 2 and 4; the application now holds
  the verification read for `SAVE_QUIET_US` (2 s), checked on image O.
  Owner session 2 (5 December, [owner session 2](reports/2026-12-05_owner_session_2.md)):
  C1 reverted (a baud write takes effect only at a restart); P2 X3 = 5, P3,
  P4a, P5 PASS; drive 1 `0x0019` = 1 and `0x0017` = 1 survive a restart, and
  order 1 swaps the position words only after it. P4b/P4c: the host refused
  the move before TX; the drive's reaction to a held input stays unresolved.
  C2 38400 failed there (drive 2 answers about 1.3 ms after TX end, inside the
  1750 µs reply gap); drive 2 was routed back with the fixture-only
  `unconfirmed` route (image Q). 7 December ([bus faults](reports/2026-12-07_bus_faults.md)):
  with D17, C2's 38400 8N1 step PASS on drives 1, 2 and 4 together, and
  ten-minute soaks at 115200, 38400, 19200 and 9600 8N1 passed; all routed back.
  Open, owned by this backlog: the restricted recommissioning after a factory
  restore (item 6) is specified, not implemented, so factory restore stays
  refused before TX and F1/F2 cannot run; 11's `0x0018` persistence; 13's `0x0050` = 1 after a
  restart (needs an experiment route: `arm segment ... absolute` is refused
  `pt_absolute_unresolved`); the drive's reaction in P4b/P4c; the DIP rows
  below. P0 PASS on 9 December by pulling drive 2's plug
  ([owner session 3](reports/2026-12-09_owner_session_3.md)); C2 8O1, 8N2 and
  the route back to 8N1 PASS on 10 December ([owner session 4](reports/2026-12-10_owner_session_4.md)).
- [x] D1 (drive 2 to custom address 20 with SW2-SW5 OFF) and D2 (back to DIP 2
  and custom node 0), wired bench 17: PASS on 10 December
  ([owner session 4](reports/2026-12-10_owner_session_4.md)). The address write is echoed at the old address and
  takes effect only at the restart with all address switches OFF; DIP address 2
  took precedence over stored address 20 with SW3 ON.
- [ ] S3 foreign tuples, wired bench 17. On 10 December discovery at the
  active tuple found 1, 2 and 4 with identity and address 20 was silent, but
  the sweeps at 38400 8N1, 115200 8E1, 8O1 and 8N2 each stopped on their first
  transport fault (`EARLY_REPLY`, `LENGTH` or `RX_ERROR`) with no valid frame
  ([owner session 4](reports/2026-12-10_owner_session_4.md)). Format mismatch
  could explain the 8N2 error. The early `E2` at 38400 also occurred on
  7 December. The bytes after 64.5 ms and the 8E1/8O1 errors remain unexplained.
  Missing measurement: the errored bytes and their sender (logic analyzer or
  an RX capture that keeps errored bytes).
- [x] Wiring view after an address change (found in D1, 10 December,
  [owner session 4](reports/2026-12-10_owner_session_4.md)). After `communication finish` moved the selected
  target to a new address, `wiring` reported every source `board` with
  `board: null`. Fixed: the moved drive starts from its new address's board
  entry, or UNKNOWN without one, as after `useaddr`; native regression
  `addressChangeRestartsWiring` (`communication_app`). Bench rerun of D1 NOT
  RUN.
- [x] `bench_probe.communication_campaign` stopped on `ADDRESS_ACK_UNRESOLVED`
  (detail 19), the designed outcome of an address write. It now continues to
  the confirmation read when the exact echo was checked
  (`test_address_echo_continues_to_confirmation`).
- [x] Minor, from standalone 18 G2 (10 December,
  [report](reports/2026-12-09_standalone_18_application_api.md#bench-g2)):
  `velocity` refused inside the 1 s enable-settling window replies `busy`, and
  `position-clear` for an address other than the selected axis replies
  `unavailable`, both without a reason. The legacy `stop` and `position`
  scenarios do not state the start-speed relation, so after any profile
  staging on the wired bench their moves are refused before TX. Done
  14 December 2026: moves, `velocity` and `home` in the wait name
  `enable_settling`; `position-clear` names `not_selected`; the
  `bench_motion.py` motion phases state the relation from their own profile
  read (`test_motion_phases_state_the_start_speed_relation_before_the_move`).
  Bench on image `07b0f65`: `enable_settling` and `not_selected` named;
  `forward` and `stop-normal` phases ok ([bench 14 December](reports/2026-12-14_d21_named_refusals_bench.md)).
- [ ] <a id="restart-witness"></a>Wired bench 17 audit remainder. Done 15 December 2026: a write admitted on
  a stated fact is handed to the runner only before the fact expires. The
  communication begin's write, the save and the node restore (DIP identity
  read age) cap the request's dispatch deadline at that expiry; a write still
  queued then ends `NOT_TRANSMITTED` and is not resent
  (`beginNotDispatchedAfterFactsExpire`, `saveNotDispatchedAfterFactsExpire`).
  Kept as documented: the save gate (RAM image equals the stored image plus the
  named changes) is harness evidence only, not seen by the firmware. Open: run
  the JOG setter inside the persistence lease (its config, state and velocity
  reads in the lease) to restore the in-app restart fact and
  `VERIFIED_FIELDS`. Not a small block, and its only use, the restart witness,
  needs a power cycle, which is deferred with other hands-on steps.
- [ ] Qualify ESP32-S2 hardware/UART and other SDKs. S2 core and portable
  application builds are compile-only; S3 Arduino/native-IDF functional parity
  does not qualify another adapter. [Platform evidence](archive/reports/ess_release_26_2026-10-05.md).
- [x] esptool 5.3.0 bootloader flash-read truncation at 188,416 bytes: not
  reproduced on 10 December. Stub reads at 460800 and 921600 (x3) and a ROM
  read at 921600 completed with matching hashes; the cause of the October
  failure stays unknown. If it recurs, keep the `--trace` log, repeat with
  `--no-stub` and capture USB at the failing packet.
  [Original investigation](archive/reports/2026-10-03_platform_scope_audit.md),
  [10 December check](reports/2026-12-10_standalone_12_flash_read.md).

## Multi-drive, broadcast and input-triggered motion

The [12 November review](reports/2026-11-12_broadcast_and_sync_review.md) found
no documented broadcast or sync command. The documented simultaneous start is a
shared input edge. The [multi-drive promptset](archive/prompts/ess_multi_drive/broadcast_status.md)
owns this work. The owner approved D6 and D7 on 12 November and connected two
more drives (now addresses 1, 2 and 4, star wiring).

- [x] Write, motion and stress tests on three drives
  ([report](reports/2026-11-12_multi_drive_write_motion_stress.md)): functional
  set on each drive, 1 h standard and 30 min extended stress across all three,
  with idle-drive reads. One drive moves at a time; simultaneous motion needs
  multi-drive 02.
- [ ] Add fail-safe bias to the bench bus (pull-up on A, pull-down on B at one
  point). Owner wiring action, deferred by the owner on 13 November. Then rerun
  the link check with a drive at address 3 to show that lost first bytes stopped.
- [x] Confirm the model of drives 2 and 4. The owner confirmed them as
  ESS23-RS20 on 13 November. The setters now qualify any drive whose own
  identity read reports `0x4EEA`/`0x0029`; settings writes pass on all three
  drives ([report](reports/2026-11-13_multi_drive_settings_and_soak.md)).
- [x] Run longer than one hour: 4 h extended stress over drives 1, 2 and 4,
  2,152 cases, 0 anomalies ([report](reports/2026-11-13_multi_drive_settings_and_soak.md)).
- [x] Document post-stop settling in the position guide
  ([position guide](ess_position.md#post-stop-settling)).

- [ ] Find why a drive loses the first byte of other drives' replies. At
  address 3 it answered about 0.8% of them with an exception frame
  ([bus check](reports/2026-11-12_multi_drive_bus_check.md)). With that drive
  moved to address 4 the link was clean over 12,000 transactions, but the cause
  is unresolved. Measure the controller board's fail-safe bias. Keep addresses
  3, 6 and 16 free on this bus until then.
- [x] Let discovery scan past a silent address: delivered as `past-silent` in
  wired bench 19 (row in the exact-drive section above).

- [ ] Send the [vendor questions](reports/2026-11-12_broadcast_and_sync_review.md#questions-for-the-vendor):
  address 0 and broadcast, function 7 from standstill, edge-to-motion delay, and
  I/O assignments at power-up. Add (15 December 2026): why the first PV
  trigger (function 13) after a positive-limit input stop does not start, and
  what clears that state ([report](reports/2026-12-15_existing_bench_leftovers.md)).
  Owner action.
- [x] Decide D6 and D7 ([promptset](archive/prompts/ess_multi_drive/broadcast_status.md#owner-decisions)).
  Approved 12 November. D6 allows the bounded broadcast test. D7 sets the
  broadcast-start admission rule.
- [x] Test whether firmware `0x0029` acts on address-0 writes and stays silent
  ([multi-drive 01](archive/prompts/ess_multi_drive/01_broadcast_acceptance.md),
  [report](reports/2026-11-13_multi_drive_01_broadcast_acceptance.md)). NO-GO:
  the setup produced address-0 replies and RX errors consistent with collisions.
  Shared-bus evidence does not identify every responder; production stays unicast.
- [ ] Find why four of 113 per-drive start/stop effects were missed (drives 1 and 4)
  ([multi-drive 07](archive/prompts/ess_multi_drive/07_broadcast_misses.md)). Planned;
  waits for the owner to power the drives one at a time (wired bench 19
  B1-B3). Not run on 5 December: one shared supply
  ([owner session 2](reports/2026-12-05_owner_session_2.md)). Not urgent:
  broadcast stays unused.
- [x] Add a drive group to the standalone application: declaration, per-member
  facts and post-enable wait, sequential start with measured spread, explicit
  failure policy, group stop and status ([multi-drive 02](archive/prompts/ess_multi_drive/02_drive_group.md),
  [report](reports/2026-11-13_multi_drive_02_drive_group.md)). Three drives move
  together; start spread about 38 ms, including each member's staging.
- [x] Shorten the group start spread with staging-only moves: every member is
  staged and read back, then only the start frames go out. Three drives start
  within about 16 ms instead of 38 ms; the group holds up to 15 drives
  ([report](reports/2026-11-13_multi_drive_02_drive_group.md)).
- [x] Preserve every target's enable wait across group clear, subset/reordered
  declaration and selected-axis access ([multi-drive 08](archive/prompts/ess_multi_drive/08_enable_wait_lifetime.md)).
  Fixed per-address storage and shared stage/move admission; original time and
  possible-write evidence survive recovery and rebinding. The
  [report](reports/2026-11-15_multi_drive_08_enable_wait_lifetime.md) retains the
  before/after traces and storage measurement.
- [x] Bench-check enable waits: two enables, subset/reselection, group/selected
  move and staging refusals before the original deadline with zero transactions,
  then one finite move, stop and exact restoration. The later 15 November
  [M09 run](reports/2026-11-15_multi_drive_09_member_motion_requests.md) also passes
  the three-drive regression. HW-15's drive-timing investigation remains open.
- [x] Implement the original different-member-target requirement
  ([multi-drive 09](archive/prompts/ess_multi_drive/09_member_motion_requests.md)), with
  copied member intents, independent scales and explicit coordinate/reference
  provenance. Whole-group validation precedes writes; ordinary API, console and
  host routes share the execution path. The
  [report](reports/2026-11-15_multi_drive_09_member_motion_requests.md) records
  verification and separate physical limits.
  The [04/09 audit](reports/2026-11-16_multi_drive_04_09_audit.md) adds admission
  checks for fallback-stop result capacity and reserves stop/recovery identities.
  Fresh local checks, all four exact-commit CI jobs and the bounded three-drive
  regression pass. The documented post-candidate relation guard remains.
- [ ] Broadcast start and stop ([multi-drive 03](archive/prompts/ess_multi_drive/03_broadcast_operations.md))
  are not applicable while multi-drive 01 is NO-GO. Reopening requires new
  passing evidence for the exact configuration and command words, not a
  vendor answer or changed custom-node value alone.
- [x] Program inputs and outputs as needed: functions 4-17 with stated
  commissioning facts, polarity on assigned terminals, connected outputs, routes
  for `0x0050`/`0x0051` and per-function move readiness
  ([multi-drive 04](archive/prompts/ess_multi_drive/04_input_programming.md)). Software
  checks and 64 unconnected I/O updates with exact restoration pass; see the
  [report](reports/2026-11-16_multi_drive_04_input_programming.md).
  The [04/09 audit](reports/2026-11-16_multi_drive_04_09_audit.md) corrects
  same-value polarity reply admission and stale ASSIGN inspection.
- [ ] Qualify wired input effects, connected output loads, status/polarity
  mapping and restart persistence. The startup wording and stored assignment
  defaults remain an ambiguity. No wired fixture or drive restart was used in 04.
  Input status mapping: measured in wired bench 05 (after inversion, recorded
  for model `0x4EEA`, firmware `0x0029`). Output mapping: measured on drive 4
  Y0 in wired bench 06 (after inversion, recorded); Y1, input function effects
  and persistence remain. Input functions 2-6 effects are measured on drive 4
  (wired bench 07 and 11); other functions and persistence remain. Whether a
  stored stop or limit assignment acts right after power-up (hardware p9 calls
  the inputs unspecified and invalid at power-on) is wired bench 17 P4a-P4c:
  on 5 December P4a PASS (a stored X3 = 5 stopped a move), and in P4b/P4c the
  host refused the move before TX, so the drive's reaction to an input held
  across a power-up stays unresolved
  ([owner session 2](reports/2026-12-05_owner_session_2.md)).
  These physical checks moved from [multi-drive 06](archive/prompts/ess_multi_drive/06_two_drive_qualification.md)
  to the [wired bench set](archive/prompts/ess_wired_bench/README.md) (05, 06, 17).
- [x] Wire the [bench I/O fixture](bench_io.md): X inputs of drives 1, 2 and 4 in
  parallel, drive 4 Y0 sinking to the board input. Input map and Y0 switching
  checked on 18 November ([record](reports/2026-11-18_bench_io_relay_check.md)).
- [ ] Run the wired function tests in the [bench I/O test plan](bench_io.md#test-plan-once-wired)
  (status mapping, stop inputs, function 7, homing switches, limits, PT
  segments, outputs, shared start). They are prompts 05-16 of the
  [wired bench set](archive/prompts/ess_wired_bench/README.md). The wiring map and
  drive 4's Y0 map passed again in [wired bench 01](reports/2026-11-18_wired_bench_01_baseline.md)
  and as the `input-map`/`y0-map` harness scenarios in
  [wired bench 04](reports/2026-11-19_wired_bench_04_harness.md).
  Output functions 1-5 and 9-11 of drive 4 Y0 were measured in
  [wired bench 06](reports/2026-11-19_wired_bench_06_outputs.md) (plan steps 2
  and 8). Input functions 4, 5 and 6 on X3 were measured in
  [wired bench 07](reports/2026-11-19_wired_bench_07_stop_release_inputs.md)
  (plan step 3 and the shared stop of step 9); the other input functions are
  prompts 09-14. PT segments (plan steps 7 and 10, functions 12 and 14-16)
  ran in [wired bench 13](reports/2026-11-19_wired_bench_13_pt_segments.md):
  records 1-8 on drive 1 and on drives 1, 2 and 4 at once, held trigger and
  stops measured; late PIN changes (P4), a second edge (P6), start speed (P7)
  and absolute PT after a restart remain.
- [ ] Start motion from a shared input edge: function 7 with a staged profile
  first (absolute mode preferred), then PT segments with PIN selection, the
  negative PV speed encoding, and observation and stop of input-started motion ([multi-drive 05](archive/prompts/ess_multi_drive/05_input_triggered_start.md)).
  Prepared staging is delivered. Software (wired bench 08, 19 November 2026):
  the arm/trigger/observe/disarm route for function 7 is implemented and
  natively tested on the selected axis and group members in both `0x0050`
  modes ([input-started motion](ess_input_start.md),
  [report](reports/2026-11-19_wired_bench_08_input_start_software.md)); no
  hardware evidence yet (prompt 09). Bench (wired bench 09, 19 November):
  function 7 starts attributed on drive 4 in both modes (A1 20/20, A2 10/10)
  and on drives 1, 2, 4 (B1 50/50), D 13.0-15.5 ms, 10 ms pulses start and
  5 ms do not, a 2 s held level starts one move, serial, group and X3 stops
  end input-started moves short, disarm does not inhibit the input; two route
  defects fixed on the bench (`aux1` ring wrap, stop tails reported as second
  starts) ([report](reports/2026-11-19_wired_bench_09_input_and_serial_starts.md)).
  PT part, implementation (wired bench 13): `arm segment xN relative RECORD
  [group]` for records 1-8 with PIN0-PIN2, one refusal reason per check, the
  position speed limit as execution ceiling, held selector outputs at the
  trigger, per-member record reads for a group; `absolute` refused. PT part,
  hardware ([report](reports/2026-11-19_wired_bench_13_pt_segments.md)):
  records 1-8 moved their own targets within ±1 on drive 1 (P1) and on drives
  1, 2, 4 with one shared selector state and edge (P9); slots 9–16 are storage only on this layout;
  a 2000 ms trigger started one run; `stop normal`, `stop fast` and `group stop
  fast` ended runs with no further start; with `0x0050` = 1 records still ran
  as displacements (P2 FAIL, absolute refused). The save-and-restart check was
  NOT RUN on 4 and 5 December: `arm segment ... absolute` is refused
  `pt_absolute_unresolved`, so it needs an experiment route first
  ([owner session](reports/2026-12-04_owner_session.md)). W0b signed targets passed in wired bench 21. P4, P6 and P7 remain open.
  Speed/JOG and PV part (wired bench 14,
  [report](reports/2026-11-19_wired_bench_14_velocity_jog_pv.md)): `arm velocity
  xN` (8-10) and `arm pv xN RECORD LAYOUT` (13) on the selected axis; JOG+ and
  JOG- kept their direction for both signs, the speed input followed the sign,
  PV records 1-8 ran at their own speeds, edge PV ran until a stop, and the
  dead-man layouts ended serial, JOG and edge-PV runs. Negative PV words ran in
  reverse at their speed (PV4, [wired bench 21](reports/2026-12-10_wired_bench_21_signed_records.md)); an edge
  PV run of a -30 rpm record ended at the dead-man lapse on drives 1, 2 and 4
  (PV3n). Group PV (PV6) passed on reruns after the first group failure.
  On two first attempts after a positive-limit stop (L1), drive 1 did
  not start and drive 2 did. Both followed a controller reset and one
  included a serial stop. The mechanism is unknown
  ([report](reports/2026-12-15_existing_bench_leftovers.md)). Open questions include whether the
  reverse direction, JOG, speed inputs, a negative-limit stop or a limit press
  without motion behave the same, and the vendor's explanation; a PIN change
  during a held run (PV2), the p29 mixed method (PV5), JOG precedence (J4),
  PV3's second edge after `disarm` (an unarmed function 13 pulse has no named
  start member in the interlock) and the unreproduced first R5 no-start
  (after a dead-man stop; not linked to the limit case). Home (12) staging still
  refuses. Function 7
  does not need standalone 02's separate archive-import route. Source inhibition,
  intermediate writes and stop/disarm evidence stay explicit.
- [x] Wired bench 08's programmatic route: the owner did not decline it, so
  [standalone 18](reports/2026-12-09_standalone_18_application_api.md) block 5
  exports `inputStartSession` over the `InputStartRoute.h` command and reply
  types. The console `arm`, `arm trigger`, `arm inspect` and `disarm` routes
  and the harness call it; one admission path. The earlier declarations
  (`armInputStart` and four more) were never defined and stay removed
  (`637d759`). Bench G2 on 10 December: A2 (arm, trigger, +500) and A9
  (disarm cases) PASS through the export on image U.
- [ ] Wired bench 09 minor items
  ([report](reports/2026-11-19_wired_bench_09_input_and_serial_starts.md)):
  A11, the fixed length of p29 method 1 (the drive switched to the staged
  positioning speed, but the velocity route's timed stop came first; it needs a
  pulse earlier than that stop or a longer run under prompt 14's limits);
  `poll-ms 20` with three armed members; trigger widths between 5 and 10 ms
  (10 ms started 3/3, 5 ms 0/3). Ran 15 December 2026
  ([report](reports/2026-12-15_existing_bench_leftovers.md)): widths (A3n,
  drive 4) 6 ms 0/10, 7 ms 0/10, 8 ms 3/10, 9 ms 5/10 single starts, the rest
  no start. `poll-ms 20` (B1p) missed its interval with three members (median
  spacing about 27.7 ms, late samples, every start moved). Open: A11e FAIL,
  travel from the edge [104-105, 203-206] against the staged +100 in 3 of 3;
  following error is a hypothesis. Missing evidence includes command position
  or following error at that sample. Owner: this backlog. Camera, 16 December
  2026: 94-106 steps from the speed change to rest (about ±5 steps to locate
  the change), so it cannot settle the 1-6 step excess.
- [x] Wired bench 14 audit (aud-20261119-171053-5db43c) items
  ([report](reports/2026-11-19_wired_bench_14_velocity_jog_pv.md#after-the-audit)).
  Done 15 December 2026: F6, the JOG setter's prior read must also be the
  `velocity restore` source of the current host tuple (a read from before a
  serial setting change, also one restored back to the same tuple, refuses
  `velocity_read_required` before TX), inside the age option
  (`jogSetterPriorRead`); F7, a raised velocity cell runs once to its terminal
  and is then refused with no write (`velocityCellRunToTerminal`), the JOG
  setter refuses an active input and stale input state before TX
  (`jogSetterInputRefusals`), and arm port failures, `recover` during
  velocity/PV arms and the MOSFET preflight were already covered; F5, `arm pv xN RECORD
  LAYOUT group` arms every declared member on one record (native
  `testPvGroupMembers`; each member keeps its latest PT and PV record reads
  apart); F8, `caps` and `velocity-limits` report `promoted_count` (the table is
  empty, `VELOCITY_PROMOTED_COUNT` 0).
  An owned stop for edge-mode PV outside the dead-man layout would admit
  `pv-pt-mix` again.
- [ ] Close the remaining wired bench 13 audit points on the PT route
  ([report](reports/2026-11-19_wired_bench_13_pt_segments.md)). Implementation
  done after the audit: the trigger refuses unless every PIN output the armed
  record needs stays on for the pulse plus 50 ms (native test), and a qualified
  PT target must equal the written one (native test). 15 December 2026, in
  software: (a) travel bound closed without code: the arm already refuses an
  endpoint outside the drive range or the axis native limits
  (`endpoint_outside_limits`, pinned for PT by `testPtArmTravelBound`); the
  4000/8000-count bound over all 16 records is scenario policy and stays in
  `bench_pt.py`. (b) done with input-start A2-F2: the trigger reads the PT
  record and 0x0050 again before the ON. (c) done: the result reports
  `completed_us`, `completed_change`, `arrived`/`arrived_us` (first standstill
  sample with IN_POSITION) and `settled`/`settled_us` (a change after the
  completion); `position_matches` is judged at the completion and the harness
  checks it against `completed_change` (`testCompletionArrivedAndSettling`).
  (d) done: `lostRecordWriteAck` covers the FC06 speed write and the FC10
  target pair: the one unacknowledged write is the selected field with UNKNOWN
  execution, the record cache is invalidated, the arm refuses `record_stale`
  with no TX, nothing is replayed, and a fresh record read admits the arm.
  P1 ran on `b3571ab` ([15 December](reports/2026-12-15_camera_campaign.md)).
  Stage 06 checks the retained evidence for (b) and (c) individually.
- [ ] Finish shared-bus qualification
  ([multi-drive 06](archive/prompts/ess_multi_drive/06_two_drive_qualification.md)).
  Three-drive unicast group evidence already exists; map exact cases/images
  before running missing cases. Wired triggers and independent physical timing
  remain open; broadcast cases are not applicable. No second-drive blocker remains.
  Item 4 (50 starts from one edge, absolute, `0x0050` read fresh per drive, a
  stop of all drives during edge-started moves) ran in [wired bench 09](reports/2026-11-19_wired_bench_09_input_and_serial_starts.md):
  50/50 attributed on every member and `group stop` stopped every member short;
  the spread is bounded by sampling to below about 95 ms, not measured as skew.

- [ ] Reconcile the [strict per-image map](prompts/ess_driver/01_coverage.md).
  Verify [per-drive restoration](bench_scenarios.md#wired-soak-and-stress-results)
  on success, abort and selection changes before the affected stage 11 and 12 runs.

## Release and future profiles

- [ ] Keep release publication tied to its exact scope and green
  source/package/firmware CI; the existing `v1.0.0` source tag is not a request
  to retag maintenance work. [Release workflow](verification.md).
  [Standalone 19](archive/prompts/standalone/19_release.md) released 1.1.0: tag
  `v1.1.0` on `73d937c` ([report](reports/2026-12-11_release_1.1.0.md),
  [scope](releases/1.1.0.md)). The GitHub Release is an owner action.
  Repository rename is complete in this
  checkout; it is no longer an integration blocker.
- [ ] Select concrete targets and reviewed source/firmware before implementing
  further RS485 profiles, non-Modbus framing or mixed-protocol discovery.
  The two Lichuan candidates below are authorized for source-based implementation;
  advertised hardware support still needs their own fixtures and evidence.
- [x] Prepare the [Lichuan LC57BK-R / RC RS485 source bundle and promptset](prompts/lichuan_lc57bk_rs485/README.md):
  two exact-family manuals, 127 parameter rows, 21 audited frames and eight
  listing variants. This completes research preparation, not profile code.
- [x] Record [LC57BK native operation coverage](reference/lichuan_lc57bk_rs485_operations.json)
  and generate its private access table. The [stage 01 handoff](prompts/lichuan_lc57bk_rs485/progress.md)
  records disputed writes, evidence requirements and the first codec subset.
- [x] Deliver [checked LC57BK codecs and register catalogue](prompts/lichuan_lc57bk_rs485/progress.md#stage-02-handoff).
  Native tests cover published and rejected frames. Source and installed
  consumers link the ESS and LC codecs independently of their catalogues.
- [x] Register the compiled LC57BK candidate, checked owner validator and
  [owner-backed probe](prompts/lichuan_lc57bk_rs485/progress.md#stage-02b-handoff).
  The probe supplies responder evidence only. Both firmware frontends expose it.
- [x] Deliver [LC57BK typed reads and fixture declarations](prompts/lichuan_lc57bk_rs485/progress.md#stage-03-handoff).
  The ordinary API and both consoles retain raw evidence and provide conditional
  status interpretation. Calibration, physical qualification and scans remain open.
- [x] Deliver [LC57BK explicit actions and priority stop](prompts/lichuan_lc57bk_rs485/progress.md#stage-04-handoff).
  Software covers acknowledged emergency stop, reset and position zero.
  Physical stop, enable/release and reset effects still need fixture evidence.
- [x] Deliver [LC57BK finite positioning](prompts/lichuan_lc57bk_rs485/progress.md#stage-05-handoff).
  Software covers one explicitly overwritten segment, native command
  acknowledgement and fixture-qualified status and endpoint evidence.
  Position N, negative native encodings and hardware qualification remain open.
- [x] Deliver [LC57BK bounded JOG and explicit pause](prompts/lichuan_lc57bk_rs485/progress.md#stage-06-handoff).
  Software retains timed stop and pause evidence. Resume, indefinite JOG
  and physical stop evidence remain open.
- [x] Deliver [LC57BK stored segments and settings](prompts/lichuan_lc57bk_rs485/progress.md#stage-07-handoff).
  Software covers checked staging/readback, native trigger and selector assignments,
  single stored starts and timed speed commands with a stop acknowledgement.
  Automatic paths, physical inputs and mode-specific stop effects remain open.
- [x] Deliver [LC57BK native homing](prompts/lichuan_lc57bk_rs485/progress.md#stage-08-handoff).
  Software covers checked setup, exact method admission, native start and qualified
  zero detection. Final travel, mechanical origin and physical tests remain open.
- [x] Deliver [LC57BK motor and current settings](prompts/lichuan_lc57bk_rs485/progress.md#stage-09a-handoff).
  Native reads and commissioning updates retain mode and generation evidence.
  Physical currents, encoder calibration and direction remain fixture-dependent.
- [x] Deliver [LC57BK native tuning](prompts/lichuan_lc57bk_rs485/progress.md#stage-09b-handoff).
  Store reviewed gain, feedforward, FIR, vibration and arrival words with checked readback.
- [x] Deliver [LC57BK native I/O settings](prompts/lichuan_lc57bk_rs485/progress.md#stage-09c-handoff).
  Software covers selected input and output settings, mask preservation and scoped digital output.
  Physical levels, loads and triggered motion remain separate qualification.
- [x] Deliver [LC57BK protection and timing settings](prompts/lichuan_lc57bk_rs485/progress.md#stage-09d-handoff).
  Software covers scoped brake and startup changes, separate stop timers and the reviewed fault mask.
  Open-loop deviation and physical brake/protection behavior remain unqualified.
- [x] Deliver [LC57BK commissioning and persistence](prompts/lichuan_lc57bk_rs485/progress.md#stage-10-handoff).
  The software-address route checks the declared old and new endpoints. Save
  and restore retain acknowledgement, prior route and write uncertainty.
- [ ] Resolve PA_049 and qualify address activation, persisted fields and restore/restart effects.
- [x] Deliver [LC57BK mixed-profile console integration](prompts/lichuan_lc57bk_rs485/progress.md#stage-11-handoff).
  Both firmware frontends share the typed scan, retained results and priority owner.
  The discovery record carries raw responsiveness evidence for the declared profile.
  The [stages 01–11 audit](prompts/lichuan_lc57bk_rs485/progress.md#independent-audit-of-stages-01-through-11)
  records stop timing, endpoint ownership and console evidence regressions.
- [ ] Establish and qualify an actual Lichuan model/firmware/fixture separately
  from ESS; no Lichuan hardware test or availability is claimed by the listing.
- [x] LC57BK 12B software closeout. Done 14 December 2026 without hardware (D23):
  [report](reports/2026-12-14_lc57bk_12b_software_closeout.md). 76 ledger entries
  (39 implemented, 20 partial, 17 not implemented), 59 callable, 55 console routes,
  0 hardware tested; no missing code that software alone can add. LC-D01..LC-D19 open.
- [ ] LC57BK 12A first contact, [Q1–Q12](prompts/lichuan_lc57bk_rs485/12a_first_contact.md):
  transport and termination, initial state, status address, encoder, units,
  pairs and windows, relative/busy/rearm, negative encoding, stop/pause,
  enable/reset, home and persistence. Needs an identified LC57BK fixture; deferred
  with the 11 December hardware direction. NOT RUN.
- [ ] LC57BK 12B physical items 1–6 ([stage 12B](prompts/lichuan_lc57bk_rs485/12_qualification_and_release.md#physical-qualification-when-the-fixture-exists)):
  identity and wiring record, read-only first contact, finite moves and stops,
  open- and closed-loop behavior, homing, I/O, brake and restart-dependent
  persistence, failure reproduction. Needs the same fixture. NOT RUN.
- [x] Prepare the separate [Lichuan TLO57R / TLC57R source bundle and promptset](prompts/lichuan_tl57_rs485/README.md):
  three manuals (56 pages), 203 register words, 53 audited published frames and
  six RS485 model candidates. This completes research preparation only.
- [x] Freeze [TL57 Stage 01 evidence and host policy](prompts/lichuan_tl57_rs485/progress.md#stage-01-handoff).
  Cover every source word and record the restricted codec classes and unresolved operations.
- [x] Implement the TL57-R profile with independent device policy and the shared
  application seam, following its revised stages and
  [TL-D01..TL-D15 evidence issues](reference/14_lichuan_tl57_rs485.md).
  Preserve the high-word-first signed targets, control-bit semantics, external
  path trigger restrictions and unresolved version/I/O/timing distinctions.
  Software done through stages 01-11 and the stage 12 closeout (14 December
  2026): every documented operation is implemented, unresolved with its missing
  evidence named, or unsupported. Hardware NOT RUN.
- [ ] Identify and qualify an actual TL57 model/firmware/fixture; no TL57
  communication, motion, I/O, restart or persistence test has been performed.
- [x] Verify both preserved Lichuan bundles during quick/full verification.
  The [shared prerequisite review](reports/2026-12-01_lichuan_shared_prerequisite.md)
  records the checked metadata, the independent audit of both standalone
  checkers and the ESS stop, homing and input regressions.
- [x] Deliver [TL57 Stage 02 checked codecs](prompts/lichuan_tl57_rs485/progress.md#stage-02-handoff),
  callable ledger coverage and codec-only package checks. The ESS checker owns common and ESS headers.
- [x] Deliver the [02b TL57 responder probe](prompts/lichuan_tl57_rs485/progress.md#stage-02b-handoff)
  through the shared owner, application API and console. Hardware qualification remains open.
- [x] Deliver [TL57 typed reads](prompts/lichuan_tl57_rs485/progress.md#stage-03-handoff)
  through the shared owner, application API and console.
- [x] Deliver [TL57 explicit actions and stops](prompts/lichuan_tl57_rs485/progress.md#stage-04-handoff)
  through the ordinary owner. Physical stop, latch, shaft lock and restart behavior remain untested.
- [x] Deliver [TL57 finite signed position moves](prompts/lichuan_tl57_rs485/progress.md#stage-05-handoff)
  with checked setup, bounded completion observations and urgent stop. Fixture calibration and physical motion remain open.
- [x] Deliver [finite TL57 JOG and velocity](prompts/lichuan_tl57_rs485/progress.md#stage-06-handoff)
  with staged signed RPM, native ramps, bounded stop recovery and checked post-stop state.
- [x] Deliver [TL57 stored path configuration](prompts/lichuan_tl57_rs485/progress.md#stage-07-handoff):
  path policy, 16 position and 16 speed slots through one settings context with checked prior,
  per-write evidence, readback and partial outcomes; configured trigger mapping only. Commit `07b0f65`, CI 49340665826 PASS.
- [x] Deliver [TL57 homing and soft limits](prompts/lichuan_tl57_rs485/progress.md#stage-08-handoff) in software:
  methods 17/18/24/29/35 and the signed offset pair, soft-limit pairs by FC10 only, and one home start
  (`0x004E = 0x0010`, no pre-clear, never resent) with method-specific switch checks, a renewed homed bit and a
  method 35 native zero under a new generation. Hardware NOT RUN. Commit `1abafb8`, CI 49357496727 PASS.
- [x] Deliver [TL57 I/O, direction and subdivision settings](prompts/lichuan_tl57_rs485/progress.md#stage-09-handoff)
  in software: sparse DI0..DI4 functions and contact bits, the raw input filter, DO0/DO1 whitelisted functions,
  contact bits and force bits (OUTPUT class), direction and 400..51200 pulses/rev. Polarity on start inputs is
  refused; limit, stop and brake changes need a declaration; outputs need a load declaration; direction or
  subdivision writes report a possible reference change. Factory words are named raw and stay guarded per word.
  Hardware NOT RUN. Commit `cf6d74f`, CI 49366334002 PASS.
- [x] Deliver [TL57 serial commissioning and save](prompts/lichuan_tl57_rs485/progress.md#stage-10-handoff)
  in software: one address, format or baud word per change with switch, vacancy and route-back declarations,
  written once at the active route after a `SERIAL_SOURCE` check, then a bounded transition of at most four check
  reads at the before or requested route; save `0x004F = 0x0200` with a configuration backup and UNVERIFIED
  durability. Factory restore is refused before any write. Hardware NOT RUN. Commit `5a9a794`, CI 49379531677
  PASS.
- [x] Deliver [bounded TL57 scanning and integration](prompts/lichuan_tl57_rs485/progress.md#stage-11-handoff)
  in software: `discover profile lichuan_tl57_rs485` runs the `0x0001/1` probe at up to four declared tuples with
  its own request, validator and finding slots, reports the raw version word only and restores the host tuple.
  `manufacturer lichuan` is refused as ambiguous. Arduino and IDF share the route; the Python client checks
  TL57 scan evidence. Hardware NOT RUN. Commit `9cc1c77`, CI 49389003821 PASS.
- [x] TL57 stage 12 software closeout. Done 14 December 2026 without hardware (D23):
  [report](reports/2026-12-14_tl57_12_software_closeout.md), commit `75dbda1`, CI 49391554244 PASS. 50 operations (37 implemented,
  6 unresolved, 7 unsupported, none unstarted), 36 with a console route, 0 hardware tested;
  no missing code that software alone can add. `control_word` is UNRESOLVED (zero and
  combined writes, TL-D05/TL-D06); `auxiliary_word` and `alarm_led` are UNSUPPORTED. The
  operations checker now refuses `NOT_STARTED`. TL-D01..TL-D15 open.
- [ ] TL57 stage 12 physical items 3-6
  ([stage 12](prompts/lichuan_tl57_rs485/12_qualification_and_release.md)): fixture identity
  (nameplate, options, firmware, tuple, I/O assignments, load state, stop and restoration
  contract); non-changing reads first; enable, release and power-up bit 4; normal and
  emergency stop ramps and holding; small finite positive and negative moves with scale,
  tolerance and fresh completion evidence; ignore-mode busy reply; homed state over restart;
  pair coherence and write activation; word-level zero or combined control writes; failure
  reproduction with competing-cause diagnostics. Reference questions 1-7 plus the gated items
  below. Needs an identified TL57 fixture; deferred with the 11 December hardware direction.
  NOT RUN.
- [x] TL57 minor cleanup from the stage 12 closeout, done 15 December 2026 without behavior
  change: one `Detail::failure` in `Binding.h`; position, homing and settings build and check
  steps through the TL57-local `StepFrame.h`; the ledger's top-level `evidence_status` is removed
  and the checker refuses it; `velocityAlias` in `tl57_app_test.cpp` pins that `tl57 velocity`
  sends the common velocity request and shares the JOG refusals. Not done: shared scan finding
  storage (a union of the three finding types needs manual lifetime handling; three bounded
  arrays are simpler).
- [ ] Qualify TL57 serial commissioning and save on an identified fixture with owner restarts: when a written
  address, format or baud takes effect, which route acknowledges it, whether a restart or save is needed, how
  SW1..SW5 override the stored words, stored address 0 and 248..254; save completion, duration and reply timing,
  the saved set including path slots `0x0050..0x00DF`, and durability over a restart. Factory restore stays
  unsupported until its restored set, route and restart rule are known.
- [ ] Qualify TL57 I/O on an identified fixture with wired inputs and output loads: input functions 4/5/6/9/10/11
  (edge or level), duplicate assignments, contact changes, the `0x001A` filter unit, output functions including
  brake release, the force-bit sense (p. 8 open/closed against p. 17 NO/NC) and stored bit 2. Needs a TL57 I/O fixture.
- [ ] Qualify TL57 direction and subdivision: when a write takes effect, its effect on soft limits and homing,
  the SW1..4 subdivision clue and restart survival. Factory words stay read-only until their domains are known.
- [ ] Qualify TL57 homing on an identified fixture: method 35 zeroing and its homed bit; switched methods with
  real switches, including search travel, back-off and creep bounds; repeated or busy starts; the offset effect
  on the final reference. Needs a TL57 fixture with wired switches.
- [ ] Qualify TL57 soft limits after homing: their effect, whether `0x0024` governs them, and restart survival
  of homing and limit settings and of the homed state. Needs a TL57 fixture and restart control.
- [ ] Qualify TL57 stored paths on an identified fixture with wired inputs: rising-edge position and
  level speed triggers, selector decoding, busy policy and coordinate mode. No serial path trigger exists;
  the `0x0010` polarity method (TL-D07) stays unresolved until wiring, effect and restoration are known.
- [ ] Qualify finite JOG separately on an identified TL57 fixture. Measure direction, speed, ramp and stop response,
  control-word latching and subsequent starts. DI-triggered speed/path behavior remains in stages 07/09.
- [ ] Qualify the TL57 scan on an identified fixture: replies at each admitted tuple, reply timing at 115200 and
  whether a probe at a wrong tuple draws a reply or alarm. Needs a TL57 fixture.
- [ ] Integrate TL57 into a consumer such as FieldCore only under separate authorization: its owner admits 8N1
  only, so 8N2, 8E1 and 8O1, and refusing 57600 for TL57, are consumer work.
- [x] Keep CANopen separate. [MotorControl-CAN](https://github.com/janhavelka/MotorControl-CAN)
  implements the CL86-C subset and tracks its own qualification.
  [Original feasibility study](reference/07_canopen_feasibility.md).
- [ ] Treat queued paths, online updates, blending, advanced ramps and
  coordinated axes as explicit capabilities with their own device and bus
  guarantees, not approximations of current finite position commands.
