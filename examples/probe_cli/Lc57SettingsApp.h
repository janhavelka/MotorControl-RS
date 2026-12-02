// SPDX-License-Identifier: MIT
// Included by Lc57App.h inside the owner task.

Rtu::BusAdmission admitLc57SettingsStep(App& a, const LC57::PreparedSettings& work, const HostTiming& timing,
                                       uint64_t now, Rtu::RequestId& id, uint64_t lease = 0) {
    return admitLc57WireStep(a, work.binding.read.target, work.function, work.reg, work.count, work.value,
        work.bytes, work.length, timing, work.deadlineUs, work.deadlineUs, now, id, false, work.singleWrite, lease);
}

bool commissioningSettings(Probe::Lc57SettingsKind kind) {
    return kind == Probe::Lc57SettingsKind::ADDRESS || kind == Probe::Lc57SettingsKind::PERSISTENCE;
}

Probe::Action admitLc57Settings(App& a, uint32_t command, const Lc57ProbeTarget& target,
        const Probe::Lc57SettingsCommand& requested, bool programmatic, uint32_t& operation,
        MotorControlRS::Status& refusal) {
    HostTiming timing;
    App::Lc57Record* record = nullptr;
    const auto admitted = lc57Admission(a, target, timing, record);
    if (admitted != Probe::Action::OK) return admitted;
    const bool readOnly = requested.kind == Probe::Lc57SettingsKind::NATIVE && requested.native.readOnly;
    const bool commissioning = commissioningSettings(requested.kind);
    if (!readOnly && !commissioning && !lc57StopSlot(a, target.target.address)) return Probe::Action::RESULTS_FULL;
    if (commissioning && (axisReserved(a) || reading(a) || acting(a) || a.owner.active() || a.owner.pending() ||
                          a.monitorState.settings.enabled || (a.recovery.operationId && !a.recovery.automatic)))
        return Probe::Action::BUSY;
    if (!readOnly && !writeResponseConfirmed) return Probe::Action::TIMING_UNQUALIFIED;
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
    const uint64_t budget = requested.kind == Probe::Lc57SettingsKind::ADDRESS ? requested.addressBudgetUs :
        readOnly ? REQUEST_US : LC57::NATIVE_SETTINGS_MAX_STEPS * uint64_t(REQUEST_US);
    if (!budget || now > UINT64_MAX - budget) return Probe::Action::INVALID;
    auto& result = a.lc57Settings[record - a.lc57];
    result = Probe::Lc57SettingsResult();
    result.kind = requested.kind;
    switch (requested.kind) {
    case Probe::Lc57SettingsKind::SEGMENT:
        refusal = LC57::prepareSegmentSettings(result.settings, requested.segment, prerequisites,
                                               a.nextOperationId, now, now + budget);
        break;
    case Probe::Lc57SettingsKind::SEGMENT_INPUT:
        refusal = LC57::prepareSegmentInputSettings(result.settings, requested.terminal,
            requested.function, requested.expectedPrevious, prerequisites, a.nextOperationId, now, now + budget);
        break;
    case Probe::Lc57SettingsKind::NATIVE:
        refusal = LC57::prepareNativeSetting(result.settings, requested.native, prerequisites,
                                             a.nextOperationId, now, now + budget);
        result.field = requested.native.field;
        break;
    case Probe::Lc57SettingsKind::ADDRESS: {
        const auto& endpoint = requested.addressChange.requested;
        if (!endpoint.read.target.address || endpoint.read.target.address > 247) return Probe::Action::INVALID;
        const auto expected = lc57ActionBinding(lc57Target(a, endpoint.read.target.address));
        if (!LC57::sameReadBinding(endpoint.read, expected.read) || endpoint.coordinateGeneration != expected.coordinateGeneration)
            return Probe::Action::INVALID;
        refusal = LC57::prepareAddressChange(result.settings, requested.addressChange, prerequisites,
                                             a.nextOperationId, now, now + budget);
        result.requestedConfigurationGeneration = endpoint.read.configurationGeneration;
        result.requestedCoordinateGeneration = endpoint.coordinateGeneration;
        break;
    }
    case Probe::Lc57SettingsKind::PERSISTENCE: {
        LC57::PersistenceContext persistence;
        refusal = LC57::preparePersistence(persistence, requested.persistence, prerequisites,
                                            a.nextOperationId, now, now + budget);
        if (refusal) {
            result.settings = persistence.sequence;
            result.backupSource = persistence.request.backupSource;
        }
        break;
    }
    default: return Probe::Action::INVALID;
    }
    if (!refusal) return lc57PositionRefusal(refusal);
    LC57::PreparedSettings work;
    refusal = LC57::nextSettings(result.settings, now, work);
    if (!refusal) return lc57PositionRefusal(refusal);
    if (commissioning && !a.owner.beginCommissioning(now, a.lc57SettingsLease)) return Probe::Action::BUSY;
    Rtu::RequestId id;
    const auto sent = admissionResult(admitLc57SettingsStep(a, work, timing, now, id,
                                                           commissioning ? a.lc57SettingsLease : 0));
    if (sent != Probe::Action::OK) {
        if (commissioning && a.owner.endCommissioning(a.lc57SettingsLease, now)) a.lc57SettingsLease = 0;
        return sent;
    }
    bindLc57Record(a, *record, target, command, programmatic, result.settings.deadlineUs, id, operation);
    record->settings = &result;
    result.coordinateGenerationAfter = target.coordinateGeneration;
    result.configurationGenerationAfter = target.configurationGeneration;
    return Probe::Action::OK;
}

