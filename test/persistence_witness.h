// SPDX-License-Identifier: MIT
// Shared Arduino and IDF application tests using the fixture's simulated UART.
using Phase = Probe::WitnessPhase;
using Command = Probe::PersistenceCommand;
Probe::Action witnessCommand(const Command& c) {
    Probe::PersistenceView v;
    return host(app).persistence(app, &c, v);
}
Command storedBaseline() {
    Command c; c.bootId = inspect().bootId;
    c.kind = Kind::BASELINE; c.address = 1;
    c.token = inspect().baseline->beforeConfig.operationId;
    c.sourceId = 823; c.observedUs = hardware.time;
    c.speed = 120; c.acceleration = c.deceleration = 100;
    return c;
}
void pinBaseline() {
    fresh(); snapshot();
    assert(witnessCommand(storedBaseline()) == Probe::Action::OK);
    reply(words({120,100,100}));
    assert(inspect().witness && inspect().witness->phase == Phase::READY);
}

const Probe::PersistenceWitness& witness() {
    assert(inspect().witness); return *inspect().witness;
}
Command markerCommand() {
    Command c; c.bootId = inspect().bootId; c.kind = Kind::MARKER; c.address = 1;
    c.token = app->persistence.operationId; c.speed = 7; return c;
}
Command powerFact(bool cycle) {
    Command c; c.bootId = inspect().bootId; c.kind = cycle ? Kind::RESTART : Kind::RESTORE;
    c.address = 1; c.token = app->persistence.operationId;
    c.markerId = witness().marker.operationId;
    c.observedUs = hardware.time; c.sourceId = 987;
    return c;
}
void capturedRead(uint16_t first, std::initializer_list<uint16_t> values) {
    reply(words(values));
    assert(hardware.tx == crc({1,3,static_cast<uint8_t>(first >> 8),static_cast<uint8_t>(first),
                               0,static_cast<uint8_t>(values.size())}));
}
void checkedCapture(uint16_t direction = 0, uint16_t speed = 0, uint16_t input = 0,
                    uint16_t function = 0, uint16_t active = 1, uint16_t model = 0x4EEA) {
    using namespace ESS::Registers;
    capturedRead(DRIVER_MODEL, {model,0x0029,active,0});
    capturedRead(DEFAULT_DIRECTION, {direction,400});
    capturedRead(CUSTOM_NODE, {0,0,0});
    capturedRead(OVER_LIMIT_STOP, {1,0,0});
    capturedRead(INPUT_POLARITY, {0,function,0,0,0});
    capturedRead(CONTROL_ALGORITHM, {0,4000});
    capturedRead(ERROR_CODE, {0,1,input,0,0,0,speed});
}
void jogFrame(uint16_t speed, bool write, bool lose = false, uint16_t returned = 0) {
    auto& request = app->parameterWrite.request;
    for (unsigned i = 0; i < 25000 && !app->owner.txAccepted(request); ++i) step();
    assert(request.owner && app->owner.txAccepted(request));
    const auto expected = write ? crc({1,16,0,29,0,3,6,0,static_cast<uint8_t>(speed),0,100,0,100}) :
                                  crc({1,3,0,29,0,3});
    assert(hardware.tx == expected);
    if (!lose) scheduleReply(hardware.writeStarted + expected.size() * 87 + 1000,
        write ? crc({1,16,0,29,0,3}) : words({returned ? returned : speed,100,100}));
    const auto sent = request;
    for (unsigned i = 0; i < 50000 && sameRequest(request, sent); ++i) step(lose ? 100 : 10);
    assert(!sameRequest(request, sent));
    step(); // The commissioning session copies the setter's independent result.
}
void saveWitness(bool unknown = false) {
    pinBaseline(); qualify();
    assert(command(Kind::BEGIN) == Probe::Action::OK);
    if (unknown) reply(crc({1,0x86,5})); // A qualified exception that leaves execution unknown.
    else reply();
    assert(hardware.tx == crc({1,6,0,45,0,66}));
    const auto writes = hardware.writes;
    assert(witnessCommand(markerCommand()) != Probe::Action::OK);
    quiet();
    while (hardware.time < ESS::persistenceQuietUntilUs(app->persistence)) step(10);
    assert(hardware.writes == writes && writes == 9);
}
void writeMarker() {
    const auto count = hardware.writes;
    assert(witnessCommand(markerCommand()) == Probe::Action::OK);
    assert(command(Kind::VERIFY) == Probe::Action::BUSY);
    checkedCapture();
    capturedRead(29, {120,100,100});
    jogFrame(7,true); jogFrame(7,false);
    assert(witness().phase == Phase::MARKED && witness().marker.ok);
    assert(witness().priorId && witness().marker.snapshotId > witness().saveId);
    assert(hardware.writes == count + 10);
    assert(command(Kind::FINISH) != Probe::Action::OK);
    step(1000);
}
void witnessSuccess(bool cycle, bool unknown, bool emit = false) {
    saveWitness(unknown);
    const auto lease = app->commissioningLease;
    const auto outcome = app->persistence.outcome;
    verify();
    assert(inspect().verificationAttempts == 1 && app->persistence.matchingFields == 0x7FFF &&
           !app->persistence.verifiedFields);
    writeMarker();
    const auto fact = powerFact(cycle);
    assert(witnessCommand(fact) == Probe::Action::OK);
    assert(command(Kind::FINISH) == Probe::Action::BUSY);
    if (cycle) {
        capturedRead(29, {120,100,100});
        assert(witness().phase == Phase::RESTARTED && witness().powerCycle);
    } else {
        checkedCapture(); capturedRead(29, {7,100,100});
        jogFrame(120,true); jogFrame(120,false);
        assert(witness().phase == Phase::RESTORED && witness().restore.ok);
        assert(witness().restore.snapshotId == witness().priorId && !witness().powerCycle);
    }
    assert(witnessCommand(fact) != Probe::Action::OK && command(Kind::FINISH) != Probe::Action::OK);
    assert(command(Kind::VERIFY) == Probe::Action::OK);
    checkedCapture(1);
    const auto& p = app->persistence;
    assert(!inspect().pending && !inspect().snapshotFailed && app->commissioningLease == lease);
    assert(p.matchingFields == 0x7FFE && p.verifiedFields == (cycle ? 0x7FFE : 0));
    assert(p.verification.restartObserved == cycle && p.verification.restartSourceId == (cycle ? fact.sourceId : 0));
    assert(p.verification.restartUs == (cycle ? fact.observedUs : 0));
    assert((p.persistence == ESS::PersistenceKnowledge::VERIFIED_FIELDS) == cycle);
    assert(!p.configurationSnapshotComplete && p.outcome == outcome && p.uncertain == unknown);
    assert((p.execution == MotorControlRS::ActionExecution::UNKNOWN) == unknown);
    assert(p.verificationCount == 2 && inspect().verificationAttempts == 2 && inspect().invocations == 1);
    assert(hardware.writes == (cycle ? 34u : 43u));
    Serial.output.clear();
    for (char c : std::string("@167 persistence inspect\n")) app->console.feed(c);
    pump();
    assert(Serial.output.find("\"matching_fields\":32766") != std::string::npos);
    assert(Serial.output.find(cycle ? "\"verified_fields\":32766" : "\"verified_fields\":0") != std::string::npos);
    assert(Serial.output.find(cycle ? "\"phase\":\"restarted\"" : "\"phase\":\"restored\"") != std::string::npos);
    if (emit) std::printf("%s", Serial.output.c_str());
    assert(command(Kind::VERIFY) == Probe::Action::INVALID);
    assert(command(Kind::FINISH) == Probe::Action::OK && !inspect().owned);
    assert(witnessCommand(fact) != Probe::Action::OK);
}

