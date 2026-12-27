// SPDX-License-Identifier: MIT
#pragma once

#include "../common/RtuBusOwner.h"
#include "MotorControlRS/Traffic.h"
#include "MotorControlRS/profiles/ess_rs/Discovery.h"
#include "../common/HostSerial.h"
#include "../common/BenchIo.h"
#include "../common/FixtureWiring.h"
#include "StateCache.h"
#include "AxisConsole.h"
#include "SimpleMotion.h"
#include "MoveRelation.h"
#include "DiscoveryScan.h"
#include "Lc57Console.h"
#include "Tl57Console.h"
#include "QualificationConsole.h"
#include "IoQualification.h"
#include "DriveGroup.h"
#include "ProfileCandidate.h"
#include "TargetPair.h"
#include "ParameterWrite.h"
#include "InputStartRoute.h"
#include "VelocityLimits.h"
#include "PositionLimitsRoute.h"
#include "SettingCandidates.h"
#include "CommissioningFacts.h"
#include "MotorControlRS/profiles/ess_rs/Codec.h"
#include "MotorControlRS/profiles/ess_rs/Reads.h"
#include "MotorControlRS/profiles/ess_rs/Actions.h"
#include "MotorControlRS/profiles/ess_rs/Position.h"
#include "MotorControlRS/profiles/ess_rs/Velocity.h"
#include "MotorControlRS/profiles/ess_rs/DriverSettings.h"
#include "MotorControlRS/profiles/ess_rs/Homing.h"
#include "MotorControlRS/profiles/ess_rs/Communication.h"
#include "MotorControlRS/profiles/ess_rs/Persistence.h"

