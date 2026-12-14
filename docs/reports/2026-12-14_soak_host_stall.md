# Soak stop on a host stall after an in-time reply (14 December 2026)

## Result

The second overnight K1 soak on image `1abafb8` stopped after 241 cases with
"command response deadline expired; command was not replayed". The drive and
the controller met the deadline: the reply arrived 22 ms after the command. The
host test process then did not run for at least 5 s while it recorded that
reply. The harness checked the same deadline a second time after recording,
and failed the command. The harness now judges the deadline when the reply
arrives. It also records the measurements that can identify the stall next
time. The cause of the stall itself is not established.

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

## Remaining

- The cause of the stall is unmeasured. The next long soak records it with
  the diagnostics above.
- A host stall while a command is still waiting for its reply still ends the
  run. That is correct: the reply time is then unknown. `deadline_expired`
  now shows whether input was still flowing.
