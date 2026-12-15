# Soak stop on a host stall after an in-time reply (14 December 2026)

## Result

The second overnight K1 soak on image `1abafb8` stopped after 241 cases with
"command response deadline expired; command was not replayed". The drive and
the controller met the deadline: the reply arrived 22 ms after the command. The
host test process then did not run for at least 5 s while it recorded that
reply. The harness checked the same deadline a second time after recording,
and failed the command. The harness now judges the deadline when the reply
arrives, and records the measurements that identify such a stall.

A diagnostic K1 soak with those measurements stopped after 427 cases the same
way. Writing one evidence line to disk blocked the test process for 8.5 s, so
it read the next reply late. Thirteen writes took 1 s or more; ten of them fell
during parallel native builds. The process itself kept running. The harness
now writes evidence on a background thread and judges arrival by the time the
bytes were read. What blocked the disk during the last stalls is not
established.

With that harness, an overnight K1 soak on image `9cc1c77` ran 1776 cases in
4.8 h with 0 anomalies and no slow write, and ended at baseline.

## Failure

Run `2026-12-14_wb20_k1night2`: image `1abafb8` (Arduino, SHA-256
`79614B34...1D566C`), harness `053be9c`, K1, `--duration 28800
--evidence-mib 2048`. Case 242, `group_relative_sequential`, stopped at
20:01:44 local time, about 37 minutes in.

The trial had added its three plan members and was inspecting the plan before
submission. No move was pending; the drives were stationary.

| UTC | Event |
| --- | --- |
| 19:01:35.850 | `group-show` (id 82933) sent, timeout 5 s |
| 19:01:35.872 | Complete reply line read (5486 bytes); arrival check passed; `reply` evidence record written |
| (none) | No `complete` record |
| 19:01:44 (local 20:01:44) | Case recorded with the deadline error |

Between the `reply` record and the missing `complete` record the harness ran
only the evidence write (JSON encode, file write and flush to `session.jsonl`)
and dictionary checks, then the second deadline check in `Console._complete`.
That check can fail only if the host clock passed the 5 s deadline in between.
The host process therefore did not execute for at least 4.98 s at that point.

The firmware saw nothing unusual. Health samples at 175, 200 and 225 cases had
0 failed transactions, 0 timeouts, 0 RX errors and a maximum poll gap of 69 us.
Free internal memory (336844 bytes) and the stack free value (8804 bytes) were
stable.

The evidence budget was far from its limit: 395847 records and 272 MB used, of
8388608 records and 2 GiB. Windows System and Application logs have no events
between 20:01:20 and 20:02:00. No build output was written under `build/` or
`C:\esp\build` in that minute. A software-only TL57 subagent was working in the
same checkout at the time; what it was running then is not recorded.

After the failure the console marked itself desynchronized, as designed for an
expired command. The prepared stops, the restoration plan and the ending reads
were not sent. The drives were left in the case's RAM state: `io.x0` = 7 on
drives 1, 2 and 4, `io.y0` = 2 on drive 4 and position mode 1. The folder check
reported FAIL (missing `ending_reads.json`) and the session NOT RUN.

## Cause and fix

The deadline bounds the time until a reply arrives. `Console._dispatch` checks
it when the reply line is read. `Console._complete` checked it again after the
`reply` evidence record was written, so host time spent after arrival could
fail a reply that arrived in time. The second check is removed. A reply read
after its deadline still fails in `_dispatch`, and a missing reply still fails
in `_check_deadlines`. No timeout was changed and nothing is retried.

Why the host did not run for 5 s is not established. The measurements were not
being taken. Three bounded diagnostics now record it:

- A `deadline_expired` evidence record before every response-deadline failure:
  the command, the phase (`waiting` or `reply`), whether it was accepted, the
  time waited, the timeout, and the time since the host last read input. Input
  that kept arriving points at the host; long silence points at the device or
  the link.
- A `host_stall` evidence record after any evidence record that took 1 s or
  more, split into encode time and write time. A slow write points at file
  I/O; a slow encode points at the process (CPU or garbage collection).
- `HostWatch` in the soak: a daemon thread that wakes every 0.1 s and keeps the
  16 largest gaps of 0.5 s or more, and the 16 longest full garbage
  collections of 0.2 s or more. A gap means the whole process did not run. A
  `host_stall` with no gap here means the main thread was blocked in I/O. The
  values go to every health sample, each incident file and `soak.json`.

Regressions: `test/bench_probe_test.py` (an in-time reply completes although
recording it takes 1 s; late and silent replies record their phase and input
age; a slow evidence write adds one `host_stall` record) and
`test/bench_soak_wired_test.py` (gap and collection bounds, a 2 s process gap
seen by the watch loop).

## Verification

