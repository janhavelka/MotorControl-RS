// SPDX-License-Identifier: MIT
// Included by Lc57App.h inside the owner task.

Rtu::BusAdmission admitLc57SettingsStep(App& a, const LC57::PreparedSettings& work, const HostTiming& timing,
                                       uint64_t now, Rtu::RequestId& id) {
    return admitLc57WireStep(a, work.binding.read.target, work.function, work.reg, work.count, work.value,
        work.bytes, work.length, timing, work.deadlineUs, work.deadlineUs, now, id, false, LC57::SingleWrite::SETTING);
}

Probe::Action admitLc57Settings(App& a, uint32_t command, const Lc57ProbeTarget& target,
        const Probe::Lc57SettingsCommand& requested, bool programmatic, uint32_t& operation,
        MotorControlRS::Status& refusal) {
    HostTiming timing;
    App::Lc57Record* record = nullptr;
    const auto admitted = lc57Admission(a, target, timing, record);
    if (admitted != Probe::Action::OK) return admitted;
    if (!lc57StopSlot(a, target.target.address)) return Probe::Action::RESULTS_FULL;
    if (!writeResponseConfirmed) return Probe::Action::TIMING_UNQUALIFIED;
    const auto binding = lc57ActionBinding(target);
    auto prerequisites = requested.facts;
    if (!LC57::sameReadBinding(prerequisites.binding.read, binding.read) ||
        prerequisites.binding.coordinateGeneration != binding.coordinateGeneration)
        return Probe::Action::INVALID;
    const auto* facts = lc57Facts(a, target.target.address);
    prerequisites.qualification = facts ? facts->qualification : LC57::ReadQualification();
    prerequisites.qualification.binding = binding.read;
    if (!prerequisites.maximumAgeUs || (a.observationAgeUs() && a.observationAgeUs() < prerequisites.maximumAgeUs))
        prerequisites.maximumAgeUs = a.observationAgeUs();
    const uint64_t now = uart.sample();
    constexpr uint64_t budget = LC57::SETTINGS_MAX_STEPS * uint64_t(REQUEST_US);
    if (now > UINT64_MAX - budget) return Probe::Action::INVALID;
    auto& result = a.lc57Settings[record - a.lc57];
    result = Probe::Lc57SettingsResult();
    switch (requested.kind) {
    case Probe::Lc57SettingsKind::SEGMENT:
        refusal = LC57::prepareSegmentSettings(result.settings, requested.segment, prerequisites,
                                               a.nextOperationId, now, now + budget);
        break;
    case Probe::Lc57SettingsKind::SEGMENT_INPUT:
        refusal = LC57::prepareSegmentInputSettings(result.settings, requested.terminal,
            requested.function, requested.expectedPrevious, prerequisites, a.nextOperationId, now, now + budget);
        break;
    default: return Probe::Action::INVALID;
    }
    if (!refusal) return lc57PositionRefusal(refusal);
    LC57::PreparedSettings work;
    refusal = LC57::nextSettings(result.settings, now, work);
    if (!refusal) return lc57PositionRefusal(refusal);
    Rtu::RequestId id;
    const auto sent = admissionResult(admitLc57SettingsStep(a, work, timing, now, id));
    if (sent != Probe::Action::OK) return sent;
    bindLc57Record(a, *record, target, command, programmatic, result.settings.deadlineUs, id, operation);
    record->settings = &result;
    return Probe::Action::OK;
}

Probe::Action startLc57Settings(void* context, uint32_t command, uint8_t address,
        const Probe::Lc57SettingsCommand& requested, uint32_t& operation, MotorControlRS::Status& refusal) {
    if (!address || address > 247) return Probe::Action::INVALID;
    App& a = *static_cast<App*>(context);
    const auto target = lc57Target(a, address);
    auto bound = requested;
    bound.facts.binding = lc57ActionBinding(target);
    return admitLc57Settings(a, command, target, bound, false, operation, refusal);
}

