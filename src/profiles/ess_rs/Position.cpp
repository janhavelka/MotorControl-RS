// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/ess_rs/Position.h"
#include "MotorControlRS/profiles/ess_rs/Registers.h"
#include "ActionEvidence.h"
#include <cstring>
#include <limits>

namespace MotorControlRS { namespace ESS_RS {
namespace {
Status invalid(MoveError reason, const char* message) {
    return Status(Err::INVALID_CONFIG, static_cast<int32_t>(reason), message);
}
Status failed(MoveError reason, const char* message) {
    return Status(Err::ILLEGAL_VALUE, static_cast<int32_t>(reason), message);
}
// Wired bench 10 P3/E1: within a power cycle the drive reads pairs high word
// first even at 0x0019 = 1. Order 1 is refused for every target write before TX
// until a restart measurement establishes it. Reads still decode either order.
Status orderOneRefused() {
    return Status(Err::UNSUPPORTED, static_cast<int32_t>(MoveError::STALE_CONFIGURATION),
        "position targets are measured at word order 0 only");
}
bool sameTarget(const ReadTarget& a, const ReadTarget& b) {
    return a.id == b.id && a.address == b.address && a.generation == b.generation;
}
constexpr uint16_t RUNNING = static_cast<uint16_t>(MotionStatusBit::RUNNING);
constexpr uint16_t ARRIVED = static_cast<uint16_t>(MotionStatusBit::IN_POSITION);
constexpr uint16_t FAULTS = static_cast<uint16_t>(MotionStatusBit::ALARM) |
    static_cast<uint16_t>(MotionStatusBit::RELEASED);
// Wired bench 11 (0x4EEA/0x0029): bits 5/6 are soft-limit overtravel flags, a
// normal drive reaction. A set flag still refuses a start; during a move it
// ends the move SOFT_LIMIT, not DRIVE_FAULT.
constexpr uint16_t SOFT_LIMITS = static_cast<uint16_t>(MotionStatusBit::POSITIVE_SOFT_LIMIT) |
    static_cast<uint16_t>(MotionStatusBit::NEGATIVE_SOFT_LIMIT);
bool verifying(const MoveContext& c) {
    return c.request.setup == MoveSetup::VERIFY_AND_UPDATE && c.step == 0;
}
bool staging(const MoveContext& c) { return !verifying(c) && c.step < c.triggerStep; }
std::size_t requestLength(const MoveContext& c) {
    return staging(c) && c.setupCount > 1 ? 9 + 2 * c.setupCount : READ_REQUEST_LEN;
}
uint64_t prerequisiteDeadline(const MovePrerequisites& p) {
    const uint64_t motion = evidenceAgeDeadline(p.observedUs, p.maximumAgeUs);
    return p.inputEvidenceDeadlineUs < motion ? p.inputEvidenceDeadlineUs : motion;
}
uint64_t readinessDeadline(const MoveContext& c) {
    if (c.interruption == PositionInterruption::INTERRUPT_CURRENT)
        return evidenceAgeDeadline(c.stored.qualifiedUs, c.stored.maximumAgeUs);
    return prerequisiteDeadline(c.prerequisites);
}
uint64_t stepDeadline(const MoveContext& c) {
    const uint64_t readiness = readinessDeadline(c);
    return c.step <= c.triggerStep && readiness < c.deadlineUs ? readiness : c.deadlineUs;
}
Status expiredStep(const MoveContext& c) {
    return stepDeadline(c) < c.deadlineUs ?
        failed(MoveError::READINESS, "move readiness expired before write completion") :
        failed(MoveError::DEADLINE_EXPIRED, "move deadline expired");
}
void finish(MoveContext& c, ActionOutcome outcome, Status status) {
    c.outcome = outcome; c.status = status;
    c.state = (outcome == ActionOutcome::OBSERVED || outcome == ActionOutcome::ACKNOWLEDGED)
        ? ActionState::SUCCEEDED : ActionState::FAILED;
    // FC10 has no documented atomic-application guarantee, even on an exception.
    // A failed operation after any setup TX cannot establish untouched parameters.
    c.uncertain = c.state == ActionState::FAILED &&
        (c.stagingEvidence.txAccepted || c.stagingEvidence.executionUnknown ||
         (c.triggerEvidence.txAccepted && c.execution != ActionExecution::REJECTED) ||
         c.triggerEvidence.executionUnknown);
}
void wait(MoveContext& c, uint64_t nowUs, bool runningEarlier = false) {
    ++c.step;
    const uint64_t remaining = c.deadlineUs - nowUs;
    const uint32_t interval = runningEarlier && c.options.runningPollIntervalUs ?
        c.options.runningPollIntervalUs : c.options.pollIntervalUs;
    c.eligibleUs = interval >= remaining ? c.deadlineUs : nowUs + interval;
}
// Function manual p70 prints the 0x0024/25 range as -0xFFFFFFF ~ 0xFFFFFFFF, and p12
// answers out-of-range data with exception 07. That row is malformed: its bounds differ
// in width. The symmetric +/-0x0FFFFFFF used here is an interpretation of the row, not
// a measured drive limit. It narrows the signed 32-bit wire encoding.
constexpr int64_t MAXIMUM_TARGET_MAGNITUDE = 0x0FFFFFFF;
bool targetInRange(int64_t native) {
    return native >= -MAXIMUM_TARGET_MAGNITUDE && native <= MAXIMUM_TARGET_MAGNITUDE;
}
bool targetBitsInRange(uint32_t bits) {
    // Two's-complement view: bits above the positive bound are negative magnitudes.
    return bits <= static_cast<uint32_t>(MAXIMUM_TARGET_MAGNITUDE) ||
        bits >= 0u - static_cast<uint32_t>(MAXIMUM_TARGET_MAGNITUDE);
}
void beginMove(MoveContext& c, const ReadTarget& target, uint32_t id,
               uint64_t now, uint64_t deadline, const ActionOptions& options) {
    c.target = target; c.operationId = id; c.options = options;
    c.state = ActionState::ACTIVE;
    c.startedUs = c.servicedUs = c.eligibleUs = now; c.deadlineUs = deadline;
    c.triggerStep = c.request.setup == MoveSetup::VERIFY_AND_UPDATE ? 2 : 1;
    if (c.request.setup == MoveSetup::USE_STORED) { c.step = c.triggerStep; c.setupCount = 0; }
}
uint16_t observationCount(const MoveContext& c) {
    // 0x0006/7 alarm and motion; 0x0008 inputs when stop/release or limit terminals are assigned.
    return c.prerequisites.positionFeedbackMatchesCommand ? 7 :
        (c.prerequisites.stopInputMask | c.prerequisites.limitInputMask) ? 3 : 2;
}
uint16_t startValue(bool relative, PositionInterruption interruption) {
    return static_cast<uint16_t>(MotionCommandBit::START_POSITION) |
        (relative ? 0 : static_cast<uint16_t>(MotionCommandBit::ABSOLUTE_POSITION)) |
        (interruption == PositionInterruption::INTERRUPT_CURRENT ?
            static_cast<uint16_t>(MotionCommandBit::INTERRUPT_POSITION) : 0);
}
} // namespace

uint16_t positionSpeedLimit(uint16_t subdivision, const PositionLimits& limits) noexcept {
    if (subdivision < 400 || subdivision > 51200 || !limits.maximumRpm ||
        limits.maximumRpm > 3000 || !limits.maximumCommandRate || limits.minimumRampTime > 2000)
        return 0;
    const uint64_t rateRpm = static_cast<uint64_t>(limits.maximumCommandRate) * 60 / subdivision;
    return static_cast<uint16_t>(rateRpm < limits.maximumRpm ? rateRpm : limits.maximumRpm);
}
Status checkPositionLimits(uint16_t subdivision, uint16_t rpm, uint16_t acceleration,
                           uint16_t deceleration, const PositionLimits& limits) noexcept {
    if (subdivision < 400 || subdivision > 51200)
        return invalid(MoveError::UNRESOLVED_UNITS, "active drive subdivision is required for position speed limits");
    const uint16_t ceiling = positionSpeedLimit(subdivision, limits);
    if (!ceiling) return invalid(MoveError::OPERATING_LIMIT, "invalid position operating limits");
    if (!rpm || rpm > ceiling)
        return failed(MoveError::OPERATING_LIMIT, "position speed exceeds RPM/subdivision limit; use settings to see maximum rpm");
    if (acceleration < limits.minimumRampTime || deceleration < limits.minimumRampTime ||
        acceleration > 2000 || deceleration > 2000)
        return failed(MoveError::OPERATING_LIMIT, "position ramps outside operating limits (default 100..2000 ms)");
    return Ok();
}

std::size_t buildReadPositionProfile(uint8_t address, uint8_t* out, std::size_t capacity) noexcept {
    return buildReadRegisters(address, Registers::POSITION_START_SPEED, 6, out, capacity);
}
Status parsePositionProfile(const uint8_t* frame, std::size_t length, uint8_t address,
                            WordOrder order, PositionProfile& output) noexcept {
    uint16_t words[6] = {}; std::size_t count = 0;
    Status status = parseRegisters(frame, length, address, 6, words, 6, count);
    if (!status) return status;
    PositionProfile parsed;
    parsed.startSpeed = words[0]; parsed.accelerationTime = words[1];
    parsed.decelerationTime = words[2]; parsed.speed = words[3];
    status = decodeUint32(words + 4, 2, order, parsed.targetBits);
    if (!status) return status;
    output = parsed; return Ok();
}
std::size_t buildWritePositionProfile(uint8_t address, const PositionProfile& profile,
                                     WordOrder order, uint8_t* out, std::size_t capacity) noexcept {
    // Order 1 is refused for every pair write until a restart measures it (wired bench 10 P3/E1).
    if (profile.accelerationTime > 2000 || profile.decelerationTime > 2000 || profile.speed > 3000 ||
        !targetBitsInRange(profile.targetBits) || order != WordOrder::HIGH_WORD_FIRST)
        return 0;
    uint16_t words[5] = {profile.accelerationTime, profile.decelerationTime, profile.speed, 0, 0};
    if (!encodeUint32(profile.targetBits, order, words + 3, 2)) return 0;
    return buildWriteMultipleRegisters(address, Registers::POSITION_ACCELERATION_TIME, words, 5, out, capacity);
}
std::size_t buildStartPosition(uint8_t address, bool relative, uint8_t* out, std::size_t capacity) noexcept {
    return buildStartPosition(address, relative, PositionInterruption::IGNORE, out, capacity);
}
std::size_t buildStartPosition(uint8_t address, bool relative, PositionInterruption interruption,
                               uint8_t* out, std::size_t capacity) noexcept {
    if (interruption > PositionInterruption::INTERRUPT_CURRENT) return 0;
    return buildWriteSingleRegister(address, Registers::MOTION_COMMAND, startValue(relative, interruption), out, capacity);
}

static Status prepareNative(MoveContext& output, const PositionCommand& command,
        uint32_t id, uint32_t bits, bool relative, uint64_t now, uint64_t deadline) noexcept {
    if (!command.target.id || !command.target.generation || !isValidAddress(command.target.address))
        return invalid(MoveError::INVALID_TARGET, "invalid native position target");
    if (!id) return invalid(MoveError::INVALID_OPERATION, "zero move id");
    if (deadline <= now) return invalid(MoveError::INVALID_DEADLINE, "expired move deadline");
    if (command.setup > MoveSetup::USE_STORED) return invalid(MoveError::INVALID_OPTIONS, "invalid move setup policy");
    if (command.interruption > PositionInterruption::INTERRUPT_CURRENT ||
        (command.interruption == PositionInterruption::INTERRUPT_CURRENT && command.setup != MoveSetup::USE_STORED))
        return invalid(MoveError::INVALID_OPTIONS, "position interruption requires native stored-profile setup");
    if (!command.speedRpm || command.speedRpm > 3000 || command.accelerationTime > 2000 ||
        command.decelerationTime > 2000 || (relative && !bits) || !targetBitsInRange(bits))
        return invalid(MoveError::INVALID_REQUEST, "invalid native position parameters");
    const Status limits = checkPositionLimits(command.subdivision, command.speedRpm,
        command.accelerationTime, command.decelerationTime, command.limits);
    if (!limits) return limits;
    if (command.wordOrder == WordOrder::LOW_WORD_FIRST) return orderOneRefused();
    MoveContext prepared;
    prepared.admission = MoveAdmission::NATIVE_INTENT;
    prepared.prerequisites.subdivision = command.subdivision;
    prepared.prerequisites.limits = command.limits;
    prepared.request.position.relative = relative;
    prepared.request.setup = command.setup;
    prepared.words[0] = command.accelerationTime; prepared.words[1] = command.decelerationTime;
    prepared.words[2] = command.speedRpm;
    const Status encoded = encodeUint32(bits, command.wordOrder, prepared.words + 3, 2);
    if (!encoded) return encoded;
    const Status access = validateWriteMultipleRegistersRequest(command.target.address,
        Registers::POSITION_ACCELERATION_TIME, prepared.words, 5);
    if (!access) return access;
    if (command.interruption == PositionInterruption::INTERRUPT_CURRENT) {
        const StoredPositionQualification& stored = command.stored;
        if (!command.configurationGeneration || !stored.originalOperationId || stored.originalOperationId == id ||
            !sameTarget(command.target, stored.target) ||
            command.configurationGeneration != stored.configurationGeneration ||
            command.subdivision != stored.subdivision || command.wordOrder != stored.wordOrder ||
            relative != stored.relative || bits != stored.profile.targetBits ||
            command.accelerationTime != stored.profile.accelerationTime ||
            command.decelerationTime != stored.profile.decelerationTime || command.speedRpm != stored.profile.speed)
            return invalid(MoveError::STALE_CONFIGURATION, "interrupt candidate does not match independently qualified stored profile");
        if (stored.profile.startSpeed > 3000)
            return invalid(MoveError::INVALID_REQUEST, "stored raw position start speed is outside its documented range");
        if (!stored.qualified || !evidenceAgeValid(stored.qualifiedUs, now, stored.maximumAgeUs))
            return invalid(MoveError::READINESS, "fresh independent stored position qualification is required");
        prepared.interruption = command.interruption;
        prepared.stored = stored;
        prepared.request.position.configurationGeneration = command.configurationGeneration;
    }
    beginMove(prepared, command.target, id, now, deadline, ActionOptions());
    output = prepared; return Ok();
}
Status PositionCommand::prepareRelative(MoveContext& out, uint32_t id, uint32_t bits,
        uint64_t now, uint64_t deadline) const noexcept {
    return prepareNative(out, *this, id, bits, true, now, deadline);
}
Status PositionCommand::prepareAbsolute(MoveContext& out, uint32_t id, uint32_t bits,
        uint64_t now, uint64_t deadline) const noexcept {
    return prepareNative(out, *this, id, bits, false, now, deadline);
}

static Status prepareMove(MoveContext& output, const AxisConfig& axis, const AxisReference* reference,
        uint32_t operationId, const MoveRequest& request, const MovePrerequisites& prerequisites,
        uint64_t nowUs, uint64_t deadlineUs, const ActionOptions& options) noexcept {
    if (request.setup > MoveSetup::USE_STORED) return invalid(MoveError::INVALID_OPTIONS, "invalid move setup policy");
    if (!axis.target.id || !axis.target.generation || !isValidAddress(axis.target.address))
        return invalid(MoveError::INVALID_TARGET, "invalid move target");
    if (!operationId) return invalid(MoveError::INVALID_OPERATION, "zero move id");
    if (deadlineUs <= nowUs) return invalid(MoveError::INVALID_DEADLINE, "expired move deadline");
    if (!options.pollIntervalUs || !options.maxPolls || options.maxPolls > ACTION_MAX_POLLS ||
        (options.runningPollIntervalUs && options.runningPollIntervalUs < options.pollIntervalUs))
        return invalid(MoveError::INVALID_OPTIONS, "invalid bounded move observation policy");
    if (request.position.relative && request.position.basis != RelativeBasis::ACTUAL)
        return Status(Err::UNSUPPORTED, static_cast<int32_t>(MoveError::UNRESOLVED_BASIS),
            "ESS finite relative move requires the verified actual-position basis");
    if (!sameTarget(axis.target, prerequisites.target) ||
        axis.generation != prerequisites.configurationGeneration)
        return invalid(MoveError::STALE_CONFIGURATION, "move prerequisite binding mismatch");
    if (!prerequisites.commandUnitsVerified)
        return invalid(MoveError::UNRESOLVED_UNITS, "device command increment interpretation is unresolved");
    if (request.position.relative && !prerequisites.relativeBasisVerified)
        return invalid(MoveError::UNRESOLVED_BASIS, "relative basis is unresolved for this configuration");
    // An unwrapped absolute device-native target needs no current-position
    // reference. Arithmetic/limits decide when metadata is actually required;
    // absent reference leaves displacement unknown rather than inventing one.
    // A relative move also consumes an established reference, for its endpoint and limits.
    if (reference && (reference->nativeKnown ?
            reference->basis != RelativeBasis::ACTUAL || !reference->stationary || !reference->idle :
            !request.position.relative))
        return invalid(MoveError::READINESS, "supplied move reference must be idle stationary actual command coordinates");
    if (request.ramp != MoveRamp::VERIFIED_CONFIGURED || !prerequisites.configuredRampVerified ||
        prerequisites.accelerationTime > 2000 || prerequisites.decelerationTime > 2000)
        return invalid(MoveError::UNRESOLVED_RAMP, "verified configured native ramps are required");
    if (!request.speedRpm || request.speedRpm > 3000 || !prerequisites.startSpeedKnown ||
        prerequisites.startSpeed > request.speedRpm)
        return invalid(MoveError::INVALID_REQUEST, "invalid speed or unresolved configured start speed");
    const Status limits = checkPositionLimits(prerequisites.subdivision, request.speedRpm,
        prerequisites.accelerationTime, prerequisites.decelerationTime, prerequisites.limits);
    if (!limits) return limits;
    if (!prerequisites.wordOrderKnown || prerequisites.wordOrder > WordOrder::LOW_WORD_FIRST)
        return invalid(MoveError::STALE_CONFIGURATION, "move word order is unresolved");
    if (prerequisites.wordOrder == WordOrder::LOW_WORD_FIRST) return orderOneRefused();
    if (!prerequisites.readinessQualified || !prerequisites.serialInputsPermit ||
        !evidenceAgeValid(prerequisites.observedUs, nowUs, prerequisites.maximumAgeUs) ||
        nowUs >= prerequisites.inputEvidenceDeadlineUs ||
        prerequisites.rawAlarm || (prerequisites.rawMotion & (FAULTS | SOFT_LIMITS | RUNNING)))
        return invalid(MoveError::READINESS, "fresh enabled stationary alarm-free serial readiness is required");
    MoveContext prepared;
    // Position preparation consumes only an established native reference. Its
    // cached nowUs must not substitute for this operation's admission time.
    AxisReference currentReference;
    if (reference && reference->nativeKnown) {
        currentReference = *reference; currentReference.nowUs = nowUs;
        reference = &currentReference;
    }
    const Status arithmetic = preparePosition(request.position, axis, reference, prepared.prepared);
    if (!arithmetic) return arithmetic;
    if (prepared.prepared.endpointKnown && reference && reference->nativeKnown) {
        const uint64_t readinessEnd = prerequisiteDeadline(prerequisites);
        const uint64_t writeEnd = readinessEnd < deadlineUs ? readinessEnd : deadlineUs;
        if (evidenceAgeDeadline(reference->observedUs, reference->maximumAgeUs) < writeEnd)
            return invalid(MoveError::READINESS, "native reference freshness must cover both write budgets");
        prepared.reference = *reference;
    }
    if (prerequisites.positionFeedbackMatchesCommand &&
        (!reference || !reference->nativeKnown || !reference->stationary ||
         reference->basis != RelativeBasis::ACTUAL || !prepared.prepared.endpointKnown ||
         prepared.prepared.endpointNative == reference->nativePosition ||
         prepared.prepared.endpointNative < std::numeric_limits<int32_t>::min() ||
         prepared.prepared.endpointNative > std::numeric_limits<int32_t>::max()))
        return invalid(MoveError::READINESS, "endpoint observation requires a fresh changed command-coordinate reference");
    if (prepared.prepared.zeroDisplacement)
        return failed(MoveError::INVALID_REQUEST, "effective relative displacement is zero");
    const int64_t native = prepared.prepared.effectiveNative;
    if (!targetInRange(native))
        return failed(MoveError::INVALID_REQUEST, "target exceeds the +/-0x0FFFFFFF position range");
    if (native < 0 && !prerequisites.negativeTwosComplementVerified)
        return invalid(MoveError::UNRESOLVED_SIGN, "negative ESS position encoding is unresolved");
    prepared.words[0] = prerequisites.accelerationTime;
    prepared.words[1] = prerequisites.decelerationTime;
    prepared.words[2] = request.speedRpm;
    const Status pair = encodeInt32(static_cast<int32_t>(native), prerequisites.wordOrder, prepared.words + 3, 2);
    if (!pair) return pair;
    const Status access = validateWriteMultipleRegistersRequest(axis.target.address,
        Registers::POSITION_ACCELERATION_TIME, prepared.words, 5);
    if (!access) return access;
    prepared.request = request; prepared.prerequisites = prerequisites;
    beginMove(prepared, axis.target, operationId, nowUs, deadlineUs, options);
    output = prepared;
    return Ok();
}

Status prepareMoveRelative(MoveContext& output, const AxisConfig& axis, const AxisReference* reference,
        uint32_t id, const MoveRequest& request, const MovePrerequisites& prerequisites,
        uint64_t now, uint64_t deadline, const ActionOptions& options) noexcept {
    if (!request.position.relative || request.position.wrapped)
        return invalid(MoveError::INVALID_REQUEST, "relative preparation requires an unwrapped relative request");
    return prepareMove(output, axis, reference, id, request, prerequisites, now, deadline, options);
}
Status prepareMoveAbsolute(MoveContext& output, const AxisConfig& axis, const AxisReference* reference,
        uint32_t id, const MoveRequest& request, const MovePrerequisites& prerequisites,
        uint64_t now, uint64_t deadline, const ActionOptions& options) noexcept {
    if (request.position.relative || request.position.wrapped)
        return invalid(MoveError::INVALID_REQUEST, "absolute preparation requires an unwrapped absolute request");
    return prepareMove(output, axis, reference, id, request, prerequisites, now, deadline, options);
}
Status prepareMoveAngle(MoveContext& output, const AxisConfig& axis, const AxisReference* reference,
        uint32_t id, const MoveRequest& request, const MovePrerequisites& prerequisites,
        uint64_t now, uint64_t deadline, const ActionOptions& options) noexcept {
    if (request.position.relative || !request.position.wrapped)
        return invalid(MoveError::INVALID_REQUEST, "angle preparation requires an explicit wrapped request");
    return prepareMove(output, axis, reference, id, request, prerequisites, now, deadline, options);
}

Status nextMove(const MoveContext& c, uint64_t nowUs, PreparedMove& output) noexcept {
    if (c.state == ActionState::EMPTY) return invalid(MoveError::INVALID_STATE, "move is empty");
    if (nowUs < c.servicedUs) return invalid(MoveError::CLOCK_ERROR, "move clock moved backwards");
    PreparedMove next;
    next.target = c.target; next.operationId = c.operationId; next.step = c.step;
    next.deadlineUs = stepDeadline(c); next.eligibleUs = c.eligibleUs;
    if (c.state != ActionState::ACTIVE) { output = next; return Ok(); }
    if (nowUs >= c.deadlineUs) return failed(MoveError::DEADLINE_EXPIRED, "move deadline expired");
    if (nowUs >= next.deadlineUs) return expiredStep(c);
    if (nowUs < c.eligibleUs) { next.kind = ActionWork::WAIT; output = next; return Ok(); }
    next.kind = ActionWork::TRANSACTION; next.write = !verifying(c) && c.step <= c.triggerStep;
    if (verifying(c)) {
        next.function = 3; next.reg = Registers::POSITION_ACCELERATION_TIME; next.count = 5;
        next.length = buildReadRegisters(c.target.address, next.reg, next.count, next.bytes, sizeof(next.bytes));
    } else if (staging(c)) {
        next.function = c.setupCount == 1 ? 6 : 16;
        next.reg = Registers::POSITION_ACCELERATION_TIME + c.setupOffset; next.count = c.setupCount;
        next.value = c.words[c.setupOffset];
        next.length = c.setupCount == 1 ?
            buildWriteSingleRegister(c.target.address, next.reg, next.value, next.bytes, sizeof(next.bytes)) :
            buildWriteMultipleRegisters(c.target.address, next.reg, c.words + c.setupOffset, next.count,
                next.bytes, sizeof(next.bytes));
    } else if (c.step == c.triggerStep) {
        next.function = 6; next.reg = Registers::MOTION_COMMAND;
        next.value = startValue(c.request.position.relative, c.interruption); next.count = 1;
        next.length = buildStartPosition(c.target.address, c.request.position.relative, c.interruption, next.bytes, sizeof(next.bytes));
    } else {
        next.function = 3; next.reg = Registers::ERROR_CODE; next.count = observationCount(c);
        next.length = buildReadRegisters(c.target.address, next.reg, next.count, next.bytes, sizeof(next.bytes));
    }
    if (!next.length) return invalid(MoveError::INVALID_STATE, "invalid move frame");
    output = next;
    return Ok();
}

Status advanceMove(MoveContext& c, const ActionEvent& supplied, uint64_t nowUs) noexcept {
    const ReadEvent& event = supplied.transport;
    if (c.state != ActionState::ACTIVE) return invalid(MoveError::INVALID_STATE, "move is not active");
    if (!sameTarget(c.target, event.target) || c.operationId != event.operationId || c.step != event.step)
        return invalid(MoveError::WRONG_CORRELATION, "move event correlation mismatch");
    if (nowUs < c.servicedUs) return invalid(MoveError::CLOCK_ERROR, "move clock moved backwards");
    const std::size_t expectedTx = requestLength(c);
    if (event.kind > ReadEventKind::DEADLINE || event.txAccepted > expectedTx ||
        (supplied.txComplete && event.txAccepted != expectedTx))
        return invalid(MoveError::INVALID_EVENT, "invalid move transport envelope");
    if (event.kind == ReadEventKind::FRAME) {
        if (!event.frame || event.txAccepted != expectedTx || !supplied.txComplete ||
            (event.qualified && (event.earliestUs < c.eligibleUs || event.earliestUs > event.latestUs || event.latestUs > nowUs)) ||
            (!event.qualified && (event.earliestUs || event.latestUs)))
            return invalid(MoveError::INVALID_EVENT, "invalid move frame envelope");
    } else if ((!event.frame && event.length) || event.qualified || event.earliestUs || event.latestUs ||
        supplied.responseConfirmed || (event.kind == ReadEventKind::DEADLINE && nowUs < stepDeadline(c)))
        return invalid(MoveError::INVALID_EVENT, "invalid local move event envelope");
    ActionEvidence evidence;
    Detail::copyActionEvidence(evidence, supplied, c.step, nowUs);
    const bool checking = verifying(c), setting = staging(c), triggering = c.step == c.triggerStep;
    uint16_t words[7] = {}; std::size_t count = 0;
    if (event.kind == ReadEventKind::FRAME) {
        if (checking) evidence.status = parseRegisters(event.frame, event.length, c.target.address, 5,
            words, 5, count, &evidence.frameError);
        else if (setting) evidence.status = c.setupCount == 1 ?
            parseWriteSingleRegister(event.frame, event.length, c.target.address,
                Registers::POSITION_ACCELERATION_TIME + c.setupOffset, c.words[c.setupOffset], &evidence.frameError) :
            parseWriteMultipleRegisters(event.frame, event.length, c.target.address,
                Registers::POSITION_ACCELERATION_TIME + c.setupOffset, c.setupCount, &evidence.frameError);
        else if (triggering) evidence.status = parseWriteSingleRegister(event.frame, event.length, c.target.address,
            Registers::MOTION_COMMAND, startValue(c.request.position.relative, c.interruption), &evidence.frameError);
        else evidence.status = parseRegisters(event.frame, event.length, c.target.address, observationCount(c),
            words, 7, count, &evidence.frameError);
    } else if (event.kind == ReadEventKind::CANCEL)
        evidence.status = failed(MoveError::CANCELLED, "move locally cancelled");
    else if (event.kind == ReadEventKind::DEADLINE)
        evidence.status = expiredStep(c);
    else evidence.status = failed(MoveError::TRANSPORT_FAILURE, "move transport failed");
    if (checking) {
        c.verificationEvidence = evidence;
        c.verificationLength = event.length < sizeof(c.verificationRaw) ? event.length : sizeof(c.verificationRaw);
        if (c.verificationLength) std::memcpy(c.verificationRaw, event.frame, c.verificationLength);
    } else if (setting) {
        c.stagingEvidence = evidence; c.setupExecution = Detail::classifyWrite(evidence, event.latestUs <= stepDeadline(c));
        c.stagingApplied = c.setupExecution == ActionExecution::ACKNOWLEDGED;
    } else if (triggering) { c.triggerEvidence = evidence; c.execution = Detail::classifyWrite(evidence, event.latestUs <= stepDeadline(c)); }
    c.servicedUs = nowUs;
    if (event.kind == ReadEventKind::CANCEL) finish(c, ActionOutcome::CANCELLED, evidence.status);
    else if (event.kind == ReadEventKind::DEADLINE) finish(c, ActionOutcome::DEADLINE, evidence.status);
    else if (event.kind == ReadEventKind::TRANSPORT_FAILURE) finish(c, ActionOutcome::TRANSPORT_ERROR, evidence.status);
    else if (!event.qualified) finish(c, ActionOutcome::TIMING_UNQUALIFIED,
        failed(MoveError::TIMING_UNQUALIFIED, "move closure timing is unqualified"));
    else if (event.latestUs > stepDeadline(c)) finish(c, ActionOutcome::DEADLINE, expiredStep(c));
    else if (!evidence.status) finish(c, ActionOutcome::REPLY_ERROR, evidence.status);
    else if ((!supplied.responseConfirmed || ((setting || triggering) && event.executionUnknown)) &&
             (!triggering || c.admission == MoveAdmission::NATIVE_INTENT))
        finish(c, ActionOutcome::UNCONFIRMED_RESPONSE,
        failed(MoveError::UNCONFIRMED_RESPONSE, "frame source is not confirmed as the drive"));
    else if (triggering && c.admission == MoveAdmission::NATIVE_INTENT)
        finish(c, ActionOutcome::ACKNOWLEDGED, Ok());
    else if (c.step <= c.triggerStep) {
        if (nowUs >= c.deadlineUs) finish(c, ActionOutcome::DEADLINE,
            failed(MoveError::DEADLINE_EXPIRED, "no budget for the next move step"));
        else if (!triggering && nowUs >= stepDeadline(c))
            finish(c, ActionOutcome::DEADLINE, expiredStep(c));
        else if (checking) {
            c.verificationKnown = true;
            std::memcpy(c.verificationWords, words, sizeof(c.verificationWords));
            unsigned scalars = 0, changed = 0;
            for (unsigned i = 0; i < 3; ++i) if (words[i] != c.words[i]) { ++scalars; changed = i; }
            const bool pairChanged = words[3] != c.words[3] || words[4] != c.words[4];
            if (!scalars && !pairChanged) c.setupCount = 0;
            else if (scalars == 1 && !pairChanged) { c.setupOffset = changed; c.setupCount = 1; }
            else if (!scalars) { c.setupOffset = 3; c.setupCount = 2; }
            // Mixed changes use one reviewed full block, faster than several round trips.
            c.step = c.setupCount ? c.triggerStep - 1 : c.triggerStep;
            c.eligibleUs = nowUs;
        }
        else if (setting) { ++c.step; c.eligibleUs = nowUs; }
        else wait(c, nowUs);
    } else {
        const bool runningEarlier = c.runningObserved;
        ++c.polls; c.lastObservation = evidence; c.observationKnown = true;
        c.rawAlarm = words[0]; c.rawMotion = words[1];
        if (observationCount(c) >= 3) {
            c.rawInputs = words[2];
            const uint8_t active = static_cast<uint8_t>((words[2] ^ c.prerequisites.stopInputActiveLow) &
                c.prerequisites.stopInputMask & 15u);
            if (active && !c.stopInputObserved) { c.stopInputObserved = true; c.stopInputEvidence = evidence; }
            const uint8_t limit = static_cast<uint8_t>((words[2] ^ c.prerequisites.limitInputActiveLow) &
                c.prerequisites.limitInputMask & 15u);
            if (limit && !c.limitInputObserved) { c.limitInputObserved = true; c.limitInputEvidence = evidence; }
        }
        bool endpointMatch = false;
        if (c.prerequisites.positionFeedbackMatchesCommand) {
            decodeInt32(words + 4, 2, c.prerequisites.wordOrder, c.observedPosition);
            c.observedSpeed = words[6];
            endpointMatch = c.execution == ActionExecution::ACKNOWLEDGED &&
                !words[0] && !(words[1] & (RUNNING | FAULTS | SOFT_LIMITS)) && (words[1] & ARRIVED) &&
                !words[6] && c.observedPosition == c.prepared.endpointNative;
        }
        if (!endpointMatch) c.positionMatchEvidence = ActionEvidence();
        if (words[0] || (words[1] & FAULTS)) finish(c, ActionOutcome::REPLY_ERROR,
            failed(MoveError::DRIVE_FAULT, "drive alarm or release interrupted the move"));
        else if (words[1] & SOFT_LIMITS) finish(c, ActionOutcome::REPLY_ERROR,
            failed(MoveError::SOFT_LIMIT, "drive reported a soft-limit overtravel flag; the move is not complete"));
        else if (words[1] & RUNNING) {
            if (!c.runningObserved) c.activityEvidence = evidence;
            c.runningObserved = true; c.stoppedPolls = 0;
        } else if (c.runningObserved && (words[1] & ARRIVED) &&
                   (!c.prerequisites.positionFeedbackMatchesCommand || !c.observedSpeed)) {
            c.completion = ActionCompletion::OBSERVED;
            // Reported, never a failure: tested moves report delta 99 for 100 commands,
            // and the 0x010B window's unit is undocumented, so no tolerance is applied.
            c.positionMismatch = c.prerequisites.positionFeedbackMatchesCommand && c.prepared.endpointKnown &&
                c.observedPosition != c.prepared.endpointNative;
            finish(c, ActionOutcome::OBSERVED, Ok());
        } else if (c.stopInputObserved) {
            // Wired bench 07: a stop input ends the move short of its target and
            // the drive never reports arrival, so polling to the deadline adds nothing.
            finish(c, ActionOutcome::REPLY_ERROR,
                failed(MoveError::STOP_INPUT, "a stop or release input was reported active; motion stopped before arrival"));
        } else if (c.limitInputObserved) {
            // Wired bench 11: a limit input stops motion toward it without any
            // motion-status flag or alarm; only the input word shows the cause.
            finish(c, ActionOutcome::REPLY_ERROR,
                failed(MoveError::LIMIT_INPUT, "a limit input was reported active; motion stopped before arrival"));
        } else if (c.runningObserved && !(words[1] & ARRIVED) && ++c.stoppedPolls >= STOPPED_SHORT_POLLS) {
            finish(c, ActionOutcome::REPLY_ERROR,
                failed(MoveError::STOPPED_SHORT, "motion stopped before arrival; no stop input was reported"));
        }
        if (c.state == ActionState::ACTIVE && endpointMatch) {
            if (c.positionMatchEvidence.length) {
                c.positionConfirmed = true; c.completion = ActionCompletion::OBSERVED;
                finish(c, ActionOutcome::OBSERVED, Ok());
            } else c.positionMatchEvidence = evidence;
        }
        if (c.state == ActionState::ACTIVE) {
            if (c.polls >= c.options.maxPolls) finish(c, ActionOutcome::OBSERVATION_LIMIT,
                failed(MoveError::OBSERVATION_LIMIT, "fresh move completion was not observed"));
            else if (nowUs >= c.deadlineUs) finish(c, ActionOutcome::DEADLINE,
                failed(MoveError::DEADLINE_EXPIRED, "no budget for another move observation"));
            else wait(c, nowUs, runningEarlier);
        }
    }
    if (c.state == ActionState::FAILED) c.failureEvidence = evidence;
    return Ok();
}
}} // namespace MotorControlRS::ESS_RS
