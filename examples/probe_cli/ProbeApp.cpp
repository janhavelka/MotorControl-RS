// SPDX-License-Identifier: MIT
#include "ProbePlatform.h"
#include "ProbeApp.h"
#include "RuntimeWitness.h"
#include "OwnerWatchdog.h"
#include <MotorControlRS/profiles/ess_rs/Discovery.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Discovery.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_attr.h>
#include <new>
#include <cstring>
#include <algorithm>
#include <cmath>
#include "ProbeConsole.h"
#include "DebugSession.h"
#include "StateCache.h"
#include "IoStatusRecord.h"
#include "ParameterWrite.h"
#include <MotorControlRS/profiles/ess_rs/Actions.h>
#include <MotorControlRS/profiles/ess_rs/Position.h>
#include <MotorControlRS/profiles/ess_rs/Velocity.h>
#include <MotorControlRS/profiles/ess_rs/DriverSettings.h>
#include <MotorControlRS/profiles/ess_rs/Segments.h>
#include <MotorControlRS/profiles/ess_rs/ControlSettings.h>
#include <MotorControlRS/profiles/ess_rs/Tuning.h>
#include <MotorControlRS/profiles/ess_rs/Registers.h>
#include <MotorControlRS/profiles/ess_rs/Homing.h>
#include "../common/EssRtuValidator.h"
#include "../common/Lc57RtuValidator.h"
#include "../common/Tl57RtuValidator.h"
#include "../common/Esp32S3Uart.h"
#if MOTORCONTROLRS_LOAD_FIXTURE
#include "Esp32Load.h"
#endif
using namespace MotorControlRSExample;
namespace ESS = MotorControlRS::ESS_RS;
namespace TL57 = MotorControlRS::Lichuan_TL57_RS485;
namespace LC57 = MotorControlRS::Lichuan_LC57BK_RS485;
using MotorControlRS::ReadState;
using MotorControlRS::ReadEventKind;
namespace {
constexpr uint32_t BAUD = 115200;
constexpr uint32_t REQUEST_US = 500000, RECOVER_US = 500000, RECOVERY_BUDGET_US = 2000000;
constexpr uint32_t NORMAL_STOP_US = 2000000 + 2 * REQUEST_US, NORMAL_STOP_POLL_US = 50000;
// Move and home completion polls until RUNNING is reported.
constexpr uint32_t ACTION_POLL_US = 20000;
// Move and home completion polls once RUNNING was reported. 64 of them cover the
// largest ApplicationOptions::moveTimeoutMs; polls spent before RUNNING reduce this.
constexpr uint32_t RUNNING_POLL_US = 500000;
// Nominal application ceiling shared with position policy, not a vendor range or
// measured homing speed. Exact native-word qualification remains required.
constexpr uint32_t HOME_MAX_COMMAND_RATE = 50000;
static_assert(static_cast<uint64_t>(ESS::ACTION_MAX_POLLS) * RUNNING_POLL_US >= 30000000, "polls must cover the largest move timeout");
// Deadline of one settings update (driver, segment, control or tuning), its first read included.
constexpr uint32_t SETTINGS_UPDATE_US = 3000000;
// Motion status (0x0007) bits, as ESS::MotionStatusBit.
constexpr uint16_t motionBit(ESS::MotionStatusBit bit) { return static_cast<uint16_t>(bit); }
// A home refuses running, alarm, released and either soft-limit flag. Past its
// first steps a moving home allows RUNNING (HOME_SEARCH_REFUSED_BITS).
constexpr uint16_t HOME_REFUSED_BITS = motionBit(ESS::MotionStatusBit::RUNNING) |
    motionBit(ESS::MotionStatusBit::ALARM) | motionBit(ESS::MotionStatusBit::RELEASED) |
    motionBit(ESS::MotionStatusBit::POSITIVE_SOFT_LIMIT) | motionBit(ESS::MotionStatusBit::NEGATIVE_SOFT_LIMIT);
constexpr uint16_t HOME_SEARCH_REFUSED_BITS = HOME_REFUSED_BITS & ~motionBit(ESS::MotionStatusBit::RUNNING);
// A settings update needs a stationary drive, as the core's driver settings rule:
// no running, alarm or soft-limit flag and no undocumented bit 7-15. In
// position, homed and released are allowed.
constexpr uint16_t STATIONARY_REFUSED_BITS = motionBit(ESS::MotionStatusBit::RUNNING) |
    motionBit(ESS::MotionStatusBit::ALARM) | motionBit(ESS::MotionStatusBit::POSITIVE_SOFT_LIMIT) |
    motionBit(ESS::MotionStatusBit::NEGATIVE_SOFT_LIMIT) | 0xFF80;
static_assert(HOME_REFUSED_BITS == 0x7C && HOME_SEARCH_REFUSED_BITS == 0x78 && STATIONARY_REFUSED_BITS == 0xFFEC,
    "motion status masks");
// DriverObservation::raw indexes of the IO group (DriverSettings.h order) and
// the matching DriverField bits. Terminal i adds i to the function index and
// shifts the function field by i.
constexpr uint8_t RAW_INPUT_POLARITY = 7;
constexpr uint8_t RAW_INPUT_FUNCTION = 8;
constexpr uint8_t RAW_OUTPUT_POLARITY = 12;
constexpr uint8_t RAW_CUSTOM_OUTPUT = 15;
constexpr uint32_t INPUT_FUNCTION_FIELD = static_cast<uint32_t>(ESS::DriverField::INPUT_X0);
constexpr uint32_t OUTPUT_FUNCTION_FIELD = static_cast<uint32_t>(ESS::DriverField::OUTPUT_Y0);
// Every stop deadline is fixed at admission and never renewed. This allowance
// lets an in-flight transaction settle and one bounded recovery finish while a
// never-transmitted stop still has its own request budget.
constexpr uint32_t STOP_RECOVERY_US = REQUEST_US + RECOVERY_BUDGET_US;
static_assert(Probe::VELOCITY_STOP_RECOVERY_MS * 1000ULL == STOP_RECOVERY_US &&
    Probe::VELOCITY_NORMAL_STOP_BUDGET_MS * 1000ULL == NORMAL_STOP_US + STOP_RECOVERY_US,
    "velocity stop budgets carry the ordinary stops' recovery allowance");
// Bench, 3 November 2026: firmware 0x0029 echoed and ignored starts sent up to
// 0.6 s after an enable frame, with no status bit showing readiness. Not documented.
// The wait is ApplicationOptions::enableWaitMs (default 1 s); App::enableWaitUs() is its one reader.
constexpr std::size_t ENABLE_WAIT_SLOTS = 248; // Unicast 1..247; slot 0 is unused.
constexpr std::size_t REQUEST_CAPACITY = 8, ORDINARY_PENDING = 4, STOP_RECORDS = 2, OUTPUT_LINES = 8;
constexpr std::size_t LC57_PRODUCER = 1, TL57_PRODUCER = 2;
constexpr std::size_t PROFILE_PRODUCERS = 3, TL57_RECORDS = 2;
constexpr std::size_t BUS_TX_BYTES = 32, BUS_RX_BYTES = 72;
// A normal 69-byte reply to the 0x0020/32 exception example must be received
// and classified, not refused at admission or ended as an overflow.
static_assert(BUS_RX_BYTES >= ESS::EXCEPTION_READ_MAX_REPLY_LEN &&
              MotorControlRS::TRAFFIC_MAX_BYTES >= ESS::EXCEPTION_READ_MAX_REPLY_LEN, "exception example reply storage");
static_assert(BUS_RX_BYTES >= TL57::READ_MAX_REPLY_BYTES &&
              MotorControlRS::TRAFFIC_MAX_BYTES >= TL57::READ_MAX_REPLY_BYTES, "TL57 Stage 03 reply storage");
static_assert(BUS_TX_BYTES >= LC57::MAX_REQUEST_LEN && BUS_TX_BYTES >= LC57::SETTINGS_REQUEST_BYTES,
              "LC57BK seven-word requests must fit the shared owner");
static_assert(BUS_RX_BYTES >= LC57::MAX_RESPONSE_LEN && MotorControlRS::TRAFFIC_MAX_BYTES >= LC57::MAX_RESPONSE_LEN,
              "LC57BK checked read windows must fit the runner and copied observation");
constexpr std::size_t STOP_ESCALATIONS = 2;
constexpr uint8_t PARAMETER_SNAPSHOTS = 8; // Per kind: the first read of the binding, then seven recent reads.
// Drive-group pools, sized from Probe::GROUP_CAPACITY. One move record per
// member, beside the ordinary results, so every member holds its move while
// ordinary reads keep their eight. One stop and one escalation per member, beside
// the four records of explicit `stop`. The owner's result and urgent quotas
// cover every pool, so no pool can starve another. The ordinary queue stays
// ORDINARY_PENDING deep: member polls are admitted oldest-eligible first, so the
// queue delays a member's poll by a few transactions and never starves it.
constexpr std::size_t GROUP_MOVE_RECORDS = Probe::GROUP_CAPACITY;
constexpr std::size_t GROUP_STOP_RECORDS = 2 * Probe::GROUP_CAPACITY;
constexpr std::size_t URGENT_RECORDS = STOP_RECORDS + STOP_ESCALATIONS + GROUP_STOP_RECORDS;
constexpr std::size_t STOP_ESCALATION_FIRST = REQUEST_CAPACITY + 1 + STOP_RECORDS;
constexpr std::size_t GROUP_STOP_FIRST = STOP_ESCALATION_FIRST + STOP_ESCALATIONS;
constexpr std::size_t GROUP_MOVE_FIRST = GROUP_STOP_FIRST + GROUP_STOP_RECORDS;
constexpr std::size_t RECORD_COUNT = GROUP_MOVE_FIRST + GROUP_MOVE_RECORDS;
constexpr std::size_t LC57_RECORDS = 2;
constexpr std::size_t OWNER_URGENT_RECORDS = URGENT_RECORDS + Probe::LC57_STOP_OPERATIONS + Probe::TL57_STOP_OPERATIONS;
constexpr std::size_t RESULT_SLOTS = REQUEST_CAPACITY + GROUP_MOVE_RECORDS + OWNER_URGENT_RECORDS + LC57_RECORDS + TL57_RECORDS;
DRAM_ATTR Esp32S3Uart uart; // Internal driver/ISR state; App storage is PSRAM.
#if MOTORCONTROLRS_LOAD_FIXTURE
DRAM_ATTR Esp32Load loadFixture;
bool fixtureReady = false;
uint64_t nextServiceUs = 0;
#endif
bool platformReady = false;
// Declared board topology plus the runner's physical-TX/DE/RX interval checks
// excludes local transmit echo. This is a wiring contract, not an independently
// measured electrical timing qualification. Alternate topologies may retain
// UNKNOWN FC06 execution and still use read-only action/move observations.
bool writeResponseConfirmed = false;
uint64_t nowUs() { return static_cast<uint64_t>(esp_timer_get_time()); }
Rtu::Storage storage(uint8_t* tx, uint8_t* rx, Rtu::Trace* trace) {
    Rtu::Storage s; s.tx = tx; s.txCapacity = BUS_TX_BYTES; s.rx = rx; s.rxCapacity = BUS_RX_BYTES;
    s.trace = trace; s.traceCapacity = 128; return s;
}
Rtu::Timing timing() {
    HostTiming t; hostTiming(HostTuple(), t);
    return t.runner;
}
Rtu::BusStorage busStorage(Rtu::PendingSlot* p, Rtu::ResultSlot* r, Rtu::ProducerSlot* producers) {
    Rtu::BusStorage s; s.pending = p; s.pendingCapacity = ORDINARY_PENDING + OWNER_URGENT_RECORDS;
    s.results = r; s.resultCapacity = RESULT_SLOTS; s.producers = producers; s.producerCapacity = PROFILE_PRODUCERS;
    s.urgentPendingCapacity = s.urgentResultCapacity = OWNER_URGENT_RECORDS; return s;
}
struct App;
Probe::Host host(App*);
void recycleInteractiveResults(void* context);
MotorControlRS::ActiveSerialTuple communicationTuple(const HostTuple&);
uint32_t lc57Generation(const App&, uint8_t address);
uint32_t tl57Generation(const App&, uint8_t address);
struct App {
    ApplicationOptions options;
    uint64_t observationAgeUs() const { return static_cast<uint64_t>(options.observationMaxAgeMs) * 1000; }
    /// HW-15 post-enable wait; every enable and alarm-clear slot takes its length here.
    uint64_t enableWaitUs() const { return static_cast<uint64_t>(options.enableWaitMs) * 1000; }
    uint8_t tx[BUS_TX_BYTES] = {}, rx[BUS_RX_BYTES] = {}, viewTx[8] = {};
    Rtu::Trace trace[128];
    Rtu::PendingSlot pending[ORDINARY_PENDING + OWNER_URGENT_RECORDS];
    Rtu::ResultSlot results[RESULT_SLOTS];
    Rtu::ProducerSlot producers[PROFILE_PRODUCERS];
    Probe::HostSnapshot serial;
    ESS::CommunicationContext commissioning, commissioningPrepared;
    ESS::CommunicationPrerequisites commissioningPrerequisites; // Facts of the consumed statement (wired bench 17); cleared at finish.
    Rtu::RequestId commissioningRequest;
    uint64_t commissioningLease = 0;
    uint32_t commissioningConfirmedGeneration = 0, commissioningRequestBinding = 0;
    bool commissioningInvalidated = false, commissioningResponseQualified = false;
    ESS::PersistenceContext persistence, persistencePrepared;
    Probe::DiscoveryScan discovery;
    MotorControlRS::ESS_RS::PreparedProbe discoveryPrepared;
    LC57::PreparedProbe discoveryLc57Prepared;
    TL57::PreparedProbe discoveryTl57Prepared;
    uint32_t discoveryProbeSerialGeneration = 0;
    ESS::ReadContext discoveryIdentity;
    Rtu::RequestId discoveryRequest;
    bool discoveryIdentityPending = false, discoveryOriginalKnown = false;
    ESS::PersistencePrerequisites persistencePrerequisites, persistenceBaseline;
    ESS::PersistenceVerification persistenceVerification;
    ESS::ReadContext persistenceReads[4]; // Identity, configuration, state, optional JOG.
    struct SaveWitness {
        Probe::PersistenceWitness view;
        uint64_t lease = 0, lastUs = 0;
        uint32_t generation = 0;
        uint16_t speed = 0;
        bool writing = false;
    } witness;
    uint64_t persistenceBootId = 0, persistenceDispatchDeadline = 0;
    uint32_t usedPowerSource = 0; // At most one earlier SAVE in this boot.
    Rtu::RequestId persistenceRequest, persistenceReadRequest;
    MotorControlRS::ReadTarget persistenceReadTarget;
    uint64_t persistenceReadDeadline = 0, persistenceCaptureStartUs = 0;
    uint32_t persistenceReadOperation = 0, persistenceSnapshotSerialGeneration = 0,
        persistenceSnapshotBinding = 0, persistenceConfirmedGeneration = 0;
    uint8_t persistenceReadIndex = 0, persistenceInvocations = 0, persistenceVerificationAttempts = 0;
    bool persistenceCapture = false, persistenceAfter = false, persistenceBaselineKnown = false,
        persistenceSnapshotFailed = false, persistenceInvalidated = false,
        persistenceParentSession = false, persistenceFinished = false;
    // Wired bench 17: stated facts (each consumed by one begin) and the custom
    // node record and restore (PersistenceApp.h).
    Probe::CommunicationFacts communicationFacts;
    Probe::PersistenceFacts persistenceFacts;
    struct NodeSession {
        Probe::NodeView view;
        Rtu::RequestId request;
        uint8_t phase = 0; ///< 0 none, 1 FC06 write, 2 FC03 readback.
        uint64_t deadlineUs = 0;
        uint8_t tx[32] = {};
    } node;
    Rtu::Runner runner;
    Rtu::BusOwner owner;
    Probe::Console console;
    // One context selection; reservations, consumers and evidence remain independent.
    enum class OperationKind : uint8_t { EMPTY, TRANSACTION, TYPED_READ, ACTION, MOVE, VELOCITY, DRIVER, HOME };
    struct OperationHeader {
        uint32_t operationId = 0, commandId = 0;
        HostTuple serialTuple;
        uint32_t serialGeneration = 0, configurationGeneration = 0;
        uint32_t targetId = 0, bindingGeneration = 0, coordinateGeneration = 0;
        MotorControlRS::DriveProfile profile = MotorControlRS::DriveProfile::ESS_RS;
        uint8_t address = 0;
        bool delivered = false, axisReserved = false;
        Rtu::RequestId requestId;
        uint64_t deliveredUs = 0, deadlineUs = 0;
        void bind(const MotorControlRS::ReadTarget& target, uint32_t configuration, uint32_t coordinate) {
            address = target.address; targetId = target.id; bindingGeneration = target.generation;
            configurationGeneration = configuration; coordinateGeneration = coordinate;
        }
    };
    struct Tl57Record : OperationHeader {
        TL57::PreparedProbe prepared;
        Probe::Tl57ProbeResult result;
        Probe::Tl57ReadResult read;
        Probe::Tl57ActionResult action;
        Probe::Tl57JogResult* jog = nullptr;
        Probe::Tl57MoveResult* move = nullptr;
        Probe::Tl57SettingsResult* settings = nullptr;
        Probe::Tl57HomeResult* home = nullptr;
        TL57::PreparedMove wire;
        bool settled = false, programmatic = false, cancelRequested = false, interactive = false;
    } tl57[TL57_RECORDS + Probe::TL57_STOP_OPERATIONS];
    Probe::Tl57JogResult tl57Jogs[TL57_RECORDS];
    Probe::Tl57MoveResult tl57Moves[TL57_RECORDS];
    Probe::Tl57SettingsResult tl57Settings[TL57_RECORDS];
    Probe::Tl57HomeResult tl57Homes[TL57_RECORDS];
    TL57::StateObservation tl57LastState;
    TL57::ConfigurationObservation tl57LastConfiguration; ///< Last checked configuration read: the console save backup.
    TL57::SerialTransition tl57Serial; ///< One serial transition at a time.
    uint32_t tl57SerialChangeId = 0;   ///< The serial change that may begin it.
    Probe::Tl57SerialPlan tl57SerialPlan;
    uint32_t tl57Generations[248] = {};
    struct Lc57Record : OperationHeader {
        LC57::PreparedProbe prepared;
        Probe::Lc57ProbeResult result;
        Probe::Lc57ReadResult read;
        Probe::Lc57ActionResult action;
        Probe::Lc57PositionResult* position = nullptr; ///< Only ordinary slots can borrow a position context.
        Probe::Lc57VelocityResult* velocity = nullptr; ///< Only ordinary slots can borrow a jog context.
        Probe::Lc57SettingsResult* settings = nullptr;
        Probe::Lc57HomeResult* home = nullptr;
        bool typed = false, actionOperation = false;
        bool settled = false, programmatic = false, cancelRequested = false, interactive = false;
    } lc57[LC57_RECORDS + Probe::LC57_STOP_OPERATIONS];
    Probe::Lc57PositionResult lc57Positions[LC57_RECORDS];
    Probe::Lc57VelocityResult lc57Velocities[LC57_RECORDS];
    Probe::Lc57SettingsResult lc57Settings[LC57_RECORDS];
    uint64_t lc57SettingsLease = 0;
    Probe::Lc57HomeResult lc57Homes[LC57_RECORDS];
    struct Lc57Facts {
        LC57::ReadQualification qualification;
        uint32_t serialGeneration = 0;
        bool configKnown = false, loopKnown = false;
        uint16_t config[15] = {};
        uint16_t rawLoopMode = 0;
    } lc57Facts[4];
    uint32_t lc57Generations[248] = {}; ///< Zero denotes initial generation 1.
    uint32_t lc57Coordinates[248] = {}; ///< Zero denotes initial generation 1.
    struct ProbeCache {
        uint32_t operationId = 0, bindingGeneration = 0, serialGeneration = 0, configurationGeneration = 0;
        uint8_t address = 0;
        bool responsive = false, wordKnown = false;
        uint16_t word = 0;
    } lc57Cache, tl57Cache;
    struct Record : OperationHeader {
        OperationKind kind = OperationKind::EMPTY;
        bool observed = false, captureRead = false, experimentRead = false, interactive = false;
        bool monitored = false, simpleChild = false, programmaticRead = false;
        uint8_t exceptionRead = 0; ///< ESS::ExceptionRead of a documented exception example; 0 otherwise.
        bool cancelContinuation = false; ///< Cancel the operation after its current frame settles.
        uint8_t broadcastFrame = 0; ///< 1 + Probe::BroadcastFrame for a fixture broadcast; 0 otherwise.
        uint8_t unreadTx[8] = {}; ///< The built frame of an unread unicast fixture frame (address in `address`).
        ESS::ReadContext read;
        bool effectsInvalidated = false, interruptedByStop = false;
        bool motionUnresolved = false; // Our possible movement, until a later checked stop; not historical outcome.
        bool discoveryStop = false; ///< Urgent stop waits for the scan's original tuple.
        bool stopHeld = false; ///< Never-transmitted stop waiting for one bounded recovery.
        uint64_t stopRecoveryId = 0; ///< The one recovery this held stop waited for.
        uint32_t stopRecoveryOperationId = 0;
        Rtu::RecoveryResult stopRecoveryResult; ///< Copied terminal recovery; later recovery cannot replace it.
        bool stopBeforeRecoveryKnown = false;
        Rtu::Completion stopBeforeRecovery; ///< Settled zero-byte attempt, copied before owner release.
        ESS::ActionContext action;
        bool programmaticAction = false, stopEscalation = false;
        uint32_t replacedOperationId = 0, releaseAfterStopId = 0;
        ReleaseAfterStopPrerequisites releasePrerequisites;
        bool programmaticMove = false;
        uint8_t ioQualificationMask = 0; ///< Admitted dependencies survive clearing future facts.
        ESS::MoveContext move;
        ESS::StoredPositionQualification storedPosition; ///< Original admission provenance; qualified only after its checked trigger.
        MoveRelation moveRelation;
        bool interruptWaiting = false; ///< Reserved result, no bus request until old work settles.
        ESS::VelocityContext velocity;
        bool programmaticVelocity = false;
        uint32_t memberGeneration = 0; ///< A group member's axis generation when this read was admitted (review F6).
        uint32_t driverEffects = 0;
        ESS::DriverContext driver;
        bool singleSettingSession = false, programmaticSettings = false;
        uint16_t requestedSetting = 0; ///< Frozen across prior read and update.
        ESS::HomeContext home;
        bool programmaticHome = false;
        bool homeSoftLimits = false; ///< Admitted under a home qualification with `soft-limits` (wired bench 11).
        bool groupChild = false; ///< Owned by a group operation; its group line reports it.
        bool groupWaiting = false; ///< Prepared group member move, before its turn in the start order.
        bool triggerTxComplete = false; ///< Start write physical TX evidence, copied from the owner.
        uint64_t triggerTxEndUs = 0;
        uint32_t triggerTxUncertaintyUs = 0;
        char positionLimitsCase[Probe::POSITION_LIMITS_CASE_CAPACITY] = {}; ///< Install a move was admitted under; empty for the defaults (wired bench 16).
    } records[RECORD_COUNT]; // Ordinary, monitor, stop, stop-escalation, group stop and group move reservations.
    Probe::StateCache stateCache;
    Probe::MonitorSnapshot monitorState;
    struct Recovery {
        uint32_t operationId = 0, commandId = 0;
        HostTuple serialTuple;
        uint32_t serialGeneration = 0;
        uint64_t id = 0, deadlineUs = 0;
        bool delivered = false, prepared = false;
        bool automatic = false; ///< Started by a held stop; no command correlation or report.
        bool programmatic = false; ///< submitRecovery: copied by copyRecoveryResult, never reported.
        Rtu::RecoveryResult retained; ///< Copied when an automatic recovery displaces this result.
    } recovery, recoveryDisplaced;
    struct Line { char text[Probe::OUTPUT_CAPACITY + 1]; std::size_t size = 0, offset = 0; } output[OUTPUT_LINES];
    std::size_t outputHead = 0, outputCount = 0;
    uint32_t nextOperationId = 1, latestOperationId = 0, cacheOperationId = 0, modelOperationId = 0;
    uint64_t stopEvidenceOverwritten = 0; ///< Delivered failed stop results replaced by a newer explicit stop.
    struct UsbStall {
        uint64_t progressUs = 0, startedUs = 0, longestUs = 0;
        uint32_t count = 0, nudges = 0;
        bool active = false, nudged = false;
        Platform::ConsoleUsbSample sample;
    } usbStall;
    uint64_t outputBlocked = 0, outputShortWrites = 0, inputBytes = 0, inputLines = 0;
    uint64_t observedEarliestUs = 0, observedLatestUs = 0, deliveredUs = 0, recoveryGuardUntilUs = 0;
    uint8_t address = 1, modelAddress = 0;
    uint16_t model = 0;
    bool known = false, ok = false, modelKnown = false, codecChecked = false;
    MotorControlRS::Status codec;
    ESS::IdentityObservation identity;
    ESS::ReadStepObservation selectedIdentity; // Last checked identity for this binding, even after reads of other drives.
    ESS::ConfigObservation configuration;
    ESS::DriverObservation driverSettings;
    ESS::DriverObservation ioSettings;
    ESS::DriverObservation controlSettings;
    ESS::DriverObservation tuningSettings[4]; // One baseline per actual group; old results retain their own context.
    ESS::DriverObservation segmentSettings; // One bounded record baseline; selecting another replaces this cache only.
    MotorControlRS::InputWiring inputWiring[4]; // Effective session declaration of the selected axis.
    MotorControlRS::InputWiring outputWiring[2];
    WiringSource inputSources[4] = {}, outputSources[2] = {}; // Where each effective value came from.
    // Board declaration: validated once in the constructor, never written afterwards.
    FixtureState fixtureState = FixtureState::ABSENT;
    const char* fixtureError = nullptr;
    FixtureWiringEntry boardWiring[FIXTURE_WIRING_CAPACITY] = {};
    uint8_t boardWiringCount = 0;
    ESS::DriverObservation driverObserved; // Scratch for whole-read publication/effects comparison.
    ESS::DriverPrerequisites driverPrerequisites; // PSRAM scratch; no large stack copies.
    Probe::SettingsRefusal settingsRefusal; // Input-facts cause of the latest settings refusal; static text.
    IoQualification ioQualifications[6]; // One purpose and candidate per terminal.
    MotorControlRS::AxisConfig axis;
    bool commandPolarityKnown = true; // Host declaration; invalidated by possible device-direction changes.
    MotorControlRS::AxisReference coordinateReference; // Qualified command-coordinate evidence; never inferred from an unsigned/raw zero.
    struct EnableWait {
        MotorControlRS::ReadTarget target;
        HostTuple serialTuple;
        uint32_t serialGeneration = 0, operationId = 0;
        uint64_t observedUs = 0, untilUs = 0;
        MotorControlRS::ActionExecution execution = MotorControlRS::ActionExecution::NOT_TRANSMITTED;
        ESS::ActionEvidence write;
    } enableWaits[ENABLE_WAIT_SLOTS]; // Per physical address on this App's bus; never cleared by host rebinding.
    bool bootOriginPending = true; // RAM-only, consumed once before the first simple move.
    bool bootCoordinates = false; // Explicit standalone feedback/command coordinate convention.
    bool simpleEndpointKnown = false;
    bool motionObservationPending = false; // Our terminal move/stop still needs a stationary feedback baseline.
    bool stillPositionKnown = false; // The decoded position of the sample that ended that observation.
    uint32_t stillPosition = 0;
    int64_t simpleEndpoint = 0;
    uint32_t simpleEndpointGeneration = 0;
    PositionClearQualification positionClearQualification;
    // Wired bench 11 (SoftLimitApp.h): the last home that published a reference
    // under the `soft-limits` fact, the enable write being admitted, and the
    // binding its confirmed readback installed.
    struct SoftLimitHome {
        MotorControlRS::ReadTarget target;
        uint32_t operationId = 0, axisGeneration = 0, bindingGeneration = 0;
        bool stated = false;
    } softLimitHome;
    struct SoftLimitBinding {
        MotorControlRS::ReadTarget target;
        uint32_t operationId = 0, axisGeneration = 0, bindingGeneration = 0, homeOperationId = 0;
        int64_t minimum = 0, maximum = 0;
        uint16_t positiveWords[2] = {}, negativeWords[2] = {};
    } softLimitBinding, softLimitPending;
    bool homeSoftLimitsStated = false; ///< The latest home qualification stated `soft-limits`.
    Probe::DebugSession debug;
    struct MotionProfileState {
        Probe::MotionProfileView view;
        ESS::RawConfig configuration;
        Rtu::RequestId request;
        uint32_t bindingGeneration = 0;
        bool startSpeedSuperseded = false; ///< Retained restore words predate a checked contradiction.
    } motionProfile;
    struct SimpleMotionSession {
        Probe::SimpleMotionView view;
        Probe::SimpleMotionSettings desired;
        MotionProfileState settingsProfile; ///< Read-only display snapshot; never owns restoration or staging state.
        MotorControlRS::PositionRequest position;
        uint32_t bindingGeneration = 0, serialGeneration = 0;
        uint64_t deadlineUs = 0;
        bool admitting = false, cancelled = false;
    } simple;
    // Remembered checked parameters, separate from the preserved raw readback.
    uint16_t rememberedMoveWords[5] = {};
    uint32_t rememberedMoveGeneration = 0, rememberedMoveBinding = 0, rememberedMoveSerial = 0;
    ESS::MovePrerequisites movePrerequisites; // Supplied commissioning evidence; false until verified.
    bool positionStartSpeedRelationRequired = false; // Selected address's guard: set from startSpeedRelationRevoked on selection; never reset by reads/recovery.
    PositionStartSpeedRelation positionStartSpeedRelation;
    ESS::HomePrerequisites homePrerequisites; // Explicit method/active-auxiliary/native/reference qualification.
    ESS::VelocityPrerequisites velocityPrerequisites; // Independent commissioning evidence, initially unqualified.
    ESS::VelocityParametersObservation velocityParameters; // Checked observation, never desired/staged values.
    // Velocity limits of the selected axis (VelocityLimitsApp.h, wired bench 14):
    // the armed qualification cell or the raise, bound to address, binding and
    // host serial generation. RAM only; the legacy envelope applies otherwise.
    struct VelocityLimitsState {
        bool cellArmed = false, raised = false;
        Probe::VelocityCell cell;
        uint8_t address = 0;
        uint32_t bindingGeneration = 0, serialGeneration = 0, consumedOperationId = 0;
    } velocityLimits;
    // Position limits of the selected axis (PositionLimitsApp.h, wired bench 16):
    // the named install, bound to target, binding, configuration and host serial
    // generation. RAM only; the core defaults apply otherwise.
    struct PositionLimitsState {
        bool installed = false;
        ESS::PositionLimits limits;
        char caseName[Probe::POSITION_LIMITS_CASE_CAPACITY] = {};
        uint32_t targetId = 0;
        uint8_t address = 0;
        uint32_t bindingGeneration = 0, configurationGeneration = 0, serialGeneration = 0;
    } positionLimits;
    // Control and tuning candidates (SettingCandidatesApp.h, wired bench 15): the
    // first checked read of each group per drive and host serial session (the
    // D7 restore source and the base of the percent rows), the deviation-
    // threshold D6 call and the decision of the latest control/tuning update.
    struct SettingPin {
        uint32_t serialGeneration = 0;
        ESS::DriverObservation observation;
    } settingPins[5][Probe::SETTING_PIN_SLOTS];
    struct ThresholdCall {
        uint16_t value = 0;
        uint8_t address = 0;
        uint32_t bindingGeneration = 0, serialGeneration = 0;
    } thresholdCall;
    struct CandidateDecision {
        bool admitted = false, listed = false, restore = false;
        const char* rule = "none";
        const char* reason = "none";
        const ESS::DriverObservation* pin = nullptr;
    } candidateDecision;
    MotorControlRS::Status candidateCheckStatus;
    const Probe::VelocityCell* velocityPromoted = Probe::VELOCITY_PROMOTED; ///< Native fixtures may install another table.
    std::size_t velocityPromotedCount = Probe::VELOCITY_PROMOTED_COUNT;
    ESS::HomingParametersObservation homingParameters; // Raw observation is separate from home qualification.
    uint32_t bindingGeneration = 1;
    uint8_t actionConflicts[32] = {}; ///< Physical address conflicts survive result release and host recovery.
    uint64_t actionConflictUs[256] = {}; ///< When each address's conflict was last set (alarm-clear witness, wired bench 15).
    uint8_t moveConflicts[32] = {}; ///< Open conflicts that an uncertain finite move helped leave (alarm-clear witness).
    Probe::StateCache::Block previousFeedback; ///< The selected axis's feedback sample before the latest one.
    uint8_t knownTargets[32] = {}; ///< Checked physical addresses, independent of the latest passive observation.
    uint8_t startSpeedRelationRevoked[32] = {}; ///< Per-address relation revocation survives group replacement (RAM only).
    MotorControlRS::ReadTarget communicationTarget;
    uint64_t communicationEarliestUs = 0, communicationLatestUs = 0;
    bool communicationKnown = false;
    MotorControlRS::ESS_RS::FrameError frameError = MotorControlRS::ESS_RS::FrameError::NONE;
    // One staged move without a start (PositionStageApp.h). The selected axis has
    // one session; each group member has its own.
    struct StageSession {
        Probe::PositionStageView view;
        ESS::WordOrder wordOrder = ESS::WordOrder::HIGH_WORD_FIRST;
        Rtu::RequestId request;
        uint8_t phase = 0; ///< 0 none, 1 FC10 write, 2 FC03 readback.
        bool applied = false; ///< Success already published as a stored-word witness.
        uint8_t ioQualificationMask = 0;
        uint8_t tx[32] = {};
    } stage;
    struct CandidateSession : StageSession {
        Probe::ProfileCandidate candidate;
        uint16_t original[6] = {}, before[6] = {};
        ESS::ActionEvidence priorEvidence;
        HostTuple serialTuple;
        uint32_t commandId = 0;
        bool unchanged = false, effectsInvalidated = false, delivered = false, programmatic = false;
        const char* error = "none";
    } profileCandidate;
    Probe::ProfileCandidateResult candidateOutput; ///< Reused copy/format scratch, not another retained session.
    // The pair obligation outlives the copied operation result and any
    // six-word display snapshot. Only a verified original can discharge it.
    struct PairPin {
        Probe::TargetPairState state = Probe::TargetPairState::NONE;
        uint32_t sourceId = 0, configurationGeneration = 0, serialGeneration = 0;
        MotorControlRS::ReadTarget target;
        ESS::RawConfig configuration;
        uint16_t dip = 0, original[2] = {}, candidate[2] = {}, last[2] = {};
    } pairPin;
    struct TargetPairSession {
        enum class Step : uint8_t { PRIOR, WRITE, READBACK };
        Step step = Step::PRIOR;
        Probe::TargetPairResult view;
        Rtu::RequestId request;
        HostTuple serialTuple;
        uint32_t commandId = 0;
        uint8_t tx[13] = {};
        bool delivered = false, programmatic = false;
    } targetPair;
    // Words of recent checked home and velocity reads of the selected axis, by
    // operation ID: the sources of `home restore` and `velocity restore`.
    struct ParameterSnapshot {
        uint32_t operationId = 0, serialGeneration = 0;
        MotorControlRS::ReadTarget target;
        uint16_t words[6] = {};
    } homeSnapshots[PARAMETER_SNAPSHOTS], velocitySnapshots[PARAMETER_SNAPSHOTS];
    uint8_t homeSnapshotNext = 0, velocitySnapshotNext = 0;
    // One home or velocity restore session (ParameterWriteApp.h).
    struct ParameterWriteSession {
        Probe::ParameterWriteView view;
        Rtu::RequestId request;
        uint64_t lease = 0, expiresUs = 0; // Only the in-lease JOG witness supplies these.
        uint8_t phase = 0; ///< 0 none, 1 write, 2 FC03 readback.
        uint8_t tx[32] = {};
    } parameterWrite;
    ESS::MoveContext stagePrepared; ///< Scratch for the selected-axis stage words; no stack copy.
    // Bench output -> drive terminal map (wired bench 08); validated once.
    int8_t benchOutputTerminals[FIXTURE_BENCH_OUTPUTS] = {FIXTURE_OUTPUT_NONE, FIXTURE_OUTPUT_NONE,
                                                         FIXTURE_OUTPUT_NONE, FIXTURE_OUTPUT_NONE};
    FixtureState benchOutputMap = FixtureState::ABSENT;
    const char* benchOutputMapError = nullptr;
    // One input-start session (InputStartApp.h, wired bench 08). Contexts and
    // retained results for every member live here, in the PSRAM App block.
    struct InputStartSession {
        Probe::InputStartView view;
        Probe::InputStartRequest request;
        struct Member {
            uint8_t address = 0;
            uint16_t startSpeedWord = 0, triggerStartSpeedWord = 0; ///< Function 7, separate from the five staged words.
            ESS::MoveContext prepared; ///< Staged words of a group member (the selected axis uses stagePrepared).
            ESS::InputStartPrerequisites prerequisites;
            ESS::InputStartContext context;
            Rtu::RequestId sample;
            uint32_t sampleSequence = 0;
            uint64_t sampleRequestUs = 0;
            uint8_t tx[8] = {};
            uint32_t seenStopId = 0;
            bool stopTxSeen = false;
        } members[Probe::INPUT_START_MEMBERS];
        uint8_t next = 0; ///< Member being staged.
        bool stageBegun = false;
        uint32_t firstOperationId = 0; ///< Operations at or after this id belong to the session's time.
        // Trigger step: participant reads, in order, as the last bus traffic before the ON.
        uint8_t participants[Probe::INPUT_START_MEMBERS] = {};
        uint8_t participantCount = 0, step = 0;
        Rtu::RequestId triggerRequest;
        uint8_t triggerTx[8] = {};
        uint32_t triggerOperationMark = 0; ///< a.nextOperationId when the reads began (D14 ordering).
        uint8_t output = 0;
        uint32_t widthMs = 0;
        uint8_t ownedMask = 0;          ///< Outputs mapped to the armed terminal.
        uint32_t ownedOns[BenchIo::OUTPUTS] = {};
        uint32_t debugBase = 0;
        uint32_t aux1EdgesBase = 0; ///< aux1 edges since boot or clear at arming (BenchIo::InputView::edges).
        uint32_t serialGeneration = 0, bindingGeneration = 0, declaration = 0; ///< Context the session was armed in.
        bool disarming = false;
        ESS::MovePrerequisites prerequisites[Probe::INPUT_START_MEMBERS]; ///< Arm scratch; never on the loop stack.
        Probe::InputStartRequest scratch; ///< Console-built arm request.
    } inputStart;
    Probe::InputStartReply inputStartRefusal; ///< Latest refused input-start call.
    BenchIo::View benchScratch; ///< Port view copy for input-start service; not on the stack.
    // Drive group (multi-drive 02). A host selection only: each member keeps its
    // own facts, separate from the selected axis, and never changes the drive.
    struct GroupMember {
        uint8_t address = 0;
        MotorControlRS::AxisConfig axis; ///< Own target and configuration generation; no host scale.
        ESS::IdentityObservation identity;
        ESS::ConfigObservation configuration;
        MotionProfileState profile; ///< Checked 0x0020/6 readback of this member.
        Probe::StateCache state;
        Probe::GroupReference coordinate; ///< Explicit caller witness bound to this member's checked reads.
        /// Our start or stop of this member still needs a stationary sample (RUNNING
        /// clear, speed 0); until then a late speed word does not revoke its coordinates.
        bool motionObservationPending = false;
        uint32_t stillMotionReadId = 0, stillSpeedReadId = 0;
        bool stillPositionKnown = false; ///< Raw words of the sample that ended that observation.
        uint16_t stillPositionWords[2] = {};
        MotorControlRS::InputWiring inputWiring[4] = {}, outputWiring[2] = {};
        WiringSource inputSources[4] = {}, outputSources[2] = {};
        IoQualification ioQualifications[4]; // Member inputs never borrow selected-axis facts.
        bool startSpeedRelationRequired = false;
        Probe::GroupStartSpeedRelation startSpeedRelation;
        StageSession stage;
        // Stored-word witness, as rememberedMoveWords for the selected axis: the
        // checked staged words a USE_STORED start may rely on.
        bool storedKnown = false;
        uint16_t storedWords[5] = {};
        uint32_t storedGeneration = 0, storedBinding = 0, storedSerial = 0;
        // Checked 0x0050/0x0051 of this member from `driver read ADDRESS` (wired bench 08).
        bool modeKnown = false;
        uint16_t positionMode = 0, pvTriggerMode = 0;
        uint32_t modeOperationId = 0, modeGeneration = 0;
        // Checked records of this member for the group arms: the latest
        // `segment position N read ADDRESS` (PT, wired bench 13: speed, ramps,
        // pulse pair) and the latest `segment speed N read ADDRESS` (PV, wired
        // bench 14: speed, ramps), one slot per kind, so a read of one kind keeps
        // the other's evidence. Each keeps its request start and generation; any
        // settings write to the member clears both.
        struct MemberRecord {
            bool known = false;
            uint8_t index = 0;
            uint16_t words[5] = {};
            uint32_t operationId = 0, generation = 0;
            uint64_t observedUs = 0;
        };
        MemberRecord ptRecord, pvRecord;
        MemberRecord* record(ESS::DriverGroup group) {
            return group == ESS::DriverGroup::POSITION_SEGMENT ? &ptRecord :
                group == ESS::DriverGroup::SPEED_SEGMENT ? &pvRecord : nullptr;
        }
        const MemberRecord* record(ESS::DriverGroup group) const { return const_cast<GroupMember*>(this)->record(group); }
    };
    struct GroupOperation {
        Probe::GroupResult result;
        HostTuple serialTuple;
        uint32_t serialGeneration = 0;
        uint32_t childId = 0; ///< Current read of a set or read sequence.
        uint32_t fallbackStopId = 0, fallbackRecoveryId = 0; ///< Reserved once at move admission.
        uint16_t explicitStops = 0; ///< Members whose fallback obligation passed to an explicit stop.
        uint8_t next = 0, phase = 0; ///< Member in progress; set: declaration read, staged move: 0 stage, 1 start.
        bool startsDone = false; ///< Every start resolved; ordinary work may run while members move.
        bool startsEnded = false, policyApplied = false, delivered = false, programmatic = false, interactive = false;
    };
    struct Group {
        GroupMember members[Probe::GROUP_CAPACITY];
        uint8_t count = 0; ///< Member slots of the declared or pending group.
        bool declared = false; ///< Every member joined with checked identity and configuration.
        uint32_t declaration = 0;
        GroupOperation set, read, move, stops[Probe::GROUP_STOP_OPERATIONS];
        Probe::GroupView view; ///< Scratch for synchronous show/status formatting.
        Probe::AxisView axisView;
        bool planActive = false;
        Probe::GroupMemberMoves plan; ///< Inert, bounded request assembly; submit copies it into results.
        // Task-context scratch: nothing sized by the capacity lives on the loop stack.
        Probe::GroupCommand command; ///< Public API requests.
        MotorControlRS::InputWiring keptInputs[Probe::GROUP_CAPACITY][4], keptOutputs[Probe::GROUP_CAPACITY][2];
        WiringSource keptInputSources[Probe::GROUP_CAPACITY][4], keptOutputSources[Probe::GROUP_CAPACITY][2];
        uint32_t stopIds[Probe::GROUP_CAPACITY];
        Probe::Action stopAdmissions[Probe::GROUP_CAPACITY];
    } group;
    explicit App(const ApplicationOptions& supplied = ApplicationOptions()) : options(supplied), runner(uart.port(), storage(tx, rx, trace), timing()),
        owner(runner, busStorage(pending, results, producers)), console(host(this)) {
        hostTiming(serial.active, serial.timing);
        serial.original = serial.requested = serial.active;
        serial.activeKnown = platformReady;
        serial.actualBaud = platformReady ? uart.stats().actualBaud : 0;
        const uint32_t bauds[] = {9600, 19200, 38400, 115200};
        for (uint8_t i = 0; i < 4; ++i) {
            HostTuple candidate; candidate.baud = bauds[i];
            if (Esp32S3Uart::supports(candidate)) serial.supportedBauds[i] = bauds[i];
            serial.supportedFormats[i] = true;
            candidate.format = static_cast<HostFormat>(i);
            for (auto baud : bauds) {
                candidate.baud = baud;
                serial.supportedFormats[i] = serial.supportedFormats[i] && Esp32S3Uart::supports(candidate);
            }
        }
        axis.target.id = axis.target.address = 1; axis.target.generation = bindingGeneration;
        axis.units = options.positionUnits;
        const auto& commandScale = axis.units.commandStepsPerMotorTurn;
        simple.desired.scaleKnown = commandScale.numerator != 0;
        simple.desired.stepsPerTurn = MotorControlRS::Rational(commandScale.numerator, commandScale.denominator);
        // Operation IDs restart from one. Bind the external witness to this controller lifetime too.
        esp_fill_random(&persistenceBootId, sizeof(persistenceBootId));
        persistencePrerequisites.maxAgeUs = observationAgeUs();
        axis.supportedRelativeBases = 1;
        if (options.fixtureWiringSupplied) {
            fixtureError = fixtureWiringError(options.fixtureWiring, options.fixtureWiringCount);
            fixtureState = fixtureError ? FixtureState::INVALID : FixtureState::APPLIED;
            if (!fixtureError) {
                boardWiringCount = options.fixtureWiringCount;
                for (uint8_t i = 0; i < boardWiringCount; ++i) boardWiring[i] = options.fixtureWiring[i];
            }
        }
        if (options.benchOutputTerminalsSupplied) {
            benchOutputMapError = fixtureOutputMapError(options.benchOutputTerminals, FIXTURE_BENCH_OUTPUTS);
            benchOutputMap = benchOutputMapError ? FixtureState::INVALID : FixtureState::APPLIED;
            if (!benchOutputMapError)
                for (std::size_t i = 0; i < FIXTURE_BENCH_OUTPUTS; ++i) benchOutputTerminals[i] = options.benchOutputTerminals[i];
        }
        // Part of the initial state: no invalidation, so the boot origin stays.
        // Without a table the legacy declaration is every terminal UNCONNECTED.
        initialWiring(axis.target.address, MotorControlRS::InputWiring::UNCONNECTED,
                      inputWiring, outputWiring, inputSources, outputSources);
    }
    /** Board declaration of one address; unlisted when the table is absent,
     * invalid or has no entry for it. */
    BoardWiring boardDeclaration(uint8_t address) const {
        BoardWiring board;
        if (fixtureState == FixtureState::APPLIED)
            board.listed = fixtureWiringFor(boardWiring, boardWiringCount, address, board.inputs, board.outputs);
        return board;
    }
    /** Declaration an address starts with at boot, after `useaddr` or as a new
     * group member: the board table for a listed address, fallback (the legacy
     * default) otherwise, and UNKNOWN everywhere when the table is invalid. */
    void initialWiring(uint8_t address, MotorControlRS::InputWiring fallback,
                       MotorControlRS::InputWiring* inputs, MotorControlRS::InputWiring* outputs,
                       WiringSource* inputOrigin, WiringSource* outputOrigin) const {
        const BoardWiring board = boardDeclaration(address);
        WiringSource source = board.listed ? WiringSource::BOARD : WiringSource::APPLICATION_DEFAULT;
        if (fixtureState == FixtureState::INVALID) {
            fallback = MotorControlRS::InputWiring::UNKNOWN; source = WiringSource::INVALID_TABLE;
        }
        for (uint8_t i = 0; i < 4; ++i) { inputs[i] = board.listed ? board.inputs[i] : fallback; inputOrigin[i] = source; }
        for (uint8_t i = 0; i < 2; ++i) { outputs[i] = board.listed ? board.outputs[i] : fallback; outputOrigin[i] = source; }
    }
};
App* app = nullptr;
void clearRecord(App::Record& record) {
    // Construct in its caller-owned PSRAM slot. A value-assignment temporary
    // would put the complete retained read/action/move contexts on the stack.
    record.~Record();
    new (&record) App::Record();
}
// First free ordinary record; the monitor, stop and group slots after it have their own reservations.
App::Record* freeRecord(App& a) {
    for (std::size_t i = 0; i < REQUEST_CAPACITY; ++i) if (!a.records[i].operationId) return &a.records[i];
    return nullptr;
}
App::GroupMember* groupMember(App& a, uint8_t address) {
    for (uint8_t i = 0; i < a.group.count; ++i) if (a.group.members[i].address == address) return &a.group.members[i];
    return nullptr;
}
const App::GroupMember* groupMember(const App& a, uint8_t address) {
    return groupMember(const_cast<App&>(a), address);
}
// Configuration generation that a record's own target uses: the member's for a
// group child, otherwise the selected axis.
uint32_t recordGeneration(const App& a, const App::Record& record) {
    if (!record.groupChild) return a.axis.generation;
    const auto* member = groupMember(a, record.address);
    return member ? member->axis.generation : 0;
}
// Expire cached state of this address in the selected cache and the member cache.
void invalidateObservations(App& a, uint8_t address, uint64_t now, bool validOnly = false) {
    for (auto& block : a.stateCache.blocks)
        if ((!validOnly || block.valid) && block.value.target.address == address) block.invalidatedUs = now;
    if (auto* member = groupMember(a, address))
        for (auto& block : member->state.blocks) block.invalidatedUs = now;
}
// A possible configuration or profile change of a member drive: its prepared
// moves, profile binding and cached state expire. Fresh reads are required.
// Anything that may have written 0x0021..0x0025 of this drive ends the stored-word
// witnesses: the selected axis's remembered words and the member's staged words.
void storedWordsChanged(App& a, uint8_t address) {
    if (address == a.axis.target.address) a.rememberedMoveGeneration = 0;
    if (auto* member = groupMember(a, address)) member->storedKnown = false;
}
void invalidateMemberCoordinates(App::GroupMember& member) {
    member.motionObservationPending = false;
    member.stillPositionKnown = false;
    if (!MotorControlRS::invalidateAxisReference(member.axis, member.coordinate.reference)) member.axis.generation = 0;
    member.profile.view.generation = member.axis.generation; // Host interpretation changed; raw drive bytes did not.
    member.storedKnown = false;
}
void invalidateMemberConfiguration(App& a, uint8_t address, uint64_t now) {
    auto* member = groupMember(a, address);
    if (!member) return;
    member->storedKnown = false;
    member->configuration.operationId = 0;
    member->startSpeedRelation = Probe::GroupStartSpeedRelation();
    for (auto& q : member->ioQualifications) q = IoQualification();
    invalidateMemberCoordinates(*member);
    for (auto& block : member->state.blocks) block.invalidatedUs = now;
}
// Rebinding, recovery, a host tuple change or a broadcast: every member's facts
// expire. Members stay listed; a new group set reads them again.
void invalidateGroupFacts(App& a, uint64_t now) {
    for (uint8_t i = 0; i < a.group.count; ++i) {
        auto& member = a.group.members[i];
        member.identity.operationId = 0;
        invalidateMemberConfiguration(a, member.address, now);
    }
}
// A group set, read or start sequence admits no other ordinary bus work; only
// urgent stops interleave. Starts already resolved release the bus.
bool groupSequencing(const App& a) {
    const auto& g = a.group;
    return g.set.result.pending || g.read.result.pending ||
        (g.move.result.pending && !g.move.policyApplied && (g.move.result.aborted || !g.move.startsDone));
}
bool emit(void* context, const char* text, std::size_t size) {
    App& a = *static_cast<App*>(context);
    if (size > Probe::OUTPUT_CAPACITY || a.outputCount == OUTPUT_LINES) { ++a.outputBlocked; return false; }
    App::Line& line = a.output[(a.outputHead + a.outputCount) % OUTPUT_LINES];
    std::memcpy(line.text, text, size); line.text[size] = '\n'; line.size = size + 1; line.offset = 0;
    ++a.outputCount; return true;
}
// Output queued with no accepted byte: the host is not draining USB, or a wakeup was lost.
void watchUsbOutput(App& a, bool progress) {
    auto& stall = a.usbStall;
    const uint64_t now = nowUs();
    if (progress || !a.outputCount) {
        if (stall.active) stall.longestUs = std::max(stall.longestUs, now - stall.startedUs);
        stall.active = stall.nudged = false; stall.progressUs = now;
        return;
    }
    if (!stall.active && now - stall.progressUs > 300000) {
        stall.active = true; stall.startedUs = stall.progressUs; ++stall.count;
        Platform::sampleConsole(stall.sample);
    }
    if (stall.active && !stall.nudged && now - stall.startedUs > 1000000) {
        stall.nudged = true;
        if (Platform::nudgeConsole()) ++stall.nudges;
    }
}
// Bytes offered to USB per service turn, in nonblocking writes of at most 64
// bytes; equal to the 1024-byte USB TX ring. One 64-byte write per turn capped
// output near 50 KB/s at about 800 turns/s and dropped `debug raw` records
// while USB refused no write.
constexpr std::size_t OUTPUT_TURN_BYTES = 1024;
void drainOutput(App& a) {
    if (!a.outputCount) { watchUsbOutput(a, false); return; }
    RuntimeWitness::mark(RuntimeWitness::OUTPUT_SPACE);
    const int available = Platform::writableConsole();
    if (available <= 0) { ++a.outputBlocked; return; }
    std::size_t budget = OUTPUT_TURN_BYTES, sent = 0;
    while (a.outputCount && budget) {
        App::Line& line = a.output[a.outputHead];
        const std::size_t count = std::min({std::size_t(64), line.size - line.offset,
            static_cast<std::size_t>(available), budget});
        RuntimeWitness::mark(RuntimeWitness::OUTPUT_WRITE);
        const std::size_t written = Platform::writeConsole(reinterpret_cast<const uint8_t*>(line.text + line.offset), count);
        line.offset += written; budget -= written; sent += written;
        if (line.offset == line.size) { a.outputHead = (a.outputHead + 1) % OUTPUT_LINES; --a.outputCount; }
        if (written < count) { ++a.outputShortWrites; break; }
    }
    watchUsbOutput(a, sent > 0);
}
App::Record* findRecord(App& a, uint32_t operation) {
    for (auto& record : a.records) if (record.operationId && record.operationId == operation) return &record;
    return nullptr;
}
const App::Record* findRecord(const App& a, uint32_t operation) {
    for (const auto& record : a.records) if (record.operationId && record.operationId == operation) return &record;
    return nullptr;
}
bool sequenced(const App::Record& record) {
    switch (record.kind) {
    case App::OperationKind::ACTION: case App::OperationKind::MOVE:
    case App::OperationKind::VELOCITY: case App::OperationKind::DRIVER:
    case App::OperationKind::HOME: return true;
    case App::OperationKind::EMPTY: case App::OperationKind::TRANSACTION:
    case App::OperationKind::TYPED_READ: return false;
    }
    return false;
}
bool terminal(const App& a, const App::Record& record) {
    switch (record.kind) {
    case App::OperationKind::EMPTY: return false;
    case App::OperationKind::TRANSACTION: return a.owner.result(record.requestId) != nullptr;
    case App::OperationKind::TYPED_READ: return record.read.state != ReadState::ACTIVE;
    case App::OperationKind::ACTION: return record.action.state != MotorControlRS::ActionState::ACTIVE;
    case App::OperationKind::MOVE: return record.move.state != MotorControlRS::ActionState::ACTIVE;
    case App::OperationKind::VELOCITY: return record.velocity.state != MotorControlRS::ActionState::ACTIVE;
    case App::OperationKind::DRIVER: return record.driver.state != ReadState::ACTIVE;
    case App::OperationKind::HOME: return record.home.state != MotorControlRS::ActionState::ACTIVE;
    }
    return false;
}
bool resultPending(const App& a, const App::Record& record) {
    // Cancellation can finish the action before its attached recovery settles.
    return !terminal(a, record) || (record.stopRecoveryId && !record.stopRecoveryResult.id);
}
template<class Records>
bool reservedBy(const Records& records, uint8_t address) {
    for (const auto& record : records)
        if (record.axisReserved && (!address || address == record.address)) return true;
    return false;
}
bool lichuanReserved(const App& a, uint8_t address) {
    return reservedBy(a.lc57, address) || reservedBy(a.tl57, address);
}
bool pairHeld(const App& a) {
    return a.targetPair.view.pending || a.pairPin.state != Probe::TargetPairState::NONE;
}
void cancelTargetPair(App& a, uint64_t now);
bool reservedExceptPair(const App& a, uint8_t address = 0, bool includeHistory = true, bool includeLc57 = true, bool includeTl57 = true) {
    if ((includeTl57 && reservedBy(a.tl57, address)) || (includeLc57 && reservedBy(a.lc57, address))) return true;
    if (a.profileCandidate.view.pending && (!address || a.profileCandidate.view.target.address == address)) return true;
    if (a.simple.view.pending && !a.simple.admitting && (!address || address == a.simple.view.address)) return true;
    // A staging write without a start still owns its drive until it settles.
    if (a.stage.view.pending && (!address || a.stage.view.target.address == address)) return true;
    for (uint8_t i = 0; i < a.group.count; ++i)
        if (a.group.members[i].stage.view.pending && (!address || a.group.members[i].address == address)) return true;
    if ((a.motionProfile.view.pending || a.motionProfile.view.restoreUnsettled) &&
        (!address || a.motionProfile.view.address == address)) return true;
    // A restore write owns its drive until its readback. An unknown write
    // refuses the next restore until a checked read of its window; its
    // effects already expired every cache a dependent write needs.
    if (a.parameterWrite.view.pending && (!address || a.parameterWrite.view.target.address == address)) return true;
    // An input-start session reserves its drives from arming until it is done.
    const auto phase = a.inputStart.view.phase;
    if (phase != Probe::InputStartPhase::NONE && phase != Probe::InputStartPhase::DONE)
        for (uint8_t i = 0; i < a.inputStart.view.count; ++i)
            if (!address || a.inputStart.members[i].address == address) return true;
    // Recovery changes correlation generation, not the physical target's uncertainty.
    if (includeHistory && address) {
        if (a.actionConflicts[address / 8] & (1U << (address % 8))) return true;
    } else if (includeHistory) for (const auto value : a.actionConflicts) if (value) return true;
    for (const auto& record : a.records)
        if (record.axisReserved && (includeHistory || !terminal(a, record)) && (!address || record.address == address)) return true;
    return false;
}
bool axisReserved(const App& a, uint8_t address = 0, bool includeHistory = true, bool includeLc57 = true, bool includeTl57 = true) {
    return a.targetPair.view.pending || (pairHeld(a) && (!address || a.pairPin.target.address == address)) ||
        reservedExceptPair(a, address, includeHistory, includeLc57, includeTl57);
}
bool acting(const App& a) {
    if (a.targetPair.view.pending) return true;
    if (a.profileCandidate.view.pending || a.parameterWrite.view.pending) return true;
    if (a.simple.view.pending && !a.simple.admitting) return true;
    if (a.stage.view.pending) return true;
    for (const auto& record : a.records)
        if (sequenced(record) && !terminal(a, record)) return true;
    return false;
}
bool reading(const App& a) {
    for (const auto& record : a.records)
        if (record.operationId && record.kind == App::OperationKind::TYPED_READ && record.read.state == ReadState::ACTIVE) return true;
    return false;
}
// Raw observations keep their original transport generation. Only derived host
// coordinates are invalidated; exhaustion disables preparation instead of wrap.
void invalidateAxis(App& a, const App::Record* changing = nullptr, uint64_t sampled = 0) {
    for (auto& q : a.ioQualifications) q = IoQualification();
    a.bootOriginPending = false; // Loss of knowledge must never silently select a new zero.
    a.bootCoordinates = false;
    a.motionObservationPending = false;
    a.stillPositionKnown = false;
    a.simpleEndpointKnown = false;
    if (!sampled) sampled = nowUs();
    if (!MotorControlRS::invalidateAxisReference(a.axis, a.coordinateReference)) a.axis.generation = 0;
    a.axis.target.generation = a.bindingGeneration;
    for (auto& record : a.records) if (&record != changing && !record.stopHeld &&
        !(record.groupChild && record.address != a.axis.target.address) &&
        (record.kind == App::OperationKind::MOVE || record.kind == App::OperationKind::VELOCITY || record.kind == App::OperationKind::HOME ||
         (record.kind == App::OperationKind::DRIVER && record.driver.kind == ESS::DriverKind::UPDATE) ||
         (record.kind == App::OperationKind::TYPED_READ && record.read.kind == ESS::ReadKind::STATE)) && !terminal(a, record)) {
        record.cancelContinuation = true;
        if (record.kind == App::OperationKind::HOME) ESS::revokeHome(record.home);
        if (record.requestId.owner) a.owner.cancelUnsent(record.requestId, sampled);
    }
}
bool coordinateKnowledge(const App& a) {
    return a.axis.originKnown || a.axis.encoderOriginKnown || a.axis.softLimitsKnown || a.coordinateReference.nativeKnown;
}
void invalidateMotionObservations(App& a, uint8_t address) {
    // Motion changes current position, not the fixed counter-to-host offset.
    // Keep raw history; require new observations before preparing another move.
    if (address == a.axis.target.address) {
        a.coordinateReference.nativeKnown = false;
        a.simpleEndpointKnown = false;
        a.motionObservationPending = true;
    }
    if (auto* member = groupMember(a, address)) {
        member->coordinate.reference.nativeKnown = false;
        member->motionObservationPending = true;
    }
    invalidateObservations(a, address, nowUs());
}
bool triggeredMotion(const App& a, uint8_t address) {
    for (const auto& record : a.records) {
        if (record.address != address) continue;
        // A locally cancelled operation can still be moving until a checked
        // stop resolves the interlock. Do not mistake that for external motion.
        if (terminal(a, record) && !record.motionUnresolved) continue;
        switch (record.kind) {
        case App::OperationKind::VELOCITY:
            if (record.velocity.triggerEvidence.txAccepted ||
                (record.velocity.phase == ESS::VelocityPhase::TRIGGER && record.requestId.owner && a.owner.txAccepted(record.requestId))) return true;
            break;
        case App::OperationKind::HOME:
            if (record.home.triggerEvidence.txAccepted ||
                (record.home.phase == ESS::HomePhase::TRIGGER && record.requestId.owner && a.owner.txAccepted(record.requestId))) return true;
            break;
        case App::OperationKind::MOVE:
            if (record.move.triggerEvidence.txAccepted ||
                (record.move.step == record.move.triggerStep && record.requestId.owner && a.owner.txAccepted(record.requestId))) return true;
            break;
        case App::OperationKind::EMPTY: case App::OperationKind::TRANSACTION: case App::OperationKind::TYPED_READ:
        case App::OperationKind::ACTION: case App::OperationKind::DRIVER: break;
        }
    }
    return false;
}
void serviceCoordinates(App& a, uint64_t now) {
    if (!coordinateKnowledge(a)) return;
    const auto& reference = a.coordinateReference;
    if (reference.nativeKnown && (now < reference.observedUs ||
        (reference.maximumAgeUs && now - reference.observedUs > reference.maximumAgeUs))) {
        // The last position sample expires; the fixed counter-to-host offset
        // does not. A later move obtains fresh state before using this origin.
        a.coordinateReference.nativeKnown = false;
        a.simpleEndpointKnown = false;
    }
    const auto& motion = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
    // A status captured during our search cannot erase a newer correlated
    // stationary reference. Overlapping/newer bounds still invalidate it.
    const bool relevantMotion = !reference.nativeKnown || motion.observedLatestUs >= reference.observedUs;
    if (relevantMotion && Probe::fresh(motion, a.axis.target, now, a.observationAgeUs()) &&
        (motion.value.released || (motion.value.running && !a.motionObservationPending && !triggeredMotion(a, a.axis.target.address))))
        invalidateAxis(a);
}
MotorControlRS::AxisReference axisReference(const App& a) {
    using namespace MotorControlRS;
    AxisReference evidence = a.coordinateReference;
    if (!Probe::sameTarget(evidence.target, a.axis.target) ||
        evidence.configurationGeneration != a.axis.generation) evidence = AxisReference();
    evidence.target = a.axis.target; evidence.configurationGeneration = a.axis.generation;
    evidence.nowUs = nowUs();
    if (!evidence.nativeKnown) evidence.maximumAgeUs = a.observationAgeUs();
    evidence.idle = !a.owner.active() && !a.owner.pending() && !a.owner.recovering() &&
        !a.owner.needsRecovery() && !uart.needsRecovery() && !reading(a) && !a.monitorState.settings.enabled &&
        !axisReserved(a, a.axis.target.address);
    const auto& motion = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
    evidence.stationary = false;
    if (Probe::fresh(motion, a.axis.target, evidence.nowUs, evidence.maximumAgeUs)) {
        if (!evidence.nativeKnown) {
            evidence.observedUs = motion.observedEarliestUs;
            evidence.source = ScaleSource::READBACK;
        }
        evidence.stationary = !motion.value.running && !motion.value.released && !motion.value.alarmFlag && motion.value.rawAlarm == 0;
    }
    // ESS pair signedness and its exact command relation remain unresolved.
    // A zero raw position is insufficient evidence for nativeKnown or an origin.
    return evidence;
}
MotorControlRS::Status applyAxisConfiguration(MotorControlRS::AxisConfig& candidate, const Probe::AxisCommand& command) {
    using namespace MotorControlRS;
    if (command.kind != Probe::AxisCommandKind::CONFIGURE || command.field > Probe::AxisField::RELATIVE_BASES)
        return Status(Err::INVALID_CONFIG, 0, "invalid axis configuration field");
    const bool scaleField = command.field <= Probe::AxisField::ENCODER_SCALE;
    if (scaleField && !command.clear && (command.value.numerator <= 0 ||
        static_cast<uint64_t>(command.value.numerator) > UINT32_MAX || !command.value.denominator ||
        command.value.denominator > UINT32_MAX))
        return Status(Err::INVALID_CONFIG, 0, "scale is outside fixed range");
    if ((command.field == Probe::AxisField::POLARITY || command.field == Probe::AxisField::ENCODER_POLARITY) &&
        (command.value.denominator != 1 || (command.value.numerator != -1 && command.value.numerator != 1)))
        return Status(Err::INVALID_CONFIG, 0, "polarity must be -1 or 1");
    if ((command.field == Probe::AxisField::NATIVE_LIMITS || command.field == Probe::AxisField::SOFT_LIMITS) &&
        (command.value.denominator != 1 || command.secondValue.denominator != 1))
        return Status(Err::INVALID_CONFIG, 0, "native limits must be integers");
    if ((command.field == Probe::AxisField::RELATIVE_BASES || command.field == Probe::AxisField::ENCODER_ID) &&
        (command.value.denominator != 1 || command.value.numerator < 0 ||
         static_cast<uint64_t>(command.value.numerator) > (command.field == Probe::AxisField::RELATIVE_BASES ? 7U : UINT32_MAX)))
        return Status(Err::INVALID_CONFIG, 0, "axis field is outside fixed range");
    UnitScale* scale = nullptr;
    switch (command.field) {
    case Probe::AxisField::COMMAND_SCALE: scale = &candidate.units.commandStepsPerMotorTurn; break;
    case Probe::AxisField::GEAR: scale = &candidate.units.motorTurnsPerLoadTurn; break;
    case Probe::AxisField::FULL_STEP_SCALE: scale = &candidate.units.fullStepsPerMotorTurn; break;
    case Probe::AxisField::LEAD: scale = &candidate.units.millimetresPerLoadTurn; break;
    case Probe::AxisField::ENCODER_SCALE: scale = &candidate.units.encoder.countsPerUnit; break;
    case Probe::AxisField::ENCODER_ID: candidate.units.encoder.sourceId = static_cast<uint32_t>(command.value.numerator); break;
    case Probe::AxisField::ENCODER_BASIS: candidate.units.encoder.basis = command.encoderBasis; break;
    case Probe::AxisField::ENCODER_POLARITY: candidate.units.encoder.polarity = static_cast<int8_t>(command.value.numerator); break;
    case Probe::AxisField::POLARITY: candidate.units.commandPolarity = static_cast<int8_t>(command.value.numerator); break;
    case Probe::AxisField::POSITION_UNIT: candidate.units.settings.position = command.positionUnit; break;
    case Probe::AxisField::VELOCITY_UNIT: candidate.units.settings.velocity = command.velocityUnit; break;
    case Probe::AxisField::ACCELERATION_UNIT: candidate.units.settings.acceleration = command.accelerationUnit; break;
    case Probe::AxisField::NATIVE_LIMITS:
        candidate.nativeMinimum = command.value.numerator; candidate.nativeMaximum = command.secondValue.numerator; break;
    case Probe::AxisField::SOFT_LIMITS:
        candidate.softLimitsKnown = !command.clear;
        candidate.softMinimum = command.value.numerator; candidate.softMaximum = command.secondValue.numerator; break;
    case Probe::AxisField::RELATIVE_BASES: candidate.supportedRelativeBases = static_cast<uint8_t>(command.value.numerator); break;
    }
    if (scale) *scale = command.clear ? UnitScale() :
        UnitScale(static_cast<uint32_t>(command.value.numerator), static_cast<uint32_t>(command.value.denominator), ScaleSource::ASSUMED);
    return validateAxisConfig(candidate);
}
MotorControlRS::Status axisCommand(void* context, const Probe::AxisCommand& command, Probe::AxisView& view) {
    using namespace MotorControlRS;
    App& a = *static_cast<App*>(context);
    view.commandPolarityKnown = a.commandPolarityKnown;
    if (command.kind == Probe::AxisCommandKind::QUERY) { view.configuration = a.axis; return Ok(); }
    if (a.owner.commissioningOwned() || a.discovery.owned) return Status(Err::INVALID_CONFIG, 0, "bus session owns the endpoint");
    if (a.simple.view.pending && !a.simple.admitting) return Status(Err::INVALID_CONFIG, 0, "simple move owns the axis");
    const AxisReference evidence = axisReference(a);
    if (command.kind == Probe::AxisCommandKind::PREPARE) {
        if (!a.commandPolarityKnown && command.position.frame != CoordinateFrame::NATIVE)
            return Status(Err::INVALID_CONFIG, 0, "host polarity requires reconciliation");
        PositionRequest request = command.position; request.configurationGeneration = a.axis.generation;
        const Status status = preparePosition(request, a.axis, evidence.nativeKnown ? &evidence : nullptr, view.prepared);
        if (status) view.configuration = a.axis;
        return status;
    }
    if (pairHeld(a)) return Status(Err::INVALID_CONFIG, 0, "active target pair owns the axis");
    if (command.kind == Probe::AxisCommandKind::ORIGIN) {
        const Status status = setAxisOrigin(a.axis, command.value.numerator, evidence);
        if (status) {
            a.coordinateReference = evidence;
            a.coordinateReference.configurationGeneration = a.axis.generation;
            view.configuration = a.axis;
        }
        return status;
    }
    AxisConfig candidate = a.axis;
    const Status applied = applyAxisConfiguration(candidate, command);
    if (!applied) return applied;
    const Status status = configureAxis(a.axis, candidate, evidence, &a.coordinateReference);
    if (status) {
        if (command.field == Probe::AxisField::COMMAND_SCALE) {
            // The explicit axis API is authoritative for future simple moves.
            // Keep admitted/retained session settings unchanged.
            const auto& commandScale = a.axis.units.commandStepsPerMotorTurn;
            a.simple.desired.scaleKnown = commandScale.numerator != 0;
            a.simple.desired.stepsPerTurn = Rational(commandScale.numerator, commandScale.denominator);
        }
        if (command.field == Probe::AxisField::POLARITY) a.commandPolarityKnown = true;
        view.commandPolarityKnown = a.commandPolarityKnown;
        view.configuration = a.axis;
    }
    return status;
}
void snapshot(void* context, Probe::Snapshot& s) {
    App& a = *static_cast<App*>(context);
    s = Probe::Snapshot();
    s.staleAfterMs = a.options.observationMaxAgeMs;
    s.bindingGeneration = a.bindingGeneration;
    s.nowUs = nowUs(); s.stateCache = &a.stateCache; s.monitorState = a.monitorState;
    s.communicationKnown = a.communicationKnown;
    s.communicationTarget = a.communicationTarget;
    s.communicationEarliestUs = a.communicationEarliestUs;
    s.communicationLatestUs = a.communicationLatestUs;
    s.cachedIdentityId = a.identity.operationId; s.cachedIdentityAddress = a.identity.target.address;
    s.cachedIdentityGeneration = a.identity.target.generation;
    s.cachedConfigId = a.configuration.operationId; s.cachedConfigAddress = a.configuration.target.address;
    s.cachedConfigGeneration = a.configuration.target.generation;
    s.address = a.axis.target.address; s.probeAddress = a.address; s.baud = a.serial.activeKnown ? a.serial.active.baud : 0; s.responseTimeoutUs = a.serial.timing.responseTimeoutUs;
    s.serial = a.serial;
    RuntimeWitness::mark(RuntimeWitness::SNAPSHOT);
    s.previousRuntimeValid = RuntimeWitness::previous.magic == RuntimeWitness::MAGIC;
    s.previousRuntimeStage = RuntimeWitness::previous.stage;
    s.previousRuntimeUptimeMs = RuntimeWitness::previous.uptimeMs;
    s.previousRuntimeLoops = RuntimeWitness::previous.loops;
    s.previousRuntimeInputLines = RuntimeWitness::previous.inputLines;
    s.previousRuntimeOutputQueued = RuntimeWitness::previous.outputQueued;
    s.previousRuntimeOutputBlocked = RuntimeWitness::previous.outputBlocked;
    s.ownerWatchdog = OwnerWatchdog::subscribed;
    s.ownerWatchdogError = OwnerWatchdog::error;
    s.ownerWatchdogTimeoutMs = OwnerWatchdog::TIMEOUT_MS;
    s.resetReason = OwnerWatchdog::resetReason;
    s.usbStallCount = a.usbStall.count; s.usbStallNudges = a.usbStall.nudges;
    s.usbStallLongestUs = a.usbStall.longestUs; s.usbStallActive = a.usbStall.active;
    s.usbInterruptRaw = a.usbStall.sample.interruptRaw; s.usbInterruptEnable = a.usbStall.sample.interruptEnable;
    s.usbInFifoState = a.usbStall.sample.inFifoState; s.usbEndpoint = a.usbStall.sample.endpoint;
    s.usbConnected = a.usbStall.sample.connected;
    s.ownerCompletedLoops = OwnerWatchdog::completedLoops;
    s.ownerWatchdogFeedUs = OwnerWatchdog::lastFeedUs;
    s.replyGapUs = a.serial.timing.replyGapUs; s.gap15Us = a.serial.timing.runner.gap15Us; s.gap35Us = a.serial.timing.runner.gap35Us;
    s.uptimeMs = nowUs() / 1000; s.ready = platformReady && a.serial.activeKnown && !a.serial.blocked; s.timingQualified = false;
    s.writeResponseConfirmed = writeResponseConfirmed; s.axisReserved = axisReserved(a);
    s.busy = a.discovery.owned || a.owner.commissioningOwned() || a.owner.active() || a.owner.pending() ||
        a.owner.recovering() || lichuanReserved(a, 0) || reading(a) || acting(a);
    s.recoveryRequired = a.serial.blocked || a.owner.needsRecovery() || uart.needsRecovery();
    s.phase = a.runner.phase(); s.transport = a.runner.result().reason; s.transmitEnabled = a.runner.transmitEnabled();
    s.codecChecked = a.codecChecked; s.codec = a.codec; s.frameError = a.frameError;
    s.probeKnown = a.known; s.probeOk = a.ok; s.rawModel = a.model;
    s.modelKnown = a.modelKnown; s.modelAddress = a.modelAddress;
    s.modelOperationId = a.modelKnown ? a.modelOperationId : 0;
    s.ageMs = a.modelKnown && a.observedEarliestUs ? (nowUs() - a.observedEarliestUs) / 1000 : 0;
    s.observedEarliestUs = a.observedEarliestUs; s.observedLatestUs = a.observedLatestUs;
    s.deliveredUs = a.deliveredUs; s.recoveryGuardUntilUs = a.recoveryGuardUntilUs;
    s.operationId = a.latestOperationId; s.pending = a.owner.pending(); s.pendingCapacity = ORDINARY_PENDING; s.resultCapacity = REQUEST_CAPACITY + LC57_RECORDS + TL57_RECORDS;
    if (a.lc57Cache.operationId && a.lc57Cache.bindingGeneration == a.bindingGeneration &&
        a.lc57Cache.serialGeneration == a.serial.generation &&
        a.lc57Cache.configurationGeneration == lc57Generation(a, a.lc57Cache.address)) {
        s.lc57ProbeKnown = true;
        s.lc57ProbeResponsive = a.lc57Cache.responsive;
        s.lc57ProbeAddress = a.lc57Cache.address;
        s.lc57ProbeGeneration = a.lc57Cache.serialGeneration;
        s.lc57ProbeOperationId = a.lc57Cache.operationId;
        s.lc57SubdivisionKnown = a.lc57Cache.wordKnown;
        s.lc57Subdivision = a.lc57Cache.word;
    }
    if (a.tl57Cache.operationId && a.tl57Cache.bindingGeneration == a.bindingGeneration &&
        a.tl57Cache.serialGeneration == a.serial.generation &&
        a.tl57Cache.configurationGeneration == tl57Generation(a, a.tl57Cache.address)) {
        s.tl57ProbeKnown = true;
        s.tl57ProbeResponsive = a.tl57Cache.responsive;
        s.tl57ProbeAddress = a.tl57Cache.address;
        s.tl57ProbeGeneration = a.tl57Cache.serialGeneration;
        s.tl57ProbeOperationId = a.tl57Cache.operationId;
        s.tl57VersionKnown = a.tl57Cache.wordKnown;
        s.tl57Version = a.tl57Cache.word;
    }
    for (const auto& record : a.lc57) if (record.operationId) {
        if (record.settled) ++s.retained;
        else {
            ++s.reserved;
            if (!s.deadlineUs || record.deadlineUs < s.deadlineUs) s.deadlineUs = record.deadlineUs;
        }
    }
    for (const auto& record : a.tl57) if (record.operationId) {
        if (record.settled) ++s.retained;
        else {
            ++s.reserved;
            if (!s.deadlineUs || record.deadlineUs < s.deadlineUs) s.deadlineUs = record.deadlineUs;
        }
    }
    for (const auto& record : a.records) if (record.operationId && !record.monitored) {
        if (terminal(a, record)) ++s.retained; else ++s.reserved;
    }
    s.outputQueued = a.outputCount; s.outputBlocked = a.outputBlocked; s.outputShortWrites = a.outputShortWrites;
    s.inputBytes = a.inputBytes; s.inputLines = a.inputLines; s.stats = a.runner.stats();
    s.inputDropped = a.console.inputDropped();
    s.stopEvidenceOverwritten = a.stopEvidenceOverwritten;
    s.automaticRecoveryOperationId = a.recovery.automatic ? a.recovery.operationId : 0;
    RuntimeWitness::mark(RuntimeWitness::CAPTURE_STATS);
    s.timerCapture = uart.stats().timer;
    for (const auto& record : a.records) if (record.operationId && !terminal(a, record)) {
        if (!s.deadlineUs || record.deadlineUs < s.deadlineUs) s.deadlineUs = record.deadlineUs;
    }
    if (a.owner.recovering() && (!s.deadlineUs || a.recovery.deadlineUs < s.deadlineUs))
        s.deadlineUs = a.recovery.deadlineUs;
    if (a.discovery.owned && (!s.deadlineUs || a.discovery.deadlineUs < s.deadlineUs))
        s.deadlineUs = a.discovery.deadlineUs;
    const auto capture = uart.stats(); s.maxPollGapUs = capture.maxGapUs; s.captureFaults = capture.faults; s.rxErrors = capture.rxErrors;
    s.cacheOffSupported = Esp32S3Uart::CACHE_OFF_SUPPORTED;
    s.sampleGapLimitUs = capture.timer ? capture.sampleGapLimitUs : 0;
    s.sampleGapExceeded = capture.sampleGapExceeded;
    s.cacheInterrupted = capture.cacheInterrupted;
    s.rxErrorAtUs = capture.firstRxError.atUs;
    s.rxErrorBits = capture.firstRxError.bits;
    s.rxErrorGapUs = capture.firstRxError.gapUs;
    s.rxErrorFifoBytes = capture.firstRxError.fifoBytes;
    s.rxErrorPendingBytes = capture.firstRxError.pendingBytes;
    s.rxErrorDiscardedByte = capture.firstRxError.discardedByte;
    s.rxErrorTransmitting = capture.firstRxError.transmitting;
    s.memoryValid = true;
    RuntimeWitness::mark(RuntimeWitness::HEAP_STATS);
    s.internalFree = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s.internalMin = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s.internalLargest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s.psramFree = heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s.psramMin = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s.psramLargest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    RuntimeWitness::mark(RuntimeWitness::STACK_STATS);
    s.stackFreeBytes = uxTaskGetStackHighWaterMark(nullptr);
    RuntimeWitness::mark(RuntimeWitness::CONSOLE);
}
MotorControlRS::Status checkProbe(const Rtu::Expectation& e, const uint8_t* bytes, std::size_t size) {
    uint16_t model = 0; return MotorControlRS::ESS_RS::parseProbe(bytes, size, e.address, model);
}
// D8 experiment window: the ordinary ESS request check refuses it, so rebuild it
// with its own builder. The reply uses the ordinary checked FC03 parser.
bool checkExperimentRequest(const Rtu::Expectation& e, const Rtu::Request& r) {
    uint8_t built[MotorControlRS::ESS_RS::READ_REQUEST_LEN];
    return e.profile == MotorControlRS::DriveProfile::ESS_RS && e.function == 3 && r.bytes &&
        e.first == Probe::EXPERIMENT_FIRST && e.count == Probe::EXPERIMENT_WORDS &&
        MotorControlRS::ESS_RS::buildExperimentRead(e.address, e.first, e.count, built, sizeof(built)) == r.length &&
        r.replyLength == MotorControlRS::ESS_RS::expectedReadRegistersLen(e.count) && std::memcmp(built, r.bytes, r.length) == 0;
}
// Documented FC03 exception examples (function manual p11): the ordinary ESS
// request check refuses all three, so each is rebuilt with its own builder.
bool exceptionExample(const Rtu::Expectation& e, ESS::ExceptionRead& output) {
    for (const auto read : {ESS::ExceptionRead::EMPTY_ADDRESS, ESS::ExceptionRead::READ_COUNT, ESS::ExceptionRead::WRITE_ONLY}) {
        const auto window = ESS::exceptionReadWindow(read);
        if (e.first == window.start && e.count == window.count) { output = read; return true; }
    }
    return false;
}
bool checkExceptionRequest(const Rtu::Expectation& e, const Rtu::Request& r) {
    ESS::ExceptionRead read = ESS::ExceptionRead::EMPTY_ADDRESS; uint8_t built[ESS::READ_REQUEST_LEN];
    return e.profile == MotorControlRS::DriveProfile::ESS_RS && e.function == 3 && r.bytes && exceptionExample(e, read) &&
        ESS::buildExceptionRead(e.address, read, built, sizeof(built)) == r.length &&
        r.replyLength == ESS::expectedExceptionReadLen(read) && std::memcmp(built, r.bytes, r.length) == 0;
}
// A classified exception keeps the owner's DEVICE_REJECTED path and a classified
// normal reply is SUCCESS; neither needs recovery. Anything else interlocks the bus.
MotorControlRS::Status checkExceptionReply(const Rtu::Expectation& e, const uint8_t* bytes, std::size_t size) {
    ESS::ExceptionRead read = ESS::ExceptionRead::EMPTY_ADDRESS; ESS::ExceptionReadReply reply;
    if (!exceptionExample(e, read)) return MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG, 0, "not an exception example");
    const auto status = ESS::parseExceptionRead(bytes, size, e.address, read, reply);
    if (!status) return status;
    return reply.outcome == ESS::ExceptionReadOutcome::EXCEPTION ?
        MotorControlRS::Status(MotorControlRS::Err::EXCEPTION, reply.code, "device exception (raw code)") : MotorControlRS::Ok();
}
enum class FixedRead : uint8_t { PROBE, CAPTURE, EXPERIMENT, EXCEPTION };
Probe::Action startRead(void* context, uint32_t commandId, uint8_t address, uint32_t& operationId, FixedRead fixed,
                        ESS::ExceptionRead example = ESS::ExceptionRead::EMPTY_ADDRESS) {
    const bool captureRead = fixed == FixedRead::CAPTURE, experimentRead = fixed == FixedRead::EXPERIMENT;
    const bool exceptionRead = fixed == FixedRead::EXCEPTION;
    const auto window = ESS::exceptionReadWindow(example);
    if (exceptionRead && (!ESS::isValidAddress(address) || !window.count)) return Probe::Action::INVALID;
    App& a = *static_cast<App*>(context);
    if (lichuanReserved(a, address)) return Probe::Action::AXIS_CONFLICT;
    if (a.profileCandidate.view.pending || a.targetPair.view.pending) return Probe::Action::BUSY;
    if (a.owner.commissioningOwned() || a.discovery.owned || groupSequencing(a)) return Probe::Action::BUSY;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    const uint64_t sampled = uart.sample();
    if (a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (!a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    App::Record* record = freeRecord(a);
    if (!record) return Probe::Action::RESULTS_FULL;
    uint8_t bytes[8]; Rtu::BusRequest request;
    const uint16_t first = captureRead ? Probe::CAPTURE_FIRST : experimentRead ? Probe::EXPERIMENT_FIRST :
        exceptionRead ? window.start : 0;
    const uint16_t count = captureRead ? Probe::CAPTURE_WORDS : experimentRead ? Probe::EXPERIMENT_WORDS :
        exceptionRead ? window.count : 1;
    MotorControlRS::ReadTarget target; target.id = address; target.address = address; target.generation = a.bindingGeneration;
    request.wire.bytes = bytes;
    if (captureRead) request.wire.length = ESS::buildReadRegisters(address, first, count, bytes, sizeof(bytes));
    else if (experimentRead) request.wire.length = ESS::buildExperimentRead(address, first, count, bytes, sizeof(bytes));
    else if (exceptionRead) request.wire.length = ESS::buildExceptionRead(address, example, bytes, sizeof(bytes));
    else {
        MotorControlRS::ESS_RS::PreparedProbe prepared;
        if (!MotorControlRS::prepareProbe(prepared, MotorControlRS::DriveProfile::ESS_RS, target,
                a.nextOperationId, sampled, sampled + REQUEST_US, communicationTuple(a.serial.active))) return Probe::Action::INVALID;
        std::memcpy(bytes, prepared.bytes, prepared.length); request.wire.length = prepared.length;
    }
    // The 0x0020/32 example's normal reply is 69 bytes; BUS_RX_BYTES admits it.
    request.wire.replyLength = exceptionRead ? ESS::expectedExceptionReadLen(example) :
        MotorControlRS::ESS_RS::expectedReadRegistersLen(count);
    request.wire.responseTimeoutUs = a.serial.timing.responseTimeoutUs;
    request.wire.replyGapUs = a.serial.timing.replyGapUs;
    request.wire.deadlineUs = sampled + REQUEST_US;
    request.expected.address = address; request.expected.function = 3; request.expected.first = first; request.expected.count = count;
    request.expected.target = address; request.expected.targetGeneration = a.bindingGeneration;
    request.validator = Rtu::essValidator();
    if (experimentRead) request.validator.checkRequest = checkExperimentRequest;
    else if (exceptionRead) {
        request.validator.checkRequest = checkExceptionRequest; request.validator.checkReply = checkExceptionReply;
    } else if (!captureRead) request.validator.checkReply = checkProbe;
    Rtu::RequestId id;
    switch (a.owner.admit(request, sampled, id)) {
    case Rtu::BusAdmission::ACCEPTED: break;
    case Rtu::BusAdmission::QUEUE_FULL: return Probe::Action::QUEUE_FULL;
    case Rtu::BusAdmission::RESULTS_FULL: return Probe::Action::RESULTS_FULL;
    case Rtu::BusAdmission::IDS_EXHAUSTED: return Probe::Action::IDS_EXHAUSTED;
    default: return Probe::Action::FAILED;
    }
    record->serialTuple = a.serial.active; record->serialGeneration = a.serial.generation;
    record->operationId = a.nextOperationId++; record->commandId = commandId;
    record->bind(target, address == a.axis.target.address ? a.axis.generation : a.bindingGeneration, 0);
    record->requestId = id; operationId = a.latestOperationId = record->operationId;
    record->deadlineUs = request.wire.deadlineUs;
    record->kind = App::OperationKind::TRANSACTION; record->captureRead = captureRead;
    record->experimentRead = experimentRead;
    record->exceptionRead = exceptionRead ? static_cast<uint8_t>(example) : 0;
    return Probe::Action::OK;
}
Probe::Action probe(void* context, uint32_t commandId, uint8_t address, uint32_t& operationId) {
    return startRead(context, commandId, address, operationId, FixedRead::PROBE);
}
Probe::Action captureRead(void* context, uint32_t commandId, uint8_t address, uint32_t& operationId) {
    return startRead(context, commandId, address, operationId, FixedRead::CAPTURE);
}
// D8 experiment (wired bench 15 T14): one explicit read of 0x003B/2 through the
// ordinary owner. Access evidence only; no model refresh, retry or write.
Probe::Action experimentRead(void* context, uint32_t commandId, uint8_t address, uint32_t& operationId) {
    return startRead(context, commandId, address, operationId, FixedRead::EXPERIMENT);
}
// The console `read exception` command calls submitExceptionRead, then owns the result.
Probe::Action consoleExceptionRead(void* context, uint32_t commandId, uint8_t address, ESS::ExceptionRead example,
                                   uint32_t& operationId) {
    const auto admitted = submitExceptionRead(address, example, operationId);
    if (!admitted) return admitted.detail ? static_cast<Probe::Action>(admitted.detail) : Probe::Action::FAILED;
    auto* record = findRecord(*static_cast<App*>(context), operationId);
    record->commandId = commandId; record->programmaticRead = false;
    return Probe::Action::OK;
}
// Multi-drive 01 bench fixture: exactly these reviewed address-0 FC06 frames.
// It is not a production API, a raw-frame command or a wider isValidAddress.
// No reply is accepted as confirmation. Each drive needs separate unicast
// checks; received bytes fault the trial. Nothing resends a broadcast.
constexpr uint32_t BROADCAST_WINDOW_US = 200000;
constexpr std::size_t BROADCAST_FRAME_COUNT = 5;
const uint8_t BROADCAST_FRAMES[BROADCAST_FRAME_COUNT][8] = {
    {0x00, 0x06, 0x00, 0x21, 0x01, 0x2C, 0xD8, 0x5C}, // 0x0021 acceleration time = 300 ms
    {0x00, 0x06, 0x00, 0x21, 0x01, 0x2D, 0x19, 0x9C}, // 0x0021 acceleration time = 301 ms
    {0x00, 0x06, 0x00, 0x27, 0x00, 0x01, 0xF9, 0xD0}, // 0x0027 relative position start
    {0x00, 0x06, 0x00, 0x27, 0x01, 0x00, 0x39, 0x80}, // 0x0027 stop normal
    {0x00, 0x06, 0x00, 0x27, 0x02, 0x00, 0x39, 0x70}, // 0x0027 stop fast
};
#if MOTORCONTROLRS_LOAD_FIXTURE
bool listedBroadcast(const Rtu::Expectation& e, const Rtu::Request& r) {
    if (e.address != 0 || e.function != 6 || e.count != 1 || !r.bytes || r.length != 8 || r.replyLength ||
        r.silenceUs != BROADCAST_WINDOW_US) return false;
    for (const auto& frame : BROADCAST_FRAMES)
        if (std::memcmp(r.bytes, frame, sizeof(frame)) == 0)
            return e.first == static_cast<uint16_t>(frame[2] << 8 | frame[3]) &&
                e.value == static_cast<uint16_t>(frame[4] << 8 | frame[5]);
    return false;
}
MotorControlRS::Status noBroadcastReply(const Rtu::Expectation&, const uint8_t*, std::size_t) {
    return MotorControlRS::Status(MotorControlRS::Err::FRAME_ERROR, 0, "broadcast has no reply");
}
// Bench route back for a drive whose replies are unreadable at the active tuple
// (owner session 2, 5 Dec 2026: drive 2 saved at 38400 answered corrupted). One
// checked-built unicast frame, sent once; every byte of its window is unread
// evidence. Nothing confirms it: a checked read at the intended tuple does.
bool buildUnread(Probe::BroadcastFrame frame, uint8_t address, uint8_t (&output)[8]) {
    switch (frame) {
    case Probe::BroadcastFrame::UNREAD_PROBE:
        return ESS::buildReadRegisters(address, 0, 1, output, sizeof(output)) == sizeof(output);
    case Probe::BroadcastFrame::UNREAD_BAUD_115200:
        return ESS::buildWriteSingleRegister(address, ESS::Registers::BAUD_RATE, 0, output, sizeof(output)) == sizeof(output);
    case Probe::BroadcastFrame::UNREAD_SAVE:
        return ESS::buildWriteSingleRegister(address, ESS::Registers::AUXILIARY_COMMAND,
            static_cast<uint16_t>(ESS::AuxiliaryCommand::SAVE_PARAMETERS), output, sizeof(output)) == sizeof(output);
    default: return false;
    }
}
Probe::BroadcastFrame unreadKind(const Rtu::Expectation& e) {
    if (e.function == 3 && e.first == 0 && e.count == 1) return Probe::BroadcastFrame::UNREAD_PROBE;
    if (e.function == 6 && e.count == 1 && e.first == ESS::Registers::BAUD_RATE && e.value == 0)
        return Probe::BroadcastFrame::UNREAD_BAUD_115200;
    if (e.function == 6 && e.count == 1 && e.first == ESS::Registers::AUXILIARY_COMMAND &&
        e.value == static_cast<uint16_t>(ESS::AuxiliaryCommand::SAVE_PARAMETERS)) return Probe::BroadcastFrame::UNREAD_SAVE;
    return Probe::BroadcastFrame::ACCEL_300;
}
bool listedUnread(const Rtu::Expectation& e, const Rtu::Request& r) {
    uint8_t frame[8];
    const auto kind = unreadKind(e);
    return Probe::unreadFrame(kind) && e.address >= 1 && e.address <= 247 && r.bytes && r.length == sizeof(frame) &&
        !r.replyLength && r.silenceUs == BROADCAST_WINDOW_US && buildUnread(kind, e.address, frame) &&
        std::memcmp(r.bytes, frame, sizeof(frame)) == 0;
}
MotorControlRS::Status noUnreadReply(const Rtu::Expectation&, const uint8_t*, std::size_t) {
    return MotorControlRS::Status(MotorControlRS::Err::FRAME_ERROR, 0, "unread frame has no checked reply");
}
Probe::Action startBroadcast(App& a, uint32_t commandId, Probe::BroadcastFrame frame, uint8_t address, uint32_t& operationId) {
    if (lichuanReserved(a, 0)) return Probe::Action::AXIS_CONFLICT;
    const auto index = static_cast<std::size_t>(frame);
    const bool unread = Probe::unreadFrame(frame);
    if (unread ? index > static_cast<std::size_t>(Probe::BroadcastFrame::UNREAD_SAVE) || address < 1 || address > 247 :
        index >= BROADCAST_FRAME_COUNT || address != 0) return Probe::Action::INVALID;
    const bool stop = frame == Probe::BroadcastFrame::STOP_NORMAL || frame == Probe::BroadcastFrame::STOP_FAST;
    if (a.owner.commissioningOwned() || a.discovery.owned) return Probe::Action::BUSY;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    const uint64_t now = uart.sample();
    if (a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (!a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    // A stop passes a unicast move's axis reservation, as urgent stops do. It
    // uses ordinary capacity, so the urgent unicast stop stays available. A
    // write or start needs an idle host: no work, reservation or monitor.
    if (!stop && (a.owner.active() || a.owner.pending() || axisReserved(a) || acting(a) || reading(a) || groupSequencing(a) ||
        a.monitorState.settings.enabled || a.motionProfile.view.pending || a.persistenceCapture ||
        a.persistenceRequest.owner || a.persistenceReadRequest.owner || a.commissioningRequest.owner))
        return Probe::Action::BUSY;
    App::Record* record = freeRecord(a);
    if (!record) return Probe::Action::RESULTS_FULL;
    if (unread && !buildUnread(frame, address, record->unreadTx)) return Probe::Action::INVALID;
    const uint8_t* bytes = unread ? record->unreadTx : BROADCAST_FRAMES[index];
    Rtu::BusRequest request;
    request.wire.bytes = bytes; request.wire.length = 8;
    request.wire.silenceUs = BROADCAST_WINDOW_US;
    request.wire.deadlineUs = now + BROADCAST_WINDOW_US + REQUEST_US;
    request.expected.address = address; request.expected.function = bytes[1]; request.expected.count = 1;
    request.expected.first = static_cast<uint16_t>(bytes[2] << 8 | bytes[3]);
    if (bytes[1] == 6) request.expected.value = static_cast<uint16_t>(bytes[4] << 8 | bytes[5]);
    request.expected.targetGeneration = a.bindingGeneration;
    request.validator.checkRequest = unread ? listedUnread : listedBroadcast;
    request.validator.checkReply = unread ? noUnreadReply : noBroadcastReply;
    Rtu::RequestId id;
    switch (a.owner.admit(request, now, id)) {
    case Rtu::BusAdmission::ACCEPTED: break;
    case Rtu::BusAdmission::QUEUE_FULL: return Probe::Action::QUEUE_FULL;
    case Rtu::BusAdmission::RESULTS_FULL: return Probe::Action::RESULTS_FULL;
    case Rtu::BusAdmission::IDS_EXHAUSTED: return Probe::Action::IDS_EXHAUSTED;
    default: return Probe::Action::FAILED;
    }
    if (stop && a.targetPair.view.pending) cancelTargetPair(a, now);
    record->serialTuple = a.serial.active; record->serialGeneration = a.serial.generation;
    record->operationId = a.nextOperationId++; record->commandId = commandId;
    MotorControlRS::ReadTarget broadcastTarget; broadcastTarget.generation = a.bindingGeneration; broadcastTarget.address = address;
    record->bind(broadcastTarget, 0, 0);
    record->requestId = id; operationId = a.latestOperationId = record->operationId;
    record->deadlineUs = request.wire.deadlineUs;
    record->kind = App::OperationKind::TRANSACTION; record->broadcastFrame = static_cast<uint8_t>(index + 1);
    return Probe::Action::OK;
}
Probe::Action broadcast(void* context, uint32_t commandId, Probe::BroadcastFrame frame, uint8_t address, uint32_t& operationId) {
    return startBroadcast(*static_cast<App*>(context), commandId, frame, address, operationId);
}
#endif
Rtu::BusAdmission admitStep(App& a, App::Record& record, uint64_t sampled) {
    ESS::PreparedRead prepared;
    if (!ESS::nextRead(record.read, sampled, prepared)) return Rtu::BusAdmission::EXPIRED;
    Rtu::BusRequest request;
    request.wire.bytes = prepared.bytes; request.wire.length = prepared.length;
    request.wire.replyLength = ESS::expectedReadRegistersLen(prepared.count);
    request.wire.responseTimeoutUs = a.serial.timing.responseTimeoutUs; request.wire.replyGapUs = a.serial.timing.replyGapUs;
    request.wire.deadlineUs = prepared.deadlineUs;
    request.expected.address = prepared.target.address; request.expected.function = 3;
    request.expected.target = prepared.target.id; request.expected.targetGeneration = prepared.target.generation;
    request.expected.first = prepared.first; request.expected.count = prepared.count;
    request.validator = Rtu::essValidator();
    const auto admitted = a.owner.admit(request, sampled, record.requestId);
    if (admitted == Rtu::BusAdmission::ACCEPTED && record.read.kind == ESS::ReadKind::STATE) {
        auto* member = record.groupChild ? groupMember(a, record.read.target.address) : nullptr;
        // The one state request carries every block.
        for (uint8_t block = 0; block < ESS::STATE_BLOCK_COUNT; ++block) {
            if (!record.groupChild) Probe::stateAttempt(a.stateCache, record.read.target, record.read.operationId, block, sampled);
            else if (member && Probe::sameTarget(member->axis.target, record.read.target))
                Probe::stateAttempt(member->state, record.read.target, record.read.operationId, block, sampled);
        }
    }
    return admitted;
}
Probe::Action startTypedRead(void* context, uint32_t commandId, uint8_t address, ESS::ReadKind kind,
                             uint32_t& operationId, bool monitored) {
    App& a = *static_cast<App*>(context);
    if (lichuanReserved(a, address)) return Probe::Action::AXIS_CONFLICT;
    if (a.profileCandidate.view.pending || a.targetPair.view.pending) return Probe::Action::BUSY;
    if (a.owner.commissioningOwned() || a.discovery.owned || groupSequencing(a)) return Probe::Action::BUSY;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    const uint64_t sampled = uart.sample();
    if (a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (!a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    if ((kind == ESS::ReadKind::VELOCITY_PARAMETERS || kind == ESS::ReadKind::HOMING_PARAMETERS) &&
        address != a.axis.target.address)
        return Probe::Action::INVALID;
    App::Record* record = nullptr;
    if (monitored) {
        if (!a.records[REQUEST_CAPACITY].operationId) record = &a.records[REQUEST_CAPACITY];
    } else for (std::size_t i = 0; i < REQUEST_CAPACITY; ++i)
        if (!a.records[i].operationId) { record = &a.records[i]; break; }
    if (!record) return Probe::Action::RESULTS_FULL;
    MotorControlRS::ReadTarget target; target.id = address; target.address = address; target.generation = a.bindingGeneration;
    const auto serial = communicationTuple(a.serial.active);
    const auto* configuration = a.configuration.operationId && Probe::sameTarget(a.configuration.target, target) ?
        &a.configuration : nullptr;
    const auto prepared = kind == ESS::ReadKind::IDENTITY ?
        ESS::prepareIdentity(record->read, target, a.nextOperationId, sampled, sampled + REQUEST_US, serial) :
        kind == ESS::ReadKind::HOMING_PARAMETERS ?
        ESS::prepareHomingParameters(record->read, target, a.nextOperationId, a.axis.generation,
            sampled, sampled + REQUEST_US, serial) : kind == ESS::ReadKind::VELOCITY_PARAMETERS ?
        ESS::prepareVelocityParameters(record->read, target, a.nextOperationId, a.axis.generation,
            sampled, sampled + REQUEST_US, serial) : kind == ESS::ReadKind::STATE ?
        ESS::prepareState(record->read, target, a.nextOperationId, sampled, sampled + REQUEST_US, serial, configuration) :
        ESS::prepareConfig(record->read, target, a.nextOperationId, sampled, sampled + REQUEST_US, serial,
            address == a.axis.target.address ? a.inputWiring : nullptr);
    if (!prepared || (kind != ESS::ReadKind::IDENTITY && kind != ESS::ReadKind::CONFIG &&
        kind != ESS::ReadKind::STATE && kind != ESS::ReadKind::VELOCITY_PARAMETERS && kind != ESS::ReadKind::HOMING_PARAMETERS)) {
        clearRecord(*record); return Probe::Action::INVALID;
    }
    const auto admitted = admitStep(a, *record, sampled);
    if (admitted != Rtu::BusAdmission::ACCEPTED) {
        clearRecord(*record);
        return admitted == Rtu::BusAdmission::QUEUE_FULL ? Probe::Action::QUEUE_FULL :
            admitted == Rtu::BusAdmission::RESULTS_FULL ? Probe::Action::RESULTS_FULL : Probe::Action::FAILED;
    }
    record->serialTuple = a.serial.active; record->serialGeneration = a.serial.generation;
    record->operationId = a.nextOperationId++; record->commandId = commandId;
    record->bind(target, a.axis.generation, address == a.axis.target.address ? a.axis.generation : 0);
    record->deadlineUs = record->read.deadlineUs; record->kind = App::OperationKind::TYPED_READ;
    record->monitored = monitored; operationId = record->operationId;
    if (!monitored) a.latestOperationId = operationId;
    return Probe::Action::OK;
}
// A console route maps the export's refusal detail back to its Probe::Action.
Probe::Action consoleResult(const MotorControlRS::Status& admitted) {
    return admitted ? Probe::Action::OK : admitted.detail ? static_cast<Probe::Action>(admitted.detail) : Probe::Action::FAILED;
}
// The console read commands call submitRead, then own the result.
Probe::Action typedRead(void* context, uint32_t commandId, uint8_t address, ESS::ReadKind kind, uint32_t& operationId) {
    const auto admitted = submitRead(address, kind, operationId);
    if (!admitted) return consoleResult(admitted);
    auto* record = findRecord(*static_cast<App*>(context), operationId);
    record->commandId = commandId; record->programmaticRead = false;
    return Probe::Action::OK;
}
MotorControlRS::ActionEvent actionEvent(const App::Record& record, ReadEventKind kind) {
    MotorControlRS::ActionEvent event;
    switch (record.kind) {
    case App::OperationKind::HOME: event.transport.target = record.home.target; event.transport.step = record.home.step; break;
    case App::OperationKind::DRIVER: event.transport.target = record.driver.target; event.transport.step = record.driver.step; break;
    case App::OperationKind::VELOCITY:
        event.transport.target = record.velocity.phase == ESS::VelocityPhase::STOPPING ?
            record.velocity.stop.target : record.velocity.target;
        event.transport.step = record.velocity.step; break;
    case App::OperationKind::MOVE: event.transport.target = record.move.target; event.transport.step = record.move.step; break;
    case App::OperationKind::ACTION: event.transport.target = record.action.target; event.transport.step = record.action.step; break;
    case App::OperationKind::EMPTY: case App::OperationKind::TRANSACTION: case App::OperationKind::TYPED_READ: break;
    }
    event.transport.operationId = record.operationId;
    event.transport.kind = kind;
    return event;
}
// Copy the owner's borrowed transport evidence consistently. Callers retain
// their operation/step correlation and choose their own terminal-event and
// response-source policies; the typed parser still validates the frame.
void copyCompletion(MotorControlRS::ReadEvent& event, const Rtu::Completion& result) {
    event.target.id = result.expected.target;
    event.target.address = result.expected.address;
    event.target.generation = result.expected.targetGeneration;
    event.txAccepted = result.transport.txAccepted;
    event.executionUnknown = result.executionUnknown;
    event.transportDetail = static_cast<int32_t>(result.transport.reason);
    event.frame = result.transport.rxLength ? result.raw : nullptr;
    event.length = result.transport.rxLength;
    event.qualified = event.kind == ReadEventKind::FRAME && result.transport.closureQualified;
    event.earliestUs = event.qualified ? result.transport.closureEarliestUs : 0;
    event.latestUs = event.qualified ? result.transport.closureLatestUs : 0;
}
// The bus request of one prepared ESS step (action, move, velocity, home,
// driver or communication). The caller passes the step's function and count.
template <typename Work>
Rtu::BusRequest essStepRequest(const App& a, const Work& work, uint8_t function, uint16_t count) {
    Rtu::BusRequest request;
    request.wire.bytes = work.bytes; request.wire.length = work.length;
    request.wire.replyLength = work.write ? ESS::WRITE_RESPONSE_LEN : ESS::expectedReadRegistersLen(work.count);
    request.wire.responseTimeoutUs = a.serial.timing.responseTimeoutUs; request.wire.replyGapUs = a.serial.timing.replyGapUs;
    request.wire.deadlineUs = work.deadlineUs;
    request.expected.address = work.target.address; request.expected.function = function;
    request.expected.target = work.target.id; request.expected.targetGeneration = work.target.generation;
    request.expected.first = work.reg; request.expected.count = count;
    request.expected.value = work.value; request.validator = Rtu::essValidator();
    return request;
}
Rtu::BusAdmission admitActionStep(App& a, App::Record& record, const ESS::PreparedAction& prepared, uint64_t now) {
    const auto request = essStepRequest(a, prepared, prepared.write ? 6 : 3, prepared.write ? 1 : prepared.count);
    return record.action.request.kind == MotorControlRS::ActionKind::STOP ?
        a.owner.admitUrgent(request, now, record.requestId) : a.owner.admit(request, now, record.requestId);
}
// HW-15: actions whose accepted bytes start the configured enable wait. Wired bench 16
// A3 (drive 4, 0x4EEA/0x0029): alarm-clear re-enables the drive; starts sent
// 0.59 s after the clear's acknowledgement were ignored 3 of 3 times (no
// RUNNING, no position change), starts from 0.91 s were acted on.
bool startsEnableWait(const App::Record& record) {
    return record.kind == App::OperationKind::ACTION &&
        (record.action.request.kind == MotorControlRS::ActionKind::ENABLE ||
         record.action.request.kind == MotorControlRS::ActionKind::CLEAR_ALARM);
}
bool enableSettling(const App& a, uint8_t address, uint64_t now) {
    return ESS::isValidAddress(address) && now < a.enableWaits[address].untilUs;
}
// Standalone 18 G2: a move, velocity or home refused in that window names it.
Probe::Action settlingRefusal(App& a, uint8_t address) {
    a.settingsRefusal = Probe::SettingsRefusal();
    a.settingsRefusal.address = address;
    a.settingsRefusal.reason = "enable_settling"; a.settingsRefusal.purpose = "motion"; a.settingsRefusal.readFirst = "none";
    return Probe::Action::BUSY;
}
// The pair reads high bits set below zero; the move sequence decodes it the same way.
// Beyond the +/-0x0FFFFFFF target range (function manual p70) it is no usable zero.
bool signedFeedback(uint32_t raw, int64_t& native) {
    native = raw > INT32_MAX ? static_cast<int64_t>(raw) - (int64_t(1) << 32) : static_cast<int64_t>(raw);
    return native >= -0x0FFFFFFF && native <= 0x0FFFFFFF;
}
#include "IoQualificationApp.h"
#include "SoftLimitApp.h"
#include "MotionReadinessApp.h"
#include "MotionProfileApp.h"
#include "VelocityLimitsApp.h"
#include "PositionLimitsApp.h"
#include "SettingCandidatesApp.h"
void cancelSimplePreparation(App&, uint8_t, uint64_t);
void cancelPositionStages(App&, uint8_t, uint64_t);
void cancelParameterWrite(App&, uint8_t, uint64_t);
void rememberParameterSnapshot(App&, bool home, uint32_t operationId, const MotorControlRS::ReadTarget&,
                               uint32_t serialGeneration, const uint16_t* words, uint8_t count);
void settleParameterWrite(App&, Probe::ParameterWriteKind, uint8_t address, uint64_t attemptedUs);

bool confirmedStop(const App::Record& record) {
    using namespace MotorControlRS;
    return record.action.state == ActionState::SUCCEEDED &&
        record.action.execution == ActionExecution::ACKNOWLEDGED &&
        record.action.completion == ActionCompletion::OBSERVED;
}
// Stop storage never depends on ordinary capacity. The next explicit stop first
// acknowledges a delivered confirmed stop, then uses a free slot, then overwrites
// the oldest delivered failed stop (counted). A running or undelivered stop stays.
// The selected-address pool and the group pool follow the same rule.
App::Record* availableStopRecord(App& a, std::size_t first, std::size_t count) {
    App::Record* available = nullptr;
    App::Record* oldest = nullptr;
    App::Record* confirmed = nullptr;
    for (std::size_t i = first; i < first + count; ++i) {
        App::Record& candidate = a.records[i];
        if (!candidate.operationId) { if (!available) available = &candidate; continue; }
        if (resultPending(a, candidate) || !candidate.delivered) continue;
        if (confirmedStop(candidate)) {
            if (!confirmed || candidate.operationId < confirmed->operationId) confirmed = &candidate;
            continue;
        }
        if (!oldest || candidate.operationId < oldest->operationId) oldest = &candidate;
    }
    return confirmed ? confirmed : available ? available : oldest;
}
App::Record* stopRecord(App& a, bool group = false, uint8_t address = 0,
                      MotorControlRS::StopBehavior behavior = MotorControlRS::StopBehavior::UNSPECIFIED) {
    if (group) return availableStopRecord(a, GROUP_STOP_FIRST, GROUP_STOP_RECORDS);
    // One undelivered escalation per address leaves the other reserve usable.
    for (std::size_t i = STOP_ESCALATION_FIRST; i < GROUP_STOP_FIRST; ++i)
        if (a.records[i].operationId && a.records[i].address == address &&
            (resultPending(a, a.records[i]) || !a.records[i].delivered)) return nullptr;
    if (auto* primary = availableStopRecord(a, REQUEST_CAPACITY + 1, STOP_RECORDS)) return primary;
    if (behavior != MotorControlRS::StopBehavior::DIRECT) return nullptr;
    for (std::size_t i = REQUEST_CAPACITY + 1; i < STOP_ESCALATION_FIRST; ++i)
        if (a.records[i].operationId && a.records[i].address == address &&
            a.records[i].action.request.stop.behavior == MotorControlRS::StopBehavior::CONFIGURED_DECELERATION)
            return availableStopRecord(a, STOP_ESCALATION_FIRST, STOP_ESCALATIONS);
    return nullptr;
}
bool failedTransmittedStop(App& a, uint32_t id) {
    const auto* record = findRecord(a, id);
    return record && record->kind == App::OperationKind::ACTION && !record->groupChild &&
        record->action.request.kind == MotorControlRS::ActionKind::STOP &&
        record->action.state == MotorControlRS::ActionState::FAILED &&
        (record->action.execution == MotorControlRS::ActionExecution::UNKNOWN ||
         record->action.execution == MotorControlRS::ActionExecution::ACKNOWLEDGED) &&
        record->action.completion == MotorControlRS::ActionCompletion::NOT_OBSERVED &&
        (a.actionConflicts[record->address / 8] & (1U << (record->address % 8))) &&
        record->action.writeEvidence.txAccepted != 0 && record->address == a.axis.target.address &&
        sameTuple(record->serialTuple, a.serial.active);
}
bool releaseFactsValid(const App& a, const ReleaseAfterStopPrerequisites& facts, uint64_t now) {
    return facts.target.id == a.axis.target.id && facts.target.address == a.axis.target.address &&
        facts.target.generation == a.bindingGeneration && facts.configurationGeneration == a.axis.generation &&
        facts.configurationGeneration && MotorControlRS::evidenceAgeValid(facts.qualifiedUs, now, a.observationAgeUs()) &&
        facts.mechanicsPermitRelease && facts.externalTriggersInhibited;
}
bool positionClearQualificationValid(const App& a) {
    const auto& p = a.positionClearQualification;
    return p.semanticsQualified && p.target.id && a.axis.generation &&
        Probe::sameTarget(p.target, a.axis.target) && p.target.generation == a.bindingGeneration &&
        p.configurationGeneration == a.axis.generation;
}
bool positionClearReadiness(const App& a, uint8_t address, uint64_t now) {
    const auto& motion = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
    return a.axis.target.address == address && Probe::fresh(motion, a.axis.target, now, a.observationAgeUs()) &&
        !motion.value.running && !motion.value.released && !motion.value.rawAlarm && !motion.value.alarmFlag;
}
void noteActionConflict(App& a, uint8_t address, bool move = false) {
    a.actionConflicts[address / 8] |= static_cast<uint8_t>(1U << (address % 8));
    if (move) a.moveConflicts[address / 8] |= static_cast<uint8_t>(1U << (address % 8));
    a.actionConflictUs[address] = uart.sample();
}
// Motion word 28: RUNNING, ALARM and RELEASED, no other bit (wired bench 15 F3).
constexpr uint16_t ALARM_LATCHED_MOTION = 0x1C;
// The state wired bench 15 and 16 G1 saw after alarm 5 latched mid-move, on the
// selected axis, entirely after the conflict was set: a fresh motion block with
// alarm 5 and motion word 28, a fresh feedback sample at speed 0 and the
// previous feedback sample (also after the conflict, also fresh) at the same
// position. The open conflict must include an uncertain finite move; one left
// only by failed stops or other actions is not admitted (wired bench 20 F1).
bool alarmClearWitness(const App& a, uint8_t address, uint64_t now) {
    if (address != a.axis.target.address || !(a.moveConflicts[address / 8] & (1U << (address % 8)))) return false;
    const uint64_t since = a.actionConflictUs[address], maxAge = a.observationAgeUs();
    const auto& motion = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
    const auto& feedback = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::FEEDBACK)];
    const auto& earlier = a.previousFeedback;
    return Probe::fresh(motion, a.axis.target, now, maxAge) && Probe::fresh(feedback, a.axis.target, now, maxAge) &&
        Probe::fresh(earlier, a.axis.target, now, maxAge) && motion.observedEarliestUs > since &&
        earlier.observedEarliestUs > since && earlier.observedEarliestUs < feedback.observedEarliestUs &&
        motion.value.rawAlarm == static_cast<uint16_t>(ESS::AlarmCode::POSITION_TOLERANCE) &&
        motion.value.rawMotion == ALARM_LATCHED_MOTION &&
        !feedback.value.rawSpeed && feedback.value.rawPositionWords[0] == earlier.value.rawPositionWords[0] &&
        feedback.value.rawPositionWords[1] == earlier.value.rawPositionWords[1];
}
// D21 (owner, 14 December 2026): the configured addresses are the selected
// axis, a `group set` member and an address listed in the applied board table.
// A stop to one of them is admitted without a checked reply since the last
// selection change or restart. It is never replayed; its own checked polls or
// a later checked read decide its outcome.
bool configuredAddress(const App& a, uint8_t address) {
    return address == a.axis.target.address || groupMember(a, address) || a.boardDeclaration(address).listed;
}
// A declared group member is a stop target even when its readiness facts are stale.
Probe::Action startActionIn(App& a, uint32_t commandId, uint8_t address,
                            const MotorControlRS::ActionRequest& request, uint32_t& operationId, bool groupStop,
                            uint32_t failedStopId = 0, const ReleaseAfterStopPrerequisites* releaseFacts = nullptr,
                            uint32_t reservedId = 0) {
    using namespace MotorControlRS;
    // A stop request first releases every bench output that could hold or
    // retrigger a wired input, even if the stop itself is then refused.
    if (request.kind == ActionKind::STOP && a.options.benchIo)
        a.options.benchIo->quiesce(BenchIo::OffReason::STOP);
    if (!groupStop) a.settingsRefusal = Probe::SettingsRefusal();
    if (lichuanReserved(a, address)) return Probe::Action::AXIS_CONFLICT;
    const bool scanStop = a.discovery.owned && request.kind == ActionKind::STOP &&
        address == a.discovery.originalTarget.address;
    if (a.owner.commissioningOwned() || (a.discovery.owned && !scanStop)) return Probe::Action::BUSY;
    if (scanStop && a.discovery.phase == Probe::DiscoveryPhase::INTERLOCK) return Probe::Action::RECOVERY_REQUIRED;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    if (!reservedId && !a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    if (reservedId && (!groupStop || request.kind != ActionKind::STOP)) return Probe::Action::INVALID;
    const uint32_t actionId = reservedId ? reservedId : a.nextOperationId;
    const uint64_t now = uart.sample();
    const bool stop = request.kind == ActionKind::STOP;
    if (releaseFacts && (request.kind != ActionKind::RELEASE || !failedTransmittedStop(a, failedStopId) ||
        !releaseFactsValid(a, *releaseFacts, now))) return Probe::Action::QUALIFICATION_REQUIRED;
    if (groupStop && (!stop || scanStop || !groupMember(a, address))) return Probe::Action::INVALID;
    if (!stop && groupSequencing(a)) return Probe::Action::BUSY;
    // Wired bench 07 (R3, 0x4EEA/0x0029): an acknowledged enable left the drive
    // released for as long as an assigned release input (function 4) was active,
    // and the drive re-enabled by itself when the input went inactive. Enable is
    // therefore refused before TX while a fresh input status shows that input
    // active; with no fresh input status it is admitted as before. A stop is
    // never refused by an input; stop (5) and emergency-stop (6) inputs do not
    // keep the drive released and do not refuse an enable.
    if (request.kind == ActionKind::ENABLE && !groupStop) {
        const auto* member = address == a.axis.target.address ? nullptr : groupMember(a, address);
        if (address == a.axis.target.address || member) {
            const auto facts = member ? memberFacts(a, *member, nullptr) : selectedFacts(a);
            const auto checked = stopInputs(facts, now);
            if (checked.result == StopInputs::RELEASE_ACTIVE) { noteStopInputRefusal(a, checked); return Probe::Action::UNAVAILABLE; }
        }
    }
    ActionRequest admittedRequest = request;
    uint64_t deadline = now + REQUEST_US + (stop ? STOP_RECOVERY_US : 0);
    ActionOptions actionOptions;
    if (stop && request.stop.behavior == StopBehavior::CONFIGURED_DECELERATION) {
        // ESS permits a 2000-ms native deceleration. Observe that ramp plus
        // request/settlement margin; the short generic action policy can end
        // before a valid stop finishes. This bounds observation, not the wire
        // response timeout, and never delays or repeats the priority stop write.
        deadline = now + NORMAL_STOP_US + STOP_RECOVERY_US;
        actionOptions.pollIntervalUs = NORMAL_STOP_POLL_US;
        actionOptions.maxPolls = ESS::ACTION_MAX_POLLS;
    }
    if (request.kind == ActionKind::RELEASE) {
        // Wired bench 06 (O8): with output function 5 (brake) assigned, drive 4
        // (0x4EEA/0x0029) reported RELEASED 1.33-1.34 s after an acknowledged
        // release, and at the first poll without it. Observe a release as long
        // as a configured stop. This bounds observation only; the release write
        // is never delayed or repeated.
        deadline = now + NORMAL_STOP_US;
        actionOptions.pollIntervalUs = NORMAL_STOP_POLL_US;
        actionOptions.maxPolls = ESS::ACTION_MAX_POLLS;
    }
    if (request.kind == ActionKind::CLEAR_POSITION) {
        if (request.devicePosition != 0) return Probe::Action::UNSUPPORTED;
        if (!positionClearQualificationValid(a)) return Probe::Action::QUALIFICATION_REQUIRED;
        const auto& motion = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
        const uint64_t age = a.observationAgeUs();
        if (address != a.axis.target.address) { // Standalone 18 G2: name it.
            a.settingsRefusal.reason = "not_selected"; a.settingsRefusal.purpose = "action";
            a.settingsRefusal.readFirst = "useaddr";
            return Probe::Action::UNAVAILABLE;
        }
        if (!positionClearReadiness(a, address, now)) return Probe::Action::UNAVAILABLE;
        const uint64_t readinessEnd = evidenceAgeDeadline(motion.observedEarliestUs, age);
        if (readinessEnd <= now) return Probe::Action::UNAVAILABLE;
        if (readinessEnd < deadline) deadline = readinessEnd;
        admittedRequest.positionClearQualified = true;
    }
    ReadTarget target; target.id = address; target.address = address; target.generation = a.bindingGeneration;
    ESS::ActionContext preparedContext;
    const Status prepared = ESS::prepareAction(preparedContext, target, actionId, admittedRequest, now, deadline, actionOptions);
    if (!prepared) return prepared.code == Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID;
    // Ordinary stops may wait for one recovery. Discovery owns its tuple and
    // must first complete its explicit recovery/restoration contract.
    const bool faulted = a.owner.needsRecovery() || uart.needsRecovery();
    if (faulted && (!stop || scanStop)) return Probe::Action::RECOVERY_REQUIRED;
    // D21: a stop to a configured address needs no checked reply since the
    // last selection change or restart; every other action does.
    const bool configuredStop = stop && !scanStop && (groupStop || configuredAddress(a, address));
    if (!(a.knownTargets[address / 8] & (1U << (address % 8))) && !configuredStop &&
        !(scanStop && a.discoveryOriginalKnown)) return Probe::Action::UNAVAILABLE;
    // Wired bench 15: alarm 5 latched during a move left motion word 28 (RUNNING,
    // ALARM, RELEASED; speed 0, position constant). No stop observes completion
    // while RUNNING stays set, so the address conflict could never reconcile and
    // alarm-clear was refused until a controller restart. Only that witnessed
    // state, after an uncertain move, admits alarm-clear against the historical conflict
    // (alarmClearWitness); active work on the address still refuses it, and the
    // conflict and any failed-stop result stay until a checked stop reconciles.
    const bool clearAlarm = request.kind == ActionKind::CLEAR_ALARM && !groupStop && alarmClearWitness(a, address, now);
    if (!stop && axisReserved(a, address, releaseFacts == nullptr && !clearAlarm)) return Probe::Action::AXIS_CONFLICT;
    App::Record* record = nullptr;
    if (stop) record = stopRecord(a, groupStop, address, request.stop.behavior);
    else for (std::size_t i = 0; i < REQUEST_CAPACITY; ++i)
        if (!a.records[i].operationId) { record = &a.records[i]; break; }
    if (!record) return Probe::Action::RESULTS_FULL;
    ESS::PreparedAction work;
    if (!ESS::nextAction(preparedContext, now, work) || work.kind != ESS::ActionWork::TRANSACTION)
        return Probe::Action::FAILED;
    const bool replacingStop = record->operationId != 0;
    const uint32_t replacedOperationId = record->operationId;
    const bool overwritingEvidence = replacingStop && !confirmedStop(*record);
    if (!replacingStop) record->action = preparedContext;
    const auto admitted = scanStop || faulted ? Rtu::BusAdmission::ACCEPTED : admitActionStep(a, *record, work, now);
    if (admitted != Rtu::BusAdmission::ACCEPTED) {
        if (!replacingStop) clearRecord(*record);
        return admitted == Rtu::BusAdmission::QUEUE_FULL ? Probe::Action::QUEUE_FULL :
            admitted == Rtu::BusAdmission::RESULTS_FULL || admitted == Rtu::BusAdmission::URGENT_FULL ?
            Probe::Action::RESULTS_FULL : Probe::Action::FAILED;
    }
    if (replacingStop) {
        const Rtu::RequestId admittedRequestId = scanStop || faulted ? Rtu::RequestId() : record->requestId;
        if (overwritingEvidence) ++a.stopEvidenceOverwritten;
        clearRecord(*record);
        record->requestId = admittedRequestId;
        record->action = preparedContext;
    }
    record->stopHeld = faulted;
    if (record->stopHeld && a.owner.recovering()) {
        record->stopRecoveryId = a.recovery.id;
        record->stopRecoveryOperationId = a.recovery.operationId;
    }
    record->stopEscalation = stop && !groupStop && record >= &a.records[STOP_ESCALATION_FIRST];
    record->replacedOperationId = replacedOperationId;
    if (releaseFacts) { record->releaseAfterStopId = failedStopId; record->releasePrerequisites = *releaseFacts; }
    record->groupChild = groupStop;
    record->serialTuple = scanStop ? a.discovery.originalTuple : a.serial.active;
    record->serialGeneration = scanStop ? a.discovery.originalSerialGeneration : a.serial.generation;
    record->operationId = actionId;
    if (!reservedId) ++a.nextOperationId;
    record->commandId = commandId;
    record->bind(preparedContext.target, a.axis.generation, address == a.axis.target.address ? a.axis.generation : 0);
    record->deadlineUs = preparedContext.deadlineUs; record->kind = App::OperationKind::ACTION; record->axisReserved = true;
    if (scanStop) {
        record->discoveryStop = true;
        a.discovery.cancelRequested = true;
        a.discovery.outcome = Probe::DiscoveryOutcome::PREEMPTED;
        if (a.discoveryRequest.owner) a.owner.cancelUnsent(a.discoveryRequest, now);
    }
    operationId = a.latestOperationId = record->operationId;
    if (stop) {
        if (!reservedId && a.group.move.result.pending)
            for (uint8_t i = 0; i < a.group.move.result.count; ++i)
                if (a.group.move.result.members[i].address == address)
                    a.group.move.explicitStops |= static_cast<uint16_t>(1U << i);
        // This includes an older stop: its unsent write and later polls end here.
        cancelSimplePreparation(a, address, now);
        cancelPositionStages(a, address, now);
        cancelParameterWrite(a, address, now);
        for (auto& interrupted : a.records) {
            if (&interrupted == record || !sequenced(interrupted) || interrupted.address != address ||
                terminal(a, interrupted)) continue;
            interrupted.cancelContinuation = true;
            if (interrupted.kind == App::OperationKind::HOME) ESS::revokeHome(interrupted.home);
            interrupted.interruptedByStop = true;
            if (interrupted.requestId.owner) a.owner.cancelUnsent(interrupted.requestId, now);
        }
    }
    return Probe::Action::OK;
}
// The console admits through the exported function, then takes the result:
// it reports and recycles it instead of copyActionResult.
Probe::Action consoleAction(void* context, const MotorControlRS::Status& admitted,
                            uint32_t commandId, uint32_t operationId) {
    if (!admitted) return consoleResult(admitted);
    auto* record = findRecord(*static_cast<App*>(context), operationId);
    record->commandId = commandId; record->programmaticAction = false;
    return Probe::Action::OK;
}
Probe::Action startAction(void* context, uint32_t commandId, uint8_t address,
                          const MotorControlRS::ActionRequest& request, uint32_t& operationId) {
    const auto admitted = submitAction(address, request, operationId);
    return consoleAction(context, admitted, commandId, operationId);
}
Probe::Action inspectRelease(App& a, uint32_t stopId, ReleaseAfterStopPrerequisites& output) {
    if (!failedTransmittedStop(a, stopId)) return Probe::Action::INVALID;
    if (a.owner.needsRecovery() || uart.needsRecovery() || a.serial.blocked || a.serial.configuring)
        return Probe::Action::RECOVERY_REQUIRED;
    if (a.discovery.owned || a.owner.commissioningOwned() || axisReserved(a, a.axis.target.address, false))
        return Probe::Action::BUSY;
    ReleaseAfterStopPrerequisites facts;
    facts.target = a.axis.target; facts.target.generation = a.bindingGeneration;
    facts.configurationGeneration = a.axis.generation; facts.qualifiedUs = uart.sample();
    output = facts;
    return Probe::Action::OK;
}
Probe::Action startReleaseAfterStop(void* context, uint32_t commandId, uint32_t stopId, uint32_t& operationId) {
    ReleaseAfterStopPrerequisites facts;
    auto admitted = inspectReleaseAfterStop(stopId, facts);
    // The console grammar explicitly supplies these two fixture facts.
    facts.mechanicsPermitRelease = facts.externalTriggersInhibited = true;
    if (admitted) admitted = submitReleaseAfterStop(stopId, facts, operationId);
    return consoleAction(context, admitted, commandId, operationId);
}
Probe::Action admissionResult(Rtu::BusAdmission result) {
    switch (result) {
    case Rtu::BusAdmission::ACCEPTED: return Probe::Action::OK;
    case Rtu::BusAdmission::QUEUE_FULL: return Probe::Action::QUEUE_FULL;
    case Rtu::BusAdmission::RESULTS_FULL: return Probe::Action::RESULTS_FULL;
    case Rtu::BusAdmission::URGENT_FULL: return Probe::Action::RESULTS_FULL;
    case Rtu::BusAdmission::IDS_EXHAUSTED: return Probe::Action::IDS_EXHAUSTED;
    case Rtu::BusAdmission::RECOVERING: case Rtu::BusAdmission::CONFIGURING: return Probe::Action::RECOVERY_REQUIRED;
    default: return Probe::Action::INVALID;
    }
}
// Ordinary writers check this policy before owner admission. Each producer
// invalidates affected observations when its first write byte is accepted.
// The operation executor below already owns its same-axis reservation. A raw
// call to the bus owner cannot substitute for this application policy boundary.
Probe::Action checkAxisWrite(const App& a, const Rtu::BusRequest& request) {
    if (a.discovery.owned) return Probe::Action::BUSY;
    if (!ESS::isValidAddress(request.expected.address) ||
        (request.expected.function != 6 && request.expected.function != 0x10) ||
        request.expected.target != request.expected.address ||
        request.expected.targetGeneration != a.bindingGeneration) return Probe::Action::INVALID;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    if (a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (!(a.knownTargets[request.expected.address / 8] & (1U << (request.expected.address % 8))))
        return Probe::Action::UNAVAILABLE;
    if (axisReserved(a, request.expected.address)) return Probe::Action::AXIS_CONFLICT;
    return Probe::Action::OK;
}
Probe::Action prepareSelectedMove(App&, const MotorControlRS::MoveRequest&, uint64_t, uint64_t, ESS::MoveContext&, bool);
Probe::Action admitMoveStep(App& a, App::Record& record, const ESS::PreparedMove& prepared, uint64_t now) {
    const auto request = essStepRequest(a, prepared, prepared.function, prepared.count);
    if (!record.operationId && prepared.write) {
        const Probe::Action checked = checkAxisWrite(a, request);
        if (checked != Probe::Action::OK) return checked;
    }
    return admissionResult(a.owner.admit(request, now, record.requestId));
}
void captureStoredPosition(App&, App::Record&, uint64_t);
Probe::Action startMove(void* context, uint32_t commandId, uint8_t address,
                        const MotorControlRS::MoveRequest& supplied, uint32_t& operationId) {
    using namespace MotorControlRS;
    App& a = *static_cast<App*>(context);
    a.settingsRefusal = Probe::SettingsRefusal();
    if (a.owner.commissioningOwned() || a.discovery.owned || groupSequencing(a)) return Probe::Action::BUSY;
    if (!platformReady) return refuseSelectedMove(a, "platform_unavailable", address);
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    if (!ESS::isValidAddress(address) || !supplied.speedRpm ||
        supplied.ramp != MoveRamp::VERIFIED_CONFIGURED) return Probe::Action::INVALID;
    if (const char* problem = positionTargetProblem(a, address, supplied.position))
        return refuseSelectedMove(a, problem, address);
    if (!a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    if (a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (axisReserved(a, address)) return Probe::Action::AXIS_CONFLICT;
    // Begin on a quiescent bus so an earlier producer's admitted write cannot
    // remain queued across our staging reservation. Reads may join afterward.
    if (a.owner.active() || a.owner.pending()) return Probe::Action::BUSY;
    if (enableSettling(a, address, uart.sample())) return settlingRefusal(a, address); // HW-15: the drive ignores an early start.
    if (a.axis.target.address != address) return refuseSelectedMove(a, "not_selected", address);
    if (!a.configuration.operationId || !Probe::sameTarget(a.configuration.target, a.axis.target))
        return refuseSelectedMove(a, "configuration_stale");
    App::Record* record = freeRecord(a);
    if (!record) return Probe::Action::RESULTS_FULL;
    const uint64_t now = uart.sample();
    const uint64_t deadline = now + static_cast<uint64_t>(a.options.moveTimeoutMs) * 1000;
    const auto checked = prepareSelectedMove(a, supplied, now, deadline, record->move, true);
    if (checked != Probe::Action::OK) { clearRecord(*record); return checked; }
    const MoveRequest& request = supplied;
    ESS::MoveContext& prepared = record->move;
    if (request.setup == MoveSetup::USE_STORED &&
        (!rememberedMoveCurrent(a) || std::memcmp(a.rememberedMoveWords, prepared.words, sizeof(prepared.words)))) {
        clearRecord(*record); return refuseSelectedMove(a, "stored_setup_mismatch");
    }
    ESS::PreparedMove work;
    if (!ESS::nextMove(record->move, now, work)) { clearRecord(*record); return Probe::Action::FAILED; }
    const auto admitted = admitMoveStep(a, *record, work, now);
    if (admitted != Probe::Action::OK) { clearRecord(*record); return admitted; }
    record->serialTuple = a.serial.active; record->serialGeneration = a.serial.generation;
    record->operationId = a.nextOperationId++; record->commandId = commandId;
    record->bind(record->move.target, a.axis.generation, a.axis.generation);
    record->deadlineUs = deadline; record->kind = App::OperationKind::MOVE; record->axisReserved = true;
    record->ioQualificationMask = moveIoMask(a.ioQualifications);
    notePositionLimitsCase(a, *record);
    captureStoredPosition(a, *record, now);
    operationId = a.latestOperationId = record->operationId;
    return Probe::Action::OK;
}
// Selected-axis readiness and move preparation, shared by moves and stages. On
// rejection a simple session receives the preparation status.
// installedLimits: a selected-axis move or stage uses a current position-limits
// install; an input-started stage passes false and keeps the core defaults.
Probe::Action prepareSelectedMove(App& a, const MotorControlRS::MoveRequest& supplied, uint64_t now,
                                  uint64_t deadline, ESS::MoveContext& prepared, bool installedLimits) {
    using namespace MotorControlRS;
    ESS::MovePrerequisites prerequisites = a.movePrerequisites;
    const auto inputRefusal = [&]() {
        a.settingsRefusal.address = a.axis.target.address;
        return Probe::Action::UNAVAILABLE;
    };
    const AxisReference reference = axisReference(a);
    const auto facts = selectedFacts(a, supplied.position.relative ? nullptr : &reference);
    const StopInputCheck stops = stopInputs(facts, now);
    if (stops.result != StopInputs::CLEAR) { noteStopInputRefusal(a, stops); return inputRefusal(); }
    // Stale I/O is refused by moveRequirements on the ordinary path.
    const LimitInputCheck limits = limitInputs(facts, now);
    if (limits.result == LimitInputs::ACTIVE || limits.result == LimitInputs::MAPPING_UNKNOWN) {
        noteLimitInputRefusal(a, limits); return inputRefusal();
    }
    // Wired bench 11: unknown soft-limit state refuses every start; a bound
    // state names an endpoint outside the host soft limits (the core enforces them).
    const SoftLimitState soft = softLimitState(a, now);
    if (soft == SoftLimitState::UNKNOWN) { noteSoftLimitRefusal(a, "soft_limit_state_unknown"); return inputRefusal(); }
    if (soft == SoftLimitState::BOUND) {
        MotorControlRS::PositionRequest endpoint = supplied.position;
        endpoint.configurationGeneration = a.axis.generation;
        MotorControlRS::PreparedTarget target;
        const Status bounded = MotorControlRS::preparePosition(endpoint, a.axis, reference.nativeKnown ? &reference : nullptr, target);
        if (!bounded && bounded.detail == static_cast<int32_t>(MotorControlRS::AxisError::LIMIT)) {
            noteSoftLimitRefusal(a, "soft_limit_endpoint"); return inputRefusal();
        }
    }
    if (!prerequisites.commandUnitsVerified) {
        if (const char* problem = moveReadinessReason(facts, supplied, now, &prerequisites))
            return refuseSelectedMove(a, problem);
    } else if (facts.startSpeedRelationRequired) {
        if (const char* problem = positionProfileProblem(facts, now)) return refuseSelectedMove(a, problem);
        uint16_t minimumRpm = 0;
        if (const char* problem = positionSpeedProblem(facts, now, supplied.speedRpm, minimumRpm))
            return refuseSelectedMove(a, problem);
        prerequisites.startSpeedKnown = true;
        prerequisites.startSpeed = minimumRpm;
    }
    if (installedLimits) applyPositionLimits(a, prerequisites); // Wired bench 16: the named install (D6), else the core defaults.
    prerequisites.stopInputMask = stops.mask; prerequisites.stopInputActiveLow = stops.activeLow;
    prerequisites.limitInputMask = limits.witness; prerequisites.limitInputActiveLow = limits.activeLow;
    const auto& motion = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
    if (!Probe::fresh(motion, a.axis.target, now, prerequisites.maximumAgeUs)) prerequisites.readinessQualified = false;
    else {
        prerequisites.rawAlarm = motion.value.rawAlarm; prerequisites.rawMotion = motion.value.rawMotion;
        prerequisites.observedUs = motion.observedEarliestUs;
    }
    capMoveIoAge(facts, prerequisites);
    if (!a.movePrerequisites.commandUnitsVerified || facts.startSpeedRelationRequired)
        prerequisites.inputEvidenceDeadlineUs = std::min(prerequisites.inputEvidenceDeadlineUs,
            evidenceAgeDeadline(facts.profile.view.closureEarliestUs, facts.maximumAgeUs));
    if (facts.startSpeedRelationRequired) {
        prerequisites.observedUs = std::min(prerequisites.observedUs, facts.startSpeedRelation.qualifiedUs);
        const auto relationAge = facts.maximumAgeUs;
        if (relationAge && (!prerequisites.maximumAgeUs || relationAge < prerequisites.maximumAgeUs))
            prerequisites.maximumAgeUs = relationAge;
    }
    prerequisites.wordOrderKnown = a.configuration.wordOrderKnown;
    prerequisites.wordOrder = a.configuration.wordOrder;
    prerequisites.subdivision = a.configuration.raw.subdivision;
    if (a.simple.admitting) {
        if (a.simple.view.accelerationKnown) prerequisites.accelerationTime = a.simple.view.acceleration;
        if (a.simple.view.decelerationKnown) prerequisites.decelerationTime = a.simple.view.deceleration;
    }
    const MoveRequest& request = supplied;
    // Reuse the standalone session's explicit feedback-coordinate convention.
    // The core never assumes that an arbitrary encoder pair is command position.
    prerequisites.positionFeedbackMatchesCommand = a.simple.admitting && a.bootCoordinates &&
        reference.nativeKnown && reference.stationary;
    ActionOptions options;
    options.maxPolls = ESS::ACTION_MAX_POLLS;
    options.pollIntervalUs = ACTION_POLL_US;
    options.runningPollIntervalUs = RUNNING_POLL_US;
    const auto prepare = request.position.wrapped ? ESS::prepareMoveAngle :
        request.position.relative ? ESS::prepareMoveRelative : ESS::prepareMoveAbsolute;
    const Status checked = prepare(prepared, a.axis, reference.nativeKnown ? &reference : nullptr,
        a.nextOperationId, request, prerequisites, now, deadline, options);
    if (!checked) {
        if (a.simple.admitting) a.simple.view.status = checked;
        if (checked.code == Err::INVALID_CONFIG && checked.detail == static_cast<int32_t>(MoveError::READINESS) &&
            reference.nativeKnown && (!reference.idle || !reference.stationary || reference.basis != RelativeBasis::ACTUAL))
            return Probe::Action::REFERENCE_NOT_READY;
        return checked.code == Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID;
    }
    return Probe::Action::OK;
}
#include "PositionInterruptApp.h"
Probe::Action admitVelocityStep(App& a, App::Record& record, const ESS::PreparedVelocity& prepared, uint64_t now) {
    auto request = essStepRequest(a, prepared, prepared.function, prepared.count);
    request.dispatchDeadlineUs = prepared.dispatchDeadlineUs;
    if (!record.operationId) {
        const auto checked = checkAxisWrite(a, request); if (checked != Probe::Action::OK) return checked;
    }
    return admissionResult(prepared.urgent ? a.owner.admitUrgent(request, now, record.requestId) :
        a.owner.admit(request, now, record.requestId));
}
// Stated facts still stand for the selected axis. Live readiness is checked separately.
bool velocityQualificationPresent(const App& a) {
    const auto& p = a.velocityPrerequisites;
    return p.target.id && Probe::sameTarget(p.target, a.axis.target) && a.axis.generation &&
        p.configurationGeneration == a.axis.generation && p.nativeRpmVerified && p.configuredRampVerified &&
        p.serialInputsPermit && p.readinessQualified;
}
Probe::Action startVelocityIn(App& a, uint8_t address,
                              const MotorControlRS::VelocityRequest& supplied, uint32_t& operationId) {
    using namespace MotorControlRS;
    a.settingsRefusal = Probe::SettingsRefusal();
    if (a.owner.commissioningOwned() || a.discovery.owned || groupSequencing(a)) return Probe::Action::BUSY;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    // Wired bench 14: the duration bound of the active limits is checked below
    // with the prepared rpm; this is the longest run any call can admit.
    if (!ESS::isValidAddress(address) || !supplied.durationUs ||
        supplied.durationUs > static_cast<uint64_t>(Probe::VELOCITY_MAX_DURATION_MS) * 1000)
        return Probe::Action::INVALID;
    if (!a.commandPolarityKnown && supplied.frame != CoordinateFrame::NATIVE) return Probe::Action::UNAVAILABLE;
    if (supplied.jerk || supplied.blending || supplied.liveUpdate) return Probe::Action::UNSUPPORTED;
    if (!a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    if (a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (axisReserved(a, address)) return Probe::Action::AXIS_CONFLICT;
    if (a.owner.active() || a.owner.pending()) return Probe::Action::BUSY;
    if (enableSettling(a, address, uart.sample())) return settlingRefusal(a, address); // HW-15: the drive ignores an early start.
    if (!velocityQualificationPresent(a) ||
        (supplied.ramp == VelocityRamp::ACCELERATION && !a.velocityPrerequisites.rampTimeVerified))
        return Probe::Action::QUALIFICATION_REQUIRED;
    if (a.axis.target.address != address || !a.configuration.operationId ||
        !Probe::sameTarget(a.configuration.target, a.axis.target)) return Probe::Action::UNAVAILABLE;
    App::Record* record = freeRecord(a);
    if (!record) return Probe::Action::RESULTS_FULL;
    const uint64_t now = uart.sample();
    auto prerequisites = a.velocityPrerequisites;
    // Wired bench 07: velocity takes the shared stop/release rule and, like a
    // move, a fresh checked I/O read; the observation then reads 0x0008 too.
    const auto& io = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
    StopInputCheck stops;
    if (Probe::fresh(io, a.axis.target, now, a.observationAgeUs()) && !io.value.unknownInputBits)
        stops = stopInputs(selectedFacts(a), now);
    if (stops.result != StopInputs::CLEAR) { noteStopInputRefusal(a, stops); return Probe::Action::UNAVAILABLE; }
    prerequisites.stopInputMask = stops.mask; prerequisites.stopInputActiveLow = stops.activeLow;
    // Wired bench 11: an active limit input refuses in both directions (away
    // stays refused for velocity); unknown soft-limit state refuses; a bound
    // state admits, and the drive's own limits end the run (SOFT_LIMIT).
    LimitInputCheck limits;
    if (Probe::fresh(io, a.axis.target, now, a.observationAgeUs()) && !io.value.unknownInputBits)
        limits = limitInputs(selectedFacts(a), now);
    if (limits.result != LimitInputs::CLEAR) { noteLimitInputRefusal(a, limits); return Probe::Action::UNAVAILABLE; }
    prerequisites.limitInputMask = limits.witness; prerequisites.limitInputActiveLow = limits.activeLow;
    if (softLimitState(a, now) == SoftLimitState::UNKNOWN) {
        noteSoftLimitRefusal(a, "soft_limit_state_unknown"); return Probe::Action::UNAVAILABLE;
    }
    // Wired bench 14: an assigned speed, JOG or PV input (8-10, 13) on a connected
    // terminal also acts on 0x001D, which this run rewrites; it needs a current
    // FINITE_MOVE record with triggers inhibited, and it must read inactive.
    if (const char* blocked = velocityInputBlocked(a, now)) {
        a.settingsRefusal = Probe::SettingsRefusal();
        a.settingsRefusal.reason = blocked; a.settingsRefusal.purpose = "motion";
        const bool facts = !std::strcmp(blocked, "triggers_inhibited_required");
        a.settingsRefusal.readFirst = facts ? "io qualification install" :
            !std::strcmp(blocked, "wiring_unknown") ? "wiring" : "read state";
        a.settingsRefusal.terminal = -1;
        return facts ? Probe::Action::QUALIFICATION_REQUIRED : Probe::Action::UNAVAILABLE;
    }
    const auto& motion = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
    if (!Probe::fresh(motion, a.axis.target, now, prerequisites.maximumAgeUs)) prerequisites.readinessQualified = false;
    else {
        prerequisites.rawAlarm = motion.value.rawAlarm; prerequisites.rawMotion = motion.value.rawMotion;
        prerequisites.observedUs = motion.observedEarliestUs;
    }
    // Commissioning flags stay false until an operator or API caller states them.
    // Setup consumes duration. Wired bench 14: the velocity limits record decides
    // the envelope below; the poll interval grows so that 64 polls cover the
    // duration, and the stop budget follows the stop policy (20 ms / 4.5 s direct,
    // 50 ms / 5.5 s normal, covering a 2000 ms deceleration word); wired bench 18
    // added one recovery to both, as for ordinary stops (STOP_RECOVERY_US).
    const bool normalStop = supplied.stop.behavior == StopBehavior::CONFIGURED_DECELERATION;
    const auto stopPolicy = normalStop ? Probe::VelocityStop::NORMAL : Probe::VelocityStop::FAST;
    const uint32_t durationMs = static_cast<uint32_t>((supplied.durationUs + 999) / 1000);
    const uint64_t deadline = now + supplied.durationUs + static_cast<uint64_t>(Probe::velocityStopBudgetMs(stopPolicy)) * 1000;
    ActionOptions options; options.maxPolls = ESS::ACTION_MAX_POLLS;
    options.pollIntervalUs = Probe::velocityPollMs(durationMs, stopPolicy) * 1000;
    const auto checked = ESS::prepareVelocity(record->velocity, a.axis, a.nextOperationId,
        supplied, prerequisites, now, deadline, options);
    if (!checked) { clearRecord(*record); return checked.code == Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID; }
    Probe::VelocityCell run;
    run.rpm = record->velocity.prepared.nativeRpm;
    // The limits record bounds the words this run writes, configured or mapped.
    run.accelerationTime = record->velocity.words[1]; run.decelerationTime = record->velocity.words[2];
    run.subdivision = selectedSubdivision(a); run.durationMs = durationMs; run.stop = stopPolicy;
    const auto admission = velocityRunAdmission(a, run, supplied.durationUs % 1000 == 0);
    if (admission == Probe::VelocityAdmission::REFUSED) {
        clearRecord(*record); noteVelocityLimitsRefusal(a); return Probe::Action::INVALID;
    }
    ESS::PreparedVelocity work;
    if (!ESS::nextVelocity(record->velocity, now, work)) { clearRecord(*record); return Probe::Action::FAILED; }
    const auto admitted = admitVelocityStep(a, *record, work, now);
    if (admitted != Probe::Action::OK) { clearRecord(*record); return admitted; }
    record->serialTuple = a.serial.active; record->serialGeneration = a.serial.generation;
    record->operationId = a.nextOperationId++;
    record->bind(record->velocity.target, a.axis.generation, a.axis.generation);
    record->deadlineUs = deadline; record->kind = App::OperationKind::VELOCITY; record->axisReserved = true;
    record->ioQualificationMask = moveIoMask(a.ioQualifications); // Review F5: a revoke cancels the unsent start.
    if (admission == Probe::VelocityAdmission::CELL) consumeVelocityCell(a, record->operationId);
    operationId = a.latestOperationId = record->operationId; return Probe::Action::OK;
}
// The console velocity command calls submitVelocity, then owns the result.
Probe::Action startVelocity(void* context, uint32_t commandId, uint8_t address,
                            const MotorControlRS::VelocityRequest& supplied, uint32_t& operationId) {
    const auto admitted = submitVelocity(address, supplied, operationId);
    if (!admitted) return consoleResult(admitted);
    auto* record = findRecord(*static_cast<App*>(context), operationId);
    record->commandId = commandId; record->programmaticVelocity = false;
    return Probe::Action::OK;
}
Probe::Action admitHomeStep(App& a, App::Record& record, const ESS::PreparedHome& work, uint64_t now) {
    const auto request = essStepRequest(a, work, work.function, work.count);
    if (!record.operationId) {
        const auto checked = checkAxisWrite(a, request); if (checked != Probe::Action::OK) return checked;
    }
    return admissionResult(a.owner.admit(request, now, record.requestId));
}
// Enrich a copy with real observations. Never modify or renew supplied facts.
bool homeReadiness(const App& a, ESS::HomePrerequisites& p, uint64_t now) {
    using MotorControlRS::evidenceAgeValid;
    const auto& config = a.configuration;
    const auto& parameters = a.homingParameters;
    if (!a.axis.generation || p.configurationGeneration != a.axis.generation ||
        !Probe::sameTarget(p.target, a.axis.target) || !config.operationId ||
        !Probe::sameTarget(config.target, p.target) || config.unknownPolarityBits ||
        !parameters.operationId || parameters.configurationGeneration != p.configurationGeneration ||
        !Probe::sameTarget(parameters.target, p.target) ||
        // Staging overwrites stored method, rates, ramp and offset before the trigger.
        // It never writes auxiliary. A stored nonzero offset is replaced only by a
        // stated offset under the measured encoding (offset fact, wired bench 10);
        // without it the offset would be silently erased.
        parameters.rawAuxiliary != static_cast<uint16_t>(p.auxiliary) ||
        ((parameters.rawOffsetWords[0] || parameters.rawOffsetWords[1]) && !p.offsetQualified) ||
        // Every choice except 7 decodes the end coordinate in the active order (wired bench 12).
        ((p.offsetQualified || p.auxiliary != ESS::HomingAuxiliary::KEEP_POSITION_SET_ZERO) &&
         (!config.wordOrderKnown || config.wordOrder != p.offsetOrder)) ||
        p.inputPolarity != config.raw.inputPolarity) return false;
    for (uint8_t i = 0; i < 4; ++i)
        if (!config.inputFunctionKnown[i] || p.inputFunctions[i] != config.raw.inputFunctions[i] ||
            p.inputWiring[i] != config.wiring[i] || p.inputWiring[i] != a.inputWiring[i]) return false;
    p.readbackObservedUs = now;
    auto checked = [&](const ESS::ReadStepObservation& e) {
        p.readbackObservedUs = std::min(p.readbackObservedUs, e.attemptedUs);
        return e.qualified && e.status && e.attemptedUs <= e.earliestUs && e.earliestUs <= e.latestUs &&
            e.latestUs <= now && evidenceAgeValid(e.attemptedUs, now, p.maximumAgeUs);
    };
    for (const auto& e : config.provenance) if (!checked(e)) return false;
    if (!checked(parameters.provenance)) return false;
    const auto& motion = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
    const auto& io = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
    if (!Probe::current(motion, p.target) || !Probe::current(io, p.target) ||
        motion.value.configOperationId != config.operationId || io.value.configOperationId != config.operationId ||
        !evidenceAgeValid(motion.observedEarliestUs, now, p.maximumAgeUs) ||
        !evidenceAgeValid(io.observedEarliestUs, now, p.maximumAgeUs) ||
        motion.value.unknownMotionBits || io.value.unknownInputBits || motion.value.rawAlarm ||
        (motion.value.rawMotion & HOME_REFUSED_BITS)) return false;
    p.observedUs = motion.observedEarliestUs; p.ioObservedUs = io.observedEarliestUs;
    p.rawAlarm = motion.value.rawAlarm; p.rawMotion = motion.value.rawMotion;
    p.rawInputs = io.value.rawInputs; p.observeInputs = true;
    return ESS::checkHomeQualification(p, now).isOk();
}
// Stated facts still stand for the selected axis. Live reads are checked by homeReadiness.
bool homeQualificationPresent(const App& a) {
    const auto& p = a.homePrerequisites;
    return p.target.id && Probe::sameTarget(p.target, a.axis.target) && a.axis.generation &&
        p.configurationGeneration == a.axis.generation && p.methodQualified && p.nativeRatesQualified &&
        p.nativeRampQualified && p.zeroOffsetQualified && p.auxiliaryQualified && p.inputsQualified && p.readinessQualified;
}
void revokeActiveHomes(App& a, uint64_t now) {
    for (auto& r : a.records) if (r.kind == App::OperationKind::HOME && r.home.state == MotorControlRS::ActionState::ACTIVE) {
        ESS::revokeHome(r.home); r.cancelContinuation = true;
        if (r.requestId.owner) a.owner.cancelUnsent(r.requestId, now);
    }
}
// Run before owner dispatch and before consuming completions. Our own staging
// invalidates live caches and consumes the future slot, not the admitted facts.
void cancelInvalidHomes(App& a, uint64_t now) {
    for (auto& r : a.records) if (r.kind == App::OperationKind::HOME && r.home.state == MotorControlRS::ActionState::ACTIVE) {
        bool invalid = r.cancelContinuation || r.home.qualificationRevoked || !a.axis.generation ||
            r.configurationGeneration != a.axis.generation || r.home.target.generation != a.bindingGeneration ||
            r.serialGeneration != a.serial.generation;
        if (!invalid && !r.effectsInvalidated && (!r.requestId.owner || !a.owner.txAccepted(r.requestId))) {
            auto p = r.home.prerequisites;
            invalid = !homeReadiness(a, p, now);
        }
        // Own staging invalidates older snapshots; it cannot hide a later
        // independently checked contradiction. Do not renew admitted ages or
        // require ordinary reads to witness trajectory edges.
        const auto& motion = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
        if (!invalid && Probe::current(motion, r.home.target) && motion.observedEarliestUs > r.home.startedUs) {
            const bool runningForbidden = r.home.step < 2 || r.home.request.method == ESS::HomingMethod::METHOD_35;
            invalid = motion.value.unknownMotionBits || motion.value.rawAlarm ||
                (motion.value.rawMotion & (runningForbidden ? HOME_REFUSED_BITS : HOME_SEARCH_REFUSED_BITS));
        }
        const auto& io = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
        if (!invalid && Probe::current(io, r.home.target) && io.observedEarliestUs > r.home.startedUs) {
            auto p = r.home.prerequisites; p.rawInputs = io.value.rawInputs;
            invalid = io.value.unknownInputBits || !ESS::checkHomeQualification(p, r.home.startedUs);
        }
        if (invalid) {
            ESS::revokeHome(r.home); r.cancelContinuation = true;
            if (r.requestId.owner) a.owner.cancelUnsent(r.requestId, now);
        }
    }
}
// Home offset and auxiliary choices other than 7 (0x4EEA/0x0029, 0x0019 known 0).
// Method 35 (wired bench 10 E1): stored auxiliary 6 with the home `offset` fact;
// the offset is staged high word first, two's complement, and the end
// coordinate must equal it; 3 ran the offset (E2) and stays refused with 35.
// Moving methods (wired bench 12): every stored choice 0-11; a nonzero offset
// needs the `offset` fact. The core applies the end rule of the choice.
Probe::Action homeOffsetAdmission(const App& a, const ESS::HomeRequest& r, const ESS::HomePrerequisites& p) {
    const auto* method = ESS::homeMethod(r.method);
    if (!method || p.offsetOrder != ESS::WordOrder::HIGH_WORD_FIRST || !a.configuration.wordOrderKnown ||
        a.configuration.wordOrder != ESS::WordOrder::HIGH_WORD_FIRST || static_cast<uint16_t>(p.auxiliary) > 11 ||
        (r.offset != 0 && !p.offsetQualified)) return Probe::Action::UNRESOLVED;
    if (!method->moves && (p.auxiliary != ESS::HomingAuxiliary::KEEP_POSITION_SET_OFFSET || !p.offsetQualified))
        return Probe::Action::UNRESOLVED;
    return Probe::Action::OK;
}
bool homeRatesWithinPolicy(const App& a, uint16_t search, uint16_t returning) {
    const auto subdivision = a.configuration.raw.subdivision;
    return a.configuration.operationId && Probe::sameTarget(a.configuration.target, a.axis.target) &&
        subdivision >= 400 && subdivision <= 51200 &&
        static_cast<uint64_t>(subdivision) * search <= uint64_t(HOME_MAX_COMMAND_RATE) * 60 &&
        static_cast<uint64_t>(subdivision) * returning <= uint64_t(HOME_MAX_COMMAND_RATE) * 60;
}
Probe::Action startHome(void* context, uint32_t commandId, uint8_t address,
                        const ESS::HomeRequest& supplied, uint32_t& operationId) {
    using namespace MotorControlRS;
    App& a = *static_cast<App*>(context);
    a.settingsRefusal = Probe::SettingsRefusal();
    if (a.owner.commissioningOwned() || a.discovery.owned || groupSequencing(a)) return Probe::Action::BUSY;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    if (!ESS::isValidAddress(address)) return Probe::Action::INVALID;
    const auto* method = ESS::homeMethod(supplied.method);
    if (!method) return Probe::Action::INVALID;
    if (method->support == ESS::HomeSupport::UNRESOLVED) return Probe::Action::UNRESOLVED;
    if (method->support == ESS::HomeSupport::UNIMPLEMENTED) return Probe::Action::UNIMPLEMENTED;
    // A nonzero offset needs the stated offset facts (wired bench 10); without them it stays unresolved.
    if (supplied.offset != 0 && !a.homePrerequisites.offsetQualified) return Probe::Action::UNRESOLVED;
    if (!a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    if (a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (axisReserved(a, address)) return Probe::Action::AXIS_CONFLICT;
    if (a.owner.active() || a.owner.pending()) return Probe::Action::BUSY;
    if (enableSettling(a, address, uart.sample())) return settlingRefusal(a, address); // HW-15: the drive ignores an early start.
    if (!homeQualificationPresent(a)) return Probe::Action::QUALIFICATION_REQUIRED;
    if (a.axis.target.address != address || !a.configuration.operationId ||
        !Probe::sameTarget(a.configuration.target, a.axis.target)) return Probe::Action::UNAVAILABLE;
    App::Record* record = freeRecord(a);
    if (!record) return Probe::Action::RESULTS_FULL;
    const uint64_t now = uart.sample();
    auto prerequisites = a.homePrerequisites;
    // The shared stop/release rule names an active input. Staleness and the
    // core's logical-level policy for other functions stay with homeReadiness.
    const StopInputCheck stops = stopInputs(selectedFacts(a), now);
    if (stops.result == StopInputs::STOP_ACTIVE || stops.result == StopInputs::RELEASE_ACTIVE) {
        noteStopInputRefusal(a, stops); return Probe::Action::UNAVAILABLE;
    }
    // Wired bench 11: a home needs the soft limits known disabled.
    const SoftLimitState soft = softLimitState(a, now);
    if (soft != SoftLimitState::KNOWN_DISABLED) {
        noteSoftLimitRefusal(a, soft == SoftLimitState::BOUND ? "soft_limits_enabled" : "soft_limit_state_unknown");
        return Probe::Action::UNAVAILABLE;
    }
    if (!homeReadiness(a, prerequisites, now)) return Probe::Action::UNAVAILABLE;
    // Only auxiliary 7 with a zero offset can skip the order check.
    if (supplied.offset != 0 || prerequisites.auxiliary != ESS::HomingAuxiliary::KEEP_POSITION_SET_ZERO) {
        const auto offset = homeOffsetAdmission(a, supplied, prerequisites);
        if (offset != Probe::Action::OK) return offset;
    }
    if (a.configuration.raw.subdivision < 400 || a.configuration.raw.subdivision > 51200) return Probe::Action::UNAVAILABLE;
    if (!homeRatesWithinPolicy(a, supplied.searchSpeed, supplied.returnSpeed)) return Probe::Action::OPERATING_LIMIT;
    ESS::HomeRequest request = supplied;
    if (!request.configurationGeneration) request.configurationGeneration = a.axis.generation;
    // A search lasts as long as its travel, so it gets the same budget as a move.
    const uint64_t deadline = now + static_cast<uint64_t>(a.options.moveTimeoutMs) * 1000;
    ActionOptions options;
    options.maxPolls = ESS::ACTION_MAX_POLLS;
    options.pollIntervalUs = ACTION_POLL_US;
    options.runningPollIntervalUs = RUNNING_POLL_US;
    const auto checked = ESS::prepareHome(record->home, a.axis, a.nextOperationId, request, prerequisites, now, deadline, options);
    if (!checked) { clearRecord(*record); return checked.code == Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID; }
    ESS::PreparedHome work;
    if (!ESS::nextHome(record->home, now, work)) { clearRecord(*record); return Probe::Action::FAILED; }
    const auto admitted = admitHomeStep(a, *record, work, now);
    if (admitted != Probe::Action::OK) { clearRecord(*record); return admitted; }
    record->serialTuple = a.serial.active; record->serialGeneration = a.serial.generation;
    record->operationId = a.nextOperationId++; record->commandId = commandId;
    record->bind(record->home.target, a.axis.generation, a.axis.generation);
    record->deadlineUs = deadline; record->kind = App::OperationKind::HOME; record->axisReserved = true;
    record->homeSoftLimits = a.homeSoftLimitsStated && prerequisites.referenceSemanticsQualified;
    a.softLimitHome = App::SoftLimitHome(); // A new home replaces the last one, whatever its result.
    operationId = a.latestOperationId = record->operationId; return Probe::Action::OK;
}
// Register-only commissioning policy scoped to the affected terminals. Active
// input controls/inversion require separately reviewed effects; unwired never
// implies disabled. Output function 0 proves no electrical de-energization.
void qualifyIoEffects(App& a, ESS::DriverPrerequisites& p, const ESS::DriverRequest& request, uint64_t now) {
    using MotorControlRS::InputWiring;
    p.qualifiedIo = request;
    p.ioQualificationUs = now;
    for (uint8_t i = 0; i < 4; ++i) {
        p.inputWiring[i] = a.inputWiring[i];
        const uint32_t field = INPUT_FUNCTION_FIELD << i;
        if ((request.fields & field) && a.inputWiring[i] == InputWiring::UNCONNECTED &&
            p.previous.raw[RAW_INPUT_FUNCTION + i] <= 3 && static_cast<uint16_t>(request.inputFunctions[i]) <= 3)
            p.ioEffectsQualifiedFields |= field;
    }
    if (request.fields & static_cast<uint32_t>(ESS::DriverField::INPUT_POLARITY)) {
        const uint16_t changed = request.inputPolarity ^ p.previous.raw[RAW_INPUT_POLARITY];
        bool safe = true;
        for (uint8_t i = 0; i < 4; ++i) {
            if (!(changed & (uint16_t(1) << i))) continue;
            const uint32_t functionField = INPUT_FUNCTION_FIELD << i;
            const uint16_t previous = p.previous.raw[RAW_INPUT_FUNCTION + i];
            const uint16_t function = request.fields & functionField ? static_cast<uint16_t>(request.inputFunctions[i]) : previous;
            if (a.inputWiring[i] != InputWiring::UNCONNECTED || previous != 0 || function != 0) safe = false;
        }
        // First disable/read the assignment explicitly; this request never
        // changes polarity under an old active function before a later disable.
        if (safe) p.ioEffectsQualifiedFields |= static_cast<uint32_t>(ESS::DriverField::INPUT_POLARITY);
    }
    for (uint8_t i = 0; i < 2; ++i) {
        p.outputWiring[i] = a.outputWiring[i];
        if (a.outputWiring[i] == InputWiring::UNCONNECTED)
            p.ioEffectsQualifiedFields |= request.fields & (OUTPUT_FUNCTION_FIELD << i);
    }
    for (uint8_t index : {RAW_OUTPUT_POLARITY, RAW_CUSTOM_OUTPUT}) {
        const uint32_t field = static_cast<uint32_t>(ESS::driverFieldAt(index));
        const uint16_t value = index == RAW_OUTPUT_POLARITY ? request.outputPolarity : request.customOutput;
        const uint16_t changed = value ^ p.previous.raw[index];
        bool safe = true;
        for (uint8_t i = 0; i < 2; ++i)
            if ((changed & (uint16_t(1) << i)) && a.outputWiring[i] != InputWiring::UNCONNECTED) safe = false;
        if (safe) p.ioEffectsQualifiedFields |= request.fields & field;
    }
    // Explicit facts qualify only this terminal's exact final candidate and
    // original read identities. The core also checks each intermediate write.
    bool admitted[6] = {};
    for (uint8_t i = 0; i < 6; ++i) {
        const auto& q = a.ioQualifications[i];
        if (q.purpose != IoPurpose::ASSIGN || !ioQualificationCurrent(a, q, now, true)) continue;
        const bool input = i < 4;
        const uint8_t pin = input ? i : i - 4;
        const uint32_t field = uint32_t(1) << (input ? 10 + i : 15 + pin);
        const uint32_t polarityField = static_cast<uint32_t>(input ? ESS::DriverField::INPUT_POLARITY : ESS::DriverField::OUTPUT_POLARITY);
        const uint16_t function = request.fields & field ?
            static_cast<uint16_t>(input ? static_cast<uint16_t>(request.inputFunctions[i]) : static_cast<uint16_t>(request.outputFunctions[pin])) :
            p.previous.raw[input ? 8 + i : 13 + pin];
        const uint16_t polarity = ((request.fields & polarityField ?
            (input ? request.inputPolarity : request.outputPolarity) : p.previous.raw[input ? 7 : 12]) >> pin) & 1;
        const uint16_t custom = input ? 0 : ((request.fields & static_cast<uint32_t>(ESS::DriverField::CUSTOM_OUTPUT) ?
            request.customOutput : p.previous.raw[15]) >> pin) & 1;
        const bool affected = (request.fields & field) ||
            ((request.fields & polarityField) && polarity != q.previousPolarity) ||
            (!input && (request.fields & static_cast<uint32_t>(ESS::DriverField::CUSTOM_OUTPUT)) &&
             (custom != q.previousCustom || q.previousFunction == 9 + pin || function == 9 + pin));
        if (!affected) continue;
        if (q.function != function || q.polarity != polarity || q.custom != custom) continue;
        admitted[i] = true;
        p.ioEffectsQualifiedFields |= request.fields & field;
        if (input) p.inputFacts[i] = q.input; else p.outputFacts[pin] = q.output;
        copyIoTimes(p, q);
    }
    for (uint8_t index : {uint8_t(7), uint8_t(12), uint8_t(15)}) {
        const uint32_t field = static_cast<uint32_t>(ESS::driverFieldAt(index));
        if (!(request.fields & field)) continue;
        const uint16_t candidate = index == 7 ? request.inputPolarity : index == 12 ? request.outputPolarity : request.customOutput;
        const uint16_t changed = candidate ^ p.previous.raw[index];
        bool all = true;
        for (uint8_t i = 0; i < (index == 7 ? 4 : 2); ++i)
            if ((changed & (1u << i)) && !admitted[index == 7 ? i : 4 + i]) all = false;
        if (all) p.ioEffectsQualifiedFields |= field;
    }
    // Wired bench 02 W05: name the first terminal (x0..x3, y0, y1) whose change
    // stays unqualified; the core then refuses IO_EFFECTS_REQUIRED. A refusal on
    // the content of matching records stays unnamed.
    const uint32_t missing = request.fields & ~p.ioEffectsQualifiedFields;
    const uint16_t inputBits = missing & static_cast<uint32_t>(ESS::DriverField::INPUT_POLARITY) ?
        (request.inputPolarity ^ p.previous.raw[RAW_INPUT_POLARITY]) : 0;
    const uint16_t outputBits =
        (missing & static_cast<uint32_t>(ESS::DriverField::OUTPUT_POLARITY) ? request.outputPolarity ^ p.previous.raw[RAW_OUTPUT_POLARITY] : 0) |
        (missing & static_cast<uint32_t>(ESS::DriverField::CUSTOM_OUTPUT) ? request.customOutput ^ p.previous.raw[RAW_CUSTOM_OUTPUT] : 0);
    for (uint8_t t = 0; t < 6; ++t) {
        const bool input = t < 4;
        const uint8_t pin = input ? t : t - 4;
        const bool field = missing & (input ? INPUT_FUNCTION_FIELD << pin : OUTPUT_FUNCTION_FIELD << pin);
        if (!field && (admitted[t] || !((input ? inputBits : outputBits) & (1u << pin)))) continue;
        const auto wiring = input ? a.inputWiring[pin] : a.outputWiring[pin];
        const auto& q = a.ioQualifications[t];
        auto& refusal = a.settingsRefusal;
        refusal.purpose = "assign"; refusal.terminal = static_cast<int8_t>(t); refusal.readFirst = "io read";
        if (wiring != InputWiring::CONNECTED && wiring != InputWiring::UNCONNECTED) {
            refusal.reason = "wiring_unknown"; refusal.readFirst = "wiring";
        } else if (!q.target.id || q.purpose != IoPurpose::ASSIGN) refusal.reason = "assign_facts_required";
        else if (!ioQualificationCurrent(a, q, now, true)) refusal.reason = "assign_facts_stale";
        else { refusal.reason = "assign_facts_differ"; refusal.readFirst = "io qualification install"; }
        return;
    }
}
Probe::Action checkIoWrite(const App& a, const Rtu::BusRequest& request) {
    const uint16_t reg = request.expected.first;
    const bool ioRegister = (reg >= ESS::Registers::INPUT_POLARITY && reg <= ESS::Registers::INPUT_X3_FUNCTION) ||
        (reg >= ESS::Registers::OUTPUT_POLARITY && reg <= ESS::Registers::OUTPUT_Y1_FUNCTION) ||
        reg == ESS::Registers::CUSTOM_OUTPUT;
    if (!ioRegister || request.expected.count != 1) return Probe::Action::INVALID;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    if (request.expected.address != a.axis.target.address || request.expected.function != 6 ||
        request.expected.target != request.expected.address ||
        request.expected.targetGeneration != a.bindingGeneration) return Probe::Action::INVALID;
    if (a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (!(a.knownTargets[request.expected.address / 8] & (1U << (request.expected.address % 8))))
        return Probe::Action::UNAVAILABLE;
    return axisReserved(a, request.expected.address) ? Probe::Action::AXIS_CONFLICT : Probe::Action::OK;
}
bool segmentGroup(ESS::DriverGroup group) {
    return group >= ESS::DriverGroup::POSITION_SEGMENT && group <= ESS::DriverGroup::SEGMENT_START_SPEED;
}
Probe::Action checkControlWrite(const App& a, const Rtu::BusRequest& request) {
    if (request.expected.first < ESS::Registers::CONTROL_ALGORITHM ||
        request.expected.first > ESS::Registers::LOCK_TIME || request.expected.count != 1 ||
        request.expected.function != 6 || request.expected.address != a.axis.target.address ||
        request.expected.target != request.expected.address || request.expected.targetGeneration != a.bindingGeneration)
        return Probe::Action::INVALID;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    if (a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (!(a.knownTargets[request.expected.address / 8] & (1U << (request.expected.address % 8))))
        return Probe::Action::UNAVAILABLE;
    return axisReserved(a, request.expected.address) ? Probe::Action::AXIS_CONFLICT : Probe::Action::OK;
}
ESS::DriverObservation& tuningCache(App& a, ESS::DriverGroup group) {
    // All callers have checked isTuningGroup; the four group ordinals are contiguous.
    return a.tuningSettings[static_cast<uint8_t>(group) - static_cast<uint8_t>(ESS::DriverGroup::FILTERS)];
}
Probe::Action checkTuningWrite(const App& a, const Rtu::BusRequest& request) {
    bool reviewed = false;
    for (auto group : {ESS::DriverGroup::FILTERS, ESS::DriverGroup::CURRENT_LOOP, ESS::DriverGroup::LA, ESS::DriverGroup::COLLISION}) {
        for (uint8_t slot = 0; slot < ESS::tuningFieldCount(group); ++slot) {
            ESS::TuningParameterInfo info;
            if (ESS::tuningParameterInfo(ESS::tuningParameter(group, slot), info) &&
                info.accessReviewed && info.reg == request.expected.first) reviewed = true;
        }
    }
    if (!reviewed || request.expected.count != 1 || request.expected.function != 6 ||
        request.expected.address != a.axis.target.address || request.expected.target != request.expected.address ||
        request.expected.targetGeneration != a.bindingGeneration) return Probe::Action::INVALID;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    if (a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (!(a.knownTargets[request.expected.address / 8] & (1U << (request.expected.address % 8)))) return Probe::Action::UNAVAILABLE;
    return axisReserved(a, request.expected.address) ? Probe::Action::AXIS_CONFLICT : Probe::Action::OK;
}
Probe::Action checkSegmentWrite(const App& a, const Rtu::BusRequest& request) {
    // Descriptors define exactly the legal indexed scalar registers and, since
    // wired bench 13, the whole pulse pair as one FC10 of two words. Neither a
    // pulse-pair half nor the reserved sixth position word can enter this path.
    bool scalar = false, pair = false;
    for (uint8_t index = 1; index <= 16; ++index) {
        for (auto field : {ESS::PositionSegmentField::SPEED, ESS::PositionSegmentField::ACCELERATION_TIME, ESS::PositionSegmentField::DECELERATION_TIME}) {
            const auto* descriptor = ESS::positionSegmentRegister(index, field);
            if (descriptor && descriptor->address == request.expected.first) scalar = true;
        }
        for (auto field : {ESS::SpeedSegmentField::SPEED, ESS::SpeedSegmentField::ACCELERATION_TIME, ESS::SpeedSegmentField::DECELERATION_TIME}) {
            const auto* descriptor = ESS::speedSegmentRegister(index, field);
            if (descriptor && descriptor->address == request.expected.first) scalar = true;
        }
        const auto* descriptor = ESS::segmentStartSpeedRegister(index);
        if (descriptor && descriptor->address == request.expected.first) scalar = true;
        const auto* pulses = ESS::positionSegmentRegister(index, ESS::PositionSegmentField::PULSES);
        if (pulses && pulses->address == request.expected.first) pair = true;
    }
    if (!(scalar ? request.expected.count == 1 && request.expected.function == 6 :
          pair && request.expected.count == 2 && request.expected.function == 16) ||
        request.expected.address != a.axis.target.address || request.expected.target != request.expected.address ||
        request.expected.targetGeneration != a.bindingGeneration) return Probe::Action::INVALID;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    if (a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (!(a.knownTargets[request.expected.address / 8] & (1U << (request.expected.address % 8)))) return Probe::Action::UNAVAILABLE;
    return axisReserved(a, request.expected.address) ? Probe::Action::AXIS_CONFLICT : Probe::Action::OK;
}
Probe::Action admitDriverStep(App& a, App::Record& record, const ESS::PreparedDriver& work, uint64_t now) {
    // A soft-limit pair is one FC10 of two words (wired bench 10); every other field FC06.
    const auto request = essStepRequest(a, work, work.function ? work.function : work.write ? 6 : 3, work.count);
    if (!record.operationId && work.write) {
        const auto checked = record.driver.group == ESS::DriverGroup::IO ?
            checkIoWrite(a, request) : segmentGroup(record.driver.group) ?
            checkSegmentWrite(a, request) : record.driver.group == ESS::DriverGroup::CONTROL_SETTINGS ?
            checkControlWrite(a, request) : ESS::isTuningGroup(record.driver.group) ?
            checkTuningWrite(a, request) : checkAxisWrite(a, request);
        if (checked != Probe::Action::OK) return checked;
    }
    return admissionResult(a.owner.admit(request, now, record.requestId));
}
bool singleSettingGroup(ESS::DriverGroup group) {
    return group == ESS::DriverGroup::POSITION_START_SPEED || group == ESS::DriverGroup::HOMING_AUXILIARY;
}
// Reuse checked configuration and logical state; an unconnected terminal is
// never silently reassigned. Two input paths: the passive one (every function 0
// or an UNCONNECTED terminal with function <= 3, no input active) or four
// current CONFIGURE records stated by the caller (wired bench 03), with no
// assigned limit/stop/control input active in the latest state read.
bool singleSettingPolicy(App& a, uint64_t now) {
    auto& p = a.driverPrerequisites;
    p.~DriverPrerequisites(); new (&p) ESS::DriverPrerequisites();
    a.settingsRefusal = Probe::SettingsRefusal();
    const auto& target = a.axis.target;
    p.configurationGeneration = a.axis.generation;
    p.stationaryTarget = p.triggerTarget = target;
    p.triggerConfigurationGeneration = a.axis.generation;
    p.maxAgeUs = a.observationAgeUs();
    const auto& motion = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
    const auto& io = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
    const auto& feedback = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::FEEDBACK)];
    p.stationaryEarliestUs = motion.observedEarliestUs;
    p.stationaryLatestUs = motion.observedLatestUs;
    p.rawAlarm = motion.value.rawAlarm;
    p.rawMotion = motion.value.rawMotion;
    p.stationaryQualified = Probe::fresh(motion, target, now, p.maxAgeUs) &&
        !p.rawAlarm && !(p.rawMotion & STATIONARY_REFUSED_BITS);
    // Checked reads both paths need; the input policy is decided below.
    bool evidence = a.configuration.operationId && Probe::sameTarget(a.configuration.target, target) &&
        !a.configuration.unknownPolarityBits &&
        Probe::fresh(io, target, now, p.maxAgeUs) && !io.value.unknownInputBits &&
        Probe::fresh(feedback, target, now, p.maxAgeUs) && !feedback.value.rawSpeed;
    p.triggerEarliestUs = std::min(io.observedEarliestUs, feedback.observedEarliestUs);
    p.triggerLatestUs = std::max(io.observedLatestUs, feedback.observedLatestUs);
    for (const auto& e : a.configuration.provenance) {
        evidence = evidence && e.qualified && e.status && e.attemptedUs <= e.earliestUs &&
            e.earliestUs <= e.latestUs && e.latestUs <= now &&
            MotorControlRS::evidenceAgeValid(e.attemptedUs, now, p.maxAgeUs);
        p.triggerEarliestUs = std::min(p.triggerEarliestUs, e.attemptedUs);
        p.triggerLatestUs = std::max(p.triggerLatestUs, e.latestUs);
    }
    bool passiveInputs = true;
    for (uint8_t i = 0; i < 4; ++i)
        passiveInputs = passiveInputs && a.configuration.raw.inputFunctions[i] <= 3 &&
            (a.configuration.raw.inputFunctions[i] == 0 || a.inputWiring[i] == MotorControlRS::InputWiring::UNCONNECTED);
    bool permitted = evidence && passiveInputs && !io.value.rawInputs;
    if (!permitted && evidence) {
        // The facts path adds the live I/O evidence and fact age to p; the
        // trigger bracket above already covers that state sample.
        const auto check = settingsInputFacts(a, IoPurpose::CONFIGURE, p, now);
        permitted = check.result == SettingsInputs::PERMITTED;
        if (!permitted && a.axis.generation && p.stationaryQualified &&
            (!passiveInputs || anySettingsRecord(a, IoPurpose::CONFIGURE)))
            noteSettingsRefusal(a, check, IoPurpose::CONFIGURE);
    }
    p.inputsPermit = p.externalTriggerInhibitedQualified = permitted;
    return a.axis.generation && p.stationaryQualified && permitted;
}
Probe::Action startSingleSetting(App& a, uint32_t commandId, uint8_t address, ESS::DriverKind kind,
                                     const ESS::DriverRequest& candidate, uint32_t& operationId) {
    const bool position = candidate.group == ESS::DriverGroup::POSITION_START_SPEED;
    const uint16_t value = position ? candidate.positionStartSpeed : static_cast<uint16_t>(candidate.homingAuxiliary);
    if (!singleSettingGroup(candidate.group) || kind != ESS::DriverKind::UPDATE || candidate.fields != 1 ||
        value > (position ? 3000 : 11))
        return Probe::Action::INVALID;
    if (!platformReady || address != a.axis.target.address || !ESS::isValidAddress(address)) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned() ||
        a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (a.owner.commissioningOwned() || a.discovery.owned || a.owner.active() || a.owner.pending() ||
        a.motionProfile.view.pending || a.motionProfile.view.restoreUnsettled || a.motionProfile.request.owner || a.simple.view.pending ||
        a.monitorState.settings.enabled) return Probe::Action::BUSY;
    if (axisReserved(a, address)) return Probe::Action::AXIS_CONFLICT;
    if (!a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    if (!(a.knownTargets[address / 8] & (1U << (address % 8))) ||
        (candidate.configurationGeneration && candidate.configurationGeneration != a.axis.generation)) return Probe::Action::UNAVAILABLE;
    App::Record* record = freeRecord(a);
    if (!record) return Probe::Action::RESULTS_FULL;
    const uint64_t now = uart.sample();
    // A refusal the input facts decided is named; it sends nothing, not even the prior read.
    if (!singleSettingPolicy(a, now))
        return a.settingsRefusal.reason ? Probe::Action::QUALIFICATION_REQUIRED : Probe::Action::UNAVAILABLE;
    const auto checked = ESS::prepareDriverRead(record->driver, a.axis.target, a.nextOperationId,
        a.axis.generation, now, now + SETTINGS_UPDATE_US, candidate.group);
    if (!checked) return Probe::driverAdmissionStatus(checked);
    record->driver.request.positionStartSpeed = candidate.positionStartSpeed;
    record->driver.request.homingAuxiliary = candidate.homingAuxiliary;
    ESS::PreparedDriver work;
    if (!ESS::nextDriver(record->driver, now, work)) { clearRecord(*record); return Probe::Action::FAILED; }
    const auto admitted = admitDriverStep(a, *record, work, now);
    if (admitted != Probe::Action::OK) { clearRecord(*record); return admitted; }
    record->kind = App::OperationKind::DRIVER; record->singleSettingSession = true;
    record->requestedSetting = value; record->axisReserved = true;
    record->serialTuple = a.serial.active; record->serialGeneration = a.serial.generation;
    record->operationId = a.nextOperationId++; record->commandId = commandId;
    record->bind(record->driver.target, a.axis.generation, a.axis.generation);
    record->deadlineUs = record->driver.deadlineUs;
    operationId = a.latestOperationId = record->operationId; return Probe::Action::OK;
}
// Continue the same reserved operation. Scratch storage keeps the complete prior
// evidence outside the output being reinitialized, without a large stack copy.
void reconcileSingleSettingPrior(App& a, const App::Record& record) {
    const auto& c = record.driver;
    if (record.serialGeneration != a.serial.generation ||
        !Probe::sameTarget(c.target, a.axis.target) || c.configurationGeneration != a.axis.generation ||
        !ESS::getDriver(c, a.driverObserved)) return;
    const uint16_t raw = a.driverObserved.raw[0];
    if (c.group == ESS::DriverGroup::POSITION_START_SPEED) {
        if (raw > 3000 || contradictsStartSpeed(a, record.address, raw)) {
            contradictPositionStartSpeed(a, record.address);
        }
    } else if (a.homePrerequisites.auxiliaryQualified && raw != static_cast<uint16_t>(a.homePrerequisites.auxiliary)) {
        a.homePrerequisites.auxiliaryQualified = false;
        a.homePrerequisites.referenceSemanticsQualified = a.homePrerequisites.readinessQualified = false;
    }
}
void continueSingleSetting(App& a, App::Record& record, uint64_t now) {
    auto& c = record.driver;
    if (!record.singleSettingSession || c.kind != ESS::DriverKind::READ || c.state != ReadState::SUCCEEDED) return;
    reconcileSingleSettingPrior(a, record);
    MotorControlRS::Status status;
    // Status text is a reason token; the terminal report shows it as reason.
    if (record.cancelContinuation || record.configurationGeneration != a.axis.generation ||
        c.target.generation != a.bindingGeneration || record.serialGeneration != a.serial.generation)
        status = MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG, 0, "binding_changed");
    else if (!singleSettingPolicy(a, now))
        status = MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG, 0,
            a.settingsRefusal.reason ? a.settingsRefusal.reason : "prerequisites_expired");
    else {
        status = ESS::getDriver(c, a.driverPrerequisites.previous);
        ESS::DriverRequest request;
        request.configurationGeneration = record.configurationGeneration;
        if (status) status = c.group == ESS::DriverGroup::POSITION_START_SPEED ?
            ESS::preparePositionStartSpeed(request, record.requestedSetting) :
            ESS::prepareHomingAuxiliary(request, static_cast<ESS::HomingAuxiliary>(record.requestedSetting));
        if (status) status = ESS::prepareDriverSettings(c, c.target, record.operationId, request,
            a.driverPrerequisites, now, record.deadlineUs);
        // Code and detail keep the core's cause; the token says which check refused.
        if (!status) status = MotorControlRS::Status(status.code, status.detail, "update_refused");
    }
    if (!status) {
        c.state = ReadState::FAILED;
        c.outcome = ESS::DriverOutcome::UPDATE_NOT_ADMITTED;
        c.status = status;
    }
}
// Passive input evidence for tuning and segment settings: checked I/O settings
// of this target and generation with no polarity bit above the four inputs, a
// fresh input sample with no input active, and each input unconnected with
// function 0..3. inputs is the wiring/function part alone. The window spans the
// input sample and every I/O settings step.
struct PassiveInputs { bool held = false, inputs = true; uint64_t earliestUs = 0, latestUs = 0; };
PassiveInputs passiveInputEvidence(const App& a, const MotorControlRS::ReadTarget& target, uint32_t generation,
                                   uint64_t now, uint64_t maxAgeUs) {
    const auto& io = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
    const auto& settings = a.ioSettings;
    PassiveInputs p;
    p.held = Probe::fresh(io, target, now, maxAgeUs) && !io.value.rawInputs && settings.operationId &&
        settings.group == ESS::DriverGroup::IO && Probe::sameTarget(settings.target, target) &&
        settings.configurationGeneration == generation && !(settings.raw[RAW_INPUT_POLARITY] & ~0xFu);
    p.earliestUs = io.observedEarliestUs;
    p.latestUs = io.observedLatestUs;
    for (uint8_t i = 0; i < 4; ++i)
        p.inputs = p.inputs && a.inputWiring[i] == MotorControlRS::InputWiring::UNCONNECTED &&
            settings.raw[RAW_INPUT_FUNCTION + i] <= 3;
    p.held = p.held && p.inputs;
    for (const auto& evidence : settings.provenance) {
        if (!evidence.count) continue;
        p.held = p.held && evidence.qualified && evidence.responseConfirmed && evidence.status &&
            MotorControlRS::evidenceAgeValid(evidence.attemptedUs, now, maxAgeUs);
        if (evidence.attemptedUs < p.earliestUs) p.earliestUs = evidence.attemptedUs;
        if (evidence.latestUs > p.latestUs) p.latestUs = evidence.latestUs;
    }
    return p;
}
// checkOnly (wired bench 15, `tuning candidates check`): run the whole admission
// of one control or tuning update and keep its result in candidateCheckStatus;
// the prepared record is cleared before any frame.
/// The console read that refreshes a settings group (segments take the same INDEX).
const char* settingsReadCommand(ESS::DriverGroup group) {
    switch (group) {
    case ESS::DriverGroup::IO: return "io read";
    case ESS::DriverGroup::POSITION_SEGMENT: return "segment position read";
    case ESS::DriverGroup::SPEED_SEGMENT: return "segment speed read";
    case ESS::DriverGroup::SEGMENT_START_SPEED: return "segment start read";
    case ESS::DriverGroup::CONTROL_SETTINGS: return "control read";
    case ESS::DriverGroup::FILTERS: return "tuning filters read";
    case ESS::DriverGroup::CURRENT_LOOP: return "tuning current-loop read";
    case ESS::DriverGroup::LA: return "tuning la read";
    case ESS::DriverGroup::COLLISION: return "tuning collision read";
    default: return "driver read";
    }
}
Probe::Action startDriverFor(App& a, uint32_t commandId, uint8_t address, ESS::DriverKind kind,
                             const ESS::DriverRequest& supplied, uint32_t& operationId, bool checkOnly) {
    using namespace MotorControlRS;
    a.settingsRefusal = Probe::SettingsRefusal();
    if (checkOnly && (kind != ESS::DriverKind::UPDATE || (supplied.group != ESS::DriverGroup::CONTROL_SETTINGS &&
                      !ESS::isTuningGroup(supplied.group)))) return Probe::Action::INVALID;
    if (groupSequencing(a)) return Probe::Action::BUSY;
    if (singleSettingGroup(supplied.group))
        return startSingleSetting(a, commandId, address, kind, supplied, operationId);
    if (a.owner.commissioningOwned() || a.discovery.owned) return Probe::Action::BUSY;
    if (supplied.group > ESS::DriverGroup::COLLISION) return Probe::Action::INVALID;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    if (!ESS::isValidAddress(address)) return Probe::Action::INVALID;
    if (!a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    if (a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (axisReserved(a, address)) return Probe::Action::AXIS_CONFLICT;
    // Existing admitted writes cannot cross this new configuration reservation.
    if (kind == ESS::DriverKind::UPDATE && (a.owner.active() || a.owner.pending())) return Probe::Action::BUSY;
    if (kind == ESS::DriverKind::UPDATE && address != a.axis.target.address) return Probe::Action::UNAVAILABLE;
    App::Record* record = freeRecord(a);
    if (!record) return Probe::Action::RESULTS_FULL;
    const uint64_t now = uart.sample();
    ReadTarget target; target.id = target.address = address; target.generation = a.bindingGeneration;
    const uint32_t generation = address == a.axis.target.address ? a.axis.generation : a.bindingGeneration;
    Status checked;
    if (kind == ESS::DriverKind::READ) {
        checked = segmentGroup(supplied.group) ?
            ESS::prepareSegmentRead(record->driver, target, a.nextOperationId, generation, now, now + REQUEST_US,
                supplied.group == ESS::DriverGroup::POSITION_SEGMENT ? ESS::SegmentKind::POSITION :
                supplied.group == ESS::DriverGroup::SPEED_SEGMENT ? ESS::SegmentKind::SPEED : ESS::SegmentKind::START_SPEED, supplied.segmentIndex) :
            supplied.group == ESS::DriverGroup::CONTROL_SETTINGS ?
            ESS::prepareControlRead(record->driver, target, a.nextOperationId, generation, now, now + REQUEST_US) :
            ESS::isTuningGroup(supplied.group) ?
            ESS::prepareTuningRead(record->driver, target, a.nextOperationId, generation, now, now + REQUEST_US, supplied.group) :
            ESS::prepareDriverRead(record->driver, target, a.nextOperationId, generation, now, now + REQUEST_US, supplied.group);
    } else if (kind == ESS::DriverKind::UPDATE) {
        auto& prerequisites = a.driverPrerequisites;
        prerequisites.~DriverPrerequisites(); new (&prerequisites) ESS::DriverPrerequisites();
        prerequisites.previous = ESS::isTuningGroup(supplied.group) ? tuningCache(a, supplied.group) : segmentGroup(supplied.group) ? a.segmentSettings : supplied.group == ESS::DriverGroup::IO ? a.ioSettings : supplied.group == ESS::DriverGroup::CONTROL_SETTINGS ? a.controlSettings : a.driverSettings;
        prerequisites.configurationGeneration = generation;
        prerequisites.stationaryTarget = target; prerequisites.maxAgeUs = a.observationAgeUs();
        const auto& motion = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
        prerequisites.stationaryQualified = Probe::fresh(motion, target, now, prerequisites.maxAgeUs);
        prerequisites.rawAlarm = motion.value.rawAlarm; prerequisites.rawMotion = motion.value.rawMotion;
        prerequisites.stationaryEarliestUs = motion.observedEarliestUs;
        prerequisites.stationaryLatestUs = motion.observedLatestUs;
        // Name an input-facts cause only when the drive is otherwise stopped and alarm-free.
        const bool stopped = prerequisites.stationaryQualified && !motion.value.rawAlarm &&
            !(motion.value.rawMotion & STATIONARY_REFUSED_BITS);
        SettingsInputCheck driveInputs;
        if (supplied.group == ESS::DriverGroup::DRIVE) {
            driveInputs = settingsInputFacts(a, IoPurpose::CONFIGURE, prerequisites, now);
            prerequisites.inputsPermit = driveInputs.result == SettingsInputs::PERMITTED;
        }
        bool drivePassiveInputs = false; // Only the subdivision-only route has a passive input path.
        ESS::DriverRequest request = supplied;
        if (!request.configurationGeneration) request.configurationGeneration = generation;
        // Wired bench 11: the soft-limit enable route (SoftLimitApp.h).
        if (!checkOnly) a.softLimitPending = App::SoftLimitBinding();
        if (request.group == ESS::DriverGroup::DRIVE &&
            (request.fields & static_cast<uint32_t>(ESS::DriverField::SOFT_LIMIT_ENABLE)) &&
            request.softLimitEnable == ESS::SoftLimitEnable::AFTER_HOMING)
            softLimitEnablePrerequisites(a, prerequisites, target, generation);
        if (request.group == ESS::DriverGroup::DRIVE &&
            request.fields == static_cast<uint32_t>(ESS::DriverField::SUBDIVISION)) {
            // Changing only subdivision is a stopped settings operation. The
            // standalone unwired fixture has no active external motion source;
            // prove assignments/levels rather than requiring a hidden flag.
            const auto& io = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
            const auto& feedback = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::FEEDBACK)];
            bool passive = a.configuration.operationId && Probe::sameTarget(a.configuration.target, target) &&
                a.configuration.raw.softLimitEnable == 0 && !a.configuration.unknownPolarityBits &&
                Probe::fresh(io, target, now, prerequisites.maxAgeUs) && !io.value.unknownInputBits &&
                Probe::fresh(feedback, target, now, prerequisites.maxAgeUs) && !feedback.value.rawSpeed;
            for (const auto& evidence : a.configuration.provenance)
                passive = passive && evidence.qualified && evidence.status &&
                    evidenceAgeValid(evidence.earliestUs, now, prerequisites.maxAgeUs);
            drivePassiveInputs = true;
            for (uint8_t i = 0; i < 4; ++i) {
                drivePassiveInputs = drivePassiveInputs && a.inputWiring[i] == InputWiring::UNCONNECTED &&
                    a.configuration.raw.inputFunctions[i] <= 3;
                passive = passive && (!a.configuration.raw.inputFunctions[i] || !io.value.inputs[i]);
            }
            passive = passive && drivePassiveInputs;
            prerequisites.inputsPermit = prerequisites.inputsPermit || passive;
        }
        // Every DRIVE field needs the CONFIGURE facts unless the passive subdivision path held.
        if (request.group == ESS::DriverGroup::DRIVE && !prerequisites.inputsPermit && stopped &&
            (!drivePassiveInputs || anySettingsRecord(a, IoPurpose::CONFIGURE)))
            noteSettingsRefusal(a, driveInputs, IoPurpose::CONFIGURE);
        if (request.group == ESS::DriverGroup::IO) {
            const auto& io = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
            prerequisites.inputsPermit = true; // Changed-terminal policy below, not global mandatory I/O.
            prerequisites.ioLevelsQualified = Probe::fresh(io, target, now, prerequisites.maxAgeUs);
            prerequisites.ioTarget = target; prerequisites.ioConfigurationGeneration = generation;
            prerequisites.actualInputs = io.value.rawInputs; prerequisites.actualOutputs = io.value.rawOutputs;
            prerequisites.ioEarliestUs = io.observedEarliestUs; prerequisites.ioLatestUs = io.observedLatestUs;
            qualifyIoEffects(a, prerequisites, request, now);
            prerequisites.allowEchoReadback = !writeResponseConfirmed; // Connected terminals require the confirmed path.
        }
        if (request.group == ESS::DriverGroup::CONTROL_SETTINGS || ESS::isTuningGroup(request.group)) {
            // Explicit standalone bench identification, independent of wire-code
            // decoding. The owner confirmed that every bench drive reporting
            // model 0x4EEA and firmware 0x0029 is an ESS23-RS20 (2026-10-04 for
            // node 1, 2026-11-13 for nodes 2 and 4). The core still requires a
            // fresh checked identity read of this exact target and binding.
            // No motor rating or undocumented algorithm is inferred.
            prerequisites.controlIdentity = a.identity;
            prerequisites.exactModelQualified = a.identity.rawModel == 0x4EEA && a.identity.rawVersion == 0x0029;
            prerequisites.modelSourceId = 20261113; // Owner-confirmed ESS23-RS20 drives and preserved datasheet.
            prerequisites.qualifiedModelCode = 0x4EEA; prerequisites.qualifiedFirmwareCode = 0x0029;
            // Wired bench 15: one admitted-candidate row per field
            // (SettingCandidates.h), then the D7 exact restore of the pinned
            // word. Stored readback only; no physical effect is qualified here.
            a.candidateDecision = decideCandidate(a, request, prerequisites.previous, address);
            const auto& decision = a.candidateDecision;
            applyCandidateDecision(prerequisites, decision, request);
            if (request.group == ESS::DriverGroup::CONTROL_SETTINGS) {
                prerequisites.qualifiedControl = request;
                prerequisites.controlEarliestUs = a.identity.provenance.attemptedUs;
                prerequisites.controlLatestUs = a.identity.provenance.latestUs;
                prerequisites.controlEffectsQualifiedFields = decision.admitted ? request.fields : 0;
            } else {
                // Tuning candidates need one of two input policies: fresh passive,
                // unconnected inputs, or four current CONFIGURE records (wired
                // bench 03) with no assigned limit, stop or control input active.
                const auto passive = passiveInputEvidence(a, target, generation, now, prerequisites.maxAgeUs);
                uint64_t earliest = passive.earliestUs, latest = passive.latestUs;
                bool permitted = passive.held;
                if (!passive.held && decision.admitted) {
                    const auto check = settingsInputFacts(a, IoPurpose::CONFIGURE, prerequisites, now);
                    permitted = check.result == SettingsInputs::PERMITTED;
                    if (permitted) { earliest = prerequisites.ioEarliestUs; latest = prerequisites.ioLatestUs; }
                    else if (stopped && (!passive.inputs || anySettingsRecord(a, IoPurpose::CONFIGURE)))
                        noteSettingsRefusal(a, check, IoPurpose::CONFIGURE);
                }
                prerequisites.qualifiedTuning = request;
                prerequisites.tuningEffectsQualifiedFields = permitted && decision.admitted ? request.fields : 0;
                prerequisites.tuningEarliestUs = earliest;
                prerequisites.tuningLatestUs = latest;
            }
            prerequisites.inputsPermit = true;
            prerequisites.allowEchoReadback = true;
        }
        if (segmentGroup(request.group)) {
            // Record configuration cannot synthesize a trigger. This bench policy
            // permits writes with fresh checked passive no-function/origin/limit
            // assignments on unconnected terminals and no asserted inputs.
            // Trigger/selection/control assignments require separate qualification.
            const auto passive = passiveInputEvidence(a, target, generation, now, prerequisites.maxAgeUs);
            bool inhibited = passive.held;
            uint64_t earliest = passive.earliestUs, latest = passive.latestUs;
            const auto check = settingsInputFacts(a, IoPurpose::SEGMENT, prerequisites, now);
            if (check.result == SettingsInputs::PERMITTED) {
                inhibited = true;
                earliest = prerequisites.ioEarliestUs; latest = prerequisites.ioLatestUs;
            } else if (!inhibited && stopped && (!passive.inputs || anySettingsRecord(a, IoPurpose::SEGMENT)))
                noteSettingsRefusal(a, check, IoPurpose::SEGMENT);
            prerequisites.externalTriggerInhibitedQualified = inhibited;
            prerequisites.triggerTarget = target; prerequisites.triggerConfigurationGeneration = generation;
            prerequisites.triggerEarliestUs = earliest; prerequisites.triggerLatestUs = latest;
            prerequisites.qualifiedSegment = request; prerequisites.allowEchoReadback = true;
            // Wired bench 13: a stored PT target needs 0x0019 of this target and generation.
            prerequisites.wordOrderKnown = a.configuration.operationId && a.configuration.wordOrderKnown &&
                Probe::sameTarget(a.configuration.target, target);
            prerequisites.wordOrder = a.configuration.wordOrder;
            prerequisites.inputsPermit = true;
        }
        const uint64_t deadline = now + SETTINGS_UPDATE_US;
        checked = segmentGroup(request.group) ?
            ESS::prepareSegmentSettings(record->driver, target, a.nextOperationId, request, prerequisites, now, deadline) :
            request.group == ESS::DriverGroup::CONTROL_SETTINGS ?
            ESS::prepareControlSettings(record->driver, target, a.nextOperationId, request, prerequisites, now, deadline) :
            ESS::isTuningGroup(request.group) ?
            ESS::prepareTuningSettings(record->driver, target, a.nextOperationId, request, prerequisites, now, deadline) :
            ESS::prepareDriverSettings(record->driver, target, a.nextOperationId, request, prerequisites, now, deadline);
    } else return Probe::Action::INVALID;
    if (checkOnly) { a.candidateCheckStatus = checked; clearRecord(*record); return Probe::Action::OK; }
    if (!checked) {
        if (a.simple.admitting) a.simple.view.status = checked;
        // The input facts decided only when the core refused on the policy they feed.
        const auto error = static_cast<ESS::DriverError>(checked.detail);
        const bool inputs = a.settingsRefusal.reason && kind == ESS::DriverKind::UPDATE &&
            ((supplied.group == ESS::DriverGroup::DRIVE && error == ESS::DriverError::STATIONARY_REQUIRED) ||
             (ESS::isTuningGroup(supplied.group) && error == ESS::DriverError::TUNING_EFFECTS_REQUIRED) ||
             (segmentGroup(supplied.group) && error == ESS::DriverError::TRIGGER_POLICY_REQUIRED));
        // An `io set` keeps its result code; only the terminal cause is named.
        const bool assign = a.settingsRefusal.reason && kind == ESS::DriverKind::UPDATE &&
            supplied.group == ESS::DriverGroup::IO && error == ESS::DriverError::IO_EFFECTS_REQUIRED;
        if (!inputs && !assign) {
            a.settingsRefusal = Probe::SettingsRefusal();
            // No current read of this group (none yet, another target, or a new
            // configuration generation): name the read that supplies it.
            if (kind == ESS::DriverKind::UPDATE && checked.code == Err::INVALID_CONFIG &&
                error == ESS::DriverError::STALE_SETTINGS) {
                a.settingsRefusal.reason = "settings_stale"; a.settingsRefusal.purpose = "configure";
                a.settingsRefusal.readFirst = settingsReadCommand(supplied.group);
            }
        }
        clearRecord(*record); return inputs ? Probe::Action::QUALIFICATION_REQUIRED : Probe::driverAdmissionStatus(checked);
    }
    a.settingsRefusal = Probe::SettingsRefusal();
    ESS::PreparedDriver work;
    if (!ESS::nextDriver(record->driver, now, work)) { clearRecord(*record); return Probe::Action::FAILED; }
    const auto admitted = admitDriverStep(a, *record, work, now);
    if (admitted != Probe::Action::OK) { clearRecord(*record); return admitted; }
    record->serialTuple = a.serial.active; record->serialGeneration = a.serial.generation;
    record->operationId = a.nextOperationId++; record->commandId = commandId;
    record->bind(record->driver.target, generation, address == a.axis.target.address ? a.axis.generation : 0);
    record->deadlineUs = record->driver.deadlineUs;
    if (const auto* member = groupMember(a, address)) record->memberGeneration = member->axis.generation;
    record->kind = App::OperationKind::DRIVER; record->axisReserved = kind == ESS::DriverKind::UPDATE;
    if (kind == ESS::DriverKind::UPDATE && a.softLimitPending.target.id) a.softLimitPending.operationId = record->operationId;
    operationId = a.latestOperationId = record->operationId; return Probe::Action::OK;
}
Probe::Action startDriver(void* context, uint32_t commandId, uint8_t address, ESS::DriverKind kind,
                         const ESS::DriverRequest& supplied, uint32_t& operationId) {
    return startDriverFor(*static_cast<App*>(context), commandId, address, kind, supplied, operationId, false);
}
// `tuning candidates` (wired bench 15): local; a check admits nothing to the bus.
Probe::Action candidatesCommand(void* context, const Probe::CandidatesCommand& command, Probe::CandidatesView& out) {
    App& a = *static_cast<App*>(context);
    out = Probe::CandidatesView();
    Probe::Action result = Probe::Action::OK;
    if (command.kind > Probe::CandidatesCommandKind::RESET) return Probe::Action::INVALID;
    if (command.kind == Probe::CandidatesCommandKind::THRESHOLD) {
        if (command.value <= Probe::DEVIATION_THRESHOLD_ORDINARY_MAX) result = Probe::Action::INVALID;
        else {
            auto& t = a.thresholdCall;
            t.value = command.value; t.address = a.axis.target.address;
            t.bindingGeneration = a.bindingGeneration; t.serialGeneration = a.serial.generation;
        }
    } else if (command.kind == Probe::CandidatesCommandKind::RESET) {
        a.thresholdCall = App::ThresholdCall();
    } else if (command.kind == Probe::CandidatesCommandKind::CHECK) {
        // The group and its own slot range are checked before any indexing.
        const bool control = command.group == ESS::DriverGroup::CONTROL_SETTINGS;
        const uint8_t fields = control ? 8 : ESS::isTuningGroup(command.group) ? ESS::tuningFieldCount(command.group) : 0;
        if (command.slot >= fields) return Probe::Action::INVALID;
        const uint8_t address = command.address ? command.address : a.axis.target.address;
        out.checkedAddress = address;
        ESS::DriverRequest request; request.group = command.group;
        request.fields = static_cast<uint32_t>(ESS::driverFieldAt(command.slot, command.group));
        if (command.group == ESS::DriverGroup::CONTROL_SETTINGS) {
            switch (command.slot) {
            case 0: request.controlAlgorithm = static_cast<ESS::ControlAlgorithm>(command.value); break;
            case 1: request.encoderResolution = command.value; break;
            case 2: request.maximumEffectiveCurrentMa = command.value; break;
            case 3: request.closedMaximumPercent = command.value; break;
            case 4: request.closedBasePercent = command.value; break;
            case 5: request.openMaximumPercent = command.value; break;
            case 6: request.lockPercent = command.value; break;
            default: request.lockDelayMs = command.value; break;
            }
        } else request.tuningValues[command.slot] = command.value;
        a.candidateDecision = App::CandidateDecision();
        a.candidateCheckStatus = MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG, 0, "not checked");
        uint32_t unused = 0;
        result = startDriverFor(a, 0, address, ESS::DriverKind::UPDATE, request, unused, true);
        const auto& d = a.candidateDecision;
        out.admitted = result == Probe::Action::OK && d.admitted && a.candidateCheckStatus.isOk();
        out.rule = d.rule;
        out.reason = d.admitted && !a.candidateCheckStatus.isOk() ? "admission_refused" : d.reason;
        out.coreCode = static_cast<int32_t>(a.candidateCheckStatus.code); out.coreDetail = a.candidateCheckStatus.detail;
        if (const auto* pin = settingPin(a, command.group, address)) {
            out.pinKnown = true; out.pinOperationId = pin->operationId; out.pinWord = pin->raw[command.slot];
        }
    }
    out.address = a.axis.target.address;
    out.thresholdActive = thresholdCallCurrent(a);
    out.thresholdValue = out.thresholdActive ? a.thresholdCall.value : 0;
    return result;
}
bool settingsRefusalCommand(void* context, Probe::SettingsRefusal& output) {
    const App& a = *static_cast<const App*>(context);
    if (!a.settingsRefusal.reason) return false;
    output = a.settingsRefusal; return true;
}
Probe::Action driverCommand(void* context, uint32_t commandId, uint8_t address, ESS::DriverKind kind,
                            const ESS::DriverRequest& request, uint32_t& operationId) {
    if (kind != ESS::DriverKind::READ && kind != ESS::DriverKind::UPDATE) return Probe::Action::INVALID;
    const auto result = kind == ESS::DriverKind::READ ?
        submitDriverRead(address, request.group, operationId, request.segmentIndex) :
        submitDriverSettings(address, request, operationId);
    if (!result) return static_cast<Probe::Action>(result.detail);
    auto* record = findRecord(*static_cast<App*>(context), operationId);
    record->commandId = commandId; record->programmaticSettings = false;
    return Probe::Action::OK;
}
// Apply possible changes as soon as TX is accepted. Readback never rewrites
// historical contexts or silently promotes stored codes into active settings.
void invalidateDriverAssumptions(App& a, uint8_t address, uint32_t changed, uint64_t now, const App::Record* changing = nullptr,
                                ESS::DriverGroup group = ESS::DriverGroup::DRIVE) {
    // Wired bench 11 (image C, run soft_b): after our own confirmed enable the
    // first checked reads compare against caches from before the write and
    // report 0x0018 as changed. That read is not a new drive change: it keeps
    // the binding (rebased to the new generation, host limits reinstalled).
    // softLimitState still needs the configuration read to show 1.
    const bool softLimitRebase = changing && changed == static_cast<uint32_t>(ESS::DriverField::SOFT_LIMIT_ENABLE) &&
        !(changing->kind == App::OperationKind::DRIVER && changing->driver.kind == ESS::DriverKind::UPDATE) &&
        address == a.axis.target.address && softLimitBindingCurrent(a);
    clearIoQualifications(a, address);
    if (group == ESS::DriverGroup::POSITION_START_SPEED)
        revokePositionStartSpeedRelation(a, address);
    invalidateMemberConfiguration(a, address, now);
    if (singleSettingGroup(group)) {
        // Storing a start speed or future homing policy proves no counter change.
        // Keep historical snapshots, but expire their generation and all future
        // prepared work. Local bit 0 must never be interpreted as DIRECTION.
        if (address == a.axis.target.address) {
            a.axis.generation = !a.axis.generation || a.axis.generation == UINT32_MAX ? 0 : a.axis.generation + 1;
            a.coordinateReference = MotorControlRS::AxisReference();
            a.configuration.operationId = 0;
            a.simpleEndpointKnown = false; a.rememberedMoveGeneration = 0;
            a.movePrerequisites = ESS::MovePrerequisites(); a.velocityPrerequisites = ESS::VelocityPrerequisites();
            a.homePrerequisites = ESS::HomePrerequisites(); a.positionClearQualification = PositionClearQualification();
            for (auto& other : a.records) if (&other != changing && other.axisReserved && !terminal(a, other) &&
                !(other.groupChild && other.address != address)) {
                other.cancelContinuation = true;
                if (other.requestId.owner) a.owner.cancelUnsent(other.requestId, now);
            }
            invalidateObservations(a, address, now);
        }
        return;
    }
    const bool tuning = ESS::isTuningGroup(group);
    if (address == a.axis.target.address) {
        invalidateAxis(a, changing, now);
        if (!tuning && (changed & (static_cast<uint16_t>(ESS::DriverField::DIRECTION) | static_cast<uint16_t>(ESS::DriverField::SUBDIVISION)))) {
            a.axis.units.commandStepsPerMotorTurn = MotorControlRS::UnitScale();
            a.simple.desired.scaleKnown = false;
        }
        if (!tuning && (changed & static_cast<uint16_t>(ESS::DriverField::DIRECTION))) a.commandPolarityKnown = false;
        if (!tuning && (changed & static_cast<uint32_t>(ESS::DriverField::CONFIGURED_ENCODER)))
            a.axis.units.encoder = MotorControlRS::EncoderScale();
        a.configuration.operationId = 0;
        a.movePrerequisites = ESS::MovePrerequisites(); a.velocityPrerequisites = ESS::VelocityPrerequisites();
        a.homePrerequisites = ESS::HomePrerequisites();
        a.positionClearQualification = PositionClearQualification();
    }
    if (a.driverSettings.target.address == address) a.driverSettings.operationId = 0;
    if (a.ioSettings.target.address == address) a.ioSettings.operationId = 0;
    if (a.segmentSettings.target.address == address) a.segmentSettings.operationId = 0;
    if (auto* member = groupMember(a, address)) member->ptRecord.known = member->pvRecord.known = false;
    if (a.controlSettings.target.address == address) a.controlSettings.operationId = 0;
    for (auto& cache : a.tuningSettings)
        if (cache.target.address == address) cache.operationId = 0;
    invalidateObservations(a, address, now);
    if (softLimitRebase) rebaseSoftLimitBinding(a);
}
void driverEffects(App& a, App::Record& record, uint32_t effects, uint64_t now) {
    const uint32_t changed = effects & ~record.driverEffects;
    if (!changed) return;
    record.driverEffects |= changed;
    invalidateDriverAssumptions(a, record.address, changed, now, &record, record.driver.group);
    if (record.singleSettingSession) record.configurationGeneration = a.axis.generation;
}
// A single word whose checked readback equals the request is the drive's value:
// it becomes the retained comparison baseline, so the next read does not report
// our own write as a drive change. Freshness (operationId) stays revoked.
// Camera bench, 16 December 2026: `driver set subdivision`, `driver read`, then
// `read config` made the driver read stale and refused the restoring write.
void adoptConfirmedWords(App& a, const App::Record& record, ESS::DriverObservation* cache) {
    using namespace ESS;
    const auto& d = record.driver;
    auto& c = a.configuration.raw;
    const bool config = record.address == a.axis.target.address && a.configuration.target.id &&
        Probe::sameTarget(a.configuration.target, d.target);
    const bool driver = cache && cache->target.id && cache->group == d.group && Probe::sameTarget(cache->target, d.target);
    struct Word { uint16_t reg; uint16_t* value; };
    const Word configWords[] = {
        {Registers::DEFAULT_DIRECTION, &c.direction}, {Registers::SUBDIVISION, &c.subdivision},
        {Registers::WORD_ORDER, &c.wordOrder}, {Registers::SOFT_LIMIT_ENABLE, &c.softLimitEnable},
        {Registers::OVER_LIMIT_STOP, &c.overLimitStop}, {Registers::INPUT_POLARITY, &c.inputPolarity},
        {Registers::INPUT_X0_FUNCTION, &c.inputFunctions[0]}, {Registers::INPUT_X1_FUNCTION, &c.inputFunctions[1]},
        {Registers::INPUT_X2_FUNCTION, &c.inputFunctions[2]}, {Registers::INPUT_X3_FUNCTION, &c.inputFunctions[3]},
        {Registers::CONTROL_ALGORITHM, &c.algorithm}, {Registers::ENCODER_RESOLUTION, &c.encoderResolution}};
    for (const auto& p : d.progress) {
        if (!p.selected || p.pair || !p.readbackKnown || p.readback != p.requested) continue;
        if (config && !isTuningGroup(d.group))
            for (const auto& word : configWords) if (word.reg == p.reg) *word.value = p.readback;
        if (driver)
            for (uint8_t i = 0; i < DRIVER_FIELD_COUNT; ++i)
                if (driverFieldAt(i, d.group) == p.field) cache->raw[i] = p.readback;
    }
}
uint32_t driverConfigEffects(const ESS::RawConfig& config, const ESS::DriverObservation& driver) {
    uint16_t effects = 0;
    if (config.direction != driver.raw[0]) effects |= static_cast<uint16_t>(ESS::DriverField::DIRECTION);
    if (config.subdivision != driver.raw[1]) effects |= static_cast<uint16_t>(ESS::DriverField::SUBDIVISION);
    if (config.wordOrder != driver.raw[2]) effects |= static_cast<uint16_t>(ESS::DriverField::WORD_ORDER);
    if (config.softLimitEnable != driver.raw[3]) effects |= static_cast<uint16_t>(ESS::DriverField::SOFT_LIMIT_ENABLE);
    if (config.overLimitStop != driver.raw[4]) effects |= static_cast<uint16_t>(ESS::DriverField::OVER_LIMIT_STOP);
    return effects;
}
uint32_t controlConfigEffects(const ESS::RawConfig& config, const ESS::DriverObservation& control) {
    uint32_t effects = 0;
    if (config.algorithm != control.raw[0]) effects |= static_cast<uint32_t>(ESS::DriverField::CONTROL_ALGORITHM);
    if (config.encoderResolution != control.raw[1]) effects |= static_cast<uint32_t>(ESS::DriverField::CONFIGURED_ENCODER);
    return effects;
}
// Grouped refreshes publish complete snapshots only. Each checked window must
// still invalidate contradicted assumptions before another write can be yielded.
uint32_t changedWindowWord(uint16_t first, const uint16_t* words, std::size_t count,
                          uint16_t reg, uint16_t previous, ESS::DriverField field) {
    return reg >= first && static_cast<std::size_t>(reg - first) < count &&
        words[reg - first] != previous ? static_cast<uint32_t>(field) : 0;
}
uint32_t changedConfigWindow(const ESS::RawConfig& previous, uint16_t first,
                             const uint16_t* words, std::size_t count) {
    using namespace ESS;
    struct Word { uint16_t reg, value; DriverField field; };
    const Word previousWords[] = {
        {Registers::DEFAULT_DIRECTION, previous.direction, DriverField::DIRECTION},
        {Registers::SUBDIVISION, previous.subdivision, DriverField::SUBDIVISION},
        {Registers::WORD_ORDER, previous.wordOrder, DriverField::WORD_ORDER},
        {Registers::SOFT_LIMIT_ENABLE, previous.softLimitEnable, DriverField::SOFT_LIMIT_ENABLE},
        {Registers::OVER_LIMIT_STOP, previous.overLimitStop, DriverField::OVER_LIMIT_STOP},
        {Registers::INPUT_POLARITY, previous.inputPolarity, DriverField::INPUT_POLARITY},
        {Registers::INPUT_X0_FUNCTION, previous.inputFunctions[0], DriverField::INPUT_X0},
        {Registers::INPUT_X1_FUNCTION, previous.inputFunctions[1], DriverField::INPUT_X1},
        {Registers::INPUT_X2_FUNCTION, previous.inputFunctions[2], DriverField::INPUT_X2},
        {Registers::INPUT_X3_FUNCTION, previous.inputFunctions[3], DriverField::INPUT_X3},
        {Registers::CONTROL_ALGORITHM, previous.algorithm, DriverField::CONTROL_ALGORITHM},
        {Registers::ENCODER_RESOLUTION, previous.encoderResolution, DriverField::CONFIGURED_ENCODER}
    };
    uint32_t changed = 0;
    for (const auto& word : previousWords)
        changed |= changedWindowWord(first, words, count, word.reg, word.value, word.field);
    return changed;
}
uint32_t changedDriverWindow(const ESS::DriverObservation& previous, uint16_t first,
                             const uint16_t* words, std::size_t count) {
    const auto group = previous.group;
    const bool tuning = ESS::isTuningGroup(group);
    const uint16_t registers[] = {ESS::Registers::DEFAULT_DIRECTION, ESS::Registers::SUBDIVISION,
        ESS::Registers::WORD_ORDER, ESS::Registers::SOFT_LIMIT_ENABLE, ESS::Registers::OVER_LIMIT_STOP,
        ESS::Registers::PV_TRIGGER_MODE, ESS::Registers::EXTERNAL_POSITION_MODE,
        ESS::Registers::INPUT_POLARITY, ESS::Registers::INPUT_X0_FUNCTION, ESS::Registers::INPUT_X1_FUNCTION,
        ESS::Registers::INPUT_X2_FUNCTION, ESS::Registers::INPUT_X3_FUNCTION,
        ESS::Registers::OUTPUT_POLARITY, ESS::Registers::OUTPUT_Y0_FUNCTION,
        ESS::Registers::OUTPUT_Y1_FUNCTION, ESS::Registers::CUSTOM_OUTPUT};
    const uint8_t start = group == ESS::DriverGroup::IO ? 7 : 0;
    const uint8_t end = tuning ? ESS::tuningFieldCount(group) : group == ESS::DriverGroup::IO ? 16 :
        group == ESS::DriverGroup::CONTROL_SETTINGS ? 8 : 7;
    uint32_t changed = 0;
    for (uint8_t slot = start; slot < end; ++slot) {
        ESS::TuningParameterInfo info;
        const uint16_t reg = tuning ?
            (ESS::tuningParameterInfo(ESS::tuningParameter(group, slot), info) ? info.reg : 0) :
            group == ESS::DriverGroup::CONTROL_SETTINGS ?
            static_cast<uint16_t>(ESS::Registers::CONTROL_ALGORITHM + slot) : registers[slot];
        changed |= changedWindowWord(first, words, count, reg, previous.raw[slot], ESS::driverFieldAt(slot, group));
    }
    if (group == ESS::DriverGroup::DRIVE) for (uint8_t i = 0; i < 2; ++i) {
        changed |= changedWindowWord(first, words, count, ESS::Registers::POSITIVE_SOFT_LIMIT + i,
            previous.positiveWords[i], ESS::DriverField::POSITIVE_LIMIT);
        changed |= changedWindowWord(first, words, count, ESS::Registers::NEGATIVE_SOFT_LIMIT + i,
            previous.negativeWords[i], ESS::DriverField::NEGATIVE_LIMIT);
    }
    return changed;
}
void invalidateSelectedIdentity(App& a, const App::Record& record, uint64_t now) {
    a.identity.operationId = 0;
    a.positionStartSpeedRelation = PositionStartSpeedRelation();
    invalidateDriverAssumptions(a, record.address, 0, now, &record);
}
// A checked window can disprove the other binding even if a later read fails.
void reconcileReadBindings(App& a, const App::Record& record, uint64_t now) {
    const auto& read = record.read;
    const bool identity = read.kind == ESS::ReadKind::IDENTITY;
    if ((!identity && read.kind != ESS::ReadKind::CONFIG) || !read.completedSteps ||
        record.serialGeneration != a.serial.generation) return;
    const auto step = read.completedSteps - 1;
    const auto& observed = read.observations[step];
    const auto differs = [&](const ESS::ReadStepObservation& prior) {
        return observed.first != prior.first || observed.count != prior.count || observed.length != prior.length ||
            std::memcmp(observed.raw, prior.raw, observed.length);
    };
    if (Probe::sameTarget(read.target, a.axis.target)) {
        if (identity) {
            if (a.selectedIdentity.length && differs(a.selectedIdentity))
                invalidateSelectedIdentity(a, record, now);
            a.selectedIdentity = observed;
        } else if (!identity && record.groupChild && a.configuration.operationId &&
                   read.operationId > a.configuration.operationId && differs(a.configuration.provenance[step])) {
            uint16_t words[5] = {}; std::size_t count = 0;
            if (ESS::parseRegisters(observed.raw, observed.length, record.address, observed.count, words, 5, count))
                invalidateDriverAssumptions(a, record.address,
                    changedConfigWindow(a.configuration.raw, observed.first, words, count), now, &record);
        }
    }
    if (record.groupChild || !a.group.declared) return;
    auto* member = groupMember(a, record.address);
    if (!member || !Probe::sameTarget(read.target, member->axis.target)) return;
    const auto previous = identity ? member->identity.operationId : member->configuration.operationId;
    if (!previous || read.operationId <= previous) return;
    const auto& prior = identity ? member->identity.provenance : member->configuration.provenance[step];
    if (!differs(prior)) return;
    if (identity) member->identity.operationId = 0;
    invalidateMemberConfiguration(a, record.address, now);
}
void reconcileConfigRead(App& a, App::Record& record, uint64_t now) {
    if (record.read.kind != ESS::ReadKind::CONFIG || record.address != a.axis.target.address ||
        record.configurationGeneration != a.axis.generation || record.read.target.generation != a.bindingGeneration ||
        record.operationId <= a.configuration.operationId || record.operationId <= a.driverSettings.operationId ||
        record.operationId <= a.ioSettings.operationId || record.operationId <= a.controlSettings.operationId) return;
    uint32_t changed = 0;
    for (uint8_t step = 0; step < record.read.completedSteps; ++step) {
        const auto& evidence = record.read.observations[step];
        uint16_t words[5] = {}; std::size_t count = 0;
        if (!ESS::parseRegisters(evidence.raw, evidence.length, record.address, evidence.count, words, 5, count)) continue;
        if ((a.configuration.operationId || record.effectsInvalidated) && Probe::sameTarget(a.configuration.target, record.read.target))
            changed |= changedConfigWindow(a.configuration.raw, evidence.first, words, count);
        for (const auto* cache : {&a.driverSettings, &a.ioSettings, &a.controlSettings})
            if ((cache->operationId || record.effectsInvalidated) && Probe::sameTarget(cache->target, record.read.target))
                changed |= changedDriverWindow(*cache, evidence.first, words, count);
    }
    changed &= ~record.driverEffects;
    if (changed) {
        record.driverEffects |= changed;
        record.effectsInvalidated = true;
        invalidateDriverAssumptions(a, record.address, changed, now, &record);
        // Reconcile this private collection record only. Its public observations
        // retain the generation and raw evidence originally supplied by the owner.
        record.configurationGeneration = a.axis.generation;
    }
}
void reconcileDriverRead(App& a, App::Record& record, uint64_t now) {
    if (record.kind != App::OperationKind::DRIVER || record.driver.kind != ESS::DriverKind::READ ||
        segmentGroup(record.driver.group) || !record.driver.completedSteps) return;
    const bool tuning = ESS::isTuningGroup(record.driver.group);
    const auto& cache = tuning ? tuningCache(a, record.driver.group) : record.driver.group == ESS::DriverGroup::IO ?
        a.ioSettings : record.driver.group == ESS::DriverGroup::CONTROL_SETTINGS ? a.controlSettings : a.driverSettings;
    const bool selected = !record.singleSettingSession && record.address == a.axis.target.address &&
        record.configurationGeneration == a.axis.generation && record.driver.target.generation == a.bindingGeneration &&
        record.operationId > cache.operationId && record.operationId > a.configuration.operationId;
    // A checked window can contradict a different binding even if a later read fails.
    auto* member = !tuning && a.group.declared && record.serialGeneration == a.serial.generation ?
        groupMember(a, record.address) : nullptr;
    if (member && (!member->configuration.operationId || record.operationId <= member->configuration.operationId ||
                   !Probe::sameTarget(member->axis.target, record.driver.target))) member = nullptr;
    if (!selected && !member) return;
    uint32_t changed = 0;
    for (uint8_t step = 0; step < record.driver.completedSteps; ++step) {
        const auto& evidence = record.driver.observations[step];
        uint16_t words[5] = {}; std::size_t count = 0;
        if (!ESS::parseRegisters(evidence.raw, evidence.length, record.address, evidence.count, words, 5, count)) continue;
        if (member && changedConfigWindow(member->configuration.raw, evidence.reg, words, count)) {
            invalidateMemberConfiguration(a, record.address, now);
            member = nullptr;
        }
        if (!selected) continue;
        if ((cache.operationId || record.effectsInvalidated) && cache.group == record.driver.group &&
            Probe::sameTarget(cache.target, record.driver.target))
            changed |= changedDriverWindow(cache, evidence.reg, words, count);
        else if (!tuning && (a.configuration.operationId || record.effectsInvalidated) &&
                 Probe::sameTarget(a.configuration.target, record.driver.target))
            changed |= changedConfigWindow(a.configuration.raw, evidence.reg, words, count);
    }
    changed &= ~record.driverEffects;
    if (changed) {
        record.driverEffects |= changed;
        record.effectsInvalidated = true;
        invalidateDriverAssumptions(a, record.address, changed, now, &record, record.driver.group);
        record.configurationGeneration = a.axis.generation;
    }
}
void observeCommunication(App& a, const Rtu::Completion& result) {
    const bool checked = result.outcome == Rtu::Outcome::SUCCESS || result.outcome == Rtu::Outcome::DEVICE_REJECTED;
    if (!checked || !result.transport.closureQualified || result.transport.txAccepted != result.txLength ||
        result.transport.startedUs > result.transport.closureEarliestUs ||
        result.transport.closureEarliestUs > result.transport.closureLatestUs ||
        result.transport.closureLatestUs > nowUs() ||
        result.expected.targetGeneration != a.bindingGeneration ||
        (a.communicationKnown && result.transport.closureLatestUs < a.communicationLatestUs)) return;
    a.communicationKnown = true;
    a.knownTargets[result.expected.address / 8] |= static_cast<uint8_t>(1U << (result.expected.address % 8));
    a.communicationTarget.id = result.expected.target;
    a.communicationTarget.address = result.expected.address;
    a.communicationTarget.generation = result.expected.targetGeneration;
    a.communicationEarliestUs = result.transport.startedUs;
    a.communicationLatestUs = result.transport.closureLatestUs;
}
MotorControlRS::ReadEvent readEvent(const App::Record& record, ReadEventKind kind) {
    MotorControlRS::ReadEvent event; event.target = record.read.target;
    event.operationId = record.operationId; event.step = record.read.step; event.kind = kind;
    return event;
}
void reconcileVelocityParameters(App& a, const App::Record& record) {
    if (record.serialGeneration != a.serial.generation || record.read.target.generation != a.bindingGeneration) return;
    if (record.read.kind == ESS::ReadKind::VELOCITY_PARAMETERS &&
        Probe::sameTarget(record.read.target, a.axis.target) &&
        record.read.configurationGeneration == a.axis.generation &&
        record.operationId > a.velocityParameters.operationId) {
        ESS::VelocityParametersObservation observed;
        if (ESS::getVelocityParameters(record.read, observed)) {
            const auto& prior = a.velocityParameters;
            auto& qualification = a.velocityPrerequisites;
            const bool same = prior.operationId && Probe::sameTarget(prior.target, observed.target) &&
                prior.configurationGeneration == observed.configurationGeneration;
            const bool rampChanged = (same && (prior.rawAccelerationTime != observed.rawAccelerationTime ||
                prior.rawDecelerationTime != observed.rawDecelerationTime)) ||
                (qualification.configuredRampVerified &&
                 (qualification.accelerationTime != observed.rawAccelerationTime ||
                  qualification.decelerationTime != observed.rawDecelerationTime));
            if (rampChanged) qualification.configuredRampVerified = false;
            if (rampChanged || (same && prior.rawSpeed != observed.rawSpeed))
                qualification.readinessQualified = false;
            a.velocityParameters = observed;
            const uint16_t words[] = {observed.rawSpeed, observed.rawAccelerationTime, observed.rawDecelerationTime};
            rememberParameterSnapshot(a, false, record.operationId, observed.target, record.serialGeneration, words, 3);
            settleParameterWrite(a, Probe::ParameterWriteKind::VELOCITY_RESTORE, observed.target.address,
                                 observed.provenance.attemptedUs);
        }
    }
}
void reconcileHomingParameters(App& a, const App::Record& record) {
    if (record.serialGeneration != a.serial.generation || record.read.target.generation != a.bindingGeneration ||
        record.read.kind != ESS::ReadKind::HOMING_PARAMETERS || !Probe::sameTarget(record.read.target, a.axis.target) ||
        record.read.configurationGeneration != a.axis.generation || record.operationId <= a.homingParameters.operationId) return;
    ESS::HomingParametersObservation observed;
    if (!ESS::getHomingParameters(record.read, observed)) return;
    const auto& prior = a.homingParameters;
    auto& p = a.homePrerequisites;
    const bool same = prior.operationId && Probe::sameTarget(prior.target, observed.target) &&
        prior.configurationGeneration == observed.configurationGeneration;
    const bool auxiliaryChanged = (same && prior.rawAuxiliary != observed.rawAuxiliary) ||
        (p.auxiliaryQualified && observed.rawAuxiliary != static_cast<uint16_t>(p.auxiliary));
    // A stored word differing from the candidate is expected before staging; one changing
    // between reads of this generation means something else wrote it.
    const bool methodChanged = same && prior.rawMethod != observed.rawMethod;
    const bool ratesChanged = same && (prior.rawSearchSpeed != observed.rawSearchSpeed || prior.rawReturnSpeed != observed.rawReturnSpeed);
    const bool rampChanged = same && prior.rawRampTime != observed.rawRampTime;
    const bool offsetChanged = (same && (prior.rawOffsetWords[0] != observed.rawOffsetWords[0] || prior.rawOffsetWords[1] != observed.rawOffsetWords[1])) ||
        (p.zeroOffsetQualified && (observed.rawOffsetWords[0] || observed.rawOffsetWords[1]));
    if (auxiliaryChanged) p.auxiliaryQualified = false;
    if (methodChanged) p.methodQualified = false;
    if (ratesChanged) p.nativeRatesQualified = false;
    if (rampChanged) p.nativeRampQualified = false;
    if (offsetChanged) p.zeroOffsetQualified = false;
    if (auxiliaryChanged || methodChanged || offsetChanged) p.referenceSemanticsQualified = false;
    if (auxiliaryChanged || methodChanged || ratesChanged || rampChanged || offsetChanged) p.readinessQualified = false;
    for (auto& active : a.records) if (active.kind == App::OperationKind::HOME &&
        active.home.state == MotorControlRS::ActionState::ACTIVE) {
        const auto& admitted = active.home.prerequisites;
        if (observed.rawAuxiliary != static_cast<uint16_t>(admitted.auxiliary) ||
            observed.rawMethod != static_cast<uint16_t>(admitted.qualifiedMethod) ||
            observed.rawSearchSpeed != admitted.qualifiedSearchSpeed || observed.rawReturnSpeed != admitted.qualifiedReturnSpeed ||
            observed.rawRampTime != admitted.qualifiedRampTime || observed.rawOffsetWords[0] || observed.rawOffsetWords[1]) {
            ESS::revokeHome(active.home); active.cancelContinuation = true;
            if (active.requestId.owner) a.owner.cancelUnsent(active.requestId, nowUs());
        }
    }
    a.homingParameters = observed;
    const uint16_t words[] = {observed.rawMethod, observed.rawSearchSpeed, observed.rawReturnSpeed, observed.rawRampTime,
                              observed.rawOffsetWords[0], observed.rawOffsetWords[1]};
    rememberParameterSnapshot(a, true, record.operationId, observed.target, record.serialGeneration, words, 6);
    settleParameterWrite(a, Probe::ParameterWriteKind::HOME_RESTORE, observed.target.address, observed.provenance.attemptedUs);
}
// Consume one retained transaction per operation per loop. Intermediate evidence
// is copied into the public context before its owner slot is explicitly released.
// The frontend record reserves terminal storage across the gaps between steps.
// Post-stop settling (ess_position.md#post-stop-settling): after our own stop or
// move a drive at rest can still change its position by one increment, without
// RUNNING, speed or alarm. A position within one increment of the stationary
// sample that ended our observation is that settling, not untriggered motion.
// The unsigned difference needs no signed position encoding.
bool withinSettling(uint32_t position, uint32_t still) {
    return static_cast<uint32_t>(position - still + 1U) <= 2U;
}
bool memberSettling(const App::GroupMember& member, const uint16_t words[2]) {
    uint32_t position = 0, still = 0;
    return member.stillPositionKnown && member.configuration.operationId && member.configuration.wordOrderKnown &&
        ESS::decodeUint32(words, 2, member.configuration.wordOrder, position) &&
        ESS::decodeUint32(member.stillPositionWords, 2, member.configuration.wordOrder, still) &&
        withinSettling(position, still);
}
// A checked observation may revoke another view of the same drive. It never
// refreshes the member cache through the selected-axis route.
void reconcileMemberState(App& a, const App::Record& record, uint8_t block, uint64_t now) {
    if (record.read.kind != ESS::ReadKind::STATE) return;
    auto* member = groupMember(a, record.read.target.address);
    if (!member || !Probe::sameTarget(member->axis.target, record.read.target)) return;
    ESS::StateObservation observed;
    if (!ESS::getStateBlock(record.read, block, observed)) return;
    const auto positionChanged = [&](const Probe::StateCache::Block& prior) {
        return block == static_cast<uint8_t>(ESS::StateBlock::FEEDBACK) && Probe::current(prior, record.read.target) &&
            std::memcmp(observed.rawPositionWords, prior.value.rawPositionWords, sizeof(observed.rawPositionWords));
    };
    const bool motion = block == static_cast<uint8_t>(ESS::StateBlock::MOTION);
    const bool movingFeedback = block == static_cast<uint8_t>(ESS::StateBlock::FEEDBACK) && observed.rawSpeed;
    const auto contradicted = [&](const Probe::StateCache::Block& prior) {
        const bool changedInputs = block == static_cast<uint8_t>(ESS::StateBlock::IO) &&
            (observed.unknownInputBits || (prior.valid && observed.rawInputs != prior.value.rawInputs));
        return positionChanged(prior) || movingFeedback || changedInputs || (motion &&
            (observed.running || observed.released || observed.rawAlarm || observed.alarmFlag || observed.unknownMotionBits ||
             observed.positiveSoftLimit || observed.negativeSoftLimit));
    };
    if (record.groupChild && Probe::sameTarget(a.axis.target, record.read.target)) {
        const auto& selected = a.stateCache.blocks[block];
        if (observed.provenance.latestUs > selected.observedLatestUs && contradicted(selected)) {
            for (auto& cached : a.stateCache.blocks) cached.invalidatedUs = now;
            a.coordinateReference.nativeKnown = false;
        }
    }
    const auto& prior = member->state.blocks[block];
    if (prior.valid && observed.provenance.latestUs <= prior.observedLatestUs) return;
    const bool coordinates = member->axis.originKnown || member->axis.softLimitsKnown || member->coordinate.reference.nativeKnown;
    // As for the selected axis: while our own start or stop still awaits a stationary
    // sample, its tail (a late speed word, RUNNING, settling) is not untriggered
    // motion. After it, settling within one increment of that sample is not either.
    // A release still revokes; admission still requires speed 0.
    const bool moved = positionChanged(prior) && !memberSettling(*member, observed.rawPositionWords);
    const bool revoked = coordinates && ((motion && observed.released) || (!member->motionObservationPending &&
        !triggeredMotion(a, member->address) && (moved || movingFeedback || (motion && observed.running))));
    if (member->motionObservationPending) {
        if (motion && !observed.running) member->stillMotionReadId = record.operationId;
        if (block == static_cast<uint8_t>(ESS::StateBlock::FEEDBACK) && !observed.rawSpeed)
            member->stillSpeedReadId = record.operationId;
        if (member->stillMotionReadId == record.operationId && member->stillSpeedReadId == record.operationId) {
            member->motionObservationPending = false; // One sample: RUNNING clear and speed 0.
            member->stillPositionKnown = true; // Set on the feedback block, after the motion block.
            member->stillPositionWords[0] = observed.rawPositionWords[0];
            member->stillPositionWords[1] = observed.rawPositionWords[1];
        }
    }
    if (revoked) invalidateMemberCoordinates(*member);
    if (revoked || (!record.groupChild && contradicted(prior)))
        for (auto& cached : member->state.blocks) cached.invalidatedUs = now;
}
void advanceReads(App& a, uint64_t sampled) {
    for (auto& record : a.records) {
        if (!record.operationId || record.kind != App::OperationKind::TYPED_READ || record.read.state != ReadState::ACTIVE) continue;
        if (record.requestId.owner) {
            const auto* result = a.owner.result(record.requestId); if (!result) continue;
            const auto kind = result->transport.reason == Rtu::Reason::FRAME ? ReadEventKind::FRAME :
                result->transport.reason == Rtu::Reason::REQUEST_DEADLINE ||
                result->outcome == Rtu::Outcome::QUEUE_EXPIRED || result->outcome == Rtu::Outcome::DISPATCH_EXPIRED ? ReadEventKind::DEADLINE :
                result->outcome == Rtu::Outcome::CANCELLED ? ReadEventKind::CANCEL :
                ReadEventKind::TRANSPORT_FAILURE;
            auto event = readEvent(record, kind);
            copyCompletion(event, *result);
            if (!ESS::advanceRead(record.read, event, sampled)) {
                // An impossible owner/event envelope is an integration failure.
                // Preserve the captured prefix and terminate; never re-admit it.
                auto failed = readEvent(record, ReadEventKind::TRANSPORT_FAILURE);
                failed.transportDetail = -1;
                failed.txAccepted = event.txAccepted; failed.executionUnknown = true;
                failed.frame = event.frame; failed.length = event.length;
                if (!ESS::advanceRead(record.read, failed, sampled)) continue;
            }
            observeCommunication(a, *result);
            reconcileReadBindings(a, record, sampled);
            if (!record.groupChild) {
                reconcileConfigRead(a, record, sampled);
                reconcileVelocityParameters(a, record);
                reconcileHomingParameters(a, record);
            }
            // The one state request carries every block; harvest them in StateBlock order.
            const uint8_t blocks = record.read.kind == ESS::ReadKind::STATE ? ESS::STATE_BLOCK_COUNT : 0;
            for (uint8_t block = 0; block < blocks; ++block) {
                reconcileMemberState(a, record, block, sampled);
                if (record.groupChild) {
                    // Member reads publish into the member's own cache only.
                    auto* member = groupMember(a, record.read.target.address);
                    if (member && Probe::sameTarget(member->axis.target, record.read.target) &&
                        record.configurationGeneration == member->axis.generation) {
                        Probe::stateResult(member->state, record.read, block, result->transport.startedUs);
                    }
                }
                if (!record.groupChild && record.configurationGeneration == a.axis.generation) {
                    const auto& previous = a.stateCache.blocks[static_cast<uint8_t>(block)];
                    const auto& reference = a.coordinateReference;
                    const bool hadPosition = Probe::current(previous, a.axis.target) && previous.value.pairKnown &&
                        (!reference.nativeKnown || previous.observedLatestUs >= reference.observedUs);
                    const auto previousPosition = previous.value.rawPosition;
                    const auto previousSuccess = previous.observedLatestUs;
                    const auto before = previous;
                    Probe::stateResult(a.stateCache, record.read, block, result->transport.startedUs);
                    if (block == static_cast<uint8_t>(ESS::StateBlock::FEEDBACK) &&
                        a.stateCache.blocks[block].observedEarliestUs != before.observedEarliestUs) a.previousFeedback = before;
                    const auto& current = a.stateCache.blocks[static_cast<uint8_t>(block)];
                    // Homing's correlated zero replaces older feedback as the baseline.
                    // Zero/nonzero is order/sign neutral; no unresolved pair conversion
                    // is needed to detect departure from that qualified zero witness.
                    const bool leftZero = reference.nativeKnown && reference.nativePosition == 0 &&
                        current.observedLatestUs >= reference.observedUs &&
                        (current.value.rawPositionWords[0] || current.value.rawPositionWords[1]);
                    const bool moved = hadPosition && current.value.pairKnown && current.value.rawPosition != previousPosition &&
                        !(a.stillPositionKnown && withinSettling(current.value.rawPosition, a.stillPosition));
                    if (block == static_cast<uint8_t>(ESS::StateBlock::FEEDBACK) && Probe::current(current, a.axis.target) &&
                        current.observedLatestUs > previousSuccess && (moved || leftZero) && coordinateKnowledge(a) &&
                        !a.bootCoordinates && !a.motionObservationPending && !triggeredMotion(a, a.axis.target.address)) invalidateAxis(a);
                }
            }
            // The standalone RAM zero is a fixed counter offset. Enabled
            // feedback changes (including servo settling/quantization) do
            // not reset that counter. Release, unexpected running, clear,
            // configuration changes and unresolved encoding still invalidate
            // through their evidence paths; homed references stay strict.
            if (!record.groupChild && record.read.kind == ESS::ReadKind::STATE &&
                record.configurationGeneration == a.axis.generation) {
                if (record.read.state == ReadState::SUCCEEDED && a.motionObservationPending) {
                    const auto& motion = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
                    const auto& feedback = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::FEEDBACK)];
                    if (Probe::fresh(motion, a.axis.target, sampled, a.observationAgeUs()) &&
                        Probe::fresh(feedback, a.axis.target, sampled, a.observationAgeUs()) &&
                        feedback.value.pairKnown && !motion.value.running && !feedback.value.rawSpeed) {
                        a.motionObservationPending = false;
                        a.stillPositionKnown = true; a.stillPosition = feedback.value.rawPosition; // Settling baseline.
                    }
                }
            }
            if (record.read.state != ReadState::ACTIVE) continue;
            a.owner.release(record.requestId); record.requestId = Rtu::RequestId();
        }
        if (record.cancelContinuation || record.read.target.generation != a.bindingGeneration ||
            (record.read.kind == ESS::ReadKind::STATE && record.configurationGeneration != recordGeneration(a, record))) {
            ESS::advanceRead(record.read, readEvent(record, ReadEventKind::CANCEL), sampled);
        } else if (sampled >= record.deadlineUs) {
            ESS::advanceRead(record.read, readEvent(record, ReadEventKind::DEADLINE), sampled);
        } else if (!a.owner.needsRecovery() && !uart.needsRecovery()) {
            admitStep(a, record, sampled); // Queue pressure defers; no admitted frame is retried.
        }
    }
}
void updateActionReservation(App& a, App::Record& record) {
    using namespace MotorControlRS;
    if (!terminal(a, record)) return;
    record.motionUnresolved = (record.kind == App::OperationKind::MOVE &&
        (record.move.uncertain || record.move.interruption == ESS::PositionInterruption::INTERRUPT_CURRENT) &&
        (record.move.triggerEvidence.txAccepted || record.move.triggerEvidence.executionUnknown)) ||
        (record.kind == App::OperationKind::VELOCITY && (record.velocity.uncertain || record.velocity.needsStop) && record.velocity.triggerEvidence.txAccepted) ||
        (record.kind == App::OperationKind::HOME && record.home.uncertain && record.home.triggerEvidence.txAccepted);
    switch (record.kind) {
    case App::OperationKind::HOME: {
        record.axisReserved = false;
        if (record.home.uncertain)
            noteActionConflict(a, record.address);
        if (!record.cancelContinuation && a.axis.generation && record.address == a.axis.target.address &&
            record.configurationGeneration == a.axis.generation && record.home.target.generation == a.bindingGeneration) {
            MotorControlRS::AxisReference reference;
            if (ESS::getHomeReference(record.home, nowUs(), a.observationAgeUs(), reference)) {
                // Only the derived cache is reconciled. Historical operation/evidence remain immutable.
                reference.configurationGeneration = a.axis.generation;
                a.coordinateReference = reference;
                noteSoftLimitHome(a, record);
            }
        }
        return;
    }
    case App::OperationKind::DRIVER: {
        driverEffects(a, record, record.driver.effects, nowUs());
        record.axisReserved = false;
        noteSoftLimitWrite(a, record);
        const bool update = record.driver.kind == ESS::DriverKind::UPDATE;
        if (record.singleSettingSession) { // Single-field history is not a DRIVE cache or motion profile.
            if (update) adoptConfirmedWords(a, record, nullptr);
            return;
        }
        const bool segment = segmentGroup(record.driver.group);
        const bool tuning = ESS::isTuningGroup(record.driver.group);
        // Wired bench 15: the first checked read per drive and host session is pinned.
        if (record.driver.kind == ESS::DriverKind::READ && (tuning || record.driver.group == ESS::DriverGroup::CONTROL_SETTINGS) &&
            ESS::getDriver(record.driver, a.driverObserved)) pinSettingRead(a, a.driverObserved);
        auto& cache = tuning ? tuningCache(a, record.driver.group) : segment ? a.segmentSettings : record.driver.group == ESS::DriverGroup::IO ? a.ioSettings : record.driver.group == ESS::DriverGroup::CONTROL_SETTINGS ? a.controlSettings : a.driverSettings;
        if (update) adoptConfirmedWords(a, record, segment ? nullptr : &cache); // Segment records are indexed.
        // Wired bench 08: a DRIVE read of a group member records its 0x0050 and
        // 0x0051 for the input-start arm; the member's other caches are unchanged.
        if (record.driver.kind == ESS::DriverKind::READ && record.driver.group == ESS::DriverGroup::DRIVE &&
            record.driver.target.generation == a.bindingGeneration)
            if (auto* member = groupMember(a, record.address))
                if (record.memberGeneration && record.memberGeneration == member->axis.generation &&
                    record.operationId > member->modeOperationId && ESS::getDriver(record.driver, a.driverObserved)) {
                    member->modeKnown = true;
                    member->positionMode = a.driverObserved.raw[6]; member->pvTriggerMode = a.driverObserved.raw[5];
                    member->modeOperationId = record.operationId; member->modeGeneration = member->axis.generation;
                }
        // Wired bench 13 and 14: a PT or PV record read of a group member, for the group arms.
        if (record.driver.kind == ESS::DriverKind::READ && (record.driver.group == ESS::DriverGroup::POSITION_SEGMENT ||
            record.driver.group == ESS::DriverGroup::SPEED_SEGMENT) && record.driver.target.generation == a.bindingGeneration)
            if (auto* member = groupMember(a, record.address)) {
                auto& slot = *member->record(record.driver.group);
                if (record.memberGeneration && record.memberGeneration == member->axis.generation &&
                    record.operationId > slot.operationId && ESS::getDriver(record.driver, a.driverObserved)) {
                    const auto& o = a.driverObserved;
                    slot.known = true; slot.index = o.segmentIndex;
                    std::memcpy(slot.words, o.raw, sizeof(slot.words));
                    slot.operationId = record.operationId; slot.generation = member->axis.generation;
                    uint64_t earliest = UINT64_MAX;
                    for (const auto& e : o.provenance) if (e.count && e.attemptedUs < earliest) earliest = e.attemptedUs;
                    slot.observedUs = earliest == UINT64_MAX ? 0 : earliest;
                }
            }
        if (record.driver.kind == ESS::DriverKind::READ && record.address == a.axis.target.address &&
            record.configurationGeneration == a.axis.generation && record.driver.target.generation == a.bindingGeneration &&
            record.operationId > cache.operationId && record.operationId > a.configuration.operationId &&
            ESS::getDriver(record.driver, a.driverObserved)) {
            const auto& observed = a.driverObserved;
            uint32_t changed = 0;
            const uint8_t first = record.driver.group == ESS::DriverGroup::IO ? 7 : 0;
            const uint8_t end = tuning ? ESS::tuningFieldCount(record.driver.group) : record.driver.group == ESS::DriverGroup::IO ? 16 : record.driver.group == ESS::DriverGroup::CONTROL_SETTINGS ? 8 : 7;
            if (segment) {
                cache = observed;
                return; // Different indexed records do not invalidate a shared scale.
            }
            // Prefer a current configuration read over invalidated driver raw
            // history. Keep the historical baseline after a host-only tuple
            // change when neither observation is current.
            if (cache.target.id && (cache.operationId || !a.configuration.operationId) &&
                cache.group == observed.group && Probe::sameTarget(cache.target, observed.target)) {
                for (uint8_t i = first; i < end; ++i)
                    if (cache.raw[i] != observed.raw[i]) changed |= static_cast<uint32_t>(ESS::driverFieldAt(i, record.driver.group));
                if (record.driver.group == ESS::DriverGroup::DRIVE &&
                    (std::memcmp(cache.positiveWords, observed.positiveWords, sizeof(observed.positiveWords)) ||
                     std::memcmp(cache.negativeWords, observed.negativeWords, sizeof(observed.negativeWords))))
                    changed |= static_cast<uint32_t>(ESS::DriverField::POSITIVE_LIMIT) | static_cast<uint32_t>(ESS::DriverField::NEGATIVE_LIMIT);
            } else if (!tuning && a.configuration.target.id && Probe::sameTarget(a.configuration.target, observed.target)) {
                if (record.driver.group == ESS::DriverGroup::DRIVE) changed |= driverConfigEffects(a.configuration.raw, observed);
                else if (record.driver.group == ESS::DriverGroup::CONTROL_SETTINGS) changed |= controlConfigEffects(a.configuration.raw, observed);
                else {
                    if (a.configuration.raw.inputPolarity != observed.raw[RAW_INPUT_POLARITY])
                        changed |= static_cast<uint32_t>(ESS::DriverField::INPUT_POLARITY);
                    for (uint8_t i = 0; i < 4; ++i)
                        if (a.configuration.raw.inputFunctions[i] != observed.raw[RAW_INPUT_FUNCTION + i])
                            changed |= INPUT_FUNCTION_FIELD << i;
                }
            }
            changed &= ~record.driverEffects;
            if (changed) invalidateDriverAssumptions(a, record.address, changed, nowUs(), &record, record.driver.group);
            cache = observed;
            // Only the derived cache adopts the reconciled generation.
            cache.configurationGeneration = a.axis.generation;
        }
        return;
    }
    case App::OperationKind::ACTION: case App::OperationKind::MOVE: case App::OperationKind::VELOCITY: break;
    case App::OperationKind::EMPTY: case App::OperationKind::TRANSACTION: case App::OperationKind::TYPED_READ: return;
    }
    // Completion/cancellation does not supply a fresh current position. Neither
    // changes the fixed origin; release, counter clear and configuration still
    // invalidate it through their own effect paths.
    if (((record.kind == App::OperationKind::MOVE && record.move.triggerEvidence.txAccepted) ||
        (record.kind == App::OperationKind::VELOCITY && record.velocity.triggerEvidence.txAccepted)))
        invalidateMotionObservations(a, record.address);
    record.axisReserved = false;
    if (record.kind == App::OperationKind::MOVE && record.move.uncertain) a.rememberedMoveGeneration = 0;
    const uint8_t mask = static_cast<uint8_t>(1U << (record.address % 8));
    bool conflict = false, stopped = false;
    switch (record.kind) {
    case App::OperationKind::VELOCITY:
        conflict = record.velocity.needsStop || record.velocity.uncertain;
        stopped = record.velocity.stop.completion == ActionCompletion::OBSERVED;
        break;
    case App::OperationKind::MOVE: conflict = record.move.uncertain || record.motionUnresolved; break;
    case App::OperationKind::ACTION:
        conflict = record.action.execution == ActionExecution::UNKNOWN ||
            (record.action.execution == ActionExecution::ACKNOWLEDGED && record.action.completion != ActionCompletion::OBSERVED);
        stopped = record.action.request.kind == ActionKind::STOP && record.action.completion == ActionCompletion::OBSERVED;
        break;
    case App::OperationKind::EMPTY: case App::OperationKind::TRANSACTION: case App::OperationKind::TYPED_READ:
    case App::OperationKind::HOME: case App::OperationKind::DRIVER: break; // Handled above.
    }
    if (conflict) noteActionConflict(a, record.address, record.kind == App::OperationKind::MOVE);
    if (stopped) {
        // A new checked stopped-state report reconciles conflicts; historical
        // interrupted outcomes and their execution uncertainty stay unchanged.
        a.actionConflicts[record.address / 8] &= static_cast<uint8_t>(~mask);
        a.moveConflicts[record.address / 8] &= static_cast<uint8_t>(~mask);
        for (auto& previous : a.records)
            if (previous.address == record.address && terminal(a, previous)) previous.motionUnresolved = false;
        invalidateMotionObservations(a, record.address);
    }
}
MotorControlRS::Status advanceOperation(App::Record& record, const MotorControlRS::ActionEvent& event, uint64_t now) {
    switch (record.kind) {
    case App::OperationKind::HOME: return ESS::advanceHome(record.home, event, now);
    case App::OperationKind::DRIVER: return ESS::advanceDriver(record.driver, event, now);
    case App::OperationKind::VELOCITY: return ESS::advanceVelocity(record.velocity, event, now);
    case App::OperationKind::MOVE: return ESS::advanceMove(record.move, event, now);
    case App::OperationKind::ACTION: return ESS::advanceAction(record.action, event, now);
    case App::OperationKind::EMPTY: case App::OperationKind::TRANSACTION: case App::OperationKind::TYPED_READ: break;
    }
    return MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG, 0, "record has no action sequence");
}
bool invalidatesMotion(const App::Record& record) {
    switch (record.kind) {
    case App::OperationKind::VELOCITY: return record.velocity.step == 0;
    case App::OperationKind::MOVE:
        return record.move.step <= record.move.triggerStep &&
            !(record.move.request.setup == MotorControlRS::MoveSetup::VERIFY_AND_UPDATE && record.move.step == 0);
    case App::OperationKind::ACTION: return record.action.step == 0;
    case App::OperationKind::EMPTY: case App::OperationKind::TRANSACTION: case App::OperationKind::TYPED_READ:
    case App::OperationKind::DRIVER: case App::OperationKind::HOME: return false;
    }
    return false;
}
Probe::Action startRecovery(App&, uint32_t, bool, uint32_t&, uint32_t reservedId = 0);
void tl57BeforeRecovery(App&, uint64_t);
void tl57RecoveryStarted(App&, uint64_t, uint32_t);
void tl57RememberRecovery(App&, const Rtu::RecoveryResult&);
bool tl57OwesStop(const App&);
void lc57BeforeRecovery(App&, uint64_t now);
void lc57RecoveryStarted(App&, uint64_t id, uint32_t operation);
void lc57RememberRecovery(App&, const Rtu::RecoveryResult&);
bool lc57VelocityOwesStop(const App&);
ESS::ActionContext* stopContext(App::Record& record) {
    if (record.kind == App::OperationKind::ACTION && record.action.request.kind == MotorControlRS::ActionKind::STOP)
        return &record.action;
    if (record.kind == App::OperationKind::VELOCITY && record.velocity.phase == ESS::VelocityPhase::STOPPING)
        return &record.velocity.stop;
    return nullptr;
}
// A stop write with no accepted byte may wait for recovery: sending it afterwards
// is its first transmission, not a replay. Anything already on the wire stays
// with its own transaction and outcome.
const Rtu::Completion* settleUnsentStop(App& a, const Rtu::RequestId& id, uint64_t now) {
    const auto* settled = a.owner.result(id);
    if (!settled) {
        if (!a.owner.cancelUnsent(id, now)) return nullptr;
        settled = a.owner.result(id);
    }
    return settled && !settled->transport.txAccepted && !settled->transport.txComplete && !settled->executionUnknown ?
        settled : nullptr;
}

void holdStop(App& a, App::Record& record, uint64_t now) {
    const auto* stop = stopContext(record);
    if (!stop || stop->state != MotorControlRS::ActionState::ACTIVE || stop->step != 0 ||
        stop->execution != MotorControlRS::ActionExecution::NOT_TRANSMITTED ||
        stop->writeEvidence.txAccepted || stop->writeEvidence.executionUnknown ||
        record.stopHeld || record.stopRecoveryId || record.discoveryStop || record.cancelContinuation) return;
    if (record.requestId.owner) {
        const auto* settled = settleUnsentStop(a, record.requestId, now);
        if (!settled) return;
        record.stopBeforeRecovery = *settled;
        record.stopBeforeRecoveryKnown = true;
        observeCommunication(a, *settled);
        if (!a.owner.release(record.requestId)) return;
        record.requestId = Rtu::RequestId();
    }
    record.stopHeld = true;
}
void endHeldStop(App::Record& record, ReadEventKind kind, int32_t detail, uint64_t now) {
    record.stopHeld = false;
    auto event = actionEvent(record, kind);
    event.transport.transportDetail = detail;
    advanceOperation(record, event, now);
}
// One recovery per held stop and one FC06 after it. Failure is terminal with
// execution=not_transmitted; only a new explicit stop tries again.
void serviceHeldStop(App& a, App::Record& record, uint64_t now) {
    if (record.cancelContinuation) { endHeldStop(record, ReadEventKind::CANCEL, 0, now); return; }
    if (now >= record.deadlineUs) { endHeldStop(record, ReadEventKind::DEADLINE, 0, now); return; }
    if (record.stopRecoveryId && a.recovery.id && record.stopRecoveryId != a.recovery.id) {
        endHeldStop(record, ReadEventKind::TRANSPORT_FAILURE, -2, now);
        return;
    }
    if (a.owner.recovering()) {
        record.stopRecoveryId = a.recovery.id;
        record.stopRecoveryOperationId = a.recovery.operationId;
        return;
    }
    if (a.owner.needsRecovery() || uart.needsRecovery()) {
        uint32_t recovery = 0;
        // One bus recovery serves all held stops, including an explicit stop
        // that took over a group's fallback obligation.
        const uint32_t reserved = a.group.move.result.pending ? a.group.move.fallbackRecoveryId : 0;
        if (!record.stopRecoveryId && startRecovery(a, 0, true, recovery, reserved) == Probe::Action::OK) {
            if (reserved) a.group.move.fallbackRecoveryId = 0;
            record.stopRecoveryId = a.recovery.id;
            record.stopRecoveryOperationId = recovery;
        } else endHeldStop(record, ReadEventKind::TRANSPORT_FAILURE, -2, now);
        return;
    }
    if (record.kind == App::OperationKind::VELOCITY) {
        auto target = record.velocity.stop.target;
        if (target.generation != a.bindingGeneration) {
            target.generation = a.bindingGeneration;
            if (!ESS::rebindVelocityStop(record.velocity, target, now)) {
                endHeldStop(record, ReadEventKind::TRANSPORT_FAILURE, -3, now);
                return;
            }
        }
        ESS::PreparedVelocity work;
        if (!ESS::nextVelocity(record.velocity, now, work) || work.kind != ESS::ActionWork::TRANSACTION) {
            endHeldStop(record, ReadEventKind::TRANSPORT_FAILURE, -3, now);
            return;
        }
        const auto admitted = admitVelocityStep(a, record, work, now);
        if (admitted == Probe::Action::OK) record.stopHeld = false;
        else if (admitted != Probe::Action::RESULTS_FULL && admitted != Probe::Action::QUEUE_FULL)
            endHeldStop(record, ReadEventKind::TRANSPORT_FAILURE, -4, now);
        return;
    }
    // Recovery changed the binding generation. The operation, policy and fixed
    // deadline are unchanged; started_us becomes this preparation of the frame.
    MotorControlRS::ReadTarget target = record.action.target; target.generation = a.bindingGeneration;
    ESS::ActionContext prepared;
    ESS::PreparedAction work;
    if (!ESS::prepareAction(prepared, target, record.operationId, record.action.request, now, record.deadlineUs, record.action.options) ||
        !ESS::nextAction(prepared, now, work) || work.kind != ESS::ActionWork::TRANSACTION) {
        endHeldStop(record, ReadEventKind::TRANSPORT_FAILURE, -3, now);
        return;
    }
    const auto admitted = admitActionStep(a, record, work, now);
    if (admitted == Rtu::BusAdmission::ACCEPTED) { record.action = prepared; record.stopHeld = false; }
    else if (admitted != Rtu::BusAdmission::URGENT_FULL) endHeldStop(record, ReadEventKind::TRANSPORT_FAILURE, -4, now);
}
void cancelInvalidPositionClears(App& a, uint64_t now) {
    for (auto& record : a.records) {
        if (record.kind != App::OperationKind::ACTION || record.action.request.kind != MotorControlRS::ActionKind::CLEAR_POSITION ||
            terminal(a, record) || record.action.step != 0 ||
            (record.requestId.owner && a.owner.txAccepted(record.requestId))) continue;
        if (positionClearQualificationValid(a) && positionClearReadiness(a, record.address, now) &&
            Probe::sameTarget(record.action.target, a.positionClearQualification.target) &&
            record.configurationGeneration == a.positionClearQualification.configurationGeneration) continue;
        record.cancelContinuation = true;
        if (record.requestId.owner) a.owner.cancelUnsent(record.requestId, now);
    }
}
void cancelInvalidReleases(App& a, uint64_t now) {
    for (auto& record : a.records) {
        if (!record.releaseAfterStopId || terminal(a, record) || record.action.step != 0 ||
            (record.requestId.owner && a.owner.txAccepted(record.requestId))) continue;
        if (releaseFactsValid(a, record.releasePrerequisites, now) && failedTransmittedStop(a, record.releaseAfterStopId)) continue;
        record.cancelContinuation = true;
        if (record.requestId.owner) a.owner.cancelUnsent(record.requestId, now);
    }
}
// Applies the cache and coordinate effects of a write whose TX the owner accepted.
void txAcceptedEffects(App& a, App::Record& record, uint64_t now) {
    if (record.kind == App::OperationKind::HOME && !record.effectsInvalidated && a.owner.txAccepted(record.requestId)) {
        record.effectsInvalidated = true;
        invalidateAxis(a, &record);
        if (auto* member = groupMember(a, record.address)) invalidateMemberCoordinates(*member);
        record.configurationGeneration = a.axis.generation;
        a.homePrerequisites = ESS::HomePrerequisites();
        invalidateObservations(a, record.address, now);
    }
    if (record.kind == App::OperationKind::DRIVER && record.driver.kind == ESS::DriverKind::UPDATE &&
        a.owner.txAccepted(record.requestId)) {
        ESS::PreparedDriver work;
        if (ESS::nextDriver(record.driver, record.driver.servicedUs, work) && work.write)
            for (const auto& progress : record.driver.progress)
                if (progress.selected && progress.reg == work.reg)
                    driverEffects(a, record, static_cast<uint32_t>(progress.field), now);
    }
    if (((record.kind == App::OperationKind::MOVE && record.move.step == record.move.triggerStep) ||
        (record.kind == App::OperationKind::VELOCITY && record.velocity.phase == ESS::VelocityPhase::TRIGGER)) &&
        a.owner.txAccepted(record.requestId)) {
        if (record.address == a.axis.target.address) {
            a.coordinateReference.nativeKnown = false;
            a.simpleEndpointKnown = false;
        }
        if (auto* member = groupMember(a, record.address)) {
            member->coordinate.reference.nativeKnown = false;
            member->motionObservationPending = true;
        }
    }
    if (!record.effectsInvalidated && invalidatesMotion(record) && a.owner.txAccepted(record.requestId)) {
        record.effectsInvalidated = true;
        if (record.kind == App::OperationKind::MOVE && record.move.step < record.move.triggerStep) {
            a.rememberedMoveGeneration = 0;
            storedWordsChanged(a, record.address);
        }
        invalidateObservations(a, record.address, now, true);
        if (record.kind == App::OperationKind::ACTION && (record.action.request.kind == MotorControlRS::ActionKind::RELEASE ||
            record.action.request.kind == MotorControlRS::ActionKind::CLEAR_POSITION)) {
            if (a.axis.target.address == record.address) invalidateAxis(a);
            if (auto* member = groupMember(a, record.address)) invalidateMemberCoordinates(*member);
        }
        if (startsEnableWait(record)) {
            auto& wait = a.enableWaits[record.address];
            wait = App::EnableWait();
            wait.target = record.action.target; wait.serialTuple = record.serialTuple;
            wait.serialGeneration = record.serialGeneration; wait.operationId = record.operationId;
            // Preserve the existing origin: first service that sees accepted TX.
            wait.observedUs = now;
            wait.untilUs = now > UINT64_MAX - a.enableWaitUs() ? UINT64_MAX : now + a.enableWaitUs();
            wait.execution = MotorControlRS::ActionExecution::UNKNOWN;
        }
    }
}

void advanceActions(App& a, uint64_t now) {
    cancelInvalidHomes(a, now);
    cancelInvalidReleases(a, now);
    cancelInvalidPositionClears(a, now);
    for (auto& record : a.records) {
        // A cancelled held stop can finish before its recovery. Keep the later
        // recovery outcome as independent evidence even for terminal records.
        if (record.stopRecoveryId && !record.stopRecoveryResult.id)
            if (const auto* recovered = a.owner.recoveryResult(record.stopRecoveryId))
                record.stopRecoveryResult = *recovered;
        if (record.discoveryStop && a.discovery.owned) {
            if (now < record.deadlineUs && a.discovery.phase != Probe::DiscoveryPhase::INTERLOCK) continue;
            record.discoveryStop = false;
            advanceOperation(record, actionEvent(record, now >= record.deadlineUs ?
                ReadEventKind::DEADLINE : ReadEventKind::TRANSPORT_FAILURE), now);
            updateActionReservation(a, record);
        }
        if (record.discoveryStop) {
            record.discoveryStop = false;
            record.serialTuple = a.serial.active; record.serialGeneration = a.serial.generation;
            if (!a.discovery.restored || a.owner.needsRecovery() || uart.needsRecovery())
                advanceOperation(record, actionEvent(record, ReadEventKind::TRANSPORT_FAILURE), now);
            updateActionReservation(a, record);
        }
        if (!sequenced(record) || terminal(a, record)) continue;
        if (a.owner.needsRecovery() || uart.needsRecovery()) holdStop(a, record, now);
        if (record.stopHeld) {
            serviceHeldStop(a, record, now);
            updateActionReservation(a, record);
            continue;
        }
        // A prepared group member waits for its turn; the group sends its first frame.
        if (record.groupWaiting && !record.cancelContinuation) {
            updateActionReservation(a, record);
            continue;
        }
        if (record.interruptWaiting && !settlePositionInterrupt(a, record, now)) {
            updateActionReservation(a, record);
            continue;
        }
        // Reads queued ahead of this write may contradict its admitted stopped/
        // input policy. Settle an unsent cancellation before the owner can TX.
        // Once any write byte is accepted, preserve its outcome and readback.
        if (record.singleSettingSession && record.driver.kind == ESS::DriverKind::UPDATE && record.driver.step == 0 &&
            (!record.requestId.owner || !a.owner.txAccepted(record.requestId)) && !singleSettingPolicy(a, now)) {
            record.cancelContinuation = true;
            if (record.requestId.owner) a.owner.cancelUnsent(record.requestId, now);
        }
        if (record.singleSettingSession && (record.configurationGeneration != a.axis.generation ||
            record.driver.target.generation != a.bindingGeneration || record.serialGeneration != a.serial.generation)) {
            record.cancelContinuation = true;
            if (record.requestId.owner) a.owner.cancelUnsent(record.requestId, now);
        }
        if (record.requestId.owner) {
            txAcceptedEffects(a, record, now);
            const auto* result = a.owner.result(record.requestId); if (!result) continue;
            const auto kind = result->transport.reason == Rtu::Reason::FRAME ? ReadEventKind::FRAME :
                result->transport.reason == Rtu::Reason::REQUEST_DEADLINE ||
                result->outcome == Rtu::Outcome::QUEUE_EXPIRED || result->outcome == Rtu::Outcome::DISPATCH_EXPIRED ? ReadEventKind::DEADLINE :
                result->outcome == Rtu::Outcome::CANCELLED ? ReadEventKind::CANCEL : ReadEventKind::TRANSPORT_FAILURE;
            auto event = actionEvent(record, kind);
            copyCompletion(event.transport, *result);
            event.txComplete = result->transport.txComplete;
            if (record.kind == App::OperationKind::MOVE && record.move.step == record.move.triggerStep) {
                // The start write's physical TX completion, for measured group spreads.
                record.triggerTxComplete = result->transport.txComplete;
                record.triggerTxEndUs = result->transport.txEndUs;
                record.triggerTxUncertaintyUs = result->transport.txUncertaintyUs;
            }
            // Checked FC03/FC10 replies have distinct request/response wire forms.
            // FC06 retains uncertain source evidence unless the adapter/user
            // explicitly established echo exclusion. Analyzer qualification is
            // independent of admission and never fabricated here.
            event.responseConfirmed = kind == ReadEventKind::FRAME &&
                (result->outcome == Rtu::Outcome::SUCCESS || result->outcome == Rtu::Outcome::DEVICE_REJECTED) &&
                result->transport.closureQualified &&
                result->transport.txComplete && (writeResponseConfirmed || result->expected.function != 6);
            if (!advanceOperation(record, event, now)) {
                auto failed = actionEvent(record, ReadEventKind::TRANSPORT_FAILURE);
                failed.transport.transportDetail = -1;
                failed.transport.txAccepted = event.transport.txAccepted;
                failed.transport.executionUnknown = true;
                failed.transport.frame = event.transport.frame; failed.transport.length = event.transport.length;
                failed.txComplete = event.txComplete;
                if (!advanceOperation(record, failed, now)) continue;
            }
            if (startsEnableWait(record) && event.transport.step == 0 &&
                a.enableWaits[record.address].operationId == record.operationId) {
                auto& wait = a.enableWaits[record.address];
                wait.write = record.action.writeEvidence;
                wait.execution = record.action.execution;
            }
            observeCommunication(a, *result);
            if (record.kind == App::OperationKind::MOVE && record.groupChild) {
                // A member's staging can change the stored words of the selected drive.
                if (record.move.uncertain && record.address == a.axis.target.address) a.rememberedMoveGeneration = 0;
            } else if (record.kind == App::OperationKind::MOVE) {
                const auto& move = record.move;
                if (record.storedPosition.target.id && move.execution == MotorControlRS::ActionExecution::ACKNOWLEDGED &&
                    !move.uncertain && (move.stagingApplied || move.verificationKnown ||
                        move.request.setup == MotorControlRS::MoveSetup::USE_STORED))
                    record.storedPosition.qualified = true;
                if (move.uncertain) a.rememberedMoveGeneration = 0;
                else if ((move.stagingApplied || move.verificationKnown) &&
                    move.prepared.configurationGeneration == a.axis.generation &&
                    move.target.generation == a.bindingGeneration && record.serialGeneration == a.serial.generation) {
                    const uint16_t* words = move.stagingApplied ? move.words : move.verificationWords;
                    std::memcpy(a.rememberedMoveWords, words, sizeof(a.rememberedMoveWords));
                    a.rememberedMoveGeneration = move.prepared.configurationGeneration;
                    a.rememberedMoveBinding = move.target.generation; a.rememberedMoveSerial = record.serialGeneration;
                }
            }
            a.owner.release(record.requestId); record.requestId = Rtu::RequestId();
            continueSingleSetting(a, record, now);
            reconcileDriverRead(a, record, now);
        }
        if (!terminal(a, record)) {
            if (record.cancelContinuation || actionEvent(record, ReadEventKind::CANCEL).transport.target.generation != a.bindingGeneration ||
                (record.kind == App::OperationKind::MOVE &&
                    (record.move.admission == ESS::MoveAdmission::NATIVE_INTENT ? record.move.stored.configurationGeneration :
                     record.move.prepared.configurationGeneration) != recordGeneration(a, record)) ||
                (record.kind == App::OperationKind::VELOCITY && record.velocity.phase != ESS::VelocityPhase::STOPPING &&
                    record.velocity.request.configurationGeneration != a.axis.generation) ||
                (record.kind == App::OperationKind::HOME && (!a.axis.generation || record.configurationGeneration != a.axis.generation)))
                advanceOperation(record, actionEvent(record, ReadEventKind::CANCEL), now);
            else if (stopContext(record) && stopContext(record)->step > 0 &&
                (a.owner.needsRecovery() || uart.needsRecovery()))
                advanceOperation(record, actionEvent(record, ReadEventKind::TRANSPORT_FAILURE), now);
            else if (record.kind == App::OperationKind::VELOCITY) {
                // Evidence above is consumed before elapsed time. A borrowed
                // admitted token must settle before stop changes its correlation.
                ESS::serviceVelocity(record.velocity, now);
                if (!terminal(a, record) && !a.owner.needsRecovery() && !uart.needsRecovery()) {
                    ESS::PreparedVelocity work;
                    if (ESS::nextVelocity(record.velocity, now, work) && work.kind == ESS::ActionWork::TRANSACTION) {
                        const auto admitted = admitVelocityStep(a, record, work, now);
                        if (admitted != Probe::Action::OK && admitted != Probe::Action::QUEUE_FULL &&
                            admitted != Probe::Action::RESULTS_FULL && admitted != Probe::Action::RECOVERY_REQUIRED)
                            advanceOperation(record, actionEvent(record, ReadEventKind::TRANSPORT_FAILURE), now);
                    }
                }
            }
            else if (now >= record.deadlineUs)
                advanceOperation(record, actionEvent(record, ReadEventKind::DEADLINE), now);
            else if (!a.owner.needsRecovery() && !uart.needsRecovery()) {
                switch (record.kind) {
                case App::OperationKind::HOME: {
                    ESS::PreparedHome work;
                    const auto next = ESS::nextHome(record.home, now, work);
                    if (!next) advanceOperation(record, actionEvent(record, ReadEventKind::DEADLINE), now);
                    else if (work.kind == ESS::ActionWork::TRANSACTION) {
                        const auto admitted = admitHomeStep(a, record, work, now);
                        if (admitted != Probe::Action::OK && admitted != Probe::Action::QUEUE_FULL &&
                            admitted != Probe::Action::RESULTS_FULL && admitted != Probe::Action::RECOVERY_REQUIRED)
                            advanceOperation(record, actionEvent(record, ReadEventKind::TRANSPORT_FAILURE), now);
                    }
                    break;
                }
                case App::OperationKind::MOVE: {
                    ESS::PreparedMove work;
                    const auto next = ESS::nextMove(record.move, now, work);
                    if (!next && next.detail == static_cast<int32_t>(MotorControlRS::MoveError::READINESS))
                        advanceOperation(record, actionEvent(record, ReadEventKind::DEADLINE), now);
                    // The group admits its members' observation polls, oldest eligible first.
                    else if (record.groupChild && record.move.step > record.move.triggerStep) {}
                    else if (next && work.kind == ESS::ActionWork::TRANSACTION) {
                        const auto admitted = admitMoveStep(a, record, work, now);
                        if (admitted == Probe::Action::OK) record.interruptWaiting = false;
                    }
                    break;
                }
                case App::OperationKind::DRIVER: {
                    ESS::PreparedDriver work;
                    const auto next = ESS::nextDriver(record.driver, now, work);
                    if (!next) advanceOperation(record, actionEvent(record, ReadEventKind::DEADLINE), now);
                    else if (work.kind == ESS::ActionWork::TRANSACTION)
                        admitDriverStep(a, record, work, now);
                    break;
                }
                case App::OperationKind::ACTION: {
                    ESS::PreparedAction work;
                    if (ESS::nextAction(record.action, now, work) && work.kind == ESS::ActionWork::TRANSACTION)
                        admitActionStep(a, record, work, now); // Pressure defers unadmitted work, never replays a frame.
                    break;
                }
                case App::OperationKind::EMPTY: case App::OperationKind::TRANSACTION:
                case App::OperationKind::TYPED_READ: case App::OperationKind::VELOCITY: break;
                }
            }
        }
        updateActionReservation(a, record);
    }
}
// One path for explicit recovery and the recovery a held stop starts. A delivered
// terminal result is released by the next attempt. An automatic attempt moves an
// undelivered result aside so output pressure cannot delay a stop.
Probe::Action startRecovery(App& a, uint32_t commandId, bool automatic, uint32_t& operationId, uint32_t reservedId) {
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    if (!reservedId && !a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    if (a.bindingGeneration == UINT32_MAX) return Probe::Action::IDS_EXHAUSTED;
    if (!automatic && a.recoveryDisplaced.operationId && !a.recoveryDisplaced.delivered) return Probe::Action::RESULTS_FULL;
    if (a.recovery.operationId) {
        const auto* finished = a.owner.recoveryResult(a.recovery.id);
        if (!finished || (!a.recovery.delivered && !automatic)) return Probe::Action::RESULTS_FULL;
        for (auto& record : a.records)
            if (record.stopRecoveryId == a.recovery.id) record.stopRecoveryResult = *finished;
        lc57RememberRecovery(a, *finished);
        tl57RememberRecovery(a, *finished);
        if (!a.recovery.delivered) {
            a.recovery.retained = *finished;
            a.recoveryDisplaced = a.recovery;
        }
        a.owner.releaseRecovery(a.recovery.id);
        a.recovery = App::Recovery();
    }
    const uint64_t now = uart.sample(); uint64_t id = 0;
    for (auto& record : a.records)
        if (!terminal(a, record)) holdStop(a, record, now);
    lc57BeforeRecovery(a, now);
    tl57BeforeRecovery(a, now);
    if (a.owner.recover(now, now + RECOVERY_BUDGET_US, id) != Rtu::RecoveryAdmission::ACCEPTED) return Probe::Action::FAILED;
    // Recovery invalidates the scan's saved generation, including work that
    // has not reached the owner yet. Settle any admitted query and restore the
    // original tuple, but never resume old candidates after recovery.
    if (a.discovery.owned) a.discovery.cancelRequested = true;
    // A past-silent scan with silence restores only after this explicit
    // recovery, admitted once the scan has ended in INTERLOCK.
    if (a.discovery.owned && a.discovery.phase == Probe::DiscoveryPhase::INTERLOCK &&
        a.discovery.boundaryRequired && !a.discovery.boundaryCrossed && !automatic)
        a.discovery.boundaryRecoveryId = id;
    a.commissioningConfirmedGeneration = 0; // Recovery requires a new explicit candidate observation.
    a.persistenceConfirmedGeneration = 0;
    // A witness still needs its historical snapshot. The binding change
    // invalidates its use for SAVE or any further witness request.
    if (!a.witness.lease) a.persistenceBaselineKnown = false;
    ++a.bindingGeneration;
    // Recovery invalidates every earlier probe, including results delivered
    // later. A reserved recovery ID need not be the newest allocated ID.
    a.known = a.ok = a.modelKnown = false;
    a.cacheOperationId = a.modelOperationId = a.nextOperationId ? a.nextOperationId - 1 : UINT32_MAX;
    a.observedEarliestUs = a.observedLatestUs = a.deliveredUs = 0;
    invalidateAxis(a);
    invalidateGroupFacts(a, now);
    a.monitorState.settings.enabled = false; a.monitorState.remaining = 0;
    for (auto& record : a.records) if (record.operationId && record.kind == App::OperationKind::TYPED_READ &&
        record.read.state == ReadState::ACTIVE && !record.requestId.owner)
        ESS::advanceRead(record.read, readEvent(record, ReadEventKind::CANCEL), now);
    for (auto& record : a.records) if (sequenced(record) && !terminal(a, record) && !record.stopHeld) {
        record.cancelContinuation = true;
        if (!record.requestId.owner) {
            advanceOperation(record, actionEvent(record, ReadEventKind::CANCEL), now);
            updateActionReservation(a, record);
        }
    }
    a.recovery.serialTuple = a.serial.active; a.recovery.serialGeneration = a.serial.generation;
    a.recovery.id = id; a.recovery.commandId = commandId;
    a.recovery.operationId = reservedId ? reservedId : a.nextOperationId++;
    lc57RecoveryStarted(a, id, a.recovery.operationId);
    tl57RecoveryStarted(a, id, a.recovery.operationId);
    a.recovery.deadlineUs = now + RECOVERY_BUDGET_US;
    a.recovery.automatic = a.recovery.delivered = automatic;
    a.recoveryGuardUntilUs = std::max(a.recoveryGuardUntilUs, now + RECOVER_US);
    operationId = a.recovery.operationId;
    // Attach at admission, even if recovery finishes before the next service.
    // A later explicit recovery cannot extend an old stop's one-attempt budget.
    for (auto& record : a.records) if (record.stopHeld) {
        if (record.stopRecoveryId) {
            endHeldStop(record, record.cancelContinuation ? ReadEventKind::CANCEL :
                now >= record.deadlineUs ? ReadEventKind::DEADLINE : ReadEventKind::TRANSPORT_FAILURE, -2, now);
            updateActionReservation(a, record);
        } else {
            record.stopRecoveryId = id;
            record.stopRecoveryOperationId = operationId;
        }
    }
    if (!automatic) a.latestOperationId = operationId;
    return Probe::Action::OK;
}
// Wired bench 18: a velocity run whose start may have reached the drive owes its
// own timed stop. Explicit recovery would cancel that continuation and send no
// stop, leaving the drive running; it is refused busy instead. The run's held-
// stop path performs the one recovery its stop needs, and once the run ends,
// recovery is admitted again. A run still staging (no start sent) is cancelled
// as before.
bool velocityOwesStop(const App& a) {
    if (lc57VelocityOwesStop(a) || tl57OwesStop(a)) return true;
    for (const auto& record : a.records) {
        if (!record.operationId || record.kind != App::OperationKind::VELOCITY || terminal(a, record)) continue;
        const auto phase = record.velocity.phase;
        if (phase == ESS::VelocityPhase::OBSERVING || phase == ESS::VelocityPhase::STOPPING ||
            (phase == ESS::VelocityPhase::TRIGGER && record.requestId.owner && a.owner.txAccepted(record.requestId)))
            return true;
    }
    return false;
}
// The console `recover` command calls submitRecovery, then owns the result.
Probe::Action recover(void* context, uint32_t commandId, uint32_t& operationId) {
    const auto admitted = submitRecovery(operationId);
    if (!admitted) return consoleResult(admitted);
    auto& a = *static_cast<App*>(context);
    a.recovery.commandId = commandId; a.recovery.programmatic = false;
    return Probe::Action::OK;
}
#include "SimpleMotionApp.h"
#include "PositionStageApp.h"
bool memberCurrent(const App& a, const App::GroupMember& member);
bool groupBusy(const App& a);
#include "GroupCoordinatesApp.h"
#include "GroupApp.h"
#include "ProfileCandidateApp.h"
#include "ParameterWriteApp.h"
#include "InputStartApp.h"
#include "TargetPairApp.h"
MotorControlRS::ReadEvent discoveryEvent(const Rtu::Completion& result, uint32_t operation) {
    MotorControlRS::ReadEvent event;
    event.operationId = operation;
    event.kind = result.transport.reason == Rtu::Reason::FRAME ? ReadEventKind::FRAME :
        result.outcome == Rtu::Outcome::CANCELLED ? ReadEventKind::CANCEL : ReadEventKind::TRANSPORT_FAILURE;
    copyCompletion(event, result);
    return event;
}
MotorControlRS::ProbeOutcome probeTransportOutcome(const Rtu::Completion& result) {
    using MotorControlRS::ProbeOutcome;
    if (result.transport.reason == Rtu::Reason::NO_RESPONSE) return ProbeOutcome::NO_RESPONSE;
    if (result.transport.reason == Rtu::Reason::REQUEST_DEADLINE || result.outcome == Rtu::Outcome::QUEUE_EXPIRED ||
        result.outcome == Rtu::Outcome::DISPATCH_EXPIRED) return ProbeOutcome::DEADLINE;
    if (result.transport.reason == Rtu::Reason::LENGTH) return ProbeOutcome::MALFORMED;
    if (result.transport.reason == Rtu::Reason::TIMING_UNCERTAIN || result.transport.reason == Rtu::Reason::GAP)
        return ProbeOutcome::TIMING_UNQUALIFIED;
    return ProbeOutcome::TRANSPORT_ERROR;
}
void invalidateTl57ForWrite(App&, const Rtu::Expectation&);
// TL57 serial commissioning words (TL-USER p. 17): software address, format and
// baud code. Lc57App.h and Tl57App.h both use them.
constexpr uint16_t TL57_SOFTWARE_ADDRESS = 0x0020, TL57_SERIAL_FORMAT = 0x0021, TL57_BAUD_CODE = 0x0028;
#include "Lc57App.h"
#include "Tl57App.h"

bool lookup(void* context, uint32_t operationId, Probe::ResultView& out) {
    App& a = *static_cast<App*>(context); if (!operationId) operationId = a.latestOperationId;
    if (operationId) if (auto* record = tl57Record(a, operationId)) {
        out = Probe::ResultView();
        out.operationId = operationId; out.commandId = record->commandId; out.address = record->address;
        out.serialTuple = record->serialTuple; out.serialGeneration = record->serialGeneration;
        out.pending = !record->settled;
        const bool stale = !currentTl57(a, *record);
        if (record->jog) { record->jog->stale = stale; out.tl57Jog = record->jog; }
        else if (record->move) { record->move->stale = stale; out.tl57Move = record->move; }
        else if (record->settings) { record->settings->stale = stale; out.tl57Settings = record->settings; }
        else if (record->home) { record->home->stale = stale; out.tl57Home = record->home; }
        else if (record->action.action.operationId) { record->action.stale = stale; out.tl57Action = &record->action; }
        else if (record->read.read.operationId) { record->read.stale = stale; out.tl57Read = &record->read; }
        else { record->result.stale = stale; out.tl57Probe = &record->result; }
        return true;
    }
    if (operationId) if (const auto* record = lc57Record(a, operationId)) {
        out = Probe::ResultView();
        out.operationId = operationId; out.commandId = record->commandId; out.address = record->address;
        out.serialTuple = record->serialTuple; out.serialGeneration = record->serialGeneration;
        out.pending = !record->settled;
        if (record->velocity) out.lc57Velocity = record->velocity;
        else if (record->position) out.lc57Position = record->position;
        else if (record->home) out.lc57Home = record->home;
        else if (record->settings) out.lc57Settings = record->settings;
        else if (record->actionOperation) out.lc57Action = &record->action;
        else if (record->typed) out.lc57Read = &record->read;
        else out.lc57Probe = &record->result;
        return true;
    }
    if (operationId && operationId == a.targetPair.view.operationId) {
        const auto& s = a.targetPair;
        out = Probe::ResultView(); out.targetPair = &s.view; out.pending = s.view.pending;
        out.commandId = s.commandId; out.operationId = operationId; out.address = s.view.target.address;
        out.serialTuple = s.serialTuple; out.serialGeneration = s.view.serialGeneration; return true;
    }
    if (operationId && operationId == a.profileCandidate.view.operationId) {
        const auto& s = a.profileCandidate;
        copyCandidate(s, a.candidateOutput); out = Probe::ResultView();
        out.profileStage = &a.candidateOutput; out.pending = s.view.pending;
        out.commandId = s.commandId; out.operationId = operationId; out.address = s.view.target.address;
        out.serialTuple = s.serialTuple; out.serialGeneration = s.view.serialGeneration; return true;
    }
    if (const auto* group = groupOperation(a, operationId)) {
        out = Probe::ResultView();
        out.operationId = operationId; out.commandId = group->result.commandId;
        out.serialTuple = group->serialTuple; out.serialGeneration = group->serialGeneration;
        out.group = &group->result; out.pending = group->result.pending; return true;
    }
    if (operationId && operationId == a.simple.view.operationId) {
        out = Probe::ResultView(); out.operationId = operationId;
        out.commandId = a.simple.view.commandId; out.address = a.simple.view.address;
        out.pending = a.simple.view.pending; out.simpleMotion = &a.simple.view; return true;
    }
    if (operationId && operationId == a.recovery.operationId) {
        out = Probe::ResultView();
        out.operationId = operationId; out.commandId = a.recovery.commandId;
        out.serialTuple = a.recovery.serialTuple; out.serialGeneration = a.recovery.serialGeneration; out.recovery = true;
        const auto* result = a.owner.recoveryResult(a.recovery.id);
        out.pending = !result; if (result) out.recoveryResult = *result; return true;
    }
    if (operationId && operationId == a.recoveryDisplaced.operationId) {
        out = Probe::ResultView();
        out.operationId = operationId; out.commandId = a.recoveryDisplaced.commandId;
        out.serialTuple = a.recoveryDisplaced.serialTuple; out.serialGeneration = a.recoveryDisplaced.serialGeneration;
        out.recovery = true; out.recoveryResult = a.recoveryDisplaced.retained; return true;
    }
    const auto* record = findRecord(a, operationId); if (!record || record->monitored) return false;
    out = Probe::ResultView();
    out.serialTuple = record->serialTuple; out.serialGeneration = record->serialGeneration;
    out.commandId = record->commandId; out.operationId = operationId; out.address = record->address;
    out.captureRead = record->captureRead; out.experimentRead = record->experimentRead;
    out.exceptionRead = record->exceptionRead;
    out.stopRecoveryOperationId = record->stopRecoveryOperationId;
    if (record->stopRecoveryResult.id) out.stopRecovery = &record->stopRecoveryResult;
    if (record->stopBeforeRecoveryKnown) out.stopBeforeRecovery = &record->stopBeforeRecovery;
    switch (record->kind) {
    case App::OperationKind::EMPTY: return false;
    case App::OperationKind::TRANSACTION: break;
    case App::OperationKind::HOME: {
        out.homeContext = &record->home; out.pending = !terminal(a, *record);
        out.interruptedByStop = record->interruptedByStop; return true;
    }
    case App::OperationKind::DRIVER: {
        out.driverContext = &record->driver; out.pending = !terminal(a, *record); return true;
    }
    case App::OperationKind::VELOCITY: {
        out.velocityContext = &record->velocity; out.pending = resultPending(a, *record);
        out.interruptedByStop = record->interruptedByStop; return true;
    }
    case App::OperationKind::MOVE: {
        out.moveContext = &record->move; out.pending = !terminal(a, *record);
        out.moveRelation = record->moveRelation;
        out.interruptedByStop = record->interruptedByStop; return true;
    }
    case App::OperationKind::ACTION: {
        out.actionContext = &record->action; out.pending = resultPending(a, *record);
        out.ordinaryStop = record->action.request.kind == MotorControlRS::ActionKind::STOP && !record->groupChild;
        out.stopEscalation = record->stopEscalation; out.replacedOperationId = record->replacedOperationId;
        out.interruptedByStop = record->interruptedByStop; return true;
    }
    case App::OperationKind::TYPED_READ: {
        out.typedRead = &record->read; out.pending = record->read.state == ReadState::ACTIVE;
        return true;
    }
    }
    const auto* result = a.owner.result(record->requestId); out.pending = !result; if (!result) return true;
    Probe::ProbeResult& p = out.probe;
    p.captureRead = record->captureRead; p.experimentRead = record->experimentRead;
    p.exceptionRead = record->exceptionRead;
    p.transport = result->transport; p.outcome = result->outcome; p.executionUnknown = result->executionUnknown;
    p.cancellation = result->cancellation; p.codecChecked = p.transport.reason == Rtu::Reason::FRAME;
    p.codec = result->validation; p.rx = result->raw; p.rxLength = p.transport.rxLength;
    if (record->broadcastFrame) {
        p.broadcast = true;
        p.broadcastFrame = static_cast<Probe::BroadcastFrame>(record->broadcastFrame - 1);
        const bool unread = Probe::unreadFrame(p.broadcastFrame);
        p.broadcastAddress = unread ? record->address : 0;
        p.silenceUs = BROADCAST_WINDOW_US;
        p.txLength = sizeof(BROADCAST_FRAMES[0]);
        std::memcpy(a.viewTx, unread ? record->unreadTx : BROADCAST_FRAMES[record->broadcastFrame - 1], p.txLength);
    } else
    p.txLength = record->captureRead ? MotorControlRS::ESS_RS::buildReadRegisters(record->address,
        Probe::CAPTURE_FIRST, Probe::CAPTURE_WORDS, a.viewTx, sizeof(a.viewTx)) :
        record->experimentRead ? MotorControlRS::ESS_RS::buildExperimentRead(record->address,
        Probe::EXPERIMENT_FIRST, Probe::EXPERIMENT_WORDS, a.viewTx, sizeof(a.viewTx)) :
        record->exceptionRead ? ESS::buildExceptionRead(record->address,
        static_cast<ESS::ExceptionRead>(record->exceptionRead), a.viewTx, sizeof(a.viewTx)) :
        MotorControlRS::ESS_RS::buildProbe(record->address, a.viewTx, sizeof(a.viewTx));
    p.tx = a.viewTx;
    if (p.codecChecked) {
        if (record->exceptionRead) {
            p.exceptionReplyKnown = ESS::parseExceptionRead(p.rx, p.rxLength, record->address,
                static_cast<ESS::ExceptionRead>(record->exceptionRead), p.exceptionReply, &p.frameError).isOk();
        } else if (record->captureRead) {
            uint16_t words[Probe::CAPTURE_WORDS]; std::size_t count = 0;
            MotorControlRS::ESS_RS::parseRegisters(p.rx, p.rxLength, record->address,
                Probe::CAPTURE_WORDS, words, Probe::CAPTURE_WORDS, count, &p.frameError);
        } else if (record->experimentRead) {
            std::size_t count = 0;
            p.wordsKnown = MotorControlRS::ESS_RS::parseRegisters(p.rx, p.rxLength, record->address,
                Probe::EXPERIMENT_WORDS, p.words, Probe::EXPERIMENT_WORDS, count, &p.frameError).isOk() &&
                count == Probe::EXPERIMENT_WORDS;
        } else MotorControlRS::ESS_RS::parseProbe(p.rx, p.rxLength, record->address, p.rawModel, &p.frameError);
    }
    p.timingValid = p.transport.closureQualified;
    p.txEndUs = p.transport.txEndUs; p.txUncertaintyUs = p.transport.txUncertaintyUs;
    p.firstRxStartUs = p.transport.firstRxStartUs; p.maxRxUncertaintyUs = p.transport.maxRxUncertaintyUs;
    p.observedEarliestUs = p.transport.closureEarliestUs; p.observedLatestUs = p.transport.closureLatestUs;
    p.deliveredUs = record->deliveredUs; return true;
}
Probe::Action cancel(void* context, uint32_t operationId) {
    App& a = *static_cast<App*>(context);
    if ((!operationId && a.discovery.owned) || (operationId && operationId == a.discovery.operationId)) {
        if (!a.discovery.owned || a.discovery.phase == Probe::DiscoveryPhase::INTERLOCK)
            return Probe::Action::ALREADY_TERMINAL;
        a.discovery.cancelRequested = true;
        if (a.discoveryRequest.owner) a.owner.cancelUnsent(a.discoveryRequest, nowUs());
        return Probe::Action::OK;
    }
    if (!operationId) operationId = a.latestOperationId;
    if (operationId) if (auto* record = tl57Record(a, operationId)) {
        if (record->settled) return Probe::Action::ALREADY_TERMINAL;
        if (record->jog && tl57MayBeJogging(a,*record)) return Probe::Action::UNSUPPORTED;
        record->cancelRequested = true;
        a.owner.cancelUnsent(record->requestId, uart.sample());
        return Probe::Action::OK;
    }
    if (operationId) if (auto* record = lc57Record(a, operationId)) {
        if (record->velocity && record->velocity->velocity.storedSegmentSpeed &&
            (lc57JogMayHaveStarted(a, *record) ||
             (record->velocity->velocity.phase == LC57::VelocityPhase::TRIGGER && record->requestId.owner)))
            return Probe::Action::UNSUPPORTED;
        if (record->settled || (record->prepared.operationId && a.owner.result(record->requestId)))
            return Probe::Action::ALREADY_TERMINAL;
        // An in-flight step settles before local continuation is cancelled.
        record->cancelRequested = true;
        a.owner.cancelUnsent(record->requestId, uart.sample());
        return Probe::Action::OK;
    }
    if (operationId && operationId == a.targetPair.view.operationId) {
        if (!a.targetPair.view.pending) return Probe::Action::ALREADY_TERMINAL;
        cancelTargetPair(a, nowUs());
        return Probe::Action::OK;
    }
    if (operationId && operationId == a.profileCandidate.view.operationId) {
        auto& s = a.profileCandidate;
        if (!s.view.pending) return Probe::Action::ALREADY_TERMINAL;
        s.view.cancelled = true; s.error = "cancelled";
        if (s.request.owner) a.owner.cancelUnsent(s.request, nowUs());
        return Probe::Action::OK;
    }
    if (operationId && operationId == a.simple.view.operationId) {
        if (!a.simple.view.pending) return Probe::Action::ALREADY_TERMINAL;
        cancelSimplePreparation(a, a.simple.view.address, nowUs());
        a.simple.view.interruptedByStop = false;
        if (!a.simple.view.moveOperationId) return Probe::Action::OK;
        operationId = a.simple.view.moveOperationId;
    }
    auto* record = findRecord(a, operationId); if (!record) return Probe::Action::INVALID;
    if (sequenced(*record)) {
        if (terminal(a, *record)) return Probe::Action::ALREADY_TERMINAL;
        if (record->moveRelation.originalOperationId == operationId) {
            auto* replacement = findRecord(a, record->moveRelation.replacementOperationId);
            if (replacement && !terminal(a, *replacement)) {
                replacement->cancelContinuation = true;
                if (replacement->requestId.owner) a.owner.cancelUnsent(replacement->requestId, nowUs());
            }
        }
        record->cancelContinuation = true;
        if (record->kind == App::OperationKind::HOME) ESS::revokeHome(record->home);
        // Local cancellation ends unsent work only. An in-flight frame settles
        // naturally, so cancelling never interlocks the bus before a later stop.
        if (record->requestId.owner) a.owner.cancelUnsent(record->requestId, uart.sample());
        else {
            advanceOperation(*record, actionEvent(*record, ReadEventKind::CANCEL), nowUs());
            updateActionReservation(a, *record);
        }
        return Probe::Action::OK;
    }
    if (record->kind == App::OperationKind::TYPED_READ && record->read.state != ReadState::ACTIVE) return Probe::Action::ALREADY_TERMINAL;
    if (record->kind == App::OperationKind::TYPED_READ && !record->requestId.owner) {
        ESS::advanceRead(record->read, readEvent(*record, ReadEventKind::CANCEL), nowUs());
        return Probe::Action::OK;
    }
    if (record->kind == App::OperationKind::TYPED_READ) {
        record->cancelContinuation = true;
        a.owner.cancelUnsent(record->requestId, uart.sample());
        return Probe::Action::OK;
    }
    if (record->kind == App::OperationKind::TRANSACTION && !record->broadcastFrame) {
        if (terminal(a, *record)) return Probe::Action::ALREADY_TERMINAL;
        record->cancelContinuation = true;
        a.owner.cancelUnsent(record->requestId, uart.sample());
        return Probe::Action::OK;
    }
    const auto result = a.owner.cancel(record->requestId, uart.sample());
    return result == Rtu::Cancel::CANCELLED ? Probe::Action::OK :
        result == Rtu::Cancel::ALREADY_TERMINAL ? Probe::Action::ALREADY_TERMINAL : Probe::Action::INVALID;
}
Probe::Action release(void* context, uint32_t operationId) {
    App& a = *static_cast<App*>(context);
    if (operationId) if (auto* record = tl57Record(a, operationId)) {
        if (!record->settled || record->axisReserved || !record->delivered ||
            (record->requestId.owner && !a.owner.release(record->requestId)))
            return Probe::Action::BUSY;
        record->~Tl57Record(); new (record) App::Tl57Record();
        return Probe::Action::OK;
    }
    if (operationId) if (auto* record = lc57Record(a, operationId)) {
        if (!record->settled || record->axisReserved || !record->delivered ||
            (record->requestId.owner && !a.owner.release(record->requestId)))
            return Probe::Action::BUSY;
        record->~Lc57Record(); new (record) App::Lc57Record();
        return Probe::Action::OK;
    }
    if (operationId && operationId == a.inputStart.view.operationId)
        return releaseInputStart(a) ? Probe::Action::OK : Probe::Action::BUSY;
    if (operationId && operationId == a.targetPair.view.operationId) {
        auto& s = a.targetPair;
        if (s.view.pending || s.request.owner || !s.delivered) return Probe::Action::BUSY;
        s.~TargetPairSession(); new (&s) App::TargetPairSession();
        return Probe::Action::OK;
    }
    if (operationId && operationId == a.profileCandidate.view.operationId) {
        auto& s = a.profileCandidate;
        if (s.view.pending || s.request.owner || !s.delivered) return Probe::Action::BUSY;
        s.~CandidateSession(); new (&s) App::CandidateSession(); return Probe::Action::OK;
    }
    if (auto* group = groupOperation(a, operationId)) return releaseGroup(a, *group);
    if (operationId && (operationId == a.simple.view.operationId || operationId == a.simple.view.moveOperationId ||
        operationId == a.simple.view.driverOperationId))
        return releaseSimpleMotion(a);
    if (operationId && operationId == a.simple.view.readOperationId)
        return Probe::Action::BUSY;
    if (operationId && operationId == a.recovery.operationId) {
        const auto* evidence = a.owner.recoveryResult(a.recovery.id);
        if (!a.recovery.delivered || !evidence) return Probe::Action::BUSY;
        lc57RememberRecovery(a, *evidence);
        tl57RememberRecovery(a, *evidence);
        if (!a.owner.releaseRecovery(a.recovery.id)) return Probe::Action::BUSY;
        a.recovery = App::Recovery(); return Probe::Action::OK;
    }
    if (operationId && operationId == a.recoveryDisplaced.operationId) {
        if (!a.recoveryDisplaced.delivered) return Probe::Action::BUSY;
        a.recoveryDisplaced = App::Recovery(); return Probe::Action::OK;
    }
    auto* record = findRecord(a, operationId); if (!record) return Probe::Action::INVALID;
    const uint32_t peerId = record->moveRelation.originalOperationId == operationId ?
        record->moveRelation.replacementOperationId : record->moveRelation.originalOperationId;
    const auto* peer = findRecord(a, peerId);
    if (peer && !terminal(a, *peer)) return Probe::Action::BUSY;
    if (resultPending(a, *record) || !record->delivered ||
        (record->requestId.owner && !a.owner.release(record->requestId))) return Probe::Action::BUSY;
    clearRecord(*record); return Probe::Action::OK;
}
Probe::Action monitor(void* context, const Probe::MonitorSettings* requested, Probe::MonitorSnapshot& out) {
    App& a = *static_cast<App*>(context);
    // Cached inspection and local cancellation remain available when the host
    // cannot admit traffic. Neither operation depends on UART readiness.
    if (!requested) { out = a.monitorState; return Probe::Action::OK; }
    if (!requested->enabled) {
        a.monitorState.settings.enabled = false; a.monitorState.remaining = 0;
        auto& record = a.records[REQUEST_CAPACITY];
        if (record.operationId && record.read.state == ReadState::ACTIVE && !record.cancelContinuation) {
            cancel(&a, record.operationId); ++a.monitorState.cancelled;
        }
        out = a.monitorState; return Probe::Action::OK;
    }
    if (a.owner.commissioningOwned() || a.discovery.owned || a.targetPair.view.pending) return Probe::Action::BUSY;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned()) return Probe::Action::RECOVERY_REQUIRED;
    if (requested->intervalMs < 100 || requested->intervalMs > 60000 || !requested->count || requested->count > 1000)
        return Probe::Action::INVALID;
    if (a.monitorState.settings.enabled || a.records[REQUEST_CAPACITY].operationId || groupSequencing(a)) return Probe::Action::BUSY;
    if (a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    a.monitorState = Probe::MonitorSnapshot(); a.monitorState.settings = *requested;
    a.monitorState.remaining = requested->count; a.monitorState.nextDueUs = nowUs();
    out = a.monitorState; return Probe::Action::OK;
}
/** One opt-in finite consumer. Its ordinary admissions use the same owner queue;
 * urgent work retains its reserved priority. No catch-up burst or automatic
 * recovery occurs. Each rejected admission consumes one finite attempt. */
void serviceMonitor(App& a, uint64_t sampled) {
    if (!a.monitorState.settings.enabled || a.records[REQUEST_CAPACITY].operationId ||
        sampled < a.monitorState.nextDueUs) return;
    if (!a.monitorState.remaining || a.owner.needsRecovery() || uart.needsRecovery()) {
        a.monitorState.settings.enabled = false; return;
    }
    --a.monitorState.remaining;
    a.monitorState.nextDueUs = sampled + uint64_t(a.monitorState.settings.intervalMs) * 1000;
    uint32_t operation = 0;
    const auto result = startTypedRead(&a, 0, a.axis.target.address, ESS::ReadKind::STATE, operation, true);
    if (result == Probe::Action::OK) {
        ++a.monitorState.admitted; a.monitorState.operationId = operation;
    } else {
        ++a.monitorState.rejected;
        if (!a.monitorState.remaining) a.monitorState.settings.enabled = false;
    }
}
void reset(void* context) {
    static_cast<App*>(context)->runner.clearStats();
#if MOTORCONTROLRS_LOAD_FIXTURE
    loadFixture.resetStats(uart);
#else
    uart.resetStats();
#endif
}
#if MOTORCONTROLRS_LOAD_FIXTURE
Probe::Action load(void* context, const Probe::LoadSettings* requested, Probe::LoadSnapshot& out) {
    App& a = *static_cast<App*>(context);
    if (!fixtureReady) return Probe::Action::UNAVAILABLE;
    if (requested && (a.discovery.owned || a.owner.active() || a.owner.pending() || a.owner.recovering() || reading(a) || acting(a) || a.runner.transmitEnabled())) return Probe::Action::BUSY;
    const auto result = loadFixture.configure(requested, out, uart); out.ready = platformReady;
    if (requested) nextServiceUs = 0;
    return result;
}
#endif
// Local fixture control without bus traffic. It is allowed during motion: a
// wired input may be switched while a move or home runs. A null request shows.
bool inputStartOwnsOutput(const App&, uint8_t output); // InputStartApp.h
Probe::Action benchIoCommand(void* context, const BenchIo::Request* requested, BenchIo::View& view) {
    App& a = *static_cast<App*>(context);
    if (!a.options.benchIo) return Probe::Action::UNAVAILABLE;
    const BenchIo::Request show;
    // An input-start session owns the outputs mapped to its terminal: no other
    // ON reaches them until it is done. OFF always works.
    if (requested && requested->op == BenchIo::Op::ON && (a.witness.lease || pairHeld(a) || inputStartOwnsOutput(a, requested->output))) {
        view = BenchIo::View(); // Review F10: a refused ON makes no port call (prompt 08).
        return Probe::Action::BUSY;
    }
    switch (a.options.benchIo->apply(requested ? *requested : show, view)) {
    case BenchIo::Result::OK: return Probe::Action::OK;
    case BenchIo::Result::INVALID: return Probe::Action::INVALID;
    case BenchIo::Result::FAILED: return Probe::Action::FAILED;
    case BenchIo::Result::UNAVAILABLE: break;
    }
    return Probe::Action::UNAVAILABLE;
}
void invalidateTargetKnowledge(App& a, uint64_t now) {
    std::memset(a.knownTargets, 0, sizeof(a.knownTargets));
    a.selectedIdentity = ESS::ReadStepObservation();
    a.identity.operationId = a.configuration.operationId = 0;
    a.driverSettings.operationId = a.ioSettings.operationId = a.controlSettings.operationId = a.segmentSettings.operationId = 0;
    for (auto& cache : a.tuningSettings) cache.operationId = 0;
    for (auto& block : a.stateCache.blocks) block.invalidatedUs = now;
    invalidateGroupFacts(a, now);
    clearIoQualifications(a, a.axis.target.address);
    a.movePrerequisites.readinessQualified = false;
    a.velocityPrerequisites.readinessQualified = false;
    a.homePrerequisites.readinessQualified = false;
}
void invalidateSerialConfidence(App& a, uint64_t now) {
    a.known = a.ok = a.modelKnown = a.communicationKnown = false;
    a.positionStartSpeedRelation = PositionStartSpeedRelation();
    a.codecChecked = false;
    invalidateTargetKnowledge(a, now);
    // Endpoint/configuration generations and physical uncertainty do not belong
    // to a temporary UART selection. Historical records and host origins survive.
}
// A broadcast may change every drive outside per-target tracking. Treat it as
// an uncertain write to each: drop cached observations, configuration and
// readiness, and expire prepared work and current-position evidence, as the
// profile restoration path does. Fresh checked reads are required afterwards.
void invalidateAfterBroadcast(App& a, uint64_t now) {
    invalidateTargetKnowledge(a, now);
    a.axis.generation = !a.axis.generation || a.axis.generation == UINT32_MAX ? 0 : a.axis.generation + 1;
    a.coordinateReference = MotorControlRS::AxisReference();
    a.simpleEndpointKnown = false; a.motionObservationPending = true;
    a.movePrerequisites = ESS::MovePrerequisites(); a.velocityPrerequisites = ESS::VelocityPrerequisites();
    a.homePrerequisites = ESS::HomePrerequisites(); a.positionClearQualification = PositionClearQualification();
    a.rememberedMoveGeneration = 0;
}
Probe::Action selectTarget(void* context, uint8_t address) {
    using namespace MotorControlRS;
    App& a = *static_cast<App*>(context);
    if (!ESS::isValidAddress(address)) return Probe::Action::INVALID;
    if (a.axis.target.address == address) return Probe::Action::OK;
    if (a.serial.configuring || a.owner.configurationOwned() || a.owner.commissioningOwned() ||
        a.discovery.owned || a.owner.active() || a.owner.pending() || a.owner.recovering() ||
        a.runner.busy() || a.runner.transmitEnabled() || lichuanReserved(a, 0) || reading(a) || acting(a) ||
        a.monitorState.settings.enabled || a.persistenceCapture || a.persistenceRequest.owner ||
        a.persistenceReadRequest.owner || a.commissioningRequest.owner || a.motionProfile.view.pending ||
        a.motionProfile.view.restoreUnsettled || pairHeld(a) || groupSequencing(a))
        return Probe::Action::BUSY;
    if (!a.axis.generation || a.axis.generation == UINT32_MAX || a.bindingGeneration == UINT32_MAX)
        return Probe::Action::IDS_EXHAUSTED;
    AxisConfig candidate;
    candidate.generation = a.axis.generation + 1;
    candidate.target.id = candidate.target.address = address;
    candidate.target.generation = a.bindingGeneration + 1;
    candidate.supportedRelativeBases = 1; // Reviewed ESS actual-position relative basis.
    candidate.units.settings = a.axis.units.settings;
    ++a.bindingGeneration;
    a.axis = candidate;
    // Command scale belongs to the selected axis. Generic desired speed/ramp
    // settings may be reused, but a new target needs its own explicit scale.
    a.simple.desired.scaleKnown = false;
    a.simple.desired.stepsPerTurn = Rational();
    a.coordinateReference = AxisReference();
    a.commandPolarityKnown = true;
    a.positionClearQualification = PositionClearQualification();
    a.movePrerequisites = ESS::MovePrerequisites();
    a.velocityPrerequisites = ESS::VelocityPrerequisites();
    a.homePrerequisites = ESS::HomePrerequisites();
    // The start-speed guard belongs to its address: a possible start-speed write
    // to one drive must not block another, and a relation never transfers.
    a.positionStartSpeedRelationRequired =
        (a.startSpeedRelationRevoked[address / 8] & (1U << (address % 8))) != 0;
    a.commissioningConfirmedGeneration = a.persistenceConfirmedGeneration = 0;
    a.persistenceBaselineKnown = false;
    // The new address starts from the board table, or UNKNOWN without an entry.
    // A host override of the previous address does not carry over.
    a.initialWiring(address, InputWiring::UNKNOWN, a.inputWiring, a.outputWiring, a.inputSources, a.outputSources);
    invalidateSerialConfidence(a, nowUs());
    // Historical contexts and physical uncertainty belong to their original
    // endpoint. Rebinding creates no traffic and does not release either.
    return Probe::Action::OK;
}
void copyWiringState(const App& a, Probe::WiringSnapshot& out) {
    out.target = a.axis.target; out.configurationGeneration = a.axis.generation;
    std::memcpy(out.inputs, a.inputWiring, sizeof(out.inputs));
    std::memcpy(out.outputs, a.outputWiring, sizeof(out.outputs));
    std::memcpy(out.inputSources, a.inputSources, sizeof(out.inputSources));
    std::memcpy(out.outputSources, a.outputSources, sizeof(out.outputSources));
    out.board = a.boardDeclaration(a.axis.target.address);
    out.fixture = a.fixtureState; out.fixtureError = a.fixtureError;
    std::memcpy(out.benchOutputs, a.benchOutputTerminals, sizeof(out.benchOutputs));
    out.benchOutputMap = a.benchOutputMap; out.benchOutputMapError = a.benchOutputMapError;
}
Probe::Action wiring(void* context, const Probe::WiringRequest* requested, Probe::WiringSnapshot& out) {
    using MotorControlRS::InputWiring;
    App& a = *static_cast<App*>(context);
    copyWiringState(a, out);
    if (!requested) return Probe::Action::OK;
    if (requested->terminal >= 6 || requested->state > InputWiring::CONNECTED) return Probe::Action::INVALID;
    auto& declaration = requested->terminal < 4 ? a.inputWiring[requested->terminal] :
        a.outputWiring[requested->terminal - 4];
    auto& source = requested->terminal < 4 ? a.inputSources[requested->terminal] :
        a.outputSources[requested->terminal - 4];
    // An unchanged value keeps its source and its dependent evidence.
    if (declaration == requested->state) return Probe::Action::OK;
    if (a.serial.configuring || a.owner.configurationOwned() || a.owner.commissioningOwned() ||
        a.discovery.owned || a.owner.active() || a.owner.pending() || a.owner.recovering() ||
        a.runner.busy() || a.runner.transmitEnabled() || reading(a) || acting(a) ||
        a.monitorState.settings.enabled || a.persistenceCapture || a.persistenceRequest.owner ||
        a.persistenceReadRequest.owner || a.commissioningRequest.owner || a.motionProfile.view.pending ||
        a.motionProfile.request.owner || pairHeld(a) || groupSequencing(a)) return Probe::Action::BUSY;
    if (!a.axis.generation || a.axis.generation == UINT32_MAX) return Probe::Action::IDS_EXHAUSTED;
    declaration = requested->state;
    source = WiringSource::HOST; // Also when the value returns to the board's: the board copy is separate.
    invalidateAxis(a);
    clearIoQualifications(a, a.axis.target.address); a.positionClearQualification = PositionClearQualification();
    a.movePrerequisites = ESS::MovePrerequisites(); a.velocityPrerequisites = ESS::VelocityPrerequisites();
    a.homePrerequisites = ESS::HomePrerequisites();
    for (auto& block : a.stateCache.blocks) block.invalidatedUs = nowUs();
    // This changes an application declaration only. Drive assignments, binding,
    // stored settings and historical results keep their original evidence.
    copyWiringState(a, out);
    return Probe::Action::OK;
}
bool discoveryStopPending(const App& a) {
    for (std::size_t i = REQUEST_CAPACITY + 1; i < REQUEST_CAPACITY + 1 + URGENT_RECORDS; ++i)
        if (a.records[i].discoveryStop) return true;
    return false;
}
Probe::Action hostSerialImpl(void* context, const Probe::HostRequest* requested, Probe::HostSnapshot& out, bool ownedSession) {
    App& a = *static_cast<App*>(context);
    if (!requested) {
        if (!platformReady) return Probe::Action::UNAVAILABLE;
        out = a.serial; return Probe::Action::OK;
    }
    if ((a.owner.commissioningOwned() || a.discovery.owned) && !ownedSession) return Probe::Action::BUSY;
    const HostTuple tuple = requested->restore ? a.serial.original : requested->tuple;
    if (pairHeld(a)) return Probe::Action::BUSY;
    HostTiming policy;
    if (!Esp32S3Uart::supports(tuple) || !hostTiming(tuple, policy)) return Probe::Action::UNSUPPORTED;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.configuring || a.owner.active() || a.owner.pending() || a.owner.recovering() ||
        a.runner.busy() || a.runner.transmitEnabled() || lichuanReserved(a, 0) || reading(a) ||
        (acting(a) && !(ownedSession && discoveryStopPending(a))) ||
        a.monitorState.settings.enabled || a.motionProfile.view.pending || a.motionProfile.request.owner || groupSequencing(a))
        return Probe::Action::BUSY;
    if (!a.serial.blocked && (a.owner.needsRecovery() || uart.needsRecovery())) return Probe::Action::RECOVERY_REQUIRED;
    if (!a.serial.blocked && a.serial.activeKnown && sameTuple(tuple, a.serial.active)) {
        out = a.serial; return Probe::Action::OK;
    }
    if (a.serial.generation == UINT32_MAX) return Probe::Action::IDS_EXHAUSTED;
    if (!a.owner.configurationOwned() && !a.owner.beginConfiguration(nowUs())) return Probe::Action::BUSY;
    a.serial.configuring = true;
    a.serial.requested = tuple;
    ++a.serial.generation;
    a.persistenceConfirmedGeneration = 0;
    a.persistenceBaselineKnown = false;
    invalidateSerialConfidence(a, nowUs());
    // A first attempt may have refused captured stale RX before touching UART
    // setup. Explicit repair owns its discard; ordinary recovery cannot reopen
    // the configuration lease, and normal tuple changes never discard silently.
    const bool cleared = !a.serial.blocked || uart.configurationBlocked() || uart.clear();
    const bool configured = cleared && uart.reconfigure(tuple);
    const bool settled = configured && a.owner.finishConfiguration(policy.runner, nowUs());
    a.serial.configuring = false;
    a.serial.blocked = !settled;
    a.serial.activeKnown = settled;
    a.serial.actualBaud = settled ? uart.stats().actualBaud : 0;
    if (settled) {
        a.serial.active = tuple; a.serial.timing = policy;
        a.serial.failure = Probe::HostFailure::NONE;
    } else {
        a.serial.failure = requested->restore ? Probe::HostFailure::RESTORE :
            configured ? Probe::HostFailure::RUNNER : Probe::HostFailure::ADAPTER;
    }
    out = a.serial;
    return settled ? Probe::Action::OK : Probe::Action::FAILED;
}

Probe::Action hostSerial(void* context, const Probe::HostRequest* requested, Probe::HostSnapshot& out) {
    return hostSerialImpl(context, requested, out, false);
}
#include "CommunicationApp.h"
#include "PersistenceApp.h"
#include "DiscoveryApp.h"

Probe::Action debugCommand(void* context, const Probe::DebugMode* requested,
                           Probe::DebugSnapshot& out) {
    return static_cast<App*>(context)->debug.command(requested, out);
}
#include "QualificationApp.h"
// The console `communication` and `persistence` routes call the exports.
Probe::Action communicationRoute(void*, const Probe::CommunicationCommand* command, Probe::CommunicationView& out) {
    return consoleResult(communicationSession(command, out));
}
Probe::Action persistenceRoute(void*, const Probe::PersistenceCommand* command, Probe::PersistenceView& out) {
    return consoleResult(persistenceSession(command, out));
}
// The console `arm`, `trigger`, `disarm` and inspect routes call inputStartSession.
Probe::Action inputStartRoute(void* context, const Probe::InputStartCommand& command, const Probe::InputStartView*& out,
                              Probe::InputStartReply& reply) {
    const auto result = consoleResult(inputStartSession(command, reply, nullptr));
    out = &static_cast<App*>(context)->inputStart.view;
    return result;
}
// The console `useaddr`, `axis`/`prepare`, `cancel`, `host` and `motion-profile`
// routes call the exports.
Probe::Action selectRoute(void*, uint8_t address) { return consoleResult(selectAxis(address)); }
MotorControlRS::Status axisRoute(void*, const Probe::AxisCommand& command, Probe::AxisView& view) {
    return hostAxis(command, view);
}
Probe::Action cancelRoute(void*, uint32_t operationId) { return consoleResult(cancelOperation(operationId)); }
Probe::Action hostSerialRoute(void*, const Probe::HostRequest* requested, Probe::HostSnapshot& out) {
    return consoleResult(hostSerialSetting(requested, out));
}
Probe::Action motionProfileRoute(void*, Probe::MotionProfileCommand command, Probe::MotionProfileView& out) {
    return consoleResult(motionProfileSession(command, out));
}
Probe::Host host(App* a) {
    Probe::Host h; h.context = a; h.emitLine = emit; h.snapshot = snapshot; h.enableWaitMs = a->options.enableWaitMs;
    h.startProbe = probe; h.startCaptureRead = captureRead; h.startExperimentRead = experimentRead;
    h.startExceptionRead = consoleExceptionRead; h.recover = recover; h.resetStats = reset;
    h.startTl57Probe = startTl57Probe;
    h.startTl57Read = startTl57Read;
    h.startTl57Action = startTl57Action;
    h.startTl57Jog = startTl57Jog;
    h.startTl57Move = startTl57Move;
    h.startTl57Settings = startTl57Settings;
    h.tl57SerialTransition = tl57SerialTransition;
    h.startTl57Home = startTl57Home;
    h.startLc57Probe = startLc57Probe;
    h.startLc57Read = startLc57Read;
    h.startLc57Action = startLc57Action;
    h.startLc57Position = startLc57Position;
    h.startLc57Settings = startLc57Settings;
    h.startLc57Home = startLc57Home;
    h.startLc57Velocity = startLc57Velocity;
    h.lc57Qualification = lc57QualificationCommand;
    h.startTypedRead = typedRead;
    h.beginInteractiveWork = recycleInteractiveResults;
    h.startAction = startAction; h.startReleaseAfterStop = startReleaseAfterStop;
    h.startMove = startMove; h.startVelocity = startVelocity; h.startDriver = driverCommand; h.startHome = startHome;
    h.settingsRefusal = settingsRefusalCommand;
    h.inspectHomeQualification = [](void*, ESS::HomePrerequisites& output, bool& valid) {
        return inspectHomeQualification(output, valid);
    };
    h.inspectPositionClearQualification = [](void*, PositionClearQualification& output, bool& valid) {
        return inspectPositionClearQualification(output, valid);
    };
    h.qualification = qualificationCommand;
    h.startPositionInterrupt = startPositionInterrupt;
    h.simpleMotion = simpleMotion;
    h.monitor = monitor; h.motionProfile = motionProfileRoute; h.parameterWrite = parameterWriteCommand; h.velocityLimits = velocityLimitsCommand; h.positionLimits = positionLimitsCommand; h.positionLimitsCase = positionLimitsCaseOf; h.candidates = candidatesCommand; h.inputStart = inputStartRoute; h.stageProfile = startProfileCandidate; h.debug = debugCommand;
    h.axis = axisRoute; h.hostSerial = hostSerialRoute; h.selectTarget = selectRoute;
    h.targetPair = startTargetPair;
    h.ioQualification = ioQualificationCommand;
    h.wiring = wiring;
    if (a->options.benchIo) h.benchIo = benchIoCommand;
    h.communication = communicationRoute; h.persistence = persistenceRoute;
    h.communicationFacts = communicationFactsCommand; h.persistenceFacts = persistenceFactsCommand;
    h.persistenceNode = persistenceNodeCommand;
    h.discovery = discoveryCommand;
    h.group = groupCommand;
    h.result = lookup; h.cancel = cancelRoute; h.release = release;
#if MOTORCONTROLRS_LOAD_FIXTURE
    h.load = load;
    h.broadcast = broadcast;
#endif
    return h;
}
// Both delivered to the person, and a later checked stop has settled the motion.
// The original reads failed and uncertain only because this replacement took over
// its observation; any other failure or uncertainty keeps both until explicit release.
bool settledInterruptPair(const App::Record& replacement, const App::Record& original) {
    using namespace MotorControlRS;
    const auto delivered = [](const App::Record& r) {
        return r.kind == App::OperationKind::MOVE && r.interactive && r.delivered && !r.programmaticMove && !r.simpleChild &&
            !r.axisReserved && !r.motionUnresolved && !r.interruptedByStop;
    };
    return delivered(replacement) && delivered(original) &&
        replacement.moveRelation.observationSuperseded && original.moveRelation.observationSuperseded &&
        original.moveRelation.replacementOperationId == replacement.operationId &&
        replacement.move.state == ActionState::SUCCEEDED && !replacement.move.uncertain &&
        replacement.move.outcome == ActionOutcome::ACKNOWLEDGED && replacement.move.execution == ActionExecution::ACKNOWLEDGED &&
        original.move.outcome == ActionOutcome::CANCELLED && original.move.execution == ActionExecution::ACKNOWLEDGED &&
        original.move.setupExecution != ActionExecution::UNKNOWN;
}
void recycleInteractiveResults(void* context) {
    App& a = *static_cast<App*>(context);
    // The terminal text must have left both bounded output queues. Detailed
    // JSON/API results and failures remain explicitly retained.
    if (a.outputCount || a.console.outputPending()) return;
    for (auto& r : a.tl57) {
        if (r.jog || r.move || r.settings || r.home) continue; // Keep the independent write dispositions.
        const bool ok = r.action.action.operationId ? r.action.action.state == MotorControlRS::ActionState::SUCCEEDED :
            r.read.read.operationId ? r.read.read.state == ReadState::SUCCEEDED :
            r.result.observation.outcome == MotorControlRS::ProbeOutcome::RESPONDER;
        if (r.interactive && r.delivered && currentTl57(a, r) && ok) release(&a, r.operationId);
    }
    for (auto& r : a.lc57) {
        if (r.position || r.velocity || r.settings || r.home) continue; // Keep the independent write dispositions.
        const bool ok = r.actionOperation ? !r.action.stale && r.action.action.state == MotorControlRS::ActionState::SUCCEEDED :
            r.typed ? !r.read.stale && r.read.read.state == ReadState::SUCCEEDED :
            !r.result.stale && r.result.observation.outcome == MotorControlRS::ProbeOutcome::RESPONDER;
        if (r.interactive && r.delivered && ok) release(&a, r.operationId);
    }
    for (auto& r : a.records) {
        if (r.moveRelation.replacementOperationId == r.operationId && r.operationId) {
            auto* original = findRecord(a, r.moveRelation.originalOperationId);
            if (original && settledInterruptPair(r, *original) &&
                (!r.requestId.owner || a.owner.release(r.requestId)) &&
                (!original->requestId.owner || a.owner.release(original->requestId))) {
                clearRecord(*original); clearRecord(r);
            }
            continue;
        }
        if (!r.interactive || !r.delivered || r.simpleChild || r.programmaticRead || r.programmaticSettings || r.programmaticHome ||
            r.programmaticVelocity ||
            r.moveRelation.originalOperationId || r.axisReserved || r.motionUnresolved) continue;
        bool success = false;
        switch (r.kind) {
        case App::OperationKind::EMPTY: break;
        case App::OperationKind::HOME: success = r.home.state == MotorControlRS::ActionState::SUCCEEDED && !r.home.uncertain; break;
        case App::OperationKind::DRIVER: success = r.driver.state == ReadState::SUCCEEDED && !r.driver.uncertain; break;
        case App::OperationKind::VELOCITY: success = r.velocity.state == MotorControlRS::ActionState::SUCCEEDED && !r.velocity.uncertain; break;
        case App::OperationKind::MOVE: success = r.move.state == MotorControlRS::ActionState::SUCCEEDED && !r.move.uncertain; break;
        case App::OperationKind::ACTION: success = r.action.state == MotorControlRS::ActionState::SUCCEEDED; break;
        case App::OperationKind::TYPED_READ: success = r.read.state == ReadState::SUCCEEDED; break;
        case App::OperationKind::TRANSACTION: success = a.owner.result(r.requestId) && a.owner.result(r.requestId)->outcome == Rtu::Outcome::SUCCESS; break;
        }
        if (success && (!r.requestId.owner || a.owner.release(r.requestId))) clearRecord(r);
    }
    // A delivered successful human group move pins no further evidence.
    auto& move = a.group.move;
    if (move.result.operationId && move.delivered && move.interactive && move.result.ok)
        releaseGroup(a, move);
}
// Absorbs the first current typed read into the identity and configuration caches.
void absorbTypedRead(App& a, App::Record& record) {
    record.observed = true;
    if (record.read.kind == ESS::ReadKind::IDENTITY && record.operationId > a.identity.operationId)
        ESS::getIdentity(record.read, a.identity);
    if (record.read.kind == ESS::ReadKind::CONFIG && record.address == a.axis.target.address &&
        record.operationId > a.configuration.operationId &&
        record.operationId > a.driverSettings.operationId && record.operationId > a.ioSettings.operationId &&
        record.operationId > a.controlSettings.operationId &&
        record.configurationGeneration == a.axis.generation && record.read.target.generation == a.bindingGeneration) {
        const ESS::RawConfig old = a.configuration.raw;
        const bool currentConfig = a.configuration.operationId != 0;
        const bool same = a.configuration.target.id && Probe::sameTarget(a.configuration.target, record.read.target);
        if (ESS::getConfig(record.read, a.configuration)) {
            const auto& updated = a.configuration.raw;
            const bool inputsChanged = !same || old.inputPolarity != updated.inputPolarity ||
                std::memcmp(old.inputFunctions, updated.inputFunctions, sizeof(old.inputFunctions)) != 0;
            if (inputsChanged) clearIoQualifications(a, record.address);
            uint32_t effects = 0;
            if (a.driverSettings.target.id && (a.driverSettings.operationId || !currentConfig) &&
                Probe::sameTarget(a.driverSettings.target, record.read.target))
                effects = driverConfigEffects(updated, a.driverSettings);
            if (a.controlSettings.target.id && (a.controlSettings.operationId || !currentConfig) &&
                Probe::sameTarget(a.controlSettings.target, record.read.target))
                effects |= controlConfigEffects(updated, a.controlSettings);
            if (same && old.algorithm != updated.algorithm) effects |= static_cast<uint32_t>(ESS::DriverField::CONTROL_ALGORITHM);
            if (same && old.encoderResolution != updated.encoderResolution) effects |= static_cast<uint32_t>(ESS::DriverField::CONFIGURED_ENCODER);
            if (a.ioSettings.target.id && (a.ioSettings.operationId || !currentConfig) &&
                Probe::sameTarget(a.ioSettings.target, record.read.target)) {
                if (updated.inputPolarity != a.ioSettings.raw[RAW_INPUT_POLARITY])
                    effects |= static_cast<uint32_t>(ESS::DriverField::INPUT_POLARITY);
                for (uint8_t i = 0; i < 4; ++i)
                    if (updated.inputFunctions[i] != a.ioSettings.raw[RAW_INPUT_FUNCTION + i])
                        effects |= INPUT_FUNCTION_FIELD << i;
            }
            const bool configChanged = same &&
                (old.direction != updated.direction || old.subdivision != updated.subdivision ||
                 old.wordOrder != updated.wordOrder || old.algorithm != updated.algorithm ||
                 old.encoderResolution != updated.encoderResolution ||
                 old.inputPolarity != updated.inputPolarity || old.overLimitStop != updated.overLimitStop ||
                 old.softLimitEnable != updated.softLimitEnable ||
                 std::memcmp(old.inputFunctions, updated.inputFunctions, sizeof(old.inputFunctions)) != 0);
            if (same && old.direction != updated.direction) effects |= static_cast<uint16_t>(ESS::DriverField::DIRECTION);
            if (same && old.subdivision != updated.subdivision) effects |= static_cast<uint16_t>(ESS::DriverField::SUBDIVISION);
            if (!record.effectsInvalidated && (effects || configChanged)) {
                // Wired bench 11 (image D, run soft_d): the first configuration
                // read after our own confirmed enable differs from the pre-write
                // cache in 0x0018 only; it keeps the soft-limit binding.
                const bool rebase = softLimitReadRebase(a, old, updated, effects);
                invalidateDriverAssumptions(a, record.address, effects, nowUs());
                if (rebase) rebaseSoftLimitBinding(a);
                // These are the newly checked stored codes, not an older cache.
                a.configuration.operationId = record.operationId;
            }
        }
    }
}

// Absorbs the first current probe completion into the cached probe and model facts.
void absorbProbe(App& a, App::Record& record, const Probe::ResultView& view) {
    record.observed = true;
    // A one-word probe can contradict the selected identity, never renew it.
    if (view.probe.outcome == Rtu::Outcome::SUCCESS && record.address == a.axis.target.address &&
        a.identity.operationId && record.operationId > a.identity.operationId &&
        Probe::sameTarget(a.identity.target, a.axis.target) && view.probe.rawModel != a.identity.rawModel)
        invalidateSelectedIdentity(a, record, nowUs());
    if (view.probe.transport.txAccepted && record.operationId > a.cacheOperationId) {
        a.cacheOperationId = record.operationId; a.known = true; a.address = record.address;
        a.codecChecked = view.probe.codecChecked; a.codec = view.probe.codec; a.frameError = view.probe.frameError;
        a.ok = view.probe.outcome == Rtu::Outcome::SUCCESS;
    }
    if (view.probe.outcome == Rtu::Outcome::SUCCESS && record.operationId > a.modelOperationId) {
        a.modelKnown = true; a.model = view.probe.rawModel; a.modelAddress = record.address;
        a.modelOperationId = record.operationId; a.deliveredUs = record.deliveredUs;
        a.observedEarliestUs = view.probe.timingValid ? view.probe.observedEarliestUs : 0;
        a.observedLatestUs = view.probe.timingValid ? view.probe.observedLatestUs : 0;
    }
}

void deliver(App& a) {
    for (auto& r : a.tl57) {
        if (!r.settled || r.delivered || r.programmatic) continue;
        r.interactive = a.console.humanResult(r.operationId);
        const bool delivered = r.jog ?
            a.console.reportTl57Jog(r.commandId,r.address,r.operationId,*r.jog,&r.serialTuple,r.serialGeneration) : r.move ?
            a.console.reportTl57Move(r.commandId, r.address, r.operationId, *r.move, &r.serialTuple, r.serialGeneration) : r.settings ?
            a.console.reportTl57Settings(r.commandId, r.address, r.operationId, *r.settings, &r.serialTuple, r.serialGeneration) : r.home ?
            a.console.reportTl57Home(r.commandId, r.address, r.operationId, *r.home, &r.serialTuple, r.serialGeneration) :
            r.action.action.operationId ?
            a.console.reportTl57Action(r.commandId, r.address, r.operationId, r.action, &r.serialTuple, r.serialGeneration) :
            r.read.read.operationId ?
            a.console.reportTl57Read(r.commandId, r.address, r.operationId, r.read, &r.serialTuple, r.serialGeneration) :
            a.console.reportTl57Probe(r.commandId, r.address, r.operationId, r.result, &r.serialTuple, r.serialGeneration);
        if (delivered) {
            r.delivered = true;
            r.deliveredUs = nowUs();
        }
    }
    for (auto& r : a.lc57) {
        if (!r.settled || r.delivered || r.programmatic) continue;
        r.interactive = a.console.humanResult(r.operationId);
        const bool delivered = r.velocity ?
            a.console.reportLc57Velocity(r.commandId, r.address, r.operationId, *r.velocity, &r.serialTuple, r.serialGeneration) :
            r.position ?
            a.console.reportLc57Position(r.commandId, r.address, r.operationId, *r.position, &r.serialTuple, r.serialGeneration) :
            r.home ?
            a.console.reportLc57Home(r.commandId, r.address, r.operationId, *r.home, &r.serialTuple, r.serialGeneration) :
            r.settings ?
            a.console.reportLc57Settings(r.commandId, r.address, r.operationId, *r.settings, &r.serialTuple, r.serialGeneration) :
            r.actionOperation ?
            a.console.reportLc57Action(r.commandId, r.address, r.operationId, r.action, &r.serialTuple, r.serialGeneration) :
            r.typed ?
            a.console.reportLc57Read(r.commandId, r.address, r.operationId, r.read, &r.serialTuple, r.serialGeneration) :
            a.console.reportLc57Probe(r.commandId, r.address, r.operationId, r.result, &r.serialTuple, r.serialGeneration);
        if (delivered) {
            r.delivered = true;
            r.deliveredUs = nowUs();
        }
    }
    for (auto& record : a.records) {
        if (!record.operationId || record.delivered || record.groupChild || record.programmaticAction) continue;
        if (record.monitored) {
            if (!terminal(a, record)) continue;
            // This explicit consumer already harvested each non-consuming block.
            // It owns release and never uses a user command correlation/retention.
            if (record.requestId.owner && !a.owner.release(record.requestId)) continue;
            clearRecord(record); a.monitorState.operationId = 0;
            if (!a.monitorState.remaining) a.monitorState.settings.enabled = false;
            continue;
        }
        Probe::ResultView view; if (!lookup(&a, record.operationId, view) || view.pending) continue;
        record.interactive = a.console.humanResult(record.operationId);
        switch (record.kind) {
        case App::OperationKind::EMPTY: continue;
        case App::OperationKind::TRANSACTION: break;
        case App::OperationKind::HOME: {
            if (!record.programmaticHome && !a.console.reportHome(record.commandId, record.operationId, record.home, record.interruptedByStop, &record.serialTuple, record.serialGeneration)) continue;
            record.delivered = true; record.deliveredUs = nowUs(); continue;
        }
        case App::OperationKind::DRIVER: {
            if (!record.simpleChild && !record.programmaticSettings && !a.console.reportDriver(record.commandId, record.operationId, record.driver, &record.serialTuple, record.serialGeneration)) continue;
            record.delivered = true; record.deliveredUs = nowUs(); continue;
        }
        case App::OperationKind::VELOCITY: {
            if (record.programmaticVelocity) { record.delivered = true; record.deliveredUs = nowUs(); continue; }
            if (!a.console.reportVelocity(record.commandId, record.operationId, record.velocity, record.interruptedByStop, &record.serialTuple, record.serialGeneration)) continue;
            record.delivered = true; record.deliveredUs = nowUs(); continue;
        }
        case App::OperationKind::MOVE: {
            if (record.programmaticMove || record.simpleChild) {
                record.delivered = true; record.deliveredUs = nowUs(); continue;
            }
            if (!a.console.reportMove(record.commandId, record.operationId, record.move, record.interruptedByStop,
                &record.serialTuple, record.serialGeneration, record.moveRelation)) continue;
            record.delivered = true; record.deliveredUs = nowUs(); continue;
        }
        case App::OperationKind::ACTION: {
            if (!a.console.reportAction(record.commandId, record.operationId, record.action, record.interruptedByStop, &record.serialTuple, record.serialGeneration)) continue;
            record.delivered = true; record.deliveredUs = nowUs(); continue;
        }
        case App::OperationKind::TYPED_READ: {
            if (!record.observed && record.serialGeneration == a.serial.generation &&
                record.read.target.generation == a.bindingGeneration)
                absorbTypedRead(a, record);
            if (!record.simpleChild && !record.programmaticRead &&
                !a.console.reportRead(record.commandId, record.operationId, record.read, &record.serialTuple, record.serialGeneration)) continue;
            record.delivered = true; record.deliveredUs = nowUs(); continue;
        }
        }
        const auto* retained = a.owner.result(record.requestId);
        if (!record.observed && record.broadcastFrame && retained) {
            record.observed = true;
            if (retained->transport.txAccepted) invalidateAfterBroadcast(a, nowUs());
        }
        if (!record.observed && !record.captureRead && !record.experimentRead && !record.exceptionRead &&
            record.serialGeneration == a.serial.generation &&
            retained && retained->expected.targetGeneration == a.bindingGeneration)
            absorbProbe(a, record, view);
        if (record.serialGeneration == a.serial.generation)
            if (const auto* completion = a.owner.result(record.requestId)) observeCommunication(a, *completion);
        view.probe.deliveredUs = nowUs();
        // Output pressure must not prevent harvesting later completed observations.
        // A programmatic exception example is copied by its caller, not reported.
        if (!record.programmaticRead &&
            !a.console.reportProbe(record.commandId, record.address, record.operationId, view.probe, &record.serialTuple, record.serialGeneration)) continue;
        record.delivered = true; record.deliveredUs = view.probe.deliveredUs;
        if (a.modelKnown && record.operationId == a.modelOperationId) a.deliveredUs = record.deliveredUs;
    }
    if (a.recovery.operationId && !a.recovery.delivered && !a.recovery.programmatic) {
        const auto* result = a.owner.recoveryResult(a.recovery.id);
        if (result && a.console.reportRecovery(a.recovery.commandId, a.recovery.operationId, *result, &a.recovery.serialTuple, a.recovery.serialGeneration)) {
            a.recovery.delivered = true;
        }
    }
    if (a.recoveryDisplaced.operationId && !a.recoveryDisplaced.delivered && !a.recoveryDisplaced.programmatic &&
        a.console.reportRecovery(a.recoveryDisplaced.commandId, a.recoveryDisplaced.operationId, a.recoveryDisplaced.retained,
            &a.recoveryDisplaced.serialTuple, a.recoveryDisplaced.serialGeneration))
        a.recoveryDisplaced.delivered = true;
    deliverGroups(a);
}
}
namespace MotorControlRSExample {
Probe::Action requestDiscovery(const Probe::DiscoveryCommand* command, Probe::DiscoveryView& view) {
    return app ? discoveryCommand(app, command, view) : Probe::Action::UNAVAILABLE;
}

MotorControlRS::Status inspectLc57ProbeTarget(uint8_t address, Lc57ProbeTarget& output) {
    if (!app || !platformReady || !app->serial.activeKnown || app->serial.blocked || !address || address > 247)
        return MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG, address, "unavailable probe target");
    HostTiming timing;
    if (!hostTiming(app->serial.active, timing, MotorControlRS::DriveProfile::LICHUAN_LC57BK))
        return MotorControlRS::Status(MotorControlRS::Err::UNSUPPORTED, address, "unsupported LC57BK tuple");
    output = lc57Target(*app, address);
    return MotorControlRS::Ok();
}
static MotorControlRS::Status profileAdmissionStatus(Probe::Action action, const char* message) {
    if (action == Probe::Action::OK) return MotorControlRS::Ok();
    return MotorControlRS::Status(action == Probe::Action::UNSUPPORTED ? MotorControlRS::Err::UNSUPPORTED :
        MotorControlRS::Err::INVALID_CONFIG, static_cast<int32_t>(action), message);
}
MotorControlRS::Status submitLc57Probe(const Lc57ProbeTarget& target, uint32_t& operationId) {
    const auto admission = app ? admitLc57Probe(*app, 0, target, true, operationId) : Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(admission, "LC57BK probe not admitted");
}
// The LC57 record's result of one kind, or null when the record is another kind.
static const Probe::Lc57ProbeResult* lc57ProbeResult(const App::Lc57Record& r) { return r.prepared.operationId ? &r.result : nullptr; }
static const Probe::Lc57ReadResult* lc57ReadResult(const App::Lc57Record& r) { return r.typed ? &r.read : nullptr; }
static const Probe::Lc57ActionResult* lc57ActionResult(const App::Lc57Record& r) { return r.actionOperation ? &r.action : nullptr; }
static const Probe::Lc57PositionResult* lc57PositionResult(const App::Lc57Record& r) { return r.position; }
static const Probe::Lc57VelocityResult* lc57VelocityResult(const App::Lc57Record& r) { return r.velocity; }
static const Probe::Lc57SettingsResult* lc57SettingsResult(const App::Lc57Record& r) { return r.settings; }
static const Probe::Lc57HomeResult* lc57HomeResult(const App::Lc57Record& r) { return r.home; }
// Copy, acknowledge and cancel a programmatic LC57 operation of the kind `result` selects.
// Reads and settings also report a result whose bindings are no longer current as stale.
template <typename Result>
static bool copyLc57(uint32_t operationId, const Result* (*result)(const App::Lc57Record&), Result& output,
                     bool (*current)(const App&, const App::Lc57Record&) = nullptr) {
    const auto* record = app && operationId ? lc57Record(*app, operationId) : nullptr;
    if (!record || !result(*record) || !record->settled) return false;
    output = *result(*record);
    if (current) output.stale = output.stale || !current(*app, *record);
    return true;
}
template <typename Result>
static bool acknowledgeLc57(uint32_t operationId, const Result* (*result)(const App::Lc57Record&)) {
    auto* record = app && operationId ? lc57Record(*app, operationId) : nullptr;
    if (!record || !result(*record) || !record->programmatic || !record->settled) return false;
    if (!record->delivered) { record->delivered = true; record->deliveredUs = nowUs(); }
    return true;
}
template <typename Result>
static bool cancelLc57(uint32_t operationId, const Result* (*result)(const App::Lc57Record&)) {
    const auto* record = app && operationId ? lc57Record(*app, operationId) : nullptr;
    return record && result(*record) && cancel(app, operationId) == Probe::Action::OK;
}
bool copyLc57ProbeResult(uint32_t operationId, Probe::Lc57ProbeResult& output) { return copyLc57(operationId, lc57ProbeResult, output); }
bool acknowledgeLc57ProbeDelivery(uint32_t operationId) { return acknowledgeLc57(operationId, lc57ProbeResult); }
bool cancelLc57Probe(uint32_t operationId) { return cancelLc57(operationId, lc57ProbeResult); }
// The TL57 record's result of one kind, or null when the record is another kind.
static const Probe::Tl57ProbeResult* tl57ProbeResult(const App::Tl57Record& r) { return r.prepared.operationId ? &r.result : nullptr; }
static const Probe::Tl57ReadResult* tl57ReadResult(const App::Tl57Record& r) { return r.read.read.operationId ? &r.read : nullptr; }
static const Probe::Tl57ActionResult* tl57ActionResult(const App::Tl57Record& r) { return r.action.action.operationId ? &r.action : nullptr; }
static const Probe::Tl57JogResult* tl57JogResult(const App::Tl57Record& r) { return r.jog; }
static const Probe::Tl57MoveResult* tl57MoveResult(const App::Tl57Record& r) { return r.move; }
static const Probe::Tl57SettingsResult* tl57SettingsResult(const App::Tl57Record& r) { return r.settings; }
static const Probe::Tl57HomeResult* tl57HomeResult(const App::Tl57Record& r) { return r.home; }
// Copy, acknowledge and cancel a programmatic TL57 operation of the kind `result` selects.
template <typename Result>
static bool copyTl57(uint32_t operationId, const Result* (*result)(const App::Tl57Record&), Result& output) {
    const auto* record = app && operationId ? tl57Record(*app, operationId) : nullptr;
    if (!record || !result(*record) || !record->settled) return false;
    output = *result(*record);
    output.stale = !currentTl57(*app, *record);
    return true;
}
template <typename Result>
static bool acknowledgeTl57(uint32_t operationId, const Result* (*result)(const App::Tl57Record&)) {
    auto* record = app && operationId ? tl57Record(*app, operationId) : nullptr;
    if (!record || !result(*record) || !record->programmatic || !record->settled) return false;
    if (!record->delivered) { record->delivered = true; record->deliveredUs = nowUs(); }
    return true;
}
template <typename Result>
static bool cancelTl57(uint32_t operationId, const Result* (*result)(const App::Tl57Record&)) {
    const auto* record = app && operationId ? tl57Record(*app, operationId) : nullptr;
    return record && result(*record) && cancel(app, operationId) == Probe::Action::OK;
}
MotorControlRS::Status inspectTl57ProbeTarget(uint8_t address, Tl57ProbeTarget& output) {
    if (!app || !platformReady || !app->serial.activeKnown || app->serial.blocked || !address || address > 247)
        return MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG, address, "unavailable probe target");
    HostTiming timing;
    if (!hostTiming(app->serial.active, timing, MotorControlRS::DriveProfile::LICHUAN_TL57))
        return MotorControlRS::Status(MotorControlRS::Err::UNSUPPORTED, address, "unsupported TL57 tuple");
    output = tl57Target(*app, address);
    return MotorControlRS::Ok();
}
MotorControlRS::Status submitTl57Probe(const Tl57ProbeTarget& target, uint32_t& operationId) {
    const auto admission = app ? admitTl57Probe(*app, 0, target, true, operationId) : Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(admission, "TL57 probe not admitted");
}
bool copyTl57ProbeResult(uint32_t operationId, Probe::Tl57ProbeResult& output) { return copyTl57(operationId, tl57ProbeResult, output); }
bool acknowledgeTl57ProbeDelivery(uint32_t operationId) { return acknowledgeTl57(operationId, tl57ProbeResult); }
bool cancelTl57Probe(uint32_t operationId) { return cancelTl57(operationId, tl57ProbeResult); }
MotorControlRS::Status submitTl57Read(const Tl57ProbeTarget& target, TL57::ReadKind kind,
        uint32_t& operationId, const TL57::ReadInterpretation& declaration) {
    const auto admission = app ? admitTl57Read(*app, 0, target, kind, declaration, true, operationId) :
        Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(admission, "TL57 read not admitted");
}
bool copyTl57ReadResult(uint32_t operationId, Probe::Tl57ReadResult& output) { return copyTl57(operationId, tl57ReadResult, output); }
bool acknowledgeTl57ReadDelivery(uint32_t operationId) { return acknowledgeTl57(operationId, tl57ReadResult); }
bool cancelTl57Read(uint32_t operationId) { return cancelTl57(operationId, tl57ReadResult); }
MotorControlRS::Status submitTl57Action(const Tl57ProbeTarget& target, const MotorControlRS::ActionRequest& request,
        uint32_t& operationId) {
    const auto admission = app ? admitTl57Action(*app, 0, target, request, true, operationId) : Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(admission, "TL57 action not admitted");
}
bool copyTl57ActionResult(uint32_t operationId, Probe::Tl57ActionResult& output) { return copyTl57(operationId, tl57ActionResult, output); }
bool acknowledgeTl57ActionDelivery(uint32_t operationId) { return acknowledgeTl57(operationId, tl57ActionResult); }
bool cancelTl57Action(uint32_t operationId) { return cancelTl57(operationId, tl57ActionResult); }
MotorControlRS::Status submitTl57Jog(const Tl57ProbeTarget& target, const Probe::Tl57JogCommand& cmd, uint32_t& operation) {
    const auto admission = app ? admitTl57Jog(*app,0,target,cmd,true,operation) : Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(admission,"TL57 JOG not admitted");
}
bool copyTl57JogResult(uint32_t operationId, Probe::Tl57JogResult& output) { return copyTl57(operationId, tl57JogResult, output); }
bool acknowledgeTl57JogDelivery(uint32_t operationId) { return acknowledgeTl57(operationId, tl57JogResult); }
bool cancelTl57Jog(uint32_t operationId) { return cancelTl57(operationId, tl57JogResult); }
MotorControlRS::Status submitTl57Move(const Tl57ProbeTarget& target, const TL57::PositionCommand& request,
        const MotorControlRS::AxisConfig& axis, const MotorControlRS::AxisReference& reference,
        const TL57::PositionPrerequisites& facts, uint32_t& operationId) {
    const auto admission = app ? admitTl57Move(*app,0,target,request,axis,reference,facts,true,operationId) : Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(admission, "TL57 position not admitted");
}
bool copyTl57MoveResult(uint32_t operationId, Probe::Tl57MoveResult& output) { return copyTl57(operationId, tl57MoveResult, output); }
bool acknowledgeTl57MoveDelivery(uint32_t operationId) { return acknowledgeTl57(operationId, tl57MoveResult); }
bool cancelTl57Move(uint32_t operationId) { return cancelTl57(operationId, tl57MoveResult); }
MotorControlRS::Status submitTl57Settings(const Tl57ProbeTarget& target, const TL57::SettingsCandidate& candidate,
        const TL57::SettingsPrerequisites& facts, uint32_t& operationId) {
    const auto admission = app ? admitTl57Settings(*app,0,target,candidate,&facts,true,operationId) : Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(admission, "TL57 settings not admitted");
}
MotorControlRS::Status submitTl57SettingsRead(const Tl57ProbeTarget& target, TL57::SettingsKind kind, uint8_t slot,
        uint32_t& operationId) {
    TL57::SettingsCandidate candidate;
    candidate.kind = kind; candidate.slot = slot;
    const auto admission = app ? admitTl57Settings(*app,0,target,candidate,nullptr,true,operationId) : Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(admission, "TL57 settings read not admitted");
}
MotorControlRS::Status submitTl57SerialChange(const Tl57ProbeTarget& target, const TL57::SerialChange& change,
        const TL57::SettingsPrerequisites& facts, const Probe::Tl57SerialPlan& plan, uint32_t& operationId) {
    const auto admission = app ? admitTl57SerialChange(*app,0,target,change,facts,plan,true,operationId) : Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(admission, "TL57 serial change not admitted");
}
MotorControlRS::Status submitTl57SerialRead(const Tl57ProbeTarget& target, TL57::SerialField field, uint32_t& operationId) {
    const auto admission = app ? admitTl57SerialRead(*app,0,target,field,true,operationId) : Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(admission, "TL57 serial read not admitted");
}
MotorControlRS::Status submitTl57SerialCheck(const Tl57ProbeTarget& target, uint32_t& operationId) {
    const auto admission = app ? admitTl57SerialCheck(*app,0,target,true,operationId) : Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(admission, "TL57 serial check not admitted");
}
bool copyTl57SerialTransition(TL57::SerialTransition& output) { return app && tl57SerialTransition(app, output); }
MotorControlRS::Status submitTl57Persistence(const Tl57ProbeTarget& target, const TL57::PersistenceRequest& request,
        const TL57::SettingsPrerequisites& facts, uint32_t& operationId) {
    const auto admission = app ? admitTl57Persistence(*app,0,target,request,facts,true,operationId) : Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(admission, "TL57 persistence not admitted");
}
bool copyTl57SettingsResult(uint32_t operationId, Probe::Tl57SettingsResult& output) { return copyTl57(operationId, tl57SettingsResult, output); }
bool acknowledgeTl57SettingsDelivery(uint32_t operationId) { return acknowledgeTl57(operationId, tl57SettingsResult); }
bool cancelTl57Settings(uint32_t operationId) { return cancelTl57(operationId, tl57SettingsResult); }
MotorControlRS::Status submitTl57Home(const Tl57ProbeTarget& target, const TL57::HomeCommand& request,
        const TL57::HomePrerequisites& facts, uint32_t& operationId) {
    const auto admission = app ? admitTl57Home(*app,0,target,request,facts,true,operationId) : Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(admission, "TL57 home not admitted");
}
bool copyTl57HomeResult(uint32_t operationId, Probe::Tl57HomeResult& output) { return copyTl57(operationId, tl57HomeResult, output); }
bool acknowledgeTl57HomeDelivery(uint32_t operationId) { return acknowledgeTl57(operationId, tl57HomeResult); }
bool cancelTl57Home(uint32_t operationId) { return cancelTl57(operationId, tl57HomeResult); }
MotorControlRS::Status submitLc57Read(const Lc57ProbeTarget& target, const LC57::ReadRequest& request,
                                     uint32_t& operationId) {
    const auto action = app ? admitLc57Read(*app, 0, target, request, true, operationId) : Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(action, "LC57BK read not admitted");
}
bool copyLc57ReadResult(uint32_t operationId, Probe::Lc57ReadResult& output) {
    return copyLc57(operationId, lc57ReadResult, output, currentLc57);
}
bool acknowledgeLc57ReadDelivery(uint32_t operationId) { return acknowledgeLc57(operationId, lc57ReadResult); }
bool cancelLc57Read(uint32_t operationId) { return cancelLc57(operationId, lc57ReadResult); }
MotorControlRS::Status submitLc57Action(const Lc57ProbeTarget& target, const Probe::Lc57ActionCommand& request,
                                       uint32_t& operationId) {
    const auto action = app ? admitLc57Action(*app, 0, target, request, true, operationId) : Probe::Action::UNAVAILABLE;
    return profileAdmissionStatus(action, "LC57BK action not admitted");
}
bool copyLc57ActionResult(uint32_t operationId, Probe::Lc57ActionResult& output) { return copyLc57(operationId, lc57ActionResult, output); }
bool acknowledgeLc57ActionDelivery(uint32_t operationId) { return acknowledgeLc57(operationId, lc57ActionResult); }
bool cancelLc57Action(uint32_t operationId) { return cancelLc57(operationId, lc57ActionResult); }
MotorControlRS::Status submitLc57Position(const Lc57ProbeTarget& target, const Probe::Lc57PositionCommand& request,
                                         uint32_t& operationId) {
    MotorControlRS::Status refusal;
    const auto action = app ? admitLc57Position(*app, 0, target, request, true, operationId, refusal) : Probe::Action::UNAVAILABLE;
    return refusal ? profileAdmissionStatus(action, "LC57BK position not admitted") : refusal;
}
bool copyLc57PositionResult(uint32_t operationId, Probe::Lc57PositionResult& output) {
    return copyLc57(operationId, lc57PositionResult, output);
}
bool acknowledgeLc57PositionDelivery(uint32_t operationId) { return acknowledgeLc57(operationId, lc57PositionResult); }
bool cancelLc57Position(uint32_t operationId) { return cancelLc57(operationId, lc57PositionResult); }
MotorControlRS::Status submitLc57Velocity(const Lc57ProbeTarget& target, const Probe::Lc57VelocityCommand& request,
                                         uint32_t& operationId) {
    MotorControlRS::Status refusal;
    const auto action = app ? admitLc57Velocity(*app, 0, target, request, true, operationId, refusal) : Probe::Action::UNAVAILABLE;
    return refusal ? profileAdmissionStatus(action, "LC57BK velocity not admitted") : refusal;
}
bool copyLc57VelocityResult(uint32_t operationId, Probe::Lc57VelocityResult& output) {
    return copyLc57(operationId, lc57VelocityResult, output);
}
bool acknowledgeLc57VelocityDelivery(uint32_t operationId) { return acknowledgeLc57(operationId, lc57VelocityResult); }
bool cancelLc57Velocity(uint32_t operationId) { return cancelLc57(operationId, lc57VelocityResult); }
MotorControlRS::Status submitLc57Settings(const Lc57ProbeTarget& target, const Probe::Lc57SettingsCommand& request,
                                           uint32_t& operationId) {
    MotorControlRS::Status refusal;
    const auto action = app ? admitLc57Settings(*app, 0, target, request, true, operationId, refusal) : Probe::Action::UNAVAILABLE;
    return refusal ? profileAdmissionStatus(action, "LC57BK settings not admitted") : refusal;
}
bool copyLc57SettingsResult(uint32_t operationId, Probe::Lc57SettingsResult& output) {
    return copyLc57(operationId, lc57SettingsResult, output, currentLc57Settings);
}
bool acknowledgeLc57SettingsDelivery(uint32_t operationId) { return acknowledgeLc57(operationId, lc57SettingsResult); }
bool cancelLc57Settings(uint32_t operationId) { return cancelLc57(operationId, lc57SettingsResult); }

MotorControlRS::Status submitLc57Home(const Lc57ProbeTarget& target, const Probe::Lc57HomeCommand& request,
                                       uint32_t& operationId) {
    MotorControlRS::Status refusal;
    const auto result = app ? admitLc57Home(*app, 0, target, request, true, operationId, refusal) : Probe::Action::UNAVAILABLE;
    return refusal ? profileAdmissionStatus(result, "LC57BK home not admitted") : refusal;
}
bool copyLc57HomeResult(uint32_t operationId, Probe::Lc57HomeResult& output) { return copyLc57(operationId, lc57HomeResult, output); }
bool acknowledgeLc57HomeDelivery(uint32_t operationId) { return acknowledgeLc57(operationId, lc57HomeResult); }
bool cancelLc57Home(uint32_t operationId) { return cancelLc57(operationId, lc57HomeResult); }

static MotorControlRS::Status lc57QualificationStatus(Probe::Action action) {
    return profileAdmissionStatus(action, "LC57BK qualification unavailable");
}
template<class Prerequisites>
static MotorControlRS::Status inspectLc57Prerequisites(const Lc57ProbeTarget& target, Prerequisites& output) {
    Prerequisites current;
    const auto action = app ? lc57Qualification(*app, target, nullptr, current.qualification) : Probe::Action::UNAVAILABLE;
    if (action == Probe::Action::OK) {
        current.binding = lc57ActionBinding(target);
        output = current;
    }
    return lc57QualificationStatus(action);
}
MotorControlRS::Status inspectLc57PositionPrerequisites(const Lc57ProbeTarget& target, LC57::MovePrerequisites& output) {
    return inspectLc57Prerequisites(target, output);
}
MotorControlRS::Status inspectLc57VelocityPrerequisites(const Lc57ProbeTarget& target, LC57::VelocityPrerequisites& output) {
    return inspectLc57Prerequisites(target, output);
}
MotorControlRS::Status inspectLc57SettingsPrerequisites(const Lc57ProbeTarget& target, LC57::SettingsPrerequisites& output) {
    return inspectLc57Prerequisites(target, output);
}
MotorControlRS::Status inspectLc57HomePrerequisites(const Lc57ProbeTarget& target, LC57::HomePrerequisites& output) {
    LC57::HomePrerequisites current;
    const auto status = inspectLc57SettingsPrerequisites(target, current.settings);
    if (status) output = current;
    return status;
}
MotorControlRS::Status setLc57Qualification(const Lc57ProbeTarget& target, const Probe::Lc57QualificationCommand& command,
                                            LC57::ReadQualification& output) {
    return lc57QualificationStatus(app ? lc57Qualification(*app, target, &command, output) : Probe::Action::UNAVAILABLE);
}
MotorControlRS::Status inspectLc57Qualification(const Lc57ProbeTarget& target, LC57::ReadQualification& output) {
    return lc57QualificationStatus(app ? lc57Qualification(*app, target, nullptr, output) : Probe::Action::UNAVAILABLE);
}
bool beginApplication(const Esp32S3Uart::Pins& pins, bool receiverDisabledDuringTransmit, const ApplicationOptions& options) {
    if (app) return false; // Construction and I/O are one explicit startup action.
    RuntimeWitness::begin();
    if (!MotorControlRS::validateUnitConfig(options.positionUnits) ||
        !options.moveTimeoutMs || options.moveTimeoutMs > 30000 ||
        options.enableWaitMs < ENABLE_WAIT_MIN_MS || options.enableWaitMs > ENABLE_WAIT_MAX_MS) return false;
    const bool consoleReady = Platform::beginConsole();
    if (!consoleReady) { Platform::bootFailure("console_init"); return false; }
    // Walk heap metadata only at startup, before real-time capture starts.
    // Runtime memory/free-space queries remain passive and do not scan payloads.
    if (!heap_caps_check_integrity_all(false)) { Platform::bootFailure("heap_integrity"); return false; }
    void* memory = heap_caps_malloc(sizeof(App), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) { Platform::bootFailure("psram_allocation"); return false; }
    writeResponseConfirmed = receiverDisabledDuringTransmit;
    platformReady = uart.begin(pins, BAUD);
    const char* failure = platformReady ? nullptr : "uart_init";
#if MOTORCONTROLRS_TIMER_CAPTURE
    if (platformReady && !uart.startCapture(20, timing().holdUs)) {
        platformReady = false; failure = "capture_init";
    }
#endif
#if MOTORCONTROLRS_LOAD_FIXTURE
    fixtureReady = loadFixture.begin();
    if (!fixtureReady) { platformReady = false; failure = "load_init"; }
#endif
    app = new (memory) App(options);
    if (!OwnerWatchdog::begin()) { platformReady = false; failure = "owner_watchdog"; }
    app->runner.setTrafficCapture(&app->debug.capture);
    app->console.welcome();
    if (failure) Platform::bootFailure(failure);
    return platformReady;
}
MotorControlRS::Status submitMove(const MotorControlRS::PositionRequest& position, uint16_t speedRpm,
                            uint32_t& operationId, MotorControlRS::MoveSetup setup) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    MoveRequest request; request.position = position;
    request.speedRpm = speedRpm; request.ramp = MoveRamp::VERIFIED_CONFIGURED;
    request.setup = setup;
    const auto admitted = startMove(app, 0, app->axis.target.address, request, operationId);
    if (admitted != Probe::Action::OK)
        return Status(admitted == Probe::Action::UNSUPPORTED ? Err::UNSUPPORTED : Err::INVALID_CONFIG,
            static_cast<int32_t>(admitted), app->settingsRefusal.reason ? app->settingsRefusal.reason :
            admitted == Probe::Action::REFERENCE_NOT_READY ?
                "move reference not ready; settle monitoring and refresh stationary reference" :
                "move not admitted; inspect readiness, units, limits or owner capacity");
    findRecord(*app, operationId)->programmaticMove = true;
    return Ok();
}
static MotorControlRS::Status moveValue(MotorControlRS::Rational value, MotorControlRS::PositionUnit unit,
                            bool relative, uint32_t& operationId, uint16_t speedRpm, MotorControlRS::MoveSetup setup) {
    using namespace MotorControlRS;
    PositionRequest request = Probe::simplePositionRequest();
    request.value = value; request.unit = unit; request.relative = relative;
    request.frame = unit == PositionUnit::STEPS ? CoordinateFrame::NATIVE :
        unit == PositionUnit::MILLIMETRES ? CoordinateFrame::LOAD : CoordinateFrame::MOTOR;
    request.configurationGeneration = app ? app->axis.generation : 0;
    return submitMove(request, speedRpm, operationId, setup);
}
MotorControlRS::Status moveBy(MotorControlRS::Rational value, MotorControlRS::PositionUnit unit,
                            uint32_t& operationId, uint16_t speedRpm, MotorControlRS::MoveSetup setup) {
    return moveValue(value, unit, true, operationId, speedRpm, setup);
}
MotorControlRS::Status moveTo(MotorControlRS::Rational value, MotorControlRS::PositionUnit unit,
                            uint32_t& operationId, uint16_t speedRpm, MotorControlRS::MoveSetup setup) {
    return moveValue(value, unit, false, operationId, speedRpm, setup);
}
bool moveProgress(uint32_t operationId, MoveProgress& output) {
    if (!app || !operationId) return false;
    const auto* record = findRecord(*app, operationId);
    if (!record || record->kind != App::OperationKind::MOVE || !record->programmaticMove) return false;
    const auto& c = record->move;
    MoveProgress result;
    result.pending = !terminal(*app, *record); result.runningObserved = c.runningObserved;
    result.interruptedByStop = record->interruptedByStop; result.uncertain = c.uncertain;
    result.observationKnown = c.observationKnown; result.rawAlarm = c.rawAlarm; result.rawMotion = c.rawMotion;
    result.outcome = c.outcome; result.execution = c.execution; result.completion = c.completion;
    result.status = c.status; result.effectiveNative = c.prepared.effectiveNative;
    copyPositionLimitsCase(result.positionLimitsCase, record->positionLimitsCase);
    output = result; return true;
}
bool positionConfiguration(MotorControlRS::AxisConfig& output) {
    if (!app) return false;
    output = app->axis; return true;
}
bool releaseMove(uint32_t operationId) {
    if (!app || !operationId) return false;
    const auto* record = findRecord(*app, operationId);
    return record && record->kind == App::OperationKind::MOVE && record->programmaticMove && release(app, operationId) == Probe::Action::OK;
}
// Ok for an admitted step; otherwise INVALID_CONFIG with the refused action as
// detail and `message` as text.
static MotorControlRS::Status routeStatus(Probe::Action result, const char* message) {
    return result == Probe::Action::OK ? MotorControlRS::Ok()
        : MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG, static_cast<int32_t>(result), message);
}
MotorControlRS::Status submitPositionInterrupt(uint32_t originalId, const ESS::PositionCommand& command,
        uint32_t bits, bool relative, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    const auto* original = findRecord(*app, originalId);
    if (!original || original->kind != App::OperationKind::MOVE || !original->programmaticMove)
        return Status(Err::INVALID_CONFIG, 0, "original is not a programmatic move");
    const auto result = admitPositionInterrupt(*app, 0, originalId, command, bits, relative, operationId);
    if (result != Probe::Action::OK)
        return routeStatus(result, "position interruption not admitted");
    findRecord(*app, operationId)->programmaticMove = true;
    return Ok();
}
bool copyMoveResult(uint32_t operationId, ESS::MoveContext& output, MoveRelation& relation) {
    if (!app || !operationId) return false;
    const auto* record = findRecord(*app, operationId);
    if (!record || record->kind != App::OperationKind::MOVE || !record->programmaticMove) return false;
    output = record->move; relation = record->moveRelation; return true;
}
MotorControlRS::Status submitRead(uint8_t address, ESS::ReadKind kind, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    const auto admitted = startTypedRead(app, 0, address, kind, operationId, false);
    if (admitted != Probe::Action::OK) return routeStatus(admitted, "read not admitted");
    findRecord(*app, operationId)->programmaticRead = true;
    return Ok();
}
MotorControlRS::Status submitVelocityParameterRead(uint32_t& operationId) {
    if (!app) return submitRead(0, ESS::ReadKind::VELOCITY_PARAMETERS, operationId);
    return submitRead(app->axis.target.address, ESS::ReadKind::VELOCITY_PARAMETERS, operationId);
}
MotorControlRS::Status submitHomingParameterRead(uint32_t& operationId) {
    if (!app) return submitRead(0, ESS::ReadKind::HOMING_PARAMETERS, operationId);
    return submitRead(app->axis.target.address, ESS::ReadKind::HOMING_PARAMETERS, operationId);
}
MotorControlRS::Status submitVelocity(uint8_t address, const MotorControlRS::VelocityRequest& request, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    const auto admitted = startVelocityIn(*app, address, request, operationId);
    if (admitted != Probe::Action::OK) return routeStatus(admitted, "velocity not admitted");
    findRecord(*app, operationId)->programmaticVelocity = true;
    return Ok();
}
bool copyVelocityResult(uint32_t operationId, VelocityResult& output) {
    if (!app || !operationId) return false;
    const auto* record = findRecord(*app, operationId);
    if (!record || record->kind != App::OperationKind::VELOCITY || !record->programmaticVelocity) return false;
    output.velocity = record->velocity; output.pending = resultPending(*app, *record);
    output.interruptedByStop = record->interruptedByStop; return true;
}
MotorControlRS::Status submitRecovery(uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    if (velocityOwesStop(*app)) return routeStatus(Probe::Action::BUSY, "a velocity run owes its stop");
    uint32_t id = 0;
    const auto admitted = startRecovery(*app, 0, false, id);
    if (admitted != Probe::Action::OK) return routeStatus(admitted, "recovery not admitted");
    app->recovery.programmatic = true; operationId = id;
    return Ok();
}
bool copyRecoveryResult(uint32_t operationId, Rtu::RecoveryResult& output, bool& pending) {
    if (!app || !operationId) return false;
    auto& a = *app;
    if (operationId == a.recovery.operationId && a.recovery.programmatic) {
        const auto* result = a.owner.recoveryResult(a.recovery.id);
        pending = !result;
        if (result) { output = *result; a.recovery.delivered = true; }
        return true;
    }
    if (operationId != a.recoveryDisplaced.operationId || !a.recoveryDisplaced.programmatic) return false;
    pending = false; output = a.recoveryDisplaced.retained; a.recoveryDisplaced.delivered = true;
    return true;
}
MotorControlRS::Status communicationSession(const Probe::CommunicationCommand* command, Probe::CommunicationView& output) {
    using namespace MotorControlRS;
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    const auto result = communication(app, command, output);
    return routeStatus(result, "communication step refused");
}
MotorControlRS::Status persistenceSession(const Probe::PersistenceCommand* command, Probe::PersistenceView& output) {
    using namespace MotorControlRS;
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    const auto result = persistence(app, command, output);
    return routeStatus(result, "persistence step refused");
}
MotorControlRS::Status inputStartSession(const Probe::InputStartCommand& command, Probe::InputStartReply& reply,
                                         Probe::InputStartView* output) {
    using namespace MotorControlRS;
    if (!app) {
        reply = Probe::InputStartReply(); reply.reason = "not_started";
        return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    }
    const auto result = inputStartIn(*app, command, reply);
    if (output) *output = app->inputStart.view;
    return routeStatus(result, reply.reason);
}
MotorControlRS::Status selectAxis(uint8_t address) {
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    return routeStatus(selectTarget(app, address), "axis selection refused");
}
MotorControlRS::Status hostAxis(const Probe::AxisCommand& command, Probe::AxisView& output) {
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    return axisCommand(app, command, output);
}
MotorControlRS::Status cancelOperation(uint32_t operationId) {
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    return routeStatus(cancel(app, operationId), "cancel refused");
}
MotorControlRS::Status hostSerialSetting(const Probe::HostRequest* request, Probe::HostSnapshot& output) {
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    return routeStatus(hostSerial(app, request, output), "host serial change refused");
}
MotorControlRS::Status motionProfileSession(Probe::MotionProfileCommand command, Probe::MotionProfileView& output) {
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    return routeStatus(motionProfileCommand(app, command, output), "motion profile step refused");
}
bool copyReadResult(uint32_t operationId, MotorControlRS::ESS_RS::ReadContext& output) {
    if (!app || !operationId) return false;
    const auto* record = findRecord(*app, operationId);
    if (!record || record->kind != App::OperationKind::TYPED_READ || record->monitored) return false;
    output = record->read; return true;
}
MotorControlRS::Status submitExceptionRead(uint8_t address, ESS::ExceptionRead example, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    uint32_t admittedId = 0;
    const auto admitted = startRead(app, 0, address, admittedId, FixedRead::EXCEPTION, example);
    if (admitted != Probe::Action::OK) return routeStatus(admitted, "exception example not admitted");
    findRecord(*app, admittedId)->programmaticRead = true;
    operationId = admittedId;
    return Ok();
}
bool copyExceptionReadResult(uint32_t operationId, ExceptionReadResult& output) {
    if (!app || !operationId) return false;
    const auto* record = findRecord(*app, operationId);
    if (!record || record->kind != App::OperationKind::TRANSACTION || !record->exceptionRead) return false;
    // Filled in place: a Completion keeps 256 raw bytes, too many for a stack temporary.
    output.~ExceptionReadResult(); new (&output) ExceptionReadResult();
    output.address = record->address; output.request = static_cast<ESS::ExceptionRead>(record->exceptionRead);
    const auto* completion = app->owner.result(record->requestId);
    output.pending = !completion;
    if (completion) {
        output.completion = *completion;
        if (completion->transport.reason == Rtu::Reason::FRAME)
            ESS::parseExceptionRead(completion->raw, completion->transport.rxLength, record->address,
                output.request, output.reply, &output.frameError);
    }
    return true;
}
MotorControlRS::Status submitDriverRead(uint8_t address, ESS::DriverGroup group, uint32_t& operationId, uint8_t segmentIndex) {
    using namespace MotorControlRS;
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    ESS::DriverRequest request; request.group = group; request.segmentIndex = segmentIndex;
    const auto admitted = startDriver(app, 0, address, ESS::DriverKind::READ, request, operationId);
    if (admitted != Probe::Action::OK) return routeStatus(admitted, "settings read not admitted");
    findRecord(*app, operationId)->programmaticSettings = true; return Ok();
}
// One programmatic settings update through the console admission. A refusal
// names its recorded reason, or `fallback` when there is none.
static MotorControlRS::Status submitSettingsUpdate(uint8_t address, const ESS::DriverRequest& request,
                                                   uint32_t& operationId, const char* fallback) {
    using namespace MotorControlRS;
    const auto admitted = startDriver(app, 0, address, ESS::DriverKind::UPDATE, request, operationId);
    if (admitted != Probe::Action::OK)
        return routeStatus(admitted, app->settingsRefusal.reason ? app->settingsRefusal.reason : fallback);
    findRecord(*app, operationId)->programmaticSettings = true; return Ok();
}
MotorControlRS::Status submitDriverSettings(uint8_t address, const ESS::DriverRequest& request, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    return submitSettingsUpdate(address, request, operationId, "settings update not admitted");
}
MotorControlRS::Status submitPositionStartSpeed(uint32_t native, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    ESS::DriverRequest request;
    const Status checked = ESS::preparePositionStartSpeed(request, native);
    if (!checked) return checked;
    return submitSettingsUpdate(app->axis.target.address, request, operationId, "position start-speed setting not admitted");
}
MotorControlRS::Status submitHomingAuxiliary(MotorControlRS::ESS_RS::HomingAuxiliary choice, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    ESS::DriverRequest request;
    const Status checked = ESS::prepareHomingAuxiliary(request, choice);
    if (!checked) return checked;
    return submitSettingsUpdate(app->axis.target.address, request, operationId, "homing auxiliary setting not admitted");
}
MotorControlRS::Status installPositionStartSpeedRelation(const PositionStartSpeedRelation& relation) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    App& a = *app;
    if (a.owner.active() || a.owner.pending() || a.owner.recovering() || a.owner.configurationOwned() ||
        a.owner.commissioningOwned() || a.discovery.owned || a.serial.configuring ||
        axisReserved(a) || reading(a) || acting(a))
        return routeStatus(Probe::Action::BUSY, "start-speed qualification requires idle application");
    const uint64_t now = uart.sample();
    if (startSpeedRelationProblem(selectedFacts(a), relation, now))
        return Status(Err::INVALID_CONFIG, 0, "start-speed relation requires exact current binding, raw word and qualification age");
    a.positionStartSpeedRelation = relation;
    a.positionStartSpeedRelationRequired = true;
    return Ok();
}
MotorControlRS::Status installVelocityQualification(const ESS::VelocityPrerequisites& supplied) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    App& a = *app;
    if (!qualificationIdle(a))
        return routeStatus(Probe::Action::BUSY, "velocity qualification requires idle application");
    const auto& observed = a.velocityParameters;
    if (!supplied.target.id || !Probe::sameTarget(supplied.target, a.axis.target) || !a.axis.generation ||
        supplied.configurationGeneration != a.axis.generation || !supplied.nativeRpmVerified ||
        !supplied.configuredRampVerified || !supplied.serialInputsPermit || !supplied.readinessQualified ||
        !observed.operationId || !Probe::sameTarget(observed.target, a.axis.target) ||
        observed.configurationGeneration != a.axis.generation ||
        supplied.accelerationTime != observed.rawAccelerationTime || supplied.decelerationTime != observed.rawDecelerationTime ||
        supplied.accelerationTime > 2000 || supplied.decelerationTime > 2000)
        return Status(Err::INVALID_CONFIG, 0, "velocity qualification requires stated facts and matching checked velocity parameters");
    a.velocityPrerequisites = supplied;
    return Ok();
}
MotorControlRS::Status revokeVelocityQualification() {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    app->velocityPrerequisites = ESS::VelocityPrerequisites();
    return Ok();
}
MotorControlRS::Status installPositionClearQualification() {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    if (!qualificationIdle(*app))
        return routeStatus(Probe::Action::BUSY, "position-clear qualification requires idle application");
    if (!platformReady || app->owner.needsRecovery() || uart.needsRecovery() ||
        !app->axis.generation || !app->axis.target.id || !app->axis.target.generation ||
        app->axis.target.generation != app->bindingGeneration || !app->configuration.operationId ||
        !Probe::sameTarget(app->configuration.target, app->axis.target))
        return Status(Err::INVALID_CONFIG, 0, "position-clear requires current binding and configuration");
    app->positionClearQualification.target = app->axis.target;
    app->positionClearQualification.configurationGeneration = app->axis.generation;
    app->positionClearQualification.semanticsQualified = true;
    return Ok();
}
bool inspectPositionClearQualification(PositionClearQualification& output, bool& valid) {
    if (!app || !app->positionClearQualification.semanticsQualified) return false;
    valid = positionClearQualificationValid(*app); output = app->positionClearQualification; return true;
}
MotorControlRS::Status revokePositionClearQualification() {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    app->positionClearQualification = PositionClearQualification();
    cancelInvalidPositionClears(*app, nowUs());
    return Ok();
}
bool copySettingsResult(uint32_t operationId, MotorControlRS::ESS_RS::DriverContext& output) {
    if (!app || !operationId) return false;
    const auto* record = findRecord(*app, operationId);
    if (!record || record->kind != App::OperationKind::DRIVER) return false;
    output = record->driver; return true;
}
MotorControlRS::Status inspectIoQualification(uint8_t address, uint8_t terminal, IoPurpose purpose,
                                            IoQualification& output, bool member) {
    using namespace MotorControlRS;
    if (!app || !ioSnapshot(*app, address, terminal, purpose, member, uart.sample(), output))
        return Status(Err::INVALID_CONFIG, 0, "fresh exact settings and IO reads required");
    return Ok();
}
MotorControlRS::Status installIoQualification(const IoQualification& supplied) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    if (!ioIdle(*app)) return routeStatus(Probe::Action::BUSY, "IO qualification requires idle application");
    auto* retained = retainedIo(*app, supplied.target.address, supplied.terminal, supplied.member);
    if (!retained || !ioQualificationCurrent(*app, supplied, uart.sample(), true))
        return Status(Err::INVALID_CONFIG, 0, "exact terminal facts and checked baseline required");
    ESS::IoStatusMapping recorded = ESS::IoStatusMapping::UNKNOWN;
    const auto stated = supplied.terminal < 4 ? supplied.input.statusMapping : supplied.output.statusMapping;
    if (stated != ESS::IoStatusMapping::UNKNOWN &&
        recordedMapping(*app, supplied.target.address, supplied.terminal, supplied.member, uart.sample(), recorded) ==
            RecordLookup::FOUND && recorded != stated)
        return Status(Err::INVALID_CONFIG, 0, "stated status mapping contradicts the recorded mapping");
    *retained = supplied; return Ok();
}
bool copyRecordedInputMapping(uint8_t address, uint8_t terminal, ESS::IoStatusMapping& output, bool member) {
    ESS::IoStatusMapping found = ESS::IoStatusMapping::UNKNOWN;
    if (!app || recordedInput(*app, address, terminal, member, uart.sample(), found) != RecordLookup::FOUND) return false;
    output = found; return true;
}
bool copyRecordedOutputMapping(uint8_t address, uint8_t output, ESS::IoStatusMapping& mapping) {
    ESS::IoStatusMapping found = ESS::IoStatusMapping::UNKNOWN;
    if (!app || recordedOutput(*app, address, output, uart.sample(), found) != RecordLookup::FOUND) return false;
    mapping = found; return true;
}
bool copyIoQualification(uint8_t address, uint8_t terminal, IoPurpose purpose, IoQualification& output, bool& valid, bool member) {
    if (!app) return false;
    const auto* retained = retainedIo(*app, address, terminal, member);
    if (!retained || !retained->target.id || retained->purpose != purpose) return false;
    valid = ioQualificationCurrent(*app, *retained, uart.sample());
    output = *retained; return true;
}
MotorControlRS::Status revokeIoQualification(uint8_t address, uint8_t terminalIndex, IoPurpose purpose, bool member) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    auto* retained = retainedIo(*app, address, terminalIndex, member);
    if (!retained || purpose > IoPurpose::SEGMENT) return Status(Err::INVALID_CONFIG, 0, "invalid terminal context");
    if (retained->purpose == purpose) *retained = IoQualification();
    const uint64_t now = uart.sample();
    // An in-flight frame settles normally. Cancellation does not erase its
    // evidence, imply a motor stop or grant a retry.
    for (auto& record : app->records) {
        bool dependent = purpose == IoPurpose::FINITE_MOVE &&
            (record.kind == App::OperationKind::MOVE || record.kind == App::OperationKind::VELOCITY) &&
            (record.ioQualificationMask & (1u << terminalIndex));
        if (record.kind == App::OperationKind::DRIVER && record.driver.kind == ESS::DriverKind::UPDATE) {
            const auto group = record.driver.group;
            const bool matching = (purpose == IoPurpose::ASSIGN && group == ESS::DriverGroup::IO) ||
                (purpose == IoPurpose::CONFIGURE && (group == ESS::DriverGroup::DRIVE || singleSettingGroup(group) ||
                    ESS::isTuningGroup(group))) ||
                (purpose == IoPurpose::SEGMENT && segmentGroup(group));
            dependent = matching && (terminalIndex < 4 ? record.driver.prerequisites.inputFacts[terminalIndex].supplied :
                record.driver.prerequisites.outputFacts[terminalIndex - 4].supplied);
        }
        if (dependent && record.operationId && record.address == address && record.groupChild == member && !terminal(*app, record)) {
            record.cancelContinuation = true;
            if (record.requestId.owner) app->owner.cancelUnsent(record.requestId, now);
        }
    }
    if (purpose == IoPurpose::FINITE_MOVE) {
        auto* m = member ? groupMember(*app, address) : nullptr;
        auto& stage = m ? m->stage : app->stage;
        if (stage.view.pending && (stage.ioQualificationMask & (1u << terminalIndex))) {
            stage.view.cancelled = true;
            if (stage.request.owner) app->owner.cancelUnsent(stage.request, now);
        }
    }
    return Ok();
}
MotorControlRS::Status installHomeQualification(const ESS::HomePrerequisites& supplied) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    App& a = *app;
    if (!qualificationIdle(a))
        return routeStatus(Probe::Action::BUSY, "home qualification requires idle application");
    auto checked = supplied;
    if (!homeReadiness(a, checked, uart.sample()))
        return Status(Err::INVALID_CONFIG, 0, "home qualification requires exact supplied facts and checked configuration/state/parameters");
    // Retain supplied timestamps/facts exactly; live observations are refreshed
    // only into the immutable admitted copy at submit time.
    a.homePrerequisites = supplied;
    return Ok();
}
bool inspectHomeQualification(ESS::HomePrerequisites& output, bool& valid) {
    if (!app || !app->homePrerequisites.target.id) return false;
    auto checked = app->homePrerequisites;
    valid = homeReadiness(*app, checked, nowUs());
    output = app->homePrerequisites; return true;
}
MotorControlRS::Status revokeHomeQualification() {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    app->homePrerequisites = ESS::HomePrerequisites();
    revokeActiveHomes(*app, uart.sample());
    // Historical completed contexts remain immutable; a retained current
    // reference is no longer usable after its external qualification is revoked.
    app->coordinateReference.nativeKnown = false;
    return Ok();
}
MotorControlRS::Status submitHome(const ESS::HomeRequest& request, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    const auto result = startHome(app, 0, app->axis.target.address, request, operationId);
    if (result != Probe::Action::OK)
        return routeStatus(result, "home not admitted");
    findRecord(*app, operationId)->programmaticHome = true;
    return Ok();
}
bool copyHomeResult(uint32_t operationId, ESS::HomeContext& output) {
    if (!app || !operationId) return false;
    const auto* record = findRecord(*app, operationId);
    if (!record || record->kind != App::OperationKind::HOME || !record->programmaticHome) return false;
    output = record->home; return true;
}
MotorControlRS::Status submitAction(uint8_t address, const MotorControlRS::ActionRequest& request, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    const auto admitted = startActionIn(*app, 0, address, request, operationId, false);
    if (admitted != Probe::Action::OK) return routeStatus(admitted, "action not admitted");
    findRecord(*app, operationId)->programmaticAction = true;
    return Ok();
}
MotorControlRS::Status submitStop(uint8_t address, const MotorControlRS::StopPolicy& policy, uint32_t& operationId) {
    MotorControlRS::ActionRequest request; request.kind = MotorControlRS::ActionKind::STOP; request.stop = policy;
    return submitAction(address, request, operationId);
}
bool copyActionResult(uint32_t operationId, ActionResult& output) {
    if (!app || !operationId) return false;
    auto* record = findRecord(*app, operationId);
    if (!record || record->kind != App::OperationKind::ACTION || !record->programmaticAction) return false;
    output.action = record->action; output.pending = resultPending(*app, *record);
    output.interruptedByStop = record->interruptedByStop;
    output.stopEscalation = record->stopEscalation; output.replacedOperationId = record->replacedOperationId;
    output.recoveryOperationId = record->stopRecoveryOperationId;
    output.beforeRecoveryKnown = record->stopBeforeRecoveryKnown; output.beforeRecovery = record->stopBeforeRecovery;
    output.recovery = record->stopRecoveryResult;
    if (!output.pending) { record->delivered = true; record->deliveredUs = nowUs(); }
    return true;
}
MotorControlRS::Status inspectReleaseAfterStop(uint32_t stopId, ReleaseAfterStopPrerequisites& output) {
    using namespace MotorControlRS;
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    const auto inspected = inspectRelease(*app, stopId, output);
    return routeStatus(inspected, "release facts unavailable");
}
MotorControlRS::Status submitReleaseAfterStop(uint32_t stopId, const ReleaseAfterStopPrerequisites& facts, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return routeStatus(Probe::Action::UNAVAILABLE, "application is not started");
    ActionRequest request; request.kind = ActionKind::RELEASE;
    const auto admitted = startActionIn(*app, 0, facts.target.address, request, operationId, false, stopId, &facts);
    if (admitted != Probe::Action::OK) return routeStatus(admitted, "release not admitted");
    findRecord(*app, operationId)->programmaticAction = true;
    return Ok();
}
bool releaseOperation(uint32_t operationId) {
    if (app && operationId && (lc57Record(*app, operationId) || tl57Record(*app, operationId))) return release(app, operationId) == Probe::Action::OK;
    if (app && operationId && (operationId == app->recovery.operationId || operationId == app->recoveryDisplaced.operationId))
        return release(app, operationId) == Probe::Action::OK;
    if (app && operationId && app->inputStart.view.operationId == operationId) return releaseInputStart(*app);
    if (app && operationId && (app->profileCandidate.view.operationId == operationId || app->targetPair.view.operationId == operationId))
        return release(app, operationId) == Probe::Action::OK;
    if (!app || !operationId) return false;
    if (auto* group = groupOperation(*app, operationId)) return releaseGroup(*app, *group) == Probe::Action::OK;
    const auto* record = findRecord(*app, operationId);
    return record && terminal(*app, *record) && release(app, operationId) == Probe::Action::OK;
}
// Group requests are built in App storage (PSRAM), never on the caller's stack.
static Probe::GroupCommand* groupRequest(Probe::GroupCommandKind kind) {
    if (!app) return nullptr;
    auto& command = app->group.command;
    command.~GroupCommand(); new (&command) Probe::GroupCommand();
    command.kind = kind; return &command;
}
static MotorControlRS::Status submitGroup(const Probe::GroupCommand* command, uint32_t* operationId, const char* message) {
    using namespace MotorControlRS;
    if (!app || !command) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    Probe::GroupReply reply;
    const auto result = groupCommand(app, 0, *command, reply);
    if (result != Probe::Action::OK)
        return Status(result == Probe::Action::UNSUPPORTED ? Err::UNSUPPORTED : Err::INVALID_CONFIG,
                      static_cast<int32_t>(result), reply.reason ? reply.reason : message);
    if (reply.operationId && operationId) {
        groupOperation(*app, reply.operationId)->programmatic = true; // Delivered without a console line.
        *operationId = reply.operationId;
    }
    return Ok();
}
MotorControlRS::Status declareGroup(const uint8_t* addresses, std::size_t count, uint32_t& operationId) {
    if (!addresses || !count || count > Probe::GROUP_CAPACITY)
        return routeStatus(Probe::Action::INVALID, "group needs 1..15 addresses");
    auto* command = groupRequest(Probe::GroupCommandKind::SET);
    if (command) { std::memcpy(command->addresses, addresses, count); command->count = count; }
    return submitGroup(command, &operationId, "group declaration not admitted");
}
MotorControlRS::Status clearGroup() {
    return submitGroup(groupRequest(Probe::GroupCommandKind::CLEAR), nullptr, "group clear requires an idle application");
}
MotorControlRS::Status declareGroupWiring(uint8_t address, uint8_t terminal, MotorControlRS::InputWiring state) {
    auto* command = groupRequest(Probe::GroupCommandKind::WIRING);
    if (command) { command->address = address; command->terminal = terminal; command->wiring = state; }
    return submitGroup(command, nullptr, "group wiring declaration not admitted");
}
MotorControlRS::Status declareWiring(uint8_t terminal, MotorControlRS::InputWiring state) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    Probe::WiringRequest request; request.terminal = terminal; request.state = state;
    Probe::WiringSnapshot ignored;
    const auto result = wiring(app, &request, ignored);
    if (result != Probe::Action::OK)
        return routeStatus(result, "wiring declaration not admitted");
    return Ok();
}
bool copyWiring(Probe::WiringSnapshot& output) {
    if (!app) return false;
    copyWiringState(*app, output); return true;
}
bool inspectGroup(Probe::GroupView& output) {
    if (!app) return false;
    output = buildGroupView(*app); return true;
}
MotorControlRS::Status installGroupStartSpeedRelation(const Probe::GroupStartSpeedRelation& supplied) {
    auto* command = groupRequest(Probe::GroupCommandKind::START_SPEED_RELATION);
    if (command) {
        command->address = supplied.relation.target.address;
        command->startSpeed = supplied;
    }
    return submitGroup(command, nullptr, "group start-speed qualification not admitted");
}
MotorControlRS::Status submitGroupMove(const Probe::GroupMoveRequest& request, uint32_t& operationId) {
    auto* command = groupRequest(Probe::GroupCommandKind::MOVE);
    if (command) command->move = request;
    return submitGroup(command, &operationId, "group move not admitted; inspect member readiness, policy or capacity");
}
MotorControlRS::Status submitGroupMoves(const Probe::GroupMemberMoves& request, uint32_t& operationId) {
    auto* command = groupRequest(Probe::GroupCommandKind::MEMBER_MOVES);
    if (command) command->memberMoves = request;
    return submitGroup(command, &operationId, "member moves not admitted; inspect intent, binding and readiness");
}
MotorControlRS::Status configureGroupAxis(uint8_t address, const Probe::AxisCommand& request, Probe::AxisView& output) {
    if (!app) return MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG, 0, "application is not started");
    return groupAxisCommand(*app, address, request, output);
}
MotorControlRS::Status installGroupReference(const Probe::GroupReference& reference) {
    auto* command = groupRequest(Probe::GroupCommandKind::REFERENCE);
    if (command) command->reference = reference;
    return submitGroup(command, nullptr, "member reference does not match current checked observations");
}
MotorControlRS::Status revokeGroupReference(uint8_t address) {
    auto* command = groupRequest(Probe::GroupCommandKind::REFERENCE_REVOKE);
    if (command) command->address = address;
    return submitGroup(command, nullptr, "member reference revocation requires idle member");
}
MotorControlRS::Status beginGroupPlan(Probe::GroupStartMode start, Probe::GroupFailurePolicy onFailure) {
    auto* command = groupRequest(Probe::GroupCommandKind::PLAN_BEGIN);
    if (command) { command->move.start = start; command->move.onFailure = onFailure; }
    return submitGroup(command, nullptr, "group plan not admitted");
}
MotorControlRS::Status addGroupPlanMember(uint8_t address, const MotorControlRS::MoveRequest& request) {
    auto* command = groupRequest(Probe::GroupCommandKind::PLAN_ADD);
    if (command) { command->address = address; command->move.move = request; }
    return submitGroup(command, nullptr, "group plan member not admitted");
}
MotorControlRS::Status clearGroupPlan() {
    return submitGroup(groupRequest(Probe::GroupCommandKind::PLAN_CLEAR), nullptr, "group plan clear failed");
}
MotorControlRS::Status submitGroupPlan(uint32_t& operationId) {
    return submitGroup(groupRequest(Probe::GroupCommandKind::PLAN_SUBMIT), &operationId, "group plan incomplete or stale");
}
MotorControlRS::Status submitGroupStop(MotorControlRS::StopBehavior behavior, uint32_t& operationId) {
    auto* command = groupRequest(Probe::GroupCommandKind::STOP);
    if (command) command->stop = behavior;
    return submitGroup(command, &operationId, "group stop not admitted");
}
MotorControlRS::Status submitGroupStateRead(uint32_t& operationId) {
    return submitGroup(groupRequest(Probe::GroupCommandKind::READ_STATE), &operationId, "group state read not admitted");
}
MotorControlRS::Status stagePositionMove(const MotorControlRS::PositionRequest& position, uint16_t speedRpm, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    MoveRequest request; request.position = position;
    request.speedRpm = speedRpm; request.ramp = MoveRamp::VERIFIED_CONFIGURED;
    const auto admitted = startSelectedStage(*app, request, operationId, true);
    if (admitted != Probe::Action::OK)
        return Status(admitted == Probe::Action::UNSUPPORTED ? Err::UNSUPPORTED : Err::INVALID_CONFIG,
            static_cast<int32_t>(admitted), app->settingsRefusal.reason ? app->settingsRefusal.reason :
                "stage not admitted; inspect readiness, units, limits or owner capacity");
    return Ok();
}
bool copyPositionStage(uint32_t operationId, Probe::PositionStageView& output) {
    if (!app || !operationId || app->stage.view.operationId != operationId) return false;
    output = app->stage.view; return true;
}
MotorControlRS::Status submitTargetPair(const Probe::TargetPairRequest& request, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    const auto admitted = startTargetPair(app, 0, request, operationId);
    if (admitted != Probe::Action::OK) return routeStatus(admitted, "target pair refused");
    app->targetPair.programmatic = true;
    return Ok();
}
bool copyTargetPair(uint32_t operationId, Probe::TargetPairResult& output) {
    if (!app || !operationId || app->targetPair.view.operationId != operationId) return false;
    auto& s = app->targetPair;
    output = s.view;
    if (s.programmatic && !s.view.pending) s.delivered = true;
    return true;
}
bool releaseTargetPair(uint32_t operationId) {
    return app && operationId && app->targetPair.view.operationId == operationId && releaseOperation(operationId);
}
MotorControlRS::Status submitProfileCandidate(const Probe::ProfileCandidate& candidate, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    const auto admitted = startProfileCandidate(app, 0, candidate, operationId);
    if (admitted != Probe::Action::OK)
        return Status(admitted == Probe::Action::TARGET_RANGE ? Err::ILLEGAL_VALUE : Err::INVALID_CONFIG,
            static_cast<int32_t>(admitted), admitted == Probe::Action::TARGET_RANGE ? "target_range" :
            app->settingsRefusal.reason ? app->settingsRefusal.reason : "candidate not admitted");
    app->profileCandidate.programmatic = true; return Ok();
}
MotorControlRS::Status submitParameterWrite(const Probe::ParameterWriteRequest& request, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    uint32_t id = 0;
    const auto admitted = startParameterWrite(*app, request, id);
    if (admitted != Probe::Action::OK)
        return routeStatus(admitted, "parameter write not admitted");
    operationId = id; return Ok();
}
MotorControlRS::Status restoreHomingParameters(uint32_t snapshotId, uint32_t& operationId) {
    Probe::ParameterWriteRequest request;
    request.kind = Probe::ParameterWriteKind::HOME_RESTORE; request.snapshotId = snapshotId;
    return submitParameterWrite(request, operationId);
}
MotorControlRS::Status restoreVelocityParameters(uint32_t snapshotId, uint32_t& operationId) {
    Probe::ParameterWriteRequest request;
    request.kind = Probe::ParameterWriteKind::VELOCITY_RESTORE; request.snapshotId = snapshotId;
    return submitParameterWrite(request, operationId);
}
MotorControlRS::Status setJogParameters(int16_t speedRpm, uint16_t accelerationTime, uint16_t decelerationTime,
                                       uint32_t& operationId) {
    Probe::ParameterWriteRequest request;
    request.kind = Probe::ParameterWriteKind::VELOCITY_SET;
    request.words[0] = static_cast<uint16_t>(speedRpm); request.words[1] = accelerationTime; request.words[2] = decelerationTime;
    return submitParameterWrite(request, operationId);
}
MotorControlRS::Status velocityLimits(const Probe::VelocityLimitsCommand* command, Probe::VelocityLimitsView& output) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    const auto result = velocityLimitsCommand(app, command, output);
    if (result != Probe::Action::OK) return routeStatus(result, output.reason);
    return Ok();
}
MotorControlRS::Status installPositionLimits(const Probe::PositionLimitsCommand& command, Probe::PositionLimitsView& output) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    if (command.kind != Probe::PositionLimitsCommandKind::SET) {
        positionLimitsWork(*app, nullptr, output); output.reason = "invalid_request";
        return routeStatus(Probe::Action::INVALID, "install needs a SET command");
    }
    const auto result = positionLimitsWork(*app, &command, output);
    if (result != Probe::Action::OK) return routeStatus(result, output.reason);
    return Ok();
}
bool inspectPositionLimits(Probe::PositionLimitsView& output) {
    if (!app) return false;
    positionLimitsWork(*app, nullptr, output);
    return true;
}
MotorControlRS::Status installCommunicationFacts(const Probe::CommunicationFactsCommand& command,
                                                 Probe::CommunicationFactsView& output) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    if (command.action != Probe::FactsAction::INSTALL)
        return routeStatus(Probe::Action::INVALID, "install needs an INSTALL command");
    const auto reply = communicationFactsWork(*app, command, output);
    if (reply.result != Probe::Action::OK) return routeStatus(reply.result,
        output.reason ? output.reason : "facts refused");
    return Ok();
}
bool inspectCommunicationFacts(Probe::CommunicationFactsView& output) {
    if (!app) return false;
    communicationFactsWork(*app, Probe::CommunicationFactsCommand(), output);
    return true;
}
MotorControlRS::Status revokeCommunicationFacts() {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    app->communicationFacts = Probe::CommunicationFacts();
    return Ok();
}
MotorControlRS::Status installPersistenceFacts(const Probe::PersistenceFactsCommand& command,
                                               Probe::PersistenceFactsView& output) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    if (command.action != Probe::FactsAction::INSTALL)
        return routeStatus(Probe::Action::INVALID, "install needs an INSTALL command");
    const auto reply = persistenceFactsWork(*app, command, output);
    if (reply.result != Probe::Action::OK) return routeStatus(reply.result,
        output.reason ? output.reason : "facts refused");
    return Ok();
}
bool inspectPersistenceFacts(Probe::PersistenceFactsView& output) {
    if (!app) return false;
    persistenceFactsWork(*app, Probe::PersistenceFactsCommand(), output);
    return true;
}
MotorControlRS::Status revokePersistenceFacts() {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    app->persistenceFacts = Probe::PersistenceFacts();
    return Ok();
}
MotorControlRS::Status persistenceNode(const Probe::NodeCommand& command, Probe::NodeView& output, const char** reason) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    const auto reply = persistenceNodeWork(*app, command, uart.sample());
    output = app->node.view;
    if (reason) *reason = reply.reason;
    if (reply.result != Probe::Action::OK) return routeStatus(reply.result,
        reply.reason ? reply.reason : "refused");
    return Ok();
}
MotorControlRS::Status revokePositionLimits() {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    Probe::PositionLimitsCommand command; command.kind = Probe::PositionLimitsCommandKind::DEFAULT;
    Probe::PositionLimitsView ignored;
    positionLimitsWork(*app, &command, ignored);
    return Ok();
}
MotorControlRS::Status tuningCandidates(const Probe::CandidatesCommand& command, Probe::CandidatesView& output) {
    using namespace MotorControlRS;
    if (!app) return Status(Err::INVALID_CONFIG, 0, "application is not started");
    const auto result = candidatesCommand(app, command, output);
    if (result != Probe::Action::OK) return routeStatus(result, output.reason);
    return Ok();
}
bool copyParameterWrite(uint32_t operationId, Probe::ParameterWriteView& output) {
    if (!app || !operationId || app->parameterWrite.view.operationId != operationId) return false;
    output = app->parameterWrite.view; return true;
}
bool copySettingsRefusal(Probe::SettingsRefusal& output) {
    if (!app || !app->settingsRefusal.reason) return false;
    output = app->settingsRefusal; return true;
}
bool copyProfileCandidate(uint32_t operationId, Probe::ProfileCandidateResult& output) {
    if (!app || !operationId || app->profileCandidate.view.operationId != operationId) return false;
    copyCandidate(app->profileCandidate, output); return true;
}
bool releaseProfileCandidate(uint32_t operationId) {
    return app && operationId && app->profileCandidate.view.operationId == operationId && releaseOperation(operationId);
}
bool copyGroupResult(uint32_t operationId, Probe::GroupResult& output) {
    if (!app || !operationId) return false;
    const auto* op = groupOperation(*app, operationId);
    if (!op) return false;
    output = op->result; return true;
}
void serviceApplication() {
    if (!app) { Platform::idle(10); return; }
    App& a = *app; bool serviceDue = true;
    RuntimeWitness::mark(RuntimeWitness::OWNER);
#if MOTORCONTROLRS_LOAD_FIXTURE
    serviceDue = !a.owner.active() || nowUs() >= nextServiceUs;
#endif
    if (serviceDue) {
        uint64_t sampled = uart.sample(); bool recoveryReady = !a.owner.recovering();
        RuntimeWitness::service(static_cast<uint32_t>(sampled / 1000), static_cast<uint32_t>(a.inputLines),
            static_cast<uint32_t>(a.outputCount), static_cast<uint32_t>(a.outputBlocked));
        if (a.owner.recovering() && sampled < a.recovery.deadlineUs && !a.runner.busy() &&
            !a.runner.transmitEnabled() && sampled >= a.recoveryGuardUntilUs) {
            if (!a.recovery.prepared) a.recovery.prepared = uart.clear();
            recoveryReady = a.recovery.prepared; sampled = uart.sample();
        }
        // A past-silent settle drains through the runner so that every late
        // byte is counted; clearing the adapter first would discard them unseen.
        if (a.owner.recovering() && a.discovery.settleId) recoveryReady = true;
        const bool hadDE = a.runner.transmitEnabled();
#if MOTORCONTROLRS_LOAD_FIXTURE
        loadFixture.serviced(sampled, a.owner.active());
#endif
        cancelInvalidPositionInterrupts(a, sampled);
        cancelInvalidHomes(a, sampled);
        cancelInvalidReleases(a, sampled);
        cancelInvalidPositionClears(a, sampled);
        // Check before the first byte. Once a frame has left, collect its
        // evidence first. The group checks again before issuing more work.
        if (a.owner.pending() || (a.owner.active() && !a.runner.result().txAccepted))
            cancelInvalidGroupStarts(a, sampled);
        cancelInvalidPositionStages(a, sampled);
        cancelInvalidProfileCandidate(a, sampled);
        cancelInvalidTargetPair(a, sampled);
        cancelInvalidParameterWrite(a, sampled);
        cancelInvalidPersistence(a, sampled);
        cancelInvalidInputStart(a, sampled);
        cancelInvalidLc57(a, sampled);
        for (auto& r : a.tl57) {
            const bool expired = (r.move && sampled >= dispatchDeadline(r.move->move)) ||
                (r.settings && sampled >= dispatchDeadline(r.settings->settings)) ||
                (r.home && sampled >= dispatchDeadline(r.home->home)) ||
                (r.jog && sampled >= dispatchDeadline(r.jog->jog));
            if (r.axisReserved && (expired || !currentTl57(a, r))) a.owner.cancelUnsent(r.requestId, sampled);
        }
        serviceLc57DueStops(a, sampled);
        serviceTl57DueStops(a, sampled);
        const auto* previous = a.owner.activeExpectation();
        // Only one commissioning request can own the UART. Pass its evidence
        // deadline to the final FIFO check, including the unsaved JOG inverse.
        if (a.persistenceRequest.owner) uart.setWriteDeadline(a.persistenceDispatchDeadline);
        else if (a.witness.writing && a.parameterWrite.phase == 1)
            uart.setWriteDeadline(std::min(a.parameterWrite.expiresUs, a.parameterWrite.view.deadlineUs));
        a.owner.service(sampled, recoveryReady);
        uart.setWriteDeadline(0);
        invalidateFactsForWrite(a, previous, sampled);
        serviceLc57(a, sampled);
        serviceTl57(a, sampled);
        if (hadDE && !a.runner.transmitEnabled()) a.recoveryGuardUntilUs = nowUs() + RECOVER_US;
#if MOTORCONTROLRS_LOAD_FIXTURE
        nextServiceUs = a.owner.active() ? sampled + loadFixture.ownerDelayUs() : 0;
#endif
    }
    RuntimeWitness::mark(RuntimeWitness::OPERATIONS);
    if (a.options.benchIo) a.options.benchIo->service(nowUs());
    serviceMotionProfile(a, nowUs());
    serviceCommissioning(a, nowUs());
    servicePersistence(a, nowUs());
    serviceDiscovery(a, nowUs());
    advanceReads(a, nowUs());
    advanceActions(a, nowUs());
    const uint64_t completedSampleUs = nowUs();
    serviceSelectedStage(a, completedSampleUs);
    serviceProfileCandidate(a, completedSampleUs);
    serviceTargetPair(a, completedSampleUs);
    serviceParameterWrite(a, completedSampleUs);
    serviceGroup(a, completedSampleUs); // No extra clock read while no group operation runs.
    serviceInputStart(a, completedSampleUs); // No clock read while no session exists.
    serviceCoordinates(a, completedSampleUs);
    RuntimeWitness::mark(RuntimeWitness::CONSOLE);
    a.console.serviceOutput(); deliver(a);
    auto& pair = a.targetPair;
    if (pair.view.operationId && !pair.programmatic && !pair.view.pending && !pair.delivered)
        pair.delivered = a.console.reportTargetPair(pair.commandId, pair.view.operationId, pair.view,
            &pair.serialTuple, pair.view.serialGeneration);
    auto& candidate = a.profileCandidate;
    if (candidate.view.operationId && !candidate.view.pending && !candidate.delivered) {
        copyCandidate(candidate, a.candidateOutput);
        if (candidate.programmatic || a.console.reportProfileStage(candidate.commandId, candidate.view.operationId,
                a.candidateOutput, &candidate.serialTuple, candidate.view.serialGeneration)) candidate.delivered = true;
    }
    serviceSimpleMotion(a, nowUs());
    serviceMonitor(a, nowUs());
    for (unsigned i = 0; i < 32 && Platform::availableConsole(); ++i) {
        const char c = static_cast<char>(Platform::readConsole()); ++a.inputBytes;
        if (c == '\n') ++a.inputLines;
        a.console.feed(c);
    }
#if MOTORCONTROLRS_LOAD_FIXTURE
    if (a.outputCount < OUTPUT_LINES - 2 && !a.console.outputPending()) {
        char text[265]; std::size_t size = 0;
        if (loadFixture.takeLine(text, sizeof(text), size)) emit(&a, text, size);
    }
#endif
    a.debug.service(a.console, a.outputCount >= OUTPUT_LINES - 2);
    drainOutput(a);
    if (!OwnerWatchdog::completed(completedSampleUs)) platformReady = false;
    RuntimeWitness::mark(RuntimeWitness::IDLE);
    if (!a.owner.active() || !serviceDue) Platform::idle(1);
}
} // namespace MotorControlRSExample
