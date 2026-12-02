// SPDX-License-Identifier: MIT
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Velocity.h>
#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
using namespace MotorControlRS;
namespace LC = Lichuan_LC57BK_RS485;

constexpr uint32_t OPERATION = 67;
constexpr uint64_t START = 100;
constexpr uint64_t DEADLINE = 50000;

// LC-USER p16 and LC-OP p5, including the low-byte-first CRC.
constexpr uint8_t JOG_SETUP[] = {1, 16, 0x24, 9, 0, 3, 6, 0, 50, 0, 100, 0, 100, 0xF1, 0xAF};
constexpr uint8_t JOG_SETUP_ACK[] = {1, 16, 0x24, 9, 0, 3, 0x5A, 0xFA};
constexpr uint8_t JOG_POSITIVE[] = {1, 6, 0x24, 2, 0, 0x38, 0x23, 0x28};
constexpr uint8_t JOG_NEGATIVE[] = {1, 6, 0x24, 2, 0, 0x58, 0x23, 0x00};
constexpr uint8_t JOG_STOP[] = {1, 6, 0x24, 2, 0, 0, 0x22, 0xFA};

struct PlanStep {
    uint8_t function;
    uint16_t reg;
    uint16_t quantity;
};

template<typename Context>
struct Saved {
    std::array<unsigned char, sizeof(Context)> bytes;
    explicit Saved(const Context& context) { std::memcpy(bytes.data(), &context, bytes.size()); }
    void check(const Context& context) const { assert(!std::memcmp(bytes.data(), &context, bytes.size())); }
};

LC::ActionBinding binding() {
    LC::ActionBinding out;
    auto& read = out.read;
    read.target.id = 7; read.target.address = 1; read.target.generation = 3;
    read.configurationGeneration = 4;
    read.activeSerial.known = true; read.activeSerial.baud = 38400;
    read.activeSerial.dataBits = 8; read.activeSerial.stopBits = 1; read.activeSerial.parity = SerialParity::NONE;
    out.coordinateGeneration = 9;
    return out;
}

uint16_t wireWord(const uint8_t* bytes) {
    return static_cast<uint16_t>((uint16_t(bytes[0]) << 8) | bytes[1]);
}

std::vector<uint8_t> seal(std::vector<uint8_t> raw) {
    const uint16_t crc = LC::calcCrc16(raw.data(), raw.size());
    raw.push_back(static_cast<uint8_t>(crc));
    raw.push_back(static_cast<uint8_t>(crc >> 8));
    return raw;
}

std::vector<uint8_t> words(std::initializer_list<uint16_t> values) {
    std::vector<uint8_t> raw = {1, 3, static_cast<uint8_t>(values.size() * 2)};
    for (uint16_t word : values) {
        raw.push_back(static_cast<uint8_t>(word >> 8));
        raw.push_back(static_cast<uint8_t>(word));
    }
    return seal(raw);
}

template<std::size_t N>
std::vector<uint8_t> raw(const uint8_t (&bytes)[N]) {
    return {bytes, bytes + N};
}

LC::VelocityPrerequisites jogFacts(bool statusQualified = false) {
    LC::VelocityPrerequisites facts;
    facts.binding = binding();
    facts.qualification.binding = facts.binding.read;
    facts.qualification.stationaryQualified = true;
    facts.qualification.stationaryObservedUs = START;
    facts.qualification.statusWordQualified = statusQualified;
    facts.inputTriggerInhibited = true;
    facts.maximumSpeedWord = 500;
    facts.minimumRampMs = 50;
    return facts;
}

LC::JogCommand jog(LC::JogDirection direction = LC::JogDirection::POSITIVE) {
    LC::JogCommand command;
    command.direction = direction;
    command.speedWord = 50;
    command.accelerationMs = command.decelerationMs = 100;
    command.durationUs = 10000;
    command.ramp = VelocityRamp::VERIFIED_CONFIGURED;
    command.stop.behavior = StopBehavior::PROFILE_NORMAL;
    return command;
}

LC::VelocityOptions options() {
    LC::VelocityOptions out;
    out.pollIntervalUs = 1000;
    out.stopDispatchWindowUs = 5000;
    out.maxPolls = 10;
    return out;
}

