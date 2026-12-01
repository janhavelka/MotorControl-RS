// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Codec.h"
#include "Access.h"
#include "../../rtu/Frame.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {
namespace {

constexpr uint8_t READ = 0x03;
constexpr uint8_t WRITE_SINGLE = 0x06;
constexpr uint8_t WRITE_MULTIPLE = 0x10;
constexpr std::size_t FIXED_LENGTH = 8;  // FC03/06 requests and normal write replies.

bool unicast(uint16_t address) noexcept {
    return address >= 1 && address <= 247;
}

Status invalidAddress(uint8_t address) noexcept {
    return Status(Err::INVALID_CONFIG, address, "expected unicast address 1..247");
}

Status report(FrameError reason, FrameError* error, Status status) noexcept {
    if (error) *error = reason;
    return status;
}

Status frameError(FrameError reason, FrameError* error) noexcept {
    return report(reason, error, Status(Err::FRAME_ERROR, static_cast<int32_t>(reason),
                                        "reply does not match request"));
}

Status checkReply(const uint8_t* frame, std::size_t length, uint8_t address, uint8_t function,
                  std::size_t normalLength, FrameError* error) noexcept {
    switch (Rtu::checkReply(frame, length, address, function, normalLength)) {
    case Rtu::ReplyError::NONE:       return report(FrameError::NONE, error, Ok());
    case Rtu::ReplyError::ARGUMENT:   return report(FrameError::ARGUMENT, error,
                                                   Status(Err::INVALID_CONFIG, 0, "null reply"));
    case Rtu::ReplyError::LENGTH:     return frameError(FrameError::LENGTH, error);
    case Rtu::ReplyError::ADDRESS:    return frameError(FrameError::ADDRESS, error);
    case Rtu::ReplyError::FUNCTION:   return frameError(FrameError::FUNCTION, error);
    case Rtu::ReplyError::BYTE_COUNT: return frameError(FrameError::BYTE_COUNT, error);
    case Rtu::ReplyError::CRC:        return report(FrameError::CRC, error,
                                                   Status(Err::CRC_ERROR, static_cast<int32_t>(FrameError::CRC),
                                                          "reply CRC mismatch"));
    case Rtu::ReplyError::EXCEPTION:  return report(FrameError::EXCEPTION, error,
                                                   Status(Err::EXCEPTION, frame[2], "device exception (raw code)"));
    }
    return frameError(FrameError::FUNCTION, error);
}

Status checkWriteReply(Status request, const uint8_t* frame, std::size_t length,
                       uint8_t address, uint8_t function, uint16_t reg, uint16_t echo,
                       FrameError* error) noexcept {
    if (!request) return report(FrameError::ARGUMENT, error, request);
    const Status status = checkReply(frame, length, address, function, FIXED_LENGTH, error);
    if (!status) return status;
    return Rtu::matchesEcho(frame, reg, echo) ? Ok() : frameError(FrameError::ECHO, error);
}

} // namespace

Status validateReadRegistersRequest(uint8_t address, uint16_t start, uint16_t count) noexcept {
    if (!unicast(address)) return invalidAddress(address);
    if (count == 0 || count > MAX_READ_REGISTERS)
        return Status(Err::INVALID_CONFIG, count, "read count outside host bounds");
    if (!Detail::canRead(start, count))
        return Status(Err::UNSUPPORTED, start, "unreviewed or partial FC03 window");
    return Ok();
}

Status validateWriteSingleRegisterRequest(uint8_t address, uint16_t reg, uint16_t value,
                                          SingleWrite kind) noexcept {
    if (!unicast(address)) return invalidAddress(address);
    switch (kind) {
    case SingleWrite::SETTING:
        if (Detail::canWriteSingle(reg)) return Ok();
        break;
    case SingleWrite::ACTION:
        if (Detail::canWriteAction(reg, value)) return Ok();
        break;
    case SingleWrite::COMMISSIONING:
        if (Detail::canWriteCommissioning(reg)) {
            if (unicast(value)) return Ok();
            return Status(Err::ILLEGAL_VALUE, value, "stored address must be in 1..247");
        }
        break;
    default:
        return Status(Err::INVALID_CONFIG, static_cast<int32_t>(kind), "unknown FC06 write kind");
    }
    return Status(Err::UNSUPPORTED, reg, "unreviewed FC06 request for this write kind");
}