void serviceLc57Settings(App& a, App::Lc57Record& record, uint64_t now) {
    using MotorControlRS::ActionState;
    auto& result = *record.settings;
    auto& settings = result.settings;
    result.stale = !currentLc57(a, record);
    LC57::ActionResponse response;
    response.configurationGeneration = settings.prerequisites.binding.read.configurationGeneration;
    response.coordinateGeneration = settings.prerequisites.binding.coordinateGeneration;
    response.cancelContinuation = result.stale || record.cancelRequested;
    auto& event = response.wire.transport;
    event.target = settings.prerequisites.binding.read.target;
    event.operationId = record.operationId;
    event.step = settings.step;
    const auto* completion = record.requestId.owner ? a.owner.result(record.requestId) : nullptr;
    if (record.requestId.owner && !completion) return;
    if (completion) {
        event = discoveryEvent(*completion, record.operationId);
        event.step = settings.step;
        result.ownerOutcome = completion->outcome;
        result.reason = completion->transport.reason;
        result.cancellation = completion->cancellation;
        response.wire.txComplete = completion->transport.txComplete;
        response.wire.responseConfirmed = event.qualified && response.wire.txComplete &&
            (completion->expected.function != 6 || writeResponseConfirmed);
        if (!response.cancelContinuation && (completion->outcome == Rtu::Outcome::QUEUE_EXPIRED ||
            completion->outcome == Rtu::Outcome::DISPATCH_EXPIRED ||
            completion->transport.reason == Rtu::Reason::REQUEST_DEADLINE)) event.kind = ReadEventKind::DEADLINE;
    } else if (response.cancelContinuation) {
        event.kind = ReadEventKind::CANCEL;
        result.ownerOutcome = Rtu::Outcome::CANCELLED;
    } else {
        HostTiming timing;
        LC57::PreparedSettings work;
        const auto prepared = LC57::nextSettings(settings, now, work);
        event.kind = ReadEventKind::TRANSPORT_FAILURE;
        if (prepared && !a.owner.needsRecovery() && hostTiming(record.serialTuple, timing, record.profile)) {
            const auto admitted = admitLc57SettingsStep(a, work, timing, now, record.requestId);
            if (admitted == Rtu::BusAdmission::ACCEPTED || admitted == Rtu::BusAdmission::QUEUE_FULL ||
                admitted == Rtu::BusAdmission::RESULTS_FULL) return;
            if (admitted == Rtu::BusAdmission::EXPIRED) event.kind = ReadEventKind::DEADLINE;
        } else if (!prepared && prepared.detail == static_cast<int32_t>(MotorControlRS::MoveError::DEADLINE_EXPIRED)) {
            event.kind = ReadEventKind::DEADLINE;
        }
        result.ownerOutcome = event.kind == ReadEventKind::DEADLINE ? Rtu::Outcome::DISPATCH_EXPIRED : Rtu::Outcome::TRANSPORT;
        result.reason = event.kind == ReadEventKind::DEADLINE ? Rtu::Reason::REQUEST_DEADLINE : Rtu::Reason::NONE;
    }
    if (response.cancelContinuation && result.cancellation == Rtu::Cancellation::NONE)
        result.cancellation = result.stale ? Rtu::Cancellation::GENERATION : Rtu::Cancellation::REQUEST;
    const auto consumed = LC57::advanceSettings(settings, response, now);
    if (!consumed) {
        if (completion && completion->expected.function != 3 && (event.txAccepted || event.executionUnknown))
            retainUncertainLc57Write(settings.writeEvidence, *completion, event, consumed);
        settings.status = consumed;
        settings.state = ActionState::FAILED;
        settings.outcome = MotorControlRS::ActionOutcome::REPLY_ERROR;
    }
    if (completion) {
        a.owner.release(record.requestId);
        record.requestId = Rtu::RequestId();
    }
    if (settings.state == ActionState::ACTIVE) return;
    const auto execution = settings.writeEvidence.execution;
    if (execution == MotorControlRS::ActionExecution::ACKNOWLEDGED ||
        execution == MotorControlRS::ActionExecution::UNKNOWN) {
        if (auto* facts = lc57Facts(a, record.address)) invalidateLc57Facts(a, *facts);
        else if (lc57Generation(a, record.address) != UINT32_MAX)
            a.lc57Generations[record.address] = lc57Generation(a, record.address) + 1;
    }
    result.configurationGenerationAfter = lc57Generation(a, record.address);
    record.settled = true;
    record.axisReserved = false;
}
