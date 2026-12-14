// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Settings.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 { namespace Detail {
// Shared by Settings.cpp, Communication.cpp and Persistence.cpp.

// prepareSettings without the kind gate: stationary state, inhibition, wire
// policy. A SAVE context starts at its write.
Status prepareEdit(SettingsContext&, const SettingsCandidate&, const SettingsPrerequisites&,
                   uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;
// Read-only context for the windows of a candidate's kind.
Status prepareObservation(SettingsContext&, const ReadBinding&, const SettingsCandidate&,
                          uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;
// The stored value of field that the binding's route uses. False for a host
// tuple outside the four documented codes.
bool routeValue(const ReadBinding&, SerialField, uint16_t& value) noexcept;
// Replace one part of a route with the route a stored value selects.
bool applySerial(const SerialSetting&, uint8_t& address, ActiveSerialTuple& tuple) noexcept;
}}}
