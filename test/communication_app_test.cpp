// SPDX-License-Identifier: MIT
// Actual standalone application with fake UART/SDK and explicit simulated fixture evidence.
#include "../examples/probe_cli/ProbeApp.cpp"
#include "fakes/esp32_uart/UsbConsoleFixture.h"
#include "../examples/probe_cli/ArduinoPlatform.cpp"
#include "../examples/probe_cli/main.cpp"
#include "TestCrc.h"
#include <cassert>
#include <cstdlib>
#include <string>
#include <vector>

namespace {
using Kind = Probe::CommunicationCommandKind;
// boardTable: start as another consumer whose board declares address 1 only
// (X0-X3 connected, Y0/Y1 unconnected) instead of this build's setup().
void fresh(bool boardTable = false) {
    if (app) { app->~App(); std::free(app); app = nullptr; }
    uart.~Esp32S3Uart(); new (&uart) Esp32S3Uart;
    resetHardware(); resetUsbConsole(); platformReady = writeResponseConfirmed = false;
    if (boardTable) {
        ApplicationOptions options; options.fixtureWiringSupplied = true; options.fixtureWiringCount = 1;
        options.fixtureWiring[0] = {1, 0xF, 0x0};
        assert(beginApplication({Board::kRs485TxPin, Board::kRs485RxPin, Board::kRs485DeRePin,
            Board::kRs485DeReActiveHigh}, Board::kRs485ReceiverDisabledDuringTransmit, options));
    } else {
        setup();
    }
    assert(app && !hardware.writes);
    hardware.txCharacterUs = 87; assert(uart.startCapture(20, timing().holdUs));
}
void step(uint32_t us = 10) { advanceHardware(hardware.time + us); loop(); }
void pump(unsigned count = 200) { for (unsigned i = 0; i < count; ++i) step(); }
using TestCrc::crc;
std::vector<uint8_t> words(std::initializer_list<uint16_t> values, uint8_t address = 1) {
    std::vector<uint8_t> bytes = {address, 3, static_cast<uint8_t>(values.size() * 2)};
    for (auto value : values) { bytes.push_back(static_cast<uint8_t>(value >> 8)); bytes.push_back(static_cast<uint8_t>(value)); }
    return crc(bytes);
}
Probe::ResultView result(uint32_t id) { Probe::ResultView out; assert(host(app).result(app, id, out)); return out; }
void readReply(uint32_t id, const std::vector<uint8_t>& bytes) {
    auto* record = findRecord(*app, id); assert(record);
    const uint8_t token = record->read.step;
    for (unsigned i = 0; i < 25000 && !app->owner.txAccepted(record->requestId); ++i) step();
    assert(app->owner.txAccepted(record->requestId));
    scheduleReply(std::max(hardware.writeStarted + 8 * 87 + 1000, hardware.time + 1000), bytes);
    for (unsigned i = 0; i < 25000 && record->read.state == MotorControlRS::ReadState::ACTIVE && record->read.step == token; ++i) step();
    assert(record->read.state != MotorControlRS::ReadState::ACTIVE || record->read.step != token);
}
void configuration() {
    uint32_t id = 0;
    assert(host(app).startTypedRead(app, 1, 1, ESS::ReadKind::CONFIG, id) == Probe::Action::OK);
    readReply(id, words({0, 400})); readReply(id, words({1, 0, 0}));
    readReply(id, words({1, 0, 0})); readReply(id, words({0, 0, 0, 0, 0}));
    readReply(id, words({0, 4000})); pump();
    assert(app->configuration.operationId == id && app->configuration.provenance[1].qualified);
}
ESS::CommunicationRequest baudRequest() {
    ESS::CommunicationRequest request; request.field = ESS::CommunicationField::BAUD;
    request.baud = ESS::BaudRateCode::BAUD_38400; return request;
}
Probe::QualificationReply stateFacts(Probe::FactsAction action, const ESS::CommunicationRequest& request,
                                Probe::CommunicationFactsView& view) {
    Probe::CommunicationFactsCommand c; c.action = action; c.request = request;
    c.stationary = c.effects = c.routeBack = true; c.dipOff = request.field == ESS::CommunicationField::ADDRESS;
    return host(app).communicationFacts(app, c, view);
}
// The operator's stated facts through the console's API route (wired bench 17).
void qualify(const ESS::CommunicationRequest& request) {
    Probe::CommunicationFactsView view;
    assert(stateFacts(Probe::FactsAction::INSTALL, request, view).result == Probe::Action::OK);
    assert(view.facts.present && view.validity == Probe::FactsValidity::VALID);
    writeResponseConfirmed = true; // Simulated source/timing qualification, not hardware evidence.
}
Probe::Action command(Kind kind, const ESS::CommunicationRequest& request = baudRequest()) {
    Probe::CommunicationCommand supplied; supplied.kind = kind; supplied.request = request;
    Probe::CommunicationView out; assert(host(app).communication);
    return host(app).communication(app, &supplied, out);
}
void begin(const ESS::CommunicationRequest& request = baudRequest()) {
    qualify(request); assert(command(Kind::BEGIN, request) == Probe::Action::OK);
    assert(app->owner.commissioningOwned() && app->commissioningRequest.owner);
}
void waitTx() {
    for (unsigned i = 0; i < 25000 && !app->owner.txAccepted(app->commissioningRequest); ++i) step();
    assert(app->owner.txAccepted(app->commissioningRequest));
}
void reply(const std::vector<uint8_t>& supplied = {}) {
    waitTx();
    const auto bytes = supplied.empty() ? hardware.tx : supplied;
    const auto character = hardware.txCharacterUs;
    scheduleReply(std::max(hardware.writeStarted + 8 * character + app->serial.timing.replyGapUs + 500,
        hardware.time + app->serial.timing.replyGapUs + 500), bytes, character);
    for (unsigned i = 0; i < 100000 && app->commissioningRequest.owner; ++i) step();
    assert(!app->commissioningRequest.owner);
}
void recoverHost() {
    for (char c : std::string("@88 recover\n")) app->console.feed(c);
    const uint32_t id = app->recovery.operationId; assert(id);
    for (unsigned i = 0; i < 5000 && (result(id).pending || !app->recovery.delivered); ++i) step(1000);
    assert(!result(id).pending && result(id).recoveryResult.outcome == Rtu::RecoveryOutcome::RECOVERED);
    assert(host(app).release(app, id) == Probe::Action::OK);
    // Explicit application late-response guard is retained by recovery.
    while (hardware.time <= app->recoveryGuardUntilUs) step(100);
    assert(app->owner.commissioningOwned());
}
void changeCharacter() {
    hardware.txCharacterUs = (1000000 * bitsPerCharacter(app->serial.active.format) + app->serial.active.baud - 1) /
        app->serial.active.baud;
}

void prerequisitesAndExclusiveAdmission() {
    fresh(); configuration(); const auto initial = hardware.writes;
    assert(command(Kind::BEGIN) == Probe::Action::UNAVAILABLE && hardware.writes == initial);
    // Standalone 18: the console route is communicationSession; same refusal and view.
    Probe::CommunicationCommand direct; direct.kind = Kind::BEGIN; direct.request = baudRequest();
    Probe::CommunicationView viewed;
    auto refused = communicationSession(&direct, viewed);
    assert(!refused && refused.detail == static_cast<int32_t>(Probe::Action::UNAVAILABLE) && hardware.writes == initial);
    assert(communicationSession(nullptr, viewed) && !app->owner.commissioningOwned());
    auto* started = app; app = nullptr;
    refused = communicationSession(nullptr, viewed);
    assert(!refused && refused.detail == static_cast<int32_t>(Probe::Action::UNAVAILABLE));
    app = started;
    qualify(baudRequest());
    auto invalid = baudRequest(); invalid.baud = static_cast<ESS::BaudRateCode>(99);
    // A request other than the stated one is refused and consumes the statement.
    assert(command(Kind::BEGIN, invalid) == Probe::Action::UNAVAILABLE && !app->owner.commissioningOwned());
    assert(!app->communicationFacts.present && hardware.writes == initial);
    qualify(baudRequest());
    Probe::MonitorSettings settings; settings.enabled = true; settings.count = 1; settings.intervalMs = 100;
    Probe::MonitorSnapshot monitoring;
    assert(host(app).monitor(app, &settings, monitoring) == Probe::Action::OK);
    assert(command(Kind::BEGIN) == Probe::Action::BUSY);
    settings.enabled = false; assert(host(app).monitor(app, &settings, monitoring) == Probe::Action::OK);
    uint32_t id = 0; assert(host(app).startProbe(app, 2, 1, id) == Probe::Action::OK);
    assert(command(Kind::BEGIN) == Probe::Action::BUSY && app->owner.pending());
    assert(host(app).cancel(app, id) == Probe::Action::OK); pump();
    begin(); uint32_t unchanged = 123;
    assert(host(app).startProbe(app, 3, 1, unchanged) == Probe::Action::BUSY);
    assert(host(app).startTypedRead(app, 3, 1, ESS::ReadKind::CONFIG, unchanged) == Probe::Action::BUSY);
    MotorControlRS::ActionRequest stop; stop.kind = MotorControlRS::ActionKind::STOP;
    assert(host(app).startAction(app, 3, 1, stop, unchanged) == Probe::Action::BUSY);
    ESS::DriverRequest driver;
    assert(host(app).startDriver(app, 3, 1, ESS::DriverKind::READ, driver, unchanged) == Probe::Action::BUSY);
    settings.enabled = true; assert(host(app).monitor(app, &settings, monitoring) == Probe::Action::BUSY);
    Probe::HostRequest serial; serial.tuple.baud = 9600; Probe::HostSnapshot snapshot;
    assert(host(app).hostSerial(app, &serial, snapshot) == Probe::Action::BUSY);
    assert(unchanged == 123 && hardware.writes == initial);
    assert(command(Kind::FINISH) == Probe::Action::BUSY);
}

void storedReadbackAndKnownRestoration() {
    fresh(); configuration(); begin(); const unsigned count = hardware.writes;
    reply(); assert(app->commissioning.effects && !app->commissioning.observedActiveKnown);
    assert(app->commissioning.restart == ESS::CommunicationRequirement::REQUIRED);
    assert(command(Kind::FINISH) == Probe::Action::RECOVERY_REQUIRED);
    assert(command(Kind::CONFIRM_REQUESTED) == Probe::Action::INVALID);
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::OK); reply(words({1}));
    assert(app->commissioning.readbackKnown && app->commissioning.readback == 1);
    assert(app->commissioning.observedActiveKnown && app->commissioning.observedActiveSerial.baud == 115200);
    assert(app->commissioning.requestedSerial.baud == 38400 && app->commissioning.activationUnknown);
    assert(hardware.writes == count + 2 && command(Kind::FINISH) == Probe::Action::OK);
    assert(!app->owner.commissioningOwned());
    uint32_t probeId = 0; assert(host(app).startProbe(app, 4, 1, probeId) == Probe::Action::OK);
    assert(app->owner.pending());
}

