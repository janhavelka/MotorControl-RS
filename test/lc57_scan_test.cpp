// SPDX-License-Identifier: MIT
#include "fakes/esp32_uart/Lc57AppFixture.h"

namespace {
using ScanPhase = Probe::DiscoveryPhase;
using ScanOutcome = Probe::DiscoveryOutcome;
using ScanCommand = Probe::DiscoveryCommandKind;

Probe::Action scanCommand(ScanCommand kind, const Probe::DiscoverySettings& settings = Probe::DiscoverySettings()) {
    Probe::DiscoveryCommand command;
    command.kind = kind;
    command.settings = settings;
    Probe::DiscoveryView view;
    return requestDiscovery(&command, view);
}

Probe::DiscoverySettings scanSettings() {
    Probe::DiscoverySettings settings;
    settings.profile = DriveProfile::LICHUAN_LC57BK;
    settings.first = 2; settings.last = 3;
    return settings;
}

void waitPhase(ScanPhase phase) {
    for (unsigned i = 0; i < 250000 && app->discovery.phase != phase; ++i) step();
    assert(app->discovery.phase == phase);
}

void scanTx(unsigned previous, uint8_t address) {
    waitReadTx(previous);
    assert(hardware.tx == frame({address, 3, 0, 0x10, 0, 1}));
    const auto* expected = app->owner.activeExpectation();
    assert(expected && expected->address == address && expected->first == 0x10 && expected->profile == DriveProfile::LICHUAN_LC57BK);
}

void lcScanParity() {
    for (bool cli : {false, true}) {
        fresh(); changeBaud(38400);
        command("@1 debug decoded");
        if (cli) {
            command("@2 discover profile lichuan_lc57bk_rs485 addresses 2 3");
            contains("\"profile\":\"lichuan_lc57bk_rs485\"");
        } else assert(scanCommand(ScanCommand::BEGIN, scanSettings()) == Probe::Action::OK);
        scanTx(0, 2);
        Serial.writeCapacity = 0;
        actionReply(frame({2, 0x83, 5}));
        scanTx(1, 3);
        actionReply(frame({3, 3, 2, 0x12, 0x34}));
        waitPhase(ScanPhase::TERMINAL);
        const auto& scan = app->discovery;
        assert(scan.outcome == ScanOutcome::COMPLETE && scan.restored && scan.requests == 2 && scan.count == 2);
        const auto& exception = scan.lc57Findings[0];
        const auto& responder = scan.lc57Findings[1];
        assert(exception.probe.status.detail == 5 && exception.probe.execution == ActionExecution::UNKNOWN);
        assert(exception.probe.outcome == ProbeOutcome::EXCEPTION && !exception.probe.rawSubdivisionKnown);
        assert(responder.probe.rawSubdivision == 0x1234 && responder.probe.confidence == ProbeConfidence::RESPONDER_ONLY);
        assert(responder.request.activeSerial.baud == 38400 && responder.request.target.address == 3);
        assert(responder.request.deadlineUs <= scan.deadlineUs && !app->modelKnown && hardware.writes == 2);
        Serial.writeCapacity = 4096;
        for (unsigned i = 0; i < 1000; ++i) step();
        contains("\"type\":\"traffic\",\"profile\":\"lichuan_lc57bk_rs485\"");
        command("@3 discover inspect");
        contains("\"raw_subdivision\":4660");
        contains("\"execution\":\"unknown\"");
        if (cli && std::getenv("MOTORCONTROLRS_LC57_SCAN_OUTPUT")) std::fputs(Serial.output.c_str(), stdout);
        command("@13 discover profile ess_rs addresses 2 3");
        contains("\"result\":\"busy\""); contains("\"profile\":\"lichuan_lc57bk_rs485\"");
        if (cli && std::getenv("MOTORCONTROLRS_LC57_SCAN_OUTPUT")) std::fputs(Serial.output.c_str(), stdout);
        command("@4 status"); contains("\"raw_subdivision\":4660");
        assert(scanCommand(ScanCommand::FINISH) == Probe::Action::OK && hardware.writes == 2);
    }
}

void lcScanAdmissionAndRestore() {
    fresh();
    for (unsigned i = 0; i < 120; ++i) step(); // Drain the interactive startup banner before the JSON refusal.
    const auto before = app->serial.active;
    auto settings = scanSettings();
    assert(scanCommand(ScanCommand::BEGIN, settings) == Probe::Action::UNSUPPORTED); // Current ESS 115200 tuple.
    command("@14 discover profile lichuan_lc57bk_rs485");
    contains("\"result\":\"unsupported\""); contains("\"profile\":\"lichuan_lc57bk_rs485\"");
    if (std::getenv("MOTORCONTROLRS_LC57_SCAN_OUTPUT")) std::fputs(Serial.output.c_str(), stdout);
    settings.tupleCount = 1;
    settings.tuples[0].baud = 4800;
    assert(scanCommand(ScanCommand::BEGIN, settings) == Probe::Action::UNSUPPORTED);
    settings.tuples[0].baud = 38400;
    settings.tuples[0].format = HostFormat::O8_1;
    assert(scanCommand(ScanCommand::BEGIN, settings) == Probe::Action::UNSUPPORTED);
    settings.tuples[0].format = HostFormat::N8_1;
    settings.identity = true;
    assert(scanCommand(ScanCommand::BEGIN, settings) == Probe::Action::UNSUPPORTED);
    command("@5 discover manufacturer lichuan addresses 2 3"); contains("ambiguous_profile");
    if (std::getenv("MOTORCONTROLRS_LC57_SCAN_OUTPUT")) std::fputs(Serial.output.c_str(), stdout);
    assert(!app->discovery.owned && !hardware.writes && sameTuple(before, app->serial.active));

    settings.identity = false;
    settings.requestLimit = 1;
    assert(scanCommand(ScanCommand::BEGIN, settings) == Probe::Action::OK);
    hardware.txCharacterUs = (10000000 + 38399) / 38400;
    scanTx(0, 2);
    actionReply(frame({2, 3, 2, 0, 25}));
    waitPhase(ScanPhase::TERMINAL);
    assert(app->discovery.outcome == ScanOutcome::REQUEST_LIMIT && app->discovery.count == 1 && hardware.writes == 1);
    assert(sameTuple(before, app->serial.active));
    command("@6 status"); contains("\"raw_subdivision\":null"); // Temporary tuple evidence is historical.
}

void lcScanWrongTargetAndSilence() {
    fresh(); changeBaud(38400);
    assert(scanCommand(ScanCommand::BEGIN, scanSettings()) == Probe::Action::OK);
    scanTx(0, 2);
    actionReply(frame({3, 3, 2, 0, 77}));
    waitPhase(ScanPhase::INTERLOCK);
    const auto& failed = app->discovery.lc57Findings[0].probe;
    assert(failed.outcome == ProbeOutcome::MISMATCH && failed.confidence == ProbeConfidence::NONE);
    assert(!failed.rawSubdivisionKnown && hardware.writes == 1);
    assert(scanCommand(ScanCommand::RESTORE) == Probe::Action::RECOVERY_REQUIRED);

    fresh(); changeBaud(38400);
    auto settings = scanSettings(); settings.pastSilent = true;
    assert(scanCommand(ScanCommand::BEGIN, settings) == Probe::Action::OK);
    scanTx(0, 2);
    for (unsigned i = 0; i < 160000 && hardware.writes == 1; ++i) step(); // Silent 2 consumes one settle; only 3 follows.
    scanTx(1, 3);
    actionReply(frame({3, 3, 2, 0, 34}));
    waitPhase(ScanPhase::INTERLOCK);
    const auto& scan = app->discovery;
    assert(scan.silentCount == 1 && (scan.silent[0] & 4) && scan.boundaryRequired && scan.settles == 1);
    assert(scan.requests == 3 && scan.count == 1 && scan.lc57Findings[0].request.target.address == 3);
    assert(scanCommand(ScanCommand::RESTORE) == Probe::Action::RECOVERY_REQUIRED);
    // A reply after the final transaction stays outside the retained findings.
    scheduleReply(hardware.time + 100, frame({2, 3, 2, 0, 99}), hardware.txCharacterUs);
    command("@7 recover"); contains("accepted");
    for (unsigned i = 0; i < 250000 && !scan.boundaryCrossed; ++i) step();
    assert(scan.boundaryCrossed && scan.count == 1 && hardware.writes == 2);
    assert(scanCommand(ScanCommand::RESTORE) == Probe::Action::OK);
    waitPhase(ScanPhase::TERMINAL);
}

void lcScanPriorityStop() {
    fresh(); changeBaud(38400); writeResponseConfirmed = true;
    assert(scanCommand(ScanCommand::BEGIN, scanSettings()) == Probe::Action::OK);
    scanTx(0, 2);
    command("@8 lc57 stop emergency 2"); contains("accepted");
    const auto id = app->latestOperationId;
    actionReply(frame({2, 3, 2, 0, 88}));
    writeFrame(1, 2, 0x2402, 0x40);
    actionReply(hardware.tx);
    waitPhase(ScanPhase::TERMINAL);
    assert(app->discovery.count == 1 && app->discovery.outcome == ScanOutcome::PREEMPTED && hardware.writes == 2);
    command("@9 result " + std::to_string(id)); contains("\"execution\":\"acknowledged\"");
}

} // namespace

int main() {
    lcScanParity();
    lcScanAdmissionAndRestore();
    lcScanWrongTargetAndSilence();
    lcScanPriorityStop();
}
