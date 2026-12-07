/** @file Reads.h
 * @brief Non-changing ESS identity, configuration, parameter and state reads. No I/O.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/ReadOperation.h"
#include "MotorControlRS/Units.h"
#include "MotorControlRS/profiles/ess_rs/Codec.h"
#include "MotorControlRS/profiles/ess_rs/Homing.h"

namespace MotorControlRS { namespace ESS_RS {

constexpr std::size_t READ_MAX_STEPS = 5;
constexpr std::size_t READ_MAX_REPLY_BYTES = 37;
constexpr std::size_t READ_INPUT_COUNT = 4;
constexpr std::size_t STATE_BLOCK_COUNT = 3;
enum class ReadKind : uint8_t { IDENTITY, CONFIG, STATE, VELOCITY_PARAMETERS, HOMING_PARAMETERS };
enum class StateBlock : uint8_t { MOTION, IO, FEEDBACK };

/** Copied wire provenance for each consumed step, including a failing reply.
 * Failed and partial operations retain this evidence. Every read kind publishes
 * only a whole successful operation.
 * deliveredUs is application servicing, not freshness. */
struct ReadStepObservation {
    uint16_t first = 0, count = 0;
    ReadEventKind event = ReadEventKind::FRAME;
    uint8_t raw[READ_MAX_REPLY_BYTES] = {};
    std::size_t length = 0, receivedLength = 0; ///< Copied prefix and full supplied size.
    bool qualified = false;
    uint64_t attemptedUs = 0; ///< Earliest step eligibility, not exact drive sample time.
    uint64_t earliestUs = 0, latestUs = 0, deliveredUs = 0;
    int32_t transportDetail = 0; ///< Original application transport reason, if supplied.
    std::size_t txAccepted = 0;
    bool executionUnknown = false;
    Status status;
    FrameError frameError = FrameError::NONE;
};

/** Fixed caller-owned storage. Treat fields as read-only between API calls.
 * Preparation snapshots target, active transport and declared wiring. One fixed
 * absolute deadline covers every step; no retries or renewed budget exist. */
struct ReadContext {
    ReadTarget target;
    uint32_t operationId = 0;
    uint32_t configurationGeneration = 0; ///< Parameter-read admission generation; distinct from target binding.
    ReadKind kind = ReadKind::IDENTITY;
    ReadState state = ReadState::EMPTY;
    ReadOutcome outcome = ReadOutcome::NONE;
    uint64_t startedUs = 0, deadlineUs = 0, servicedUs = 0;
    uint8_t step = 0, completedSteps = 0;
    Status status;
    ActiveSerialTuple activeSerial;
    InputWiring wiring[READ_INPUT_COUNT] = {};
    uint32_t configOperationId = 0;
    bool stateWordOrderKnown = false, stateAlgorithmKnown = false;
    WordOrder stateWordOrder = WordOrder::HIGH_WORD_FIRST;
    ControlAlgorithm stateAlgorithm = ControlAlgorithm::OPEN_LOOP;
    ReadStepObservation observations[READ_MAX_STEPS];
};

/** Repeated nextRead yields the same step; application admission prevents
 * duplicate transmission. Bytes are an FC03 request, never a motor action. */
struct PreparedRead {
    ReadTarget target;
    uint32_t operationId = 0;
    uint8_t step = 0;
    uint16_t first = 0, count = 0;
    uint8_t bytes[READ_REQUEST_LEN] = {};
    std::size_t length = 0;
    uint64_t deadlineUs = 0;
};

enum class ReadResolution : uint8_t {
    RESOLVED, UNKNOWN_CODE, MODEL_MAPPING_UNRESOLVED,
    VERSION_MAPPING_UNRESOLVED, DIP_MAPPING_UNRESOLVED,
    SCALE_UNRESOLVED, ZERO_ENCODER_SCALE, SIGNED_ENCODING_UNRESOLVED,
    UNIT_UNSPECIFIED, WORD_ORDER_UNRESOLVED, ALGORITHM_UNRESOLVED
};

/** One checked JOG parameter window, not desired/staged velocity or readiness.
 * Raw words survive unknown/out-of-policy values. The InRange flags compare ramp
 * words with the library's conservative numeric admission bounds 0..2000, not
 * verified drive limits or a physical conversion. The source's annotated defaults
 * leave speed signed encoding and speed/ramp scaling unresolved.
 * configurationGeneration is the caller's admitted snapshot, even if historical.
 * Provenance owns its bytes; no RX buffer or caller pointer is retained. */
