// SPDX-License-Identifier: MIT
// Included inside the standalone application's private namespace.
// Drive group (multi-drive 02): a host selection of up to Probe::GROUP_CAPACITY
// unicast drives. Every member uses the ordinary typed reads, move preparation,
// stop path and bus owner. Its target, generation, facts, reservations and
// results stay its own; the group only orders the work and copies evidence.
// A STAGED group move first writes and reads back every member's five 0x0021
// words with no start (PositionStageApp.h), then sends only the start words, back
// to back, so the measured spread is the start frames. A SEQUENTIAL group move
// runs each member's ordinary move (write or verify, then start) in turn.

bool knownTarget(const App& a, uint8_t address) {
    return (a.knownTargets[address / 8] & (1U << (address % 8))) != 0;
}
// Owner-confirmed ESS23-RS20 bench drives: the reply names this exact node and
// reports model 0x4EEA and firmware 0x0029. Anything else is an unexpected responder.
bool expectedIdentity(const ESS::IdentityObservation& identity, uint8_t address) {
    return identity.rawActiveNode == address && identity.rawModel == 0x4EEA && identity.rawVersion == 0x0029;
}
bool memberCurrent(const App& a, const App::GroupMember& m) {
    return a.group.declared && m.axis.generation && m.axis.target.generation == a.bindingGeneration &&
        knownTarget(a, m.address) && m.identity.operationId && Probe::sameTarget(m.identity.target, m.axis.target) &&
        expectedIdentity(m.identity, m.address) &&
        m.configuration.operationId && Probe::sameTarget(m.configuration.target, m.axis.target) &&
        motionProfileBound(memberFacts(a, m)) && m.profile.view.ok && !m.profile.view.pending;
}
App::GroupOperation* groupOperation(App& a, uint32_t operationId) {
    if (!operationId) return nullptr;
    auto& g = a.group;
    if (g.set.result.operationId == operationId) return &g.set;
    if (g.read.result.operationId == operationId) return &g.read;
    if (g.move.result.operationId == operationId) return &g.move;
    for (auto& stop : g.stops) if (stop.result.operationId == operationId) return &stop;
    return nullptr;
}
void clearGroupOperation(App::GroupOperation& op) {
    op.~GroupOperation();
    new (&op) App::GroupOperation();
}
bool groupPending(const App& a) {
    const auto& g = a.group;
    bool pending = g.set.result.pending || g.read.result.pending || g.move.result.pending;
    for (const auto& stop : g.stops) pending = pending || stop.result.pending;
    return pending;
}
// The same idle host as useaddr and wiring, plus no group operation in progress.
bool groupBusy(const App& a) {
    return groupPending(a) || a.serial.configuring || a.owner.configurationOwned() || a.owner.commissioningOwned() ||
        a.discovery.owned || a.owner.active() || a.owner.pending() || a.owner.recovering() ||
        a.runner.busy() || a.runner.transmitEnabled() || reading(a) || acting(a) ||
        a.monitorState.settings.enabled || a.persistenceCapture || a.persistenceRequest.owner ||
        a.persistenceReadRequest.owner || a.commissioningRequest.owner || a.motionProfile.view.pending ||
        a.motionProfile.request.owner || a.simple.view.pending;
}
Probe::Action readAdmission(Rtu::BusAdmission admitted) {
    return admitted == Rtu::BusAdmission::QUEUE_FULL ? Probe::Action::QUEUE_FULL :
        admitted == Rtu::BusAdmission::RESULTS_FULL ? Probe::Action::RESULTS_FULL : Probe::Action::FAILED;
}
// One typed read of one member through the ordinary owner. The member's cache
// receives its state; the selected axis caches are not touched.
Probe::Action startMemberRead(App& a, App::GroupMember& m, ESS::ReadKind kind, uint32_t& operationId) {
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned() ||
        a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (!a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    if (lichuanReserved(a, m.address)) return Probe::Action::AXIS_CONFLICT;
    if (m.axis.target.generation != a.bindingGeneration) return Probe::Action::UNAVAILABLE;
    App::Record* record = freeRecord(a);
    if (!record) return Probe::Action::RESULTS_FULL;
    const uint64_t sampled = uart.sample();
    const auto serial = communicationTuple(a.serial.active);
    const auto* configuration = m.configuration.operationId && Probe::sameTarget(m.configuration.target, m.axis.target) ?
        &m.configuration : nullptr;
    MotorControlRS::Status prepared;
    switch (kind) {
    case ESS::ReadKind::IDENTITY:
        prepared = ESS::prepareIdentity(record->read, m.axis.target, a.nextOperationId, sampled, sampled + REQUEST_US, serial); break;
    case ESS::ReadKind::CONFIG:
        prepared = ESS::prepareConfig(record->read, m.axis.target, a.nextOperationId, sampled, sampled + REQUEST_US, serial, m.inputWiring); break;
    case ESS::ReadKind::STATE:
        prepared = ESS::prepareState(record->read, m.axis.target, a.nextOperationId, sampled, sampled + REQUEST_US, serial, configuration); break;
    default:
        prepared = MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG, 0, "not a group read");
    }
    if (!prepared) { clearRecord(*record); return Probe::Action::INVALID; }
    record->groupChild = true;
    const auto admitted = admitStep(a, *record, sampled);
    if (admitted != Rtu::BusAdmission::ACCEPTED) { clearRecord(*record); return readAdmission(admitted); }
    record->serialTuple = a.serial.active; record->serialGeneration = a.serial.generation;
    record->operationId = a.nextOperationId++;
    record->bind(m.axis.target, m.axis.generation, m.axis.generation);
    record->deadlineUs = record->read.deadlineUs; record->kind = App::OperationKind::TYPED_READ;
    operationId = record->operationId;
    return Probe::Action::OK;
}
// Set and read children are released once their facts are copied; the group
// line keeps their evidence. Nothing is resent.
void releaseChild(App& a, uint32_t& operationId) {
    auto* record = findRecord(a, operationId);
    if (record && (!record->requestId.owner || a.owner.release(record->requestId))) clearRecord(*record);
    operationId = 0;
}
bool replied(const ESS::ReadContext& read) {
    if (read.status.code == MotorControlRS::Err::EXCEPTION) return true;
    for (const auto& step : read.observations) if (step.receivedLength) return true;
    return false;
}
void finishGroupOperation(App::GroupOperation& op, bool ok, uint64_t now) {
    op.result.ok = ok; op.result.pending = false; op.result.finishedUs = now;
}

// group set: identity, configuration and position profile of each member in
// order. The first absent or unexpected responder rejects the declaration.
void serviceGroupSet(App& a, uint64_t now) {
    auto& op = a.group.set;
    auto& r = op.result;
    if (!r.pending) return;
    while (!r.aborted && op.next < r.count) {
        auto& m = a.group.members[op.next];
        auto& member = r.members[op.next];
        if (op.phase < 2) {
            if (!op.childId) {
                const auto admitted = startMemberRead(a, m, op.phase ? ESS::ReadKind::CONFIG : ESS::ReadKind::IDENTITY, op.childId);
                if (admitted == Probe::Action::QUEUE_FULL || admitted == Probe::Action::RESULTS_FULL) return;
                member.admission = admitted;
                if (admitted != Probe::Action::OK) { member.join = Probe::GroupJoin::ABSENT; r.aborted = true; break; }
                member.operationId = op.childId;
                return;
            }
            const auto* child = findRecord(a, op.childId);
            if (child && child->read.state == ReadState::ACTIVE) return;
            bool ok = child && child->read.state == ReadState::SUCCEEDED;
            if (child) { member.readState = child->read.state; member.status = child->read.status; }
            if (ok && op.phase == 0) {
                ok = ESS::getIdentity(child->read, m.identity).isOk();
                member.rawModel = m.identity.rawModel; member.rawVersion = m.identity.rawVersion;
                member.rawActiveNode = m.identity.rawActiveNode;
                if (ok && !expectedIdentity(m.identity, m.address)) {
                    ok = false; member.join = Probe::GroupJoin::UNEXPECTED;
                    member.status = MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG, 0, "unexpected responder identity");
                }
            } else if (ok) member.configKnown = ok = ESS::getConfig(child->read, m.configuration).isOk();
            if (!ok && member.join == Probe::GroupJoin::NOT_READ)
                member.join = child && replied(child->read) ? Probe::GroupJoin::UNEXPECTED : Probe::GroupJoin::ABSENT;
            releaseChild(a, op.childId);
            if (!ok) { r.aborted = true; break; }
            ++op.phase;
            continue;
        }
        auto& view = m.profile.view;
        if (op.phase == 2) {
            if (a.owner.needsRecovery() || uart.needsRecovery() || m.axis.target.generation != a.bindingGeneration) {
                member.join = Probe::GroupJoin::ABSENT; r.aborted = true; break;
            }
            m.profile.~MotionProfileState(); new (&m.profile) App::MotionProfileState();
            m.profile.configuration = m.configuration.raw;
            m.profile.bindingGeneration = a.bindingGeneration;
            view.address = m.address; view.generation = m.axis.generation;
            view.serialGeneration = a.serial.generation; view.deadlineUs = now + REQUEST_US;
            view.phase = Probe::MotionProfilePhase::READ; view.pending = true; view.error = "none";
            if (!submitMotionProfile(a, m.profile, false, now)) {
                view.pending = false;
                if (a.owner.pending() || a.owner.active()) return; // Queue pressure: nothing was sent.
                member.admission = Probe::Action::FAILED; member.join = Probe::GroupJoin::ABSENT; r.aborted = true; break;
            }
            op.phase = 3;
            return;
        }
        serviceMotionProfile(a, m.profile, now, m.configuration);
        if (view.pending) return;
        member.profileKnown = view.ok;
        if (!view.ok) {
            member.join = view.rxLength ? Probe::GroupJoin::UNEXPECTED : Probe::GroupJoin::ABSENT;
            member.status = MotorControlRS::Status(MotorControlRS::Err::FRAME_ERROR, 0, "position profile read failed");
            r.aborted = true; break;
        }
        member.join = Probe::GroupJoin::JOINED;
        ++op.next; op.phase = 0;
    }
    if (r.aborted) {
        r.failedAddress = r.members[op.next < r.count ? op.next : 0].address;
        a.group.declared = false; a.group.count = 0; // Rejected before any write; no group remains.
        finishGroupOperation(op, false, now);
        return;
    }
    a.group.declared = true;
    finishGroupOperation(op, true, now);
}

