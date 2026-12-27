// SPDX-License-Identifier: MIT
// Included inside the standalone application's private namespace.
// Only the active 0x0024 pair. This session never owns a move or a start.
using PairStep = App::TargetPairSession::Step;
using PairKind = Probe::TargetPairKind;
using PairState = Probe::TargetPairState;
constexpr uint16_t PAIR_FIRST = ESS::Registers::POSITION_PULSES;
constexpr uint16_t PAIR_COUNT = 2;

bool samePair(const uint16_t* a, const uint16_t* b) {
    return a[0] == b[0] && a[1] == b[1];
}
void copyPair(uint16_t (&to)[2], const uint16_t* from) {
    to[0] = from[0]; to[1] = from[1];
}
// The isolated pair check uses the bench's one-second observation bound,
// even when ordinary cached observations have no age-only expiry.
bool pairPrerequisites(App& a, uint64_t now, uint64_t& dispatch) {
    const auto& id = a.identity;
    if (!knownTarget(a, a.axis.target.address) || !expectedIdentity(id, a.axis.target.address) ||
        !identityFresh(a, id, a.axis.target, now) || id.provenance.attemptedUs > id.provenance.earliestUs ||
        id.provenance.earliestUs > id.provenance.latestUs || a.configuration.raw.wordOrder ||
        !a.configuration.wordOrderKnown || a.configuration.wordOrder != ESS::WordOrder::HIGH_WORD_FIRST ||
        a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)].value.unknownOutputBits ||
        enableSettling(a, id.target.address, now) || !singleSettingPolicy(a, now)) return false;
    // An inverted protection input needs a known status mapping even if
    // the wiring declaration and reported zero would pass the passive path.
    auto& p = a.driverPrerequisites;
    for (uint8_t i = 0; i < 4 && !p.ioLevelsQualified; ++i)
        if (protectionFunction(a.configuration.raw.inputFunctions[i]) && (a.configuration.raw.inputPolarity & (1u << i)) &&
            settingsInputFacts(a, IoPurpose::CONFIGURE, p, now).result != SettingsInputs::PERMITTED) return false;
    if (a.options.benchIo) {
        const auto& outputs = benchView(a);
        if (!outputs.ready || anyOutputActive(outputs)) return false;
    }
    const auto oldest = std::min(id.provenance.attemptedUs, std::min(p.stationaryEarliestUs, p.triggerEarliestUs));
    const auto age = p.maxAgeUs ? std::min<uint64_t>(p.maxAgeUs, 1000000) : 1000000;
    dispatch = std::min(MotorControlRS::evidenceAgeDeadline(oldest, age),
        MotorControlRS::evidenceAgeDeadline(p.ioQualificationUs, p.ioQualificationMaxAgeUs));
    return now >= oldest && now < dispatch;
}
bool pairConfigurationMatches(const App& a) {
    return a.pairPin.dip == a.identity.rawDip &&
        !std::memcmp(&a.pairPin.configuration, &a.configuration.raw, sizeof(a.pairPin.configuration));
}
bool pairCurrent(const App& a, const Probe::TargetPairResult& v) {
    return Probe::sameTarget(a.axis.target, v.target) && a.bindingGeneration == v.target.generation &&
        a.axis.generation == v.configurationGeneration && a.serial.generation == v.serialGeneration &&
        a.serial.activeKnown && !a.serial.blocked && !a.configuration.raw.wordOrder && a.configuration.wordOrderKnown &&
        a.configuration.wordOrder == v.wordOrder && pairConfigurationMatches(a);
}
const uint16_t* pairDestination(const Probe::TargetPairResult& v) {
    return v.request.kind == PairKind::UPDATE ? v.candidate : v.original;
}
Probe::Action submitPairFrame(App& a, PairStep step, uint64_t now, uint64_t dispatch) {
    auto& s = a.targetPair;
    const auto& v = s.view;
    s.step = step;
    const bool write = step == PairStep::WRITE;
    Rtu::BusRequest r;
    r.wire.length = write ?
        ESS::buildWriteMultipleRegisters(v.target.address, PAIR_FIRST, pairDestination(v), PAIR_COUNT, s.tx, sizeof(s.tx)) :
        ESS::buildReadRegisters(v.target.address, PAIR_FIRST, PAIR_COUNT, s.tx, sizeof(s.tx));
    if (!r.wire.length) return Probe::Action::INVALID;
    r.wire.bytes = s.tx;
    r.wire.replyLength = write ? ESS::WRITE_RESPONSE_LEN : ESS::expectedReadRegistersLen(PAIR_COUNT);
    r.wire.responseTimeoutUs = a.serial.timing.responseTimeoutUs;
    r.wire.replyGapUs = a.serial.timing.replyGapUs;
    r.wire.deadlineUs = v.deadlineUs;
    r.dispatchDeadlineUs = std::min(dispatch, v.deadlineUs);
    r.expected.address = v.target.address; r.expected.target = v.target.id;
    r.expected.targetGeneration = v.target.generation;
    r.expected.function = write ? 16 : 3; r.expected.first = PAIR_FIRST; r.expected.count = PAIR_COUNT;
    r.validator = Rtu::essValidator();
    return admissionResult(a.owner.admit(r, now, s.request));
}
Probe::Action startTargetPair(void* context, uint32_t commandId, const Probe::TargetPairRequest& request,
                              uint32_t& operationId) {
    using Probe::Action;
    auto& a = *static_cast<App*>(context);
    auto& s = a.targetPair;
    auto& pin = a.pairPin;
    a.settingsRefusal = Probe::SettingsRefusal();
    const bool update = request.kind == PairKind::UPDATE;
    if (!ESS::isValidAddress(request.address) || request.kind > PairKind::SETTLE ||
        (update ? request.sourceId != 0 : !request.sourceId || request.expected || request.target))
        return Action::INVALID;
    if (!request.triggersInhibited) return Action::QUALIFICATION_REQUIRED;
    if (s.view.operationId) return s.view.pending ? Action::BUSY : Action::RESULTS_FULL;
    if (groupBusy(a) || reservedExceptPair(a)) return Action::BUSY;
    if (!platformReady || !a.serial.activeKnown || a.serial.blocked || a.owner.needsRecovery() || uart.needsRecovery())
        return Action::RECOVERY_REQUIRED;
    // Keep room for a stop. A changing update also needs a fresh identity,
    // configuration, state and a separately requested inverse.
    const uint32_t following = update && request.expected != request.target ? 5 : 1;
    if (!a.nextOperationId || a.nextOperationId > UINT32_MAX - following) return Action::IDS_EXHAUSTED;
    if (request.address != a.axis.target.address || a.axis.target.id != request.address ||
        a.axis.target.generation != a.bindingGeneration || !a.serial.generation ||
        !a.configuration.wordOrderKnown) return Action::UNAVAILABLE;
    if (a.configuration.wordOrder != ESS::WordOrder::HIGH_WORD_FIRST) return Action::UNSUPPORTED;
    uint16_t expected[2] = {}, candidate[2] = {};
    if (update) {
        if (pairHeld(a)) return Action::UNRESOLVED;
        if (!ESS::encodeInt32(request.expected, a.configuration.wordOrder, expected, 2) ||
            !ESS::encodeInt32(request.target, a.configuration.wordOrder, candidate, 2) ||
            !profileTargetInRange(expected, a.configuration.wordOrder) ||
            !profileTargetInRange(candidate, a.configuration.wordOrder)) return Action::TARGET_RANGE;
    } else {
        if (pin.sourceId != request.sourceId || pin.target.address != request.address ||
            pin.serialGeneration != a.serial.generation || !pairConfigurationMatches(a)) return Action::UNAVAILABLE;
        if (!profileTargetInRange(pin.original, a.configuration.wordOrder) ||
            !profileTargetInRange(pin.candidate, a.configuration.wordOrder)) return Action::TARGET_RANGE;
        // Transport recovery can establish a new read-only observation. It
        // never transfers permission to write through an old generation.
        if (request.kind == PairKind::RESTORE && (pin.state != PairState::RESTORE_DUE ||
            !Probe::sameTarget(pin.target, a.axis.target) || pin.configurationGeneration != a.axis.generation))
            return Action::UNRESOLVED;
    }
    const uint64_t now = uart.sample();
    uint64_t dispatch = 0;
    if (!pairPrerequisites(a, now, dispatch))
        return a.settingsRefusal.reason ? Action::QUALIFICATION_REQUIRED : Action::UNAVAILABLE;
    if (now > UINT64_MAX - SETTINGS_UPDATE_US) return Action::INVALID;
    auto& v = s.view;
    v.request = request; v.operationId = a.nextOperationId; v.sourceId = pin.sourceId; v.state = pin.state;
    v.target = a.axis.target; v.configurationGeneration = a.axis.generation; v.serialGeneration = a.serial.generation;
    v.startedUs = now; v.deadlineUs = now + SETTINGS_UPDATE_US;
    if (update) copyPair(v.candidate, candidate);
    else {
        copyPair(v.original, pin.original); copyPair(v.candidate, pin.candidate);
        copyPair(v.last, pin.last); v.lastKnown = true;
    }
    const auto admitted = submitPairFrame(a, PairStep::PRIOR, now, dispatch);
    if (admitted != Action::OK) {
        s.~TargetPairSession(); new (&s) App::TargetPairSession();
        return admitted;
    }
    if (update) { pin.configuration = a.configuration.raw; pin.dip = a.identity.rawDip; }
    v.pending = true; s.serialTuple = a.serial.active; s.commandId = commandId;
    operationId = a.latestOperationId = a.nextOperationId++;
    return Action::OK;
}
void finishPair(App& a, uint64_t now, const char* error = nullptr) {
    auto& v = a.targetPair.view;
    v.finishedUs = now; v.pending = false; v.ok = !error;
    v.error = error ? error : "none";
    auto& pin = a.pairPin;
    if (v.state == PairState::RESTORED || v.state == PairState::NONE) pin = App::PairPin();
    else {
        pin.state = v.state;
        if (v.lastKnown) copyPair(pin.last, v.last);
    }
}
void cancelTargetPair(App& a, uint64_t now) {
    auto& s = a.targetPair;
    s.view.cancelled = true;
    if (s.request.owner && !a.owner.txAccepted(s.request)) a.owner.cancelUnsent(s.request, now);
}
// The first accepted write byte ends every stored-setup witness. The raw
// start-speed word is outside this window. Never renew a revoked relation.
void pairWriteEffects(App& a, uint64_t now) {
    auto& v = a.targetPair.view;
    if (v.execution != MotorControlRS::ActionExecution::NOT_TRANSMITTED) return;
    v.execution = MotorControlRS::ActionExecution::UNKNOWN;
    v.state = PairState::UNRESOLVED;
    a.pairPin.state = v.state;
    invalidatePositionProfile(a, v.target.address);
    invalidateObservations(a, v.target.address, now);
    invalidateMemberConfiguration(a, v.target.address, now);
    a.movePrerequisites = ESS::MovePrerequisites();
}
void cancelInvalidTargetPair(App& a, uint64_t now) {
    auto& s = a.targetPair;
    auto& v = s.view;
    if (!v.pending) return;
    const bool sent = a.owner.txAccepted(s.request) != 0;
    if (sent && s.step == PairStep::WRITE) pairWriteEffects(a, now);
    uint64_t expires = 0;
    if (v.cancelled) return;
    if (!pairCurrent(a, v)) v.error = "binding_changed";
    else if (!sent && now >= v.deadlineUs) v.error = "deadline";
    else if (!sent && s.step != PairStep::READBACK && !pairPrerequisites(a, now, expires))
        v.error = "prerequisites_expired";
    else return;
    cancelTargetPair(a, now);
}

