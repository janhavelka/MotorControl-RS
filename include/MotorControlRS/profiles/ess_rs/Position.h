/** @file Position.h
 * @brief Bounded ESS positioning: checked staging, trigger and fresh observations. No I/O.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/MoveOperation.h"
#include "MotorControlRS/profiles/ess_rs/Actions.h"
#include <limits>

namespace MotorControlRS { namespace ESS_RS {
constexpr std::size_t MOVE_REQUEST_BYTES = 19;
/** Conservative position policy, not a vendor rating or a reliability guarantee.
 * Defaults follow the ESS23-RS20 / raw firmware 0x0029 free-shaft study:
 * <=2000 rpm AND <=50000 command increments/s, ramps >=100 native ms.
 * Above about 60000 increments/s that firmware can turn a late stop normal into
 * endless creep (docs/reports/2026-11-04_stop_normal_rate_ceiling.md).
 * Other fixtures/firmware need their own qualification. Explicitly changing this
 * policy is caller-owned qualification; wire ranges remain enforced.
 * No speed/ramp is silently clamped. Does not apply to raw codec builders. */
struct PositionLimits {
    uint16_t maximumRpm = 2000;
    uint32_t maximumCommandRate = 50000;
    uint16_t minimumRampTime = 100;
};
/** Integer RPM ceiling for the supplied active drive subdivision (400..51200).
 * Returns zero for invalid subdivision/policy. No host gear/origin is needed. */
uint16_t positionSpeedLimit(uint16_t subdivision, const PositionLimits& = PositionLimits()) noexcept;
/** Shared preparation check; supplied subdivision must describe active drive
 * command increments per motor revolution, not encoder counts or host scale. */
Status checkPositionLimits(uint16_t subdivision, uint16_t rpm, uint16_t acceleration,
                           uint16_t deceleration, const PositionLimits& = PositionLimits()) noexcept;
/** Stored native finite-position profile, read from 0x0020/6. Ramp words are
 * device encodings, not physical acceleration. targetBits preserves the full
 * existing pair for explicit restoration without interpreting signed motion. */
struct PositionProfile {
    uint16_t startSpeed = 0, accelerationTime = 0, decelerationTime = 0, speed = 0;
    uint32_t targetBits = 0;
};
/** Serial positioning bit 3. INTERRUPT_CURRENT starts the stored motion even if the
 * previous motion finished before TX; it is not an only-if-busy command. */
enum class PositionInterruption : uint8_t { IGNORE, INTERRUPT_CURRENT };
/** Independently established active stored profile and native interpretation.
 * Readback or the incoming candidate alone cannot establish this qualification.
 * qualified includes start-speed compatibility, native coordinate/sign/bounds
 * semantics and applicable input/limit policy. The raw start word is retained
 * without assuming a raw-to-RPM conversion. Reset, changed settings/target or
 * contradicted evidence invalidate this witness in the application.
 * originalOperationId associates retained results; it does not prove that the
 * original is active, acknowledged or owned. The owner must establish those
 * facts, settle in-flight work and reserve original/replacement/stop results. */
struct StoredPositionQualification {
    ReadTarget target;
    uint32_t configurationGeneration = 0, originalOperationId = 0;
    uint16_t subdivision = 0;
    WordOrder wordOrder = WordOrder::HIGH_WORD_FIRST;
    PositionProfile profile;
    bool relative = true, qualified = false;
    /** Original qualification time in the prepare/advance monotonic microsecond
     * epoch; readback alone cannot renew it. Zero maximum age disables age
     * expiry, not binding/invalidation checks. */
    uint64_t qualifiedUs = 0, maximumAgeUs = 0;
};
/** Fixed non-consuming read; no operation, trigger or persistence side effects. */
std::size_t buildReadPositionProfile(uint8_t address, uint8_t*, std::size_t) noexcept;
/** Checked response; output remains unchanged on every failure. */
Status parsePositionProfile(const uint8_t*, std::size_t, uint8_t address,
                            WordOrder, PositionProfile&) noexcept;
