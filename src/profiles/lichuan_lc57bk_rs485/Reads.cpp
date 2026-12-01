// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Reads.h"
#include "ReadTuple.h"
#include "../../ProbeEvidence.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {
namespace {
using ProbeDetail::invalid;
using ProbeDetail::failure;
constexpr uint16_t LOOP_MODE = 0x0015;
constexpr uint16_t ALTERNATE_STATUS = 0x2403;
constexpr uint8_t REQUEST_BYTES = 8;
constexpr uint8_t READ_WORDS = (READ_MAX_REPLY_BYTES - 5) / 2;
struct Window { uint16_t first, count; };
constexpr Window CONFIG[] = {{0x0008, 1}, {0x0010, 8}, {0x001E, 11}, {0x0300, 1}, {0x2413, 2}};
constexpr Window STATE[] = {{LOOP_MODE, 1}, {0x030B, 1}, {0x030D, 1}, {0x0312, 4},
                            {0x0317, 1}, {0x0319, 1}, {STATUS_WORD, 1}, {ALTERNATE_STATUS, 1}};
static_assert(sizeof(STATE) / sizeof(*STATE) == READ_MAX_STEPS, "state plan bound");
static_assert(CONFIG[2].count == READ_WORDS, "typed read reply bound");
static_assert(READ_MAX_REPLY_BYTES <= MAX_RESPONSE_LEN, "reviewed wire reply bound");

uint8_t steps(ReadKind kind) {
    switch (kind) {
    case ReadKind::CONFIG: return sizeof(CONFIG) / sizeof(*CONFIG);
    case ReadKind::STATE: return READ_MAX_STEPS;
    case ReadKind::SEGMENT: case ReadKind::VELOCITY_PARAMETERS: case ReadKind::HOMING_PARAMETERS: return 1;
    }
    return 0;
}
Window window(const ReadRequest& request, uint8_t step) {
    if (step >= steps(request.kind)) return {0, 0};
    switch (request.kind) {
    case ReadKind::CONFIG: return CONFIG[step];
    case ReadKind::STATE: return STATE[step];
    case ReadKind::SEGMENT: return {static_cast<uint16_t>(0x2600 + 8 * request.segment), 7};
    case ReadKind::VELOCITY_PARAMETERS: return {0x2409, 3};
    case ReadKind::HOMING_PARAMETERS: return {0x240C, 7};
    }
    return {0, 0};
}
void finish(ReadContext& context, ReadOutcome outcome, Status status) {
    context.outcome = outcome; context.status = status;
    context.state = outcome == ReadOutcome::SUCCESS ? ReadState::SUCCEEDED : ReadState::FAILED;
}
Status publishable(const ReadContext& context, ReadKind kind) {
    if (context.request.kind != kind) return invalid(ReadError::WRONG_KIND, "wrong LC57BK read kind");
    if (context.state != ReadState::SUCCEEDED || context.step != steps(kind))
        return invalid(ReadError::NOT_COMPLETE, "LC57BK read is incomplete");
    return Ok();
}
Status words(const ReadContext& context, uint8_t step, uint16_t* output, std::size_t capacity) {
    const auto& observation = context.observations[step];
    const auto expected = window(context.request, step);
    std::size_t count = 0;
    return parseRegisters(observation.raw, observation.length, context.binding.target.address,
        expected.first, expected.count, output, capacity, count);
}
void bind(ObservationHeader& observation, const ReadContext& context) {
    observation.binding = context.binding;
    observation.operationId = context.operationId;
}
LoopMode loopMode(uint16_t word) {
    return word == 0 ? LoopMode::OPEN : word == 1 ? LoopMode::CLOSED : LoopMode::UNKNOWN;
}
BinarySetting binary(uint16_t word) {
    return word == 0 ? BinarySetting::OFF : word == 1 ? BinarySetting::ON : BinarySetting::UNKNOWN;
}
RawPair pair(const uint16_t* words) {
    RawPair result;
    result.low = words[0]; result.high = words[1]; result.bits = joinPositionWords(result.low, result.high);
    return result;
}
bool postAck(const StateObservation& sample, uint64_t ackUs) {
    return sample.flags.decoded && sample.operationId && validateReadBinding(sample.binding) &&
        sample.statusEligibleUs >= ackUs && sample.statusEarliestUs > ackUs &&
        sample.statusLatestUs >= sample.statusEarliestUs;
}
bool before(const StateObservation& low, const StateObservation& high, uint64_t ackUs) {
    return postAck(low, ackUs) && low.operationId != high.operationId &&
        low.statusLatestUs < high.statusEarliestUs && sameReadBinding(low.binding, high.binding);
}
} // namespace

