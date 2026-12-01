// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Codec.h"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace lc = MotorControlRS::Lichuan_LC57BK_RS485;
using MotorControlRS::Err;
using lc::FrameError;
using lc::SingleWrite;

namespace {

// Published frames from LC-USER physical pp15–19. The Python inventory test
// compares these independent literal fixtures with the preserved vector ledger.
constexpr uint8_t manual_save[] = {0x01, 0x06, 0x03, 0xF0, 0x00, 0x01, 0x48, 0x7D};
constexpr uint8_t manual_restore[] = {0x01, 0x06, 0x03, 0xF1, 0x00, 0x01, 0x19, 0xBD};
constexpr uint8_t manual_segment0_setup[] = {
    0x01, 0x10, 0x26, 0x00, 0x00, 0x06, 0x0C,
    0x00, 0x00, 0x4E, 0x20, 0x00, 0x00, 0x00, 0xC8, 0x01, 0x2C, 0x01, 0x2C,
    0x2B, 0xF4};
constexpr uint8_t manual_segment0_setup_reply[] = {0x01, 0x10, 0x26, 0x00, 0x00, 0x06, 0x4B, 0x43};
constexpr uint8_t manual_segment0_start[] = {0x01, 0x06, 0x24, 0x02, 0x00, 0x10, 0x23, 0x36};
constexpr uint8_t manual_emergency_stop[] = {0x01, 0x06, 0x24, 0x02, 0x00, 0x40, 0x23, 0x0A};
constexpr uint8_t manual_jog_setup[] = {
    0x01, 0x10, 0x24, 0x09, 0x00, 0x03, 0x06,
    0x00, 0x32, 0x00, 0x64, 0x00, 0x64,
    0xF1, 0xAF};
constexpr uint8_t manual_jog_setup_reply[] = {0x01, 0x10, 0x24, 0x09, 0x00, 0x03, 0x5A, 0xFA};
constexpr uint8_t manual_jog_positive[] = {0x01, 0x06, 0x24, 0x02, 0x00, 0x38, 0x23, 0x28};
constexpr uint8_t manual_jog_negative[] = {0x01, 0x06, 0x24, 0x02, 0x00, 0x58, 0x23, 0x00};
constexpr uint8_t manual_clear_control_or_jog_stop[] = {0x01, 0x06, 0x24, 0x02, 0x00, 0x00, 0x22, 0xFA};
constexpr uint8_t manual_home_setup[] = {
    0x01, 0x10, 0x24, 0x0C, 0x00, 0x07, 0x0E,
    0x00, 0x0C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x64, 0x00, 0x0A, 0x00, 0x64, 0x00, 0x64,
    0x50, 0xF4};
constexpr uint8_t manual_home_setup_reply[] = {0x01, 0x10, 0x24, 0x0C, 0x00, 0x07, 0x4B, 0x38};
constexpr uint8_t manual_home_start[] = {0x01, 0x06, 0x24, 0x02, 0x00, 0x20, 0x23, 0x22};
constexpr uint8_t manual_alarm_reset_disable[] = {0x01, 0x06, 0x00, 0x08, 0x00, 0x00, 0x08, 0x08};
constexpr uint8_t manual_alarm_reset_enable[] = {0x01, 0x06, 0x00, 0x08, 0x00, 0x01, 0xC9, 0xC8};
constexpr uint8_t manual_position_read[] = {0x01, 0x03, 0x03, 0x12, 0x00, 0x02, 0x64, 0x4A};
constexpr uint8_t manual_position_zero_reply[] = {0x01, 0x03, 0x04, 0x00, 0x00, 0x00, 0x00, 0xFA, 0x33};
constexpr uint8_t manual_segment0_pair_write[] = {
    0x01, 0x10, 0x26, 0x01, 0x00, 0x02, 0x04,
    0x75, 0x30, 0x00, 0x00,
    0x9A, 0x01};
constexpr uint8_t manual_segment0_pair_reply[] = {0x01, 0x10, 0x26, 0x01, 0x00, 0x02, 0x1B, 0x40};
constexpr uint8_t manual_published_exception_invalid[] = {0x01, 0x06, 0x04, 0x10, 0x00};
// Derived from the function-high-bit rule and CRC, independent of the malformed p19 frame.
constexpr uint8_t derived_exception[] = {0x01, 0x86, 0x04, 0x43, 0xA3};

// A four-bit lookup computes the fixture CRC independently of the bitwise core.
uint16_t fixtureCrc(const uint8_t* bytes, std::size_t length) {
    constexpr uint16_t nibble[] = {0x0000, 0xCC01, 0xD801, 0x1400, 0xF001, 0x3C00, 0x2800, 0xE401,
                               0xA001, 0x6C00, 0x7800, 0xB401, 0x5000, 0x9C01, 0x8801, 0x4400};
    uint16_t crc = 0xFFFF;
    for (std::size_t i = 0; i < length; ++i) {
        crc ^= bytes[i];
        crc = static_cast<uint16_t>((crc >> 4) ^ nibble[crc & 15]);
        crc = static_cast<uint16_t>((crc >> 4) ^ nibble[crc & 15]);
    }
    return crc;
}

template<std::size_t N>
void seal(uint8_t (&frame)[N]) {
    const uint16_t crc = fixtureCrc(frame, N - 2);
    frame[N - 2] = static_cast<uint8_t>(crc);
    frame[N - 1] = static_cast<uint8_t>(crc >> 8);
}

template<std::size_t N>
void checkCrc(const uint8_t (&frame)[N]) {
    const uint16_t stored = static_cast<uint16_t>(frame[N - 2] | (static_cast<uint16_t>(frame[N - 1]) << 8));
    assert(fixtureCrc(frame, N - 2) == stored);
    assert(lc::calcCrc16(frame, N - 2) == stored);
}

void checkAction(uint16_t reg, uint16_t value, const uint8_t (&frame)[8]) {
    checkCrc(frame);
    uint8_t built[9] = {};
    built[8] = 0xA5;
    assert(lc::buildWriteSingleRegister(1, reg, value, SingleWrite::ACTION, built, 8) == 8);
    assert(std::equal(frame, frame + 8, built) && built[8] == 0xA5);
    // FC06 success echoes the request fields, including for commands with no printed reply.
    FrameError error = FrameError::CRC;
    assert(lc::parseWriteSingleRegister(frame, 8, 1, reg, value, SingleWrite::ACTION, &error));
    assert(error == FrameError::NONE);
}

template<std::size_t Count, std::size_t N>
void checkMultiple(uint16_t start, const uint16_t (&words)[Count],
                   const uint8_t (&request)[N], const uint8_t (&reply)[8]) {
    static_assert(N == 9 + 2 * Count, "published FC10 request size");
    checkCrc(request);
    checkCrc(reply);
    uint8_t built[N + 1] = {};
    built[N] = 0xA5;
    assert(lc::buildWriteMultipleRegisters(1, start, words, Count, built, N) == N);
    assert(std::equal(request, request + N, built) && built[N] == 0xA5);
    FrameError error = FrameError::CRC;
    assert(lc::parseWriteMultipleRegisters(reply, 8, 1, start, words, Count, &error));
    assert(error == FrameError::NONE);
}

void publishedFrames() {
    const uint8_t digits[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    assert(fixtureCrc(digits, sizeof(digits)) == 0x4B37);
    assert(lc::calcCrc16(digits, sizeof(digits)) == 0x4B37);
    assert(lc::calcCrc16(nullptr, 0) == 0xFFFF);
    assert(lc::calcCrc16(nullptr, 1) == 0);
    assert(lc::calcCrc16(digits, 257) == 0);
    checkAction(0x03F0, 1, manual_save);
    checkAction(0x03F1, 1, manual_restore);
    checkAction(0x2402, 0x10, manual_segment0_start);
    checkAction(0x2402, 0x40, manual_emergency_stop);
    checkAction(0x2402, 0x38, manual_jog_positive);
    checkAction(0x2402, 0x58, manual_jog_negative);
    checkAction(0x2402, 0, manual_clear_control_or_jog_stop);
    checkAction(0x2402, 0x20, manual_home_start);
    checkAction(8, 0, manual_alarm_reset_disable);
    checkAction(8, 1, manual_alarm_reset_enable);

    const uint16_t segment[] = {0, 20000, 0, 200, 300, 300};
    const uint16_t jog[] = {50, 100, 100};
    const uint16_t home[] = {12, 0, 0, 100, 10, 100, 100};
    const uint16_t position[] = {30000, 0};
    checkMultiple(0x2600, segment, manual_segment0_setup, manual_segment0_setup_reply);
    checkMultiple(0x2409, jog, manual_jog_setup, manual_jog_setup_reply);
    checkMultiple(0x240C, home, manual_home_setup, manual_home_setup_reply);
    checkMultiple(0x2601, position, manual_segment0_pair_write, manual_segment0_pair_reply);

    uint8_t read[8];
    checkCrc(manual_position_read);
    checkCrc(manual_position_zero_reply);
    assert(lc::buildReadRegisters(1, 0x0312, 2, read, sizeof(read)) == sizeof(read));
    assert(std::equal(read, read + sizeof(read), manual_position_read));
    uint16_t output[] = {1, 2, 3};
    std::size_t count = 99;
    FrameError error = FrameError::CRC;
    assert(lc::validateReadResponseExpected(manual_position_zero_reply, 9, 1, 0x0312, 2, &error));
    assert(error == FrameError::NONE);
    assert(lc::parseRegisters(manual_position_zero_reply, 9, 1, 0x0312, 2, output, 3, count));
    assert(count == 2 && output[0] == 0 && output[1] == 0 && output[2] == 3);

    assert(fixtureCrc(manual_published_exception_invalid, 5) != 0);
    assert(lc::parseWriteSingleRegister(manual_published_exception_invalid, 5, 1, 8, 1,
        SingleWrite::ACTION, &error).code == Err::FRAME_ERROR);
    assert(error == FrameError::LENGTH);
    checkCrc(derived_exception);
    const auto rejected = lc::parseWriteSingleRegister(derived_exception, 5, 1, 8, 1, SingleWrite::ACTION, &error);
    assert(rejected.code == Err::EXCEPTION && rejected.detail == 4 && error == FrameError::EXCEPTION);
}

void requestPolicy() {
    const uint16_t words[7] = {0, 0xFFFF, 0x7FFF, 200, 300, 300, 0};
    for (unsigned address = 0; address <= 255; ++address) {
        const auto slave = static_cast<uint8_t>(address);
        const bool allowed = address >= 1 && address <= 247;
        assert(lc::validateReadRegistersRequest(slave, 0x0010, 1).isOk() == allowed);
        assert(lc::validateWriteSingleRegisterRequest(slave, 0x0002, 1, SingleWrite::SETTING).isOk() == allowed);
        assert(lc::validateWriteMultipleRegistersRequest(slave, 0x2600, words, 7).isOk() == allowed);
        assert(lc::validateWriteSingleRegisterRequest(1, 0x0036, slave, SingleWrite::COMMISSIONING).isOk() == allowed);
    }
    struct Range { uint16_t start, count; };
    const Range forbiddenReads[] = {
        {0x0010, 0}, {0x0006, 19}, {0x0312, 1}, {0x0313, 1}, {0x0312, 3},
        {0x0317, 3}, {0x2400, 2}, {0x2402, 1}, {0x03F0, 1}, {0x03F1, 1},
        {0x0031, 1}, {0x2404, 2}, {0xFFFF, 2}, {0x0006, 0xFFFF}
    };
    for (const Range& r : forbiddenReads) assert(!lc::validateReadRegistersRequest(1, r.start, r.count));
    assert(lc::validateReadRegistersRequest(1, 0x0006, 18));
    assert(lc::validateReadRegistersRequest(1, 0x2401, 1));
    assert(lc::validateReadRegistersRequest(1, 0x2403, 1));
    assert(lc::validateReadRegistersRequest(1, 0x0312, 4));
    assert(lc::validateReadRegistersRequest(1, 0x0314, 2));
    const uint16_t forbiddenSettings[] = {0x0312, 0x0317, 0x0031, 0x0008, 0x2402, 0x03F0,
                                          0x03F1, 0x0036, 0x2403, 0x2406, 0x240D, 0x240E};
    for (uint16_t reg : forbiddenSettings)
        assert(!lc::validateWriteSingleRegisterRequest(1, reg, 1, SingleWrite::SETTING));
    assert(lc::validateWriteSingleRegisterRequest(1, 2, 0xFFFF, SingleWrite::SETTING));
    assert(!lc::validateWriteSingleRegisterRequest(1, 2, 1, SingleWrite::ACTION));
    assert(!lc::validateWriteSingleRegisterRequest(1, 0x2402, 0x18, SingleWrite::ACTION));
    assert(!lc::validateWriteSingleRegisterRequest(1, 0x2402, 0x81, SingleWrite::ACTION));
    assert(!lc::validateWriteSingleRegisterRequest(1, 0x2402, 0x40, SingleWrite::COMMISSIONING));
    assert(!lc::validateWriteSingleRegisterRequest(1, 2, 1, static_cast<SingleWrite>(0xFF)));
    assert(!lc::validateWriteSingleRegisterRequest(1, 0x0036, 0x0101, SingleWrite::COMMISSIONING));

    uint16_t pair[] = {0xFEDC, 0x7FFF};
    uint8_t bytes[13];
    assert(lc::buildWriteMultipleRegisters(247, 0x240D, pair, 2, bytes, 13) == 13);
    const uint8_t headerAndData[] = {247, 0x10, 0x24, 0x0D, 0, 2, 4, 0xFE, 0xDC, 0x7F, 0xFF};
    assert(std::equal(headerAndData, headerAndData + sizeof(headerAndData), bytes));
    checkCrc(bytes);
    for (unsigned slot = 0; slot < 8; ++slot) {
        const auto base = static_cast<uint16_t>(0x2600 + 8 * slot);
        assert(lc::validateReadRegistersRequest(1, base, 7));
        assert(!lc::validateReadRegistersRequest(1, base, 8));
        assert(!lc::validateReadRegistersRequest(1, base + 7, 1));
        assert(!lc::validateWriteSingleRegisterRequest(1, base + 1, 0, SingleWrite::SETTING));
        assert(!lc::validateWriteSingleRegisterRequest(1, base + 2, 0, SingleWrite::SETTING));
        assert(lc::validateWriteMultipleRegistersRequest(1, base, words, 6));
        assert(lc::validateWriteMultipleRegistersRequest(1, base, words, 7));
        assert(lc::validateWriteMultipleRegistersRequest(1, base + 1, pair, 2));
        assert(!lc::validateWriteMultipleRegistersRequest(1, base, words, 5));
        assert(!lc::validateWriteMultipleRegistersRequest(1, base + 1, words, 1));
        assert(!lc::validateWriteMultipleRegistersRequest(1, base + 2, words, 2));
    }
    assert(lc::validateWriteMultipleRegistersRequest(1, 0x240D, pair, 2));
    pair[1] = 0x8000;
    assert(lc::validateWriteMultipleRegistersRequest(1, 0x240D, pair, 2).code == Err::ILLEGAL_VALUE);
    assert(lc::validateWriteMultipleRegistersRequest(1, 0x2601, pair, 2).code == Err::ILLEGAL_VALUE);
    const uint16_t negativeRecord[] = {0, 0, 0xFFFF, 0, 1, 1, 0};
    assert(!lc::validateWriteMultipleRegistersRequest(1, 0x240C, negativeRecord, 7));
    assert(!lc::validateWriteMultipleRegistersRequest(1, 0x2638, negativeRecord, 6));
    for (uint16_t start = 0x2403; start <= 0x2408; ++start) {
        assert(!lc::validateWriteMultipleRegistersRequest(1, start, words, 2));
        assert(!lc::validateWriteSingleRegisterRequest(1, start, 1, SingleWrite::SETTING));
    }
    assert(!lc::validateWriteMultipleRegistersRequest(1, 0x240C, nullptr, 7));
    assert(!lc::validateWriteMultipleRegistersRequest(1, 0xFFFF, words, 0xFFFF));
}

void failedRead(const uint8_t* frame, std::size_t length, FrameError reason,
                uint16_t start = 0x0312, uint16_t expected = 2) {
    uint16_t output[] = {0x1234, 0xFEDC};
    std::size_t count = 42;
    FrameError error = FrameError::NONE;
    assert(!lc::validateReadResponseExpected(frame, length, 1, start, expected, &error));
    assert(error == reason);
    assert(!lc::parseRegisters(frame, length, 1, start, expected, output, 2, count, &error));
    assert(error == reason && count == 0 && output[0] == 0x1234 && output[1] == 0xFEDC);
}

void readReplies() {
    uint8_t frame[] = {1, 3, 4, 0xFE, 0xDC, 0x98, 0x76, 0, 0};
    seal(frame);
    uint16_t output[] = {0, 0, 0xCAFE};
    std::size_t count = 0;
    assert(lc::parseRegisters(frame, sizeof(frame), 1, 0x0314, 2, output, 3, count));
    assert(count == 2 && output[0] == 0xFEDC && output[1] == 0x9876 && output[2] == 0xCAFE);
    assert(lc::joinPositionWords(output[0], output[1]) == 0x9876FEDCu);
    for (std::size_t n = 0; n < sizeof(frame); ++n) failedRead(frame, n, FrameError::LENGTH);
    failedRead(frame, sizeof(frame) + 1, FrameError::LENGTH);
    failedRead(frame, std::numeric_limits<std::size_t>::max(), FrameError::LENGTH);
    failedRead(nullptr, sizeof(frame), FrameError::ARGUMENT);
    failedRead(frame, sizeof(frame), FrameError::ARGUMENT, 0x0313);
    failedRead(frame, sizeof(frame), FrameError::ARGUMENT, 0x0312, 1);
    frame[0] = 2;
    seal(frame);
    failedRead(frame, sizeof(frame), FrameError::ADDRESS);
    frame[0] = 1;
    frame[1] = 4;
    seal(frame);
    failedRead(frame, sizeof(frame), FrameError::FUNCTION);
    frame[1] = 3;
    frame[2] = 2;
    seal(frame);
    failedRead(frame, sizeof(frame), FrameError::BYTE_COUNT);
    frame[2] = 4;
    seal(frame);
    std::swap(frame[7], frame[8]);
    failedRead(frame, sizeof(frame), FrameError::CRC);

    uint8_t longest[41] = {247, 3, 36};
    uint16_t result[18] = {};
    for (unsigned i = 0; i < 18; ++i) {
        longest[3 + 2 * i] = static_cast<uint8_t>(i + 1);
        longest[4 + 2 * i] = static_cast<uint8_t>(0xF0 - i);
    }
    seal(longest);
    assert(lc::parseRegisters(longest, 41, 247, 0x0006, 18, result, 18, count));
    assert(count == 18);
    for (unsigned i = 0; i < 18; ++i) assert(result[i] == (i + 1) * 256 + 0xF0 - i);
}

void writeReplies() {
    const uint16_t pair[] = {30000, 0};
    FrameError error = FrameError::NONE;
    struct Single { uint16_t reg, value; SingleWrite kind; };
    const Single ordinary[] = {{2, 0xFEBA, SingleWrite::SETTING}, {0x0036, 247, SingleWrite::COMMISSIONING}};
    for (const Single& s : ordinary) {
        uint8_t echo[] = {2, 6, 0, static_cast<uint8_t>(s.reg), static_cast<uint8_t>(s.value >> 8),
                          static_cast<uint8_t>(s.value), 0, 0};
        seal(echo);
        uint8_t built[8];
        assert(lc::buildWriteSingleRegister(2, s.reg, s.value, s.kind, built, 8) == 8);
        assert(std::equal(built, built + 8, echo));
        assert(lc::parseWriteSingleRegister(echo, 8, 2, s.reg, s.value, s.kind, &error));
        assert(error == FrameError::NONE);
    }
    auto single = [&](const uint8_t* reply, std::size_t size) {
        return lc::parseWriteSingleRegister(reply, size, 1, 0x2402, 0x10, SingleWrite::ACTION, &error);
    };
    auto multiple = [&](const uint8_t* reply, std::size_t size) {
        return lc::parseWriteMultipleRegisters(reply, size, 1, 0x2601, pair, 2, &error);
    };
    for (std::size_t n = 0; n < 8; ++n) {
        assert(!single(manual_segment0_start, n) && error == FrameError::LENGTH);
        assert(!multiple(manual_segment0_pair_reply, n) && error == FrameError::LENGTH);
    }
    assert(!single(manual_segment0_start, 9) && error == FrameError::LENGTH);
    assert(!multiple(manual_segment0_pair_reply, 9) && error == FrameError::LENGTH);
    assert(!single(nullptr, 8) && error == FrameError::ARGUMENT);
    assert(!multiple(nullptr, 8) && error == FrameError::ARGUMENT);
    uint8_t frame[8];
    const FrameError reason[] = {FrameError::ADDRESS, FrameError::FUNCTION,
                                 FrameError::ECHO, FrameError::ECHO, FrameError::ECHO, FrameError::ECHO,
                                 FrameError::CRC, FrameError::CRC};
    for (unsigned offset = 0; offset < 8; ++offset) {
        std::memcpy(frame, manual_segment0_start, 8);
        frame[offset] ^= 1;
        if (offset < 6) seal(frame);
        assert(!single(frame, 8) && error == reason[offset]);
        std::memcpy(frame, manual_segment0_pair_reply, 8);
        frame[offset] ^= 1;
        if (offset < 6) seal(frame);
        assert(!multiple(frame, 8) && error == reason[offset]);
    }
    assert(!lc::parseWriteSingleRegister(manual_segment0_start, 8, 1, 0x2402, 0x10, SingleWrite::SETTING, &error));
    assert(error == FrameError::ARGUMENT);
    const uint16_t negativePair[] = {30000, 0x8000};
    assert(lc::parseWriteMultipleRegisters(manual_segment0_pair_reply, 8, 1, 0x2601, negativePair, 2,
                                          &error).code == Err::ILLEGAL_VALUE);
    assert(error == FrameError::ARGUMENT);
    assert(!lc::parseWriteMultipleRegisters(manual_segment0_pair_reply, 8, 1, 0x2600, pair, 2, &error));
    assert(error == FrameError::ARGUMENT);
}

void exceptions() {
    uint16_t output[] = {0xABCD, 0x1234};
    const uint16_t words[] = {0, 0};
    FrameError error = FrameError::NONE;
    for (unsigned number = 0; number <= 255; ++number) {
        const auto code = static_cast<uint8_t>(number);
        assert(lc::isDocumentedRejection(code) == (number >= 2 && number <= 4));
        uint8_t frame[] = {1, 0x83, code, 0, 0};
        seal(frame);
        std::size_t count = 7;
        auto status = lc::parseRegisters(frame, 5, 1, 0x0312, 2, output, 2, count, &error);
        assert(status.code == Err::EXCEPTION && status.detail == code && error == FrameError::EXCEPTION);
        assert(count == 0 && output[0] == 0xABCD && output[1] == 0x1234);
        frame[1] = 0x86;
        seal(frame);
        status = lc::parseWriteSingleRegister(frame, 5, 1, 2, 1, SingleWrite::SETTING, &error);
        assert(status.code == Err::EXCEPTION && status.detail == code && error == FrameError::EXCEPTION);
        frame[1] = 0x90;
        seal(frame);
        status = lc::parseWriteMultipleRegisters(frame, 5, 1, 0x240D, words, 2, &error);
        assert(status.code == Err::EXCEPTION && status.detail == code && error == FrameError::EXCEPTION);
    }
    uint8_t bad[] = {1, 0x83, 4, 0, 0};
    seal(bad);
    for (unsigned n = 0; n < 5; ++n) failedRead(bad, n, FrameError::LENGTH);
    failedRead(bad, 6, FrameError::LENGTH);
    bad[4] ^= 1;
    failedRead(bad, 5, FrameError::CRC);
    failedRead(derived_exception, 5, FrameError::FUNCTION);
}

void bufferBounds() {
    uint8_t bytes[24];
    std::fill(bytes, bytes + 24, uint8_t(0xA5));
    const uint16_t home[] = {12, 0, 0, 100, 10, 100, 100};
    for (std::size_t capacity = 0; capacity < 23; ++capacity) {
        if (capacity < 8) {
            assert(lc::buildReadRegisters(1, 0x0010, 1, bytes, capacity) == 0);
            assert(lc::buildWriteSingleRegister(1, 2, 17, SingleWrite::SETTING, bytes, capacity) == 0);
        }
        assert(lc::buildWriteMultipleRegisters(1, 0x240C, home, 7, bytes, capacity) == 0);
    }
    assert(!lc::buildReadRegisters(0, 0x0010, 1, bytes, 24));
    assert(!lc::buildReadRegisters(1, 0x0010, 1, nullptr, 24));
    assert(!lc::buildWriteSingleRegister(1, 0x03F0, 1, SingleWrite::SETTING, bytes, 24));
    assert(!lc::buildWriteSingleRegister(1, 2, 17, SingleWrite::SETTING, nullptr, 24));
    assert(!lc::buildWriteMultipleRegisters(1, 0x2403, home, 7, bytes, 24));
    assert(!lc::buildWriteMultipleRegisters(1, 0x240C, nullptr, 7, bytes, 24));
    assert(!lc::buildWriteMultipleRegisters(1, 0x240C, home, 7, nullptr, 24));
    for (uint8_t v : bytes) assert(v == 0xA5);

    // Both overlap and adjacency use real, aligned storage for the word side.
    uint16_t shared[16] = {};
    auto* raw = reinterpret_cast<uint8_t*>(shared);
    assert(!lc::buildWriteMultipleRegisters(1, 0x2601, shared, 2, raw + 3, 13));
    assert(!lc::buildWriteMultipleRegisters(1, 0x2601, shared + 6, 2, raw, 13));
    for (uint16_t v : shared) assert(v == 0);
    assert(lc::buildWriteMultipleRegisters(1, 0x2601, shared, 2, raw + 4, 13) == 13);
    uint16_t output[] = {0xCAFE, 0xBEEF};
    std::size_t count = 2;
    FrameError error = FrameError::NONE;
    assert(!lc::parseRegisters(manual_position_zero_reply, 9, 1, 0x0312, 2, output, 1, count, &error));
    assert(error == FrameError::CAPACITY && count == 0 && output[0] == 0xCAFE && output[1] == 0xBEEF);
    count = 2;
    assert(!lc::parseRegisters(manual_position_zero_reply, 9, 1, 0x0312, 2, nullptr, 2, count, &error));
    assert(error == FrameError::ARGUMENT && count == 0);
    std::memcpy(raw + 1, manual_position_zero_reply, 9);
    uint16_t snapshot[16];
    std::copy(shared, shared + 16, snapshot);
    for (unsigned offset = 0; offset <= 4; offset += 4) {
        count = 2;
        assert(!lc::parseRegisters(raw + 1, 9, 1, 0x0312, 2, shared + offset, 2, count, &error));
        assert(error == FrameError::OVERLAP && count == 0 && std::equal(shared, shared + 16, snapshot));
    }
    assert(lc::parseRegisters(raw + 1, 9, 1, 0x0312, 2, shared + 5, 2, count));
    assert(count == 2 && shared[5] == 0 && shared[6] == 0);
}

} // namespace

int main() {
    publishedFrames();
    requestPolicy();
    readReplies();
    writeReplies();
    exceptions();
    bufferBounds();
}
