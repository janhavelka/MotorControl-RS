/** @file Homing.h
 * @brief TL57 native homing start with method-specific checks and bounded evidence.
 *
 * Homing parameters and soft limits are edited through the settings context
 * (SettingsKind::HOMING and SOFT_LIMITS). A home sequence only reads, checks,
 * writes the documented start word 0x004E = 0x0010 once and polls state. It
 * never writes a setting, input function, polarity or pre-clear word, and it
 * never resends the start.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/Axis.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Settings.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {

/** Method facts from TL-USER pp. 14-15. Switched methods need the named input
 * function on its documented terminal (DI0 origin, DI1 positive limit, DI2
 * negative limit). Method 35 needs no switch and does not move.
 */
struct HomeMethodInfo {
    HomeMethod method;
    InputFunction function; ///< UNASSIGNED for method 35.
    uint8_t terminal;       ///< Input index, NO_INPUT for method 35.
    bool moves;
};
/** Null for any value other than the five documented methods. */
const HomeMethodInfo* homeMethodInfo(HomeMethod) noexcept;

constexpr uint8_t HOME_MAX_POLLS = 200;

struct HomeCommand {
    HomeMethod method = HomeMethod::CURRENT_POSITION; ///< Must equal the stored PA_040 word.
    uint32_t pollIntervalUs = 100000; ///< Application observation cadence; no drive timing guarantee.
    uint8_t maxPolls = 8;             ///< 1..HOME_MAX_POLLS. The search travel time is not documented.
};
/** Caller facts for one binding. Fixture declarations cover what the drive
 * cannot report: the switch wiring and that the search reaches the switch
 * within the free travel (the manual gives no search or back-off distance).
 */
struct HomePrerequisites {
    ReadBinding binding;
    StateObservation state;     ///< Checked stationary state of this binding.
    uint64_t maximumAgeUs = 0;  ///< Age budget of state; the reads before the start and the start are dispatched within it.
    bool externalTriggersInhibited = false; ///< No input can start a path, JOG or home until the deadline.
    uint16_t maximumRpm = 0, minimumRampMs = 0; ///< Search and creep envelope; switched methods only.
    bool switchQualified = false; ///< Switched methods: the method's switch is wired to its terminal and reachable.
    bool normallyClosed = false;  ///< Declared contact type of that switch, compared with the polarity bit.
    LoopMode loop = LoopMode::UNKNOWN; ///< Only needed to publish a method 35 reference.
};

enum class HomePhase : uint8_t { CONFIG, INPUTS, STATE, START, POLL };
/** The first check that refused or ended the sequence. */
enum class HomeCheck : uint8_t {
    NONE,
    METHOD_DIFFERS,     ///< Stored PA_040 differs from the requested method.
    SETTINGS_DOMAIN,    ///< A stored homing word is outside its documented domain.
    OFFSET_NONZERO,     ///< Method 35 needs a zero stored offset (host policy).
    SPEED_ENVELOPE,     ///< Search/creep speed zero or above the envelope, or ramp below it.
    SWITCH_TERMINAL,    ///< The documented terminal does not carry the method's function.
    PATH_TRIGGER,       ///< That terminal carries a stored-path trigger or selector.
    SWITCH_DUPLICATED,  ///< The method's function is also assigned to another input.
    CONTACT_TYPE,       ///< The terminal's polarity bit differs from the declared contact type.
    FAULT,              ///< Fault bit or nonzero alarm.
    NOT_STATIONARY,     ///< Running or nonzero speed before the start.
    ALREADY_ZERO,       ///< Method 35 on a homed axis at zero: a new zero cannot be told apart.
    HOMED_NOT_RENEWED   ///< Polls ended without a fresh homed indication.
};

constexpr uint8_t HOME_STEPS = 5; ///< CONFIG, INPUTS, STATE, START and the latest POLL.

/** Fixed caller-owned context. Completion needs a fresh homed indication: the
 * homed bit low in the pre-start or a later sample, then high while stopped
 * without fault. Method 35 also needs position 0. A stale homed bit is never
 * completion. needsStop stays true from a possible start of a moving method
 * until completion is observed; the caller keeps the axis reserved and settles
 * it with a separate stop. A timeout or cancellation does not stop the drive.
 */
struct HomeContext {
    ReadBinding binding;
    HomeCommand command;
    HomePrerequisites prerequisites;
    uint32_t operationId = 0;
    uint64_t servicedUs = 0, eligibleUs = 0, startDeadlineUs = 0, deadlineUs = 0, lastLatestUs = 0;
    uint64_t completionUs = 0; ///< Earliest acquisition bound of the completing sample.
    uint8_t attempts = 0, polls = 0;
    HomePhase phase = HomePhase::CONFIG;
    ActionState state = ActionState::EMPTY;
    ActionOutcome outcome = ActionOutcome::NONE;
    ActionExecution trigger = ActionExecution::NOT_TRANSMITTED;
    HomeCheck check = HomeCheck::NONE;
    Status status;
    uint16_t config[6] = {}; ///< Raw 0x0040/6 (method, search, creep, ramp, offset pair).
    uint16_t inputs[6] = {}; ///< Raw 0x0010/6 (polarity, DI0..DI4 functions).
    bool configKnown = false, inputsKnown = false, homedLowObserved = false, runningObserved = false;
    bool completed = false, needsStop = false, coordinateMayHaveChanged = false;
    StateObservation admission, lastState; ///< Pre-start sample and latest sample.
    MoveStep steps[HOME_STEPS]; ///< Indexed by phase; later polls replace the POLL entry.
};

/** Check the request and caller facts before any TX: one of the five methods,
 * a poll budget, checked stationary state of this binding within its age,
 * external triggers inhibited, and for a switched method the switch
 * declaration and a nonzero envelope. Outputs stay unchanged on failure.
 */
Status prepareHome(HomeContext&, const HomeCommand&, const HomePrerequisites&, uint32_t operationId,
                   uint64_t nowUs, uint64_t deadlineUs) noexcept;
Status nextHome(const HomeContext&, uint64_t nowUs, PreparedMove&) noexcept;
/** Last dispatch time of the next step: the state age bound before the start, deadlineUs for polls. */
uint64_t homeDispatchDeadline(const HomeContext&) noexcept;
/** Consume one correlated event. Invalid envelopes leave the context unchanged.
 * An in-flight start settles once; a lost reply leaves the start UNKNOWN and is
 * never replayed.
 */
Status advanceHome(HomeContext&, const ActionResponse&, uint64_t nowUs) noexcept;
/** Native position 0 from a completed method 35 home with an acknowledged
 * start, a zero stored offset and a declared open loop. referenceGeneration
 * must be new: the start invalidated the admission generation. Other methods
 * have no documented final coordinate and publish no reference.
 */
Status getHomeReference(const HomeContext&, uint32_t referenceGeneration, uint64_t nowUs, uint64_t maximumAgeUs,
                        AxisReference&) noexcept;

}} // namespace MotorControlRS::Lichuan_TL57_RS485
