// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Velocity.h"
#include "ActionEvidence.h"
#include "InputPolicy.h"
#include "ReadStatus.h"
#include "../../AxisVelocity.h"
#include "../../ProbeEvidence.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {
namespace {
constexpr uint16_t JOG_PROFILE = 0x2409, CONTROL_WORD = 0x2402;
constexpr uint16_t JOG_POSITIVE = 0x38, JOG_NEGATIVE = 0x58, JOG_STOP = 0, EMERGENCY_STOP = 0x40;
constexpr uint16_t MAX_SPEED_WORD = 3000, MAX_RAMP_MS = 32767;
constexpr uint8_t MAX_POLLS = 64;
static_assert(8 + MAX_POLLS < UINT8_MAX, "jog step correlation stays within one byte");

struct Step { uint8_t function; uint16_t reg, count, value; };

Status invalid(VelocityError detail, const char* message) {
    return Status(Err::INVALID_CONFIG, static_cast<int32_t>(detail), message);
}
Status unsupported(VelocityError detail, const char* message) {
    return Status(Err::UNSUPPORTED, static_cast<int32_t>(detail), message);
}
Status failure(VelocityError detail, const char* message) {
    return Status(Err::ILLEGAL_VALUE, static_cast<int32_t>(detail), message);
}
uint16_t startWord(JogDirection direction) { return direction == JogDirection::POSITIVE ? JOG_POSITIVE : JOG_NEGATIVE; }
uint16_t triggerWord(const VelocityContext& context) {
    if (!context.storedSegmentSpeed) return startWord(context.command.direction);
    const uint16_t base = context.segmentSpeed.direction == JogDirection::POSITIVE ? 0x30 : 0x50;
    return static_cast<uint16_t>(base + static_cast<uint8_t>(context.segmentSpeed.index));
}
VelocityPhase setupPhase(const VelocityContext& context) {
    return context.storedSegmentSpeed ? VelocityPhase::CHECK_SEGMENT_SPEED : VelocityPhase::STAGING;
}
uint64_t earlier(uint64_t a, uint64_t b) { return a < b ? a : b; }
bool validSpeedLimit(uint16_t word) { return word && word <= MAX_SPEED_WORD; }

Step stepFor(const VelocityContext& context) {
    switch (context.phase) {
    case VelocityPhase::INPUT_CONFIGURATION: return {3, Detail::INPUT_CONFIGURATION, Detail::INPUT_CONFIGURATION_WORDS, 0};
    case VelocityPhase::INPUT_STATE: return {3, Detail::INPUT_STATE, 1, 0};
    case VelocityPhase::ADMISSION_STATUS: case VelocityPhase::OBSERVING: return {3, STATUS_WORD, 1, 0};
    case VelocityPhase::STAGING: return {0x10, JOG_PROFILE, 3, 0};
    case VelocityPhase::VERIFY_STAGING: return {3, JOG_PROFILE, 3, 0};
    case VelocityPhase::CHECK_SEGMENT_SPEED:
        return {3, static_cast<uint16_t>(segmentAddress(context.segmentSpeed.index) + 3), 1, 0};
    case VelocityPhase::TRIGGER: return {6, CONTROL_WORD, 1, triggerWord(context)};
    case VelocityPhase::STOPPING:
        return {6, CONTROL_WORD, 1, context.storedSegmentSpeed ? EMERGENCY_STOP : JOG_STOP};
    }
    return {0, 0, 0, 0};
}
const ActionBinding& stepBinding(const VelocityContext& context) {
    return context.phase == VelocityPhase::STOPPING ? context.stopBinding : context.binding;
}
uint64_t dispatchDeadline(const VelocityContext& context) {
    if (context.phase == VelocityPhase::STOPPING) return context.stopDispatchDeadlineUs;
    return context.phase == VelocityPhase::OBSERVING ? context.stopDueUs : context.startDispatchDeadlineUs;
}

uint64_t wireDeadline(const VelocityContext& context) {
    // Settle a possibly transmitted start by expiry so recovery and stop have their own budget.
    // Let an admitted status read settle across expiry before dispatching the stop.
    return context.phase == VelocityPhase::STOPPING || context.phase == VelocityPhase::OBSERVING
        ? context.deadlineUs : context.stopDueUs;
}

void retainFailure(VelocityContext& context, ActionOutcome outcome, const Status& status) {
    if (context.outcome == ActionOutcome::NONE) {
        context.outcome = outcome;
        context.status = status;
    }
}
void finish(VelocityContext& context, ActionOutcome outcome, const Status& status) {
    retainFailure(context, outcome, status);
    context.state = context.outcome == ActionOutcome::ACKNOWLEDGED ? ActionState::SUCCEEDED : ActionState::FAILED;
}
void noteLateService(VelocityContext& context, uint64_t now) {
    if (context.needsStop && (now >= context.stopDispatchDeadlineUs ||
        (now > context.stopDueUs && now - context.stopDueUs > context.options.pollIntervalUs))) {
        context.serviceMissed = true;
        retainFailure(context, ActionOutcome::DEADLINE, failure(VelocityError::SERVICE_MISSED, "LC57BK jog stop service was late"));
    }
}
void expireStop(VelocityContext& context) {
    context.stopOutcome = ActionOutcome::DEADLINE;
    context.stopStatus = failure(VelocityError::DEADLINE_EXPIRED, "LC57BK jog stop dispatch expired");
    finish(context, context.stopOutcome, context.stopStatus);
}
void beginStop(VelocityContext& context, uint64_t now) {
    context.phase = VelocityPhase::STOPPING;
    context.eligibleUs = now;
    ++context.step;
    noteLateService(context, now);
    if (now >= context.stopDispatchDeadlineUs) expireStop(context);
}
void failOrStop(VelocityContext& context, ActionOutcome outcome, const Status& status, uint64_t now) {
    if (context.needsStop) {
        retainFailure(context, outcome, status);
        beginStop(context, now);
    } else finish(context, outcome, status);
}
void nextPoll(VelocityContext& context) {
    const uint64_t remaining = context.stopDueUs - context.servicedUs;
    const uint64_t delay = context.polls >= context.options.maxPolls ? remaining : earlier(remaining, context.options.pollIntervalUs);
    context.eligibleUs = context.servicedUs + delay;
}

Status validateCommand(const JogCommand& command, const VelocityPrerequisites& facts) {
    if (command.direction == JogDirection::UNSPECIFIED || command.direction > JogDirection::NEGATIVE)
        return invalid(VelocityError::INVALID_REQUEST, "LC57BK jog requires a positive or negative direction");
    if (command.ramp != VelocityRamp::VERIFIED_CONFIGURED)
        return unsupported(VelocityError::UNRESOLVED_RAMP, "LC57BK requires verified-configured millisecond jog ramps");
    if (command.stop.behavior != StopBehavior::PROFILE_NORMAL || command.stop.deviceQueue != DeviceQueue::UNSPECIFIED ||
        command.stop.customDeceleration)
        return unsupported(VelocityError::UNSUPPORTED_CAPABILITY, "LC57BK bounded jog requires profile normal stop with unspecified device queue");
    if (!command.speedWord) return failure(VelocityError::ZERO_SPEED, "zero is a jog setting, not a velocity run");
    if (!validSpeedLimit(facts.maximumSpeedWord) || command.speedWord > facts.maximumSpeedWord ||
        !facts.minimumRampMs || facts.minimumRampMs > MAX_RAMP_MS ||
        command.accelerationMs < facts.minimumRampMs || command.accelerationMs > MAX_RAMP_MS ||
        command.decelerationMs < facts.minimumRampMs || command.decelerationMs > MAX_RAMP_MS)
        return failure(VelocityError::INVALID_REQUEST, "LC57BK jog speed or ramp is outside the declared operating envelope");
    return Ok();
}
Status initialize(VelocityContext& context, const JogCommand& command, const VelocityPrerequisites& facts,
                  uint32_t operation, const VelocityOptions& options, uint64_t now, uint64_t deadline) {
    if (!context.storedSegmentSpeed) {
        const auto checked = validateCommand(command, facts);
        if (!checked) return checked;
    }
    const auto valid = validateReadBinding(facts.binding.read);
    if (!valid) return invalid(VelocityError::INVALID_TARGET, valid.msg);
    if (!facts.binding.coordinateGeneration || !sameReadBinding(facts.binding.read, facts.qualification.binding) ||
        facts.qualification.variant > Variant::CLOSED_LOOP_RC)
        return invalid(VelocityError::STALE_CONFIGURATION, "LC57BK jog qualification belongs to another binding");
    if (!operation) return invalid(VelocityError::INVALID_OPERATION, "zero LC57BK jog operation ID");
    if (!command.durationUs) return invalid(VelocityError::INVALID_REQUEST, "bounded LC57BK jog requires a nonzero duration");
    if (deadline <= now || uint64_t(command.durationUs) + options.stopDispatchWindowUs >= deadline - now)
        return invalid(VelocityError::INVALID_DEADLINE, "LC57BK jog requires separate original stop dispatch and wire deadlines");
    if (!options.pollIntervalUs || !options.maxPolls || options.maxPolls > MAX_POLLS || !options.stopDispatchWindowUs ||
        uint64_t(options.maxPolls) * options.pollIntervalUs < command.durationUs)
        return invalid(VelocityError::INVALID_OPTIONS, "LC57BK jog polling and stop service options do not cover the duration");
    if (!Detail::validInputPolicy(facts.inputMask, facts.inputValue))
        return invalid(VelocityError::INVALID_REQUEST, "invalid LC57BK jog raw input mask or value");
    if (!facts.inputTriggerInhibited || !stationaryEvidence(facts.qualification, facts.binding.read, now, facts.maximumAgeUs))
        return invalid(VelocityError::READINESS, "current stationary and inhibited input-trigger evidence required for LC57BK jog");
    context.binding = context.stopBinding = facts.binding;
    context.prerequisites = facts;
    context.command = command;
    context.options = options;
    context.operationId = operation;
    context.startedUs = context.servicedUs = context.eligibleUs = now;
    context.deadlineUs = deadline;
    context.stopDueUs = now + command.durationUs;
    context.stopDispatchDeadlineUs = context.stopDueUs + options.stopDispatchWindowUs;
    context.startDispatchDeadlineUs = earlier(context.stopDueUs,
        evidenceAgeDeadline(facts.qualification.stationaryObservedUs, facts.maximumAgeUs));
    context.words[0] = command.speedWord; context.words[1] = command.accelerationMs; context.words[2] = command.decelerationMs;
    context.state = ActionState::ACTIVE;
    return Ok();
}

Status parseStep(const VelocityContext& context, const Step& step, const ReadEvent& event,
                 uint16_t (&words)[Detail::INPUT_CONFIGURATION_WORDS], FrameError& error) {
    const uint8_t address = stepBinding(context).read.target.address;
    if (step.function == 0x10)
        return parseWriteMultipleRegisters(event.frame, event.length, address, step.reg, context.words, step.count, &error);
    if (step.function == 6)
        return parseWriteSingleRegister(event.frame, event.length, address, step.reg, step.value, SingleWrite::ACTION, &error);
    std::size_t count = 0;
    return parseRegisters(event.frame, event.length, address, step.reg, step.count, words, Detail::INPUT_CONFIGURATION_WORDS, count, &error);
}
void recordEvidence(VelocityContext& context, ActionStepObservation& evidence, bool confirmed) {
    if (evidence.write) {
        evidence.execution = Detail::writeExecution(evidence, confirmed);
        switch (context.phase) {
        case VelocityPhase::STAGING:
            context.setupExecution = evidence.execution;
            context.stagingEvidence = evidence;
            break;
        case VelocityPhase::TRIGGER:
            context.execution = evidence.execution;
            context.triggerEvidence = evidence;
            context.needsStop = evidence.execution == ActionExecution::ACKNOWLEDGED || evidence.execution == ActionExecution::UNKNOWN;
            break;
        case VelocityPhase::STOPPING:
            context.stopExecution = evidence.execution;
            context.stopEvidence = evidence;
            if (evidence.execution == ActionExecution::ACKNOWLEDGED) context.needsStop = false;
            break;
        default: break;
        }
    }
    if (context.phase != VelocityPhase::STOPPING) context.lastEvidence = evidence;
}
Status consume(VelocityContext& context, const uint16_t (&words)[Detail::INPUT_CONFIGURATION_WORDS]) {
    switch (context.phase) {
    case VelocityPhase::INPUT_CONFIGURATION:
        Detail::decodeInputConfiguration(words, context.rawInputPolarity, context.rawAssignments);
        context.phase = VelocityPhase::INPUT_STATE;
        break;
    case VelocityPhase::INPUT_STATE:
        context.rawInputs = words[0];
        if (!Detail::matchingInputState(context.rawAssignments, context.rawInputs,
                                      context.prerequisites.inputMask, context.prerequisites.inputValue))
            return failure(VelocityError::READINESS, "LC57BK jog input policy does not cover the observed assignments and levels");
        context.phase = context.prerequisites.qualification.statusWordQualified ? VelocityPhase::ADMISSION_STATUS : setupPhase(context);
        break;
    case VelocityPhase::ADMISSION_STATUS: {
        context.rawAdmissionStatus = words[0];
        context.admissionStatusKnown = true;
        const auto flags = Detail::decodeStatusWord(words[0]);
        if (!flags.ready || flags.alarm || flags.limit)
            return failure(VelocityError::READINESS, "LC57BK ready, alarm or limit state refused jog start");
        context.phase = setupPhase(context);
        break;
    }
    case VelocityPhase::STAGING:
        context.phase = VelocityPhase::VERIFY_STAGING;
        break;
    case VelocityPhase::VERIFY_STAGING:
        for (uint8_t i = 0; i < 3; ++i)
            if (words[i] != context.words[i]) return failure(VelocityError::STALE_CONFIGURATION, "LC57BK jog profile differs from staging");
        context.stagingVerified = true;
        context.phase = VelocityPhase::TRIGGER;
        break;
    case VelocityPhase::CHECK_SEGMENT_SPEED:
        context.storedSpeedKnown = true;
        context.storedSpeedRpm = words[0];
        if (!words[0] || words[0] > context.segmentSpeed.maximumRpm)
            return failure(VelocityError::INVALID_REQUEST, "LC57BK stored speed exceeds the declared operating envelope");
        context.phase = VelocityPhase::TRIGGER;
        break;
    case VelocityPhase::TRIGGER:
        context.phase = VelocityPhase::OBSERVING;
        break;
    case VelocityPhase::OBSERVING:
        ++context.polls;
        context.lastObservation = context.lastEvidence;
        context.rawStatus = words[0];
        context.observationKnown = true;
        if (context.prerequisites.qualification.statusWordQualified) {
            context.flags = Detail::decodeStatusWord(words[0]);
            if (context.flags.alarm || context.flags.limit)
                return failure(VelocityError::DRIVE_FAULT, "LC57BK jog reported an alarm or limit");
        }
        break;
    case VelocityPhase::STOPPING:
        return invalid(VelocityError::INVALID_STATE, "LC57BK jog stop requires its checked disposition");
    }
    return Ok();
}
} // namespace

