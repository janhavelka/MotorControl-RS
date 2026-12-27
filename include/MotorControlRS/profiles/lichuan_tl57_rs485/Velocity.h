/** @file Velocity.h
 * @brief Bounded TL57 JOG with checked setup, observed running and an owned stop.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/VelocityOperation.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Actions.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {
struct JogCommand {
    int16_t rpm = 0;
    uint16_t accelerationMs = 0, decelerationMs = 0;
    uint32_t durationUs = 0; ///< Includes setup. The owner must service the stop.
};
struct JogPrerequisites {
    ReadBinding binding;
    StateObservation stationary;
    uint64_t maximumAgeUs = 0;
    uint16_t maximumRpm = 0, minimumRampMs = 0;
    bool externalTriggersInhibited = false;
};
struct JogTiming {
    uint32_t pollIntervalUs = 100000, stopWindowUs = 1500000;
    uint8_t maxPolls = 64;
};
enum class JogPhase : uint8_t { SPEED, ACCEL, DECEL, VERIFY, READY, START, POLL, STOP };
struct JogEvidence : WireObservation<23> {
    ActionExecution execution = ActionExecution::NOT_TRANSMITTED;
};
/** Caller-owned finite JOG. stop is prepared at admission and retains its own
 * acknowledgement, post-stop state and outcome even if the run fails. */
struct JogContext {
    JogCommand command;
    JogTiming timing;
    ReadBinding binding;
    uint32_t operationId = 0;
    uint64_t servicedUs = 0, eligibleUs = 0, deadlineUs = 0;
    uint64_t stopDueUs = 0, startDeadlineUs = 0, stopDispatchDeadlineUs = 0;
    JogPhase phase = JogPhase::SPEED;
    ActionState state = ActionState::EMPTY;
    ActionOutcome outcome = ActionOutcome::NONE;
    Status status;
    uint8_t attempts = 0, polls = 0;
    bool needsStop = false, runningObserved = false, serviceMissed = false;
    JogEvidence setup[6], lastPoll, activity;
    StateObservation observed; ///< Last checked run sample, independent of the stopped sample.
    ActionContext stop;
};
Status prepareJog(JogContext&, const JogCommand&, const JogPrerequisites&, const JogTiming&,
                  uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Common velocity owns speed, finite duration and stop policy. The requested
 * speed including its conversion uncertainty and the rounded word must both
 * fit within maximumRpm in either direction. Explicit native ramp times are
 * staged and verified before the trigger. */
Status prepareVelocity(JogContext&, const VelocityRequest&, const AxisConfig&, uint16_t accelerationMs,
                       uint16_t decelerationMs, const JogPrerequisites&, const JogTiming&,
                       uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;
uint64_t jogDispatchDeadline(const JogContext&) noexcept;
/** Call only after settling any already-admitted frame. An overdue poll yields
 * the prepared stop within the original stop window. */
void serviceJog(JogContext&, uint64_t nowUs) noexcept;
/** Owner verified the unchanged endpoint and completed one recovery. Only the
 * first transmission of the original stop can use the new bus generation. */
Status rebindJogStop(JogContext&, const ReadTarget&, uint64_t nowUs) noexcept;
Status nextJog(const JogContext&, uint64_t nowUs, PreparedAction&) noexcept;
Status advanceJog(JogContext&, const ActionResponse&, uint64_t nowUs) noexcept;
}} // namespace MotorControlRS::Lichuan_TL57_RS485
