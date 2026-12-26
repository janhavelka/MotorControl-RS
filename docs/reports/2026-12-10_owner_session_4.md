# Owner session 4 at the bench, 10 December 2026

Scope: the rest of the [owner session 3](2026-12-09_owner_session_3.md) route
back (C2 8O1 check, 8N2, 8N1), then wired bench 17 D1, D2 and S3, with D19 in
force and the owner doing the power cycles and DIP steps. Drives 1, 2 and 4
on COM13 (ESS23-RS20, `0x4EEA`/`0x0029`), one shared supply. Image T
(`ec30d01`, SHA-256 `797A4507…68BE`) throughout; no flash. Work files:
`build/bench/2026-12-09_owner_session/` (not committed).

| Case | Prompt | Result |
| --- | --- | --- |
| C2 115200 8O1 | 17 | PASS on 1, 2, 4 (run `o1e`) after the power cycle; two earlier checks failed because the drives had not restarted |
| C2 115200 8N2 | 17 | PASS on 1, 2, 4 (run `n2c`) |
| C2 route back to 115200 8N1 | 17 | PASS (run `n1c`); baseline-compare 573/573 (`reset_d0`) |
| D1 drive 2 to custom address 20 | 17 | PASS (runs `d1a`, `d1b`, `d1c`); harness stop and a firmware view finding below |
| D2 drive 2 back to DIP 2, custom node 0 | 17 | PASS (runs `d2a`, `d2c`) |
| S3 discovery | 17 | Active tuple PASS; address 20 silent; foreign tuples incomplete (below) |
| Final state | — | baseline-compare 573/573, no difference (`reset_final`) |

## C2: 8O1, 8N2 and the route back

Checks `o1c` and `o1d` failed: drive 1 gave no checked reply in 240 probes at
8O1 (`NO_RESPONSE`, `RX_ERROR` with 0 bytes). A read-only scan (`scan.py`)
showed all three drives still answering only at 8E1, and the tables at 8E1
read format word 3 in RAM. The drives had not been power-cycled since the
8O1 save. After the owner's power cycle, `o1e` passed. This confirms on
hardware that code 3 is 8O1.

Each later format step used the same route as 8E1 in session 3. Drives 1 and 2
were staged and saved in the communication session, then came an interlocked
controller reset at the active format (`reset_fmt.py`), then drive 4. Each
step ended with a power cycle and a check at the new format. Every check
passed: 15 or 18 probes all answered, the tables of drives 1, 2 and 4 equalled
S1 plus the format word, and 3 s of idle bus showed no byte and no RX error.

| Format | Staging runs | Check | First-reply delay, µs (min/median/max, 18 probes) |
| --- | --- | --- | --- |
| 8O1 (`0x0015` = 3) | session 3 | `o1e` | 421 / 456 / 538 |
| 8N2 (1) | `n2r0`, `n2a`, `n2r`, `n2b` | `n2c` | 420 / 441 / 461 |
| 8N1 (0) | `n1r0`, `n1a`, `n1r`, `n1b` | `n1c` | 436 / 457 / 609 |
| 8N1, after D2 | — | `d2c` | 416 / 457 / 537 |

All are inside the D20 window: later than the 304 µs gap and far below the
response timeout. Together with session 3's 8E1 result, D20 is now measured
on drives 1, 2 and 4 in all four formats at 115200.

A saved format took effect at the next power cycle and not before; the
unsaved case was not tried, so whether a save is required stays open.

## D1: drive 2 to custom address 20

Before: drive 2's S1 gate passed and the node record stored `0x0013` = 0
from read 61. The facts stated were address 20 and `dip-off`.

1. `communication begin address 20` sent `02 06 00 13 00 14 78 33`, and
   drive 2 echoed it exactly at address 2. The core settles an address write
   as `ADDRESS_ACK_UNRESOLVED` (detail 19, execution unknown), by design: an
   echo at the old endpoint does not show activation. `bench_probe`'s
   `communication_campaign` stops on any non-OK write outcome, so run `d1a`
   stopped there. Nothing was resent.
2. Run `d1b` continued the open session: host before, confirm before at
   address 2 (`0x0013` reads 20), then a save inside the session (verified,
   finished). The drive still answered at address 2 after the write.
3. The owner switched the power off, set drive 2's SW3 OFF (all address
   switches OFF) and switched the power on.
4. Run `d1c`: host requested, confirm requested at 20 (observed address 20),
   finish. The identity at 20 read active node 20, raw DIP 0. Probes of 2 were
   silent 3/3; drives 1 and 4 answered.

So on this image the write is acknowledged at the old address. The new
address takes effect only at the restart with SW2-SW5 OFF. Raw DIP reads 0
with all switches OFF, as it read 1, 2 and 4 with one switch ON; the decoder
still reports `mapping_conflict_unresolved` against the p68 bit map.