- Host tests: `bench_probe_test.py` 388 OK, `bench_soak_wired_test.py` 37 OK,
  `bench_multi_test.py` OK; `check_repository.py` PASS.
- Rerun of the failing case on image `1abafb8` with the new harness,
  `2026-12-14_wb20_hoststall` (smoke, `--only group_relative_sequential`,
  `--cases 20`): 20/20, 0 anomalies, integrity and session PASS, restoration
  clean, no relay operations. No `host_stall` or `deadline_expired` record and
  no `HostWatch` gap or long collection. A deliberate rerun cannot force a host
  stall; this confirms only that the changed harness runs the case cleanly.
- The rerun's normal state entry and ending restoration returned the drives
  from the failed run's state. Baseline compare `2026-12-14_wb21_hoststallend`:
  573 compared, 0 differ, 0 unknown.
- Evidence: [soak host stall evidence](2026-12-14_soak_host_stall_evidence.zip)
  (the failed run without its full session and console logs, whose last 3 MB
  are kept as `.tail` files; the rerun; the baseline compare; console output).

## Diagnostic soak

Run `2026-12-14_wb20_k1diag`: image `1abafb8`, harness `1dafb62`, K1,
`--duration 5400 --evidence-mib 2048`, started 20:15 local time after a
controller restart. It stopped after 427 cases at 21:21:10 local time, in
the state entry of `start_relative` (I/O words written, no move pending), with
the same deadline error on `read-config` (id 146753).

The `deadline_expired` record shows phase `reply`, 8.516 s waited, timeout 5 s
and 8.469 s since the last input read. The `host_stall` record before it shows
one `line` evidence write of 8.469 s. The reply bytes were in the serial buffer
in time; the process could not read them while it was blocked in that write.

| UTC | Stalled record | Write (s) | Parallel work |
| --- | --- | --- | --- |
| 19:38:39 | reply | 1.27 | native build of stage 10 (19:31-19:42) |
| 19:38:46 | reply | 4.73 | same |
| 19:45:08 | reply | 1.39 | full verify, native build (19:45-19:53) |
| 19:47:38 | reply | 1.14 | same |
| 19:48:25 | line | 1.00 | same |
| 19:49:27 | line | 1.92 | same |
| 19:49:38 | line | 2.38 | same |
| 19:49:49 | reply | 2.99 | same |
| 19:50:16 | reply | 3.77 | same |
| 19:50:20 | reply | 1.98 | same |
| 20:19:25 | reply | 3.17 | none recorded |
| 20:19:33 | reply | 1.13 | none recorded |
| 20:21:10 | line | 8.47 | none recorded |

Every stall was write time; JSON encoding took 0 s. `HostWatch` recorded no
process gap and no long garbage collection, so the process kept running while
its main thread waited for the disk. The firmware was clean throughout: 0
failed transactions, 0 timeouts, 0 RX errors, maximum poll gap 69 us. The
session file had reached 484 MB. Nothing in the run identifies the disk
activity at 20:19-20:21 UTC.

The console marked itself desynchronized and skipped the restoration, as
designed. Drives 1 and 2 were left with `io.x0` = 0, drive 4 with `io.x0` = 7
and `io.y0` = 2.

## Second fix

- `Console._dispatch` judges a reply by the host time at which its bytes were
  read, not the time at which the line is processed. Host time spent recording
  earlier lines no longer makes an in-time reply late. A reply read after its
  deadline still fails.
- `BackgroundFile` writes the session evidence and the console transcript on a
  daemon thread. The test thread queues text and never waits for the disk. A
  write failure is latched and stops the session at the next write or at close.
  Writes of 1 s or more are kept as `slow_writes` in the session summary and
  in the soak's `host` snapshot.
- The bench notes ask for a quiet host during soaks.
- `bench_soak_wired.py --recover` replaces the ad hoc wrapper used to recover
  this run: one smoke case may start from differing I/O words, records that as
  a deviation, and its BASE entry and ending restoration return the drives.
  Active bench outputs still refuse.

No timeout changed and nothing is retried. Regressions: an in-time reply read
before a 1 s line-record stall completes; `BackgroundFile` keeps order without
waiting, latches a failed write and keeps slow writes; `--recover` needs one
smoke case; `baseline_before` refuses a difference unless recovering and always
refuses an active output.

## Recovery

- `2026-12-14_wb20_writer` (smoke, ordinary preflight): refused before any
  write, I/O words differ from the baseline.
- `2026-12-14_wb21_restore1`, `restore2`, `restore4`: refused per drive, the
  drive differs from the baseline before the case write; no write.
- `2026-12-14_wb20_recover` (smoke, one `start_relative` case, with the
  recovery behaviour now in `--recover`): 1 case, restoration clean, the
  difference recorded as a deviation.
