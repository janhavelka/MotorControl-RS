/** @file Velocity.h
 * @brief Bounded ESS serial velocity staging, observation and stop. No I/O.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/VelocityOperation.h"
#include "MotorControlRS/profiles/ess_rs/Actions.h"

namespace MotorControlRS { namespace ESS_RS {
constexpr std::size_t VELOCITY_REQUEST_BYTES = 15;
struct VelocityPrerequisites {
    ReadTarget target;
    uint32_t configurationGeneration = 0;
    bool nativeRpmVerified = false, negativeTwosComplementVerified = false;
    bool configuredRampVerified = false, serialInputsPermit = false, readinessQualified = false;
    /** Caller statement that each JOG ramp word is the time in ms between
     * standstill and the commanded speed, acceleration and deceleration
     * independent (camera, 0x4EEA/0x0029, words 100-2000 at 60-2000 rpm).
     * Required by VelocityRamp::ACCELERATION; configured ramps do not use it. */
    bool rampTimeVerified = false;
    uint16_t accelerationTime = 0, decelerationTime = 0; ///< Qualified native words, never physical acceleration.
    int16_t minimumRpm = -3000, maximumRpm = 3000; ///< Caller-qualified subset; cannot broaden signed 3000-rpm subset.
    uint16_t rawAlarm = 0, rawMotion = 0;
    uint64_t observedUs = 0, maximumAgeUs = 0; ///< Zero disables age expiry; nonzero bounds admission/staging age. Stop deadlines remain mandatory.
    /** As MovePrerequisites: assigned release/stop inputs (functions 4-6) and
     * their active-low bits. Nonzero adds 0x0008 to each observation read. */
    uint8_t stopInputMask = 0, stopInputActiveLow = 0;
    /** As MovePrerequisites: assigned limit inputs (functions 2 or 3) and their
     * active-low bits. Nonzero adds 0x0008 to each observation read. */
    uint8_t limitInputMask = 0, limitInputActiveLow = 0;
};
enum class VelocityPhase : uint8_t { STAGING, TRIGGER, OBSERVING, STOPPING };
/** Caller-owned, read-only between calls. One axis reservation spans staging,
 * trigger, observation waits and stop. The immutable stopDueUs starts at
 * admission, including setup. Finite duration is a host service obligation;
 * ESS has no established refresh/watchdog or communication-loss stop.
 * Error-triggered cleanup preserves the original status/outcome and evidence.
 * needsStop stays true until a new checked stop observation, independently of
 * setup/start uncertainty. Cancellation is local and never yields stop. */
struct VelocityContext {
    ReadTarget target;
    uint32_t operationId = 0;
    VelocityRequest request;
    VelocityPrerequisites prerequisites;
    PreparedVelocityTarget prepared;
    ActionOptions options;
    ActionState state = ActionState::EMPTY;
    ActionOutcome outcome = ActionOutcome::NONE;
    ActionExecution setupExecution = ActionExecution::NOT_TRANSMITTED;
    ActionExecution execution = ActionExecution::NOT_TRANSMITTED;
    ActionCompletion completion = ActionCompletion::NOT_OBSERVED;
    VelocityPhase phase = VelocityPhase::STAGING;
    bool stagingApplied = false, uncertain = false, needsStop = false;
    bool runningObserved = false, observationKnown = false, serviceMissed = false;
    uint16_t words[3] = {}, rawAlarm = 0, rawMotion = 0;
    /** ACCELERATION: acceleration and deceleration times before rounding to
     * words[1] and words[2], in ms. Zero for configured ramps. */
    double requestedRampMs[2] = {};
    uint64_t startedUs = 0, deadlineUs = 0, stopDueUs = 0, servicedUs = 0, eligibleUs = 0;
    uint8_t step = 0, polls = 0;
    ActionEvidence stagingEvidence, triggerEvidence, activityEvidence, lastObservation, failureEvidence;
    /** Wired bench 07 witnesses before the timed stop: the latest 0x0008 word
     * when observed, the first report with an assigned stop/release input
     * active, and the first stopped report after running. Either one makes the
     * run FAILED; neither sends anything or changes the timed stop. */
    uint16_t rawInputs = 0;
    bool stopInputObserved = false, stoppedEarly = false;
    ActionEvidence stopInputEvidence, stoppedEvidence;
    /** Wired bench 11 witnesses, handled like the stop input: the first report
     * with an assigned limit input active, and the first with a soft-limit flag
     * (0x0007 bit 5 or 6). Either makes the run FAILED (LIMIT_INPUT, SOFT_LIMIT);
     * neither sends anything or changes the timed stop. Within one report the
     * retained reason is STOP_INPUT, LIMIT_INPUT, SOFT_LIMIT, then STOPPED_EARLY;
     * across reports the first one stays. Alarm and released stay DRIVE_FAULT. */
    bool limitInputObserved = false, softLimitObserved = false;
    ActionEvidence limitInputEvidence, softLimitEvidence;
    ActionContext stop;
    Status status;
};
struct PreparedVelocity {
    ActionWork kind = ActionWork::DONE;
    ReadTarget target;
    uint32_t operationId = 0;
    uint8_t step = 0, function = 0;
    uint8_t bytes[VELOCITY_REQUEST_BYTES] = {};
    std::size_t length = 0;
    uint16_t reg = 0, count = 0, value = 0;
    bool write = false, urgent = false;
    uint64_t deadlineUs = 0, eligibleUs = 0;
    uint64_t dispatchDeadlineUs = 0; ///< Latest owner dispatch; an admitted poll may settle after this time.
};
constexpr uint16_t RAMP_WORD_MIN = 1, RAMP_WORD_MAX = 2000; ///< ms; documented 0-2000, zero has no finite time.
/** One ESS ramp word from a speed and a native acceleration: the time in ms
 * between standstill and speedRpm, 1000 * speedRpm / rpmPerSecond, rounded by
 * rounding (NEAREST ties to even). A time within 1e-6 ms of a whole number counts as exact; EXACT
 * rejects any other. The word must lie in RAMP_WORD_MIN..RAMP_WORD_MAX. The
 * rule was measured for the JOG words 0x001E/0x001F and the position words
 * 0x0021/0x0022; it is the caller's statement for other images. Outputs
 * unchanged on error. */
