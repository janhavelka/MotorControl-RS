// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Registers.h"
#include <algorithm>

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {
namespace {
constexpr RegisterDescriptor CATALOGUE[] = {
#include "RegisterTable.inc"
};
}

std::size_t registerCount() noexcept { return sizeof(CATALOGUE) / sizeof(*CATALOGUE); }

const RegisterDescriptor* registerAt(std::size_t index) noexcept {
    return index < registerCount() ? &CATALOGUE[index] : nullptr;
}

const RegisterDescriptor* findRegister(uint16_t address) noexcept {
    const auto end = CATALOGUE + registerCount();
    const auto row = std::lower_bound(CATALOGUE, end, address,
        [](const RegisterDescriptor& entry, uint16_t value) { return entry.address < value; });
    return row != end && row->address == address ? row : nullptr;
}

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
