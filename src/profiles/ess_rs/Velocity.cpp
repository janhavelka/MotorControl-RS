// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/ess_rs/Velocity.h"
#include "MotorControlRS/profiles/ess_rs/Registers.h"
#include "ActionEvidence.h"
#include <cstring>
#include <limits>
#include <cmath>

namespace MotorControlRS { namespace ESS_RS {
namespace {
Status invalid(VelocityError e, const char* text) { return Status(Err::INVALID_CONFIG, static_cast<int32_t>(e), text); }
Status failed(VelocityError e, const char* text) { return Status(Err::ILLEGAL_VALUE, static_cast<int32_t>(e), text); }
Status unsupported(const char* text) {
    return Status(Err::UNSUPPORTED, static_cast<int32_t>(VelocityError::UNSUPPORTED_CAPABILITY), text);
}
bool sameTarget(const ReadTarget& a, const ReadTarget& b) {
    return a.id == b.id && a.address == b.address && a.generation == b.generation;
}
constexpr uint16_t RUNNING = static_cast<uint16_t>(MotionStatusBit::RUNNING);
constexpr uint16_t FAULTS = static_cast<uint16_t>(MotionStatusBit::ALARM) |
    static_cast<uint16_t>(MotionStatusBit::RELEASED);
// Wired bench 11 (0x4EEA/0x0029): bits 5/6 are soft-limit overtravel flags, a
// normal drive reaction. A set flag still refuses a start; during a run it is
// a SOFT_LIMIT witness and the timed stop keeps its schedule.
constexpr uint16_t SOFT_LIMITS = static_cast<uint16_t>(MotionStatusBit::POSITIVE_SOFT_LIMIT) |
    static_cast<uint16_t>(MotionStatusBit::NEGATIVE_SOFT_LIMIT);
uint16_t observationCount(const VelocityPrerequisites& p) {
    // 0x0006/7 alarm and motion; 0x0008 inputs when stop/release or limit terminals are assigned.
    return (p.stopInputMask | p.limitInputMask) ? 3 : 2;
}
uint64_t sum(uint64_t a, uint64_t b) {
    return b > std::numeric_limits<uint64_t>::max() - a ? std::numeric_limits<uint64_t>::max() : a + b;
}
uint64_t stepDeadline(const VelocityContext& c) {
    if (c.phase == VelocityPhase::STOPPING) return c.deadlineUs;
    uint64_t deadline = c.stopDueUs;
    if (c.phase != VelocityPhase::OBSERVING) {
        const uint64_t readiness = evidenceAgeDeadline(c.prerequisites.observedUs, c.prerequisites.maximumAgeUs);
        if (readiness < deadline) deadline = readiness;
    }
    return deadline;
}
Status expiry(const VelocityContext& c) {
    return stepDeadline(c) < c.stopDueUs ? failed(VelocityError::READINESS, "velocity readiness expired") :
        failed(VelocityError::DEADLINE_EXPIRED, "velocity step deadline expired");
}
void finish(VelocityContext& c, ActionOutcome outcome, Status status) {
    c.outcome = outcome; c.status = status;
    c.state = outcome == ActionOutcome::OBSERVED ? ActionState::SUCCEEDED : ActionState::FAILED;
    c.uncertain = c.state == ActionState::FAILED &&
        (c.stagingEvidence.txAccepted || c.stagingEvidence.executionUnknown ||
         c.triggerEvidence.txAccepted || c.triggerEvidence.executionUnknown);
}
void retainFailure(VelocityContext& c, ActionOutcome outcome, Status status, const ActionEvidence* evidence = nullptr) {
    if (c.outcome != ActionOutcome::NONE) return;
    c.outcome = outcome; c.status = status;
    if (evidence) c.failureEvidence = *evidence;
    c.uncertain = c.stagingEvidence.txAccepted || c.stagingEvidence.executionUnknown ||
        c.triggerEvidence.txAccepted || c.triggerEvidence.executionUnknown;
}
void beginStop(VelocityContext& c, uint64_t now) {
    if (c.needsStop && now > sum(c.stopDueUs, c.options.pollIntervalUs)) {
        c.serviceMissed = true;
        retainFailure(c, ActionOutcome::DEADLINE,
            failed(VelocityError::SERVICE_MISSED, "finite velocity stop service obligation missed"));
    }
    if (now >= c.deadlineUs) {
        const auto outcome = c.outcome == ActionOutcome::NONE ? ActionOutcome::DEADLINE : c.outcome;
        const Status status = c.outcome == ActionOutcome::NONE ?
            failed(VelocityError::DEADLINE_EXPIRED, "velocity expired without stop settlement") : c.status;
        finish(c, outcome, status); return;
    }
    const Status prepared = ESS_RS::prepareStop(c.stop, c.target, c.operationId, c.request.stop,
        now, c.deadlineUs, c.options);
    if (!prepared) { finish(c, ActionOutcome::REPLY_ERROR, prepared); return; }
    c.phase = VelocityPhase::STOPPING; ++c.step; c.eligibleUs = now;
}
void failStep(VelocityContext& c, ActionOutcome outcome, Status status, const ActionEvidence& evidence, uint64_t now) {
    retainFailure(c, outcome, status, &evidence);
    if (c.needsStop && now < c.deadlineUs) beginStop(c, now);
    else finish(c, c.outcome, c.status);
}
void wait(VelocityContext& c, uint64_t now) {
    ++c.step;
    c.eligibleUs = sum(now, c.options.pollIntervalUs);
    if (c.eligibleUs > c.stopDueUs) c.eligibleUs = c.stopDueUs;
}
} // namespace

Status rampWord(uint16_t speedRpm, double rpmPerSecond, Rounding rounding,
                uint16_t& word, double& requestedMs) noexcept {
    if (!speedRpm || !std::isfinite(rpmPerSecond) || rpmPerSecond <= 0 || rounding > Rounding::CEIL)
        return invalid(VelocityError::INVALID_REQUEST, "ramp word needs a speed, a positive acceleration and a rounding");
    const double ms = 1000.0 * speedRpm / rpmPerSecond;
    if (!std::isfinite(ms) || ms > 1e9)
        return failed(VelocityError::INVALID_REQUEST, "ramp time is outside the native word range");
    double nearest = std::floor(ms + 0.5);
    // Ties to even, as NEAREST does for targets and rates.
    if (nearest - ms == 0.5 && std::fmod(nearest, 2.0) != 0) nearest -= 1;
    double value = nearest;
    if (std::fabs(ms - nearest) > 1e-6) {
        switch (rounding) {
        case Rounding::EXACT: return failed(VelocityError::INVALID_REQUEST, "ramp time is not a whole millisecond");
        case Rounding::NEAREST: break;
        case Rounding::TOWARD_ZERO: case Rounding::FLOOR: value = std::floor(ms); break;
        case Rounding::CEIL: value = std::ceil(ms); break;
        }
    }
    if (value < RAMP_WORD_MIN || value > RAMP_WORD_MAX)
        return failed(VelocityError::INVALID_REQUEST, "ramp time is outside 1..2000 ms");
    word = static_cast<uint16_t>(value); requestedMs = ms; return Ok();
}

Status prepareVelocity(VelocityContext& output, const AxisConfig& axis, uint32_t id,
        const VelocityRequest& request, const VelocityPrerequisites& p, uint64_t now,
        uint64_t deadline, const ActionOptions& options) noexcept {
    if (!axis.target.id || !axis.target.generation || !isValidAddress(axis.target.address))
        return invalid(VelocityError::INVALID_TARGET, "invalid velocity target");
    if (!id) return invalid(VelocityError::INVALID_OPERATION, "zero velocity operation id");
    if (deadline <= now || !request.durationUs || request.durationUs >= deadline - now)
        return invalid(VelocityError::INVALID_DEADLINE, "finite velocity duration needs an additional stop budget");
    if (!options.pollIntervalUs || !options.maxPolls || options.maxPolls > ACTION_MAX_POLLS)
        return invalid(VelocityError::INVALID_OPTIONS, "invalid bounded velocity observation policy");
    // Polls are at least one interval apart, so this product covers the duration
    // and no run ends early. Unlike a move, a run has no later completion to await.
    if (static_cast<uint64_t>(options.maxPolls) * options.pollIntervalUs < request.durationUs)
        return invalid(VelocityError::INVALID_OPTIONS, "poll budget cannot cover the finite velocity duration");
    if (!sameTarget(axis.target, p.target) || !axis.generation || axis.generation != p.configurationGeneration ||
        request.configurationGeneration != axis.generation)
        return invalid(VelocityError::STALE_CONFIGURATION, "velocity configuration binding mismatch");
    if (request.ramp > VelocityRamp::ACCELERATION)
        return invalid(VelocityError::INVALID_REQUEST, "invalid velocity ramp policy");
    if (!std::isfinite(request.acceleration) || !std::isfinite(request.deceleration) || !std::isfinite(request.jerk) ||
        request.acceleration < 0 || request.deceleration < 0 || request.jerk < 0)
        return invalid(VelocityError::INVALID_REQUEST, "invalid velocity acceleration or jerk");
    if (request.jerk || request.blending || request.liveUpdate)
        return unsupported("ESS jerk, blending and live updates are unsupported");
    const bool mapped = request.ramp == VelocityRamp::ACCELERATION;
    if (mapped) {
        if (!request.acceleration || !request.deceleration || request.rampRounding > Rounding::CEIL)
            return invalid(VelocityError::INVALID_REQUEST, "ACCELERATION needs positive acceleration, deceleration and a rounding");
        if (!p.rampTimeVerified)
            return invalid(VelocityError::UNRESOLVED_RAMP, "the ESS ramp-time rule is not verified for this drive");
    } else {
        if (request.acceleration || request.deceleration)
            return invalid(VelocityError::INVALID_REQUEST, "acceleration values need the ACCELERATION ramp policy");
        if (request.ramp != VelocityRamp::VERIFIED_CONFIGURED || !p.configuredRampVerified ||
            p.accelerationTime > 2000 || p.decelerationTime > 2000)
            return invalid(VelocityError::UNRESOLVED_RAMP, "verified configured native velocity ramps are required");
    }
    if (!p.nativeRpmVerified) return invalid(VelocityError::UNRESOLVED_UNITS, "native signed rpm interpretation is unresolved");
    if (p.minimumRpm < -3000 || p.maximumRpm > 3000 || p.minimumRpm > p.maximumRpm)
        return invalid(VelocityError::INVALID_REQUEST, "invalid qualified velocity range");
    if (!p.readinessQualified || !p.serialInputsPermit || !evidenceAgeValid(p.observedUs, now, p.maximumAgeUs) ||
        p.rawAlarm || (p.rawMotion & (FAULTS | SOFT_LIMITS | RUNNING)))
        return invalid(VelocityError::READINESS, "fresh enabled stationary alarm-free serial readiness is required");
    VelocityContext c;
    const Status target = prepareVelocityTarget(request, axis, c.prepared);
    if (!target) return target;
    if (!c.prepared.nativeRpm) return invalid(VelocityError::ZERO_SPEED, "zero target velocity is not a stop or release");
    const auto& exact = c.prepared.requestedRpm;
    const bool requestedOutside = c.prepared.exactArithmetic ?
        (exact.integral < p.minimumRpm || exact.integral > p.maximumRpm ||
         (exact.integral == p.minimumRpm && exact.numerator && exact.negative) ||
         (exact.integral == p.maximumRpm && exact.numerator && !exact.negative)) :
        // Compare margins so rounding cannot hide a crossing at either limit.
        (c.prepared.approximationErrorBound > c.prepared.approximateRequestedRpm - p.minimumRpm ||
         c.prepared.approximationErrorBound > p.maximumRpm - c.prepared.approximateRequestedRpm);
    if (requestedOutside || c.prepared.nativeRpm < p.minimumRpm || c.prepared.nativeRpm > p.maximumRpm)
        return invalid(VelocityError::INVALID_REQUEST, "velocity exceeds the qualified native range");
    if (c.prepared.nativeRpm < 0 && !p.negativeTwosComplementVerified)
        return invalid(VelocityError::UNRESOLVED_SIGN, "negative ESS speed encoding is unresolved");
    // Validate the exact same existing stop policy before publishing any setup.
    ActionContext stopCheck;
    const Status stop = ESS_RS::prepareStop(stopCheck, axis.target, id, request.stop, now, deadline, options);
    if (!stop) return stop;
    c.words[0] = static_cast<uint16_t>(c.prepared.nativeRpm);
    c.words[1] = p.accelerationTime; c.words[2] = p.decelerationTime;
    if (mapped) {
        // The word is the time to the commanded speed, so it uses the rounded speed.
        const uint16_t speed = static_cast<uint16_t>(c.prepared.nativeRpm < 0 ? -c.prepared.nativeRpm : c.prepared.nativeRpm);
        const double magnitudes[2] = {request.acceleration, request.deceleration};
        const AccelerationUnit units[2] = {request.accelerationUnit, request.decelerationUnit};
        for (unsigned i = 0; i < 2; ++i) {
            double rate = 0;
            Status s = prepareVelocityAcceleration(request, axis, magnitudes[i], units[i], rate); if (!s) return s;
            s = rampWord(speed, rate, request.rampRounding, c.words[1 + i], c.requestedRampMs[i]); if (!s) return s;
        }
    }
    const Status wire = validateWriteMultipleRegistersRequest(axis.target.address, Registers::JOG_SPEED, c.words, 3);
    if (!wire) return wire;
    c.target = axis.target; c.operationId = id; c.request = request; c.prerequisites = p;
    c.options = options; c.state = ActionState::ACTIVE;
    c.startedUs = c.servicedUs = c.eligibleUs = now; c.deadlineUs = deadline;
    c.stopDueUs = now + request.durationUs; // Overflow excluded by duration < deadline-now.
    output = c; return Ok();
}

Status serviceVelocity(VelocityContext& c, uint64_t now) noexcept {
    if (c.state == ActionState::EMPTY) return invalid(VelocityError::INVALID_STATE, "velocity is empty");
    if (now < c.servicedUs) return invalid(VelocityError::CLOCK_ERROR, "velocity clock moved backwards");
    if (c.state != ActionState::ACTIVE) return Ok();
    c.servicedUs = now;
    if (now >= c.deadlineUs) {
        if (c.phase == VelocityPhase::OBSERVING && c.needsStop && now > sum(c.stopDueUs, c.options.pollIntervalUs))
            c.serviceMissed = true;
        if (c.phase == VelocityPhase::STOPPING && c.stop.state == ActionState::ACTIVE) {
            ActionEvent elapsed;
            elapsed.transport.target = c.stop.target;
            elapsed.transport.operationId = c.stop.operationId;
            elapsed.transport.step = c.stop.step;
            elapsed.transport.kind = ReadEventKind::DEADLINE;
            // No admitted transaction exists here; retain the stop's earlier
            // write ACK and make missing stop delivery/observation explicit.
            const Status consumed = advanceAction(c.stop, elapsed, now);
            if (!consumed) return consumed;
        }
        if (c.outcome == ActionOutcome::NONE) retainFailure(c, ActionOutcome::DEADLINE,
            failed(VelocityError::DEADLINE_EXPIRED, "velocity expired without stop settlement"));
        finish(c, c.outcome, c.status); return Ok();
    }
    if (c.phase == VelocityPhase::OBSERVING && now >= c.stopDueUs) {
        beginStop(c, now);
    } else if ((c.phase == VelocityPhase::STAGING || c.phase == VelocityPhase::TRIGGER) && now >= stepDeadline(c)) {
        finish(c, ActionOutcome::DEADLINE, expiry(c));
    }
    return Ok();
}

Status rebindVelocityStop(VelocityContext& c, const ReadTarget& target, uint64_t now) noexcept {
    const auto& stop = c.stop;
    if (c.state != ActionState::ACTIVE || c.phase != VelocityPhase::STOPPING || !c.needsStop ||
        stop.state != ActionState::ACTIVE || stop.request.kind != ActionKind::STOP || stop.step ||
        stop.execution != ActionExecution::NOT_TRANSMITTED || stop.writeEvidence.txAccepted ||
        stop.writeEvidence.txComplete || stop.writeEvidence.executionUnknown || stop.writeEvidence.deliveredUs)
        return invalid(VelocityError::INVALID_STATE, "velocity stop is not an unsent continuation");
    if (!target.id || !isValidAddress(target.address) || target.id != c.target.id || target.address != c.target.address ||
        target.id != stop.target.id || target.address != stop.target.address || target.generation <= stop.target.generation)
        return invalid(VelocityError::INVALID_TARGET, "velocity stop needs the same target and a newer binding");
    if (now < c.servicedUs || now < stop.servicedUs)
        return invalid(VelocityError::CLOCK_ERROR, "velocity stop clock moved backwards");
    if (now >= c.deadlineUs || now >= stop.deadlineUs)
        return failed(VelocityError::DEADLINE_EXPIRED, "velocity stop deadline expired");
    c.stop.target = target;
    c.servicedUs = c.eligibleUs = c.stop.servicedUs = c.stop.eligibleUs = now;
    return Ok();
}

Status nextVelocity(const VelocityContext& c, uint64_t now, PreparedVelocity& output) noexcept {
    if (c.state == ActionState::EMPTY) return invalid(VelocityError::INVALID_STATE, "velocity is empty");
    if (now < c.servicedUs) return invalid(VelocityError::CLOCK_ERROR, "velocity clock moved backwards");
    PreparedVelocity next;
    next.target = c.target; next.operationId = c.operationId; next.step = c.step;
    next.dispatchDeadlineUs = stepDeadline(c);
    next.deadlineUs = c.phase == VelocityPhase::OBSERVING ? c.deadlineUs : next.dispatchDeadlineUs;
    next.eligibleUs = c.eligibleUs;
    if (c.state != ActionState::ACTIVE) { output = next; return Ok(); }
    if (now >= c.deadlineUs) return failed(VelocityError::DEADLINE_EXPIRED, "velocity deadline expired");
    if (c.phase == VelocityPhase::STOPPING) {
        PreparedAction stop;
        const Status status = nextAction(c.stop, now, stop); if (!status) return status;
        next.kind = stop.kind; next.write = stop.write; next.urgent = stop.write;
        next.reg = stop.reg; next.count = stop.write ? 1 : stop.count; next.value = stop.value;
        next.function = stop.write ? 6 : 3; next.length = stop.length;
        next.target = stop.target;
        next.deadlineUs = next.dispatchDeadlineUs = stop.deadlineUs; next.eligibleUs = stop.eligibleUs;
        if (stop.length) std::memcpy(next.bytes, stop.bytes, stop.length);
    } else if (c.phase == VelocityPhase::OBSERVING && now >= c.stopDueUs) {
        next.kind = ActionWork::WAIT; next.eligibleUs = c.stopDueUs; // serviceVelocity transitions without an admitted token.
    } else {
        if (now >= next.dispatchDeadlineUs) return expiry(c);
        if (now < c.eligibleUs) { next.kind = ActionWork::WAIT; output = next; return Ok(); }
        next.kind = ActionWork::TRANSACTION; next.write = c.phase != VelocityPhase::OBSERVING;
        if (c.phase == VelocityPhase::STAGING) {
            next.function = 16; next.reg = Registers::JOG_SPEED; next.count = 3;
            next.length = buildWriteMultipleRegisters(c.target.address, next.reg, c.words, 3, next.bytes, sizeof(next.bytes));
        } else if (c.phase == VelocityPhase::TRIGGER) {
            next.function = 6; next.reg = Registers::MOTION_COMMAND; next.count = 1;
            next.value = static_cast<uint16_t>(MotionCommandBit::START_SPEED);
            next.length = buildWriteSingleRegister(c.target.address, next.reg, next.value, next.bytes, sizeof(next.bytes));
        } else {
            next.function = 3; next.reg = Registers::ERROR_CODE; next.count = observationCount(c.prerequisites);
            next.length = buildReadRegisters(c.target.address, next.reg, next.count, next.bytes, sizeof(next.bytes));
        }
        if (!next.length) return invalid(VelocityError::INVALID_STATE, "invalid prepared velocity frame");
    }
    output = next; return Ok();
}

Status advanceVelocity(VelocityContext& c, const ActionEvent& supplied, uint64_t now) noexcept {
    const auto& event = supplied.transport;
    if (c.state != ActionState::ACTIVE) return invalid(VelocityError::INVALID_STATE, "velocity is not active");
    const auto& target = c.phase == VelocityPhase::STOPPING ? c.stop.target : c.target;
    if (!sameTarget(target, event.target) || c.operationId != event.operationId || c.step != event.step)
        return invalid(VelocityError::WRONG_CORRELATION, "velocity event correlation mismatch");
    if (now < c.servicedUs) return invalid(VelocityError::CLOCK_ERROR, "velocity clock moved backwards");
    if (c.phase == VelocityPhase::STOPPING) {
        ActionEvent local = supplied; local.transport.step = c.stop.step;
        const auto oldStep = c.stop.step;
        const Status consumed = advanceAction(c.stop, local, now); if (!consumed) return consumed;
        c.servicedUs = now; c.eligibleUs = c.stop.eligibleUs;
        if (c.stop.step != oldStep) ++c.step;
        if (c.stop.state != ActionState::ACTIVE) {
            if (c.stop.completion == ActionCompletion::OBSERVED) {
                c.needsStop = false; c.completion = ActionCompletion::OBSERVED;
                if (c.outcome != ActionOutcome::NONE) finish(c, c.outcome, c.status);
                else if (!c.runningObserved) finish(c, ActionOutcome::OBSERVATION_LIMIT,
                    failed(VelocityError::ACTIVITY_NOT_OBSERVED, "fresh velocity activity was not observed"));
                else finish(c, ActionOutcome::OBSERVED, Ok());
            } else if (c.outcome != ActionOutcome::NONE) finish(c, c.outcome, c.status);
            else finish(c, c.stop.outcome, c.stop.status);
        }
        return Ok();
    }
    const std::size_t expectedTx = c.phase == VelocityPhase::STAGING ? VELOCITY_REQUEST_BYTES : READ_REQUEST_LEN;
    if (event.kind > ReadEventKind::DEADLINE || event.txAccepted > expectedTx ||
        (supplied.txComplete && event.txAccepted != expectedTx))
        return invalid(VelocityError::INVALID_EVENT, "invalid velocity transport envelope");
    if (event.kind == ReadEventKind::FRAME) {
        if (!event.frame || event.txAccepted != expectedTx || !supplied.txComplete ||
            (event.qualified && (event.earliestUs < c.eligibleUs || event.earliestUs > event.latestUs || event.latestUs > now)) ||
            (!event.qualified && (event.earliestUs || event.latestUs)))
            return invalid(VelocityError::INVALID_EVENT, "invalid velocity frame envelope");
    } else if ((!event.frame && event.length) || event.qualified || event.earliestUs || event.latestUs ||
        supplied.responseConfirmed || (event.kind == ReadEventKind::DEADLINE && now < stepDeadline(c)))
        return invalid(VelocityError::INVALID_EVENT, "invalid local velocity event envelope");
    ActionEvidence evidence;
    Detail::copyActionEvidence(evidence, supplied, c.step, now);
    uint16_t words[3] = {}; std::size_t count = 0;
    const std::size_t observed = observationCount(c.prerequisites);
    if (event.kind == ReadEventKind::FRAME) {
        if (c.phase == VelocityPhase::STAGING) evidence.status = parseWriteMultipleRegisters(event.frame, event.length,
            c.target.address, Registers::JOG_SPEED, 3, &evidence.frameError);
        else if (c.phase == VelocityPhase::TRIGGER) evidence.status = parseWriteSingleRegister(event.frame, event.length,
            c.target.address, Registers::MOTION_COMMAND, static_cast<uint16_t>(MotionCommandBit::START_SPEED), &evidence.frameError);
        else evidence.status = parseRegisters(event.frame, event.length, c.target.address, observed, words, 3, count, &evidence.frameError);
    } else if (event.kind == ReadEventKind::CANCEL) evidence.status = failed(VelocityError::CANCELLED, "velocity locally cancelled");
    else if (event.kind == ReadEventKind::DEADLINE) evidence.status = expiry(c);
    else evidence.status = failed(VelocityError::TRANSPORT_FAILURE, "velocity transport failed");
    if (c.phase == VelocityPhase::STAGING) {
        c.stagingEvidence = evidence; c.setupExecution = Detail::classifyWrite(evidence, event.latestUs <= stepDeadline(c));
        c.stagingApplied = c.setupExecution == ActionExecution::ACKNOWLEDGED;
    } else if (c.phase == VelocityPhase::TRIGGER) {
        c.triggerEvidence = evidence; c.execution = Detail::classifyWrite(evidence, event.latestUs <= stepDeadline(c));
        c.needsStop = c.execution == ActionExecution::ACKNOWLEDGED || c.execution == ActionExecution::UNKNOWN;
    }
    c.servicedUs = now;
    if (event.kind == ReadEventKind::CANCEL) {
        c.failureEvidence = evidence; finish(c, ActionOutcome::CANCELLED, evidence.status);
    } else if (event.kind == ReadEventKind::DEADLINE && c.phase == VelocityPhase::OBSERVING && now >= c.stopDueUs) {
        // An unsent poll may expire at the dispatch cutoff. A settled attempt
        // keeps its transport failure before the stop budget is considered.
        if (event.txAccepted || event.length || event.executionUnknown)
            retainFailure(c, ActionOutcome::DEADLINE, evidence.status, &evidence);
        beginStop(c, now);
    } else if (event.kind == ReadEventKind::DEADLINE) failStep(c, ActionOutcome::DEADLINE, evidence.status, evidence, now);
    else if (event.kind == ReadEventKind::TRANSPORT_FAILURE) failStep(c, ActionOutcome::TRANSPORT_ERROR, evidence.status, evidence, now);
    else if (!event.qualified) failStep(c, ActionOutcome::TIMING_UNQUALIFIED,
        failed(VelocityError::TIMING_UNQUALIFIED, "velocity closure timing is unqualified"), evidence, now);
    // An admitted poll may settle after stopDueUs, within the overall deadline.
    // Writes keep their tighter duration/readiness deadline.
    else if (event.latestUs > (c.phase == VelocityPhase::OBSERVING ? c.deadlineUs : stepDeadline(c)))
        failStep(c, ActionOutcome::DEADLINE, expiry(c), evidence, now);
    else if (!evidence.status) failStep(c, ActionOutcome::REPLY_ERROR, evidence.status, evidence, now);
    else if (!supplied.responseConfirmed || (c.phase != VelocityPhase::OBSERVING && event.executionUnknown))
        failStep(c, ActionOutcome::UNCONFIRMED_RESPONSE,
        failed(VelocityError::UNCONFIRMED_RESPONSE, "response source or write execution is unconfirmed"), evidence, now);
    else if (c.phase == VelocityPhase::STAGING) {
        if (now >= stepDeadline(c)) failStep(c, ActionOutcome::DEADLINE, expiry(c), evidence, now);
        else { c.phase = VelocityPhase::TRIGGER; ++c.step; c.eligibleUs = now; }
    } else if (c.phase == VelocityPhase::TRIGGER) {
        c.phase = VelocityPhase::OBSERVING;
        wait(c, now);
        if (now >= c.stopDueUs) {
            beginStop(c, now);
        }
    } else {
        ++c.polls; c.lastObservation = evidence; c.observationKnown = true;
        c.rawAlarm = words[0]; c.rawMotion = words[1];
        if (words[0] || (words[1] & FAULTS)) failStep(c, ActionOutcome::REPLY_ERROR,
            failed(VelocityError::DRIVE_FAULT, "drive alarm or release interrupted velocity"), evidence, now);
        else {
            if (observed == 3) {
                c.rawInputs = words[2];
                const uint8_t active = static_cast<uint8_t>((words[2] ^ c.prerequisites.stopInputActiveLow) &
                    c.prerequisites.stopInputMask & 15u);
                if (active && !c.stopInputObserved) { c.stopInputObserved = true; c.stopInputEvidence = evidence; }
                const uint8_t limit = static_cast<uint8_t>((words[2] ^ c.prerequisites.limitInputActiveLow) &
                    c.prerequisites.limitInputMask & 15u);
                if (limit && !c.limitInputObserved) { c.limitInputObserved = true; c.limitInputEvidence = evidence; }
            }
            if ((words[1] & SOFT_LIMITS) && !c.softLimitObserved) { c.softLimitObserved = true; c.softLimitEvidence = evidence; }
            if (words[1] & RUNNING) {
                if (!c.runningObserved) c.activityEvidence = evidence;
                c.runningObserved = true;
            } else if (c.runningObserved && !c.stoppedEarly) { c.stoppedEarly = true; c.stoppedEvidence = evidence; }
            // Wired bench 07 and 11: a run that a stop input, a limit input, a
            // soft limit or another cause ended before its timed stop is never
            // reported complete. The timed stop keeps its schedule; this sends nothing.
            if (c.stopInputObserved) retainFailure(c, ActionOutcome::REPLY_ERROR, failed(VelocityError::STOP_INPUT,
                "a stop or release input was reported active before the timed stop"), &c.stopInputEvidence);
            else if (c.limitInputObserved) retainFailure(c, ActionOutcome::REPLY_ERROR, failed(VelocityError::LIMIT_INPUT,
                "a limit input was reported active before the timed stop"), &c.limitInputEvidence);
            else if (c.softLimitObserved) retainFailure(c, ActionOutcome::REPLY_ERROR, failed(VelocityError::SOFT_LIMIT,
                "drive reported a soft-limit overtravel flag before the timed stop"), &c.softLimitEvidence);
            else if (c.stoppedEarly) retainFailure(c, ActionOutcome::REPLY_ERROR, failed(VelocityError::STOPPED_EARLY,
                "velocity stopped before its timed stop; no stop input was reported"), &c.stoppedEvidence);
            // Preparation made maxPolls * pollIntervalUs cover the duration, and polls are
            // at least one interval apart, so the duration ends first, even on the last poll.
            if (now >= c.stopDueUs) beginStop(c, now);
            else wait(c, now);
        }
    }
    return Ok();
}
}} // namespace MotorControlRS::ESS_RS
