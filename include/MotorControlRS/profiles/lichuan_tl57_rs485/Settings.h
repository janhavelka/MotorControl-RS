/** @file Settings.h
 * @brief Checked TL57 settings edits: stored paths, homing parameters and soft limits.
 *
 * One settings context reads a checked prior snapshot, admits the whole typed
 * candidate before any write, writes only changed fields with per-write
 * evidence, reads the same windows back and reports an explicit partial effect.
 * Stored paths start only from external inputs; no serial path trigger exists.
 * Homing starts are separate (Homing.h); an edit never starts homing.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Position.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {

constexpr uint8_t PATH_SLOTS = 16, PATH_SELECTORS = 4;
constexpr uint8_t NO_INPUT = 0xFF;
constexpr uint8_t SETTINGS_MAX_FIELDS = 6;
constexpr uint8_t SETTINGS_MAX_STEPS = 3 * SETTINGS_MAX_FIELDS; ///< Prior windows, writes and readback windows.

/** PA_04A (0x004A): 0 relative, 1 absolute stored position paths. */
enum class PathCoordinate : uint8_t { RELATIVE, ABSOLUTE };
/** PA_026 (0x0026) busy handling for a stored position path: 0 interrupts the
 * current positioning, 1 ignores a new trigger while positioning. This is the
 * opposite numeric sense of direct-position control bit 2. Factory default 0/0.
 */
struct PathPolicy {
    BusyPolicy busy = BusyPolicy::INTERRUPT;
    PathCoordinate coordinate = PathCoordinate::RELATIVE;
};
/** Position slot at 0x0050 + 6*slot: signed target pair (high word first),
 * speed 0..3000 rpm, acceleration and deceleration 0..2000 ms. The sixth
 * stride word is undocumented and is never read or written.
 */
struct PositionSlot {
    int32_t target = 0;
    uint16_t speedRpm = 0, accelerationMs = 0, decelerationMs = 0;
};
/** Speed slot at 0x00B0 + 3*slot: signed -3000..3000 rpm, then acceleration
 * and deceleration 0..2000 ms.
 */
struct SpeedSlot {
    int16_t speedRpm = 0;
    uint16_t accelerationMs = 0, decelerationMs = 0;
};
/** The five documented PA_040 (0x0040) homing methods, TL-USER pp. 13-15. The
 * p. 18 table prints a 17~35 range; the values between are not methods.
 */
enum class HomeMethod : uint8_t {
    NEGATIVE_LIMIT = 17,   ///< Search negative to the negative limit, back off, creep back to it.
    POSITIVE_LIMIT = 18,   ///< Search positive to the positive limit, back off, creep back to it.
    POSITIVE_ORIGIN = 24,  ///< Search positive to the origin switch, back off, creep back to it.
    ORIGIN_DEPARTURE = 29, ///< Travel negative until leaving the origin switch, then creep positive to it.
    CURRENT_POSITION = 35  ///< Zero the current position, then report homed. No search, no switch.
};
/** PA_040..45: method, search and creep speed 0..3000 rpm, ramp 0..2000 ms and
 * the signed offset pair (high word first). The offset's effect on the final
 * coordinate is not documented.
 */
struct HomingSettings {
    HomeMethod method = HomeMethod::CURRENT_POSITION;
    uint16_t searchRpm = 0, creepRpm = 0, rampMs = 0;
    int32_t offset = 0;
};
/** PA_024 (0x0024): 0 stop, 1 forced emergency stop at a limit. Whether it
 * also governs the soft limits is not documented.
 */
enum class LimitStop : uint8_t { STOP, EMERGENCY_STOP };
/** PA_024, PA_025 enable (0 off, 1 on) and the signed soft-limit pairs PA_046/47
 * (positive) and PA_048/49 (negative), in native pulses. The drive applies
 * them only after homing completes. A stored or enabled limit proves no homed
 * reference, scale or host limit; host limits stay independent. A candidate
 * needs positive >= negative.
 */
struct SoftLimits {
    LimitStop stop = LimitStop::STOP;
    bool enabled = false;
    int32_t positive = 0, negative = 0;
};
enum class SettingsKind : uint8_t { NONE, PATH_POLICY, POSITION_SLOT, SPEED_SLOT, HOMING, SOFT_LIMITS };
/** One typed candidate. Only the member named by kind is used. Slot is 0..15
 * for the slot kinds and 0 otherwise.
 */
struct SettingsCandidate {
    SettingsKind kind = SettingsKind::NONE;
    uint8_t slot = 0;
    PathPolicy policy;
    PositionSlot position;
    SpeedSlot speed;
    HomingSettings homing;
    SoftLimits limits;
};
/** The application's guarantee that every external input able to start a
 * stored path, JOG or home stays inhibited from admission until untilUs. It is
 * bound to one binding, including its configuration generation, and one exact
 * candidate. A DI sample, bus lease, owner sequence or delay is not this
 * guarantee, and no input is disabled to obtain it.
 */
