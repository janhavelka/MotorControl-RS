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
}
int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--transcript") { consoleProbes(true); return 0; }
    direct();
    mixedPressure();
    consoleProbes(false);
}
