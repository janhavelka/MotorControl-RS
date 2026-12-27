// SPDX-License-Identifier: MIT
// Included inside the standalone application's private namespace.
// One explicit write of exact words, then one FC03 readback of the same window,
// through the ordinary owner, on the selected axis (wired bench 06):
// - home restore: 0x0031/6 from an earlier checked home read (method, rates,
//   ramp, raw offset pair);
// - velocity restore: 0x001D/3 from an earlier checked velocity read;
// - JOG setter (wired bench 14): 0x001D/3 with supplied words after a checked
//   velocity read of the same binding, the speed inside the input limits.
// No start word, no replay and no rollback. A transmitted write whose execution
// is unknown refuses the next restore until a checked read of the same window.
// The wired bench 06 D9 custom-output and wired bench 10 PT pair experiments
// that shared this session were removed with their ledger records; stored PT
// targets now use the typed `segment position N set target` setter.

constexpr uint16_t HOME_RESTORE_FIRST = 0x0031, VELOCITY_RESTORE_FIRST = 0x001D;
constexpr uint8_t HOME_RESTORE_WORDS = 6, VELOCITY_RESTORE_WORDS = 3;

// Slot 0 keeps the first checked read of the current binding and host tuple:
// the state before this session's first write of the window, which a
// restoration must still find after its own reads (wired bench 06, O7: six
// later reads evicted it from a plain ring). Later reads rotate through the
// other slots. A new binding or tuple replaces slot 0 with its first read.
void rememberParameterSnapshot(App& a, bool home, uint32_t operationId, const MotorControlRS::ReadTarget& target,
                               uint32_t serialGeneration, const uint16_t* words, uint8_t count) {
    auto* ring = home ? a.homeSnapshots : a.velocitySnapshots;
    uint8_t& next = home ? a.homeSnapshotNext : a.velocitySnapshotNext;
    const bool first = !ring[0].operationId || !Probe::sameTarget(ring[0].target, target) ||
        ring[0].serialGeneration != serialGeneration;
    if (next < 1 || next >= PARAMETER_SNAPSHOTS) next = 1;
    auto& s = first ? ring[0] : ring[next];
    if (!first) next = static_cast<uint8_t>(next + 1 < PARAMETER_SNAPSHOTS ? next + 1 : 1);
    s = App::ParameterSnapshot();
    s.operationId = operationId; s.target = target; s.serialGeneration = serialGeneration;
    std::memcpy(s.words, words, count * sizeof(uint16_t));
}
const App::ParameterSnapshot* findParameterSnapshot(const App& a, bool home, uint32_t operationId) {
    const auto* ring = home ? a.homeSnapshots : a.velocitySnapshots;
    for (uint8_t i = 0; i < PARAMETER_SNAPSHOTS; ++i)
        if (operationId && ring[i].operationId == operationId) return &ring[i];
    return nullptr;
}
// A checked read of the session's window that started after the unknown write
// was delivered settles it: the stored words are then known.
void settleParameterWrite(App& a, Probe::ParameterWriteKind kind, uint8_t address, uint64_t attemptedUs) {
    auto& v = a.parameterWrite.view;
    // The JOG setter writes the same window as the velocity restore.
    const bool same = v.kind == kind || (kind == Probe::ParameterWriteKind::VELOCITY_RESTORE &&
        v.kind == Probe::ParameterWriteKind::VELOCITY_SET);
    if (v.unsettled && same && v.target.address == address && attemptedUs > v.writeEvidence.deliveredUs)
        v.unsettled = false;
}
// A restore needs no input that would act on the words: function 11 (home
// enable) for the homing words, 8-10 (speed movement, JOG) for the velocity
// words, unless a current CONFIGURE record states triggers inhibited.
Probe::Action restoreInputs(App& a, bool home, uint64_t now) {
    const auto& c = a.configuration;
    if (!c.operationId || !Probe::sameTarget(c.target, a.axis.target)) return Probe::Action::UNAVAILABLE;
    for (const auto& p : c.provenance)
        if (!p.qualified || !p.status || p.latestUs > now ||
            !MotorControlRS::evidenceAgeValid(p.attemptedUs, now, a.observationAgeUs())) return Probe::Action::UNAVAILABLE;
    for (uint8_t i = 0; i < 4; ++i) {
        if (!c.inputFunctionKnown[i]) return Probe::Action::UNAVAILABLE;
        const uint16_t f = c.raw.inputFunctions[i];
        if (!(home ? f == 11 : f >= 8 && f <= 10)) continue;
        const auto& q = a.ioQualifications[i];
        if (q.purpose != IoPurpose::CONFIGURE || !q.input.externalTriggersInhibited || !ioQualificationCurrent(a, q, now))
            return Probe::Action::QUALIFICATION_REQUIRED;
    }
    return Probe::Action::OK;
}
Probe::Action submitParameterFrame(App& a, bool write, uint64_t now) {
    auto& s = a.parameterWrite; const auto& v = s.view;
    Rtu::BusRequest request;
    request.wire.length = !write ? ESS::buildReadRegisters(v.target.address, v.first, v.count, s.tx, sizeof(s.tx)) :
        ESS::buildWriteMultipleRegisters(v.target.address, v.first, v.words, v.count, s.tx, sizeof(s.tx));
    if (!request.wire.length) return Probe::Action::INVALID;
    request.wire.bytes = s.tx;
    request.wire.replyLength = write ? ESS::WRITE_RESPONSE_LEN : ESS::expectedReadRegistersLen(v.count);
    request.wire.responseTimeoutUs = a.serial.timing.responseTimeoutUs; request.wire.replyGapUs = a.serial.timing.replyGapUs;
    request.wire.deadlineUs = v.deadlineUs;
    request.expected.address = v.target.address; request.expected.target = v.target.id;
    request.expected.targetGeneration = v.target.generation;
    request.expected.function = write ? 16 : 3;
    request.expected.first = v.first; request.expected.count = v.count;
    request.validator = Rtu::essValidator();
    if (s.lease) {
        if (s.lease != a.commissioningLease || !a.owner.commissioningOwned()) return Probe::Action::INVALID;
        if (write) request.dispatchDeadlineUs = std::min(request.wire.deadlineUs, s.expiresUs);
        return admissionResult(a.owner.admitCommissioning(request, s.lease, now, s.request));
    }
    return admissionResult(a.owner.admit(request, now, s.request));
}