Status prepareNativeVelocity(VelocityContext& output, const JogCommand& command, const VelocityPrerequisites& facts,
                            uint32_t operation, const VelocityOptions& options, uint64_t now, uint64_t deadline) noexcept {
    VelocityContext next;
    const auto status = initialize(next, command, facts, operation, options, now, deadline);
    if (status) output = next;
    return status;
}

Status prepareSegmentSpeed(VelocityContext& output, const SegmentSpeedCommand& command,
        const VelocityPrerequisites& facts, uint32_t operation, const VelocityOptions& options, uint64_t now,
        uint64_t deadline) noexcept {
    if (command.requireObservedStop)
        return unsupported(VelocityError::UNSUPPORTED_CAPABILITY, "LC57BK segment-speed stop has no qualified standstill witness");
    if (!validSegment(command.index) || command.direction == JogDirection::UNSPECIFIED ||
        command.direction > JogDirection::NEGATIVE || !validSpeedLimit(command.maximumRpm))
        return invalid(VelocityError::INVALID_REQUEST, "invalid LC57BK segment-speed index, direction or RPM limit");
    VelocityContext next;
    next.storedSegmentSpeed = true;
    next.segmentSpeed = command;
    JogCommand timing;
    timing.direction = command.direction;
    timing.durationUs = command.durationUs;
    const auto admitted = initialize(next, timing, facts, operation, options, now, deadline);
    if (admitted) output = next;
    return admitted;
}

