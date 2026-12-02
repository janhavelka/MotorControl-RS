// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Position.h"
#include "ActionEvidence.h"
#include "InputPolicy.h"
#include "ReadStatus.h"
#include "../../ProbeEvidence.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {
namespace {
constexpr uint16_t CONTROL_WORD = 0x2402;
constexpr uint16_t COMMANDED_POSITION = 0x0312;
constexpr uint16_t ENCODER_POSITION = 0x0314;
constexpr uint16_t MIN_SUBDIVISION = 200, MAX_SUBDIVISION = 60000;
constexpr uint16_t MAX_SPEED_RPM = 3000, MAX_RAMP_MS = 32767;
constexpr uint8_t MAX_POLLS = 64;
static_assert(12 + 2 * MAX_POLLS < UINT8_MAX, "move step correlation stays within one byte");

struct Step { uint8_t function; uint16_t reg, count, value; };

Status invalid(MoveError detail, const char* message) {
    return Status(Err::INVALID_CONFIG, static_cast<int32_t>(detail), message);
}
Status unsupported(MoveError detail, const char* message) {
    return Status(Err::UNSUPPORTED, static_cast<int32_t>(detail), message);
}
Status failure(MoveError detail, const char* message) {
    return Status(Err::ILLEGAL_VALUE, static_cast<int32_t>(detail), message);
}
Status axisStatus(const Status& status) {
    return status ? status : Status(status.code, POSITION_AXIS_ERROR_BASE + status.detail, status.msg);
}
bool validSubdivision(uint16_t word) { return word >= MIN_SUBDIVISION && word <= MAX_SUBDIVISION; }
uint64_t after(uint64_t now, uint64_t interval) {
    return interval <= UINT64_MAX - now ? now + interval : UINT64_MAX;
}
bool qualifiedScale(const UnitScale& scale) {
    return scale.numerator && scale.denominator && scale.source == ScaleSource::QUALIFIED;
}
bool qualifiedEncoderScale(const UnitConfig& units) {
    const auto basis = units.encoder.basis;
    return qualifiedScale(units.encoder.countsPerUnit) &&
        (basis == EncoderBasis::MOTOR_TURN || qualifiedScale(units.motorTurnsPerLoadTurn)) &&
        (basis != EncoderBasis::MILLIMETRE || qualifiedScale(units.millimetresPerLoadTurn));
}
bool nativeWord(int64_t value) { return value >= 0 && value <= POSITION_MAX_WORD; }
bool relative(const SegmentPosition& segment) { return (segment.mode & POSITION_RELATIVE_MODE) != 0; }
bool observingPosition(const MoveContext& move) {
    return move.command.completion == MoveCompletion::TARGET_ARRIVAL;
}
bool polling(const MoveContext& move) { return move.phase >= MovePhase::POLL_POSITION; }
bool observingEncoder(const MoveContext& move) {
    return observingPosition(move) && move.prerequisites.endpointSource == EndpointSource::ENCODER;
}

Step stepFor(const MoveContext& move) {
    const uint16_t slot = move.command.segment.segment;
    const uint16_t first = segmentAddress(static_cast<SegmentIndex>(slot));
    switch (move.phase) {
    case MovePhase::SUBDIVISION: return {3, 0x0010, 1, 0};
    case MovePhase::INPUT_CONFIGURATION: return {3, Detail::INPUT_CONFIGURATION, Detail::INPUT_CONFIGURATION_WORDS, 0};
    case MovePhase::INPUT_STATE: return {3, Detail::INPUT_STATE, 1, 0};
    case MovePhase::ADMISSION_STATUS: case MovePhase::POLL_STATUS: return {3, STATUS_WORD, 1, 0};
    case MovePhase::LOOP_MODE: return {3, 0x0015, 1, 0};
    case MovePhase::BASE_POSITION: return {3, COMMANDED_POSITION, 2, 0};
    case MovePhase::BASE_ENCODER: return {3, ENCODER_POSITION, 2, 0};
    case MovePhase::STAGE: return {0x10, first, 6, 0};
    case MovePhase::VERIFY_STAGE: return {3, first, 7, 0};
    case MovePhase::CLEAR: return {6, CONTROL_WORD, 1, 0};
    case MovePhase::START: return {6, CONTROL_WORD, 1, static_cast<uint16_t>(0x10 + slot)};
    case MovePhase::POLL_POSITION:
        return {3, move.prerequisites.endpointSource == EndpointSource::ENCODER ? ENCODER_POSITION : COMMANDED_POSITION, 2, 0};
    }
    return {0, 0, 0, 0};
}
uint64_t stepDeadline(const MoveContext& move) {
    return polling(move) ? move.deadlineUs : move.dispatchDeadlineUs;
}
Status validateParameters(const PositionCommand& command, const PositionOperatingLimits& limits) {
    const auto& segment = command.segment;
    if (command.setup != MoveSetup::WRITE_ALL)
        return unsupported(MoveError::INVALID_REQUEST, "LC57BK finite positioning requires WRITE_ALL");
    if (command.interruption != PositionInterruption::IGNORE)
        return unsupported(MoveError::INVALID_REQUEST, "LC57BK finite positioning does not support busy starts");
    if (command.ramp != MoveRamp::VERIFIED_CONFIGURED)
        return unsupported(MoveError::UNRESOLVED_RAMP, "LC57BK finite positioning requires explicit verified ramp words");
    if (segment.segment >= SEGMENT_COUNT || command.completion > MoveCompletion::TARGET_ARRIVAL)
        return invalid(MoveError::INVALID_REQUEST, "invalid LC57BK position slot or completion contract");
    if (segment.mode & ~(POSITION_RELATIVE_MODE | POSITION_SUCCESSOR_MASK))
        return unsupported(MoveError::INVALID_REQUEST, "automatic successors and undocumented segment mode bits are unsupported");
    if (!limits.maximumRpm || limits.maximumRpm > MAX_SPEED_RPM ||
        !limits.minimumRampMs || limits.minimumRampMs > MAX_RAMP_MS ||
        !segment.speedRpm || segment.speedRpm > limits.maximumRpm ||
        segment.accelerationMs < limits.minimumRampMs || segment.accelerationMs > MAX_RAMP_MS ||
        segment.decelerationMs < limits.minimumRampMs || segment.decelerationMs > MAX_RAMP_MS)
        return failure(MoveError::OPERATING_LIMIT, "LC57BK position speed or ramp is outside the explicit operating envelope");
    return Ok();
}
void encodeCandidate(MoveContext& move) {
    const auto& s = move.command.segment;
    move.words[0] = s.mode;
    move.words[1] = static_cast<uint16_t>(s.targetBits);
    move.words[2] = static_cast<uint16_t>(s.targetBits >> 16);
    move.words[3] = s.speedRpm;
    move.words[4] = s.accelerationMs;
    move.words[5] = s.decelerationMs;
}
Status initialize(MoveContext& move, const PositionCommand& command, const MovePrerequisites& facts,
                  uint32_t operation, const ActionOptions& options, uint64_t now, uint64_t deadline) {
    const auto valid = validateReadBinding(facts.binding.read);
    if (!valid) return invalid(MoveError::INVALID_TARGET, valid.msg);
    if (!facts.binding.coordinateGeneration || !sameReadBinding(facts.binding.read, facts.qualification.binding) ||
        facts.qualification.variant > Variant::CLOSED_LOOP_RC)
        return invalid(MoveError::STALE_CONFIGURATION, "LC57BK position qualification belongs to another binding");
    if (!operation) return invalid(MoveError::INVALID_OPERATION, "zero position operation id");
    if (deadline <= now) return invalid(MoveError::INVALID_DEADLINE, "expired LC57BK position deadline");
    if (!options.pollIntervalUs || !options.maxPolls || options.maxPolls > MAX_POLLS || options.runningPollIntervalUs)
        return invalid(MoveError::INVALID_OPTIONS, "LC57BK requires bounded fixed-interval observation");
    if (!Detail::validInputPolicy(facts.inputMask, facts.inputValue))
        return invalid(MoveError::INVALID_REQUEST, "invalid LC57BK raw input mask or value");
    if (!facts.inputTriggerInhibited || !stationaryEvidence(facts.qualification, facts.binding.read, now, facts.maximumAgeUs))
        return invalid(MoveError::READINESS, "current stationary and inhibited input-trigger evidence required");
    if (!facts.qualification.statusWordQualified && command.completion != MoveCompletion::ACKNOWLEDGED)
        return unsupported(MoveError::READINESS, "LC57BK status word must be qualified for completion");
    const uint64_t expiry = evidenceAgeDeadline(facts.qualification.stationaryObservedUs, facts.maximumAgeUs);
    move.binding = facts.binding;
    move.prerequisites = facts;
    move.command = command;
    move.options = options;
    move.operationId = operation;
    move.servicedUs = move.eligibleUs = now;
    move.deadlineUs = deadline;
    move.dispatchDeadlineUs = expiry < deadline ? expiry : deadline;
    move.state = ActionState::ACTIVE;
    return Ok();
}
Status applyTarget(MoveContext& move, const PreparedTarget& target) {
    if (!nativeWord(target.effectiveNative))
        return unsupported(MoveError::UNRESOLVED_SIGN, "LC57BK target has no reviewed nonnegative encoding");
    if (target.zeroDisplacement)
        return failure(MoveError::INVALID_REQUEST, "zero LC57BK displacement");
    if (observingPosition(move) && target.endpointKnown && !nativeWord(target.endpointNative))
        return unsupported(MoveError::UNRESOLVED_SIGN, "LC57BK endpoint lies outside the qualified nonnegative range");
    move.prepared = target;
    move.command.segment.targetBits = static_cast<uint32_t>(target.effectiveNative);
    encodeCandidate(move);
    return Ok();
}
Status finish(MoveContext& move, ActionOutcome outcome, Status status) {
    move.status = status;
    move.outcome = outcome;
    move.state = (outcome == ActionOutcome::ACKNOWLEDGED || outcome == ActionOutcome::OBSERVED) ?
        ActionState::SUCCEEDED : ActionState::FAILED;
    return Ok();
}
Status finishDeadline(MoveContext& move) {
    return finish(move, ActionOutcome::DEADLINE, failure(MoveError::DEADLINE_EXPIRED, "LC57BK position deadline expired"));
}
void selectPreflight(MoveContext& move) {
    move.phase = move.useEncoder ? MovePhase::LOOP_MODE :
        move.checkBasePosition ? MovePhase::BASE_POSITION :
        move.command.setup == MoveSetup::USE_STORED ? MovePhase::VERIFY_STAGE : MovePhase::STAGE;
}
MovePhase afterBasePosition(const MoveContext& move) {
    return observingEncoder(move) ? MovePhase::BASE_ENCODER : MovePhase::STAGE;
}
Status useFreshBase(MoveContext& move, const uint16_t* words, uint64_t observedUs) {
    const uint32_t current = joinPositionWords(words[0], words[1]);
    if (!nativeWord(current))
        return unsupported(MoveError::UNRESOLVED_SIGN, "LC57BK commanded position pair has unresolved sign");
    const auto& request = move.prepared.requested;
    if (move.compareBaseReference) {
        if (static_cast<int64_t>(current) != move.baseReferenceNative)
            return failure(MoveError::UNRESOLVED_BASIS, "LC57BK commanded position differs from the qualified relative reference");
        return Ok();
    }
    if (request.wrapped && request.basis != RelativeBasis::COMMANDED) {
        if (static_cast<int64_t>(current) == move.prepared.effectiveNative)
            return failure(MoveError::INVALID_REQUEST, "zero LC57BK absolute displacement");
        return Ok();
    }
    AxisReference reference;
    reference.target = move.axis.target;
    reference.configurationGeneration = move.axis.generation;
    reference.idle = reference.stationary = reference.nativeKnown = true;
    reference.basis = request.basis;
    reference.source = ScaleSource::QUALIFIED;
    reference.nativePosition = current;
    reference.observedUs = observedUs;
    reference.nowUs = move.servicedUs;
    PreparedTarget target;
    const auto status = preparePosition(request, move.axis, &reference, target);
    if (!status) return axisStatus(status);
    return applyTarget(move, target);
}

Status parseStep(const MoveContext& move, const Step& step, const ReadEvent& event,
                 uint16_t (&words)[10], FrameError& error) {
    const uint8_t address = move.binding.read.target.address;
    if (step.function == 0x10)
        return parseWriteMultipleRegisters(event.frame, event.length, address, step.reg, move.words, step.count, &error);
    if (step.function == 6)
        return parseWriteSingleRegister(event.frame, event.length, address, step.reg, step.value, SingleWrite::ACTION, &error);
    std::size_t count = 0;
    return parseRegisters(event.frame, event.length, address, step.reg, step.count, words, 10, count, &error);
}
void recordEvidence(MoveContext& move, MoveStepObservation& observed, bool confirmed) {
    auto& evidence = observed.evidence;
    if (evidence.write) {
        evidence.execution = Detail::writeExecution(evidence, confirmed);
        if (move.phase == MovePhase::STAGE) {
            move.setupExecution = evidence.execution;
            move.stagingEvidence = observed;
        } else if (move.phase == MovePhase::CLEAR) {
            move.clearExecution = evidence.execution;
            move.clearEvidence = observed;
        } else if (move.phase == MovePhase::START) {
            move.execution = evidence.execution;
            move.triggerEvidence = observed;
        }
    }
    move.lastEvidence = observed;
}

Status encoderCoordinate(const MoveContext& move, uint32_t bits, PreparedTarget& converted) {
    AxisConfig comparison = move.axis;
    comparison.nativeMinimum = INT64_MIN;
    comparison.nativeMaximum = INT64_MAX;
    comparison.softLimitsKnown = false;
    PositionRequest request;
    request.value = Rational(bits);
    request.unit = PositionUnit::ENCODER_COUNTS;
    request.frame = CoordinateFrame::LOAD;
    request.relative = false;
    request.configurationGeneration = comparison.generation;
    request.rounding = Rounding::NEAREST;
    request.maximumQuantizationError = 0.5;
    return axisStatus(preparePosition(request, comparison, nullptr, converted));
}
bool encoderMatch(const MoveContext& move, const NativeQuantity& exact) {
    const int64_t endpoint = move.prepared.endpointNative;
    const int64_t lower = endpoint - move.prerequisites.encoderToleranceNative;
    const int64_t upper = endpoint + move.prerequisites.encoderToleranceNative;
    if (exact.integral < lower || exact.integral > upper) return false;
    return !exact.numerator || ((exact.integral != lower || !exact.negative) &&
        (exact.integral != upper || exact.negative));
}
bool endpointMatches(const MoveContext& move) {
    if (!observingPosition(move) || !move.prepared.endpointKnown || !nativeWord(move.latestPosition.bits)) return false;
    const int64_t endpoint = move.prepared.endpointNative;
    if (move.prerequisites.endpointSource == EndpointSource::COMMANDED) return move.latestPosition.bits == endpoint;

    // Compare the exact encoder-coordinate fraction at the inclusive caller tolerance.
    PreparedTarget converted;
    if (!encoderCoordinate(move, move.latestPosition.bits, converted)) return false;
    return encoderMatch(move, converted.requestedNative);
}
Status observeStatus(MoveContext& move, const ReadEvent& event, uint16_t word) {
    StateObservation sample;
    sample.binding = move.binding.read;
    sample.operationId = move.operationId;
    sample.rawStatusWord = word;
    sample.flags = Detail::decodeStatusWord(word);
    sample.statusEligibleUs = move.eligibleUs;
    sample.statusEarliestUs = event.earliestUs;
    sample.statusLatestUs = event.latestUs;
    sample.positionsEligibleUs = move.positionEligibleUs;
    sample.positionsEarliestUs = move.positionEarliestUs;
    move.latestStatus = sample;
    ++move.polls;
    if (sample.flags.alarm || sample.flags.limit)
        return finish(move, ActionOutcome::REPLY_ERROR, failure(MoveError::DRIVE_FAULT, "LC57BK reported alarm or limit"));
    const uint64_t acknowledgedUs = move.triggerEvidence.evidence.latestUs;
    move.endpointMatched = endpointMatches(move);
    const bool newEndpoint = move.endpointMatched && (!move.endpointInitiallyMatched || move.positionLowObserved);
    const auto completion = positionCompletion(sample, move.positionLowObserved ? &move.earlierLow : nullptr,
        acknowledgedUs, newEndpoint);
    if (completion != PositionCompletion::UNOBSERVED) {
        move.completion = completion;
        if (!observingPosition(move) || completion == PositionCompletion::QUALIFIED_ENDPOINT)
            return finish(move, ActionOutcome::OBSERVED, Ok());
    }
    if (!sample.flags.positionCompleteBit && sample.statusEarliestUs > acknowledgedUs) {
        move.positionLowObserved = true;
        move.earlierLow = sample;
    }
    if (move.polls >= move.options.maxPolls) {
        return finish(move, ActionOutcome::OBSERVATION_LIMIT,
            failure(MoveError::OBSERVATION_LIMIT, "LC57BK acknowledged position observation budget exhausted"));
    }
    move.eligibleUs = after(move.servicedUs, move.options.pollIntervalUs);
    move.phase = observingPosition(move) ? MovePhase::POLL_POSITION : MovePhase::POLL_STATUS;
    return Ok();
}
Status consume(MoveContext& move, const ReadEvent& event, const uint16_t (&words)[10]) {
    switch (move.phase) {
    case MovePhase::SUBDIVISION:
        move.rawSubdivision = words[0];
        if ((move.common && !validSubdivision(words[0])) ||
            (move.prerequisites.expectedSubdivision && words[0] != move.prerequisites.expectedSubdivision))
            return failure(MoveError::STALE_CONFIGURATION, "LC57BK observed subdivision differs from qualified configuration");
        move.phase = MovePhase::INPUT_CONFIGURATION;
        break;
    case MovePhase::INPUT_CONFIGURATION:
        Detail::decodeInputConfiguration(words, move.rawInputPolarity, move.rawAssignments);
        move.phase = MovePhase::INPUT_STATE;
        break;
    case MovePhase::INPUT_STATE: {
        move.rawInputs = words[0];
        if (!Detail::matchingInputState(move.rawAssignments, move.rawInputs, move.prerequisites.inputMask, move.prerequisites.inputValue))
            return failure(MoveError::READINESS, "LC57BK input policy does not cover the observed assignments and levels");
        if (move.prerequisites.qualification.statusWordQualified) move.phase = MovePhase::ADMISSION_STATUS;
        else selectPreflight(move);
        break;
    }
    case MovePhase::ADMISSION_STATUS: {
        move.rawAdmissionStatus = words[0];
        move.admissionStatusKnown = true;
        const auto flags = Detail::decodeStatusWord(words[0]);
        if (!flags.ready || flags.alarm || flags.limit)
            return failure(MoveError::READINESS, "LC57BK ready, alarm or limit state refused start");
        selectPreflight(move);
        break;
    }
    case MovePhase::LOOP_MODE:
        move.rawLoopMode = words[0];
        if (words[0] != 1)
            return unsupported(MoveError::UNRESOLVED_UNITS, "LC57BK encoder evidence requires active closed loop");
        move.phase = move.checkBasePosition ? MovePhase::BASE_POSITION : afterBasePosition(move);
        break;
    case MovePhase::BASE_POSITION: {
        const auto status = useFreshBase(move, words, event.earliestUs);
        if (!status) return status;
        move.phase = afterBasePosition(move);
        break;
    }
    case MovePhase::BASE_ENCODER: {
        const uint32_t bits = joinPositionWords(words[0], words[1]);
        if (!nativeWord(bits))
            return unsupported(MoveError::UNRESOLVED_SIGN, "LC57BK encoder position pair has unresolved sign");
        PreparedTarget converted;
        const auto status = encoderCoordinate(move, bits, converted);
        if (!status) return status;
        move.initialEncoderPosition.low = words[0]; move.initialEncoderPosition.high = words[1];
        move.initialEncoderPosition.bits = bits;
        move.endpointInitiallyMatched = encoderMatch(move, converted.requestedNative);
        move.phase = MovePhase::STAGE;
        break;
    }
    case MovePhase::STAGE:
        move.phase = MovePhase::VERIFY_STAGE;
        break;
    case MovePhase::VERIFY_STAGE:
        move.rawDelay = words[6]; move.delayKnown = true;
        if (move.command.setup == MoveSetup::USE_STORED) {
            SegmentObservation observed;
            observed.segment = move.command.segment.segment;
            observed.rawMode = words[0];
            observed.target.low = words[1];
            observed.target.high = words[2];
            observed.speedRpm = words[3];
            observed.rawAccelerationTime = words[4];
            observed.rawDecelerationTime = words[5];
            observed.rawDelay = words[6];
            SegmentCandidate candidate;
            const auto checked = decodeSegment(observed, candidate);
            if (!checked) return checked;
            auto& segment = move.command.segment;
            segment.mode = words[0];
            segment.targetBits = candidate.targetBits;
            segment.speedRpm = candidate.speedRpm;
            segment.accelerationMs = candidate.accelerationMs;
            segment.decelerationMs = candidate.decelerationMs;
            auto parameters = move.command;
            parameters.setup = MoveSetup::WRITE_ALL;
            const auto withinLimits = validateParameters(parameters, move.prerequisites.limits);
            if (!withinLimits) return withinLimits;
            if (candidate.relative && !candidate.targetBits)
                return failure(MoveError::INVALID_REQUEST, "zero LC57BK relative displacement");
            encodeCandidate(move);
        }
        for (uint8_t i = 0; i < 6; ++i)
            if (words[i] != move.words[i]) return failure(MoveError::STALE_CONFIGURATION, "LC57BK segment readback differs from staged candidate");
        move.stageVerified = true;
        move.phase = MovePhase::CLEAR;
        break;
    case MovePhase::CLEAR:
        move.phase = MovePhase::START;
        break;
    case MovePhase::START:
        if (move.command.completion == MoveCompletion::ACKNOWLEDGED)
            return finish(move, ActionOutcome::ACKNOWLEDGED, Ok());
        move.eligibleUs = after(move.servicedUs, move.options.pollIntervalUs);
        move.phase = observingPosition(move) ? MovePhase::POLL_POSITION : MovePhase::POLL_STATUS;
        break;
    case MovePhase::POLL_POSITION:
        move.latestPosition.low = words[0]; move.latestPosition.high = words[1];
        move.latestPosition.bits = joinPositionWords(words[0], words[1]);
        move.positionEligibleUs = move.eligibleUs;
        move.positionEarliestUs = event.earliestUs;
        move.phase = MovePhase::POLL_STATUS;
        break;
    case MovePhase::POLL_STATUS:
        return observeStatus(move, event, words[0]);
    }
    return Ok();
}
} // namespace

