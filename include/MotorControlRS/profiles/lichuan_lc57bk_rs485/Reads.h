/** @file Reads.h
 * @brief Bounded, non-changing LC57BK observations and fixture declarations.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/ReadOperation.h"
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Codec.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

constexpr uint16_t STATUS_WORD = 0x2401; ///< Working address, LC-USER p8. See LC-D02.
constexpr uint16_t STATUS_ALARM_MASK = 0x0002; ///< Interpret only with matching fixture evidence.
constexpr uint8_t READ_MAX_STEPS = 8;
constexpr uint8_t READ_MAX_REPLY_BYTES = 27; ///< Largest typed read block, not a device limit.
constexpr uint8_t INPUT_COUNT = 4;
constexpr uint8_t SEGMENT_COUNT = 8;

enum class Variant : uint8_t { UNDECLARED, OPEN_LOOP_R, CLOSED_LOOP_RC };
enum class LoopMode : uint8_t { UNKNOWN, OPEN, CLOSED };
enum class BinarySetting : uint8_t { UNKNOWN, OFF, ON };
enum class InputPolarity : uint8_t { NORMALLY_CLOSED, NORMALLY_OPEN };
enum class InputFunction : uint8_t {
    UNKNOWN, SEGMENT_TRIGGER = 32, HOME, STOP, POSITIVE_JOG, NEGATIVE_JOG,
    POSITIVE_LIMIT, NEGATIVE_LIMIT, ORIGIN, SEGMENT_BIT0, SEGMENT_BIT1,
    SEGMENT_BIT2, PAUSE = 44, RELEASE
};

struct ReadBinding {
    ReadTarget target;
    ActiveSerialTuple activeSerial;
    uint32_t configurationGeneration = 0;
};

/** Caller-supplied fixture facts. Replace/revoke after binding or relevant configuration
 * changes. Revoke stationary evidence after possible motion or loss of knowledge of rest.
 * No FC03 sample installs either fact. Time zero is a valid observation time.
 */
struct ReadQualification {
    ReadBinding binding;
    Variant variant = Variant::UNDECLARED;
    bool statusWordQualified = false;
    bool stationaryQualified = false;
    uint64_t stationaryObservedUs = 0;
};

/** Validate a binding for the implemented LC57BK host tuple policy. */
Status validateReadBinding(const ReadBinding&) noexcept;
bool sameReadBinding(const ReadBinding&, const ReadBinding&) noexcept;
/** Apply an optional age limit. The caller must also revoke after any event that may move the axis. */
bool stationaryEvidence(const ReadQualification&, const ReadBinding&,
                        uint64_t nowUs, uint64_t maximumAgeUs = 0) noexcept;
/** Declared hardware permits encoder-index evidence only on RC. Method admission still
 * needs actual closed-loop configuration, index and fixture qualification.
 */
inline bool encoderIndexCandidate(Variant variant) noexcept { return variant == Variant::CLOSED_LOOP_RC; }

