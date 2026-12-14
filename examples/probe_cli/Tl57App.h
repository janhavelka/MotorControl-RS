// SPDX-License-Identifier: MIT
// These helpers run in the same standalone owner task as ESS and LC57BK.
// TL57 command words (docs/reference/14_lichuan_tl57_rs485.md).
constexpr uint16_t TL57_CONTROL_WORD = 0x004E, TL57_AUXILIARY_COMMAND = 0x004F, TL57_CONTROL_JOG = 0x0008;
constexpr uint16_t TL57_FORCED_OUTPUT = 0x001F; // The only OUTPUT-class FC06 word.
// LC57BK factory restore trigger and stored node address.
constexpr uint16_t LC57_FACTORY_RESTORE = 0x03F1, LC57_NODE_ADDRESS = 0x0036;

App::Tl57Record* tl57Record(App& a, uint32_t operation) {
    for (auto& r : a.tl57) if (r.operationId == operation) return &r;
    return nullptr;
}

uint32_t tl57Generation(const App& a, uint8_t address) {
    if (address > 247) return 0;
    return a.tl57Generations[address] ? a.tl57Generations[address] : 1;
}

// A scan reply updates the TL57 cache only, at the address's current generation.
void noteTl57Probe(App& a, const TL57::ProbeObservation& observation, uint32_t serialGeneration) {
    noteProfileProbe(a, a.tl57Cache, observation, serialGeneration, tl57Generation(a, observation.target.address),
                     observation.rawVersionKnown, observation.rawVersion);
}

void invalidateTl57ForWrite(App& a, const Rtu::Expectation& expected) {
    using MotorControlRS::DriveProfile;
    const bool ess = expected.profile == DriveProfile::ESS_RS;
    const bool lc = expected.profile == DriveProfile::LICHUAN_LC57BK;
    const bool single = expected.function == 6;
    const bool restore = single && ((ess && expected.first == ESS::Registers::AUXILIARY_COMMAND &&
        expected.value == static_cast<uint16_t>(ESS::AuxiliaryCommand::RESTORE_FACTORY)) ||
        (lc && expected.first == LC57_FACTORY_RESTORE));
    const auto expire = [&](uint8_t address) {
        const auto generation = tl57Generation(a, address);
        if (generation != UINT32_MAX) a.tl57Generations[address] = generation + 1;
    };
    if (!expected.address || restore) {
        for (uint8_t address = 1; address <= 247; ++address) expire(address);
        return;
    }
    expire(expected.address);
    // Only the selected writer carries its reservation into the new generation.
    if (expected.profile == DriveProfile::LICHUAN_TL57) {
        for (auto& r : a.tl57) {
            if ((!r.jog && !r.move && !r.settings && !r.home && !r.action.action.operationId) || !r.requestId.owner || &a.results[r.requestId.slot].completion.expected != &expected) continue;
            const auto generation = tl57Generation(a, r.address);
            r.configurationGeneration = r.coordinateGeneration = generation;
            if (r.action.action.operationId) r.action.action.binding.configurationGeneration = r.action.action.binding.referenceGeneration = generation;
            // A motion or settings sequence retains its original admission facts.
        }
    }
    // A changed node address can also invalidate a previously seen responder at the destination.
    const bool tl = expected.profile == DriveProfile::LICHUAN_TL57;
    if (single && ((ess && expected.first == ESS::Registers::CUSTOM_NODE) || (lc && expected.first == LC57_NODE_ADDRESS) ||
            (tl && expected.first == TL57_SOFTWARE_ADDRESS)) &&
        expected.value && expected.value <= 247 && expected.value != expected.address)
        expire(static_cast<uint8_t>(expected.value));
}

Tl57ProbeTarget tl57Target(const App& a, uint8_t address) {
    Tl57ProbeTarget target;
    // A write from another family at the same endpoint can change either.
    const uint32_t generation = tl57Generation(a, address);
    bindProbeTarget(a, address, generation, generation, target);
    return target;
}

TL57::ReadBinding tl57ReadBinding(const Tl57ProbeTarget& target) {
    TL57::ReadBinding binding;
    binding.target = target.target;
    binding.activeSerial = communicationTuple(target.tuple);
    binding.configurationGeneration = target.configurationGeneration;
    binding.referenceGeneration = target.coordinateGeneration;
    binding.serialGeneration = target.serialGeneration;
    return binding;
}

bool currentTl57(const App& a, const App::Tl57Record& record) {
    const auto current = tl57Target(a, record.address);
    return a.serial.activeKnown && current.target.generation == record.bindingGeneration &&
        current.configurationGeneration == record.configurationGeneration &&
        current.coordinateGeneration == record.coordinateGeneration &&
        current.serialGeneration == record.serialGeneration && sameTuple(current.tuple, record.serialTuple);
}

Probe::Action tl57Admission(App& a, const Tl57ProbeTarget& target, HostTiming& timing, App::Tl57Record*& slot, bool stop = false) {
    const auto address = target.target.address;
    const auto binding = tl57Target(a, address);
    const bool current = address && address <= 247 && target.target.id == address &&
        target.target.generation == binding.target.generation && target.serialGeneration == binding.serialGeneration &&
        target.configurationGeneration == binding.configurationGeneration &&
        target.coordinateGeneration == binding.coordinateGeneration &&
        sameTuple(target.tuple, binding.tuple);
    const auto admission = profileAdmission(a, target, current, MotorControlRS::DriveProfile::LICHUAN_TL57, timing, stop);
    if (admission != Probe::Action::OK) return admission;
    const std::size_t first = stop ? TL57_RECORDS : 0;
    const std::size_t end = stop ? TL57_RECORDS + Probe::TL57_STOP_OPERATIONS : TL57_RECORDS;
    // A stop record keeps its axis reserved until its own state check settles.
    const auto stopHeld = [&](uint8_t axis) -> bool {
        for (std::size_t i = TL57_RECORDS; i < TL57_RECORDS + Probe::TL57_STOP_OPERATIONS; ++i)
            if (a.tl57[i].axisReserved && a.tl57[i].address == axis) return true;
        return false;
    };
    if (stop && stopHeld(address)) return Probe::Action::AXIS_CONFLICT;
    std::size_t available = 0;
    for (std::size_t i = first; i < end; ++i)
        if (!a.tl57[i].operationId) { ++available; if (!slot) slot = &a.tl57[i]; }
    // Keep one stop record for each other running JOG or started home without a held stop.
    for (std::size_t i = 0; stop && i < TL57_RECORDS; ++i) {
        const auto& run = a.tl57[i];
        if ((run.jog || run.home) && run.axisReserved && run.address != address && !stopHeld(run.address) && available) --available;
    }
    return available && slot ? Probe::Action::OK : Probe::Action::RESULTS_FULL;
}