- Baseline compare `2026-12-14_wb21_recoverend`: 573 compared, 0 differ, 0
  unknown.

## Verification of the second fix

- Host tests: `bench_probe_test.py`, `bench_soak_wired_test.py`,
  `bench_multi_test.py`, `bench_session` users (`bench_records_test.py`,
  `bench_scenarios_test.py`) OK; `check_repository.py` PASS.
- Load test `2026-12-14_wb20_k1load`: image `1abafb8`, the new harness, K1,
  `--duration 3600 --evidence-mib 2048`, after a controller restart. A stage
  11 full verify (native, package, consumer, Arduino and ESP-IDF builds) ran
  in parallel from 21:28 to 21:46 local time, then a fresh native build and
  ctest. Result: 403 cases, ended by duration, 0 anomalies, integrity and
  session PASS. No `slow_writes`, process gap, long collection, `host_stall`
  or `deadline_expired` record. Firmware: 162053 frames, 0 failed, 0
  timeouts, 0 RX errors, maximum poll gap 71 us, free internal memory 336844
  bytes. Relay 2 used 42 operations (total 850).
- The parallel builds did not reproduce a write of 1 s or more. The load test
  shows that the new harness runs a full K1 hour cleanly under that load; it
  does not show the writer absorbing an actual multi-second stall. The unit
  tests cover that path.
- Baseline compare `2026-12-14_wb21_k1loadend`: 573 compared, 0 differ, 0
  unknown.
- Evidence: [second evidence archive](2026-12-14_soak_host_stall_evidence2.zip)
  (the diagnostic soak and the load test without their full session and
  console logs, whose last 3 MB are kept as `.tail` files; the refused and
  recovery runs; the baseline compares; console output).

## Overnight soak on image 9cc1c77

Image `9cc1c77` (SHA-256 `89B1ED5A…85848B`) was flashed at 22:29 local time
and passed quick on 1, 2 and 4, a forward move and normal stop on drive 1, and
a baseline compare (`2026-12-14_wb21_img9cc`, 573/573 equal).

Stopped start. The first overnight start, `2026-12-14_wb20_k1img9cc`, was
given a mistyped `--commit` value. It was stopped by hand at 22:31:25 after two
complete cases (`start_absolute`, `velocity`), while the third case read drive
4's configuration. The folder has no `soak.json` or result. Recovery, the first
bench use of `--recover`:

- Controller reset, then baseline compare `2026-12-14_wb21_stoppedbase`: 573
  compared, 2 differ, both on drive 4: `io.y0` 2 (baseline 0) and
  `profile.target` [23, 55877] (baseline [0, 5000]).
- `2026-12-14_wb20_recover2`: `--recover --case-id smoke --cases 1 --only
  start_absolute`. 1 case, both timing verdicts PASS, integrity and session
  PASS; the difference is recorded as the recovery deviation.
- Baseline compare `2026-12-14_wb21_recover2end`: 573 compared, 0 differ, 0
  unknown. Controller reset before the soak.

Soak `2026-12-14_wb20_k1img9c2`: commit `9cc1c77`, K1,
`--duration 28800 --evidence-mib 2048`, 22:33 to 03:20 local time, no other
work on the host.

| Measure | Value |
| --- | --- |
| Cases | 1776, 14 case kinds, each 51 to 218 times |
| End | Evidence headroom below one case (2048 MiB budget), after 4.8 h |
| Anomalies | 0; integrity and session PASS |
| Host | No `slow_writes`, process gap or long collection |
| Frames | 780354; failed 2 = cancelled 2; 0 timeouts, 0 RX errors, 0 discarded |
| Maximum poll gap | 67 us |
| Internal memory | free 336844, minimum 331872 bytes, unchanged from the first sample |
| Console input | 648609 lines, 0 dropped; USB stall count 0 |
| Relay 2 | 248 operations (total 1098); relay 1 unused (total 220) |

The two cancelled transactions match earlier K1 and K2 soaks, which counted 1
or 2 per segment: urgent stops and disarms cancel queued runner work. Baseline
compare `2026-12-15_wb21_k1img9c2end`: 573 compared, 0 differ, 0 unknown.

Evidence: [third evidence archive](2026-12-14_soak_host_stall_evidence3.zip)
(the stopped run, its recovery and compares, the soak with the last 3 MB of
its session and console logs, the end compare, and the console output of the
image checks).

## Remaining

- The source of the disk stalls at 20:19-20:21 UTC is unmeasured. The writer
  thread now keeps any recurrence away from the reply deadlines and records it.
  No soak since has had a write of 1 s or more, so the writer's behaviour
  during a real multi-second stall is covered by unit tests only.
- A host stall that delays the reading itself still ends the run. That is
  correct: the reply time is then unknown. `deadline_expired` shows the phase
  and input age.
