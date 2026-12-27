# Development archive

This archive preserves completed delivery instructions, superseded plans and
dated implementation or bench evidence. It is not a list of work to execute or
a current command reference. Use the [documentation index](../README.md),
[findings and qualification backlog](../backlog.md) and [release scope](../releases/1.2.0.md)
for current behavior and remaining work. The [reports by date](../reports/README.md)
index the other retained trials.

## Archived instructions

| Record | Disposition |
| --- | --- |
| [ESS driver stages 01–04 and 13–18](prompts/ess_driver/README.md) | 01–03 and 13–18 complete. Homing 04 remains blocked. [AgentCore handoff](../prompts/ess_driver/README.md#agentcore-handoff) |
| [Standalone audit corrections](prompts/audit_corrections.md) | [Seven corrections](../reports/2026-12-26_audit_corrections.md) integrated in the [27 December review](../reports/2026-12-27_audit_integration.md). Keep this assignment outside the ESS sequence. |
| [Wired bench 01–21](prompts/ess_wired_bench/README.md), [standalone](prompts/standalone/README.md), [unattended queue](prompts/unattended_queue.md) | Superseded by [ESS driver completion](../prompts/ess_driver/README.md). Preserve original numbering, decisions and case procedures. |
| [Completed ESS multi-drive stages](prompts/ess_multi_drive/README.md) | 01, 02, 04, 08 and 09 complete; 05 and 06 superseded by the wired bench set. Broadcast [03 and 07](prompts/ess_multi_drive/broadcast_status.md) remain disabled or deferred. |
| Standalone 03, 04, 05 and 14 | Complete: [03 position replacement evidence](prompts/standalone/03_position_interrupt.md), [04 paired values](prompts/standalone/04_paired_values.md), [05 homing](prompts/standalone/05_homing.md), [14 bench regression](prompts/standalone/14_bench_regression.md). Their open items are backlog rows. |
| Standalone 17 and 18 | Complete: [17 application cleanup](prompts/standalone/17_application_cleanup.md) ([report](../reports/2026-12-10_standalone_17_application_cleanup.md)), [18 application API](prompts/standalone/18_application_api.md) ([report](../reports/2026-12-09_standalone_18_application_api.md)). Their open items are backlog rows; the [closeout](../reports/2026-12-10_standalone_closeout.md) traces each finding. |
| Standalone 06, 07, 10 and 11 | Superseded by the wired bench set: [06 I/O and tuning](prompts/standalone/06_io_and_tuning.md), [07 drive failures](prompts/standalone/07_drive_failures.md), [10 faults and persistence](prompts/standalone/10_faults_and_persistence.md), [11 USB and overnight](prompts/standalone/11_usb_and_overnight.md). |
| [Lichuan shared prerequisites](prompts/lichuan_shared/README.md) | Both stages complete; LC57BK and TL57 stage 02b landed and extended the shared route. |
| [LC57BK stages 01-11](prompts/lichuan_lc57bk_rs485/01_evidence_and_coverage.md) | Software complete; handoffs in the active set's [progress](../prompts/lichuan_lc57bk_rs485/progress.md). Stage 12A and the physical part of 12B stay open. |
| [TL57 stages 01-11](prompts/lichuan_tl57_rs485/01_evidence_and_coverage.md) | Software complete; handoffs in the active set's [progress](../prompts/lichuan_tl57_rs485/progress.md). 12 stays active for its physical items. |
| [Standalone 02 candidate/archive staging](prompts/standalone/02_profile_staging.md) | Completed software instructions. [Implementation](../reports/2026-11-15_standalone_02_profile_staging.md) and [later audit/bench evidence](../reports/2026-11-16_multi_drive_04_09_audit.md); the full standalone 14 regression remains separate. |
| [Standalone 16 evidence/qualification](prompts/standalone/16_evidence_qualification.md) | Completed software instructions. [Implementation, retained failures and exact-commit verification](../reports/2026-11-15_standalone_16_evidence_qualification.md); physical/source limits remain separate. |
| [Standalone 15 stop/recovery](prompts/standalone/15_stop_recovery.md) | Completed software instructions. [Implementation and exact-commit verification](../reports/2026-11-15_standalone_15_stop_recovery.md); new bench checks remain separate. |
| [ESS delivery sequence](prompts/ess_release/README.md) | Historical implementation sequence and original acceptance requirements. Delivery of a prompt does not close its separately recorded native or hardware gaps. |
| [Earlier maintenance draft](prompts/maintenance/README.md) | Superseded without execution by the completed [maintainability sequence](prompts/maintainability/README.md). Do not dispatch either set again. |
| [Maintainability sequence](prompts/maintainability/README.md) | All seven bounded stages implemented and independently audited; [completion review](reports/2026-10-12_maintainability_completion.md). HOME and debug are the deliberately selected console/application seams. |

Original prompt wording is preserved for provenance, including instructions
that no longer describe the current implementation.

## Evidence by subject

The [report directory](reports/) retains each archived report with its original
basename and companion artifacts. These entry points cover the main subjects;
the reports and historical delivery index link the individual implementation
and independent-audit records.

| Subject | Archived evidence | Maintained guide |
| --- | --- | --- |
| Initial platform and source reviews | [Early implementation audit](reports/2026-10-03_audit.md), [platform scope](reports/2026-10-03_platform_scope_audit.md) | [Architecture](../architecture.md) |
| Transport, capture and cooperative ownership | [Capture/load](reports/2026-10-03_capture_load.md), [initial UART probe](reports/2026-10-03_e2_probe.md), [owner](reports/ess_release_01_2026-10-03.md), [scheduling](reports/ess_release_02_2026-10-03.md), [capture audit](reports/ess_release_04_audit_2026-10-04.md) | [Runner](../runner.md), [bus owner](../bus_owner.md) |
| Typed reads, exact targets and bounded operations | [Identity/configuration](reports/ess_release_05_2026-10-04.md), [state](reports/ess_release_06_audit_2026-10-04.md), [exact targets](reports/ess_release_07_audit_2026-10-04.md), [actions](reports/ess_release_08_audit_2026-10-04.md), [position](reports/ess_release_09_audit_2026-10-04.md), [velocity](reports/ess_release_11_audit_2026-10-04.md) | [API/CLI coverage](../ess_api_cli_coverage.md) |
| Settings, homing, I/O and tuning | [Driver settings](reports/ess_release_13_2026-10-04.md), [homing](reports/ess_release_14_2026-10-04.md), [I/O](reports/ess_release_15_2026-10-04.md), [stored records/control](reports/ess_release_16_17_audit_2026-10-04.md), [control/tuning](reports/ess_release_17_18_audit_2026-10-04.md) | [Driver settings](../ess_driver_settings.md), [homing](../ess_homing.md), [I/O](../ess_io.md), [tuning](../ess_tuning.md) |
| Commissioning and non-changing discovery | [Host tuples](reports/ess_release_19_2026-10-04.md), [communication](reports/ess_release_20_2026-10-04.md), [persistence](reports/ess_release_21_2026-10-04.md), [discovery](reports/ess_release_22_audit_2026-10-05.md) | [Communication](../ess_communication.md), [persistence](../ess_persistence.md), [discovery](../ess_discovery.md) |
| Production API, console and host scenarios | [Regular API/observation](reports/regular_api_sniff_2026-10-04.md), [debug refactor](reports/debug_refactor_2026-10-04.md), [finite motion](reports/functional_motion_2026-10-04.md), [scenario audit](reports/ess_release_24_audit_2026-10-05.md), [normal-stop correction](reports/2026-10-06_normal_stop_budget.md), [live-speed review](reports/2026-10-06_rounding_and_live_speed.md) | [Console](../console.md), [Python scenarios](../bench_scenarios.md) |
| Framework parity, packaging and development candidate | [Arduino/IDF audit](reports/ess_release_25_26_audit_2026-10-05.md), [verification](reports/ess_release_27_audit_2026-10-05.md), [qualification matrix](reports/ess_release_29_2026-10-05.md), [unpublished 0.6.0 candidate](reports/ess_release_30_2026-10-05.md) | [Verification](../verification.md), [1.0.0 scope](../releases/1.0.0.md) |
| Maintenance and consolidated history | [FieldCore/source audit](reports/2026-10-11_fieldcore_audit.md), [early verification history](reports/early_verification_history.md), [bench session ledger](reports/hardware_bench_history_2026-10-11.md) | [FieldCore handoff](../fieldcore_handoff.md), [bench guide](../hardware_bench.md) |

## Completed maintainability work

The [sequence index](prompts/maintainability/README.md) links all seven handoffs,
their baseline inventories, independent audits, tests and measured storage.
The [complexity audit](reports/2026-10-11_complexity_audit.md) records the starting
snapshot. The [repository rename record](reports/2026-10-11_repository_rename.md)
preserves the completed migration and useful cache-preserving steps for older
clones. Current source navigation lives in the [source map](../source_map.md).

## Relocation and preservation

- Historical prompt directories moved from `docs/prompts/ess_release/` and
  `docs/prompts/maintenance/` to `docs/archive/prompts/` under the same names.
  The completed `maintainability/` sequence now follows the same rule.
- Completed multi-drive 01/02/04/08/09 instructions moved on 16 November.
- On 8 December 2026 standalone 03-07, 10, 11 and 14, multi-drive 05 and 06,
  the Lichuan shared set, LC57BK 01-11 with its two audits and TL57 01-06
  moved here under the same set names. Each open item they held is a
  [backlog](../backlog.md) row or a case in the former
  [wired bench set](prompts/ess_wired_bench/README.md). Remaining active
  prompts are listed in the [prompt index](../prompts/README.md).
- On 10 December 2026 the completed standalone 17 and 18 moved here during the
  [standalone closeout](../reports/2026-12-10_standalone_closeout.md); their
  links were rebased and their wording is unchanged.
- TL57 07-11 moved here on 14 December 2026 as each stage's software
  completed; 11 moved during the
  [stage 12 software closeout](../reports/2026-12-14_tl57_12_software_closeout.md).
  Their links were rebased and their wording is unchanged.
- The finished ESS software prompts and duplicate planning files were removed
  on 4 November. The [final audit](../reports/2026-11-02_ess_final_audit.md), dated
  reports and maintained guides retain useful evidence and contracts. Git commit
  `76e350e` retains the original instructions. Broader
  [N05 work](../ess_position.md#remaining-replacement-work) remains open.
- Archived files moved from `docs/reports/` to `docs/archive/reports/`, preserving
  basenames and the `evidence/` subdirectory. The reports listed in the
  [current evidence index](../reports/README.md) and their artifacts stay under
  `docs/reports/`.
- On 18 December 2026 the remaining standalone, multi-drive and wired
  instructions moved here with the unattended queue. [ESS driver completion](../prompts/ess_driver/README.md)
  replaces those assignments. The earlier multi-drive index is `broadcast_status.md`.
- Raw JSON, JSONL and ZIP bytes and recorded artifact hashes are preserved.
  Historical source/build paths, commit identifiers, old version numbers and
  failed attempts describe their original runs; they are not rewritten as
  present-day claims. Markdown navigation links may be rebased for relocation.
- The maintained [operation ledger](../reference/ess_rs_operations.json) points
  to the relocated evidence. Its implementation and qualification dispositions
  remain separate. Archiving an evidence file does not remove its obligation.
  The [stage 01 crosswalk](../reports/2026-12-20_ess_01.md)
  reassigned the four remaining gap IDs to the [ESS driver plan](../prompts/ess_driver/README.md).
  Read older numeric owners in the context of their original prompt set.

Original vendor references and their manifests remain in their existing
locations. The unpublished candidate artifacts are historical snapshots, not
the current package. Git history retains the former paths; current links use
the archived locations.