/** Stage only the reviewed 0x0021/5 profile. Does not change start speed or
 * trigger motion. Caller owns stationary admission, saved values and readback.
 * targetBits is read as two's complement and limited to +/-0x0FFFFFFF.
 * Only order 0 (HIGH_WORD_FIRST) is admitted for this write; order 1 is
 * unmeasured within a power cycle (wired bench 10 P3/E1).
 * Returns zero without changing the buffer for invalid values/order/capacity. */
std::size_t buildWritePositionProfile(uint8_t address, const PositionProfile&,
                                     WordOrder, uint8_t*, std::size_t) noexcept;
/** Raw finite-position start only; uses the drive's already stored target and
 * profile. No cached-state admission, setup, observation or retry is implied. */
std::size_t buildStartPosition(uint8_t address, bool relative,
                               uint8_t*, std::size_t) noexcept;
/** Wire-only explicit bit-3 choice; IGNORE is byte-identical to the old overload.
 * Invalid intent/address/capacity returns zero with output unchanged. This raw
 * builder does not enforce the stored-profile admission of PositionCommand. */
std::size_t buildStartPosition(uint8_t address, bool relative, PositionInterruption,
                               uint8_t*, std::size_t) noexcept;
/** Exact target/configuration binding and caller-qualified prerequisites.
 * Configured ramp words are preserved verbatim in the reviewed FC10 window;
 * their names do not claim a physical acceleration. Qualification must include
 * active input assignments/levels and device limits; unwired is not disabled.
 * No encoder/origin is required by an otherwise valid native relative request. */
struct MovePrerequisites {
    ReadTarget target;
    uint16_t subdivision = 0; ///< Active drive value; zero/unknown rejects before work is published.
    PositionLimits limits;
    uint32_t configurationGeneration = 0;
    bool commandUnitsVerified = false, relativeBasisVerified = false;
    bool negativeTwosComplementVerified = false;
    bool configuredRampVerified = false, serialInputsPermit = false;
    bool readinessQualified = false;
    /** Caller-established relation between feedback 0x000A/B and command
     * coordinates, including scale, sign and reference. Off by default.
     * Enables exact endpoint verification when RUNNING was missed. */
    bool positionFeedbackMatchesCommand = false;
    uint16_t accelerationTime = 0, decelerationTime = 0;
    bool wordOrderKnown = false; ///< wordOrder must be known HIGH_WORD_FIRST; order 1 is refused before TX (UNSUPPORTED).
    bool startSpeedKnown = false;
    uint16_t startSpeed = 0; ///< Qualified native-RPM relation from existing 0x0020; plain ambiguous readback is insufficient. Never rewritten.
    WordOrder wordOrder = WordOrder::HIGH_WORD_FIRST;
    uint16_t rawAlarm = 0, rawMotion = 0;
    uint64_t observedUs = 0, maximumAgeUs = 0; ///< Zero disables age expiry; otherwise admission/new writes require age below this immutable budget. Operation deadlines still apply.
    /** Independent expiry of input observations and caller input qualification.
     * It caps setup/trigger writes without changing the motion observation age.
     * The default adds no expiry. A completed trigger keeps its observation budget. */
    uint64_t inputEvidenceDeadlineUs = std::numeric_limits<uint64_t>::max();
    /** Inputs X0..X3 assigned release, stop or emergency stop (functions 4-6),
     * bit i for Xi, and the INPUT_STATUS (0x0008) bits whose active level is 0
     * (a stated before-inversion mapping with inverted polarity). Nonzero adds
     * 0x0008 to each two-word observation read (wired bench 07). */
    uint8_t stopInputMask = 0, stopInputActiveLow = 0;
    /** Inputs X0..X3 assigned a limit (functions 2 or 3), bit i for Xi, and of
     * those the ones active when their status bit reads 0. Nonzero adds 0x0008
     * to each observation read like stopInputMask. Any masked active input is
     * recorded, whatever the move direction (wired bench 11). */
    uint8_t limitInputMask = 0, limitInputActiveLow = 0;
};
/** Consecutive stopped observations without arrival, after running, that end a
 * move STOPPED_SHORT. Running polls are 500 ms apart in the standalone owner;
 * natural completions on firmware 0x0029 reported arrival in the same sample
 * that cleared RUNNING (wired bench 07). */
