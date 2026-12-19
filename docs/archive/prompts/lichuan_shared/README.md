# Shared Lichuan prerequisites

Archived 8 December 2026. Both stages are complete: LC57BK stage 02b landed
the shared route and TL57 stage 02b extended it. Do not dispatch these prompts
again. The [LC57BK](../../../prompts/lichuan_lc57bk_rs485/README.md) and
[TL57](../../../prompts/lichuan_tl57_rs485/README.md) sets retain separate
register policy, units, sequences and qualification.

| Work | Delivered scope | Completion evidence |
| --- | --- | --- |
| [01 Existing code and tooling](01_existing_code_and_tooling.md) | Reference checks and ESS prerequisite review complete. Each family owns its later codec, motion and integration checks. | [Implementation and host test record](../../../reports/2026-12-01_lichuan_shared_prerequisite.md) |
| [02 Profile integration contract](02_profile_integration_contract.md) | [LC57BK stage 02b](../../../prompts/lichuan_lc57bk_rs485/progress.md#stage-02b-handoff) implemented the first route. [TL57 stage 02b](../../../prompts/lichuan_tl57_rs485/progress.md#stage-02b-handoff) extended it. | Real owner-backed probe, API/CLI parity, cross-profile admission and retained-result tests on both firmware platforms. |
