# ESS driver assignment review, 19 December 2026

The [assignments](../prompts/ess_driver/README.md#reviewed-findings) at
`86527f7` covered the four retained corrections and seven narrower findings
from the [review](../prompts/ess_driver/audit.md) at `a0cde45`. Several
acceptance checks could still miss a false pass. This follow-up corrects
the assignments, validator, offline tools and guides. The six filtered findings add no
work. The dependency graph, gates and all twelve Pending states stand.

## Reproductions at `86527f7`

These results describe the tools before the fixes below. Tests used local
records, temporary files and simulated replies. No port was opened.

| Stage | Reproduction | Result |
| --- | --- | --- |
| [01](../prompts/ess_driver/01_coverage.md) | Run [A02](../prompts/ess_driver/audit.md#confirmed-corrections) with the November map and the inventory at `86527f7`. | Strict mode accepts 436 field, 123 choice and 67 route rows. The only key added since the 625-row snapshot is `home_parameters:HomingMethod.METHOD_18`. Its November exclusion says nothing about the December H11 and H1 trials. |
| 01 | Add `read_state:AlarmCode.OVERVOLTAGE` with only an exclusion to that map. Test an unknown key and a field-only map separately. | All three pass strict mode. The excluded choice still inherits K1 PASS. A direct `rollup("PASS", ["PASS", "REFUSED"])` also returns PASS. Validate the map and companion against the expected variants and the specific observations. |
| [11](../prompts/ess_driver/11_bus.md) | Use [StoppedStatesTests](../../test/bench_multi_test.py) with RUNNING clear and speed zero. Move one reported position from 900 to 902 while peers hold 500. Separately expire the wait after one sample per member. | In both cases `stopped_states` returns the last samples. Given an observed stop terminal, `stop_problems` reports nothing and `require_stationary` accepts them. Neither case proves two stable samples per member. |
| [12](../prompts/ess_driver/12_qualification.md) | In the [soak fixture](../../test/bench_soak_wired_test.py) refuse the initial `group_stop_fast` plan and allow a mock return plan. | Two submissions and no reported problems. The runner treated the requested interruption as evidence. Verify acceptance, stop and settling before any return. |
| 12 | In the same fixture report low storage headroom before the first case. | The loop exits 0 with zero completions. Check actual workload, termination reason and verified restoration separately from process exit. |

## Which runs to compare

The [wired 20 record](2026-11-26_wired_bench_20_soak_regression_closeout.md#k2-and-k1-per-image)
distinguishes the failed image H attempt at seed 5101 from the five passing
K1 segments at 5201–5205. The local `build/bench/2026-11-26_wb20_k1h_seg1`
through `seg5` records total 2,132 cases across all 14 wired case types.
The reported 8.53 h belongs to that image. At `86527f7` the wired
runner's `--case-id K2` selected the same case list as K1.

Image H's stress summaries in `build/bench/2026-11-26_wb20_k2h_standard`
and `2026-11-26_wb20_k2h_extended` show drives 1, 2 and 4 and omit home.
The standard plan had five case types, 504 completions and 1,295 peer reads.
The extended plan had twelve types, 526 completions and 1,117 peer reads.
The current stress defaults select one drive, include home and omit peer
reads. Stage 12 now names both comparison mixes. These records establish
no result on another image.

## Offline corrections and verification

- [Strict coverage](../ess_api_cli_coverage.md#strict-coverage-matrix) now
  checks the inventory and a separate variant plan against the case map
  and per-image observations. Unknown keys, missing evidence and conflicting
  exclusions fail validation. A mixed result cannot roll up to PASS.
  The November map remains readable as history. Stage 01 still needs a
  reviewed plan and evidence for the selected image.
- The [action guide](../ess_actions.md), [homing guide](../ess_homing.md), catalogue
  and console help now distinguish counter clear, reference loss and the
  Err5 exception. They describe the homing prerequisites, optional offset,
  soft limits and evidence for renewing a reference.
- [Group checks](../../scripts/bench_multi.py) require a stop outcome and
  two stationary samples for each member. G3, R1 and interrupted K1 plans
  also require each move to start and be cancelled by the requested stop.
  Refusal, missing evidence or a missed endpoint blocks follow-up moves.
  R1 runs separately from G1–G4.
- At `69c8d60`, replacing an R1 move outcome with `deadline` or
  `transport_error` in memory still passed when its stop succeeded. Both
  changes now fail. The checks accepted the original console replies for
  all three drives in `2026-12-15_wb19_r1_reorder` and the retained
  settling samples for all six G3 plans in `2026-12-16_wb19_cam_motion3`.
  The original files were read only.
- [K1 and K2](../bench_scenarios.md#wired-soak-and-stress-results) now
  check the selected workload, active time and completed cases. A shortfall,
  exhausted budget or USB stall fails the run. K1 propagates integrity and
  session failures and rejects the K2 label. K2 uses the stress tool.

Local `python scripts/verify.py --mode quick` passed 179/179 tests and
3/3 tests each for the source and installed packages. The offline checks
do not establish per-drive restoration before selection, reset or flash.
K1 still defers profile restoration to session end. K2 can lose snapshots
when switching drives or resetting. Stages 11 and 12 require proof of
cleanup on success and abort before running affected cases.

## Other corrections and limits

- Stages 02–05 distinguish a counter clear from a reference, a measured
  Y0 pulse from HOMED renewal and an input refusal from a drive response.
  Stages 03 and 04 still own the physical checks.
- Stages 06–09 distinguish stored values, reachable selectors, activation
  and restart evidence. Stage 07 specifies both stop policies at the
  recovery deadline and 1 µs on either side. Stage 10 keeps moving link
  loss offline and preserves the original failures and later offline passes.
- The read-only FieldCore-node comparison at `0b9b4d5f` still pins v1.0.0.
  RodTester's `ConfirmedStopped` uses the drive flag. Reference renewal
  also checks fresh feedback and zero speed. MachineCore at `bdffd01` uses
  1.1.0 as design input. Neither comparison qualifies an adapter.

The [validator tests](../../test/promptset_check_test.py) check the reviewed
stage assignments, historical ledger owners, current links and both sets.
They reject wrong index titles and prerequisites, conflicting status rows,
wrong or repeated prerequisite links and a mismatched contract. Motor
control logic, consumer source and historical results are unchanged.
No live stage, firmware flash or hardware test was performed.
