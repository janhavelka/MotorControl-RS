// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Actions.h"
#include "ActionEvidence.h"
#include "../../ProbeEvidence.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {
namespace {
constexpr uint16_t CONTROL_WORD = 0x2402;
constexpr uint16_t ENABLE_SETTING = 0x0008;
constexpr uint16_t CLEAR_ON_ENABLE = 0x001E;
constexpr uint16_t EMERGENCY_STOP = 0x0040;
constexpr uint16_t ZERO_POSITION = 0x0021;
constexpr uint16_t PAUSE = 0x0080;
constexpr uint8_t REQUEST_BYTES = 8;

struct Step { uint16_t reg, value; bool write; };
constexpr Step RESET[] = {{ENABLE_SETTING, 0, false}, {CLEAR_ON_ENABLE, 0, false},
                          {ENABLE_SETTING, 0, true}, {ENABLE_SETTING, 1, true}, {STATUS_WORD, 0, false}};
static_assert(sizeof(RESET) / sizeof(*RESET) == ACTION_MAX_STEPS, "reset plan bound");

Status invalid(ActionError error, const char* message) {
    return Status(Err::INVALID_CONFIG, static_cast<int32_t>(error), message);
}
Status unsupported(const char* message) {
    return Status(Err::UNSUPPORTED, static_cast<int32_t>(ActionError::UNSUPPORTED_POLICY), message);
}
Status failure(ActionError error, const char* message) {
    return Status(Err::ILLEGAL_VALUE, static_cast<int32_t>(error), message);
}
uint8_t stepCount(const ActionContext& context) {
    if (context.nativeAction == NativeActionKind::PAUSE) return 1;
    if (context.kind == ActionKind::CLEAR_ALARM) return context.observeAlarm ? ACTION_MAX_STEPS : ACTION_MAX_STEPS - 1;
    return context.kind == ActionKind::STOP || context.kind == ActionKind::CLEAR_POSITION ? 1 : 0;
}
Step stepFor(const ActionContext& context) {
    if (context.nativeAction == NativeActionKind::COMMON && context.kind == ActionKind::CLEAR_ALARM) return RESET[context.step];
    return {CONTROL_WORD, context.controlWord, true};
}
Status prepare(ActionContext& context, const ActionBinding& binding, uint32_t operation,
               ActionKind kind, uint64_t nowUs, uint64_t deadlineUs) {
    const auto status = validateReadBinding(binding.read);
    if (!status) return status;
    if (!binding.coordinateGeneration) return invalid(ActionError::INVALID_TARGET, "zero coordinate generation");
    if (!operation) return invalid(ActionError::INVALID_OPERATION, "zero action operation id");
    if (deadlineUs <= nowUs) return invalid(ActionError::INVALID_DEADLINE, "expired LC57BK action deadline");
    context.binding = binding; context.operationId = operation; context.kind = kind;
    context.servicedUs = nowUs; context.deadlineUs = context.dispatchDeadlineUs = deadlineUs;
    context.state = ActionState::ACTIVE;
    return Ok();
}
Status finish(ActionContext& context, ActionOutcome outcome, Status status) {
    context.status = status; context.outcome = outcome;
    context.state = outcome == ActionOutcome::ACKNOWLEDGED ? ActionState::SUCCEEDED : ActionState::FAILED;
    return Ok();
}
} // namespace

ActionCapabilities actionCapabilities() noexcept { return ActionCapabilities(); }