namespace MotorControlRSExample { namespace Probe {

const char* outcomeName(Rtu::Outcome value);
const char* cancellationName(Rtu::Cancellation value);

constexpr std::size_t LINE_CAPACITY = 128;
// Full-width common position, fixture options, explicit address and correlation.
constexpr std::size_t LC57_LINE_CAPACITY = 640, LC57_TOKEN_CAPACITY = 34;
/** Bound of one group member in a terminal group line, and of its common fields.
 * The worst case is measured by group_app_test; one complete line always fits. */
constexpr std::size_t GROUP_MEMBER_LINE_BYTES = 3072;
constexpr std::size_t OUTPUT_CAPACITY = GROUP_MEMBER_LINE_BYTES * (GROUP_CAPACITY + 1) > 8192 ?
    GROUP_MEMBER_LINE_BYTES * (GROUP_CAPACITY + 1) : 8192;
constexpr std::size_t OUTSTANDING_CAPACITY = 10; // Advertised by protocol 3: nine ordinary correlations plus one stop.
constexpr std::size_t LC57_STOP_FIRST = OUTSTANDING_CAPACITY + 3 + GROUP_STOP_OPERATIONS;
constexpr std::size_t TL57_STOP_FIRST = LC57_STOP_FIRST + LC57_STOP_OPERATIONS;
constexpr std::size_t OUTSTANDING_SLOTS = TL57_STOP_FIRST + TL57_STOP_OPERATIONS;
constexpr std::size_t STOP_REPLY_CAPACITY = 7;
constexpr std::size_t STOP_REPLY_STORAGE = STOP_REPLY_CAPACITY + LC57_STOP_OPERATIONS + TL57_STOP_OPERATIONS;
constexpr std::size_t PROBE_TX_CAPACITY = 8;
// Holds the 69-byte normal reply to the 0x0020/32 exception example unshortened.
constexpr std::size_t PROBE_RX_CAPACITY = 72;
static_assert(PROBE_RX_CAPACITY >= MotorControlRS::ESS_RS::EXCEPTION_READ_MAX_REPLY_LEN, "exception example rx_hex");
// Fixed non-consuming FC03 timing fixture; function manual physical p77.
constexpr uint16_t CAPTURE_FIRST = 0x0130, CAPTURE_WORDS = 16;
// D8 read-only experiment window (wired bench 15 T14); function manual physical p73.
constexpr uint16_t EXPERIMENT_FIRST = 0x003B, EXPERIMENT_WORDS = 2;

/** Host action result; admitted reads and recovery complete asynchronously. */
enum class Action : uint8_t { OK, BUSY, RECOVERY_REQUIRED, UNAVAILABLE, FAILED,
    QUEUE_FULL, RESULTS_FULL, IDS_EXHAUSTED, INVALID, ALREADY_TERMINAL,
    TIMING_UNQUALIFIED, UNSUPPORTED, AXIS_CONFLICT, UNRESOLVED, UNIMPLEMENTED, QUALIFICATION_REQUIRED, REFERENCE_NOT_READY, OPERATING_LIMIT, TARGET_RANGE,
    ORIGINAL_STOPPED ///< position interrupt: RUNNING clear in a checked read-state motion sample newer than the start ACK (not proven arrival).
};

enum class DebugMode : uint8_t { OFF, RAW, DECODED };
/** Presentation only; \@ID commands always select JSON independently. */
enum class Format : uint8_t { HUMAN, JSON };
struct DebugSnapshot {
    DebugMode mode = DebugMode::OFF;
    uint64_t observed = 0, emitted = 0, dropped = 0, missed = 0, skipped = 0, cursor = 0;
    uint32_t overwritten = 0, captureDropped = 0;
    std::size_t retained = 0, capacity = 0;
};

enum class MotionProfileCommand : uint8_t { INSPECT, SNAPSHOT, RESTORE, FORGET };
enum class MotionProfilePhase : uint8_t { EMPTY, READ, RESTORE, READBACK };
/** Explicit position-parameter snapshot and checked restoration. */
struct MotionProfileView {
    bool pending = false, saved = false, restored = false, ok = false;
    bool restoreUnsettled = false; ///< Accepted restoration needs fresh stored-value reconciliation.
    MotionProfilePhase phase = MotionProfilePhase::EMPTY;
    uint8_t address = 0;
    uint32_t generation = 0, serialGeneration = 0, bindingGeneration = 0;
    bool startSpeedRelationRequired = false, startSpeedRelationValid = false;
    uint64_t relationQualifiedUs = 0; ///< Original install time of a usable explicit relation.
    uint32_t writeConfigurationGeneration = 0, writeSerialGeneration = 0, writeBindingGeneration = 0;
    uint64_t writeDeadlineUs = 0; ///< Immutable deadline of retained restoration write, separate from new reads.
    uint16_t original[6] = {}, current[6] = {};
    uint8_t tx[19] = {}, rx[64] = {}, writeReply[8] = {}, writeTx[19] = {};
    std::size_t txLength = 0, rxLength = 0, writeReplyLength = 0, writeTxLength = 0;
    uint64_t txAccepted = 0, closureEarliestUs = 0, closureLatestUs = 0;
    uint64_t deadlineUs = 0, deliveredUs = 0, writeTxAccepted = 0, writeEarliestUs = 0, writeLatestUs = 0, writeDeliveredUs = 0;
    bool writeQualified = false, writeExecutionUnknown = false, txComplete = false, writeTxComplete = false;
    bool closureQualified = false, executionUnknown = false;
    const char* error = "none";
};

/** Application declaration, separate from drive assignments and observed levels.
 * Terminals0..3 name X0..X3;4..5 name Y0..Y1. No device or MCU I/O. */
struct WiringRequest {
    uint8_t terminal = 0;
    MotorControlRS::InputWiring state = MotorControlRS::InputWiring::UNKNOWN;
};
/** Effective session declaration of the selected axis, where each terminal's
 * value came from, the immutable board declaration of this address and the
 * board table state. fixtureError names the first validation error when the
 * table is INVALID, otherwise it is null. */
struct WiringSnapshot {
    MotorControlRS::ReadTarget target;
    uint32_t configurationGeneration = 0;
    MotorControlRS::InputWiring inputs[4] = {}, outputs[2] = {};
    WiringSource inputSources[4] = {}, outputSources[2] = {};
    BoardWiring board;
    FixtureState fixture = FixtureState::ABSENT;
    const char* fixtureError = nullptr;
    /// Bench output -> drive terminal map (wired bench 08), BenchIo order; -1 none.
    int8_t benchOutputs[FIXTURE_BENCH_OUTPUTS] = {FIXTURE_OUTPUT_NONE, FIXTURE_OUTPUT_NONE,
                                                  FIXTURE_OUTPUT_NONE, FIXTURE_OUTPUT_NONE};
    FixtureState benchOutputMap = FixtureState::ABSENT;
    const char* benchOutputMapError = nullptr;
};
/** Preserve unresolved driver semantics separately from missing prerequisites. */
Action driverAdmissionStatus(const MotorControlRS::Status&) noexcept;

/** Named cause of the latest settings refusal that the selected axis's input
 * facts decided (wired bench 03). reason is input_facts_required (a terminal
 * has no record of the purpose), input_facts_stale (a record no longer matches
 * current reads, binding, configuration or age) or input_active (an assigned
 * limit/stop/control input reads active).
 * Purpose motion (wired bench 07): a move, velocity, home, group move or stage
 * refused by the shared stop/release rule, reason stop_input_active,
 * release_input_active, input_state_stale or input_mapping_unknown.
 * Purpose assign (wired bench 02 W05): an `io set` terminal change without
 * matching facts, reason wiring_unknown, assign_facts_required,
 * assign_facts_stale or assign_facts_differ; the result code is unchanged.
 * readFirst names the command that supplies the missing evidence. Static text. */
struct SettingsRefusal {
    const char* reason = nullptr;
    const char* readFirst = nullptr;
    const char* purpose = nullptr; ///< configure, segment, motion or assign.
    int8_t terminal = -1; ///< X0..X3 = 0..3, Y0..Y1 = 4..5 (assign only): the first terminal that decided it.
    uint8_t address = 0; ///< Requested drive for a move or stage readiness refusal.
};

/** Host-only qualification workload. Changes never configure the motor. */
struct LoadSettings {
    uint32_t workUs = 0;       ///< Competing work per 10 ms period, at most 5000 us.
    uint32_t ownerDelayUs = 0; ///< Active runner service delay, at most 20000 us.
    uint32_t consoleBytes = 0; ///< Competing console bytes per period, at most 256.
};

/** Retained fixture measurements. Section durations are not total CPU use. */
struct LoadSnapshot {
    LoadSettings settings;
    uint64_t elapsedUs = 0, workUs = 0, workIterations = 0;
    uint64_t consoleLines = 0, consoleDropped = 0;
    uint64_t captureUs = 0, captureSamples = 0, timerCallbacks = 0;
    uint64_t ownerGapMaxUs = 0, captureGapMaxUs = 0;
    uint32_t workStackFreeBytes = 0;
    uint32_t sampleGapLimitUs = 0, captureHighWater = 0;
    bool sampleGapExceeded = false;
    bool timer = false, ready = false;
    bool cpuValid = false;
    uint8_t cpu0BusyPct = 0, cpu1BusyPct = 0; ///< Optional scheduler-derived estimate.
};

/** Finite opt-in state observation polling. No consuming fields or retries. */
struct MonitorSettings {
    bool enabled = false;
    uint32_t intervalMs = 0; ///< Enabled range 100..60000 ms.
    uint32_t count = 0; ///< Enabled finite count 1..1000.
};
struct MonitorSnapshot {
    MonitorSettings settings;
    uint32_t remaining = 0, operationId = 0;
    uint64_t nextDueUs = 0, admitted = 0, rejected = 0, cancelled = 0;
};

struct HostRequest { HostTuple tuple; bool restore = false; };
enum class HostFailure : uint8_t { NONE, ADAPTER, RUNNER, RESTORE };
/** Host session only; unknown active configuration blocks motor traffic until
 * explicit repair. Tuple generation is separate from device/axis generations. */
struct HostSnapshot {
    HostTuple original, requested, active;
    bool activeKnown = true, blocked = false, configuring = false;
    uint32_t generation = 1;
    uint32_t actualBaud = 0; ///< Programmed SDK divider result; zero while unknown.
    HostTiming timing;
    HostFailure failure = HostFailure::NONE;
    uint32_t supportedBauds[4] = {}; ///< Adapter-reported baud list; zero entries absent.
    bool supportedFormats[4] = {}; ///< Adapter-reported HostFormat slots.
};

enum class CommunicationCommandKind : uint8_t {
    PREVIEW, BEGIN, SELECT_BEFORE, SELECT_REQUESTED, CONFIRM_BEFORE, CONFIRM_REQUESTED, FINISH
};
/** Explicit session action; null callback input inspects without mutation. */
struct CommunicationCommand {
    CommunicationCommandKind kind = CommunicationCommandKind::PREVIEW;
    MotorControlRS::ESS_RS::CommunicationRequest request;
    uint8_t address = 1;
};
/** Borrowed core context remains valid through synchronous JSON formatting.
 * Host settings are separate from observed responding drive settings. */
struct CommunicationView {
    const MotorControlRS::ESS_RS::CommunicationContext* context = nullptr;
    bool pending = false, owned = false, routeReady = false;
    HostSnapshot host;
};

enum class PersistenceCommandKind : uint8_t { PREVIEW, BEGIN, VERIFY, FINISH, SNAPSHOT, SELECT_BEFORE,
                                               BASELINE, MARKER, RESTART, RESTORE };
/** One explicit persistence session action; null input inspects cached evidence.
 * BEGIN needs stated persistence facts and consumes them; BEGIN of
 * FACTORY_RESTORE is refused before TX (view reason recommissioning_unavailable). */
struct PersistenceCommand {
    PersistenceCommandKind kind = PersistenceCommandKind::PREVIEW;
    MotorControlRS::ESS_RS::PersistenceKind request = MotorControlRS::ESS_RS::PersistenceKind::SAVE;
    uint8_t address = 0;
    uint64_t bootId = 0; ///< Required on all four JOG witness commands.
    uint32_t token = 0, markerId = 0; ///< Snapshot for BASELINE, invocation thereafter. RESTART/RESTORE also name the marker.
    uint32_t sourceId = 0; ///< Independent stored baseline or drive power observation.
    uint64_t observedUs = 0; ///< Observation completion on the continuous controller clock.
    uint16_t speed = 0, acceleration = 0, deceleration = 0;
};

/** One optional JOG witness under the current standalone SAVE lease. */
enum class WitnessPhase : uint8_t {
    NONE, BASELINE, READY, SAVED, MARKING, MARKED, RESTARTING, RESTARTED, RESTORING, RESTORED, FAILED
};
struct PersistenceWitness {
    uint64_t bootId = 0;
    WitnessPhase phase = WitnessPhase::NONE;
    uint8_t address = 0;
    uint32_t binding = 0, serialGeneration = 0, configurationGeneration = 0;
    uint32_t snapshotId = 0, saveId = 0, baselineSource = 0, priorId = 0;
    uint64_t baselineUs = 0, priorUs = 0;
    uint16_t stored[3] = {}, prior[3] = {};
    uint32_t observationSource = 0, afterId = 0;
    uint64_t observedUs = 0, afterUs = 0;
    uint16_t after[3] = {};
    bool powerCycle = false;
    ParameterWriteView marker, restore;
    const char* error = "none";
};
/** Borrowed context is valid through synchronous formatting. Verification is
 * register/state evidence, never a claim that nonvolatile saving completed. */
struct PersistenceView {
    uint64_t bootId = 0; ///< Controller instance for correlation across reused operation IDs.
    const MotorControlRS::ESS_RS::PersistenceContext* context = nullptr;
    const PersistenceWitness* witness = nullptr;
    const MotorControlRS::ESS_RS::PersistencePrerequisites* baseline = nullptr;
    bool pending = false, owned = false, routeReady = false;
    bool snapshotKnown = false;
    bool parentSession = false, finished = false;
    uint8_t invocations = 0; ///< At most two explicit nonvolatile write admissions per boot.
    bool snapshotFailed = false;
    uint8_t verificationAttempts = 0; ///< Successful or failed explicit read sequences, maximum two.
    const char* reason = nullptr; ///< Named refusal of the call, or nullptr (wired bench 17).
    HostSnapshot host;
};

/** Task-context cached host observations. No probe establishes motor readiness. */
struct Snapshot {
    HostSnapshot serial;
    uint8_t address = 1;
    uint32_t baud = 0;
    uint32_t responseTimeoutUs = 0;
    uint32_t replyGapUs = 0, gap15Us = 0, gap35Us = 0;
    uint32_t staleAfterMs = 0; ///< Zero disables age-only expiry; observation ages remain visible.
    uint64_t uptimeMs = 0;
    bool ready = false;
    bool timingQualified = false;
    bool writeResponseConfirmed = false, axisReserved = false;
    bool busy = false;
    bool transmitEnabled = false; ///< Asserted or uncertain DE, including fault cleanup.
    bool recoveryRequired = false;
    Rtu::Phase phase = Rtu::Phase::IDLE;
    Rtu::Reason transport = Rtu::Reason::NONE;
    bool codecChecked = false;
    MotorControlRS::Status codec;
    MotorControlRS::ESS_RS::FrameError frameError = MotorControlRS::ESS_RS::FrameError::NONE;
    bool probeKnown = false;
    bool probeOk = false;
    uint8_t probeAddress = 0; ///< Address of latest transmitted attempt, not the default target.
    bool lc57ProbeKnown = false, lc57ProbeResponsive = false;
    bool lc57SubdivisionKnown = false;
    uint16_t lc57Subdivision = 0;
    uint8_t lc57ProbeAddress = 0;
    uint32_t lc57ProbeGeneration = 0, lc57ProbeOperationId = 0;
    bool tl57ProbeKnown = false, tl57ProbeResponsive = false;
    bool tl57VersionKnown = false;
    uint16_t tl57Version = 0;
    uint8_t tl57ProbeAddress = 0;
    uint32_t tl57ProbeGeneration = 0, tl57ProbeOperationId = 0;
    bool modelKnown = false; ///< Last checked successful model is retained across failed reads.
    uint8_t modelAddress = 0; ///< Target of rawModel and its observation/delivery timestamps.
    uint32_t modelOperationId = 0; ///< Successful observation's operation ID; zero while unknown.
    uint16_t rawModel = 0;
    uint64_t ageMs = 0; ///< Conservative age from observedEarliestUs; absent bounds print null.
    uint64_t observedEarliestUs = 0, observedLatestUs = 0, deliveredUs = 0;
    uint64_t recoveryGuardUntilUs = 0;
    uint64_t deadlineUs = 0; ///< Earliest outstanding request/recovery absolute deadline.
    bool timerCapture = false;
    bool cacheOffSupported = false, sampleGapExceeded = false, cacheInterrupted = false;
    uint32_t sampleGapLimitUs = 0;
    uint32_t readBudget = Rtu::READ_BUDGET;
    uint32_t operationId = 0;
    uint32_t cachedIdentityId = 0, cachedConfigId = 0;
    uint8_t cachedIdentityAddress = 0, cachedConfigAddress = 0;
    uint32_t cachedIdentityGeneration = 0, cachedConfigGeneration = 0, bindingGeneration = 0;
    std::size_t pending = 0, retained = 0, reserved = 0;
    std::size_t pendingCapacity = 0, resultCapacity = 0, outstandingCapacity = OUTSTANDING_CAPACITY;
    std::size_t outputQueued = 0;
    uint64_t outputBlocked = 0, outputShortWrites = 0, inputBytes = 0, inputLines = 0, inputDropped = 0;
    uint64_t stopEvidenceOverwritten = 0; ///< Delivered failed stop results replaced by a newer stop.
    uint32_t automaticRecoveryOperationId = 0; ///< Latest retained recovery started by a held stop, or zero.
    bool previousRuntimeValid = false;
    bool ownerWatchdog = false;
    int32_t ownerWatchdogError = 0;
    uint32_t resetReason = 0, ownerWatchdogTimeoutMs = 0;
    uint32_t usbStallCount = 0, usbStallNudges = 0, usbInterruptRaw = 0, usbInterruptEnable = 0;
    uint32_t usbInFifoState = 0, usbEndpoint = 0;
    uint64_t usbStallLongestUs = 0;
    bool usbStallActive = false, usbConnected = false;
    uint64_t ownerCompletedLoops = 0, ownerWatchdogFeedUs = 0;
    uint32_t previousRuntimeStage = 0, previousRuntimeUptimeMs = 0, previousRuntimeLoops = 0;
    uint32_t previousRuntimeInputLines = 0, previousRuntimeOutputQueued = 0, previousRuntimeOutputBlocked = 0;
    const StateCache* stateCache = nullptr; ///< Borrowed for synchronous snapshot formatting only.
    uint64_t nowUs = 0;
    MonitorSnapshot monitorState;
    bool communicationKnown = false;
    MotorControlRS::ReadTarget communicationTarget;
    uint64_t communicationEarliestUs = 0, communicationLatestUs = 0;
    Rtu::Stats stats;
    uint64_t maxPollGapUs = 0;
    uint32_t captureFaults = 0, rxErrors = 0;
    uint64_t rxErrorAtUs = 0;
    uint32_t rxErrorBits = 0, rxErrorGapUs = 0;
    unsigned rxErrorFifoBytes = 0, rxErrorPendingBytes = 0;
    uint8_t rxErrorDiscardedByte = 0;
    bool rxErrorTransmitting = false;
    bool memoryValid = false;
    uint32_t internalFree = 0, internalMin = 0, internalLargest = 0;
    uint32_t psramFree = 0, psramMin = 0, psramLargest = 0, stackFreeBytes = 0;
};

/** The five reviewed address-0 FC06 frames of the multi-drive 01 bench test,
 * then the three unicast frames of `unconfirmed` (model read, baud 115200,
 * save), sent once to an explicit address with the reply kept unread. */
enum class BroadcastFrame : uint8_t { ACCEL_300, ACCEL_301, RELATIVE_START, STOP_NORMAL, STOP_FAST,
                                      UNREAD_PROBE, UNREAD_BAUD_115200, UNREAD_SAVE };
constexpr bool unreadFrame(BroadcastFrame frame) noexcept { return frame >= BroadcastFrame::UNREAD_PROBE; }
const char* broadcastName(BroadcastFrame) noexcept;

struct ProbeResult {
    bool captureRead = false; ///< Fixed timing read, never a model/presence observation.
    /** D8 experiment read of EXPERIMENT_FIRST/EXPERIMENT_WORDS: access evidence only.
     * words are published only for FRAME plus a successful checked parser. */
    bool experimentRead = false, wordsKnown = false;
    uint16_t words[EXPERIMENT_WORDS] = {};
    /** Documented FC03 exception example (MotorControlRS::ESS_RS::ExceptionRead
     * value), or 0. exceptionReply is published only for FRAME plus a successful
     * parseExceptionRead; a normal reply's register values are never kept. */
    uint8_t exceptionRead = 0;
    bool exceptionReplyKnown = false;
    MotorControlRS::ESS_RS::ExceptionReadReply exceptionReply;
    bool broadcast = false; ///< Transmit-only fixture frame; SENT is never a confirmation.
    BroadcastFrame broadcastFrame = BroadcastFrame::ACCEL_300;
    uint8_t broadcastAddress = 0; ///< 0 for a broadcast; the unicast address of an unread frame.
    uint32_t silenceUs = 0;
    Rtu::Result transport;
    bool codecChecked = false;
    MotorControlRS::Status codec;
    MotorControlRS::ESS_RS::FrameError frameError = MotorControlRS::ESS_RS::FrameError::NONE;
    uint16_t rawModel = 0; ///< Published only for FRAME plus a successful checked parser.
    const uint8_t* tx = nullptr; ///< Consumed during reportProbe only; nullptr requires zero length.
    std::size_t txLength = 0;
    const uint8_t* rx = nullptr;
    std::size_t rxLength = 0;
    bool timingValid = false;
    uint32_t txUncertaintyUs = 0, maxRxUncertaintyUs = 0;
    uint64_t txEndUs = 0, firstRxStartUs = 0;
    Rtu::Outcome outcome = Rtu::Outcome::TRANSPORT;
    bool executionUnknown = false;
    Rtu::Cancellation cancellation = Rtu::Cancellation::NONE;
    uint64_t observedEarliestUs = 0, observedLatestUs = 0, deliveredUs = 0;
};

/** Synchronous, non-consuming lookup replaces the complete view on success.
 * Raw frame pointers are borrowed only
 * until the result callback's caller finishes formatting this view. */
struct ResultView {
    const Tl57ProbeResult* tl57Probe = nullptr; ///< Borrowed during inspection, including pending records.
    const Tl57JogResult* tl57Jog = nullptr;
    const Tl57MoveResult* tl57Move = nullptr;
    const Tl57SettingsResult* tl57Settings = nullptr;
    const Tl57HomeResult* tl57Home = nullptr;
    const Tl57ActionResult* tl57Action = nullptr;
    const Tl57ReadResult* tl57Read = nullptr;
    const Lc57ProbeResult* lc57Probe = nullptr; ///< Borrowed during inspection, including pending records.
    const Lc57ReadResult* lc57Read = nullptr;
    const Lc57ActionResult* lc57Action = nullptr;
    const Lc57PositionResult* lc57Position = nullptr;
    const Lc57SettingsResult* lc57Settings = nullptr;
    const Lc57HomeResult* lc57Home = nullptr;
    const Lc57VelocityResult* lc57Velocity = nullptr;
    const ProfileCandidateResult* profileStage = nullptr;
    const TargetPairResult* targetPair = nullptr;
    const SimpleMotionView* simpleMotion = nullptr;
    HostTuple serialTuple;
    uint32_t serialGeneration = 0; ///< Zero means historical tuple unavailable.
    uint32_t commandId = 0, operationId = 0;
    uint8_t address = 0;
    bool pending = false, recovery = false, captureRead = false, experimentRead = false;
    uint8_t exceptionRead = 0; ///< ESS::ExceptionRead of a documented exception example; 0 otherwise.
    bool ordinaryStop = false, stopEscalation = false;
    uint32_t replacedOperationId = 0; ///< Delivered stop result replaced by this admission; zero means none.
    uint32_t stopRecoveryOperationId = 0;
    const Rtu::RecoveryResult* stopRecovery = nullptr; ///< Copied terminal recovery, borrowed during formatting.
    const Rtu::Completion* stopBeforeRecovery = nullptr; ///< Settled zero-byte attempt, if one existed.
    const MotorControlRS::ESS_RS::ReadContext* typedRead = nullptr; ///< Borrowed only during formatting.
    const MotorControlRS::ESS_RS::ActionContext* actionContext = nullptr;
    const MotorControlRS::ESS_RS::MoveContext* moveContext = nullptr; ///< Borrowed only during formatting.
    MoveRelation moveRelation;
    const MotorControlRS::ESS_RS::VelocityContext* velocityContext = nullptr;
    const MotorControlRS::ESS_RS::DriverContext* driverContext = nullptr;
    const MotorControlRS::ESS_RS::HomeContext* homeContext = nullptr;
    const GroupResult* group = nullptr; ///< Borrowed only during formatting.
    bool interruptedByStop = false;
    ProbeResult probe;
    Rtu::RecoveryResult recoveryResult;
};

/** Single task owner, bounded callbacks. emitLine receives one complete bounded
 * output block and must consume/copy it before returning. JSON is a single line;
 * human text may contain embedded newlines. The sink adds the final newline. It must not call
 * back into the console. Return false without copying any bytes for backpressure.
 * The console retains one complete blocked line. With that line pending,
 * valid cancel, monitor off and stop can dispatch; other complete commands and local
 * cancel replies are discarded and counted by inputDropped(). Terminal lines
 * remain retained and are never replaced by a discarded command reply.
 * snapshot only reads cached state and must not touch the
 * motor bus. startProbe admits exactly one built ESS model read; it must not call
 * reportProbe synchronously. startTypedRead prepares the public ESS operation
 * and reports its terminal context with reportRead; borrowed result contexts
 * remain valid for the synchronous result formatter only. Successful read/recover admission publishes a
 * unique nonzero operationId, distinct from command correlation, and exactly
 * one later terminal callback. recover affects the host only; resetStats clears
 * only local counters. The optional load callback changes/reads host fixture
 * settings only; a null request means query. It must copy the request before
 * returning and publish the applied settings in the snapshot. result, cancel
 * and release are optional; help excludes absent hooks. Each command requires
 * only its own callbacks. emitLine is required for output. Local help/version/
 * profile inventory/capabilities remain available without transport hooks.
 */
struct Host {
    void* context = nullptr;
    /** HW-15 post-enable wait the application applies, reported by `version`;
     * 0 when the host declares none (the reply shows null). */
    uint32_t enableWaitMs = 0;
    void (*beginInteractiveWork)(void*) = nullptr; ///< Recycle delivered successful human results before new work.
    bool (*emitLine)(void*, const char*, std::size_t) = nullptr;
    void (*snapshot)(void*, Snapshot&) = nullptr;
    Action (*startProbe)(void*, uint32_t commandId, uint8_t address, uint32_t& operationId) = nullptr;
    Action (*startTl57Probe)(void*, uint32_t commandId, uint8_t address, uint32_t& operationId) = nullptr;
    Action (*startTl57Jog)(void*, uint32_t, uint8_t, const Tl57JogCommand&, uint32_t&) = nullptr;
    Action (*startTl57Move)(void*, uint32_t, uint8_t, const Tl57MoveCommand&, uint32_t&) = nullptr;
    Action (*startTl57Settings)(void*, uint32_t, uint8_t, const Tl57SettingsCommand&, uint32_t&) = nullptr;
    /** Copy the open or last TL57 serial transition; false when there is none. */
    bool (*tl57SerialTransition)(void*, MotorControlRS::Lichuan_TL57_RS485::SerialTransition&) = nullptr;
    Action (*startTl57Home)(void*, uint32_t, uint8_t, const Tl57HomeCommand&, uint32_t&) = nullptr;
    Action (*startTl57Action)(void*, uint32_t, uint8_t, const MotorControlRS::ActionRequest&, uint32_t&) = nullptr;
    Action (*startTl57Read)(void*, uint32_t commandId, uint8_t address,
        MotorControlRS::Lichuan_TL57_RS485::ReadKind, uint32_t& operationId) = nullptr;
    Action (*startLc57Probe)(void*, uint32_t commandId, uint8_t address, uint32_t& operationId) = nullptr;
    Action (*startLc57Read)(void*, uint32_t commandId, uint8_t address,
        const MotorControlRS::Lichuan_LC57BK_RS485::ReadRequest&, uint32_t& operationId) = nullptr;
    Action (*startLc57Action)(void*, uint32_t commandId, uint8_t address,
        const Lc57ActionCommand&, uint32_t& operationId) = nullptr;
    Action (*startLc57Position)(void*, uint32_t commandId, uint8_t address,
        const Lc57PositionCommand&, uint32_t& operationId, MotorControlRS::Status& refusal) = nullptr;
    Action (*startLc57Velocity)(void*, uint32_t commandId, uint8_t address,
        const Lc57VelocityCommand&, uint32_t& operationId, MotorControlRS::Status& refusal) = nullptr;
    Action (*startLc57Settings)(void*, uint32_t commandId, uint8_t address,
        const Lc57SettingsCommand&, uint32_t& operationId, MotorControlRS::Status& refusal) = nullptr;
    Action (*startLc57Home)(void*, uint32_t commandId, uint8_t address,
        const Lc57HomeCommand&, uint32_t& operationId, MotorControlRS::Status& refusal) = nullptr;
    Action (*lc57Qualification)(void*, uint8_t address, const Lc57QualificationCommand*,
        MotorControlRS::Lichuan_LC57BK_RS485::ReadQualification&) = nullptr;
    /** Optional fixed CAPTURE_FIRST/CAPTURE_WORDS timing read. Same retained
     * lifetime as startProbe; reports captureRead=true, never refreshes model. */
    Action (*startCaptureRead)(void*, uint32_t commandId, uint8_t address, uint32_t& operationId) = nullptr;
    /** Optional D8 experiment read of EXPERIMENT_FIRST/EXPERIMENT_WORDS, the same
     * owner path as startCaptureRead; reports experimentRead=true. */
    Action (*startExperimentRead)(void*, uint32_t commandId, uint8_t address, uint32_t& operationId) = nullptr;
    /** Optional documented FC03 exception example (function manual p11), the same
     * owner path as startProbe; reports exceptionRead with the classified reply. */
    Action (*startExceptionRead)(void*, uint32_t commandId, uint8_t address,
                                 MotorControlRS::ESS_RS::ExceptionRead, uint32_t& operationId) = nullptr;
    Action (*startTypedRead)(void*, uint32_t commandId, uint8_t address,
                            MotorControlRS::ESS_RS::ReadKind, uint32_t& operationId) = nullptr;
    Action (*startAction)(void*, uint32_t commandId, uint8_t address,
                         const MotorControlRS::ActionRequest&, uint32_t& operationId) = nullptr;
    /** Explicit release after a retained failed stop, with named mechanical and
     * trigger-inhibition facts supplied by the console command. */
    Action (*startReleaseAfterStop)(void*, uint32_t commandId, uint32_t stopId,
                                   uint32_t& operationId) = nullptr;
    /** One finite move admission through the installed preparation API; no request pointer is retained. */
    Action (*startMove)(void*, uint32_t commandId, uint8_t address,
                       const MotorControlRS::MoveRequest&, uint32_t& operationId) = nullptr;
    /** Exact retained stored candidate only; same application operation as the
     * programmatic interrupt API. No new target/setup tokens or qualification. */
    Action (*startPositionInterrupt)(void*, uint32_t commandId, uint32_t originalOperationId,
                                    uint32_t& operationId) = nullptr;
    Action (*simpleMotion)(void*, uint32_t commandId, const SimpleMotionCommand*, SimpleMotionView&) = nullptr;
    Action (*startVelocity)(void*, uint32_t commandId, uint8_t address,
                           const MotorControlRS::VelocityRequest&, uint32_t& operationId) = nullptr;
    /** Typed drive settings; request is copied by the host before returning.
     * READ does not change settings; UPDATE validates the complete candidate. */
    Action (*startDriver)(void*, uint32_t commandId, uint8_t address,
                         MotorControlRS::ESS_RS::DriverKind,
                         const MotorControlRS::ESS_RS::DriverRequest&, uint32_t& operationId) = nullptr;
    /** Optional: the input-facts cause of the settings or profile-stage refusal
     * just returned, read synchronously after that call. False names nothing. */
    bool (*settingsRefusal)(void*, SettingsRefusal&) = nullptr;
    /** Finite homing through the public profile API; native words are copied. */
    Action (*startHome)(void*, uint32_t commandId, uint8_t address,
                       const MotorControlRS::ESS_RS::HomeRequest&, uint32_t& operationId) = nullptr;
    bool (*inspectPositionClearQualification)(void*, PositionClearQualification&, bool& valid) = nullptr;
    bool (*inspectHomeQualification)(void*, MotorControlRS::ESS_RS::HomePrerequisites&, bool& valid) = nullptr;
    /** Typed commissioning facts from the console; synchronous and never bus traffic.
     * Calls the same install/revoke operations as the application API. */
    QualificationReply (*qualification)(void*, const QualificationCommand&) = nullptr;
    /** Per-terminal facts and inspection through the public application API.
     * This callback is local and never submits a drive operation. */
    QualificationReply (*ioQualification)(void*, const IoQualificationCommand&, IoQualification&, bool& valid) = nullptr;
    /** Explicit host transport recovery; never a motor stop. BUSY, before any
     * traffic, while a serial velocity run may be moving (wired bench 18): the
     * run stays in charge of its own stop, with at most one bounded recovery
     * attempt for a stop that was never sent and no guarantee that the stop is
     * delivered. */
    Action (*recover)(void*, uint32_t commandId, uint32_t& operationId) = nullptr;
    /** Fixture-only bench route: one fixed address-0 frame (address 0), or one
     * unread unicast frame to address 1..247, then a silent window. Not a
     * production API; reported through reportProbe with broadcast=true. */
    Action (*broadcast)(void*, uint32_t commandId, BroadcastFrame, uint8_t address, uint32_t& operationId) = nullptr;
    void (*resetStats)(void*) = nullptr;
    Action (*load)(void*, const LoadSettings* requested, LoadSnapshot&) = nullptr;
    /** Local finite polling control; null queries, disabled cancels local continuation. */
    Action (*monitor)(void*, const MonitorSettings* requested, MonitorSnapshot&) = nullptr;
    /** Settled bus configuration; null request queries cached host state. No motor
     * command, retry or automatic recovery. Request is consumed during the call. */
    Action (*hostSerial)(void*, const HostRequest* requested, HostSnapshot&) = nullptr;
    /** Idle-only local target selection; preserves historical results and
     * invalidates dependent configuration/reference confidence. No motor I/O. */
    Action (*selectTarget)(void*, uint8_t address) = nullptr;
    /** Null queries declarations; a change requires idle ownership and advances
     * configuration context. The request is consumed synchronously. */
    Action (*wiring)(void*, const WiringRequest*, WiringSnapshot&) = nullptr;
    /** Optional bench fixture outputs/input; null request shows. Local GPIO
     * only, allowed during motion, never bus traffic. Request consumed in-call. */
    Action (*benchIo)(void*, const BenchIo::Request*, BenchIo::View&) = nullptr;
    Action (*communication)(void*, const CommunicationCommand*, CommunicationView&) = nullptr;
    Action (*persistence)(void*, const PersistenceCommand*, PersistenceView&) = nullptr;
    /** Communication and persistence facts (wired bench 17). Local statements
     * through the application API; never bus traffic. */
    QualificationReply (*communicationFacts)(void*, const CommunicationFactsCommand&, CommunicationFactsView&) = nullptr;
    QualificationReply (*persistenceFacts)(void*, const PersistenceFactsCommand&, PersistenceFactsView&) = nullptr;
    /** Custom node record (local) and restore inside a persistence snapshot's
     * lease; INSPECT copies. The view is copied during the call. */
    QualificationReply (*persistenceNode)(void*, const NodeCommand&, NodeView&) = nullptr;
    /** Application-owned finite scan; null inspects retained evidence. Request
     * and borrowed view are consumed during this synchronous call only. */
    Action (*discovery)(void*, const DiscoveryCommand*, DiscoveryView&) = nullptr;
    Action (*debug)(void*, const DebugMode* requested, DebugSnapshot&) = nullptr;
    Action (*motionProfile)(void*, MotionProfileCommand, MotionProfileView&) = nullptr;
    /// Home or velocity restore session, or the JOG setter; null request inspects. View is the current session.
    Action (*parameterWrite)(void*, const ParameterWriteRequest*, ParameterWriteView&) = nullptr;
    /** Velocity limits of the selected axis (wired bench 14): show, qualify one
     * cell, raise to the promoted table, reset. Local; never bus traffic. */
    Action (*velocityLimits)(void*, const VelocityLimitsCommand*, VelocityLimitsView&) = nullptr;
    /** Position limits of the selected axis (wired bench 16): show, install one
     * named case, return to the defaults. Local; never bus traffic. */
    Action (*positionLimits)(void*, const PositionLimitsCommand*, PositionLimitsView&) = nullptr;
    /** The position-limits case an admitted move was prepared with; "" for the
     * core defaults or an unknown operation. Used by move results. */
    const char* (*positionLimitsCase)(void*, uint32_t operationId) = nullptr;
    /** Control and tuning candidates (wired bench 15): show, check one field
     * through the ordinary admission without a frame, the deviation-threshold
     * D6 call, reset. Never bus traffic. */
    Action (*candidates)(void*, const CandidatesCommand&, CandidatesView&) = nullptr;
    /** Input-start route (wired bench 08): arm, trigger, inspect, disarm. The
     * view is the current session, unchanged by a refusal; reply names it. */
    Action (*inputStart)(void*, const InputStartCommand&, const InputStartView*& view, InputStartReply&) = nullptr;
    Action (*targetPair)(void*, uint32_t commandId, const TargetPairRequest&, uint32_t& operationId) = nullptr;
    Action (*stageProfile)(void*, uint32_t commandId, const ProfileCandidate&, uint32_t& operationId) = nullptr;
    /** Drive group. SHOW, STATUS, CLEAR and WIRING are synchronous host
     * declarations without bus traffic. SET, MOVE, STOP and READ_STATE admit one
     * group operation whose terminal is reported once with reportGroup. Each
     * member keeps its own reservation, child operation and evidence. */
    Action (*group)(void*, uint32_t commandId, const GroupCommand&, GroupReply&) = nullptr;
    bool (*result)(void*, uint32_t operationId, ResultView&) = nullptr; ///< Zero selects latest.
    Action (*cancel)(void*, uint32_t operationId) = nullptr; ///< Local only; zero selects latest.
    Action (*release)(void*, uint32_t operationId) = nullptr; ///< Explicit terminal retention release.
    /** Optional synchronous host configuration/target preview. The callback
     * validates application evidence and invokes the public Axis API. It never
     * transmits, retains request pointers or changes drive settings. */
    MotorControlRS::Status (*axis)(void*, const AxisCommand&, AxisView&) = nullptr;
};

/** Fixed-capacity ESS console; no allocation, clocks or platform I/O.
 * Feed at most the application's character budget each loop. CR, LF and CRLF
 * end a line. Reject overflow/control bytes as a whole line, never execute a
 * prefix. Optional @1..4294967295 prefix selects JSON and supplies a host
 * correlation id; plain commands use the configured presentation and
 * monotonically increasing local ids (wrapping to 1), skipping
 * outstanding correlations. Nine ordinary commands and four stops may be outstanding;
 * two stop slots reserve cross-address escalation. Two more slots hold a group
 * stop and its escalation. Protocol 3 still advertises capacity 10.
 * duplicate explicit IDs fail before callbacks. Operation result retention
 * belongs to the host and is released only by its explicit release hook.
 * Host callbacks and terminal reports share one task. Place this object in PSRAM if
 * desired for task-context buffers; it is never an ISR object.
 */
class Console {
public:
    explicit Console(const Host& host, Format defaultFormat = Format::HUMAN) noexcept
        : host_(host), defaultFormat_(defaultFormat), outputFormat_(defaultFormat), trafficFormat_(defaultFormat) {}
    /** Queue a bounded human startup hint through the ordinary output path. */
    bool welcome() noexcept;
    /** Best-effort diagnostic copy. Never reserves pending output or touches any
     * command correlation; false drops this display record only. */
    bool reportTraffic(const MotorControlRS::TrafficRecord&, DebugMode,
                     const MotorControlRS::TrafficRecord* request = nullptr) noexcept;
    /** Consume one character. Under output pressure local cancel, monitor off
     * and stop can dispatch. Other commands are counted and discarded. */
    void feed(char value) noexcept;
    bool serviceOutput() noexcept;
    bool outputPending() const noexcept { return outputPending_ || stopReplies_[0].pending; }
    uint64_t inputDropped() const noexcept { return inputDropped_; }
    /** True transfers the terminal line to the console/sink; false changes nothing.
     * A blocked sink retains exactly one line. Never retry a transferred result. */
    bool reportTl57Probe(uint32_t id, uint8_t address, uint32_t operationId, const Tl57ProbeResult& result,
                         const HostTuple* serial, uint32_t generation) noexcept;
    bool reportTl57Read(uint32_t id, uint8_t address, uint32_t operationId, const Tl57ReadResult& result,
                        const HostTuple* serial, uint32_t generation) noexcept;
    bool reportTl57Action(uint32_t id, uint8_t address, uint32_t operationId, const Tl57ActionResult& result,
                        const HostTuple* serial, uint32_t generation) noexcept;
    bool reportTl57Jog(uint32_t id, uint8_t address, uint32_t operationId, const Tl57JogResult& result,
                        const HostTuple* serial, uint32_t generation) noexcept;
    bool reportTl57Move(uint32_t id, uint8_t address, uint32_t operationId, const Tl57MoveResult& result,
                        const HostTuple* serial, uint32_t generation) noexcept;
    bool reportTl57Settings(uint32_t id, uint8_t address, uint32_t operationId, const Tl57SettingsResult& result,
                        const HostTuple* serial, uint32_t generation) noexcept;
    bool reportTl57Home(uint32_t id, uint8_t address, uint32_t operationId, const Tl57HomeResult& result,
                        const HostTuple* serial, uint32_t generation) noexcept;
    bool reportLc57Probe(uint32_t id, uint8_t address, uint32_t operationId, const Lc57ProbeResult& result,
                         const HostTuple* serial, uint32_t generation) noexcept;
    bool reportLc57Read(uint32_t id, uint8_t address, uint32_t operationId, const Lc57ReadResult& result,
                        const HostTuple* serial, uint32_t generation) noexcept;
    bool reportLc57Action(uint32_t id, uint8_t address, uint32_t operationId, const Lc57ActionResult& result,
                           const HostTuple* serial, uint32_t generation) noexcept;
    bool reportLc57Position(uint32_t id, uint8_t address, uint32_t operationId, const Lc57PositionResult&,
                            const HostTuple* serial, uint32_t generation) noexcept;
    bool reportLc57Home(uint32_t id, uint8_t address, uint32_t operationId, const Lc57HomeResult&,
                        const HostTuple*, uint32_t generation) noexcept;
    bool reportLc57Settings(uint32_t id, uint8_t address, uint32_t operationId, const Lc57SettingsResult&,
                            const HostTuple*, uint32_t generation) noexcept;
    bool reportLc57Velocity(uint32_t id, uint8_t address, uint32_t operationId, const Lc57VelocityResult&,
                            const HostTuple* serial, uint32_t generation) noexcept;
    bool reportProbe(uint32_t id, uint8_t address, uint32_t operationId, const ProbeResult& result,
                     const HostTuple* tuple = nullptr, uint32_t serialGeneration = 0) noexcept;
    bool reportRecovery(uint32_t id, uint32_t operationId, const Rtu::RecoveryResult& result,
                        const HostTuple* tuple = nullptr, uint32_t serialGeneration = 0) noexcept;
    /// Whether a retained command correlation selected human terminal output.
    bool humanResult(uint32_t operationId) const noexcept;
    /** Same transfer contract as reportProbe. Context is borrowed during this
     * call only; operation identity and terminal state are checked before use. */
    bool reportRead(uint32_t id, uint32_t operationId, const MotorControlRS::ESS_RS::ReadContext&,
                    const HostTuple* tuple = nullptr, uint32_t serialGeneration = 0) noexcept;
    bool reportAction(uint32_t id, uint32_t operationId, const MotorControlRS::ESS_RS::ActionContext&,
                      bool interruptedByStop = false, const HostTuple* tuple = nullptr, uint32_t serialGeneration = 0) noexcept;
    bool reportMove(uint32_t id, uint32_t operationId, const MotorControlRS::ESS_RS::MoveContext&,
                    bool interruptedByStop = false, const HostTuple* tuple = nullptr, uint32_t serialGeneration = 0,
                    const MoveRelation& = MoveRelation()) noexcept;
    bool reportSimpleMotion(uint32_t id, uint32_t operationId, const SimpleMotionView&) noexcept;
    bool reportVelocity(uint32_t id, uint32_t operationId, const MotorControlRS::ESS_RS::VelocityContext&,
                        bool interruptedByStop = false, const HostTuple* tuple = nullptr, uint32_t serialGeneration = 0) noexcept;
    bool reportDriver(uint32_t id, uint32_t operationId, const MotorControlRS::ESS_RS::DriverContext&,
                      const HostTuple* tuple = nullptr, uint32_t serialGeneration = 0) noexcept;
    bool reportHome(uint32_t id, uint32_t operationId, const MotorControlRS::ESS_RS::HomeContext&,
                    bool interruptedByStop = false, const HostTuple* tuple = nullptr, uint32_t serialGeneration = 0) noexcept;
    bool reportGroup(uint32_t id, uint32_t operationId, const GroupResult&,
                     const HostTuple* tuple = nullptr, uint32_t serialGeneration = 0) noexcept;
    bool reportTargetPair(uint32_t id, uint32_t operationId, const TargetPairResult&,
                          const HostTuple* tuple = nullptr, uint32_t serialGeneration = 0) noexcept;
    bool reportProfileStage(uint32_t id, uint32_t operationId, const ProfileCandidateResult&,
                            const HostTuple* tuple = nullptr, uint32_t serialGeneration = 0) noexcept;

private:
    bool formatSimpleMotion(uint32_t id, const SimpleMotionView&, bool inspection) noexcept;
    void setReportSerial(const HostTuple*, uint32_t generation) noexcept;
    bool appendReportSerial(std::size_t& used) noexcept;
    void dispatch(std::size_t tokenLimit) noexcept;
    void beginWork() noexcept;
    void error(uint32_t id, const char* command, const char* reason, const char* profile = "ess_rs") noexcept;
    void action(uint32_t id, const char* command, Action result, uint8_t address = 0, uint32_t operationId = 0,
                bool ordinaryStop = false, uint32_t replacedOperationId = 0, bool stopEscalation = false,
                const char* profile = "ess_rs") noexcept;
    void retainStopReply(uint32_t id, const char* command, Action result, uint8_t address, uint32_t operationId,
                         bool ordinaryStop = false, uint32_t replacedOperationId = 0, bool stopEscalation = false,
                         const char* profile = "ess_rs") noexcept;
    void parameterRead(uint32_t id, MotorControlRS::ESS_RS::ReadKind, const char* address) noexcept;
    void parameterWrite(uint32_t id, const char* command, const ParameterWriteRequest* request) noexcept;
    void velocityLimitsReply(uint32_t id, const VelocityLimitsCommand& request) noexcept;
    void positionLimitsReply(uint32_t id, const PositionLimitsCommand& request) noexcept;
    void candidatesReply(uint32_t id, const CandidatesCommand& request) noexcept;
    void inputStart(uint32_t id, const char* command, const InputStartCommand& request) noexcept;
    void qualificationRoute(uint32_t id, QualificationRoute, const char* const* tokens, std::size_t count) noexcept;
    void ioQualificationRoute(uint32_t id, const char* const* tokens, std::size_t count) noexcept;
    void communicationFactsRoute(uint32_t id, const char* const* tokens, std::size_t count) noexcept;
    void persistenceFactsRoute(uint32_t id, const char* const* tokens, std::size_t count) noexcept;
    void nodeRoute(uint32_t id, const char* const* tokens, std::size_t count) noexcept;
    uint8_t selectedAddress() const noexcept;
    // Reads the optional trailing address at args[next], else the selected
    // one. Replies invalid_address and returns false unless it is 1..247.
    bool trailingAddress(uint32_t id, const char* command, const char* profile, char** args,
                         std::size_t count, std::size_t next, uint32_t& address) noexcept;
    // Console::dispatch command routes: the line's tokens and the index of its command token.
    void discoverRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    using StartProbe = Action (*)(void*, uint32_t, uint8_t, uint32_t&);
    void familyProbeRoute(uint32_t id, char** args, std::size_t count, const char* command,
                          const char* profile, StartProbe start) noexcept;
    template<class Result, class Format>
    bool reportFamilyResult(uint32_t id, uint8_t address, uint32_t operationId, const Result& result,
                           const HostTuple* serial, uint32_t generation, Format format) noexcept;
    template<class Formatter>
    bool reportSlot(uint32_t id, uint32_t operationId, Formatter format) noexcept;
    template<class Result>
    bool formatFamilyProbe(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId, const Result& result,
                         bool inspection, bool pending, const char* profile, const char* command, const char* type,
                         const char* field, bool known, uint16_t value, unsigned frameError, uint32_t stopId) noexcept;
    // Common family report head through "pending", and the pending/serial tail that emits it.
    bool familyHead(std::size_t& used, uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                    bool inspection, bool pending, const char* profile, const char* command, const char* type) noexcept;
    bool familyTail(std::size_t& used, uint32_t operationId, bool inspection, bool pending = false) noexcept;
    void tl57Route(uint32_t id, char** args, std::size_t count) noexcept;
    void tl57ActionRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void tl57JogRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void tl57MoveRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void tl57PathRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void tl57HomeRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void tl57SettingsStart(uint32_t id, const char* name, const Tl57SettingsCommand&, char** args,
                           std::size_t count, std::size_t next) noexcept;
    void tl57LimitsRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void tl57IoRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void tl57DirectionRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void tl57SerialRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void tl57PersistenceRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void lc57Route(uint32_t id, char** args, std::size_t count) noexcept;
    void lc57ReadRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void lc57ActionRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void lc57PositionRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void lc57HomeRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void lc57SettingsRoute(uint32_t id, char** args, std::size_t count, bool native = false) noexcept;
    void lc57VelocityRoute(uint32_t id, char** args, std::size_t count) noexcept;
    void lc57QualificationRoute(uint32_t id, char** args, std::size_t count) noexcept;
    bool formatTl57Probe(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                         const Tl57ProbeResult&, bool inspection, bool pending) noexcept;
    bool formatTl57Read(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                        const Tl57ReadResult&, bool inspection, bool pending) noexcept;
    bool formatTl57Action(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                        const Tl57ActionResult&, bool inspection, bool pending) noexcept;
    bool formatTl57Jog(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                        const Tl57JogResult&, bool inspection, bool pending) noexcept;
    bool formatTl57Move(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                        const Tl57MoveResult&, bool inspection, bool pending) noexcept;
    bool formatTl57Settings(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                        const Tl57SettingsResult&, bool inspection, bool pending) noexcept;
    bool formatTl57Home(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                        const Tl57HomeResult&, bool inspection, bool pending) noexcept;
    bool formatLc57Probe(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                         const Lc57ProbeResult&, bool inspection, bool pending) noexcept;
    bool formatLc57Read(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                        const Lc57ReadResult&, bool inspection, bool pending) noexcept;
    bool formatLc57Action(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                          const Lc57ActionResult&, bool inspection, bool pending) noexcept;
    bool formatLc57Home(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                        const Lc57HomeResult&, bool inspection, bool pending) noexcept;
    bool formatLc57Settings(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                            const Lc57SettingsResult&, bool inspection, bool pending) noexcept;
    bool formatLc57Position(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                          const Lc57PositionResult&, bool inspection, bool pending) noexcept;
    bool formatLc57Velocity(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                          const Lc57VelocityResult&, bool inspection, bool pending) noexcept;
    void profileListRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void debugRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void positionClearFactsRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void hostRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void persistenceRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void communicationRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void candidatesRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void broadcastRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void unconfirmedRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void useaddrRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void wiringRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void benchRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void axisRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void genericRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void helpRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void capsRoute(uint32_t id, const Snapshot& snapshot) noexcept;
    void resultRoute(uint32_t id, const ResultView& view) noexcept;
    void snapshotRoute(uint32_t id, char** tokens, std::size_t first, const Snapshot& data) noexcept;
    void motionProfileRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void velocityJogRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void velocityLimitsRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void restoreRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void parameterReadRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void homeRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void nativeRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void velocityRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void simpleMotionRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void positionLimitsRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void positionRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void moveRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void releaseAfterStopRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void actionRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void motionQualificationRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void persistenceSubcommandRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void communicationQualificationRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void driverExperimentRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void armRoute(uint32_t id, char** tokens, std::size_t first, std::size_t count) noexcept;
    void qualificationReply(uint32_t id, const char* command, const char* result, const char* label, const char* value, bool ok = false,
                            int8_t terminal = -1) noexcept;
    void emit(uint32_t terminalOperation = 0, bool humanText = false) noexcept;
    bool outstanding(uint32_t id) const noexcept;
    std::size_t availableSlot(bool stop = false, bool groupStop = false, bool lcStop = false, bool tlStop = false) const noexcept;
    bool track(uint32_t id, uint32_t operationId, bool stop = false, bool groupStop = false, bool lcStop = false, bool tlStop = false) noexcept;
    // Ends a route that admits one tracked operation: BUSY without a free
    // ordinary slot, else start(operationId) makes the host call. A reason
    // the start call leaves in *refused replaces the action reply.
    template<class Start>
    void startTracked(uint32_t id, const char* command, uint8_t address, Start start,
                      const char* profile = "ess_rs", const char* const* refused = nullptr) noexcept {
        const bool available = availableSlot() != OUTSTANDING_SLOTS;
        uint32_t operationId = 0;
        if (available) beginWork();
        const Action result = available ? start(operationId) : Action::BUSY;
        if (refused && *refused) { error(id, command, *refused, profile); return; }
        if (result == Action::OK) track(id, operationId);
        action(id, command, result, address, result == Action::OK ? operationId : 0, false, 0, false, profile);
    }
    void group(uint32_t id, const char* const* tokens, std::size_t count) noexcept;
    bool formatGroup(uint32_t id, uint32_t commandId, uint32_t operationId, const GroupResult&, bool inspection) noexcept;
    bool formatGroupView(uint32_t id, const char* command, Action result, const GroupView*) noexcept;
    bool formatGroupStartSpeed(uint32_t id, const char* command, Action result, uint8_t address,
                               const GroupReply&) noexcept;
    void targetPairRoute(uint32_t id, const char* const* args, std::size_t count) noexcept;
    bool formatTargetPair(uint32_t id, uint32_t commandId, const TargetPairResult&, bool inspection) noexcept;
    bool formatProfileStage(uint32_t id, uint32_t commandId, const ProfileCandidateResult&, bool inspection) noexcept;
    void untrack(uint32_t operationId) noexcept;
    bool formatBroadcast(uint32_t id, uint32_t commandId, uint32_t operationId,
                         const ProbeResult& result, bool inspection) noexcept;
    bool formatProbe(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                     const ProbeResult&, bool inspection) noexcept;
    bool formatRecovery(uint32_t id, uint32_t commandId, uint32_t operationId,
                        const Rtu::RecoveryResult&, bool inspection) noexcept;
    bool formatRead(uint32_t id, uint32_t commandId, uint32_t operationId,
                    const MotorControlRS::ESS_RS::ReadContext&, bool inspection) noexcept;
    bool formatAction(uint32_t id, uint32_t commandId, uint32_t operationId,
                      const MotorControlRS::ESS_RS::ActionContext&, bool inspection, bool interruptedByStop,
                      const ResultView* = nullptr) noexcept;
    bool formatMove(uint32_t id, uint32_t commandId, uint32_t operationId,
                    const MotorControlRS::ESS_RS::MoveContext&, bool inspection, bool interruptedByStop,
                    const MoveRelation& = MoveRelation()) noexcept;
    bool formatPositionInterrupt(uint32_t id, uint32_t commandId, uint32_t operationId,
                    const MotorControlRS::ESS_RS::MoveContext&, bool inspection, bool interruptedByStop,
                    const MoveRelation&) noexcept;
    bool formatVelocity(uint32_t id, uint32_t commandId, uint32_t operationId,
                        const MotorControlRS::ESS_RS::VelocityContext&, bool inspection, bool interruptedByStop,
                        const ResultView* view) noexcept;
    bool formatDriver(uint32_t id, uint32_t commandId, uint32_t operationId,
                      const MotorControlRS::ESS_RS::DriverContext&, bool inspection) noexcept;
    bool formatHome(uint32_t id, uint32_t commandId, uint32_t operationId,
                    const MotorControlRS::ESS_RS::HomeContext&, bool inspection, bool interruptedByStop) noexcept;

