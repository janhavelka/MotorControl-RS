// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Codec.h"
#include "../../rtu/Frame.h"

#include <limits>

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {
namespace {

constexpr uint8_t READ = 0x03;
constexpr uint8_t WRITE_SINGLE = 0x06;
constexpr uint8_t WRITE_MULTIPLE = 0x10;
constexpr uint16_t PAIR_WORDS = 2;
constexpr std::size_t SINGLE_REQUEST_LEN = 8;

struct Window { uint16_t start, count; };
struct WriteRule { uint16_t reg, low, high; };
#include "Access.inc"

bool unicast(uint8_t address) noexcept {
    return address >= 1 && address <= 247;
}

template<std::size_t N>
bool contains(const Window (&windows)[N], uint16_t start, uint16_t count) noexcept {
    const uint32_t end = static_cast<uint32_t>(start) + count;
    for (const Window& window : windows) {
        if (start < window.start) break;
        if (end <= static_cast<uint32_t>(window.start) + window.count) return true;
    }
    return false;
}

template<std::size_t N>
bool permits(const WriteRule (&rules)[N], uint16_t reg, uint16_t value) noexcept {
    for (const WriteRule& rule : rules) {
        if (rule.reg == reg && value >= rule.low && value <= rule.high) return true;
    }
    return false;
}

Status invalid(int32_t detail, const char* message) noexcept {
    return Status(Err::INVALID_CONFIG, detail, message);
}

Status invalidAddress(uint8_t address) noexcept {
    return invalid(address, "expected unicast address 1..247");
}

Status frameError(FrameError reason) noexcept {
    return Status(Err::FRAME_ERROR, static_cast<int32_t>(reason), "reply does not match request");
}

Status checkReply(const uint8_t* frame, std::size_t length, uint8_t address,
                  uint8_t function, std::size_t normalLength) noexcept {
    switch (Rtu::checkReply(frame, length, address, function, normalLength)) {
    case Rtu::ReplyError::NONE:       return Ok();
    case Rtu::ReplyError::ARGUMENT:   return invalid(0, "null reply");
    case Rtu::ReplyError::LENGTH:     return frameError(FrameError::LENGTH);
    case Rtu::ReplyError::ADDRESS:    return frameError(FrameError::ADDRESS);
    case Rtu::ReplyError::FUNCTION:   return frameError(FrameError::FUNCTION);
    case Rtu::ReplyError::BYTE_COUNT: return frameError(FrameError::BYTE_COUNT);
    case Rtu::ReplyError::CRC:        return Status(Err::CRC_ERROR, static_cast<int32_t>(FrameError::CRC),
                                                   "reply CRC mismatch");
    case Rtu::ReplyError::EXCEPTION:  return Status(Err::EXCEPTION, frame[2], "device exception (raw code)");
    }
    return frameError(FrameError::FUNCTION);
}

Status checkWriteReply(const uint8_t* frame, std::size_t length, uint8_t address,
                       uint8_t function, uint16_t reg, uint16_t echo) noexcept {
    const Status status = checkReply(frame, length, address, function, WRITE_RESPONSE_LEN);
    if (!status) return status;
    return Rtu::matchesEcho(frame, reg, echo) ? Ok() : frameError(FrameError::ECHO);
}

std::size_t writeFixed(uint8_t address, uint8_t function, uint16_t start, uint16_t value,
                       uint8_t* output, std::size_t capacity) noexcept {
    if (!output || capacity < SINGLE_REQUEST_LEN) return 0;
    Rtu::writeHeader(output, address, function, start, value);
    return Rtu::finishFrame(output, 6);
}

} // namespace

Status validateReadRegistersRequest(ReadRequest request) noexcept {
    if (!unicast(request.address)) return invalidAddress(request.address);
    if (expectedReadRegistersLen(request.count) == 0) return invalid(request.count, "read count must be 1..48");
    if (!contains(READ_RUNS, request.start, request.count))
        return Status(Err::UNSUPPORTED, request.start, "unreviewed FC03 window");
    return Ok();
}

Status validateWriteSingleRegisterRequest(SingleWriteRequest request) noexcept {
    if (!unicast(request.address)) return invalidAddress(request.address);
    switch (request.kind) {
    case SingleWrite::SETTING:
        if (contains(SETTING_RUNS, request.reg, 1)) return Ok();
        break;
    case SingleWrite::COMMISSIONING:
        if (permits(COMMISSIONING_RULES, request.reg, request.value)) return Ok();
        break;
    case SingleWrite::OUTPUT:
        if (permits(OUTPUT_RULES, request.reg, request.value)) return Ok();
        break;
    case SingleWrite::ACTION:
        if (permits(ACTION_RULES, request.reg, request.value)) return Ok();
        break;
    default:
        return invalid(static_cast<int32_t>(request.kind), "unknown FC06 write kind");
    }
    return Status(Err::UNSUPPORTED, request.reg, "unreviewed FC06 request for this write kind");
}

Status validateWriteMultipleRegistersRequest(MultipleWriteRequest request) noexcept {
    if (!unicast(request.address)) return invalidAddress(request.address);
    if (request.count == PAIR_WORDS) {
        for (const uint16_t start : WRITE_PAIRS) {
            if (request.start == start) return Ok();
        }
    }
    return Status(Err::UNSUPPORTED, request.start, "unreviewed FC10 pair");
}

std::size_t expectedReadRegistersLen(uint16_t count) noexcept {
    return count >= 1 && count <= MAX_READ_REGISTERS ? 5u + 2u * count : 0;
}

std::size_t expectedWriteMultipleRegistersLen(uint16_t count) noexcept {
    return count == PAIR_WORDS ? MAX_REQUEST_LEN : 0;
}

uint16_t calcCrc16(const uint8_t* bytes, std::size_t length) noexcept {
    return Rtu::crc16(bytes, length);
}

std::size_t buildReadRegisters(ReadRequest request, uint8_t* output, std::size_t capacity) noexcept {
    if (!validateReadRegistersRequest(request)) return 0;
    return writeFixed(request.address, READ, request.start, request.count, output, capacity);
}

std::size_t buildWriteSingleRegister(SingleWriteRequest request, uint8_t* output,
                                     std::size_t capacity) noexcept {
    if (!validateWriteSingleRegisterRequest(request)) return 0;
    return writeFixed(request.address, WRITE_SINGLE, request.reg, request.value, output, capacity);
}

std::size_t buildWriteMultipleRegisters(MultipleWriteRequest request, const uint16_t* words,
                                        uint8_t* output, std::size_t capacity) noexcept {
    if (!validateWriteMultipleRegistersRequest(request) || !words || !output ||
        capacity < MAX_REQUEST_LEN || Rtu::overlaps(words, PAIR_WORDS * sizeof(*words), output, MAX_REQUEST_LEN))
        return 0;
    Rtu::writeHeader(output, request.address, WRITE_MULTIPLE, request.start, request.count);
    output[6] = 4;
    Rtu::writeWord(output + 7, words[0]);
    Rtu::writeWord(output + 9, words[1]);
    return Rtu::finishFrame(output, MAX_REQUEST_LEN - 2);
}

Status validateReadResponseExpected(const uint8_t* frame, std::size_t length,
                                    ReadRequest request) noexcept {
    const Status status = validateReadRegistersRequest(request);
    if (!status) return status;
    return checkReply(frame, length, request.address, READ, expectedReadRegistersLen(request.count));
}

Status parseRegisters(const uint8_t* frame, std::size_t length, ReadRequest request,
                      uint16_t* output, std::size_t capacity, std::size_t& outCount) noexcept {
    // Bound the overlap checks even when the caller supplied impossible sizes.
    const std::size_t frameBytes = length < MAX_REPLY_LEN ? length : MAX_REPLY_LEN;
    const std::size_t outputWords = capacity < MAX_READ_REGISTERS ? capacity : MAX_READ_REGISTERS;
    if ((frame && Rtu::overlaps(frame, frameBytes, &outCount, sizeof(outCount))) ||
        (output && Rtu::overlaps(output, outputWords * sizeof(*output), &outCount, sizeof(outCount))))
        return invalid(0, "count aliases caller storage");

    outCount = 0;
    const Status requestStatus = validateReadRegistersRequest(request);
    if (!requestStatus) return requestStatus;
    if (!output || capacity < request.count) return invalid(request.count, "insufficient output word storage");
    if (frame && Rtu::overlaps(frame, frameBytes, output, request.count * sizeof(*output)))
        return invalid(0, "reply and output overlap");
    const Status status = checkReply(frame, length, request.address, READ, expectedReadRegistersLen(request.count));
    if (!status) return status;
    for (uint16_t i = 0; i < request.count; ++i) output[i] = Rtu::readWord(frame + 3 + 2 * i);
    outCount = request.count;
    return Ok();
}

Status parseWriteSingleRegister(const uint8_t* frame, std::size_t length,
                                SingleWriteRequest request) noexcept {
    const Status status = validateWriteSingleRegisterRequest(request);
    return status ? checkWriteReply(frame, length, request.address, WRITE_SINGLE, request.reg, request.value) : status;
}

Status parseWriteMultipleRegisters(const uint8_t* frame, std::size_t length,
                                   MultipleWriteRequest request) noexcept {
    const Status status = validateWriteMultipleRegistersRequest(request);
    return status ? checkWriteReply(frame, length, request.address, WRITE_MULTIPLE, request.start, request.count) : status;
}

Status encodeInt32(int32_t value, uint16_t* output, std::size_t capacity) noexcept {
    if (!output || capacity < PAIR_WORDS) return invalid(0, "two output words required");
    const uint32_t bits = static_cast<uint32_t>(value);
    output[0] = static_cast<uint16_t>(bits >> 16);
    output[1] = static_cast<uint16_t>(bits);
    return Ok();
}

Status decodeInt32(const uint16_t* words, std::size_t count, int32_t& output) noexcept {
    if (!words || count != PAIR_WORDS) return invalid(0, "exactly two input words required");
    if (Rtu::overlaps(words, PAIR_WORDS * sizeof(*words), &output, sizeof(output)))
        return invalid(0, "words and output overlap");
    const uint32_t bits = (static_cast<uint32_t>(words[0]) << 16) | words[1];
    output = bits <= static_cast<uint32_t>(std::numeric_limits<int32_t>::max())
        ? static_cast<int32_t>(bits)
        : -1 - static_cast<int32_t>(std::numeric_limits<uint32_t>::max() - bits);
    return Ok();
}

}} // namespace MotorControlRS::Lichuan_TL57_RS485
