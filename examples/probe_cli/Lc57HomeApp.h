// SPDX-License-Identifier: MIT
// Included by Lc57App.h inside the owner task.

Probe::Action admitLc57Home(App& a, uint32_t command, const Lc57ProbeTarget& target,
        const Probe::Lc57HomeCommand& requested, bool programmatic, uint32_t& operation,
        MotorControlRS::Status& refusal) {
    HostTiming timing;
    App::Lc57Record* record = nullptr;
    const auto admitted = lc57Admission(a, target, timing, record);
    if (admitted != Probe::Action::OK) return admitted;
    if (!writeResponseConfirmed) return Probe::Action::TIMING_UNQUALIFIED;
    if (!lc57StopSlot(a, target.target.address)) return Probe::Action::RESULTS_FULL;
    if (target.coordinateGeneration == UINT32_MAX) return Probe::Action::IDS_EXHAUSTED;
    const auto binding = lc57ActionBinding(target);
    auto facts = requested.facts;
    auto& setup = facts.settings;
    if (!LC57::sameReadBinding(setup.binding.read, binding.read) ||
        setup.binding.coordinateGeneration != binding.coordinateGeneration) return Probe::Action::INVALID;
    const auto* declared = lc57Facts(a, target.target.address);
    setup.qualification = declared ? declared->qualification : LC57::ReadQualification();
    setup.qualification.binding = binding.read;
    if (!setup.maximumAgeUs || (a.observationAgeUs() && a.observationAgeUs() < setup.maximumAgeUs))
        setup.maximumAgeUs = a.observationAgeUs();

    const uint64_t now = uart.sample();
    constexpr uint64_t preparationBudget = (LC57::SETTINGS_MAX_STEPS + 4) * uint64_t(REQUEST_US);
    constexpr uint32_t maximumDocumentedUs = UINT16_MAX * 1000u;
    const uint32_t requestedUs = requested.home.observationLimitUs;
    const uint64_t budget = preparationBudget + (requestedUs < maximumDocumentedUs ? requestedUs : maximumDocumentedUs);
    if (now > UINT64_MAX - budget) return Probe::Action::INVALID;
    auto& result = a.lc57Homes[record - a.lc57];
    result = Probe::Lc57HomeResult();
    refusal = LC57::prepareHome(result.home, requested.home, facts, a.nextOperationId, now, now + budget);
    if (!refusal) return lc57PositionRefusal(refusal);
    LC57::PreparedHome work;
    refusal = LC57::nextHome(result.home, now, work);
    if (!refusal) return lc57PositionRefusal(refusal);
    Rtu::RequestId id;
    const auto sent = admissionResult(admitLc57SettingsStep(a, work, timing, now, id));
    if (sent != Probe::Action::OK) return sent;
    bindLc57Record(a, *record, target, command, programmatic, result.home.deadlineUs, id, operation);
    record->home = &result;
    result.coordinateGenerationAfter = target.coordinateGeneration;
    result.configurationGenerationAfter = target.configurationGeneration;
    return Probe::Action::OK;
}

Probe::Action startLc57Home(void* context, uint32_t command, uint8_t address, const Probe::Lc57HomeCommand& requested,
        uint32_t& operation, MotorControlRS::Status& refusal) {
    if (!address || address > 247) return Probe::Action::INVALID;
    App& a = *static_cast<App*>(context);
    const auto target = lc57Target(a, address);
    auto bound = requested;
    bound.facts.settings.binding = lc57ActionBinding(target);
    return admitLc57Home(a, command, target, bound, false, operation, refusal);
}

void invalidateLc57HomeCoordinate(App& a, App::Lc57Record& record) {
    auto& result = *record.home;
    if (result.coordinateInvalidated) return;
    auto generation = lc57Coordinate(a, record.address);
    if (generation != UINT32_MAX) ++generation;
    a.lc57Coordinates[record.address] = generation;
    record.coordinateGeneration = result.coordinateGenerationAfter = generation;
    result.coordinateInvalidated = true;
    revokeLc57Stationary(a, record.address);
}

void serviceLc57Home(App& a, App::Lc57Record& record, uint64_t now) {
    using MotorControlRS::ActionExecution;
    using MotorControlRS::ActionState;
    auto& result = *record.home;
    auto& home = result.home;
    LC57::ActionResponse response;
    const Rtu::Completion* completion = nullptr;
    const auto next = [&](LC57::PreparedHome& work) { return LC57::nextHome(home, now, work); };
    if (!lc57SettingsEvent(a, record, result, home.prerequisites.settings.binding, home.step, now, home.eligibleUs,
            next, response, completion)) return;
    const auto& event = response.wire.transport;
    const auto consumed = LC57::advanceHome(home, response, now);
    if (!consumed) {
        if (completion && completion->expected.function != 3 && (event.txAccepted || event.executionUnknown)) {
            if (completion->expected.first == 0x2402) {
                retainUncertainLc57Write(home.triggerEvidence, *completion, event, consumed);
                home.execution = ActionExecution::UNKNOWN;
                home.needsStop = home.coordinateMayHaveChanged = true;
            } else retainUncertainLc57Write(home.settings.writeEvidence, *completion, event, consumed);
        }
        home.status = consumed;
        home.state = ActionState::FAILED;
        home.outcome = MotorControlRS::ActionOutcome::REPLY_ERROR;
    }
    if (home.coordinateMayHaveChanged) invalidateLc57HomeCoordinate(a, record);
    if (completion) {
        a.owner.release(record.requestId);
        record.requestId = Rtu::RequestId();
    }
    if (home.state == ActionState::ACTIVE) return;
    if (home.state == ActionState::FAILED && home.command.completion != LC57::HomeCompletion::STAGE_ONLY)
        invalidateLc57HomeCoordinate(a, record);
    invalidateLc57AfterSettings(a, record.address, home.settings);
    result.configurationGenerationAfter = lc57Generation(a, record.address);
    result.stopRequired = home.needsStop && !result.settledStopId;
    record.settled = true;
    record.axisReserved = result.stopRequired;
}
