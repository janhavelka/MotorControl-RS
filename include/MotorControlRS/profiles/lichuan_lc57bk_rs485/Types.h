/**
 * @file Types.h
 * @brief Wire-level result and request types for Lichuan LC57BK-R/RC.
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cstddef>
#include <stdint.h>

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

/** @brief Initial host limits from the reviewed sparse register windows. */
constexpr uint16_t MAX_READ_REGISTERS = 18;
constexpr uint16_t MAX_WRITE_REGISTERS = 7;
constexpr std::size_t MAX_REQUEST_LEN = 9u + 2u * MAX_WRITE_REGISTERS;
constexpr std::size_t MAX_RESPONSE_LEN = 5u + 2u * MAX_READ_REGISTERS;

/** @brief Select the register and value policy for an explicit FC06 request. */
enum class SingleWrite : uint8_t {
    SETTING,        ///< Ordinary unpaired configuration word.
    ACTION,         ///< Reviewed control, reset, save or restore command.
    COMMISSIONING   ///< Stored address change; new unicast value 1..247.
};

/** @brief Checked-parser diagnostic. A valid exception retains its raw code in Status::detail. */
enum class FrameError : uint8_t {
    NONE, ARGUMENT, LENGTH, ADDRESS, FUNCTION, BYTE_COUNT, CRC, ECHO, CAPACITY, OVERLAP, EXCEPTION
};

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
