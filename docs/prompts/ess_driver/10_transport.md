# 10 RTU framing, failures and discovery

Apply [COMMON.md](COMMON.md). Prerequisites: [01](01_coverage.md). Gate: **G1**.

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

The [exception examples](../../reports/2026-12-10_standalone_09_exception_examples.md)
already ran. Revisit [F9/E5](../../archive/reports/ess_release_19_audit_2026-10-04.md),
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
   RX watermark and full t3.5 admission and closure. Keep D17/D20 scoped
   to measured first replies. Reject ambiguous intervals.
2. Establish what the adapter retains on a UART error. Add only missing
   bounded diagnostics for status bits, affected bytes, direction and
   service gaps. Record observer loss and overhead separately.
3. Check default fail-fast and optional single-tuple `past-silent` behavior
   through the existing owner. Keep minimal probes independent of identity.

## Bench procedure

With every drive stopped, run `bench_multi.py` D2 and D3 separately on the
verified active tuple. Only investigate foreign settings with passive
evidence, a non-changing request, explicit host restoration and known
traffic bounds. Do not change motor settings. Check for new alarms and
reconfirm the active route. Use simulation for intrusive faults. Keep the
performed L2/L4/U1 results. L1/L3 cannot isolate RS485 on this fixture.

## Error cases and negative tests

Cover delayed replies after silence, wrong source/count, five-byte exception,
bad CRC, FIFO uncertainty, identical write echo, overrun and interrupted save.
Require unchanged payloads, cleared counts and no automatic write replay.

## Verify and exit

**Checks.** Run affected native suites and host parsers. Compare normal
traffic with and without observation under pressure.

**Acceptance.** Distinguish parser rejection, adapter loss and unresolved
wire behavior. State which evidence can support each timing claim.

**Blockers.** Exact electrical timing, unavailable RX counters and unknown
senders stay open. Consumer backend timing needs independent qualification.

## Documentation

Update the runner, discovery and firmware handoff with the verified timing
rules, diagnostic limitations and actual recovery boundary.
