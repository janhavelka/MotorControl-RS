// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <stdint.h>

// Private RTU mechanics only. Device addresses, functions, limits and register
// policies belong to the profile. No buffers, clocks or transport are owned here.
namespace MotorControlRS { namespace Rtu {

constexpr std::size_t MAX_FRAME_LEN = 256;

inline uint16_t readWord(const uint8_t* bytes) noexcept {
    return static_cast<uint16_t>((static_cast<uint16_t>(bytes[0]) << 8) | bytes[1]);
}

inline void writeWord(uint8_t* bytes, uint16_t value) noexcept {
    bytes[0] = static_cast<uint8_t>(value >> 8);
    bytes[1] = static_cast<uint8_t>(value);
}

inline uint16_t crc16(const uint8_t* bytes, std::size_t length) noexcept {
    if (length > MAX_FRAME_LEN || (!bytes && length != 0)) return 0;
    uint16_t crc = 0xFFFF;
    for (std::size_t i = 0; i < length; ++i) {
        crc ^= bytes[i];
        for (uint8_t bit = 0; bit < 8; ++bit) {
            crc = static_cast<uint16_t>((crc >> 1) ^ ((crc & 1) ? 0xA001 : 0));
        }
    }
    return crc;
}

// Caller has already checked length is within its protocol's complete-frame bounds.
inline bool validCrc(const uint8_t* bytes, std::size_t length) noexcept {
    const uint16_t expected = static_cast<uint16_t>(bytes[length - 2]) |
        static_cast<uint16_t>(static_cast<uint16_t>(bytes[length - 1]) << 8);
    return crc16(bytes, length - 2) == expected;
}

enum class ReplyError : uint8_t { NONE, ARGUMENT, LENGTH, ADDRESS, FUNCTION, BYTE_COUNT, CRC, EXCEPTION };

// The profile validates the request and supplies its expected normal reply length.
// An exception code is readable at byte 2 only after EXCEPTION is returned.
inline ReplyError checkReply(const uint8_t* frame, std::size_t length, uint8_t address,
                             uint8_t function, std::size_t normalLength) noexcept {
    if (!frame) return ReplyError::ARGUMENT;
    if (length < 5 || length > normalLength || length > MAX_FRAME_LEN) return ReplyError::LENGTH;
    if (frame[0] != address) return ReplyError::ADDRESS;
    const bool exception = frame[1] == static_cast<uint8_t>(function | 0x80);
    if (!exception && frame[1] != function) return ReplyError::FUNCTION;
    if (length != (exception ? 5 : normalLength)) return ReplyError::LENGTH;
    if (!exception && function == 0x03 && frame[2] != normalLength - 5) return ReplyError::BYTE_COUNT;
    if (!validCrc(frame, length)) return ReplyError::CRC;
    return exception ? ReplyError::EXCEPTION : ReplyError::NONE;
}

// Both supported write replies echo two big-endian words after the function.
inline bool matchesEcho(const uint8_t* frame, uint16_t start, uint16_t valueOrCount) noexcept {
    return readWord(frame + 2) == start && readWord(frame + 4) == valueOrCount;
}

inline std::size_t finishFrame(uint8_t* bytes, std::size_t payloadLength) noexcept {
    const uint16_t crc = crc16(bytes, payloadLength);
    bytes[payloadLength] = static_cast<uint8_t>(crc);
    bytes[payloadLength + 1] = static_cast<uint8_t>(crc >> 8);
    return payloadLength + 2;
}

inline void writeHeader(uint8_t* bytes, uint8_t address, uint8_t function,
                        uint16_t start, uint16_t value) noexcept {
    bytes[0] = address;
    bytes[1] = function;
    writeWord(bytes + 2, start);
    writeWord(bytes + 4, value);
}

// Compare byte ranges without relational comparison of unrelated pointers or
// end-address arithmetic that could overflow. Sizes are bounded by callers.
inline bool overlaps(const void* left, std::size_t leftSize,
                     const void* right, std::size_t rightSize) noexcept {
    if (leftSize == 0 || rightSize == 0) return false;
    const uintptr_t a = reinterpret_cast<uintptr_t>(left);
    const uintptr_t b = reinterpret_cast<uintptr_t>(right);
    return a <= b ? b - a < leftSize : a - b < rightSize;
}

}} // namespace MotorControlRS::Rtu
