// SPDX-License-Identifier: MIT
// LC57BK probe admission and retained results in the standalone owner task.
App::Lc57Record* lc57Record(App& a, uint32_t operation) {
    for (auto& record : a.lc57) if (record.operationId == operation) return &record;
    return nullptr;
}

Lc57ProbeTarget lc57Target(const App& a, uint8_t address) {
    Lc57ProbeTarget value;
    value.target.id = value.target.address = address;
    value.target.generation = a.bindingGeneration;
    value.tuple = a.serial.active;
    value.serialGeneration = a.serial.generation;
    // The read-only profile has no settings writer or established coordinate system.
    // Its configuration expires with the endpoint binding.
    value.configurationGeneration = a.bindingGeneration;
    return value;
}

Probe::Action admitLc57Probe(App& a, uint32_t command, const Lc57ProbeTarget& target,
                             bool programmatic, uint32_t& operation) {
    using MotorControlRS::DriveProfile;
    if (!platformReady || !a.serial.activeKnown) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned() ||
        a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (!a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    const uint8_t address = target.target.address;
    if (!address || address > 247 || target.target.id != address || target.target.generation != a.bindingGeneration ||
        target.configurationGeneration != a.bindingGeneration ||
        target.serialGeneration != a.serial.generation || !sameTuple(target.tuple, a.serial.active))
        return Probe::Action::INVALID;
    HostTiming timing;
    if (!hostTiming(target.tuple, timing, DriveProfile::LICHUAN_LC57BK)) return Probe::Action::UNSUPPORTED;
    if (a.owner.commissioningOwned() || a.discovery.owned || groupSequencing(a)) return Probe::Action::BUSY;
    if (axisReserved(a, address)) return Probe::Action::AXIS_CONFLICT;
    for (const auto& ess : a.records)
        if (ess.operationId && !terminal(a, ess) && (ess.address == address || ess.broadcastFrame))
            return Probe::Action::AXIS_CONFLICT;
    auto* record = lc57Record(a, 0);
    if (!record) return Probe::Action::RESULTS_FULL;
    const uint64_t now = uart.sample();
    if (now > UINT64_MAX - REQUEST_US) return Probe::Action::INVALID;
    LC57::PreparedProbe prepared;
    if (!MotorControlRS::prepareProbe(prepared, DriveProfile::LICHUAN_LC57BK, target.target,
            a.nextOperationId, now, now + REQUEST_US, communicationTuple(target.tuple)))
        return Probe::Action::INVALID;
    Rtu::BusRequest request;
    request.producer = 1;
    request.expected.profile = prepared.profile;
    request.expected.target = target.target.id;
    request.expected.targetGeneration = target.target.generation;
    request.expected.address = address;
    request.expected.function = 3;
    request.expected.first = 0x0010;
    request.expected.count = 1;
    request.validator = Rtu::lc57Validator();
    request.wire.bytes = prepared.bytes;
    request.wire.length = prepared.length;
    request.wire.replyLength = 7;
    request.wire.replyGapUs = timing.replyGapUs;
    request.wire.responseTimeoutUs = timing.responseTimeoutUs;
    request.wire.deadlineUs = prepared.deadlineUs;
    Rtu::RequestId id;
    const auto admission = admissionResult(a.owner.admit(request, now, id));
    if (admission != Probe::Action::OK) return admission;
    record->profile = prepared.profile;
    record->operationId = a.nextOperationId++;
    record->commandId = command;
    record->bind(target.target, target.configurationGeneration, 0);
    record->serialTuple = target.tuple;
    record->serialGeneration = target.serialGeneration;
    record->axisReserved = true;
    record->deadlineUs = prepared.deadlineUs;
    record->requestId = id;
    record->prepared = prepared;
    record->programmatic = programmatic;
    operation = a.latestOperationId = record->operationId;
    return Probe::Action::OK;
}

Probe::Action startLc57Probe(void* context, uint32_t command, uint8_t address, uint32_t& operation) {
    App& a = *static_cast<App*>(context);
    return admitLc57Probe(a, command, lc57Target(a, address), false, operation);
}

bool currentLc57(const App& a, const App::Lc57Record& r) {
    return a.serial.activeKnown && a.serial.generation == r.serialGeneration &&
        r.bindingGeneration == a.bindingGeneration && r.configurationGeneration == a.bindingGeneration &&
        sameTuple(a.serial.active, r.serialTuple);
}

void serviceLc57(App& a, uint64_t now) {
    for (auto& r : a.lc57) {
        if (!r.operationId || r.settled) continue;
        const auto* completion = a.owner.result(r.requestId);
        if (!completion) continue;
        const auto event = discoveryEvent(*completion, r.operationId);
        auto& result = r.result;
        result.outcome = completion->outcome;
        result.reason = completion->transport.reason;
        result.cancellation = completion->cancellation;
        if (result.cancellation == Rtu::Cancellation::NONE && r.cancelRequested)
            result.cancellation = Rtu::Cancellation::REQUEST;
        result.stale = !currentLc57(a, r);
        const auto checked = LC57::checkProbe(r.prepared, event, now, result.observation);
        if (!checked) {
            result.observation.target = r.prepared.target;
            result.observation.operationId = r.operationId;
            result.observation.activeSerial = r.prepared.activeSerial;
            result.observation.status = checked;
            result.observation.provenance.status = checked;
            result.observation.provenance.txAccepted = event.txAccepted;
            result.observation.provenance.executionUnknown = event.txAccepted != 0;
            if (event.txAccepted) result.observation.execution = MotorControlRS::ActionExecution::UNKNOWN;
            result.observation.outcome = MotorControlRS::ProbeOutcome::MISMATCH;
        } else if (event.kind == ReadEventKind::TRANSPORT_FAILURE)
            result.observation.outcome = probeTransportOutcome(*completion);
        r.settled = true;
        r.axisReserved = false;
        if (checked && !result.stale && event.txAccepted && r.operationId > a.lc57Cache.operationId) {
            a.lc57Cache.operationId = r.operationId;
            a.lc57Cache.address = r.address;
            a.lc57Cache.serialGeneration = r.serialGeneration;
            a.lc57Cache.bindingGeneration = r.prepared.target.generation;
            a.lc57Cache.responsive = result.observation.confidence == MotorControlRS::ProbeConfidence::RESPONDER_ONLY;
        }
    }
}
