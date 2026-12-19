# ESS driver promptset audit

19 December 2026 · [MotorControl-RS at 34baa1b](https://github.com/janhavelka/MotorControl-RS/tree/34baa1b29440631c682860e3c59dd25e0f01cccf) · package 1.2.0

**Keep the 12 stages and the ownership split. Tighten what counts as finished.** The plan can still finish with a working console, gaps in the installed API and hardware credit for choices the drive never exercised.

| Priority | Findings | Decision |
| --- | --- | --- |
| Before accepting stage 01 | A01–A03 | Freeze the complete ESS scope and reject hardware credit without matching evidence. |
| With each procedure | A04–A05 | Require a working installed-package caller independent of the examples. |
| During stages 02–11 | A06–A16 | Assign missing operations, implementation tests and real-drive cases to their stages. |
| Before live soak | A17 | Prove same-drive restoration and distinguish the two workloads. |

This is a review of [01–12](README.md), [COMMON](COMMON.md) and the [sequence](SEQUENCE.json). The changes below are recommendations. All stage statuses, historical results and current refusals stand.

## What completion should mean

For each documented, applicable ESS function, a C++ firmware author should be able to request or configure it, supply the required evidence, service it, interpret the result and handle interruption through the installed package. A terminal-only operation needs typed setup, a description of the external action and a way to interpret observations. There may be no serial start command.

| Owner | Deliverable |
| --- | --- |
| Installed driver | Units, checked requests and replies, device-specific prerequisites, bounded steps where needed, deadlines, invalidation rules and explicit outcomes. Caller owns storage and provides time and events. |
| Reference owner and tests | Execute those same operations on Arduino and ESP-IDF. Own transport, fixture outputs, timing measurements, fault injection, traces, snapshots and restoration. Keep the CLI a client. |
| FieldCore or MachineCore | Own the production bus and adapter, scheduling, interlocks, machine reference and travel policy, coordinated motion, jobs, persistence of application settings, recovery decisions and product qualification. |

No new scheduler, generic transport, machine state service or second test implementation is needed. Leave other manufacturers on their [own tracks](../README.md).

## Fix before accepting the inventory

### A01 · Define required coverage up front — 01, COMMON, 12

The [index](README.md) aims at a supported subset. The [profile contract](../../profile_contract.md#L3-L5) permits indefinite gaps for unused commands and the [architecture](../../architecture.md#L124-L151) ties expansion to consumer demand. [Repository guidance](../../../AGENTS.md#L60-L68) now explicitly assigns ESS base work. [Stage 12](12_qualification.md#L63-L73) permits visible qualification gaps but never fixes the mandatory set. An omitted procedure could stay outside the supported subset forever.

**Recommendation.** Add this rule to COMMON, align the live contracts and make [01](01_coverage.md) freeze the list before execution.

> Account for every applicable documented ESS procedure, choice and consequential combination, including diagrams, input-only behavior and procedures outside the register table. For each missing representable operation, name the firmware call, assign a stage, write a failing installed-client test and supply the smallest typed implementation. The reference firmware is a valid caller. Exercise it through the ordinary owner and a reproducible bench case. Keep missing mandatory implementation or proof Partial or Blocked until resolved.

Use the existing [coverage ledger rules](../../profile_contract.md#coverage-ledger). Track applicability, installed implementation, example route, host tests, drive evidence and independent physical evidence separately. The three RS20 drives (`0x4EEA`, `0x0029`) supply no RS10 qualification. Record the source, model and revision for absent, reserved or disputed behavior. Require a tested refusal where a request can be expressed, the missing fact and a reopening condition. A fixture limitation blocks that observation only. A refusal proves the guard only. Preserve the frozen denominator and review every addition, exclusion or change of status.

### A02 · Prevent inherited hardware passes — 01, 12

Running [the strict matrix](../../../scripts/coverage_matrix.py#L33-L76) with the [November case map](../../reports/2026-11-26_wired_bench_20_case_map.json) and the current inventory reproduced a false pass.

| Check | Result at the reviewed revision |
| --- | --- |
| Operation mappings / individual overrides | 57 / 0 |
| Rows / strict problems | 626 / 0 |
| Labels after expansion | 356 PASS, 267 NOT_RUN, 3 REFUSED |
| Read decoder choices inheriting PASS | 12, including `read_state:AlarmCode.OVERVOLTAGE` |

Reproduce from the repository root and inspect the `read_state` index rows in the output.

```powershell
$output = New-TemporaryFile
python scripts/coverage_matrix.py --cases docs/reports/2026-11-26_wired_bench_20_case_map.json --strict --json $output.FullName
(Get-Content -Raw -LiteralPath $output.FullName | ConvertFrom-Json).rows |
    Where-Object { $_.id -eq "read_state" -and $_.key -like "index *" } |
    Select-Object key, verdict, level, case
Remove-Item -LiteralPath $output.FullName
```

The normal K1 state read on image H cannot establish that overvoltage was observed. The [inventory check](../../../scripts/check_ess_operations.py#L401-L408) already treats these choices as untested on hardware. Adding method 18 to the older 625 rows produced 626. Its inherited D15 exclusion describes the old image only. Keep [later evidence](../../reports/2026-12-01_standalone_05_homing.md) separate. A synthetic unknown map key also escaped strict validation. The [matrix tests](../../../test/coverage_matrix_test.py#L48-L52) cover structural mapping. Strict mode requires a case or exclusion only on field rows. The schema limits REFUSED to whole unsupported operations and has no indeterminate verdict.

**Recommendation.** Keep the November files immutable. Validate the new map and companion table together. Key evidence by stable procedure, variant, case and step. Require drive, firmware, image, observation level and a report or raw record for each credited effect. Allow shared evidence only for explicitly enumerated observations. Preserve historical, failed, indeterminate, blocked and refusal results separately. Add failing fixtures for an unknown key, missing variant, inherited PASS, wrong image, stale exclusion and refusal credited as an effect. Use synthetic alarm frames for decoder coverage. Leave the corresponding physical event unobserved until independently evidenced.

### A03 · Give every gap a current owner — 01

The [operations ledger](../../reference/ess_rs_operations.json) has 221 register records, 135 choices and 57 operations. Expanding operations misses separate gap entries, 15 host routes, helper groups such as input start and variants within a command. The [four gap entries](../../reference/ess_rs_operations.json#L3143-L3203) use bare owner numbers from earlier campaigns. Three predate the wired set (`5293fbd` and `337fe63`). The [checker](../../../scripts/check_ess_operations.py#L431-L437) accepts numbers through 27. They cannot identify the intended stage in this set.

| Ledger owner value | Recommended stage | Keep visible |
| --- | --- | --- |
| `14` | [04](04_homing.md) | Four collision homing methods with unresolved encoding or trajectories |
| `12` | [04](04_homing.md) | Partial offset writes, independent versus combined staging |
| `18` | [08](08_tuning.md) | Earlier collision registers and unproven aliases |
| `09` | [02](02_stops.md) | Interrupt and retrigger evidence |

Cross-check the 11 unresolved choices, including the seven raw DIP bits versus five physical switches in [09](09_persistence.md). Separate the unsupported `io_custom2_unresolved` operation and the `AuxiliaryCommand.INVALID` metadata from selectable values. Account for the absence of a supported serial record start or torque command without inventing either. Assign the partial motion, auxiliary and offset write fields explicitly. Fail reconciliation if any mandatory route, helper, prose-only feature or disputed choice lacks a current owner and test or evidence requirement. Keep the old IDs for traceability.

## Require proof from an upper firmware caller

### A04 · Separate installed procedures from example capabilities — 01, 02, 04, 06, 07

[Installation](../../../CMakeLists.txt#L318-L324) exports the library and public headers. [ProbeApp](../../../examples/probe_cli/ProbeApp.h#L313-L326) additionally exposes application sessions. A console route in the ledger can conceal device rules a second firmware would have to reconstruct.

| Concrete gap | Recommended change and acceptance test |
| --- | --- |
| [ParameterWriteApp](../../../examples/probe_cli/ParameterWriteApp.h#L3-L18) implements no-start JOG setup and exact velocity and homing restores. The [velocity](../../reference/ess_rs_operations.json#L970) and [home](../../reference/ess_rs_operations.json#L1292) restore entries rely on generic codec calls. [JOG setup](../../reference/ess_rs_operations.json#L925-L961) shares an entry with `prepareVelocity`, which includes a trigger. | Expose the missing typed parameter-only builders, checked readback or bounded sequence for `0x001D/3` and `0x0031/6`. Prove setup and restore emit no start, reject a stale or wrong-axis source, retain mismatch and lost-ACK uncertainty, and require a fresh read before reuse. Keep snapshot retention in the owner. |
| [Position.h](../../../include/MotorControlRS/profiles/ess_rs/Position.h#L66-L84) supplies stage-only builders. [PositionStageApp](../../../examples/probe_cli/PositionStageApp.h#L114-L180) demonstrates the comparison and readiness for stored use. | Prove a package-only caller can stage, check the exact profile, bind `USE_STORED` and invalidate it after drift. Add only a missing drive-specific check. Keep caching and reservation outside the driver. |
| [InputStart](../../../include/MotorControlRS/profiles/ess_rs/InputStart.h#L1-L14) observes motion. [InputStartApp](../../../examples/probe_cli/InputStartApp.h#L245-L274) contains selector, record and mode admission. The ledger groups the observer with arm and disarm. | Inventory setup, eligibility, external edge, attribution and disarm separately. Expose reusable validation for ESS mode, terminal functions, selected record and expected effect. Test stale selectors, unreachable records, unsupported modes and failed ON. An observer accepting a sample grants no permission to trigger. |

Use one indexed operation or existing typed primitives wherever they already express the rules. Reuse them in the examples. Keep pin maps, peer isolation, dead-man wiring, relay budgets and local speed caps in the owner. No caller should need example-private headers, CLI text, raw register construction or guessed eligibility flags to perform a supported procedure.

### A05 · Make the integration test finish the operation — all stages

The [package consumer](../../../test/installed_consumer/main.cpp#L447-L477) exercises useful boundaries, including stop ACK then cancel and move staging then cancel. These paths alone cannot demonstrate a complete service loop. [Stage 12](12_qualification.md) checks packages too late to detect a newly introduced example dependency.

**Recommendation.** Extend the [existing installed and source consumer tests](../../../test/installed_consumer/CMakeLists.txt) for each affected stage. Drive one successful transaction sequence and one relevant failure per distinct procedure through public headers. Parameterize variants. Use supplied time and deterministic replies. Show actual sources for prerequisites, operation ID, target and configuration generations, step matching, waits, deadlines, cancellation, terminal result extraction and invalidation. Check both the return of `advance*` and the retained outcome. A copied terminal result must survive release. Test a late prior reply, expired facts and a lost write response with zero replay. Run both C++11 and C++17.

**Handoff evidence.** Compare both sibling checkouts read-only at stage 01 and again at 12.

- FieldCore-node `da73fddf` pins v1.0.0 in `config/build_profiles.json:139`. `src/devices/rs485_motor/Rs485MotorModule.cpp:175–207,266–294` uses reads, relative and absolute moves and stop. Check `src/rs485/Rs485Task.cpp` and `test/host/rodtester/motor_runtime.cpp` for stop priority and uncertain execution. Record minimum versions for new calls.
- MachineCore `1eec899`, `docs/s3-modbus-master.md`, MC-D053, cites 1.1.0 as a reference for a planned target with drive-local moves, ramps, homing and bounded JOG. Treat it as design input. There is no tested adapter here.

For each family publish entry points, prerequisite sources, units, timing and buffer bounds, writable effects, completion evidence, failure outcomes, required stop service and facts invalidated by configuration, reset or restart. Keep product changes outside this set.

## Close specific procedure gaps

### A06 · Give ordinary reads, units and moves an owner — 01, 02, 08

[02](02_stops.md) concentrates on anomalies. The [axis contract](../../axis_contract.md#verification-requirements), [move prerequisites](../../../include/MotorControlRS/profiles/ess_rs/Position.h#L90-L112) and [pair backlog](../../backlog.md#L484-L490) need positive paths alongside the failure investigations.

- **01** should map probe, identity, configuration and each state block to known and unknown raw values, signed feedback, freshness and partial failures. Prove malformed responses leave outputs unchanged and counts cleared.
- **02** should exercise relative, absolute and wrapped paths, both signs, exact rounding and range, command subdivisions versus encoder counts, turns, degrees, radians and configured travel. Include missing scale, reference where required, stale generation and overflow before TX. Keep native relative motion usable without a machine origin. Exercise `WRITE_ALL`, `VERIFY_AND_UPDATE` and `USE_STORED`, including an asymmetric `0x0024/2` witness, drift, failed restore and D22 order-1 write refusal. Leave unwitnessed pair atomicity open.
- **08** should verify how direction, subdivision and ordinary start speed `0x0020` affect subsequent moves. Record scaling, activation, saved state and when qualification must be renewed. Readback alone cannot establish the speed relation. Keep `0x0130` separate. Cross-check native units, axis, reads, position and start-speed suites against bounded free-shaft checks. Loaded linear travel remains deferred.

### A07 · Separate stop observation, settling and reference validity — 02, 03, 11

[Actions.cpp](../../../src/profiles/ess_rs/Actions.cpp#L63-L69) can mark a stop observed on RUNNING clear. FieldCore's `Rs485MotorModule.cpp:41–42` maps an observed stop to `ConfirmedStopped`. Input-start observation also considers speed. [Group measurements](../../reports/2026-12-14_group_stop_settling.md) show why a single cleared flag is insufficient for a stronger claim.

Require a contract and tests for ACK only, lost reply, RUNNING clear with nonzero speed, drifting position and consecutive fresh zero-speed stable samples. Report the exact flag evidence, settled drive feedback and physical observation separately. Preserve the interrupted operation's uncertainty. Specify when an absolute reference becomes unusable and how the caller can establish it again. Flag the integration risk in the handoff.

Keep Q05 creep, the later 8–10 count discrepancy after R2, HW-14 overshoot and missing HW-01/Q04 supply evidence separate. Keep K-01 exact. Add I3K, I3N and I1R to the [interrupt controls](../../../scripts/bench_scenarios.py#L3362-L3364). Test an already ended original and a missed RUNNING interval. Keep N05 stored retrigger ACK-only until staging isolation and both outcomes can be attributed. Keep the 50,000 increments/s application default distinct from the 200 kHz pulse specification. No relaxed endpoint tolerance, automatic release or retry.

### A08 · Include position clear and scope readiness — 03

[03](03_actions.md) omits explicit position clear. The [action guide](../../ess_actions.md#L477) says unrun while [standalone 18](../../reports/2026-12-09_standalone_18_application_api.md#L141) records 3961 → 0. Reconcile the live guide and require a dedicated case for `0x002D = 0x0031`. Check both position words, lost reply, stale staged move, revoked qualification and invalidation of dependent reference and limit facts. A device counter reset establishes no machine origin.

Reconcile hardware p. 12 and the guide's alarm advice with [wired 16](../../reports/2026-11-19_wired_bench_16_alarms_and_failures.md) for Err5 on the observed revision only. Test the [owner's 1000 ms margin](../../../examples/probe_cli/ProbeApp.h#L32-L39) from accepted enable or alarm-clear bytes, including silence. Publish first effective start by start type. E1S covers position only. Keep Y0 brake signal, RELEASED, lock delay and mechanical effect distinct.

### A09 · Prove renewed homing and resolve the overlap dependency — 04, 05

[04](04_homing.md) identifies H10, but [InputStart.cpp](../../../src/profiles/ess_rs/InputStart.cpp#L132-L149) records the final HOMED bit and [reports HOMED](../../../src/profiles/ess_rs/InputStart.cpp#L323-L333) after an observed change. This does not establish a renewed reference. The [example](../../../examples/probe_cli/InputStartApp.h#L823) refuses function 11 staging today.

Require a typed setup-only path without the serial home bit (`0x0027` bit 4), verified readback, freshness, one external trigger, independent stop and disarm. Exercise old HOMED high, motion then high, position change without renewal, delayed clear and a short stop between polls. Withhold a new reference without a renewed witness. O7h's roughly 12.7 ms Y0 pulse for method 35 explains a serial observation limit. It cannot certify every run.

Track all 31 admitted methods and each applicable auxiliary separately. Reconcile the [stale auxiliary-7-only description](../../reference/ess_rs_operations.json#L3949) and [guide](../../ess_homing.md#L239-L242) with [the actual checks](../../../src/profiles/ess_rs/Homing.cpp#L93-L105) and [H8/H9](../../reports/2026-11-19_wired_bench_12_switch_homing.md). Preserve the order-independent zero case where allowed, order 0 combined `0x0031/6` for qualified nonzero offsets, method 35 auxiliary 6 and the moving method 20 evidence. Do not extrapolate to isolated offsets, order-1 pairs or real switches. Preserve method 18's measured positive-limit result. Assign [05](05_terminals.md) the shared interlock proof before H10/D0 overlap trials, or move that proof earlier. Reflect the case dependency in the sequence without blocking independent serial cases.

### A10 · Distinguish device timing, fixture margins and refused limits — 05

“Keep the 10 ms requirement” is ambiguous. Hardware p. 9 uses both >10 ms in prose and ≥10 ms in the drawing. A3 saw 3/3 starts at 10 ms under its conditions. A3n was inconsistent at 8–9 ms. [The ordinary arm route](../../../examples/probe_cli/InputStartRoute.h#L18-L20) requires 20 ms. Keep that margin, test rejection at 19 and admission at 20 with all other facts valid, and record actual edge bounds. Account separately for the PT selector setup and hold of 5 ms on each side in function p. 23 and additional host margins.

L5b needs a held physical limit and second ON. S5 has a different obstacle. [Stationary admission](../../../examples/probe_cli/InputStartApp.h#L189-L192) requires soft limits disabled and [the observer](../../../src/profiles/ess_rs/InputStart.cpp#L92) treats limit evidence as a fault. Test each refusal with zero trigger, preserve L5a and S3/S4/S6 controls, and identify the exact proof for any newly admissible path. Never disable a limit to obtain a result. Separate input 11 from the disputed output function 11. Leave unwitnessed Y1 effects open.

### A11 · Correct the PT failure and turn designs into cases — 06

[06](06_position_records.md) says record 1 reads zero. The [failure](../../ess_segments.md#L343-L356) concerns its shared PT/PV **starting speed** at `0x0130`. Its PT target has successful evidence. Compare slots 2 and 16 and retain the mismatch. Function p. 77 gives ±180 rpm. [The setter](../../../src/profiles/ess_rs/DriverSettings.cpp#L724-L734) supports 0–180. Test unsupported −1 and out-of-range 181 with zero TX. The negative encoding remains unresolved.

Test 16 storage slots, eight reachable with three selectors and four with two plus dead-man. Keep signed PT ±0x0FFFFFFF at order 0 separate from signed PV ±3000 rpm. [The observer](../../../src/profiles/ess_rs/InputStart.cpp#L174-L182) accepts mode 1 for both functions 7 and 12. The [PT arm](../../../examples/probe_cli/InputStartApp.h#L454-L463) correctly refuses absolute PT after P2 showed displacement. Require distinct admission and interpretation tests. P2r proves refusal only. Keep P11 and P9s signed controls. Require executable bounded P4/P6/P7 trials when admissible, otherwise name the missing interlock or measurement. A design alone leaves the case open.

### A12 · Cover velocity service and link loss as driver obligations — 02, 07, 10

[07](07_velocity.md) emphasizes terminal starts. [Velocity.h](../../../include/MotorControlRS/profiles/ess_rs/Velocity.h#L34-L40) makes finite serial duration a caller service obligation. Test both stop policies, ramp rounding, setup consuming the duration, missed service, cancellation, retained `needsStop` and rebinding only an unsent stop. Extend [the recovery test](../../../test/velocity_app_test.cpp#L616-L648) to deadline −1, exact and +1 µs for wb18 F2.

Assign moving-loss analysis to G2 stage 07 with 02's stop rules. [10](10_transport.md) is G1. Use simulation and [existing records](../../backlog.md#L1083-L1122). Drive 4 kept running through 60.7 s of silence and during L2 at 60 rpm. Neither a watchdog nor a universal absence of one is established. Preserve the current prohibition on reset while moving.

[J4, PV2 and PV5](../../../scripts/bench_velocity.py#L93-L114) are unrun entries. PV5 also conflicts with [arm admission](../../../examples/probe_cli/InputStartApp.h#L607-L614). Mixed PT/PV requires edge mode, which requires a different dead-man layout. Prove refusal before trigger until an independently bounded end exists. Include PV3n as a negative-speed edge control. Retain the first ignored PV6 start after L1 and the A11e failure separately from later successes. No hidden second pulse.

### A13 · Expose the difference between typed settings and bench admission — 08

[08](08_tuning.md) needs two columns for each change. [Core controls](../../../test/control_settings_test.cpp#L107-L125) admit encoder changes and [driver settings](../../../src/profiles/ess_rs/DriverSettings.cpp#L448-L485) validate independently qualified mode/current tuples. [Example candidates](../../../examples/probe_cli/SettingCandidates.h#L52-L65) are narrower. Document caller-supplied evidence and test the core and example decisions independently, including intermediate current states, filter starting value, thresholds, stale D7 source and exact restoration. Preserve raw algorithm 3 and collision 0/0. Keep T12 hunting excluded and T14 read evidence separate from write permission or aliases. Defer loaded tuning effects.

### A14 · Demonstrate the commissioning handoff without claiming restart — 09

Specify [the route contract](../../../include/MotorControlRS/profiles/ess_rs/Communication.h#L60-L114) as one explicit write and at most two confirmations. Exercise old versus new echo, exhausted confirmations, owner-controlled tuple changes and lease expiry before dispatch. Preserve unknown execution. Test the [save quiet interval](../../../include/MotorControlRS/profiles/ess_rs/Persistence.h#L115-L121) through `writeEvidence.deliveredUs + SAVE_QUIET_US` (two seconds), including a lost reply after possible execution. Separate RAM readback, saved state and effective state after an independently witnessed motor restart.

[The example](../../../examples/probe_cli/PersistenceApp.h#L163-L166) cannot supply that restart witness and the partial 15-word snapshot cannot authorize factory restore. [The runner](../../../scripts/bench_persistence.py#L239-L263) provides S0 as the non-changing control. Test simulated restart, missing backup and application refusal. Retain [JOG setup inside the lease](../../backlog.md#L1196-L1207) as an explicit dependency of the restart procedure. Keep restart-dependent live cases deferred.

### A15 · Publish usable framing constraints — 10

Translate the [transport review](../../reference/15_ess_transport_reaudit.md) and [reference timing](../../../examples/common/HostSerial.h#L41-L78) into a caller table by tuple. Separate standard RTU rules, measured first replies and policy. D17/D20 use a 35-bit first-reply allowance at 115200 on reviewed formats and 38400 8N1. Keep full t3.5 admission and closure, actual TX completion, RX bounds and ambiguous interval rejection. The consumer must qualify its own adapter.

Exercise 13-, 15- and 21-byte FC10 requests through authorized procedures or offline traces. Leave [independent electrical timing](../../backlog.md#L1048-L1070) deferred. Keep live motion out of G1. Exercise five-byte exceptions with the existing read-only examples 3, 5 and 6. Only 5 returned the documented exception. Preserve F9/E5, RX loss and passive-copy pressure as distinct cases. Check D2 and D3 independently, including late replies and indistinguishable duplicate responders. Keep the [bench exclusions](../../ess_communication.md#L40-L43) for 0, 3, 6, 16, 131, 134 and 144 separate from the core unicast range 1–247.

### A16 · Keep shared-bus proof per drive — 11

[11](11_bus.md) needs explicit failure assertions for the [example group owner](../../../examples/probe_cli/ProbeApp.h#L840-L882). Extend [group tests](../../../test/group_app_test.cpp#L398-L423) to demonstrate zero starts on a staging mismatch, no later starts or replay after an uncertain start, result reservation, copy before release and invalidation on a member change. Report an independent stop outcome per affected drive. Separate the three physical members from the software capacity of 15. Keep broadcast NO-GO. Group scheduling and synchronization remain consumer decisions.

## Resolve before the final live campaign

### A17 · Repair the K1/K2 restoration and verdict rules — COMMON, 12

**Block live soak until the selected route passes an offline cleanup test.** [COMMON](COMMON.md#L65-L67) requires same-drive restoration before selection changes or flashing. The existing tools cannot be presumed to meet that rule.

| Route | Conflict | Recommended proof |
| --- | --- | --- |
| [K1 wired soak](../../../scripts/bench_soak_wired.py#L29-L45) | `0x0021/5` is restored at the end. Restoring it revokes the start-speed relation used by group moves. | Prove restoration before switching targets and a supported way to re-establish qualification before reuse. Check each group member. If no valid route exists, block that mix. Never clear a guard just to continue. |
| [K2 stress](../../../scripts/bench_stress.py#L553-L566) | Selection forgets saved profiles. [Home preparation](../../../scripts/bench_stress.py#L1037-L1049) can change auxiliary to 7. | Pin before-values and verify exact per-drive cleanup on success, abort and driver change. Cover home, auxiliary, velocity, JOG, profiles and subdivision where touched. Name skipped cases and fail cleanup on a missing restore. |
| [Workload and verdict](../../../scripts/bench_soak_wired.py#L664-L671) | `--case-id K2` labels a wired run. It does not select the historical K2 mixes. A case limit, headroom or relay budget can end a short run with exit 0. | Test that a short, relabeled, interrupted or incomplete mix cannot earn full-duration credit. Match case composition, active time and end reason to the approved plan. |

Spell out [wired 20](../../reports/2026-11-26_wired_bench_20_soak_regression_closeout.md#L13-L23) in [12](12_qualification.md). K1 requires at least eight active hours in bounded segments. K2 uses `bench_stress.py --mix standard` and `--mix extended` for one hour each. Verify baseline and restored state per segment, relay totals, trace capacity, memory and image identity. Distinguish HW-12 USB stalls from the [host stall](../../reports/2026-12-14_soak_host_stall.md). Reconcile the [old moving-reset description](../../bench_scenarios.md#L467-L470) with the [guarded runner](../../../scripts/bench_stress.py#L805-L837). Preserve B08v versus staged B08 and IDF B12 versus Arduino coverage separately.

## Recommended order and exit decision

1. **In stage 01**, resolve A01–A03 and specify the installed test in A04–A05. Publish the mandatory list with a single stage owner for each gap.
2. **During 02–11**, implement the missing typed procedures and tests alongside A06–A16. For each new admission retain the negative controls, run the focused real-drive case and a short regression, then verify restoration. A blocked measurement leaves independent software work available.
3. **Before 12**, prove A17 offline. Reconcile the frozen list against actual package tests, both example frontends and named image-specific evidence. Publish separate counts for callable procedures, tested refusals, hardware effects, outstanding defects and deferred measurements. Carry mandatory gaps forward. Claim only the exact tested subset until they close.

## Audit checks

Reviewed source, callers, tests, [drive references](../../reference/16_ess_driver_reaudit.md), [transport references](../../reference/15_ess_transport_reaudit.md) and selected original ESS pages, including function pp. 23, 27, 29, 70, 75 and 77 and hardware pp. 9 and 12. The existing local build trees passed 179/179 native and Python tests, 3/3 installed-consumer tests and 3/3 staged-source consumer tests. The matrix reproduction above is offline. No firmware was flashed, no drive was operated and neither consumer repository was changed or tested. These results establish the starting point only.
