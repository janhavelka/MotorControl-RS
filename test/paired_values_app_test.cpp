// SPDX-License-Identifier: MIT
// Production paired values (wired bench 10 and 13 promotions), through the
// actual application and its console on a fake bus with a simulated ESS drive:
// the soft-limit setter, the stored PT target setter, the nonzero home offset
// and the moving-method auxiliary choices, with their refusals before TX. The
// wired bench 10 pair experiment route is gone; `driver experiment` is refused.
// The simulator says nothing about the real bench.
#define MOTORCONTROLRS_FIXTURE_WIRING 1
#include "../examples/probe_cli/ProbeApp.cpp"
#include "fakes/esp32_uart/UsbConsoleFixture.h"
#include "../examples/probe_cli/ArduinoPlatform.cpp"
#include "../examples/probe_cli/main.cpp"
#include "TestCrc.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {
using namespace MotorControlRS;

struct Drive {
    uint16_t regs[0x140] = {};
    int homePolls = -1;
    bool dropNextWrite = false, loseNextAck = false, alterNextWrite = false;
};
std::map<uint8_t, Drive> drives;
std::vector<std::vector<uint8_t>> frames;
unsigned servedWrites = 0;

using TestCrc::crc;
uint16_t word(const std::vector<uint8_t>& frame, std::size_t at) { return static_cast<uint16_t>(frame[at] << 8 | frame[at + 1]); }
void addDrive(uint8_t address) {
    Drive d;
    d.regs[0x0000] = 0x4EEA; d.regs[0x0001] = 0x0029; d.regs[0x0002] = address; d.regs[0x0003] = address;
    d.regs[0x0007] = 1;
    d.regs[0x0011] = 1000;
    d.regs[0x0041] = 1; d.regs[0x0042] = 2; d.regs[0x0043] = 3; d.regs[0x0044] = 0;
    const uint16_t control[] = {3, 4000, 5600, 100, 40, 100, 40, 200};
    for (unsigned i = 0; i < 8; ++i) d.regs[0x0100 + i] = control[i];
    d.regs[0x0031] = 24; d.regs[0x0032] = 120; d.regs[0x0033] = 60; d.regs[0x0034] = 100;
    for (unsigned n = 0; n < 16; ++n) {
        const uint16_t pt[] = {0, 5000, 120, 100, 100};
        for (unsigned i = 0; i < 5; ++i) d.regs[0x0060 + 6 * n + i] = pt[i];
    }
    drives[address] = d;
}
// Method 35 in the simulator: HOMED clears at the trigger and sets two polls
// later; the coordinate is 0 (auxiliary 7) or the offset (6, 3) read in the
// active 0x0019 order. Auxiliary 3 reports RUNNING meanwhile. A moving method
// (wired bench 12) reports RUNNING and ends at the coordinate of its auxiliary
// choice: offset, zero, -offset, or the drive's own 1234 for 3-5 and 9-11.
constexpr uint32_t OWN_COORDINATE = 1234;
void homeDone(Drive& d) {
    const bool low = d.regs[0x0019] != 0;
    const uint32_t offset = low ? (uint32_t(d.regs[0x0036]) << 16 | d.regs[0x0035]) : (uint32_t(d.regs[0x0035]) << 16 | d.regs[0x0036]);
    const uint16_t choice = d.regs[0x0030] % 6;
    const uint32_t position = d.regs[0x0031] == 35 ? (d.regs[0x0030] == 7 ? 0 : offset) :
        choice == 0 ? offset : choice == 1 ? 0 : choice == 2 ? uint32_t(0) - offset : OWN_COORDINATE;
    d.regs[0x000A] = low ? static_cast<uint16_t>(position) : static_cast<uint16_t>(position >> 16);
    d.regs[0x000B] = low ? static_cast<uint16_t>(position >> 16) : static_cast<uint16_t>(position);
    d.regs[0x0007] = static_cast<uint16_t>((d.regs[0x0007] & ~4u) | 3u);
    d.homePolls = -1;
}
void serveBus() {
    if (hardware.writes == servedWrites) return;
    servedWrites = hardware.writes;
    const auto frame = hardware.tx;
    frames.push_back(frame);
    if (frame.size() < 8) return;
    const auto found = drives.find(frame[0]);
    if (found == drives.end()) return;
    auto& d = found->second;
    const uint16_t first = word(frame, 2);
    std::vector<uint8_t> reply;
    if (frame[1] == 3) {
        const uint16_t count = word(frame, 4);
        if (d.homePolls >= 0 && first <= 0x0007 && first + count > 0x0007 && d.homePolls-- == 0) homeDone(d);
        reply = {frame[0], 3, static_cast<uint8_t>(count * 2)};
        for (uint16_t i = 0; i < count; ++i) {
            const uint16_t r = static_cast<uint16_t>(first + i);
            const uint16_t value = r < 0x140 ? d.regs[r] : 0;
            reply.push_back(static_cast<uint8_t>(value >> 8)); reply.push_back(static_cast<uint8_t>(value));
        }
        reply = crc(reply);
    } else if (frame[1] == 6) {
        if (d.dropNextWrite) { d.dropNextWrite = false; return; }
        if (first == 0x0027 && word(frame, 4) == 16) {
            d.regs[0x0007] = static_cast<uint16_t>((d.regs[0x0007] & ~2u) |
                (d.regs[0x0030] == 3 || d.regs[0x0031] != 35 ? 4u : 0u));
            d.homePolls = 2;
        } else if (first < 0x140) d.regs[first] = word(frame, 4);
        reply = frame;
    } else if (frame[1] == 0x10) {
        if (d.dropNextWrite) { d.dropNextWrite = false; return; }
        const uint16_t count = word(frame, 4);
        for (uint16_t i = 0; i < count; ++i) d.regs[first + i] = static_cast<uint16_t>(word(frame, 7 + 2 * i) ^ (d.alterNextWrite && i == 1 ? 1u : 0u));
        d.alterNextWrite = false;
        if (d.loseNextAck) { d.loseNextAck = false; return; }
        reply = crc(std::vector<uint8_t>(frame.begin(), frame.begin() + 6));
    } else return;
    scheduleReply(std::max(hardware.writeStarted + frame.size() * 87 + 1000, hardware.time + 1000), reply);
}
void step(uint32_t us = 10) { advanceHardware(hardware.time + us); serviceApplication(); serveBus(); }
void pump(unsigned count = 64) { for (unsigned i = 0; i < count; ++i) step(); }
template <typename Done> void runUntil(Done done, unsigned limit = 400000) {
    for (unsigned i = 0; i < limit && !done(); ++i) step(20);
    assert(done());
}
void boardStartup() {
    if (app) { app->~App(); std::free(app); app = nullptr; }
    uart.~Esp32S3Uart(); new (&uart) Esp32S3Uart;
    resetHardware(); resetUsbConsole(); platformReady = false; writeResponseConfirmed = false;
    drives.clear(); frames.clear(); servedWrites = 0;
    for (uint8_t address : {uint8_t(1), uint8_t(2), uint8_t(4)}) addDrive(address);
    setup();
    assert(app && uart.ready() && app->owner.valid() && hardware.writes == 0);
    hardware.txCharacterUs = 87;
    assert(uart.startCapture(20, timing().holdUs));
    assert(app->inputWiring[0] == InputWiring::CONNECTED && writeResponseConfirmed);
}
void command(const std::string& text) {
    Serial.input = text; Serial.output.clear();
    for (unsigned i = 0; i < 500 && !Serial.input.empty(); ++i) step();
    assert(Serial.input.empty()); pump();
}
void contains(const char* text) {
    if (Serial.output.find(text) == std::string::npos) {
        std::fprintf(stderr, "missing %s in:\n%s\n", text, Serial.output.c_str()); assert(false);
    }
}
void settle() { runUntil([] { return !app->owner.active() && !app->owner.pending() && !reading(*app) && !acting(*app) &&
                                     !app->parameterWrite.view.pending; }); pump(200); }
