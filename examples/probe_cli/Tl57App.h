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
    // A changed node address can also invalidate a previously seen responder at the destination.
    if (single && ((ess && expected.first == ESS::Registers::CUSTOM_NODE) || (lc && expected.first == 0x0036)) &&
        expected.value && expected.value <= 247 && expected.value != expected.address)
        expire(static_cast<uint8_t>(expected.value));
}

Tl57ProbeTarget tl57Target(const App& a, uint8_t address) {
    Tl57ProbeTarget target;
    bindProbeTarget(a, address, tl57Generation(a, address), 1, target);
    return target;
}

bool currentTl57(const App& a, const App::Tl57Record& record) {
    const auto current = tl57Target(a, record.address);
    return a.serial.activeKnown && current.target.generation == record.bindingGeneration &&
        current.configurationGeneration == record.configurationGeneration &&
        current.serialGeneration == record.serialGeneration && sameTuple(current.tuple, record.serialTuple);
}

Probe::Action admitTl57Probe(App& a, uint32_t command, const Tl57ProbeTarget& target,
                             bool programmatic, uint32_t& operation) {
    const auto address = target.target.address;
    const auto binding = tl57Target(a, address);
    const bool current = address && address <= 247 && target.target.id == address &&
        target.target.generation == binding.target.generation && target.serialGeneration == binding.serialGeneration &&
        target.configurationGeneration == binding.configurationGeneration && target.coordinateGeneration == 1 &&
        sameTuple(target.tuple, binding.tuple);
    constexpr auto profile = MotorControlRS::DriveProfile::LICHUAN_TL57;
    HostTiming timing;
    const auto admission = profileAdmission(a, target, current, profile, timing);
    if (admission != Probe::Action::OK) return admission;
    auto* slot = tl57Record(a, 0);
    if (!slot) return Probe::Action::RESULTS_FULL;
    const uint64_t now = uart.sample();
    TL57::PreparedProbe prepared;
    if (now > UINT64_MAX - REQUEST_US || !TL57::prepareProbe(prepared, target.target, a.nextOperationId,
        now, now + REQUEST_US, communicationTuple(target.tuple))) return Probe::Action::INVALID;
    Rtu::RequestId id;
    const auto caps = TL57::probeCapabilities();
    const auto sent = admissionResult(admitProfileWireStep(a, target.target, 3, caps.probeFirst, caps.probeCount,
        0, prepared.bytes, prepared.length, timing, prepared.deadlineUs, 0, now, id, false, 0, profile,
        TL57_PRODUCER, Rtu::tl57Validator()));
    if (sent != Probe::Action::OK) return sent;
    bindProfileRecord(a, *slot, target, profile, command, programmatic, prepared.deadlineUs, id, operation);
    slot->prepared = prepared;
    return Probe::Action::OK;
}

Probe::Action startTl57Probe(void* context, uint32_t command, uint8_t address, uint32_t& operation) {
    App& a = *static_cast<App*>(context);
    return admitTl57Probe(a, command, tl57Target(a, address), false, operation);
}

void serviceTl57(App& a, uint64_t now) {
    for (auto& r : a.tl57) {
        if (!r.operationId) continue;
        const bool current = currentTl57(a, r);
        if (r.settled) { r.result.stale = !current; continue; }
        const auto* completion = a.owner.result(r.requestId);
        if (completion && settleProfileProbe(r, *completion, now, current) && current) {
            const auto& obs = r.result.observation;
            noteProfileProbe(a, a.tl57Cache, obs, r.serialGeneration, r.configurationGeneration,
                             obs.rawVersionKnown, obs.rawVersion);
        }
    }
}
