// SPDX-License-Identifier: MIT
#include <MotorControlRS/MotorControlRS.h>
// Common intents must be usable before any concrete profile header is included.
static_assert(sizeof(MotorControlRS::VelocityRequest) > 0, "umbrella exports velocity intent");
#include <MotorControlRS/profiles/ess_rs/Homing.h>
// This target sees only the installed package's exported include directories.
#include <MotorControlRS/ReadOperation.h>
#include <MotorControlRS/profiles/ess_rs/Discovery.h>
#include <MotorControlRS/Axis.h>
#include <MotorControlRS/profiles/ess_rs/Reads.h>
#include <MotorControlRS/profiles/ess_rs/Actions.h>
#include <MotorControlRS/profiles/ess_rs/Position.h>
#include <MotorControlRS/VelocityOperation.h>
#include <MotorControlRS/profiles/ess_rs/Velocity.h>
#include <MotorControlRS/profiles/ess_rs/DriverSettings.h>
#include <MotorControlRS/profiles/ess_rs/Segments.h>
#include <MotorControlRS/profiles/ess_rs/ControlSettings.h>
#include <MotorControlRS/profiles/ess_rs/Tuning.h>
#include <MotorControlRS/profiles/ess_rs/Communication.h>
#include <MotorControlRS/profiles/ess_rs/Persistence.h>
#include <MotorControlRS/profiles/ess_rs/InputStart.h>
#include <MotorControlRS/ActionOperation.h>
#include <MotorControlRS/MotorControlRS.h>
#include <MotorControlRS/MoveOperation.h>
#include <MotorControlRS/Status.h>
#include <MotorControlRS/Traffic.h>
#include <MotorControlRS/Units.h>
#include <MotorControlRS/Version.h>
#include <MotorControlRS/profiles/ess_rs/Codec.h>
#include <MotorControlRS/profiles/ess_rs/Defaults.h>
#include <MotorControlRS/profiles/ess_rs/Registers.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Codec.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Discovery.h>
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Discovery.h>
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Position.h>
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Velocity.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Reads.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Actions.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Position.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Velocity.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Settings.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/NativeSettings.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Homing.h>
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Registers.h>
#include <MotorControlRS/profiles/ess_rs/Traffic.h>
#include <MotorControlRS/profiles/ess_rs/Types.h>
#include <cstring>

