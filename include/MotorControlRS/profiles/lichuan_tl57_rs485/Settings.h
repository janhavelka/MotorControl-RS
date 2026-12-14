/** @file Settings.h
 * @brief Checked TL57 settings edits: stored paths, homing parameters, soft
 * limits, I/O assignments, direction and subdivision.
 *
 * One settings context reads a checked prior snapshot, admits the whole typed
 * candidate before any write, writes only changed fields with per-write
 * evidence, reads the same windows back and reports an explicit partial effect.
 * Stored paths start only from external inputs; no serial path trigger exists.
 * Homing starts are separate (Homing.h); an edit never starts homing. No edit
 * saves: runtime values stay separate from the explicit save (Persistence.h).
 * Serial words use their own sequence (Communication.h).
 * Manufacturer words 0x0100..0x0119 have no setter (Reads.h getFactoryWords).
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
/** PA_011..015 (0x0011..0x0015) DI0..DI4 functions and PA_010 (0x0010)
 * contact types, TL-USER pp. 8 and 16. Functions are 0..6 and 9..17 (the
 * InputFunction values); 7, 8 and values above 17 are not functions. A nonzero
 * function may be held by one input only (host policy; the drive's handling of
 * a duplicate is not documented). Function 0 disables the assignment; it says
 * nothing about wiring, and an unwired input keeps its stored function.
 * normallyClosed bit n is DI n (0 NO, 1 NC); bits 5..7 name no port and are
 * refused. The stored word's bits 5..15 are kept as read. Defaults are the
 * p. 8 factory values. Only the printed names are documented for functions
 * 4, 5, 6, 9, 10 and 11; their edge or level behavior is unqualified.
 */
struct InputSettings {
    uint8_t normallyClosed = 0;
    InputFunction functions[INPUT_COUNT] = {InputFunction::ORIGIN, InputFunction::POSITIVE_LIMIT,
                                            InputFunction::NEGATIVE_LIMIT, InputFunction::UNASSIGNED,
                                            InputFunction::UNASSIGNED};
};
/** PA_01C/01D (0x001C/0x001D) output functions admitted by host policy,
 * TL-USER pp. 8 and 17. p. 17 prints range 0~3 but lists 0..5; p. 8 adds 9, 10
 * and 11. Function 11 has no documented force bit and is refused.
 */
enum class OutputFunction : uint8_t {
    UNASSIGNED, ALARM, RUNNING, HOME_COMPLETE, IN_POSITION,
    BRAKE_RELEASE,  ///< Brake signal; a change needs SettingsPrerequisites::protectedChange.
    FORCED_1 = 9,   ///< Driven by force bit 0 of PA_01F.
    FORCED_2 = 10   ///< Driven by force bit 1 of PA_01F.
};
/** PA_01B (0x001B) DO0/DO1 contact types (bit n is DO n, 0 NO, 1 NC), the two
 * functions and the PA_01F (0x001F) force mask. Force bit 0 drives the output
 * assigned FORCED_1 and bit 1 the one assigned FORCED_2; p. 8 reads 0 open,
 * 1 closed, while p. 17 prints NO/NC for the same bits. A set force bit needs
 * its function on an output of the same candidate, which is written first.
 * Stored polarity bits 2..15 are kept as read. A stored force bit 2 is kept
 * too, so a force write that would carry it is refused (RESERVED_BITS).
 * Defaults are the p. 8 factory values.
 */
struct OutputSettings {
    uint8_t normallyClosed = 0;
    OutputFunction functions[OUTPUT_COUNT] = {OutputFunction::ALARM, OutputFunction::UNASSIGNED};
    uint8_t forced = 0;
};
/** PA_022 (0x0022) direction, 0 default or 1 reversed, and PA_023 (0x0023)
 * command pulses per motor revolution, 400..51200 (TL-USER p. 17; TL-EX p. 4
 * writes 1000). Either change moves the meaning of every native position,
 * stored target and soft limit: see referenceMayHaveChanged. Activation timing,
 * the accepted step within the range and the closed-loop feedback scale are
 * not documented.
 */
struct DirectionScale {
    bool reversed = false;
    uint16_t subdivision = 1000;
};
/** Serial words (TL-USER pp. 9, 17): software address 0x0020, frame format
 * 0x0021 and baud code 0x0028. Changes go through Communication.h.
 */
enum class SerialField : uint8_t { ADDRESS, FORMAT, BAUD };
/** ADDRESS 1..247 (host unicast policy; the table prints 0..254). FORMAT
 * 0 8N1, 1 8N2, 2 8E1, 3 8O1. BAUD 0 115200, 1 38400, 2 19200, 3 9600.
 */
