/**
 * @file Codec.h
 * @brief Bounded TL57-R RS485 request builders and checked replies.
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "MotorControlRS/Status.h"
#include <cstddef>

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {

constexpr uint16_t MAX_READ_REGISTERS = 48;
constexpr std::size_t MAX_REPLY_LEN = 101;
constexpr std::size_t MAX_REQUEST_LEN = 13;
constexpr std::size_t READ_REQUEST_LEN = 8;
constexpr std::size_t WRITE_RESPONSE_LEN = 8;

/** @brief Reply mismatch detail for FRAME_ERROR or CRC_ERROR. */
enum class FrameError : uint8_t { LENGTH, ADDRESS, FUNCTION, BYTE_COUNT, CRC, ECHO };

/** @brief Select the explicit native purpose of an FC06 write. */
enum class SingleWrite : uint8_t { SETTING, COMMISSIONING, OUTPUT, ACTION };

/** @brief TL57-specific metadata from the original FC03 request. */
struct ReadRequest {
    uint8_t address;
    uint16_t start;
    uint16_t count;
};

/** @brief TL57-specific metadata from the original FC06 request. */
struct SingleWriteRequest {
    uint8_t address;
    uint16_t reg;
    uint16_t value;
    SingleWrite kind;
};

/** @brief TL57-specific metadata from the original FC10 request. */
struct MultipleWriteRequest {
    uint8_t address;
    uint16_t start;
    uint16_t count;
};

/** @brief Check unicast and a contiguous reviewed window. Raw half-pair reads are permitted. */
Status validateReadRegistersRequest(ReadRequest request) noexcept;
/** @brief Check the explicit FC06 class and any special command domain. Settings carry raw bits. */
Status validateWriteSingleRegisterRequest(SingleWriteRequest request) noexcept;
/** @brief Check an exact two-word writable pair. Words are supplied high first to the builder. */
Status validateWriteMultipleRegistersRequest(MultipleWriteRequest request) noexcept;

/** @brief Return the normal FC03 reply length in bytes, or zero for an inadmissible count. */
std::size_t expectedReadRegistersLen(uint16_t count) noexcept;
/** @brief Return the FC10 request length in bytes, or zero for an inadmissible count. */
std::size_t expectedWriteMultipleRegistersLen(uint16_t count) noexcept;
/** @brief Calculate RTU CRC. Returns zero for null nonempty input or length above 256. */
uint16_t calcCrc16(const uint8_t* bytes, std::size_t length) noexcept;

/** @name Request builders
 * Return the byte length or zero on error. Output stays unchanged on error.
 * The two FC10 source words must be disjoint from the request bytes.
 * @{
 */
std::size_t buildReadRegisters(ReadRequest request, uint8_t* output, std::size_t capacity) noexcept;
std::size_t buildWriteSingleRegister(SingleWriteRequest request, uint8_t* output,
                                     std::size_t capacity) noexcept;
std::size_t buildWriteMultipleRegisters(MultipleWriteRequest request, const uint16_t* words,
                                        uint8_t* output, std::size_t capacity) noexcept;
/** @} */

/** @name Checked replies
 * Supply the original TL57 request and complete frame, including CRC.
 * The bus owner establishes origin and correlates replies. FC03 has no
 * register echo. A valid exception preserves its raw byte in Status.detail.
 * A matching write echo establishes wire evidence only.
 * @{
 */
Status validateReadResponseExpected(const uint8_t* frame, std::size_t length,
                                    ReadRequest request) noexcept;
/** @brief Publish raw words only after validation. Capacity and count are in words.
 * On failure the output is unchanged and outCount resets to zero. If outCount
 * aliases the frame or output storage within the codec bounds, both stay untouched.
 */
Status parseRegisters(const uint8_t* frame, std::size_t length, ReadRequest request,
                      uint16_t* output, std::size_t capacity, std::size_t& outCount) noexcept;
Status parseWriteSingleRegister(const uint8_t* frame, std::size_t length,
                                SingleWriteRequest request) noexcept;
Status parseWriteMultipleRegisters(const uint8_t* frame, std::size_t length,
                                   MultipleWriteRequest request) noexcept;
/** @} */

/** @brief Encode a signed value to two high-first words. Output stays unchanged on error. */
Status encodeInt32(int32_t value, uint16_t* output, std::size_t capacity) noexcept;
/** @brief Decode exactly two high-first words. The caller establishes field identity and units. */
Status decodeInt32(const uint16_t* words, std::size_t count, int32_t& output) noexcept;

}} // namespace MotorControlRS::Lichuan_TL57_RS485