Status prepareNativeMove(MoveContext& output, const PositionCommand& command, const MovePrerequisites& facts,
                         uint32_t operation, const ActionOptions& options, uint64_t now, uint64_t deadline) noexcept {
    if (command.completion == MoveCompletion::TARGET_ARRIVAL)
        return unsupported(MoveError::UNRESOLVED_UNITS, "target arrival needs a qualified common position request");
    const auto candidate = validateParameters(command, facts.limits);
    if (!candidate) return candidate;
    if (!nativeWord(command.segment.targetBits))
        return unsupported(MoveError::UNRESOLVED_SIGN, "negative or out-of-range LC57BK target word");
    if (relative(command.segment) && !command.segment.targetBits)
        return failure(MoveError::INVALID_REQUEST, "zero LC57BK relative displacement");
    MoveContext next;
    const auto admitted = initialize(next, command, facts, operation, options, now, deadline);
    if (!admitted) return admitted;
    encodeCandidate(next);
    output = next;
    return Ok();
}

Status prepareStoredSegment(MoveContext& output, SegmentIndex index, MoveCompletion completion,
        const MovePrerequisites& facts, uint32_t operation, const ActionOptions& options, uint64_t now,
        uint64_t deadline) noexcept {
    if (!validSegment(index) || completion > MoveCompletion::NATIVE_COMPLETE)
        return invalid(MoveError::INVALID_REQUEST, "invalid LC57BK stored segment index or completion");
    if (!facts.limits.maximumRpm || facts.limits.maximumRpm > MAX_SPEED_RPM ||
        !facts.limits.minimumRampMs || facts.limits.minimumRampMs > MAX_RAMP_MS)
        return failure(MoveError::OPERATING_LIMIT, "LC57BK stored segment needs an explicit operating envelope");
    PositionCommand command;
    command.segment.segment = static_cast<uint8_t>(index);
    command.completion = completion;
    command.setup = MoveSetup::USE_STORED;
    command.ramp = MoveRamp::VERIFIED_CONFIGURED;
    MoveContext next;
    const auto admitted = initialize(next, command, facts, operation, options, now, deadline);
    if (admitted) output = next;
    return admitted;
}

