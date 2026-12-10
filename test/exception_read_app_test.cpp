// SPDX-License-Identifier: MIT
// Stage 09: the three documented FC03 exception examples (function manual p11)
// through the real application, owner, runner and console on the fake bus.
// Every reply below is scripted; these fixtures qualify no drive or firmware.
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
#include "TestCrc.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
namespace {
using namespace MotorControlRS;
using TestCrc::crc;
std::vector<std::vector<uint8_t>> wire;
unsigned seenWrites = 0;
void step(uint32_t us = 10) {
    advanceHardware(hardware.time + us); serviceApplication();
    if (hardware.writes != seenWrites) { seenWrites = hardware.writes; wire.push_back(hardware.tx); }
}
void pump(unsigned n = 1000) { while (n--) step(); }
void fresh() {
    if (app) { app->~App(); std::free(app); app = nullptr; }
    uart.~Esp32S3Uart(); new (&uart) Esp32S3Uart;
    resetHardware(); resetUsbConsole(); platformReady = writeResponseConfirmed = false;
    assert(beginApplication({Board::kRs485TxPin, Board::kRs485RxPin, Board::kRs485DeRePin,
        Board::kRs485DeReActiveHigh}, Board::kRs485ReceiverDisabledDuringTransmit, ApplicationOptions()));
    hardware.txCharacterUs = 87; assert(uart.startCapture(20, timing().holdUs));
    wire.clear(); seenWrites = 0; assert(app && !hardware.writes);
}
// Function manual p11 request and reply frames, rebuilt with the independent CRC.
const std::vector<uint8_t> EMPTY_ADDRESS = {1, 3, 0, 0x1C, 0, 1, 0x45, 0xCC};
const std::vector<uint8_t> READ_COUNT = {1, 3, 0, 0x20, 0, 0x20, 0x45, 0xD8};
const std::vector<uint8_t> WRITE_ONLY = {1, 3, 0, 0x27, 0, 1, 0x34, 0x01};
std::vector<uint8_t> exceptionReply(uint8_t code, uint8_t address = 1) { return crc({address, 0x83, code}); }
std::vector<uint8_t> normalReply(std::size_t words, uint8_t address = 1) {
    std::vector<uint8_t> bytes = {address, 3, static_cast<uint8_t>(words * 2)};
    for (std::size_t i = 0; i < words; ++i) { bytes.push_back(static_cast<uint8_t>(i)); bytes.push_back(static_cast<uint8_t>(0xA0 + i)); }
    return crc(bytes);
}
std::string hex(const std::vector<uint8_t>& bytes) {
    std::string text; char pair[3];
    for (const auto value : bytes) { std::snprintf(pair, sizeof(pair), "%02X", value); text += pair; }
    return text;
}
void command(const std::string& text) {
    Serial.input = text; Serial.output.clear();
    for (unsigned i = 0; i < 500 && !Serial.input.empty(); ++i) step();
    assert(Serial.input.empty()); pump(64);
}
bool said(const std::string& text) { return Serial.output.find(text) != std::string::npos; }
uint32_t latest() { return app->latestOperationId; }
uint32_t accepted(const std::string& line) {
    command(line + "\n");
    if (!said("\"result\":\"accepted\"")) std::fprintf(stderr, "Not accepted [%s]: %s\n", line.c_str(), Serial.output.c_str());
    assert(said("\"result\":\"accepted\"") && said("\"command\":\"read-exception\"")); return latest();
}
bool pending(uint32_t id) { Probe::ResultView v; assert(host(app).result(app, id, v)); return v.pending; }
void waitTx(uint32_t id) {
    for (unsigned i = 0; i < 300000 && !app->owner.txAccepted(findRecord(*app, id)->requestId); ++i) step();
    assert(app->owner.txAccepted(findRecord(*app, id)->requestId));
}
void deliver(const std::vector<uint8_t>& bytes) {
    scheduleReply(std::max(hardware.writeStarted + hardware.tx.size() * 87 + 1000, hardware.time + 1000), bytes);
}
// Runs until the result is terminal and the console report (if any) is written.
void until(uint32_t id, uint64_t limitUs = 2000000) {
    const auto start = hardware.time;
    while (pending(id) && hardware.time - start < limitUs) step(100);
    assert(!pending(id)); pump(200);
}
ExceptionReadResult copied(uint32_t id) {
    static ExceptionReadResult result; // A Completion keeps 256 raw bytes.
    assert(copyExceptionReadResult(id, result) && !result.pending); return result;
}
void noMoreFrames(unsigned loops = 20000) { const auto before = wire.size(); for (unsigned i = 0; i < loops; ++i) step(100); assert(wire.size() == before); }

// Each documented example: the exact manual request, the manual reply classified
// as its documented code, DEVICE_REJECTED without a bus interlock.
void documentedExceptions() {
    const struct { const char* line; uint8_t code; const std::vector<uint8_t>* frame; const char* name; unsigned start, count; } cases[] = {
        {"@1 read exception 3 1", 3, &EMPTY_ADDRESS, "empty_address", 0x1C, 1},
        {"@2 read exception 5 1", 5, &READ_COUNT, "read_count", 0x20, 32},
        {"@3 read exception 6 1", 6, &WRITE_ONLY, "write_only", 0x27, 1},
    };
    assert(EMPTY_ADDRESS == crc({1, 3, 0, 0x1C, 0, 1}) && READ_COUNT == crc({1, 3, 0, 0x20, 0, 0x20}) &&
           WRITE_ONLY == crc({1, 3, 0, 0x27, 0, 1}));
    assert(exceptionReply(3) == std::vector<uint8_t>({1, 0x83, 3, 0x01, 0x31}) &&
           exceptionReply(5) == std::vector<uint8_t>({1, 0x83, 5, 0x81, 0x33}) &&
           exceptionReply(6) == std::vector<uint8_t>({1, 0x83, 6, 0xC1, 0x32}));
    for (const auto& c : cases) {
        fresh();
        const auto id = accepted(c.line);
        waitTx(id); assert(hardware.tx == *c.frame);
        deliver(exceptionReply(c.code)); Serial.output.clear(); until(id);
        assert(wire.size() == 1 && wire[0] == *c.frame);
        assert(said("\"type\":\"exception_read\"") && said("\"command\":\"read-exception\"") &&
               said("\"operation_id\":" + std::to_string(id)) && said("\"ok\":true") && said("\"address\":1,"));
        assert(said("\"outcome\":\"device_rejected\"") && said("\"execution_unknown\":false") && said("\"transport\":\"FRAME\""));
        assert(said("\"register_start\":" + std::to_string(c.start) + ",\"register_count\":" + std::to_string(c.count)));
        assert(said("\"tx_hex\":\"" + hex(*c.frame) + "\"") && said("\"rx_hex\":\"" + hex(exceptionReply(c.code)) + "\""));
        assert(said("\"rx_bytes\":5") && said("\"raw_truncated\":false") && said("\"timing_valid\":true") &&
               said("\"tx_end_us\":") && said("\"first_rx_start_us\":") && said("\"delivered_us\":"));
        assert(said(std::string("\"exception_read\":true,\"request\":\"") + c.name + "\",\"documented_code\":" +
                    std::to_string(c.code) + ",\"reply\":\"exception\",\"exception_code\":" + std::to_string(c.code) +
                    ",\"documented\":true,\"byte_count\":null"));
        assert(!app->owner.needsRecovery() && findRecord(*app, id)->delivered);
        const auto result = copied(id);
        assert(result.address == 1 && result.request == static_cast<ESS_RS::ExceptionRead>(c.code));
        assert(result.completion.outcome == Rtu::Outcome::DEVICE_REJECTED && !result.completion.executionUnknown);
        assert(result.reply.outcome == ESS_RS::ExceptionReadOutcome::EXCEPTION && result.reply.code == c.code && result.reply.documented);
        assert(result.frameError == ESS_RS::FrameError::NONE);
        // A classified exception leaves the bus usable: the next read needs no recover.
        command("@9 result " + std::to_string(id) + "\n");
        assert(said("\"reply\":\"exception\"") && said("\"exception_code\":" + std::to_string(c.code)));
        assert(releaseOperation(id) && !findRecord(*app, id));
        const auto next = accepted("@10 read exception 3 1");
        waitTx(next); deliver(exceptionReply(3)); until(next);
        assert(wire.size() == 2 && copied(next).reply.documented && releaseOperation(next));
        noMoreFrames();
    }
}
// Another exception code is kept as received and marked undocumented.
void undocumentedCodes() {
    const struct { const char* line; uint8_t code; const std::vector<uint8_t>* frame; } cases[] = {
        {"@1 read exception 6 1", 4, &WRITE_ONLY},
        {"@2 read exception 3 1", 5, &EMPTY_ADDRESS},
        {"@3 read exception 5 1", 2, &READ_COUNT},
    };
    for (const auto& c : cases) {
        fresh();
        const auto id = accepted(c.line);
        waitTx(id); assert(hardware.tx == *c.frame);
        deliver(exceptionReply(c.code)); Serial.output.clear(); until(id);
        assert(said("\"ok\":true") && said("\"outcome\":\"device_rejected\"") &&
               said("\"reply\":\"exception\",\"exception_code\":" + std::to_string(c.code) + ",\"documented\":false"));
        const auto result = copied(id);
        assert(result.reply.outcome == ESS_RS::ExceptionReadOutcome::EXCEPTION && result.reply.code == c.code && !result.reply.documented);
        assert(!app->owner.needsRecovery());
    }
}
// A normal reply of the requested size is classified; its register values are not kept.
// The 0x0020/32 example's normal reply is 69 bytes and must arrive whole.
void normalReplies() {
    fresh();
    auto id = accepted("@1 read exception 3 1");
    waitTx(id); deliver(normalReply(1)); Serial.output.clear(); until(id);
    assert(said("\"ok\":true") && said("\"outcome\":\"success\"") && said("\"rx_bytes\":7") &&
           said("\"reply\":\"normal_reply\",\"exception_code\":null,\"documented\":null,\"byte_count\":2"));
    auto result = copied(id);
    assert(result.completion.outcome == Rtu::Outcome::SUCCESS && result.reply.outcome == ESS_RS::ExceptionReadOutcome::NORMAL_REPLY &&
           result.reply.byteCount == 2 && !app->owner.needsRecovery());

    fresh();
    const auto full = normalReply(32);
    assert(full.size() == ESS_RS::EXCEPTION_READ_MAX_REPLY_LEN);
    id = accepted("@2 read exception 5 1");
    waitTx(id); assert(hardware.tx == READ_COUNT);
    deliver(full); Serial.output.clear(); until(id);
    assert(said("\"ok\":true") && said("\"outcome\":\"success\"") && said("\"transport\":\"FRAME\"") &&
           said("\"rx_bytes\":69") && said("\"raw_truncated\":false") && said("\"rx_hex\":\"" + hex(full) + "\""));
    assert(said("\"request\":\"read_count\",\"documented_code\":5,\"reply\":\"normal_reply\",\"exception_code\":null,\"documented\":null,\"byte_count\":64"));
    result = copied(id);
    assert(result.completion.outcome == Rtu::Outcome::SUCCESS && result.completion.transport.rxLength == 69 &&
           std::vector<uint8_t>(result.completion.raw, result.completion.raw + 69) == full);
    assert(result.reply.outcome == ESS_RS::ExceptionReadOutcome::NORMAL_REPLY && result.reply.byteCount == 64);
    assert(!app->owner.needsRecovery() && wire.size() == 1);
    noMoreFrames();
}
// Replies that are neither a valid exception nor a normal reply of the requested
// size end explicitly and interlock the bus; nothing is retried.
void invalidRepliesEndExplicitly() {
    const struct { const char* line; std::vector<uint8_t> reply; Rtu::Reason reason; } cases[] = {
        {"@1 read exception 3 1", {1, 0x83, 3, 0x01, 0x32}, Rtu::Reason::FRAME},            // Bad CRC.
        {"@2 read exception 3 1", exceptionReply(3, 2), Rtu::Reason::FRAME},              // Other address.
        {"@3 read exception 5 1", normalReply(1), Rtu::Reason::LENGTH},                    // Short normal reply.
        {"@4 read exception 5 1", normalReply(34), Rtu::Reason::RX_OVERFLOW},              // Longer than storage.
        {"@5 read exception 3 1", normalReply(32), Rtu::Reason::LENGTH},                   // 69 bytes for one word.
    };
    for (const auto& c : cases) {
        fresh();
        const auto id = accepted(c.line);
        waitTx(id); deliver(c.reply); Serial.output.clear(); until(id);
        const auto result = copied(id);
        if (result.completion.transport.reason != c.reason)
            std::fprintf(stderr, "%s: reason %s\n", c.line, Rtu::reasonName(result.completion.transport.reason));
        assert(result.completion.transport.reason == c.reason);
        assert(result.completion.outcome != Rtu::Outcome::SUCCESS && result.completion.outcome != Rtu::Outcome::DEVICE_REJECTED);
        assert(result.completion.executionUnknown && result.reply.outcome == ESS_RS::ExceptionReadOutcome::NONE);
        assert(said("\"ok\":false") && said("\"reply\":\"none\",\"exception_code\":null,\"documented\":null,\"byte_count\":null"));
        assert(app->owner.needsRecovery() && wire.size() == 1);
        uint32_t refused = 777;
        const auto blocked = submitExceptionRead(1, ESS_RS::ExceptionRead::EMPTY_ADDRESS, refused);
        assert(!blocked && blocked.detail == static_cast<int32_t>(Probe::Action::RECOVERY_REQUIRED) && refused == 777);
        noMoreFrames();
    }
}
// No reply: the request ends at the response timeout as NO_RESPONSE, once.
void timeoutEndsOnce() {
    fresh();
    const auto id = accepted("@1 read exception 5 1");
    waitTx(id); const auto sent = hardware.time;
    Serial.output.clear(); until(id);
    const auto result = copied(id);
    assert(result.completion.transport.reason == Rtu::Reason::NO_RESPONSE && result.completion.outcome == Rtu::Outcome::TRANSPORT);
    assert(result.completion.executionUnknown && result.reply.outcome == ESS_RS::ExceptionReadOutcome::NONE);
    assert(hardware.time - sent < 1000000);
    assert(said("\"ok\":false") && said("\"transport\":\"NO_RESPONSE\"") && said("\"rx_bytes\":0") && said("\"reply\":\"none\""));
    assert(app->owner.needsRecovery() && wire.size() == 1);
    noMoreFrames();
    command("@2 recover\n"); pump(20000);
    const auto next = accepted("@3 read exception 5 1");
    waitTx(next); assert(hardware.tx == READ_COUNT);
}
// The selected axis is the default address; every refusal happens before TX.
void addressesAndRefusals() {
    fresh();
    auto id = accepted("@1 read exception 6");
    waitTx(id); assert(hardware.tx == WRITE_ONLY);
    deliver(exceptionReply(6)); until(id); assert(releaseOperation(id));
    command("@2 useaddr 247\n");
    id = accepted("@3 read exception 3");
    waitTx(id); assert(hardware.tx == crc({247, 3, 0, 0x1C, 0, 1}));
    deliver(exceptionReply(3, 247)); Serial.output.clear(); until(id);
    assert(said("\"address\":247,") && said("\"documented\":true") && copied(id).address == 247);
    assert(releaseOperation(id));
    const auto before = wire.size();
    const struct { const char* line; const char* error; } refused[] = {
        {"@4 read exception\n", "invalid_arguments"}, {"@5 read exception 4 1\n", "invalid_arguments"},
        {"@6 read exception 0 1\n", "invalid_arguments"}, {"@7 read exception x\n", "invalid_arguments"},
        {"@8 read exception 3 1 2\n", "invalid_arguments"}, {"@9 read exception 3 0\n", "invalid_address"},
        {"@10 read exception 3 248\n", "invalid_address"},
    };
    for (const auto& r : refused) {
        command(r.line);
        assert(said("\"command\":\"read-exception\"") && said(r.error) && !said("\"result\":\"accepted\""));
    }
    uint32_t unchanged = 777;
    for (const uint8_t address : {uint8_t(0), uint8_t(248), uint8_t(255)}) {
        const auto status = submitExceptionRead(address, ESS_RS::ExceptionRead::READ_COUNT, unchanged);
        assert(!status && status.detail == static_cast<int32_t>(Probe::Action::INVALID) && unchanged == 777);
    }
    for (const uint8_t raw : {uint8_t(0), uint8_t(4), uint8_t(7)}) {
        const auto status = submitExceptionRead(1, static_cast<ESS_RS::ExceptionRead>(raw), unchanged);
        assert(!status && status.detail == static_cast<int32_t>(Probe::Action::INVALID) && unchanged == 777);
    }
    // Discovery owns the bus (set without service, which would end the fake session).
    app->discovery.owned = true;
    uint32_t consoleId = 777;
    assert(host(app).startExceptionRead(app, 11, 1, ESS_RS::ExceptionRead::EMPTY_ADDRESS, consoleId) == Probe::Action::BUSY);
    assert(consoleId == 777);
    auto status = submitExceptionRead(1, ESS_RS::ExceptionRead::EMPTY_ADDRESS, unchanged);
    assert(!status && status.detail == static_cast<int32_t>(Probe::Action::BUSY) && unchanged == 777);
    app->discovery.owned = false;
    auto* started = app; app = nullptr;
    status = submitExceptionRead(1, ESS_RS::ExceptionRead::EMPTY_ADDRESS, unchanged);
    assert(!status && status.detail == static_cast<int32_t>(Probe::Action::UNAVAILABLE) && unchanged == 777);
    ExceptionReadResult output; output.address = 99;
    assert(!copyExceptionReadResult(1, output) && output.address == 99);
    app = started;
    assert(wire.size() == before);
    noMoreFrames();
}
// The exported function sends the same bytes as the console and keeps the result
// for its caller: no console report, copy until release, wrong IDs preserve output.
void apiMatchesConsole() {
    fresh();
    auto id = accepted("@1 read exception 6 1");
    waitTx(id); deliver(exceptionReply(6)); until(id);
    const auto consoleWire = wire;
    fresh(); Serial.output.clear();
    uint32_t operationId = 0;
    assert(submitExceptionRead(1, ESS_RS::ExceptionRead::WRITE_ONLY, operationId) && operationId);
    ExceptionReadResult result;
    assert(copyExceptionReadResult(operationId, result) && result.pending && result.address == 1 &&
           result.request == ESS_RS::ExceptionRead::WRITE_ONLY && result.reply.outcome == ESS_RS::ExceptionReadOutcome::NONE);
    assert(!releaseOperation(operationId));
    waitTx(operationId); deliver(exceptionReply(6)); until(operationId);
    assert(wire == consoleWire && Serial.output.find("\"operation_id\"") == std::string::npos);
    result = copied(operationId);
    assert(result.completion.outcome == Rtu::Outcome::DEVICE_REJECTED && result.reply.code == 6 && result.reply.documented);
    assert(std::vector<uint8_t>(result.completion.raw, result.completion.raw + result.completion.transport.rxLength) == exceptionReply(6));
    command("@2 result " + std::to_string(operationId) + "\n");
    assert(said("\"exception_read\":true") && said("\"exception_code\":6,\"documented\":true"));
    // A probe is the same transaction kind but not an exception example: its ID preserves the output.
    command("@3 probe 1\n"); const auto probeId = latest();
    assert(said("\"result\":\"accepted\"") && probeId != operationId);
    result.address = 42;
    assert(!copyExceptionReadResult(probeId, result) && result.address == 42);
    assert(!copyExceptionReadResult(0, result) && result.address == 42);
    assert(releaseOperation(operationId) && !findRecord(*app, operationId));
    assert(!copyExceptionReadResult(operationId, result) && result.address == 42);
}
// Help and caps name the route; neither sends a frame.
void helpAndCaps() {
    fresh();
    command("@1 caps\n"); assert(said("\"exception_read\":true,\"exception_read_codes\":[3,5,6]"));
    command("@2 help read\n"); assert(said("read identity|config|state [address] | read exception 3|5|6 [address]"));
    command("help\n"); pump(20000); assert(said("or send one documented FC03 exception example"));
    command("help read\n"); assert(said("read exception 3|5|6 [address]") && said("read exception 3 1"));
    assert(wire.empty());
}
}
int main(int argc, char**) {
    if (argc != 1) return 2;
    using Scenario = void (*)();
    const struct { const char* name; Scenario run; } scenarios[] = {
        {"documentedExceptions", documentedExceptions},
        {"undocumentedCodes", undocumentedCodes},
        {"normalReplies", normalReplies},
        {"invalidRepliesEndExplicitly", invalidRepliesEndExplicitly},
        {"timeoutEndsOnce", timeoutEndsOnce},
        {"addressesAndRefusals", addressesAndRefusals},
        {"apiMatchesConsole", apiMatchesConsole},
        {"helpAndCaps", helpAndCaps},
    };
    for (const auto& scenario : scenarios) {
        std::puts(scenario.name); std::fflush(stdout);
        scenario.run();
    }
    if (app) { app->~App(); std::free(app); app = nullptr; }
    std::puts("exception_read_app_test passed");
    return 0;
}
