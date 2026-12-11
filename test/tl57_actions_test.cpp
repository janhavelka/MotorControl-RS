// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Actions.h"
#include <cassert>
#include <initializer_list>
#include <string>
#include <vector>

using namespace MotorControlRS;
namespace Tl = Lichuan_TL57_RS485;
namespace {
Tl::ReadBinding binding() {
    Tl::ReadBinding b;
    b.target.id = b.target.address = 2; b.target.generation = 1;
    b.configurationGeneration = b.referenceGeneration = 1;
    b.activeSerial.known = true; b.activeSerial.baud = 38400; b.activeSerial.dataBits = 8;
    b.activeSerial.parity = SerialParity::NONE; b.activeSerial.stopBits = 1;
    return b;
}
std::vector<uint8_t> frame(std::vector<uint8_t> data) {
    auto crc = Tl::calcCrc16(data.data(), data.size());
    data.push_back(static_cast<uint8_t>(crc)); data.push_back(static_cast<uint8_t>(crc >> 8));
    return data;
}
std::vector<uint8_t> state(uint8_t flags = 0, uint8_t alarm = 0, uint8_t speed = 0, uint8_t position = 0) {
    return frame({2,3,14,0,flags,0,alarm,0,0,0,0,0,0,0,position,0,speed});
}
ActionRequest request(ActionKind kind, bool emergency = false) {
    ActionRequest r; r.kind = kind; r.positionClearQualified = kind == ActionKind::CLEAR_POSITION;
    if (kind == ActionKind::STOP) r.stop.behavior = emergency ? StopBehavior::PROFILE_EMERGENCY : StopBehavior::PROFILE_NORMAL;
    return r;
}
Tl::ActionContext start(ActionKind kind, bool emergency = false) {
    Tl::ActionContext a;
    assert(Tl::prepareAction(a, binding(), request(kind, emergency), 7, 10, 1000));
    return a;
}
Tl::ActionResponse event(const Tl::ActionContext& a, const std::vector<uint8_t>& bytes, uint64_t time) {
    Tl::ActionResponse r; r.binding = a.binding;
    auto& e = r.wire.transport; e.target = a.binding.target; e.operationId = a.operationId; e.step = a.attempts;
    e.frame = bytes.data(); e.length = bytes.size(); e.earliestUs = e.latestUs = time;
    e.txAccepted = 8; e.qualified = r.wire.txComplete = r.wire.responseConfirmed = true;
    return r;
}
void consume(Tl::ActionContext& a, const std::vector<uint8_t>& bytes, uint64_t time) {
    assert(Tl::advanceAction(a, event(a, bytes, time), time));
}
std::vector<uint8_t> work(const Tl::ActionContext& a) {
    Tl::PreparedAction w;
    assert(Tl::nextAction(a, a.servicedUs, w));
    return {w.bytes, w.bytes + w.length};
}
void policies() {
    Tl::ActionContext keep;
    keep.operationId = 99;
    auto r = request(ActionKind::STOP);
    for (auto unsupported : {StopBehavior::UNSPECIFIED, StopBehavior::CONFIGURED_DECELERATION, StopBehavior::DIRECT}) {
        r.stop.behavior = unsupported;
        auto s = Tl::prepareAction(keep, binding(), r, 1, 10, 100);
        assert(s.code == Err::UNSUPPORTED && s.detail == static_cast<int>(ActionError::UNSUPPORTED_POLICY));
    }
    r.stop.behavior = StopBehavior::PROFILE_NORMAL;
    for (auto queue : {DeviceQueue::PRESERVE, DeviceQueue::DISCARD}) {
        r.stop.deviceQueue = queue; assert(!Tl::prepareAction(keep, binding(), r, 1, 10, 100));
    }
    r.stop.deviceQueue = DeviceQueue::UNSPECIFIED; r.stop.customDeceleration = true;
    assert(!Tl::prepareAction(keep, binding(), r, 1, 10, 100));
    r = request(ActionKind::CLEAR_POSITION); r.positionClearQualified = false;
    assert(!Tl::prepareAction(keep, binding(), r, 1, 10, 100));
    r.positionClearQualified = true; r.devicePosition = 3;
    assert(!Tl::prepareAction(keep, binding(), r, 1, 10, 100) && keep.operationId == 99);
}
void actions() {
    struct Case { ActionKind kind; uint16_t reg, value; uint8_t flags; };
    for (auto c : {Case{ActionKind::ENABLE,79,1280,16}, {ActionKind::RELEASE,79,1536,0},
         {ActionKind::CLEAR_ALARM,79,768,0}, {ActionKind::CLEAR_POSITION,79,1024,0},
         {ActionKind::STOP,78,32,1}, {ActionKind::STOP,78,64,16}}) {
        auto a = start(c.kind, c.value == 64);
        if (c.kind == ActionKind::CLEAR_POSITION) {
            assert(work(a) == frame({2,3,0,4,0,7}));
            consume(a, state(0,0,0,12), 20);
        }
        auto tx = work(a);
        assert(tx == frame({2,6,0,static_cast<uint8_t>(c.reg),static_cast<uint8_t>(c.value >> 8),static_cast<uint8_t>(c.value)}));
        consume(a, tx, 30);
        assert(a.execution == ActionExecution::ACKNOWLEDGED && a.completion == ActionCompletion::NOT_OBSERVED);
        assert(work(a) == frame({2,3,0,4,0,7}));
        consume(a, state(c.flags), 40);
        assert(a.outcome == ActionOutcome::OBSERVED && a.observed.rawStatus == c.flags);
        Tl::PreparedAction w; assert(!Tl::nextAction(a, 50, w) && !w.length);
    }
    for (const auto& reply : {state(4), state(0,0,1)}) {
        auto a = start(ActionKind::STOP); consume(a, work(a), 30); consume(a, reply, 40);
        assert(a.outcome == ActionOutcome::OBSERVATION_LIMIT && a.completion == ActionCompletion::NOT_OBSERVED);
        a = start(ActionKind::CLEAR_POSITION); consume(a, reply, 40);
        assert(a.execution == ActionExecution::NOT_TRANSMITTED && a.state == ActionState::FAILED);
    }
    auto zero = start(ActionKind::CLEAR_POSITION);
    consume(zero, state(8,1), 40);
    assert(zero.state == ActionState::FAILED && zero.execution == ActionExecution::NOT_TRANSMITTED);
    for (const auto& reply : {state(8), state(0,1), state(0,2), state(0,3)}) {
        auto a = start(ActionKind::CLEAR_ALARM); consume(a, work(a), 30); consume(a, reply, 40);
        assert(a.outcome == ActionOutcome::OBSERVATION_LIMIT && a.execution == ActionExecution::ACKNOWLEDGED);
    }
}
void correlation() {
    auto a = start(ActionKind::STOP);
    auto tx = work(a); auto r = event(a, tx, 20);
    ++r.binding.referenceGeneration; assert(!Tl::advanceAction(a, r, 20) && !a.attempts);
    r.binding = a.binding; ++r.wire.transport.step; assert(!Tl::advanceAction(a, r, 20) && !a.attempts);
    consume(a, tx, 30);
    auto stopped = state();
    r = event(a, stopped, 29); assert(!Tl::advanceAction(a, r, 31) && a.attempts == 1);
    consume(a, stopped, 30);
    assert(a.outcome == ActionOutcome::TIMING_UNQUALIFIED && a.completion == ActionCompletion::NOT_OBSERVED);
    for (auto close : {900u, 1001u}) {
        a = start(ActionKind::STOP); r = event(a, tx, close);
        assert(Tl::advanceAction(a, r, 1002));
        assert(a.outcome == ActionOutcome::DEADLINE && a.execution ==
            (close <= 1000 ? ActionExecution::ACKNOWLEDGED : ActionExecution::UNKNOWN));
    }
    a = start(ActionKind::STOP); r = event(a, tx, 20); r.wire.responseConfirmed = false;
    assert(Tl::advanceAction(a, r, 20) && a.execution == ActionExecution::UNKNOWN &&
        a.outcome == ActionOutcome::UNCONFIRMED_RESPONSE);
    for (uint8_t code : {1, 4, 5, 255}) {
        a = start(ActionKind::STOP); consume(a, frame({2,0x86,code}), 20);
        assert(a.execution == (code <= 4 ? ActionExecution::REJECTED : ActionExecution::UNKNOWN));
        assert(a.status.code == Err::EXCEPTION && a.status.detail == code);
    }
    for (auto kind : {ReadEventKind::CANCEL, ReadEventKind::DEADLINE, ReadEventKind::TRANSPORT_FAILURE})
        for (auto accepted : {0, 3, 8}) {
            a = start(ActionKind::STOP);
            Tl::ActionResponse local; local.binding = a.binding;
            auto& e = local.wire.transport; e.kind = kind; e.target = a.binding.target;
            e.operationId = 7; e.txAccepted = accepted;
            assert(Tl::advanceAction(a, local, kind == ReadEventKind::DEADLINE ? 1000 : 20));
            assert(a.execution == (accepted ? ActionExecution::UNKNOWN : ActionExecution::NOT_TRANSMITTED));
            assert(a.state == ActionState::FAILED && a.completion == ActionCompletion::NOT_OBSERVED);
        }
    a = start(ActionKind::STOP); r = event(a, tx, 20); r.cancelContinuation = true;
    assert(Tl::advanceAction(a, r, 21) && a.outcome == ActionOutcome::CANCELLED &&
        a.execution == ActionExecution::ACKNOWLEDGED && a.attempts == 1);
}
template<class T> std::vector<uint8_t> bytesOf(const T& value) {
    const auto* p = reinterpret_cast<const uint8_t*>(&value);
    return {p, p + sizeof(value)};
}
bool invalidEvent(const Status& s) {
    return s.code == Err::INVALID_CONFIG && s.detail == static_cast<int>(ActionError::INVALID_EVENT) &&
        std::string(s.msg) == "invalid action evidence";
}
// Each event passes the shared transport check and fails the action envelope.
void envelope() {
    auto a = start(ActionKind::STOP);
    const auto tx = work(a);
    const auto before = bytesOf(a);
    Tl::ActionResponse r; r.binding = a.binding; r.wire.txComplete = true;
    auto& lost = r.wire.transport; lost.kind = ReadEventKind::TRANSPORT_FAILURE;
    lost.target = a.binding.target; lost.operationId = a.operationId; lost.txAccepted = 3;
    assert(invalidEvent(Tl::advanceAction(a, r, 20)) && bytesOf(a) == before);
    r = event(a, tx, 20); r.wire.transport.qualified = false;
    r.wire.transport.earliestUs = r.wire.transport.latestUs = 0;
    assert(invalidEvent(Tl::advanceAction(a, r, 20)) && bytesOf(a) == before);
    r = event(a, tx, 20); r.wire.txComplete = false;
    assert(invalidEvent(Tl::advanceAction(a, r, 20)) && bytesOf(a) == before);
    r = event(a, tx, 20);
    r.wire.transport.frame = reinterpret_cast<const uint8_t*>(&a); // The whole reply span lies inside the context.
    assert(invalidEvent(Tl::advanceAction(a, r, 20)) && bytesOf(a) == before);
    consume(a, tx, 20);
    assert(a.attempts == 1 && a.execution == ActionExecution::ACKNOWLEDGED);
}
}
int main() { policies(); actions(); correlation(); envelope(); }
