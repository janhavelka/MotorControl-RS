# Short unattended motion checks

Check the [bench state](hardware_bench.md#latest-recorded-image-and-settings)
and [live gates](prompts/ess_driver/COMMON.md#gates-and-live-work).
Drive 4 needs independent start-speed evidence before positioning.
Use the [selected-drive plan](bench_scenarios.md#selected-position-evidence)
for L1. The direct comparison and repeat tools do not install a relation.
Keep the refusal if a required qualification is missing.

For the [stage 02 fixture](reports/2026-12-20_ess_02.md), use
`scripts/bench_motion.py --address 1 --phase forward --comparison relative-positive`
with `--port COM13`, the deployed `--firmware` artifact and a new `--out`
prefix. Inspect `--plan-only` first. The comparison accepts relative or
absolute and positive or negative. Forward requests 100 signed steps.
Phases `stop-normal` and `stop-fast` request 250 and interrupt on RUNNING.
Verify the identity of all three drives and the pinned drive 1 profile.
A forward comparison needs the exact target before and after the
independent stop. Record signed error and `endpoint_verdict` separately
from arrival. For an interrupted move keep both IDs, the cancelled move's
uncertainty and the stop result. Require two consecutive non-running
zero speeds at the same position within ten reads and five seconds.
A lost stop or failed settlement blocks automatic restoration. Retain the
original snapshot and verify standstill before a separate restore.

Supported operations use the regular library API and ordinary firmware. There is
no separate motor execution path or analyzer admission flag. Runtime debug
mode groups raw/decoded observation around those same operations.
The user owns correct wiring/electrical installation; firmware owns commands,
sequencing, framing, software timing and retained outcomes. HIL diagnostics and
independent physical measurements are separate from ordinary operation.

Build/upload `bench_s3_load_timer` for the existing COM13 setup; the probe and
polling builds expose the same library and console operations. Startup sends no
motor commands. The short test procedure uses finite positioning, enable/release
and normal/direct stop; it does not start continuous velocity, home the motor,
change inputs, save settings or restart the drive. This short procedure contains
no several-hour soak. Separately authorized longer campaigns and their remaining
qualification gaps are linked from the [bench guide](hardware_bench.md).

`motion-profile read` saves the six native words at `0x0020..0x0025` and refreshes
current endpoint/configuration binding. `motion-profile inspect` reads retained
state without bus traffic. `motion-profile restore` explicitly restores the five
saved writable words through the typed `ESS_RS::PositionProfile` builder and
verifies all six by readback. It never triggers motion or retries a write.
Original values survive subsequent reads, but not a host restart; restore and
archive them before changing firmware.

The regular API accepts native relative displacements without an unrelated host
origin. An ordinary unwrapped absolute target needs a current-position reference
only when conversion, path selection or applicable limits need it. Without that
reference its endpoint can be known while displacement remains unknown; raw
feedback is not silently promoted to calibrated command coordinates. The example
retains its small free-shaft limits; those are not library-wide motion limits.
Unknown algorithms, negative wire encoding and physical-unit assumptions remain
explicit metadata, rather than a reason to add a second execution path.

The `absolute` and `return` experiments retain the example's recorded fixture
window: fresh stopped raw feedback bits must be within 0..250 before their
absolute motion write. This check does not resolve feedback signedness, source
or command-coordinate scale. Finite relative tests use 100 or 250 native command
increments and do not require that raw window, an origin or a current-position
baseline. Normal/direct stop observations can leave raw feedback beyond 250;
profile restoration preserves settings and does not reset the motor counter.

The board configuration declares combined DE/~RE with its receiver disabled
while transmitting. The runner rejects bytes before physical TX completion,
DE release and the configured response gap. Under this user-supplied wiring
contract, a checked FC06 response is an acknowledgement; it still is not proof
of completion. Applications without confirmed response provenance may supply
`responseConfirmed=false`: actions and finite positioning retain UNKNOWN
execution while following a fully transmitted, valid, timely FC06 frame with
read-only observations. Short TX, invalid frames and timing ambiguity still fail.

Prepare a phase with `python scripts/bench_motion.py --phase PHASE --debug decoded
--out build/bench/NEW_PREFIX --plan-only`, then run without `--plan-only`.
Phases are inspect, actions, forward, absolute, return, stop-normal, stop-fast, restore
and status. Inspect each outcome before the next physical action. The tool
reserves new evidence files, records all traffic and never replays a motion
write. After an accepted failed move it may send one prepared direct stop if
no stop was already attempted and the console remains usable.

Motion phases now keep the same connection until stop, fresh standstill and
exact original profile restoration finish. Failed/unknown cleanup remains
failed and retains the backup; closing/reconnecting is not restoration.
The motion script refreshes the profile without declaring a speed relation.
If the firmware requires a new relation, stop there. Qualify the minimum
rpm independently for the drive, configuration and raw start-speed word.
See the [start-speed limits](reports/2026-12-27_ess_08.md).
[Named scenarios](bench_scenarios.md) share this session/evidence owner and the
existing strict parser. Their printed plan also includes fixed before/after
diagnostics and typed baselines, with no implicit setting change.

ARRIVED/RUNNING and raw speed remain separate reports. The host observes at most
ten fresh state reads, 50ms apart, for zero reported speed and retains transient
values. Moving-stop tests require new RUNNING evidence before stop, retain the
interrupted result and separately verify stopped/zero-speed reports. Software
intervals are not independent physical stop-latency measurements.

[Passive traffic observation](traffic.md) works during these operations and
ordinary application traffic. Raw and decoded displays consume only diagnostic
copies; display pressure cannot consume protocol bytes or delay the bus owner.
The earlier [functional campaign](archive/reports/functional_motion_2026-10-04.md) remains
historical evidence for the superseded image, not instructions to rebuild it.
