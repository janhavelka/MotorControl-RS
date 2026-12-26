# Standalone 08: disposition, 10 December 2026

Scope: [standalone 08](../archive/prompts/standalone/08_motion_measurement.md), findings
Q03, Q06 and Q07, and the K-01 tolerance question.

## Status: blocked on fixtures

At the 10 December checkpoint the bench lacked independent shaft
measurement and a loaded mechanism. On [15 December](2026-12-15_camera_campaign.md)
and [16 December](2026-12-16_camera_campaign_2.md) a camera supplied
free-shaft angle, speed and ramp observations for parts of items 1 and 2.
Its [limits](../bench_camera.md#limits) still leave the feedback algorithm,
absolute timing, K-01 tolerance and loaded behavior unresolved.

The original fixture was
three free-shaft ESS23-RS20 drives, RS485 and the wired I/O in
[bench I/O](../bench_io.md). Every stage 08 work item needs one or both:

| Work item | Finding | Needs |
| --- | --- | --- |
| 1. Shaft angle versus command, subdivision, encoder feedback, algorithm 3; raw delta 99 | Q06, K-01 | Independent shaft angle instrument |
| 2. Ramps, positive/negative velocity, origins, position clear | Q06, Q07 | Independent instrument with timestamps |
| 3. Current, torque/lock, filters/gains, collision | Q03 | Load or brake fixture and a current/torque measurement |
| 4. Gearing/lead, travel, load, backlash, endpoints | Q07 | The actual mechanism |

The drive's own encoder feedback is not independent evidence. Free-shaft runs
already cover what it can show: direct-position negative targets and signed
feedback (3 November), and the exact feedback match used for completion
(K-01, 4 December). No new run was made for this stage.

## Original measurement requirements for items 1 and 2

A minimal instrument, sized from the bench values:

- **Resolution:** at subdivision 1000 one command increment is 4 counts of the
  configured 4,000-count encoder, about 0.36 degrees if those counts are one
  turn. That physical scale is itself unresolved and is what the instrument
  checks. The instrument should resolve at least 4 times finer: 0.09 degrees,
  4,000 counts per turn or better. A 2,500-line quadrature encoder (10,000
  counts per turn) meets this.
- **Coupling:** a flexible shaft coupling to one free shaft; the drive stays
  clamped.
- **Timing:** counts sampled with timestamps at 1 kHz or faster, on the same
  timebase as the RS485 traffic. An analyzer that records both does this; so
  does a counter on the bench S3 logged with the transport trace, if that
  adapter is added under `examples/common/`.
- **Records:** instrument model and resolution, coupling, firmware `0x0029`,
  subdivision, image and the raw synchronized samples.

Items 3 and 4 need fixtures the owner would choose: a load or brake with a
current or torque measurement, and the actual mechanism. RodTester acceptance
stays in FieldCore-node.

## No code change

No library conversion or sequence defect was reproduced, so nothing is
corrected. Conversion ratios, exact completion matching and the velocity sign
and ramp guards stay as they are. The open items stay in the
[backlog](../backlog.md) (K-01, algorithm 3/feedback, physical travel, Q03).
