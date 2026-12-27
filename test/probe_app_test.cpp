// SPDX-License-Identifier: MIT
// Exercise actual setup/loop and callbacks. Fakes supply SDK/wire/USB evidence.
#include "../examples/probe_cli/ProbeApp.cpp"
#include "fakes/esp32_uart/UsbConsoleFixture.h"
#include "../examples/probe_cli/ArduinoPlatform.cpp"
#include "../examples/probe_cli/main.cpp"
#include "../examples/probe_cli/StateCache.h"
#include "TestCrc.h"
#include <cassert>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <vector>

namespace {
const std::vector<uint8_t> REPLY = {1, 3, 2, 0, 0x3C, 0xB8, 0x55};
void fresh(uint32_t maximumAgeMs = 0, uint32_t enableWaitMs = ENABLE_WAIT_DEFAULT_MS) {
    if (app) { app->~App(); std::free(app); app = nullptr; }
    uart.~Esp32S3Uart(); new (&uart) Esp32S3Uart;
#if MOTORCONTROLRS_LOAD_FIXTURE
    loadFixture.~Esp32Load(); new (&loadFixture) Esp32Load;
    fixtureReady = false; nextServiceUs = 0;
#endif
    resetHardware(); resetUsbConsole(); platformReady = false; writeResponseConfirmed = false;
    ApplicationOptions options; options.observationMaxAgeMs = maximumAgeMs; options.enableWaitMs = enableWaitMs;
    assert(beginApplication({Board::kRs485TxPin, Board::kRs485RxPin, Board::kRs485DeRePin,
        Board::kRs485DeReActiveHigh}, false, options)); // The fixture exercises unconfirmed FC06 echo.
    assert(app && uart.ready() && app->owner.valid() && hardware.writes == 0);
    assert(!writeResponseConfirmed);
    assert(usbHardware.installs == 1 && usbHardware.config.tx_buffer_size == 1024);
    hardware.txCharacterUs = 87;
}
void step(uint32_t us = 10) { advanceHardware(hardware.time + us); loop(); }
void pump(unsigned loops = 64) { for (unsigned i = 0; i < loops; ++i) step(); }
void contains(const char* value) {
    if (Serial.output.find(value) == std::string::npos)
        std::fprintf(stderr, "Missing [%s] in output [%s]\n", value, Serial.output.c_str());
    assert(Serial.output.find(value) != std::string::npos);
}
std::size_t occurrences(const std::string& text, const std::string& value) {
    std::size_t count = 0, at = 0;
    while ((at = text.find(value, at)) != std::string::npos) { ++count; at += value.size(); }
    return count;
}
void command(const char* text) {
    Serial.input = text; Serial.output.clear();
    for (unsigned i = 0; i < 500 && !Serial.input.empty(); ++i) step();
    assert(Serial.input.empty()); pump();
}
Probe::ResultView view(uint32_t operation) {
    Probe::ResultView result;
    assert(host(app).result(app, operation, result)); return result;
}
uint32_t admit(uint32_t commandId = 1, uint8_t address = 1) {
    const std::string line = "@" + std::to_string(commandId) + " probe " + std::to_string(address) + "\n";
    command(line.c_str()); contains("\"result\":\"accepted\"");
    Probe::ResultView admitted;
    assert(host(app).result(app, 0, admitted) && admitted.operationId);
    return admitted.operationId;
}
void startTx(unsigned beforeWrites) {
    for (unsigned i = 0; i < 1000 && hardware.writes == beforeWrites; ++i) step();
    assert(hardware.writes == beforeWrites + 1);
}
void reply(uint32_t operation, unsigned beforeWrites, const std::vector<uint8_t>& bytes = REPLY) {
    startTx(beforeWrites);
    scheduleReply(std::max(hardware.writeStarted + 8 * 87 + 1000, hardware.time + 1000), bytes);
    for (unsigned i = 0; i < 25000 && view(operation).pending; ++i) step();
    assert(!view(operation).pending); pump();
}
void timerCapture() { if (!uart.stats().timer) assert(uart.startCapture(20, timing().holdUs)); }

void testSuccessfulProbeAndReset() {
    fresh(); command("@1 probe 1\n");
    contains("\"result\":\"accepted\""); contains("\"operation_id\":1");
    reply(1, 0); contains("\"type\":\"probe\""); contains("\"raw_model\":60");
    assert(app->known && app->ok && hardware.writes == 1);
    assert(view(1).probe.outcome == Rtu::Outcome::SUCCESS);
    Probe::Snapshot cached; snapshot(app, cached); snapshot(app, cached);
    assert(cached.retained == 1 && cached.reserved == 0 && cached.deadlineUs == 0);
    command("@2 stats reset\n"); contains("\"result\":\"done\"");
    assert(app->runner.stats().started == 0 && app->ok);
    command("@3 status\n"); contains("\"codec\":\"OK\""); contains("\"transmit_enabled\":false");
    command("@4 result 1\n"); contains("\"operation_id\":1"); contains("\"raw_model\":60");
    assert(hardware.writes == 1);
}
void testCheckedExceptionAndParserRejection() {
    fresh(); const uint32_t operation = admit();
    reply(operation, 0, {1, 0x83, 2, 0xC0, 0xF1});
    assert(view(operation).probe.outcome == Rtu::Outcome::DEVICE_REJECTED);
    assert(app->known && !app->ok && !app->owner.needsRecovery());
    Probe::Snapshot failed; snapshot(app, failed);
    assert(!failed.modelKnown && failed.modelOperationId == 0 && failed.deliveredUs == 0);
    command("@2 status\n"); contains("\"codec\":\"EXCEPTION\""); contains("\"recovery_required\":false");
    fresh(); const uint32_t corrupt = admit();
    reply(corrupt, 0, {1, 3, 2, 0, 0x3C, 0xB8, 0x54});
    assert(view(corrupt).probe.outcome == Rtu::Outcome::INVALID_REPLY);
    assert(!app->ok && app->owner.needsRecovery());
    command("@3 stats reset\n"); assert(app->owner.needsRecovery());
    command("@4 probe\n"); contains("\"result\":\"recovery_required\"");
    assert(hardware.writes == 1);
    command("@5 result 1\n"); contains("\"codec\":\"CRC_ERROR\"");
}
void testActiveConsoleAndBoundedInputOutput() {
    fresh(); const uint32_t operation = admit(); startTx(0);
    assert(app->owner.active() && app->runner.transmitEnabled());
    const std::string text = "@2 status\n@3 health\n@4 drv\n@5 stats\n";
    Serial.input = text; Serial.output.clear(); const uint64_t before = hardware.time;
    step(); assert(text.size() - Serial.input.size() <= 32);
    assert(!Serial.input.empty() && hardware.time - before < 1000);
    for (unsigned i = 0; i < 100 && !Serial.input.empty(); ++i) step();
    assert(Serial.input.empty() && app->owner.active() && Serial.maxWriteSize <= 64);
    scheduleReply(hardware.writeStarted + 8 * 87 + 1000, REPLY);
    for (unsigned i = 0; i < 1000 && view(operation).pending; ++i) step();
    assert(!view(operation).pending); pump();
    contains("\"command\":\"status\""); contains("\"command\":\"health\"");
    assert(hardware.writes == 1 && view(operation).probe.outcome == Rtu::Outcome::SUCCESS);
}
void testQueuePressureAndQueuedCancellation() {
    fresh(); const uint32_t active = admit(); startTx(0); uint32_t queued[4];
    for (unsigned i = 0; i < 4; ++i) queued[i] = admit(i + 2);
    uint32_t rejected = 0xA55A;
    assert(probe(app, 7, 1, rejected) == Probe::Action::QUEUE_FULL && rejected == 0xA55A);
    assert(app->owner.pending() == 4 && hardware.writes == 1);
    const std::string cancelLine = "@8 cancel " + std::to_string(queued[1]) + "\n";
    command(cancelLine.c_str()); contains("\"result\":\"done\"");
    assert(view(queued[1]).probe.outcome == Rtu::Outcome::CANCELLED);
    assert(view(queued[1]).probe.transport.txAccepted == 0 && hardware.writes == 1);
    command("@9 recover\n"); contains("\"result\":\"accepted\"");
    for (unsigned i = 0; i < 4; ++i) assert(!view(queued[i]).pending);
    for (unsigned i = 0; i < 80000 && app->owner.recovering(); ++i) step();
    assert(!app->owner.recovering() && !view(active).pending && hardware.writes == 1);
}
void testOutputBackpressureKeepsTransportAndTerminal() {
    fresh(); timerCapture(); Serial.writeCapacity = 0; Serial.input = "@10 probe\n";
    const auto writesBeforePressure = Serial.writeCalls;
    Serial.output.clear();
    for (unsigned i = 0; i < 1000 && !Serial.input.empty(); ++i) step();
    assert(Serial.input.empty()); startTx(0);
    scheduleReply(hardware.writeStarted + 8 * 87 + 1000, REPLY);
    for (unsigned i = 0; i < 1000 && view(1).pending; ++i) step();
    assert(!view(1).pending && app->ok && Serial.output.empty() && Serial.writeCalls == writesBeforePressure);
    const Probe::ResultView retained = view(1); pump();
    assert(view(1).probe.transport.endedUs == retained.probe.transport.endedUs);
    usbHardware.syntheticPartialWrites = true; // Defensive injection; SDK normally returns all-or-zero.
    Serial.writeCapacity = 4096; Serial.writeLimit = 7; pump(1000);
    contains("\"result\":\"accepted\""); contains("\"type\":\"probe\"");
    assert(occurrences(Serial.output, "\"type\":\"probe\"") == 1);
    assert(Serial.maxWriteSize <= 64 && hardware.writes == 1);
    command("@11 result 1\n"); contains("\"raw_model\":60");
}
void testOutputTurnDrainsSeveralLinesWithinBudget() {
    fresh(); pump(); Serial.output.clear(); Serial.maxWriteSize = 0;
    const std::string lines[3] = {std::string(700, 'a'), std::string(30, 'b'), std::string(900, 'c')};
    for (const auto& line : lines) assert(emit(app, line.data(), line.size()));
    const std::string all = lines[0] + '\n' + lines[1] + '\n' + lines[2] + '\n';
    // One turn offers 1024 bytes in writes of at most 64, across a short line tail.
    drainOutput(*app);
    assert(Serial.output == all.substr(0, 1024) && Serial.maxWriteSize <= 64);
    assert(app->outputCount == 1 && app->outputShortWrites == 0);
    // An all-or-nothing refusal ends the turn and keeps the line offset.
    Serial.writeCapacity = 40; Serial.consumeCapacity = true; drainOutput(*app);
    assert(Serial.output.size() == 1024 && app->outputShortWrites == 1 && app->outputCount == 1);
    // A positive short write after progress also ends the turn at the next unsent byte.
    usbHardware.syntheticPartialWrites = true; Serial.writeCapacity = 100; drainOutput(*app);
    assert(Serial.output == all.substr(0, 1124) && app->outputShortWrites == 2);
    usbHardware.syntheticPartialWrites = false; Serial.consumeCapacity = false; Serial.writeCapacity = 4096;
    drainOutput(*app);
    assert(Serial.output == all && app->outputCount == 0 && Serial.maxWriteSize <= 64);
}
void testFullRetainedResultsAndIndependentRecovery() {
    fresh();
    for (unsigned i = 0; i < 8; ++i) {
        const unsigned writes = hardware.writes; const uint32_t operation = admit(i + 1);
        reply(operation, writes);
    }
    uint32_t rejected = 0x1234;
    assert(probe(app, 9, 1, rejected) == Probe::Action::RESULTS_FULL && rejected == 0x1234);
    command("@10 recover\n"); contains("\"result\":\"accepted\"");
    for (unsigned i = 0; i < 80000 && app->owner.recovering(); ++i) step();
    assert(!app->owner.recovering()); pump(); contains("\"type\":\"recovery\"");
    for (unsigned i = 1; i <= 8; ++i) assert(view(i).probe.outcome == Rtu::Outcome::SUCCESS);
    assert(hardware.writes == 8);
    command("@11 release 1\n"); contains("\"result\":\"done\"");
    command("@12 probe\n"); contains("\"result\":\"accepted\"");
    command("@13 cancel\n");
    for (unsigned i = 0; i < 1000 && app->owner.active(); ++i) step();
}
void testSaturatedUsbDoesNotBlockCancellation() {
    fresh(); timerCapture(); const uint32_t operation = admit(); startTx(0);
    Serial.writeCapacity = 0; Serial.output.clear(); Serial.input.clear();
    for (unsigned i = 2; i < 15; ++i) Serial.input += "@" + std::to_string(i) + " status\n";
    Serial.input += "@99 cancel " + std::to_string(operation) + "\n";
    Serial.input += "@100 probe\n"; // Full output cannot admit another bus request.
    for (unsigned i = 0; i < 1000 && !Serial.input.empty(); ++i) step();
    assert(Serial.input.empty());
    assert(findRecord(*app, operation)->cancelContinuation && view(operation).pending);
    // Cancelling this transmitted read ends no wire transaction. Its checked
    // reply still settles while USB is blocked, without forcing recovery.
    scheduleReply(std::max(hardware.writeStarted + 8 * 87 + 1000, hardware.time + 1000), REPLY);
    for (unsigned i = 0; i < 1000 && view(operation).pending; ++i) step();
    assert(!view(operation).pending && view(operation).probe.outcome == Rtu::Outcome::SUCCESS &&
        view(operation).probe.cancellation == Rtu::Cancellation::NONE);
    assert(!app->owner.needsRecovery() && !uart.needsRecovery());
    Probe::ResultView rejected;
    assert(!host(app).result(app, 2, rejected));
    assert(app->console.inputDropped() && hardware.writes == 1);
    assert(app->outputCount == OUTPUT_LINES && app->console.outputPending());
    Serial.writeCapacity = 4096; pump(1000);
    assert(occurrences(Serial.output, "\"type\":\"probe\"") == 1);
}
void testRecoveryWaitsForPhysicalSettlementAndSeparateGuard() {
    fresh(); hardware.txCharacterUs = 0; const uint32_t operation = admit(); startTx(0);
    advanceHardware(hardware.time + 30000); loop(); pump();
    assert(!view(operation).pending && app->runner.transmitEnabled());
    assert(view(operation).probe.transport.reason == Rtu::Reason::TX_TIMEOUT);
    const unsigned resets = hardware.rxResets;
    command("@2 recover\n"); contains("\"result\":\"accepted\"");
    assert(app->owner.recovering() && hardware.de == 1 && hardware.rxResets == resets);
    advanceHardware(hardware.time + RECOVER_US); loop();
    assert(app->owner.recovering() && hardware.rxResets == resets);
    fakeUart.status.txfifo_cnt = 0; fakeUart.fsm_status.st_utx_out = 0;
    for (unsigned i = 0; i < 20 && app->runner.transmitEnabled(); ++i) step(100);
    assert(!app->runner.transmitEnabled() && hardware.de == 0);
    assert(app->recoveryGuardUntilUs >= hardware.deReleasedAt + RECOVER_US);
    const uint64_t guard = app->recoveryGuardUntilUs; pump();
    assert(app->owner.recovering() && hardware.rxResets == resets);
    advanceHardware(guard - 10000); loop();
    assert(app->owner.recovering() && hardware.rxResets == resets);
    advanceHardware(guard + 10000); loop(); pump();
    assert(!app->owner.recovering() && hardware.rxResets == resets + 1 && hardware.writes == 1);
    assert(view(operation).probe.transport.reason == Rtu::Reason::TX_TIMEOUT);
    assert(view(operation).probe.executionUnknown);
}
void testCaptureFaultAndExplicitRecovery() {
    fresh(); hardware.rx.push_back(1); hardware.rx.push_back(3); uint32_t untouched = 77;
    assert(probe(app, 1, 1, untouched) == Probe::Action::RECOVERY_REQUIRED && untouched == 77);
    assert(hardware.writes == 0 && !app->owner.active());
    command("@2 health\n"); contains("\"communication\":\"failed\"");
    const unsigned resets = hardware.rxResets;
    command("@3 recover\n"); contains("\"result\":\"accepted\"");
    for (unsigned i = 0; i < 80000 && app->owner.recovering(); ++i) step();
    assert(!app->owner.recovering() && !uart.needsRecovery() && hardware.rxResets == resets + 1);
    assert(hardware.writes == 0);
}
void testRecoveryExpiryStillSettlesDriverAndRetainsBothResults() {
    fresh(); hardware.txCharacterUs = 0; const uint32_t interrupted = admit(); startTx(0);
    command("@2 recover\n"); const Probe::ResultView admittedRecovery = view(2);
    assert(admittedRecovery.pending && admittedRecovery.recovery);
    const unsigned resets = hardware.rxResets;
    // The platform gate remains shut while physical TX is busy. Deadline expiry
    // must still publish the distinct control result, without a UART reset.
    advanceHardware(hardware.time + 2100000); loop(); pump();
    const auto expired = view(2);
    assert(!expired.pending && expired.recoveryResult.outcome == Rtu::RecoveryOutcome::EXPIRED);
    assert(app->runner.transmitEnabled() && hardware.de == 1 && hardware.rxResets == resets);
    assert(!view(interrupted).pending && view(interrupted).probe.executionUnknown);
    const auto retained = view(interrupted).probe.transport;
    command("@3 release 2\n"); contains("\"result\":\"done\"");
    command("@4 probe\n"); contains("\"result\":\"recovery_required\"");
    assert(hardware.writes == 1);
    fakeUart.status.txfifo_cnt = 0; fakeUart.fsm_status.st_utx_out = 0;
    for (unsigned i = 0; i < 20 && app->runner.transmitEnabled(); ++i) step(100);
    assert(!app->runner.transmitEnabled() && hardware.de == 0 && hardware.rxResets == resets);
    command("@5 recover\n"); contains("\"result\":\"accepted\"");
    for (unsigned i = 0; i < 80000 && app->owner.recovering(); ++i) step();
    assert(!app->owner.recovering() && hardware.rxResets == resets + 1 && hardware.writes == 1);
    assert(view(interrupted).probe.transport.endedUs == retained.endedUs);
    assert(view(interrupted).probe.executionUnknown);
}
void testRetainedTimingDiagnosticsSurviveLaterTransaction() {
    fresh(); const uint32_t first = admit(); reply(first, 0);
    const auto retained = view(first).probe;
    assert(retained.txEndUs && retained.firstRxStartUs > retained.txEndUs);
    assert(retained.txUncertaintyUs && retained.maxRxUncertaintyUs);
    std::vector<uint8_t> other = {2, 3, 2, 0, 61};
    TestCrc::appendCrc(other);
    const uint32_t second = admit(2, 2); reply(second, 1, other);
    assert(view(second).probe.rawModel == 61 && app->address == 2);
    const auto historical = view(first).probe;
    assert(historical.txEndUs == retained.txEndUs && historical.firstRxStartUs == retained.firstRxStartUs);
    assert(historical.txUncertaintyUs == retained.txUncertaintyUs && historical.maxRxUncertaintyUs == retained.maxRxUncertaintyUs);
    assert(historical.rawModel == 60 && historical.rx[0] == 1);
    assert(hardware.writes == 2);
}
void testUnsentCancellationPreservesCachedObservation() {
    fresh(); const uint32_t observed = admit(); reply(observed, 0);
    Probe::Snapshot before; snapshot(app, before);
    // Both complete command lines enter in one bounded input service. Cancellation
    // reaches the queued request before the next owner service can assert DE.
    command("@2 probe\n@3 cancel 2\n");
    const auto cancelled = view(2).probe;
    assert(cancelled.outcome == Rtu::Outcome::CANCELLED && cancelled.transport.txAccepted == 0);
    Probe::Snapshot after; snapshot(app, after);
    assert(after.probeKnown && after.probeOk && after.rawModel == before.rawModel);
    assert(after.observedEarliestUs == before.observedEarliestUs && after.observedLatestUs == before.observedLatestUs);
    assert(after.deliveredUs == before.deliveredUs && after.ageMs >= before.ageMs && hardware.writes == 1);
}
void testRecoveryInvalidationIgnoresOutputAndOccursOnce() {
    fresh(); timerCapture(); const uint32_t observed = admit(); reply(observed, 0);
    assert(app->known && app->ok);
    Serial.writeCapacity = 0; Serial.input = "@2 recover\n";
    for (unsigned i = 0; i < 100 && !Serial.input.empty(); ++i) step();
    assert(Serial.input.empty() && app->owner.recovering());
    for (unsigned i = 3; i < 16; ++i) Serial.input += "@" + std::to_string(i) + " status\n";
    for (unsigned i = 0; i < 1000 && app->owner.recovering(); ++i) step();
    assert(!app->owner.recovering() && !app->known && !app->ok);
    assert(view(observed).probe.outcome == Rtu::Outcome::SUCCESS && hardware.writes == 1);
    Serial.writeCapacity = 4096; pump(1000);
    const uint32_t freshObservation = admit(20); reply(freshObservation, 1);
    assert(app->known && app->ok && app->model == 60);
    pump(); assert(app->known && app->ok); // Unread recovery evidence must not erase newer data.
    assert(!view(2).pending && view(2).recovery);
}
void testDelayedCaptureKeepsObservationAge() {
    fresh(); timerCapture(); const uint32_t operation = admit(); startTx(0);
    scheduleReply(hardware.writeStarted + 8 * 87 + 1000, REPLY);
    advanceHardware(hardware.time + 50000); loop(); pump();
    assert(!view(operation).pending && app->ok); const auto observed = view(operation).probe;
    assert(observed.transport.closureQualified && observed.observedLatestUs < observed.deliveredUs);
    assert(observed.deliveredUs - observed.observedLatestUs > 30000);
    Probe::Snapshot first; snapshot(app, first); assert(first.ageMs >= 30);
    const uint64_t earliest = first.observedEarliestUs, latest = first.observedLatestUs;
    command("@2 status\n"); command("@3 health\n");
    Probe::Snapshot later; snapshot(app, later);
    assert(later.observedEarliestUs == earliest && later.observedLatestUs == latest);
    assert(later.ageMs >= first.ageMs && hardware.writes == 1);
    const unsigned resets = hardware.rxResets; command("@4 recover\n");
    assert(app->owner.recovering() && hardware.rxResets == resets);
    for (unsigned i = 0; i < 80000 && app->owner.recovering(); ++i) step();
    assert(!app->owner.recovering() && hardware.writes == 1);
}
void testLookupReplacesReusedResultView() {
    fresh(); const uint32_t first = admit(); reply(first, 0);
    command("@2 recover\n");
    for (unsigned i = 0; i < 80000 && app->owner.recovering(); ++i) step();
    assert(!app->owner.recovering());
    Probe::ResultView reused;
    assert(host(app).result(app, 2, reused) && reused.recovery && !reused.pending);
    assert(host(app).result(app, first, reused));
    assert(!reused.recovery && !reused.pending && reused.address == 1 && reused.probe.rawModel == 60);
    const Probe::ResultView preserved = reused;
    assert(!host(app).result(app, 0xFFFFFFFF, reused));
    assert(reused.operationId == preserved.operationId && reused.commandId == preserved.commandId);
    assert(reused.recovery == preserved.recovery && reused.pending == preserved.pending);
    assert(reused.probe.rawModel == preserved.probe.rawModel && reused.probe.rx == preserved.probe.rx);
    assert(reused.probe.deliveredUs == preserved.probe.deliveredUs);
    const uint32_t pending = admit(3);
    assert(host(app).result(app, pending, reused));
    assert(!reused.recovery && reused.pending && reused.operationId == pending);
    assert(!reused.probe.codecChecked && reused.probe.transport.reason == Rtu::Reason::NONE);
    assert(reused.probe.rawModel == 0 && reused.probe.tx == nullptr && reused.probe.rx == nullptr);
}
void testExpiredRecoveryDoesNotResetIdleAdapter() {
    fresh(); command("@1 recover\n");
    assert(app->owner.recovering() && !app->runner.busy() && !app->runner.transmitEnabled());
    const unsigned resets = hardware.rxResets;
    advanceHardware(app->recovery.deadlineUs + 10000); loop();
    const auto expired = view(1);
    assert(!expired.pending && expired.recoveryResult.outcome == Rtu::RecoveryOutcome::EXPIRED);
    assert(hardware.rxResets == resets && hardware.writes == 0 && app->owner.needsRecovery());
}
void testBlockedOutputDoesNotBlockNewerCachedObservation() {
    fresh(); timerCapture(); command("@1 probe 1\n@2 probe 2\n");
    assert(view(1).pending && view(2).pending);
    Serial.writeCapacity = 0; Serial.output.clear();
    for (unsigned i = 10; i < 24; ++i) Serial.input += "@" + std::to_string(i) + " status\n";
    for (unsigned i = 0; i < 1000 && !Serial.input.empty(); ++i) step();
    assert(Serial.input.empty() && app->outputCount == OUTPUT_LINES && app->console.outputPending());
    reply(1, 0);
    std::vector<uint8_t> second = {2, 3, 2, 0, 61};
    TestCrc::appendCrc(second);
    reply(2, 1, second);
    assert(view(1).probe.outcome == Rtu::Outcome::SUCCESS && view(2).probe.outcome == Rtu::Outcome::SUCCESS);
    assert(hardware.writes == 2 && app->console.outputPending());
    Probe::Snapshot cached; snapshot(app, cached);
    assert(cached.probeKnown && cached.probeOk && cached.probeAddress == 2 && cached.rawModel == 61);
    assert(cached.modelKnown && cached.modelAddress == 2 && cached.modelOperationId == 2);
    assert(cached.observedEarliestUs == view(2).probe.observedEarliestUs);
    assert(cached.observedLatestUs == view(2).probe.observedLatestUs);
    assert(cached.deliveredUs == 0); // New evidence has not transferred to the console yet.
    Serial.writeCapacity = 4096; pump(1000);
    assert(occurrences(Serial.output, "\"type\":\"probe\"") == 2);
    snapshot(app, cached);
    assert(cached.deliveredUs && cached.deliveredUs == view(2).probe.deliveredUs);
    assert(cached.modelAddress == 2 && cached.modelOperationId == 2);
}
void testSnapshotReportsEarliestActiveAndRecoveryDeadline() {
    fresh(); hardware.txCharacterUs = 0; const uint32_t operation = admit(); startTx(0);
    const uint64_t requestDeadline = app->records[0].deadlineUs;
    command("@2 recover\n");
    assert(app->owner.active() && app->owner.recovering() && view(operation).pending);
    assert(requestDeadline < app->recovery.deadlineUs);
    Probe::Snapshot reused; snapshot(app, reused);
    assert(reused.deadlineUs == requestDeadline);
    fakeUart.status.txfifo_cnt = 0; fakeUart.fsm_status.st_utx_out = 0;
    for (unsigned i = 0; i < 1000 && view(operation).pending; ++i) step();
    assert(!view(operation).pending && app->owner.recovering());
    snapshot(app, reused); assert(reused.deadlineUs == app->recovery.deadlineUs);
    for (unsigned i = 0; i < 80000 && app->owner.recovering(); ++i) step();
    assert(!app->owner.recovering()); snapshot(app, reused); assert(reused.deadlineUs == 0);
}
void checkFailedProbeKeepsValidModelAndAge(const std::vector<uint8_t>& failedReply,
                                         MotorControlRS::Err codecError) {
    fresh(); const uint32_t first = admit(); reply(first, 0);
    Probe::Snapshot before; snapshot(app, before);
    assert(before.probeKnown && before.probeOk && before.modelKnown && before.rawModel == 60);
    assert(before.modelAddress == 1 && before.modelOperationId == first && before.deliveredUs);
    const uint32_t failed = admit(2, 2); reply(failed, 1, failedReply);
    contains("\"raw_model\":null");
    const auto terminal = view(failed).probe;
    assert(terminal.codecChecked && terminal.codec.code == codecError && terminal.rawModel == 0);
    Probe::Snapshot after; snapshot(app, after);
    assert(after.probeKnown && !after.probeOk && after.codecChecked && after.codec.code == codecError);
    assert(after.probeAddress == 2 && after.modelKnown && after.modelAddress == 1);
    assert(after.modelOperationId == first);
    assert(after.rawModel == before.rawModel);
    assert(after.observedEarliestUs == before.observedEarliestUs && after.observedLatestUs == before.observedLatestUs);
    assert(after.deliveredUs == before.deliveredUs && after.ageMs >= before.ageMs);
    assert(view(first).probe.rawModel == 60 && hardware.writes == 2);
    command("@3 status\n"); contains("\"probe_address\":2"); contains("\"model_address\":1");
    contains("\"raw_model\":60");
}
void testCaptureReadUsesOwnerAndPreservesModel() {
    fresh(); timerCapture();
    const uint32_t modelId = admit(); reply(modelId, 0);
    const auto observed = app->observedEarliestUs;
    const auto delivered = app->deliveredUs;
    command("@2 capture-read 1\n"); contains("\"result\":\"accepted\"");
    const uint32_t operation = view(0).operationId;
    assert(view(operation).captureRead && view(operation).pending);
    std::vector<uint8_t> bytes(37, 0); bytes[0] = 1; bytes[1] = 3; bytes[2] = 32;
    for (unsigned i = 0; i < 16; ++i) { bytes[3 + i * 2] = 0x12; bytes[4 + i * 2] = static_cast<uint8_t>(i); }
    const uint16_t crc = TestCrc::modbus(bytes.data(), 35);
    bytes[35] = static_cast<uint8_t>(crc); bytes[36] = static_cast<uint8_t>(crc >> 8);
    reply(operation, 1, bytes);
    assert(hardware.tx[2] == 1 && hardware.tx[3] == 0x30 && hardware.tx[4] == 0 && hardware.tx[5] == 16);
    assert(view(operation).probe.outcome == Rtu::Outcome::SUCCESS && view(operation).probe.rxLength == 37);
    contains("\"type\":\"capture_read\""); contains("\"raw_model\":null");
    contains("\"register_start\":304"); contains("\"register_count\":16");
    assert(app->model == 60 && app->modelOperationId == modelId && app->cacheOperationId == modelId);
    assert(app->observedEarliestUs == observed && app->deliveredUs == delivered && app->ok);
    const auto ended = view(operation).probe.transport.endedUs;
    command(("@3 result " + std::to_string(operation) + "\n").c_str());
    contains("\"capture_read\":true"); contains("\"raw_model\":null");
    assert(view(operation).probe.transport.endedUs == ended && hardware.writes == 2);
    command(("@4 release " + std::to_string(operation) + "\n").c_str());
    Probe::ResultView gone; assert(!lookup(app, operation, gone));
}
void testCaptureReadRejectsMalformedRepliesAndArguments() {
    for (const bool exception : {false, true}) {
        fresh(); timerCapture(); command("@1 capture-read 0\n"); contains("invalid_address");
        command("@2 capture-read 1 16\n"); contains("invalid_arguments");
        assert(hardware.writes == 0 && app->owner.pending() == 0);
        command("@3 capture-read\n"); const uint32_t operation = view(0).operationId;
        reply(operation, 0, exception ? std::vector<uint8_t>{1, 0x83, 2, 0xC0, 0xF1} : REPLY);
        assert(!app->modelKnown && !app->known);
        assert(view(operation).captureRead && view(operation).probe.outcome != Rtu::Outcome::SUCCESS);
        assert(app->owner.needsRecovery() == !exception);
        if (exception) assert(view(operation).probe.outcome == Rtu::Outcome::DEVICE_REJECTED);
        command(("@4 result " + std::to_string(operation) + "\n").c_str());
        contains("\"capture_read\":true"); contains("\"raw_model\":null");
    }
}
// D8 experiment read (wired bench 15 T14): exact 0x003B/2 request through the
// ordinary owner, checked words or a retained exception, and no model refresh.
void testExperimentReadUsesOwnerAndKeepsEvidence() {
    for (unsigned variant = 0; variant < 3; ++variant) {
        fresh(); timerCapture();
        const uint32_t modelId = admit(); reply(modelId, 0);
        command("@2 experiment-read 0\n"); contains("invalid_address");
        command("@2 experiment-read 1 2\n"); contains("invalid_arguments");
        assert(hardware.writes == 1 && app->owner.pending() == 0);
        command("@3 experiment-read 1\n"); contains("\"result\":\"accepted\"");
        const uint32_t operation = view(0).operationId;
        assert(view(operation).experimentRead && !view(operation).captureRead && view(operation).pending);
        command(("@4 result " + std::to_string(operation) + "\n").c_str());
        contains("\"result\":\"pending\""); contains("\"experiment_read\":true");
        const std::vector<uint8_t> words = TestCrc::crc({1, 3, 4, 0, 200, 0, 50});
        const std::vector<uint8_t> exception = TestCrc::crc({1, 0x83, 2});
        const std::vector<uint8_t> wrongCount = TestCrc::crc({1, 3, 2, 0, 200});
        reply(operation, 1, variant == 0 ? words : variant == 1 ? exception : wrongCount);
        const std::vector<uint8_t> expected = TestCrc::crc({1, 3, 0, 0x3B, 0, 2});
        uint8_t built[8]; assert(MotorControlRS::ESS_RS::buildExperimentRead(1, 0x3B, 2, built, 8) == 8);
        assert(std::memcmp(hardware.tx.data(), built, 8) == 0 && std::memcmp(hardware.tx.data(), expected.data(), 8) == 0);
        const auto result = view(operation); const auto& p = result.probe;
        assert(p.experimentRead && !p.captureRead && hardware.writes == 2);
        if (variant == 0) {
            assert(p.outcome == Rtu::Outcome::SUCCESS && p.wordsKnown && p.words[0] == 200 && p.words[1] == 50);
            contains("\"type\":\"experiment_read\""); contains("\"words\":[200,50]"); contains("\"exception_code\":null");
        } else if (variant == 1) {
            assert(p.outcome == Rtu::Outcome::DEVICE_REJECTED && !p.wordsKnown && !app->owner.needsRecovery());
            contains("\"words\":null"); contains("\"exception_code\":2");
        } else {
            assert(p.outcome != Rtu::Outcome::SUCCESS && !p.wordsKnown);
            contains("\"words\":null"); contains("\"exception_code\":null");
        }
        contains("\"register_start\":59"); contains("\"register_count\":2"); contains("\"raw_model\":null");
        contains("\"identity\":\"not_requested\""); contains("\"decision\":\"D8\"");
        // The cached model is untouched: an experiment read is not a probe.
        assert(app->model == 60 && app->modelOperationId == modelId && app->cacheOperationId == modelId);
        command(("@5 result " + std::to_string(operation) + "\n").c_str());
        contains("\"experiment_read\":true"); assert(hardware.writes == 2);
    }
}
void testCheckedExceptionKeepsValidModelAndAge() {
    std::vector<uint8_t> exception = {2, 0x83, 2};
    TestCrc::appendCrc(exception);
    checkFailedProbeKeepsValidModelAndAge(exception, MotorControlRS::Err::EXCEPTION);
}
void testBadCrcKeepsValidModelAndAge() {
    std::vector<uint8_t> corrupt = {2, 3, 2, 0, 0x3C};
    const uint16_t crc = TestCrc::modbus(corrupt.data(), corrupt.size());
    corrupt.push_back(static_cast<uint8_t>(crc)); corrupt.push_back(static_cast<uint8_t>((crc >> 8) ^ 1));
    checkFailedProbeKeepsValidModelAndAge(corrupt, MotorControlRS::Err::CRC_ERROR);
}
void testDelayedHarvestKeepsSuccessIndependentOfLatestFailure() {
    fresh(); timerCapture(); command("@1 probe 1\n@2 probe 2\n");
    // Advance the actual UART and owner while application harvesting is delayed.
    // Result slots retain both completions; their bookkeeping order is unrelated
    // to wire order when released records are reused.
    const auto ownerStep = []() {
        advanceHardware(hardware.time + 10); app->owner.service(uart.sample());
    };
    for (unsigned i = 0; i < 1000 && hardware.writes < 1; ++i) ownerStep();
    assert(hardware.writes == 1);
    scheduleReply(hardware.time + 2000, REPLY);
    for (unsigned i = 0; i < 25000 && view(1).pending; ++i) ownerStep();
    assert(!view(1).pending && !app->records[0].observed);
    for (unsigned i = 0; i < 1000 && hardware.writes < 2; ++i) ownerStep();
    assert(hardware.writes == 2);
    std::vector<uint8_t> exception = {2, 0x83, 2};
    TestCrc::appendCrc(exception);
    scheduleReply(hardware.time + 2000, exception);
    for (unsigned i = 0; i < 25000 && view(2).pending; ++i) ownerStep();
    assert(view(1).probe.outcome == Rtu::Outcome::SUCCESS);
    assert(view(2).probe.outcome == Rtu::Outcome::DEVICE_REJECTED);
    assert(!app->records[1].observed);
    std::swap(app->records[0], app->records[1]);
    deliver(*app);
    Probe::Snapshot cached; snapshot(app, cached);
    assert(cached.probeKnown && !cached.probeOk && cached.probeAddress == 2);
    assert(cached.codecChecked && cached.codec.code == MotorControlRS::Err::EXCEPTION);
    assert(cached.modelKnown && cached.rawModel == 60 && cached.modelAddress == 1 && cached.modelOperationId == 1);
    assert(cached.observedEarliestUs == view(1).probe.observedEarliestUs);
    assert(cached.observedLatestUs == view(1).probe.observedLatestUs);
    assert(cached.deliveredUs && cached.deliveredUs == view(1).probe.deliveredUs);
}
std::vector<uint8_t> registerReply(std::initializer_list<uint16_t> words) {
    std::vector<uint8_t> bytes = {1, 3, static_cast<uint8_t>(words.size() * 2)};
    for (uint16_t word : words) { bytes.push_back(static_cast<uint8_t>(word >> 8)); bytes.push_back(static_cast<uint8_t>(word)); }
    TestCrc::appendCrc(bytes); return bytes;
}
void qualifyActions(uint8_t address = 1) {
    writeResponseConfirmed = true; app->communicationKnown = true;
    app->knownTargets[address / 8] |= static_cast<uint8_t>(1U << (address % 8));
    app->communicationTarget.id = app->communicationTarget.address = address;
    app->communicationTarget.generation = app->bindingGeneration;
}
uint32_t actionAdmission(MotorControlRS::ActionKind kind, uint32_t commandId = 1, uint8_t address = 1) {
    MotorControlRS::ActionRequest request; request.kind = kind;
    if (kind == MotorControlRS::ActionKind::STOP) request.stop.behavior = MotorControlRS::StopBehavior::CONFIGURED_DECELERATION;
    uint32_t operation = 0;
    assert(startAction(app, commandId, address, request, operation) == Probe::Action::OK);
    assert(operation && view(operation).actionContext); return operation;
}
void actionStep(uint32_t operation, const std::vector<uint8_t>& bytes = {}) {
    const uint8_t token = view(operation).actionContext->step;
    const auto* record = findRecord(*app, operation);
    const auto initialAccepted = app->owner.txAccepted(record->requestId);
    const unsigned initialWrites = hardware.writes;
    for (unsigned i = 0; i < 25000 && !app->owner.txAccepted(record->requestId); ++i) step();
    if (app->owner.txAccepted(record->requestId) != 8)
        std::fprintf(stderr, "Action frame unavailable: id=%u token=%u accepted=%zu writes=%u->%u state=%u outcome=%u phase=%u\n",
            operation, token, initialAccepted, initialWrites, hardware.writes, static_cast<unsigned>(record->action.state),
            static_cast<unsigned>(record->action.outcome), static_cast<unsigned>(app->runner.phase()));
    assert(app->owner.txAccepted(record->requestId) == 8);
    const std::vector<uint8_t> response = bytes.empty() ? hardware.tx : bytes;
    scheduleReply(std::max(hardware.writeStarted + 8 * 87 + 1000, hardware.time + 1000), response);
    for (unsigned i = 0; i < 25000 && view(operation).pending && view(operation).actionContext->step == token; ++i) step();
    assert(!view(operation).pending || view(operation).actionContext->step != token);
}
void testActionGateAndSeparateAcknowledgement() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); ActionRequest request; uint32_t id = 123;
    assert(startAction(app, 1, 1, request, id) == Probe::Action::UNAVAILABLE);
    assert(id == 123 && hardware.writes == 0 && app->owner.pending() == 0);
    qualifyActions(); const uint32_t operation = actionAdmission(ActionKind::ENABLE);
    assert(axisReserved(*app, 1));
    assert(startAction(app, 2, 1, request, id) == Probe::Action::AXIS_CONFLICT && id == 123);
    actionStep(operation);
    assert(view(operation).actionContext->execution == ActionExecution::ACKNOWLEDGED);
    assert(view(operation).actionContext->completion == ActionCompletion::NOT_OBSERVED);
    assert(view(operation).pending && axisReserved(*app, 1) && !app->owner.active() && !app->owner.pending());
    // Non-consuming reads can use the released bus during the observation wait.
    uint32_t read = 0; assert(probe(app, 3, 1, read) == Probe::Action::OK);
    reply(read, 1);
    actionStep(operation, registerReply({0, 0}));
    assert(view(operation).actionContext->completion == ActionCompletion::OBSERVED && !axisReserved(*app, 1));
    assert(hardware.writes == 3 && !app->owner.needsRecovery());
    // HW-15: the transmitted enable holds off motion starts on its address.
    assert(app->enableWaits[1].target.address == 1 && app->enableWaits[1].untilUs > hardware.time);
}
void testAlarmClearStartsEnableWait() {
    // Wired bench 16 A3 (drive 4, 0x4EEA/0x0029): alarm-clear re-enables the
    // drive, and a start 0.6 s after its acknowledgement was ignored. Accepted
    // alarm-clear bytes start the same 1 s wait as an enable.
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions();
    assert(!enableSettling(*app, 1, hardware.time));
    const uint32_t operation = actionAdmission(ActionKind::CLEAR_ALARM);
    actionStep(operation);
    actionStep(operation, registerReply({0, 0}));
    assert(view(operation).actionContext->completion == ActionCompletion::OBSERVED);
    assert(app->enableWaits[1].operationId == operation && app->enableWaits[1].untilUs > hardware.time);
    assert(enableSettling(*app, 1, hardware.time));
    assert(app->enableWaits[1].execution == ActionExecution::ACKNOWLEDGED);
}
// HW-15 option (wired bench 19 E1): the boot value is each slot's length and
// `version` reports it; outside 100..2000 ms startup refuses before the console,
// allocation or any I/O.
void testEnableWaitOption() {
    using namespace MotorControlRS;
    for (const uint32_t refused : {0u, ENABLE_WAIT_MIN_MS - 1, ENABLE_WAIT_MAX_MS + 1}) {
        if (app) { app->~App(); std::free(app); app = nullptr; }
        uart.~Esp32S3Uart(); new (&uart) Esp32S3Uart;
        resetHardware(); resetUsbConsole(); platformReady = false;
        ApplicationOptions options; options.enableWaitMs = refused;
        assert(!beginApplication({Board::kRs485TxPin, Board::kRs485RxPin, Board::kRs485DeRePin,
            Board::kRs485DeReActiveHigh}, false, options));
        assert(!app && hardware.allocationCalls == 0 && hardware.writes == 0 && usbHardware.installs == 0);
    }
    for (const uint32_t wait : {ENABLE_WAIT_MIN_MS, ENABLE_WAIT_DEFAULT_MS, ENABLE_WAIT_MAX_MS}) {
        fresh(0, wait); timerCapture();
        command("@1 version\n");
        contains(("\"outstanding_capacity\":10,\"enable_wait_ms\":" + std::to_string(wait) + "}").c_str());
        qualifyActions();
        const uint32_t operation = actionAdmission(ActionKind::ENABLE);
        actionStep(operation);
        const auto& slot = app->enableWaits[1];
        assert(slot.operationId == operation && slot.untilUs - slot.observedUs == wait * 1000ULL);
        assert(enableSettling(*app, 1, slot.untilUs - 1) && !enableSettling(*app, 1, slot.untilUs));
        assert(!enableSettling(*app, 2, slot.observedUs));
    }
}
void testStopSupersedesOnlyAfterAdmissionAndSettlesInflight() {
    using namespace MotorControlRS;
    for (unsigned phase = 0; phase < 8; ++phase) {
        fresh(); timerCapture(); qualifyActions();
        const uint32_t operation = actionAdmission(ActionKind::ENABLE);
        if (phase >= 1) { step(); assert(app->runner.phase() == Rtu::Phase::WAIT_BUS); }
        if (phase >= 2) {
            for (unsigned i = 0; i < 1000 && app->runner.phase() != Rtu::Phase::SETUP; ++i) step();
            assert(app->runner.phase() == Rtu::Phase::SETUP);
        }
        if (phase >= 3) startTx(0);
        if (phase >= 4 && phase != 7) actionStep(operation);
        if (phase >= 5 && phase != 7) startTx(1); // Already-transmitted observation, also settles.
        if (phase == 7) {
            for (unsigned i = 0; i < 1000 && app->runner.phase() != Rtu::Phase::RECEIVE; ++i) step();
            assert(app->runner.phase() == Rtu::Phase::RECEIVE && hardware.de == 0);
        }
        const unsigned oldWrites = hardware.writes;
        ActionRequest unsupported; unsupported.kind = ActionKind::STOP;
        unsupported.stop.behavior = StopBehavior::CONFIGURED_DECELERATION;
        unsupported.stop.deviceQueue = DeviceQueue::DISCARD;
        uint32_t rejected = 555;
        assert(startAction(app, 2, 1, unsupported, rejected) == Probe::Action::UNSUPPORTED);
        assert(rejected == 555 && !findRecord(*app, operation)->cancelContinuation && hardware.writes == oldWrites);
        const uint32_t stop = actionAdmission(ActionKind::STOP, 3);
        assert(findRecord(*app, operation)->cancelContinuation);
        if (phase == 3 || phase == 7) actionStep(operation);
        else if (phase >= 5) actionStep(operation, registerReply({0, static_cast<uint16_t>(phase == 5 ? 0x10 : 0)}));
        else advanceActions(*app, nowUs());
        assert(!view(operation).pending);
        const auto interrupted = *view(operation).actionContext;
        assert(interrupted.outcome == (phase == 6 ? ActionOutcome::OBSERVED : ActionOutcome::CANCELLED));
        assert(view(operation).interruptedByStop);
        actionStep(stop); actionStep(stop, registerReply({0x1234, 8})); // Alarm does not block stop completion.
        assert(view(stop).actionContext->completion == ActionCompletion::OBSERVED);
        assert(view(operation).actionContext->outcome == interrupted.outcome);
        assert(view(operation).actionContext->execution == interrupted.execution);
        assert(!axisReserved(*app, 1) && !app->owner.needsRecovery());
        assert(hardware.writes == oldWrites + 2);
    }
}
void testNormalStopObservesLegalRampWithoutReplay() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions();
    command("@20 stop normal\n");
    const uint32_t stopping = view(0).operationId;
    actionStep(stopping);
    const uint64_t acknowledged = view(stopping).actionContext->writeEvidence.deliveredUs;
    unsigned polls = 0;
    while (hardware.time - acknowledged < 2000000) {
        actionStep(stopping, registerReply({0, 4}));
        ++polls;
        assert(view(stopping).pending); // A legal ramp outlasts the old 20-poll budget.
    }
    actionStep(stopping, registerReply({0, 0}));
    assert(view(stopping).actionContext->completion == ActionCompletion::OBSERVED);
    assert(hardware.writes == polls + 2); // One stop write; every later frame is an observation.
    assert(!axisReserved(*app, 1));

    fresh(); timerCapture(); qualifyActions();
    command("@20 stop normal\n");
    const uint32_t unresolved = view(0).operationId;
    actionStep(unresolved);
    const uint64_t deadline = view(unresolved).actionContext->deadlineUs;
    advanceHardware(deadline); loop();
    assert(!view(unresolved).pending);
    assert(view(unresolved).actionContext->completion == ActionCompletion::NOT_OBSERVED);
    assert(view(unresolved).actionContext->outcome == ActionOutcome::DEADLINE);
    assert(hardware.writes == 1); // Expiry cannot replay the stop or infer standstill.
}
// Wired bench 06 (O8): with output function 5 (brake) assigned, drive 4 reported
// RELEASED 1.33-1.34 s after an acknowledged release (at the first poll without
// it). The release is observed as long as a configured stop and never repeated.
void testDelayedReleaseIsObservedWithoutReplay() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions();
    const uint32_t release = actionAdmission(ActionKind::RELEASE);
    actionStep(release);
    const uint64_t acknowledged = view(release).actionContext->writeEvidence.deliveredUs;
    unsigned polls = 0;
    while (hardware.time - acknowledged < 1400000) {
        actionStep(release, registerReply({0, 1})); // Enabled, in position: not yet released.
        ++polls;
        assert(view(release).pending); // Outlasts the old 20-poll, 0.5 s window.
    }
    actionStep(release, registerReply({0, 17}));
    assert(view(release).actionContext->completion == ActionCompletion::OBSERVED);
    assert(view(release).actionContext->outcome == ActionOutcome::OBSERVED);
    assert(hardware.writes == polls + 2); // One release write; every later frame is an observation.
    assert(!axisReserved(*app, 1));
}
void testStopUsesReservedCapacityAndFullAdmissionPreservesWork() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions();
    const uint32_t active = actionAdmission(ActionKind::ENABLE);
    // Fill every owner urgent slot. The fake requests bypass application pool admission.
    std::vector<App::Record> occupied(OWNER_URGENT_RECORDS);
    ESS::ActionContext stopContext; ReadTarget target; target.id = target.address = target.generation = 1;
    assert(ESS::prepareNormalStop(stopContext, target, 999, nowUs(), nowUs() + REQUEST_US));
    ESS::PreparedAction work; assert(ESS::nextAction(stopContext, nowUs(), work));
    for (auto& slot : occupied) {
        slot.action.request.kind = ActionKind::STOP;
        assert(admitActionStep(*app, slot, work, nowUs()) == Rtu::BusAdmission::ACCEPTED);
    }
    const auto pending = app->owner.pending();
    ActionRequest stop; stop.kind = ActionKind::STOP; stop.stop.behavior = StopBehavior::DIRECT;
    uint32_t unchanged = 777;
    assert(startAction(app, 2, 1, stop, unchanged) == Probe::Action::RESULTS_FULL);
    assert(unchanged == 777 && app->owner.pending() == pending && hardware.writes == 0);
    assert(!findRecord(*app, active)->cancelContinuation && !view(active).interruptedByStop);
    assert(view(active).actionContext->state == ActionState::ACTIVE);

    fresh(); timerCapture(); qualifyActions();
    uint32_t retained[REQUEST_CAPACITY];
    for (unsigned i = 0; i < REQUEST_CAPACITY; ++i) { retained[i] = admit(i + 1); reply(retained[i], i); }
    command("@20 stop normal\n"); contains("\"result\":\"accepted\"");
    const uint32_t stopping = view(0).operationId;
    actionStep(stopping); actionStep(stopping, registerReply({0, 0})); pump(200);
    assert(view(stopping).actionContext->completion == ActionCompletion::OBSERVED);
    for (const auto operation : retained) assert(view(operation).probe.outcome == Rtu::Outcome::SUCCESS);
    assert(hardware.writes == REQUEST_CAPACITY + 2);
    command(("@21 release " + std::to_string(stopping) + "\n").c_str()); contains("\"result\":\"done\"");
}
void testRepeatedStopPreservesEvidenceAndReservedCapacity() {
    using namespace MotorControlRS;
    for (bool full : {false, true}) for (unsigned failure = 0; failure < 3; ++failure) {
        fresh(); timerCapture(); qualifyActions();
        uint32_t retained[REQUEST_CAPACITY] = {};
        if (full) for (unsigned i = 0; i < REQUEST_CAPACITY; ++i) {
            retained[i] = admit(i + 1); reply(retained[i], i);
        }
        command("@20 stop normal\n"); const uint32_t previous = view(0).operationId;
        ActionRequest stop; stop.kind = ActionKind::STOP; stop.stop.behavior = StopBehavior::DIRECT;
        uint32_t next = 777;
        if (failure) {
            std::vector<uint8_t> exception = {1, 0x86, static_cast<uint8_t>(failure == 1 ? 0xE7 : 2)};
            TestCrc::appendCrc(exception);
            actionStep(previous, exception);
        } else {
            actionStep(previous); actionStep(previous, registerReply({0, 0}));
        }
        pump(1000);
        assert(findRecord(*app, previous)->delivered && !view(previous).pending);
        const auto saved = *view(previous).actionContext;
        const unsigned writes = hardware.writes;
        // Stop admission never depends on ordinary capacity (A-05): a failed
        // stop keeps its dedicated slot whether or not ordinary results are full.
        assert(hardware.writes == writes);
        const auto admitted = startAction(app, 22, 1, stop, next);
        assert(admitted == Probe::Action::OK && next != previous && next != 777);
        Probe::ResultView old;
        assert(lookup(app, previous, old) == (failure != 0));
        if (failure) {
            assert(old.actionContext->operationId == saved.operationId);
            assert(old.actionContext->execution == saved.execution && old.actionContext->outcome == saved.outcome);
            assert(findRecord(*app, previous) == &app->records[REQUEST_CAPACITY + 1]);
        }
        actionStep(next); actionStep(next, registerReply({0, 0}));
        assert(!axisReserved(*app, 1));
        if (failure) assert(view(previous).actionContext->execution == saved.execution);
        if (full) for (auto id : retained) assert(view(id).probe.outcome == Rtu::Outcome::SUCCESS);
    }
}
void testSuccessfulStopsDoNotFillOrdinaryResults() {
    fresh(); timerCapture(); qualifyActions();
    uint32_t previous = 0;
    for (unsigned i = 0; i < REQUEST_CAPACITY + 3; ++i) {
        command(("@" + std::to_string(i + 1) + " stop fast\n").c_str());
        const auto stopping = view(0).operationId;
        assert(stopping != previous);
        Probe::ResultView old;
        if (previous) assert(!lookup(app, previous, old));
        actionStep(stopping); actionStep(stopping, registerReply({0, 0})); pump(1000);
        assert(findRecord(*app, stopping)->delivered && !axisReserved(*app, 1));
        for (unsigned j = 0; j < REQUEST_CAPACITY; ++j) assert(!app->records[j].operationId);
        previous = stopping;
    }
    assert(hardware.writes == 2 * (REQUEST_CAPACITY + 3));
}
void testRepeatedStopCannotDiscardUndeliveredResult() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions();
    command("@1 stop normal\n"); const auto previous = view(0).operationId;
    Serial.writeCapacity = 0;
    while (app->outputCount < OUTPUT_LINES) assert(emit(app, "blocked", 7));
    for (const char c : std::string("@2 status\n")) app->console.feed(c);
    assert(app->console.outputPending());
    actionStep(previous); actionStep(previous, registerReply({0, 0}));
    assert(!view(previous).pending && !findRecord(*app, previous)->delivered);
    ActionRequest stop; stop.kind = ActionKind::STOP; stop.stop.behavior = StopBehavior::DIRECT;
    // The second primary record and a fast reserve preserve the undelivered
    // report. A duplicate escalation cannot consume the other address's reserve.
    uint32_t next = 777, third = 777, fourth = 777;
    assert(startAction(app, 3, 1, stop, next) == Probe::Action::OK);
    assert(view(previous).actionContext->completion == ActionCompletion::OBSERVED);
    assert(submitStop(1, stop.stop, third) && third != 777);
    assert(view(third).stopEscalation && !view(third).replacedOperationId);
    const auto writes = hardware.writes;
    assert(startAction(app, 4, 1, stop, fourth) == Probe::Action::RESULTS_FULL && fourth == 777);
    assert(hardware.writes == writes && view(previous).actionContext->completion == ActionCompletion::OBSERVED);
    assert(!findRecord(*app, previous)->delivered && view(next).operationId == next);
    actionStep(third); actionStep(third, registerReply({0, 0}));
    ActionResult copied; assert(copyActionResult(third, copied) && !copied.pending);
    assert(copied.action.completion == ActionCompletion::OBSERVED);
    Serial.writeCapacity = 64; pump(6000);
    assert(findRecord(*app, previous)->delivered);
    assert(startAction(app, 5, 1, stop, fourth) == Probe::Action::OK && fourth != 777);
    assert(view(fourth).replacedOperationId == previous && !view(fourth).stopEscalation);
    assert(view(third).actionContext->completion == ActionCompletion::OBSERVED);
    Probe::ResultView old; assert(!lookup(app, previous, old));
}
void testRepeatedStopAdmissionFailureKeepsPreviousResult() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions();
    command("@1 stop normal\n"); const auto previous = view(0).operationId;
    actionStep(previous); actionStep(previous, registerReply({0, 0})); pump(1000);
    const auto saved = *view(previous).actionContext;
    // Fill every owner urgent slot. The fake requests bypass application pool admission.
    std::vector<App::Record> occupied(OWNER_URGENT_RECORDS);
    ESS::ActionContext stopContext; ReadTarget target; target.id = target.address = target.generation = 1;
    assert(ESS::prepareNormalStop(stopContext, target, 999, nowUs(), nowUs() + REQUEST_US));
    ESS::PreparedAction work; assert(ESS::nextAction(stopContext, nowUs(), work));
    for (auto& slot : occupied) {
        slot.action.request.kind = ActionKind::STOP;
        assert(admitActionStep(*app, slot, work, nowUs()) == Rtu::BusAdmission::ACCEPTED);
    }
    ActionRequest stop; stop.kind = ActionKind::STOP; stop.stop.behavior = StopBehavior::DIRECT;
    uint32_t next = 777;
    assert(startAction(app, 2, 1, stop, next) == Probe::Action::RESULTS_FULL && next == 777);
    assert(findRecord(*app, previous) == &app->records[REQUEST_CAPACITY + 1]);
    assert(view(previous).actionContext->operationId == saved.operationId &&
        view(previous).actionContext->completion == saved.completion);
}
void testUncertainStopSurvivesReleaseRecoveryAndCanBeStoppedAgain() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions();
    command("@1 stop fast\n"); const uint32_t old = view(0).operationId; startTx(0);
    for (unsigned i = 0; i < 30000 && view(old).pending; ++i) step();
    assert(!view(old).pending && view(old).actionContext->execution == ActionExecution::UNKNOWN);
    assert(axisReserved(*app, 1) && app->owner.needsRecovery() && hardware.writes == 1);
    pump(1000); assert(hardware.writes == 1);
    command(("@2 release " + std::to_string(old) + "\n").c_str()); contains("\"result\":\"done\"");
    Probe::ResultView removed; assert(!lookup(app, old, removed) && axisReserved(*app, 1));
    command("@3 recover\n");
    for (unsigned i = 0; i < 80000 && app->owner.recovering(); ++i) step();
    assert(!app->owner.needsRecovery() && axisReserved(*app, 1));
    command("@4 enable\n"); contains("axis_conflict"); assert(hardware.writes == 1);
    command("@5 stop normal\n"); contains("\"result\":\"accepted\"");
    const uint32_t freshStop = view(0).operationId;
    actionStep(freshStop); actionStep(freshStop, registerReply({0xFFFF, 8})); pump(100);
    assert(!axisReserved(*app, 1) && hardware.writes == 3);
    assert(view(freshStop).actionContext->completion == ActionCompletion::OBSERVED);
}
void testBadActionReplyKeepsCodecEvidenceAndNoReplay() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions(); const uint32_t action = actionAdmission(ActionKind::RELEASE);
    startTx(0); auto invalid = hardware.tx; invalid.back() ^= 1;
    actionStep(action, invalid);
    const auto& failed = *view(action).actionContext;
    assert(failed.outcome == ActionOutcome::REPLY_ERROR && failed.execution == ActionExecution::UNKNOWN);
    assert(failed.writeEvidence.status.code == Err::CRC_ERROR);
    assert(failed.writeEvidence.length == 8 && failed.writeEvidence.raw[7] == invalid[7]);
    assert(axisReserved(*app, 1) && app->owner.needsRecovery());
    pump(1000); assert(hardware.writes == 1);
}
void testRetainedUnknownWriteSurvivesInspectionResetAndRecovery() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions();
    command("@101 enable\n"); const uint32_t original = view(0).operationId;
    startTx(0); auto invalid = hardware.tx; invalid.back() ^= 1;
    actionStep(original, invalid); pump();
    const auto before = view(original);
    const ESS::ActionContext retained = *before.actionContext;
    const uint64_t deliveredUs = findRecord(*app, original)->deliveredUs;
    assert(!before.pending && findRecord(*app, original)->delivered);
    assert(retained.state == ActionState::FAILED && retained.execution == ActionExecution::UNKNOWN);
    assert(retained.outcome == ActionOutcome::REPLY_ERROR && retained.completion == ActionCompletion::NOT_OBSERVED);
    assert(retained.writeEvidence.status.code == Err::CRC_ERROR && retained.writeEvidence.txAccepted == 8);
    assert(retained.writeEvidence.length == invalid.size() && retained.writeEvidence.receivedLength == invalid.size());
    assert(std::memcmp(retained.writeEvidence.raw, invalid.data(), invalid.size()) == 0);
    const auto inspect = [&]() {
        const std::string request = "@201 result " + std::to_string(original) + "\n";
        command(request.c_str()); contains("\"execution\":\"unknown\"");
        contains("\"status\":\"CRC_ERROR\"");
        return Serial.output;
    };
    const std::string evidence = inspect();
    assert(inspect() == evidence); // Inspection does not consume or revise evidence.
    const unsigned writes = hardware.writes;
    command("@202 stats reset\n"); contains("\"result\":\"done\"");
    assert(app->runner.stats().started == 0 && app->owner.needsRecovery());
    assert(inspect() == evidence && hardware.writes == writes && axisReserved(*app, 1));

    command("@203 recover\n"); contains("\"result\":\"accepted\"");
    const uint32_t recovery = app->recovery.operationId;
    assert(recovery != original);
    for (unsigned i = 0; i < 80000 && app->owner.recovering(); ++i) step();
    pump();
    assert(!app->owner.needsRecovery() && !view(recovery).pending);
    assert(view(recovery).recoveryResult.outcome == Rtu::RecoveryOutcome::RECOVERED);
    assert(inspect() == evidence && inspect() == evidence);
    const auto after = view(original);
    assert(after.commandId == before.commandId && after.operationId == before.operationId && after.address == before.address);
    assert(after.actionContext == before.actionContext && !after.pending);
    assert(sameTuple(after.serialTuple, before.serialTuple) && after.serialGeneration == before.serialGeneration);
    assert(after.actionContext->target.id == retained.target.id && after.actionContext->target.address == retained.target.address);
    assert(after.actionContext->target.generation == retained.target.generation);
    assert(after.actionContext->startedUs == retained.startedUs && after.actionContext->deadlineUs == retained.deadlineUs);
    assert(after.actionContext->servicedUs == retained.servicedUs && findRecord(*app, original)->deliveredUs == deliveredUs);
    assert(after.actionContext->execution == ActionExecution::UNKNOWN && axisReserved(*app, 1));
    pump(1000); assert(hardware.writes == writes); // Recovery never replays the uncertain command.
}
void testUnknownActionExceptionKeepsReservationAcrossReleaseAndRecovery() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions();
    command("@1 enable\n"); const uint32_t original = view(0).operationId;
    std::vector<uint8_t> exception = {1, 0x86, 0xE7};
    TestCrc::appendCrc(exception);
    actionStep(original, exception); pump(100);
    const auto failed = *view(original).actionContext;
    assert(failed.outcome == ActionOutcome::REPLY_ERROR && failed.execution == ActionExecution::UNKNOWN);
    assert(failed.writeEvidence.status.code == Err::EXCEPTION && failed.writeEvidence.status.detail == 0xE7);
    assert(axisReserved(*app, 1) && hardware.writes == 1);
    assert(release(app, original) == Probe::Action::OK && axisReserved(*app, 1));
    uint32_t recovery = 0; assert(recover(app, 2, recovery) == Probe::Action::OK);
    for (unsigned i = 0; i < 80000 && app->owner.recovering(); ++i) step();
    assert(!app->owner.needsRecovery() && axisReserved(*app, 1) && hardware.writes == 1);
    ActionRequest enable; uint32_t unchanged = 777;
    assert(startAction(app, 3, 1, enable, unchanged) == Probe::Action::AXIS_CONFLICT && unchanged == 777);
    const uint32_t stopping = actionAdmission(ActionKind::STOP, 4);
    actionStep(stopping); actionStep(stopping, registerReply({0xFFFF, 8}));
    assert(view(stopping).actionContext->completion == ActionCompletion::OBSERVED);
    assert(!axisReserved(*app, 1) && hardware.writes == 3);
}
// Wired bench 15: a latched alarm can keep RUNNING set, so no stop reconciles
// the historical conflict. Only the witnessed state admits alarm-clear against
// it: fresh reads after the conflict began with alarm 5, motion word 28
// (RUNNING, ALARM, RELEASED), speed 0 and the same position in two consecutive
// feedback samples, and an uncertain move among the conflict's causes (wired
// bench 20 F1). Active work on the address refuses it, other actions stay
// refused, the conflict stays.
void testAlarmClearAgainstHistoricalConflict() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions();
    for (unsigned i = 0; i < 2000; ++i) step();
    noteActionConflict(*app, 1); // Left only by a failed stop: no move.
    uint64_t since = app->actionConflictUs[1];
    ActionRequest enable; uint32_t unchanged = 777;
    assert(startAction(app, 3, 1, enable, unchanged) == Probe::Action::AXIS_CONFLICT && unchanged == 777);
    ActionRequest clear; clear.kind = ActionKind::CLEAR_ALARM;
    assert(startAction(app, 3, 1, clear, unchanged) == Probe::Action::AXIS_CONFLICT && unchanged == 777); // No reads.
    const auto witness = [&](uint16_t motionWord, uint16_t speed, uint16_t earlierPosition, uint64_t earlierUs,
                             uint16_t alarm) {
        const auto set = [&](Probe::StateCache::Block& block, uint64_t at, uint16_t position) {
            block.valid = true; block.value.target = app->axis.target; block.invalidatedUs = 0;
            block.value.rawAlarm = alarm; block.value.rawMotion = motionWord; block.value.rawSpeed = speed;
            block.value.rawPositionWords[0] = 0; block.value.rawPositionWords[1] = position;
            block.observedEarliestUs = block.observedLatestUs = at;
        };
        set(app->stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)], since + 2000, 100);
        set(app->stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::FEEDBACK)], since + 2000, 100);
        set(app->previousFeedback, earlierUs, earlierPosition);
        for (unsigned i = 0; i < 400; ++i) step(); // The reads lie before the admission time.
    };
    const auto writes = hardware.writes;
    witness(28, 0, 100, since + 1000, 5); // The bench state after a failed stop alone.
    assert(startAction(app, 3, 1, clear, unchanged) == Probe::Action::AXIS_CONFLICT);
    for (unsigned i = 0; i < 2000; ++i) step();
    noteActionConflict(*app, 1, true); noteActionConflict(*app, 1); // An uncertain move, then a failed stop.
    since = app->actionConflictUs[1];
    witness(28, 0, 100, since - 1000, 5); // Stale zero-speed feedback from before the conflict.
    assert(startAction(app, 3, 1, clear, unchanged) == Probe::Action::AXIS_CONFLICT);
    witness(0x0C, 0, 100, since + 1000, 5); // Alarm and RUNNING, not released.
    assert(startAction(app, 3, 1, clear, unchanged) == Probe::Action::AXIS_CONFLICT);
    witness(0x18, 0, 100, since + 1000, 5); // Not RUNNING: a checked stop can reconcile it.
    assert(startAction(app, 3, 1, clear, unchanged) == Probe::Action::AXIS_CONFLICT);
    witness(0x1E, 0, 100, since + 1000, 5); // Another bit (homing complete) beside 28.
    assert(startAction(app, 3, 1, clear, unchanged) == Probe::Action::AXIS_CONFLICT);
    witness(28, 0, 100, since + 1000, 1); // Another alarm (overcurrent).
    assert(startAction(app, 3, 1, clear, unchanged) == Probe::Action::AXIS_CONFLICT);
    witness(28, 0, 99, since + 1000, 5); // Position changed between the two samples.
    assert(startAction(app, 3, 1, clear, unchanged) == Probe::Action::AXIS_CONFLICT);
    witness(28, 30, 100, since + 1000, 5); // Speed not zero.
    assert(startAction(app, 3, 1, clear, unchanged) == Probe::Action::AXIS_CONFLICT);
    assert(unchanged == 777 && hardware.writes == writes);
    witness(28, 0, 100, since + 1000, 5); // The state seen on the bench.
    const uint32_t clearing = actionAdmission(ActionKind::CLEAR_ALARM, 4);
    ActionRequest again; again.kind = ActionKind::CLEAR_ALARM;
    assert(startAction(app, 5, 1, again, unchanged) == Probe::Action::AXIS_CONFLICT && unchanged == 777); // Active work.
    actionStep(clearing); actionStep(clearing, registerReply({0, 0}));
    assert(view(clearing).actionContext->completion == ActionCompletion::OBSERVED);
    assert(app->actionConflicts[0] & 2); // Alarm-clear does not reconcile: a checked stop still must.
    assert(startAction(app, 6, 1, enable, unchanged) == Probe::Action::AXIS_CONFLICT && unchanged == 777);
    const uint32_t stopping = actionAdmission(ActionKind::STOP, 7);
    actionStep(stopping); actionStep(stopping, registerReply({0, 0}));
    assert(view(stopping).actionContext->completion == ActionCompletion::OBSERVED && !axisReserved(*app, 1));
    assert(!(app->moveConflicts[0] & 2)); // The checked stop also ends the move cause.
}
void testAcceptedStopRetainsBothResultsWhenInterruptedWriteLaterFails() {
    using namespace MotorControlRS;
    for (bool badReply : {false, true}) {
        fresh(); timerCapture(); qualifyActions();
        const uint32_t original = actionAdmission(ActionKind::ENABLE);
        startTx(0);
        command("@2 stop normal\n"); const uint32_t stopping = view(0).operationId;
        assert(view(original).interruptedByStop && app->owner.pending() == 1);
        if (badReply) {
            auto bytes = hardware.tx; bytes.back() ^= 1;
            actionStep(original, bytes);
        } else {
            for (unsigned i = 0; i < 30000 && view(original).pending; ++i) step();
        }
        assert(!view(original).pending && view(stopping).pending);
        const auto failed = *view(original).actionContext;
        assert(failed.execution == ActionExecution::UNKNOWN);
        assert(failed.outcome == (badReply ? ActionOutcome::REPLY_ERROR : ActionOutcome::TRANSPORT_ERROR));
        // D1: the never-transmitted stop holds through one automatic recovery and
        // is then sent once. Both results stay independent; the write is not replayed.
        pump(100); assert(hardware.writes == 1 && view(stopping).pending);
        assert(findRecord(*app, stopping)->stopHeld && app->owner.recovering() && app->recovery.automatic);
        for (unsigned i = 0; i < 80000 && hardware.writes == 1; ++i) step();
        assert(hardware.writes == 2 && !app->owner.needsRecovery());
        assert(view(original).actionContext->outcome == failed.outcome);
        assert(view(original).actionContext->execution == failed.execution && view(original).interruptedByStop);
        assert(axisReserved(*app, 1));
        actionStep(stopping); actionStep(stopping, registerReply({0, 0}));
        assert(view(stopping).actionContext->completion == ActionCompletion::OBSERVED);
        assert(!axisReserved(*app, 1) && hardware.writes == 3);
        assert(view(original).actionContext->execution == ActionExecution::UNKNOWN);
    }
}
void testStopKeepsKnownTargetAfterUnrelatedReadAndAction() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions();
    const uint32_t original = actionAdmission(ActionKind::ENABLE);
    actionStep(original);
    uint32_t otherRead = 0; assert(probe(app, 2, 2, otherRead) == Probe::Action::OK);
    auto bytes = REPLY; bytes[0] = 2;
    const uint16_t crc = TestCrc::modbus(bytes.data(), bytes.size() - 2);
    bytes[5] = static_cast<uint8_t>(crc); bytes[6] = static_cast<uint8_t>(crc >> 8);
    reply(otherRead, 1, bytes);
    assert(app->communicationTarget.address == 2 && axisReserved(*app, 1));
    const uint32_t unrelated = actionAdmission(ActionKind::RELEASE, 3, 2);
    assert(axisReserved(*app, 1) && axisReserved(*app, 2));
    assert(cancel(app, unrelated) == Probe::Action::OK);
    const uint32_t stopping = actionAdmission(ActionKind::STOP, 4, 1);
    if (app->owner.txAccepted(findRecord(*app, original)->requestId)) actionStep(original, registerReply({0, 0x10}));
    else advanceActions(*app, nowUs());
    actionStep(stopping); actionStep(stopping, registerReply({0xFFFF, 8}));
    assert(view(stopping).actionContext->completion == ActionCompletion::OBSERVED);
    assert(view(unrelated).actionContext->execution == ActionExecution::NOT_TRANSMITTED);
    assert(!axisReserved(*app, 1) && !axisReserved(*app, 2));
}
void testStopAndInterruptedResultSurviveBlockedConsole(const char* debugMode) {
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions();
    command((std::string("@90 debug ") + debugMode + "\n").c_str());
    assert(hardware.writes == 0 && app->owner.pending() == 0);
    command("@1 enable\n");
    const uint32_t original = view(0).operationId; startTx(0);
    Serial.writeCapacity = 0;
    for (unsigned id = 2; id < 15; ++id) Serial.input += "@" + std::to_string(id) + " status\n";
    for (unsigned i = 0; i < 100 && !Serial.input.empty(); ++i) step();
    assert(app->console.outputPending() && app->outputCount == OUTPUT_LINES);
    Serial.input = "@20 stop normal\n";
    for (unsigned i = 0; i < 100 && !Serial.input.empty(); ++i) step();
    assert(Serial.input.empty()); const uint32_t stopping = app->latestOperationId;
    assert(stopping != original && view(stopping).actionContext && view(original).interruptedByStop);
    actionStep(original); actionStep(stopping); actionStep(stopping, registerReply({0, 0}));
    assert(!view(original).pending && !view(stopping).pending);
    assert(release(app, stopping) == Probe::Action::BUSY);
    Serial.writeCapacity = 4096; pump(2000);
    const std::string acceptance = "\"id\":20,\"command\":\"stop\",\"ok\":true,\"result\":\"accepted\"";
    const auto accepted = Serial.output.find(acceptance);
    const auto terminal = Serial.output.find("\"type\":\"action\",\"profile\":\"ess_rs\",\"id\":20");
    assert(accepted != std::string::npos && terminal != std::string::npos && accepted < terminal);
    assert(findRecord(*app, original)->delivered && findRecord(*app, stopping)->delivered);
    assert(view(original).actionContext->outcome == ActionOutcome::CANCELLED);
    assert(view(stopping).actionContext->completion == ActionCompletion::OBSERVED && hardware.writes == 3);
}
void readStep(uint32_t operation, uint8_t index, const std::vector<uint8_t>& bytes) {
    for (unsigned i = 0; i < 25000 && !app->owner.txAccepted(findRecord(*app, operation)->requestId); ++i) step();
    assert(app->owner.txAccepted(findRecord(*app, operation)->requestId));
    scheduleReply(std::max(hardware.writeStarted + 8 * 87 + 1000, hardware.time + 1000), bytes);
    for (unsigned i = 0; i < 25000 && view(operation).typedRead->state == ReadState::ACTIVE &&
        view(operation).typedRead->step == index; ++i) step();
    assert(view(operation).typedRead->step != index || !view(operation).pending);
}
void completeConfig(uint32_t operation, uint16_t wordOrder = 1, uint16_t algorithm = 2, uint16_t polarity = 0x8005) {
    readStep(operation, 0, registerReply({1, 1000}));
    readStep(operation, 1, registerReply({0, 0, 0}));
    readStep(operation, 2, registerReply({1, 0, wordOrder}));
    readStep(operation, 3, registerReply({polarity, 0, 1, 6, 17}));
    readStep(operation, 4, registerReply({algorithm, 4000})); pump(100);
}
void testTypedReadRoutesAndAtomicPublication() {
    fresh(); timerCapture(); command("@1 caps\n"); contains("\"command\":\"caps\"");
    command("@2 read identity 1\n"); const uint32_t identity = view(0).operationId;
    contains("accepted"); assert(view(identity).typedRead && !view(identity).captureRead);
    readStep(identity, 0, registerReply({0x4EEA, 0xCAFE, 1, 0xFFFF})); pump(100);
    assert(!view(identity).pending && app->identity.rawModel == 0x4EEA && app->identity.rawVersion == 0xCAFE);
    contains("\"type\":\"read\""); contains("\"read_kind\":\"identity\"");
    const auto oldIdentity = app->identity;
    command("@3 read config 1\n"); const uint32_t config = view(0).operationId;
    assert(app->configuration.operationId == 0); completeConfig(config);
    assert(view(config).typedRead->state == ReadState::SUCCEEDED && hardware.writes == 6);
    assert(app->configuration.raw.subdivision == 1000 && app->configuration.raw.encoderResolution == 4000);
    assert(app->configuration.raw.wordOrder == 1 && app->configuration.raw.inputFunctions[0] == 0);
    assert(app->configuration.activeSerial.known && app->configuration.activeSerial.baud == 115200);
    // This application bench declaration is independent of assignments and levels.
    for (unsigned terminal = 0; terminal < ESS::READ_INPUT_COUNT; ++terminal)
        assert(app->configuration.wiring[terminal] == MotorControlRS::InputWiring::UNCONNECTED &&
               !app->configuration.inputLevelKnown[terminal]);
    assert(app->configuration.units.commandStepsPerMotorTurn.source == MotorControlRS::ScaleSource::UNKNOWN);
    assert(app->configuration.units.encoder.countsPerUnit.source == MotorControlRS::ScaleSource::READBACK);
    const auto previous = app->configuration;
    command("@4 result 2\n"); contains("\"read_kind\":\"config\"");
    assert(hardware.writes == 6 && app->identity.rawVersion == oldIdentity.rawVersion);
    command("@5 read config\n"); const uint32_t failed = view(0).operationId;
    readStep(failed, 0, registerReply({0, 2000}));
    assert(!app->configuration.operationId && app->configuration.raw.subdivision == previous.raw.subdivision);
    readStep(failed, 1, {1, 0x83, 2, 0xC0, 0xF1}); pump(100);
    assert(view(failed).typedRead->outcome == MotorControlRS::ReadOutcome::REPLY_ERROR);
    assert(view(failed).typedRead->status.code == MotorControlRS::Err::EXCEPTION && !app->owner.needsRecovery());
    assert(app->configuration.operationId == 0 && app->configuration.raw.subdivision == 1000);
    assert(hardware.writes == 8); pump(500); assert(hardware.writes == 8);
    command("@6 release 2\n"); contains("done");
    Probe::ResultView released; assert(!lookup(app, config, released));
}
void seedConfigAssumptions() {
    uint32_t state = 0;
    assert(startTypedRead(app, 9, 1, ESS::ReadKind::STATE, state, false) == Probe::Action::OK);
    readStep(state, 0, registerReply({0, 1, 0, 0, 0, 0, 0})); pump(100);
    for (uint8_t terminal = 0; terminal < 4; ++terminal) {
        IoQualification q; assert(inspectIoQualification(1, terminal, IoPurpose::CONFIGURE, q));
        q.input.supplied = true; q.input.statusMapping = ESS::IoStatusMapping::AFTER_INVERSION;
        q.input.externalTriggersInhibited = true; assert(installIoQualification(q));
    }
    app->axis.originKnown = true;
    app->axis.units.commandStepsPerMotorTurn = MotorControlRS::UnitScale(1000, 1, MotorControlRS::ScaleSource::QUALIFIED);
    app->movePrerequisites.commandUnitsVerified = true;
    app->motionProfile.view.generation = app->axis.generation;
}
void testFailedConfigRefreshInvalidatesOnlyContradictedCurrentKnowledge() {
    for (unsigned scenario = 0; scenario < 3; ++scenario) {
        fresh(); timerCapture(); command("@1 read config\n"); completeConfig(view(0).operationId, 1, 2, 5);
        const auto previous = app->configuration;
        seedConfigAssumptions();
        command("@2 read config\n"); const auto id = view(0).operationId;
        const auto generation = app->axis.generation;
        uint32_t dependent = 0;
        if (scenario == 1) assert(startTypedRead(app, 4, 1, ESS::ReadKind::STATE, dependent, false) == Probe::Action::OK);
        if (scenario == 2) findRecord(*app, id)->configurationGeneration = generation - 1;
        readStep(id, 0, registerReply({1, static_cast<uint16_t>(scenario ? 2000 : 1000)}));
        assert(view(id).pending);
        if (scenario == 1) {
            assert(!app->configuration.operationId && !app->axis.originKnown);
            assert(!app->movePrerequisites.commandUnitsVerified && app->axis.generation == generation + 1);
            assert(!view(dependent).pending && view(dependent).typedRead->outcome == MotorControlRS::ReadOutcome::CANCELLED);
            assert(view(dependent).typedRead->observations[0].txAccepted == 0);
        } else assert(app->configuration.operationId == previous.operationId);
        readStep(id, 1, {1, 0x83, 2, 0xC0, 0xF1}); pump(100);
        assert(!app->owner.needsRecovery() && !view(id).pending);
        assert(app->configuration.raw.subdivision == 1000); // Historical full snapshot remains atomic.
        if (scenario == 1) {
            assert(app->axis.generation == generation + 1 && !app->axis.originKnown);
            assert(!app->configuration.operationId && !app->axis.units.commandStepsPerMotorTurn.numerator);
            assert(!app->movePrerequisites.commandUnitsVerified);
            assert(app->motionProfile.view.generation != app->axis.generation);
            MotorControlRS::MoveRequest request; request.speedRpm = 60;
            request.ramp = MotorControlRS::MoveRamp::VERIFIED_CONFIGURED;
            request.position.frame = MotorControlRS::CoordinateFrame::NATIVE;
            uint32_t output = 999; const auto writes = hardware.writes;
            assert(startMove(app, 3, 1, request, output) == Probe::Action::UNAVAILABLE);
            assert(output == 999 && hardware.writes == writes);
            pump(100); assert(app->axis.generation == generation + 1);
        } else {
            assert(app->axis.generation == generation && app->axis.originKnown);
            assert(app->configuration.operationId == previous.operationId && app->movePrerequisites.commandUnitsVerified);
        }
    }
}
void driverReadStep(uint32_t id, const std::vector<uint8_t>& bytes) {
    const auto token = view(id).driverContext->step;
    for (unsigned i = 0; i < 25000 && !app->owner.txAccepted(findRecord(*app, id)->requestId); ++i) step();
    assert(app->owner.txAccepted(findRecord(*app, id)->requestId));
    scheduleReply(std::max(hardware.writeStarted + 8 * 87 + 1000, hardware.time + 1000), bytes);
    for (unsigned i = 0; i < 25000 && view(id).pending && view(id).driverContext->step == token; ++i) step();
    assert(!view(id).pending || view(id).driverContext->step != token);
}
void testFailedDriveAndInputRefreshInvalidateCheckedChanges() {
    for (const auto group : {ESS::DriverGroup::DRIVE, ESS::DriverGroup::IO}) {
        for (const bool cached : {false, true}) for (const bool changed : {false, true}) {
            fresh(); timerCapture(); command("@1 read config\n"); completeConfig(view(0).operationId, 1, 2, 5);
            const auto previous = app->configuration;
            ESS::DriverRequest request; request.group = group; uint32_t id = 0;
            if (cached) {
                assert(startDriver(app, 2, 1, ESS::DriverKind::READ, request, id) == Probe::Action::OK);
                driverReadStep(id, group == ESS::DriverGroup::DRIVE ? registerReply({1, 1000}) :
                    registerReply({5, 0, 1, 6, 17}));
                driverReadStep(id, group == ESS::DriverGroup::DRIVE ? registerReply({1, 0, 1}) : registerReply({0, 0, 0}));
                driverReadStep(id, group == ESS::DriverGroup::DRIVE ? registerReply({0, 0, 0, 0}) : registerReply({0}));
                if (group == ESS::DriverGroup::DRIVE) driverReadStep(id, registerReply({0, 0}));
                pump(100);
                assert(view(id).driverContext->outcome == ESS::DriverOutcome::SUCCESS);
            }
            const auto baseline = group == ESS::DriverGroup::DRIVE ? app->driverSettings.operationId : app->ioSettings.operationId;
            seedConfigAssumptions(); const auto generation = app->axis.generation;
            assert(startDriver(app, 3, 1, ESS::DriverKind::READ, request, id) == Probe::Action::OK);
            driverReadStep(id, group == ESS::DriverGroup::DRIVE ?
                registerReply({1, static_cast<uint16_t>(changed ? 2000 : 1000)}) :
                registerReply({5, static_cast<uint16_t>(changed ? 1 : 0), 1, 6, 17}));
            driverReadStep(id, {1, 0x83, 2, 0xC0, 0xF1}); pump(100);
            assert(!app->owner.needsRecovery() && view(id).driverContext->outcome == ESS::DriverOutcome::REPLY_ERROR);
            assert(app->configuration.raw.subdivision == previous.raw.subdivision);
            if (changed) {
                assert(!app->driverSettings.operationId && !app->ioSettings.operationId);
                assert(app->axis.generation == generation + 1 && !app->axis.originKnown);
                assert(!app->configuration.operationId && !app->movePrerequisites.commandUnitsVerified);
                IoQualification q; bool valid = true;
                assert(!copyIoQualification(1, 0, IoPurpose::CONFIGURE, q, valid) || !valid);
            } else {
                assert(app->axis.generation == generation && app->axis.originKnown);
                assert(app->configuration.operationId == previous.operationId && app->movePrerequisites.commandUnitsVerified);
                assert((group == ESS::DriverGroup::DRIVE ? app->driverSettings.operationId : app->ioSettings.operationId) == baseline);
            }
        }
    }
}
void testTypedReadPartialCancelRecoveryAndRetention() {
    fresh(); timerCapture(); command("@1 read config\n"); const uint32_t operation = view(0).operationId;
    readStep(operation, 0, registerReply({0, 1000}));
    const uint64_t deadline = view(operation).typedRead->deadlineUs;
    command("@2 recover\n");
    for (unsigned i = 0; i < 80000 && app->owner.recovering(); ++i) step();
    pump(100);
    assert(!view(operation).pending && view(operation).typedRead->state == ReadState::FAILED);
    assert(view(operation).typedRead->deadlineUs == deadline && app->configuration.operationId == 0);
    const unsigned writes = hardware.writes; pump(1000); assert(hardware.writes == writes);
    assert(app->bindingGeneration == 2 && view(operation).typedRead->target.generation == 1);
    const auto retained = *view(operation).typedRead;
    command("@3 result 1\n"); contains("\"read_kind\":\"config\"");
    assert(view(operation).typedRead->servicedUs == retained.servicedUs);
    assert(cancel(app, operation) == Probe::Action::ALREADY_TERMINAL);
    command("@4 read identity\n"); const uint32_t next = view(0).operationId;
    assert(view(next).typedRead->target.generation == 2);
    assert(cancel(app, next) == Probe::Action::OK);
    for (unsigned i = 0; i < 1000 && view(next).pending; ++i) step();
    assert(!view(next).pending && view(next).typedRead->outcome == MotorControlRS::ReadOutcome::CANCELLED);
    assert(hardware.writes == writes);
}
void testTypedReadPressureAndInvalidArguments() {
    fresh(); timerCapture();
    command("@1 read unsupported\n"); command("@2 read config 0\n"); command("@3 profile other identity\n");
    command("@4 read config 1 junk\n"); assert(hardware.writes == 0 && app->latestOperationId == 0);
    for (unsigned i = 0; i < 8; ++i) {
        uint32_t operation = 0; assert(typedRead(app, i + 10, 1, ESS::ReadKind::IDENTITY, operation) == Probe::Action::OK);
        assert(cancel(app, operation) == Probe::Action::OK); advanceReads(*app, nowUs());
        assert(!view(operation).pending);
    }
    uint32_t unchanged = 123;
    assert(typedRead(app, 99, 1, ESS::ReadKind::CONFIG, unchanged) == Probe::Action::RESULTS_FULL && unchanged == 123);
    uint32_t control = 0; assert(recover(app, 100, control) == Probe::Action::OK);
    assert(hardware.writes == 0 && app->owner.recovering());
}
void testTypedReadAbsoluteBudgetAndDelayedEvidence() {
    fresh(); timerCapture(); command("@1 read identity\n"); startTx(0);
    const auto deadline = view(1).typedRead->deadlineUs;
    scheduleReply(hardware.writeStarted + 8 * 87 + 1000, registerReply({0x4EEA, 0x1234, 1, 0}));
    advanceHardware(deadline + 10000); loop(); pump(100);
    assert(view(1).typedRead->state == ReadState::SUCCEEDED && hardware.writes == 1);
    assert(app->identity.provenance.latestUs < deadline && app->identity.provenance.deliveredUs > deadline);
    const uint64_t observed = app->identity.provenance.earliestUs;
    command("@2 result 1\n"); command("@3 status\n"); assert(app->identity.provenance.earliestUs == observed);
    fresh(); timerCapture(); command("@1 read config\n"); startTx(0);
    const auto partialDeadline = view(1).typedRead->deadlineUs;
    scheduleReply(hardware.writeStarted + 8 * 87 + 1000, registerReply({0, 1000}));
    advanceHardware(partialDeadline + 10000); loop(); pump(100);
    assert(view(1).typedRead->outcome == MotorControlRS::ReadOutcome::DEADLINE);
    assert(view(1).typedRead->completedSteps == 1 && app->configuration.operationId == 0 && hardware.writes == 1);
    fresh(); timerCapture(); command("@1 read identity\n"); startTx(0);
    const auto lateDeadline = view(1).typedRead->deadlineUs;
    const auto bytes = registerReply({0x4EEA, 0x1234, 1, 0});
    scheduleReply(lateDeadline - bytes.size() * 87 - 500, bytes);
    // Delay beyond the response timeout too: the retained physical closure is
    // already outside the earlier response/request budget, so success is forbidden.
    advanceHardware(lateDeadline + 10000); loop(); pump(100);
    assert(view(1).typedRead->state == ReadState::FAILED && app->identity.operationId == 0 && hardware.writes == 1);
}
void testTypedReadInvalidOwnerEnvelopeCannotReplay() {
    fresh(); timerCapture(); uint32_t operation = 0;
    assert(typedRead(app, 1, 1, ESS::ReadKind::CONFIG, operation) == Probe::Action::OK);
    startTx(0); scheduleReply(hardware.writeStarted + 8 * 87 + 1000, registerReply({0, 1000}));
    // Fault injection at the application handoff: real immutable completions
    // cannot be edited by callers, but a bad adapter must never replay a read.
    for (unsigned i = 0; i < 1000 && !app->owner.result(app->records[0].requestId); ++i) {
        advanceHardware(hardware.time + 10); app->owner.service(uart.sample());
    }
    auto* completion = const_cast<Rtu::Completion*>(app->owner.result(app->records[0].requestId));
    assert(completion && completion->outcome == Rtu::Outcome::SUCCESS);
    ++completion->expected.targetGeneration;
    advanceReads(*app, nowUs());
    assert(view(operation).typedRead->outcome == MotorControlRS::ReadOutcome::TRANSPORT_ERROR);
    assert(view(operation).typedRead->observations[0].transportDetail == -1);
    pump(1000); assert(hardware.writes == 1 && app->configuration.operationId == 0);
}
void testTypedReadCancelSettledIntermediateCannotContinue() {
    fresh(); timerCapture(); uint32_t operation = 0;
    assert(typedRead(app, 1, 1, ESS::ReadKind::CONFIG, operation) == Probe::Action::OK);
    startTx(0); scheduleReply(hardware.writeStarted + 8 * 87 + 1000, registerReply({0, 1000}));
    for (unsigned i = 0; i < 1000 && !app->owner.result(app->records[0].requestId); ++i) {
        advanceHardware(hardware.time + 10); app->owner.service(uart.sample());
    }
    assert(app->owner.result(app->records[0].requestId));
    assert(cancel(app, operation) == Probe::Action::OK);
    advanceReads(*app, nowUs());
    assert(view(operation).typedRead->outcome == MotorControlRS::ReadOutcome::CANCELLED);
    assert(view(operation).typedRead->completedSteps == 1 && app->configuration.operationId == 0);
    pump(1000); assert(hardware.writes == 1);
    assert(cancel(app, operation) == Probe::Action::ALREADY_TERMINAL);
}
void testTypedConfigYieldsBusAndPreservesUnknownHardwareCode() {
    fresh(); timerCapture(); uint32_t configuration = 0, probeOperation = 0;
    assert(typedRead(app, 1, 1, ESS::ReadKind::CONFIG, configuration) == Probe::Action::OK);
    startTx(0);
    assert(probe(app, 2, 1, probeOperation) == Probe::Action::OK);
    readStep(configuration, 0, registerReply({0, 1000}));
    startTx(1); assert(hardware.tx[2] == 0 && hardware.tx[3] == 0 && hardware.tx[5] == 1);
    scheduleReply(hardware.writeStarted + 8 * 87 + 1000, REPLY);
    for (unsigned i = 0; i < 1000 && view(probeOperation).pending; ++i) step();
    assert(view(probeOperation).probe.outcome == Rtu::Outcome::SUCCESS);
    readStep(configuration, 1, registerReply({0, 0, 0}));
    readStep(configuration, 2, registerReply({0, 0, 0}));
    readStep(configuration, 3, registerReply({0, 1, 2, 3, 0}));
    readStep(configuration, 4, registerReply({3, 4000})); pump(100);
    assert(view(configuration).typedRead->state == ReadState::SUCCEEDED && hardware.writes == 6);
    // Exact COM13 readback: undocumented algorithm3 remains valid raw data,
    // with no guessed enum or promotion of motion readiness.
    assert(app->configuration.raw.algorithm == 3 && !app->configuration.algorithmKnown);
    assert(app->configuration.raw.encoderResolution == 4000 && app->configuration.raw.wordOrder == 0);
    assert(app->configuration.inputFunctions[3] == ESS::InputFunction::UNDEFINED);
    assert(!app->configuration.inputLevelKnown[1] && !app->configuration.inputLevelKnown[2]);
}
ESS::ReadContext motionContext(MotorControlRS::ReadTarget target, uint32_t operation,
                              uint64_t started, uint64_t closed, uint16_t motion = 0) {
    ESS::ReadContext context;
    assert(ESS::prepareState(context, target, operation, started, closed + 1000));
    const auto bytes = registerReply({0, motion, 0, 0, 0, 0, 0});
    MotorControlRS::ReadEvent event; event.target = target; event.operationId = operation;
    event.frame = bytes.data(); event.length = bytes.size(); event.qualified = true;
    event.earliestUs = closed - 10; event.latestUs = closed; event.txAccepted = 8;
    assert(ESS::advanceRead(context, event, closed + 20)); return context;
}
void testStateCacheRetainsValuesAcrossFailureAndGenerationChange() {
    MotorControlRS::ReadTarget target; target.id = 1; target.address = 1; target.generation = 1;
    Probe::StateCache cache;
    assert(!cache.blocks[0].valid && !Probe::fresh(cache.blocks[0], target, 1000, 10000));
    Probe::stateAttempt(cache, target, 10, 0, 100);
    const auto success = motionContext(target, 10, 100, 400, 0x10);
    Probe::stateResult(cache, success, 0, 150);
    assert(cache.blocks[0].valid && cache.blocks[0].lastAttemptOk && cache.blocks[0].value.released);
    assert(cache.blocks[0].lastAttemptUs == 100 && cache.blocks[0].lastSuccessUs == 400);
    assert(cache.blocks[0].observedEarliestUs == 150 && Probe::ageUs(cache.blocks[0], 500) == 350);
    assert(!cache.blocks[1].valid && !cache.blocks[2].valid);
    const auto previous = cache.blocks[0];
    Probe::stateAttempt(cache, target, 11, 0, 600);
    ESS::ReadContext failed; assert(ESS::prepareState(failed, target, 11, 600, 2000));
    const uint8_t exception[] = {1, 0x83, 2, 0xC0, 0xF1};
    MotorControlRS::ReadEvent event; event.target = target; event.operationId = 11;
    event.frame = exception; event.length = sizeof(exception); event.qualified = true; event.txAccepted = 8;
    event.earliestUs = 700; event.latestUs = 710;
    assert(ESS::advanceRead(failed, event, 720)); Probe::stateResult(cache, failed, 0, 650);
    assert(cache.blocks[0].valid && !cache.blocks[0].lastAttemptOk);
    assert(cache.blocks[0].lastAttemptStatus.code == MotorControlRS::Err::EXCEPTION);
    assert(cache.blocks[0].lastAttemptUs == 600 && cache.blocks[0].lastSuccessUs == previous.lastSuccessUs);
    assert(cache.blocks[0].value.operationId == previous.value.operationId);
    assert(cache.blocks[0].observedEarliestUs == previous.observedEarliestUs);
    ++target.generation;
    assert(!Probe::current(cache.blocks[0], target) && !Probe::fresh(cache.blocks[0], target, 800, 10000));
    assert(cache.blocks[0].valid && cache.blocks[0].value.target.generation == 1);
}
void testStateCacheLateDeliveryCannotRejuvenateObservation() {
    MotorControlRS::ReadTarget target; target.id = 1; target.address = 1; target.generation = 1;
    Probe::StateCache cache;
    const auto earlier = motionContext(target, 20, 100, 400, 0x10);
    const auto newer = motionContext(target, 21, 500, 800, 0);
    Probe::stateAttempt(cache, target, 21, 0, 500); Probe::stateResult(cache, newer, 0, 550);
    const auto stored = cache.blocks[0];
    Probe::stateResult(cache, earlier, 0, 150);
    assert(cache.blocks[0].value.operationId == 21 && cache.blocks[0].value.enabled);
    assert(cache.blocks[0].lastAttemptOperationId == 21 && cache.blocks[0].lastAttemptOk);
    assert(cache.blocks[0].observedEarliestUs == stored.observedEarliestUs);
    assert(Probe::ageUs(cache.blocks[0], 5000) == 4450);
    assert(!Probe::fresh(cache.blocks[0], target, 5000, 1000));
    assert(Probe::fresh(cache.blocks[0], target, 5000, 0));
    assert(!Probe::fresh(cache.blocks[0], target, stored.observedEarliestUs - 1, 0));
    auto wrongTarget = target; ++wrongTarget.generation;
    assert(!Probe::fresh(cache.blocks[0], wrongTarget, 5000, 0));
    assert(!Probe::fresh(Probe::StateCache::Block(), target, 5000, 0));
    Probe::stateResult(cache, newer, 0, 550);
    assert(cache.blocks[0].deliveredUs == stored.deliveredUs && cache.blocks[0].lastSuccessUs == 800);
    ++target.generation;
    const auto rebound = motionContext(target, 22, 900, 1200, 0);
    Probe::stateAttempt(cache, target, 22, 0, 900); Probe::stateResult(cache, rebound, 0, 950);
    Probe::stateResult(cache, earlier, 0, 150);
    assert(cache.blocks[0].value.operationId == 22 && cache.blocks[0].value.target.generation == 2);
    assert(Probe::current(cache.blocks[0], target));
}
void completeState(uint32_t operation, uint16_t alarm = 0, uint16_t motion = 0) {
    readStep(operation, 0, registerReply({alarm, motion, 0x8005, 0x4002, 0x1234, 0xABCD, 0xFFFF})); pump(100);
}
void testActionEffectsInvalidateHistoricalFreshnessAndReleaseOrigin() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions();
    command("@1 read state\n"); completeState(view(0).operationId);
    const auto prior = app->stateCache.blocks[0];
    assert(Probe::current(prior, app->axis.target));
    app->axis.originKnown = app->axis.encoderOriginKnown = app->axis.softLimitsKnown = true;
    const uint32_t generation = app->axis.generation;
    const uint32_t unsent = actionAdmission(ActionKind::RELEASE, 2);
    assert(cancel(app, unsent) == Probe::Action::OK); advanceActions(*app, nowUs());
    assert(app->axis.originKnown && app->axis.generation == generation);
    assert(Probe::current(app->stateCache.blocks[0], app->axis.target));
    const uint32_t released = actionAdmission(ActionKind::RELEASE, 3);
    startTx(1);
    assert(!app->axis.originKnown && !app->axis.encoderOriginKnown && !app->axis.softLimitsKnown);
    assert(app->axis.generation == generation + 1);
    const auto& invalidated = app->stateCache.blocks[0];
    assert(invalidated.valid && invalidated.invalidatedUs && !Probe::current(invalidated, app->axis.target));
    assert(invalidated.value.rawMotion == prior.value.rawMotion && invalidated.lastSuccessUs == prior.lastSuccessUs);
    assert(invalidated.observedEarliestUs == prior.observedEarliestUs && invalidated.observedLatestUs == prior.observedLatestUs);
    actionStep(released); actionStep(released, registerReply({0, 0x10}));
    assert(app->axis.generation == generation + 1 && !app->axis.originKnown);
    command("@4 read state\n"); completeState(view(0).operationId, 0, 0x10);
    assert(Probe::current(app->stateCache.blocks[0], app->axis.target));
    assert(app->stateCache.blocks[0].value.released && !app->axis.originKnown);
}
void testHostAxisPreparationUsesPublicApiWithoutTraffic() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); command("@1 axis config\n"); contains("\"motion_command\":false");
    assert(app->axis.generation == 1 && app->axis.units.commandStepsPerMotorTurn.source == ScaleSource::ASSUMED);
    command("@2 prepare absolute -9223372036854775808 steps native\n");
    contains("\"effective_native\":-9223372036854775808"); contains("\"displacement_known\":false");
    command("@3 axis config set command 1000\n"); contains("\"ok\":false");
    assert(app->axis.generation == 1 && hardware.writes == 0);
    command("@4 read state\n"); completeState(view(0).operationId);
    command("@5 axis config set relative-bases 1\n"); contains("\"ok\":true");
    command("@6 prepare relative 9007199254740993 steps native actual\n");
    contains("\"effective_native\":9007199254740993"); contains("\"exact_arithmetic\":true");
    command("@7 axis config set command 1000\n"); contains("\"ok\":true");
    command("@8 axis config set gear 5/2\n"); contains("\"ok\":true");
    PositionRequest request; request.configurationGeneration = app->axis.generation;
    request.value = Rational(90); request.unit = PositionUnit::DEGREES; request.frame = CoordinateFrame::LOAD;
    PreparedTarget expected; assert(preparePosition(request, app->axis, nullptr, expected));
    command("@9 prepare relative 90 deg load actual\n");
    const std::string effective = "\"effective_native\":" + std::to_string(expected.effectiveNative);
    contains(effective.c_str()); assert(expected.effectiveNative == 625);
    command("@10 prepare relative 1/2 steps native actual nearest 1/2\n");
    contains("\"effective_native\":0"); contains("\"zero_displacement\":true");
    const auto generation = app->axis.generation;
    command("@11 axis config set position-unit deg\n");
    command("@12 axis config set velocity-unit rpm\n");
    command("@13 axis config set acceleration-unit rad/s2\n");
    assert(app->axis.generation == generation + 3);
    assert(app->axis.units.settings.position == PositionUnit::DEGREES);
    assert(app->axis.units.settings.velocity.position == PositionUnit::TURNS && app->axis.units.settings.velocity.time == TimeUnit::MINUTE);
    assert(app->axis.units.settings.acceleration.position == PositionUnit::RADIANS);
    command("@14 axis origin 0\n"); contains("\"ok\":false");
    assert(!app->axis.originKnown && hardware.writes == 1);
    command("@15 prepare absolute 1 deg load\n"); contains("\"ok\":false");
    command("@16 axis config set acceleration-unit rpm/s2\n"); contains("\"ok\":false");
    assert(app->axis.generation == generation + 3 && hardware.writes == 1);
}
void testAxisConfigurationRequiresFreshIdleEvidenceAndInvalidatesPreparation() {
    using namespace MotorControlRS;
    fresh(5000); timerCapture(); command("@1 read state\n"); completeState(view(0).operationId);
    command("@2 axis config set relative-bases 1\n"); assert(app->axis.generation == 2);
    PositionRequest prior; prior.configurationGeneration = app->axis.generation; prior.value = Rational(3);
    const uint32_t probe = admit(3); startTx(1);
    command("@4 axis config set command 1000\n"); contains("\"ok\":false"); assert(app->axis.generation == 2);
    reply(probe, 1);
    command("@5 axis config set command 1000\n"); contains("\"ok\":true");
    PreparedTarget retained; retained.effectiveNative = 123;
    assert(!preparePosition(prior, app->axis, nullptr, retained) && retained.effectiveNative == 123);
    const auto generation = app->axis.generation;
    advanceHardware(hardware.time + 5000001);
    command("@6 status\n"); command("@7 axis config set gear 1\n"); contains("\"ok\":false");
    assert(app->axis.generation == generation && hardware.writes == 2);
    // Failed/raw history survives, but transport recovery invalidates host targets.
    uint32_t operation = 0; assert(recover(app, 8, operation) == Probe::Action::OK);
    assert(app->axis.generation == generation + 1 && app->axis.target.generation == app->bindingGeneration);
    assert(app->stateCache.blocks[0].valid && app->stateCache.blocks[0].value.target.generation == 1);
    // Exhaustion stays invalid across later recovery/configuration invalidations;
    // an old generation-one preparation must never become usable again.
    app->axis.generation = UINT32_MAX;
    invalidateAxis(*app); assert(app->axis.generation == 0);
    invalidateAxis(*app); assert(app->axis.generation == 0);
    prior.configurationGeneration = 1;
    assert(!preparePosition(prior, app->axis, nullptr, retained) && retained.effectiveNative == 123);
    command("@9 prepare relative 3 steps native actual\n"); contains("\"ok\":false");
    assert(app->axis.generation == 0 && hardware.writes == 2);
}
void testStateReadUnknownBitsAndPassiveQueries() {
    fresh(); timerCapture(); command("@1 read state\n"); const uint32_t operation = view(0).operationId;
    readStep(operation, 0, registerReply({4, 0x8010, 0x8005, 0x4002, 0x1234, 0xABCD, 0xFFFF})); pump(100);
    assert(view(operation).typedRead->state == ReadState::SUCCEEDED && hardware.writes == 1); // One request.
    assert(app->stateCache.blocks[0].valid && app->stateCache.blocks[1].valid && app->stateCache.blocks[2].valid);
    assert(!app->stateCache.blocks[0].value.alarmKnown && app->stateCache.blocks[0].value.rawAlarm == 4);
    assert(app->stateCache.blocks[0].value.released && !app->stateCache.blocks[0].value.enabled);
    const auto& io = app->stateCache.blocks[1].value;
    assert(io.inputs[0] && !io.inputs[1] && io.inputs[2] && io.outputs[1]);
    assert(io.unknownInputBits == 0x8000 && io.unknownOutputBits == 0x4000);
    const auto& feedback = app->stateCache.blocks[2].value;
    assert(!feedback.pairKnown && feedback.positionSource == ESS::PositionSource::UNRESOLVED);
    assert(feedback.rawPositionWords[0] == 0x1234 && feedback.rawPositionWords[1] == 0xABCD && feedback.rawSpeed == 0xFFFF);
    const uint64_t successes[] = {app->stateCache.blocks[0].lastSuccessUs, app->stateCache.blocks[1].lastSuccessUs,
                                app->stateCache.blocks[2].lastSuccessUs};
    assert(successes[0] == successes[1] && successes[1] == successes[2]); // Same transaction.
    command("@2 status\n"); command("@3 health\n");
    assert(hardware.writes == 1);
    command("@4 read identity\n"); const uint32_t identity = view(0).operationId;
    readStep(identity, 0, registerReply({0x4EEA, 0x29, 1, 0})); pump(100);
    for (unsigned i = 0; i < 3; ++i) assert(app->stateCache.blocks[i].lastSuccessUs == successes[i]);
    assert(hardware.writes == 2);
}
void testStateFailedRefreshPreservesPreviousBlocks() {
    fresh(); timerCapture(); command("@1 read state\n"); const uint32_t first = view(0).operationId;
    completeState(first);
    const auto previous = app->stateCache;
    command("@2 read state\n"); const uint32_t second = view(0).operationId;
    readStep(second, 0, {1, 0x83, 2, 0xC0, 0xF1}); pump(100);
    assert(view(second).typedRead->state == ReadState::FAILED && !app->owner.needsRecovery());
    for (unsigned i = 0; i < ESS::STATE_BLOCK_COUNT; ++i) { // A failed read publishes no block.
        const auto& block = app->stateCache.blocks[i];
        assert(block.valid && block.value.operationId == first);
        assert(!block.lastAttemptOk && block.lastAttemptStatus.code == MotorControlRS::Err::EXCEPTION);
        assert(block.lastSuccessUs == previous.blocks[i].lastSuccessUs);
        assert(block.lastAttemptUs > previous.blocks[i].lastAttemptUs);
    }
    assert(app->communicationKnown && app->communicationLatestUs > previous.blocks[1].lastSuccessUs);
    command("@3 health\n"); contains("\"communication\":\"current\"");
    pump(1000); assert(hardware.writes == 2);
}
void testStateDelayedServiceAndStaleConfigurationStayExplicit() {
    fresh(); timerCapture();
    app->configuration.target.id = app->configuration.target.address = 1;
    app->configuration.target.generation = 2; app->configuration.operationId = 77;
    app->configuration.wordOrderKnown = app->configuration.algorithmKnown = true;
    app->configuration.wordOrder = ESS::WordOrder::HIGH_WORD_FIRST;
    app->configuration.algorithm = ESS::ControlAlgorithm::ALGORITHM_1;
    command("@1 read state\n"); const uint32_t operation = view(0).operationId;
    assert(view(operation).typedRead->configOperationId == 0);
    startTx(0); const uint64_t before = hardware.time;
    scheduleReply(hardware.writeStarted + 8 * 87 + 1000, registerReply({0, 0, 0, 0, 0, 0, 0}));
    advanceHardware(before + 50000); loop();
    const auto observed = app->stateCache.blocks[0];
    assert(observed.valid && observed.observedEarliestUs <= hardware.writeStarted);
    assert(observed.observedEarliestUs < observed.observedLatestUs);
    assert(observed.deliveredUs - observed.observedLatestUs > 30000);
    assert(Probe::ageUs(observed, hardware.time) >= 50000);
    pump(100); assert(view(operation).typedRead->state == ReadState::SUCCEEDED);
    assert(!app->stateCache.blocks[2].value.pairKnown);
    const uint64_t earliest = app->stateCache.blocks[0].observedEarliestUs;
    command("@2 status\n"); command("@3 health\n");
    assert(app->stateCache.blocks[0].observedEarliestUs == earliest && hardware.writes == 1);
    command("@4 recover\n");
    MotorControlRS::ReadTarget current; current.id = current.address = 1; current.generation = app->bindingGeneration;
    assert(app->stateCache.blocks[0].valid && !Probe::current(app->stateCache.blocks[0], current));
    for (unsigned i = 0; i < 80000 && app->owner.recovering(); ++i) step();
    assert(!app->owner.recovering() && hardware.writes == 1);
    assert(app->stateCache.blocks[0].observedEarliestUs == earliest);
}
void testNewConfigurationSeparatesHistoricalFeedbackInterpretation() {
    fresh(); timerCapture(); command("@1 read config\n"); const uint32_t firstConfig = view(0).operationId;
    completeConfig(firstConfig, 0, 1);
    command("@2 read state\n"); const uint32_t firstState = view(0).operationId; completeState(firstState);
    const auto previous = app->stateCache.blocks[2];
    assert(previous.value.configOperationId == firstConfig && previous.value.pairKnown);
    assert(previous.value.rawPosition == 0x1234ABCD && previous.value.positionSource == ESS::PositionSource::COMMAND_GIVEN);
    command("@3 status\n"); contains("\"interpretation_current\":true");

    command("@4 read config\n"); const uint32_t secondConfig = view(0).operationId;
    completeConfig(secondConfig, 1, 2);
    const auto& historical = app->stateCache.blocks[2];
    assert(historical.value.configOperationId == firstConfig && historical.value.rawPosition == previous.value.rawPosition);
    assert(historical.value.positionSource == previous.value.positionSource);
    assert(historical.observedEarliestUs == previous.observedEarliestUs && historical.lastSuccessUs == previous.lastSuccessUs);
    assert(!Probe::fresh(historical, app->configuration.target, hardware.time, 5000000));
    assert(historical.invalidatedUs && historical.valid); // Raw history remains; changed decoding needs a new observation.
    command("@5 status\n"); contains("\"interpretation_current\":false");
    const std::string currentConfig = "\"current_config_operation_id\":" + std::to_string(secondConfig);
    contains(currentConfig.c_str());

    command("@6 read state\n"); const uint32_t secondState = view(0).operationId; completeState(secondState);
    const auto& refreshed = app->stateCache.blocks[2];
    assert(refreshed.value.configOperationId == secondConfig && refreshed.value.rawPosition == 0xABCD1234);
    assert(refreshed.value.positionSource == ESS::PositionSource::SUBDIVISION_EQUIVALENT_FEEDBACK);
    assert(refreshed.lastSuccessUs > previous.lastSuccessUs && app->bindingGeneration == 1);
    command("@7 health\n"); contains("\"interpretation_current\":true"); contains(currentConfig.c_str());
    assert(hardware.writes == 12);
}
void pollStep(uint8_t index, const std::vector<uint8_t>& bytes) {
    auto& record = app->records[REQUEST_CAPACITY];
    assert(record.operationId && record.read.step == index);
    const unsigned writes = hardware.writes;
    if (app->runner.phase() != Rtu::Phase::DRAIN) startTx(writes);
    scheduleReply(std::max(hardware.writeStarted + 8 * 87 + 1000, hardware.time + 1000), bytes);
    for (unsigned i = 0; i < 25000 && record.operationId && record.read.state == ReadState::ACTIVE && record.read.step == index; ++i) step();
    assert(!record.operationId || record.read.step != index || record.read.state != ReadState::ACTIVE);
}
void testMonitorDisabledFiniteAndOwnResultRelease() {
    fresh(); timerCapture(); pump(1000); assert(hardware.writes == 0);
    command("@1 monitor\n"); contains("\"enabled\":false");
    command("@2 monitor 99 1\n"); contains("invalid_arguments"); assert(hardware.writes == 0);
    command("@3 monitor 100 1\n");
    assert(app->monitorState.admitted == 1 && app->monitorState.remaining == 0);
    assert(app->latestOperationId == 0 && app->records[REQUEST_CAPACITY].monitored);
    Probe::ResultView unavailable;
    assert(!lookup(app, app->monitorState.operationId, unavailable));
    pollStep(0, registerReply({0, 0, 0, 0, 0, 0, 0})); pump(100);
    assert(!app->monitorState.settings.enabled && !app->monitorState.operationId);
    assert(!app->records[REQUEST_CAPACITY].operationId && hardware.writes == 1);
    Probe::Snapshot cached; snapshot(app, cached); assert(cached.retained == 0 && cached.reserved == 0);
    advanceHardware(hardware.time + 500000); loop(); pump(100); assert(hardware.writes == 1);
    command("@4 status\n"); command("@5 health\n"); assert(hardware.writes == 1);
}
void testMonitorCancellationSettlesTransmission() {
    fresh(); timerCapture(); hardware.txCharacterUs = 1000;
    command("@1 monitor 100 3\n"); startTx(0);
    assert(app->runner.transmitEnabled()); const uint64_t started = hardware.writeStarted;
    command("@2 monitor off\n");
    assert(!app->monitorState.settings.enabled && app->monitorState.cancelled == 1);
    assert(hardware.de == 1 && hardware.writes == 1 && hardware.time < started + 8000);
    command("@3 monitor off\n"); assert(app->monitorState.cancelled == 1);
    for (unsigned i = 0; i < 25000 && app->records[REQUEST_CAPACITY].operationId; ++i) step();
    assert(!app->records[REQUEST_CAPACITY].operationId && !app->runner.transmitEnabled());
    assert(hardware.deReleasedAt >= started + 8000 && hardware.writes == 1);
    assert(app->owner.needsRecovery());
    advanceHardware(hardware.time + 500000); loop(); pump(100); assert(hardware.writes == 1);
    command("@4 monitor off\n"); assert(app->monitorState.cancelled == 1);
}
void testMonitorYieldsToUrgentOwnerAdmission() {
    fresh(); timerCapture(); command("@1 monitor 100 1\n"); startTx(0);
    uint8_t bytes[8]; assert(ESS::buildReadRegisters(1, 0, 1, bytes, sizeof(bytes)) == sizeof(bytes));
    Rtu::BusRequest urgent; urgent.wire.bytes = bytes; urgent.wire.length = sizeof(bytes);
    urgent.wire.replyLength = REPLY.size(); urgent.wire.responseTimeoutUs = app->serial.timing.responseTimeoutUs;
    urgent.wire.replyGapUs = app->serial.timing.replyGapUs; urgent.wire.deadlineUs = nowUs() + REQUEST_US;
    urgent.expected.target = urgent.expected.address = 1; urgent.expected.targetGeneration = app->bindingGeneration;
    urgent.expected.function = 3; urgent.expected.count = 1; urgent.validator = Rtu::essValidator();
    Rtu::RequestId id; assert(app->owner.admitUrgent(urgent, nowUs(), id) == Rtu::BusAdmission::ACCEPTED);
    pollStep(0, registerReply({0, 0, 0, 0, 0, 0, 0})); startTx(1);
    assert(hardware.tx[3] == 0 && hardware.tx[5] == 1); // urgent model read after the in-flight poll.
    scheduleReply(hardware.writeStarted + 8 * 87 + 1000, REPLY);
    for (unsigned i = 0; i < 1000 && !app->owner.result(id); ++i) step();
    assert(app->owner.result(id) && app->owner.result(id)->outcome == Rtu::Outcome::SUCCESS);
    assert(app->owner.release(id)); pump(100);
    assert(hardware.writes == 2 && !app->monitorState.settings.enabled);
}
void testMonitorPressurePreservesUnreadForegroundResults() {
    fresh(); timerCapture();
    for (unsigned i = 0; i < REQUEST_CAPACITY; ++i) {
        const unsigned before = hardware.writes; const uint32_t operation = admit(i + 1);
        reply(operation, before);
    }
    const auto retained = view(1).probe;
    // The drive group's move pool adds ordinary owner results. An independent
    // producer holds those, so every ordinary owner result is unread again.
    std::vector<Rtu::RequestId> held(RESULT_SLOTS - OWNER_URGENT_RECORDS - REQUEST_CAPACITY);
    uint8_t probeBytes[8]; const auto probeLength = ESS::buildProbe(1, probeBytes, sizeof(probeBytes));
    for (auto& id : held) {
        Rtu::BusRequest request;
        request.wire.bytes = probeBytes; request.wire.length = probeLength; request.wire.replyLength = 7;
        request.wire.responseTimeoutUs = app->serial.timing.responseTimeoutUs; request.wire.replyGapUs = app->serial.timing.replyGapUs;
        request.wire.deadlineUs = nowUs() + REQUEST_US;
        request.expected.address = request.expected.target = 1; request.expected.targetGeneration = app->bindingGeneration;
        request.expected.function = 3; request.expected.count = 1; request.validator = Rtu::essValidator();
        const unsigned before = hardware.writes;
        assert(app->owner.admit(request, nowUs(), id) == Rtu::BusAdmission::ACCEPTED);
        startTx(before); scheduleReply(hardware.writeStarted + 8 * 87 + 1000, REPLY);
        for (unsigned i = 0; i < 1000 && !app->owner.result(id); ++i) step();
        assert(app->owner.result(id));
    }
    const unsigned writes = hardware.writes;
    assert(writes == 8 + held.size());
    command("@20 monitor 100 2\n");
    assert(app->monitorState.admitted == 0 && app->monitorState.rejected == 1 && app->monitorState.remaining == 1);
    assert(!app->records[REQUEST_CAPACITY].operationId && hardware.writes == writes);
    advanceHardware(app->monitorState.nextDueUs + 1); loop(); pump(100);
    assert(app->monitorState.rejected == 2 && !app->monitorState.settings.enabled);
    Probe::Snapshot state; snapshot(app, state);
    assert(state.retained == 8 && state.reserved == 0 && hardware.writes == writes);
    assert(view(1).probe.transport.endedUs == retained.transport.endedUs && view(1).probe.rawModel == retained.rawModel);
    assert(!app->stateCache.blocks[0].valid && !app->stateCache.blocks[0].attemptKnown);
    advanceHardware(hardware.time + 500000); loop(); assert(hardware.writes == writes);
}
void testMonitorCheckedFailureHasOneAttemptAndNoFeedback() {
    fresh(); timerCapture(); command("@1 monitor 100 1\n");
    pollStep(0, {1, 0x83, 2, 0xC0, 0xF1}); pump(100);
    assert(!app->records[REQUEST_CAPACITY].operationId && !app->monitorState.settings.enabled);
    assert(app->monitorState.admitted == 1 && app->monitorState.remaining == 0);
    assert(app->stateCache.blocks[0].attemptKnown && !app->stateCache.blocks[0].lastAttemptOk);
    assert(app->stateCache.blocks[0].lastAttemptStatus.code == MotorControlRS::Err::EXCEPTION);
    assert(!app->stateCache.blocks[0].valid && !app->stateCache.blocks[1].valid && !app->stateCache.blocks[2].valid);
    assert(!app->owner.needsRecovery() && hardware.writes == 1);
    advanceHardware(hardware.time + 500000); loop(); pump(100); assert(hardware.writes == 1);
}
void driverStep(uint32_t operation, const std::vector<uint8_t>& supplied) {
    auto* record = findRecord(*app, operation); assert(record && record->kind == App::OperationKind::DRIVER);
    const uint8_t oldStep = record->driver.step;
    const unsigned before = hardware.writes;
    if (app->runner.phase() != Rtu::Phase::DRAIN && app->runner.phase() != Rtu::Phase::HOLD && app->runner.phase() != Rtu::Phase::RECEIVE) startTx(before);
    scheduleReply(std::max(hardware.writeStarted + 8 * 87 + 1000, hardware.time + 1000), supplied);
    for (unsigned i = 0; i < 25000 && record->driver.state == ReadState::ACTIVE && record->driver.step == oldStep; ++i) step();
    assert(record->driver.state != ReadState::ACTIVE || record->driver.step != oldStep);
    if (record->driver.state != ReadState::ACTIVE) pump(100);
}
void segmentBaseline() {
    fresh(); timerCapture();
    const auto probeId = admit(); reply(probeId, 0); assert(release(app, probeId) == Probe::Action::OK);
    command("@2 read state\n"); const auto stateId = app->latestOperationId;
    readStep(stateId, 0, registerReply({0, 1, 0, 0, 0, 0, 0}));
    assert(release(app, stateId) == Probe::Action::OK);
    command("@3 io read\n"); const auto ioId = app->latestOperationId;
    driverStep(ioId, registerReply({0, 1, 2, 3, 0})); driverStep(ioId, registerReply({0, 0, 0})); driverStep(ioId, registerReply({0}));
    assert(release(app, ioId) == Probe::Action::OK);
}
void testSegmentRoutesStoredSettlementAndNoImplicitTrigger() {
    segmentBaseline();
    command("@4 segment position 16 read\n"); contains("\"result\":\"accepted\"");
    const auto baseline = app->latestOperationId;
    startTx(hardware.writes);
    assert(hardware.tx[3] == 0xBA && hardware.tx[5] == 5);
    driverStep(baseline, registerReply({0x1234, 0xABCD, 120, 100, 100}));
    contains("\"segment_index\":16"); contains("\"driver_group\":\"position_segment\"");
    assert(app->segmentSettings.segmentIndex == 16 && app->segmentSettings.raw[3] == 0x1234);
    assert(release(app, baseline) == Probe::Action::OK);
    const auto before = hardware.writes;
    // Wired bench 13: a stored PT target is written alone; a combined candidate is invalid before TX.
    command("@5 segment position 16 set speed 60 target 0\n"); contains("\"result\":\"invalid\""); assert(hardware.writes == before);
    command("@6 segment position 16 set speed 60 acceleration 90\n"); contains("accepted");
    const auto update = app->latestOperationId; auto* record = findRecord(*app, update);
    assert(record->axisReserved && record->driver.prerequisites.allowEchoReadback);
    // Unwired passive origin/limit assignments permit stored settings, without
    // clearing them or pretending that they are disabled functions.
    assert(record->driver.prerequisites.externalTriggerInhibitedQualified);
    // The passive evidence window spans the state sample and the later I/O settings read.
    const auto& io = app->stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
    assert(io.observedLatestUs < app->ioSettings.provenance[2].latestUs && app->ioSettings.provenance[2].count);
    assert(record->driver.prerequisites.triggerEarliestUs == io.observedEarliestUs &&
           record->driver.prerequisites.triggerLatestUs == app->ioSettings.provenance[2].latestUs);
    startTx(before); const std::vector<uint8_t> echo(hardware.tx.begin(), hardware.tx.end());
    driverStep(update, echo); assert(!record->driver.progress[0].acknowledged);
    driverStep(update, registerReply({60}));
    startTx(hardware.writes); const std::vector<uint8_t> echo2(hardware.tx.begin(), hardware.tx.end());
    driverStep(update, echo2); driverStep(update, registerReply({90}));
    assert(!view(update).pending && record->driver.outcome == ESS::DriverOutcome::SUCCESS);
    assert(!record->driver.uncertain && record->driver.progress[0].execution == MotorControlRS::ActionExecution::UNKNOWN);
    assert(record->driver.progress[0].readbackKnown && !record->axisReserved);
    assert(hardware.writes == before + 4 && !app->owner.needsRecovery());
    const auto retained = record->driver.observations[0].deliveredUs;
    command("@7 result\n"); assert(record->driver.observations[0].deliveredUs == retained);
    assert(!writeResponseConfirmed && app->ioSettings.operationId == 0);
}
void testSegmentIndexCancellationAndTriggerPolicy() {
    fresh(); timerCapture();
    ESS::DriverRequest invalidGroup; invalidGroup.group = static_cast<ESS::DriverGroup>(255); uint32_t untouched = 999;
    assert(startDriver(app,99,1,ESS::DriverKind::READ,invalidGroup,untouched) == Probe::Action::INVALID && untouched == 999);
    for (const char* invalid : {"segment position 0 read\n", "segment speed 17 read\n", "segment start 1 set value 1.0\n", "segment start 1 set value 1 value 2\n", "segment speed 1 set target 1\n"}) command(invalid);
    assert(hardware.writes == 0 && app->nextOperationId == 1);
    command("@20 segment speed 1 read\n"); const auto id = app->latestOperationId;
    command("@21 cancel\n"); pump(1000); assert(!view(id).pending && hardware.writes <= 1);
    segmentBaseline();
    command("@4 segment start 1 read\n"); const auto baseline = app->latestOperationId;
    driverStep(baseline, registerReply({50})); assert(release(app, baseline) == Probe::Action::OK);
    const auto before = hardware.writes;
    app->inputWiring[0] = MotorControlRS::InputWiring::UNKNOWN;
    // Unknown wiring needs stated SEGMENT facts: named, before TX (wired bench 03).
    command("@5 segment start 1 set value 60\n"); contains("\"result\":\"qualification_required\"");
    contains("\"reason\":\"input_facts_required\",\"purpose\":\"segment\""); assert(hardware.writes == before);
    app->inputWiring[0] = MotorControlRS::InputWiring::UNCONNECTED;
    app->ioSettings.raw[7] = 0x8000;
    command("@6 segment start 1 set value 60\n"); contains("invalid"); assert(hardware.writes == before);
    app->ioSettings.raw[7] = 0;
    app->stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)].value.rawInputs = 1;
    command("@7 segment start 1 set value 60\n"); contains("invalid"); assert(hardware.writes == before);
    app->stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)].value.rawInputs = 0;
    command("@8 segment start 16 set value 60\n"); contains("invalid"); assert(hardware.writes == before);
    app->ioSettings.raw[8] = 17; // Not a passive assignment; no trigger policy can be inferred.
    command("@9 segment start 1 set value 60\n"); contains("\"reason\":\"input_facts_required\""); assert(hardware.writes == before);
}
void testSegmentRecoveryCancelsReadbackContinuation() {
    segmentBaseline();
    command("@4 segment speed 16 read\n"); const auto baseline = app->latestOperationId;
    driverStep(baseline, registerReply({50,100,100}));
    assert(release(app,baseline) == Probe::Action::OK);
    command("@5 segment speed 16 set speed 60 acceleration 90\n");
    const auto update = app->latestOperationId; startTx(hardware.writes);
    const auto writes = hardware.writes;
    command("@6 recover\n"); const auto recovery = app->recovery.operationId;
    for (unsigned i = 0; i < 80000 && (app->owner.recovering() || view(update).pending); ++i) step();
    const auto& c = *view(update).driverContext;
    assert(c.outcome == ESS::DriverOutcome::CANCELLED && c.uncertain);
    assert(c.effects == static_cast<uint32_t>(ESS::DriverField::SEGMENT_SPEED));
    assert(c.progress[0].execution == MotorControlRS::ActionExecution::UNKNOWN && !c.progress[0].readbackKnown);
    assert(c.progress[1].execution == MotorControlRS::ActionExecution::NOT_TRANSMITTED);
    assert(view(recovery).recoveryResult.outcome == Rtu::RecoveryOutcome::RECOVERED && !axisReserved(*app,1));
    pump(100); assert(hardware.writes == writes && view(update).driverContext->uncertain);
}
#if MOTORCONTROLRS_LOAD_FIXTURE
void waitBroadcast(uint32_t operation) {
    for (unsigned i = 0; i < 1000 && view(operation).pending; ++i) step(1000);
    assert(!view(operation).pending); pump();
}
void testBroadcastFixtureRouteAcceptsOnlyListedFrames() {
    using namespace MotorControlRS;
    for (std::size_t i = 0; i < BROADCAST_FRAME_COUNT; ++i) {
        const uint8_t* f = BROADCAST_FRAMES[i];
        assert(TestCrc::modbus(f, 6) == static_cast<uint16_t>(f[6] | f[7] << 8));
        Rtu::Request r; r.bytes = f; r.length = 8; r.silenceUs = BROADCAST_WINDOW_US;
        Rtu::Expectation e; e.function = 6; e.count = 1;
        e.first = static_cast<uint16_t>(f[2] << 8 | f[3]); e.value = static_cast<uint16_t>(f[4] << 8 | f[5]);
        assert(listedBroadcast(e, r));
        uint8_t changed[8];
        for (std::size_t b = 0; b < 8; ++b) {
            std::memcpy(changed, f, 8); changed[b] ^= 1; r.bytes = changed;
            assert(!listedBroadcast(e, r));
        }
        r.bytes = f; e.address = 1; assert(!listedBroadcast(e, r));
        e.address = 0; ++e.value; assert(!listedBroadcast(e, r));
        --e.value; r.silenceUs = 0; assert(!listedBroadcast(e, r));
    }
    fresh(); timerCapture();
    uint32_t unchanged = 77;
    assert(startBroadcast(*app, 1, static_cast<Probe::BroadcastFrame>(5), 0, unchanged) == Probe::Action::INVALID);
    assert(startBroadcast(*app, 1, static_cast<Probe::BroadcastFrame>(8), 2, unchanged) == Probe::Action::INVALID);
    assert(startBroadcast(*app, 1, Probe::BroadcastFrame::ACCEL_300, 2, unchanged) == Probe::Action::INVALID);
    for (const char* line : {"@1 broadcast accel 302\n", "@2 broadcast\n", "@3 broadcast stop normal 1\n",
                             "@4 broadcast start absolute\n", "@5 broadcast raw 00 06\n"}) {
        command(line); contains("invalid_arguments");
    }
    assert(unchanged == 77 && hardware.writes == 0 && !app->owner.pending());
}
void testBroadcastSilentWindowInvalidatesEveryDrive() {
    fresh(); timerCapture(); qualifyActions();
    app->identity.operationId = 5; app->configuration.operationId = 6; app->controlSettings.operationId = 7;
    const auto generation = app->axis.generation;
    command("@1 broadcast accel 300\n"); contains("\"result\":\"accepted\"");
    const uint32_t operation = view(0).operationId;
    startTx(0);
    assert(hardware.tx == std::vector<uint8_t>(BROADCAST_FRAMES[0], BROADCAST_FRAMES[0] + 8));
    for (unsigned i = 0; i < 150; ++i) step(1000);
    assert(view(operation).pending && app->identity.operationId == 5); // Window still open.
    waitBroadcast(operation);
    const auto& p = view(operation).probe;
    assert(p.broadcast && p.outcome == Rtu::Outcome::SENT && p.transport.reason == Rtu::Reason::SILENT);
    assert(p.executionUnknown && p.rxLength == 0 && !app->owner.needsRecovery() && hardware.writes == 1);
    contains("\"type\":\"broadcast\""); contains("\"frame\":\"accel_300\""); contains("\"outcome\":\"sent\"");
    contains("\"confirmed\":false"); contains("\"window_us\":200000");
    assert(!app->identity.operationId && !app->configuration.operationId && !app->controlSettings.operationId);
    assert(!app->knownTargets[0] && app->axis.generation == generation + 1);

    // Any byte in the window is a finding that needs explicit recovery.
    fresh(); timerCapture();
    command("@2 broadcast accel 301\n"); contains("\"result\":\"accepted\"");
    const uint32_t heard = view(0).operationId;
    startTx(0);
    scheduleReply(hardware.writeStarted + 8 * 87 + 5000, {0x00, 0x86, 0x02});
    waitBroadcast(heard);
    assert(view(heard).probe.transport.reason == Rtu::Reason::UNEXPECTED_RX);
    assert(view(heard).probe.outcome == Rtu::Outcome::TRANSPORT && view(heard).probe.rxLength == 3);
    assert(app->owner.needsRecovery()); contains("\"rx_hex\":\"008602\"");
    command("@3 broadcast stop fast\n"); contains("\"result\":\"recovery_required\"");
    assert(hardware.writes == 1);
}
void testUnconfirmedFrameKeepsEveryReplyByteUnread() {
    using namespace MotorControlRS;
    const uint8_t probe[] = {0x02, 0x03, 0x00, 0x00, 0x00, 0x01, 0x84, 0x39};
    const uint8_t baud[] = {0x02, 0x06, 0x00, 0x14, 0x00, 0x00, 0xC9, 0xFD};
    const uint8_t save[] = {0x02, 0x06, 0x00, 0x2D, 0x00, 0x42, 0x99, 0xC1};
    const uint8_t* frames[] = {probe, baud, save};
    for (std::size_t i = 0; i < 3; ++i) {
        uint8_t built[8];
        const auto kind = static_cast<Probe::BroadcastFrame>(static_cast<std::size_t>(Probe::BroadcastFrame::UNREAD_PROBE) + i);
        assert(buildUnread(kind, 2, built) && std::memcmp(built, frames[i], 8) == 0);
        Rtu::Request r; r.bytes = frames[i]; r.length = 8; r.silenceUs = BROADCAST_WINDOW_US;
        Rtu::Expectation e; e.address = 2; e.function = frames[i][1]; e.count = 1;
        e.first = static_cast<uint16_t>(frames[i][2] << 8 | frames[i][3]);
        if (e.function == 6) e.value = static_cast<uint16_t>(frames[i][4] << 8 | frames[i][5]);
        assert(listedUnread(e, r) && !listedBroadcast(e, r));
        uint8_t changed[8];
        for (std::size_t b = 0; b < 8; ++b) {
            std::memcpy(changed, frames[i], 8); changed[b] ^= 1; r.bytes = changed;
            assert(!listedUnread(e, r));
        }
        r.bytes = frames[i]; e.address = 3; assert(!listedUnread(e, r));
        e.address = 2; r.silenceUs = 0; assert(!listedUnread(e, r));
        r.silenceUs = BROADCAST_WINDOW_US; r.replyLength = 7; assert(!listedUnread(e, r));
    }
    fresh(); timerCapture();
    for (const char* line : {"@1 unconfirmed 0 probe\n", "@2 unconfirmed 248 probe\n", "@3 unconfirmed 2\n",
                             "@4 unconfirmed 2 baud 115200\n", "@5 unconfirmed 2 baud 38400 stationary route-back\n",
                             "@6 unconfirmed 2 save\n", "@7 unconfirmed 2 probe extra\n", "@8 unconfirmed 2 raw 02 06\n"}) {
        command(line); contains("invalid_arguments");
    }
    assert(hardware.writes == 0 && !app->owner.pending());
    // The probe leaves once; an early corrupted reply is kept as unread evidence.
    command("@9 unconfirmed 2 probe\n"); contains("\"result\":\"accepted\"");
    const uint32_t operation = view(0).operationId;
    startTx(0);
    assert(hardware.tx == std::vector<uint8_t>(probe, probe + 8));
    scheduleReply(hardware.writeStarted + 8 * 87 + 400, {0xE2, 0xE3, 0xE2});
    waitBroadcast(operation);
    const auto& p = view(operation).probe;
    assert(p.transport.reason == Rtu::Reason::UNEXPECTED_RX && p.outcome == Rtu::Outcome::TRANSPORT && p.rxLength == 3);
    assert(app->owner.needsRecovery() && hardware.writes == 1 && !app->modelKnown);
    contains("\"type\":\"unconfirmed\""); contains("\"ok\":true"); contains("\"address\":2");
    contains("\"frame\":\"probe\""); contains("\"confirmed\":false"); contains("\"rx_hex\":\"E2E3E2\"");
    contains("\"tx_hex\":\"020300000001843");
    command("@10 unconfirmed 2 save stationary route-back\n"); contains("\"result\":\"recovery_required\"");
    assert(hardware.writes == 1);
    // A silent window is ok too, and still not a confirmation.
    fresh(); timerCapture();
    command("@11 unconfirmed 2 baud 115200 stationary route-back\n"); contains("\"result\":\"accepted\"");
    const uint32_t write = view(0).operationId;
    startTx(0);
    assert(hardware.tx == std::vector<uint8_t>(baud, baud + 8));
    waitBroadcast(write);
    assert(view(write).probe.transport.reason == Rtu::Reason::SILENT && !app->owner.needsRecovery());
    contains("\"frame\":\"baud_115200\""); contains("\"ok\":true"); contains("\"confirmed\":false");
}
void testBroadcastStopPassesReservationAndUnicastStopWaitsForWindow() {
    using namespace MotorControlRS;
    fresh(); timerCapture(); qualifyActions();
    app->actionConflicts[0] |= 2; // A possibly moving drive 1 reserves its axis.
    command("@1 broadcast start relative\n"); contains("\"result\":\"busy\"");
    command("@2 broadcast accel 300\n"); contains("\"result\":\"busy\"");
    assert(hardware.writes == 0);
    command("@3 broadcast stop fast\n"); contains("\"result\":\"accepted\"");
    const uint32_t stopAll = view(0).operationId;
    startTx(0);
    assert(hardware.tx == std::vector<uint8_t>(BROADCAST_FRAMES[4], BROADCAST_FRAMES[4] + 8));
    // The unicast stop is admitted at once and sent only after the window closes.
    const uint32_t stop = actionAdmission(ActionKind::STOP, 4);
    for (unsigned i = 0; i < 150; ++i) step(1000);
    assert(hardware.writes == 1 && view(stopAll).pending);
    waitBroadcast(stopAll);
    assert(view(stopAll).probe.outcome == Rtu::Outcome::SENT);
    assert(app->actionConflicts[0] & 2); // An unconfirmed broadcast never clears it.
    actionStep(stop);
    assert(hardware.writes == 2 && hardware.tx[0] == 1 && hardware.tx[3] == 0x27);
}
void testBroadcastStopCancelsQueuedTargetPair() {
    fresh(); timerCapture(); qualifyActions();
    command("@1 read identity\n"); readStep(view(0).operationId, 0, registerReply({0x4EEA, 0x0029, 1, 0}));
    command("@2 read config\n"); const auto config = view(0).operationId;
    readStep(config, 0, registerReply({0, 1000}));
    readStep(config, 1, registerReply({0, 0, 0}));
    readStep(config, 2, registerReply({0, 0, 0}));
    readStep(config, 3, registerReply({0, 0, 0, 0, 0}));
    readStep(config, 4, registerReply({3, 4000}));
    command("@3 read state\n"); readStep(view(0).operationId, 0, registerReply({0, 1, 0, 0, 0, 0, 0}));
    const auto before = hardware.writes;
    command("@4 target-pair update 1 65538 196612 triggers-inhibited\n"); contains("accepted");
    const auto id = view(0).operationId;
    startTx(before);
    scheduleReply(hardware.time + 2000, registerReply({1, 2}));
    for (unsigned i = 0; i < 25000 && !app->targetPair.view.priorKnown; ++i) step();
    assert(app->targetPair.view.priorKnown && app->targetPair.view.pending && hardware.writes == before + 1);
    command("@5 broadcast stop fast\n"); contains("accepted");
    const auto stop = view(0).operationId;
    startTx(before + 1); waitBroadcast(stop);
    Probe::TargetPairResult pair;
    assert(copyTargetPair(id, pair) && !pair.pending && pair.cancelled && !pair.writeEvidence.txAccepted);
    assert(hardware.writes == before + 2 && hardware.tx == TestCrc::crc({0, 6, 0, 0x27, 2, 0}));
}
void testLoadLocalAdmission() {
    fresh(); command("@1 load\n"); contains("\"command\":\"load\"");
    command("@2 load 1000 5000 32\n"); Probe::LoadSnapshot settings;
    assert(load(app, nullptr, settings) == Probe::Action::OK);
    assert(settings.settings.workUs == 1000 && settings.settings.ownerDelayUs == 5000 && settings.settings.consoleBytes == 32);
    command("@3 load 0 0 0\n");
    const uint32_t operation = admit(4); startTx(0);
    command("@5 load\n"); contains("\"command\":\"load\"");
    command("@6 load 1000 1000 1\n"); contains("\"result\":\"busy\"");
    reply(operation, 0);
    assert(view(operation).probe.outcome == Rtu::Outcome::SUCCESS && hardware.writes == 1);
}
void testLoadDelayExhaustsSetupTxBudgetWithoutTransmission() {
    fresh(); command("@1 load 0 20000 0\n");
    Serial.input = "@2 probe\n";
    for (unsigned i = 0; i < 100 && !Serial.input.empty(); ++i) step();
    assert(Serial.input.empty());
    const uint32_t operation = view(0).operationId;
    for (unsigned i = 0; i < 100 && app->runner.phase() != Rtu::Phase::SETUP; ++i) step(100);
    assert(app->runner.phase() == Rtu::Phase::SETUP && hardware.de == 1 && hardware.writes == 0);
    // The real fixture delays every active owner service, including SETUP.
    // Its 20 ms setting plus service jitter exceeds the unchanged 20 ms
    // DE-to-TX deadline before the port's write callback may be called.
    advanceHardware(hardware.time + 20050); loop(); pump();
    const auto failed = view(operation).probe;
    assert(failed.transport.reason == Rtu::Reason::TX_TIMEOUT);
    assert(failed.transport.txAccepted == 0 && !failed.executionUnknown);
    assert(!app->owner.active() && app->owner.needsRecovery());
    assert(!app->runner.transmitEnabled() && hardware.de == 0 && hardware.writes == 0);
    assert(uart.stats().faults == 0);
    pump(1000);
    assert(view(operation).probe.transport.reason == Rtu::Reason::TX_TIMEOUT && hardware.writes == 0);
    command("@3 probe\n"); contains("\"result\":\"recovery_required\"");
    assert(hardware.writes == 0);
}
#endif
}
static void testDefaultAgeKeepsEstablishedHostEvidence() {
    fresh(); timerCapture();
    assert(app->options.observationMaxAgeMs == 0);
    command("@1 read state\n"); completeState(view(0).operationId);
    const auto writes = hardware.writes;
    advanceHardware(hardware.time + 31000000);
    command("@2 axis config set command 1000\n"); contains("\"ok\":true");
    assert(hardware.writes == writes);
    uint32_t recovery = 0;
    assert(recover(app, 3, recovery) == Probe::Action::OK);
    for (unsigned i = 0; i < 80000 && app->owner.recovering(); ++i) step();
    assert(!app->owner.needsRecovery() && !Probe::current(app->stateCache.blocks[0], app->axis.target));
    command("@3 axis config set gear 1\n"); contains("\"ok\":false");
    assert(hardware.writes == writes);
}
void testRuntimeWitnessSurvivesResetWithoutMotorState() {
    RuntimeWitness::retained.magic = 0;
    fresh();
    assert(RuntimeWitness::previous.magic == 0);
    RuntimeWitness::service(123456, 42, 3, 200);
    RuntimeWitness::mark(RuntimeWitness::OUTPUT_WRITE);
    fresh();
    Probe::Snapshot diagnostic;
    snapshot(app, diagnostic);
    assert(diagnostic.previousRuntimeValid && diagnostic.previousRuntimeStage == RuntimeWitness::OUTPUT_WRITE);
    assert(diagnostic.previousRuntimeUptimeMs == 123456 && diagnostic.previousRuntimeInputLines == 42);
    assert(diagnostic.previousRuntimeOutputQueued == 3 && diagnostic.previousRuntimeOutputBlocked == 200);
    assert(!app->axis.originKnown && app->bootOriginPending && hardware.writes == 0);
}
void testOwnerWatchdogTracksCompletedTurnsAndBlocksAdmissionOnFeedFailure() {
    fresh();
    assert(hardware.heapChecks == 1 && hardware.watchdogSubscribed);
    assert(hardware.watchdogPanic && hardware.watchdogTimeoutMs == 5000 && hardware.watchdogIdleMask == 1);
    const unsigned initialFeeds = hardware.watchdogFeeds;
    Serial.writeCapacity = 0;
    command("@1 status\n@2 drv\n");
    for (unsigned i = 0; i < 150; ++i) step(1000);
    assert(OwnerWatchdog::completedLoops > 150 && hardware.watchdogFeeds > initialFeeds);
    assert(app->outputCount && hardware.writes == 0); // Backpressure returns; owner still completes turns.
    Serial.writeCapacity = 4096;
    hardware.watchdogFeedResult = 17;
    for (unsigned i = 0; i < 150 && platformReady; ++i) step(1000);
    assert(!platformReady && OwnerWatchdog::error == 17);
    command("@3 probe\n"); contains("\"result\":\"unavailable\"");
    assert(hardware.writes == 0);
    const unsigned failedFeeds = hardware.watchdogFeeds;
    pump(); assert(hardware.watchdogFeeds == failedFeeds); // Fault is not silently repaired/retried.
}
void testSharedUsbDriverOwnershipAndBoundedAdmission() {
    fresh();
    assert(usbHardware.installed && usbHardware.installs == 1);
    assert(usbHardware.maskCalls == 1 && usbHardware.enableAtInstall == 0);
    assert(usbHardware.interruptRaw == 0x208); // Keep pending TX-empty/FIFO status.
    assert(!Platform::beginConsole() && usbHardware.installs == 1);
    uint8_t bytes[65] = {};
    const auto writes = usbHardware.writes;
    assert(Platform::writeConsole(bytes, 65) == 0 && usbHardware.writes == writes);
    assert(Platform::writeConsole(nullptr, 1) == 0 && Platform::writeConsole(bytes, 0) == 0);
    Serial.output.clear(); Serial.writeCapacity = 63;
    assert(Platform::writeConsole(bytes, 64) == 0 && Serial.output.empty());
    Serial.writeCapacity = 64;
    assert(Platform::writeConsole(bytes, 64) == 64 && Serial.output.size() == 64);
    // Every fake SDK call asserts a zero tick timeout; no wait/flush loop exists.
    assert(hardware.writes == 0);
}
int main() {
    testSharedUsbDriverOwnershipAndBoundedAdmission();
    testOwnerWatchdogTracksCompletedTurnsAndBlocksAdmissionOnFeedFailure();
    testRuntimeWitnessSurvivesResetWithoutMotorState();
    testDefaultAgeKeepsEstablishedHostEvidence();
    std::printf("Storage bytes: App=%zu Record=%zu Console=%zu ReadContext=%zu PreparedRead=%zu Identity=%zu Config=%zu StateCache=%zu StateObservation=%zu\n",
        sizeof(App), sizeof(App::Record), sizeof(Probe::Console), sizeof(ESS::ReadContext), sizeof(ESS::PreparedRead),
        sizeof(ESS::IdentityObservation), sizeof(ESS::ConfigObservation), sizeof(Probe::StateCache), sizeof(ESS::StateObservation));
    testSegmentRoutesStoredSettlementAndNoImplicitTrigger(); testSegmentIndexCancellationAndTriggerPolicy();
    testSegmentRecoveryCancelsReadbackContinuation();
    testSuccessfulProbeAndReset(); testCheckedExceptionAndParserRejection();
    testActionGateAndSeparateAcknowledgement(); testAlarmClearStartsEnableWait(); testEnableWaitOption();
    testStopSupersedesOnlyAfterAdmissionAndSettlesInflight();
    testNormalStopObservesLegalRampWithoutReplay(); testDelayedReleaseIsObservedWithoutReplay();
    testStopUsesReservedCapacityAndFullAdmissionPreservesWork();
    testRepeatedStopPreservesEvidenceAndReservedCapacity();
    testSuccessfulStopsDoNotFillOrdinaryResults();
    testRepeatedStopCannotDiscardUndeliveredResult();
    testRepeatedStopAdmissionFailureKeepsPreviousResult();
    testUncertainStopSurvivesReleaseRecoveryAndCanBeStoppedAgain(); testBadActionReplyKeepsCodecEvidenceAndNoReplay();
    testRetainedUnknownWriteSurvivesInspectionResetAndRecovery();
    testUnknownActionExceptionKeepsReservationAcrossReleaseAndRecovery();
    testAlarmClearAgainstHistoricalConflict();
    testAcceptedStopRetainsBothResultsWhenInterruptedWriteLaterFails();
    testStopKeepsKnownTargetAfterUnrelatedReadAndAction();
    for (const char* mode : {"off", "raw", "decoded"})
        testStopAndInterruptedResultSurviveBlockedConsole(mode);
    testActionEffectsInvalidateHistoricalFreshnessAndReleaseOrigin();
    testCaptureReadUsesOwnerAndPreservesModel(); testCaptureReadRejectsMalformedRepliesAndArguments();
    testExperimentReadUsesOwnerAndKeepsEvidence();
    testActiveConsoleAndBoundedInputOutput(); testQueuePressureAndQueuedCancellation();
    testOutputBackpressureKeepsTransportAndTerminal(); testOutputTurnDrainsSeveralLinesWithinBudget();
    testFullRetainedResultsAndIndependentRecovery();
    testSaturatedUsbDoesNotBlockCancellation();
    testRecoveryWaitsForPhysicalSettlementAndSeparateGuard(); testCaptureFaultAndExplicitRecovery();
    testRecoveryExpiryStillSettlesDriverAndRetainsBothResults(); testRetainedTimingDiagnosticsSurviveLaterTransaction();
    testUnsentCancellationPreservesCachedObservation(); testRecoveryInvalidationIgnoresOutputAndOccursOnce();
    testDelayedCaptureKeepsObservationAge();
    testLookupReplacesReusedResultView(); testExpiredRecoveryDoesNotResetIdleAdapter();
    testBlockedOutputDoesNotBlockNewerCachedObservation(); testSnapshotReportsEarliestActiveAndRecoveryDeadline();
    testCheckedExceptionKeepsValidModelAndAge(); testBadCrcKeepsValidModelAndAge();
    testDelayedHarvestKeepsSuccessIndependentOfLatestFailure();
    testTypedReadRoutesAndAtomicPublication(); testTypedReadPartialCancelRecoveryAndRetention();
    testFailedConfigRefreshInvalidatesOnlyContradictedCurrentKnowledge();
    testFailedDriveAndInputRefreshInvalidateCheckedChanges();
    testTypedReadPressureAndInvalidArguments();
    testTypedReadAbsoluteBudgetAndDelayedEvidence(); testTypedReadInvalidOwnerEnvelopeCannotReplay();
    testTypedReadCancelSettledIntermediateCannotContinue();
    testTypedConfigYieldsBusAndPreservesUnknownHardwareCode();
    testStateCacheRetainsValuesAcrossFailureAndGenerationChange();
    testStateCacheLateDeliveryCannotRejuvenateObservation();
    testStateReadUnknownBitsAndPassiveQueries(); testStateFailedRefreshPreservesPreviousBlocks();
    testHostAxisPreparationUsesPublicApiWithoutTraffic();
    testAxisConfigurationRequiresFreshIdleEvidenceAndInvalidatesPreparation();
    testStateDelayedServiceAndStaleConfigurationStayExplicit(); testMonitorDisabledFiniteAndOwnResultRelease();
    testNewConfigurationSeparatesHistoricalFeedbackInterpretation();
    testMonitorCancellationSettlesTransmission(); testMonitorYieldsToUrgentOwnerAdmission();
    testMonitorPressurePreservesUnreadForegroundResults(); testMonitorCheckedFailureHasOneAttemptAndNoFeedback();
#if MOTORCONTROLRS_LOAD_FIXTURE
    testBroadcastFixtureRouteAcceptsOnlyListedFrames();
    testBroadcastSilentWindowInvalidatesEveryDrive();
    testUnconfirmedFrameKeepsEveryReplyByteUnread();
    testBroadcastStopPassesReservationAndUnicastStopWaitsForWindow();
    testBroadcastStopCancelsQueuedTargetPair();
    testLoadLocalAdmission();
    testLoadDelayExhaustsSetupTxBudgetWithoutTransmission();
#endif
    app->~App(); std::free(app); app = nullptr;
}
