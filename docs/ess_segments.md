# ESS stored position and speed records

Stored records configure external-input-controlled PT and PV modes. They do
not create a serial trajectory or a serial segment-start command. Record
configuration is independent of having an external trigger fixture; execution
requires its own documented wiring, input assignment and stop prerequisites.

## Source and layout

The original [function manual](vendor/Modbus-Series-Bus-Product-Function-Manual-V1.0_1_.pdf)
physical PDF pages 22–24 and 75–77 were visually reviewed against the
[register ledger](reference/ess_rs_registers.json). The ledger owns addresses,
counts, widths, ranges, issues and reserved slots. The linked
[operation inventory](reference/ess_rs_operations.json) tracks read and write
obligations separately for every expanded record.

| Record family | Stored capacity | Meaning and access disposition |
| --- | --- | --- |
| `POSITION_SEGMENT_01` through `POSITION_SEGMENT_16` | 16 | Two pulse words, positioning speed and native acceleration/deceleration time words; the sixth word of each layout is reserved and inaccessible |
| `SPEED_SEGMENT_01` through `SPEED_SEGMENT_16` | 16 | Speed and native acceleration/deceleration time words |
| `SEGMENT_START_SPEED_01_VALUE` through `SEGMENT_START_SPEED_16_VALUE` | 16 | Starting-speed word shared by PT and PV for the corresponding index |
| `EXTERNAL_POSITION_MODE` | One shared setting | Relative or absolute positioning for external positioning/PT; does not change serial motion flags |
| `PV_TRIGGER_MODE` | One shared setting | Level-valid or rising-edge-valid PV trigger; does not select serial position interruption |

Indexes identify the manual's records 1–16. Neither index zero nor index 17
is a record. A position read includes the five documented words and stops
before the reserved sixth word. A speed read includes three words; a shared
starting-speed read includes one word. No grouped write may span a reserved
word, and no missing address is invented.

### PT record map

Addresses are hexadecimal. Each row gives the FC10 target pair, then
the three FC06 fields in order. Skip the reserved word. START is a
separate PT/PV word. The selector columns show PIN2..0 and PIN1..0 with
X0 as trigger. A dash means `record_unreachable` for that layout.

| Slot | Target | Speed | Accel | Decel | Reserved | START | pin3 | pt2-deadman |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | 0060–0061 | 0062 | 0063 | 0064 | 0065 | 0130 | 000 | 00 |
| 2 | 0066–0067 | 0068 | 0069 | 006A | 006B | 0131 | 001 | 01 |
| 3 | 006C–006D | 006E | 006F | 0070 | 0071 | 0132 | 010 | 10 |
| 4 | 0072–0073 | 0074 | 0075 | 0076 | 0077 | 0133 | 011 | 11 |
| 5 | 0078–0079 | 007A | 007B | 007C | 007D | 0134 | 100 | – |
| 6 | 007E–007F | 0080 | 0081 | 0082 | 0083 | 0135 | 101 | – |
| 7 | 0084–0085 | 0086 | 0087 | 0088 | 0089 | 0136 | 110 | – |
| 8 | 008A–008B | 008C | 008D | 008E | 008F | 0137 | 111 | – |
| 9 | 0090–0091 | 0092 | 0093 | 0094 | 0095 | 0138 | – | – |
| 10 | 0096–0097 | 0098 | 0099 | 009A | 009B | 0139 | – | – |
| 11 | 009C–009D | 009E | 009F | 00A0 | 00A1 | 013A | – | – |
| 12 | 00A2–00A3 | 00A4 | 00A5 | 00A6 | 00A7 | 013B | – | – |
| 13 | 00A8–00A9 | 00AA | 00AB | 00AC | 00AD | 013C | – | – |
| 14 | 00AE–00AF | 00B0 | 00B1 | 00B2 | 00B3 | 013D | – | – |
| 15 | 00B4–00B5 | 00B6 | 00B7 | 00B8 | 00B9 | 013E | – | – |
| 16 | 00BA–00BB | 00BC | 00BD | 00BE | 00BF | 013F | – | – |

For signed targets within ±`0x0FFFFFFF`, require order 0, inhibited
starts and a fresh five-word read of that slot. Retain the original
words. Verify the pair by FC03 after FC10 and check the whole slot
again before arming. Restore the original pair together on the same
drive and verify it and each changed scalar. Leave a missing ACK or
mismatch unresolved and stop the sequence. Never retry or split a pair.
START accepts 0–180 rpm only. See the [stage 06 evidence](reports/2026-12-26_ess_06.md)
for trigger rereads, completion, settling and restoration limits.

