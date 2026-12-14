/** @file Reads.h
 * @brief Caller-owned, non-changing TL57-R observations.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/ReadOperation.h"
#include "MotorControlRS/Status.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Codec.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {

constexpr uint8_t READ_MAX_STEPS = 8;
constexpr std::size_t READ_MAX_REPLY_BYTES = 39;
constexpr uint8_t INPUT_COUNT = 5, OUTPUT_COUNT = 2;

enum class ReadKind : uint8_t { VERSIONS, STATE, CONFIGURATION };
enum class Variant : uint8_t { UNDECLARED, ENCODERLESS_TLO, ENCODER_TLC };
enum class LoopMode : uint8_t { UNKNOWN, OPEN, CLOSED };
enum class PositionMeaning : uint8_t { UNRESOLVED, COMMAND_PULSES, UNSCALED_FEEDBACK };
enum class Alarm : uint8_t { NONE, OVERCURRENT, OVERVOLTAGE, UNDERVOLTAGE, UNKNOWN };
enum class InputFunction : uint8_t {
    UNASSIGNED, ORIGIN, POSITIVE_LIMIT, NEGATIVE_LIMIT, RELEASE, STOP, EMERGENCY_STOP,
    POSITIVE_JOG = 9, NEGATIVE_JOG, HOME, POSITION_PATH, SPEED_PATH,
    SELECT_0, SELECT_1, SELECT_2, SELECT_3, UNKNOWN = 255
};

struct ReadBinding {
    ReadTarget target;
    ActiveSerialTuple activeSerial;
    uint32_t configurationGeneration = 0, referenceGeneration = 0;
    uint32_t serialGeneration = 0; ///< Optional host tuple epoch; distinguishes a change away and back.
};

/** Fixture facts supplied by the caller. A configured mode sampled at PA_100
 * can take effect after restart. The caller establishes the active mode.
 */
struct ReadInterpretation {
    Variant variant = Variant::UNDECLARED;
    LoopMode activeLoop = LoopMode::UNKNOWN;
};

struct PreparedRead {
    ReadBinding binding;
    uint32_t operationId = 0;
    uint8_t step = 0;
    uint16_t first = 0, count = 0;
    uint64_t deadlineUs = 0;
    uint8_t bytes[READ_REQUEST_LEN] = {};
    std::size_t length = 0;
};

struct ReadResponse {
    ReadBinding binding;
    ReadEvent transport;
    bool responseConfirmed = false; ///< External reply attribution from the owner.
};

struct ReadStepObservation {
    uint16_t first = 0, count = 0;
    ReadEventKind event = ReadEventKind::FRAME;
    uint8_t raw[READ_MAX_REPLY_BYTES] = {};
    std::size_t length = 0, receivedLength = 0, txAccepted = 0;
    uint64_t earliestUs = 0, latestUs = 0, deliveredUs = 0;
    int32_t transportDetail = 0;
    bool qualified = false, responseConfirmed = false, executionUnknown = false;
    Status status;
};

/** Fixed caller-owned context. Each consumed attempt retains its evidence,
 * including the failure following a successful prefix.
 */
struct ReadContext {
    ReadBinding binding;
    ReadInterpretation interpretation;
    ReadKind kind = ReadKind::VERSIONS;
    uint32_t operationId = 0;
    uint64_t servicedUs = 0, deadlineUs = 0;
    uint8_t attempts = 0;
    ReadState state = ReadState::EMPTY;
    ReadOutcome outcome = ReadOutcome::NONE;
    Status status;
    ReadStepObservation steps[READ_MAX_STEPS];
};

struct ObservationHeader {
    ReadBinding binding;
    uint32_t operationId = 0;
    uint64_t earliestUs = 0, latestUs = 0; ///< Enclosing acquisition span, not an atomic sample.
};

struct VersionObservation : ObservationHeader {
    uint16_t word1 = 0, word2 = 0; ///< Conflicting software/hardware labels, no identity mapping.
};

struct StatusFlags {
    bool inPosition = false, homed = false, running = false, fault = false, enabled = false;
    bool positiveSoftLimit = false, negativeSoftLimit = false;
};

struct StateObservation : ObservationHeader {
    StatusFlags flags;
    ReadInterpretation interpretation;
    uint16_t rawStatus = 0, reservedStatus = 0, rawAlarm = 0, rawInputs = 0, rawOutputs = 0;
    Alarm alarm = Alarm::NONE;
    bool inputs[INPUT_COUNT] = {}, outputs[OUTPUT_COUNT] = {};
    int32_t rawPosition = 0;
    int16_t speedRpm = 0;
    PositionMeaning positionMeaning = PositionMeaning::UNRESOLVED;
};

struct InputAssignment {
    uint16_t rawFunction = 0;
    InputFunction function = InputFunction::UNKNOWN;
    bool normallyClosed = false;
};

