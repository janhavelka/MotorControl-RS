# ESS wired bench: full feature implementation and hardware qualification

> Archived procedures and original session states. Use the
> [findings](../../../backlog.md) and [ESS driver plan](../../../prompts/ess_driver/README.md)
> for current work. The old queue and absence rules have expired. See
> the [execution contract](../../../prompts/ess_driver/COMMON.md#gates-and-live-work)
> for current permissions.

Created 18 November 2026. This set turns every ESS feature that the bench can
now exercise into finished code and hardware evidence. It starts from the wired
I/O fixture ([bench I/O](../../../bench_io.md)) and the owner's broadened
authorization of 18 November. Apply [COMMON.md](COMMON.md) to every prompt.
[SEQUENCE.json](SEQUENCE.json) records the historical assignments.
The table below links each one to its evidence.

## Scope

In scope: every operation in the [operation inventory](../../../reference/ess_rs_operations.json)
that has no hardware PASS and can be exercised with three drives, the wired
X0-X3 inputs, drive 4's Y0, the controller's own timestamps and owner actions
at the bench (power cycles, cable pulls, observation). The software gaps that
block those tests are part of the set: boot wiring declarations, setters that
refuse connected terminals, the input-start route, paired-value encodings,
velocity limits, discovery past a silent address and the typed limits route.

Out of scope: calibrated shaft angle, speed or torque, electrical TX/RX/DE
timing, inter-drive skew to better than the controller's own clocks, real
switches or loads, other drive families, the ESP32-S2 platform and Lichuan
work. Those stay with [standalone 08, 09 and 12](../standalone/README.md) and
the Lichuan sets.

## Prompts

| Prompt | Assignment | Prerequisites | Gate |
| --- | --- | --- | --- |
| [01](01_baseline_and_fixture.md) | Current image on the bench, full settings baseline of drives 1/2/4, wiring and Y0 map regression, stale document repair | none | G2 |
| [02](02_fixture_wiring_declarations.md) | Board-declared terminal wiring at boot for every drive, visible source, console/API/harness parity | 01 | G1 |
| [03](03_connected_terminal_setters.md) | Every settings route usable with connected inputs through explicit facts | 02 | G1 |
| [04](04_bench_harness.md) | Harness scenarios for `bench`, edge correlation, restoration from the baseline, run folders and result checks | 01, 02, 03 | G1 |
| [05](05_status_mapping_and_input_timing.md) | Input status versus polarity, input filter and minimum pulse width, relay and MOSFET edges | 03, 04 | G1 |
| [06](06_outputs.md) | Y0 functions 1-5 and 9, output polarity and custom output, timing against serial state | 04, 05 | G2 |
| [07](07_stop_release_inputs.md) | Input functions 4, 5 and 6 during every motion kind, latency, precedence and recovery | 04, 05, 06 | G2 |
| [08](08_input_start_software.md) | Arm, trigger, observe and disarm route for input-started motion | 02, 04 | G0 |
| [09](09_input_and_serial_starts.md) | Function 7 starts on one and three drives, held levels, stops of input-started motion, serial interruption | 06, 07, 08 | G2 |
| [10](10_paired_value_encodings.md) | Soft-limit pairs, PT target pairs and home offset: encodings measured, typed setters delivered | 03, 04, 06 | G2 |
| [11](11_limits_and_soft_limits.md) | Limit inputs and the over-limit stop setting, soft limits after homing | 07, 10 | G2 |
| [12](12_switch_homing.md) | Switch homing methods 1-14, 17 and 19-30 with host-driven switches, home input, auxiliary choices, offsets | 06, 08, 10, 11 | G2 |
| [13](13_pt_segments.md) | PT segment execution with PIN selection on one and three drives | 09, 10, 11 | G2 |
| [14](14_velocity_jog_pv.md) | Serial velocity envelope, JOG and speed inputs, PV segments, stop at higher rates | 07, 08, 13 | G2 |
| [15](15_control_and_tuning.md) | Control settings and tuning groups with measured effects | 03, 06 | G2 |
| [16](16_alarms_and_failures.md) | Provoked alarms, alarm output and clear, failed-stop release, Q04/Q05/HW-01 reproduction, typed limits route | 06, 07, 15 | G3 |
| [17](17_communication_and_persistence.md) | Address, baud and format changes, save and factory restore, persistence across power cycles | 01, 03, 14, 16 | G3 |
| [18](18_link_loss_and_host_faults.md) | Bus loss during motion, controller reset and USB loss, HW-12 and Q13 | 07, 14 | G3 |
| [19](19_multi_drive_remaining.md) | Discovery past a silent address, remaining multi-drive cases, broadcast-miss investigation | 09, 13, 17 | G3 |
| [20](20_soak_regression_closeout.md) | Mixed soak, full regression, inventory and document reconciliation, independent final review | 01-19 | G2 |
| [21](21_signed_stored_records.md) | Signed stored PT targets and PV speeds: a PT dead-man layout, the W0b sign witness and PV4, promotion, then the signed cases of 13 | 13, 14 | G2 |

Run order is ascending among ready prompts. A prompt whose G3 steps wait for
the owner stays Partial and the next ready prompt starts.

## Status

| Prompt | State | Related evidence | Report |
| --- | --- | --- | --- |
| 01 | Complete | — (B11 and the specified B08 passed in 03's follow-up) | [2026-11-18](../../../reports/2026-11-18_wired_bench_01_baseline.md), [follow-up](../../../reports/2026-11-18_wired_bench_03_connected_setters.md#prompt-01-follow-up) |
| 02 | Complete | W05 was superseded by the [named refusals](../../../reports/2026-12-14_d21_named_refusals_bench.md). | [2026-11-18](../../../reports/2026-11-18_wired_bench_02_fixture_wiring.md) |
| 03 | Complete | — | [2026-11-18](../../../reports/2026-11-18_wired_bench_03_connected_setters.md) |
| 04 | Complete | — (D14 interlock freshness applies to 08's trigger) | [2026-11-19](../../../reports/2026-11-19_wired_bench_04_harness.md) |
| 05 | Complete | — (done: output mapping in 06; the 10 ms rule with latched inputs in 07 S9 and 09 A3; filter persistence as 17 P3 on 5 December, [owner session 2](../../../reports/2026-12-05_owner_session_2.md)) | [2026-11-19](../../../reports/2026-11-19_wired_bench_05_status_mapping_input_timing.md) |
| 06 | Complete | The November restore closed. See [O7h](../../../reports/2026-12-15_existing_bench_leftovers.md) and the [later O8 analysis](../../../reports/2026-12-21_ess_03.md). | [2026-11-19](../../../reports/2026-11-19_wired_bench_06_outputs.md) |
| 07 | Complete | [R2a retests](../../../reports/2026-12-21_ess_03.md) and [home interruption](../../../backlog.md#paired-writes-and-homing). | [2026-11-19](../../../reports/2026-11-19_wired_bench_07_stop_release_inputs.md) |
| 08 | Complete | [Standalone 18](../../../reports/2026-12-09_standalone_18_application_api.md) delivered `inputStartSession`. See the [B1p result](../../../backlog.md#choosing-how-a-group-starts). | [2026-11-19](../../../reports/2026-11-19_wired_bench_08_input_start_software.md) |
| 09 | Partial | [N05](../../../backlog.md#replacing-a-move-already-in-progress-n05), [A11e, A3n and B1p](../../../reports/2026-12-15_existing_bench_leftovers.md). | [2026-11-19](../../../reports/2026-11-19_wired_bench_09_input_and_serial_starts.md) |
| 10 | Complete | Done: soft-limit enable and recovery at a limit in 11; auxiliary choices and offsets with switch methods in 12 (H8, H9); W0a and the PT target promotion in 13; `0x0019` = 1 after a save and restart measured on 5 December (drive 1 position words low word first, [owner session 2](../../../reports/2026-12-05_owner_session_2.md)). Open: method 35 completion from a homed state (12 and 20 did not run it; [backlog](../../../backlog.md)) | [2026-11-19](../../../reports/2026-11-19_wired_bench_10_paired_value_encodings.md) |
| 11 | Partial | [Limits and protected starts](../../../backlog.md#terminals-and-limits). The [9 December session](../../../reports/2026-12-09_owner_session_3.md) includes V-01. | [2026-11-19](../../../reports/2026-11-19_wired_bench_11_limits.md) |
| 12 | Partial | [Homing and recovery limits](../../../backlog.md#paired-writes-and-homing). | [2026-11-19](../../../reports/2026-11-19_wired_bench_12_switch_homing.md), [H11](../../../reports/2026-12-01_standalone_05_homing.md) |
| 13 | Partial | See [wired 21](../../../reports/2026-12-10_wired_bench_21_signed_records.md) and [remaining PT work](../../../backlog.md#reverse-and-absolute-stored-position-records). | [2026-11-19](../../../reports/2026-11-19_wired_bench_13_pt_segments.md) |
| 14 | Partial | [Velocity, JOG and PV](../../../backlog.md#velocity-jog-and-pv). | [2026-11-19](../../../reports/2026-11-19_wired_bench_14_velocity_jog_pv.md) |
| 15 | Partial | [Tuning evidence](../../../backlog.md#collision-current-and-filter-settings). | [2026-11-19](../../../reports/2026-11-19_wired_bench_15_control_tuning.md) |
| 16 | Partial | [F3 retest](../../../reports/2026-12-15_existing_bench_leftovers.md) and [unresolved failures](../../../backlog.md#exact-drive-behavior-and-motion-evidence). | [2026-11-19](../../../reports/2026-11-19_wired_bench_16_alarms_and_failures.md) |
| 17 | Partial | [Commissioning and restart](../../../backlog.md#saves-restart-and-commissioning). | [2026-11-19](../../../reports/2026-11-19_wired_bench_17_communication_and_persistence.md) |
| 18 | Partial | [Link-loss dispositions](../../../backlog.md#link-loss-and-timing) distinguish initial failures and later offline checks. | [2026-11-20](../../../reports/2026-11-20_wired_bench_18_link_loss_and_host_faults.md) |
| 19 | Partial | [Group reruns](../../../reports/2026-12-15_existing_bench_leftovers.md) and [broadcast exclusions](../../../backlog.md#choosing-how-a-group-starts). | [2026-11-23](../../../reports/2026-11-23_wired_bench_19_multi_drive_remaining.md) |
| 20 | Partial | K1 and K2 used image H. The [release matrices](../../../backlog.md#coverage-by-release-image) track other binaries separately. | [2026-11-26](../../../reports/2026-11-26_wired_bench_20_soak_regression_closeout.md) |
| 21 | Complete | B1, W0b, W0c and PV4 PASS on drives 1, 2, 4; signed targets and PV speeds promoted (`ceeecab`, CI passed). Phase D on image P: P11 8/8, P9s 24/24, P3s, P2r and PV3n (drives 1, 2, 4) PASS; R PASS after the known start-speed relation refusal and an interlocked reset; M2 PASS; `baseline-compare` 573/573 | [2026-12-10](../../../reports/2026-12-10_wired_bench_21_signed_records.md) |

The [26 November closeout](../../../reports/2026-11-26_wired_bench_20_soak_regression_closeout.md)
kept this set active at the time. The [18 December archive](../../README.md#relocation-and-preservation)
superseded that decision. The [original handoffs](https://github.com/janhavelka/MotorControl-RS/blob/1372b7f1d6654319d2588e76391b79705b19badd/docs/archive/prompts/ess_wired_bench/README.md#status)
retain the gate descriptions as recorded.

## Deferred to owner return

The owner was away from 20 November to about 6 December 2026 (D15,
[COMMON](COMMON.md#owner-absence-20-november-to-about-6-december-2026)) and
ran attended sessions under D16 on 4, 5 and 7 December
([4 December](../../../reports/2026-12-04_owner_session.md),
[5 December](../../../reports/2026-12-05_owner_session_2.md),
[7 December](../../../reports/2026-12-07_bus_faults.md)). The
[owner-attended prompt](owner_attended_session.md) records the old
sequence. The [9 December](../../../reports/2026-12-09_owner_session_3.md)
and [10 December](../../../reports/2026-12-10_owner_session_4.md)
sessions provide later evidence. The 11 December direction deferred
hands-on steps.
remaining rows for one session with the owner at the bench.

| From | Owner action | Unlocks |
| --- | --- | --- |
| all | Power-cycle drives 1, 2 and 4, then `baseline-compare` | Reverts RAM leftovers; V-01 for drives 1 and 2 (11, 17). Done: shared-supply power cycles on 4, 5 and 7 December, `baseline-compare` 573/573 equal at the end of each session. V-01 on drives 1 and 2 passed on 9 December |
| 12 | Fit a mechanical hard stop on one drive's shaft and obtain the vendor's wire encoding of methods −1..−4 and the meaning of `0x003B/0x003C` | collision homing (prompt 12 item 5). Not run on 5 December (fixture change) or later |
| 13 | None: [prompt 21](21_signed_stored_records.md) freed X3 for a dead-man stop with a two-selector PT layout (RAM function assignments, no rewiring) | W0b, the signed PT claim, drive 2's −400·N table, the negative sentinels and P11: done in prompt 21 (10 December 2026) |
| 13 | With prompt 17's save and power cycle: `0x0050` = 1 saved, restart, repeat P2 | Whether PT honors absolute mode after a restart (P2). NOT RUN on 4 and 5 December: `arm segment ... absolute` is refused `pt_absolute_unresolved`, so an experiment route comes first (backlog) |
| 15 | Supervise T12 (encoder resolution change) | T12: done 5 December (FAIL, [owner session 2](../../../reports/2026-12-05_owner_session_2.md)); encoder changes refused again (`44f7417`) |
| 16 | Cable pull during a long drive 4 run (F4); a power cycle after a reproduced HW-01 or Q04; a scope or min/max meter on drive 4's +DC/GND during R1 and R3 if available | F4, R1, R3. 5 December: R1 (24 tries) and R3 NOT REPRODUCED, no supply data; F4 not run (timed pull). 7 December: F4 not possible on this fixture: each drive's one plug carries power and RS485 ([bus faults](../../../reports/2026-12-07_bus_faults.md)). HW-01 and Q04 stay open in the backlog; a rerun needs supply data |
| 17 | Power cycles of the shared supply (all drives at once, at least 5 s; S1, S2, P2, P3 done 4 December), DIP switch inspection (`0x0003` mapping) and changes for drive 2 (SW2-SW5 OFF for D1, back to address 2 for D2), `mosfet2`/`relay2` held across P4b/P4c power-ups; run order in the [prompt 17 plan](../../../reports/2026-11-19_wired_bench_17_communication_and_persistence.md#owner-return-run-plan) | P0, S1, S2, P2-P5, C1, C2, D1, D2, S3 (F1, F2 also need item 6); 05 filter persistence; 10 `0x0019` = 1 after save and restart; 11 V-01 on drives 1 and 2 and `0x0017`/`0x0018` persistence; 13 `0x0050` = 1 after save and restart. Done: S1, S2, P2, P3 on 4 December; C1, P2-P5 (05 filter persistence as P3), 10 `0x0019` and 11 `0x0017` on 5 December ([owner session 2](../../../reports/2026-12-05_owner_session_2.md)); C2 38400 8N1 PASS on 1, 2 and 4 together with D17 on 7 December ([bus faults](../../../reports/2026-12-07_bus_faults.md)), routed back. 9 December ([owner session 3](../../../reports/2026-12-09_owner_session_3.md)): P0 PASS by drive 2's plug pull, 11 V-01 PASS, DIP mapping recorded, C2 8E1 PASS with D20; 8O1 saved. 10 December ([owner session 4](../../../reports/2026-12-10_owner_session_4.md)): C2 8O1, 8N2, route back to 8N1, D1 and D2 PASS; S3 active tuple PASS; baseline restored. Remaining: S3 at the foreign tuples (needs a capture of the errored bytes); 11 `0x0018`; 13 `0x0050` (route first); P4b/P4c drive reaction unresolved |
| 18 | With the owner present and a prepared `stop fast 4`: pull drive 4's RS485 plug 10 s during a velocity run (L1) and 5 s during a long move (L3); pull the trunk at the controller 10 s during velocity (L2) and 5 s during a group move on 1, 2, 4 (L4); unplug USB 10 s during motion with the board on the 24 V supply (U1); optional: listen to the relays during a G2 reflash | L1-L4, U1 (`bench_link.py --case L1..L4\|U1`). 5 December: not run; the owner skipped pulls timed to a 5-12 s motion. 7 December ([bus faults](../../../reports/2026-12-07_bus_faults.md)): [L2, L2b, L4 and U1 dispositions](../../../backlog.md#link-loss-and-timing); L1 and L3 not possible on this fixture (the drive plug carries power and RS485) |
| 19 | Power the drives one at a time (pull the other two drives' power connectors) for B1-B3, B4 the same day with all three; optionally fit fail-safe bias (pull-up on A, pull-down on B at one point) and set one drive's DIP to 3 for K1, then back to 4. The broadcast trial route and link check (prompt 19 items 5-6) are built first | B1-B4, B5, K1. 5 December: B1-B3 not run (one shared supply), K1 not run (DIP changes not approved); the trial route and link check are still not built (backlog) |

### What the attended work decides

The table above is the owner checklist. The examples below describe the
behavior each choice would establish. Use the existing test procedures and
record the fixture and drive firmware with each result.

**Which settings survive power loss (all, 13 and 17).** A limit function can
read back correctly while the drive is running and still come up differently
after power returns. The same distinction applies to PT absolute mode and
the order of the two register words used to store one value. For example,
an absolute position record for +400 should reach +400
from both 0 and +100 if the setting takes effect.

- **Keep the current runtime subset.** This avoids changing stored settings and
  lets runtime tests continue. It leaves restart behavior unqualified.
- **Start with a baseline comparison, then verify persistence on one identified
  drive at a time.** This isolates changes and gives before/after evidence.
  It takes attended power cycles and the corresponding restoration plan. The
  [prompt 17 run plan](../../../reports/2026-11-19_wired_bench_17_communication_and_persistence.md#owner-return-run-plan)
  has the sequence and case-specific prerequisites.

**A separate stop for reverse moves and overlapping inputs (11–14).** A stored
reverse move or a manual jog (JOG) with a limit input held needs a separate way to end
the run. For example, if a candidate reverse record unexpectedly starts
positive, the same input route under test cannot be its only stop path.

- **Use one freed terminal or a separately wired stop on the selected drive.**
  This keeps the test narrow and avoids changing the shared-output policy.
  It needs wiring and a checked stop before the candidate run.
- **Add a specific interlock case for two outputs.** This could exercise an
  active trigger and a separate stop using the existing fixture. It needs a
  defined terminal pair, fresh verified assignments and tests proving other
  output combinations still refuse. D14 remains the current interlock rule.

**Finding home by touching a mechanical stop (collision homing, 12).**
The drive needs the correct negative method number and a fixture where
contact can be observed. For example, a method number accepted on the
wire could produce a switch-seeking move instead of stopping at contact.

- **Use the qualified switch-homing subset where it serves the machine.** This
  uses an observed reference. It needs a switch and leaves collision homing open.
- **Get the vendor's exact method and setting definitions, then qualify one
  matching fixture.** This can establish a usable collision-home route. It
  requires the vendor evidence and the mechanical setup listed above.

**Link failure during motion (16 and 18).** A software test can drop replies.
An unplugged cable also removes the host's path to the drive. For example, a
drive might keep moving while the host correctly reports a communication loss.

- **Keep simulated loss for repeatable host tests.** This exercises bounded
  timeouts and result handling without bench attendance. It cannot establish
  what the drive does on the wire or what the shaft does during the break.
- **Use the attended cable and USB cases for physical evidence.** Capturing the
  drive's motion and state through the break distinguishes continued motion
  from a real stop. This needs a person and the prepared recovery in the table.

**Broadcast reply collisions (19).** If two drives answer address 0 at once,
the shared capture can show a corrupt reply without identifying the sender.

- **Keep using addressed commands in production.** They preserve per-drive
  replies and avoid the observed broadcast failure. Start timing depends on the
  addressed or wired route. See the [group-start options](../../../backlog.md#choosing-how-a-group-starts).
- **Power one drive at a time for the planned diagnostic.** An isolated reply
  can identify a responder. It needs someone at the bench, and even a clean
  single-drive result does not establish group behavior. D5 remains in force.

## Decisions

| ID | Decision | Source |
| --- | --- | --- |
| D1 | Every test the work needs on drives 1, 2 and 4 is authorized, unattended included, at the owner's responsibility | Owner, 18 November ([AGENTS](../../../../AGENTS.md)) |
| D2 | The wiring stays as found: relays swapped against the plan, drive 4's Y0 sinking and read inverted | Owner checks, 18 November ([record](../../../reports/2026-11-18_bench_io_relay_check.md)) |
| D3 | Application limits that only protected the old unattended scope (velocity ±60 rpm, unconnected-only setter routes) may be widened when the widened envelope is measured, documented and tested | Lead, under D1 |
| D4 | Paired-value encodings may be determined experimentally on the bench; this replaces the narrow `0x0060/2` experiment of [standalone D4](../standalone/execution_contract.md) | Lead, under D1 |
| D5 | Broadcast stays out of production use; prompt 19 may investigate it | Lead, keeps [multi-drive 01](../../../reports/2026-11-13_multi_drive_01_broadcast_acceptance.md) NO-GO |
| D6 | Raised application limits (velocity, rates) are reached only through an explicit, named API/console call whose caller owns the measured risk, as with today's explicit position limits above 50,000 increments/s | Lead, under D1 and D3 |
| D7 | Restoration may write back an exact raw word read earlier from the same drive even when no typed setter accepts it (algorithm 3, collision 0/0); the write and its source read are recorded | Lead, under D1 |
| D8 | Read-only probes of registers the codec does not yet admit (for example `0x003B/0x003C`) are allowed as bounded experiments; admitting them in the codec needs the ledger change first | Lead, under D1 |
| D9 | A bounded experiment may write custom output bit 2 (`0x004F` bit 2) and output function 11 on drive 4's Y0 to resolve their mapping; the result goes into the ledger before any production route uses them | Lead, under D1 |
| D10 | Paired values may get new FC10 start/count windows once their word order, sign and readback are measured: soft-limit and home-offset windows in prompt 10, PT target windows in prompt 13 by its W0 witness (a documented example such as p75 is not a measurement). The ledger, generated tables, tests and the window list in [AGENTS](../../../../AGENTS.md) change together in the promoting prompt. Until then they refuse before TX, and no split FC06 write or raw escape hatch is added | Lead, under D1 |
| D11 | On the clamped free-shaft bench, rotation continuing until the controller, link or owner recovers is accepted exposure for deliberate fault cases; each case states it and verifies standstill afterwards | Lead, under D1 |
| D12 | Raised limits are opt-in only (D6); legacy defaults stay the defaults. One production candidate table per setting is defined where the setting is widened (for example the deviation threshold in 15) and referenced, not redefined, by later prompts | Lead, under D3 |
| D13 | Drive behavior that the application deliberately refuses to command (for example a start with a limit input held) is characterized only through a path the drive itself decides, such as a staged function-7 start triggered by a bench pulse; host admission is never bypassed and no experiment flag enters the production route | Lead, under D1 |
| D14 | Shared-output interlock freshness (19 November, from 04's measurement). Within one controller, a drive's assignments or motion change between the interlock reads and the ON only through this controller's own traffic, a bench output or a drive restart. Ordering is the primary guard: the interlock's reads are the last bus traffic before the ON, an output already on refuses, and any accepted operation still pending other than the named running member's refuses. The read age is a 1000 ms backstop (measured worst case 424 ms through the console; the earlier 300 ms default had no hazard basis and is not met by the console path). Prompt 08's firmware trigger applies the same rule and bound to its own read times |
| D15 | During the owner's absence (20 November to about 6 December 2026) prompts run unattended: no owner waits, no save, factory restore or communication-setting write, no fault that only a restart clears; owner steps are deferred to the README table ([COMMON](COMMON.md#owner-absence-20-november-to-about-6-december-2026)) | Owner, 19 November; lead, under D1 |
| D16 | The owner present at the bench lifts D15 while present (first on 4 December 2026; attended sessions on 4, 5 and 7 December): saves, communication-setting writes, restart-only faults and owner steps (power cycles; plug pulls of a drive's power or RS485 connector) are allowed with the owner doing the physical step. No rewiring; D2 stands. D15 applies again when the owner leaves | Owner, 4 December |
| D17 | ESS 8N1 at 38400 gets the same first-reply rule as 115200: 35 bit periods, rounded up (912 µs; 304 µs at 115200). Drive 2 at 38400 answered 1.28-1.30 ms after TX end, inside the fixed 1750 µs t3.5 that refused it as `EARLY_REPLY`. Admission and final frame closure keep t3.5; other tuples and families keep t3.5 until measured. The all-drive run at 38400 qualifies it per drive | Owner, 7 December ([bus faults](../../../reports/2026-12-07_bus_faults.md)) |
| D18 | The sign of stored PT targets and PV speed words is measured on a candidate image that already carries the promoted admission (prompt 21). The candidate stays uncommitted, with its patch and hash kept in the evidence; it is committed only for a kind that passes on drives 1, 2 and 4 and reverted otherwise. Committed code refuses negative values until then; no experiment flag, builder or raw escape hatch is added (D10, D13) | Lead, under D1, 8 December 2026 |
| D20 | ESS at 115200 gets the 35-bit first-reply gap (304 µs) in every reviewed format, not only 8N1. Drives 1, 2 and 4 at 115200 8E1 answered 0.42-0.58 ms after TX end (120 probes), inside the fixed 1750 µs t3.5 that refused every reply as `EARLY_REPLY`. The drive answers about five characters after TX end, and 35 bits is less than three characters of any reviewed format. A reply that starts earlier still fails `EARLY_REPLY`. 8O1 and 8N2 are qualified per drive by C2's checks; 38400 keeps the gap for 8N1 only; other bauds and families keep t3.5 | Lead, 9 December 2026, owner at the bench ([owner session 3](../../../reports/2026-12-09_owner_session_3.md)) |
| D19 | The owner is back (8 December 2026); D15 and D16 end. Unattended runs may save, factory-restore, write communication settings and provoke restart-only faults with nobody at the bench. Hands-on steps are asked for once and not waited on. Persistent and communication writes record their before-values and route back, and each run ends with every drive at its baseline address, serial setting and values or names the owner step needed. D15 rules 4-6 and 12's X3 = 11 rule stay ([COMMON](COMMON.md#unattended-runs-after-the-owners-return-8-december-2026)) | Owner, 8 December 2026 |
| D21 | A stop is admitted to any configured drive address even when that address has no checked reply since the last selection change or restart (wired bench 20 Path 2 question). Only stops: every other action keeps its fresh-evidence gate. The stop is still never replayed, and its outcome stays unconfirmed until a later checked read shows it | Owner, 14 December 2026 |
| D22 | Word order 1 (`0x0019` = 1) stays refused before TX by every typed pair write. Writes and target interpretation at order 1 after a restart were never witnessed; supporting it would need that evidence first | Owner, 14 December 2026 |
| D23 | Lichuan LC57BK stage 12B and TL57 stages 07-12 run as software work without a fixture. Each report states that no Lichuan hardware was tested and keeps physical qualification open; COM13 and the ESS drives are never used as a Lichuan fixture | Owner, 14 December 2026 |

## Superseded hardware work

These old prompts keep their software history; their bench work moves here.
All except multi-drive 07 are archived. Do not dispatch the superseded parts
from the old sets.

| Old prompt | Moves to |
| --- | --- |
| [Standalone 03](../standalone/03_position_interrupt.md) position interrupt evidence | 09 |
| [Standalone 04](../standalone/04_paired_values.md) paired values | 10 |
| [Standalone 05](../standalone/05_homing.md) switch homing | 11, 12 |
| [Standalone 06](../standalone/06_io_and_tuning.md) I/O, segments, tuning | 05, 06, 13, 15 |
| [Standalone 07](../standalone/07_drive_failures.md) drive failures | 16 |
| [Standalone 10](../standalone/10_faults_and_persistence.md) faults and persistence | 17, 18 |
| [Standalone 11](../standalone/11_usb_and_overnight.md) USB and overnight | 18, 20 |
| [Standalone 14](../standalone/14_bench_regression.md) bench regression | 01, 20 |
| [Multi-drive 05](../ess_multi_drive/05_input_triggered_start.md) input-triggered start | 08, 09 |
| [Multi-drive 06](../ess_multi_drive/06_two_drive_qualification.md) qualification | 09, 19 |
| [Multi-drive 07](../ess_multi_drive/07_broadcast_misses.md) broadcast misses | 19 |

## Prompt structure

Every prompt file is `NN_slug.md` and has, in this order:

```text
# NN Title
Apply [COMMON.md](COMMON.md). Prerequisites: ... Gate: **Gx**.
## Objective and boundaries
## Read and audit
### Primary evidence to recheck
## Files and interfaces
## Implement
## Bench procedure
## Error cases and negative tests
## Verify and exit
## Documentation
```

`Verify and exit` contains the bold paragraphs **Checks.**, **Acceptance.** and
**Blockers.** A G0 prompt says "None: gate G0." under `Bench procedure`.