struct VelocityParametersObservation {
    ReadTarget target;
    uint32_t operationId = 0, configurationGeneration = 0;
    uint16_t rawSpeed = 0, rawAccelerationTime = 0, rawDecelerationTime = 0;
    bool accelerationTimeInRange = false, decelerationTimeInRange = false;
    ReadResolution speedSignedResolution = ReadResolution::SIGNED_ENCODING_UNRESOLVED;
    ReadResolution speedScaleResolution = ReadResolution::SCALE_UNRESOLVED;
    ReadResolution rampScaleResolution = ReadResolution::SCALE_UNRESOLVED;
    ReadStepObservation provenance;
};

/** One checked seven-word homing window, not active qualification or origin.
 * All raw words survive unknown/out-of-range values. Consult auxiliaryKnown and
 * methodKnown before using the typed codes; methodSupport describes software
 * implementation only, never mechanical/firmware qualification. Negative method
 * wire encoding is unresolved, so 0xFFFC..0xFFFF remain unknown raw codes.
 * InRange flags compare words with the library's conservative numeric admission
 * bounds (search 5..3000, return 5..300, ramp 30..2000). They establish neither
 * verified drive limits nor physical speed/ramp conversion or qualification.
 * Offset words remain in address order; WORD_ORDER applicability, sign and scale
 * are unresolved even when both words are zero. Zero proves no calibrated origin.
 * Provenance owns its bytes; configurationGeneration is the admitted snapshot. */
struct HomingParametersObservation {
    ReadTarget target;
    uint32_t operationId = 0, configurationGeneration = 0;
    uint16_t rawAuxiliary = 0, rawMethod = 0, rawSearchSpeed = 0, rawReturnSpeed = 0, rawRampTime = 0;
    uint16_t rawOffsetWords[2] = {};
    bool auxiliaryKnown = false, methodKnown = false;
    HomingAuxiliary auxiliary = HomingAuxiliary::KEEP_POSITION_SET_ZERO;
    HomingMethod method = HomingMethod::METHOD_35;
    HomeSupport methodSupport = HomeSupport::UNRESOLVED;
    bool searchSpeedInRange = false, returnSpeedInRange = false, rampTimeInRange = false;
    ReadResolution speedScaleResolution = ReadResolution::SCALE_UNRESOLVED;
    ReadResolution rampScaleResolution = ReadResolution::SCALE_UNRESOLVED;
    ReadResolution offsetWordOrderResolution = ReadResolution::WORD_ORDER_UNRESOLVED;
    ReadResolution offsetSignedResolution = ReadResolution::SIGNED_ENCODING_UNRESOLVED;
    ReadResolution offsetScaleResolution = ReadResolution::SCALE_UNRESOLVED;
    ReadStepObservation provenance;
};

/** The raw codes are evidence, not a guessed model or firmware interpretation. */
struct IdentityObservation {
    ReadTarget target;
    uint32_t operationId = 0;
    uint16_t rawModel = 0, rawVersion = 0, rawActiveNode = 0, rawDip = 0;
    bool activeNodeKnown = false;
    uint8_t activeNode = 0;
    ReadResolution modelResolution = ReadResolution::MODEL_MAPPING_UNRESOLVED;
    ReadResolution versionResolution = ReadResolution::VERSION_MAPPING_UNRESOLVED;
    ReadResolution dipResolution = ReadResolution::DIP_MAPPING_UNRESOLVED;
    RegisterIssue dipIssues = RegisterIssue::NONE;
    ActiveSerialTuple activeSerial;
    ReadStepObservation provenance;
};

/** Stored/readback register codes, separate from observed activeSerial. */
struct RawConfig {
    uint16_t direction = 0, subdivision = 0;
    uint16_t customNode = 0, baud = 0, format = 0;
    uint16_t overLimitStop = 0, softLimitEnable = 0, wordOrder = 0;
    uint16_t inputPolarity = 0, inputFunctions[READ_INPUT_COUNT] = {};
    uint16_t algorithm = 0, encoderResolution = 0;
};

/** Consult each known flag before using its typed enum. Unknown codes remain a
 * successful read. Input levels are explicitly unavailable in this operation.
 * units contains only configured encoder READBACK metadata when nonzero; command
 * subdivision remains unresolved and is never automatically promoted to a scale.
 * Encoder metadata proves no physical resolution, IC, interface or readiness. */
