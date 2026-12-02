// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Settings.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 { namespace Detail {

Status prepareSettingsRead(SettingsContext&, uint16_t reg, const ActionBinding&,
                           uint32_t operationId, uint64_t now, uint64_t deadline) noexcept;

// Called by typed setters after candidate validation.
Status prepareSettings(SettingsContext&, uint16_t reg, const uint16_t* words, uint8_t count,
                       const SettingsPrerequisites&, uint32_t operationId, uint64_t now, uint64_t deadline,
                       SingleWrite = SingleWrite::SETTING, uint16_t priorRegister = 0) noexcept;

}}} // namespace MotorControlRS::Lichuan_LC57BK_RS485::Detail