Status prepareMove(MoveContext& output, const PositionCommand& command, const MoveRequest& request,
                   const AxisConfig& axis, const AxisReference* suppliedReference, const MovePrerequisites& facts,
                   uint32_t operation, const ActionOptions& options, uint64_t now, uint64_t deadline) noexcept {
    const auto& position = request.position;
    if (!ProbeDetail::sameTarget(axis.target, facts.binding.read.target) || axis.generation != facts.binding.coordinateGeneration ||
        position.configurationGeneration != axis.generation)
        return invalid(MoveError::STALE_CONFIGURATION, "LC57BK axis target or coordinate generation differs");
    if (position.relative && (!facts.relativeBasisVerified || position.basis != facts.relativeBasis ||
        position.basis > RelativeBasis::QUEUED || !(axis.supportedRelativeBases & (1u << unsigned(position.basis)))))
        return unsupported(MoveError::UNRESOLVED_BASIS, "LC57BK relative basis is not qualified for this request");
    if (!facts.nativeScaleQualified || !qualifiedScale(axis.units.commandStepsPerMotorTurn) || !validSubdivision(facts.expectedSubdivision))
        return unsupported(MoveError::UNRESOLVED_UNITS, "LC57BK common position requires qualified native scale and matching subdivision");
    if (command.completion == MoveCompletion::ACKNOWLEDGED || !facts.qualification.statusWordQualified)
        return unsupported(MoveError::READINESS, "LC57BK common position requires qualified drive status observation");
    const auto valid = validateAxisConfig(axis);
    if (!valid) return axisStatus(valid);
    const bool targetArrival = command.completion == MoveCompletion::TARGET_ARRIVAL;
    if (targetArrival && facts.endpointSource > EndpointSource::ENCODER)
        return invalid(MoveError::INVALID_REQUEST, "invalid LC57BK endpoint source");
    if (targetArrival && facts.endpointSource == EndpointSource::COMMANDED && !facts.commandedPositionQualified)
        return unsupported(MoveError::UNRESOLVED_UNITS, "LC57BK command-coordinate endpoint source is unqualified");
    const bool encoderEndpoint = targetArrival && facts.endpointSource == EndpointSource::ENCODER;
    const bool encoderUnits = position.unit == PositionUnit::ENCODER_COUNTS;
    const bool needsEncoderOrigin = encoderEndpoint || (encoderUnits && !position.relative);
    if ((encoderEndpoint || encoderUnits) && (facts.qualification.variant != Variant::CLOSED_LOOP_RC ||
        !facts.encoderPositionQualified || !qualifiedEncoderScale(axis.units) ||
        (needsEncoderOrigin && (!axis.encoderOriginKnown || axis.encoderOriginSource != ScaleSource::QUALIFIED))))
        return unsupported(MoveError::UNRESOLVED_UNITS, "LC57BK encoder position requires RC hardware and independent scale and origin evidence");

    PositionCommand candidate = command;
    candidate.setup = request.setup;
    candidate.ramp = request.ramp;
    candidate.segment.speedRpm = request.speedRpm;
    candidate.segment.mode &= static_cast<uint16_t>(~POSITION_RELATIVE_MODE);
    if (position.relative) candidate.segment.mode |= POSITION_RELATIVE_MODE;
    candidate.segment.targetBits = 0;
    const auto checked = validateParameters(candidate, facts.limits);
    if (!checked) return checked;

    MoveContext next;
    const auto admitted = initialize(next, candidate, facts, operation, options, now, deadline);
    if (!admitted) return admitted;
    next.common = true;
    next.axis = axis;
    next.useEncoder = encoderEndpoint || encoderUnits;
    next.prepared.requested = position;
    if (encoderEndpoint) {
        PreparedTarget mappedZero;
        const auto mapping = encoderCoordinate(next, 0, mappedZero);
        if (!mapping) return mapping;
    }

    const bool endpointLimits = axis.softLimitsKnown || axis.nativeMinimum != INT64_MIN || axis.nativeMaximum != INT64_MAX;
    const bool needsReference = position.wrapped || (position.relative && (endpointLimits || targetArrival));
    const bool freshCommandReference = needsReference && position.basis == RelativeBasis::COMMANDED && facts.commandedPositionQualified;
    next.checkBasePosition = freshCommandReference || (!position.relative && facts.commandedPositionQualified);
    const AxisReference* reference = needsReference && !freshCommandReference ? suppliedReference : nullptr;
    if (needsReference && !freshCommandReference && (!reference || !reference->nativeKnown ||
        reference->source != ScaleSource::QUALIFIED || !reference->idle || !reference->stationary))
        return unsupported(MoveError::UNRESOLVED_BASIS, "LC57BK position requires qualified reference for this basis");
    if (position.relative && reference) {
        if (!facts.commandedPositionQualified || !facts.commandedPositionMatchesBasis ||
            !nativeWord(reference->nativePosition))
            return unsupported(MoveError::UNRESOLVED_BASIS, "LC57BK relative endpoint needs a comparable stationary basis reference");
        next.checkBasePosition = next.compareBaseReference = true;
        next.baseReferenceNative = reference->nativePosition;
    }

    AxisReference fresh;
    if (reference) {
        fresh = *reference;
        fresh.nowUs = now;
        if (fresh.maximumAgeUs) {
            const uint64_t expiry = after(after(fresh.observedUs, fresh.maximumAgeUs), 1);
            if (expiry < next.dispatchDeadlineUs) next.dispatchDeadlineUs = expiry;
        }
    }
    if (!(freshCommandReference && position.wrapped)) {
        AxisConfig conversion = axis;
        if (freshCommandReference) conversion.softLimitsKnown = false;
        PreparedTarget target;
        const auto converted = preparePosition(position, conversion, reference ? &fresh : nullptr, target);
        if (!converted) return axisStatus(converted);
        const auto usable = applyTarget(next, target);
        if (!usable) return usable;
    }
    output = next;
    return Ok();
}