Status validateReadBinding(const ReadBinding& binding) noexcept {
    const auto& target = binding.target;
    if (!target.id || !target.generation || !target.address || target.address > 247)
        return invalid(ReadError::INVALID_TARGET, "invalid LC57BK read target");
    if (!binding.configurationGeneration)
        return invalid(ReadError::INVALID_CONFIGURATION, "zero LC57BK configuration generation");
    if (!Detail::validReadTuple(binding.activeSerial))
        return invalid(ReadError::INVALID_TUPLE, "LC57BK requires a declared 9600/19200/38400 8N1 tuple");
    return Ok();
}
bool sameReadBinding(const ReadBinding& a, const ReadBinding& b) noexcept {
    const auto& at = a.activeSerial;
    const auto& bt = b.activeSerial;
    return ProbeDetail::sameTarget(a.target, b.target) && a.configurationGeneration == b.configurationGeneration &&
        at.known == bt.known && at.baud == bt.baud && at.dataBits == bt.dataBits &&
        at.parity == bt.parity && at.stopBits == bt.stopBits;
}
bool stationaryEvidence(const ReadQualification& fact, const ReadBinding& binding, uint64_t nowUs,
                        uint64_t maximumAgeUs) noexcept {
    return fact.stationaryQualified && validateReadBinding(binding) && sameReadBinding(fact.binding, binding) &&
        evidenceAgeValid(fact.stationaryObservedUs, nowUs, maximumAgeUs);
}
ReadCapabilities readCapabilities() noexcept {
    ReadCapabilities caps;
    caps.probe = caps.config = caps.state = caps.velocityParameters = caps.homingParameters = true;
    caps.maxSteps = READ_MAX_STEPS; caps.maxReplyBytes = READ_MAX_REPLY_BYTES;
    return caps;
}

