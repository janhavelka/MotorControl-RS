# Owner-attended bench session

Session prompt for the owner-deferred cases of wired bench 13, 15-19. The
owner is at the bench for physical steps only: power cycles, plug pulls and
yes/no answers. Paste the block below into a new Claude Code session in this
repository.

```text
Run the owner-attended bench session for MotorControl-RS. I am at the bench
for physical steps (power cycles, plug pulls, confirmations). Follow
AGENTS.md; this prompt adds the session plan.

Read first: AGENTS.md; docs/hardware_bench.md ("Latest recorded image and
settings"); docs/prompts/ess_wired_bench/COMMON.md (D19) and README.md
("Deferred to owner return"); docs/reports/2026-12-04_owner_session.md;
docs/reports/2026-12-05_post_save_silence.md; the prompt 17 owner-return run
plan in docs/reports/2026-11-19_wired_bench_17_communication_and_persistence.md;
docs/prompts/ess_wired_bench/16_alarms_and_failures.md. Use
build/bench/2026-12-04_owner_session/ and build/bench/2026-12-05_save_gap/ as
working examples of the save gate, JOG restart witness, save and interlocked
reset (they are not committed; copy what you need into a new dated folder).

Rules for this session
- D19 applies: saves, communication-setting writes and restart-only faults
  are allowed; I do the physical steps while I am present. When I say I am
  leaving, stop the cases that need my hands and continue the rest under D19.
- No logic analyzer, scope or meter. Record instrument-dependent items (supply
  data in R1/R3, electrical timing) as NOT RUN or unresolved; do not plan
  around instruments.
- No rewiring. DIP switch changes (D1, D2, K1) only if I approve them when
  asked; otherwise NOT RUN.
- All three drives share one supply: a power cycle restarts drives 1, 2 and 4
  together; the controller stays up. Ask once at the start whether I can pull
  a single drive's power connector; if not, single-drive power cases (P0 as
  written, 19 B1-B3) are NOT RUN.
- Ask for every physical step with AskUserQuestion and wait for my "done".
  Do not use timed watches to catch a power cycle. Prove each restart with
  the JOG witness: before the cycle set JOG 7 unsaved on every drive and read
  it back; after the cycle read 120 (the stored word) on every drive.
- Before every motion: stop and restoration prepared. Never replay an
  uncertain write. Restore what later cases depend on.
- Saves: the save gate (RAM table = expected stored table + the named
  changes), stated facts with the drive's backup token, then
  snapshot/begin/verify/finish. Two saves per controller boot; an interlocked
  reset (baseline-compare 573/573, before_flash_check PASS, RTS reset)
  restores the budget and clears a revoked start-speed relation. Image O
  holds the verification read for the post-save quiet time (2 s); the
  harness needs no extra wait. Count saves per drive.

Before I arrive (software, no owner step)
1. git fetch; confirm the Windows task AgentLoop-Claude-MotorControl-RS is
   Disabled and COM13 is free; check the running image against
   docs/hardware_bench.md; flash current main only if firmware changed since
   image O (before_flash_check first).
2. Build the missing runners, each with native/host tests, committed before
   bench use: 16 R1, R3, F4 (bench_alarms.py has them as `not-run` kinds);
   17 C1 and the C2 minimum set (bench_probe.communication_campaign exists;
   no case runner); 18 L1-L4 and U1 if bench_link.py still marks them
   deferred. F4 and 18 L1 are the same physical step (drive 4 RS485 plug
   pulled during a velocity run); run them together.
3. 13's 0x0050 = 1 check needs an experiment route because `arm segment ...
   absolute` is refused `pt_absolute_unresolved`. Decide the route (D4/D10
   rules) or leave it NOT RUN.
4. baseline-compare and before_flash_check; then tell me the order of the
   physical steps and the expected number of power cycles.

Session order (group cases so one power cycle serves several drives)
1. Persistence (17): P2's X3 = 5 (unsaved, revert); P4a, P4b (mosfet2 held
   across the cycle), P4c (relay2 held); P5 back to S1; inherited saves:
   10's 0x0019 = 1 and back, 11's 0x0017/0x0018, 13's 0x0050 if a route
   exists. Each stored change gets its route-back save.
2. Communication (17): C1 on drive 2 (baud 38400 without save, power cycle,
   probe at 115200 and 38400); C1 decides whether C2 saves. C2 minimum set:
   38400/8N1 and 115200/8E1, each with its route back to 115200/8N1. D1/D2
   only with DIP approval. S3 discovery at the end.
3. Failures (16): R1 (HW-01 sequence up to 20 times on drive 4; stop at the
   first reproduction; a reproduction needs a power cycle before more
   motion), R3 (Q04 move at most 3 times plus the 500/500 control), F4
   (velocity run, I pull drive 4's RS485 plug, explicit stop fast 4, I
   reconnect, then step 5 of prompt 16).
4. If time remains: 18 L2-L4, U1; 15 T12 (encoder resolution change, I
   supervise); 19 B1-B5/K1 only if single-drive power and DIP approval exist.
   12 (hard stop) and 13 W0b (free input terminal) need fixture changes:
   NOT RUN.

Close
- Restore every changed field; stored images back to S1; one final power
  cycle with the JOG witness; baseline-compare 573/573 and stored images
  equal S1.
- Report docs/reports/<date>_owner_session_2.md (results per case, NOT RUN
  with reasons, saves per drive, power cycles, ending state); update the
  deferred table, backlog, roadmap if affected, hardware_bench.md and the
  reports index. Commit and push each completed chunk; CI on the final commit
  if firmware or harness behavior changed.
```

The deferred table in [README.md](README.md#deferred-to-owner-return) stays
the checklist; this prompt only orders it for one attended session.