constexpr uint8_t STOPPED_SHORT_POLLS = 2;
enum class MoveAdmission : uint8_t { OBSERVED_STATE, NATIVE_INTENT };
/** Caller-owned, read-only between API calls. WRITE_ALL stages then starts.
 * VERIFY_AND_UPDATE reads 0x0021/5, writes only a changed scalar or target pair
 * (full block for mixed changes), then starts. USE_STORED starts without setup.
 * triggerStep identifies the start token; later tokens read alarm/motion words.
 * One axis reservation must survive every staging/trigger/wait boundary.
 * uncertain includes a possibly/definitely applied setup on terminal failure;
 * a checked rejected trigger without setup does not imply execution uncertainty;
 * execution separately describes the trigger, never physical completion. */
struct MoveContext {
    MoveAdmission admission = MoveAdmission::OBSERVED_STATE;
    PositionInterruption interruption = PositionInterruption::IGNORE;
    StoredPositionQualification stored; ///< Independent immutable witness for native INTERRUPT_CURRENT only; no stationary baseline.
    ReadTarget target;
    uint32_t operationId = 0;
    MoveRequest request;
    MovePrerequisites prerequisites; ///< Immutable admitted qualification/baseline snapshot.
    AxisReference reference; ///< Consumed command-coordinate witness, copied at admission; nativeKnown=false when not needed.
    PreparedTarget prepared;
    ActionOptions options;
    ActionState state = ActionState::EMPTY;
    ActionOutcome outcome = ActionOutcome::NONE;
    ActionExecution setupExecution = ActionExecution::NOT_TRANSMITTED;
    ActionExecution execution = ActionExecution::NOT_TRANSMITTED;
    ActionCompletion completion = ActionCompletion::NOT_OBSERVED;
    bool stagingApplied = false, uncertain = false, runningObserved = false, observationKnown = false;
    bool positionConfirmed = false;
    /** RUNNING-then-ARRIVED completion under positionFeedbackMatchesCommand whose
     * final feedback differs from the known endpoint. Completion stays OBSERVED:
     * this exposes the difference without judging it, since the unit of the
     * 0x010B arrival window is undocumented. Never set by positionConfirmed. */
    bool positionMismatch = false;
    int32_t observedPosition = 0;
    uint16_t observedSpeed = 0;
    ActionEvidence positionMatchEvidence; ///< First of two consecutive exact stopped endpoint reports.
    /** Wired bench 07 witnesses: the latest 0x0008 word when observed, the first
     * report with an assigned stop/release input active, and the consecutive
     * stopped-without-arrival reports after running. */
    uint16_t rawInputs = 0;
    bool stopInputObserved = false;
    uint8_t stoppedPolls = 0;
    ActionEvidence stopInputEvidence;
    /** Wired bench 11: the first report with an assigned limit input active.
     * A later stopped report without arrival ends the move LIMIT_INPUT; an
     * arrival still completes it. A soft-limit flag (bit 5 or 6) ends the move
     * SOFT_LIMIT at that report; alarm and released stay DRIVE_FAULT. */
    bool limitInputObserved = false;
    ActionEvidence limitInputEvidence;
    uint16_t words[5] = {}, rawAlarm = 0, rawMotion = 0;
    uint64_t startedUs = 0, deadlineUs = 0, servicedUs = 0, eligibleUs = 0;
    uint8_t step = 0, polls = 0;
    uint8_t triggerStep = 1, setupOffset = 0, setupCount = 5;
    bool verificationKnown = false;
    uint16_t verificationWords[5] = {};
    uint8_t verificationRaw[15] = {};
    std::size_t verificationLength = 0;
    ActionEvidence verificationEvidence;
    ActionEvidence stagingEvidence, triggerEvidence, activityEvidence, lastObservation, failureEvidence;
    Status status;
};
struct PreparedMove {
    ActionWork kind = ActionWork::DONE;
    ReadTarget target;
    uint32_t operationId = 0;
    uint8_t step = 0, function = 0;
    uint8_t bytes[MOVE_REQUEST_BYTES] = {};
    std::size_t length = 0;
    uint16_t reg = 0, count = 0, value = 0;
    bool write = false;
    uint64_t deadlineUs = 0, eligibleUs = 0; ///< Optional readiness expiry caps writes; the operation deadline always applies.
};
/** Remembered caller intent, not a motor-state cache. Each preparation copies
 * these settings into an independent MoveContext; rejection leaves it unchanged.
 * WRITE_ALL (default) stages
 * 0x0021/5; VERIFY_AND_UPDATE compares a new read before selecting one documented
 * write; USE_STORED sends start only and explicitly relies on existing settings.
 * No cache is treated as proof that motor power/settings stayed unchanged.
 * Use nextMove/advanceMove and the application's existing owner,
 * reservation and priority-stop path; no I/O, clock, allocation or retries.
 *
 * This native route requires no prior motor observations. It does not establish
 * enable, input/limit state, origin, calibration or 0x0020 starting-speed
 * compatibility. It neither enables nor saves/clears anything implicitly.
 * targetBits are the exact device-native 32-bit target encoding. In particular,
 * supplying two's-complement bits is not qualification of negative motion.
 * Their magnitude is limited to 0x0FFFFFFF, an interpretation of the malformed
 * range printed on function manual p70; larger values reject before traffic.
 * Generic units/limits and observation-aware admission use prepareMove* instead.
 * The context retains NATIVE_INTENT; its prerequisites/reference/PreparedTarget
 * do not pretend that observations or coordinate conversion took place.
 * Success means the selected sequence was acknowledged: outcome ACKNOWLEDGED and
 * completion NOT_OBSERVED. No status polling attributes an already running
 * motion or preexisting arrival flag to this operation.
 * Use typed state reads for feedback, or prepareMove* for observed completion.
 *
 * INTERRUPT_CURRENT admits only USE_STORED with an independently qualified stored
 * witness matching target/configuration/subdivision/order, coordinate mode and
 * every requested profile/target word. No setup writes or new target staging
 * are supported. The nonzero original ID must differ from this operation ID.
 * Native relative replacement has no known endpoint; absolute replacement has
 * no observed arrival. Wrapped/reference-dependent replacement is not offered.
 * The caller accepts start-or-interrupt semantics and retains possible motion
 * after ACK until explicit checked stop/reconciliation. No local cancel is a
 * physical stop. Observed prepareMove* keeps its stationary admission.
 */