struct SerialSetting {
    SerialField field = SerialField::ADDRESS;
    uint16_t value = 0;
};
enum class SettingsKind : uint8_t {
    NONE, PATH_POLICY, POSITION_SLOT, SPEED_SLOT, HOMING, SOFT_LIMITS,
    INPUTS,          ///< 0x0010..0x0015: one window.
    INPUT_FILTER,    ///< 0x001A: native coefficient 0..1024, unit and debounce behavior undocumented.
    OUTPUTS,         ///< 0x001B..0x001D and 0x001F: two windows.
    DIRECTION_SCALE, ///< 0x0022/0x0023: one window.
    SERIAL,          ///< One serial word; prepareSerialChange and prepareSerialRead (Communication.h).
    SAVE             ///< 0x004F = 0x0200 without reads; preparePersistence (Persistence.h).
};
/** One typed candidate. Only the member named by kind is used. Slot is 0..15
 * for the slot kinds and 0 otherwise. PA_024 limit stop is part of SOFT_LIMITS,
 * its only writer.
 */
struct SettingsCandidate {
    SettingsKind kind = SettingsKind::NONE;
    uint8_t slot = 0;
    PathPolicy policy;
    PositionSlot position;
    SpeedSlot speed;
    HomingSettings homing;
    SoftLimits limits;
    InputSettings inputs;
    uint16_t inputFilter = 2; ///< PA_01A factory value 2.
    OutputSettings outputs;
    DirectionScale direction;
    SerialSetting serial;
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
    /** Declared intent to move, remove or change the contact type of an input
     * holding or receiving function 1..6 (origin, limits, release, stop,
     * emergency stop) or of an output holding or receiving BRAKE_RELEASE.
     * Without it such an edit stops after the prior read (PROTECTED_CHANGE).
     */
    bool protectedChange = false;
    /** OUTPUTS edits only: every load on DO0/DO1 may switch at any time from
     * admission through readback. Required before any OUTPUTS write.
     */
    bool outputLoadsQualified = false;
};
enum class SettingsPhase : uint8_t { PRIOR, WRITE, READBACK };
/** Refusal from the prior snapshot, before any write. */
enum class SettingsCheck : uint8_t {
    NONE,
    TRIGGER_POLARITY, ///< Contact-type change on an input holding or receiving function 9..13 (JOG, home, path).
    PROTECTED_CHANGE, ///< Protected input or brake output change without protectedChange.
    RESERVED_BITS,    ///< A kept stored bit is outside the reviewed write domain.
    SERIAL_SOURCE     ///< The stored serial word is not the value of the active route.
};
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
/** SAVE only: the checked configuration snapshot that preceded the save.
 * It holds every word the save could persist except the stored path slots
 * 0x0050..0x00DF; the set the drive actually saves is not documented.
 */
struct SaveBackup {
    uint32_t operationId = 0;              ///< Configuration read operation.
    uint64_t earliestUs = 0, latestUs = 0; ///< Its acquisition bounds.
    uint16_t storedAddress = 0, storedSerialFormat = 0, storedBaud = 0;
    bool serialRouteChange = false;        ///< Stored serial words differ from the active route; declared by the caller.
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
    SettingsCheck check = SettingsCheck::NONE;
    bool readOnly = false, revoked = false, priorKnown = false, readbackKnown = false;
    bool protectedChange = false; ///< Copied from the prerequisites.
    SettingsField fields[SETTINGS_MAX_FIELDS];
    MoveStep steps[SETTINGS_MAX_STEPS];
    SaveBackup backup; ///< SAVE only.
};

/** Check a typed candidate: slot range, known enums, documented value domains,
 * one of the five homing methods, ordered soft limits, port masks, unique
 * nonzero I/O functions and force bits backed by an assigned output. */
Status checkSettings(const SettingsCandidate&) noexcept;
/** Admit a whole-candidate edit. Requires checked stationary evidence of this
 * binding within maximumAgeUs and an inhibition guarantee for this binding and
 * candidate lasting at least until deadlineUs; an OUTPUTS edit also needs
 * outputLoadsQualified. No trigger, enable or save is part of the edit.
 * After the prior read an I/O edit keeps reserved stored bits and may stop
 * with a SettingsCheck before any write. SERIAL and SAVE are refused here.
 * Outputs stay unchanged on failure.
 */
Status prepareSettings(SettingsContext&, const SettingsCandidate&, const SettingsPrerequisites&,
                       uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Read the windows of one kind and slot without writes or motion
 * prerequisites. SERIAL (prepareSerialRead) and SAVE are refused. */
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
/** Contact bits 0..4 and the five functions. A stored value outside 0..6,
 * 9..17 or a duplicated nonzero function fails. */
Status getInputSettings(const SettingsContext&, InputSettings&) noexcept;
/** A stored coefficient above 1024 fails. */
Status getInputFilter(const SettingsContext&, uint16_t& coefficient) noexcept;
/** Contact bits 0..1, both functions and force bits 0..1. A stored function
 * outside the host whitelist or a stored force bit 2 fails. */
Status getOutputSettings(const SettingsContext&, OutputSettings&) noexcept;
/** A direction word above 1 or a subdivision outside 400..51200 fails. */
Status getDirectionScale(const SettingsContext&, DirectionScale&) noexcept;
/** True once a DIRECTION_SCALE write may have executed (acknowledged or
 * unknown). The caller must then start new configuration and reference
 * generations: prepared moves, stored targets, soft limits and any homed
 * reference were expressed in the old direction or scale. */
bool referenceMayHaveChanged(const SettingsContext&) noexcept;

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