Status prepareRead(ReadContext& output, const ReadBinding& binding, const ReadRequest& request,
                   uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs,
                   const ReadQualification* qualification) noexcept {
    const Status bindingStatus = validateReadBinding(binding);
    if (!bindingStatus) return bindingStatus;
    if (!operationId) return invalid(ReadError::INVALID_OPERATION, "zero read operation id");
    if (deadlineUs <= nowUs) return invalid(ReadError::INVALID_DEADLINE, "expired LC57BK read deadline");
    if (!steps(request.kind) || (request.kind == ReadKind::SEGMENT && request.segment >= SEGMENT_COUNT))
        return Status(Err::UNSUPPORTED, static_cast<int32_t>(request.kind), "unsupported LC57BK read");
    if (request.kind != ReadKind::SEGMENT && request.segment)
        return invalid(ReadError::INVALID_CONFIGURATION, "segment index applies only to segment reads");
    if (qualification && (!sameReadBinding(binding, qualification->binding) ||
        qualification->variant > Variant::CLOSED_LOOP_RC ||
        (qualification->stationaryQualified && qualification->stationaryObservedUs > nowUs)))
        return invalid(ReadError::INVALID_CONFIGURATION, "invalid LC57BK qualification binding");
    for (uint8_t i = 0; i < steps(request.kind); ++i) {
        const auto w = window(request, i);
        const Status status = validateReadRegistersRequest(binding.target.address, w.first, w.count);
        if (!status) return status;
    }
    ReadContext prepared;
    prepared.binding = binding; prepared.qualification.binding = binding;
    if (qualification) prepared.qualification = *qualification;
    prepared.request = request; prepared.operationId = operationId;
    prepared.servicedUs = nowUs; prepared.deadlineUs = deadlineUs; prepared.state = ReadState::ACTIVE;
    output = prepared;
    return Ok();
}
Status nextRead(const ReadContext& context, uint64_t nowUs, PreparedRead& output) noexcept {
    if (context.state != ReadState::ACTIVE || context.step >= steps(context.request.kind))
        return invalid(ReadError::INVALID_STATE, "LC57BK read is not active");
    if (nowUs < context.servicedUs) return invalid(ReadError::CLOCK_ERROR, "read clock moved backwards");
    if (nowUs >= context.deadlineUs) return failure(ReadError::DEADLINE_EXPIRED, "read deadline expired");
    PreparedRead next;
    const auto w = window(context.request, context.step);
    next.binding = context.binding; next.operationId = context.operationId; next.step = context.step;
    next.first = w.first; next.count = w.count; next.deadlineUs = context.deadlineUs;
    next.length = buildReadRegisters(context.binding.target.address, w.first, w.count, next.bytes, sizeof(next.bytes));
    if (!next.length) return invalid(ReadError::INVALID_STATE, "invalid LC57BK read window");
    output = next;
    return Ok();
}
Status advanceRead(ReadContext& context, const ReadResponse& response, uint64_t nowUs) noexcept {
    if (context.state != ReadState::ACTIVE || context.step >= steps(context.request.kind))
        return invalid(ReadError::INVALID_STATE, "LC57BK read is not active");
    if (response.configurationGeneration != context.binding.configurationGeneration)
        return invalid(ReadError::WRONG_CORRELATION, "LC57BK configuration generation differs");
    const auto& event = response.transport;
    const Status envelope = ProbeDetail::checkReadEvent(context.binding.target, context.operationId, context.step,
        context.servicedUs, context.deadlineUs, REQUEST_BYTES, event, nowUs);
    if (!envelope) return envelope;
    if (response.responseConfirmed && (event.kind != ReadEventKind::FRAME || !event.qualified))
        return invalid(ReadError::INVALID_EVENT, "invalid read response attribution");
    const auto w = window(context.request, context.step);
    ReadStepObservation observed;
    observed.first = w.first; observed.count = w.count; observed.event = event.kind;
    observed.receivedLength = event.length;
    observed.length = event.length < sizeof(observed.raw) ? event.length : sizeof(observed.raw);
    if (observed.length) std::memcpy(observed.raw, event.frame, observed.length);
    observed.qualified = event.qualified; observed.responseConfirmed = response.responseConfirmed;
    observed.eligibleUs = context.servicedUs;
    observed.earliestUs = event.earliestUs; observed.latestUs = event.latestUs; observed.deliveredUs = nowUs;
    observed.transportDetail = event.transportDetail; observed.txAccepted = event.txAccepted;
    observed.executionUnknown = event.executionUnknown;
    context.servicedUs = nowUs;
    ReadOutcome outcome = ReadOutcome::REPLY_ERROR;
    switch (event.kind) {
    case ReadEventKind::CANCEL:
        outcome = ReadOutcome::CANCELLED;
        observed.status = failure(ReadError::CANCELLED, "read locally cancelled");
        break;
    case ReadEventKind::DEADLINE:
        outcome = ReadOutcome::DEADLINE;
        observed.status = failure(ReadError::DEADLINE_EXPIRED, "read deadline expired");
        break;
    case ReadEventKind::TRANSPORT_FAILURE:
        outcome = ReadOutcome::TRANSPORT_ERROR;
        observed.status = failure(ReadError::TRANSPORT_FAILURE, "read transport failed");
        break;
    case ReadEventKind::FRAME:
        if (!event.qualified) {
            outcome = ReadOutcome::TIMING_UNQUALIFIED;
            observed.status = failure(ReadError::TIMING_UNQUALIFIED, "read closure timing is unqualified");
        } else if (event.latestUs > context.deadlineUs) {
            outcome = ReadOutcome::DEADLINE;
            observed.status = failure(ReadError::DEADLINE_EXPIRED, "read closure exceeds deadline");
        } else {
            observed.status = validateReadResponseExpected(event.frame, event.length, context.binding.target.address,
                w.first, w.count, &observed.frameError);
            if (observed.status && (!response.responseConfirmed || event.executionUnknown))
                observed.status = Status(Err::FRAME_ERROR, 0, "read response attribution is unconfirmed");
        }
        break;
    }
    context.observations[context.step] = observed;
    if (!observed.status) finish(context, outcome, observed.status);
    else if (++context.step == steps(context.request.kind)) finish(context, ReadOutcome::SUCCESS, Ok());
    else if (nowUs >= context.deadlineUs) finish(context, ReadOutcome::DEADLINE,
        failure(ReadError::DEADLINE_EXPIRED, "read budget exhausted before next step"));
    return Ok();
}