Status prepareVelocity(VelocityContext& output, const JogCommand& owned, const VelocityRequest& request,
                       const AxisConfig& axis, const VelocityPrerequisites& facts, uint32_t operation,
                       const VelocityOptions& options, uint64_t now, uint64_t deadline) noexcept {
    if (!ProbeDetail::sameTarget(axis.target, facts.binding.read.target) || axis.generation != facts.binding.coordinateGeneration ||
        request.configurationGeneration != axis.generation)
        return invalid(VelocityError::STALE_CONFIGURATION, "LC57BK velocity axis target or coordinate generation differs");
    if (!facts.rawWordsPerRpm.numerator || !facts.rawWordsPerRpm.denominator || facts.rawWordsPerRpm.source != ScaleSource::QUALIFIED)
        return unsupported(VelocityError::UNRESOLVED_UNITS, "LC57BK jog requires an independently qualified raw-words-per-rpm scale");
    if (request.ramp != VelocityRamp::VERIFIED_CONFIGURED || request.acceleration != 0 || request.deceleration != 0)
        return unsupported(VelocityError::UNRESOLVED_RAMP, "LC57BK common velocity requires explicit configured jog ramps");
    if (request.jerk != 0 || request.blending || request.liveUpdate)
        return unsupported(VelocityError::UNSUPPORTED_CAPABILITY, "LC57BK common velocity excludes jerk, blending and live update");
    if (request.unit.position == PositionUnit::ENCODER_COUNTS)
        return unsupported(VelocityError::UNRESOLVED_UNITS, "LC57BK jog does not qualify encoder velocity units");
    if (!validSpeedLimit(facts.maximumSpeedWord))
        return failure(VelocityError::INVALID_REQUEST, "LC57BK jog requires a positive declared speed-word limit within 3000");
    VelocityContext next;
    int16_t signedWord = 0;
    const auto converted = detail::prepareScaledVelocityWord(request, axis, facts.rawWordsPerRpm, facts.maximumSpeedWord,
        signedWord, next.requestedWords, next.roundingErrorRpm);
    if (!converted) return Status(converted.code, VELOCITY_AXIS_ERROR_BASE + converted.detail, converted.msg);
    JogCommand command = owned;
    command.direction = signedWord < 0 ? JogDirection::NEGATIVE : JogDirection::POSITIVE;
    command.speedWord = static_cast<uint16_t>(signedWord < 0 ? -signedWord : signedWord);
    command.ramp = request.ramp;
    command.stop = request.stop;
    command.durationUs = request.durationUs;
    const auto prepared = initialize(next, command, facts, operation, options, now, deadline);
    if (!prepared) return prepared;
    next.common = true;
    output = next;
    return Ok();
}

