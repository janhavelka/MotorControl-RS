/** @file Velocity.h
 * @brief Caller-owned LC57BK bounded jog. No I/O.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/VelocityOperation.h"
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Actions.h"
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Segments.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

constexpr std::size_t VELOCITY_REQUEST_BYTES = 15;
constexpr int32_t VELOCITY_AXIS_ERROR_BASE = 1000;
enum class JogDirection : uint8_t { UNSPECIFIED, POSITIVE, NEGATIVE };

struct JogCommand {
    JogDirection direction = JogDirection::UNSPECIFIED;
    uint16_t speedWord = 0; ///< A positive raw setting, with no documented speed unit.
    uint16_t accelerationMs = 0, decelerationMs = 0; ///< Native milliseconds. The reference speed is unresolved.
    uint32_t durationUs = 0; ///< Finite owner service obligation, including setup.
    VelocityRamp ramp = VelocityRamp::UNSPECIFIED;
    StopPolicy stop; ///< PROFILE_NORMAL, unspecified device queue.
};
/** Native stored speed. Speed is read in RPM before start. The documented
 * 0x40 stop and its acknowledgement cannot establish physical standstill. */
struct SegmentSpeedCommand {
    SegmentIndex index = SegmentIndex::S0;
    JogDirection direction = JogDirection::UNSPECIFIED;
    uint32_t durationUs = 0; ///< Includes admission and ends at the original host stop deadline.
    uint16_t maximumRpm = 0;
    bool requireObservedStop = false;
};
struct VelocityPrerequisites {
    ActionBinding binding;
    ReadQualification qualification;
    UnitScale rawWordsPerRpm; ///< Common route only. Must carry independently qualified provenance.
    bool inputTriggerInhibited = false; ///< Established through start. Raw levels cannot prove continued inhibition.
    uint8_t inputMask = 0, inputValue = 0;
    uint16_t maximumSpeedWord = 0, minimumRampMs = 0; ///< Explicit positive operating envelope, not machine qualification.
    uint64_t maximumAgeUs = 0; ///< Optional maximum stationary evidence age through start.
};
struct VelocityOptions {
    uint32_t pollIntervalUs = 10000;
    uint32_t stopDispatchWindowUs = 50000; ///< Added to the original stopDueUs. Ends before the wire deadline.
    uint8_t maxPolls = 64;
};
enum class VelocityPhase : uint8_t {
    INPUT_CONFIGURATION, INPUT_STATE, ADMISSION_STATUS, STAGING, VERIFY_STAGING, TRIGGER, OBSERVING, STOPPING, CHECK_SEGMENT_SPEED
};
struct PreparedVelocity {
    ActionBinding binding;
    uint32_t operationId = 0;
    uint8_t step = 0, function = 0;
    uint16_t reg = 0, count = 0, value = 0;
    bool urgent = false;
    uint8_t bytes[VELOCITY_REQUEST_BYTES] = {};
    std::size_t length = 0;
    uint64_t deadlineUs = 0, dispatchDeadlineUs = 0;
};
/** Treat context as read-only between calls. The owner retains one reservation
 * through setup, jog and stop. needsStop is the outstanding attributed stop
 * command obligation. It clears on a checked stop ACK, while physical rest
 * remains independently unobserved. Cancellation sends no stop automatically. */
struct VelocityContext {
    ActionBinding binding, stopBinding;
    VelocityPrerequisites prerequisites;
    JogCommand command;
    SegmentSpeedCommand segmentSpeed;
    bool storedSegmentSpeed = false, storedSpeedKnown = false;
    uint16_t storedSpeedRpm = 0;
    VelocityOptions options;
    NativeQuantity requestedWords; ///< Exact signed common-unit conversion result.
    double roundingErrorRpm = 0;
    uint32_t operationId = 0;
    uint64_t startedUs = 0, servicedUs = 0, eligibleUs = 0, deadlineUs = 0;
    uint64_t stopDueUs = 0, startDispatchDeadlineUs = 0, stopDispatchDeadlineUs = 0;
    ActionState state = ActionState::EMPTY;
    ActionOutcome outcome = ActionOutcome::NONE, stopOutcome = ActionOutcome::NONE;
    ActionExecution setupExecution = ActionExecution::NOT_TRANSMITTED;
    ActionExecution execution = ActionExecution::NOT_TRANSMITTED, stopExecution = ActionExecution::NOT_TRANSMITTED;
    ActionCompletion completion = ActionCompletion::NOT_OBSERVED;
    VelocityPhase phase = VelocityPhase::INPUT_CONFIGURATION;
    uint8_t step = 0, polls = 0;
    bool common = false, stagingVerified = false, admissionStatusKnown = false;
    bool needsStop = false, serviceMissed = false, observationKnown = false, stopRebound = false;
    uint16_t words[3] = {}, rawInputs = 0, rawInputPolarity = 0, rawAssignments[INPUT_COUNT] = {};
    uint16_t rawAdmissionStatus = 0, rawStatus = 0;
    StatusFlags flags; ///< Speed-reached reports the drive bit only.
    ActionStepObservation stagingEvidence, triggerEvidence, stopEvidence;
    ActionStepObservation lastObservation; ///< Checked poll associated with rawStatus and flags.
    ActionStepObservation lastEvidence; ///< Last exchange before stop, including a failed poll.
    Status status, stopStatus;
};

/** Fully validate the explicit native parameters and immutable owner timing
 * before any work. A continuous or indefinite native jog is outside this API. */
Status prepareNativeVelocity(VelocityContext&, const JogCommand&, const VelocityPrerequisites&,
                             uint32_t operationId, const VelocityOptions&, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Read the stored speed, run within a finite owner deadline and issue
 * the documented 0x40 stop. Requests for observed rest fail before work. */
Status prepareSegmentSpeed(VelocityContext&, const SegmentSpeedCommand&, const VelocityPrerequisites&,
                            uint32_t operationId, const VelocityOptions&, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Shared exact factors with one rounding to signed native jog words. The
 * common request owns signed speed, ramp policy, duration and stop policy.
 * JogCommand supplies only the explicit native ramp words on this route. */
Status prepareVelocity(VelocityContext&, const JogCommand&, const VelocityRequest&, const AxisConfig&,
                       const VelocityPrerequisites&, uint32_t operationId, const VelocityOptions&,
                       uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Advance time after settling any admitted exchange. At expiry yield a stop
 * while its original dispatch window is open. An expired or missed window
 * leaves an outstanding obligation, not a drive watchdog result. */
Status serviceVelocity(VelocityContext&, uint64_t nowUs) noexcept;
/** An owner may rebind the never-transmitted stop once after recovery, after
 * settling any preceding request. Neither original deadline is renewed. */
Status rebindVelocityStop(VelocityContext&, const ActionBinding&, uint64_t nowUs) noexcept;
/** Error leaves output unchanged. Call on an active eligible step only. */
Status nextVelocity(const VelocityContext&, uint64_t nowUs, PreparedVelocity&) noexcept;
/** Invalid correlation leaves context unchanged. Possible trigger execution
 * always retains the stop obligation. No sent write is replayed. */
Status advanceVelocity(VelocityContext&, const ActionResponse&, uint64_t nowUs) noexcept;
/** Extract a binding-scoped witness for an independent priority normal stop. */
JogOwnership ownedJog(const VelocityContext&) noexcept;

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
