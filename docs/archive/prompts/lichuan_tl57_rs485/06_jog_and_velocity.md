# 06 — Implement native JOG and map supported velocity behavior

Follow the [execution contract](../../../prompts/lichuan_tl57_rs485/execution_contract.md). Depends on stage 04.
Inspect TL-USER pp. 10, 17-19 and the polarity-trigger examples in TL-OP p. 9.

1. Define typed signed JOG speed at 0x0030 and ramps 0x0031/32, with explicit start
   control bit 3 at `0x004E`. The reference's initial unqualified construction
   stages parameters, writes `0x0008`, then writes `0x0020` at finite expiry.
   Reject online updates/reversal and unsupported zero-speed behavior. Do not
   describe the construction as a worked vendor procedure or verified physical stop.
2. Map only established behavior to the common **finite** velocity contract:
   require an explicit bounded duration and prepare the stop path before yielding
   a start. Supplied time advances the sequence; the application must keep servicing
   it. Elapsed duration is a request to stop, never evidence of an autonomous drive
   stop. Do not return success with the drive intentionally left jogging.
   Native rpm and
   ramp-time fields are not arbitrary acceleration control. Unsupported online
   update, queueing, watchdog/deadman, pause/resume or refresh requirements must be
   rejected or reported explicitly, not invented from another profile.
3. Keep command outcome, observed running/speed and application health distinct.
   Scheduling expiry or a missed host refresh cannot prove the motor stopped.
   Stop/release remain explicit different operations with stage 04 semantics.
4. Do not implement velocity by assigning DI0 and toggling input polarity as shown
   in the vendor example. That is configuration-dependent external-path triggering,
   not the ordinary common velocity API. Track it under TL-D07/stage 07/09.

Test sign and bounds, zero/overflow duration, stale state, uncertain starts/updates,
direction reversal guards, duration expiry, failed/uncertain stopping, stop
interruption, gaps between service calls and unsupported controls.
Run focused/quick checks and exact-commit CI. Do not run unattended unbounded
velocity or moving link-loss hardware experiments; document any needed future
velocity fixture/authorization separately from finite position qualification.

Apply the shared finite-stop prerequisite before reuse: wire settlement uses the
operation deadline; dispatch eligibility uses stopDueUs. A never-transmitted
stop may take one bounded recovery and first transmission under its original
deadline; an accepted stop is never replayed. Test healthy duration sweeps,
lost-poll/lost-start replies, refused admission and linked run/stop outcomes.
Cover stop preemption in each JOG setup/trigger phase through API/CLI parity.
