// SPDX-License-Identifier: MIT
// Optional SAVE witness on one unchanged endpoint. Stored words and power
// events are independent caller facts. Neither comes from an RTU echo.
using WitnessPhase = Probe::WitnessPhase;

void clearWitness(App& a) {
    a.witness.~SaveWitness();
    new (&a.witness) App::SaveWitness();
}

bool witnessReading(const App& a) {
    const auto phase = a.witness.view.phase;
    return phase == WitnessPhase::BASELINE || phase == WitnessPhase::MARKING ||
        phase == WitnessPhase::RESTORING || phase == WitnessPhase::RESTARTING;
}

bool witnessCurrent(const App& a, uint64_t now) {
    const auto& s = a.witness;
    const auto& v = s.view;
    const auto& b = a.persistenceBaseline;
    return s.lease && v.bootId == a.persistenceBootId && s.lease == a.commissioningLease && a.owner.commissioningOwned() &&
        !a.persistenceParentSession && now >= s.lastUs && v.binding == a.bindingGeneration &&
        v.serialGeneration == a.serial.generation && s.generation && s.generation == a.axis.generation &&
        a.serial.activeKnown && sameTuple(a.serial.active, communicationHost(b.beforeSerial)) &&
        a.persistenceBaselineKnown && b.beforeConfig.operationId == v.snapshotId &&
        Probe::sameTarget(b.beforeConfig.target, a.axis.target) &&
        (!v.saveId || (persistenceSessionOpen(a) && v.saveId == a.persistence.operationId &&
                       Probe::sameTarget(a.persistence.target, a.axis.target)));
}

bool witnessEndpoint(const App& a, const ESS::IdentityObservation& id, const ESS::ConfigObservation& config) {
    const auto& b = a.persistenceBaseline;
    const auto& c = config.raw;
    const uint32_t rates[] = {115200, 38400, 19200, 9600};
    return Probe::sameTarget(id.target, a.axis.target) && Probe::sameTarget(config.target, a.axis.target) &&
        id.rawModel == 0x4EEA && id.rawVersion == 0x0029 && id.rawActiveNode == a.axis.target.address &&
        id.rawModel == b.beforeIdentity.rawModel && id.rawVersion == b.beforeIdentity.rawVersion &&
        id.rawDip == b.beforeIdentity.rawDip && c.customNode == b.beforeConfig.raw.customNode &&
        (!c.customNode || c.customNode == id.rawActiveNode) &&
        c.baud == b.beforeConfig.raw.baud && c.format == b.beforeConfig.raw.format &&
        c.baud < 4 && rates[c.baud] == a.serial.active.baud && c.format == static_cast<uint16_t>(a.serial.active.format);
}

// All three blocks come from one checked 0x0006/7 reply. Do not carry
// trigger qualifications through SAVE or a power cycle.
bool witnessStationary(const App& a, const ESS::ConfigObservation& config, bool writing) {
    ESS::StateObservation motion, io, feedback;
    const auto& state = a.persistenceReads[2];
    if (!ESS::getStateBlock(state, 0, motion) || motion.rawAlarm || motion.alarmFlag || motion.running ||
        motion.positiveSoftLimit || motion.negativeSoftLimit || motion.unknownMotionBits ||
        !ESS::getStateBlock(state, 2, feedback) || feedback.rawSpeed) return false;
    if (!writing) return true;
    if (!ESS::getStateBlock(state, 1, io) || io.rawInputs || io.unknownInputBits || config.raw.inputPolarity) return false;
    for (unsigned i = 0; i < 4; ++i)
        if (!config.inputFunctionKnown[i] || config.raw.inputFunctions[i] > 3) return false;
    return true;
}

bool witnessFresh(uint64_t observed, uint64_t now) {
    return observed && observed <= now && now - observed < Probe::COMMISSIONING_FACTS_MAX_AGE_US;
}

bool witnessCanSave(const App& a, uint64_t now) {
    const auto& v = a.witness.view;
    return v.phase == WitnessPhase::READY && witnessCurrent(a, now) && witnessFresh(v.baselineUs, now) &&
        witnessFresh(a.persistenceBaseline.beforeIdentity.provenance.attemptedUs, now) &&
        v.priorId && v.priorUs <= now && !std::memcmp(v.stored, v.prior, sizeof(v.prior));
}

void witnessFailed(App& a, const char* reason) {
    a.witness.view.phase = WitnessPhase::FAILED;
    a.witness.view.error = reason;
    a.persistenceConfirmedGeneration = 0;
    a.persistenceSnapshotFailed = true;
}

