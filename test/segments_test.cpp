// SPDX-License-Identifier: MIT
#include <MotorControlRS/profiles/ess_rs/Segments.h>
#include <MotorControlRS/profiles/ess_rs/Registers.h>
#include "TestCrc.h"
#include <cassert>
#include <cstring>
#include <vector>
using namespace MotorControlRS;
namespace E = MotorControlRS::ESS_RS;
namespace {
ReadTarget target() { ReadTarget t; t.id=4; t.address=1; t.generation=7; return t; }
uint32_t field(E::DriverField f) { return static_cast<uint32_t>(f); }
template<class T> struct Saved {
    unsigned char bytes[sizeof(T)];
    explicit Saved(const T& v) { std::memcpy(bytes, &v, sizeof(v)); }
    void check(const T& v) const { assert(!std::memcmp(bytes, &v, sizeof(v))); }
};
using TestCrc::appendCrc;
std::vector<uint8_t> reply(std::initializer_list<uint16_t> words) {
    std::vector<uint8_t> b={1,3,static_cast<uint8_t>(words.size()*2)};
    for (auto w:words) { b.push_back(static_cast<uint8_t>(w>>8)); b.push_back(static_cast<uint8_t>(w)); }
    appendCrc(b); return b;
}
ActionEvent event(const E::DriverContext& c, ReadEventKind kind) {
    ActionEvent e; e.transport.target=c.target; e.transport.operationId=c.operationId;
    e.transport.step=c.step; e.transport.kind=kind; return e;
}
ActionEvent frame(const E::DriverContext& c, const std::vector<uint8_t>& b, uint64_t at) {
    auto e=event(c, ReadEventKind::FRAME); e.transport.frame=b.data(); e.transport.length=b.size();
    e.transport.txAccepted=8; e.txComplete=e.responseConfirmed=e.transport.qualified=true;
    e.transport.earliestUs=at; e.transport.latestUs=at+1; return e;
}
void supply(E::DriverContext& c, const std::vector<uint8_t>& b, bool confirmed=true) {
    auto e=frame(c,b,c.servicedUs+2); e.responseConfirmed=confirmed;
    assert(E::advanceDriver(c,e,c.servicedUs+4));
}
E::PreparedDriver work(const E::DriverContext& c) {
    E::PreparedDriver w; assert(E::nextDriver(c,c.servicedUs,w)); return w;
}
E::DriverContext read(E::SegmentKind kind=E::SegmentKind::POSITION, uint8_t index=1) {
    E::DriverContext c; assert(E::prepareSegmentRead(c,target(),11,17,100,10000,kind,index)); return c;
}
E::DriverObservation snapshot(E::SegmentKind kind=E::SegmentKind::POSITION, uint8_t index=1) {
    auto c=read(kind,index);
    supply(c,kind==E::SegmentKind::POSITION ? reply({0x1234,0x5678,120,50,50}) :
        kind==E::SegmentKind::SPEED ? reply({100,50,50}) : reply({0}));
    E::DriverObservation v; assert(E::getDriver(c,v)); return v;
}
E::DriverRequest request(E::DriverGroup group=E::DriverGroup::POSITION_SEGMENT,uint8_t index=1) {
    E::DriverRequest r; r.group=group; r.segmentIndex=index; r.configurationGeneration=17;
    r.fields=field(group==E::DriverGroup::SEGMENT_START_SPEED?E::DriverField::SEGMENT_START_SPEED:E::DriverField::SEGMENT_SPEED);
    r.segmentSpeed=121; r.segmentStartSpeed=1; r.segmentAcceleration=51; r.segmentDeceleration=52; return r;
}
E::DriverPrerequisites prerequisites(const E::DriverRequest& r) {
    E::DriverPrerequisites p; p.configurationGeneration=17;
    p.previous=snapshot(r.group==E::DriverGroup::POSITION_SEGMENT ? E::SegmentKind::POSITION :
        r.group==E::DriverGroup::SPEED_SEGMENT ? E::SegmentKind::SPEED : E::SegmentKind::START_SPEED,r.segmentIndex);
    p.stationaryQualified=true; p.stationaryTarget=target(); p.rawMotion=1;
    p.stationaryEarliestUs=110; p.stationaryLatestUs=120; p.maxAgeUs=10000;
    p.externalTriggerInhibitedQualified=true; p.triggerTarget=target(); p.triggerConfigurationGeneration=17;
    p.triggerEarliestUs=111; p.triggerLatestUs=121; p.qualifiedSegment=r;
    p.wordOrderKnown=true; p.wordOrder=E::WordOrder::HIGH_WORD_FIRST; return p;
}
E::DriverContext update(const E::DriverRequest& r,bool echo=false,uint64_t deadline=9000) {
    auto p=prerequisites(r); p.allowEchoReadback=echo;
    E::DriverContext c; assert(E::prepareSegmentSettings(c,target(),12,r,p,200,deadline)); return c;
}
void ack(E::DriverContext& c,bool confirmed=true) {
    auto w=work(c); assert(w.write); supply(c,std::vector<uint8_t>(w.bytes,w.bytes+w.length),confirmed);
}
void reject(const E::DriverRequest& r,const E::DriverPrerequisites& p,Err code=Err::INVALID_CONFIG) {
    E::DriverContext c; c.operationId=999; Saved<E::DriverContext> saved(c);
    auto s=E::prepareSegmentSettings(c,target(),12,r,p,200,9000); assert(!s&&s.code==code); saved.check(c);
}
void layouts() {
    for (uint8_t i=1;i<=16;++i) {
        const E::SegmentKind kinds[]={E::SegmentKind::POSITION,E::SegmentKind::SPEED,E::SegmentKind::START_SPEED};
        for (auto k:kinds) {
            auto c=read(k,i); const auto w=work(c); const auto repeat=work(c);
            assert(!w.write&&w.length==8&&!std::memcmp(w.bytes,repeat.bytes,8));
            const auto* descriptor=k==E::SegmentKind::POSITION?E::positionSegmentRegister(i,E::PositionSegmentField::PULSES):
                k==E::SegmentKind::SPEED?E::speedSegmentRegister(i,E::SpeedSegmentField::SPEED):E::segmentStartSpeedRegister(i);
            assert(descriptor&&w.reg==descriptor->address&&w.count==(k==E::SegmentKind::POSITION?5:k==E::SegmentKind::SPEED?3:1));
            supply(c,k==E::SegmentKind::POSITION?reply({0xFFFF,0x8000,3000,2000,2000}):k==E::SegmentKind::SPEED?reply({3000,2000,2000}):reply({180}));
            E::SegmentObservation out; assert(E::getSegment(c,out)&&out.index==i&&out.kind==k&&out.provenance.count==w.count);
            if (k==E::SegmentKind::POSITION) {
                assert(w.reg == 0x0060 + 6 * (i - 1));
                assert(E::positionSegmentRegister(i, E::PositionSegmentField::SPEED)->address == w.reg + 2);
                assert(E::positionSegmentRegister(i, E::PositionSegmentField::ACCELERATION_TIME)->address == w.reg + 3);
                assert(E::positionSegmentRegister(i, E::PositionSegmentField::DECELERATION_TIME)->address == w.reg + 4);
                assert(!out.pairOrderKnown&&out.pulseBits==0&&out.pulseWords[0]==0xFFFF);
                assert(E::getSegment(c,out,true,E::WordOrder::HIGH_WORD_FIRST)&&out.pulseBits==0xFFFF8000);
                assert(E::getSegment(c,out,true,E::WordOrder::LOW_WORD_FIRST)&&out.pulseBits==0x8000FFFF);
                Saved<E::SegmentObservation> saved(out); assert(!E::getSegment(c,out,true,static_cast<E::WordOrder>(2))); saved.check(out);
                const auto* reserve=E::positionSegmentRegister(i,E::PositionSegmentField::RESERVED);
                assert(reserve && reserve->address == w.reg + 5 && !E::validateReadRegistersRequest(1,w.reg,6));
                assert(!E::validateWriteSingleRegisterRequest(1,reserve->address,0));
                assert(!E::validateWriteSingleRegisterRequest(1,w.reg,0));
                assert(!E::validateWriteSingleRegisterRequest(1,w.reg+1,0));
                const uint16_t pair[]={1,2};
                // Wired bench 13 W0a promoted the whole pair as one FC10 window (D10); never a half or the reserved word.
                assert(E::validateWriteMultipleRegistersRequest(1,w.reg,pair,2));
                assert(!E::validateWriteMultipleRegistersRequest(1,w.reg+1,pair,2));
            } else if (k == E::SegmentKind::START_SPEED) assert(w.reg == 0x0130 + i - 1);
        }
    }
    for (uint8_t index:{uint8_t(0),uint8_t(17),uint8_t(255)}) {
        E::DriverContext c; c.operationId=999; Saved<E::DriverContext> saved(c);
        for (auto k:{E::SegmentKind::POSITION,E::SegmentKind::SPEED,E::SegmentKind::START_SPEED}) {
            assert(!E::prepareSegmentRead(c,target(),11,17,100,10000,k,index)); saved.check(c);
        }
    }
    E::DriverContext c; assert(!E::prepareSegmentRead(c,target(),11,17,100,10000,static_cast<E::SegmentKind>(3),1));
    assert(!E::prepareSegmentSettings(c,target(),11,E::DriverRequest(),E::DriverPrerequisites(),100,10000));
    for (uint8_t i=3;i<16;++i) assert(field(E::driverFieldAt(i,E::DriverGroup::POSITION_SEGMENT))==0);
}
void rangesAndPolicies() {
    for (auto group:{E::DriverGroup::POSITION_SEGMENT,E::DriverGroup::SPEED_SEGMENT,E::DriverGroup::SEGMENT_START_SPEED}) {
        for (uint8_t index:{uint8_t(1),uint8_t(16)}) {
            auto r=request(group,index); const int32_t maximum=group==E::DriverGroup::SEGMENT_START_SPEED?180:3000;
            for (int32_t value:{int32_t(0),maximum}) {
                r.segmentSpeed=r.segmentStartSpeed=value; auto c=update(r); assert(work(c).value==value);
            }
            r.segmentSpeed=r.segmentStartSpeed=maximum+1; reject(r,prerequisites(r));
            r.segmentSpeed=r.segmentStartSpeed=2147483647; reject(r,prerequisites(r));
            r.segmentSpeed=r.segmentStartSpeed=(-2147483647-1); reject(r,prerequisites(r),group==E::DriverGroup::SEGMENT_START_SPEED?Err::UNSUPPORTED:Err::INVALID_CONFIG);
            r.segmentSpeed=r.segmentStartSpeed=-1;
            if (group==E::DriverGroup::SPEED_SEGMENT) { auto c=update(r); assert(work(c).value==0xFFFF); }
            else reject(r,prerequisites(r),group==E::DriverGroup::POSITION_SEGMENT?Err::INVALID_CONFIG:Err::UNSUPPORTED);
            r=request(group,index); auto p=prerequisites(r);
            p.externalTriggerInhibitedQualified=false; reject(r,p);
            p=prerequisites(r); p.triggerTarget.generation++; reject(r,p);
            p=prerequisites(r); p.triggerConfigurationGeneration++; reject(r,p);
            p=prerequisites(r); p.triggerEarliestUs=201; reject(r,p);
            p=prerequisites(r); p.triggerLatestUs=201; reject(r,p);
            p=prerequisites(r); p.maxAgeUs=80; reject(r,p);
            p=prerequisites(r); p.qualifiedSegment.segmentIndex++; reject(r,p);
            p=prerequisites(r); p.qualifiedSegment.segmentSpeed+=65536; p.qualifiedSegment.segmentStartSpeed+=65536; reject(r,p);
            p=prerequisites(r); p.qualifiedSegment.segmentSpeed-=65536; p.qualifiedSegment.segmentStartSpeed-=65536; reject(r,p);
            p=prerequisites(r); p.previous.segmentIndex=index==1?2:1; reject(r,p);
            p=prerequisites(r); p.previous.raw[0]++; reject(r,p);
            p=prerequisites(r); p.stationaryQualified=false; reject(r,p);
            p=prerequisites(r); p.rawMotion|=4; reject(r,p);
            p=prerequisites(r); p.rawAlarm=1; reject(r,p);
        }
    }
    auto r=request(); r.fields|=field(E::DriverField::SEGMENT_PULSE_TARGET); r.segmentPulseTarget=100;
    reject(r,prerequisites(r)); // A PT target is written alone.
    r=request(); r.fields|=field(E::DriverField::CUSTOM_OUTPUT); reject(r,prerequisites(r));
    r=request(); r.fields|=field(E::DriverField::SEGMENT_ACCELERATION); r.segmentAcceleration=2001; reject(r,prerequisites(r));
    r=request(); r.fields|=field(E::DriverField::SEGMENT_DECELERATION); r.segmentDeceleration=2001; reject(r,prerequisites(r));
    r=request(); r.fields=field(E::DriverField::SEGMENT_ACCELERATION)|field(E::DriverField::SEGMENT_DECELERATION);
    r.segmentAcceleration=0; r.segmentDeceleration=2000; auto c=update(r); assert(work(c).value==0);
    ack(c); supply(c,reply({0})); assert(work(c).value==2000); ack(c); supply(c,reply({2000})); assert(c.state==ReadState::SUCCEEDED);
    auto p=prerequisites(r); p.qualifiedSegment.segmentDeceleration--; reject(r,p);
    for (uint8_t i:{uint8_t(0),uint8_t(17)}) { r.segmentIndex=i; reject(r,p); }
}
void progressAndFailure() {
    auto r=request(); r.fields|=field(E::DriverField::SEGMENT_ACCELERATION)|field(E::DriverField::SEGMENT_DECELERATION);
    for (unsigned boundary=0;boundary<6;++boundary) {
        auto c=update(r);
        for (unsigned i=0;i<boundary;++i) { const auto w=work(c); if(w.write) ack(c); else supply(c,reply({w.value})); }
        const auto before=c.completedSteps; auto cancel=event(c,ReadEventKind::CANCEL);
        assert(E::advanceDriver(c,cancel,c.servicedUs+1));
        assert(c.outcome==E::DriverOutcome::CANCELLED&&c.completedSteps==before);
        Saved<E::DriverContext> saved(c); assert(!E::advanceDriver(c,cancel,c.servicedUs+1)); saved.check(c);
        assert(work(c).kind==E::ActionWork::DONE&&!work(c).length);
    }
    auto c=update(r); E::PreparedDriver w; ack(c); supply(c,reply({121}));
    assert(c.progress[0].acknowledged&&c.progress[0].readbackKnown&&!c.uncertain);
    auto lost=event(c,ReadEventKind::TRANSPORT_FAILURE); lost.transport.txAccepted=8; lost.txComplete=true; lost.transport.executionUnknown=true;
    assert(E::advanceDriver(c,lost,c.servicedUs+1));
    assert(c.outcome==E::DriverOutcome::TRANSPORT_ERROR&&c.uncertain);
    assert(c.effects==(field(E::DriverField::SEGMENT_SPEED)|field(E::DriverField::SEGMENT_ACCELERATION)));
    assert(c.progress[0].readback==121&&c.progress[1].execution==ActionExecution::UNKNOWN&&c.progress[2].execution==ActionExecution::NOT_TRANSMITTED);
    assert(work(c).kind == E::ActionWork::DONE);
    c=update(request()); auto interrupted=event(c,ReadEventKind::CANCEL); interrupted.transport.txAccepted=8;
    interrupted.txComplete=true; interrupted.transport.executionUnknown=true;
    assert(E::advanceDriver(c,interrupted,c.servicedUs+1)&&c.uncertain&&c.effects==field(E::DriverField::SEGMENT_SPEED));
    c=update(request()); ack(c); supply(c,reply({122})); assert(c.outcome==E::DriverOutcome::READBACK_MISMATCH&&c.uncertain);
    c=update(request()); ack(c,false); assert(c.outcome==E::DriverOutcome::UNCONFIRMED_RESPONSE&&c.uncertain);
    c=update(request(),true); ack(c,false);
    assert(c.state==ReadState::ACTIVE&&!c.progress[0].acknowledged&&c.progress[0].execution==ActionExecution::UNKNOWN&&c.uncertain);
    supply(c,reply({121})); assert(c.state==ReadState::SUCCEEDED&&!c.uncertain&&!c.progress[0].acknowledged&&c.progress[0].execution==ActionExecution::UNKNOWN);
    assert(!c.progress[0].activeKnown&&!c.observations[0].responseConfirmed&&c.observations[1].responseConfirmed);
    c=update(request(),true); ack(c,false); supply(c,reply({121}),false); assert(c.outcome==E::DriverOutcome::UNCONFIRMED_RESPONSE&&c.uncertain);
    c=update(request(),true); w=work(c); auto malformed=std::vector<uint8_t>(w.bytes,w.bytes+8); malformed[4]^=1;
    supply(c,malformed,false); assert(c.outcome==E::DriverOutcome::REPLY_ERROR&&c.completedSteps==0);
    c=update(request(),true); auto exception=std::vector<uint8_t>{1,0x86,2}; appendCrc(exception); supply(c,exception,false);
    assert(c.outcome==E::DriverOutcome::REPLY_ERROR&&c.progress[0].execution==ActionExecution::UNKNOWN);
    c=update(request()); supply(c,exception); assert(c.progress[0].execution==ActionExecution::REJECTED&&!c.uncertain);
    c=update(request()); w=work(c); auto bytes=std::vector<uint8_t>(w.bytes,w.bytes+8); auto e=frame(c,bytes,210);
    e.transport.target.generation++; Saved<E::DriverContext> saved(c); assert(!E::advanceDriver(c,e,212)); saved.check(c);
    e=frame(c,bytes,210); e.transport.step++; assert(!E::advanceDriver(c,e,212)); saved.check(c);
    auto q=prerequisites(request()); q.maxAgeUs=120; q.triggerEarliestUs=100; q.triggerLatestUs=110;
    E::DriverContext timed; assert(E::prepareSegmentSettings(timed,target(),12,request(),q,200,9000));
    assert(work(timed).deadlineUs==220); assert(!E::nextDriver(timed,220,w));
    auto deadline=event(timed,ReadEventKind::DEADLINE); assert(E::advanceDriver(timed,deadline,220)&&timed.outcome==E::DriverOutcome::DEADLINE);
    c=update(request()); w=work(c); auto foreignEcho=std::vector<uint8_t>(w.bytes,w.bytes+6);
    foreignEcho[5]++; appendCrc(foreignEcho); supply(c,foreignEcho); assert(c.outcome==E::DriverOutcome::REPLY_ERROR&&c.uncertain);
    c=update(request(),false,230); ack(c); auto rb=reply({121}); e=frame(c,rb,230);
    assert(E::advanceDriver(c,e,232)&&c.outcome==E::DriverOutcome::DEADLINE&&c.uncertain);
    c=update(request(),false,230); ack(c); e=frame(c,rb,225);
    assert(E::advanceDriver(c,e,1000)&&c.state==ReadState::SUCCEEDED&&c.deadlineUs==230);
}
// Wired bench 21 PV4: a PV speed is one FC06 of a 16-bit two's complement word
// within -3000..3000; the PT speed stays non-negative and a negative start
// speed stays SEGMENT_SIGN_UNRESOLVED.
void signedSpeeds() {
    auto r = request(E::DriverGroup::SPEED_SEGMENT, 2);
    for (int32_t value : {int32_t(-30), int32_t(-3000), int32_t(3000)}) {
        r.segmentSpeed = value; auto c = update(r); const auto w = work(c);
        // Record 2 speed: 01 06 RR RR VV VV + CRC.
        std::vector<uint8_t> bytes = {1, 6, uint8_t(w.reg >> 8), uint8_t(w.reg), uint8_t(uint16_t(value) >> 8), uint8_t(uint16_t(value))};
        appendCrc(bytes); assert(w.write && w.function == 6 && std::vector<uint8_t>(w.bytes, w.bytes + w.length) == bytes);
        ack(c); supply(c, reply({uint16_t(value)})); assert(c.state == ReadState::SUCCEEDED);
    }
    const auto refused = [](const E::DriverRequest& q, Err code, E::DriverError detail, const char* message) {
        E::DriverContext c; c.operationId = 999; Saved<E::DriverContext> saved(c);
        const auto status = E::prepareSegmentSettings(c, target(), 12, q, prerequisites(q), 200, 9000);
        assert(!status && status.code == code && status.detail == static_cast<int32_t>(detail) && !std::strcmp(status.msg, message));
        saved.check(c);
    };
    for (int32_t value : {int32_t(-3001), int32_t(3001)}) {
        r.segmentSpeed = value; refused(r, Err::INVALID_CONFIG, E::DriverError::INVALID_CANDIDATE, "segment native value out of range");
    }
    auto pt = request(E::DriverGroup::POSITION_SEGMENT, 2); pt.segmentSpeed = -1;
    refused(pt, Err::INVALID_CONFIG, E::DriverError::INVALID_CANDIDATE, "PT speed is nonnegative");
    auto start = request(E::DriverGroup::SEGMENT_START_SPEED, 2); start.segmentStartSpeed = -1;
    refused(start, Err::UNSUPPORTED, E::DriverError::SEGMENT_SIGN_UNRESOLVED, "negative segment start speed encoding unresolved");
}
void admissionPrecedence() {
    auto r = request(); auto p = prerequisites(r);
    auto c = update(r); const Saved<E::DriverContext> retained(c);
    const auto refuse = [&](Err code, E::DriverError detail, const char* message) {
        const auto status = E::prepareSegmentSettings(c, target(), 12, r, p, 200, 9000);
        assert(status.code == code && status.detail == static_cast<int32_t>(detail));
        assert(!std::strcmp(status.msg, message)); retained.check(c);
    };
    r.segmentIndex = 0; r.fields |= field(E::DriverField::SEGMENT_PULSE_TARGET); r.segmentSpeed = -1;
    p.stationaryQualified = false; p.externalTriggerInhibitedQualified = false;
    refuse(Err::INVALID_CONFIG, E::DriverError::SEGMENT_INDEX, "segment index must be 1..16");
    r.segmentIndex = 1;
    refuse(Err::INVALID_CONFIG, E::DriverError::INVALID_CANDIDATE, "a stored PT target is written alone");
    r.fields &= ~field(E::DriverField::SEGMENT_PULSE_TARGET);
    refuse(Err::INVALID_CONFIG, E::DriverError::INVALID_CANDIDATE, "PT speed is nonnegative");
    r = request();
    refuse(Err::INVALID_CONFIG, E::DriverError::STATIONARY_REQUIRED, "fresh qualified stopped-state and input policy required");
    p.stationaryQualified = true; p.qualifiedSegment.segmentSpeed++;
    refuse(Err::INVALID_CONFIG, E::DriverError::TRIGGER_POLICY_REQUIRED, "fresh exact external-trigger inhibition policy required");
    p.externalTriggerInhibitedQualified = true;
    refuse(Err::INVALID_CONFIG, E::DriverError::TRIGGER_POLICY_REQUIRED, "qualified segment values differ from candidate");
}
// Wired bench 13 W0a and 21 W0b/W0c (D10): the stored PT target is one FC10 of
// its pair at word order 0 then a two-word readback, two's complement within
// +-0x0FFFFFFF.
E::DriverRequest targetRequest(int64_t value, uint8_t index = 3) {
    E::DriverRequest r; r.group = E::DriverGroup::POSITION_SEGMENT; r.segmentIndex = index; r.configurationGeneration = 17;
    r.fields = field(E::DriverField::SEGMENT_PULSE_TARGET); r.segmentPulseTarget = value; return r;
}
void ptRoundTrips() {
    for (uint8_t n = 1; n <= 16; ++n) {
        const uint16_t base = 0x0060 + 6 * (n - 1);
        const int32_t prior = 5000 + n;
        int32_t stored = prior;
        for (int32_t value : {-0x0FFFFFFF, 0x0FFFFFFF, prior}) {
            const auto request = targetRequest(value, n);
            auto p = prerequisites(request);
            auto before = read(E::SegmentKind::POSITION, n);
            supply(before, reply({uint16_t(uint32_t(stored) >> 16), uint16_t(stored), 120, 50, 50}));
            assert(E::getDriver(before, p.previous));
            E::DriverContext c;
            assert(E::prepareSegmentSettings(c, target(), 12, request, p, 200, 9000));
            const auto w = work(c);
            const uint16_t hi = uint16_t(uint32_t(value) >> 16), lo = uint16_t(value);
            assert(w.write && w.function == 16 && w.reg == base && w.count == 2 && w.length == 13);
            assert(w.bytes[7] == hi >> 8 && w.bytes[8] == uint8_t(hi) &&
                   w.bytes[9] == lo >> 8 && w.bytes[10] == uint8_t(lo));
            std::vector<uint8_t> echo(w.bytes, w.bytes + 6); appendCrc(echo);
            auto e = frame(c, echo, c.servicedUs + 2); e.transport.txAccepted = w.length;
            assert(E::advanceDriver(c, e, c.servicedUs + 4));
            const auto verify = work(c);
            assert(!verify.write && verify.function == 3 && verify.reg == base && verify.count == 2);
            supply(c, reply({hi, lo}));
            const auto& result = c.progress[3];
            assert(result.previousWords[0] == uint16_t(uint32_t(stored) >> 16) && result.previousWords[1] == uint16_t(stored));
            assert(result.acknowledged && result.readbackKnown && result.readbackWords[0] == hi && result.readbackWords[1] == lo);
            assert(c.state == ReadState::SUCCEEDED && work(c).kind == E::ActionWork::DONE);
            stored = value;
        }
        assert(stored == prior);
    }
}
void sharedStartMismatch() {
    for (int value : {1, 10, 60, 180}) {
        auto r = request(E::DriverGroup::SEGMENT_START_SPEED);
        r.segmentStartSpeed = value;
        auto c = update(r);
        assert(work(c).function == 6 && work(c).reg == 0x0130);
        ack(c);
        assert(work(c).function == 3 && work(c).count == 1 && work(c).reg == 0x0130);
        supply(c, reply({0}));
        const auto& step = c.progress[0];
        assert(step.acknowledged && step.requested == value && step.readbackKnown && step.readback == 0);
        assert(c.uncertain && c.outcome == E::DriverOutcome::READBACK_MISMATCH && work(c).kind == E::ActionWork::DONE);
    }
}
void ptTargets() {
    // Record 3 = 0x006C: 01 10 00 6C 00 02 04 00 01 86 A0 + CRC (100000 = 0x0001/0x86A0, p75).
    auto r = targetRequest(100000);
    auto c = update(r, true);
    auto w = work(c);
    assert(w.write && w.function == 16 && w.reg == 0x006C && w.count == 2 && w.length == 13);
    std::vector<uint8_t> expected = {1, 0x10, 0x00, 0x6C, 0x00, 0x02, 0x04, 0x00, 0x01, 0x86, 0xA0}; appendCrc(expected);
    assert(std::vector<uint8_t>(w.bytes, w.bytes + w.length) == expected);
    std::vector<uint8_t> ackFrame = {1, 0x10, 0x00, 0x6C, 0x00, 0x02}; appendCrc(ackFrame);
    auto e = frame(c, ackFrame, c.servicedUs + 2); e.transport.txAccepted = 13;
    assert(E::advanceDriver(c, e, c.servicedUs + 4) && c.state == ReadState::ACTIVE);
    w = work(c); assert(!w.write && w.reg == 0x006C && w.count == 2);
    supply(c, reply({0x0001, 0x86A0}));
    assert(c.state == ReadState::SUCCEEDED && c.progress[3].readbackWords[0] == 1 && c.progress[3].readbackWords[1] == 0x86A0);
    assert(c.progress[3].previousWords[0] == 0x1234 && c.progress[3].previousWords[1] == 0x5678);
    assert(c.effects == field(E::DriverField::SEGMENT_PULSE_TARGET));
    // A readback with swapped words is a mismatch.
    c = update(r, true); e = frame(c, ackFrame, c.servicedUs + 2); e.transport.txAccepted = 13;
    assert(E::advanceDriver(c, e, c.servicedUs + 4)); supply(c, reply({0x86A0, 0x0001}));
    assert(c.outcome == E::DriverOutcome::READBACK_MISMATCH && c.uncertain);
    // Bounds of the promoted claim: +-0x0FFFFFFF admitted as two's complement words.
    struct Words { int64_t value; uint16_t high, low; };
    for (const Words t : {Words{0, 0, 0}, Words{E::DRIVER_LIMIT_MAGNITUDE, 0x0FFF, 0xFFFF}, Words{-200, 0xFFFF, 0xFF38},
                          Words{-70000, 0xFFFE, 0xEE90}, Words{-int64_t(E::DRIVER_LIMIT_MAGNITUDE), 0xF000, 0x0001}}) {
        // Record 1 = 0x0060: 01 10 00 60 00 02 04 HH HH LL LL + CRC.
        auto ok = update(targetRequest(t.value, 1)); const auto x = work(ok);
        std::vector<uint8_t> bytes = {1, 0x10, 0x00, 0x60, 0x00, 0x02, 0x04, uint8_t(t.high >> 8), uint8_t(t.high), uint8_t(t.low >> 8), uint8_t(t.low)};
        appendCrc(bytes); assert(x.write && std::vector<uint8_t>(x.bytes, x.bytes + x.length) == bytes);
    }
    // Outside +-0x0FFFFFFF: refused before TX from the exact request, outputs unchanged.
    for (int64_t value : {int64_t(-2147483647 - 1), -int64_t(0x10000000), int64_t(0x10000000)}) {
        const auto outside = targetRequest(value);
        E::DriverContext c; c.operationId = 999; Saved<E::DriverContext> saved(c);
        const auto status = E::prepareSegmentSettings(c, target(), 12, outside, prerequisites(outside), 200, 9000);
        assert(!status && status.code == Err::INVALID_CONFIG &&
               status.detail == static_cast<int32_t>(E::DriverError::INVALID_CANDIDATE) &&
               !std::strcmp(status.msg, "PT target outside -0x0FFFFFFF..0x0FFFFFFF"));
        saved.check(c);
        E::PreparedDriver none; assert(!E::nextDriver(c, 200, none)); // Nothing to transmit.
    }
    // Word order 1 or unknown: refused before TX for either sign; order 1 is never promoted.
    for (const auto& candidate : {r, targetRequest(-200)}) {
        auto p = prerequisites(candidate); p.wordOrder = E::WordOrder::LOW_WORD_FIRST; reject(candidate, p, Err::UNSUPPORTED);
        p = prerequisites(candidate); p.wordOrderKnown = false; reject(candidate, p, Err::UNSUPPORTED);
    }
    auto p = prerequisites(r);
    // Still the segment trigger policy: no inhibition, no write.
    p = prerequisites(r); p.externalTriggerInhibitedQualified = false; reject(r, p);
    // The qualified candidate must be this target: qualifying A never admits B.
    p = prerequisites(r); p.qualifiedSegment.segmentPulseTarget = 100001;
    {
        E::DriverContext c; c.operationId = 999; Saved<E::DriverContext> saved(c);
        const auto status = E::prepareSegmentSettings(c, target(), 12, r, p, 200, 9000);
        assert(!status && status.detail == static_cast<int32_t>(E::DriverError::TRIGGER_POLICY_REQUIRED));
        saved.check(c);
        E::PreparedDriver none; assert(!E::nextDriver(c, 200, none)); // An empty context yields no transaction.
    }
    // Never a speed record or the start-speed record.
    auto other = targetRequest(100); other.group = E::DriverGroup::SPEED_SEGMENT; reject(other, prerequisites(other));
}
// Standalone 04: a rejected, wrongly echoed or short stored-target FC10 reply
// ends the sequence with REPLY_ERROR and publishes no readback words.
void ptTargetReplyFailures() {
    const auto r = targetRequest(100000);
    auto pending = update(targetRequest(-70000));
    auto lost = event(pending, ReadEventKind::TRANSPORT_FAILURE);
    lost.transport.txAccepted = 13;
    lost.txComplete = lost.transport.executionUnknown = true;
    assert(E::advanceDriver(pending, lost, pending.servicedUs + 1));
    assert(pending.outcome == E::DriverOutcome::TRANSPORT_ERROR && pending.uncertain);
    assert(pending.progress[3].execution == ActionExecution::UNKNOWN && !pending.progress[3].readbackKnown);
    assert(work(pending).kind == E::ActionWork::DONE && !work(pending).length);
    std::vector<uint8_t> exception = {1, 0x90, 2}; appendCrc(exception);
    std::vector<uint8_t> wrongEcho = {1, 0x10, 0x00, 0x6D, 0x00, 0x02}; appendCrc(wrongEcho);
    std::vector<uint8_t> wrongCount = {1, 0x10, 0x00, 0x6C, 0x00, 0x01}; appendCrc(wrongCount);
    std::vector<uint8_t> shortAck = {1, 0x10, 0x00, 0x6C, 0x00, 0x02}; appendCrc(shortAck); shortAck.pop_back();
    for (const auto* bytes : {&exception, &wrongEcho, &wrongCount, &shortAck}) {
        auto c = update(r);
        auto& out = c.progress[3]; // Prefilled, so "unchanged" differs from "zeroed".
        out.readbackWords[0] = 0xA5A5; out.readbackWords[1] = 0x5A5A; out.readback = 0xA5A5;
        auto e = frame(c, *bytes, c.servicedUs + 2); e.transport.txAccepted = 13;
        assert(E::advanceDriver(c, e, c.servicedUs + 4));
        const bool rejected = bytes == &exception;
        assert(c.state == ReadState::FAILED && c.outcome == E::DriverOutcome::REPLY_ERROR);
        assert(!out.acknowledged && !out.readbackKnown && out.readbackWords[0] == 0xA5A5 &&
               out.readbackWords[1] == 0x5A5A && out.readback == 0xA5A5);
        assert(out.execution == (rejected ? ActionExecution::REJECTED : ActionExecution::UNKNOWN));
        assert(c.uncertain == !rejected && c.effects == field(E::DriverField::SEGMENT_PULSE_TARGET));
        const auto done = work(c);
        assert(done.kind == E::ActionWork::DONE && done.length == 0);
    }
}
void readFailuresAndLifetime() {
    auto c=read(); auto b=reply({0x1234,0x5678,0xFFFF,50,50}); supply(c,b); b.assign(b.size(),0);
    E::SegmentObservation out; assert(E::getSegment(c,out)&&out.speed==0xFFFF&&!(out.knownFields&field(E::DriverField::SEGMENT_SPEED)));
    Saved<E::SegmentObservation> saved(out);
    for (unsigned failure=0;failure<5;++failure) {
        c=read(); auto bad=reply({0,0,120,50,50});
        if(failure==0) bad.back()^=1;
        if(failure==1) { bad[0]=2; bad.resize(bad.size()-2); appendCrc(bad); }
        if(failure==2) bad=reply({0,120,50,50});
        if(failure==3) { bad={1,0x83,2}; appendCrc(bad); }
        if(failure==4) { bad[1]=4; bad.resize(bad.size()-2); appendCrc(bad); }
        supply(c,bad); assert(c.state==ReadState::FAILED&&!E::getSegment(c,out)); saved.check(out);
    }
    c=read(E::SegmentKind::SPEED); supply(c,reply({0xF447,2001,0})); assert(E::getSegment(c,out)&&out.speed==0xF447&&out.acceleration==2001);
    assert(!(out.knownFields&field(E::DriverField::SEGMENT_SPEED))&&!(out.knownFields&field(E::DriverField::SEGMENT_ACCELERATION)));
    // A PV speed is int16 within -3000..3000 (wired bench 21 PV4): -1 and -3000 are known, -3001 is not.
    for (uint16_t word:{uint16_t(0xFFFF),uint16_t(0xF448)}) {
        c=read(E::SegmentKind::SPEED); supply(c,reply({word,0,0})); assert(E::getSegment(c,out)&&out.speed==word&&(out.knownFields&field(E::DriverField::SEGMENT_SPEED)));
    }
    // The PT speed and the start speed stay non-negative words.
    c=read(E::SegmentKind::START_SPEED); supply(c,reply({0xFFFF})); assert(E::getSegment(c,out)&&!out.knownFields);
}
}
static void testOptionalAgePolicy() {
    const auto r = request(); auto p = prerequisites(r); p.maxAgeUs = 0;
    E::DriverContext c;
    assert(E::prepareSegmentSettings(c, target(), 12, r, p, 100000, 110000));
    assert(work(c).deadlineUs == 110000);
    const Saved<E::DriverContext> saved(c);
    p.maxAgeUs = 10000;
    assert(!E::prepareSegmentSettings(c, target(), 12, r, p, 100000, 110000)); saved.check(c);
    p.maxAgeUs = 0; p.previous.target.generation++;
    assert(!E::prepareSegmentSettings(c, target(), 12, r, p, 100000, 110000)); saved.check(c);
}
int main() {
    ptTargets(); ptRoundTrips(); sharedStartMismatch(); ptTargetReplyFailures(); signedSpeeds();
    testOptionalAgePolicy(); admissionPrecedence(); layouts(); rangesAndPolicies(); progressAndFailure(); readFailuresAndLifetime(); }