Probe::Action startLc57Settings(void* context, uint32_t command, uint8_t address,
        const Probe::Lc57SettingsCommand& requested, uint32_t& operation, MotorControlRS::Status& refusal) {
    if (!address || address > 247) return Probe::Action::INVALID;
    App& a = *static_cast<App*>(context);
    const auto target = lc57Target(a, address);
    auto bound = requested;
    bound.facts.binding = lc57ActionBinding(target);
    if (requested.kind == Probe::Lc57SettingsKind::ADDRESS) {
        const auto& next = requested.addressChange.requested.read;
        if (next.activeSerial.baud != target.tuple.baud) return Probe::Action::INVALID;
        bound.addressChange.requested = lc57ActionBinding(lc57Target(a, next.target.address));
    }
    return admitLc57Settings(a, command, target, bound, false, operation, refusal);
}

// A settings or home phase yields one owner request and consumes one event.
template<class Result, class Next>
bool lc57SettingsEvent(App& a, App::Lc57Record& record, Result& result, const LC57::ActionBinding& binding,
        uint8_t step, uint64_t now, uint64_t eligibleUs, const Next& next,
        LC57::ActionResponse& response, const Rtu::Completion*& completion, uint64_t lease = 0) {
    result.stale = result.stale || !currentLc57(a, record);
    response.configurationGeneration = binding.read.configurationGeneration;
    response.coordinateGeneration = binding.coordinateGeneration;
    response.cancelContinuation = result.stale || record.cancelRequested;
    auto& event = response.wire.transport;
    event.target = binding.read.target;
    event.operationId = record.operationId;
    event.step = step;
    completion = record.requestId.owner ? a.owner.result(record.requestId) : nullptr;
    if (record.requestId.owner && !completion) return false;
    if (completion) {
        event = discoveryEvent(*completion, record.operationId);
        event.step = step;
        result.ownerOutcome = completion->outcome;
        result.reason = completion->transport.reason;
        result.cancellation = completion->cancellation;
        response.wire.txComplete = completion->transport.txComplete;
        response.wire.responseConfirmed = event.qualified && response.wire.txComplete &&
            (completion->expected.function != 6 || writeResponseConfirmed);
        if (!response.cancelContinuation && event.kind != ReadEventKind::FRAME &&
            (completion->outcome == Rtu::Outcome::QUEUE_EXPIRED || completion->outcome == Rtu::Outcome::DISPATCH_EXPIRED ||
             completion->transport.reason == Rtu::Reason::REQUEST_DEADLINE)) event.kind = ReadEventKind::DEADLINE;
    } else if (response.cancelContinuation) {
        event.kind = ReadEventKind::CANCEL;
        result.ownerOutcome = Rtu::Outcome::CANCELLED;
    } else {
        if (now < eligibleUs && !a.owner.needsRecovery()) return false;
        HostTiming timing;
        LC57::PreparedSettings work;
        const auto prepared = next(work);
        event.kind = ReadEventKind::TRANSPORT_FAILURE;
        if (prepared && !a.owner.needsRecovery() && hostTiming(record.serialTuple, timing, record.profile)) {
            const auto admitted = admitLc57SettingsStep(a, work, timing, now, record.requestId, lease);
            if (admitted == Rtu::BusAdmission::ACCEPTED || admitted == Rtu::BusAdmission::QUEUE_FULL ||
                admitted == Rtu::BusAdmission::RESULTS_FULL) return false;
            if (admitted == Rtu::BusAdmission::EXPIRED) event.kind = ReadEventKind::DEADLINE;
        } else if (!prepared && prepared.detail == static_cast<int32_t>(MotorControlRS::MoveError::DEADLINE_EXPIRED)) {
            event.kind = ReadEventKind::DEADLINE;
        }
        result.ownerOutcome = event.kind == ReadEventKind::DEADLINE ? Rtu::Outcome::DISPATCH_EXPIRED : Rtu::Outcome::TRANSPORT;
        result.reason = event.kind == ReadEventKind::DEADLINE ? Rtu::Reason::REQUEST_DEADLINE : Rtu::Reason::NONE;
    }
    if (response.cancelContinuation && result.cancellation == Rtu::Cancellation::NONE)
        result.cancellation = result.stale ? Rtu::Cancellation::GENERATION : Rtu::Cancellation::REQUEST;
    return true;
}

