// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Velocity.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Discovery.h"
#include "Binding.h"
#include "../../ActionEvidence.h"
#include "../../ProbeEvidence.h"
#include <algorithm>
#include <cmath>
#include <new>

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {
namespace {
Status error(VelocityError why, const char* text, Err code = Err::INVALID_CONFIG) {
    return Status(code, static_cast<int32_t>(why), text);
}
// setup[] holds one evidence slot per phase up to the START write.
constexpr unsigned START_STEP = static_cast<unsigned>(JogPhase::START);
static_assert(START_STEP + 1 == sizeof(JogContext::setup) / sizeof(JogContext::setup[0]), "one setup slot per phase");

void failRun(JogContext& j, ActionOutcome outcome, Status status) {
    if (j.status) { j.outcome = outcome; j.status = status; }
    if (j.needsStop && outcome != ActionOutcome::CANCELLED) {
        j.phase = JogPhase::STOP;
        j.eligibleUs = j.servicedUs;
    } else j.state = ActionState::FAILED;
}
void finishStop(JogContext& j) {
    if (j.stop.completion == ActionCompletion::OBSERVED) j.needsStop = false;
    if (j.status && !j.stop.status) { j.status = j.stop.status; j.outcome = j.stop.outcome; }
    if (j.status && !j.runningObserved) {
        j.status = error(VelocityError::ACTIVITY_NOT_OBSERVED,"requested JOG direction was not observed");
        j.outcome = ActionOutcome::OBSERVATION_LIMIT;
    }
    j.state = j.status ? ActionState::SUCCEEDED : ActionState::FAILED;
    if (j.status) j.outcome = ActionOutcome::OBSERVED;
}
PreparedAction workFor(const JogContext& j) {
    PreparedAction w;
    const auto phase = j.phase;
    const uint8_t address = j.binding.target.address;
    w.count = 1;
    if (phase == JogPhase::VERIFY || phase == JogPhase::READY || phase == JogPhase::POLL) {
        w.reg = phase == JogPhase::VERIFY ? Detail::JOG_SPEED : Detail::STATE_FIRST;
        w.count = phase == JogPhase::VERIFY ? Detail::JOG_WORDS : Detail::STATE_WORDS;
        w.length = buildReadRegisters({address,w.reg,w.count},w.bytes,sizeof(w.bytes));
    } else {
        w.write = true;
        switch (phase) {
        case JogPhase::SPEED: w.reg=Detail::JOG_SPEED; w.value=static_cast<uint16_t>(j.command.rpm); break;
        case JogPhase::ACCEL: w.reg=Detail::JOG_ACCELERATION; w.value=j.command.accelerationMs; break;
        case JogPhase::DECEL: w.reg=Detail::JOG_DECELERATION; w.value=j.command.decelerationMs; break;
        case JogPhase::START: w.reg=Detail::CONTROL_WORD; w.value=Detail::CONTROL_JOG; break;
        default: return w;
        }
        w.length = buildWriteSingleRegister({address,w.reg,w.value,phase == JogPhase::START ?
            SingleWrite::ACTION : SingleWrite::SETTING},w.bytes,sizeof(w.bytes));
    }
    return w;
}
bool limits(const StateObservation& s) { return s.flags.negativeSoftLimit || s.flags.positiveSoftLimit; }
}
Status prepareJog(JogContext& out, const JogCommand& cmd, const JogPrerequisites& facts, const JogTiming& timing,
                  uint32_t id, uint64_t now, uint64_t deadline) noexcept {
    if (out.state == ActionState::ACTIVE || out.needsStop)
        return error(VelocityError::INVALID_STATE,"previous JOG still owns this context");
    if (!facts.externalTriggersInhibited || limits(facts.stationary) ||
        !stationaryEvidence(facts.stationary,facts.binding,now,facts.maximumAgeUs))
        return error(VelocityError::READINESS,"fresh stationary state and inhibited triggers required");
    if (!cmd.rpm) return error(VelocityError::ZERO_SPEED,"zero JOG speed unsupported");
    if (!facts.maximumRpm || facts.maximumRpm > 3000 || cmd.rpm > facts.maximumRpm || cmd.rpm < -int(facts.maximumRpm) ||
        !facts.minimumRampMs || cmd.accelerationMs < facts.minimumRampMs || cmd.decelerationMs < facts.minimumRampMs ||
        cmd.accelerationMs > 2000 || cmd.decelerationMs > 2000)
        return error(VelocityError::INVALID_REQUEST,"JOG speed or native ramp outside declared limits");
    if (!timing.pollIntervalUs || !timing.maxPolls || timing.maxPolls > 64 || !timing.stopWindowUs ||
        !cmd.durationUs || cmd.durationUs > uint64_t(timing.pollIntervalUs)*timing.maxPolls ||
        deadline <= now || uint64_t(cmd.durationUs)+timing.stopWindowUs >= deadline-now)
        return error(VelocityError::INVALID_DEADLINE,"invalid finite JOG, stop or wire budget");
    const auto due = now + cmd.durationUs;
    const auto start = std::min(due,Detail::saturatingAdd(facts.stationary.earliestUs,facts.maximumAgeUs));
    if (now >= start) return error(VelocityError::READINESS,"JOG qualification expired");
    ActionRequest request;
    request.kind = ActionKind::STOP; request.stop.behavior = StopBehavior::PROFILE_NORMAL;
    ActionContext stop;
    const auto prepared = prepareAction(stop,facts.binding,request,id,now,deadline);
    if (!prepared) return prepared;
    const JogCommand command = cmd;
    const JogTiming schedule = timing;
    out.~JogContext(); new (&out) JogContext();
    out.stop = stop; out.binding = stop.binding; out.command = command; out.timing = schedule;
    out.servicedUs = out.eligibleUs = now; out.deadlineUs = deadline; out.stopDueUs = due;
    out.stopDispatchDeadlineUs = due + schedule.stopWindowUs; out.startDeadlineUs = start;
    out.operationId = id; out.state = ActionState::ACTIVE;
    return Ok();
}
Status prepareVelocity(JogContext& out, const VelocityRequest& request, const AxisConfig& axis,
        uint16_t accel, uint16_t decel, const JogPrerequisites& facts, const JogTiming& timing,
        uint32_t id, uint64_t now, uint64_t deadline) noexcept {
    if (!ProbeDetail::sameTarget(axis.target,facts.binding.target) || axis.generation != facts.binding.referenceGeneration ||
        request.configurationGeneration != axis.generation)
        return error(VelocityError::STALE_CONFIGURATION,"velocity axis binding differs");
    if (request.stop.behavior != StopBehavior::PROFILE_NORMAL || request.stop.customDeceleration ||
        request.stop.deviceQueue != DeviceQueue::UNSPECIFIED || request.liveUpdate || request.blending || request.jerk != 0)
        return error(VelocityError::UNSUPPORTED_CAPABILITY,"unsupported JOG control",Err::UNSUPPORTED);
    if (request.ramp != VelocityRamp::VERIFIED_CONFIGURED || request.acceleration != 0 || request.deceleration != 0)
        return error(VelocityError::UNRESOLVED_RAMP,"explicit verified native JOG ramps required",Err::UNSUPPORTED);
    PreparedVelocityTarget velocity;
    const auto converted = prepareVelocityTarget(request,axis,velocity);
    if (!converted) return converted;
    const auto& exact = velocity.requestedRpm;
    const int32_t limit = facts.maximumRpm;
    // Adding the uncertainty to the magnitude can round a crossing back to the limit.
    const bool requestedOutside = velocity.exactArithmetic ?
        (exact.integral > limit || exact.integral < -limit ||
         (exact.numerator && (exact.integral == limit || exact.integral == -limit))) :
        velocity.approximationErrorBound > limit - std::fabs(velocity.approximateRequestedRpm);
    if (requestedOutside)
        return error(VelocityError::INVALID_REQUEST,"requested velocity exceeds declared rpm limit");
    JogCommand jog;
    jog.rpm=velocity.nativeRpm; jog.accelerationMs=accel; jog.decelerationMs=decel; jog.durationUs=request.durationUs;
    return prepareJog(out,jog,facts,timing,id,now,deadline);
}
uint64_t jogDispatchDeadline(const JogContext& j) noexcept {
    if (j.phase == JogPhase::STOP)
        return j.stop.phase == ActionPhase::WRITE ? j.stopDispatchDeadlineUs : j.deadlineUs;
    return j.phase == JogPhase::POLL ? j.stopDueUs : j.startDeadlineUs;
}
void serviceJog(JogContext& j, uint64_t now) noexcept {
    if (j.state != ActionState::ACTIVE || now < j.servicedUs) return;
    if (j.phase == JogPhase::POLL && now >= j.stopDueUs) {
        j.phase = JogPhase::STOP; j.eligibleUs = j.stopDueUs;
    }
    if (j.phase == JogPhase::STOP && j.stop.phase == ActionPhase::WRITE && now >= j.stopDispatchDeadlineUs)
        j.serviceMissed = true;
}
Status rebindJogStop(JogContext& j, const ReadTarget& target, uint64_t now) noexcept {
    if (j.state != ActionState::ACTIVE || j.phase != JogPhase::STOP || !j.needsStop || j.stop.attempts ||
        j.stop.binding.target.generation != j.binding.target.generation || target.id != j.binding.target.id ||
        target.address != j.binding.target.address || !target.generation || target.generation != j.binding.target.generation+1 ||
        now < j.servicedUs || now >= j.stopDispatchDeadlineUs)
        return error(VelocityError::STALE_CONFIGURATION,"JOG stop cannot rebind");
    j.stop.binding.target = target;
    j.eligibleUs = std::max(j.eligibleUs,now);
    return Ok();
}
Status nextJog(const JogContext& j, uint64_t now, PreparedAction& output) noexcept {
    if (j.state != ActionState::ACTIVE || now < j.servicedUs || now < j.eligibleUs)
        return error(VelocityError::INVALID_STATE,"JOG step not eligible");
    if (now >= jogDispatchDeadline(j)) return error(VelocityError::DEADLINE_EXPIRED,"JOG dispatch expired");
    if (j.phase == JogPhase::STOP) return nextAction(j.stop,now,output);
    const auto w = workFor(j);
    if (!w.length) return error(VelocityError::INVALID_STATE,"invalid JOG phase");
    output = w;
    return Ok();
}
namespace {
// The stop phase delegates its single write and state check to the action sequence.
Status advanceStop(JogContext& j, const ActionResponse& response, uint64_t now) {
    const auto& e = response.wire.transport;
    auto delegated = response;
    delegated.wire.transport.step = j.stop.attempts;
    // An unsent stop can expire before its independent wire budget.
    if (e.kind == ReadEventKind::DEADLINE && now < j.deadlineUs)
        delegated.wire.transport.kind = ReadEventKind::TRANSPORT_FAILURE;
    if (e.kind == ReadEventKind::FRAME && (e.earliestUs < j.eligibleUs || e.earliestUs <= j.setup[START_STEP].latestUs))
        delegated.wire.responseConfirmed = false;
    const auto settled = advanceAction(j.stop,delegated,now);
    if (!settled) return settled;
    if (e.kind == ReadEventKind::DEADLINE && !e.txAccepted && j.stop.attempts == 1) {
        j.serviceMissed = true; j.stop.outcome = ActionOutcome::DEADLINE;
        j.stop.status = error(VelocityError::SERVICE_MISSED,"JOG stop dispatch window missed");
    }
    ++j.attempts; j.servicedUs = now;
    if (j.stop.state != ActionState::ACTIVE) finishStop(j);
    return Ok();
}
// A checked READY or POLL state sample.
void observeState(JogContext& j, const JogEvidence& seen, const ReadEvent& e,
                  const uint16_t (&words)[Detail::STATE_WORDS], bool poll, uint64_t now) {
    auto& s = j.observed;
    const auto decoded = Detail::sampleState(s,j.binding,j.operationId,e,words);
    if (!decoded) failRun(j,ActionOutcome::REPLY_ERROR,decoded);
    else if (s.flags.fault || s.rawAlarm || limits(s))
        failRun(j,ActionOutcome::REPLY_ERROR,error(limits(s) ? VelocityError::SOFT_LIMIT : VelocityError::DRIVE_FAULT,"JOG fault or limit"));
    else if (!poll) {
        if (s.flags.running || s.speedRpm) failRun(j,ActionOutcome::REPLY_ERROR,error(VelocityError::READINESS,"JOG axis already moving"));
        else j.phase = JogPhase::START;
    } else {
        ++j.polls;
        if (s.speedRpm && (s.speedRpm < 0) != (j.command.rpm < 0))
            failRun(j,ActionOutcome::REPLY_ERROR,error(VelocityError::UNRESOLVED_SIGN,"opposite JOG speed observed"));
        else if (j.runningObserved && !s.flags.running && !s.speedRpm)
            failRun(j,ActionOutcome::REPLY_ERROR,error(VelocityError::STOPPED_EARLY,"JOG stopped before requested stop"));
        else {
            if (s.flags.running && s.speedRpm != 0) {
                j.runningObserved = true;
                j.activity = seen;
            }
            j.eligibleUs = j.polls >= j.timing.maxPolls ? j.stopDueUs :
                std::min(j.stopDueUs,Detail::saturatingAdd(now,j.timing.pollIntervalUs));
        }
    }
}
// Setup writes, verify, ready check, start and polls.
Status advanceRun(JogContext& j, const ActionResponse& response, uint64_t now) {
    const auto& wire = response.wire;
    const auto& e = wire.transport;
    const auto phase = j.phase;
    const auto w = workFor(j);
    if (!w.length) return error(VelocityError::INVALID_STATE,"invalid JOG phase");
    const bool poll = phase == JogPhase::POLL;
    auto& seen = poll ? j.lastPoll : j.setup[static_cast<unsigned>(phase)];
    const uint64_t prior = poll ? (j.polls ? seen.latestUs : j.setup[START_STEP].latestUs) :
        (j.attempts ? j.setup[j.attempts-1].latestUs : 0);
    seen = JogEvidence();
    seen.reg = w.reg; seen.value = w.value; seen.write = w.write;
    ActionDetail::copy(seen,wire,now);
    uint16_t words[Detail::STATE_WORDS] = {}; std::size_t count = 0;
    if (e.kind == ReadEventKind::FRAME) {
        seen.status = w.write ? parseWriteSingleRegister(e.frame,e.length,{j.binding.target.address,w.reg,w.value,
            phase == JogPhase::START ? SingleWrite::ACTION : SingleWrite::SETTING}) :
            parseRegisters(e.frame,e.length,{j.binding.target.address,w.reg,w.count},words,Detail::STATE_WORDS,count);
    }
    const bool confirmed = e.kind == ReadEventKind::FRAME && wire.responseConfirmed && !e.executionUnknown &&
        e.latestUs <= j.deadlineUs && e.earliestUs >= j.eligibleUs && (!j.attempts || e.earliestUs > prior);
    if (w.write) seen.execution = ActionDetail::writeExecution(seen,confirmed,isDocumentedRejection);
    if (phase == JogPhase::START) j.needsStop = seen.execution == ActionExecution::ACKNOWLEDGED || seen.execution == ActionExecution::UNKNOWN;
    ++j.attempts; j.servicedUs = now;
    if (response.cancelContinuation || (e.kind == ReadEventKind::CANCEL && !(poll && now >= j.stopDueUs && !e.txAccepted)))
        failRun(j,ActionOutcome::CANCELLED,error(VelocityError::CANCELLED,"JOG cancelled"));
    else if (poll && now >= j.stopDueUs && !e.txAccepted && (e.kind == ReadEventKind::CANCEL || e.kind == ReadEventKind::DEADLINE))
        serviceJog(j,now);
    else if (now >= j.deadlineUs || e.kind == ReadEventKind::DEADLINE)
        failRun(j,ActionOutcome::DEADLINE,error(VelocityError::DEADLINE_EXPIRED,"JOG deadline expired"));
    else if (e.kind == ReadEventKind::TRANSPORT_FAILURE)
        failRun(j,ActionOutcome::TRANSPORT_ERROR,error(VelocityError::TRANSPORT_FAILURE,"JOG transport failed"));
    else if (!confirmed) failRun(j,ActionOutcome::UNCONFIRMED_RESPONSE,error(VelocityError::UNCONFIRMED_RESPONSE,"uncertain JOG reply"));
    else if (!seen.status) failRun(j,ActionOutcome::REPLY_ERROR,seen.status);
    else if (phase == JogPhase::VERIFY && (words[0] != static_cast<uint16_t>(j.command.rpm) ||
             words[1] != j.command.accelerationMs || words[2] != j.command.decelerationMs))
        failRun(j,ActionOutcome::REPLY_ERROR,error(VelocityError::STALE_CONFIGURATION,"JOG parameter readback differs"));
    else if (phase == JogPhase::READY || poll) observeState(j,seen,e,words,poll,now);
    else {
        j.phase = static_cast<JogPhase>(unsigned(phase)+1);
        if (phase == JogPhase::START) j.eligibleUs = now;
    }
    return Ok();
}
} // namespace
Status advanceJog(JogContext& j, const ActionResponse& response, uint64_t now) noexcept {
    const auto& binding = j.phase == JogPhase::STOP ? j.stop.binding : j.binding;
    if (j.state != ActionState::ACTIVE || !sameReadBinding(binding,response.binding))
        return error(VelocityError::WRONG_CORRELATION,"JOG binding or state differs");
    const auto& e = response.wire.transport;
    const auto check = ProbeDetail::checkReadEvent<VelocityError>(binding.target,j.operationId,j.attempts,
        j.servicedUs,jogDispatchDeadline(j),8,e,now);
    if (!check) return check;
    if (Detail::invalidEnvelope(response.wire,8,j)) return error(VelocityError::INVALID_EVENT,"invalid JOG event");
    return j.phase == JogPhase::STOP ? advanceStop(j,response,now) : advanceRun(j,response,now);
}
}} // namespace MotorControlRS::Lichuan_TL57_RS485