bool legalJogWords(App& a, const uint16_t* words) {
    const int16_t speed = static_cast<int16_t>(words[0]);
    const int32_t magnitude = speed < 0 ? -static_cast<int32_t>(speed) : speed;
    if (words[1] > Probe::VELOCITY_MAX_RAMP_WORD || words[2] > Probe::VELOCITY_MAX_RAMP_WORD || !speed)
        return false;
    if (magnitude > inputVelocityMaximumRpm(a)) { noteVelocityLimitsRefusal(a); return false; }
    return true;
}

Probe::Action dispatchParameterWrite(App& a, Probe::ParameterWriteView& v, uint32_t& operationId,
                                     uint64_t now, uint64_t lease = 0, uint64_t expiresUs = 0) {
    if (!a.nextOperationId || now > UINT64_MAX - 2 * REQUEST_US) return Probe::Action::INVALID;
    auto& s = a.parameterWrite;
    v.operationId = a.nextOperationId; v.startedUs = now; v.deadlineUs = now + 2 * REQUEST_US;
    s.~ParameterWriteSession(); new (&s) App::ParameterWriteSession();
    s.lease = lease; s.expiresUs = expiresUs;
    s.view = v; s.phase = 1;
    const auto admitted = submitParameterFrame(a, true, now);
    if (admitted != Probe::Action::OK) { s.~ParameterWriteSession(); new (&s) App::ParameterWriteSession(); return admitted; }
    s.view.pending = true;
    operationId = a.nextOperationId++; a.latestOperationId = operationId;
    return Probe::Action::OK;
}
Probe::Action startParameterWrite(App& a, const Probe::ParameterWriteRequest& r, uint32_t& operationId) {
    using Kind = Probe::ParameterWriteKind;
    auto& s = a.parameterWrite;
    a.settingsRefusal = Probe::SettingsRefusal();
    if (r.kind != Kind::HOME_RESTORE && r.kind != Kind::VELOCITY_RESTORE && r.kind != Kind::VELOCITY_SET)
        return Probe::Action::INVALID;
    if (s.view.pending || s.view.unsettled) return Probe::Action::BUSY;
    if (!platformReady) return Probe::Action::UNAVAILABLE;
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned() ||
        a.owner.needsRecovery() || uart.needsRecovery()) return Probe::Action::RECOVERY_REQUIRED;
    if (a.owner.active() || a.owner.pending() || a.owner.commissioningOwned() || a.discovery.owned ||
        reading(a) || acting(a) || groupSequencing(a) || a.motionProfile.view.pending ||
        a.monitorState.settings.enabled) return Probe::Action::BUSY;
    const uint8_t address = a.axis.target.address;
    if (!(a.knownTargets[address / 8] & (1U << (address % 8)))) return Probe::Action::UNAVAILABLE;
    if (axisReserved(a, address)) return Probe::Action::AXIS_CONFLICT;
    if (!a.nextOperationId) return Probe::Action::IDS_EXHAUSTED;
    const uint64_t now = uart.sample();
    if (enableSettling(a, address, now)) return Probe::Action::BUSY;
    const auto& feedback = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::FEEDBACK)];
    if (!motionProfileStationary(a, now) || !Probe::fresh(feedback, a.axis.target, now, a.observationAgeUs()) ||
        feedback.value.rawSpeed) return Probe::Action::UNAVAILABLE;
    Probe::ParameterWriteView v;
    v.kind = r.kind; v.target = a.axis.target; v.configurationGeneration = a.axis.generation;
    v.serialGeneration = a.serial.generation;
    const bool home = r.kind == Kind::HOME_RESTORE;
    if (r.kind == Kind::VELOCITY_SET) {
        // The prior read (wired bench 14 audit F6): a checked, qualified velocity
        // read of this binding and configuration generation, inside the age
        // option, and the restore source of the current host tuple (`velocity
        // restore` refuses a read from another tuple).
        const auto& prior = a.velocityParameters;
        const auto* source = findParameterSnapshot(a, false, prior.operationId);
        if (!prior.operationId || !Probe::sameTarget(prior.target, a.axis.target) || !a.axis.generation ||
            prior.configurationGeneration != a.axis.generation || !prior.provenance.qualified ||
            !prior.provenance.status || prior.provenance.latestUs > now ||
            !MotorControlRS::evidenceAgeValid(prior.provenance.attemptedUs, now, a.observationAgeUs()) ||
            !source || !Probe::sameTarget(source->target, a.axis.target) ||
            source->serialGeneration != a.serial.generation) {
            a.settingsRefusal.reason = "velocity_read_required"; a.settingsRefusal.readFirst = "velocity read";
            a.settingsRefusal.purpose = "configure"; a.settingsRefusal.terminal = -1;
            return Probe::Action::UNAVAILABLE;
        }
        if (!legalJogWords(a, r.words)) return Probe::Action::INVALID;
        // Inputs 8-10 run at the stored speed: none may read active, I/O must be fresh.
        const auto& io = a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
        const auto& c = a.configuration;
        for (uint8_t t = 0; t < 4; ++t) {
            const uint16_t f = c.raw.inputFunctions[t];
            if (f < 8 || f > 10) continue;
            const auto& q = a.ioQualifications[t];
            const uint16_t polarity = (c.raw.inputPolarity >> t) & 1u;
            bool active = false;
            if (!Probe::fresh(io, a.axis.target, now, a.observationAgeUs()) || io.value.unknownInputBits ||
                !effectiveInput(io.value.rawInputs, t, polarity, polarity, q.input.statusMapping, active) || active) {
                a.settingsRefusal.reason = active ? "input_active" : "input_state_stale"; a.settingsRefusal.readFirst = "read state";
                a.settingsRefusal.purpose = "configure"; a.settingsRefusal.terminal = static_cast<int8_t>(t);
                return Probe::Action::UNAVAILABLE;
            }
        }
    }
    const auto* snapshot = r.kind == Kind::VELOCITY_SET ? nullptr : findParameterSnapshot(a, home, r.snapshotId);
    // Same drive and binding, same host tuple; any other source is stale.
    if (r.kind != Kind::VELOCITY_SET && (!snapshot || !Probe::sameTarget(snapshot->target, a.axis.target) ||
        snapshot->serialGeneration != a.serial.generation)) return Probe::Action::UNAVAILABLE;
    const auto inputs = restoreInputs(a, home, now);
    if (inputs != Probe::Action::OK) return inputs;
    v.snapshotId = r.kind == Kind::VELOCITY_SET ? a.velocityParameters.operationId : r.snapshotId;
    v.first = home ? HOME_RESTORE_FIRST : VELOCITY_RESTORE_FIRST;
    v.count = home ? HOME_RESTORE_WORDS : VELOCITY_RESTORE_WORDS;
    std::memcpy(v.words, snapshot ? snapshot->words : r.words, v.count * sizeof(uint16_t));
    return dispatchParameterWrite(a, v, operationId, now);
}
// From the first accepted byte the words may have changed.
void parameterWriteEffects(App& a, const Probe::ParameterWriteView& v, uint64_t now) {
    const uint8_t address = v.target.address;
    // As a stored homing policy: expire prepared work, qualifications and the
    // generation; the position counter and the host scale are not changed.
    invalidateDriverAssumptions(a, address, 0, now, nullptr, ESS::DriverGroup::HOMING_AUXILIARY);
    if (v.kind == Probe::ParameterWriteKind::HOME_RESTORE) a.homingParameters.operationId = 0;
    else a.velocityParameters.operationId = 0;
}
void finishParameterWrite(App::ParameterWriteSession& s, const char* error, uint64_t now) {
    auto& v = s.view;
    v.pending = false; v.finishedUs = now; v.error = error; s.phase = 0;
    v.ok = !std::strcmp(error, "none");
    // Unknown execution without a checked readback: the stored words are unknown.
    v.unsettled = v.execution == MotorControlRS::ActionExecution::UNKNOWN && !v.readbackKnown;
}
void cancelInvalidParameterWrite(App& a, uint64_t now) {
    auto& s = a.parameterWrite;
    if (!s.view.pending) return;
    if (s.lease && (a.commissioningLease != s.lease || !a.owner.commissioningOwned() ||
        a.witness.lease != s.lease || a.bindingGeneration != a.witness.view.binding ||
        (s.phase == 1 && !a.owner.txAccepted(s.request) &&
         (now >= s.expiresUs || now < s.view.startedUs || s.view.configurationGeneration != a.axis.generation))))
        s.view.cancelled = true;
    if (!Probe::sameTarget(s.view.target, a.axis.target) || s.view.serialGeneration != a.serial.generation)
        s.view.cancelled = true;
    if (s.view.cancelled && s.request.owner && !a.owner.txAccepted(s.request)) a.owner.cancelUnsent(s.request, now);
}
// A stop on this address ends unsent work; a frame on the wire settles first.
void cancelParameterWrite(App& a, uint8_t address, uint64_t now) {
    auto& s = a.parameterWrite;
    if (!s.view.pending || s.view.target.address != address) return;
    s.view.cancelled = true;
    if (s.request.owner && !a.owner.txAccepted(s.request)) a.owner.cancelUnsent(s.request, now);
}
void serviceParameterWrite(App& a, uint64_t now) {
    using namespace MotorControlRS;
    auto& s = a.parameterWrite; auto& v = s.view;
    if (!v.pending) return;
    const bool stale = !Probe::sameTarget(v.target, a.axis.target) || v.serialGeneration != a.serial.generation;
    if (s.request.owner) {
        const std::size_t accepted = a.owner.txAccepted(s.request);
        if (s.phase == 1 && accepted && v.execution == ActionExecution::NOT_TRANSMITTED) {
            v.execution = ActionExecution::UNKNOWN;
            parameterWriteEffects(a, v, now);
        }
        if ((v.cancelled || stale) && !accepted) a.owner.cancelUnsent(s.request, now);
        const auto* result = a.owner.result(s.request);
        if (!result) return;
        const auto& t = result->transport;
        auto& evidence = s.phase == 1 ? v.writeEvidence : v.readEvidence;
        copyStageEvidence(evidence, *result, s.phase == 1 ? 0 : 1, now);
        const bool timely = t.closureQualified && t.closureEarliestUs <= t.closureLatestUs && t.closureLatestUs <= v.deadlineUs;
        const bool checked = result->outcome == Rtu::Outcome::SUCCESS && t.reason == Rtu::Reason::FRAME &&
            timely && t.txComplete && !result->executionUnknown;
        if (s.phase == 1) {
            if (t.reason == Rtu::Reason::FRAME)
                evidence.status = ESS::parseWriteMultipleRegisters(result->raw, t.rxLength, v.target.address,
                                                                   v.first, v.count, &evidence.frameError);
            const bool rejected = timely && evidence.responseConfirmed && !evidence.executionUnknown &&
                evidence.status.code == Err::EXCEPTION && evidence.status.detail >= 1 && evidence.status.detail <= 7 &&
                evidence.status.detail != 5;
            const bool wasSent = v.execution != ActionExecution::NOT_TRANSMITTED;
            v.execution = !t.txAccepted && !result->executionUnknown ? ActionExecution::NOT_TRANSMITTED :
                checked && evidence.status ? ActionExecution::ACKNOWLEDGED : rejected ? ActionExecution::REJECTED : ActionExecution::UNKNOWN;
            if (!wasSent && v.execution != ActionExecution::NOT_TRANSMITTED) parameterWriteEffects(a, v, now);
        } else {
            std::size_t count = 0; uint16_t words[6] = {};
            if (t.reason == Rtu::Reason::FRAME)
                evidence.status = ESS::parseRegisters(result->raw, t.rxLength, v.target.address, v.count,
                    words, 6, count, &evidence.frameError);
            v.readbackKnown = checked && evidence.status && count == v.count;
            if (v.readbackKnown) std::memcpy(v.readback, words, sizeof(v.readback));
        }
        a.owner.release(s.request); s.request = Rtu::RequestId();
        if (v.cancelled || stale) { v.cancelled = true; finishParameterWrite(s, "cancelled", now); return; }
        if (s.phase == 2) {
            const bool match = v.readbackKnown && std::memcmp(v.readback, v.words, v.count * sizeof(uint16_t)) == 0;
            finishParameterWrite(s, match ? "none" : v.readbackKnown ? "readback_mismatch" : "readback_failed", now);
            return;
        }
        if (v.execution != ActionExecution::ACKNOWLEDGED) {
            finishParameterWrite(s, v.execution == ActionExecution::REJECTED ? "write_rejected" :
                v.execution == ActionExecution::NOT_TRANSMITTED ? "write_not_transmitted" : "write_unknown", now);
            return;
        }
        s.phase = 2;
    }
    if (v.cancelled || stale) { v.cancelled = true; finishParameterWrite(s, "cancelled", now); return; }
    if (now >= v.deadlineUs) { finishParameterWrite(s, "deadline", now); return; }
    if (s.phase != 2 || s.request.owner || a.owner.needsRecovery() || uart.needsRecovery()) return;
    const auto admitted = submitParameterFrame(a, false, now);
    if (admitted != Probe::Action::OK && admitted != Probe::Action::QUEUE_FULL && admitted != Probe::Action::RESULTS_FULL)
        finishParameterWrite(s, "readback_admission", now);
}
Probe::Action parameterWriteCommand(void* context, const Probe::ParameterWriteRequest* request,
                                    Probe::ParameterWriteView& out) {
    // The console restore and JOG routes call the same exports as firmware.
    App& a = *static_cast<App*>(context);
    Probe::Action result = Probe::Action::OK;
    uint32_t id = 0;
    if (!request) {}
    else if (request->kind == Probe::ParameterWriteKind::HOME_RESTORE)
        result = consoleResult(restoreHomingParameters(request->snapshotId, id));
    else if (request->kind == Probe::ParameterWriteKind::VELOCITY_RESTORE)
        result = consoleResult(restoreVelocityParameters(request->snapshotId, id));
    else if (request->kind == Probe::ParameterWriteKind::VELOCITY_SET)
        result = consoleResult(setJogParameters(static_cast<int16_t>(request->words[0]), request->words[1], request->words[2], id));
    else result = startParameterWrite(a, *request, id); // NONE: refused there.
    out = a.parameterWrite.view;
    return result;
}
