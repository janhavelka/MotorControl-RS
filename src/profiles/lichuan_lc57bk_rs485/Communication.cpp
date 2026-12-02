// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Communication.h"
#include "SettingsPlan.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

Status prepareAddressChange(SettingsContext& output, const AddressChange& request,
        const SettingsPrerequisites& facts, uint32_t operationId, uint64_t now, uint64_t deadline) noexcept {
    const auto& before = facts.binding.read;
    const auto& after = request.requested.read;
    const auto valid = validateReadBinding(after);
    if (!valid) return valid;
    if (!request.softwareDip || !request.endpointReserved || !request.routeBackQualified ||
        after.target.address == before.target.address || after.target.generation != before.target.generation ||
        after.activeSerial.baud != before.activeSerial.baud || !request.requested.coordinateGeneration ||
        request.requested.coordinateGeneration == UINT32_MAX || after.configurationGeneration == UINT32_MAX ||
        facts.binding.coordinateGeneration == UINT32_MAX || deadline <= now || request.checkDelayUs >= deadline - now)
        return Status(Err::INVALID_CONFIG, 0, "LC57BK address change needs two reserved endpoints, matching line settings and a bounded activation plan");
    const uint16_t candidate = after.target.address;
    const auto status = Detail::prepareSettings(output, 0x0036, &candidate, 1, facts, operationId,
                                               now, deadline, SingleWrite::COMMISSIONING);
    if (status) {
        output.expectPrevious = true;
        output.expectedPrevious = before.target.address;
        output.readbackBinding = request.requested;
        output.readbackDelayUs = request.checkDelayUs;
        output.coordinateAffecting = true;
    }
    return status;
}

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
