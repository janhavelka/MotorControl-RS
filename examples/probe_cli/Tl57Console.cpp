// SPDX-License-Identifier: MIT
#include "FamilyProbeReport.h"
#include "ConsoleNumbers.h"
#include <cstring>

namespace MotorControlRSExample { namespace Probe {
void Console::familyProbeRoute(uint32_t id, char** args, std::size_t count, const char* command,
                              const char* profile, StartProbe start) noexcept {
    if (count > 2) { error(id, command, "invalid_arguments", profile); return; }
    uint32_t address = 0;
    if (count == 2) {
        if (!ConsoleNumbers::number(args[1], address)) address = 0;
    } else {
        if (!host_.snapshot) { error(id, command, "unavailable", profile); return; }
        Snapshot data;
        host_.snapshot(host_.context, data);
        address = data.address;
    }
    if (address < 1 || address > 247) { error(id, command, "invalid_address", profile); return; }
    if (!start) { error(id, command, "unavailable", profile); return; }
    uint32_t operation = 0;
    const auto target = static_cast<uint8_t>(address);
    const bool available = availableSlot() != OUTSTANDING_SLOTS;
    if (available) beginWork();
    const Action result = available ? start(host_.context, id, target, operation) : Action::BUSY;
    if (result == Action::OK) track(id, operation);
    action(id, command, result, target, result == Action::OK ? operation : 0, false, 0, false, profile);
}

void Console::tl57Route(uint32_t id, char** args, std::size_t count) noexcept {
    if (outputPending()) { ++inputDropped_; return; }
    if (!count || std::strcmp(args[0], "probe")) { error(id, "tl57", "unsupported", TL57_PROFILE_ID); return; }
    familyProbeRoute(id, args, count, "tl57-probe", TL57_PROFILE_ID, host_.startTl57Probe);
}

bool Console::reportTl57Probe(uint32_t id, uint8_t address, uint32_t operationId, const Tl57ProbeResult& result,
                              const HostTuple* serial, uint32_t generation) noexcept {
    return reportFamilyProbe(id, address, operationId, result, serial, generation, &Console::formatTl57Probe);
}

bool Console::formatTl57Probe(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                              const Tl57ProbeResult& result, bool inspection, bool pending) noexcept {
    const auto& obs = result.observation;
    const auto frameError = obs.status.code == MotorControlRS::Err::FRAME_ERROR || obs.status.code == MotorControlRS::Err::CRC_ERROR
        ? static_cast<unsigned>(obs.status.detail) : 0u;
    return formatFamilyProbe(id, commandId, address, operationId, result, inspection, pending,
        TL57_PROFILE_ID, "tl57-probe", "tl57_probe", "raw_version", obs.rawVersionKnown,
        obs.rawVersion, frameError, 0);
}
}}
