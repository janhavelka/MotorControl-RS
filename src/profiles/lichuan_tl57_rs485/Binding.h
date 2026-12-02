// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/ReadOperation.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 { namespace Detail {
inline bool validTuple(const ActiveSerialTuple& tuple) noexcept {
    const bool framing = tuple.parity == SerialParity::NONE ?
        (tuple.stopBits == 1 || tuple.stopBits == 2) :
        ((tuple.parity == SerialParity::EVEN || tuple.parity == SerialParity::ODD) && tuple.stopBits == 1);
    return tuple.known && tuple.dataBits == 8 && framing &&
        (tuple.baud == 9600 || tuple.baud == 19200 || tuple.baud == 38400 || tuple.baud == 115200);
}
}}}
