# Resolve the seven audit findings in one offline pass

You are the implementation lead for MotorControl-RS. Reproduce, fix, test
and independently review the seven findings below in one assignment.
Deliver working changes, regression tests and corrected documentation.
Continue through verification and delivery. A plan alone is insufficient.

## Before editing

1. Read [AGENTS.md](../../../AGENTS.md) and its required references, the
   [project index](../../README.md), [backlog](../../backlog.md),
   [roadmap](../../roadmap.md), [verification guide](../../verification.md),
   [workflow](../../../.github/workflows/verify.yml) and test registration in
   [CMakeLists.txt](../../../CMakeLists.txt). Inspect the current code, callers,
   contracts, tests and relevant original reference pages. Inspect the
   current sibling FieldCore-node read-only, especially `Rs485MotorModule.cpp`,
   `Rs485OwnerTransaction.h` and `ArduinoRs485Backend.cpp`. Record its revision
   and any differences that affect this work. Keep platform and product
   policy outside the reusable core.
2. This is a standalone assignment outside the [ESS queue](../../prompts/ess_driver/README.md).
   Check the [checkout rules](../../prompts/ess_driver/COMMON.md#agentcore-work-and-review)
   and the actual runner state. A paused or quota-limited runner still owns
   its checkout. Leave its work, pending commits, branch, selection and queue
   untouched. While it owns this checkout, restrict work to read-only review
   and report the handoff needed before edits. Never stop or restart it here.
   Do not add this file to any sequence or change ESS assignment status.
3. Once the checkout is released, follow AGENTS for fetch, upstream inspection
   and safe fast-forward. Record the original base SHA, upstream and existing
   changes. Stay on the existing branch. Preserve concurrent edits. No stash,
   discard, force-push, new branch or worktree. If this file is still local,
   remove only its temporary exact-path entry and accompanying handoff comment
   from `.git/info/exclude` after confirming ownership has ended. Include this
   prompt in the documentation delivery. Never publish another run's pending
   work as part of this assignment.
4. **Offline only.** Respect the [stage 05 recovery gate](../../reports/2026-12-26_ess_05.md#recovery-gate).
   Do not open COM13 or any other port, flash, select, scan, reset, save,
   restore or exercise hardware. Leave the live session, drive 4 binding 21,
   original reads, firmware backups and bench records intact. No automatic
   replay of an uncertain write. Keep the 573-field recovery check outstanding.
   No Lichuan hardware, release, version bump or tag.

The 26 December review used `41128bd`. It is an evidence reference, never
a checkout instruction. The functional audit is in `373e548` and the
[backlog](../../backlog.md#reproduced-software-defects). F9, A2-F8 and A2-F9
below refer to the **26 November implementation reviews** in
[wired 20](../../reports/2026-11-26_wired_bench_20_soak_regression_closeout.md).
If present, `build/audit-filter-26/` contains local probes, CSV controls,
`review.md` and a proposed documentation patch. The assignment must work
without them. Recheck every claim on the current base. Never apply the
patch blindly or commit local audit files. Preserve a correct intervening
fix and add any missing regression. Explain any superseded claim with
code and an executable control.

## Delegate and integrate

Spawn three implementation subagents with the following ownership. Give
each the base SHA, applicable repository rules, offline boundary, relevant
acceptance rows and required checks. Run in waves if slots are limited.

| Owner | Findings | Exclusive write scope |
| --- | --- | --- |
| Runner subagent | 1 | RTU runner and affected runner and owner tests |
| Input-start subagent | 2 and 3 | ESS input-start core, public header, necessary owner integration and input-start tests |
| Velocity subagent | 4 and 5 | TL57 velocity, velocity-limit handler and related tests |
| Lead | 6 and 7, integration and documentation | Python evidence parser, host tests, traffic fixture, shared files, build registration and all guides and reports |

Only the lead changes Git state. Assign a single writer before touching
a shared file such as `ProbeApp.cpp`. Use distinct build directories.
Each worker must reproduce the original failure first, add a focused
regression, make the smallest correction in the affected path, run relevant
checks and return the cause, changed files, before/after evidence and
remaining risks. For finding 7 use the optimized compiler diagnostic as
the failing control. No weakened assertions, suppressed warnings, added
retries, production-only test hooks or speculative refactors. Keep C++11,
bounded storage and the existing API and console vocabulary.

## 1. Transmit-only deadline and captured cancellation

Inspect `examples/common/RtuRunner.{h,cpp}`, `RtuBusOwner.cpp`,
`ProbeApp.cpp::startBroadcast` and the
[transmit-only contract](../../runner.md#transmit-only-frames). Extend
`test/runner_test.cpp::testTransmitOnlyWindow` and the bus-owner fixture.

Use the existing `broadcast()` rig with physical TX end 2160 µs, normal
DE release, `silenceUs=200000`, no RX and closure at 202160 µs. Exercise
each listed poll as the first subsequent poll in a fresh rig. Capture
cancellation through `cancelCaptured`. All times are in microseconds.

| Absolute deadline | Cancellation | Poll | Required reason | Recovery |
| ---: | ---: | --- | --- | --- |
| 100000 | none | 100000, 202160, 301000 | `REQUEST_DEADLINE` | yes |
| 300000 | 100000 | 100000, 202160, 301000 | `CANCELLED` | yes |
| 202159 | none | 301000 | `REQUEST_DEADLINE` | yes |
| 202160, 202161, 300000 or disabled | none | 301000 | `SILENT` | no |
| 310000 | 202159 | 301000 | `CANCELLED` | yes |
| 310000 | 202160 or 202161 | 301000 | `SILENT` | no |
| 90000 | 100000 | 110000, 301000 | `REQUEST_DEADLINE` | yes |
| 100000 | 90000 | 110000, 301000 | `CANCELLED` | yes |

Compare the earliest effective cutoff with the historical window end,
using overflow-safe arithmetic and the adapter watermark. The current
`!closed` guards lose earlier cutoffs. Qualified closure at the cutoff wins.
For equal earlier cancellation and expiry, preserve the runner's expiry
tie rule. Test repeat cancellation, `UINT64_MAX` proximity and delayed
watermarks. Preserve physical drain, ordinary reply deadlines, required
echo, unexpected RX, early bytes, trace and recovery interlocks. Include
a transmit-only unicast control. At owner level prove a late fault cannot
become `SENT`, and a valid `SENT` still retains execution uncertainty after
TX. Production broadcast stays disabled.

## 2. Incomplete post-release observations, A2-F8

Trace `src/profiles/ess_rs/InputStart.cpp` from `releaseReference`,
`concludable` and `recordSpacing` through `nextInputStart`,
`advanceInputStart` and `getInputStart`. Compare the public `InputStart.h`,
`examples/probe_cli/InputStartApp.h` and [input-start guide](../../ess_input_start.md).

- Use `test/input_start_test.cpp` with `armToEdge`, poll 50000 µs,
  armed window 10000000 µs, post-release 2000000 µs and minimum four
  samples. Run idle at 500 and a completed relative move from 500 to
  1500 with `moveAndRelease`. After OFF, take four stopped replies by
  waiting 40000 µs then sampling for 10000 µs each time. The fixture's
  last reply is at OFF + 201000 µs.
- Cancel immediately after reply four. Preserve `CANCELLED` and any
  valid initial observation. Never claim `further=NONE_SEEN` from this
  incomplete window. In separate runs send TIME at OFF + 2201000 µs
  and after the armed deadline without another sample. No `NO_START`,
  `start=NONE_SEEN`, clean attribution or exclusion of further starts
  may be inferred from the unobserved interval.
- Require the configured count, qualified coverage through the end and
  valid spacing, including the final gap. Test exactly twice the poll
  interval and one microsecond beyond. Distinguish a delayed service
  from a missing observation. No new fixed timeouts. Test a later stop
  reference, lost sample, overwrite, deadline, speed tail and a complete
  regularly sampled control. Keep `STOPPED` and proof of start separate.
  Preserve `SEEN` for a proven further start and `NOT_EXCLUDED` for
  ambiguous settling. Keep next-work and terminal decisions consistent.
- Check A2-F7 separately. Feed samples directly after the armed deadline
  and compare with a caller obeying `nextInputStart`. Distinguish an
  on-time qualified reply delivered late from a late sample. Document
  the caller boundary and prevent unsupported credit within the contract.
  Do not claim the normal owner scheduled those forced reads.

## 3. Repeated absolute target, A2-F9

Use `facts(7, 1)`, baseline and expected endpoint 500, a valid pre-edge
sample and isolation, one ON, then RUNNING clear with speed word 1,
position 500, followed by speed zero at 500, OFF and full regular settling.

- Without a RUNNING witness, require `INDETERMINATE` and
  `INPUT_START_MISSING_RUNNING`. In the speed-only case assert
  `start=UNCONFIRMED`, `execution=NOT_OBSERVED`, `runningObserved=false`
  and `completion=NOT_OBSERVED` separately. A missing bit alone cannot
  correct a conflicting result. Include an unchanged stationary control
  and a RUNNING-then-stopped control at the same endpoint.
- Keep nonzero speed as evidence against standstill. Preserve genuine
  displacement, velocity, stop-before-ON, valid stop after a start, and
  later settling without RUNNING. Do not equate drift with a second
  start. Assert the public result fields and the relevant owner/console
  output, including both platform fixtures for findings 2 and 3.

## 4. TL57 approximate JOG admission

Compare `src/profiles/lichuan_tl57_rs485/Velocity.cpp::prepareVelocity`,
`src/Axis.cpp::prepareVelocityTarget`, the ESS bound check,
`examples/probe_cli/Tl57JogApp.h` and the [axis contract](../../axis_contract.md).
Add the cases to `test/tl57_velocity_test.cpp` using its `Run` prerequisites.

Use `maximumRpm=3000`, MOTOR radians per minute, NEAREST, approximation
enabled, approximation and quantization allowances both 1e-8 rpm,
duration 1000 µs, verified configured ramps 20/30 ms and normal profile
stop. Bind matching target and generation. Test **both signs** with
denominator 100000000000.

| Absolute numerator | Expected admission |
| ---: | --- |
| 1884955592153775 | Accept and prepare the correctly signed 3000 rpm |
| 1884955592153875 | Refuse before producing work |
| 1884955592153975 | Refuse before producing work |

On the reviewed host the middle magnitude was 2999.9999999999986 rpm
with outer bound 3000.0000000000414. Check the full uncertainty interval
against both signed configured limits. Assert the interval relationship,
without relying on formatted decimals. Preserve exact rational checks,
native word validation and existing refusal semantics. Verify unchanged
context on failure and no queued work or TX. Check a lower configured
limit, exact endpoints, just-outside fractions and direct native JOG.
This is an admission error. No overspeed was measured.

## 5. Unknown velocity-limit commands, WB20 F9

Use the public `MotorControlRSExample::velocityLimits` in
`examples/probe_cli/ProbeApp.cpp` and `VelocityLimitsApp.h`. In
`test/velocity_app_test.cpp` call it after `fresh()` with command kinds
4 and 255 cast to `Probe::VelocityLimitsCommandKind`. Both formerly
returned OK with reason `none`. Reject them as invalid requests with
the existing status/detail and named reason conventions. Verify zero
frames, no change to valid armed or raised state and no consumption of
a cell. Test null inspection and every named command, including valid
and refused QUALIFY and RAISE paths and RESET. Use the existing fake
120/300/600 rpm table in `velocity_app_test.cpp` for the successful RAISE
control. Preserve stale-binding invalidation and the empty production
promotion table.

## 6. Incomplete traffic in interrupt grading, 29 November F2

Trace `RtuRunner.cpp` partial TX capture, `ConsoleTraffic.cpp` output,
`scripts/bench_input_starts.py::start_frames` and `sent_class`. Extend
`InterruptRefusalTest` in `test/bench_scenarios_test.py`. Use realistic
prefixed raw JSON lines with sequence, kind, timestamp, byte length,
completion flag and hex. Reuse reviewed host checks such as `wire_crc`
in `scripts/_bench_evidence.py`. Replace placeholder CRCs and incomplete
positive fixtures with valid records. Retain all negative controls.

- Use drive 4, window [8, 50] µs, sequences 1, 2, 3 at 1, 10, 60 µs.
  Bracket the middle TX with valid probes `010300000001840A`.
  A middle `040600270009`, length 6 and `complete=false`, must yield
  zero confirmed starts and incomplete coverage. A refusal must grade
  `indeterminate`. A valid probe instead yields complete zero and `ok`.
- Use `040600270009F992` as a valid interrupt start. A refusal with
  that frame must fail, even if a separate record was lost. Test a
  normal start `040600270001F854`, a stop `0406002701003804`, another
  address, valid non-start FC03 and FC10 traffic, bad CRC, invalid hex,
  inconsistent length, missing fields, missing brackets and sequence
  loss. Never count an undecodable record as a confirmed start or use
  it to certify exact zero. A valid excess start still fails even across
  a gap. Preserve valid observations as a lower bound. Keep sent,
  acknowledged and physical verdicts distinct.
- Treat `interrupt_tx_us` as the pre-request marker where that is how
  it is captured. Correct misleading current comments or labels without
  breaking retained log parsing. Never regrade old trials from a
  synthetic case.

## 7. Decoder fixture overread

In `test/traffic_test.cpp::decode`, `record` copies nine bytes from
a seven-byte `collision` array. Reproduce the optimized GCC bounds
warning. Supply a complete nine-byte frame or copy seven bytes and
append the two CRC bytes safely. Calculate the CRC over the seven
payload bytes only. Use `TestCrc::modbus` in `test/TestCrc.h` for
expected bytes. Keep the D8 experiment window. Assert both decoded
words (200 and 50) and rejection of the neighboring request.
Verify the warning is gone
with the same compiler and flags. No change to production access policy.

## Documentation and ownership of evidence

Update the [backlog](../../backlog.md), [roadmap](../../roadmap.md), current
runner deviation, public comments, affected API/CLI guides and changelog
as warranted. Retain working anchors. Add a dated audit correction report
under `docs/reports/` and link it from the [report index](../../reports/README.md).
Record each finding's original symptom, current reproduction, cause,
fix, test names, verdict, verification revision and remaining limits.
Keep original dated failures and image evidence intact.

Reconcile these wording issues with the sources before editing.

- [Paired writes](../../ess_pair_writes.md) and backlog. Methods 33 and 35
  with auxiliary 7 and zero offset can prepare the 21-byte `0x0031/6`
  request at order 1. Exercise both orders in `test/homing_test.cpp`.
  Retain refusal where order matters, including nonzero offsets. No
  additional write authorization or hardware claim.
- [Stage 02](../../reports/2026-12-20_ess_02.md). All 34 transmitted interrupt
  windows lacked complete traffic. I3K trials 4 and 6 gave `already_terminal`
  with zero starts, then one count of drift. Keep the older `original_stopped`
  cases separate. Q04 concerns volatile settings. Q05/R2 had six completion
  failures and six successful fast stops. Preserve HW-01 and HW-14 separately.
- [Stage 05](../../reports/2026-12-26_ess_05.md). L4 used `0x0017=1` on that
  image. Earlier S4 mode 1 runs used other images. Wired 06 O2/O3/O5
  measured selected Y0 polarity combinations. Reverse-speed PV4 and PV3n
  passed on their respective wired 21 images. T12 encoder refusal belongs
  to the reference application. Retain all unresolved physical limits.

## Verification, self-audit and delivery

1. Build in fresh directories. Each worker runs focused tests before
   and after its fix. The lead repeats the affected suites on the integrated
   tree. Run these commands from the repository root with a fresh build
   path. Inspect the selected test list for missing or renamed cases.

```sh
cmake -S . -B build/audit-native -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/audit-native --parallel 4
ctest --test-dir build/audit-native --output-on-failure --no-tests=error -R '^(runner|bus_owner|bus_scheduling|traffic|input_start|input_start_app|idf_input_start_app|input_start_console_parity|stop_input_parity|group_app|idf_group_app|axis|velocity|tl57_velocity|tl57_app|idf_tl57_app|tl57_console_parity|velocity_app|idf_velocity_app|velocity_console_parity|bench_scenarios|bench_input_starts|bench_probe|position_interrupt_app|idf_position_interrupt_app|homing)$'
g++ -std=c++17 -Iinclude -O3 -Wstringop-overread -Warray-bounds=2 -S test/traffic_test.cpp -o build/audit-native/traffic.s
```

2. As lead, audit the entire diff against the recorded base, including
   pending changes. Trace all seven paths through their callers. Challenge
   success, failure and boundary cases, ownership, deadlines, cancellation,
   evidence loss, stop behavior, output preservation and absence of replay.
   Check for accidental changes in unrelated paths. Account for each test
   that changed expectations. Reproduce and correct confirmed problems.
3. **Spawn a fresh independent reviewer** who implemented none of this
   work. Release implementation slots first if necessary. Give the
   reviewer the original base, complete diff, contracts, all seven
   acceptance cases and check commands. Require a read-only review and
   independent reruns in a separate build directory. Ask for concrete
   counterexamples, file/line evidence, missed tests and any overclaims.
   Evaluate each finding individually. Record accepted, rejected and
   narrowed findings with reasons. Fix confirmed defects, rerun affected
   checks and have the reviewer recheck fixes. If independent review is
   unavailable, record it as outstanding. Self-review cannot replace it.
4. Run integrated checks on the final content. Use fresh output paths
   per invocation. Follow [verification](../../verification.md) for pinned
   dependencies, PlatformIO and the exported ESP-IDF 5.5.5 environment.

```sh
python scripts/check_repository.py
python scripts/check_promptset.py docs/prompts/ess_driver
python scripts/verify.py --mode quick
python scripts/verify.py --mode full
git diff --check
```

   Full verification must cover Arduino and native ESP-IDF builds, with
   no flash. Inspect verifier logs and summaries for actual test execution,
   registration, package and consumer checks. Fix failures at their cause.
   If a toolchain is unavailable, finish independent checks and record
   the exact failure, missing verification and resume command. An older
   green run or a fixed test count is insufficient.
5. The lead alone stages reviewed hunks, checks `git diff --cached --check`,
   commits and pushes each verified chunk under AGENTS. Group runner,
   input-start, velocity, and verification tools with their respective
   tests. Reconcile documentation and the final report with the integrated
   result. Confirm upstream synchronization. Follow the current major-change
   CI policy for the exact final commit. Check workflow state and the scope
   of any recorded deferral. Never re-enable or bypass disabled checks here.
   Record any pending CI explicitly.
6. Return a seven-row result table with issue, cause, fix or evidence-based
   disposition, failing control, passing regression and remaining limit.
   Include report path, actual check results, independent review outcome,
   commits, upstream and CI status. List unresolved work precisely. State
   that hardware was untested and the drive 4 hold remains in force.
