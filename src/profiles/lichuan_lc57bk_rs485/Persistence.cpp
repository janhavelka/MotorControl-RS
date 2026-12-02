// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Persistence.h"
#include "SettingsPlan.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

Status preparePersistence(PersistenceContext& output, const PersistenceRequest& request,
        const SettingsPrerequisites& facts, uint32_t operationId, uint64_t now, uint64_t deadline) noexcept {
    if (request.kind != PersistenceKind::SAVE && request.kind != PersistenceKind::FACTORY_RESTORE)
        return Status(Err::INVALID_CONFIG, 0, "unknown LC57BK persistence command");
    const bool restore = request.kind == PersistenceKind::FACTORY_RESTORE;
    if (!request.effectsQualified || (restore && (!request.isolated || !request.restartControlled ||
                                                  !request.routeBackQualified || !request.backupSource)))
        return Status(Err::INVALID_CONFIG, 0, "LC57BK persistence requires explicit effects and restore scope");
    if (restore && facts.binding.coordinateGeneration == UINT32_MAX)
        return Status(Err::INVALID_CONFIG, 0, "LC57BK coordinate generation exhausted");
    const uint16_t trigger = 1;
    const auto status = Detail::prepareSettings(output.sequence, restore ? 0x03F1 : 0x03F0, &trigger, 1,
        facts, operationId, now, deadline, SingleWrite::ACTION, 0x0036);
    if (status) {
        output.sequence.coordinateAffecting = restore;
        output.request = request;
    }
    return status;
}

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
