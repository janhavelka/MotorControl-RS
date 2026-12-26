# Bus faults, link-loss pulls and the 38400 rule, 7 December 2026

Scope: repeat the 5 December bus faults
([owner session 2](2026-12-05_owner_session_2.md)) and find their cause, run
the owner-attended pulls of wired bench 18, and fix the 38400 first-reply
rule. The owner was present (D16); no rewiring, no DIP change, no
instruments. Drives 1, 2 and 4 on COM13 (ESS23-RS20, `0x4EEA`/`0x0029`),
all at 115200 8N1 at the start. Image Q (`396128e`, SHA-256
`0C51DAA9…7744`) for Phase A and the pulls; image R (`e57ea1e`, SHA-256
`A3EC3D63…251A`, image Q plus D17) for the 38400 run. Work files:
`build/bench/2026-12-07_bus_faults/`, `build/bench/2026-12-07_all38400/` and
the `build/bench/2026-12-07_wb18_*` run folders (not committed).

## Hardware checks against the manual

- Power/RS485 terminal: 1 B-, 2 A+, 3 RGND, 4 NC, 5 GND, 6 +DC. Power and
  RS485 share this one 6-pin plug, so no drive-only RS485 break exists on this
  fixture.
- Supply: the manual gives 24/36/48 V (minimum/typical/maximum). The bench runs
  at 24 V, the minimum. No undervoltage alarm (ALM three blinks) was seen.
  No supply waveform was recorded under load.
- Termination: the manual puts the 120 Ω terminator (SW1) at the master and
  the last slave. The bench has only the controller's terminator and no bias.
  Idle and same-speed traffic stayed clean in these trials. The electrical
  contribution of termination and bias was not isolated.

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

The host saw `E2` at about +0.5 ms, as on 5 December. None of the drives
was configured for 38400 in Phase A. This byte alone cannot identify
a responder or establish a valid 38400 reply.

## Evidence on the 5 December faults

On 5 December drive 2 used 38400 and drives 1 and 4 used 115200.
The repeated `E2` during mismatched probes and the absence of further
drive 1 RX errors after returning drive 2 to 115200 support a link
to mixed rates. The captures do not identify which device transmitted
or establish the mechanism of the RX errors.

