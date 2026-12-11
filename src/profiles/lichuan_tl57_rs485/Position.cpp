// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Position.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Discovery.h"
#include "Binding.h"
#include "../../ActionEvidence.h"
#include "../../ProbeEvidence.h"
#include <algorithm>
#include <cstring>
#include <new>

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {
namespace {
Status failure(MoveError why, const char* message, Err code = Err::INVALID_CONFIG) {
    return Status(code, static_cast<int32_t>(why), message);
}
void finish(MoveContext& m, ActionOutcome outcome, Status status) {
    m.status = status; m.outcome = outcome; m.state = status ? ActionState::SUCCEEDED : ActionState::FAILED;
}
bool int32Range(int64_t v) { return v >= INT32_MIN && v <= INT32_MAX; }

// Both products fit signed 64 bits. Their distance can require all 64 unsigned bits.
bool matches(int32_t raw, int32_t pulses, const FeedbackScale& scale, uint32_t tolerance) {
    const int64_t actual = (int64_t(raw) - scale.feedbackOrigin) * scale.denominator;
    const int64_t expected = (int64_t(pulses) - scale.commandOrigin) * scale.numerator;
    const uint64_t distance = actual >= expected ? uint64_t(actual) - uint64_t(expected) :
                                                  uint64_t(expected) - uint64_t(actual);
    return distance <= uint64_t(tolerance) * scale.denominator;
}
bool endpoint(const MoveContext& m, int32_t raw) {
    const auto pulses = static_cast<int32_t>(m.target.endpointNative);
    return m.loop == LoopMode::OPEN ? raw == pulses : matches(raw, pulses, m.feedback, m.feedback.tolerance);
}
Status stateReady(const StateObservation& s, BusyPolicy busy) {
    if (s.flags.fault || s.rawAlarm) return failure(MoveError::DRIVE_FAULT, "TL57 reports a fault or alarm");
    if (s.flags.positiveSoftLimit || s.flags.negativeSoftLimit) return failure(MoveError::SOFT_LIMIT, "TL57 reports a soft limit");
    if (busy == BusyPolicy::IGNORE && (s.flags.running || s.speedRpm))
        return failure(MoveError::READINESS, "ignore start requires stationary status");
    return Ok();
}
struct Setting { MovePhase phase; uint8_t offset, count; };
constexpr Setting settings[] = {
    {MovePhase::TARGET, 4, 2}, {MovePhase::SPEED, 3, 1}, {MovePhase::START_SPEED, 0, 1},
    {MovePhase::ACCEL, 1, 1}, {MovePhase::DECEL, 2, 1}
};
constexpr unsigned SETTING_COUNT = sizeof(settings) / sizeof(*settings);
void selectSetting(MoveContext& m, unsigned first) {
    for (unsigned i = first; i < SETTING_COUNT; ++i) {
        const auto& s = settings[i];
        if (m.command.move.setup == MoveSetup::WRITE_ALL ||
            !std::equal(m.desired + s.offset, m.desired + s.offset + s.count, m.stored + s.offset)) {
            m.phase = s.phase;
            return;
        }
    }
    m.phase = m.setupVerified ? MovePhase::STATE : MovePhase::VERIFY;
}

Status build(const MoveContext& m, PreparedMove& w) {
    const uint8_t addr = m.binding.target.address;
    if (m.phase == MovePhase::SNAPSHOT || m.phase == MovePhase::VERIFY ||
        m.phase == MovePhase::STATE || m.phase == MovePhase::POLL) {
        const bool setup = m.phase == MovePhase::SNAPSHOT || m.phase == MovePhase::VERIFY;
        w.function = 3;
        w.reg = setup ? Detail::MOTION_FIRST : Detail::STATE_FIRST;
        w.count = setup ? Detail::MOTION_WORDS : Detail::STATE_WORDS;
        w.length = buildReadRegisters({addr, w.reg, w.count}, w.bytes, sizeof(w.bytes));
    } else if (m.phase == MovePhase::START) {
        w.function = 6; w.reg = Detail::CONTROL_WORD; w.count = 1;
        w.value = Detail::CONTROL_START_POSITION | (m.command.move.position.relative ? 0 : Detail::CONTROL_ABSOLUTE) |
            (m.command.busy == BusyPolicy::INTERRUPT ? Detail::CONTROL_INTERRUPT : 0);
        w.length = buildWriteSingleRegister({addr,w.reg,w.value,SingleWrite::ACTION}, w.bytes, sizeof(w.bytes));
    } else {
        const auto& s = settings[unsigned(m.phase) - unsigned(MovePhase::TARGET)];
        w.reg = Detail::POSITION_FIRST + s.offset; w.count = s.count;
        if (s.count == 2) {
            w.function = 16;
            w.length = buildWriteMultipleRegisters({addr,w.reg,2}, m.desired + s.offset, w.bytes, sizeof(w.bytes));
        } else {
            w.function = 6; w.value = m.desired[s.offset];
            w.length = buildWriteSingleRegister({addr,w.reg,w.value,SingleWrite::SETTING}, w.bytes, sizeof(w.bytes));
        }
    }
    return w.length ? Ok() : failure(MoveError::INVALID_STATE, "invalid position wire step");
}
Status parse(const PreparedMove& work, const ReadEvent& e, uint8_t addr, uint16_t (&words)[Detail::MOTION_WORDS]) {
    std::size_t n = 0;
    if (work.function == 3) return parseRegisters(e.frame,e.length,{addr,work.reg,work.count},words,Detail::MOTION_WORDS,n);
    if (work.function == 16) return parseWriteMultipleRegisters(e.frame,e.length,{addr,work.reg,2});
    const auto kind = work.reg == Detail::CONTROL_WORD ? SingleWrite::ACTION : SingleWrite::SETTING;
    return parseWriteSingleRegister(e.frame,e.length,{addr,work.reg,work.value,kind});
}
Status advanceSetup(MoveContext& m, const uint16_t (&words)[Detail::MOTION_WORDS]) {
    if (m.phase != MovePhase::SNAPSHOT && m.phase != MovePhase::VERIFY) {
        selectSetting(m, unsigned(m.phase) - unsigned(MovePhase::TARGET) + 1);
        return Ok();
    }
    std::copy(words + Detail::JOG_WORDS, words + Detail::MOTION_WORDS, m.stored);
    const bool equal = std::equal(m.desired, m.desired + 6, m.stored);
    if ((m.phase == MovePhase::VERIFY || m.command.move.setup == MoveSetup::USE_STORED) && !equal)
        return failure(MoveError::STALE_CONFIGURATION, "stored position parameters differ");
    if (m.command.move.ramp == MoveRamp::VERIFIED_CONFIGURED &&
        !std::equal(m.desired, m.desired + 3, m.stored))
        return failure(MoveError::UNRESOLVED_RAMP, "configured position ramp differs");
    m.setupVerified = equal && (m.command.move.setup != MoveSetup::WRITE_ALL || m.phase == MovePhase::VERIFY);
    if (m.setupVerified) m.phase = MovePhase::STATE;
    else selectSetting(m, 0);
    return Ok();
}
Status checkStartState(MoveContext& m) {
    const auto& s = m.lastState;
    const auto ready = stateReady(s, m.command.busy);
    if (!ready) return ready;
    const bool comparable = m.loop == LoopMode::OPEN || m.feedback.numerator;
    if (m.command.move.position.relative && !comparable && s.rawPosition != m.admissionRaw)
        return failure(MoveError::STALE_CONFIGURATION, "unscaled relative base changed");
    if (m.command.move.position.relative && comparable &&
        !(m.loop == LoopMode::OPEN ? s.rawPosition == m.base : matches(s.rawPosition,m.base,m.feedback,0)))
        return failure(MoveError::STALE_CONFIGURATION, "relative reference changed during setup");
    if (!m.command.move.position.relative) {
        // A running axis may have changed position while staging an interrupt.
        int64_t actual = s.rawPosition, low = m.startMinimum, high = m.startMaximum;
        if (m.loop == LoopMode::CLOSED) {
            actual = (actual - m.feedback.feedbackOrigin) * m.feedback.denominator;
            low = (low - m.feedback.commandOrigin) * m.feedback.numerator;
            high = (high - m.feedback.commandOrigin) * m.feedback.numerator;
            if (low > high) std::swap(low, high);
        }
        if (actual < low || actual > high)
            return failure(MoveError::OPERATING_LIMIT, "updated position exceeds travel envelope");
    }
    if (comparable) {
        m.initiallyWithinTolerance = endpoint(m, s.rawPosition);
        if (!m.command.move.position.relative && (m.loop == LoopMode::OPEN ? m.initiallyWithinTolerance :
            matches(s.rawPosition, static_cast<int32_t>(m.target.endpointNative), m.feedback, 0)))
            return failure(MoveError::INVALID_REQUEST, "absolute target already reached");
    }
    m.phase = MovePhase::START;
    return Ok();
}
void observe(MoveContext& m) {
    const auto& s = m.lastState;
    ++m.polls;
    const auto ready = stateReady(s, BusyPolicy::INTERRUPT);
    if (!ready) { finish(m, ActionOutcome::REPLY_ERROR, ready); return; }
    m.runningObserved |= s.flags.running;
    if (!s.flags.running && !s.speedRpm && s.flags.inPosition) {
        if (m.command.witness == PositionWitness::NATIVE_CYCLE) {
            if (m.runningObserved) m.completion = MoveCompletion::NATIVE_CYCLE;
        } else if (endpoint(m, s.rawPosition) && (!m.initiallyWithinTolerance ||
                   (m.runningObserved && m.command.busy == BusyPolicy::IGNORE))) {
            m.completion = m.loop == LoopMode::OPEN ? MoveCompletion::COMMANDED_ENDPOINT : MoveCompletion::FEEDBACK_ENDPOINT;
        } else if (m.runningObserved && !endpoint(m, s.rawPosition)) {
            finish(m, ActionOutcome::REPLY_ERROR, failure(MoveError::STOPPED_SHORT, "stopped short of position endpoint"));
            return;
        }
    }
    if (m.completion != MoveCompletion::UNOBSERVED) finish(m, ActionOutcome::OBSERVED, Ok());
    else if (m.polls == m.maxPolls)
        finish(m, ActionOutcome::OBSERVATION_LIMIT, failure(MoveError::OBSERVATION_LIMIT, "finite position observation exhausted"));
}
} // namespace

Status prepareMove(MoveContext& output, const PositionCommand& c, const AxisConfig& axis, const AxisReference& reference,
        const PositionPrerequisites& p, uint32_t id, uint64_t now, uint64_t deadline) noexcept {
    const auto interval = c.pollIntervalUs;
    const auto polls = c.maxPolls;
    if (!id || !Detail::validBinding(p.binding) || !ProbeDetail::sameTarget(axis.target,p.binding.target) ||
        axis.generation != p.binding.referenceGeneration || !sameReadBinding(p.binding,p.state.binding))
        return failure(MoveError::INVALID_TARGET, "position binding differs");
    if (now >= deadline || !polls || polls > MOVE_MAX_POLLS || !interval)
        return failure(MoveError::INVALID_OPTIONS, "invalid position observation budget");
    if (c.busy > BusyPolicy::INTERRUPT || c.witness > PositionWitness::NATIVE_CYCLE ||
        c.move.setup > MoveSetup::USE_STORED || c.move.ramp > MoveRamp::VERIFIED_CONFIGURED)
        return failure(MoveError::INVALID_REQUEST, "unknown position policy");
    if (!p.externalTriggersInhibited || !p.state.operationId || !reference.nativeKnown ||
        !reference.maximumAgeUs || p.state.earliestUs > p.state.latestUs || p.state.latestUs > now ||
        reference.observedUs > now || !int32Range(reference.nativePosition))
        return failure(MoveError::READINESS, "missing position or trigger qualification");
    const uint64_t startDeadline = std::min(deadline,
        Detail::saturatingAdd(std::min(reference.observedUs,p.state.earliestUs), reference.maximumAgeUs));
    if (now >= startDeadline) return failure(MoveError::STALE_CONFIGURATION, "expired position reference");
    if (p.loop != LoopMode::OPEN && p.loop != LoopMode::CLOSED)
        return failure(MoveError::UNRESOLVED_BASIS, "active loop must be established");
    if ((p.state.interpretation.activeLoop != LoopMode::UNKNOWN && p.state.interpretation.activeLoop != p.loop) ||
        (p.loop == LoopMode::CLOSED && p.state.interpretation.variant == Variant::ENCODERLESS_TLO))
        return failure(MoveError::UNRESOLVED_BASIS, "position state interpretation differs");
    if (c.move.position.relative && (reference.basis != c.move.position.basis || reference.basis == RelativeBasis::QUEUED ||
        (p.loop == LoopMode::OPEN ? reference.basis != RelativeBasis::COMMANDED : !p.closedBasisVerified)))
        return failure(MoveError::UNRESOLVED_BASIS, "unverified native relative basis");
    if (!p.maximumRpm || !p.minimumRampMs || !p.maximumTravelPulses || !c.move.speedRpm ||
        c.move.speedRpm > std::min<uint16_t>(3000,p.maximumRpm) || c.startRpm > std::min<uint16_t>(3000,p.maximumRpm) ||
        c.accelerationMs < p.minimumRampMs || c.decelerationMs < p.minimumRampMs ||
        c.accelerationMs > 2000 || c.decelerationMs > 2000)
        return failure(MoveError::OPERATING_LIMIT, "position parameters outside operating envelope");
    const auto& f = p.feedback;
    const bool cycle = c.witness == PositionWitness::NATIVE_CYCLE;
    if (cycle && (p.loop != LoopMode::CLOSED || c.busy != BusyPolicy::IGNORE))
        return failure(MoveError::INVALID_REQUEST, "native status cycle requires closed loop and ignore policy");
    if (p.loop == LoopMode::CLOSED && ((!f.numerator && (!cycle || !c.move.position.relative)) ||
        !f.denominator || f.denominator > INT32_MAX))
        return failure(MoveError::UNRESOLVED_UNITS, "closed loop requires a qualified feedback relation", Err::UNSUPPORTED);
    if ((p.loop == LoopMode::OPEN && p.state.rawPosition != reference.nativePosition) ||
        (p.loop == LoopMode::CLOSED && f.numerator && !matches(p.state.rawPosition,static_cast<int32_t>(reference.nativePosition),f,0)))
        return failure(MoveError::STALE_CONFIGURATION, "position reference differs from observed base");
    const auto ready = stateReady(p.state,c.busy);
    if (!ready) return ready;
    AxisReference ref = reference;
    ref.nowUs = now;
    PreparedTarget target;
    const auto prepared = preparePosition(c.move.position,axis,&ref,target);
    if (!prepared) return prepared;
    if (!target.endpointKnown || !target.displacementKnown || target.zeroDisplacement ||
        !int32Range(target.effectiveNative) || !int32Range(target.endpointNative) ||
        target.displacementNative > int64_t(p.maximumTravelPulses) || target.displacementNative < -int64_t(p.maximumTravelPulses))
        return failure(MoveError::OPERATING_LIMIT, "zero, unrepresentable or out-of-envelope position");
    if (p.loop == LoopMode::CLOSED && f.numerator && !cycle) {
        const int64_t scaled = (target.endpointNative - f.commandOrigin) * f.numerator;
        if (scaled < (int64_t(INT32_MIN) - f.feedbackOrigin) * f.denominator ||
            scaled > (int64_t(INT32_MAX) - f.feedbackOrigin) * f.denominator)
            return failure(MoveError::OPERATING_LIMIT, "feedback endpoint exceeds signed register range");
    }
    // Preserve a command supplied from the previous context.
    const PositionCommand command = c;
    // All checks passed. Construct large caller-owned evidence storage in place.
    output.~MoveContext(); new (&output) MoveContext();
    output.binding = p.binding; output.command = command; output.target = target; output.base = static_cast<int32_t>(ref.nativePosition);
    output.loop = p.loop; output.feedback = f; output.lastState = p.state;
    int64_t low = std::max<int64_t>(INT32_MIN, std::max(axis.nativeMinimum, target.endpointNative - p.maximumTravelPulses));
    int64_t high = std::min<int64_t>(INT32_MAX, std::min(axis.nativeMaximum, target.endpointNative + p.maximumTravelPulses));
    if (axis.softLimitsKnown) { low = std::max(low, axis.softMinimum); high = std::min(high, axis.softMaximum); }
    output.startMinimum = static_cast<int32_t>(low); output.startMaximum = static_cast<int32_t>(high);
    output.admissionRaw = p.state.rawPosition;
    output.operationId = id; output.state = ActionState::ACTIVE; output.servicedUs = output.eligibleUs = now;
    output.deadlineUs = deadline; output.startDeadlineUs = startDeadline;
    output.pollIntervalUs = interval; output.maxPolls = polls;
    output.desired[0] = command.startRpm; output.desired[1] = command.accelerationMs; output.desired[2] = command.decelerationMs;
    output.desired[3] = command.move.speedRpm;
    encodeInt32(static_cast<int32_t>(target.effectiveNative),output.desired + 4,2);
    if (command.move.setup == MoveSetup::WRITE_ALL && command.move.ramp != MoveRamp::VERIFIED_CONFIGURED) selectSetting(output,0);
    return Ok();
}

Status nextMove(const MoveContext& m, uint64_t now, PreparedMove& output) noexcept {
    if (m.state != ActionState::ACTIVE || now < m.eligibleUs || now < m.servicedUs)
        return failure(MoveError::INVALID_STATE, "position step is not eligible");
    if (now >= (m.phase == MovePhase::POLL ? m.deadlineUs : m.startDeadlineUs))
        return failure(MoveError::DEADLINE_EXPIRED, "position dispatch deadline expired");
    PreparedMove work;
    const Status status = build(m,work);
    if (status) output = work;
    return status;
}

Status advanceMove(MoveContext& m, const ActionResponse& response, uint64_t now) noexcept {
    if (m.state != ActionState::ACTIVE || m.attempts >= MOVE_MAX_STEPS)
        return failure(MoveError::INVALID_STATE, "position has no pending step");
    if (!sameReadBinding(m.binding,response.binding)) return failure(MoveError::WRONG_CORRELATION, "position binding changed");
    PreparedMove work;
    const auto valid = build(m,work);
    if (!valid) return valid;
    const auto& wire = response.wire;
    const auto& e = wire.transport;
    const auto dispatch = m.phase == MovePhase::POLL ? m.deadlineUs : m.startDeadlineUs;
    const auto checked = ProbeDetail::checkReadEvent<MoveError>(m.binding.target,m.operationId,m.attempts,m.servicedUs,
        dispatch,work.length,e,now);
    if (!checked) return checked;
    if (Detail::invalidEnvelope(wire,work.length,m))
        return failure(MoveError::INVALID_EVENT, "invalid position response envelope");
    auto& seen = m.steps[m.attempts++];
    seen.function = work.function; seen.reg = work.reg; seen.count = work.count; seen.value = work.value;
    seen.write = work.function != 3; seen.requestLength = work.length;
    std::memcpy(seen.request,work.bytes,work.length);
    ActionDetail::copy(seen,wire,now);
    const bool timely = e.qualified && e.earliestUs >= m.eligibleUs && e.latestUs <= m.deadlineUs &&
        (m.attempts == 1 || e.earliestUs > m.steps[m.attempts-2].latestUs);
    const bool confirmed = e.kind == ReadEventKind::FRAME && timely && wire.responseConfirmed && !e.executionUnknown;
    uint16_t words[Detail::MOTION_WORDS] = {}; // Holds a state sample or the motion window.
    if (e.kind == ReadEventKind::FRAME) seen.status = parse(work,e,m.binding.target.address,words);
    if (seen.write) {
        seen.execution = ActionDetail::writeExecution(seen,confirmed,isDocumentedRejection);
        if (m.phase == MovePhase::START) m.trigger = seen.execution;
    }
    m.servicedUs = now;
    if (response.cancelContinuation || e.kind == ReadEventKind::CANCEL)
        finish(m,ActionOutcome::CANCELLED,failure(MoveError::CANCELLED,"position cancelled"));
    else if (e.kind == ReadEventKind::DEADLINE || now >= m.deadlineUs ||
             (m.phase != MovePhase::POLL && m.phase != MovePhase::START && now >= dispatch))
        finish(m,ActionOutcome::DEADLINE,failure(MoveError::DEADLINE_EXPIRED,"position deadline expired"));
    else if (e.kind == ReadEventKind::TRANSPORT_FAILURE)
        finish(m,ActionOutcome::TRANSPORT_ERROR,failure(MoveError::TRANSPORT_FAILURE,"position transport failed"));
    else if (!timely || !confirmed)
        finish(m,timely ? ActionOutcome::UNCONFIRMED_RESPONSE : ActionOutcome::TIMING_UNQUALIFIED,
               failure(timely ? MoveError::UNCONFIRMED_RESPONSE : MoveError::TIMING_UNQUALIFIED,"uncertain position reply"));
    else if (!seen.status) finish(m,ActionOutcome::REPLY_ERROR,seen.status);
    else if (m.phase == MovePhase::START) {
        m.phase = MovePhase::POLL; m.eligibleUs = Detail::saturatingAdd(now,m.pollIntervalUs);
    } else if (m.phase == MovePhase::STATE || m.phase == MovePhase::POLL) {
        m.lastState.interpretation.activeLoop = m.loop;
        const auto decoded = Detail::sampleState(m.lastState,m.binding,m.operationId,e,words);
        if (!decoded) finish(m,ActionOutcome::REPLY_ERROR,decoded);
        else if (m.phase == MovePhase::POLL) {
            observe(m); m.eligibleUs = Detail::saturatingAdd(now,m.pollIntervalUs);
        } else {
            const auto ready = checkStartState(m);
            if (!ready) finish(m,ActionOutcome::REPLY_ERROR,ready);
        }
    } else {
        const auto setup = advanceSetup(m,words);
        if (!setup) finish(m,ActionOutcome::REPLY_ERROR,setup);
    }
    return Ok();
}
}}
