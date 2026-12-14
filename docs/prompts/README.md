# Implementation prompts

Status reviewed 10 December 2026. Each set README owns its stage status and
entry gates. Run active instructions only; finished and superseded prompts are
in the [archive](../archive/README.md).

| Set | Current state | Remaining work |
| --- | --- | --- |
| [ESS wired bench](ess_wired_bench/README.md) | Prompts 01-21 have run; several hold open cases (status in its README). 21 complete on 10 December | Open cases, owner decisions and the deferred-to-owner table. It owns the hardware work of the superseded standalone and multi-drive stages. |
| [Standalone ESS](standalone/README.md) | 01-05, 13-18 and 19 complete (19 released 1.1.0, [report](../reports/2026-12-11_release_1.1.0.md)); 06, 07, 10 and 11 superseded; fourteen archived. 09 and 12 PARTIAL, 08 BLOCKED on a shaft instrument ([closeout](../reports/2026-12-10_standalone_closeout.md)) | 09 (F9/E5 and adapter items need no analyzer); 08 and 12's S2 work wait for hardware |
| [ESS multi-drive](ess_multi_drive/README.md) | 01, 02, 04, 08 and 09 complete; 05 and 06 superseded; all [archived](../archive/prompts/ess_multi_drive/README.md) | Broadcast only: 07 waits for its trial route; 03 is NOT APPLICABLE while broadcast is NO-GO |
| [Lichuan shared integration](../archive/prompts/lichuan_shared/README.md) | Both stages complete; archived | None |
| [Lichuan LC57BK-R / RC](lichuan_lc57bk_rs485/README.md) | 01-11 SOFTWARE COMPLETE; archived. 12B software closeout done 14 December 2026 | 12A first contact and the 12B physical items need a Lichuan fixture; NOT RUN |
| [Lichuan TLO57R / TLC57R](lichuan_tl57_rs485/README.md) | 01-11 SOFTWARE COMPLETE; archived (CI for 11 pending). 12 software closeout done 14 December 2026 | 12 physical items need a TL57 fixture; NOT RUN |

## Working rules

Run one bounded stage at a time on the existing branch, with the set's
execution contract. Each stage ends with a cleanup pass: CHANGELOG, READMEs and
guides, Doxygen on changed public API, no dead code or stale comments in
touched files. Important review findings are fixed; minor ones go to the
[backlog](../backlog.md). The lead commits, pushes and verifies CI on the exact
commit when the change needs it, and fixes a confirmed failure before
advancing. Archive a stage only when its bounded work is complete or another
set has taken it over with a recorded disposition.

Delivered ESS behavior belongs in the [operation guides](../README.md#public-operations).
Use the [backlog](../backlog.md), [roadmap](../roadmap.md) and
[documentation index](../README.md) alongside the active sets. The roadmap's
[delivery blocks](../roadmap.md#next-delivery-blocks) map every active prompt
to a block.

RodTester integration already exists in FieldCore-node. Its selected board/
backend and product qualification remain consumer work; see the
[current handoff](../fieldcore_handoff.md).

## Unattended plan, 20 November to about 6 December 2026

Record only. While the owner was away, an hourly Claude Code loop ran the
[unattended queue](unattended_queue.md) in four periods: A wired bench 13-20,
B standalone and multi-drive, C Lichuan shared and LC57BK 01-11, D TL57.
Bench work followed the absence rules (D15) in the
[wired bench contract](ess_wired_bench/COMMON.md#owner-absence-20-november-to-about-6-december-2026).
Each period was to end with a complexity review; period A's ran, and the
reviews for B, C and D are still Pending queue rows. The
loop has been disabled since 2 December 2026. The queue records the state of
each row.

Completed [maintainability](../archive/prompts/maintainability/README.md) and
[ESS delivery](../archive/prompts/ess_release/README.md) sequences are also
archived. Do not dispatch archived prompts again.
