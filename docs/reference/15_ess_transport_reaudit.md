# ESS-RS transport and commissioning audit, 18 December 2026

Scope for ESS completion stages 09–11. Reviewed source `535bce5` and existing
ESS23-RS20 reports (model word `0x4EEA`, firmware `0x0029`, addresses 1, 2, 4).
No new hardware run. Page numbers count PDF pages from 1. The six PDF hashes
match [sources.json](sources.json). Original pages reviewed include the
[function manual](../vendor/Modbus-Series-Bus-Product-Function-Manual-V1.0_1_.pdf)
pp. 5–8, 10–12, 16, 26, 68–69 and [hardware manual](../vendor/ESS23-RS1020_Series_Bus_Integrated_Motor_Hardware_Manual.pdf)
pp. 9, 11. Use Appendix 2 for ESS-RS.

The [Modbus Organization index](https://www.modbus.org/modbus-specifications)
still lists [Application Protocol V1.1b3](https://www.modbus.org/file/secure/modbusprotocolspecification.pdf)
and [Serial Line V1.02](https://www.modbus.org/file/secure/modbusoverserial.pdf).
The local [application](../standards/Modbus_Application_Protocol_V1.1b3.pdf)
and [serial](../standards/Modbus_Serial_Line_V1.02.pdf) copies supply the
section numbers below. This review covers their relevant RTU rules. Electrical
compliance and conformance of the actual drives remain unqualified.

## 09 · Communication settings and persistence

- Function pp. 5–6, 69 specify a common bus format. Codes 0–3 in `0x0014`
  select 115200, 38400, 19200, 9600 baud respectively. In `0x0015` they
  select 8N1, 8N2, 8E1, 8O1. Both default to 0 and require power-on again.
  Record the stored value, live route and post-restart route separately.
  [C1](../reports/2026-12-05_owner_session_2.md) lost an unsaved 38400 change
  at restart. Saved format changes took effect on restart. Unsaved format
  and custom-address changes remain untested.
  [Mixed speeds](../reports/2026-12-07_bus_faults.md) elicited traffic from
  drives at the wrong speed. Keep one speed on a shared bus.
- Hardware p. 11 assigns SW2–SW5 to addresses 1–14, all OFF to the saved
  custom node and all ON to factory reset. The latter overrides the prose
  suggesting address 15. Function p. 68 describes seven DIP bits. Retain the
  raw word. The [D1/D2 tests](../reports/2026-12-10_owner_session_4.md)
  saw an echo at address 2 and a saved address 20 active after restart with
  address switches OFF. The post-session wiring fix has a native regression
  (`addressChangeRestartsWiring`), with the D1 hardware rerun outstanding.
  The `0x0013` storage range 0–255 does not expand unicast addressing. See
  [communication](../ess_communication.md) for the separate bench exclusions.
- Function p. 26 gives FC06 at `0x002D`, save `0x0042`, factory restore
  `0x0041`. Both require standstill. The [save measurement](../reports/2026-12-05_post_save_silence.md)
  found 1.03–1.13 s of silence after the echo. Use
  [persistenceQuietUntilUs](../../include/MotorControlRS/profiles/ess_rs/Persistence.h)
  after possible execution, including a lost reply. Hold host traffic to the
  drive for 2 s from write result delivery. Safe power-removal time remains
  unknown. Claim survival only
  for fields checked after an independently witnessed drive restart.
  [Factory restore](../ess_persistence.md) exists in the core. The reference
  application refuses it before TX pending complete backup and a verified
  route back. Its 15-word configuration snapshot is partial.

## 10 · Frame validation and timing

| Standards baseline | ESS evidence and bounds |
| --- | --- |
| Application §§4.2, 6.3, 6.6, 6.12 and serial §2.5.1.2. Register bytes high first, CRC low first. FC03 up to 125 words, FC06 echoes register and value, FC10 up to 123 words and echoes start/count. | Function pp. 7–8 limit ordinary FC03 to 16. The [codec](../../src/profiles/ess_rs/Codec.cpp) excludes FC06 pair halves. [Generated access policy](../../src/profiles/ess_rs/Access.h) lists the exact FC10 windows. A checked response requires source, address, function, exact length, counts, CRC and applicable echo. Word order across registers is device-specific. |
| Application §7. Communications errors normally elicit silence. A valid RTU exception carries the requested function with bit 7 set and one code byte. | Function p. 10 contradicts itself on CRC error silence versus exception 01. Pages 11–12 assign vendor meanings and p. 12 omits FC10 from the code 02 row despite pp. 8, 11. Preserve the raw exception. The [three diagnostic reads](../reports/2026-12-10_standalone_09_exception_examples.md) returned code 05 for `0x0020/32`, normal replies for `0x001C/1` and `0x0027/1`. Keep them separate from ordinary access. |
| Serial §§2.5.1–2.5.1.1. RTU uses 11 bits per character, two stops without parity. Use t1.5 and t3.5 through 19200 baud. Above that the guide recommends 750 and 1750 µs. | ESS defaults to 10-bit 8N1. The [runner](../../examples/common/RtuRunner.cpp) uses actual character length and the high-speed timers. [HostSerial](../../examples/common/HostSerial.h) allows an earlier **first reply only**, 35 bit times rounded up at 115200 (304 µs, all four formats) and 38400 (912 µs, 8N1 only). Keep t3.5 for admission and closure. See [D17](../reports/2026-12-07_bus_faults.md) and [D20](../reports/2026-12-09_owner_session_3.md). |

Independent CRC-16/Modbus recalculation agrees with
[codec vectors](../../test/codec_test.cpp). Function p. 8's FC10 request
for target 5000 ends in `FD 12`. The diagram's `B9 56` is wrong. On p. 16,
`98 EA` validates an extra payload byte. Five words require ten bytes and
the [corrected frame](01_implementation_reference.md) ends in `CF 66`.

The [F9/E5 observations](../archive/reports/ess_release_19_audit_2026-10-04.md)
and [foreign-format scans](../reports/2026-12-10_owner_session_4.md) still need
error flags, affected bytes and sender evidence. Preserve software timing
bounds and the physical timing gaps in the [timing audit](09_timing_and_gap_audit.md).
An explicit recovery leaves a failed transaction failed. Never replay an
uncertain write.

## 11 · Discovery and multiple responders

- Serial §§2.1–2.4 assign unicast 1–247, reserve 248–255 and define address
  0 for writes without replies. On the [broadcast bench](../reports/2026-11-13_multi_drive_01_broadcast_acceptance.md)
  all 75 transactions showed RX activity or error. Four of 113 per-drive
  effects were missed, including a stop. Keep production broadcast disabled.
  Electrical cause and individual responders remain unresolved. Hardware
  pp. 9, 11 identify B−, A+, RGND and SW1 termination. The
  [observed fixture](../reports/2026-12-07_bus_faults.md) differs from the
  two-end termination guidance (serial §3.4). This alone proves no cause.
- [ESS discovery](../ess_discovery.md) already probes `0x0000/1` (function
  p. 68). A valid response establishes responsiveness only. The optional
  `past-silent` path uses ascending addresses on one tuple, a bounded settle
  after silence, rejection of late traffic and an explicit recovery boundary.
  [Tests](../../test/discovery_app_test.cpp) cover late bytes and exhaustion.
  The active-tuple scan found 1, 2, 4. Foreign-tuple sweeps stopped on faults.
  Silence cannot prove absence or uniqueness.

Consumer cross-check at FieldCore-node `cd9b2a1f` (read-only). RodTester
uses ESS move, stop and read operations through `Rs485MotorModule.cpp`.
`Rs485Task.cpp` configures baud per transaction and `ArduinoRs485Backend.cpp`
uses 8N1. The [handoff](../fieldcore_handoff.md) keeps backend timing,
bus ownership and any future save hold in the consumer. The reference
application exercises the protocol through its own owner.
