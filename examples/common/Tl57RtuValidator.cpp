// SPDX-License-Identifier: MIT
#include "Tl57RtuValidator.h"
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Discovery.h>
#include <cstring>

namespace MotorControlRSExample { namespace Rtu {
namespace {
namespace Tl = MotorControlRS::Lichuan_TL57_RS485;
using MotorControlRS::Status;
using MotorControlRS::Err;

// Verify the exact copied request against the expected metadata. A validated FC10
// is rebuilt with the original high-first words before checking its echo.
bool checkBytes(const Expectation& expected, const uint8_t* bytes, std::size_t length,
                Tl::SingleWrite kind) noexcept {
    if (expected.profile != MotorControlRS::DriveProfile::LICHUAN_TL57 ||
        !bytes || length > Tl::MAX_REQUEST_LEN) return false;
    uint8_t built[Tl::MAX_REQUEST_LEN];
    std::size_t size = 0;
    switch (expected.function) {
    case 3:
        size = Tl::buildReadRegisters({expected.address, expected.first, expected.count}, built, sizeof(built));
        break;
    case 6:
        if (expected.count != 1) return false;
        size = Tl::buildWriteSingleRegister({expected.address, expected.first, expected.value, kind}, built, sizeof(built));
        break;
    case 0x10: {
        // TL57 admits FC10 only for complete signed pairs.
        if (expected.count != 2 || length != Tl::MAX_REQUEST_LEN) return false;
        const uint16_t words[2] = {static_cast<uint16_t>((uint16_t(bytes[7]) << 8) | bytes[8]),
                                   static_cast<uint16_t>((uint16_t(bytes[9]) << 8) | bytes[10])};
        size = Tl::buildWriteMultipleRegisters({expected.address, expected.first, 2}, words, built, sizeof(built));
        break;
    }
    default: return false;
    }
    return size && size == length && std::memcmp(built, bytes, size) == 0;
}

template<Tl::SingleWrite Kind>
bool checkRequest(const Expectation& expected, const Request& wire) noexcept {
    return checkBytes(expected, wire.bytes, wire.length, Kind) &&
           wire.replyLength == (expected.function == 3 ? Tl::expectedReadRegistersLen(expected.count) : Tl::WRITE_RESPONSE_LEN);
}

template<Tl::SingleWrite Kind>
Status checkReply(const Expectation& expected, const uint8_t* tx, std::size_t txLength,
                  const uint8_t* frame, std::size_t length, bool& rejectionKnown) noexcept {
    rejectionKnown = false;
    if (!checkBytes(expected, tx, txLength, Kind))
        return Status(Err::INVALID_CONFIG, 0, "invalid original TL57 request");
    Status status;
    switch (expected.function) {
    case 3: status = Tl::validateReadResponseExpected(frame, length, {expected.address, expected.first, expected.count}); break;
    case 6: status = Tl::parseWriteSingleRegister(frame, length, {expected.address, expected.first, expected.value, Kind}); break;
    case 0x10: status = Tl::parseWriteMultipleRegisters(frame, length, {expected.address, expected.first, expected.count}); break;
    default: return Status(Err::UNSUPPORTED, expected.function, "unknown TL57 function");
    }
    rejectionKnown = status.code == Err::EXCEPTION && Tl::isDocumentedRejection(static_cast<uint8_t>(status.detail));
    return status;
}
template<Tl::SingleWrite Kind>
Validator validator() noexcept {
    Validator result;
    result.checkRequest = checkRequest<Kind>;
    result.checkReplyWithRequest = checkReply<Kind>;
    return result;
}
}

Validator tl57Validator(Tl::SingleWrite kind) noexcept {
    switch (kind) {
    case Tl::SingleWrite::OUTPUT: return validator<Tl::SingleWrite::OUTPUT>();
    case Tl::SingleWrite::SETTING: return validator<Tl::SingleWrite::SETTING>();
    case Tl::SingleWrite::ACTION: return validator<Tl::SingleWrite::ACTION>();
    case Tl::SingleWrite::COMMISSIONING: return validator<Tl::SingleWrite::COMMISSIONING>();
    }
    return Validator();
}
}}