void collectPairReply(App& a, const Rtu::Completion& result, uint64_t now) {
    using namespace MotorControlRS;
    const auto step = a.targetPair.step;
    auto& v = a.targetPair.view;
    const bool write = step == PairStep::WRITE;
    const bool prior = step == PairStep::PRIOR;
    auto& e = prior ? v.priorEvidence : write ? v.writeEvidence : v.readEvidence;
    copyStageEvidence(e, result, static_cast<uint8_t>(step), now);
    const bool timely = e.qualified && e.earliestUs <= e.latestUs && e.latestUs <= v.deadlineUs;
    const bool checked = result.outcome == Rtu::Outcome::SUCCESS && timely && e.txComplete && !e.executionUnknown;
    if (write) {
        if (e.txAccepted || e.executionUnknown) pairWriteEffects(a, now);
        if (e.event == ReadEventKind::FRAME)
            e.status = ESS::parseWriteMultipleRegisters(e.raw, e.length, v.target.address, PAIR_FIRST, PAIR_COUNT, &e.frameError);
        if (checked && e.status) v.execution = ActionExecution::ACKNOWLEDGED;
        else if (timely && e.responseConfirmed && !e.executionUnknown && e.status.code == Err::EXCEPTION &&
                 e.status.detail >= 1 && e.status.detail <= 7 && e.status.detail != 5) {
            // A protocol rejection cannot establish atomic rollback of both words.
            v.execution = ActionExecution::REJECTED;
        }
        return;
    }
    std::size_t count = 0;
    uint16_t words[2] = {};
    if (e.event == ReadEventKind::FRAME)
        e.status = ESS::parseRegisters(e.raw, e.length, v.target.address, PAIR_COUNT, words, 2, count, &e.frameError);
    if (!checked || !e.status || count != PAIR_COUNT) return;
    if (prior) { copyPair(v.before, words); v.priorKnown = true; }
    else { copyPair(v.readback, words); v.readbackKnown = true; }
    copyPair(v.last, words); v.lastKnown = true;
    const auto address = v.target.address;
    const auto* member = groupMember(a, address);
    const auto& profile = a.motionProfile.view;
    if ((profile.address == address && profile.ok && !samePair(profile.current + 4, words)) ||
        (a.rememberedMoveGeneration && !samePair(a.rememberedMoveWords + 3, words)) ||
        (member && member->storedKnown && !samePair(member->storedWords + 3, words)) ||
        (member && member->profile.view.ok && !samePair(member->profile.view.current + 4, words)))
        invalidatePositionProfile(a, address);
    if (prior && v.request.kind != PairKind::UPDATE && !samePair(words, v.candidate))
        v.state = PairState::UNRESOLVED;
}