Rtu::BusAdmission admitTl57Step(App& a, const MotorControlRS::ReadTarget& target, uint16_t first, uint16_t count,
        const uint8_t* bytes, std::size_t length, const HostTiming& timing, uint64_t deadline, uint64_t now,
        Rtu::RequestId& id) {
    return admitProfileWireStep(a, target, 3, first, count, 0, bytes, length, timing, deadline, 0, now, id,
        false, 0, MotorControlRS::DriveProfile::LICHUAN_TL57, TL57_PRODUCER, Rtu::tl57Validator());
}

Probe::Action admitTl57Probe(App& a, uint32_t command, const Tl57ProbeTarget& target,
                             bool programmatic, uint32_t& operation) {
    HostTiming timing;
    App::Tl57Record* slot = nullptr;
    const auto admission = tl57Admission(a, target, timing, slot);
    if (admission != Probe::Action::OK) return admission;
    const uint64_t now = uart.sample();
    TL57::PreparedProbe prepared;
    if (now > UINT64_MAX - REQUEST_US || !TL57::prepareProbe(prepared, target.target, a.nextOperationId,
        now, now + REQUEST_US, communicationTuple(target.tuple))) return Probe::Action::INVALID;
    Rtu::RequestId id;
    const auto caps = TL57::probeCapabilities();
    const auto sent = admissionResult(admitTl57Step(a, target.target, caps.probeFirst, caps.probeCount,
        prepared.bytes, prepared.length, timing, prepared.deadlineUs, now, id));
    if (sent != Probe::Action::OK) return sent;
    bindProfileRecord(a, *slot, target, MotorControlRS::DriveProfile::LICHUAN_TL57, command, programmatic,
        prepared.deadlineUs, id, operation);
    slot->prepared = prepared;
    return Probe::Action::OK;
}

Probe::Action startTl57Probe(void* context, uint32_t command, uint8_t address, uint32_t& operation) {
    App& a = *static_cast<App*>(context);
    return admitTl57Probe(a, command, tl57Target(a, address), false, operation);
}

Probe::Action admitTl57Read(App& a, uint32_t command, const Tl57ProbeTarget& target, TL57::ReadKind kind,
        const TL57::ReadInterpretation& declaration, bool programmatic, uint32_t& operation) {
    HostTiming timing;
    App::Tl57Record* slot = nullptr;
    const auto admission = tl57Admission(a, target, timing, slot);
    if (admission != Probe::Action::OK) return admission;
    const uint64_t now = uart.sample();
    const uint64_t budget = kind == TL57::ReadKind::CONFIGURATION ? REQUEST_US * TL57::READ_MAX_STEPS : REQUEST_US;
    auto& read = slot->read.read;
    TL57::PreparedRead work;
    if (now > UINT64_MAX - budget ||
        !TL57::prepareRead(read, tl57ReadBinding(target), kind, a.nextOperationId, now, now + budget, declaration) ||
        !TL57::nextRead(read, now, work)) {
        read.operationId = 0;
        return Probe::Action::INVALID;
    }
    Rtu::RequestId id;
    const auto sent = admissionResult(admitTl57Step(a, target.target, work.first, work.count,
        work.bytes, work.length, timing, work.deadlineUs, now, id));
    if (sent != Probe::Action::OK) {
        read.operationId = 0;
        return sent;
    }
    bindProfileRecord(a, *slot, target, MotorControlRS::DriveProfile::LICHUAN_TL57, command, programmatic,
        work.deadlineUs, id, operation);
    return Probe::Action::OK;
}

Probe::Action startTl57Read(void* context, uint32_t command, uint8_t address, TL57::ReadKind kind, uint32_t& operation) {
    App& a = *static_cast<App*>(context);
    return admitTl57Read(a, command, tl57Target(a, address), kind, TL57::ReadInterpretation(), false, operation);
}