The position target preserves both raw words and an unsigned assembled value
only when the retained word order is established; at order 0 the pair is two's
complement ([wired bench 21](reports/2026-12-10_wired_bench_21_signed_records.md)). Physical command scale remains a separate
qualification. Each stored target pair has
its own reviewed FC10 window `0x0060 + 6(n-1)/2`, promoted under D10 after
wired bench 13 W0a (see [pair policy](ess_pair_writes.md)). The typed setter
`segment position N set target VALUE` writes the target alone: one FC10 of
the two words high word first, then a two-word FC03 readback, for
-`0x0FFFFFFF`..`0x0FFFFFFF` (two's complement) at `0x0019` known 0 from a
configuration read of the same target. A value outside that range is refused
`invalid` before TX; order 1 or an unknown order is refused `unsupported`; a
target combined with scalar fields is `invalid`. A five-word subset or whole
record has no window, and two FC06 writes are not a substitute.

[Wired bench 10](reports/2026-11-19_wired_bench_10_paired_value_encodings.md)
(19 November 2026) measured storage. On drive 4 all sixteen pulse
pairs were written [n, `0x1000`+n] and segment 1 also -500 [65535,65036] at
`0x0019` = 0; every write was acknowledged and read back by the session and by
an independent `segment position N read`, then restored to [0,5000]. Segment 1
[1,4097] stored and read back the same way on drives 1 and 2, and at
`0x0019` = 1 on drive 4. Storage does not show how the drive reads the words
when it executes a segment, and the p75 example is not a measurement. Wired
bench 13 W0a (19 November 2026) then measured the word order: record 1 =
[`0x0001`,`0x0000`] started through its PT trigger moved +65538, +65536 and
+65536 on drives 1, 2 and 4 (swapped words would have moved +1). Both runs
wrote through the wired bench 10 experiment route, since removed. Wired bench
21 W0b and W0c (10 December 2026) measured the sign on drives 1, 2 and 4:
record 1 = [`0xFFFF`,`0xFF38`] moved -201, -200 and -200, and
[`0xFFFE`,`0xEE90`] moved -70002, -70001 and -70001 (a 16-bit decode would
give -4464). Caps report `segment_pulse_writes` true and `segment_pulse_claim`
`order_0_signed`.

PT positioning speed is documented as 0–3000 r/min and native ramp words as
0–2000 ms; the setter refuses a negative PT speed. The PV page describes signed
speed, while its appendix range is printed ambiguously as `-3000 -3000`. A PV
speed is 16-bit two's complement within -3000..3000 (wired bench 21 PV4: record
2 at -30 rpm, word `0xFFE2`, ran in reverse at the +30 rpm magnitude within
5 % on drives 1, 2 and 4); caps report `negative_pv_speed` `twos_complement`.
Shared starting speed is documented as -180–180 rpm; its negative encoding is
not measured and negative values stay `SEGMENT_SIGN_UNRESOLVED`
(`negative_segment_speed_encoding` `start_speed_unresolved`). Do not use a
contradictory default as an acceleration conversion. Native time parameters
remain distinct from physical acceleration.

## Configuration and uncertainty

The installed [Segments.h](../include/MotorControlRS/profiles/ess_rs/Segments.h)
exports `SegmentKind`, `SegmentObservation`, `prepareSegmentRead`,
`prepareSegmentSettings` and `getSegment`. The wrappers reuse the existing
caller-owned `DriverContext`, `DriverRequest`, `DriverPrerequisites`,
`PreparedDriver`, `nextDriver` and `advanceDriver`; they introduce no second
sequence, bus queue or I/O owner. `DriverGroup::POSITION_SEGMENT`,
`SPEED_SEGMENT` and `SEGMENT_START_SPEED` select the real layouts. Select
`SEGMENT_SPEED`, `SEGMENT_ACCELERATION`, `SEGMENT_DECELERATION` or
`SEGMENT_START_SPEED` explicitly; `SEGMENT_PULSE_TARGET` selects the stored
target pair, alone, with `DriverPrerequisites::wordOrderKnown` and `wordOrder`
stating `0x0019` = 0. Each admitted context copies its request,
qualifications and prior observation. Callers supply events/time and keep
the context unchanged between API calls; no retained caller frame pointer,
allocation or transport call enters the core.