void lostAcknowledgementRecoveryNoReplay() {
    fresh(); configuration(); begin(); waitTx(); const auto count = hardware.writes;
    for (unsigned i = 0; i < 100000 && app->commissioningRequest.owner; ++i) step();
    assert(!app->commissioningRequest.owner && app->commissioning.uncertain);
    const auto before = app->commissioning.beforeSerial;
    const auto requested = app->commissioning.requestedSerial;
    assert(command(Kind::FINISH) == Probe::Action::RECOVERY_REQUIRED);
    recoverHost(); pump();
    assert(hardware.writes == count && app->commissioning.beforeSerial.baud == before.baud &&
        app->commissioning.requestedSerial.baud == requested.baud && app->commissioning.uncertain);
    assert(command(Kind::FINISH) == Probe::Action::RECOVERY_REQUIRED);
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::OK); reply(words({1}));
    assert(app->commissioning.writeOutcome == ESS::CommunicationOutcome::TRANSPORT_ERROR);
    assert(command(Kind::FINISH) == Probe::Action::OK && hardware.writes == count + 1);
}

void failedHostSelectionAndRestore() {
    fresh(); configuration(); begin(); reply(); const unsigned count = hardware.writes;
    hardware.configFailCalls = {hardware.configCalls + 1, hardware.configCalls + 2};
    assert(command(Kind::SELECT_REQUESTED) == Probe::Action::FAILED);
    assert(app->serial.blocked && !app->serial.activeKnown && app->owner.configurationOwned());
    assert(command(Kind::FINISH) == Probe::Action::RECOVERY_REQUIRED);
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::RECOVERY_REQUIRED);
    hardware.configFailCalls = {hardware.configCalls + 1, hardware.configCalls + 2};
    assert(command(Kind::SELECT_BEFORE) == Probe::Action::FAILED);
    assert(app->owner.commissioningOwned() && app->commissioning.requestedSerial.baud == 38400);
    hardware.configFailCalls.clear(); assert(command(Kind::SELECT_BEFORE) == Probe::Action::OK);
    assert(app->serial.activeKnown && app->owner.commissioningOwned() && hardware.writes == count);
    assert(command(Kind::FINISH) == Probe::Action::RECOVERY_REQUIRED);
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::OK); reply(words({1}));
    assert(command(Kind::FINISH) == Probe::Action::OK);
}