uint32_t replyOperation() {
    const auto at = Serial.output.find("\"operation_id\":");
    return at == std::string::npos ? 0 : static_cast<uint32_t>(std::strtoul(Serial.output.c_str() + at + 15, nullptr, 10));
}
uint32_t consoleRead(const std::string& line) {
    command(line); const auto id = replyOperation(); settle();
    if (id) releaseOperation(id);
    return id;
}
void selectAndRead(uint8_t address) {
    command("@90 useaddr " + std::to_string(address) + "\n");
    for (const char* line : {"@100 read identity\n", "@101 read config\n", "@103 read state\n"}) consoleRead(line);
}
uint32_t driverRead() { return consoleRead("@104 driver read\n"); }
// Refused at admission: the reply names the result, zero frames, nothing stored.
void refused(const std::string& line, const char* result, uint8_t address = 4) {
    const auto before = frames.size(); const Drive saved = drives[address];
    command("@120 " + line + "\n");
    char text[64]; std::snprintf(text, sizeof(text), "\"ok\":false,\"result\":\"%s\"", result); contains(text);
    pump(200);
    if (frames.size() != before) { std::fprintf(stderr, "%s sent %zu frames\n", line.c_str(), frames.size() - before); assert(false); }
    assert(std::memcmp(drives[address].regs, saved.regs, sizeof(saved.regs)) == 0);
}
// Four records (CONFIGURE by default) with function and polarity from the simulated drive.
void installConfigure(uint8_t address, const char* purpose = "configure unknown") {
    const auto& r = drives[address].regs;
    for (unsigned i = 0; i < 4; ++i) {
        char line[128];
        std::snprintf(line, sizeof(line), "@110 io qualification install %u x%u %u %u %s\n", address, i,
            r[0x0041 + i], (r[0x0040] >> i) & 1u, purpose);
        command(line); contains("\"ok\":true");
    }
}
std::size_t fc10Frames(std::size_t from) {
    std::size_t n = 0;
    for (std::size_t i = from; i < frames.size(); ++i) n += frames[i].size() > 1 && frames[i][1] == 0x10;
    return n;
}