namespace {
#if __cplusplus >= 201703L
// v1.1.0 positional initializers. A field inserted in the middle can silently
// redirect a timestamp even when the initializer still compiles.
bool positionalInitializers() {
    using namespace MotorControlRS;
    const VelocityRequest request{Rational(30), VelocityUnit(PositionUnit::TURNS, TimeUnit::MINUTE),
        CoordinateFrame::NATIVE, 1, Rounding::EXACT, 0, false, 0, VelocityRamp::VERIFIED_CONFIGURED,
        0, 0, AccelerationUnit(), AccelerationUnit(), 0.0, false, false, 1000000, StopPolicy()};
    const ESS_RS::VelocityPrerequisites facts{{}, 1, true, true, true, true, true, 250, 500};
    const ESS_RS::InputStartResult input{
        {}, {}, {}, {}, {}, {}, {}, 0, false, false, false, false, 0, 0, 0, 0, 0,
        false, false, false, false, 0, false, false, false, 0, 0, 100, 200,
        3, 0, 0, 0, 0, 0, 0, Status()};
    return request.durationUs == 1000000 && request.rampRounding == Rounding::EXACT &&
           facts.accelerationTime == 250 && facts.decelerationTime == 500 && !facts.rampTimeVerified &&
           input.lastRequestUs == 100 && input.lastReplyEndUs == 200 && input.samples == 3 &&
           input.completedUs == 0 && !input.arrived;
}
#endif

bool inputStartCoverage(const MotorControlRS::ReadTarget& target) {
    using namespace MotorControlRS;
    using namespace MotorControlRS::ESS_RS;
    // FC03 0x0006/7 from drive 1, stationary at zero with X0 inactive.
    const uint8_t stopped[] = {1,3,14,0,0,0,1,0,0,0,0,0,0,0,0,0,0,0xEB,0xE9};
    InputStartPrerequisites p;
    p.target = target; p.configurationGeneration = 3; p.function = 7;
    p.positionModeKnown = p.wordOrderKnown = p.expectedKnown = true;
    p.expectedDisplacement = 100; p.sourceInhibitedUntilArmed = true;
    p.baselineKnown = true; p.baselineWords[1] = 1; p.baselineUs = 100;
    InputStartOptions options;
    options.windowUs = 300000; options.postReleaseUs = 200000;
    InputStartContext c;
    if (!prepareInputStart(c, p, 23, options, 1000)) return false;
    InputStartEvent e;
    e.operationId = 23; e.kind = InputStartEventKind::ISOLATION; e.held = true;
    if (!advanceInputStart(c, e, 1000)) return false;
    e.kind = InputStartEventKind::SAMPLE;
    e.transport.target = target; e.transport.qualified = true;
    e.transport.frame = stopped; e.transport.length = sizeof(stopped);
    PreparedInputStart work;
    const auto sample = [&](uint64_t at, bool preEdge) {
        if (!preEdge && (!nextInputStart(c, at, work) || work.kind != InputStartWork::SAMPLE ||
                         work.length != 8 || work.bytes[1] != 3)) return false;
        e.preEdge = preEdge; e.sequence = preEdge ? 0 : work.sequence; e.requestUs = at;
        e.transport.earliestUs = e.transport.latestUs = at + 1000;
        return advanceInputStart(c, e, at + 1000).isOk();
    };
    if (!sample(1000, true) || !noteInputStartSource(c, 3000, true) ||
        !noteInputStartSource(c, 4000, false)) return false;
    for (unsigned i = 1; i <= 4; ++i)
        if (!sample(1000 + i * options.pollIntervalUs, false)) return false;
    // The fourth sample closes before OFF + 200 ms. Time alone cannot cover the gap.
    InputStartContext stalled = c;
    InputStartEvent time; time.operationId = 23;
    InputStartResult result;
    if (!advanceInputStart(stalled, time, 301000) || !getInputStart(stalled, result) ||
        result.outcome != InputStartOutcome::DEADLINE || result.start != InputStartEvidence::UNCONFIRMED ||
        !nextInputStart(stalled, 301000, work) || work.kind != InputStartWork::DONE) return false;
    return sample(251000, false) && advanceInputStart(c, time, 252000) && getInputStart(c, result) &&
           result.outcome == InputStartOutcome::NO_START && result.start == InputStartEvidence::NONE_SEEN &&
           nextInputStart(c, 252000, work) && work.kind == InputStartWork::DONE;
}

bool scalarSettings(const MotorControlRS::ReadTarget& target) {
    using namespace MotorControlRS;
    using namespace MotorControlRS::ESS_RS;
    // Independent FC03/FC06 vectors: native start-speed maximum and auxiliary
    // choice 11. Neither stored result qualifies active behavior or a home.
    const struct {
        DriverGroup group;
        uint16_t reg, value;
        uint8_t read[8], write[8], readback[7];
    } cases[] = {
        {DriverGroup::POSITION_START_SPEED, 0x0020, 3000,
            {1,3,0,0x20,0,1,0x85,0xC0}, {1,6,0,0x20,0x0B,0xB8,0x8F,0x42},
            {1,3,2,0x0B,0xB8,0xBF,0x06}},
        {DriverGroup::HOMING_AUXILIARY, 0x0030, 11,
            {1,3,0,0x30,0,1,0x84,0x05}, {1,6,0,0x30,0,11,0xC8,0x02},
            {1,3,2,0,11,0xF9,0x83}}
    };
    const uint8_t unknownPrior[] = {1,3,2,0xFF,0xFF,0xB9,0xF4};
    for (const auto& item : cases) {
        DriverContext context; PreparedDriver work;
        if (!prepareDriverRead(context, target, 20, 3, 100, 5000, item.group) ||
            !nextDriver(context, 100, work) || work.write || work.count != 1 ||
            work.length != sizeof(item.read) || std::memcmp(work.bytes, item.read, sizeof(item.read))) return false;
        ActionEvent event; event.transport.target = target; event.transport.operationId = 20;
        event.transport.frame = unknownPrior; event.transport.length = sizeof(unknownPrior);
        event.transport.txAccepted = 8; event.transport.qualified = true;
        event.transport.earliestUs = 200; event.transport.latestUs = 220;
        event.txComplete = event.responseConfirmed = true;
        DriverPrerequisites prerequisites;
        if (!advanceDriver(context, event, 230) || !getDriver(context, prerequisites.previous) ||
            prerequisites.previous.raw[0] != 0xFFFF || prerequisites.previous.knownFields ||
            prerequisites.previous.provenance[0].length != 7) return false;
        prerequisites.configurationGeneration = 3;
        prerequisites.stationaryTarget = prerequisites.triggerTarget = target;
        prerequisites.triggerConfigurationGeneration = 3;
        prerequisites.stationaryQualified = prerequisites.inputsPermit = prerequisites.externalTriggerInhibitedQualified = true;
        prerequisites.stationaryEarliestUs = prerequisites.triggerEarliestUs = 230;
        prerequisites.stationaryLatestUs = prerequisites.triggerLatestUs = 230;
        prerequisites.maxAgeUs = 1000;
        DriverRequest request; request.configurationGeneration = 3;
        const Status selected = item.group == DriverGroup::POSITION_START_SPEED ?
            preparePositionStartSpeed(request, item.value) :
            prepareHomingAuxiliary(request, HomingAuxiliary::KEEP_POSITION_SUBTRACT_OFFSET);
        if (!selected || !prepareDriverSettings(context, target, 21, request, prerequisites, 300, 5000) ||
            !nextDriver(context, 300, work) || !work.write || work.reg != item.reg ||
            work.length != sizeof(item.write) || std::memcmp(work.bytes, item.write, sizeof(item.write)) ||
            driverWriteDeadline(context) != 1100) return false;
        event.transport.operationId = 21; event.transport.frame = item.write;
        event.transport.length = sizeof(item.write); event.transport.earliestUs = 400; event.transport.latestUs = 420;
        if (!advanceDriver(context, event, 430) || !nextDriver(context, 430, work) || work.write ||
            work.step != 1 || work.count != 1 || work.reg != item.reg ||
            std::memcmp(work.bytes, item.read, sizeof(item.read))) return false;
        event.transport.step = 1; event.transport.frame = item.readback; event.transport.length = sizeof(item.readback);
        event.transport.earliestUs = 500; event.transport.latestUs = 520;
        if (!advanceDriver(context, event, 530) || context.state != ReadState::SUCCEEDED ||
            context.effects != 1 || context.uncertain || context.prerequisites.previous.raw[0] != 0xFFFF ||
            !context.progress[0].acknowledged || !context.progress[0].readbackKnown ||
            context.progress[0].readback != item.value || context.progress[0].activeKnown) return false;
    }
    return true;
}

bool admittedSwitchHomes(const MotorControlRS::ReadTarget& target) {
    using namespace MotorControlRS;
    using namespace MotorControlRS::ESS_RS;
    // Fixture-supplied mechanical/input/index qualification is independent of
    // register reads. These representative limit/origin/combined methods cover
    // both index and non-index admission without running a physical trajectory.
    const struct {
        HomingMethod method;
        uint16_t functions[2];
        uint8_t roles;
        bool index;
        uint8_t staging[21];
    } cases[] = {
        {HomingMethod::METHOD_1, {3,0}, 4, true,
            {1,16,0,49,0,6,12,0,1,0,60,0,30,0,100,0,0,0,0,0x55,0x67}},
        {HomingMethod::METHOD_3, {1,0}, 1, true,
            {1,16,0,49,0,6,12,0,3,0,60,0,30,0,100,0,0,0,0,0x5E,0xDF}},
        {HomingMethod::METHOD_7, {1,2}, 3, true,
            {1,16,0,49,0,6,12,0,7,0,60,0,30,0,100,0,0,0,0,0x4B,0xEF}},
        {HomingMethod::METHOD_24, {1,2}, 3, false,
            {1,16,0,49,0,6,12,0,24,0,60,0,30,0,100,0,0,0,0,0x2F,0x3B}},
        {HomingMethod::METHOD_28, {1,3}, 5, false,
            {1,16,0,49,0,6,12,0,28,0,60,0,30,0,100,0,0,0,0,0x3A,0x0B}}
    };
    AxisConfig axis; axis.target = target; axis.generation = 3;
    for (const auto& item : cases) {
        HomeRequest request; request.method = item.method; request.configurationGeneration = 3;
        HomePrerequisites p; p.target = target; p.configurationGeneration = 3;
        p.qualifiedMethod = item.method; p.qualifiedSearchSpeed = 60; p.qualifiedReturnSpeed = 30; p.qualifiedRampTime = 100;
        p.methodQualified = p.nativeRatesQualified = p.nativeRampQualified = p.zeroOffsetQualified = true;
        p.auxiliaryQualified = p.inputsQualified = p.readinessQualified = p.referenceSemanticsQualified = true;
        p.observeInputs = true; p.indexQualified = item.index; p.availableInputs = item.roles;
        p.observedUs = p.qualifiedUs = p.ioObservedUs = p.readbackObservedUs = 2300;
        p.maximumAgeUs = p.qualificationMaximumAgeUs = 1000; p.rawMotion = 1;
        for (unsigned slot = 0; slot < 2; ++slot) {
            p.inputFunctions[slot] = item.functions[slot];
            if (item.functions[slot]) p.inputWiring[slot] = InputWiring::CONNECTED;
        }
        HomeContext home; PreparedHome work;
        if (!checkHomeQualification(p, 2400) || !MotorControlRS::prepareHome(home, axis, 22, request, p, 2400, 10000) ||
            !nextHome(home, 2400, work) || !work.write || work.reg != 0x0031 || work.count != 6 ||
            work.length != sizeof(item.staging) || std::memcmp(work.bytes, item.staging, sizeof(item.staging))) return false;
        ActionEvent cancel; cancel.transport.target = target; cancel.transport.operationId = 22;
        cancel.transport.kind = ReadEventKind::CANCEL;
        AxisReference reference; reference.nativePosition = 77;
        if (!advanceHome(home, cancel, 2500) || home.outcome != ActionOutcome::CANCELLED || home.stagingApplied ||
            home.execution != ActionExecution::NOT_TRANSMITTED || getHomeReference(home, 2500, 1000, reference) ||
            reference.nativePosition != 77) return false;
    }
    return true;
}
} // namespace

