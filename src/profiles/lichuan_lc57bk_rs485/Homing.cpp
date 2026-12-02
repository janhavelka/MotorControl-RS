// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Homing.h"
#include "MotorControlRS/MoveOperation.h"
#include "ActionEvidence.h"
#include "InputPolicy.h"
#include "ReadStatus.h"
#include "SettingsPlan.h"
#include "../../ProbeEvidence.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {
namespace {

using M = HomeMethod;
using D = HomeDirection;
using S = HomeSearch;
using F = InputFunction;

constexpr HomeMethodInfo METHODS[] = {
    {M::NEGATIVE_ORIGIN, D::NEGATIVE, S::ORIGIN, F::UNKNOWN, true, false, true},
    {M::POSITIVE_ORIGIN, D::POSITIVE, S::ORIGIN, F::UNKNOWN, true, false, true},
    {M::NEGATIVE_ORIGIN_TRAVEL, D::NEGATIVE, S::ORIGIN, F::UNKNOWN, true, true, false},
    {M::POSITIVE_ORIGIN_TRAVEL, D::POSITIVE, S::ORIGIN, F::UNKNOWN, true, true, false},
    {M::NEGATIVE_LIMIT, D::NEGATIVE, S::LIMIT, F::NEGATIVE_LIMIT, false, false, true},
    {M::POSITIVE_LIMIT, D::POSITIVE, S::LIMIT, F::POSITIVE_LIMIT, false, false, true},
    {M::NEGATIVE_LIMIT_TRAVEL, D::NEGATIVE, S::LIMIT, F::NEGATIVE_LIMIT, false, true, false},
    {M::POSITIVE_LIMIT_TRAVEL, D::POSITIVE, S::LIMIT, F::POSITIVE_LIMIT, false, true, false},
    {M::NEGATIVE_LIMIT_ORIGIN, D::NEGATIVE, S::LIMIT_OR_ORIGIN, F::NEGATIVE_LIMIT, true, false, true},
    {M::POSITIVE_LIMIT_ORIGIN, D::POSITIVE, S::LIMIT_OR_ORIGIN, F::POSITIVE_LIMIT, true, false, true},
    {M::NEGATIVE_LIMIT_ORIGIN_TRAVEL, D::NEGATIVE, S::LIMIT_OR_ORIGIN, F::NEGATIVE_LIMIT, true, true, false},
    {M::POSITIVE_LIMIT_ORIGIN_TRAVEL, D::POSITIVE, S::LIMIT_OR_ORIGIN, F::POSITIVE_LIMIT, true, true, false},
    {M::NEGATIVE_INDEX, D::NEGATIVE, S::INDEX, F::UNKNOWN, false, false, true},
    {M::POSITIVE_INDEX, D::POSITIVE, S::INDEX, F::UNKNOWN, false, false, true},
    {M::NEGATIVE_INDEX_TRAVEL, D::NEGATIVE, S::INDEX, F::UNKNOWN, false, true, false},
    {M::POSITIVE_INDEX_TRAVEL, D::POSITIVE, S::INDEX, F::UNKNOWN, false, true, false},
};
constexpr uint16_t HOME_PARAMETERS = 0x240C;
constexpr uint16_t HOME_POLICY = 0x0015, FAULT_MASK = 0x0300, CONTROL_WORD = 0x2402, HOME_START = 0x0020;
constexpr uint8_t MAX_PREFLIGHT_STEPS = 3 + SETTINGS_MAX_STEPS + 1;
constexpr uint8_t MAX_OBSERVATIONS = UINT8_MAX - MAX_PREFLIGHT_STEPS;
static_assert(HOME_REQUEST_BYTES == 9 + 2 * HOME_WORDS && HOME_REQUEST_BYTES <= SETTINGS_REQUEST_BYTES,
              "LC57BK homing requires the whole seven-word request");

uint64_t earlier(uint64_t a, uint64_t b) { return a < b ? a : b; }

Status invalid(MoveError detail, const char* message) {
    return Status(Err::INVALID_CONFIG, static_cast<int32_t>(detail), message);
}
Status unsupported(MoveError detail, const char* message) {
    return Status(Err::UNSUPPORTED, static_cast<int32_t>(detail), message);
}
Status failure(MoveError detail, const char* message) {
    return Status(Err::ILLEGAL_VALUE, static_cast<int32_t>(detail), message);
}
Status expired() {
    return failure(MoveError::DEADLINE_EXPIRED, "LC57BK home deadline expired");
}

Status encode(const HomeParameters& params, uint16_t (&words)[HOME_WORDS]) {
    if (!homeMethodInfo(params.method))
        return unsupported(MoveError::INVALID_REQUEST, "undocumented LC57BK home method");
    if (params.positionBits > POSITION_MAX_WORD)
        return unsupported(MoveError::UNRESOLVED_SIGN, "LC57BK negative homing position encoding is unresolved");
    if (params.searchSpeedRpm > 3000 || params.returnSpeedRpm > 3000 ||
        !params.accelerationMs || params.accelerationMs > 32767 || !params.decelerationMs || params.decelerationMs > 32767)
        return failure(MoveError::OPERATING_LIMIT, "LC57BK homing speed or ramp is outside the documented range");
    words[0] = static_cast<uint16_t>(params.method);
    words[1] = static_cast<uint16_t>(params.positionBits);
    words[2] = static_cast<uint16_t>(params.positionBits >> 16);
    words[3] = params.searchSpeedRpm; words[4] = params.returnSpeedRpm;
    words[5] = params.accelerationMs; words[6] = params.decelerationMs;
    return Ok();
}

bool terminalCovered(InputTerminal terminal, uint8_t mask) {
    const auto index = static_cast<uint8_t>(terminal);
    return index < INPUT_COUNT && (mask & (1u << index));
}

bool matchingTerminal(const SettingsContext& settings, InputTerminal terminal, InputFunction fn) {
    const auto index = static_cast<uint8_t>(terminal);
    const auto raw = static_cast<uint16_t>(fn);
    if (settings.rawAssignments[index] != raw) return false;
    for (uint8_t i = 0; i < INPUT_COUNT; ++i)
        if (i != index && settings.rawAssignments[i] == raw) return false;
    return true;
}

bool matchingFixture(const HomeContext& home) {
    const auto& method = *homeMethodInfo(home.command.parameters.method);
    const auto& facts = home.prerequisites;
    const auto& settings = home.settings;
    return (settings.rawInputPolarity & facts.settings.inputMask) == facts.normallyOpenMask &&
        (!method.originInput || matchingTerminal(settings, facts.originTerminal, F::ORIGIN)) &&
        (method.limit == F::UNKNOWN || matchingTerminal(settings, facts.limitTerminal, method.limit));
}

uint64_t stepDeadline(const HomeContext& home) {
    if (home.phase == HomePhase::DETECT) return home.observationDeadlineUs;
    if (home.phase == HomePhase::SETTINGS && home.settings.phase == SettingsPhase::READBACK) return home.deadlineUs;
    return home.settings.writeDeadlineUs;
}

struct Step { uint16_t reg, count, value; bool write; };

Step plan(HomePhase phase) {
    switch (phase) {
    case HomePhase::POLICY: return {HOME_POLICY, 3, 0, false};
    case HomePhase::PROTECTION: return {FAULT_MASK, 1, 0, false};
    case HomePhase::ADMISSION_STATUS: case HomePhase::DETECT: return {STATUS_WORD, 1, 0, false};
    case HomePhase::START: return {CONTROL_WORD, 1, HOME_START, true};
    case HomePhase::SETTINGS: return {};
    }
    return {};
}

Status finish(HomeContext& home, ActionOutcome outcome, const Status& status) {
    home.outcome = outcome;
    home.status = status;
    home.state = outcome == ActionOutcome::ACKNOWLEDGED || outcome == ActionOutcome::OBSERVED ?
        ActionState::SUCCEEDED : ActionState::FAILED;
    return Ok();
}

void startSettings(HomeContext& home) {
    home.settings.servicedUs = home.servicedUs;
    home.phase = HomePhase::SETTINGS;
}

void schedulePoll(HomeContext& home) {
    home.eligibleUs = home.servicedUs + earlier(home.pollIntervalUs, home.observationDeadlineUs - home.servicedUs);
}

Status openedObservation(HomeContext& home) {
    if (home.command.completion == HomeCompletion::ACKNOWLEDGED)
        return finish(home, ActionOutcome::ACKNOWLEDGED, Ok());
    const uint64_t start = home.triggerEvidence.latestUs;
    const uint64_t configured = uint64_t(home.rawTimeoutMs) * 1000;
    const uint64_t budget = earlier(earlier(configured, home.command.observationLimitUs), home.deadlineUs - start);
    home.observationDeadlineUs = start + budget;
    if (home.servicedUs >= home.observationDeadlineUs)
        return finish(home, ActionOutcome::DEADLINE, expired());
    // Spread bounded correlation IDs across the configured window. The
    // requested interval is a lower bound, and the final wait ends at expiry.
    const uint64_t minimum = budget / MAX_OBSERVATIONS + (budget % MAX_OBSERVATIONS != 0);
    home.pollIntervalUs = home.command.pollIntervalUs > minimum ? home.command.pollIntervalUs : minimum;
    home.phase = HomePhase::DETECT;
    home.eligibleUs = home.servicedUs + earlier(home.command.pollIntervalUs, home.observationDeadlineUs - home.servicedUs);
    return Ok();
}

Status consume(HomeContext& home, const uint16_t* words, const ReadEvent& event) {
    switch (home.phase) {
    case HomePhase::POLICY:
        home.policyKnown = true;
        home.rawLoopMode = words[0]; home.rawTimeoutMs = words[1]; home.rawPowerOnHome = words[2];
        home.phase = HomePhase::PROTECTION;
        break;
    case HomePhase::PROTECTION: {
        home.faultMaskKnown = true;
        home.rawFaultMask = words[0];
        const auto& method = *homeMethodInfo(home.command.parameters.method);
        if (home.rawLoopMode > 1 || home.rawPowerOnHome > 1 ||
            (method.search == S::INDEX && home.rawLoopMode != 1))
            return finish(home, ActionOutcome::REPLY_ERROR,
                failure(MoveError::READINESS, "LC57BK loop or power-on home settings are incompatible"));
        if (home.command.completion == HomeCompletion::DETECTION && !home.rawTimeoutMs)
            return finish(home, ActionOutcome::REPLY_ERROR,
                unsupported(MoveError::READINESS, "LC57BK zero timeout has unresolved homing observation behavior"));
        if (home.prerequisites.settings.qualification.statusWordQualified) home.phase = HomePhase::ADMISSION_STATUS;
        else startSettings(home);
        break;
    }
    case HomePhase::ADMISSION_STATUS: {
        home.admissionStatusKnown = true;
        home.rawAdmissionStatus = words[0];
        const auto flags = Detail::decodeStatusWord(words[0]);
        if (!flags.ready || flags.alarm || flags.limit)
            return finish(home, ActionOutcome::REPLY_ERROR,
                failure(MoveError::READINESS, "LC57BK drive readiness or active limit refused homing"));
        startSettings(home);
        break;
    }
    case HomePhase::START: return openedObservation(home);
    case HomePhase::DETECT: {
        home.statusKnown = true;
        home.rawStatus = words[0];
        ++home.polls;
        const auto flags = Detail::decodeStatusWord(words[0]);
        const auto& method = *homeMethodInfo(home.command.parameters.method);
        if (flags.alarm || (flags.limit && method.limit == F::UNKNOWN))
            return finish(home, ActionOutcome::REPLY_ERROR,
                failure(MoveError::DRIVE_FAULT, "LC57BK homing reported an alarm or unexpected limit"));
        if (!flags.homeCompleteBit) {
            home.lowObserved = true;
            home.lowLatestUs = event.latestUs;
        } else if (home.lowObserved && event.earliestUs > home.lowLatestUs && !flags.limit) {
            home.detected = true;
            home.needsStop = home.postHomeTravel;
            return finish(home, ActionOutcome::OBSERVED, Ok());
        }
        if (home.servicedUs >= home.observationDeadlineUs)
            return finish(home, ActionOutcome::DEADLINE, expired());
        schedulePoll(home);
        break;
    }
    case HomePhase::SETTINGS: return invalid(MoveError::INVALID_STATE, "use the LC57BK settings sequence");
    }
    return Ok();
}

} // namespace

