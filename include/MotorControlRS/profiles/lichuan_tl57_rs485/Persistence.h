/** @file Persistence.h
 * @brief Explicit TL57 save. Factory restore is refused before any write.
 *
 * TL-USER p. 18 and TL-EX p. 12: values written over RS485 are lost at
 * power-off unless 0x0200 is then written to PA_04F (0x004F). The set of words
 * saved, whether the stored path slots are included, how long the save takes
 * and whether the reply waits for it are not documented. The save is one FC06
 * with no read before or after it. An acknowledgement proves no durability:
 * only a read after an owner restart could show it, and no restart control
 * exists here. 0x004F = 0x0100 (factory restore) is never sent: the restored
 * set, the route after it and its restart rule are undocumented, and the
 * manufacturer words it may reset have no setter to restore them. Clear alarm
 * 0x0300 is a separate action (Actions.h); it is neither a restart nor a restore.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Settings.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {

/** The stored path slots 0x0050..0x00DF are not part of a configuration read. */
constexpr uint16_t SAVE_UNCOVERED_FIRST = 0x0050, SAVE_UNCOVERED_LAST = 0x00DF;

enum class PersistenceKind : uint8_t { SAVE, FACTORY_RESTORE };
struct PersistenceRequest {
    PersistenceKind kind = PersistenceKind::SAVE;
    /** Completed configuration read (getConfiguration) of the same binding,
     * generations included, acquired before the save is prepared. It is the
     * caller's record of what the save may persist; the path slots are not in it. */
    ConfigurationObservation backup;
    /** Declared: the backup's stored serial words differ from the active route
     * and the caller accepts saving them. After a restart they may select
     * another route, depending on SW1..SW5. Required when they differ. */
    bool serialRouteChange = false;
};
/** Admit one save. Requires the edit prerequisites (checked stationary state
 * and a trigger inhibition for the SAVE candidate) and a backup of this
 * binding. FACTORY_RESTORE returns UNSUPPORTED. The context starts at its
 * write and ends ACKNOWLEDGED, with a documented rejection or with unknown
 * execution; output.backup records the backup. Use nextSettings,
 * advanceSettings and settingsEffect on it. Outputs stay unchanged on failure.
 */
Status preparePersistence(SettingsContext&, const PersistenceRequest&, const SettingsPrerequisites&,
                          uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;

enum class SaveDurability : uint8_t {
    NOT_SAVED,  ///< Not sent or rejected: this command saved nothing.
    UNKNOWN,    ///< Sent with unknown execution.
    UNVERIFIED  ///< Acknowledged. Durability needs a read after an owner restart.
};
SaveDurability saveDurability(const SettingsContext&) noexcept;

}} // namespace MotorControlRS::Lichuan_TL57_RS485
