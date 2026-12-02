// SPDX-License-Identifier: MIT
#pragma once

#include "../common/RtuBusOwner.h"
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Discovery.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Reads.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Actions.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Position.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Velocity.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Settings.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/NativeSettings.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Homing.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Communication.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Persistence.h>

namespace MotorControlRSExample { namespace Probe {

constexpr const char* LC57_PROFILE_ID = "lichuan_lc57bk_rs485";
constexpr std::size_t LC57_STOP_OPERATIONS = 2;
constexpr uint32_t LC57_JOG_STOP_DISPATCH_US = 2500000;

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
    MotorControlRS::Lichuan_LC57BK_RS485::NativeActionKind nativeAction =
        MotorControlRS::Lichuan_LC57BK_RS485::NativeActionKind::COMMON;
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
    uint32_t pauseActionId = 0, settledStopId = 0;
    bool stopRequired = false;
};

struct Lc57VelocityCommand {
    MotorControlRS::Lichuan_LC57BK_RS485::JogCommand native;
    MotorControlRS::Lichuan_LC57BK_RS485::VelocityPrerequisites facts;
    MotorControlRS::Lichuan_LC57BK_RS485::VelocityOptions options;
    bool common = false, storedSegmentSpeed = false;
    MotorControlRS::Lichuan_LC57BK_RS485::SegmentSpeedCommand segmentSpeed;
    MotorControlRS::VelocityRequest velocity;
    MotorControlRS::AxisConfig axis;
};
struct Lc57VelocityResult {
    MotorControlRS::Lichuan_LC57BK_RS485::VelocityContext velocity;
    Rtu::Outcome ownerOutcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    bool stale = false, stopRequired = false;
    bool normalStopMayHaveTransmitted = false;
    uint32_t interruptingStopId = 0, settledStopId = 0, recoveryOperationId = 0, recoveryBindingGeneration = 0;
    uint64_t recoveryId = 0;
    Rtu::RecoveryResult recovery;
    bool stopBeforeRecoveryKnown = false;
    Rtu::Outcome stopBeforeRecoveryOutcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason stopBeforeRecoveryReason = Rtu::Reason::NONE;
};

enum class Lc57SettingsKind : uint8_t { SEGMENT, SEGMENT_INPUT, NATIVE, ADDRESS, PERSISTENCE };
struct Lc57SettingsCommand {
    Lc57SettingsKind kind = Lc57SettingsKind::SEGMENT;
    MotorControlRS::Lichuan_LC57BK_RS485::SettingsPrerequisites facts;
    MotorControlRS::Lichuan_LC57BK_RS485::SegmentCandidate segment;
    MotorControlRS::Lichuan_LC57BK_RS485::NativeSettingRequest native;
    MotorControlRS::Lichuan_LC57BK_RS485::AddressChange addressChange;
    MotorControlRS::Lichuan_LC57BK_RS485::PersistenceRequest persistence;
    uint64_t addressBudgetUs = 0;
    MotorControlRS::Lichuan_LC57BK_RS485::InputTerminal terminal =
        MotorControlRS::Lichuan_LC57BK_RS485::InputTerminal::DI1;
    MotorControlRS::Lichuan_LC57BK_RS485::InputFunction function =
        MotorControlRS::Lichuan_LC57BK_RS485::InputFunction::UNKNOWN;
    uint16_t expectedPrevious = 0;
};
struct Lc57SettingsResult {
    MotorControlRS::Lichuan_LC57BK_RS485::SettingsContext settings;
    Lc57SettingsKind kind = Lc57SettingsKind::SEGMENT;
    MotorControlRS::Lichuan_LC57BK_RS485::NativeSetting field =
        MotorControlRS::Lichuan_LC57BK_RS485::NativeSetting::COUNT;
    Rtu::Outcome ownerOutcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    uint32_t interruptingStopId = 0, configurationGenerationAfter = 0, coordinateGenerationAfter = 0;
    uint32_t backupSource = 0;
    uint32_t requestedConfigurationGeneration = 0, requestedCoordinateGeneration = 0;
    bool stale = false;
};

struct Lc57HomeCommand {
    MotorControlRS::Lichuan_LC57BK_RS485::HomeCommand home;
    MotorControlRS::Lichuan_LC57BK_RS485::HomePrerequisites facts;
};
struct Lc57HomeResult {
    MotorControlRS::Lichuan_LC57BK_RS485::HomeContext home;
    Rtu::Outcome ownerOutcome = Rtu::Outcome::TRANSPORT;
    Rtu::Reason reason = Rtu::Reason::NONE;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    uint32_t interruptingStopId = 0, settledStopId = 0, coordinateGenerationAfter = 0, configurationGenerationAfter = 0;
    bool stale = false, coordinateInvalidated = false, stopRequired = false;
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
