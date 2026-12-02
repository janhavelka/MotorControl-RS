// SPDX-License-Identifier: MIT
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Actions.h>
#include <MotorControlRS/profiles/ess_rs/Actions.h>
#include <cassert>
#include <cstring>
#include <vector>

namespace {
using namespace MotorControlRS;
namespace LC = Lichuan_LC57BK_RS485;

LC::ActionBinding binding() {
    LC::ActionBinding result;
    result.read.target.id = 7; result.read.target.address = 1; result.read.target.generation = 3;
    result.read.configurationGeneration = 4; result.coordinateGeneration = 9;
    auto& serial = result.read.activeSerial;
    serial.known = true; serial.baud = 38400; serial.dataBits = 8; serial.stopBits = 1; serial.parity = SerialParity::NONE;
    return result;
}
StopPolicy emergency() {
    StopPolicy policy; policy.behavior = StopBehavior::PROFILE_EMERGENCY; return policy;
}
LC::ActionContext stop() {
    LC::ActionContext result;
    assert(LC::prepareStop(result, binding(), 10, emergency(), 100, 1000));
    return result;
}
LC::PreparedAction work(const LC::ActionContext& context, bool write, uint16_t reg, uint16_t value = 0) {
    LC::PreparedAction result;
    assert(LC::nextAction(context, context.servicedUs, result));
    assert(result.length == 8 && result.bytes[0] == 1 && result.bytes[1] == (write ? 6 : 3));
    assert(result.reg == reg && result.bytes[2] == (reg >> 8) && result.bytes[3] == (reg & 255));
    const uint16_t expected = write ? value : 1;
    assert(result.write == write && result.bytes[4] == (expected >> 8) && result.bytes[5] == (expected & 255));
    assert(result.step == context.step && result.operationId == context.operationId);
    assert(result.deadlineUs == context.deadlineUs && result.dispatchDeadlineUs == context.dispatchDeadlineUs);
    assert(result.urgent == (context.kind == ActionKind::STOP));
    return result;
}
std::vector<uint8_t> seal(std::vector<uint8_t> data) {
    const uint16_t crc = LC::calcCrc16(data.data(), data.size());
    data.push_back(static_cast<uint8_t>(crc)); data.push_back(static_cast<uint8_t>(crc >> 8));
    return data;
}
LC::ActionResponse event(const LC::ActionContext& context, ReadEventKind kind) {
    LC::ActionResponse response;
    response.configurationGeneration = context.binding.read.configurationGeneration;
    response.coordinateGeneration = context.binding.coordinateGeneration;
    auto& wire = response.wire.transport;
    wire.target = context.binding.read.target; wire.operationId = context.operationId;
    wire.step = context.step; wire.kind = kind;
    return response;
}
LC::ActionResponse reply(const LC::ActionContext& context, const uint8_t* bytes, std::size_t length,
                         bool confirmed = true) {
    auto response = event(context, ReadEventKind::FRAME);
    auto& wire = response.wire.transport;
    wire.frame = bytes; wire.length = length;
    wire.txAccepted = 8; wire.qualified = true;
    wire.earliestUs = context.servicedUs + 1; wire.latestUs = context.servicedUs + 2;
    response.wire.txComplete = true; response.wire.responseConfirmed = confirmed;
    return response;
}
void accept(LC::ActionContext& context, const LC::ActionResponse& response) {
    assert(LC::advanceAction(context, response, context.servicedUs + 3));
}
void word(LC::ActionContext& context, uint16_t reg, uint16_t value) {
    work(context, false, reg);
    auto raw = seal({1, 3, 2, static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)});
    const auto original = raw;
    const uint8_t step = context.step;
    accept(context, reply(context, raw.data(), raw.size()));
    assert(raw == original);
    raw.assign(raw.size(), 0);
    assert(!std::memcmp(context.observations[step].raw, original.data(), original.size()));
}
void echo(LC::ActionContext& context, uint16_t reg, uint16_t value) {
    const auto request = work(context, true, reg, value);
    accept(context, reply(context, request.bytes, request.length));
}

