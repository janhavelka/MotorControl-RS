// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Settings.h"
#include <algorithm>
#include <cassert>
#include <climits>
#include <vector>

using namespace MotorControlRS;
namespace Tl = Lichuan_TL57_RS485;
namespace {
constexpr uint64_t DEADLINE = 100000;

Tl::ReadBinding binding() {
    Tl::ReadBinding b;
    b.target.id = b.target.address = b.target.generation = 1;
    b.activeSerial.known = true; b.activeSerial.baud = 38400; b.activeSerial.dataBits = 8;
    b.activeSerial.parity = SerialParity::NONE; b.activeSerial.stopBits = 1;
    b.configurationGeneration = b.referenceGeneration = 3;
    return b;
}
Tl::SettingsCandidate positionSlot(uint8_t slot, int32_t target) {
    Tl::SettingsCandidate c;
    c.kind = Tl::SettingsKind::POSITION_SLOT; c.slot = slot;
    c.position.target = target; c.position.speedRpm = 300; c.position.accelerationMs = 100; c.position.decelerationMs = 200;
    return c;
}
Tl::SettingsCandidate speedSlot(uint8_t slot, int16_t rpm) {
    Tl::SettingsCandidate c;
    c.kind = Tl::SettingsKind::SPEED_SLOT; c.slot = slot;
    c.speed.speedRpm = rpm; c.speed.accelerationMs = 50; c.speed.decelerationMs = 60;
    return c;
}
Tl::SettingsCandidate policy(Tl::BusyPolicy busy, Tl::PathCoordinate coordinate) {
    Tl::SettingsCandidate c;
    c.kind = Tl::SettingsKind::PATH_POLICY; c.policy.busy = busy; c.policy.coordinate = coordinate;
    return c;
}
Tl::SettingsCandidate homing(Tl::HomeMethod method, int32_t offset) {
    Tl::SettingsCandidate c;
    c.kind = Tl::SettingsKind::HOMING; c.homing.method = method;
    c.homing.searchRpm = 200; c.homing.creepRpm = 20; c.homing.rampMs = 100; c.homing.offset = offset;
    return c;
}
Tl::SettingsCandidate limits(int32_t positive, int32_t negative) {
    Tl::SettingsCandidate c;
    c.kind = Tl::SettingsKind::SOFT_LIMITS; c.limits.positive = positive; c.limits.negative = negative;
    c.limits.stop = Tl::LimitStop::EMERGENCY_STOP; c.limits.enabled = true;
    return c;
}
Tl::SettingsPrerequisites facts(const Tl::SettingsCandidate& c) {
    Tl::SettingsPrerequisites p;
    p.binding = binding();
    p.state.binding = p.binding; p.state.operationId = 1; p.state.earliestUs = 4; p.state.latestUs = 8;
    p.maximumAgeUs = 50000;
    p.inhibition.binding = p.binding; p.inhibition.candidate = c; p.inhibition.untilUs = DEADLINE;
    return p;
}
std::vector<uint8_t> frame(std::vector<uint8_t> bytes) {
    const auto crc = Tl::calcCrc16(bytes.data(), bytes.size());
    bytes.push_back(static_cast<uint8_t>(crc)); bytes.push_back(static_cast<uint8_t>(crc >> 8));
    return bytes;
}
std::vector<uint8_t> reply(const std::vector<uint16_t>& words) {
    std::vector<uint8_t> bytes = {1, 3, static_cast<uint8_t>(words.size() * 2)};
    for (auto v : words) { bytes.push_back(static_cast<uint8_t>(v >> 8)); bytes.push_back(static_cast<uint8_t>(v)); }
    return frame(bytes);
}
Tl::PreparedMove next(const Tl::SettingsContext& s) {
    Tl::PreparedMove w;
    assert(Tl::nextSettings(s, s.servicedUs, w));
    return w;
}
Tl::ActionResponse event(const Tl::SettingsContext& s, const std::vector<uint8_t>& bytes, std::size_t txLength) {
    Tl::ActionResponse r;
    r.binding = s.binding;
    auto& e = r.wire.transport;
    e.target = s.binding.target; e.operationId = s.operationId; e.step = s.attempts;
    e.frame = bytes.data(); e.length = bytes.size(); e.txAccepted = txLength; e.qualified = true;
    e.earliestUs = e.latestUs = s.servicedUs + 2;
    r.wire.responseConfirmed = r.wire.txComplete = true;
    return r;
}
void consume(Tl::SettingsContext& s, const std::vector<uint8_t>& bytes) {
    const auto w = next(s);
    auto r = event(s, bytes, w.length);
    assert(Tl::advanceSettings(s, r, r.wire.transport.latestUs));
}
// The drive echo for a write, or a window reply of the supplied words.
std::vector<uint8_t> echo(const Tl::PreparedMove& w) {
    if (w.function == 16) return frame({1, 16, static_cast<uint8_t>(w.reg >> 8), static_cast<uint8_t>(w.reg), 0, 2});
    return std::vector<uint8_t>(w.bytes, w.bytes + w.length);
}
std::vector<uint16_t> desiredWindow(const Tl::SettingsContext& s) {
    std::vector<uint16_t> words;
    const auto w = next(s);
    for (uint8_t i = s.field; words.size() < w.count; ++i)
        words.insert(words.end(), s.fields[i].desired, s.fields[i].desired + s.fields[i].count);
    return words;
}
// Prior windows report `prior`, writes are echoed and readback returns the candidate.
void runEdit(Tl::SettingsContext& s, const std::vector<std::vector<uint16_t>>& prior, std::vector<uint8_t>* functions = nullptr) {
    std::size_t window = 0;
    while (s.state == ActionState::ACTIVE) {
        const auto w = next(s);
        assert(w.reg != 0x004E && w.reg != 0x004F); // Configuration never triggers a path.
        if (functions) functions->push_back(w.function);
        if (s.phase == Tl::SettingsPhase::PRIOR) consume(s, reply(prior[window++]));
        else if (s.phase == Tl::SettingsPhase::WRITE) consume(s, echo(w));
        else consume(s, reply(desiredWindow(s)));
    }
}

void boundariesAndDomains() {
    // Slot 0 and 15 base addresses; the sixth stride word is never in a window.
    for (uint8_t slot : {uint8_t(0), uint8_t(15)}) {
        auto c = positionSlot(slot, -1);
        auto p = facts(c);
        Tl::SettingsContext s;
        assert(Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
        const auto w = next(s);
        assert(w.function == 3 && w.reg == 0x0050 + 6 * slot && w.count == 5);
        assert(s.fieldCount == 4 && s.fields[0].count == 2 && s.fields[3].reg == 0x0054 + 6 * slot);
        auto v = speedSlot(slot, -3000);
        p = facts(v);
        assert(Tl::prepareSettings(s, v, p, 2, 10, DEADLINE));
        const auto speed = next(s);
        assert(speed.reg == 0x00B0 + 3 * slot && speed.count == 3 && s.fields[0].desired[0] == 0xF448);
    }
    Tl::PreparedMove none;
    assert(!Tl::nextSettings(Tl::SettingsContext(), 10, none));
    // Slot 16, out-of-domain values and unknown policy encodings are refused before TX.
    assert(!Tl::checkSettings(positionSlot(16, 0)) && !Tl::checkSettings(speedSlot(16, 0)));
    auto bad = positionSlot(0, 0); bad.position.speedRpm = 3001; assert(!Tl::checkSettings(bad));
    bad = positionSlot(0, 0); bad.position.decelerationMs = 2001; assert(!Tl::checkSettings(bad));
    assert(!Tl::checkSettings(speedSlot(0, 3001)) && !Tl::checkSettings(speedSlot(0, -3001)));
    assert(Tl::checkSettings(speedSlot(15, 3000)) && Tl::checkSettings(positionSlot(15, INT32_MIN)));
    auto wrong = policy(static_cast<Tl::BusyPolicy>(2), Tl::PathCoordinate::RELATIVE);
    assert(!Tl::checkSettings(wrong));
    wrong = policy(Tl::BusyPolicy::IGNORE, static_cast<Tl::PathCoordinate>(2));
    assert(!Tl::checkSettings(wrong));
    wrong = policy(Tl::BusyPolicy::IGNORE, Tl::PathCoordinate::RELATIVE); wrong.slot = 1;
    assert(!Tl::checkSettings(wrong) && !Tl::checkSettings(Tl::SettingsCandidate()));
    Tl::SettingsContext read;
    assert(!Tl::prepareSettingsRead(read, binding(), Tl::SettingsKind::POSITION_SLOT, 16, 2, 10, DEADLINE));
    assert(read.state == ActionState::EMPTY);
    // The codec keeps the gap word and half pairs out of every request.
    uint8_t bytes[Tl::MAX_REQUEST_LEN];
    assert(!Tl::buildReadRegisters({1, 0x0050, 6}, bytes, sizeof(bytes)));
    assert(!Tl::buildReadRegisters({1, 0x00AA, 6}, bytes, sizeof(bytes)));
    assert(!Tl::buildWriteSingleRegister({1, 0x0050, 0, Tl::SingleWrite::SETTING}, bytes, sizeof(bytes)));
    assert(!Tl::buildWriteSingleRegister({1, 0x0051, 0, Tl::SingleWrite::SETTING}, bytes, sizeof(bytes)));
}

void signedExtremesAndVerifiedEdit() {
    for (int32_t target : {INT32_MIN, INT32_MAX}) {
        auto c = positionSlot(15, target);
        auto p = facts(c);
        Tl::SettingsContext s;
        assert(Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
        std::vector<uint8_t> functions;
        runEdit(s, {{0, 0, 0, 0, 0}}, &functions);
        assert(s.state == ActionState::SUCCEEDED && s.outcome == ActionOutcome::OBSERVED);
        assert((functions == std::vector<uint8_t>{3, 16, 6, 6, 6, 3}));
        assert(Tl::settingsEffect(s) == Tl::SettingsEffect::VERIFIED);
        const auto& pair = s.steps[1];
        const uint16_t high = target < 0 ? 0x8000 : 0x7FFF, low = target < 0 ? 0 : 0xFFFF;
        assert(pair.request[2] == 0 && pair.request[3] == 0xAA && pair.request[4] == 0 && pair.request[5] == 2);
        assert(pair.request[7] == high >> 8 && pair.request[8] == (high & 0xFF) && pair.request[9] == low >> 8);
        Tl::PositionSlot value;
        assert(Tl::getPositionSlot(s, value) && value.target == target && value.speedRpm == 300 && value.decelerationMs == 200);
        Tl::SpeedSlot wrongKind;
        assert(!Tl::getSpeedSlot(s, wrongKind));
        for (uint8_t i = 0; i < s.attempts; ++i) assert(s.steps[i].reg < 0x00AF);
    }
    // A matching prior snapshot writes nothing.
    auto c = speedSlot(0, -1);
    auto p = facts(c);
    Tl::SettingsContext s;
    assert(Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    runEdit(s, {{0xFFFF, 50, 60}});
    assert(s.state == ActionState::SUCCEEDED && s.attempts == 1 && Tl::settingsEffect(s) == Tl::SettingsEffect::UNCHANGED);
    Tl::SpeedSlot speed;
    assert(Tl::getSpeedSlot(s, speed) && speed.speedRpm == -1 && speed.decelerationMs == 60);
    // Only changed fields are written, each with FC06.
    assert(Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    std::vector<uint8_t> functions;
    runEdit(s, {{0xFFFF, 49, 60}}, &functions);
    assert((functions == std::vector<uint8_t>{3, 6, 3}) && s.steps[1].reg == 0x00B1 && s.steps[1].value == 50);
    assert(Tl::settingsEffect(s) == Tl::SettingsEffect::VERIFIED);
}

void policyEncoding() {
    auto c = policy(Tl::BusyPolicy::IGNORE, Tl::PathCoordinate::ABSOLUTE);
    auto p = facts(c);
    Tl::SettingsContext s;
    assert(Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    assert(s.fields[0].reg == 0x0026 && s.fields[0].desired[0] == 1 && s.fields[1].reg == 0x004A && s.fields[1].desired[0] == 1);
    std::vector<uint8_t> functions;
    runEdit(s, {{0}, {0}}, &functions);
    // Separate one-word windows: the policy words are not adjacent.
    assert((functions == std::vector<uint8_t>{3, 3, 6, 6, 3, 3}));
    // Derived FC06 frames (no vendor-printed example exists for these words).
    const auto ignore = frame({1, 6, 0, 0x26, 0, 1}), absolute = frame({1, 6, 0, 0x4A, 0, 1});
    assert(s.steps[2].requestLength == 8 && std::equal(ignore.begin(), ignore.end(), s.steps[2].request));
    assert(s.steps[3].requestLength == 8 && std::equal(absolute.begin(), absolute.end(), s.steps[3].request));
    Tl::PathPolicy value;
    assert(Tl::getPathPolicy(s, value) && value.busy == Tl::BusyPolicy::IGNORE && value.coordinate == Tl::PathCoordinate::ABSOLUTE);
    // Interrupt is 0 at PA_026, the opposite of direct-position control bit 2.
    c = policy(Tl::BusyPolicy::INTERRUPT, Tl::PathCoordinate::RELATIVE);
    assert(Tl::prepareSettings(s, c, facts(c), 2, 10, DEADLINE) && s.fields[0].desired[0] == 0);
    // An undocumented stored value is not published as a policy.
    Tl::SettingsContext read;
    assert(Tl::prepareSettingsRead(read, binding(), Tl::SettingsKind::PATH_POLICY, 0, 2, 10, DEADLINE));
    consume(read, reply({2}));
    consume(read, reply({0}));
    assert(read.state == ActionState::SUCCEEDED && !Tl::getPathPolicy(read, value));
    assert(Tl::settingsEffect(read) == Tl::SettingsEffect::NOT_WRITTEN);
}

void prerequisites() {
    auto c = positionSlot(3, 1000);
    Tl::SettingsContext s;
    s.operationId = 77;
    // Missing, stale, mismatched or short inhibition is refused before TX.
    auto p = facts(c); p.inhibition.untilUs = 0;
    assert(!Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    p = facts(c); p.inhibition.untilUs = DEADLINE - 1;
    assert(!Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    p = facts(c); p.inhibition.binding.configurationGeneration = 2;
    assert(!Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    p = facts(c); p.inhibition.candidate.position.target = 1001;
    assert(!Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    p = facts(c); p.inhibition.candidate.slot = 4;
    assert(!Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    // Current checked stationary evidence of this binding is required.
    p = facts(c); p.state.flags.running = true;
    assert(!Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    p = facts(c); p.state.speedRpm = 1;
    assert(!Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    p = facts(c); p.state.operationId = 0;
    assert(!Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    p = facts(c); p.maximumAgeUs = 5;
    assert(!Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    p = facts(c); p.state.binding.configurationGeneration = 4;
    assert(!Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    assert(!Tl::prepareSettings(s, c, facts(c), 0, 10, DEADLINE) && !Tl::prepareSettings(s, c, facts(c), 2, 10, 10));
    assert(s.operationId == 77 && s.state == ActionState::EMPTY);
    // Writes are dispatched only within the stationary evidence age.
    p = facts(c); p.maximumAgeUs = 100;
    assert(Tl::prepareSettings(s, c, p, 2, 10, DEADLINE) && Tl::settingsDispatchDeadline(s) == 104);
    Tl::PreparedMove w;
    assert(!Tl::nextSettings(s, 104, w) && Tl::nextSettings(s, 103, w));
    // Readback is bounded by the operation deadline only.
    s.phase = Tl::SettingsPhase::READBACK;
    assert(Tl::settingsDispatchDeadline(s) == DEADLINE);
}

void partialOutcomes() {
    auto c = positionSlot(1, -5);
    auto p = facts(c);
    Tl::SettingsContext s;
    // A rejected write after an acknowledged pair leaves a partial edit.
    assert(Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    consume(s, reply({0, 0, 0, 0, 0}));
    consume(s, echo(next(s)));
    assert(s.fields[0].execution == ActionExecution::ACKNOWLEDGED);
    consume(s, frame({1, 0x86, 3}));
    assert(s.state == ActionState::FAILED && s.outcome == ActionOutcome::REPLY_ERROR);
    assert(s.fields[1].execution == ActionExecution::REJECTED && s.fields[2].execution == ActionExecution::NOT_TRANSMITTED);
    assert(Tl::settingsEffect(s) == Tl::SettingsEffect::PARTIAL && s.attempts == 3);
    Tl::PositionSlot value;
    assert(!Tl::getPositionSlot(s, value));
    // An incomplete or wrong pair echo leaves the pair write unknown.
    assert(Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    consume(s, reply({0, 0, 0, 0, 0}));
    assert(next(s).function == 16 && next(s).count == 2);
    consume(s, frame({1, 16, 0, 0x56, 0, 1}));
    assert(s.state == ActionState::FAILED && s.fields[0].execution == ActionExecution::UNKNOWN);
    assert(Tl::settingsEffect(s) == Tl::SettingsEffect::UNKNOWN);
    // A readback that differs is reported with the acknowledged writes.
    assert(Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    consume(s, reply({0, 0, 0, 0, 0}));
    while (s.phase == Tl::SettingsPhase::WRITE) consume(s, echo(next(s)));
    consume(s, reply({0xFFFF, 0xFFFB, 300, 100, 201}));
    assert(s.state == ActionState::FAILED && s.outcome == ActionOutcome::REPLY_ERROR && s.readbackKnown);
    assert(s.status.detail == static_cast<int32_t>(MoveError::STALE_CONFIGURATION));
    assert(Tl::settingsEffect(s) == Tl::SettingsEffect::WRITTEN);
    // A write without a confirmed reply has unknown execution.
    assert(Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    consume(s, reply({0, 0, 0, 0, 0}));
    auto w = next(s);
    auto bytes = echo(w);
    auto r = event(s, bytes, w.length);
    r.wire.responseConfirmed = false;
    assert(Tl::advanceSettings(s, r, r.wire.transport.latestUs));
    assert(s.outcome == ActionOutcome::UNCONFIRMED_RESPONSE && Tl::settingsEffect(s) == Tl::SettingsEffect::UNKNOWN);
}

void revocation() {
    auto c = positionSlot(2, 7);
    auto p = facts(c);
    Tl::SettingsContext s;
    assert(Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    consume(s, reply({0, 0, 0, 0, 0}));
    consume(s, echo(next(s)));
    // Revocation after one acknowledged write stops further dispatch.
    assert(Tl::revokeInhibition(s, s.servicedUs));
    Tl::PreparedMove w;
    assert(!Tl::nextSettings(s, s.servicedUs, w));
    Tl::ActionResponse cancel;
    cancel.binding = s.binding;
    auto& e = cancel.wire.transport;
    e.kind = ReadEventKind::CANCEL; e.target = s.binding.target; e.operationId = s.operationId; e.step = s.attempts;
    assert(Tl::advanceSettings(s, cancel, s.servicedUs + 1));
    assert(s.state == ActionState::FAILED && s.outcome == ActionOutcome::CANCELLED);
    assert(s.status.detail == static_cast<int32_t>(MoveError::READINESS));
    assert(Tl::settingsEffect(s) == Tl::SettingsEffect::PARTIAL && s.fields[1].execution == ActionExecution::NOT_TRANSMITTED);
    // A write already in flight is settled and retained before the edit ends.
    assert(Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    consume(s, reply({0, 0, 0, 0, 0}));
    w = next(s);
    assert(Tl::revokeInhibition(s, s.servicedUs));
    const auto bytes = echo(w);
    auto r = event(s, bytes, w.length);
    assert(Tl::advanceSettings(s, r, r.wire.transport.latestUs));
    assert(s.outcome == ActionOutcome::CANCELLED && s.fields[0].execution == ActionExecution::ACKNOWLEDGED);
    assert(Tl::settingsEffect(s) == Tl::SettingsEffect::PARTIAL && !Tl::revokeInhibition(s, s.servicedUs));
    // A read-only context has no inhibition to revoke.
    Tl::SettingsContext read;
    assert(Tl::prepareSettingsRead(read, binding(), Tl::SettingsKind::SPEED_SLOT, 15, 2, 10, DEADLINE));
    assert(!Tl::revokeInhibition(read, 10));
    consume(read, reply({0x0BB8, 0, 2000}));
    Tl::SpeedSlot speed;
    assert(Tl::getSpeedSlot(read, speed) && speed.speedRpm == 3000 && speed.decelerationMs == 2000);
    // Invalid envelopes leave the context unchanged.
    assert(Tl::prepareSettingsRead(read, binding(), Tl::SettingsKind::SPEED_SLOT, 0, 2, 10, DEADLINE));
    const auto good = reply({1, 2, 3});
    auto wrongStep = event(read, good, next(read).length);
    wrongStep.wire.transport.step = 1;
    assert(!Tl::advanceSettings(read, wrongStep, 20) && read.attempts == 0);
    auto otherBinding = event(read, good, next(read).length);
    otherBinding.binding.configurationGeneration = 9;
    assert(!Tl::advanceSettings(read, otherBinding, 20) && read.attempts == 0);
}

void arming() {
    Tl::ConfigurationObservation config;
    config.operationId = 5;
    Tl::PathArming armed;
    // Factory-style assignments: no path trigger.
    for (uint8_t i = 0; i < Tl::INPUT_COUNT; ++i) config.inputs[i].rawFunction = i + 1;
    assert(Tl::getPathArming(config, armed) && armed.positionTrigger == Tl::NO_INPUT && armed.reachableSlots == 1);
    assert(!Tl::pathArmed(armed, Tl::PathTrigger::POSITION_EDGE, 0));
    // The documented five-input mapping arms all sixteen position slots.
    const uint16_t mapping[] = {12, 14, 15, 16, 17};
    for (uint8_t i = 0; i < Tl::INPUT_COUNT; ++i) config.inputs[i].rawFunction = mapping[i];
    assert(Tl::getPathArming(config, armed) && armed.positionTrigger == 0 && armed.selectors[3] == 4);
    assert(armed.reachableSlots == 0xFFFF && Tl::pathArmed(armed, Tl::PathTrigger::POSITION_EDGE, 15));
    assert(!Tl::pathArmed(armed, Tl::PathTrigger::SPEED_LEVEL, 0) && !Tl::pathArmed(armed, Tl::PathTrigger::POSITION_EDGE, 16));
    // Speed trigger with only selector 0: slots 0 and 1 are reachable.
    const uint16_t speed[] = {13, 14, 1, 2, 3};
    for (uint8_t i = 0; i < Tl::INPUT_COUNT; ++i) config.inputs[i].rawFunction = speed[i];
    assert(Tl::getPathArming(config, armed) && armed.reachableSlots == 0x0003);
    assert(Tl::pathArmed(armed, Tl::PathTrigger::SPEED_LEVEL, 1) && !Tl::pathArmed(armed, Tl::PathTrigger::SPEED_LEVEL, 2));
    // A duplicated path function is not interpreted.
    config.inputs[2].rawFunction = 14;
    const auto before = armed;
    assert(!Tl::getPathArming(config, armed) && armed.reachableSlots == before.reachableSlots);
    assert(!Tl::getPathArming(Tl::ConfigurationObservation(), armed));
}
void homingSettings() {
    // Only the five documented methods; the other values of the printed 17~35 range are refused.
    for (unsigned raw : {0u, 16u, 19u, 23u, 25u, 28u, 30u, 34u, 36u, 255u})
        assert(!Tl::checkSettings(homing(static_cast<Tl::HomeMethod>(raw), 0)));
    for (unsigned raw : {17u, 18u, 24u, 29u, 35u}) assert(Tl::checkSettings(homing(static_cast<Tl::HomeMethod>(raw), 0)));
    auto bad = homing(Tl::HomeMethod::NEGATIVE_LIMIT, 0); bad.homing.searchRpm = 3001; assert(!Tl::checkSettings(bad));
    bad = homing(Tl::HomeMethod::NEGATIVE_LIMIT, 0); bad.homing.creepRpm = 3001; assert(!Tl::checkSettings(bad));
    bad = homing(Tl::HomeMethod::NEGATIVE_LIMIT, 0); bad.homing.rampMs = 2001; assert(!Tl::checkSettings(bad));
    bad = homing(Tl::HomeMethod::NEGATIVE_LIMIT, 0); bad.slot = 1; assert(!Tl::checkSettings(bad));
    // One 0x0040/6 window; four FC06 words and the signed offset pair with FC10 only.
    for (int32_t offset : {INT32_MIN, INT32_MAX, -1}) {
        auto c = homing(Tl::HomeMethod::ORIGIN_DEPARTURE, offset);
        Tl::SettingsContext s;
        assert(Tl::prepareSettings(s, c, facts(c), 2, 10, DEADLINE));
        const auto w = next(s);
        assert(w.function == 3 && w.reg == 0x0040 && w.count == 6 && s.fieldCount == 5);
        std::vector<uint8_t> functions;
        runEdit(s, {{35, 0, 0, 0, 0, 0}}, &functions);
        assert((functions == std::vector<uint8_t>{3, 6, 6, 6, 6, 16, 3}));
        const auto& pair = s.steps[5];
        const auto bits = static_cast<uint32_t>(offset);
        assert(pair.request[3] == 0x44 && pair.request[5] == 2 && pair.request[7] == (bits >> 24));
        assert(pair.request[10] == (bits & 0xFF));
        Tl::HomingSettings value;
        assert(Tl::getHomingSettings(s, value) && value.method == Tl::HomeMethod::ORIGIN_DEPARTURE);
        assert(value.offset == offset && value.searchRpm == 200 && value.creepRpm == 20 && value.rampMs == 100);
        assert(Tl::settingsEffect(s) == Tl::SettingsEffect::VERIFIED);
        Tl::SoftLimits wrongKind;
        assert(!Tl::getSoftLimits(s, wrongKind));
    }
    // A rejected offset pair after acknowledged singles is a partial edit with nothing published.
    auto c = homing(Tl::HomeMethod::CURRENT_POSITION, 5);
    Tl::SettingsContext s;
    assert(Tl::prepareSettings(s, c, facts(c), 2, 10, DEADLINE));
    consume(s, reply({35, 0, 0, 0, 0, 0}));
    while (next(s).function == 6) consume(s, echo(next(s)));
    consume(s, frame({1, 0x90, 3}));
    assert(s.state == ActionState::FAILED && s.fields[4].execution == ActionExecution::REJECTED);
    assert(Tl::settingsEffect(s) == Tl::SettingsEffect::PARTIAL);
    Tl::HomingSettings value;
    assert(!Tl::getHomingSettings(s, value));
    // A read of an undocumented stored method or speed is not published.
    for (const auto& words : {std::vector<uint16_t>{30, 0, 0, 0, 0, 0}, std::vector<uint16_t>{17, 3001, 0, 0, 0, 0}}) {
        Tl::SettingsContext read;
        assert(Tl::prepareSettingsRead(read, binding(), Tl::SettingsKind::HOMING, 0, 2, 10, DEADLINE));
        consume(read, reply(words));
        assert(read.state == ActionState::SUCCEEDED && !Tl::getHomingSettings(read, value));
    }
    Tl::SettingsContext read;
    assert(!Tl::prepareSettingsRead(read, binding(), Tl::SettingsKind::HOMING, 1, 2, 10, DEADLINE));
    assert(Tl::prepareSettingsRead(read, binding(), Tl::SettingsKind::HOMING, 0, 2, 10, DEADLINE));
    consume(read, reply({18, 3000, 1, 2000, 0xFFFF, 0xFFFE}));
    assert(Tl::getHomingSettings(read, value) && value.method == Tl::HomeMethod::POSITIVE_LIMIT && value.offset == -2);
}

void softLimits() {
    // Reversed limits are refused before TX; equal limits are allowed.
    assert(!Tl::checkSettings(limits(-1, 0)) && Tl::checkSettings(limits(7, 7)));
    auto bad = limits(1, 0); bad.limits.stop = static_cast<Tl::LimitStop>(2); assert(!Tl::checkSettings(bad));
    bad = limits(1, 0); bad.slot = 2; assert(!Tl::checkSettings(bad));
    // Pairs first (0x0046/4), then stop mode and enable (0x0024/2); no isolated half word.
    auto c = limits(INT32_MAX, INT32_MIN);
    Tl::SettingsContext s;
    assert(Tl::prepareSettings(s, c, facts(c), 2, 10, DEADLINE));
    std::vector<uint8_t> functions;
    runEdit(s, {{0, 0, 0, 0}, {0, 0}}, &functions);
    assert((functions == std::vector<uint8_t>{3, 3, 16, 16, 6, 6, 3, 3}));
    assert(s.steps[0].reg == 0x0046 && s.steps[0].count == 4 && s.steps[1].reg == 0x0024 && s.steps[1].count == 2);
    assert(s.steps[2].reg == 0x0046 && s.steps[3].reg == 0x0048 && s.steps[4].reg == 0x0024 && s.steps[5].reg == 0x0025);
    for (uint8_t i = 0; i < s.attempts; ++i) assert(s.steps[i].function != 6 || s.steps[i].reg < 0x0046);
    Tl::SoftLimits value;
    assert(Tl::getSoftLimits(s, value) && value.positive == INT32_MAX && value.negative == INT32_MIN);
    assert(value.enabled && value.stop == Tl::LimitStop::EMERGENCY_STOP);
    // Only the changed pair is written.
    c = limits(100, -100);
    assert(Tl::prepareSettings(s, c, facts(c), 2, 10, DEADLINE));
    functions.clear();
    runEdit(s, {{0, 100, 0, 0}, {1, 1}}, &functions);
    assert((functions == std::vector<uint8_t>{3, 3, 16, 3, 3}) && s.steps[2].reg == 0x0048);
    // An uncertain pair write stops the edit before enable; the stored pair is unknown.
    assert(Tl::prepareSettings(s, c, facts(c), 2, 10, DEADLINE));
    consume(s, reply({0, 0, 0, 0}));
    consume(s, reply({0, 0}));
    consume(s, frame({1, 16, 0, 0x46, 0, 1}));
    assert(s.state == ActionState::FAILED && s.fields[0].execution == ActionExecution::UNKNOWN);
    assert(s.fields[3].execution == ActionExecution::NOT_TRANSMITTED && Tl::settingsEffect(s) == Tl::SettingsEffect::UNKNOWN);
    assert(!Tl::getSoftLimits(s, value));
    // Stored reversed limits are published as read; unknown stop or enable words are not.
    Tl::SettingsContext read;
    assert(Tl::prepareSettingsRead(read, binding(), Tl::SettingsKind::SOFT_LIMITS, 0, 2, 10, DEADLINE));
    consume(read, reply({0xFFFF, 0xFFFF, 0, 5}));
    consume(read, reply({0, 0}));
    assert(Tl::getSoftLimits(read, value) && value.positive == -1 && value.negative == 5 && !value.enabled);
    assert(Tl::prepareSettingsRead(read, binding(), Tl::SettingsKind::SOFT_LIMITS, 0, 2, 10, DEADLINE));
    consume(read, reply({0, 0, 0, 0}));
    consume(read, reply({2, 0}));
    assert(read.state == ActionState::SUCCEEDED && !Tl::getSoftLimits(read, value));
    // The codec refuses an isolated FC06 half of either pair.
    uint8_t bytes[Tl::MAX_REQUEST_LEN];
    for (uint16_t reg : {0x0044, 0x0045, 0x0046, 0x0047, 0x0048, 0x0049})
        assert(!Tl::buildWriteSingleRegister({1, reg, 0, Tl::SingleWrite::SETTING}, bytes, sizeof(bytes)));
}

Tl::SettingsCandidate inputs(uint8_t normallyClosed, std::vector<uint8_t> functions) {
    Tl::SettingsCandidate c;
    c.kind = Tl::SettingsKind::INPUTS; c.inputs.normallyClosed = normallyClosed;
    for (uint8_t i = 0; i < Tl::INPUT_COUNT; ++i) c.inputs.functions[i] = static_cast<Tl::InputFunction>(functions[i]);
    return c;
}
Tl::SettingsCandidate outputs(uint8_t normallyClosed, uint8_t first, uint8_t second, uint8_t forced) {
    Tl::SettingsCandidate c;
    c.kind = Tl::SettingsKind::OUTPUTS; c.outputs.normallyClosed = normallyClosed; c.outputs.forced = forced;
    c.outputs.functions[0] = static_cast<Tl::OutputFunction>(first);
    c.outputs.functions[1] = static_cast<Tl::OutputFunction>(second);
    return c;
}
Tl::SettingsCandidate direction(bool reversed, uint16_t subdivision) {
    Tl::SettingsCandidate c;
    c.kind = Tl::SettingsKind::DIRECTION_SCALE; c.direction.reversed = reversed; c.direction.subdivision = subdivision;
    return c;
}
Tl::SettingsPrerequisites ioFacts(const Tl::SettingsCandidate& c, bool protectedChange = false) {
    auto p = facts(c);
    p.protectedChange = protectedChange; p.outputLoadsQualified = true;
    return p;
}
// A refused edit stops after the prior read: nothing was written.
void refusedAfterPrior(const Tl::SettingsContext& s, Tl::SettingsCheck check) {
    assert(s.state == ActionState::FAILED && s.outcome == ActionOutcome::REPLY_ERROR && s.check == check);
    assert(s.priorKnown && !s.readbackKnown && Tl::settingsEffect(s) == Tl::SettingsEffect::NOT_WRITTEN);
    for (uint8_t i = 0; i < s.attempts; ++i) assert(s.steps[i].function == 3);
}

void ioDomains() {
    // Sparse input map: 0..6 and 9..17 on DI0..DI4 only; 7, 8 and 18+ are refused.
    for (unsigned f = 0; f < 32; ++f)
        assert(static_cast<bool>(Tl::checkSettings(inputs(0, {0, 0, 0, static_cast<uint8_t>(f), 0}))) ==
               (f <= 6 || (f >= 9 && f <= 17)));
    // DI5/DI6 and the other printed mask bits are no ports.
    assert(Tl::checkSettings(inputs(0x1F, {1, 2, 3, 0, 0})));
    for (uint8_t bit : {0x20, 0x40, 0x80}) assert(!Tl::checkSettings(inputs(bit, {1, 2, 3, 0, 0})));
    // No function (0) may repeat; another function may not.
    assert(Tl::checkSettings(inputs(0, {0, 0, 0, 0, 0})) && !Tl::checkSettings(inputs(0, {2, 2, 0, 0, 0})));
    assert(!Tl::checkSettings(inputs(0, {12, 0, 0, 0, 12})));
    // Output host whitelist 0..5, 9, 10; DO2 polarity or force bit 2 is refused.
    for (unsigned f = 0; f < 32; ++f)
        assert(static_cast<bool>(Tl::checkSettings(outputs(0, static_cast<uint8_t>(f), 0, 0))) ==
               (f <= 5 || f == 9 || f == 10));
    assert(!Tl::checkSettings(outputs(4, 1, 0, 0)) && !Tl::checkSettings(outputs(0, 9, 10, 4)));
    assert(!Tl::checkSettings(outputs(0, 9, 9, 0)) && Tl::checkSettings(outputs(3, 0, 0, 0)));
    // A force bit needs its function (9 or 10) on either output of the same candidate.
    assert(!Tl::checkSettings(outputs(0, 1, 0, 1)) && Tl::checkSettings(outputs(0, 9, 0, 1)));
    assert(Tl::checkSettings(outputs(0, 0, 9, 1)) && !Tl::checkSettings(outputs(0, 9, 0, 2)));
    assert(Tl::checkSettings(outputs(0, 10, 9, 3)));
    // Filter 0..1024 and subdivision 400..51200.
    Tl::SettingsCandidate filter;
    filter.kind = Tl::SettingsKind::INPUT_FILTER; filter.inputFilter = 1024;
    assert(Tl::checkSettings(filter));
    filter.inputFilter = 1025; assert(!Tl::checkSettings(filter));
    assert(Tl::checkSettings(direction(false, 400)) && Tl::checkSettings(direction(true, 51200)));
    assert(!Tl::checkSettings(direction(false, 399)) && !Tl::checkSettings(direction(false, 51201)));
    auto slotted = direction(false, 1000); slotted.slot = 1; assert(!Tl::checkSettings(slotted));
    // Factory words have no write class: no setter can reach them.
    uint8_t bytes[Tl::MAX_REQUEST_LEN];
    for (uint16_t reg = 0x0100; reg <= 0x0119; ++reg)
        for (auto kind : {Tl::SingleWrite::SETTING, Tl::SingleWrite::OUTPUT, Tl::SingleWrite::COMMISSIONING})
            assert(!Tl::buildWriteSingleRegister({1, reg, 1, kind}, bytes, sizeof(bytes)));
    // The force word is an output write 0..3, not a setting.
    assert(!Tl::buildWriteSingleRegister({1, 0x001F, 1, Tl::SingleWrite::SETTING}, bytes, sizeof(bytes)));
    assert(!Tl::buildWriteSingleRegister({1, 0x001F, 4, Tl::SingleWrite::OUTPUT}, bytes, sizeof(bytes)));
    assert(Tl::buildWriteSingleRegister({1, 0x001F, 3, Tl::SingleWrite::OUTPUT}, bytes, sizeof(bytes)));
}

void inputEdits() {
    // One window 0x0010/6; only the changed function word is written; stored bits 5..7 stay.
    auto c = inputs(0, {1, 2, 3, 14, 0});
    Tl::SettingsContext s;
    assert(Tl::prepareSettings(s, c, ioFacts(c), 2, 10, DEADLINE));
    std::vector<uint8_t> functions;
    runEdit(s, {{0x00E0, 1, 2, 3, 0, 0}}, &functions);
    assert((functions == std::vector<uint8_t>{3, 6, 3}) && s.steps[0].reg == 0x0010 && s.steps[0].count == 6);
    assert(s.steps[1].reg == 0x0014 && s.steps[1].value == 14 && s.fields[0].desired[0] == 0x00E0);
    assert(s.state == ActionState::SUCCEEDED && s.check == Tl::SettingsCheck::NONE);
    assert(Tl::settingsEffect(s) == Tl::SettingsEffect::VERIFIED && !Tl::referenceMayHaveChanged(s));
    Tl::InputSettings value;
    assert(Tl::getInputSettings(s, value) && value.normallyClosed == 0 &&
           value.functions[3] == Tl::InputFunction::SELECT_0 && value.functions[4] == Tl::InputFunction::UNASSIGNED);
    // A contact change on an unprotected, non-start input writes the merged word.
    c = inputs(0x08, {1, 2, 3, 14, 0});
    assert(Tl::prepareSettings(s, c, ioFacts(c), 2, 10, DEADLINE));
    runEdit(s, {{0x00E0, 1, 2, 3, 14, 0}});
    assert(s.state == ActionState::SUCCEEDED && s.steps[1].reg == 0x0010 && s.steps[1].value == 0x00E8);
    // Polarity is no trigger: a contact change on a JOG, home or path start input is refused,
    // even when a protected change is declared.
    for (uint8_t start : {9, 10, 11, 12, 13}) {
        c = inputs(0x10, {1, 2, 3, 0, start});
        assert(Tl::prepareSettings(s, c, ioFacts(c, true), 2, 10, DEADLINE));
        runEdit(s, {{0, 1, 2, 3, 0, start}});
        refusedAfterPrior(s, Tl::SettingsCheck::TRIGGER_POLARITY);
        assert(s.status.detail == static_cast<int32_t>(MoveError::READINESS) && !Tl::getInputSettings(s, value));
    }
    // The same holds when the start function is only in the stored word or only in the candidate.
    c = inputs(0x10, {1, 2, 3, 0, 0});
    assert(Tl::prepareSettings(s, c, ioFacts(c, true), 2, 10, DEADLINE));
    runEdit(s, {{0, 1, 2, 3, 0, 11}});
    refusedAfterPrior(s, Tl::SettingsCheck::TRIGGER_POLARITY);
    c = inputs(0x10, {1, 2, 3, 0, 9});
    assert(Tl::prepareSettings(s, c, ioFacts(c, true), 2, 10, DEADLINE));
    runEdit(s, {{0, 1, 2, 3, 0, 0}});
    refusedAfterPrior(s, Tl::SettingsCheck::TRIGGER_POLARITY);
    // A start function assigned without a contact change is an ordinary edit.
    assert(Tl::prepareSettings(s, c, ioFacts(c), 2, 10, DEADLINE));
    runEdit(s, {{0x10, 1, 2, 3, 0, 0}});
    assert(s.state == ActionState::SUCCEEDED);
    // Origin, limits, release and stops are never removed, moved or inverted silently.
    for (const auto& prior : std::vector<std::vector<uint16_t>>{{0, 1, 2, 3, 0, 0}, {0, 0, 2, 3, 0, 6}, {0, 0, 0, 0, 4, 5}}) {
        for (const auto& candidate : {inputs(0, {0, 0, 0, 0, 0}), inputs(0x1F, {1, 2, 3, 0, 0}), inputs(0, {0, 0, 0, 5, 4})}) {
            assert(Tl::prepareSettings(s, candidate, ioFacts(candidate), 2, 10, DEADLINE));
            runEdit(s, {prior});
            const bool same = std::equal(prior.begin(), prior.end(), std::vector<uint16_t>{
                candidate.inputs.normallyClosed, static_cast<uint16_t>(candidate.inputs.functions[0]),
                static_cast<uint16_t>(candidate.inputs.functions[1]), static_cast<uint16_t>(candidate.inputs.functions[2]),
                static_cast<uint16_t>(candidate.inputs.functions[3]), static_cast<uint16_t>(candidate.inputs.functions[4])}.begin());
            if (same) assert(s.state == ActionState::SUCCEEDED && Tl::settingsEffect(s) == Tl::SettingsEffect::UNCHANGED);
            else refusedAfterPrior(s, Tl::SettingsCheck::PROTECTED_CHANGE);
        }
    }
    // A declared protected change proceeds; 0 is the documented no-function value, not a wiring claim.
    c = inputs(0, {0, 0, 0, 0, 0});
    assert(Tl::prepareSettings(s, c, ioFacts(c, true), 2, 10, DEADLINE) && s.protectedChange);
    runEdit(s, {{0, 1, 2, 3, 0, 0}});
    assert(s.state == ActionState::SUCCEEDED && s.attempts == 5 && Tl::getInputSettings(s, value));
    for (auto f : value.functions) assert(f == Tl::InputFunction::UNASSIGNED);
    // Stale configuration generation, a different inhibited candidate or a short inhibition is refused before TX.
    c = inputs(0, {1, 2, 3, 14, 0});
    auto p = ioFacts(c); p.inhibition.binding.configurationGeneration = 2;
    assert(!Tl::prepareSettings(s, c, p, 3, 10, DEADLINE));
    p = ioFacts(c); p.state.binding.configurationGeneration = 4;
    assert(!Tl::prepareSettings(s, c, p, 3, 10, DEADLINE));
    p = ioFacts(c); p.inhibition.candidate = inputs(0, {1, 2, 3, 15, 0});
    assert(!Tl::prepareSettings(s, c, p, 3, 10, DEADLINE));
    p = ioFacts(c); p.inhibition.untilUs = DEADLINE - 1;
    assert(!Tl::prepareSettings(s, c, p, 3, 10, DEADLINE) && s.operationId == 2);
    // A readback that differs from the written word is reported with the acknowledged write.
    assert(Tl::prepareSettings(s, c, ioFacts(c), 2, 10, DEADLINE));
    consume(s, reply({0, 1, 2, 3, 0, 0}));
    consume(s, echo(next(s)));
    consume(s, reply({0, 1, 2, 3, 15, 0}));
    assert(s.state == ActionState::FAILED && s.readbackKnown && Tl::settingsEffect(s) == Tl::SettingsEffect::WRITTEN);
    assert(s.status.detail == static_cast<int32_t>(MoveError::STALE_CONFIGURATION) && !Tl::getInputSettings(s, value));
    // Read-only: masked contact bits; a stored unreviewed function is not published.
    Tl::SettingsContext read;
    assert(Tl::prepareSettingsRead(read, binding(), Tl::SettingsKind::INPUTS, 0, 2, 10, DEADLINE));
    consume(read, reply({0x00E3, 1, 2, 3, 0, 0}));
    assert(Tl::getInputSettings(read, value) && value.normallyClosed == 3 && read.attempts == 1);
    assert(Tl::prepareSettingsRead(read, binding(), Tl::SettingsKind::INPUTS, 0, 2, 10, DEADLINE));
    consume(read, reply({0, 1, 2, 3, 7, 0}));
    assert(read.state == ActionState::SUCCEEDED && !Tl::getInputSettings(read, value));
    // Filter: one word, written raw.
    Tl::SettingsCandidate filter;
    filter.kind = Tl::SettingsKind::INPUT_FILTER; filter.inputFilter = 1024;
    assert(Tl::prepareSettings(s, filter, ioFacts(filter), 2, 10, DEADLINE));
    functions.clear();
    runEdit(s, {{2}}, &functions);
    uint16_t coefficient = 0;
    assert((functions == std::vector<uint8_t>{3, 6, 3}) && s.steps[1].reg == 0x001A && s.steps[1].value == 1024);
    assert(Tl::getInputFilter(s, coefficient) && coefficient == 1024);
    assert(Tl::prepareSettingsRead(read, binding(), Tl::SettingsKind::INPUT_FILTER, 0, 2, 10, DEADLINE));
    consume(read, reply({1025}));
    assert(read.state == ActionState::SUCCEEDED && !Tl::getInputFilter(read, coefficient));
}

void outputEdits() {
    // Outputs need a qualified-load declaration before TX.
    auto c = outputs(0, 1, 10, 2);
    Tl::SettingsContext s;
    auto p = ioFacts(c); p.outputLoadsQualified = false;
    assert(!Tl::prepareSettings(s, c, p, 2, 10, DEADLINE));
    // Windows 0x001B/3 and 0x001F/1 (0x001E is a gap); the function is written before the force word.
    assert(Tl::prepareSettings(s, c, ioFacts(c), 2, 10, DEADLINE));
    std::vector<uint8_t> functions;
    runEdit(s, {{0, 1, 0}, {0}}, &functions);
    assert((functions == std::vector<uint8_t>{3, 3, 6, 6, 3, 3}));
    assert(s.steps[0].reg == 0x001B && s.steps[0].count == 3 && s.steps[1].reg == 0x001F && s.steps[1].count == 1);
    assert(s.steps[2].reg == 0x001D && s.steps[2].value == 10 && s.steps[3].reg == 0x001F && s.steps[3].value == 2);
    Tl::OutputSettings value;
    assert(Tl::getOutputSettings(s, value) && value.forced == 2 && value.functions[1] == Tl::OutputFunction::FORCED_2);
    // A brake output is never reassigned or inverted silently.
    for (const auto& candidate : {outputs(0, 1, 0, 0), outputs(2, 1, 5, 0)}) {
        assert(Tl::prepareSettings(s, candidate, ioFacts(candidate), 2, 10, DEADLINE));
        runEdit(s, {{0, 1, 5}, {0}});
        refusedAfterPrior(s, Tl::SettingsCheck::PROTECTED_CHANGE);
        assert(Tl::prepareSettings(s, candidate, ioFacts(candidate, true), 2, 10, DEADLINE));
        runEdit(s, {{0, 1, 5}, {0}});
        assert(s.state == ActionState::SUCCEEDED && Tl::settingsEffect(s) == Tl::SettingsEffect::VERIFIED);
    }
    // Stored polarity bit 2 is kept in the written word.
    c = outputs(1, 1, 0, 0);
    assert(Tl::prepareSettings(s, c, ioFacts(c), 2, 10, DEADLINE));
    runEdit(s, {{4, 1, 0}, {0}});
    assert(s.state == ActionState::SUCCEEDED && s.steps[2].reg == 0x001B && s.steps[2].value == 5);
    assert(Tl::getOutputSettings(s, value) && value.normallyClosed == 1);
    // A stored force bit 2 is kept, but a write above 3 is refused before any write.
    c = outputs(0, 9, 0, 1);
    assert(Tl::prepareSettings(s, c, ioFacts(c), 2, 10, DEADLINE));
    runEdit(s, {{0, 9, 0}, {4}});
    refusedAfterPrior(s, Tl::SettingsCheck::RESERVED_BITS);
    assert(s.status.detail == static_cast<int32_t>(MoveError::INVALID_REQUEST));
    c = outputs(0, 9, 0, 0);
    assert(Tl::prepareSettings(s, c, ioFacts(c), 2, 10, DEADLINE));
    runEdit(s, {{0, 9, 0}, {4}});
    assert(s.state == ActionState::SUCCEEDED && Tl::settingsEffect(s) == Tl::SettingsEffect::UNCHANGED);
    assert(!Tl::getOutputSettings(s, value));
    // A rejected force write after an acknowledged function write is a partial edit.
    c = outputs(0, 1, 10, 2);
    assert(Tl::prepareSettings(s, c, ioFacts(c), 2, 10, DEADLINE));
    consume(s, reply({0, 1, 0}));
    consume(s, reply({0}));
    consume(s, echo(next(s)));
    consume(s, frame({1, 0x86, 3}));
    assert(s.state == ActionState::FAILED && s.fields[2].execution == ActionExecution::ACKNOWLEDGED);
    assert(s.fields[3].execution == ActionExecution::REJECTED && Tl::settingsEffect(s) == Tl::SettingsEffect::PARTIAL);
    assert(!Tl::getOutputSettings(s, value));
}

void directionScale() {
    // One window 0x0022/2; only the changed word is written.
    auto c = direction(true, 1000);
    Tl::SettingsContext s;
    assert(Tl::prepareSettings(s, c, ioFacts(c), 2, 10, DEADLINE));
    std::vector<uint8_t> functions;
    runEdit(s, {{0, 1000}}, &functions);
    assert((functions == std::vector<uint8_t>{3, 6, 3}) && s.steps[0].reg == 0x0022 && s.steps[0].count == 2);
    assert(s.steps[1].reg == 0x0022 && s.steps[1].value == 1);
    Tl::DirectionScale value;
    assert(Tl::getDirectionScale(s, value) && value.reversed && value.subdivision == 1000);
    // Any acknowledged or unknown write may move the reference; an unchanged edit or a read does not.
    assert(Tl::referenceMayHaveChanged(s));
    assert(Tl::prepareSettings(s, c, ioFacts(c), 2, 10, DEADLINE));
    runEdit(s, {{1, 1000}});
    assert(s.state == ActionState::SUCCEEDED && !Tl::referenceMayHaveChanged(s));
    c = direction(false, 51200);
    assert(Tl::prepareSettings(s, c, ioFacts(c), 2, 10, DEADLINE));
    consume(s, reply({0, 1000}));
    auto w = next(s);
    auto bytes = echo(w);
    auto r = event(s, bytes, w.length);
    r.wire.responseConfirmed = false;
    assert(Tl::advanceSettings(s, r, r.wire.transport.latestUs));
    assert(s.fields[1].execution == ActionExecution::UNKNOWN && Tl::referenceMayHaveChanged(s));
    assert(!Tl::getDirectionScale(s, value));
    Tl::SettingsContext read;
    assert(Tl::prepareSettingsRead(read, binding(), Tl::SettingsKind::DIRECTION_SCALE, 0, 2, 10, DEADLINE));
    consume(read, reply({1, 51200}));
    assert(Tl::getDirectionScale(read, value) && value.reversed && value.subdivision == 51200);
    assert(!Tl::referenceMayHaveChanged(read));
    for (const auto& stored : std::vector<std::vector<uint16_t>>{{2, 1000}, {0, 399}, {0, 51201}}) {
        assert(Tl::prepareSettingsRead(read, binding(), Tl::SettingsKind::DIRECTION_SCALE, 0, 2, 10, DEADLINE));
        consume(read, reply(stored));
        assert(read.state == ActionState::SUCCEEDED && !Tl::getDirectionScale(read, value));
    }
    // Other kinds never report a reference change.
    auto limitsEdit = limits(5, -5);
    assert(Tl::prepareSettings(s, limitsEdit, facts(limitsEdit), 2, 10, DEADLINE));
    runEdit(s, {{0, 0, 0, 0}, {0, 0}});
    assert(s.state == ActionState::SUCCEEDED && !Tl::referenceMayHaveChanged(s));
}
} // namespace

int main() {
    boundariesAndDomains();
    signedExtremesAndVerifiedEdit();
    policyEncoding();
    prerequisites();
    partialOutcomes();
    revocation();
    arming();
    homingSettings();
    softLimits();
    ioDomains();
    inputEdits();
    outputEdits();
    directionScale();
    return 0;
}
