# ESS driver audit, reviewed

19 December 2026 · MotorControl-RS 1.2.0 · [Original findings at 71c7dc6](https://github.com/janhavelka/MotorControl-RS/blob/71c7dc6ffca8783475eaed6557cc6c836a416b34/docs/prompts/ess_driver/audit.md)

**The strict matrix can award hardware credit without matching evidence
(A02). A soak can exit successfully after zero cases (A17).** Both results
reproduced offline. The other confirmed issues concern the action and
homing guides.

| Decision | Original findings | Effect on the plan |
| --- | --- | --- |
| [Remove from new work](#filtered-out-as-new-work) | A01, A07, A13–A16 | The scope expansion lacks a requirement. Existing contracts, tests or assignments cover the other five. |
| [Retain](#confirmed-corrections) | A02, A08, A09, A17 | Check evidence per choice, reconcile two guides and verify cleanup and workload before a new soak. |
| [Narrow](#findings-retained-with-narrower-scope) | A03–A06, A10–A12 | Keep specific gaps and clarifications. Reuse existing tests and avoid duplicating owner logic in the library. |

This review covers all 17 findings under the [execution contract](COMMON.md).
The [12 stages](README.md) remain pending. The [dependencies](SEQUENCE.json),
drive limits, existing refusals and dated test results stand.

## Confirmed corrections

### A02 · Strict validation accepts unsubstantiated choice results · 01, 12

[Stage 01](01_coverage.md) explicitly asks for this check. The gap is in
[what the script verifies](../../../scripts/coverage_matrix.py#L33-L76).
It copies operation defaults to every field, choice and route. A verdict
other than NOT_RUN needs a case. Strict mode adds a check for missing
cases or exclusions only on field rows. Reproduce offline from the
repository root with the [November map](../../reports/2026-11-26_wired_bench_20_case_map.json).

```powershell
$output = New-TemporaryFile
python scripts/coverage_matrix.py --cases docs/reports/2026-11-26_wired_bench_20_case_map.json --strict --json $output.FullName
(Get-Content -Raw -LiteralPath $output.FullName | ConvertFrom-Json).rows |
    Where-Object { $_.id -eq "read_state" -and $_.key -like "index *" } |
    Select-Object key, verdict, level, case
Remove-Item -LiteralPath $output.FullName
```

| Offline check | Result at 71c7dc6 |
| --- | --- |
| 57 operation entries, zero individual overrides | 626 rows, zero strict errors. 356 PASS, 267 NOT_RUN, 3 REFUSED. |
| All 12 `read_state` choices | Inherited drive-reported PASS from K1 on image H, even `AlarmCode.OVERVOLTAGE`. The case only cites routine state reads. |
| Add unused key `read_state:bogus` to that map | Zero strict errors. |
| Supply only `ID:record` exclusions for all 436 field rows | Zero strict errors with 123 choices and 67 routes unmapped. |

The [inventory checker](../../../scripts/check_ess_operations.py#L401-L408)
correctly withholds hardware activation credit for those 12 decoder choices.
Some states may have occurred. The aggregate label cannot tell which.
The only key added since the [625-row snapshot](../../reports/2026-11-26_wired_bench_20_coverage_matrix.md)
is method 18. Its inherited D15 exclusion concerns the old campaign.
[Later method 18 evidence](../../reports/2026-12-01_standalone_05_homing.md)
belongs to its own image.

Validate the new map and companion table together. Reject unknown keys,
missing variants, stale exclusions and credit without a matching
observation, drive, firmware, image and record. One case can support several
explicit observations. The current schema restricts REFUSED to unsupported
operations and lacks an indeterminate verdict. Preserve those distinctions
per variant outside the schema where necessary. Keep November records intact.

### A08 · Position clear and Err5 contradict the guide · 03

[Stage 03](03_actions.md) omits position clear. Function pp. 26 and 71
give `0x002D = 0x0031`. The [guide says NOT RUN](../../ess_actions.md#L477-L480),
yet [standalone 18](../../reports/2026-12-09_standalone_18_application_api.md#L129-L171)
records 3961 → 0 on drive 4, image U, run `g2p_b`, with qualification
revoked. The earlier zero-to-zero trial could not establish a change.
Credit the witnessed counter clear only. It establishes no machine origin.
[Action tests](../../../test/actions_test.cpp#L376-L413) and
[owner tests](../../../test/move_app_test.cpp#L865-L924) already cover
both words, lost replies and reference invalidation. On accepted TX the
[owner invalidates the axis](../../../examples/probe_cli/ProbeApp.cpp#L3941-L3952).
That [clears host soft-limit knowledge and advances the generation](../../../src/Axis.cpp#L491-L501).
The [stage check](../../../examples/probe_cli/PositionStageApp.h#L235-L246)
requires the current generation. A targeted regression could connect those
steps after a clear.

[The same guide](../../ess_actions.md#L29-L30) rules out clearing faults
marked for a power cycle, then [records an exception](../../ess_actions.md#L398-L400).
Hardware p. 12 specifies re-power for Err5. [Wired 16](../../reports/2026-11-19_wired_bench_16_alarms_and_failures.md)
observed serial clearing of alarm 5 on the tested revision. Retain both
facts without generalizing recovery. Stage 03 already covers the configurable
1000 ms margin, silence and missing start types. The [owner starts its wait](../../../examples/probe_cli/ProbeApp.cpp#L3953-L3962)
at the first service that sees accepted TX. [E1S](../../reports/2026-12-15_existing_bench_leftovers.md)
measured input-started position from the enable ACK on a separate image.

### A09 · Homing descriptions are stale · 04

The [route description](../../reference/ess_rs_operations.json#L3949)
requires stored auxiliary 7 and zero offset. The [admission section](../../ess_homing.md#L239-L242)
also restricts nonzero offsets to method 35. Both conflict with the
[moving-method section](../../ess_homing.md#L417-L437), [core checks](../../../src/profiles/ess_rs/Homing.cpp#L87-L105)
and [owner](../../../examples/probe_cli/QualificationApp.h#L54-L72).

- Moving methods admit qualified choices 0–11. [H8/H9](../../reports/2026-11-19_wired_bench_12_switch_homing.md)
  exercised method 20. Method 35 admits auxiliary 7 with a zero offset
  or auxiliary 6 with offset qualification.
  [Nonzero offsets](../../../src/profiles/ess_rs/Homing.cpp#L239-L251)
  require order 0 in `0x0031/6`. A zero pair is order-independent, though
  interpreting the endpoint can still require order 0. No isolated offset
  write follows from function pp. 20, 72–73.
- The [input observer](../../../src/profiles/ess_rs/InputStart.cpp#L124-L149)
  latches HOMED at the first stationary completion sample after a change.
  It cannot establish renewal from an old high bit. [Serial homing](../../../src/profiles/ess_rs/Homing.cpp#L417-L432)
  checks a low-to-high transition, activity for moving methods and then the
  coordinate. The roughly 12.7 ms O7h observation was a Y0 pulse. It
  cannot establish the duration of a HOMED register transition.
- [Stage 04](04_homing.md) already requires a renewed witness, all 31
  admitted methods and a feasibility check for H10 staging without a
  serial start. The function 11 arm route
  [remains refused](../../../examples/probe_cli/InputStartApp.h#L823).
  If evaluating it, test HOMED already high and a delayed clear. [D0 and H10](../../archive/prompts/ess_wired_bench/12_switch_homing.md#L129-L139)
  assign X3 differently. Require interlock proof for actual overlaps.
  A blanket dependency on stage 05 is unwarranted.

### A17 · Soak restoration and campaign credit need separate checks · 12

[COMMON](COMMON.md#L62-L68) requires restoration before changing drives
or flashing. [Stage 12](12_qualification.md) already asks for durations,
resource limits and per-segment baselines. The named tools leave three
specific gaps.

| Route | Verified behavior | Before counting a new run |
| --- | --- | --- |
| K1 wired soak | [Velocity and PT](../../../scripts/bench_soak_wired.py#L383-L429) have in-case cleanup. [Per-case checks](../../../scripts/bench_soak_wired.py#L442-L453) cover I/O and state. Profile restoration runs [at session end](../../../scripts/bench_soak_wired.py#L737-L740). | Show how each changed `0x0021/5` profile returns to baseline before switching targets. An [accepted candidate write or start-speed drift](../../../test/group_app_test.cpp#L958-L1014) can revoke the relation. An unchanged candidate alone does not. [Group members](../../../examples/probe_cli/GroupApp.h#L12-L17) cannot supply a replacement relation. Prove requalification before reuse. |
| K2 stress | [Selection forgets saved profiles](../../../scripts/bench_stress.py#L552-L569). [Home preparation](../../../scripts/bench_stress.py#L1037-L1049) can set auxiliary 7. [Optional subdivision restoration](../../../scripts/bench_stress.py#L1406-L1409) runs on clean exit. | Verify exact per-drive cleanup of changed fields on success, abort and selection change. The [stress guide](../../bench_scenarios.md#L467-L474) still describes a moving reset. The [runner checks standstill](../../../scripts/bench_stress.py#L805-L837). |
| Workload and verdict | With default [case selection](../../../scripts/bench_soak_wired.py#L313-L323), both labels selected the same 14 wired cases offline. A simulated [storage limit](../../../test/bench_soak_wired_test.py#L115-L133) ended both loops with zero cases and return code 0. The [local verdict](../../../scripts/bench_soak_wired.py#L750-L776) can say PASS on a short segment. | Check the restoration report, actual mix, skipped cases, active time, end reason and image separately. The process exit code does not incorporate the returned `check_run` report. |

For a [wired 20](../../archive/prompts/ess_wired_bench/20_soak_regression_closeout.md#L184-L185)
comparison, K1 specified at least eight hours and K2 two hours across two
mixes. [Image H](../../reports/2026-11-26_wired_bench_20_soak_regression_closeout.md#L13-L23)
ran 8.53 h in five segments and one hour each of `bench_stress.py --mix standard`
and `--mix extended`. A wired `--case-id K2` changes the label only.
Prove cleanup offline for the selected mix before using it live. Exclude
a mix that cannot meet COMMON. These findings do not invalidate historical runs.

## Findings retained with narrower scope

### A03 · Map four historical owners to current stages · 01

The [operations ledger](../../reference/ess_rs_operations.json#L3143-L3203)
has four gaps. Its [checker](../../../scripts/check_ess_operations.py#L431-L437)
allows owner numbers through 27. The matrix expands only operations.
[Stage 01](01_coverage.md) already requires a current owner. Preserve the
old IDs and use this crosswalk when reconciling the inventory.

| Gap | Historical owner | Current stage | Limit |
| --- | --- | --- | --- |
| `homing_methods_remaining` | 14 | [04](04_homing.md) | Function p. 72 lists −1 to −4 without a proven wire encoding and trajectory. |
| `homing_nonzero_offset` | 12 | [04](04_homing.md) | Combined staging has evidence. Isolated offsets and order-1 writes remain refused. |
| `earlier_collision_access` | 18 | [08](08_tuning.md) | Function p. 73 leaves access unspecified. T14 gives read evidence only. |
| `position_interrupt` | 09 | [02](02_stops.md) | Stored retrigger acknowledgement leaves staging isolation and both outcomes unresolved. |

The checker counts 221 records, 135 choices, 57 operations and 15 host
routes. Its 11 unassigned choices are the four collision methods and seven
raw DIP bits (function p. 68). Hardware p. 11 shows SW1 termination and
SW2–SW5 addressing. [Photos](../../reports/2026-12-09_owner_session_3.md#L118-L123)
confirm the physical settings on drives 1, 2 and 4. Carry the remaining
raw-bit interpretation into 09. Host routes and
helpers need traceability without counting each as a drive command.
[The inventory](../../ess_api_cli_coverage.md) distinguishes unsupported
output function 11 from input function 11. `AuxiliaryCommand.INVALID` is
metadata (function p. 71). Torque motion has no documented command.
Function p. 13 specifies external triggers for PT/PV.

### A04 · Separate parameter-only setup from motion · 01, 04, 07

Function pp. 18 and 20 separate parameter writes from serial starts.
[ParameterWriteApp](../../../examples/probe_cli/ParameterWriteApp.h#L3-L18)
implements JOG setup and exact velocity or home restoration via generic
FC10 and FC03 calls. The [ledger](../../reference/ess_rs_operations.json#L925-L980)
groups the JOG setter with `prepareVelocity`, whose sequence includes a
start. The installed package supplies [typed reads](../../../include/MotorControlRS/profiles/ess_rs/Reads.h#L233-L247).
The no-start procedure and snapshot checks live in the example.

For a concrete caller, check setup and readback of `0x001D/3` or `0x0031/6`
without writing `0x0027`. Check wrong binding and readback mismatch.
After unknown execution require a fresh read before reuse. Never automatically
replay an uncertain write. Reuse [owner tests](../../../test/home_app_test.cpp#L1422-L1495).
Add a typed operation only for a demonstrated gap. Retaining a
snapshot, isolating peers and controlling outputs belong to the owner.

[Position](../../../include/MotorControlRS/profiles/ess_rs/Position.h#L66-L84)
already has profile builders and a checked parser. Ordinary `USE_STORED`
depends on caller evidence. [Native interruption](../../../src/profiles/ess_rs/Position.cpp#L198-L212)
adds explicit binding checks. [InputStart](../../../include/MotorControlRS/profiles/ess_rs/InputStart.h#L1-L14)
observes samples. [Arm admission](../../../examples/probe_cli/InputStartApp.h#L245-L274)
checks the layout and selection. Describe these boundaries before proposing
any move of validation into the library.

### A05 · Extend the package example only where it adds proof · 01, 12

[Quick verification](../../../scripts/verify.py#L295-L314) already builds
[staged-source and installed clients](../../../test/installed_consumer/CMakeLists.txt)
under C++11 and C++17. The consumer completes [settings transactions](../../../test/installed_consumer/main.cpp#L90-L128)
and parameter reads. The [stop and move examples](../../../test/installed_consumer/main.cpp#L447-L477)
cancel after a stop ACK or after preparing the move setup frame. Existing
native tests exercise full sequences.

For a changed public procedure, demonstrate one terminal success and
one relevant failure through public headers. Check both the event status
and retained outcome. Keep variant tests in the native suites and test
copying results before release in the owner.

The read-only comparison found FieldCore-node `f40862fe` pinned to v1.0.0
in `config/build_profiles.json:139`. `Rs485MotorModule.cpp:175–207,266–294`
uses state/configuration reads, moves and stops. See lines 41–42, 477–479
and 574–593 for the distinction in A07, and `Rs485Task.cpp` and
`test/host/rodtester/motor_runtime.cpp` for priority and uncertainty.
MachineCore `1eec899`, `docs/s3-modbus-master.md` MC-D053, cites 1.1.0 as
design input. Neither comparison qualifies a consumer adapter.

### A06 · Identify the remaining pair and start-speed evidence · 01, 02, 08

[Stage 02](02_stops.md) already asks for relative and absolute moves in
both directions. Cross-reference the [read](../../../test/reads_test.cpp),
[axis](../../../test/axis_test.cpp), [position](../../../test/position_test.cpp)
and [setup-policy tests](../../../test/position_command_test.cpp#L146-L198)
in 01, including wrapped angles and the three setup policies. The [axis contract](../../axis_contract.md#L247-L258) bounds the
radian approximation. Native relative motion can omit an origin. Function
p. 69 describes closed-loop feedback in subdivision units. Signed position
interpretation needs qualified word order and encoding.

Retain the [specific pair gaps](../../backlog.md#L484-L490) for 02,
including an asymmetric `0x0024/2` witness and failed pair restoration.
Modbus Application Protocol §6.12 defines an echo of the start address and
count. It gives no atomicity guarantee. For 08
retain [scaling, activation and persistence](../../backlog.md#L948-L949)
of ordinary position start speed `0x0020` (function p. 70). Its readback
cannot establish the effect. Shared segment start speed is separate.

### A10 · Clarify timing and the two different limit refusals · 05

[Stage 05](05_terminals.md) says to keep the 10 ms requirement. Hardware
p. 9 says greater than 10 ms in prose and at least 10 ms in the drawing.
[A3](../../reports/2026-11-19_wired_bench_09_input_and_serial_starts.md)
observed 3/3 starts at 10 ms on drive 4, filter 2. [A3n](../../reports/2026-12-15_existing_bench_leftovers.md)
saw 3/10 at 8 ms and 5/10 at 9 ms. These trials cannot guarantee a
threshold. [Trigger tests](../../../test/input_start_app_test.cpp#L604-L637)
already reject 19 ms and accept the 20 ms owner minimum. Function p. 23
separately requires PT selector stability 5 ms before and after the trigger.
The [60 ms setup wait](../../../scripts/bench_pt.py#L50-L54) and
[50 ms extra hold](../../../examples/probe_cli/InputStartRoute.h#L31-L35)
are fixture margins.

[L5b](../../reports/2026-11-19_wired_bench_11_limits.md) needs a held
physical limit and a second ON. [S5](../../archive/prompts/ess_wired_bench/11_limits_and_soft_limits.md#L194)
starts from a soft-limit flag. [Function 7 admission](../../../examples/probe_cli/InputStartApp.h#L189-L193)
requires soft limits disabled and rejects an active limit input.
[Tests](../../../test/input_start_app_test.cpp#L530-L534) cover both.
The [observer](../../../src/profiles/ess_rs/InputStart.cpp#L86-L96) treats
soft-limit flags as faults. Both drive responses remain unobserved. Leave
limits in place.

### A11 · Identify the failing word, then separate design from execution · 06

[Stage 06](06_position_records.md) already names `0x0130`. Its later
“Record 1 echoes writes but reads zero” refers only to the **shared PT/PV
starting speed**. [Four writes](../../reports/2026-11-16_unattended_bench_tests.md#L71-L93)
echoed 1, 10, 60 and 180 but read zero. Slots 2 and 16 read back correctly.
[PT target 1](../../ess_segments.md#L53-L62) has separate successful evidence.
Function p. 77 gives ±180 rpm. The [setter](../../../src/profiles/ess_rs/DriverSettings.cpp#L724-L734) admits 0–180 and [tests](../../../test/segments_test.cpp#L113-L125)
already reject −1 and 181. Negative encoding remains unresolved.

The stage already distinguishes 16 storage slots from 8 or 4 reachable
records. Function p. 75 describes absolute selection. The [observer](../../../src/profiles/ess_rs/InputStart.cpp#L174-L182)
can interpret mode 1 for functions 7 and 12. [PT arm](../../../examples/probe_cli/InputStartApp.h#L454-L463)
refuses it after [P2](../../reports/2026-11-19_wired_bench_13_pt_segments.md)
showed displacement. [P2r](../../reports/2026-12-10_wired_bench_21_signed_records.md#L173-L179) proves refusal only.
P4, P6 and P7 are assigned for design and remain outside the [executable case list](../../../scripts/bench_pt.py#L71-L117).
Give them execution credit only after an admitted run.

### A12 · Pin the late-poll recovery boundary · 07, 10

[Finite duration](../../../include/MotorControlRS/profiles/ess_rs/Velocity.h#L34-L40)
starts at admission, including setup. The caller must service the stop.
[Core tests](../../../test/velocity_test.cpp) cover service, cancellation,
ramp handling and rebinding an unsent stop. The [late-poll test](../../../test/velocity_app_test.cpp#L616-L658)
already uses both stop policies and about 1.83 s of noise. Retain
[wb18 F2](../../backlog.md#L1118-L1119) for 07. Test both policies at the recovery
deadline and 1 µs on either side. Distinguish that boundary from `stopDueUs`
and the overall operation deadline. Check stop evidence and no replay.

[Stage 10](10_transport.md) can review [loss during motion](../../backlog.md#L1083-L1112)
offline under G1. Drive 4 continued through 60.7 s of silence and at
60 rpm during L2. This establishes no general watchdog behavior. Keep the
moving-reset restriction. [Stage 07](07_velocity.md) already names J4,
PV2, PV5, the first missed PV6 after L1 and the A11e failure. Function
pp. 29 and 75 require edge mode for mixed PT/PV. The current edge layout
needs a dead-man. [Both PV5 refusals](../../../test/input_start_app_test.cpp#L1668-L1678)
are tested. [PV3n](../../reports/2026-12-10_wired_bench_21_signed_records.md)
is an existing negative-speed control.

## Filtered out as new work

### A01 · Requiring every documented function would expand the agreed scope

[Stage 01](01_coverage.md) already requires a route or explicit exclusion,
native checks, independent bench evidence and an owner for open cases.
[Stage 12](12_qualification.md) keeps missing mandatory cases Partial or
Blocked. The [profile contract](../../profile_contract.md#coverage-ledger)
sets the criteria for claiming full coverage. The [roadmap](../../roadmap.md)
and [project guidance](../../../AGENTS.md) allow a supported subset with
measured limits, refusals and unresolved vendor questions.

Keep a dated inventory of applicable functions, including input-only
procedures and disputed choices. Reconcile changes to that list. A new
implementation still needs a specific caller and acceptance test. The
proposal to implement and exercise every representable combination exceeds
the agreed scope. The three RS20 drives provide no RS10 qualification.

### A07 · Stop observation already has a limited meaning

Function p. 68 defines bit 2 of `0x0007` as RUNNING. After acknowledgement,
[the action](../../../src/profiles/ess_rs/Actions.cpp#L63-L69) can report
a stop whenever that bit is clear. No transition is required. Its [documented result](../../ess_actions.md#L18-L29)
is a drive report. This read covers `0x0006/2` and contains no speed or position.
[Group measurements](../../reports/2026-12-14_group_stop_settling.md)
found nonzero speed reports for up to about 260 ms after RUNNING cleared.
The harness checks repeated zero speed and position stability per drive.
That policy leaves K-01's exact endpoint check intact. Physical standstill
needs independent evidence.

FieldCore calls the clear flag result `ConfirmedStopped`. Its optional reference
renewal also checks fresh feedback and zero speed. Keep that distinction
in the handoff. [Stage 02](02_stops.md) already separates Q05 creep, the
later R2 offset, HW-14 overshoot and missing HW-01/Q04 supply evidence.
[I3K, I3N and I1R](../../../scripts/bench_scenarios.py#L3362-L3364) already
exist and [ran](../../reports/2026-11-29_standalone_03_n05_evidence.md).
N05 remains ACK-only. The 200 kHz input rating on both drawings sets no
serial motion ceiling. The [50,000 increments/s default](../../reports/2026-11-04_stop_normal_rate_ceiling.md)
is application policy.

### A13 · The settings and bench restrictions are already separate

[Stage 08](08_tuning.md), the [control guide](../../ess_control_settings.md)
and [tuning guide](../../ess_tuning.md) distinguish typed requests, narrower
[bench candidates](../../../examples/probe_cli/SettingCandidates.h#L52-L65)
and measured effects. Function pp. 77–79 list algorithms 1 and 2, effective
current and an unmapped `2042h` reference. The drawings give peak current.
The percentage denominator and write access to `0x003B/2` remain unresolved.
Keep algorithm 3 and collision 0/0 raw, T12 excluded and T14 read-only.

The proposed “stale D7 source” rejection is too broad. An [exact restore](../../../test/control_settings_test.cpp#L374-L405)
may use an older pinned read across a binding generation change. The source
ID, drive and timing must be valid. Current admission still needs fresh
facts. The [filter starting-value decision](../../backlog.md#L975-L988)
remains open under 08.

### A14 · Commissioning and restart requirements are already assigned

[Stage 09](09_persistence.md) and the [communication tests](../../../test/communication_test.cpp#L117-L159)
cover one write, up to two explicit confirmation reads, old and new address
echoes, lost replies and unknown execution. [Expired qualification facts](../../../test/communication_app_test.cpp#L399-L414)
prevent dispatch. The [commissioning token](../../../examples/common/RtuBusOwner.cpp#L244-L256)
is released explicitly.

Function pp. 26, 69 and 71 require standstill for save and factory restore,
and a drive restart for baud or format activation. The [two-second quiet interval](../../../include/MotorControlRS/profiles/ess_rs/Persistence.h#L115-L121)
from write result delivery is host policy after possible execution, including
a lost reply. It gives no safe power-off time. [Tests](../../../test/persistence_app_test.cpp)
cover the quiet period and factory refusal. A partial backup remains insufficient.
The [in-session JOG marker](../../backlog.md#L1196-L1207) concerns an in-app
restart witness. The [host witness](../../../scripts/bench_persistence.py#L201-L207)
runs after the session. Restart-dependent live work remains deferred.

### A15 · The RTU limits are already published

[Stage 10](10_transport.md), [host timing](../../host_serial.md#timing-policy-and-limits)
and the [transport review](../../reference/15_ess_transport_reaudit.md)
already separate measured timing from policy. A consolidated table is optional.

- [Modbus Serial Line V1.02](https://www.modbus.org/file/secure/modbusoverserial.pdf)
  §§2.1–2.5.1.1 specify 11-bit RTU characters, two stop bits without parity
  and strict character timers through 19200 baud. Above that the guide recommends
  750/1750 µs. ESS defaults to 8N1 (function p. 69). [D17/D20](../../../examples/common/HostSerial.h#L41-L78)
  allow the first reply after 35 bit times at 115200 on reviewed formats
  and at 38400 8N1. That is less than 3.5 eleven-bit characters. Admission
  and closure still use full t3.5. Electrical timing remains unqualified.
- [Modbus Application Protocol V1.1b3](https://www.modbus.org/file/secure/modbusprotocolspecification.pdf)
  §§6.3, 6.6, 6.12 and 7 define request and response shapes. The proposed
  FC10 cases cover 13, 15 and 21 bytes. Five words also give a 19-byte
  request. Function p. 11 uses vendor exception meanings. Of [three FC03 examples](../../reports/2026-12-10_standalone_09_exception_examples.md),
  only `0x0020/32` returned a five-byte exception (05) on `0x0029`.
  Examples 03 and 06 returned normal frames. Standard code 05 means
  acknowledge, unlike the ESS read overflow.
- Unicast addresses are 1–247. Zero is broadcast. [Bench exclusions](../../../scripts/bench_persistence.py#L190-L198)
  apply when choosing a new address. D2/D3 and late replies are already
  assigned. Identical replies cannot prove a unique responder.

### A16 · Existing group tests exercise the proposed failure paths

[Stage 11](11_bus.md) and the [group tests](../../../test/group_app_test.cpp#L636-L692)
cover staging mismatch with no starts, uncertain start without replay,
suppression of later starts and per-member stop policy. The same suite
checks [invalidation](../../../test/group_app_test.cpp#L779-L861) and
[reservation](../../../test/group_app_test.cpp#L1776-L1912). A separate
test of a copied mixed result after release and slot reuse would strengthen
the example. No result-lifetime defect was demonstrated. Keep the three
physical members distinct from capacity 15 and retain the [broadcast refusal](../../reports/2026-11-13_multi_drive_01_broadcast_acceptance.md).

## Review basis

Page numbers count the cover as 1. The [function manual](../../vendor/Modbus-Series-Bus-Product-Function-Manual-V1.0_1_.pdf)
uses Appendix 2 for ESS-RS. The [hardware manual](../../vendor/ESS23-RS1020_Series_Bus_Integrated_Motor_Hardware_Manual.pdf)
and [RS20](../../vendor/ESS23-RS20_Full_Datasheet.pdf) and
[RS10](../../vendor/ESS23-RS10_Full_Datasheet.pdf) drawings bound hardware
claims. All four originals and the local copies of both
[Modbus specifications](https://www.modbus.org/modbus-specifications) matched
the hashes in [sources.json](../../reference/sources.json).
Local `python scripts/verify.py --mode quick` passed 179/179 native and
Python tests, 3/3 staged-source tests and 3/3 installed-package tests.
The inventory, generated catalogue, promptset and repository checks passed.
These results describe the tested software. Bench statements refer to
recorded RS20 observations (`0x4EEA`, `0x0029`) on the named images.
No firmware was flashed, no drive was operated and neither consumer
repository was changed or tested.
