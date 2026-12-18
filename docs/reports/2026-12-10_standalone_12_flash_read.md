# Standalone 12: bootloader flash read, 10 December 2026

Scope: [standalone 12](../archive/prompts/standalone/12_platforms.md) work item 3, finding
Q15. Q14 (S2 UART and other SDKs) needs S2 hardware and is not covered here.

## Q15: recorded truncation not reproduced

The [October platform-scope audit](../archive/reports/2026-10-03_platform_scope_audit.md#separate-bootloader-readback-issue)
recorded three esptool 5.3.0 reads of `0x10000`/334,320 bytes at `--baud 921600`
that stopped after 188,416 bytes.

On 10 December the same request completed every time:

- **Tool:** esptool 5.3.0 (`C:\pio\tools\tool-esptoolpy`), run through
  PlatformIO's Python from PowerShell with `PYTHONIOENCODING=utf-8`.
- **Board:** the bench ESP32-S3 (QFN56, revision v0.2, 8 MB embedded PSRAM),
  over USB-Serial/JTAG on COM13.
- **Contents:** the board holds image Q (`firmware_q.bin`, 1,015,696 bytes,
  SHA-256 `75fb652c…6ad2`). Firmware is not running during these reads.

| Run | Loader | Baud | Request | Result | SHA-256 |
| --- | --- | --- | --- | --- | --- |
| r1 | stub | 460800 | `0x10000` 1,015,696 | complete, 7.0 s | `75fb652c…6ad2`, equal to the image |
| r2 x3 | stub | 921600 | `0x10000` 334,320 | complete, 2.4 s each | `9ce1615e…04b2` each, equal to the image's first 334,320 bytes |
| r3 | ROM (`--no-stub`) | 921600 | `0x10000` 334,320 | complete, 271.7 s | `9ce1615e…04b2` |

Each run ended with esptool's RTS reset. Afterwards image Q answered
`version` (1.0.0).

Logs and readbacks are under `build/bench/2026-12-10_s12/`.

## Disposition

- **Status:** not reproduced. No repository tooling is implicated, and nothing
  was changed.
- **Missing evidence:** a USB capture at a failing packet was not possible
  without a failure. The October host state (USB path, hub, other processes)
  is not recorded, so the cause stays unknown.
- **Scope:** this result covers this board, this host and esptool 5.3.0 only.
- **If it recurs:** keep the failing run's `--trace` log, repeat the request
  with `--no-stub`, and capture USB at the failing packet before changing any
  timeout.

## Side effect and ending state

The RTS resets restarted the controller, which restored the start-speed
relation revoked by the standalone 17 soak. `group set 1 2 4` then read
`start_speed_relation_required` false on all three drives. The group was
cleared afterwards, with 0 failed frames. No drive setting was written.

Ending state:

- Image Q is still on the board.
- Drives 1, 2 and 4: baseline, as recorded in the
  [standalone 17 report](2026-12-10_standalone_17_application_cleanup.md#ending-state).
- COM13 is closed.

## Q14

Unchanged. S2 evidence is compile-only: `verify.py` builds the IDF core and
portable consumers for `esp32s2`. There is no S2 adapter or S2 hardware, and
other SDK versions are not qualified.
