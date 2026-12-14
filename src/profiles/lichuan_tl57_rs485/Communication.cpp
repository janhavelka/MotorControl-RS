// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Communication.h"
#include "Binding.h"
#include "SettingsDetail.h"
#include "../../ProbeEvidence.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {
namespace {
constexpr uint16_t MAX_STORED_ADDRESS = 254, MAX_SERIAL_CODE = 3; // TL-USER p. 17 printed ranges.

Status failure(MoveError why, const char* message, Err code = Err::INVALID_CONFIG) {
    return Status(code, static_cast<int32_t>(why), message);
}
SettingsCandidate serialCandidate(const SerialSetting& setting) {
    SettingsCandidate c;
    c.kind = SettingsKind::SERIAL; c.serial = setting;
    return c;
}
// A read has no desired value; 1 lies inside every field's domain.
SettingsCandidate serialReadCandidate(SerialField field) {
    SerialSetting s;
    s.field = field; s.value = 1;
    return serialCandidate(s);
}
bool serialContext(const SettingsContext& s) {
    return s.candidate.kind == SettingsKind::SERIAL && s.fieldCount == 1 && s.fields[0].count == 1;
}
bool settled(const SettingsContext& s) { return s.state == ActionState::SUCCEEDED || s.state == ActionState::FAILED; }
SerialRoute routeOf(const ReadBinding& b) {
    SerialRoute r;
    r.address = b.target.address; r.serial = b.activeSerial;
    return r;
}
bool sameRoute(const SerialRoute& r, const ReadBinding& b) {
    return r.address == b.target.address && ProbeDetail::sameTuple(r.serial, b.activeSerial);
}
} // namespace

Status prepareSerialChange(SettingsContext& output, const SerialChange& change, const SettingsPrerequisites& p,
                           uint32_t operationId, uint64_t now, uint64_t deadline) noexcept {
    const auto& v = change.setting;
    const auto candidate = serialCandidate(v);
    const auto checked = checkSettings(candidate);
    if (!checked) return checked;
    if (!Detail::validBinding(p.binding)) return failure(MoveError::INVALID_TARGET, "invalid TL57 serial binding");
    // The drive reports no switch state: the caller declares the route source.
    const bool address = v.field == SerialField::ADDRESS, baud = v.field == SerialField::BAUD;
    if (!change.routeBackQualified || (address && (!change.addressSwitchesOff || !change.endpointVacant)) ||
        (baud && !change.baudSwitchOn))
        return failure(MoveError::READINESS, "TL57 serial change needs its switch, endpoint and route-back declarations");
    uint16_t active = 0;
    if (!Detail::routeValue(p.binding, v.field, active))
        return failure(MoveError::INVALID_TARGET, "TL57 active route outside the documented codes");
    if (active == v.value) return failure(MoveError::INVALID_REQUEST, "TL57 serial change equals the active route");
    return Detail::prepareEdit(output, candidate, p, operationId, now, deadline);
}

Status prepareSerialRead(SettingsContext& output, const ReadBinding& binding, SerialField field, uint32_t operationId,
                         uint64_t now, uint64_t deadline) noexcept {
    return Detail::prepareObservation(output, binding, serialReadCandidate(field), operationId, now, deadline);
}

Status getSerialSetting(const SettingsContext& s, SerialSetting& output) noexcept {
    if (s.state != ActionState::SUCCEEDED || !s.readOnly || !s.priorKnown || !serialContext(s))
        return failure(MoveError::INVALID_STATE, "no completed TL57 serial read");
    const auto field = s.candidate.serial.field;
    const uint16_t word = s.fields[0].prior[0];
    if (word > (field == SerialField::ADDRESS ? MAX_STORED_ADDRESS : MAX_SERIAL_CODE))
        return failure(MoveError::INVALID_REQUEST, "TL57 stored serial word outside its printed range", Err::ILLEGAL_VALUE);
    output.field = field; output.value = word;
    return Ok();
}

