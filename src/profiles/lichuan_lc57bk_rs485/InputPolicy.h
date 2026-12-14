// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Homing.h"
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Reads.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 { namespace Detail {
constexpr uint16_t INPUT_CONFIGURATION = 0x001F, INPUT_CONFIGURATION_WORDS = 10;
constexpr uint16_t INPUT_STATE = 0x030B;
constexpr uint8_t INPUT_BITS = 0x0F;

inline bool validInputPolicy(uint8_t mask, uint8_t value) {
    return !(mask & ~INPUT_BITS) && !(value & ~mask);
}
inline void decodeInputConfiguration(const uint16_t* words, uint16_t& polarity, uint16_t (&assignments)[INPUT_COUNT]) {
    polarity = words[0];
    for (uint8_t i = 0; i < INPUT_COUNT; ++i) assignments[i] = words[3 + 2 * i];
}
inline bool matchingInputState(const uint16_t (&assignments)[INPUT_COUNT], uint16_t raw, uint8_t mask, uint8_t value) {
    uint8_t required = 0;
    for (uint8_t i = 0; i < INPUT_COUNT; ++i) {
        const auto fn = static_cast<InputFunction>(assignments[i]);
        if (assignments[i] <= UINT8_MAX &&
            ((fn >= InputFunction::SEGMENT_TRIGGER && fn <= InputFunction::NEGATIVE_LIMIT) ||
             fn == InputFunction::PAUSE || fn == InputFunction::RELEASE))
            required |= static_cast<uint8_t>(1u << i);
    }
    return !(required & ~mask) && (raw & mask) == value;
}
inline bool coveredInput(InputTerminal terminal, uint8_t mask) {
    const auto index = static_cast<uint8_t>(terminal);
    return index < INPUT_COUNT && (mask & (1u << index));
}
// A home method's origin and limit terminals are distinct and inside the
// checked input mask; the normally-open facts stay inside that mask.
inline bool homeInputsCovered(const HomeMethodInfo& method, InputTerminal origin, InputTerminal limit,
                              uint8_t mask, uint8_t normallyOpenMask) {
    const bool limitInput = method.limit != InputFunction::UNKNOWN;
    return !(normallyOpenMask & ~mask) && (!method.originInput || coveredInput(origin, mask)) &&
           (!limitInput || coveredInput(limit, mask)) && !(method.originInput && limitInput && origin == limit);
}
}}} // namespace MotorControlRS::Lichuan_LC57BK_RS485::Detail
