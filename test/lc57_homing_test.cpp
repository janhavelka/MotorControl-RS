// SPDX-License-Identifier: MIT
#include "fakes/esp32_uart/Lc57AppFixture.h"

namespace {
using Method = LC57::HomeMethod;
using Completion = LC57::HomeCompletion;

void ready(bool qualifiedStatus = false, bool indexVariant = false) {
    fresh();
    changeBaud(38400);
    writeResponseConfirmed = true;
    if (indexVariant) {
        command("@1 lc57 qualify 2 variant rc");
        contains("\"variant\":\"rc\"");
    }
    if (qualifiedStatus) {
        command("@2 lc57 qualify 2 status set");
        contains("\"status_word_qualified\":true");
    }
    command("@3 lc57 qualify 2 stationary set");
    contains("\"stationary_qualified\":true");
}

Probe::Lc57HomeCommand request(Method method, Completion completion) {
    Probe::Lc57HomeCommand value;
    assert(inspectLc57HomePrerequisites(target(2), value.facts));
    auto& p = value.home.parameters;
    p.method = method; p.positionBits = 0x12345;
    p.searchSpeedRpm = 100; p.returnSpeedRpm = 10;
    p.accelerationMs = p.decelerationMs = 100;
    value.home.completion = completion;
    if (completion == Completion::DETECTION) value.home.observationLimitUs = 120000;
    const auto* info = LC57::homeMethodInfo(method);
    assert(info);
    auto& facts = value.facts;
    facts.fixtureQualified = facts.settings.inputTriggerInhibited = true;
    if (info->originInput) {
        facts.originTerminal = LC57::InputTerminal::DI1;
        facts.settings.inputMask |= 1;
    }
    if (info->limit != LC57::InputFunction::UNKNOWN) {
        facts.limitTerminal = LC57::InputTerminal::DI2;
        facts.settings.inputMask |= 2;
    }
    facts.normallyOpenMask = facts.settings.inputMask & 1;
    facts.indexQualified = info->search == LC57::HomeSearch::INDEX;
    return value;
}

void methodAdmission() {
    ready(true, true);
    for (unsigned raw = 4; raw <= 19; ++raw) {
        const auto method = static_cast<Method>(raw);
        const auto* info = LC57::homeMethodInfo(method);
        const bool origin = raw < 8 || (raw >= 12 && raw <= 15);
        const bool limit = raw >= 8 && raw <= 15;
        assert(info && info->method == method && (info->direction == LC57::HomeDirection::POSITIVE) == (raw % 2 != 0));
        assert(info->originInput == origin && (info->search == LC57::HomeSearch::INDEX) == (raw >= 16));
        assert(info->limit == (limit ? (raw % 2 ? LC57::InputFunction::POSITIVE_LIMIT : LC57::InputFunction::NEGATIVE_LIMIT)
                                     : LC57::InputFunction::UNKNOWN));
        assert(info->postHomeTravel == ((raw & 2) != 0) && info->ownDiagram != info->postHomeTravel);
        auto demand = request(method, Completion::ACKNOWLEDGED);
        LC57::HomeContext admitted;
        assert(LC57::prepareHome(admitted, demand.home, demand.facts, 13, hardware.time, hardware.time + 100000));
        assert(admitted.settings.candidate[0] == raw && admitted.postHomeTravel == info->postHomeTravel);
        LC57::PreparedHome work;
        assert(LC57::nextHome(admitted, hardware.time, work) && work.reg == 0x0015 && work.count == 3);
        LC57::ActionResponse event;
        event.wire.transport.step = 1;
        assert(!LC57::advanceHome(admitted, event, hardware.time) && admitted.phase == LC57::HomePhase::POLICY);
        if (origin || limit) {
            auto missing = demand.facts;
            missing.settings.inputMask = missing.normallyOpenMask = 0;
            assert(!LC57::prepareHome(admitted, demand.home, missing, 14, hardware.time, hardware.time + 100000));
            assert(admitted.operationId == 13);
        }
        if (raw >= 16) {
            auto missing = demand.facts;
            missing.indexQualified = false;
            assert(!LC57::prepareHome(admitted, demand.home, missing, 14, hardware.time, hardware.time + 100000));
            missing = demand.facts;
            missing.settings.qualification.variant = LC57::Variant::OPEN_LOOP_R;
            assert(!LC57::prepareHome(admitted, demand.home, missing, 14, hardware.time, hardware.time + 100000));
        }
    }
    for (unsigned raw : {0, 3, 20, 255}) assert(!LC57::homeMethodInfo(static_cast<Method>(raw)));
}

void homingFrame() {
    LC57::HomeParameters p;
    p.method = Method::NEGATIVE_LIMIT_ORIGIN;
    p.searchSpeedRpm = 100; p.returnSpeedRpm = 10; p.accelerationMs = p.decelerationMs = 100;
    uint8_t bytes[LC57::HOME_REQUEST_BYTES] = {};
    constexpr uint8_t printed[] = {1, 0x10, 0x24, 0x0C, 0, 7, 14, 0, 12, 0, 0, 0, 0, 0, 100, 0, 10, 0, 100, 0, 100, 0x50, 0xF4};
    assert(LC57::buildHomingParameters(1, p, bytes, sizeof(bytes)) == sizeof(printed));
    assert(!std::memcmp(bytes, printed, sizeof(printed)));
    assert(!LC57::buildHomingParameters(1, p, bytes, sizeof(bytes) - 1) && !std::memcmp(bytes, printed, sizeof(printed)));
    p.positionBits = 0x7FFFFFFFu;
    assert(LC57::buildHomingParameters(1, p, bytes, sizeof(bytes)) == 23);
    assert(bytes[9] == 255 && bytes[10] == 255 && bytes[11] == 127 && bytes[12] == 255);
    p.positionBits = 0x80000000u;
    assert(!LC57::buildHomingParameters(1, p, bytes, sizeof(bytes)));
    p.positionBits = 1;
    p.returnSpeedRpm = 3001;
    assert(!LC57::buildHomingParameters(1, p, bytes, sizeof(bytes)));
    p.returnSpeedRpm = 10; p.searchSpeedRpm = 3001;
    assert(!LC57::buildHomingParameters(1, p, bytes, sizeof(bytes)));
    p.searchSpeedRpm = 100; p.accelerationMs = 0;
    assert(!LC57::buildHomingParameters(1, p, bytes, sizeof(bytes)));
    p.accelerationMs = 100; p.decelerationMs = 32768;
    assert(!LC57::buildHomingParameters(1, p, bytes, sizeof(bytes)));
}

void typedHomeRead() {
    ready();
    command("@4 lc57 read home 2");
    contains("accepted");
    const auto id = app->latestOperationId;
    readReply(0, 0x240C, 7, {14, 0x2345, 1, 100, 10, 100, 100});
    Probe::Lc57ReadResult result;
    for (unsigned i = 0; i < 60000 && !copyLc57ReadResult(id, result); ++i) step();
    LC57::HomingParametersObservation observed;
    assert(LC57::getHomingParameters(result.read, observed));
    LC57::HomeParameters decoded;
    assert(LC57::decodeHomingParameters(observed, decoded));
    assert(decoded.method == Method::NEGATIVE_LIMIT_ORIGIN_TRAVEL && decoded.positionBits == 0x12345);
    observed.rawMethod = 0x1004;
    assert(!LC57::decodeHomingParameters(observed, decoded) && decoded.positionBits == 0x12345);
    observed.rawMethod = 4; observed.position.high = 0x8000;
    assert(!LC57::decodeHomingParameters(observed, decoded));
}

unsigned preflight(Method method, bool qualifiedStatus, uint16_t timeout = 1000, uint16_t loop = 1,
                   bool correctAssignments = true) {
    unsigned before = 0;
    readReply(before++, 0x0015, 3, {loop, timeout, 1});
    readReply(before++, 0x0300, 1, {0x4083});
    if (qualifiedStatus) readReply(before++, 0x2401, 1, {9});
    const auto& info = *LC57::homeMethodInfo(method);
    const uint16_t origin = info.originInput && correctAssignments ? 39 : 0;
    const uint16_t limit = static_cast<uint16_t>(info.limit);
    readReply(before++, 0x001F, 10, {info.originInput ? uint16_t(1) : uint16_t(0), 0, 0, origin, 0, limit, 0, 0, 0, 0});
    if (correctAssignments) readReply(before++, 0x030B, 1, {0});
    return before;
}

unsigned stageBeforeWrite(unsigned before, Method method) {
    readReply(before++, 0x240C, 7, {4, 0, 0, 50, 5, 50, 50});
    waitReadTx(before++);
    assert(hardware.tx == frame({2, 0x10, 0x24, 0x0C, 0, 7, 14,
         0, static_cast<uint8_t>(method), 0x23, 0x45, 0, 1, 0, 100, 0, 10, 0, 100, 0, 100}));
    return before;
}

unsigned staging(unsigned before, Method method) {
    before = stageBeforeWrite(before, method);
    actionReply(frame({2, 0x10, 0x24, 0x0C, 0, 7}));
    readReply(before++, 0x240C, 7, {static_cast<uint16_t>(method), 0x2345, 1, 100, 10, 100, 100});
    return before;
}

uint32_t submit(const Probe::Lc57HomeCommand& demand) {
    uint32_t id = 0;
    assert(submitLc57Home(target(2), demand, id) && id);
    return id;
}

Probe::Lc57HomeResult finish(uint32_t id) {
    Probe::Lc57HomeResult result;
    for (unsigned i = 0; i < 300000; ++i) {
        if (copyLc57HomeResult(id, result)) return result;
        step();
    }
    assert(false && "LC57BK home did not settle");
    return result;
}

void homeParity() {
    for (bool travel : {false, true}) {
        const auto method = travel ? Method::NEGATIVE_ORIGIN_TRAVEL : Method::NEGATIVE_ORIGIN;
        ready(true);
        const auto selected = target(2);
        uint32_t id = 0;
        if (travel) {
            command("@4 lc57 home detect 6 74565 100 10 100 100 120 fixture-qualified triggers-inhibited 1 0 1 origin DI1 2");
            contains("accepted");
            id = app->latestOperationId;
        } else id = submit(request(method, Completion::DETECTION));
        assert(!cancelLc57Probe(id));
        auto before = preflight(method, true, 80);
        before = staging(before, method);
        writeFrame(before++, 2, 0x2402, 0x20);
        for (unsigned i = 0; i < 1000 && target(2).coordinateGeneration == selected.coordinateGeneration; ++i) step();
        assert(target(2).coordinateGeneration == selected.coordinateGeneration + 1);
        actionReply(hardware.tx);
        readReply(before++, 0x2401, 1, {9}); // Stale high.
        readReply(before++, 0x2401, 1, {1}); // Fresh low.
        Probe::Lc57HomeResult pending;
        assert(!copyLc57HomeResult(id, pending));
        readReply(before++, 0x2401, 1, {9});
        const auto result = finish(id);
        Probe::Lc57ProbeResult probe;
        probe.observation.operationId = 777;
        assert(!copyLc57ProbeResult(id, probe) && probe.observation.operationId == 777);
        assert(!acknowledgeLc57ProbeDelivery(id));
        const auto& home = result.home;
        assert(home.outcome == ActionOutcome::OBSERVED && home.detected && home.lowObserved && home.polls == 3);
        assert(home.observationDeadlineUs - home.triggerEvidence.latestUs == 80000);
        assert(home.settings.verified && home.rawTimeoutMs == 80 && home.rawPowerOnHome == 1 && home.rawFaultMask == 0x4083);
        assert(result.coordinateInvalidated && result.coordinateGenerationAfter == selected.coordinateGeneration + 1);
        assert(result.configurationGenerationAfter == selected.configurationGeneration + 1);
        assert(result.stopRequired == travel && home.postHomeTravel == travel && hardware.writes == before);
        // Deliver the unsolicited terminal line before capturing the result query.
        for (unsigned i = 0; i < 500 && (app->outputCount || app->console.outputPending()); ++i) step();
        assert(!app->outputCount && !app->console.outputPending());
        command("@5 result " + std::to_string(id));
        contains("\"detected\":true"); contains("\"reference_established\":false");
        contains("\"travel_completion_observed\":false");
        if (!travel) { assert(acknowledgeLc57HomeDelivery(id) && releaseOperation(id)); }
        else {
            if (std::getenv("MOTORCONTROLRS_LC57_STAGE08_OUTPUT")) std::fputs(Serial.output.c_str(), stdout);
            assert(!releaseOperation(id));
            Probe::Lc57ActionCommand emergency;
            emergency.stop.behavior = StopBehavior::PROFILE_EMERGENCY;
            uint32_t stop = 0;
            assert(submitLc57Action(target(2), emergency, stop) && stop);
            writeFrame(before, 2, 0x2402, 0x40);
            actionReply(hardware.tx);
            Probe::Lc57ActionResult stopped;
            for (unsigned i = 0; i < 60000 && !copyLc57ActionResult(stop, stopped); ++i) step();
            assert(stopped.action.execution == ActionExecution::ACKNOWLEDGED);
            assert(finish(id).settledStopId == stop && !finish(id).stopRequired);
        }
    }

    ready();
    auto demand = request(Method::NEGATIVE_ORIGIN, Completion::DETECTION);
    uint32_t id = 0;
    assert(!submitLc57Home(target(2), demand, id) && !id && !hardware.writes);
    demand.home.completion = Completion::STAGE_ONLY; demand.home.observationLimitUs = 0;
    id = submit(demand);
    const auto before = staging(preflight(Method::NEGATIVE_ORIGIN, false), Method::NEGATIVE_ORIGIN);
    const auto result = finish(id);
    assert(result.home.state == ActionState::SUCCEEDED && result.home.settings.verified);
    assert(!result.coordinateInvalidated && !result.stopRequired && hardware.writes == before);

    ready();
    command("@4 lc57 home stage 4 74565 100 10 100 100 fixture-qualified triggers-inhibited 1 0 1 origin DI1 2");
    contains("accepted");
    id = app->latestOperationId;
    assert(staging(preflight(Method::NEGATIVE_ORIGIN, false), Method::NEGATIVE_ORIGIN) == before);
    const auto staged = finish(id);
    assert(staged.home.settings.verified && staged.home.execution == ActionExecution::NOT_TRANSMITTED);
    assert(staged.home.outcome == ActionOutcome::OBSERVED && !staged.coordinateInvalidated && hardware.writes == before);

    ready();
    command("@4 lc57 home ack 4 74565 100 10 100 100 fixture-qualified triggers-inhibited 1 0 1 origin DI1 2");
    contains("accepted");
    id = app->latestOperationId;
    assert(staging(preflight(Method::NEGATIVE_ORIGIN, false), Method::NEGATIVE_ORIGIN) == before);
    writeFrame(before, 2, 0x2402, 0x20);
    actionReply(hardware.tx);
    const auto acknowledged = finish(id);
    assert(acknowledged.home.outcome == ActionOutcome::ACKNOWLEDGED && acknowledged.home.execution == ActionExecution::ACKNOWLEDGED);
    assert(!acknowledged.home.detected && acknowledged.stopRequired && acknowledged.coordinateInvalidated);
    assert(hardware.writes == before + 1);
}

void partialAndTimeout() {
    const auto method = Method::NEGATIVE_ORIGIN;
    ready(true);
    auto id = submit(request(method, Completion::DETECTION));
    auto before = stageBeforeWrite(preflight(method, true), method);
    const auto partial = finish(id);
    assert(partial.home.settings.previousKnown && !partial.home.settings.readbackKnown);
    assert(partial.home.settings.writeEvidence.execution == ActionExecution::UNKNOWN);
    assert(partial.home.execution == ActionExecution::NOT_TRANSMITTED && partial.coordinateInvalidated && !partial.stopRequired);
    assert(hardware.writes == before);

    ready(true);
    auto demand = request(method, Completion::DETECTION);
    demand.home.observationLimitUs = 55000;
    id = submit(demand);
    before = staging(preflight(method, true), method);
    writeFrame(before++, 2, 0x2402, 0x20);
    actionReply(hardware.tx);
    readReply(before++, 0x2401, 1, {9});
    auto* record = lc57Record(*app, id);
    for (unsigned i = 0; i < 1500 && !record->home->home.polls; ++i) step();
    auto& home = record->home->home;
    assert(home.polls == 1 && !home.lowObserved && home.observationDeadlineUs - home.triggerEvidence.latestUs == 55000);
    advanceHardware(home.observationDeadlineUs);
    serviceApplication();
    const auto timeout = finish(id);
    assert(timeout.home.outcome == ActionOutcome::DEADLINE && timeout.home.execution == ActionExecution::ACKNOWLEDGED);
    assert(timeout.stopRequired && timeout.coordinateInvalidated && !timeout.home.detected && hardware.writes == before);

    ready();
    id = submit(request(method, Completion::ACKNOWLEDGED));
    before = staging(preflight(method, false), method);
    writeFrame(before++, 2, 0x2402, 0x20);
    const auto lost = finish(id);
    assert(lost.home.execution == ActionExecution::UNKNOWN && lost.stopRequired && lost.coordinateInvalidated);
    assert(hardware.writes == before);
}

void observationBudget() {
    ready(true, true);
    const auto method = Method::POSITIVE_INDEX;
    auto demand = request(method, Completion::DETECTION);
    demand.home.observationLimitUs = 3500000;
    demand.home.pollIntervalUs = 1000;
    const auto id = submit(demand);
    auto before = staging(preflight(method, true, 3000), method);
    writeFrame(before++, 2, 0x2402, 0x20);
    const uint64_t triggerUs = hardware.writeStarted;
    actionReply(hardware.tx);
    readReply(before++, 0x2401, 1, {9});
    const uint64_t firstUs = hardware.writeStarted;
    readReply(before++, 0x2401, 1, {9});
    const uint64_t secondUs = hardware.writeStarted;
    for (unsigned i = 2; i < 80; ++i) readReply(before++, 0x2401, 1, {9});
    readReply(before++, 0x2401, 1, {1});
    readReply(before++, 0x2401, 1, {9});
    const auto result = finish(id);
    assert(result.home.detected && result.home.polls == 82 && !result.stopRequired);
    assert(result.home.observationDeadlineUs - result.home.triggerEvidence.latestUs == 3000000);
    assert(result.home.pollIntervalUs > demand.home.pollIntervalUs && hardware.writes == before);
    // The first poll waits the requested interval; later polls use the spread interval.
    // Reply latency is similar for both gaps, so only the first wait is shorter.
    assert(firstUs - triggerUs + result.home.pollIntervalUs / 2 < secondUs - firstUs);
}

void fixtureAndStop() {
    ready(false, true);
    const auto indexMethod = Method::POSITIVE_INDEX;
    auto id = submit(request(indexMethod, Completion::ACKNOWLEDGED));
    readReply(0, 0x0015, 3, {0, 1000, 0});
    readReply(1, 0x0300, 1, {0x4083});
    assert(finish(id).home.execution == ActionExecution::NOT_TRANSMITTED && hardware.writes == 2);

    ready();
    const auto method = Method::NEGATIVE_LIMIT_ORIGIN;
    id = submit(request(method, Completion::ACKNOWLEDGED));
    auto before = preflight(method, false, 1000, 1, false);
    assert(finish(id).home.outcome == ActionOutcome::REPLY_ERROR && hardware.writes == before);

    ready();
    const auto selected = target(2);
    id = submit(request(method, Completion::ACKNOWLEDGED));
    before = staging(preflight(method, false), method);
    writeFrame(before++, 2, 0x2402, 0x20);
    Probe::Lc57ActionCommand emergency;
    emergency.stop.behavior = StopBehavior::PROFILE_EMERGENCY;
    uint32_t stop = 0;
    assert(submitLc57Action(target(2), emergency, stop) && stop);
    actionReply(hardware.tx);
    writeFrame(before++, 2, 0x2402, 0x40);
    actionReply(hardware.tx);
    assert(finish(id).home.outcome == ActionOutcome::CANCELLED);
    Probe::Lc57ActionResult stopped;
    for (unsigned i = 0; i < 60000 && !copyLc57ActionResult(stop, stopped); ++i) step();
    assert(stopped.action.execution == ActionExecution::ACKNOWLEDGED && stopped.interruptedOperationId == id);
    const auto home = finish(id);
    assert(!home.stopRequired && home.home.execution == ActionExecution::ACKNOWLEDGED);
    assert(home.settledStopId == stop && home.coordinateGenerationAfter == selected.coordinateGeneration + 1);
    assert(hardware.writes == before);
}

void positionZeroIsSeparate() {
    ready();
    const auto selected = target(2);
    command("@4 lc57 position zero 2");
    contains("accepted");
    const auto id = app->latestOperationId;
    writeFrame(0, 2, 0x2402, 0x21);
    actionReply(hardware.tx);
    Probe::Lc57ActionResult result;
    for (unsigned i = 0; i < 60000 && !copyLc57ActionResult(id, result); ++i) step();
    assert(result.action.coordinateMayHaveChanged && result.action.completion == ActionCompletion::NOT_OBSERVED);
    assert(target(2).coordinateGeneration == selected.coordinateGeneration + 1 && hardware.writes == 1);
    command("@5 lc57 position zero 2");
    contains("invalid"); // Prior stationary declaration was invalidated.
    assert(hardware.writes == 1);
}
} // namespace

int main() {
    methodAdmission();
    homingFrame();
    typedHomeRead();
    homeParity();
    partialAndTimeout();
    observationBudget();
    fixtureAndStop();
    positionZeroIsSeparate();
}
