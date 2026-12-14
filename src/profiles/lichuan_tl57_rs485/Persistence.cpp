// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Persistence.h"
#include "Binding.h"
#include "SettingsDetail.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {
namespace {
Status failure(MoveError why, const char* message, Err code = Err::INVALID_CONFIG) {
    return Status(code, static_cast<int32_t>(why), message);
}
// The backup's stored serial words select the active route.
bool storedRouteActive(const ConfigurationObservation& backup, const ReadBinding& binding) {
    uint16_t address = 0, format = 0, baud = 0;
    return Detail::routeValue(binding, SerialField::ADDRESS, address) &&
        Detail::routeValue(binding, SerialField::FORMAT, format) && Detail::routeValue(binding, SerialField::BAUD, baud) &&
        backup.storedAddress == address && backup.storedSerialFormat == format && backup.storedBaud == baud;
}
} // namespace

Status preparePersistence(SettingsContext& output, const PersistenceRequest& request, const SettingsPrerequisites& p,
                          uint32_t operationId, uint64_t now, uint64_t deadline) noexcept {
    if (request.kind == PersistenceKind::FACTORY_RESTORE)
        return failure(MoveError::INVALID_OPERATION,
                       "TL57 factory restore refused: restored set, route and restart rule undocumented", Err::UNSUPPORTED);
    if (request.kind != PersistenceKind::SAVE) return failure(MoveError::INVALID_REQUEST, "unknown TL57 persistence command");
    const auto& backup = request.backup;
    if (!backup.operationId || !sameReadBinding(backup.binding, p.binding) || backup.latestUs > now)
        return failure(MoveError::STALE_CONFIGURATION, "TL57 save needs a configuration backup of this binding");
    const bool routeChange = !storedRouteActive(backup, p.binding);
    if (routeChange && !request.serialRouteChange)
        return failure(MoveError::READINESS, "TL57 stored serial words differ from the active route");
    SettingsCandidate candidate;
    candidate.kind = SettingsKind::SAVE;
    const auto status = Detail::prepareEdit(output, candidate, p, operationId, now, deadline);
    if (!status) return status;
    auto& b = output.backup;
    b.operationId = backup.operationId; b.earliestUs = backup.earliestUs; b.latestUs = backup.latestUs;
    b.storedAddress = backup.storedAddress; b.storedSerialFormat = backup.storedSerialFormat; b.storedBaud = backup.storedBaud;
    b.serialRouteChange = routeChange;
    return status;
}

SaveDurability saveDurability(const SettingsContext& s) noexcept {
    if (s.candidate.kind != SettingsKind::SAVE || s.fieldCount != 1) return SaveDurability::NOT_SAVED;
    const auto execution = s.fields[0].execution;
    return execution == ActionExecution::ACKNOWLEDGED ? SaveDurability::UNVERIFIED :
        execution == ActionExecution::UNKNOWN ? SaveDurability::UNKNOWN : SaveDurability::NOT_SAVED;
}

}} // namespace MotorControlRS::Lichuan_TL57_RS485