void pairAfterPrior(App& a, uint64_t now) {
    auto& v = a.targetPair.view;
    if (!v.priorKnown) { finishPair(a, now, "prior_read"); return; }
    if (v.request.kind == PairKind::SETTLE) {
        if (!samePair(v.before, v.original)) {
            finishPair(a, now, "original_not_confirmed");
            return;
        }
        v.state = PairState::RESTORED;
        finishPair(a, now);
        return;
    }
    if (v.request.kind == PairKind::UPDATE) {
        int32_t before = 0;
        if (!ESS::decodeInt32(v.before, 2, v.wordOrder, before) || before != v.request.expected) {
            finishPair(a, now, "prior_mismatch"); return;
        }
        v.sourceId = v.operationId;
        copyPair(v.original, v.before);
        if (samePair(v.original, v.candidate)) { v.unchanged = true; finishPair(a, now); return; }
        auto& pin = a.pairPin;
        pin.sourceId = v.sourceId; pin.target = v.target;
        pin.configurationGeneration = v.configurationGeneration; pin.serialGeneration = v.serialGeneration;
        copyPair(pin.original, v.original); copyPair(pin.candidate, v.candidate); copyPair(pin.last, v.before);
    } else if (!samePair(v.before, v.candidate)) {
        finishPair(a, now, "prior_mismatch"); return;
    }
    uint64_t dispatch = 0;
    if (!pairPrerequisites(a, now, dispatch)) { finishPair(a, now, "prerequisites_expired"); return; }
    if (now >= v.deadlineUs || submitPairFrame(a, PairStep::WRITE, now, dispatch) != Probe::Action::OK)
        finishPair(a, now, "admission");
}