void serviceTl57Read(App& a, App::Tl57Record& r, uint64_t now) {
    auto& result = r.read;
    auto& read = result.read;
    result.stale = !currentTl57(a, r);
    const bool cancelled = r.cancelRequested || result.stale;
    TL57::ReadResponse response;
    response.binding = read.binding;
    auto& event = response.transport;
    event.target = read.binding.target;
    event.operationId = r.operationId;
    event.step = read.attempts;
    if (r.requestId.owner) {
        const auto* completion = a.owner.result(r.requestId);
        if (!completion) return;
        event = discoveryEvent(*completion, r.operationId);
        event.step = read.attempts;
        result.outcome = completion->outcome;
        result.reason = completion->transport.reason;
        result.cancellation = completion->cancellation;
        // The owner binds the original checked TX. The library still checks the reply bytes.
        TL57::PreparedRead work;
        const auto& expected = completion->expected;
        response.responseConfirmed = event.qualified && completion->transport.txComplete &&
            expected.profile == r.profile && completion->producer == TL57_PRODUCER && expected.function == 3 &&
            TL57::nextRead(read, read.servicedUs, work) && expected.first == work.first && expected.count == work.count;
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
    } else if (cancelled) {
        event.kind = ReadEventKind::CANCEL;
        result.outcome = Rtu::Outcome::CANCELLED;
        result.cancellation = result.stale ? Rtu::Cancellation::GENERATION : Rtu::Cancellation::REQUEST;
    } else if (now >= read.deadlineUs) {
        event.kind = ReadEventKind::DEADLINE;
        result.outcome = Rtu::Outcome::QUEUE_EXPIRED;
        result.reason = Rtu::Reason::REQUEST_DEADLINE;
    } else {
        TL57::PreparedRead work;
        HostTiming timing;
        if (TL57::nextRead(read, now, work) && hostTiming(r.serialTuple, timing, r.profile) &&
            !a.owner.needsRecovery() && !a.owner.recovering()) {
            const auto admitted = admitTl57Step(a, event.target, work.first, work.count, work.bytes,
                work.length, timing, work.deadlineUs, now, r.requestId);
            if (admitted == Rtu::BusAdmission::ACCEPTED || admitted == Rtu::BusAdmission::QUEUE_FULL ||
                admitted == Rtu::BusAdmission::RESULTS_FULL) return;
        }
        event.kind = ReadEventKind::TRANSPORT_FAILURE;
        result.outcome = Rtu::Outcome::TRANSPORT;
        result.reason = Rtu::Reason::NONE;
    }
    const auto status = TL57::advanceRead(read, response, now);
    if (r.requestId.owner) {
        a.owner.release(r.requestId);
        r.requestId = Rtu::RequestId();
    }
    if (!status) {
        read.status = status; read.state = ReadState::FAILED;
        read.outcome = MotorControlRS::ReadOutcome::REPLY_ERROR;
    }
    if (read.state != ReadState::ACTIVE) {
        if (!result.stale && read.kind == TL57::ReadKind::STATE && read.state == ReadState::SUCCEEDED)
            TL57::getState(read, a.tl57LastState);
        // The last checked configuration is the console's save backup.
        if (!result.stale && read.kind == TL57::ReadKind::CONFIGURATION && read.state == ReadState::SUCCEEDED) {
            a.tl57LastConfiguration = TL57::ConfigurationObservation();
            TL57::getConfiguration(read, a.tl57LastConfiguration);
        }
        r.axisReserved = false; r.settled = true;
    }
}

uint64_t dispatchDeadline(const TL57::ActionContext& action) { return action.deadlineUs; }
uint64_t dispatchDeadline(const TL57::MoveContext& move) {
    return move.phase == TL57::MovePhase::POLL ? move.deadlineUs : move.startDeadlineUs;
}
bool eligible(const TL57::ActionContext&, uint64_t) { return true; }
bool eligible(const TL57::MoveContext& move, uint64_t now) { return now >= move.eligibleUs; }
bool urgent(const TL57::ActionContext& action) { return action.request.kind == MotorControlRS::ActionKind::STOP; }
bool urgent(const TL57::MoveContext&) { return false; }
MotorControlRS::Status nextWire(const TL57::MoveContext& move, uint64_t now, TL57::PreparedMove& wire) {
    return TL57::nextMove(move, now, wire);
}
uint64_t dispatchDeadline(const TL57::SettingsContext& settings) { return TL57::settingsDispatchDeadline(settings); }
bool eligible(const TL57::SettingsContext&, uint64_t) { return true; }
bool urgent(const TL57::SettingsContext&) { return false; }
MotorControlRS::Status nextWire(const TL57::SettingsContext& settings, uint64_t now, TL57::PreparedMove& wire) {
    return TL57::nextSettings(settings, now, wire);
}
uint64_t dispatchDeadline(const TL57::HomeContext& home) { return TL57::homeDispatchDeadline(home); }
bool eligible(const TL57::HomeContext& home, uint64_t now) { return now >= home.eligibleUs; }
bool urgent(const TL57::HomeContext&) { return false; }
MotorControlRS::Status nextWire(const TL57::HomeContext& home, uint64_t now, TL57::PreparedMove& wire) {
    return TL57::nextHome(home, now, wire);
}
uint64_t dispatchDeadline(const TL57::JogContext& jog) { return TL57::jogDispatchDeadline(jog); }
bool eligible(const TL57::JogContext& jog, uint64_t now) { return now >= jog.eligibleUs; }
bool urgent(const TL57::JogContext& jog) { return jog.phase == TL57::JogPhase::STOP; }
template<class Context>
const TL57::ReadBinding& wireBinding(const Context& c) { return c.binding; }
const TL57::ReadBinding& wireBinding(const TL57::JogContext& j) {
    return j.phase == TL57::JogPhase::STOP ? j.stop.binding : j.binding;
}
MotorControlRS::Status nextSingle(const TL57::ActionContext& action, uint64_t now, TL57::PreparedAction& out) {
    return TL57::nextAction(action,now,out);
}
MotorControlRS::Status nextSingle(const TL57::JogContext& jog, uint64_t now, TL57::PreparedAction& out) {
    return TL57::nextJog(jog,now,out);
}
template<class Context>
MotorControlRS::Status nextWire(const Context& sequence, uint64_t now, TL57::PreparedMove& wire) {
    TL57::PreparedAction work;
    const auto status = nextSingle(sequence,now,work);
    if (!status) return status;
    wire.function = work.write ? 6 : 3; wire.reg = work.reg; wire.count = work.count; wire.value = work.value;
    wire.length = work.length;
    std::memcpy(wire.bytes, work.bytes, work.length);
    return status;
}
template<class Context>
Rtu::BusAdmission queueTl57(App& a, const Context& sequence, const TL57::PreparedMove& work,
        const HostTiming& timing, uint64_t now, Rtu::RequestId& id) {
    const auto kind = work.reg == TL57_CONTROL_WORD || work.reg == TL57_AUXILIARY_COMMAND ? TL57::SingleWrite::ACTION :
        work.reg == TL57_FORCED_OUTPUT ? TL57::SingleWrite::OUTPUT :
        work.reg == TL57_SOFTWARE_ADDRESS || work.reg == TL57_SERIAL_FORMAT || work.reg == TL57_BAUD_CODE ?
        TL57::SingleWrite::COMMISSIONING : TL57::SingleWrite::SETTING;
    return admitProfileWireStep(a, wireBinding(sequence).target, work.function, work.reg, work.count, work.value,
        work.bytes, work.length, timing, sequence.deadlineUs, dispatchDeadline(sequence), now, id,
        urgent(sequence), 0, MotorControlRS::DriveProfile::LICHUAN_TL57, TL57_PRODUCER, Rtu::tl57Validator(kind));
}

