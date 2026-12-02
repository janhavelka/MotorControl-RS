// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Actions.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Discovery.h"
#include "Binding.h"
#include "../../ActionEvidence.h"
#include "../../ProbeEvidence.h"
#include "../../rtu/Frame.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {
namespace {
Status error(ActionError reason, const char* message, Err code = Err::INVALID_CONFIG) {
    return Status(code, static_cast<int32_t>(reason), message);
}
void finish(ActionContext& a, ActionOutcome outcome, Status status) {
    a.status = status;
    a.state = status ? ActionState::SUCCEEDED : ActionState::FAILED;
    a.outcome = outcome;
}
bool observedEffect(ActionKind kind, const StateObservation& s) {
    switch (kind) {
    case ActionKind::ENABLE: return s.flags.enabled;
    case ActionKind::RELEASE: return !s.flags.enabled;
    case ActionKind::CLEAR_ALARM: return !s.flags.fault && s.rawAlarm == 0;
    case ActionKind::CLEAR_POSITION: return s.rawPosition == 0 && !s.flags.running && s.speedRpm == 0;
    case ActionKind::STOP: return !s.flags.running && s.speedRpm == 0;
    }
    return false;
}
}
Status prepareAction(ActionContext& output, const ReadBinding& binding, const ActionRequest& request,
                     uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept {
    if (!Detail::validBinding(binding)) return error(ActionError::INVALID_TARGET, "invalid TL57 action binding");
    if (!operationId) return error(ActionError::INVALID_OPERATION, "missing action id");
    if (deadlineUs <= nowUs) return error(ActionError::INVALID_DEADLINE, "expired action deadline");
    ActionContext a;
    a.reg = 0x004F;
    switch (request.kind) {
    case ActionKind::ENABLE: a.value = 0x0500; break;
    case ActionKind::RELEASE: a.value = 0x0600; break;
    case ActionKind::CLEAR_ALARM: a.value = 0x0300; break;
    case ActionKind::CLEAR_POSITION:
        if (request.devicePosition || !request.positionClearQualified)
            return error(ActionError::INVALID_POLICY, "position zero requires explicit qualification");
        a.phase = ActionPhase::PRECONDITION;
        a.value = 0x0400;
        break;
    case ActionKind::STOP:
        if (request.stop.customDeceleration || request.stop.deviceQueue != DeviceQueue::UNSPECIFIED ||
            (request.stop.behavior != StopBehavior::PROFILE_NORMAL && request.stop.behavior != StopBehavior::PROFILE_EMERGENCY))
            return error(ActionError::UNSUPPORTED_POLICY, "unsupported TL57 stop policy", Err::UNSUPPORTED);
        a.reg = 0x004E;
        a.value = request.stop.behavior == StopBehavior::PROFILE_NORMAL ? 0x0020 : 0x0040;
        break;
    default: return error(ActionError::INVALID_OPERATION, "unknown TL57 action");
    }
    a.binding = binding; a.request = request; a.operationId = operationId;
    a.servicedUs = nowUs; a.deadlineUs = deadlineUs; a.state = ActionState::ACTIVE;
    output = a;
    return Ok();
}

Status nextAction(const ActionContext& a, uint64_t nowUs, PreparedAction& output) noexcept {
    if (a.state != ActionState::ACTIVE) return error(ActionError::INVALID_STATE, "action has no pending work");
    if (nowUs < a.servicedUs) return error(ActionError::CLOCK_ERROR, "action clock moved backwards");
    if (nowUs >= a.deadlineUs) return error(ActionError::DEADLINE_EXPIRED, "action deadline expired");
    PreparedAction work;
    work.write = a.phase == ActionPhase::WRITE;
    work.reg = work.write ? a.reg : 4;
    work.count = work.write ? 1 : 7;
    work.value = work.write ? a.value : 0;
    const auto address = a.binding.target.address;
    work.length = work.write ? buildWriteSingleRegister({address, work.reg, work.value, SingleWrite::ACTION},
        work.bytes, sizeof(work.bytes)) : buildReadRegisters({address, work.reg, work.count}, work.bytes, sizeof(work.bytes));
    if (!work.length) return error(ActionError::INVALID_STATE, "invalid action step");
    output = work;
    return Ok();
}

Status advanceAction(ActionContext& a, const ActionResponse& response, uint64_t nowUs) noexcept {
    if (a.state != ActionState::ACTIVE || a.attempts >= 3)
        return error(ActionError::INVALID_STATE, "action has no pending step");
    if (!sameReadBinding(a.binding, response.binding))
        return error(ActionError::WRONG_CORRELATION, "action binding changed");
    const auto& wire = response.wire;
    const auto& e = wire.transport;
    const Status envelope = ProbeDetail::checkReadEvent<ActionError>(a.binding.target, a.operationId, a.attempts,
        a.servicedUs, a.deadlineUs, 8, e, nowUs);
    if (!envelope) return envelope;
    if ((wire.txComplete && e.txAccepted != 8) || (wire.responseConfirmed && (!e.qualified || !wire.txComplete)) ||
        (e.frame && Rtu::overlaps(e.frame, e.length, &a, sizeof(a))))
        return error(ActionError::INVALID_EVENT, "invalid action evidence");

    const bool write = a.phase == ActionPhase::WRITE;
    auto& seen = a.steps[a.attempts++];
    seen.reg = write ? a.reg : 4; seen.value = write ? a.value : 0; seen.write = write;
    ActionDetail::copy(seen, wire, nowUs);
    // A reply acquired at the boundary of the preceding frame cannot prove a later state.
    const bool ordered = a.attempts == 1 || e.earliestUs > a.steps[a.attempts - 2].latestUs;
    const bool onTime = e.latestUs <= a.deadlineUs;
    const bool confirmed = e.kind == ReadEventKind::FRAME && e.qualified && wire.responseConfirmed &&
        !e.executionUnknown && ordered && onTime;
    ActionOutcome outcome = ActionOutcome::REPLY_ERROR;
    const auto address = a.binding.target.address;
    if (e.kind == ReadEventKind::FRAME) {
        uint16_t words[7];
        std::size_t count = 0;
        seen.status = write ? parseWriteSingleRegister(e.frame, e.length, {address, a.reg, a.value, SingleWrite::ACTION}) :
            parseRegisters(e.frame, e.length, {address, 4, 7}, words, 7, count);
        if (!write && confirmed && seen.status) {
            a.observed.binding = a.binding; a.observed.operationId = a.operationId;
            a.observed.earliestUs = e.earliestUs; a.observed.latestUs = e.latestUs;
            seen.status = Detail::decodeState(words, a.observed);
        }
    }
    if (write) a.execution = ActionDetail::writeExecution(seen, confirmed, isDocumentedRejection);
    a.servicedUs = nowUs;
    Status status = seen.status;
    if (response.cancelContinuation || e.kind == ReadEventKind::CANCEL) {
        outcome = ActionOutcome::CANCELLED; status = error(ActionError::CANCELLED, "action cancelled");
    } else if (e.kind == ReadEventKind::DEADLINE || !onTime || nowUs >= a.deadlineUs) {
        outcome = ActionOutcome::DEADLINE; status = error(ActionError::DEADLINE_EXPIRED, "action deadline expired");
    } else if (e.kind == ReadEventKind::TRANSPORT_FAILURE) {
        outcome = ActionOutcome::TRANSPORT_ERROR; status = error(ActionError::TRANSPORT_FAILURE, "action transport failed");
    } else if (!e.qualified || !ordered) {
        outcome = ActionOutcome::TIMING_UNQUALIFIED; status = error(ActionError::TIMING_UNQUALIFIED, "uncertain action timing");
    } else if (!confirmed) {
        outcome = ActionOutcome::UNCONFIRMED_RESPONSE;
        status = error(ActionError::UNCONFIRMED_RESPONSE, "uncertain action reply origin or execution");
    }
    if (!status) {
        finish(a, outcome, status);
    } else if (write) {
        a.phase = ActionPhase::OBSERVE;
    } else if (a.phase == ActionPhase::PRECONDITION &&
               stationaryEvidence(a.observed, a.binding, nowUs, a.deadlineUs - a.observed.earliestUs)) {
        a.phase = ActionPhase::WRITE;
    } else if (a.phase == ActionPhase::OBSERVE && observedEffect(a.request.kind, a.observed)) {
        a.completion = ActionCompletion::OBSERVED;
        finish(a, ActionOutcome::OBSERVED, Ok());
    } else {
        finish(a, ActionOutcome::OBSERVATION_LIMIT, error(ActionError::OBSERVATION_LIMIT, "state predicate not observed"));
    }
    return Ok();
}
}}