// Settle the borrowed frame first, even when a stop ends the procedure.
void serviceTargetPair(App& a, uint64_t now) {
    auto& s = a.targetPair;
    auto& v = s.view;
    if (!v.pending) return;
    if (s.step == PairStep::WRITE && a.owner.txAccepted(s.request)) pairWriteEffects(a, now);
    const auto* completion = a.owner.result(s.request);
    if (!completion) return;
    collectPairReply(a, *completion, now);
    a.owner.release(s.request); s.request = Rtu::RequestId();
    if (v.cancelled || !pairCurrent(a, v)) {
        const char* reason = v.cancelled ? "cancelled" : "binding_changed";
        v.cancelled = true;
        finishPair(a, now, std::strcmp(v.error, "none") ? v.error : reason);
        return;
    }
    if (s.step == PairStep::PRIOR) { pairAfterPrior(a, now); return; }
    if (s.step == PairStep::WRITE) {
        if (v.execution != MotorControlRS::ActionExecution::ACKNOWLEDGED) { finishPair(a, now, "write"); return; }
        if (now >= v.deadlineUs || submitPairFrame(a, PairStep::READBACK, now, v.deadlineUs) != Probe::Action::OK)
            finishPair(a, now, "readback_failed");
        return;
    }
    if (!v.readbackKnown) { finishPair(a, now, "readback_failed"); return; }
    if (!samePair(v.readback, pairDestination(v))) { finishPair(a, now, "readback_mismatch"); return; }
    v.state = v.request.kind == PairKind::UPDATE ? PairState::RESTORE_DUE : PairState::RESTORED;
    finishPair(a, now);
}