void mismatchedReadbackAndExplicitSecondCandidate() {
    fresh(); configuration(); begin(); reply();
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::OK); reply(words({0}));
    assert(app->commissioning.outcome == ESS::CommunicationOutcome::READBACK_MISMATCH);
    assert(app->commissioning.readback == 0 && app->commissioning.uncertain);
    // Even a mismatched stored value can establish which interface responded.
    assert(app->commissioning.observedActiveKnown && app->commissioning.observedActiveSerial.baud == 115200);
    assert(command(Kind::SELECT_REQUESTED) == Probe::Action::OK); changeCharacter();
    assert(command(Kind::FINISH) == Probe::Action::RECOVERY_REQUIRED);
    assert(command(Kind::CONFIRM_REQUESTED) == Probe::Action::OK); reply(words({1}));
    assert(app->commissioning.observedActiveSerial.baud == 38400 && app->commissioning.confirmations == 2);
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::INVALID);
    assert(command(Kind::FINISH) == Probe::Action::OK);
}

void oldAndNewAddressExpectations() {
    fresh(); configuration(); auto request = baudRequest(); request.field = ESS::CommunicationField::ADDRESS; request.address = 2;
    begin(request); reply();
    assert(app->commissioning.writeOutcome == ESS::CommunicationOutcome::ADDRESS_ACK_UNRESOLVED);
    assert(app->commissioning.save == ESS::CommunicationRequirement::REQUIRED);
    assert(command(Kind::CONFIRM_REQUESTED) == Probe::Action::OK); reply(words({2}, 1));
    assert(!app->commissioning.observedActiveKnown && app->owner.needsRecovery());
    assert(command(Kind::FINISH) == Probe::Action::RECOVERY_REQUIRED);
    recoverHost(); assert(command(Kind::CONFIRM_REQUESTED) == Probe::Action::OK); reply(words({2}, 2));
    assert(app->commissioning.observedActiveTarget.address == 2 && app->commissioning.beforeTarget.address == 1);
    assert(command(Kind::FINISH) == Probe::Action::OK && app->axis.target.address == 2 && app->address == 2);
    Probe::Snapshot snapshot; host(app).snapshot(app, snapshot); assert(snapshot.address == 2);
    Serial.input = "@99 probe\n";
    for (unsigned i = 0; i < 1000 && !Serial.input.empty(); ++i) step();
    const auto* probe = findRecord(*app, app->latestOperationId);
    assert(probe && probe->address == 2);
    assert(host(app).cancel(app, probe->operationId) == Probe::Action::OK); pump();
    Probe::MonitorSettings settings; settings.enabled = true; settings.count = 1; settings.intervalMs = 100;
    Probe::MonitorSnapshot monitoring;
    assert(host(app).monitor(app, &settings, monitoring) == Probe::Action::OK);
    for (unsigned i = 0; i < 1000 && !app->records[REQUEST_CAPACITY].operationId; ++i) step();
    const auto& monitored = app->records[REQUEST_CAPACITY];
    assert(monitored.operationId && monitored.address == 2 && monitored.read.target.address == 2);
}