void policies() {
    static_assert(static_cast<uint8_t>(StopBehavior::DIRECT) == 2, "preserve public stop enum");
    const auto caps = LC::actionCapabilities();
    assert(caps.emergencyStop && caps.alarmReset && caps.clearPosition);
    assert(caps.normalStop && caps.pause && !caps.resume);
    assert(!caps.enable && !caps.release && !caps.observedStop && !caps.deviceQueueGuarantee);
    auto context = stop();
    unsigned char saved[sizeof(context)];
    std::memcpy(saved, &context, sizeof(context));
    for (auto behavior : {StopBehavior::DIRECT, StopBehavior::CONFIGURED_DECELERATION, StopBehavior::PROFILE_NORMAL}) {
        auto policy = emergency(); policy.behavior = behavior;
        assert(LC::prepareStop(context, binding(), 99, policy, 100, 1000).code == Err::UNSUPPORTED);
        assert(!std::memcmp(saved, &context, sizeof(context)));
    }
    for (auto queue : {DeviceQueue::PRESERVE, DeviceQueue::DISCARD}) {
        auto policy = emergency(); policy.deviceQueue = queue;
        assert(LC::prepareStop(context, binding(), 99, policy, 100, 1000).code == Err::UNSUPPORTED);
    }
    auto policy = emergency(); policy.customDeceleration = true;
    assert(LC::prepareStop(context, binding(), 99, policy, 100, 1000).code == Err::UNSUPPORTED);
    ESS_RS::ActionContext ess;
    for (auto behavior : {StopBehavior::PROFILE_NORMAL, StopBehavior::PROFILE_EMERGENCY}) {
        policy = StopPolicy(); policy.behavior = behavior;
        const auto status = ESS_RS::prepareStop(ess, binding().read.target, 11, policy, 100, 1000);
        assert(status.code == Err::UNSUPPORTED && status.detail == static_cast<int32_t>(ActionError::UNSUPPORTED_POLICY));
    }
}

void stopEvidence() {
    for (bool confirmed : {false, true}) {
        auto context = stop();
        const auto request = work(context, true, 0x2402, 0x0040);
        const uint8_t printed[] = {1, 6, 0x24, 2, 0, 0x40, 0x23, 0x0A};
        assert(!std::memcmp(request.bytes, printed, sizeof(printed)));
        const auto response = reply(context, request.bytes, request.length, confirmed);
        assert(LC::advanceAction(context, response, 1200)); // Qualified on-time closure, late delivery.
        assert(context.execution == (confirmed ? ActionExecution::ACKNOWLEDGED : ActionExecution::UNKNOWN));
        assert(context.outcome == (confirmed ? ActionOutcome::ACKNOWLEDGED : ActionOutcome::UNCONFIRMED_RESPONSE));
        assert(context.completion == ActionCompletion::NOT_OBSERVED);
        LC::PreparedAction unavailable;
        assert(!LC::nextAction(context, 1200, unavailable));
    }
    for (uint8_t code : {2, 3, 4, 5, 255}) {
        auto context = stop();
        const auto raw = seal({1, 0x86, code});
        accept(context, reply(context, raw.data(), raw.size()));
        assert(context.status.code == Err::EXCEPTION && context.status.detail == code);
        assert(context.execution == (code <= 4 ? ActionExecution::REJECTED : ActionExecution::UNKNOWN));
    }
    for (std::size_t accepted : {0, 3, 8}) {
        auto context = stop();
        auto failure = event(context, ReadEventKind::TRANSPORT_FAILURE);
        failure.wire.transport.txAccepted = accepted;
        failure.wire.txComplete = accepted == 8;
        accept(context, failure);
        assert(context.outcome == ActionOutcome::TRANSPORT_ERROR && context.completion == ActionCompletion::NOT_OBSERVED);
        assert(context.execution == (accepted ? ActionExecution::UNKNOWN : ActionExecution::NOT_TRANSMITTED));
    }
    auto context = stop();
    const auto request = work(context, true, 0x2402, 0x0040);
    auto late = reply(context, request.bytes, request.length);
    late.wire.transport.latestUs = 1001;
    assert(LC::advanceAction(context, late, 1200) && context.outcome == ActionOutcome::DEADLINE);
    assert(context.execution == ActionExecution::UNKNOWN && context.completion == ActionCompletion::NOT_OBSERVED);
}

void resetSequence() {
    LC::ReadQualification facts; facts.binding = binding().read; facts.statusWordQualified = true;
    for (uint16_t after : {0x8002, 0x803D}) {
        LC::ActionContext context;
        assert(LC::prepareAlarmReset(context, binding(), 20, true, 100, 1000, &facts));
        word(context, 0x0008, 0);
        word(context, 0x001E, 1);
        echo(context, 0x0008, 0);
        assert(context.acknowledgedWrites == 1 && context.execution == ActionExecution::UNKNOWN);
        echo(context, 0x0008, 1);
        assert(context.state == ActionState::ACTIVE && context.execution == ActionExecution::ACKNOWLEDGED);
        word(context, LC::STATUS_WORD, after);
        assert(context.state == ActionState::SUCCEEDED && context.acknowledgedWrites == 2);
        assert(context.postResetAlarmKnown && context.rawPostResetStatus == after &&
               context.postResetAlarm == ((after & 2) != 0));
        assert(context.defaultEnableKnown && context.rawDefaultEnable == 0 &&
               context.clearOnEnableKnown && context.rawClearOnEnable == 1);
        assert(context.completion == ActionCompletion::NOT_OBSERVED);
    }
    for (uint16_t raw : {0, 0xFFFF}) {
        LC::ActionContext context;
        assert(LC::prepareAlarmReset(context, binding(), 20, false, 100, 1000));
        word(context, 0x0008, raw);
        word(context, 0x001E, 0);
        assert(context.state == ActionState::FAILED && context.status.code == Err::UNSUPPORTED && !context.acknowledgedWrites);
        assert(context.execution == ActionExecution::NOT_TRANSMITTED);
    }
    LC::ActionContext context;
    assert(LC::prepareAlarmReset(context, binding(), 20, false, 100, 1000));
    word(context, 0x0008, 1);
    word(context, 0x001E, 0);
    echo(context, 0x0008, 0);
    auto partial = context;
    const auto rejected = seal({1, 0x86, 3});
    accept(partial, reply(partial, rejected.data(), rejected.size()));
    assert(partial.outcome == ActionOutcome::REPLY_ERROR && partial.acknowledgedWrites == 1);
    assert(partial.observations[3].execution == ActionExecution::REJECTED);
    assert(partial.execution == ActionExecution::UNKNOWN);
    auto lost = event(context, ReadEventKind::TRANSPORT_FAILURE);
    lost.wire.transport.txAccepted = 8; lost.wire.txComplete = true;
    accept(context, lost);
    assert(context.acknowledgedWrites == 1 && context.observations[2].execution == ActionExecution::ACKNOWLEDGED);
    assert(context.observations[3].execution == ActionExecution::UNKNOWN && context.state == ActionState::FAILED);
    LC::PreparedAction unavailable;
    assert(!LC::nextAction(context, 120, unavailable));
    assert(LC::prepareAlarmReset(context, binding(), 21, false, 100, 1000));
    word(context, 0x0008, 1); word(context, 0x001E, 1);
    echo(context, 0x0008, 0); echo(context, 0x0008, 1);
    assert(context.state == ActionState::SUCCEEDED && !context.postResetAlarmKnown);
}