const HomeMethodInfo* homeMethodInfo(HomeMethod method) noexcept {
    const auto word = static_cast<uint8_t>(method);
    return word >= 4 && word <= 19 ? &METHODS[word - 4] : nullptr;
}

Status decodeHomingParameters(const HomingParametersObservation& observed, HomeParameters& output) noexcept {
    if (observed.rawMethod < 4 || observed.rawMethod > 19)
        return unsupported(MoveError::INVALID_REQUEST, "undocumented LC57BK home method");
    HomeParameters next;
    next.method = static_cast<HomeMethod>(observed.rawMethod);
    next.positionBits = joinPositionWords(observed.position.low, observed.position.high);
    next.searchSpeedRpm = observed.searchSpeedRpm; next.returnSpeedRpm = observed.returnSpeedRpm;
    next.accelerationMs = observed.accelerationMs; next.decelerationMs = observed.decelerationMs;
    uint16_t words[HOME_WORDS];
    const auto checked = encode(next, words);
    if (checked) output = next;
    return checked;
}

std::size_t buildHomingParameters(uint8_t address, const HomeParameters& params, uint8_t* output,
                                  std::size_t capacity) noexcept {
    uint16_t words[HOME_WORDS];
    if (!encode(params, words)) return 0;
    return buildWriteMultipleRegisters(address, HOME_PARAMETERS, words, HOME_WORDS, output, capacity);
}

