// SPDX-License-Identifier: MIT
#include "fakes/esp32_uart/Lc57AppFixture.h"

namespace {

enum ResultKind { K_PROBE, K_READ, K_ACTION, K_JOG, K_MOVE, K_SETTINGS };
// Every other kind refuses copy, acknowledge and cancel; outputs stay unchanged.
void otherKindsRefuse(uint32_t id, ResultKind kind) {
    Probe::Tl57ProbeResult p; p.observation.operationId = 4242;
    Probe::Tl57ReadResult r; r.read.operationId = 4242;
    Probe::Tl57ActionResult a; a.action.operationId = 4242;
    Probe::Tl57JogResult j; j.jog.operationId = 4242;
    Probe::Tl57MoveResult m; m.move.operationId = 4242;
    Probe::Tl57SettingsResult s; s.settings.operationId = 4242;
    if (kind != K_PROBE) assert(!copyTl57ProbeResult(id, p) && p.observation.operationId == 4242 && !acknowledgeTl57ProbeDelivery(id) && !cancelTl57Probe(id));
    if (kind != K_READ) assert(!copyTl57ReadResult(id, r) && r.read.operationId == 4242 && !acknowledgeTl57ReadDelivery(id) && !cancelTl57Read(id));
    if (kind != K_ACTION) assert(!copyTl57ActionResult(id, a) && a.action.operationId == 4242 && !acknowledgeTl57ActionDelivery(id) && !cancelTl57Action(id));
    if (kind != K_JOG) assert(!copyTl57JogResult(id, j) && j.jog.operationId == 4242 && !acknowledgeTl57JogDelivery(id) && !cancelTl57Jog(id));
    if (kind != K_MOVE) assert(!copyTl57MoveResult(id, m) && m.move.operationId == 4242 && !acknowledgeTl57MoveDelivery(id) && !cancelTl57Move(id));
    if (kind != K_SETTINGS) assert(!copyTl57SettingsResult(id, s) && s.settings.operationId == 4242 && !acknowledgeTl57SettingsDelivery(id) && !cancelTl57Settings(id));
}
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
    otherKindsRefuse(id, K_READ);
    assert(!cancelTl57Probe(id) && !acknowledgeTl57ProbeDelivery(id));
    command("@40 status"); command("@41 health"); assert(hardware.writes <= 1);
    if (!hardware.writes) waitReadTx(0);
    assert(hardware.tx == frame({2,3,0,4,0,7}));
    actionReply(frame({2,3,14,0x80,0x11,0,0,0,0x15,0,6,0x80,0,0,0,0,0}));
    auto result = finishRead(id);
    otherKindsRefuse(id, K_READ);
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
    otherKindsRefuse(id, K_PROBE);
    assert(!submitTl57Probe(t, refused) && refused == 77);
    assert(!cancelLc57Probe(id) && !acknowledgeLc57ProbeDelivery(id));
    command("@2 probe 2"); contains("axis_conflict");
    readReply(0, 1, 1, {0x4eea});
    auto result = finishProbe(id);
    otherKindsRefuse(id, K_PROBE);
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

Probe::Tl57ActionResult finishAction(uint32_t operation) {
    Probe::Tl57ActionResult result;
    for (unsigned i = 0; i < 60000; ++i) {
        if (copyTl57ActionResult(operation, result)) return result;
        step();
    }
    assert(false && "TL57 action did not terminate");
    return result;
}
ActionRequest actionRequest(ActionKind kind, bool emergency = false) {
    ActionRequest r; r.kind = kind;
    r.positionClearQualified = kind == ActionKind::CLEAR_POSITION;
    if (kind == ActionKind::STOP)
        r.stop.behavior = emergency ? StopBehavior::PROFILE_EMERGENCY : StopBehavior::PROFILE_NORMAL;
    return r;
}
uint32_t submitAction(ActionRequest r) {
    Tl57ProbeTarget t;
    uint32_t id = 0;
    assert(inspectTl57ProbeTarget(2, t) && submitTl57Action(t, r, id));
    return id;
}
void actionRoutes(bool console, bool print) {
    struct Case { const char* text; ActionKind kind; uint16_t word; };
    for (auto c : {Case{"enable", ActionKind::ENABLE, 1280}, {"release", ActionKind::RELEASE, 1536},
            {"clear-alarm", ActionKind::CLEAR_ALARM, 768}, {"clear-position triggers-inhibited", ActionKind::CLEAR_POSITION, 1024},
            {"stop normal", ActionKind::STOP, 32}, {"stop emergency", ActionKind::STOP, 64}}) {
        fresh(); changeBaud(38400);
        const auto initial = tl57Target(*app, 2);
        unsigned writes = 0;
        uint32_t id;
        if (console) {
            for (unsigned i = 0; i < 120; ++i) step(); // Drain the startup banner.
            command(std::string("@111 tl57 ") + c.text + " 2"); contains("accepted"); printOutput(print);
            id = app->latestOperationId;
            command("@112 result " + std::to_string(id)); contains("pending"); printOutput(print);
        } else id = submitAction(actionRequest(c.kind, c.word == 64));
        otherKindsRefuse(id, K_ACTION);
        if (c.kind == ActionKind::CLEAR_POSITION) readReply(writes++, 4, 7, {1,0,0,0,0,100,0});
        writeFrame(writes++, 2, c.kind == ActionKind::STOP ? 78 : 79, c.word);
        actionReply(hardware.tx);
        const uint16_t status = c.kind == ActionKind::ENABLE ? 16 : 1;
        readReply(writes++, 4, 7, {status,0,0,0,0,0,0});
        auto result = finishAction(id);
        otherKindsRefuse(id, K_ACTION);
        assert(!result.stale && result.action.execution == ActionExecution::ACKNOWLEDGED &&
            result.action.completion == ActionCompletion::OBSERVED && result.action.observed.rawStatus == status);
        assert(hardware.writes == writes && tl57Target(*app, 2).coordinateGeneration > initial.coordinateGeneration);
        uint32_t refused = 0;
        assert(!submitTl57Read(initial, TL57::ReadKind::STATE, refused) && !refused);
        if (console) {
            for (unsigned i = 0; i < 800; ++i) step();
            contains("tl57_action"); printOutput(print);
            command("@113 result " + std::to_string(id)); contains("observed"); printOutput(print);
            command("@114 release " + std::to_string(id)); printOutput(print);
        } else {
            assert(!releaseOperation(id) && !acknowledgeTl57ReadDelivery(id));
            assert(acknowledgeTl57ActionDelivery(id) && releaseOperation(id));
        }
    }
}

void stopInterruption() {
    // Preempt at every stage currently yielding a read or a write.
    for (unsigned phase = 0; phase < 5; ++phase) {
        fresh(); changeBaud(38400);
        auto target = tl57Target(*app, 2);
        uint32_t first = 0;
        if (phase < 2) assert(submitTl57Read(target, TL57::ReadKind::CONFIGURATION, first));
        else first = submitAction(actionRequest(ActionKind::CLEAR_POSITION));
        unsigned sent = 0;
        if (phase >= 3) readReply(sent++, 4, 7, {0,0,0,0,0,25,0});
        if (phase == 4) {
            writeFrame(sent++, 2, 79, 1024); actionReply(hardware.tx);
        }
        if (phase != 0) waitReadTx(sent);
        uint32_t stop = submitAction(actionRequest(ActionKind::STOP, true));
        uint32_t duplicate = 0;
        assert(!submitTl57Action(tl57Target(*app, 2), actionRequest(ActionKind::STOP), duplicate));
        if (phase == 1) readReply(sent++, 16, 6, {0,0,0,0,0,0});
        if (phase == 2 || phase == 4) readReply(sent++, 4, 7, {0,0,0,0,0,0,0});
        if (phase == 3) { writeFrame(sent++, 2, 79, 1024); actionReply(hardware.tx); }
        writeFrame(sent++, 2, 78, 64); actionReply(hardware.tx);
        readReply(sent++, 4, 7, {0,0,0,0,0,0,0});
        const auto stopped = finishAction(stop);
        assert(stopped.action.outcome == ActionOutcome::OBSERVED && stopped.interruptedOperationId == first && hardware.writes == sent);
        if (phase < 2) assert(finishRead(first).read.outcome == ReadOutcome::CANCELLED);
        else {
            const auto prior = finishAction(first);
            assert(prior.interruptingStopId == stop && prior.action.outcome == ActionOutcome::CANCELLED && prior.action.completion == ActionCompletion::NOT_OBSERVED);
            assert(prior.action.execution == (phase >= 3 ? ActionExecution::ACKNOWLEDGED : ActionExecution::NOT_TRANSMITTED));
        }
    }
}
void uncertainActions() {
    fresh(); changeBaud(38400);
    auto id = submitAction(actionRequest(ActionKind::ENABLE));
    assert(cancelTl57Action(id));
    assert(finishAction(id).action.execution == ActionExecution::NOT_TRANSMITTED && !hardware.writes);
    assert(acknowledgeTl57ActionDelivery(id) && releaseOperation(id));
    id = submitAction(actionRequest(ActionKind::CLEAR_POSITION));
    readReply(0, 4, 7, {0,0,0,0,0,25,0});
    writeFrame(1, 2, 79, 1024);
    assert(cancelTl57Action(id));
    const auto lost = finishAction(id);
    assert(lost.action.execution == ActionExecution::UNKNOWN && lost.action.outcome == ActionOutcome::CANCELLED &&
        lost.action.completion == ActionCompletion::NOT_OBSERVED && app->owner.needsRecovery() && hardware.writes == 2);
    fresh(); changeBaud(38400);
    id = submitAction(actionRequest(ActionKind::STOP));
    const auto stop = finishAction(id);
    assert(stop.action.execution == ActionExecution::UNKNOWN && stop.action.completion == ActionCompletion::NOT_OBSERVED &&
        hardware.writes == 1);
    fresh(); changeBaud(38400);
    id = submitAction(actionRequest(ActionKind::ENABLE)); writeFrame(0, 2, 79, 1280);
    uint32_t waiting = submitAction(actionRequest(ActionKind::STOP));
    assert(finishAction(id).action.execution == ActionExecution::UNKNOWN && app->owner.needsRecovery());
    advanceHardware(tl57Record(*app, waiting)->deadlineUs);
    const auto expired = finishAction(waiting);
    assert(expired.action.outcome == ActionOutcome::DEADLINE && expired.action.execution == ActionExecution::NOT_TRANSMITTED &&
        expired.action.completion == ActionCompletion::NOT_OBSERVED && hardware.writes == 1);

    fresh(); changeBaud(38400);
    command("@99 tl57 clear-position 2"); contains("qualification_required");
    command("@100 tl57 stop direct 2"); contains("unsupported_policy"); assert(!hardware.writes);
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
struct MoveInput {
    Tl57ProbeTarget target;
    TL57::PositionPrerequisites facts;
    AxisConfig axis;
    AxisReference ref;
    TL57::PositionCommand cmd;
};
MoveInput moveInput() {
    fresh(); changeBaud(38400);
    MoveInput v;
    assert(inspectTl57ProbeTarget(2,v.target));
    uint32_t read;
    assert(submitTl57Read(v.target,TL57::ReadKind::STATE,read));
    readReply(0,4,7,{1,0,0,0,0,0,0});
    assert(TL57::getState(finishRead(read).read,v.facts.state));
    assert(acknowledgeTl57ReadDelivery(read) && releaseOperation(read));
    v.facts.binding=tl57ReadBinding(v.target); v.facts.loop=TL57::LoopMode::OPEN;
    v.facts.maximumRpm=200; v.facts.minimumRampMs=10; v.facts.maximumTravelPulses=1000;
    v.facts.externalTriggersInhibited=true; v.axis.target=v.target.target;
    v.axis.generation=v.target.coordinateGeneration; v.axis.supportedRelativeBases=2;
    v.ref.target=v.axis.target; v.ref.configurationGeneration=v.axis.generation;
    v.ref.basis=RelativeBasis::COMMANDED; v.ref.nativeKnown=true; v.ref.source=ScaleSource::READBACK;
    v.ref.observedUs=v.facts.state.earliestUs; v.ref.maximumAgeUs=5000000;
    v.cmd.move.position.configurationGeneration=v.axis.generation; v.cmd.move.position.basis=v.ref.basis;
    v.cmd.move.position.value=Rational(-1000); v.cmd.move.speedRpm=200;
    v.cmd.accelerationMs=20; v.cmd.decelerationMs=30; v.cmd.pollIntervalUs=1000;
    return v;
}
Probe::Tl57MoveResult finishMove(uint32_t id) {
    Probe::Tl57MoveResult r;
    for (unsigned i=0;i<60000;++i) {
        if (copyTl57MoveResult(id,r)) return r;
        step();
    }
    assert(false && "TL57 move did not settle"); return r;
}
void moveReply(unsigned phase, unsigned before) {
    switch (phase) {
    case 0:
        waitReadTx(before);
        assert(hardware.tx == frame({2,16,0,55,0,2,4,255,255,252,24}));
        actionReply(frame({2,16,0,55,0,2})); break;
    case 1: writeFrame(before,2,54,200); actionReply(hardware.tx); break;
    case 2: writeFrame(before,2,51,0); actionReply(hardware.tx); break;
    case 3: writeFrame(before,2,52,20); actionReply(hardware.tx); break;
    case 4: writeFrame(before,2,53,30); actionReply(hardware.tx); break;
    case 5: readReply(before,48,9,{0,0,0,0,20,30,200,65535,0xFC18}); break;
    case 6: readReply(before,4,7,{1,0,0,0,0,0,0}); break;
    case 7: writeFrame(before,2,78,1); actionReply(hardware.tx); break;
    case 8: readReply(before,4,7,{1,0,0,0,65535,0xFC18,0}); break;
    default: assert(false);
    }
}
void moveRoute(bool cli, bool print) {
    auto v=moveInput(); uint32_t id=0;
    if (cli) {
        command("@190 tl57 move rel -1000 200 0 20 30 write ignore 200 10 1000 open poll-ms 1 triggers-inhibited 2");
        contains("accepted"); printOutput(print); id=app->latestOperationId;
        command("@191 result "+std::to_string(id)); contains("pending"); printOutput(print);
    } else assert(submitTl57Move(v.target,v.cmd,v.axis,v.ref,v.facts,id));
    otherKindsRefuse(id, K_MOVE);
    for (unsigned i=0;i<=8;++i) moveReply(i,i+1);
    auto r=finishMove(id);
    otherKindsRefuse(id, K_MOVE);
    assert(!r.stale && r.move.completion==TL57::MoveCompletion::COMMANDED_ENDPOINT && r.move.attempts==9 &&
        r.move.steps[0].execution==ActionExecution::ACKNOWLEDGED && r.move.trigger==ActionExecution::ACKNOWLEDGED);
    assert(!submitTl57Move(v.target,v.cmd,v.axis,v.ref,v.facts,id) && hardware.writes==10);
    if (cli) {
        for (unsigned i=0;i<1000;++i) step();
        contains("commanded_endpoint"); printOutput(print);
        command("@192 result "+std::to_string(id)); contains("commanded_endpoint"); printOutput(print);
        command("@193 release "+std::to_string(id)); printOutput(print);
    } else {
        assert(!acknowledgeTl57ActionDelivery(id) && !releaseOperation(id));
        assert(acknowledgeTl57MoveDelivery(id) && releaseOperation(id));
    }
}
void closedMoveRoutes(bool cli, bool print) {
    for (bool cycle : {false,true}) {
        auto v=moveInput(); uint32_t id=0;
        v.facts.loop=TL57::LoopMode::CLOSED; v.facts.closedBasisVerified=true;
        v.ref.basis=v.cmd.move.position.basis=RelativeBasis::ACTUAL; v.axis.supportedRelativeBases=1;
        v.cmd.move.setup=MoveSetup::USE_STORED;
        v.cmd.witness=cycle ? TL57::PositionWitness::NATIVE_CYCLE : TL57::PositionWitness::TARGET;
        v.facts.feedback.numerator=cycle ? 0 : 2; v.facts.feedback.tolerance=1;
        if (cli) {
            command(std::string("@200 tl57 move rel -1000 200 0 20 30 stored ignore 200 10 1000 closed-actual 0 ") +
                (cycle ? "0 1 cycle" : "2 1 target") + " poll-ms 1 triggers-inhibited 2");
            contains("accepted"); printOutput(print); id=app->latestOperationId;
        } else assert(submitTl57Move(v.target,v.cmd,v.axis,v.ref,v.facts,id));
        unsigned sent=1;
        moveReply(5,sent++); moveReply(6,sent++); moveReply(7,sent++);
        if (cycle) readReply(sent++,4,7,{4,0,0,0,0,9,10});
        const int16_t raw=cycle ? -757 : -1999;
        readReply(sent++,4,7,{1,0,0,0,65535,static_cast<uint16_t>(raw),0});
        const auto result=finishMove(id);
        assert(result.move.completion==(cycle ? TL57::MoveCompletion::NATIVE_CYCLE : TL57::MoveCompletion::FEEDBACK_ENDPOINT));
        assert(result.move.lastState.rawPosition==raw && hardware.writes==sent);
        if (cli) {
            for (unsigned i=0;i<1000;++i) step();
            contains(cycle ? "native_cycle" : "feedback_endpoint"); printOutput(print);
        }
    }
}
struct JogInput {
    Tl57ProbeTarget target;
    Probe::Tl57JogCommand cmd;
};
JogInput jogInput(bool common=false, uint32_t duration=140000) {
    auto m=moveInput();
    JogInput v; v.target=m.target;
    v.cmd.native.rpm=-100; v.cmd.native.accelerationMs=20; v.cmd.native.decelerationMs=30;
    v.cmd.native.durationUs=duration; v.cmd.maximumRpm=200; v.cmd.minimumRampMs=10;
    v.cmd.externalTriggersInhibited=true; v.cmd.common=common; v.cmd.axis=m.axis;
    v.cmd.velocity.value=Rational(-100); v.cmd.velocity.durationUs=duration;
    v.cmd.velocity.configurationGeneration=m.axis.generation;
    v.cmd.velocity.ramp=VelocityRamp::VERIFIED_CONFIGURED; v.cmd.velocity.stop.behavior=StopBehavior::PROFILE_NORMAL;
    return v;
}
uint32_t startJog(const JogInput& v, bool cli) {
    uint32_t id=0;
    if (!cli) { assert(submitTl57Jog(v.target,v.cmd,id)); return id; }
    command(std::string("@220 tl57 ")+(v.cmd.common ? "velocity" : "jog")+" -100 20 30 "+
        std::to_string(v.cmd.native.durationUs/1000)+" 200 10 triggers-inhibited 2");
    contains("accepted"); return app->latestOperationId;
}
void waitJogTx(unsigned before) {
    for (unsigned i=0;i<350000 && hardware.writes==before;++i) step();
    waitReadTx(before);
}
Probe::Tl57JogResult finishJog(uint32_t id) {
    Probe::Tl57JogResult result;
    for (unsigned i=0;i<350000;++i) {
        if (copyTl57JogResult(id,result)) return result;
        step();
    }
    assert(false && "JOG did not settle"); return result;
}
void jogReply(unsigned phase,unsigned before) {
    waitJogTx(before);
    switch (phase) {
    case 0: writeFrame(before,2,48,uint16_t(-100)); break;
    case 1: writeFrame(before,2,49,20); break;
    case 2: writeFrame(before,2,50,30); break;
    case 3: readReply(before,48,3,{uint16_t(-100),20,30}); return;
    case 4: readReply(before,4,7,{0,0,0,0,0,0,0}); return;
    case 5: writeFrame(before,2,78,8); break;
    case 6: readReply(before,4,7,{4,0,0,0,0,0,uint16_t(-98)}); return;
    case 7: writeFrame(before,2,78,32); break;
    case 8: readReply(before,4,7,{0,0,0,0,0,0,0}); return;
    default: assert(false);
    }
    actionReply(hardware.tx);
}
void jogRoutes(bool cli, bool print, uint32_t duration=140000) {
    for (const bool common : {false,true}) {
        auto v=jogInput(common,duration); const auto id=startJog(v,cli);
        otherKindsRefuse(id, K_JOG);
        if (cli) { command("@221 result "+std::to_string(id)); contains("pending"); printOutput(print); }
        for (unsigned i=0;i<6;++i) jogReply(i,i+1);
        unsigned sent=7;
        for (;;) {
            waitJogTx(sent);
            if (hardware.tx==frame({2,6,0,78,0,32})) break;
            jogReply(6,sent++);
        }
        jogReply(7,sent++); jogReply(8,sent++);
        const auto result=finishJog(id);
        otherKindsRefuse(id, K_JOG);
        assert(result.jog.state==ActionState::SUCCEEDED && result.jog.runningObserved && !result.jog.needsStop &&
            result.jog.stop.completion==ActionCompletion::OBSERVED && hardware.writes==sent);
        if (cli) {
            for (unsigned i=0;i<1000;++i) step();
            contains("stopped_observed"); printOutput(print);
            command("@222 result "+std::to_string(id)); contains("stopped_observed"); printOutput(print);
            command("@223 release "+std::to_string(id));
        } else {
            assert(!releaseOperation(id) && acknowledgeTl57JogDelivery(id) && releaseOperation(id));
        }
    }
}
void interruptJog(bool cli) {
    for (int phase=-1;phase<=6;++phase) {
        auto v=jogInput(); const auto id=startJog(v,cli);
        unsigned sent=1;
        for (int i=0;i<phase;++i) jogReply(unsigned(i),sent++);
        if (phase>=0) waitJogTx(sent);
        uint32_t stop;
        if (cli) { command("@224 tl57 stop emergency 2"); contains("accepted"); stop=app->latestOperationId; }
        else stop=submitAction(actionRequest(ActionKind::STOP,true));
        // A console command can arrive after the first setup byte has left.
        if (phase>=0 || hardware.tx==frame({2,6,0,48,255,156})) jogReply(phase<0 ? 0u : unsigned(phase),sent++);
        waitJogTx(sent); writeFrame(sent++,2,78,64); actionReply(hardware.tx);
        readReply(sent++,4,7,{0,0,0,0,0,0,0});
        const auto stopped=finishAction(stop);
        const auto run=finishJog(id);
        assert(run.interruptingStopId==stop && run.settledStopId==stop &&
            stopped.interruptedOperationId==id && stopped.action.completion==ActionCompletion::OBSERVED &&
            run.jog.outcome==ActionOutcome::CANCELLED && hardware.writes==sent);
    }
}
void refusedJog() {
    auto v=jogInput();
    uint32_t refused=0;
    writeResponseConfirmed=false;
    assert(!submitTl57Jog(v.target,v.cmd,refused) && !refused && hardware.writes==1);
    writeResponseConfirmed=true;
    // Fill the independent urgent records with genuine retained stop results.
    for (unsigned i=0;i<Probe::TL57_STOP_OPERATIONS;++i) {
        Tl57ProbeTarget other;
        assert(inspectTl57ProbeTarget(3,other));
        uint32_t stop=0; const unsigned before=hardware.writes;
        assert(submitTl57Action(other,actionRequest(ActionKind::STOP,false),stop));
        writeFrame(before,3,78,32); actionReply(hardware.tx);
        waitReadTx(before+1); actionReply(frame({3,3,14,0,0,0,0,0,0,0,0,0,0,0,0,0,0}));
        assert(finishAction(stop).action.completion==ActionCompletion::OBSERVED);
    }
    const auto writes=hardware.writes;
    assert(!submitTl57Jog(v.target,v.cmd,refused) && hardware.writes==writes);
    command("@231 tl57 jog -100 20 30 140 200 10 triggers-inhibited 2");
    contains("results_full"); assert(hardware.writes==writes);
}
void jogStopWindow() {
    // Character noise delays the first stop write before any byte is accepted.
    for (bool loseStop : {false,true}) {
        auto v=jogInput(); const auto id=startJog(v,false);
        for (unsigned i=0;i<7;++i) jogReply(i,i+1);
        auto* record=tl57Record(*app,id);
        while (!record->jog->jog.runningObserved) step();
        const auto due=record->jog->jog.stopDueUs, deadline=record->jog->jog.deadlineUs;
        advanceHardware(due); serviceApplication();
        scheduleReply(hardware.time+1000,std::vector<uint8_t>(180,0x55),261,900);
        waitJogTx(8);
        assert(hardware.tx==frame({2,6,0,78,0,32}));
        if (!loseStop) { actionReply(hardware.tx); jogReply(8,9); }
        const auto result=finishJog(id);
        assert(result.stopHeld && result.recovery.id && result.recovery.outcome==Rtu::RecoveryOutcome::RECOVERED &&
            result.beforeRecoveryReason==Rtu::Reason::BUS_TIMEOUT && result.jog.stopDueUs==due && result.jog.deadlineUs==deadline &&
            result.jog.stop.execution==(loseStop ? ActionExecution::UNKNOWN : ActionExecution::ACKNOWLEDGED) &&
            hardware.writes==(loseStop ? 9u : 10u));
    }
    auto v=jogInput(); const auto id=startJog(v,false);
    for (unsigned i=0;i<7;++i) jogReply(i,i+1);
    auto* r=tl57Record(*app,id);
    while (!r->jog->jog.runningObserved) step();
    advanceHardware(r->jog->jog.stopDispatchDeadlineUs+1); serviceApplication();
    auto result=finishJog(id);
    assert(result.jog.serviceMissed && result.jog.needsStop && result.jog.stop.execution==ActionExecution::NOT_TRANSMITTED &&
        !result.jog.status && hardware.writes==8);
}
void lostJog() {
    for (int loss : {5,6,7}) {
        auto v=jogInput(); const auto id=startJog(v,false);
        for (int i=0;i<loss;++i) jogReply(unsigned(i),unsigned(i+1));
        unsigned sent=unsigned(loss+1);
        waitJogTx(sent++);
        if (loss==7) {
            // The final poll count depends on duration; let any pending read complete.
            while (hardware.tx[1]==3) { jogReply(6,sent-1); waitJogTx(sent++); }
            assert(hardware.tx==frame({2,6,0,78,0,32}));
        }
        assert(!cancelTl57Jog(id));
        if (loss!=7) {
            jogReply(7,sent++); jogReply(8,sent++);
        }
        const auto result=finishJog(id);
        assert(!result.jog.status && hardware.writes==sent);
        if (loss==7) {
            assert(!result.recoveryId && result.jog.stop.execution==ActionExecution::UNKNOWN && result.jog.needsStop);
            assert(acknowledgeTl57JogDelivery(id) && !releaseOperation(id));
            uint32_t recovery=0;
            assert(recover(app,0,recovery)==Probe::Action::OK);
            for (unsigned i=0;i<350000 && app->owner.recovering();++i) step();
            const auto stop=submitAction(actionRequest(ActionKind::STOP,true));
            writeFrame(sent++,2,78,64); actionReply(hardware.tx);
            readReply(sent++,4,7,{0,0,0,0,0,0,0});
            assert(finishAction(stop).interruptedOperationId==id);
            assert(finishJog(id).settledStopId==stop && releaseOperation(id) && hardware.writes==sent);
        } else {
            assert(result.recoveryId && result.recovery.outcome==Rtu::RecoveryOutcome::RECOVERED &&
                result.jog.stop.completion==ActionCompletion::OBSERVED && !result.jog.needsStop);
            assert(result.jog.setup[5].execution==(loss==5 ? ActionExecution::UNKNOWN : ActionExecution::ACKNOWLEDGED));
        }
    }
    // A transmitted trigger whose TX cannot settle cannot earn another stop budget.
    auto hung=jogInput(); auto hungId=startJog(hung,false);
    for (unsigned i=0;i<5;++i) jogReply(i,i+1);
    hardware.txCharacterUs=0;
    waitJogTx(6);
    auto stalled=finishJog(hungId);
    assert(stalled.jog.needsStop && stalled.jog.setup[5].execution==ActionExecution::UNKNOWN &&
        stalled.attemptedRecovery && stalled.jog.stop.execution==ActionExecution::NOT_TRANSMITTED && hardware.writes==7);
    auto v=jogInput(); auto id=startJog(v,false); auto other=v.cmd;
    other.native.rpm=100;
    uint32_t refused=0; assert(!submitTl57Jog(v.target,other,refused));
    assert(cancelTl57Jog(id) && finishJog(id).jog.outcome==ActionOutcome::CANCELLED && hardware.writes==1);
    v=jogInput(); changeBaud(19200); changeBaud(38400);
    assert(inspectTl57ProbeTarget(2,v.target) && !submitTl57Jog(v.target,v.cmd,refused) && hardware.writes==1);
}
void interruptMove() {
    for (int phase=-2;phase<=8;++phase) {
        auto v=moveInput(); uint32_t id=0;
        if (phase==-2) v.cmd.move.setup=MoveSetup::VERIFY_AND_UPDATE;
        assert(submitTl57Move(v.target,v.cmd,v.axis,v.ref,v.facts,id));
        for (int i=0;i<phase;++i) moveReply(i,i+1);
        unsigned sent=1+(phase>0 ? unsigned(phase) : 0);
        if (phase!=-1) waitReadTx(sent);
        uint32_t stop=submitAction(actionRequest(ActionKind::STOP,true));
        if (phase==-2) readReply(sent++,48,9,{0,0,0,0,20,30,200,65535,0xFC18});
        else if (phase>=0) moveReply(unsigned(phase),sent++);
        writeFrame(sent++,2,78,64); actionReply(hardware.tx);
        readReply(sent++,4,7,{0,0,0,0,0,0,0});
        const auto stopped=finishAction(stop);
        const auto prior=finishMove(id);
        assert(stopped.interruptedOperationId==id && stopped.action.outcome==ActionOutcome::OBSERVED);
        assert(prior.interruptingStopId==stop && prior.move.outcome==ActionOutcome::CANCELLED &&
            prior.move.completion==TL57::MoveCompletion::UNOBSERVED && hardware.writes==sent);
        assert(prior.move.trigger==(phase>=7 ? ActionExecution::ACKNOWLEDGED : ActionExecution::NOT_TRANSMITTED));
    }
    auto v=moveInput(); uint32_t id=0;
    changeBaud(19200); changeBaud(38400);
    assert(inspectTl57ProbeTarget(2,v.target));
    assert(!submitTl57Move(v.target,v.cmd,v.axis,v.ref,v.facts,id) && hardware.writes==1);
    v=moveInput();
    assert(submitTl57Move(v.target,v.cmd,v.axis,v.ref,v.facts,id));
    moveReply(0,1);
    // Model an invalid owner interval on an already-transmitted setup write.
    auto* record=tl57Record(*app,id);
    assert(record && record->move);
    for (unsigned i=0;i<8000 && !app->owner.result(record->requestId);++i) {
        advanceHardware(hardware.time+10);
        app->owner.service(uart.sample());
    }
    const auto* completion=app->owner.result(record->requestId);
    assert(completion && completion->transport.closureQualified);
    record->move->move.servicedUs=completion->transport.closureEarliestUs+1;
    const auto invalid=finishMove(id);
    assert(invalid.move.outcome==ActionOutcome::REPLY_ERROR && invalid.move.attempts==1 &&
        invalid.move.steps[0].reg==55 && invalid.move.steps[0].execution==ActionExecution::UNKNOWN &&
        invalid.move.steps[0].receivedLength==8 && hardware.writes==2);

    v=moveInput();
    assert(submitTl57Move(v.target,v.cmd,v.axis,v.ref,v.facts,id));
    for (unsigned i=0;i<7;++i) moveReply(i,i+1);
    writeFrame(8,2,78,1); // Drop the start acknowledgement.
    const auto lost=finishMove(id);
    assert(lost.move.trigger==ActionExecution::UNKNOWN && lost.move.completion==TL57::MoveCompletion::UNOBSERVED &&
        hardware.writes==9 && app->owner.needsRecovery());
}

// Stored position slot 15: target -5, 300 rpm, 100/200 ms ramps.
TL57::SettingsCandidate pathSlot() {
    TL57::SettingsCandidate c;
    c.kind = TL57::SettingsKind::POSITION_SLOT; c.slot = 15;
    c.position.target = -5; c.position.speedRpm = 300; c.position.accelerationMs = 100; c.position.decelerationMs = 200;
    return c;
}
TL57::SettingsPrerequisites pathFacts(const MoveInput& v, const TL57::SettingsCandidate& c) {
    TL57::SettingsPrerequisites f;
    f.binding = v.facts.binding; f.state = v.facts.state; f.maximumAgeUs = 5000000;
    f.inhibition.binding = f.binding; f.inhibition.candidate = c; f.inhibition.untilUs = UINT64_MAX;
    return f;
}
Probe::Tl57SettingsResult finishSettings(uint32_t id) {
    Probe::Tl57SettingsResult r;
    for (unsigned i=0;i<60000;++i) {
        if (copyTl57SettingsResult(id,r)) return r;
        step();
    }
    assert(false && "TL57 settings did not settle"); return r;
}
// Prior window, FC10 target pair, three FC06 scalars and the readback window.
void pathReply(unsigned phase, unsigned before) {
    switch (phase) {
    case 0: readReply(before,0xAA,5,{0,0,0,0,0}); break;
    case 1:
        waitReadTx(before);
        assert(hardware.tx == frame({2,16,0,0xAA,0,2,4,0xFF,0xFF,0xFF,0xFB}));
        actionReply(frame({2,16,0,0xAA,0,2})); break;
    case 2: writeFrame(before,2,0xAC,300); actionReply(hardware.tx); break;
    case 3: writeFrame(before,2,0xAD,100); actionReply(hardware.tx); break;
    case 4: writeFrame(before,2,0xAE,200); actionReply(hardware.tx); break;
    case 5: readReply(before,0xAA,5,{0xFFFF,0xFFFB,300,100,200}); break;
    default: assert(false);
    }
}
void pathRoutes(bool cli, bool print) {
    auto v=moveInput(); uint32_t id=0;
    const auto c=pathSlot();
    if (cli) {
        command("@299 tl57 path help"); contains("tl57 path speed SLOT SIGNED_RPM");
        command("@300 tl57 path position 15 -5 300 100 200 2"); contains("qualification_required");
        command("@301 tl57 path position 16 -5 300 100 200 triggers-inhibited 2"); contains("invalid_path_parameters");
        command("@302 tl57 path speed 0 -3001 1 1 triggers-inhibited 2"); contains("invalid_path_parameters");
        command("@303 tl57 path policy busy relative triggers-inhibited 2"); contains("invalid_path_parameters");
        command("@304 tl57 path trigger 0 2"); contains("invalid_kind");
        assert(hardware.writes==1);
        command("@305 tl57 path position 15 -5 300 100 200 triggers-inhibited 2");
        contains("accepted"); printOutput(print); id=app->latestOperationId;
        command("@306 result "+std::to_string(id)); contains("pending"); printOutput(print);
    } else {
        auto f=pathFacts(v,c);
        f.inhibition.candidate.position.target=-6; // Another candidate's guarantee does not cover this one.
        assert(!submitTl57Settings(v.target,c,f,id) && !id && hardware.writes==1);
        assert(submitTl57Settings(v.target,c,pathFacts(v,c),id));
    }
    otherKindsRefuse(id, K_SETTINGS);
    for (unsigned i=0;i<=5;++i) pathReply(i,i+1);
    auto r=finishSettings(id);
    otherKindsRefuse(id, K_SETTINGS);
    TL57::PositionSlot slot;
    assert(!r.stale && r.settings.outcome==ActionOutcome::OBSERVED && r.settings.attempts==6 &&
        TL57::settingsEffect(r.settings)==TL57::SettingsEffect::VERIFIED &&
        TL57::getPositionSlot(r.settings,slot) && slot.target==-5 && hardware.writes==7);
    for (unsigned i=0;i<r.settings.attempts;++i) assert(r.settings.steps[i].reg!=0x4E && r.settings.steps[i].reg!=0x4F);
    // The writes superseded the stationary sample: another edit needs a new state read.
    Tl57ProbeTarget current;
    assert(inspectTl57ProbeTarget(2,current) && current.configurationGeneration!=v.target.configurationGeneration);
    uint32_t refused=0;
    assert(!submitTl57Settings(current,c,pathFacts(v,c),refused) && hardware.writes==7);
    if (cli) {
        for (unsigned i=0;i<1000;++i) step();
        contains("\"effect\":\"verified\""); printOutput(print);
        command("@307 result "+std::to_string(id)); contains("\"target\":-5"); printOutput(print);
        command("@308 release "+std::to_string(id)); printOutput(print);
        command("@309 tl57 path read position 15 2"); contains("accepted"); printOutput(print);
        id=app->latestOperationId;
    } else {
        assert(!acknowledgeTl57MoveDelivery(id) && !releaseOperation(id));
        assert(acknowledgeTl57SettingsDelivery(id) && releaseOperation(id));
        assert(submitTl57SettingsRead(current,TL57::SettingsKind::POSITION_SLOT,15,id));
    }
    // A read needs no stationary state or inhibition and writes nothing.
    readReply(7,0xAA,5,{0xFFFF,0xFFFB,300,100,200});
    r=finishSettings(id);
    assert(r.settings.readOnly && TL57::getPositionSlot(r.settings,slot) && slot.target==-5 &&
        TL57::settingsEffect(r.settings)==TL57::SettingsEffect::NOT_WRITTEN && hardware.writes==8);
    if (cli) {
        for (unsigned i=0;i<1000;++i) step();
        contains("\"read_only\":true"); printOutput(print);
        command("@310 release "+std::to_string(id)); printOutput(print);
    } else assert(acknowledgeTl57SettingsDelivery(id) && releaseOperation(id));

    // Policy: two separate one-word windows; matching words are not rewritten.
    v=moveInput();
    TL57::SettingsCandidate policy;
    policy.kind=TL57::SettingsKind::PATH_POLICY; policy.policy.busy=TL57::BusyPolicy::IGNORE;
    if (cli) {
        command("@311 tl57 path policy ignore relative triggers-inhibited 2"); contains("accepted"); printOutput(print);
        id=app->latestOperationId;
    } else assert(submitTl57Settings(v.target,policy,pathFacts(v,policy),id));
    readReply(1,0x26,1,{0});
    readReply(2,0x4A,1,{0});
    writeFrame(3,2,0x26,1); actionReply(hardware.tx);
    readReply(4,0x26,1,{1});
    readReply(5,0x4A,1,{0});
    r=finishSettings(id);
    TL57::PathPolicy value;
    assert(TL57::getPathPolicy(r.settings,value) && value.busy==TL57::BusyPolicy::IGNORE &&
        value.coordinate==TL57::PathCoordinate::RELATIVE && r.settings.attempts==5 && hardware.writes==6);
    if (cli) {
        for (unsigned i=0;i<1000;++i) step();
        contains("\"busy_policy\":\"ignore\""); printOutput(print);
    }
}
// Stop and cancellation settle an in-flight step and keep the partial effect.
void interruptPath() {
    using Effect=TL57::SettingsEffect;
    // The in-flight step settles first: a stop during the last scalar leaves every field written, unverified.
    const Effect expected[]={Effect::NOT_WRITTEN,Effect::PARTIAL,Effect::PARTIAL,Effect::PARTIAL,Effect::WRITTEN,Effect::WRITTEN};
    for (unsigned phase=0;phase<=5;++phase) {
        auto v=moveInput(); uint32_t id=0;
        const auto c=pathSlot();
        assert(submitTl57Settings(v.target,c,pathFacts(v,c),id));
        for (unsigned i=0;i<phase;++i) pathReply(i,i+1);
        unsigned sent=1+phase;
        waitReadTx(sent);
        const uint32_t stop=submitAction(actionRequest(ActionKind::STOP,true));
        pathReply(phase,sent++);
        writeFrame(sent++,2,78,64); actionReply(hardware.tx);
        readReply(sent++,4,7,{0,0,0,0,0,0,0});
        const auto stopped=finishAction(stop);
        const auto prior=finishSettings(id);
        assert(stopped.interruptedOperationId==id && stopped.action.outcome==ActionOutcome::OBSERVED);
        assert(prior.interruptingStopId==stop && prior.settings.outcome==ActionOutcome::CANCELLED &&
            TL57::settingsEffect(prior.settings)==expected[phase] && hardware.writes==sent);
    }
    // Local cancellation after the pair write: the in-flight scalar settles, nothing further is sent.
    auto v=moveInput(); uint32_t id=0;
    const auto c=pathSlot();
    assert(submitTl57Settings(v.target,c,pathFacts(v,c),id));
    pathReply(0,1); pathReply(1,2);
    waitReadTx(3);
    assert(cancelTl57Settings(id));
    pathReply(2,3);
    auto r=finishSettings(id);
    assert(r.settings.outcome==ActionOutcome::CANCELLED && TL57::settingsEffect(r.settings)==TL57::SettingsEffect::PARTIAL &&
        r.settings.fields[1].execution==ActionExecution::ACKNOWLEDGED &&
        r.settings.fields[2].execution==ActionExecution::NOT_TRANSMITTED && hardware.writes==4);
    // A lost scalar acknowledgement leaves that write unknown; nothing is replayed.
    v=moveInput();
    assert(submitTl57Settings(v.target,c,pathFacts(v,c),id));
    pathReply(0,1); pathReply(1,2);
    writeFrame(3,2,0xAC,300); // Drop the acknowledgement.
    r=finishSettings(id);
    assert(TL57::settingsEffect(r.settings)==TL57::SettingsEffect::UNKNOWN &&
        r.settings.fields[1].execution==ActionExecution::UNKNOWN && hardware.writes==4 && app->owner.needsRecovery());
}

}
int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--transcript") { consoleProbes(true); return 0; }
    if (argc == 2 && std::string(argv[1]) == "--read-transcript") { consoleReads(true); return 0; }
    if (argc == 2 && std::string(argv[1]) == "--action-transcript") { actionRoutes(true, true); return 0; }
    if (argc == 2 && std::string(argv[1]) == "--move-transcript") { moveRoute(true,true); closedMoveRoutes(true,true); return 0; }
    if (argc == 2 && std::string(argv[1]) == "--jog-transcript") { jogRoutes(true,true); return 0; }
    if (argc == 2 && std::string(argv[1]) == "--path-transcript") { pathRoutes(true,true); return 0; }
    for (auto duration : {120000u,240000u,450000u}) jogRoutes(false,false,duration);
    jogRoutes(true,false);
    interruptJog(false); interruptJog(true); lostJog(); jogStopWindow(); refusedJog();
    moveRoute(false,false); moveRoute(true,false);
    closedMoveRoutes(false,false); closedMoveRoutes(true,false);
    interruptMove();
    pathRoutes(false,false); pathRoutes(true,false);
    interruptPath();
    actionRoutes(false, false);
    actionRoutes(true, false);
    stopInterruption();
    uncertainActions();
    direct();
    directReads();
    mixedPressure();
    consoleProbes(false);
    consoleReads(false);
}
