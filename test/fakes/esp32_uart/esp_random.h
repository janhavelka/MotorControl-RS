// SPDX-License-Identifier: MIT
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cassert>

// Simulate distinct controller boots, including times when the UART clock repeats.
inline void esp_fill_random(void* out, std::size_t length) {
    static uint64_t boot = UINT64_C(0x100000000);
    assert(length == sizeof(boot));
    ++boot;
    std::memcpy(out, &boot, length);
}
