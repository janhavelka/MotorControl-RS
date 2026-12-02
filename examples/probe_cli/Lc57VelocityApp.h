// SPDX-License-Identifier: MIT
// Included by Lc57App.h inside the owner task.

Rtu::BusAdmission admitLc57VelocityStep(App& a, const LC57::PreparedVelocity& work, const HostTiming& timing,
                                       uint64_t now, Rtu::RequestId& id) {
    return admitLc57WireStep(a, work.binding.read.target, work.function, work.reg, work.count, work.value,
        work.bytes, work.length, timing, work.deadlineUs, work.dispatchDeadlineUs, now, id, work.urgent);
}

Probe::Action lc57VelocityRefusal(const MotorControlRS::Status& refusal) {
    using MotorControlRS::Err;
    using MotorControlRS::VelocityError;
    switch (static_cast<VelocityError>(refusal.detail)) {
    case VelocityError::READINESS: return Probe::Action::QUALIFICATION_REQUIRED;
    case VelocityError::UNRESOLVED_UNITS:
    case VelocityError::UNRESOLVED_SIGN:
    case VelocityError::UNRESOLVED_RAMP: return Probe::Action::UNRESOLVED;
    default: return refusal.code == Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID;
    }
}

Probe::Action admitLc57Velocity(App& a, uint32_t command, const Lc57ProbeTarget& target,
        const Probe::Lc57VelocityCommand& requested, bool programmatic, uint32_t& operation,
        MotorControlRS::Status& refusal) {
    using MotorControlRS::Err;
    using MotorControlRS::VelocityError;
    HostTiming timing;
    App::Lc57Record* record = nullptr;
    const auto admission = lc57Admission(a, target, timing, record);
    if (admission != Probe::Action::OK) return admission;
    if (!writeResponseConfirmed) {
        refusal = MotorControlRS::Status(Err::UNSUPPORTED, static_cast<int32_t>(VelocityError::UNCONFIRMED_RESPONSE),
            "LC57BK jog needs attributable control replies");
        return Probe::Action::TIMING_UNQUALIFIED;
    }
    if (!lc57StopSlot(a, target.target.address)) return Probe::Action::RESULTS_FULL;
    const uint32_t duration = requested.storedSegmentSpeed ? requested.segmentSpeed.durationUs :
        requested.common ? requested.velocity.durationUs : requested.native.durationUs;
    const uint64_t budget = static_cast<uint64_t>(duration) + requested.options.stopDispatchWindowUs + timing.requestTimeoutUs;
    const uint64_t now = uart.sample();
    if (now > UINT64_MAX - budget) return Probe::Action::INVALID;
    auto prerequisites = requested.facts;
    const auto binding = lc57ActionBinding(target);
    if (!LC57::sameReadBinding(prerequisites.binding.read, binding.read) ||
        prerequisites.binding.coordinateGeneration != binding.coordinateGeneration) {
        refusal = MotorControlRS::Status(Err::INVALID_CONFIG, static_cast<int32_t>(VelocityError::STALE_CONFIGURATION),
            "LC57BK jog facts do not match the target");
        return Probe::Action::INVALID;
    }
    const auto* facts = lc57Facts(a, target.target.address);
    prerequisites.qualification = facts ? facts->qualification : LC57::ReadQualification();
    prerequisites.qualification.binding = binding.read;
    if (!prerequisites.maximumAgeUs || (a.observationAgeUs() && a.observationAgeUs() < prerequisites.maximumAgeUs))
        prerequisites.maximumAgeUs = a.observationAgeUs();
    auto& result = a.lc57Velocities[record - a.lc57];
    result.~Lc57VelocityResult();
    new (&result) Probe::Lc57VelocityResult();
    if (requested.common && requested.storedSegmentSpeed) return Probe::Action::INVALID;
    if (requested.storedSegmentSpeed) {
        refusal = LC57::prepareSegmentSpeed(result.velocity, requested.segmentSpeed, prerequisites,
            a.nextOperationId, requested.options, now, now + budget);
    } else refusal = requested.common ?
        LC57::prepareVelocity(result.velocity, requested.native, requested.velocity, requested.axis,
            prerequisites, a.nextOperationId, requested.options, now, now + budget) :
        LC57::prepareNativeVelocity(result.velocity, requested.native, prerequisites,
            a.nextOperationId, requested.options, now, now + budget);
    if (!refusal) return lc57VelocityRefusal(refusal);
    LC57::PreparedVelocity work;
    refusal = LC57::nextVelocity(result.velocity, now, work);
    if (!refusal) return lc57VelocityRefusal(refusal);
    Rtu::RequestId id;
    const auto sent = admissionResult(admitLc57VelocityStep(a, work, timing, now, id));
    if (sent != Probe::Action::OK) return sent;
    bindLc57Record(a, *record, target, command, programmatic, result.velocity.deadlineUs, id, operation);
    record->velocity = &result;
    return Probe::Action::OK;
}