int main() {
#if __cplusplus >= 201703L
    if (!positionalInitializers()) return 1;
#endif
    namespace Lc = MotorControlRS::Lichuan_LC57BK_RS485;
    Lc::SegmentCandidate record;
    record.index = Lc::SegmentIndex::S7;
    record.targetBits = 0x12345;
    record.accelerationMs = record.decelerationMs = 100;
    uint16_t words[Lc::SEGMENT_WORDS] = {};
    Lc::SettingsPrerequisites missingFacts;
    Lc::SettingsContext settings;
    if (!Lc::encodeSegment(record, words) || words[1] != 0x2345 || words[2] != 1 ||
        Lc::prepareSegmentSettings(settings, record, missingFacts, 1, 100, 1000)) return 129;
    Lc::HomeParameters nativeHome;
    nativeHome.method = Lc::HomeMethod::POSITIVE_INDEX_TRAVEL;
    nativeHome.positionBits = 0x7FFFFFFF;
    nativeHome.searchSpeedRpm = 100; nativeHome.returnSpeedRpm = 10;
    nativeHome.accelerationMs = nativeHome.decelerationMs = 100;
    uint8_t homeFrame[Lc::HOME_REQUEST_BYTES] = {};
    if (!Lc::homeMethodInfo(nativeHome.method)->postHomeTravel ||
        Lc::buildHomingParameters(1, nativeHome, homeFrame, sizeof(homeFrame)) != 23 ||
        homeFrame[8] != 19 || homeFrame[11] != 127) return 130;
    const auto* encoderSetting = Lc::nativeSettingInfo(Lc::NativeSetting::ENCODER_LINES);
    if (!encoderSetting || encoderSetting->reg != 0x0013 || !encoderSetting->coordinateAffecting) return 131;
    const auto* disputed = Lc::findRegister(0x2403);
    if (!disputed || std::strcmp(disputed->parameter, "PA_060") || Lc::findRegister(0x2607)) return 120;
    if (!Lc::validateReadRegistersRequest(1, 0x0312, 2) ||
        Lc::validateWriteSingleRegisterRequest(1, disputed->address, 0, Lc::SingleWrite::SETTING)) return 121;
    MotorControlRS::ESS_RS::PersistenceContext persistence;
    MotorControlRS::ESS_RS::PersistencePrerequisites backup;
    if (MotorControlRS::ESS_RS::prepareSave(persistence, MotorControlRS::ReadTarget(), 1, backup, 100, 200)) return 99;
    MotorControlRS::ESS_RS::InputStartContext inputStart; // Wired bench 08 core: empty facts refuse.
    if (MotorControlRS::ESS_RS::prepareInputStart(inputStart, MotorControlRS::ESS_RS::InputStartPrerequisites(), 1,
                                                  MotorControlRS::ESS_RS::InputStartOptions(), 100)) return 98;
    using namespace MotorControlRS;
    using namespace MotorControlRS::ESS_RS;
    ReadTarget target; target.id = 1; target.address = 1; target.generation = 2;
    if (!inputStartCoverage(target)) return 134;
    if (!scalarSettings(target)) return 112;
    if (!admittedSwitchHomes(target)) return 113;
    ReadContext velocityRead; PreparedRead velocityWork;
    if (!readCapabilities().velocityParameters ||
        !prepareVelocityParameters(velocityRead, target, 17, 3, 100, 1000) ||
        !nextRead(velocityRead, 100, velocityWork) || velocityWork.first != 0x001D ||
        velocityWork.count != 3 || velocityWork.length != 8) return 106;
    const uint8_t velocityReply[] = {1,3,6,0,0x3C,0,0x32,0,0x64,0xD1,0x54};
    ReadEvent velocityEvent; velocityEvent.target = target; velocityEvent.operationId = 17;
    velocityEvent.frame = velocityReply; velocityEvent.length = sizeof(velocityReply);
    velocityEvent.qualified = true; velocityEvent.earliestUs = 200; velocityEvent.latestUs = 220; velocityEvent.txAccepted = 8;
    VelocityParametersObservation velocityParameters;
    if (!advanceRead(velocityRead, velocityEvent, 230) || !getVelocityParameters(velocityRead, velocityParameters) ||
        velocityParameters.configurationGeneration != 3 || velocityParameters.rawSpeed != 60 ||
        velocityParameters.rawAccelerationTime != 50 || velocityParameters.rawDecelerationTime != 100) return 107;
    ReadContext homingRead; PreparedRead homingWork;
    if (!readCapabilities().homingParameters || !prepareHomingParameters(homingRead,target,18,3,100,1000) ||
        !nextRead(homingRead,100,homingWork) || homingWork.first != 0x0030 || homingWork.count != 7 ||
        homingWork.length != 8 || expectedReadRegistersLen(homingWork.count) != 19) return 108;
    const uint8_t homingReply[] = {1,3,14,0,7,0,24,0,60,0,30,0,100,0x12,0x34,0xAB,0xCD,0xEE,0x29};
    ReadEvent homingEvent; homingEvent.target = target; homingEvent.operationId = 18;
    homingEvent.frame = homingReply; homingEvent.length = sizeof(homingReply);
    homingEvent.qualified = true; homingEvent.earliestUs = 200; homingEvent.latestUs = 220; homingEvent.txAccepted = 8;
    HomingParametersObservation homingParameters;
    if (!advanceRead(homingRead,homingEvent,230) || !getHomingParameters(homingRead,homingParameters) ||
        homingParameters.rawAuxiliary != 7 || homingParameters.rawMethod != 24 ||
        homingParameters.rawOffsetWords[0] != 0x1234 || homingParameters.rawOffsetWords[1] != 0xABCD ||
        !homingParameters.methodKnown || homingParameters.methodSupport != HomeSupport::IMPLEMENTED ||
        homingParameters.offsetWordOrderResolution != ReadResolution::WORD_ORDER_UNRESOLVED ||
        homingParameters.configurationGeneration != 3) return 109;
    PositionCommand desired;
    desired.subdivision = 1000; desired.target = target; desired.speedRpm = 60;
    desired.accelerationTime = desired.decelerationTime = 100;
    MoveContext nativeMove; PreparedMove nativeWork;
    if (!desired.prepareRelative(nativeMove, 12, 100, 100, 1000000) ||
        !nextMove(nativeMove, 100, nativeWork) || nativeWork.length != 19 ||
        nativeMove.admission != MoveAdmission::NATIVE_INTENT) return 104;
    uint8_t rawStart[8];
    if (buildStartPosition(1, true, rawStart, sizeof(rawStart)) != 8) return 105;
    // A fixture-supplied active profile qualifies a native stored retrigger.
    // Production callers retain this independently of new command intent.
    desired.setup = MoveSetup::USE_STORED;
    desired.interruption = PositionInterruption::INTERRUPT_CURRENT;
    desired.configurationGeneration = 3;
    StoredPositionQualification& stored = desired.stored;
    stored.target = target; stored.configurationGeneration = 3;
    stored.originalOperationId = 12; stored.subdivision = 1000;
    stored.profile.startSpeed = 0; stored.profile.speed = 60;
    stored.profile.accelerationTime = stored.profile.decelerationTime = 100;
    stored.profile.targetBits = 100; stored.qualified = true;
    stored.qualifiedUs = 100; stored.maximumAgeUs = 1000;
    MoveContext replacement;
    if (!desired.prepareRelative(replacement, 19, 100, 100, 1000000) ||
        !nextMove(replacement, 100, nativeWork) || nativeWork.length != 8 ||
        nativeWork.value != 9 || nativeWork.deadlineUs != 1100 ||
        replacement.stored.originalOperationId != 12 || replacement.prepared.endpointKnown ||
        buildStartPosition(1, true, PositionInterruption::INTERRUPT_CURRENT, rawStart, sizeof(rawStart)) != 8)
        return 110;
    const uint8_t interruptAck[] = {1,6,0,0x27,0,9,0xF9,0xC7};
    ActionEvent interruptEvent; interruptEvent.transport.target = target;
    interruptEvent.transport.operationId = 19; interruptEvent.transport.step = nativeWork.step;
    interruptEvent.transport.frame = interruptAck; interruptEvent.transport.length = sizeof(interruptAck);
    interruptEvent.transport.txAccepted = 8; interruptEvent.txComplete = true;
    interruptEvent.transport.qualified = true; interruptEvent.responseConfirmed = true;
    interruptEvent.transport.earliestUs = 200; interruptEvent.transport.latestUs = 220;
    if (!advanceMove(replacement, interruptEvent, 230) || replacement.outcome != ActionOutcome::ACKNOWLEDGED ||
        replacement.completion != ActionCompletion::NOT_OBSERVED) return 111;
    DiscoveryCapabilities discovery;
    ESS_RS::PreparedProbe probe;
    if (discoveryProfileCount() != 3 || !getDiscoveryCapabilities(DriveProfile::ESS_RS, discovery) ||
        !discovery.nonChanging || !MotorControlRS::prepareProbe(probe, DriveProfile::ESS_RS, target, 1, 100, 1000) ||
        probe.length != 8) return 100;
    const uint8_t probeReply[] = {1, 3, 2, 3, 5, 0x78, 0xB7};
    ReadEvent probeEvent; probeEvent.target = target; probeEvent.operationId = 1;
    probeEvent.frame = probeReply; probeEvent.length = sizeof(probeReply); probeEvent.qualified = true;
    probeEvent.earliestUs = 200; probeEvent.latestUs = 220; probeEvent.txAccepted = 8;
    ESS_RS::ProbeObservation responder;
    if (!MotorControlRS::checkProbe(probe, probeEvent, 230, responder) || responder.outcome != ProbeOutcome::RESPONDER ||
        responder.rawModel != 0x0305 || responder.confidence != ProbeConfidence::RESPONDER_MODEL_UNRESOLVED) return 101;
    ActiveSerialTuple lcTuple;
    lcTuple.known = true; lcTuple.baud = 19200; lcTuple.dataBits = 8;
    lcTuple.parity = SerialParity::NONE; lcTuple.stopBits = 1;
    Lichuan_TL57_RS485::PreparedProbe tlProbe;
    Lichuan_TL57_RS485::ProbeObservation tlObservation;
    if (!MotorControlRS::prepareProbe(tlProbe, DriveProfile::LICHUAN_TL57, target, 1, 100, 1000, lcTuple) ||
        tlProbe.length != 8 || tlProbe.bytes[3] != 1 ||
        !MotorControlRS::checkProbe(tlProbe, probeEvent, 230, tlObservation) ||
        tlObservation.confidence != ProbeConfidence::RESPONDER_ONLY || tlObservation.rawVersion != 0x0305) return 126;
    {
        namespace Tl = MotorControlRS::Lichuan_TL57_RS485;
        Tl::ReadBinding binding;
        binding.target = target; binding.activeSerial = lcTuple;
        binding.configurationGeneration = 2; binding.referenceGeneration = 3;
        Tl::ActionContext action;
        Tl::PreparedAction command;
        ActionRequest stop; stop.kind = ActionKind::STOP; stop.stop.behavior = StopBehavior::PROFILE_NORMAL;
        if (!Tl::prepareAction(action, binding, stop, 11, 100, 1000) || !Tl::nextAction(action, 100, command) ||
            !command.write || command.reg != 78 || command.value != 32) return 129;
        Tl::ReadContext read;
        Tl::PreparedRead work;
        if (!Tl::prepareRead(read, binding, Tl::ReadKind::STATE, 12, 100, 1000) ||
            !Tl::nextRead(read, 100, work) || work.first != 4 || work.count != 7) return 127;
        uint8_t bytes[] = {1, 3, 14, 0, 0x11, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0xFC, 0x18, 0, 0, 0, 0};
        const uint16_t crc = Tl::calcCrc16(bytes, sizeof(bytes) - 2);
        bytes[17] = static_cast<uint8_t>(crc); bytes[18] = static_cast<uint8_t>(crc >> 8);
        Tl::ReadResponse response;
        response.binding = binding; response.transport = probeEvent; response.responseConfirmed = true;
        response.transport.operationId = 12; response.transport.frame = bytes; response.transport.length = sizeof(bytes);
        Tl::StateObservation state;
        if (!Tl::advanceRead(read, response, 230) || !Tl::getState(read, state) || state.rawPosition != -1000 ||
            !Tl::stationaryEvidence(state, binding, 230, 100)) return 128;
        Tl::JogCommand jog;
        jog.rpm = -100; jog.durationUs = 100000; jog.accelerationMs = jog.decelerationMs = 10;
        Tl::JogPrerequisites jf;
        jf.binding = binding; jf.stationary = state; jf.maximumAgeUs = 1000;
        jf.externalTriggersInhibited = true; jf.maximumRpm = 200; jf.minimumRampMs = 5;
        Tl::JogContext run; Tl::PreparedAction jogWire;
        if (!Tl::prepareJog(run,jog,jf,Tl::JogTiming(),14,230,2000000) || !Tl::nextJog(run,230,jogWire) ||
            jogWire.reg != 48 || jogWire.value != uint16_t(-100) || run.stop.value != 32) return 132;
        Tl::MoveContext m; Tl::PositionCommand move; Tl::PositionPrerequisites facts;
        facts.state = state; facts.binding = binding; facts.loop = Tl::LoopMode::OPEN; facts.externalTriggersInhibited = true;
        facts.maximumRpm = 100; facts.minimumRampMs = 1; facts.maximumTravelPulses = 1000;
        AxisConfig axis; axis.target = target; axis.generation = binding.referenceGeneration; axis.supportedRelativeBases = 2;
        // Both approximate inputs round to 3000 rpm. Only the second fits the limit.
        VelocityRequest speed;
        speed.frame = CoordinateFrame::MOTOR; speed.configurationGeneration = axis.generation;
        speed.unit = VelocityUnit(PositionUnit::RADIANS, TimeUnit::MINUTE);
        speed.rounding = Rounding::NEAREST; speed.approximate = true;
        speed.maximumApproximationErrorRpm = speed.maximumQuantizationErrorRpm = 1e-8;
        speed.stop.behavior = StopBehavior::PROFILE_NORMAL; speed.ramp = VelocityRamp::VERIFIED_CONFIGURED;
        speed.durationUs = 100000;
        jf.maximumRpm = 3000;
        Tl::JogContext bounded;
        speed.value = Rational(1884955592153875LL, 100000000000ULL);
        if (Tl::prepareVelocity(bounded, speed, axis, 20, 30, jf, Tl::JogTiming(), 15, 230, 2000000) ||
            Tl::nextJog(bounded, 230, jogWire)) return 135;
        speed.value = Rational(1884955592153775LL, 100000000000ULL);
        if (!Tl::prepareVelocity(bounded, speed, axis, 20, 30, jf, Tl::JogTiming(), 15, 230, 2000000) ||
            !Tl::nextJog(bounded, 230, jogWire) || jogWire.reg != 48 || jogWire.value != 3000) return 136;
        AxisReference ref; ref.target = target; ref.configurationGeneration = axis.generation; ref.nativeKnown = true;
        ref.basis = RelativeBasis::COMMANDED; ref.nativePosition = state.rawPosition; ref.source = ScaleSource::READBACK;
        ref.observedUs = state.earliestUs; ref.maximumAgeUs = 1000;
        move.move.position.basis = ref.basis; move.move.position.configurationGeneration = axis.generation;
        move.move.position.value = Rational(1000); move.move.speedRpm = 100; move.accelerationMs = move.decelerationMs = 10;
        Tl::PreparedMove wire;
        if (!Tl::prepareMove(m,move,axis,ref,facts,13,230,2000) || !Tl::nextMove(m,230,wire) ||
            wire.function != 16 || wire.count != 2 || wire.reg != 55 || m.target.endpointNative != 0) return 130;
    }
    Lichuan_LC57BK_RS485::PreparedProbe lcProbe;
    Lichuan_LC57BK_RS485::ProbeObservation lcObservation;
    if (!MotorControlRS::prepareProbe(lcProbe, DriveProfile::LICHUAN_LC57BK, target, 1, 100, 1000, lcTuple) ||
        lcProbe.length != 8 || lcProbe.bytes[3] != 0x10 ||
        !MotorControlRS::checkProbe(lcProbe, probeEvent, 230, lcObservation) ||
        lcObservation.confidence != ProbeConfidence::RESPONDER_ONLY || lcObservation.rawSubdivision != 0x0305) return 112;
    {
        namespace Lc = Lichuan_LC57BK_RS485;
        Lc::ReadBinding binding; binding.target = target; binding.activeSerial = lcTuple;
        binding.configurationGeneration = 3;
        Lc::ReadContext read;
        Lc::PreparedRead work;
        Lc::ReadRequest selection; selection.kind = Lc::ReadKind::VELOCITY_PARAMETERS;
        if (!Lc::readCapabilities().state || !Lc::prepareRead(read, binding, selection, 2, 100, 1000) ||
            !Lc::nextRead(read, 100, work) || work.first != 0x2409 || work.count != 3 || work.length != 8) return 113;
        Lc::ActionBinding actionBinding; actionBinding.read = binding; actionBinding.coordinateGeneration = 1;
        Lc::ActionContext action;
        Lc::PreparedAction step;
        StopPolicy stop; stop.behavior = StopBehavior::PROFILE_EMERGENCY;
        if (!Lc::prepareStop(action, actionBinding, 3, stop, 100, 1000) || !Lc::nextAction(action, 100, step) ||
            step.reg != 0x2402 || step.value != 0x40 || !step.write || !step.urgent) return 114;
        Lc::PositionCommand position;
        position.segment.segment = 7; position.segment.mode = 0x80;
        position.segment.targetBits = 0x00010002; position.segment.speedRpm = 60;
        position.segment.accelerationMs = position.segment.decelerationMs = 100;
        position.ramp = MoveRamp::VERIFIED_CONFIGURED;
        Lc::MovePrerequisites facts; facts.binding = actionBinding; facts.qualification.binding = binding;
        facts.qualification.stationaryQualified = true; facts.qualification.stationaryObservedUs = 100;
        facts.inputTriggerInhibited = true;
        facts.limits.maximumRpm = 60; facts.limits.minimumRampMs = 100;
        Lc::MoveContext move;
        Lc::PreparedMove first;
        if (!Lc::prepareNativeMove(move, position, facts, 4, ActionOptions(), 100, 1000) ||
            !Lc::nextMove(move, 100, first) || first.function != 3 || first.reg != 0x0010 ||
            first.count != 1 || first.length != 8) return 115;
        Lc::VelocityPrerequisites jogFacts; jogFacts.binding = actionBinding; jogFacts.qualification = facts.qualification;
        jogFacts.inputTriggerInhibited = true; jogFacts.maximumSpeedWord = 100; jogFacts.minimumRampMs = 50;
        Lc::JogCommand jog; jog.direction = Lc::JogDirection::POSITIVE; jog.speedWord = 50;
        jog.accelerationMs = jog.decelerationMs = 100; jog.durationUs = 10000;
        jog.ramp = VelocityRamp::VERIFIED_CONFIGURED; jog.stop.behavior = StopBehavior::PROFILE_NORMAL;
        Lc::VelocityContext bounded;
        Lc::PreparedVelocity audit;
        if (!Lc::prepareNativeVelocity(bounded, jog, jogFacts, 5, Lc::VelocityOptions(), 100, 100000) ||
            !Lc::nextVelocity(bounded, 100, audit) || audit.function != 3 || audit.reg != 0x001F ||
            audit.count != 10 || audit.length != 8) return 116;
    }
    ReadContext operation;
    if (!prepareIdentity(operation, target, 3, 100, 1000)) return 1;
    PreparedRead request;
    if (!nextRead(operation, 100, request) || request.length != 8 || request.first != 0 || request.count != 4) return 2;
    const uint8_t response[] = {1, 3, 8, 0x4E, 0xEA, 0x12, 0x34, 0, 1, 0xA5, 0x81, 3, 0xE3};
    ReadEvent event; event.target = target; event.operationId = 3; event.step = 0;
    event.frame = response; event.length = sizeof(response); event.qualified = true;
    event.txAccepted = 8;
    event.earliestUs = 200; event.latestUs = 220;
    if (!advanceRead(operation, event, 230)) return 3;
    IdentityObservation observation;
    if (!getIdentity(operation, observation) || observation.rawModel != 0x4EEA || observation.rawVersion != 0x1234) return 4;
    if (observation.activeSerial.known || observation.modelResolution != ReadResolution::MODEL_MAPPING_UNRESOLVED) return 5;
    if (!readCapabilities().config || !prepareConfig(operation, target, 4, 300, 1000)) return 6;
    if (!nextRead(operation, 300, request) || request.first != 0x10 || request.count != 2) return 7;
    ReadEvent cancelled; cancelled.target = target; cancelled.operationId = 4; cancelled.kind = ReadEventKind::CANCEL;
    if (!advanceRead(operation, cancelled, 310) || operation.outcome != ReadOutcome::CANCELLED) return 8;
    if (!readCapabilities().state || !prepareState(operation, target, 5, 400, 2000)) return 9;
    if (!nextRead(operation, 400, request) || request.first != 6 || request.count != 7) return 10;
    // One 0x0006/7 reply completes the state read; decode its blocks.
    // This proves the installed consumer has the actual public state API.
    uint8_t motion[] = {1, 3, 14, 0, 0, 0, 0x10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    const uint16_t crc = calcCrc16(motion, sizeof(motion) - 2);
    motion[17] = static_cast<uint8_t>(crc); motion[18] = static_cast<uint8_t>(crc >> 8);
    event = ReadEvent(); event.target = target; event.operationId = 5;
    event.frame = motion; event.length = sizeof(motion); event.qualified = true;
    event.earliestUs = 500; event.latestUs = 520; event.txAccepted = 8;
    if (!advanceRead(operation, event, 530)) return 11;
    StateObservation state;
    if (!getStateBlock(operation, 0, state) || !state.released || state.enabled || !state.alarmKnown) return 12;
    if (getStateBlock(operation, STATE_BLOCK_COUNT, state) || state.block != StateBlock::MOTION) return 13;
    if (!getStateBlock(operation, 2, state) || state.block != StateBlock::FEEDBACK) return 13;
    AxisConfig axis; axis.target = target; axis.supportedRelativeBases = 1;
    VelocityRequest velocity; velocity.configurationGeneration = axis.generation;
    velocity.value = Rational(-30);
    PreparedVelocityTarget speed;
    if (!prepareVelocityTarget(velocity, axis, speed) || speed.nativeRpm != -30) return 31;
    PositionRequest position; position.configurationGeneration = axis.generation;
    position.value = Rational(INT64_C(9007199254740993));
    PreparedTarget prepared;
    if (!preparePosition(position, axis, nullptr, prepared) ||
        prepared.effectiveNative != position.value.numerator || !prepared.exactArithmetic) return 14;
    Rational number;
    if (!parseExactNumber("-0.125", number) || number.numerator != -1 || number.denominator != 8) return 15;
    ActionContext action;
    StopPolicy policy; policy.behavior = StopBehavior::CONFIGURED_DECELERATION;
    if (!MotorControlRS::prepareStop(action, target, 6, policy, 1000, 100000)) return 16;
    PreparedAction work;
    if (!nextAction(action, 1000, work) || !work.write || work.reg != 0x27 || work.value != 0x100) return 17;
    ActionEvent evidence; evidence.transport.target = target; evidence.transport.operationId = 6;
    evidence.transport.frame = work.bytes; evidence.transport.length = work.length;
    evidence.transport.txAccepted = work.length; evidence.transport.qualified = true;
    evidence.transport.earliestUs = 1100; evidence.transport.latestUs = 1200;
    evidence.txComplete = true; evidence.responseConfirmed = true;
    if (!advanceAction(action, evidence, 1300) || action.execution != ActionExecution::ACKNOWLEDGED ||
        action.completion != ActionCompletion::NOT_OBSERVED) return 18;
    if (!nextAction(action, 1300, work) || work.kind != ActionWork::WAIT) return 19;
    evidence = ActionEvent(); evidence.transport.target = target; evidence.transport.operationId = 6;
    evidence.transport.step = action.step; evidence.transport.kind = ReadEventKind::CANCEL;
    if (!advanceAction(action, evidence, 1400) || action.outcome != ActionOutcome::CANCELLED ||
        action.execution != ActionExecution::ACKNOWLEDGED) return 20;
    MovePrerequisites prerequisites; prerequisites.target = target;
    prerequisites.subdivision = 1000; prerequisites.configurationGeneration = axis.generation;
    prerequisites.commandUnitsVerified = prerequisites.relativeBasisVerified = true;
    prerequisites.configuredRampVerified = prerequisites.serialInputsPermit = prerequisites.readinessQualified = true;
    prerequisites.wordOrderKnown = prerequisites.startSpeedKnown = true;
    prerequisites.accelerationTime = prerequisites.decelerationTime = 100;
    prerequisites.startSpeed = 10; prerequisites.observedUs = 1900; prerequisites.maximumAgeUs = 1000;
    MoveRequest move; move.position.configurationGeneration = axis.generation;
    move.position.value = Rational(20); move.speedRpm = 60; move.ramp = MoveRamp::VERIFIED_CONFIGURED;
    MoveContext moving;
    if (!MotorControlRS::prepareMoveRelative(moving, axis, nullptr, 7, move, prerequisites, 2000, 100000)) return 21;
    PreparedMove stage;
    if (!nextMove(moving, 2000, stage) || stage.length != 19 || stage.function != 16 || stage.count != 5) return 22;
    evidence = ActionEvent(); evidence.transport.target = target; evidence.transport.operationId = 7;
    evidence.transport.kind = ReadEventKind::CANCEL;
    if (!advanceMove(moving, evidence, 2100) || moving.outcome != ActionOutcome::CANCELLED || moving.uncertain) return 23;
    axis.originKnown = true; axis.originSource = ScaleSource::QUALIFIED;
    axis.units.commandStepsPerMotorTurn = UnitScale(1000, 1, ScaleSource::QUALIFIED);
    AxisReference reference; reference.target = target; reference.configurationGeneration = axis.generation;
    reference.nativeKnown = reference.stationary = reference.idle = true; reference.source = ScaleSource::QUALIFIED;
    reference.nativePosition = 1990; reference.observedUs = 1900; reference.maximumAgeUs = 1000;
    move.position.relative = false; move.position.unit = PositionUnit::DEGREES;
    move.position.frame = CoordinateFrame::MOTOR; move.position.value = Rational(720);
    if (!MotorControlRS::prepareMoveAbsolute(moving, axis, &reference, 8, move, prerequisites, 2000, 100000) ||
        moving.prepared.effectiveNative != 2000 || moving.prepared.displacementNative != 10) return 24;
    reference.nativePosition = 990; move.position.wrapped = true; move.position.value = Rational(0);
    move.position.path = AnglePath::POSITIVE;
    if (!MotorControlRS::prepareMoveAngle(moving, axis, &reference, 9, move, prerequisites, 2000, 100000) ||
        moving.prepared.effectiveNative != 1000) return 25;
    if (!MotorControlRS::prepareSetDevicePosition(action, target, 10, 0, true, 2000, 100000) ||
        !nextAction(action, 2000, work) || work.reg != 0x2D || work.value != 49) return 26;
    reference.idle = true; reference.nowUs = 2000;
    AxisConfig candidate = axis;
    candidate.units.settings.velocity = VelocityUnit(PositionUnit::TURNS, TimeUnit::MINUTE);
    if (!configureAxis(axis, candidate, reference, &reference) || !reference.nativeKnown ||
        reference.configurationGeneration != axis.generation || reference.observedUs != 1900 ||
        reference.maximumAgeUs != 1000) return 27;
    if (!invalidateAxisReference(axis, reference) || axis.originKnown || reference.nativeKnown) return 28;
    DriverContext driver;
    if (!prepareDriverRead(driver, target, 11, axis.generation, 2100, 100000)) return 32;
    PreparedDriver setting;
    if (!nextDriver(driver, 2100, setting) || setting.write || setting.reg != 0x10 || setting.count != 2) return 33;
    evidence = ActionEvent(); evidence.transport.target = target; evidence.transport.operationId = 11;
    evidence.transport.kind = ReadEventKind::CANCEL;
    if (!advanceDriver(driver, evidence, 2200) || driver.outcome != DriverOutcome::CANCELLED) return 34;
    HomeContext home;
    HomeRequest homeRequest; homeRequest.configurationGeneration = axis.generation;
    HomePrerequisites homePrerequisites; homePrerequisites.target = target;
    homePrerequisites.configurationGeneration = axis.generation;
    homePrerequisites.qualifiedMethod = homeRequest.method;
    homePrerequisites.qualifiedSearchSpeed = homeRequest.searchSpeed;
    homePrerequisites.qualifiedReturnSpeed = homeRequest.returnSpeed;
    homePrerequisites.qualifiedRampTime = homeRequest.rampTime;
    homePrerequisites.methodQualified = homePrerequisites.nativeRatesQualified = homePrerequisites.nativeRampQualified = true;
    homePrerequisites.zeroOffsetQualified = homePrerequisites.auxiliaryQualified = homePrerequisites.inputsQualified = true;
    homePrerequisites.readinessQualified = true; homePrerequisites.observedUs = 2300; homePrerequisites.maximumAgeUs = 10000;
    if (!MotorControlRS::prepareHome(home, axis, 12, homeRequest, homePrerequisites, 2400, 100000)) return 35;
    PreparedHome homeWork;
    if (!nextHome(home, 2400, homeWork) || homeWork.length != 21 || homeWork.reg != 0x31) return 36;
    if (!checkHomeQualification(homePrerequisites, 2400) || !revokeHome(home) ||
        !home.qualificationRevoked || nextHome(home, 2400, homeWork)) return 36;
    DriverRequest io; io.group = DriverGroup::IO;
    if (!prepareInputFunction(io, 0, InputFunction::UNDEFINED) || !prepareOutputFunction(io, 1, OutputFunction::UNDEFINED)) return 37;
    if (!prepareDriverRead(driver, target, 13, axis.generation, 2500, 100000, DriverGroup::IO) ||
        !nextDriver(driver, 2500, setting) || setting.reg != 0x40 || setting.count != 5) return 38;
    IoObservation ioObservation;
    if (getIo(driver, ioObservation)) return 39;
    if (!prepareSegmentRead(driver, target, 14, axis.generation, 2600, 100000, SegmentKind::POSITION, 16) ||
        !nextDriver(driver, 2600, setting) || setting.reg != 0xBA || setting.count != 5) return 40;
    SegmentObservation segment;
    if (getSegment(driver, segment)) return 41;
    if (!prepareControlRead(driver, target, 15, axis.generation, 2700, 100000) ||
        !nextDriver(driver, 2700, setting) || setting.reg != 0x100 || setting.count != 4) return 42;
    ControlObservation control;
    if (getControl(driver, control)) return 43;
    if (!prepareTuningRead(driver, target, 16, axis.generation, 2800, 100000, DriverGroup::LA) ||
        !nextDriver(driver, 2800, setting) || setting.reg != 0x112 || setting.count != 4) return 44;
    TuningObservation tuning;
    if (getTuning(driver, tuning)) return 45;
    if (driverWriteDeadline(driver) != 100000) return 47;
    DriverRequest tuningCandidate;
    if (!prepareTuningValue(tuningCandidate, laStageParameter(2, LaStageField::NODE), 65535) ||
        tuningCandidate.group != DriverGroup::LA || tuningCandidate.fields != 32 || tuningCandidate.tuningValues[5] != 65535) return 46;
    CommunicationContext commissioning; PreparedCommunication communicationWork;
    if (nextCommunication(commissioning, 0, communicationWork)) return 48;
    CommunicationRequest communicationRequest; CommunicationPrerequisites communicationPrerequisites;
    communicationRequest.field = CommunicationField::BAUD;
    if (prepareCommunication(commissioning, target, 17, communicationRequest, communicationPrerequisites, 3000, 100000)) return 49;
    return 0;
}