void positionZero() {
    LC::ReadQualification facts; facts.binding = binding().read;
    LC::ActionContext context;
    assert(!LC::prepareClearPosition(context, binding(), 30, facts, 100, 1000));
    facts.stationaryQualified = true; facts.stationaryObservedUs = 90;
    assert(!LC::prepareClearPosition(context, binding(), 30, facts, 100, 1000, 10));
    auto changed = binding(); ++changed.read.configurationGeneration;
    assert(!LC::prepareClearPosition(context, changed, 30, facts, 100, 1000));
    assert(LC::prepareClearPosition(context, binding(), 30, facts, 100, 1000, 20));
    assert(context.dispatchDeadlineUs == 110 && context.deadlineUs == 1000);
    LC::PreparedAction request;
    assert(!LC::nextAction(context, 110, request) && request.length == 0);
    request = work(context, true, 0x2402, 0x0021);
    const auto response = reply(context, request.bytes, request.length);
    assert(LC::advanceAction(context, response, 1100));
    assert(context.coordinateMayHaveChanged && context.execution == ActionExecution::ACKNOWLEDGED);
    assert(context.completion == ActionCompletion::NOT_OBSERVED);
    assert(LC::prepareClearPosition(context, binding(), 31, facts, 100, 1000));
    auto cancel = event(context, ReadEventKind::CANCEL);
    accept(context, cancel);
    assert(!context.coordinateMayHaveChanged);
    assert(LC::prepareClearPosition(context, binding(), 32, facts, 100, 1000));
    request = work(context, true, 0x2402, 0x0021);
    accept(context, reply(context, request.bytes, request.length, false));
    assert(context.coordinateMayHaveChanged && context.execution == ActionExecution::UNKNOWN);
}

void correlationAndCancellation() {
    auto context = stop();
    const auto request = work(context, true, 0x2402, 0x40);
    const auto response = reply(context, request.bytes, request.length);
    unsigned char saved[sizeof(context)]; std::memcpy(saved, &context, sizeof(context));
    for (unsigned i = 0; i < 4; ++i) {
        auto bad = response;
        if (i == 0) ++bad.configurationGeneration;
        else if (i == 1) ++bad.coordinateGeneration;
        else if (i == 2) ++bad.wire.transport.target.generation;
        else ++bad.wire.transport.step;
        assert(!LC::advanceAction(context, bad, 110));
        assert(!std::memcmp(saved, &context, sizeof(context)));
    }
    auto cancelled = response;
    cancelled.cancelContinuation = true;
    accept(context, cancelled);
    assert(context.outcome == ActionOutcome::CANCELLED && context.execution == ActionExecution::ACKNOWLEDGED);
    LC::ActionContext reset;
    assert(LC::prepareAlarmReset(reset, binding(), 50, false, 100, 1000));
    word(reset, 0x0008, 1); word(reset, 0x001E, 1);
    const auto disable = work(reset, true, 0x0008, 0);
    cancelled = reply(reset, disable.bytes, disable.length);
    cancelled.cancelContinuation = true;
    accept(reset, cancelled);
    assert(reset.outcome == ActionOutcome::CANCELLED && reset.acknowledgedWrites == 1);
    assert(reset.execution == ActionExecution::UNKNOWN && reset.observations[2].execution == ActionExecution::ACKNOWLEDGED);
}
} // namespace

int main() {
    policies();
    stopEvidence();
    resetSequence();
    positionZero();
    correlationAndCancellation();
}
