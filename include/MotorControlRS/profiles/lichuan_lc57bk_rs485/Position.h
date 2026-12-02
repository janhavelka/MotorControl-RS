/** @file Position.h
 * @brief Bounded finite LC57BK segment execution. No I/O.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/MoveOperation.h"
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Segments.h"
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Actions.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

constexpr std::size_t MOVE_REQUEST_BYTES = 21;
/** Common AxisError details returned by position preparation are added to this
 * base. MoveError and checked device exceptions retain their original details. */
constexpr int32_t POSITION_AXIS_ERROR_BASE = 1000;

struct SegmentPosition {
    uint8_t segment = SEGMENT_COUNT; ///< Explicitly name the caller-owned slot 0..7.
    uint16_t mode = 0; ///< Bit 7 is relative, bits 8..10 are retained, bit 15 must be clear.
    uint32_t targetBits = 0; ///< Raw nonnegative native value. The physical unit is unresolved.
    uint16_t speedRpm = 0, accelerationMs = 0, decelerationMs = 0;
};
enum class MoveCompletion : uint8_t { ACKNOWLEDGED, NATIVE_COMPLETE, TARGET_ARRIVAL };
enum class PositionInterruption : uint8_t { IGNORE, INTERRUPT_CURRENT };
enum class EndpointSource : uint8_t { COMMANDED, ENCODER };
struct PositionCommand {
    SegmentPosition segment;
    MoveCompletion completion = MoveCompletion::ACKNOWLEDGED;
    MoveRamp ramp = MoveRamp::UNSPECIFIED;
    MoveSetup setup = MoveSetup::WRITE_ALL; ///< Stored execution uses prepareStoredSegment.
    PositionInterruption interruption = PositionInterruption::IGNORE;
};
/** Caller operating envelope, independent of the wire field ranges. Zero rpm or
 * ramp limits mean no envelope is supplied. Ramp words are milliseconds with
 * an unresolved reference speed. No physical acceleration is derived from them. */
struct PositionOperatingLimits {
    uint16_t maximumRpm = 0, minimumRampMs = 0;
};
/** Fixture-bound position facts. The owner must exclude concurrent starts,
 * configuration changes and external trigger transitions through start.
 * raw input requirements describe qualified raw levels with the active input
 * polarity. Readbacks audit current levels and retain assignments without
 * establishing that zero means no function, or that unwired means disabled.
 * Configuration and coordinate generation changes require fresh declarations. */
struct MovePrerequisites {
    ActionBinding binding;
    ReadQualification qualification;
    PositionOperatingLimits limits;
    bool inputTriggerInhibited = false;
    uint8_t inputMask = 0, inputValue = 0;
    uint64_t maximumAgeUs = 0; ///< Optional cap for stationary admission through start.
    bool nativeScaleQualified = false;
    uint16_t expectedSubdivision = 0; ///< Corroborates configuration. It is not the native scale.
    bool relativeBasisVerified = false;
    RelativeBasis relativeBasis = RelativeBasis::ACTUAL;
    bool commandedPositionQualified = false; ///< Established coherent command-coordinate pair relation.
    bool commandedPositionMatchesBasis = false; ///< Selected non-commanded basis equals command position while stationary.
    EndpointSource endpointSource = EndpointSource::COMMANDED;
    bool encoderPositionQualified = false; ///< Coherent feedback interpretation, including raw nonnegative encoding.
    uint32_t encoderToleranceNative = 0; ///< Explicit inclusive tolerance in native command coordinates.
};
enum class MovePhase : uint8_t {
    SUBDIVISION, INPUT_CONFIGURATION, INPUT_STATE, ADMISSION_STATUS, LOOP_MODE, BASE_POSITION, BASE_ENCODER,
    STAGE, VERIFY_STAGE, CLEAR, START, POLL_POSITION, POLL_STATUS
};
struct PreparedMove {
    ActionBinding binding;
    uint32_t operationId = 0;
    uint8_t step = 0, function = 0;
    uint16_t reg = 0, count = 0, value = 0;
    uint8_t bytes[MOVE_REQUEST_BYTES] = {};
    std::size_t length = 0;
    uint64_t deadlineUs = 0, dispatchDeadlineUs = 0;
};
struct MoveStepObservation {
    ActionStepObservation evidence;
    uint8_t step = 0, function = 0;
    uint16_t count = 0;
};
/** Caller-owned state. A reservation must cover admission reads, all writes
 * and observation. Treat fields as read-only between calls. Terminal setup,
 * clear and trigger dispositions are independent, with no replay on failure. */
