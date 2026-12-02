// SPDX-License-Identifier: MIT
#pragma once
#include "RtuBusOwner.h"
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Codec.h>

namespace MotorControlRSExample { namespace Rtu {
/** TL57 wire policy for this transaction. FC06 actions and outputs or commissioning
 * require their explicit kind. Selects no target, transport settings or retry. */
Validator tl57Validator(MotorControlRS::Lichuan_TL57_RS485::SingleWrite kind =
                        MotorControlRS::Lichuan_TL57_RS485::SingleWrite::SETTING) noexcept;
}}