Probe::Action admitTl57Action(App& a, uint32_t command, const Tl57ProbeTarget& target,
        const MotorControlRS::ActionRequest& request, bool programmatic, uint32_t& operation) {
    const bool stop = request.kind == MotorControlRS::ActionKind::STOP;
    HostTiming timing;
    App::Tl57Record* slot = nullptr;
    const auto admission = tl57Admission(a, target, timing, slot, stop);
    if (admission != Probe::Action::OK) return admission;
    const uint64_t now = uart.sample();
    const uint64_t budget = 3 * REQUEST_US;
    if (now > UINT64_MAX - budget) return Probe::Action::INVALID;
    TL57::ActionContext action;
    const auto prepared = TL57::prepareAction(action, tl57ReadBinding(target), request, a.nextOperationId, now, now + budget);
    if (!prepared) return prepared.code == MotorControlRS::Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID;
    auto& work = slot->wire;
    if (!nextWire(action, now, work)) return Probe::Action::INVALID;
    Rtu::RequestId id;
    const auto sent = admissionResult(queueTl57(a, action, work, timing, now, id));
    if (sent != Probe::Action::OK) return sent;
    bindProfileRecord(a, *slot, target, MotorControlRS::DriveProfile::LICHUAN_TL57, command, programmatic,
        action.deadlineUs, id, operation);
    slot->action.action = action;
    if (stop && a.discovery.owned) {
        // Admitted only at the scan's original tuple; the scan ends PREEMPTED.
        a.discovery.outcome = Probe::DiscoveryOutcome::PREEMPTED;
        a.discovery.cancelRequested = true;
        if (a.discoveryRequest.owner) a.owner.cancelUnsent(a.discoveryRequest, now);
    }
    if (stop) {
        for (std::size_t i = 0; i < TL57_RECORDS; ++i) {
            auto& other = a.tl57[i];
            if (!other.axisReserved || other.address != target.target.address) continue;
            slot->action.interruptedOperationId = other.operationId;
            if (other.jog) other.jog->interruptingStopId = operation;
            else if (other.move) other.move->interruptingStopId = operation;
            else if (other.settings) other.settings->interruptingStopId = operation;
            else if (other.home) other.home->interruptingStopId = operation;
            else if (other.action.action.operationId) other.action.interruptingStopId = operation;
            else if (other.read.read.operationId) other.read.interruptingStopId = operation;
            else other.result.interruptingStopId = operation;
            other.cancelRequested = true;
            a.owner.cancelUnsent(other.requestId, now);
        }
    }
    return Probe::Action::OK;
}

Probe::Action startTl57Action(void* context, uint32_t command, uint8_t address,
        const MotorControlRS::ActionRequest& request, uint32_t& operation) {
    auto& a = *static_cast<App*>(context);
    return admitTl57Action(a, command, tl57Target(a, address), request, false, operation);
}

Probe::Action admitTl57Move(App& a, uint32_t command, const Tl57ProbeTarget& target, const TL57::PositionCommand& request,
        const MotorControlRS::AxisConfig& axis, const MotorControlRS::AxisReference& reference,
        const TL57::PositionPrerequisites& facts, bool programmatic, uint32_t& operation) {
    HostTiming timing;
    App::Tl57Record* slot = nullptr;
    const auto admission = tl57Admission(a, target, timing, slot);
    if (admission != Probe::Action::OK) return admission;
    if (!TL57::sameReadBinding(facts.binding, tl57ReadBinding(target))) return Probe::Action::INVALID;
    auto& result = a.tl57Moves[slot - a.tl57];
    const uint64_t now = uart.sample();
    const uint64_t budget = TL57::MOVE_MAX_STEPS * uint64_t(REQUEST_US) +
        uint64_t(request.maxPolls) * request.pollIntervalUs;
    if (now > UINT64_MAX - budget) return Probe::Action::INVALID;
    const auto prepared = TL57::prepareMove(result.move, request, axis, reference, facts, a.nextOperationId, now, now + budget);
    if (!prepared) return prepared.code == MotorControlRS::Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID;
    if (!nextWire(result.move, now, slot->wire)) return Probe::Action::INVALID;
    Rtu::RequestId id;
    const auto sent = admissionResult(queueTl57(a, result.move, slot->wire, timing, now, id));
    if (sent != Probe::Action::OK) return sent;
    bindProfileRecord(a, *slot, target, MotorControlRS::DriveProfile::LICHUAN_TL57, command, programmatic,
        result.move.deadlineUs, id, operation);
    result.stale = false; result.interruptingStopId = 0; result.cancellation = Rtu::Cancellation::NONE;
    slot->move = &result;
    return Probe::Action::OK;
}