// Owner session 4 (D1, 10 December 2026): after a finish moved the selected
// drive from listed address 1 to unlisted 20, `wiring` kept address 1's BOARD
// sources but had no board row for 20. The moved drive now starts from its new
// address's entry (UNKNOWN without one), as after useaddr. A baud change keeps
// the declarations, including a host override.
void addressChangeRestartsWiring() {
    using MotorControlRS::InputWiring;
    fresh(true); configuration();
    Probe::WiringSnapshot view; assert(copyWiring(view));
    assert(view.target.address == 1 && view.board.listed && view.inputSources[0] == WiringSource::BOARD);
    auto request = baudRequest(); request.field = ESS::CommunicationField::ADDRESS; request.address = 20;
    begin(request); reply();
    assert(command(Kind::CONFIRM_REQUESTED, request) == Probe::Action::OK); reply(words({20}, 20));
    assert(command(Kind::FINISH, request) == Probe::Action::OK && app->axis.target.address == 20);
    assert(copyWiring(view) && view.target.address == 20 && !view.board.listed);
    for (uint8_t i = 0; i < 4; ++i)
        assert(view.inputs[i] == InputWiring::UNKNOWN && view.inputSources[i] == WiringSource::APPLICATION_DEFAULT);
    for (uint8_t i = 0; i < 2; ++i)
        assert(view.outputs[i] == InputWiring::UNKNOWN && view.outputSources[i] == WiringSource::APPLICATION_DEFAULT);

    fresh(true); configuration();
    assert(declareWiring(3, InputWiring::UNCONNECTED));
    begin(); reply();
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::OK); reply(words({1}));
    assert(command(Kind::FINISH) == Probe::Action::OK && app->axis.target.address == 1);
    assert(copyWiring(view) && view.board.listed && view.inputs[3] == InputWiring::UNCONNECTED);
    assert(view.inputSources[3] == WiringSource::HOST && view.inputSources[0] == WiringSource::BOARD);
}

