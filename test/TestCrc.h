// SPDX-License-Identifier: MIT
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

// Independent bit-wise CRC-16/Modbus for test frames: initial value 0xFFFF,
// reflected polynomial 0xA001, low byte first on the wire. Tests build
// expected frames and scripted replies with it instead of a production
// calcCrc16, so a wrong production CRC cannot also produce the expectation.
// codec_test.cpp and lc57_codec_test.cpp keep their own golden CRC checks.
namespace TestCrc {
inline uint16_t modbus(const uint8_t* bytes, std::size_t length) {
    uint16_t value = 0xFFFF;
    for (std::size_t i = 0; i < length; ++i) {
        value ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            value = static_cast<uint16_t>((value & 1) ? (value >> 1) ^ 0xA001 : value >> 1);
    }
    return value;
}
inline void appendCrc(std::vector<uint8_t>& bytes) {
    const uint16_t value = modbus(bytes.data(), bytes.size());
    bytes.reserve(bytes.size() + 2); // Avoids a GCC -Warray-bounds false positive.
    bytes.push_back(static_cast<uint8_t>(value));
    bytes.push_back(static_cast<uint8_t>(value >> 8));
}
// Returns the bytes followed by their CRC.
inline std::vector<uint8_t> crc(std::vector<uint8_t> bytes) {
    appendCrc(bytes);
    return bytes;
}
} // namespace TestCrc
