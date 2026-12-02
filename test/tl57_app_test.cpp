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
        if (c.kind == ActionKind::CLEAR_POSITION) readReply(writes++, 4, 7, {1,0,0,0,0,100,0});
        writeFrame(writes++, 2, c.kind == ActionKind::STOP ? 78 : 79, c.word);
        actionReply(hardware.tx);
        const uint16_t status = c.kind == ActionKind::ENABLE ? 16 : 1;
        readReply(writes++, 4, 7, {status,0,0,0,0,0,0});
        auto result = finishAction(id);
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
    for (unsigned i=0;i<=8;++i) moveReply(i,i+1);
    auto r=finishMove(id);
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

}
int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--transcript") { consoleProbes(true); return 0; }
    if (argc == 2 && std::string(argv[1]) == "--read-transcript") { consoleReads(true); return 0; }
    if (argc == 2 && std::string(argv[1]) == "--action-transcript") { actionRoutes(true, true); return 0; }
    if (argc == 2 && std::string(argv[1]) == "--move-transcript") { moveRoute(true,true); closedMoveRoutes(true,true); return 0; }
    moveRoute(false,false); moveRoute(true,false);
    closedMoveRoutes(false,false); closedMoveRoutes(true,false);
    interruptMove();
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