A complete position or speed update has at most three selected scalar fields,
six write/readback transactions and a 15-byte maximum response; a stored
target update has one FC10 and one two-word FC03; a shared starting-speed
update has one field and two transactions. The existing
eighteen-step settings storage also serves the wider I/O group. The standalone
keeps one replaceable indexed-record baseline; updates require that exact
kind/index/target/generation. Admitted operations retain their own immutable
copy and evidence, so selecting a different cached record does not rewrite
unread historical results. The existing bounded console input, command and
retained-result capacities apply; no per-record queue or persistent library
cache is created.

`getSegment` publishes only a complete successful read, with output unchanged
on error. It preserves raw scalar words, both pulse words and provenance.
The optional word-order qualification must come from the exact current
target/generation; the resulting `pulseBits` remains unsigned raw bits,
not an established signed native displacement or physical distance.

Preparation validates the whole selected candidate, index, native ranges,
target/configuration generation, previous observations and stopped-state
external effects before yielding work. Reads require no trigger fixture.
Safe stopped configuration does not require optional home/limit switches or
output loads. It does require that external triggering cannot reinterpret a
record update as a live action; unwired, disabled and unknown inputs are
different states, and inputs are never reassigned implicitly.

For assigned external controls, the standalone application accepts separate
per-input `IoPurpose::SEGMENT` records through `inspectIoQualification` and
`installIoQualification`. Each record binds the checked assignment, polarity,
wiring and IO sample to the exact target/configuration and caller age. Active
functions 2 through 13 reject; functions 7 through 17 require continued source
inhibition. The application then binds those facts to the exact segment candidate.
`ASSIGN`, `CONFIGURE` and `FINITE_MOVE` records do not grant this permission.
The existing unconnected, passive-input configuration path remains available.
On the wired bench (board-declared connected X0-X3) only the `SEGMENT` records
admit a record write; without them the write refuses before TX with
`qualification_required` and a [named reason](cli_contract.md#settings-input-facts)
(wired bench 03). Accepted writes revoke future facts; reads do not renew them,
so a restoring write needs four new records. Neither path qualifies external
execution, trigger timing or selection of a segment.

An update consists of checked single-word writes (or the target pair's one
FC10) followed by separate checked readbacks. There is no rollback, automatic retry, save or invented atomic
application guarantee. Requested, acknowledged, read-back and active values
remain distinct. A partial update or lost reply retains exact progress and
possible effects. Accepted writes invalidate dependent prepared knowledge;
historical results retain the original target and generation. Local
cancellation settles transport and never sends a motor stop or restores a
previous setting.

The standalone routes use the same public preparation and sequence:

```text
segment position INDEX read [address]
segment speed INDEX read [address]
segment start INDEX read [address]
segment position|speed INDEX set speed VALUE acceleration VALUE deceleration VALUE [address]
segment position INDEX set target VALUE [address]
segment start INDEX set value VALUE [address]
driver read [address]
driver set position-mode 0|1 interruption 0|1 [address]
```

Only explicitly named fields change. `position-mode` and `interruption` are
the existing typed external PT/PV control settings, not serial start flags.
Strict integer parsing, index/range checks and duplicate-field rejection
match direct API validation. A `target` combined with scalar fields is
refused before any write, so it cannot leave earlier scalar fields applied.
No device setting changes on a read, probe,
ordinary move preparation or startup.

The setting-only echo/readback policy, where explicitly qualified by the
application for the exact safe candidate, permits a checked, on-time FC06 frame
with unconfirmed source or supplied execution uncertainty. It preserves the
original provenance, `UNKNOWN` execution and acknowledgement false. Confirmed matching
FC03 readback establishes the observed stored value; it does not retroactively
confirm the FC06 source, active engine interpretation, persistence or motion.
Missing, malformed, mismatching or unconfirmed readback remains uncertain and
prevents further writes. The policy never permits replay after a timeout.

## External selection and execution

The manual has 16 stored records, but the ESS appendix exposes only four
inputs X0–X3. One terminal must serve the PT or PV trigger, leaving at most
three independent selector inputs. Physical PDF page 23 explicitly states a
maximum of eight externally selected segments for four-input drives; page 24
repeats that limit in the PV section. Sixteen stored records do not establish
that all sixteen can be selected simultaneously on this model.

PIN0–PIN3 (functions 14–17) encode the manual's binary selection: record =
PIN3·8 + PIN2·4 + PIN1·2 + PIN0 + 1 (pages 22–23). A fixture must establish
which selector functions are assigned, connected and controlled, how
unassigned selector bits behave, and which records are actually reachable.
Duplicate terminal/function ownership does not create another independent
selector. PT requires selector inputs stable for at least 5 ms before and
after its trigger (PT notice, page 23); the PV section has no equivalent
timing rule and uses its own level/rising-edge policy. The hardware manual's
input level of more than 10 ms (p9) is a fixture obligation.

Physical execution requires the known trigger assignment, connected
trigger/selector wiring, current logical input observations, verified
polarity, the selected record's parameters and a prepared stop. Disabled,
unwired, unknown or stale required inputs block execution without blocking
storage reads or independently eligible serial motion. There is no serial
segment-start command. PV records (function 13) run through `arm pv`
([below](#pv-arm-wired-bench-14)).

### PT arm (wired bench 13)

A stored PT record runs through the [input-start route](ess_input_start.md):
the host holds the PIN levels on bench outputs, arms, and the route's own
trigger pulses the MOSFET mapped to the trigger terminal once.

```text
arm segment xN relative RECORD [pin3|pt2-deadman] [group] [poll-ms N] [window-ms N]
arm trigger ID mosfet1 WIDTH_MS
```

`arm segment` writes nothing. Each check refuses before any frame with its own
reason ([CLI contract](cli_contract.md#pt-records-wired-bench-13)): the
trigger terminal holds 12 and the other three terminals hold PIN0–PIN2 (14, 15,
16) once each, with no PIN3; polarity 0 on the selectors; a fresh `0x0050` that
matches the request; the fresh input status shows the record's PIN bits; a
fresh checked read of that record at word order 0 (a signed target);
the speed inside the execution rate ceiling; the endpoint inside
±`0x0FFFFFFF`, the axis native limits and bound soft limits; the same stop,
limit, alarm, release, motion and FINITE_MOVE input-record checks as a
function 7 arm. `group` arms one record for every declared member (one shared
selector state); each member has its own table and its own record read
(`segment position N read ADDRESS`).

- **Selection.** Records 1–8 use three selectors and the trigger. Records 9–16
  refuse `record_unreachable` (page 23 limit). PIN3 is absent; measured on
  `0x4EEA`/`0x0029`, it acted as 0 in every run: records 9–16, stored at +100
  and 15 rpm as a discriminator, never executed (P3).
- **Dead-man layout (wired bench 21).** `pt2-deadman` keeps X0 = 12 and
  X1/X2 = PIN0/PIN1 and makes X3 a stop: function 5 with input polarity 1,
  held inactive by `mosfet2` on a renewed hold, as `pv2-deadman` does for PV.
  Records 1-4 only (5-16 refuse `record_unreachable`). The arm keeps every
  `pin3` check; while the stop reads active it refuses `stop_input_active`.
  When the renewals stop, the drive stops itself; the member result reports
  `stop_input_observed`. It gives a drive-side stop on a free terminal for
  runs the host cannot otherwise end.
- **Timing.** The harness changes the PIN levels at least 60 ms before the
  trigger (relay about 3 ms plus bounce, the 10 ms level rule and the measured
  input delay up to 32.4 ms), confirms them with `read state`, and holds them
  through the pulse plus a 50 ms margin and normally to standstill.
  A stop request drops the outputs. The controller measured 636–644 ms
  from changed PIN to ON in November P1 on image C and 408–429 ms in
  [December P1](reports/2026-12-26_ess_06.md#december-p1-timing).
  These are GPIO-write times. Offsets near the 5 ms
  rule, a change while armed and a change after the ON were not tested (P4).
- **Rate ceiling.** Storage admits 0–3000 rpm: a stored record is not motion.
  The arm treats a record as a drive positioning and refuses a speed above the
  [position speed limit](ess_position.md#default-position-operating-limits)
  min(2000, 3,000,000 / subdivision) rpm (`record_rate_ceiling`) and speed 0
  (`record_speed_zero`). Measured (P12): record 1 stored at 2500 rpm, the arm
  refused it with no operation and no trigger pulse.
- **Absolute mode refused.** Pages 23 and 75 say `0x0050` selects relative or
  absolute multi-segment positioning. With `0x0050` = 1 read back, every record
  moved its target as a displacement from the trigger position on drive 1 (not
  homed, +401, +799, ..., +3201) and on drive 4 (homed, +301, +600, ...,
  +2400). Reselecting record 3 after record 8 moved +1199 and +899
  respectively (P2 FAIL). Absolute PT
  endpoints cannot be predicted on `0x4EEA`/`0x0029` within a power cycle, so
  `absolute` refuses `pt_absolute_unresolved` (P2r). Whether PT reads `0x0050`
  only at power-up needs a save and restart (deferred to the owner's return).
- **Start speed.** The effect of the shared start speed (`0x0131`–`0x0137`) on
  records 2–8 was not measured (P7 not run). Record 1's start-speed FAIL below
  stands.
- **Trigger and stop.** At `arm trigger` each member must still hold function
  12, unchanged selectors, the armed PIN levels and the armed record read. The
  selector outputs stay on: an output already on is admitted only when it is
  not the trigger's and no participant holds a start function 7–13 on its
  terminal. Every stop request turns all bench outputs off, so the selectors
  drop with the stop.

[Stage 19 offline controls](reports/2026-12-28_ess_19.md#inputs-for-stage-20)
bound unintended selections and stopping travel. P4 uses contact intervals
including uncertainty. P6 simulates a second edge while the controller
continues to permit one pulse per arm. P7 keeps slot 1 read-only. For slots
2–8, compare each metric across both orders with a checked original,
per-trial write evidence when changed and exact restoration. Overlapping
bounds are indeterminate. None of these controls grants a physical result.

Measured in [wired bench 13](reports/2026-11-19_wired_bench_13_pt_segments.md)
(19 November 2026, `0x4EEA`/`0x0029`, subdivision 1000, ramps 100, trigger
50 ms on `mosfet1`, drive-reported positions): W0a record 1 =
[`0x0001`,`0x0000`] at 300 rpm moved +65538, +65536 and +65536 on drives 1, 2
and 4 in one run each (word order 0). P1 on drive 1, records 1–8 = +400·N at
60 rpm: all eight within ±1 (+399 to +3201), one start each. P5: a 2000 ms
trigger on record 2 started one run (+801) and nothing during the hold or 2 s
after. P8: `stop normal` and `stop fast` 1.28 s into record 8 (+3200) stopped
at +1500 and +1445 with no further start; the selector outputs went off with
`motor_stop`. P9: drives 1, 2 and 4 with one selector state and one edge per
record each reached their own table (+400·N, +200·N, +300·N), 8 × 3 within ±1.
P10: `group stop fast` 0.6 s into record 8 stopped all three (+936, +1416,
+1909), no further start, outputs off. Not run there: W0b (sign, run in
wired bench 21), P4, P6 (second edge during a run), P7, P11 (negative targets)
and drive 2's negative table (both moved to wired bench 21 phase D).
These results are for this fixture and firmware, free shafts and the recorded
images only.

### PV arm (wired bench 14)

A stored PV record runs through the same route with a named selector layout:

```text
arm pv xN RECORD pin3|pv2-deadman|pv-pt-mix [group] [poll-ms N] [window-ms N]
arm trigger ID mosfet1 WIDTH_MS
```

`pin3` is prompt 13's layout (the other three terminals hold PIN0-PIN2,
records 1-8). `pv2-deadman` is X0 = 13, X1/X2 = PIN0/PIN1 and X3 = 5 with
input polarity 1, a dead-man stop held inactive by `mosfet2` (records 1-4).
`pv-pt-mix` is X0 = 13, X1/X2 = PIN0/PIN1 and X3 = 12 (records 1-4). Each
layout's helper refuses any other assignment (`selector_layout`). The arm
writes nothing; it needs a fresh `driver read` (`0x0051`), a fresh
`segment speed N read` of the record, the PIN levels of the record, a
FINITE_MOVE record with triggers inhibited on every terminal holding 7-17, the
soft limits known disabled and no stop or limit input active. The record's
speed must be nonzero and within the input velocity limit (60 rpm, also while
raised); a negative word runs in reverse, function 13 following the sign
(p18-19, wired bench 21 PV4). With
`group` every declared member arms on the same record and the same shared
PIN levels; each member needs its own `driver read ADDRESS` and
`segment speed N read ADDRESS` (the member's latest PV record read; a later
PV read of another record refuses `record_stale`, a PT read does not, since
each member keeps its latest PT and latest PV read apart) and runs its own
stored speed. Sixteen records can store signed speeds within ±3000 rpm.
An arm needs a reachable record in its layout and a nonzero speed within
the 60 rpm input limit. With `0x0051` = 0 the run lasts the trigger
width; with `0x0051` = 1 it lasts until a stop, so an edge-mode arm is admitted
only in `pv2-deadman` (`pv_edge_needs_deadman` otherwise). `pv-pt-mix` needs
`0x0051` = 1 (p29; `pv_pt_mix_needs_edge_mode`) and has no dead-man, so it is
refused in both modes for now.

Measured on drive 1, 19 November 2026 (`0x4EEA`/`0x0029`,
[wired bench 14](reports/2026-11-19_wired_bench_14_velocity_jog_pv.md)):
records 1-8 at 12, 18, ..., 54 rpm, level mode, 1000 ms each, ran at
200, 300, 398, 496, 597, 700, 797 and 898 increments/s against 200-900 (PV1,
within 1 %). In edge mode a 50 ms and a 3000 ms trigger each started a run
that went on until the prepared stop (1.16 s and 4.17 s, PV3), and in the
`pv2-deadman` layout the dead-man lapse at 0.5 s ended a run of record 2 at
30 rpm 0.92 s after the ON, before the prepared stop at 2.08 s (R6). Not run:
a PIN change during a held run (PV2), the p29 mixed PV/PT method (PV5) and a
shared three-drive run (PV6) in wired bench 14. Negative PV words (PV4)
passed in wired bench 21. Later PV6 runs include first-start failures and
passing repeats. Stage 07 verifies per-drive cleanup offline and retains
the first-start failures for qualification. See the [velocity closeout](reports/2026-12-28_ess_07.md).

The current [bench evidence](archive/reports/ess_release_16_2026-10-04.json) reads
position, speed and shared starting-speed records 1 and 16, preserving raw
words and timing. The [first campaign](archive/reports/ess_release_16_attempt1_2026-10-04.json)
changes all three scalar fields in PT record 1 and PV record 16, verifies
matching stored readbacks, explicitly restores the original values and
verifies restoration. All other records retain native coverage; these narrow
physical cases do not qualify every index, value, activation or persistence.

Shared starting-speed record 1 has a retained hardware discrepancy. A single
requested change from 0 to 1 produced a checked FC06-shaped frame with
unconfirmed source, followed by confirmed readback 0. The operation correctly
returned `READBACK_MISMATCH`, retaining execution `UNKNOWN` and uncertainty.
Delayed non-changing reads minutes later still returned 0, excluding observed
readback lag as the explanation over that interval. No write was replayed and
no speculative restore was sent. Independent response-source/device-acceptance
evidence or exact firmware semantics is still required to identify the cause.
The read path remains usable; the failed write is not hardware-qualified.

On 16 November 2026 the case was rerun on purpose on drive 1, with raw traffic
([unattended bench tests](reports/2026-11-16_unattended_bench_tests.md)).
Each of 1, 10, 60 and 180 written to `0x0130` received an exact,
source-confirmed FC06 echo, and every readback was still 0. Record 2
(`0x0131`, 1) and record 16 (`0x013F`, 100) read back their values and were
restored. A full typed read sweep found no other register holding the written
values. Firmware `0x0029` acknowledged the writes. The reason for the
zero readback remains unknown. The setter reports `READBACK_MISMATCH`.

The same session changed speed, acceleration and deceleration by one native
step in all 16 PT and all 16 PV records of drive 1, and in records 1 and 16 on
drives 2 and 4. Every change and every restoration was acknowledged and read
back. Record execution through the PT trigger is measured above (wired bench
13).

Consumers must size storage using their installed types and target ABI.
Historical context sizes are retained in the [segment report](archive/reports/ess_release_16_2026-10-04.md)
and [control-settings report](archive/reports/ess_release_17_2026-10-04.md#storage-verification-and-handoff);
they are not current portable ABI guarantees.
The application retains larger settings contexts/cache and console storage
in PSRAM; capture/driver state and stacks remain internal. The report records
actual memory watermarks and service/capture gaps for the named image.

FieldCore integration remains consumer-owned. Its current motor module and bus
owner retain exact command identities, independent stop results and uncertain
write effects. This application owns its terminal qualification and segment
configuration policy. The core imports no FieldCore, UART, MCU, console or
scheduler types.

The [fresh combined audit](archive/reports/ess_release_16_17_audit_2026-10-04.md) checks
stored-segment and control-setting contracts. Write acknowledgement or checked device
rejection requires qualified frame closure within the retained write budget;
late checked bytes stay raw evidence with unknown execution. An on-time closure
delivered later keeps its original classification. The Python checker follows
the same rule.
