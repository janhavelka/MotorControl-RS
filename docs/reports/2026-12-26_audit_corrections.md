# Seven offline audit corrections, 26 December 2026

The [27 December review](2026-12-27_audit_integration.md) records
integration after checkout handoff. The results and pending steps below
describe the original export.

## Scope and evidence

This is the [standalone audit assignment](../archive/prompts/audit_corrections.md).
The owner approved an isolated export while AgentCore held the checkout
for stage 06. The export contains the tracked tree of
`41128bdccc60c1e8269c7b041d235b0b199327fc` plus the corrections and
the local assignment. At export, `main` was clean and one commit ahead
of upstream `e8f81b84c1f49edc9b33926803c16eb1dc89a4c2`. That pending
commit belongs to the ESS runner. The patch excludes its changes.
The [stage 05 recovery gate](2026-12-26_ess_05.md#recovery-gate)
remains closed. No device access, flash, replay, bench record changes
or new physical qualification. Preserve drive 4 binding 21 and the
unresolved restoration and 573-field check.

The [December audit](../backlog.md#reproduced-software-defects)
identified the runner and JOG defects. F9 and A2-F7 through A2-F9
below refer to the 26 November implementation reviews in
[wired 20](2026-11-26_wired_bench_20_soak_regression_closeout.md).
The regressions exercise host fixtures. No historical trial was regraded.

| Finding | Original control and cause | Correction and regression | Scope |
| --- | --- | --- | --- |
| 1. Transmit-only cutoff | TX ended at 2160 µs. A first poll at 202160 µs skipped expiry or cancellation at 100000 once the window was closed. Cancellation could also mask earlier expiry. | Compare the first cutoff with the historical end using elapsed time and wait for the capture watermark. Closure wins equality, then expiry. `testTransmitOnlyWindow` and `testTransmitOnlyBroadcastAndUrgentStop` cover recovery, unicast, drain, late polls and clock limits. | A valid `SENT` leaves execution uncertain. Production broadcast stays disabled. |
| 2. A2-F8 | Four replies by OFF + 201000 µs allowed `further=NONE_SEEN` on cancellation. At +2201000 a TIME event could conclude a missing two seconds from the sample count alone. | Require the count and a stopped sample requested at or beyond the end measured from OFF or the later stop. Check spacing through the last read. `testIncompletePostReleaseWindow`, `testPostReleaseEndCoverage`, `testSampleDeadline` and both owner fixtures exercise gaps, cancellation and deadline boundaries. | A qualified stop and proof of start remain separate. Loss or overwrite prevents a clean negative conclusion. |
| 3. A2-F9 | One nonzero speed at an absolute target already held at 500 created an observed start and a later zero created a completion. | Require RUNNING for attribution at the repeated target. Speed alone there prevents standstill without creating execution. `testNoStartAndRepeatedEndpoint` and `testRepeatedAbsoluteEndpoint` assert the public fields and inspection output. | A later position change alone still cannot establish a second start. |
| 4. TL57 JOG | Both signs of 1884955592153875/100000000000 motor rad/min rounded to legal 3000 rpm magnitudes. Only the center was checked despite uncertainty extending outside the declared range. | Check the conversion bound against the available margin. `requestedSpeedLimits` covers both signs, 2985 and 3000 rpm, exact fractions, native JOG and preservation on failure. `refusedApproximateJog` checks the owner. | Admission only. No overspeed measurement or Lichuan hardware test. |
| 5. F9 | Public `velocityLimits` treated kinds 4 and 255 as inspection and returned success. | Reject unknown commands as `INVALID_CONFIG`, detail `INVALID`, reason `invalid_request`. `velocityLimitsRoutes` and `unknownLimitsCommands` cover all named commands, null inspection, stale binding and armed and raised limits. | The promotion table remains empty in production. No frames or cell consumption on rejection. |
| 6. Interrupt grading | A contiguous six-byte TX `040600270009` with `complete=false` certified zero starts. A bad CRC could count as a start. The parser checked hex length alone. | Parse the diagnostic records, validate complete TX requests and retain confirmed starts across gaps. `InterruptRefusalTest` checks both sent verdicts and the separate motion evidence. | `interrupt_tx_us` records a pre-request marker. A lost copy still prevents an exact count. |
| 7. Decoder fixture | GCC 15.1 at `-O3 -Wstringop-overread -Warray-bounds=2` diagnosed offsets 7 and 8 beyond the seven-byte input to `record`. | `traffic_test.cpp::decode` builds nine bytes with the independent test CRC over seven bytes. The same compiler flags are clean. The D8 words are 200 and 50 and the neighboring request is refused. | Test only. No access policy change. |

### Caller and documentation checks

- **A2-F7, narrowed.** A direct event could bypass `nextInputStart`
  and gain credit after the deadline. The owner asks for work before
  admitting a read and settles an outstanding read first. Its transport
  deadline is separate. A late reply and an on-time reply delivered late
  have different evidence. No forced post-deadline read was attributed
  to the ordinary owner. `testSampleClosingAfterDeadline` exercises
  an actual in-flight read in both host platform fixtures.
- **Limit arithmetic, accepted.** A second control at
  ±1875530814193080/100000000000 motor rad/min exposed a rounding
  problem in a direct interval sum. At 2985 rpm, the remaining margin
  was 4.22915e-11 rpm and the bound was 4.24194e-11 rpm. The sum rounded
  to the limit. The ESS profile also accepted both signs. The two
  profiles now compare margins. `testSignRangesAndLatchedSettings`
  checks each ESS limit separately and admits the same request at 3000.
- **Homing.** `testNonzeroOffset` compares the full 21-byte staging
  frame for methods 33 and 35 with auxiliary 7 and zero offset at orders
  0 and 1. Order-dependent paths still refuse order 1. See
  [paired writes](../ess_pair_writes.md#measured-on-wired-bench-10).
- **Original sources.** ESS function manual V1.0 PDF pp. 7–8, 13,
  16, 19, 25 and 72–75 cover the wire examples, start bit, stop and
  homing words. The TL57-R user manual PDF pp. 17–18 covers PA_030–032.
  The timing and attribution rules are software contracts. The
  [backlog](../backlog.md) separates earlier stop, volatile setting,
  completion, limit, polarity, reverse-speed and encoder observations
  by image. The original dated records are unchanged.
- **FieldCore-node.** Read-only review at
  `92f6c4dd7532a55cf2d570d66e4ab3d44c144b3b` found a v1.0.0 dependency.
  `Rs485MotorModule.cpp` uses its own ESS operation path. Its
  `observedState` derives stopped state from RUNNING. The input-start
  observer here also requires zero speed.
  `Rs485OwnerTransaction.h` retains separate echo, deadline and closure
  evidence with 21-byte TX and 192-byte RX storage. The Arduino backend
  leaves foreground RX closure unqualified. It does not use this example
  runner or the interrupt harness. No consumer or backend change.

## Review

The lead traced all seven changes from their callers and reviewed the
complete diff against the export. No new retry, trigger, clock, allocation
in the core, register access or stop command was introduced. The owner
already passes qualified reply bounds into the core. The speed-tail test
now stops scheduling reads at expiry and sends TIME. A separate direct
control exercises the late event without attributing it to the owner.
The interrupt fixtures replace placeholder CRCs and incomplete positive
records. The velocity-limit controls now call the public entry point.

A separate reviewer rebuilt the affected targets under `review/` and
ran the 26 selected CTest cases before and after the amendments. Both
runs passed. The reviewer also repeated the repository, promptset and
optimized warning checks and reproduced both ESS limit crossings.

| Review point | Disposition and recheck |
| --- | --- |
| STOP with the source still ON | Accepted. After 41 stopped replies the stop alone could yield `further=NONE_SEEN`. `testStoppedKeepsStartEvidence` now requires OFF after ON. The independent recheck kept the stop observation, zero post-release samples and `further=NOT_EVALUATED` while held. A stop before ON retains its own window. |
| One missing TX label | Accepted. A tagged TX must specify both raw mode and ESS. Missing either prevents confirmation. The reviewer rechecked every omitted field and both window endpoints. |
| Require labels on every compact control | Narrowed. The standalone audit controls supply neither label. They require the same sequence, timestamps, kind, completion, bytes, CRC and request checks. |
| FieldCore standstill rule | Recorded as a consumer difference. No change to a separate consumer's policy is authorized here. |

## Verification and handoff

The software revision is the base above plus the changed non-docs files
listed in `changed.sha256`. The SHA-256 of those manifest lines, excluding
`docs/` paths and retaining LF, is
`a17d2d8a37b14241f1a5905ee41eca521678a5de22c695a9f88b3d064a7b333f`.
This includes the changelog packaged with the core. There is no new Git
commit in the export.

GNU 15.1 Release with Ninja, Python 3.12.10, PyMuPDF 1.27.2.2 and
requests 2.32.5 were used. The pinned ESP-IDF environment reports
`v5.5.5-dirty` at `b774170ff46c393eeb5e495ea37936038d3f4f4f`.
The installed SDK has local line endings. A read-only
`git diff --ignore-cr-at-eol --exit-code HEAD` returned zero.
Two initial verifier builds were stopped during compilation after the
reviewer found the held-source defect. Only fresh runs on the corrected
source count toward acceptance.

The lead's integrated Release build passed 26/26 selected cases and
179/179 registered tests. GCC's optimized assembly check produced no
diagnostic. Repository references, links, metadata and the ESS prompt
validator passed. Quick verification in `vq/` passed 17 checks including
179/179 suites and three source and three installed consumer tests.

The first full run in `vf/` failed to load `input_start_app` and
`idf_input_start_app` on Windows with `0xc0000139`. The IDF export put
Xtensa's `libstdc++-6.dll` first. Of the 33 C++ imports checked for
each fixture, that DLL lacked the default `std::stringstream` constructor.
The host MinGW DLL supplied all 33. Running those same binaries with
the host runtime first passed both tests. For the fresh full run,
keep the IDF CMake and Ninja paths first, then the native compiler's
bin directory ahead of the cross-tool bins. No SDK, system setting
or test changed for this issue.

The fresh full run in `vf2/` passed all 22 checks. All 179 registered
tests ran and passed. Source and installed consumers each passed 3/3
and both codec symbol checks passed. ESP-IDF 5.5.5 built the S3 app,
the core consumers for S3 and S2, and the portable S2 fixture.

The quick and full runs produced identical 1.2.0 core packages
(`fc946c492cf4b577a7214ae2fd3fbe2800121b1ff0120b4b4c9bdb122c5a9722`).
These are verification outputs only. The IDF projects could not derive
their version from Git in the export. PlatformIO used the CI pin
6.1.19 with platform 55.03.311 and reported an existing newer Core
and disabled Windows long paths. The four Arduino builds succeeded
(`bench_s3_units`, `bench_s3_probe`, `bench_s3_load_poll` and
`bench_s3_load_timer`). No firmware was flashed.

Integration, publication and exact-commit CI await checkout handoff.
GitHub reported `verify.yml` as `disabled_manually`. The deferral in
[COMMON](../prompts/ess_driver/COMMON.md#agentcore-work-and-review)
applies to the ESS sequence. It grants no standalone CI result.
AgentCore resumed stage 06 at 21:09 Prague time while the export was
under verification. Leave its work, pending commit, selection and queue
intact. After confirmed release and reconciliation, inspect the current
base and recheck all overlaps, especially the input-start fixtures.
Run the [assignment checks](../archive/prompts/audit_corrections.md#verification-self-audit-and-delivery)
again on the integrated revision.
