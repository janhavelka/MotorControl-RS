// SPDX-License-Identifier: MIT
#include "fakes/esp32_uart/Lc57AppFixture.h"

namespace {
Probe::Tl57ProbeResult finishProbe(uint32_t operation) {
    Probe::Tl57ProbeResult result;
    for (unsigned i = 0; i < 60000; ++i) {
        if (copyTl57ProbeResult(operation, result)) return result;
        step();
    }
    assert(false && "TL57 probe did not terminate");
    return result;
}

Probe::Tl57ReadResult finishRead(uint32_t operation) {
    Probe::Tl57ReadResult result;
    for (unsigned i = 0; i < 60000; ++i) {
        if (copyTl57ReadResult(operation, result)) return result;
        step();
    }
    assert(false && "TL57 read did not terminate");
    return result;
}

void configurationReplies(unsigned before) {
    readReply(before, 0x10, 6, {0x61, 1, 7, 3, 5, 17});
    readReply(before + 1, 0x1A, 4, {10, 7, 9, 5});
    readReply(before + 2, 0x1F, 8, {0, 2, 1, 0, 1600, 1, 0, 1});
    readReply(before + 3, 0x28, 1, {1});
    readReply(before + 4, 0x30, 9, {0xFFFF, 10, 20, 0, 30, 40, 100, 0xFFFF, 0xFC18});
    readReply(before + 5, 0x40, 11, {24, 21, 22, 23, 0, 10, 0, 200, 0xFFFF, 0xFF38, 1});
    readReply(before + 6, 0x100, 8, {2, 0xBEEF, 100, 0, 0, 0, 0, 0});
    readReply(before + 7, 0x109, 17, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17});
}

void directReads() {
    fresh(); changeBaud(38400);
    Tl57ProbeTarget target;
    uint32_t id = 0;
    assert(inspectTl57ProbeTarget(2, target));
    auto wrong = target; ++wrong.coordinateGeneration;
    assert(!submitTl57Read(wrong, TL57::ReadKind::STATE, id) && !id && !hardware.writes);
    TL57::ReadInterpretation declared;
    declared.variant = TL57::Variant::ENCODERLESS_TLO;
    assert(submitTl57Read(target, TL57::ReadKind::STATE, id, declared));
    assert(!cancelTl57Probe(id) && !acknowledgeTl57ProbeDelivery(id));
    command("@40 status"); command("@41 health"); assert(hardware.writes <= 1);
    if (!hardware.writes) waitReadTx(0);
    assert(hardware.tx == frame({2,3,0,4,0,7}));
    actionReply(frame({2,3,14,0x80,0x11,0,0,0,0x15,0,6,0x80,0,0,0,0,0}));
    auto result = finishRead(id);
    TL57::StateObservation state;
    assert(TL57::getState(result.read, state) && state.rawPosition == INT32_MIN &&
        state.positionMeaning == TL57::PositionMeaning::COMMAND_PULSES && state.outputs[1]);
    assert(!result.stale && TL57::stationaryEvidence(state, tl57ReadBinding(target), nowUs(), 100000));
    assert(hardware.writes == 1 && !releaseOperation(id));
    changeBaud(19200);
    assert(copyTl57ReadResult(id, result) && result.stale && !submitTl57Read(target, TL57::ReadKind::STATE, id));
    assert(acknowledgeTl57ReadDelivery(id) && releaseOperation(id));

    assert(inspectTl57ProbeTarget(2, target));
    assert(submitTl57Read(target, TL57::ReadKind::CONFIGURATION, id));
    readReply(1, 0x10, 6, {0, 0, 1, 2, 3, 4});
    waitReadTx(2);
    assert(hardware.tx == frame({2,3,0,0x1A,0,4}));
    actionReply(frame({2,0x83,2}));
    result = finishRead(id);
    TL57::ConfigurationObservation untouched;
    untouched.subdivision = 77;
    assert(!TL57::getConfiguration(result.read, untouched) && untouched.subdivision == 77);
    assert(result.read.attempts == 2 && result.read.steps[0].status && result.read.steps[1].status.code == Err::EXCEPTION);
    assert(result.read.steps[1].status.detail == 2 && hardware.writes == 3);
    assert(acknowledgeTl57ReadDelivery(id) && releaseOperation(id));

    assert(submitTl57Read(target, TL57::ReadKind::VERSIONS, id) && cancelTl57Read(id));
    assert(finishRead(id).read.outcome == ReadOutcome::CANCELLED && hardware.writes == 3);
    assert(acknowledgeTl57ReadDelivery(id) && releaseOperation(id));
}