// group read state: one checked state read per member, in order. A failed member
// read does not stop the others; each keeps its own evidence.
void serviceGroupRead(App& a, uint64_t now) {
    auto& op = a.group.read;
    auto& r = op.result;
    if (!r.pending) return;
    while (op.next < r.count) {
        auto& member = r.members[op.next];
        auto* m = groupMember(a, member.address);
        if (!m) { member.status = MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG, 0, "member removed"); ++op.next; continue; }
        if (!op.childId && !member.operationId) {
            const auto admitted = startMemberRead(a, *m, ESS::ReadKind::STATE, op.childId);
            if (admitted == Probe::Action::QUEUE_FULL || admitted == Probe::Action::RESULTS_FULL) return;
            member.admission = admitted;
            if (admitted != Probe::Action::OK) { ++op.next; continue; }
            member.operationId = op.childId;
            return;
        }
        const auto* child = findRecord(a, op.childId);
        if (child && child->read.state == ReadState::ACTIVE) return;
        if (child) { member.readState = child->read.state; member.status = child->read.status; }
        const auto& motion = m->state.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
        const auto& io = m->state.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
        const auto& feedback = m->state.blocks[static_cast<uint8_t>(ESS::StateBlock::FEEDBACK)];
        member.stateKnown = member.readState == ReadState::SUCCEEDED && Probe::current(motion, m->axis.target) &&
            Probe::current(io, m->axis.target) && Probe::current(feedback, m->axis.target);
        if (member.stateKnown) {
            member.rawAlarm = motion.value.rawAlarm; member.rawMotion = motion.value.rawMotion;
            member.rawInputs = io.value.rawInputs;
            member.positionKnown = feedback.value.pairKnown; member.rawPosition = feedback.value.rawPosition;
        }
        releaseChild(a, op.childId);
        ++op.next;
    }
    bool ok = true;
    for (uint8_t i = 0; i < r.count; ++i) ok = ok && r.members[i].stateKnown;
    finishGroupOperation(op, ok, now);
}