void refusedWithoutTraffic(const Command& c) {
    const auto writes = hardware.writes;
    assert(witnessCommand(c) != Probe::Action::OK);
    step(); assert(hardware.writes == writes && !inspect().pending);
}
void baselineRefusals() {
    fresh(); snapshot();
    const auto original = storedBaseline();
    for (unsigned i = 0; i < 7; ++i) {
        auto c = original;
        if (i == 0) c.sourceId = 0;
        if (i == 1) c.observedUs = 1;
        if (i == 2) c.observedUs += 5000000;
        if (i == 3) c.address = 4;
        if (i == 4) ++c.token;
        if (i == 5) c.speed = 0;
        if (i == 6) c.acceleration = 2001;
        refusedWithoutTraffic(c);
    }
    assert(witnessCommand(original) == Probe::Action::OK);
    capturedRead(29, {120,100,99});
    assert(witness().phase == Phase::FAILED && witness().prior[2] == 99);
    qualify(); assert(command(Kind::BEGIN) != Probe::Action::OK);
    assert(!inspect().invocations && hardware.writes == 8);
    assert(command(Kind::FINISH) == Probe::Action::OK && !inspect().witness);
    fresh(); snapshot(); step(61000000); refusedWithoutTraffic(storedBaseline());
    fresh(); snapshot(2); refusedWithoutTraffic(storedBaseline()); // Pending address.
    fresh(); snapshot(0,1,1); refusedWithoutTraffic(storedBaseline()); // Stored baud differs.
    fresh(); snapshot(0,1,0,2); refusedWithoutTraffic(storedBaseline());
    fresh(); snapshot(); auto same = storedBaseline(); same.speed = 7;
    assert(witnessCommand(same) == Probe::Action::OK); capturedRead(29,{7,100,100});
    begin(); reply(); quiet(); step(2000); refusedWithoutTraffic(markerCommand());
    verify(); assert(command(Kind::FINISH) == Probe::Action::OK);
    pinBaseline(); step(61000000);
    qualify(); app->persistencePrerequisites.maxAgeUs = 0;
    assert(command(Kind::BEGIN) != Probe::Action::OK && !inspect().invocations);
}