struct MoveContext {
    ActionBinding binding;
    MovePrerequisites prerequisites;
    PositionCommand command;
    AxisConfig axis;
    PreparedTarget prepared;
    ActionOptions options;
    uint32_t operationId = 0;
    uint64_t servicedUs = 0, eligibleUs = 0, deadlineUs = 0, dispatchDeadlineUs = 0;
    ActionState state = ActionState::EMPTY;
    ActionOutcome outcome = ActionOutcome::NONE;
    PositionCompletion completion = PositionCompletion::UNOBSERVED;
    ActionExecution setupExecution = ActionExecution::NOT_TRANSMITTED;
    ActionExecution clearExecution = ActionExecution::NOT_TRANSMITTED;
    ActionExecution execution = ActionExecution::NOT_TRANSMITTED;
    MovePhase phase = MovePhase::SUBDIVISION;
    uint8_t step = 0, polls = 0;
    bool common = false, checkBasePosition = false, useEncoder = false;
    bool stageVerified = false, delayKnown = false, admissionStatusKnown = false;
    bool endpointMatched = false; ///< Qualified comparison from the cycle used for completion.
    bool positionLowObserved = false;
    bool compareBaseReference = false;
    bool endpointInitiallyMatched = false; ///< Requires a new Bit2 cycle to report this encoder endpoint.
    int64_t baseReferenceNative = 0;
    uint16_t words[6] = {}, rawSubdivision = 0, rawInputPolarity = 0, rawInputs = 0;
    uint16_t rawAssignments[INPUT_COUNT] = {}, rawDelay = 0, rawAdmissionStatus = 0, rawLoopMode = 0;
    MoveStepObservation stagingEvidence, clearEvidence, triggerEvidence, lastEvidence;
    StateObservation earlierLow, latestStatus;
    RawPair initialEncoderPosition, latestPosition;
    uint64_t positionEligibleUs = 0, positionEarliestUs = 0;
    Status status;
};

/** Explicit native intent. TARGET_ARRIVAL requires prepareMove. The raw route
 * retains unknown units and does not infer a relative basis from bit 7. */
Status prepareNativeMove(MoveContext&, const PositionCommand&, const MovePrerequisites&,
                         uint32_t operationId, const ActionOptions&, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Read and validate an existing single segment before the same clear/start
 * path. It writes no segment parameters and requests no device save. */
Status prepareStoredSegment(MoveContext&, SegmentIndex, MoveCompletion, const MovePrerequisites&,
                            uint32_t operationId, const ActionOptions&, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Exact common-unit preparation. Slot, successor bits and ramp words are
 * supplied by the PositionCommand. MoveRequest owns mode, target, rpm and setup.
 * Common preparation requires qualified status and native scale. TARGET_ARRIVAL
 * reports the explicitly chosen command-coordinate or encoder comparison. */
Status prepareMove(MoveContext&, const PositionCommand&, const MoveRequest&, const AxisConfig&,
                   const AxisReference*, const MovePrerequisites&, uint32_t operationId,
                   const ActionOptions&, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Call once eligible, then settle the correlated request before requesting the
 * next step. Preparation/nextMove leave output unchanged on error. */
Status nextMove(const MoveContext&, uint64_t nowUs, PreparedMove&) noexcept;
/** Invalid envelopes or generations preserve context. A consumed event retains
 * transfer and write disposition even when cancelContinuation ends the sequence. */
Status advanceMove(MoveContext&, const ActionResponse&, uint64_t nowUs) noexcept;

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
