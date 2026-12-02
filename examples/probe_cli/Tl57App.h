// SPDX-License-Identifier: MIT
// These helpers run in the same standalone owner task as ESS and LC57BK.
App::Tl57Record* tl57Record(App& a, uint32_t operation) {
    for (auto& r : a.tl57) if (r.operationId == operation) return &r;
    return nullptr;
}

uint32_t tl57Generation(const App& a, uint8_t address) {
    if (address > 247) return 0;
    return a.tl57Generations[address] ? a.tl57Generations[address] : 1;
}

void invalidateTl57ForWrite(App& a, const Rtu::Expectation& expected) {
    using MotorControlRS::DriveProfile;
    const bool ess = expected.profile == DriveProfile::ESS_RS;
    const bool lc = expected.profile == DriveProfile::LICHUAN_LC57BK;
    const bool single = expected.function == 6;
    const bool restore = single && ((ess && expected.first == ESS::Registers::AUXILIARY_COMMAND &&
        expected.value == static_cast<uint16_t>(ESS::AuxiliaryCommand::RESTORE_FACTORY)) ||
        (lc && expected.first == 0x03F1));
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
            if (!r.action.action.operationId || !r.requestId.owner || &a.results[r.requestId.slot].completion.expected != &expected) continue;
            const auto generation = tl57Generation(a, r.address);
            r.configurationGeneration = r.coordinateGeneration = generation;
            r.action.action.binding.configurationGeneration = r.action.action.binding.referenceGeneration = generation;
        }
    }
    // A changed node address can also invalidate a previously seen responder at the destination.
    if (single && ((ess && expected.first == ESS::Registers::CUSTOM_NODE) || (lc && expected.first == 0x0036)) &&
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
    for (std::size_t i = first; i < end; ++i) {
        auto& r = a.tl57[i];
        if (stop && r.axisReserved && r.address == address) return Probe::Action::AXIS_CONFLICT;
        if (!r.operationId && !slot) slot = &r;
    }
    return slot ? Probe::Action::OK : Probe::Action::RESULTS_FULL;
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
    if (read.state != ReadState::ACTIVE) { r.axisReserved = false; r.settled = true; }
}

Rtu::BusAdmission queueTl57Action(App& a, const TL57::ActionContext& action, const TL57::PreparedAction& work,
        const HostTiming& timing, uint64_t now, Rtu::RequestId& id) {
    return admitProfileWireStep(a, action.binding.target, work.write ? 6 : 3, work.reg, work.count, work.value,
        work.bytes, work.length, timing, action.deadlineUs, action.deadlineUs, now, id,
        action.request.kind == MotorControlRS::ActionKind::STOP, 0, MotorControlRS::DriveProfile::LICHUAN_TL57,
        TL57_PRODUCER, Rtu::tl57Validator(TL57::SingleWrite::ACTION));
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
    TL57::PreparedAction work;
    if (!TL57::nextAction(action, now, work)) return Probe::Action::INVALID;
    Rtu::RequestId id;
    const auto sent = admissionResult(queueTl57Action(a, action, work, timing, now, id));
    if (sent != Probe::Action::OK) return sent;
    bindProfileRecord(a, *slot, target, MotorControlRS::DriveProfile::LICHUAN_TL57, command, programmatic,
        action.deadlineUs, id, operation);
    slot->action.action = action;
    if (stop) {
        for (std::size_t i = 0; i < TL57_RECORDS; ++i) {
            auto& other = a.tl57[i];
            if (!other.axisReserved || other.address != target.target.address) continue;
            slot->action.interruptedOperationId = other.operationId;
            if (other.action.action.operationId) other.action.interruptingStopId = operation;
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

void serviceTl57Action(App& a, App::Tl57Record& r, uint64_t now) {
    auto& result = r.action;
    auto& action = result.action;
    result.stale = !currentTl57(a, r);
    TL57::ActionResponse response;
    response.binding = action.binding;
    response.cancelContinuation = r.cancelRequested || result.stale;
    auto& event = response.wire.transport;
    event.target = action.binding.target; event.operationId = action.operationId;
    if (r.requestId.owner) {
        const auto* completion = a.owner.result(r.requestId);
        if (!completion) return;
        event = discoveryEvent(*completion, action.operationId);
        result.outcome = completion->outcome;
        result.reason = completion->transport.reason;
        result.cancellation = completion->cancellation;
        const bool write = action.phase == TL57::ActionPhase::WRITE;
        const auto& expected = completion->expected;
        response.wire.txComplete = completion->transport.txComplete;
        response.wire.responseConfirmed = event.qualified && response.wire.txComplete &&
            expected.profile == r.profile && completion->producer == TL57_PRODUCER &&
            expected.function == (write ? 6 : 3) && expected.first == (write ? action.reg : 4) &&
            (write ? expected.value == action.value && writeResponseConfirmed : expected.count == 7);
        if (event.kind != ReadEventKind::FRAME && now >= action.deadlineUs) event.kind = ReadEventKind::DEADLINE;
    } else if (response.cancelContinuation) {
        event.kind = ReadEventKind::CANCEL;
        result.outcome = Rtu::Outcome::CANCELLED;
    } else if (now >= action.deadlineUs) {
        event.kind = ReadEventKind::DEADLINE;
        result.outcome = Rtu::Outcome::QUEUE_EXPIRED; result.reason = Rtu::Reason::REQUEST_DEADLINE;
    } else {
        HostTiming timing;
        TL57::PreparedAction work;
        if (!a.owner.needsRecovery() && hostTiming(r.serialTuple, timing, r.profile) && TL57::nextAction(action, now, work)) {
            const auto admitted = queueTl57Action(a, action, work, timing, now, r.requestId);
            if (admitted == Rtu::BusAdmission::ACCEPTED || admitted == Rtu::BusAdmission::QUEUE_FULL ||
                admitted == Rtu::BusAdmission::RESULTS_FULL) return;
        }
        event.kind = ReadEventKind::TRANSPORT_FAILURE;
        result.outcome = Rtu::Outcome::TRANSPORT;
    }
    event.step = action.attempts;
    if (response.cancelContinuation && result.cancellation == Rtu::Cancellation::NONE)
        result.cancellation = result.stale ? Rtu::Cancellation::GENERATION : Rtu::Cancellation::REQUEST;
    const auto consumed = TL57::advanceAction(action, response, now);
    if (!consumed) {
        if (action.phase == TL57::ActionPhase::WRITE && (event.txAccepted || event.executionUnknown))
            action.execution = MotorControlRS::ActionExecution::UNKNOWN;
        action.status = consumed; action.state = MotorControlRS::ActionState::FAILED;
        action.outcome = MotorControlRS::ActionOutcome::REPLY_ERROR;
    }
    if (r.requestId.owner) { a.owner.release(r.requestId); r.requestId = Rtu::RequestId(); }
    if (action.state != MotorControlRS::ActionState::ACTIVE) { r.axisReserved = false; r.settled = true; }
}

void serviceTl57(App& a, uint64_t now) {
    for (auto& r : a.tl57) {
        if (!r.operationId) continue;
        const bool current = currentTl57(a, r);
        if (r.action.action.operationId) {
            if (!r.settled) serviceTl57Action(a, r, now);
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