void staleWitness() {
    saveWitness();
    auto stale = markerCommand();
    stale.address = 2; refusedWithoutTraffic(stale);
    stale = markerCommand(); ++stale.token; refusedWithoutTraffic(stale);
    stale = markerCommand(); stale.speed = 61; refusedWithoutTraffic(stale);
    stale = markerCommand(); stale.speed = 0; refusedWithoutTraffic(stale);
    refusedWithoutTraffic(powerFact(true));
    writeMarker();
    assert(node(Node::RECORD).result != Probe::Action::OK);
    assert(command(Kind::SELECT_BEFORE) != Probe::Action::OK);
    assert(command(Kind::VERIFY) != Probe::Action::OK);
    assert(command(Kind::SNAPSHOT) != Probe::Action::OK);
    assert(command(Kind::BEGIN) != Probe::Action::OK);
    assert(!selectAxis(4));
    uint32_t op = 0;
    assert(!setJogParameters(8,100,100,op));
    assert(!submitVelocityParameterRead(op));
    const auto valid = powerFact(true);
    for (unsigned i = 0; i < 8; ++i) {
        auto c = valid;
        if (i == 0) c.sourceId = 0;
        if (i == 1) c.observedUs = witness().marker.finishedUs;
        if (i == 2) c.observedUs += 5000000;
        if (i == 3) ++c.address;
        if (i == 4) ++c.token;
        if (i == 5) ++c.markerId;
        if (i == 6) c.sourceId = witness().baselineSource;
        if (i == 7) c.observedUs = 0;
        refusedWithoutTraffic(c);
    }
    ++app->serial.generation; refusedWithoutTraffic(valid); --app->serial.generation;
    ++app->axis.generation; refusedWithoutTraffic(valid); --app->axis.generation;
    ++app->commissioningLease; refusedWithoutTraffic(valid); --app->commissioningLease;
    ++app->bindingGeneration; refusedWithoutTraffic(valid); --app->bindingGeneration;
    app->witness.lastUs = hardware.time + 100000;
    refusedWithoutTraffic(valid); // Controller clock reversal.
    step(61000000); refusedWithoutTraffic(valid);
    assert(inspect().owned && !app->persistence.verifiedFields);
    fresh(); refusedWithoutTraffic(valid); // MCU boot lost the invocation.
    assert(!inspect().context && !inspect().witness && !inspect().owned);
}

