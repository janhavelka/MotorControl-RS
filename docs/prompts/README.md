# Driver qualification prompts

Use the [standalone preparation prompt](prepare_ess_driver.md) in a
fresh lead chat to audit or revise the queue and prepare its handoff.
Keep that prompt out of the scheduled selection.

For AgentCore, use only `docs/prompts/ess_driver`. Follow the
[handoff](ess_driver/README.md#agentcore-handoff) and
[execution contract](ess_driver/COMMON.md#agentcore-work-and-review).
Check the [ESS status table](ess_driver/README.md#status) and its reports
before resuming. Both Lichuan families have separate physical qualification
procedures outside this queue.

| Drive | Start here | Scope |
| --- | --- | --- |
| ESS23-RS20 | [8 active assignments](ess_driver/README.md) · [execution contract](ess_driver/COMMON.md) | Start with [09](ess_driver/09_persistence.md), then [10](ess_driver/10_transport.md). Both are G1. The [archive](../archive/prompts/ess_driver/README.md) retains nine completed stages and blocked 04. Stage 12 remains last. |
| Lichuan LC57BK-R / RC | [Set](lichuan_lc57bk_rs485/README.md) · [12A first contact](lichuan_lc57bk_rs485/12a_first_contact.md) · [12B qualification](lichuan_lc57bk_rs485/12_qualification_and_release.md) | Software closeout recorded. Physical work awaits a matching fixture. |
| Lichuan TLO57R / TLC57R | [Set](lichuan_tl57_rs485/README.md) · [12 qualification](lichuan_tl57_rs485/12_qualification_and_release.md) | Software closeout recorded. Physical work awaits a matching fixture. |

Keep each profile's source evidence, execution contract and test results
separate. No Lichuan hardware test has run. The [shared Lichuan work](../archive/prompts/lichuan_shared/README.md)
and completed profile stages remain accessible through their indexes.

## Boundaries

The library expresses typed drive operations and checked outcomes. The
reference firmware and host tools make each procedure reproducible through
the ordinary API. FieldCore and MachineCore own production bus arbitration,
machine sequences, coordinated trajectories, interlocks, recovery decisions,
product storage and loaded qualification. See the [roadmap](../roadmap.md)
and [consumer handoff](../fieldcore_handoff.md).

## Earlier instructions

The [wired bench](../archive/prompts/ess_wired_bench/README.md),
[standalone](../archive/prompts/standalone/README.md) and
[multi-drive](../archive/prompts/ess_multi_drive/broadcast_status.md)
sets retain test definitions, vendor references, decisions and historical
results. Their open driver work is assigned in the new ESS index.
Do not dispatch the [old unattended queue](../archive/prompts/unattended_queue.md).
Use [reports](../reports/README.md) for dated evidence and the
[operation guides](../README.md#public-operations) for the current API.
