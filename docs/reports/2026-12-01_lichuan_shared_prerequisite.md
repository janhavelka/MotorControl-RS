# Shared Lichuan prerequisite, 1 December 2026

The [shared prerequisite](../archive/prompts/lichuan_shared/01_existing_code_and_tooling.md)
review used MotorControl-RS `d94a638`. Both Lichuan families are at the
reference stage. This review exercised existing ESS software on the host.
No motor traffic or new hardware qualification took place.

## Reference verification

Quick and full verification run both family scripts with `--check` before
building. The repository checker requires the exact paths, sizes, hashes and
formats for five manuals and two product pages. Each manual has a required
page-indexed extract. The product pages are checked as bytes. The two family
checkers compare the extracts with the PDFs and check the metadata before any
future register-table generation.

The LC57BK bundle has 127 register rows and 21 published frames. TL57 has 203
register words and 53 frames. Both checkers resolve cited physical pages and
issue IDs and validate the separate implementation and hardware fields. TL57
also checks pair membership, gaps, named definitions and default citations.
For example, the output-function table prints a range of 0..3, lists code 11
and omits 11 from the host allowlist. These remain three distinct facts.

Local focused checks passed with PyMuPDF 1.27.2.2. The 23 family tests, 24
repository tests and 15 verifier tests include corrupted metadata, replaced
originals and a failed bundle in both verification modes. Ubuntu 24.04 GCC
and Clang quick verification and the Arduino and ESP-IDF jobs passed on the
schema commit `8312355`. The GCC
artifact records both named offline steps comparing all five extracts with
the same pin. [Ubuntu extraction run](https://github.com/janhavelka/MotorControl-RS/actions/runs/46684098723)

## ESS sequence and application checks

- **Velocity and stop.** `nextVelocity` bounds poll dispatch by the scheduled
  stop time and lets admitted polls settle within the original operation
  deadline. Staging and trigger also respect readiness expiry.
  `admitVelocityStep` forwards both deadlines to the owner. The 101-duration
  sweep in `velocity_app_test` crosses the stop boundary. Lost start and poll
  replies, lost stop acknowledgement, urgent pressure, cancellation and failed
  recovery have separate cases. `velocity_test` rejects rebinding after a
  partial stop transmission. Only a stop with zero accepted bytes may obtain
  its first transmission after one recovery, on the same target within its
  original deadline. A possibly executed trigger cannot be replayed. The run,
  stop and recovery retain independent evidence.
- **Headless delivery.** `stop_path_app_test` exercises two-address fast
  escalation alongside the group reserves. `submitStop` uses production
  admission. A terminal `copyActionResult` acknowledges delivery, keeps the
  evidence available for another copy and permits explicit `releaseOperation`.
  Ordinary velocity start, enable, unqualified release, alarm clear, position
  clear and host recovery still use internal console callbacks. Each family
  stage owns the public route for the operation it delivers.
- **Home.** Uncertain staging ends before trigger dispatch. After an ambiguous
  trigger, bounded observations can establish completion while execution
  remains UNKNOWN, the result stays failed and `getHomeReference` refuses.
  `homing_test` and `home_app_test` cover stale HOMED, missing RUNNING,
  unexpected activity for method 35, revocation and stop. The application uses
  the configured move timeout and slows polling after RUNNING. Completion
  requires a fresh HOMED transition and the method's activity witness.
  IN_POSITION is optional.
  The checked end pair must equal zero for the ZERO rule. Other auxiliary
  settings retain their measured end rules. Family-specific home witnesses and
  poll budgets belong in each Lichuan stage. See the [ESS homing evidence](../ess_homing.md)
  and [remaining switch qualification](2026-12-01_standalone_05_homing.md).
- **Input qualification.** Installation matches the terminal, purpose, wiring,
  target ID/address/binding generation, configuration generation and exact
  checked settings and I/O reads. Assignment retains that exact baseline.
  Other purposes may refresh levels while keeping the original fact expiry.
  Rebinding, a changed wiring declaration, a changed assignment or polarity,
  and a possibly applied settings write invalidate dependent records.
  `settingsInputFacts` checks all four input records for the requested purpose
  and verifies live effective levels. Some settings, including a subdivision-only
  change, also have a passive path with operation-specific checks on assignments,
  wiring and current levels. I/O assignment checks the terminals affected by the
  change. Member facts are separate. The legacy
  `timing_qualified=false` field remains a protocol-3 status field.

## Reuse boundary

The state cache and axis-reference check accept age equal to the configured
maximum. Sequence `evidenceAgeValid` expires evidence at equality. Zero
disables age expiry and future observations fail both checks.

The current application uses `ProbeApp.cpp`, per-axis reservations, urgent
owner admission and explicit result release. ESS operations use the checked
`copyActionEvidence` helper. A second implemented caller can establish which
target, event, arithmetic and serial tuple rules to share during the
[profile integration stage](../archive/prompts/lichuan_shared/02_profile_integration_contract.md).
The remaining ESS maintenance is tracked in [standalone 17](../archive/prompts/standalone/17_application_cleanup.md).

Neither family has an installed public header or named operation ledger yet.
LC57BK stage 01 delivers its ledger and coverage checker. TL57 stage 01
delivers its ledger and stage 02 adds its coverage checker. With the first family
codec, narrow the ESS inventory to common and ESS headers and retain its
unclassified-function regression. Each codec stage must exercise source and
installed consumers and check its binary for descriptive catalogue strings
and symbols.

FieldCore-node `b5ab02a` was inspected read-only. `Rs485MotorModule.cpp`
advances typed ESS move, urgent stop and read contexts through its own owner
and requires zero automatic retries. `Rs485OwnerTransaction.h` limits that
consumer to 21 TX bytes, 192 RX bytes and 8N1.

## Local runtime verification

All 17 focused CTest suites passed in `build/verify/q6_dev`. They cover
actions, velocity, homing, runner, bus owner, bus scheduling, qualification
routes and the Arduino and ESP-IDF fixtures for velocity, stop, home, group
and I/O qualification. Both frontend fixtures use host-side UART and SDK fakes.

## Independent audit of prompt 01

The audit started at `129bba4`. Removing a manual's extract path or changing
the title above page 1 could pass a standalone family check. Both verification
paths now use the same seven source IDs and paths. Each family checks the
manual title, its original search-aid notice and the numbered page text.
Explicit regeneration into a temporary directory reproduced all five extracts.

The TL checker accepted output function 11 in the host allowlist and 7 as an
I/O function default. The corrected checks preserve the TL-D04 conflict,
validate selector defaults against documented codes and check both signed
pair halves for order, units and range. Frame records must use their family's
citation fields and boolean CRC evidence. Duplicate JSON fields and
unsupported implementation or hardware claims fail during ledger loading.

All 33 family reference tests, 24 repository tests and 15 verifier tests passed
locally, along with both complete offline bundles and the 17 ESS runtime
regressions. FieldCore remained a read-only reference. Hardware was not run.