LC::VelocityContext native(const LC::JogCommand& command = jog(), const LC::VelocityPrerequisites& facts = jogFacts()) {
    LC::VelocityContext context;
    assert(LC::prepareNativeVelocity(context, command, facts, OPERATION, options(), START, DEADLINE));
    return context;
}

LC::PreparedVelocity next(const LC::VelocityContext& context, const PlanStep& expected, uint64_t now) {
    LC::PreparedVelocity work;
    assert(LC::nextVelocity(context, now, work));
    assert(work.operationId == OPERATION && work.step == context.step);
    assert(work.length >= 8 && work.bytes[0] == 1 && work.bytes[1] == expected.function);
    assert(work.function == expected.function && work.reg == expected.reg);
    assert(wireWord(work.bytes + 2) == expected.reg && wireWord(work.bytes + 4) == expected.quantity);
    assert(work.deadlineUs <= DEADLINE && work.dispatchDeadlineUs <= work.deadlineUs);
    assert(LC::calcCrc16(work.bytes, work.length) == 0);
    assert(work.urgent == (expected.function == 6 && expected.quantity == 0));
    return work;
}

LC::ActionResponse event(const LC::PreparedVelocity& work, ReadEventKind kind) {
    LC::ActionResponse response;
    response.configurationGeneration = work.binding.read.configurationGeneration;
    response.coordinateGeneration = work.binding.coordinateGeneration;
    auto& wire = response.wire.transport;
    wire.target = work.binding.read.target;
    wire.operationId = work.operationId;
    wire.step = work.step;
    wire.kind = kind;
    return response;
}

LC::ActionResponse reply(const LC::PreparedVelocity& work, const std::vector<uint8_t>& raw,
                         uint64_t now, bool confirmed = true) {
    auto response = event(work, ReadEventKind::FRAME);
    auto& frame = response.wire.transport;
    frame.frame = raw.data();
    frame.length = raw.size();
    frame.txAccepted = work.length;
    frame.qualified = true;
    frame.earliestUs = now + 1;
    frame.latestUs = now + 2;
    response.wire.txComplete = true;
    response.wire.responseConfirmed = confirmed;
    return response;
}

void accept(LC::VelocityContext& context, const LC::PreparedVelocity& work, std::vector<uint8_t> bytes,
            uint64_t& now, bool confirmed = true) {
    const auto original = bytes;
    const auto response = reply(work, bytes, now, confirmed);
    now += 3;
    assert(LC::advanceVelocity(context, response, now));
    assert(bytes == original);
}

void read(LC::VelocityContext& context, uint64_t& now, uint16_t reg, std::initializer_list<uint16_t> values) {
    const auto work = next(context, {3, reg, static_cast<uint16_t>(values.size())}, now);
    assert(work.count == values.size());
    accept(context, work, words(values), now);
}

