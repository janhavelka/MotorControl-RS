// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Reads.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 { namespace Detail {
// Invoke only after a correlated, qualified read of the working status address.
inline StatusFlags decodeStatusWord(uint16_t raw) {
    StatusFlags flags;
    flags.decoded = true;
    flags.ready = (raw & 1u) != 0;
    flags.alarm = (raw & STATUS_ALARM_MASK) != 0;
    flags.positionCompleteBit = (raw & 4u) != 0;
    flags.homeCompleteBit = (raw & 8u) != 0;
    flags.speedReached = (raw & 16u) != 0;
    flags.limit = (raw & 32u) != 0;
    return flags;
}
}}} // namespace MotorControlRS::Lichuan_LC57BK_RS485::Detail
