// SPDX-License-Identifier: MIT
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Reads.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Discovery.h>
#include <cassert>
#include <cstring>
#include <initializer_list>
#include <vector>

namespace {
using namespace MotorControlRS;
namespace LC = Lichuan_LC57BK_RS485;

template<class T> struct Saved {
    unsigned char bytes[sizeof(T)];
    explicit Saved(const T& value) { std::memcpy(bytes, &value, sizeof(T)); }
    void check(const T& value) const { assert(std::memcmp(bytes, &value, sizeof(T)) == 0); }
};
LC::ReadBinding binding() {
    LC::ReadBinding value;
    value.target.id = 8; value.target.address = 2; value.target.generation = 3;
    value.configurationGeneration = 4;
    value.activeSerial.known = true; value.activeSerial.baud = 38400;
    value.activeSerial.dataBits = 8; value.activeSerial.stopBits = 1; value.activeSerial.parity = SerialParity::NONE;
    return value;
}
LC::ReadContext prepare(LC::ReadKind kind, uint8_t segment = 0, const LC::ReadQualification* facts = nullptr,
                       uint32_t id = 100, uint64_t start = 10, uint64_t deadline = 1000) {
    LC::ReadContext context;
    LC::ReadRequest request; request.kind = kind; request.segment = segment;
    assert(LC::prepareRead(context, binding(), request, id, start, deadline, facts));
    return context;
}
std::vector<uint8_t> seal(std::vector<uint8_t> frame) {
    const uint16_t crc = LC::calcCrc16(frame.data(), frame.size());
    frame.push_back(static_cast<uint8_t>(crc)); frame.push_back(static_cast<uint8_t>(crc >> 8));
    return frame;
}
std::vector<uint8_t> reply(std::initializer_list<uint16_t> words) {
    std::vector<uint8_t> frame = {2, 3, static_cast<uint8_t>(2 * words.size())};
    for (auto word : words) {
        frame.push_back(static_cast<uint8_t>(word >> 8));
        frame.push_back(static_cast<uint8_t>(word));
    }
    return seal(frame);
}
LC::ReadResponse response(const LC::ReadContext& context, const std::vector<uint8_t>& raw) {
    LC::ReadResponse value;
    auto& event = value.transport;
    value.configurationGeneration = context.binding.configurationGeneration;
    value.responseConfirmed = true;
    event.target = context.binding.target; event.operationId = context.operationId; event.step = context.step;
    event.frame = raw.data(); event.length = raw.size(); event.txAccepted = 8; event.qualified = true;
    event.earliestUs = context.servicedUs + 2; event.latestUs = context.servicedUs + 3;
    return value;
}
void answer(LC::ReadContext& context, uint16_t start, uint8_t count, std::initializer_list<uint16_t> words) {
    LC::PreparedRead work;
    const auto now = context.servicedUs;
    assert(LC::nextRead(context, now, work));
    assert(work.first == start && work.count == count && count == words.size());
    assert(work.operationId == context.operationId && work.step == context.step && work.deadlineUs == context.deadlineUs);
    assert(LC::sameReadBinding(work.binding, binding()));
    const auto expected = seal({2, 3, static_cast<uint8_t>(start >> 8), static_cast<uint8_t>(start), 0, count});
    assert(work.length == expected.size() && !std::memcmp(work.bytes, expected.data(), expected.size()));
    const Saved<LC::PreparedRead> saved(work);
    auto frame = reply(words);
    const auto before = frame;
    const auto event = response(context, frame);
    assert(LC::advanceRead(context, event, now + 4));
    assert(frame == before);
    saved.check(work);
    const auto& evidence = context.observations[work.step];
    assert(evidence.length == frame.size() && evidence.receivedLength == frame.size());
    std::memset(frame.data(), 0, frame.size());
    assert(!std::memcmp(evidence.raw, before.data(), before.size()));
}

void configuration() {
    auto context = prepare(LC::ReadKind::CONFIG);
    LC::ConfigObservation value; value.rawSubdivision = 77;
    const Saved<LC::ConfigObservation> saved(value);
    answer(context, 0x0008, 1, {1});
    assert(!LC::getConfig(context, value)); saved.check(value);
    answer(context, 0x0010, 8, {199, 1100, 1200, 4096, 12, 1, 1500, 7});
    answer(context, 0x001E, 11, {0, 0x8005, 0, 1, 32, 2, 0, 3, 43, 4, 45});
    answer(context, 0x0300, 1, {0xC083});
    answer(context, 0x2413, 2, {123, 456});
    assert(LC::getConfig(context, value) && LC::sameReadBinding(value.binding, binding()) && value.operationId == 100);
    assert(value.rawSubdivision == 199 && !value.subdivisionInDocumentedRange);
    assert(value.rawEncoderLines == 4096 && value.encoderLinesInDocumentedRange);
    assert(value.loopMode == LC::LoopMode::CLOSED && value.rawLoopMode == 1);
    assert(value.defaultEnable == LC::BinarySetting::ON && value.rawDefaultEnable == 1);
    assert(value.homeTimeoutMs == 1500 && value.rawPowerOnHome == 7 && value.powerOnHome == LC::BinarySetting::UNKNOWN);
    assert(value.rawClearOnEnable == 0 && value.clearOnEnable == LC::BinarySetting::OFF);
    assert(value.rawInputPolarity == 0x8005 && value.rawFaultDetectionMask == 0xC083);
    assert(value.inputs[0].raw == 32 && value.inputs[0].function == LC::InputFunction::SEGMENT_TRIGGER);
    assert(value.inputs[1].raw == 0 && value.inputs[1].function == LC::InputFunction::UNKNOWN);
    assert(value.inputs[2].raw == 43 && value.inputs[2].function == LC::InputFunction::UNKNOWN);
    assert(value.inputs[3].raw == 45 && value.inputs[3].function == LC::InputFunction::RELEASE);
    assert(value.inputs[0].polarity == LC::InputPolarity::NORMALLY_OPEN &&
        value.inputs[1].polarity == LC::InputPolarity::NORMALLY_CLOSED &&
        value.inputs[2].polarity == LC::InputPolarity::NORMALLY_OPEN &&
        value.inputs[3].polarity == LC::InputPolarity::NORMALLY_CLOSED);
    assert(value.rawStopTime == 123 && value.rawEmergencyStopTime == 456);
    LC::StateObservation unrelated;
    assert(LC::getState(context, unrelated).detail == static_cast<int32_t>(ReadError::WRONG_KIND));
}

LC::StateObservation sample(const LC::ReadQualification* facts, uint16_t mode, uint16_t status,
                            uint32_t id = 100, uint64_t start = 10) {
    auto read = prepare(LC::ReadKind::STATE, 0, facts, id, start);
    answer(read, 0x0015, 1, {mode});
    answer(read, 0x030B, 1, {0x800A});
    answer(read, 0x030D, 1, {0x4003});
    answer(read, 0x0312, 4, {0xCAFE, 0xFE12, 0x4321, 0x9876});
    answer(read, 0x0317, 1, {0xFFFE});
    answer(read, 0x0319, 1, {0});
    answer(read, LC::STATUS_WORD, 1, {status});
    answer(read, 0x2403, 1, {0xFFFF});
    LC::StateObservation value;
    assert(LC::getState(read, value));
    assert(value.rawStatusWord == status && value.rawAlternateStatus == 0xFFFF);
    assert(value.commandedPosition.low == 0xCAFE && value.commandedPosition.high == 0xFE12 &&
        value.commandedPosition.bits == 0xFE12CAFE);
    assert(value.feedbackPosition.low == 0x4321 && value.feedbackPosition.high == 0x9876 &&
        value.feedbackPosition.bits == 0x98764321);
    assert(value.rawInputs == 0x800A && value.rawOutputs == 0x4003);
    assert(value.rawSpeed == 0xFFFE && value.rawAbsoluteSpeed == 0);
    assert(value.statusEarliestUs == start + 26 && value.statusLatestUs == start + 27);
    return value;
}

void statusAndVariant() {
    const auto raw = sample(nullptr, 1, 0x803F);
    assert(!raw.flags.decoded && !raw.flags.ready && !raw.flags.alarm && !raw.flags.positionCompleteBit);
    assert(raw.variant == LC::Variant::UNDECLARED && !raw.encoderFeedbackSelected);
    LC::ReadQualification facts; facts.binding = binding(); facts.variant = LC::Variant::OPEN_LOOP_R;
    facts.statusWordQualified = true;
    const auto r = sample(&facts, 1, 0x803F);
    assert(r.flags.decoded && r.flags.ready && r.flags.alarm && r.flags.positionCompleteBit &&
        r.flags.homeCompleteBit && r.flags.speedReached && r.flags.limit);
    assert(!r.encoderFeedbackSelected && !LC::encoderIndexCandidate(r.variant));
    facts.variant = LC::Variant::CLOSED_LOOP_RC;
    assert(!sample(&facts, 0, 0).encoderFeedbackSelected);
    assert(!sample(&facts, 2, 0).encoderFeedbackSelected);
    const auto rc = sample(&facts, 1, 0x8001);
    assert(rc.encoderFeedbackSelected && LC::encoderIndexCandidate(rc.variant) && rc.flags.ready);
    assert(!rc.flags.alarm && !rc.flags.positionCompleteBit && !rc.flags.homeCompleteBit &&
        !rc.flags.speedReached && !rc.flags.limit);

    // ACK and complete bits alone do not witness a new operation.
    const auto low = sample(&facts, 1, 1, 101, 100);
    const auto high = sample(&facts, 1, 13, 102, 150);
    assert(LC::positionCompletion(high, nullptr, 90, false) == LC::PositionCompletion::UNOBSERVED);
    assert(LC::positionCompletion(high, &low, 90, false) == LC::PositionCompletion::NATIVE_COMPLETE);
    assert(LC::positionCompletion(high, nullptr, 90, true) == LC::PositionCompletion::QUALIFIED_ENDPOINT);
    assert(LC::positionCompletion(high, nullptr, high.positionsEarliestUs, true) == LC::PositionCompletion::UNOBSERVED);
    assert(LC::homeComplete(high, low, 90));
    auto sameOperation = high; sameOperation.operationId = low.operationId;
    assert(LC::homeComplete(sameOperation, low, 90));
    auto overlapping = sameOperation; overlapping.statusEarliestUs = low.statusLatestUs;
    assert(!LC::homeComplete(overlapping, low, 90));
    assert(!LC::homeComplete(high, low, low.statusEarliestUs));
    assert(LC::positionCompletion(high, &high, 90, false) == LC::PositionCompletion::UNOBSERVED);
    assert(LC::positionCompletion(high, &low, high.statusEarliestUs, true) == LC::PositionCompletion::UNOBSERVED);
    auto foreign = low; ++foreign.binding.configurationGeneration;
    assert(!LC::homeComplete(high, foreign, 90));
    assert(LC::positionCompletion(high, &foreign, 90, false) == LC::PositionCompletion::UNOBSERVED);
    auto alarm = high; alarm.flags.alarm = true;
    assert(!LC::homeComplete(alarm, low, 90));
    assert(LC::positionCompletion(alarm, &low, 90, true) == LC::PositionCompletion::UNOBSERVED);
    auto limit = high; limit.flags.limit = true;
    assert(!LC::homeComplete(limit, low, 90));
    assert(LC::positionCompletion(limit, &low, 90, true) == LC::PositionCompletion::UNOBSERVED);

    assert(!LC::stationaryEvidence(facts, binding(), 100));
    facts.stationaryQualified = true; facts.stationaryObservedUs = 99;
    assert(!LC::stationaryEvidence(facts, binding(), 98));
    assert(LC::stationaryEvidence(facts, binding(), 100));
    assert(!LC::stationaryEvidence(facts, binding(), 100, 1));
    auto tupleChanged = binding(); tupleChanged.activeSerial.baud = 19200;
    assert(!LC::stationaryEvidence(facts, tupleChanged, 100));
    auto configChanged = binding(); ++configChanged.configurationGeneration;
    assert(!LC::stationaryEvidence(facts, configChanged, 100));
    assert(LC::validateReadBinding(binding()) && !LC::sameReadBinding(binding(), configChanged));
}

void positionProfiles() {
    for (uint8_t slot = 0; slot < 8; ++slot) {
        auto read = prepare(LC::ReadKind::SEGMENT, slot);
        answer(read, static_cast<uint16_t>(0x2600 + 8 * slot), 7, {0x85C0, 0xBEEF, 0xFEDC, 300, 101, 102, 901});
        LC::SegmentObservation record;
        assert(LC::getSegment(read, record));
        assert(record.segment == slot && record.rawMode == 0x85C0 && record.relative &&
            record.automaticSuccessor && record.successor == 5 && record.target.bits == 0xFEDCBEEF);
        assert(record.speedRpm == 300 && record.rawAccelerationTime == 101 && record.rawDecelerationTime == 102 && record.rawDelay == 901);
    }
    auto jog = prepare(LC::ReadKind::VELOCITY_PARAMETERS);
    answer(jog, 0x2409, 3, {0xABCD, 100, 200});
    LC::VelocityParametersObservation jogValue;
    assert(LC::getVelocityParameters(jog, jogValue) && jogValue.rawSpeed == 0xABCD &&
        jogValue.accelerationMs == 100 && jogValue.decelerationMs == 200);
    auto home = prepare(LC::ReadKind::HOMING_PARAMETERS);
    answer(home, 0x240C, 7, {18, 12, 34, 111, 222, 333, 444});
    LC::HomingParametersObservation homeValue;
    assert(LC::getHomingParameters(home, homeValue) && homeValue.rawMethod == 18 && homeValue.position.bits == 0x22000C);
    assert(homeValue.searchSpeedRpm == 111 && homeValue.returnSpeedRpm == 222 &&
        homeValue.accelerationMs == 333 && homeValue.decelerationMs == 444);
}

void rejectionAndDeadlines() {
    auto read = prepare(LC::ReadKind::CONFIG);
    LC::ReadRequest unsupported; unsupported.kind = static_cast<LC::ReadKind>(255);
    const Saved<LC::ReadContext> original(read);
    assert(LC::prepareRead(read, binding(), unsupported, 1, 10, 100).code == Err::UNSUPPORTED);
    original.check(read);
    unsupported.kind = LC::ReadKind::SEGMENT; unsupported.segment = 8;
    assert(LC::prepareRead(read, binding(), unsupported, 1, 10, 100).code == Err::UNSUPPORTED);
    original.check(read);
    LC::ReadQualification stale; stale.binding = binding(); ++stale.binding.configurationGeneration;
    assert(!LC::prepareRead(read, binding(), LC::ReadRequest(), 1, 10, 100, &stale));
    original.check(read);
    auto raw = reply({0});
    for (unsigned index = 0; index < 6; ++index) {
        auto event = response(read, raw);
        switch (index) {
        case 0: ++event.configurationGeneration; break;
        case 1: ++event.transport.target.generation; break;
        case 2: ++event.transport.operationId; break;
        case 3: ++event.transport.step; break;
        case 4: ++event.transport.txAccepted; break;
        case 5: event.transport.earliestUs = 9; break;
        }
        assert(!LC::advanceRead(read, event, 20)); original.check(read);
    }
    answer(read, 0x0008, 1, {0});
    auto corrupt = reply({1, 2, 3, 4, 5, 6, 7, 8}); corrupt.back() ^= 1;
    auto bad = response(read, corrupt);
    assert(LC::advanceRead(read, bad, 20) && read.outcome == ReadOutcome::REPLY_ERROR);
    assert(read.status.code == Err::CRC_ERROR && read.step == 1 && read.observations[1].frameError == LC::FrameError::CRC);
    LC::ConfigObservation value; value.rawSubdivision = 55;
    const Saved<LC::ConfigObservation> saved(value);
    assert(!LC::getConfig(read, value)); saved.check(value);
    LC::PreparedRead request; request.length = 5;
    const Saved<LC::PreparedRead> savedRequest(request);
    assert(!LC::nextRead(read, 20, request)); savedRequest.check(request);

    auto cancelled = prepare(LC::ReadKind::CONFIG);
    answer(cancelled, 0x0008, 1, {0});
    LC::ReadResponse local;
    local.configurationGeneration = cancelled.binding.configurationGeneration;
    local.transport.target = cancelled.binding.target; local.transport.operationId = cancelled.operationId;
    local.transport.step = cancelled.step; local.transport.kind = ReadEventKind::CANCEL;
    local.transport.frame = raw.data(); local.transport.length = 3; local.transport.txAccepted = 4;
    assert(LC::advanceRead(cancelled, local, 20) && cancelled.outcome == ReadOutcome::CANCELLED);
    assert(cancelled.observations[1].length == 3 && !std::memcmp(cancelled.observations[1].raw, raw.data(), 3));
    assert(!LC::getConfig(cancelled, value)); saved.check(value);

    auto deadline = prepare(LC::ReadKind::CONFIG, 0, nullptr, 100, 10, 13);
    auto onTime = response(deadline, raw);
    assert(LC::advanceRead(deadline, onTime, 14) && deadline.outcome == ReadOutcome::DEADLINE && deadline.step == 1);
    auto parameters = prepare(LC::ReadKind::VELOCITY_PARAMETERS, 0, nullptr, 100, 10, 13);
    auto jog = reply({1, 2, 3});
    auto event = response(parameters, jog);
    assert(LC::advanceRead(parameters, event, 14) && parameters.state == ReadState::SUCCEEDED);
    parameters = prepare(LC::ReadKind::VELOCITY_PARAMETERS, 0, nullptr, 100, 10, 13);
    event.transport.latestUs = 14;
    assert(LC::advanceRead(parameters, event, 14) && parameters.outcome == ReadOutcome::DEADLINE);
    parameters = prepare(LC::ReadKind::VELOCITY_PARAMETERS);
    event = response(parameters, jog); event.responseConfirmed = false;
    assert(LC::advanceRead(parameters, event, 14) && parameters.outcome == ReadOutcome::REPLY_ERROR);
    parameters = prepare(LC::ReadKind::VELOCITY_PARAMETERS);
    auto exception = seal({2, 0x83, 0xFF});
    assert(LC::advanceRead(parameters, response(parameters, exception), 14) &&
        parameters.outcome == ReadOutcome::REPLY_ERROR && parameters.status.code == Err::EXCEPTION &&
        parameters.status.detail == 0xFF);
}

void capabilities() {
    assert(LC::STATUS_WORD == 0x2401);
    const auto reads = LC::readCapabilities();
    assert(reads.probe && reads.config && reads.state && reads.velocityParameters && reads.homingParameters && !reads.identity);
    assert(reads.maxSteps == 8 && reads.maxReplyBytes == 27);
    DiscoveryCapabilities discovery;
    assert(getDiscoveryCapabilities(DriveProfile::LICHUAN_LC57BK, discovery));
    assert(discovery.probe && discovery.nonChanging && !discovery.exactModel && !discovery.identity &&
        !discovery.firmware && !discovery.probeHardwareTested);
    assert(discovery.probeFirst == 0x0010 && discovery.probeCount == 1 &&
        discovery.probeRequestBytes == 8 && discovery.probeReplyBytes == 7 && discovery.exceptionReplyBytes == 5);
    assert(discovery.minimumAddress == 1 && discovery.maximumAddress == 247 && !discovery.identityFirst && !discovery.identityCount);
    const Saved<DiscoveryCapabilities> saved(discovery);
    assert(getDiscoveryCapabilities(DriveProfile::UNKNOWN, discovery).code == Err::UNSUPPORTED);
    saved.check(discovery);
}
} // namespace

int main() {
    configuration();
    statusAndVariant();
    positionProfiles();
    rejectionAndDeadlines();
    capabilities();
}