// Production stored PT target setter (wired bench 13 W0a promotion): one FC10
// of the record's pulse pair and one two-word FC03 at 0x0019 known 0, SEGMENT
// records for the connected terminals. A negative target is two's complement
// at order 0 (wired bench 21 W0b/W0c); a value outside +-0x0FFFFFFF, word
// order 1 and the removed pair experiment route refuse before TX.
void ptReady(unsigned record) {
    selectAndRead(4); installConfigure(4, "segment unknown triggers-inhibited");
    consoleRead("@139 segment position " + std::to_string(record) + " read\n");
}
void testPtTargetSetter() {
    boardStartup(); ptReady(1);
    std::size_t before = frames.size();
    command("@140 segment position 1 set target 100000\n"); contains("\"ok\":true");
    settle();
    assert(fc10Frames(before) == 1 && drives[4].regs[0x60] == 0x0001 && drives[4].regs[0x61] == 0x86A0);
    bool sawWrite = false, sawRead = false;
    for (std::size_t i = before; i < frames.size(); ++i) {
        sawWrite = sawWrite || frames[i] == crc({4, 0x10, 0, 0x60, 0, 2, 4, 0, 1, 0x86, 0xA0}); // p75 example.
        sawRead = sawRead || frames[i] == crc({4, 3, 0, 0x60, 0, 2});
    }
    assert(sawWrite && sawRead && drives[4].regs[0x62] == 120); // The record's speed is unchanged.
    const uint16_t high16 = drives[4].regs[0xBA], low16 = drives[4].regs[0xBB];
    ptReady(16); before = frames.size();
    command("@142 segment position 16 set target -500\n"); contains("\"ok\":true"); settle();
    assert(fc10Frames(before) == 1 && drives[4].regs[0xBA] == 0xFFFF && drives[4].regs[0xBB] == 0xFE0C);
    sawWrite = false;
    for (std::size_t i = before; i < frames.size(); ++i)
        sawWrite = sawWrite || frames[i] == crc({4, 0x10, 0, 0xBA, 0, 2, 4, 0xFF, 0xFF, 0xFE, 0x0C});
    assert(sawWrite);
    ptReady(16); refused("segment position 16 set target -268435456", "invalid"); // Outside -0x0FFFFFFF.
    ptReady(16); before = frames.size();
    command("@143 segment position 16 set target " + std::to_string((uint32_t(high16) << 16) | low16) + "\n");
    contains("\"ok\":true"); settle();
    assert(fc10Frames(before) == 1 && drives[4].regs[0xBA] == high16 && drives[4].regs[0xBB] == low16);
    ptReady(16); refused("segment position 16 set target 5000 speed 60", "invalid"); // Written alone.
    drives[4].regs[0x19] = 1; ptReady(1); refused("segment position 1 set target 5000", "unsupported");
    drives[4].regs[0x19] = 0; ptReady(1);
    refused("driver experiment pair 96 1 4097", "unsupported");
    refused("driver experiment pair 96 restore 9", "unsupported");
    refused("driver experiment inspect", "unsupported");
    // Restore the baseline through the same setter.
    before = frames.size();
    command("@141 segment position 1 set target 5000\n"); contains("\"ok\":true"); settle();
    assert(fc10Frames(before) == 1 && drives[4].regs[0x60] == 0 && drives[4].regs[0x61] == 5000);
}

