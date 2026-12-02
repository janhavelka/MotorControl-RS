// SPDX-License-Identifier: MIT
#include "fakes/esp32_uart/Lc57AppFixture.h"

namespace {
void qualify(bool status = false) {
    fresh();
    changeBaud(38400);
    writeResponseConfirmed = true;
    if (status) {
        command("@1 lc57 qualify 2 status set");
        contains("\"status_word_qualified\":true");
    }
    command("@2 lc57 qualify 2 stationary set");
    contains("\"stationary_qualified\":true");
}

void storedRecords() {
    for (uint8_t index = 0; index < LC57::SEGMENT_COUNT; ++index) {
        const auto slot = static_cast<LC57::SegmentIndex>(index);
        const auto base = static_cast<uint16_t>(0x2600 + 8 * index);
        assert(LC57::validSegment(slot) && LC57::segmentAddress(slot) == base);
        LC57::SegmentCandidate record;
        record.index = slot;
        record.relative = true;
        record.successor = static_cast<LC57::SegmentIndex>(7 - index);
        record.targetBits = 0x7FFF2345;
        record.speedRpm = 3000;
        record.accelerationMs = 1;
        record.decelerationMs = 32767;
        record.delayMs = UINT16_MAX;
        uint16_t words[LC57::SEGMENT_WORDS] = {};
        assert(LC57::encodeSegment(record, words));
        assert(words[0] == (0x80 | ((7 - index) << 8)) && words[1] == 0x2345 && words[2] == 0x7FFF);
        assert(words[3] == 3000 && words[4] == 1 && words[5] == 32767 && words[6] == UINT16_MAX);
        uint8_t bytes[23] = {};
        assert(LC57::buildReadRegisters(2, base, 7, bytes, sizeof(bytes)) == 8);
        assert(!LC57::buildReadRegisters(2, base, 8, bytes, sizeof(bytes)));
        assert(!LC57::buildReadRegisters(2, base + 7, 1, bytes, sizeof(bytes)));
        assert(!LC57::buildReadRegisters(2, base + 1, 1, bytes, sizeof(bytes)));
        assert(!LC57::buildReadRegisters(2, base + 2, 1, bytes, sizeof(bytes)));
        assert(LC57::buildWriteMultipleRegisters(2, base, words, 7, bytes, sizeof(bytes)) == 23);
        assert(bytes[9] == 0x23 && bytes[10] == 0x45 && bytes[11] == 0x7F && bytes[12] == 0xFF);
        assert(!LC57::buildWriteMultipleRegisters(2, base, words, 7, bytes, sizeof(bytes) - 1));
        assert(!LC57::buildWriteMultipleRegisters(2, base, words, 8, bytes, sizeof(bytes)));
        assert(LC57::buildWriteMultipleRegisters(2, base, words, 6, bytes, sizeof(bytes)) == 21);
        assert(LC57::buildWriteMultipleRegisters(2, base + 1, words + 1, 2, bytes, sizeof(bytes)) == 13);
        assert(!LC57::buildWriteMultipleRegisters(2, base + 2, words, 2, bytes, sizeof(bytes)));
        for (uint16_t offset = 0; offset < 8; ++offset) {
            const bool scalar = offset == 0 || (offset >= 3 && offset <= 6);
            assert(bool(LC57::buildWriteSingleRegister(2, base + offset, 1, LC57::SingleWrite::SETTING,
                                                       bytes, sizeof(bytes))) == scalar);
        }
        LC57::SegmentObservation raw;
        raw.segment = index;
        raw.rawMode = words[0];
        raw.target.low = words[1];
        raw.target.high = words[2];
        raw.speedRpm = words[3];
        raw.rawAccelerationTime = words[4];
        raw.rawDecelerationTime = words[5];
        raw.rawDelay = words[6];
        LC57::SegmentCandidate decoded;
        assert(LC57::decodeSegment(raw, decoded) && decoded.targetBits == record.targetBits);
        assert(decoded.relative && decoded.successor == record.successor && decoded.delayMs == record.delayMs);
        raw.rawMode |= 0x800;
        assert(!LC57::decodeSegment(raw, decoded) && decoded.successor == record.successor);
        record.automatic = true;
        assert(!LC57::encodeSegment(record, words) && words[2] == 0x7FFF);
        record.automatic = false;
        record.targetBits = 0x80000000u;
        assert(!LC57::encodeSegment(record, words) && words[2] == 0x7FFF);
        record.targetBits = 0;
        record.successor = static_cast<LC57::SegmentIndex>(8);
        assert(!LC57::encodeSegment(record, words) && words[0] == (0x80 | ((7 - index) << 8)));
    }
    for (unsigned index : {8u, 255u}) {
        const auto invalid = static_cast<LC57::SegmentIndex>(index);
        assert(!LC57::validSegment(invalid) && !LC57::segmentAddress(invalid));
    }
}

void inputReads(unsigned before) {
    readReply(before, 0x001F, 10, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    readReply(before + 1, 0x030B, 1, {0});
}

void storedRead(uint8_t index, uint16_t mode, bool status) {
    readReply(0, 0x0010, 1, {1000});
    inputReads(1);
    if (status) readReply(3, 0x2401, 1, {5});
    readReply(status ? 4 : 3, static_cast<uint16_t>(0x2600 + 8 * index), 7,
              {mode, 0x2345, 1, 60, 100, 200, 54321});
}

uint32_t startStored(uint8_t index, bool observe) {
    auto selected = target(2);
    Probe::Lc57PositionCommand request;
    assert(inspectLc57PositionPrerequisites(selected, request.facts));
    request.facts.inputTriggerInhibited = true;
    request.facts.limits.maximumRpm = 120;
    request.facts.limits.minimumRampMs = 50;
    request.position.setup = MoveSetup::USE_STORED;
    request.position.segment.segment = index;
    request.position.completion = observe ? LC57::MoveCompletion::NATIVE_COMPLETE : LC57::MoveCompletion::ACKNOWLEDGED;
    uint32_t id = 0;
    assert(submitLc57Position(selected, request, id) && id);
    return id;
}

Probe::Lc57PositionResult finishStored(uint32_t id) {
    Probe::Lc57PositionResult result;
    for (unsigned i = 0; i < 60000; ++i) {
        if (copyLc57PositionResult(id, result)) return result;
        step();
    }
    assert(false && "stored segment did not terminate");
    return result;
}

void storedStartParity() {
    for (uint8_t index = 0; index < LC57::SEGMENT_COUNT; ++index) {
        qualify(true);
        uint32_t id = 0;
        if (index % 2 == 0) id = startStored(index, true);
        else {
            command("@3 lc57 segment start " + std::to_string(index) + " 120 50 observe triggers-inhibited 2");
            contains("accepted");
            id = app->latestOperationId;
        }
        storedRead(index, 0x780, true);
        writeFrame(5, 2, 0x2402, 0);
        actionReply(hardware.tx);
        writeFrame(6, 2, 0x2402, static_cast<uint16_t>(0x10 + index));
        actionReply(hardware.tx);
        readReply(7, 0x2401, 1, {5});
        readReply(8, 0x2401, 1, {1});
        Probe::Lc57PositionResult pending;
        assert(!copyLc57PositionResult(id, pending)); // A stale high sample did not finish.
        readReply(9, 0x2401, 1, {5});
        const auto result = finishStored(id);
        const auto& move = result.move;
        assert(move.outcome == ActionOutcome::OBSERVED && move.completion == LC57::PositionCompletion::NATIVE_COMPLETE);
        assert(move.stageVerified && move.rawDelay == 54321 && !result.stopRequired);
        assert(move.setupExecution == ActionExecution::NOT_TRANSMITTED && move.clearExecution == ActionExecution::ACKNOWLEDGED);
        assert(move.execution == ActionExecution::ACKNOWLEDGED && move.polls == 3 && hardware.writes == 10);
        assert(hardware.time < 54321000); // Delay is an automatic-transition setting, not a witness.
        command("@4 result " + std::to_string(id));
        contains("\"position_kind\":\"stored\"");
        if (index == 0 && std::getenv("MOTORCONTROLRS_LC57_STAGE07_OUTPUT")) std::fputs(Serial.output.c_str(), stdout);
    }
    for (uint16_t rejected : {0x8000, 0x0800, 0x0001}) {
        qualify();
        const auto id = startStored(7, false);
        storedRead(7, rejected, false);
        const auto result = finishStored(id);
        assert(result.move.outcome == ActionOutcome::REPLY_ERROR && !result.stopRequired && hardware.writes == 4);
    }
    qualify();
    LC57::MovePrerequisites facts;
    assert(inspectLc57PositionPrerequisites(target(2), facts));
    LC57::MoveContext sentinel;
    sentinel.operationId = 99;
    assert(!LC57::prepareStoredSegment(sentinel, static_cast<LC57::SegmentIndex>(8),
        LC57::MoveCompletion::ACKNOWLEDGED, facts, 1, ActionOptions(), 0, 100000));
    assert(sentinel.operationId == 99);
    command("@4 lc57 segment start 8 120 50 ack triggers-inhibited 2");
    contains("invalid_arguments");
    command("@4 lc57 segment start 7 120 50 observe triggers-inhibited 2");
    contains("qualification_required");
    assert(hardware.writes == 0);
}

void storedStop() {
    qualify(true);
    const auto id = startStored(7, true);
    storedRead(7, 0, true);
    writeFrame(5, 2, 0x2402, 0);
    actionReply(hardware.tx);
    writeFrame(6, 2, 0x2402, 0x17);
    const auto selected = target(2);
    Probe::Lc57ActionCommand emergency;
    emergency.stop.behavior = StopBehavior::PROFILE_EMERGENCY;
    uint32_t stop = 0;
    assert(submitLc57Action(selected, emergency, stop) && stop);
    actionReply(hardware.tx);
    writeFrame(7, 2, 0x2402, 0x40);
    actionReply(hardware.tx);
    assert(finishStored(id).move.outcome == ActionOutcome::CANCELLED);
    Probe::Lc57ActionResult stopped;
    for (unsigned i = 0; i < 60000 && !copyLc57ActionResult(stop, stopped); ++i) step();
    assert(stopped.action.execution == ActionExecution::ACKNOWLEDGED && stopped.interruptedOperationId == id);
    assert(!finishStored(id).stopRequired && hardware.writes == 8);

    qualify();
    const auto ack = startStored(7, false);
    storedRead(7, 0, false);
    writeFrame(4, 2, 0x2402, 0);
    actionReply(hardware.tx);
    writeFrame(5, 2, 0x2402, 0x17);
    actionReply(hardware.tx);
    const auto retained = finishStored(ack);
    assert(retained.stopRequired && retained.move.outcome == ActionOutcome::ACKNOWLEDGED);
    assert(acknowledgeLc57PositionDelivery(ack) && !releaseOperation(ack));
}

void segmentSpeedParity() {
    for (uint8_t index = 0; index < LC57::SEGMENT_COUNT; ++index) {
        qualify();
        const auto direction = index % 2 ? LC57::JogDirection::NEGATIVE : LC57::JogDirection::POSITIVE;
        const auto selected = target(2);
        Probe::Lc57VelocityCommand request;
        assert(inspectLc57VelocityPrerequisites(selected, request.facts));
        request.facts.inputTriggerInhibited = true;
        request.storedSegmentSpeed = true;
        request.segmentSpeed.index = static_cast<LC57::SegmentIndex>(index);
        request.segmentSpeed.direction = direction;
        request.segmentSpeed.durationUs = 130000;
        request.segmentSpeed.maximumRpm = 120;
        const bool pollAcrossExpiry = index == 4;
        request.options.stopDispatchWindowUs = pollAcrossExpiry ? 50000 : Probe::LC57_JOG_STOP_DISPATCH_US;
        request.segmentSpeed.requireObservedStop = true;
        LC57::VelocityContext sentinel;
        sentinel.operationId = 99;
        assert(LC57::prepareSegmentSpeed(sentinel, request.segmentSpeed, request.facts, 1,
            request.options, 0, 200000).code == Err::UNSUPPORTED && sentinel.operationId == 99);
        uint32_t id = 0;
        assert(submitLc57Velocity(selected, request, id).code == Err::UNSUPPORTED && !id && !hardware.writes);
        request.segmentSpeed.requireObservedStop = false;
        if (index % 2 == 0) assert(submitLc57Velocity(selected, request, id) && id);
        else {
            command("@4 lc57 segment speed " + std::to_string(index) + " neg 130 120 ack triggers-inhibited 2");
            contains("accepted");
            id = app->latestOperationId;
        }
        inputReads(0);
        readReply(2, static_cast<uint16_t>(0x2603 + 8 * index), 1, {60});
        writeFrame(3, 2, 0x2402, static_cast<uint16_t>((index % 2 ? 0x50 : 0x30) + index));
        assert(!cancelLc57Velocity(id));
        auto& run = lc57Record(*app, id)->velocity->velocity;
        const bool loseStart = index == 6;
        const bool losePoll = index == 7;
        const bool loseStop = index == 5;
        unsigned stopBefore = 4;
        if (!loseStart) {
            actionReply(hardware.tx);
            for (unsigned i = 0; i < 3000 && run.phase != LC57::VelocityPhase::OBSERVING; ++i) step();
            assert(run.phase == LC57::VelocityPhase::OBSERVING && run.needsStop);
            if (losePoll || pollAcrossExpiry) {
                waitReadTx(4);
                ++stopBefore;
                if (pollAcrossExpiry)
                    scheduleReply(run.stopDueUs + 1000, frame({2, 3, 2, 0x80, 0x11}), hardware.txCharacterUs);
            } else {
                advanceHardware(run.stopDueUs);
                serviceApplication();
            }
        }
        const auto due = run.stopDueUs;
        const auto* active = app->owner.activeExpectation();
        if (loseStart) assert(active && active->value == 0x36 && hardware.time < due);
        for (unsigned i = 0; i < 300000 && hardware.writes == stopBefore; ++i) step();
        writeFrame(stopBefore, 2, 0x2402, 0x40);
        if (!loseStop) actionReply(hardware.tx);
        Probe::Lc57VelocityResult result;
        for (unsigned i = 0; i < 300000 && !copyLc57VelocityResult(id, result); ++i) step();
        assert(result.velocity.stopExecution == (loseStop ? ActionExecution::UNKNOWN : ActionExecution::ACKNOWLEDGED));
        assert(result.velocity.execution == (loseStart ? ActionExecution::UNKNOWN : ActionExecution::ACKNOWLEDGED));
        assert(result.stopRequired == loseStop && result.velocity.stopDueUs == due);
        if (loseStart) assert(result.velocity.triggerEvidence.deliveredUs <= due + 10);
        if (pollAcrossExpiry) {
            assert(result.velocity.outcome == ActionOutcome::ACKNOWLEDGED && !result.recoveryId);
            assert(result.velocity.lastObservation.latestUs > due);
        }
        assert(result.velocity.storedSpeedRpm == 60 && result.velocity.completion == ActionCompletion::NOT_OBSERVED);
        assert(result.velocity.setupExecution == ActionExecution::NOT_TRANSMITTED);
        for (unsigned i = 0; i < 1000; ++i) step();
        assert(hardware.writes == stopBefore + 1);
        command("@5 result " + std::to_string(id));
        contains("\"segment_stop_qualified\":false");
        if (index == 0 && std::getenv("MOTORCONTROLRS_LC57_STAGE07_OUTPUT")) std::fputs(Serial.output.c_str(), stdout);
    }
}
} // namespace

int main() {
    storedRecords();
    storedStartParity();
    storedStop();
    segmentSpeedParity();
}
