// SPDX-License-Identifier: MIT
#include "TestCrc.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Reads.h"
#include <cassert>
#include <initializer_list>
#include <limits>

namespace Tl = MotorControlRS::Lichuan_TL57_RS485;
using namespace MotorControlRS;

namespace {
Tl::ReadBinding binding() {
    Tl::ReadBinding b;
    b.target.id = 42; b.target.address = 2; b.target.generation = 5;
    b.configurationGeneration = 6; b.referenceGeneration = 7;
    b.activeSerial.known = true; b.activeSerial.baud = 38400; b.activeSerial.dataBits = 8;
    b.activeSerial.parity = SerialParity::EVEN; b.activeSerial.stopBits = 1;
    return b;
}

void seal(uint8_t* bytes, std::size_t length) {
    const uint16_t crc = TestCrc::modbus(bytes, length - 2);
    bytes[length - 2] = static_cast<uint8_t>(crc);
    bytes[length - 1] = static_cast<uint8_t>(crc >> 8);
}

struct Reply {
    uint8_t bytes[Tl::READ_MAX_REPLY_BYTES] = {};
    std::size_t length = 0;
    explicit Reply(std::initializer_list<uint16_t> words) {
        bytes[0] = 2; bytes[1] = 3; bytes[2] = static_cast<uint8_t>(2 * words.size());
        std::size_t offset = 3;
        for (const uint16_t word : words) {
            bytes[offset++] = static_cast<uint8_t>(word >> 8);
            bytes[offset++] = static_cast<uint8_t>(word);
        }
        length = offset + 2;
        seal(bytes, length);
    }
};

Tl::ReadResponse response(const Tl::ReadContext& read, const Reply& reply, uint64_t earliest) {
    Tl::ReadResponse response;
    response.binding = read.binding;
    response.responseConfirmed = true;
    auto& e = response.transport;
    e.target = read.binding.target; e.operationId = read.operationId; e.step = read.attempts;
    e.frame = reply.bytes; e.length = reply.length; e.txAccepted = 8;
    e.qualified = true; e.earliestUs = earliest; e.latestUs = earliest + 2;
    return response;
}

void consume(Tl::ReadContext& read, const Reply& reply, uint16_t first, uint16_t count, uint64_t time) {
    Tl::PreparedRead work;
    assert(Tl::nextRead(read, time, work));
    assert(work.first == first && work.count == count && work.deadlineUs == read.deadlineUs && work.length == 8);
    assert(work.bytes[0] == 2 && work.bytes[1] == 3 && work.bytes[2] == (first >> 8) &&
           work.bytes[3] == (first & 0xFF) && work.bytes[4] == 0 && work.bytes[5] == count);
    assert(Tl::advanceRead(read, response(read, reply, time + 3), time + 6));
}

void testVersionsAndCorrelation() {
    Tl::ReadContext read;
    auto b = binding();
    assert(Tl::prepareRead(read, b, Tl::ReadKind::VERSIONS, 33, 100, 1000));
    Tl::PreparedRead ignored;
    assert(!Tl::nextRead(read, 99, ignored) && !Tl::nextRead(read, 1000, ignored) && ignored.length == 0);
    Reply reply{0x4EEA, 0xFFFF};
    auto event = response(read, reply, 110);
    ++event.binding.referenceGeneration;
    assert(!Tl::advanceRead(read, event, 120) && read.state == ReadState::ACTIVE && read.attempts == 0);
    event.binding = b;
    ++event.binding.configurationGeneration;
    assert(!Tl::advanceRead(read, event, 120));
    event.binding = b;
    ++event.transport.target.generation;
    assert(!Tl::advanceRead(read, event, 120));
    event.transport.target = b.target; ++event.transport.operationId;
    assert(!Tl::advanceRead(read, event, 120));
    assert(read.attempts == 0);
    consume(read, reply, 1, 2, 120);
    Tl::VersionObservation versions;
    assert(Tl::getVersions(read, versions) && versions.word1 == 0x4EEA && versions.word2 == 0xFFFF);
    assert(versions.operationId == 33 && versions.earliestUs == 123 && versions.latestUs == 125);
    assert(Tl::sameReadBinding(versions.binding, b));
    b.activeSerial.stopBits = 2;
    assert(!Tl::prepareRead(read, b, Tl::ReadKind::STATE, 34, 120, 1000));
    assert(Tl::getVersions(read, versions));
}

Tl::StateObservation state(uint16_t word, uint16_t alarm, uint16_t high, uint16_t low, uint16_t speed,
                          const Tl::ReadInterpretation& declared = Tl::ReadInterpretation()) {
    Tl::ReadContext read;
    assert(Tl::prepareRead(read, binding(), Tl::ReadKind::STATE, 1, 10, 1000, declared));
    consume(read, Reply{word, alarm, 0x8015, 0x8006, high, low, speed}, 4, 7, 100);
    Tl::StateObservation result;
    assert(Tl::getState(read, result));
    return result;
}

void testStateMeaning() {
    for (unsigned bit = 0; bit < 7; ++bit) {
        const auto status = state(static_cast<uint16_t>(0x8000u | (1u << bit)), 4, 0x8000, 0, 0x8000);
        const auto& f = status.flags;
        const bool flags[] = {f.inPosition, f.homed, f.running, f.fault, f.enabled, f.positiveSoftLimit, f.negativeSoftLimit};
        for (unsigned j = 0; j < 7; ++j) assert(flags[j] == (j == bit));
        assert(status.reservedStatus == 0x8000 && status.rawAlarm == 4 && status.alarm == Tl::Alarm::UNKNOWN);
        assert(status.rawPosition == std::numeric_limits<int32_t>::min() &&
               status.speedRpm == std::numeric_limits<int16_t>::min());
        assert(status.positionMeaning == Tl::PositionMeaning::UNRESOLVED);
        assert(status.inputs[0] && !status.inputs[1] && status.inputs[2] && !status.inputs[3] && status.inputs[4]);
        assert(!status.outputs[0] && status.outputs[1] && status.rawOutputs == 0x8006);
    }
    Tl::ReadInterpretation declared;
    declared.variant = Tl::Variant::ENCODERLESS_TLO;
    const auto command = state(0, 3, 0x7FFF, 0xFFFF, 0x7FFF, declared);
    assert(command.positionMeaning == Tl::PositionMeaning::COMMAND_PULSES && command.alarm == Tl::Alarm::UNDERVOLTAGE);
    assert(command.rawPosition == std::numeric_limits<int32_t>::max() &&
           command.speedRpm == std::numeric_limits<int16_t>::max());
    declared.activeLoop = Tl::LoopMode::CLOSED;
    Tl::ReadContext read;
    assert(!Tl::prepareRead(read, binding(), Tl::ReadKind::STATE, 2, 10, 1000, declared));
    declared.variant = Tl::Variant::ENCODER_TLC;
    assert(state(0, 5, 0xFFFF, 0xFC18, 0xFFFF, declared).positionMeaning == Tl::PositionMeaning::UNSCALED_FEEDBACK);
    assert(state(0, 5, 0xFFFF, 0xFC18, 0xFFFF, declared).alarm == Tl::Alarm::UNKNOWN);
}

void testStationary() {
    const auto observed = state(0x8000, 0, 0, 0, 0);
    auto b = binding();
    assert(Tl::stationaryEvidence(observed, b, 106, 4));
    assert(!Tl::stationaryEvidence(observed, b, 104, 8));
    assert(!Tl::stationaryEvidence(observed, b, 107, 4));
    assert(!Tl::stationaryEvidence(observed, b, 106, 0));
    assert(!Tl::stationaryEvidence(state(4, 0, 0, 0, 0), b, 106, 8));
    assert(!Tl::stationaryEvidence(state(8, 0, 0, 0, 0), b, 106, 8));
    assert(!Tl::stationaryEvidence(state(0, 5, 0, 0, 0), b, 106, 8));
    assert(!Tl::stationaryEvidence(state(0, 0, 0, 0, 0xFFFF), b, 106, 8));
    ++b.configurationGeneration;
    assert(!Tl::stationaryEvidence(observed, b, 106, 8));
    b = binding(); ++b.referenceGeneration;
    assert(!Tl::stationaryEvidence(observed, b, 106, 8));
    b = binding(); ++b.target.generation;
    assert(!Tl::stationaryEvidence(observed, b, 106, 8));
}

void testConfiguration() {
    Tl::ReadContext read;
    assert(Tl::prepareRead(read, binding(), Tl::ReadKind::CONFIGURATION, 2, 10, 1000));
    consume(read, Reply{0xFFE1, 1, 7, 8, 17, 0xFFFF}, 0x10, 6, 20);
    consume(read, Reply{1024, 7, 11, 5}, 0x1A, 4, 30);
    consume(read, Reply{7, 2, 3, 1, 51200, 1, 0, 1}, 0x1F, 8, 40);
    consume(read, Reply{3}, 0x28, 1, 50);
    consume(read, Reply{0xFFFF, 1, 2, 3, 4, 5, 6, 0xFFFF, 0xFC18}, 0x30, 9, 60);
    consume(read, Reply{24, 21, 22, 23, 0x8000, 0, 0x7FFF, 0xFFFF, 0xFFFF, 0xFFFF, 1}, 0x40, 11, 70);
    consume(read, Reply{2, 0xFFFF, 1200, 3, 4, 5, 6, 7}, 0x100, 8, 80);
    consume(read, Reply{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 0xFFFF}, 0x109, 17, 90);
    Tl::ConfigurationObservation c;
    assert(Tl::getConfiguration(read, c) && c.earliestUs == 23 && c.latestUs == 95 && c.operationId == 2);
    assert(c.rawInputPolarity == 0xFFE1 && c.inputs[0].function == Tl::InputFunction::ORIGIN && c.inputs[0].normallyClosed);
    assert(c.inputs[1].function == Tl::InputFunction::UNKNOWN && c.inputs[1].rawFunction == 7);
    assert(c.inputs[2].function == Tl::InputFunction::UNKNOWN && c.inputs[2].rawFunction == 8);
    assert(c.inputs[3].function == Tl::InputFunction::SELECT_3 && c.inputs[4].rawFunction == 0xFFFF);
    assert(c.subdivision == 51200 && c.subdivisionInRange && c.rawOutputFunction[0] == 11);
    assert(c.configuredLoop == Tl::LoopMode::CLOSED && c.factory0100[1] == 0xFFFF && c.factory0109[16] == 0xFFFF);
    assert(c.jogSpeedRpm == -1 && c.positionTarget == -1000 && c.rawPathCoordinateMode == 1);
    assert(c.homeOffset == std::numeric_limits<int32_t>::min() && c.positiveLimit == std::numeric_limits<int32_t>::max() &&
           c.negativeLimit == -1);
    // Factory words are named raw words; 0x0108 is a gap, so 0x0109 follows 0x0107.
    Tl::FactoryWords f;
    assert(Tl::getFactoryWords(c, f) && f.loopMode == 2 && f.encoderResolution == 0xFFFF && f.maxCurrentMa == 1200);
    assert(f.holdingCurrentRatio == 6 && f.holdingTime == 7 && f.lowPassFilter == 1 && f.followingErrorThreshold == 2);
    assert(f.inPositionThreshold == 3 && f.inPositionTime == 4 && f.speedNode1 == 12 && f.speedNode2 == 15);
    assert(f.velocityFeedforward == 16 && f.positionIntegral == 0xFFFF);
    // No completed observation publishes nothing.
    Tl::FactoryWords sentinel;
    sentinel.maxCurrentMa = 9;
    assert(!Tl::getFactoryWords(Tl::ConfigurationObservation(), sentinel) && sentinel.maxCurrentMa == 9);
}

void testPartialAndUnqualified() {
    Tl::ReadContext read;
    assert(Tl::prepareRead(read, binding(), Tl::ReadKind::CONFIGURATION, 2, 10, 1000));
    consume(read, Reply{1, 2, 3, 4, 5, 6}, 0x10, 6, 20);
    Reply invalid{1, 2, 3, 4};
    invalid.bytes[invalid.length - 1] ^= 1;
    consume(read, invalid, 0x1A, 4, 30);
    assert(read.state == ReadState::FAILED && read.attempts == 2 && read.steps[0].status &&
           read.steps[1].status.code == Err::CRC_ERROR && read.steps[1].raw[0] == 2);
    Tl::ConfigurationObservation sentinel;
    sentinel.subdivision = 600;
    assert(!Tl::getConfiguration(read, sentinel) && sentinel.subdivision == 600);

    assert(Tl::prepareRead(read, binding(), Tl::ReadKind::VERSIONS, 3, 100, 120));
    Reply reply{1, 2};
    auto received = response(read, reply, 119);
    assert(Tl::advanceRead(read, received, 125) && read.outcome == ReadOutcome::DEADLINE);
    assert(Tl::prepareRead(read, binding(), Tl::ReadKind::VERSIONS, 4, 100, 120));
    received = response(read, reply, 110); received.responseConfirmed = false;
    assert(Tl::advanceRead(read, received, 115) && read.outcome == ReadOutcome::TIMING_UNQUALIFIED);
    assert(Tl::prepareRead(read, binding(), Tl::ReadKind::VERSIONS, 5, 100, 120));
    received = response(read, reply, 110); received.transport.executionUnknown = true;
    assert(Tl::advanceRead(read, received, 115) && read.outcome == ReadOutcome::TIMING_UNQUALIFIED);
}
} // namespace

int main() {
    testVersionsAndCorrelation();
    testStateMeaning();
    testStationary();
    testConfiguration();
    testPartialAndUnqualified();
}