void unsafeMarker() {
    for (unsigned fault = 0; fault < 8; ++fault) {
        saveWitness();
        const auto count = hardware.writes;
        assert(witnessCommand(markerCommand()) == Probe::Action::OK);
        checkedCapture(fault == 7, fault == 0, fault == 1, fault == 2 ? 9 : 0,
                       fault == 3 ? 2 : 1, fault == 4 ? 0x1234 : 0x4EEA);
        capturedRead(29, {120,100,static_cast<uint16_t>(fault == 5 ? 102 : 100)});
        if (fault == 6) {
            assert(app->parameterWrite.view.pending);
            advanceHardware(app->parameterWrite.expiresUs + 1);
            pump();
        }
        assert(witness().phase == Phase::FAILED && inspect().owned);
        assert(hardware.writes == count + 8);
        refusedWithoutTraffic(markerCommand());
    }
}

void witnessFailureAfterWrite(bool restoring, bool loss) {
    saveWitness(); verify();
    if (restoring) {
        writeMarker();
        assert(witnessCommand(powerFact(false)) == Probe::Action::OK);
    } else assert(witnessCommand(markerCommand()) == Probe::Action::OK);
    checkedCapture();
    const uint16_t speed = restoring ? 120 : 7;
    capturedRead(29,{static_cast<uint16_t>(restoring ? 7 : 120),100,100});
    const auto count = hardware.writes;
    jogFrame(speed,true,loss);
    if (!loss) jogFrame(speed,false,false,8);
    assert(witness().phase == Phase::FAILED && inspect().owned);
    const auto& result = restoring ? witness().restore : witness().marker;
    assert(!result.ok && result.operationId && result.unsettled == loss);
    assert(result.execution == (loss ? MotorControlRS::ActionExecution::UNKNOWN :
                                       MotorControlRS::ActionExecution::ACKNOWLEDGED));
    assert(!app->persistenceConfirmedGeneration && !app->persistence.verifiedFields);
    assert(command(Kind::FINISH) != Probe::Action::OK);
    assert(command(Kind::VERIFY) != Probe::Action::OK);
    refusedWithoutTraffic(powerFact(true)); refusedWithoutTraffic(powerFact(false));
    refusedWithoutTraffic(markerCommand()); pump();
    assert(hardware.writes == count + (loss ? 1 : 2) && app->commissioningLease);
}

