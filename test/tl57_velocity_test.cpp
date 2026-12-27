// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Velocity.h"
#include <cassert>
#include <string>
#include <vector>

using namespace MotorControlRS;
namespace Tl = Lichuan_TL57_RS485;
namespace {
std::vector<uint8_t> reply(std::initializer_list<uint16_t> words) {
    std::vector<uint8_t> bytes = {1,3,static_cast<uint8_t>(2*words.size())};
    for (auto x : words) { bytes.push_back(static_cast<uint8_t>(x>>8)); bytes.push_back(static_cast<uint8_t>(x)); }
    auto crc = Tl::calcCrc16(bytes.data(),bytes.size());
    bytes.push_back(static_cast<uint8_t>(crc)); bytes.push_back(static_cast<uint8_t>(crc>>8));
    return bytes;
}
struct Run {
    Tl::JogCommand cmd;
    Tl::JogTiming timing;
    Tl::JogPrerequisites facts;
    Tl::JogContext j;
    Run() {
        auto& b=facts.binding;
        b.target.id=b.target.address=b.target.generation=1;
        b.configurationGeneration=b.referenceGeneration=b.serialGeneration=2;
        b.activeSerial.known=true; b.activeSerial.baud=38400; b.activeSerial.dataBits=8;
        b.activeSerial.parity=SerialParity::NONE; b.activeSerial.stopBits=1;
        facts.stationary.operationId=8; facts.stationary.binding=b;
        facts.stationary.earliestUs=10; facts.stationary.latestUs=12;
        facts.externalTriggersInhibited=true; facts.maximumAgeUs=50000;
        facts.minimumRampMs=10; facts.maximumRpm=3000;
        cmd.rpm=-100; cmd.durationUs=1000; cmd.accelerationMs=20; cmd.decelerationMs=30;
        timing.pollIntervalUs=100; timing.stopWindowUs=300;
    }
    Status prepare(uint64_t now=20) { return Tl::prepareJog(j,cmd,facts,timing,77,now,now+10000); }
    Tl::PreparedAction next(uint64_t when) {
        Tl::PreparedAction w; assert(Tl::nextJog(j,when,w)); return w;
    }
    void consume(uint64_t now, std::vector<uint8_t> bytes, ReadEventKind kind=ReadEventKind::FRAME, bool sent=true) {
        Tl::ActionResponse r; r.binding=j.phase==Tl::JogPhase::STOP ? j.stop.binding : j.binding;
        auto& e=r.wire.transport; e.target=r.binding.target; e.operationId=j.operationId; e.step=j.attempts;
        e.kind=kind; e.txAccepted=sent ? 8 : 0; r.wire.txComplete=sent;
        if (kind==ReadEventKind::FRAME) {
            e.frame=bytes.data(); e.length=bytes.size();
            r.wire.responseConfirmed=e.qualified=true; e.earliestUs=e.latestUs=now;
        }
        assert(Tl::advanceJog(j,r,now));
    }
    void setup() {
        for (unsigned i=0;i<5;++i) {
            const auto w=next(j.servicedUs);
            if (i<3) {
                assert(w.reg==48+i && w.value==(i==0 ? uint16_t(cmd.rpm) : i==1 ? 20 : 30));
                consume(j.servicedUs+1,{w.bytes,w.bytes+w.length});
            } else if (i==3) consume(j.servicedUs+1,reply({uint16_t(cmd.rpm),20,30}));
            else consume(j.servicedUs+1,reply({0,0,0,0,0,0,0}));
        }
        assert(next(j.servicedUs).value==8 && j.stop.value==32 && !j.needsStop);
    }
    void start() { setup(); auto w=next(j.servicedUs); consume(j.servicedUs+1,{w.bytes,w.bytes+8}); }
    void stopped(uint64_t now) {
        auto w=next(now); assert(w.reg==78 && w.value==32);
        consume(now+1,{w.bytes,w.bytes+8});
        assert(j.needsStop && next(now+1).reg==4);
        consume(now+2,reply({0,0,0,0,0,0,0}));
    }
};
void admission() {
    Run a;
    assert(a.prepare());
    a.cmd.rpm=100;
    assert(!a.prepare() && a.j.command.rpm==-100 && a.j.state==ActionState::ACTIVE);
    for (int rpm : {3000,-3000,3001,-3001,0}) {
        a=Run(); a.cmd.rpm=static_cast<int16_t>(rpm);
        assert(bool(a.prepare())==(rpm==3000 || rpm==-3000));
    }
    a.cmd.rpm=-100; a.cmd.durationUs=0; assert(!a.prepare());
    a.cmd.durationUs=UINT32_MAX; assert(!a.prepare());
    a.cmd.durationUs=1000; assert(!a.prepare(UINT64_MAX-500));
    a.facts.stationary.flags.running=true; assert(!a.prepare()); a.facts.stationary.flags.running=false;
    assert(!a.prepare(50010)); ++a.facts.binding.serialGeneration; assert(!a.prepare());
    a=Run(); a.cmd.decelerationMs=2001; assert(!a.prepare()); a.cmd.decelerationMs=0; assert(!a.prepare());
    a=Run(); AxisConfig axis; axis.target=a.facts.binding.target; axis.generation=2;
    VelocityRequest request; request.value.numerator=-100; request.durationUs=1000; request.configurationGeneration=2;
    request.ramp=VelocityRamp::VERIFIED_CONFIGURED; request.stop.behavior=StopBehavior::PROFILE_NORMAL;
    auto common=[&] { return Tl::prepareVelocity(a.j,request,axis,20,30,a.facts,a.timing,77,20,10000); };
    assert(common() && a.j.command.rpm==-100);
    a.j=Tl::JogContext();
    request.frame=CoordinateFrame::MOTOR; request.unit=VelocityUnit(PositionUnit::DEGREES,TimeUnit::SECOND);
    request.value=Rational(-600);
    assert(common() && a.j.command.rpm==-100);
    a.j=Tl::JogContext(); request.frame=CoordinateFrame::NATIVE;
    assert(!common());
    request.unit=VelocityUnit(PositionUnit::TURNS,TimeUnit::MINUTE); request.value=Rational(-100);
    request.liveUpdate=true; assert(!common()); request.liveUpdate=false;
    request.stop.deviceQueue=DeviceQueue::PRESERVE; assert(!common()); request.stop.deviceQueue=DeviceQueue::UNSPECIFIED;
    request.ramp=VelocityRamp::ACCELERATION; assert(!common()); request.ramp=VelocityRamp::VERIFIED_CONFIGURED;
    request.stop.behavior=StopBehavior::DIRECT; assert(!common()); request.stop.behavior=StopBehavior::PROFILE_NORMAL;
    request.configurationGeneration=3; assert(!common());
}
void deadlines() {
    for (auto duration : {180u,300u,511u,1900u}) {
        Run r; r.cmd.durationUs=duration; assert(r.prepare()); r.start();
        while (r.j.eligibleUs < r.j.stopDueUs) {
            const auto now=r.j.eligibleUs;
            assert(r.next(now).reg==4 && Tl::jogDispatchDeadline(r.j)==r.j.stopDueUs);
            r.consume(now+1,reply({4,0,0,0,0,0,uint16_t(-75)}));
        }
        const auto due=r.j.stopDueUs;
        Tl::serviceJog(r.j,due); r.stopped(due+2);
        assert(r.j.state==ActionState::SUCCEEDED && r.j.runningObserved && !r.j.needsStop);
    }
    Run r; assert(r.prepare()); r.start();
    // In-flight poll closes after expiry. Its settlement uses the wire deadline.
    r.consume(r.j.stopDueUs+10,reply({4,0,0,0,0,0,uint16_t(-100)}));
    Tl::serviceJog(r.j,r.j.servicedUs); r.stopped(r.j.servicedUs); assert(r.j.status);
    r=Run(); assert(r.prepare()); r.start();
    Tl::serviceJog(r.j,r.j.stopDispatchDeadlineUs);
    r.consume(r.j.stopDispatchDeadlineUs,{},ReadEventKind::DEADLINE,false);
    assert(r.j.needsStop && r.j.serviceMissed && r.j.stop.execution==ActionExecution::NOT_TRANSMITTED && !r.j.status);
}
void uncertainty() {
    Run r; assert(r.prepare()); r.setup();
    r.consume(100,{},ReadEventKind::TRANSPORT_FAILURE);
    assert(r.j.needsStop && r.j.setup[5].execution==ActionExecution::UNKNOWN && r.j.phase==Tl::JogPhase::STOP);
    auto target=r.j.binding.target; ++target.generation;
    assert(Tl::rebindJogStop(r.j,target,101)); assert(!Tl::rebindJogStop(r.j,target,101));
    r.stopped(101); assert(!r.j.status && !r.j.needsStop && r.j.stop.completion==ActionCompletion::OBSERVED);
    r=Run(); assert(r.prepare()); r.start();
    r.consume(50,{},ReadEventKind::TRANSPORT_FAILURE);
    assert(r.next(51).value==32);
    r.consume(52,{},ReadEventKind::TRANSPORT_FAILURE);
    assert(r.j.needsStop && r.j.stop.execution==ActionExecution::UNKNOWN && !Tl::rebindJogStop(r.j,target,54));
    r=Run(); assert(r.prepare()); r.start(); Tl::serviceJog(r.j,r.j.stopDueUs);
    Tl::ActionResponse partial; partial.binding=r.j.binding;
    auto& e=partial.wire.transport; e.target=r.j.binding.target; e.operationId=r.j.operationId; e.step=r.j.attempts;
    e.kind=ReadEventKind::TRANSPORT_FAILURE; e.txAccepted=1;
    assert(Tl::advanceJog(r.j,partial,r.j.stopDueUs+1));
    assert(r.j.needsStop && r.j.stop.execution==ActionExecution::UNKNOWN && r.j.stop.steps[0].txAccepted==1 &&
        !Tl::rebindJogStop(r.j,target,r.j.stopDueUs+2));
    r=Run(); assert(r.prepare()); r.start();
    r.consume(50,reply({4,0,0,0,0,0,50})); assert(!r.j.status && r.next(51).value==32);
    r=Run(); assert(r.prepare()); r.start(); Tl::serviceJog(r.j,r.j.stopDueUs);
    const auto stop=r.next(r.j.stopDueUs);
    Tl::ActionResponse stale; stale.binding=r.j.binding; stale.wire.txComplete=stale.wire.responseConfirmed=true;
    auto& old=stale.wire.transport; old.target=r.j.binding.target; old.operationId=r.j.operationId; old.step=r.j.attempts;
    old.txAccepted=8; old.frame=stop.bytes; old.length=8; old.qualified=true;
    old.earliestUs=old.latestUs=r.j.stopDueUs-1;
    assert(Tl::advanceJog(r.j,stale,r.j.stopDueUs+1) && r.j.needsStop && r.j.stop.execution==ActionExecution::UNKNOWN);
    r=Run(); assert(r.prepare()); r.start(); Tl::serviceJog(r.j,r.j.stopDueUs); r.stopped(r.j.stopDueUs);
    assert(!r.j.needsStop && r.j.outcome==ActionOutcome::OBSERVATION_LIMIT);
}
template<class T> std::vector<uint8_t> bytesOf(const T& value) {
    const auto* p=reinterpret_cast<const uint8_t*>(&value);
    return {p,p+sizeof(value)};
}
void requestedSpeedLimits() {
    for (int limit : {3000,2985}) for (int sign : {1,-1}) {
        Run r;
        r.facts.maximumRpm=static_cast<uint16_t>(limit);
        AxisConfig axis;
        axis.target=r.facts.binding.target;
        axis.generation=r.facts.binding.referenceGeneration;
        VelocityRequest request;
        request.configurationGeneration=axis.generation;
        request.durationUs=1000;
        request.stop.behavior=StopBehavior::PROFILE_NORMAL;
        request.ramp=VelocityRamp::VERIFIED_CONFIGURED;
        request.frame=CoordinateFrame::MOTOR;
        request.rounding=Rounding::NEAREST;
        request.maximumApproximationErrorRpm=request.maximumQuantizationErrorRpm=1e-8;
        const auto check=[&](bool admit) {
            // All controls round to the same legal word, even the refused ones.
            PreparedVelocityTarget target;
            assert(prepareVelocityTarget(request,axis,target) && target.nativeRpm==sign*limit);
            r.j=Tl::JogContext();
            r.j.operationId=42;
            const auto before=bytesOf(r.j);
            const auto status=Tl::prepareVelocity(r.j,request,axis,20,30,r.facts,r.timing,77,20,10000);
            if (admit) {
                assert(status && r.j.command.rpm==sign*limit);
                assert(r.next(20).value==static_cast<uint16_t>(sign*limit));
            } else {
                assert(status.code==Err::INVALID_CONFIG && status.detail==int(VelocityError::INVALID_REQUEST));
                Tl::PreparedAction work;
                assert(bytesOf(r.j)==before && !Tl::nextJog(r.j,20,work));
            }
            return target;
        };
        request.unit=VelocityUnit(PositionUnit::RADIANS,TimeUnit::MINUTE);
        request.approximate=true;
        // At 2985 rpm the crossing interval's outer bound rounds back to the limit.
        const int64_t numerator=limit==3000 ? 1884955592153875LL : 1875530814193080LL;
        const uint64_t denominator=100000000000ULL;
        request.value=Rational(sign*(numerator-100),denominator);
        const auto inside=check(true);
        assert(!inside.exactArithmetic && sign*inside.approximateRequestedRpm+inside.approximationErrorBound<limit);
        request.value=Rational(sign*numerator,denominator);
        const auto crossing=check(false);
        const double center=sign*crossing.approximateRequestedRpm;
        assert(center<=limit && crossing.approximationErrorBound>limit-center);
        request.value=Rational(sign*(numerator+100),denominator);
        const auto outside=check(false);
        assert(sign*outside.approximateRequestedRpm-outside.approximationErrorBound>limit);

        request.unit=VelocityUnit(PositionUnit::TURNS,TimeUnit::MINUTE);
        request.approximate=false;
        request.value=Rational(sign*limit);
        assert(check(true).exactArithmetic);
        request.value=Rational(sign*(limit*1000000000LL+1),1000000000ULL);
        assert(check(false).exactArithmetic);

        r.cmd.rpm=static_cast<int16_t>(sign*(limit+1));
        assert(!r.prepare());
        r.cmd.rpm=static_cast<int16_t>(sign*limit);
        assert(r.prepare() && r.j.command.rpm==sign*limit);
    }
}
bool invalidEvent(const Status& s) {
    return s.code==Err::INVALID_CONFIG && s.detail==int(VelocityError::INVALID_EVENT) &&
        std::string(s.msg)=="invalid JOG event";
}
Tl::ActionResponse echo(const Tl::JogContext& j, const Tl::PreparedAction& w, uint64_t now) {
    Tl::ActionResponse r; r.binding=j.phase==Tl::JogPhase::STOP ? j.stop.binding : j.binding;
    auto& e=r.wire.transport; e.target=r.binding.target; e.operationId=j.operationId; e.step=j.attempts;
    e.frame=w.bytes; e.length=w.length; e.txAccepted=8; e.qualified=true; e.earliestUs=e.latestUs=now;
    r.wire.txComplete=r.wire.responseConfirmed=true;
    return r;
}
// Each event passes the shared transport check and fails the JOG envelope.
void envelope() {
    Run run; assert(run.prepare()); auto& j=run.j;
    const auto w=run.next(j.servicedUs);
    const auto before=bytesOf(j);
    Tl::ActionResponse r; r.binding=j.binding; r.wire.txComplete=true;
    auto& lost=r.wire.transport; lost.kind=ReadEventKind::TRANSPORT_FAILURE;
    lost.target=j.binding.target; lost.operationId=j.operationId; lost.txAccepted=3;
    assert(invalidEvent(Tl::advanceJog(j,r,30)) && bytesOf(j)==before);
    r=echo(j,w,30); r.wire.transport.qualified=false; r.wire.transport.earliestUs=r.wire.transport.latestUs=0;
    assert(invalidEvent(Tl::advanceJog(j,r,30)) && bytesOf(j)==before);
    r=echo(j,w,30); r.wire.txComplete=false;
    assert(invalidEvent(Tl::advanceJog(j,r,30)) && bytesOf(j)==before);
    r=echo(j,w,30); r.wire.transport.frame=reinterpret_cast<const uint8_t*>(&j); // The whole span lies inside the context.
    assert(invalidEvent(Tl::advanceJog(j,r,30)) && bytesOf(j)==before);
    assert(Tl::advanceJog(j,echo(j,w,30),30) && j.attempts==1 && j.phase==Tl::JogPhase::ACCEL);
    // The delegated stop is part of the JOG context.
    run=Run(); assert(run.prepare()); run.start(); Tl::serviceJog(j,j.stopDueUs);
    const auto stop=run.next(j.stopDueUs);
    const auto stopping=bytesOf(j);
    r=echo(j,stop,j.stopDueUs+1); r.wire.transport.frame=j.stop.steps[0].raw;
    assert(invalidEvent(Tl::advanceJog(j,r,j.stopDueUs+1)) && bytesOf(j)==stopping);
}
}
int main() { admission(); requestedSpeedLimits(); deadlines(); uncertainty(); envelope(); }
