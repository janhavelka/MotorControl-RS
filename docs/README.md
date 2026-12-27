# MotorControl-RS documentation

The [three-drive bench](reports/2026-12-27_offline_followup.md#bench-recovery)
matched all 573 fields after recovery. [Selected position readiness](reports/2026-12-27_ess_13.md)
and the [L1 plan](bench_scenarios.md#selected-position-evidence) were
checked offline. L1 still needs independent speed evidence.
The [software corrections](reports/2026-12-27_audit_integration.md)
and [tuning review](reports/2026-12-27_ess_08.md) leave physical checks open.

Start with [getting started](getting_started.md) and the [1.2.0 release scope](releases/1.2.0.md). Release 1.2.0 provides a
framework-independent C++11 core, the ESS-RS profile, shared Arduino/native
ESP-IDF examples and two Lichuan profiles, LC57BK and TL57, that have not run
on hardware; see the [changelog](../CHANGELOG.md). The
[1.0.0 scope](releases/1.0.0.md) stays as recorded. Register catalogue
coverage, callable operations and physical qualification are separate; see the
[API/CLI coverage inventory](ess_api_cli_coverage.md).

## Use the library or console

- [Getting started](getting_started.md): build, first probe, simple moves and refusals.
- [Console guide](console.md): short commands, subdivision, origins, results and diagnostics.
- [C++ moveBy / moveTo](move_example.md): example application submissions and service loop.
- [Profile candidates and archives](ess_position.md#candidate-profile-staging): stage five words without starting motion.
- [Drive groups](console.md#drive-group): declare members, stage independent targets and retain per-drive results.
- [Terminal commissioning](console.md#terminal-commissioning): install explicit I/O facts before settings or finite moves.
- [Arduino ESP32-S3 build](esp32_probe.md) and [native ESP-IDF build](esp_idf_probe.md): board configuration, flash and recovery.
- [Verification and packaging](verification.md): quick/full checks, clean consumers and CI.
- [API documentation](verification.md#api-documentation): generate Doxygen from public headers.
- [Tool index](../scripts/README.md): verification, generators, reference preparation and finite bench utilities.
- [Python scenarios](bench_scenarios.md): finite checks, retained evidence and cleanup.
- [Short unattended motion checks](functional_bench.md): bench image, finite moves, stop and restoration.
- [Traffic diagnostics](traffic.md): passive raw/decoded observation through the normal owner.

## Public operations

These guides cover the ESS-RS profile. Lichuan commands are in the
[CLI contract](cli_contract.md#tl57-responder-probe-reads-and-actions).

| Topic | Guide |
| --- | --- |
| Units, frames, exact targets and rounding | [Axis preparation](axis_preparation.md) |
| Identity, configuration, state and freshness | [Typed reads](ess_reads.md) |
| Enable, release, alarms and priority stop | [Actions](ess_actions.md) |
| Relative, absolute and wrapped-angle moves | [Positioning and default operating limits](ess_position.md) |
| Unicast groups and independent member targets | [Application and console group requests](console.md#different-member-targets) |
| Finite velocity and its acceleration ramp | [Velocity](ess_velocity.md) |
| Direction, subdivision, word order and limit settings | [Driver settings](ess_driver_settings.md) |
| Terminal functions, polarity and documented disable | [Optional I/O](ess_io.md) |
| Motion a drive input starts (arm, one owned pulse, attribution, disarm) | [Input-started motion](ess_input_start.md) |
| Homing and method-specific prerequisites | [Homing](ess_homing.md), [method table](ess_homing_methods.md) |
| Indexed external-trigger records | [Stored segments](ess_segments.md) |
| Algorithm, encoder, current and lock settings | [Control settings](ess_control_settings.md) |
| Filters, arrival and tuning parameters | [Tuning](ess_tuning.md) |
| Reviewed paired-write windows | [Pair policy](ess_pair_writes.md) |
| Host UART settings | [Host serial](host_serial.md) |
| Device address/serial commissioning | [Communication](ess_communication.md) |
| Explicit save and factory restore | [Persistence](ess_persistence.md) |
| Non-changing probes and bounded scans | [Discovery](ess_discovery.md) |

A listed API does not establish every physical use case. Its guide identifies
unsupported operations, unresolved semantics and missing fixtures. In
particular, current settings are not torque control, stored segments have no
serial start, and unwired inputs cannot qualify switch-dependent homing.

## Architecture and integration

- [Firmware adapter](architecture.md#firmware-adapter) and [maintenance scope](roadmap.md#maintenance-and-integration) for consumer integration.
- [Architecture](architecture.md) and [source map](source_map.md): core/application/platform boundaries.
- [Bus owner](bus_owner.md) and [RTU runner](runner.md): scheduling, checked transport, timing and retained results.
- Contracts: [axis](axis_contract.md), [profile](profile_contract.md), [CLI](cli_contract.md), [discovery](discovery_contract.md).
- [FieldCore handoff](fieldcore_handoff.md): existing RodTester motor integration, source map and remaining consumer qualification.
- [Repository rename record](archive/reports/2026-10-11_repository_rename.md): completed migration and cache-preserving instructions for older clones.

Applications own UART, DE, clocks, scheduling, retries and storage. The core
prepares bounded requests and consumes supplied events; it performs no I/O.

## Tested limits and open work

Start with the **[findings and qualification backlog](backlog.md)**.
It collects the [bench status](backlog.md#drive-4-and-the-bench),
[reproduced software defects](backlog.md#reproduced-software-defects),
[ESS gaps](backlog.md#native-ess-coverage), [image results](backlog.md#coverage-by-release-image)
and [release archive comparisons](backlog.md#release-archive-checks).

- [Offline audit follow-up](reports/2026-12-27_offline_followup.md) covers start speed, restoration and the seven follow-up items.
- [Reports by date](reports/README.md) and [archive](archive/README.md) retain the original trials.
- [Roadmap](roadmap.md) and [ESS completion plan](prompts/ess_driver/README.md) define milestones and assignments.
- [Hardware bench](hardware_bench.md) and [bench I/O](bench_io.md) describe the last recorded state and wiring.
- [Drive](reference/16_ess_driver_reaudit.md) and [transport](reference/15_ess_transport_reaudit.md) reviews trace the limits to their sources.

## Sources and development history

Current usage guides and architecture/contracts live at the documentation root.
The subdirectories have distinct purposes:

| Directory | Contents |
| --- | --- |
| [reference](reference/00_document_inventory.md) | Reviewed source facts, register/operation ledgers and download manifests |
| [vendor](vendor/), [standards](standards/), [pdf-extracted-md](pdf-extracted-md/README.md) | Original reference files and searchable aids; retained unchanged |
| [reports](reports/README.md) | Evidence supporting current limits and unresolved investigations |
| [releases](releases/1.2.0.md) | Dated release scope and qualification limits ([1.1.0](releases/1.1.0.md), [1.0.0](releases/1.0.0.md)); later changes are in the changelog |
| [archive](archive/README.md) | Finished instructions, dated implementation/audit handoffs and superseded plans |
| [prompts](prompts/README.md) | ESS driver assignments and separate Lichuan qualification procedures |

- [Document inventory](reference/00_document_inventory.md), [implementation reference](reference/01_implementation_reference.md) and [source manifest](reference/sources.json).
- [Register catalogue](reference/05_ess_register_catalog.md), [encoder/units](reference/06_encoder_units.md) and [timing audit](reference/09_timing_and_gap_audit.md).
- [ESS function manual](vendor/Modbus-Series-Bus-Product-Function-Manual-V1.0_1_.pdf), [RS10/RS20 hardware manual](vendor/ESS23-RS1020_Series_Bus_Integrated_Motor_Hardware_Manual.pdf) and [RS20 datasheet](vendor/ESS23-RS20_Full_Datasheet.pdf).
- [Searchable extracts](pdf-extracted-md/README.md): search aids; original PDF tables and diagrams remain authoritative.
- [Reference software](vendor/software/README.md): vendor files retain their own licensing.
- [Lichuan LC57BK-R / RC evidence](reference/13_lichuan_lc57bk_rs485.md),
  [original manuals](vendor/lichuan_lc57bk_rs485/README.md),
  [native operation ledger](reference/lichuan_lc57bk_rs485_operations.json) and
  [stage handoff](prompts/lichuan_lc57bk_rs485/progress.md).
  Stages 01–11 cover the codecs, reads, motion, settings, commissioning and
  shared discovery in host tests. The 12B
  [software closeout](reports/2026-12-14_lc57bk_12b_software_closeout.md) is
  done; stage 12A and the 12B physical items need a Lichuan fixture. No LC57BK
  hardware has been tested; physical LC qualification remains open.
- [Lichuan TLO57R / TLC57R evidence](reference/14_lichuan_tl57_rs485.md),
  [original manuals](vendor/lichuan_tl57_rs485/README.md) and
  [separate promptset](prompts/lichuan_tl57_rs485/README.md):
  the L-type RS485 family has independent protocol policy. Stages 01-11 cover
  the codecs, probe, reads, actions, finite positioning, finite JOG and
  velocity, stored paths, homing and limits, I/O and settings, serial
  commissioning, save and the bounded scan in host tests. The stage 12
  [software closeout](reports/2026-12-14_tl57_12_software_closeout.md) is
  done; its physical items need a TL57 fixture. No TL57 hardware has been
  tested.
- [Development archive](archive/README.md): completed prompts, superseded drafts,
  implementation/audit reports, candidate artifacts and the historical bench ledger.

ESS reads, setters, stored-profile interruption and the 28 switch homing methods
are covered by the operation guides above. Their
[final audit](reports/2026-11-02_ess_final_audit.md) and dated reports retain delivery
evidence. The [prompt index](prompts/README.md) lists the remaining stages.
Broader replacement needs the
[N05 evidence](ess_position.md#remaining-replacement-work).

Archived reports preserve the versions, failed attempts and evidence from their
dates. Earlier version numbers were development checkpoints, not published releases.