void noRestartCredit() {
    saveWitness(); writeMarker();
    const auto writes = hardware.writes;
    step(5000000);
    assert(hardware.writes == writes && !app->persistence.verifiedFields);
    assert(witnessCommand(powerFact(true)) == Probe::Action::OK);
    capturedRead(29,{7,100,100}); // Marker survived an alleged restart.
    assert(witness().phase == Phase::FAILED && witness().after[0] == 7);
    assert(command(Kind::VERIFY) != Probe::Action::OK && command(Kind::FINISH) != Probe::Action::OK);

    saveWitness(); writeMarker();
    assert(witnessCommand(powerFact(false)) == Probe::Action::OK);
    checkedCapture(); capturedRead(29,{120,100,100}); // Unexplained reversion: no inverse.
    assert(witness().phase == Phase::FAILED && !witness().restore.operationId);
    refusedWithoutTraffic(powerFact(true)); assert(!app->persistence.verifiedFields);

    saveWitness(); writeMarker();
    assert(witnessCommand(powerFact(true)) == Probe::Action::OK);
    capturedRead(29,{120,100,100});
    for (unsigned attempt = 1; attempt <= 2; ++attempt) {
        assert(command(Kind::VERIFY) == Probe::Action::OK);
        checkedCapture(0, attempt == 1, 0, 0, attempt == 2 ? 2 : 1);
        assert(inspect().snapshotFailed && inspect().verificationAttempts == attempt);
        assert(!app->persistence.verificationCount && !app->persistence.verifiedFields);
    }
    assert(command(Kind::VERIFY) != Probe::Action::OK && command(Kind::FINISH) != Probe::Action::OK);

    saveWitness(); verify(); verify();
    assert(inspect().verificationAttempts == 2);
    refusedWithoutTraffic(markerCommand());
    assert(command(Kind::FINISH) == Probe::Action::OK);
}

void partialVerification() {
    enum class Change { NONE, IDENTITY, ROUTE };
    for (auto change : {Change::NONE, Change::IDENTITY, Change::ROUTE}) {
        saveWitness(); writeMarker();
        assert(witnessCommand(powerFact(true)) == Probe::Action::OK);
        capturedRead(29, {120,100,100});
        assert(command(Kind::VERIFY) == Probe::Action::OK);
        capturedRead(0, {0x4EEA,0x0029,static_cast<uint16_t>(change == Change::IDENTITY ? 2 : 1),0});
        capturedRead(0x10, {1,400}); // A different direction alone is a field difference.
        capturedRead(0x13, {0,static_cast<uint16_t>(change == Change::ROUTE),0});
        reply(crc({1,0x83,2})); // Later config window fails.
        assert(inspect().snapshotFailed && inspect().owned && inspect().verificationAttempts == 1);
        assert(!app->persistence.verificationCount && !app->persistence.verifiedFields);
        if (change == Change::NONE) {
            assert(command(Kind::VERIFY) == Probe::Action::OK);
            checkedCapture(1);
            assert(inspect().verificationAttempts == 2 && app->persistence.verificationCount == 1);
            assert(app->persistence.verifiedFields == 0x7FFE && command(Kind::FINISH) == Probe::Action::OK);
        } else {
            const auto writes = hardware.writes;
            assert(command(Kind::VERIFY) != Probe::Action::OK && command(Kind::FINISH) != Probe::Action::OK);
            assert(witness().phase == Phase::FAILED && !std::strcmp(witness().error, "endpoint_changed"));
            pump();
            assert(hardware.writes == writes && inspect().verificationAttempts == 1 && inspect().owned);
        }
    }
}

void anotherInvocation() {
    saveWitness(); writeMarker();
    const auto old = powerFact(true);
    assert(witnessCommand(old) == Probe::Action::OK); capturedRead(29,{120,100,100});
    verify(); assert(app->persistence.verifiedFields == 0x7FFF);
    assert(command(Kind::FINISH) == Probe::Action::OK);
    snapshot(); assert(!inspect().context && !inspect().witness);
    assert(witnessCommand(storedBaseline()) == Probe::Action::OK);
    capturedRead(29,{120,100,100}); begin(); reply(); quiet(); step(2000); writeMarker();
    refusedWithoutTraffic(old);
    auto next = powerFact(true); refusedWithoutTraffic(next); // Even with a new time, the power source is spent.
    ++next.sourceId;
    assert(witnessCommand(next) == Probe::Action::OK); capturedRead(29,{120,100,100});
    verify(); assert(inspect().invocations == 2 && app->persistence.verifiedFields == 0x7FFF);
    assert(command(Kind::FINISH) == Probe::Action::OK);
    snapshot(); refusedWithoutTraffic(storedBaseline());
    qualify(); assert(command(Kind::BEGIN) == Probe::Action::RESULTS_FULL);
}