void unsentWriteDoesNotApproveChangedHost() {
    fresh(); configuration(); begin(); const auto count = hardware.writes;
    assert(app->owner.cancel(app->commissioningRequest, hardware.time) == Rtu::Cancel::CANCELLED); pump();
    assert(!app->commissioning.effects && app->commissioning.execution == MotorControlRS::ActionExecution::NOT_TRANSMITTED);
    assert(command(Kind::SELECT_REQUESTED) == Probe::Action::OK);
    assert(command(Kind::FINISH) == Probe::Action::RECOVERY_REQUIRED && app->owner.commissioningOwned());
    assert(command(Kind::SELECT_BEFORE) == Probe::Action::OK);
    assert(command(Kind::FINISH) == Probe::Action::OK && hardware.writes == count);
}

void staleProbeCannotRestoreConfidence() {
    fresh(); configuration();
    for (char c : std::string("@9 probe\n")) app->console.feed(c);
    const uint32_t id = app->latestOperationId;
    auto* old = findRecord(*app, id); assert(old);
    for (unsigned i = 0; i < 25000 && !app->owner.txAccepted(old->requestId); ++i) {
        advanceHardware(hardware.time + 10); app->owner.service(uart.sample());
    }
    scheduleReply(std::max(hardware.writeStarted + 8 * 87 + 1000, hardware.time + 1000), words({60}));
    for (unsigned i = 0; i < 25000 && !app->owner.result(old->requestId); ++i) {
        advanceHardware(hardware.time + 10); app->owner.service(uart.sample());
    }
    assert(app->owner.result(old->requestId) && !old->observed);
    begin();
    for (unsigned i = 0; i < 25000 && !app->owner.txAccepted(app->commissioningRequest); ++i) {
        advanceHardware(hardware.time + 10); app->owner.service(uart.sample());
    }
    serviceCommissioning(*app, uart.sample()); pump();
    assert(old->delivered && !app->modelKnown && !app->communicationKnown && !app->knownTargets[0]);
    assert(result(id).probe.outcome == Rtu::Outcome::SUCCESS);
}

