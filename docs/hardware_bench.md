# Motor bench and testing authorization

**Drive 4 is back at baseline.** The owner separately authorized the
[27 December recovery and gated regression](reports/2026-12-27_offline_followup.md#bench-recovery).
[L1 remains blocked](reports/2026-12-28_ess_05_review.md#resume-conditions)
on independent minimum rpm and activation evidence for drive 4 word 30. The
[offline plan](bench_scenarios.md#selected-position-evidence) checks the
record format. Its synthetic example cannot qualify a physical drive. Keep mode 1
deferred until all three L1 trials pass at both levels and restoration
is verified. The standing gates still apply.

## Fixture and standing authorization

The owner permits unattended testing on the existing three free-shaft
drives, including wired inputs, motion, homing, limits, stored records,
long runs, link loss, serial changes, saves and factory restore. Apply
the [current instructions](../AGENTS.md#current-bench-authorization)
and the [ESS test gates](prompts/ess_driver/COMMON.md#gates-and-live-work).
Check the [baseline](#restoration-baseline) before changes. Prepare stops,
record before-values and verify a restoration route for each drive.
Never automatically replay an uncertain write.

The 11 December direction defers all hands-on work, including a power
cycle, plug pull, DIP change, rewiring or new equipment. There is no
remote power control. Defer a write if its activation or safe restoration
requires a restart. The [existing camera](bench_camera.md) has recorded
measurements on this fixture. It does not establish electrical timing.

| Item | Recorded setup |
| --- | --- |
| Motor | User-confirmed ESS23-RS20; raw model `0x4EEA`, firmware word `0x0029` |
| Drives since 12 November | Three drives at DIP addresses 1, 2 and 4, all `0x4EEA` / `0x0029` and owner-confirmed ESS23-RS20 (drives 2 and 4 on 13 November). Custom node `0x0013` is 0 on all three. The owner describes them as powered, on RS485 and with free shafts. Until 18 November their terminals were declared unconnected; since then X0-X3 of all three and drive 4's Y0 are wired and declared connected (below). Short star wiring, one 120 Ω terminator on the controller board, SW1 off on the drives, no fail-safe bias. Keep addresses 3, 6 and 16 free; see the [bus check](reports/2026-11-12_multi_drive_bus_check.md). Address-0 trials produced replies and RX errors consistent with collisions; individual responders were not isolated. Production broadcast remains NO-GO on this setup ([multi-drive 01](reports/2026-11-13_multi_drive_01_broadcast_acceptance.md)) |
| Mounting | Bolted securely to the table; free, uncoupled shaft |
| Connections | Power, RS485 and, since 18 November, the bench board's wired I/O: X0-X3 of drives 1, 2 and 4 in parallel, drive 4's Y0 to `aux1` ([bench I/O](bench_io.md)); no real switches, output loads or driven mechanics. Each drive's power and RS485 share one 6-pin plug (1 B-, 2 A+, 3 RGND, 4 NC, 5 GND, 6 +DC), so no drive-only RS485 break exists. One shared 24 V supply: every power cycle restarts all three drives ([owner session 2](reports/2026-12-05_owner_session_2.md), [bus faults](reports/2026-12-07_bus_faults.md)) |
| Board | ESP32-S3, 16 MB flash / 8 MB PSRAM; historical board identity E2 revision 2.0.0 |
| UART / pins | UART2; TX GPIO47, RX GPIO48, combined DE/RE GPIO21, high for transmit |
| Motor serial link | Addresses 1, 2 and 4 at 115200 baud, 8N1 in the baseline |
| Host console | COM13; ordinary MotorControl-RS firmware, not a transparent RTU bridge |
| USB identity | Espressif `303A:1001`, serial `3C:0F:02:CD:6B:98`; never open or flash another device. COM15 (`303A:1002`) is a separate device. |

Wired I/O since 18 November: the board's relays (GPIO45/18) and MOSFETs
(GPIO3/46) drive the X inputs of drives 1, 2 and 4 in parallel (`mosfet1` X0,
`relay2` X1, `relay1` X2, `mosfet2` X3), and drive 4's Y0 is wired sinking to
the isolated input (GPIO17), read inverted. Both mappings were checked on the
bench ([record](reports/2026-11-18_bench_io_relay_check.md)). The board runs from
the drives' supply, which the owner measured at 24 V (Y0/YCOM readings
24.7-24.9 V). The terminals are therefore
**connected**: declare them so, and keep trigger functions unassigned unless a
test needs them. Earlier "unconnected terminal" entries describe the older
setup. Wiring, checks and the test plan are in the [bench I/O guide](bench_io.md).

The owner handles electrical installation. Firmware handles command
sequencing, framing, timing and evidence. Use the regular API and firmware
for all tests. Debug mode observes that same path. Verify assignments even
on unwired terminals. Preserve limits, stops and all prerequisites for the
requested operation. Follow the [session checklist](#starting-and-ending-a-test-session).

## Latest recorded image and settings

On 28 December 2026 [stage 10 D2/D3](reports/2026-12-28_ess_10.md#g1-discovery-controls)
used the retained Arduino 1.2.0 image (`8320447`). Each run checked 573
baseline fields before scanning. At closure the three drives were enabled,
stopped and alarm-free at the baseline 115200 8N1, positions 176468, 260231
and −558. Outputs off, selection 4, COM13 closed and guards archived.
D2's original host restoration check failed on the binding generation.
Reconciled in place from the retained ending reads and one recovery.
D3 passed with the corrected check. No motor writes. L1 remains gated.

On 27 December 2026 [stage 09 S0](reports/2026-12-27_ess_09.md#g1-s0)
read all 573 baseline fields on the retained Arduino 1.2.0 image
(`8320447`). All matched. All three drives ended enabled, stopped
and alarm-free at 115200 8N1. Positions remained 176468, 260231 and
−558. Outputs stayed off, selection returned to 4 and COM13 closed.
No motor write, SAVE, reset, flash or drive cycle. The per-address
L1 gate remains active.

On 27 December 2026 the [recovery check](reports/2026-12-27_offline_followup.md#bench-recovery)
verified the original binding and restored drive 4 home RAM from 3807.
S4 mode 0 passed on Arduino 1.2.0 (`8320447`). L1 refused before
transmission. The final comparison matched all 573 fields, including
home words [24,120,60,100,0,0]. Drives 1, 2 and 4 were enabled,
stopped and alarm-free at 176468, 260231 and −558. Outputs off,
COM13 closed, live records archived. No reset, flash, save or cycle.
An earlier five-word stage revoked drive 4's start-speed qualification.
Do not install an inferred minimum rpm or reset to clear that restriction.
The [group preflight](bench_scenarios.md#group-position-evidence) needs
a compatible build and independent evidence for each revoked member.
The recorded image predates that route. Earlier session notes about
restarting describe the image used at the time.
The two [stage 04 denials](reports/2026-12-26_ess_04.md) remain recorded.

On 21 December 2026 [ESS driver 03](reports/2026-12-21_ess_03.md)
ended on the same Arduino image. All 573 fields matched. Drives 1, 2 and
4 were enabled, stopped and alarm-free. Final counters 176468, 260231
and 1001. Drive 4 had a counter clear and index homes. Re-establish
coordinates before use. Outputs off, no relay operations, reset or save.
COM13 closed.

On 20 December 2026 [ESS driver 02](reports/2026-12-20_ess_02.md)
ended on the same Arduino 1.2.0 image. No reset, save or relay operation.
All 573 fields matched. Drives 1, 2 and 4 were enabled, stopped, alarm-free
at 115200 8N1 with baseline I/O. Outputs off and COM13 closed.

On 16 December 2026 the [1.2.0 regression](reports/2026-12-16_release_1.2.0.md)
ended on Arduino `bench_s3_load_timer` from `8320447` (SHA-256
`AF272F9F…92F8482D`). Drives 1, 2 and 4 at 115200 8N1 were stopped,
enabled and alarm-free. All 573 baseline fields matched, outputs were off
and COM13 was closed.

## Earlier wired sessions

These entries describe the listed image and date. Permissions, planned
next steps and drive states in them are historical.

Velocity acceleration ramp (16 December 2026,
[report](reports/2026-12-16_acceleration_ramp_bench.md)): image `ce946be`
(Arduino `bench_s3_load_timer`, SHA-256 `A2B593C0…057A5B4C`) was flashed.
`quick` passed on drives 1, 2 and 4; three mapped velocity runs on drive 2
staged and read back their words; the `settings_stale` refusal sent nothing.
Writes: JOG stagings, starts and stops on drive 2 and one `velocity restore`.
One interlocked controller reset. Ending state: baseline, 573/573 equal;
drives 1, 2 and 4 at addresses 1, 2 and 4, 115200 8N1, enabled, stopped and
alarm-free; outputs off; COM13 closed.

Second camera day and the `driver set` baseline fix (16 December 2026,
[report](reports/2026-12-16_camera_campaign_2.md)): image `9195812` (Arduino
`bench_s3_load_timer`, SHA-256 `1CE6D965…16DD3E93`) is flashed. The camera
cases and the soak ran on `b3571ab`; `quick`, P1, J1/PV1 and S1 passed on
`9195812`. Writes: case moves and stops, velocity, JOG, PV, profile and homing
words, subdivision and position limits on drive 4, the S1 soft-limit words,
home 35 on drive 4, all restored. No save or communication write. Four
interlocked controller resets. Ending state: baseline, 573/573 equal; drives
1, 2 and 4 at addresses 1, 2 and 4, 115200 8N1, enabled, stopped and
alarm-free; outputs off; COM13 closed. Relay totals: relay1 256, relay2 1194.

Camera campaign and input-start fix on image `b3571ab` (15 December 2026,
[report](reports/2026-12-15_camera_campaign.md)): Arduino image SHA-256
`080D0374…629D38` is flashed. Camera cases ran on `84db225`; D1-D3 and the
first regression on `c31eb41` (`D6787680…C2A04681`). Writes: case moves,
stops, profile and homing-word changes with their restorations, homing runs,
`position-clear` on drive 4, input function installs and restorations on
drives 1, 2 and 4. No save or communication write. One interlocked controller
reset. Ending state: baseline, 573/573 equal; drives 1, 2 and 4 at addresses
1, 2 and 4, 115200 8N1, enabled, stopped and alarm-free; outputs off; COM13
closed. Relay totals: relay1 248, relay2 1138.

Existing-bench leftovers on image `84db225` (15 December 2026,
[report](reports/2026-12-15_existing_bench_leftovers.md)): Arduino image
SHA-256 `B3077ACA…C2421F`, enable wait 1000 ms, is flashed. The 200 ms
measurement image (`F17A69D0…2EEA37`) was used for E1S only. Later commits
change harness and documentation only. Writes: case moves, stops, input
function installs, record speeds and the restorations on drives 1, 2 and 4.
No save or communication write. Ending state: baseline, 573/573 equal; drives
1, 2 and 4 at addresses 1, 2 and 4, 115200 8N1, enabled, stopped and
alarm-free; outputs off; COM13 closed. Relay totals: relay1 236, relay2 1122.

K1 soak on image `9cc1c77` (14-15 December 2026, [report](reports/2026-12-14_soak_host_stall.md#overnight-soak-on-image-9cc1c77)):
1776 cases in 4.8 h, ended by evidence headroom, 0 anomalies, no slow write.
A first start with a mistyped commit was stopped by hand after two cases and
returned to baseline with `--recover`. Writes: the soak's case moves, stops and
restorations on drives 1, 2 and 4. No save or communication write. Ending
state: baseline, 573/573 equal; drives 1, 2 and 4 at addresses 1, 2 and 4,
115200 8N1, enabled, stopped and alarm-free; outputs off; COM13 closed. Relay
totals: relay1 220, relay2 1098.

TL57 stage 11 image (14 December 2026): Arduino image `9cc1c77` (SHA-256
`89B1ED5A…85848B`) is flashed; later commits change no firmware source.
Writes: one forward move and normal stop on drive 1. No save or communication
write; no relay use. Quick on 1, 2 and 4 passed. Ending state: baseline,
573/573 equal; drives 1, 2 and 4 at addresses 1, 2 and 4, 115200 8N1,
enabled, stopped and alarm-free; outputs off; COM13 closed. The flash
restarted the controller (start-speed relation reset). Relay totals: relay1
220, relay2 850.

Image `1abafb8` (14 December 2026, [soak host stall](reports/2026-12-14_soak_host_stall.md)):
two K1 soaks stopped after 241 and 427 cases on host evidence-write stalls;
each was returned to baseline by a rerun or recovery case and compared
573/573 equal. A 60-minute K1 under build load then passed, 403 cases.

Group stop settling fix (14 December 2026, [report](reports/2026-12-14_group_stop_settling.md)):
Arduino image `3864f98` (SHA-256 `DC1A8015…EB89DC`) is flashed. Writes: the
group and single moves and stops of 20 `group_stop_fast`/`group_stop_normal`
cases and one forward move and normal stop on drive 1. No save or communication
write; no relay use. Ending state: baseline, 573/573 equal; drives 1, 2 and 4 at
addresses 1, 2 and 4, 115200 8N1, enabled, stopped and alarm-free; outputs off.

Configured stops and named refusals (14 December 2026, [report](reports/2026-12-14_d21_named_refusals_bench.md)):
Arduino image `07b0f65` (SHA-256 `A8BD6229…7FD1B5`) is flashed. Writes: stops
to 2 and 4, enable and two finite moves on drive 1 (profile restored), the G1
deviation threshold and move on drive 4 (RAM, restored to 4000). No save or
communication write. Ending state: baseline, 573/573 equal; drives 1, 2 and 4
at addresses 1, 2 and 4, 115200 8N1, enabled, stopped and alarm-free; outputs
off. A K1 soak on this image followed (separate record).

Named home refusals (11 December 2026, [report](reports/2026-12-11_r13_home_refusals.md)):
Arduino image `b9f35ac` (SHA-256 `06277B5D…7AE65A`) is flashed. Writes: none
(reads, local home qualification statements, relay2 on X1 for a few seconds).
Ending state: baseline, 573/573 equal; drives 1, 2 and 4 at addresses 1, 2 and
4, 115200 8N1, enabled, stopped and alarm-free; outputs off; COM13 closed.

Raw debug drops fix (11 December 2026, [report](reports/2026-12-11_debug_drops.md)):
Arduino image Z (`dde1724`, SHA-256 `6A67D1AE…5AB25B`) is flashed. Images X and
Y (X plus the fix) and the native IDF image of `dde1724` ran read-only loads in
between. Writes: none (probe, read state, monitor and reads only). Ending
state: baseline, 573/573 equal; drives 1, 2 and 4 at addresses 1, 2 and 4,
115200 8N1, enabled, stopped and alarm-free; outputs off; COM13 closed.

Period B-D cleanup (11 December 2026, [report](reports/2026-12-11_period_bcd_complexity_review.md)):
Arduino image X (`cb42414`, SHA-256 `90AAE71E…4C1C20`) was flashed. The native
IDF image of the same commit ran B12 in between. Writes: stops, release/enable
and profile staging/restore on drive 1, group move starts, Y0 and custom on
drive 4 (RAM, restored). No save or communication write. Ending state:
baseline, 573/573 equal; drives 1, 2 and 4 at addresses 1, 2 and 4, 115200
8N1, enabled, stopped and alarm-free; outputs off; COM13 closed.

Release 1.1.0 (11 December 2026, [report](reports/2026-12-11_release_1.1.0.md)):
Arduino image W (`73d937c`, tag `v1.1.0`, SHA-256 `1B97D382…2F703A`) is flashed.
The native IDF image of the same commit ran B12 in between. Writes: stops,
release/enable and profile staging/restore on drive 1, group move starts, Y0
and custom on drive 4 (RAM, restored). No save or communication write. Ending
state: baseline, 573/573 equal; drives 1, 2 and 4 at addresses 1, 2 and 4,
115200 8N1, enabled, stopped and alarm-free; outputs off; group cleared; COM13
closed. The reflash after B12 restarted the controller (start-speed relation
reset).

Standalone 09 (10 December 2026, [report](reports/2026-12-10_standalone_09_exception_examples.md)):
Arduino image V (`c7699d0`, SHA-256 `BBFB41EA…17F0`) is flashed: the FC03
exception route. Writes: two ordinary stops on stopped drive 1. No save or
communication write. Ending state: baseline, 573/573 equal; drives 1, 2 and 4
at addresses 1, 2 and 4, 115200 8N1, enabled, stopped and alarm-free; COM13
closed. The start-speed relation was not re-read after the flash.

Standalone 12 Q15 (10 December 2026, [report](reports/2026-12-10_standalone_12_flash_read.md)):
image Q is unchanged. esptool flash reads only; their RTS resets restarted the
controller and restored the start-speed relation (read false on 1, 2 and 4,
group cleared). No drive write. Ending state: baseline as below; COM13 closed.

Standalone 17 (10 December 2026, [report](reports/2026-12-10_standalone_17_application_cleanup.md)):
Arduino image Q (`e64313c`, SHA-256 `75FB652C…6AD2`) is flashed: the
application cleanup, no behavior change. No save or communication write.
Ending state: baseline. Drives 1, 2 and 4 at addresses 1, 2 and 4, 115200 8N1;
enabled, stopped and alarm-free; baseline-compare 573/573 equal; bench outputs
off; group cleared; COM13 closed. The soak's final restore revoked the
start-speed relation on 1, 2 and 4 (read back), so a group move needs an
interlocked controller restart first. DIP switches as in owner session 4.

Wired bench 21 (10 December 2026, [report](reports/2026-12-10_wired_bench_21_signed_records.md)):
Arduino image P (`ceeecab`, SHA-256 `0354396D…E451`) is flashed: signed
stored PT targets and PV record speeds. No save or communication write.
Ending state: baseline. Drives 1, 2 and 4 at addresses 1, 2 and 4, 115200 8N1;
enabled, stopped and alarm-free; baseline-compare 573/573 equal; bench outputs
off; COM13 closed. The last restoration revoked the start-speed relations, so
a group move needs a controller restart first. DIP switches as in owner
session 4.

Standalone 18 G2 (10 December 2026, [report](reports/2026-12-09_standalone_18_application_api.md#bench-g2)):
Arduino image U (`3b4fb17`, SHA-256 `EC3B9095…FB48`) is flashed: the
standalone 18 application exports plus the wiring fix after an address move.
One no-change save of drive 4. Ending state: baseline. Drives 1, 2 and 4 at
addresses 1, 2 and 4, 115200 8N1; enabled, stopped and alarm-free;
baseline-compare 573/573 equal; bench outputs off; COM13 closed. DIP switches
as in owner session 4.

Owner session 4 (10 December 2026, [report](reports/2026-12-10_owner_session_4.md)):
Arduino image T (`ec30d01`, SHA-256 `797A4507…68BE`) is flashed: image S plus
the 35-bit ESS first-reply gap at 115200 in every format (D20). C2 went back
through 8O1 and 8N2 to 8N1, and drive 2 went to custom address 20 and back
(D1, D2). Ending state: baseline. Drives 1, 2 and 4 at addresses 1, 2 and 4,
115200 8N1, custom node 0; stopped and alarm-free; baseline-compare 573/573
equal; bench outputs off; COM13 closed. DIP switches (owner photos and the
D1/D2 steps): SW1 termination OFF on all three; address switches SW2 = 1,
SW3 = 2, SW4 = 4, with drive 1 SW2, drive 2 SW3 and drive 4 SW4 ON.

Owner session 3 (9 December 2026, [report](reports/2026-12-09_owner_session_3.md)):
image T flashed; C2 8E1 PASS; the session paused with 8O1 stored.

One-request state read (7 December 2026, [report](reports/2026-12-07_state_one_read.md)):
Arduino image S (`11b8ef3`, SHA-256 `A63E3E0B…081C`) is flashed: image R
plus `read state` as one FC03 `0x0006/7` request. Reads, monitor polls,
1 s velocity runs and tables only; no save. Ending state: all drives at
115200 8N1; enabled, stopped and alarm-free; baseline-compare 573/573
equal; bench outputs off; COM13 closed.

Bus faults (7 December 2026, [report](reports/2026-12-07_bus_faults.md)):
Arduino image R (`e57ea1e`, SHA-256 `A3EC3D63…251A`) is flashed: image Q
plus the ESS 8N1 38400 first-reply gap (D17). All three drives ran at 38400,
then ten-minute soaks at 115200, 38400, 19200 and 9600, and were routed back
(eighteen saves, six owner power cycles). Wired bench 18 pulls on image Q:
L2 (velocity, controller-side RS485 pulled) offline PASS, L4 (group move,
same pull) PASS, U1 (controller USB pulled) offline PASS; L1, L3 and 16 F4
NOT RUN, because no drive-only RS485 break exists. Ending state: all
drives at 115200 8N1; enabled, stopped and alarm-free; baseline-compare
573/573 equal; bench outputs off; COM13 closed. Keep every drive on one
tuple: a drive at another speed sometimes transmits when a frame passes.

Owner session 2 (5 December 2026, [report](reports/2026-12-05_owner_session_2.md)):
Arduino image Q (`396128e`, SHA-256 `0C51DAA9…7744`) is flashed: image P
plus the fixture-only `unconfirmed` unicast route. Eight owner power cycles
and six saves; the stored images of 1, 2 and 4 are back at S1 (drive 2 was
routed back from 38400 with `unconfirmed`). Ending state: all drives at
115200 8N1; enabled, stopped and alarm-free; baseline-compare 573/573 equal;
bench outputs off; COM13 closed. A drive saved at another tuple could not be
checked by the ordinary path (the 1750 µs reply gap refused its replies; fixed
for 38400 8N1 by D17 on 7 December).

Post-save silence (5 December 2026, [report](reports/2026-12-05_post_save_silence.md)):
image O (`ba36fa3`, SHA-256 `AA7F4972…7DBF`) is flashed; it holds the
verification read for the post-save quiet time. 18 saves on drives 1, 2 and 4
wrote the stored S1 image (drive 4's lock-delay pair ended at S1 again); no
power cycle. Ending state: drives enabled, stopped and alarm-free;
baseline-compare 573/573 equal; bench outputs off; COM13 closed. The owner is
away (D15). Start the next group session with an interlocked reset.

Owner session (4 December 2026, [report](reports/2026-12-04_owner_session.md)),
image N unchanged. The owner power-cycled the shared drive supply three times
(all three drives restart together; the controller stayed up). Drive 4 saved
lock delay 300 and then 200 again, so its stored image is back at S1.
Ending state: stored images of 1, 2 and 4 equal S1 and the committed baseline;
drives enabled, stopped and alarm-free; baseline-compare 573/573 equal; bench
outputs off; COM13 closed. Relay totals unchanged: relay1 124, relay2 521. The
start-speed relation of 1, 2 and 4 is revoked, so the next group session needs
an interlocked reset first. The owner left at about 19:00; D15 applies again.

ESS core gaps (4 December 2026, [report](reports/2026-12-04_ess_core_gaps.md)):
Arduino image N (`68FB06D2992E4C5B549363EA330987999D53EDEDA28E5E354F7915B8C457BFD2`,
built from `9147703`: input-start `start` evidence, the D8 `experiment-read`)
replaced the LC57BK candidate below after baseline-compare 573/573 and
`before_flash_check`. T14 read `0x003B/2` = 200, 50 on drives 1, 2 and 4. A12,
`start_relative`, `stop_input`, `group_stop_fast`, `group_stop_armed` (after an
interlocked reset) and `interrupt` passed. A group session's own end revokes
the start-speed relation of the drives it restores (measured with `group show`).
Ending state: drives 1, 2 and 4 enabled, stopped and alarm-free, RAM only,
nothing saved; baseline-compare 573/573 equal; bench outputs off; COM13 closed.
Relay totals unchanged: relay1 124, relay2 521. The relation of 1, 2 and 4 is
revoked, so the next group session needs an interlocked reset first.

On 1 December 2026 the LC57BK integration [memory comparison and ESS
regression](prompts/lichuan_lc57bk_rs485/progress.md#controller-memory-and-ess-regression)
installed the Arduino `bench_s3_load_timer` image from `d604d1c` on COM13.
Drive 1 returned the checked ESS model word 0x4EEA. Fresh reads on drives 1,
2 and 4 confirmed zero speed, stopped state and no alarm. All four fixture
outputs were off. No motor writes or relay operations occurred. COM13 was
closed. That candidate stayed on the board until image N. The following
records describe earlier images.

Queue prompt 6, standalone 05 homing (1 December 2026,
[report](reports/2026-12-01_standalone_05_homing.md)): Arduino image P
(`F41D5A33BAA307BECEB4E4C1861563303CDEACEF27BE09BBACF3A610C8D196B2`, built from
`cc767f6`: method 18 implemented on the positive limit) preceded the memory comparison. Before it,
the method 18 experiment image X (`949a829`, experiment flag, not a production
image) replaced image L (`f0dab08`). Each flash had baseline-compare 573/573 and
`before_flash_check` before it, and the post-flash check and 573/573 after it.
Ending state: drives 1, 2 and 4 enabled, stopped and alarm-free, RAM only,
nothing saved; home words and auxiliary at baseline; baseline-compare 573/573
equal; bench outputs off; COM13 closed. Relay totals: relay1 124, relay2 521
(4 and 9 more ON operations). No group session ran, so the interlocked reset
before the next group session is still due.

Queue prompt 4, standalone 03 N05 evidence (29 November 2026,
[report](reports/2026-11-29_standalone_03_n05_evidence.md)): Arduino image L
(`02762438244FB6886BA6A96FB08C246A7F50E54EE8332953D3A396F8656CBF9E`, built from
`f0dab08`: `original_stopped` on RUNNING clear in a newer checked motion sample) was on
the board until image X. The IDF image of the same commit
(`915657C700D700AB1052D3907E40BF96FE334A00B28CDE902BFC35A90F11F68F`) was built, not
flashed. Image K (`80D0B56F0E123FBF562D1D15898F9CBCF42CC474F57BB5BE2A8E5F6D0C1BC4DB`,
`a66df4f`, the first rule with speed word 0) ran in between. Image L regression:
baseline-compare 573/573, M2 PASS, I3K drive-reported PASS (both late points with a
RUNNING-clear sample refused with no motion; the wire level is indeterminate under
lossy raw debug), I3N consistent with the open race, I1R retrigger, one input start PASS, an interlocked reset, then
`group_stop_fast` x2 PASS. Stack free was 11,348 bytes at boot and 10,868 after the
regression. Ending state: drives 1, 2 and 4 enabled, stopped and alarm-free, RAM only,
nothing saved; baseline-compare 573/573 equal; bench outputs off; COM13 closed. Relay
totals are unchanged: relay1 120, relay2 512. The interlocked reset before
`group_stop_fast` refreshed the start-speed relation. Whether that session's own end
revokes it again was not checked, so put an interlocked reset before the next group
session.

Period A complexity review (28 November 2026, [report](reports/2026-11-28_period_a_complexity_review.md)):
Arduino image J (`72658819D9E871E07C619D7831A7152DF7EA01ACB66B00EDB314285FE824FE86`,
firmware `0a61a4f`: the console dispatch split and the shared arm checks, no behavior
change; 16 KiB loop/owner task stack) was on the board until image K. The IDF image of the same commit
(`4AE9AA856374ADA1F61539EE94B79AB3D40B51DE3E2921032EC5B4D1CF24554B`) was built, not
flashed. It repeated the image I regression: baseline-compare 573/573, M2 PASS, input
starts (A2, B1, A7 x2, PT x2) PASS, `group_stop_fast` x4 PASS, a 0.30 h K1-mix
regression (80 cases, 0 anomalies) PASS; stack free 11,332 bytes at boot and 8,736
after K1. Ending state: drives 1, 2 and 4 enabled, stopped, alarm-free, not homed, RAM
only, nothing saved; baseline-compare 573/573 equal; bench outputs off; COM13 closed.
Relay totals: relay1 120, relay2 512. Group moves again need an interlocked controller
restart first (the last profile restore revoked the start-speed relation).

Wired bench 20 (25-26 November 2026, [report](reports/2026-11-26_wired_bench_20_soak_regression_closeout.md)):
frozen final Arduino image I (`BE1ED75B7A53B926924950C7DC0DC564CD84DF9FC11B080864AA8172C467C194`,
firmware `54b6b04` with the independent-review fixes; 16 KiB loop/owner task stack) was
on the board until image J. It passed the affected-case reruns (input starts, group stop fast,
a 0.66 h K1-mix regression, M2/M3). The previous image H (`F25E58A2…`, firmware
`6fa5512`) ran K1 (8.53 h, 0 anomalies), K2 (standard and extended) and M2/M3. Ending state:
drives 1, 2 and 4 enabled, stopped, alarm-free, not homed, RAM only, nothing saved;
baseline-compare 573/573 equal; bench outputs off; COM13 closed. Group moves need an
interlocked controller restart first (the last profile restore revoked the
start-speed relation). The older records below are kept as history.

Wired bench 19 (20-23 November 2026): Arduino image A (`92ACE8BF8334F54659A6AC9B4C145448D867E5AB824039B0AAB7DBD0B08EF4AE`, `08a88eb` plus the prompt 19 firmware tree, source diff `e3d2f497`) is on the board. Ending state: drives 1, 2 and 4 at addresses 1, 2, 4, enabled, stopped, alarm-free, I/O `[0,1,2,3,0,0,0,0,0]`, `baseline-compare` 573/573 equal; positions (RAM) drive 1 35849, drive 2 26065, drive 4 111224, none homed; nothing saved. The last profile stage revoked the start-speed relation of 1, 2 and 4 until the next controller restart, so group moves need a restart first. On 24 November image B (`937D69BE0CB1AFCB2387AA2C80C72BD84C2587E55C8733FC2BEC8315DC822100`, `9b34e00`, the audited prompt 19 firmware) replaced it: D2, one G1 round and G3 passed; ending state unchanged (positions 35849, 26065, 111224, 573/573 equal, start-speed relation revoked until the next restart). No fail-safe bias is fitted; addresses 3 and 5-8 were silent to a read-only `past-silent` scan ([report](reports/2026-11-23_wired_bench_19_multi_drive_remaining.md)).

On 19-20 November [wired bench 18](reports/2026-11-20_wired_bench_18_link_loss_and_host_faults.md)
first flashed Arduino `bench_s3_load_timer` image W of the committed tree
(`C3169E737370B64463F614A6CCEA10BF54011445C1E79A5E3309F1A62C78F81E`,
`5a7d9e3`; regression: input-start A1 attributed, +2000 move, the withdrawn
persistence routes refused with no frame), then image X
(`5E71644794122AA6C21E1FF9C31FDFE08919859318C470DB97D6278A1287654E`,
`5a7d9e3` plus the prompt 18 tree: velocity stop budgets with one recovery,
`recover` refused while a velocity run may move), each after `baseline-compare`
573/573 equal and a passing `before_flash_check`, with the esptool command
recorded in the report; G2 reflashed X during a move with the same command. The
final tree is Arduino Y
(`CC185E88452BC6B7965344F627027D1091A49CFACB105419888475B4C35B9F2E`) and native
IDF 5.5.5 (`973704DE822EC5E78A8532D9EA1564DF54B393117B3D742E14C006789C9E767C`),
built, not flashed (comment-only difference). Ending state:

- **Board:** image X, outputs off, COM13 closed.
- **Drives 1/2/4:** enabled, stopped, alarm-free, I/O `[0,1,2,3,0,0,0,0,0]`,
  every other setting as after wired bench 15. Positions: drive 1 [0, 28544],
  drive 2 [0, 25956], drive 4 [1, 38391] (103927); none homed. The profile
  restorations left the start-speed relation of drives 1, 2 and 4 to be stated
  before each move until the next controller restart (host state; the
  scenario tools and `bench_stress.py` state it).
- **Settings:** `baseline-compare` 573 of 573 fields equal
  (`build/bench/2026-11-20_wb18_final_compare/`). RAM only, nothing saved, no communication
  setting changed.
- **Relay wear:** none added (no bench output commanded in prompt 18; 20
  `mosfet1` pulses in the A1 regression).
- **Drive 4 (`0x0029`, wired bench 18).** The first reads after 10.7,
  30.7 and 60.7 s of silence showed RUNNING at 120 rpm. No automatic
  stop was observed. Finite moves finished across an RTS reset and a
  reflash. With stop (5) on X0-X3 no input stop was observed.

On 19 November [wired bench 17](reports/2026-11-19_wired_bench_17_communication_and_persistence.md)
flashed Arduino `bench_s3_load_timer` image T
(`66648BBCAF482F21F0212609C46784A3A5D568049877636C3D5AF763BC274A4F`, `bd99963`
plus the prompt 17 tree: stated communication and persistence facts and
routes later revised after the audit) after `baseline-compare` (573/573
equal) and a passing `before_flash_check` (drives 1, 2, 4 stopped, alarm-free,
I/O `[0,1,2,3,0,0,0,0,0]`); uploaded from PowerShell with
`PYTHONIOENCODING=utf-8`, four regions hash-verified, post-flash check PASS. An
input-start A1 regression attributed each start. The final tree after the
audit is Arduino V
`6CACDCED9F788205707B8093DD53642F9ADEB5C97E80FB6C586C4A95A3AFC505` and native
IDF 5.5.5 `719C874DBD0BD355AC6A6E12C9E502D6F5077B95467D048D2EFA669AF3A0BCA2`,
built, not flashed (T's withdrawn marker and restart routes removed, node route
and facts endpoint revised). Earlier the same day wired bench 16
flashed P and Q (`38BDB4903A1918919B3BD0BEA42B9CDF43A40D37E9B6C095D68BDA62864D9EC0`).
Ending state:

- **Board:** image T, outputs off, COM13 closed; no communication or
  persistence facts stated.
- **Drives 1/2/4:** enabled, stopped, alarm-free, I/O `[0,1,2,3,0,0,0,0,0]`,
  every other setting as after wired bench 15. Positions: drive 1 [0, 38825],
  drive 2 [6, 43381], drive 4 [5, 10203]; none homed.
- **Settings:** `baseline-compare` 573 of 573 fields equal
  (`build/bench/2026-11-19_wb17_final_compare/`). RAM only, nothing saved, no
  communication setting changed; the S0 field tables equal the baseline.
- **Relay wear:** none added (two `mosfet1` pulses).
- **Measured on drive 4 (firmware `0x0029`, wired bench 16):** HW-14 creep after a late `stop
  normal` (subdivision 4000, 2000 rpm) and Q05 persistent RUNNING
  (51200/100/900/12800, 6 of 6) both reproduced; the release after the failed
  stop ended the creep. A start 0.59 s after `alarm-clear` was ignored.

On 19 November [wired bench 15](reports/2026-11-19_wired_bench_15_control_tuning.md)
flashed three Arduino `bench_s3_load_timer` images from `d750246` plus the
uncommitted prompt 15 tree: J
(`096A4F9441C3E22814B330EC215D2F35FDF67991538C7CC25FD1E069ED7BA0ED`), K
(`219D5B97872980826F671F778D82E50240F1209EC99DF86785904E206717A5F1`) and the
final M (`7CF07BF531A6017235B898B37D20CD9C9FD373FF8667961AD51BBB583E37A161`).
J and M followed `baseline-compare` (573/573 equal) and a passing
`before_flash_check`. K was flashed with a failing check: drive 4 held alarm
5 with RUNNING set after a mid-move alarm and the application refused its
`alarm-clear` (report deviation 7); no drive had an input function 7-17 and
drive 4 was released and not moving. All uploads ran from PowerShell with
`PYTHONIOENCODING=utf-8`, four regions hash-verified, post-flash checks PASS.
The native IDF 5.5.5 image of the final tree
(`AA307B885786470F65462AEC82C017EB20A12605C21A66CE4E1F8F8ACAAD6988`) was built,
not flashed. Ending state:

- **Board:** image M, outputs off, COM13 closed.
- **Drives 1/2/4:** enabled, stopped, alarm-free. I/O `[0,1,2,3,0,0,0,0,0]`,
  control `[3, 4000, 5600, 100, 40, 100, 40, 200]`, filters
  `2, 5, 4000, 5, 10, 512`, current loop `6553, 1024, 102, 409`, LA
  `2560, 256, 20, 2560, 128, 100, 10, 2`, collision `0, 0`. Positions: drive 1
  [0, 38825], drive 2 [6, 43167], drive 4 [0, 11559]; **none homed** (alarm 5
  cleared HOMED on drives 2 and 4).
- **Settings:** `baseline-compare`: 573 of 573 fields equal
  (`build/bench/2026-11-19_wb15_final_compare_m/`). RAM only, nothing saved.
- **Relay wear:** relay2 1 ON added (with its release).
- **Candidates:** the pinned control and tuning reads are the first reads after
  the M flash (at the baseline); no deviation-threshold call is active.
- **After the audit:** the fixed tree (narrowed `alarm-clear`, API bounds,
  listed rows at algorithm 3 only) is Arduino image N
  `795852434BCAF642BCC0180E2B4DF89517FA4A01FD842C7FC15A9CDA9474DD85` and native
  IDF `9ACB787E0D4003EBDEB60F057FA9C96723F8CD180850C624329C073B07762A27`, built,
  not flashed; prompt 16's first regression checks the narrowed rule.

On 19 November [wired bench 14](reports/2026-11-19_wired_bench_14_velocity_jog_pv.md)
flashed Arduino `bench_s3_load_timer` image G,
`B8531E8D161BEBE8D1DD2A2200F9E3F2505AC0B9A93AEE5C975505E86C1B2AEB`, built from
`eb0dbad` plus the uncommitted prompt 14 tree, after `baseline-compare`
(573/573 equal) and a passing `before_flash_check` (drives 1, 2, 4 stopped,
alarm-free, I/O `[0,1,2,3,0,0,0,0,0]`), uploaded from PowerShell with
`PYTHONIOENCODING=utf-8`, four regions hash-verified, post-flash check PASS. It
carries prompt 13's image F changes (G1: one PT record ran +801 of 800; a
trigger whose PIN hold ended too early refused before the ON). Image H of the
final tree (comments and one unused helper removed,
`3958357FBAAF54D02F8C69CAA5C9CB08A84CA061698B794EDF57029946BD9D59`) and the
native ESP-IDF 5.5.5 image
(`40539336AE7762D8B571480EC3A7C44E0BC29A6AFE12933B5785008897F70EC6`) were
built, not flashed; after the independent audit the tree changed again (raised
limits serial-only, qualify/raise exclusive, edge-mode PV only in the dead-man
layout): Arduino image I
`2599C8A8913D72F813A6D997603EFF21168C94A302809FDFA65B017D93BB5D4D` and the
native IDF image
`4E7F1280CDDBDAD60B48C817E7215BDE5D2603F0ABA244F2D24E8378DDC0F4B1`, built, not
flashed. Phase B ran on drive 1 with X0 = 8, 9, 13, X1/X2 = 14/15,
X3 = 5 (polarity 1, dead-man), 10 or 16, restored trigger first; phase C ran
on drive 2 at subdivision 1000 and 6000 (restored to 1000). Ending state:

- **Board:** image G, outputs off, COM13 closed.
- **Drives 1/2/4:** enabled, stopped, alarm-free. I/O `[0,1,2,3,0,0,0,0,0]`,
  `0x0050` = 0, `0x0051` = 0, JOG words [120, 100, 100], PV records 1-8 at
  100 rpm, every PT record `[120, 100, 100, 0, 5000]`. Positions: drive 1
  [0, 38488] not homed, drive 2 [6, 43197] homed, drive 4 [0, 11289] homed.
- **Settings:** `baseline-compare`: 573 of 573 fields equal
  (`build/bench/2026-11-19_wb14_final_compare/`). RAM only, nothing saved.
- **Relay wear:** relay1 2 and relay2 9 ONs added (each with its release);
  `mosfet1` 27 and `mosfet2` 22 since the flash.
- **Velocity limits:** legacy on every restart; no cell promoted.

On 19 November [wired bench 13](reports/2026-11-19_wired_bench_13_pt_segments.md)
flashed four Arduino `bench_s3_load_timer` images, each after
`baseline-compare` (A: 573/573 equal; C: 48 differ, the recorded W0 target
words; D: 16 differ, drive 2's W0 words; E: 573/573 equal) and a passing `before_flash_check` (drives 1, 2, 4 stopped,
alarm-free, I/O `[0,1,2,3,0,0,0,0,0]`), uploaded from PowerShell with
`PYTHONIOENCODING=utf-8`, four regions hash-verified and a passing post-flash
check:

- A, `00C4396977A322DB3DC9BDF2620EA13EB444FD530D3BABEA8F49437334B92956`:
  experimental (`MOTORCONTROLRS_WB10_EXPERIMENT`, `29ca5bf` plus the
  uncommitted tree), the W0a order witness only.
- C, `CF4CB01F975793F7138710411F1E2A93E6875119C136940DFD9C3CD0272A36DE`:
  production with the promoted PT target setter (`0412698` plus the
  uncommitted tree): P1, P2, P5, P8, P12.
- D, `A904242C4D63C488B5D8ED05738AF34F12E0211FC186828FC2BDCAC09C81FDB6`:
  C plus the absolute PT refusal: P2r, P9, P10, P12.
- Last, E, `3FF3A04F97D1CC25A6CB9517BB0C8BD81CB45C889EA3B21DF08510C72A2B5491`
  (firmware-source diff `DD25852ADA5F3577A58CCDDE6EE4266A20A01660CCA67959A3426A79E533B7D7`):
  D plus the caps fix (`input_start_kinds` lists `segment`) and a header
  comment: short regression P1, P2r, P12. It is on the board. After the
  independent audit the tree gained the PT trigger's PIN-hold check and the
  qualified-target comparison; that image F
  (`BFC27BE27E637CA8D7F7DC479D2E1DF3893B31A64A4F262E0B762947221FBCD2`) was built,
  not flashed.

Image B (`8104E1A046BDA9F53B1FAB4FBF78AFEACDCB8227C7267CECD4CFAE84AAC68F9F`)
was built and not flashed. The native ESP-IDF 5.5.5 image of the final tree
(`ED1D3D839D097949DC284A851C7846B20255555473C6D6610A41428E0F23B427`) was built,
not flashed. The PT runs used X0 = 12 and X1-X3 = 14-16 on the armed drives,
restored trigger first. Ending state:

- **Board:** image E, outputs off, COM13 closed.
- **Drives 1/2/4:** enabled, stopped, alarm-free. I/O `[0,1,2,3,0,0,0,0,0]`,
  `0x0050` = 0, every PT record `[120, 100, 100, 0, 5000]` (speed, ramps,
  target words). Positions: drive 1
  [0, 15600] not homed, drive 2 [0, 1435] homed, drive 4 [0, 11289] homed.
- **Settings:** `baseline-compare`: 573 of 573 fields equal
  (`build/bench/2026-11-19_wb13_final_baseline_compare_e/`). RAM only, nothing saved.
- **Relay wear:** relay1 25 and relay2 25 ONs added, `mosfet2` 23; `mosfet1`
  (trigger) only through `arm trigger`.
- **Owner action:** whether `0x0050` = 1 takes effect for PT after a save and
  power cycle is deferred to the owner's return (with prompt 17's power cycles).

Earlier on 19 November [wired bench 12](reports/2026-11-19_wired_bench_12_switch_homing.md)
flashed Arduino `bench_s3_load_timer` image F,
`A844990952F3F68A83B0B64038F8BAF55DC90C00C9D5A966FFBC003ACF06E362`, built from
`93f8f36` plus the uncommitted prompt 12 tree (firmware-source diff
`18129F07841EE298FA53DC7AFC83F198087107322129BE6275E72DAF232F0F5E`), after
`baseline-compare` (573/573 equal) and a passing `before_flash_check`, four
regions hash-verified. The native ESP-IDF 5.5.5 image of the same tree
(`AE9325CDDD8E2968CA7D0978888D0839DF82A7B678F2CE2BFDDA8396B2BD7613`) was built,
not flashed. The switch-homing runs moved drives 1, 2 and 4 with emulated
switches on X0-X2; one run's evidence cap left a drive 1 search running until a
later prepared stop (report deviation 1). Ending state:

- **Board:** image F, outputs off, COM13 closed, drive 1 selected.
- **Drives 1/2/4:** enabled, stopped, alarm-free. I/O `[0,1,2,3,0,0,0,0,0]`,
  `0x0017` = 0, `0x0018` = 0, limits [0,0], homing words 24/120/60/100/0/0,
  auxiliary 0. Positions: drive 1 [0, 19167], drive 2 [0, 1435], drive 4 [65535, 65136] (-400); drives 2 and 4 homed, drive 1 not (its last homes were H6, H7, L8).
- **Settings:** `baseline-compare`: 573 of 573 fields equal, 0 unknown
  (`build/bench/2026-11-19_wb12_final_baseline_compare/`). RAM only, nothing saved.
- **Owner action:** none needed for prompt 12; the collision methods wait for a
  mechanical stop (README deferred table).

Earlier on 19 November [wired bench 11](reports/2026-11-19_wired_bench_11_limits.md)
ran the L cases on production image B (above), then flashed three Arduino
`bench_s3_load_timer` images built from `58038c5` plus the uncommitted prompt 11
tree, each after `baseline-compare` (573/573 equal) and a passing
`before_flash_check`, four regions hash-verified:

- C, `94BED1BC2E678528B5928B3FC8AFF42B45CDFEB5899EEB6617D6D33483C28B34`: first
  soft-limit run (`soft`, `soft_b`); the binding was dropped by a reconcile read
  after the enable (deviation 2).
- D, `EF19FA386E9512E214E95912060398845C1E0B3D57D69FE00B66DC95F97919D3`: the same
  in the configuration publish path (`soft_d`).
- Last, E, `34B126BBF2782F5423F2FD8A7DA2297E3B0EFE4E65E29899118A8086417BBE24`
  (firmware-source diff `8261819B2D5D323CF9409178D3AECB6F5C9DF3263ED8632DFE18A379BC99677C`):
  S1-S4, S6, S7, L5a, L7 and the L1 regression. It is on the board.

The final tree differs from E only in the regenerated ledger note strings of
`Registers.cpp`; its Arduino image
(`EE03FB98FA059F317E06647CD35A78FD1957024ED37096C3AA1A15EB40CD70E7`) and native
ESP-IDF 5.5.5 image
(`48D5713690E133D0CE601E2199D838DCC351DD87F41238B06D51E3C2B73B8103`) were built,
not flashed. Ending state:

- **Board:** image E, outputs off, `aux1` active, drive 1 selected, COM13 closed.
- **Drives 1/2/4:** enabled, stopped, alarm-free, speed 0. I/O
  `[0,1,2,3,0,0,0,0,0]`, `0x0017` = 0, `0x0018` = 0, limits [0,0], homing words
  24/120/60/100/0/0, auxiliary 0, profile [100, 100, 60, 0, 5000].
  Position words: drive 1 [0, 1251], drive 2 [0, 1238], drive 4 [0, 1059];
  drive 4 not homed.
- **Settings:** `baseline-compare`: 573 of 573 fields equal, 0 unknown
  (`build/bench/2026-11-19_wb11_final_baseline_compare/`). RAM only, nothing saved.
- **Owner action:** none. The owner is away from 2026-11-20 for about 14 days;
  no step that needs a power cycle was run.

<a id="november-drive-4-closure"></a>
Later on 19 November the owner power-cycled drive 4 with image B still on the
board. `baseline-compare` then read all 573 committed fields on drives 1, 2
and 4 equal to the baseline, 0 unknown
(`build/bench/2026-11-19_wb10_power_cycle_compare/`). Drive 4 reloaded its
stored homing words 24/120/60 and jog speed 120; the 06/09 owner action is
closed. HOMED and the -500 position from prompt 10 are gone with the restart;
drive 4 needs a home before any homed-reference test.

On 19 November [wired bench 10](reports/2026-11-19_wired_bench_10_paired_value_encodings.md)
ran four controller images built from `bae5048` plus the uncommitted working
tree. Three were experimental images with the
`MOTORCONTROLRS_WB10_EXPERIMENT` flag (historical: the flag and its
`driver experiment` admission were removed when wired bench 13 promoted the
stored PT targets; no current image has them):

- A, `ADD8DCC43995BE3A1670AC6061C8CC734A8993FD4ABD43D218AD436F6D222E5C`: P1
  first run.
- A2, `57E3C5352CC66B3B80B245E20ADFE690A097BFC23D314777530BE7CEB15CE28D`: RB, P1
  rerun, P2, P3, P3D, P4, E1.
- A3, `A631A6F30AEB442AFCAF80922A0A84DCB980F5132931C31642A65601085C9515`: E3P,
  E3X, E3P rerun, E3N, E2, E2R.
- Last, the production image B of the final tree,
  `0D13EAA78539754CC52390EA20AF291B415EF470E45AEA6DD2DE8992B282F2B9`: R10. It
  is on the board. Memory on B: internal free 341,484 bytes (minimum 336,336),
  PSRAM free 7,108,140, loop stack free lowest 5,812 bytes.

The final tree's native ESP-IDF image
(`04D7C416E34B6C9879FF5263235D432B1538BA111902CEFFF3613867267AB373`) was built,
not flashed. Ending state:

- **Board:** image B, outputs off.
- **Drives 1/2/4:** enabled, stopped, alarm-free. I/O `[0,1,2,3,0,0,0,0,0]`,
  input filter 2, deviation threshold 4000, `0x0018` = 0, `0x0019` = 0,
  limits [0,0]/[0,0] on all, PT pulse words [0,5000].
- **Drive 4:** homing words 35/60/30/100/0/0 (inherited, RAM; baseline
  24/120/60), jog speed 30 (inherited, RAM; baseline 120), auxiliary 0, HOMED
  set, position words [65535,65036] (-500, live).
- **Settings:** `baseline-compare`: 573 fields, 4 differences (the inherited
  drive 4 words above), 0 unknown.
- The drive 4 follow-up from this run [closed on 19 November](#november-drive-4-closure).

On 19 November [wired bench 09](reports/2026-11-19_wired_bench_09_input_and_serial_starts.md)
flashed four Arduino `bench_s3_load_timer` images: `dd2fb1c` (A,
`695A6D7571610F78509D96CE3740187C78471F6626BE59CB9BF85E6B2BF65DA2`), then
`dd2fb1c` plus the uncommitted prompt 09 tree with the `aux1` fix (B,
`B16B6C2678DC2CFF7948D0702F6F7610A91FD10CF9A211ACC2E35ABC30C6274B`), with the
standstill rule (C, `58F83CDF7F1687299607720E3B2511BFB0ABF73F56B18AB5AC54C9E1B8A5766B`)
and, last, the final firmware tree with the further-start rule (D,
`28D9E1D7F8D71CD6B15F016280A38239C5E2A5BB49A65CD6197A3FF678B0591C`,
firmware-source diff `DF6A64D07B14DFD19A08F79C58E3CE2DCA8A7EFFCBAEA0F7CF19CA467DD1528B`;
reflashed once to restart the controller). Each flash followed a passing
`before_flash_check`; four regions were hash-verified each time. The final
tree's native ESP-IDF 5.5.5 image
(`1E09D77DA2CBF760A68101D3911FAEE5BDA88F5F9421890C14B1A3D648B53698`) was built,
not flashed. Ending state:

- **Board:** image D, all bench outputs off, `aux1` active (Y0 off), drive 1
  selected with board declarations, group empty, debug off, COM13 closed.
- **Drives 1/2/4:** enabled, stopped, alarm-free, speed 0. Position words:
  drive 1 [0, 30142], drive 2 [0, 29883], drive 4 [1, 46733]; drive 4 not
  homed. I/O `[0,1,2,3,0,0,0,0,0]`, `0x0050` 0, deviation threshold 4000,
  input filter 2, profile [100, 100, 60, 0, 5000].
- **Settings:** `baseline-compare`: 569 of 573 fields equal. Differences, all
  RAM on drive 4: 06's homing words 35/60/30 (baseline 24/120/60) and 09's
  velocity speed word 30 (baseline 120; its restore snapshot went stale).
- The drive 4 follow-up from this run [closed on 19 November](#november-drive-4-closure).

On 19 November [wired bench 07](reports/2026-11-19_wired_bench_07_stop_release_inputs.md)
flashed two Arduino `bench_s3_load_timer` images. Both were built from base
`1441c55` plus the uncommitted prompt 07 tree. Each flash followed a passing
`before_flash_check`, and four regions were hash-verified each time.

- The image with the stop/release admission rule, the observers and the group
  abort: `E8C9D267DCE8BB1D7DAE094BDDD4B995BB3B77CF4947AC243A5F0D86F3F534E5`
  (firmware-source diff
  `E4F150DD60E63714287F39F1CBBDADEC263CC10FD4A7B437317AC41D67155C37`).
- Last, the final-tree image with the enable refusal added:
  `952BFA1B8F1A151E3507D130A61FF862AC1CE415026A3EC28930B0BB00469EAE`
  (firmware-source diff
  `EEF1B7F7943FE59E799A91C380B08C9CBDC6BF417BAAEE7A48937994BCE22C3E`; the
  untracked files are host scripts and tests).

The final tree's native ESP-IDF 5.5.5 image
(`0284D44EDBA57217C1B4058E35F95BFF9033D3F5835FDD3E8702297905EBB598`) was built,
not flashed. Ending state:

- **Board:** prompt 07 final image, all bench outputs off, `aux1` active (Y0
  off), drive 1 selected with board declarations, group empty, debug off,
  COM13 closed.
- **Drives 1/2/4:** enabled, stopped, alarm-free, speed 0. Position words:
  drive 1 [0, 15329], drive 2 [0, 15037], drive 4 [0, 40389]; drive 4 not
  homed. I/O `[0,1,2,3,0,0,0,0,0]` (X3 and Y0 back to 0), deviation threshold
  4000, input filter 2. Velocity words [120, 100, 100], profile
  [100, 100, 60, 0, 5000].
- **Settings:** `baseline-compare`: 570 of 573 fields equal. The three
  differences are 06's inherited drive 4 homing words (35/60/30 in RAM against
  the baseline 24/120/60); prompt 07 returned them to those pre-run values.
- The drive 4 follow-up from this run [closed on 19 November](#november-drive-4-closure).

On 19 November [wired bench 06](reports/2026-11-19_wired_bench_06_outputs.md)
flashed three Arduino `bench_s3_load_timer` images. All were built from base
`05c02d4` plus the uncommitted prompt 06 tree. Each flash followed a passing
`before_flash_check`, and four regions were hash-verified each time.

- The measurement image with the D9 experiment:
  `BDF4055E4F8D93E0AB2AB26CD178B427025C3B4C5B38470971A77E149F102E66`.
- The image with the release fix, the pinned snapshot and the experiment
  removed: `7487D9D2AB294FC380A718B03AF20AE91000E3551B053F4D3535F1673CE99E76`.
- Last, the final-tree image
  `EC564FA888B5AFD8A78D2308058B3CAA7C68AC1A97AD62ED2DC0F53BCD991B92`
  (firmware-source diff
  `E8E5206C3DB8078C895F06AAD57FA747B3C57817269751EEE2F82C63B1982A23`, plus the
  untracked `ParameterWrite.h` `8498DCCC...45945C20` and `ParameterWriteApp.h`
  `FC819A57...B8954EF5`).

The final tree's native ESP-IDF 5.5.5 image
(`7B7B03EECA16E188DBCE07012D8AC31A3F988291ABEC3A0DF5F6635BC41954E6`) was built,
not flashed. Ending state:

- **Board:** prompt 06 final image, all bench outputs off, `aux1` active (Y0
  off), drive 1 selected with board declarations, COM13 closed.
- **Drives 1/2/4:** enabled, stopped, alarm-free, speed 0. Position words:
  drive 1 [0, 7750], drive 2 [0, 7524], drive 4 [65535, 63490] (drive 4 moved
  and homed in prompt 06). I/O `[0,1,2,3,0,0,0,0,0]`, deviation threshold
  4000, input filter 2.
- **Settings:** `baseline-compare`: 570 of 573 fields equal. Drive 4's homing
  method/search/return words read 35/60/30 against the baseline 24/120/60.
  These are RAM values left by an O7 run whose restore had no snapshot; ramp
  and offset are equal.
- The drive 4 follow-up from this run [closed on 19 November](#november-drive-4-closure).

On 19 November [wired bench 05](reports/2026-11-19_wired_bench_05_status_mapping_input_timing.md)
flashed three Arduino `bench_s3_load_timer` images built from base `852ea51` plus
the uncommitted prompt 05 tree, each after a passing `before_flash_check`, four
regions hash-verified: the measurement image
`874A1E442659B538B8D543E31A0C713908392C26FE948D22DFA96F4477E22F4F` (candidate
filter set, no record; firmware diff SHA-256 `D85C0E0C...4849B` plus
`IoStatusRecord.h`), then the record image
`FBA6F1BE8FFE347978F8E29DCCB3142ADBCEB0272A1890592ED06FACD0E26837` (record and
committed filter set; firmware diff SHA-256
`F6D1E47BDDD461B73DB530FF159DA12045B5202078F1BA7DCDA52B9D1A55C179`,
`IoStatusRecord.h` `2548D970...5C146D`), and last the final image
`4C67FABA697EFFB38E0A0A97860DDFD8469239EC05900D2C9AC937AB7C05D006` (firmware
diff `F70FBE8C53D09144DC9AF93E0BD5C59D5DF3C2CAB882D329BDB3E9D46D87D6ED`, the
same header; only the regenerated `INPUT_FILTER` ledger note differs from the
record image). The final tree's native ESP-IDF 5.5.5 image
(`3B96064A75C9711D7EA53D1AB37EE40DE4420A78CF93020ECA568B18612DE8BA`) was built,
not flashed. Ending state:

- **Board:** prompt 05 final image, all bench outputs off, `aux1` active,
  drive 1 selected with board declarations, group empty, debug off, COM13
  closed.
- **Drives 1/2/4:** enabled, stopped, alarm-free, raw positions
  7,750/7,524/7,513 (unchanged), I/O `[0,1,2,3,0,0,0,0,0]`, input filter 2.
- **Settings:** `baseline-compare` after the last write: 573 of 573 fields equal
  the committed baseline. Every written polarity, function and filter word was
  restored and read back; nothing was saved, no drive restarted.

On 19 November [wired bench 04](reports/2026-11-19_wired_bench_04_harness.md)
flashed nothing and reset nothing: the board still runs the prompt 03 Arduino
image below (`FC96A712...BE51CD43`), whose firmware sources equal commit
`7f95e46`. It ran the harness scenarios (H01-H09) from base `7f95e46` plus the
uncommitted prompt 04 harness. Ending state:

- **Board:** prompt 03 Arduino image, all bench outputs off (each turned on
  twice, in the two H01 runs that switched), `aux1` active with 10 recorded
  edges from H02, drive 1
  selected with board declarations, group empty, debug off, COM13 closed.
- **Drives 1/2/4:** enabled, stopped, alarm-free, raw positions
  7,750/7,524/7,513 (unchanged), I/O `[0,1,2,3,0,0,0,0,0]`.
- **Settings:** a fresh capture (H09) has the committed baseline's values and
  dispositions for all 573 fields; every written field (drive 1 input filter,
  drive 2 X3, drive 4 Y0 and custom) was restored and read back. Nothing was
  saved; the drives were not restarted.

On 18 November [wired bench 03](reports/2026-11-18_wired_bench_03_connected_setters.md)
flashed `bench_s3_load_timer` built from base commit `c943b76` plus the
uncommitted prompt 03 working tree (firmware source diff SHA-256
`1A8DC186C0F8512F1490173E345B1F5F5994FC2746DE84CA19D50D2DA823CA4B`), image
SHA-256 `FC96A71288A828607114EEBB539453C175C14C0D7368E79503FC3B40BE51CD43`,
hash verified (second upload; the first hung in the PlatformIO output thread
and was repeated). The same tree's native ESP-IDF 5.5.5 image
(`B047B71FB7A2047F81216F9125BF5B704D988A2235EB34257FA11491AC02A8B9`) was
built, not flashed. Settings routes now take CONFIGURE/SEGMENT input records
with connected terminals. The run also closed prompt 01's B11 and B08 (staged
group moves on 1, 2, 4). Ending state:

- **Board:** Arduino prompt 03 image above, all bench outputs off, `aux1`
  active, drive 1 selected with board declarations, group empty, debug off,
  no start-speed guard (controller reset at the end), COM13 closed.
- **Drives 1/2/4:** enabled, stopped, alarm-free, raw positions
  7,750/7,524/7,513 (after the B08 moves).
- **Settings:** every settings read (59 groups per drive) equals the
  restoration baseline. Nothing was saved; the drives were not restarted.

Previous image: [wired bench 02](reports/2026-11-18_wired_bench_02_fixture_wiring.md),
described below.

On 18 November [wired bench 02](reports/2026-11-18_wired_bench_02_fixture_wiring.md)
flashed `bench_s3_load_timer` built from base commit `5dbcaa1` plus the
uncommitted prompt 02 working tree (firmware source diff SHA-256
`A1DEFE3276FAD8034C709613205CDC1D6C5BCCA34CFAE7F80E92743F284F7C1C`, new
`examples/common/FixtureWiring.h` SHA-256
`8C5BA1C51896715A4C83404BD55C814FA7274A9468D1025EBA3D0C9D431AAB0E`), image
SHA-256 `4F1A44B84DD022E24D334BF9A82FB98B38F53868DFDE0930F8F7FAD28FE341AD`,
hash verified. It boots with the board wiring table: X0-X3 connected on
drives 1, 2 and 4, Y0 connected on drive 4. Before it, the same tree's native
ESP-IDF 5.5.5 image (SHA-256
`D7ED0E090EB59DBA910FBBD215D656FC8E5211BF8C6780B508B2629D91E0A05F`) ran the
table parity check. The image hashes belong to that working tree, not to a
commit; the commit that records it carries the same sources. Ending state:

- **Board:** Arduino prompt 02 image above, all bench outputs off, `aux1`
  active (drive 4's Y0 off, inverted wiring), drive 1 selected with board
  declarations (X0-X3 connected, source `board`), group empty, debug off,
  COM13 closed.
- **Drives 1/2/4:** enabled, stopped, alarm-free, raw positions 6,692/6,472/6,460.
- **Settings:** every settings read (59 groups per drive) equals the
  restoration baseline, including I/O `[0,1,2,3,0,0,0,0,0]` and profile
  `[30,100,100,60,0,5000]`. Nothing was saved; the drives were not restarted.

Previous image: [wired bench 01](reports/2026-11-18_wired_bench_01_baseline.md),
`bench_s3_load_timer` from `9ac8623`, SHA-256
`7D5316EF18E5566A9A0B3C98667CEEDB148B8AD95E783D1D8962B271FFE3D365` (boots with
every terminal unconnected).

## Restoration baseline

[`reports/wired_bench_baseline.json`](reports/wired_bench_baseline.json), schema
`motorcontrol-rs/wired-bench-baseline/1`, is the reference state that wired
bench prompts restore to (COMMON restoration rule). It holds, per drive, the
live identity and state (evidence, never restored), every settings read of
18 November with its exact console line, operation ID and raw value, and one
entry per settings field with its restoration route (setter, facts, readback,
order, first admitting prompt) or the reason it has none. Comparison uses the
captured value, never a printed default. Since
[wired bench 04](reports/2026-11-19_wired_bench_04_harness.md) the harness
compares (`baseline-compare`), captures (`baseline-capture`) and restores
(`restore`) against it field by field, through ordinary setters only. The file
changes only through `baseline-capture --reason TEXT --prompt NN`, committed
with the report of the prompt that intended the change
([rules](bench_scenarios.md#wired-bench-scenarios-and-run-folders)).

## Earlier fixture and wiring records

Before 18 November the terminals were unwired.

On 18 November the [bench I/O relay check](reports/2026-11-18_bench_io_relay_check.md)
flashed `bench_s3_load_timer` from `afe3588`, SHA-256
`3F3A691D80937EC04E0F1469CA8A702BF9AD41854D1DB57AE07DD81B4125C59D`, and pulsed
both relays with no motor traffic, then checked the wired I/O after the owner
reconnected the bus, the XCOM +24 V link and the last I/O cable (the earlier
silent bus and empty input map were those missing connections). Drives 1/2/4
ended enabled, stopped, alarm-free, at position 0 after a power cycle, with
I/O words `[0,1,2,3,0,0,0,0,0]`; nothing was saved and nothing moved. The
board ends on `afe3588` with all bench outputs off and COM13 closed. The
drive state below is from the earlier session.

The [16 November unattended bench tests](reports/2026-11-16_unattended_bench_tests.md)
used the unwired fixture.

- **Image:** `bench_s3_load_timer` from `f7368a2`, SHA-256
  `C1E33A28318D6848C08888C174688F95D7EBABBD5527F93473770D913DF79866`.
- **Drives 1/2/4:** enabled, stopped and alarm-free, raw positions
  109,162/137,917/274,722.
- **Settings matching that session's starting reads:** driver, I/O, control and
  tuning settings, including alarm threshold 4000, and all 48 segment and
  start-speed records.
- **Homing auxiliary:** 0, written back after the soak.
- **Still in RAM:** the last move profiles, homing method 33 or 34, and JOG
  speed 60 on drives 2 and 4. Nothing was saved.
- **Controller:** drive 1 is selected, the group is empty, the owner is idle and
  COM13 is closed.

Before that, the [16 November HIL regression](reports/2026-11-16_hil_regression.md). It
followed an owner power cycle of the drives and ended on `bench_s3_load_timer` from `baa91c9`,
SHA-256 `19E89B5D3257D78A128D96DD7D9CEA59F67CE11724CBCC5BEF021A73B06E506E`. The first part ran on
`e56d4c0` (`56FE9FDDBEEBC3B11C2039CCBAF64807C4E335C16F08AC58B208C11BD59B9D7F`).
Drives 1/2/4 ended enabled, stopped and alarm-free, raw positions 2,975/1,450/4,916. I/O
`[0,1,2,3,0,0,0,0,0]`, input filter 2, lock delay 200 and homing auxiliary 0 match the power-up
reads. RAM still holds the last move profile, staged homing method/rates and JOG speed; nothing
was saved. Drive 1 is selected, the group is empty, the owner is idle and COM13 is closed.

Before that, the [16 November 04/09 audit](reports/2026-11-16_multi_drive_04_09_audit.md)
used ordinary `bench_s3_load_timer` from `8982a98`, SHA-256
`ea94e709234db9cce2c24615abd6e8d28a5f6a6250d3bcf05c432297f3abb5df`.
Drives 1/2/4 ended enabled, stopped and alarm-free, raw positions 884/579/571 and
speed 0. All six profile words were restored to `[30,100,100,60,0,5000]`;
configuration was unchanged. Drive 1's nine I/O words were restored to
`[0,1,2,3,0,0,0,0,0]`. No EEPROM write or motor restart occurred.
Drive 1 is selected, group empty, debug/monitor/load off, DE off, owner idle with
no pending/retained work and COM13 closed. Restoration revokes start-speed
relations again: groups cannot install them; selected-axis moves need their
normal fresh reads and explicit relation qualification. A successful startup
test does not clear that guard within the session.

The [16 November M04 checks](reports/2026-11-16_multi_drive_04_input_programming.md)
used ordinary `bench_s3_load_timer` from `e43c8d0`, SHA-256
`43a259fa5ca09ca3fe860cc0b205bfddfa2ab83300fcb1732bf29ebdfe453931`.
Drive 1 ended enabled, stopped and alarm-free, raw position 590 and speed 0.
Its nine I/O words were restored to `[0,1,2,3,0,0,0,0,0]` and its six profile
words to `[30,100,100,60,0,5000]`. Subdivision 1000 and word order 0 were
unchanged. Drives 2/4 were not accessed; their earlier ending state is below.
No EEPROM write or drive power cycle occurred. Drive 1 is selected, group
empty, monitor/debug/injected load off, DE off, owner idle with no retained
work and COM13 closed. A new move needs fresh ordinary readiness evidence.

Two preflights on 15 November received no response to the address 1
model read. See [multi-drive 08](reports/2026-11-15_multi_drive_08_enable_wait_lifetime.md)
and [standalone 02](reports/2026-11-15_standalone_02_profile_staging.md).
The later M09 run reached all three drives.

The [15 November M09 checks](reports/2026-11-15_multi_drive_09_member_motion_requests.md)
used ordinary `bench_s3_load_timer` from `7a97050`, SHA-256
`c213825b1e6522ceea5b6707affb583fc9736d0c6eb887d737bd3b3e31e9f6d2`.
Drives 1/2/4 ended enabled, stopped and alarm-free; latest raw positions were
490/388/380. All six profile words were restored to `[30,100,100,60,0,5000]`;
subdivision 1000 and word order 0 were unchanged. No EEPROM write or drive power
cycle occurred. Drive 1 is selected, group cleared, debug off, DE off, owner
idle and COM13 closed. The final candidate restoration invalidated host motion
qualification; a new move still needs its normal readiness facts.

The earlier [13 November drive group tests](reports/2026-11-13_multi_drive_02_drive_group.md) used:
image `bench_s3_load_timer` from `b7dd6fb`, SHA-256 `9F9845B58E0CE6B46085BBECB3058BD779E23E80F9D4AE8FE34836873A74B401`.
Ending state of drives 1, 2 and 4: enabled, stopped, alarm 0, motion words 1, 3 and 3, raw positions
718,991, 506,153 and 504,851. RAM holds accel and decel 300 ms and start speed 30 from the multi-drive 01
staging; settings are at their original values; nothing was saved. The group 1, 2, 4 is declared; drive 1
is selected. The same day's [broadcast test](reports/2026-11-13_multi_drive_01_broadcast_acceptance.md)
used `0984e14`, and the [4-hour soak](reports/2026-11-13_multi_drive_settings_and_soak.md) used `5938f1d`.

Before that, the [12 November three-drive tests](reports/2026-11-12_multi_drive_write_motion_stress.md) used
image `bench_s3_load_timer` from `5938f1d`, SHA-256 `5FE6D51A64EF4481D19FAD3C7BBF3DF7DDAF8A83E12121B2CBBED4EDF4E54912`.

Before that, the [4 November stop normal recheck](reports/2026-11-04_stop_normal_rate_ceiling.md) used image `bench_s3_load_timer`
from `d3cd883` (the same firmware sources as the merge `7d2a2f6`), SHA-256 `56F4F0BF5B4E35E87663FE7A77CD24D95D259CD61D72A5255D47EC744BAFFF27`,
subdivision 1000, status 3, alarm 0, ending raw position 121,225. Auxiliary 7, homing words and the profile
from the last staged move were written to drive RAM in these sessions with no save; a motor power cycle returns
the stored values. The [2 November bench regression](reports/2026-11-02_standalone_14_bench_regression.md)
used image `c21bd18`, SHA-256 `FF84F5D261894A3B204FBAF263A924792F80FD3061ACF63D40F1A90A35A82B2B`.
The table below is the older 7 October ending state, kept for its retained evidence.

The [7 October default-position boundary report](reports/2026-10-07_position_limits.md)
records this earlier image and final readback:

| Item | Recorded ending value |
| --- | --- |
| Controller firmware | Arduino `bench_s3_load_timer`, Arduino 3.3.11 / ESP-IDF 5.5.5 |
| Firmware SHA-256 | `5e9dc8a7d3d7c463482e511c573d6908dbe4f218f39143cca97881129645e025` |
| Subdivision | 51,200 |
| Native position profile | `[30,500,500,60,0,32000]` |
| Motor firmware / algorithm / configured encoder | `0x0029` / raw 3 / 4000 |
| Raw state | Position 240,971,966; speed 0; motion 1; alarm 0; enabled, not running |
| Host next-move intent | 60 rpm, 100 ms acceleration/deceleration |
| Session cleanup | UART idle, DE off, no pending/reserved/retained operations or recovery interlock; monitor/debug/injected load off; COM13 closed |

Session coordinates were RAM-only. No persistent coordinates, device counter
clear, motor firmware update or persistence write occurred in that campaign.
The profile's six words and raw position are evidence, not startup values to
write automatically. Later source commits do not prove that the board was
reflashed. Fresh readback must precede another settings or motion sequence.

The nominal hardware encoder is incremental, differential, three-channel,
1000 PPR, with documented four-times decoded resolution 4000. Full-step geometry
is 200 steps/revolution. See the [identity reconciliation](reference/11_ess23_rs20_identity.md).
These specifications do not resolve algorithm 3, a universal model/version/DIP
mapping, calibrated shaft accuracy or the physical interpretation of every
feedback field.

## Evidence and remaining qualification

| Evidence | Result and boundary |
| --- | --- |
| [Default-position boundary](reports/2026-10-07_position_limits.md) | 408 finite motion/stop cases passed, plus rejection and ordinary relative/absolute regressions on the recorded Arduino image |
| [Rate-boundary experiment](reports/2026-10-07_rate_boundary.md) | 4 h 08 s / 4,580 cases passed within its stated envelope; broader tests reproduced four reset-like failures whose cause remains unresolved |
| [USB and overnight investigation](reports/2026-10-07_overnight_hil.md), [November follow-up](reports/2026-11-02_standalone_promptset_audit.md) | The old HWCDC stall led to the shared IDF USB driver. November stress tests found another output stall (HW-12); its cause remains open. Later passing runs do not close it. |
| [Completion investigation](reports/2026-10-07_position_completion.md) | High-subdivision speed/ramp cases retained persistent RUNNING and stop failures; conservative defaults do not repair the drive firmware |
| [Arduino/native-IDF parity](archive/reports/ess_release_26_2026-10-05.md) | Matched finite S3 motion/stop/load/settings evidence on those images; later Arduino results do not qualify every native-IDF image |
| [Stored-record checks](archive/reports/ess_release_16_2026-10-04.md) | Selected settings restored; shared-start 1 write/readback mismatch remains FAIL/uncertain, without replay |

Current default positioning combines at most 2,000 rpm, 50,000 command
increments/s and native ramp times 100..2,000 ms. At subdivision 51,200 the
integer ceiling is 58 rpm. This is a tested policy for one motor/firmware,
not a universal drive rating or proof of absolute reliability. The rate was
200,000 until a late `stop normal` above about 60,000 increments/s was found to
leave this drive creeping ([report](reports/2026-11-04_stop_normal_rate_ceiling.md)).
Bench scripts that raise the limit must have `stop fast` ready for that case.

The [wired tests](bench_io.md) and [camera runs](bench_camera.md) apply
only to their recorded cases. Independent TX/RX/DE timing, calibrated shaft
accuracy, loaded mechanics and real switches remain unqualified. Check the
specific image and case before relying on a serial or persistence result.
Software timestamps bound observations; an echo is not a confirmed write and
an acknowledgement is not completed motion. The [backlog](backlog.md) and
[release scope](releases/1.2.0.md) retain the unresolved cases.

## Starting and ending a test session

The [stage 20 rehearsal](reports/2026-12-29_ess_20.md) uses native fake
devices and synthetic transcripts. Put its outputs outside `build/bench`.
Its synthetic minimum, activation and reset data cannot admit a real
drive or change the physical relay totals. The stage 21 candidate
and the separately admitted stage 12 campaign are required before physical
work. The [replay instructions](bench_scenarios.md#offline-hil-replay) cover
the current host scope.

1. Confirm the intended port, controller firmware and actual host-to-motor path.
   Use one process and one bus owner. Before a flash or controller reset,
   apply the [three-drive interlock](prompts/ess_driver/COMMON.md#gates-and-live-work).
   Keep the host quiet during soaks and other long runs: no parallel builds or
   other heavy disk work. Single evidence writes have blocked for up to 8.5 s,
   most during parallel native builds
   ([soak host stall](reports/2026-12-14_soak_host_stall.md)). The harness now
   writes evidence on a background thread, but a busy host still delays the
   test process. `slow_writes` in the session summary and the soak's `host`
   snapshot show such interference.
2. Use the ordinary checked probe and relevant identity/configuration/state
   reads. Record target, serial tuple, word order, units/reference assumptions
   and the operation's actual command/stop prerequisites.
3. Select a bounded [named scenario](bench_scenarios.md) or
   [finite motion check](functional_bench.md), with new evidence paths and explicit
   stop/restoration commands. Preserve firmware, settings, raw traffic, timing,
   task/service gaps, errors and resource measurements. Wired bench runs use one
   run folder each, `build/bench/YYYY-MM-DD_wbNN_slug/`, whose scenario record
   is written before the port opens; switch a bench output only through the
   harness interlock (`bench_records.bench_on`).
4. If a test fails, retain the failure and deliberately reproduce the scenario
   with bounded diagnostics sufficient to distinguish causes. Never automatically
   replay an uncertain motor write. A later pass or relaxed timeout is not a fix.
5. Record confirmed stop, actual restored settings, owner/DE state, load/monitor/
   debug settings and port release. Preserve uncertainty when cleanup cannot be
   established. Independent physical observations remain separate from readback.
   Check each run folder with `python scripts/bench_records.py check FOLDER`:
   artifact integrity and session success are separate results; a run whose
   test passed but whose restoration failed is not a successful session.
6. Compare with the committed [restoration baseline](#restoration-baseline)
   (`baseline-compare`) and restore differences (`restore`); re-baseline only
   for an intended persistent change, a newly delivered route or an owner
   change to the fixture or drives. An unexplained difference is a deviation.
   A soak stopped by a desynchronized console skips its restoration and leaves
   the drives in the case's RAM I/O state; `restore` and an ordinary soak then
   refuse. Run `bench_soak_wired.py --recover --case-id smoke --cases 1` (one
   case whose BASE entry and ending restoration return the I/O words; the
   difference is recorded as a deviation), then `baseline-compare`.

The [board reference](reference/04_esp32_bench.md),
[Arduino guide](esp32_probe.md) and [native-IDF guide](esp_idf_probe.md) describe
configuration and flashing. Original CO2Control-node 1.3.0 firmware was backed
up before the first standalone image; its backup/restore evidence remains in
the [initial bench report](archive/reports/2026-10-03_e2_probe.md). Build-cache cleanup
must not delete firmware backups or bench evidence.

The former running ledger is preserved in
[historical bench notes](archive/reports/hardware_bench_history_2026-10-11.md).
Its repeated "current" snapshots and early NOT RUN statements describe their
own dates. Report navigation follows the archive locations; recorded outcomes,
failed attempts and raw evidence remain unchanged.
