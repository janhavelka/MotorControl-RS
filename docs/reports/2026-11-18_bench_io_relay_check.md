# Bench I/O relay check, 18 November 2026

Owner request: pulse both board relays a few times so the owner can confirm
they switch. First hardware use of the [bench I/O fixture](../bench_io.md).
The first relay pulses preceded the terminal wiring. The final map and drive 4 Y0 results follow below.

## Setup

| Item | Value |
| --- | --- |
| Board | COM13, USB `303A:1001`, serial `3C:0F:02:CD:6B:98`; identity checked before opening. COM15 not opened |
| Board supply | The owner reports it is the drives' supply; voltage not measured or recorded |
| Image before | MotorControl-RS 1.0.0, protocol 3, recorded as `f7368a2`; owner idle, drive 1 selected |
| Image flashed | `bench_s3_load_timer` built from `afe3588` (firmware sources unchanged at `01db9bf`), SHA-256 `3F3A691D80937EC04E0F1469CA8A702BF9AD41854D1DB57AE07DD81B4125C59D`; esptool verified the hash of all four regions |
| Motor traffic | None. Only `version` and `bench` commands were sent; every reply reported `bus_traffic` false |

## Result

After the flash, `bench` reported the fixture ready, all four outputs off with
reason `boot`, and `aux1` inactive with no edges (nothing connected).

Relay1 (GPIO45) and then relay2 (GPIO18) each got five `bench on NAME 400`
pulses about 1 s apart, with a 2 s pause between the relays. Every pulse ended
by its hold timer (`off_reason` `hold_elapsed`), 400.025 to 400.047 ms after
the recorded on time. `ons` counted 1 to 5 on each relay, and a final
`bench off` left all outputs off.

This shows the commanded GPIO levels and the firmware timing only. The owner
reported hearing both relays click. Contact closure itself was not measured;
no contact feedback was wired.

## Evidence

Retained under `build/bench/`: `2026-11-18_preflash_identify.jsonl`,
`2026-11-18_flash_afe3588.log` and `2026-11-18_relay_check.jsonl`.

## Wired I/O preflight: all drives silent

Later the same day the owner reported the I/O wiring done and the board
powered. The input-map run stopped at its first read: a state read of drive 1
sent 8 bytes and received none. Deliberate single checks followed, each after
one explicit host `recover` (a silent reply latches the owner fault):

| Image | Address 1 | Address 2 | Address 4 |
| --- | --- | --- | --- |
| `afe3588` (bench I/O) | NO_RESPONSE, 8 TX / 0 RX (twice) | NO_RESPONSE, 8 / 0 | NO_RESPONSE, 8 / 0 |
| `f7368a2` (retained `build/multidrive3/image_extra`, flashed for this check) | NO_RESPONSE, 8 / 0 | not sent | not sent |

The old image also received no response at address 1. The owner later
connected the RS485 bus and all three drives answered. This comparison
alone cannot identify the cause of the silence. Drive power and LEDs were
not observed. No
bench output was switched and no write was sent. The `afe3588` image was
flashed back (application region, hash verified); the fixture reports ready
with all outputs off.

Evidence: `2026-11-18_io_map.jsonl`, `2026-11-18_bus_probe*.jsonl`,
`2026-11-18_bus_recover_probe.jsonl`, `2026-11-18_flash_f7368a2_ab.log`,
`2026-11-18_ab_f7368a2_probe.jsonl`, `2026-11-18_reflash_afe3588.log` and
`2026-11-18_reflash_check.jsonl` under `build/bench/`.

## Wired input map

After the owner connected the RS485 bus, the +24 V feed to XCOM and the last
I/O cable, each board output was switched on alone for about 0.3 s while the
input status (`0x0008`) of drives 1, 2 and 4 was read; nothing else was
written. All three drives were enabled, stopped and alarm-free at position 0
(power-cycled), with power-up I/O words `[0,1,2,3,0,0,0,0,0]`.

| Board output | Status bit on drives 1, 2 and 4 | Planned |
| --- | --- | --- |
| `mosfet1` | X0 (raw 1) | X0 |
| `relay2` | X1 (raw 2) | X2 |
| `relay1` | X2 (raw 4) | X1 |
| `mosfet2` | X3 (raw 8) | X3 |

Every bit cleared after its output turned off. The relays are swapped against
the plan; the mapping is kept as wired. Earlier attempts in the same session
read nothing: before the XCOM +24 V link was fitted no input registered, and
drive 4 registered nothing until its I/O cable was connected.

## Y0 search: the board input is held active

The board input became active, with two bursts of edges (connector bounce), at
the moment the last I/O cable was plugged in, and stayed active with no
further edges.

Each drive in turn (4, 1, 2) got wiring declarations, fresh reads, exact I/O
qualification, `0x004C` (Y0) = 9 (custom 0), `0x004F` = 1, then `0x004F` = 0
and `0x004C` = 0, each acknowledged and read back. With the custom bit set,
the drive's output status read Y0 valid (raw 1) on every drive, but the board
input stayed active with no edge on any of them. All three drives ended with
I/O words `[0,1,2,3,0,0,0,0,0]`, stopped and alarm-free.

