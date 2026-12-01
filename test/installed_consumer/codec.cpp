// SPDX-License-Identifier: MIT
// Link the actual package archive without calling descriptive catalogue APIs.
#include <MotorControlRS/profiles/ess_rs/Codec.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Codec.h>
#include <cstring>

int main() {
    namespace Ess = MotorControlRS::ESS_RS;
    uint8_t request[Ess::READ_REQUEST_LEN] = {};
    if (Ess::buildProbe(1, request, sizeof(request)) != sizeof(request) ||
        request[0] != 1 || request[1] != 3 || Ess::calcCrc16(request, sizeof(request)) != 0)
        return 1;

    const uint8_t reply[] = {1, 3, 2, 3, 5, 0x78, 0xB7};
    uint16_t model = 0;
    if (!Ess::parseProbe(reply, sizeof(reply), 1, model) || model != 0x0305)
        return 2;
    if (Ess::parseProbe(reply, sizeof(reply), 2, model) || model != 0x0305)
        return 3;
    uint16_t words[2] = {0xAAAA, 0xBBBB};
    std::size_t count = 2;
    if (Ess::parseRegisters(reply, sizeof(reply), 1, 2, words, 2, count) ||
        count != 0 || words[0] != 0xAAAA || words[1] != 0xBBBB)
        return 4;
    namespace Lc = MotorControlRS::Lichuan_LC57BK_RS485;
    const uint16_t target[] = {30000, 0};
    const uint8_t expected[] = {1, 0x10, 0x26, 1, 0, 2, 4, 0x75, 0x30, 0, 0, 0x9A, 1};
    const uint8_t ack[] = {1, 0x10, 0x26, 1, 0, 2, 0x1B, 0x40};
    uint8_t pairRequest[sizeof(expected)] = {};
    if (Lc::buildWriteMultipleRegisters(1, 0x2601, target, 2, pairRequest, sizeof(pairRequest)) != sizeof(expected)
            || std::memcmp(pairRequest, expected, sizeof(expected))) return 5;
    if (!Lc::parseWriteMultipleRegisters(ack, sizeof(ack), 1, 0x2601, target, 2)) return 6;
    return 0;
}
