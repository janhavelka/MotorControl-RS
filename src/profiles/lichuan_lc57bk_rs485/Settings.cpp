// SPDX-License-Identifier: MIT
#include "SettingsPlan.h"
#include "MotorControlRS/MoveOperation.h"
#include "Access.h"
#include "ActionEvidence.h"
#include "InputPolicy.h"
#include "../../ProbeEvidence.h"
#include <cstring>

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {
namespace {

struct Step { uint8_t function; uint16_t reg, count, value; };

Step stepFor(const SettingsContext& settings) {
    switch (settings.phase) {
    case SettingsPhase::INPUT_CONFIGURATION: return {3, Detail::INPUT_CONFIGURATION, Detail::INPUT_CONFIGURATION_WORDS, 0};
    case SettingsPhase::INPUT_STATE: return {3, Detail::INPUT_STATE, 1, 0};
    case SettingsPhase::REQUIREMENT: return {3, settings.requiredRegister, 1, 0};
    case SettingsPhase::SECOND_REQUIREMENT: return {3, settings.secondRegister, 1, 0};
    case SettingsPhase::WRITE:
        if (settings.count == 1) return {6, settings.reg, 1, settings.candidate[0]};
        return {0x10, settings.reg, settings.count, 0};
    case SettingsPhase::PRIOR: return {3, settings.priorRegister, settings.count, 0};
    case SettingsPhase::READBACK: return {3, settings.reg, settings.count, 0};
    }
    return {};
}

Status fail(SettingsContext& settings, ActionOutcome outcome, const Status& status) {
    settings.state = ActionState::FAILED;
    settings.outcome = outcome;
    settings.status = status;
    return Ok();
}

Status expired() {
    return Status(Err::ILLEGAL_VALUE, static_cast<int32_t>(MoveError::DEADLINE_EXPIRED), "LC57BK settings deadline expired");
}

uint64_t dispatchDeadline(const SettingsContext& settings) {
    return settings.phase == SettingsPhase::READBACK ? settings.deadlineUs : settings.writeDeadlineUs;
}

void finishReadback(SettingsContext& settings, const uint16_t* words) {
    const std::size_t size = settings.count * sizeof(uint16_t);
    std::memcpy(settings.readback, words, size);
    settings.readbackKnown = true;
    settings.verified = std::memcmp(settings.candidate, words, size) == 0;
    if (!settings.verified) {
        fail(settings, ActionOutcome::REPLY_ERROR, Status(Err::ILLEGAL_VALUE,
             static_cast<int32_t>(MoveError::STALE_CONFIGURATION), "LC57BK settings readback differs"));
        return;
    }
    settings.state = ActionState::SUCCEEDED;
    settings.outcome = ActionOutcome::OBSERVED;
}

bool matchingInputConfiguration(const SettingsContext& settings) {
    if ((settings.rawInputPolarity & settings.inputPolarityMask) != settings.expectedInputPolarity) return false;
    for (uint8_t i = 0; i < INPUT_COUNT; ++i) {
        const auto fn = settings.requiredInputs[i];
        if (!fn) continue;
        if (settings.rawAssignments[i] != fn) return false;
        for (uint8_t j = 0; j < INPUT_COUNT; ++j)
            if (j != i && settings.rawAssignments[j] == fn) return false;
    }
    return true;
}

void consume(SettingsContext& settings, const uint16_t* words) {
    switch (settings.phase) {
    case SettingsPhase::INPUT_CONFIGURATION:
        Detail::decodeInputConfiguration(words, settings.rawInputPolarity, settings.rawAssignments);
        settings.rawOutputPolarity = words[1];
        if ((settings.rawOutputPolarity & settings.outputPolarityMask) != settings.expectedOutputPolarity ||
            !matchingInputConfiguration(settings)) {
            fail(settings, ActionOutcome::REPLY_ERROR, Status(Err::ILLEGAL_VALUE,
                 static_cast<int32_t>(MoveError::READINESS), "LC57BK input or output configuration differs from the declared fixture"));
            break;
        }
        settings.phase = SettingsPhase::INPUT_STATE;
        break;
    case SettingsPhase::INPUT_STATE:
        settings.rawInputs = words[0];
        if (!Detail::matchingInputState(settings.rawAssignments, settings.rawInputs,
                settings.prerequisites.inputMask, settings.prerequisites.inputValue)) {
            fail(settings, ActionOutcome::REPLY_ERROR, Status(Err::ILLEGAL_VALUE,
                 static_cast<int32_t>(MoveError::READINESS), "LC57BK settings raw input policy mismatch"));
            break;
        }
        settings.phase = settings.requiredRegister ? SettingsPhase::REQUIREMENT : SettingsPhase::PRIOR;
        break;
    case SettingsPhase::REQUIREMENT:
    case SettingsPhase::SECOND_REQUIREMENT: {
        const bool first = settings.phase == SettingsPhase::REQUIREMENT;
        const bool modeSensitive = first && settings.modeSensitiveMask;
        const auto expected = first ? settings.requiredValue : settings.secondValue;
        if (modeSensitive ? words[0] > 1 : words[0] != expected) {
            fail(settings, ActionOutcome::REPLY_ERROR, Status(Err::ILLEGAL_VALUE,
                 static_cast<int32_t>(MoveError::READINESS), "LC57BK setting prerequisite readback differs"));
            break;
        }
        if (modeSensitive && (words[0] != 1 || settings.prerequisites.qualification.variant != Variant::CLOSED_LOOP_RC))
            settings.restrictedChangeMask = settings.modeSensitiveMask;
        settings.phase = first && settings.secondRegister ? SettingsPhase::SECOND_REQUIREMENT : SettingsPhase::PRIOR;
        break;
    }
    case SettingsPhase::PRIOR: {
        const std::size_t size = settings.count * sizeof(uint16_t);
        std::memcpy(settings.previous, words, size);
        settings.previousKnown = true;
        if (settings.readOnly) {
            settings.readback[0] = words[0];
            settings.readbackKnown = settings.verified = true;
            settings.state = ActionState::SUCCEEDED;
            settings.outcome = ActionOutcome::OBSERVED;
        } else if (settings.expectPrevious && words[0] != settings.expectedPrevious)
            fail(settings, ActionOutcome::REPLY_ERROR, Status(Err::ILLEGAL_VALUE,
                 static_cast<int32_t>(MoveError::STALE_CONFIGURATION), "LC57BK setting differs from the declared prior value"));
        else if ((words[0] ^ settings.candidate[0]) & settings.restrictedChangeMask)
            fail(settings, ActionOutcome::REPLY_ERROR, Status(Err::UNSUPPORTED,
                 static_cast<int32_t>(MoveError::READINESS), "LC57BK deviation protection change requires active RC closed loop"));
        else {
            if (settings.candidateMask != UINT16_MAX)
                settings.candidate[0] = (words[0] & ~settings.candidateMask) | settings.candidate[0];
            if (settings.singleWrite == SingleWrite::SETTING && std::memcmp(settings.candidate, words, size) == 0)
                finishReadback(settings, words);
            else settings.phase = SettingsPhase::WRITE;
        }
        break;
    }
    case SettingsPhase::WRITE:
        if (settings.singleWrite == SingleWrite::ACTION) {
            settings.state = ActionState::SUCCEEDED;
            settings.outcome = ActionOutcome::ACKNOWLEDGED;
        } else settings.phase = SettingsPhase::READBACK;
        break;
    case SettingsPhase::READBACK:
        finishReadback(settings, words);
        break;
    }
}

} // namespace

Status Detail::prepareSettingsRead(SettingsContext& output, uint16_t reg, const ActionBinding& binding,
        uint32_t operationId, uint64_t now, uint64_t deadline) noexcept {
    const auto valid = validateReadBinding(binding.read);
    if (!valid) return valid;
    if (!operationId || !binding.coordinateGeneration || deadline <= now || !canRead(reg, 1))
        return Status(Err::INVALID_CONFIG, 0, "invalid LC57BK setting read plan");
    SettingsContext next;
    next.prerequisites.binding = binding;
    next.operationId = operationId;
    next.servicedUs = now;
    next.deadlineUs = next.writeDeadlineUs = deadline;
    next.reg = next.priorRegister = reg;
    next.count = 1;
    next.readOnly = true;
    next.phase = SettingsPhase::PRIOR;
    next.state = ActionState::ACTIVE;
    output = next;
    return Ok();
}

Status Detail::prepareSettings(SettingsContext& output, uint16_t reg, const uint16_t* words, uint8_t count,
        const SettingsPrerequisites& facts, uint32_t operationId, uint64_t now, uint64_t deadline,
        SingleWrite single, uint16_t priorRegister) noexcept {
    const auto valid = validateReadBinding(facts.binding.read);
    if (!valid) return valid;
    if (!priorRegister) priorRegister = reg;
    if (!operationId || !facts.binding.coordinateGeneration || deadline <= now || !count || count > SETTINGS_MAX_WORDS ||
        !words || !canRead(priorRegister, count) || (count == 1 ?
        !validateWriteSingleRegisterRequest(facts.binding.read.target.address, reg, words[0], single) :
        single != SingleWrite::SETTING || !canRead(reg, count) || !canWriteMultiple(reg, count)))
        return Status(Err::INVALID_CONFIG, 0, "invalid LC57BK settings plan");
    if (!validInputPolicy(facts.inputMask, facts.inputValue) || !facts.inputTriggerInhibited ||
        !stationaryEvidence(facts.qualification, facts.binding.read, now, facts.maximumAgeUs))
        return Status(Err::INVALID_CONFIG, static_cast<int32_t>(MoveError::READINESS),
                      "LC57BK settings require current stationary and inhibited input-trigger evidence");
    SettingsContext next;
    next.prerequisites = facts;
    next.operationId = operationId;
    next.servicedUs = now;
    next.deadlineUs = deadline;
    const uint64_t expiry = evidenceAgeDeadline(facts.qualification.stationaryObservedUs, facts.maximumAgeUs);
    next.writeDeadlineUs = expiry < deadline ? expiry : deadline;
    next.reg = reg;
    next.priorRegister = priorRegister;
    next.singleWrite = single;
    next.count = count;
    next.state = ActionState::ACTIVE;
    std::memcpy(next.candidate, words, count * sizeof(uint16_t));
    output = next;
    return Ok();
}

Status prepareSegmentSettings(SettingsContext& output, const SegmentCandidate& candidate,
        const SettingsPrerequisites& facts, uint32_t operationId, uint64_t now, uint64_t deadline) noexcept {
    uint16_t words[SEGMENT_WORDS];
    const auto checked = encodeSegment(candidate, words);
    if (!checked) return checked;
    return Detail::prepareSettings(output, segmentAddress(candidate.index), words, SEGMENT_WORDS,
                                   facts, operationId, now, deadline);
}

Status prepareSegmentInputSettings(SettingsContext& output, InputTerminal terminal, InputFunction function,
        uint16_t expectedPrevious, const SettingsPrerequisites& facts, uint32_t operationId, uint64_t now, uint64_t deadline) noexcept {
    const auto index = static_cast<uint8_t>(terminal);
    if (index >= INPUT_COUNT) return Status(Err::INVALID_CONFIG, 0, "LC57BK input terminal must be DI1..DI4");
    if (function != InputFunction::SEGMENT_TRIGGER &&
        (function < InputFunction::SEGMENT_BIT0 || function > InputFunction::SEGMENT_BIT2))
        return Status(Err::UNSUPPORTED, 0, "LC57BK segment input requires function 32 or 40..42");
    const auto word = static_cast<uint16_t>(function);
    const auto checked = Detail::prepareSettings(output, static_cast<uint16_t>(0x0022 + 2 * index), &word, 1,
                                                 facts, operationId, now, deadline);
    if (checked) {
        output.expectPrevious = true;
        output.expectedPrevious = expectedPrevious;
    }
    return checked;
}

Status nextSettings(const SettingsContext& settings, uint64_t now, PreparedSettings& output) noexcept {
    if (settings.state != ActionState::ACTIVE || now < settings.servicedUs)
        return Status(Err::INVALID_CONFIG, 0, "LC57BK settings are not eligible");
    if (now >= dispatchDeadline(settings)) return expired();
    if (settings.phase == SettingsPhase::READBACK && now < settings.readbackEligibleUs)
        return Status(Err::INVALID_CONFIG, 0, "LC57BK readback is not yet eligible");
    const auto step = stepFor(settings);
    PreparedSettings work;
    work.binding = settings.phase == SettingsPhase::READBACK && settings.readbackBinding.read.target.address ?
        settings.readbackBinding : settings.prerequisites.binding;
    work.operationId = settings.operationId;
    work.step = settings.step;
    work.function = step.function;
    work.reg = step.reg;
    work.count = step.count;
    work.value = step.value;
    work.deadlineUs = dispatchDeadline(settings);
    work.singleWrite = settings.singleWrite;
    const auto address = work.binding.read.target.address;
    if (step.function == 3)
        work.length = buildReadRegisters(address, step.reg, step.count, work.bytes, sizeof(work.bytes));
    else if (step.function == 6)
        work.length = buildWriteSingleRegister(address, step.reg, step.value, work.singleWrite, work.bytes, sizeof(work.bytes));
    else if (step.function == 0x10)
        work.length = buildWriteMultipleRegisters(address, step.reg, settings.candidate, step.count, work.bytes, sizeof(work.bytes));
    if (!work.length) return Status(Err::INVALID_CONFIG, 0, "invalid LC57BK settings step");
    output = work;
    return Ok();
}

Status advanceSettings(SettingsContext& settings, const ActionResponse& response, uint64_t now) noexcept {
    const bool readback = settings.phase == SettingsPhase::READBACK;
    const auto& binding = readback && settings.readbackBinding.read.target.address ?
        settings.readbackBinding : settings.prerequisites.binding;
    if (settings.state != ActionState::ACTIVE || response.configurationGeneration != binding.read.configurationGeneration ||
        response.coordinateGeneration != binding.coordinateGeneration)
        return Status(Err::INVALID_CONFIG, 0, "LC57BK settings state or generation differs");
    const auto step = stepFor(settings);
    const auto& supplied = response.wire;
    const auto& event = supplied.transport;
    const std::size_t length = step.function == 0x10 ? 9 + 2 * step.count : 8;
    const auto envelope = ProbeDetail::checkReadEvent(binding.read.target, settings.operationId, settings.step,
        settings.servicedUs, dispatchDeadline(settings), length, event, now);
    if (!envelope) return envelope;
    const bool frame = event.kind == ReadEventKind::FRAME;
    if ((readback && event.kind == ReadEventKind::FRAME && event.qualified && event.earliestUs < settings.readbackEligibleUs) ||
        (supplied.txComplete && event.txAccepted != length) ||
        (supplied.responseConfirmed && (!frame || !event.qualified || !supplied.txComplete)))
        return Status(Err::INVALID_CONFIG, 0, "invalid LC57BK settings transport evidence");

    auto evidence = Detail::actionEvidence(step.reg, step.value, step.function != 3, supplied, now);
    uint16_t words[Detail::INPUT_CONFIGURATION_WORDS] = {};
    const auto address = binding.read.target.address;
    const bool onTime = event.qualified && event.latestUs <= dispatchDeadline(settings);
    const bool confirmed = frame && onTime && supplied.responseConfirmed && !event.executionUnknown;
    if (frame && step.function == 6)
        evidence.status = parseWriteSingleRegister(event.frame, event.length, address, step.reg, step.value,
                                                   settings.singleWrite, &evidence.frameError);
    else if (frame && step.function == 0x10)
        evidence.status = parseWriteMultipleRegisters(event.frame, event.length, address, step.reg, settings.candidate,
                                                       step.count, &evidence.frameError);
    else if (frame) {
        std::size_t count = 0;
        evidence.status = parseRegisters(event.frame, event.length, address, step.reg, step.count, words,
                                         Detail::INPUT_CONFIGURATION_WORDS, count, &evidence.frameError);
    } else {
        evidence.status = Status(Err::ILLEGAL_VALUE, 0, "LC57BK settings exchange did not return a frame");
    }
    if (evidence.write) {
        evidence.execution = Detail::writeExecution(evidence, confirmed);
        settings.writeEvidence = evidence;
    }
    settings.lastEvidence = evidence;
    if (readback) settings.readbackEvidence = evidence;
    settings.servicedUs = now;
    if (event.kind == ReadEventKind::CANCEL || response.cancelContinuation)
        return fail(settings, ActionOutcome::CANCELLED, Status(Err::ILLEGAL_VALUE, 0, "LC57BK settings cancelled"));
    if (event.kind == ReadEventKind::DEADLINE || (event.qualified && !onTime))
        return fail(settings, ActionOutcome::DEADLINE, expired());
    if (!frame) return fail(settings, ActionOutcome::TRANSPORT_ERROR, evidence.status);
    if (!event.qualified) return fail(settings, ActionOutcome::TIMING_UNQUALIFIED,
                                     Status(Err::ILLEGAL_VALUE, 0, "LC57BK settings timing is unqualified"));
    if (!evidence.status) return fail(settings, ActionOutcome::REPLY_ERROR, evidence.status);
    if (!confirmed) return fail(settings, ActionOutcome::UNCONFIRMED_RESPONSE,
                                Status(Err::ILLEGAL_VALUE, 0, "LC57BK settings response source is unconfirmed"));
    consume(settings, words);
    if (step.function == 6 && settings.phase == SettingsPhase::READBACK && settings.readbackDelayUs)
        settings.readbackEligibleUs = now > UINT64_MAX - settings.readbackDelayUs ? UINT64_MAX : now + settings.readbackDelayUs;
    if (settings.state == ActionState::ACTIVE) ++settings.step;
    return Ok();
}

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