struct ConfigObservation {
    ReadTarget target;
    uint32_t operationId = 0;
    RawConfig raw;
    bool directionKnown = false, baudKnown = false, formatKnown = false;
    bool overLimitStopKnown = false, softLimitEnableKnown = false, wordOrderKnown = false;
    bool algorithmKnown = false, inputFunctionKnown[READ_INPUT_COUNT] = {};
    DefaultDirection direction = DefaultDirection::NORMAL;
    BaudRateCode baud = BaudRateCode::BAUD_115200;
    SerialFormatCode format = SerialFormatCode::FORMAT_8N1;
    OverLimitStop overLimitStop = OverLimitStop::FREE_PARKING;
    SoftLimitEnable softLimitEnable = SoftLimitEnable::LIMITS_OFF;
    WordOrder wordOrder = WordOrder::HIGH_WORD_FIRST;
    ControlAlgorithm algorithm = ControlAlgorithm::OPEN_LOOP;
    InputFunction inputFunctions[READ_INPUT_COUNT] = {};
    bool inputInverted[READ_INPUT_COUNT] = {};
    uint16_t unknownPolarityBits = 0;
    InputWiring wiring[READ_INPUT_COUNT] = {};
    bool inputLevelKnown[READ_INPUT_COUNT] = {}, inputLevel[READ_INPUT_COUNT] = {};
    RegisterIssue subdivisionIssues = RegisterIssue::SCALE_UNRESOLVED;
    RegisterIssue customNodeIssues = RegisterIssue::MODEL_APPLICABILITY;
    RegisterIssue overLimitStopIssues = RegisterIssue::SEMANTICS_UNRESOLVED;
    RegisterIssue softLimitIssues = RegisterIssue::SOURCE_CONFLICT;
    ReadResolution subdivisionResolution = ReadResolution::SCALE_UNRESOLVED;
    ReadResolution encoderResolution = ReadResolution::ZERO_ENCODER_SCALE;
    UnitConfig units;
    ActiveSerialTuple activeSerial;
    ReadStepObservation provenance[READ_MAX_STEPS];
};

/** CURRENT_POSITION is given position in open-loop mode and subdivision-equivalent
 * encoder feedback in closed-loop mode. Neither is raw encoder counts. Unknown
 * algorithm/configuration does not establish actual versus commanded feedback. */
enum class PositionSource : uint8_t {
    UNRESOLVED, COMMAND_GIVEN, SUBDIVISION_EQUIVALENT_FEEDBACK
};
/** One block of a successful state read. All blocks come from the same FC03
 * reply; the manual does not say whether the drive samples them together.
 * Fields outside block are unavailable, even though their raw storage is zero.
 * pairKnown permits unsigned bit assembly only: signed values and physical units
 * remain unresolved. Input/output booleans are logical valid levels, not voltage.
 * Unknown bits/codes remain intact; an alarm decode is independent of readiness. */
struct StateObservation {
    ReadTarget target;
    uint32_t operationId = 0, configOperationId = 0;
    StateBlock block = StateBlock::MOTION;
    uint16_t rawAlarm = 0, rawMotion = 0, unknownMotionBits = 0;
    bool alarmKnown = false;
    AlarmCode alarm = AlarmCode::NORMAL;
    bool inPosition = false, homingComplete = false, running = false;
    bool alarmFlag = false, released = false, enabled = false;
    bool positiveSoftLimit = false, negativeSoftLimit = false;
    uint16_t rawInputs = 0, rawOutputs = 0, unknownInputBits = 0, unknownOutputBits = 0;
    bool inputs[READ_INPUT_COUNT] = {}, outputs[2] = {};
    uint16_t rawPositionWords[2] = {}, rawSpeed = 0;
    bool pairKnown = false;
    uint32_t rawPosition = 0;
    PositionSource positionSource = PositionSource::UNRESOLVED;
    ReadResolution wordOrderResolution = ReadResolution::WORD_ORDER_UNRESOLVED;
    ReadResolution positionSourceResolution = ReadResolution::ALGORITHM_UNRESOLVED;
    ReadResolution positionSignedResolution = ReadResolution::SIGNED_ENCODING_UNRESOLVED;
    ReadResolution positionScaleResolution = ReadResolution::SCALE_UNRESOLVED;
    ReadResolution speedSignedResolution = ReadResolution::SIGNED_ENCODING_UNRESOLVED;
    ReadResolution speedUnitResolution = ReadResolution::UNIT_UNSPECIFIED;
    ReadStepObservation provenance;
};