struct ConfigurationObservation : ObservationHeader {
    uint16_t rawInputPolarity = 0;
    InputAssignment inputs[INPUT_COUNT];
    uint16_t inputFilter = 0, rawOutputPolarity = 0, rawOutputFunction[OUTPUT_COUNT] = {};
    uint16_t rawForcedOutput = 0, storedAddress = 0, storedSerialFormat = 0, storedBaud = 0;
    uint16_t rawDirection = 0, subdivision = 0, rawLimitStopMode = 0, rawSoftLimitEnable = 0;
    uint16_t rawPathTriggerPolicy = 0, rawPathCoordinateMode = 0;
    bool subdivisionInRange = false; ///< Register value only. DIP/activation evidence remains caller-owned.
    int16_t jogSpeedRpm = 0;
    uint16_t jogAccelerationMs = 0, jogDecelerationMs = 0;
    uint16_t positionStartRpm = 0, positionAccelerationMs = 0, positionDecelerationMs = 0, positionRpm = 0;
    int32_t positionTarget = 0;
    uint16_t homeMethod = 0, homeSearchRpm = 0, homeCreepRpm = 0, homeRampMs = 0;
    int32_t homeOffset = 0, positiveLimit = 0, negativeLimit = 0;
    LoopMode configuredLoop = LoopMode::UNKNOWN;
    uint16_t factory0100[8] = {}, factory0109[17] = {}; ///< Raw, including loop word and encoder setting.
};
/** Manufacturer words 0x0100..0x0107 and 0x0109..0x0119 by their TL-USER
 * pp. 22-23 names. Every value is raw: the pages give no unit (except mA for
 * maxCurrentMa), domain, scale or activation rule, and names do not resolve
 * them. 0x0108 is an undocumented gap and is never read. The 0x0117 entry is
 * described as "speed node 1" in the source, a conflict kept here as
 * speedNode2. Only loopMode has a documented domain (1 open, 2 closed,
 * restart required; see configuredLoop). No setter exists for any of them.
 */
struct FactoryWords {
    uint16_t loopMode = 0, encoderResolution = 0, maxCurrentMa = 0;        // 0x0100..0x0102
    uint16_t closedLoopCurrentRatio = 0, baseCurrentRatio = 0;              // 0x0103, 0x0104
    uint16_t openLoopCurrentRatio = 0, holdingCurrentRatio = 0, holdingTime = 0; // 0x0105..0x0107
    uint16_t lowPassFilter = 0, followingErrorThreshold = 0;                // 0x0109, 0x010A
    uint16_t inPositionThreshold = 0, inPositionTime = 0, meanFilter = 0;   // 0x010B..0x010D
    uint16_t currentLoopGainRatio = 0, currentKp = 0, currentKi = 0, currentKc = 0; // 0x010E..0x0111
    uint16_t speedKp1 = 0, speedKv1 = 0, speedNode1 = 0;                    // 0x0112..0x0114
    uint16_t speedKp2 = 0, speedKv2 = 0, speedNode2 = 0;                    // 0x0115..0x0117
    uint16_t velocityFeedforward = 0, positionIntegral = 0;                 // 0x0118, 0x0119
};

bool sameReadBinding(const ReadBinding&, const ReadBinding&) noexcept;
/** Prepare and yield only checked FC03 windows. Outputs stay unchanged on failure. */
Status prepareRead(ReadContext&, const ReadBinding&, ReadKind, uint32_t operationId,
                   uint64_t nowUs, uint64_t deadlineUs, const ReadInterpretation& = ReadInterpretation()) noexcept;
Status nextRead(const ReadContext&, uint64_t nowUs, PreparedRead&) noexcept;
/** Invalid envelopes and stale correlation leave the context unchanged.
 * A correlated failure is consumed and retained. The borrowed frame is disjoint from the context.
 */
Status advanceRead(ReadContext&, const ReadResponse&, uint64_t nowUs) noexcept;
/** Getters publish only a completed plan. */
Status getVersions(const ReadContext&, VersionObservation&) noexcept;
Status getState(const ReadContext&, StateObservation&) noexcept;
Status getConfiguration(const ReadContext&, ConfigurationObservation&) noexcept;
/** Name the raw manufacturer words of a completed configuration observation. */
Status getFactoryWords(const ConfigurationObservation&, FactoryWords&) noexcept;
/** Fresh native stationary evidence, aged from the earliest acquisition bound.
 * Supply a positive application age budget and the current binding. Revoke
 * after possible motion. This evidence confers no external-trigger inhibition.
 */
bool stationaryEvidence(const StateObservation&, const ReadBinding&, uint64_t nowUs,
                        uint64_t maximumAgeUs) noexcept;

}} // namespace MotorControlRS::Lichuan_TL57_RS485