Status serviceVelocity(VelocityContext& context, uint64_t now) noexcept {
    if (context.state == ActionState::EMPTY) return invalid(VelocityError::INVALID_STATE, "LC57BK jog is empty");
    if (now < context.servicedUs) return invalid(VelocityError::CLOCK_ERROR, "LC57BK jog clock moved backwards");
    if (context.state != ActionState::ACTIVE) return Ok();
    context.servicedUs = now;
    if (context.phase == VelocityPhase::STOPPING) {
        noteLateService(context, now);
        if (now >= context.stopDispatchDeadlineUs) expireStop(context);
    } else if (context.phase == VelocityPhase::OBSERVING) {
        if (now >= context.stopDueUs) beginStop(context, now);
    } else if (now >= context.startDispatchDeadlineUs) {
        finish(context, ActionOutcome::DEADLINE, failure(VelocityError::DEADLINE_EXPIRED, "LC57BK jog start dispatch expired"));
    }
    return Ok();
}

Status rebindVelocityStop(VelocityContext& context, const ActionBinding& binding, uint64_t now) noexcept {
    const auto& evidence = context.stopEvidence;
    if (context.state != ActionState::ACTIVE || context.phase != VelocityPhase::STOPPING || !context.needsStop ||
        context.stopRebound || context.stopExecution != ActionExecution::NOT_TRANSMITTED || context.stopOutcome != ActionOutcome::NONE ||
        evidence.txAccepted || evidence.txComplete || evidence.executionUnknown || evidence.deliveredUs)
        return invalid(VelocityError::INVALID_STATE, "LC57BK jog stop is not a never-transmitted continuation");
    auto expected = context.stopBinding;
    if (binding.read.target.generation <= expected.read.target.generation)
        return invalid(VelocityError::WRONG_CORRELATION, "LC57BK jog stop recovery needs a newer target binding");
    expected.read.target.generation = binding.read.target.generation;
    if (!sameReadBinding(binding.read, expected.read) || binding.coordinateGeneration != expected.coordinateGeneration)
        return invalid(VelocityError::WRONG_CORRELATION, "LC57BK jog stop recovery target or tuple differs");
    if (now < context.servicedUs) return invalid(VelocityError::CLOCK_ERROR, "LC57BK jog recovery clock moved backwards");
    if (now >= context.stopDispatchDeadlineUs)
        return failure(VelocityError::DEADLINE_EXPIRED, "LC57BK jog stop dispatch expired during recovery");
    context.stopBinding = binding;
    context.stopRebound = true;
    context.servicedUs = context.eligibleUs = now;
    noteLateService(context, now);
    return Ok();
}

