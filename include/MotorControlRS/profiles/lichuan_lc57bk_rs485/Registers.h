/**
 * @file Registers.h
 * @brief Register words transcribed from the LC57BK-R / RC user manual.
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cstddef>
#include <stdint.h>

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

/** One 16-bit word from the parameter table. Source labels and ranges are
 * descriptive. The checked codec applies its own reviewed request policy.
 */
struct RegisterDescriptor {
    uint16_t address;               ///< Explicit wire address from the table.
    const char* parameter;          ///< Printed PA label, including conflicting labels.
    const char* name;               ///< English description of the source field.
    const char* range;              ///< Printed native range, including unspecified ranges.
    bool documentedWritable;        ///< The parameter table marks this word RW.
    uint8_t firstPage, lastPage;    ///< Physical PDF pages of this row.
};

/** Number of transcribed parameter words, excluding address gaps. */
std::size_t registerCount() noexcept;
/** Descriptor at a zero-based index in wire-address order, or nullptr if out of range. */
const RegisterDescriptor* registerAt(std::size_t index) noexcept;
/** Descriptor for this exact wire address, or nullptr for an undocumented word. */
const RegisterDescriptor* findRegister(uint16_t address) noexcept;

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
