// SPDX-License-Identifier: MIT
#pragma once

#include "../common/RtuBusOwner.h"
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Discovery.h>

namespace MotorControlRSExample { namespace Probe {

constexpr const char* LC57_PROFILE_ID = "lichuan_lc57bk_rs485";

struct Lc57ProbeResult {
    MotorControlRS::Lichuan_LC57BK_RS485::ProbeObservation observation;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    bool stale = false;
};

}}
