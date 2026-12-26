# Post-save silence, 5 December 2026

Scope: the owner's 5 December finding that a drive does not answer a read sent
right after a save. Questions: what the vendor documents say about the save
reply, whether a retry would help, how long the drive stays silent, and the
fix. Drives 1, 2 and 4 on COM13 (ESS23-RS20, `0x4EEA`/`0x0029`). The owner was
away (D15); the owner's request to measure the gap is the authorization for
the saves below. Every save wrote either the drive's unchanged stored image
or the 4 December S2 pair (a stored change and its route back). No power
cycle, no motion except the regression move.

| Question | Answer |
| --- | --- |
| Reply to a save | The FC06 echo only. Nothing follows it, and no document gives a completion flag, busy bit or duration |
| Silence after the echo | Ends 1.03 to 1.13 s after the echo, on all three drives, for unchanged and changed images |
| Bytes during the silence | None seen. Requests sent then are dropped (drives 2, 4) or answered late (drive 1, once, 74 ms late) |
| Would a retry help | No. The fix is to wait for the quiet time before the next request |
| Fix | `ESS_RS::SAVE_QUIET_US` (2 s) and `persistenceQuietUntilUs`; the application holds the verification read (`ba36fa3`, image O) |
| Fix on the bench | 6 saves with an immediate `persistence verify`: every first capture passed |

## What the documents say

The function manual, PDF page 26 (printed 24), documents save as FC06 to
`0x002D` with `0x0042` and shows the reply as the echo
(`01 06 00 2D 00 42 99 F2`). The motor must be stopped; otherwise the command
is ignored. The page gives no completion flag, busy indication, duration or
behavior after the reply. The hardware manual and the datasheets in
`docs/vendor/` say nothing about save timing. So the echo is the only
acknowledgement, and it is sent before the internal write ends.

## Retries

This repository sends no automatic retries, in the core or the application.
A persistence invocation allows two explicit verification captures. A
transaction without a reply ends `NO_RESPONSE` after the 200 ms response
timeout and latches `recovery_required`; only the explicit host `recover`
clears it (no bus traffic). That is what happened on 4 December: the capture
sent right after the save failed, and the second capture after `recover`
passed.

FieldCore-node (read-only reference): its motor module has no save operation
and retries nothing. Its sensor bus retries a zero-byte timeout with 75, 150
and 300 ms backoff, 525 ms in total, and keeps 20 ms between transactions.

A retry is not the right fix here. FieldCore's whole backoff ends inside the
measured silence, and a request sent during the silence can be answered late
(drive 1 below), so a retry can meet the late reply to its predecessor. The
drive needs a fixed quiet time after the save. That is a documented service
delay, scheduled once, not a retry.

## Measurement

Method (`build/bench/2026-12-05_save_gap/save_gap.py`): one controller boot
per save pair (two saves per boot is the persistence limit), with an
interlocked reset (baseline-compare 573/573, `before_flash_check` PASS, RTS
reset) between boots. Per save: the save gate (the drive's full RAM table
equals its stored S1 table, so nothing stored changes), stated facts,
`persistence snapshot` and `begin save`, then `persistence verify` after a
host delay. A failed capture was followed by `recover` and the second capture
at about 3.5 s. `debug raw` copied every frame; times below are from those
records, relative to the end of the echo, and are bounded by the service loop
poll, not wire-exact. `debug raw` adds service-loop load.

The verification capture starts with an identity read (`FC03 0x0000/4`).

| Drive | Image | Read sent at (ms after the echo) | Result |
| --- | --- | --- | --- |
| 2 | unchanged | 224.9, 723.8, 819.0, 1029.0 | No byte within 200 ms; second capture at about 3.7 s passed |
| 2 | unchanged | 1123.8, 1223.6, 1228.9, 2229.0 | Normal reply after about 1.3 ms |
| 1 | unchanged | 1024.0 | Reply started at 1097.5 ms (74 ms late, inside the timeout) |
| 1 | unchanged | 1124.7 | Normal reply |
| 4 | unchanged | 1018.0 | No byte; second capture passed |
| 4 | unchanged | 1128.0 | Normal reply |
| 4 | lock delay 200 → 300, saved | 1124.7 | Normal reply |
| 4 | lock delay 300 → 200, saved | 1127.0 | Normal reply |

Drive 1's first observed reply started about 1.10 s after the echo.
On drive 2 the unanswered and answered probes were at 1.03 and 1.12 s,
on drive 4 at 1.02 and 1.13 s. Those are samples from separate saves.
They do not locate the end of an internal write. Drive 4 also replied
after a one-word change. Alarm 5 showed a similar interval (1.0 to 1.97 s,
wired bench 16 and the owner session); whether both are the same internal
write is unknown.

## Fix

`include/MotorControlRS/profiles/ess_rs/Persistence.h` adds `SAVE_QUIET_US`
(2 s, about 0.9 s margin over the measurement) and
`persistenceQuietUntilUs(context)`: the save outcome time plus the quiet time
when the write may have executed, else 0. The core still sends nothing; the
value is a service deadline for the bus owner.

The standalone application (`examples/probe_cli/PersistenceApp.h`, shared by
Arduino and ESP-IDF) schedules a capture's first read no earlier than that
time. `persistence verify` returns at once with the capture pending; other
persistence commands are refused `busy` until it ends. The host campaign polls
at 50 ms so its 100-poll bound covers the hold. Factory restore has no
measurement and uses the same value (its begin is refused anyway).

Native test `persistence_app` adds `quietTimeBeforeVerification` (no TX before
the quiet time ends, the first read right after it, one capture). Every other
verification in that test now waits out the hold with no TX. Full native suite
and host tests pass; Arduino and ESP-IDF 5.5.5 builds pass.

## Bench check on image O

**Image O**: Arduino `bench_s3_load_timer`, built from `ba36fa3`, SHA-256
`AA7F4972856FFB0A198DFD5AF1993184E78E2E620D43CF6A4E92BBDB417B7DBF`.

| Step | Result |
| --- | --- |
| Baseline compare and `before_flash_check` before the flash | 573/573, PASS |
| Flash (esptool), post-flash check | written and verified, PASS |
| Drives 1 and 2: save, `verify` sent immediately | First read at 2008.8 and 2012.5 ms, first capture passed |
| Drive 4: lock delay 300 saved, then 200 saved, `verify` immediately | First read at 2009.0 and 2008.8 ms, first capture passed |
| `quick` on drives 1, 2, 4 | PASS |
| `position --phase forward` on drive 2 | PASS (move observed, profile restored) |
| Memory after the regression | stack free 10,004 bytes, internal minimum 331,872 |
| Final baseline compare | 573/573 equal |

## Bench record

Saves today: 18 (drive 1: 3, drive 2: 9, drive 4: 6), all with a confirmed
echo and a passed verification. Every save wrote the stored S1 image, except
drive 4's lock-delay pair, which ended at S1 again. The stored images were not
re-read after a power cycle today. Images: N for the measurement, O from the
fix check on. Eight interlocked resets and one flash; no power cycle. Bench
outputs unused. Evidence: `build/bench/2026-12-05_save_gap/` (not committed).

## Limits

- Measured on one drive model and firmware, one supply and one fixture, with
  one-word stored changes. A larger change, factory restore or another
  firmware may take longer.
- Times are polled controller timestamps; no electrical measurement.
- The fix covers the persistence session in this application. An
  application that saves through its own route must apply
  `persistenceQuietUntilUs` itself.
- EEPROM endurance is not documented; 18 saves were spent here.
