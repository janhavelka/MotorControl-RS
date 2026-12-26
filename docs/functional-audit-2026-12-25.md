# MotorControl-RS functional bug audit

2026-12-25 · [`main` at `f79b579c7967`](https://github.com/janhavelka/MotorControl-RS/commit/f79b579c7967d02f98ca47bc4be1950df65383e1)

**Two host defects reproduced on 26 December at [fa68a24](https://github.com/janhavelka/MotorControl-RS/commit/fa68a242d51957145eacb2a88465e3132de41970).**
One affects local reporting of a transmit-only window. The other affects
admission of an approximate TL57 JOG request. The probes sent no device traffic.

## Scope and evidence

The December 25 review also inspected shared units and target preparation,
ESS and Lichuan profiles, transaction admission, RTU framing, recovery and
number parsing. The recheck used C++17 and the repository fixtures in
[runner_test.cpp](../test/runner_test.cpp) and
[tl57_velocity_test.cpp](../test/tl57_velocity_test.cpp). The tables below
give the focused probe results. No physical outcome can be inferred.

## 1. Late service can hide an earlier deadline or cancellation

[`examples/common/RtuRunner.cpp:654-668`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/examples/common/RtuRunner.cpp#L654-L668) · [`examples/common/RtuRunner.h:109-117`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/examples/common/RtuRunner.h#L109-L117) · [`examples/common/RtuBusOwner.cpp:167-170`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/examples/common/RtuBusOwner.cpp#L167-L170) · [`docs/runner.md:185-202`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/docs/runner.md#L185-L202) · [`test/runner_test.cpp:1368-1384`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/test/runner_test.cpp#L1368-L1384)

**Reproduction** Use the existing broadcast fixture with a 200000 us silent window, absolute deadline 100000 us, and completed TX at 2160 us. Settle DE release normally, then next poll at 202160 us with an empty RX watermark. The deadline precedes window closure.

| Deadline (µs) | Captured cancellation (µs) | Next poll (µs) | Runner result | Recovery required |
| ---: | ---: | ---: | --- | --- |
| 100000 | none | 100000 | `REQUEST_DEADLINE` | yes |
| 100000 | none | 202160 | `SILENT` | no |
| 300000 | 100000 | 100000 | `CANCELLED` | yes |
| 300000 | 100000 | 202160 | `SILENT` | no |

The window ends at 202160 µs. A poll at 301000 µs also returned `SILENT`
for deadlines of 202159, 202160, 202161 and 300000 µs. Only the first
of those four deadlines clearly precedes closure. The later watermark
sets `closed` and skips both earlier cutoffs in [the runner](../examples/common/RtuRunner.cpp).
The [owner](../examples/common/RtuBusOwner.cpp) maps `SILENT` to `SENT`
and retains execution uncertainty for a transmitted request. The probe
exercised the runner directly. `SENT` gives no drive acknowledgement.

**Recommended fix** Compare the actual window closure time, safely computed from TX end and duration, against the absolute deadline and earliest accepted cancellation before interpreting a later watermark as a completed window. Preserve a genuinely on-time historical closure.

**Regression test** Extend testTransmitOnlyWindow with delayed service beyond both the deadline and window end. Expect REQUEST_DEADLINE and recovery. Add matching captured cancellation and an on-time historical closure case to check precedence.

## 2. TL57 JOG admits an ambiguous radian target at the declared speed limit

[`src/profiles/lichuan_tl57_rs485/Velocity.cpp:95-115`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/src/profiles/lichuan_tl57_rs485/Velocity.cpp#L95-L115) · [`src/Axis.cpp:701-729`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/src/Axis.cpp#L701-L729) · [`docs/axis_contract.md:254-261`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/docs/axis_contract.md#L254-L261) · [`src/profiles/ess_rs/Velocity.cpp:161-169`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/src/profiles/ess_rs/Velocity.cpp#L161-L169) · [`test/tl57_velocity_test.cpp:82-99`](https://github.com/janhavelka/MotorControl-RS/blob/f79b579c7967d02f98ca47bc4be1950df65383e1/test/tl57_velocity_test.cpp#L82-L99)

**Reproduction** Use the TL57 JOG fixture with maximumRpm 3000. Request 1884955592153875/100000000000 radians per minute in MOTOR frame, NEAREST rounding, approximation enabled and both approximation and quantization allowances 1e-8 rpm.

Both signs gave the same decisions. The table shows magnitudes using the
same denominator of 100000000000 for each numerator.

| Absolute numerator | Approximate rpm | Outer bound in rpm | JOG preparation |
| ---: | ---: | ---: | --- |
| 1884955592153775 | 2999.9999999998395 | 2999.9999999998822 | accepted |
| 1884955592153875 | 2999.9999999999986 | 3000.0000000000414 | accepted |
| 1884955592153975 | 3000.0000000001578 | 3000.0000000002005 | refused |

At the middle value, [the profile](../src/profiles/lichuan_tl57_rs485/Velocity.cpp)
checks the center estimate without its 4.2632564145605992e-11 rpm error
bound. It prepares +3000 or −3000 rpm. The [axis contract](axis_contract.md)
requires refusal when uncertainty crosses the limit. The prepared word
itself remains within the limit. No overspeed was measured.

**Recommended fix** Check the complete approximate requested-RPM interval, including both signed endpoints, against the configured maximum as the ESS profile already does. Preserve the existing exact-rational and rounded-word limit checks.

**Regression test** Add positive and negative variants to tl57_velocity_test. Assert the edge requests fail before producing work and an approximation with its complete interval inside the limit still succeeds.