void witnessLossAndNested() {
    pinBaseline(); begin(); waitTx();
    for (unsigned i = 0; i < 1000 && inspect().pending; ++i) step(1000);
    assert(app->persistence.uncertain);
    recoverHost(); quiet(); step(2000);
    refusedWithoutTraffic(markerCommand());
    assert(!app->persistence.verifiedFields && inspect().owned);
    assert(command(Kind::VERIFY) != Probe::Action::OK && command(Kind::FINISH) != Probe::Action::OK);

    using C = Probe::CommunicationCommandKind;
    fresh(); baseline(); communicationFacts(addressRequest());
    assert(communicationCommand(C::BEGIN) == Probe::Action::OK); communicationReply();
    assert(communicationCommand(C::CONFIRM_BEFORE) == Probe::Action::OK); communicationReply(words({2}));
    snapshot(2); refusedWithoutTraffic(storedBaseline());
    assert(inspect().owned && inspect().parentSession && !inspect().witness);
}

void repeatedBootAndBounds() {
    saveWitness(); writeMarker(); const auto old = powerFact(true);
    saveWitness(); writeMarker(); const auto current = powerFact(true);
    assert(old.bootId != current.bootId && old.token == current.token &&
           old.markerId == current.markerId && old.observedUs == current.observedUs);
    refusedWithoutTraffic(old);
    auto wrong = current; wrong.sourceId = current.token; refusedWithoutTraffic(wrong);
    wrong.sourceId = current.markerId; refusedWithoutTraffic(wrong);
    assert(witnessCommand(current) == Probe::Action::OK); capturedRead(29,{120,100,100});
    assert(command(Kind::VERIFY) == Probe::Action::OK);
    checkedCapture(0,0,0,0,2,0xF123);
    assert(witness().phase == Phase::FAILED && inspect().verificationAttempts == 1);
    assert(command(Kind::VERIFY) != Probe::Action::OK && !app->persistence.verifiedFields);

    saveWitness(); app->nextOperationId = UINT32_MAX - 3; refusedWithoutTraffic(markerCommand());
    assert(witness().phase == Phase::SAVED);
    saveWitness(); app->nextOperationId = UINT32_MAX - 4; writeMarker();
    assert(witnessCommand(powerFact(false)) == Probe::Action::OK);
    checkedCapture(); capturedRead(29,{7,100,100});
    jogFrame(120,true); jogFrame(120,false);
    verify(); assert(app->nextOperationId == 0 && command(Kind::FINISH) == Probe::Action::OK);

    pinBaseline(); begin(); reply(crc({1,0x86,2})); quiet(); step(2000);
    refusedWithoutTraffic(markerCommand());
}

void saveExpiresInRunner() {
    pinBaseline();
    const auto expires = inspect().baseline->beforeIdentity.provenance.attemptedUs + Probe::COMMISSIONING_FACTS_MAX_AGE_US;
    advanceHardware(hardware.time + (expires - 100 - uart.sample()));
    qualify(); app->persistencePrerequisites.maxAgeUs = 0;
    const auto count = hardware.writes;
    assert(command(Kind::BEGIN) == Probe::Action::OK);
    step(10);
    assert(app->owner.active() && !app->owner.txAccepted(app->persistenceRequest));
    pump();
    assert(hardware.writes == count && !inspect().pending && !app->persistence.effects);
    assert(command(Kind::FINISH) == Probe::Action::OK);
}