bool lc57MayHaveWritten(MotorControlRS::ActionExecution execution) {
    return execution == MotorControlRS::ActionExecution::ACKNOWLEDGED ||
        execution == MotorControlRS::ActionExecution::UNKNOWN;
}

void invalidateLc57AfterSettings(App& a, uint8_t address, const LC57::SettingsContext& settings) {
    if (!lc57MayHaveWritten(settings.writeEvidence.execution)) return;
    if (auto* facts = lc57Facts(a, address)) invalidateLc57Facts(a, *facts);
    else if (lc57Generation(a, address) != UINT32_MAX)
        a.lc57Generations[address] = lc57Generation(a, address) + 1;
}

bool currentLc57Settings(const App& a, const App::Lc57Record& record) {
    const auto& result = *record.settings;
    const uint8_t requested = result.settings.readbackBinding.read.target.address;
    return currentLc57(a, record) && (!requested ||
        (result.requestedConfigurationGeneration == lc57Generation(a, requested) &&
         result.requestedCoordinateGeneration == lc57Coordinate(a, requested)));
}

void serviceLc57Settings(App& a, App::Lc57Record& record, uint64_t now) {
    using MotorControlRS::ActionState;
    auto& result = *record.settings;
    auto& settings = result.settings;
    LC57::ActionResponse response;
    const Rtu::Completion* completion = nullptr;
    const auto next = [&](LC57::PreparedSettings& work) { return LC57::nextSettings(settings, now, work); };
    result.stale = result.stale || !currentLc57Settings(a, record);
    const uint8_t requested = settings.readbackBinding.read.target.address;
    const bool checking = requested && settings.phase == LC57::SettingsPhase::READBACK;
    const auto& binding = checking ? settings.readbackBinding : settings.prerequisites.binding;
    const auto eligible = checking ? std::min(settings.readbackEligibleUs, settings.deadlineUs) : now;
    const auto lease = commissioningSettings(result.kind) ? a.lc57SettingsLease : 0;
    if (!lc57SettingsEvent(a, record, result, binding, settings.step, now, eligible,
            next, response, completion, lease)) return;
    const auto& event = response.wire.transport;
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
    invalidateLc57AfterSettings(a, record.address, settings);
    const bool mayHaveWritten = lc57MayHaveWritten(settings.writeEvidence.execution);
    if (settings.coordinateAffecting && mayHaveWritten && lc57Coordinate(a, record.address) != UINT32_MAX)
        a.lc57Coordinates[record.address] = lc57Coordinate(a, record.address) + 1;
    if (requested && requested <= 247) {
        invalidateLc57AfterSettings(a, requested, settings);
        if (mayHaveWritten && lc57Coordinate(a, requested) != UINT32_MAX)
            a.lc57Coordinates[requested] = lc57Coordinate(a, requested) + 1;
        result.requestedConfigurationGeneration = lc57Generation(a, requested);
        result.requestedCoordinateGeneration = lc57Coordinate(a, requested);
    }
    if (result.kind == Probe::Lc57SettingsKind::PERSISTENCE && settings.coordinateAffecting &&
        mayHaveWritten) {
        // The restored address is unknown. Previous LC endpoint and coordinate bindings cannot be reused.
        for (uint8_t address = 1; address <= 247; ++address) {
            if (address == record.address) continue;
            invalidateLc57AfterSettings(a, address, settings);
            if (lc57Coordinate(a, address) != UINT32_MAX) a.lc57Coordinates[address] = lc57Coordinate(a, address) + 1;
        }
    }
    if (mayHaveWritten && (requested || (result.kind == Probe::Lc57SettingsKind::PERSISTENCE && settings.coordinateAffecting)))
        a.lc57Cache = App::Lc57Cache();
    record.configurationGeneration = result.configurationGenerationAfter = lc57Generation(a, record.address);
    record.coordinateGeneration = result.coordinateGenerationAfter = lc57Coordinate(a, record.address);
    record.settled = true;
    record.axisReserved = false;
}
