/** @file VelocityOperation.h
 * @brief Signed velocity intent and finite host stop policy. No I/O.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/Axis.h"
#include "MotorControlRS/ActionOperation.h"

namespace MotorControlRS {
/** VERIFIED_CONFIGURED keeps the drive's verified ramp words. ACCELERATION
 * maps acceleration/deceleration to native ramp words where a profile states
 * the rule; a profile without one rejects it before traffic. */
enum class VelocityRamp : uint8_t { UNSPECIFIED, VERIFIED_CONFIGURED, ACCELERATION };
/** A finite host duration includes setup; zero speed is not a stop or release.
 * acceleration/deceleration are positive magnitudes in their units and the
 * request frame, used only with VelocityRamp::ACCELERATION. rampRounding turns
 * the resulting native ramp time into a whole native word. Jerk, blending and
 * live updates reject before traffic. Independent unit conversions remain
 * available in Units.h. */
struct VelocityRequest {
    Rational value;
    VelocityUnit unit = VelocityUnit(PositionUnit::TURNS, TimeUnit::MINUTE);
    CoordinateFrame frame = CoordinateFrame::NATIVE;
    uint32_t configurationGeneration = 0;
    Rounding rounding = Rounding::EXACT;
    double maximumQuantizationErrorRpm = 0;
    bool approximate = false;
    double maximumApproximationErrorRpm = 0;
    VelocityRamp ramp = VelocityRamp::UNSPECIFIED;
    double acceleration = 0, deceleration = 0;
    AccelerationUnit accelerationUnit, decelerationUnit;
    Rounding rampRounding = Rounding::EXACT;
    double jerk = 0;
    bool blending = false, liveUpdate = false;
    uint32_t durationUs = 0;
    StopPolicy stop;
};
struct PreparedVelocityTarget {
    int16_t nativeRpm = 0;
    NativeQuantity requestedRpm;
    double approximateRequestedRpm = 0, roundingError = 0, approximationErrorBound = 0;
    bool exactArithmetic = true;
};
enum class VelocityError : int32_t {
    NONE, INVALID_TARGET, INVALID_OPERATION, INVALID_DEADLINE, INVALID_OPTIONS,
    INVALID_REQUEST, STALE_CONFIGURATION, UNRESOLVED_UNITS, UNRESOLVED_SIGN,
    UNRESOLVED_RAMP, READINESS, ZERO_SPEED, UNSUPPORTED_CAPABILITY,
    INVALID_STATE, WRONG_CORRELATION, INVALID_EVENT, CLOCK_ERROR,
    DEADLINE_EXPIRED, TRANSPORT_FAILURE, CANCELLED, TIMING_UNQUALIFIED,
    UNCONFIRMED_RESPONSE, OBSERVATION_LIMIT, DRIVE_FAULT, SERVICE_MISSED,
    ACTIVITY_NOT_OBSERVED,
    /** A profile-assigned stop/release input was reported active before the
     * timed stop. A reported fact, not a proven cause; the timed stop still runs. */
    STOP_INPUT,
    /** Running was observed, then a stopped report before the timed stop with
     * no active stop/release report: stopped early, cause unknown. */
    STOPPED_EARLY,
    /** An assigned limit input (function 2 or 3) was reported active before
     * the timed stop. A reported fact, not a proven cause; the timed stop still runs. */
    LIMIT_INPUT,
    /** The drive reported a soft-limit overtravel flag (0x0007 bit 5 or 6)
     * before the timed stop. Not an alarm; the timed stop still runs. */
    SOFT_LIMIT
};
/** Shared exact conversion/quantization; output unchanged on error. NATIVE is
 * native motor rpm, not command steps/s. Other frames require only their actual
 * conversion scales; no position origin or reference is consumed. */
Status prepareVelocityTarget(const VelocityRequest&, const AxisConfig&,
                             PreparedVelocityTarget&) noexcept;
/** Convert one positive acceleration magnitude, stated in the request's frame,
 * to native motor rpm per second with the frame and scale rules of
 * prepareVelocityTarget. NATIVE needs rpm/s (TURNS/MINUTE per any time unit).
 * binary64 arithmetic; the request value and rounding are not used. Output
 * unchanged on error. */
Status prepareVelocityAcceleration(const VelocityRequest&, const AxisConfig&, double magnitude,
                                   AccelerationUnit, double& nativeRpmPerSecond) noexcept;
} // namespace MotorControlRS
