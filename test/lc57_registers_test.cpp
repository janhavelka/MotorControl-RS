// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Registers.h"
#include <cassert>
#include <cstring>

namespace Lc = MotorControlRS::Lichuan_LC57BK_RS485;

int main() {
    assert(Lc::registerCount() == 127);
    assert(!Lc::registerAt(Lc::registerCount()));
    for (std::size_t i = 0; i < Lc::registerCount(); ++i) {
        const auto* row = Lc::registerAt(i);
        assert(row && Lc::findRegister(row->address) == row);
        assert(i == 0 || Lc::registerAt(i - 1)->address < row->address);
        assert(row->firstPage >= 6 && row->lastPage <= 10 && row->firstPage <= row->lastPage);
        assert(row->name[0] && row->range[0] && std::strncmp(row->parameter, "PA_", 3) == 0);
    }
    const auto* status = Lc::findRegister(0x2401);
    const auto* mode = Lc::findRegister(0x2403);
    assert(status && !status->documentedWritable && std::strcmp(status->parameter, "PA_059") == 0);
    assert(mode && mode->documentedWritable && std::strcmp(mode->parameter, "PA_060") == 0);
    assert(!Lc::findRegister(0x0031)); // PA_049 has no printed address.
    for (unsigned base = 0x2600; base < 0x2640; base += 8) {
        for (unsigned offset = 0; offset < 7; ++offset) assert(Lc::findRegister(base + offset));
        assert(!Lc::findRegister(base + 7));
    }
    assert(!Lc::findRegister(0xFFFF));
}
