// SPDX-License-Identifier: MIT
// TL57 bounded scan: CLI/API parity, profile isolation, cached-read semantics,
// console pressure, stale generations and mixed-bus refusals.
#include "fakes/esp32_uart/Lc57AppFixture.h"
#include <type_traits>

namespace {
using ScanPhase = Probe::DiscoveryPhase;
using ScanOutcome = Probe::DiscoveryOutcome;
using ScanCommand = Probe::DiscoveryCommandKind;

// Wrong-family targets and findings are different types: no implicit reuse.
static_assert(!std::is_convertible<Lc57ProbeTarget, Tl57ProbeTarget>::value &&
              !std::is_convertible<Tl57ProbeTarget, Lc57ProbeTarget>::value, "profile targets must stay distinct");
static_assert(!std::is_same<Probe::Tl57DiscoveryFinding, Probe::Lc57DiscoveryFinding>::value,
              "profile scan findings must stay distinct");

Probe::Action scanCommand(ScanCommand kind, const Probe::DiscoverySettings& settings = Probe::DiscoverySettings()) {
    Probe::DiscoveryCommand command;
    command.kind = kind;
    command.settings = settings;
    Probe::DiscoveryView view;
    return requestDiscovery(&command, view);
}

Probe::DiscoverySettings scanSettings() {
    Probe::DiscoverySettings settings;
    settings.profile = DriveProfile::LICHUAN_TL57;
    settings.first = 2; settings.last = 3;
    return settings;
}

void waitPhase(ScanPhase phase) {
    for (unsigned i = 0; i < 250000 && app->discovery.phase != phase; ++i) step();
    assert(app->discovery.phase == phase);
}

void scanTx(unsigned previous, uint8_t address) {
    waitReadTx(previous);
    assert(hardware.tx == frame({address, 3, 0, 1, 0, 1}));
    const auto* expected = app->owner.activeExpectation();
    assert(expected && expected->address == address && expected->first == 1 && expected->count == 1 &&
           expected->profile == DriveProfile::LICHUAN_TL57);
}

void print() {
    if (std::getenv("MOTORCONTROLRS_TL57_SCAN_OUTPUT")) std::fputs(Serial.output.c_str(), stdout);
}

void tlScanParity() {
    for (bool cli : {false, true}) {
        fresh(); changeBaud(38400);
        command("@1 debug decoded");
        if (cli) {
            command("@2 discover profile lichuan_tl57_rs485 addresses 2 3");
            contains("\"profile\":\"lichuan_tl57_rs485\"");
        } else assert(scanCommand(ScanCommand::BEGIN, scanSettings()) == Probe::Action::OK);
        scanTx(0, 2);
        // A blocked console drops observer output; the scan does not wait for it.
        Serial.writeCapacity = 0;
        actionReply(frame({2, 0x83, 2}));
        scanTx(1, 3);
        // Other producers wait for the scan: no mixed-family traffic is admitted.
        uint32_t refused = 55;
        Tl57ProbeTarget tl;
        assert(inspectTl57ProbeTarget(2, tl) && !submitTl57Probe(tl, refused) && refused == 55);
        assert(!submitLc57Probe(target(2), refused) && refused == 55);
        assert(probe(app, 9, 2, refused) == Probe::Action::BUSY);
        actionReply(frame({3, 3, 2, 0x4E, 0xEA}));
        waitPhase(ScanPhase::TERMINAL);
        const auto& scan = app->discovery;
        assert(scan.outcome == ScanOutcome::COMPLETE && scan.restored && scan.requests == 2 && scan.count == 2);
        const auto& exception = scan.tl57Findings[0];
        const auto& responder = scan.tl57Findings[1];
        assert(exception.probe.outcome == ProbeOutcome::EXCEPTION && exception.probe.status.detail == 2);
        assert(exception.probe.execution == ActionExecution::REJECTED && !exception.probe.rawVersionKnown);
        assert(responder.probe.rawVersionKnown && responder.probe.rawVersion == 0x4EEA);
        assert(responder.probe.confidence == ProbeConfidence::RESPONDER_ONLY);
        assert(responder.request.activeSerial.baud == 38400 && responder.request.target.address == 3);
        assert(responder.request.deadlineUs <= scan.deadlineUs && hardware.writes == 2);
        // The ESS and LC57BK slots stay empty: no reinterpretation across families.
        assert(!scan.findings[0].request.operationId && !scan.lc57Findings[0].request.operationId && !app->modelKnown);
        Serial.writeCapacity = 4096;
        for (unsigned i = 0; i < 1000; ++i) step();
        contains("\"type\":\"traffic\",\"profile\":\"lichuan_tl57_rs485\"");
        command("@3 discover inspect");
        contains("\"raw_version\":20202"); contains("\"execution\":\"rejected\"");
        contains("\"manufacturer_confirmed\":false,\"exact_model_confirmed\":false");
        if (cli) print();
        command("@13 discover profile ess_rs addresses 2 3");
        contains("\"result\":\"busy\""); contains("\"profile\":\"lichuan_tl57_rs485\"");
        if (cli) print();
        // Cached-read semantics: the scan updates the TL57 cache only.
        command("@4 status");
        contains("\"lc57_probe\":{\"known\":false");
        contains("\"tl57_probe\":{\"known\":true,\"responsive\":true,\"address\":3");
        contains("\"raw_version\":20202}");
        assert(scanCommand(ScanCommand::FINISH) == Probe::Action::OK && hardware.writes == 2);
        // A later host change makes the cached word historical.
        changeBaud(19200);
        command("@5 status"); contains("\"tl57_probe\":{\"known\":false");
    }
}

void tlScanAdmissionAndRestore() {
    fresh();
    for (unsigned i = 0; i < 120; ++i) step(); // Drain the interactive startup banner before the JSON refusals.
    const auto before = app->serial.active;
    auto settings = scanSettings();
    settings.identity = true;
    assert(scanCommand(ScanCommand::BEGIN, settings) == Probe::Action::UNSUPPORTED); // No TL57 identity read.
    settings.identity = false;
    settings.tupleCount = 1;
    settings.tuples[0].baud = 57600;
    assert(scanCommand(ScanCommand::BEGIN, settings) == Probe::Action::UNSUPPORTED);
    settings.first = 0;
    settings.tuples[0].baud = 19200;
    assert(scanCommand(ScanCommand::BEGIN, settings) == Probe::Action::INVALID);
    command("@14 discover manufacturer lichuan addresses 2 3");
    contains("\"profile\":\"unknown\""); contains("ambiguous_profile");
    print();
    command("@15 discover profile lichuan_tl57_rs485 tuple 57600 8N1"); contains("invalid_tuple");
    assert(!app->discovery.owned && !hardware.writes && sameTuple(before, app->serial.active));

    // One temporary 19200 8E1 tuple: the reply is historical after restoration.
    settings.first = settings.last = 2;
    settings.tuples[0].format = HostFormat::E8_1;
    assert(scanCommand(ScanCommand::BEGIN, settings) == Probe::Action::OK);
    hardware.txCharacterUs = (11000000 + 19199) / 19200;
    scanTx(0, 2);
    assert(app->serial.active.baud == 19200 && app->serial.active.format == HostFormat::E8_1);
    actionReply(frame({2, 3, 2, 0, 25}));
    waitPhase(ScanPhase::TERMINAL);
    const auto& found = app->discovery.tl57Findings[0];
    assert(app->discovery.outcome == ScanOutcome::COMPLETE && app->discovery.count == 1 && hardware.writes == 1);
    assert(found.request.activeSerial.baud == 19200 && found.request.activeSerial.parity == SerialParity::EVEN);
    assert(found.probe.rawVersionKnown && found.probe.rawVersion == 25);
    assert(sameTuple(before, app->serial.active));
    command("@6 status"); contains("\"tl57_probe\":{\"known\":false");
    assert(scanCommand(ScanCommand::FINISH) == Probe::Action::OK);
}

void tlScanWrongTargetAndSilence() {
    fresh(); changeBaud(38400);
    assert(scanCommand(ScanCommand::BEGIN, scanSettings()) == Probe::Action::OK);
    scanTx(0, 2);
    actionReply(frame({3, 3, 2, 0, 77}));
    waitPhase(ScanPhase::INTERLOCK);
    const auto& failed = app->discovery.tl57Findings[0].probe;
    assert(failed.outcome == ProbeOutcome::MISMATCH && failed.confidence == ProbeConfidence::NONE);
    assert(!failed.rawVersionKnown && hardware.writes == 1);
    assert(scanCommand(ScanCommand::RESTORE) == Probe::Action::RECOVERY_REQUIRED);
    // Like an ordinary probe, a checked mismatch is cached as no responder and no word.
    command("@7 status"); contains("\"tl57_probe\":{\"known\":true,\"responsive\":false,\"address\":2");
    contains("\"raw_version\":null");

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
    assert(scan.requests == 3 && scan.count == 1 && scan.tl57Findings[0].request.target.address == 3);
    assert(scanCommand(ScanCommand::RESTORE) == Probe::Action::RECOVERY_REQUIRED);
    // A reply after the final transaction stays outside the retained findings.
    scheduleReply(hardware.time + 100, frame({2, 3, 2, 0, 99}), hardware.txCharacterUs);
    command("@8 recover"); contains("accepted");
    for (unsigned i = 0; i < 250000 && !scan.boundaryCrossed; ++i) step();
    assert(scan.boundaryCrossed && scan.count == 1 && hardware.writes == 2);
    assert(scanCommand(ScanCommand::RESTORE) == Probe::Action::OK);
    waitPhase(ScanPhase::TERMINAL);
}

void tlScanPriorityStop() {
    fresh(); changeBaud(38400); writeResponseConfirmed = true;
    assert(scanCommand(ScanCommand::BEGIN, scanSettings()) == Probe::Action::OK);
    scanTx(0, 2);
    // Only a stop interrupts the scan; it waits for the in-flight probe.
    command("@9 tl57 probe 2"); contains("busy");
    command("@10 tl57 stop emergency 2"); contains("accepted");
    const auto id = app->latestOperationId;
    actionReply(frame({2, 3, 2, 0, 88}));
    writeFrame(1, 2, 78, 64);
    actionReply(hardware.tx);
    readReply(2, 4, 7, {0, 0, 0, 0, 0, 0, 0});
    waitPhase(ScanPhase::TERMINAL);
    assert(app->discovery.count == 1 && app->discovery.outcome == ScanOutcome::PREEMPTED && hardware.writes == 3);
    command("@11 result " + std::to_string(id)); contains("\"execution\":\"acknowledged\"");
}

} // namespace

int main() {
    tlScanParity();
    tlScanAdmissionAndRestore();
    tlScanWrongTargetAndSilence();
    tlScanPriorityStop();
}
