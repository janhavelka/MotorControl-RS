// SPDX-License-Identifier: MIT
// LC57BK read admission and retained evidence in the standalone owner task.
App::Lc57Record* lc57Record(App& a, uint32_t operation) {
    for (auto& record : a.lc57) if (record.operationId == operation) return &record;
    return nullptr;
}

uint32_t lc57Generation(const App& a, uint8_t address) {
    if (address > 247) return 0;
    const uint32_t generation = a.lc57Generations[address];
    return generation ? generation : 1;
}
uint32_t lc57Coordinate(const App& a, uint8_t address) {
    if (address > 247) return 0;
    return a.lc57Coordinates[address] ? a.lc57Coordinates[address] : 1;
}
// Saturate rather than wrap: a wrapped generation could match an old binding.
// Clear and home admission refuse an exhausted coordinate generation.
uint32_t advanceLc57Coordinate(App& a, uint8_t address) {
    const uint32_t generation = lc57Coordinate(a, address);
    if (address <= 247 && generation != UINT32_MAX) a.lc57Coordinates[address] = generation + 1;
    return lc57Coordinate(a, address);
}

void bindProbeTarget(const App& a, uint8_t address, uint32_t configuration, uint32_t coordinate,
                     ProfileProbeTarget& value) {
    value.target.id = value.target.address = address;
    value.target.generation = a.bindingGeneration;
    value.tuple = a.serial.active;
    value.serialGeneration = a.serial.generation;
    value.configurationGeneration = configuration;
    value.coordinateGeneration = coordinate;
}

Lc57ProbeTarget lc57Target(const App& a, uint8_t address) {
    Lc57ProbeTarget value;
    bindProbeTarget(a, address, lc57Generation(a, address), lc57Coordinate(a, address), value);
    return value;
}

LC57::ReadBinding lc57ReadBinding(const Lc57ProbeTarget& target) {
    LC57::ReadBinding binding;
    binding.target = target.target;
    binding.configurationGeneration = target.configurationGeneration;
    binding.activeSerial = communicationTuple(target.tuple);
    return binding;
}

LC57::ActionBinding lc57ActionBinding(const Lc57ProbeTarget& target) {
    LC57::ActionBinding binding;
    binding.read = lc57ReadBinding(target);
    binding.coordinateGeneration = target.coordinateGeneration;
    return binding;
}

bool matchesLc57Target(const App& a, const Lc57ProbeTarget& target) {
    const uint8_t address = target.target.address;
    return address && address < 248 && target.target.id == address &&
        target.target.generation == a.bindingGeneration && target.configurationGeneration == lc57Generation(a, address) &&
        target.coordinateGeneration == lc57Coordinate(a, address) &&
        target.serialGeneration == a.serial.generation &&
        a.serial.activeKnown && sameTuple(target.tuple, a.serial.active);
}

bool lc57Conflict(const App& a, uint8_t address, bool interruptLc = false, bool interruptTl = false) {
    if (axisReserved(a, address, true, !interruptLc, !interruptTl)) return true;
    const auto* active = a.owner.activeExpectation();
    if (active && (!active->address || active->address == address) &&
        (!interruptLc || active->profile != MotorControlRS::DriveProfile::LICHUAN_LC57BK) &&
        (!interruptTl || active->profile != MotorControlRS::DriveProfile::LICHUAN_TL57)) return true;
    for (const auto& ess : a.records)
        if (ess.operationId && !terminal(a, ess) && (ess.address == address || ess.broadcastFrame)) return true;
    return false;
}

// A Lichuan stop may interrupt a scan only while the original tuple is active.
bool lichuanScanStop(const App& a) {
    return a.discovery.owned && a.discovery.phase != Probe::DiscoveryPhase::INTERLOCK &&
        sameTuple(a.serial.active, a.discovery.originalTuple);
}

bool lc57Operation(const App::Lc57Record& r) {
    return r.actionOperation || r.position || r.velocity || r.settings || r.home;
}

