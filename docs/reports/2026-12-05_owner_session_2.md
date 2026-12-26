# Owner session 2 at the bench, 5 December 2026

Scope: the owner-attended session plan
([prompt](../archive/prompts/ess_wired_bench/owner_attended_session.md)) on the
existing wiring. D16 applied while the owner was present; no rewiring, no DIP
change, no instruments. Drives 1, 2 and 4 on COM13 (ESS23-RS20,
`0x4EEA`/`0x0029`), one shared supply: every power cycle restarts all three.
Images: P (`50470bc`, SHA-256 `BF0DC532…F078`) for the cases, then Q
(`396128e`, SHA-256 `0C51DAA9…7744`) for the drive 2 route back. The
harness and runners were committed before their bench use (`50470bc`,
`aa2b162`, `44f7417`). Work files: `build/bench/2026-12-05_owner_session_2/`
(not committed).

| Case | Prompt | Result |
| --- | --- | --- |
| T12 encoder resolution 2000 in RAM | 15 | FAIL: drive 4 hunted violently; encoder changes refused again (`44f7417`) |
| R1 HW-01 sequence | 16 | NOT REPRODUCED in 24 tries |
| R3 Q04 move | 16 | NOT REPRODUCED in 3 tries + the 500/500 control; cause unresolved without supply data |
| C1 drive 2 baud 38400, no save | 17 | Reverted (115200 and S1 after the cycle) |
| P2 X3 = 5 unsaved | 17 | PASS (X3 = 0 after the cycle) |
| P3 saved input filter 5 and X3 = 5 | 17 | PASS across two cycles |
| P4a stop input pulse during a move | 17 | PASS (input-stopped, as the S1 runs) |
| P4b, P4c input held across a power-up | 17 | Host refused the move before TX (`stop_input_active`, `limit_input_active`); drive reaction unresolved |
| P5 drive 4 back to S1 | 17 | PASS |
| Inherited 10 `0x0019` = 1, 11 `0x0017` = 1 saved | 10, 11, 17 | PASS; order 1 swaps the position words only after a restart |
| C2 38400 8N1 on drive 2 | 17 | FAIL: no checked exchange at 38400; drive 2 routed back by the fixture-only `unconfirmed` route |
| C2 115200 8E1 | 17 | NOT RUN (see C2) |
| 18 L1-L4, U1; 16 F4 | 16, 18 | NOT RUN: each pull must land inside a 5-12 s motion; the owner chose to skip timed pulls |
| D1, D2, K1 (DIP) | 17, 19 | NOT RUN: DIP changes not approved today |
| 13 `0x0050` = 1, 11 `0x0018` = 1, 19 B1-B3, 12, 13 W0b | 11-13, 19 | NOT RUN (no route, one shared supply, fixture changes) |

## Saves and power cycles

Saves through the save gate, stated facts and snapshot/begin/verify/finish
(each verify after the 2 s post-save hold of image O/P):

| Save | Drive | Stored change | Run |
| --- | --- | --- | --- |
| A | 1 | word order 1, over-limit 1 | pre1 |
| B | 1 | back to S1 | post1 |
| C | 4 | input filter 5, X3 = 5 | pre2 |
| D | 4 | back to S1 (P5) | post3 |
| E | 2 | baud 38400 | pre5 |
| route back | 2 | baud 115200 (S1) | `unconfirmed` route, echo only |

Eight owner power cycles (1, 1b, 2, 3, 4, 5, 5b, 6). The JOG witness proved
1 to 4; drive 2's stored baud taking effect proved 5 and 6; 5b rests on the
owner's done and the end of the stream. Two interlocked controller resets (r1, r2)
passed; r3 was skipped because no later case needed a save.

## T12 (prompt 15)

Drive 4 encoder resolution 2000 written in RAM (stored 4000). A +200 move
gave a feedback change of 240 (ratio 1.2), then the motor hunted by about ±12
increments with loud vibration and reported RUNNING. `stop fast` could not end
it. The runner then sent plain `motor-release`, which was refused
`axis_conflict` after the failed stop; that also blocked the restore to 4000.
A controller reset cleared the block and `motor-release 4` released the motor.
The encoder word stayed at 2000 until power cycle 1 reloaded 4000.

Fixes (`44f7417`): encoder resolution changes are refused again
(`encoder_change_refused`; only the exact restore is admitted), and the T12
runner uses the qualified release after a failed stop.

## R1 and R3 (prompt 16)

R1: three runs of the HW-01 sequence on drive 4 (3000 steps at 60 rpm,
`position interrupt` at about 1.75 s, 6 s wait, `stop normal`). 24 tries, all
normal: motion 1, speed 0, stop observed. The 9th try of each run stopped at
the evidence headroom guard. HW-01 is not reproduced; the 2 November case
stays open.

R3: three Q04 moves (2700 rpm, 20000 steps, 100/100 ramps) and the 500/500
control. No missing reply, no lost setting, no canary drop, no alarm. Without
supply data the October cause stays unresolved.