ReadCapabilities readCapabilities() noexcept;
/** Output context stays unchanged if arguments are rejected. IDs/generation
 * must be nonzero and address unicast; deadline must be strictly after nowUs. */
Status prepareIdentity(ReadContext& output, const ReadTarget& target, uint32_t operationId,
                       uint64_t nowUs, uint64_t deadlineUs,
                       const ActiveSerialTuple& activeSerial = ActiveSerialTuple()) noexcept;
Status prepareConfig(ReadContext& output, const ReadTarget& target, uint32_t operationId,
                     uint64_t nowUs, uint64_t deadlineUs,
                     const ActiveSerialTuple& activeSerial = ActiveSerialTuple(),
                     const InputWiring* wiring = nullptr) noexcept;
/** One FC03 0x001D/3 step with immutable deadline and explicit nonzero
 * configuration generation. Same target/tuple/time rules as prepareIdentity;
 * rejected preparation preserves output. Performs no writes or qualification. */
Status prepareVelocityParameters(ReadContext& output, const ReadTarget& target, uint32_t operationId,
                                 uint32_t configurationGeneration, uint64_t nowUs, uint64_t deadlineUs,
                                 const ActiveSerialTuple& activeSerial = ActiveSerialTuple()) noexcept;
/** One FC03 0x0030/7 step (19-byte reply), with the same nonzero generation,
 * target/tuple/time/deadline and output-preservation contract as velocity reads.
 * No offset assembly, write, motion trigger or qualification is performed. */
Status prepareHomingParameters(ReadContext& output, const ReadTarget& target, uint32_t operationId,
                               uint32_t configurationGeneration, uint64_t nowUs, uint64_t deadlineUs,
                               const ActiveSerialTuple& activeSerial = ActiveSerialTuple()) noexcept;
/** One FC03 0x0006/7 step (19-byte reply): alarm, motion status, inputs,
 * outputs, position pair and speed. Supplied configuration is copied only if its
 * exact target/generation matches. Unknown configuration leaves pair/source
 * decoding explicitly unresolved. No word in this window is read-to-clear. */
Status prepareState(ReadContext& output, const ReadTarget& target, uint32_t operationId,
                    uint64_t nowUs, uint64_t deadlineUs,
                    const ActiveSerialTuple& activeSerial = ActiveSerialTuple(),
                    const ConfigObservation* config = nullptr) noexcept;
/** Output unchanged on failure. Expiry refuses more traffic; supply a DEADLINE
 * event to terminalize an operation with no retained on-time completion. */
Status nextRead(const ReadContext&, uint64_t nowUs, PreparedRead& output) noexcept;
/** Rejected malformed envelopes/wrong tokens leave context unchanged. OK means
 * the correlated event was consumed: inspect state/outcome/status for success or
 * terminal failure. Qualified final closure <= deadline may be delivered later;
 * a partial completion serviced at/after deadline terminates without more work.
 * CANCEL is local cancellation, never a motor stop. No borrowed pointer remains. */
Status advanceRead(ReadContext&, const ReadEvent&, uint64_t nowUs) noexcept;
/** Atomic publication only after the complete successful operation. The output
 * is unchanged on any error, partial result or wrong operation kind. */
Status getIdentity(const ReadContext&, IdentityObservation& output) noexcept;
Status getConfig(const ReadContext&, ConfigObservation& output) noexcept;
/** Publishes only the complete successful velocity-parameter read. Unknown raw
 * values succeed; wrong kind, incomplete or failed reads preserve output. */
Status getVelocityParameters(const ReadContext&, VelocityParametersObservation& output) noexcept;
/** Whole successful homing-parameter observation only. Unknown raw codes succeed;
 * wrong kind, pending and failed reads preserve output. No frame pointer remains. */
Status getHomingParameters(const ReadContext&, HomingParametersObservation& output) noexcept;
/** Publishes one block of the complete successful state read. Index corresponds
 * to StateBlock. Wrong kind, pending or failed reads and an invalid index
 * preserve output. */
Status getStateBlock(const ReadContext&, uint8_t block, StateObservation& output) noexcept;

}} // namespace MotorControlRS::ESS_RS
