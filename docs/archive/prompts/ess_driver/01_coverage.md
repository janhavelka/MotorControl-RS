# 01 Reconcile the driver inventory and physical evidence

Apply [COMMON.md](../../../prompts/ess_driver/COMMON.md). Prerequisites: none. Gate: **G0**.

## Objective and boundaries

Build a dated inventory of ESS procedures, variants and evidence gaps for
stages 02–18. Include terminal-only procedures, disputed choices and
explicit refusals. Use the [profile contract](../../../profile_contract.md#coverage-ledger)
to separate applicable behavior from the supported subset. Preserve original
reports, images, manifests, baselines, failed trials and archive numbering.

## Read and audit

Compare the [API inventory](../../../ess_api_cli_coverage.md), register and
operation JSON, installed headers, example routes, tests and Python cases.
Read the [release report](../../../reports/2026-12-16_release_1.2.0.md) before
attributing any result to 1.2.0. Trace FieldCore's move, stop and read
calls at its pinned version. Check MachineCore's planned use separately.
Record both revisions and the installed API each caller would need.

### Primary evidence to recheck

Display the [November map](../../../reports/2026-11-26_wired_bench_20_case_map.json)
without `--strict`. Verify that the map alone fails strict validation.
Compare keys against the [625-row snapshot](../../../reports/2026-11-26_wired_bench_20_coverage_matrix.md).
The only added key, `home_parameters:HomingMethod.METHOD_18`, brings
the total to 626. Its inherited D15 exclusion belongs to November.
Keep the [December trials](../../../reports/2026-12-01_standalone_05_homing.md)
separate. H11 on experimental image X included indeterminate guard stops
and a failed session. H1 on production image P passed on drive 1.
Compare wired 21, the December owner sessions and bus faults,
the [15 December follow-up](../../../reports/2026-12-15_existing_bench_leftovers.md)
and both camera reports. Verify original PDF pages for disputed claims.
For example, the method 35 Y0 pulse and successful PV6 repeats coexist
with a serial observation limit and a missed start after a limit stop.

## Files and interfaces

Use `scripts/check_ess_operations.py`, `scripts/coverage_matrix.py`,
`test/operations_inventory_test.py`, `test/coverage_matrix_test.py` and
the [operations ledger](../../../reference/ess_rs_operations.json). Keep
generated access tables tied to `ess_rs_registers.json`. Compare
`test/installed_consumer` with `ParameterWriteApp.h`, `PositionStageApp.h`
and `InputStartApp.h` in the reference application.

## Implement

1. Reconcile fields, choices, actions, refusals and routes. Record source
   page, applicable revision, installed call, example route, native check
   and runnable case or precise exclusion for each variant. Account for
   host routes and helpers separately. Explain differences from the
   [API inventory](../../../ess_api_cli_coverage.md#installed-api-roles)
   of 221 records, 135 choices, 57 operations and 15 host routes.
2. Map `prepareProbe` and `checkProbe` to the [discovery tests](../../../../test/discovery_test.cpp).
   Map identity, configuration and state blocks to the [read tests](../../../../test/reads_test.cpp).
   Check [wrapped angles](../../../../test/axis_test.cpp), the [radian approximation](../../../axis_contract.md#L247-L258),
   [native relative moves](../../../../test/position_test.cpp) without an origin
   and [setup policies](../../../../test/position_command_test.cpp)
   `WRITE_ALL`, `VERIFY_AND_UPDATE` and `USE_STORED`. Check subdivision
   units, word order and signed encoding before interpreting feedback.
   Distinguish typed parameter reads, no-start JOG setup and exact restores
   from the triggered sequences. Separate staging, `USE_STORED` admission,
   external trigger and observation. Record which checks only the example
   performs. Classify each variant as implemented, partial, unresolved
   or unsupported independently of the bench result.
3. Record the expected keys from the inventory and the additional variants
   identified in step 1 before assigning results. Reconcile changes to that
   list. Generate a new dated map, companion table and matrix. Use the
   [strict checker](../../../ess_api_cli_coverage.md#strict-coverage-matrix)
   to validate both inputs against the expected keys. Check the contents
   of the cited records. Each variant needs an explicit case or a current
   exclusion with a reason. An operation default cannot confer a verdict or exclude
   a new choice. Reject a case and an exclusion for the same observation
   on the same drive, image and evidence level.
   Link each observation to the procedure, variant, case and step, evidence
   level, date, drive, firmware, image and report or raw record. Share a
   case only across explicitly listed observations. Keep history separate
   from the target image. Preserve multiple trials and verdicts by level.
   Use the companion for indeterminate results and for refused variants
   within implemented operations, which the November schema cannot express.
4. Classify each open row as runnable, needing a small harness or API change,
   deferred for external evidence, or owned by the consumer. Name one owner,
   the missing fact and what would resolve it. Preserve old IDs. Correct
   inventory errors here and route stale procedure descriptions to their
   owning stages. Leave historical verdicts intact.

| Ledger gap | Earlier owner | Current assignment |
| --- | --- | --- |
| `homing_methods_remaining` | 14 | [04](04_homing.md) · collision methods −1 through −4 |
| `homing_nonzero_offset` | 12 | [04](04_homing.md) · isolated offsets and order-1 writes |
| `earlier_collision_access` | 18 | [08](../../../prompts/ess_driver/08_tuning.md) · `0x003B/2` access and possible aliases |
| `position_interrupt` | 09 | [02](02_stops.md) · staging isolation and outcome attribution |

Account for the four collision choices and seven raw DIP bits separately.
Route the DIP interpretation to [09](../../../prompts/ess_driver/09_persistence.md). Keep
`AuxiliaryCommand.INVALID` as metadata, output function 11 unsupported
and input function 11 a separate homing case. Neither torque motion nor
a serial stored-record trigger has a documented command.

## Bench procedure

None: gate G0. Validate plans offline. Label planned cases unexecuted.

## Error cases and negative tests

Check the negative fixtures and fill any gaps. Include unknown or duplicate
keys, a missing companion, a field-only map, a variant omitted from both
files, stale cases or exclusions and B08v substituted for B08. Change the
step, level, drive, firmware, image or record independently and require
rejection.

Use `read_state:AlarmCode.OVERVOLTAGE` for two regressions. A routine K1
read cannot credit activation of all 12 choices. Adding an exclusion to
that choice must not leave the inherited K1 PASS alongside it. Keep
synthetic decoding separate. Test valid shared evidence and unreachable
selectors. An ACK or a refusal cannot prove an effect. A roll-up must
preserve failures and must not turn a mix of passes, refusals or missing
observations into a hardware PASS.

## Verify and exit

**Checks.** Run the inventory checker, `python scripts/generate_ess_registers.py --check`
and both named test files. Run the following check once per image.
Record the command with the actual dated paths.

```sh
python scripts/coverage_matrix.py --strict --expected EXPECTED --cases MAP --companion COMPANION --json JSON --markdown MD
```

**Acceptance.** Strict validation of the map and companion fails on any
unmapped field, choice, route or required variant. Each open case has a
current owner and a reproducible procedure or exclusion. Reconcile counts
and keys against the November snapshot and the reviewed inventory.
Stage 12 can repeat the check on its own images without inheriting
historical credit. Keep the four gap owners above. When 13–18 supply a
new route or regression, update its corresponding variant and downstream
case. A G0 test cannot populate a physical pass.

**Blockers.** Record inaccessible logs or ambiguous evidence without guessing.

## Documentation

Publish the expected keys, crosswalk, map, companion and matrix in the
stage report. Link it from the [backlog](../../../backlog.md), inventory
guide and status table.