Status rampWord(uint16_t speedRpm, double rpmPerSecond, Rounding rounding,
                uint16_t& word, double& requestedMs) noexcept;
/** Fully validates zero/sign/range, ramps, readiness and explicit stop before
 * any request is yielded. The target conversion uses the common
 * prepareVelocityTarget. VERIFIED_CONFIGURED writes the qualified configured
 * words. ACCELERATION needs rampTimeVerified and positive acceleration and
 * deceleration; prepareVelocityAcceleration converts each to native rpm/s and
 * rampWord turns it into a word for the rounded commanded speed. A duration that
 * options.maxPolls * pollIntervalUs cannot cover rejects as INVALID_OPTIONS; the
 * default options cover 200 ms. Output unchanged on error. */
Status prepareVelocity(VelocityContext&, const AxisConfig&, uint32_t operationId,
                       const VelocityRequest&, const VelocityPrerequisites&,
                       uint64_t nowUs, uint64_t deadlineUs,
                       const ActionOptions& = ActionOptions()) noexcept;
/** Call only with no admitted transaction after processing captured evidence.
 * Advances supplied time to the finite stop boundary. Service later than
 * stopDueUs+pollIntervalUs records SERVICE_MISSED and still yields the explicit
 * stop within the original deadline; no observation is admitted after stopDueUs.
 * This bounds host work eligibility, not physical stop admission/completion.
 * The application needs a settled healthy runner, available urgent storage and
 * bounded owner service to dispatch it. Pressure/faults cannot renew deadlineUs;
 * unobserved stop settlement retains needsStop, never a watchdog guarantee.
 * Expiry cannot establish standstill. It does not retry or recover transport. */
Status serviceVelocity(VelocityContext&, uint64_t nowUs) noexcept;
/** Rebind only the owned, never-transmitted stop after caller-owned recovery.
 * The caller must settle/release its previous transaction before calling.
 * Requires the same target id/address and a newer nonzero binding generation.
 * The run target, request, evidence and both deadlines remain unchanged.
 * No staging/start replay, transport recovery or I/O occurs. Output unchanged
 * on rejection; a transmitted, completed or cancelled stop cannot be rebound. */
Status rebindVelocityStop(VelocityContext&, const ReadTarget&, uint64_t nowUs) noexcept;
/** Yield separate dispatch and settlement deadlines. Observation dispatch ends
 * at stopDueUs; an already dispatched poll retains the operation deadline and
 * the application's bounded response timeout. Setup/start retain readiness
 * expiry. Stops retain the original operation deadline. */
Status nextVelocity(const VelocityContext&, uint64_t nowUs, PreparedVelocity&) noexcept;
/** Copied checked evidence and fresh RUNNING reports do not establish target
 * speed or acceleration. Success additionally requires the existing stop's new
 * non-running report. Wrong envelopes/correlation leave context unchanged.
 * Start/setup errors never replay writes; possible start execution enters
 * bounded stop cleanup. A local CANCEL terminates with needsStop retained. */
Status advanceVelocity(VelocityContext&, const ActionEvent&, uint64_t nowUs) noexcept;
}} // namespace MotorControlRS::ESS_RS

namespace MotorControlRS {
inline Status prepareVelocity(ESS_RS::VelocityContext& c, const AxisConfig& axis,
        uint32_t id, const VelocityRequest& request,
        const ESS_RS::VelocityPrerequisites& prerequisites, uint64_t now,
        uint64_t deadline, const ActionOptions& options = ActionOptions()) noexcept {
    return ESS_RS::prepareVelocity(c, axis, id, request, prerequisites, now, deadline, options);
}
} // namespace MotorControlRS