void rejectedWriteRetainsCandidates() {
    fresh(); configuration(); begin(); reply(crc({1, 0x86, 3}));
    assert(app->commissioning.execution == MotorControlRS::ActionExecution::REJECTED);
    assert(app->commissioning.writeOutcome == ESS::CommunicationOutcome::REPLY_ERROR);
    assert(app->commissioning.effects && !app->commissioning.uncertain);
    unsigned char rejected[sizeof(app->commissioning.writeEvidence)];
    std::memcpy(rejected, &app->commissioning.writeEvidence, sizeof(rejected));
    assert(app->commissioning.beforeSerial.baud == 115200 && app->commissioning.requestedSerial.baud == 38400);
    assert(!app->owner.needsRecovery() && command(Kind::FINISH) == Probe::Action::RECOVERY_REQUIRED);
    const unsigned count = hardware.writes; pump(); assert(hardware.writes == count);
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::OK); reply(words({0}));
    assert(app->commissioning.outcome == ESS::CommunicationOutcome::READBACK_MISMATCH);
    assert(app->commissioning.effects && !app->commissioning.uncertain && app->commissioning.readback == 0);
    assert(app->commissioning.execution == MotorControlRS::ActionExecution::REJECTED);
    assert(!std::memcmp(&app->commissioning.writeEvidence, rejected, sizeof(rejected)));
    assert(command(Kind::FINISH) == Probe::Action::OK && hardware.writes == count + 1);
}

void delayedDeliveryUsesCapturedClosure() {
    fresh(); configuration(); begin(); waitTx();
    const auto request = app->commissioningRequest;
    const unsigned count = hardware.writes;
    scheduleReply(std::max(hardware.writeStarted + 8 * 87 + 1000, hardware.time + 1000), hardware.tx);
    for (unsigned i = 0; i < 25000 && !app->owner.result(request); ++i) {
        advanceHardware(hardware.time + 10); app->owner.service(uart.sample());
    }
    assert(app->owner.result(request) && app->owner.result(request)->outcome == Rtu::Outcome::SUCCESS);
    advanceHardware(app->commissioning.deadlineUs + 1000);
    serviceCommissioning(*app, uart.sample());
    assert(!app->commissioningRequest.owner && app->commissioning.writeOutcome == ESS::CommunicationOutcome::ACKNOWLEDGED);
    assert(app->commissioning.writeEvidence.wire.latestUs <= app->commissioning.deadlineUs);
    assert(app->commissioning.writeEvidence.wire.deliveredUs > app->commissioning.deadlineUs);
    assert(app->owner.commissioningOwned() && hardware.writes == count);
}

void recoveryInvalidatesPriorConfirmation() {
    fresh(); configuration(); begin(); reply();
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::OK); reply(words({1}));
    assert(app->commissioning.observedActiveKnown && app->commissioningConfirmedGeneration);
    const auto prior = app->commissioning.confirmationEvidence[0].wire.latestUs;
    recoverHost();
    assert(app->commissioning.confirmationEvidence[0].wire.latestUs == prior);
    assert(command(Kind::FINISH) == Probe::Action::RECOVERY_REQUIRED);
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::OK); reply(words({1}));
    assert(command(Kind::FINISH) == Probe::Action::OK);
}

void recoveryExcludesUnharvestedConfirmation() {
    fresh(); configuration(); begin(); reply();
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::OK); waitTx();
    const auto request = app->commissioningRequest;
    scheduleReply(std::max(hardware.writeStarted + 8 * 87 + 1000, hardware.time + 1000), words({1}));
    for (unsigned i = 0; i < 25000 && !app->owner.result(request); ++i) {
        advanceHardware(hardware.time + 10); app->owner.service(uart.sample());
    }
    assert(app->owner.result(request) && !app->commissioning.observedActiveKnown);
    recoverHost();
    assert(app->commissioning.observedActiveKnown); // Historical successful reply survives.
    assert(command(Kind::FINISH) == Probe::Action::RECOVERY_REQUIRED);
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::OK); reply(words({1}));
    assert(command(Kind::FINISH) == Probe::Action::OK);
}