Status getConfig(const ReadContext& context, ConfigObservation& output) noexcept {
    Status status = publishable(context, ReadKind::CONFIG);
    if (!status) return status;
    uint16_t enable[1], motor[8], inputs[11], mask[1], stop[2];
    if (!(status = words(context, 0, enable, 1)) || !(status = words(context, 1, motor, 8)) ||
        !(status = words(context, 2, inputs, 11)) || !(status = words(context, 3, mask, 1)) ||
        !(status = words(context, 4, stop, 2))) return status;
    ConfigObservation observed;
    bind(observed, context);
    observed.rawDefaultEnable = enable[0]; observed.defaultEnable = binary(enable[0]);
    observed.rawSubdivision = motor[0]; observed.rawEncoderLines = motor[3];
    observed.rawLoopMode = motor[5]; observed.loopMode = loopMode(motor[5]);
    observed.homeTimeoutMs = motor[6];
    observed.rawPowerOnHome = motor[7]; observed.powerOnHome = binary(motor[7]);
    observed.subdivisionInDocumentedRange = motor[0] >= 200 && motor[0] <= 60000;
    observed.encoderLinesInDocumentedRange = motor[3] >= 1000 && motor[3] <= 30000;
    observed.rawClearOnEnable = inputs[0]; observed.clearOnEnable = binary(inputs[0]);
    observed.rawInputPolarity = inputs[1]; observed.rawFaultDetectionMask = mask[0];
    for (uint8_t i = 0; i < INPUT_COUNT; ++i) {
        auto& input = observed.inputs[i];
        input.raw = inputs[4 + 2 * i];
        if ((input.raw >= 32 && input.raw <= 42) || input.raw == 44 || input.raw == 45)
            input.function = static_cast<InputFunction>(input.raw);
        input.polarity = (inputs[1] & (1u << i)) ? InputPolarity::NORMALLY_OPEN : InputPolarity::NORMALLY_CLOSED;
    }
    observed.rawStopTime = stop[0]; observed.rawEmergencyStopTime = stop[1];
    output = observed;
    return Ok();
}
Status getState(const ReadContext& context, StateObservation& output) noexcept {
    Status status = publishable(context, ReadKind::STATE);
    if (!status) return status;
    uint16_t mode[1], inputs[1], outputs[1], positions[4], speed[1], absolute[1], primary[1], alternate[1];
    if (!(status = words(context, 0, mode, 1)) || !(status = words(context, 1, inputs, 1)) ||
        !(status = words(context, 2, outputs, 1)) || !(status = words(context, 3, positions, 4)) ||
        !(status = words(context, 4, speed, 1)) || !(status = words(context, 5, absolute, 1)) ||
        !(status = words(context, 6, primary, 1)) || !(status = words(context, 7, alternate, 1))) return status;
    StateObservation observed;
    bind(observed, context);
    observed.variant = context.qualification.variant;
    observed.rawLoopMode = mode[0]; observed.loopMode = loopMode(mode[0]);
    observed.rawInputs = inputs[0]; observed.rawOutputs = outputs[0];
    observed.commandedPosition = pair(positions); observed.feedbackPosition = pair(positions + 2);
    observed.encoderFeedbackSelected = encoderIndexCandidate(observed.variant) && observed.loopMode == LoopMode::CLOSED;
    observed.rawSpeed = speed[0]; observed.rawAbsoluteSpeed = absolute[0];
    observed.rawStatusWord = primary[0]; observed.rawAlternateStatus = alternate[0];
    observed.statusEligibleUs = context.observations[6].eligibleUs;
    observed.statusEarliestUs = context.observations[6].earliestUs;
    observed.statusLatestUs = context.observations[6].latestUs;
    observed.positionsEligibleUs = context.observations[3].eligibleUs;
    observed.positionsEarliestUs = context.observations[3].earliestUs;
    if (context.qualification.statusWordQualified && sameReadBinding(context.binding, context.qualification.binding)) {
        const uint16_t raw = observed.rawStatusWord;
        observed.flags.decoded = true;
        observed.flags.ready = (raw & 1u) != 0;
        observed.flags.alarm = (raw & STATUS_ALARM_MASK) != 0;
        observed.flags.positionCompleteBit = (raw & 4u) != 0;
        observed.flags.homeCompleteBit = (raw & 8u) != 0;
        observed.flags.speedReached = (raw & 16u) != 0;
        observed.flags.limit = (raw & 32u) != 0;
    }
    output = observed;
    return Ok();
}
Status getSegment(const ReadContext& context, SegmentObservation& output) noexcept {
    Status status = publishable(context, ReadKind::SEGMENT);
    if (!status) return status;
    uint16_t raw[7];
    if (!(status = words(context, 0, raw, 7))) return status;
    SegmentObservation observed;
    bind(observed, context);
    observed.segment = context.request.segment; observed.rawMode = raw[0];
    observed.relative = (raw[0] & 0x80) != 0; observed.automaticSuccessor = (raw[0] & 0x8000) != 0;
    observed.successor = static_cast<uint8_t>((raw[0] >> 8) & 7u);
    observed.target = pair(raw + 1);
    observed.speedRpm = raw[3]; observed.rawAccelerationTime = raw[4];
    observed.rawDecelerationTime = raw[5]; observed.rawDelay = raw[6];
    output = observed;
    return Ok();
}
Status getVelocityParameters(const ReadContext& context, VelocityParametersObservation& output) noexcept {
    Status status = publishable(context, ReadKind::VELOCITY_PARAMETERS);
    if (!status) return status;
    uint16_t raw[3];
    if (!(status = words(context, 0, raw, 3))) return status;
    VelocityParametersObservation observed;
    bind(observed, context);
    observed.rawSpeed = raw[0]; observed.accelerationMs = raw[1]; observed.decelerationMs = raw[2];
    output = observed;
    return Ok();
}
Status getHomingParameters(const ReadContext& context, HomingParametersObservation& output) noexcept {
    Status status = publishable(context, ReadKind::HOMING_PARAMETERS);
    if (!status) return status;
    uint16_t raw[7];
    if (!(status = words(context, 0, raw, 7))) return status;
    HomingParametersObservation observed;
    bind(observed, context);
    observed.rawMethod = raw[0]; observed.position = pair(raw + 1);
    observed.searchSpeedRpm = raw[3]; observed.returnSpeedRpm = raw[4];
    observed.accelerationMs = raw[5]; observed.decelerationMs = raw[6];
    output = observed;
    return Ok();
}
PositionCompletion positionCompletion(const StateObservation& current, const StateObservation* earlierLow,
                                      uint64_t acknowledgedUs, bool qualifiedEndpointMatch) noexcept {
    const auto& flags = current.flags;
    if (!postAck(current, acknowledgedUs) || flags.alarm || flags.limit || !flags.positionCompleteBit)
        return PositionCompletion::UNOBSERVED;
    if (qualifiedEndpointMatch && current.positionsEligibleUs >= acknowledgedUs &&
        current.positionsEarliestUs > acknowledgedUs) return PositionCompletion::QUALIFIED_ENDPOINT;
    if (earlierLow && before(*earlierLow, current, acknowledgedUs) && !earlierLow->flags.positionCompleteBit &&
        !earlierLow->flags.alarm && !earlierLow->flags.limit) return PositionCompletion::NATIVE_COMPLETE;
    return PositionCompletion::UNOBSERVED;
}
bool homeComplete(const StateObservation& current, const StateObservation& earlierLow, uint64_t acknowledgedUs) noexcept {
    return postAck(current, acknowledgedUs) && !current.flags.alarm && current.flags.homeCompleteBit &&
        before(earlierLow, current, acknowledgedUs) && !earlierLow.flags.alarm && !earlierLow.flags.homeCompleteBit;
}

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