Probe::Action startTl57Move(void* ctx, uint32_t command, uint8_t address, const Probe::Tl57MoveCommand& cli,
        uint32_t& operation) {
    using namespace MotorControlRS;
    auto& a = *static_cast<App*>(ctx);
    const auto target = tl57Target(a,address);
    TL57::PositionPrerequisites facts;
    facts.binding = tl57ReadBinding(target); facts.state = a.tl57LastState; facts.loop = cli.loop;
    facts.maximumRpm = cli.maximumRpm; facts.minimumRampMs = cli.minimumRampMs; facts.maximumTravelPulses = cli.maximumTravel;
    facts.externalTriggersInhibited = true; // Required CLI declaration.
    facts.closedBasisVerified = cli.loop == TL57::LoopMode::CLOSED;
    facts.feedback = cli.feedback;
    auto request = cli.command;
    AxisConfig axis;
    axis.target = target.target; axis.generation = target.coordinateGeneration;
    axis.supportedRelativeBases = 1u << unsigned(request.move.position.basis);
    request.move.position.configurationGeneration = axis.generation;
    AxisReference reference;
    reference.target = axis.target; reference.configurationGeneration = axis.generation;
    reference.basis = request.move.position.basis; reference.nativeKnown = true;
    reference.nativePosition = cli.loop == TL57::LoopMode::OPEN ? facts.state.rawPosition : cli.closedBase;
    reference.source = ScaleSource::QUALIFIED; reference.observedUs = facts.state.earliestUs;
    reference.maximumAgeUs = 5000000; // Standalone freshness policy in microseconds.
    return admitTl57Move(a,command,target,request,axis,reference,facts,false,operation);
}

// Shared admission of every settings-context operation: edits, reads, serial
// changes, serial checks and the save. prepare(context, now, deadline) fills
// the context with operation id a.nextOperationId, which the record takes.
template<class Prepare>
Probe::Action admitTl57SettingsWith(App& a, uint32_t command, const Tl57ProbeTarget& target,
        const TL57::SettingsPrerequisites* facts, bool programmatic, bool serialCheck, uint32_t& operation, Prepare prepare) {
    HostTiming timing;
    App::Tl57Record* slot = nullptr;
    const auto admission = tl57Admission(a, target, timing, slot);
    if (admission != Probe::Action::OK) return admission;
    if (facts && !TL57::sameReadBinding(facts->binding, tl57ReadBinding(target))) return Probe::Action::INVALID;
    auto& result = a.tl57Settings[slot - a.tl57];
    const uint64_t now = uart.sample();
    const uint64_t budget = TL57::SETTINGS_MAX_STEPS * uint64_t(REQUEST_US);
    if (now > UINT64_MAX - budget) return Probe::Action::INVALID;
    const MotorControlRS::Status prepared = prepare(result.settings, now, now + budget);
    if (!prepared) return prepared.code == MotorControlRS::Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID;
    if (!nextWire(result.settings, now, slot->wire)) return Probe::Action::INVALID;
    Rtu::RequestId id;
    const auto sent = admissionResult(queueTl57(a, result.settings, slot->wire, timing, now, id));
    if (sent != Probe::Action::OK) return sent;
    bindProfileRecord(a, *slot, target, MotorControlRS::DriveProfile::LICHUAN_TL57, command, programmatic,
        result.settings.deadlineUs, id, operation);
    result.outcome = Rtu::Outcome::TRANSPORT; result.reason = Rtu::Reason::NONE;
    result.stale = false; result.interruptingStopId = 0; result.cancellation = Rtu::Cancellation::NONE;
    result.serialCheck = serialCheck; result.activation = TL57::SerialActivation::UNOBSERVED;
    result.transitionState = MotorControlRS::ActionState::EMPTY;
    slot->settings = &result;
    return Probe::Action::OK;
}

Probe::Action admitTl57Settings(App& a, uint32_t command, const Tl57ProbeTarget& target,
        const TL57::SettingsCandidate& candidate, const TL57::SettingsPrerequisites* facts, bool programmatic,
        uint32_t& operation) {
    const auto binding = tl57ReadBinding(target);
    const uint32_t id = a.nextOperationId;
    // Prerequisites select an edit; without them the route only reads.
    return admitTl57SettingsWith(a, command, target, facts, programmatic, false, operation,
        [&](TL57::SettingsContext& c, uint64_t now, uint64_t deadline) -> MotorControlRS::Status {
            return facts ? TL57::prepareSettings(c, candidate, *facts, id, now, deadline) :
                TL57::prepareSettingsRead(c, binding, candidate.kind, candidate.slot, id, now, deadline);
        });
}

// One serial transition at a time: a new change waits until the open one has
// no check in flight and is past its window.
bool tl57SerialOpen(const App& a, uint64_t now) {
    const auto& t = a.tl57Serial;
    return a.tl57SerialChangeId || t.pendingOperationId ||
        (t.state == MotorControlRS::ActionState::ACTIVE && now < t.deadlineUs);
}

Probe::Action admitTl57SerialChange(App& a, uint32_t command, const Tl57ProbeTarget& target,
        const TL57::SerialChange& change, const TL57::SettingsPrerequisites& facts, const Probe::Tl57SerialPlan& plan,
        bool programmatic, uint32_t& operation) {
    if (tl57SerialOpen(a, uart.sample())) return Probe::Action::BUSY;
    if (!plan.checks || plan.checks > TL57::SERIAL_MAX_CHECKS || !plan.windowUs ||
        plan.delayUs > UINT64_MAX / 4 || plan.windowUs > UINT64_MAX / 4) return Probe::Action::INVALID;
    const uint32_t id = a.nextOperationId;
    const auto admitted = admitTl57SettingsWith(a, command, target, &facts, programmatic, false, operation,
        [&](TL57::SettingsContext& c, uint64_t now, uint64_t deadline) -> MotorControlRS::Status {
            return TL57::prepareSerialChange(c, change, facts, id, now, deadline);
        });
    if (admitted != Probe::Action::OK) return admitted;
    a.tl57Serial = TL57::SerialTransition();
    a.tl57SerialChangeId = operation; a.tl57SerialPlan = plan;
    return admitted;
}

Probe::Action admitTl57SerialRead(App& a, uint32_t command, const Tl57ProbeTarget& target, TL57::SerialField field,
        bool programmatic, uint32_t& operation) {
    const auto binding = tl57ReadBinding(target);
    const uint32_t id = a.nextOperationId;
    return admitTl57SettingsWith(a, command, target, nullptr, programmatic, false, operation,
        [&](TL57::SettingsContext& c, uint64_t now, uint64_t deadline) -> MotorControlRS::Status {
            return TL57::prepareSerialRead(c, binding, field, id, now, deadline);
        });
}

