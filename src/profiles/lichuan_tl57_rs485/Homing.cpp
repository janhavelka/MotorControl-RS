// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Homing.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Discovery.h"
#include "Binding.h"
#include "../../ActionEvidence.h"
#include "../../ProbeEvidence.h"
#include <algorithm>
#include <cstring>
#include <new>

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {
namespace {
// TL-USER pp. 14-15. p. 15 step 1 confirms DI0/1/2 = origin/positive/negative limit.
constexpr HomeMethodInfo METHODS[] = {
    {HomeMethod::NEGATIVE_LIMIT, InputFunction::NEGATIVE_LIMIT, 2, true},
    {HomeMethod::POSITIVE_LIMIT, InputFunction::POSITIVE_LIMIT, 1, true},
    {HomeMethod::POSITIVE_ORIGIN, InputFunction::ORIGIN, 0, true},
    {HomeMethod::ORIGIN_DEPARTURE, InputFunction::ORIGIN, 0, true},
    {HomeMethod::CURRENT_POSITION, InputFunction::UNASSIGNED, NO_INPUT, false},
};
constexpr uint16_t MAX_RPM = 3000, MAX_RAMP_MS = 2000;
static_assert(Detail::HOME_WORDS <= Detail::STATE_WORDS && Detail::INPUT_WORDS <= Detail::STATE_WORDS,
              "one reply buffer holds every home window");

Status failure(MoveError why, const char* message, Err code = Err::INVALID_CONFIG) {
    return Status(code, static_cast<int32_t>(why), message);
}
void finish(HomeContext& h, ActionOutcome outcome, Status status) {
    h.status = status; h.outcome = outcome; h.state = status ? ActionState::SUCCEEDED : ActionState::FAILED;
}
void refuse(HomeContext& h, HomeCheck check, MoveError why, const char* message) {
    h.check = check;
    finish(h, ActionOutcome::REPLY_ERROR, failure(why, message));
}
bool moves(const HomeContext& h) {
    const auto* info = homeMethodInfo(h.command.method);
    return info && info->moves;
}

Status build(const HomeContext& h, PreparedMove& w) {
    const uint8_t address = h.binding.target.address;
    if (h.phase == HomePhase::START) {
        w.function = 6; w.reg = Detail::CONTROL_WORD; w.count = 1; w.value = Detail::CONTROL_HOME;
        w.length = buildWriteSingleRegister({address, w.reg, w.value, SingleWrite::ACTION}, w.bytes, sizeof(w.bytes));
    } else {
        w.function = 3;
        w.reg = h.phase == HomePhase::CONFIG ? Detail::HOME_FIRST :
            h.phase == HomePhase::INPUTS ? Detail::INPUT_FIRST : Detail::STATE_FIRST;
        w.count = h.phase == HomePhase::CONFIG ? Detail::HOME_WORDS :
            h.phase == HomePhase::INPUTS ? Detail::INPUT_WORDS : Detail::STATE_WORDS;
        w.length = buildReadRegisters({address, w.reg, w.count}, w.bytes, sizeof(w.bytes));
    }
    return w.length ? Ok() : failure(MoveError::INVALID_STATE, "invalid TL57 home step");
}

// The stored homing words must name the requested method within the caller's envelope.
void checkConfig(HomeContext& h) {
    const uint16_t* c = h.config;
    const auto& p = h.prerequisites;
    int32_t offset = 0;
    decodeInt32(c + 4, 2, offset);
    if (c[0] != static_cast<uint16_t>(h.command.method))
        refuse(h, HomeCheck::METHOD_DIFFERS, MoveError::STALE_CONFIGURATION, "stored TL57 homing method differs");
    else if (c[1] > MAX_RPM || c[2] > MAX_RPM || c[3] > MAX_RAMP_MS)
        refuse(h, HomeCheck::SETTINGS_DOMAIN, MoveError::INVALID_REQUEST, "stored TL57 homing word outside its domain");
    else if (!moves(h) && offset)
        refuse(h, HomeCheck::OFFSET_NONZERO, MoveError::UNRESOLVED_BASIS, "method 35 needs a zero stored offset");
    else if (moves(h) && (!c[1] || !c[2] || c[1] > p.maximumRpm || c[2] > p.maximumRpm || c[3] < p.minimumRampMs))
        refuse(h, HomeCheck::SPEED_ENVELOPE, MoveError::OPERATING_LIMIT, "stored TL57 homing speed or ramp outside envelope");
    else h.phase = moves(h) ? HomePhase::INPUTS : HomePhase::STATE;
}

// The method's function must sit on its documented terminal only, with the declared contact type.
void checkInputs(HomeContext& h) {
    const auto& info = *homeMethodInfo(h.command.method);
    const uint8_t terminal = info.terminal;
    const auto required = static_cast<uint16_t>(info.function);
    ConfigurationObservation config;
    config.operationId = h.operationId; config.rawInputPolarity = h.inputs[0];
    for (uint8_t i = 0; i < INPUT_COUNT; ++i) config.inputs[i].rawFunction = h.inputs[1 + i];
    PathArming arming;
    const bool path = getPathArming(config, arming) && (arming.positionTrigger == terminal ||
        arming.speedTrigger == terminal || std::find(arming.selectors, arming.selectors + PATH_SELECTORS, terminal) !=
        arming.selectors + PATH_SELECTORS);
    bool duplicated = false;
    for (uint8_t i = 0; i < INPUT_COUNT; ++i) duplicated |= i != terminal && h.inputs[1 + i] == required;
    if (h.inputs[1 + terminal] != required)
        refuse(h, path ? HomeCheck::PATH_TRIGGER : HomeCheck::SWITCH_TERMINAL, MoveError::READINESS,
               path ? "a stored-path function displaces the homing switch" : "homing switch is not on its documented terminal");
    else if (duplicated)
        refuse(h, HomeCheck::SWITCH_DUPLICATED, MoveError::READINESS, "homing switch function assigned to two inputs");
    else if (((h.inputs[0] >> terminal & 1) != 0) != h.prerequisites.normallyClosed)
        refuse(h, HomeCheck::CONTACT_TYPE, MoveError::READINESS, "homing switch polarity differs from the declared contact");
    else h.phase = HomePhase::STATE;
}

// The pre-start sample: stationary, no fault, and a start whose evidence can be told apart.
void checkStart(HomeContext& h) {
    const auto& s = h.lastState;
    if (s.flags.fault || s.rawAlarm) refuse(h, HomeCheck::FAULT, MoveError::DRIVE_FAULT, "TL57 reports a fault or alarm");
    else if (s.flags.running || s.speedRpm) refuse(h, HomeCheck::NOT_STATIONARY, MoveError::READINESS, "TL57 is not stationary");
    else if (!moves(h) && s.flags.homed && !s.rawPosition)
        refuse(h, HomeCheck::ALREADY_ZERO, MoveError::INVALID_REQUEST, "homed at zero: a new zero cannot be told apart");
    else {
        h.admission = s; h.homedLowObserved = !s.flags.homed;
        h.phase = HomePhase::START;
    }
}

// One post-start sample. Completion needs a fresh homed indication while stopped.
void observe(HomeContext& h) {
    const auto& s = h.lastState;
    ++h.polls;
    if (s.flags.fault || s.rawAlarm) { refuse(h, HomeCheck::FAULT, MoveError::DRIVE_FAULT, "TL57 reports a fault or alarm"); return; }
    h.runningObserved |= s.flags.running;
    const bool stopped = !s.flags.running && !s.speedRpm;
    if (!s.flags.homed) h.homedLowObserved = true;
    else if (stopped && (moves(h) ? h.homedLowObserved :
             !s.rawPosition && (h.homedLowObserved || h.admission.rawPosition))) {
        h.completed = true; h.needsStop = false; h.completionUs = s.earliestUs;
        finish(h, ActionOutcome::OBSERVED, Ok());
        return;
    }
    if (h.polls == h.command.maxPolls) {
        h.check = HomeCheck::HOMED_NOT_RENEWED;
        finish(h, ActionOutcome::OBSERVATION_LIMIT, failure(MoveError::OBSERVATION_LIMIT, "no fresh TL57 homed indication"));
    }
}
} // namespace

const HomeMethodInfo* homeMethodInfo(HomeMethod method) noexcept {
    for (const auto& info : METHODS) if (info.method == method) return &info;
    return nullptr;
}

Status prepareHome(HomeContext& output, const HomeCommand& c, const HomePrerequisites& p, uint32_t id,
                   uint64_t now, uint64_t deadline) noexcept {
    const auto* info = homeMethodInfo(c.method);
    if (!id || !Detail::validBinding(p.binding)) return failure(MoveError::INVALID_TARGET, "invalid TL57 home binding");
    if (!info) return failure(MoveError::INVALID_REQUEST, "undocumented TL57 homing method");
    if (deadline <= now) return failure(MoveError::INVALID_DEADLINE, "expired TL57 home deadline");
    if (!c.pollIntervalUs || !c.maxPolls || c.maxPolls > HOME_MAX_POLLS || p.loop > LoopMode::CLOSED)
        return failure(MoveError::INVALID_OPTIONS, "invalid TL57 home observation budget");
    if (!p.externalTriggersInhibited || !stationaryEvidence(p.state, p.binding, now, p.maximumAgeUs))
        return failure(MoveError::READINESS, "fresh stationary state and inhibited triggers required");
    if (info->moves && !p.switchQualified)
        return failure(MoveError::READINESS, "switched homing needs a qualified switch declaration");
    if (info->moves && (!p.maximumRpm || p.maximumRpm > MAX_RPM || !p.minimumRampMs || p.minimumRampMs > MAX_RAMP_MS))
        return failure(MoveError::OPERATING_LIMIT, "switched homing needs a speed and ramp envelope");
    const uint64_t startDeadline = std::min(deadline, Detail::saturatingAdd(p.state.earliestUs, p.maximumAgeUs));
    if (startDeadline <= now) return failure(MoveError::STALE_CONFIGURATION, "expired stationary evidence");
    // All checks passed. Preserve facts supplied from the previous context.
    const HomeCommand command = c;
    const HomePrerequisites facts = p;
    output.~HomeContext(); new (&output) HomeContext();
    output.binding = facts.binding; output.command = command; output.prerequisites = facts;
    output.lastState = facts.state; output.operationId = id; output.state = ActionState::ACTIVE;
    output.servicedUs = output.eligibleUs = now; output.startDeadlineUs = startDeadline; output.deadlineUs = deadline;
    return Ok();
}

uint64_t homeDispatchDeadline(const HomeContext& h) noexcept {
    return h.phase == HomePhase::POLL ? h.deadlineUs : h.startDeadlineUs;
}

Status nextHome(const HomeContext& h, uint64_t now, PreparedMove& output) noexcept {
    if (h.state != ActionState::ACTIVE || now < h.eligibleUs || now < h.servicedUs)
        return failure(MoveError::INVALID_STATE, "TL57 home step is not eligible");
    if (now >= homeDispatchDeadline(h)) return failure(MoveError::DEADLINE_EXPIRED, "TL57 home dispatch deadline expired");
    PreparedMove work;
    const auto status = build(h, work);
    if (status) output = work;
    return status;
}

Status advanceHome(HomeContext& h, const ActionResponse& response, uint64_t now) noexcept {
    if (h.state != ActionState::ACTIVE || h.attempts == UINT8_MAX)
        return failure(MoveError::INVALID_STATE, "TL57 home has no pending step");
    if (!sameReadBinding(h.binding, response.binding)) return failure(MoveError::WRONG_CORRELATION, "TL57 home binding changed");
    PreparedMove work;
    const auto valid = build(h, work);
    if (!valid) return valid;
    const auto& wire = response.wire;
    const auto& e = wire.transport;
    const auto dispatch = homeDispatchDeadline(h);
    const auto checked = ProbeDetail::checkReadEvent<MoveError>(h.binding.target, h.operationId, h.attempts, h.servicedUs,
        dispatch, work.length, e, now);
    if (!checked) return checked;
    if (Detail::invalidEnvelope(wire, work.length, h)) return failure(MoveError::INVALID_EVENT, "invalid TL57 home envelope");
    auto& seen = h.steps[static_cast<unsigned>(h.phase)];
    seen = MoveStep();
    seen.function = work.function; seen.reg = work.reg; seen.count = work.count; seen.value = work.value;
    seen.write = work.function != 3; seen.requestLength = work.length;
    std::memcpy(seen.request, work.bytes, work.length);
    ActionDetail::copy(seen, wire, now);
    const bool timely = e.qualified && e.earliestUs >= h.eligibleUs && e.latestUs <= h.deadlineUs &&
        (!h.attempts || e.earliestUs > h.lastLatestUs);
    ++h.attempts; h.lastLatestUs = e.latestUs;
    const bool confirmed = e.kind == ReadEventKind::FRAME && timely && wire.responseConfirmed && !e.executionUnknown;
    uint16_t words[Detail::STATE_WORDS] = {};
    if (e.kind == ReadEventKind::FRAME) {
        const uint8_t address = h.binding.target.address;
        std::size_t n = 0;
        seen.status = work.function == 3 ?
            parseRegisters(e.frame, e.length, {address, work.reg, work.count}, words, Detail::STATE_WORDS, n) :
            parseWriteSingleRegister(e.frame, e.length, {address, work.reg, work.value, SingleWrite::ACTION});
    }
    if (seen.write) {
        h.trigger = seen.execution = ActionDetail::writeExecution(seen, confirmed, isDocumentedRejection);
        // A possible start may change the coordinate and may move the axis.
        h.coordinateMayHaveChanged = h.trigger == ActionExecution::ACKNOWLEDGED || h.trigger == ActionExecution::UNKNOWN;
        h.needsStop = h.coordinateMayHaveChanged && moves(h);
    }
    h.servicedUs = now;
    if (response.cancelContinuation || e.kind == ReadEventKind::CANCEL)
        finish(h, ActionOutcome::CANCELLED, failure(MoveError::CANCELLED, "TL57 home cancelled"));
    else if (e.kind == ReadEventKind::DEADLINE || now >= h.deadlineUs ||
             (h.phase != HomePhase::POLL && h.phase != HomePhase::START && now >= dispatch))
        finish(h, ActionOutcome::DEADLINE, failure(MoveError::DEADLINE_EXPIRED, "TL57 home deadline expired"));
    else if (e.kind == ReadEventKind::TRANSPORT_FAILURE)
        finish(h, ActionOutcome::TRANSPORT_ERROR, failure(MoveError::TRANSPORT_FAILURE, "TL57 home transport failed"));
    else if (!timely || !confirmed)
        finish(h, timely ? ActionOutcome::UNCONFIRMED_RESPONSE : ActionOutcome::TIMING_UNQUALIFIED,
               failure(timely ? MoveError::UNCONFIRMED_RESPONSE : MoveError::TIMING_UNQUALIFIED, "uncertain TL57 home reply"));
    else if (!seen.status) finish(h, ActionOutcome::REPLY_ERROR, seen.status);
    else if (h.phase == HomePhase::CONFIG) {
        std::copy(words, words + Detail::HOME_WORDS, h.config); h.configKnown = true;
        checkConfig(h);
    } else if (h.phase == HomePhase::INPUTS) {
        std::copy(words, words + Detail::INPUT_WORDS, h.inputs); h.inputsKnown = true;
        checkInputs(h);
    } else if (h.phase == HomePhase::START) {
        h.phase = HomePhase::POLL; h.eligibleUs = Detail::saturatingAdd(now, h.command.pollIntervalUs);
    } else {
        const auto decoded = Detail::sampleState(h.lastState, h.binding, h.operationId, e, words);
        if (!decoded) finish(h, ActionOutcome::REPLY_ERROR, decoded);
        else if (h.phase == HomePhase::STATE) checkStart(h);
        else { observe(h); h.eligibleUs = Detail::saturatingAdd(now, h.command.pollIntervalUs); }
    }
    return Ok();
}

Status getHomeReference(const HomeContext& h, uint32_t generation, uint64_t now, uint64_t maximumAgeUs,
                        AxisReference& output) noexcept {
    int32_t offset = 0;
    decodeInt32(h.config + 4, 2, offset);
    if (h.state != ActionState::SUCCEEDED || !h.completed)
        return failure(MoveError::INVALID_STATE, "TL57 home completion is not established");
    if (h.command.method != HomeMethod::CURRENT_POSITION || h.trigger != ActionExecution::ACKNOWLEDGED || offset)
        return failure(MoveError::UNRESOLVED_BASIS, "only an acknowledged method 35 with zero offset sets a reference");
    if (h.prerequisites.loop != LoopMode::OPEN)
        return failure(MoveError::UNRESOLVED_BASIS, "closed-loop position basis is unresolved");
    if (!generation || generation == h.binding.referenceGeneration)
        return failure(MoveError::STALE_CONFIGURATION, "a home reference needs a new reference generation");
    if (now < h.servicedUs || !evidenceAgeValid(h.completionUs, now, maximumAgeUs))
        return failure(MoveError::STALE_CONFIGURATION, "TL57 home reference is stale");
    AxisReference reference;
    reference.target = h.binding.target; reference.configurationGeneration = generation;
    reference.idle = reference.stationary = reference.nativeKnown = true;
    reference.nativePosition = 0; reference.basis = RelativeBasis::COMMANDED; reference.source = ScaleSource::DOCUMENTED;
    reference.observedUs = h.completionUs; reference.nowUs = now; reference.maximumAgeUs = maximumAgeUs;
    output = reference;
    return Ok();
}
}} // namespace MotorControlRS::Lichuan_TL57_RS485
