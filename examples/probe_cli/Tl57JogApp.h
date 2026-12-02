// SPDX-License-Identifier: MIT
// Included by Tl57App.h in the standalone owner.
bool tl57MayBeJogging(const App& a, const App::Tl57Record& r) {
    return r.jog && (r.jog->jog.needsStop || (r.jog->jog.phase == TL57::JogPhase::START &&
        r.requestId.owner && a.owner.txAccepted(r.requestId)));
}
bool tl57OwesStop(const App& a) {
    for (const auto& r : a.tl57)
        if (!r.settled && tl57MayBeJogging(a,r)) return true;
    return false;
}
Probe::Action admitTl57Jog(App& a, uint32_t command, const Tl57ProbeTarget& target, const Probe::Tl57JogCommand& cmd,
                           bool programmatic, uint32_t& operation) {
    HostTiming timing;
    App::Tl57Record* slot = nullptr;
    const auto admission = tl57Admission(a,target,timing,slot);
    if (admission != Probe::Action::OK) return admission;
    if (!writeResponseConfirmed) return Probe::Action::TIMING_UNQUALIFIED;
    App::Tl57Record* stopSlot = nullptr;
    const auto stopAdmission = tl57Admission(a,target,timing,stopSlot,true);
    if (stopAdmission != Probe::Action::OK) return stopAdmission;
    TL57::JogPrerequisites facts;
    facts.binding = tl57ReadBinding(target); facts.stationary = a.tl57LastState;
    facts.maximumAgeUs = 5000000; facts.maximumRpm = cmd.maximumRpm; facts.minimumRampMs = cmd.minimumRampMs;
    facts.externalTriggersInhibited = cmd.externalTriggersInhibited;
    const auto now = uart.sample();
    const auto duration = cmd.common ? cmd.velocity.durationUs : cmd.native.durationUs;
    const uint64_t budget = uint64_t(duration) + cmd.timing.stopWindowUs + 2*uint64_t(REQUEST_US);
    if (budget > UINT64_MAX-now) return Probe::Action::INVALID;
    auto& result = a.tl57Jogs[slot-a.tl57];
    result.~Tl57JogResult(); new (&result) Probe::Tl57JogResult();
    const auto checked = cmd.common ? TL57::prepareVelocity(result.jog,cmd.velocity,cmd.axis,cmd.native.accelerationMs,
        cmd.native.decelerationMs,facts,cmd.timing,a.nextOperationId,now,now+budget) :
        TL57::prepareJog(result.jog,cmd.native,facts,cmd.timing,a.nextOperationId,now,now+budget);
    if (!checked) return checked.code == MotorControlRS::Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID;
    if (!nextWire(result.jog,now,slot->wire)) return Probe::Action::INVALID;
    Rtu::RequestId id;
    const auto queued = admissionResult(queueTl57(a,result.jog,slot->wire,timing,now,id));
    if (queued != Probe::Action::OK) return queued;
    bindProfileRecord(a,*slot,target,MotorControlRS::DriveProfile::LICHUAN_TL57,command,programmatic,now+budget,id,operation);
    slot->jog = &result;
    return Probe::Action::OK;
}
Probe::Action startTl57Jog(void* context, uint32_t command, uint8_t address, const Probe::Tl57JogCommand& requested,
                           uint32_t& operation) {
    auto& a = *static_cast<App*>(context);
    const auto target = tl57Target(a,address);
    auto cmd = requested;
    cmd.axis.target = target.target;
    cmd.velocity.configurationGeneration = cmd.axis.generation = target.coordinateGeneration;
    return admitTl57Jog(a,command,target,cmd,false,operation);
}