Status beginSerialTransition(SerialTransition& output, const SettingsContext& change, uint64_t checkDelayUs,
                             uint8_t maxChecks, uint64_t now, uint64_t deadline) noexcept {
    if (!serialContext(change) || change.readOnly || !settled(change) || !change.priorKnown)
        return failure(MoveError::INVALID_STATE, "no settled TL57 serial change");
    const auto execution = change.fields[0].execution;
    if (execution != ActionExecution::ACKNOWLEDGED && execution != ActionExecution::UNKNOWN)
        return failure(MoveError::INVALID_STATE, "TL57 serial write was not sent or was rejected");
    if (!maxChecks || maxChecks > SERIAL_MAX_CHECKS) return failure(MoveError::INVALID_REQUEST, "TL57 serial checks outside 1..4");
    if (now < change.servicedUs) return failure(MoveError::CLOCK_ERROR, "TL57 serial transition clock moved backwards");
    const uint64_t eligible = Detail::saturatingAdd(change.servicedUs, checkDelayUs);
    if (deadline <= now || deadline <= eligible)
        return failure(MoveError::INVALID_DEADLINE, "TL57 serial transition ends before its first check");
    SerialTransition t;
    t.requested = change.candidate.serial; t.before = change.fields[0].prior[0];
    t.execution = execution; t.operationId = change.operationId;
    t.eligibleUs = eligible; t.deadlineUs = deadline; t.maxChecks = maxChecks;
    t.beforeRoute.route = t.requestedRoute.route = routeOf(change.binding);
    auto& requested = t.requestedRoute.route;
    if (!Detail::applySerial(t.requested, requested.address, requested.serial))
        return failure(MoveError::INVALID_REQUEST, "TL57 serial change outside its domain");
    t.state = ActionState::ACTIVE;
    output = t;
    return Ok();
}

Status prepareSerialCheck(SerialTransition& t, SettingsContext& check, const ReadBinding& route, uint32_t operationId,
                          uint64_t now, uint64_t deadline) noexcept {
    if (t.state != ActionState::ACTIVE || t.pendingOperationId || t.checks >= t.maxChecks)
        return failure(MoveError::INVALID_STATE, "no TL57 serial check available");
    if (now < t.eligibleUs) return failure(MoveError::READINESS, "TL57 serial check before its declared delay");
    if (now >= t.deadlineUs || deadline > t.deadlineUs)
        return failure(MoveError::INVALID_DEADLINE, "TL57 serial check outside the transition deadline");
    const bool requested = sameRoute(t.requestedRoute.route, route);
    if (!requested && !sameRoute(t.beforeRoute.route, route))
        return failure(MoveError::WRONG_CORRELATION, "TL57 check route is neither the before nor the requested route");
    const auto prepared = Detail::prepareObservation(check, route, serialReadCandidate(t.requested.field),
                                                     operationId, now, deadline);
    if (!prepared) return prepared;
    ++t.checks;
    ++(requested ? t.requestedRoute : t.beforeRoute).checks;
    t.pendingOperationId = operationId; t.pendingRequested = requested;
    return Ok();
}

Status recordSerialCheck(SerialTransition& t, const SettingsContext& check, uint64_t now) noexcept {
    if (t.state != ActionState::ACTIVE || !t.pendingOperationId || check.operationId != t.pendingOperationId ||
        !check.readOnly || !serialContext(check) || check.candidate.serial.field != t.requested.field)
        return failure(MoveError::WRONG_CORRELATION, "not the pending TL57 serial check");
    auto& evidence = t.pendingRequested ? t.requestedRoute : t.beforeRoute;
    if (!sameRoute(evidence.route, check.binding)) return failure(MoveError::WRONG_CORRELATION, "TL57 serial check route changed");
    if (!settled(check)) return failure(MoveError::INVALID_STATE, "TL57 serial check not settled");
    t.pendingOperationId = 0;
    // A reply acquired before the declared delay is stale for this transition.
    const auto& step = check.steps[0];
    if (check.state == ActionState::SUCCEEDED && check.priorKnown && check.attempts && step.earliestUs >= t.eligibleUs) {
        evidence.answered = true; evidence.word = check.fields[0].prior[0]; evidence.operationId = check.operationId;
        evidence.earliestUs = step.earliestUs; evidence.latestUs = step.latestUs;
    }
    if (serialActivation(t) == SerialActivation::ACTIVE) t.state = ActionState::SUCCEEDED;
    else if (t.checks >= t.maxChecks || now >= t.deadlineUs) t.state = ActionState::FAILED;
    return Ok();
}

SerialActivation serialActivation(const SerialTransition& t) noexcept {
    const auto& before = t.beforeRoute;
    const auto& after = t.requestedRoute;
    if (after.answered && after.word == t.requested.value) return SerialActivation::ACTIVE;
    // The requested route answering with another word, or the before route
    // answering with a third value, fits neither stored state.
    if (after.answered || (before.answered && before.word != t.before && before.word != t.requested.value))
        return SerialActivation::CONFLICT;
    if (!before.answered) return SerialActivation::UNOBSERVED;
    return before.word == t.requested.value ? SerialActivation::STORED_INACTIVE : SerialActivation::STORED_UNCHANGED;
}

}} // namespace MotorControlRS::Lichuan_TL57_RS485
