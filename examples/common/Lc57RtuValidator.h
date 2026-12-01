// SPDX-License-Identifier: MIT
#pragma once
#include "RtuBusOwner.h"
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Types.h>

namespace MotorControlRSExample { namespace Rtu {
/** LC57BK wire policy for this transaction. FC06 actions and address changes
 * require their explicit kind. Selects no target, transport settings or retry. */
Validator lc57Validator(MotorControlRS::Lichuan_LC57BK_RS485::SingleWrite kind =
                        MotorControlRS::Lichuan_LC57BK_RS485::SingleWrite::SETTING) noexcept;
}}