Probe::Action startWitness(App& a, const Probe::PersistenceCommand& c, uint64_t now) {
    using Kind = Probe::PersistenceCommandKind;
    auto& s = a.witness;
    auto& v = s.view;
    const auto& b = a.persistenceBaseline;
    if (!a.commissioningLease || !a.owner.commissioningOwned() || a.persistenceParentSession ||
        !c.bootId || c.bootId != a.persistenceBootId || !a.nextOperationId || c.address != a.axis.target.address || !c.token ||
        now > UINT64_MAX - Probe::COMMISSIONING_FACTS_MAX_AGE_US) return Probe::Action::INVALID;
    if (c.kind == Kind::BASELINE) {
        if (s.lease || c.sourceId == c.token || !snapshotCurrent(a) || a.persistenceSnapshotFailed || !c.sourceId ||
            a.persistenceInvocations >= PERSISTENCE_MAX_INVOCATIONS ||
            c.token != b.beforeConfig.operationId || !witnessFresh(c.observedUs, now) ||
            c.observedUs < b.stationary.provenance.deliveredUs || !witnessFresh(b.beforeIdentity.provenance.attemptedUs, now) ||
            b.configurationGeneration != a.axis.generation || !a.axis.generation || a.axis.generation > UINT32_MAX - 4 ||
            !sameTuple(a.serial.active, communicationHost(b.beforeSerial)) ||
            !witnessEndpoint(a, b.beforeIdentity, b.beforeConfig) || !witnessStationary(a, b.beforeConfig, true) ||
            !c.speed || c.speed > Probe::VELOCITY_CELL_MAX_RPM || c.acceleration > Probe::VELOCITY_MAX_RAMP_WORD ||
            c.deceleration > Probe::VELOCITY_MAX_RAMP_WORD || a.parameterWrite.view.unsettled)
            return Probe::Action::INVALID;
        s.lease = a.commissioningLease;
        v.bootId = c.bootId;
        v.address = c.address; v.binding = a.bindingGeneration; v.serialGeneration = a.serial.generation;
        v.configurationGeneration = s.generation = a.axis.generation;
        v.snapshotId = c.token; v.baselineSource = c.sourceId; v.baselineUs = c.observedUs;
        v.stored[0] = c.speed; v.stored[1] = c.acceleration; v.stored[2] = c.deceleration;
        v.phase = WitnessPhase::BASELINE;
    } else {
        if (!witnessCurrent(a, now) || v.saveId != c.token || !a.persistence.effects ||
            (a.persistence.execution != MotorControlRS::ActionExecution::ACKNOWLEDGED &&
             a.persistence.execution != MotorControlRS::ActionExecution::UNKNOWN) ||
            now < ESS::persistenceQuietUntilUs(a.persistence) || a.persistenceVerificationAttempts >= 2 ||
            a.persistence.communicationChanged) return Probe::Action::INVALID;
        if (c.kind == Kind::MARKER) {
            // Two prerequisite reads, two setters and a final VERIFY must fit.
            if (a.nextOperationId > UINT32_MAX - 4) return Probe::Action::IDS_EXHAUSTED;
            if (v.phase != WitnessPhase::SAVED || !c.speed || c.speed == v.stored[0] ||
                c.speed > inputVelocityMaximumRpm(a) || !writeResponseConfirmed) return Probe::Action::INVALID;
            s.speed = c.speed;
            v.phase = WitnessPhase::MARKING;
        } else {
            if (a.nextOperationId > UINT32_MAX - (c.kind == Kind::RESTART ? 1u : 2u))
                return Probe::Action::IDS_EXHAUSTED;
            if (v.phase != WitnessPhase::MARKED || !v.marker.ok || c.markerId != v.marker.operationId ||
                !c.sourceId || c.sourceId == v.saveId || c.sourceId == v.snapshotId || c.sourceId == c.markerId ||
                c.sourceId == a.usedPowerSource || c.sourceId == v.baselineSource ||
                c.observedUs <= v.marker.finishedUs || !witnessFresh(c.observedUs, now))
                return Probe::Action::INVALID;
            v.observedUs = c.observedUs; v.observationSource = a.usedPowerSource = c.sourceId;
            v.powerCycle = c.kind == Kind::RESTART;
            if (v.powerCycle) {
                v.phase = WitnessPhase::RESTARTING;
                invalidateDriverAssumptions(a, v.address, UINT32_MAX, now);
                invalidateSerialConfidence(a, now);
                ++s.generation;
            } else v.phase = WitnessPhase::RESTORING;
        }
    }
    s.lastUs = now;
    a.persistenceReadTarget = a.axis.target;
    return persistenceCaptureStart(a, now, true);
}

