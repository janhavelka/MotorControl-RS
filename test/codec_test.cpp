// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/ess_rs/Codec.h"
#include "TestCrc.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <vector>

using MotorControlRS::Err;
using MotorControlRS::Status;
using namespace MotorControlRS::ESS_RS;

namespace {

// Literal frames from the function manual, physical pages 7-8. The FC10
// paragraph has the correct FD 12 CRC; the diagram's B9 56 is a source error.
const uint8_t READ_REQUEST[] = {1, 3, 0, 0x23, 0, 1, 0x75, 0xC0};
const uint8_t READ_RESPONSE[] = {1, 3, 2, 0, 0x3C, 0xB8, 0x55};
const uint8_t POSITION_RESPONSE[] = {1, 3, 6, 0, 0, 0x13, 0x88, 0, 0, 0xA5, 0xDB};
const uint8_t SINGLE_WRITE[] = {1, 6, 0, 0x23, 0, 0x3C, 0x78, 0x11};
const uint8_t MULTIPLE_REQUEST[] = {1, 0x10, 0, 0x24, 0, 2, 4, 0, 0, 0x13, 0x88, 0xFD, 0x12};
const uint8_t MULTIPLE_RESPONSE[] = {1, 0x10, 0, 0x24, 0, 2, 1, 0xC3};
const uint8_t PROBE_REQUEST[] = {1, 3, 0, 0, 0, 1, 0x84, 0x0A};

// Independent fixture CRC: forward polynomial 0x8005 with reflected bytes.
// Production uses the reflected polynomial 0xA001. Literal vectors above and
// the published CRC-16/MODBUS check value also verify this fixture helper.
uint16_t reflect(uint16_t value, unsigned bits) {
    uint16_t result = 0;
    for (unsigned bit = 0; bit < bits; ++bit) {
        result = static_cast<uint16_t>((result << 1) | (value & 1));
        value >>= 1;
    }
    return result;
}

uint16_t fixtureCrc(const uint8_t* bytes, std::size_t length) {
    uint16_t crc = 0xFFFF;
    for (std::size_t i = 0; i < length; ++i) {
        crc ^= static_cast<uint16_t>(reflect(bytes[i], 8) << 8);
        for (unsigned bit = 0; bit < 8; ++bit) {
            const bool high = (crc & 0x8000) != 0;
            crc = static_cast<uint16_t>(crc << 1);
            if (high) crc ^= 0x8005;
        }
    }
    return reflect(crc, 16);
}

void seal(uint8_t* frame, std::size_t length) {
    assert(length >= 2);
    const uint16_t crc = fixtureCrc(frame, length - 2);
    frame[length - 2] = static_cast<uint8_t>(crc);
    frame[length - 1] = static_cast<uint8_t>(crc >> 8);
}

// The shared test CRC (TestCrc.h) builds expected frames in other suites.
// Pin it to the published CRC-16/MODBUS check value and a manual frame.
void testSharedTestCrc() {
    const uint8_t check[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    assert(TestCrc::modbus(check, sizeof(check)) == 0x4B37);
    assert(TestCrc::crc({1, 3, 0, 0x23, 0, 1}) ==
           std::vector<uint8_t>(READ_REQUEST, READ_REQUEST + sizeof(READ_REQUEST)));
}

template<typename T, std::size_t N>
void filled(const T (&values)[N], T expected) {
    for (std::size_t i = 0; i < N; ++i) assert(values[i] == expected);
}

void testCrcAndSizes() {
    const uint8_t check[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    assert(fixtureCrc(check, sizeof(check)) == 0x4B37);
    assert(calcCrc16(check, sizeof(check)) == 0x4B37);
    assert(calcCrc16(READ_REQUEST, 6) == 0xC075);
    assert(calcCrc16(READ_RESPONSE, 5) == 0x55B8);
    assert(calcCrc16(SINGLE_WRITE, 6) == 0x1178);
    assert(calcCrc16(MULTIPLE_REQUEST, 11) == 0x12FD);
    assert(calcCrc16(MULTIPLE_RESPONSE, 6) == 0xC301);
    assert(calcCrc16(MULTIPLE_REQUEST, sizeof(MULTIPLE_REQUEST)) == 0);
    assert(calcCrc16(nullptr, 0) == 0xFFFF);
    assert(calcCrc16(nullptr, 1) == 0);
    uint8_t bytes[256];
    for (std::size_t i = 0; i < sizeof(bytes); ++i) bytes[i] = static_cast<uint8_t>(i);
    assert(calcCrc16(bytes, sizeof(bytes)) == fixtureCrc(bytes, sizeof(bytes)));
    // Impossible lengths must return before touching bytes beyond this fixture.
    assert(calcCrc16(check, 257) == 0);
    assert(calcCrc16(check, std::numeric_limits<std::size_t>::max()) == 0);

    assert(expectedReadRegistersLen(0) == 0);
    assert(expectedReadRegistersLen(1) == 7);
    assert(expectedReadRegistersLen(16) == 37);
    assert(expectedReadRegistersLen(17) == 0);
    assert(expectedReadRegistersLen(0xFFFF) == 0);
    assert(expectedWriteSingleRegisterLen() == 8);
    assert(expectedWriteMultipleRegistersLen(0) == 0);
    assert(expectedWriteMultipleRegistersLen(1) == 0);
    assert(expectedWriteMultipleRegistersLen(2) == 13);
    assert(expectedWriteMultipleRegistersLen(3) == 15);
    assert(expectedWriteMultipleRegistersLen(4) == 0);
    assert(expectedWriteMultipleRegistersLen(5) == 19);
    assert(expectedWriteMultipleRegistersLen(6) == 21);
    assert(expectedWriteMultipleRegistersLen(7) == 0);
    assert(expectedWriteMultipleRegistersLen(0xFFFF) == 0);
}

void testRequestPolicy() {
    for (unsigned address = 0; address <= 255; ++address) {
        const bool valid = address >= 1 && address <= 247;
        assert(isValidAddress(static_cast<uint8_t>(address)) == valid);
        assert(validateReadRegistersRequest(static_cast<uint8_t>(address), 0, 1).isOk() == valid);
    }
    assert(isReadRangeValid(0, 4));
    assert(isReadRangeValid(0x000A, 1)); // Raw halves can be inspected independently.
    assert(isReadRangeValid(0x000B, 1));
    assert(isReadRangeValid(0x0100, 16));
    assert(!isReadRangeValid(0x0100, 17));
    assert(!isReadRangeValid(0x0100, 0));
    assert(!isReadRangeValid(0x0003, 2)); // Undocumented gap.
    assert(!isReadRangeValid(0x0027, 1)); // Write-only motion command.
    assert(!isReadRangeValid(0x003B, 1)); // Source does not establish access.
    assert(!isReadRangeValid(0x0065, 1)); // Reserved segment word.
    assert(!isReadRangeValid(0xFFFF, 2));
    assert(!isReadRangeValid(0, 0xFFFF));

    assert(validateWriteSingleRegisterRequest(247, 0x0023, 0xFFFF));
    assert(validateWriteSingleRegisterRequest(1, 0x0027, 0x0100));
    assert(validateWriteSingleRegisterRequest(0, 0x0023, 1).code == Err::INVALID_CONFIG);
    const uint16_t denied[] = {0, 4, 0x000A, 0x0024, 0x0025, 0x003B, 0x0065, 0xFFFF};
    for (std::size_t i = 0; i < sizeof(denied) / sizeof(denied[0]); ++i) {
        assert(validateWriteSingleRegisterRequest(1, denied[i], 0).code == Err::UNSUPPORTED);
    }
    const uint16_t words[] = {0, 5000};
    assert(validateWriteMultipleRegistersRequest(1, 0x0024, words, 2));
    assert(validateWriteMultipleRegistersRequest(0, 0x0024, words, 2).code == Err::INVALID_CONFIG);
    assert(validateWriteMultipleRegistersRequest(1, 0x0024, nullptr, 2).code == Err::INVALID_CONFIG);
    assert(validateWriteMultipleRegistersRequest(1, 0x0023, words, 2).code == Err::UNSUPPORTED);
    assert(validateWriteMultipleRegistersRequest(1, 0x0025, words, 2).code == Err::UNSUPPORTED);
    const uint16_t deniedCounts[] = {0, 1, 3, 16, 123, 0xFFFF};
    for (std::size_t i = 0; i < sizeof(deniedCounts) / sizeof(deniedCounts[0]); ++i) {
        assert(validateWriteMultipleRegistersRequest(1, 0x0024, words, deniedCounts[i]).code == Err::UNSUPPORTED);
    }
}

void testWritePolicyBoundaries() {
    // Independent admission oracle: these are the four reviewed manual windows
    // and the promoted pairs, not a list obtained from the generated production
    // access table. Exhaust the address domain for every supported count and
    // representative bad counts.
    const uint16_t counts[] = {0, 1, 2, 3, 4, 5, 6, 7, 16, 123, 0xFFFF};
    const uint16_t words[6] = {0x1234, 0x5678, 3, 4, 5, 6};
    for (uint32_t start = 0; start <= 0xFFFF; ++start) {
        for (uint16_t count : counts) {
            // Wired bench 10 promoted the two soft-limit pairs and wired bench 13
            // the sixteen stored PT target pairs 0x0060 + 6(n-1)/2 (D10).
            const bool ptTarget = count == 2 && start >= 0x0060 && start <= 0x00BA && (start - 0x0060) % 6 == 0;
            const bool permitted = (start == 0x0024 && count == 2) ||
                (start == 0x0021 && count == 5) ||
                (start == 0x001D && count == 3) ||
                (start == 0x0031 && count == 6) ||
                (start == 0x0037 && count == 2) ||
                (start == 0x0039 && count == 2) || ptTarget;
            const Status status = validateWriteMultipleRegistersRequest(1,
                static_cast<uint16_t>(start), words, count);
            assert(status.isOk() == permitted);
            if (!permitted) assert(status.code == Err::UNSUPPORTED);
        }
    }

    // FC06 must not become an escape hatch for either half of any paired field.
    // The first pair is read-only; all remaining entries are documented RW.
    const uint16_t ordinaryPairs[] = {0x000A, 0x0024, 0x0035, 0x0037, 0x0039};
    uint8_t output[22];
    std::memset(output, 0xA5, sizeof(output));
    for (unsigned index = 0; index < 21; ++index) {
        const uint16_t start = index < 5 ? ordinaryPairs[index] :
            static_cast<uint16_t>(0x0060 + (index - 5) * 6);
        for (uint16_t half = 0; half < 2; ++half) {
            const uint16_t reg = static_cast<uint16_t>(start + half);
            assert(validateWriteSingleRegisterRequest(1, reg, 0x1234).code == Err::UNSUPPORTED);
            assert(buildWriteSingleRegister(1, reg, 0x1234, output, sizeof(output)) == 0);
            uint8_t echo[] = {1, 6, static_cast<uint8_t>(reg >> 8),
                static_cast<uint8_t>(reg), 0x12, 0x34, 0, 0};
            seal(echo, sizeof(echo));
            FrameError error = FrameError::NONE;
            assert(parseWriteSingleRegister(echo, sizeof(echo), 1, reg, 0x1234,
                &error).code == Err::UNSUPPORTED);
            assert(error == FrameError::ARGUMENT);
            filled(output, uint8_t(0xA5));
        }
        // Reviewed standalone pair writes: 0x0024 and the promoted limit and PT target pairs.
        if (start == 0x0024 || start == 0x0037 || start == 0x0039 || start >= 0x0060) continue;
        assert(buildWriteMultipleRegisters(1, start, words, 2, output, sizeof(output)) == 0);
        uint8_t echo[] = {1, 0x10, static_cast<uint8_t>(start >> 8),
            static_cast<uint8_t>(start), 0, 2, 0, 0};
        seal(echo, sizeof(echo));
        FrameError error = FrameError::NONE;
        assert(parseWriteMultipleRegisters(echo, sizeof(echo), 1, start, 2,
            &error).code == Err::UNSUPPORTED);
        assert(error == FrameError::ARGUMENT);
        filled(output, uint8_t(0xA5));
    }
    // Stored records must not admit a whole-record span containing the reserved
    // final word, or a smaller span merely because all words are documented RW.
    for (uint16_t index = 0; index < 16; ++index) {
        const uint16_t start = static_cast<uint16_t>(0x0060 + index * 6);
        assert(buildWriteMultipleRegisters(1, start, words, 5, output, sizeof(output)) == 0);
        assert(buildWriteMultipleRegisters(1, start, words, 6, output, sizeof(output)) == 0);
        assert(buildWriteSingleRegister(1, start + 5, 0, output, sizeof(output)) == 0);
        filled(output, uint8_t(0xA5));
    }
}

void testBuilders() {
    uint8_t output[40];
    std::memset(output, 0xA5, sizeof(output));
    assert(buildReadRegisters(1, 0x0023, 1, output, 8) == sizeof(READ_REQUEST));
    assert(std::memcmp(output, READ_REQUEST, sizeof(READ_REQUEST)) == 0);
    assert(output[8] == 0xA5);
    assert(buildWriteSingleRegister(1, 0x0023, 60, output, 8) == sizeof(SINGLE_WRITE));
    assert(std::memcmp(output, SINGLE_WRITE, sizeof(SINGLE_WRITE)) == 0);
    const uint16_t words[] = {0, 5000};
    assert(buildWriteMultipleRegisters(1, 0x0024, words, 2, output, 13) == sizeof(MULTIPLE_REQUEST));
    assert(std::memcmp(output, MULTIPLE_REQUEST, sizeof(MULTIPLE_REQUEST)) == 0);
    assert(output[13] == 0xA5);
    assert(buildProbe(1, output, 8) == sizeof(PROBE_REQUEST));
    assert(std::memcmp(output, PROBE_REQUEST, sizeof(PROBE_REQUEST)) == 0);

    std::memset(output, 0xA5, sizeof(output));
    for (std::size_t capacity = 0; capacity < 8; ++capacity) {
        assert(buildReadRegisters(1, 0x0023, 1, output, capacity) == 0);
        assert(buildWriteSingleRegister(1, 0x0023, 60, output, capacity) == 0);
        assert(buildProbe(1, output, capacity) == 0);
        filled(output, uint8_t(0xA5));
    }
    for (std::size_t capacity = 0; capacity < 13; ++capacity) {
        assert(buildWriteMultipleRegisters(1, 0x0024, words, 2, output, capacity) == 0);
        filled(output, uint8_t(0xA5));
    }
    assert(buildReadRegisters(1, 0x0023, 1, nullptr, 8) == 0);
    assert(buildWriteSingleRegister(1, 0x0023, 60, nullptr, 8) == 0);
    assert(buildWriteMultipleRegisters(1, 0x0024, words, 2, nullptr, 13) == 0);
    assert(buildProbe(1, nullptr, 8) == 0);
    assert(buildReadRegisters(0, 0x0023, 1, output, sizeof(output)) == 0);
    assert(buildReadRegisters(1, 0x0027, 1, output, sizeof(output)) == 0);
    assert(buildReadRegisters(1, 0x0100, 17, output, sizeof(output)) == 0);
    assert(buildWriteSingleRegister(1, 0x0024, 0, output, sizeof(output)) == 0);
    assert(buildWriteSingleRegister(248, 0x0023, 0, output, sizeof(output)) == 0);
    assert(buildWriteMultipleRegisters(1, 0x0024, nullptr, 2, output, sizeof(output)) == 0);
    assert(buildWriteMultipleRegisters(1, 0x0023, words, 2, output, sizeof(output)) == 0);
    assert(buildWriteMultipleRegisters(1, 0x0024, words, 0xFFFF, output, sizeof(output)) == 0);
    assert(buildProbe(0, output, sizeof(output)) == 0);
    filled(output, uint8_t(0xA5));

    uint16_t shared[10];
    for (std::size_t i = 0; i < 10; ++i) shared[i] = 0xA55A;
    uint8_t* bytes = reinterpret_cast<uint8_t*>(shared);
    assert(buildWriteMultipleRegisters(1, 0x0024, shared, 2, bytes, sizeof(shared)) == 0);
    assert(buildWriteMultipleRegisters(1, 0x0024, shared + 3, 2, bytes, sizeof(shared)) == 0);
    assert(buildWriteMultipleRegisters(1, 0x0024, shared, 2, bytes + 1, sizeof(shared) - 1) == 0);
    filled(shared, uint16_t(0xA55A));
}

void readFailure(const uint8_t* frame, std::size_t length, uint8_t address,
                 uint16_t expectedCount, FrameError reason) {
    uint16_t words[17];
    for (std::size_t i = 0; i < 17; ++i) words[i] = 0xA55A;
    std::size_t count = 99;
    FrameError error = FrameError::NONE;
    const Status status = parseRegisters(frame, length, address, expectedCount,
                                         words, 17, count, &error);
    assert(!status && error == reason && count == 0);
    filled(words, uint16_t(0xA55A));
    FrameError validationError = FrameError::NONE;
    const Status validation = validateReadResponseExpected(frame, length, address,
                                                           expectedCount, &validationError);
    assert(validation.code == status.code && validationError == error);
}

void testReadResponses() {
    uint16_t value = 0xA55A;
    FrameError error = FrameError::CRC;
    assert(validateReadResponseExpected(READ_RESPONSE, sizeof(READ_RESPONSE), 1, 1, &error));
    assert(error == FrameError::NONE);
    assert(parseRegister(READ_RESPONSE, sizeof(READ_RESPONSE), 1, value, &error));
    assert(value == 60 && error == FrameError::NONE);
    uint16_t words[17] = {};
    std::size_t count = 99;
    assert(parseRegisters(POSITION_RESPONSE, sizeof(POSITION_RESPONSE), 1, 3,
                          words, 17, count, &error));
    assert(count == 3 && words[0] == 0 && words[1] == 5000 && words[2] == 0);
    assert(words[3] == 0 && error == FrameError::NONE);

    uint8_t maximum[37] = {247, 3, 32};
    for (unsigned i = 0; i < 16; ++i) {
        maximum[3 + i * 2] = static_cast<uint8_t>(i);
        maximum[4 + i * 2] = static_cast<uint8_t>(255 - i);
    }
    seal(maximum, sizeof(maximum));
    assert(parseRegisters(maximum, sizeof(maximum), 247, 16, words, 16, count));
    assert(count == 16);
    for (unsigned i = 0; i < 16; ++i) assert(words[i] == (i * 256 + 255 - i));

    for (std::size_t length = 0; length < sizeof(READ_RESPONSE); ++length) {
        readFailure(READ_RESPONSE, length, 1, 1, FrameError::LENGTH);
    }
    uint8_t longer[8] = {1, 3, 2, 0, 60, 0, 0, 0};
    seal(longer, sizeof(longer));
    readFailure(longer, sizeof(longer), 1, 1, FrameError::LENGTH);
    readFailure(READ_RESPONSE, std::numeric_limits<std::size_t>::max(), 1, 1, FrameError::LENGTH);
    readFailure(nullptr, 7, 1, 1, FrameError::ARGUMENT);
    readFailure(READ_RESPONSE, 7, 0, 1, FrameError::ARGUMENT);
    readFailure(READ_RESPONSE, 7, 248, 1, FrameError::ARGUMENT);
    readFailure(READ_RESPONSE, 7, 1, 0, FrameError::ARGUMENT);
    readFailure(READ_RESPONSE, 7, 1, 17, FrameError::ARGUMENT);
    // A large destination is not permission to accept a different reply count.
    readFailure(POSITION_RESPONSE, sizeof(POSITION_RESPONSE), 1, 1, FrameError::LENGTH);

    uint8_t frame[sizeof(READ_RESPONSE)];
    std::memcpy(frame, READ_RESPONSE, sizeof(frame));
    frame[0] = 2;
    seal(frame, sizeof(frame));
    readFailure(frame, sizeof(frame), 1, 1, FrameError::ADDRESS);
    frame[0] = 1;
    frame[1] = 4;
    seal(frame, sizeof(frame));
    readFailure(frame, sizeof(frame), 1, 1, FrameError::FUNCTION);
    frame[1] = 3;
    const uint8_t wrongCounts[] = {0, 1, 3, 4, 32, 255};
    for (std::size_t i = 0; i < sizeof(wrongCounts); ++i) {
        frame[2] = wrongCounts[i];
        seal(frame, sizeof(frame));
        readFailure(frame, sizeof(frame), 1, 1, FrameError::BYTE_COUNT);
    }
    frame[2] = 2;
    seal(frame, sizeof(frame));
    frame[6] ^= 1;
    readFailure(frame, sizeof(frame), 1, 1, FrameError::CRC);
    assert(validateReadResponseExpected(frame, sizeof(frame), 1, 1).code == Err::CRC_ERROR);
    value = 0xA55A;
    assert(!parseRegister(frame, sizeof(frame), 1, value));
    assert(value == 0xA55A);

    for (std::size_t i = 0; i < 17; ++i) words[i] = 0xA55A;
    count = 99;
    assert(!parseRegisters(POSITION_RESPONSE, sizeof(POSITION_RESPONSE), 1, 3, words, 2, count, &error));
    assert(count == 0 && error == FrameError::CAPACITY);
    filled(words, uint16_t(0xA55A));
    assert(!parseRegisters(READ_RESPONSE, sizeof(READ_RESPONSE), 1, 1, nullptr, 1, count, &error));
    assert(count == 0 && error == FrameError::ARGUMENT);

    uint16_t shared[8] = {};
    uint8_t* bytes = reinterpret_cast<uint8_t*>(shared);
    std::memcpy(bytes, READ_RESPONSE, sizeof(READ_RESPONSE));
    uint16_t saved[8];
    std::memcpy(saved, shared, sizeof(shared));
    assert(!parseRegisters(bytes, sizeof(READ_RESPONSE), 1, 1, shared, 8, count, &error));
    assert(count == 0 && error == FrameError::OVERLAP);
    assert(std::memcmp(shared, saved, sizeof(shared)) == 0);
    assert(!parseRegister(bytes, sizeof(READ_RESPONSE), 1, shared[2], &error));
    assert(error == FrameError::OVERLAP);
    assert(std::memcmp(shared, saved, sizeof(shared)) == 0);
}

void testExceptionsAndPrecedence() {
    // These fixed unknown-code frames were computed independently of the codec.
    const uint8_t read[] = {1, 0x83, 0xE7, 1, 0x7A};
    const uint8_t single[] = {1, 0x86, 0xE7, 2, 0x2A};
    const uint8_t multiple[] = {1, 0x90, 0xE7, 0x0C, 0x4A};
    const Status results[] = {
        validateReadResponseExpected(read, sizeof(read), 1, 1),
        parseWriteSingleRegister(single, sizeof(single), 1, 0x0023, 60),
        parseWriteMultipleRegisters(multiple, sizeof(multiple), 1, 0x0024, 2)
    };
    for (std::size_t i = 0; i < 3; ++i) {
        assert(results[i].code == Err::EXCEPTION && results[i].detail == 0xE7);
    }
    for (unsigned function = 0; function < 2; ++function) {
        uint8_t reply[6] = {1, function == 0 ? uint8_t(0x86) : uint8_t(0x90), 0xE7, 0, 0, 0};
        seal(reply, 5);
        FrameError diagnostic = FrameError::NONE;
        for (std::size_t length = 0; length < 5; ++length) {
            const Status result = function == 0 ?
                parseWriteSingleRegister(reply, length, 1, 0x0023, 60, &diagnostic) :
                parseWriteMultipleRegisters(reply, length, 1, 0x0024, 2, &diagnostic);
            assert(!result && diagnostic == FrameError::LENGTH);
        }
        reply[4] ^= 1;
        const Status badCrc = function == 0 ?
            parseWriteSingleRegister(reply, 5, 1, 0x0023, 60, &diagnostic) :
            parseWriteMultipleRegisters(reply, 5, 1, 0x0024, 2, &diagnostic);
        assert(badCrc.code == Err::CRC_ERROR && diagnostic == FrameError::CRC);
        seal(reply, 6);
        const Status tooLong = function == 0 ?
            parseWriteSingleRegister(reply, 6, 1, 0x0023, 60, &diagnostic) :
            parseWriteMultipleRegisters(reply, 6, 1, 0x0024, 2, &diagnostic);
        assert(!tooLong && diagnostic == FrameError::LENGTH);
        reply[1] = 0x83;
        seal(reply, 5);
        const Status wrongFunction = function == 0 ?
            parseWriteSingleRegister(reply, 5, 1, 0x0023, 60, &diagnostic) :
            parseWriteMultipleRegisters(reply, 5, 1, 0x0024, 2, &diagnostic);
        assert(!wrongFunction && diagnostic == FrameError::FUNCTION);
    }
    readFailure(read, sizeof(read), 1, 1, FrameError::EXCEPTION);
    readFailure(single, sizeof(single), 1, 1, FrameError::FUNCTION);
    for (std::size_t length = 0; length < sizeof(read); ++length) {
        readFailure(read, length, 1, 1, FrameError::LENGTH);
    }
    uint8_t longer[] = {1, 0x83, 0xE7, 0, 0, 0};
    seal(longer, sizeof(longer));
    readFailure(longer, sizeof(longer), 1, 1, FrameError::LENGTH);
    uint8_t frame[] = {1, 0x83, 0xE7, 1, 0x7B};
    readFailure(frame, sizeof(frame), 1, 1, FrameError::CRC);
    frame[0] = 2; // Address wins over bad CRC.
    readFailure(frame, sizeof(frame), 1, 1, FrameError::ADDRESS);
    frame[0] = 1;
    frame[1] = 0x86; // Function wins over bad CRC.
    readFailure(frame, sizeof(frame), 1, 1, FrameError::FUNCTION);
    readFailure(nullptr, std::numeric_limits<std::size_t>::max(), 0, 0, FrameError::ARGUMENT);
    readFailure(nullptr, std::numeric_limits<std::size_t>::max(), 1, 1, FrameError::ARGUMENT);

    // Preserve every raw exception byte, including zero and future values.
    for (unsigned code = 0; code <= 255; ++code) {
        frame[1] = 0x83;
        frame[2] = static_cast<uint8_t>(code);
        seal(frame, sizeof(frame));
        const Status result = validateReadResponseExpected(frame, sizeof(frame), 1, 1);
        assert(result.code == Err::EXCEPTION && result.detail == static_cast<int32_t>(code));
    }
    uint16_t words[1] = {0xA55A};
    std::size_t count = 99;
    FrameError error;
    assert(parseRegisters(read, sizeof(read), 1, 1, words, 0, count, &error).code == Err::EXCEPTION);
    assert(error == FrameError::EXCEPTION && count == 0 && words[0] == 0xA55A);
    uint16_t model = 0xA55A;
    assert(parseProbe(read, sizeof(read), 1, model).code == Err::EXCEPTION && model == 0xA55A);
}

void testWriteResponses() {
    FrameError error = FrameError::CRC;
    // Sharing the envelope with LC57BK preserves ESS's normal-function length check.
    const uint8_t shortNormal[] = {1, 0x06, 0x04, 0x10, 0x00};
    const Status truncated = parseWriteSingleRegister(shortNormal, sizeof(shortNormal), 1, 0x0023, 60, &error);
    assert(truncated.code == Err::FRAME_ERROR && error == FrameError::LENGTH);
    assert(parseWriteSingleRegister(SINGLE_WRITE, sizeof(SINGLE_WRITE), 1, 0x0023, 60, &error));
    assert(error == FrameError::NONE);
    assert(parseWriteMultipleRegisters(MULTIPLE_RESPONSE, sizeof(MULTIPLE_RESPONSE), 1, 0x0024, 2, &error));
    assert(error == FrameError::NONE);
    for (std::size_t length = 0; length < 8; ++length) {
        assert(!parseWriteSingleRegister(SINGLE_WRITE, length, 1, 0x0023, 60, &error));
        assert(error == FrameError::LENGTH);
        assert(!parseWriteMultipleRegisters(MULTIPLE_RESPONSE, length, 1, 0x0024, 2, &error));
        assert(error == FrameError::LENGTH);
    }
    uint8_t longer[9] = {};
    std::memcpy(longer, SINGLE_WRITE, sizeof(SINGLE_WRITE));
    seal(longer, sizeof(longer));
    assert(!parseWriteSingleRegister(longer, sizeof(longer), 1, 0x0023, 60, &error));
    assert(error == FrameError::LENGTH);
    std::memcpy(longer, MULTIPLE_RESPONSE, sizeof(MULTIPLE_RESPONSE));
    seal(longer, sizeof(longer));
    assert(!parseWriteMultipleRegisters(longer, sizeof(longer), 1, 0x0024, 2, &error));
    assert(error == FrameError::LENGTH);
    assert(!parseWriteSingleRegister(SINGLE_WRITE, std::numeric_limits<std::size_t>::max(), 1, 0x0023, 60, &error));
    assert(error == FrameError::LENGTH);
    assert(!parseWriteMultipleRegisters(MULTIPLE_RESPONSE, std::numeric_limits<std::size_t>::max(), 1, 0x0024, 2, &error));
    assert(error == FrameError::LENGTH);
    assert(!parseWriteSingleRegister(nullptr, 8, 1, 0x0023, 60, &error));
    assert(error == FrameError::ARGUMENT);
    assert(!parseWriteMultipleRegisters(nullptr, 8, 1, 0x0024, 2, &error));
    assert(error == FrameError::ARGUMENT);

    for (unsigned changed = 0; changed < 8; ++changed) {
        uint8_t single[8];
        uint8_t multiple[8];
        std::memcpy(single, SINGLE_WRITE, sizeof(single));
        std::memcpy(multiple, MULTIPLE_RESPONSE, sizeof(multiple));
        single[changed] ^= 1;
        multiple[changed] ^= 1;
        if (changed < 6) {
            seal(single, sizeof(single));
            seal(multiple, sizeof(multiple));
        }
        const FrameError expected = changed == 0 ? FrameError::ADDRESS :
            changed == 1 ? FrameError::FUNCTION : changed < 6 ? FrameError::ECHO : FrameError::CRC;
        assert(!parseWriteSingleRegister(single, sizeof(single), 1, 0x0023, 60, &error));
        assert(error == expected);
        assert(!parseWriteMultipleRegisters(multiple, sizeof(multiple), 1, 0x0024, 2, &error));
        assert(error == expected);
    }
    assert(!parseWriteSingleRegister(SINGLE_WRITE, 8, 0, 0x0023, 60, &error));
    assert(error == FrameError::ARGUMENT);
    assert(!parseWriteSingleRegister(SINGLE_WRITE, 8, 1, 0x0024, 60, &error));
    assert(error == FrameError::ARGUMENT);
    assert(!parseWriteMultipleRegisters(MULTIPLE_RESPONSE, 8, 1, 0x0023, 2, &error));
    assert(error == FrameError::ARGUMENT);
    assert(!parseWriteMultipleRegisters(MULTIPLE_RESPONSE, 8, 1, 0x0024, 1, &error));
    assert(error == FrameError::ARGUMENT);
    // A valid FC10 request must not be mistaken for its shorter acknowledgement.
    assert(!parseWriteMultipleRegisters(MULTIPLE_REQUEST, sizeof(MULTIPLE_REQUEST), 1, 0x0024, 2, &error));
    assert(error == FrameError::LENGTH);
}

void testBulkWindows() {
    // Function manual physical16/18/20. The position request below corrects
    // an extra payload byte in p16; its CRC is independently verified.
    const uint8_t position[] = {1, 0x10, 0, 0x21, 0, 5, 10,
        0, 100, 0, 100, 0, 60, 0, 0, 3, 0xE8, 0xCF, 0x66};
    const uint8_t speed[] = {1, 0x10, 0, 0x1D, 0, 3, 6,
        0, 60, 0, 100, 0, 100, 0x66, 0xDE};
    const uint8_t homing[] = {1, 0x10, 0, 0x31, 0, 6, 12,
        0, 24, 0, 60, 0, 30, 0, 100, 0, 0, 0, 0, 0x2F, 0x3B};
    const uint16_t positionWords[] = {100, 100, 60, 0, 1000};
    const uint16_t speedWords[] = {60, 100, 100};
    const uint16_t homingWords[] = {24, 60, 30, 100, 0, 0};
    const uint8_t positionAck[] = {1, 0x10, 0, 0x21, 0, 5, 0x50, 0};
    const uint8_t speedAck[] = {1, 0x10, 0, 0x1D, 0, 3, 0x10, 0x0E};
    const uint8_t homingAck[] = {1, 0x10, 0, 0x31, 0, 6, 0x11, 0xC4};
    struct Example {
        uint16_t start, count;
        const uint16_t* words;
        const uint8_t* request;
        std::size_t length;
        const uint8_t* ack;
    };
    const Example examples[] = {
        {0x0021, 5, positionWords, position, sizeof(position), positionAck},
        {0x001D, 3, speedWords, speed, sizeof(speed), speedAck},
        {0x0031, 6, homingWords, homing, sizeof(homing), homingAck}
    };
    for (const Example& example : examples) {
        assert(fixtureCrc(example.request, example.length) == 0);
        assert(fixtureCrc(example.ack, 8) == 0);
        uint8_t output[22];
        std::memset(output, 0xA5, sizeof(output));
        for (std::size_t capacity = 0; capacity < example.length; ++capacity) {
            assert(buildWriteMultipleRegisters(1, example.start, example.words,
                                               example.count, output, capacity) == 0);
            filled(output, uint8_t(0xA5));
        }
        assert(buildWriteMultipleRegisters(1, example.start, example.words,
                                           example.count, output, example.length) == example.length);
        assert(std::memcmp(output, example.request, example.length) == 0);
        assert(output[example.length] == 0xA5);
        assert(parseWriteMultipleRegisters(example.ack, 8, 1, example.start, example.count));
        for (unsigned changed = 0; changed < 8; ++changed) {
            uint8_t damaged[8];
            std::memcpy(damaged, example.ack, sizeof(damaged));
            damaged[changed] ^= 1;
            if (changed < 6) seal(damaged, sizeof(damaged));
            FrameError error = FrameError::NONE;
            assert(!parseWriteMultipleRegisters(damaged, sizeof(damaged), 1,
                example.start, example.count, &error));
            assert(error == (changed == 0 ? FrameError::ADDRESS :
                changed == 1 ? FrameError::FUNCTION :
                changed < 6 ? FrameError::ECHO : FrameError::CRC));
        }
        // Neighbouring windows and arbitrary subsets were not demonstrated.
        const uint16_t forbidden[][2] = {
            {static_cast<uint16_t>(example.start - 1), example.count},
            {static_cast<uint16_t>(example.start + 1), example.count},
            {example.start, static_cast<uint16_t>(example.count - 1)},
            {example.start, static_cast<uint16_t>(example.count + 1)}
        };
        for (const auto& span : forbidden) {
            std::memset(output, 0xA5, sizeof(output));
            assert(!validateWriteMultipleRegistersRequest(1, span[0], example.words, span[1]));
            assert(buildWriteMultipleRegisters(1, span[0], example.words, span[1],
                output, sizeof(output)) == 0);
            filled(output, uint8_t(0xA5));
        }
    }
    // p16 has a valid CRC over an invalid FC10 shape: 11 data bytes, count says10.
    const uint8_t malformed[] = {1, 0x10, 0, 0x21, 0, 5, 10,
        0, 100, 0, 100, 0, 60, 0, 0, 0, 3, 0xE8, 0x98, 0xEA};
    assert(fixtureCrc(malformed, sizeof(malformed)) == 0);
    assert(sizeof(malformed) != expectedWriteMultipleRegistersLen(5));
    assert(sizeof(malformed) != static_cast<std::size_t>(9 + malformed[6]));
    assert(!parseWriteMultipleRegisters(malformed, sizeof(malformed), 1, 0x0021, 5));
}

void testProbe() {
    uint8_t frame[] = {1, 3, 2, 0xBE, 0xEF, 0, 0};
    seal(frame, sizeof(frame));
    uint16_t model = 0;
    FrameError error = FrameError::ECHO;
    assert(parseProbe(frame, sizeof(frame), 1, model, &error));
    assert(model == 0xBEEF && error == FrameError::NONE); // Unknown model is retained.
    frame[6] ^= 1;
    assert(!parseProbe(frame, sizeof(frame), 1, model, &error));
    assert(model == 0xBEEF && error == FrameError::CRC);
}

void testWordConversion() {
    const WordOrder orders[] = {WordOrder::HIGH_WORD_FIRST, WordOrder::LOW_WORD_FIRST};
    struct Vector { uint32_t bits; int32_t signedValue; uint16_t high; uint16_t low; };
    const Vector vectors[] = {
        {0, 0, 0, 0}, {1, 1, 0, 1}, {0x12345678u, 305419896, 0x1234, 0x5678},
        {0x7FFFFFFFu, INT32_MAX, 0x7FFF, 0xFFFF},
        {0x80000000u, INT32_MIN, 0x8000, 0}, {0xFFFFFFFFu, -1, 0xFFFF, 0xFFFF},
        {0xFEDCBA99u, -19088743, 0xFEDC, 0xBA99}
    };
    for (std::size_t order = 0; order < 2; ++order) {
        for (std::size_t i = 0; i < sizeof(vectors) / sizeof(vectors[0]); ++i) {
            const Vector& v = vectors[i];
            const uint16_t expected[] = {order == 0 ? v.high : v.low, order == 0 ? v.low : v.high};
            uint16_t encoded[3] = {0xA55A, 0xA55A, 0xA55A};
            assert(encodeUint32(v.bits, orders[order], encoded, 3));
            assert(encoded[0] == expected[0] && encoded[1] == expected[1] && encoded[2] == 0xA55A);
            assert(encodeInt32(v.signedValue, orders[order], encoded, 2));
            assert(encoded[0] == expected[0] && encoded[1] == expected[1] && encoded[2] == 0xA55A);
            uint32_t raw = 123;
            int32_t signedValue = 123;
            // Decoder uses literal expected words, not output from its encoder.
            assert(decodeUint32(expected, 2, orders[order], raw) && raw == v.bits);
            assert(decodeInt32(expected, 2, orders[order], signedValue) && signedValue == v.signedValue);
        }
    }
    const WordOrder invalid = static_cast<WordOrder>(2);
    uint16_t words[3] = {0xA55A, 0xA55A, 0xA55A};
    uint32_t raw = 123;
    int32_t signedValue = 123;
    assert(!encodeUint32(1, invalid, words, 3));
    assert(!encodeInt32(-1, invalid, words, 3));
    assert(!decodeUint32(words, 3, invalid, raw));
    assert(!decodeInt32(words, 3, invalid, signedValue));
    for (std::size_t count = 0; count < 2; ++count) {
        assert(!encodeUint32(1, orders[0], words, count));
        assert(!encodeInt32(-1, orders[0], words, count));
        assert(!decodeUint32(words, count, orders[0], raw));
        assert(!decodeInt32(words, count, orders[0], signedValue));
    }
    assert(!encodeUint32(1, orders[0], nullptr, 2));
    assert(!encodeInt32(-1, orders[0], nullptr, 2));
    assert(!decodeUint32(nullptr, 2, orders[0], raw));
    assert(!decodeInt32(nullptr, 2, orders[0], signedValue));
    filled(words, uint16_t(0xA55A));
    assert(raw == 123 && signedValue == 123);
    // Aligned scalar storage; overlap must be rejected before any word read.
    assert(!decodeUint32(reinterpret_cast<const uint16_t*>(&raw), 2, orders[0], raw));
    assert(!decodeInt32(reinterpret_cast<const uint16_t*>(&signedValue), 2, orders[0], signedValue));
    assert(raw == 123 && signedValue == 123);
}

// Promoted pair windows (D10): the soft-limit pairs (wired bench 10) and the
// sixteen stored PT target pairs (wired bench 13 W0a) are ordinary production
// FC10 windows of exactly two words. Byte-exact frames, buffer bounds, checked
// acknowledgements, and refusal of halves, FC06 and spans over the reserved word.
void testPromotedPairWindows() {
    const uint16_t words[6] = {0x0001, 0x0002, 3, 4, 5, 6};
    // p75 worked example: 100000 pulses at 0x0060 is high 0x0001, low 0x86A0 at order 0.
    const uint8_t positive[] = {4, 0x10, 0, 0x37, 0, 2, 4, 0, 1, 0, 2, 0x70, 0x90};
    const uint8_t negative[] = {4, 0x10, 0, 0x39, 0, 2, 4, 0xFF, 0xFF, 0xFE, 0x0C, 0x61, 0x5C};
    const uint8_t segment[] = {1, 0x10, 0, 0x60, 0, 2, 4, 0, 1, 0x86, 0xA0, 0xC6, 0x5F};
    const uint8_t last[] = {4, 0x10, 0, 0xBA, 0, 2, 4, 0, 0, 0x13, 0x88, 0x64, 0x3E};
    assert(fixtureCrc(positive, sizeof(positive)) == 0 && fixtureCrc(negative, sizeof(negative)) == 0 &&
           fixtureCrc(segment, sizeof(segment)) == 0 && fixtureCrc(last, sizeof(last)) == 0);
    uint16_t target[2] = {};
    assert(encodeUint32(100000, WordOrder::HIGH_WORD_FIRST, target, 2) && target[0] == 0x0001 && target[1] == 0x86A0);
    uint8_t output[16];
    std::memset(output, 0xA5, sizeof(output));
    for (std::size_t capacity = 0; capacity < sizeof(segment); ++capacity) {
        assert(buildWriteMultipleRegisters(1, 0x0060, target, 2, output, capacity) == 0);
        filled(output, uint8_t(0xA5));
    }
    assert(buildWriteMultipleRegisters(1, 0x0060, target, 2, output, sizeof(output)) == sizeof(segment));
    assert(std::memcmp(output, segment, sizeof(segment)) == 0 && output[sizeof(segment)] == 0xA5);
    const uint16_t baseline[2] = {0, 5000};
    assert(buildWriteMultipleRegisters(4, 0x00BA, baseline, 2, output, sizeof(output)) == sizeof(last));
    assert(std::memcmp(output, last, sizeof(last)) == 0);
    const uint16_t minus500[2] = {0xFFFF, 0xFE0C};
    uint16_t encoded[2] = {};
    assert(encodeInt32(-500, WordOrder::HIGH_WORD_FIRST, encoded, 2) && encoded[0] == 0xFFFF && encoded[1] == 0xFE0C);
    assert(encodeInt32(-500, WordOrder::LOW_WORD_FIRST, encoded, 2) && encoded[0] == 0xFE0C && encoded[1] == 0xFFFF);
    assert(buildWriteMultipleRegisters(4, 0x0037, words, 2, output, sizeof(output)) == sizeof(positive));
    assert(std::memcmp(output, positive, sizeof(positive)) == 0);
    assert(buildWriteMultipleRegisters(4, 0x0039, minus500, 2, output, sizeof(output)) == sizeof(negative));
    assert(std::memcmp(output, negative, sizeof(negative)) == 0);
    // Halves, a pair plus speed and the record span stay refused.
    std::memset(output, 0xA5, sizeof(output));
    for (uint16_t n = 0; n < 16; ++n) {
        const uint16_t first = static_cast<uint16_t>(0x0060 + 6 * n);
        assert(validateWriteMultipleRegistersRequest(1, first, words, 2));
        assert(buildWriteMultipleRegisters(1, first, words, 1, output, sizeof(output)) == 0);
        assert(buildWriteMultipleRegisters(1, static_cast<uint16_t>(first + 1), words, 1, output, sizeof(output)) == 0);
        assert(buildWriteMultipleRegisters(1, static_cast<uint16_t>(first + 1), words, 2, output, sizeof(output)) == 0);
        assert(buildWriteMultipleRegisters(1, first, words, 3, output, sizeof(output)) == 0);
        assert(buildWriteMultipleRegisters(1, first, words, 6, output, sizeof(output)) == 0);
        filled(output, uint8_t(0xA5));
    }
    assert(!validateWriteMultipleRegistersRequest(0, 0x0060, words, 2));
    assert(!validateWriteMultipleRegistersRequest(1, 0x0060, nullptr, 2));
    // Checked acknowledgements through the production parser.
    uint8_t ack[] = {1, 0x10, 0, 0x60, 0, 2, 0, 0};
    seal(ack, sizeof(ack));
    FrameError error = FrameError::NONE;
    assert(parseWriteMultipleRegisters(ack, sizeof(ack), 1, 0x0060, 2, &error) && error == FrameError::NONE);
    assert(parseWriteMultipleRegisters(ack, sizeof(ack), 1, 0x0061, 1, &error).code == Err::UNSUPPORTED &&
           error == FrameError::ARGUMENT);
    uint8_t limitAck[] = {4, 0x10, 0, 0x37, 0, 2, 0, 0};
    seal(limitAck, sizeof(limitAck));
    assert(parseWriteMultipleRegisters(limitAck, sizeof(limitAck), 4, 0x0037, 2));
    for (unsigned changed = 0; changed < 8; ++changed) {
        uint8_t damaged[8];
        std::memcpy(damaged, ack, sizeof(damaged));
        damaged[changed] ^= 1;
        if (changed < 6) seal(damaged, sizeof(damaged));
        assert(!parseWriteMultipleRegisters(damaged, sizeof(damaged), 1, 0x0060, 2, &error));
        assert(error == (changed == 0 ? FrameError::ADDRESS : changed == 1 ? FrameError::FUNCTION :
                         changed < 6 ? FrameError::ECHO : FrameError::CRC));
    }
    uint8_t exception[] = {1, 0x90, 2, 0, 0};
    seal(exception, sizeof(exception));
    const Status rejected = parseWriteMultipleRegisters(exception, sizeof(exception), 1, 0x0060, 2, &error);
    assert(rejected.code == Err::EXCEPTION && rejected.detail == 2 && error == FrameError::EXCEPTION);
    // FC06 stays refused on either half of every promoted pair.
    for (uint16_t reg : {uint16_t(0x0037), uint16_t(0x0038), uint16_t(0x0039), uint16_t(0x003A), uint16_t(0x0060),
                         uint16_t(0x0061), uint16_t(0x00BA), uint16_t(0x00BB)})
        assert(validateWriteSingleRegisterRequest(4, reg, 1).code == Err::UNSUPPORTED);
}

// D8 experiment read of 0x003B/2 (function PDF physical page 73). The ordinary
// map still refuses both words; only the exact window builds; no write admits.
void testExperimentRead() {
    uint8_t frame[8] = {0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE};
    uint8_t expected[] = {4, 3, 0, 0x3B, 0, 2, 0, 0};
    seal(expected, sizeof(expected));
    assert(buildExperimentRead(4, 0x003B, 2, frame, sizeof(frame)) == 8);
    assert(std::memcmp(frame, expected, sizeof(expected)) == 0);
    assert(validateExperimentReadRequest(1, 0x003B, 2).isOk());
    for (uint16_t word : {uint16_t(0x003B), uint16_t(0x003C)}) {
        assert(!isReadRangeValid(word, 1));
        assert(validateReadRegistersRequest(1, word, 1).code == Err::UNSUPPORTED);
        assert(validateWriteSingleRegisterRequest(1, word, 200).code == Err::UNSUPPORTED);
    }
    assert(buildReadRegisters(1, 0x003B, 2, frame, sizeof(frame)) == 0);
    const uint16_t words[2] = {200, 50};
    assert(validateWriteMultipleRegistersRequest(1, 0x003B, words, 2).code == Err::UNSUPPORTED);
    // Exact window only: subsets, extensions, neighbours and broadcast refuse.
    const struct { uint8_t address; uint16_t start, count; } refused[] = {
        {1, 0x003B, 1}, {1, 0x003C, 1}, {1, 0x003A, 2}, {1, 0x003B, 3}, {1, 0x003C, 2},
        {1, 0x0000, 1}, {1, 0x0122, 2}, {0, 0x003B, 2}, {248, 0x003B, 2}};
    for (const auto& r : refused) {
        uint8_t untouched[8] = {0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE};
        assert(!validateExperimentReadRequest(r.address, r.start, r.count));
        assert(buildExperimentRead(r.address, r.start, r.count, untouched, sizeof(untouched)) == 0);
        filled(untouched, uint8_t(0xEE));
    }
    uint8_t small[7] = {0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE};
    assert(buildExperimentRead(1, 0x003B, 2, small, sizeof(small)) == 0 && buildExperimentRead(1, 0x003B, 2, nullptr, 8) == 0);
    filled(small, uint8_t(0xEE));
    // The reply uses the ordinary checked parser with the same count.
    uint8_t reply[] = {4, 3, 4, 0, 200, 0, 50, 0, 0};
    seal(reply, sizeof(reply));
    uint16_t out[2] = {0xA55A, 0xA55A}; std::size_t count = 9; FrameError error = FrameError::NONE;
    assert(parseRegisters(reply, sizeof(reply), 4, 2, out, 2, count, &error).isOk());
    assert(count == 2 && out[0] == 200 && out[1] == 50 && error == FrameError::NONE);
    out[0] = out[1] = 0xA55A;
    assert(parseRegisters(reply, sizeof(reply), 4, 1, out, 2, count, &error).code != Err::OK);
    assert(count == 0 && out[0] == 0xA55A && error == FrameError::LENGTH);
    uint8_t wrongAddress[sizeof(reply)]; std::memcpy(wrongAddress, reply, sizeof(reply)); wrongAddress[0] = 2;
    seal(wrongAddress, sizeof(wrongAddress));
    assert(!parseRegisters(wrongAddress, sizeof(wrongAddress), 4, 2, out, 2, count, &error) && error == FrameError::ADDRESS);
    // A device exception keeps its raw code and publishes no words.
    for (uint8_t code : {uint8_t(1), uint8_t(2), uint8_t(3), uint8_t(4)}) {
        uint8_t exception[] = {4, 0x83, code, 0, 0};
        seal(exception, sizeof(exception));
        out[0] = out[1] = 0xA55A; count = 9;
        const Status rejected = parseRegisters(exception, sizeof(exception), 4, 2, out, 2, count, &error);
        assert(rejected.code == Err::EXCEPTION && rejected.detail == code && error == FrameError::EXCEPTION);
        assert(count == 0 && out[0] == 0xA55A && out[1] == 0xA55A);
    }
}

// The three FC03 exception examples, function PDF physical page 11 (printed
// page 9). Literal manual bytes; TestCrc rebuilds each one independently.
void testExceptionReadExamples() {
    const struct { ExceptionRead read; uint8_t request[8]; uint8_t reply[5]; uint16_t start, count; } examples[] = {
        {ExceptionRead::EMPTY_ADDRESS, {1, 3, 0, 0x1C, 0, 1, 0x45, 0xCC}, {1, 0x83, 3, 0x01, 0x31}, 0x001C, 1},
        {ExceptionRead::READ_COUNT, {1, 3, 0, 0x20, 0, 0x20, 0x45, 0xD8}, {1, 0x83, 5, 0x81, 0x33}, 0x0020, 32},
        {ExceptionRead::WRITE_ONLY, {1, 3, 0, 0x27, 0, 1, 0x34, 0x01}, {1, 0x83, 6, 0xC1, 0x32}, 0x0027, 1}};
    for (const auto& e : examples) {
        assert(TestCrc::crc({e.request[0], e.request[1], e.request[2], e.request[3], e.request[4], e.request[5]}) ==
               std::vector<uint8_t>(e.request, e.request + 8));
        assert(TestCrc::crc({e.reply[0], e.reply[1], e.reply[2]}) == std::vector<uint8_t>(e.reply, e.reply + 5));
        const ExceptionReadWindow window = exceptionReadWindow(e.read);
        assert(window.start == e.start && window.count == e.count);
        assert(expectedExceptionReadLen(e.read) == 5u + 2u * e.count);
        uint8_t frame[8] = {0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE};
        assert(buildExceptionRead(1, e.read, frame, sizeof(frame)) == 8);
        assert(std::memcmp(frame, e.request, 8) == 0);
        // The ordinary FC03 policy still refuses every example.
        assert(!validateReadRegistersRequest(1, e.start, e.count));
        assert(buildReadRegisters(1, e.start, e.count, frame, sizeof(frame)) == 0);
        ExceptionReadReply reply; FrameError error = FrameError::CRC;
        assert(parseExceptionRead(e.reply, 5, 1, e.read, reply, &error).isOk() && error == FrameError::NONE);
        assert(reply.outcome == ExceptionReadOutcome::EXCEPTION && reply.code == static_cast<uint8_t>(e.read));
        assert(reply.documented && reply.byteCount == 0);
        // The same code answering a different example is kept but not documented.
        for (const auto& other : examples) {
            if (other.read == e.read) continue;
            ExceptionReadReply mismatch;
            assert(parseExceptionRead(e.reply, 5, 1, other.read, mismatch, &error).isOk());
            assert(mismatch.outcome == ExceptionReadOutcome::EXCEPTION && mismatch.code == e.reply[2] && !mismatch.documented);
        }
    }
    assert(expectedExceptionReadLen(ExceptionRead::READ_COUNT) == 69 && EXCEPTION_READ_MAX_REPLY_LEN == 69);
    // Other addresses, an undocumented code and normal replies.
    uint8_t frame[8] = {};
    assert(buildExceptionRead(247, ExceptionRead::WRITE_ONLY, frame, sizeof(frame)) == 8);
    assert(std::vector<uint8_t>(frame, frame + 8) == TestCrc::crc({247, 3, 0, 0x27, 0, 1}));
    const std::vector<uint8_t> undocumented = TestCrc::crc({9, 0x83, 0x0B});
    ExceptionReadReply reply;
    assert(parseExceptionRead(undocumented.data(), undocumented.size(), 9, ExceptionRead::EMPTY_ADDRESS, reply).isOk());
    assert(reply.outcome == ExceptionReadOutcome::EXCEPTION && reply.code == 0x0B && !reply.documented);
    const std::vector<uint8_t> oneWord = TestCrc::crc({1, 3, 2, 0x12, 0x34});
    assert(parseExceptionRead(oneWord.data(), oneWord.size(), 1, ExceptionRead::WRITE_ONLY, reply).isOk());
    assert(reply.outcome == ExceptionReadOutcome::NORMAL_REPLY && reply.byteCount == 2 && reply.code == 0 && !reply.documented);
    std::vector<uint8_t> words = {1, 3, 64};
    for (unsigned i = 0; i < 64; ++i) words.push_back(static_cast<uint8_t>(i));
    words = TestCrc::crc(words);
    assert(words.size() == 69);
    assert(parseExceptionRead(words.data(), words.size(), 1, ExceptionRead::READ_COUNT, reply).isOk());
    assert(reply.outcome == ExceptionReadOutcome::NORMAL_REPLY && reply.byteCount == 64);
    // Refused requests leave the output unchanged.
    for (uint8_t address : {uint8_t(0), uint8_t(248), uint8_t(255)}) {
        uint8_t untouched[8] = {0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE};
        assert(buildExceptionRead(address, ExceptionRead::EMPTY_ADDRESS, untouched, sizeof(untouched)) == 0);
        filled(untouched, uint8_t(0xEE));
    }
    for (uint8_t raw : {uint8_t(0), uint8_t(1), uint8_t(4), uint8_t(7), uint8_t(0xFF)}) {
        uint8_t untouched[8] = {0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE};
        const ExceptionRead unknown = static_cast<ExceptionRead>(raw);
        assert(buildExceptionRead(1, unknown, untouched, sizeof(untouched)) == 0);
        filled(untouched, uint8_t(0xEE));
        assert(exceptionReadWindow(unknown).count == 0 && expectedExceptionReadLen(unknown) == 0);
    }
    uint8_t small[7] = {0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE};
    assert(buildExceptionRead(1, ExceptionRead::EMPTY_ADDRESS, small, sizeof(small)) == 0);
    assert(buildExceptionRead(1, ExceptionRead::EMPTY_ADDRESS, nullptr, 8) == 0);
    filled(small, uint8_t(0xEE));
}

// Every other reply is an error with the output unchanged.
void testExceptionReadRejectsOtherReplies() {
    const std::vector<uint8_t> documented = TestCrc::crc({1, 0x83, 3});
    std::vector<uint8_t> badCrc = documented; badCrc[4] ^= 1;
    const std::vector<uint8_t> wrongFunction = TestCrc::crc({1, 0x86, 3});
    const std::vector<uint8_t> fc06 = TestCrc::crc({1, 6, 0, 0x1C, 0, 1});
    const std::vector<uint8_t> shortWords = TestCrc::crc({1, 3, 2, 0, 1});      // 7 bytes for 32 words
    const std::vector<uint8_t> wrongCount = TestCrc::crc({1, 3, 4, 0, 1});      // byte count 4 in 7 bytes
    const std::vector<uint8_t> longException = TestCrc::crc({1, 0x83, 3, 0});   // six bytes
    std::vector<uint8_t> manyWords = {1, 3, 64};                                 // 32-word reply
    manyWords.resize(67, 0);
    manyWords = TestCrc::crc(manyWords);
    const struct { const std::vector<uint8_t>* frame; std::size_t length; uint8_t address; ExceptionRead read;
                   Err code; FrameError error; } cases[] = {
        {&documented, 5, 2, ExceptionRead::EMPTY_ADDRESS, Err::FRAME_ERROR, FrameError::ADDRESS},
        {&wrongFunction, 5, 1, ExceptionRead::EMPTY_ADDRESS, Err::FRAME_ERROR, FrameError::FUNCTION},
        {&fc06, 8, 1, ExceptionRead::EMPTY_ADDRESS, Err::FRAME_ERROR, FrameError::LENGTH},
        {&fc06, 7, 1, ExceptionRead::EMPTY_ADDRESS, Err::FRAME_ERROR, FrameError::FUNCTION},
        {&badCrc, 5, 1, ExceptionRead::EMPTY_ADDRESS, Err::CRC_ERROR, FrameError::CRC},
        {&documented, 4, 1, ExceptionRead::EMPTY_ADDRESS, Err::FRAME_ERROR, FrameError::LENGTH},
        {&longException, 6, 1, ExceptionRead::EMPTY_ADDRESS, Err::FRAME_ERROR, FrameError::LENGTH},
        {&shortWords, 7, 1, ExceptionRead::READ_COUNT, Err::FRAME_ERROR, FrameError::LENGTH},
        {&wrongCount, 7, 1, ExceptionRead::WRITE_ONLY, Err::FRAME_ERROR, FrameError::BYTE_COUNT},
        {&manyWords, 69, 1, ExceptionRead::EMPTY_ADDRESS, Err::FRAME_ERROR, FrameError::LENGTH},
        {&documented, 5, 0, ExceptionRead::EMPTY_ADDRESS, Err::INVALID_CONFIG, FrameError::ARGUMENT},
        {&documented, 5, 248, ExceptionRead::EMPTY_ADDRESS, Err::INVALID_CONFIG, FrameError::ARGUMENT},
        {&documented, 5, 1, static_cast<ExceptionRead>(4), Err::INVALID_CONFIG, FrameError::ARGUMENT}};
    for (const auto& c : cases) {
        ExceptionReadReply reply; reply.outcome = ExceptionReadOutcome::NORMAL_REPLY; reply.code = 0xA5;
        reply.documented = true; reply.byteCount = 0x5A;
        FrameError error = FrameError::NONE;
        const Status status = parseExceptionRead(c.frame->data(), c.length, c.address, c.read, reply, &error);
        assert(status.code == c.code && error == c.error);
        assert(reply.outcome == ExceptionReadOutcome::NORMAL_REPLY && reply.code == 0xA5 && reply.documented && reply.byteCount == 0x5A);
    }
    ExceptionReadReply reply; FrameError error = FrameError::NONE;
    assert(parseExceptionRead(nullptr, 5, 1, ExceptionRead::EMPTY_ADDRESS, reply, &error).code == Err::INVALID_CONFIG);
    assert(error == FrameError::ARGUMENT && reply.outcome == ExceptionReadOutcome::NONE);
    // The output may not overlap the reply.
    uint8_t storage[16] = {};
    const std::vector<uint8_t> frame = TestCrc::crc({1, 0x83, 3});
    std::memcpy(storage, frame.data(), frame.size());
    ExceptionReadReply* inside = reinterpret_cast<ExceptionReadReply*>(storage);
    assert(parseExceptionRead(storage, 5, 1, ExceptionRead::EMPTY_ADDRESS, *inside, &error).code == Err::INVALID_CONFIG);
    assert(error == FrameError::OVERLAP && std::memcmp(storage, frame.data(), 5) == 0);
}

} // namespace

int main() {
    testExceptionReadExamples();
    testExceptionReadRejectsOtherReplies();
    testExperimentRead();
    testPromotedPairWindows();
    testCrcAndSizes();
    testSharedTestCrc();
    testRequestPolicy();
    testWritePolicyBoundaries();
    testBuilders();
    testReadResponses();
    testExceptionsAndPrecedence();
    testWriteResponses();
    testBulkWindows();
    testProbe();
    testWordConversion();
    return 0;
}
