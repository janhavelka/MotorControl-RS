# 01 Reconcile the driver inventory and physical evidence

Apply [COMMON.md](COMMON.md). Prerequisites: none. Gate: **G0**.

## Objective and boundaries

Build a dated inventory of ESS procedures, variants and evidence gaps for
stages 02–12. Include terminal-only procedures, disputed choices and
explicit refusals. Use the [profile contract](../../profile_contract.md#coverage-ledger)
to separate applicable behavior from the supported subset. Preserve original
reports, images, manifests, baselines, failed trials and archive numbering.

## Read and audit

Compare the [API inventory](../../ess_api_cli_coverage.md), register and
operation JSON, installed headers, example routes, tests and Python cases.
Read the [release report](../../reports/2026-12-16_release_1.2.0.md) before
attributing any result to 1.2.0. Trace FieldCore's move, stop and read
calls at its pinned version. Check MachineCore's planned use separately.
Record both revisions and the installed API each caller would need.

### Primary evidence to recheck

Reproduce [A02](audit.md#confirmed-corrections) with the [November map](../../reports/2026-11-26_wired_bench_20_case_map.json)
before changing the checker. Compare keys against the [625-row snapshot](../../reports/2026-11-26_wired_bench_20_coverage_matrix.md).
The 626th row, `HomingMethod.METHOD_18`, inherited a D15 exclusion.
Keep [its later trial](../../reports/2026-12-01_standalone_05_homing.md)
on its own image. Compare wired 21, the four December owner sessions,
the [15 December follow-up](../../reports/2026-12-15_existing_bench_leftovers.md)
and both camera reports. Verify original PDF pages for disputed claims.
For example, the method 35 Y0 pulse and successful PV6 repeats coexist
with a serial observation limit and a missed start after a limit stop.

## Files and interfaces

Use `scripts/check_ess_operations.py`, `scripts/coverage_matrix.py`,
`test/operations_inventory_test.py`, `test/coverage_matrix_test.py` and
the [operations ledger](../../reference/ess_rs_operations.json). Keep
generated access tables tied to `ess_rs_registers.json`. Compare
`test/installed_consumer` with `ParameterWriteApp.h`, `PositionStageApp.h`
and `InputStartApp.h` in the reference application.

## Implement

1. Reconcile fields, choices, actions, refusals and routes. Record source
   page, applicable revision, installed call, example route, native check
   and runnable case or precise exclusion for each variant. Account for
   host routes and helpers separately. Explain differences from the
   [reviewed inventory](audit.md#findings-retained-with-narrower-scope)
   of 221 records, 135 choices, 57 operations and 15 host routes.
2. Cross-reference probe, identity, configuration and state blocks against
   [read tests](../../../test/reads_test.cpp). For units and motion, check
   [wrapped angles](../../../test/axis_test.cpp), the [radian approximation](../../axis_contract.md#L247-L258),
   [native relative moves](../../../test/position_test.cpp) without an origin
   and [setup policies](../../../test/position_command_test.cpp#L146-L198)
   `WRITE_ALL`, `VERIFY_AND_UPDATE` and `USE_STORED`. Check subdivision
   units, word order and signed encoding before interpreting feedback.
   Distinguish typed parameter reads, no-start JOG setup and exact restores
   from the triggered sequences. Separate staging, `USE_STORED` admission,
   external trigger and observation. Record which checks only the example
   performs. Classify each variant as implemented, partial, unresolved
   or unsupported independently of the bench result.
3. Generate a new dated map and matrix. Use a companion table for variants,
   observations or dispositions the map cannot express. Extend the existing
   checks to validate both together. Link each credited observation to the
   procedure, variant, case and step, evidence level, date, drive, firmware,
   image and report or raw record. Share evidence only across explicitly
   listed observations. Keep history and current results separate.
4. Classify each open row as runnable, needing a small harness or API change,
   deferred for external evidence, or owned by the consumer. Name one owner,
   the missing fact and what would resolve it. Preserve old IDs. Correct
   inventory errors here and route stale procedure descriptions to their
   owning stages. Leave historical verdicts intact.

| Ledger gap | Earlier owner | Current assignment |
| --- | --- | --- |
| `homing_methods_remaining` | 14 | [04](04_homing.md) · collision methods −1 through −4 |
| `homing_nonzero_offset` | 12 | [04](04_homing.md) · isolated offsets and order-1 writes |
| `earlier_collision_access` | 18 | [08](08_tuning.md) · `0x003B/2` access and possible aliases |
| `position_interrupt` | 09 | [02](02_stops.md) · staging isolation and outcome attribution |

Account for the four collision choices and seven raw DIP bits separately.
Route the DIP interpretation to [09](09_persistence.md). Keep
`AuxiliaryCommand.INVALID` as metadata, output function 11 unsupported
and input function 11 a separate homing case. Neither torque motion nor
a serial stored-record trigger has a documented command.

## Bench procedure

None: gate G0. Validate plans offline. Label planned cases unexecuted.

## Error cases and negative tests

Add failing fixtures for unknown keys, missing choices or routes, omitted
variants, stale cases or exclusions, wrong images and substitution of B08v
for B08. Reject an inherited PASS, an ACK or a refusal used as effect
evidence. A routine `read_state` must not credit all 12 decoder choices.
Use `AlarmCode.OVERVOLTAGE` as the regression and keep synthetic decoder
coverage separate. Check valid shared evidence, unreachable selectors,
explicit exclusions, retained failures and indeterminate outcomes too.

## Verify and exit

**Checks.** Run the inventory checker, `python scripts/generate_ess_registers.py --check`
and `python scripts/coverage_matrix.py --cases MAP --strict --json JSON --markdown MD`
using the new dated paths. Include the companion validation and record
the exact command. Run the two named test files.

**Acceptance.** Strict validation fails on any unmapped field, choice,
route or required variant. Every open case has an owner and a reproducible
procedure or exclusion. Reconcile counts and keys against both the November
snapshot and the reviewed inventory. Stage 12 can repeat the check on its
own images without inheriting historical credit.

**Blockers.** Record inaccessible logs or ambiguous evidence without guessing.

## Documentation

Publish the crosswalk, map, companion and matrix in the stage report. Link it from the
[backlog](../../backlog.md), inventory guide and status table.