App::Lc57Record* lc57StopSlot(App& a, uint8_t address) {
    App::Lc57Record* available = nullptr;
    std::size_t free = 0, reserved = 0;
    for (std::size_t i = LC57_RECORDS; i < LC57_RECORDS + Probe::LC57_STOP_OPERATIONS; ++i) {
        auto& r = a.lc57[i];
        if (r.operationId && r.address == address) return nullptr;
        if (!r.operationId) { ++free; available = &r; }
    }
    for (std::size_t i = 0; i < LC57_RECORDS; ++i) {
        const auto& r = a.lc57[i];
        if (!r.axisReserved || r.address == address) continue;
        if (!lc57Operation(r)) continue;
        bool counted = false;
        for (std::size_t j = 0; j < i; ++j) {
            const auto& other = a.lc57[j];
            if (other.address == r.address && other.axisReserved && lc57Operation(other)) counted = true;
        }
        if (counted) continue;
        bool hasStop = false;
        for (std::size_t j = LC57_RECORDS; j < LC57_RECORDS + Probe::LC57_STOP_OPERATIONS; ++j)
            if (a.lc57[j].operationId && a.lc57[j].address == r.address) hasStop = true;
        if (!hasStop) ++reserved;
    }
    return free > reserved ? available : nullptr;
}

