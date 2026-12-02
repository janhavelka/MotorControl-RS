/** @file Communication.h
 * @brief Explicit LC57BK software-address commissioning.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Settings.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

struct AddressChange {
    ActionBinding requested;
    uint64_t checkDelayUs = 0; ///< Declared activation plan. Delay starts after the checked old-address acknowledgement.
    bool softwareDip = false; ///< Actual SW1..SW3 all ON during this operation.
    bool endpointReserved = false; ///< Caller owns both endpoints throughout. The requested address is independently known vacant.
    bool routeBackQualified = false; ///< An independent, manual reconciliation path exists for uncertain activation.
};

/** Yields prior read, at most one old-address FC06 and, after confirmed
 * acknowledgement, at most one new-address FC03 at the same line settings.
 * A matched readback observes the requested route and stored word under the
 * caller's vacancy declaration. No save, restart, host change, replay or scan. */
Status prepareAddressChange(SettingsContext&, const AddressChange&, const SettingsPrerequisites&,
                            uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
