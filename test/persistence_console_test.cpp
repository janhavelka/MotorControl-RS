// SPDX-License-Identifier: MIT
#include "../examples/probe_cli/ProbeConsole.h"
#include <cassert>
#include <cstring>
#include <limits>
#include <string>
#include <vector>
namespace Probe=MotorControlRSExample::Probe;
namespace Ess=MotorControlRS::ESS_RS;
namespace {
struct Fake {
    std::vector<std::string> lines;
    unsigned calls=0,writes=0;
    Probe::PersistenceCommand request;
    Probe::PersistenceView view;
    Ess::PersistenceContext retained;
    Probe::Action result=Probe::Action::OK;
    static bool emit(void* p,const char* data,std::size_t size) {
        assert(size<Probe::OUTPUT_CAPACITY && data[0]=='{' && data[size-1]=='}');
        static_cast<Fake*>(p)->lines.emplace_back(data,size);return true;
    }
    static void snapshot(void*,Probe::Snapshot& out){out.address=7;}
    static Probe::Action persistence(void* p,const Probe::PersistenceCommand* c,Probe::PersistenceView& out) {
        auto& f=*static_cast<Fake*>(p);++f.calls;
        if(c){f.request=*c;if(c->kind==Probe::PersistenceCommandKind::BEGIN)++f.writes;}
        out=f.view;return f.result;
    }
    // Wired bench 17 routes: record the parsed request, reply with the stored view.
    unsigned factCalls=0;
    Probe::PersistenceFactsCommand facts;Probe::PersistenceFactsView factsView;
    Probe::NodeCommand node;Probe::NodeView nodeView;
    static Probe::QualificationReply persistenceFacts(void* p,const Probe::PersistenceFactsCommand& c,Probe::PersistenceFactsView& out){
        auto& f=*static_cast<Fake*>(p);++f.factCalls;f.facts=c;out=f.factsView;return Probe::QualificationReply(Probe::Action::OK);
    }
    static Probe::QualificationReply persistenceNode(void* p,const Probe::NodeCommand& c,Probe::NodeView& out){
        auto& f=*static_cast<Fake*>(p);++f.factCalls;f.node=c;out=f.nodeView;
        Probe::QualificationReply r(c.dipObserved||c.kind!=Probe::NodeCommandKind::RESTORE?Probe::Action::OK:Probe::Action::UNAVAILABLE);
        if(r.result!=Probe::Action::OK)r.reason="dip_fact_required";
        return r;
    }
    static Probe::Action probe(void*,uint32_t,uint8_t,uint32_t&){return Probe::Action::UNAVAILABLE;}
    static Probe::Action recover(void*,uint32_t,uint32_t&){return Probe::Action::UNAVAILABLE;}
    static void reset(void*){}
    Probe::Host hooks(){Probe::Host h;h.context=this;h.emitLine=emit;h.snapshot=snapshot;h.persistence=persistence;h.startProbe=probe;h.recover=recover;h.resetStats=reset;
        h.persistenceFacts=persistenceFacts;h.persistenceNode=persistenceNode;return h;}
    bool has(const char* s)const{return !lines.empty() && lines.back().find(s)!=std::string::npos;}
};
void send(Probe::Console& c,const std::string& s){for(char v:s)c.feed(v);c.feed('\n');}
void extreme(Ess::ReadStepObservation& p) {
    p.first=65535;p.count=65535;p.length=Ess::READ_MAX_REPLY_BYTES;p.receivedLength=p.length;
    std::memset(p.raw,0xFF,sizeof(p.raw));
    p.attemptedUs=p.earliestUs=p.latestUs=p.deliveredUs=std::numeric_limits<uint64_t>::max();
}
}
int main(){
    Fake f;Probe::Console c(f.hooks(), Probe::Format::JSON);
    send(c,"help persistence");assert(f.has("host before") && f.has("plan|begin"));
    send(c,"persistence");assert(f.has("\"action\":-1") && f.has("\"context\":null"));
    const unsigned before=f.calls;
    for(const char* bad:{"begin","begin save extra","begin all","plan factory","verify extra","finish extra","host requested","host","snapshot extra","save","begin save 1"}){
        send(c,std::string("persistence ")+bad);assert(f.has("\"ok\":false"));
    }
    assert(f.calls==before && !f.writes);
    send(c,"persistence plan save");assert(f.request.kind==Probe::PersistenceCommandKind::PREVIEW && f.request.request==Ess::PersistenceKind::SAVE);
    assert(f.has("\"register\":45,\"value\":66") && f.has("\"durability\":\"unverified\""));
    send(c,"persistence plan factory-restore");assert(f.request.request==Ess::PersistenceKind::FACTORY_RESTORE && f.has("\"value\":65"));
    assert(!f.writes);
    f.result=Probe::Action::UNAVAILABLE;send(c,"persistence begin save");assert(f.has("\"ok\":false") && f.has("\"route_ready\":false"));
    f.result=Probe::Action::OK;
    const char* phases[]={"snapshot","verify","host before","finish"};
    const Probe::PersistenceCommandKind kinds[]={Probe::PersistenceCommandKind::SNAPSHOT,Probe::PersistenceCommandKind::VERIFY,Probe::PersistenceCommandKind::SELECT_BEFORE,Probe::PersistenceCommandKind::FINISH};
    for(unsigned n=0;n<4;++n){send(c,std::string("persistence ")+phases[n]);assert(f.request.kind==kinds[n]);}
    f.view.context=&f.retained;f.view.owned=true;f.view.parentSession=true;f.view.finished=true;f.view.invocations=2;
    f.retained.operationId=0xFFFFFFFFu;f.retained.effects=f.retained.uncertain=true;f.retained.verificationKnown=true;
    f.retained.startedUs=f.retained.deadlineUs=std::numeric_limits<uint64_t>::max();
    for(auto& p:f.retained.before.beforeConfig.provenance)extreme(p);
    extreme(f.retained.before.beforeIdentity.provenance);extreme(f.retained.before.stationary.provenance);
    f.retained.verification.config=f.retained.before.beforeConfig;f.retained.verification.identity=f.retained.before.beforeIdentity;f.retained.verification.stationary=f.retained.before.stationary;
    for(auto& field:f.retained.fields){field.reg=field.before=field.readback=65535;field.sourceAccess="RW/S";field.readbackKnown=field.survivedRestart=true;}
    f.retained.writeEvidence.length=Ess::ACTION_MAX_REPLY_BYTES;std::memset(f.retained.writeEvidence.raw,0xFF,sizeof(f.retained.writeEvidence.raw));
    f.retained.writeEvidence.earliestUs=f.retained.writeEvidence.latestUs=f.retained.writeEvidence.deliveredUs=std::numeric_limits<uint64_t>::max();
    send(c,"persistence inspect");assert(f.has("\"context\":{") && !f.has("output_full"));assert(f.has("18446744073709551615"));
    assert(f.has("\"parent_session\":true,\"finished\":true,\"invocations\":2"));
    // A fresh snapshot after the historical invocation must remain visible. Use
    // the actual reviewed window sizes and maximum numeric formatting widths.
    Ess::PersistencePrerequisites next=f.retained.before;
    next.beforeConfig.operationId=next.beforeIdentity.operationId=next.stationary.operationId=0xFFFFFFFFu;
    next.configurationGeneration=0xFFFFFFFFu;
    next.beforeConfig.target.id=next.beforeConfig.target.generation=0xFFFFFFFFu;next.beforeConfig.target.address=247;
    next.beforeConfig.raw.direction=next.beforeConfig.raw.subdivision=next.beforeConfig.raw.customNode=next.beforeConfig.raw.baud=next.beforeConfig.raw.format=65535;
    next.beforeConfig.raw.overLimitStop=next.beforeConfig.raw.softLimitEnable=next.beforeConfig.raw.wordOrder=next.beforeConfig.raw.inputPolarity=65535;
    next.beforeConfig.raw.algorithm=next.beforeConfig.raw.encoderResolution=65535;
    for(auto& input:next.beforeConfig.raw.inputFunctions)input=65535;
    next.beforeIdentity.rawModel=next.beforeIdentity.rawVersion=next.beforeIdentity.rawActiveNode=next.beforeIdentity.rawDip=65535;
    next.stationary.rawAlarm=next.stationary.rawMotion=65535;
    const uint8_t counts[]={2,3,3,5,2};
    for(unsigned i=0;i<5;++i)next.beforeConfig.provenance[i].length=5+2*counts[i];
    next.beforeIdentity.provenance.length=13;next.stationary.provenance.length=9;
    f.retained.before=next;f.retained.verification.config=next.beforeConfig;
    f.retained.verification.identity=next.beforeIdentity;f.retained.verification.stationary=next.stationary;
    f.view.baseline=&next;f.view.snapshotKnown=true;f.view.snapshotFailed=true;f.view.verificationAttempts=2;
    send(c,"persistence inspect");assert(f.has("\"baseline\":{") && !f.has("output_full"));
    assert(f.has("\"snapshot_failed\":true,\"verification_attempts\":2"));
    const auto writes=f.writes;send(c,"persistence inspect");assert(f.writes==writes);
    Fake absent;auto h=absent.hooks();h.persistence=nullptr;Probe::Console legacy(h, Probe::Format::JSON);
    send(legacy,"help");assert(!absent.has("\"persistence\""));send(legacy,"persistence inspect");assert(absent.has("unavailable") && !absent.calls);
    send(c,"caps");assert(f.has("\"persistence\":true"));
    // Factory restore is refused before TX, so caps lists it with its reason.
    assert(f.has("\"persistence_operations\":[\"save\"],\"persistence_refused_operations\":"
                 "{\"factory_restore\":\"recommissioning_unavailable\"}"));
    // Wired bench 17 facts and custom-node grammar.
    const unsigned factCalls=f.factCalls;
    const char* refusedFacts[][2]={{"install save stationary effects route-back","missing_fact"},
        {"install save stationary effects route-back backup 0","invalid_token"},
        {"install save stationary effects route-back backup 123456789","invalid_token"},
        {"install save stationary effects route-back backup","invalid_token"},
        {"install save stationary effects route-back backup 1 backup 2","duplicate_fact"},
        {"install save stationary effects route-back backup 1a complete-backup","fact_not_applicable"},
        {"install save stationary effects backup 1a","missing_fact"},
        {"install save stationary stationary effects route-back backup 1a","duplicate_fact"},
        {"install save stationary effects route-back backup 1a quick","unknown_fact"},
        {"install all stationary effects route-back backup 1a","invalid_kind"},{"inspect extra","invalid_arguments"}};
    for(const auto& row:refusedFacts){send(c,std::string("persistence qualification ")+row[0]);assert(f.has(row[1]) && f.has("\"ok\":false"));}
    for(const char* bad:{"restart observed 4 beef","restart","marker set 7","marker read",
                         "node restore 256 5","node restore 0 0","node restore 0","node set 0 5","node record extra",
                         "node restore 0 5 dip","node restore 0 5 dip-observed extra"}){
        send(c,std::string("persistence ")+bad);assert(f.has("\"ok\":false"));
    }
    assert(f.factCalls==factCalls && f.writes==writes);
    send(c,"persistence qualification install save stationary effects route-back backup 1A2b3C4d");
    assert(f.has("persistence-qualification-install") && f.has("\"ok\":true"));
    assert(f.facts.action==Probe::FactsAction::INSTALL && f.facts.kind==Ess::PersistenceKind::SAVE && f.facts.backupToken==0x1A2B3C4Du);
    assert(f.facts.stationary && f.facts.effects && f.facts.routeBack && !f.facts.completeBackup);
    send(c,"persistence qualification install factory-restore route-back effects stationary complete-backup backup ffffffff");
    assert(f.facts.kind==Ess::PersistenceKind::FACTORY_RESTORE && f.facts.completeBackup && f.facts.backupToken==0xFFFFFFFFu);
    f.factsView.facts.present=true;f.factsView.facts.backupToken=0x1A2B3C4Du;f.factsView.validity=Probe::FactsValidity::EXPIRED;
    send(c,"persistence qualification inspect");
    assert(f.has("\"validity\":\"expired\"") && f.has("\"backup_token\":\"1a2b3c4d\"") && f.has("\"bus_traffic\":false"));
    send(c,"persistence qualification revoke");assert(f.facts.action==Probe::FactsAction::REVOKE && f.has("\"ok\":true"));
    const unsigned before17=f.factCalls;
    // A witness needs an explicit target, snapshot or SAVE, and a continuous controller time.
    using Kind = Probe::PersistenceCommandKind;
    const unsigned priorCalls = f.calls;
    for (const char* bad : {"baseline 1 2 stored 0 999 120 100 100", "baseline 248 2 stored 3 999 120 100 100",
                            "baseline 1 2 stored 3 0 120 100 100", "baseline 1 0 stored 3 999 120 100 100",
                            "baseline 1 2 stored 3 999 0 100 100", "baseline 1 2 stored 3 999 120 2001 100",
                            "marker 1 4 61", "marker 1 4 0", "marker 1 4 -1", "marker 1 4 7 100",
                            "restart 1 4 5 no-restart 3 999", "restore 1 4 5 power-cycle 3 999",
                            "restart 1 4 0 power-cycle 3 999", "restart 1 4 5 power-cycle 3 18446744073709551616",
                            "restart 1 4 5 power-cycle 3 -1", "restore 1 4 5 no-restart 0 999",
                            "baseline 1 2 stored 2 999 120 100 100", "restart 1 4 5 power-cycle 4 999",
                            "restore 1 4 5 no-restart 5 999"}) {
        send(c, std::string("persistence ") + bad + " 123");
        assert(f.has("\"ok\":false"));
    }
    for (const char* suffix : {"", " 0", " -1", " 18446744073709551616"}) {
        send(c, std::string("persistence marker 1 4 7") + suffix);
        assert(f.has("\"ok\":false"));
    }
    assert(f.calls == priorCalls);
    Probe::PersistenceWitness witness;
    witness.phase = Probe::WitnessPhase::READY;
    witness.address = 1; witness.snapshotId = 2; witness.priorId = 3;
    witness.baselineUs = witness.bootId = f.view.bootId = UINT64_MAX;
    witness.stored[0] = 120; witness.stored[1] = 2000; witness.stored[2] = 0;
    f.view.witness = &witness;
    send(c, "@4294967295 persistence baseline 247 4294967294 stored 4294967295 18446744073709551615 3000 2000 2000 18446744073709551615");
    const auto& q = f.request;
    assert(q.kind == Kind::BASELINE && q.address == 247 && q.token == UINT32_MAX-1 && q.sourceId == UINT32_MAX);
    assert(q.bootId == UINT64_MAX && q.observedUs == UINT64_MAX && q.speed == 3000 && q.acceleration == 2000 && q.deceleration == 2000);
    assert(f.has("\"boot_id\":18446744073709551615,\"baseline\":") && f.has("\"phase\":\"ready\",\"boot_id\":18446744073709551615"));
    assert(f.has("\"action\":6") && f.has("\"phase\":\"ready\"") && f.has("\"stored\":[120,2000,0]"));
    send(c, "persistence marker 1 4 7 123");
    assert(q.kind == Kind::MARKER && q.token == 4 && q.speed == 7 && !q.acceleration && !q.deceleration);
    send(c, "persistence restart 1 4 5 power-cycle 99 5000000000 123");
    assert(q.kind == Kind::RESTART && q.token == 4 && q.markerId == 5 && q.sourceId == 99 && q.observedUs == 5000000000ULL);
    send(c, "persistence restore 1 4 5 no-restart 100 5000000001 123");
    assert(q.kind == Kind::RESTORE && q.markerId == 5 && q.sourceId == 100 && q.observedUs == 5000000001ULL);
    // Both receipts and a full retained context must fit at maximum formatting widths.
    witness.phase = Probe::WitnessPhase::RESTORED;
    witness.marker.kind = Probe::ParameterWriteKind::VELOCITY_SET;
    witness.restore.kind = Probe::ParameterWriteKind::VELOCITY_RESTORE;
    witness.priorUs = witness.observedUs = witness.afterUs = UINT64_MAX;
    witness.binding = witness.serialGeneration = witness.configurationGeneration = UINT32_MAX;
    witness.snapshotId = witness.saveId = witness.priorId = witness.baselineSource = UINT32_MAX;
    witness.observationSource = witness.afterId = UINT32_MAX;
    for (auto* receipt : {&witness.marker, &witness.restore}) {
        receipt->first = 29; receipt->count = 3; receipt->target.address = 247;
        receipt->target.id = receipt->target.generation = UINT32_MAX;
        receipt->operationId = receipt->snapshotId = UINT32_MAX;
        receipt->serialGeneration = receipt->configurationGeneration = UINT32_MAX;
        receipt->startedUs = receipt->deadlineUs = receipt->finishedUs = UINT64_MAX;
        receipt->ok = receipt->readbackKnown = true;
        receipt->execution = MotorControlRS::ActionExecution::ACKNOWLEDGED;
        receipt->writeEvidence = receipt->readEvidence = f.retained.writeEvidence;
        for (unsigned i = 0; i < 3; ++i) receipt->words[i] = receipt->readback[i] = UINT16_MAX;
    }
    f.retained.matchingFields = f.retained.verifiedFields = 0x7ffe;
    send(c, "persistence inspect");
    assert(f.has("\"marker\":{\"kind\":") && f.has("\"restore\":{\"kind\":") && f.has("\"verified_fields\":32766"));
    assert(f.has("\"witness\":{") && f.has("\"baseline\":{") && !f.has("output_full"));
    f.view.witness = nullptr;
    assert(f.factCalls==before17);
    const char* nodes[]={"node inspect","node record","node restore 0 55 dip-observed","node restore 0 55"};
    const Probe::NodeCommandKind nodeKinds[]={Probe::NodeCommandKind::INSPECT,Probe::NodeCommandKind::RECORD,
        Probe::NodeCommandKind::RESTORE,Probe::NodeCommandKind::RESTORE};
    for(unsigned n=0;n<4;++n){send(c,std::string("persistence ")+nodes[n]);assert(f.node.kind==nodeKinds[n] && f.has("\"record\":{"));}
    assert(!f.node.dipObserved && f.has("dip_fact_required") && f.has("persistence-node"));
    send(c,"persistence node restore 0 55 dip-observed");assert(f.node.word==0 && f.node.source==55 && f.node.dipObserved && f.has("\"ok\":true"));
    f.nodeView.record.present=true;f.nodeView.record.source=0xFFFFFFFFu;f.nodeView.record.recordedUs=std::numeric_limits<uint64_t>::max();
    f.nodeView.writeEvidence.length=f.nodeView.readEvidence.length=Ess::ACTION_MAX_REPLY_BYTES;
    send(c,"persistence node inspect");assert(f.has("\"source\":4294967295") && !f.has("output_full"));
    assert(f.writes==writes);
    return 0;
}
