/** @file Persistence.h
 * @brief Explicit LC57BK save and factory-restore acknowledgement sequences.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Settings.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

enum class PersistenceKind : uint8_t { SAVE, FACTORY_RESTORE };

struct PersistenceRequest {
    PersistenceKind kind = PersistenceKind::SAVE;
    bool effectsQualified = false; ///< Explicitly accept the selected command's effects on this fixture.
    bool isolated = false, restartControlled = false, routeBackQualified = false; ///< Factory restore safeguards.
    uint32_t backupSource = 0; ///< Factory restore requires an independently retained configuration backup and restoration plan.
};

/** Use nextSettings/advanceSettings on the sequence. Its prior word is the
 * stored address, useful for manual recovery. It does not expose a restore
 * writer or back up enable, home or motion triggers. Successful completion is
 * a checked command acknowledgement. Durability and factory state are unknown. */
struct PersistenceContext {
    SettingsContext sequence;
    PersistenceRequest request;
};

Status preparePersistence(PersistenceContext&, const PersistenceRequest&, const SettingsPrerequisites&,
                          uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