void unchangedHostSelectionPreservesConfirmation() {
    fresh(); configuration(); begin(); reply();
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::OK); reply(words({1}));
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::OK); reply(words({1}));
    assert(app->commissioning.confirmations == 2);
    const auto generation = app->serial.generation;
    const auto writes = hardware.writes;
    const auto configurations = hardware.configCalls;
    assert(app->commissioningConfirmedGeneration == generation);
    assert(command(Kind::SELECT_BEFORE) == Probe::Action::OK);
    assert(app->serial.generation == generation && hardware.configCalls == configurations);
    assert(app->commissioningConfirmedGeneration == generation);
    assert(command(Kind::FINISH) == Probe::Action::OK && hardware.writes == writes);
}

void confirmationWaitsForRecoveryQuarantine() {
    fresh(); configuration(); begin(); reply();
    uint32_t id = 0;
    assert(host(app).recover(app, 77, id) == Probe::Action::OK);
    const auto guard = app->recoveryGuardUntilUs;
    const auto writes = hardware.writes;
    while (hardware.time + 100 < guard) {
        assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::RECOVERY_REQUIRED);
        step(100);
    }
    assert(!app->commissioning.confirmations && hardware.writes == writes);
    for (unsigned i = 0; i < 10000 && !app->owner.recoveryResult(app->recovery.id); ++i) step();
    assert(hardware.time >= guard);
    assert(app->owner.recoveryResult(app->recovery.id)->outcome == Rtu::RecoveryOutcome::RECOVERED);
    assert(command(Kind::CONFIRM_BEFORE) == Probe::Action::OK); reply(words({1}));
    assert(command(Kind::FINISH) == Probe::Action::OK);
}