// One check of the open transition at the target's route (the host's current
// tuple). The application does not switch its own tuple.
Probe::Action admitTl57SerialCheck(App& a, uint32_t command, const Tl57ProbeTarget& target, bool programmatic,
        uint32_t& operation) {
    if (a.tl57SerialChangeId) return Probe::Action::BUSY;
    const auto saved = a.tl57Serial;
    const auto route = tl57ReadBinding(target);
    const uint32_t id = a.nextOperationId;
    const auto admitted = admitTl57SettingsWith(a, command, target, nullptr, programmatic, true, operation,
        [&](TL57::SettingsContext& c, uint64_t now, uint64_t deadline) -> MotorControlRS::Status {
            return TL57::prepareSerialCheck(a.tl57Serial, c, route, id, now,
                deadline < a.tl57Serial.deadlineUs ? deadline : a.tl57Serial.deadlineUs);
        });
    if (admitted != Probe::Action::OK) a.tl57Serial = saved;
    return admitted;
}

Probe::Action admitTl57Persistence(App& a, uint32_t command, const Tl57ProbeTarget& target,
        const TL57::PersistenceRequest& request, const TL57::SettingsPrerequisites& facts, bool programmatic,
        uint32_t& operation) {
    // Refused before any slot or TX; the library returns the same refusal.
    if (request.kind == TL57::PersistenceKind::FACTORY_RESTORE) return Probe::Action::UNSUPPORTED;
    const uint32_t id = a.nextOperationId;
    return admitTl57SettingsWith(a, command, target, &facts, programmatic, false, operation,
        [&](TL57::SettingsContext& c, uint64_t now, uint64_t deadline) -> MotorControlRS::Status {
            return TL57::preparePersistence(c, request, facts, id, now, deadline);
        });
}

// After a settled serial change or check: begin the transition or record the
// check, then report the transition in the record's result.
void settleTl57Serial(App& a, App::Tl57Record& r, uint64_t now) {
    auto& result = *r.settings;
    auto& t = a.tl57Serial;
    if (a.tl57SerialChangeId && r.operationId == a.tl57SerialChangeId) {
        a.tl57SerialChangeId = 0;
        const auto& plan = a.tl57SerialPlan;
        const auto serviced = result.settings.servicedUs;
        // A write that was not sent or was rejected starts no transition.
        if (serviced <= UINT64_MAX / 2)
            TL57::beginSerialTransition(t, result.settings, plan.delayUs, plan.checks, now,
                serviced + plan.delayUs + plan.windowUs);
        a.tl57SerialPlan = Probe::Tl57SerialPlan();
    } else if (result.serialCheck && t.pendingOperationId == r.operationId) {
        TL57::recordSerialCheck(t, result.settings, now);
    } else {
        return;
    }
    result.activation = TL57::serialActivation(t);
    result.transitionState = t.state;
}

Probe::Action admitTl57Home(App& a, uint32_t command, const Tl57ProbeTarget& target, const TL57::HomeCommand& request,
        const TL57::HomePrerequisites& facts, bool programmatic, uint32_t& operation) {
    HostTiming timing;
    App::Tl57Record* slot = nullptr;
    const auto admission = tl57Admission(a, target, timing, slot);
    if (admission != Probe::Action::OK) return admission;
    if (!TL57::sameReadBinding(facts.binding, tl57ReadBinding(target))) return Probe::Action::INVALID;
    auto& result = a.tl57Homes[slot - a.tl57];
    const uint64_t now = uart.sample();
    // Config, inputs, state and start, then the caller's bounded polls.
    const uint64_t budget = (TL57::HOME_STEPS - 1u + uint64_t(request.maxPolls)) * REQUEST_US +
        uint64_t(request.maxPolls) * request.pollIntervalUs;
    if (now > UINT64_MAX - budget) return Probe::Action::INVALID;
    const auto prepared = TL57::prepareHome(result.home, request, facts, a.nextOperationId, now, now + budget);
    if (!prepared) return prepared.code == MotorControlRS::Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED : Probe::Action::INVALID;
    if (!nextWire(result.home, now, slot->wire)) return Probe::Action::INVALID;
    Rtu::RequestId id;
    const auto sent = admissionResult(queueTl57(a, result.home, slot->wire, timing, now, id));
    if (sent != Probe::Action::OK) return sent;
    bindProfileRecord(a, *slot, target, MotorControlRS::DriveProfile::LICHUAN_TL57, command, programmatic,
        result.home.deadlineUs, id, operation);
    result.outcome = Rtu::Outcome::TRANSPORT; result.reason = Rtu::Reason::NONE;
    result.stale = false; result.interruptingStopId = result.settledStopId = result.referenceGeneration = 0;
    result.cancellation = Rtu::Cancellation::NONE;
    slot->home = &result;
    return Probe::Action::OK;
}

Probe::Action startTl57Home(void* ctx, uint32_t command, uint8_t address, const Probe::Tl57HomeCommand& cli,
        uint32_t& operation) {
    auto& a = *static_cast<App*>(ctx);
    const auto target = tl57Target(a, address);
    TL57::HomePrerequisites facts;
    facts.binding = tl57ReadBinding(target); facts.state = a.tl57LastState;
    facts.maximumAgeUs = 5000000; // Standalone freshness policy in microseconds.
    facts.externalTriggersInhibited = true; // Required CLI declaration.
    facts.maximumRpm = cli.maximumRpm; facts.minimumRampMs = cli.minimumRampMs;
    facts.switchQualified = cli.switchQualified; facts.normallyClosed = cli.normallyClosed;
    facts.loop = cli.loop;
    return admitTl57Home(a, command, target, cli.command, facts, false, operation);
}