// The first service clock sample precedes the FIFO fill. The source can
// expire between that sample and the first accepted write byte.
void expiresDuringSetup() {
    for (unsigned route = 0; route < 3; ++route) {
        uint64_t expires;
        if (route == 0) {
            pinBaseline();
            expires = inspect().baseline->beforeIdentity.provenance.attemptedUs + Probe::COMMISSIONING_FACTS_MAX_AGE_US;
            advanceHardware(expires - 2200);
            qualify(); app->persistencePrerequisites.maxAgeUs = 0;
            assert(command(Kind::BEGIN) == Probe::Action::OK);
        } else {
            saveWitness();
            if (route == 2) writeMarker();
            app->options.observationMaxAgeMs = 100;
            assert(witnessCommand(route == 2 ? powerFact(false) : markerCommand()) == Probe::Action::OK);
            checkedCapture();
            capturedRead(29, {static_cast<uint16_t>(route == 2 ? 7 : 120),100,100});
            expires = app->parameterWrite.expiresUs;
            advanceHardware(expires - 2200);
        }
        const auto count = hardware.writes;
        for (unsigned i = 0; i < 2500 && app->runner.phase() != Rtu::Phase::SETUP; ++i) step(1);
        assert(app->runner.phase() == Rtu::Phase::SETUP && hardware.time < expires - 4);
        advanceHardware(expires - 4);
        serviceApplication(); pump();
        if (hardware.writes != count)
            std::fprintf(stderr, "route %u enqueued %lld us after expiry\n", route,
                         static_cast<long long>(hardware.writeStarted) - static_cast<long long>(expires));
        assert(hardware.writes == count && !inspect().pending && !app->runner.transmitEnabled());
        if (!route) {
            assert(!app->persistence.effects && command(Kind::FINISH) == Probe::Action::OK);
        } else {
            assert(witness().phase == Phase::FAILED && inspect().owned);
            assert(command(Kind::FINISH) != Probe::Action::OK);
        }
    }
}

void retainedWitnessReports(bool emit) {
    auto report = [emit]() {
        if (!emit) return;
        Serial.output.clear();
        for (char c : std::string("@167 persistence inspect\n")) app->console.feed(c);
        pump();
        std::printf("%s", Serial.output.c_str());
    };

    // A failed second capture must not rewrite the first comparison or permit finish.
    for (bool cycle : {true, false}) {
        saveWitness(); writeMarker();
        assert(witnessCommand(powerFact(cycle)) == Probe::Action::OK);
        if (cycle) capturedRead(29, {120,100,100});
        else {
            checkedCapture(); capturedRead(29, {7,100,100});
            jogFrame(120,true); jogFrame(120,false);
        }
        verify();
        report();
        assert(command(Kind::VERIFY) == Probe::Action::OK);
        checkedCapture(0,0,0,0,2);
        report();
        assert(inspect().snapshotFailed && inspect().verificationAttempts == 2);
        assert(app->persistence.verificationCount == 1 && app->persistence.verifiedFields == (cycle ? 0x7FFF : 0));
        assert(command(Kind::FINISH) != Probe::Action::OK && inspect().owned);
    }

    // Keep the original read for inspection after recovery, without authorizing SAVE.
    pinBaseline();
    const auto source = witness().snapshotId;
    const auto writes = hardware.writes;
    recoverHost();
    report();
    assert(inspect().snapshotFailed && inspect().baseline && witness().phase == Phase::FAILED);
    assert(inspect().baseline->beforeConfig.operationId == source && witness().priorId);
    qualify(); assert(command(Kind::BEGIN) != Probe::Action::OK);
    assert(command(Kind::FINISH) == Probe::Action::OK && hardware.writes == writes);
}

void persistenceWitnessTests() {
    partialVerification();
    expiresDuringSetup();
    retainedWitnessReports(false);
    witnessSuccess(true,false);
    witnessSuccess(true,true);
    witnessSuccess(false,false);
    baselineRefusals();
    staleWitness();
    unsafeMarker();
    for (bool restore : {false,true})
        for (bool loss : {false,true}) witnessFailureAfterWrite(restore, loss);
    noRestartCredit();
    saveExpiresInRunner();
    repeatedBootAndBounds();
    anotherInvocation();
    witnessLossAndNested();
}
