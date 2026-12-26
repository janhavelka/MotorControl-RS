# Owner session at the bench, 4 December 2026

Scope: owner-dependent cases from wired bench 09, 16, 17 and 20 on the
existing wiring (D16: the owner present lifts D15; no rewiring). Drives 1, 2
and 4 on COM13 (ESS23-RS20, `0x4EEA`/`0x0029`), Arduino image N
(`68FB06D2992E4C5B549363EA330987999D53EDEDA28E5E354F7915B8C457BFD2`, built from
`9147703`). The harness changes were committed before their bench use (`5493fbc`, `cfe8310`); no
firmware change, no reflash. All three drives share one supply: a power cycle
restarts all of them, never one drive. The owner left at about 19:00; D15
applies again.

| Case | Prompt | Result |
| --- | --- | --- |
| A13 trigger racing a stop while armed | 09 | PASS (sent, drive-reported) |
| Soak start-speed relation check | 20 | Stops before any write while revoked (as intended) |
| S1 stored snapshots | 17 | PASS, drives 1, 2, 4 |
| S2 two proof saves on drive 4 | 17 | PASS |
| P2 unsaved writes revert | 17 | PASS for `0x0107` and `0x0108` (X3 = 5 not run) |
| P3 saved write survives | 17 | PASS for `0x0107` on drive 4 |
| A2 alarm 5, drive 1 leg | 16 | PASS |
| R1, R3, F4, C1, C2, D1, D2, F1, F2, P4a-c, S3, inherited saves | 16, 17 | NOT RUN (see Deferred) |

## A13 and the soak relation check

A13 (`input-start-single --cases A13`): drive 4 armed for P0+1000, `stop fast`
while armed, then `arm-trigger` at once while the session was still armed (it
stays armed for at least 2 s after a stop). The isolation decision refused the
trigger: row L4, "member stopped since arming", no ON (`mosfet1` ons 2 → 2).
The session ended `stopped` with start `not_evaluated`; drive 4 stayed at
3,865,224. This is the bench case for the L4 refusal that was native-tested
only.

`bench_soak_wired.py` now checks the start-speed relation of 1, 2 and 4 before
its first group case and stops with "an interlocked controller restart is
required" instead of logging a refusal as an anomaly. Run against the revoked
relation, it stopped before any write (expected). After baseline-compare,
`before_flash_check` and the RTS reset, `group_stop_fast` passed. The
group session's end revoked the relation again (as recorded in the
[core gaps report](2026-12-04_ess_core_gaps.md)).

## Persistence (prompt 17)

