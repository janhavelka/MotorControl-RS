// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Position.h"
#include <algorithm>
#include <cassert>
#include <string>
#include <vector>

using namespace MotorControlRS;
namespace Tl = Lichuan_TL57_RS485;
namespace {
struct Fixture {
    Tl::PositionPrerequisites facts;
    Tl::PositionCommand cmd;
    AxisConfig axis;
    AxisReference ref;
    Tl::MoveContext m;
    Fixture() {
        auto& b = facts.binding;
        b.target.id = b.target.address = b.target.generation = 1;
        b.activeSerial.known = true; b.activeSerial.baud = 38400; b.activeSerial.dataBits = 8;
        b.activeSerial.parity = SerialParity::NONE; b.activeSerial.stopBits = 1;
        b.configurationGeneration = b.referenceGeneration = 3;
        facts.state.binding = b; facts.state.operationId = 1; facts.state.earliestUs = 4; facts.state.latestUs = 8;
        facts.loop = Tl::LoopMode::OPEN; facts.externalTriggersInhibited = true;
        facts.maximumRpm = 300; facts.minimumRampMs = 10; facts.maximumTravelPulses = 2000;
        axis.target = b.target; axis.generation = 3; axis.supportedRelativeBases = 2;
        ref.target = axis.target; ref.configurationGeneration = 3; ref.nativeKnown = true;
        ref.observedUs = 4; ref.maximumAgeUs = 5000; ref.basis = RelativeBasis::COMMANDED; ref.source = ScaleSource::QUALIFIED;
        cmd.move.position.configurationGeneration = 3; cmd.move.position.basis = ref.basis; cmd.move.position.value = Rational(1000);
        cmd.pollIntervalUs = 5; cmd.maxPolls = 3;
        cmd.move.speedRpm = 100; cmd.startRpm = 0; cmd.accelerationMs = 20; cmd.decelerationMs = 30;
    }
    Status prepare() { return Tl::prepareMove(m,cmd,axis,ref,facts,2,10,10000); }
};
std::vector<uint8_t> frame(std::vector<uint8_t> bytes) {
    auto crc = Tl::calcCrc16(bytes.data(),bytes.size());
    bytes.push_back(static_cast<uint8_t>(crc)); bytes.push_back(static_cast<uint8_t>(crc>>8)); return bytes;
}
std::vector<uint8_t> reply(std::initializer_list<uint16_t> words) {
    std::vector<uint8_t> bytes = {1,3,static_cast<uint8_t>(words.size()*2)};
    for (auto v : words) { bytes.push_back(static_cast<uint8_t>(v>>8)); bytes.push_back(static_cast<uint8_t>(v)); }
    return frame(bytes);
}
std::vector<uint8_t> state(uint16_t flags, int32_t pos, uint16_t speed=0, uint16_t alarm=0) {
    const auto bits = static_cast<uint32_t>(pos);
    return reply({flags,alarm,0,0,static_cast<uint16_t>(bits>>16),static_cast<uint16_t>(bits),speed});
}
Tl::PreparedMove next(const Tl::MoveContext& m) {
    Tl::PreparedMove w; assert(Tl::nextMove(m,std::max(m.eligibleUs,m.servicedUs),w)); return w;
}
Tl::ActionResponse event(const Tl::MoveContext& m, const std::vector<uint8_t>& bytes) {
    Tl::ActionResponse r; r.binding = m.binding;
    auto& e = r.wire.transport; e.target = m.binding.target; e.operationId = m.operationId; e.step = m.attempts;
    e.frame = bytes.data(); e.length = bytes.size(); e.txAccepted = next(m).length; e.qualified = true;
    e.earliestUs = e.latestUs = std::max(m.servicedUs,m.eligibleUs)+2;
    r.wire.responseConfirmed = r.wire.txComplete = true; return r;
}
void consume(Tl::MoveContext& m, const std::vector<uint8_t>& bytes) {
    auto r = event(m,bytes); assert(Tl::advanceMove(m,r,r.wire.transport.latestUs));
}
std::vector<uint8_t> setup(const Tl::MoveContext& m) {
    const auto* d = m.desired; return reply({0,0,0,d[0],d[1],d[2],d[3],d[4],d[5]});
}
std::vector<uint8_t> response(const Tl::MoveContext& m) {
    auto w = next(m);
    if (w.function==16) return frame({1,16,0,55,0,2});
    if (w.function==6) return {w.bytes,w.bytes+w.length};
    if (w.reg==0x30) return setup(m);
    return state(1, m.phase == Tl::MovePhase::POLL ? static_cast<int32_t>(m.target.endpointNative) : m.base);
}
void throughStart(Tl::MoveContext& m) {
    while (m.phase != Tl::MovePhase::POLL) { assert(m.state == ActionState::ACTIVE); consume(m,response(m)); }
    assert(m.trigger == ActionExecution::ACKNOWLEDGED && m.completion == Tl::MoveCompletion::UNOBSERVED);
}
void vectorsAndSetup() {
    for (auto n : {1000,-1000}) {
        Fixture f; f.cmd.move.position.value = Rational(n);
        f.cmd.move.speedRpm = n>0 ? 100 : 200;
        assert(f.prepare()); auto& m = f.m; auto w = next(m);
        const std::vector<uint8_t> expected = n>0 ? std::vector<uint8_t>{1,16,0,55,0,2,4,0,0,3,232,177,227} :
                                                    std::vector<uint8_t>{1,16,0,55,0,2,4,255,255,252,24,240,115};
        assert(w.length == expected.size() && std::equal(expected.begin(),expected.end(),w.bytes));
        throughStart(m); consume(m,response(m));
        assert(m.completion == Tl::MoveCompletion::COMMANDED_ENDPOINT && m.setupVerified && !m.runningObserved);
        const unsigned regs[] = {55,54,51,52,53,48,4,78,4};
        assert(m.attempts == 9);
        for (unsigned i=0;i<9;++i) assert(m.steps[i].reg == regs[i]);
        assert(m.steps[7].value == 1 && m.steps[1].value == f.cmd.move.speedRpm);
    }
    Fixture f; auto& m = f.m;
    for (auto mode : {MoveSetup::VERIFY_AND_UPDATE,MoveSetup::USE_STORED}) {
        f.cmd.move.setup = mode; assert(f.prepare());
        consume(m,reply({0,0,0,0,20,30,99,0,1000}));
        if (mode == MoveSetup::USE_STORED) { assert(m.state == ActionState::FAILED && m.attempts == 1); continue; }
        assert(next(m).reg == 54); consume(m,response(m)); assert(next(m).reg == 48);
        consume(m,reply({0,0,0,0,20,30,99,0,1000}));
        assert(m.state == ActionState::FAILED && m.trigger == ActionExecution::NOT_TRANSMITTED);
    }
    f.cmd.move.ramp = MoveRamp::VERIFIED_CONFIGURED; f.cmd.move.setup = MoveSetup::WRITE_ALL;
    assert(f.prepare()); consume(m,reply({0,0,0,10,2,3,100,0,1000}));
    assert(m.status.detail == int(MoveError::UNRESOLVED_RAMP) && m.attempts == 1);
    f.cmd.move.setup = MoveSetup::USE_STORED; assert(f.prepare()); throughStart(m);
    assert(m.attempts == 3 && m.steps[0].reg == 48 && m.steps[1].reg == 4 && m.steps[2].reg == 78);
    assert(!Tl::validateWriteMultipleRegistersRequest({1,0x33,6}));
}
void admission() {
    Fixture f;
    f.cmd.move.position.value = Rational(INT64_MAX); assert(!f.prepare());
    f.cmd.move.position.value = Rational(1); f.ref.nativePosition = f.facts.state.rawPosition = INT32_MAX;
    assert(!f.prepare());
    f = Fixture(); f.cmd.move.position.value = Rational(0); assert(!f.prepare());
    f = Fixture(); f.cmd.move.position.basis = RelativeBasis::ACTUAL; assert(!f.prepare());
    f = Fixture(); f.axis.supportedRelativeBases = 1; assert(!f.prepare());
    f = Fixture(); f.cmd.move.position.relative = false; f.ref.nativeKnown=false; assert(!f.prepare());
    f = Fixture(); f.cmd.move.position.frame=CoordinateFrame::MOTOR; f.cmd.move.position.unit=PositionUnit::TURNS;
    assert(!f.prepare()); f.axis.units.commandStepsPerMotorTurn=UnitScale(1000,1,ScaleSource::QUALIFIED);
    f.cmd.move.position.value=Rational(1); assert(f.prepare() && f.m.target.effectiveNative == 1000);
    f.cmd.move.position.value=Rational(INT64_MAX); assert(!f.prepare());
    f.cmd.move.position.relative=false; f.cmd.move.position.value=Rational(1); assert(!f.prepare());
    f.axis.originKnown = true; f.axis.originSource = ScaleSource::QUALIFIED; f.axis.originNative = 20;
    assert(f.prepare() && f.m.target.endpointNative == 1020);
    ++f.ref.configurationGeneration; assert(!f.prepare());
    f = Fixture(); f.ref.maximumAgeUs=4; assert(!f.prepare());
    f = Fixture(); f.facts.state.flags.running=true; assert(!f.prepare());
    f.cmd.busy=Tl::BusyPolicy::INTERRUPT; assert(f.prepare()); throughStart(f.m);
    assert(f.m.steps[f.m.attempts-1].value==5);
    f.cmd.move.position.relative=false; assert(f.prepare()); throughStart(f.m); assert(f.m.steps[f.m.attempts-1].value==7);
    f = Fixture(); f.facts.loop=Tl::LoopMode::CLOSED; assert(!f.prepare());
    f.facts.closedBasisVerified=true; assert(!f.prepare());
    f.cmd.witness=Tl::PositionWitness::NATIVE_CYCLE; assert(f.prepare());
    f.cmd.busy=Tl::BusyPolicy::INTERRUPT; assert(!f.prepare());
    f = Fixture(); f.cmd.move.speedRpm=0; assert(!f.prepare()); f.cmd.move.speedRpm=301; assert(!f.prepare());
    f = Fixture(); f.cmd.decelerationMs=0; assert(!f.prepare()); f.cmd.decelerationMs=2001; assert(!f.prepare());
    f = Fixture(); f.facts.externalTriggersInhibited=false; assert(!f.prepare());
}
void evidence() {
    Fixture f; f.cmd.move.ramp=MoveRamp::VERIFIED_CONFIGURED;
    for (unsigned phase=0;phase<10;++phase) {
        assert(f.prepare()); auto& m=f.m;
        for (unsigned i=0;i<phase;++i) consume(m,response(m));
        auto w=next(m); Tl::ActionResponse lost; lost.binding=m.binding;
        auto& e=lost.wire.transport; e.target=m.binding.target; e.operationId=m.operationId; e.step=m.attempts;
        e.kind=ReadEventKind::TRANSPORT_FAILURE; e.txAccepted=w.length;
        assert(Tl::advanceMove(m,lost,m.servicedUs+2) && m.attempts==phase+1 && m.state==ActionState::FAILED);
        if (w.function!=3) assert(m.steps[phase].execution==ActionExecution::UNKNOWN);
        assert(!Tl::nextMove(m,m.servicedUs,w) && m.completion==Tl::MoveCompletion::UNOBSERVED);
    }
    assert(f.prepare()); auto& m=f.m; auto bytes=response(m); auto r=event(m,bytes);
    assert(Tl::advanceMove(m,r,20)); assert(!Tl::advanceMove(m,r,21) && m.attempts==1);
    throughStart(m); bytes=state(1,1000); r=event(m,bytes); r.wire.transport.earliestUs=r.wire.transport.latestUs=m.servicedUs;
    assert(Tl::advanceMove(m,r,m.eligibleUs+1) && m.outcome==ActionOutcome::TIMING_UNQUALIFIED);
    assert(f.prepare()); throughStart(m); consume(m,state(4,20,100)); consume(m,state(1,500));
    assert(m.status.detail==int(MoveError::STOPPED_SHORT));
    for (auto flag : {8,32,64}) {
        assert(f.prepare()); throughStart(m); consume(m,state(flag,1000));
        assert(m.status.detail==int(flag==8 ? MoveError::DRIVE_FAULT : MoveError::SOFT_LIMIT));
    }
    assert(f.prepare()); throughStart(m); consume(m,state(0,1000)); consume(m,state(0,1000)); consume(m,state(0,1000));
    assert(m.outcome==ActionOutcome::OBSERVATION_LIMIT && m.polls==3);
    f.facts.loop=Tl::LoopMode::CLOSED; f.facts.closedBasisVerified=true; f.cmd.witness=Tl::PositionWitness::NATIVE_CYCLE;
    assert(f.prepare()); throughStart(m); consume(m,state(1,700)); assert(m.state==ActionState::ACTIVE);
    consume(m,state(4,333,100)); consume(m,state(1,777)); assert(m.completion==Tl::MoveCompletion::NATIVE_CYCLE);
    f.cmd.witness=Tl::PositionWitness::TARGET; f.facts.feedback.numerator=-3; f.facts.feedback.denominator=2;
    f.facts.feedback.tolerance=2; assert(f.prepare()); throughStart(m); consume(m,state(1,-1498));
    assert(m.completion==Tl::MoveCompletion::FEEDBACK_ENDPOINT && !m.runningObserved);
}
void startGuards() {
    Fixture f;
    f.cmd.move.position.relative=false;
    f.cmd.busy=Tl::BusyPolicy::INTERRUPT;
    f.cmd.move.setup=MoveSetup::USE_STORED;
    auto& m=f.m;
    for (auto loop : {Tl::LoopMode::OPEN,Tl::LoopMode::CLOSED}) {
        f.facts.loop=loop;
        f.facts.feedback.numerator=-2;
        assert(f.prepare()); consume(m,setup(m));
        consume(m,state(4,loop==Tl::LoopMode::OPEN ? -1100 : 2200,50));
        assert(m.trigger==ActionExecution::NOT_TRANSMITTED && m.status.detail==int(MoveError::OPERATING_LIMIT));
        assert(f.prepare()); consume(m,setup(m));
        consume(m,state(4,loop==Tl::LoopMode::OPEN ? 15 : -30,50));
        assert(next(m).value==7);
    }
    f.facts.feedback.numerator=INT32_MAX;
    assert(!f.prepare());
    f=Fixture(); assert(f.prepare());
    auto bytes=response(m); auto r=event(m,bytes); ++r.binding.serialGeneration;
    assert(!Tl::advanceMove(m,r,20) && !m.attempts);
    r=event(m,bytes); r.wire.responseConfirmed=false;
    assert(Tl::advanceMove(m,r,20) && m.steps[0].execution==ActionExecution::UNKNOWN && m.state==ActionState::FAILED);
    assert(f.prepare()); bytes=response(m); r=event(m,bytes);
    assert(Tl::advanceMove(m,r,m.startDeadlineUs) && m.outcome==ActionOutcome::DEADLINE &&
        m.steps[0].execution==ActionExecution::ACKNOWLEDGED);
    assert(f.prepare()); bytes=response(m); r=event(m,bytes); r.wire.transport.latestUs=m.deadlineUs+1;
    assert(Tl::advanceMove(m,r,m.deadlineUs+1) && m.steps[0].execution==ActionExecution::UNKNOWN);
    assert(f.prepare()); bytes=frame({1,0x90,5}); consume(m,bytes);
    assert(m.steps[0].execution==ActionExecution::UNKNOWN && m.status.detail==5);
    f=Fixture(); f.cmd.move.setup=MoveSetup::USE_STORED;
    assert(f.prepare()); consume(m,setup(m)); consume(m,state(4,0,20));
    assert(m.trigger==ActionExecution::NOT_TRANSMITTED && m.status.detail==int(MoveError::READINESS));
    assert(f.prepare()); consume(m,setup(m)); consume(m,state(1,1));
    assert(m.status.detail==int(MoveError::STALE_CONFIGURATION));
}
template<class T> std::vector<uint8_t> bytesOf(const T& value) {
    const auto* p = reinterpret_cast<const uint8_t*>(&value);
    return {p, p + sizeof(value)};
}
bool invalidEvent(const Status& s) {
    return s.code==Err::INVALID_CONFIG && s.detail==int(MoveError::INVALID_EVENT) &&
        std::string(s.msg)=="invalid position response envelope";
}
// Each event passes the shared transport check and fails the position envelope.
void envelope() {
    Fixture f; assert(f.prepare()); auto& m=f.m;
    assert(next(m).length==13);
    const auto bytes=response(m);
    const auto before=bytesOf(m);
    // Eight accepted bytes would complete an FC06 request but not this FC10 request.
    Tl::ActionResponse r; r.binding=m.binding; r.wire.txComplete=true;
    auto& lost=r.wire.transport; lost.kind=ReadEventKind::TRANSPORT_FAILURE;
    lost.target=m.binding.target; lost.operationId=m.operationId; lost.txAccepted=8;
    assert(invalidEvent(Tl::advanceMove(m,r,20)) && bytesOf(m)==before);
    r=event(m,bytes); r.wire.transport.qualified=false; r.wire.transport.earliestUs=r.wire.transport.latestUs=0;
    assert(invalidEvent(Tl::advanceMove(m,r,20)) && bytesOf(m)==before);
    r=event(m,bytes); r.wire.txComplete=false;
    assert(invalidEvent(Tl::advanceMove(m,r,20)) && bytesOf(m)==before);
    r=event(m,bytes); r.wire.transport.frame=reinterpret_cast<const uint8_t*>(&m); // The whole span lies inside the context.
    assert(invalidEvent(Tl::advanceMove(m,r,20)) && bytesOf(m)==before);
    consume(m,bytes);
    assert(m.attempts==1 && m.steps[0].execution==ActionExecution::ACKNOWLEDGED);
}
}
int main() { vectorsAndSetup(); admission(); evidence(); startGuards(); envelope(); }