Status nextVelocity(const VelocityContext& context, uint64_t now, PreparedVelocity& output) noexcept {
    if (context.state != ActionState::ACTIVE) return invalid(VelocityError::INVALID_STATE, "LC57BK jog is not active");
    if (now < context.servicedUs) return invalid(VelocityError::CLOCK_ERROR, "LC57BK jog clock moved backwards");
    const uint64_t dispatch = dispatchDeadline(context);
    if (now >= dispatch) return failure(VelocityError::DEADLINE_EXPIRED, "LC57BK jog step dispatch expired");
    if (now < context.eligibleUs) return invalid(VelocityError::INVALID_STATE, "LC57BK jog step is not yet due");
    const auto step = stepFor(context);
    PreparedVelocity work;
    work.binding = stepBinding(context); work.operationId = context.operationId; work.step = context.step;
    work.function = step.function; work.reg = step.reg; work.count = step.count; work.value = step.value;
    work.urgent = context.phase == VelocityPhase::STOPPING;
    work.deadlineUs = wireDeadline(context); work.dispatchDeadlineUs = dispatch;
    const uint8_t address = work.binding.read.target.address;
    switch (step.function) {
    case 3: work.length = buildReadRegisters(address, step.reg, step.count, work.bytes, sizeof(work.bytes)); break;
    case 6: work.length = buildWriteSingleRegister(address, step.reg, step.value, SingleWrite::ACTION, work.bytes, sizeof(work.bytes)); break;
    case 0x10: work.length = buildWriteMultipleRegisters(address, step.reg, context.words, step.count, work.bytes, sizeof(work.bytes)); break;
    default: break;
    }
    if (!work.length) return invalid(VelocityError::INVALID_STATE, "invalid LC57BK jog transaction");
    output = work;
    return Ok();
}