    Host host_;
    Format defaultFormat_, outputFormat_, trafficFormat_;
    const char* syntax_ = nullptr; ///< Current dispatch hint, never retained by a motor operation.
    const char* helpCommand_ = nullptr;
    HostTuple reportingTuple_;
    uint32_t reportingGeneration_ = 0;
    char line_[LC57_LINE_CAPACITY] = {};
    char output_[OUTPUT_CAPACITY] = {};
    char pendingOutput_[OUTPUT_CAPACITY] = {};
    // Checked decoder outputs stay in caller-owned task storage, never on a
    // service stack. Only the selected kind is used during a bounded format.
    MotorControlRS::ESS_RS::IdentityObservation identityView_;
    MotorControlRS::ESS_RS::ConfigObservation configView_;
    MotorControlRS::ESS_RS::StateObservation stateView_;
    MotorControlRS::ESS_RS::VelocityParametersObservation velocityParametersView_;
    MotorControlRS::ESS_RS::HomingParametersObservation homingParametersView_;
    MotorControlRS::ESS_RS::DriverObservation driverView_;
    GroupCommand groupRequest_; ///< Parsed group request, kept off the task stack.
    AxisView groupAxisView_; ///< Formatting scratch for each member's host configuration.
    GroupReply groupReply_;
    std::size_t length_ = 0;
    uint32_t nextId_ = 1;
    struct Outstanding { uint32_t commandId = 0, operationId = 0; bool transferred = false; Format format = Format::HUMAN; } outstanding_[OUTSTANDING_SLOTS];
    uint32_t pendingTerminalOperation_ = 0;
    // Retain stop admissions under output pressure without another line buffer.
    struct StopReply {
        const char* profile = "ess_rs";
        bool pending = false;
        const char* command = "stop"; ///< stop or group-stop; static text.
        uint32_t id = 0, operationId = 0;
        uint32_t replacedOperationId = 0;
        bool ordinaryStop = false, stopEscalation = false;
        uint8_t address = 0;
        Action result = Action::FAILED;
        Format format = Format::HUMAN;
    } stopReplies_[STOP_REPLY_STORAGE];
    uint64_t inputDropped_ = 0;
    bool outputPending_ = false;
    bool overflow_ = false;
    bool invalid_ = false;
    bool afterCr_ = false;
};

}} // namespace MotorControlRSExample::Probe