Status nextMove(const MoveContext& move, uint64_t now, PreparedMove& output) noexcept {
    if (move.state != ActionState::ACTIVE) return invalid(MoveError::INVALID_STATE, "LC57BK position is not active");
    if (now < move.servicedUs) return invalid(MoveError::CLOCK_ERROR, "position clock moved backwards");
    if (now >= stepDeadline(move)) return failure(MoveError::DEADLINE_EXPIRED, "LC57BK position deadline expired");
    if (now < move.eligibleUs) return invalid(MoveError::INVALID_STATE, "LC57BK position observation is not yet due");
    const Step step = stepFor(move);
    PreparedMove work;
    work.binding = move.binding; work.operationId = move.operationId; work.step = move.step;
    work.function = step.function; work.reg = step.reg; work.count = step.count; work.value = step.value;
    work.deadlineUs = move.deadlineUs; work.dispatchDeadlineUs = stepDeadline(move);
    const uint8_t address = move.binding.read.target.address;
    switch (step.function) {
    case 3: work.length = buildReadRegisters(address, step.reg, step.count, work.bytes, sizeof(work.bytes)); break;
    case 6: work.length = buildWriteSingleRegister(address, step.reg, step.value, SingleWrite::ACTION, work.bytes, sizeof(work.bytes)); break;
    case 0x10: work.length = buildWriteMultipleRegisters(address, step.reg, move.words, step.count, work.bytes, sizeof(work.bytes)); break;
    default: break;
    }
    if (!work.length) return invalid(MoveError::INVALID_STATE, "invalid reviewed LC57BK position step");
    output = work;
    return Ok();
}