Status prepareHome(HomeContext& output, const HomeCommand& command, const HomePrerequisites& facts,
                   uint32_t operation, uint64_t now, uint64_t deadline) noexcept {
    uint16_t words[HOME_WORDS];
    const auto checked = encode(command.parameters, words);
    if (!checked) return checked;
    const auto& method = *homeMethodInfo(command.parameters.method);
    if (command.completion > HomeCompletion::DETECTION || !command.pollIntervalUs ||
        ((command.completion == HomeCompletion::DETECTION) != (command.observationLimitUs != 0)))
        return invalid(MoveError::INVALID_OPTIONS, "invalid LC57BK home observation contract");
    if (!facts.fixtureQualified || facts.settings.binding.coordinateGeneration == UINT32_MAX ||
        facts.settings.qualification.variant > Variant::CLOSED_LOOP_RC ||
        (facts.normallyOpenMask & ~facts.settings.inputMask) ||
        (method.originInput && !terminalCovered(facts.originTerminal, facts.settings.inputMask)) ||
        (method.limit != F::UNKNOWN && !terminalCovered(facts.limitTerminal, facts.settings.inputMask)) ||
        (method.originInput && method.limit != F::UNKNOWN && facts.originTerminal == facts.limitTerminal))
        return invalid(MoveError::READINESS, "LC57BK home requires matching fixture and terminal facts");
    if (method.search == S::INDEX && (!encoderIndexCandidate(facts.settings.qualification.variant) || !facts.indexQualified))
        return unsupported(MoveError::READINESS, "LC57BK index home requires RC hardware with an accessible qualified Z signal");
    if (command.completion == HomeCompletion::DETECTION && !facts.settings.qualification.statusWordQualified)
        return unsupported(MoveError::READINESS, "LC57BK observed home detection requires qualified working status");
    if (command.completion != HomeCompletion::STAGE_ONLY && (!command.parameters.returnSpeedRpm ||
        ((method.search != S::INDEX || method.postHomeTravel) && !command.parameters.searchSpeedRpm)))
        return failure(MoveError::OPERATING_LIMIT, "LC57BK home needs positive active speed settings");

    HomeContext next;
    const auto staged = Detail::prepareSettings(next.settings, HOME_PARAMETERS, words, HOME_WORDS,
                                                facts.settings, operation, now, deadline);
    if (!staged) return staged;
    next.command = command; next.prerequisites = facts; next.postHomeTravel = method.postHomeTravel;
    next.operationId = operation; next.servicedUs = next.eligibleUs = now; next.deadlineUs = deadline;
    next.state = ActionState::ACTIVE;
    output = next;
    return Ok();
}