## Persistence (prompt 17)

- C1: drive 2 baud 38400 written without a save; after cycle 1 drive 2
  answered at 115200 with its S1 table. A baud write takes effect only at a
  restart (C1 and C2 evidence).
- P2: drive 4 X3 = 5 written without a save reverted to 0 at the next
  restart, twice: written in pre1, read 0 after cycle 1 (drive 4 table = S1);
  written in pre5, read 0 after cycle 6 (cycle 5's check aborted at C2).
- P3: drive 4 input filter 5 and X3 = 5 saved (save C) and read back after
  cycles 2 and 3.
- Inherited 10/11: drive 1 word order 1 and over-limit 1 saved (save A). After
  cycle 1 both read back, and the position words are low word first (swapped).
  Wired bench 10 saw no swap within a power cycle, and the saved setting was reflected in the
  position read after restart. After the route back (save B, cycle 1b) the layout is high word first
  again.
- P4a: with X3 = 5 stored, a 200 ms `mosfet2` pulse during a +3000 move stopped
  it (input-stopped). The first two attempts were harness faults
  (`motion-profile` busy; an interlock read refused). The P3 FAIL in the rerun
  is the cancelled P4a move's `profile.target` word, not a stored change.
- P4b, P4c: `mosfet2` (stop) and `relay2` (limit) held across a power-up. The
  host refused the planned move before TX. No motion was commanded, so the
  drive's own reaction to the held input is unresolved.
- P5: input filter 2 and X3 = 0 saved (save D); all tables equal S1 after
  cycle 4.

## C2 38400 and the drive 2 route back

Save E stored baud 38400 on drive 2 (gate PASS). After cycle 5 the
confirmation at 38400 failed `ILLEGAL_VALUE` with both confirmations spent, so
the plan aborted. No trace was captured for that confirmation.

Diagnostics (reads only, raw traffic on):

- Ordinary probe of drive 2 at 38400, twice: one byte `E2` about 0.5 ms
  after TX end, then `EARLY_REPLY` (the reply gap at 38400 is 1750 µs). The
  host never assembled a frame.
- With the fixture-only `unconfirmed` route (below), drive 2 answered the same
  model read at 38400 with a clean reply `02 03 02 4E EA 48 6B` (valid CRC),
  starting 1.30 ms after TX end. The baud and save echoes were also clean and
  started 1.28 ms after TX end.
- A clean reply 1.3 ms after TX end is still earlier than the 1750 µs gap, so
  the ordinary path refuses it as `EARLY_REPLY` either way. The host has no
  ESS turnaround rule outside 115200 8N1, so it cannot check any exchange at
  38400 on this bench.
- Unresolved: why the ordinary probes saw `E2` at 0.5 ms while the
  window saw `02` at 1.3 ms. Missing: a bus capture at 38400 during an
  ordinary probe.

C2 115200 8E1 was not run. The same reply-gap rule refuses 8E1, and the
`unconfirmed` route has no format frame to route back.

Route back (owner's choice): image Q adds the bench-fixture command
`unconfirmed ADDRESS probe | baud 115200 stationary route-back | save
stationary route-back`. Each sends one checked-built unicast frame once and
keeps every byte of a 200 ms window as unread evidence. At 38400 it sent the
baud 0 write and then the save, once each. Both echoes were heard exactly
(`020600140000C9FD`, `0206002D004299C1`). The firmware does not count them as
confirmation. A 3 s quiet time followed the save. After cycle 6, drive 2
answered its first probe at 115200 and its full table equals S1.

## Unresolved bus faults

[7 December](2026-12-07_bus_faults.md) reproduced the early `E2` with
all drives at 115200. After the 38400 first-reply check changed, the
three drives passed together at 38400 8N1. The later [8E1](2026-12-09_owner_session_3.md)
and [other format and address checks](2026-12-10_owner_session_4.md)
used different images. These results leave the source of the stream open.

- **Stream (about 15:20-15:30).** After the first 38400 probes the host UART filled
  its 64-entry capture with validly framed bytes at 115200 while the host sent
  nothing. This lasted across controller resets and ended at power cycle 5b.
  `recover` reported `recovered`, but recovery was required again at once. The
  byte content and the source drive were not captured. Not reproduced since.
- **RX error during drive 1 config reads (image Q, drive 2 at 38400).** Three
  of four `read config 1` runs had one UART RX error, which set
  `recovery_required` (6 frames, all checked OK). Drive 4 config reads and the
  identity reads of drives 1 and 4 had none. With drive 2 back at 115200: none in two
  config reads and 228 table frames. The error correlates with drive 2 at
  38400; the cause is not established. Missing: a bus capture of the drive 1
  config read with drive 2 at 38400.

## Ending state

Image Q. Drives 1, 2 and 4 at 115200 8N1, stored images and RAM equal S1:
`baseline-compare` 573/573 equal, after the post-cycle-6 tables. Drives
enabled, stopped and alarm-free; bench outputs off; COM13 closed.