Probe::Action startTl57Settings(void* ctx, uint32_t command, uint8_t address, const Probe::Tl57SettingsCommand& cli,
        uint32_t& operation) {
    auto& a = *static_cast<App*>(ctx);
    const auto target = tl57Target(a, address);
    const bool serial = cli.candidate.kind == TL57::SettingsKind::SERIAL;
    if (serial && cli.serialCheck) return admitTl57SerialCheck(a, command, target, false, operation);
    if (serial && cli.readOnly) return admitTl57SerialRead(a, command, target, cli.serial.setting.field, false, operation);
    if (cli.readOnly) return admitTl57Settings(a, command, target, cli.candidate, nullptr, false, operation);
    TL57::SettingsPrerequisites facts;
    facts.binding = tl57ReadBinding(target); facts.state = a.tl57LastState;
    facts.maximumAgeUs = 5000000; // Standalone freshness policy in microseconds.
    // The required CLI declaration covers this exact candidate through readback.
    facts.inhibition.binding = facts.binding; facts.inhibition.candidate = cli.candidate;
    facts.inhibition.untilUs = UINT64_MAX;
    facts.protectedChange = cli.protectedChange; facts.outputLoadsQualified = cli.loadsQualified;
    if (serial) return admitTl57SerialChange(a, command, target, cli.serial, facts, cli.plan, false, operation);
    if (cli.candidate.kind == TL57::SettingsKind::SAVE) {
        TL57::PersistenceRequest request;
        request.kind = TL57::PersistenceKind::SAVE;
        request.backup = a.tl57LastConfiguration; // The last checked configuration read.
        request.serialRouteChange = cli.serialRouteChange;
        return admitTl57Persistence(a, command, target, request, facts, false, operation);
    }
    return admitTl57Settings(a, command, target, cli.candidate, &facts, false, operation);
}

bool tl57SerialTransition(void* ctx, TL57::SerialTransition& output) {
    const auto& a = *static_cast<const App*>(ctx);
    output = a.tl57Serial;
    return output.state != MotorControlRS::ActionState::EMPTY || a.tl57SerialChangeId;
}

void uncertainWrite(TL57::ActionContext& action, const TL57::PreparedMove&) { action.execution = MotorControlRS::ActionExecution::UNKNOWN; }
void uncertainWrite(TL57::MoveContext& move, const TL57::PreparedMove& wire) {
    if (wire.reg == TL57_CONTROL_WORD) move.trigger = MotorControlRS::ActionExecution::UNKNOWN;
}
MotorControlRS::Status advanceSequence(TL57::ActionContext& c, const TL57::ActionResponse& r, uint64_t now) {
    return TL57::advanceAction(c,r,now);
}
MotorControlRS::Status advanceSequence(TL57::MoveContext& c, const TL57::ActionResponse& r, uint64_t now) {
    return TL57::advanceMove(c,r,now);
}
MotorControlRS::Status advanceSequence(TL57::JogContext& j, const TL57::ActionResponse& response, uint64_t now) {
    return TL57::advanceJog(j,response,now);
}
MotorControlRS::Status advanceSequence(TL57::SettingsContext& c, const TL57::ActionResponse& r, uint64_t now) {
    return TL57::advanceSettings(c,r,now);
}
MotorControlRS::Status advanceSequence(TL57::HomeContext& c, const TL57::ActionResponse& r, uint64_t now) {
    return TL57::advanceHome(c,r,now);
}
// A start the context could not retain may have begun the home and changed the coordinate.
void uncertainWrite(TL57::HomeContext& home, const TL57::PreparedMove& wire) {
    if (wire.reg != TL57_CONTROL_WORD) return;
    const auto* info = TL57::homeMethodInfo(home.command.method);
    home.trigger = MotorControlRS::ActionExecution::UNKNOWN;
    home.coordinateMayHaveChanged = true;
    home.needsStop = info && info->moves;
}
// The owner settled a transmitted settings write the context could not retain.
void uncertainWrite(TL57::SettingsContext& settings, const TL57::PreparedMove&) {
    if (settings.phase == TL57::SettingsPhase::WRITE && settings.field < settings.fieldCount)
        settings.fields[settings.field].execution = MotorControlRS::ActionExecution::UNKNOWN;
}
void uncertainWrite(TL57::JogContext& j, const TL57::PreparedMove& work) {
    if (work.reg != TL57_CONTROL_WORD) return;
    if (work.value == TL57_CONTROL_JOG) {
        j.setup[static_cast<unsigned>(TL57::JogPhase::START)].execution = MotorControlRS::ActionExecution::UNKNOWN;
        j.needsStop = true;
    }
    else j.stop.execution = MotorControlRS::ActionExecution::UNKNOWN;
}
template<class Context> bool continueAfterInvalid(const Context&) { return false; }
bool continueAfterInvalid(const TL57::JogContext& j) {
    return j.needsStop && j.phase == TL57::JogPhase::STOP && j.state == MotorControlRS::ActionState::ACTIVE;
}
template<class Context> bool needsStop(const Context&) { return false; }
bool needsStop(const TL57::JogContext& j) { return j.needsStop; }
bool needsStop(const TL57::HomeContext& h) { return h.needsStop; }
template<class Context> bool expiredCompletion(const Context& c, const Rtu::Completion&, uint64_t now) {
    return now >= dispatchDeadline(c);
}
bool expiredCompletion(const TL57::JogContext& j, const Rtu::Completion& c, uint64_t now) {
    return now >= dispatchDeadline(j) && (c.outcome == Rtu::Outcome::QUEUE_EXPIRED ||
        c.outcome == Rtu::Outcome::DISPATCH_EXPIRED || c.transport.reason == Rtu::Reason::REQUEST_DEADLINE ||
        (c.outcome == Rtu::Outcome::CANCELLED && !c.transport.txAccepted && !c.executionUnknown));
}
template<class Result, class Context>
void serviceTl57Sequence(App& a, App::Tl57Record& r, Result& result, Context& sequence, uint64_t now) {
    result.stale = !currentTl57(a, r);
    TL57::ActionResponse response;
    response.binding = wireBinding(sequence);
    response.cancelContinuation = r.cancelRequested || result.stale;
    auto& event = response.wire.transport;
    event.target = response.binding.target; event.operationId = sequence.operationId;
    if (r.requestId.owner) {
        const auto* completion = a.owner.result(r.requestId);
        if (!completion) return;
        event = discoveryEvent(*completion, sequence.operationId);
        result.outcome = completion->outcome;
        result.reason = completion->transport.reason;
        result.cancellation = completion->cancellation;
        const auto& work = r.wire;
        const auto& expected = completion->expected;
        response.wire.txComplete = completion->transport.txComplete;
        response.wire.responseConfirmed = event.qualified && response.wire.txComplete &&
            expected.profile == r.profile && completion->producer == TL57_PRODUCER &&
            expected.function == work.function && expected.first == work.reg && expected.count == work.count &&
            expected.value == work.value && (work.function != 6 || writeResponseConfirmed);
        if (event.kind != ReadEventKind::FRAME && expiredCompletion(sequence,*completion,now)) event.kind = ReadEventKind::DEADLINE;
    } else if (response.cancelContinuation) {
        event.kind = ReadEventKind::CANCEL;
        result.outcome = Rtu::Outcome::CANCELLED;
    } else if (now >= dispatchDeadline(sequence)) {
        event.kind = ReadEventKind::DEADLINE;
        result.outcome = Rtu::Outcome::QUEUE_EXPIRED; result.reason = Rtu::Reason::REQUEST_DEADLINE;
    } else {
        HostTiming timing;
        if (!eligible(sequence, now)) return;
        auto& work = r.wire;
        if (!a.owner.needsRecovery() && hostTiming(r.serialTuple, timing, r.profile) && nextWire(sequence, now, work)) {
            const auto admitted = queueTl57(a, sequence, work, timing, now, r.requestId);
            if (admitted == Rtu::BusAdmission::ACCEPTED || admitted == Rtu::BusAdmission::QUEUE_FULL ||
                admitted == Rtu::BusAdmission::RESULTS_FULL || admitted == Rtu::BusAdmission::URGENT_FULL) return;
        }
        event.kind = ReadEventKind::TRANSPORT_FAILURE;
        result.outcome = Rtu::Outcome::TRANSPORT;
    }
    event.step = sequence.attempts;
    if (response.cancelContinuation && result.cancellation == Rtu::Cancellation::NONE)
        result.cancellation = result.stale ? Rtu::Cancellation::GENERATION : Rtu::Cancellation::REQUEST;
    const auto consumed = advanceSequence(sequence, response, now);
    if (!consumed) {
        // The owner settled this request. Retain its bytes with an unqualified
        // disposition even when its reported frame interval is unusable.
        event.kind = ReadEventKind::TRANSPORT_FAILURE;
        event.qualified = response.wire.responseConfirmed = false;
        event.earliestUs = event.latestUs = 0;
        const auto retained = advanceSequence(sequence,response,now);
        if (!retained && r.wire.function != 3 && (event.txAccepted || event.executionUnknown))
            uncertainWrite(sequence,r.wire);
        sequence.status = consumed;
        if (!retained || !continueAfterInvalid(sequence)) sequence.state = MotorControlRS::ActionState::FAILED;
        sequence.outcome = MotorControlRS::ActionOutcome::REPLY_ERROR;
    }
    if (r.requestId.owner) { a.owner.release(r.requestId); r.requestId = Rtu::RequestId(); }
    if (sequence.state != MotorControlRS::ActionState::ACTIVE) { r.axisReserved = needsStop(sequence); r.settled = true; }
}

