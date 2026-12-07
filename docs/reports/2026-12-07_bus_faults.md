# Bus faults, link-loss pulls and the 38400 rule, 7 December 2026

Scope: repeat the 5 December bus faults
([owner session 2](2026-12-05_owner_session_2.md)) and find their cause, run
the owner-attended pulls of wired bench 18, and fix the 38400 first-reply
rule. The owner was present (D16); no rewiring, no DIP change, no
instruments. Drives 1, 2 and 4 on COM13 (ESS23-RS20, `0x4EEA`/`0x0029`),
all at 115200 8N1 at the start. Image Q (`396128e`, SHA-256
`0C51DAA9…7744`). Work files: `build/bench/2026-12-07_bus_faults/` and the
`build/bench/2026-12-07_wb18_*` run folders (not committed).

## Hardware checks against the manual

- Power/RS485 terminal: 1 B-, 2 A+, 3 RGND, 4 NC, 5 GND, 6 +DC. Power and
  RS485 share this one 6-pin plug, so no drive-only RS485 break exists on this
  fixture.
- Supply: the manual gives 24/36/48 V (minimum/typical/maximum). The bench runs
  at 24 V, the minimum. No undervoltage alarm (ALM three blinks) was seen.
  Heavy motion at 24 V has no margin; nothing today pointed to the supply.
- Termination: the manual puts the 120 Ω terminator (SW1) at the master and
  the last slave. The bench has only the controller's terminator and no bias.
  Idle and same-speed traffic stayed clean (below), so this did not cause the
  faults. It stays an open electrical point.

## Phase A: a 38400 frame on a 115200 bus

All drives at 115200. The host sent model reads at 38400 (no writes, no
saves). Each trial cleared, released its operation and read `stats` before
and after.

| Step | Frames | Result |
| --- | --- | --- |
| A0: probes 1, 2, 4 at 115200 | 3 | 3 clean replies, starting +436..439 µs |
| Idle 3 s at 115200, then at 38400 | 0 | 0 bytes, 0 RX errors |
| A1/A2: probe and `unconfirmed` probe of empty address 3, 5 each | 10 | Probes: 3 NO_RESPONSE, 2 RX_ERROR. `unconfirmed`: 4 SILENT, 1 RX_ERROR |
| A3/A4: drive 2 (at 115200), 5 probes and 3 `unconfirmed` | 8 | Probes: 3 EARLY_REPLY (one byte `E2` at +497..657 µs), 2 NO_RESPONSE. `unconfirmed`: `E2 FE` at +517 µs once, 2 SILENT |
| A5: drives 1 and 4, 3 probes each | 6 | Drive 1: 2 LENGTH (`C6F6E3FE23FC`, `22FE`, both starting +64.5 ms), 1 NO_RESPONSE. Drive 4: 2 NO_RESPONSE, 1 RX_ERROR |
| Idle 3 s at 38400, then at 115200 | 0 | 0 bytes, 0 RX errors |
| A9: probes 1, 2, 4 at 115200 | 3 | 3 clean replies, starting +457..477 µs |

Drives at 115200 react to a 38400 frame: some transmit, and the host reads
their 115200 bytes as garbage at 38400. The `E2` at about +0.5 ms is the same
byte seen on 5 December, and it appeared here with every drive at 115200. It is a
reaction of an off-speed drive, not drive 2's 38400 reply.

## Cause of the 5 December faults

The bus held two speeds at once: drive 2 at its saved 38400, drives 1 and 4
at 115200. On such a bus each frame is garbage to the drives at the other
speed, and they sometimes transmit. That explains:

- the `E2` at +0.5 ms during ordinary probes of drive 2 at 38400 (drive 1
  or 4 reacting);
- the RX errors in drive 1 config reads at 115200 while drive 2 sat at 38400
  (drive 2 reacting), and none after its route back.

The ten-minute stream of validly framed bytes with no host TX fits two
off-speed drives triggering each other. This is not proven: its bytes and
source were not captured, and it was not repeated today.

A second, separate mechanism: drive 2's correct 38400 replies start
1.28-1.30 ms after TX end, inside the fixed 1750 µs t3.5. The host then
refused every 38400 reply as `EARLY_REPLY`.

No evidence of a wiring, termination or supply fault: idle listening at both
speeds was silent, and same-speed traffic before and after was clean.

## Fix: the 38400 first-reply rule (D17)

ESS 8N1 at 38400 now uses a first-reply gap of 35 bit periods rounded up
(912 µs), as 304 µs at 115200. Admission and final frame closure keep the
1750 µs t3.5. Other tuples and the Lichuan profiles keep t3.5. Native tests
cover a 1.29 ms reply (accepted) and a 0.5 ms reply (`EARLY_REPLY`). The
per-drive qualification is the 38400 run below.

## Link-loss pulls (wired bench 18)

The owner pulled the controller-side RS485 connector (L2, L4) and the
controller's USB cable at the board (U1).

| Case | Recorded | Offline verdict | Notes |
| --- | --- | --- | --- |
| L2 (first try) | NOT RUN | - | The pull came too late. The owner was told that motion starts after 30-60 s; it starts about 3-5 s after launch |
| L2b velocity 60 rpm, trunk out | sent PASS, drive-reported FAIL | PASS | The run's end stop failed with the loss, so it was sent once. Drive 4 kept turning while the link was out (D11). After the return: one fast stop observed, standstill, JOG restored. Link silent 1.8-4.8 s. The recorded FAIL came from a bracket bug (`7bcc10f`) |
| L4 group +20000, trunk out | PASS | - | Each member completed alone |
| U1 drive 4 +20000, USB out | FAIL (harness) | PASS | No controller restart (clock continuous); result 668 succeeded/observed, 42 polls; drive 4 at 39555 + 20000, stopped, no alarm. The harness failed on the move's terminal line (below, `1bc6f39`) |
| L1, L3, 16 F4 | NOT RUN | - | Need an RS485 break at one drive only; the drive's plug also carries its power |

U1 harness failure: the 20 s move outlasted the USB pull. The firmware keeps
unsent console output until a host reads it, so the move's terminal line
arrived in the new session right after `health`, and the trailing-line check
refused the partial line. `Console.inherit` now declares such an operation
before the first command. Its line is matched on the original request ID,
command and operation ID, and recorded. `result` remains the checked read.
U1's after session also skipped its restoration: drive 4's move profile words
stayed in RAM. They must be restored before any save on drive 4.

## Open

- 38400 on all three drives: pending at the time of this record.
- The ten-minute stream: cause unproven (capture missing).
- Termination and bias against the manual's recommendation (no instrument).
