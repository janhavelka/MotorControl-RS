# Standalone 09: FC03 exception examples, 10 December 2026

Scope: [standalone 09](../archive/prompts/standalone/09_transport_timing.md) work item 3,
the three FC03 exception examples from function manual p11. Electrical timing
(work items 1 and 2, and the physical rows in item 3) needs an analyzer and was
NOT RUN. Work items 4 and 5 were not started.

## Software

Commit `c7699d0` adds a checked route for the three p11 requests:

- **Core:** `ExceptionRead`, `buildExceptionRead` and `parseExceptionRead`
  build and check only these three frames. The ordinary FC03 policy is
  unchanged and still refuses all three windows.
- **Application:** `submitExceptionRead` and `copyExceptionReadResult`. The
  console route is `read exception 3|5|6 [address]`.
- **Classification:**
  - A five-byte exception is `ok` with its raw code and `documented` (whether
    the code is the manual's).
  - A normal reply of the requested size is `ok` with `reply:"normal_reply"`;
    its values are not kept.
  - Anything else ends `ok:false` and needs `recover`. There are no retries.
- **Storage:** bus receive storage grew from 64 to 72 bytes, so a 69-byte normal
  reply to `0x0020/32` would arrive whole.

Checks:

- **Native tests:** quick verify 170/170 suites, with two new suites
  (`exception_read_app` and its IDF twin) plus codec cases.
- **CI:** run 48590676560 on `c7699d0`: native GCC, native Clang, Arduino and
  IDF success.

## Image V

| Item | Value |
| --- | --- |
| Source | `git archive c7699d0`, Arduino `bench_s3_load_timer` |
| File | `firmware_v.bin`, 1,018,512 bytes |
| SHA-256 | `bbfb41eafdaa49f6b11acba3c269ca30821ea78ed5d4baea6dccf1801c25d157` |
| RAM / flash | 29,676 / 1,006,990 bytes |
| Bootloader, partitions | Equal to image Q's |

Flashed with PlatformIO's esptool 4.8.9; the log has four "Hash of data
verified" lines.

## Bench results

Fixture: drives 1, 2 and 4 on COM13 at 115200 8N1, firmware `0x0029`.
Evidence is under `build/bench/2026-12-10_s09/`.

| Step | Result |
| --- | --- |
| Before the flash (image Q) | `baseline-compare` 573/573 equal (`2026-12-10_wb21_s09before`) |
| Refusals | `read exception 4 1`, `0 1`, no code and `x 1`: `invalid_arguments`. `3 0` and `3 248`: `invalid_address`. `started` stayed the same: no frame was sent |
| Examples, first attempt (`exc/`) | Drive 1 answered 8 requests. The script did not release results, so the remaining 19 requests were refused `results_full` before TX. This was a script defect; the rerun releases each result |
| Examples, rerun (`exc2/`) | 27 frames: three codes x three repeats on 1, 2 and 4. All classified, 0 failed frames, 0 timeouts, no recovery |
| 0x0027 read-back (`readback/`) | Drive 1, stopped: `0x0200`, then `stop normal` gave `0x0100`, then `stop fast` gave `0x0200` again. The drive ended enabled, stopped, in position and alarm-free |
| Route smoke (`smoke/`) | The standalone 17 set plus `read exception 5 2`: same results as on image Q, 10 refusals with no TX |
| Memory | Internal heap minimum 331,872 bytes (same as image Q), stack free 11,456 bytes |
| Final `baseline-compare` (`2026-12-10_wb21_s09final`) | 573/573 equal |

Answers on firmware `0x0029`, the same on all three drives and all three
repeats:

| Request | Manual p11 | Answer | Reply bytes (drive 1) |
| --- | --- | --- | --- |
| `0x001C/1` (`read exception 3`) | Exception 03 | Normal reply, value `0x0000` | `01 03 02 00 00 B8 44` |
| `0x0020/32` (`read exception 5`) | Exception 05 | Exception 05, as documented | `01 83 05 81 33` |
| `0x0027/1` (`read exception 6`) | Exception 06 | Normal reply, value `0x0200` | `01 03 02 02 00 B9 24` |

Software timing (polled bounds, not wire times): the first reply byte started
430-649 µs after TX end, within the D20 range (416-609 µs). No reply was
truncated.

## Findings

- **Five-byte FC03 exception shape:** observed on all three drives
  (`read exception 5`, nine frames), with software timing only. This is the
  first functional exception observation on the ordinary bench. It is not an
  electrical measurement.
- **`0x001C`:** the drive answers it with `0x0000`. The catalogue lists
  `0x001A`-`0x001C` as an undocumented gap; it stays outside every read and
  write window. A normal reply does not make it a register.
- **`0x0027` (`MOTION_COMMAND`):** FC03 returns the last command written, not
  exception 06. This was shown on drive 1 with two ordinary stops. Drives 2
  and 4 both read `0x0200`; they were not written. The codec keeps 0x0027
  write-only. A library read of this register would be a separate decision
  and is not proposed.
- **69-byte row:** not exercised. The drive answers `0x0020/32` with exception
  05, so no 69-byte reply occurred. The row stays a calculation.
- Both observations are recorded in the register catalogue notes
  (`ess_rs_registers.json`, regenerated).

## Remaining stage 09 work

NOT RUN:

- Electrical timing for every row (TX/RX/DE, stop-bit publication,
  turnaround): needs an analyzer.
- FC10 rows `0x0024/2`, `0x001D/3`, `0x0031/6` and the soft-limit pairs: needs
  an analyzer for the timing obligation.
- Service/load tolerance and the capture CPU budget (work item 2).
- F9/E5 and mismatched-tuple investigation (work item 4).
- Adapter defect fixes (work item 5): none were found.
- The IDF image on the bench (built in CI only).

[14 December follow-up](2026-12-14_d21_named_refusals_bench.md).
`bench_probe.py read-exception` now sends the documented examples.
`_bench_evidence.py` checks the request, reply and timing bounds.
`ConsoleTraffic.cpp` labels matching examples on TX and correlated RX.
The label can coexist with `UNSUPPORTED` from the passive decoder. These
changes supply no electrical timing evidence.

## Ending state

- Image V (`c7699d0`) is on the board.
- Drives 1, 2 and 4: baseline, 573/573 equal; enabled, stopped and
  alarm-free; nothing saved.
- Drive 1's `0x0027` read-back is `0x0200`, the value found before the test.
- The start-speed relation was not re-read after this run.
- COM13 is closed.