// Production soft-limit setter (wired bench 10 promotion): one FC10 of two words
// and one two-word FC03 per limit, at 0x0019 and 0x0018 known 0, CONFIGURE
// records for the connected terminals; decoded reads at order 0 only.
void testSoftLimitSetter() {
    boardStartup(); selectAndRead(4); installConfigure(4); driverRead();
    std::size_t before = frames.size();
    command("@130 driver set positive-limit 300 negative-limit -300\n"); contains("\"ok\":true");
    settle();
    assert(fc10Frames(before) == 2 && drives[4].regs[0x37] == 0 && drives[4].regs[0x38] == 300 &&
           drives[4].regs[0x39] == 0xFFFF && drives[4].regs[0x3A] == 0xFED4);
    bool sawPositive = false, sawNegative = false;
    for (std::size_t i = before; i < frames.size(); ++i) {
        sawPositive = sawPositive || frames[i] == crc({4, 0x10, 0, 0x37, 0, 2, 4, 0, 0, 0x01, 0x2C});
        sawNegative = sawNegative || frames[i] == crc({4, 0x10, 0, 0x39, 0, 2, 4, 0xFF, 0xFF, 0xFE, 0xD4});
    }
    assert(sawPositive && sawNegative);
    selectAndRead(4); command("@131 driver read\n"); settle();
    contains("\"limits_decoded\":true"); contains("\"positive_limit\":300"); contains("\"negative_limit\":-300");
    contains("\"signed_limits\":\"measured_order_0\"");
    // 0x0018 known 1, order 1, out of range, pair plus geometry: refused before TX.
    drives[4].regs[0x18] = 1; selectAndRead(4); installConfigure(4); driverRead();
    before = frames.size();
    command("@132 driver set positive-limit 0\n"); pump(500); assert(fc10Frames(before) == 0);
    drives[4].regs[0x18] = 0; drives[4].regs[0x19] = 1; selectAndRead(4); installConfigure(4); driverRead();
    contains("\"limits_decoded\":false");
    command("@133 driver set positive-limit 0\n"); contains("\"result\":\"unsupported\""); pump(500); assert(fc10Frames(before) == 0);
    drives[4].regs[0x19] = 0; selectAndRead(4); installConfigure(4); driverRead();
    command("@134 driver set positive-limit 268435456\n"); pump(500); assert(fc10Frames(before) == 0);
    command("@135 driver set positive-limit 0 direction 1\n"); pump(500); assert(fc10Frames(before) == 0);
    // Restore through the same setter, read back.
    command("@136 driver set positive-limit 0 negative-limit 0\n"); contains("\"ok\":true"); settle();
    assert(drives[4].regs[0x38] == 0 && drives[4].regs[0x3A] == 0 && fc10Frames(before) == 2);
}