struct PositionCommand {
    ReadTarget target;
    uint16_t subdivision = 0; ///< Caller-supplied active drive value; not inferred from target bits.
    PositionLimits limits;
    WordOrder wordOrder = WordOrder::HIGH_WORD_FIRST; ///< Order 1 is refused before TX (UNSUPPORTED).
    uint16_t accelerationTime = 0, decelerationTime = 0, speedRpm = 0;
    MoveSetup setup = MoveSetup::WRITE_ALL;
    PositionInterruption interruption = PositionInterruption::IGNORE;
    uint32_t configurationGeneration = 0; ///< Nonzero and matched to stored for INTERRUPT_CURRENT; unused by legacy IGNORE.
    StoredPositionQualification stored;
    Status prepareRelative(MoveContext&, uint32_t operationId, uint32_t targetBits,
                           uint64_t nowUs, uint64_t deadlineUs) const noexcept;
    Status prepareAbsolute(MoveContext&, uint32_t operationId, uint32_t targetBits,
                           uint64_t nowUs, uint64_t deadlineUs) const noexcept;
};
/** Validate all parameters and prerequisites before publishing any work.
 * Unsupported bases, unresolved negative encoding/ramp/units and stale readiness
 * reject with output unchanged. Zero effective displacement rejects explicitly.
 * Fixed trigger flags request finite relative, noninterrupting positioning.
 * A consumed native reference is checked at nowUs, not its cached nowUs. Its
 * freshness must cover the capped write deadline; refresh it or reduce the
 * readiness budget/operation deadline before preparation. No reference is needed
 * for an otherwise valid native displacement without endpoint limits. A supplied
 * established reference must be idle, stationary and ACTUAL for relative and
 * absolute moves alike. The target magnitude is limited to 0x0FFFFFFF.
 * Observation is bounded by ActionOptions and the deadline; defaults allow 20 polls
 * 10 ms apart, about 200 ms. A longer move ends OBSERVATION_LIMIT unless the caller
 * supplies a larger budget; admission does not compare it with the expected travel. */
