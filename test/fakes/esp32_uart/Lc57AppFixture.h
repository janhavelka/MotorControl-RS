// SPDX-License-Identifier: MIT
#pragma once
#include "../../../examples/probe_cli/ProbeApp.cpp"
#include "UsbConsoleFixture.h"
#if MOTORCONTROLRS_TEST_IDF
#include "FakeUsb.h"
#include "../../../examples/probe_idf/main/IdfPlatform.cpp"
#include "../../../examples/common/BoardPins.h"
#else
#include "../../../examples/probe_cli/ArduinoPlatform.cpp"
#include "../../../examples/probe_cli/main.cpp"
#endif
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
namespace {
using namespace MotorControlRS;
using namespace MotorControlRSExample;

inline void step() { advanceHardware(hardware.time + 10); serviceApplication(); }
inline void command(const std::string& line) {
    Serial.input = line + "\n";
    Serial.output.clear();
    for (unsigned i = 0; i < 1000 && !Serial.input.empty(); ++i) step();
    assert(Serial.input.empty());
    for (unsigned i = 0; i < 120; ++i) step();
}
inline void contains(const std::string& text) {
    if (Serial.output.find(text) == std::string::npos)
        std::fprintf(stderr, "Expected [%s] in [%s]\n", text.c_str(), Serial.output.c_str());
    assert(Serial.output.find(text) != std::string::npos);
}
inline void fresh() {
    if (app) { app->~App(); std::free(app); app = nullptr; }
    uart.~Esp32S3Uart(); new (&uart) Esp32S3Uart;
    resetHardware(); resetUsbConsole(); platformReady = writeResponseConfirmed = false;
    assert(beginApplication({Board::kRs485TxPin, Board::kRs485RxPin, Board::kRs485DeRePin,
        Board::kRs485DeReActiveHigh}, Board::kRs485ReceiverDisabledDuringTransmit));
    assert(app && app->owner.valid() && !hardware.writes);
}
inline void changeBaud(uint32_t baud) {
    Probe::HostRequest setting; setting.tuple.baud = baud;
    Probe::HostSnapshot state;
    assert(host(app).hostSerial(app, &setting, state) == Probe::Action::OK);
    hardware.txCharacterUs = (10000000 + baud - 1) / baud;
}
inline Lc57ProbeTarget target(uint8_t address) {
    Lc57ProbeTarget t;
    assert(inspectLc57ProbeTarget(address, t));
    return t;
}

inline std::vector<uint8_t> frame(std::vector<uint8_t> bytes) {
    const uint16_t crc = LC57::calcCrc16(bytes.data(), bytes.size());
    bytes.push_back(static_cast<uint8_t>(crc));
    bytes.push_back(static_cast<uint8_t>(crc >> 8));
    return bytes;
}

inline void waitReadTx(unsigned previous) {
    for (unsigned i = 0; i < 8000 && hardware.writes == previous; ++i) step();
    if (hardware.writes != previous + 1)
        std::fprintf(stderr, "Expected write %u, count %u at %llu us, output [%s]\n", previous + 1,
                     hardware.writes, static_cast<unsigned long long>(hardware.time), Serial.output.c_str());
    assert(hardware.writes == previous + 1);
}
inline void readReply(unsigned previous, uint16_t start, uint8_t count, std::initializer_list<uint16_t> words) {
    assert(count == words.size());
    waitReadTx(previous);
    assert(hardware.tx == frame({2, 3, static_cast<uint8_t>(start >> 8), static_cast<uint8_t>(start), 0, count}));
    std::vector<uint8_t> bytes = {2, 3, static_cast<uint8_t>(2 * count)};
    for (const auto word : words) {
        bytes.push_back(static_cast<uint8_t>(word >> 8));
        bytes.push_back(static_cast<uint8_t>(word));
    }
    scheduleReply(std::max(hardware.time, hardware.writeStarted + 8 * uint64_t(hardware.txCharacterUs)) + 4000,
                  frame(bytes), hardware.txCharacterUs);
}

inline void actionReply(const std::vector<uint8_t>& bytes) {
    scheduleReply(std::max(hardware.time, hardware.writeStarted + hardware.tx.size() * uint64_t(hardware.txCharacterUs)) +
                  4000, bytes, hardware.txCharacterUs);
}
inline void writeFrame(unsigned previous, uint8_t address, uint16_t reg, uint16_t value) {
    waitReadTx(previous);
    assert(hardware.tx == frame({address, 6, static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg),
        static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)}));
}

}