#include "Tl57JogApp.h"

void serviceTl57(App& a, uint64_t now) {
    for (auto& r : a.tl57) {
        if (!r.operationId) continue;
        const bool current = currentTl57(a, r);
        if (r.jog) {
            if (!r.settled) serviceTl57Jog(a,r,now);
            else { r.jog->stale = !current; refreshTl57Recovery(a,*r.jog); }
            continue;
        }
        if (r.move) {
            if (!r.settled) serviceTl57Sequence(a, r, *r.move, r.move->move, now);
            else r.move->stale = !current;
            continue;
        }
        if (r.settings) {
            if (!r.settled) {
                serviceTl57Sequence(a, r, *r.settings, r.settings->settings, now);
                if (r.settled) settleTl57Serial(a, r, now);
            }
            else r.settings->stale = !current;
            continue;
        }
        if (r.home) {
            if (!r.settled) {
                serviceTl57Sequence(a, r, *r.home, r.home->home, now);
                // A stop observed while the last step was in flight already settled the axis.
                if (r.home->settledStopId) r.axisReserved = false;
                if (r.settled) r.home->referenceGeneration = r.coordinateGeneration;
            }
            else r.home->stale = !current;
            continue;
        }
        if (r.action.action.operationId) {
            if (!r.settled) {
                serviceTl57Sequence(a,r,r.action,r.action.action,now);
                if (r.settled && r.action.interruptedOperationId && r.action.action.completion == MotorControlRS::ActionCompletion::OBSERVED) {
                    auto* prior = tl57Record(a,r.action.interruptedOperationId);
                    if (prior && prior->jog && prior->jog->interruptingStopId == r.operationId) {
                        prior->jog->settledStopId = r.operationId;
                        prior->axisReserved = false;
                    } else if (prior && prior->home && prior->home->interruptingStopId == r.operationId) {
                        prior->home->settledStopId = r.operationId;
                        prior->axisReserved = false;
                    }
                }
            }
            else r.action.stale = !current;
            continue;
        }
        if (r.read.read.operationId) {
            if (!r.settled) serviceTl57Read(a, r, now);
            else r.read.stale = !current;
            continue;
        }
        if (r.settled) { r.result.stale = !current; continue; }
        const auto* completion = a.owner.result(r.requestId);
        if (completion && settleProfileProbe(r, *completion, now, current) && current) {
            const auto& obs = r.result.observation;
            noteProfileProbe(a, a.tl57Cache, obs, r.serialGeneration, r.configurationGeneration,
                             obs.rawVersionKnown, obs.rawVersion);
        }
    }
}