Method: a host-side restart witness on every drive. Before each power cycle,
the JOG speed word `0x001D` of 1, 2 and 4 was set to 7 without a save (current
ramps) and read back. After the cycle a read of 120 (the stored word) proves
that drive restarted. Saves ran through the stated facts (S1 backup token) and
`persistence` snapshot, begin save, verify, finish, after the save gate (RAM
image equals the stored image plus the case's named change). The controller
stayed up through every drive power cycle (uptime continuous).

| Cycle | Writes before the cycle | After the cycle |
| --- | --- | --- |
| 1 (S1) | None (drive 2 marker only) | Drive 2 witnessed; stored images of 1, 2, 4 equal the committed baseline (191 fields each, none missing). These tables are S1 |
| 2 (S2 first save, P2, P3) | Drive 4 lock delay `0x0107` 200 → 300, saved; drive 1 lock delay 200 → 300, not saved | Witnessed on 1, 2, 4. Drive 4 reads 300 (saved word survived); drive 1 reads 200 (reverted). The only difference from S1 is drive 4's 300 |
| 3 (S2 return, P2) | Drive 4 lock delay 300 → 200, saved; drive 1 input filter `0x0108` 2 → 5, not saved | Witnessed on 1, 2, 4. Drive 1 filter reads 2 (reverted). Stored images of 1, 2, 4 equal S1 |

Both saves wrote `0406002D004299A7` with a confirmed echo. Verification read
every snapshot field equal (`matching_fields` 32767) before finish.

**No response right after a save.** In cycle 2 the first verification
capture, started right after the save response, got no reply; the host latched
`recovery_required`. After the explicit `recover`, the second (last) capture
of the invocation passed and finish completed. In cycle 3 the capture was sent
3.14 s after the save response and passed on the first attempt. So the drive
stops answering for some time after a save, ending within about 3 s. The exact
interval is not measured: the persistence session holds the bus, so probes
during it are refused `busy`. Harness rule: wait 3 s after the save response
before the verification capture. (Measured on 5 December: 1.03-1.13 s; the
firmware now holds the read, see the
[post-save silence report](2026-12-05_post_save_silence.md).)

The restart proof is host-side (the witness), not the in-app restart fact
(withdrawn after the wired bench 17 audit), so verification reports
`verified_fields` 0.

## A2, drive 1

`alarms-failures --address 1 --cases A2 --owner-present` (new flag, `cfe8310`:
drive 1 may latch alarm 5 only with the owner present). Threshold 1, +2000 at
60 rpm, two trials. Each latched alarm 5 (motion word 24). The first poll got
0 RX. The drive answered again 1.97 s after the start ACK (bracket 228.4 to
1973.0 and 1969.8 ms), classified `alarm_after_silence`. `stop fast` then
`alarm-clear` cleared it (motion 0, alarm 0); the +200 check move was exact.
Drive 1 now matches drives 2 and 4: alarm-clear clears alarm 5 on this
firmware, contrary to hardware manual p12 ("re-power reset"). No restart was
needed.

## Harness notes

- The power-cycle watch (probes of 1, 2, 4 with an explicit `recover` after a
  no-response) missed cycles 2 and 3: the owner cycled after the watch window
  ended (cycle 3: 900 s, all 3,327 probes answered). The JOG witness still
  proved each restart; the post reads ran separately.
- After a watch timeout, `velocity restore` of the pre-marker snapshot was
  refused `unavailable`; the markers stayed at 7 until the restart reverted
  them. A later velocity read replaces the snapshot.
- `tuning filters set input-filter 4` is refused before TX: 4 is outside the
  measured candidate set {0, 1, 2, 3, 5, 10, 20, 50}.

## Deferred

This list records what image N left untested. [Session 2](2026-12-05_owner_session_2.md)
covered R1, R3, C1 and restart checks. See [7 December](2026-12-07_bus_faults.md)
for C2 and the link-loss limits, [session 3](2026-12-09_owner_session_3.md)
for 8E1 and [session 4](2026-12-10_owner_session_4.md) for the other
formats, address changes and discovery.

- 16 R1 (HW-01 ×20), R3 (Q04 ×3) and F4 (RS485 plug pull): the harness has
  no runner for them yet (`not-run` kinds). R1 and R3 can need a power cycle,
  and F4 needs the owner to pull the plug.
- 17 C1 (drive 2 baud 38400 without save, power cycle): the console route
  exists (`communication qualification install`, `begin`, `confirm`,
  `finish`); no harness runner. C2, D1, D2, F1/F2 (factory restore refused
  until item 6), P4a-c, P2's X3 = 5, S3, and the inherited saves (`0x0019`,
  `0x0017`/`0x0018`, `0x0050`) not run.
- 13's `0x0050` = 1 after save and restart cannot rerun P2 on image N:
  `arm segment ... absolute` is refused `pt_absolute_unresolved`. It needs an
  experiment route first.

## Ending state

Stored images of 1, 2 and 4 equal S1 (and the committed baseline).
Baseline-compare 573/573 equal; `bench_records.py check` PASS for A2 and the
end compare. Drives 1, 2 and 4 enabled, stopped and alarm-free; nothing in RAM
differs from the baseline. Drive positions restarted from 0 at each power cycle. Relay
totals unchanged: relay1 124, relay2 521. The start-speed relation of 1, 2
and 4 is revoked (the `group_stop_fast` session's end), so the next group
session needs an interlocked reset first. Evidence:
`build/bench/2026-12-04_owner_session/` (not committed).
