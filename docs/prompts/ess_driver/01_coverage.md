# 01 Reconcile the driver inventory and physical evidence

Apply [COMMON.md](COMMON.md). Prerequisites: none. Gate: **G0**.

## Objective and boundaries

Build one current list of ESS procedures and evidence gaps for stages 02–12.
This stage is an offline reconciliation. Preserve original reports, images,
manifests, baselines, failed trials and the archived prompt numbering.

## Read and audit

Compare the [API inventory](../../ess_api_cli_coverage.md), register and
operation JSON, installed headers, example routes, tests and Python cases.
Read the [release report](../../reports/2026-12-16_release_1.2.0.md) before
attributing any result to 1.2.0. Trace FieldCore's actual move, stop and read
calls and record the boundary of the installed API.

### Primary evidence to recheck

Use the [November matrix](../../reports/2026-11-26_wired_bench_20_coverage_matrix.md)
as a dated snapshot. Compare wired 21, the four December owner sessions,
the [15 December follow-up](../../reports/2026-12-15_existing_bench_leftovers.md)
and both camera reports. Verify original PDF pages for disputed claims.
For example, the method 35 Y0 pulse and successful PV6 repeats coexist
with a serial observation limit and a missed start after a limit stop.

## Files and interfaces

Use `scripts/check_ess_operations.py`, `scripts/coverage_matrix.py`,
`test/operations_inventory_test.py`, `test/coverage_matrix_test.py` and
`docs/reference/ess_rs_operations.json`. Keep generated access tables tied
to `ess_rs_registers.json`. The case map belongs to the evidence layer.

## Implement

1. Produce a new dated case map and matrix with the existing scripts.
   For each field, choice, action and refusal record the source page,
   applicable revision, callable route, native check, executable scenario
   or precise exclusion. Link a companion table where the schema lacks space.
2. Distinguish implemented, partial, unresolved and unsupported behavior.
   Attach an independent bench verdict, date, image and evidence reference.
   Preserve unresolved vendor questions and identify the owning stage.
3. Classify each open row as runnable, needing a small harness or API change,
   deferred for external evidence, or owned by the consumer. Reconcile
   stale open rows in current guides. Do not edit historical verdicts.

## Bench procedure

None: gate G0. Validate plans offline. Label planned cases unexecuted.

## Error cases and negative tests

Check for unreachable selector layouts, stale case names, missing exclusions,
untested choices hidden by aggregate PASS, and substitutions such as B08v.
An ACK cannot qualify a motor effect. An absent mapping must fail strict checks.

## Verify and exit

**Checks.** Run the inventory checker, `python scripts/generate_ess_registers.py --check`
and `python scripts/coverage_matrix.py --cases MAP --strict --json JSON --markdown MD`
using the new dated paths. Run the two named test files.

**Acceptance.** Every open case points to one owner and a reproducible procedure
or exclusion. Account for changes from the previous 625-row snapshot. The
current inventory produced 626 rows with that map on 18 December.

**Blockers.** Record inaccessible logs or ambiguous evidence without guessing.

## Documentation

Publish the crosswalk and matrix in the stage report. Link it from the
[backlog](../../backlog.md), inventory guide and status table.
