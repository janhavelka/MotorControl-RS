# ESP32-S3 standalone bench configuration

Reviewed 2026-10-11. This file describes the available motor-test hardware,
not a required board or a FieldCore product. The library core and portable
RS485 runner do not depend on this MCU, SDK, USB console or PSRAM.

## Selected electrical configuration

| Item | Bench choice |
| --- | --- |
| MCU / memory recipe | ESP32-S3, 16 MB flash, 8 MB OPI PSRAM |
| TX / RX | GPIO47 / GPIO48 |
| Combined DE/RE | GPIO21, high transmits, low receives |
| UART | UART2, exclusively owned by the standalone adapter |
| Baseline motor link | 115200 baud, 8N1, addresses 1, 2 and 4 since 12 November |
| USB console | COM13; 115200 console setting is separate from motor baud |

TX47/RX48/DE21 were confirmed by the user. The historical board label was
"E2 revision 2.0.0"; it does not name a motor protocol or a required bus
service. Keep that label only as bench provenance. GPIO selection is supplied
by the application through [BoardPins.h](../../examples/common/BoardPins.h).
[Esp32S3Uart](../../examples/common/Esp32S3Uart.h) takes explicit pins and
polarity, rejects invalid wiring before setup and has no board-header import.
The adapter supports UART2 with the reviewed four ESS baud rates and four
8-bit formats through [host tuple selection](../host_serial.md). Checked
motor replies were recorded at [all four rates in 8N1](../reports/2026-12-07_bus_faults.md)
and at 115200 in [8E1](../reports/2026-12-09_owner_session_3.md),
[8O1 and 8N2](../reports/2026-12-10_owner_session_4.md). These seven
combinations have separate image and restart histories. The other nine
combinations have no equivalent bench qualification.

The [probe guide](../esp32_probe.md) describes commands and timing restrictions.
The [hardware record](../hardware_bench.md) preserves the original firmware
backup, authorization, current image and measured motor responses. Physical
TX/RX/DE timing remains unqualified; historical pin matches do not prove it.

## Standalone build

[platformio.ini](../../platformio.ini) and the local
[bench board manifest](../../boards/bench_s3_n16r8.json) select:

- pioarduino 55.03.311, Arduino 3.3.11 and its ESP-IDF 5.5.5 libraries;
- 240 MHz CPU, 80 MHz flash, QIO flash and OPI PSRAM recipe;
- shared IDF USB Serial/JTAG console and an explicitly chosen upload port;
- `bench_s3_units`, `bench_s3_probe`, `bench_s3_load_poll` and
  `bench_s3_load_timer` example environments.

The [16-MiB partition layout](../../examples/common/partitions_16mb.csv)
retains the already used bench offsets and upload ceiling. The standalone
application implements no OTA or product storage service. Changing partition
layout is unnecessary for decoupling and would complicate the preserved
firmware restoration procedure. ISR/capture state and stacks remain internal;
large example buffers use PSRAM. This is an example allocation policy only.

Native ESP-IDF consumes the core through CMake. The
[standalone native-IDF application](../esp_idf_probe.md) uses ESP-IDF 5.5.5,
example Kconfig board settings and explicitly checked native SDK options;
Arduino USB macros do not configure it. Its initial read-only smoke and
[bounded motion/load qualification](../archive/reports/ess_release_26_2026-10-05.md)
passed for its recorded image. Later [four-hour position testing](../reports/2026-10-07_rate_boundary.md)
adds evidence for one Arduino image and operating envelope. The
[December camera campaign](../reports/2026-12-16_camera_campaign_2.md)
measured free-shaft travel with frame-rate and tracking limits. Electrical
timing, calibrated shaft accuracy and broader endurance qualification remain open.
Another platform can use the same core and [portable runner](../runner.md)
with its own callbacks and caller-owned storage.

## Source provenance and future integration

The initial pin and N16R8 build cross-check used FieldCore commit
`e097860b1f992ab8d3822f39724e36a849dde390`, specifically
`include/TunnelMonitor/board/tunnelmonitor/TunnelMonitorS3Hw200Board.h`,
`boards/esp32-s3-wroom-n16r8.json` and the RS485 backend. These were read-only
references. No FieldCore product source, services or generated build profile
is needed here. The older CO2Control firmware is relevant only to the original
bench firmware backup; its product features and other board pinouts are not
motor-library requirements.

FieldCore now has a RodTester motor module and typed RTU integration through
its existing owner. The [current handoff](../fieldcore_handoff.md) separates
software already implemented from remaining backend/physical qualification.
The original [RS485 review](10_runner_platform_review.md) is dated evidence.
No E2 sensor-bus implementation or CO2control integration belongs in this repo.
