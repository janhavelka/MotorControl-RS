// SPDX-License-Identifier: MIT
#pragma once
#include "../common/RtuBusOwner.h"
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Discovery.h>
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Position.h>

namespace MotorControlRSExample { namespace Probe {
constexpr const char* TL57_PROFILE_ID = "lichuan_tl57_rs485";
constexpr std::size_t TL57_STOP_OPERATIONS = 2;
struct Tl57ProbeResult {
    MotorControlRS::Lichuan_TL57_RS485::ProbeObservation observation;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    uint32_t interruptingStopId = 0;
    bool stale = false;
};
struct Tl57ReadResult {
    MotorControlRS::Lichuan_TL57_RS485::ReadContext read;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    uint32_t interruptingStopId = 0;
    bool stale = false;
};
struct Tl57MoveResult {
    MotorControlRS::Lichuan_TL57_RS485::MoveContext move;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    uint32_t interruptingStopId = 0;
    bool stale = false;
};
struct Tl57MoveCommand {
    MotorControlRS::Lichuan_TL57_RS485::PositionCommand command;
    MotorControlRS::Lichuan_TL57_RS485::LoopMode loop = MotorControlRS::Lichuan_TL57_RS485::LoopMode::UNKNOWN;
    MotorControlRS::Lichuan_TL57_RS485::FeedbackScale feedback;
    int32_t closedBase = 0;
    uint16_t maximumRpm = 0, minimumRampMs = 0;
    uint32_t maximumTravel = 0;
};
struct Tl57ActionResult {
    MotorControlRS::Lichuan_TL57_RS485::ActionContext action;
    uint32_t interruptedOperationId = 0;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    uint32_t interruptingStopId = 0;
    bool stale = false;
};
}}
