// SPDX-License-Identifier: MIT
#include "../examples/probe_cli/ProbeApp.cpp"
#include "fakes/esp32_uart/UsbConsoleFixture.h"
#if MOTORCONTROLRS_TEST_IDF
#include "fakes/esp32_uart/FakeUsb.h"
#include "../examples/probe_idf/main/IdfPlatform.cpp"
#include "../examples/common/BoardPins.h"
#else
#include "../examples/probe_cli/ArduinoPlatform.cpp"
#include "../examples/probe_cli/main.cpp"
#endif
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {
using namespace MotorControlRS;
using namespace MotorControlRSExample;

void step() { advanceHardware(hardware.time + 10); serviceApplication(); }
void command(const std::string& line) {
    Serial.input = line + "\n";
    Serial.output.clear();
    for (unsigned i = 0; i < 1000 && !Serial.input.empty(); ++i) step();
    assert(Serial.input.empty());
    for (unsigned i = 0; i < 120; ++i) step();
}
void contains(const std::string& text) {
    if (Serial.output.find(text) == std::string::npos)
        std::fprintf(stderr, "Expected [%s] in [%s]\n", text.c_str(), Serial.output.c_str());
    assert(Serial.output.find(text) != std::string::npos);
}
void fresh() {
    if (app) { app->~App(); std::free(app); app = nullptr; }
    uart.~Esp32S3Uart(); new (&uart) Esp32S3Uart;
    resetHardware(); resetUsbConsole(); platformReady = writeResponseConfirmed = false;
    assert(beginApplication({Board::kRs485TxPin, Board::kRs485RxPin, Board::kRs485DeRePin,
        Board::kRs485DeReActiveHigh}, Board::kRs485ReceiverDisabledDuringTransmit));
    assert(app && app->owner.valid() && !hardware.writes);
}
void changeBaud(uint32_t baud) {
    Probe::HostRequest setting; setting.tuple.baud = baud;
    Probe::HostSnapshot state;
    assert(host(app).hostSerial(app, &setting, state) == Probe::Action::OK);
    hardware.txCharacterUs = (10000000 + baud - 1) / baud;
}
Lc57ProbeTarget target(uint8_t address) {
    Lc57ProbeTarget t;
    assert(inspectLc57ProbeTarget(address, t));
    return t;
}
uint32_t submit(uint8_t address) {
    uint32_t id = 0;
    assert(submitLc57Probe(target(address), id) && id);
    return id;
}
void waitTx(unsigned previous) {
    for (unsigned i = 0; i < 1500 && hardware.writes == previous; ++i) step();
    assert(hardware.writes == previous + 1);
}
std::vector<uint8_t> frame(std::vector<uint8_t> bytes) {
    const uint16_t crc = LC57::calcCrc16(bytes.data(), bytes.size());
    bytes.push_back(static_cast<uint8_t>(crc));
    bytes.push_back(static_cast<uint8_t>(crc >> 8));
    return bytes;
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
    scan.settings.profile = DriveProfile::LICHUAN_LC57BK;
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
}
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--lc57-fixtures") { fixtures(); return 0; }
    bindingAndRetention();
    consoleParity();
    pressureAndRecovery();
    mixedOutputAndReuse();
    staleDuringAdmissionAndFlight();
    groupReservation();
}
