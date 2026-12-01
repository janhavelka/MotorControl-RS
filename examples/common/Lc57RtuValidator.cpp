// SPDX-License-Identifier: MIT
#include "Lc57RtuValidator.h"
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Codec.h>
#include <cstring>

namespace MotorControlRSExample { namespace Rtu {
namespace {
namespace Lc = MotorControlRS::Lichuan_LC57BK_RS485;
using MotorControlRS::Status;
using MotorControlRS::Err;

// Verify the exact copied request against the expected metadata. A validated FC10
// also yields its original words, which its checked reply parser requires.
bool checkBytes(const Expectation& expected, const uint8_t* bytes, std::size_t length,
                Lc::SingleWrite kind, uint16_t (&words)[Lc::MAX_WRITE_REGISTERS]) noexcept {
    if (expected.profile != MotorControlRS::DriveProfile::LICHUAN_LC57BK ||
        !bytes || length > Lc::MAX_REQUEST_LEN) return false;
    uint8_t built[Lc::MAX_REQUEST_LEN];
    std::size_t size = 0;
    switch (expected.function) {
    case 3:
        size = Lc::buildReadRegisters(expected.address, expected.first, expected.count, built, sizeof(built));
        break;
    case 6:
        if (expected.count != 1) return false;
        size = Lc::buildWriteSingleRegister(expected.address, expected.first, expected.value, kind, built, sizeof(built));
        break;
    case 0x10:
        if (!expected.count || expected.count > Lc::MAX_WRITE_REGISTERS || length != 9u + 2u * expected.count)
            return false;
        for (std::size_t i = 0; i < expected.count; ++i) {
            words[i] = static_cast<uint16_t>((uint16_t(bytes[7 + 2*i]) << 8) | bytes[8 + 2*i]);
        }
        size = Lc::buildWriteMultipleRegisters(expected.address, expected.first, words, expected.count, built, sizeof(built));
        break;
    default: return false;
    }
    return size && size == length && std::memcmp(built, bytes, size) == 0;
}

template<Lc::SingleWrite Kind>
bool checkRequest(const Expectation& expected, const Request& wire) noexcept {
    uint16_t words[Lc::MAX_WRITE_REGISTERS];
    return checkBytes(expected, wire.bytes, wire.length, Kind, words) &&
           wire.replyLength == (expected.function == 3 ? 5u + 2u * expected.count : 8u);
}

template<Lc::SingleWrite Kind>
Status checkReply(const Expectation& expected, const uint8_t* tx, std::size_t txLength,
                  const uint8_t* frame, std::size_t length, bool& rejectionKnown) noexcept {
    rejectionKnown = false;
    uint16_t words[Lc::MAX_WRITE_REGISTERS];
    if (!checkBytes(expected, tx, txLength, Kind, words))
        return Status(Err::INVALID_CONFIG, 0, "invalid original LC57BK request");
    Status status;
    switch (expected.function) {
    case 3: status = Lc::validateReadResponseExpected(frame, length, expected.address, expected.first, expected.count); break;
    case 6: status = Lc::parseWriteSingleRegister(frame, length, expected.address, expected.first, expected.value, Kind); break;
    case 0x10: status = Lc::parseWriteMultipleRegisters(frame, length, expected.address, expected.first, words, expected.count); break;
    default: return Status(Err::UNSUPPORTED, expected.function, "unknown LC57BK function");
    }
    rejectionKnown = status.code == Err::EXCEPTION && Lc::isDocumentedRejection(static_cast<uint8_t>(status.detail));
    return status;
}
template<Lc::SingleWrite Kind>
Validator validator() noexcept {
    Validator result;
    result.checkRequest = checkRequest<Kind>;
    result.checkReplyWithRequest = checkReply<Kind>;
    return result;
}
}

Validator lc57Validator(Lc::SingleWrite kind) noexcept {
    switch (kind) {
    case Lc::SingleWrite::SETTING: return validator<Lc::SingleWrite::SETTING>();
    case Lc::SingleWrite::ACTION: return validator<Lc::SingleWrite::ACTION>();
    case Lc::SingleWrite::COMMISSIONING: return validator<Lc::SingleWrite::COMMISSIONING>();
    }
    return Validator();
}
}}