Probe::Action profileAdmission(App& a, const ProfileProbeTarget& target, bool current,
        MotorControlRS::DriveProfile profile, HostTiming& timing, bool urgent = false, bool interruptLc = false) {
    if (!platformReady || !a.serial.activeKnown) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned() ||
        a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (!a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    if (!current) return Probe::Action::INVALID;
    if (!urgent && target.configurationGeneration == UINT32_MAX) return Probe::Action::IDS_EXHAUSTED;
    if (!Esp32S3Uart::supports(target.tuple) || !hostTiming(target.tuple, timing, profile)) return Probe::Action::UNSUPPORTED;
    if (a.owner.commissioningOwned() || (a.discovery.owned && !(urgent && lichuanScanStop(a))) || groupSequencing(a))
        return Probe::Action::BUSY;
    if (lc57Conflict(a, target.target.address,
            (urgent || interruptLc) && profile == MotorControlRS::DriveProfile::LICHUAN_LC57BK,
            urgent && profile == MotorControlRS::DriveProfile::LICHUAN_TL57)) return Probe::Action::AXIS_CONFLICT;
    return Probe::Action::OK;
}

Probe::Action lc57Admission(App& a, const Lc57ProbeTarget& target, HostTiming& timing, App::Lc57Record*& record,
                           bool urgent = false, bool interruptLc = false) {
    const auto admission = profileAdmission(a, target, matchesLc57Target(a, target),
        MotorControlRS::DriveProfile::LICHUAN_LC57BK, timing, urgent, interruptLc);
    if (admission != Probe::Action::OK) return admission;
    if (urgent) record = lc57StopSlot(a, target.target.address);
    else for (std::size_t i = 0; i < LC57_RECORDS; ++i)
        if (!a.lc57[i].operationId) { record = &a.lc57[i]; break; }
    return record ? Probe::Action::OK : Probe::Action::RESULTS_FULL;
}

Rtu::BusAdmission admitProfileWireStep(App& a, const MotorControlRS::ReadTarget& target, uint8_t function,
        uint16_t first, uint16_t count, uint16_t value, const uint8_t* bytes, std::size_t length,
        const HostTiming& timing, uint64_t deadline, uint64_t dispatchDeadline, uint64_t now,
        Rtu::RequestId& id, bool urgent, uint64_t lease,
        MotorControlRS::DriveProfile profile, std::size_t producer, Rtu::Validator validator) {
    Rtu::BusRequest request;
    request.producer = producer;
    request.expected.profile = profile;
    request.expected.target = target.id;
    request.expected.targetGeneration = target.generation;
    request.expected.address = target.address;
    request.expected.function = function;
    request.expected.first = first;
    request.expected.count = count;
    request.expected.value = value;
    request.validator = validator;
    request.wire.bytes = bytes;
    request.wire.length = length;
    request.wire.replyLength = function == 3 ? 5u + 2u * count : 8u;
    request.wire.replyGapUs = timing.replyGapUs;
    request.wire.responseTimeoutUs = timing.responseTimeoutUs;
    request.wire.deadlineUs = deadline;
    request.dispatchDeadlineUs = dispatchDeadline;
    if (lease) return a.owner.admitCommissioning(request, lease, now, id);
    return urgent ? a.owner.admitUrgent(request, now, id) : a.owner.admit(request, now, id);
}

Rtu::BusAdmission admitLc57WireStep(App& a, const MotorControlRS::ReadTarget& target, uint8_t function,
        uint16_t first, uint16_t count, uint16_t value, const uint8_t* bytes, std::size_t length,
        const HostTiming& timing, uint64_t deadline, uint64_t dispatchDeadline, uint64_t now,
        Rtu::RequestId& id, bool urgent = false,
        LC57::SingleWrite single = LC57::SingleWrite::ACTION, uint64_t lease = 0) {
    return admitProfileWireStep(a, target, function, first, count, value, bytes, length, timing, deadline,
        dispatchDeadline, now, id, urgent, lease, MotorControlRS::DriveProfile::LICHUAN_LC57BK,
        LC57_PRODUCER, Rtu::lc57Validator(function == 6 ? single : LC57::SingleWrite::SETTING));
}

Rtu::BusAdmission admitLc57Step(App& a, const MotorControlRS::ReadTarget& target, uint16_t first,
        uint16_t count, const uint8_t* bytes, std::size_t length, const HostTiming& timing,
        uint64_t deadline, uint64_t now, Rtu::RequestId& id, const LC57::PreparedAction* action = nullptr) {
    const bool write = action && action->write;
    return admitLc57WireStep(a, target, write ? 6 : 3, first, count, write ? action->value : 0,
        bytes, length, timing, deadline, action ? action->dispatchDeadlineUs : 0, now, id, action && action->urgent);
}

template<class Record>
void bindProfileRecord(App& a, Record& record, const ProfileProbeTarget& target, MotorControlRS::DriveProfile profile,
        uint32_t command, bool programmatic, uint64_t deadline, const Rtu::RequestId& request, uint32_t& operation) {
    record.profile = profile;
    record.operationId = a.nextOperationId++;
    record.commandId = command;
    record.bind(target.target, target.configurationGeneration, target.coordinateGeneration);
    record.serialTuple = target.tuple;
    record.serialGeneration = target.serialGeneration;
    record.axisReserved = true;
    record.deadlineUs = deadline;
    record.requestId = request;
    record.programmatic = programmatic;
    operation = a.latestOperationId = record.operationId;
}

void bindLc57Record(App& a, App::Lc57Record& record, const Lc57ProbeTarget& target,
        uint32_t command, bool programmatic, uint64_t deadline, const Rtu::RequestId& request, uint32_t& operation) {
    bindProfileRecord(a, record, target, MotorControlRS::DriveProfile::LICHUAN_LC57BK, command, programmatic,
        deadline, request, operation);
}

void retainUncertainLc57Write(LC57::ActionStepObservation& evidence, const Rtu::Completion& completion,
        const MotorControlRS::ReadEvent& event, const MotorControlRS::Status& status) {
    evidence.reg = completion.expected.first;
    evidence.value = completion.expected.value;
    evidence.write = true;
    evidence.event = ReadEventKind::TRANSPORT_FAILURE;
    evidence.txAccepted = event.txAccepted;
    evidence.executionUnknown = true;
    evidence.receivedLength = event.length;
    evidence.length = std::min(event.length, sizeof(evidence.raw));
    if (evidence.length) std::memcpy(evidence.raw, event.frame, evidence.length);
    evidence.execution = MotorControlRS::ActionExecution::UNKNOWN;
    evidence.status = status;
}

Probe::Action admitLc57Probe(App& a, uint32_t command, const Lc57ProbeTarget& target,
                             bool programmatic, uint32_t& operation) {
    HostTiming timing;
    App::Lc57Record* record = nullptr;
    const auto admission = lc57Admission(a, target, timing, record);
    if (admission != Probe::Action::OK) return admission;
    const uint64_t now = uart.sample();
    if (now > UINT64_MAX - REQUEST_US) return Probe::Action::INVALID;
    LC57::PreparedProbe prepared;
    if (!LC57::prepareProbe(prepared, target.target, a.nextOperationId, now, now + REQUEST_US,
            communicationTuple(target.tuple))) return Probe::Action::INVALID;
    const auto caps = LC57::probeCapabilities();
    Rtu::RequestId id;
    const auto sent = admissionResult(admitLc57Step(a, target.target, caps.probeFirst, caps.probeCount,
        prepared.bytes, prepared.length, timing, prepared.deadlineUs, now, id));
    if (sent != Probe::Action::OK) return sent;
    bindLc57Record(a, *record, target, command, programmatic, prepared.deadlineUs, id, operation);
    record->prepared = prepared;
    return Probe::Action::OK;
}

Probe::Action startLc57Probe(void* context, uint32_t command, uint8_t address, uint32_t& operation) {
    App& a = *static_cast<App*>(context);
    return admitLc57Probe(a, command, lc57Target(a, address), false, operation);
}

bool lc57Stop(const App::Lc57Record& r) {
    return r.actionOperation && r.action.action.nativeAction == LC57::NativeActionKind::COMMON &&
        r.action.action.kind == MotorControlRS::ActionKind::STOP;
}
bool currentLc57(const App& a, const App::Lc57Record& r) {
    return a.serial.activeKnown && a.serial.generation == r.serialGeneration &&
        r.bindingGeneration == a.bindingGeneration && sameTuple(a.serial.active, r.serialTuple) &&
        (lc57Stop(r) || (r.configurationGeneration == lc57Generation(a, r.address) &&
                        r.coordinateGeneration == lc57Coordinate(a, r.address)));
}

template<class Observation>
void noteProfileProbe(App& a, App::ProbeCache& cache, const Observation& observation, uint32_t serialGeneration,
                      uint32_t configuration, bool known, uint16_t word) {
    if (!observation.provenance.txAccepted || observation.target.generation != a.bindingGeneration ||
        serialGeneration != a.serial.generation || observation.operationId <= cache.operationId) return;
    cache.operationId = observation.operationId;
    cache.address = observation.target.address;
    cache.serialGeneration = serialGeneration;
    cache.bindingGeneration = observation.target.generation;
    cache.configurationGeneration = configuration;
    cache.responsive = observation.confidence == MotorControlRS::ProbeConfidence::RESPONDER_ONLY;
    cache.wordKnown = known;
    cache.word = word;
}

void noteLc57Probe(App& a, const LC57::ProbeObservation& observation, uint32_t serialGeneration) {
    noteProfileProbe(a, a.lc57Cache, observation, serialGeneration, lc57Generation(a, observation.target.address),
                     observation.rawSubdivisionKnown, observation.rawSubdivision);
}

bool currentLc57Facts(const App& a, const App::Lc57Facts& facts) {
    const uint8_t address = facts.qualification.binding.target.address;
    return address && a.serial.activeKnown && facts.serialGeneration == a.serial.generation &&
        LC57::sameReadBinding(facts.qualification.binding, lc57ReadBinding(lc57Target(a, address)));
}

App::Lc57Facts* lc57Facts(App& a, uint8_t address) {
    for (auto& facts : a.lc57Facts)
        if (facts.qualification.binding.target.address == address && currentLc57Facts(a, facts)) return &facts;
    return nullptr;
}

// Binds caller facts to the target: false when their binding is stale, else
// takes the declared qualification and caps the evidence age at the owner's.
template<class Facts>
bool lc57BindFacts(App& a, const Lc57ProbeTarget& target, Facts& facts) {
    const auto binding = lc57ActionBinding(target);
    if (!LC57::sameReadBinding(facts.binding.read, binding.read) ||
        facts.binding.coordinateGeneration != binding.coordinateGeneration) return false;
    const auto* declared = lc57Facts(a, target.target.address);
    facts.qualification = declared ? declared->qualification : LC57::ReadQualification();
    facts.qualification.binding = binding.read;
    if (!facts.maximumAgeUs || (a.observationAgeUs() && a.observationAgeUs() < facts.maximumAgeUs))
        facts.maximumAgeUs = a.observationAgeUs();
    return true;
}

void invalidateLc57Configuration(App& a, uint8_t address) {
    if (auto* facts = lc57Facts(a, address)) *facts = App::Lc57Facts();
    const auto generation = lc57Generation(a, address);
    if (generation != UINT32_MAX) a.lc57Generations[address] = generation + 1;
}

void revokeLc57Stationary(App& a, uint8_t address) {
    if (auto* facts = lc57Facts(a, address)) {
        facts->qualification.stationaryQualified = false;
        facts->qualification.stationaryObservedUs = 0;
    }
}

void invalidateLc57HomeCoordinate(App&, App::Lc57Record&);

// A selected write may reach the endpoint even if its eventual reply is lost.
// Apply this at dispatch for every producer, including commissioning and groups.
void invalidateFactsForWrite(App& a, const Rtu::Expectation* previous, uint64_t now) {
    const auto* expected = a.owner.activeExpectation();
    if (!expected || (expected->function != 6 && expected->function != 0x10)) return;
    // A selected request keeps its result slot through collection. Expire the
    // other profile's evidence once, even when it has no fixture declarations.
    if (expected != previous) invalidateTl57ForWrite(a, *expected);
    if (expected->profile != MotorControlRS::DriveProfile::LICHUAN_LC57BK) {
        if (expected == previous) return;
        if (expected->profile == MotorControlRS::DriveProfile::LICHUAN_TL57) {
            invalidateDriverAssumptions(a, expected->address, UINT32_MAX, now);
            // A TL57 software address write may also make the destination answer.
            const auto destination = expected->value;
            if (expected->function == 6 && expected->first == TL57_SOFTWARE_ADDRESS && destination &&
                destination <= 247 && destination != expected->address) {
                invalidateDriverAssumptions(a, static_cast<uint8_t>(destination), UINT32_MAX, now);
                invalidateLc57Configuration(a, static_cast<uint8_t>(destination));
            }
        }
        if (expected->address) invalidateLc57Configuration(a, expected->address);
        else for (uint8_t address = 1; address <= 247; ++address)
            invalidateLc57Configuration(a, address);
        return;
    }
    if (expected != previous) invalidateDriverAssumptions(a, expected->address, UINT32_MAX, now);
    // LC sequences hold their binding across writes. A possibly accepted
    // position trigger consumes the old stationary fact immediately.
    if (expected->function != 6 || expected->first != 0x2402) return;
    for (auto& r : a.lc57) {
        if (r.address != expected->address || !a.owner.txAccepted(r.requestId)) continue;
        if (r.home && expected->value == 0x20) invalidateLc57HomeCoordinate(a, r);
        if ((r.position && expected->value >= 0x10 && expected->value <= 0x17) ||
            (r.velocity && ((expected->value >= 0x30 && expected->value <= 0x38) ||
                            (expected->value >= 0x50 && expected->value <= 0x58))))
            revokeLc57Stationary(a, r.address);
    }
}

Probe::Action lc57Qualification(App& a, const Lc57ProbeTarget& target, const Probe::Lc57QualificationCommand* command,
        LC57::ReadQualification& output) {
    using Probe::Action;
    if (!platformReady || !matchesLc57Target(a, target)) return Action::INVALID;
    HostTiming timing;
    if (!hostTiming(target.tuple, timing, MotorControlRS::DriveProfile::LICHUAN_LC57BK)) return Action::UNSUPPORTED;
    const uint8_t address = target.target.address;
    auto* facts = lc57Facts(a, address);
    LC57::ReadQualification next;
    next.binding = lc57ReadBinding(target);
    if (facts) next = facts->qualification;
    if (!command) { output = next; return Action::OK; }
    for (const auto& record : a.lc57)
        if (record.axisReserved && record.address == address && (record.position || record.velocity)) return Action::AXIS_CONFLICT;
    const bool setting = command->fact == Probe::Lc57Fact::VARIANT ?
        command->variant != LC57::Variant::UNDECLARED : command->enabled;
    if (setting) {
        if (a.serial.blocked || a.serial.configuring || a.owner.recovering() || a.owner.needsRecovery() || uart.needsRecovery())
            return Action::RECOVERY_REQUIRED;
        if (a.owner.commissioningOwned() || a.discovery.owned || groupSequencing(a)) return Action::BUSY;
        if (lc57Conflict(a, address)) return Action::AXIS_CONFLICT;
    }
    bool changed = false;
    switch (command->fact) {
    case Probe::Lc57Fact::VARIANT:
        if (command->variant > LC57::Variant::CLOSED_LOOP_RC) return Action::INVALID;
        changed = next.variant != command->variant;
        if (changed) {
            next.variant = command->variant;
            next.statusWordQualified = next.stationaryQualified = false;
            next.stationaryObservedUs = 0;
        }
        break;
    case Probe::Lc57Fact::STATUS_WORD:
        changed = next.statusWordQualified != command->enabled;
        next.statusWordQualified = command->enabled;
        break;
    case Probe::Lc57Fact::STATIONARY: {
        if (command->enabled && command->observedUs > uart.sample()) return Action::INVALID;
        const uint64_t observed = command->enabled ? command->observedUs : 0;
        changed = next.stationaryQualified != command->enabled || next.stationaryObservedUs != observed;
        next.stationaryQualified = command->enabled;
        next.stationaryObservedUs = observed;
        break;
    }
    default: return Action::INVALID;
    }
    if (!changed) { output = next; return Action::OK; }
    const uint32_t generation = target.configurationGeneration;
    if (generation >= UINT32_MAX - 1) return Action::IDS_EXHAUSTED;
    if (!facts) {
        for (auto& slot : a.lc57Facts) if (!currentLc57Facts(a, slot)) { facts = &slot; break; }
        if (!facts) return Action::RESULTS_FULL;
        *facts = App::Lc57Facts();
    }
    a.lc57Generations[address] = generation + 1;
    next.binding.configurationGeneration = generation + 1;
    facts->qualification = next;
    facts->serialGeneration = target.serialGeneration;
    if (next.variant == LC57::Variant::UNDECLARED && !next.statusWordQualified && !next.stationaryQualified)
        *facts = App::Lc57Facts();
    output = next;
    return Action::OK;
}

Probe::Action lc57QualificationCommand(void* context, uint8_t address,
        const Probe::Lc57QualificationCommand* command, LC57::ReadQualification& output) {
    App& a = *static_cast<App*>(context);
    if (!address || address > 247) return Probe::Action::INVALID;
    const auto target = lc57Target(a, address);
    if (command && command->fact == Probe::Lc57Fact::STATIONARY && command->enabled) {
        auto observed = *command;
        observed.observedUs = uart.sample();
        return lc57Qualification(a, target, &observed, output);
    }
    return lc57Qualification(a, target, command, output);
}

Probe::Action admitLc57Read(App& a, uint32_t command, const Lc57ProbeTarget& target,
        const LC57::ReadRequest& requested, bool programmatic, uint32_t& operation) {
    HostTiming timing;
    App::Lc57Record* record = nullptr;
    const auto admission = lc57Admission(a, target, timing, record);
    if (admission != Probe::Action::OK) return admission;
    constexpr uint64_t budget = LC57::READ_MAX_STEPS * uint64_t(REQUEST_US);
    const uint64_t now = uart.sample();
    if (now > UINT64_MAX - budget) return Probe::Action::INVALID;
    const auto* facts = lc57Facts(a, target.target.address);
    LC57::ReadContext& read = record->read.read;
    const auto prepared = LC57::prepareRead(read, lc57ReadBinding(target), requested, a.nextOperationId,
        now, now + budget, facts ? &facts->qualification : nullptr);
    if (!prepared) return prepared.code == MotorControlRS::Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID;
    LC57::PreparedRead work;
    if (!LC57::nextRead(read, now, work)) return Probe::Action::INVALID;
    Rtu::RequestId id;
    const auto sent = admissionResult(admitLc57Step(a, target.target, work.first, work.count,
        work.bytes, work.length, timing, work.deadlineUs, now, id));
    if (sent != Probe::Action::OK) return sent;
    bindLc57Record(a, *record, target, command, programmatic, work.deadlineUs, id, operation);
    record->typed = true;
    return Probe::Action::OK;
}

Probe::Action startLc57Read(void* context, uint32_t command, uint8_t address,
        const LC57::ReadRequest& requested, uint32_t& operation) {
    App& a = *static_cast<App*>(context);
    if (!address || address > 247) return Probe::Action::INVALID;
    return admitLc57Read(a, command, lc57Target(a, address), requested, false, operation);
}

void noteLc57Configuration(App& a, App::Lc57Record& r) {
    auto* facts = lc57Facts(a, r.address);
    if (!facts) return;
    LC57::ConfigObservation config;
    LC57::StateObservation state;
    bool changed = false;
    if (LC57::getConfig(r.read.read, config)) {
        const uint16_t observed[] = {config.rawSubdivision, config.rawEncoderLines, config.rawLoopMode, config.homeTimeoutMs,
            config.rawDefaultEnable, config.rawPowerOnHome, config.rawClearOnEnable, config.rawInputPolarity,
            config.rawFaultDetectionMask, config.rawStopTime, config.rawEmergencyStopTime,
            config.inputs[0].raw, config.inputs[1].raw, config.inputs[2].raw, config.inputs[3].raw};
        static_assert(sizeof(observed) == sizeof(facts->config), "LC57BK stored configuration evidence");
        changed = (facts->configKnown && std::memcmp(facts->config, observed, sizeof(observed))) ||
            (facts->loopKnown && facts->rawLoopMode != config.rawLoopMode);
        std::memcpy(facts->config, observed, sizeof(observed));
        facts->configKnown = facts->loopKnown = true;
        facts->rawLoopMode = config.rawLoopMode;
    } else if (LC57::getState(r.read.read, state)) {
        changed = facts->loopKnown && facts->rawLoopMode != state.rawLoopMode;
        facts->loopKnown = true;
        facts->rawLoopMode = state.rawLoopMode;
    }
    if (changed) {
        invalidateLc57Configuration(a, r.address);
        r.read.stale = true;
        r.read.read.qualification = LC57::ReadQualification();
    }
}

void serviceLc57Read(App& a, App::Lc57Record& r, uint64_t now) {
    auto& result = r.read;
    auto& read = result.read;
    LC57::ReadResponse response;
    response.configurationGeneration = r.configurationGeneration;
    auto& event = response.transport;
    event.target = read.binding.target;
    event.operationId = r.operationId;
    event.step = read.step;
    result.stale = !currentLc57(a, r);
    const bool cancelled = result.stale || r.cancelRequested;
    if (r.requestId.owner) {
        const auto* completion = a.owner.result(r.requestId);
        if (!completion) return;
        event = discoveryEvent(*completion, r.operationId);
        event.step = read.step;
        result.outcome = completion->outcome;
        result.reason = completion->transport.reason;
        result.cancellation = completion->cancellation;
        response.responseConfirmed = event.qualified && completion->transport.txComplete &&
            (completion->outcome == Rtu::Outcome::SUCCESS || completion->validation.code == MotorControlRS::Err::EXCEPTION);
        if (cancelled) {
            event.kind = ReadEventKind::CANCEL;
            event.qualified = response.responseConfirmed = false;
            event.earliestUs = event.latestUs = 0;
            if (result.cancellation == Rtu::Cancellation::NONE)
                result.cancellation = result.stale ? Rtu::Cancellation::GENERATION : Rtu::Cancellation::REQUEST;
        } else if (now >= read.deadlineUs && (completion->outcome == Rtu::Outcome::QUEUE_EXPIRED ||
            completion->transport.reason == Rtu::Reason::REQUEST_DEADLINE)) {
            event.kind = ReadEventKind::DEADLINE;
        }
        const auto status = LC57::advanceRead(read, response, now);
        a.owner.release(r.requestId);
        r.requestId = Rtu::RequestId();
        if (!status) {
            read.status = status; read.state = ReadState::FAILED;
            read.outcome = MotorControlRS::ReadOutcome::REPLY_ERROR;
        }
        if (read.state != ReadState::ACTIVE) {
            if (read.state == ReadState::SUCCEEDED && !result.stale) noteLc57Configuration(a, r);
            r.settled = true; r.axisReserved = false;
        }
        return;
    }
    if (cancelled) {
        event.kind = ReadEventKind::CANCEL;
        result.outcome = Rtu::Outcome::CANCELLED;
        result.cancellation = result.stale ? Rtu::Cancellation::GENERATION : Rtu::Cancellation::REQUEST;
    } else if (now >= read.deadlineUs) {
        event.kind = ReadEventKind::DEADLINE;
        result.outcome = Rtu::Outcome::QUEUE_EXPIRED;
        result.reason = Rtu::Reason::REQUEST_DEADLINE;
    } else {
        LC57::PreparedRead work;
        HostTiming timing;
        if (LC57::nextRead(read, now, work) &&
            hostTiming(r.serialTuple, timing, r.profile) && !a.owner.needsRecovery() && !a.owner.recovering()) {
            const auto admitted = admitLc57Step(a, event.target, work.first, work.count,
                work.bytes, work.length, timing, work.deadlineUs, now, r.requestId);
            if (admitted == Rtu::BusAdmission::ACCEPTED || admitted == Rtu::BusAdmission::QUEUE_FULL ||
                admitted == Rtu::BusAdmission::RESULTS_FULL) return;
        }
        event.kind = ReadEventKind::TRANSPORT_FAILURE;
        result.outcome = Rtu::Outcome::TRANSPORT;
        result.reason = Rtu::Reason::NONE;
    }
    const auto ended = LC57::advanceRead(read, response, now);
    if (!ended) {
        read.status = ended; read.state = ReadState::FAILED;
        read.outcome = MotorControlRS::ReadOutcome::TRANSPORT_ERROR;
    }
    r.settled = true; r.axisReserved = false;
}

#include "Lc57PositionApp.h"
#include "Lc57VelocityApp.h"
#include "Lc57SettingsApp.h"
#include "Lc57HomeApp.h"
#include "Lc57ActionsApp.h"

template<class Record>
bool settleProfileProbe(Record& r, const Rtu::Completion& completion, uint64_t now, bool current) {
    const auto event = discoveryEvent(completion, r.operationId);
    auto& result = r.result;
    result.outcome = completion.outcome;
    result.reason = completion.transport.reason;
    result.cancellation = completion.cancellation;
    if (result.cancellation == Rtu::Cancellation::NONE && r.cancelRequested)
        result.cancellation = Rtu::Cancellation::REQUEST;
    result.stale = !current;
    const auto checked = MotorControlRS::checkProbe(r.prepared, event, now, result.observation);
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
        result.observation.outcome = probeTransportOutcome(completion);
    r.settled = true;
    r.axisReserved = false;
    return checked.isOk();
}

void serviceLc57(App& a, uint64_t now) {
    bool commissioningPending = false;
    for (auto& r : a.lc57) {
        if (!r.operationId) continue;
        if (r.velocity) {
            if (!r.settled) serviceLc57Velocity(a, r, now);
            continue;
        }
        if (r.position) {
            if (!r.settled) serviceLc57Position(a, r, now);
            continue;
        }
        if (r.home) {
            if (!r.settled) serviceLc57Home(a, r, now);
            continue;
        }
        if (r.settings) {
            if (r.settled) r.settings->stale = r.settings->stale || !currentLc57Settings(a, r);
            else serviceLc57Settings(a, r, now);
            if (!r.settled && commissioningSettings(r.settings->kind)) commissioningPending = true;
            continue;
        }
        if (r.actionOperation) {
            if (!r.settled) serviceLc57Action(a, r, now);
            continue;
        }
        if (r.typed) {
            if (r.settled) r.read.stale = r.read.stale || !currentLc57(a, r);
            else serviceLc57Read(a, r, now);
            continue;
        }
        if (r.settled) continue;
        const auto* completion = a.owner.result(r.requestId);
        if (!completion) continue;
        const bool checked = settleProfileProbe(r, *completion, now, currentLc57(a, r));
        if (checked && !r.result.stale) noteLc57Probe(a, r.result.observation, r.serialGeneration);
    }
    if (a.lc57SettingsLease && !commissioningPending && a.owner.endCommissioning(a.lc57SettingsLease, now))
        a.lc57SettingsLease = 0;
}