The ten-minute stream with no host TX did not recur here. Its bytes
and source were not captured. The [5 December record](2026-12-05_owner_session_2.md#unresolved-bus-faults)
reports three RX errors in four drive 1 configuration reads before
the return to 115200. The short clean controls in Phase A cannot
explain the long stream or exclude an intermittent fault on the
original mixed-rate bus.

A second, separate mechanism: drive 2's correct 38400 replies start
1.28-1.30 ms after TX end, inside the fixed 1750 µs t3.5. The host then
refused every 38400 reply as `EARLY_REPLY`.

The idle samples and same-speed controls passed. They cannot exclude
intermittent electrical faults.

## Fix: the 38400 first-reply rule (D17)

ESS 8N1 at 38400 now uses a first-reply gap of 35 bit periods rounded up
(912 µs), as 304 µs at 115200. Admission and final frame closure keep the
1750 µs t3.5. This was the D17 policy. [D20](2026-12-09_owner_session_3.md) later
extended the ESS 115200 exception to the other reviewed formats. Native tests
cover a 1.29 ms reply (accepted) and a 0.5 ms reply (`EARLY_REPLY`).

## All three drives at 38400 (image R)

Every drive changed speed at the same power cycle, so the bus never held two
speeds. Each change used the ordinary communication session (begin FC06 sent
once, confirm before, save inside the session, confirm before again, finish),
two saves per controller boot with an interlocked controller reset between.
Restoration was prepared first: the same route back, and the `unconfirmed`
route if 38400 did not answer.

| Step | Result |
| --- | --- |
| PR: drive 4 profile words back from the U1 values (image R) | PASS (`0x0025` 20000 to 5000; drives 1 and 2 already equal) |
| Stage 38400 on 1 and 2, controller reset, stage on 4 | PASS: 3 saves; each table = S1 + `config.baud` 1; compare before the reset 573 fields, only the two named differences |
| Owner power cycle; host 38400 8N1 | First answer from 1, 2, 4 |
| Probes, 5 per drive | 15/15 clean; first reply byte +1.24..1.30 ms after TX end; no RX error |
| Full tables | PASS on 1, 2, 4 (S1 + `config.baud` 1) |
| Idle 3 s | 0 bytes, 0 RX errors |
| Velocity 30 rpm for 1 s on 1, 2, 4 (fast stop prepared; velocity words restored and read back) | Each stopped by its own end; 491-493 counts each; 162 transactions, 0 failed, 0 RX errors, 0 capture faults |
| Route back: drive 1, plain controller reset, drives 2 and 4 | PASS: 3 saves; tables = S1 |
| Owner power cycle; host 115200 8N1 | 15/15 clean probes, +437..478 µs; idle silent; baseline compare 573/573 equal |

38400 8N1 works on drives 1, 2 and 4 when every drive uses it. This covers
reads, finite velocity runs, staging and saves at 38400, not a long run.

## Ten-minute soak at each baud rate (image R)

All three drives at the same 8N1 baud rate each time: 115200, then 38400,
19200 and 9600, then back to 115200 (four owner power cycles, twelve saves,
two per controller boot). The soak script
(`build/bench/2026-12-07_all38400/soak.py`) loops for 10 minutes: probe,
read-state and read-config of 1, 2 and 4 back to back; every 60 s a 1 s
velocity run at 30 rpm on each drive (fast stop prepared, velocity words
restored and read back, travel checked); every 120 s a full table of one
drive. Full tables of all three before and after. Each baud rate was first
checked with 5 probes per drive under `debug raw` and 3 s of idle.

| Baud | First reply after TX end | Host reply gap | Reads | Velocity runs (counts) | Frames | Failed | RX errors |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 115200 | 435-478 µs (two of 36 at 570 and 597 µs) | 304 µs (D17) | 6705 | 30 (493-495) | 22101 | 0 | 0 |
| 38400 | 1.24-1.34 ms | 912 µs (D17) | 5823 | 30 (490-494) | 19428 | 0 | 0 |
| 19200 | 2.48-2.68 ms | 1823 µs (t3.5) | 4788 | 30 (486-490) | 16224 | 0 | 0 |
| 9600 | 4.94-5.04 ms | 3646 µs (t3.5) | 3150 | 30 (489-493) | 11250 | 0 | 0 |

Every table check matched S1 plus the baud word; idle was silent at every
rate. The drive answers about five characters after the
request at every rate. At 19200 and 9600 that is later than t3.5, so the
ordinary rule already accepts it; no new rule is needed there. Reply times
are polling-timestamp bounds, not wire measurements.

The first 115200 soak attempt stopped after 200 s when the harness reached
its default 16 MiB evidence cap (2193 reads, 0 failures until then); the
rerun used a 96 MiB cap. Not tested: 8N2, 8E1 and 8O1, runs longer than
10 minutes, and group or input-started motion at the slower rates.

## Link-loss pulls (wired bench 18)

The owner pulled the controller-side RS485 connector (L2, L4) and the
controller's USB cable at the board (U1).

| Case | Recorded | Offline verdict | Notes |
| --- | --- | --- | --- |
| L2 (first try) | NOT RUN | - | The pull came too late. The owner was told that motion starts after 30-60 s; it starts about 3-5 s after launch |
| L2b velocity 60 rpm, trunk out | sent PASS, drive-reported FAIL | PASS | The run's end stop failed with the loss, so it was sent once. Drive 4 feedback on return supported continued motion (D11). No speed measurement was available over the broken link. After the return: one fast stop observed, standstill, JOG restored. Link silent 1.8-4.8 s. The recorded FAIL came from a bracket bug (`7bcc10f`) |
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
stayed in RAM. The PR case restored them before the 38400 saves.

## Ending state

Image R on the board. Drives 1, 2 and 4 at 115200 8N1 (stored and active),
enabled, stopped and alarm-free; baseline compare 573/573 equal; bench
outputs off; COM13 closed. The 38400 run used six saves and two owner power
cycles; the baud soaks used twelve saves and four power cycles.

## Open

- The ten-minute trials establish no longer endurance. At 115200,
  [8E1](2026-12-09_owner_session_3.md) and [8O1 and 8N2](2026-12-10_owner_session_4.md)
  passed later fixture checks. Other rates need separate evidence.
- The ten-minute stream: cause unproven (capture missing). It was not seen on
  a single-speed bus today.
- Termination and bias against the manual's recommendation (no instrument).
