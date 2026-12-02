// SPDX-License-Identifier: MIT
// Included by Lc57App.h inside the owner task.

Rtu::BusAdmission admitLc57PositionStep(App& a, const LC57::PreparedMove& work, const HostTiming& timing,
                                       uint64_t now, Rtu::RequestId& id) {
    return admitLc57WireStep(a, work.binding.read.target, work.function, work.reg, work.count, work.value,
        work.bytes, work.length, timing, work.deadlineUs, work.dispatchDeadlineUs, now, id);
}

Probe::Action lc57PositionRefusal(const MotorControlRS::Status& refusal) {
    using MotorControlRS::AxisError;
    using MotorControlRS::Err;
    using MotorControlRS::MoveError;
    if (refusal.detail >= LC57::POSITION_AXIS_ERROR_BASE) {
        switch (static_cast<AxisError>(refusal.detail - LC57::POSITION_AXIS_ERROR_BASE)) {
        case AxisError::MISSING_ORIGIN:
        case AxisError::MISSING_REFERENCE:
        case AxisError::STALE_REFERENCE: return Probe::Action::REFERENCE_NOT_READY;
        case AxisError::LIMIT: return Probe::Action::TARGET_RANGE;
        default: return refusal.code == Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID;
        }
    }
    switch (static_cast<MoveError>(refusal.detail)) {
    case MoveError::READINESS: return Probe::Action::QUALIFICATION_REQUIRED;
    case MoveError::UNRESOLVED_UNITS:
    case MoveError::UNRESOLVED_SIGN:
    case MoveError::UNRESOLVED_BASIS:
    case MoveError::UNRESOLVED_RAMP: return Probe::Action::UNRESOLVED;
    case MoveError::OPERATING_LIMIT: return Probe::Action::OPERATING_LIMIT;
    default: return refusal.code == Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID;
    }
}

Probe::Action admitLc57Position(App& a, uint32_t command, const Lc57ProbeTarget& target,
        const Probe::Lc57PositionCommand& requested, bool programmatic, uint32_t& operation,
        MotorControlRS::Status& refusal) {
    const bool stored = requested.position.setup == MotorControlRS::MoveSetup::USE_STORED;
    if (stored && (requested.common || requested.position.interruption != LC57::PositionInterruption::IGNORE))
        return Probe::Action::UNSUPPORTED;
    HostTiming timing;
    App::Lc57Record* record = nullptr;
    const auto admission = lc57Admission(a, target, timing, record);
    if (admission != Probe::Action::OK) return admission;
    if (!writeResponseConfirmed) {
        refusal = MotorControlRS::Status(MotorControlRS::Err::UNSUPPORTED,
            static_cast<int32_t>(MotorControlRS::MoveError::UNCONFIRMED_RESPONSE), "LC57BK position needs attributable control replies");
        return Probe::Action::TIMING_UNQUALIFIED;
    }
    if (!lc57StopSlot(a, target.target.address)) return Probe::Action::RESULTS_FULL;
    const uint64_t budget = static_cast<uint64_t>(a.options.moveTimeoutMs) * 1000;
    const uint64_t now = uart.sample();
    if (now > UINT64_MAX - budget) return Probe::Action::INVALID;
    auto prerequisites = requested.facts;
    const auto binding = lc57ActionBinding(target);
    if (!LC57::sameReadBinding(prerequisites.binding.read, binding.read) ||
        prerequisites.binding.coordinateGeneration != binding.coordinateGeneration) {
        refusal = MotorControlRS::Status(MotorControlRS::Err::INVALID_CONFIG,
            static_cast<int32_t>(MotorControlRS::MoveError::STALE_CONFIGURATION), "LC57BK position facts do not match the target");
        return Probe::Action::INVALID;
    }
    const auto* facts = lc57Facts(a, target.target.address);
    prerequisites.qualification = facts ? facts->qualification : LC57::ReadQualification();
    prerequisites.qualification.binding = binding.read;
    if (!prerequisites.maximumAgeUs || (a.observationAgeUs() && a.observationAgeUs() < prerequisites.maximumAgeUs))
        prerequisites.maximumAgeUs = a.observationAgeUs();
    auto& result = a.lc57Positions[record - a.lc57];
    result.~Lc57PositionResult();
    new (&result) Probe::Lc57PositionResult();
    if (stored) {
        refusal = LC57::prepareStoredSegment(result.move, static_cast<LC57::SegmentIndex>(requested.position.segment.segment),
            requested.position.completion, prerequisites, a.nextOperationId, requested.options, now, now + budget);
    } else refusal = requested.common ?
        LC57::prepareMove(result.move, requested.position, requested.move, requested.axis,
            requested.referenceKnown ? &requested.reference : nullptr, prerequisites,
            a.nextOperationId, requested.options, now, now + budget) :
        LC57::prepareNativeMove(result.move, requested.position, prerequisites,
            a.nextOperationId, requested.options, now, now + budget);
    if (!refusal) return lc57PositionRefusal(refusal);
    LC57::PreparedMove work;
    refusal = LC57::nextMove(result.move, now, work);
    if (!refusal) return lc57PositionRefusal(refusal);
    Rtu::RequestId id;
    const auto sent = admissionResult(admitLc57PositionStep(a, work, timing, now, id));
    if (sent != Probe::Action::OK) return sent;
    bindLc57Record(a, *record, target, command, programmatic, result.move.deadlineUs, id, operation);
    record->position = &result;
    return Probe::Action::OK;
}

