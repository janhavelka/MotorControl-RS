/** @file Actions.h
 * @brief Bounded LC57BK actions and retained wire evidence.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/ActionOperation.h"
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Reads.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

constexpr uint8_t ACTION_MAX_STEPS = 5;

struct ActionCapabilities {
    bool emergencyStop = true; ///< Control word 0x40. Drive remains enabled according to the manual.
    bool alarmReset = true; ///< Writes PA_008 to 0 then 1. Holding torque may be lost.
    bool clearPosition = true; ///< Explicitly requested device zero with a stationary fact.
    bool normalStop = true; ///< Only a caller-owned active jog with no prior stop transmission.
    bool enable = false, release = false;
    bool observedStop = false, deviceQueueGuarantee = false;
    bool pause = true, resume = false;
};
ActionCapabilities actionCapabilities() noexcept;

struct ActionBinding {
    ReadBinding read;
    uint32_t coordinateGeneration = 0;
};
enum class NativeActionKind : uint8_t { COMMON, PAUSE };
/** Host ownership of a possible native 0x38/0x58 jog. The owner must exclude
 * overlapping normal stops and retain uncertain start/stop disposition. */
struct JogOwnership {
    ActionBinding binding;
    uint32_t operationId = 0;
    uint16_t startWord = 0;
    bool mayBeActive = false, stopMayHaveTransmitted = false;
};
struct PreparedAction {
    ActionBinding binding;
    uint32_t operationId = 0;
    uint8_t step = 0;
    uint16_t reg = 0, value = 0;
    bool write = false, urgent = false;
    uint64_t deadlineUs = 0, dispatchDeadlineUs = 0;
    uint8_t bytes[8] = {};
    std::size_t length = 0;
};
struct ActionResponse {
    ActionEvent wire;
    uint32_t configurationGeneration = 0, coordinateGeneration = 0;
    bool cancelContinuation = false; ///< Settle this event and preserve execution before ending locally.
};
struct ActionStepObservation {
    uint16_t reg = 0, value = 0;
    bool write = false;
    ReadEventKind event = ReadEventKind::FRAME;
    uint8_t raw[8] = {};
    std::size_t length = 0, receivedLength = 0, txAccepted = 0;
    uint64_t earliestUs = 0, latestUs = 0, deliveredUs = 0;
    int32_t transportDetail = 0;
    bool qualified = false, responseConfirmed = false, txComplete = false, executionUnknown = false;
    Status status;
    FrameError frameError = FrameError::NONE;
    ActionExecution execution = ActionExecution::NOT_TRANSMITTED;
};
struct ActionContext {
    ActionBinding binding;
    uint32_t operationId = 0;
    ActionKind kind = ActionKind::STOP;
    NativeActionKind nativeAction = NativeActionKind::COMMON; ///< kind applies to COMMON only.
    uint16_t controlWord = 0;
    uint32_t ownedJogOperationId = 0;
    uint64_t servicedUs = 0, deadlineUs = 0, dispatchDeadlineUs = 0;
    uint8_t step = 0, acknowledgedWrites = 0;
    bool allowEnableChange = false, observeAlarm = false;
    bool defaultEnableKnown = false, clearOnEnableKnown = false;
    uint16_t rawDefaultEnable = 0, rawClearOnEnable = 0;
    bool postResetAlarmKnown = false, postResetAlarm = false;
    uint16_t rawPostResetStatus = 0;
    bool coordinateMayHaveChanged = false;
    ActionState state = ActionState::EMPTY;
    ActionOutcome outcome = ActionOutcome::NONE;
    ActionExecution execution = ActionExecution::NOT_TRANSMITTED;
    ActionCompletion completion = ActionCompletion::NOT_OBSERVED;
    Status status;
    ActionStepObservation observations[ACTION_MAX_STEPS];
};

/** Prepare only PROFILE_EMERGENCY with unspecified device-queue semantics. */
Status prepareStop(ActionContext&, const ActionBinding&, uint32_t operationId, const StopPolicy&,
                   uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Prepare 0x00 only for a matching, owned native jog. No queue guarantee. */
Status prepareJogStop(ActionContext&, const ActionBinding&, uint32_t operationId, const StopPolicy&,
                      const JogOwnership&, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Explicit native 0x80 command. Acknowledgement neither observes stopped nor
 * establishes a resume encoding. The caller retains the interrupted operation. */
Status preparePause(ActionContext&, const ActionBinding&, uint32_t operationId,
                    uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Read both enable-related words, then send ordered FC06 writes only after the
 * settings checks pass. An optional matching status declaration enables one
 * post-reset alarm sample. The sample reports the current alarm level.
 */
Status prepareAlarmReset(ActionContext&, const ActionBinding&, uint32_t operationId,
                         bool allowEnableChange, uint64_t nowUs, uint64_t deadlineUs,
                         const ReadQualification* = nullptr) noexcept;
/** Require stationary evidence. The owner must enforce the yielded dispatch
 * deadline and revoke the reference when the settled result reports possible change.
 */
Status prepareClearPosition(ActionContext&, const ActionBinding&, uint32_t operationId,
                             const ReadQualification&, uint64_t nowUs, uint64_t deadlineUs,
                             uint64_t maximumAgeUs = 0) noexcept;
/** Preparations and nextAction preserve output on error. */
Status nextAction(const ActionContext&, uint64_t nowUs, PreparedAction&) noexcept;
/** Correlate and consume one settled event. Invalid events preserve context.
 * A checked echo with unconfirmed provenance keeps execution unknown.
 */
Status advanceAction(ActionContext&, const ActionResponse&, uint64_t nowUs) noexcept;

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
