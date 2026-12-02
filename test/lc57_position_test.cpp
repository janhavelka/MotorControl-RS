// SPDX-License-Identifier: MIT
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Position.h>
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <vector>

namespace {
using namespace MotorControlRS;
namespace LC = Lichuan_LC57BK_RS485;

constexpr uint64_t START = 100;
constexpr uint64_t DEADLINE = 100000;
constexpr uint32_t OPERATION = 67;

struct PlanStep {
    uint8_t function;
    uint16_t reg;
    uint16_t quantity;
};

std::vector<uint8_t> seal(std::vector<uint8_t> bytes) {
    const uint16_t crc = LC::calcCrc16(bytes.data(), bytes.size());
    bytes.push_back(static_cast<uint8_t>(crc));
    bytes.push_back(static_cast<uint8_t>(crc >> 8));
    return bytes;
}

uint16_t wireWord(const uint8_t* bytes) {
    return static_cast<uint16_t>((uint16_t(bytes[0]) << 8) | bytes[1]);
}

std::vector<uint8_t> wireWords(std::initializer_list<uint16_t> words) {
    std::vector<uint8_t> raw = {1, 3, static_cast<uint8_t>(2 * words.size())};
    for (const uint16_t word : words) {
        raw.push_back(static_cast<uint8_t>(word >> 8));
        raw.push_back(static_cast<uint8_t>(word));
    }
    return seal(raw);
}

LC::MovePrerequisites facts() {
    LC::MovePrerequisites result;
    auto& binding = result.binding.read;
    binding.target.id = 7;
    binding.target.address = 1;
    binding.target.generation = 3;
    binding.configurationGeneration = 4;
    binding.activeSerial.known = true;
    binding.activeSerial.baud = 38400;
    binding.activeSerial.dataBits = 8;
    binding.activeSerial.stopBits = 1;
    binding.activeSerial.parity = SerialParity::NONE;
    result.binding.coordinateGeneration = 9;
    result.qualification.binding = binding;
    result.qualification.stationaryQualified = true;
    result.qualification.stationaryObservedUs = START;
    result.inputTriggerInhibited = true;
    result.limits.maximumRpm = 600;
    result.limits.minimumRampMs = 100;
    return result;
}

LC::PositionCommand position(uint8_t slot = 7, uint32_t bits = 0x12345678) {
    LC::PositionCommand result;
    result.segment.segment = slot;
    result.segment.mode = 0x0580;  // Relative intent and a retained, inactive successor.
    result.segment.targetBits = bits;
    result.segment.speedRpm = 321;
    result.segment.accelerationMs = 3210;
    result.segment.decelerationMs = 4321;
    result.ramp = MoveRamp::VERIFIED_CONFIGURED;
    return result;
}

LC::MoveContext native(const LC::PositionCommand& request, const LC::MovePrerequisites& witness,
                       ActionOptions options = ActionOptions()) {
    LC::MoveContext context;
    assert(LC::prepareNativeMove(context, request, witness, OPERATION, options, START, DEADLINE));
    return context;
}

LC::PreparedMove next(const LC::MoveContext& context, const PlanStep& expected, uint64_t now) {
    LC::PreparedMove work;
    assert(LC::nextMove(context, now, work));
    assert(work.operationId == OPERATION && work.step == context.step);
    assert(work.length >= 8 && work.bytes[0] == 1 && work.bytes[1] == expected.function);
    assert(work.function == expected.function && work.reg == expected.reg);
    assert(wireWord(work.bytes + 2) == expected.reg && wireWord(work.bytes + 4) == expected.quantity);
    assert(work.deadlineUs <= DEADLINE && work.dispatchDeadlineUs <= work.deadlineUs);
    assert(LC::calcCrc16(work.bytes, work.length) == 0);
    return work;
}

LC::ActionResponse event(const LC::PreparedMove& work, ReadEventKind kind) {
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

LC::ActionResponse reply(const LC::PreparedMove& work, const std::vector<uint8_t>& raw,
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

std::vector<uint8_t> echo(const LC::PreparedMove& work) {
    assert(work.function == 6 || work.function == 16);
    return seal({work.bytes, work.bytes + 6});
}

void accept(LC::MoveContext& context, const LC::PreparedMove& work, std::vector<uint8_t> bytes,
            uint64_t& now, bool confirmed = true) {
    const auto original = bytes;
    const auto response = reply(work, bytes, now, confirmed);
    now += 3;
    assert(LC::advanceMove(context, response, now));
    assert(bytes == original);
}

void terminal(const LC::MoveContext& context, uint64_t now) {
    LC::PreparedMove out;
    out.length = 5;
    assert(!LC::nextMove(context, now, out) && out.length == 5);
}

void read(LC::MoveContext& context, uint64_t& now, uint16_t reg,
          std::initializer_list<uint16_t> words) {
    const auto work = next(context, {3, reg, static_cast<uint16_t>(words.size())}, now);
    assert(work.count == words.size());
    accept(context, work, wireWords(words), now);
}

void preflight(LC::MoveContext& context, uint64_t& now, bool statusQualified = false,
               uint16_t status = 0x8005) {
    read(context, now, 0x0010, {1000});
    read(context, now, 0x001F, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    read(context, now, 0x030B, {0});
    if (statusQualified) read(context, now, LC::STATUS_WORD, {status});
}

uint16_t segmentRegister(const LC::PositionCommand& command) {
    return static_cast<uint16_t>(0x2600 + 8 * command.segment.segment);
}

LC::PreparedMove staging(const LC::MoveContext& context, uint64_t now, const LC::PositionCommand& command) {
    const auto work = next(context, {16, segmentRegister(command), 6}, now);
    const auto& segment = command.segment;
    assert(work.length == 21 && work.count == 6 && work.bytes[6] == 12);
    assert(wireWord(work.bytes + 7) == segment.mode);
    assert(wireWord(work.bytes + 9) == static_cast<uint16_t>(segment.targetBits));
    assert(wireWord(work.bytes + 11) == segment.targetBits >> 16);
    assert(wireWord(work.bytes + 13) == segment.speedRpm);
    assert(wireWord(work.bytes + 15) == segment.accelerationMs);
    assert(wireWord(work.bytes + 17) == segment.decelerationMs);
    return work;
}

void stageReadback(LC::MoveContext& context, uint64_t& now, const LC::PositionCommand& command,
                   bool matching = true) {
    const auto& segment = command.segment;
    read(context, now, segmentRegister(command), {segment.mode,
         static_cast<uint16_t>(segment.targetBits), static_cast<uint16_t>(segment.targetBits >> 16),
         static_cast<uint16_t>(segment.speedRpm + (matching ? 0 : 1)),
         segment.accelerationMs, segment.decelerationMs, 0xBAFE});
}

void write(LC::MoveContext& context, uint64_t& now, const PlanStep& expected, bool confirmed = true) {
    const auto work = next(context, expected, now);
    accept(context, work, echo(work), now, confirmed);
}

PlanStep trigger(const LC::PositionCommand& command) {
    return {6, 0x2402, static_cast<uint16_t>(0x10 + command.segment.segment)};
}

void setup(LC::MoveContext& context, uint64_t& now, const LC::PositionCommand& command) {
    const auto work = staging(context, now, command);
    accept(context, work, echo(work), now);
    stageReadback(context, now, command);
    write(context, now, {6, 0x2402, 0});
}

void nativePlan() {
    for (uint8_t slot = 0; slot < LC::SEGMENT_COUNT; ++slot) {
        const auto command = position(slot, slot == 7 ? 0x7FFFFFFF : 0x12345678);
        auto context = native(command, facts());
        uint64_t now = START;
        preflight(context, now);
        setup(context, now, command);
        write(context, now, trigger(command));
        assert(context.state == ActionState::SUCCEEDED && context.outcome == ActionOutcome::ACKNOWLEDGED);
        assert(context.setupExecution == ActionExecution::ACKNOWLEDGED);
        assert(context.clearExecution == ActionExecution::ACKNOWLEDGED);
        assert(context.execution == ActionExecution::ACKNOWLEDGED);
        assert(context.completion == LC::PositionCompletion::UNOBSERVED);
        assert(context.stageVerified && context.delayKnown && context.rawDelay == 0xBAFE);
        assert(!context.admissionStatusKnown && !context.latestStatus.flags.decoded);
        assert(context.stagingEvidence.evidence.length == 8 && context.triggerEvidence.evidence.length == 8);
        terminal(context, now);
    }

    const auto command = position();
    auto context = native(command, facts());
    uint64_t now = START;
    preflight(context, now);
    const auto work = staging(context, now, command);
    accept(context, work, echo(work), now);
    stageReadback(context, now, command, false);
    assert(context.state == ActionState::FAILED && context.setupExecution == ActionExecution::ACKNOWLEDGED);
    assert(context.execution == ActionExecution::NOT_TRANSMITTED);
    terminal(context, now);
}

void preparationGuards() {
    const auto command = position();
    auto context = native(command, facts());
    std::array<unsigned char, sizeof(context)> original;
    std::memcpy(original.data(), &context, original.size());
    ActionOptions options;
    const auto check = [&](const LC::PositionCommand& candidate, const LC::MovePrerequisites& witness) {
        assert(!LC::prepareNativeMove(context, candidate, witness, OPERATION + 1, options, START, DEADLINE));
        assert(!std::memcmp(original.data(), &context, original.size()));
    };
    auto candidate = command;
    candidate.segment.segment = LC::SEGMENT_COUNT; check(candidate, facts());
    candidate = command; candidate.segment.mode |= 0x8000; check(candidate, facts());
    candidate = command; candidate.segment.mode |= 0x0001; check(candidate, facts());
    candidate = command; candidate.interruption = LC::PositionInterruption::INTERRUPT_CURRENT; check(candidate, facts());
    candidate = command; candidate.segment.targetBits = 0x80000000; check(candidate, facts());
    candidate = command; candidate.segment.targetBits = 0; check(candidate, facts());
    candidate = command; candidate.segment.speedRpm = 0; check(candidate, facts());
    candidate = command; candidate.segment.speedRpm = 601; check(candidate, facts());
    candidate = command; candidate.segment.accelerationMs = 99; check(candidate, facts());
    candidate = command; candidate.segment.decelerationMs = 32768; check(candidate, facts());
    candidate = command; candidate.ramp = MoveRamp::UNSPECIFIED; check(candidate, facts());
    for (auto policy : {MoveSetup::VERIFY_AND_UPDATE, MoveSetup::USE_STORED}) {
        candidate = command; candidate.setup = policy; check(candidate, facts());
    }
    candidate = command;
    candidate.completion = LC::MoveCompletion::NATIVE_COMPLETE; check(candidate, facts());
    candidate.completion = LC::MoveCompletion::TARGET_ARRIVAL; check(candidate, facts());

    auto witness = facts(); witness.qualification.stationaryQualified = false; check(command, witness);
    witness = facts(); witness.inputTriggerInhibited = false; check(command, witness);
    witness = facts(); ++witness.binding.read.configurationGeneration; check(command, witness);
    witness = facts(); ++witness.qualification.binding.target.generation; check(command, witness);
    witness = facts(); witness.qualification.binding.activeSerial.baud = 19200; check(command, witness);
    witness = facts(); witness.limits.maximumRpm = 0; check(command, witness);
    witness = facts(); witness.limits.minimumRampMs = 0; check(command, witness);
    options.runningPollIntervalUs = options.pollIntervalUs; check(command, facts());
    options = ActionOptions(); options.maxPolls = 0; check(command, facts());
}

void inputAndMalformedPreflight() {
    const auto command = position();
    for (unsigned scenario = 0; scenario < 3; ++scenario) {
        auto witness = facts();
        if (scenario) { witness.inputMask = 1; witness.inputValue = 1; }
        auto context = native(command, witness);
        uint64_t now = START;
        read(context, now, 0x0010, {1000});
        read(context, now, 0x001F, {0, 0, 1, 32, 0, 0, 0, 0, 0, 0});
        if (context.state == ActionState::ACTIVE) {
            read(context, now, 0x030B, {static_cast<uint16_t>(scenario == 2 ? 0x8001 : 0x8000)});
        }
        assert(context.rawInputPolarity == 0 && context.rawAssignments[0] == 32);
        if (scenario == 2) {
            assert(context.rawInputs == 0x8001);
            staging(context, now, command);
        } else {
            assert(context.state == ActionState::FAILED && context.setupExecution == ActionExecution::NOT_TRANSMITTED);
            terminal(context, now);
        }
    }

    auto context = native(command, facts());
    uint64_t now = START;
    const auto work = next(context, {3, 0x0010, 1}, now);
    accept(context, work, seal({1, 3, 1, 0xCC}), now); // Checked CRC but malformed FC03 payload.
    assert(context.state == ActionState::FAILED && !context.rawSubdivision);
    assert(context.setupExecution == ActionExecution::NOT_TRANSMITTED);
    terminal(context, now);
}

void uncertaintyAndCancellation() {
    const auto command = position();
    const PlanStep writes[] = {{16, segmentRegister(command), 6}, {6, 0x2402, 0}, trigger(command)};
    for (unsigned index = 0; index < 3; ++index) {
        for (auto eventKind : {ReadEventKind::DEADLINE, ReadEventKind::TRANSPORT_FAILURE}) {
            for (std::size_t accepted : {0, 3, 8}) {
                auto context = native(command, facts());
                uint64_t now = START;
                preflight(context, now);
                if (index >= 1) {
                    const auto work = staging(context, now, command);
                    accept(context, work, echo(work), now);
                    stageReadback(context, now, command);
                }
                if (index >= 2) write(context, now, writes[1]);
                const auto work = next(context, writes[index], now);
                auto response = event(work, eventKind);
                response.wire.transport.txAccepted = accepted == 8 ? work.length : accepted;
                response.wire.txComplete = accepted == 8;
                now = eventKind == ReadEventKind::DEADLINE ? work.deadlineUs : now + 3;
                assert(LC::advanceMove(context, response, now));
                const auto failed = accepted ? ActionExecution::UNKNOWN : ActionExecution::NOT_TRANSMITTED;
                assert(context.setupExecution == (index == 0 ? failed : ActionExecution::ACKNOWLEDGED));
                assert(context.clearExecution == (index == 0 ? ActionExecution::NOT_TRANSMITTED :
                       index == 1 ? failed : ActionExecution::ACKNOWLEDGED));
                assert(context.execution == (index == 2 ? failed : ActionExecution::NOT_TRANSMITTED));
                assert(context.state == ActionState::FAILED && context.completion == LC::PositionCompletion::UNOBSERVED);
                terminal(context, now);
            }
        }
    }

    for (bool confirmed : {false, true}) {
        auto context = native(command, facts());
        uint64_t now = START;
        preflight(context, now);
        setup(context, now, command);
        const auto work = next(context, trigger(command), now);
        const auto raw = echo(work);
        auto received = reply(work, raw, now, confirmed);
        std::array<unsigned char, sizeof(context)> original;
        std::memcpy(original.data(), &context, original.size());
        for (unsigned field = 0; field < 5; ++field) {
            auto foreign = received;
            if (field == 0) ++foreign.configurationGeneration;
            if (field == 1) ++foreign.coordinateGeneration;
            if (field == 2) ++foreign.wire.transport.target.generation;
            if (field == 3) ++foreign.wire.transport.operationId;
            if (field == 4) --foreign.wire.transport.step;
            assert(!LC::advanceMove(context, foreign, now + 3));
            assert(!std::memcmp(original.data(), &context, original.size()));
        }
        received.cancelContinuation = confirmed;
        assert(LC::advanceMove(context, received, now + 3));
        assert(context.execution == (confirmed ? ActionExecution::ACKNOWLEDGED : ActionExecution::UNKNOWN));
        assert(context.outcome == (confirmed ? ActionOutcome::CANCELLED : ActionOutcome::UNCONFIRMED_RESPONSE));
        assert(context.state == ActionState::FAILED && context.completion == LC::PositionCompletion::UNOBSERVED);
        terminal(context, now + 3);
    }

    for (uint8_t code : {4, 5, 255}) {
        auto context = native(command, facts());
        uint64_t now = START;
        preflight(context, now);
        setup(context, now, command);
        const auto work = next(context, trigger(command), now);
        accept(context, work, seal({1, 0x86, code}), now);
        assert(context.status.code == Err::EXCEPTION && context.status.detail == code);
        assert(context.execution == (code == 4 ? ActionExecution::REJECTED : ActionExecution::UNKNOWN));
        assert(context.state == ActionState::FAILED && context.completion == LC::PositionCompletion::UNOBSERVED);
        terminal(context, now);
    }

    for (bool onTime : {false, true}) {
        auto context = native(command, facts());
        uint64_t now = START;
        preflight(context, now);
        setup(context, now, command);
        const auto work = next(context, trigger(command), now);
        const auto raw = echo(work);
        auto received = reply(work, raw, now);
        if (!onTime) received.wire.transport.latestUs = DEADLINE + 1;
        assert(LC::advanceMove(context, received, DEADLINE + 2));
        assert(context.outcome == (onTime ? ActionOutcome::ACKNOWLEDGED : ActionOutcome::DEADLINE));
        assert(context.execution == (onTime ? ActionExecution::ACKNOWLEDGED : ActionExecution::UNKNOWN));
        assert(context.completion == LC::PositionCompletion::UNOBSERVED);
        terminal(context, DEADLINE + 2);
    }
}

void qualifiedCompletion() {
    auto witness = facts();
    witness.qualification.statusWordQualified = true;
    auto command = position();
    command.completion = LC::MoveCompletion::NATIVE_COMPLETE;
    ActionOptions options;
    options.maxPolls = 3;
    for (bool sawLow : {false, true}) {
        auto context = native(command, witness, options);
        uint64_t now = START;
        preflight(context, now, true);
        setup(context, now, command);
        write(context, now, trigger(command));
        for (unsigned i = 0; i < options.maxPolls; ++i) {
            LC::PreparedMove unavailable;
            assert(context.eligibleUs > now);
            assert(!LC::nextMove(context, context.eligibleUs - 1, unavailable));
            now = context.eligibleUs;
            if (i == 0) {
                const auto work = next(context, {3, LC::STATUS_WORD, 1}, now);
                const auto raw = wireWords({1});
                auto stale = reply(work, raw, now);
                stale.wire.transport.earliestUs = now - 1;
                stale.wire.transport.latestUs = now - 1;
                assert(!LC::advanceMove(context, stale, now + 3));
                assert(!context.positionLowObserved && context.polls == 0);
            }
            read(context, now, LC::STATUS_WORD, {static_cast<uint16_t>(sawLow && i == 1 ? 0x8001 : 0x8005)});
            if (i + 1 < options.maxPolls) {
                assert(context.state == ActionState::ACTIVE);
                assert(context.completion == LC::PositionCompletion::UNOBSERVED);
            }
        }
        assert(context.execution == ActionExecution::ACKNOWLEDGED);
        assert(context.state == (sawLow ? ActionState::SUCCEEDED : ActionState::FAILED));
        assert(context.outcome == (sawLow ? ActionOutcome::OBSERVED : ActionOutcome::OBSERVATION_LIMIT));
        assert(context.completion == (sawLow ? LC::PositionCompletion::NATIVE_COMPLETE : LC::PositionCompletion::UNOBSERVED));
        terminal(context, now);
    }

    for (uint16_t refused : {0x0000, 0x0007, 0x0025}) {
        auto context = native(command, witness, options);
        uint64_t now = START;
        preflight(context, now, true, refused);
        assert(context.state == ActionState::FAILED && context.setupExecution == ActionExecution::NOT_TRANSMITTED);
        terminal(context, now);
    }
}

LC::MovePrerequisites commonFacts() {
    auto witness = facts();
    witness.qualification.statusWordQualified = true;
    witness.qualification.variant = LC::Variant::OPEN_LOOP_R;
    witness.nativeScaleQualified = witness.commandedPositionQualified = true;
    witness.expectedSubdivision = 1000;
    witness.relativeBasisVerified = true;
    witness.relativeBasis = RelativeBasis::COMMANDED;
    return witness;
}

AxisConfig commonAxis() {
    AxisConfig axis;
    auto witness = commonFacts();
    axis.target = witness.binding.read.target;
    axis.generation = witness.binding.coordinateGeneration;
    axis.units.commandStepsPerMotorTurn = UnitScale(1000, 1, ScaleSource::QUALIFIED);
    axis.supportedRelativeBases = 1u << static_cast<unsigned>(RelativeBasis::COMMANDED);
    return axis;
}

MoveRequest commonRequest(const AxisConfig& axis) {
    MoveRequest request;
    request.ramp = MoveRamp::VERIFIED_CONFIGURED;
    request.speedRpm = 289;
    request.position.configurationGeneration = axis.generation;
    request.position.basis = RelativeBasis::COMMANDED;
    request.position.frame = CoordinateFrame::MOTOR;
    request.position.unit = PositionUnit::TURNS;
    return request;
}

Status common(LC::MoveContext& context, const LC::PositionCommand& command, const MoveRequest& request,
              const AxisConfig& axis, const LC::MovePrerequisites& witness, const AxisReference* reference = nullptr) {
    return LC::prepareMove(context, command, request, axis, reference, witness, OPERATION, ActionOptions(), START, DEADLINE);
}

void exactTargets() {
    LC::MoveContext context;
    auto command = position();
    command.completion = LC::MoveCompletion::NATIVE_COMPLETE;
    auto axis = commonAxis();
    auto request = commonRequest(axis);
    auto witness = commonFacts();
    request.position.value = Rational(1, 3);
    assert(!common(context, command, request, axis, witness));
    request.position.rounding = Rounding::TOWARD_ZERO;
    request.position.maximumQuantizationError = 0.3;
    assert(!common(context, command, request, axis, witness));
    request.position.maximumQuantizationError = 0.34;
    assert(common(context, command, request, axis, witness));
    assert(context.command.segment.targetBits == 333 && context.prepared.exactArithmetic);
    assert(context.prepared.effectiveNative == 333 && !context.prepared.endpointKnown);
    assert(!context.checkBasePosition && !axis.originKnown);
    assert(context.command.segment.mode == 0x0580 && context.command.segment.speedRpm == 289);

    witness.relativeBasisVerified = false;
    auto refusal = common(context, command, request, axis, witness);
    assert(!refusal && refusal.detail == static_cast<int32_t>(MoveError::UNRESOLVED_BASIS));
    witness = commonFacts();
    witness.relativeBasis = RelativeBasis::ACTUAL;
    refusal = common(context, command, request, axis, witness);
    assert(!refusal && refusal.detail == static_cast<int32_t>(MoveError::UNRESOLVED_BASIS));
    witness = commonFacts();
    witness.nativeScaleQualified = false;
    assert(!common(context, command, request, axis, witness));
    witness = commonFacts();
    witness.qualification.statusWordQualified = false;
    assert(!common(context, command, request, axis, witness));
    witness = commonFacts();

    request.position.rounding = Rounding::EXACT;
    request.position.value = Rational(-1, 2);
    assert(!common(context, command, request, axis, witness));
    request.position.relative = false;
    assert(!common(context, command, request, axis, witness)); // Logical absolute needs an origin.
    axis.originKnown = true;
    axis.originNative = 1000;
    axis.originSource = ScaleSource::QUALIFIED;
    assert(common(context, command, request, axis, witness));
    assert(context.prepared.effectiveNative == 500 && context.command.segment.targetBits == 500);
    assert(context.command.segment.mode == 0x0500);
    request.position.value = Rational(-2);
    assert(!common(context, command, request, axis, witness)); // Prepared wire value would be negative.

    axis.originKnown = false;
    request.position.frame = CoordinateFrame::LOAD;
    request.position.relative = true;
    request.position.value = Rational(1);
    assert(!common(context, command, request, axis, witness));
    axis.units.motorTurnsPerLoadTurn = UnitScale(3, 2, ScaleSource::QUALIFIED);
    assert(common(context, command, request, axis, witness) && context.prepared.effectiveNative == 1500);
    ++request.position.configurationGeneration;
    assert(!common(context, command, request, axis, witness));
    --request.position.configurationGeneration;

    axis.softLimitsKnown = true;
    axis.softMinimum = 1;
    axis.softMaximum = 2000;
    assert(common(context, command, request, axis, witness));
    uint64_t now = START;
    preflight(context, now, true);
    read(context, now, 0x0312, {1000, 0});
    assert(context.state == ActionState::FAILED && context.setupExecution == ActionExecution::NOT_TRANSMITTED);
    terminal(context, now);
    axis.softLimitsKnown = false;

    request.position.frame = CoordinateFrame::NATIVE;
    request.position.unit = PositionUnit::STEPS;
    request.position.relative = false;
    request.position.value = Rational(0x7FFFFFFF);
    assert(common(context, command, request, axis, witness) && context.prepared.effectiveNative == 0x7FFFFFFF);
    request.position.value = Rational(INT64_C(0x80000000));
    assert(!common(context, command, request, axis, witness));

    // A numeric subdivision read corroborates the exact fixture configuration.
    request.position.value = Rational(100);
    assert(common(context, command, request, axis, witness));
    now = START;
    read(context, now, 0x0010, {1200});
    assert(context.rawSubdivision == 1200 && context.state == ActionState::FAILED);
    terminal(context, now);
}

void endpointEvidence() {
    auto command = position();
    command.completion = LC::MoveCompletion::TARGET_ARRIVAL;
    auto axis = commonAxis();
    auto request = commonRequest(axis);
    request.position.relative = false;
    request.position.frame = CoordinateFrame::NATIVE;
    request.position.unit = PositionUnit::STEPS;
    request.position.value = Rational(500);
    auto witness = commonFacts();
    LC::MoveContext context;
    assert(LC::prepareMove(context, command, request, axis, nullptr, witness, OPERATION, ActionOptions(),
                           START, DEADLINE));
    uint64_t now = START;
    preflight(context, now, true);
    read(context, now, 0x0312, {500, 0});
    assert(context.state == ActionState::FAILED && context.setupExecution == ActionExecution::NOT_TRANSMITTED);
    terminal(context, now);

    assert(common(context, command, request, axis, witness));
    now = START;
    preflight(context, now, true);
    read(context, now, 0x0312, {1, 0x8000});
    assert(context.state == ActionState::FAILED && context.setupExecution == ActionExecution::NOT_TRANSMITTED);
    terminal(context, now);

    assert(common(context, command, request, axis, witness));
    now = START;
    preflight(context, now, true);
    read(context, now, 0x0312, {400, 0});
    setup(context, now, context.command);
    write(context, now, trigger(context.command));
    now = context.eligibleUs;
    read(context, now, 0x0312, {499, 0});
    read(context, now, LC::STATUS_WORD, {5});
    assert(!context.endpointMatched && context.completion == LC::PositionCompletion::UNOBSERVED);
    now = context.eligibleUs;
    read(context, now, 0x0312, {500, 0});
    read(context, now, LC::STATUS_WORD, {5});
    assert(context.endpointMatched && context.completion == LC::PositionCompletion::QUALIFIED_ENDPOINT);
    assert(context.state == ActionState::SUCCEEDED && context.execution == ActionExecution::ACKNOWLEDGED);
    assert(!context.positionLowObserved); // Fast motion can be qualified by a new endpoint despite missing its low bit.
    terminal(context, now);

    ActionOptions options;
    options.maxPolls = 2;
    assert(LC::prepareMove(context, command, request, axis, nullptr, witness, OPERATION, options, START, DEADLINE));
    now = START;
    preflight(context, now, true);
    read(context, now, 0x0312, {400, 0});
    setup(context, now, context.command);
    write(context, now, trigger(context.command));
    for (uint16_t status : {1, 5}) {
        now = context.eligibleUs;
        read(context, now, 0x0312, {499, 0});
        read(context, now, LC::STATUS_WORD, {status});
    }
    assert(context.state == ActionState::FAILED && context.outcome == ActionOutcome::OBSERVATION_LIMIT);
    assert(context.completion == LC::PositionCompletion::NATIVE_COMPLETE && !context.endpointMatched);
    terminal(context, now);

    witness.endpointSource = LC::EndpointSource::ENCODER;
    assert(!common(context, command, request, axis, witness)); // R has no encoder.
    witness.qualification.variant = LC::Variant::CLOSED_LOOP_RC;
    assert(!common(context, command, request, axis, witness)); // RC declaration alone supplies no scale/relation.
    witness.encoderPositionQualified = true;
    axis.units.encoder.countsPerUnit = UnitScale(2000, 1, ScaleSource::QUALIFIED);
    axis.units.encoder.sourceId = 1;
    axis.encoderOriginKnown = true;
    axis.encoderOriginSource = ScaleSource::ASSUMED;
    assert(!common(context, command, request, axis, witness));
    axis.encoderOriginSource = ScaleSource::QUALIFIED;
    axis.units.encoder.basis = EncoderBasis::LOAD_TURN;
    axis.units.motorTurnsPerLoadTurn = UnitScale(2, 1, ScaleSource::ASSUMED);
    assert(!common(context, command, request, axis, witness));
    axis.units.motorTurnsPerLoadTurn.source = ScaleSource::QUALIFIED;
    assert(common(context, command, request, axis, witness));
    axis.units.encoder.basis = EncoderBasis::MILLIMETRE;
    axis.units.millimetresPerLoadTurn = UnitScale(3, 1, ScaleSource::ASSUMED);
    assert(!common(context, command, request, axis, witness));
    axis.units.millimetresPerLoadTurn.source = ScaleSource::QUALIFIED;
    assert(common(context, command, request, axis, witness));
    axis.units.encoder.basis = EncoderBasis::MOTOR_TURN;
    auto encoderRequest = request;
    encoderRequest.position.frame = CoordinateFrame::MOTOR;
    encoderRequest.position.unit = PositionUnit::ENCODER_COUNTS;
    auto commanded = witness;
    commanded.endpointSource = LC::EndpointSource::COMMANDED;
    axis.encoderOriginSource = ScaleSource::ASSUMED;
    assert(!common(context, command, encoderRequest, axis, commanded));
    encoderRequest.position.relative = true;
    axis.encoderOriginKnown = false;
    assert(common(context, command, encoderRequest, axis, commanded));
    axis.encoderOriginKnown = true;
    axis.encoderOriginSource = ScaleSource::QUALIFIED;
    for (uint16_t mode : {0, 1, 2}) {
        assert(common(context, command, request, axis, witness));
        now = START;
        preflight(context, now, true);
        read(context, now, 0x0015, {static_cast<uint16_t>(mode == 0 ? 0 : 1)});
        if (mode == 0) {
            assert(context.state == ActionState::FAILED && context.setupExecution == ActionExecution::NOT_TRANSMITTED);
            terminal(context, now);
            continue;
        }
        read(context, now, 0x0312, {400, 0});
        read(context, now, 0x0314, {static_cast<uint16_t>(mode == 1 ? 800 : 1000), 0});
        setup(context, now, context.command);
        write(context, now, trigger(context.command));
        now = context.eligibleUs;
        read(context, now, 0x0314, {static_cast<uint16_t>(mode == 1 ? 998 : 1000), 0});
        read(context, now, LC::STATUS_WORD, {5});
        assert(context.endpointMatched == (mode == 2) && context.completion == LC::PositionCompletion::UNOBSERVED);
        if (mode == 2) {
            now = context.eligibleUs;
            read(context, now, 0x0314, {1000, 0});
            read(context, now, LC::STATUS_WORD, {1});
            assert(context.completion == LC::PositionCompletion::UNOBSERVED);
        }
        now = context.eligibleUs;
        read(context, now, 0x0314, {1000, 0});
        read(context, now, LC::STATUS_WORD, {5});
        assert(context.useEncoder && context.completion == LC::PositionCompletion::QUALIFIED_ENDPOINT);
        terminal(context, now);
    }
}

void relativeEndpointBasis() {
    auto axis = commonAxis();
    auto witness = commonFacts();
    auto command = position();
    command.completion = LC::MoveCompletion::TARGET_ARRIVAL;
    auto request = commonRequest(axis);
    request.position.basis = witness.relativeBasis = RelativeBasis::ACTUAL;
    request.position.frame = CoordinateFrame::NATIVE;
    request.position.unit = PositionUnit::STEPS;
    request.position.value = Rational(50);
    axis.supportedRelativeBases |= 1u << static_cast<unsigned>(RelativeBasis::ACTUAL);
    AxisReference reference;
    reference.target = axis.target;
    reference.configurationGeneration = axis.generation;
    reference.nativePosition = 100;
    reference.nativeKnown = reference.idle = reference.stationary = true;
    reference.basis = RelativeBasis::ACTUAL;
    reference.source = ScaleSource::QUALIFIED;
    reference.observedUs = START;
    LC::MoveContext context;
    assert(!common(context, command, request, axis, witness, &reference));
    witness.commandedPositionMatchesBasis = true;
    assert(!common(context, command, request, axis, witness));
    for (bool matching : {false, true}) {
        assert(common(context, command, request, axis, witness, &reference));
        uint64_t now = START;
        preflight(context, now, true);
        read(context, now, 0x0312, {static_cast<uint16_t>(matching ? 100 : 101), 0});
        if (matching) {
            assert(context.command.segment.mode & LC::POSITION_RELATIVE_MODE);
            assert(context.command.segment.targetBits == 50 && context.prepared.endpointNative == 150);
            setup(context, now, context.command);
            write(context, now, trigger(context.command));
            now = context.eligibleUs;
            read(context, now, 0x0312, {150, 0});
            read(context, now, LC::STATUS_WORD, {5});
            assert(context.completion == LC::PositionCompletion::QUALIFIED_ENDPOINT);
        } else {
            assert(context.state == ActionState::FAILED && context.setupExecution == ActionExecution::NOT_TRANSMITTED);
        }
        terminal(context, now);
    }
}
} // namespace

int main() {
    nativePlan();
    preparationGuards();
    inputAndMalformedPreflight();
    exactTargets();
    uncertaintyAndCancellation();
    qualifiedCompletion();
    endpointEvidence();
    relativeEndpointBasis();
}
