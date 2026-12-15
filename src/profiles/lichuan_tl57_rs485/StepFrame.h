// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Position.h"
#include "../../ActionEvidence.h"
#include <cstring>

namespace MotorControlRS { namespace Lichuan_TL57_RS485 { namespace Detail {
// One FC03, FC06 or FC10 step of the position, homing and settings sequences.
// A step whose request the codec refuses has length zero.
inline PreparedMove readStep(uint8_t address, uint16_t reg, uint16_t count) noexcept {
    PreparedMove w;
    w.function = 3; w.reg = reg; w.count = count;
    w.length = buildReadRegisters({address, reg, count}, w.bytes, sizeof(w.bytes));
    return w;
}
inline PreparedMove singleStep(uint8_t address, uint16_t reg, uint16_t value, SingleWrite kind) noexcept {
    PreparedMove w;
    w.function = 6; w.reg = reg; w.count = 1; w.value = value;
    w.length = buildWriteSingleRegister({address, reg, value, kind}, w.bytes, sizeof(w.bytes));
    return w;
}
// FC10 writes one typed pair, high word first.
inline PreparedMove pairStep(uint8_t address, uint16_t reg, const uint16_t* words) noexcept {
    PreparedMove w;
    w.function = 16; w.reg = reg; w.count = 2;
    w.length = buildWriteMultipleRegisters({address, reg, 2}, words, w.bytes, sizeof(w.bytes));
    return w;
}

// Checks the reply to step w: FC03 words into output, otherwise the write echo.
// kind is the FC06 class of w.reg.
inline Status parseStep(const PreparedMove& w, const ReadEvent& e, uint8_t address, SingleWrite kind,
                        uint16_t* output, std::size_t capacity) noexcept {
    std::size_t count = 0;
    if (w.function == 3) return parseRegisters(e.frame, e.length, {address, w.reg, w.count}, output, capacity, count);
    if (w.function == 16) return parseWriteMultipleRegisters(e.frame, e.length, {address, w.reg, 2});
    return parseWriteSingleRegister(e.frame, e.length, {address, w.reg, w.value, kind});
}

// Retain step w's request and the delivered event. The caller checked the envelope.
inline void recordStep(MoveStep& seen, const PreparedMove& w, const ActionEvent& wire, uint64_t now) noexcept {
    seen.function = w.function; seen.reg = w.reg; seen.count = w.count; seen.value = w.value;
    seen.write = w.function != 3; seen.requestLength = w.length;
    std::memcpy(seen.request, w.bytes, w.length);
    ActionDetail::copy(seen, wire, now);
}
}}} // namespace MotorControlRS::Lichuan_TL57_RS485::Detail
