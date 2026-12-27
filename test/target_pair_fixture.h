// SPDX-License-Identifier: MIT
// Included in both motion_profile_app fixtures. All words and faults are simulated.
namespace activePair {
using Kind = Probe::TargetPairKind;
using State = Probe::TargetPairState;
using Result = Probe::TargetPairResult;
using Request = Probe::TargetPairRequest;
using Frame = std::vector<uint8_t>;

const Frame read = crc({1,3,0,0x24,0,2});
const Frame ack = crc({1,16,0,0x24,0,2});
const Frame update = crc({1,16,0,0x24,0,2,4,0,3,0,4});
const Frame restore = crc({1,16,0,0x24,0,2,4,0,1,0,2});

struct Outputs final : BenchIo::Port {
    bool active=false, ready=true;
    BenchIo::Result apply(const BenchIo::Request& r,BenchIo::View& v) override {
        assert(r.op!=BenchIo::Op::ON);
        v=BenchIo::View(); v.nowUs=hardware.time; v.ready=ready; v.outputs[0].active=active;
        return BenchIo::Result::OK;
    }
    void service(uint64_t) override {}
    void quiesce(BenchIo::OffReason) override { active=false; }
} outputs;

Request request(uint32_t source=0, Kind kind=Kind::RESTORE) {
    Request r;
    r.address=1; r.triggersInhibited=true; r.sourceId=source;
    if(source) r.kind=kind;
    else { r.kind=Kind::UPDATE; r.expected=65538; r.target=196612; }
    return r;
}
void fresh() {
    candidateFresh(ESS::WordOrder::HIGH_WORD_FIRST,1,2);
    app->options.benchIo=&outputs;
}
Result result(uint32_t id) {
    Result r;
    assert(copyTargetPair(id,r) && r.operationId==id);
    return r;
}
uint32_t submit(const Request& r) {
    uint32_t id=0;
    const auto status=submitTargetPair(r,id);
    if(!status) std::fprintf(stderr,"pair kind %u source %u, admission %d\n",
        static_cast<unsigned>(r.kind),r.sourceId,static_cast<int>(status.detail));
    assert(status && id && result(id).pending && !releaseTargetPair(id));
    return id;
}
void refused(const Request& r) {
    const auto writes=hardware.writes;
    uint32_t id=999;
    assert(!submitTargetPair(r,id) && id==999 && hardware.writes==writes);
}
void respond(const Frame& bytes) {
    const auto token=app->targetPair.request;
    assert(token.owner);
    reply(token,bytes);
    const auto& current=app->targetPair.request;
    for(unsigned i=0;i<25000 && current.owner==token.owner && current.slot==token.slot &&
        current.generation==token.generation;++i) step();
    assert(!current.owner || current.slot!=token.slot || current.generation!=token.generation);
}
void wait(uint32_t id) {
    for(unsigned i=0;i<400000 && candidateView(id).pending;++i) step();
    assert(!candidateView(id).pending);
    candidatePump();
}
void armRefused(bool group) {
    Probe::InputStartCommand arm; arm.kind=Probe::InputStartCommandKind::ARM;
    arm.value=100; arm.speedRpm=60; arm.group=group;
    Probe::InputStartReply reply;
    const auto admission=inputStartSession(arm,reply);
    assert(!admission && admission.detail==static_cast<int32_t>(Probe::Action::BUSY));
    assert(!reply.operationId && !inputStartActive(*app));
}
void pinned() {
    const auto tx=hardware.writes;
    Probe::MotionProfileView profile;
    assert(!motionProfileSession(Probe::MotionProfileCommand::FORGET,profile));
    assert(!motionProfileSession(Probe::MotionProfileCommand::RESTORE,profile));
    assert(!selectAxis(2));
    Probe::HostRequest changed; changed.tuple=app->serial.active; changed.tuple.baud=9600;
    Probe::HostSnapshot serial;
    assert(hostSerial(app,&changed,serial)==Probe::Action::BUSY);
    Probe::AxisCommand scale; scale.kind=Probe::AxisCommandKind::CONFIGURE;
    scale.field=Probe::AxisField::COMMAND_SCALE; scale.value=Rational(500);
    Probe::AxisView axis;
    assert(!hostAxis(scale,axis));
    uint32_t id=0;
    assert(!submitProfileCandidate(candidate(),id));
    assert(!moveBy(Rational(1),PositionUnit::STEPS,id) && !id);
    armRefused(false);
    BenchIo::Request on; on.op=BenchIo::Op::ON; on.holdMs=50;
    BenchIo::View view;
    assert(benchIoCommand(app,&on,view)==Probe::Action::BUSY);
    refused(request());
    assert(hardware.writes==tx);
}
void unchangedNeighbours(uint16_t high,uint16_t low) {
    candidateSnapshot(high,low);
    const auto& v=app->motionProfile.view;
    const uint16_t original[]={10,100,100,30,1,2};
    assert(!std::memcmp(v.original,original,sizeof(original)) &&
           !std::memcmp(v.current,original,4*sizeof(uint16_t)));
    assert(v.current[4]==high && v.current[5]==low);
}
// Feed Python the real accepted, terminal, inspected and released replies.
void emit(const std::string& scenario) {
    fresh();
    uint32_t source=0;
    for(unsigned command=2;command<=8;command+=3) {
        const bool inverse=command==5, settle=command==8;
        if(command!=2) candidateReadiness();
        const auto args=settle?"settle 1 "+std::to_string(source):
            inverse?"restore 1 "+std::to_string(source):
            scenario=="unchanged"?"update 1 65538 65538":"update 1 65538 196612";
        candidateCommand("@"+std::to_string(command)+" target-pair "+args+" triggers-inhibited\n");
        if(Serial.output.find("\"result\":\"accepted\"")==std::string::npos)
            std::fprintf(stderr,"%s",Serial.output.c_str());
        assert(Serial.output.find("\"result\":\"accepted\"")!=std::string::npos);
        const auto id=app->latestOperationId;
        if(!source) source=id;
        respond(inverse?words({3,4}):scenario=="drift"?words({2,1}):words({1,2}));
        if(scenario=="rejected" || (inverse && scenario=="rejected-restore"))
            respond(crc({1,0x90,3}));
        else if(!(settle || scenario=="drift" || scenario=="unchanged" ||
                  scenario=="lost" || (inverse && scenario=="lost-restore"))) {
            respond(ack);
            const bool mismatch=scenario=="mismatch" || (inverse && (scenario=="restore-mismatch" || scenario=="settle"));
            respond(mismatch?words({1,4}):inverse?words({1,2}):words({3,4}));
        }
        wait(id);
        std::printf("%s",Serial.output.c_str());
        for(unsigned n=1;n<=2;++n) {
            candidateCommand("@"+std::to_string(command+n)+(n==1?" result ":" release ")+std::to_string(id)+"\n");
            std::printf("%s",Serial.output.c_str());
        }
        if(command==2 && !(scenario=="success" || scenario=="lost-restore" || scenario=="rejected-restore" || scenario=="restore-mismatch" ||
                           scenario=="settle")) break;
        if(command==5 && scenario!="settle") break;
    }
}
// One ordinary FC03/2 prior, one FC10/2 and one FC03/2 readback, both directions.
uint32_t verified(uint32_t source=0) {
    const bool inverse=source!=0;
    const auto mark=candidateFrames.size();
    const auto id=submit(request(source));
    const auto before=inverse?words({3,4}):words({1,2});
    const auto after=inverse?words({1,2}):words({3,4});
    if(app->group.declared && memberCurrent(*app,app->group.members[0])) {
        uint32_t other=999;
        const auto status=submitGroupStateRead(other);
        assert(!status && status.detail==static_cast<int32_t>(Probe::Action::BUSY) && other==999);
    }
    respond(before);
    pinned();
    assert(!releaseOperation(id) && !releaseTargetPair(id));
    respond(ack);
    respond(after);
    candidatePump();
    assert(!releaseTargetPair(id)); // The pending view did not copy the final result.
    refused(request());
    const auto r=result(id);
    assert(r.ok && !r.pending && !r.unchanged && r.state==(inverse?State::RESTORED:State::RESTORE_DUE));
    assert(r.execution==ActionExecution::ACKNOWLEDGED && r.sourceId==(inverse?source:id));
    assert(r.original[0]==1 && r.original[1]==2 && r.candidate[0]==3 && r.candidate[1]==4);
    assert(r.priorKnown && r.readbackKnown && r.lastKnown);
    assert(!std::memcmp(r.before,inverse?r.candidate:r.original,sizeof(r.before)));
    assert(!std::memcmp(r.readback,inverse?r.original:r.candidate,sizeof(r.readback)));
    assert(!std::memcmp(r.last,r.readback,sizeof(r.last)));
    assert(r.priorEvidence.length==9 && r.writeEvidence.length==8 && r.readEvidence.length==9);
    assert(!std::memcmp(r.priorEvidence.raw,before.data(),9) && !std::memcmp(r.writeEvidence.raw,ack.data(),8));
    assert(!std::memcmp(r.readEvidence.raw,after.data(),9));
    assert(r.priorEvidence.txAccepted==8 && r.writeEvidence.txAccepted==13 && r.readEvidence.txAccepted==8);
    assert(r.target.address==1 && Probe::sameTarget(r.target,app->axis.target) &&
           r.wordOrder==ESS::WordOrder::HIGH_WORD_FIRST && r.configurationGeneration==app->axis.generation &&
           r.serialGeneration==app->serial.generation);
    assert(candidateFrames.size()==mark+3 && candidateFrames[mark]==read &&
           candidateFrames[mark+1]==(inverse?restore:update) && candidateFrames[mark+2]==read);
    Result missing; missing.operationId=999;
    assert(!copyTargetPair(id+100,missing) && missing.operationId==999);
    assert(!releaseTargetPair(id+100) && result(id).ok);
    assert(releaseTargetPair(id) && !copyTargetPair(id,missing));
    return id;
}
void cycle() {
    fresh();
    Probe::PositionLimitsCommand limits; limits.kind=Probe::PositionLimitsCommandKind::SET;
    std::strcpy(limits.caseName,"pair");
    limits.limits.maximumRpm=300;
    Probe::PositionLimitsView installed;
    assert(installPositionLimits(limits,installed));
    candidateCommand("@711 motion-profile start-speed relation 10 47\n");
    assert(app->positionStartSpeedRelation.qualifiedUs);
    revokePositionStartSpeedRelation(*app,1);
    auto& member=app->group.members[0];
    app->group.count=1; app->group.declared=true; member.address=1;
    member.axis=app->axis;
    member.identity=app->identity;
    member.configuration=app->configuration;
    member.profile=app->motionProfile;
    assert(memberCurrent(*app,member));
    member.storedKnown=member.profile.view.ok=true;
    member.startSpeedRelation.relation.qualifiedUs=hardware.time;
    app->records[0].address=1; app->records[0].storedPosition.qualified=true;
    assert(app->rememberedMoveGeneration);
    const auto source=verified();
    assert(!app->rememberedMoveGeneration && !app->records[0].storedPosition.qualified &&
           !member.storedKnown && !member.profile.view.ok && !member.startSpeedRelation.relation.qualifiedUs);
    pinned();
    refused(request(source)); // The write consumed the stopped sample.
    candidateReadiness();
    unchangedNeighbours(3,4);
    pinned();
    refused(request(source+1));
    app->pairPin.sourceId=0;
    pinned(); refused(request(source)); refused(request(source,Kind::SETTLE));
    app->pairPin.sourceId=source;
    app->pairPin.original[0]=0x1000; refused(request(source)); app->pairPin.original[0]=1;
    app->pairPin.candidate[0]=0x1000; refused(request(source)); app->pairPin.candidate[0]=3;
    auto wrong=request(source); wrong.address=2; refused(wrong);
    auto noInhibit=request(source); noInhibit.triggersInhibited=false; refused(noInhibit);
    ++app->identity.rawDip; refused(request(source)); --app->identity.rawDip;
    ++app->axis.generation; refused(request(source)); --app->axis.generation;
    ++app->serial.generation; refused(request(source)); --app->serial.generation;
    ++app->configuration.raw.subdivision; refused(request(source)); --app->configuration.raw.subdivision;
    verified(source);
    candidateReadiness();
    unchangedNeighbours(1,2);
    assert(app->positionStartSpeedRelationRequired && !app->positionStartSpeedRelation.qualifiedUs);
    assert(inspectPositionLimits(installed) && installed.source==Probe::PositionLimitsSource::INSTALLED &&
           Probe::samePositionLimits(installed.limits,limits.limits));
    refused(request(source));
    Probe::MotionProfileView v;
    assert(motionProfileSession(Probe::MotionProfileCommand::FORGET,v) && selectAxis(2));
    unsigned writes=0;
    for(const auto& frame:candidateFrames) {
        assert(frame[1]==3 || frame==update || frame==restore);
        if(frame[1]!=3) ++writes;
    }
    assert(writes==2 && !inputStartActive(*app));
}
void admission() {
    fresh();
    for(const auto args:{"update 1 65538 196612","update 1 65538 268435456 triggers-inhibited",
                         "restore 1 0 triggers-inhibited","settle 1 4"}) {
        candidateCommand(std::string("@710 target-pair ")+args+"\n");
        assert(Serial.output.find("invalid_arguments")!=std::string::npos);
    }
    outputs.active=true; refused(request()); outputs.active=false;
    const auto next=app->nextOperationId;
    app->nextOperationId=UINT32_MAX-4; refused(request());
    app->nextOperationId=next;
    outputs.ready=false; refused(request()); outputs.ready=true;
    auto& identity=app->identity.provenance;
    const auto earliest=identity.earliestUs;
    identity.earliestUs=identity.latestUs+1; refused(request()); identity.earliestUs=earliest;
    app->configuration.raw.wordOrder=1; refused(request()); app->configuration.raw.wordOrder=0;
    for(const auto n:{-0x10000000,0x10000000}) {
        auto bad=request(); bad.target=n; refused(bad);
        bad=request(); bad.expected=n; refused(bad);
    }
    auto bad=request(); bad.triggersInhibited=false; refused(bad);
    bad=request(); bad.address=2; refused(bad);
    bad=request(); bad.sourceId=1; refused(bad);
    bad=request(); bad.kind=static_cast<Kind>(3); refused(bad);
    refused(request(99)); refused(request(99,Kind::SETTLE));
    const auto configuration=app->configuration;
    const auto state=app->stateCache;
    auto& motion=app->stateCache.blocks[0].value;
    motion.rawAlarm=1; refused(request()); app->stateCache=state;
    motion.rawMotion|=static_cast<uint16_t>(ESS::MotionStatusBit::RUNNING);
    motion.running=true; refused(request()); app->stateCache=state;
    app->stateCache.blocks[2].value.rawSpeed=1; refused(request()); app->stateCache=state;
    app->stateCache.blocks[1].valid=false; refused(request()); app->stateCache=state;
    app->stateCache.blocks[1].value.unknownOutputBits=4; refused(request()); app->stateCache=state;
    app->configuration.raw.inputFunctions[0]=2; app->configuration.raw.inputPolarity=1;
    app->inputWiring[0]=InputWiring::UNCONNECTED;
    assert(singleSettingPolicy(*app,hardware.time)); // Passive path alone cannot prove inverted protection inactive.
    refused(request());
    app->configuration=configuration;
    app->configuration.raw.inputFunctions[0]=7;
    app->stateCache.blocks[1].value.rawInputs=1; refused(request());
    app->configuration=configuration; app->stateCache=state;
    app->inputStart.view.phase=Probe::InputStartPhase::ARMED;
    app->inputStart.view.count=1; app->inputStart.members[0].address=1;
    refused(request()); app->inputStart.view.phase=Probe::InputStartPhase::NONE;
    app->monitorState.settings.enabled=true; refused(request()); app->monitorState.settings.enabled=false;
    assert(app->owner.beginConfiguration(nowUs())); refused(request());
    assert(app->owner.finishConfiguration(timing(),nowUs()));
    ++app->identity.rawVersion;
    bad=request(); bad.target=-42; refused(bad);
    bad=request(); bad.expected=-42; refused(bad);
    --app->identity.rawVersion;
    assert(candidateFrames.empty());
    auto same=request(); same.target=same.expected;
    const auto id=submit(same); respond(words({1,2})); candidatePump();
    const auto r=result(id);
    assert(r.ok && r.unchanged && !r.readbackKnown && r.state==State::NONE);
    assert(r.execution==ActionExecution::NOT_TRANSMITTED && !r.writeEvidence.txAccepted);
    assert(candidateFrames.size()==1 && candidateFrames[0]==read && releaseTargetPair(id));
    for(const auto order:{ESS::WordOrder::LOW_WORD_FIRST,static_cast<ESS::WordOrder>(2)}) {
        candidateFresh(order,1,2); refused(request()); assert(candidateFrames.empty());
    }
    fresh();
    candidateCommand("@711 motion-profile start-speed relation 10 47\n");
    uint32_t move=0;
    assert(moveBy(100,PositionUnit::STEPS,move,60));
    refused(request());
    assert(cancelOperation(move));
    candidatePump();
    assert(candidateFrames.empty() && releaseMove(move));
    advanceHardware(hardware.time+1000000);
    refused(request());
}
void queued() {
    for(bool inverse:{false,true}) for(unsigned fault=0;fault<12;++fault) {
        fresh();
        const auto source=inverse?verified():0;
        if(inverse) candidateReadiness();
        app->options.observationMaxAgeMs=1000;
        const auto mark=candidateFrames.size();
        const auto id=submit(request(source));
        respond(inverse?words({3,4}):words({1,2}));
        assert(!app->owner.txAccepted(app->targetPair.request));
        switch(fault) {
        case 0: ++app->axis.generation; break;
        case 1: ++app->bindingGeneration; break;
        case 2: ++app->serial.generation; break;
        case 3: advanceHardware(hardware.time+1000000); break;
        case 4: app->stateCache.blocks[1].valid=false; break;
        case 5: assert(cancelOperation(id)); break;
        case 6: ++app->identity.rawActiveNode; break;
        case 7: app->configuration.wordOrder=ESS::WordOrder::LOW_WORD_FIRST; break;
        case 8: outputs.active=true; break;
        case 9: ++app->configuration.raw.wordOrder; break;
        case 10: ++app->identity.rawDip; break;
        case 11: ++app->configuration.raw.subdivision; break;
        }
        wait(id);
        outputs.active=false;
        const auto r=result(id);
        assert(!r.ok && r.priorKnown && !r.writeEvidence.txAccepted && r.execution==ActionExecution::NOT_TRANSMITTED);
        assert(r.state==(inverse?State::RESTORE_DUE:State::NONE));
        assert(candidateFrames.size()==mark+1 && candidateFrames.back()==read);
        assert(releaseTargetPair(id));
    }
}
enum class Fault { NO_PRIOR, BAD_PRIOR, DRIFT, INCOMPLETE_TX, LOST_ACK, WRONG_ECHO, BAD_ACK,
                   LATE, REJECTED, NO_READBACK, BAD_READBACK, HIGH, LOW, SWAPPED };
void faultCase(bool inverse,Fault fault) {
    fresh();
    const auto source=inverse?verified():0;
    if(inverse) candidateReadiness();
    const auto mark=candidateFrames.size();
    const auto id=submit(request(source));
    const auto prior=inverse?words({3,4}):words({1,2});
    const auto restored=inverse?words({1,2}):words({3,4});
    auto bad=[](Frame frame) { frame.back()^=0x80; return frame; };
    if(fault!=Fault::NO_PRIOR)
        respond(fault==Fault::BAD_PRIOR?bad(prior):fault==Fault::DRIFT?
            (inverse?words({4,3}):words({2,1})):prior);
    switch(fault) {
    case Fault::INCOMPLETE_TX: hardware.txCharacterUs=0; break;
    case Fault::WRONG_ECHO: respond(crc({1,16,0,0x24,0,3})); break;
    case Fault::BAD_ACK: respond(bad(ack)); break;
    case Fault::REJECTED: respond(crc({1,0x90,3})); break;
    case Fault::LATE:
        for(unsigned i=0;i<25000 && !app->owner.txAccepted(app->targetPair.request);++i) step();
        assert(app->owner.txAccepted(app->targetPair.request));
        scheduleReply(hardware.time+app->serial.timing.responseTimeoutUs+20000,ack);
        break;
    case Fault::NO_READBACK: respond(ack); break;
    case Fault::BAD_READBACK: respond(ack); respond(bad(restored)); break;
    case Fault::HIGH: respond(ack); respond(inverse?words({3,2}):words({1,4})); break;
    case Fault::LOW: respond(ack); respond(inverse?words({1,4}):words({3,2})); break;
    case Fault::SWAPPED: respond(ack); respond(inverse?words({2,1}):words({4,3})); break;
    default: break;
    }
    wait(id);
    candidatePump(4000);
    const auto r=result(id);
    const bool sent=fault>=Fault::INCOMPLETE_TX, acknowledged=fault>=Fault::NO_READBACK;
    assert(!r.ok && !r.pending && r.priorKnown==(sent || fault==Fault::DRIFT));
    assert(candidateFrames.size()==mark+1+sent+acknowledged && candidateFrames[mark]==read);
    if(sent) assert(candidateFrames[mark+1]==(inverse?restore:update));
    if(acknowledged) assert(candidateFrames[mark+2]==read);
    assert(r.execution==(!sent?ActionExecution::NOT_TRANSMITTED:
        acknowledged?ActionExecution::ACKNOWLEDGED:
        fault==Fault::REJECTED?ActionExecution::REJECTED:ActionExecution::UNKNOWN));
    assert(r.writeEvidence.txAccepted==(sent?13u:0u) && r.readbackKnown==(fault>=Fault::HIGH));
    const auto error=!sent?(fault==Fault::DRIFT?"prior_mismatch":"prior_read"):
        !acknowledged?"write":r.readbackKnown?"readback_mismatch":"readback_failed";
    assert(!std::strcmp(r.error,error));
    if(sent || inverse) {
        assert(r.sourceId==(inverse?source:id) && r.original[0]==1 && r.original[1]==2 && r.lastKnown);
        if(r.readbackKnown) assert(!std::memcmp(r.last,r.readback,sizeof(r.last)));
        else if(r.priorKnown) assert(!std::memcmp(r.last,r.before,sizeof(r.last)));
        else assert(r.last[0]==3 && r.last[1]==4);
    }
    if(!inverse && !sent) assert(!r.sourceId);
    if(sent || (inverse && fault==Fault::DRIFT)) assert(r.state==State::UNRESOLVED);
    assert(releaseTargetPair(id));
    if(inverse || sent) {
        pinned();
        if(r.state==State::UNRESOLVED) refused(request(r.sourceId));
    }
}
void drift() {
    for(bool inverse:{false,true}) for(uint16_t model:{0x4EEA,0x1111}) {
        fresh();
        const auto source=inverse?verified():0;
        if(inverse) candidateReadiness();
        uint32_t other=0;
        assert(probe(app,123,1,other)==Probe::Action::OK);
        reply(findRecord(*app,other)->requestId,words({model}));
        for(unsigned i=0;i<2000 && app->modelOperationId!=other;++i) step();
        assert(app->modelOperationId==other && app->model==model);
        if(model==0x4EEA) { verified(source); continue; }
        refused(request(source));
        if(inverse) pinned();
    }
    fresh();
    const auto changed=verified();
    candidateReadiness();
    unchangedNeighbours(7,8);
    pinned();
    refused(request(changed));
    const auto settle=submit(request(changed,Kind::SETTLE));
    wait(settle); // No new FC03 reply. Preserve the checked profile observation.
    const auto missing=result(settle);
    assert(!missing.priorKnown && missing.state==State::UNRESOLVED && missing.sourceId==changed);
    assert(missing.original[0]==1 && missing.original[1]==2 && missing.last[0]==7 && missing.last[1]==8);
    assert(releaseTargetPair(settle));
    for(bool memberOnly:{false,true}) {
        fresh();
        Probe::MotionProfileView profile;
        assert(motionProfileSession(Probe::MotionProfileCommand::FORGET,profile) && !profile.saved);
        assert(app->rememberedMoveGeneration && app->rememberedMoveWords[3]==1 && app->rememberedMoveWords[4]==2);
        auto& m=app->group.members[0];
        app->group.declared=true; app->group.count=1; m.address=1;
        m.storedKnown=true;
        std::memcpy(m.storedWords,app->rememberedMoveWords,sizeof(m.storedWords));
        if(memberOnly) app->rememberedMoveGeneration=0;
        else m.storedKnown=false;
        const auto id=submit(request());
        respond(words({2,1}));
        const auto r=result(id);
        assert(!r.ok && !r.sourceId && r.priorKnown && r.last[0]==2 && r.last[1]==1);
        assert(!app->rememberedMoveGeneration && !m.storedKnown && releaseTargetPair(id));
        assert(candidateFrames.size()==1 && candidateFrames[0]==read);
    }
    fresh();
    const auto source=verified();
    candidateReadiness();
    const auto mark=candidateFrames.size();
    const auto id=submit(request(source));
    reply(app->targetPair.request,words({4,3}));
    assert(cancelOperation(id));
    wait(id);
    const auto r=result(id);
    assert(r.cancelled && r.priorKnown && r.state==State::UNRESOLVED && r.sourceId==source);
    assert(r.last[0]==4 && r.last[1]==3 && !r.writeEvidence.txAccepted && releaseTargetPair(id));
    assert(candidateFrames.size()==mark+1 && candidateFrames.back()==read);
    pinned();
    refused(request(source));
}
void settlement() {
    fresh();
    const auto source=verified();
    candidateReadiness();
    const auto id=submit(request(source));
    respond(words({3,4}));
    wait(id); // Lost inverse ACK.
    const auto lost=result(id);
    assert(lost.state==State::UNRESOLVED && lost.execution==ActionExecution::UNKNOWN && releaseTargetPair(id));
    pinned();
    const auto mark=candidateFrames.size();
    uint32_t recovery=0;
    assert(submitRecovery(recovery));
    for(unsigned i=0;i<250000 && app->owner.recovering();++i) step();
    assert(!app->owner.recovering() && !app->owner.needsRecovery());
    Rtu::RecoveryResult recovered; bool pending=true;
    assert(copyRecoveryResult(recovery,recovered,pending) && !pending &&
           recovered.outcome==Rtu::RecoveryOutcome::RECOVERED && releaseOperation(recovery));
    candidateReadiness();
    candidateCommand("@712 read identity\n"); const auto identity=app->latestOperationId;
    candidateReadReply(identity,words({0x4EEA,0x0029,1,0})); candidatePump(); assert(releaseOperation(identity));
    pinned();
    refused(request(source));
    refused(request(source+1,Kind::SETTLE));
    for(bool original:{false,true}) {
        const auto check=submit(request(source,Kind::SETTLE));
        respond(original?words({1,2}):words({3,4})); candidatePump();
        const auto r=result(check);
        assert(r.ok==original && r.sourceId==source && r.original[0]==1 && r.original[1]==2);
        assert(r.state==(original?State::RESTORED:State::UNRESOLVED));
        assert(r.execution==ActionExecution::NOT_TRANSMITTED && !r.writeEvidence.txAccepted &&
               r.priorKnown && r.lastKnown && !r.readbackKnown);
        assert(releaseTargetPair(check));
        if(!original) { pinned(); refused(request(source)); }
    }
    assert(candidateFrames[candidateFrames.size()-2]==read && candidateFrames.back()==read);
    for(auto i=mark;i<candidateFrames.size();++i) assert(candidateFrames[i][1]==3);
    assert(selectAxis(2));
}
void stopDuringWrite() {
    for(bool inverse:{false,true}) for(bool sent:{false,true}) {
        fresh();
        const auto source=inverse?verified():0;
        if(inverse) candidateReadiness();
        const auto mark=candidateFrames.size();
        const auto id=submit(request(source));
        respond(inverse?words({3,4}):words({1,2}));
        if(sent) reply(app->targetPair.request,ack);
        StopPolicy stop; stop.behavior=StopBehavior::DIRECT;
        uint32_t stopId=0; assert(submitStop(1,stop,stopId));
        wait(id);
        const auto r=result(id);
        assert(!r.ok && r.cancelled && !r.readbackKnown);
        assert(r.execution==(sent?ActionExecution::ACKNOWLEDGED:ActionExecution::NOT_TRANSMITTED));
        assert(r.state==(sent?State::UNRESOLVED:inverse?State::RESTORE_DUE:State::NONE));
        auto* record=findRecord(*app,stopId); assert(record);
        reply(record->requestId,crc({1,6,0,0x27,2,0}));
        for(unsigned i=0;i<25000 && record->action.step==0;++i) step();
        reply(record->requestId,words({0,1}));
        for(unsigned i=0;i<25000 && !terminal(*app,*record);++i) step();
        ActionResult stopped;
        assert(copyActionResult(stopId,stopped) && !stopped.pending &&
               stopped.action.completion==ActionCompletion::OBSERVED && releaseOperation(stopId));
        assert(candidateFrames.size()==mark+3+sent && candidateFrames[mark]==read);
        if(sent) assert(candidateFrames[mark+1]==(inverse?restore:update));
        assert(candidateFrames[mark+1+sent]==crc({1,6,0,0x27,2,0}) && candidateFrames.back()==crc({1,3,0,6,0,2}));
        assert(releaseTargetPair(id));
        if(inverse || sent) pinned();
    }
}
void signedOriginal() {
    candidateSetup(ESS::WordOrder::HIGH_WORD_FIRST);
    candidateFrames.clear(); captureCandidateFrames=true;
    auto change=request(); change.expected=-2; change.target=0x0FFFFFFF;
    const auto source=submit(change);
    respond(words({0xFFFF,0xFFFE})); respond(ack); respond(words({0x0FFF,0xFFFF})); candidatePump();
    assert(result(source).ok && releaseTargetPair(source));
    assert(candidateFrames.size()==3 && candidateFrames[1]==crc({1,16,0,0x24,0,2,4,0x0F,0xFF,0xFF,0xFF}));
    candidateReadiness();
    const auto id=submit(request(source));
    respond(words({0x0FFF,0xFFFF})); respond(ack); respond(words({0xFFFF,0xFFFE})); candidatePump();
    assert(result(id).ok && result(id).state==State::RESTORED && releaseTargetPair(id));
    assert(candidateFrames[candidateFrames.size()-2]==crc({1,16,0,0x24,0,2,4,0xFF,0xFF,0xFF,0xFE}));
}
void test() {
    cycle();
    signedOriginal();
    admission();
    fresh();
    app->group.declared=true; app->group.count=1; app->group.members[0].address=2;
    verified();
    armRefused(true); // The shared pulse could reach pinned drive 1 outside the group.
    drift();
    queued();
    for(bool inverse:{false,true}) {
        for(auto fault:{Fault::NO_PRIOR,Fault::BAD_PRIOR,Fault::DRIFT,Fault::INCOMPLETE_TX,Fault::LOST_ACK,
                        Fault::WRONG_ECHO,Fault::BAD_ACK,Fault::LATE,Fault::REJECTED,Fault::NO_READBACK,Fault::BAD_READBACK,
                        Fault::HIGH,Fault::LOW,Fault::SWAPPED}) faultCase(inverse,fault);
    }
    settlement();
    stopDuringWrite();
    std::printf("Active target pair: App %zu, pin %zu, result %zu, session %zu bytes\n",
        sizeof(App),sizeof(app->pairPin),sizeof(Result),sizeof(app->targetPair));
}
} // namespace activePair
