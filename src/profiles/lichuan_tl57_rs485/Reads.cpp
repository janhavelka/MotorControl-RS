// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Reads.h"
#include "Binding.h"
#include "../../ProbeEvidence.h"
#include "../../rtu/Frame.h"
#include <cstring>

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {
namespace {
using ProbeDetail::invalid;
using ProbeDetail::failure;
struct Window { uint16_t first, count; };
struct Plan { const Window* windows; uint8_t count; };
constexpr Window VERSIONS[] = {{0x0001, 2}};
constexpr Window STATE[] = {{Detail::STATE_FIRST, Detail::STATE_WORDS}};
enum ConfigStep : uint8_t { DI, DO, CONTROL, BAUD, POSITION, HOME, FACTORY_MODE, FACTORY_TUNING };
constexpr Window CONFIG[] = {
    {0x0010, 6}, {0x001A, 4}, {0x001F, 8}, {0x0028, 1},
    {Detail::MOTION_FIRST, Detail::MOTION_WORDS}, {0x0040, 11}, {0x0100, 8}, {0x0109, 17},
};
static_assert(sizeof(CONFIG) / sizeof(*CONFIG) == READ_MAX_STEPS, "read context holds all config steps");

Plan plan(ReadKind kind) noexcept {
    switch (kind) {
    case ReadKind::VERSIONS: return {VERSIONS, 1};
    case ReadKind::STATE: return {STATE, 1};
    case ReadKind::CONFIGURATION: return {CONFIG, READ_MAX_STEPS};
    }
    return {nullptr, 0};
}

bool validInterpretation(const ReadInterpretation& declared) noexcept {
    return declared.variant <= Variant::ENCODER_TLC && declared.activeLoop <= LoopMode::CLOSED &&
        (declared.activeLoop != LoopMode::CLOSED || declared.variant == Variant::ENCODER_TLC);
}

PositionMeaning positionMeaning(const ReadInterpretation& declared) noexcept {
    if (declared.activeLoop == LoopMode::OPEN || declared.variant == Variant::ENCODERLESS_TLO)
        return PositionMeaning::COMMAND_PULSES;
    if (declared.activeLoop == LoopMode::CLOSED) return PositionMeaning::UNSCALED_FEEDBACK;
    return PositionMeaning::UNRESOLVED;
}

Status active(const ReadContext& read, Plan p, uint64_t nowUs) noexcept {
    if (read.state != ReadState::ACTIVE || read.attempts >= p.count)
        return invalid(ReadError::INVALID_STATE, "TL57 read has no pending step");
    if (nowUs < read.servicedUs) return invalid(ReadError::CLOCK_ERROR, "TL57 read clock moved backwards");
    return Ok();
}

Status publishable(const ReadContext& read, ReadKind kind) noexcept {
    if (read.kind != kind) return invalid(ReadError::WRONG_KIND, "TL57 read kind differs");
    if (read.state != ReadState::SUCCEEDED || read.attempts != plan(kind).count)
        return invalid(ReadError::NOT_COMPLETE, "TL57 read has no complete observation");
    return Ok();
}

Status words(const ReadContext& read, uint8_t step, uint16_t* output, std::size_t capacity) noexcept {
    const Window window = plan(read.kind).windows[step];
    const auto& evidence = read.steps[step];
    std::size_t written = 0;
    return parseRegisters(evidence.raw, evidence.length, {read.binding.target.address, window.first, window.count},
                          output, capacity, written);
}

void bind(ObservationHeader& observation, const ReadContext& read) noexcept {
    observation.binding = read.binding;
    observation.operationId = read.operationId;
    observation.earliestUs = read.steps[0].earliestUs;
    observation.latestUs = read.steps[read.attempts - 1].latestUs;
}

int16_t signedWord(uint16_t word) noexcept {
    const int32_t value = word <= 0x7FFFu ? static_cast<int32_t>(word) : static_cast<int32_t>(word) - 0x10000;
    return static_cast<int16_t>(value);
}

Status interpretReply(const ReadContext& read, const ReadResponse& response, Window window,
                      ReadOutcome& outcome) noexcept {
    const auto& event = response.transport;
    if (event.kind == ReadEventKind::CANCEL) {
        outcome = ReadOutcome::CANCELLED;
        return failure(ReadError::CANCELLED, "TL57 read was cancelled");
    }
    if (event.kind == ReadEventKind::DEADLINE ||
        (event.kind == ReadEventKind::FRAME && event.qualified && event.latestUs > read.deadlineUs)) {
        outcome = ReadOutcome::DEADLINE;
        return failure(ReadError::DEADLINE_EXPIRED, "TL57 read deadline expired");
    }
    if (event.kind == ReadEventKind::TRANSPORT_FAILURE) {
        outcome = ReadOutcome::TRANSPORT_ERROR;
        return failure(ReadError::TRANSPORT_FAILURE, "TL57 read transport failed");
    }
    if (!event.qualified || !response.responseConfirmed) {
        outcome = ReadOutcome::TIMING_UNQUALIFIED;
        return failure(ReadError::TIMING_UNQUALIFIED, "TL57 reply timing or ownership is uncertain");
    }
    const Status status = validateReadResponseExpected(event.frame, event.length,
        {read.binding.target.address, window.first, window.count});
    if (status && event.executionUnknown) {
        outcome = ReadOutcome::TIMING_UNQUALIFIED;
        return failure(ReadError::TIMING_UNQUALIFIED, "TL57 read transport retained uncertainty");
    }
    outcome = status ? ReadOutcome::SUCCESS : ReadOutcome::REPLY_ERROR;
    return status;
}
} // namespace

Status Detail::decodeState(const uint16_t* raw, StateObservation& state) noexcept {
    state.rawStatus = raw[0]; state.reservedStatus = static_cast<uint16_t>(raw[0] & 0xFF80u);
    state.flags.inPosition = (raw[0] & 1u) != 0; state.flags.homed = (raw[0] & 2u) != 0;
    state.flags.running = (raw[0] & 4u) != 0; state.flags.fault = (raw[0] & 8u) != 0;
    state.flags.enabled = (raw[0] & 16u) != 0; state.flags.positiveSoftLimit = (raw[0] & 32u) != 0;
    state.flags.negativeSoftLimit = (raw[0] & 64u) != 0;
    state.rawAlarm = raw[1];
    state.alarm = raw[1] <= 3 ? static_cast<Alarm>(raw[1]) : Alarm::UNKNOWN;
    state.rawInputs = raw[2]; state.rawOutputs = raw[3];
    for (uint8_t i = 0; i < INPUT_COUNT; ++i) state.inputs[i] = (raw[2] & (1u << i)) != 0;
    for (uint8_t i = 0; i < OUTPUT_COUNT; ++i) state.outputs[i] = (raw[3] & (1u << i)) != 0;
    const Status pair = decodeInt32(raw + 4, 2, state.rawPosition);
    if (!pair) return pair;
    state.speedRpm = signedWord(raw[6]); state.positionMeaning = positionMeaning(state.interpretation);
    return Ok();
}

bool sameReadBinding(const ReadBinding& a, const ReadBinding& b) noexcept {
    return ProbeDetail::sameTarget(a.target, b.target) && a.configurationGeneration == b.configurationGeneration &&
        a.referenceGeneration == b.referenceGeneration && a.serialGeneration == b.serialGeneration &&
        ProbeDetail::sameTuple(a.activeSerial, b.activeSerial);
}

Status prepareRead(ReadContext& output, const ReadBinding& binding, ReadKind kind, uint32_t operationId,
                   uint64_t nowUs, uint64_t deadlineUs, const ReadInterpretation& declared) noexcept {
    if (!Detail::validBinding(binding) || !validInterpretation(declared))
        return invalid(ReadError::INVALID_CONFIGURATION, "invalid TL57 read binding or fixture declaration");
    if (!operationId || !plan(kind).count)
        return invalid(ReadError::INVALID_OPERATION, "invalid TL57 read operation");
    if (deadlineUs <= nowUs) return invalid(ReadError::INVALID_DEADLINE, "expired TL57 read deadline");
    ReadContext read;
    read.binding = binding; read.interpretation = declared; read.kind = kind; read.operationId = operationId;
    read.state = ReadState::ACTIVE; read.servicedUs = nowUs; read.deadlineUs = deadlineUs;
    output = read;
    return Ok();
}

Status nextRead(const ReadContext& read, uint64_t nowUs, PreparedRead& output) noexcept {
    const Plan p = plan(read.kind);
    const Status state = active(read, p, nowUs);
    if (!state) return state;
    if (nowUs >= read.deadlineUs) return failure(ReadError::DEADLINE_EXPIRED, "TL57 read deadline expired");
    const Window window = p.windows[read.attempts];
    PreparedRead prepared;
    prepared.binding = read.binding; prepared.operationId = read.operationId; prepared.step = read.attempts;
    prepared.first = window.first; prepared.count = window.count; prepared.deadlineUs = read.deadlineUs;
    prepared.length = buildReadRegisters({read.binding.target.address, window.first, window.count},
        prepared.bytes, sizeof(prepared.bytes));
    if (!prepared.length) return invalid(ReadError::INVALID_STATE, "invalid reviewed TL57 read window");
    output = prepared;
    return Ok();
}

Status advanceRead(ReadContext& read, const ReadResponse& response, uint64_t nowUs) noexcept {
    const Plan p = plan(read.kind);
    const Status state = active(read, p, nowUs);
    if (!state) return state;
    if (!sameReadBinding(read.binding, response.binding))
        return invalid(ReadError::WRONG_CORRELATION, "TL57 read binding changed");
    const auto& event = response.transport;
    const Status envelope = ProbeDetail::checkReadEvent(read.binding.target, read.operationId, read.attempts,
        read.servicedUs, read.deadlineUs, READ_REQUEST_LEN, event, nowUs);
    if (!envelope) return envelope;
    const std::size_t prefix = event.length < READ_MAX_REPLY_BYTES ? event.length : READ_MAX_REPLY_BYTES;
    if (event.frame && Rtu::overlaps(event.frame, prefix, &read, sizeof(read)))
        return invalid(ReadError::INVALID_EVENT, "TL57 reply overlaps context");

    const Window window = p.windows[read.attempts];
    ReadOutcome outcome = ReadOutcome::NONE;
    const Status status = interpretReply(read, response, window, outcome);
    auto& seen = read.steps[read.attempts++];
    seen.first = window.first; seen.count = window.count; seen.event = event.kind;
    seen.receivedLength = event.length; seen.length = prefix; seen.txAccepted = event.txAccepted;
    seen.earliestUs = event.earliestUs; seen.latestUs = event.latestUs; seen.deliveredUs = nowUs;
    seen.qualified = event.qualified; seen.responseConfirmed = response.responseConfirmed;
    seen.executionUnknown = event.executionUnknown; seen.transportDetail = event.transportDetail;
    seen.status = status;
    if (prefix) std::memcpy(seen.raw, event.frame, prefix);

    read.servicedUs = nowUs;
    if (!status || read.attempts == p.count) {
        read.state = status ? ReadState::SUCCEEDED : ReadState::FAILED;
        read.outcome = outcome; read.status = status;
    }
    return Ok();
}

Status getVersions(const ReadContext& read, VersionObservation& output) noexcept {
    const Status complete = publishable(read, ReadKind::VERSIONS);
    if (!complete) return complete;
    uint16_t raw[2];
    const Status status = words(read, 0, raw, 2);
    if (!status) return status;
    VersionObservation observed;
    bind(observed, read);
    observed.word1 = raw[0]; observed.word2 = raw[1];
    output = observed;
    return Ok();
}

Status getState(const ReadContext& read, StateObservation& output) noexcept {
    const Status complete = publishable(read, ReadKind::STATE);
    if (!complete) return complete;
    uint16_t raw[Detail::STATE_WORDS];
    const Status status = words(read, 0, raw, Detail::STATE_WORDS);
    if (!status) return status;
    StateObservation state;
    bind(state, read);
    state.interpretation = read.interpretation;
    const Status decoded = Detail::decodeState(raw, state);
    if (!decoded) return decoded;
    output = state;
    return Ok();
}

Status getConfiguration(const ReadContext& read, ConfigurationObservation& output) noexcept {
    const Status complete = publishable(read, ReadKind::CONFIGURATION);
    if (!complete) return complete;
    uint16_t di[6], io[4], control[8], baud[1], position[9], home[11];
    ConfigurationObservation c;
    uint16_t* fields[] = {di, io, control, baud, position, home, c.factory0100, c.factory0109};
    for (uint8_t i = 0; i < READ_MAX_STEPS; ++i) {
        const Status status = words(read, i, fields[i], CONFIG[i].count);
        if (!status) return status;
    }
    bind(c, read);
    c.rawInputPolarity = di[0];
    for (uint8_t i = 0; i < INPUT_COUNT; ++i) {
        const uint16_t value = di[i + 1];
        c.inputs[i].rawFunction = value;
        c.inputs[i].function = (value <= 6 || (value >= 9 && value <= 17))
            ? static_cast<InputFunction>(value) : InputFunction::UNKNOWN;
        c.inputs[i].normallyClosed = (di[0] & (1u << i)) != 0;
    }
    c.inputFilter = io[0]; c.rawOutputPolarity = io[1];
    c.rawOutputFunction[0] = io[2]; c.rawOutputFunction[1] = io[3];
    c.rawForcedOutput = control[0]; c.storedAddress = control[1]; c.storedSerialFormat = control[2];
    c.rawDirection = control[3]; c.subdivision = control[4]; c.rawLimitStopMode = control[5];
    c.rawSoftLimitEnable = control[6]; c.rawPathTriggerPolicy = control[7]; c.storedBaud = baud[0];
    c.subdivisionInRange = c.subdivision >= 400 && c.subdivision <= 51200;
    c.jogSpeedRpm = signedWord(position[0]); c.jogAccelerationMs = position[1]; c.jogDecelerationMs = position[2];
    c.positionStartRpm = position[3]; c.positionAccelerationMs = position[4];
    c.positionDecelerationMs = position[5]; c.positionRpm = position[6];
    c.homeMethod = home[0]; c.homeSearchRpm = home[1]; c.homeCreepRpm = home[2]; c.homeRampMs = home[3];
    c.rawPathCoordinateMode = home[10];
    c.configuredLoop = c.factory0100[0] == 1 ? LoopMode::OPEN :
        c.factory0100[0] == 2 ? LoopMode::CLOSED : LoopMode::UNKNOWN;
    Status pair = decodeInt32(position + 7, 2, c.positionTarget);
    if (pair) pair = decodeInt32(home + 4, 2, c.homeOffset);
    if (pair) pair = decodeInt32(home + 6, 2, c.positiveLimit);
    if (pair) pair = decodeInt32(home + 8, 2, c.negativeLimit);
    if (!pair) return pair;
    output = c;
    return Ok();
}

Status getFactoryWords(const ConfigurationObservation& c, FactoryWords& output) noexcept {
    if (!c.operationId) return invalid(ReadError::NOT_COMPLETE, "no completed TL57 configuration observation");
    const uint16_t* a = c.factory0100; // 0x0100..0x0107
    const uint16_t* b = c.factory0109; // 0x0109..0x0119; 0x0108 is a gap.
    FactoryWords w;
    w.loopMode = a[0]; w.encoderResolution = a[1]; w.maxCurrentMa = a[2]; w.closedLoopCurrentRatio = a[3];
    w.baseCurrentRatio = a[4]; w.openLoopCurrentRatio = a[5]; w.holdingCurrentRatio = a[6]; w.holdingTime = a[7];
    w.lowPassFilter = b[0]; w.followingErrorThreshold = b[1]; w.inPositionThreshold = b[2]; w.inPositionTime = b[3];
    w.meanFilter = b[4]; w.currentLoopGainRatio = b[5]; w.currentKp = b[6]; w.currentKi = b[7]; w.currentKc = b[8];
    w.speedKp1 = b[9]; w.speedKv1 = b[10]; w.speedNode1 = b[11]; w.speedKp2 = b[12]; w.speedKv2 = b[13];
    w.speedNode2 = b[14]; w.velocityFeedforward = b[15]; w.positionIntegral = b[16];
    output = w;
    return Ok();
}

bool stationaryEvidence(const StateObservation& observed, const ReadBinding& binding,
                        uint64_t nowUs, uint64_t maximumAgeUs) noexcept {
    return observed.operationId && maximumAgeUs && Detail::validBinding(binding) && sameReadBinding(observed.binding, binding) &&
        observed.earliestUs <= observed.latestUs && observed.latestUs <= nowUs &&
        evidenceAgeValid(observed.earliestUs, nowUs, maximumAgeUs) &&
        !observed.flags.running && !observed.flags.fault && observed.rawAlarm == 0 && observed.speedRpm == 0;
}
}} // namespace MotorControlRS::Lichuan_TL57_RS485
