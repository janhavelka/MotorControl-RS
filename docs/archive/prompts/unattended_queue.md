# Unattended queue

> Archived. Use [ESS driver completion](../../prompts/ess_driver/README.md) for current work.

The hourly loop has been disabled since 2 December 2026. This queue is the
record of the unattended plan; the set READMEs own current status. On
8 December 2026 the rows below were reconciled with the prompt audit: finished
and superseded prompts are archived, and the then-open rows describe that historical
queue. They do not determine the current assignments. The LC57BK 12B and TL57 12 software closeouts ran without a
fixture on 14 December 2026 and have no row here.

The queue drove the hourly Claude Code loop while the owner was away (see the
[unattended plan](https://github.com/janhavelka/MotorControl-RS/blob/535bce57148d29c52d7001e557a4e11746159ff2/docs/prompts/README.md#unattended-plan-20-november-to-about-6-december-2026)).
Each row is one queue prompt. The loop works on the number named first under
"Next work" in its handoff in one continuous session per queue prompt, which
may span several runs (owner, 2026-11-30), through stages (a-d), and marks a row COMPLETE
only after stage (d): its unattended scope is done, checked, reported and
committed. Steps that need the owner, an instrument or hardware that is not on
the bench stay NOT RUN in the prompt's own report and are listed in the
[wired bench deferred table](ess_wired_bench/README.md#deferred-to-owner-return);
they do not block COMPLETE here. The promptset's own status may stay Partial.

Bench work follows [AGENTS.md](../../../AGENTS.md) and the owner-absence rules (D15)
in the [wired bench contract](ess_wired_bench/COMMON.md#owner-absence-20-november-to-about-6-december-2026).
Lichuan work is software only: no Lichuan drive is on the bench, so LC57BK 12a
and 12 and TL57 12 are not in this queue.

A complexity review (rows 3, 20, 34 and 47) has the same four stages: (a)
independent read-only review of the period's code for simplification,
readability and maintainability with unchanged behavior, and a short list of
agreed changes; (b) the changes in small tested blocks; (c) an independent
review of the diff; (d) native tests, both firmware builds, a short bench
regression where firmware changed, and the report.

States: Pending, In progress, COMPLETE, SUPERSEDED, Blocked.

| Queue prompt | Period | Notes | State |
| --- | --- | --- | --- |
| [1 Wired bench 19: remaining multi-drive and discovery work](ess_wired_bench/19_multi_drive_remaining.md) | A | Done 2026-11-24 (44e7f4f, audit fixes 9b34e00, regression on image B); G3 cause open, broadcast cases deferred | COMPLETE |
| [2 Wired bench 20: soak, regression and closeout](ess_wired_bench/20_soak_regression_closeout.md) | A | Done 2026-11-26: K1 8.53 h on image H, review fixes in final image I; owner-deferred cases open | COMPLETE |
| [3 Period A complexity review](https://github.com/janhavelka/MotorControl-RS/blob/535bce57148d29c52d7001e557a4e11746159ff2/docs/prompts/README.md#unattended-plan-20-november-to-about-6-december-2026) | A | Done 2026-11-28: arm preflight reuse, shared arm checks, dispatch split (frame 2,464 to 160 B), selected-address helper; image J regression PASS; audit aud-20261128-015055-4fa37e, no fix round | COMPLETE |
| [4 Standalone 03: position replacement evidence](standalone/03_position_interrupt.md) | B | Done 2026-11-29: `original_stopped` refusal (RUNNING clear after the start ACK), image K anomaly fixed, image L I3 rerun PASS (drive-reported); staging isolation NOT RUN, ACK-only kept; audit aud-20261129-065614-d68c46 fixed; standalone row 03 stays PARTIAL; archived 2026-12-08 | COMPLETE |
| [5 Standalone 04: paired-value encodings](standalone/04_paired_values.md) | B | Done 2026-11-30: per-pair disposition of 20 writable pairs, pair-reply failure tests, order 1 refused before TX for typed moves and home offset; audit aud-20261130-114100-a54ed7 fixed; no bench (D15); standalone row 04 stays PARTIAL; archived 2026-12-08 | COMPLETE |
| [6 Standalone 05: homing semantics](standalone/05_homing.md) | B | Done 2026-12-01: method 18 experiment (wired bench 12 H11) supported the positive limit; method 18 implemented and run through the ordinary route; N06 switch offsets settled; audit aud-20261201-142154-ed27fc fixed; CI 46668423919 green on 69dca29; standalone row 05 stays PARTIAL (collision methods, Q07); archived 2026-12-08 | COMPLETE |
| [7 Standalone 06: stored records, I/O and tuning](standalone/06_io_and_tuning.md) | B | Superseded by wired bench 05, 06, 13 and 15; archived 2026-12-08 | SUPERSEDED |
| [8 Standalone 07: reset-like and stop failures](standalone/07_drive_failures.md) | B | Superseded by wired bench 16; archived 2026-12-08 | SUPERSEDED |
| [9 Standalone 08: shaft and mechanism measurement](standalone/08_motion_measurement.md) | B | Disposition 2026-12-10 (`0eafc67`): blocked on an independent shaft instrument and a mechanism, no code change; standalone row 08 BLOCKED | Blocked |
| [10 Standalone 09: electrical timing and frame shapes](standalone/09_transport_timing.md) | B | 2026-12-10: FC03 exception route on image V (`c7699d0`, report `58c9046`); F9/E5 and adapter items remain without an analyzer; electrical claims need one; standalone row 09 PARTIAL | In progress |
| [11 Standalone 10: wire faults and restart durability](standalone/10_faults_and_persistence.md) | B | Superseded by wired bench 17 and 18 (owner sessions 4, 5 and 7 December); archived 2026-12-08 | SUPERSEDED |
| [12 Standalone 11: USB saturation and overnight work](standalone/11_usb_and_overnight.md) | B | Superseded by wired bench 18 and 20 (K1 8.53 h); archived 2026-12-08 | SUPERSEDED |
| [13 Standalone 12: platforms and bootloader reads](standalone/12_platforms.md) | B | 2026-12-10: Q15 flash read not reproduced (`3b5e893`); Q14 needs ESP32-S2 hardware, NOT RUN; standalone row 12 PARTIAL | Blocked |
| [14 Standalone 14: delivered-software bench regression](standalone/14_bench_regression.md) | B | Complete through the 2 and 16 November route matrices and wired bench 01 and 20; archived 2026-12-08 | COMPLETE |
| [15 Standalone 17: application cleanup](standalone/17_application_cleanup.md) | B | Done 2026-12-10: blocks 1-6, 168/168 native suites, image Q regression PASS 573/573; R-13 diagnostics and skipped cleanups are backlog rows; archived 2026-12-10 | COMPLETE |
| [16 Multi-drive 05: input-triggered start](ess_multi_drive/05_input_triggered_start.md) | B | Superseded: delivered and bench-tested by wired bench 08, 09, 13 and 14; archived 2026-12-08 | SUPERSEDED |
| [17 Multi-drive 06: shared-bus qualification and closeout](ess_multi_drive/06_two_drive_qualification.md) | B | Superseded: every case has a wired bench 19 disposition; archived 2026-12-08 | SUPERSEDED |
| [18 Multi-drive 07: ignored broadcast starts and stops](ess_multi_drive/07_broadcast_misses.md) | B | Needs drives powered one at a time: deferred | Pending |
| [19 Standalone 13: coverage and release-scope closeout](standalone/13_closeout.md) | B | Done 2026-12-10: [closeout report](../../reports/2026-12-10_standalone_closeout.md) | COMPLETE |
| [20 Period B complexity review](https://github.com/janhavelka/MotorControl-RS/blob/535bce57148d29c52d7001e557a4e11746159ff2/docs/prompts/README.md#unattended-plan-20-november-to-about-6-december-2026) | B | Done 2026-12-11 with C and D: [report](../../reports/2026-12-11_period_bcd_complexity_review.md); R-13 waits for an owner decision | COMPLETE |
| [21 Lichuan shared 01: existing code and tooling](lichuan_shared/01_existing_code_and_tooling.md) | C | Done 2026-12-01. Both offline bundles and ESS prerequisite regressions passed. Family codec and 02b gates are in the [handoff](../../reports/2026-12-01_lichuan_shared_prerequisite.md). Archived 2026-12-08. | COMPLETE |
| [22 LC57BK 01: source policy and native coverage](lichuan_lc57bk_rs485/01_evidence_and_coverage.md) | C | [Reviewed access policy and stage 02 handoff](../../prompts/lichuan_lc57bk_rs485/progress.md). Hardware NOT RUN. Archived 2026-12-08. | COMPLETE |
| [23 LC57BK 02: checked codecs](lichuan_lc57bk_rs485/02_codec.md) | C | [Codec and package verification](../../prompts/lichuan_lc57bk_rs485/progress.md#stage-02-handoff). Hardware NOT RUN. Archived 2026-12-08. | COMPLETE |
| [24 Lichuan shared 02 with LC57BK 02b: profile integration](lichuan_shared/02_profile_integration_contract.md) | C | [Owner-backed probe, integration checks and memory measurements](../../prompts/lichuan_lc57bk_rs485/progress.md#stage-02b-handoff). LC hardware NOT RUN. Archived 2026-12-08. | COMPLETE |
| [25 LC57BK 03: typed reads and discovery](lichuan_lc57bk_rs485/03_reads_and_discovery.md) | C | [Typed reads and fixture-bound declarations](../../prompts/lichuan_lc57bk_rs485/progress.md#stage-03-handoff). Hardware NOT RUN. Archived 2026-12-08. | COMPLETE |
| [26 LC57BK 04: actions and stop](lichuan_lc57bk_rs485/04_actions_and_stop.md) | C | [Acknowledged actions and priority stop](../../prompts/lichuan_lc57bk_rs485/progress.md#stage-04-handoff). Hardware NOT RUN. Archived 2026-12-08. | COMPLETE |
| [27 LC57BK 05: finite positioning](lichuan_lc57bk_rs485/05_finite_position.md) | C | [Single-segment moves and qualified target evidence](../../prompts/lichuan_lc57bk_rs485/progress.md#stage-05-handoff). Hardware NOT RUN. Archived 2026-12-08. | COMPLETE |
| [28 LC57BK 06: jog, velocity and pause](lichuan_lc57bk_rs485/06_velocity_and_pause.md) | C | [Bounded JOG and explicit pause](../../prompts/lichuan_lc57bk_rs485/progress.md#stage-06-handoff). Hardware NOT RUN. Archived 2026-12-08. | COMPLETE |
| [29 LC57BK 07: segments](lichuan_lc57bk_rs485/07_segments.md) | C | Done 2026-12-02: [stage 07 handoff](../../prompts/lichuan_lc57bk_rs485/progress.md#stage-07-handoff). Hardware NOT RUN. Archived 2026-12-08 | COMPLETE |
| [30 LC57BK 08: homing](lichuan_lc57bk_rs485/08_homing.md) | C | Done 2026-12-02: [stage 08 handoff](../../prompts/lichuan_lc57bk_rs485/progress.md#stage-08-handoff). Hardware NOT RUN. Archived 2026-12-08 | COMPLETE |
| [31 LC57BK 09: I/O and settings](lichuan_lc57bk_rs485/09_io_and_settings.md) | C | Done 2026-12-02: [stage 09 handoff](../../prompts/lichuan_lc57bk_rs485/progress.md#stage-09a-handoff). Hardware NOT RUN. Archived 2026-12-08 | COMPLETE |
| [32 LC57BK 10: communication and persistence](lichuan_lc57bk_rs485/10_commissioning_and_persistence.md) | C | Done 2026-12-02: [stage 10 handoff](../../prompts/lichuan_lc57bk_rs485/progress.md#stage-10-handoff). Hardware NOT RUN. Archived 2026-12-08 | COMPLETE |
| [33 LC57BK 11: console and integration](lichuan_lc57bk_rs485/11_console_and_integration.md) | C | Done 2026-12-02: [stage 11 handoff](../../prompts/lichuan_lc57bk_rs485/progress.md#stage-11-handoff). Hardware NOT RUN. Archived 2026-12-08 | COMPLETE |
| [34 Period C complexity review](https://github.com/janhavelka/MotorControl-RS/blob/535bce57148d29c52d7001e557a4e11746159ff2/docs/prompts/README.md#unattended-plan-20-november-to-about-6-december-2026) | C | Done 2026-12-11 with B and D: [report](../../reports/2026-12-11_period_bcd_complexity_review.md) | COMPLETE |
| [35 TL57 01: evidence and implementation policy](lichuan_tl57_rs485/01_evidence_and_coverage.md) | D | Done: [stage 01 handoff](../../prompts/lichuan_tl57_rs485/progress.md#stage-01-handoff). Hardware NOT RUN. Archived 2026-12-08 | COMPLETE |
| [36 TL57 02: checked codecs](lichuan_tl57_rs485/02_codec.md) | D | Done: [stage 02 handoff](../../prompts/lichuan_tl57_rs485/progress.md#stage-02-handoff). Hardware NOT RUN. Archived 2026-12-08 | COMPLETE |
| [37 TL57 02b: profile integration](lichuan_tl57_rs485/02b_profile_integration.md) | D | Done: [stage 02b handoff](../../prompts/lichuan_tl57_rs485/progress.md#stage-02b-handoff). Hardware NOT RUN. Archived 2026-12-08 | COMPLETE |
| [38 TL57 03: observations and probes](lichuan_tl57_rs485/03_reads_and_discovery.md) | D | Done: [stage 03 handoff](../../prompts/lichuan_tl57_rs485/progress.md#stage-03-handoff). Hardware NOT RUN. Archived 2026-12-08 | COMPLETE |
| [39 TL57 04: actions and stop](lichuan_tl57_rs485/04_actions_and_stop.md) | D | Done: [stage 04 handoff](../../prompts/lichuan_tl57_rs485/progress.md#stage-04-handoff). Hardware NOT RUN. Archived 2026-12-08 | COMPLETE |
| [40 TL57 05: finite position moves](lichuan_tl57_rs485/05_finite_position.md) | D | Done: [stage 05 handoff](../../prompts/lichuan_tl57_rs485/progress.md#stage-05-handoff). Hardware NOT RUN. Archived 2026-12-08 | COMPLETE |
| [41 TL57 06: JOG and velocity](lichuan_tl57_rs485/06_jog_and_velocity.md) | D | Done: [stage 06 handoff](../../prompts/lichuan_tl57_rs485/progress.md#stage-06-handoff). Hardware NOT RUN. Archived 2026-12-08 | COMPLETE |
| [42 TL57 07: stored paths](lichuan_tl57_rs485/07_segments.md) | D | Done: [stage 07 handoff](../../prompts/lichuan_tl57_rs485/progress.md#stage-07-handoff). Hardware NOT RUN. Archived 2026-12-14 | COMPLETE |
| [43 TL57 08: homing and soft limits](lichuan_tl57_rs485/08_homing_and_limits.md) | D | Software done: [stage 08 handoff](../../prompts/lichuan_tl57_rs485/progress.md#stage-08-handoff). Hardware NOT RUN (method 35 zeroing, switched homing, soft-limit effect, restart persistence and `0x0024` scope open). Archived 2026-12-14 | Software done |
| [44 TL57 09: I/O and settings](lichuan_tl57_rs485/09_io_and_settings.md) | D | Software done: [stage 09 handoff](../../prompts/lichuan_tl57_rs485/progress.md#stage-09-handoff). Hardware NOT RUN (input functions and polarity with real wiring, filter timing, outputs and loads, forced outputs, direction and subdivision activation, factory words). Commit `cf6d74f`, CI 49366334002 PASS. Archived 2026-12-14 | Software done |
| [45 TL57 10: commissioning and persistence](lichuan_tl57_rs485/10_commissioning_and_persistence.md) | D | Software done: [stage 10 handoff](../../prompts/lichuan_tl57_rs485/progress.md#stage-10-handoff). Hardware NOT RUN (serial activation timing and acknowledging route, restart need, save durability, saved set and duration; factory restore refused). Commit `5a9a794`, CI 49379531677 PASS. Archived 2026-12-14 | Software done |
| [46 TL57 11: console and integration](lichuan_tl57_rs485/11_console_and_integration.md) | D | Software done: [stage 11 handoff](../../prompts/lichuan_tl57_rs485/progress.md#stage-11-handoff). Bounded TL57 scan and `manufacturer lichuan` refused as ambiguous. Hardware NOT RUN (scan replies, timing and tuple restoration on a real drive). Commit `9cc1c77`, CI 49389003821 PASS. Archived 2026-12-14 | Software done |
| [47 Period D complexity review](https://github.com/janhavelka/MotorControl-RS/blob/535bce57148d29c52d7001e557a4e11746159ff2/docs/prompts/README.md#unattended-plan-20-november-to-about-6-december-2026) | D | Done 2026-12-11 with B and C for TL57 stages 01-06: [report](../../reports/2026-12-11_period_bcd_complexity_review.md) | COMPLETE |
