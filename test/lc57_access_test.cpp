#include "../src/profiles/lichuan_lc57bk_rs485/Access.h"
#include <cassert>

namespace Policy = MotorControlRS::Lichuan_LC57BK_RS485::Detail;

int main() {
    assert(Policy::canRead(0x0006, 18));
    assert(!Policy::canRead(0x0006, 19));
    assert(Policy::canRead(0x0010, 1));
    assert(Policy::canRead(0x0312, 4));
    assert(Policy::canRead(0x0314, 2));
    assert(!Policy::canRead(0x0312, 3));
    assert(!Policy::canRead(0x0313, 1));
    assert(!Policy::canRead(0x0317, 3));
    assert(!Policy::canRead(0x0312, 0));
    assert(!Policy::canRead(0xFFFF, 2));
    assert(Policy::canRead(0x2401, 1));
    assert(Policy::canRead(0x2403, 1));
    for (unsigned address = 0x2403; address <= 0x2408; ++address)
        assert(!Policy::canWriteSingle(address));
    assert(!Policy::canWriteMultiple(0x2403, 6));

    for (unsigned segment = 0; segment < 8; ++segment) {
        const unsigned base = 0x2600 + 8 * segment;
        assert(Policy::canRead(base, 7));
        assert(!Policy::canRead(base + 7, 1));
        assert(!Policy::canRead(base + 6, 3));
        assert(Policy::canWriteMultiple(base, 6));
        assert(Policy::canWriteMultiple(base, 7));
        assert(Policy::canWriteMultiple(base + 1, 2));
        assert(!Policy::canWriteMultiple(base + 2, 2));
        assert(!Policy::canWriteMultiple(base, 8));
        assert(!Policy::canWriteSingle(base + 1));
        assert(!Policy::canWriteSingle(base + 2));
    }
    assert(Policy::canWriteMultiple(0x2409, 3));
    assert(Policy::canWriteMultiple(0x240C, 7));
    assert(Policy::canWriteMultiple(0x240D, 2));
    assert(!Policy::canWriteMultiple(0x240C, 6));
    assert(!Policy::canWriteMultiple(0x2640, 6));
    assert(!Policy::canWriteMultiple(0xFFFF, 2));
    assert(Policy::canWriteSingle(0x0002));
    assert(!Policy::canWriteSingle(0x0317));
    assert(!Policy::canWriteSingle(0x0036));
    assert(Policy::canWriteCommissioning(0x0036));
    assert(!Policy::canWriteCommissioning(0x0031));
    assert(!Policy::canWriteSingle(0x2402));
    assert(Policy::canWriteAction(0x2402, 0x40));
    assert(!Policy::canWriteAction(0x2402, 0x18));
    assert(!Policy::canWriteAction(0x2402, 0x81));
    assert(!Policy::canWriteAction(0x2403, 0));
}
