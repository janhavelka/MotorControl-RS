// SPDX-License-Identifier: MIT
#include "fakes/esp32_uart/Lc57AppFixture.h"

namespace {
void ready() {
    fresh();
    changeBaud(38400);
    writeResponseConfirmed = true;
    command("@1 lc57 qualify 2 stationary set");
    contains("\"stationary_qualified\":true");
}

Probe::Lc57SettingsCommand settingsCommand() {
    Probe::Lc57SettingsCommand request;
    assert(inspectLc57SettingsPrerequisites(target(2), request.facts));
    request.facts.inputTriggerInhibited = true;
    request.segment.index = LC57::SegmentIndex::S7;
    request.segment.relative = true;
    request.segment.successor = LC57::SegmentIndex::S5;
    request.segment.targetBits = 0x12345;
    request.segment.speedRpm = 60;
    request.segment.accelerationMs = 100;
    request.segment.decelerationMs = 200;
    request.segment.delayMs = 54321;
    return request;
}

void preflight(uint16_t input = 0, uint16_t assignment = 0) {
    readReply(0, 0x001F, 10, {0x10, 0, 0, assignment, 0, 0, 0, 0, 0, 0});
    readReply(1, 0x030B, 1, {input});
}

Probe::Lc57SettingsResult finishSettings(uint32_t id) {
    Probe::Lc57SettingsResult result;
    for (unsigned i = 0; i < 300000; ++i) {
        if (copyLc57SettingsResult(id, result)) return result;
        step();
    }
    assert(false && "LC57BK settings did not settle");
    return result;
}

void stagedRecord(bool empty = false) {
    preflight();
    if (empty) {
        readReply(2, 0x2638, 7, {0x580, 0x2345, 1, 60, 100, 200, 54321});
        return;
    }
    readReply(2, 0x2638, 7, {0x8000, 0, 0, 50, 100, 200, 0});
    waitReadTx(3);
    assert(hardware.tx == frame({2, 16, 0x26, 0x38, 0, 7, 14,
        5, 0x80, 0x23, 0x45, 0, 1, 0, 60, 0, 100, 0, 200, 0xD4, 0x31}));
}

void segmentSettingsParity() {
    fresh();
    uint32_t rejected = 0;
    const auto unsupported = submitLc57Settings(lc57Target(*app, 2), Probe::Lc57SettingsCommand(), rejected);
    assert(unsupported.code == Err::UNSUPPORTED && !rejected && !hardware.writes);
    for (bool cli : {false, true}) {
        ready();
        const auto selected = target(2);
        uint32_t id = 0;
        if (cli) {
            command("@2 lc57 segment set 7 rel 74565 60 100 200 54321 5 triggers-inhibited 2");
            contains("accepted");
            id = app->latestOperationId;
        } else {
            auto request = settingsCommand();
            request.facts.inputTriggerInhibited = false;
            assert(!submitLc57Settings(selected, request, id) && !id && !hardware.writes);
            request.facts.inputTriggerInhibited = true;
            request.segment.automatic = true;
            LC57::SettingsContext sentinel;
            sentinel.operationId = 99;
            assert(!LC57::prepareSegmentSettings(sentinel, request.segment, request.facts, 1, 0, 100000));
            assert(sentinel.operationId == 99);
            assert(!submitLc57Settings(selected, request, id) && !id && !hardware.writes);
            request.segment.automatic = false;
            request.segment.decelerationMs = 0;
            assert(!submitLc57Settings(selected, request, id) && !id && !hardware.writes);
            request.segment.decelerationMs = 200;
            assert(submitLc57Settings(selected, request, id) && id);
        }
        assert(!cancelLc57Probe(id));
        stagedRecord();
        actionReply(frame({2, 16, 0x26, 0x38, 0, 7}));
        readReply(4, 0x2638, 7, {0x580, 0x2345, 1, 60, 100, 200, 54321});
        const auto result = finishSettings(id);
        Probe::Lc57ProbeResult probe;
        probe.observation.operationId = 777;
        assert(!copyLc57ProbeResult(id, probe) && probe.observation.operationId == 777);
        assert(!acknowledgeLc57ProbeDelivery(id));
        assert(result.settings.verified && result.settings.previousKnown && result.settings.readbackKnown);
        assert(result.settings.previous[0] == 0x8000 && result.settings.previous[6] == 0);
        assert(result.settings.writeEvidence.execution == ActionExecution::ACKNOWLEDGED);
        assert(result.configurationGenerationAfter == selected.configurationGeneration + 1);
        assert(hardware.writes == 5 && !result.stale);
        command("@3 result " + std::to_string(id));
        contains("\"readback\":[1408,9029,1,60,100,200,54321]");
        contains("\"verified\":true");
        if (!cli && std::getenv("MOTORCONTROLRS_LC57_STAGE07_OUTPUT")) std::fputs(Serial.output.c_str(), stdout);
        if (!cli) assert(acknowledgeLc57SettingsDelivery(id));
        assert(releaseOperation(id));
    }
    ready();
    auto request = settingsCommand();
    const auto selected = target(2);
    uint32_t id = 0;
    assert(submitLc57Settings(selected, request, id));
    stagedRecord(true);
    const auto same = finishSettings(id);
    assert(same.settings.verified && same.settings.writeEvidence.execution == ActionExecution::NOT_TRANSMITTED);
    assert(same.configurationGenerationAfter == selected.configurationGeneration && hardware.writes == 3);
}

void inputSettingsParity() {
    for (bool cli : {false, true}) {
        ready();
        const auto selected = target(2);
        uint32_t id = 0;
        if (cli) {
            command("@2 lc57 segment input DI4 cmd2 777 triggers-inhibited 2");
            contains("accepted");
            id = app->latestOperationId;
        } else {
            auto request = settingsCommand();
            request.kind = Probe::Lc57SettingsKind::SEGMENT_INPUT;
            request.terminal = LC57::InputTerminal::DI4;
            request.expectedPrevious = 777;
            LC57::SettingsContext sentinel;
            sentinel.operationId = 99;
            assert(!LC57::prepareSegmentInputSettings(sentinel, request.terminal, request.function,
                request.expectedPrevious, request.facts, 1, 0, 100000) && sentinel.operationId == 99);
            assert(!submitLc57Settings(selected, request, id) && !hardware.writes);
            request.function = LC57::InputFunction::SEGMENT_BIT2;
            assert(submitLc57Settings(selected, request, id) && id);
        }
        preflight();
        readReply(2, 0x0028, 1, {777});
        writeFrame(3, 2, 0x0028, 42);
        actionReply(hardware.tx);
        readReply(4, 0x0028, 1, {42});
        const auto result = finishSettings(id);
        assert(result.settings.verified && result.settings.previous[0] == 777 && result.settings.readback[0] == 42);
        assert(result.settings.writeEvidence.execution == ActionExecution::ACKNOWLEDGED && hardware.writes == 5);
    }
    ready();
    command("@2 lc57 segment input DI1 trigger 0 triggers-inhibited inputs 1 1 2");
    contains("accepted");
    const auto id = app->latestOperationId;
    preflight(1, 37);
    readReply(2, 0x0022, 1, {37});
    const auto changed = finishSettings(id);
    assert(changed.settings.state == ActionState::FAILED && changed.settings.previous[0] == 37);
    assert(changed.settings.writeEvidence.execution == ActionExecution::NOT_TRANSMITTED && hardware.writes == 3);
}

void settingsPartialEvidence() {
    LC57::SettingsContext empty;
    LC57::PreparedSettings work;
    work.reg = 1234;
    assert(!LC57::nextSettings(empty, 0, work) && work.reg == 1234);
    LC57::ActionResponse event;
    assert(!LC57::advanceSettings(empty, event, 0) && empty.state == ActionState::EMPTY);
    ready();
    auto request = settingsCommand();
    const auto selected = target(2);
    uint32_t id = 0;
    assert(submitLc57Settings(selected, request, id));
    stagedRecord();
    assert(cancelLc57Settings(id));
    actionReply(frame({2, 16, 0x26, 0x38, 0, 7}));
    auto result = finishSettings(id);
    assert(result.settings.outcome == ActionOutcome::CANCELLED && result.settings.previousKnown);
    assert(result.settings.writeEvidence.execution == ActionExecution::ACKNOWLEDGED && !result.settings.readbackKnown);
    assert(result.configurationGenerationAfter == selected.configurationGeneration + 1 && hardware.writes == 4);

    ready();
    request = settingsCommand();
    assert(submitLc57Settings(target(2), request, id));
    stagedRecord();
    result = finishSettings(id);
    assert(result.settings.writeEvidence.execution == ActionExecution::UNKNOWN && hardware.writes == 4);
    assert(!result.settings.readbackKnown && !result.settings.verified);

    ready();
    request = settingsCommand();
    assert(submitLc57Settings(target(2), request, id));
    stagedRecord();
    actionReply(frame({2, 16, 0x26, 0x38, 0, 7}));
    readReply(4, 0x2638, 7, {0x580, 0x2345, 1, 60, 100, 200, 1});
    result = finishSettings(id);
    assert(result.settings.writeEvidence.execution == ActionExecution::ACKNOWLEDGED && result.settings.readbackKnown);
    assert(result.settings.readback[6] == 1 && !result.settings.verified && hardware.writes == 5);
}
} // namespace

int main() {
    segmentSettingsParity();
    inputSettingsParity();
    settingsPartialEvidence();
}
