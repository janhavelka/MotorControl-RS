// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Reads.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 { namespace Detail {
inline bool validTuple(const ActiveSerialTuple& tuple) noexcept {
    const bool framing = tuple.parity == SerialParity::NONE ?
        (tuple.stopBits == 1 || tuple.stopBits == 2) :
        ((tuple.parity == SerialParity::EVEN || tuple.parity == SerialParity::ODD) && tuple.stopBits == 1);
    return tuple.known && tuple.dataBits == 8 && framing &&
        (tuple.baud == 9600 || tuple.baud == 19200 || tuple.baud == 38400 || tuple.baud == 115200);
}
inline bool validBinding(const ReadBinding& binding) noexcept {
    const auto& t = binding.target;
    return t.id && t.address >= 1 && t.address <= 247 && t.generation &&
        binding.configurationGeneration && binding.referenceGeneration && Detail::validTuple(binding.activeSerial);
}

Status decodeState(const uint16_t (&raw)[7], StateObservation&) noexcept;
}}}
