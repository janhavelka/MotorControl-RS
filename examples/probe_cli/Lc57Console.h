// SPDX-License-Identifier: MIT
#pragma once

#include "../common/RtuBusOwner.h"
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Discovery.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Reads.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Actions.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Position.h>

namespace MotorControlRSExample { namespace Probe {

constexpr const char* LC57_PROFILE_ID = "lichuan_lc57bk_rs485";
constexpr std::size_t LC57_STOP_OPERATIONS = 2;

struct Lc57ProbeResult {
    MotorControlRS::Lichuan_LC57BK_RS485::ProbeObservation observation;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    bool stale = false;
    uint32_t interruptingStopId = 0;
};

struct Lc57ReadResult {
    MotorControlRS::Lichuan_LC57BK_RS485::ReadContext read;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    bool stale = false;
    uint32_t interruptingStopId = 0;
};

struct Lc57ActionCommand {
    MotorControlRS::ActionKind kind = MotorControlRS::ActionKind::STOP;
    MotorControlRS::StopPolicy stop;
    bool allowEnableChange = false;
};
struct Lc57ActionResult {
    MotorControlRS::Lichuan_LC57BK_RS485::ActionContext action;
    Rtu::Outcome ownerOutcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    bool stale = false;
    uint32_t interruptedOperationId = 0, interruptingStopId = 0, coordinateGenerationAfter = 0;
};

struct Lc57PositionCommand {
    MotorControlRS::Lichuan_LC57BK_RS485::PositionCommand position;
    MotorControlRS::Lichuan_LC57BK_RS485::MovePrerequisites facts; ///< Caller supplies the binding; owner refreshes read qualification.
    MotorControlRS::ActionOptions options;
    bool common = false, referenceKnown = false;
    MotorControlRS::MoveRequest move;
    MotorControlRS::AxisConfig axis;
    MotorControlRS::AxisReference reference;
};
struct Lc57PositionResult {
    MotorControlRS::Lichuan_LC57BK_RS485::MoveContext move;
    Rtu::Outcome ownerOutcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    bool stale = false;
    uint32_t interruptingStopId = 0;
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
