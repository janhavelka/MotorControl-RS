// SPDX-License-Identifier: MIT
#pragma once

#include "../common/RtuBusOwner.h"
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Discovery.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Reads.h>

namespace MotorControlRSExample { namespace Probe {

constexpr const char* LC57_PROFILE_ID = "lichuan_lc57bk_rs485";

struct Lc57ProbeResult {
    MotorControlRS::Lichuan_LC57BK_RS485::ProbeObservation observation;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    bool stale = false;
};

struct Lc57ReadResult {
    MotorControlRS::Lichuan_LC57BK_RS485::ReadContext read;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    bool stale = false;
};

enum class Lc57Fact : uint8_t { VARIANT, STATUS_WORD, STATIONARY };
struct Lc57QualificationCommand {
    Lc57Fact fact = Lc57Fact::VARIANT;
    MotorControlRS::Lichuan_LC57BK_RS485::Variant variant =
        MotorControlRS::Lichuan_LC57BK_RS485::Variant::UNDECLARED;
    bool enabled = false; ///< Confirmation of the named fixture fact.
    uint64_t observedUs = 0; ///< Stationary fact only, in the owner's clock domain.
};

}}
