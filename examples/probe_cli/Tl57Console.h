// SPDX-License-Identifier: MIT
#pragma once
#include "../common/RtuBusOwner.h"
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Discovery.h>
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Reads.h>

namespace MotorControlRSExample { namespace Probe {
constexpr const char* TL57_PROFILE_ID = "lichuan_tl57_rs485";
struct Tl57ProbeResult {
    MotorControlRS::Lichuan_TL57_RS485::ProbeObservation observation;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    bool stale = false;
};
struct Tl57ReadResult {
    MotorControlRS::Lichuan_TL57_RS485::ReadContext read;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    bool stale = false;
};
}}
