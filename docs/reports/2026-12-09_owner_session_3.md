# Owner session 3 at the bench, 9 December 2026

Scope: owner-attended cases from the
[deferred table](../prompts/ess_wired_bench/README.md#deferred-to-owner-return)
on the existing wiring, with D19 in force and the owner doing the physical
steps (plug pulls, power cycles). Drives 1, 2 and 4 on COM13 (ESS23-RS20,
`0x4EEA`/`0x0029`), one shared supply. Images: S (`11b8ef3`, SHA-256
`A63E3E0B…081C`) until the 8E1 finding, then T (`ec30d01`, SHA-256
`797A4507…68BE`, the D20 fix). Work files:
`build/bench/2026-12-09_owner_session/` (not committed). The session stopped
part-way through C2 when the owner left; it continues at the next attended
session.

| Case | Prompt | Result |
| --- | --- | --- |
| P0 drive 2 plug pull | 17 | PASS (run `p0_r5`) |
| V-01 on drives 1 and 2 | 11 | PASS (run `v01_r4`) |
| C2 115200 8E1 | 17 | PASS on drives 1, 2 and 4 after the D20 fix (run `e1r`); FAIL on image S (every reply `EARLY_REPLY`) |
| C2 115200 8O1 | 17 | Staged and saved on 1, 2 and 4; the check waits for the next power cycle |
| C2 115200 8N2, route back to 8N1 | 17 | NOT RUN |
| D1, D2, S3 | 17 | NOT RUN; the DIP mapping is recorded below |
| 11 `0x0018` persistence | 11 | NOT RUN: it needs home 35 and the soft-limit pairs first |

## P0: drive 2 restarts alone

The supply is shared, so drive 2 restarts alone only when its 6-pin plug
(power and RS485) is pulled. A script probed drives 2, 1 and 4 every 1.5 s and
used `recover` after each no-response. Drive 2 went silent 0.1 s after the
pull and answered again 34.9 s later. Drives 1 and 4 answered all 46 probes
in that window. The controller did not restart. Drive 2's full table equalled
S1 afterwards.

Windows `p0` to `p0_r4` saw no silent drive: the owner was pulling a
different cable (drive 2's LED stayed on). `p0_r2` stopped at the evidence
limit after 4389 probes at a 0.2 s cycle; the cycle is now 1.5 s.

## V-01: power-up limit functions on drives 1 and 2

This was the first motion after a power cycle, with no I/O write since. X1
keeps its stored power-up function 2 (positive limit). Each drive got
`move-relative` +4000 steps at 60 rpm, and `relay2` held X1 for 3000 ms from
1 s into the move.

| Drive | Travel | Terminal |
| --- | --- | --- |
| 1 | 1600 | `ILLEGAL_VALUE`, detail 26 (`LIMIT_INPUT`), limit mask 6 observed |
| 2 | 1610 | same |

There was no limit flag, alarm or recovery, and the drive stopped while X1
was held. This answers V-01: the stored X1/X2 functions act after a power-up
without an I/O write. Before the case, the S1 tables of drives 2 and 4 passed.
Drive 1 reported `profile.*` unknown, an artefact of the console's profile
cache left by run `v01_r3` (see below). Drive 1's later tables passed.

Run `v01_r3` found a harness fault. The shared-output interlock computed its
declaration and input-agreement reads while drive 1's move held the profile,
and those reads were refused `busy`. The relay never switched on, and the
accepted move completed its full +4000 steps. Operation 12751 was released
afterwards. The session script now computes both before the move. The
interlock in `bench_records.py` still reads during a move when they are
missing; this is in the [backlog](../backlog.md).

## C2: 8E1 and the D20 fix

Staging 8E1 (format word `0x0015` = 2) used the communication session on each
drive: begin, confirm before, save, confirm before again, finish. The table
then read S1 plus the new word, and an interlocked controller reset came
between drives 2 and 4. The first run on drive 1 stopped in the harness:
`bench_probe.py` still expected a `0x0006/2` persistence snapshot window, but
image S reads state as `0x0006/7`. The harness was fixed in `bc4d372`, and the
open session continued from its save.

After the owner's power cycle, image S at host 115200 8E1 got no checked reply:
all 120 probes ended `EARLY_REPLY` with 0 bytes delivered. The retained
timings show that the drives did answer. The first reply byte started 420-580 µs
after TX end, inside the fixed 1750 µs t3.5 that the host required at 8E1.
The 35-bit first-reply gap of D17 was limited to 8N1.

Fix (D20, `ec30d01`): ESS at 115200 uses the 35-bit gap (304 µs) in every
reviewed format. At 38400 it stays for 8N1 only. A byte that starts earlier
still fails `EARLY_REPLY`. Native regression `testEss115200TurnaroundEveryFormat`
covers 8N2, 8E1 and 8O1 at 115200: a 460 µs reply succeeds and a 150 µs reply
fails. The Python harness timing mirror followed in `200a37e`. Quick
verification passed, and CI passed on both commits (runs 48359319920 and
48359606456).

Image T was flashed without the usual before-flash check, because image S
could not read the drives at 8E1. Since the power cycle, only FC03 probes had
been sent (120 frames, `0103…`), so no drive could be moving. The post-flash
check at 8E1 passed on all three drives: stopped, alarm-free, X0-X3 functions
1, 2, 3, 0.

The 8E1 check on image T (run `e1r`) passed. All 18 probes answered, with a
first-reply delay of 420/460/595 µs (min/median/max). The tables of drives 1,
2 and 4 equalled S1 plus format 2, and 3 s of idle bus showed no byte and no
RX error.

8O1 (`0x0015` = 3) was then staged on drives 1 and 2, followed by a controller
reset and then drive 4. The usual reset interlock reads at the boot tuple 8N1,
so `reset_fmt.py` checks at the drives' active format instead. Its steps are
full tables at 8E1, the before-flash check at 8E1, then the RTS reset. All
passed.

## Saves

| Save | Drive | Stored change | Run |
| --- | --- | --- | --- |
| 1 | 1 | format 8E1 | `e1a2` (resumed) |
| 2 | 2 | format 8E1 | `e1a2` |
| 3 | 4 | format 8E1 | `e1b` |
| 4 | 1 | format 8O1 | `o1a` |
| 5 | 2 | format 8O1 | `o1a` |
| 6 | 4 | format 8O1 | `o1b` |

Two saves per controller boot at most, with interlocked resets `r1` (8N1) and
`o1r` (8E1) between them. Each drive has two saves from this session.

## DIP switches

From the owner's photos of all three drives: SW1 (termination) OFF on every
drive; address switches SW2 = 1, SW3 = 2, SW4 = 4. Drive 1 has SW2 ON, drive 2
SW3 ON and drive 4 SW4 ON, which matches addresses 1, 2 and 4. No DIP switch
was changed.

## Ending state

Not the baseline. The controller runs image T. Drives 1, 2 and 4 are at
addresses 1, 2 and 4, active at 115200 8E1 with 8O1 stored. They are
stopped and alarm-free (the `o1r` check), the bench outputs are off and COM13
is closed. Any bench run before the route back must expect 8E1, or 8O1 after
a power cycle. The harness defaults to 8N1 and will not reach the drives.

The route back needs the owner:

1. Power-cycle the shared supply. Then run the 8O1 check:
   `c2.py check LABEL --format 8O1`.
2. Stage 8N2 from 8O1 on drives 1 and 2, run `reset_fmt.py`, then stage
   drive 4. Power-cycle, then check.
3. Stage 8N1 from 8N2 the same way. Power-cycle, then check.
4. D1 and D2 on drive 2 (DIP steps with the power off), S3 discovery, a final
   power cycle and `baseline-compare` 573/573.

Each format step adds one save per drive, and D1 and D2 add two on drive 2.
