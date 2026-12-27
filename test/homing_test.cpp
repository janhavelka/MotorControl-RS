// SPDX-License-Identifier: MIT
#include <MotorControlRS/profiles/ess_rs/Homing.h>
#include "ActionEvidenceChecks.h"
#include "TestCrc.h"
#include <cassert>
#include <cstring>
#include <limits>
#include <vector>
using namespace MotorControlRS;
namespace Ess = MotorControlRS::ESS_RS;
namespace {
template<class T> struct Saved {
    unsigned char bytes[sizeof(T)];
    explicit Saved(const T& c) { std::memcpy(bytes, &c, sizeof(T)); }
    void check(const T& c) const { assert(std::memcmp(bytes, &c, sizeof(T)) == 0); }
};
using TestCrc::appendCrc;
AxisConfig axis() { AxisConfig a; a.target.id = 3; a.target.address = 1; a.target.generation = 4; a.generation = 7; return a; }
Ess::HomeRequest request(Ess::HomingMethod method = Ess::HomingMethod::METHOD_35) {
    Ess::HomeRequest r; r.configurationGeneration = 7; r.method = method; return r;
}
Ess::HomePrerequisites prerequisites(Ess::HomingMethod method = Ess::HomingMethod::METHOD_35) {
    Ess::HomePrerequisites p; p.target = axis().target; p.configurationGeneration = 7;
    p.qualifiedMethod = method; p.qualifiedSearchSpeed = 60;
    p.qualifiedReturnSpeed = 30; p.qualifiedRampTime = 100;
    p.methodQualified = p.nativeRatesQualified = p.nativeRampQualified = p.zeroOffsetQualified = true;
    p.auxiliaryQualified = p.inputsQualified = p.indexQualified = p.readinessQualified = true;
    p.referenceSemanticsQualified = true; p.observedUs = 80; p.maximumAgeUs = 1000; p.rawMotion = 1; return p;
}
ActionOptions options() { ActionOptions o; o.pollIntervalUs = 100; o.maxPolls = 6; return o; }
Ess::HomeContext home(Ess::HomingMethod method = Ess::HomingMethod::METHOD_35, uint16_t baseline = 1, uint64_t deadline = 10000) {
    Ess::HomeContext c; auto p = prerequisites(method); p.rawMotion = baseline;
    assert(Ess::prepareHome(c, axis(), 12, request(method), p, 100, deadline, options())); return c;
}
ActionEvent local(const Ess::HomeContext& c, ReadEventKind kind) {
    ActionEvent e; e.transport.target = c.target; e.transport.operationId = c.operationId;
    e.transport.step = c.step; e.transport.kind = kind; return e;
}
ActionEvent frame(const Ess::HomeContext& c, const std::vector<uint8_t>& b, uint64_t at) {
    auto e = local(c, ReadEventKind::FRAME); e.transport.frame = b.data(); e.transport.length = b.size();
    e.transport.txAccepted = c.step == 0 ? 21 : 8;
    e.transport.qualified = e.responseConfirmed = e.txComplete = true;
    e.transport.earliestUs = at; e.transport.latestUs = at + 10; return e;
}
std::vector<uint8_t> reply(const Ess::HomeContext& c, uint16_t flags = 1, uint16_t alarm = 0) {
    std::vector<uint8_t> b;
    if (c.step == 0) b = {1, 16, 0, 0x31, 0, 6};
    else if (c.step == 1) b = {1, 6, 0, 0x27, 0, 16};
    else if (c.phase == Ess::HomePhase::ZERO_CHECK) b = {1, 3, 4, 0, 0, 0, 0};
    else b = {1, 3, 4, static_cast<uint8_t>(alarm >> 8), static_cast<uint8_t>(alarm),
        static_cast<uint8_t>(flags >> 8), static_cast<uint8_t>(flags)};
    if (c.step >= 2 && c.phase != Ess::HomePhase::ZERO_CHECK && c.prerequisites.observeInputs) {
        b[2] = 6; b.push_back(0); b.push_back(0);
    }
    appendCrc(b); return b;
}
void consume(Ess::HomeContext& c, uint16_t flags = 1, uint16_t alarm = 0) {
    const auto b = reply(c, flags, alarm); const auto at = c.eligibleUs + 20;
    assert(Ess::advanceHome(c, frame(c, b, at), at + 20));
}
void trigger(Ess::HomeContext& c) { consume(c); consume(c); assert(c.step == 2 && c.phase == Ess::HomePhase::OBSERVING); }
void done(const Ess::HomeContext& c) {
    Ess::PreparedHome p; assert(Ess::nextHome(c, c.servicedUs, p));
    assert(p.kind == Ess::ActionWork::DONE && p.length == 0);
}
void testDescriptorsAndNoTraffic() {
    const int values[] = {-4,-3,-2,-1,1,2,3,4,5,6,7,8,9,10,11,12,13,14,17,18,19,20,21,22,23,24,25,26,27,28,29,30,33,34,35};
    const uint8_t inputs[] = {0,0,0,0,4,2,1,1,1,1,3,3,3,3,5,5,5,5,4,2,1,1,1,1,3,3,3,3,5,5,5,5,0,0,0};
    auto c = home();
    for (uint8_t i = 0; i < Ess::HOME_METHOD_COUNT; ++i) {
        const auto* d = Ess::homeMethodAt(i); assert(d && static_cast<int>(d->method) == values[i]);
        assert(Ess::homeMethod(d->method) == d && d->requiredInputs == inputs[i] && d->reason && *d->reason);
        assert(d->requiresIndex == ((values[i] >= 1 && values[i] <= 14) || values[i] == 33 || values[i] == 34));
        assert(d->moves == (values[i] != 35));
        if (values[i] >= 33 || (values[i] >= 1 && values[i] <= 14) || (values[i] >= 17 && values[i] <= 30))
            assert(d->support == Ess::HomeSupport::IMPLEMENTED);
        else {
            const Saved<Ess::HomeContext> saved(c);
            const auto status = Ess::prepareHome(c, axis(), 12, request(d->method), prerequisites(), 100, 10000);
            assert(!status && status.code == Err::UNSUPPORTED); saved.check(c);
            assert(d->support == Ess::HomeSupport::UNRESOLVED);
        }
    }
    assert(!Ess::homeMethodAt(35));
    for (int value : {0,15,16,31,32,36,-5}) {
        const auto method = static_cast<Ess::HomingMethod>(value);
        assert(!Ess::homeMethod(method));
        const Saved<Ess::HomeContext> saved(c);
        const auto status = Ess::prepareHome(c, axis(), 12, request(method), prerequisites(), 100, 10000);
        assert(!status && status.detail == static_cast<int32_t>(Ess::HomeError::INVALID_METHOD)); saved.check(c);
    }
}
void testPreparationAndBounds() {
    auto c = home();
    for (unsigned fault = 0; fault < 30; ++fault) {
        auto a = axis(); auto r = request(); auto p = prerequisites(); auto o = options();
        uint32_t id = 12; uint64_t deadline = 10000;
        switch (fault) {
        case 0: a.target.address = 248; break;
        case 1: a.target.id = 0; break;
        case 2: a.target.generation = 0; break;
        case 3: id = 0; break;
        case 4: deadline = 100; break;
        case 5: o.maxPolls = 0; break;
        case 6: o.maxPolls = 65; break;
        case 7: o.pollIntervalUs = 0; break;
        case 8: ++p.target.id; break;
        case 9: ++p.target.address; break;
        case 10: ++p.target.generation; break;
        case 11: ++p.configurationGeneration; break;
        case 12: ++r.configurationGeneration; break;
        case 13: r.offset = 1; break;
        case 14: p.zeroOffsetQualified = false; break;
        case 15: p.auxiliaryQualified = false; break;
        case 16: p.auxiliary = Ess::HomingAuxiliary::MOVE_OFFSET_SET_ZERO; break;
        case 17: r.searchSpeed = 4; break;
        case 18: r.searchSpeed = 3001; break;
        case 19: r.returnSpeed = 4; break;
        case 20: r.returnSpeed = 301; break;
        case 21: r.rampTime = 29; break;
        case 22: r.rampTime = 2001; break;
        case 23: p.nativeRatesQualified = false; break;
        case 24: p.nativeRampQualified = false; break;
        case 25: p.inputsQualified = false; break;
        case 26: p.methodQualified = false; break;
        case 27: p.readinessQualified = false; break;
        case 28: p.observedUs = 101; break;
        case 29: p.maximumAgeUs = 20; break;
        }
        const Saved<Ess::HomeContext> saved(c);
        assert(!Ess::prepareHome(c, a, id, r, p, 100, deadline, o)); saved.check(c);
    }
    for (int64_t offset : {std::numeric_limits<int64_t>::min(), int64_t(-0xFFFFFFF), int64_t(-1), int64_t(1), int64_t(0xFFFFFFF), std::numeric_limits<int64_t>::max()}) {
        auto r = request(); r.offset = offset; const Saved<Ess::HomeContext> saved(c);
        const auto s = Ess::prepareHome(c, axis(), 12, r, prerequisites(), 100, 10000);
        assert(!s && s.detail == static_cast<int32_t>(Ess::HomeError::UNRESOLVED_OFFSET)); saved.check(c);
    }
    for (uint16_t bad : {4,8,16,32,64}) {
        auto p = prerequisites(); p.rawMotion = bad; const Saved<Ess::HomeContext> saved(c);
        assert(!Ess::prepareHome(c, axis(), 12, request(), p, 100, 10000)); saved.check(c);
    }
    auto p = prerequisites(); p.indexQualified = false;
    for (auto method : {Ess::HomingMethod::METHOD_33, Ess::HomingMethod::METHOD_34}) {
        p.qualifiedMethod = method;
        const Saved<Ess::HomeContext> saved(c);
        const auto missingIndex = Ess::prepareHome(c, axis(), 12, request(method), p, 100, 10000);
        assert(!missingIndex && missingIndex.detail == static_cast<int32_t>(Ess::HomeError::INDEX_REQUIRED)); saved.check(c);
    }
    // Current mechanical origin needs no Z or external input fixture.
    p.qualifiedMethod = Ess::HomingMethod::METHOD_35;
    assert(Ess::prepareHome(c, axis(), 12, request(), p, 100, 10000));
    auto r = request(); r.searchSpeed = 3000; r.returnSpeed = 300; r.rampTime = 2000;
    p = prerequisites(); p.qualifiedSearchSpeed = r.searchSpeed;
    p.qualifiedReturnSpeed = r.returnSpeed; p.qualifiedRampTime = r.rampTime;
    assert(Ess::prepareHome(c, axis(), 12, r, p, 100, 10000));
    r.searchSpeed = r.returnSpeed = 5; r.rampTime = 30;
    p.qualifiedSearchSpeed = r.searchSpeed; p.qualifiedReturnSpeed = r.returnSpeed; p.qualifiedRampTime = r.rampTime;
    assert(Ess::prepareHome(c, axis(), 12, r, p, 100, 10000));
}
void testExactQualificationCannotBeReused() {
    auto c = home(); const auto p = prerequisites();
    for (unsigned change = 0; change < 5; ++change) {
        auto r = request();
        switch (change) {
        case 0: r.method = Ess::HomingMethod::METHOD_33; break;
        case 1: r.method = Ess::HomingMethod::METHOD_34; break;
        case 2: r.searchSpeed = 3000; break;
        case 3: r.returnSpeed = 300; break;
        case 4: r.rampTime = 2000; break;
        }
        const Saved<Ess::HomeContext> saved(c);
        const auto status = Ess::prepareHome(c, axis(), 12, r, p, 100, 10000);
        assert(!status && status.detail == static_cast<int32_t>(Ess::HomeError::QUALIFICATION_MISMATCH)); saved.check(c);
    }
    // Even all true flags do not give default-zero word witnesses a meaning.
    auto missing = p; missing.qualifiedSearchSpeed = missing.qualifiedReturnSpeed = missing.qualifiedRampTime = 0;
    const Saved<Ess::HomeContext> saved(c);
    const auto status = Ess::prepareHome(c, axis(), 12, request(), missing, 100, 10000);
    assert(!status && status.detail == static_cast<int32_t>(Ess::HomeError::QUALIFICATION_MISMATCH)); saved.check(c);
    // Independent qualification can admit the exact reviewed request afterward.
    auto qualified = prerequisites(Ess::HomingMethod::METHOD_33);
    qualified.qualifiedSearchSpeed = 3000; qualified.qualifiedReturnSpeed = 300; qualified.qualifiedRampTime = 2000;
    auto r = request(Ess::HomingMethod::METHOD_33); r.searchSpeed = 3000; r.returnSpeed = 300; r.rampTime = 2000;
    assert(Ess::prepareHome(c, axis(), 12, r, qualified, 100, 10000));
    assert(c.prerequisites.qualifiedMethod == r.method && c.words[1] == qualified.qualifiedSearchSpeed &&
        c.words[2] == qualified.qualifiedReturnSpeed && c.words[3] == qualified.qualifiedRampTime);
}
void testExactWireAndReference() {
    auto c = home(); Ess::PreparedHome work;
    assert(Ess::nextHome(c, 100, work));
    const uint8_t expected[] = {1,16,0,0x31,0,6,12,0,35,0,60,0,30,0,100,0,0,0,0};
    assert(work.length == 21 && work.reg == 0x31 && work.count == 6 && work.write);
    assert(std::memcmp(work.bytes, expected, sizeof(expected)) == 0);
    Ess::PreparedHome repeated; assert(Ess::nextHome(c, 100, repeated));
    assert(repeated.step == work.step && std::memcmp(repeated.bytes, work.bytes, work.length) == 0);
    Ess::HomeContext common;
    assert(MotorControlRS::prepareHome(common, axis(), 12, request(), prerequisites(), 100, 10000, options()));
    assert(Ess::nextHome(common, 100, repeated) && std::memcmp(repeated.bytes, work.bytes, work.length) == 0);
    consume(c); assert(c.stagingApplied && c.setupExecution == ActionExecution::ACKNOWLEDGED);
    assert(Ess::nextHome(c, c.servicedUs, work) && work.reg == 0x27 && work.value == 16);
    consume(c); assert(c.execution == ActionExecution::ACKNOWLEDGED && c.completion == ActionCompletion::NOT_OBSERVED);
    AxisReference ref; ref.nativePosition = 123; const Saved<AxisReference> saved(ref);
    assert(!Ess::getHomeReference(c, c.servicedUs, 1000, ref)); saved.check(ref);
    assert(Ess::nextHome(c, c.servicedUs, work) && work.kind == Ess::ActionWork::WAIT && !work.length);
    const uint64_t completeReadEligible = c.eligibleUs;
    consume(c, 3); assert(c.phase == Ess::HomePhase::ZERO_CHECK && !c.runningObserved);
    assert(c.rawMotion == 3 && c.completionObservedUs == completeReadEligible);
    assert(Ess::nextHome(c, c.eligibleUs, work) && work.reg == 0xA && work.count == 2);
    consume(c); assert(c.state == ActionState::SUCCEEDED && c.completion == ActionCompletion::OBSERVED); done(c);
    assert(Ess::getHomeReference(c, c.servicedUs, 1000, ref));
    assert(ref.nativePosition == 0 && ref.nativeKnown && ref.stationary && ref.idle && ref.observedUs == completeReadEligible);
    assert(ref.configurationGeneration == 7 && ref.target.id == 3 && ref.source == ScaleSource::QUALIFIED);
    assert(!axis().originKnown); // Host origin remains separate.
    assert(Ess::getHomeReference(c, completeReadEligible + 100000, 0, ref));
    assert(ref.maximumAgeUs == 0 && ref.observedUs == completeReadEligible);
    assert(!Ess::getHomeReference(c, c.servicedUs - 1, 0, ref));
    const Saved<AxisReference> retained(ref);
    assert(!Ess::getHomeReference(c, completeReadEligible + 1000, 1000, ref)); retained.check(ref);
    c.prerequisites.referenceSemanticsQualified = false;
    assert(!Ess::getHomeReference(c, c.servicedUs, 1000, ref)); retained.check(ref);
}
void testCorrelatedTransitions() {
    auto c = home(Ess::HomingMethod::METHOD_35, 3); trigger(c);
    consume(c, 3); assert(c.state == ActionState::ACTIVE && !c.homedLowObserved);
    const auto firstLowEligibility = c.eligibleUs;
    consume(c, 1); const auto firstLow = c.lowEvidence;
    consume(c, 1); assert(c.lowEvidence.step == firstLow.step && c.lowEvidence.latestUs == firstLow.latestUs);
    assert(c.lowObservedUs == firstLowEligibility);
    consume(c, 3); assert(c.phase == Ess::HomePhase::ZERO_CHECK); consume(c); done(c);
    for (auto method : {Ess::HomingMethod::METHOD_33, Ess::HomingMethod::METHOD_34}) {
        c = home(method, 3); trigger(c);
        consume(c, 3); assert(!c.runningObserved && !c.homedLowObserved);
        consume(c, 6); // Running with stale latched HOMED does not prove a new home.
        consume(c, 3); assert(c.phase == Ess::HomePhase::OBSERVING);
        consume(c, 4); assert(c.lowEvidence.length == 9 && c.lowEvidence.step == c.step - 1);
        consume(c, 3); assert(c.phase == Ess::HomePhase::ZERO_CHECK);
        consume(c); assert(c.state == ActionState::SUCCEEDED); done(c);
        // Bench evidence: after a fast stop of a plain move the drive completes a home at
        // status 2, HOMED without IN_POSITION. Position zero still has to be read.
        c = home(method); trigger(c); consume(c, 4); consume(c, 2);
        assert(c.phase == Ess::HomePhase::ZERO_CHECK);
        consume(c); assert(c.state == ActionState::SUCCEEDED); done(c);
        c = home(method); trigger(c); consume(c, 1); consume(c, 3);
        assert(c.phase == Ess::HomePhase::OBSERVING); // No new search activity.
    }
    c = home(Ess::HomingMethod::METHOD_35, 3); trigger(c);
    for (unsigned n = 0; n < c.options.maxPolls; ++n) consume(c, 3);
    assert(c.outcome == ActionOutcome::OBSERVATION_LIMIT && c.completion == ActionCompletion::NOT_OBSERVED); done(c);
    c = home(Ess::HomingMethod::METHOD_33); trigger(c); consume(c, 4); consume(c, 1);
    assert(c.state == ActionState::ACTIVE); // Interrupted search cannot establish a reference.
    auto e = local(c, ReadEventKind::CANCEL); assert(Ess::advanceHome(c, e, c.servicedUs));
    assert(c.uncertain && c.completion == ActionCompletion::NOT_OBSERVED); done(c);
    // Method35 has no search trajectory. Unexpected activity can never be
    // turned into a reference by a later homed/stopped report.
    for (uint16_t flags : {4, 6}) {
        c = home(); trigger(c); consume(c, flags);
        assert(c.state == ActionState::FAILED && c.outcome == ActionOutcome::REPLY_ERROR);
        assert(c.status.detail == static_cast<int32_t>(Ess::HomeError::UNEXPECTED_ACTIVITY));
        assert(c.uncertain && c.rawMotion == flags && c.completion == ActionCompletion::NOT_OBSERVED);
        AxisReference reference; reference.nativePosition = 123; const Saved<AxisReference> saved(reference);
        assert(!Ess::getHomeReference(c, c.servicedUs, 1000, reference)); saved.check(reference);
        const auto after = reply(c, 3); const auto event = frame(c, after, c.servicedUs + 20);
        const Saved<Ess::HomeContext> failed(c);
        assert(!Ess::advanceHome(c, event, c.servicedUs + 40)); failed.check(c); done(c);
    }
}
void testFailuresAndEnvelopes() {
    auto c = home(); const auto b = reply(c); auto e = frame(c, b, 120);
    for (unsigned fault = 0; fault < 10; ++fault) {
        auto bad = e;
        switch (fault) {
        case 0: ++bad.transport.target.id; break;
        case 1: ++bad.transport.target.generation; break;
        case 2: ++bad.transport.operationId; break;
        case 3: ++bad.transport.step; break;
        case 4: bad.transport.txAccepted = 22; break;
        case 5: bad.txComplete = false; break;
        case 6: bad.transport.frame = nullptr; break;
        case 7: bad.transport.earliestUs = 99; break;
        case 8: bad.transport.latestUs = 200; break;
        case 9: bad.transport.kind = static_cast<ReadEventKind>(99); break;
        }
        const Saved<Ess::HomeContext> saved(c); assert(!Ess::advanceHome(c, bad, 150)); saved.check(c);
    }
    // Lost setup ACK never stages a trigger and records possible partial application.
    e = local(c, ReadEventKind::TRANSPORT_FAILURE); e.transport.txAccepted = 10;
    const uint8_t partialRx[] = {0x11, 0x22, 0x33};
    e.transport.frame = partialRx; e.transport.length = sizeof(partialRx); e.transport.transportDetail = -12345;
    assert(Ess::advanceHome(c, e, 150)); assert(c.setupExecution == ActionExecution::UNKNOWN && c.uncertain); done(c);
    checkActionTransportEvidence(c.stagingEvidence, e, 0, 150);
    checkActionTransportEvidence(c.failureEvidence, e, 0, 150);
    assert(c.stagingEvidence.frameError == Ess::FrameError::NONE);
    assert(c.stagingEvidence.status.code == Err::ILLEGAL_VALUE);
    assert(c.stagingEvidence.status.detail == static_cast<int32_t>(Ess::HomeError::TRANSPORT_FAILURE));
    assert(std::strcmp(c.stagingEvidence.status.msg, "home transport failed") == 0);
    c = home(); consume(c); e = local(c, ReadEventKind::TRANSPORT_FAILURE);
    e.transport.txAccepted = 8; e.txComplete = true;
    assert(Ess::advanceHome(c, e, c.servicedUs + 20)); assert(c.execution == ActionExecution::UNKNOWN && c.stagingApplied); done(c);
    for (uint16_t flag : {8,16,32,64}) {
        c = home(); trigger(c); consume(c, flag);
        assert(c.status.detail == static_cast<int32_t>(Ess::HomeError::DRIVE_FAULT)); done(c);
    }
    c = home(); trigger(c); consume(c, 3, 0x8000); assert(c.rawAlarm == 0x8000 && c.uncertain); done(c);
    c = home(); trigger(c); consume(c, 3);
    auto nonzero = reply(c); nonzero.resize(7); nonzero[6] = 1; appendCrc(nonzero);
    e = frame(c, nonzero, c.eligibleUs + 20);
    assert(Ess::advanceHome(c, e, c.eligibleUs + 40));
    assert(c.status.detail == static_cast<int32_t>(Ess::HomeError::ZERO_NOT_OBSERVED) && c.completion == ActionCompletion::NOT_OBSERVED); done(c);
    c = home(); auto corrupt = reply(c); corrupt.back() ^= 1; e = frame(c, corrupt, 120);
    assert(Ess::advanceHome(c, e, 150)); assert(c.outcome == ActionOutcome::REPLY_ERROR && c.uncertain); done(c);
    checkActionTransportEvidence(c.stagingEvidence, e, 0, 150);
    assert(c.stagingEvidence.status.code == Err::CRC_ERROR && c.stagingEvidence.frameError == Ess::FrameError::CRC);
    assert(c.stagingEvidence.status.detail == static_cast<int32_t>(Ess::FrameError::CRC));
    assert(std::strcmp(c.stagingEvidence.status.msg, "reply does not match request") == 0);
    c = home(); auto unchecked = reply(c); e = frame(c, unchecked, 120); e.responseConfirmed = false;
    assert(Ess::advanceHome(c, e, 150)); assert(c.outcome == ActionOutcome::UNCONFIRMED_RESPONSE); done(c);
    checkActionTransportEvidence(c.stagingEvidence, e, 0, 150);
    assert(c.stagingEvidence.status && c.stagingEvidence.frameError == Ess::FrameError::NONE);
    assert(c.stagingEvidence.status.detail == 0 && !*c.stagingEvidence.status.msg);
}
void testBorrowedAndOversizedEvidence() {
    auto c = home(); auto bytes = reply(c);
    std::memset(c.stagingEvidence.raw, 0xA5, sizeof(c.stagingEvidence.raw));
    std::memcpy(c.stagingEvidence.raw, bytes.data(), bytes.size());
    auto e = frame(c, bytes, 120); e.transport.frame = c.stagingEvidence.raw;
    e.transport.transportDetail = -12345; e.transport.executionUnknown = true;
    assert(Ess::advanceHome(c, e, 140));
    checkActionTransportEvidence(c.stagingEvidence, e, 0, 140);
    assert(std::memcmp(c.stagingEvidence.raw, bytes.data(), bytes.size()) == 0);
    assert(c.stagingEvidence.status && c.stagingEvidence.status.detail == 0);
    assert(!*c.stagingEvidence.status.msg);
    assert(c.stagingEvidence.frameError == Ess::FrameError::NONE);
    // K-02: the copied frame stays intact, while supplied uncertainty outranks its echo.
    assert(c.setupExecution == ActionExecution::UNKNOWN && !c.stagingApplied);
    assert(c.outcome == ActionOutcome::UNCONFIRMED_RESPONSE && c.execution == ActionExecution::NOT_TRANSMITTED);
    c = home(); bytes = reply(c); bytes.resize(40, 0xA5); e = frame(c, bytes, 120);
    assert(Ess::advanceHome(c, e, 140));
    checkActionTransportEvidence(c.stagingEvidence, e, 0, 140);
    checkActionTransportEvidence(c.failureEvidence, e, 0, 140);
    assert(c.stagingEvidence.status.code == Err::FRAME_ERROR);
    assert(c.stagingEvidence.frameError == Ess::FrameError::LENGTH);
    assert(c.stagingEvidence.status.detail == static_cast<int32_t>(Ess::FrameError::LENGTH));
    assert(std::strcmp(c.stagingEvidence.status.msg, "reply does not match request") == 0);
    const Saved<Ess::ActionEvidence> retained(c.failureEvidence);
    std::memset(bytes.data(), 0xAA, bytes.size()); retained.check(c.failureEvidence);
}
void testReadinessAndDelayedEvidence() {
    auto c = home(); consume(c);
    Ess::PreparedHome work; assert(Ess::nextHome(c, c.servicedUs, work) && work.deadlineUs == 1080);
    const Saved<Ess::PreparedHome> saved(work); assert(!Ess::nextHome(c, 1080, work)); saved.check(work);
    auto e = local(c, ReadEventKind::DEADLINE); assert(Ess::advanceHome(c, e, 1080));
    assert(c.stagingApplied && c.execution == ActionExecution::NOT_TRANSMITTED && c.uncertain); done(c);
    c = home(Ess::HomingMethod::METHOD_35, 1, 600); trigger(c); consume(c, 3);
    auto b = reply(c); e = frame(c, b, c.eligibleUs + 20);
    assert(e.transport.latestUs < c.deadlineUs);
    assert(Ess::advanceHome(c, e, 1000)); assert(c.state == ActionState::SUCCEEDED); done(c);
    checkActionTransportEvidence(c.zeroEvidence, e, e.transport.step, 1000);
    assert(c.zeroEvidence.status && c.zeroEvidence.status.detail == 0 && !*c.zeroEvidence.status.msg);
    assert(c.zeroEvidence.frameError == Ess::FrameError::NONE);
    AxisReference reference; assert(!Ess::getHomeReference(c, 1000, 500, reference));
    c = home(Ess::HomingMethod::METHOD_35, 1, 600); trigger(c);
    b = reply(c, 3); e = frame(c, b, c.eligibleUs + 20);
    assert(Ess::advanceHome(c, e, 1000));
    assert(c.state == ActionState::FAILED && c.completion == ActionCompletion::NOT_OBSERVED); done(c);
}
void testUnknownMotionCannotEstablishReference() {
    for (const auto method : {Ess::HomingMethod::METHOD_33, Ess::HomingMethod::METHOD_34, Ess::HomingMethod::METHOD_35}) {
        for (const bool observeInputs : {false, true}) {
            auto p = prerequisites(method);
            p.observeInputs = observeInputs; p.ioObservedUs = p.readbackObservedUs = 80;
            p.rawMotion = 0x8001;
            auto unchanged = home(method);
            const Saved<Ess::HomeContext> saved(unchanged);
            const auto rejected = Ess::prepareHome(unchanged, axis(), 12, request(method), p, 100, 10000, options());
            assert(!rejected && rejected.detail == static_cast<int32_t>(Ess::HomeError::READINESS));
            saved.check(unchanged);
            // Unknown bits cannot supply the low, activity or completion witness.
            for (const uint16_t flags : {uint16_t(0x8000), uint16_t(0x8004), uint16_t(0x8003)}) {
                p.rawMotion = 3; // Require a genuinely new low even for method35.
                Ess::HomeContext c;
                assert(Ess::prepareHome(c, axis(), 12, request(method), p, 100, 10000, options()));
                trigger(c);
                if (flags == 0x8004) consume(c, 1);
                if (flags == 0x8003) consume(c, method == Ess::HomingMethod::METHOD_35 ? 1 : 4);
                const bool priorLow = c.homedLowObserved, priorActivity = c.runningObserved;
                consume(c, flags);
                assert(c.state == ActionState::FAILED && c.outcome == ActionOutcome::REPLY_ERROR &&
                    c.status.code == Err::ILLEGAL_VALUE && c.status.detail == static_cast<int32_t>(Ess::HomeError::READINESS));
                assert(c.rawMotion == flags && c.observationKnown && c.uncertain &&
                    c.homedLowObserved == priorLow && c.runningObserved == priorActivity &&
                    c.completion == ActionCompletion::NOT_OBSERVED && !c.completionEvidence.length);
                assert(c.lastObservation.status && c.failureEvidence.status &&
                    c.failureEvidence.length == (observeInputs ? 11 : 9) &&
                    c.failureEvidence.raw[5] == 0x80 && c.failureEvidence.raw[6] == uint8_t(flags));
                AxisReference reference; reference.nativePosition = 123;
                assert(!Ess::getHomeReference(c, c.servicedUs, 0, reference) && reference.nativePosition == 123);
                done(c); // Terminal contexts yield no replay or zero-check work.
            }
            for (const bool alarmCode : {false, true}) {
                Ess::HomeContext c;
                assert(Ess::prepareHome(c, axis(), 12, request(method), p, 100, 10000, options()));
                trigger(c); consume(c, alarmCode ? 0x8003 : 0x8008, alarmCode ? 1 : 0);
                assert(c.status.detail == static_cast<int32_t>(Ess::HomeError::DRIVE_FAULT) &&
                    c.completion == ActionCompletion::NOT_OBSERVED); // Known faults retain precedence.
            }
        }
    }
}
void testRunningPollInterval() {
    const auto method = Ess::HomingMethod::METHOD_33;
    auto o = options(); o.runningPollIntervalUs = 5000;
    auto start = [&](uint64_t deadline) {
        Ess::HomeContext c;
        assert(Ess::prepareHome(c, axis(), 12, request(method), prerequisites(method), 100, deadline, o));
        trigger(c); return c;
    };
    auto c = start(100000);
    consume(c, 3); assert(c.eligibleUs - c.servicedUs == 100); // Slower only once RUNNING was reported.
    consume(c, 4); assert(c.eligibleUs - c.servicedUs == 100); // The next poll stays prompt.
    consume(c, 4); assert(c.eligibleUs - c.servicedUs == 5000);
    consume(c, 1); assert(c.eligibleUs - c.servicedUs == 5000); // Stays slow through a later stopped report.
    c = start(1000); consume(c, 4); consume(c, 4);
    assert(c.eligibleUs == c.deadlineUs); // The deadline never extends.
    c = start(100000); while (c.state == ActionState::ACTIVE) consume(c, 4);
    assert(c.outcome == ActionOutcome::OBSERVATION_LIMIT && c.polls == o.maxPolls && c.uncertain); // Nor does the poll budget.
    o.runningPollIntervalUs = 0;
    c = start(100000); consume(c, 4); consume(c, 4); assert(c.eligibleUs - c.servicedUs == 100); // Zero is off.
    o.runningPollIntervalUs = 99; Ess::HomeContext unchanged; unchanged.operationId = 77;
    const auto refused = Ess::prepareHome(unchanged, axis(), 12, request(method), prerequisites(method), 100, 100000, o);
    assert(!refused && refused.detail == static_cast<int32_t>(Ess::HomeError::INVALID_OPTIONS) && unchanged.operationId == 77);
}
void testMaximumPollBoundary() {
    for (const bool observeInputs : {false, true}) {
        auto p = prerequisites(Ess::HomingMethod::METHOD_33);
        p.observeInputs = observeInputs; p.ioObservedUs = p.readbackObservedUs = 80;
        auto o = options(); o.maxPolls = 64;
        Ess::HomeContext c;
        assert(Ess::prepareHome(c, axis(), 12, request(Ess::HomingMethod::METHOD_33), p, 100, 10000, o));
        trigger(c);
        for (unsigned i = 0; i < 63; ++i) consume(c, 4);
        consume(c, 3);
        assert(c.polls == 64 && c.step == 66 && c.phase == Ess::HomePhase::ZERO_CHECK);
        Ess::PreparedHome work;
        assert(Ess::nextHome(c, c.eligibleUs, work) && work.step == 66 && work.count == 2 && work.length == 8);
        consume(c); assert(c.state == ActionState::SUCCEEDED && c.polls == 64 && c.zeroEvidence.step == 66);
        done(c);
        assert(Ess::prepareHome(c, axis(), 13, request(Ess::HomingMethod::METHOD_33), p, 100, 10000, o));
        trigger(c);
        for (unsigned i = 0; i < 64; ++i) consume(c, 4);
        assert(c.outcome == ActionOutcome::OBSERVATION_LIMIT && c.polls == 64 && c.step == 65 && !c.zeroEvidence.length);
        done(c);
    }
}
// Source-derived vectors: original function PDF physical p32 (method1), p33
// (method2), p50-51 (method17). CRC literals were calculated independently of
// the production builders. These simulated samples do not observe direction,
// a physical edge, or internal Z; the drive owns the documented trajectories.
struct SwitchCase {
    Ess::HomingMethod method;
    uint16_t functions[2];
    uint8_t inputRole;
    bool index;
    uint8_t staging[21];
};
const SwitchCase LIMIT_CASES[] = {
    // Initially inactive: -H to negative rising, stop/reverse +L; active:
    // directly +L. Both stop at the first internal Z after negative falling.
    {Ess::HomingMethod::METHOD_1, {3,0}, 4, true,
        {1,16,0,49,0,6,12,0,1,0,60,0,30,0,100,0,0,0,0,0x55,0x67}},
    // Initially inactive: +H to positive rising, stop/reverse -L; active:
    // directly -L. Both stop at the first internal Z after positive falling.
    {Ess::HomingMethod::METHOD_2, {2,0}, 2, true,
        {1,16,0,49,0,6,12,0,2,0,60,0,30,0,100,0,0,0,0,0x5A,0x23}},
    // Independently reviewed p50-51: inactive -H to negative rising then +L;
    // active directly +L. Stop at negative falling, with no Z dependency.
    {Ess::HomingMethod::METHOD_17, {3,0}, 4, false,
        {1,16,0,49,0,6,12,0,17,0,60,0,30,0,100,0,0,0,0,0x01,0xA7}},
    // Mirror of 17, p51-52 and the standalone 05 switch experiment: inactive
    // +H to positive rising then -L; active directly -L. Stop at positive
    // falling, with no Z dependency.
    {Ess::HomingMethod::METHOD_18, {2,0}, 2, false,
        {1,16,0,49,0,6,12,0,18,0,60,0,30,0,100,0,0,0,0,0x0E,0xE3}}
};
// Each method word and CRC was derived separately from physical PDF p34-37,
// p52-55 and the documented FC10 window; no production builder supplies it.
const SwitchCase ORIGIN_CASES[] = {
    {Ess::HomingMethod::METHOD_3, {1,0}, 1, true,
        {1,16,0,49,0,6,12,0,3,0,60,0,30,0,100,0,0,0,0,0x5E,0xDF}},
    {Ess::HomingMethod::METHOD_4, {1,0}, 1, true,
        {1,16,0,49,0,6,12,0,4,0,60,0,30,0,100,0,0,0,0,0x44,0xAB}},
    {Ess::HomingMethod::METHOD_5, {1,0}, 1, true,
        {1,16,0,49,0,6,12,0,5,0,60,0,30,0,100,0,0,0,0,0x40,0x57}},
    {Ess::HomingMethod::METHOD_6, {1,0}, 1, true,
        {1,16,0,49,0,6,12,0,6,0,60,0,30,0,100,0,0,0,0,0x4F,0x13}},
    {Ess::HomingMethod::METHOD_19, {1,0}, 1, false,
        {1,16,0,49,0,6,12,0,19,0,60,0,30,0,100,0,0,0,0,0x0A,0x1F}},
    {Ess::HomingMethod::METHOD_20, {1,0}, 1, false,
        {1,16,0,49,0,6,12,0,20,0,60,0,30,0,100,0,0,0,0,0x10,0x6B}},
    {Ess::HomingMethod::METHOD_21, {1,0}, 1, false,
        {1,16,0,49,0,6,12,0,21,0,60,0,30,0,100,0,0,0,0,0x14,0x97}},
    {Ess::HomingMethod::METHOD_22, {1,0}, 1, false,
        {1,16,0,49,0,6,12,0,22,0,60,0,30,0,100,0,0,0,0,0x1B,0xD3}}
};
// Independently transcribed method words from physical p37-43 and p55-61.
// Origin X0 and positive-limit X1 are both required, including easy starts.
const SwitchCase POSITIVE_CASES[] = {
    {Ess::HomingMethod::METHOD_7, {1,2}, 3, true,
        {1,16,0,49,0,6,12,0,7,0,60,0,30,0,100,0,0,0,0,0x4B,0xEF}},
    {Ess::HomingMethod::METHOD_8, {1,2}, 3, true,
        {1,16,0,49,0,6,12,0,8,0,60,0,30,0,100,0,0,0,0,0x7B,0xFB}},
    {Ess::HomingMethod::METHOD_9, {1,2}, 3, true,
        {1,16,0,49,0,6,12,0,9,0,60,0,30,0,100,0,0,0,0,0x7F,0x07}},
    {Ess::HomingMethod::METHOD_10, {1,2}, 3, true,
        {1,16,0,49,0,6,12,0,10,0,60,0,30,0,100,0,0,0,0,0x70,0x43}},
    {Ess::HomingMethod::METHOD_23, {1,2}, 3, false,
        {1,16,0,49,0,6,12,0,23,0,60,0,30,0,100,0,0,0,0,0x1F,0x2F}},
    {Ess::HomingMethod::METHOD_24, {1,2}, 3, false,
        {1,16,0,49,0,6,12,0,24,0,60,0,30,0,100,0,0,0,0,0x2F,0x3B}},
    {Ess::HomingMethod::METHOD_25, {1,2}, 3, false,
        {1,16,0,49,0,6,12,0,25,0,60,0,30,0,100,0,0,0,0,0x2B,0xC7}},
    {Ess::HomingMethod::METHOD_26, {1,2}, 3, false,
        {1,16,0,49,0,6,12,0,26,0,60,0,30,0,100,0,0,0,0,0x24,0x83}}
};
// Each method word is independently read from physical p44-50 and p61-67.
// Literal FC10 vectors include independently calculated CRCs. X0 is origin,
// X1 is negative limit; the required role mask is 5, not the terminal mask 3.
const SwitchCase NEGATIVE_CASES[] = {
    {Ess::HomingMethod::METHOD_11, {1,3}, 5, true,
        {1,16,0,49,0,6,12,0,11,0,60,0,30,0,100,0,0,0,0,0x74,0xBF}},
    {Ess::HomingMethod::METHOD_12, {1,3}, 5, true,
        {1,16,0,49,0,6,12,0,12,0,60,0,30,0,100,0,0,0,0,0x6E,0xCB}},
    {Ess::HomingMethod::METHOD_13, {1,3}, 5, true,
        {1,16,0,49,0,6,12,0,13,0,60,0,30,0,100,0,0,0,0,0x6A,0x37}},
    {Ess::HomingMethod::METHOD_14, {1,3}, 5, true,
        {1,16,0,49,0,6,12,0,14,0,60,0,30,0,100,0,0,0,0,0x65,0x73}},
    {Ess::HomingMethod::METHOD_27, {1,3}, 5, false,
        {1,16,0,49,0,6,12,0,27,0,60,0,30,0,100,0,0,0,0,0x20,0x7F}},
    {Ess::HomingMethod::METHOD_28, {1,3}, 5, false,
        {1,16,0,49,0,6,12,0,28,0,60,0,30,0,100,0,0,0,0,0x3A,0x0B}},
    {Ess::HomingMethod::METHOD_29, {1,3}, 5, false,
        {1,16,0,49,0,6,12,0,29,0,60,0,30,0,100,0,0,0,0,0x3E,0xF7}},
    {Ess::HomingMethod::METHOD_30, {1,3}, 5, false,
        {1,16,0,49,0,6,12,0,30,0,60,0,30,0,100,0,0,0,0,0x31,0xB3}}
};
Ess::HomePrerequisites switchPrerequisites(const SwitchCase& source, bool initiallyActive = false) {
    auto p = prerequisites(source.method);
    p.observeInputs = true; p.ioObservedUs = p.readbackObservedUs = 80;
    for (unsigned slot = 0; slot < 2; ++slot) if (source.functions[slot]) {
        p.inputFunctions[slot] = source.functions[slot]; p.inputWiring[slot] = InputWiring::CONNECTED;
    }
    p.availableInputs = source.inputRole; p.indexQualified = source.index;
    p.rawInputs = initiallyActive ? 1 : 0;
    // Polarity is already applied by the drive; logical validity must not invert.
    p.inputPolarity = 1; p.rawMotion = 3;
    return p;
}
Ess::HomeContext switchHome(const SwitchCase& source, bool initiallyActive = false) {
    Ess::HomeContext c;
    assert(Ess::prepareHome(c, axis(), 12, request(source.method), switchPrerequisites(source, initiallyActive),
        100, 10000, options()));
    return c;
}
void consumeInputs(Ess::HomeContext& c, uint16_t flags, uint16_t inputs) {
    auto bytes = reply(c, flags); bytes.resize(bytes.size() - 2);
    assert(bytes.size() == 9 && bytes[2] == 6);
    bytes[7] = static_cast<uint8_t>(inputs >> 8); bytes[8] = static_cast<uint8_t>(inputs);
    appendCrc(bytes); const auto at = c.eligibleUs + 20;
    assert(Ess::advanceHome(c, frame(c, bytes, at), at + 20));
}
void testLimitBranchesAndVectors() {
    for (const auto& source : LIMIT_CASES) for (const bool initiallyActive : {false, true}) {
        auto c = switchHome(source, initiallyActive); Ess::PreparedHome work;
        assert(c.prerequisites.rawInputs == (initiallyActive ? 1 : 0));
        assert(c.prerequisites.indexQualified == source.index && !c.homedLowObserved);
        assert(Ess::nextHome(c, 100, work));
        assert(work.length == sizeof(source.staging) && work.write && work.reg == 0x31 && work.count == 6);
        assert(std::memcmp(work.bytes, source.staging, sizeof(source.staging)) == 0);
        consume(c);
        const uint8_t triggerBytes[] = {1,6,0,0x27,0,16,0x38,0x0D};
        assert(Ess::nextHome(c, c.eligibleUs, work));
        assert(work.length == sizeof(triggerBytes) && std::memcmp(work.bytes, triggerBytes, sizeof(triggerBytes)) == 0);
        consume(c);
        assert(c.execution == ActionExecution::ACKNOWLEDGED && c.completion == ActionCompletion::NOT_OBSERVED);
        const uint8_t pollBytes[] = {1,3,0,6,0,3,0xE5,0xCA};
        assert(Ess::nextHome(c, c.eligibleUs, work));
        assert(work.length == sizeof(pollBytes) && std::memcmp(work.bytes, pollBytes, sizeof(pollBytes)) == 0);
        if (!initiallyActive) consumeInputs(c, 4, 0);
        consumeInputs(c, 4, 1); // Expected physical limit activation is not a soft-limit fault.
        assert(c.state == ActionState::ACTIVE && c.runningObserved && c.homedLowObserved);
        consumeInputs(c, 4, 0); // Effective release sample; this is not a wire-edge witness.
        consumeInputs(c, 3, 0); assert(c.phase == Ess::HomePhase::ZERO_CHECK);
        assert(c.activityEvidence.length == 11 && c.lowEvidence.length == 11 && c.completionEvidence.length == 11);
        consume(c); assert(c.state == ActionState::SUCCEEDED && !c.uncertain);
        AxisReference reference; assert(Ess::getHomeReference(c, c.servicedUs, 0, reference));
        assert(reference.nativeKnown && reference.nativePosition == 0); done(c);

        // A sampled input transition can be missed completely. Qualified fresh
        // status transitions plus zero still complete; no invented Z/edge proof.
        // Alarm, motion and input words do not promise an atomic snapshot, so
        // an unchanged active input sample alone cannot contradict completion.
        for (const uint16_t sampledInputs : {uint16_t(0), uint16_t(1)}) {
            c = switchHome(source, initiallyActive); trigger(c);
            consumeInputs(c, 4, sampledInputs); consumeInputs(c, 3, sampledInputs); consume(c);
            assert(c.state == ActionState::SUCCEEDED && c.inputsObserved && c.rawInputs == sampledInputs); done(c);
        }
    }
}
void testOriginBranchesAndVectors() {
    struct Branch {
        Ess::HomingMethod method;
        bool initiallyActive;
        uint8_t samples[3];
        uint8_t count;
    };
    // Independent page/branch transcription. Samples are possible logical IO
    // observations, not direction, speed, exact-edge or internal-Z witnesses.
    const Branch branches[] = {
        // p34 method3: inactive +H to rising, reverse -L to falling then first Z;
        // active directly -L to falling then first Z.
        {Ess::HomingMethod::METHOD_3, false, {0,1,0}, 3},
        {Ess::HomingMethod::METHOD_3, true, {1,0,0}, 2},
        // p34-35 method4: inactive +L to rising then first Z; active -H to
        // falling, reverse +L to rising then first Z.
        {Ess::HomingMethod::METHOD_4, false, {0,1,0}, 2},
        {Ess::HomingMethod::METHOD_4, true, {1,0,1}, 3},
        // p35-36 method5: inactive -H to rising, reverse +L to falling then Z;
        // active directly +L to falling then first Z.
        {Ess::HomingMethod::METHOD_5, false, {0,1,0}, 3},
        {Ess::HomingMethod::METHOD_5, true, {1,0,0}, 2},
        // p36-37 method6: inactive -L to rising then first Z; active +H to
        // falling, reverse -L to rising then first Z.
        {Ess::HomingMethod::METHOD_6, false, {0,1,0}, 2},
        {Ess::HomingMethod::METHOD_6, true, {1,0,1}, 3},
        // p52 method19: inactive +H to rising, reverse -L to falling;
        // active directly -L to falling. Neither branch requires Z.
        {Ess::HomingMethod::METHOD_19, false, {0,1,0}, 3},
        {Ess::HomingMethod::METHOD_19, true, {1,0,0}, 2},
        // p52-53 method20: inactive +L to rising; active -H to falling,
        // reverse +L to rising. Stop at the edge without Z.
        {Ess::HomingMethod::METHOD_20, false, {0,1,0}, 2},
        {Ess::HomingMethod::METHOD_20, true, {1,0,1}, 3},
        // p53-54 method21: inactive -H to rising, reverse +L to falling;
        // active directly +L to falling. Stop at the edge without Z.
        {Ess::HomingMethod::METHOD_21, false, {0,1,0}, 3},
        {Ess::HomingMethod::METHOD_21, true, {1,0,0}, 2},
        // p54-55 method22: inactive -L to rising; active +H to falling,
        // reverse -L to rising. Stop at the edge without Z.
        {Ess::HomingMethod::METHOD_22, false, {0,1,0}, 2},
        {Ess::HomingMethod::METHOD_22, true, {1,0,1}, 3}
    };
    unsigned checked = 0;
    for (const auto& source : ORIGIN_CASES) for (const auto& branch : branches) {
        if (branch.method != source.method) continue;
        ++checked;
        auto c = switchHome(source, branch.initiallyActive); Ess::PreparedHome work;
        assert(c.prerequisites.rawInputs == (branch.initiallyActive ? 1 : 0));
        assert(c.prerequisites.indexQualified == source.index && !c.homedLowObserved);
        assert(Ess::nextHome(c, 100, work));
        assert(work.length == sizeof(source.staging) && work.write && work.reg == 0x31 && work.count == 6);
        assert(std::memcmp(work.bytes, source.staging, sizeof(source.staging)) == 0);
        consume(c);
        const uint8_t triggerBytes[] = {1,6,0,0x27,0,16,0x38,0x0D};
        assert(Ess::nextHome(c, c.eligibleUs, work));
        assert(work.length == sizeof(triggerBytes) && std::memcmp(work.bytes, triggerBytes, sizeof(triggerBytes)) == 0);
        consume(c);
        const uint8_t pollBytes[] = {1,3,0,6,0,3,0xE5,0xCA};
        assert(Ess::nextHome(c, c.eligibleUs, work));
        assert(work.length == sizeof(pollBytes) && std::memcmp(work.bytes, pollBytes, sizeof(pollBytes)) == 0);
        for (uint8_t sample = 0; sample < branch.count; ++sample) {
            consumeInputs(c, 4, branch.samples[sample]);
            assert(c.state == ActionState::ACTIVE && c.runningObserved && c.homedLowObserved);
        }
        consumeInputs(c, 3, branch.samples[branch.count - 1]);
        assert(c.phase == Ess::HomePhase::ZERO_CHECK && c.completion == ActionCompletion::NOT_OBSERVED);
        consume(c);
        assert(c.state == ActionState::SUCCEEDED && !c.uncertain);
        assert(c.activityEvidence.length == 11 && c.lowEvidence.length == 11 && c.completionEvidence.length == 11);
        AxisReference reference; assert(Ess::getHomeReference(c, c.servicedUs, 0, reference));
        assert(reference.nativeKnown && reference.nativePosition == 0); done(c);

        // An absent sampled transition (including apparently stuck active IO)
        // cannot diagnose a sensor. Fresh required status and zero still suffice.
        for (const uint16_t sampled : {uint16_t(0), uint16_t(1)}) {
            c = switchHome(source, branch.initiallyActive); trigger(c);
            consumeInputs(c, 4, sampled); consumeInputs(c, 3, sampled); consume(c);
            assert(c.state == ActionState::SUCCEEDED && c.inputsObserved && c.rawInputs == sampled); done(c);
        }
    }
    assert(checked == 16);
}
enum class Start { APPROACHING, BEYOND_ORIGIN, ORIGIN_ACTIVE };
struct Branch {
    Ess::HomingMethod method;
    Start start;
    uint8_t samples[6];
    uint8_t count;
};
template<size_t N, size_t B> void checkSpatialBranches(const SwitchCase (&cases)[N], const Branch (&branches)[B]) {
    unsigned checked = 0;
    for (const auto& source : cases) for (const auto& branch : branches) {
        if (branch.method != source.method) continue;
        ++checked;
        auto p = switchPrerequisites(source, branch.start == Start::ORIGIN_ACTIVE);
        auto o = options(); o.maxPolls = 8; // Six sampled running points plus completion, independently bounded.
        Ess::HomeContext c;
        assert(Ess::prepareHome(c, axis(), 12, request(source.method), p, 100, 10000, o));
        Ess::PreparedHome work; assert(Ess::nextHome(c, 100, work));
        assert(work.length == sizeof(source.staging) && work.count == 6 && work.reg == 0x31);
        assert(std::memcmp(work.bytes, source.staging, sizeof(source.staging)) == 0);
        assert(c.prerequisites.availableInputs == source.inputRole && c.prerequisites.indexQualified == source.index);
        consume(c);
        const uint8_t triggerBytes[] = {1,6,0,0x27,0,16,0x38,0x0D};
        assert(Ess::nextHome(c, c.eligibleUs, work));
        assert(work.length == sizeof(triggerBytes) && std::memcmp(work.bytes, triggerBytes, sizeof(triggerBytes)) == 0);
        consume(c);
        const uint8_t pollBytes[] = {1,3,0,6,0,3,0xE5,0xCA};
        assert(Ess::nextHome(c, c.eligibleUs, work));
        assert(work.length == sizeof(pollBytes) && std::memcmp(work.bytes, pollBytes, sizeof(pollBytes)) == 0);
        for (uint8_t sample = 0; sample < branch.count; ++sample) {
            consumeInputs(c, 4, branch.samples[sample]);
            assert(c.state == ActionState::ACTIVE && c.completion == ActionCompletion::NOT_OBSERVED);
        }
        consumeInputs(c, 3, branch.samples[branch.count - 1]);
        assert(c.phase == Ess::HomePhase::ZERO_CHECK && c.completion == ActionCompletion::NOT_OBSERVED);
        consume(c);
        assert(c.state == ActionState::SUCCEEDED && c.polls == branch.count + 1);
        AxisReference reference; assert(Ess::getHomeReference(c, c.servicedUs, 0, reference));
        assert(reference.nativeKnown && reference.nativePosition == 0); done(c);
        // Neither path nor switch health can be reconstructed from missed or
        // unchanged samples. Qualified status/zero evidence remains sufficient.
        for (uint16_t sampled : {uint16_t(0),uint16_t(1),uint16_t(2),uint16_t(3)}) {
            c = switchHome(source, branch.start == Start::ORIGIN_ACTIVE); trigger(c);
            consumeInputs(c, 4, sampled); consumeInputs(c, 3, sampled); consume(c);
            assert(c.state == ActionState::SUCCEEDED && c.rawInputs == sampled); done(c);
        }
    }
    assert(checked == B && B == 3 * N);
}
void testPositiveBranchesAndVectors() {
    // X0=origin, X1=positive limit. These are possible sampled logical levels,
    // not proof of speed, direction, reversals, exact edge timing or internal Z.
    const Branch branches[] = {
        // p37-39 method7: approaching +H to origin rising, reverse -L to falling;
        // far side +H to limit, reverse -H to origin rising then -L to falling;
        // active directly -L to falling. Each finishes at the first following Z.
        {Ess::HomingMethod::METHOD_7, Start::APPROACHING, {0,1,0}, 3},
        {Ess::HomingMethod::METHOD_7, Start::BEYOND_ORIGIN, {0,2,0,1,0}, 5},
        {Ess::HomingMethod::METHOD_7, Start::ORIGIN_ACTIVE, {1,0}, 2},
        // p39-40 method8: approaching +H to rising, -L to falling, +L to rising;
        // far side +H to limit, -H to rising, -L to falling, +L to rising;
        // active -L to falling then +L to rising. First Z follows final rising.
        // p40(c) says valid, agreeing with its active drawing.
        {Ess::HomingMethod::METHOD_8, Start::APPROACHING, {0,1,0,1}, 4},
        {Ess::HomingMethod::METHOD_8, Start::BEYOND_ORIGIN, {0,2,0,1,0,1}, 6},
        {Ess::HomingMethod::METHOD_8, Start::ORIGIN_ACTIVE, {1,0,1}, 3},
        // p40-42 method9: approaching +H to rising, +L to falling, -L to rising;
        // far side +H to limit, -H to rising/stop, +L to falling, -L to rising;
        // active +L to falling then -L to rising. First Z follows final rising.
        {Ess::HomingMethod::METHOD_9, Start::APPROACHING, {0,1,0,1}, 4},
        {Ess::HomingMethod::METHOD_9, Start::BEYOND_ORIGIN, {0,2,0,1,0,1}, 6},
        {Ess::HomingMethod::METHOD_9, Start::ORIGIN_ACTIVE, {1,0,1}, 3},
        // p42-43 method10: approaching +H to rising, +L to falling; far side
        // +H to limit, -H to rising/stop, +L to falling; active +L to falling.
        // First Z follows falling. p43(c) says invalid but depicts active.
        {Ess::HomingMethod::METHOD_10, Start::APPROACHING, {0,1,0}, 3},
        {Ess::HomingMethod::METHOD_10, Start::BEYOND_ORIGIN, {0,2,0,1,0}, 5},
        {Ess::HomingMethod::METHOD_10, Start::ORIGIN_ACTIVE, {1,0}, 2},
        // p55-57 method23 independently: +H rising/-L falling; far side
        // +H limit/-H rising/-L falling; active -L falling. No index.
        {Ess::HomingMethod::METHOD_23, Start::APPROACHING, {0,1,0}, 3},
        {Ess::HomingMethod::METHOD_23, Start::BEYOND_ORIGIN, {0,2,0,1,0}, 5},
        {Ess::HomingMethod::METHOD_23, Start::ORIGIN_ACTIVE, {1,0}, 2},
        // p57-58 method24 independently: +H rising/-L falling/+L rising;
        // far side +H limit/-H rising/-L falling/+L rising; active -L/+L.
        // Stop at final positive rising without index.
        {Ess::HomingMethod::METHOD_24, Start::APPROACHING, {0,1,0,1}, 4},
        {Ess::HomingMethod::METHOD_24, Start::BEYOND_ORIGIN, {0,2,0,1,0,1}, 6},
        {Ess::HomingMethod::METHOD_24, Start::ORIGIN_ACTIVE, {1,0,1}, 3},
        // p58-60 method25 independently: +H rising/+L falling/-L rising;
        // far side +H limit/-H rising/stop/+L falling/-L rising; active +L/-L.
        // Stop at final negative rising without index.
        {Ess::HomingMethod::METHOD_25, Start::APPROACHING, {0,1,0,1}, 4},
        {Ess::HomingMethod::METHOD_25, Start::BEYOND_ORIGIN, {0,2,0,1,0,1}, 6},
        {Ess::HomingMethod::METHOD_25, Start::ORIGIN_ACTIVE, {1,0,1}, 3},
        // p60-61 method26 independently: +H rising/+L falling; far side
        // +H limit/-H rising/stop/+L falling; active +L falling, no index.
        // p61(c) says invalid but depicts active at origin.
        {Ess::HomingMethod::METHOD_26, Start::APPROACHING, {0,1,0}, 3},
        {Ess::HomingMethod::METHOD_26, Start::BEYOND_ORIGIN, {0,2,0,1,0}, 5},
        {Ess::HomingMethod::METHOD_26, Start::ORIGIN_ACTIVE, {1,0}, 2}
    };
    checkSpatialBranches(POSITIVE_CASES, branches);
}
void testNegativeBranchesAndVectors() {
    // Independently reviewed physical p44-50 and p61-67. X0=origin, X1=negative
    // limit. Sample sequences do not prove the depicted motion or internal Z.
    const Branch branches[] = {
        // 11 p44-45: approach -H O-rise, reverse +L O-fall; far -H limit,
        // reverse +H O-rise, slow +L O-fall; active direct +L O-fall. Then Z.
        {Ess::HomingMethod::METHOD_11, Start::APPROACHING, {0,1,0}, 3},
        {Ess::HomingMethod::METHOD_11, Start::BEYOND_ORIGIN, {0,2,0,1,0}, 5},
        {Ess::HomingMethod::METHOD_11, Start::ORIGIN_ACTIVE, {1,0}, 2},
        // 12 p45-47: approach -H O-rise, +L O-fall, reverse -L O-rise;
        // far -H limit, +H O-rise, slow +L O-fall, reverse -L O-rise;
        // active +L O-fall then -L O-rise. First Z follows negative rising.
        {Ess::HomingMethod::METHOD_12, Start::APPROACHING, {0,1,0,1}, 4},
        {Ess::HomingMethod::METHOD_12, Start::BEYOND_ORIGIN, {0,2,0,1,0,1}, 6},
        {Ess::HomingMethod::METHOD_12, Start::ORIGIN_ACTIVE, {1,0,1}, 3},
        // 13 p47-48: approach -H O-rise, slow -L O-fall, reverse +L O-rise;
        // far -H limit, +H O-rise/stop, -L O-fall, +L O-rise; active -L/+L.
        // First Z follows positive rising. p48(c) says invalid but depicts active.
        {Ess::HomingMethod::METHOD_13, Start::APPROACHING, {0,1,0,1}, 4},
        {Ess::HomingMethod::METHOD_13, Start::BEYOND_ORIGIN, {0,2,0,1,0,1}, 6},
        {Ess::HomingMethod::METHOD_13, Start::ORIGIN_ACTIVE, {1,0,1}, 3},
        // 14 p49-50: approach -H O-rise, slow -L O-fall; far -H limit,
        // reverse +H O-rise/stop, -L O-fall; active direct -L O-fall. Then Z.
        // p50(c) says invalid but its starting position is inside the origin.
        {Ess::HomingMethod::METHOD_14, Start::APPROACHING, {0,1,0}, 3},
        {Ess::HomingMethod::METHOD_14, Start::BEYOND_ORIGIN, {0,2,0,1,0}, 5},
        {Ess::HomingMethod::METHOD_14, Start::ORIGIN_ACTIVE, {1,0}, 2},
        // 27 p61-63: approach -H O-rise, reverse +L O-fall; far -H limit,
        // reverse +H O-rise then +L O-fall; active +L O-fall. No index.
        {Ess::HomingMethod::METHOD_27, Start::APPROACHING, {0,1,0}, 3},
        {Ess::HomingMethod::METHOD_27, Start::BEYOND_ORIGIN, {0,2,0,1,0}, 5},
        {Ess::HomingMethod::METHOD_27, Start::ORIGIN_ACTIVE, {1,0}, 2},
        // 28 p63-64: direct -H O-rise/+L O-fall/-L O-rise; far first -H limit
        // then +H O-rise/+L O-fall/-L O-rise; active +L O-fall/-L O-rise.
        // p63(a) prose is direct but its drawing is far-side; p64's drawing
        // after (b) is direct while (b) prose is far-side. Spatial labels govern.
        {Ess::HomingMethod::METHOD_28, Start::APPROACHING, {0,1,0,1}, 4},
        {Ess::HomingMethod::METHOD_28, Start::BEYOND_ORIGIN, {0,2,0,1,0,1}, 6},
        {Ess::HomingMethod::METHOD_28, Start::ORIGIN_ACTIVE, {1,0,1}, 3},
        // 29 p64-66: approach -H O-rise, slow -L O-fall, +L O-rise;
        // far -H limit, +H O-rise/stop, -L O-fall, +L O-rise; active -L/+L.
        // Stop at positive rising, no Z. p65(c) says invalid; p66 depicts active.
        {Ess::HomingMethod::METHOD_29, Start::APPROACHING, {0,1,0,1}, 4},
        {Ess::HomingMethod::METHOD_29, Start::BEYOND_ORIGIN, {0,2,0,1,0,1}, 6},
        {Ess::HomingMethod::METHOD_29, Start::ORIGIN_ACTIVE, {1,0,1}, 3},
        // 30 p66-67: approach -H O-rise, slow -L O-fall; far -H limit,
        // +H O-rise/stop, reverse -L O-fall; active direct -L O-fall, no Z.
        // p67(c) says invalid while depicting active and direct low-speed exit.
        {Ess::HomingMethod::METHOD_30, Start::APPROACHING, {0,1,0}, 3},
        {Ess::HomingMethod::METHOD_30, Start::BEYOND_ORIGIN, {0,2,0,1,0}, 5},
        {Ess::HomingMethod::METHOD_30, Start::ORIGIN_ACTIVE, {1,0}, 2}
    };
    checkSpatialBranches(NEGATIVE_CASES, branches);
}
template<size_t N> void testSwitchAdmission(const SwitchCase (&cases)[N]) {
    for (const auto& source : cases) {
        auto c = switchHome(source);
        for (unsigned fault = 0; fault < (source.functions[1] ? 40U : 34U); ++fault) {
            auto p = switchPrerequisites(source); auto r = request(source.method);
            switch (fault) {
            case 0: p.observeInputs = false; break;
            case 1: p.availableInputs = 0; break;
            case 2: p.inputFunctions[0] = 0; break;
            case 3: p.inputFunctions[0] = source.functions[0] == 3 ? 2 : 3; break;
            case 4: p.inputWiring[0] = InputWiring::UNCONNECTED; break;
            case 5: p.inputWiring[0] = InputWiring::UNKNOWN; break;
            case 6: p.inputPolarity = 16; break;
            case 7: p.rawInputs = 16; break;
            case 8: p.ioObservedUs = 0; p.maximumAgeUs = 100; break;
            case 9: p.ioObservedUs = 101; break;
            case 10: p.readbackObservedUs = 0; p.maximumAgeUs = 100; break;
            case 11: ++p.target.generation; break;
            case 12: ++p.configurationGeneration; break;
            case 13: ++r.configurationGeneration; break;
            case 14: r.offset = 1; break;
            case 15: r.searchSpeed = 3001; break;
            case 16: r.returnSpeed = 301; break;
            case 17: r.rampTime = 29; break;
            case 18: ++r.searchSpeed; break;
            case 19: p.inputsQualified = false; break;
            case 20: p.methodQualified = false; break;
            case 21: p.qualifiedUs = 0; p.qualificationMaximumAgeUs = 100; break;
            case 22: p.observedUs = 101; break;
            case 23: p.inputFunctions[0] = source.functions[0] == 2 ? 3 : 2; break;
            case 24: p.auxiliary = static_cast<Ess::HomingAuxiliary>(12); break; // Choices 0-11 are admitted (wired bench 12).
            case 25: p.auxiliaryQualified = false; break;
            case 26: p.zeroOffsetQualified = false; break;
            case 27: p.nativeRatesQualified = false; break;
            case 28: p.nativeRampQualified = false; break;
            case 29: ++r.returnSpeed; break;
            case 30: ++r.rampTime; break;
            case 31: p.qualifiedMethod = Ess::HomingMethod::METHOD_35; break;
            case 32: ++p.target.id; break;
            case 33: {
                // Host policy rejects an unneeded active limit, but not origin.
                const uint8_t slot = source.functions[1] ? 2 : 1;
                p.inputFunctions[slot] = source.functions[1] ? (source.functions[1] == 2 ? 3 : 2) : source.functions[0] == 2 ? 3 : 2;
                p.inputWiring[slot] = InputWiring::CONNECTED;
                p.availableInputs |= uint8_t(1u << (p.inputFunctions[slot] - 1));
                p.rawInputs = uint16_t(1u << slot); break;
            }
            case 34: p.inputFunctions[1] = 0; p.availableInputs = 1; break;
            case 35:
                p.inputFunctions[1] = source.functions[1] == 2 ? 3 : 2;
                p.availableInputs = uint8_t(1 | (1u << (p.inputFunctions[1] - 1))); break;
            case 36: p.inputFunctions[1] = 1; p.availableInputs = 1; break;
            case 37: p.inputWiring[1] = InputWiring::UNCONNECTED; p.availableInputs = 1; break;
            case 38: p.inputWiring[1] = InputWiring::UNKNOWN; p.availableInputs = 1; break;
            case 39: p.inputFunctions[0] = 0; p.availableInputs = uint8_t(1u << (source.functions[1] - 1)); break;
            }
            const Saved<Ess::HomeContext> saved(c);
            assert(!Ess::prepareHome(c, axis(), 12, r, p, 100, 10000, options())); saved.check(c);
        }
        auto p = switchPrerequisites(source); p.indexQualified = false;
        const auto result = Ess::prepareHome(c, axis(), 12, request(source.method), p, 100, 10000, options());
        if (source.index) assert(!result && result.detail == static_cast<int32_t>(Ess::HomeError::INDEX_REQUIRED));
        else assert(result && !c.prerequisites.indexQualified); // Non-indexed methods must never inherit a Z prerequisite.
        // A function role is independent of the chosen terminal's bit position.
        // Both polarities already produce logical levels, without host inversion.
        for (uint8_t slot = 0; slot < 4; ++slot) for (uint8_t second = 0; second < 4; ++second)
            for (uint16_t polarity : {uint16_t(0), uint16_t(5), uint16_t(10), uint16_t(15)}) {
                if (source.functions[1] ? second == slot : second != 0) continue;
                p = switchPrerequisites(source);
                for (unsigned i = 0; i < 4; ++i) { p.inputFunctions[i] = 0; p.inputWiring[i] = InputWiring::UNKNOWN; }
                p.inputFunctions[slot] = source.functions[0]; p.inputWiring[slot] = InputWiring::CONNECTED;
                p.rawInputs = uint16_t(1u << slot);
                if (source.functions[1]) {
                    p.inputFunctions[second] = source.functions[1]; p.inputWiring[second] = InputWiring::CONNECTED;
                    p.rawInputs |= uint16_t(1u << second);
                }
                p.inputPolarity = polarity;
                assert(Ess::prepareHome(c, axis(), 12, request(source.method), p, 100, 10000, options()));
                trigger(c); consumeInputs(c, 4, p.rawInputs); consumeInputs(c, 3, 0); consume(c);
                assert(c.state == ActionState::SUCCEEDED); done(c);
            }
    }
}
template<size_t N> void testSwitchIncompleteAndFailedEvidence(const SwitchCase (&cases)[N]) {
    for (const auto& source : cases) {
        for (const uint16_t stuckFlags : {uint16_t(3),uint16_t(4),uint16_t(6),uint16_t(1)}) {
            auto c = switchHome(source, true); trigger(c);
            // Old HOMED/ARRIVED, stuck RUNNING, RUNNING with stale HOMED, or
            // no observed search cannot prove a reference, even with active IO.
            for (unsigned poll = 0; poll < c.options.maxPolls; ++poll) consumeInputs(c, stuckFlags, 1);
            assert(c.outcome == ActionOutcome::OBSERVATION_LIMIT && c.uncertain);
            assert(c.completion == ActionCompletion::NOT_OBSERVED && !c.zeroEvidence.length); done(c);
        }
        for (unsigned fault = 0; fault < 6; ++fault) {
            auto c = switchHome(source); trigger(c); auto bytes = reply(c, 4);
            bytes.resize(bytes.size() - 2);
            if (fault == 0) bytes[0] = 2;
            if (fault == 1) bytes[1] = 4;
            if (fault == 2) bytes[2] = 4;
            if (fault == 3) bytes.pop_back();
            if (fault == 4) bytes.push_back(0);
            appendCrc(bytes); if (fault == 5) bytes.back() ^= 1;
            const auto at = c.eligibleUs + 20;
            assert(Ess::advanceHome(c, frame(c, bytes, at), at + 20));
            assert(c.outcome == ActionOutcome::REPLY_ERROR && !c.runningObserved && !c.homedLowObserved);
            assert(c.completion == ActionCompletion::NOT_OBSERVED); done(c);
        }
        for (const uint16_t flags : {uint16_t(8),uint16_t(16),uint16_t(32),uint16_t(64),uint16_t(0x8004)}) {
            auto c = switchHome(source); trigger(c); consumeInputs(c, flags, 1);
            assert(c.state == ActionState::FAILED && c.uncertain && c.completion == ActionCompletion::NOT_OBSERVED);
            assert(c.status.detail == static_cast<int32_t>(flags == 0x8004 ? Ess::HomeError::READINESS : Ess::HomeError::DRIVE_FAULT)); done(c);
        }
        auto c = switchHome(source); trigger(c); consumeInputs(c, 4, 16);
        assert(c.status.detail == static_cast<int32_t>(Ess::HomeError::INPUT_REQUIRED)); done(c);
        auto p = switchPrerequisites(source);
        const uint8_t unexpectedSlot = source.functions[1] ? 2 : 1;
        p.inputFunctions[unexpectedSlot] = source.functions[1] ? (source.functions[1] == 2 ? 3 : 2) : source.functions[0] == 2 ? 3 : 2;
        p.inputWiring[unexpectedSlot] = InputWiring::CONNECTED;
        p.availableInputs |= uint8_t(1u << (p.inputFunctions[unexpectedSlot] - 1));
        assert(Ess::prepareHome(c, axis(), 12, request(source.method), p, 100, 10000, options()));
        trigger(c); consumeInputs(c, 4, uint16_t(1u << unexpectedSlot));
        assert(c.status.detail == static_cast<int32_t>(Ess::HomeError::INPUT_REQUIRED)); done(c);
        c = switchHome(source); trigger(c); consumeInputs(c, 4, 0); consumeInputs(c, 3, 0);
        auto bytes = reply(c); bytes.resize(bytes.size() - 2); bytes[6] = 1; appendCrc(bytes);
        auto at = c.eligibleUs + 20;
        assert(Ess::advanceHome(c, frame(c, bytes, at), at + 20));
        assert(c.status.detail == static_cast<int32_t>(Ess::HomeError::ZERO_NOT_OBSERVED)); done(c);
        c = switchHome(source); trigger(c);
        assert(Ess::advanceHome(c, local(c, ReadEventKind::DEADLINE), c.deadlineUs));
        assert(c.outcome == ActionOutcome::DEADLINE && c.uncertain); done(c);
        c = switchHome(source); trigger(c); consumeInputs(c, 4, 1);
        assert(Ess::advanceHome(c, local(c, ReadEventKind::CANCEL), c.servicedUs));
        assert(c.outcome == ActionOutcome::CANCELLED && c.uncertain); done(c);
        for (const bool setupAcknowledged : {false, true}) {
            c = switchHome(source); if (setupAcknowledged) consume(c);
            auto event = local(c, ReadEventKind::TRANSPORT_FAILURE);
            event.transport.txAccepted = setupAcknowledged ? 8 : 21; event.txComplete = true;
            assert(Ess::advanceHome(c, event, c.servicedUs + 20));
            assert(c.uncertain && c.completion == ActionCompletion::NOT_OBSERVED &&
                (setupAcknowledged ? c.execution : c.setupExecution) == ActionExecution::UNKNOWN); done(c);
            const Saved<Ess::HomeContext> saved(c); bytes = reply(c);
            assert(!Ess::advanceHome(c, frame(c, bytes, c.servicedUs + 20), c.servicedUs + 40)); saved.check(c);
        }
        c = switchHome(source); trigger(c); bytes = reply(c, 4); at = c.eligibleUs + 20;
        auto oldEvent = frame(c, bytes, at); --oldEvent.transport.operationId;
        const Saved<Ess::HomeContext> saved(c);
        assert(!Ess::advanceHome(c, oldEvent, at + 20)); saved.check(c);
    }
}
void testNegativeCancellationAndUnrelatedEvents() {
    for (const auto& source : NEGATIVE_CASES) for (unsigned phase = 0; phase < 4; ++phase) {
        auto c = switchHome(source);
        if (phase >= 1) consume(c);
        if (phase >= 2) consume(c);
        if (phase >= 3) { consumeInputs(c, 4, 1); consumeInputs(c, 3, 0); }
        const auto bytes = reply(c, 3); const auto at = c.eligibleUs + 20;
        auto event = frame(c, bytes, at);
        for (unsigned field = 0; field < 4; ++field) {
            auto unrelated = event;
            if (field == 0) ++unrelated.transport.operationId;
            if (field == 1) ++unrelated.transport.target.generation;
            if (field == 2) ++unrelated.transport.step;
            if (field == 3) ++unrelated.transport.target.id;
            const Saved<Ess::HomeContext> saved(c);
            assert(!Ess::advanceHome(c, unrelated, at + 20)); saved.check(c);
        }
        // Cancellation itself sends no motor stop; a settled in-flight reply
        // still cannot publish a reference after qualification revocation.
        assert(Ess::revokeHome(c));
        assert(Ess::advanceHome(c, event, at + 20));
        assert(c.outcome == ActionOutcome::CANCELLED && c.qualificationRevoked && c.uncertain);
        assert(c.completion == ActionCompletion::NOT_OBSERVED);
        if (phase == 3) assert(c.zeroEvidence.length == 9 && c.zeroEvidence.responseConfirmed);
        AxisReference reference; reference.nativePosition = 123;
        assert(!Ess::getHomeReference(c, at + 20, 0, reference) && reference.nativePosition == 123);
        const Saved<Ess::HomeContext> saved(c);
        assert(!Ess::advanceHome(c, event, at + 21)); saved.check(c); done(c);
    }
}
}
// X0 origin, X1 positive limit, X2 negative limit, X3 none: the factory defaults (p73-74).
static Ess::HomePrerequisites factoryInputs(Ess::HomingMethod method, uint8_t required, uint16_t inputs = 0) {
    auto p = prerequisites(method); p.observeInputs = true; p.ioObservedUs = p.readbackObservedUs = 80;
    p.inputFunctions[0] = 1; p.inputFunctions[1] = 2; p.inputFunctions[2] = 3;
    for (uint8_t i = 0; i < 3; ++i)
        p.inputWiring[i] = required & (1u << i) ? InputWiring::CONNECTED : InputWiring::UNCONNECTED;
    p.inputWiring[3] = InputWiring::UNCONNECTED;
    p.availableInputs = required; p.rawInputs = inputs; p.rawMotion = 3;
    return p;
}
// Completes after the supplied input sample appears during the run.
static void completesWithSample(Ess::HomeContext& c, bool moving, uint16_t sample) {
    trigger(c);
    consumeInputs(c, moving ? 4 : 1, sample); assert(c.state == ActionState::ACTIVE);
    consumeInputs(c, 3, 0); assert(c.phase == Ess::HomePhase::ZERO_CHECK);
    consume(c); assert(c.state == ActionState::SUCCEEDED && c.completion == ActionCompletion::OBSERVED);
}
// H-01: required inputs come from function manual p32-67. The forbidden limits
// express conservative host policy, not a measured drive response.
static void testPerMethodForbiddenInputs() {
    using M = Ess::HomingMethod;
    const uint16_t ORIGIN = 1, POSITIVE = 2, NEGATIVE = 4;
    const struct { M method; uint8_t required; uint16_t forbidden; } rows[] = {
        {M::METHOD_1, 4, POSITIVE}, {M::METHOD_2, 2, NEGATIVE}, {M::METHOD_17, 4, POSITIVE}, {M::METHOD_18, 2, NEGATIVE},
        {M::METHOD_3, 1, 6}, {M::METHOD_4, 1, 6}, {M::METHOD_5, 1, 6}, {M::METHOD_6, 1, 6},
        {M::METHOD_19, 1, 6}, {M::METHOD_20, 1, 6}, {M::METHOD_21, 1, 6}, {M::METHOD_22, 1, 6},
        {M::METHOD_7, 3, NEGATIVE}, {M::METHOD_8, 3, NEGATIVE}, {M::METHOD_9, 3, NEGATIVE}, {M::METHOD_10, 3, NEGATIVE},
        {M::METHOD_23, 3, NEGATIVE}, {M::METHOD_24, 3, NEGATIVE}, {M::METHOD_25, 3, NEGATIVE}, {M::METHOD_26, 3, NEGATIVE},
        {M::METHOD_11, 5, POSITIVE}, {M::METHOD_12, 5, POSITIVE}, {M::METHOD_13, 5, POSITIVE}, {M::METHOD_14, 5, POSITIVE},
        {M::METHOD_27, 5, POSITIVE}, {M::METHOD_28, 5, POSITIVE}, {M::METHOD_29, 5, POSITIVE}, {M::METHOD_30, 5, POSITIVE},
        {M::METHOD_33, 0, 6}, {M::METHOD_34, 0, 6}, {M::METHOD_35, 0, 0},
    };
    for (const auto& row : rows) {
        const bool moving = row.method != M::METHOD_35;
        for (const uint16_t input : {ORIGIN, POSITIVE, NEGATIVE}) {
            const bool forbidden = row.forbidden & input;
            Ess::HomeContext c; const Saved<Ess::HomeContext> saved(c);
            const Status admitted = Ess::prepareHome(c, axis(), 12, request(row.method), factoryInputs(row.method, row.required, input), 100, 10000, options());
            if (forbidden) { assert(!admitted && admitted.detail == static_cast<int32_t>(Ess::HomeError::INPUT_REQUIRED)); saved.check(c); }
            else assert(admitted);
            assert(Ess::prepareHome(c, axis(), 12, request(row.method), factoryInputs(row.method, row.required), 100, 10000, options()));
            if (forbidden) {
                trigger(c); consumeInputs(c, 4, input);
                assert(c.state == ActionState::FAILED && c.outcome == ActionOutcome::REPLY_ERROR && c.uncertain);
                assert(c.status.detail == static_cast<int32_t>(Ess::HomeError::INPUT_REQUIRED) && c.completion == ActionCompletion::NOT_OBSERVED);
                done(c); // No stop or other traffic is added.
            } else completesWithSample(c, moving, input);
        }
    }
    // Audit scenario: method 17 with origin and negative limit wired, polled on the origin.
    auto p = factoryInputs(M::METHOD_17, 4); p.inputWiring[0] = InputWiring::CONNECTED; p.availableInputs = 5;
    Ess::HomeContext c; assert(Ess::prepareHome(c, axis(), 12, request(M::METHOD_17), p, 100, 10000, options()));
    completesWithSample(c, true, 1);
}
// H-01 host policy: reject active release/stop inputs and driven triggers; allow selectors.
static void testNonHomingInputFunctions() {
    using M = Ess::HomingMethod;
    const auto withFunction = [](M method, uint8_t required, uint16_t function, InputWiring wiring, uint16_t inputs) {
        auto p = factoryInputs(method, required, inputs);
        p.inputFunctions[3] = function; p.inputWiring[3] = wiring; return p;
    };
    const auto rejected = [](M method, const Ess::HomePrerequisites& p) {
        Ess::HomeContext c; const Saved<Ess::HomeContext> saved(c);
        const Status status = Ess::prepareHome(c, axis(), 12, request(method), p, 100, 10000, options());
        assert(!status && status.detail == static_cast<int32_t>(Ess::HomeError::INPUT_REQUIRED)); saved.check(c);
    };
    const struct { M method; uint8_t required; bool moving; } methods[] = {
        {M::METHOD_17, 4, true}, {M::METHOD_33, 0, true}, {M::METHOD_35, 0, false}};
    for (const auto& m : methods) {
        for (const uint16_t function : {uint16_t(4), uint16_t(5), uint16_t(6)}) {
            // Inactive is admitted; active is an interrupt condition at admission and in a poll.
            rejected(m.method, withFunction(m.method, m.required, function, InputWiring::CONNECTED, 8));
            Ess::HomeContext c;
            assert(Ess::prepareHome(c, axis(), 12, request(m.method), withFunction(m.method, m.required, function, InputWiring::CONNECTED, 0), 100, 10000, options()));
            Ess::HomeContext interrupted = c; trigger(interrupted); consumeInputs(interrupted, m.moving ? 4 : 1, 8);
            assert(interrupted.state == ActionState::FAILED && interrupted.uncertain);
            assert(interrupted.status.detail == static_cast<int32_t>(Ess::HomeError::INPUT_REQUIRED));
            done(interrupted); // Reports the condition; adds no stop.
            completesWithSample(c, m.moving, 0);
        }
        for (uint16_t function = 7; function <= 13; ++function) {
            rejected(m.method, withFunction(m.method, m.required, function, InputWiring::CONNECTED, 0));
            rejected(m.method, withFunction(m.method, m.required, function, InputWiring::UNKNOWN, 0));
            rejected(m.method, withFunction(m.method, m.required, function, InputWiring::UNCONNECTED, 8));
            Ess::HomeContext c;
            assert(Ess::prepareHome(c, axis(), 12, request(m.method), withFunction(m.method, m.required, function, InputWiring::UNCONNECTED, 0), 100, 10000, options()));
            Ess::HomeContext interrupted = c; trigger(interrupted); consumeInputs(interrupted, m.moving ? 4 : 1, 8);
            assert(interrupted.state == ActionState::FAILED);
            completesWithSample(c, m.moving, 0);
        }
        for (uint16_t function = 14; function <= 17; ++function) {
            Ess::HomeContext c;
            assert(Ess::prepareHome(c, axis(), 12, request(m.method), withFunction(m.method, m.required, function, InputWiring::CONNECTED, 8), 100, 10000, options()));
            completesWithSample(c, m.moving, 8);
        }
        rejected(m.method, withFunction(m.method, m.required, 18, InputWiring::UNCONNECTED, 0)); // Outside X0..X3's documented 0..17.
    }
}
// H-03: published words come only from a frame the zero decision could use.
static void testZeroWordsPublishOnlyQualifiedFrames() {
    std::vector<uint8_t> nonzero = {1, 3, 4, 0x12, 0x34, 0x56, 0x78}; appendCrc(nonzero);
    for (unsigned fault = 0; fault < 3; ++fault) {
        auto c = home(); trigger(c); consume(c, 3); assert(c.phase == Ess::HomePhase::ZERO_CHECK);
        const auto at = c.eligibleUs + 20; auto e = frame(c, nonzero, at); uint64_t now = at + 20;
        if (fault == 0) e.responseConfirmed = false;
        if (fault == 1) { e.transport.latestUs = c.deadlineUs + 1; now = c.deadlineUs + 2; }
        if (fault == 2) { e.transport.qualified = false; e.transport.earliestUs = e.transport.latestUs = 0; }
        assert(Ess::advanceHome(c, e, now));
        const ActionOutcome expected[] = {ActionOutcome::UNCONFIRMED_RESPONSE, ActionOutcome::DEADLINE, ActionOutcome::TIMING_UNQUALIFIED};
        assert(c.outcome == expected[fault] && c.state == ActionState::FAILED);
        assert(!c.rawPositionWords[0] && !c.rawPositionWords[1]);
        assert(c.zeroEvidence.length == nonzero.size() && !std::memcmp(c.zeroEvidence.raw, nonzero.data(), nonzero.size()));
    }
    auto c = home(); trigger(c); consume(c, 3);
    const auto at = c.eligibleUs + 20;
    assert(Ess::advanceHome(c, frame(c, nonzero, at), at + 20));
    assert(c.status.detail == static_cast<int32_t>(Ess::HomeError::ZERO_NOT_OBSERVED));
    assert(c.rawPositionWords[0] == 0x1234 && c.rawPositionWords[1] == 0x5678);
}
// K-02: exception 05 on either write does not establish a refusal.
static void testWriteReplyClassification() {
    for (uint8_t code : {1, 2, 3, 4, 5, 6, 7, 8, 0x7F}) {
        const auto expected = code <= 7 && code != 5 ? ActionExecution::REJECTED : ActionExecution::UNKNOWN;
        auto staged = home(); std::vector<uint8_t> b = {1, 0x90, code}; appendCrc(b); auto at = staged.eligibleUs + 20;
        assert(Ess::advanceHome(staged, frame(staged, b, at), at + 20));
        assert(staged.setupExecution == expected && staged.outcome == ActionOutcome::REPLY_ERROR && !staged.stagingApplied);
        auto started = home(); consume(started); b = {1, 0x86, code}; appendCrc(b); at = started.eligibleUs + 20;
        assert(Ess::advanceHome(started, frame(started, b, at), at + 20));
        assert(started.execution == expected && started.outcome == ActionOutcome::REPLY_ERROR && started.uncertain);
    }
    auto started = home(); consume(started); auto bytes = reply(started); auto at = started.eligibleUs + 20;
    auto e = frame(started, bytes, at); e.transport.executionUnknown = true;
    assert(Ess::advanceHome(started, e, at + 20));
    assert(started.execution == ActionExecution::UNKNOWN && started.state == ActionState::ACTIVE);
    consume(started, 3); consume(started);
    assert(started.completion == ActionCompletion::OBSERVED && started.outcome == ActionOutcome::UNCONFIRMED_RESPONSE && started.uncertain);
    // H-04, standalone 05: the switch experiment confirmed the positive limit.
    const auto* method18 = Ess::homeMethod(Ess::HomingMethod::METHOD_18);
    assert(method18 && method18->support == Ess::HomeSupport::IMPLEMENTED && method18->requiredInputs == 2 &&
           !method18->requiresIndex && method18->moves);
}
// A plausible trigger echo permits reads, never acknowledgement or a reference.
static void testUnconfirmedTriggerObservation() {
    auto uncertainTrigger = [](Ess::HomeContext& c, unsigned ambiguity) {
        consume(c);
        const auto bytes = reply(c); const auto at = c.eligibleUs + 20;
        auto e = frame(c, bytes, at);
        e.responseConfirmed = ambiguity == 1;
        e.transport.executionUnknown = ambiguity != 0;
        assert(Ess::advanceHome(c, e, at + 20));
        assert(c.execution == ActionExecution::UNKNOWN && c.state == ActionState::ACTIVE && c.step == 2);
        checkActionTransportEvidence(c.triggerEvidence, e, 1, at + 20);
        Ess::PreparedHome work; assert(Ess::nextHome(c, c.eligibleUs, work));
        assert(work.function == 3 && !work.write && work.reg == 6 && work.count == 2);
    };
    for (auto method : {Ess::HomingMethod::METHOD_33, Ess::HomingMethod::METHOD_34, Ess::HomingMethod::METHOD_35})
        for (unsigned ambiguity = 0; ambiguity < 3; ++ambiguity) {
            auto c = home(method); const auto deadline = c.deadlineUs;
            uncertainTrigger(c, ambiguity); const Saved<Ess::ActionEvidence> retained(c.triggerEvidence);
            if (method != Ess::HomingMethod::METHOD_35) consume(c, 4);
            consume(c, 3); assert(c.phase == Ess::HomePhase::ZERO_CHECK);
            consume(c);
            assert(c.completion == ActionCompletion::OBSERVED && c.state == ActionState::FAILED && c.uncertain);
            assert(c.outcome == ActionOutcome::UNCONFIRMED_RESPONSE && c.execution == ActionExecution::UNKNOWN);
            assert(c.deadlineUs == deadline && c.zeroEvidence.status && c.zeroEvidence.responseConfirmed);
            retained.check(c.triggerEvidence); checkSameActionEvidence(c.triggerEvidence,c.failureEvidence);
            AxisReference reference; reference.nativePosition = 123;
            const Saved<AxisReference> unchanged(reference);
            const auto result = Ess::getHomeReference(c, c.servicedUs, 0, reference);
            assert(!result && result.detail == static_cast<int32_t>(Ess::HomeError::REFERENCE_UNQUALIFIED));
            unchanged.check(reference); done(c);
        }
    // Stale high and missing activity still exhaust observation; no zero read.
    for (auto method : {Ess::HomingMethod::METHOD_33, Ess::HomingMethod::METHOD_35}) {
        auto c = home(method, 3); uncertainTrigger(c, 0);
        while (c.state == ActionState::ACTIVE) consume(c, 3);
        assert(c.outcome == ActionOutcome::OBSERVATION_LIMIT && !c.zeroEvidence.length &&
            c.completion == ActionCompletion::NOT_OBSERVED && c.uncertain); done(c);
    }
    auto moving = home(Ess::HomingMethod::METHOD_34); uncertainTrigger(moving, 0); consume(moving, 0);
    while (moving.state == ActionState::ACTIVE) consume(moving, 3);
    assert(moving.homedLowObserved && !moving.runningObserved && moving.outcome == ActionOutcome::OBSERVATION_LIMIT);
    // New faults, cancellation and revocation retain precedence over the old echo.
    for (unsigned failure = 0; failure < 5; ++failure) {
        auto c = home(); uncertainTrigger(c, 0);
        const Saved<Ess::ActionEvidence> retained(c.triggerEvidence);
        if (failure == 0) consume(c, 4);
        else if (failure == 1) assert(Ess::advanceHome(c, local(c, ReadEventKind::CANCEL), c.servicedUs + 1));
        else {
            consume(c, 3); assert(c.phase == Ess::HomePhase::ZERO_CHECK);
            if (failure == 2) assert(Ess::revokeHome(c));
            auto bytes = reply(c);
            if (failure == 3) { bytes.resize(7); bytes[6] = 1; appendCrc(bytes); }
            auto e = frame(c, bytes, c.eligibleUs + 20);
            if (failure == 4) e.responseConfirmed = false;
            assert(Ess::advanceHome(c, e, c.eligibleUs + 40));
        }
        assert(c.state == ActionState::FAILED && c.completion == ActionCompletion::NOT_OBSERVED && c.uncertain);
        const Ess::HomeError expected[] = {Ess::HomeError::UNEXPECTED_ACTIVITY, Ess::HomeError::CANCELLED,
            Ess::HomeError::QUALIFICATION_REVOKED, Ess::HomeError::ZERO_NOT_OBSERVED, Ess::HomeError::UNCONFIRMED_RESPONSE};
        assert(c.status.detail == static_cast<int32_t>(expected[failure]));
        retained.check(c.triggerEvidence); assert(c.failureEvidence.step >= 2); done(c);
    }
    // No continuation after transport loss, malformed echo or unqualified timing.
    for (unsigned failure = 0; failure < 4; ++failure) {
        auto c = home(); consume(c); auto bytes = reply(c); const auto at = c.eligibleUs + 20;
        if (failure == 1) bytes.back() ^= 1;
        auto e = frame(c, bytes, at); e.responseConfirmed = false;
        uint64_t now = at + 20;
        if (failure == 0) { e = local(c, ReadEventKind::TRANSPORT_FAILURE); e.transport.txAccepted = 8; e.txComplete = true; }
        if (failure == 2) { e.transport.qualified = false; e.transport.earliestUs = e.transport.latestUs = 0; }
        if (failure == 3) { e.transport.latestUs = c.prerequisites.observedUs + c.prerequisites.maximumAgeUs + 1; now = e.transport.latestUs; }
        assert(Ess::advanceHome(c, e, now));
        assert(c.state == ActionState::FAILED && c.execution == ActionExecution::UNKNOWN && !c.polls);
        assert(c.completion == ActionCompletion::NOT_OBSERVED && c.failureEvidence.step == 1); done(c);
    }
}
static void testOptionalAgePolicy() {
    const uint64_t now = 100000, deadline = 110000;
    auto p = prerequisites(); p.maximumAgeUs = 0;
    Ess::HomeContext c;
    assert(Ess::prepareHome(c, axis(), 12, request(), p, now, deadline, options()));
    Ess::PreparedHome work;
    assert(Ess::nextHome(c, now, work));
    assert(work.deadlineUs == deadline);
    const Saved<Ess::HomeContext> saved(c);
    p.maximumAgeUs = 1000; assert(!(Ess::prepareHome(c, axis(), 12, request(), p, now, deadline, options()))); saved.check(c);
    p.maximumAgeUs = 0; p.target.generation++;
    assert(!(Ess::prepareHome(c, axis(), 12, request(), p, now, deadline, options()))); saved.check(c);
    p = prerequisites(); p.maximumAgeUs = 0; p.readinessQualified = false;
    assert(!(Ess::prepareHome(c, axis(), 12, request(), p, now, deadline, options()))); saved.check(c);
    p.readinessQualified = true; p.observedUs = now + 1;
    assert(!(Ess::prepareHome(c, axis(), 12, request(), p, now, deadline, options()))); saved.check(c);
    assert(Ess::advanceHome(c, local(c, ReadEventKind::DEADLINE), deadline));
    assert(c.state == ActionState::FAILED && c.outcome == ActionOutcome::DEADLINE);
    assert(Ess::nextHome(c, deadline, work) && work.kind == Ess::ActionWork::DONE && !work.length);
}
// Closure qualifies write evidence; delayed delivery only limits later work.
static void testWriteClosureBoundaries() {
    for (bool triggering : {false, true}) for (int offset : {-1, 0, 1})
        for (uint8_t code : {0, 3, 5}) {
        auto c = home(); if (triggering) consume(c);
        Ess::PreparedHome work; assert(Ess::nextHome(c, c.servicedUs, work));
        const uint64_t closure = work.deadlineUs + offset;
        auto bytes = reply(c);
        if (code) { bytes = {1, static_cast<uint8_t>(triggering ? 0x86 : 0x90), code}; appendCrc(bytes); }
        auto e = frame(c, bytes, closure - 10);
        const uint64_t delivered = work.deadlineUs + 50;
        assert(Ess::advanceHome(c, e, delivered));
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
// Wired bench 10: nonzero offset with method 35 and auxiliary 6 (no offset
// motion, end coordinate = offset) needs offsetQualified; the offset is staged
// with encodeInt32 in offsetOrder; the zero check compares the decoded position
// with the offset exactly. Auxiliary 3 is refused (E2: it runs the offset and
// keeps the running coordinate).
static std::vector<uint8_t> positionReply(uint16_t first, uint16_t second) {
    std::vector<uint8_t> b = {1, 3, 4, static_cast<uint8_t>(first >> 8), static_cast<uint8_t>(first),
                              static_cast<uint8_t>(second >> 8), static_cast<uint8_t>(second)};
    appendCrc(b); return b;
}
static Ess::HomePrerequisites offsetPrerequisites(Ess::WordOrder order) {
    auto p = prerequisites(); p.auxiliary = Ess::HomingAuxiliary::KEEP_POSITION_SET_OFFSET; p.offsetQualified = true;
    p.offsetOrder = order; return p;
}
static void finishOffset(Ess::HomeContext& c, uint16_t first, uint16_t second) {
    consume(c); consume(c); // Staging and trigger acknowledged.
    consume(c, 0); consume(c, 3); assert(c.phase == Ess::HomePhase::ZERO_CHECK); // HOMED low, then high.
    const auto b = positionReply(first, second); const auto at = c.eligibleUs + 20;
    assert(Ess::advanceHome(c, frame(c, b, at), at + 20));
}
static void testNonzeroOffset() {
    using Aux = Ess::HomingAuxiliary;
    using Order = Ess::WordOrder;
    struct Case { int64_t offset; Order order; uint16_t staged[2]; };
    const Case cases[] = {{500, Order::HIGH_WORD_FIRST, {0x0000, 0x01F4}}, {-500, Order::HIGH_WORD_FIRST, {0xFFFF, 0xFE0C}},
                          {0x0FFFFFFF, Order::HIGH_WORD_FIRST, {0x0FFF, 0xFFFF}},
                          {-0x0FFFFFFF, Order::HIGH_WORD_FIRST, {0xF000, 0x0001}}, {0, Order::HIGH_WORD_FIRST, {0, 0}}};
    for (const auto& k : cases) {
        auto p = offsetPrerequisites(k.order); auto r = request(); r.offset = k.offset;
        Ess::HomeContext c; assert(Ess::prepareHome(c, axis(), 12, r, p, 100, 10000, options()));
        assert(c.words[4] == k.staged[0] && c.words[5] == k.staged[1] && c.expectedPosition == k.offset);
        Ess::PreparedHome work; assert(Ess::nextHome(c, 100, work) && work.length == 21);
        assert(work.bytes[15] == (k.staged[0] >> 8) && work.bytes[16] == (k.staged[0] & 0xFF) &&
               work.bytes[17] == (k.staged[1] >> 8) && work.bytes[18] == (k.staged[1] & 0xFF));
        finishOffset(c, k.staged[0], k.staged[1]);
        assert(c.outcome == ActionOutcome::OBSERVED && c.endKnown && c.endPosition == k.offset);
        AxisReference reference; assert(Ess::getHomeReference(c, c.servicedUs, 0, reference) && reference.nativePosition == k.offset);
    }
    // A coordinate one increment off, or the words swapped, fails the home.
    for (const auto& reported : {std::vector<uint16_t>{0x0000, 0x01F5}, std::vector<uint16_t>{0x01F4, 0x0000}}) {
        auto p = offsetPrerequisites(Order::HIGH_WORD_FIRST); auto r = request(); r.offset = 500;
        Ess::HomeContext c; assert(Ess::prepareHome(c, axis(), 12, r, p, 100, 10000, options()));
        finishOffset(c, reported[0], reported[1]);
        assert(c.outcome == ActionOutcome::REPLY_ERROR && c.status.detail == static_cast<int32_t>(Ess::HomeError::ZERO_NOT_OBSERVED));
        AxisReference reference; assert(!Ess::getHomeReference(c, c.servicedUs, 0, reference));
    }
    // Auxiliary 6 forbids RUNNING (no offset motion).
    {
        auto p = offsetPrerequisites(Order::HIGH_WORD_FIRST); auto r = request(); r.offset = 500;
        Ess::HomeContext c; assert(Ess::prepareHome(c, axis(), 12, r, p, 100, 10000, options()));
        consume(c); consume(c); consume(c, 4);
        assert(c.outcome == ActionOutcome::REPLY_ERROR && c.status.detail == static_cast<int32_t>(Ess::HomeError::UNEXPECTED_ACTIVITY));
    }
    // Refusals before any output change.
    auto c = home();
    struct Refusal { Aux auxiliary; bool offset; int64_t value; Ess::HomingMethod method; Ess::HomeError reason; Err code; };
    const Refusal refusals[] = {
        {Aux::KEEP_POSITION_SET_ZERO, true, 500, Ess::HomingMethod::METHOD_35, Ess::HomeError::UNRESOLVED_OFFSET, Err::UNSUPPORTED},
        {Aux::KEEP_POSITION_SET_OFFSET, false, 500, Ess::HomingMethod::METHOD_35, Ess::HomeError::UNRESOLVED_OFFSET, Err::UNSUPPORTED},
        {Aux::KEEP_POSITION_SET_OFFSET, true, 0x10000000, Ess::HomingMethod::METHOD_35, Ess::HomeError::UNRESOLVED_OFFSET, Err::UNSUPPORTED},
        {Aux::KEEP_POSITION_SET_OFFSET, true, -0x10000000, Ess::HomingMethod::METHOD_35, Ess::HomeError::UNRESOLVED_OFFSET, Err::UNSUPPORTED},
        {static_cast<Aux>(12), true, 500, Ess::HomingMethod::METHOD_33, Ess::HomeError::AUXILIARY_REQUIRED, Err::INVALID_CONFIG},
        {Aux::KEEP_POSITION_KEEP_ACTUAL, false, 500, Ess::HomingMethod::METHOD_33, Ess::HomeError::UNRESOLVED_OFFSET, Err::UNSUPPORTED},
        {Aux::MOVE_OFFSET_KEEP_ACTUAL, true, 500, Ess::HomingMethod::METHOD_35, Ess::HomeError::AUXILIARY_REQUIRED, Err::INVALID_CONFIG},
        {Aux::MOVE_OFFSET_SET_OFFSET, true, 500, Ess::HomingMethod::METHOD_35, Ess::HomeError::AUXILIARY_REQUIRED, Err::INVALID_CONFIG},
        {Aux::KEEP_POSITION_KEEP_ACTUAL, true, 500, Ess::HomingMethod::METHOD_35, Ess::HomeError::AUXILIARY_REQUIRED, Err::INVALID_CONFIG},
    };
    for (const auto& k : refusals) {
        auto p = prerequisites(k.method); p.auxiliary = k.auxiliary; p.offsetQualified = k.offset; p.indexQualified = true;
        auto r = request(k.method); r.offset = k.value;
        const Saved<Ess::HomeContext> saved(c);
        const auto status = Ess::prepareHome(c, axis(), 12, r, p, 100, 10000, options());
        assert(!status && status.code == k.code && status.detail == static_cast<int32_t>(k.reason)); saved.check(c);
    }
    auto p = offsetPrerequisites(static_cast<Order>(2)); auto r = request(); r.offset = 500;
    const Saved<Ess::HomeContext> saved(c);
    assert(!Ess::prepareHome(c, axis(), 12, r, p, 100, 10000, options())); saved.check(c);
    // Auxiliary 7 sets zero. A zero offset puts two zero words on the wire in either order.
    for (auto method : {Ess::HomingMethod::METHOD_33, Ess::HomingMethod::METHOD_35}) {
        const auto expected = TestCrc::crc({1, 16, 0, 0x31, 0, 6, 12, 0, static_cast<uint8_t>(method),
                                            0, 60, 0, 30, 0, 100, 0, 0, 0, 0});
        for (auto order : {Order::HIGH_WORD_FIRST, Order::LOW_WORD_FIRST}) {
            auto q = prerequisites(method);
            q.auxiliary = Aux::KEEP_POSITION_SET_ZERO;
            q.offsetOrder = order;
            Ess::HomeContext admitted;
            assert(Ess::prepareHome(admitted, axis(), 12, request(method), q, 100, 10000, options()));
            Ess::PreparedHome work;
            assert(Ess::nextHome(admitted, 100, work));
            assert(work.write && work.reg == 0x31 && work.count == 6 && work.length == expected.size());
            assert(std::memcmp(work.bytes, expected.data(), work.length) == 0);
        }
    }
    // Order 1 is refused before TX wherever the order is used: wired bench 10 E1
    // staged [500,0] at order 1 and the drive held 0x01F40000. Method 35 with
    // auxiliary 6, a moving method with a nonzero offset and auxiliary 7, and a
    // moving method decoding its end pair with a zero offset.
    struct OrderCase { Ess::HomingMethod method; Aux auxiliary; int64_t offset; };
    const OrderCase orderCases[] = {{Ess::HomingMethod::METHOD_35, Aux::KEEP_POSITION_SET_OFFSET, 500},
                                    {Ess::HomingMethod::METHOD_33, Aux::KEEP_POSITION_SET_ZERO, 500},
                                    {Ess::HomingMethod::METHOD_33, static_cast<Aux>(4), 0}};
    for (const auto& k : orderCases) {
        auto q = prerequisites(k.method); q.auxiliary = k.auxiliary; q.offsetQualified = k.offset != 0;
        auto rr = request(k.method); rr.offset = k.offset;
        { Ess::HomeContext admitted; assert(Ess::prepareHome(admitted, axis(), 12, rr, q, 100, 10000, options())); }
        q.offsetOrder = Order::LOW_WORD_FIRST;
        const Saved<Ess::HomeContext> unchanged(c);
        const auto status = Ess::prepareHome(c, axis(), 12, rr, q, 100, 10000, options());
        assert(!status && status.code == Err::UNSUPPORTED &&
               status.detail == static_cast<int32_t>(Ess::HomeError::UNRESOLVED_OFFSET)); unchanged.check(c);
    }
    p.auxiliaryQualified = false; p.offsetOrder = Order::HIGH_WORD_FIRST;
    assert(Ess::checkHomeQualification(p, 100).detail == static_cast<int32_t>(Ess::HomeError::AUXILIARY_REQUIRED));
}
// Wired bench 12: a moving method admits every auxiliary choice 0-11 with a
// zero or a qualified nonzero offset. 0/6 expect the offset, 1/7 zero, 2/8 the
// negated offset; 3-5 and 9-11 publish the observed coordinate. A wrong stored
// order, an unqualified offset or a mismatching end coordinate fails without a
// reference and without changing the caller's context on refusal.
static void testAuxiliaryChoicesWithMovingMethods() {
    using Aux = Ess::HomingAuxiliary;
    using Order = Ess::WordOrder;
    const auto method = Ess::HomingMethod::METHOD_33;
    for (uint16_t choice = 0; choice <= 11; ++choice) {
        assert(Ess::homeEndRule(static_cast<Aux>(choice)) == static_cast<Ess::HomeEndRule>(
            choice % 6 == 0 ? 0 : choice % 6 == 1 ? 1 : choice % 6 == 2 ? 2 : 3));
        for (int64_t offset : {int64_t(0), int64_t(2000), int64_t(-2000)}) {
            auto p = prerequisites(method); p.auxiliary = static_cast<Aux>(choice);
            p.offsetQualified = offset != 0; p.offsetOrder = Order::HIGH_WORD_FIRST;
            auto r = request(method); r.offset = offset;
            Ess::HomeContext c; assert(Ess::prepareHome(c, axis(), 12, r, p, 100, 10000, options()));
            const auto rule = Ess::homeEndRule(p.auxiliary);
            const int32_t expected = rule == Ess::HomeEndRule::OFFSET ? int32_t(offset) :
                rule == Ess::HomeEndRule::NEGATIVE_OFFSET ? int32_t(-offset) : 0;
            assert(c.expectedKnown == (rule != Ess::HomeEndRule::OBSERVED) && c.expectedPosition == expected);
            const uint32_t staged = static_cast<uint32_t>(static_cast<int32_t>(offset));
            assert(c.words[4] == uint16_t(staged >> 16) && c.words[5] == uint16_t(staged & 0xFFFF));
            // Observed choices publish whatever the drive reports; the others need the exact coordinate.
            const int32_t reported = rule == Ess::HomeEndRule::OBSERVED ? 4321 : expected;
            const uint32_t bits = static_cast<uint32_t>(reported);
            trigger(c); consume(c, 4); consume(c, 0); consume(c, 2); assert(c.phase == Ess::HomePhase::ZERO_CHECK);
            const auto b = positionReply(uint16_t(bits >> 16), uint16_t(bits & 0xFFFF)); const auto at = c.eligibleUs + 20;
            assert(Ess::advanceHome(c, frame(c, b, at), at + 20));
            assert(c.outcome == ActionOutcome::OBSERVED && c.endKnown && c.endPosition == reported);
            AxisReference reference;
            assert(Ess::getHomeReference(c, c.servicedUs, 0, reference) && reference.nativePosition == reported);
            if (rule == Ess::HomeEndRule::OBSERVED) continue;
            // One increment off fails without a reference.
            Ess::HomeContext wrong; assert(Ess::prepareHome(wrong, axis(), 12, r, p, 100, 10000, options()));
            trigger(wrong); consume(wrong, 4); consume(wrong, 0); consume(wrong, 2);
            const uint32_t off = static_cast<uint32_t>(reported + 1);
            const auto w = positionReply(uint16_t(off >> 16), uint16_t(off & 0xFFFF)); const auto when = wrong.eligibleUs + 20;
            assert(Ess::advanceHome(wrong, frame(wrong, w, when), when + 20));
            assert(wrong.outcome == ActionOutcome::REPLY_ERROR && wrong.status.detail == static_cast<int32_t>(Ess::HomeError::ZERO_NOT_OBSERVED));
            assert(!Ess::getHomeReference(wrong, wrong.servicedUs, 0, reference));
        }
    }
    // Refusals leave the context unchanged: nonzero offset without the encoding,
    // no zero-offset or offset fact, an invalid word order for a decoding choice,
    // and method 35 with any choice but 7 and 6.
    auto c = home();
    struct Refusal { Aux auxiliary; bool zeroFact, offsetFact; int64_t value; Order order; Ess::HomingMethod method; };
    const Refusal refusals[] = {
        {Aux::KEEP_POSITION_KEEP_ACTUAL, true, false, 2000, Order::HIGH_WORD_FIRST, method},
        {Aux::KEEP_POSITION_SET_ZERO, false, false, 0, Order::HIGH_WORD_FIRST, method},
        {Aux::KEEP_POSITION_KEEP_ACTUAL, true, false, 0, static_cast<Order>(2), method},
        {Aux::MOVE_OFFSET_SET_ZERO, true, true, 0, Order::HIGH_WORD_FIRST, Ess::HomingMethod::METHOD_35},
        {Aux::KEEP_POSITION_KEEP_ACTUAL, true, true, 500, Order::HIGH_WORD_FIRST, Ess::HomingMethod::METHOD_35},
    };
    for (const auto& k : refusals) {
        auto p = prerequisites(k.method); p.auxiliary = k.auxiliary; p.zeroOffsetQualified = k.zeroFact;
        p.offsetQualified = k.offsetFact; p.offsetOrder = k.order;
        auto r = request(k.method); r.offset = k.value;
        const Saved<Ess::HomeContext> saved(c);
        assert(!Ess::prepareHome(c, axis(), 12, r, p, 100, 10000, options())); saved.check(c);
    }
}
// Wired bench 11: bits 5/6 are soft-limit flags, not alarms, but a home keeps
// them as faults. The application admits a home only with soft limits known
// disabled, so a flag during a home contradicts that admission.
static void testSoftLimitFlagsStayHomeFaults() {
    for (const uint16_t flag : {uint16_t(0x20), uint16_t(0x40)}) {
        for (const auto method : {Ess::HomingMethod::METHOD_35, Ess::HomingMethod::METHOD_33}) {
            for (const bool running : {false, true}) {
                if (running && method == Ess::HomingMethod::METHOD_35) continue;
                auto c = home(method); trigger(c);
                const uint16_t reported = running ? uint16_t(flag | 4) : flag;
                consume(c, reported);
                assert(c.state == ActionState::FAILED && c.outcome == ActionOutcome::REPLY_ERROR && c.uncertain);
                assert(c.status.code == Err::ILLEGAL_VALUE &&
                    c.status.detail == static_cast<int32_t>(Ess::HomeError::DRIVE_FAULT));
                assert(c.completion == ActionCompletion::NOT_OBSERVED && c.rawMotion == reported); done(c);
            }
        }
        auto p = prerequisites(); p.rawMotion = uint16_t(flag | 1);
        Ess::HomeContext untouched; untouched.operationId = 77; const Saved<Ess::HomeContext> saved(untouched);
        const auto refused = Ess::prepareHome(untouched, axis(), 12, request(), p, 100, 10000, options());
        assert(!refused && refused.detail == static_cast<int32_t>(Ess::HomeError::READINESS)); saved.check(untouched);
    }
}
int main() {
    testAuxiliaryChoicesWithMovingMethods();
    testSoftLimitFlagsStayHomeFaults();
    testWriteClosureBoundaries();
    testNonzeroOffset();
    // Independent fixture age cannot be renewed by fresh motion observations.
    auto p = prerequisites(); p.qualifiedUs = 50; p.qualificationMaximumAgeUs = 100;
    p.observeInputs = true; p.ioObservedUs = 75; p.readbackObservedUs = 60;
    assert(Ess::checkHomeQualification(p, 149));
    assert(!Ess::checkHomeQualification(p, 150));
    Ess::HomeContext admitted;
    assert(Ess::prepareHome(admitted, axis(), 12, request(), p, 100, 10000, options()));
    Ess::PreparedHome work; assert(Ess::nextHome(admitted, 100, work) && work.deadlineUs == 150);
    p.qualificationMaximumAgeUs = 0; p.qualifiedUs = 101;
    assert(!Ess::checkHomeQualification(p, 100));
    p.qualifiedUs = 50; p.inputFunctions[0] = 2; p.inputWiring[0] = InputWiring::CONNECTED; p.availableInputs = 2;
    p.qualifiedMethod = Ess::HomingMethod::METHOD_2; p.rawInputs = 1; p.inputPolarity = 1;
    assert(Ess::checkHomeQualification(p, 100)); // Required physical limit is not a soft-limit fault; no second inversion.
    p.inputWiring[0] = InputWiring::UNCONNECTED; assert(!Ess::checkHomeQualification(p, 100));
    p.inputWiring[0] = InputWiring::CONNECTED; p.inputFunctions[0] = 3; assert(!Ess::checkHomeQualification(p, 100));
    p.inputFunctions[0] = 2; p.inputPolarity = 16; assert(!Ess::checkHomeQualification(p, 100));
    // Every phase retains the settled event while revocation wins over success.
    for (unsigned phase = 0; phase < 4; ++phase) {
        p = prerequisites(); p.observeInputs = true; p.ioObservedUs = p.readbackObservedUs = 80;
        Ess::HomeContext c;
        assert(Ess::prepareHome(c, axis(), 12, request(), p, 100, 10000, options()));
        if (phase >= 1) consume(c);
        if (phase >= 2) consume(c);
        if (phase >= 3) {
            assert(Ess::nextHome(c, c.eligibleUs, work) && work.reg == 6 && work.count == 3);
            const uint8_t expected[] = {1,3,0,6,0,3,0xE5,0xCA};
            assert(work.length == sizeof(expected) && std::memcmp(work.bytes, expected, sizeof(expected)) == 0);
            consume(c, 3); assert(c.inputsObserved && c.phase == Ess::HomePhase::ZERO_CHECK);
        }
        const auto bytes = reply(c, 3); const uint64_t at = c.eligibleUs + 20;
        auto e = frame(c, bytes, at);
        assert(Ess::revokeHome(c)); assert(Ess::revokeHome(c));
        const Saved<Ess::PreparedHome> saved(work);
        assert(!Ess::nextHome(c, at, work)); saved.check(work);
        assert(Ess::advanceHome(c, e, at + 20));
        assert(c.outcome == ActionOutcome::CANCELLED && c.qualificationRevoked && c.failureEvidence.status);
        assert(c.completion == ActionCompletion::NOT_OBSERVED && c.uncertain);
        if (phase == 3) assert(c.zeroEvidence.length == 9 && c.zeroEvidence.responseConfirmed);
        AxisReference reference; reference.nativePosition = 123;
        assert(!Ess::getHomeReference(c, at + 20, 0, reference) && reference.nativePosition == 123);
        const Saved<Ess::HomeContext> retained(c); assert(Ess::revokeHome(c)); retained.check(c);
        done(c);
    }
    testPerMethodForbiddenInputs(); testNonHomingInputFunctions(); testZeroWordsPublishOnlyQualifiedFrames(); testWriteReplyClassification();
    testOptionalAgePolicy(); testUnconfirmedTriggerObservation();
    testDescriptorsAndNoTraffic(); testPreparationAndBounds(); testExactQualificationCannotBeReused(); testExactWireAndReference();
    testCorrelatedTransitions(); testFailuresAndEnvelopes(); testReadinessAndDelayedEvidence();
    testUnknownMotionCannotEstablishReference();
    testMaximumPollBoundary();
    testRunningPollInterval();
    testBorrowedAndOversizedEvidence();
    testLimitBranchesAndVectors(); testOriginBranchesAndVectors(); testPositiveBranchesAndVectors();
    testNegativeBranchesAndVectors(); testNegativeCancellationAndUnrelatedEvents();
    testSwitchAdmission(LIMIT_CASES); testSwitchAdmission(ORIGIN_CASES); testSwitchAdmission(POSITIVE_CASES);
    testSwitchAdmission(NEGATIVE_CASES);
    testSwitchIncompleteAndFailedEvidence(LIMIT_CASES); testSwitchIncompleteAndFailedEvidence(ORIGIN_CASES);
    testSwitchIncompleteAndFailedEvidence(POSITIVE_CASES);
    testSwitchIncompleteAndFailedEvidence(NEGATIVE_CASES);
}
