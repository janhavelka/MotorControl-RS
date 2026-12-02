// SPDX-License-Identifier: MIT
// Included by Lc57App.h inside the owner task.

App::Lc57Record* lc57MotionRecord(App& a, uint8_t address) {
    for (auto& record : a.lc57)
        if (record.axisReserved && record.address == address && (record.velocity || record.position || record.home)) return &record;
    return nullptr;
}

bool lc57PauseAllowed(const App& a, const App::Lc57Record* motion) {
    if (!motion || !motion->position || motion->settled || motion->position->stopRequired) return false;
    const auto& move = motion->position->move;
    return move.execution == MotorControlRS::ActionExecution::ACKNOWLEDGED ||
        (move.phase == LC57::MovePhase::START && a.owner.txAccepted(motion->requestId));
}

LC57::JogOwnership lc57JogOwnership(const App::Lc57Record* motion) {
    if (!motion || !motion->velocity) return LC57::JogOwnership();
    const auto& velocity = motion->velocity->velocity;
    auto witness = LC57::ownedJog(velocity);
    if (motion->velocity->normalStopMayHaveTransmitted ||
        (velocity.phase == LC57::VelocityPhase::STOPPING && motion->requestId.owner))
        witness.stopMayHaveTransmitted = true;
    return witness;
}

Probe::Action admitLc57Action(App& a, uint32_t command, const Lc57ProbeTarget& target,
        const Probe::Lc57ActionCommand& requested, bool programmatic, uint32_t& operation) {
    using MotorControlRS::ActionKind;
    using MotorControlRS::Err;
    using MotorControlRS::StopBehavior;
    using MotorControlRS::DeviceQueue;
    const bool pause = requested.nativeAction == LC57::NativeActionKind::PAUSE;
    if (!pause && requested.nativeAction != LC57::NativeActionKind::COMMON) return Probe::Action::UNSUPPORTED;
    const bool stop = !pause && requested.kind == ActionKind::STOP;
    const bool normal = stop && requested.stop.behavior == StopBehavior::PROFILE_NORMAL;
    const bool reset = !pause && requested.kind == ActionKind::CLEAR_ALARM;
    const bool clear = !pause && requested.kind == ActionKind::CLEAR_POSITION;
    if (!pause && !stop && !reset && !clear) return Probe::Action::UNSUPPORTED;
    if ((!reset && requested.allowEnableChange) || (!stop && (requested.stop.behavior != StopBehavior::UNSPECIFIED ||
         requested.stop.deviceQueue != DeviceQueue::UNSPECIFIED || requested.stop.customDeceleration)))
        return Probe::Action::INVALID;
    HostTiming timing;
    App::Lc57Record* record = nullptr;
    auto* motion = lc57MotionRecord(a, target.target.address);
    if (pause && (!lc57PauseAllowed(a, motion) || !writeResponseConfirmed)) return Probe::Action::UNSUPPORTED;
    if (stop && motion && motion->velocity && motion->velocity->velocity.storedSegmentSpeed &&
        !motion->settled && motion->velocity->velocity.phase == LC57::VelocityPhase::STOPPING &&
        a.owner.txAccepted(motion->requestId)) return Probe::Action::BUSY;
    const auto witness = normal ? lc57JogOwnership(motion) : LC57::JogOwnership();
    if (normal && (!witness.mayBeActive || witness.stopMayHaveTransmitted)) return Probe::Action::UNSUPPORTED;
    const auto admission = lc57Admission(a, target, timing, record, stop, pause);
    if (admission != Probe::Action::OK) return admission;
    if (!stop && !lc57StopSlot(a, target.target.address)) return Probe::Action::RESULTS_FULL;
    if (clear && target.coordinateGeneration == UINT32_MAX)
        return Probe::Action::IDS_EXHAUSTED;
    const uint64_t budget = reset ? LC57::ACTION_MAX_STEPS * uint64_t(REQUEST_US) :
        stop ? 2 * uint64_t(REQUEST_US) : REQUEST_US;
    const uint64_t now = uart.sample();
    if (now > UINT64_MAX - budget) return Probe::Action::INVALID;
    const auto binding = lc57ActionBinding(target);
    const auto* facts = lc57Facts(a, target.target.address);
    auto& action = record->action.action;
    const auto prepared = pause ? LC57::preparePause(action, binding, a.nextOperationId, now, now + budget) :
        normal ? LC57::prepareJogStop(action, binding, a.nextOperationId, requested.stop, witness, now, now + budget) :
        stop ?
        LC57::prepareStop(action, binding, a.nextOperationId, requested.stop, now, now + budget) :
        reset ? LC57::prepareAlarmReset(action, binding, a.nextOperationId, requested.allowEnableChange,
                now, now + budget, facts ? &facts->qualification : nullptr) :
        facts ? LC57::prepareClearPosition(action, binding, a.nextOperationId, facts->qualification,
                now, now + budget, a.observationAgeUs()) :
        MotorControlRS::Status(Err::INVALID_CONFIG, 0, "stationary qualification required");
    if (!prepared) return prepared.code == Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID;
    LC57::PreparedAction work;
    if (!LC57::nextAction(action, now, work)) return Probe::Action::INVALID;
    Rtu::RequestId id;
    const auto sent = admissionResult(admitLc57Step(a, target.target, work.reg, 1, work.bytes,
        work.length, timing, work.deadlineUs, now, id, &work));
    if (sent != Probe::Action::OK) return sent;
    bindLc57Record(a, *record, target, command, programmatic, work.deadlineUs, id, operation);
    record->actionOperation = true;
    record->action.coordinateGenerationAfter = target.coordinateGeneration;
    if (stop && a.discovery.owned) {
        a.discovery.outcome = Probe::DiscoveryOutcome::PREEMPTED;
        a.discovery.cancelRequested = true;
        if (a.discoveryRequest.owner) a.owner.cancelUnsent(a.discoveryRequest, now);
    }
    if (pause) {
        record->action.interruptedOperationId = motion->operationId;
        motion->position->pauseActionId = operation;
        motion->position->stopRequired = true;
        motion->cancelRequested = true;
        a.owner.cancelUnsent(motion->requestId, now);
    }
    if (stop) for (std::size_t i = 0; i < LC57_RECORDS; ++i) {
        auto& interrupted = a.lc57[i];
        if (!interrupted.axisReserved || interrupted.address != record->address) continue;
        if (!record->action.interruptedOperationId || &interrupted == motion)
            record->action.interruptedOperationId = interrupted.operationId;
        if (interrupted.velocity) interrupted.velocity->interruptingStopId = operation;
        else if (interrupted.position) interrupted.position->interruptingStopId = operation;
        else if (interrupted.home) interrupted.home->interruptingStopId = operation;
        else if (interrupted.settings) interrupted.settings->interruptingStopId = operation;
        else if (interrupted.actionOperation) interrupted.action.interruptingStopId = operation;
        else if (interrupted.typed) interrupted.read.interruptingStopId = operation;
        else interrupted.result.interruptingStopId = operation;
        interrupted.cancelRequested = true;
        a.owner.cancelUnsent(interrupted.requestId, now);
    }
    return Probe::Action::OK;
}