Status nextHome(const HomeContext& home, uint64_t now, PreparedHome& output) noexcept {
    if (home.state != ActionState::ACTIVE || now < home.servicedUs || now < home.eligibleUs)
        return invalid(MoveError::INVALID_STATE, "LC57BK home step is not eligible");
    if (now >= stepDeadline(home)) return expired();
    PreparedHome work;
    if (home.phase == HomePhase::SETTINGS) {
        const auto checked = nextSettings(home.settings, now, work);
        if (!checked) return checked;
    } else {
        const auto step = plan(home.phase);
        work.binding = home.prerequisites.settings.binding;
        work.operationId = home.operationId;
        work.reg = step.reg; work.count = step.count; work.value = step.value;
        work.function = step.write ? 6 : 3;
        work.singleWrite = SingleWrite::ACTION;
        work.deadlineUs = stepDeadline(home);
        const auto address = work.binding.read.target.address;
        work.length = step.write ?
            buildWriteSingleRegister(address, step.reg, step.value, work.singleWrite, work.bytes, sizeof(work.bytes)) :
            buildReadRegisters(address, step.reg, step.count, work.bytes, sizeof(work.bytes));
        if (!work.length) return invalid(MoveError::INVALID_STATE, "invalid reviewed LC57BK home step");
    }
    work.step = home.step;
    output = work;
    return Ok();
}

