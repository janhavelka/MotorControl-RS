# Lichuan LC57BK-R / RC RS485 profile promptset

**Stages 01–11, including 02b and 09a–09d, are SOFTWARE COMPLETE and archived.**
The [handoffs](progress.md) record the delivered subsets and their verification.
The 12B software closeout is done
([report](../../reports/2026-12-14_lc57bk_12b_software_closeout.md)). Stage 12A
and the physical part of 12B remain open. Physical qualification is NOT RUN; no
LC57BK hardware has been tested and no Lichuan fixture exists on the bench.

Use 12A and 12B as case specifications for the [RS campaign](../ess_driver/12_qualification.md#other-profiles).
Finish software changes, automation and verification in [19–21](../ess_driver/README.md#where-to-start).
The LC57BK branch requires its own fixture, approval and evidence.

The profile is an independent concrete profile inside **MotorControl-RS**. It
preserves ESS behavior and the framework-independent core. It shares the
application seam ([shared prerequisites](../../archive/prompts/lichuan_shared/README.md))
with the [TL57 profile](../lichuan_tl57_rs485/README.md). Start from the
[engineering evidence review](../../reference/13_lichuan_lc57bk_rs485.md),
[original manuals](../../vendor/lichuan_lc57bk_rs485/README.md) and the
[execution contract](execution_contract.md). They are required context for 12A
and 12B.

Scope: LC57BK-R and LC57BK-RC with suffixes 56N100, 82N220, 102N300 and 112N350.
The listing's selected closed-loop 3.0 Nm option suggests **LC57BK-RC-102N300**
as the initial target; the exact unit/firmware remains unconfirmed. Keep open-loop
variants in the capability matrix, without pretending they have encoder feedback.
The current website's 82N230 is an unresolved additional designation, not an alias.
P/PC pulse variants, TL/CL/OL families, other manufacturers and CANopen are excluded.

| Stage | Deliverable | State |
| --- | --- | --- |
| 01 | [Resolve evidence and define coverage](../../archive/prompts/lichuan_lc57bk_rs485/01_evidence_and_coverage.md) | Archived, software complete |
| 02 | [Independent Lichuan codecs](../../archive/prompts/lichuan_lc57bk_rs485/02_codec.md) | Archived, software complete |
| 02b | [Profile registration and console family](../../archive/prompts/lichuan_lc57bk_rs485/02b_profile_integration.md) | Archived, software complete |
| 03 | [Typed reads and capabilities](../../archive/prompts/lichuan_lc57bk_rs485/03_reads_and_discovery.md) | Archived, software complete |
| 04 | [Explicit actions and stop sequences](../../archive/prompts/lichuan_lc57bk_rs485/04_actions_and_stop.md) | Archived, software complete |
| 05 | [Units and finite position operations](../../archive/prompts/lichuan_lc57bk_rs485/05_finite_position.md) | Archived, software complete |
| 06 | [Jog, velocity and pause semantics](../../archive/prompts/lichuan_lc57bk_rs485/06_velocity_and_pause.md) | Archived, software complete; resume deliberately unsupported |
| 07 | [Native stored segments and shared settings context](../../archive/prompts/lichuan_lc57bk_rs485/07_segments.md) | Archived, software complete; automatic path unimplemented |
| 08 | [Homing and coordinate changes](../../archive/prompts/lichuan_lc57bk_rs485/08_homing.md) | Archived, software complete |
| 09a..09d | [Motor/current, tuning, I/O, protection/timing](../../archive/prompts/lichuan_lc57bk_rs485/09_io_and_settings.md) | Archived, software complete |
| 10 | [Communication and persistence](../../archive/prompts/lichuan_lc57bk_rs485/10_commissioning_and_persistence.md) | Archived, software complete for the scoped subset |
| 11 | [Shared console and mixed-profile ownership](../../archive/prompts/lichuan_lc57bk_rs485/11_console_and_integration.md) | Archived, software complete |
| 12A | [First-contact questions](12a_first_contact.md) | Open: needs a Lichuan fixture |
| 12B | [Physical qualification and release reconciliation](12_qualification_and_release.md) | Software closeout done 14 December 2026; physical items open, need a fixture |

The [independent review of stages 01–11](progress.md#independent-audit-of-stages-01-through-11)
records software findings. Track implementation, native verification
and physical qualification separately.
Every unimplemented native feature stays in the coverage denominator.

## Reference data

- Two original exact-family manuals, 27 PDF pages total, plus a preserved
  manufacturer product page and [SHA-256/source manifest](../../reference/lichuan_lc57bk_rs485_sources.json).
- [127 parameter rows](../../reference/lichuan_lc57bk_rs485_registers.json),
  [21 audited example frames](../../reference/lichuan_lc57bk_rs485_vectors.json),
  and [eight listing variants](../../reference/lichuan_lc57bk_rs485_models.json).
- English engineering interpretation with **LC-D01..LC-D19** discrepancies,
  including the conflicting status address, PA-label drift, encoder resolution,
  signed positions, malformed exception example and unknown transport timing.
- [Offline reference verification](../../../scripts/prepare_lichuan_references.py).

The register ledger generates the access table and register catalogue. It does
not prove that a listed unit ships the documented revision. Do not reuse ESS's
register whitelist, negative-encoding qualification, probe register, limits or
bench settings.

## Verification

Quick and full verification check the preserved sources offline. CTest validates
the [operation ledger](../../reference/lichuan_lc57bk_rs485_operations.json),
compares the generated access table and register catalogue, and exercises the
checked codecs against the published frames.
Run `python scripts/check_lc57_operations.py` and
`python scripts/generate_lc57_registers.py --check` for the focused policy checks.