void direct() {
    fresh();
    hardware.txCharacterUs = 87; // Default fake host is 115200 8N1.
    Tl57ProbeTarget t;
    assert(inspectTl57ProbeTarget(2, t) && t.tuple.baud == 115200);
    HostTiming timing;
    assert(hostTiming(t.tuple, timing, DriveProfile::LICHUAN_TL57) && timing.replyGapUs == timing.runner.gap35Us);
    uint32_t id = 987;
    auto wrong = t; wrong.tuple.format = HostFormat::O8_1;
    assert(!submitTl57Probe(wrong, id) && id == 987);
    wrong = t; ++wrong.configurationGeneration;
    assert(!submitTl57Probe(wrong, id) && !hardware.writes);
    command("@1 discover profile lichuan_tl57_rs485"); contains("unsupported_profile");
    assert(!hardware.writes);
    assert(submitTl57Probe(t, id));
    uint32_t refused = 77;
    assert(!submitTl57Probe(t, refused) && refused == 77);
    assert(!cancelLc57Probe(id) && !acknowledgeLc57ProbeDelivery(id));
    command("@2 probe 2"); contains("axis_conflict");
    readReply(0, 1, 1, {0x4eea});
    auto result = finishProbe(id);
    assert(result.observation.operationId == id && result.observation.rawVersionKnown &&
        result.observation.rawVersion == 0x4eea && result.observation.confidence == ProbeConfidence::RESPONDER_ONLY);
    assert(!result.stale && !app->lc57Cache.operationId && !releaseOperation(id));
    command("@7 status"); contains("\"raw_version\":20202");
    assert(hardware.writes == 1);
    command("@3 result " + std::to_string(id)); contains("raw_version");
    assert(!releaseOperation(id));
    changeBaud(38400);
    assert(copyTl57ProbeResult(id, result) && result.stale && !submitTl57Probe(t, refused));
    assert(acknowledgeTl57ProbeDelivery(id) && releaseOperation(id));
    assert(!copyTl57ProbeResult(id, result) && result.observation.operationId == id);

    assert(inspectTl57ProbeTarget(2, t) && submitTl57Probe(t, id));
    assert(cancelTl57Probe(id));
    assert(finishProbe(id).observation.outcome == ProbeOutcome::CANCELLED);
    assert(acknowledgeTl57ProbeDelivery(id) && releaseOperation(id) && hardware.writes == 1);

    assert(submitTl57Probe(t, id));
    uint32_t lcId;
    assert(!submitLc57Probe(target(2), lcId));
    assert(submitLc57Probe(target(3), lcId));
    assert(cancelLc57Probe(lcId));
    const auto lost = finishProbe(id);
    assert(lost.observation.outcome == ProbeOutcome::NO_RESPONSE && hardware.writes == 2);
    assert(app->owner.needsRecovery() && !submitTl57Probe(t, refused));
    assert(acknowledgeTl57ProbeDelivery(id) && releaseOperation(id));
}

void mixedPressure() {
    fresh(); changeBaud(38400);
    uint32_t ess, lc, tl, other;
    assert(probe(app, 1, 2, ess) == Probe::Action::OK);
    waitReadTx(0);
    Tl57ProbeTarget binding;
    assert(inspectTl57ProbeTarget(3, binding) && submitTl57Probe(binding, tl));
    assert(submitLc57Probe(target(4), lc));
    assert(probe(app, 2, 5, other) == Probe::Action::OK);
    assert(probe(app, 3, 6, other) == Probe::Action::OK);
    assert(app->owner.pending() == ORDINARY_PENDING);
    uint32_t refused = 99;
    assert(inspectTl57ProbeTarget(7, binding) && !submitTl57Probe(binding, refused) && refused == 99);
    StopPolicy policy; policy.behavior = StopBehavior::DIRECT;
    assert(!submitStop(3, policy, refused) && submitStop(1, policy, other));
    actionReply(frame({2,3,2,0x4e,0xea}));
    waitReadTx(1);
    assert(hardware.tx == frame({1,6,0,0x27,2,0}));
    assert(cancelTl57Probe(tl) && finishProbe(tl).observation.execution == ActionExecution::NOT_TRANSMITTED);
    assert(acknowledgeTl57ProbeDelivery(tl) && releaseOperation(tl));
}

