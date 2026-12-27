// SPDX-License-Identifier: MIT
#include <MotorControlRS/profiles/ess_rs/Velocity.h>
#include "ActionEvidenceChecks.h"
#include "TestCrc.h"
#include <cassert>
#include <cstring>
#include <cmath>
#include <limits>
#include <vector>
using namespace MotorControlRS;
namespace Ess = MotorControlRS::ESS_RS;
namespace {
template<class T> struct Saved {
    unsigned char bytes[sizeof(T)];
    explicit Saved(const T& value) { std::memcpy(bytes, &value, sizeof(value)); }
    void check(const T& value) const { assert(std::memcmp(bytes, &value, sizeof(value)) == 0); }
};
using TestCrc::appendCrc;
AxisConfig axis() {
    AxisConfig a; a.target.id = 3; a.target.address = 1; a.target.generation = 4; a.generation = 7; return a;
}
VelocityRequest request(int64_t rpm = 60) {
    VelocityRequest r; r.value = Rational(rpm); r.configurationGeneration = 7;
    r.ramp = VelocityRamp::VERIFIED_CONFIGURED; r.durationUs = 1000;
    r.stop.behavior = StopBehavior::CONFIGURED_DECELERATION; return r;
}
Ess::VelocityPrerequisites prerequisites() {
    Ess::VelocityPrerequisites p; p.target = axis().target; p.configurationGeneration = 7;
    p.nativeRpmVerified = p.configuredRampVerified = p.serialInputsPermit = p.readinessQualified = true;
    p.accelerationTime = p.decelerationTime = 100;
    p.observedUs = 80; p.maximumAgeUs = 2000; p.rawMotion = 1; return p;
}
ActionOptions options() { ActionOptions o; o.pollIntervalUs = 100; o.maxPolls = 10; return o; } // Exactly covers request()'s 1000 us.
Ess::VelocityContext velocity() {
    Ess::VelocityContext c;
    assert(Ess::prepareVelocity(c, axis(), 12, request(), prerequisites(), 100, 10000, options())); return c;
}
ActionEvent local(const Ess::VelocityContext& c, ReadEventKind kind) {
    ActionEvent e; e.transport.target = c.phase == Ess::VelocityPhase::STOPPING ? c.stop.target : c.target;
    e.transport.operationId = c.operationId;
    e.transport.step = c.step; e.transport.kind = kind; return e;
}
std::vector<uint8_t> reply(const Ess::VelocityContext& c, uint16_t flags = 4, uint16_t alarm = 0) {
    std::vector<uint8_t> b;
    if (c.phase == Ess::VelocityPhase::STAGING) b = {1, 16, 0, 0x1d, 0, 3};
    else if (c.phase == Ess::VelocityPhase::TRIGGER) b = {1, 6, 0, 0x27, 0, 2};
    else if (c.phase == Ess::VelocityPhase::STOPPING && c.stop.step == 0)
        b = {1, 6, 0, 0x27, static_cast<uint8_t>(c.stop.value >> 8), static_cast<uint8_t>(c.stop.value)};
    else b = {1, 3, 4, static_cast<uint8_t>(alarm >> 8), static_cast<uint8_t>(alarm),
        static_cast<uint8_t>(flags >> 8), static_cast<uint8_t>(flags)};
    appendCrc(b); return b;
}
ActionEvent frame(const Ess::VelocityContext& c, const std::vector<uint8_t>& bytes, uint64_t at) {
    auto e = local(c, ReadEventKind::FRAME); e.transport.frame = bytes.data(); e.transport.length = bytes.size();
    e.transport.txAccepted = c.phase == Ess::VelocityPhase::STAGING ? 15 : 8;
    e.transport.qualified = e.responseConfirmed = e.txComplete = true;
    e.transport.earliestUs = at; e.transport.latestUs = at + 10; return e;
}
void consume(Ess::VelocityContext& c, uint16_t flags = 4, uint16_t alarm = 0) {
    const auto bytes = reply(c, flags, alarm); const uint64_t at = c.eligibleUs + 20;
    assert(Ess::advanceVelocity(c, frame(c, bytes, at), at + 20));
}
void trigger(Ess::VelocityContext& c) { consume(c); consume(c); assert(c.phase == Ess::VelocityPhase::OBSERVING); }
void noWork(const Ess::VelocityContext& c) {
    Ess::PreparedVelocity p; assert(Ess::nextVelocity(c, c.servicedUs, p));
    assert(p.kind == Ess::ActionWork::DONE && p.length == 0);
}
void testGoldenFramesCommonParityAndFiniteStop() {
    auto c = velocity(); Ess::PreparedVelocity p;
    assert(Ess::nextVelocity(c, 100, p));
    const uint8_t golden[] = {1,16,0,0x1d,0,3,6,0,60,0,100,0,100,0x66,0xde};
    assert(p.length == sizeof(golden) && p.function == 16 && p.reg == 0x1d && p.count == 3 && p.write && !p.urgent);
    assert(std::memcmp(p.bytes, golden, sizeof(golden)) == 0);
    Ess::VelocityContext common;
    assert(MotorControlRS::prepareVelocity(common, axis(), 12, request(), prerequisites(), 100, 10000, options()));
    Ess::PreparedVelocity repeated; assert(Ess::nextVelocity(common, 100, repeated));
    assert(repeated.length == p.length && std::memcmp(p.bytes, repeated.bytes, p.length) == 0);
    consume(c); assert(c.stagingApplied && !c.needsStop);
    assert(Ess::nextVelocity(c, c.servicedUs, p) && p.value == 2 && p.reg == 0x27 && p.length == 8);
    consume(c); assert(c.execution == ActionExecution::ACKNOWLEDGED && c.needsStop);
    assert(Ess::nextVelocity(c, c.servicedUs, p) && p.kind == Ess::ActionWork::WAIT && !p.length);
    consume(c, 1); assert(!c.runningObserved && c.state == ActionState::ACTIVE); // Old arrival is not activity.
    consume(c, 0x8004); assert(c.runningObserved && c.rawMotion == 0x8004);
    const auto activity = c.activityEvidence;
    assert(Ess::serviceVelocity(c, c.stopDueUs));
    assert(c.phase == Ess::VelocityPhase::STOPPING && !c.serviceMissed);
    assert(Ess::nextVelocity(c, c.servicedUs, p) && p.urgent && p.value == 0x100 && p.count == 1 && p.deadlineUs == 10000);
    consume(c); assert(c.stop.execution == ActionExecution::ACKNOWLEDGED && c.needsStop);
    assert(Ess::nextVelocity(c, c.eligibleUs, p) && !p.write && !p.urgent && p.reg == 6 && p.count == 2);
    consume(c, 1); assert(c.state == ActionState::SUCCEEDED && !c.needsStop);
    assert(c.completion == ActionCompletion::OBSERVED && c.stop.completion == ActionCompletion::OBSERVED);
    assert(!c.uncertain && c.activityEvidence.latestUs == activity.latestUs && c.stopDueUs == 1100 && c.deadlineUs == 10000);
    noWork(c);
}
void testRejectedParametersUnchanged() {
    auto output = velocity();
    for (unsigned bad = 0; bad < 29; ++bad) {
        auto a = axis(); auto r = request(); auto p = prerequisites(); auto o = options();
        uint64_t now = 100, deadline = 10000; uint32_t id = 12;
        switch (bad) {
        case 0: a.target.address = 248; break;
        case 1: id = 0; break;
        case 2: deadline = now; break;
        case 3: r.durationUs = 0; break;
        case 4: r.durationUs = 9900; break;
        case 5: o.maxPolls = 65; break;
        case 6: o.pollIntervalUs = 0; break;
        case 7: ++p.target.generation; break;
        case 8: ++p.target.id; break;
        case 9: ++p.target.address; break;
        case 10: ++p.configurationGeneration; break;
        case 11: ++r.configurationGeneration; break;
        case 12: r.ramp = VelocityRamp::UNSPECIFIED; break;
        case 13: p.configuredRampVerified = false; break;
        case 14: p.accelerationTime = 2001; break;
        case 15: p.decelerationTime = 2001; break;
        case 16: p.nativeRpmVerified = false; break;
        case 17: p.serialInputsPermit = false; break;
        case 18: p.readinessQualified = false; break;
        case 19: p.observedUs = 101; break;
        case 20: p.maximumAgeUs = 20; break;
        case 21: p.rawAlarm = 1; break;
        case 22: p.rawMotion = 4; break;
        case 23: p.minimumRpm = -3001; break;
        case 24: p.maximumRpm = 3001; break;
        case 25: r.value = Rational(0); break;
        case 26: r.stop.behavior = StopBehavior::UNSPECIFIED; break;
        case 27: r.stop.deviceQueue = DeviceQueue::DISCARD; break;
        case 28: r.jerk = std::numeric_limits<double>::quiet_NaN(); break;
        }
        const Saved<Ess::VelocityContext> saved(output);
        assert(!Ess::prepareVelocity(output, a, id, r, p, now, deadline, o)); saved.check(output);
    }
    for (uint16_t flags : {8, 16, 32, 64}) {
        auto p = prerequisites(); p.rawMotion = flags;
        const Saved<Ess::VelocityContext> saved(output);
        assert(!Ess::prepareVelocity(output, axis(), 12, request(), p, 100, 10000)); saved.check(output);
    }
    for (unsigned policy = 0; policy < 3; ++policy) {
        auto r = request();
        if (policy == 0) r.jerk = 1;
        else if (policy == 1) r.blending = true;
        else r.liveUpdate = true;
        const Saved<Ess::VelocityContext> saved(output);
        const auto status = Ess::prepareVelocity(output, axis(), 12, r, prerequisites(), 100, 10000);
        assert(!status && status.code == Err::UNSUPPORTED); saved.check(output);
    }
    // Acceleration values belong to the ACCELERATION policy only.
    for (bool deceleration : {false, true}) {
        auto r = request(); (deceleration ? r.deceleration : r.acceleration) = 1;
        const Saved<Ess::VelocityContext> saved(output);
        const auto status = Ess::prepareVelocity(output, axis(), 12, r, prerequisites(), 100, 10000);
        assert(!status && status.detail == static_cast<int32_t>(VelocityError::INVALID_REQUEST)); saved.check(output);
    }
}
VelocityRequest accelerated(int64_t rpm, double acceleration, double deceleration) {
    auto r = request(rpm); r.ramp = VelocityRamp::ACCELERATION;
    r.acceleration = acceleration; r.deceleration = deceleration;
    r.accelerationUnit = r.decelerationUnit = AccelerationUnit(PositionUnit::TURNS, TimeUnit::MINUTE, TimeUnit::SECOND);
    return r;
}
Ess::VelocityPrerequisites rampTime() {
    auto p = prerequisites(); p.configuredRampVerified = false; p.accelerationTime = p.decelerationTime = 0;
    p.rampTimeVerified = p.negativeTwosComplementVerified = true; return p;
}
void testAccelerationRampWords() {
    // 60 rpm at 600 rpm/s takes 100 ms; at 60 rpm/s 1000 ms. The words are the
    // camera-measured times from standstill to the commanded speed.
    Ess::VelocityContext c;
    assert(Ess::prepareVelocity(c, axis(), 12, accelerated(60, 600, 60), rampTime(), 100, 10000, options()));
    assert(c.words[0] == 60 && c.words[1] == 100 && c.words[2] == 1000);
    assert(c.requestedRampMs[0] == 100 && c.requestedRampMs[1] == 1000);
    Ess::PreparedVelocity p; assert(Ess::nextVelocity(c, 100, p));
    const uint8_t words[] = {1,16,0,0x1d,0,3,6,0,60,0,100,0x03,0xe8};
    assert(p.length == 15 && std::memcmp(p.bytes, words, sizeof(words)) == 0);
    // Negative speed uses its magnitude; configured words are ignored.
    auto pre = rampTime(); pre.accelerationTime = pre.decelerationTime = 2001;
    assert(Ess::prepareVelocity(c, axis(), 12, accelerated(-300, 1500, 150), pre, 100, 10000, options()));
    assert(c.words[0] == static_cast<uint16_t>(-300) && c.words[1] == 200 && c.words[2] == 2000);
    // The word follows the rounded speed: 61 rpm (60.6 nearest) at 610 rpm/s is 100 ms.
    auto r = accelerated(0, 610, 610); r.value = Rational(303, 5); r.rounding = Rounding::NEAREST;
    r.maximumQuantizationErrorRpm = 0.5;
    assert(Ess::prepareVelocity(c, axis(), 12, r, rampTime(), 100, 10000, options()) && c.words[1] == 100);
    // Rounding: 60 rpm at 7 rpm/s is 8571.43 ms (out of range); at 700 rpm/s 85.714 ms.
    const uint16_t expected[] = {0, 86, 85, 85, 86};
    for (unsigned mode = 0; mode < 5; ++mode) {
        r = accelerated(60, 700, 60); r.rampRounding = static_cast<Rounding>(mode);
        const Saved<Ess::VelocityContext> saved(c);
        const auto status = Ess::prepareVelocity(c, axis(), 12, r, rampTime(), 100, 10000, options());
        if (!mode) { assert(!status && status.detail == static_cast<int32_t>(VelocityError::INVALID_REQUEST)); saved.check(c); continue; }
        assert(status && c.words[1] == expected[mode] && std::fabs(c.requestedRampMs[0] - 600.0 / 7) < 1e-9);
    }
    // Range: 1..2000 ms. 0.4 ms rounds to 0; 2000.4 to 2000; 2001 refuses.
    const struct { double ms; uint16_t word; } range[] = {{0.4, 0}, {0.6, 1}, {2000.4, 2000}, {2001, 0}};
    for (const auto& item : range) {
        r = accelerated(60, 60 * 1000 / item.ms, 60); r.rampRounding = Rounding::NEAREST;
        const Saved<Ess::VelocityContext> saved(c);
        const auto status = Ess::prepareVelocity(c, axis(), 12, r, rampTime(), 100, 10000, options());
        assert(bool(status) == (item.word != 0));
        if (item.word) assert(c.words[1] == item.word); else saved.check(c);
    }
    // Frames: motor deg/s2 and steps/s2 need their scales; load applies the gear.
    auto a = axis();
    r = accelerated(60, 3600, 3600); r.frame = CoordinateFrame::MOTOR;
    r.accelerationUnit = r.decelerationUnit = AccelerationUnit(PositionUnit::DEGREES);
    assert(Ess::prepareVelocity(c, a, 12, r, rampTime(), 100, 10000, options()) && c.words[1] == 100);
    r.accelerationUnit = AccelerationUnit(PositionUnit::STEPS);
    r.acceleration = 10000; // 10 turns/s2 = 600 rpm/s once the command scale is known.
    assert(!Ess::prepareVelocity(c, a, 12, r, rampTime(), 100, 10000, options()));
    a.units.commandStepsPerMotorTurn = UnitScale(1000,1,ScaleSource::QUALIFIED);
    assert(Ess::prepareVelocity(c, a, 12, r, rampTime(), 100, 10000, options()) && c.words[1] == 100);
    a.units.commandPolarity = -1; // Polarity does not make an acceleration negative.
    assert(Ess::prepareVelocity(c, a, 12, r, rampTime(), 100, 10000, options()) && c.words[1] == 100);
    a = axis(); a.units.motorTurnsPerLoadTurn = UnitScale(3,2,ScaleSource::QUALIFIED);
    r = accelerated(40, 400, 400); r.frame = CoordinateFrame::LOAD; // 60 motor rpm at 600 motor rpm/s.
    assert(Ess::prepareVelocity(c, a, 12, r, rampTime(), 100, 10000, options()));
    assert(c.words[0] == 60 && c.words[1] == 100 && c.words[2] == 100);
    r = accelerated(60, 6, 6); r.accelerationUnit = r.decelerationUnit =
        AccelerationUnit(PositionUnit::TURNS, TimeUnit::MINUTE, TimeUnit::MILLISECOND); // 6000 rpm/s.
    assert(Ess::prepareVelocity(c, axis(), 12, r, rampTime(), 100, 10000, options()) && c.words[1] == 10);
    r.accelerationUnit = r.decelerationUnit = AccelerationUnit(PositionUnit::TURNS, TimeUnit::MINUTE, TimeUnit::MINUTE);
    r.acceleration = r.deceleration = 36000; // 600 rpm/s.
    assert(Ess::prepareVelocity(c, axis(), 12, r, rampTime(), 100, 10000, options()) && c.words[1] == 100);
    // Refusals before any context change.
    for (unsigned bad = 0; bad < 9; ++bad) {
        r = accelerated(60, 600, 600); auto q = rampTime(); auto b = axis();
        switch (bad) {
        case 0: q.rampTimeVerified = false; break;
        case 1: r.acceleration = 0; break;
        case 2: r.deceleration = 0; break;
        case 3: r.acceleration = std::numeric_limits<double>::infinity(); break;
        case 4: r.deceleration = -1; break;
        case 5: r.rampRounding = static_cast<Rounding>(5); break;
        case 6: r.accelerationUnit = AccelerationUnit(PositionUnit::DEGREES); break; // NATIVE needs rpm/s.
        case 7: r.decelerationUnit.accelerationTime = static_cast<TimeUnit>(3); break;
        case 8: r.frame = CoordinateFrame::LOAD; break; // No gear ratio known.
        }
        const Saved<Ess::VelocityContext> saved(c);
        const auto status = Ess::prepareVelocity(c, b, 12, r, q, 100, 10000, options());
        assert(!status); saved.check(c);
        if (!bad) assert(status.detail == static_cast<int32_t>(VelocityError::UNRESOLVED_RAMP));
    }
    // The pure helpers keep their outputs on error.
    uint16_t word = 77; double ms = 5;
    assert(!Ess::rampWord(0, 600, Rounding::NEAREST, word, ms) && word == 77 && ms == 5);
    assert(!Ess::rampWord(60, std::numeric_limits<double>::quiet_NaN(), Rounding::NEAREST, word, ms) && word == 77);
    assert(!Ess::rampWord(60, 1e-300, Rounding::NEAREST, word, ms) && word == 77);
    assert(Ess::rampWord(3000, 1500, Rounding::EXACT, word, ms) && word == 2000 && ms == 2000);
    // NEAREST ties to even: 12.5 ms -> 12, 13.5 ms -> 14.
    assert(Ess::rampWord(3, 240, Rounding::NEAREST, word, ms) && word == 12 && ms == 12.5);
    assert(Ess::rampWord(27, 2000, Rounding::NEAREST, word, ms) && word == 14 && ms == 13.5);
    assert(Ess::rampWord(3, 240, Rounding::CEIL, word, ms) && word == 13);
    double rate = 9;
    assert(!prepareVelocityAcceleration(request(), axis(), 0, AccelerationUnit(PositionUnit::TURNS, TimeUnit::MINUTE), rate) && rate == 9);
    assert(prepareVelocityAcceleration(request(), axis(), 2, AccelerationUnit(PositionUnit::TURNS, TimeUnit::MINUTE), rate) && rate == 2);
}
void testSignRangesAndLatchedSettings() {
    for (int64_t rpm : {-3000,-1,1,3000}) {
        auto p = prerequisites(); p.negativeTwosComplementVerified = true;
        auto r = request(rpm); Ess::VelocityContext c;
        assert(Ess::prepareVelocity(c, axis(), 12, r, p, 100, 10000));
        assert(c.prepared.nativeRpm == rpm && c.words[0] == static_cast<uint16_t>(rpm));
        p.accelerationTime = p.decelerationTime = 1999; p.target.address = 2;
        r.value = Rational(0); r.stop.behavior = StopBehavior::DIRECT;
        assert(c.words[1] == 100 && c.words[2] == 100 && c.prerequisites.target.address == 1);
        trigger(c); assert(Ess::serviceVelocity(c, c.stopDueUs));
        assert(c.stop.request.stop.behavior == StopBehavior::CONFIGURED_DECELERATION && c.request.value.numerator == rpm);
    }
    for (int64_t rpm : {int64_t(-3001),int64_t(3001),std::numeric_limits<int64_t>::min(),std::numeric_limits<int64_t>::max()}) {
        Ess::VelocityContext c; auto p = prerequisites(); p.negativeTwosComplementVerified = true;
        assert(!Ess::prepareVelocity(c, axis(), 12, request(rpm), p, 100, 10000));
    }
    Ess::VelocityContext c;
    auto status = Ess::prepareVelocity(c, axis(), 12, request(-1), prerequisites(), 100, 10000);
    assert(!status && status.detail == static_cast<int32_t>(VelocityError::UNRESOLVED_SIGN));
    status = Ess::prepareVelocity(c, axis(), 12, request(0), prerequisites(), 100, 10000);
    assert(!status && status.detail == static_cast<int32_t>(VelocityError::ZERO_SPEED));
    auto r = request(); r.value = Rational(12001, 4); r.rounding = Rounding::TOWARD_ZERO;
    r.maximumQuantizationErrorRpm = 1;
    assert(!Ess::prepareVelocity(c, axis(), 12, r, prerequisites(), 100, 10000)); // Requested above limit despite effective3000.
    // The outer bound can round back to the configured endpoint on addition.
    for (int sign : {-1, 1}) {
        auto p = prerequisites();
        p.negativeTwosComplementVerified = true;
        if (sign < 0) p.minimumRpm = -2985;
        else p.maximumRpm = 2985;
        r.frame = CoordinateFrame::MOTOR;
        r.unit = VelocityUnit(PositionUnit::RADIANS, TimeUnit::MINUTE);
        r.rounding = Rounding::NEAREST;
        r.approximate = true;
        r.maximumApproximationErrorRpm = r.maximumQuantizationErrorRpm = 1e-8;
        r.value = Rational(sign * 1875530814193080LL, 100000000000ULL);
        PreparedVelocityTarget target;
        assert(prepareVelocityTarget(r, axis(), target) && target.nativeRpm == sign * 2985);
        assert(target.approximationErrorBound > 2985 - sign * target.approximateRequestedRpm);
        const Saved<Ess::VelocityContext> saved(c);
        status = Ess::prepareVelocity(c, axis(), 12, r, p, 100, 10000);
        assert(!status && status.detail == static_cast<int32_t>(VelocityError::INVALID_REQUEST));
        saved.check(c);
        p.minimumRpm = -3000;
        p.maximumRpm = 3000;
        assert(Ess::prepareVelocity(c, axis(), 12, r, p, 100, 10000));
    }
}
void testFailuresAndLocalCancellation() {
    for (unsigned phase = 0; phase < 4; ++phase) {
        auto c = velocity();
        if (phase >= 1) consume(c);
        if (phase >= 2) consume(c);
        if (phase >= 3) assert(Ess::serviceVelocity(c, c.stopDueUs));
        auto cancel = local(c, ReadEventKind::CANCEL);
        assert(Ess::advanceVelocity(c, cancel, c.servicedUs));
        assert(c.state == ActionState::FAILED && c.outcome == ActionOutcome::CANCELLED);
        assert(c.needsStop == (phase >= 2)); noWork(c);
        const Saved<Ess::VelocityContext> saved(c);
        assert(!Ess::advanceVelocity(c, cancel, c.servicedUs)); saved.check(c);
    }
    for (unsigned failPhase = 0; failPhase < 3; ++failPhase) {
        auto c = velocity(); if (failPhase >= 1) consume(c); if (failPhase >= 2) consume(c);
        auto failure = local(c, ReadEventKind::TRANSPORT_FAILURE);
        failure.transport.txAccepted = c.phase == Ess::VelocityPhase::STAGING ? 3 : 8;
        failure.transport.executionUnknown = true;
        const uint8_t partialRx[] = {0x11, 0x22, 0x33};
        failure.transport.frame = partialRx; failure.transport.length = sizeof(partialRx);
        failure.transport.transportDetail = -12345;
        assert(Ess::advanceVelocity(c, failure, c.servicedUs + 1));
        checkActionTransportEvidence(c.failureEvidence, failure, failure.transport.step, c.servicedUs);
        assert(c.failureEvidence.frameError == Ess::FrameError::NONE);
        assert(c.failureEvidence.status.code == Err::ILLEGAL_VALUE);
        assert(c.failureEvidence.status.detail == static_cast<int32_t>(VelocityError::TRANSPORT_FAILURE));
        assert(std::strcmp(c.failureEvidence.status.msg, "velocity transport failed") == 0);
        assert(c.uncertain && c.outcome == ActionOutcome::TRANSPORT_ERROR);
        if (failPhase == 0) { assert(c.state == ActionState::FAILED && !c.needsStop); noWork(c); }
        else {
            assert(c.phase == Ess::VelocityPhase::STOPPING && c.needsStop && c.state == ActionState::ACTIVE);
            const auto originalStatus = c.status; const auto originalFailure = c.failureEvidence;
            const Saved<Ess::ActionEvidence> retainedFailure(c.failureEvidence);
            consume(c); consume(c, 1);
            retainedFailure.check(c.failureEvidence);
            assert(c.state == ActionState::FAILED && !c.needsStop && c.completion == ActionCompletion::OBSERVED);
            assert(c.status.detail == originalStatus.detail && c.failureEvidence.step == originalFailure.step);
            assert(c.execution == (failPhase == 1 ? ActionExecution::UNKNOWN : ActionExecution::ACKNOWLEDGED)); noWork(c);
        }
    }
    auto c = velocity(); trigger(c);
    assert(Ess::serviceVelocity(c, c.stopDueUs));
    auto failure = local(c, ReadEventKind::TRANSPORT_FAILURE); failure.transport.txAccepted = 8;
    failure.transport.executionUnknown = true;
    assert(Ess::advanceVelocity(c, failure, c.servicedUs + 1));
    assert(c.state == ActionState::FAILED && c.stop.execution == ActionExecution::UNKNOWN && c.needsStop); noWork(c);
}
void testCheckedRepliesAndEnvelopePreservation() {
    for (unsigned phase = 0; phase < 3; ++phase) {
        for (unsigned bad = 0; bad < 5; ++bad) {
            auto c = velocity(); if (phase > 0) consume(c); if (phase > 1) consume(c);
            auto b = reply(c); const uint64_t at = c.eligibleUs + 20;
            auto e = frame(c, b, at);
            if (bad == 0) b.back() ^= 1;
            else if (bad == 1) { b[0] = 2; b.resize(b.size()-2); appendCrc(b); }
            else if (bad == 2) { b[phase == 2 ? 2 : 5] ^= 1; b.resize(b.size()-2); appendCrc(b); }
            else if (bad == 3) e.responseConfirmed = false;
            else { e.transport.qualified = false; e.transport.earliestUs = e.transport.latestUs = 0; }
            e.transport.frame = b.data(); e.transport.length = b.size();
            assert(Ess::advanceVelocity(c, e, at + 20));
            checkActionTransportEvidence(c.failureEvidence, e, e.transport.step, at + 20);
            assert(c.state == ActionState::FAILED || c.phase == Ess::VelocityPhase::STOPPING);
            assert(c.completion == ActionCompletion::NOT_OBSERVED);
        }
    }
    auto c = velocity(); auto b = reply(c); auto e = frame(c, b, 120);
    for (unsigned bad = 0; bad < 7; ++bad) {
        auto malformed = e;
        if (bad == 0) ++malformed.transport.target.generation;
        if (bad == 1) ++malformed.transport.operationId;
        if (bad == 2) ++malformed.transport.step;
        if (bad == 3) malformed.transport.txAccepted = 16;
        if (bad == 4) malformed.txComplete = false;
        if (bad == 5) malformed.transport.latestUs = 141;
        if (bad == 6) malformed.transport.frame = nullptr;
        const Saved<Ess::VelocityContext> saved(c);
        assert(!Ess::advanceVelocity(c, malformed, 140)); saved.check(c);
    }
    assert(Ess::advanceVelocity(c, e, 140));
    checkActionTransportEvidence(c.stagingEvidence, e, 0, 140);
    const Saved<Ess::ActionEvidence> retained(c.stagingEvidence);
    b[0] = 99; retained.check(c.stagingEvidence);
    assert(c.stagingEvidence.raw[0] == 1); // transient frame copied
    // A documented checked trigger exception rejects start and does not request stop.
    b = {1,0x86,2}; appendCrc(b); e = frame(c, b, 160);
    assert(Ess::advanceVelocity(c, e, 180));
    assert(c.execution == ActionExecution::REJECTED && !c.needsStop && c.uncertain); noWork(c);
}
void testBorrowedAndOversizedEvidence() {
    auto c = velocity(); auto bytes = reply(c);
    std::memset(c.stagingEvidence.raw, 0xA5, sizeof(c.stagingEvidence.raw));
    std::memcpy(c.stagingEvidence.raw, bytes.data(), bytes.size());
    auto e = frame(c, bytes, 120); e.transport.frame = c.stagingEvidence.raw;
    e.transport.transportDetail = -12345; e.transport.executionUnknown = true;
    assert(Ess::advanceVelocity(c, e, 140));
    checkActionTransportEvidence(c.stagingEvidence, e, 0, 140);
    assert(std::memcmp(c.stagingEvidence.raw, bytes.data(), bytes.size()) == 0);
    assert(c.stagingEvidence.status && c.stagingEvidence.status.detail == 0);
    assert(!*c.stagingEvidence.status.msg);
    assert(c.stagingEvidence.frameError == Ess::FrameError::NONE);
    assert(c.setupExecution == ActionExecution::UNKNOWN && !c.stagingApplied); // K-02: uncertainty outranks the echo.
    c = velocity(); bytes = reply(c); bytes.resize(40, 0xA5); e = frame(c, bytes, 120);
    assert(Ess::advanceVelocity(c, e, 140));
    checkActionTransportEvidence(c.stagingEvidence, e, 0, 140);
    checkActionTransportEvidence(c.failureEvidence, e, 0, 140);
    assert(c.stagingEvidence.status.code == Err::FRAME_ERROR);
    assert(c.stagingEvidence.frameError == Ess::FrameError::LENGTH);
    assert(c.stagingEvidence.status.detail == static_cast<int32_t>(Ess::FrameError::LENGTH));
    assert(std::strcmp(c.stagingEvidence.status.msg, "reply does not match request") == 0);
    const Saved<Ess::ActionEvidence> retained(c.failureEvidence);
    std::memset(bytes.data(), 0xAA, bytes.size()); retained.check(c.failureEvidence);
}
void testDeadlinesActivityAndDelayedService() {
    auto c = velocity(); trigger(c); consume(c, 1);
    assert(Ess::serviceVelocity(c, c.stopDueUs)); consume(c); consume(c, 1);
    assert(c.state == ActionState::FAILED && !c.needsStop && c.completion == ActionCompletion::OBSERVED);
    assert(c.status.detail == static_cast<int32_t>(VelocityError::ACTIVITY_NOT_OBSERVED));
    c = velocity(); trigger(c); consume(c);
    assert(Ess::serviceVelocity(c, c.stopDueUs + 101));
    assert(c.serviceMissed && c.status.detail == static_cast<int32_t>(VelocityError::SERVICE_MISSED));
    consume(c); consume(c, 1); assert(c.state == ActionState::FAILED && !c.needsStop && c.stopDueUs == 1100);
    c = velocity(); trigger(c);
    assert(Ess::serviceVelocity(c, c.deadlineUs));
    assert(c.state == ActionState::FAILED && c.needsStop && c.execution == ActionExecution::ACKNOWLEDGED); noWork(c);
    for (unsigned stopAcknowledged = 0; stopAcknowledged < 2; ++stopAcknowledged) {
        c = velocity(); trigger(c); assert(Ess::serviceVelocity(c, c.stopDueUs));
        if (stopAcknowledged) consume(c);
        assert(Ess::serviceVelocity(c, c.deadlineUs));
        assert(c.state == ActionState::FAILED && c.needsStop && c.stop.state == ActionState::FAILED);
        assert(c.stop.outcome == ActionOutcome::DEADLINE && c.stop.completion == ActionCompletion::NOT_OBSERVED);
        assert(c.stop.execution == (stopAcknowledged ? ActionExecution::ACKNOWLEDGED : ActionExecution::NOT_TRANSMITTED));
    }
    // Captured on-time trigger ACK delivered after duration gets stop immediately,
    // never a fresh duration or new trigger.
    c = velocity(); consume(c); auto b = reply(c); auto e = frame(c, b, 160);
    assert(Ess::advanceVelocity(c, e, 1200));
    checkActionTransportEvidence(c.triggerEvidence, e, 1, 1200);
    assert(c.triggerEvidence.status && c.triggerEvidence.frameError == Ess::FrameError::NONE);
    assert(c.triggerEvidence.status.detail == 0 && !*c.triggerEvidence.status.msg);
    assert(c.phase == Ess::VelocityPhase::STOPPING && c.stopDueUs == 1100 && c.needsStop);
    c = velocity(); trigger(c); b = reply(c); e = frame(c, b, c.eligibleUs + 20);
    assert(Ess::advanceVelocity(c, e, 1400));
    assert(c.runningObserved && c.serviceMissed && c.phase == Ess::VelocityPhase::STOPPING);
    assert(c.status.detail == static_cast<int32_t>(VelocityError::SERVICE_MISSED));
    c = velocity(); trigger(c); auto elapsed = local(c, ReadEventKind::DEADLINE);
    assert(Ess::advanceVelocity(c, elapsed, 1400));
    assert(c.serviceMissed && c.phase == Ess::VelocityPhase::STOPPING);
    // Last framing gap beyond the step deadline cannot establish on-time start.
    c = velocity(); consume(c); b = reply(c); e = frame(c, b, c.stopDueUs - 5);
    assert(Ess::advanceVelocity(c, e, c.stopDueUs + 10));
    assert(c.outcome == ActionOutcome::DEADLINE && c.phase == Ess::VelocityPhase::STOPPING && c.uncertain);
    // Before TX, readiness expiry produces no staging or trigger.
    auto p = prerequisites(); p.maximumAgeUs = 100; c = Ess::VelocityContext();
    assert(Ess::prepareVelocity(c, axis(), 12, request(), p, 100, 10000));
    Ess::PreparedVelocity work; assert(Ess::nextVelocity(c, 100, work) && work.deadlineUs == 180);
    assert(Ess::serviceVelocity(c, 180));
    assert(c.state == ActionState::FAILED && c.execution == ActionExecution::NOT_TRANSMITTED && !c.needsStop); noWork(c);
    // A failed new refresh leaves the last raw report immutable while stop runs.
    c = velocity(); trigger(c); consume(c, 0x8004); const auto previous = c.lastObservation;
    b = reply(c, 1); b.back() ^= 1; e = frame(c, b, c.eligibleUs + 20);
    assert(Ess::advanceVelocity(c, e, c.eligibleUs + 40));
    assert(c.rawMotion == 0x8004 && c.lastObservation.latestUs == previous.latestUs && c.needsStop);
}
void testSharedNumericPreparation() {
    auto a = axis(); auto r = request(); PreparedVelocityTarget target;
    for (int64_t v : {int64_t(-32768),int64_t(-1),int64_t(1),int64_t(32767)}) {
        r.value = Rational(v); assert(prepareVelocityTarget(r, a, target)); assert(target.nativeRpm == v);
    }
    for (int64_t v : {int64_t(-32769),int64_t(32768)}) {
        r.value = Rational(v); const Saved<PreparedVelocityTarget> saved(target);
        assert(!prepareVelocityTarget(r, a, target)); saved.check(target);
    }
    r.value = Rational(std::numeric_limits<int64_t>::max(), static_cast<uint64_t>(std::numeric_limits<int64_t>::max()));
    assert(prepareVelocityTarget(r, a, target) && target.nativeRpm == 1 && target.exactArithmetic);
    r.value = Rational(65535, 2); r.rounding = Rounding::TOWARD_ZERO; r.maximumQuantizationErrorRpm = 1;
    assert(!prepareVelocityTarget(r, a, target)); // Fractional requested32767.5 must not round into range.
    for (Rounding rounding : {Rounding::NEAREST,Rounding::TOWARD_ZERO,Rounding::FLOOR,Rounding::CEIL}) {
        for (int sign : {-1,1}) {
            r = request(); r.value = Rational(sign * 3, 2); r.rounding = rounding; r.maximumQuantizationErrorRpm = 0.5;
            assert(prepareVelocityTarget(r, a, target));
            const int expected = rounding == Rounding::NEAREST ? sign*2 :
                rounding == Rounding::TOWARD_ZERO ? sign :
                rounding == Rounding::FLOOR ? (sign < 0 ? -2 : 1) : (sign < 0 ? -1 : 2);
            assert(target.nativeRpm == expected && std::fabs(target.roundingError) == 0.5);
        }
    }
    r.value = Rational(5,2); r.rounding = Rounding::NEAREST;
    assert(prepareVelocityTarget(r, a, target) && target.nativeRpm == 2); // Ties to even.
    r.rounding = Rounding::EXACT; assert(!prepareVelocityTarget(r, a, target));
    r = request(); r.frame = CoordinateFrame::MOTOR;
    assert(prepareVelocityTarget(r, a, target) && target.nativeRpm == 60); // No C/G/origin required for motor rpm.
    r.value = Rational(360); r.unit = VelocityUnit(PositionUnit::DEGREES,TimeUnit::SECOND);
    assert(prepareVelocityTarget(r, a, target) && target.nativeRpm == 60);
    r.value = Rational(200); r.unit = VelocityUnit(PositionUnit::FULL_STEPS,TimeUnit::SECOND);
    assert(!prepareVelocityTarget(r, a, target));
    a.units.fullStepsPerMotorTurn = UnitScale(200,1,ScaleSource::DOCUMENTED);
    assert(prepareVelocityTarget(r, a, target) && target.nativeRpm == 60); // C and G still unknown.
    r.value = Rational(1000); r.unit = VelocityUnit(PositionUnit::STEPS,TimeUnit::SECOND);
    assert(!prepareVelocityTarget(r, a, target));
    a.units.commandStepsPerMotorTurn = UnitScale(1000,1,ScaleSource::QUALIFIED);
    assert(prepareVelocityTarget(r, a, target) && target.nativeRpm == 60);
    a.units.commandPolarity = -1;
    assert(prepareVelocityTarget(r, a, target) && target.nativeRpm == -60);
    a.units.commandPolarity = 1; r = request(); r.frame = CoordinateFrame::LOAD;
    assert(!prepareVelocityTarget(r, a, target));
    a.units.motorTurnsPerLoadTurn = UnitScale(3,2,ScaleSource::QUALIFIED);
    assert(prepareVelocityTarget(r, a, target) && target.nativeRpm == 90);
    r.value = Rational(10); r.unit = VelocityUnit(PositionUnit::MILLIMETRES,TimeUnit::SECOND);
    assert(!prepareVelocityTarget(r, a, target));
    a.units.millimetresPerLoadTurn = UnitScale(10,1,ScaleSource::QUALIFIED);
    assert(prepareVelocityTarget(r, a, target) && target.nativeRpm == 90);
    r.frame = CoordinateFrame::MOTOR; assert(!prepareVelocityTarget(r, a, target));
    r.value = Rational(4000); r.unit = VelocityUnit(PositionUnit::ENCODER_COUNTS,TimeUnit::SECOND);
    a.units.encoder.countsPerUnit = UnitScale(4000,1,ScaleSource::QUALIFIED);
    a.units.encoder.sourceId = 11; a.units.encoder.basis = EncoderBasis::MOTOR_TURN;
    assert(prepareVelocityTarget(r, a, target) && target.nativeRpm == 60);
    a.units.encoder.sourceId = 0; assert(!prepareVelocityTarget(r, a, target)); a.units.encoder.sourceId = 11;
    a.units.encoder.basis = EncoderBasis::MILLIMETRE;
    a.units.encoder.countsPerUnit = UnitScale(1000,1,ScaleSource::QUALIFIED);
    r.value = Rational(10000);
    assert(prepareVelocityTarget(r, a, target) && target.nativeRpm == 90);
    a = axis(); r = request(); r.frame = CoordinateFrame::MOTOR;
    r.unit = VelocityUnit(PositionUnit::RADIANS,TimeUnit::SECOND); r.value = Rational(6283185,1000000);
    assert(!prepareVelocityTarget(r, a, target));
    r.approximate = true; r.maximumApproximationErrorRpm = 0.000001;
    r.rounding = Rounding::NEAREST; r.maximumQuantizationErrorRpm = 0.001;
    assert(prepareVelocityTarget(r, a, target) && target.nativeRpm == 60 && !target.exactArithmetic);
    assert(target.approximationErrorBound > 0 && target.approximationErrorBound <= r.maximumApproximationErrorRpm);
    r.value = Rational(0);
    const auto zero = prepareVelocityTarget(r, a, target);
    assert(!zero && zero.detail == static_cast<int32_t>(VelocityError::ZERO_SPEED));
    r = request(); r.maximumQuantizationErrorRpm = std::numeric_limits<double>::quiet_NaN();
    assert(!prepareVelocityTarget(r, a, target));
    r = request(); r.maximumQuantizationErrorRpm = std::numeric_limits<double>::infinity();
    assert(!prepareVelocityTarget(r, a, target));
    r = request(); r.maximumApproximationErrorRpm = std::numeric_limits<double>::quiet_NaN();
    assert(!prepareVelocityTarget(r, a, target));
    r = request(); r.maximumApproximationErrorRpm = std::numeric_limits<double>::infinity();
    assert(!prepareVelocityTarget(r, a, target));
    r = request(); r.maximumApproximationErrorRpm = -1;
    assert(!prepareVelocityTarget(r, a, target));
    r = request(); ++r.configurationGeneration; assert(!prepareVelocityTarget(r, a, target));
    // Engineering acceleration conversions stay independent of the ESS ramp words.
    UnitConfig units; units.commandStepsPerMotorTurn = UnitScale(1000,1,ScaleSource::QUALIFIED);
    units.motorTurnsPerLoadTurn = UnitScale(1,1,ScaleSource::QUALIFIED);
    UnitConversion converted;
    assert(convertAcceleration(1000,AccelerationUnit(PositionUnit::STEPS),AccelerationUnit(PositionUnit::TURNS),units,converted));
    assert(converted.value == 1);
    assert(convertAcceleration(360,AccelerationUnit(PositionUnit::DEGREES),AccelerationUnit(PositionUnit::TURNS),units,converted));
    assert(converted.value == 1);
    assert(convertAcceleration(6.283185307179586,AccelerationUnit(PositionUnit::RADIANS),AccelerationUnit(PositionUnit::TURNS),units,converted));
    assert(std::fabs(converted.value-1) <= converted.absoluteErrorBound);
    assert(convertAcceleration(60,AccelerationUnit(PositionUnit::TURNS,TimeUnit::MINUTE,TimeUnit::SECOND),
        AccelerationUnit(PositionUnit::TURNS),units,converted));
    assert(converted.value == 1);
}
void testBoundedStopAndPreservedPrimaryFailure() {
    auto c = velocity(); consume(c);
    auto failedStart = local(c, ReadEventKind::TRANSPORT_FAILURE);
    failedStart.transport.txAccepted = 8; failedStart.transport.executionUnknown = true;
    assert(Ess::advanceVelocity(c, failedStart, c.servicedUs + 1));
    const auto originalFailure = c.failureEvidence; const auto originalStatus = c.status;
    auto failedStop = local(c, ReadEventKind::TRANSPORT_FAILURE);
    failedStop.transport.txAccepted = 8; failedStop.transport.executionUnknown = true;
    assert(Ess::advanceVelocity(c, failedStop, c.servicedUs + 1));
    assert(c.state == ActionState::FAILED && c.needsStop && c.execution == ActionExecution::UNKNOWN);
    assert(c.stop.execution == ActionExecution::UNKNOWN && c.stop.outcome == ActionOutcome::TRANSPORT_ERROR);
    assert(c.status.detail == originalStatus.detail && c.failureEvidence.step == originalFailure.step);
    assert(c.triggerEvidence.step != c.stop.failureEvidence.step || c.triggerEvidence.deliveredUs != c.stop.failureEvidence.deliveredUs);
    // Both observation phases remain bounded and their global tokens do not wrap.
    // Preparation now requires the poll budget to cover the duration, so the run
    // reaches its stop within maxPolls without any retained observation failure.
    auto r = request(); r.durationUs = 100000; auto o = options(); o.maxPolls = Ess::ACTION_MAX_POLLS; o.pollIntervalUs = 1600;
    auto p = prerequisites(); p.maximumAgeUs = 200000;
    assert(Ess::prepareVelocity(c, axis(), 12, r, p, 100, 300000, o)); trigger(c);
    while (c.phase == Ess::VelocityPhase::OBSERVING) consume(c, 4);
    assert(c.phase == Ess::VelocityPhase::STOPPING && c.polls <= Ess::ACTION_MAX_POLLS);
    assert(c.outcome == ActionOutcome::NONE && c.needsStop);
    consume(c); // Stop echo alone cannot settle velocity.
    for (unsigned i = 0; i < Ess::ACTION_MAX_POLLS; ++i) consume(c, 4);
    assert(c.state == ActionState::FAILED && c.needsStop && c.step < 255);
    assert(c.stop.polls == Ess::ACTION_MAX_POLLS && c.stop.outcome == ActionOutcome::OBSERVATION_LIMIT);
    noWork(c);
    // Cancellation after a stop ACK still cannot establish non-running.
    c = velocity(); trigger(c); assert(Ess::serviceVelocity(c, c.stopDueUs)); consume(c);
    const auto cancelled = local(c, ReadEventKind::CANCEL);
    assert(Ess::advanceVelocity(c, cancelled, c.servicedUs));
    assert(c.needsStop && c.stop.execution == ActionExecution::ACKNOWLEDGED && c.stop.completion == ActionCompletion::NOT_OBSERVED);
}
} // namespace
static void testOptionalAgePolicy() {
    const uint64_t now = 100000, deadline = 110000;
    auto p = prerequisites(); p.maximumAgeUs = 0;
    Ess::VelocityContext c;
    assert(Ess::prepareVelocity(c, axis(), 12, request(), p, now, deadline, options()));
    Ess::PreparedVelocity work;
    assert(Ess::nextVelocity(c, now, work));
    assert(work.deadlineUs == c.stopDueUs);
    const Saved<Ess::VelocityContext> saved(c);
    p.maximumAgeUs = 1000; assert(!(Ess::prepareVelocity(c, axis(), 12, request(), p, now, deadline, options()))); saved.check(c);
    p.maximumAgeUs = 0; p.target.generation++;
    assert(!(Ess::prepareVelocity(c, axis(), 12, request(), p, now, deadline, options()))); saved.check(c);
    p = prerequisites(); p.maximumAgeUs = 0; p.readinessQualified = false;
    assert(!(Ess::prepareVelocity(c, axis(), 12, request(), p, now, deadline, options()))); saved.check(c);
    p.readinessQualified = true; p.observedUs = now + 1;
    assert(!(Ess::prepareVelocity(c, axis(), 12, request(), p, now, deadline, options()))); saved.check(c);
    assert(Ess::advanceVelocity(c, local(c, ReadEventKind::DEADLINE), deadline));
    assert(c.state == ActionState::FAILED && c.outcome == ActionOutcome::DEADLINE);
    assert(Ess::nextVelocity(c, deadline, work) && work.kind == Ess::ActionWork::DONE && !work.length);
    // The finite stop obligation is independent of the optional admission age.
    p = prerequisites(); p.maximumAgeUs = 0;
    assert(Ess::prepareVelocity(c, axis(), 12, request(), p, now, deadline, options()));
    trigger(c);
    assert(Ess::serviceVelocity(c, c.stopDueUs));
    assert(c.phase == Ess::VelocityPhase::STOPPING && c.needsStop);
    assert(Ess::nextVelocity(c, c.servicedUs, work) && work.urgent && work.write);
    assert(Ess::serviceVelocity(c, deadline) && c.state == ActionState::FAILED);
    assert(c.stop.completion == ActionCompletion::NOT_OBSERVED);
}
// K-02: one write-reply classification; exception 05 is not a rejection.
static void testWriteReplyClassification() {
    for (uint8_t code : {1, 2, 3, 4, 5, 6, 7, 8, 0x7F}) {
        const bool rejected = code <= 7 && code != 5;
        auto c = velocity(); consume(c);
        std::vector<uint8_t> b = {1, 0x86, code}; appendCrc(b);
        const uint64_t at = c.eligibleUs + 20;
        assert(Ess::advanceVelocity(c, frame(c, b, at), at + 20));
        assert(c.execution == (rejected ? ActionExecution::REJECTED : ActionExecution::UNKNOWN));
        assert(c.needsStop == !rejected && c.outcome == ActionOutcome::REPLY_ERROR && c.status.detail == code);
        if (rejected) { assert(c.state == ActionState::FAILED); noWork(c); }
        else {
            // A possibly started run keeps its finite stop obligation.
            assert(c.state == ActionState::ACTIVE && c.phase == Ess::VelocityPhase::STOPPING);
            Ess::PreparedVelocity stop; assert(Ess::nextVelocity(c, c.eligibleUs, stop));
            assert(stop.write && stop.urgent && stop.reg == 0x27 && stop.value == 0x100);
        }
        auto staged = velocity(); b = {1, 0x90, code}; appendCrc(b);
        const uint64_t stagedAt = staged.eligibleUs + 20;
        assert(Ess::advanceVelocity(staged, frame(staged, b, stagedAt), stagedAt + 20));
        assert(staged.setupExecution == (rejected ? ActionExecution::REJECTED : ActionExecution::UNKNOWN));
        assert(staged.state == ActionState::FAILED && !staged.needsStop && staged.execution == ActionExecution::NOT_TRANSMITTED);
    }
    // Supplied execution uncertainty outranks a matching echo at either write.
    auto staged = velocity(); auto bytes = reply(staged); auto at = staged.eligibleUs + 20;
    auto e = frame(staged, bytes, at); e.transport.executionUnknown = true;
    assert(Ess::advanceVelocity(staged, e, at + 20));
    assert(staged.setupExecution == ActionExecution::UNKNOWN && !staged.stagingApplied && staged.state == ActionState::FAILED);
    assert(staged.outcome == ActionOutcome::UNCONFIRMED_RESPONSE && staged.execution == ActionExecution::NOT_TRANSMITTED);
    auto started = velocity(); consume(started); bytes = reply(started); at = started.eligibleUs + 20;
    e = frame(started, bytes, at); e.transport.executionUnknown = true;
    assert(Ess::advanceVelocity(started, e, at + 20));
    assert(started.execution == ActionExecution::UNKNOWN && started.needsStop && started.phase == Ess::VelocityPhase::STOPPING);
}
// Runs a 10 ms poll loop whose replies take 5 ms, as on the serial bus.
static Ess::VelocityContext runWithSlowReplies(uint32_t durationUs, uint16_t lastAlarm = 0) {
    auto r = request(); r.durationUs = durationUs;
    ActionOptions o; o.pollIntervalUs = 10000; o.maxPolls = Ess::ACTION_MAX_POLLS;
    auto p = prerequisites(); p.maximumAgeUs = 0;
    Ess::VelocityContext c; assert(Ess::prepareVelocity(c, axis(), 12, r, p, 100, 10000000, o));
    const auto close = [&c](uint16_t flags, uint16_t alarm) {
        const auto bytes = reply(c, flags, alarm); const uint64_t at = c.eligibleUs;
        auto e = frame(c, bytes, at); e.transport.latestUs = at + 5000;
        assert(Ess::advanceVelocity(c, e, at + 5000));
    };
    close(4, 0); close(4, 0);
    while (c.phase == Ess::VelocityPhase::OBSERVING) {
        if (c.eligibleUs >= c.stopDueUs) { assert(Ess::serviceVelocity(c, c.eligibleUs)); break; }
        const bool last = c.eligibleUs + 5000 > c.stopDueUs;
        close(4, last ? lastAlarm : 0);
    }
    assert(c.phase == Ess::VelocityPhase::STOPPING);
    close(4, 0); close(1, 0);
    return c;
}
// K-05: durations near a poll boundary must not differ in outcome.
static void testObservationClosingAfterDurationEndsTheBudget() {
    for (uint32_t duration : {uint32_t(90000), uint32_t(98000), uint32_t(100000), uint32_t(102000)}) {
        const auto c = runWithSlowReplies(duration);
        assert(c.state == ActionState::SUCCEEDED && c.outcome == ActionOutcome::OBSERVED);
        assert(c.status && !c.serviceMissed && !c.needsStop && c.completion == ActionCompletion::OBSERVED);
    }
    // 98 ms is the one that closes after the duration; its alarm word still counts.
    const auto alarmed = runWithSlowReplies(98000, 3);
    assert(alarmed.state == ActionState::FAILED && alarmed.outcome == ActionOutcome::REPLY_ERROR);
    assert(alarmed.status.detail == static_cast<int32_t>(VelocityError::DRIVE_FAULT) && alarmed.rawAlarm == 3);
    assert(alarmed.completion == ActionCompletion::OBSERVED && !alarmed.needsStop);
    // A closure far beyond the service bound remains a missed stop obligation.
    auto r = request(); r.durationUs = 1000; auto c = velocity(); (void)r; consume(c); consume(c);
    const auto bytes = reply(c); const uint64_t at = c.eligibleUs;
    auto e = frame(c, bytes, at); e.transport.latestUs = c.stopDueUs + 101;
    assert(Ess::advanceVelocity(c, e, c.stopDueUs + 101));
    assert(c.serviceMissed && c.outcome == ActionOutcome::DEADLINE && c.phase == Ess::VelocityPhase::STOPPING);
}
// K-07: a duration the poll budget cannot cover never reaches the wire.
static void testPollBudgetMustCoverDuration() {
    const auto prepare = [](Ess::VelocityContext& c, uint32_t duration, const ActionOptions& o) {
        auto r = request(); r.durationUs = duration; auto p = prerequisites(); p.maximumAgeUs = 0;
        return Ess::prepareVelocity(c, axis(), 12, r, p, 100, 100000000, o);
    };
    Ess::VelocityContext c; const Saved<Ess::VelocityContext> saved(c);
    const ActionOptions defaults;
    Status rejected = prepare(c, 5000000, defaults);
    assert(!rejected && rejected.detail == static_cast<int32_t>(VelocityError::INVALID_OPTIONS)); saved.check(c);
    assert(!prepare(c, 200001, defaults)); saved.check(c);
    ActionOptions tight; tight.pollIntervalUs = 100; tight.maxPolls = 9;
    assert(!prepare(c, 901, tight)); saved.check(c);
    Ess::VelocityContext admitted;
    assert(prepare(admitted, 900, tight));
    assert(prepare(admitted, 200000, defaults));
    // The standalone application's own budget for its 1 s maximum duration.
    ActionOptions application; application.pollIntervalUs = 20000; application.maxPolls = Ess::ACTION_MAX_POLLS;
    assert(prepare(admitted, 1000000, application));
}
static void testObservationDispatchAndSettlementDeadlines() {
    auto c = velocity(); Ess::PreparedVelocity work;
    assert(Ess::nextVelocity(c, c.servicedUs, work));
    assert(work.dispatchDeadlineUs == c.stopDueUs && work.deadlineUs == c.stopDueUs);
    consume(c);
    assert(Ess::nextVelocity(c, c.servicedUs, work));
    assert(work.write && work.dispatchDeadlineUs == c.stopDueUs && work.deadlineUs == c.stopDueUs);
    consume(c);
    assert(Ess::nextVelocity(c, c.stopDueUs - 1, work));
    assert(!work.write && work.kind == Ess::ActionWork::TRANSACTION);
    assert(work.dispatchDeadlineUs == c.stopDueUs && work.deadlineUs == c.deadlineUs);
    for (uint64_t now : {c.stopDueUs, c.stopDueUs + 1}) {
        assert(Ess::nextVelocity(c, now, work));
        assert(work.kind == Ess::ActionWork::WAIT && !work.length);
    }
    // A poll already admitted before the cutoff may close on either side of it.
    for (uint64_t closure : {c.stopDueUs - 1, c.stopDueUs, c.stopDueUs + 1}) {
        auto polled = c; const auto bytes = reply(polled);
        auto event = frame(polled, bytes, closure - 10);
        assert(Ess::advanceVelocity(polled, event, closure));
        assert(polled.runningObserved && !polled.serviceMissed && polled.outcome == ActionOutcome::NONE);
        assert((polled.phase == Ess::VelocityPhase::STOPPING) == (closure >= c.stopDueUs));
        assert(polled.stopDueUs == c.stopDueUs && polled.deadlineUs == c.deadlineUs);
    }
    assert(Ess::serviceVelocity(c, c.stopDueUs));
    assert(Ess::nextVelocity(c, c.servicedUs, work));
    assert(work.write && work.urgent && work.dispatchDeadlineUs == c.deadlineUs && work.deadlineUs == c.deadlineUs);
    auto p = prerequisites(); p.maximumAgeUs = 100;
    assert(Ess::prepareVelocity(c, axis(), 12, request(), p, 100, 10000, options()));
    assert(Ess::nextVelocity(c, 100, work));
    assert(work.deadlineUs == 180 && work.dispatchDeadlineUs == 180);
}
static void testRebindOnlyTheUnsentOwnedStop() {
    auto c = velocity(); consume(c);
    auto lost = local(c, ReadEventKind::TRANSPORT_FAILURE);
    lost.transport.txAccepted = 8; lost.transport.executionUnknown = lost.txComplete = true;
    lost.transport.transportDetail = 17;
    assert(Ess::advanceVelocity(c, lost, c.servicedUs + 20));
    assert(c.phase == Ess::VelocityPhase::STOPPING && c.execution == ActionExecution::UNKNOWN);
    const auto original = c;
    ReadTarget rebound = c.stop.target; ++rebound.generation;
    const uint64_t now = c.servicedUs + 100;
    assert(Ess::rebindVelocityStop(c, rebound, now));
    auto expected = original;
    expected.stop.target = rebound;
    expected.servicedUs = expected.eligibleUs = expected.stop.servicedUs = expected.stop.eligibleUs = now;
    Saved<Ess::VelocityContext>(expected).check(c);
    Ess::PreparedVelocity work;
    assert(Ess::nextVelocity(c, now, work) && work.target.generation == rebound.generation && work.urgent);
    const auto bytes = reply(c);
    auto stale = frame(c, bytes, now + 20); stale.transport.target = original.target;
    const Saved<Ess::VelocityContext> saved(c);
    assert(!Ess::advanceVelocity(c, stale, now + 40)); saved.check(c);
    consume(c); consume(c, 0);
    assert(c.state == ActionState::FAILED && c.outcome == original.outcome);
    assert(c.status.code == original.status.code && c.execution == ActionExecution::UNKNOWN);
    assert(c.completion == ActionCompletion::OBSERVED && !c.needsStop);
    assert(c.target.generation == original.target.generation && c.stop.target.generation == rebound.generation);
    assert(c.stopDueUs == original.stopDueUs && c.deadlineUs == original.deadlineUs);
    Saved<Ess::ActionEvidence>(original.stagingEvidence).check(c.stagingEvidence);
    Saved<Ess::ActionEvidence>(original.triggerEvidence).check(c.triggerEvidence);
    Saved<Ess::ActionEvidence>(original.failureEvidence).check(c.failureEvidence);
    // Failed admission is inert, including partial TX, old generations and expiry.
    for (unsigned bad = 0; bad < 14; ++bad) {
        auto rejected = original; auto target = rebound; uint64_t at = now;
        switch (bad) {
        case 0: rejected.state = ActionState::FAILED; break;
        case 1: rejected.phase = Ess::VelocityPhase::TRIGGER; break;
        case 2: rejected.stop.state = ActionState::FAILED; break;
        case 3: rejected.stop.step = 1; break;
        case 4: rejected.stop.execution = ActionExecution::UNKNOWN; break;
        case 5: rejected.stop.writeEvidence.txAccepted = 1; break;
        case 6: rejected.stop.writeEvidence.executionUnknown = true; break;
        case 7: rejected.stop.writeEvidence.deliveredUs = original.servicedUs; break;
        case 8: ++target.id; break;
        case 9: ++target.address; break;
        case 10: target.generation = 0; break;
        case 11: target.generation = original.target.generation; break;
        case 12: at = original.servicedUs - 1; break;
        case 13: at = original.deadlineUs; break;
        }
        const Saved<Ess::VelocityContext> before(rejected);
        assert(!Ess::rebindVelocityStop(rejected, target, at)); before.check(rejected);
    }
    for (std::size_t accepted = 1; accepted < 8; ++accepted) {
        auto partial = original;
        auto failure = local(partial, ReadEventKind::TRANSPORT_FAILURE);
        failure.transport.txAccepted = accepted; failure.transport.executionUnknown = true;
        assert(Ess::advanceVelocity(partial, failure, partial.servicedUs + 1));
        assert(partial.state == ActionState::FAILED && partial.needsStop);
        assert(partial.stop.execution == ActionExecution::UNKNOWN && partial.stop.writeEvidence.txAccepted == accepted);
        const Saved<Ess::VelocityContext> before(partial);
        assert(!Ess::rebindVelocityStop(partial, rebound, partial.servicedUs)); before.check(partial); noWork(partial);
    }
}
// Closure qualifies write evidence; delayed delivery only limits later work.
static void testWriteClosureBoundaries() {
    for (bool triggering : {false, true}) for (int offset : {-1, 0, 1})
        for (uint8_t code : {0, 3, 5}) {
        auto c = velocity(); if (triggering) consume(c);
        Ess::PreparedVelocity work; assert(Ess::nextVelocity(c, c.servicedUs, work));
        const uint64_t closure = work.deadlineUs + offset;
        auto bytes = reply(c);
        if (code) { bytes = {1, static_cast<uint8_t>(triggering ? 0x86 : 0x90), code}; appendCrc(bytes); }
        auto e = frame(c, bytes, closure - 10);
        const uint64_t delivered = work.deadlineUs + 50;
        assert(Ess::advanceVelocity(c, e, delivered));
        const auto expected = offset > 0 || code == 5 ? ActionExecution::UNKNOWN :
            code ? ActionExecution::REJECTED : ActionExecution::ACKNOWLEDGED;
        assert((triggering ? c.execution : c.setupExecution) == expected);
        const auto& kept = triggering ? c.triggerEvidence : c.stagingEvidence;
        checkActionTransportEvidence(kept, e, e.transport.step, delivered);
        assert(kept.status.code == (code ? Err::EXCEPTION : Err::OK));
        assert(kept.length == bytes.size() && !std::memcmp(kept.raw, bytes.data(), bytes.size()));
        if (offset > 0) assert(c.outcome == ActionOutcome::DEADLINE);
    }
}
static void testPollClosureKeepsOverallDeadline() {
    for (int offset : {-1, 0, 1}) {
        auto c = velocity(); trigger(c);
        Ess::PreparedVelocity poll; assert(Ess::nextVelocity(c, c.eligibleUs, poll));
        assert(!poll.write && c.eligibleUs < c.stopDueUs && poll.deadlineUs == c.deadlineUs);
        const auto bytes = reply(c, 4);
        auto e = frame(c, bytes, c.eligibleUs + 20);
        e.transport.latestUs = c.deadlineUs + offset;
        assert(Ess::advanceVelocity(c, e, c.deadlineUs + 50));
        assert(c.observationKnown == (offset <= 0) && c.runningObserved == (offset <= 0));
        assert(c.polls == (offset <= 0 ? 1 : 0));
        assert(c.rawMotion == (offset <= 0 ? 4 : 0));
        assert(c.state == ActionState::FAILED && c.outcome == ActionOutcome::DEADLINE && c.uncertain && c.needsStop);
        assert(c.execution == ActionExecution::ACKNOWLEDGED && c.stop.execution == ActionExecution::NOT_TRANSMITTED);
        if (offset > 0) checkActionTransportEvidence(c.failureEvidence, e, e.transport.step, c.deadlineUs + 50);
        noWork(c);
    }
}
static void testExpiredPollCopiesFailurePrefix() {
    auto c = velocity(); trigger(c); consume(c, 4);
    const auto before = c;
    Ess::PreparedVelocity poll; assert(Ess::nextVelocity(c, c.eligibleUs, poll));
    assert(poll.kind == Ess::ActionWork::TRANSACTION && !poll.write);
    uint8_t prefix[] = {1, 3, 4, 0};
    auto e = local(c, ReadEventKind::DEADLINE);
    e.transport.txAccepted = 8; e.txComplete = true;
    e.transport.transportDetail = 12345;
    e.transport.frame = prefix; e.transport.length = sizeof(prefix);
    assert(Ess::advanceVelocity(c, e, c.deadlineUs));
    assert(c.state == ActionState::FAILED && c.outcome == ActionOutcome::DEADLINE);
    assert(c.status.detail == static_cast<int32_t>(VelocityError::DEADLINE_EXPIRED));
    assert(c.needsStop && c.uncertain && c.serviceMissed && c.runningObserved);
    assert(c.execution == ActionExecution::ACKNOWLEDGED && c.stop.execution == ActionExecution::NOT_TRANSMITTED);
    checkActionTransportEvidence(c.failureEvidence, e, e.transport.step, c.deadlineUs);
    assert(c.failureEvidence.length == sizeof(prefix) && !std::memcmp(c.failureEvidence.raw, prefix, sizeof(prefix)));
    checkSameActionEvidence(c.lastObservation, before.lastObservation);
    checkSameActionEvidence(c.triggerEvidence, before.triggerEvidence);
    assert(c.stopDueUs == before.stopDueUs && c.deadlineUs == before.deadlineUs);
    const auto retained = c.failureEvidence;
    std::memset(prefix, 0x55, sizeof(prefix));
    assert(Ess::serviceVelocity(c, c.deadlineUs + 1));
    checkSameActionEvidence(c.failureEvidence, retained); noWork(c);
}
// One observation; three words 0x0006-0x0008 when an input mask is set.
static void observeRun(Ess::VelocityContext& c, uint16_t flags, uint16_t inputs = 0, uint16_t alarm = 0) {
    const bool three = c.prerequisites.stopInputMask || c.prerequisites.limitInputMask;
    Ess::PreparedVelocity work; assert(Ess::nextVelocity(c, c.eligibleUs, work));
    assert(work.kind == Ess::ActionWork::TRANSACTION && !work.write && work.reg == 6 && work.count == (three ? 3 : 2));
    std::vector<uint8_t> b = {1, 3, uint8_t(three ? 6 : 4), uint8_t(alarm >> 8), uint8_t(alarm), uint8_t(flags >> 8), uint8_t(flags)};
    if (three) { b.push_back(uint8_t(inputs >> 8)); b.push_back(uint8_t(inputs)); }
    appendCrc(b); const uint64_t at = c.eligibleUs + 20;
    assert(Ess::advanceVelocity(c, frame(c, b, at), at + 20));
}
// Runs to the end with the given reports; returns the stop writes yielded.
static unsigned finishRun(Ess::VelocityContext& c, uint16_t flags, uint16_t inputs, uint16_t stopFlags) {
    unsigned stopWrites = 0;
    while (c.state == ActionState::ACTIVE) {
        Ess::PreparedVelocity work; assert(Ess::nextVelocity(c, c.eligibleUs, work));
        if (work.kind == Ess::ActionWork::WAIT) { assert(Ess::serviceVelocity(c, c.eligibleUs)); continue; }
        assert(work.kind == Ess::ActionWork::TRANSACTION);
        if (c.phase == Ess::VelocityPhase::OBSERVING) { observeRun(c, flags, inputs); continue; }
        assert(c.phase == Ess::VelocityPhase::STOPPING);
        if (work.write) {
            assert(work.urgent && work.reg == 0x27 && c.servicedUs >= c.stopDueUs); ++stopWrites; consume(c);
        } else consume(c, stopFlags);
    }
    return stopWrites;
}
static Ess::VelocityContext inputRun(uint8_t limitMask, uint8_t limitActiveLow = 0, uint8_t stopMask = 0) {
    auto p = prerequisites(); p.limitInputMask = limitMask; p.limitInputActiveLow = limitActiveLow; p.stopInputMask = stopMask;
    Ess::VelocityContext c; assert(Ess::prepareVelocity(c, axis(), 12, request(), p, 100, 10000, options()));
    assert(c.prerequisites.limitInputMask == limitMask && c.prerequisites.limitInputActiveLow == limitActiveLow);
    trigger(c); return c;
}
static void checkRetained(const Ess::VelocityContext& c, VelocityError reason, const Ess::ActionEvidence& witness, unsigned stopWrites) {
    assert(c.state == ActionState::FAILED && c.outcome == ActionOutcome::REPLY_ERROR && c.status.code == Err::ILLEGAL_VALUE);
    assert(c.status.detail == static_cast<int32_t>(reason) && c.uncertain && !c.serviceMissed);
    assert(c.failureEvidence.step == witness.step && c.failureEvidence.length == witness.length &&
        std::memcmp(c.failureEvidence.raw, witness.raw, witness.length) == 0);
    // The timed stop ran once and settled; nothing was sent early or resent.
    assert(stopWrites == 1 && !c.needsStop && c.completion == ActionCompletion::OBSERVED &&
        c.stop.completion == ActionCompletion::OBSERVED && c.stop.writeEvidence.earliestUs >= c.stopDueUs);
    noWork(c);
}
// Wired bench 11 (0x4EEA/0x0029): bits 5/6 are soft-limit overtravel flags. A
// run reports SOFT_LIMIT with the first flagged report; the timed stop keeps its
// schedule and settles even with the flag still set. Alarm and released stay
// DRIVE_FAULT with an immediate stop. A set flag refuses a start.
static void testSoftLimitFlags() {
    for (uint16_t flag : {uint16_t(0x20), uint16_t(0x40)}) {
        // Stopped at the limit in the same report: SOFT_LIMIT wins over STOPPED_EARLY.
        auto c = velocity(); trigger(c); consume(c, 4); consume(c, flag);
        assert(c.state == ActionState::ACTIVE && c.phase == Ess::VelocityPhase::OBSERVING && c.needsStop);
        assert(c.softLimitObserved && c.stoppedEarly && c.softLimitEvidence.step == c.stoppedEvidence.step);
        auto witness = c.softLimitEvidence;
        checkRetained(c, VelocityError::SOFT_LIMIT, witness, finishRun(c, flag, 0, flag));
        assert(c.rawMotion == flag && c.runningObserved);
        // A flag first reported while still running stays the witness across reports.
        c = velocity(); trigger(c); consume(c, 4); consume(c, uint16_t(flag | 4));
        witness = c.softLimitEvidence; assert(c.softLimitObserved && !c.stoppedEarly);
        consume(c, flag); assert(c.stoppedEarly && c.stoppedEvidence.step == witness.step + 1);
        checkRetained(c, VelocityError::SOFT_LIMIT, witness, finishRun(c, flag, 0, flag));
        // Alarm bit, released and the alarm word keep precedence and stop at once.
        for (uint16_t fault : {uint16_t(8), uint16_t(16)}) {
            c = velocity(); trigger(c); consume(c, 4); consume(c, uint16_t(flag | fault));
            assert(c.status.detail == static_cast<int32_t>(VelocityError::DRIVE_FAULT));
            assert(c.phase == Ess::VelocityPhase::STOPPING && c.servicedUs < c.stopDueUs && !c.softLimitObserved);
        }
        c = velocity(); trigger(c); consume(c, flag, 3);
        assert(c.status.detail == static_cast<int32_t>(VelocityError::DRIVE_FAULT) && c.phase == Ess::VelocityPhase::STOPPING);
        // A set flag refuses before any work is published.
        auto p = prerequisites(); p.rawMotion = uint16_t(flag | 1);
        Ess::VelocityContext untouched; untouched.operationId = 77; const Saved<Ess::VelocityContext> saved(untouched);
        const auto refused = Ess::prepareVelocity(untouched, axis(), 12, request(), p, 100, 10000, options());
        assert(!refused && refused.detail == static_cast<int32_t>(VelocityError::READINESS)); saved.check(untouched);
    }
}
// Wired bench 11: a hardware limit stops a run toward it with motion word 0, no
// alarm and no flag. The masked input names it; the timed stop still runs.
static void testLimitInputWitness() {
    auto plain = velocity(); trigger(plain); Ess::PreparedVelocity work;
    assert(Ess::nextVelocity(plain, plain.eligibleUs, work) && work.count == 2);
    auto c = inputRun(2); // X1 positive limit, active high.
    observeRun(c, 4, 0); assert(c.runningObserved && !c.limitInputObserved && c.outcome == ActionOutcome::NONE);
    observeRun(c, 4, 2);
    assert(c.limitInputObserved && c.rawInputs == 2 && c.state == ActionState::ACTIVE && c.needsStop &&
        c.status.detail == static_cast<int32_t>(VelocityError::LIMIT_INPUT));
    auto witness = c.limitInputEvidence; assert(witness.length == 11);
    observeRun(c, 0, 2); assert(c.stoppedEarly && c.phase == Ess::VelocityPhase::OBSERVING);
    checkRetained(c, VelocityError::LIMIT_INPUT, witness, finishRun(c, 0, 2, 0));
    // Active-low mapping, and an input outside the mask is no witness.
    c = inputRun(4, 4); observeRun(c, 4, 4); observeRun(c, 4, 7); assert(!c.limitInputObserved);
    observeRun(c, 4, 0); assert(c.limitInputObserved); witness = c.limitInputEvidence;
    checkRetained(c, VelocityError::LIMIT_INPUT, witness, finishRun(c, 0, 0, 0));
    c = inputRun(2); observeRun(c, 4, 13); observeRun(c, 0, 13); witness = c.stoppedEvidence;
    checkRetained(c, VelocityError::STOPPED_EARLY, witness, finishRun(c, 0, 13, 0));
    assert(!c.limitInputObserved);
    // Same report: STOP_INPUT, then LIMIT_INPUT, then SOFT_LIMIT, then STOPPED_EARLY.
    c = inputRun(2, 0, 8); observeRun(c, 4, 0); observeRun(c, 0x20, 10); witness = c.stopInputEvidence;
    assert(c.stopInputObserved && c.limitInputObserved && c.softLimitObserved && c.stoppedEarly);
    checkRetained(c, VelocityError::STOP_INPUT, witness, finishRun(c, 0x20, 10, 0x20));
    c = inputRun(2); observeRun(c, 4, 0); observeRun(c, 0x40, 2); witness = c.limitInputEvidence;
    checkRetained(c, VelocityError::LIMIT_INPUT, witness, finishRun(c, 0x40, 2, 0x40));
    // Across reports the first retained reason stays.
    c = inputRun(2); observeRun(c, 4, 0); observeRun(c, 0x24, 0); witness = c.softLimitEvidence;
    observeRun(c, 0x20, 2); assert(c.limitInputObserved);
    checkRetained(c, VelocityError::SOFT_LIMIT, witness, finishRun(c, 0x20, 2, 0x20));
    // A limit that a successful run never reported leaves it successful.
    c = inputRun(2);
    assert(finishRun(c, 4, 1, 0) == 1 && c.state == ActionState::SUCCEEDED && !c.limitInputObserved && c.rawInputs == 1);
}
int main() {
    testExpiredPollCopiesFailurePrefix();
    testPollClosureKeepsOverallDeadline();
    testWriteClosureBoundaries();
    testObservationDispatchAndSettlementDeadlines(); testRebindOnlyTheUnsentOwnedStop();
    testWriteReplyClassification(); testObservationClosingAfterDurationEndsTheBudget(); testPollBudgetMustCoverDuration();
    testOptionalAgePolicy();
    testGoldenFramesCommonParityAndFiniteStop(); testRejectedParametersUnchanged(); testSignRangesAndLatchedSettings();
    testFailuresAndLocalCancellation(); testCheckedRepliesAndEnvelopePreservation(); testDeadlinesActivityAndDelayedService();
    testBorrowedAndOversizedEvidence();
    testSharedNumericPreparation(); testAccelerationRampWords();
    testBoundedStopAndPreservedPrimaryFailure();
    testSoftLimitFlags(); testLimitInputWitness();
}