Status advanceVelocity(VelocityContext& context, const ActionResponse& response, uint64_t now) noexcept {
    if (context.state != ActionState::ACTIVE) return invalid(VelocityError::INVALID_STATE, "LC57BK jog is not active");
    const auto& binding = stepBinding(context);
    if (response.configurationGeneration != binding.read.configurationGeneration || response.coordinateGeneration != binding.coordinateGeneration)
        return invalid(VelocityError::WRONG_CORRELATION, "LC57BK jog event generation differs");
    const auto step = stepFor(context);
    const std::size_t requestLength = step.function == 0x10 ? VELOCITY_REQUEST_BYTES : 8;
    const auto& supplied = response.wire;
    const auto& event = supplied.transport;
    const auto envelope = ProbeDetail::checkReadEvent(binding.read.target, context.operationId, context.step,
        context.servicedUs, dispatchDeadline(context), requestLength, event, now);
    if (!envelope) {
        switch (static_cast<ReadError>(envelope.detail)) {
        case ReadError::CLOCK_ERROR: return invalid(VelocityError::CLOCK_ERROR, envelope.msg);
        case ReadError::WRONG_CORRELATION: return invalid(VelocityError::WRONG_CORRELATION, envelope.msg);
        default: return invalid(VelocityError::INVALID_EVENT, envelope.msg);
        }
    }
    const bool frame = event.kind == ReadEventKind::FRAME;
    if ((supplied.txComplete && event.txAccepted != requestLength) ||
        (supplied.responseConfirmed && (!frame || !event.qualified || !supplied.txComplete)) ||
        (frame && event.qualified && event.earliestUs < context.eligibleUs))
        return invalid(VelocityError::INVALID_EVENT, "invalid LC57BK jog transport evidence");

    auto evidence = Detail::actionEvidence(step.reg, step.value, step.function != 3, supplied, now);
    uint16_t words[Detail::INPUT_CONFIGURATION_WORDS] = {};
    if (frame) evidence.status = parseStep(context, step, event, words, evidence.frameError);
    else if (event.kind == ReadEventKind::CANCEL)
        evidence.status = failure(VelocityError::CANCELLED, "LC57BK jog locally cancelled");
    else if (event.kind == ReadEventKind::DEADLINE)
        evidence.status = failure(VelocityError::DEADLINE_EXPIRED, "LC57BK jog transaction expired");
    else evidence.status = failure(VelocityError::TRANSPORT_FAILURE, "LC57BK jog transport failed");
    const bool onTime = event.qualified && event.latestUs <= wireDeadline(context);
    const bool confirmed = frame && onTime && supplied.responseConfirmed && !event.executionUnknown;
    recordEvidence(context, evidence, confirmed);
    context.servicedUs = now;

    ActionOutcome outcome = ActionOutcome::NONE;
    Status status = evidence.status;
    if (event.kind == ReadEventKind::CANCEL || response.cancelContinuation) {
        outcome = ActionOutcome::CANCELLED;
        status = failure(VelocityError::CANCELLED, "LC57BK jog locally cancelled");
    } else if (event.kind == ReadEventKind::DEADLINE && context.phase == VelocityPhase::OBSERVING &&
               !event.txAccepted && !event.executionUnknown && now >= context.stopDueUs && now < context.deadlineUs) {
        beginStop(context, now);
        return Ok();
    } else if (event.kind == ReadEventKind::DEADLINE || (frame && event.qualified && !onTime)) {
        outcome = ActionOutcome::DEADLINE;
        status = failure(VelocityError::DEADLINE_EXPIRED, "LC57BK jog transaction expired");
    } else if (!frame) outcome = ActionOutcome::TRANSPORT_ERROR;
    else if (!event.qualified) {
        outcome = ActionOutcome::TIMING_UNQUALIFIED;
        status = failure(VelocityError::TIMING_UNQUALIFIED, "LC57BK jog closure timing is unqualified");
    } else if (!status) outcome = ActionOutcome::REPLY_ERROR;
    else if (!confirmed) {
        outcome = ActionOutcome::UNCONFIRMED_RESPONSE;
        status = failure(VelocityError::UNCONFIRMED_RESPONSE, "LC57BK jog response source is unconfirmed");
    }

    if (context.phase == VelocityPhase::STOPPING) {
        if (outcome != ActionOutcome::CANCELLED && !event.txAccepted && !event.executionUnknown && now >= context.stopDispatchDeadlineUs)
            noteLateService(context, now);
        context.stopOutcome = outcome == ActionOutcome::NONE ? ActionOutcome::ACKNOWLEDGED : outcome;
        context.stopStatus = status;
        finish(context, context.stopOutcome, status);
    } else if (outcome == ActionOutcome::CANCELLED) {
        finish(context, outcome, status);
    } else if (outcome != ActionOutcome::NONE) {
        failOrStop(context, outcome, status, now);
    } else {
        const auto consumed = consume(context, words);
        if (!consumed) failOrStop(context, ActionOutcome::REPLY_ERROR, consumed, now);
        else if (context.phase == VelocityPhase::OBSERVING && now >= context.stopDueUs) beginStop(context, now);
        else {
            ++context.step;
            context.eligibleUs = now;
            if (context.phase == VelocityPhase::OBSERVING) nextPoll(context);
            else if (now >= context.startDispatchDeadlineUs)
                finish(context, ActionOutcome::DEADLINE, failure(VelocityError::DEADLINE_EXPIRED, "LC57BK jog start dispatch expired"));
        }
    }
    return Ok();
}

JogOwnership ownedJog(const VelocityContext& context) noexcept {
    JogOwnership owner;
    if (context.storedSegmentSpeed) return owner;
    owner.binding = context.stopBinding;
    owner.operationId = context.operationId;
    owner.startWord = context.command.direction == JogDirection::UNSPECIFIED ? 0 : startWord(context.command.direction);
    owner.mayBeActive = context.needsStop;
    const auto& evidence = context.stopEvidence;
    owner.stopMayHaveTransmitted = evidence.txAccepted || evidence.txComplete || evidence.executionUnknown ||
        context.stopExecution != ActionExecution::NOT_TRANSMITTED;
    return owner;
}

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
