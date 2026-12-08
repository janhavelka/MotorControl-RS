# Shared Lichuan prerequisites

The [LC57BK](../lichuan_lc57bk_rs485/README.md) and
[TL57](../lichuan_tl57_rs485/README.md) sets retain separate register policy,
units, sequences and qualification. Either family may be implemented first.
Their application integration and verification changes have one owner on the
existing branch; the second family extends the landed work.

The 15 November 2026 review applied the independent audits to the current
prompts and research evidence. It did not implement either profile or perform
hardware tests. Finding dispositions are in the
[LC57BK review](../lichuan_lc57bk_rs485/audit_application.md),
[TL57 review](../lichuan_tl57_rs485/audit_application.md) and
[shared review](audit_application.md). The original audit files
remain dated evidence, including findings superseded by later source changes.

| Work | When to execute | Completion evidence |
| --- | --- | --- |
| [01 Existing code and tooling](01_existing_code_and_tooling.md) | Reference checks and ESS prerequisite review complete. Each family owns its later codec, motion and integration checks. | [Implementation and host test record](../../reports/2026-12-01_lichuan_shared_prerequisite.md) |
| [02 Profile integration contract](02_profile_integration_contract.md) | [LC57BK stage 02b](../lichuan_lc57bk_rs485/progress.md#stage-02b-handoff) implemented the first route. TL57 can extend it. | Real owner-backed probe, API/CLI parity, cross-profile admission and retained-result tests on both firmware platforms. |

Use the reviewed ESS mechanics when the corresponding family work begins.
Standalone and multi-drive stages retain ownership of their remaining changes.
FieldCore remains a read-only integration reference.

For each block, inspect current source and workflows, retain unrelated changes,
run relevant local checks, and commit/push only owned work. Follow
[AGENTS.md](../../../AGENTS.md) and [verification policy](../../verification.md).
No Lichuan fixture is established by the ESS bench authorization. Record
unperformed hardware checks and preserve all original vendor snapshots.
