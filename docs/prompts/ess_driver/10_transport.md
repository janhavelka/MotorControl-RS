# 10 RTU framing, failures and discovery

Apply [COMMON.md](COMMON.md). Prerequisites: [01](../../archive/prompts/ess_driver/01_coverage.md). Gate: **G1**.

**Retained case specification.** Preserve this stage's [recorded outcome](README.md#status).
Resolve remaining implementation and offline checks in [19](19_driver_closeout.md)
and [20](20_hil_runner.md). Only [12](12_qualification.md) can select
these physical cases. Do not dispatch this file or repeat a blocked run.

## Objective and boundaries

Verify the RTU contract and the reference owner's evidence at the UART
boundary. Keep board drivers, scheduling and late-response recovery in the
application. Do not turn the installed codec into a transport service.

## Read and audit

Compare the [standards review](../../reference/15_ess_transport_reaudit.md),
[timing audit](../../reference/09_timing_and_gap_audit.md), [runner](../../runner.md)
and [discovery](../../ess_discovery.md) with Modbus Application V1.1b3
sections 4, 6 and 7 and Serial Line V1.02 sections 2 and 3. Check function
pp. 5–12 and hardware pp. 9 and 11 before changing a rule.

### Primary evidence to recheck

Of the [three FC03 examples](../../reports/2026-12-10_standalone_09_exception_examples.md)
on function p. 11, only `0x0020/32` returned a five-byte exception (05)
on firmware `0x0029`. Preserve its vendor meaning and the normal replies to
examples 03 and 06. Revisit [F9/E5](../../archive/reports/ess_release_19_audit_2026-10-04.md),
[S3](../../reports/2026-12-10_owner_session_4.md) foreign tuples and
[link loss](../../reports/2026-11-20_wired_bench_18_link_loss_and_host_faults.md).
Separate HW-12 USB stalls and Q13 RX loss from the [host stall](../../reports/2026-12-14_soak_host_stall.md).

## Files and interfaces

Inspect `Codec.cpp`, `Discovery.cpp`, `HostSerial.h`, `RtuRunner.cpp`,
`RtuBusOwner.cpp`, `Esp32S3Uart.cpp`, `bench_multi.py`, `bench_link.py`
and the runner, bus owner, UART, capture and discovery app tests.

## Implement

1. Map exception, silent, malformed, partial, echo and late outcomes to
   the actual bytes and timing bounds. Preserve actual TX completion,
   RX watermark and full t3.5 admission and closure. The [D17/D20 allowance](../../host_serial.md#timing-policy-and-limits)
   of 35 bit times applies only to first replies at 115200 on reviewed
   formats and 38400 8N1. Keep this policy separate from standard RTU
   timers. Reject ambiguous intervals.
2. Establish what the adapter retains on a UART error. Add only missing
   bounded diagnostics for status bits, affected bytes, direction and
   service gaps. Record observer loss and overhead separately.
3. Check default fail-fast and optional single-tuple `past-silent` behavior
   through the existing owner. Keep minimal probes independent of identity.
   Indistinguishable replies cannot prove a unique responder.
4. Review [moving link loss](../../backlog.md#moving-link-loss) offline. Compare
   [W1](../../reports/2026-11-20_wired_bench_18_link_loss_and_host_faults.md#results)
   (drive 4 reported 120 rpm after 60.7 s of silence) with
   [L2b at 60 rpm](../../reports/2026-12-07_bus_faults.md#link-loss-pulls-wired-bench-18).
   Preserve the first L2 NOT RUN, L2b drive-reported FAIL and U1 harness
   failure alongside the offline passes and restoration. Neither velocity
   observation establishes general watchdog behavior. Keep the
   moving-reset restriction. [Stage 07](07_velocity.md) owns stop service
   and the wb18 F2 recovery boundary.
5. Fix [D2 and D3 discovery grading](../../reports/2026-12-27_ess_prompt_review.md#discovery-identity)
   before the live controls. Trace `identity_ambiguous` from
   `DiscoveryApp.h` through `bench_probe.py` and `bench_multi.py`.
   Preserve it in `scan_summary` and check every expected responder
   in `d2_problems` and `d3_problems`. Keep probe success, identity,
   silence handling and restoration distinct. Correct the stale D2
   comment about the last silence. Keep all five settles.

## Bench procedure

The `scripts/bench_multi.py` entry point runs live. Test the grading
offline first. Under COMMON with every drive stopped, run `--group D2`
and `--group D3` separately on the verified active tuple. For each,
pass `--firmware IMAGE --commit SHA --image-level LEVEL` for the
running image and a distinct `--run-dir build/bench/YYYY-MM-DD_wb19_slug`.
D2 should settle all five silent
addresses including the last one. [Image A settled only four](../../reports/2026-11-23_wired_bench_19_multi_drive_remaining.md#after-the-audit).
D3 should stop at address 3. Check interlock, recovery and restoration
on both paths. Only investigate foreign settings with passive
evidence, a non-changing request, explicit host restoration and known
traffic bounds. Do not change motor settings. Check for new alarms and
reconfirm the active route. Use simulation for intrusive faults. Keep the
performed L4 result. L1/L3 cannot isolate RS485 on this fixture.

## Error cases and negative tests

Run the [corrected transmit-only cases](../../reports/2026-12-27_audit_integration.md#what-the-evidence-supports)
and independent [CRC controls](../../reports/2026-12-27_offline_followup.md#independent-crcs).
Check captured cancellation, earlier expiry and equality at closure.
Preserve the distinction between an incomplete diagnostic copy and a
failed transaction. Test observer pressure and service gaps offline
before any live load. Use the separate USB saturation findings from
[17](../../archive/prompts/ess_driver/17_endurance_cleanup.md) where applicable. Keep this stage G1.

Cover delayed replies after silence, wrong source/count, five-byte exception,
bad CRC, FIFO uncertainty, identical write echo, overrun and interrupted save.
Require unchanged payloads, cleared counts and no automatic write replay.
Extend `test/bench_multi_test.py` through `boundary`. Inject conflicting
models, wrong active node and missing identity on an expected responder.
Check both the saved finding and final grade. Keep the clean control,
the expected silent address 3 in D3 and the native ambiguity control
in `test/discovery_app_test.cpp`. Retain recovery, restoration and
finish results even on failure. Do not retry the scan to obtain a pass.

## Verify and exit

**Checks.** Run affected native suites and host parsers. Compare normal
traffic with and without observation under pressure.

**Acceptance.** Distinguish parser rejection, adapter loss and unresolved
wire behavior. State which evidence can support each timing claim.
Neither scan may grant fixture identity credit with contradictory or
missing refinement. Hand the reviewed results to [11](11_bus.md) and
[12](12_qualification.md).

**Blockers.** Exact electrical timing, unavailable RX counters and unknown
senders stay open. Consumer backend timing needs independent qualification.

## Documentation

Update the runner, discovery and firmware handoff with the verified timing
rules, diagnostic limitations and actual recovery boundary.