void witnessReadComplete(App& a, uint64_t now) {
    auto& s = a.witness;
    auto& v = s.view;
    ESS::VelocityParametersObservation jog;
    if (!witnessCurrent(a, now) || !ESS::getVelocityParameters(a.persistenceReads[3], jog) ||
        jog.configurationGeneration != s.generation || !Probe::sameTarget(jog.target, a.axis.target) ||
        jog.provenance.attemptedUs < s.lastUs || jog.provenance.deliveredUs > now)
        return witnessFailed(a, "stale_jog");
    s.lastUs = now;
    const uint16_t words[] = {jog.rawSpeed, jog.rawAccelerationTime, jog.rawDecelerationTime};
    if (v.phase == WitnessPhase::BASELINE || v.phase == WitnessPhase::RESTARTING) {
        const bool prior = v.phase == WitnessPhase::BASELINE;
        (prior ? v.priorId : v.afterId) = jog.operationId;
        (prior ? v.priorUs : v.afterUs) = jog.provenance.deliveredUs;
        std::memcpy(prior ? v.prior : v.after, words, sizeof(words));
        if (std::memcmp(words, v.stored, sizeof(words))) return witnessFailed(a, "stored_words_mismatch");
        v.phase = prior ? WitnessPhase::READY : WitnessPhase::RESTARTED;
        return;
    }
    const bool restoring = v.phase == WitnessPhase::RESTORING;
    const auto& config = a.persistenceVerification.config;
    ESS::IdentityObservation id;
    if (!ESS::getIdentity(a.persistenceReads[0], id) || !witnessEndpoint(a, id, config) ||
        std::memcmp(&config.raw, &a.persistenceBaseline.beforeConfig.raw, sizeof(config.raw)) ||
        !witnessStationary(a, config, true) || enableSettling(a, v.address, now) ||
        a.parameterWrite.view.pending || a.parameterWrite.view.unsettled || !writeResponseConfirmed ||
        std::memcmp(words, restoring ? v.marker.words : v.prior, sizeof(words)))
        return witnessFailed(a, "unsafe_or_changed_prior");
    const auto age = a.observationAgeUs();
    uint64_t expires = id.provenance.attemptedUs + (age ? age : Probe::COMMISSIONING_FACTS_MAX_AGE_US);
    if (restoring) expires = std::min(expires, v.observedUs + Probe::COMMISSIONING_FACTS_MAX_AGE_US);
    if (now >= expires) return witnessFailed(a, "expired_prior");

    // The setter has a lower ceiling than an exact restore (e.g. 7 back to 120).
    Probe::ParameterWriteView request;
    request.kind = restoring ? Probe::ParameterWriteKind::VELOCITY_RESTORE : Probe::ParameterWriteKind::VELOCITY_SET;
    request.target = jog.target; request.serialGeneration = v.serialGeneration;
    request.configurationGeneration = s.generation;
    request.snapshotId = restoring ? v.priorId : jog.operationId;
    request.first = VELOCITY_RESTORE_FIRST; request.count = VELOCITY_RESTORE_WORDS;
    std::memcpy(request.words, v.prior, sizeof(v.prior));
    if (!restoring) {
        request.words[0] = s.speed;
        if (!legalJogWords(a, request.words)) return witnessFailed(a, "invalid_speed");
    }
    if (!a.nextOperationId || a.nextOperationId > UINT32_MAX - (restoring ? 1u : 3u))
        return witnessFailed(a, "ids_exhausted");
    uint32_t operation = 0;
    if (dispatchParameterWrite(a, request, operation, now, s.lease, expires) != Probe::Action::OK)
        return witnessFailed(a, "jog_admission");
    s.writing = true;
    (restoring ? v.restore : v.marker) = a.parameterWrite.view;
}

void witnessWriteComplete(App& a, uint64_t now) {
    auto& s = a.witness;
    auto& v = s.view;
    auto& write = v.phase == WitnessPhase::RESTORING ? v.restore : v.marker;
    s.writing = false;
    if (write.operationId != a.parameterWrite.view.operationId) return witnessFailed(a, "changed_writer");
    write = a.parameterWrite.view;
    if (!write.ok) return witnessFailed(a, write.error);
    ++s.generation;
    if (!witnessCurrent(a, now) || write.startedUs < s.lastUs || write.finishedUs > now)
        return witnessFailed(a, "stale_write");
    s.lastUs = now;
    if (v.phase == WitnessPhase::RESTORING) {
        v.afterId = write.operationId; v.afterUs = write.finishedUs;
        std::memcpy(v.after, write.readback, sizeof(v.after));
        v.phase = WitnessPhase::RESTORED;
    } else v.phase = WitnessPhase::MARKED;
}

bool witnessSettled(const App& a) {
    const auto phase = a.witness.view.phase;
    return phase == WitnessPhase::SAVED || phase == WitnessPhase::RESTARTED || phase == WitnessPhase::RESTORED;
}