// Wired bench 17 audit: a begin admitted just inside the facts' 60 s age is
// handed to the runner only before they expire; still queued at the expiry,
// its write ends unsent and the session finishes without a write.
void beginNotDispatchedAfterFactsExpire() {
    fresh(); configuration(); qualify(baudRequest());
    const auto expires = app->communicationFacts.installedUs + Probe::COMMISSIONING_FACTS_MAX_AGE_US;
    // Advance the sample clock without a service turn (loop() idles about 1 ms).
    const auto until = [](uint64_t at) { advanceHardware(hardware.time + (at - uart.sample())); };
    until(expires - 100);
    const auto writes = hardware.writes; const auto serial = app->serial.generation;
    assert(command(Kind::BEGIN) == Probe::Action::OK && app->commissioningRequest.owner); // Valid at begin.
    until(expires); pump();
    assert(hardware.writes == writes && !app->commissioningRequest.owner && app->serial.generation == serial);
    assert(!app->commissioning.effects && app->commissioning.execution == MotorControlRS::ActionExecution::NOT_TRANSMITTED);
    assert(command(Kind::FINISH) == Probe::Action::OK && !app->owner.commissioningOwned() && hardware.writes == writes);
}
// Wired bench 17 item 1: one exact stated request, bound and age-limited,
// consumed by one begin; nothing is inferred from a register.
void statedFactsBindingAndConsumption() {
    fresh(); configuration(); const auto count = hardware.writes;
    Probe::CommunicationFactsView view;
    auto address = baudRequest(); address.field = ESS::CommunicationField::ADDRESS; address.address = 20;
    Probe::CommunicationFactsCommand c; c.action = Probe::FactsAction::INSTALL; c.request = address;
    c.stationary = c.effects = c.routeBack = true;
    assert(host(app).communicationFacts(app, c, view).result == Probe::Action::INVALID && !view.facts.present); // dip-off missing.
    c.request = baudRequest(); c.dipOff = true;
    assert(host(app).communicationFacts(app, c, view).result == Probe::Action::INVALID); // dip-off not applicable.
    qualify(baudRequest());
    auto other = baudRequest(); other.baud = ESS::BaudRateCode::BAUD_9600;
    assert(command(Kind::BEGIN, other) == Probe::Action::UNAVAILABLE && !app->communicationFacts.present);
    assert(!app->owner.commissioningOwned() && hardware.writes == count);
    qualify(baudRequest());
    step(static_cast<uint32_t>(Probe::COMMISSIONING_FACTS_MAX_AGE_US + 1000));
    assert(stateFacts(Probe::FactsAction::INSPECT, baudRequest(), view).result == Probe::Action::OK &&
        view.validity == Probe::FactsValidity::EXPIRED);
    assert(command(Kind::BEGIN) == Probe::Action::UNAVAILABLE && hardware.writes == count);
    configuration(); const auto reads = hardware.writes; qualify(baudRequest());
    for (char ch : std::string("@88 recover\n")) app->console.feed(ch);
    const uint32_t id = app->recovery.operationId; assert(id);
    assert(stateFacts(Probe::FactsAction::INSPECT, baudRequest(), view).result == Probe::Action::OK &&
        view.validity == Probe::FactsValidity::BINDING_CHANGED);
    for (unsigned i = 0; i < 5000 && (result(id).pending || !app->recovery.delivered); ++i) step(1000);
    assert(host(app).release(app, id) == Probe::Action::OK);
    while (hardware.time <= app->recoveryGuardUntilUs) step(100);
    configuration(); qualify(baudRequest());
    invalidateDriverAssumptions(*app, 1, UINT32_MAX, hardware.time);
    assert(stateFacts(Probe::FactsAction::INSPECT, baudRequest(), view).result == Probe::Action::OK &&
        view.validity == Probe::FactsValidity::CONFIGURATION_CHANGED);
    assert(command(Kind::BEGIN) == Probe::Action::UNAVAILABLE && hardware.writes > reads);
    configuration(); qualify(baudRequest());
    assert(stateFacts(Probe::FactsAction::REVOKE, baudRequest(), view).result == Probe::Action::OK && !view.facts.present);
    const auto revoked = hardware.writes;
    assert(command(Kind::BEGIN) == Probe::Action::UNAVAILABLE && hardware.writes == revoked);
    begin(); assert(!app->communicationFacts.present && app->commissioningPrerequisites.routeBackQualified);
    assert(stateFacts(Probe::FactsAction::INSTALL, baudRequest(), view).result == Probe::Action::BUSY); // Lease held.
}
// Audit F5: a parsed begin takes the statement before any refusal; preview leaves it.
void factsConsumedByAnyBegin() {
    fresh(); configuration(); qualify(baudRequest());
    Probe::CommunicationFactsView view;
    assert(command(Kind::PREVIEW) == Probe::Action::OK && app->communicationFacts.present);
    Probe::MonitorSettings settings; settings.enabled = true; settings.count = 1; settings.intervalMs = 100;
    Probe::MonitorSnapshot monitoring;
    assert(host(app).monitor(app, &settings, monitoring) == Probe::Action::OK);
    assert(command(Kind::BEGIN) == Probe::Action::BUSY && !app->communicationFacts.present);
    settings.enabled = false; assert(host(app).monitor(app, &settings, monitoring) == Probe::Action::OK);
    pump(); configuration(); const auto count = hardware.writes;
    assert(command(Kind::BEGIN) == Probe::Action::UNAVAILABLE && hardware.writes == count);
    assert(!app->owner.commissioningOwned() && !app->commissioningRequest.owner);
    begin(); assert(app->commissioningRequest.owner);
    assert(stateFacts(Probe::FactsAction::INSTALL, baudRequest(), view).result == Probe::Action::BUSY); // Lease held.
}
}
int main() {
    prerequisitesAndExclusiveAdmission(); storedReadbackAndKnownRestoration();
    lostAcknowledgementRecoveryNoReplay(); failedHostSelectionAndRestore();
    mismatchedReadbackAndExplicitSecondCandidate(); oldAndNewAddressExpectations();
    addressChangeRestartsWiring(); unsentWriteDoesNotApproveChangedHost(); staleProbeCannotRestoreConfidence();
    rejectedWriteRetainsCandidates(); delayedDeliveryUsesCapturedClosure();
    recoveryInvalidatesPriorConfirmation();
    recoveryExcludesUnharvestedConfirmation();
    unchangedHostSelectionPreservesConfirmation();
    confirmationWaitsForRecoveryQuarantine();
    statedFactsBindingAndConsumption(); factsConsumedByAnyBegin(); beginNotDispatchedAfterFactsExpire();
}