Status advanceHome(HomeContext& home, const ActionResponse& response, uint64_t now) noexcept {
    const auto& binding = home.prerequisites.settings.binding;
    const auto& event = response.wire.transport;
    if (home.state != ActionState::ACTIVE || event.step != home.step ||
        response.configurationGeneration != binding.read.configurationGeneration ||
        response.coordinateGeneration != binding.coordinateGeneration)
        return invalid(MoveError::WRONG_CORRELATION, "LC57BK home state, step or generation differs");

    if (home.phase == HomePhase::SETTINGS) {
        auto adjusted = response;
        adjusted.wire.transport.step = home.settings.step;
        const auto phase = home.settings.phase;
        const auto advanced = advanceSettings(home.settings, adjusted, now);
        if (!advanced) return advanced;
        home.servicedUs = home.eligibleUs = now;
        home.lastEvidence = home.settings.lastEvidence;
        if (home.settings.state == ActionState::FAILED)
            return finish(home, home.settings.outcome, home.settings.status);
        if (phase == SettingsPhase::INPUT_CONFIGURATION && !matchingFixture(home))
            return finish(home, ActionOutcome::REPLY_ERROR,
                failure(MoveError::READINESS, "LC57BK actual input assignments or polarity differ from the home fixture"));
        if (home.settings.state == ActionState::SUCCEEDED) {
            if (home.command.completion == HomeCompletion::STAGE_ONLY)
                return finish(home, ActionOutcome::OBSERVED, Ok());
            home.phase = HomePhase::START;
        }
        ++home.step;
        return Ok();
    }

    const auto step = plan(home.phase);
    const auto envelope = ProbeDetail::checkReadEvent(binding.read.target, home.operationId, home.step,
        home.servicedUs, stepDeadline(home), 8, event, now);
    if (!envelope) return envelope;
    const auto& wire = response.wire;
    const bool frame = event.kind == ReadEventKind::FRAME;
    if ((wire.txComplete && event.txAccepted != 8) ||
        (wire.responseConfirmed && (!frame || !event.qualified || !wire.txComplete)) ||
        (frame && event.qualified && event.earliestUs < home.eligibleUs))
        return invalid(MoveError::INVALID_EVENT, "invalid LC57BK home transport evidence");

    auto evidence = Detail::actionEvidence(step.reg, step.value, step.write, wire, now);
    uint16_t words[3] = {};
    if (frame && step.write)
        evidence.status = parseWriteSingleRegister(event.frame, event.length, binding.read.target.address, step.reg,
                                                   step.value, SingleWrite::ACTION, &evidence.frameError);
    else if (frame) {
        std::size_t count = 0;
        evidence.status = parseRegisters(event.frame, event.length, binding.read.target.address, step.reg,
            step.count, words, 3, count, &evidence.frameError);
    } else evidence.status = failure(MoveError::TRANSPORT_FAILURE, "LC57BK home exchange did not return a frame");
    const bool onTime = event.qualified && event.latestUs <= stepDeadline(home);
    const bool confirmed = frame && onTime && wire.responseConfirmed && !event.executionUnknown;
    if (step.write) {
        evidence.execution = Detail::writeExecution(evidence, confirmed);
        home.execution = evidence.execution;
        home.triggerEvidence = evidence;
        home.needsStop = home.coordinateMayHaveChanged = home.execution == ActionExecution::ACKNOWLEDGED ||
            home.execution == ActionExecution::UNKNOWN;
    }
    home.lastEvidence = evidence;
    home.servicedUs = home.eligibleUs = now;
    if (event.kind == ReadEventKind::CANCEL || response.cancelContinuation)
        return finish(home, ActionOutcome::CANCELLED, failure(MoveError::CANCELLED, "LC57BK home locally cancelled"));
    if (event.kind == ReadEventKind::DEADLINE || (event.qualified && !onTime))
        return finish(home, ActionOutcome::DEADLINE, expired());
    if (!frame) return finish(home, ActionOutcome::TRANSPORT_ERROR, evidence.status);
    if (!event.qualified)
        return finish(home, ActionOutcome::TIMING_UNQUALIFIED, failure(MoveError::TIMING_UNQUALIFIED, "LC57BK home timing is unqualified"));
    if (!evidence.status) return finish(home, ActionOutcome::REPLY_ERROR, evidence.status);
    if (!confirmed)
        return finish(home, ActionOutcome::UNCONFIRMED_RESPONSE, failure(MoveError::UNCONFIRMED_RESPONSE, "LC57BK home response is unconfirmed"));
    const auto consumed = consume(home, words, event);
    if (home.state == ActionState::ACTIVE) ++home.step;
    return consumed;
}

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
