// SPDX-License-Identifier: MIT
#pragma once
#include "../common/RtuBusOwner.h"
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Discovery.h>
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Homing.h>
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Position.h>
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Settings.h>
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Velocity.h>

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
struct Tl57JogCommand {
    MotorControlRS::Lichuan_TL57_RS485::JogCommand native;
    MotorControlRS::Lichuan_TL57_RS485::JogTiming timing;
    MotorControlRS::VelocityRequest velocity;
    MotorControlRS::AxisConfig axis;
    uint16_t maximumRpm = 0, minimumRampMs = 0;
    bool common = false, externalTriggersInhibited = false;
};
struct Tl57JogResult {
    MotorControlRS::Lichuan_TL57_RS485::JogContext jog;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT, beforeRecoveryOutcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE, beforeRecoveryReason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    Rtu::RecoveryResult recovery;
    uint64_t recoveryId = 0;
    uint32_t recoveryOperationId = 0, recoveryGeneration = 0;
    uint32_t interruptingStopId = 0, settledStopId = 0;
    bool stale = false, stopHeld = false, attemptedRecovery = false;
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
struct Tl57SettingsResult {
    MotorControlRS::Lichuan_TL57_RS485::SettingsContext settings;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    uint32_t interruptingStopId = 0;
    bool stale = false;
};
/** A settings edit (stored path, homing parameters, soft limits, I/O or
 * direction and subdivision), or a read of the same kind and slot when readOnly. */
struct Tl57SettingsCommand {
    MotorControlRS::Lichuan_TL57_RS485::SettingsCandidate candidate;
    bool readOnly = false;
    bool protectedChange = false; ///< `protected-change` declaration of an I/O edit.
    bool loadsQualified = false;  ///< `loads-qualified` declaration of an output edit.
};
/** A native home start. referenceGeneration is the record's coordinate
 * generation when it settled; a completed method 35 home publishes its native
 * zero only with that generation (getHomeReference).
 */
struct Tl57HomeResult {
    MotorControlRS::Lichuan_TL57_RS485::HomeContext home;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    uint32_t interruptingStopId = 0, settledStopId = 0, referenceGeneration = 0;
    bool stale = false;
};
/** Console declarations for HomePrerequisites; the application supplies the
 * binding and its last checked state. */
struct Tl57HomeCommand {
    MotorControlRS::Lichuan_TL57_RS485::HomeCommand command;
    MotorControlRS::Lichuan_TL57_RS485::LoopMode loop = MotorControlRS::Lichuan_TL57_RS485::LoopMode::UNKNOWN;
    uint16_t maximumRpm = 0, minimumRampMs = 0;
    bool switchQualified = false, normallyClosed = false;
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