Probe::GroupStart classifyStart(const ESS::MoveContext& c) {
    using MotorControlRS::ActionExecution;
    if (!c.triggerEvidence.txAccepted && !c.triggerEvidence.executionUnknown) return Probe::GroupStart::NOT_SENT;
    return c.execution == ActionExecution::ACKNOWLEDGED ? Probe::GroupStart::STARTED :
        c.execution == ActionExecution::REJECTED ? Probe::GroupStart::REJECTED : Probe::GroupStart::UNKNOWN;
}
// First frame of a prepared member move, at its turn. The member's own record
// already reserves its address; the remaining write checks are checkAxisWrite's.
Probe::Action admitMemberMove(App& a, App::Record& record, uint64_t now) {
    ESS::PreparedMove work;
    if (!ESS::nextMove(record.move, now, work)) return Probe::Action::FAILED;
    if (work.kind != ESS::ActionWork::TRANSACTION) return Probe::Action::QUEUE_FULL; // Not yet eligible.
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned() ||
        a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (!knownTarget(a, work.target.address) || work.target.generation != a.bindingGeneration ||
        record.serialGeneration != a.serial.generation) return Probe::Action::UNAVAILABLE;
    return admitMoveStep(a, record, work, now);
}
void endWaitingMember(App& a, App::Record& record, uint64_t now) {
    record.groupWaiting = false;
    if (terminal(a, record)) return;
    record.cancelContinuation = true;
    advanceOperation(record, actionEvent(record, ReadEventKind::CANCEL), now); // No frame was sent.
    updateActionReservation(a, record);
}
// After a failure no later start is sent: waiting members end locally, and a
// member still staging, or with an unsent start, is cancelled before its start.
// A start frame already on the wire settles with its own evidence.
void endGroupStarts(App& a, App::GroupOperation& op, uint64_t now) {
    auto& r = op.result;
    op.startsEnded = true;
    for (uint8_t i = 0; i < r.count; ++i) {
        if (auto* m = groupMember(a, r.members[i].address)) if (m->stage.view.pending) {
            m->stage.view.cancelled = true; // An unsent stage write never goes out; one on the wire settles.
            if (m->stage.request.owner && !a.owner.txAccepted(m->stage.request)) a.owner.cancelUnsent(m->stage.request, now);
        }
        auto* record = findRecord(a, r.members[i].operationId);
        if (!record) continue;
        if (record->groupWaiting) { endWaitingMember(a, *record, now); continue; }
        if (terminal(a, *record) || record->move.step > record->move.triggerStep) continue;
        const bool startLeft = record->move.step == record->move.triggerStep && record->requestId.owner &&
            a.owner.txAccepted(record->requestId);
        if (startLeft) continue;
        record->cancelContinuation = true;
        if (record->requestId.owner) a.owner.cancelUnsent(record->requestId, now);
    }
}
bool groupStartsResolved(const App& a, const App::GroupOperation& op) {
    for (uint8_t i = 0; i < op.result.count; ++i) {
        const auto* record = findRecord(a, op.result.members[i].operationId);
        if (record && !terminal(a, *record) && record->move.step <= record->move.triggerStep) return false;
    }
    return true;
}
// Once every start resolved: with a stop policy, each member whose start left
// the host gets its own urgent stop, unless a newer explicit stop already owns
// it. Nothing is resent or replayed.
void applyGroupFailurePolicy(App& a, App::GroupOperation& op) {
    using namespace MotorControlRS;
    auto& r = op.result;
    op.policyApplied = true;
    if (r.move.onFailure == Probe::GroupFailurePolicy::LEAVE) return;
    ActionRequest stop; stop.kind = ActionKind::STOP;
    stop.stop.behavior = r.move.onFailure == Probe::GroupFailurePolicy::STOP_FAST ?
        StopBehavior::DIRECT : StopBehavior::CONFIGURED_DECELERATION;
    for (uint8_t i = 0; i < r.count; ++i) {
        auto& member = r.members[i];
        const auto* record = findRecord(a, member.operationId);
        if (!record || record->interruptedByStop || (op.explicitStops & (1U << i))) continue;
        const auto start = classifyStart(record->move);
        if (start != Probe::GroupStart::STARTED && start != Probe::GroupStart::UNKNOWN) continue;
        uint32_t id = 0;
        member.stopAdmission = startActionIn(a, 0, member.address, stop, id, true, 0, nullptr, op.fallbackStopId + i);
        if (member.stopAdmission == Probe::Action::OK) member.stopOperationId = id;
    }
}
bool memberWitnessValid(const App& a, const App::GroupMember& m, const uint16_t* words) {
    return m.storedKnown && m.storedGeneration == m.axis.generation && m.storedBinding == a.bindingGeneration &&
        m.axis.target.generation == a.bindingGeneration && m.storedSerial == a.serial.generation &&
        std::memcmp(m.storedWords, words, sizeof(m.storedWords)) == 0;
}
// Every setup and trigger depends on the oldest required observation of every
// member. Keep observation polls after a start on the ordinary move timeout.
uint64_t memberWriteDeadline(const MotionFacts& facts, bool feedback, ESS::MovePrerequisites& p) {
    const auto& motion = facts.block(ESS::StateBlock::MOTION);
    p.rawAlarm = motion.value.rawAlarm; p.rawMotion = motion.value.rawMotion;
    p.observedUs = std::min(motion.observedEarliestUs, facts.profile.view.closureEarliestUs);
    if (feedback) p.observedUs = std::min(p.observedUs, facts.block(ESS::StateBlock::FEEDBACK).observedEarliestUs);
    if (facts.startSpeedRelationRequired) p.observedUs = std::min(p.observedUs, facts.startSpeedRelation.qualifiedUs);
    capMoveIoAge(facts, p);
    p.wordOrderKnown = facts.configuration.wordOrderKnown;
    p.wordOrder = facts.configuration.wordOrder;
    p.subdivision = facts.configuration.raw.subdivision;
    return std::min(p.inputEvidenceDeadlineUs, MotorControlRS::evidenceAgeDeadline(p.observedUs, p.maximumAgeUs));
}
const char* memberNotCurrentReason(const App&, const App::GroupMember&);
// Recheck the live binding and witnesses without preparing a new move. A
// member's own setup or start consumes its stopped state, never its age limit.
const char* memberDispatchProblem(const App& a, const App::GroupMember& m, const ESS::MoveContext& move,
                                  uint64_t now, bool feedback, bool consumed) {
    if (!memberCurrent(a, m)) return memberNotCurrentReason(a, m);
    if (!Probe::sameTarget(m.axis.target, move.target) ||
        m.axis.generation != move.prerequisites.configurationGeneration) return "member_binding";
    const auto facts = memberFacts(a, m);
    if (const char* problem = positionProfileProblem(facts, now)) return problem;
    uint16_t minimum = 0;
    if (const char* problem = positionSpeedProblem(facts, now, move.request.speedRpm, minimum)) return problem;
    if (minimum != move.prerequisites.startSpeed) return "start_speed_relation";
    const auto current = [&](ESS::StateBlock kind) {
        const auto& block = facts.block(kind);
        return (consumed || Probe::current(block, m.axis.target)) &&
            MotorControlRS::evidenceAgeValid(block.observedEarliestUs, now, facts.maximumAgeUs);
    };
    if (!current(ESS::StateBlock::MOTION) || (feedback && !current(ESS::StateBlock::FEEDBACK))) return "state_stale";
    if (!current(ESS::StateBlock::IO)) return "input_state_stale";
    if (!moveInputPolicy(facts, now)) return "input_policy";
    if (move.reference.nativeKnown && (!MotorControlRS::evidenceAgeValid(move.reference.observedUs, now, move.reference.maximumAgeUs) ||
        (!consumed && !m.coordinate.reference.nativeKnown))) return "member_reference_stale";
    return nullptr;
}
// A queued setup/start on one address must not outrun revocation on another.
// Settle an accepted frame before classifying it or applying the stop policy.
void cancelInvalidGroupStarts(App& a, uint64_t now) {
    auto& op = a.group.move;
    auto& r = op.result;
    if (!r.pending || r.aborted || op.startsDone) return;
    const bool staged = r.move.start == Probe::GroupStartMode::STAGED;
    // The core checks the final trigger's closure time. A late service
    // turn cannot expire an already acknowledged last start.
    const auto& last = a.records[GROUP_MOVE_FIRST + r.count - 1].move;
    const bool allStarted = last.step > last.triggerStep && last.execution == MotorControlRS::ActionExecution::ACKNOWLEDGED;
    for (uint8_t i = 0; i < r.count; ++i) {
        const auto& member = r.members[i];
        const auto& record = a.records[GROUP_MOVE_FIRST + i];
        const auto& m = a.group.members[i];
        const char* reason = nullptr;
        if (record.interruptedByStop || record.cancelContinuation || record.move.stopInputObserved || record.move.limitInputObserved ||
            (record.move.step > record.move.triggerStep && record.move.state == MotorControlRS::ActionState::FAILED) ||
            (record.groupWaiting && terminal(a, record))) reason = "interrupted";
        else if (r.declaration != a.group.declaration || op.serialGeneration != a.serial.generation ||
                 record.operationId != member.operationId || m.address != member.address) reason = "member_binding";
        else if (!allStarted) {
            reason = memberDispatchProblem(a, m, record.move, now, !record.move.request.position.relative,
                                           record.effectsInvalidated);
            if (!reason && staged && (op.phase || i < op.next) && !memberWitnessValid(a, m, record.move.words))
                reason = "staged_words";
        }
        if (!reason) continue;
        r.aborted = true; r.failedAddress = member.address; r.failedCheck = reason;
        endGroupStarts(a, op, now);
        return;
    }
}
// Members' observation polls, oldest eligible first, so a shallow shared queue only
// delays a poll by a few transactions. Queue pressure ends this service turn.
void admitMemberPolls(App& a, uint64_t now) {
    for (std::size_t round = 0; round < GROUP_MOVE_RECORDS; ++round) {
        App::Record* oldest = nullptr;
        for (std::size_t i = GROUP_MOVE_FIRST; i < RECORD_COUNT; ++i) {
            auto& r = a.records[i];
            if (!r.operationId || r.kind != App::OperationKind::MOVE || !r.groupChild || r.requestId.owner ||
                r.cancelContinuation || terminal(a, r) || r.move.step <= r.move.triggerStep || r.move.eligibleUs > now) continue;
            if (!oldest || r.move.eligibleUs < oldest->move.eligibleUs) oldest = &r;
        }
        if (!oldest || a.owner.needsRecovery() || uart.needsRecovery()) return;
        ESS::PreparedMove work;
        if (!ESS::nextMove(oldest->move, now, work) || work.kind != ESS::ActionWork::TRANSACTION ||
            admitMoveStep(a, *oldest, work, now) != Probe::Action::OK) return;
    }
}
// Staged phase 1: one member's stage at a time. Any failure ends the group with
// no start sent to any member. Each success becomes that member's witness.
void stageGroupMembers(App& a, App::GroupOperation& op, uint64_t now) {
    auto& r = op.result;
    while (op.next < r.count) {
        auto& member = r.members[op.next];
        const auto* record = findRecord(a, member.operationId);
        auto* m = groupMember(a, member.address);
        if (!record || !m) { r.aborted = true; r.failedAddress = member.address; return; }
        if (member.stageState == MotorControlRS::ActionState::EMPTY) {
            ESS::PreparedMove work;
            const auto checked = ESS::nextMove(record->move, now, work);
            if (!checked || work.kind != ESS::ActionWork::TRANSACTION || work.deadlineUs <= now) {
                member.stageState = MotorControlRS::ActionState::FAILED;
                member.stageStatus = checked ? MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG, 0, "stage readiness expired") : checked;
                r.aborted = true; r.failedAddress = member.address; return;
            }
            const auto admitted = beginPositionStage(a, m->stage, m->axis.target, m->axis.generation,
                record->move.words, record->operationId, now, record->move.prerequisites.wordOrder,
                std::min(work.deadlineUs, now > UINT64_MAX - 2 * REQUEST_US ? UINT64_MAX : now + 2 * REQUEST_US));
            if (admitted == Probe::Action::QUEUE_FULL || admitted == Probe::Action::RESULTS_FULL) return;
            member.stageState = admitted == Probe::Action::OK ? MotorControlRS::ActionState::ACTIVE : MotorControlRS::ActionState::FAILED;
            if (admitted != Probe::Action::OK) {
                member.stageStatus = MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG, static_cast<int32_t>(admitted), "stage not admitted");
                r.aborted = true; r.failedAddress = member.address;
            }
            return;
        }
        const auto& stage = m->stage.view;
        if (stage.pending) return;
        if (!stage.staged) { r.aborted = true; r.failedAddress = member.address; return; }
        m->storedKnown = true;
        std::memcpy(m->storedWords, stage.words, sizeof(m->storedWords));
        m->storedGeneration = stage.configurationGeneration;
        m->storedBinding = stage.target.generation; m->storedSerial = stage.serialGeneration;
        ++op.next;
    }
    // All staged. The starts rely on every witness, so check them all first.
    for (uint8_t i = 0; i < r.count; ++i) {
        const auto* record = findRecord(a, r.members[i].operationId);
        const auto* m = groupMember(a, r.members[i].address);
        if (!record || !m || !memberWitnessValid(a, *m, record->move.words)) {
            r.aborted = true; r.failedAddress = r.members[i].address; return;
        }
    }
    op.phase = 1; op.next = 0;
}
// Starts in member order, each after the previous member's start reply was
// checked. A staged start also needs that member's witness at its turn.
void startGroupMembers(App& a, App::GroupOperation& op, uint64_t now) {
    auto& r = op.result;
    const bool staged = r.move.start == Probe::GroupStartMode::STAGED;
    while (!r.aborted && op.next < r.count) {
        auto& member = r.members[op.next];
        auto* record = findRecord(a, member.operationId);
        if (!record || record->kind != App::OperationKind::MOVE) { r.aborted = true; r.failedAddress = member.address; return; }
        if (record->groupWaiting) {
            if (record->cancelContinuation || terminal(a, *record)) {
                endWaitingMember(a, *record, now);
                r.aborted = true; r.failedAddress = member.address; return;
            }
            // Begin each member on a quiet bus; staged starts hold every poll.
            if (a.owner.active() || a.owner.pending()) return;
            const auto* m = groupMember(a, member.address);
            if (staged && (!m || !memberWitnessValid(a, *m, record->move.words))) {
                member.admission = Probe::Action::UNAVAILABLE;
                endWaitingMember(a, *record, now);
                r.aborted = true; r.failedAddress = member.address; return;
            }
            const auto admitted = admitMemberMove(a, *record, now);
            if (admitted == Probe::Action::OK) record->groupWaiting = false;
            else if (admitted != Probe::Action::QUEUE_FULL && admitted != Probe::Action::RESULTS_FULL) {
                member.admission = admitted;
                endWaitingMember(a, *record, now);
                r.aborted = true; r.failedAddress = member.address;
            }
            return;
        }
        if (!terminal(a, *record)) {
            // The start reply was checked once the move observes its motion.
            if (record->move.step > record->move.triggerStep) { member.start = Probe::GroupStart::STARTED; ++op.next; continue; }
            return;
        }
        member.start = classifyStart(record->move);
        if (member.start == Probe::GroupStart::STARTED && record->move.state == MotorControlRS::ActionState::SUCCEEDED) {
            ++op.next; continue;
        }
        r.aborted = true; r.failedAddress = member.address; return;
    }
    if (!r.aborted) op.startsDone = true;
}
void harvestGroupMove(App& a, App::GroupOperation& op, uint64_t now) {
    auto& r = op.result;
    bool ok = !r.aborted;
    for (uint8_t i = 0; i < r.count; ++i) {
        auto& member = r.members[i];
        if (const auto* record = findRecord(a, member.operationId)) {
            const auto& c = record->move;
            member.state = c.state; member.outcome = c.outcome; member.execution = c.execution;
            member.setupExecution = c.setupExecution; member.completion = c.completion; member.status = c.status;
            member.uncertain = c.uncertain || record->motionUnresolved;
            member.interruptedByStop = record->interruptedByStop;
            member.start = classifyStart(c); member.effectiveNative = c.prepared.effectiveNative;
            member.startTxComplete = record->triggerTxComplete; member.startTxEndUs = record->triggerTxEndUs;
            member.startTxUncertaintyUs = record->triggerTxUncertaintyUs;
            member.runningObserved = c.runningObserved;
            if (c.runningObserved) {
                member.runningEarliestUs = c.activityEvidence.earliestUs; member.runningLatestUs = c.activityEvidence.latestUs;
            }
        }
        const auto* m = groupMember(a, member.address);
        if (m && member.stageState != MotorControlRS::ActionState::EMPTY && m->stage.view.operationId == member.operationId) {
            const auto& stage = m->stage.view;
            member.stageState = stage.staged ? MotorControlRS::ActionState::SUCCEEDED : MotorControlRS::ActionState::FAILED;
            member.stageExecution = stage.execution;
            member.stageReadback = !stage.readbackKnown ? Probe::GroupStageReadback::NOT_READ :
                std::memcmp(stage.readback, stage.words, sizeof(stage.words)) ? Probe::GroupStageReadback::MISMATCH :
                Probe::GroupStageReadback::MATCH;
            member.stageTxComplete = stage.txComplete; member.stageTxEndUs = stage.txEndUs;
            member.stageReadLatestUs = stage.readLatestUs;
            if (member.stageStatus.isOk()) member.stageStatus = stage.status;
            // An unacknowledged stage write may have changed the drive's words.
            member.uncertain = member.uncertain || stage.execution == MotorControlRS::ActionExecution::UNKNOWN;
        }
        if (const auto* stop = findRecord(a, member.stopOperationId)) {
            member.stopState = stop->action.state; member.stopExecution = stop->action.execution;
            member.stopCompletion = stop->action.completion;
        }
        ok = ok && member.state == MotorControlRS::ActionState::SUCCEEDED &&
            member.completion == MotorControlRS::ActionCompletion::OBSERVED && !member.uncertain;
    }
    finishGroupOperation(op, ok, now);
}
void serviceGroupMove(App& a, uint64_t now) {
    auto& op = a.group.move;
    auto& r = op.result;
    if (!r.pending) return;
    const bool staged = r.move.start == Probe::GroupStartMode::STAGED;
    for (uint8_t i = 0; i < r.count; ++i)
        if (auto* m = groupMember(a, r.members[i].address)) servicePositionStage(a, m->stage, now);
    if (!a.owner.active() && !a.owner.pending()) cancelInvalidGroupStarts(a, now);
    if (!r.aborted && !op.startsDone) {
        if (staged && op.phase == 0) stageGroupMembers(a, op, now);
        if (!r.aborted && (!staged || op.phase == 1)) startGroupMembers(a, op, now);
    }
    if (r.aborted && !op.startsEnded) {
        r.failedCheck = staged && !op.phase ? "stage_failed" : "start_failed";
        endGroupStarts(a, op, now);
    }
    if (r.aborted && !op.policyApplied && groupStartsResolved(a, op)) applyGroupFailurePolicy(a, op);
    // Staged starts hold every member's poll until the last start resolved.
    if (!staged || op.startsDone || op.policyApplied) admitMemberPolls(a, now);
    for (uint8_t i = 0; i < r.count; ++i) {
        const auto* record = findRecord(a, r.members[i].operationId);
        const auto* stop = findRecord(a, r.members[i].stopOperationId);
        const auto* m = groupMember(a, r.members[i].address);
        if ((record && resultPending(a, *record)) || (stop && resultPending(a, *stop)) || (m && m->stage.view.pending)) return;
        // Explicit stops keep their own results. Keep this move's reserved
        // recovery alive until every transferred stop obligation settles.
        if (op.explicitStops & (1U << i))
            for (std::size_t j = REQUEST_CAPACITY + 1; j < GROUP_MOVE_FIRST; ++j) {
                const auto& explicitStop = a.records[j];
                if (explicitStop.operationId && explicitStop.address == r.members[i].address &&
                    resultPending(a, explicitStop)) return;
            }
    }
    harvestGroupMove(a, op, now);
}
void serviceGroupStop(App& a, App::GroupOperation& op, uint64_t now) {
    using namespace MotorControlRS;
    auto& r = op.result;
    if (!r.pending) return;
    for (uint8_t i = 0; i < r.count; ++i) {
        const auto* record = findRecord(a, r.members[i].operationId);
        if (record && resultPending(a, *record)) return;
    }
    bool ok = true;
    for (uint8_t i = 0; i < r.count; ++i) {
        auto& member = r.members[i];
        const auto* record = findRecord(a, member.operationId);
        if (record) {
            const auto& c = record->action;
            member.state = c.state; member.outcome = c.outcome; member.execution = c.execution;
            member.completion = c.completion; member.status = c.status;
            member.uncertain = c.execution == ActionExecution::UNKNOWN ||
                (c.execution == ActionExecution::ACKNOWLEDGED && c.completion != ActionCompletion::OBSERVED);
            member.stateKnown = c.observationKnown; member.rawAlarm = c.rawAlarm; member.rawMotion = c.rawMotion;
        }
        ok = ok && record && member.state == ActionState::SUCCEEDED && member.completion == ActionCompletion::OBSERVED;
    }
    finishGroupOperation(op, ok, now);
}
void serviceGroup(App& a, uint64_t now) {
    serviceGroupSet(a, now);
    serviceGroupRead(a, now);
    serviceGroupMove(a, now);
    for (auto& stop : a.group.stops) serviceGroupStop(a, stop, now);
}

