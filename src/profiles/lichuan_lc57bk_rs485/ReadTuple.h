// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/ReadOperation.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 { namespace Detail {
inline bool validReadTuple(const ActiveSerialTuple& tuple) noexcept {
    return tuple.known && tuple.dataBits == 8 && tuple.parity == SerialParity::NONE &&
        tuple.stopBits == 1 && (tuple.baud == 9600 || tuple.baud == 19200 || tuple.baud == 38400);
}
}}}