bool holdTl57Stop(App& a, App::Tl57Record& r, uint64_t now) {
    auto& result = *r.jog;
    const auto& j = result.jog;
    if (r.cancelRequested || !j.needsStop || j.phase != TL57::JogPhase::STOP || j.stop.attempts ||
        result.recoveryId || now >= j.stopDispatchDeadlineUs) return false;
    if (!r.requestId.owner) return true;
    const auto* unsent = settleUnsentStop(a,r.requestId,now);
    if (!unsent) return false;
    result.stopHeld = true; result.beforeRecoveryOutcome = unsent->outcome;
    result.beforeRecoveryReason = unsent->transport.reason;
    a.owner.release(r.requestId); r.requestId = Rtu::RequestId();
    return true;
}
void tl57BeforeRecovery(App& a, uint64_t now) {
    for (auto& r : a.tl57)
        if (r.jog && !r.settled && currentTl57(a,r)) holdTl57Stop(a,r,now);
}
void tl57RecoveryStarted(App& a, uint64_t id, uint32_t operation) {
    for (auto& r : a.tl57) {
        if (r.settled || r.cancelRequested || !tl57MayBeJogging(a,r) || r.jog->recoveryId ||
            r.bindingGeneration+1 != a.bindingGeneration || r.coordinateGeneration != tl57Generation(a,r.address) ||
            r.serialGeneration != a.serial.generation || !sameTuple(r.serialTuple,a.serial.active)) continue;
        auto& result = *r.jog;
        result.attemptedRecovery = true; result.recoveryId = id; result.recoveryOperationId = operation;
        result.recoveryGeneration = a.bindingGeneration;
        // Settle already-admitted traffic under its original expectation. Only
        // the prepared, unsent stop may acquire this new binding after recovery.
        r.bindingGeneration = a.bindingGeneration;
    }
}
void tl57RememberRecovery(App& a, const Rtu::RecoveryResult& evidence) {
    for (auto& r : a.tl57)
        if (r.jog && r.jog->recoveryId == evidence.id) r.jog->recovery = evidence;
}
void refreshTl57Recovery(App& a, Probe::Tl57JogResult& result) {
    if (result.recoveryId && !result.recovery.id)
        if (const auto* evidence = a.owner.recoveryResult(result.recoveryId)) result.recovery = *evidence;
}
void serviceTl57Jog(App& a, App::Tl57Record& r, uint64_t now) {
    auto& result = *r.jog;
    auto& j = result.jog;
    refreshTl57Recovery(a,result);
    const bool current = currentTl57(a,r) && !r.cancelRequested;
    if (!r.requestId.owner) TL57::serviceJog(j,now);
    if (current && !result.attemptedRecovery && (a.owner.needsRecovery() || uart.needsRecovery()) && holdTl57Stop(a,r,now)) {
        uint32_t operation = 0;
        result.attemptedRecovery = true;
        if (startRecovery(a,0,true,operation) == Probe::Action::OK) return;
    }
    if (current && result.recoveryId && !r.requestId.owner) {
        if (now < j.stopDispatchDeadlineUs && !result.recovery.id && a.owner.recovering()) return;
        if (j.phase == TL57::JogPhase::POLL) {
            // Another owner's recovery invalidated run observation. Only stop may continue.
            j.phase = TL57::JogPhase::STOP; j.eligibleUs = now;
            j.status = MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG,
                static_cast<int32_t>(MotorControlRS::VelocityError::TRANSPORT_FAILURE),"bus recovered during JOG");
            j.outcome = MotorControlRS::ActionOutcome::TRANSPORT_ERROR;
        }
        if (j.phase == TL57::JogPhase::STOP && j.stop.binding.target.generation != result.recoveryGeneration &&
            now < j.stopDispatchDeadlineUs) {
            if (!result.recovery.id || result.recovery.outcome != Rtu::RecoveryOutcome::RECOVERED ||
                result.recoveryGeneration != a.bindingGeneration || !TL57::rebindJogStop(j,tl57Target(a,r.address).target,now)) {
                TL57::ActionResponse failure;
                failure.binding = j.stop.binding;
                auto& event = failure.wire.transport;
                event.target = failure.binding.target; event.operationId = j.operationId; event.step = j.attempts;
                event.kind = ReadEventKind::TRANSPORT_FAILURE;
                TL57::advanceJog(j,failure,now);
                result.outcome = Rtu::Outcome::TRANSPORT; result.reason = result.recovery.reason;
                r.settled = true; r.axisReserved = j.needsStop;
                return;
            }
        }
    }
    serviceTl57Sequence(a,r,result,j,now);
    if (result.settledStopId) r.axisReserved = false;
}
void serviceTl57DueStops(App& a, uint64_t now) {
    for (auto& r : a.tl57) {
        if (!r.jog || r.settled) continue;
        auto& j = r.jog->jog;
        if (j.phase != TL57::JogPhase::STOP && !(j.phase == TL57::JogPhase::POLL && now >= j.stopDueUs)) continue;
        if (j.phase == TL57::JogPhase::POLL && r.requestId.owner && !a.owner.result(r.requestId))
            a.owner.cancelUnsent(r.requestId,now);
        const bool outstanding = r.requestId.owner != nullptr;
        serviceTl57Jog(a,r,now);
        if (outstanding && !r.settled && !r.requestId.owner && j.phase == TL57::JogPhase::STOP)
            serviceTl57Jog(a,r,now);
    }
}