void beginGroupOperation(App& a, App::GroupOperation& op, Probe::GroupOperationKind kind, uint32_t commandId, uint64_t now) {
    clearGroupOperation(op);
    auto& r = op.result;
    r.kind = kind; r.operationId = a.nextOperationId++; r.commandId = commandId; r.pending = true;
    r.declaration = a.group.declaration; r.bindingGeneration = a.bindingGeneration; r.startedUs = now;
    op.serialTuple = a.serial.active; op.serialGeneration = a.serial.generation;
    a.latestOperationId = r.operationId;
}
Probe::Action groupAdmissionReady(const App& a) {
    if (a.owner.commissioningOwned() || a.discovery.owned) return Probe::Action::BUSY;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || !a.serial.activeKnown || a.serial.configuring || a.owner.configurationOwned() ||
        a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (!a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    return Probe::Action::OK;
}
Probe::Action startGroupSet(App& a, uint32_t commandId, const Probe::GroupCommand& command, Probe::GroupReply& reply) {
    using MotorControlRS::InputWiring;
    if (!command.count || command.count > Probe::GROUP_CAPACITY) return Probe::Action::INVALID;
    if (a.group.declaration == UINT32_MAX) return Probe::Action::IDS_EXHAUSTED;
    for (std::size_t i = 0; i < command.count; ++i) {
        if (!ESS::isValidAddress(command.addresses[i])) { reply.address = command.addresses[i]; return Probe::Action::INVALID; }
        for (std::size_t j = 0; j < i; ++j)
            if (command.addresses[j] == command.addresses[i]) { reply.address = command.addresses[i]; return Probe::Action::INVALID; }
    }
    const auto ready = groupAdmissionReady(a);
    if (ready != Probe::Action::OK) return ready;
    for (std::size_t i = 0; i < command.count; ++i)
        if (lichuanReserved(a, command.addresses[i])) { reply.address = command.addresses[i]; return Probe::Action::AXIS_CONFLICT; }
    if (groupBusy(a)) return Probe::Action::BUSY;
    auto& op = a.group.set;
    if (op.result.operationId && !op.delivered) return Probe::Action::RESULTS_FULL;
    if (!freeRecord(a)) return Probe::Action::RESULTS_FULL;
    // Addresses that stay members keep their session declarations and sources
    // (App storage). New members start from the board table, or UNKNOWN.
    auto& inputs = a.group.keptInputs;
    auto& outputs = a.group.keptOutputs;
    auto& inputSources = a.group.keptInputSources;
    auto& outputSources = a.group.keptOutputSources;
    for (std::size_t i = 0; i < command.count; ++i) {
        const auto* old = groupMember(a, command.addresses[i]);
        if (!old) {
            a.initialWiring(command.addresses[i], InputWiring::UNKNOWN, inputs[i], outputs[i], inputSources[i], outputSources[i]);
            continue;
        }
        std::memcpy(inputs[i], old->inputWiring, sizeof(inputs[i])); std::memcpy(outputs[i], old->outputWiring, sizeof(outputs[i]));
        std::memcpy(inputSources[i], old->inputSources, sizeof(inputSources[i]));
        std::memcpy(outputSources[i], old->outputSources, sizeof(outputSources[i]));
    }
    for (auto& member : a.group.members) { member.~GroupMember(); new (&member) App::GroupMember(); }
    a.group.count = static_cast<uint8_t>(command.count); a.group.declared = false; ++a.group.declaration;
    for (std::size_t i = 0; i < command.count; ++i) {
        auto& m = a.group.members[i];
        m.address = command.addresses[i];
        m.axis.target.id = m.axis.target.address = m.address; m.axis.target.generation = a.bindingGeneration;
        m.axis.supportedRelativeBases = 1; // Reviewed ESS actual-position relative basis.
        m.axis.units.settings = a.axis.units.settings; // No command scale is inferred for another drive.
        m.startSpeedRelationRequired = (a.startSpeedRelationRevoked[m.address / 8] & (1U << (m.address % 8))) != 0;
        std::memcpy(m.inputWiring, inputs[i], sizeof(m.inputWiring));
        std::memcpy(m.outputWiring, outputs[i], sizeof(m.outputWiring));
        std::memcpy(m.inputSources, inputSources[i], sizeof(m.inputSources));
        std::memcpy(m.outputSources, outputSources[i], sizeof(m.outputSources));
    }
    beginGroupOperation(a, op, Probe::GroupOperationKind::SET, commandId, uart.sample());
    op.result.count = static_cast<uint8_t>(command.count);
    for (std::size_t i = 0; i < command.count; ++i) op.result.members[i].address = command.addresses[i];
    reply.operationId = op.result.operationId;
    return Probe::Action::OK;
}
Probe::Action startGroupRead(App& a, uint32_t commandId, Probe::GroupReply& reply) {
    if (!a.group.declared || !a.group.count) return Probe::Action::UNAVAILABLE;
    const auto ready = groupAdmissionReady(a);
    if (ready != Probe::Action::OK) return ready;
    auto& op = a.group.read;
    if (groupSequencing(a) || a.group.set.result.pending) return Probe::Action::BUSY;
    if (op.result.operationId && !op.delivered) return Probe::Action::RESULTS_FULL;
    for (uint8_t i = 0; i < a.group.count; ++i) {
        const auto& member = a.group.members[i];
        if (lichuanReserved(a, member.address)) { reply.address = member.address; return Probe::Action::AXIS_CONFLICT; }
        if (!memberCurrent(a, member)) { reply.address = member.address; return Probe::Action::UNAVAILABLE; }
    }
    if (!freeRecord(a)) return Probe::Action::RESULTS_FULL;
    beginGroupOperation(a, op, Probe::GroupOperationKind::READ_STATE, commandId, uart.sample());
    op.result.count = a.group.count;
    for (uint8_t i = 0; i < a.group.count; ++i) op.result.members[i].address = a.group.members[i].address;
    reply.operationId = op.result.operationId;
    return Probe::Action::OK;
}
// Every member is checked and prepared with the shared move rules before any
// frame is sent. The first member's first frame follows on the next service.
const MotorControlRS::MoveRequest* groupIntent(const Probe::GroupMoveRequest& common,
        const Probe::GroupMemberMoves* individual, uint8_t address) {
    if (!individual) return &common.move;
    for (std::size_t i = 0; i < individual->count; ++i)
        if (individual->members[i].address == address) return &individual->members[i].move;
    return nullptr;
}
bool validGroupIntent(const MotorControlRS::MoveRequest& move) {
    using namespace MotorControlRS;
    const auto& p = move.position;
    return p.value.denominator && p.unit <= PositionUnit::MILLIMETRES && p.frame <= CoordinateFrame::LOAD &&
        p.basis <= RelativeBasis::QUEUED && p.path <= AnglePath::SHORTEST && p.tie <= HalfTurnTie::NEGATIVE &&
        p.rounding <= Rounding::CEIL && std::isfinite(p.maximumQuantizationError) && p.maximumQuantizationError >= 0 &&
        std::isfinite(p.radians) && std::isfinite(p.maximumApproximationError) && p.maximumApproximationError >= 0 &&
        move.speedRpm && move.ramp == MoveRamp::VERIFIED_CONFIGURED && move.setup <= MoveSetup::USE_STORED;
}
// Wired bench 19: a group refusal names the member check that decided it,
// unless an input or limit rule already named it.
const char* memberNotCurrentReason(const App& a, const App::GroupMember& m) {
    if (!a.group.declared || !m.axis.generation || m.axis.target.generation != a.bindingGeneration ||
        !knownTarget(a, m.address)) return "member_binding";
    if (!m.identity.operationId || !Probe::sameTarget(m.identity.target, m.axis.target) ||
        !expectedIdentity(m.identity, m.address)) return "member_identity";
    if (!m.configuration.operationId || !Probe::sameTarget(m.configuration.target, m.axis.target)) return "member_configuration";
    return "member_profile";
}
void noteGroupRefusal(App& a, const char* reason) {
    if (a.settingsRefusal.reason || !reason) return;
    a.settingsRefusal.reason = reason; a.settingsRefusal.purpose = "motion";
    a.settingsRefusal.readFirst = "group read state"; a.settingsRefusal.terminal = -1;
}
Probe::Action startGroupMove(App& a, uint32_t commandId, const Probe::GroupMoveRequest& supplied,
                             Probe::GroupReply& reply, const Probe::GroupMemberMoves* individual = nullptr) {
    using namespace MotorControlRS;
    a.settingsRefusal = Probe::SettingsRefusal();
    const auto policy = individual ? individual->onFailure : supplied.onFailure;
    const auto start = individual ? individual->start : supplied.start;
    const bool staged = start == Probe::GroupStartMode::STAGED;
    if (policy == Probe::GroupFailurePolicy::NONE || policy > Probe::GroupFailurePolicy::LEAVE ||
        start > Probe::GroupStartMode::SEQUENTIAL)
        return Probe::Action::INVALID;
    if (!a.group.declared || !a.group.count) return Probe::Action::UNAVAILABLE;
    if (individual) {
        if (individual->count != a.group.count || individual->count > Probe::GROUP_CAPACITY ||
            individual->declaration != a.group.declaration || individual->bindingGeneration != a.bindingGeneration)
            return Probe::Action::INVALID;
        for (std::size_t i = 0; i < individual->count; ++i) {
            const auto& intent = individual->members[i];
            const auto* member = groupMember(a, intent.address);
            if (!member) return Probe::Action::INVALID;
            if (intent.move.position.configurationGeneration != member->axis.generation) {
                reply.address = a.settingsRefusal.address = intent.address;
                noteGroupRefusal(a, "member_binding");
                return Probe::Action::UNAVAILABLE;
            }
            for (std::size_t j = 0; j < i; ++j)
                if (individual->members[j].address == intent.address) return Probe::Action::INVALID;
        }
    }
    for (uint8_t i = 0; i < a.group.count; ++i) {
        const auto* move = groupIntent(supplied, individual, a.group.members[i].address);
        if (!move || !validGroupIntent(*move)) return Probe::Action::INVALID;
        if (move->position.wrapped || move->setup == MoveSetup::USE_STORED) return Probe::Action::UNSUPPORTED;
        if ((!individual && !move->position.relative) || move->position.basis != RelativeBasis::ACTUAL ||
            !move->speedRpm || move->ramp != MoveRamp::VERIFIED_CONFIGURED || move->setup > MoveSetup::USE_STORED ||
            (staged && move->setup == MoveSetup::VERIFY_AND_UPDATE)) return Probe::Action::INVALID;
    }
    const auto ready = groupAdmissionReady(a);
    if (ready != Probe::Action::OK) return ready;
    if (groupBusy(a)) return Probe::Action::BUSY;
    auto& op = a.group.move;
    if (op.result.operationId) return Probe::Action::RESULTS_FULL; // Release the earlier group move first.
    const uint8_t count = a.group.count;
    const bool stopOnFailure = policy != Probe::GroupFailurePolicy::LEAVE;
    if (stopOnFailure) {
        std::size_t available = 0;
        for (std::size_t i = GROUP_STOP_FIRST; i < GROUP_MOVE_FIRST; ++i) {
            const auto& record = a.records[i];
            if (!record.operationId || (!resultPending(a, record) && record.delivered)) ++available;
        }
        if (available < count) return Probe::Action::RESULTS_FULL;
    }
    // Reserve every fallback stop and one shared recovery before other commands
    // can exhaust the global IDs. Unused reserved IDs are never reused.
    const uint32_t followingIds = count + (stopOnFailure ? count + 1u : 0u);
    if (a.nextOperationId > UINT32_MAX - followingIds) return Probe::Action::IDS_EXHAUSTED;
    const uint64_t now = uart.sample();
    for (uint8_t i = 0; i < count; ++i) {
        const auto& m = a.group.members[i];
        reply.address = m.address;
        if (!memberCurrent(a, m)) {
            noteGroupRefusal(a, memberNotCurrentReason(a, m)); a.settingsRefusal.address = m.address;
            return Probe::Action::UNAVAILABLE;
        }
        if (axisReserved(a, m.address)) return Probe::Action::AXIS_CONFLICT;
        if (enableSettling(a, m.address, now)) return Probe::Action::BUSY; // HW-15: the drive ignores an early start.
    }
    reply.address = 0;
    // Each member's move has its own record in the group pool.
    for (uint8_t i = 0; i < count; ++i) if (a.records[GROUP_MOVE_FIRST + i].operationId) return Probe::Action::RESULTS_FULL;
    const uint64_t deadline = now + static_cast<uint64_t>(a.options.moveTimeoutMs) * 1000;
    ActionOptions options;
    options.maxPolls = ESS::ACTION_MAX_POLLS;
    options.pollIntervalUs = ACTION_POLL_US;
    options.runningPollIntervalUs = RUNNING_POLL_US;
    // Collect the prerequisites in the free records before preparing any
    // context. A later member can shorten the first member's write budget.
    uint64_t writeDeadline = UINT64_MAX;
    for (uint8_t i = 0; i < count; ++i) {
        const auto& m = a.group.members[i];
        const auto& request = *groupIntent(supplied, individual, m.address);
        const auto reference = memberReference(a, m, now);
        const MotionFacts facts = memberFacts(a, m, &reference);
        auto& p = a.records[GROUP_MOVE_FIRST + i].move.prerequisites;
        const char* reason = m.coordinate.reference.nativeKnown && !reference.nativeKnown ?
            "member_reference_stale" : moveReadinessReason(facts, request, now, &p);
        if (reason) {
            for (uint8_t j = 0; j <= i; ++j) clearRecord(a.records[GROUP_MOVE_FIRST + j]);
            reply.address = m.address;
            noteStopInputRefusal(a, stopInputs(facts, now));
            if (!a.settingsRefusal.reason) noteLimitInputRefusal(a, limitInputs(facts, now));
            if (!a.settingsRefusal.reason && facts.configuration.raw.softLimitEnable != 0)
                noteSoftLimitRefusal(a, "soft_limit_state_unknown");
            noteGroupRefusal(a, reason);
            a.settingsRefusal.address = m.address;
            return Probe::Action::UNAVAILABLE;
        }
        writeDeadline = std::min(writeDeadline, memberWriteDeadline(facts, !request.position.relative, p));
    }
    for (uint8_t i = 0; i < count; ++i) {
        const auto& m = a.group.members[i];
        auto& record = a.records[GROUP_MOVE_FIRST + i];
        MoveRequest request = *groupIntent(supplied, individual, m.address);
        request.position.configurationGeneration = m.axis.generation;
        if (staged) request.setup = MoveSetup::USE_STORED; // Its own stage writes the words; the move only starts.
        const auto reference = memberReference(a, m, now);
        auto prerequisites = record.move.prerequisites;
        prerequisites.inputEvidenceDeadlineUs = writeDeadline;
        const auto prepare = request.position.relative ? ESS::prepareMoveRelative : ESS::prepareMoveAbsolute;
        const auto checked = prepare(record.move, m.axis, reference.nativeKnown ? &reference : nullptr, a.nextOperationId + 1 + i,
            request, prerequisites, now, deadline, options);
        if (!checked) {
            for (uint8_t j = 0; j < count; ++j) clearRecord(a.records[GROUP_MOVE_FIRST + j]);
            reply.address = m.address;
            return checked.code == Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID;
        }
    }
    beginGroupOperation(a, op, Probe::GroupOperationKind::MOVE, commandId, now);
    op.result.move = supplied; op.result.move.onFailure = policy; op.result.move.start = start;
    op.result.count = count; op.result.individual = individual != nullptr;
    for (uint8_t i = 0; i < count; ++i) {
        auto& record = a.records[GROUP_MOVE_FIRST + i];
        const auto& m = a.group.members[i];
        record.serialTuple = a.serial.active; record.serialGeneration = a.serial.generation;
        record.operationId = a.nextOperationId++;
        record.bind(m.axis.target, m.axis.generation, m.axis.generation);
        record.deadlineUs = deadline; record.kind = App::OperationKind::MOVE; record.axisReserved = true;
        record.groupChild = record.groupWaiting = true;
        record.ioQualificationMask = moveIoMask(m.ioQualifications);
        op.result.members[i].address = m.address; op.result.members[i].operationId = record.operationId;
        op.result.members[i].request = *groupIntent(supplied, individual, m.address);
    }
    if (stopOnFailure) {
        op.fallbackStopId = a.nextOperationId;
        a.nextOperationId += count;
        op.fallbackRecoveryId = a.nextOperationId++;
    }
    reply.operationId = op.result.operationId;
    return Probe::Action::OK;
}
// A delivered terminal group stop may be replaced, as stop records are: first a
// confirmed one, otherwise the oldest. Pending or undelivered results stay.
App::GroupOperation* groupStopOperation(App& a) {
    App::GroupOperation* oldest = nullptr;
    for (auto& stop : a.group.stops) {
        if (!stop.result.operationId) return &stop;
        if (stop.result.pending || !stop.delivered) continue;
        if (stop.result.ok) return &stop;
        if (!oldest || stop.result.operationId < oldest->result.operationId) oldest = &stop;
    }
    return oldest;
}
Probe::Action startGroupStop(App& a, uint32_t commandId, MotorControlRS::StopBehavior behavior, Probe::GroupReply& reply) {
    using namespace MotorControlRS;
    if (behavior != StopBehavior::CONFIGURED_DECELERATION && behavior != StopBehavior::DIRECT) return Probe::Action::INVALID;
    if (!a.group.declared || !a.group.count) return Probe::Action::UNAVAILABLE;
    if (!a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    auto* op = groupStopOperation(a);
    if (!op) return Probe::Action::RESULTS_FULL;
    // The group identifier comes first; every member stop has its own.
    const uint32_t groupId = a.nextOperationId++;
    ActionRequest stop; stop.kind = ActionKind::STOP; stop.stop.behavior = behavior;
    auto& ids = a.group.stopIds;
    auto& admissions = a.group.stopAdmissions;
    Probe::Action first = Probe::Action::OK;
    std::size_t admitted = 0;
    for (uint8_t i = 0; i < a.group.count; ++i) {
        ids[i] = 0;
        admissions[i] = startActionIn(a, 0, a.group.members[i].address, stop, ids[i], true);
        if (admissions[i] == Probe::Action::OK) ++admitted;
        else if (first == Probe::Action::OK) { first = admissions[i]; reply.address = a.group.members[i].address; }
    }
    if (!admitted) return first;
    if (op->result.operationId && !op->result.ok) ++a.stopEvidenceOverwritten;
    clearGroupOperation(*op);
    auto& r = op->result;
    r.kind = Probe::GroupOperationKind::STOP; r.operationId = groupId; r.commandId = commandId; r.pending = true;
    r.stop = behavior; r.declaration = a.group.declaration; r.bindingGeneration = a.bindingGeneration;
    r.startedUs = nowUs(); r.count = a.group.count;
    op->serialTuple = a.serial.active; op->serialGeneration = a.serial.generation;
    for (uint8_t i = 0; i < r.count; ++i) {
        r.members[i].address = a.group.members[i].address;
        r.members[i].admission = admissions[i]; r.members[i].operationId = admissions[i] == Probe::Action::OK ? ids[i] : 0;
    }
    a.latestOperationId = groupId;
    reply.operationId = groupId;
    return Probe::Action::OK;
}
Probe::Action releaseGroup(App& a, App::GroupOperation& op) {
    auto& r = op.result;
    if (r.pending || !op.delivered) return Probe::Action::BUSY;
    for (uint8_t i = 0; i < r.count; ++i)
        for (uint32_t id : {r.members[i].operationId, r.members[i].stopOperationId}) {
            auto* record = findRecord(a, id);
            if (record && record->groupChild && resultPending(a, *record)) return Probe::Action::BUSY;
        }
    for (uint8_t i = 0; i < r.count; ++i)
        for (uint32_t id : {r.members[i].operationId, r.members[i].stopOperationId}) {
            auto* record = findRecord(a, id);
            if (record && record->groupChild && (!record->requestId.owner || a.owner.release(record->requestId))) clearRecord(*record);
        }
    clearGroupOperation(op);
    return Probe::Action::OK;
}
void markGroupDelivered(App& a, App::GroupOperation& op) {
    op.delivered = true;
    // Children become reusable/releasable only after the group line left.
    for (uint8_t i = 0; i < op.result.count; ++i)
        for (uint32_t id : {op.result.members[i].operationId, op.result.members[i].stopOperationId})
            if (auto* record = findRecord(a, id)) if (record->groupChild) { record->delivered = true; record->deliveredUs = nowUs(); }
}
void deliverGroups(App& a) {
    auto& g = a.group;
    for (auto* op : {&g.set, &g.read, &g.move, &g.stops[0], &g.stops[1]}) {
        if (!op->result.operationId || op->result.pending || op->delivered) continue;
        if (!op->programmatic) {
            op->interactive = a.console.humanResult(op->result.operationId);
            if (!a.console.reportGroup(op->result.commandId, op->result.operationId, op->result, &op->serialTuple, op->serialGeneration))
                continue;
        }
        markGroupDelivered(a, *op);
    }
}
static_assert(Probe::GROUP_STOP_OPERATIONS == 2, "deliverGroups lists both group stop operations");

Probe::Action clearGroupMembers(App& a) {
    if (groupBusy(a)) return Probe::Action::BUSY;
    for (auto& member : a.group.members) { member.~GroupMember(); new (&member) App::GroupMember(); }
    a.group.count = 0; a.group.declared = false;
    if (a.group.declaration != UINT32_MAX) ++a.group.declaration;
    return Probe::Action::OK;
}
// Same declaration as `wiring`, for one member. It changes no drive assignment.
// Move admission does not read wiring; the next group set records it in the
// member's configuration read. Cached state expires, as with `wiring`.
Probe::Action groupWiring(App& a, const Probe::GroupCommand& command, uint8_t& blocking) {
    using MotorControlRS::InputWiring;
    blocking = command.address;
    auto* member = groupMember(a, command.address);
    if (!member) return Probe::Action::UNAVAILABLE;
    if (command.terminal >= 6 || command.wiring > InputWiring::CONNECTED) return Probe::Action::INVALID;
    auto& declaration = command.terminal < 4 ? member->inputWiring[command.terminal] : member->outputWiring[command.terminal - 4];
    auto& source = command.terminal < 4 ? member->inputSources[command.terminal] : member->outputSources[command.terminal - 4];
    blocking = 0;
    if (declaration == command.wiring) return Probe::Action::OK; // Unchanged: the source stays.
    if (groupBusy(a)) return Probe::Action::BUSY;
    declaration = command.wiring;
    source = WiringSource::HOST; // The board declaration is a separate, immutable copy.
    clearIoQualifications(a, command.address);
    for (auto& block : member->state.blocks) block.invalidatedUs = nowUs();
    return Probe::Action::OK;
}
void clearGroupPlanState(App& a) {
    a.group.planActive = false;
    a.group.plan.~GroupMemberMoves(); new (&a.group.plan) Probe::GroupMemberMoves();
}
Probe::Action beginGroupPlanState(App& a, const Probe::GroupMoveRequest& supplied) {
    if (supplied.onFailure == Probe::GroupFailurePolicy::NONE || supplied.onFailure > Probe::GroupFailurePolicy::LEAVE ||
        supplied.start > Probe::GroupStartMode::SEQUENTIAL) return Probe::Action::INVALID;
    if (!a.group.declared || !a.group.count) return Probe::Action::UNAVAILABLE;
    if (a.group.planActive || groupBusy(a)) return Probe::Action::BUSY;
    const auto ready = groupAdmissionReady(a);
    if (ready != Probe::Action::OK) return ready;
    clearGroupPlanState(a);
    auto& plan = a.group.plan;
    plan.declaration = a.group.declaration; plan.bindingGeneration = a.bindingGeneration;
    plan.onFailure = supplied.onFailure; plan.start = supplied.start;
    a.group.planActive = true;
    return Probe::Action::OK;
}
Probe::Action addGroupPlanIntent(App& a, uint8_t address, const MotorControlRS::MoveRequest& supplied) {
    auto& plan = a.group.plan;
    if (!a.group.planActive || !a.group.declared || plan.declaration != a.group.declaration ||
        plan.bindingGeneration != a.bindingGeneration) return Probe::Action::UNAVAILABLE;
    if (groupBusy(a)) return Probe::Action::BUSY;
    const auto* member = groupMember(a, address);
    if (!member || !validGroupIntent(supplied) || plan.count >= Probe::GROUP_CAPACITY ||
        (supplied.position.configurationGeneration && supplied.position.configurationGeneration != member->axis.generation))
        return Probe::Action::INVALID;
    for (std::size_t i = 0; i < plan.count; ++i)
        if (plan.members[i].address == address) return Probe::Action::INVALID;
    plan.members[plan.count].address = address;
    plan.members[plan.count].move = supplied;
    plan.members[plan.count].move.position.configurationGeneration = member->axis.generation;
    ++plan.count;
    return Probe::Action::OK;
}
const Probe::GroupView& buildGroupView(App& a) {
    auto& v = a.group.view;
    v.~GroupView(); new (&v) Probe::GroupView();
    const uint64_t now = nowUs();
    v.count = a.group.count; v.declaration = a.group.declaration; v.bindingGeneration = a.bindingGeneration;
    v.serialGeneration = a.serial.generation; v.maximumAgeUs = a.observationAgeUs();
    v.nowUs = now; v.sequencing = groupSequencing(a);
    v.setOperationId = a.group.set.result.operationId; v.readOperationId = a.group.read.result.operationId;
    v.moveOperationId = a.group.move.result.operationId;
    v.planActive = a.group.planActive; v.plan = a.group.plan;
    for (std::size_t i = 0; i < Probe::GROUP_STOP_OPERATIONS; ++i) v.stopOperationIds[i] = a.group.stops[i].result.operationId;
    for (uint8_t i = 0; i < a.group.count; ++i) {
        const auto& m = a.group.members[i];
        auto& out = v.members[i];
        out.address = m.address; out.target = m.axis.target; out.configurationGeneration = m.axis.generation;
        out.current = memberCurrent(a, m);
        out.identityKnown = m.identity.operationId && Probe::sameTarget(m.identity.target, m.axis.target);
        out.rawModel = m.identity.rawModel; out.rawVersion = m.identity.rawVersion; out.rawActiveNode = m.identity.rawActiveNode;
        out.rawDip = m.identity.rawDip;
        out.configKnown = m.configuration.operationId && Probe::sameTarget(m.configuration.target, m.axis.target);
        out.rawConfig = m.configuration.raw;
        const auto facts = memberFacts(a, m);
        out.profileKnown = motionProfileBound(facts) && m.profile.view.ok;
        out.profileObservedUs = m.profile.view.closureEarliestUs;
        out.profileFresh = !positionProfileProblem(facts, now);
        std::memcpy(out.profile, m.profile.view.current, sizeof(out.profile));
        std::memcpy(out.inputs, m.inputWiring, sizeof(out.inputs));
        std::memcpy(out.outputs, m.outputWiring, sizeof(out.outputs));
        std::memcpy(out.inputSources, m.inputSources, sizeof(out.inputSources));
        std::memcpy(out.outputSources, m.outputSources, sizeof(out.outputSources));
        out.board = a.boardDeclaration(m.address);
        const auto& motion = m.state.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
        const auto& io = m.state.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
        const auto& feedback = m.state.blocks[static_cast<uint8_t>(ESS::StateBlock::FEEDBACK)];
        const uint64_t age = a.observationAgeUs();
        out.motionFresh = Probe::fresh(motion, m.axis.target, now, age);
        out.ioFresh = Probe::fresh(io, m.axis.target, now, age);
        out.feedbackFresh = Probe::fresh(feedback, m.axis.target, now, age);
        if (motion.valid) { out.rawAlarm = motion.value.rawAlarm; out.rawMotion = motion.value.rawMotion; out.motionObservedUs = motion.observedEarliestUs; }
        if (io.valid) out.rawInputs = io.value.rawInputs;
        if (feedback.valid) { out.positionKnown = feedback.value.pairKnown; out.rawPosition = feedback.value.rawPosition; }
        out.settleUntilUs = a.enableWaits[m.address].untilUs; out.settling = enableSettling(a, m.address, now);
        out.reserved = axisReserved(a, m.address);
        out.startSpeedRelationRequired = m.startSpeedRelationRequired;
        out.startSpeedRelationValid = out.current && m.startSpeedRelationRequired &&
            !startSpeedRelationProblem(facts, facts.startSpeedRelation, now);
        out.relationQualifiedUs = m.startSpeedRelation.relation.qualifiedUs;
        out.minimumPositionSpeedRpm = m.startSpeedRelation.relation.minimumPositionSpeedRpm;
        out.axis = m.axis; out.reference = m.coordinate.reference;
        out.referenceCurrent = memberReference(a, m, now).nativeKnown;
        out.configurationOperationId = m.configuration.operationId;
        out.motionOperationId = motion.valid ? motion.value.operationId : 0;
        out.feedbackOperationId = feedback.valid ? feedback.value.operationId : 0;
    }
    return v;
}
// A synchronous owner operation. Inspection remains available after expiry
// so the caller can identify which member or binding needs fresh evidence.
Probe::Action memberStartSpeed(App& a, const Probe::GroupCommand& command, Probe::GroupReply& reply) {
    using Probe::Action;
    const auto refuse = [&](Action action, const char* reason) {
        reply.address = command.address; reply.reason = reason; return action;
    };
    const bool install = command.kind == Probe::GroupCommandKind::START_SPEED_RELATION;
    if (!ESS::isValidAddress(command.address)) return refuse(Action::INVALID, "invalid_member");
    if (install && (groupBusy(a) || axisReserved(a, 0, false))) return refuse(Action::BUSY, "busy");
    if (!a.group.declared) return refuse(Action::UNAVAILABLE, "group_not_declared");
    auto* m = groupMember(a, command.address);
    if (!m) return refuse(Action::UNAVAILABLE, "not_a_member");
    if (!install) return Action::OK;
    if (axisReserved(a, m->address)) return refuse(Action::AXIS_CONFLICT, "axis_conflict");
    if (!platformReady || a.serial.blocked || !a.serial.activeKnown || a.owner.needsRecovery() || uart.needsRecovery())
        return refuse(Action::RECOVERY_REQUIRED, "recovery_required");
    auto supplied = command.startSpeed;
    if (!supplied.declaration || supplied.declaration != a.group.declaration)
        return refuse(Action::UNAVAILABLE, "declaration_changed");
    if (!supplied.serialGeneration || supplied.serialGeneration != a.serial.generation ||
        m->axis.target.generation != a.bindingGeneration || !knownTarget(a, m->address))
        return refuse(Action::UNAVAILABLE, "binding_changed");
    if (!m->identity.operationId || !Probe::sameTarget(m->identity.target, m->axis.target) ||
        !expectedIdentity(m->identity, m->address)) return refuse(Action::UNAVAILABLE, "identity_unbound");
    if (!m->configuration.operationId || !Probe::sameTarget(m->configuration.target, m->axis.target))
        return refuse(Action::UNAVAILABLE, "configuration_stale");
    const uint64_t now = nowUs();
    if (command.qualifyNow) supplied.relation.qualifiedUs = now;
    if (const char* reason = startSpeedRelationProblem(memberFacts(a, *m), supplied.relation, now))
        return refuse(!std::strcmp(reason, "invalid_relation") ? Action::INVALID : Action::UNAVAILABLE, reason);
    m->startSpeedRelation = supplied;
    m->startSpeedRelationRequired = true;
    return Action::OK;
}
// The one application entry for group work; console routes and the public API
// both call it.
Probe::Action groupCommand(void* context, uint32_t commandId, const Probe::GroupCommand& command, Probe::GroupReply& reply) {
    App& a = *static_cast<App*>(context);
    reply = Probe::GroupReply();
    a.settingsRefusal = Probe::SettingsRefusal(); // Only this command's own refusal is named.
    Probe::Action result = Probe::Action::INVALID;
    switch (command.kind) {
    case Probe::GroupCommandKind::SHOW: case Probe::GroupCommandKind::STATUS: case Probe::GroupCommandKind::PLAN_SHOW:
        reply.view = &buildGroupView(a); return Probe::Action::OK;
    case Probe::GroupCommandKind::CLEAR:
        result = clearGroupMembers(a); reply.view = &buildGroupView(a); return result;
    case Probe::GroupCommandKind::WIRING:
        result = groupWiring(a, command, reply.address); reply.view = &buildGroupView(a); return result;
    case Probe::GroupCommandKind::SET: return startGroupSet(a, commandId, command, reply);
    case Probe::GroupCommandKind::MOVE: return startGroupMove(a, commandId, command.move, reply);
    case Probe::GroupCommandKind::MEMBER_MOVES:
        return startGroupMove(a, commandId, command.move, reply, &command.memberMoves);
    case Probe::GroupCommandKind::AXIS: {
        const auto status = groupAxisCommand(a, command.address, command.axis, a.group.axisView);
        result = status ? Probe::Action::OK : status.code == MotorControlRS::Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID;
        if (status) reply.axis = &a.group.axisView;
        reply.view = &buildGroupView(a); return result;
    }
    case Probe::GroupCommandKind::REFERENCE:
        result = installMemberReference(a, command.reference); reply.view = &buildGroupView(a); return result;
    case Probe::GroupCommandKind::REFERENCE_REVOKE:
        result = revokeMemberReference(a, command.address); reply.view = &buildGroupView(a); return result;
    case Probe::GroupCommandKind::START_SPEED_RELATION: case Probe::GroupCommandKind::START_SPEED_INSPECT:
        result = memberStartSpeed(a, command, reply);
        if (result == Probe::Action::OK) reply.view = &buildGroupView(a);
        return result;
    case Probe::GroupCommandKind::PLAN_BEGIN:
        result = beginGroupPlanState(a, command.move); reply.view = &buildGroupView(a); return result;
    case Probe::GroupCommandKind::PLAN_ADD:
        result = addGroupPlanIntent(a, command.address, command.move.move); reply.view = &buildGroupView(a); return result;
    case Probe::GroupCommandKind::PLAN_CLEAR:
        clearGroupPlanState(a); reply.view = &buildGroupView(a); return Probe::Action::OK;
    case Probe::GroupCommandKind::PLAN_SUBMIT:
        if (!a.group.planActive) return Probe::Action::UNAVAILABLE;
        result = startGroupMove(a, commandId, command.move, reply, &a.group.plan);
        if (result == Probe::Action::OK) clearGroupPlanState(a);
        return result;
    case Probe::GroupCommandKind::STOP: return startGroupStop(a, commandId, command.stop, reply);
    case Probe::GroupCommandKind::READ_STATE: return startGroupRead(a, commandId, reply);
    }
    return result;
}