// A pair inverse goes through the same typed setter as the initial change.
// Both a lost request and a lost acknowledgement leave execution unknown,
// even when the simulated registers happen to match the saved value.
void testPairRestore() {
    enum class Fault { NONE, LOST_REQUEST, LOST_ACK, MISMATCH };
    for (bool pt : {false, true}) for (auto fault :
            {Fault::NONE, Fault::LOST_REQUEST, Fault::LOST_ACK, Fault::MISMATCH}) {
        boardStartup();
        auto& drive = drives[4];
        const uint8_t reg = pt ? 0x60 : 0x37;
        const unsigned field = pt ? 3 : 7;
        drive.regs[reg] = 1;
        drive.regs[reg + 1] = 2;
        auto ready = [&] {
            if (pt) ptReady(1);
            else { selectAndRead(4); installConfigure(4); driverRead(); }
        };
        auto set = [&](uint32_t value) {
            const std::string commandName = pt ? "segment position 1 set target " : "driver set positive-limit ";
            command("@146 " + commandName + std::to_string(value) + "\n");
            contains("\"ok\":true");
            const auto operation = replyOperation();
            settle();
            Probe::ResultView result;
            assert(operation && host(app).result(app, operation, result));
            assert(!result.pending && result.driverContext && result.driverContext->target.address == 4);
            return result.driverContext;
        };
        ready();
        const auto* change = set(300);
        assert(change->outcome == ESS::DriverOutcome::SUCCESS && !change->uncertain);
        const auto saved = change->progress[field];
        assert(saved.pair && saved.previousWords[0] == 1 && saved.previousWords[1] == 2);
        assert(saved.readbackKnown && !saved.readbackWords[0] && saved.readbackWords[1] == 300);
        ready();
        drive.dropNextWrite = fault == Fault::LOST_REQUEST;
        drive.loseNextAck = fault == Fault::LOST_ACK;
        drive.alterNextWrite = fault == Fault::MISMATCH;
        const auto from = frames.size();
        const auto* restored = set((uint32_t(saved.previousWords[0]) << 16) | saved.previousWords[1]);
        const auto& progress = restored->progress[field];
        assert(progress.pair && progress.previousWords[0] == 0 && progress.previousWords[1] == 300);
        assert(progress.requestedWords[0] == 1 && progress.requestedWords[1] == 2);
        const bool acknowledged = fault == Fault::NONE || fault == Fault::MISMATCH;
        assert(progress.acknowledged == acknowledged && progress.readbackKnown == acknowledged);
        assert(restored->uncertain == (fault != Fault::NONE));
        if (acknowledged) {
            assert(progress.execution == ActionExecution::ACKNOWLEDGED);
            assert(progress.readbackWords[0] == 1 && progress.readbackWords[1] == (fault == Fault::NONE ? 2 : 3));
            assert(restored->outcome == (fault == Fault::NONE ?
                ESS::DriverOutcome::SUCCESS : ESS::DriverOutcome::READBACK_MISMATCH));
        } else {
            assert(progress.execution == ActionExecution::UNKNOWN && app->owner.needsRecovery());
            assert(restored->outcome == ESS::DriverOutcome::TRANSPORT_ERROR);
            assert(drive.regs[reg] == (fault == Fault::LOST_ACK ? 1 : 0));
            assert(drive.regs[reg + 1] == (fault == Fault::LOST_ACK ? 2 : 300));
        }
        pump(2000);
        assert(frames.size() == from + (acknowledged ? 2 : 1));
        assert(frames[from] == crc({4, 16, 0, reg, 0, 2, 4, 0, 1, 0, 2}));
        if (acknowledged) assert(frames.back() == crc({4, 3, 0, reg, 0, 2}));
    }
}