Status prepareStop(ActionContext& output, const ActionBinding& binding, uint32_t operation,
                   const StopPolicy& policy, uint64_t nowUs, uint64_t deadlineUs) noexcept {
    if (policy.behavior != StopBehavior::PROFILE_EMERGENCY ||
        policy.deviceQueue != DeviceQueue::UNSPECIFIED || policy.customDeceleration)
        return unsupported("LC57BK stage supports the profile emergency command with unspecified device queue");
    ActionContext next;
    const auto result = prepare(next, binding, operation, ActionKind::STOP, nowUs, deadlineUs);
    if (result) { next.controlWord = EMERGENCY_STOP; output = next; }
    return result;
}
Status prepareJogStop(ActionContext& output, const ActionBinding& binding, uint32_t operation, const StopPolicy& policy,
                      const JogOwnership& jog, uint64_t nowUs, uint64_t deadlineUs) noexcept {
    if (policy.behavior != StopBehavior::PROFILE_NORMAL || policy.deviceQueue != DeviceQueue::UNSPECIFIED || policy.customDeceleration)
        return unsupported("LC57BK normal jog stop requires unspecified device queue");
    if (!jog.operationId || jog.operationId == operation || !jog.mayBeActive || jog.stopMayHaveTransmitted ||
        (jog.startWord != 0x38 && jog.startWord != 0x58) || !sameReadBinding(binding.read, jog.binding.read) ||
        binding.coordinateGeneration != jog.binding.coordinateGeneration)
        return unsupported("LC57BK normal stop requires a matching owned jog without a transmitted stop");
    ActionContext next;
    const auto result = prepare(next, binding, operation, ActionKind::STOP, nowUs, deadlineUs);
    if (result) { next.ownedJogOperationId = jog.operationId; output = next; }
    return result;
}
Status preparePause(ActionContext& output, const ActionBinding& binding, uint32_t operation,
                    uint64_t nowUs, uint64_t deadlineUs) noexcept {
    ActionContext next;
    const auto result = prepare(next, binding, operation, ActionKind::ENABLE, nowUs, deadlineUs);
    if (result) { next.nativeAction = NativeActionKind::PAUSE; next.controlWord = PAUSE; output = next; }
    return result;
}
Status prepareAlarmReset(ActionContext& output, const ActionBinding& binding, uint32_t operation,
                         bool allowEnableChange, uint64_t nowUs, uint64_t deadlineUs,
                         const ReadQualification* facts) noexcept {
    ActionContext next;
    const auto result = prepare(next, binding, operation, ActionKind::CLEAR_ALARM, nowUs, deadlineUs);
    if (!result) return result;
    if (facts && !sameReadBinding(facts->binding, binding.read))
        return invalid(ActionError::WRONG_CORRELATION, "reset qualification belongs to another binding");
    next.allowEnableChange = allowEnableChange;
    next.observeAlarm = facts && facts->statusWordQualified;
    output = next;
    return Ok();
}
Status prepareClearPosition(ActionContext& output, const ActionBinding& binding, uint32_t operation,
                             const ReadQualification& facts, uint64_t nowUs, uint64_t deadlineUs,
                             uint64_t maximumAgeUs) noexcept {
    ActionContext next;
    const auto result = prepare(next, binding, operation, ActionKind::CLEAR_POSITION, nowUs, deadlineUs);
    if (!result) return result;
    if (binding.coordinateGeneration == UINT32_MAX)
        return invalid(ActionError::INVALID_TARGET, "coordinate generation exhausted");
    if (!stationaryEvidence(facts, binding.read, nowUs, maximumAgeUs))
        return invalid(ActionError::INVALID_POLICY, "position zero requires current stationary evidence");
    const uint64_t expiry = evidenceAgeDeadline(facts.stationaryObservedUs, maximumAgeUs);
    if (expiry < next.dispatchDeadlineUs) next.dispatchDeadlineUs = expiry;
    next.controlWord = ZERO_POSITION;
    output = next;
    return Ok();
}
Status nextAction(const ActionContext& context, uint64_t nowUs, PreparedAction& output) noexcept {
    if (context.state != ActionState::ACTIVE || context.step >= stepCount(context))
        return invalid(ActionError::INVALID_STATE, "LC57BK action is not active");
    if (nowUs < context.servicedUs) return invalid(ActionError::CLOCK_ERROR, "action clock moved backwards");
    if (nowUs >= context.dispatchDeadlineUs) return failure(ActionError::DEADLINE_EXPIRED, "LC57BK dispatch deadline expired");
    const auto step = stepFor(context);
    PreparedAction work;
    work.binding = context.binding; work.operationId = context.operationId; work.step = context.step;
    work.reg = step.reg; work.value = step.value; work.write = step.write; work.urgent = context.kind == ActionKind::STOP;
    work.deadlineUs = context.deadlineUs; work.dispatchDeadlineUs = context.dispatchDeadlineUs;
    work.length = step.write ?
        buildWriteSingleRegister(context.binding.read.target.address, step.reg, step.value, SingleWrite::ACTION,
                                 work.bytes, sizeof(work.bytes)) :
        buildReadRegisters(context.binding.read.target.address, step.reg, 1, work.bytes, sizeof(work.bytes));
    if (!work.length) return invalid(ActionError::INVALID_STATE, "invalid reviewed LC57BK action step");
    output = work;
    return Ok();
}
Status advanceAction(ActionContext& context, const ActionResponse& response, uint64_t nowUs) noexcept {
    if (context.state != ActionState::ACTIVE || context.step >= stepCount(context))
        return invalid(ActionError::INVALID_STATE, "LC57BK action is not active");
    if (response.configurationGeneration != context.binding.read.configurationGeneration ||
        response.coordinateGeneration != context.binding.coordinateGeneration)
        return invalid(ActionError::WRONG_CORRELATION, "LC57BK action generation differs");
    const auto& supplied = response.wire;
    const auto& event = supplied.transport;
    const Status envelope = ProbeDetail::checkReadEvent(context.binding.read.target, context.operationId, context.step,
        context.servicedUs, context.dispatchDeadlineUs, REQUEST_BYTES, event, nowUs);
    if (!envelope) return envelope;
    const bool frame = event.kind == ReadEventKind::FRAME;
    if ((supplied.txComplete && event.txAccepted != REQUEST_BYTES) ||
        (supplied.responseConfirmed && (!frame || !event.qualified || !supplied.txComplete)))
        return invalid(ActionError::INVALID_EVENT, "invalid action transport evidence");
    const auto step = stepFor(context);
    auto evidence = Detail::actionEvidence(step.reg, step.value, step.write, supplied, nowUs);
    uint16_t word = 0;
    if (frame) {
        std::size_t count = 0;
        const uint8_t address = context.binding.read.target.address;
        evidence.status = step.write ?
            parseWriteSingleRegister(event.frame, event.length, address, step.reg, step.value, SingleWrite::ACTION, &evidence.frameError) :
            parseRegisters(event.frame, event.length, address, step.reg, 1, &word, 1, count, &evidence.frameError);
    } else if (event.kind == ReadEventKind::CANCEL)
        evidence.status = failure(ActionError::CANCELLED, "action locally cancelled");
    else if (event.kind == ReadEventKind::DEADLINE)
        evidence.status = failure(ActionError::DEADLINE_EXPIRED, "action deadline expired");
    else evidence.status = failure(ActionError::TRANSPORT_FAILURE, "action transport failed");
    const bool onTime = event.qualified && event.latestUs <= context.deadlineUs;
    const bool confirmed = frame && onTime && supplied.responseConfirmed && !event.executionUnknown;
    if (step.write) {
        evidence.execution = Detail::writeExecution(evidence, confirmed);
        if (evidence.execution != ActionExecution::NOT_TRANSMITTED) context.execution = evidence.execution;
        if (evidence.execution == ActionExecution::ACKNOWLEDGED) ++context.acknowledgedWrites;
        // A rejected second write cannot undo the acknowledged enable-setting change.
        if (context.kind == ActionKind::CLEAR_ALARM && context.acknowledgedWrites == 1)
            context.execution = ActionExecution::UNKNOWN;
        if (context.kind == ActionKind::CLEAR_POSITION)
            context.coordinateMayHaveChanged = evidence.execution == ActionExecution::ACKNOWLEDGED ||
                evidence.execution == ActionExecution::UNKNOWN;
    }
    context.observations[context.step] = evidence;
    context.servicedUs = nowUs;
    if (confirmed && evidence.status && !step.write) {
        if (step.reg == ENABLE_SETTING) { context.rawDefaultEnable = word; context.defaultEnableKnown = true; }
        else if (step.reg == CLEAR_ON_ENABLE) { context.rawClearOnEnable = word; context.clearOnEnableKnown = true; }
        else {
            context.rawPostResetStatus = word; context.postResetAlarmKnown = true;
            context.postResetAlarm = (word & STATUS_ALARM_MASK) != 0;
        }
    }
    if (event.kind == ReadEventKind::CANCEL || response.cancelContinuation)
        return finish(context, ActionOutcome::CANCELLED, failure(ActionError::CANCELLED, "action locally cancelled"));
    if (event.kind == ReadEventKind::DEADLINE || (frame && event.qualified && !onTime))
        return finish(context, ActionOutcome::DEADLINE, failure(ActionError::DEADLINE_EXPIRED, "action deadline expired"));
    if (!frame) return finish(context, ActionOutcome::TRANSPORT_ERROR,
                              failure(ActionError::TRANSPORT_FAILURE, "action transport failed"));
    if (!event.qualified) return finish(context, ActionOutcome::TIMING_UNQUALIFIED,
                                        failure(ActionError::TIMING_UNQUALIFIED, "action closure timing is unqualified"));
    if (!evidence.status) return finish(context, ActionOutcome::REPLY_ERROR, evidence.status);
    if (!confirmed) return finish(context, ActionOutcome::UNCONFIRMED_RESPONSE,
                                  failure(ActionError::UNCONFIRMED_RESPONSE, "action response source is unconfirmed"));
    if (context.kind == ActionKind::CLEAR_ALARM && context.step == 1 &&
        (context.rawDefaultEnable > 1 || context.rawClearOnEnable > 1 ||
         (context.rawDefaultEnable == 0 && !context.allowEnableChange)))
        return finish(context, ActionOutcome::REPLY_ERROR, unsupported("reset settings unknown or ending enable change refused"));
    if (++context.step == stepCount(context)) return finish(context, ActionOutcome::ACKNOWLEDGED, Ok());
    if (nowUs >= context.deadlineUs) return finish(context, ActionOutcome::DEADLINE,
        failure(ActionError::DEADLINE_EXPIRED, "action budget exhausted before the next step"));
    return Ok();
}

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