Status validateWriteMultipleRegistersRequest(uint8_t address, uint16_t start,
                                             const uint16_t* words, uint16_t count) noexcept {
    if (!unicast(address)) return invalidAddress(address);
    if (!Detail::canWriteMultiple(start, count))
        return Status(Err::UNSUPPORTED, start, "unreviewed FC10 window");
    if (!words) return Status(Err::INVALID_CONFIG, 0, "null write words");
    const uint32_t end = static_cast<uint32_t>(start) + count;
    for (uint16_t low : Detail::PAIR_STARTS) {
        const uint32_t high = static_cast<uint32_t>(low) + 1;
        if (high >= start && high < end && words[high - start] > 0x7FFF)
            return Status(Err::ILLEGAL_VALUE, words[high - start], "negative position encoding unqualified");
    }
    return Ok();
}

std::size_t buildReadRegisters(uint8_t address, uint16_t start, uint16_t count,
                               uint8_t* output, std::size_t capacity) noexcept {
    if (!output || capacity < FIXED_LENGTH || !validateReadRegistersRequest(address, start, count)) return 0;
    Rtu::writeHeader(output, address, READ, start, count);
    return Rtu::finishFrame(output, 6);
}

std::size_t buildWriteSingleRegister(uint8_t address, uint16_t reg, uint16_t value, SingleWrite kind,
                                     uint8_t* output, std::size_t capacity) noexcept {
    if (!output || capacity < FIXED_LENGTH || !validateWriteSingleRegisterRequest(address, reg, value, kind)) return 0;
    Rtu::writeHeader(output, address, WRITE_SINGLE, reg, value);
    return Rtu::finishFrame(output, 6);
}

std::size_t buildWriteMultipleRegisters(uint8_t address, uint16_t start, const uint16_t* words,
                                        uint16_t count, uint8_t* output, std::size_t capacity) noexcept {
    if (!words || !output || count > MAX_WRITE_REGISTERS) return 0;
    const std::size_t dataLength = 2u * count;
    const std::size_t length = 9u + dataLength;
    if (capacity < length || Rtu::overlaps(words, dataLength, output, length)
            || !validateWriteMultipleRegistersRequest(address, start, words, count)) return 0;
    Rtu::writeHeader(output, address, WRITE_MULTIPLE, start, count);
    output[6] = static_cast<uint8_t>(dataLength);
    for (uint16_t i = 0; i < count; ++i) Rtu::writeWord(output + 7 + 2 * i, words[i]);
    return Rtu::finishFrame(output, length - 2);
}

Status validateReadResponseExpected(const uint8_t* frame, std::size_t length, uint8_t address,
                                    uint16_t start, uint16_t count, FrameError* error) noexcept {
    const Status request = validateReadRegistersRequest(address, start, count);
    if (!request) return report(FrameError::ARGUMENT, error, request);
    return checkReply(frame, length, address, READ, 5u + 2u * count, error);
}

Status parseRegisters(const uint8_t* frame, std::size_t length, uint8_t address,
                      uint16_t start, uint16_t count, uint16_t* output, std::size_t capacity,
                      std::size_t& outCount, FrameError* error) noexcept {
    outCount = 0;
    const Status status = validateReadResponseExpected(frame, length, address, start, count, error);
    if (!status) return status;
    if (!output) return report(FrameError::ARGUMENT, error, Status(Err::INVALID_CONFIG, 0, "null output words"));
    if (capacity < count) return report(FrameError::CAPACITY, error,
                                       Status(Err::INVALID_CONFIG, count, "insufficient output words"));
    if (Rtu::overlaps(frame, length, output, count * sizeof(*output)))
        return report(FrameError::OVERLAP, error, Status(Err::INVALID_CONFIG, 0, "reply and output overlap"));
    for (uint16_t i = 0; i < count; ++i) output[i] = Rtu::readWord(frame + 3 + 2 * i);
    outCount = count;
    return Ok();
}

Status parseWriteSingleRegister(const uint8_t* frame, std::size_t length, uint8_t address,
                                uint16_t reg, uint16_t value, SingleWrite kind, FrameError* error) noexcept {
    const Status request = validateWriteSingleRegisterRequest(address, reg, value, kind);
    return checkWriteReply(request, frame, length, address, WRITE_SINGLE, reg, value, error);
}

Status parseWriteMultipleRegisters(const uint8_t* frame, std::size_t length, uint8_t address,
                                   uint16_t start, const uint16_t* words, uint16_t count,
                                   FrameError* error) noexcept {
    const Status request = validateWriteMultipleRegistersRequest(address, start, words, count);
    return checkWriteReply(request, frame, length, address, WRITE_MULTIPLE, start, count, error);
}

bool isDocumentedRejection(uint8_t rawCode) noexcept {
    return rawCode == 0x02 || rawCode == 0x03 || rawCode == 0x04;
}

uint32_t joinPositionWords(uint16_t low, uint16_t high) noexcept {
    return (static_cast<uint32_t>(high) << 16) | low;
}

uint16_t calcCrc16(const uint8_t* data, std::size_t length) noexcept {
    return Rtu::crc16(data, length);
}

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