void qualifyHome(const char* facts) {
    consoleRead("@107 home read\n");
    command(std::string("@108 home qualification install 35 60 30 100 mechanics rates ramp zero-offset auxiliary inputs reference ") + facts + "\n");
}
Probe::ResultView homeResult(uint32_t id) { Probe::ResultView v; assert(host(app).result(app, id, v)); return v; }
// Production nonzero home offset (wired bench 10 E1): method 35, stored
// auxiliary 6, order 0, the `offset` fact; auxiliary 3 and order 1 refused.
void testHomeOffset() {
    boardStartup(); selectAndRead(4);
    drives[4].regs[0x30] = 6; // Stored auxiliary 6 (`home auxiliary 6`).
    qualifyHome(""); contains("stored_auxiliary_differs");
    qualifyHome("offset-motion"); contains("unknown_fact");
    qualifyHome("offset"); contains("\"ok\":true");
    command("@125 home 35 60 30 100 268435456\n"); contains("invalid_arguments");
    for (const char* offset : {"500", "-500", "123456"}) {
        selectAndRead(4); qualifyHome("offset"); contains("\"ok\":true");
        command(std::string("@126 home 35 60 30 100 ") + offset + "\n"); contains("\"ok\":true");
        const auto id = replyOperation(); settle();
        const auto v = homeResult(id);
        assert(v.homeContext && v.homeContext->state == ActionState::SUCCEEDED && v.homeContext->endKnown &&
               v.homeContext->endPosition == std::atoi(offset));
        releaseOperation(id);
    }
    assert(drives[4].regs[0x35] == 0x0001 && drives[4].regs[0x36] == 0xE240); // 123456 high word first.
    // Order 1: refused (measured: 0x0019 = 1 is not applied to the offset in RAM).
    drives[4].regs[0x19] = 1; selectAndRead(4); qualifyHome("offset"); contains("qualification_rejected");
    refused("home 35 60 30 100 500", "unresolved", 4);
    // Auxiliary 3 is refused at qualification (E2), any other drive works the same way.
    drives[4].regs[0x19] = 0; drives[4].regs[0x30] = 3; selectAndRead(4);
    qualifyHome("offset"); contains("stored_auxiliary_differs");
    drives[1].regs[0x30] = 6; selectAndRead(1); qualifyHome("offset"); contains("\"ok\":true");
    command("@127 home 35 60 30 100 -500 1\n"); contains("\"ok\":true");
    const auto id = replyOperation(); settle();
    assert(homeResult(id).homeContext->state == ActionState::SUCCEEDED && drives[1].regs[0x36] == 0xFE0C);
    releaseOperation(id);
}
// Wired bench 12: a moving method (33 here; the switch methods share the
// rule) admits every stored auxiliary choice. 0/6 end at the offset, 1/7 at
// zero, 2/8 at -offset; 3-5 and 9-11 publish the drive's coordinate. A nonzero
// offset still needs the `offset` fact, and method 35 keeps 7 and 6 only.
void qualifyMoving(const char* facts) {
    consoleRead("@109 home read\n");
    command(std::string("@110 home qualification install 33 60 30 100 mechanics rates ramp zero-offset auxiliary inputs index reference ") + facts + "\n");
}
void testMovingAuxiliaryChoices() {
    boardStartup();
    for (uint16_t choice = 0; choice <= 11; ++choice) for (const int offset : {0, 2000}) {
        drives[4].regs[0x0030] = choice; drives[4].regs[0x0035] = drives[4].regs[0x0036] = 0;
        selectAndRead(4); qualifyMoving(offset ? "offset" : ""); contains("\"ok\":true");
        command("@111 home 33 60 30 100 " + (offset ? std::to_string(offset) : std::string("zero")) + "\n"); contains("\"ok\":true");
        const auto id = replyOperation(); settle();
        const auto v = homeResult(id);
        const uint16_t rule = choice % 6;
        const int32_t expected = rule == 0 ? offset : rule == 1 ? 0 : rule == 2 ? -offset : int32_t(OWN_COORDINATE);
        assert(v.homeContext && v.homeContext->state == ActionState::SUCCEEDED && v.homeContext->endKnown &&
               v.homeContext->endPosition == expected && v.homeContext->expectedKnown == (rule <= 2));
        releaseOperation(id);
    }
    // A nonzero offset without the fact is unresolved before TX; 35 refuses stored 9.
    drives[4].regs[0x0030] = 9; drives[4].regs[0x0035] = drives[4].regs[0x0036] = 0;
    selectAndRead(4); qualifyMoving(""); contains("\"ok\":true");
    refused("home 33 60 30 100 2000", "unresolved", 4);
    qualifyHome(""); contains("stored_auxiliary_differs");
}
} // namespace

int main() {
    testPairRestore();
    testPtTargetSetter();
    testSoftLimitSetter();
    testHomeOffset();
    testMovingAuxiliaryChoices();
    std::puts("paired values app test passed");
    return 0;
}