None of the tested changes produced a board edge in this configuration.
The early hypothesis of a fixed +24 V connection was unverified.
A first script attempt was refused before its
second write (`reads_required`): it read state before settings after a
setting change; the run above reads settings first.

Evidence: `2026-11-18_io_map_2.jsonl` to `_4.jsonl`, `2026-11-18_io_all_on.jsonl`,
`2026-11-18_y0_find.jsonl` and `2026-11-18_y0_find_2.jsonl` under `build/bench/`.

## Initial unloaded readings

The owner measured YCOM at 24 V and the Y0 wire through 1 kΩ to the board
input. With that wire unplugged from the board, a DMM on it read about 24 V
even with no output active. While drive 4's Y0 was switched as a custom output
(8 s on, 8 s off, three cycles from 17:51:28 UTC) the DMM moved between about
23.7 V and 24.9 V, so drive 4 is the drive whose Y0 is wired, and its output
switches.

The meter input impedance was not recorded. These voltage readings do
not determine leakage, output resistance or the internal current path.
The later wiring faults also invalidate the original pull-down proposal.

## Readings with the pull-down fitted

With the 4.7 kΩ pull-down fitted, the board input still read active, and the
terminal sat near 18.4 V whatever any drive's Y0 did. Toggling Y0 on drives 4,
1 and 2 again (8 s and then 2 s phases) changed nothing at the board. The
owner then measured drive 4's Y0 pin against board GND with the board load
connected: it moved between about 23.4 V (off) and 24.7 V (on) in step with
drive 4. Without the drive connected the terminal read 0 V and the board LED
was red; with it, about 24 V and green.

The initial interpretation of an internal diode-like path was unsupported.
The loaded and unloaded readings were taken before both wiring faults below
were corrected.

The board's EasyEDA schematic (CO2Station, board CO2_WIFI, Switching page;
read-only netlist, version not checked) lists relays FTR-B4GA4.5Z-B05 on
the 5 V rail through 10 Ω, MOSFETs XRS130N10LF and an input with 26.7 kΩ,
a DDTC144EE, 100 nF and a 5.1 V zener. Component values were not verified
on the board.

## Sinking wiring: the input now stays inactive

During the first attempted sinking connection the input map passed on all three
drives. The board input read inactive with Y0 off, and stayed inactive with no
edge through five 2 s on/off cycles of drive 4's Y0; the drive's output status
followed every step and the I/O words were restored.

The initial estimate of about 300 Ω between Y0 and YCOM assumed correct
wiring. The subsequent checks invalidated that assumption.
Evidence: `2026-11-18_io_map_6.jsonl` and `2026-11-18_y0_toggle_sink_d4.jsonl`.

## Drive 4 Y0 works when wired sinking

Two wiring faults explained the last two runs: the 4.7 kΩ was first fitted to
GND instead of as a pull-up, and later the Y0 wire did not reach the terminal.
During a 3 s toggle with the wire disconnected, the owner measured drive 4's
Y0 against board GND at about 2 mV on and 0.55 V off, so with YCOM at 0 V the
output switches. The earlier YCOM-at-+24 V readings were taken with those
wiring faults and do not establish off-state conduction. The measurements
below use the corrected connection.

With the wire reconnected (Y0 straight to `AUX_DI1_24V` pin 2, 4.7 kΩ from
+24 V to pin 2, YCOM to 0 V), the terminal read 21.09 V with Y0 off. Five
3 s on/off cycles of drive 4's Y0 (custom output, from 20:04:01 local) gave:

| Y0 | Board input | Terminal (owner's DMM) |
| --- | --- | --- |
| on | inactive | 0.68 V |
| off | active | 21 V |

Every one of the ten custom-bit writes produced exactly one edge in the
expected direction. Using the interrupt edge times on the controller clock,
each edge came 9.9 to 12.1 ms after the write frame started and 0.6 to 2.6 ms
after the drive's reply ended. That interval includes the board input's
26.7 kΩ/100 nF filter and is software-timestamped, not instrument-measured.
Drive 4 ended with I/O words `[0,1,2,3,0,0,0,0,0]`.

The input map on the same wiring passed again on all three drives
(`mosfet1` X0, `relay2` X1, `relay1` X2, `mosfet2` X3).

Evidence: `2026-11-18_restore_d4.jsonl`, `2026-11-18_io_map_7.jsonl`,
`2026-11-18_y0_toggle_unloaded_d4.jsonl` and
`2026-11-18_y0_toggle_final_d4.jsonl`.

## Recheck after moving the setup

The owner moved the bench on the desk. The input map passed again on drives 1,
2 and 4 with the same mapping, and three 2 s on/off cycles of drive 4's Y0 gave
one board-input edge per switch, inverted as before. All drives ended stopped,
alarm-free, with I/O words `[0,1,2,3,0,0,0,0,0]`. Evidence:
`2026-11-18_io_map_8.jsonl` and `2026-11-18_y0_toggle_moved_d4.jsonl`.
