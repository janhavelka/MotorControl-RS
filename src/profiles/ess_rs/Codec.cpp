// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/ess_rs/Codec.h"
#include "MotorControlRS/profiles/ess_rs/Registers.h"
#include "Access.h"
#include "../../rtu/Frame.h"

#include <limits>

namespace MotorControlRS { namespace ESS_RS {
namespace {

constexpr uint8_t READ = 0x03;
constexpr uint8_t WRITE_SINGLE = 0x06;
constexpr uint8_t WRITE_MULTIPLE = 0x10;

Status invalid(int32_t detail, const char* message) noexcept {
    return Status(Err::INVALID_CONFIG, detail, message);
}

Status unsupported(int32_t detail, const char* message) noexcept {
    return Status(Err::UNSUPPORTED, detail, message);
}

void clearError(FrameError* error) noexcept {
    if (error) *error = FrameError::NONE;
}

Status frameError(FrameError reason, FrameError* error) noexcept {
    if (error) *error = reason;
    const Err code = reason == FrameError::CRC ? Err::CRC_ERROR : Err::FRAME_ERROR;
    return Status(code, static_cast<int32_t>(reason), "reply does not match request");
}

Status argumentError(Status status, FrameError* error) noexcept {
    if (error) *error = FrameError::ARGUMENT;
    return status;
}

Status writeWindow(uint8_t address, uint16_t start, uint16_t count) noexcept {
    if (!isValidAddress(address)) return invalid(address, "expected unicast address 1..247");
    // Exact manual examples: physical pages 8, 16, 18, 20. No device-wide
    // maximum is inferred, and arbitrary subsets are not silently admitted.
    if (Detail::canWriteMultiple(start, count)) return Ok();
    return unsupported(start, "unreviewed FC10 register window");
}

Status checkReply(const uint8_t* frame, std::size_t length, uint8_t address,
                  uint8_t function, std::size_t normalLength, FrameError* error) noexcept {
    switch (Rtu::checkReply(frame, length, address, function, normalLength)) {
    case Rtu::ReplyError::NONE:       return Ok();
    case Rtu::ReplyError::ARGUMENT:   return argumentError(invalid(0, "null reply"), error);
    case Rtu::ReplyError::LENGTH:     return frameError(FrameError::LENGTH, error);
    case Rtu::ReplyError::ADDRESS:    return frameError(FrameError::ADDRESS, error);
    case Rtu::ReplyError::FUNCTION:   return frameError(FrameError::FUNCTION, error);
    case Rtu::ReplyError::BYTE_COUNT: return frameError(FrameError::BYTE_COUNT, error);
    case Rtu::ReplyError::CRC:        return frameError(FrameError::CRC, error);
    case Rtu::ReplyError::EXCEPTION:
        if (error) *error = FrameError::EXCEPTION;
        return Status(Err::EXCEPTION, frame[2], "device exception (raw code)");
    }
    return frameError(FrameError::FUNCTION, error);
}

Status checkEcho(const uint8_t* frame, uint16_t reg, uint16_t value,
                 FrameError* error) noexcept {
    if (!Rtu::matchesEcho(frame, reg, value)) {
        return frameError(FrameError::ECHO, error);
    }
    return Ok();
}

bool validOrder(WordOrder order) noexcept {
    return order == WordOrder::HIGH_WORD_FIRST || order == WordOrder::LOW_WORD_FIRST;
}

Status checkWords(const uint16_t* words, std::size_t count, WordOrder order) noexcept {
    if (!validOrder(order)) return invalid(static_cast<int32_t>(order), "invalid word order");
    if (!words || count < 2) return invalid(0, "two words required");
    return Ok();
}

uint32_t joinWords(const uint16_t* words, WordOrder order) noexcept {
    const unsigned high = order == WordOrder::HIGH_WORD_FIRST ? 0 : 1;
    return (static_cast<uint32_t>(words[high]) << 16) | words[1 - high];
}

} // namespace

bool isValidAddress(uint8_t address) noexcept {
    return address >= 1 && address <= 247;
}

bool isReadRangeValid(uint16_t start, uint16_t count) noexcept {
    if (count == 0 || count > MAX_READ_REGISTERS ||
        static_cast<uint32_t>(start) + count > 0x10000u) return false;
    for (uint16_t offset = 0; offset < count; ++offset) {
        if (!Detail::canRead(static_cast<uint16_t>(start + offset))) return false;
    }
    return true;
}

Status validateReadRegistersRequest(uint8_t address, uint16_t start, uint16_t count) noexcept {
    if (!isValidAddress(address)) return invalid(address, "expected unicast address 1..247");
    if (count == 0 || count > MAX_READ_REGISTERS) return invalid(count, "read count must be 1..16");
    if (!isReadRangeValid(start, count)) return unsupported(start, "unreviewed or unreadable register window");
    return Ok();
}

Status validateWriteSingleRegisterRequest(uint8_t address, uint16_t reg, uint16_t value) noexcept {
    (void)value; // Raw bits; typed register-value and workflow checks are a separate layer.
    if (!isValidAddress(address)) return invalid(address, "expected unicast address 1..247");
    if (!Detail::canWriteSingle(reg)) return unsupported(reg, "not a reviewed single-word write");
    return Ok();
}

Status validateWriteMultipleRegistersRequest(uint8_t address, uint16_t start,
                                             const uint16_t* words, uint16_t count) noexcept {
    const Status status = writeWindow(address, start, count);
    if (!status) return status;
    if (!words) return invalid(0, "null write words");
    return Ok();
}

std::size_t expectedReadRegistersLen(uint16_t count) noexcept {
    return count >= 1 && count <= MAX_READ_REGISTERS ? 5u + 2u * count : 0;
}

std::size_t expectedWriteSingleRegisterLen() noexcept { return 8; }

std::size_t expectedWriteMultipleRegistersLen(uint16_t count) noexcept {
    return Detail::hasWriteMultipleCount(count) ? 9u + 2u * count : 0;
}

uint16_t calcCrc16(const uint8_t* data, std::size_t length) noexcept {
    return Rtu::crc16(data, length);
}

std::size_t buildReadRegisters(uint8_t address, uint16_t start, uint16_t count,
                               uint8_t* output, std::size_t capacity) noexcept {
    if (!validateReadRegistersRequest(address, start, count) || !output || capacity < READ_REQUEST_LEN) return 0;
    Rtu::writeHeader(output, address, READ, start, count);
    return Rtu::finishFrame(output, 6);
}

Status validateExperimentReadRequest(uint8_t address, uint16_t start, uint16_t count) noexcept {
    if (!isValidAddress(address)) return invalid(address, "expected unicast address 1..247");
    if (!Detail::isExperimentRead(start, count)) return unsupported(start, "not a D8 experiment read window");
    return Ok();
}

std::size_t buildExperimentRead(uint8_t address, uint16_t start, uint16_t count,
                                uint8_t* output, std::size_t capacity) noexcept {
    if (!validateExperimentReadRequest(address, start, count) || !output || capacity < READ_REQUEST_LEN) return 0;
    Rtu::writeHeader(output, address, READ, start, count);
    return Rtu::finishFrame(output, 6);
}

std::size_t buildWriteSingleRegister(uint8_t address, uint16_t reg, uint16_t value,
                                    uint8_t* output, std::size_t capacity) noexcept {
    if (!validateWriteSingleRegisterRequest(address, reg, value) || !output || capacity < 8) return 0;
    Rtu::writeHeader(output, address, WRITE_SINGLE, reg, value);
    return Rtu::finishFrame(output, 6);
}

std::size_t buildWriteMultipleRegisters(uint8_t address, uint16_t start,
                                       const uint16_t* words, uint16_t count,
                                       uint8_t* output, std::size_t capacity) noexcept {
    if (!validateWriteMultipleRegistersRequest(address, start, words, count)) return 0;
    const std::size_t length = expectedWriteMultipleRegistersLen(count);
    if (!output || capacity < length || Rtu::overlaps(words, count * sizeof(*words), output, length)) return 0;
    Rtu::writeHeader(output, address, WRITE_MULTIPLE, start, count);
    output[6] = static_cast<uint8_t>(count * 2);
    for (uint16_t i = 0; i < count; ++i) Rtu::writeWord(output + 7 + 2 * i, words[i]);
    return Rtu::finishFrame(output, length - 2);
}

Status validateReadResponseExpected(const uint8_t* frame, std::size_t length,
                                    uint8_t address, uint16_t expectedCount,
                                    FrameError* error) noexcept {
    clearError(error);
    if (!isValidAddress(address)) return argumentError(invalid(address, "expected unicast address 1..247"), error);
    const std::size_t normalLength = expectedReadRegistersLen(expectedCount);
    if (normalLength == 0) return argumentError(invalid(expectedCount, "read count must be 1..16"), error);
    return checkReply(frame, length, address, READ, normalLength, error);
}

Status parseRegisters(const uint8_t* frame, std::size_t length, uint8_t address,
                      uint16_t expectedCount, uint16_t* output, std::size_t capacity,
                      std::size_t& outCount, FrameError* error) noexcept {
    outCount = 0;
    const Status status = validateReadResponseExpected(frame, length, address, expectedCount, error);
    if (!status) return status;
    if (!output) return argumentError(invalid(0, "null output words"), error);
    if (capacity < expectedCount) {
        if (error) *error = FrameError::CAPACITY;
        return invalid(expectedCount, "output word capacity too small");
    }
    if (Rtu::overlaps(frame, length, output, expectedCount * sizeof(*output))) {
        if (error) *error = FrameError::OVERLAP;
        return invalid(0, "reply and output overlap");
    }
    // Validation and overlap checks are complete; decoding cannot fail.
    for (uint16_t i = 0; i < expectedCount; ++i) output[i] = Rtu::readWord(frame + 3 + 2 * i);
    outCount = expectedCount;
    return Ok();
}

Status parseRegister(const uint8_t* frame, std::size_t length, uint8_t address,
                     uint16_t& output, FrameError* error) noexcept {
    std::size_t count = 0;
    return parseRegisters(frame, length, address, 1, &output, 1, count, error);
}

Status parseWriteSingleRegister(const uint8_t* frame, std::size_t length,
                               uint8_t address, uint16_t reg, uint16_t value,
                               FrameError* error) noexcept {
    clearError(error);
    Status status = validateWriteSingleRegisterRequest(address, reg, value);
    if (!status) return argumentError(status, error);
    status = checkReply(frame, length, address, WRITE_SINGLE, WRITE_RESPONSE_LEN, error);
    return status ? checkEcho(frame, reg, value, error) : status;
}

Status parseWriteMultipleRegisters(const uint8_t* frame, std::size_t length,
                                  uint8_t address, uint16_t start, uint16_t count,
                                  FrameError* error) noexcept {
    clearError(error);
    Status status = writeWindow(address, start, count);
    if (!status) return argumentError(status, error);
    status = checkReply(frame, length, address, WRITE_MULTIPLE, WRITE_RESPONSE_LEN, error);
    return status ? checkEcho(frame, start, count, error) : status;
}

std::size_t buildProbe(uint8_t address, uint8_t* output, std::size_t capacity) noexcept {
    return buildReadRegisters(address, Registers::DRIVER_MODEL, 1, output, capacity);
}

Status parseProbe(const uint8_t* frame, std::size_t length, uint8_t address,
                  uint16_t& model, FrameError* error) noexcept {
    return parseRegister(frame, length, address, model, error);
}

ExceptionReadWindow exceptionReadWindow(ExceptionRead read) noexcept {
    // Function PDF physical page 11: 01 03 00 1C 00 01, 01 03 00 20 00 20 and
    // 01 03 00 27 00 01. These bypass the access tables on purpose.
    ExceptionReadWindow window;
    switch (read) {
    case ExceptionRead::EMPTY_ADDRESS: window.start = 0x001C; window.count = 1; break;
    case ExceptionRead::READ_COUNT:    window.start = 0x0020; window.count = 32; break;
    case ExceptionRead::WRITE_ONLY:    window.start = 0x0027; window.count = 1; break;
    }
    return window;
}

std::size_t expectedExceptionReadLen(ExceptionRead read) noexcept {
    const ExceptionReadWindow window = exceptionReadWindow(read);
    return window.count == 0 ? 0 : 5 + 2 * static_cast<std::size_t>(window.count);
}

std::size_t buildExceptionRead(uint8_t address, ExceptionRead read,
                               uint8_t* output, std::size_t capacity) noexcept {
    const ExceptionReadWindow window = exceptionReadWindow(read);
    if (!isValidAddress(address) || window.count == 0 || !output || capacity < READ_REQUEST_LEN) return 0;
    Rtu::writeHeader(output, address, READ, window.start, window.count);
    return Rtu::finishFrame(output, 6);
}

Status parseExceptionRead(const uint8_t* frame, std::size_t length, uint8_t address,
                          ExceptionRead read, ExceptionReadReply& output,
                          FrameError* error) noexcept {
    clearError(error);
    if (!isValidAddress(address)) return argumentError(invalid(address, "expected unicast address 1..247"), error);
    const std::size_t normalLength = expectedExceptionReadLen(read);
    if (normalLength == 0) return argumentError(invalid(static_cast<int32_t>(read), "unknown exception example"), error);
    const Status status = checkReply(frame, length, address, READ, normalLength, error);
    if (!status && status.code != Err::EXCEPTION) return status;
    if (Rtu::overlaps(frame, length, &output, sizeof(output))) {
        if (error) *error = FrameError::OVERLAP;
        return invalid(0, "reply and output overlap");
    }
    clearError(error);
    ExceptionReadReply reply;
    if (status.code == Err::EXCEPTION) {
        reply.outcome = ExceptionReadOutcome::EXCEPTION;
        reply.code = frame[2];
        reply.documented = reply.code == static_cast<uint8_t>(read);
    } else {
        reply.outcome = ExceptionReadOutcome::NORMAL_REPLY;
        reply.byteCount = frame[2];
    }
    output = reply;
    return Ok();
}

Status encodeUint32(uint32_t value, WordOrder order, uint16_t* output, std::size_t capacity) noexcept {
    const Status status = checkWords(output, capacity, order);
    if (!status) return status;
    const unsigned high = order == WordOrder::HIGH_WORD_FIRST ? 0 : 1;
    output[high] = static_cast<uint16_t>(value >> 16);
    output[1 - high] = static_cast<uint16_t>(value);
    return Ok();
}

Status decodeUint32(const uint16_t* words, std::size_t count, WordOrder order, uint32_t& output) noexcept {
    const Status status = checkWords(words, count, order);
    if (!status) return status;
    if (Rtu::overlaps(words, 2 * sizeof(*words), &output, sizeof(output))) return invalid(0, "words and output overlap");
    output = joinWords(words, order);
    return Ok();
}

Status encodeInt32(int32_t value, WordOrder order, uint16_t* output, std::size_t capacity) noexcept {
    return encodeUint32(static_cast<uint32_t>(value), order, output, capacity);
}

Status decodeInt32(const uint16_t* words, std::size_t count, WordOrder order, int32_t& output) noexcept {
    const Status status = checkWords(words, count, order);
    if (!status) return status;
    if (Rtu::overlaps(words, 2 * sizeof(*words), &output, sizeof(output))) return invalid(0, "words and output overlap");
    const uint32_t bits = joinWords(words, order);
    // Avoid an implementation-defined unsigned-to-signed conversion above INT32_MAX.
    output = bits <= static_cast<uint32_t>(std::numeric_limits<int32_t>::max())
        ? static_cast<int32_t>(bits)
        : -1 - static_cast<int32_t>(std::numeric_limits<uint32_t>::max() - bits);
    return Ok();
}

}} // namespace MotorControlRS::ESS_RS
