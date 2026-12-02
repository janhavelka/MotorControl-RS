/** @file Homing.h
 * @brief Native LC57BK homing parameters and bounded detection evidence.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Settings.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

constexpr uint8_t HOME_WORDS = 7;
constexpr std::size_t HOME_REQUEST_BYTES = 23;

enum class HomeMethod : uint8_t {
    NEGATIVE_ORIGIN = 4, POSITIVE_ORIGIN, NEGATIVE_ORIGIN_TRAVEL, POSITIVE_ORIGIN_TRAVEL,
    NEGATIVE_LIMIT, POSITIVE_LIMIT, NEGATIVE_LIMIT_TRAVEL, POSITIVE_LIMIT_TRAVEL,
    NEGATIVE_LIMIT_ORIGIN, POSITIVE_LIMIT_ORIGIN, NEGATIVE_LIMIT_ORIGIN_TRAVEL, POSITIVE_LIMIT_ORIGIN_TRAVEL,
    NEGATIVE_INDEX, POSITIVE_INDEX, NEGATIVE_INDEX_TRAVEL, POSITIVE_INDEX_TRAVEL
};
enum class HomeSearch : uint8_t { ORIGIN, LIMIT, LIMIT_OR_ORIGIN, INDEX };
enum class HomeDirection : uint8_t { NEGATIVE, POSITIVE };

struct HomeMethodInfo {
    HomeMethod method;
    HomeDirection direction;
    HomeSearch search;
    InputFunction limit;
    bool originInput, postHomeTravel, ownDiagram;
};

/** Returns null for undocumented methods. Switch searches reverse before the
 * documented falling edge. A combined search may reverse at its limit first.
 * Index searches use low speed and have no documented departure. */
const HomeMethodInfo* homeMethodInfo(HomeMethod) noexcept;

struct HomeParameters {
    HomeMethod method = HomeMethod::NEGATIVE_ORIGIN;
    uint32_t positionBits = 0; ///< Nonnegative native low-first pair. Scale and negative encoding are unresolved.
    uint16_t searchSpeedRpm = 0, returnSpeedRpm = 0, accelerationMs = 0, decelerationMs = 0;
};

/** Convert a typed read into a validated native candidate. The original
 * observation retains unknown method and sign bits on error. */
Status decodeHomingParameters(const HomingParametersObservation&, HomeParameters&) noexcept;

/** Prepare the documented FC10 0x240C/7 frame. Returns zero on error.
 * This only stages native parameters. Use prepareHome for motion admission. */
std::size_t buildHomingParameters(uint8_t address, const HomeParameters&, uint8_t* output,
                                  std::size_t capacity) noexcept;

/** Stage uses the same prior-read/write/readback as a start, without sending
 * 0x20. DETECTION observes only the drive's fresh zero-detection indication. */
enum class HomeCompletion : uint8_t { STAGE_ONLY, ACKNOWLEDGED, DETECTION };

struct HomeCommand {
    HomeParameters parameters;
    HomeCompletion completion = HomeCompletion::ACKNOWLEDGED;
    uint32_t observationLimitUs = 0; ///< Required for DETECTION. Further capped by the read drive timeout.
    uint32_t pollIntervalUs = 10000; ///< Minimum interval. The sequencer spaces polls across the time budget.
};

/** Caller facts belong to the specified binding. The fixture declaration
 * covers direction, start zone, travel bounds and the actual switch/index
 * behavior for this method. Inhibit competing triggers without disabling the
 * method's required limit/origin functions. Raw input and polarity masks are
 * expected values for the same installation. */
struct HomePrerequisites {
    SettingsPrerequisites settings;
    bool fixtureQualified = false, indexQualified = false;
    InputTerminal originTerminal = static_cast<InputTerminal>(INPUT_COUNT);
    InputTerminal limitTerminal = static_cast<InputTerminal>(INPUT_COUNT);
    uint8_t normallyOpenMask = 0;
};

enum class HomePhase : uint8_t { POLICY, PROTECTION, ADMISSION_STATUS, SETTINGS, START, DETECT };
using PreparedHome = PreparedSettings;

/** Caller-owned context. No step sets a host reference or claims physical rest.
 * A possible start invalidates the old coordinate generation. Keep the axis
 * reserved while needsStop is true, including after a travel method detects
 * zero. The owner can settle that obligation through a separate priority stop. */
struct HomeContext {
    SettingsContext settings;
    HomeCommand command;
    HomePrerequisites prerequisites;
    HomePhase phase = HomePhase::POLICY;
    ActionState state = ActionState::EMPTY;
    ActionOutcome outcome = ActionOutcome::NONE;
    ActionExecution execution = ActionExecution::NOT_TRANSMITTED;
    uint32_t operationId = 0;
    uint64_t servicedUs = 0, eligibleUs = 0, deadlineUs = 0, observationDeadlineUs = 0, pollIntervalUs = 0;
    uint8_t step = 0, polls = 0;
    uint16_t rawLoopMode = 0, rawTimeoutMs = 0, rawPowerOnHome = 0, rawFaultMask = 0;
    uint16_t rawAdmissionStatus = 0, rawStatus = 0;
    bool policyKnown = false, faultMaskKnown = false, admissionStatusKnown = false, statusKnown = false;
    bool postHomeTravel = false, lowObserved = false, detected = false, needsStop = false;
    bool coordinateMayHaveChanged = false;
    uint64_t lowLatestUs = 0;
    ActionStepObservation triggerEvidence, lastEvidence;
    Status status;
};

/** Validate the full candidate and method facts before returning work. Read
 * the device policy and applicable inputs before staging any settings. */
Status prepareHome(HomeContext&, const HomeCommand&, const HomePrerequisites&, uint32_t operationId,
                   uint64_t nowUs, uint64_t deadlineUs) noexcept;
Status nextHome(const HomeContext&, uint64_t nowUs, PreparedHome&) noexcept;
/** Consume one correlated exchange. Preserve the context on invalid events.
 * A lost start reply can preserve a stop obligation and never yields a replay. */
Status advanceHome(HomeContext&, const ActionResponse&, uint64_t nowUs) noexcept;

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
