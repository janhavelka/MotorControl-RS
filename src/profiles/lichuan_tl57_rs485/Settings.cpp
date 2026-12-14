// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Settings.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Discovery.h"
#include "Binding.h"
#include "SettingsDetail.h"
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
// I/O, direction and subdivision words (TL-USER pp. 8, 16-17).
constexpr uint16_t INPUT_POLARITY = 0x0010, INPUT_FUNCTION = 0x0011, INPUT_FILTER = 0x001A;
constexpr uint16_t OUTPUT_POLARITY = 0x001B, OUTPUT_FUNCTION = 0x001C, FORCED_OUTPUT = 0x001F;
constexpr uint16_t DIRECTION = 0x0022, SUBDIVISION = 0x0023;
constexpr uint16_t INPUT_PORTS = 0x001F, OUTPUT_PORTS = 0x0003; // DI0..DI4, DO0/DO1 and force bits 0/1.
constexpr uint16_t MAX_INPUT_FILTER = 1024, MIN_SUBDIVISION = 400, MAX_SUBDIVISION = 51200;
constexpr uint16_t OUTPUT_BRAKE = 5, OUTPUT_FORCED_FIRST = 9;
// Serial words (TL-USER pp. 9, 17) and the save command (TL-USER p. 18, TL-EX p. 12).
constexpr uint16_t SOFTWARE_ADDRESS = 0x0020, SERIAL_FORMAT = 0x0021, BAUD_CODE = 0x0028;
constexpr uint16_t MAX_UNICAST = 247, MAX_SERIAL_CODE = 3, SAVE_COMMAND = 0x0200;
// Indexed by the 0x0028 code and the 0x0021 code.
constexpr uint32_t BAUDS[] = {115200, 38400, 19200, 9600};
constexpr SerialParity PARITIES[] = {SerialParity::NONE, SerialParity::NONE, SerialParity::EVEN, SerialParity::ODD};
constexpr uint8_t STOP_BITS[] = {1, 2, 1, 1};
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
bool inputFunction(uint16_t f) { return f <= 6 || (f >= 9 && f <= 17); }
bool outputFunction(uint16_t f) { return f <= 5 || f == 9 || f == 10; }
bool protectedInput(uint16_t f) { return f >= 1 && f <= 6; }  // Origin, limits, release, stop, emergency stop.
bool startInput(uint16_t f) { return f >= 9 && f <= 13; }     // JOG, home, position and speed path.
// Every value admitted and no nonzero function on two ports.
template<std::size_t N>
bool checkedFunctions(const uint16_t (&f)[N], bool (*admitted)(uint16_t)) {
    for (std::size_t i = 0; i < N; ++i) {
        if (!admitted(f[i])) return false;
        for (std::size_t j = 0; j < i; ++j) if (f[i] && f[i] == f[j]) return false;
    }
    return true;
}
SingleWrite writeKind(uint16_t reg) {
    return reg == FORCED_OUTPUT ? SingleWrite::OUTPUT :
        reg == SOFTWARE_ADDRESS || reg == SERIAL_FORMAT || reg == BAUD_CODE ? SingleWrite::COMMISSIONING :
        reg == Detail::AUXILIARY_COMMAND ? SingleWrite::ACTION : SingleWrite::SETTING;
}
// SERIAL and SAVE end at their write: no readback follows.
bool endsAtWrite(SettingsKind kind) { return kind == SettingsKind::SERIAL || kind == SettingsKind::SAVE; }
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
    case SettingsKind::INPUTS: {
        uint16_t f[INPUT_COUNT];
        for (uint8_t i = 0; i < INPUT_COUNT; ++i) f[i] = static_cast<uint16_t>(c.inputs.functions[i]);
        if (c.slot || (c.inputs.normallyClosed & ~INPUT_PORTS) || !checkedFunctions(f, inputFunction))
            return failure(MoveError::INVALID_REQUEST, "TL57 input settings outside the reviewed functions or ports");
        single(fields[0], INPUT_POLARITY, c.inputs.normallyClosed);
        for (uint8_t i = 0; i < INPUT_COUNT; ++i) single(fields[1 + i], INPUT_FUNCTION + i, f[i]);
        count = 1 + INPUT_COUNT;
        return Ok();
    }
    case SettingsKind::INPUT_FILTER:
        if (c.slot || c.inputFilter > MAX_INPUT_FILTER)
            return failure(MoveError::INVALID_REQUEST, "TL57 input filter outside 0..1024");
        single(fields[0], INPUT_FILTER, c.inputFilter);
        count = 1;
        return Ok();
    case SettingsKind::OUTPUTS: {
        const auto& o = c.outputs;
        uint16_t f[OUTPUT_COUNT];
        for (uint8_t i = 0; i < OUTPUT_COUNT; ++i) f[i] = static_cast<uint16_t>(o.functions[i]);
        if (c.slot || (o.normallyClosed & ~OUTPUT_PORTS) || (o.forced & ~OUTPUT_PORTS) || !checkedFunctions(f, outputFunction))
            return failure(MoveError::INVALID_REQUEST, "TL57 output settings outside the reviewed functions or ports");
        for (uint8_t bit = 0; bit < OUTPUT_COUNT; ++bit)
            if ((o.forced >> bit & 1) && f[0] != OUTPUT_FORCED_FIRST + bit && f[1] != OUTPUT_FORCED_FIRST + bit)
                return failure(MoveError::INVALID_REQUEST, "TL57 force bit without its output function");
        // Functions before the force word (TL-USER p. 17 note).
        single(fields[0], OUTPUT_POLARITY, o.normallyClosed);
        for (uint8_t i = 0; i < OUTPUT_COUNT; ++i) single(fields[1 + i], OUTPUT_FUNCTION + i, f[i]);
        single(fields[3], FORCED_OUTPUT, o.forced);
        count = 4;
        return Ok();
    }
    case SettingsKind::DIRECTION_SCALE:
        if (c.slot || c.direction.subdivision < MIN_SUBDIVISION || c.direction.subdivision > MAX_SUBDIVISION)
            return failure(MoveError::INVALID_REQUEST, "TL57 subdivision outside 400..51200");
        single(fields[0], DIRECTION, c.direction.reversed ? 1 : 0);
        single(fields[1], SUBDIVISION, c.direction.subdivision);
        count = 2;
        return Ok();
    case SettingsKind::SERIAL: {
        const auto& v = c.serial;
        const bool address = v.field == SerialField::ADDRESS;
        if (c.slot || v.field > SerialField::BAUD || (address ? !v.value || v.value > MAX_UNICAST : v.value > MAX_SERIAL_CODE))
            return failure(MoveError::INVALID_REQUEST, "TL57 serial setting outside its documented domain");
        single(fields[0], address ? SOFTWARE_ADDRESS : v.field == SerialField::FORMAT ? SERIAL_FORMAT : BAUD_CODE, v.value);
        count = 1;
        return Ok();
    }
    case SettingsKind::SAVE:
        if (c.slot) return failure(MoveError::INVALID_REQUEST, "TL57 save takes no slot");
        single(fields[0], Detail::AUXILIARY_COMMAND, SAVE_COMMAND);
        count = 1;
        return Ok();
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
        w.length = buildWriteSingleRegister({address, w.reg, w.value, writeKind(w.reg)}, w.bytes, sizeof(w.bytes));
    }
    return w.length ? Ok() : failure(MoveError::INVALID_STATE, "invalid TL57 settings step");
}
Status build(const SettingsContext& s, PreparedMove& w) {
    return build(s.binding.target.address, s.fields, s.fieldCount, s.field, s.phase == SettingsPhase::WRITE, w);
}
// Every window and write of the candidate must pass the reviewed wire policy
// before any TX. A save has no readable window.
Status checkWire(uint8_t address, const SettingsField* fields, uint8_t count, bool writes, bool reads = true) {
    PreparedMove w;
    for (uint8_t i = 0; i < count; ++i)
        if ((reads && !build(address, fields, count, i, false, w)) || (writes && !build(address, fields, count, i, true, w)))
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
// Contact-type change of port i between the prior and desired words.
bool flips(const SettingsField& polarity, uint8_t i) { return ((polarity.prior[0] ^ polarity.desired[0]) >> i) & 1; }
// After the prior read: keep stored bits that name no port, then refuse a
// change the caller did not declare. Writes have not started.
SettingsCheck admitPrior(SettingsContext& s) {
    auto& polarity = s.fields[0];
    if (s.candidate.kind == SettingsKind::INPUTS) {
        polarity.desired[0] = static_cast<uint16_t>((polarity.desired[0] & INPUT_PORTS) | (polarity.prior[0] & ~INPUT_PORTS));
        for (uint8_t i = 0; i < INPUT_COUNT; ++i)
            if (flips(polarity, i) && (startInput(s.fields[1 + i].prior[0]) || startInput(s.fields[1 + i].desired[0])))
                return SettingsCheck::TRIGGER_POLARITY;
        for (uint8_t i = 0; i < INPUT_COUNT && !s.protectedChange; ++i) {
            const uint16_t before = s.fields[1 + i].prior[0], after = s.fields[1 + i].desired[0];
            if ((flips(polarity, i) || before != after) && (protectedInput(before) || protectedInput(after)))
                return SettingsCheck::PROTECTED_CHANGE;
        }
    } else if (s.candidate.kind == SettingsKind::OUTPUTS) {
        polarity.desired[0] = static_cast<uint16_t>((polarity.desired[0] & OUTPUT_PORTS) | (polarity.prior[0] & ~OUTPUT_PORTS));
        auto& force = s.fields[3];
        force.desired[0] = static_cast<uint16_t>((force.desired[0] & OUTPUT_PORTS) | (force.prior[0] & ~OUTPUT_PORTS));
        for (uint8_t i = 0; i < OUTPUT_COUNT && !s.protectedChange; ++i) {
            const uint16_t before = s.fields[1 + i].prior[0], after = s.fields[1 + i].desired[0];
            if ((flips(polarity, i) || before != after) && (before == OUTPUT_BRAKE || after == OUTPUT_BRAKE))
                return SettingsCheck::PROTECTED_CHANGE;
        }
        if (force.desired[0] != force.prior[0] && force.desired[0] > OUTPUT_PORTS) return SettingsCheck::RESERVED_BITS;
    } else if (s.candidate.kind == SettingsKind::SERIAL) {
        // A stored word that differs from the active route means another source
        // (a switch) selects the route, or an earlier change is not active yet.
        uint16_t active = 0;
        if (!Detail::routeValue(s.binding, s.candidate.serial.field, active) || polarity.prior[0] != active)
            return SettingsCheck::SERIAL_SOURCE;
    }
    return SettingsCheck::NONE;
}
const char* checkMessage(SettingsCheck check) {
    return check == SettingsCheck::TRIGGER_POLARITY ? "TL57 contact change on a start input" :
        check == SettingsCheck::PROTECTED_CHANGE ? "undeclared TL57 protected input or brake change" :
        check == SettingsCheck::SERIAL_SOURCE ? "TL57 stored serial word differs from the active route" :
        "kept TL57 stored bit outside the write domain";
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
    const auto check = s.readOnly ? SettingsCheck::NONE : admitPrior(s);
    for (uint8_t i = 0; i < s.fieldCount && !s.readOnly; ++i) {
        auto& f = s.fields[i];
        f.changed = !std::equal(f.desired, f.desired + f.count, f.prior);
    }
    if (check != SettingsCheck::NONE) {
        s.check = check;
        finish(s, ActionOutcome::REPLY_ERROR, failure(check == SettingsCheck::RESERVED_BITS ?
            MoveError::INVALID_REQUEST : MoveError::READINESS, checkMessage(check)));
        return;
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
    if (endsAtWrite(candidate.kind))
        return failure(MoveError::INVALID_OPERATION, "TL57 serial and save edits use Communication.h and Persistence.h");
    return Detail::prepareEdit(output, candidate, p, operationId, now, deadline);
}

Status Detail::prepareEdit(SettingsContext& output, const SettingsCandidate& candidate, const SettingsPrerequisites& p,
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
    if (candidate.kind == SettingsKind::OUTPUTS && !p.outputLoadsQualified)
        return failure(MoveError::READINESS, "TL57 output edit needs qualified loads");
    const uint64_t writeDeadline = std::min(deadline, Detail::saturatingAdd(p.state.earliestUs, p.maximumAgeUs));
    if (writeDeadline <= now) return failure(MoveError::STALE_CONFIGURATION, "expired stationary evidence");
    SettingsField fields[SETTINGS_MAX_FIELDS];
    uint8_t count = 0;
    layout(candidate, fields, count);
    const bool save = candidate.kind == SettingsKind::SAVE;
    const auto wire = checkWire(p.binding.target.address, fields, count, true, !save);
    if (!wire) return wire;
    // All checks passed. Preserve a candidate supplied from the previous context.
    const SettingsCandidate copy = candidate;
    output.~SettingsContext(); new (&output) SettingsContext();
    output.binding = p.binding; output.candidate = copy; output.operationId = operationId;
    output.fieldCount = count; std::copy(fields, fields + count, output.fields);
    output.servicedUs = now; output.writeDeadlineUs = writeDeadline; output.deadlineUs = deadline;
    output.protectedChange = p.protectedChange; output.state = ActionState::ACTIVE;
    // A save is a command: it starts at its write, with no prior word to compare.
    if (save) { output.phase = SettingsPhase::WRITE; output.fields[0].changed = true; }
    return Ok();
}

Status prepareSettingsRead(SettingsContext& output, const ReadBinding& binding, SettingsKind kind, uint8_t slot,
                           uint32_t operationId, uint64_t now, uint64_t deadline) noexcept {
    if (endsAtWrite(kind)) return failure(MoveError::INVALID_OPERATION, "TL57 serial reads use prepareSerialRead; a save has no read");
    SettingsCandidate candidate;
    candidate.kind = kind; candidate.slot = slot;
    return Detail::prepareObservation(output, binding, candidate, operationId, now, deadline);
}

Status Detail::prepareObservation(SettingsContext& output, const ReadBinding& binding, const SettingsCandidate& candidate,
                                  uint32_t operationId, uint64_t now, uint64_t deadline) noexcept {
    if (!operationId || !Detail::validBinding(binding)) return failure(MoveError::INVALID_TARGET, "invalid TL57 settings binding");
    if (deadline <= now) return failure(MoveError::INVALID_DEADLINE, "expired TL57 settings deadline");
    if (candidate.kind == SettingsKind::SAVE) return failure(MoveError::INVALID_OPERATION, "TL57 save has no read");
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
            parseWriteSingleRegister(e.frame, e.length, {address, work.reg, work.value, writeKind(work.reg)});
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
        if (s.field < s.fieldCount) return Ok();
        // A serial write may move the route and a save has no readable word.
        if (endsAtWrite(s.candidate.kind)) finish(s, ActionOutcome::ACKNOWLEDGED, Ok());
        else { s.phase = SettingsPhase::READBACK; s.field = 0; }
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

Status getInputSettings(const SettingsContext& s, InputSettings& output) noexcept {
    const auto ok = published(s, SettingsKind::INPUTS);
    if (!ok) return ok;
    uint16_t f[INPUT_COUNT];
    for (uint8_t i = 0; i < INPUT_COUNT; ++i) f[i] = observed(s, 1 + i)[0];
    if (!checkedFunctions(f, inputFunction))
        return failure(MoveError::INVALID_REQUEST, "TL57 input function outside the reviewed set", Err::ILLEGAL_VALUE);
    output.normallyClosed = static_cast<uint8_t>(observed(s, 0)[0] & INPUT_PORTS);
    for (uint8_t i = 0; i < INPUT_COUNT; ++i) output.functions[i] = static_cast<InputFunction>(f[i]);
    return Ok();
}

Status getInputFilter(const SettingsContext& s, uint16_t& coefficient) noexcept {
    const auto ok = published(s, SettingsKind::INPUT_FILTER);
    if (!ok) return ok;
    if (observed(s, 0)[0] > MAX_INPUT_FILTER)
        return failure(MoveError::INVALID_REQUEST, "TL57 input filter outside 0..1024", Err::ILLEGAL_VALUE);
    coefficient = observed(s, 0)[0];
    return Ok();
}

Status getOutputSettings(const SettingsContext& s, OutputSettings& output) noexcept {
    const auto ok = published(s, SettingsKind::OUTPUTS);
    if (!ok) return ok;
    uint16_t f[OUTPUT_COUNT];
    for (uint8_t i = 0; i < OUTPUT_COUNT; ++i) f[i] = observed(s, 1 + i)[0];
    const uint16_t forced = observed(s, 3)[0];
    if (!checkedFunctions(f, outputFunction) || forced > OUTPUT_PORTS)
        return failure(MoveError::INVALID_REQUEST, "TL57 output word outside the reviewed set", Err::ILLEGAL_VALUE);
    output.normallyClosed = static_cast<uint8_t>(observed(s, 0)[0] & OUTPUT_PORTS);
    for (uint8_t i = 0; i < OUTPUT_COUNT; ++i) output.functions[i] = static_cast<OutputFunction>(f[i]);
    output.forced = static_cast<uint8_t>(forced);
    return Ok();
}

Status getDirectionScale(const SettingsContext& s, DirectionScale& output) noexcept {
    const auto ok = published(s, SettingsKind::DIRECTION_SCALE);
    if (!ok) return ok;
    const uint16_t direction = observed(s, 0)[0], subdivision = observed(s, 1)[0];
    if (direction > 1 || subdivision < MIN_SUBDIVISION || subdivision > MAX_SUBDIVISION)
        return failure(MoveError::INVALID_REQUEST, "TL57 direction or subdivision outside its domain", Err::ILLEGAL_VALUE);
    output.reversed = direction != 0;
    output.subdivision = subdivision;
    return Ok();
}

bool referenceMayHaveChanged(const SettingsContext& s) noexcept {
    if (s.candidate.kind != SettingsKind::DIRECTION_SCALE) return false;
    for (uint8_t i = 0; i < s.fieldCount; ++i)
        if (s.fields[i].execution == ActionExecution::ACKNOWLEDGED || s.fields[i].execution == ActionExecution::UNKNOWN)
            return true;
    return false;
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

bool Detail::routeValue(const ReadBinding& binding, SerialField field, uint16_t& value) noexcept {
    const auto& t = binding.activeSerial;
    if (field == SerialField::ADDRESS) { value = binding.target.address; return true; }
    for (uint16_t code = 0; code <= MAX_SERIAL_CODE; ++code) {
        const bool match = field == SerialField::BAUD ? t.baud == BAUDS[code] :
            t.dataBits == 8 && t.parity == PARITIES[code] && t.stopBits == STOP_BITS[code];
        if (match) { value = code; return true; }
    }
    return false;
}

bool Detail::applySerial(const SerialSetting& setting, uint8_t& address, ActiveSerialTuple& tuple) noexcept {
    if (setting.field == SerialField::ADDRESS) {
        if (!setting.value || setting.value > MAX_UNICAST) return false;
        address = static_cast<uint8_t>(setting.value);
    } else if (setting.value > MAX_SERIAL_CODE) {
        return false;
    } else if (setting.field == SerialField::BAUD) {
        tuple.baud = BAUDS[setting.value];
    } else {
        tuple.dataBits = 8; tuple.parity = PARITIES[setting.value]; tuple.stopBits = STOP_BITS[setting.value];
    }
    return true;
}
}} // namespace MotorControlRS::Lichuan_TL57_RS485