Probe::Action startLc57Position(void* context, uint32_t command, uint8_t address,
        const Probe::Lc57PositionCommand& requested, uint32_t& operation, MotorControlRS::Status& refusal) {
    if (!address || address > 247) return Probe::Action::INVALID;
    App& a = *static_cast<App*>(context);
    const auto target = lc57Target(a, address);
    auto bound = requested;
    bound.facts.binding = lc57ActionBinding(target);
    if (bound.common) {
        bound.axis.target = target.target;
        bound.axis.generation = target.coordinateGeneration;
        bound.move.position.configurationGeneration = bound.axis.generation;
    }
    return admitLc57Position(a, command, target, bound, false, operation, refusal);
}

void serviceLc57Position(App& a, App::Lc57Record& record, uint64_t now) {
    using MotorControlRS::ActionExecution;
    using MotorControlRS::ActionOutcome;
    using MotorControlRS::ActionState;
    auto& result = *record.position;
    auto& move = result.move;
    result.stale = !currentLc57(a, record);
    LC57::ActionResponse response;
    response.configurationGeneration = move.binding.read.configurationGeneration;
    response.coordinateGeneration = move.binding.coordinateGeneration;
    response.cancelContinuation = result.stale || record.cancelRequested;
    auto& event = response.wire.transport;
    event.target = move.binding.read.target;
    event.operationId = record.operationId;
    event.step = move.step;
    const auto cancellation = result.stale ? Rtu::Cancellation::GENERATION : Rtu::Cancellation::REQUEST;
    const Rtu::Completion* completion = nullptr;
    if (record.requestId.owner) {
        completion = a.owner.result(record.requestId);
        if (!completion) return;
        event = discoveryEvent(*completion, record.operationId);
        event.step = move.step;
        result.ownerOutcome = completion->outcome;
        result.reason = completion->transport.reason;
        result.cancellation = completion->cancellation;
        response.wire.txComplete = completion->transport.txComplete;
        response.wire.responseConfirmed = event.qualified && response.wire.txComplete &&
            (completion->expected.function != 6 || writeResponseConfirmed);
        if (response.cancelContinuation && result.cancellation == Rtu::Cancellation::NONE) result.cancellation = cancellation;
        if (!response.cancelContinuation && event.kind != ReadEventKind::FRAME) {
            if (completion->transport.reason == Rtu::Reason::REQUEST_DEADLINE ||
                completion->outcome == Rtu::Outcome::DISPATCH_EXPIRED ||
                completion->outcome == Rtu::Outcome::QUEUE_EXPIRED) event.kind = ReadEventKind::DEADLINE;
            else if (a.owner.needsRecovery() && event.kind == ReadEventKind::CANCEL)
                event.kind = ReadEventKind::TRANSPORT_FAILURE;
        }
    } else if (response.cancelContinuation) {
        event.kind = ReadEventKind::CANCEL;
        result.ownerOutcome = Rtu::Outcome::CANCELLED;
        result.reason = Rtu::Reason::NONE;
        result.cancellation = cancellation;
    } else if (now >= move.deadlineUs) {
        event.kind = ReadEventKind::DEADLINE;
        result.ownerOutcome = Rtu::Outcome::QUEUE_EXPIRED;
        result.reason = Rtu::Reason::REQUEST_DEADLINE;
    } else {
        event.kind = ReadEventKind::TRANSPORT_FAILURE;
        result.ownerOutcome = Rtu::Outcome::TRANSPORT;
        result.reason = Rtu::Reason::NONE;
        HostTiming timing;
        LC57::PreparedMove work;
        if (!a.owner.needsRecovery() && hostTiming(record.serialTuple, timing, record.profile)) {
            if (now < move.eligibleUs) return;
            const auto prepared = LC57::nextMove(move, now, work);
            if (prepared) {
                const auto admitted = admitLc57PositionStep(a, work, timing, now, record.requestId);
                // Queue pressure may delay an unsent step, never a transmitted one.
                if (admitted == Rtu::BusAdmission::ACCEPTED || admitted == Rtu::BusAdmission::QUEUE_FULL ||
                    admitted == Rtu::BusAdmission::RESULTS_FULL) return;
                if (admitted == Rtu::BusAdmission::EXPIRED) event.kind = ReadEventKind::DEADLINE;
            } else if (prepared.detail == static_cast<int32_t>(MotorControlRS::MoveError::DEADLINE_EXPIRED)) {
                event.kind = ReadEventKind::DEADLINE;
            }
        }
        if (event.kind == ReadEventKind::DEADLINE) {
            result.ownerOutcome = Rtu::Outcome::DISPATCH_EXPIRED;
            result.reason = Rtu::Reason::REQUEST_DEADLINE;
        }
    }
    const auto consumed = LC57::advanceMove(move, response, now);
    if (!consumed) {
        // Keep uncertainty even if an accepted write's event envelope fails its checks.
        if (completion && (event.txAccepted || event.executionUnknown)) {
            const auto& expected = completion->expected;
            LC57::MoveStepObservation* evidence = nullptr;
            if (expected.function == 0x10) {
                move.setupExecution = ActionExecution::UNKNOWN;
                evidence = &move.stagingEvidence;
            } else if (expected.function == 6 && expected.value) {
                move.execution = ActionExecution::UNKNOWN;
                evidence = &move.triggerEvidence;
            } else if (expected.function == 6) {
                move.clearExecution = ActionExecution::UNKNOWN;
                evidence = &move.clearEvidence;
            }
            if (evidence) {
                evidence->step = move.step;
                evidence->function = expected.function;
                evidence->count = expected.count;
                retainUncertainLc57Write(evidence->evidence, *completion, event, consumed);
            }
        }
        move.status = consumed;
        move.state = ActionState::FAILED;
        move.outcome = ActionOutcome::REPLY_ERROR;
    }
    if (completion) {
        if (completion->expected.function == 6 && completion->expected.value && (event.txAccepted || event.executionUnknown))
            revokeLc57Stationary(a, record.address);
        a.owner.release(record.requestId);
        record.requestId = Rtu::RequestId();
    }
    if (move.state != ActionState::ACTIVE) {
        if (move.command.setup == MotorControlRS::MoveSetup::USE_STORED && !result.settledStopId &&
            move.completion == LC57::PositionCompletion::UNOBSERVED &&
            (move.execution == ActionExecution::ACKNOWLEDGED || move.execution == ActionExecution::UNKNOWN))
            result.stopRequired = true;
        record.settled = true;
        record.axisReserved = result.stopRequired;
    }
}
