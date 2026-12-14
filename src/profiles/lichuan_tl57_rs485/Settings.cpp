// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Settings.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Discovery.h"
#include "Binding.h"
#include "../../ActionEvidence.h"
#include "../../ProbeEvidence.h"
#include <algorithm>
#include <cstring>
#include <new>

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {
namespace {
// Stored-path words (TL-USER pp. 11-13, 17-22; docs/reference/14_lichuan_tl57_rs485.md).
constexpr uint16_t PATH_BUSY_POLICY = 0x0026, PATH_COORDINATE = 0x004A;
constexpr uint16_t POSITION_SLOT_BASE = 0x0050, POSITION_SLOT_STRIDE = 6; // Sixth word is a gap.
constexpr uint16_t SPEED_SLOT_BASE = 0x00B0, SPEED_SLOT_STRIDE = 3;
constexpr uint16_t MAX_RPM = 3000, MAX_RAMP_MS = 2000;
constexpr uint16_t FUNCTION_POSITION_PATH = 12, FUNCTION_SPEED_PATH = 13, FUNCTION_SELECT_0 = 14;
// Homing and soft-limit words (TL-USER pp. 13-18).
constexpr uint16_t LIMIT_STOP_MODE = 0x0024, SOFT_LIMIT_ENABLE = 0x0025;
constexpr uint16_t HOME_METHOD = 0x0040, HOME_OFFSET = 0x0044;
constexpr uint16_t POSITIVE_SOFT_LIMIT = 0x0046, NEGATIVE_SOFT_LIMIT = 0x0048;
// One window must fit the retained reply bytes of a step.
constexpr uint16_t MAX_WINDOW_WORDS = (sizeof(MoveStep::raw) - 5) / 2;

Status failure(MoveError why, const char* message, Err code = Err::INVALID_CONFIG) {
    return Status(code, static_cast<int32_t>(why), message);
}
void finish(SettingsContext& s, ActionOutcome outcome, Status status) {
    s.status = status; s.outcome = outcome; s.state = status ? ActionState::SUCCEEDED : ActionState::FAILED;
}
void single(SettingsField& f, uint16_t reg, uint16_t value) {
    f.reg = reg; f.count = 1; f.desired[0] = value;
}
void pair(SettingsField& f, uint16_t reg, int32_t value) {
    f.reg = reg; f.count = 2; encodeInt32(value, f.desired, 2);
}
bool documentedMethod(uint16_t raw) {
    return raw == 17 || raw == 18 || raw == 24 || raw == 29 || raw == 35;
}
// Typed candidate to wire fields. Fields of one window are adjacent and in address order.
Status layout(const SettingsCandidate& c, SettingsField (&fields)[SETTINGS_MAX_FIELDS], uint8_t& count) {
    for (auto& f : fields) f = SettingsField();
    switch (c.kind) {
    case SettingsKind::PATH_POLICY:
        if (c.slot || c.policy.busy > BusyPolicy::INTERRUPT || c.policy.coordinate > PathCoordinate::ABSOLUTE)
            return failure(MoveError::INVALID_REQUEST, "unknown TL57 path policy");
        single(fields[0], PATH_BUSY_POLICY, c.policy.busy == BusyPolicy::INTERRUPT ? 0 : 1);
        single(fields[1], PATH_COORDINATE, c.policy.coordinate == PathCoordinate::RELATIVE ? 0 : 1);
        count = 2;
        return Ok();
    case SettingsKind::POSITION_SLOT: {
        const auto& p = c.position;
        if (c.slot >= PATH_SLOTS || p.speedRpm > MAX_RPM || p.accelerationMs > MAX_RAMP_MS || p.decelerationMs > MAX_RAMP_MS)
            return failure(MoveError::INVALID_REQUEST, "TL57 position slot outside documented domain");
        const uint16_t base = POSITION_SLOT_BASE + POSITION_SLOT_STRIDE * c.slot;
        fields[0].reg = base; fields[0].count = 2;
        encodeInt32(p.target, fields[0].desired, 2);
        single(fields[1], base + 2, p.speedRpm);
        single(fields[2], base + 3, p.accelerationMs);
        single(fields[3], base + 4, p.decelerationMs);
        count = 4;
        return Ok();
    }
    case SettingsKind::SPEED_SLOT: {
        const auto& v = c.speed;
        if (c.slot >= PATH_SLOTS || v.speedRpm > int16_t(MAX_RPM) || v.speedRpm < -int16_t(MAX_RPM) ||
            v.accelerationMs > MAX_RAMP_MS || v.decelerationMs > MAX_RAMP_MS)
            return failure(MoveError::INVALID_REQUEST, "TL57 speed slot outside documented domain");
        const uint16_t base = SPEED_SLOT_BASE + SPEED_SLOT_STRIDE * c.slot;
        single(fields[0], base, static_cast<uint16_t>(v.speedRpm));
        single(fields[1], base + 1, v.accelerationMs);
        single(fields[2], base + 2, v.decelerationMs);
        count = 3;
        return Ok();
    }
    case SettingsKind::HOMING: {
        const auto& h = c.homing;
        if (c.slot || !documentedMethod(static_cast<uint16_t>(h.method)) || h.searchRpm > MAX_RPM ||
            h.creepRpm > MAX_RPM || h.rampMs > MAX_RAMP_MS)
            return failure(MoveError::INVALID_REQUEST, "TL57 homing settings outside documented domain");
        single(fields[0], HOME_METHOD, static_cast<uint16_t>(h.method));
        single(fields[1], HOME_METHOD + 1, h.searchRpm);
        single(fields[2], HOME_METHOD + 2, h.creepRpm);
        single(fields[3], HOME_METHOD + 3, h.rampMs);
        pair(fields[4], HOME_OFFSET, h.offset);
        count = 5;
        return Ok();
    }
    case SettingsKind::SOFT_LIMITS: {
        const auto& l = c.limits;
        if (c.slot || l.stop > LimitStop::EMERGENCY_STOP || l.positive < l.negative)
            return failure(MoveError::INVALID_REQUEST, "unknown TL57 limit stop or reversed soft limits");
        // Bounds before stop mode and enable: enabling follows the new values.
        pair(fields[0], POSITIVE_SOFT_LIMIT, l.positive);
        pair(fields[1], NEGATIVE_SOFT_LIMIT, l.negative);
        single(fields[2], LIMIT_STOP_MODE, l.stop == LimitStop::STOP ? 0 : 1);
        single(fields[3], SOFT_LIMIT_ENABLE, l.enabled ? 1 : 0);
        count = 4;
        return Ok();
    }
    case SettingsKind::NONE: break;
    }
    return failure(MoveError::INVALID_REQUEST, "unknown TL57 settings kind");
}
bool sameCandidate(const SettingsCandidate& a, const SettingsCandidate& b) {
    SettingsField x[SETTINGS_MAX_FIELDS], y[SETTINGS_MAX_FIELDS];
    uint8_t m = 0, n = 0;
    if (a.kind != b.kind || a.slot != b.slot || !layout(a, x, m) || !layout(b, y, n) || m != n) return false;
    for (uint8_t i = 0; i < m; ++i)
        if (x[i].reg != y[i].reg || x[i].count != y[i].count || !std::equal(x[i].desired, x[i].desired + 2, y[i].desired))
            return false;
    return true;
}
// The read window starting at field first: adjacent fields share it.
uint8_t windowEnd(const SettingsField* fields, uint8_t count, uint8_t first, uint16_t& words) {
    uint8_t end = static_cast<uint8_t>(first + 1);
    words = fields[first].count;
    while (end < count && fields[end].reg == fields[end - 1].reg + fields[end - 1].count)
        words = static_cast<uint16_t>(words + fields[end++].count);
    return end;
}
// One FC03 window, or the write of one field.
Status build(uint8_t address, const SettingsField* fields, uint8_t count, uint8_t field, bool write, PreparedMove& w) {
    if (field >= count) return failure(MoveError::INVALID_STATE, "TL57 settings has no pending step");
    const auto& f = fields[field];
    w.reg = f.reg;
    if (!write) {
        windowEnd(fields, count, field, w.count);
        w.function = 3;
        w.length = w.count <= MAX_WINDOW_WORDS ? buildReadRegisters({address, w.reg, w.count}, w.bytes, sizeof(w.bytes)) : 0;
    } else if (f.count == 2) {
        w.function = 16; w.count = 2;
        w.length = buildWriteMultipleRegisters({address, w.reg, 2}, f.desired, w.bytes, sizeof(w.bytes));
    } else {
        w.function = 6; w.count = 1; w.value = f.desired[0];
        w.length = buildWriteSingleRegister({address, w.reg, w.value, SingleWrite::SETTING}, w.bytes, sizeof(w.bytes));
    }
    return w.length ? Ok() : failure(MoveError::INVALID_STATE, "invalid TL57 settings step");
}
Status build(const SettingsContext& s, PreparedMove& w) {
    return build(s.binding.target.address, s.fields, s.fieldCount, s.field, s.phase == SettingsPhase::WRITE, w);
}
// Every window and write of the candidate must pass the reviewed wire policy before any TX.
Status checkWire(uint8_t address, const SettingsField* fields, uint8_t count, bool writes) {
    PreparedMove w;
    for (uint8_t i = 0; i < count; ++i)
        if (!build(address, fields, count, i, false, w) || (writes && !build(address, fields, count, i, true, w)))
            return failure(MoveError::INVALID_REQUEST, "TL57 settings outside the reviewed wire policy", Err::UNSUPPORTED);
    return Ok();
}
uint8_t nextChanged(const SettingsContext& s, uint8_t from) {
    while (from < s.fieldCount && !s.fields[from].changed) ++from;
    return from;
}
bool readbackMatches(const SettingsContext& s) {
    for (uint8_t i = 0; i < s.fieldCount; ++i)
        if (!std::equal(s.fields[i].desired, s.fields[i].desired + s.fields[i].count, s.fields[i].readback)) return false;
    return true;
}
// Store one checked window, then select the next window, write or result.
void advanceWindow(SettingsContext& s, const uint16_t* words) {
    uint16_t count = 0;
    const uint8_t end = windowEnd(s.fields, s.fieldCount, s.field, count);
    const bool prior = s.phase == SettingsPhase::PRIOR;
    const uint16_t* word = words;
    for (uint8_t i = s.field; i < end; ++i) {
        auto& f = s.fields[i];
        std::copy(word, word + f.count, prior ? f.prior : f.readback);
        word += f.count;
    }
    s.field = end;
    if (end < s.fieldCount) return;
    if (!prior) {
        s.readbackKnown = true;
        if (readbackMatches(s)) finish(s, ActionOutcome::OBSERVED, Ok());
        else finish(s, ActionOutcome::REPLY_ERROR, failure(MoveError::STALE_CONFIGURATION, "TL57 settings readback differs"));
        return;
    }
    s.priorKnown = true;
    for (uint8_t i = 0; i < s.fieldCount && !s.readOnly; ++i) {
        auto& f = s.fields[i];
        f.changed = !std::equal(f.desired, f.desired + f.count, f.prior);
    }
    s.field = nextChanged(s, 0);
    if (s.field < s.fieldCount) s.phase = SettingsPhase::WRITE;
    else finish(s, ActionOutcome::OBSERVED, Ok());
}
const uint16_t* observed(const SettingsContext& s, uint8_t field) {
    return s.readbackKnown ? s.fields[field].readback : s.fields[field].prior;
}
Status published(const SettingsContext& s, SettingsKind kind) {
    return s.state == ActionState::SUCCEEDED && s.candidate.kind == kind && s.priorKnown ? Ok() :
        failure(MoveError::INVALID_STATE, "no completed TL57 settings observation");
}
} // namespace

Status checkSettings(const SettingsCandidate& candidate) noexcept {
    SettingsField fields[SETTINGS_MAX_FIELDS];
    uint8_t count = 0;
    return layout(candidate, fields, count);
}

Status prepareSettings(SettingsContext& output, const SettingsCandidate& candidate, const SettingsPrerequisites& p,
                       uint32_t operationId, uint64_t now, uint64_t deadline) noexcept {
    if (!operationId || !Detail::validBinding(p.binding)) return failure(MoveError::INVALID_TARGET, "invalid TL57 settings binding");
    if (deadline <= now) return failure(MoveError::INVALID_DEADLINE, "expired TL57 settings deadline");
    const auto checked = checkSettings(candidate);
    if (!checked) return checked;
    if (!stationaryEvidence(p.state, p.binding, now, p.maximumAgeUs))
        return failure(MoveError::READINESS, "fresh checked stationary state required");
    const auto& inhibition = p.inhibition;
    if (!sameReadBinding(inhibition.binding, p.binding) || !sameCandidate(inhibition.candidate, candidate) ||
        inhibition.untilUs < deadline)
        return failure(MoveError::READINESS, "trigger inhibition does not cover this candidate, binding and interval");
    const uint64_t writeDeadline = std::min(deadline, Detail::saturatingAdd(p.state.earliestUs, p.maximumAgeUs));
    if (writeDeadline <= now) return failure(MoveError::STALE_CONFIGURATION, "expired stationary evidence");
    SettingsField fields[SETTINGS_MAX_FIELDS];
    uint8_t count = 0;
    layout(candidate, fields, count);
    const auto wire = checkWire(p.binding.target.address, fields, count, true);
    if (!wire) return wire;
    // All checks passed. Preserve a candidate supplied from the previous context.
    const SettingsCandidate copy = candidate;
    output.~SettingsContext(); new (&output) SettingsContext();
    output.binding = p.binding; output.candidate = copy; output.operationId = operationId;
    output.fieldCount = count; std::copy(fields, fields + count, output.fields);
    output.servicedUs = now; output.writeDeadlineUs = writeDeadline; output.deadlineUs = deadline;
    output.state = ActionState::ACTIVE;
    return Ok();
}

Status prepareSettingsRead(SettingsContext& output, const ReadBinding& binding, SettingsKind kind, uint8_t slot,
                           uint32_t operationId, uint64_t now, uint64_t deadline) noexcept {
    if (!operationId || !Detail::validBinding(binding)) return failure(MoveError::INVALID_TARGET, "invalid TL57 settings binding");
    if (deadline <= now) return failure(MoveError::INVALID_DEADLINE, "expired TL57 settings deadline");
    SettingsCandidate candidate;
    candidate.kind = kind; candidate.slot = slot;
    SettingsField fields[SETTINGS_MAX_FIELDS];
    uint8_t count = 0;
    const auto checked = layout(candidate, fields, count);
    if (!checked) return checked;
    const auto wire = checkWire(binding.target.address, fields, count, false);
    if (!wire) return wire;
    output.~SettingsContext(); new (&output) SettingsContext();
    output.binding = binding; output.candidate = candidate; output.operationId = operationId;
    output.fieldCount = count; std::copy(fields, fields + count, output.fields);
    output.servicedUs = now; output.writeDeadlineUs = output.deadlineUs = deadline;
    output.readOnly = true; output.state = ActionState::ACTIVE;
    return Ok();
}

Status nextSettings(const SettingsContext& s, uint64_t now, PreparedMove& output) noexcept {
    if (s.state != ActionState::ACTIVE || s.revoked || now < s.servicedUs)
        return failure(MoveError::INVALID_STATE, "TL57 settings step is not eligible");
    if (now >= settingsDispatchDeadline(s)) return failure(MoveError::DEADLINE_EXPIRED, "TL57 settings dispatch deadline expired");
    PreparedMove work;
    const auto status = build(s, work);
    if (status) output = work;
    return status;
}

uint64_t settingsDispatchDeadline(const SettingsContext& s) noexcept {
    return s.phase == SettingsPhase::READBACK ? s.deadlineUs : s.writeDeadlineUs;
}

Status advanceSettings(SettingsContext& s, const ActionResponse& response, uint64_t now) noexcept {
    if (s.state != ActionState::ACTIVE || s.attempts >= SETTINGS_MAX_STEPS)
        return failure(MoveError::INVALID_STATE, "TL57 settings has no pending step");
    if (!sameReadBinding(s.binding, response.binding)) return failure(MoveError::WRONG_CORRELATION, "TL57 settings binding changed");
    PreparedMove work;
    const auto valid = build(s, work);
    if (!valid) return valid;
    const auto& wire = response.wire;
    const auto& e = wire.transport;
    const auto checked = ProbeDetail::checkReadEvent<MoveError>(s.binding.target, s.operationId, s.attempts, s.servicedUs,
        settingsDispatchDeadline(s), work.length, e, now);
    if (!checked) return checked;
    if (Detail::invalidEnvelope(wire, work.length, s)) return failure(MoveError::INVALID_EVENT, "invalid TL57 settings envelope");
    auto& seen = s.steps[s.attempts++];
    seen.function = work.function; seen.reg = work.reg; seen.count = work.count; seen.value = work.value;
    seen.write = work.function != 3; seen.requestLength = work.length;
    std::memcpy(seen.request, work.bytes, work.length);
    ActionDetail::copy(seen, wire, now);
    const bool timely = e.qualified && e.latestUs <= s.deadlineUs &&
        (s.attempts == 1 || e.earliestUs > s.steps[s.attempts - 2].latestUs);
    const bool confirmed = e.kind == ReadEventKind::FRAME && timely && wire.responseConfirmed && !e.executionUnknown;
    uint16_t words[MAX_WINDOW_WORDS] = {};
    if (e.kind == ReadEventKind::FRAME) {
        const uint8_t address = s.binding.target.address;
        std::size_t n = 0;
        seen.status = work.function == 3 ? parseRegisters(e.frame, e.length, {address, work.reg, work.count}, words, MAX_WINDOW_WORDS, n) :
            work.function == 16 ? parseWriteMultipleRegisters(e.frame, e.length, {address, work.reg, 2}) :
            parseWriteSingleRegister(e.frame, e.length, {address, work.reg, work.value, SingleWrite::SETTING});
    }
    if (seen.write) s.fields[s.field].execution = seen.execution = ActionDetail::writeExecution(seen, confirmed, isDocumentedRejection);
    s.servicedUs = now;
    if (s.revoked) finish(s, ActionOutcome::CANCELLED, failure(MoveError::READINESS, "TL57 trigger inhibition revoked"));
    else if (response.cancelContinuation || e.kind == ReadEventKind::CANCEL)
        finish(s, ActionOutcome::CANCELLED, failure(MoveError::CANCELLED, "TL57 settings cancelled"));
    else if (e.kind == ReadEventKind::DEADLINE || now >= s.deadlineUs)
        finish(s, ActionOutcome::DEADLINE, failure(MoveError::DEADLINE_EXPIRED, "TL57 settings deadline expired"));
    else if (e.kind == ReadEventKind::TRANSPORT_FAILURE)
        finish(s, ActionOutcome::TRANSPORT_ERROR, failure(MoveError::TRANSPORT_FAILURE, "TL57 settings transport failed"));
    else if (!timely || !confirmed)
        finish(s, timely ? ActionOutcome::UNCONFIRMED_RESPONSE : ActionOutcome::TIMING_UNQUALIFIED,
               failure(timely ? MoveError::UNCONFIRMED_RESPONSE : MoveError::TIMING_UNQUALIFIED, "uncertain TL57 settings reply"));
    else if (!seen.status) finish(s, ActionOutcome::REPLY_ERROR, seen.status);
    else if (s.phase != SettingsPhase::WRITE) advanceWindow(s, words);
    else {
        s.field = nextChanged(s, static_cast<uint8_t>(s.field + 1));
        if (s.field == s.fieldCount) { s.phase = SettingsPhase::READBACK; s.field = 0; }
    }
    return Ok();
}

Status revokeInhibition(SettingsContext& s, uint64_t now) noexcept {
    if (s.state != ActionState::ACTIVE || s.readOnly || now < s.servicedUs)
        return failure(MoveError::INVALID_STATE, "no active TL57 settings edit");
    s.revoked = true;
    return Ok();
}

SettingsEffect settingsEffect(const SettingsContext& s) noexcept {
    uint8_t changed = 0, acknowledged = 0;
    for (uint8_t i = 0; i < s.fieldCount; ++i) {
        const auto& f = s.fields[i];
        if (f.execution == ActionExecution::UNKNOWN) return SettingsEffect::UNKNOWN;
        changed = static_cast<uint8_t>(changed + f.changed);
        acknowledged = static_cast<uint8_t>(acknowledged + (f.execution == ActionExecution::ACKNOWLEDGED));
    }
    if (!s.readOnly && s.priorKnown && !changed) return SettingsEffect::UNCHANGED;
    if (!acknowledged) return SettingsEffect::NOT_WRITTEN;
    if (acknowledged < changed) return SettingsEffect::PARTIAL;
    return s.readbackKnown && readbackMatches(s) ? SettingsEffect::VERIFIED : SettingsEffect::WRITTEN;
}

Status getPathPolicy(const SettingsContext& s, PathPolicy& output) noexcept {
    const auto ok = published(s, SettingsKind::PATH_POLICY);
    if (!ok) return ok;
    const uint16_t busy = observed(s, 0)[0], coordinate = observed(s, 1)[0];
    if (busy > 1 || coordinate > 1) return failure(MoveError::INVALID_REQUEST, "unknown TL57 path policy value", Err::ILLEGAL_VALUE);
    output.busy = busy ? BusyPolicy::IGNORE : BusyPolicy::INTERRUPT;
    output.coordinate = coordinate ? PathCoordinate::ABSOLUTE : PathCoordinate::RELATIVE;
    return Ok();
}

Status getPositionSlot(const SettingsContext& s, PositionSlot& output) noexcept {
    const auto ok = published(s, SettingsKind::POSITION_SLOT);
    if (!ok) return ok;
    PositionSlot value;
    const auto pair = decodeInt32(observed(s, 0), 2, value.target);
    if (!pair) return pair;
    value.speedRpm = observed(s, 1)[0]; value.accelerationMs = observed(s, 2)[0]; value.decelerationMs = observed(s, 3)[0];
    if (value.speedRpm > MAX_RPM || value.accelerationMs > MAX_RAMP_MS || value.decelerationMs > MAX_RAMP_MS)
        return failure(MoveError::INVALID_REQUEST, "TL57 position slot outside documented domain", Err::ILLEGAL_VALUE);
    output = value;
    return Ok();
}

Status getSpeedSlot(const SettingsContext& s, SpeedSlot& output) noexcept {
    const auto ok = published(s, SettingsKind::SPEED_SLOT);
    if (!ok) return ok;
    SpeedSlot value;
    value.speedRpm = static_cast<int16_t>(observed(s, 0)[0]);
    value.accelerationMs = observed(s, 1)[0]; value.decelerationMs = observed(s, 2)[0];
    if (value.speedRpm > int16_t(MAX_RPM) || value.speedRpm < -int16_t(MAX_RPM) ||
        value.accelerationMs > MAX_RAMP_MS || value.decelerationMs > MAX_RAMP_MS)
        return failure(MoveError::INVALID_REQUEST, "TL57 speed slot outside documented domain", Err::ILLEGAL_VALUE);
    output = value;
    return Ok();
}

Status getHomingSettings(const SettingsContext& s, HomingSettings& output) noexcept {
    const auto ok = published(s, SettingsKind::HOMING);
    if (!ok) return ok;
    HomingSettings value;
    const uint16_t method = observed(s, 0)[0];
    value.searchRpm = observed(s, 1)[0]; value.creepRpm = observed(s, 2)[0]; value.rampMs = observed(s, 3)[0];
    const auto pair = decodeInt32(observed(s, 4), 2, value.offset);
    if (!pair) return pair;
    if (!documentedMethod(method) || value.searchRpm > MAX_RPM || value.creepRpm > MAX_RPM || value.rampMs > MAX_RAMP_MS)
        return failure(MoveError::INVALID_REQUEST, "TL57 homing settings outside documented domain", Err::ILLEGAL_VALUE);
    value.method = static_cast<HomeMethod>(method);
    output = value;
    return Ok();
}

Status getSoftLimits(const SettingsContext& s, SoftLimits& output) noexcept {
    const auto ok = published(s, SettingsKind::SOFT_LIMITS);
    if (!ok) return ok;
    SoftLimits value;
    const auto positive = decodeInt32(observed(s, 0), 2, value.positive);
    if (!positive) return positive;
    const auto negative = decodeInt32(observed(s, 1), 2, value.negative);
    if (!negative) return negative;
    const uint16_t stop = observed(s, 2)[0], enabled = observed(s, 3)[0];
    if (stop > 1 || enabled > 1) return failure(MoveError::INVALID_REQUEST, "unknown TL57 limit word", Err::ILLEGAL_VALUE);
    value.stop = stop ? LimitStop::EMERGENCY_STOP : LimitStop::STOP;
    value.enabled = enabled != 0;
    output = value;
    return Ok();
}

Status getPathArming(const ConfigurationObservation& config, PathArming& output) noexcept {
    if (!config.operationId) return failure(MoveError::INVALID_STATE, "no completed TL57 configuration observation");
    PathArming value;
    for (uint8_t input = 0; input < INPUT_COUNT; ++input) {
        const uint16_t function = config.inputs[input].rawFunction;
        uint8_t* assigned = function == FUNCTION_POSITION_PATH ? &value.positionTrigger :
            function == FUNCTION_SPEED_PATH ? &value.speedTrigger :
            function >= FUNCTION_SELECT_0 && function < FUNCTION_SELECT_0 + PATH_SELECTORS ?
                &value.selectors[function - FUNCTION_SELECT_0] : nullptr;
        if (!assigned) continue;
        if (*assigned != NO_INPUT) return failure(MoveError::UNRESOLVED_BASIS, "TL57 path function assigned to two inputs", Err::UNSUPPORTED);
        *assigned = input;
    }
    for (uint8_t slot = 0; slot < PATH_SLOTS; ++slot) {
        bool reachable = true;
        for (uint8_t bit = 0; bit < PATH_SELECTORS; ++bit)
            if ((slot >> bit & 1) && value.selectors[bit] == NO_INPUT) reachable = false;
        if (reachable) value.reachableSlots = static_cast<uint16_t>(value.reachableSlots | (1u << slot));
    }
    output = value;
    return Ok();
}

bool pathArmed(const PathArming& arming, PathTrigger trigger, uint8_t slot) noexcept {
    const uint8_t input = trigger == PathTrigger::POSITION_EDGE ? arming.positionTrigger : arming.speedTrigger;
    return slot < PATH_SLOTS && input != NO_INPUT && (arming.reachableSlots >> slot & 1);
}
}} // namespace MotorControlRS::Lichuan_TL57_RS485