Status prepareMoveRelative(MoveContext&, const AxisConfig&, const AxisReference*,
                           uint32_t operationId, const MoveRequest&, const MovePrerequisites&,
                           uint64_t nowUs, uint64_t deadlineUs,
                           const ActionOptions& = ActionOptions()) noexcept;
/** Preserve a multi-turn absolute target without normalization. An unwrapped
 * native target does not require a current-position reference; its displacement
 * remains unknown. Conversions, wrapped paths and applicable limits retain their
 * required metadata. A supplied reference must be fresh and stationary and cover
 * both write budgets. Unsupported preparation leaves output unchanged. */
Status prepareMoveAbsolute(MoveContext&, const AxisConfig&, const AxisReference*,
                           uint32_t operationId, const MoveRequest&, const MovePrerequisites&,
                           uint64_t nowUs, uint64_t deadlineUs,
                           const ActionOptions& = ActionOptions()) noexcept;
/** Resolve an explicitly wrapped angular path through preparePosition, then use
 * the same native absolute sequence. Same orientation/quantized zero rejects
 * without a write. Limits never cause an alternative revolution to be chosen. */
Status prepareMoveAngle(MoveContext&, const AxisConfig&, const AxisReference*,
                        uint32_t operationId, const MoveRequest&, const MovePrerequisites&,
                        uint64_t nowUs, uint64_t deadlineUs,
                        const ActionOptions& = ActionOptions()) noexcept;
Status nextMove(const MoveContext&, uint64_t nowUs, PreparedMove&) noexcept;
/** Copies bounded evidence. Confirmed echoes acknowledge only; completion needs
 * a fresh post-trigger RUNNING report followed by arrived and stopped, or two
 * consecutive exact endpoint/zero-speed/arrived reports when the caller has
 * qualified feedback coordinates and supplied a fresh stationary baseline.
 * The latter requires an acknowledged trigger and a changed endpoint; it never
 * accepts an old arrival flag or an arbitrary position change. The RUNNING path
 * retains a differing final report in positionMismatch. Cancellation never sends stop,
 * truncates TX or retries setup/trigger. Wrong envelopes leave state unchanged.
 * A write deadline may expire before the retained operation deadline, reporting
 * READINESS. The caller must honor yielded deadlines through queue/setup/TX.
 * Native INTERRUPT_CURRENT uses copied stored qualification age instead of stationary
 * readiness, and ends ACKNOWLEDGED/NOT_OBSERVED without polling. IDs/generations
 * reject mismatched event envelopes, not bit-identical stale wire replies;
 * responseConfirmed still requires the owner's transport/echo qualification.
 * On-time trigger evidence may arrive after readiness expires; observations can
 * continue, but no new staging or trigger is yielded from stale readiness. */
Status advanceMove(MoveContext&, const ActionEvent&, uint64_t nowUs) noexcept;
}} // namespace MotorControlRS::ESS_RS

namespace MotorControlRS {
inline Status prepareMoveRelative(ESS_RS::MoveContext& c, const AxisConfig& axis,
        const AxisReference* reference, uint32_t id, const MoveRequest& request,
        const ESS_RS::MovePrerequisites& prerequisites, uint64_t now, uint64_t deadline,
        const ActionOptions& options = ActionOptions()) noexcept {
    return ESS_RS::prepareMoveRelative(c, axis, reference, id, request, prerequisites, now, deadline, options);
}
inline Status prepareMoveAbsolute(ESS_RS::MoveContext& c, const AxisConfig& axis,
        const AxisReference* reference, uint32_t id, const MoveRequest& request,
        const ESS_RS::MovePrerequisites& prerequisites, uint64_t now, uint64_t deadline,
        const ActionOptions& options = ActionOptions()) noexcept {
    return ESS_RS::prepareMoveAbsolute(c, axis, reference, id, request, prerequisites, now, deadline, options);
}
inline Status prepareMoveAngle(ESS_RS::MoveContext& c, const AxisConfig& axis,
        const AxisReference* reference, uint32_t id, const MoveRequest& request,
        const ESS_RS::MovePrerequisites& prerequisites, uint64_t now, uint64_t deadline,
        const ActionOptions& options = ActionOptions()) noexcept {
    return ESS_RS::prepareMoveAngle(c, axis, reference, id, request, prerequisites, now, deadline, options);
}
} // namespace MotorControlRS
