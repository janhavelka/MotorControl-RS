# Raw debug drops: cause and fix (11 December 2026)

## Result

`debug raw` dropped records because the ESP32 console wrote one 64-byte USB
chunk per main-loop pass. At 800-900 passes/s that caps output near 50 KB/s
(measured 32-38 KB/s with replies). One probe transaction makes six raw lines
of about 345 bytes, so the six usable output slots filled before USB drained
them and the debug observer dropped the rest. The sampled runs recorded no refused USB write.

The fix offers up to 1024 bytes per pass in writes of at most 64 bytes and
ends the turn at the first short or refused write. Probe, monitor and depth-4
probe/read loads on image Z recorded no drops. The depth-8 flood still
dropped 24 and missed 149. Measurements and the build/bench checks
are below.

## Path

- USB Serial/JTAG through the IDF `usb_serial_jtag` driver on both frameworks:
  1024-byte TX ring, zero-tick writes of at most 64 bytes
  ([Esp32UsbConsole.cpp](../../examples/probe_cli/Esp32UsbConsole.cpp)).
- An 8-line output queue. `DebugSession::service` copies one record per pass
  from a 16-record capture and drops it when six lines are queued, ordinary
  output is pending or formatting fails. `missed` counts records overwritten
  before this reader copied them; `dropped` counts copied records not printed.
- `drainOutput` ran once per pass after the debug copy.

## External facts checked

- ESP32-S3 TRM v1.8, chapter 33: full speed only, 64-byte bulk endpoints, one
  send buffer that the CPU refills after `SERIAL_IN_EMPTY_INT`. No throughput
  figure. The full-speed bulk ceiling is about 1.2 MB/s (19 x 64 B per frame).
- IDF 5.5.5 `usb_serial_jtag.c`: the IN-empty interrupt moves at most 64 bytes
  from a byte ring buffer per packet; `usb_serial_jtag_write_bytes` with zero
  ticks returns 0 when the writer lock is held or the ring lacks room, and
  never returns a partial count. TX data is not discarded while the host is
  not reading.
