// SPDX-License-Identifier: MIT
// Included inside the standalone application's private namespace.
// Explicit profile snapshot/restoration uses the normal owner and typed codecs.
bool submitMotionProfile(App& a, App::MotionProfileState& session, bool write, uint64_t now) {
    auto& view = session.view;
    Rtu::BusRequest request;
    if (write) {
        ESS::PositionProfile original;
        original.startSpeed = view.original[0];
        original.accelerationTime = view.original[1];
        original.decelerationTime = view.original[2];
        original.speed = view.original[3];
        if (!ESS::decodeUint32(view.original + 4, 2, a.configuration.wordOrder, original.targetBits)) return false;
        request.wire.length = ESS::buildWritePositionProfile(view.address, original,
            a.configuration.wordOrder, view.tx, sizeof(view.tx));
    } else {
        request.wire.length = ESS::buildReadPositionProfile(view.address, view.tx, sizeof(view.tx));
    }
    view.txLength = request.wire.length;
    request.wire.bytes = view.tx;
    request.wire.replyLength = write ? ESS::WRITE_RESPONSE_LEN : ESS::expectedReadRegistersLen(6);
    request.wire.responseTimeoutUs = a.serial.timing.responseTimeoutUs;
    request.wire.replyGapUs = a.serial.timing.replyGapUs;
    request.wire.deadlineUs = view.deadlineUs;
    request.expected.address = request.expected.target = view.address;
    request.expected.targetGeneration = a.bindingGeneration;
    request.expected.function = write ? 16 : 3;
    request.expected.first = write ? 0x0021 : 0x0020;
    request.expected.count = write ? 5 : 6;
    request.validator = Rtu::essValidator();
    return request.wire.length && a.owner.admit(request, now, session.request) == Rtu::BusAdmission::ACCEPTED;
}
Probe::Action motionProfileOperation(App& a, App::MotionProfileState& session, Probe::MotionProfileCommand command, Probe::MotionProfileView& out) {
    if (command > Probe::MotionProfileCommand::FORGET) return Probe::Action::INVALID;
    auto& view = session.view;
    out = view;
    if (command == Probe::MotionProfileCommand::INSPECT) return Probe::Action::OK;
    if (command == Probe::MotionProfileCommand::FORGET) {
        if (pairHeld(a)) return Probe::Action::BUSY;
        if (view.restoreUnsettled || view.pending || session.request.owner || a.owner.active() || a.owner.pending() ||
            a.owner.recovering() || a.owner.configurationOwned() || a.owner.commissioningOwned() ||
            a.discovery.owned || a.serial.configuring || a.runner.busy() || a.runner.transmitEnabled() ||
            reading(a) || acting(a) || a.monitorState.settings.enabled || a.persistenceCapture ||
            a.persistenceRequest.owner || a.persistenceReadRequest.owner || a.commissioningRequest.owner)
            return Probe::Action::BUSY;
        // Explicit local snapshot release never restores parameters, repairs
        // transport or clears physical uncertainty/retained operation results.
        session.~MotionProfileState(); new (&session) App::MotionProfileState();
        out = session.view; return Probe::Action::OK;
    }
    if (!platformReady || !a.serial.activeKnown || a.serial.blocked || a.owner.needsRecovery() || uart.needsRecovery())
        return Probe::Action::RECOVERY_REQUIRED;
    if (view.pending || a.owner.active() || a.owner.pending() || a.owner.configurationOwned() ||
        a.owner.commissioningOwned() || a.discovery.owned || reading(a) || acting(a) || a.monitorState.settings.enabled ||
        groupSequencing(a))
        return Probe::Action::BUSY;
    if (!a.configuration.operationId || !Probe::sameTarget(a.configuration.target, a.axis.target) ||
        !(a.knownTargets[a.axis.target.address / 8] & (1U << (a.axis.target.address % 8))))
        return Probe::Action::UNAVAILABLE;
    const bool restore = command == Probe::MotionProfileCommand::RESTORE;
    const bool reconcile = view.restoreUnsettled;
    const bool retainWrite = !restore && view.writeTxLength;
    if (restore && reconcile) return Probe::Action::BUSY;
    // Preserve the original snapshot; never silently replace it after rebinding.
    if (view.saved && !motionProfileEndpoint(a, session) && !(reconcile && view.address == a.axis.target.address &&
        std::memcmp(&session.configuration, &a.configuration.raw, sizeof(session.configuration)) == 0))
        return Probe::Action::UNAVAILABLE;
    if (restore && (!a.configuration.wordOrderKnown || !motionProfileEndpoint(a, session) || !motionProfileStationary(a, nowUs()) ||
        axisReserved(a, a.axis.target.address))) return Probe::Action::UNAVAILABLE;
    if (restore && !profileTargetInRange(view.original + 4, a.configuration.wordOrder)) {
        return Probe::Action::TARGET_RANGE;
    }
    if (!view.saved) session.configuration = a.configuration.raw;
    view.address = a.axis.target.address;
    view.generation = a.axis.generation;
    view.serialGeneration = a.serial.generation;
    session.bindingGeneration = a.bindingGeneration;
    view.deadlineUs = nowUs() + REQUEST_US;
    view.phase = restore ? Probe::MotionProfilePhase::RESTORE :
        reconcile ? Probe::MotionProfilePhase::READBACK : Probe::MotionProfilePhase::READ;
    view.pending = true;
    view.ok = view.restored = false;
    view.error = "none";
    view.rxLength = 0; view.txAccepted = 0; view.txComplete = false;
    // A new read owns its own transport failure; only the retained restoration
    // write's UNKNOWN survives into a fresh read attempt.
    view.executionUnknown = retainWrite && view.writeExecutionUnknown;
    if (!retainWrite) {
        view.writeReplyLength = view.writeTxLength = 0; view.writeTxAccepted = 0;
        view.writeTxComplete = view.writeQualified = view.writeExecutionUnknown = false;
        view.writeEarliestUs = view.writeLatestUs = view.writeDeliveredUs = 0;
        view.writeDeadlineUs = restore ? view.deadlineUs : 0;
        view.writeConfigurationGeneration = restore ? view.generation : 0;
        view.writeSerialGeneration = restore ? view.serialGeneration : 0;
        view.writeBindingGeneration = restore ? session.bindingGeneration : 0;
        view.executionUnknown = false;
    }
    view.deliveredUs = 0;
    view.closureQualified = false;
    view.closureEarliestUs = view.closureLatestUs = 0;
    if (!submitMotionProfile(a, session, restore, nowUs())) {
        view.pending = false;
        view.error = "admission";
        out = view;
        return Probe::Action::FAILED;
    }
    out = view;
    return Probe::Action::OK;
}
Probe::Action motionProfileCommand(void* context, Probe::MotionProfileCommand command, Probe::MotionProfileView& out) {
    App& a = *static_cast<App*>(context);
    const auto result = motionProfileOperation(a, a.motionProfile, command, out);
    out.bindingGeneration = a.motionProfile.bindingGeneration;
    // A saved snapshot can outlive selection. Never attach a different drive's facts.
    if (out.address == a.axis.target.address && out.bindingGeneration == a.bindingGeneration) {
        out.startSpeedRelationRequired = a.positionStartSpeedRelationRequired;
        uint16_t minimum = 0;
        out.startSpeedRelationValid = out.startSpeedRelationRequired && positionStartingSpeed(a, uart.sample(), minimum);
        if (out.startSpeedRelationValid) out.relationQualifiedUs = a.positionStartSpeedRelation.qualifiedUs;
    }
    return result;
}
// The word order belongs to the configuration of the session's own target: the
// selected axis or one drive-group member. Only the selected axis restores.
void serviceMotionProfile(App& a, App::MotionProfileState& session, uint64_t now,
                          const ESS::ConfigObservation& configuration) {
    auto& view = session.view;
    if (!view.pending) return;
    // Invalidate once as soon as this parameter write may have applied, even
    // while its physical transmission or response is still being settled.
    if (view.phase == Probe::MotionProfilePhase::RESTORE && !view.restoreUnsettled &&
        a.owner.txAccepted(session.request)) {
        view.restoreUnsettled = true;
        // Staging speed/ramp/target words does not change the position counter
        // or coordinate scale. Expire prepared work and current-position evidence
        // while retaining the established host zero and coordinate limits.
        a.axis.generation = !a.axis.generation || a.axis.generation == UINT32_MAX ? 0 : a.axis.generation + 1;
        a.coordinateReference = MotorControlRS::AxisReference();
        a.simpleEndpointKnown = false;
        view.generation = a.axis.generation;
        a.movePrerequisites = ESS::MovePrerequisites(); a.velocityPrerequisites = ESS::VelocityPrerequisites();
        a.homePrerequisites = ESS::HomePrerequisites(); a.positionClearQualification = PositionClearQualification();
        invalidateMemberConfiguration(a, view.address, now); // The same drive as a group member.
    }
    const auto* result = a.owner.result(session.request);
    if (!result) return;
    view.txComplete = result->transport.txComplete;
    view.deliveredUs = now;
    view.txAccepted = result->transport.txAccepted;
    view.executionUnknown = view.executionUnknown || result->executionUnknown;
    view.rxLength = std::min<std::size_t>(result->transport.rxLength, sizeof(view.rx));
    std::memcpy(view.rx, result->raw, view.rxLength);
    view.closureQualified = result->transport.closureQualified;
    view.closureEarliestUs = result->transport.closureEarliestUs;
    view.closureLatestUs = result->transport.closureLatestUs;
    const bool valid = result->outcome == Rtu::Outcome::SUCCESS && view.closureQualified &&
        view.closureLatestUs <= view.deadlineUs && result->transport.txComplete;
    a.owner.release(session.request);
    session.request = Rtu::RequestId();
    if (view.phase == Probe::MotionProfilePhase::RESTORE) {
        view.writeTxLength = view.txLength;
        std::memcpy(view.writeTx, view.tx, view.txLength);
        view.writeTxComplete = view.txComplete;
        view.writeTxAccepted = view.txAccepted;
        view.writeQualified = view.closureQualified;
        view.writeExecutionUnknown = view.executionUnknown;
        view.writeEarliestUs = view.closureEarliestUs;
        view.writeLatestUs = view.closureLatestUs;
        view.writeDeliveredUs = now;
        view.writeReplyLength = std::min(view.rxLength, sizeof(view.writeReply));
        std::memcpy(view.writeReply, view.rx, view.writeReplyLength);
    }
    if (!valid) {
        view.pending = false;
        view.error = "transaction";
        return;
    }
    if (view.phase == Probe::MotionProfilePhase::RESTORE) {
        view.phase = Probe::MotionProfilePhase::READBACK;
        view.rxLength = 0;
        view.txAccepted = 0;
        view.deliveredUs = 0;
        view.txComplete = view.closureQualified = false;
        view.closureEarliestUs = view.closureLatestUs = 0;
        if (!submitMotionProfile(a, session, false, now)) {
            view.pending = false;
            view.error = "readback_admission";
        }
        return;
    }
    ESS::PositionProfile parsed;
    if (!ESS::parsePositionProfile(view.rx, view.rxLength, view.address, configuration.wordOrder, parsed)) {
        view.pending = false;
        view.error = "decode";
        return;
    }
    uint16_t words[6] = {parsed.startSpeed, parsed.accelerationTime, parsed.decelerationTime, parsed.speed, 0, 0};
    if (!ESS::encodeUint32(parsed.targetBits, configuration.wordOrder, words + 4, 2)) {
        view.pending = false;
        view.error = "word_order";
        return;
    }
    // Selected, settings and member reads publish only to their own session.
    // Revoke contradicted facts before recording this checked observation.
    auto& pin = a.pairPin;
    if (pin.state != Probe::TargetPairState::NONE && pin.target.address == view.address) {
        // A profile read can contradict an inverse, never settle it.
        std::memcpy(pin.last, words + 4, sizeof(pin.last));
        if (std::memcmp(pin.last, pin.candidate, sizeof(pin.last)))
            pin.state = Probe::TargetPairState::UNRESOLVED;
    }
    if (contradictsStartSpeed(a, view.address, words[0])) contradictPositionStartSpeed(a, view.address);
    else if (storedMoveDiffers(a, view.address, words + 1)) storedWordsChanged(a, view.address);
    session.startSpeedSuperseded = false;
    std::memcpy(view.current, words, sizeof(words));
    if (&session == &a.motionProfile) {
        std::memcpy(a.rememberedMoveWords, words + 1, sizeof(a.rememberedMoveWords));
        a.rememberedMoveGeneration = a.axis.generation;
        a.rememberedMoveBinding = a.bindingGeneration; a.rememberedMoveSerial = a.serial.generation;
    }
    if (!view.saved) {
        std::memcpy(view.original, words, sizeof(words));
        view.saved = true;
    }
    view.pending = false;
    if (view.phase == Probe::MotionProfilePhase::READBACK &&
        // Restore owns only 0x0021/5. An independently selected start speed is
        // still displayed, but cannot prevent settlement of these five words.
        std::memcmp(view.original + 1, view.current + 1, sizeof(view.original) - sizeof(view.original[0]))) {
        view.error = "readback_mismatch";
        return;
    }
    if (view.phase == Probe::MotionProfilePhase::READBACK &&
        (!motionProfileStationary(a, now) || ((view.writeExecutionUnknown || !view.writeQualified || !view.writeTxComplete) &&
         a.stateCache.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)].observedEarliestUs < view.writeDeliveredUs))) {
        view.error = "stationary_required";
        return;
    }
    view.restored = view.phase == Probe::MotionProfilePhase::READBACK;
    if (view.restored) view.restoreUnsettled = false;
    view.ok = true;
}

void serviceMotionProfile(App& a, App::MotionProfileState& session, uint64_t now) {
    serviceMotionProfile(a, session, now, a.configuration);
}
void serviceMotionProfile(App& a, uint64_t now) { serviceMotionProfile(a, a.motionProfile, now); }
