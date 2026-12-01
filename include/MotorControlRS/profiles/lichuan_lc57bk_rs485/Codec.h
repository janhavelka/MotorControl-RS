/**
 * @file Codec.h
 * @brief Stateless, bounded LC57BK-R/RC RS485 request builders and checked replies.
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "MotorControlRS/Status.h"
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Types.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

/** @brief Check unicast 1..247 and a pair-complete subrange of one reviewed FC03 window. */
Status validateReadRegistersRequest(uint8_t address, uint16_t start, uint16_t count) noexcept;
/** @brief Check FC06 register, explicit kind and any command or commissioning value.
 * The ordinary setting path accepts raw words. Typed limits and machine state belong to the caller.
 */
Status validateWriteSingleRegisterRequest(uint8_t address, uint16_t reg, uint16_t value,
                                         SingleWrite kind) noexcept;
/** @brief Check an exact FC10 window and the original count words in register-address order.
 * Position pairs are low word first, and native target high words are limited to 0..0x7FFF.
 * Other fields retain raw bits. The caller supplies complete, readable word storage.
 */
Status validateWriteMultipleRegistersRequest(uint8_t address, uint16_t start, const uint16_t* words,
                                            uint16_t count) noexcept;

/** @name Request builders
 * Build into caller storage, with capacity in bytes. Return the length on success or zero
 * with the output unchanged on error. FC10 input words and written bytes must be disjoint.
 * These functions perform no I/O. Transmission, action admission and retries belong to the owner.
 * @{
 */
std::size_t buildReadRegisters(uint8_t address, uint16_t start, uint16_t count,
                               uint8_t* output, std::size_t capacity) noexcept;
std::size_t buildWriteSingleRegister(uint8_t address, uint16_t reg, uint16_t value, SingleWrite kind,
                                     uint8_t* output, std::size_t capacity) noexcept;
std::size_t buildWriteMultipleRegisters(uint8_t address, uint16_t start, const uint16_t* words,
                                        uint16_t count, uint8_t* output, std::size_t capacity) noexcept;
/** @} */

/** @name Checked replies
 * Supply the original request expectations and complete frame, including CRC. The owner
 * correlates transactions, handles local echoes and establishes external response origin.
 * FC03 omits the start address in its reply. FC10 echoes the start and count; its original
 * words are revalidated as an eligible request. An echo acknowledges the wire request only.
 *
 * A checked exception returns Err::EXCEPTION and the raw byte in Status::detail. Only
 * documented exception codes establish rejection. The optional error receives NONE on
 * success or the reason for failure. error and outCount must be distinct from each other
 * and from frame, word and output storage. Each pointer designates valid storage for the
 * accessed length. No pointer is retained.
 * @{
 */
Status validateReadResponseExpected(const uint8_t* frame, std::size_t length, uint8_t address,
                                    uint16_t start, uint16_t count, FrameError* error = nullptr) noexcept;
/** @brief Decode count raw host words into disjoint storage (capacity in words).
 * On failure the output words stay unchanged and outCount is zero.
 */
Status parseRegisters(const uint8_t* frame, std::size_t length, uint8_t address,
                      uint16_t start, uint16_t count, uint16_t* output, std::size_t capacity,
                      std::size_t& outCount, FrameError* error = nullptr) noexcept;
Status parseWriteSingleRegister(const uint8_t* frame, std::size_t length, uint8_t address,
                                uint16_t reg, uint16_t value, SingleWrite kind,
                                FrameError* error = nullptr) noexcept;
Status parseWriteMultipleRegisters(const uint8_t* frame, std::size_t length, uint8_t address,
                                   uint16_t start, const uint16_t* words, uint16_t count,
                                   FrameError* error = nullptr) noexcept;
/** @} */

/** @brief Classify the raw code from a checked Err::EXCEPTION; other codes leave execution unknown. */
bool isDocumentedRejection(uint8_t rawCode) noexcept;
/** @brief Join two raw LC57BK position words in increasing register-address order, preserving all bits. */
uint32_t joinPositionWords(uint16_t low, uint16_t high) noexcept;
/** @brief CRC-16/MODBUS. The low byte is transmitted first. Empty input returns 0xFFFF.
 * Null nonempty input and lengths above 256 return zero.
 */
uint16_t calcCrc16(const uint8_t* data, std::size_t length) noexcept;

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