void preflight(LC::VelocityContext& context, uint64_t& now, bool qualified = false, uint16_t status = 0x8001) {
    read(context, now, 0x001F, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    read(context, now, 0x030B, {0});
    if (qualified) read(context, now, LC::STATUS_WORD, {status});
}

void stage(LC::VelocityContext& context, uint64_t& now, bool matching = true) {
    const auto work = next(context, {16, 0x2409, 3}, now);
    assert(work.length == sizeof(JOG_SETUP) && !std::memcmp(work.bytes, JOG_SETUP, sizeof(JOG_SETUP)));
    accept(context, work, raw(JOG_SETUP_ACK), now);
    read(context, now, 0x2409, {static_cast<uint16_t>(matching ? 50 : 51), 100, 100});
}

void start(LC::VelocityContext& context, uint64_t& now, bool reverse = false, bool confirmed = true) {
    const uint16_t value = reverse ? 0x58 : 0x38;
    const auto work = next(context, {6, 0x2402, value}, now);
    const auto expected = reverse ? raw(JOG_NEGATIVE) : raw(JOG_POSITIVE);
    assert(work.length == expected.size() && !std::memcmp(work.bytes, expected.data(), work.length));
    accept(context, work, expected, now, confirmed);
}

LC::PreparedVelocity stop(const LC::VelocityContext& context, uint64_t now) {
    const auto work = next(context, {6, 0x2402, 0}, now);
    assert(work.length == sizeof(JOG_STOP) && !std::memcmp(work.bytes, JOG_STOP, sizeof(JOG_STOP)));
    return work;
}

void terminal(const LC::VelocityContext& context, uint64_t now) {
    LC::PreparedVelocity out;
    out.length = 5;
    assert(!LC::nextVelocity(context, now, out) && out.length == 5);
}

void nativeJogFrames() {
    for (bool reverse : {false, true}) {
        const auto command = jog(reverse ? LC::JogDirection::NEGATIVE : LC::JogDirection::POSITIVE);
        auto context = native(command, jogFacts(true));
        uint64_t now = START;
        const uint64_t due = context.stopDueUs;
        assert(due == START + command.durationUs && context.deadlineUs == DEADLINE);
        preflight(context, now, true);
        stage(context, now);
        assert(context.setupExecution == ActionExecution::ACKNOWLEDGED && !context.needsStop);
        start(context, now, reverse);
        assert(context.execution == ActionExecution::ACKNOWLEDGED && context.needsStop);
        now = context.eligibleUs;
        const auto poll = next(context, {3, LC::STATUS_WORD, 1}, now);
        assert(poll.dispatchDeadlineUs == due && poll.deadlineUs == DEADLINE);
        accept(context, poll, words({0x8011}), now);
        assert(context.state == ActionState::ACTIVE && context.completion == ActionCompletion::NOT_OBSERVED);
        assert(LC::serviceVelocity(context, due));
        now = due;
        const auto work = stop(context, now);
        assert(work.dispatchDeadlineUs == context.stopDispatchDeadlineUs &&
               work.dispatchDeadlineUs < work.deadlineUs && work.deadlineUs == DEADLINE);
        accept(context, work, raw(JOG_STOP), now);
        assert(context.state == ActionState::SUCCEEDED && context.outcome == ActionOutcome::ACKNOWLEDGED);
        assert(context.stopExecution == ActionExecution::ACKNOWLEDGED);
        assert(!context.needsStop && context.completion == ActionCompletion::NOT_OBSERVED);
        assert(context.observationKnown && context.rawStatus == 0x8011 && context.flags.decoded && context.flags.speedReached);
        terminal(context, now);
    }

    auto context = native();
    uint64_t now = START;
    preflight(context, now);
    stage(context, now, false);
    assert(context.state == ActionState::FAILED && context.setupExecution == ActionExecution::ACKNOWLEDGED);
    assert(context.execution == ActionExecution::NOT_TRANSMITTED && !context.needsStop);
    terminal(context, now);

    for (uint16_t refused : {0, 3, 0x21}) {
        context = native(jog(), jogFacts(true));
        now = START;
        preflight(context, now, true, refused);
        assert(context.state == ActionState::FAILED && !context.needsStop);
        assert(context.setupExecution == ActionExecution::NOT_TRANSMITTED);
        terminal(context, now);
    }
}

void jogGuards() {
    auto context = native();
    const Saved<LC::VelocityContext> original(context);
    auto requested = jog();
    auto facts = jogFacts();
    auto opts = options();
    const auto rejected = [&]() {
        assert(!LC::prepareNativeVelocity(context, requested, facts, OPERATION, opts, START, DEADLINE));
        original.check(context);
    };
    requested.direction = LC::JogDirection::UNSPECIFIED; rejected();
    requested.direction = static_cast<LC::JogDirection>(7); rejected();
    requested = jog(); requested.speedWord = 0; rejected();
    requested = jog(); requested.speedWord = 501; rejected();
    requested = jog(); requested.durationUs = 0; rejected();
    requested = jog(); requested.durationUs = DEADLINE; rejected();
    requested = jog(); requested.ramp = VelocityRamp::ACCELERATION; rejected();
    requested.ramp = VelocityRamp::UNSPECIFIED; rejected();
    requested = jog(); requested.accelerationMs = 49; rejected();
    requested = jog(); requested.decelerationMs = 32768; rejected();
    requested = jog(); requested.stop.deviceQueue = DeviceQueue::DISCARD; rejected();
    requested.stop.deviceQueue = DeviceQueue::PRESERVE; rejected();
    requested = jog(); requested.stop.customDeceleration = true; rejected();
    for (auto policy : {StopBehavior::UNSPECIFIED, StopBehavior::PROFILE_EMERGENCY,
                        StopBehavior::CONFIGURED_DECELERATION, StopBehavior::DIRECT}) {
        requested = jog(); requested.stop.behavior = policy; rejected();
    }
    requested = jog();
    facts.inputTriggerInhibited = false; rejected();
    facts = jogFacts(); facts.qualification.stationaryQualified = false; rejected();
    facts = jogFacts(); ++facts.qualification.binding.configurationGeneration; rejected();
    facts = jogFacts(); facts.maximumSpeedWord = 0; rejected();
    facts = jogFacts(); facts.maximumSpeedWord = 3001; rejected();
    facts = jogFacts(); facts.minimumRampMs = 0; rejected();
    facts = jogFacts(); facts.inputValue = 1; rejected();
    facts = jogFacts(); opts.pollIntervalUs = 0; rejected();
    opts = options(); opts.stopDispatchWindowUs = 0; rejected();
    opts = options(); opts.maxPolls = 0; rejected();
    opts = options(); opts.maxPolls = 9; rejected();
}

void commonVelocityMapping() {
    auto facts = jogFacts(true);
    AxisConfig axis;
    axis.target = facts.binding.read.target;
    axis.generation = facts.binding.coordinateGeneration;
    VelocityRequest requested;
    requested.configurationGeneration = axis.generation;
    requested.value = Rational(-25);
    requested.ramp = VelocityRamp::VERIFIED_CONFIGURED;
    requested.durationUs = jog().durationUs;
    requested.stop = jog().stop;
    LC::VelocityContext context;
    auto command = jog();
    assert(!LC::prepareVelocity(context, command, requested, axis, facts, OPERATION, options(), START, DEADLINE));
    facts.rawWordsPerRpm = UnitScale(2, 1, ScaleSource::ASSUMED);
    assert(!LC::prepareVelocity(context, command, requested, axis, facts, OPERATION, options(), START, DEADLINE));
    facts.rawWordsPerRpm.source = ScaleSource::QUALIFIED;
    assert(LC::prepareVelocity(context, command, requested, axis, facts, OPERATION, options(), START, DEADLINE));
    uint64_t now = START;
    preflight(context, now, true);
    stage(context, now);
    start(context, now, true);
    assert(context.execution == ActionExecution::ACKNOWLEDGED);

    const Saved<LC::VelocityContext> original(context);
    requested.ramp = VelocityRamp::ACCELERATION;
    assert(!LC::prepareVelocity(context, command, requested, axis, facts, OPERATION, options(), START, DEADLINE));
    requested.ramp = VelocityRamp::VERIFIED_CONFIGURED;
    requested.value = Rational(0);
    assert(!LC::prepareVelocity(context, command, requested, axis, facts, OPERATION, options(), START, DEADLINE));
    requested.value = Rational(25);
    facts.rawWordsPerRpm = UnitScale(1, 2, ScaleSource::QUALIFIED);
    assert(!LC::prepareVelocity(context, command, requested, axis, facts, OPERATION, options(), START, DEADLINE));
    facts.rawWordsPerRpm = UnitScale(2, 1, ScaleSource::QUALIFIED);
    ++requested.configurationGeneration;
    assert(!LC::prepareVelocity(context, command, requested, axis, facts, OPERATION, options(), START, DEADLINE));
    original.check(context);

    --requested.configurationGeneration;
    requested.value = Rational(1, 2);
    assert(LC::prepareVelocity(context, command, requested, axis, facts, OPERATION, options(), START, DEADLINE));
    assert(context.command.speedWord == 1 && context.command.direction == LC::JogDirection::POSITIVE);
    requested.value = Rational(-5, 4);
    requested.rounding = Rounding::NEAREST;
    requested.maximumQuantizationErrorRpm = std::nextafter(0.25, 0.0);
    assert(!LC::prepareVelocity(context, command, requested, axis, facts, OPERATION, options(), START, DEADLINE));
    requested.maximumQuantizationErrorRpm = 0.25;
    assert(LC::prepareVelocity(context, command, requested, axis, facts, OPERATION, options(), START, DEADLINE));
    assert(context.command.speedWord == 2 && context.command.direction == LC::JogDirection::NEGATIVE);
    assert(context.roundingErrorRpm == 0.25);
    requested.frame = CoordinateFrame::LOAD;
    requested.value = Rational(2, 3);
    requested.rounding = Rounding::EXACT;
    assert(!LC::prepareVelocity(context, command, requested, axis, facts, OPERATION, options(), START, DEADLINE));
    axis.units.motorTurnsPerLoadTurn = UnitScale(3, 2, ScaleSource::QUALIFIED);
    assert(LC::prepareVelocity(context, command, requested, axis, facts, OPERATION, options(), START, DEADLINE));
    assert(context.command.speedWord == 2 && context.command.direction == LC::JogDirection::POSITIVE);
    requested.frame = CoordinateFrame::NATIVE;
    requested.value = Rational(250);
    assert(LC::prepareVelocity(context, command, requested, axis, facts, OPERATION, options(), START, DEADLINE));
    assert(context.command.speedWord == facts.maximumSpeedWord);
    requested.value = Rational(1001, 4);
    requested.rounding = Rounding::TOWARD_ZERO;
    assert(!LC::prepareVelocity(context, command, requested, axis, facts, OPERATION, options(), START, DEADLINE));
}

void jogUncertainty() {
    for (std::size_t accepted : {0, 3, 15}) {
        auto context = native();
        uint64_t now = START;
        preflight(context, now);
        const auto work = next(context, {16, 0x2409, 3}, now);
        auto failure = event(work, ReadEventKind::TRANSPORT_FAILURE);
        failure.wire.transport.txAccepted = accepted;
        failure.wire.txComplete = accepted == work.length;
        assert(LC::advanceVelocity(context, failure, now + 3));
        assert(context.setupExecution == (accepted ? ActionExecution::UNKNOWN : ActionExecution::NOT_TRANSMITTED));
        assert(context.execution == ActionExecution::NOT_TRANSMITTED && !context.needsStop);
        assert(context.state == ActionState::FAILED);
        terminal(context, now + 3);
    }

    for (bool lostPoll : {false, true}) {
        auto context = native(jog(), jogFacts(lostPoll));
        uint64_t now = START;
        preflight(context, now, lostPoll);
        stage(context, now);
        uint64_t checkedPoll = 0;
        if (lostPoll) {
            start(context, now);
            now = context.eligibleUs;
            read(context, now, LC::STATUS_WORD, {0x8011});
            checkedPoll = context.lastObservation.latestUs;
            assert(checkedPoll && context.flags.decoded && context.flags.speedReached);
            now = context.eligibleUs;
        }
        const PlanStep expected = lostPoll ? PlanStep{3, LC::STATUS_WORD, 1} : PlanStep{6, 0x2402, 0x38};
        const auto work = next(context, expected, now);
        auto failure = event(work, ReadEventKind::TRANSPORT_FAILURE);
        failure.wire.transport.txAccepted = work.length;
        failure.wire.txComplete = true;
        const auto lost = raw(JOG_POSITIVE);
        if (lostPoll) {
            failure.wire.transport.frame = lost.data();
            failure.wire.transport.length = 3;
        }
        now += 3;
        assert(LC::advanceVelocity(context, failure, now));
        assert(context.state == ActionState::ACTIVE && context.outcome == ActionOutcome::TRANSPORT_ERROR);
        assert(context.execution == (lostPoll ? ActionExecution::ACKNOWLEDGED : ActionExecution::UNKNOWN));
        assert(context.needsStop && context.completion == ActionCompletion::NOT_OBSERVED);
        if (lostPoll) assert(context.lastEvidence.length == 3 && !std::memcmp(context.lastEvidence.raw, lost.data(), 3));
        const auto cleanup = stop(context, now);
        accept(context, cleanup, raw(JOG_STOP), now);
        assert(context.state == ActionState::FAILED && context.outcome == ActionOutcome::TRANSPORT_ERROR);
        assert(context.stopExecution == ActionExecution::ACKNOWLEDGED);
        assert(!context.needsStop && context.completion == ActionCompletion::NOT_OBSERVED);
        if (lostPoll) {
            assert(context.rawStatus == 0x8011 && context.lastObservation.latestUs == checkedPoll);
            assert(context.lastEvidence.event == ReadEventKind::TRANSPORT_FAILURE);
            assert(context.lastEvidence.length == 3 && !std::memcmp(context.lastEvidence.raw, lost.data(), 3));
        }
        terminal(context, now);
    }

    for (bool confirmed : {false, true}) {
        auto context = native();
        uint64_t now = START;
        preflight(context, now);
        stage(context, now);
        const auto work = next(context, {6, 0x2402, 0x38}, now);
        const auto bytes = raw(JOG_POSITIVE);
        auto response = reply(work, bytes, now, confirmed);
        const Saved<LC::VelocityContext> original(context);
        for (unsigned i = 0; i < 4; ++i) {
            auto foreign = response;
            if (i == 0) ++foreign.configurationGeneration;
            if (i == 1) ++foreign.coordinateGeneration;
            if (i == 2) ++foreign.wire.transport.target.generation;
            if (i == 3) ++foreign.wire.transport.step;
            assert(!LC::advanceVelocity(context, foreign, now + 3));
            original.check(context);
        }
        response.cancelContinuation = confirmed;
        now += 3;
        assert(LC::advanceVelocity(context, response, now));
        assert(context.execution == (confirmed ? ActionExecution::ACKNOWLEDGED : ActionExecution::UNKNOWN));
        assert(context.needsStop && context.completion == ActionCompletion::NOT_OBSERVED);
        if (confirmed) {
            assert(context.state == ActionState::FAILED && context.outcome == ActionOutcome::CANCELLED);
            terminal(context, now); // Local cancellation never sends stop.
        } else {
            assert(context.state == ActionState::ACTIVE && context.outcome == ActionOutcome::UNCONFIRMED_RESPONSE);
            stop(context, now);
        }
    }
}

void jogDeadlinesAndRebind() {
    auto context = native();
    uint64_t now = START;
    preflight(context, now);
    stage(context, now);
    const auto trigger = next(context, {6, 0x2402, 0x38}, now);
    assert(trigger.dispatchDeadlineUs == context.stopDueUs && trigger.deadlineUs == context.stopDueUs);
    auto missing = event(trigger, ReadEventKind::TRANSPORT_FAILURE);
    missing.wire.transport.txAccepted = trigger.length;
    missing.wire.txComplete = true;
    now += 3;
    assert(LC::advanceVelocity(context, missing, now));
    const auto originalStop = stop(context, now);
    auto rebound = binding();
    ++rebound.read.target.generation;
    ++now;
    const auto initial = context;
    auto wrong = rebound;
    ++wrong.read.target.address;
    assert(!LC::rebindVelocityStop(context, wrong, now));
    assert(!LC::rebindVelocityStop(context, rebound, originalStop.dispatchDeadlineUs));
    assert(LC::rebindVelocityStop(context, rebound, now));
    const auto reissued = stop(context, now);
    assert(reissued.binding.read.target.generation == rebound.read.target.generation);
    assert(reissued.deadlineUs == originalStop.deadlineUs && reissued.dispatchDeadlineUs == originalStop.dispatchDeadlineUs);
    assert(context.stopDueUs == initial.stopDueUs && context.outcome == initial.outcome);
    const auto stopped = raw(JOG_STOP);
    const Saved<LC::VelocityContext> before(context);
    auto later = rebound;
    ++later.read.target.generation;
    assert(!LC::rebindVelocityStop(context, later, now));
    before.check(context);
    assert(!LC::advanceVelocity(context, reply(originalStop, stopped, now), now + 3));
    before.check(context);

    for (std::size_t accepted : {1, 3, 8}) {
        auto lost = context;
        auto failure = event(reissued, ReadEventKind::TRANSPORT_FAILURE);
        failure.wire.transport.txAccepted = accepted;
        failure.wire.txComplete = accepted == reissued.length;
        assert(LC::advanceVelocity(lost, failure, now + 3));
        assert(lost.state == ActionState::FAILED && lost.stopExecution == ActionExecution::UNKNOWN);
        assert(lost.needsStop && lost.completion == ActionCompletion::NOT_OBSERVED);
        terminal(lost, now + 3);
        assert(!LC::rebindVelocityStop(lost, later, now + 4));
    }
    accept(context, reissued, stopped, now);
    assert(context.state == ActionState::FAILED && context.outcome == initial.outcome);
    assert(context.stopExecution == ActionExecution::ACKNOWLEDGED);

    context = native();
    now = START;
    preflight(context, now);
    stage(context, now);
    assert(LC::serviceVelocity(context, context.stopDueUs));
    assert(context.state == ActionState::FAILED && !context.needsStop);
    assert(context.execution == ActionExecution::NOT_TRANSMITTED);
    terminal(context, context.stopDueUs);

    for (bool pastDispatch : {false, true}) {
        context = native();
        now = START;
        preflight(context, now);
        stage(context, now);
        start(context, now);
        const auto late = context.stopDueUs + (pastDispatch ? options().stopDispatchWindowUs + 1 :
                                                              options().pollIntervalUs + 1);
        assert(LC::serviceVelocity(context, late));
        assert(context.serviceMissed);
        if (pastDispatch) {
            assert(context.state == ActionState::FAILED && context.needsStop);
            assert(context.stopExecution == ActionExecution::NOT_TRANSMITTED);
            terminal(context, late);
        } else {
            auto delivered = late;
            const auto stillDue = stop(context, delivered);
            accept(context, stillDue, stopped, delivered);
            assert(context.state == ActionState::FAILED &&
                   context.status.detail == static_cast<int32_t>(VelocityError::SERVICE_MISSED));
        }
    }

    // An on-time poll can settle after its dispatch deadline without renewing the duration.
    context = native();
    now = START;
    preflight(context, now);
    stage(context, now);
    start(context, now);
    now = context.eligibleUs;
    const auto poll = next(context, {3, LC::STATUS_WORD, 1}, now);
    const auto reported = words({0x803F});
    auto late = reply(poll, reported, now);
    late.wire.transport.latestUs = context.stopDueUs + 20;
    assert(LC::advanceVelocity(context, late, context.stopDueUs + 30));
    assert(context.state == ActionState::ACTIVE && context.needsStop);
    assert(context.rawStatus == 0x803F && context.observationKnown && !context.flags.decoded);
    stop(context, context.stopDueUs + 30);
}

void pausedJog() {
    auto context = native();
    const auto initialBinding = binding();
    uint64_t now = START;
    LC::ActionContext action;
    StopPolicy policy;
    policy.behavior = StopBehavior::PROFILE_NORMAL;
    assert(!LC::prepareJogStop(action, initialBinding, 100, policy, LC::ownedJog(context), now, DEADLINE));
    preflight(context, now);
    stage(context, now);
    start(context, now);
    assert(LC::prepareJogStop(action, initialBinding, 100, policy, LC::ownedJog(context), now, DEADLINE));
    LC::PreparedAction work;
    assert(LC::nextAction(action, now, work) && work.value == 0 && work.reg == 0x2402);

    assert(LC::preparePause(action, initialBinding, 101, now, DEADLINE));
    assert(action.nativeAction == LC::NativeActionKind::PAUSE);
    assert(LC::nextAction(action, now, work) && work.value == 0x80 && work.reg == 0x2402);
    LC::ActionResponse response;
    response.configurationGeneration = initialBinding.read.configurationGeneration;
    response.coordinateGeneration = initialBinding.coordinateGeneration;
    auto& transport = response.wire.transport;
    transport.target = initialBinding.read.target;
    transport.operationId = work.operationId;
    transport.step = work.step;
    transport.frame = work.bytes;
    transport.length = transport.txAccepted = work.length;
    transport.qualified = response.wire.responseConfirmed = response.wire.txComplete = true;
    transport.earliestUs = now + 1; transport.latestUs = now + 2;
    assert(LC::advanceAction(action, response, now + 3));
    assert(action.execution == ActionExecution::ACKNOWLEDGED && action.completion == ActionCompletion::NOT_OBSERVED);
    assert(!LC::nextAction(action, now + 3, work)); // No implicit resume.
    assert(context.state == ActionState::ACTIVE && context.needsStop);
    assert(LC::serviceVelocity(context, context.stopDueUs));
    now = context.stopDueUs;
    const auto timedStop = stop(context, now);
    accept(context, timedStop, raw(JOG_STOP), now);
    assert(!LC::prepareJogStop(action, initialBinding, 102, policy, LC::ownedJog(context), now, DEADLINE));
}
} // namespace

int main() {
    nativeJogFrames();
    commonVelocityMapping();
    jogGuards();
    jogUncertainty();
    jogDeadlinesAndRebind();
    pausedJog();
}