Status advanceMove(MoveContext& move, const ActionResponse& response, uint64_t now) noexcept {
    if (move.state != ActionState::ACTIVE) return invalid(MoveError::INVALID_STATE, "LC57BK position is not active");
    if (response.configurationGeneration != move.binding.read.configurationGeneration ||
        response.coordinateGeneration != move.binding.coordinateGeneration)
        return invalid(MoveError::WRONG_CORRELATION, "LC57BK position generation differs");
    const Step step = stepFor(move);
    const std::size_t requestLength = step.function == 0x10 ? MOVE_REQUEST_BYTES : 8;
    const auto& supplied = response.wire;
    const auto& event = supplied.transport;
    const uint64_t deadline = stepDeadline(move);
    const auto envelope = ProbeDetail::checkReadEvent(move.binding.read.target, move.operationId, move.step,
        move.servicedUs, deadline, requestLength, event, now);
    if (!envelope) return envelope;
    const bool frame = event.kind == ReadEventKind::FRAME;
    if ((supplied.txComplete && event.txAccepted != requestLength) ||
        (supplied.responseConfirmed && (!frame || !event.qualified || !supplied.txComplete)) ||
        (frame && event.qualified && event.earliestUs < move.eligibleUs))
        return invalid(MoveError::INVALID_EVENT, "invalid LC57BK position transport evidence");

    MoveStepObservation observed;
    observed.step = move.step; observed.function = step.function; observed.count = step.count;
    observed.evidence = Detail::actionEvidence(step.reg, step.value, step.function != 3, supplied, now);
    auto& evidence = observed.evidence;
    uint16_t words[10] = {};
    if (frame) evidence.status = parseStep(move, step, event, words, evidence.frameError);
    else if (event.kind == ReadEventKind::CANCEL)
        evidence.status = failure(MoveError::CANCELLED, "LC57BK position locally cancelled");
    else if (event.kind == ReadEventKind::DEADLINE)
        evidence.status = failure(MoveError::DEADLINE_EXPIRED, "LC57BK position deadline expired");
    else evidence.status = failure(MoveError::TRANSPORT_FAILURE, "LC57BK position transport failed");
    const bool onTime = event.qualified && event.latestUs <= move.deadlineUs;
    const bool confirmed = frame && onTime && supplied.responseConfirmed && !event.executionUnknown;
    recordEvidence(move, observed, confirmed);
    move.servicedUs = now;
    if (event.kind == ReadEventKind::CANCEL || response.cancelContinuation)
        return finish(move, ActionOutcome::CANCELLED, failure(MoveError::CANCELLED, "LC57BK position locally cancelled"));
    if (event.kind == ReadEventKind::DEADLINE || (frame && event.qualified && !onTime)) return finishDeadline(move);
    if (!frame) return finish(move, ActionOutcome::TRANSPORT_ERROR, evidence.status);
    if (!event.qualified) return finish(move, ActionOutcome::TIMING_UNQUALIFIED,
        failure(MoveError::TIMING_UNQUALIFIED, "LC57BK position closure timing is unqualified"));
    if (!evidence.status) return finish(move, ActionOutcome::REPLY_ERROR, evidence.status);
    if (!confirmed) return finish(move, ActionOutcome::UNCONFIRMED_RESPONSE,
        failure(MoveError::UNCONFIRMED_RESPONSE, "LC57BK position response source is unconfirmed"));

    const MovePhase phase = move.phase;
    if (phase != MovePhase::POLL_STATUS && phase != MovePhase::POLL_POSITION) move.eligibleUs = now;
    const auto consumed = consume(move, event, words);
    if (!consumed) return finish(move, ActionOutcome::REPLY_ERROR, consumed);
    if (move.state != ActionState::ACTIVE) return Ok();
    ++move.step;
    if (now >= stepDeadline(move)) return finishDeadline(move);
    return Ok();
}

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