Probe::Action startLc57Velocity(void* context, uint32_t command, uint8_t address,
        const Probe::Lc57VelocityCommand& requested, uint32_t& operation, MotorControlRS::Status& refusal) {
    if (!address || address > 247) return Probe::Action::INVALID;
    App& a = *static_cast<App*>(context);
    const auto target = lc57Target(a, address);
    auto bound = requested;
    bound.facts.binding = lc57ActionBinding(target);
    if (bound.common) {
        bound.axis.target = target.target;
        bound.axis.generation = target.coordinateGeneration;
        bound.velocity.configurationGeneration = bound.axis.generation;
    }
    return admitLc57Velocity(a, command, target, bound, false, operation, refusal);
}

bool lc57JogMayHaveStarted(const App& a, const App::Lc57Record& record) {
    const auto& velocity = record.velocity->velocity;
    return velocity.needsStop ||
        (velocity.phase == LC57::VelocityPhase::TRIGGER && a.owner.txAccepted(record.requestId));
}

bool lc57VelocityOwesStop(const App& a) {
    for (const auto& record : a.lc57)
        if (record.velocity && !record.settled && !record.cancelRequested && lc57JogMayHaveStarted(a, record)) return true;
    return false;
}

bool holdLc57VelocityStop(App& a, App::Lc57Record& record, uint64_t now) {
    auto& result = *record.velocity;
    const auto& run = result.velocity;
    if (record.cancelRequested || run.phase != LC57::VelocityPhase::STOPPING ||
        run.stopExecution != MotorControlRS::ActionExecution::NOT_TRANSMITTED ||
        run.stopEvidence.txAccepted || run.stopEvidence.executionUnknown) return false;
    if (!record.requestId.owner) return true;
    const auto* settled = settleUnsentStop(a, record.requestId, now);
    if (!settled) return false;
    result.stopBeforeRecoveryKnown = true;
    result.stopBeforeRecoveryOutcome = settled->outcome;
    result.stopBeforeRecoveryReason = settled->transport.reason;
    if (!a.owner.release(record.requestId)) return false;
    record.requestId = Rtu::RequestId();
    return true;
}

void lc57BeforeRecovery(App& a, uint64_t now) {
    for (auto& record : a.lc57)
        if (record.velocity && !record.settled && !record.velocity->recoveryId)
            holdLc57VelocityStop(a, record, now);
}

void lc57RecoveryStarted(App& a, uint64_t id, uint32_t operation) {
    for (auto& record : a.lc57) {
        if (!record.velocity || record.settled || record.cancelRequested || !lc57JogMayHaveStarted(a, record)) continue;
        auto& result = *record.velocity;
        if (result.recoveryId) continue;
        result.recoveryId = id;
        result.recoveryOperationId = operation;
        result.recoveryBindingGeneration = a.bindingGeneration;
    }
}

void lc57RememberRecovery(App& a, const Rtu::RecoveryResult& evidence) {
    for (auto& record : a.lc57)
        if (record.velocity && record.velocity->recoveryId == evidence.id)
            record.velocity->recovery = evidence;
}

bool lc57VelocityContinuesAfterRecovery(const App& a, const App::Lc57Record& record) {
    const auto& result = *record.velocity;
    return result.recoveryId && result.recoveryBindingGeneration == a.bindingGeneration &&
        a.serial.activeKnown && record.serialGeneration == a.serial.generation &&
        sameTuple(record.serialTuple, a.serial.active) &&
        record.configurationGeneration == lc57Generation(a, record.address) &&
        record.coordinateGeneration == lc57Coordinate(a, record.address);
}

void settleLc57Velocity(App::Lc57Record& record) {
    auto& result = *record.velocity;
    result.stopRequired = result.velocity.needsStop && !result.settledStopId;
    record.settled = true;
    record.axisReserved = result.stopRequired;
}

