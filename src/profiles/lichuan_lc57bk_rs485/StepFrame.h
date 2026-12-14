// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Reads.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 { namespace Detail {
// One reviewed FC03, FC06 or FC10 transaction of a bounded sequence.
struct Step { uint8_t function; uint16_t reg, count, value; };

// Returns zero for any other function code. FC10 sends the caller's words.
inline std::size_t buildStep(uint8_t address, const Step& step, const uint16_t* words, SingleWrite single,
                             uint8_t* output, std::size_t capacity) {
    switch (step.function) {
    case 3: return buildReadRegisters(address, step.reg, step.count, output, capacity);
    case 6: return buildWriteSingleRegister(address, step.reg, step.value, single, output, capacity);
    case 0x10: return buildWriteMultipleRegisters(address, step.reg, words, step.count, output, capacity);
    default: return 0;
    }
}

// Checks write echoes against the request; any other step is a read into output.
inline Status parseStep(uint8_t address, const Step& step, const uint16_t* words, SingleWrite single,
                        const ReadEvent& event, uint16_t* output, std::size_t capacity, FrameError& error) {
    if (step.function == 0x10)
        return parseWriteMultipleRegisters(event.frame, event.length, address, step.reg, words, step.count, &error);
    if (step.function == 6)
        return parseWriteSingleRegister(event.frame, event.length, address, step.reg, step.value, single, &error);
    std::size_t count = 0;
    return parseRegisters(event.frame, event.length, address, step.reg, step.count, output, capacity, count, &error);
}
}}} // namespace MotorControlRS::Lichuan_LC57BK_RS485::Detail