Probe::Action startLc57Action(void* context, uint32_t command, uint8_t address,
        const Probe::Lc57ActionCommand& requested, uint32_t& operation) {
    App& a = *static_cast<App*>(context);
    if (!address || address > 247) return Probe::Action::INVALID;
    return admitLc57Action(a, command, lc57Target(a, address), requested, false, operation);
}

void settleLc57Action(App& a, App::Lc57Record& record) {
    auto& result = record.action;
    if (result.action.coordinateMayHaveChanged)
        a.lc57Coordinates[record.address] = lc57Coordinate(a, record.address) + 1;
    result.coordinateGenerationAfter = lc57Coordinate(a, record.address);
    for (const auto& step : result.action.observations) {
        if (!step.write || (!step.txAccepted && !step.executionUnknown)) continue;
        if (auto* facts = lc57Facts(a, record.address)) invalidateLc57Facts(a, *facts);
        else if (lc57Generation(a, record.address) != UINT32_MAX)
            a.lc57Generations[record.address] = lc57Generation(a, record.address) + 1;
        break;
    }
    if (lc57Stop(record)) {
        auto* motion = lc57Record(a, result.interruptedOperationId);
        const auto& stopEvidence = result.action.observations[0];
        if (motion && motion->velocity && result.action.controlWord == 0 &&
            (stopEvidence.txAccepted || stopEvidence.executionUnknown))
            motion->velocity->normalStopMayHaveTransmitted = true;
        const bool acknowledged = result.action.execution == MotorControlRS::ActionExecution::ACKNOWLEDGED;
        if (acknowledged && motion && motion->velocity) {
            motion->velocity->settledStopId = record.operationId;
            motion->velocity->stopRequired = false;
            if (motion->settled) motion->axisReserved = false;
        } else if (acknowledged && motion && motion->position) {
            motion->position->settledStopId = record.operationId;
            motion->position->stopRequired = false;
            if (motion->settled) motion->axisReserved = false;
        } else if (acknowledged && motion && motion->home) {
            motion->home->settledStopId = record.operationId;
            motion->home->stopRequired = false;
            if (motion->settled) motion->axisReserved = false;
        }
    }
    record.settled = true; record.axisReserved = false;
}