struct TriggerInhibition {
    ReadBinding binding;
    SettingsCandidate candidate;
    uint64_t untilUs = 0;
};
struct SettingsPrerequisites {
    ReadBinding binding;
    StateObservation state;    ///< Checked stationary FC03 state of this binding (stage 03).
    uint64_t maximumAgeUs = 0; ///< Age budget of state; the prior reads and writes are dispatched within it.
    TriggerInhibition inhibition;
};
enum class SettingsPhase : uint8_t { PRIOR, WRITE, READBACK };
/** What an edit left in the drive, from per-write evidence and readback. */
enum class SettingsEffect : uint8_t {
    NOT_WRITTEN, ///< No write was transmitted; the prior values stand.
    UNCHANGED,   ///< The checked prior snapshot already matched; nothing was written.
    PARTIAL,     ///< Some changed fields were acknowledged; the rest were not sent or were rejected.
    UNKNOWN,     ///< A transmitted write has unknown execution.
    WRITTEN,     ///< Every changed field was acknowledged; readback absent or different.
    VERIFIED     ///< Every changed field was acknowledged and the readback matched.
};
struct SettingsField {
    uint16_t reg = 0;
    uint8_t count = 0; ///< 1: FC06 setting; 2: one complete FC10 pair.
    uint16_t desired[2] = {}, prior[2] = {}, readback[2] = {};
    bool changed = false;
    ActionExecution execution = ActionExecution::NOT_TRANSMITTED;
};
/** Fixed caller-owned context. Adjacent fields share one read window; the
 * windows never include an undocumented word.
 */
struct SettingsContext {
    ReadBinding binding;
    SettingsCandidate candidate;
    uint32_t operationId = 0;
    uint64_t servicedUs = 0, writeDeadlineUs = 0, deadlineUs = 0;
    uint8_t attempts = 0, fieldCount = 0;
    uint8_t field = 0; ///< First field of the current window, or the field being written.
    SettingsPhase phase = SettingsPhase::PRIOR;
    ActionState state = ActionState::EMPTY;
    ActionOutcome outcome = ActionOutcome::NONE;
    Status status;
    bool readOnly = false, revoked = false, priorKnown = false, readbackKnown = false;
    SettingsField fields[SETTINGS_MAX_FIELDS];
    MoveStep steps[SETTINGS_MAX_STEPS];
};

/** Check a typed candidate: slot range, known enums, documented value domains,
 * one of the five homing methods and ordered soft limits. */
Status checkSettings(const SettingsCandidate&) noexcept;
/** Admit a whole-candidate edit. Requires checked stationary evidence of this
 * binding within maximumAgeUs and an inhibition guarantee for this binding and
 * candidate lasting at least until deadlineUs. No trigger, enable or save is
 * part of the edit. Outputs stay unchanged on failure.
 */
Status prepareSettings(SettingsContext&, const SettingsCandidate&, const SettingsPrerequisites&,
                       uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Read the windows of one kind and slot without writes or motion prerequisites. */
Status prepareSettingsRead(SettingsContext&, const ReadBinding&, SettingsKind, uint8_t slot,
                           uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Yield the next FC03, FC06 or FC10 step. A revoked edit yields nothing. */
Status nextSettings(const SettingsContext&, uint64_t nowUs, PreparedMove&) noexcept;
/** Last dispatch time of the next step: the stationary-evidence bound for prior
 * reads and writes, deadlineUs for readback. */
uint64_t settingsDispatchDeadline(const SettingsContext&) noexcept;
/** Consume one correlated event. Invalid envelopes leave the context unchanged.
 * Every consumed step is retained; a failure keeps the fields already written.
 */
Status advanceSettings(SettingsContext&, const ActionResponse&, uint64_t nowUs) noexcept;
/** Record that the inhibition guarantee no longer holds. No further step is
 * yielded. Settle an in-flight request, or supply a CANCEL event, through
 * advanceSettings; the context then ends CANCELLED with its partial effect.
 */
Status revokeInhibition(SettingsContext&, uint64_t nowUs) noexcept;
/** Effect derived from the retained per-field evidence; valid at any time. */
SettingsEffect settingsEffect(const SettingsContext&) noexcept;
/** Published from a succeeded context of the matching kind: the readback after
 * writes, otherwise the prior snapshot. Unknown raw policy values fail.
 */
Status getPathPolicy(const SettingsContext&, PathPolicy&) noexcept;
Status getPositionSlot(const SettingsContext&, PositionSlot&) noexcept;
Status getSpeedSlot(const SettingsContext&, SpeedSlot&) noexcept;
/** An undocumented stored method or a value outside its domain fails. */
Status getHomingSettings(const SettingsContext&, HomingSettings&) noexcept;
/** Unknown stop or enable words fail. Stored limits are published as read,
 * even when positive < negative. */
Status getSoftLimits(const SettingsContext&, SoftLimits&) noexcept;

/** External stored-path triggers (TL-USER pp. 11-13). Function 12 on an input
 * starts the selected position slot on a rising edge; function 13 runs the
 * selected speed slot while the input is active. Functions 14..17 are
 * selectors 0..3, selector 0 least significant. TL57 has inputs DI0..DI4 only.
 */
enum class PathTrigger : uint8_t { POSITION_EDGE, SPEED_LEVEL };
/** Armed is a configuration fact from a checked snapshot. It says nothing
 * about wiring, input levels or execution: no serial API observes or causes a
 * path start, and the vendor polarity-trigger method stays deferred.
 */
struct PathArming {
    uint8_t positionTrigger = NO_INPUT; ///< Input index assigned function 12.
    uint8_t speedTrigger = NO_INPUT;    ///< Input index assigned function 13.
    uint8_t selectors[PATH_SELECTORS] = {NO_INPUT, NO_INPUT, NO_INPUT, NO_INPUT};
    uint16_t reachableSlots = 0; ///< Bit n: every set selector bit of slot n has an assigned input.
};
/** Decode path triggers and selectors. A function assigned to two inputs fails. */
Status getPathArming(const ConfigurationObservation&, PathArming&) noexcept;
/** True when trigger has an input and slot is reachable through the selectors. */
bool pathArmed(const PathArming&, PathTrigger, uint8_t slot) noexcept;

}} // namespace MotorControlRS::Lichuan_TL57_RS485
