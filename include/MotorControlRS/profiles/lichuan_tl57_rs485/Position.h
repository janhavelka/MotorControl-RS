/** @file Position.h
 * @brief Finite TL57 positioning with checked setup, reference and completion evidence.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/MoveOperation.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Actions.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {
enum class BusyPolicy : uint8_t { IGNORE, INTERRUPT };
enum class PositionWitness : uint8_t { TARGET, NATIVE_CYCLE };
enum class MoveCompletion : uint8_t { UNOBSERVED, COMMANDED_ENDPOINT, FEEDBACK_ENDPOINT, NATIVE_CYCLE };
enum class MovePhase : uint8_t { SNAPSHOT, TARGET, SPEED, START_SPEED, ACCEL, DECEL, VERIFY, STATE, START, POLL };

struct PositionCommand {
    MoveRequest move;
    uint16_t startRpm = 0, accelerationMs = 0, decelerationMs = 0;
    BusyPolicy busy = BusyPolicy::IGNORE;
    PositionWitness witness = PositionWitness::TARGET;
    uint32_t pollIntervalUs = 100000; ///< Application observation cadence; no drive timing guarantee.
    uint8_t maxPolls = 8;
};
/** Qualified linear feedback interpretation. At commandOrigin the observed word pair
 * equals feedbackOrigin. Signed counts per command pulse and inclusive raw-count
 * tolerance are explicit. A zero numerator leaves comparison unavailable.
 */
struct FeedbackScale {
    int32_t numerator = 0, commandOrigin = 0, feedbackOrigin = 0;
    uint32_t denominator = 1, tolerance = 0;
};
struct PositionPrerequisites {
    ReadBinding binding;
    StateObservation state; ///< Prior checked FC03 state of this same binding.
    LoopMode loop = LoopMode::UNKNOWN;
    bool externalTriggersInhibited = false;
    bool closedBasisVerified = false; ///< Supplied reference is in the established native relative basis.
    FeedbackScale feedback;
    uint16_t maximumRpm = 0, minimumRampMs = 0;
    uint32_t maximumTravelPulses = 0;
};
struct PreparedMove {
    uint8_t function = 0;
    uint16_t reg = 0, count = 0, value = 0;
    uint8_t bytes[MAX_REQUEST_LEN] = {};
    std::size_t length = 0;
};
struct MoveStep : WireObservation<23> {
    uint8_t function = 0;
    uint16_t count = 0;
    uint8_t request[MAX_REQUEST_LEN] = {};
    std::size_t requestLength = 0;
    ActionExecution execution = ActionExecution::NOT_TRANSMITTED;
};
constexpr uint8_t MOVE_MAX_POLLS = 8;
constexpr uint8_t MOVE_MAX_STEPS = 9 + MOVE_MAX_POLLS;
struct MoveContext {
    ReadBinding binding;
    PositionCommand command;
    PreparedTarget target;
    FeedbackScale feedback;
    LoopMode loop = LoopMode::UNKNOWN;
    int32_t base = 0, admissionRaw = 0;
    int32_t startMinimum = 0, startMaximum = 0; ///< Allowed starting coordinates for this endpoint.
    uint32_t operationId = 0;
    uint64_t servicedUs = 0, eligibleUs = 0, deadlineUs = 0, startDeadlineUs = 0;
    uint32_t pollIntervalUs = 0;
    uint8_t attempts = 0, polls = 0, maxPolls = 0;
    MovePhase phase = MovePhase::SNAPSHOT;
    ActionState state = ActionState::EMPTY;
    ActionOutcome outcome = ActionOutcome::NONE;
    ActionExecution trigger = ActionExecution::NOT_TRANSMITTED;
    MoveCompletion completion = MoveCompletion::UNOBSERVED;
    Status status;
    uint16_t desired[6] = {}, stored[6] = {};
    bool setupVerified = false, runningObserved = false, initiallyWithinTolerance = false;
    StateObservation lastState;
    MoveStep steps[MOVE_MAX_STEPS];
};
/** Uses common exact target preparation. The reference and checked state must be
 * fresh at admission. Its original maximum age also bounds setup/start dispatch.
 * WRITE_ALL writes all five settings; VERIFY_AND_UPDATE compares them first;
 * USE_STORED requires an exact match. Every changed setup is read back.
 * Positive run speed and ramp times are required. No zero-time ramp behavior
 * or physical acceleration conversion is established.
 */
Status prepareMove(MoveContext&, const PositionCommand&, const AxisConfig&, const AxisReference&,
                   const PositionPrerequisites&, uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;
Status nextMove(const MoveContext&, uint64_t nowUs, PreparedMove&) noexcept;
/** The owner enforces eligibleUs and startDeadlineUs through dispatch and settles
 * an in-flight write once, including on cancellation. Invalid envelopes leave
 * the context unchanged. One step retains each request, reply and disposition.
 */
Status advanceMove(MoveContext&, const ActionResponse&, uint64_t nowUs) noexcept;
}}