void cancelInvalidLc57(App& a, uint64_t now) {
    for (auto& record : a.lc57) {
        if (!record.operationId || record.settled || !record.requestId.owner) continue;
        const bool current = currentLc57(a, record) || (record.velocity && lc57VelocityContinuesAfterRecovery(a, record));
        if (!current || (record.actionOperation &&
            (now >= record.action.action.dispatchDeadlineUs || a.owner.needsRecovery())) ||
            ((record.position || record.settings || record.home) && a.owner.needsRecovery()))
            a.owner.cancelUnsent(record.requestId, now);
    }
}

void serviceLc57Action(App& a, App::Lc57Record& record, uint64_t now) {
    using MotorControlRS::ActionState;
    using MotorControlRS::ActionOutcome;
    auto& result = record.action;
    auto& action = result.action;
    result.stale = !currentLc57(a, record);
    LC57::ActionResponse response;
    response.configurationGeneration = action.binding.read.configurationGeneration;
    response.coordinateGeneration = action.binding.coordinateGeneration;
    response.cancelContinuation = result.stale || record.cancelRequested;
    auto& event = response.wire.transport;
    event.target = action.binding.read.target; event.operationId = record.operationId; event.step = action.step;
    const Rtu::Completion* completion = nullptr;
    if (record.requestId.owner) {
        completion = a.owner.result(record.requestId);
        if (!completion) return;
        event = discoveryEvent(*completion, record.operationId);
        event.step = action.step;
        result.ownerOutcome = completion->outcome;
        result.reason = completion->transport.reason;
        result.cancellation = completion->cancellation;
        response.wire.txComplete = completion->transport.txComplete;
        response.wire.responseConfirmed = event.qualified && response.wire.txComplete &&
            (completion->expected.function != 6 || writeResponseConfirmed);
        if (response.cancelContinuation && result.cancellation == Rtu::Cancellation::NONE)
            result.cancellation = result.stale ? Rtu::Cancellation::GENERATION : Rtu::Cancellation::REQUEST;
        if (!response.cancelContinuation && event.kind != ReadEventKind::FRAME) {
            if (now >= action.dispatchDeadlineUs && (!event.txAccepted ||
                completion->transport.reason == Rtu::Reason::REQUEST_DEADLINE)) event.kind = ReadEventKind::DEADLINE;
            else if (a.owner.needsRecovery() && event.kind == ReadEventKind::CANCEL)
                event.kind = ReadEventKind::TRANSPORT_FAILURE;
        }
    } else if (response.cancelContinuation) {
        event.kind = ReadEventKind::CANCEL;
        result.cancellation = result.stale ? Rtu::Cancellation::GENERATION : Rtu::Cancellation::REQUEST;
    } else if (now >= action.dispatchDeadlineUs) {
        event.kind = ReadEventKind::DEADLINE;
        result.reason = Rtu::Reason::REQUEST_DEADLINE;
    } else {
        HostTiming timing;
        LC57::PreparedAction work;
        if (!a.owner.needsRecovery() && hostTiming(record.serialTuple, timing, record.profile) &&
            LC57::nextAction(action, now, work)) {
            const auto admitted = admitLc57Step(a, event.target, work.reg, 1, work.bytes,
                work.length, timing, work.deadlineUs, now, record.requestId, &work);
            // Only a new, unsent step may wait for ordinary queue capacity.
            if (admitted == Rtu::BusAdmission::ACCEPTED || admitted == Rtu::BusAdmission::QUEUE_FULL ||
                admitted == Rtu::BusAdmission::RESULTS_FULL) return;
        }
        event.kind = ReadEventKind::TRANSPORT_FAILURE;
    }
    const auto consumed = LC57::advanceAction(action, response, now);
    if (!consumed) {
        // A bad event envelope cannot confirm an effect. Accepted bytes on the
        // owner's matched request still invalidate a possibly changed position.
        if (completion && completion->expected.function == 6 && (event.txAccepted || event.executionUnknown)) {
            action.execution = MotorControlRS::ActionExecution::UNKNOWN;
            action.coordinateMayHaveChanged = action.kind == MotorControlRS::ActionKind::CLEAR_POSITION;
            retainUncertainLc57Write(action.observations[action.step], *completion, event, consumed);
        }
        action.state = ActionState::FAILED; action.outcome = ActionOutcome::REPLY_ERROR; action.status = consumed;
    }
    if (record.requestId.owner) {
        a.owner.release(record.requestId);
        record.requestId = Rtu::RequestId();
    }
    if (action.state != ActionState::ACTIVE) settleLc57Action(a, record);
}