void printOutput(bool print) {
    if (print) std::fputs(Serial.output.c_str(), stdout);
    Serial.output.clear();
}

void consoleProbes(bool print) {
    fresh();
    hardware.txCharacterUs = 87; // Default fake host is 115200 8N1.
    for (unsigned i = 0; i < 120; ++i) step();
    command("@10 debug decoded"); printOutput(print);
    for (uint8_t code : {0, 1, 5, 255}) {
        const auto before = hardware.writes;
        const unsigned commandId = 20 + before * 4;
        command("@" + std::to_string(commandId) + " tl57 probe 2");
        contains("accepted"); printOutput(print);
        const auto operation = app->latestOperationId;
        command("@" + std::to_string(commandId + 1) + " result " + std::to_string(operation));
        contains("pending"); printOutput(print);
        waitReadTx(before);
        assert(hardware.tx == frame({2,3,0,1,0,1}));
        actionReply(code ? frame({2,0x83,code}) : frame({2,3,2,0x4e,0xea}));
        const auto result = finishProbe(operation);
        assert(result.observation.execution == (!code ? ActionExecution::ACKNOWLEDGED :
            code == 1 ? ActionExecution::REJECTED : ActionExecution::UNKNOWN));
        for (unsigned i = 0; i < 1200; ++i) step();
        contains("tl57_probe"); printOutput(print);
        command("@" + std::to_string(commandId + 2) + " result " + std::to_string(operation));
        contains("raw_version"); printOutput(print);
        command("@" + std::to_string(commandId + 3) + " release " + std::to_string(operation));
        contains("lichuan_tl57_rs485"); printOutput(print);
        assert(!tl57Record(*app, operation));
    }
}

void consoleReads(bool print) {
    fresh(); changeBaud(38400);
    command("@90 tl57 read unknown 2"); contains("invalid_kind");
    assert(!hardware.writes);
    command("@100 tl57 read versions 2"); contains("accepted"); printOutput(print);
    auto id = app->latestOperationId;
    command("@101 result " + std::to_string(id)); contains("pending"); printOutput(print);
    readReply(0, 1, 2, {0x4EEA, 0xFFFF});
    auto result = finishRead(id);
    TL57::VersionObservation versions;
    assert(TL57::getVersions(result.read, versions) && versions.word1 == 0x4EEA && versions.word2 == 0xFFFF);
    for (unsigned i = 0; i < 800; ++i) step();
    contains("\"raw_version_2\":65535"); printOutput(print);
    command("@102 release " + std::to_string(id)); printOutput(print);

    command("@103 tl57 read state 2"); contains("accepted"); printOutput(print);
    id = app->latestOperationId;
    readReply(1, 4, 7, {0x8055, 5, 0x1A, 0x8006, 0xFFFF, 0xFC18, 0x8000});
    result = finishRead(id);
    TL57::StateObservation state;
    assert(TL57::getState(result.read, state) && state.rawPosition == -1000 &&
        state.speedRpm == INT16_MIN && state.alarm == TL57::Alarm::UNKNOWN);
    for (unsigned i = 0; i < 800; ++i) step();
    contains("\"raw_position\":-1000"); printOutput(print);
    command("@104 release " + std::to_string(id)); printOutput(print);

    command("@105 tl57 read config 2"); contains("accepted"); printOutput(print);
    id = app->latestOperationId;
    configurationReplies(2);
    result = finishRead(id);
    TL57::ConfigurationObservation config;
    assert(TL57::getConfiguration(result.read, config) && config.subdivision == 1600 &&
        config.configuredLoop == TL57::LoopMode::CLOSED && config.negativeLimit == -200 && config.factory0109[16] == 17);
    for (unsigned i = 0; i < 1000; ++i) step();
    contains("\"subdivision\":1600"); printOutput(print);
    command("@106 result " + std::to_string(id)); contains("\"configured_loop\":\"closed\""); printOutput(print);
    command("@107 release " + std::to_string(id)); contains("lichuan_tl57_rs485"); printOutput(print);
    assert(hardware.writes == 10);
}
}
int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--transcript") { consoleProbes(true); return 0; }
    if (argc == 2 && std::string(argv[1]) == "--read-transcript") { consoleReads(true); return 0; }
    direct();
    directReads();
    mixedPressure();
    consoleProbes(false);
    consoleReads(false);
}