- Windows CDC-ACM: Nordic staff measured about 215 kB/s
  ([DevZone 38822](https://devzone.nordicsemi.com/f/nordic-q-a/38822/usbd-with-cdc-acm-class-windows-10-maximum-data-rate));
  a forum answer (not Microsoft documentation) gives about 256 KB/s for
  usbser.sys. No published USB Serial/JTAG device-to-host figure was found.
- Older IDF drivers dropped characters when the host was slow
  ([esp-idf #11192](https://github.com/espressif/esp-idf/issues/11192),
  fixed in 2023). The 5.5.5 driver used here keeps them.

All three limits are well above the 50 KB/s seen, so the firmware drain was the
first suspect. The A/B run below tests it directly.

## Measurements

Read-only loads on COM13, drive 1, with `debug raw` on (numbers in
[results](2026-12-11_debug_drops_results.json); script, raw console rings and
scenario runs in the [evidence ZIP](2026-12-11_debug_drops_evidence.zip)).
Image X is `cb42414` (SHA-256 `90AAE71E…4C1C20`); image Y is X plus the drain
change; image Z is the commit `dde1724` of that change
(`6A67D1AE…5AB25B`). Each case runs 10 s after `stats reset` and `load 0 0 0`.

| Case | Image | Frames | Observed | Dropped | Missed | Host KB/s | Loops/s | Short writes |
|---|---|---|---|---|---|---|---|---|
| monitor 100 ms | X | 100 | 600 | 0 | 0 | 17 | 959 | 0 |
| monitor 100 ms | Y | 100 | 600 | 0 | 0 | 17 | 955 | 0 |
| probe, sequential | X | 129 | 774 | 129 | 0 | 34 | 873 | 0 |
| probe, sequential | Y | 215 | 1290 | 0 | 0 | 62 | 748 | 0 |
| probe, depth 4 | X | 219 | 1314 | 989 | 0 | 33 | 811 | 0 |
| probe, depth 4 | Y | 431 | 2586 | 0 | 0 | 124 | 495 | 0 |
| read state, depth 4 | X | 159 | 954 | 719 | 0 | 37 | 844 | 0 |
| read state, depth 4 | Y | 383 | 2298 | 0 | 0 | 144 | 482 | 0 |
| probe, depth 8 | Y | 280 | 1517 | 21 | 163 | 87 | 438 | 0 |

- On X even a paced probe at 10/s dropped exactly one record (the END record)
  per transaction: a transaction's lines arrive within a few milliseconds and
  the 64-byte drain needs about 40 ms for them.
- No case on either image had a short write, input drop, capture fault, RX
  error, failed frame or timeout. Capture gaps stayed at 55-69 us.
- Depth 8 is a host overload: of 1,350 commands, 841 were refused
  `results_full` and 229 `queue_full`. The 163 missed records are the
  one-record-per-pass reader falling behind during that flood. A second run
  gave 169. Pace the host and release results instead; this stays a backlog
  item.

## Owner pass length

`load` reports the longest gap between owner services while a transaction is
active. It rose with the extra output work:

| Case | X max owner gap | Y max owner gap |
|---|---|---|
| probe, sequential | 1602 us | 1926 us |
| probe, depth 4 | 5216 us | 8502 us |
| probe, depth 8 | 8677 us | 11100 us |

These loads are not matched: Y completed and printed more work in each case.
At a matched offered rate the increase is about 0.3 ms:

| Case | X max owner gap | Z max owner gap | X dropped | Z dropped |
|---|---|---|---|---|
| monitor 100 ms (100 frames) | 1480 us | 1802 us | 0 | 0 |
| probe paced at 10/s (101 frames) | 1621 us | 1884 us | 101 | 0 |

The extra time is the formatting and writing of the records X dropped.
Earlier loaded runs already reached 8-11 ms (see the 2026-10 release reports).
No capture faults or RX errors were recorded in the comparison above. No owner-gap or stop-latency
limit is defined for debug output during motion; that stays a backlog item.

## Independent review

One OpenAI review (complex depth, `aud-20261211-161254-0dfec6`) read the
changed drain, the debug copy, the USB adapter, this measurement file and the
probe guide. It agreed that the one-write drain was the limit, found the new
drain correct for partial writes, line completion and queue indices, and found
no route back to the October USB stall. It asked for the guide to state the
new turn budget (done), a native test that the old drain would fail (added),
and a matched-rate owner-gap comparison (added above). It also noted that the
counters do not show which drop branch fired for each record; the A/B result
does not depend on that.

## Fix and checks

- [ProbeApp.cpp](../../examples/probe_cli/ProbeApp.cpp) `drainOutput`: up to
  1024 bytes per turn in writes of at most 64 bytes; stops at the first short
  or refused write and keeps the line offset.
- Native test `testOutputTurnDrainsSeveralLinesWithinBudget`: three queued
  lines, one turn sends exactly 1024 bytes in writes of at most 64 bytes across
  a short line tail; a refused write and a positive short write each end the
  turn at the next unsent byte; the next turn completes the stream in order.
  The old drain sends 64 bytes and fails it.
- `verify.py --mode full --firmware all`: PASS (native tests 170/170, the four
  Arduino environments and the four IDF builds). CI run 48827288218 on `dde1724`: 4/4 jobs pass (native gcc and clang, Arduino, IDF).

| Check on the bench | Image | Result |
|---|---|---|
| Drop cases monitor, paced 10/s, probe, depth-4 probe/read | Z | 0 dropped, 0 missed, 0 short writes, 0 failed frames |
| Depth-8 flood | Z | 24 dropped, 149 missed; 830 `results_full`, 240 `queue_full` |
| `quick` on drives 1, 2, 4 | Z | ok |
| `baseline-compare` (`2026-12-11_wb21_dropsfinal`) | Z | 573/573 equal |
| Drop cases monitor, probe, depth-4 probe/read | IDF `dde1724` (`FF064ABC…BE984`) | 0 dropped, 0 missed, 0 short writes, 0 failed frames; 124-140 KB/s |
| `quick` on drive 1 | IDF | ok |
| Ending `baseline-compare` (`2026-12-11_wb21_dropsend`) | Z (reflashed) | 573/573 equal |

Not run: B11 stage bracket (its raw frame list is now expected to be complete;
rerun it with the next stage work), motion cases (the change does not touch
motion paths), soak. Writes: none.

Ending state: image Z on the board; drives 1, 2 and 4 at addresses 1, 2 and 4,
115200 8N1, enabled, stopped and alarm-free; outputs off; COM13 closed.