**Firmware finding: wiring view after an address change.** Run `d1c` then
failed in its after-snapshot. `wiring` for target 2 (now at address 20)
replied with every source `board` but `board: null`. `communication finish`
moves the selected endpoint to address 20. The declarations keep their
sources from address 2's board row, while `boardDeclaration()` looks up the
board row by the current address 20, which the board does not list. The
harness check correctly refuses a board source without a board value. A local
`useaddr 2` made the view consistent again. No flash was done at that point
because a controller reset would have lost the node record that D2 needs.
Fixed after the session: a finish that moves the drive to another address now
starts it from that address's board entry, or UNKNOWN without one, as `useaddr`
does (native regression `addressChangeRestartsWiring`). The tested image T predated that fix. The regression checks the
address change in software. It adds no later live D1 trial.

## D2: drive 2 back to address 2

With the power off, the owner set SW3 ON again, then switched the power on.
Run `d2a`:

- drives 1, 2 and 4 answered on the first probe; address 20 was silent 3/3;
- drive 2's gate equalled S1 except custom node 20, so DIP 2 took precedence over stored address 20
  with SW3 ON;
- `persistence node restore 0 61 dip-observed` wrote `0x0013` = 0
  (previous 20, readback 0), then saved (verified, finished);
- drive 2's table equalled S1.

After the owner's final power cycle, check `d2c` passed: probes, all three
tables equal to S1, idle bus clean.

## S3: discovery

Run `s3a` at 115200 8N1, addresses 1-8 with identity: drives 1, 2 and 4 were
found with identity `[20202, 41, n, n]`; addresses 3 and 5-8 were silent; the
scan restored the host. A probe of address 20 (run `s3c`) was silent.

Discovery at the foreign tuples found no valid frame, but no sweep finished.
Each stopped on its first transport fault with the documented host interlock
(phase 4). Each was repaired explicitly with `recover`, `discover restore` and
`discover finish`; there was no automatic retry.

| Tuple | Stopped at | Fault | RX bytes | RX errors |
| --- | --- | --- | --- | --- |
| 38400 8N1 (three runs) | address 2, then address 1 twice | `EARLY_REPLY`, then `LENGTH` twice | 1, 2, 2 | 0, 0, 1 |
| 115200 8E1 | address 6 | `RX_ERROR` | 0 | 1 |
| 115200 8O1 | address 6 | `RX_ERROR` | 0 | 1 |
| 115200 8N2 | address 1 | `RX_ERROR` | 0 | 1 |

- **8N2:** an 8N1 response to a request with an extra stop bit could
  give the 8N2 receiver a line error. No response format was captured.
- **38400:** the byte `E2` 497 µs after the request to address 2 matches
  [7 December](2026-12-07_bus_faults.md). Its sender was not identified.
  The two bytes about 64.5 ms after the request to address 1 (the
  same in two runs) are not explained.
- **8E1 and 8O1:** the line errors after address 6 are not explained.

The 5 December sweeps at 38400 and 8E1 were silent. Missing measurement: the
errored bytes and which drive sent them (a logic analyzer, or an RX capture
that keeps errored bytes). Full silence of the drives at the foreign tuples
is therefore not shown.

Run `s3b` was a harness fault: `discover finish` was skipped for a scan in
phase 5 with `owned` false and `released` false, so the next begin was refused
`busy`. The repair now finishes in that case. No frame was sent by the refused
scans.

## Saves

| Drive | Stored change | Run |
| --- | --- | --- |
| 1 | format 8N2 | `n2a` |
| 2 | format 8N2 | `n2a` |
| 4 | format 8N2 | `n2b` |
| 1 | format 8N1 | `n1a` |
| 2 | format 8N1 | `n1a` |
| 4 | format 8N1 | `n1b` |
| 2 | custom address 20 | `d1b` |
| 2 | custom node 0 | `d2a` |

At most two saves per controller boot, with interlocked resets `n2r0`, `n2r`,
`n1r0`, `n1r` and `reset_d0` between them. Saves across sessions 3 and 4:
drive 1 four, drive 2 six, drive 4 four.

## Harness limits found

- `communication_campaign` stopped on `ADDRESS_ACK_UNRESOLVED` (detail 19)
  for an address write, although that is the designed outcome and the next
  step is confirm before. The session script continued it by hand. Fixed
  after the session; the campaign now continues to the confirmation read.
- A wiring view with a board source but no board value (the firmware finding
  above) stops every cached snapshot.

## Ending state

Baseline. Image T is flashed; the controller booted at the `reset_d0` reset.
Drives 1, 2 and 4 are at addresses 1, 2 and 4 (SW2, SW3, SW4 ON; SW1 OFF on
all), at 115200 8N1 with custom node 0. They are stopped and alarm-free, and
baseline-compare reads 573/573 with no difference. Bench outputs are off and
COM13 is closed.
