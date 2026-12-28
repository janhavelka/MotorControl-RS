# Lichuan TLO57R / TLC57R RS485 promptset

**Software closeout is complete. Physical qualification remains open.**
Stages 01–11 are archived. The [stage handoffs](progress.md) record the
verified commits and CI runs. The [stage 12 software review](../../reports/2026-12-14_tl57_12_software_closeout.md)
counts 37 implemented, 6 unresolved and 7 unsupported operations. No TL57
fixture has been identified. Hardware testing has not started.

Use 12 items 3–6 as case specifications for the [RS campaign](../ess_driver/12_qualification.md#other-profiles).
Finish software changes, automation and verification in [19–21](../ess_driver/README.md#where-to-start).
The TL57 branch requires its own fixture, approval and evidence.

The TL57-R profile covers TLO57R-36V-1/-2/-3 and TLC57R-36V-1/-2/-3 from
the requested [listing](https://www.aliexpress.com/item/1005008320426474.html).
The screenshot selects RS485 and 1 Nm. Loop type, nameplate and firmware
remain unconfirmed. Pulse, CANopen, EtherCAT and other frame sizes are excluded.

TL57-R has its own control and status registers, signed high-word-first
targets, auxiliary actions and externally triggered paths. It shares the
probe and owner route with [LC57BK](../lichuan_lc57bk_rs485/README.md).
See the [shared prerequisites](../../archive/prompts/lichuan_shared/README.md).

For stage 12, use the [execution contract](execution_contract.md),
[engineering review](../../reference/14_lichuan_tl57_rs485.md) and
[handoffs](progress.md) on the existing branch.

| Stage | Deliverable | Dependency / principal gate |
| --- | --- | --- |
| 01 | [Evidence and coverage policy](../../archive/prompts/lichuan_tl57_rs485/01_evidence_and_coverage.md) | Original PDFs and TL-D01..15 reviewed |
| 02 | [Checked TL57 codecs](../../archive/prompts/lichuan_tl57_rs485/02_codec.md) | 01 reviewed windows/types; preserve malformed examples |
| 02b | [Profile and console integration](../../archive/prompts/lichuan_tl57_rs485/02b_profile_integration.md) | 02 and applicable shared integration/tooling blocks; real minimal probe before further APIs |
| 03 | [Typed reads and discovery](../../archive/prompts/lichuan_tl57_rs485/03_reads_and_discovery.md) | 02b; version labels and feedback interpretation explicit |
| 04 | [Actions and stopping](../../archive/prompts/lichuan_tl57_rs485/04_actions_and_stop.md) | 03; stop/enable/fault distinctions |
| 05 | [Finite signed positioning](../../archive/prompts/lichuan_tl57_rs485/05_finite_position.md) | 04; reference/scale and fresh completion evidence |
| 06 | [JOG and velocity contract](../../archive/prompts/lichuan_tl57_rs485/06_jog_and_velocity.md) | 04; native JOG bit, stop semantics and service policy |
| 07 | [Stored position/speed paths](../../archive/prompts/lichuan_tl57_rs485/07_segments.md) | 02b/03; shared settings context, 16 slots and explicit trigger restrictions |
| 08 | [Homing and limits](../../archive/prompts/lichuan_tl57_rs485/08_homing_and_limits.md) | 04/05/07; method-specific prerequisites and origin effects. Software complete; hardware NOT RUN |
| 09 | [I/O and native settings](../../archive/prompts/lichuan_tl57_rs485/09_io_and_settings.md) | 03/07; reviewed exact values; unresolved tuning stays guarded. Software complete; hardware NOT RUN |
| 10 | [Communication and persistence](../../archive/prompts/lichuan_tl57_rs485/10_commissioning_and_persistence.md) | 03/04/07/09; backup/activation/uncertainty; restart qualification separate. Software complete; hardware NOT RUN |
| 11 | [Shared console and profile integration](../../archive/prompts/lichuan_tl57_rs485/11_console_and_integration.md) | Landed supported stages; same API on Arduino/IDF. Software complete; hardware NOT RUN |
| 12 | [Qualification and release scope](12_qualification_and_release.md) | Exact fixture/firmware and all retained implementation evidence. Software closeout done 14 December 2026; physical items open, need a TL57 fixture |

## Reference data

- [Three original PDFs and product snapshot](../../vendor/lichuan_tl57_rs485/README.md): 56 PDF pages with SHA-256 provenance.
- [203-word register transcription](../../reference/lichuan_tl57_rs485_registers.json), including all 16 position/speed slots and undocumented gaps.
- [53 published-frame checks](../../reference/lichuan_tl57_rs485_vectors.json): three bad CRCs retained; two also malformed.
- [Six-model matrix](../../reference/lichuan_tl57_rs485_models.json) and [15 evidence issues](../../reference/14_lichuan_tl57_rs485.md).

Reference checks:

```sh
python scripts/prepare_lichuan_tl57_references.py --check
python scripts/prepare_lichuan_references.py --check
python scripts/check_repository.py
```

These verify source/data integrity and repository documentation, not firmware or
motor operation. Implementation stages carry their own local and exact-commit CI
obligations in the execution contract.