bool recoverLc57VelocityStop(App& a, Probe::Lc57VelocityResult& result) {
    uint32_t recoveryOperation = 0;
    if (!a.owner.recovering() && startRecovery(a, 0, true, recoveryOperation) != Probe::Action::OK) return false;
    if (!a.recovery.id) return false;
    if (!result.recoveryId) {
        result.recoveryId = a.recovery.id;
        result.recoveryOperationId = a.recovery.operationId;
        result.recoveryBindingGeneration = a.bindingGeneration;
    }
    return true;
}

void serviceLc57Velocity(App& a, App::Lc57Record& record, uint64_t now) {
    using MotorControlRS::ActionExecution;
    using MotorControlRS::ActionState;
    using MotorControlRS::ActionOutcome;
    auto& result = *record.velocity;
    auto& run = result.velocity;
    if (result.recoveryId && !result.recovery.id)
        if (const auto* recovery = a.owner.recoveryResult(result.recoveryId)) result.recovery = *recovery;
    result.stale = !currentLc57(a, record) && !lc57VelocityContinuesAfterRecovery(a, record);
    const bool cancelled = record.cancelRequested || result.stale;
    const bool recovering = a.owner.needsRecovery() || uart.needsRecovery();
    const bool mayRecover = !cancelled && recovering && !result.recoveryId && now < run.stopDispatchDeadlineUs;
    const bool held = mayRecover && record.requestId.owner && holdLc57VelocityStop(a, record, now);
    if (held && recoverLc57VelocityStop(a, result)) return;
    if (!record.requestId.owner && !cancelled) {
        const auto advanced = LC57::serviceVelocity(run, now);
        if (!advanced && run.state == ActionState::ACTIVE) {
            run.status = advanced;
            run.state = ActionState::FAILED;
            run.outcome = ActionOutcome::REPLY_ERROR;
        }
        if (run.state != ActionState::ACTIVE) { settleLc57Velocity(record); return; }
        if (now < run.eligibleUs) return;
        if (result.recoveryId && a.owner.recovering() && now < run.stopDispatchDeadlineUs) return;
        if (result.recoveryId && !currentLc57(a, record) && run.phase == LC57::VelocityPhase::STOPPING &&
            result.recovery.outcome == Rtu::RecoveryOutcome::RECOVERED &&
            LC57::rebindVelocityStop(run, lc57ActionBinding(lc57Target(a, record.address)), now))
            record.bindingGeneration = run.stopBinding.read.target.generation;
        if (result.recoveryId && !currentLc57(a, record) && run.phase == LC57::VelocityPhase::OBSERVING) return;
        if (mayRecover && !held && holdLc57VelocityStop(a, record, now) && recoverLc57VelocityStop(a, result)) return;
    }

    const auto& binding = run.phase == LC57::VelocityPhase::STOPPING ? run.stopBinding : run.binding;
    LC57::ActionResponse response;
    response.configurationGeneration = binding.read.configurationGeneration;
    response.coordinateGeneration = binding.coordinateGeneration;
    response.cancelContinuation = cancelled;
    auto& event = response.wire.transport;
    event.target = binding.read.target;
    event.operationId = record.operationId;
    event.step = run.step;
    const auto cancellation = result.stale ? Rtu::Cancellation::GENERATION : Rtu::Cancellation::REQUEST;
    const Rtu::Completion* completion = nullptr;
    if (record.requestId.owner) {
        completion = a.owner.result(record.requestId);
        if (!completion) return;
        event = discoveryEvent(*completion, record.operationId);
        event.step = run.step;
        result.ownerOutcome = completion->outcome;
        result.reason = completion->transport.reason;
        result.cancellation = completion->cancellation;
        response.wire.txComplete = completion->transport.txComplete;
        response.wire.responseConfirmed = event.qualified && response.wire.txComplete &&
            (completion->expected.function != 6 || writeResponseConfirmed);
        if (cancelled && result.cancellation == Rtu::Cancellation::NONE) result.cancellation = cancellation;
        if (!cancelled && event.kind != ReadEventKind::FRAME) {
            if (completion->outcome == Rtu::Outcome::QUEUE_EXPIRED || completion->outcome == Rtu::Outcome::DISPATCH_EXPIRED ||
                completion->transport.reason == Rtu::Reason::REQUEST_DEADLINE)
                event.kind = ReadEventKind::DEADLINE;
            else if (run.phase == LC57::VelocityPhase::OBSERVING && now >= run.stopDueUs && !event.txAccepted &&
                event.kind == ReadEventKind::CANCEL)
                event.kind = ReadEventKind::DEADLINE;
            else if (recovering && event.kind == ReadEventKind::CANCEL)
                event.kind = ReadEventKind::TRANSPORT_FAILURE;
        }
    } else if (cancelled) {
        event.kind = ReadEventKind::CANCEL;
        result.ownerOutcome = Rtu::Outcome::CANCELLED;
        result.reason = Rtu::Reason::NONE;
        result.cancellation = cancellation;
    } else {
        event.kind = ReadEventKind::TRANSPORT_FAILURE;
        result.ownerOutcome = Rtu::Outcome::TRANSPORT;
        result.reason = Rtu::Reason::NONE;
        HostTiming timing;
        LC57::PreparedVelocity work;
        if (!recovering && currentLc57(a, record) && hostTiming(record.serialTuple, timing, record.profile)) {
            const auto prepared = LC57::nextVelocity(run, now, work);
            if (prepared) {
                const auto admitted = admitLc57VelocityStep(a, work, timing, now, record.requestId);
                if (admitted == Rtu::BusAdmission::ACCEPTED || admitted == Rtu::BusAdmission::QUEUE_FULL ||
                    admitted == Rtu::BusAdmission::RESULTS_FULL || admitted == Rtu::BusAdmission::URGENT_FULL) return;
                if (admitted == Rtu::BusAdmission::EXPIRED) event.kind = ReadEventKind::DEADLINE;
            } else if (prepared.detail == static_cast<int32_t>(MotorControlRS::VelocityError::DEADLINE_EXPIRED)) {
                event.kind = ReadEventKind::DEADLINE;
            }
        }
        if (event.kind == ReadEventKind::DEADLINE) {
            result.ownerOutcome = Rtu::Outcome::DISPATCH_EXPIRED;
            result.reason = Rtu::Reason::REQUEST_DEADLINE;
        }
    }

    const auto consumed = LC57::advanceVelocity(run, response, now);
    if (!consumed) {
        if (completion && (event.txAccepted || event.executionUnknown)) {
            const auto& expected = completion->expected;
            LC57::ActionStepObservation* evidence = nullptr;
            if (expected.function == 0x10) {
                run.setupExecution = ActionExecution::UNKNOWN;
                evidence = &run.stagingEvidence;
            } else if (expected.function == 6 && run.phase == LC57::VelocityPhase::TRIGGER) {
                run.execution = ActionExecution::UNKNOWN;
                run.needsStop = true;
                evidence = &run.triggerEvidence;
            } else if (expected.function == 6) {
                run.stopExecution = ActionExecution::UNKNOWN;
                evidence = &run.stopEvidence;
            }
            if (evidence) retainUncertainLc57Write(*evidence, *completion, event, consumed);
        }
        run.status = consumed;
        run.state = ActionState::FAILED;
        run.outcome = ActionOutcome::REPLY_ERROR;
    }
    if (completion) {
        if (completion->expected.function == 6 && completion->expected.value && (event.txAccepted || event.executionUnknown))
            revokeLc57Stationary(a, record.address);
        a.owner.release(record.requestId);
        record.requestId = Rtu::RequestId();
    }
    if (run.state != ActionState::ACTIVE) settleLc57Velocity(record);
}

void serviceLc57DueStops(App& a, uint64_t now) {
    for (auto& record : a.lc57) {
        if (!record.velocity || record.settled || now < record.velocity->velocity.stopDueUs) continue;
        const auto phase = record.velocity->velocity.phase;
        if (phase != LC57::VelocityPhase::OBSERVING && phase != LC57::VelocityPhase::STOPPING) continue;
        const bool hadRequest = record.requestId.owner != nullptr;
        if (hadRequest && !a.owner.result(record.requestId) && phase == LC57::VelocityPhase::OBSERVING)
            a.owner.cancelUnsent(record.requestId, now);
        serviceLc57Velocity(a, record, now);
        if (hadRequest && !record.requestId.owner && !record.settled &&
            record.velocity->velocity.phase == LC57::VelocityPhase::STOPPING)
            serviceLc57Velocity(a, record, now);
    }
}