enum class ReadKind : uint8_t { CONFIG, STATE, SEGMENT, VELOCITY_PARAMETERS, HOMING_PARAMETERS };
struct ReadRequest {
    ReadKind kind = ReadKind::CONFIG;
    uint8_t segment = 0; ///< Used only by SEGMENT, 0..7.
};
struct PreparedRead {
    ReadBinding binding;
    uint32_t operationId = 0;
    uint8_t step = 0;
    uint16_t first = 0, count = 0;
    uint64_t deadlineUs = 0;
    uint8_t bytes[8] = {};
    std::size_t length = 0;
};
struct ReadResponse {
    ReadEvent transport;
    uint32_t configurationGeneration = 0;
    bool responseConfirmed = false; ///< External response attribution from the owner.
};
struct ReadStepObservation {
    uint16_t first = 0, count = 0;
    ReadEventKind event = ReadEventKind::FRAME;
    uint8_t raw[READ_MAX_REPLY_BYTES] = {};
    std::size_t length = 0, receivedLength = 0, txAccepted = 0;
    uint64_t eligibleUs = 0, earliestUs = 0, latestUs = 0, deliveredUs = 0;
    int32_t transportDetail = 0;
    bool qualified = false, responseConfirmed = false, executionUnknown = false;
    Status status;
    FrameError frameError = FrameError::NONE;
};
/** Caller-owned sequence. Only nextRead yields wire work. The core retains no borrowed frame. */
struct ReadContext {
    ReadBinding binding;
    ReadQualification qualification;
    ReadRequest request;
    uint32_t operationId = 0;
    uint64_t servicedUs = 0, deadlineUs = 0;
    uint8_t step = 0;
    ReadState state = ReadState::EMPTY;
    ReadOutcome outcome = ReadOutcome::NONE;
    Status status;
    ReadStepObservation observations[READ_MAX_STEPS];
};
struct ObservationHeader {
    ReadBinding binding;
    uint32_t operationId = 0;
};
struct RawPair {
    uint16_t low = 0, high = 0;
    uint32_t bits = 0; ///< Low-address word first. Signedness, units and atomicity are unresolved.
};
struct InputAssignment {
    uint16_t raw = 0;
    InputFunction function = InputFunction::UNKNOWN; ///< Zero has no documented function.
    InputPolarity polarity = InputPolarity::NORMALLY_CLOSED;
};
struct ConfigObservation : ObservationHeader {
    uint16_t rawSubdivision = 0, rawEncoderLines = 0, rawLoopMode = 0, homeTimeoutMs = 0;
    uint16_t rawDefaultEnable = 0, rawPowerOnHome = 0, rawClearOnEnable = 0;
    uint16_t rawInputPolarity = 0, rawFaultDetectionMask = 0;
    uint16_t rawStopTime = 0, rawEmergencyStopTime = 0;
    bool subdivisionInDocumentedRange = false, encoderLinesInDocumentedRange = false;
    LoopMode loopMode = LoopMode::UNKNOWN;
    BinarySetting defaultEnable = BinarySetting::UNKNOWN, powerOnHome = BinarySetting::UNKNOWN,
                  clearOnEnable = BinarySetting::UNKNOWN;
    InputAssignment inputs[INPUT_COUNT];
};
struct StatusFlags {
    bool decoded = false;
    bool ready = false, alarm = false, positionCompleteBit = false, homeCompleteBit = false;
    bool speedReached = false, limit = false;
};
struct StateObservation : ObservationHeader {
    Variant variant = Variant::UNDECLARED;
    uint16_t rawLoopMode = 0, rawInputs = 0, rawOutputs = 0;
    LoopMode loopMode = LoopMode::UNKNOWN;
    RawPair commandedPosition, feedbackPosition;
    bool encoderFeedbackSelected = false; ///< Declared RC and configured closed loop. Pair remains unscaled.
    uint16_t rawSpeed = 0, rawAbsoluteSpeed = 0;
    uint16_t rawStatusWord = 0, rawAlternateStatus = 0;
    StatusFlags flags;
    uint64_t statusEligibleUs = 0, statusEarliestUs = 0, statusLatestUs = 0;
    uint64_t positionsEligibleUs = 0, positionsEarliestUs = 0;
};
struct SegmentObservation : ObservationHeader {
    uint8_t segment = 0, successor = 0;
    uint16_t rawMode = 0, speedRpm = 0, rawAccelerationTime = 0, rawDecelerationTime = 0, rawDelay = 0;
    RawPair target;
    bool relative = false, automaticSuccessor = false;
};
struct VelocityParametersObservation : ObservationHeader {
    uint16_t rawSpeed = 0, accelerationMs = 0, decelerationMs = 0;
};
struct HomingParametersObservation : ObservationHeader {
    uint16_t rawMethod = 0, searchSpeedRpm = 0, returnSpeedRpm = 0;
    uint16_t accelerationMs = 0, decelerationMs = 0;
    RawPair position;
};

ReadCapabilities readCapabilities() noexcept;
/** On error, preparation, nextRead and getters leave their output unchanged.
 * Supplying no declaration means unknown variant and raw status.
 */
Status prepareRead(ReadContext&, const ReadBinding&, const ReadRequest&, uint32_t operationId,
                   uint64_t nowUs, uint64_t deadlineUs, const ReadQualification* = nullptr) noexcept;
Status nextRead(const ReadContext&, uint64_t nowUs, PreparedRead&) noexcept;
/** Invalid timing/envelopes and foreign generations leave the context unchanged.
 * The borrowed frame must be disjoint from the context. A consumed failure is retained.
 * Typed getters require the full plan to succeed.
 */
Status advanceRead(ReadContext&, const ReadResponse&, uint64_t nowUs) noexcept;
Status getConfig(const ReadContext&, ConfigObservation&) noexcept;
Status getState(const ReadContext&, StateObservation&) noexcept;
Status getSegment(const ReadContext&, SegmentObservation&) noexcept;
Status getVelocityParameters(const ReadContext&, VelocityParametersObservation&) noexcept;
Status getHomingParameters(const ReadContext&, HomingParametersObservation&) noexcept;

enum class PositionCompletion : uint8_t { UNOBSERVED, NATIVE_COMPLETE, QUALIFIED_ENDPOINT };
/** The caller supplies the confirmed trigger ACK closure, a retained post-ACK low sample
 * if available, and any independently qualified endpoint comparison from this observation.
 * Distinct observations of one operation may share an operation ID when the caller
 * correlates their steps and their qualified response windows do not overlap.
 * A native transition does not establish target arrival or stationarity.
 */
PositionCompletion positionCompletion(const StateObservation& current, const StateObservation* earlierLow,
                                      uint64_t acknowledgedUs, bool qualifiedEndpointMatch) noexcept;
/** A post-ACK low-to-high transition in disjoint observations, with the final limit clear.
 * The samples may belong to one operation. The caller owns method-specific limit,
 * reference and final-travel checks.
 */
bool homeComplete(const StateObservation& current, const StateObservation& earlierLow,
                  uint64_t acknowledgedUs) noexcept;

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
