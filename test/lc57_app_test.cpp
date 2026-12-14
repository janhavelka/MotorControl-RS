// SPDX-License-Identifier: MIT
#include "fakes/esp32_uart/Lc57AppFixture.h"
namespace {
uint32_t submit(uint8_t address) {
    uint32_t id = 0;
    assert(submitLc57Probe(target(address), id) && id);
    return id;
}
void waitTx(unsigned previous) {
    for (unsigned i = 0; i < 1500 && hardware.writes == previous; ++i) step();
    assert(hardware.writes == previous + 1);
}
Probe::Lc57ProbeResult finish(uint32_t id) {
    Probe::Lc57ProbeResult result;
    for (unsigned i = 0; i < 60000; ++i) {
        if (copyLc57ProbeResult(id, result)) return result;
        step();
    }
    assert(false && "LC probe did not terminate");
    return result;
}
void reply(uint8_t address, const std::vector<uint8_t>& bytes) {
    assert(hardware.tx == frame({address, 3, 0, 0x10, 0, 1}));
    scheduleReply(std::max(hardware.time, hardware.writeStarted + 8 * uint64_t(hardware.txCharacterUs)) + 3500,
                  bytes, hardware.txCharacterUs);
}
void ackRelease(uint32_t id) {
    assert(!releaseOperation(id));
    assert(acknowledgeLc57ProbeDelivery(id));
    assert(releaseOperation(id));
    Probe::Lc57ProbeResult unchanged;
    unchanged.observation.operationId = 987;
    assert(!copyLc57ProbeResult(id, unchanged) && unchanged.observation.operationId == 987);
}

void bindingAndRetention() {
    fresh();
    Lc57ProbeTarget unavailable; unavailable.serialGeneration = 123;
    assert(!inspectLc57ProbeTarget(1, unavailable) && unavailable.serialGeneration == 123);
    command("@1 lc57 probe 2"); contains("unsupported"); assert(!hardware.writes);
    changeBaud(38400);
    auto active = target(2);
    uint32_t unchanged = 99;
    auto invalid = active;
    invalid.tuple.baud = 19200;
    assert(!submitLc57Probe(invalid, unchanged) && unchanged == 99);
    invalid = active;
    ++invalid.target.generation;
    assert(!submitLc57Probe(invalid, unchanged) && unchanged == 99);
    invalid = active;
    ++invalid.configurationGeneration;
    assert(!submitLc57Probe(invalid, unchanged) && unchanged == 99);
    invalid = active;
    ++invalid.serialGeneration;
    assert(!submitLc57Probe(invalid, unchanged) && unchanged == 99);
    Probe::DiscoveryCommand scan; scan.kind = Probe::DiscoveryCommandKind::BEGIN;
    scan.settings.profile = DriveProfile::UNKNOWN;
    Probe::DiscoveryView scanView;
    assert(discoveryCommand(app, &scan, scanView) == Probe::Action::UNSUPPORTED);
    assert(!app->discovery.owned && !hardware.writes);

    uint32_t first = submit(2), second = submit(3);
    assert(!submitLc57Probe(target(4), unchanged) && unchanged == 99);
    assert(!acknowledgeLc57ProbeDelivery(first) && !releaseOperation(first));
    assert(probe(app, 5, 2, unchanged) == Probe::Action::AXIS_CONFLICT);
    assert(startTypedRead(app, 0, 2, ESS::ReadKind::IDENTITY, unchanged, false) == Probe::Action::AXIS_CONFLICT);
    assert(cancelLc57Probe(second));
    assert(finish(second).observation.outcome == ProbeOutcome::CANCELLED);
    waitTx(0);
    assert(cancelLc57Probe(first)); // TX completed or in flight; keep the actual response.
    reply(2, frame({2, 3, 2, 0x07, 0xD0}));
    auto good = finish(first);
    assert(good.observation.outcome == ProbeOutcome::RESPONDER && good.observation.rawSubdivisionKnown);
    assert(good.observation.rawSubdivision == 2000 && good.observation.confidence == ProbeConfidence::RESPONDER_ONLY);
    assert(good.observation.execution == ActionExecution::ACKNOWLEDGED);
    assert(good.cancellation == Rtu::Cancellation::REQUEST && !good.stale);
    Probe::Snapshot status;
    snapshot(app, status);
    assert(status.lc57ProbeKnown && status.lc57ProbeResponsive && status.lc57ProbeAddress == 2);
    assert(status.lc57ProbeOperationId == first && !status.modelKnown && !status.probeKnown);
    assert(hardware.writes == 1 && !app->modelKnown && !app->identity.operationId);
    ackRelease(first); ackRelease(second);
    changeBaud(19200);
    assert(!submitLc57Probe(active, unchanged) && unchanged == 99);
    snapshot(app, status); assert(!status.lc57ProbeKnown);
}

void consoleParity() {
    for (uint8_t code : {4, 5, 255}) {
        fresh(); changeBaud(38400);
        const uint32_t ordinary = submit(2);
        waitTx(0);
        reply(2, frame({2, 0x83, code}));
        const auto expected = finish(ordinary);
        assert(expected.observation.status.code == Err::EXCEPTION && expected.observation.status.detail == code);
        assert(expected.observation.execution == (code == 4 ? ActionExecution::REJECTED : ActionExecution::UNKNOWN));
        ackRelease(ordinary);
        command("@41 lc57 probe 2"); contains("accepted");
        const uint32_t cli = app->latestOperationId;
        waitTx(1);
        reply(2, frame({2, 0x83, code}));
        const auto actual = finish(cli);
        assert(actual.observation.execution == expected.observation.execution);
        assert(actual.observation.status.detail == code && actual.observation.confidence == ProbeConfidence::RESPONDER_ONLY);
        for (unsigned i = 0; i < 200; ++i) step();
        contains("lichuan_lc57bk_rs485"); contains("lc57-probe");
        command("@42 result " + std::to_string(cli));
        contains("lichuan_lc57bk_rs485"); contains("\"detail\":" + std::to_string(code));
        contains(code == 4 ? "\"execution\":\"rejected\"" : "\"execution\":\"unknown\"");
        command("@43 release " + std::to_string(cli)); contains("done");
        Probe::Lc57ProbeResult released;
        assert(!copyLc57ProbeResult(cli, released) && hardware.writes == 2);
    }
}

void pressureAndRecovery() {
    fresh(); changeBaud(38400);
    uint32_t occupied = 0, id = 0;
    assert(probe(app, 1, 2, occupied) == Probe::Action::OK);
    assert(!submitLc57Probe(target(2), id) && !id);
    waitTx(0);
    const uint32_t lc = submit(3);
    for (uint8_t address = 4; address < 7; ++address)
        assert(probe(app, address, address, occupied) == Probe::Action::OK);
    assert(app->owner.pending() == ORDINARY_PENDING);
    uint32_t refused = 777;
    assert(!submitLc57Probe(target(7), refused) && refused == 777);
    StopPolicy policy; policy.behavior = StopBehavior::DIRECT;
    assert(!submitStop(3, policy, refused) && refused == 777);
    assert(submitStop(1, policy, id) && id);
    assert(app->owner.pending() == ORDINARY_PENDING + 1);
    // Complete the active ESS read while both producer queues have work.
    // The reserved ESS stop must be the very next frame.
    assert(hardware.tx == frame({2, 3, 0, 0, 0, 1}));
    scheduleReply(hardware.writeStarted + 8 * uint64_t(hardware.txCharacterUs) + 3500,
                  frame({2, 3, 2, 0x4E, 0xEA}), hardware.txCharacterUs);
    waitTx(1);
    assert(hardware.tx == frame({1, 6, 0, 0x27, 2, 0}));
    assert(cancelLc57Probe(lc));
    assert(finish(lc).observation.execution == ActionExecution::NOT_TRANSMITTED);
    ackRelease(lc);

    fresh(); changeBaud(38400);
    const auto obsolete = target(2);
    const uint32_t timed = submit(2);
    waitTx(0);
    auto expired = finish(timed);
    assert(expired.reason == Rtu::Reason::NO_RESPONSE && expired.observation.outcome == ProbeOutcome::NO_RESPONSE);
    assert(expired.observation.execution == ActionExecution::UNKNOWN && app->owner.needsRecovery());
    ackRelease(timed);
    command("@51 recover"); contains("accepted");
    for (unsigned i = 0; i < 250000 && app->owner.recovering(); ++i) step();
    assert(!app->owner.recovering() && !app->owner.needsRecovery() && hardware.writes == 1);
    assert(!submitLc57Probe(obsolete, refused) && refused == 777);
    const uint32_t malformed = submit(2);
    waitTx(1);
    auto corrupt = frame({2, 3, 2, 0, 12}); corrupt.back() ^= 1;
    reply(2, corrupt);
    assert(finish(malformed).observation.outcome == ProbeOutcome::MALFORMED);
    ackRelease(malformed);
    assert(app->owner.needsRecovery() && hardware.writes == 2);
}

void mixedOutputAndReuse() {
    fresh(); changeBaud(38400);
    command("@60 debug decoded");
    command("@61 probe 1"); contains("accepted");
    const unsigned essId = app->latestOperationId;
    command("@62 lc57 probe 2"); contains("accepted");
    const unsigned lcId = app->latestOperationId;
    Serial.writeCapacity = 0;
    assert(hardware.tx == frame({1, 3, 0, 0, 0, 1}));
    scheduleReply(std::max(hardware.time, hardware.writeStarted + 8 * uint64_t(hardware.txCharacterUs)) + 3500,
                  frame({1, 3, 2, 0x4E, 0xEA}), hardware.txCharacterUs);
    waitTx(1);
    reply(2, frame({2, 3, 2, 0x07, 0xD0}));
    auto observed = finish(lcId);
    assert(observed.observation.rawSubdivision == 2000 && !observed.stale && hardware.writes == 2);
    Serial.writeCapacity = 4096;
    for (unsigned i = 0; i < 1000; ++i) step();
    contains("\"type\":\"lc57_probe\",\"profile\":\"lichuan_lc57bk_rs485\",\"id\":62");
    command("@63 result " + std::to_string(essId)); contains("\"profile\":\"ess_rs\"");
    command("@64 result " + std::to_string(lcId)); contains("\"raw_subdivision\":2000");
    command("@65 release " + std::to_string(lcId)); contains("done");
    assert(app->modelKnown && app->lc57Cache.operationId == lcId && hardware.writes == 2);
    fresh(); changeBaud(38400);
    for (unsigned i = 0; i < 3; ++i) {
        command("lc57 probe 2");
        const auto id = app->latestOperationId;
        if (hardware.writes == i) waitTx(i);
        reply(2, frame({2, 3, 2, 0, 10}));
        assert(finish(id).observation.outcome == ProbeOutcome::RESPONDER);
        for (unsigned j = 0; j < 1000; ++j) step();
    }
    assert(hardware.writes == 3);
}

void mixedProducerScheduling() {
    fresh(); changeBaud(38400);
    uint32_t first = 0, ess4 = 0, ess5 = 0;
    assert(probe(app, 1, 1, first) == Probe::Action::OK);
    waitTx(0);
    assert(probe(app, 4, 4, ess4) == Probe::Action::OK);
    assert(probe(app, 5, 5, ess5) == Probe::Action::OK);
    const auto lc2 = submit(2), lc3 = submit(3);
    command("@67 profile list"); contains("\"bus_traffic\":false");
    assert(hardware.writes == 1 && app->owner.pending() == 4);
    Probe::HostSnapshot state;
    Probe::HostRequest changed; changed.tuple.baud = 19200;
    assert(host(app).hostSerial(app, &changed, state) == Probe::Action::BUSY);
    const uint8_t addresses[] = {1, 2, 4, 3, 5};
    for (unsigned i = 0; i < sizeof(addresses); ++i) {
        waitTx(i);
        const auto address = addresses[i];
        const bool lc = address == 2 || address == 3;
        assert(hardware.tx == frame({address, 3, 0, static_cast<uint8_t>(lc ? 0x10 : 0), 0, 1}));
        const auto* expected = app->owner.activeExpectation();
        assert(expected && expected->address == address && expected->profile == (lc ? DriveProfile::LICHUAN_LC57BK : DriveProfile::ESS_RS));
        actionReply(frame({address, 3, 2, 0, address}));
    }
    assert(finish(lc2).observation.rawSubdivision == 2 && finish(lc3).observation.rawSubdivision == 3);
    for (unsigned i = 0; i < 1000 && app->owner.active(); ++i) step();
    command("@68 profile list"); contains("\"bus_traffic\":false");
    command("@69 result " + std::to_string(ess5)); contains("\"profile\":\"ess_rs\"");
    command("@70 result " + std::to_string(lc3)); contains("\"raw_subdivision\":3");
    assert(hardware.writes == 5);
}
void staleDuringAdmissionAndFlight() {
    fresh(); changeBaud(19200);
    uint32_t queued = submit(2), recoveryId = 0;
    assert(recover(app, 31, recoveryId) == Probe::Action::OK);
    const auto cancelled = finish(queued);
    assert(cancelled.stale && !cancelled.observation.provenance.txAccepted && !hardware.writes);
    ackRelease(queued);

    fresh(); changeBaud(19200);
    const uint32_t sent = submit(2);
    waitTx(0);
    reply(2, frame({2, 3, 2, 0, 100}));
    const auto requestId = lc57Record(*app, sent)->requestId;
    // The owner retains this reply before the application harvests it.
    for (unsigned i = 0; i < 2000 && !app->owner.result(requestId); ++i) {
        advanceHardware(hardware.time + 10);
        app->owner.service(uart.sample());
    }
    assert(app->owner.result(requestId) && !lc57Record(*app, sent)->settled);
    assert(recover(app, 32, recoveryId) == Probe::Action::OK);
    const auto stale = finish(sent);
    assert(stale.stale && stale.observation.rawSubdivisionKnown && stale.observation.rawSubdivision == 100);
    assert(stale.observation.execution == ActionExecution::ACKNOWLEDGED && stale.observation.provenance.txAccepted == 8);
    Probe::Snapshot status;
    snapshot(app, status);
    assert(!status.lc57ProbeKnown && !status.probeKnown && hardware.writes == 1);
    ackRelease(sent);
}
void groupReservation() {
    fresh(); changeBaud(38400);
    app->group.declared = true; app->group.count = 1;
    auto& member = app->group.members[0];
    member.address = member.axis.target.id = member.axis.target.address = 2;
    member.axis.target.generation = app->bindingGeneration;
    member.axis.generation = 1;
    member.identity.target = member.configuration.target = member.axis.target;
    member.identity.operationId = member.configuration.operationId = 10;
    member.identity.rawActiveNode = 2; member.identity.rawModel = 0x4EEA; member.identity.rawVersion = 0x29;
    member.profile.bindingGeneration = app->bindingGeneration;
    member.profile.view.ok = member.profile.view.saved = true;
    member.profile.view.serialGeneration = app->serial.generation;
    member.profile.view.generation = member.axis.generation; member.profile.view.address = 2;
    member.profile.configuration = member.configuration.raw;
    app->knownTargets[0] |= 1U << 2;
    assert(memberCurrent(*app, member));
    const auto probe = submit(2);
    Probe::GroupReply refused;
    assert(startGroupRead(*app, 70, refused) == Probe::Action::AXIS_CONFLICT && refused.address == 2);
    uint32_t operation = 0;
    assert(startMemberRead(*app, member, ESS::ReadKind::IDENTITY, operation) == Probe::Action::AXIS_CONFLICT);
    assert(!app->group.read.result.operationId && !hardware.writes);
    assert(cancelLc57Probe(probe)); finish(probe); ackRelease(probe);
    assert(startGroupRead(*app, 71, refused) == Probe::Action::OK);
    assert(!submitLc57Probe(target(2), operation) && !operation);
}

uint32_t read(uint8_t address, LC57::ReadKind kind) {
    LC57::ReadRequest request; request.kind = kind;
    uint32_t id = 0;
    assert(submitLc57Read(target(address), request, id) && id);
    return id;
}
Probe::Lc57ReadResult finishRead(uint32_t id) {
    Probe::Lc57ReadResult result;
    for (unsigned i = 0; i < 60000; ++i) {
        if (copyLc57ReadResult(id, result)) return result;
        step();
    }
    assert(false && "LC57BK read did not terminate");
    return result;
}
void releaseRead(uint32_t id) {
    assert(!releaseOperation(id) && !acknowledgeLc57ProbeDelivery(id));
    assert(acknowledgeLc57ReadDelivery(id) && releaseOperation(id));
    Probe::Lc57ReadResult unchanged; unchanged.read.operationId = 987;
    assert(!copyLc57ReadResult(id, unchanged) && unchanged.read.operationId == 987);
}
void stateReplies(unsigned previous, uint16_t mode, uint16_t status) {
    readReply(previous++, 0x0015, 1, {mode});
    readReply(previous++, 0x030B, 1, {0x8002});
    readReply(previous++, 0x030D, 1, {0x4001});
    readReply(previous++, 0x0312, 4, {0xAAAA, 0xDDDD, 0xBBBB, 0xCCCC});
    readReply(previous++, 0x0317, 1, {0});
    readReply(previous++, 0x0319, 1, {0});
    readReply(previous++, 0x2401, 1, {status});
    readReply(previous, 0x2403, 1, {0xF123});
}
void configReplies(unsigned previous, uint16_t subdivision = 1000) {
    readReply(previous++, 0x0008, 1, {1});
    readReply(previous++, 0x0010, 8, {subdivision, 1, 2, 4096, 20, 1, 300, 1});
    readReply(previous++, 0x001E, 11, {0, 0x8004, 0, 1, 34, 2, 0, 3, 37, 4, 38});
    readReply(previous++, 0x0300, 1, {0x4083});
    readReply(previous, 0x2413, 2, {123, 456});
}

void typedReadConsoleParity() {
    fresh(); changeBaud(38400);
    const uint32_t native = read(2, LC57::ReadKind::CONFIG);
    Probe::Lc57ReadResult untouched; untouched.read.operationId = 999;
    assert(!copyLc57ReadResult(native, untouched) && untouched.read.operationId == 999);
    assert(!cancelLc57Probe(native) && !submitLc57Probe(target(2), untouched.read.operationId));
    configReplies(0);
    const auto expected = finishRead(native);
    LC57::ConfigObservation observed;
    assert(!expected.stale && LC57::getConfig(expected.read, observed));
    assert(observed.rawSubdivision == 1000 && observed.rawPowerOnHome == 1 && observed.rawFaultDetectionMask == 0x4083);
    assert(observed.inputs[0].function == LC57::InputFunction::STOP && observed.rawStopTime == 123);
    releaseRead(native);

    command("@81 lc57 read config 2"); contains("accepted");
    const auto cli = app->latestOperationId;
    command("@82 result " + std::to_string(cli)); contains("\"pending\":true"); contains("\"read_kind\":\"config\"");
    assert(Serial.output.find("raw_subdivision") == std::string::npos);
    configReplies(5);
    const auto actual = finishRead(cli);
    assert(actual.read.step == expected.read.step);
    for (uint8_t i = 0; i < actual.read.step; ++i) {
        const auto& a = actual.read.observations[i];
        const auto& e = expected.read.observations[i];
        assert(a.first == e.first && a.count == e.count && a.length == e.length &&
            !std::memcmp(a.raw, e.raw, a.length));
    }
    for (unsigned i = 0; i < 1200; ++i) step();
    contains("\"type\":\"lc57_read\""); contains("\"raw_subdivision\":1000"); contains("\"raw_fault_detection_mask\":16515");
    command("@83 result " + std::to_string(cli)); contains("\"raw_stop_time\":123"); contains("\"command\":\"result\"");
    if (std::getenv("MOTORCONTROLRS_LC57_READ_OUTPUT")) std::fputs(Serial.output.c_str(), stdout);
    command("@84 release " + std::to_string(cli)); contains("done"); contains("lichuan_lc57bk_rs485");
    assert(!copyLc57ReadResult(cli, untouched));

    command("@85 lc57 caps"); contains("\"identity\":false"); contains("\"scan\":true");
    contains("\"native_settings\":true"); contains("\"software_address_change\":true");
    contains("\"save\":true"); contains("\"factory_restore\":true"); contains("\"durability_verified\":false");
    command("@86 lc57 alarm help"); contains("led_table"); contains("0x0300");
    command("@87 lc57 scan 2"); contains("unsupported");
    command("@88 lc57 read identity 2"); contains("unsupported");
    command("@89 lc57 read alarm 2"); contains("unsupported");
    command("@90 lc57 read segment 8 2"); contains("invalid_segment");
    assert(hardware.writes == 10);
}

void typedProfileReadRoutes() {
    fresh(); changeBaud(38400);
    struct Route {
        LC57::ReadKind kind;
        const char* text;
        uint16_t first;
        uint8_t count, segment;
        std::initializer_list<uint16_t> words;
        const char* decoded;
    };
    const Route routes[] = {
        {LC57::ReadKind::SEGMENT, "segment 7", 0x2638, 7, 7, {0x8580, 3, 1, 150, 100, 110, 50}, "\"successor\":5"},
        {LC57::ReadKind::VELOCITY_PARAMETERS, "jog", 0x2409, 3, 0, {333, 100, 200}, "\"raw_speed\":333"},
        {LC57::ReadKind::HOMING_PARAMETERS, "home", 0x240C, 7, 0, {18, 123, 0, 100, 50, 222, 333}, "\"raw_method\":18"},
    };
    for (const auto& route : routes) {
        LC57::ReadRequest request; request.kind = route.kind; request.segment = route.segment;
        uint32_t ordinary = 0;
        assert(submitLc57Read(target(2), request, ordinary));
        readReply(hardware.writes, route.first, route.count, route.words);
        const auto expected = finishRead(ordinary);
        assert(expected.read.outcome == ReadOutcome::SUCCESS && !expected.stale);
        releaseRead(ordinary);
        const auto before = hardware.writes;
        command(std::string("@111 lc57 read ") + route.text + " 2"); contains("accepted");
        const auto cli = app->latestOperationId;
        readReply(before, route.first, route.count, route.words);
        const auto actual = finishRead(cli);
        const auto& a = actual.read.observations[0];
        const auto& e = expected.read.observations[0];
        assert(actual.read.outcome == ReadOutcome::SUCCESS && a.length == e.length &&
            !std::memcmp(a.raw, e.raw, a.length));
        for (unsigned i = 0; i < 1200; ++i) step();
        contains(route.decoded);
        if (std::getenv("MOTORCONTROLRS_LC57_READ_OUTPUT")) {
            command("@113 result " + std::to_string(cli));
            std::fputs(Serial.output.c_str(), stdout);
        }
        command("@112 release " + std::to_string(cli)); contains("done");
    }
    assert(hardware.writes == 6);
}

void typedReadQualifications() {
    fresh(); changeBaud(38400);
    LC57::ReadQualification facts; auto old = target(2);
    assert(inspectLc57Qualification(old, facts) && !facts.statusWordQualified && !facts.stationaryQualified);
    Probe::Lc57QualificationCommand change;
    change.variant = LC57::Variant::CLOSED_LOOP_RC;
    assert(setLc57Qualification(old, change, facts) && facts.variant == LC57::Variant::CLOSED_LOOP_RC);
    assert(!inspectLc57Qualification(old, facts));
    command("@91 lc57 qualify 2 status set"); contains("\"status_word_qualified\":true");
    command("@92 lc57 qualify 3"); contains("\"status_word_qualified\":false"); contains("\"variant\":\"undeclared\"");
    assert(!hardware.writes);
    const auto id = read(2, LC57::ReadKind::STATE);
    stateReplies(0, 1, 0x8029);
    LC57::StateObservation state;
    auto result = finishRead(id);
    assert(LC57::getState(result.read, state) && state.flags.decoded && state.flags.ready && state.flags.limit &&
           state.flags.homeCompleteBit && state.encoderFeedbackSelected && state.rawAlternateStatus == 0xF123);
    assert(inspectLc57Qualification(target(2), facts) && !facts.stationaryQualified);
    releaseRead(id);

    command("@93 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
    assert(inspectLc57Qualification(target(2), facts) &&
        LC57::stationaryEvidence(facts, facts.binding, uart.sample()));
    assert(LC57::buildWriteSingleRegister(2, 0x2403, 0, LC57::SingleWrite::SETTING, nullptr, 0) == 0);
    assert(LC57::validateWriteSingleRegisterRequest(2, 0x2403, 0, LC57::SingleWrite::SETTING).code == Err::UNSUPPORTED);

    // A checked change in loop mode invalidates both declarations and the read's current projection.
    command("@94 lc57 read state 2"); contains("accepted");
    const auto changed = app->latestOperationId;
    stateReplies(8, 0, 0x8029);
    result = finishRead(changed);
    assert(result.stale && LC57::getState(result.read, state) && !state.flags.decoded && !state.encoderFeedbackSelected);
    for (unsigned i = 0; i < 1200; ++i) step();
    contains("\"stale\":true"); assert(Serial.output.find("status_flags") == std::string::npos);
    assert(inspectLc57Qualification(target(2), facts) && !facts.statusWordQualified && !facts.stationaryQualified);
    command("@95 release " + std::to_string(changed)); contains("done");

    command("@96 lc57 qualify 2 status set"); contains("\"status_word_qualified\":true");
    const auto obsolete = target(2);
    const auto cancelled = read(2, LC57::ReadKind::STATE);
    command("@97 lc57 qualify 2 status clear"); contains("\"status_word_qualified\":false");
    result = finishRead(cancelled);
    assert(result.stale && result.read.outcome == ReadOutcome::CANCELLED);
    releaseRead(cancelled);
    assert(!inspectLc57Qualification(obsolete, facts) && hardware.writes == 16);
    command("@98 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
    changeBaud(19200); changeBaud(38400);
    assert(inspectLc57Qualification(target(2), facts) && !facts.statusWordQualified && !facts.stationaryQualified);

    // A write dispatched by the other profile invalidates only its endpoint.
    change.fact = Probe::Lc57Fact::STATUS_WORD; change.enabled = true;
    assert(setLc57Qualification(target(1), change, facts));
    assert(setLc57Qualification(target(2), change, facts));
    StopPolicy policy; policy.behavior = StopBehavior::DIRECT;
    uint32_t stop = 0;
    assert(submitStop(1, policy, stop) && stop);
    waitReadTx(16);
    assert(inspectLc57Qualification(target(1), facts) && !facts.statusWordQualified);
    assert(inspectLc57Qualification(target(2), facts) && facts.statusWordQualified);
}

void typedReadFailures() {
    fresh(); changeBaud(38400);
    const auto id = read(2, LC57::ReadKind::CONFIG);
    readReply(0, 0x0008, 1, {1});
    waitReadTx(1);
    assert(cancelLc57Read(id));
    auto response = frame({2, 3, 16, 0, 1, 0, 2, 0, 3, 0, 4, 0, 5, 0, 6, 0, 7, 0, 8});
    scheduleReply(std::max(hardware.time, hardware.writeStarted + 8 * uint64_t(hardware.txCharacterUs)) + 4000,
        response, hardware.txCharacterUs);
    auto result = finishRead(id);
    LC57::ConfigObservation incomplete;
    assert(result.read.outcome == ReadOutcome::CANCELLED && result.read.step == 1 &&
        result.read.observations[1].length == response.size() && !LC57::getConfig(result.read, incomplete));
    assert(hardware.writes == 2);
    releaseRead(id);

    fresh(); changeBaud(38400);
    const auto ambiguous = read(2, LC57::ReadKind::VELOCITY_PARAMETERS);
    waitReadTx(0);
    response = frame({2, 3, 6, 0, 1, 0, 2, 0, 3});
    auto two = response; two.insert(two.end(), response.begin(), response.end());
    scheduleReply(hardware.writeStarted + 8 * uint64_t(hardware.txCharacterUs) + 4000, two, hardware.txCharacterUs);
    result = finishRead(ambiguous);
    LC57::VelocityParametersObservation jog;
    assert(result.read.state == ReadState::FAILED && !LC57::getVelocityParameters(result.read, jog));
    assert(!result.read.step && hardware.writes == 1 && app->owner.needsRecovery());
    releaseRead(ambiguous);

    fresh(); changeBaud(38400);
    const auto timed = read(2, LC57::ReadKind::STATE);
    waitReadTx(0);
    result = finishRead(timed);
    assert(result.read.state == ReadState::FAILED && result.reason == Rtu::Reason::NO_RESPONSE && hardware.writes == 1);
    releaseRead(timed);
}

Probe::Lc57ActionCommand emergency() {
    Probe::Lc57ActionCommand request;
    request.stop.behavior = StopBehavior::PROFILE_EMERGENCY;
    return request;
}
Probe::Lc57ActionCommand resetAlarm(bool allow = false) {
    Probe::Lc57ActionCommand request;
    request.kind = ActionKind::CLEAR_ALARM; request.allowEnableChange = allow;
    return request;
}
uint32_t doAction(uint8_t address, const Probe::Lc57ActionCommand& request) {
    uint32_t id = 0;
    assert(submitLc57Action(target(address), request, id) && id);
    return id;
}
Probe::Lc57ActionResult finishAction(uint32_t id) {
    Probe::Lc57ActionResult result;
    for (unsigned i = 0; i < 60000; ++i) {
        if (copyLc57ActionResult(id, result)) return result;
        step();
    }
    assert(false && "LC57BK action did not terminate");
    return result;
}
void retireAction(uint32_t id) {
    assert(!releaseOperation(id) && acknowledgeLc57ActionDelivery(id) && releaseOperation(id));
    Probe::Lc57ActionResult unchanged;
    unchanged.action.operationId = 987;
    assert(!copyLc57ActionResult(id, unchanged) && unchanged.action.operationId == 987);
}
void mixedWriteExpiresEndpointFacts() {
    fresh(); changeBaud(38400);
    const auto original = target(1);
    const auto probe = submit(1);
    waitTx(0);
    reply(1, frame({1, 3, 2, 0, 100}));
    assert(finish(probe).observation.rawSubdivisionKnown);
    ackRelease(probe);
    Probe::Snapshot status;
    snapshot(app, status);
    assert(status.lc57SubdivisionKnown);
    StopPolicy policy;
    policy.behavior = StopBehavior::DIRECT;
    uint32_t stop = 0;
    assert(submitStop(1, policy, stop));
    waitReadTx(1);
    snapshot(app, status);
    assert(!status.lc57SubdivisionKnown);
    assert(target(1).configurationGeneration == original.configurationGeneration + 1);
    assert(target(2).configurationGeneration == 1);

    fresh(); changeBaud(38400); writeResponseConfirmed = true;
    const auto selected = app->axis.target.address;
    const auto generation = app->axis.generation;
    app->configuration.operationId = 23;
    const auto other = doAction(2, emergency());
    writeFrame(0, 2, 0x2402, 0x40); actionReply(hardware.tx);
    assert(finishAction(other).action.execution == ActionExecution::ACKNOWLEDGED);
    assert(app->axis.generation == generation && app->configuration.operationId == 23);
    const auto same = doAction(selected, emergency());
    writeFrame(1, selected, 0x2402, 0x40); actionReply(hardware.tx);
    assert(finishAction(same).action.execution == ActionExecution::ACKNOWLEDGED);
    assert(app->axis.generation == generation + 1 && !app->configuration.operationId);
}
void actionParity() {
    fresh(); changeBaud(38400); writeResponseConfirmed = true;
    const auto stop = doAction(2, emergency());
    writeFrame(0, 2, 0x2402, 0x40);
    actionReply(hardware.tx);
    const auto direct = finishAction(stop);
    assert(direct.action.outcome == ActionOutcome::ACKNOWLEDGED && direct.action.execution == ActionExecution::ACKNOWLEDGED);
    assert(direct.action.completion == ActionCompletion::NOT_OBSERVED);
    retireAction(stop);
    command("@131 lc57 stop emergency 2"); contains("accepted");
    const auto cli = app->latestOperationId;
    writeFrame(1, 2, 0x2402, 0x40);
    actionReply(hardware.tx);
    const auto result = finishAction(cli);
    assert(result.action.outcome == direct.action.outcome);
    assert(!std::memcmp(result.action.observations[0].raw, direct.action.observations[0].raw, 8));
    for (unsigned i = 0; i < 1200; ++i) step();
    contains("\"type\":\"lc57_action\""); contains("\"completion\":\"not_observed\"");
    command("@132 result " + std::to_string(cli)); contains("\"action_kind\":\"emergency_stop\"");
    command("@133 release " + std::to_string(cli)); contains("done");
    command("@134 lc57 stop normal 2"); contains("unsupported");
    command("@135 lc57 enable 2"); contains("unsupported");
    command("@136 lc57 release 2"); contains("unsupported");
    assert(hardware.writes == 2);

    for (uint8_t code : {4, 5, 255}) {
        const auto id = doAction(2, emergency());
        writeFrame(hardware.writes, 2, 0x2402, 0x40);
        actionReply(frame({2, 0x86, code}));
        const auto rejected = finishAction(id);
        assert(rejected.action.status.code == Err::EXCEPTION && rejected.action.status.detail == code);
        assert(rejected.action.execution == (code == 4 ? ActionExecution::REJECTED : ActionExecution::UNKNOWN));
        retireAction(id);
    }
    writeResponseConfirmed = false;
    const auto echoed = doAction(2, emergency());
    writeFrame(5, 2, 0x2402, 0x40);
    actionReply(hardware.tx);
    const auto ambiguous = finishAction(echoed);
    assert(ambiguous.action.outcome == ActionOutcome::UNCONFIRMED_RESPONSE &&
        ambiguous.action.execution == ActionExecution::UNKNOWN && hardware.writes == 6);
    retireAction(echoed);
}

void resetAndZeroRoutes() {
    fresh(); changeBaud(38400); writeResponseConfirmed = true;
    command("@141 lc57 alarm reset 2"); contains("accepted");
    auto cli = app->latestOperationId;
    readReply(0, 0x0008, 1, {0});
    readReply(1, 0x001E, 1, {1});
    assert(finishAction(cli).action.execution == ActionExecution::NOT_TRANSMITTED && hardware.writes == 2);
    for (unsigned i = 0; i < 1200; ++i) step();
    command("@142 release " + std::to_string(cli)); contains("done");
    command("@143 lc57 qualify 2 status set"); contains("\"status_word_qualified\":true");
    command("@144 lc57 alarm reset allow-enable-change 2"); contains("accepted");
    cli = app->latestOperationId;
    readReply(2, 0x0008, 1, {0}); readReply(3, 0x001E, 1, {1});
    writeFrame(4, 2, 0x0008, 0); actionReply(hardware.tx);
    writeFrame(5, 2, 0x0008, 1); actionReply(hardware.tx);
    readReply(6, 0x2401, 1, {0x8002});
    const auto reset = finishAction(cli);
    assert(reset.action.acknowledgedWrites == 2 && reset.action.postResetAlarmKnown && reset.action.postResetAlarm);
    assert(reset.action.outcome == ActionOutcome::ACKNOWLEDGED && hardware.writes == 7);
    for (unsigned i = 0; i < 1200; ++i) step();
    contains("\"post_reset_alarm\":true");
    command("@145 release " + std::to_string(cli)); contains("done");

    Probe::Lc57ActionCommand zero; zero.kind = ActionKind::CLEAR_POSITION;
    uint32_t unchanged = 999;
    assert(!submitLc57Action(target(2), zero, unchanged) && unchanged == 999);
    for (bool confirmed : {true, false}) {
        writeResponseConfirmed = confirmed;
        command("@146 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
        const auto prior = target(2);
        const unsigned before = hardware.writes;
        command("@147 lc57 position zero 2"); contains("accepted");
        cli = app->latestOperationId;
        writeFrame(before, 2, 0x2402, 0x21);
        actionReply(hardware.tx);
        const auto cleared = finishAction(cli);
        assert(cleared.action.execution == (confirmed ? ActionExecution::ACKNOWLEDGED : ActionExecution::UNKNOWN));
        assert(cleared.action.coordinateMayHaveChanged && cleared.coordinateGenerationAfter == prior.coordinateGeneration + 1);
        assert(target(2).coordinateGeneration == cleared.coordinateGenerationAfter && target(3).coordinateGeneration == 1);
        assert(!submitLc57Action(prior, zero, unchanged) && unchanged == 999);
        assert(!submitLc57Action(target(2), zero, unchanged));
        for (unsigned i = 0; i < 1200; ++i) step();
        command("@148 release " + std::to_string(cli)); contains("done");
    }
    assert(hardware.writes == 9);

    // Another invalidation exhausts the generation while a clear is in flight.
    // The settle saturates instead of wrapping back to generation 1.
    writeResponseConfirmed = true;
    app->lc57Coordinates[2] = UINT32_MAX - 1;
    command("@149 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
    command("@150 lc57 position zero 2"); contains("accepted");
    cli = app->latestOperationId;
    writeFrame(9, 2, 0x2402, 0x21);
    app->lc57Coordinates[2] = UINT32_MAX;
    actionReply(hardware.tx);
    const auto saturated = finishAction(cli);
    assert(saturated.action.execution == ActionExecution::ACKNOWLEDGED && saturated.action.coordinateMayHaveChanged);
    assert(saturated.coordinateGenerationAfter == UINT32_MAX && target(2).coordinateGeneration == UINT32_MAX);
    for (unsigned i = 0; i < 1200; ++i) step();
    command("@151 release " + std::to_string(cli)); contains("done");
    command("@152 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
    command("@153 lc57 position zero 2"); contains("ids_exhausted");
    assert(hardware.writes == 10);
}

void priorityActions() {
    fresh(); changeBaud(38400); writeResponseConfirmed = true;
    const auto resetA = doAction(2, resetAlarm());
    const auto resetB = doAction(3, resetAlarm());
    uint32_t ignored = 999;
    assert(!submitLc57Action(target(4), emergency(), ignored) && ignored == 999);
    const auto stopA = doAction(2, emergency());
    const auto stopB = doAction(3, emergency());
    assert(!submitLc57Action(target(2), emergency(), ignored));
    writeFrame(0, 2, 0x2402, 0x40); actionReply(hardware.tx);
    writeFrame(1, 3, 0x2402, 0x40); actionReply(hardware.tx);
    assert(finishAction(stopA).interruptedOperationId == resetA);
    assert(finishAction(stopB).interruptedOperationId == resetB);
    assert(finishAction(resetA).interruptingStopId == stopA && finishAction(resetB).interruptingStopId == stopB);
    assert(finishAction(resetA).action.execution == ActionExecution::NOT_TRANSMITTED && hardware.writes == 2);
    for (auto id : {resetA, resetB, stopA, stopB}) retireAction(id);

    for (unsigned mode = 0; mode < 3; ++mode) {
        fresh(); changeBaud(38400); writeResponseConfirmed = true;
        const auto reset = doAction(2, resetAlarm());
        readReply(0, 0x0008, 1, {1}); readReply(1, 0x001E, 1, {1});
        writeFrame(2, 2, 0x0008, 0);
        if (mode == 1) {
            actionReply(hardware.tx);
            for (unsigned i = 0; i < 4000 && lc57Record(*app, reset)->requestId.owner; ++i) step();
            assert(!lc57Record(*app, reset)->requestId.owner && lc57Record(*app, reset)->action.action.step == 3);
        }
        const auto priority = doAction(2, emergency());
        if (mode == 0) actionReply(hardware.tx);
        if (mode != 2) {
            writeFrame(3, 2, 0x2402, 0x40);
            actionReply(hardware.tx);
        }
        const auto original = finishAction(reset);
        const auto stopped = finishAction(priority);
        assert(original.action.outcome == ActionOutcome::CANCELLED && original.action.execution == ActionExecution::UNKNOWN);
        assert(original.action.acknowledgedWrites == (mode == 2 ? 0 : 1));
        assert(original.interruptingStopId == priority && stopped.interruptedOperationId == reset);
        assert(stopped.action.completion == ActionCompletion::NOT_OBSERVED);
        assert(stopped.action.execution == (mode == 2 ? ActionExecution::NOT_TRANSMITTED : ActionExecution::ACKNOWLEDGED));
        assert(hardware.writes == (mode == 2 ? 3 : 4));
        retireAction(reset); retireAction(priority);
    }

    fresh(); changeBaud(38400); writeResponseConfirmed = true;
    Serial.writeCapacity = 0;
    for (unsigned id = 200; id < 210; ++id) command("@" + std::to_string(id) + " status");
    assert(app->console.outputPending());
    command("@210 lc57 stop emergency 2");
    const auto blockedStop = app->latestOperationId;
    writeFrame(0, 2, 0x2402, 0x40); actionReply(hardware.tx);
    assert(finishAction(blockedStop).action.execution == ActionExecution::ACKNOWLEDGED);
    Serial.writeCapacity = 4096;
    for (unsigned i = 0; i < 3000; ++i) step();
    contains("\"id\":210,\"command\":\"lc57-action\"");
    contains("\"type\":\"lc57_action\",\"profile\":\"lichuan_lc57bk_rs485\"");
    command("@211 release " + std::to_string(blockedStop)); contains("done");
}

Probe::Lc57PositionCommand positionCommand() {
    Probe::Lc57PositionCommand request;
    request.position.segment.segment = 7;
    request.position.segment.mode = 0x80;
    request.position.segment.targetBits = 0x00012345;
    request.position.segment.speedRpm = 60;
    request.position.segment.accelerationMs = 100;
    request.position.segment.decelerationMs = 200;
    request.position.ramp = MoveRamp::VERIFIED_CONFIGURED;
    request.facts.inputTriggerInhibited = true;
    request.facts.limits.maximumRpm = 120;
    request.facts.limits.minimumRampMs = 50;
    return request;
}

uint32_t doPosition(Probe::Lc57PositionCommand request, uint8_t address = 2) {
    const auto selected = target(address);
    LC57::MovePrerequisites current;
    assert(inspectLc57PositionPrerequisites(selected, current));
    request.facts.binding = current.binding;
    uint32_t id = 0;
    assert(submitLc57Position(selected, request, id) && id);
    return id;
}

Probe::Lc57PositionResult finishPosition(uint32_t id) {
    Probe::Lc57PositionResult result;
    for (unsigned i = 0; i < 60000; ++i) {
        if (copyLc57PositionResult(id, result)) return result;
        step();
    }
    assert(false && "LC57BK position did not terminate");
    return result;
}

void retirePosition(uint32_t id) {
    assert(!releaseOperation(id) && acknowledgeLc57PositionDelivery(id) && releaseOperation(id));
    Probe::Lc57PositionResult unchanged;
    unchanged.move.operationId = 987;
    assert(!copyLc57PositionResult(id, unchanged) && unchanged.move.operationId == 987);
}

void positionPreflight(unsigned previous, bool qualified = false) {
    readReply(previous++, 0x0010, 1, {1000});
    readReply(previous++, 0x001F, 10, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    readReply(previous++, 0x030B, 1, {0});
    if (qualified) readReply(previous, 0x2401, 1, {5});
}

void positionStage(unsigned previous, uint16_t mode = 0x80, uint16_t low = 0x2345, uint16_t high = 1) {
    waitReadTx(previous);
    assert(hardware.tx == frame({2, 16, 0x26, 0x38, 0, 6, 12,
        static_cast<uint8_t>(mode >> 8), static_cast<uint8_t>(mode),
        static_cast<uint8_t>(low >> 8), static_cast<uint8_t>(low), static_cast<uint8_t>(high >> 8),
        static_cast<uint8_t>(high), 0, 60, 0, 100, 0, 200}));
    actionReply(frame({2, 16, 0x26, 0x38, 0, 6}));
    readReply(previous + 1, 0x2638, 7, {mode, low, high, 60, 100, 200, 54321});
    writeFrame(previous + 2, 2, 0x2402, 0);
    actionReply(hardware.tx);
}

void nativePositionParity() {
    fresh(); changeBaud(38400); writeResponseConfirmed = true;
    auto request = positionCommand();
    auto selected = target(2);
    LC57::MovePrerequisites current;
    assert(inspectLc57PositionPrerequisites(selected, current));
    assert(!current.qualification.stationaryQualified);
    request.facts.binding = current.binding;
    uint32_t untouched = 777;
    assert(!submitLc57Position(selected, request, untouched) && untouched == 777 && !hardware.writes);
    command("@301 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
    selected = target(2);
    assert(inspectLc57PositionPrerequisites(selected, current));
    request.facts.binding = current.binding;
    auto stale = request;
    ++stale.facts.binding.coordinateGeneration;
    assert(!submitLc57Position(selected, stale, untouched) && untouched == 777 && !hardware.writes);
    writeResponseConfirmed = false;
    const auto ambiguous = submitLc57Position(selected, request, untouched);
    assert(!ambiguous && ambiguous.detail == static_cast<int32_t>(MoveError::UNCONFIRMED_RESPONSE) &&
           untouched == 777 && !hardware.writes);
    command("@323 lc57 position native 7 rel 74565 60 100 200 120 50 ack triggers-inhibited 2");
    contains("timing_unqualified"); assert(!hardware.writes);
    writeResponseConfirmed = true;
    command("@302 lc57 position native 7 rel 74565 60 100 200 120 50 observe triggers-inhibited 2");
    contains("\"ok\":false");
    command("@303 lc57 position native 8 rel 74565 60 100 200 120 50 ack triggers-inhibited 2");
    contains("\"ok\":false");
    command("@304 lc57 position native 7 rel -1 60 100 200 120 50 ack triggers-inhibited 2");
    contains("\"ok\":false"); assert(!hardware.writes);
    command("@322 lc57 position n 2"); contains("unsupported"); assert(!hardware.writes);

    const auto direct = doPosition(request);
    assert(!submitLc57Probe(target(2), untouched) && untouched == 777);
    assert(probe(app, 1, 2, untouched) == Probe::Action::AXIS_CONFLICT);
    Probe::Lc57PositionResult pending;
    assert(!copyLc57PositionResult(direct, pending) && !acknowledgeLc57PositionDelivery(direct));
    positionPreflight(0);
    positionStage(3);
    writeFrame(6, 2, 0x2402, 0x17); actionReply(hardware.tx);
    const auto expected = finishPosition(direct);
    assert(expected.move.outcome == ActionOutcome::ACKNOWLEDGED);
    assert(expected.move.execution == ActionExecution::ACKNOWLEDGED &&
           expected.move.completion == LC57::PositionCompletion::UNOBSERVED);
    assert(expected.move.stageVerified && expected.move.delayKnown && expected.move.rawDelay == 54321);
    retirePosition(direct);

    command("@305 lc57 position native 7 rel 74565 60 100 200 120 50 ack triggers-inhibited 2");
    contains("\"ok\":false"); // Possible motion revoked the stationary declaration.
    command("@306 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
    command("@307 lc57 position native 7 rel 74565 60 100 200 120 50 ack triggers-inhibited 2");
    contains("accepted");
    const auto cli = app->latestOperationId;
    command("@308 result " + std::to_string(cli)); contains("\"pending\":true");
    positionPreflight(7);
    positionStage(10);
    writeFrame(13, 2, 0x2402, 0x17); actionReply(hardware.tx);
    const auto actual = finishPosition(cli);
    assert(actual.move.outcome == expected.move.outcome && actual.move.completion == expected.move.completion);
    assert(!std::memcmp(actual.move.words, expected.move.words, sizeof(actual.move.words)));
    for (unsigned i = 0; i < 1200; ++i) step();
    contains("\"type\":\"lc57_position\""); contains("\"completion\":\"unobserved\"");
    command("@309 result " + std::to_string(cli)); contains("\"execution\":\"acknowledged\"");
    command("@310 release " + std::to_string(cli)); contains("done");
    assert(hardware.writes == 14);
}

void positionPriorityStop() {
    for (unsigned scenario = 0; scenario < 3; ++scenario) {
        fresh(); changeBaud(38400); writeResponseConfirmed = true;
        command("@311 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
        auto request = positionCommand();
        if (scenario == 2) {
            command("@312 lc57 qualify 2 status set"); contains("\"status_word_qualified\":true");
            request.position.completion = LC57::MoveCompletion::NATIVE_COMPLETE;
            request.options.pollIntervalUs = 50000;
        }
        const auto moveId = doPosition(request);
        unsigned writes = 0;
        if (scenario) {
            const bool observing = scenario == 2;
            positionPreflight(0, observing);
            const unsigned stage = observing ? 4 : 3;
            positionStage(stage);
            writeFrame(stage + 3, 2, 0x2402, 0x17);
            writes = stage + 4;
            if (observing) {
                actionReply(hardware.tx);
                const auto* record = lc57Record(*app, moveId);
                for (unsigned i = 0; i < 4000 && record->requestId.owner; ++i) step();
                assert(!record->requestId.owner && record->position->move.phase == LC57::MovePhase::POLL_STATUS);
                assert(hardware.writes == writes && record->position->move.eligibleUs > hardware.time);
            }
        }
        const auto stop = doAction(2, emergency());
        if (scenario == 1) actionReply(hardware.tx);
        writeFrame(writes, 2, 0x2402, 0x40); actionReply(hardware.tx);
        const auto interrupted = finishPosition(moveId);
        assert(interrupted.move.outcome == ActionOutcome::CANCELLED);
        assert(interrupted.move.execution == (scenario ? ActionExecution::ACKNOWLEDGED : ActionExecution::NOT_TRANSMITTED));
        assert(interrupted.move.completion == LC57::PositionCompletion::UNOBSERVED);
        const auto stopping = finishAction(stop);
        assert(interrupted.interruptingStopId == stop && stopping.interruptedOperationId == moveId);
        assert(stopping.action.execution == ActionExecution::ACKNOWLEDGED &&
               stopping.action.completion == ActionCompletion::NOT_OBSERVED);
        assert(hardware.writes == writes + 1);
        retirePosition(moveId);
        retireAction(stop);
    }

    fresh(); changeBaud(38400); writeResponseConfirmed = true;
    command("@323 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
    command("@324 lc57 qualify 3 stationary set"); contains("\"stationary_qualified\":true");
    const auto first = doPosition(positionCommand(), 2);
    const auto second = doPosition(positionCommand(), 3);
    uint32_t untouched = 777;
    assert(!submitLc57Action(target(4), emergency(), untouched) && untouched == 777 && !hardware.writes);
    const auto stopFirst = doAction(2, emergency());
    const auto stopSecond = doAction(3, emergency());
    writeFrame(0, 2, 0x2402, 0x40); actionReply(hardware.tx);
    writeFrame(1, 3, 0x2402, 0x40); actionReply(hardware.tx);
    assert(finishPosition(first).interruptingStopId == stopFirst &&
           finishPosition(second).interruptingStopId == stopSecond);
    assert(finishAction(stopFirst).interruptedOperationId == first &&
           finishAction(stopSecond).interruptedOperationId == second);
    assert(hardware.writes == 2);
    retirePosition(first); retirePosition(second);
    retireAction(stopFirst); retireAction(stopSecond);
}

void positionFailureRetention() {
    for (bool cancel : {false, true}) {
        fresh(); changeBaud(38400); writeResponseConfirmed = true;
        command("@320 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
        const auto moveId = doPosition(positionCommand());
        positionPreflight(0);
        positionStage(3);
        writeFrame(6, 2, 0x2402, 0x17);
        if (cancel) {
            command("@321 cancel " + std::to_string(moveId)); contains("done");
            actionReply(hardware.tx);
        }
        const auto result = finishPosition(moveId);
        assert(result.move.state == ActionState::FAILED);
        assert(result.move.setupExecution == ActionExecution::ACKNOWLEDGED &&
               result.move.clearExecution == ActionExecution::ACKNOWLEDGED);
        assert(result.move.execution == (cancel ? ActionExecution::ACKNOWLEDGED : ActionExecution::UNKNOWN));
        assert(result.move.outcome == (cancel ? ActionOutcome::CANCELLED : ActionOutcome::TRANSPORT_ERROR));
        assert(result.move.completion == LC57::PositionCompletion::UNOBSERVED && !result.interruptingStopId);
        assert(result.reason == (cancel ? Rtu::Reason::FRAME : Rtu::Reason::NO_RESPONSE));
        for (unsigned i = 0; i < 1200; ++i) step();
        assert(hardware.writes == 7); // No stop, restorative write or trigger replay.
        retirePosition(moveId);
    }
}

void commonPositionRoute() {
    fresh(); changeBaud(38400); writeResponseConfirmed = true;
    command("@314 lc57 qualify 2 variant rc"); contains("\"variant\":\"rc\"");
    command("@315 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
    command("@316 lc57 qualify 2 status set"); contains("\"status_word_qualified\":true");
    auto request = positionCommand();
    const auto binding = target(2);
    request.common = true;
    request.position.completion = LC57::MoveCompletion::TARGET_ARRIVAL;
    request.facts.nativeScaleQualified = request.facts.commandedPositionQualified = true;
    request.facts.expectedSubdivision = 1000;
    request.axis.target = binding.target;
    request.axis.generation = binding.coordinateGeneration;
    request.axis.units.commandStepsPerMotorTurn = UnitScale(1000, 1, ScaleSource::QUALIFIED);
    request.move.ramp = MoveRamp::VERIFIED_CONFIGURED;
    request.move.speedRpm = 60;
    request.move.position.frame = CoordinateFrame::MOTOR;
    request.move.position.unit = PositionUnit::TURNS;
    request.move.position.value = Rational(-1, 2);
    request.move.position.relative = false;
    request.move.position.configurationGeneration = request.axis.generation;
    request.axis.originKnown = true;
    request.axis.originNative = 1000;
    request.axis.originSource = ScaleSource::QUALIFIED;
    for (unsigned scenario = 0; scenario < 4; ++scenario) {
        const bool console = scenario != 0;
        const bool relative = scenario == 2;
        const bool encoder = scenario == 3;
        const unsigned before = hardware.writes;
        uint32_t id;
        if (console) {
            command("@317 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
            if (encoder) command("@4294967295 lc57 position common 7 abs 1000 counts motor 60 100 200 120 50 1000 1000 "
                "qualified triggers-inhibited encoder=2000 encoder-basis=motor encoder-source=4294967295 "
                "encoder-origin=0 encoder-polarity=1 endpoint=encoder:1 gear=1 inputs=15:0 2");
            else command(relative ?
                "@318 lc57 position common 7 cmd 100 steps native 60 100 200 120 50 1000 1000 qualified triggers-inhibited 2" :
                "@318 lc57 position common 7 abs -1/2 turn motor 60 100 200 120 50 1000 1000 qualified triggers-inhibited origin=1000 2");
            contains("accepted");
            id = app->latestOperationId;
        } else {
            id = doPosition(request);
        }
        positionPreflight(before, true);
        unsigned next = before + 4;
        if (encoder) readReply(next++, 0x0015, 1, {1});
        readReply(next++, 0x0312, 2, {400, 0});
        if (encoder) readReply(next++, 0x0314, 2, {800, 0});
        positionStage(next, relative ? 0x80 : 0, relative ? 100 : 500, 0);
        writeFrame(next + 3, 2, 0x2402, 0x17); actionReply(hardware.tx);
        if (encoder) readReply(next + 4, 0x0314, 2, {1001, 0}); // Within one native step of 500.
        else readReply(next + 4, 0x0312, 2, {500, 0});
        readReply(next + 5, 0x2401, 1, {5});
        const auto result = finishPosition(id);
        assert(result.move.prepared.effectiveNative == (relative ? 100 : 500) && result.move.prepared.exactArithmetic);
        assert(result.move.prepared.endpointNative == 500);
        assert(result.move.completion == LC57::PositionCompletion::QUALIFIED_ENDPOINT);
        assert(result.move.useEncoder == encoder);
        assert(!result.move.positionLowObserved && result.move.endpointMatched);
        if (console) {
            for (unsigned i = 0; i < 1200; ++i) step();
            contains(relative ? "\"native_target\":100" : "\"native_target\":500");
            contains("\"completion\":\"qualified_endpoint\"");
            command("@319 release " + std::to_string(id)); contains("done");
        } else {
            retirePosition(id);
        }
    }
}

void jogStage(unsigned previous, uint16_t speed = 50) {
    waitReadTx(previous);
    assert(hardware.tx == frame({2, 16, 0x24, 9, 0, 3, 6,
        static_cast<uint8_t>(speed >> 8), static_cast<uint8_t>(speed), 0, 100, 0, 100}));
    actionReply(frame({2, 16, 0x24, 9, 0, 3}));
}

Probe::Lc57VelocityCommand jogCommand() {
    Probe::Lc57VelocityCommand request;
    request.native.direction = LC57::JogDirection::POSITIVE;
    request.native.speedWord = 50;
    request.native.accelerationMs = request.native.decelerationMs = 100;
    request.native.durationUs = 200000;
    request.native.ramp = VelocityRamp::VERIFIED_CONFIGURED;
    request.native.stop.behavior = StopBehavior::PROFILE_NORMAL;
    request.facts.inputTriggerInhibited = true;
    request.facts.maximumSpeedWord = 500;
    request.facts.minimumRampMs = 50;
    request.options.stopDispatchWindowUs = 2500000;
    return request;
}

uint32_t doJog(Probe::Lc57VelocityCommand request = jogCommand()) {
    const auto selected = target(2);
    LC57::VelocityPrerequisites current;
    assert(inspectLc57VelocityPrerequisites(selected, current));
    request.facts.binding = current.binding;
    uint32_t id = 0;
    assert(submitLc57Velocity(selected, request, id) && id);
    return id;
}

const LC57::VelocityContext& jogContext(uint32_t id) {
    const auto* record = lc57Record(*app, id);
    assert(record && record->velocity);
    return record->velocity->velocity;
}

Probe::Lc57VelocityResult finishJog(uint32_t id) {
    Probe::Lc57VelocityResult result;
    for (unsigned i = 0; i < 250000; ++i) {
        if (copyLc57VelocityResult(id, result)) return result;
        step();
    }
    assert(false && "LC57BK jog did not terminate");
    return result;
}

void retireJog(uint32_t id) {
    assert(!releaseOperation(id) && acknowledgeLc57VelocityDelivery(id) && releaseOperation(id));
    Probe::Lc57VelocityResult untouched;
    untouched.velocity.operationId = 987;
    assert(!copyLc57VelocityResult(id, untouched) && untouched.velocity.operationId == 987);
}

void qualifyJog(bool status = false) {
    command("@401 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
    if (status) { command("@402 lc57 qualify 2 status set"); contains("\"status_word_qualified\":true"); }
}

unsigned jogStart(unsigned previous = 0, bool qualified = false, uint16_t value = 0x38) {
    readReply(previous++, 0x001F, 10, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    readReply(previous++, 0x030B, 1, {0});
    if (qualified) readReply(previous++, 0x2401, 1, {0x8001});
    jogStage(previous++);
    readReply(previous++, 0x2409, 3, {50, 100, 100});
    writeFrame(previous++, 2, 0x2402, value);
    return previous;
}

void settleJogRequest(uint32_t id) {
    const auto* record = lc57Record(*app, id);
    assert(record);
    for (unsigned i = 0; i < 8000 && record->requestId.owner; ++i) step();
    assert(!record->requestId.owner);
}

void serviceUntil(uint64_t until) {
    for (unsigned i = 0; i < 250000 && hardware.time < until; ++i) step();
    assert(hardware.time >= until);
    serviceApplication();
}

void jogConsoleParity() {
    for (unsigned route = 0; route < 4; ++route) {
        const bool common = route >= 2;
        const bool console = route % 2 == 1;
        fresh(); changeBaud(38400); writeResponseConfirmed = true;
        qualifyJog(common);
        command("@403 lc57 jog native pos 50 100 100 0 500 50 triggers-inhibited 2");
        contains("\"ok\":false");
        command("@404 lc57 jog segment 0 pos 2"); contains("\"ok\":false");
        command("@405 lc57 resume 2"); contains("unsupported");
        assert(!hardware.writes);
        uint32_t id;
        if (!console) {
            auto requested = jogCommand();
            if (common) {
                const auto selected = target(2);
                requested.common = true;
                requested.axis.target = selected.target;
                requested.axis.generation = selected.coordinateGeneration;
                requested.velocity.configurationGeneration = selected.coordinateGeneration;
                requested.velocity.value = Rational(-25);
                requested.velocity.ramp = requested.native.ramp;
                requested.velocity.durationUs = requested.native.durationUs;
                requested.velocity.stop = requested.native.stop;
                requested.facts.rawWordsPerRpm = UnitScale(2, 1, ScaleSource::QUALIFIED);
            }
            id = doJog(requested);
        } else {
            command(!common ?
                "@406 lc57 jog native pos 50 100 100 200 500 50 triggers-inhibited 2" :
                "@406 lc57 jog rpm neg 25 100 100 200 500 50 2 qualified triggers-inhibited 2");
            contains("accepted");
            id = app->latestOperationId;
        }
        Probe::Lc57VelocityResult pending;
        assert(!copyLc57VelocityResult(id, pending) && !acknowledgeLc57VelocityDelivery(id));
        command("@407 result " + std::to_string(id)); contains("\"pending\":true");
        unsigned writes = jogStart(0, common, common ? 0x58 : 0x38);
        actionReply(hardware.tx);
        readReply(writes++, 0x2401, 1, {0x8011});
        settleJogRequest(id);
        const auto due = jogContext(id).stopDueUs;
        assert(jogContext(id).state == ActionState::ACTIVE && jogContext(id).needsStop);
        assert(!app->owner.active() && !app->owner.pending());
        assert(selectTarget(app, 3) == Probe::Action::BUSY);
        assert(hardware.time < due);
        advanceHardware(due); serviceApplication();
        writeFrame(writes++, 2, 0x2402, 0);
        assert(hardware.writeStarted >= due);
        actionReply(hardware.tx);
        const auto result = finishJog(id);
        assert(result.velocity.state == ActionState::SUCCEEDED && result.velocity.outcome == ActionOutcome::ACKNOWLEDGED);
        assert(result.velocity.execution == ActionExecution::ACKNOWLEDGED &&
               result.velocity.stopExecution == ActionExecution::ACKNOWLEDGED);
        assert(!result.velocity.needsStop && result.velocity.completion == ActionCompletion::NOT_OBSERVED);
        assert(result.velocity.observationKnown && result.velocity.rawStatus == 0x8011);
        assert(result.velocity.flags.decoded == common && result.velocity.flags.speedReached == common);
        assert(result.velocity.stopDueUs == due && hardware.writes == writes);
        if (!console) retireJog(id);
        else {
            for (unsigned i = 0; i < 1200; ++i) step();
            contains("\"type\":\"lc57_velocity\""); contains("\"completion\":\"not_observed\"");
            command("@408 release " + std::to_string(id)); contains("done");
        }
    }
}

void jogLossRetention() {
    for (unsigned loss = 0; loss < 3; ++loss) {
        fresh(); changeBaud(38400); writeResponseConfirmed = true; qualifyJog();
        auto request = jogCommand();
        if (loss == 0) request.options.stopDispatchWindowUs = 510000;
        const auto id = doJog(request);
        unsigned writes = jogStart();
        if (loss) actionReply(hardware.tx);
        if (loss == 1) {
            waitReadTx(writes++);
            assert(hardware.tx == frame({2, 3, 0x24, 1, 0, 1}));
        }
        if (loss == 2) {
            settleJogRequest(id);
            advanceHardware(jogContext(id).stopDueUs); serviceApplication();
        }
        const uint64_t deadline = jogContext(id).deadlineUs;
        const uint64_t due = jogContext(id).stopDueUs;
        for (unsigned i = 0; i < 250000 && hardware.writes == writes && hardware.time < deadline; ++i) step();
        writeFrame(writes++, 2, 0x2402, 0);
        if (loss < 2) actionReply(hardware.tx);
        const auto result = finishJog(id);
        assert(result.velocity.state == ActionState::FAILED);
        if (loss == 0) assert(result.velocity.triggerEvidence.deliveredUs <= due + 10);
        assert(result.velocity.execution == (loss ? ActionExecution::ACKNOWLEDGED : ActionExecution::UNKNOWN));
        assert(result.velocity.stopExecution == (loss < 2 ? ActionExecution::ACKNOWLEDGED : ActionExecution::UNKNOWN));
        assert(result.velocity.completion == ActionCompletion::NOT_OBSERVED && result.velocity.needsStop == (loss == 2));
        assert(result.velocity.stopDueUs == due && result.velocity.deadlineUs == deadline);
        for (unsigned i = 0; i < 12000; ++i) step();
        assert(hardware.writes == writes);
        if (loss < 2) {
            retireJog(id);
        } else {
            assert(result.stopRequired && !result.recoveryOperationId && !releaseOperation(id));
            command("@414 recover"); contains("accepted");
            for (unsigned i = 0; i < 250000 && app->owner.recovering(); ++i) step();
            assert(!app->owner.recovering() && !app->owner.needsRecovery() && hardware.writes == writes);
            command("@415 lc57 stop normal 2"); contains("unsupported");
            assert(hardware.writes == writes);
            const auto emergencyId = doAction(2, emergency());
            writeFrame(writes, 2, 0x2402, 0x40); actionReply(hardware.tx);
            assert(finishAction(emergencyId).action.execution == ActionExecution::ACKNOWLEDGED);
            const auto settled = finishJog(id);
            assert(settled.velocity.stopExecution == ActionExecution::UNKNOWN && settled.velocity.needsStop);
            assert(!settled.stopRequired && settled.settledStopId == emergencyId);
            retireJog(id);
            retireAction(emergencyId);
        }
    }
}

void jogStopRecovery(bool emit = false) {
    fresh(); changeBaud(38400); writeResponseConfirmed = true; qualifyJog();
    const auto id = doJog();
    const unsigned before = jogStart();
    actionReply(hardware.tx);
    settleJogRequest(id);
    const auto due = jogContext(id).stopDueUs;
    const auto dispatch = jogContext(id).stopDispatchDeadlineUs;
    const auto deadline = jogContext(id).deadlineUs;
    advanceHardware(due); serviceApplication();
    scheduleReply(hardware.time + 1000, std::vector<uint8_t>(120, 0x55), hardware.txCharacterUs, 1000);
    for (unsigned i = 0; i < 250000 && hardware.time < deadline && hardware.writes == before; ++i) step();
    writeFrame(before, 2, 0x2402, 0);
    actionReply(hardware.tx);
    const auto result = finishJog(id);
    assert(result.velocity.stopDueUs == due && result.velocity.stopDispatchDeadlineUs == dispatch &&
           result.velocity.deadlineUs == deadline);
    assert(result.velocity.stopRebound && result.velocity.stopExecution == ActionExecution::ACKNOWLEDGED);
    assert(!result.velocity.needsStop && result.velocity.completion == ActionCompletion::NOT_OBSERVED);
    assert(result.recoveryOperationId && result.recovery.outcome == Rtu::RecoveryOutcome::RECOVERED);
    assert(result.stopBeforeRecoveryKnown && result.stopBeforeRecoveryReason == Rtu::Reason::BUS_TIMEOUT);
    for (unsigned i = 0; i < 12000; ++i) step();
    assert(hardware.writes == before + 1);
    if (emit) {
        command("@130 result " + std::to_string(id)); contains("\"stop_rebound\":true");
        std::fputs(Serial.output.c_str(), stdout);
    }
    retireJog(id);
    if (emit) return;

    fresh(); changeBaud(38400); writeResponseConfirmed = true; qualifyJog();
    auto shortWindow = jogCommand();
    shortWindow.options.stopDispatchWindowUs = 50000;
    const auto missed = doJog(shortWindow);
    const unsigned started = jogStart();
    actionReply(hardware.tx);
    settleJogRequest(missed);
    const auto lastDispatch = jogContext(missed).stopDispatchDeadlineUs;
    advanceHardware(lastDispatch + 1); serviceApplication();
    const auto expired = finishJog(missed);
    assert(expired.velocity.serviceMissed && expired.stopRequired && expired.velocity.needsStop);
    assert(expired.velocity.state == ActionState::FAILED && expired.velocity.stopExecution == ActionExecution::NOT_TRANSMITTED);
    assert(expired.velocity.completion == ActionCompletion::NOT_OBSERVED && hardware.writes == started);
    assert(!releaseOperation(missed));
    const auto emergencyId = doAction(2, emergency());
    writeFrame(started, 2, 0x2402, 0x40); actionReply(hardware.tx);
    assert(finishAction(emergencyId).action.execution == ActionExecution::ACKNOWLEDGED);
    const auto reconciled = finishJog(missed);
    assert(!reconciled.stopRequired && reconciled.settledStopId == emergencyId && reconciled.velocity.needsStop);
    retireJog(missed);
    retireAction(emergencyId);
}

void jogPollDispatch() {
    for (bool queuedPoll : {false, true}) {
        fresh(); changeBaud(38400); writeResponseConfirmed = true; qualifyJog();
        auto request = jogCommand();
        request.options.pollIntervalUs = 100000;
        const auto id = doJog(request);
        unsigned writes = jogStart();
        actionReply(hardware.tx);
        settleJogRequest(id);
        const auto stopDue = jogContext(id).stopDueUs;
        if (queuedPoll) {
            const auto pollDue = jogContext(id).eligibleUs;
            serviceUntil(pollDue - 10000);
            const auto other = submit(3);
            waitReadTx(writes++);
            assert(hardware.tx == frame({3, 3, 0, 0x10, 0, 1}));
            assert(hardware.time < pollDue);
            serviceUntil(pollDue + 1);
            const auto pollRequest = lc57Record(*app, id)->requestId;
            assert(pollRequest.owner && !app->owner.txAccepted(pollRequest));
            serviceUntil(stopDue);
            assert(hardware.writes == writes);
            reply(3, frame({3, 3, 2, 0x03, 0xE8}));
            assert(finish(other).observation.outcome == ProbeOutcome::RESPONDER);
            ackRelease(other);
        } else {
            waitReadTx(writes++);
            assert(hardware.tx == frame({2, 3, 0x24, 1, 0, 1}));
            scheduleReply(stopDue + 1000, frame({2, 3, 2, 0x80, 0x11}), hardware.txCharacterUs);
            // The poll was dispatched in time. Its late closure is settled before stop.
            serviceUntil(stopDue);
            assert(hardware.writes == writes);
        }
        writeFrame(writes++, 2, 0x2402, 0);
        actionReply(hardware.tx);
        const auto result = finishJog(id);
        if (result.velocity.outcome != ActionOutcome::ACKNOWLEDGED || result.velocity.needsStop)
            std::fprintf(stderr,
                "Jog poll queued=%d outcome=%u stop=%u missed=%d status=%s stopStatus=%s due=%llu started=%llu closed=%llu now=%llu\n",
                queuedPoll, static_cast<unsigned>(result.velocity.outcome), static_cast<unsigned>(result.velocity.stopOutcome),
                result.velocity.serviceMissed, result.velocity.status.msg, result.velocity.stopStatus.msg,
                static_cast<unsigned long long>(stopDue), static_cast<unsigned long long>(hardware.writeStarted),
                static_cast<unsigned long long>(result.velocity.lastObservation.latestUs),
                static_cast<unsigned long long>(hardware.time));
        assert(result.velocity.outcome == ActionOutcome::ACKNOWLEDGED && !result.velocity.needsStop);
        assert(result.velocity.polls == (queuedPoll ? 0 : 1));
        if (!queuedPoll) assert(result.velocity.lastObservation.latestUs > stopDue);
        assert(result.velocity.stopDueUs == stopDue && hardware.writeStarted >= stopDue);
        assert(hardware.writes == writes);
        retireJog(id);
    }
}

void jogPauseAndInterrupt() {
    fresh(); changeBaud(38400); writeResponseConfirmed = true; qualifyJog();
    const auto queued = doJog();
    const auto priority = doAction(2, emergency());
    writeFrame(0, 2, 0x2402, 0x40); actionReply(hardware.tx);
    const auto original = finishJog(queued);
    assert(original.interruptingStopId == priority && !original.stopRequired);
    assert(original.velocity.outcome == ActionOutcome::CANCELLED &&
        original.velocity.execution == ActionExecution::NOT_TRANSMITTED && !original.velocity.needsStop);
    assert(finishAction(priority).interruptedOperationId == queued && hardware.writes == 1);
    retireJog(queued);
    retireAction(priority);

    for (bool localCancel : {false, true}) {
        fresh(); changeBaud(38400); writeResponseConfirmed = true; qualifyJog();
        auto request = jogCommand();
        request.options.pollIntervalUs = 100000;
        const auto id = doJog(request);
        const auto before = jogStart();
        actionReply(hardware.tx);
        settleJogRequest(id);
        command("@409 lc57 pause 2"); contains("unsupported");
        if (localCancel) {
            assert(cancelLc57Velocity(id));
            const auto cancelled = finishJog(id);
            assert(cancelled.velocity.outcome == ActionOutcome::CANCELLED && cancelled.velocity.needsStop);
            assert(cancelled.velocity.stopExecution == ActionExecution::NOT_TRANSMITTED);
            assert(cancelled.stopRequired && !releaseOperation(id));
        }
        assert(hardware.writes == before);
        command("@410 lc57 stop normal 2"); contains("accepted");
        const auto stop = app->latestOperationId;
        writeFrame(before, 2, 0x2402, 0);
        actionReply(hardware.tx);
        const auto stopped = finishAction(stop);
        assert(stopped.action.execution == ActionExecution::ACKNOWLEDGED && stopped.action.completion == ActionCompletion::NOT_OBSERVED);
        assert(stopped.interruptedOperationId == id);
        const auto interrupted = finishJog(id);
        assert(interrupted.velocity.outcome == ActionOutcome::CANCELLED);
        assert(interrupted.velocity.needsStop && interrupted.velocity.completion == ActionCompletion::NOT_OBSERVED);
        assert(!interrupted.stopRequired && interrupted.interruptingStopId == stop && interrupted.settledStopId == stop);
        assert(hardware.writes == before + 1);
        retireJog(id);
    }

    fresh(); changeBaud(38400); writeResponseConfirmed = true; qualifyJog(true);
    auto move = positionCommand();
    move.position.completion = LC57::MoveCompletion::NATIVE_COMPLETE;
    move.options.pollIntervalUs = 100000;
    const auto id = doPosition(move);
    positionPreflight(0, true);
    positionStage(4);
    writeFrame(7, 2, 0x2402, 0x17); actionReply(hardware.tx);
    settleJogRequest(id);
    command("@411 lc57 pause 2"); contains("accepted");
    const auto pause = app->latestOperationId;
    writeFrame(8, 2, 0x2402, 0x80);
    actionReply(hardware.tx);
    const auto paused = finishAction(pause);
    assert(paused.action.execution == ActionExecution::ACKNOWLEDGED &&
           paused.action.completion == ActionCompletion::NOT_OBSERVED);
    assert(paused.interruptedOperationId == id);
    assert(finishPosition(id).pauseActionId == pause && finishPosition(id).stopRequired);
    command("@412 lc57 resume 2"); contains("unsupported");
    command("@413 lc57 stop normal 2"); contains("unsupported");
    assert(hardware.writes == 9);
    const auto stop = doAction(2, emergency());
    writeFrame(9, 2, 0x2402, 0x40); actionReply(hardware.tx);
    assert(finishAction(stop).action.execution == ActionExecution::ACKNOWLEDGED);
    const auto settled = finishPosition(id);
    assert(settled.move.completion == LC57::PositionCompletion::UNOBSERVED);
    assert(!settled.stopRequired && settled.pauseActionId == pause && settled.settledStopId == stop);
    assert(hardware.writes == 10);
}

// Admission replies of the four LC57 operation routes: an owner refusal keeps
// the target address, and position and home name a checked refusal reason.
void admissionReplies() {
    fresh(); changeBaud(38400); writeResponseConfirmed = true;
    submit(3); submit(4); // Both ordinary LC57 records are taken.
    const char* routes[][2] = {
        {"lc57 position native 7 rel 74565 60 100 200 120 50 ack triggers-inhibited 2", "lc57-position"},
        {"lc57 home stage 4 74565 100 10 100 100 fixture-qualified triggers-inhibited 1 0 1 origin DI1 2", "lc57-home"},
        {"lc57 settings read di4-state 2", "lc57-settings"},
        {"lc57 jog native pos 50 100 100 500 500 50 triggers-inhibited 2", "lc57-velocity"},
    };
    for (const auto& route : routes) {
        const uint32_t latest = app->latestOperationId;
        command(std::string("@501 ") + route[0]);
        contains(std::string("{\"type\":\"reply\",\"profile\":\"lichuan_lc57bk_rs485\",\"id\":501,\"command\":\"") +
            route[1] + "\",\"ok\":false,\"result\":\"results_full\",\"address\":2,\"operation_id\":0}");
        assert(app->latestOperationId == latest);
    }
    fresh(); changeBaud(38400); writeResponseConfirmed = true;
    command("@502 lc57 qualify 2 variant rc"); contains("\"variant\":\"rc\"");
    command("@503 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
    command("@504 lc57 qualify 2 status set"); contains("\"status_word_qualified\":true");
    const unsigned writes = hardware.writes;
    const uint32_t latest = app->latestOperationId;
    command("@505 lc57 position common 7 abs -1/2 turn motor 60 100 200 120 50 1000 1000 qualified triggers-inhibited 2");
    contains("{\"type\":\"reply\",\"profile\":\"lichuan_lc57bk_rs485\",\"id\":505,\"command\":\"lc57-position\","
        "\"ok\":false,\"result\":\"missing_origin\"}\n");
    command("@506 lc57 home stage 4 2147483648 100 10 100 100 fixture-qualified triggers-inhibited 1 0 1 origin DI1 2");
    contains("{\"type\":\"reply\",\"profile\":\"lichuan_lc57bk_rs485\",\"id\":506,\"command\":\"lc57-home\","
        "\"ok\":false,\"result\":\"unresolved_sign\"}\n");
    assert(hardware.writes == writes && app->latestOperationId == latest);
}

// How a binding test changes the caller's facts before submission.
enum class FactChange { NONE, COORDINATE, READ, UNDECLARED };
void changeFacts(FactChange change, LC57::ActionBinding& binding, LC57::ReadQualification& qualification) {
    if (change == FactChange::COORDINATE) ++binding.coordinateGeneration;
    if (change == FactChange::READ) ++binding.read.configurationGeneration;
    if (change == FactChange::UNDECLARED) { // Caller evidence without an owner declaration.
        qualification.stationaryQualified = qualification.statusWordQualified = true;
        qualification.stationaryObservedUs = hardware.time;
        qualification.binding = binding.read;
    }
}

// Submits one of the four LC57 operations with current facts, then reports the
// bound qualification and evidence age of an admitted operation.
MotorControlRS::Status submitBound(unsigned operation, uint64_t requested, FactChange change, uint32_t& id,
                                   const LC57::ReadQualification*& qualification, uint64_t& age) {
    using Kind = Probe::Lc57SettingsKind;
    const auto selected = target(2);
    MotorControlRS::Status admitted;
    if (operation == 0) {
        auto request = positionCommand();
        LC57::MovePrerequisites current;
        assert(inspectLc57PositionPrerequisites(selected, current));
        request.facts.binding = current.binding;
        request.facts.maximumAgeUs = requested;
        changeFacts(change, request.facts.binding, request.facts.qualification);
        admitted = submitLc57Position(selected, request, id);
        if (admitted) {
            qualification = &lc57Record(*app, id)->position->move.prerequisites.qualification;
            age = lc57Record(*app, id)->position->move.prerequisites.maximumAgeUs;
        }
    } else if (operation == 1) {
        auto request = jogCommand();
        LC57::VelocityPrerequisites current;
        assert(inspectLc57VelocityPrerequisites(selected, current));
        request.facts.binding = current.binding;
        request.facts.maximumAgeUs = requested;
        changeFacts(change, request.facts.binding, request.facts.qualification);
        admitted = submitLc57Velocity(selected, request, id);
        if (admitted) {
            qualification = &jogContext(id).prerequisites.qualification;
            age = jogContext(id).prerequisites.maximumAgeUs;
        }
    } else if (operation == 2) {
        Probe::Lc57HomeCommand request;
        assert(inspectLc57HomePrerequisites(selected, request.facts));
        auto& p = request.home.parameters;
        p.method = LC57::HomeMethod::NEGATIVE_ORIGIN; p.positionBits = 0x12345;
        p.searchSpeedRpm = 100; p.returnSpeedRpm = 10; p.accelerationMs = p.decelerationMs = 100;
        request.home.completion = LC57::HomeCompletion::STAGE_ONLY;
        request.facts.fixtureQualified = request.facts.settings.inputTriggerInhibited = true;
        request.facts.originTerminal = LC57::InputTerminal::DI1;
        request.facts.settings.inputMask = request.facts.normallyOpenMask = 1;
        request.facts.settings.maximumAgeUs = requested;
        changeFacts(change, request.facts.settings.binding, request.facts.settings.qualification);
        admitted = submitLc57Home(selected, request, id);
        if (admitted) {
            qualification = &lc57Record(*app, id)->home->home.prerequisites.settings.qualification;
            age = lc57Record(*app, id)->home->home.prerequisites.settings.maximumAgeUs;
        }
    } else {
        Probe::Lc57SettingsCommand request;
        request.kind = Kind::NATIVE;
        request.native.field = LC57::NativeSetting::HALF_CURRENT_RATIO;
        request.native.readOnly = false; // A write keeps the admitted facts in the context.
        request.native.value = 50;
        assert(inspectLc57SettingsPrerequisites(selected, request.facts));
        request.facts.inputTriggerInhibited = true;
        request.facts.maximumAgeUs = requested;
        changeFacts(change, request.facts.binding, request.facts.qualification);
        admitted = submitLc57Settings(selected, request, id);
        if (admitted) {
            qualification = &lc57Record(*app, id)->settings->settings.prerequisites.qualification;
            age = lc57Record(*app, id)->settings->settings.prerequisites.maximumAgeUs;
        }
    }
    return admitted;
}

// Every LC57 operation checks the supplied facts against the target binding,
// then takes the declared qualification and caps the evidence age at the
// owner's limit (5 s here). A stale coordinate or read binding is refused;
// caller evidence without an owner declaration does not count.
void prerequisiteBinding() {
    for (unsigned operation = 0; operation < 4; ++operation) {
        uint32_t id = 777;
        const LC57::ReadQualification* qualification = nullptr;
        uint64_t age = 0;
        fresh(); changeBaud(38400); writeResponseConfirmed = true;
        const auto undeclared = submitBound(operation, 0, FactChange::UNDECLARED, id, qualification, age);
        assert(!undeclared && id == 777 && !hardware.writes);
        assert(undeclared.detail == (operation == 1 ? static_cast<int32_t>(VelocityError::READINESS) :
                                                      static_cast<int32_t>(MoveError::READINESS)));
        for (uint64_t requested : {uint64_t(0), uint64_t(3000000), uint64_t(9000000)}) {
            fresh(); changeBaud(38400); writeResponseConfirmed = true;
            app->options.observationMaxAgeMs = 5000;
            command("@510 lc57 qualify 2 status set"); contains("\"status_word_qualified\":true");
            command("@511 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
            const uint64_t expected = requested && requested < 5000000 ? requested : 5000000;
            for (const auto change : {FactChange::COORDINATE, FactChange::READ}) {
                const auto stale = submitBound(operation, requested, change, id, qualification, age);
                assert(!stale && id == 777);
                if (operation == 0) assert(stale.detail == static_cast<int32_t>(MoveError::STALE_CONFIGURATION));
                if (operation == 1) assert(stale.detail == static_cast<int32_t>(VelocityError::STALE_CONFIGURATION));
            }
            assert(!hardware.writes);
            assert(submitBound(operation, requested, FactChange::NONE, id, qualification, age) && id != 777);
            assert(qualification->stationaryQualified && qualification->statusWordQualified);
            assert(LC57::sameReadBinding(qualification->binding, lc57ReadBinding(target(2))));
            assert(age == expected);
            id = 777;
        }
    }
}

void fixtures() {
    fresh(); changeBaud(38400);
    for (unsigned i = 0; i < 120; ++i) step(); // Drain the interactive startup banner.
    command("@101 profile list"); contains("lichuan_lc57bk_rs485"); std::fputs(Serial.output.c_str(), stdout);
    command("@100 debug decoded"); std::fputs(Serial.output.c_str(), stdout);
    for (uint8_t code : {0, 4, 5, 255}) {
        unsigned commandId = code == 0 ? 102 : code == 4 ? 106 : code == 5 ? 107 : 108;
        const auto before = hardware.writes;
        command("@" + std::to_string(commandId) + " lc57 probe 2");
        contains("accepted"); std::fputs(Serial.output.c_str(), stdout); Serial.output.clear();
        const auto operation = app->latestOperationId;
        if (!code) {
            command("@103 result " + std::to_string(operation)); contains("pending");
            std::fputs(Serial.output.c_str(), stdout); Serial.output.clear();
        }
        if (hardware.writes == before) waitTx(before);
        reply(2, code ? frame({2, 0x83, code}) : frame({2, 3, 2, 0x07, 0xD0}));
        finish(operation);
        for (unsigned i = 0; i < 1200; ++i) step();
        contains("lc57_probe"); std::fputs(Serial.output.c_str(), stdout);
        if (!code) {
            command("@104 result " + std::to_string(operation)); contains("responder");
            std::fputs(Serial.output.c_str(), stdout);
        }
        command("@" + std::to_string(code ? commandId + 10 : 105) + " release " + std::to_string(operation));
        contains("done"); std::fputs(Serial.output.c_str(), stdout);
    }
    fresh(); changeBaud(38400);
    for (unsigned i = 0; i < 120; ++i) step();
    const auto historical = read(2, LC57::ReadKind::STATE);
    command("@121 result " + std::to_string(historical)); contains("\"pending\":true");
    std::fputs(Serial.output.c_str(), stdout);
    stateReplies(0, 1, 0x803F);
    const auto result = finishRead(historical);
    assert(!result.stale && result.read.state == ReadState::SUCCEEDED);
    command("@122 result " + std::to_string(historical)); contains("\"status_word_qualified\":false");
    std::fputs(Serial.output.c_str(), stdout);
    releaseRead(historical);

    writeResponseConfirmed = true;
    const auto stop = doAction(2, emergency());
    command("@123 result " + std::to_string(stop)); contains("\"pending\":true");
    std::fputs(Serial.output.c_str(), stdout);
    writeFrame(8, 2, 0x2402, 0x40); actionReply(hardware.tx);
    assert(finishAction(stop).action.outcome == ActionOutcome::ACKNOWLEDGED);
    command("@124 result " + std::to_string(stop)); contains("\"completion\":\"not_observed\"");
    std::fputs(Serial.output.c_str(), stdout);
    retireAction(stop);

    command("@125 lc57 qualify 2 stationary set"); contains("\"stationary_qualified\":true");
    const auto move = doPosition(positionCommand());
    command("@126 result " + std::to_string(move)); contains("\"pending\":true");
    std::fputs(Serial.output.c_str(), stdout);
    positionPreflight(9);
    positionStage(12);
    writeFrame(15, 2, 0x2402, 0x17); actionReply(hardware.tx);
    assert(finishPosition(move).move.outcome == ActionOutcome::ACKNOWLEDGED);
    command("@127 result " + std::to_string(move)); contains("\"completion\":\"unobserved\"");
    std::fputs(Serial.output.c_str(), stdout);
    retirePosition(move);

    qualifyJog();
    const unsigned start = hardware.writes;
    const auto jog = doJog();
    command("@128 result " + std::to_string(jog)); contains("\"pending\":true");
    std::fputs(Serial.output.c_str(), stdout);
    const unsigned before = jogStart(start);
    actionReply(hardware.tx);
    readReply(before, 0x2401, 1, {0x8011});
    settleJogRequest(jog);
    advanceHardware(jogContext(jog).stopDueUs); serviceApplication();
    writeFrame(before + 1, 2, 0x2402, 0); actionReply(hardware.tx);
    assert(finishJog(jog).velocity.outcome == ActionOutcome::ACKNOWLEDGED);
    command("@129 result " + std::to_string(jog)); contains("\"completion\":\"not_observed\"");
    std::fputs(Serial.output.c_str(), stdout);
    retireJog(jog);
    jogStopRecovery(true);
}
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--lc57-fixtures") { fixtures(); return 0; }
    bindingAndRetention();
    consoleParity();
    pressureAndRecovery();
    mixedOutputAndReuse();
    mixedProducerScheduling();
    staleDuringAdmissionAndFlight();
    groupReservation();
    typedReadConsoleParity();
    typedProfileReadRoutes();
    typedReadQualifications();
    typedReadFailures();
    mixedWriteExpiresEndpointFacts();
    actionParity();
    resetAndZeroRoutes();
    priorityActions();
    nativePositionParity();
    positionPriorityStop();
    positionFailureRetention();
    commonPositionRoute();
    jogConsoleParity();
    jogLossRetention();
    jogStopRecovery();
    jogPollDispatch();
    jogPauseAndInterrupt();
    admissionReplies();
    prerequisiteBinding();
}
