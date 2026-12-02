/** @file Actions.h
 * @brief Explicit TL57 actions with a single write and checked state observations.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/ActionOperation.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Reads.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {

enum class ActionPhase : uint8_t { PRECONDITION, WRITE, OBSERVE };
struct PreparedAction {
    uint16_t reg = 0, value = 0, count = 0;
    bool write = false;
    uint8_t bytes[8] = {};
    std::size_t length = 0;
};
struct ActionResponse {
    ReadBinding binding;
    ActionEvent wire;
    bool cancelContinuation = false; ///< Settle any transmitted frame before cancelling unsent work.
};
template<std::size_t Capacity>
struct WireObservation {
    uint16_t reg = 0, value = 0;
    bool write = false;
    ReadEventKind event = ReadEventKind::FRAME;
    uint8_t raw[Capacity] = {};
    std::size_t length = 0, receivedLength = 0, txAccepted = 0;
    uint64_t earliestUs = 0, latestUs = 0, deliveredUs = 0;
    int32_t transportDetail = 0;
    bool qualified = false, responseConfirmed = false, txComplete = false, executionUnknown = false;
    Status status;
};
using ActionStepObservation = WireObservation<19>;
struct ActionContext {
    ReadBinding binding;
    ActionRequest request;
    uint16_t reg = 0, value = 0;
    uint32_t operationId = 0;
    uint64_t servicedUs = 0, deadlineUs = 0;
    ActionPhase phase = ActionPhase::WRITE;
    ActionState state = ActionState::EMPTY;
    ActionOutcome outcome = ActionOutcome::NONE;
    ActionExecution execution = ActionExecution::NOT_TRANSMITTED;
    ActionCompletion completion = ActionCompletion::NOT_OBSERVED;
    Status status;
    uint8_t attempts = 0;
    ActionStepObservation steps[3];
    StateObservation observed; ///< Last checked state, with acquisition bounds and raw bit 4.
};
/** A zero-position request requires explicit qualification (including exclusion of
 * external triggers until the write settles) and a checked stationary pre-read.
 * The caller bounds this qualification by deadlineUs and arbitrates the axis.
 */
Status prepareAction(ActionContext&, const ReadBinding&, const ActionRequest&, uint32_t operationId,
                     uint64_t nowUs, uint64_t deadlineUs) noexcept;
Status nextAction(const ActionContext&, uint64_t nowUs, PreparedAction&) noexcept;
/** Consume one correlated event. One post-write sample can establish observed
 * completion. An unmet predicate leaves the physical outcome unresolved.
 */
Status advanceAction(ActionContext&, const ActionResponse&, uint64_t nowUs) noexcept;
}} // namespace MotorControlRS::Lichuan_TL57_RS485
