// SPDX-License-Identifier: MIT
// TL57 serial commissioning and save: software only, no fixture.
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Actions.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Communication.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Persistence.h"
#include <cassert>
#include <vector>

using namespace MotorControlRS;
namespace Tl = Lichuan_TL57_RS485;
namespace {
constexpr uint64_t DEADLINE = 100000;

Tl::ReadBinding binding(uint8_t address = 1, uint32_t baud = 38400, SerialParity parity = SerialParity::NONE,
                        uint8_t stopBits = 1) {
    Tl::ReadBinding b;
    b.target.id = b.target.address = address; b.target.generation = 1;
    b.activeSerial.known = true; b.activeSerial.baud = baud; b.activeSerial.dataBits = 8;
    b.activeSerial.parity = parity; b.activeSerial.stopBits = stopBits;
    b.configurationGeneration = b.referenceGeneration = 3;
    return b;
}
Tl::SerialSetting setting(Tl::SerialField field, uint16_t value) {
    Tl::SerialSetting s;
    s.field = field; s.value = value;
    return s;
}
Tl::SettingsCandidate candidate(const Tl::SerialSetting& s) {
    Tl::SettingsCandidate c;
    c.kind = Tl::SettingsKind::SERIAL; c.serial = s;
    return c;
}
Tl::SettingsCandidate save() {
    Tl::SettingsCandidate c;
    c.kind = Tl::SettingsKind::SAVE;
    return c;
}
Tl::SettingsPrerequisites facts(const Tl::SettingsCandidate& c) {
    Tl::SettingsPrerequisites p;
    p.binding = binding();
    p.state.binding = p.binding; p.state.operationId = 1; p.state.earliestUs = 4; p.state.latestUs = 8;
    p.maximumAgeUs = 50000;
    p.inhibition.binding = p.binding; p.inhibition.candidate = c; p.inhibition.untilUs = DEADLINE;
    return p;
}
Tl::SerialChange change(Tl::SerialField field, uint16_t value) {
    Tl::SerialChange c;
    c.setting = setting(field, value);
    c.addressSwitchesOff = c.baudSwitchOn = c.endpointVacant = c.routeBackQualified = true;
    return c;
}
std::vector<uint8_t> frame(std::vector<uint8_t> bytes) {
    const auto crc = Tl::calcCrc16(bytes.data(), bytes.size());
    bytes.push_back(static_cast<uint8_t>(crc)); bytes.push_back(static_cast<uint8_t>(crc >> 8));
    return bytes;
}
std::vector<uint8_t> reply(uint8_t address, uint16_t word) {
    return frame({address, 3, 2, static_cast<uint8_t>(word >> 8), static_cast<uint8_t>(word)});
}
Tl::PreparedMove next(const Tl::SettingsContext& s) {
    Tl::PreparedMove w;
    assert(Tl::nextSettings(s, s.servicedUs, w));
    return w;
}
Tl::ActionResponse event(const Tl::SettingsContext& s, const std::vector<uint8_t>& bytes, std::size_t txLength) {
    Tl::ActionResponse r;
    r.binding = s.binding;
    auto& e = r.wire.transport;
    e.target = s.binding.target; e.operationId = s.operationId; e.step = s.attempts;
    e.frame = bytes.data(); e.length = bytes.size(); e.txAccepted = txLength; e.qualified = true;
    e.earliestUs = e.latestUs = s.servicedUs + 2;
    r.wire.responseConfirmed = r.wire.txComplete = true;
    return r;
}
void consume(Tl::SettingsContext& s, const std::vector<uint8_t>& bytes) {
    const auto w = next(s);
    auto r = event(s, bytes, w.length);
    assert(Tl::advanceSettings(s, r, r.wire.transport.latestUs));
}
// The request was sent and no reply arrived: execution is unknown.
void timeout(Tl::SettingsContext& s) {
    const auto w = next(s);
    Tl::ActionResponse r;
    r.binding = s.binding;
    auto& e = r.wire.transport;
    e.target = s.binding.target; e.operationId = s.operationId; e.step = s.attempts;
    e.kind = ReadEventKind::TRANSPORT_FAILURE; e.txAccepted = w.length; e.executionUnknown = true;
    r.wire.txComplete = true;
    assert(Tl::advanceSettings(s, r, s.servicedUs + 2));
}
std::vector<uint8_t> echo(const Tl::PreparedMove& w) { return std::vector<uint8_t>(w.bytes, w.bytes + w.length); }
bool noStep(const Tl::SettingsContext& s) {
    Tl::PreparedMove w;
    return !Tl::nextSettings(s, s.servicedUs, w);
}
// Prior read, then one acknowledged write.
Tl::SettingsContext acknowledgedChange(Tl::SerialField field, uint16_t value, uint16_t stored) {
    const auto c = change(field, value);
    Tl::SettingsContext s;
    assert(Tl::prepareSerialChange(s, c, facts(candidate(c.setting)), 2, 10, DEADLINE));
    consume(s, reply(1, stored));
    consume(s, echo(next(s)));
    assert(s.state == ActionState::SUCCEEDED && s.outcome == ActionOutcome::ACKNOWLEDGED);
    return s;
}

void domainsAndReads() {
    using F = Tl::SerialField;
    assert(Tl::checkSettings(candidate(setting(F::ADDRESS, 1))) && Tl::checkSettings(candidate(setting(F::ADDRESS, 247))));
    assert(!Tl::checkSettings(candidate(setting(F::ADDRESS, 0))) && !Tl::checkSettings(candidate(setting(F::ADDRESS, 248))));
    for (auto field : {F::FORMAT, F::BAUD}) {
        assert(Tl::checkSettings(candidate(setting(field, 0))) && Tl::checkSettings(candidate(setting(field, 3))));
        assert(!Tl::checkSettings(candidate(setting(field, 4))));
    }
    assert(!Tl::checkSettings(candidate(setting(static_cast<F>(3), 0))));
    auto slotted = candidate(setting(F::FORMAT, 1)); slotted.slot = 1;
    assert(!Tl::checkSettings(slotted));
    assert(Tl::checkSettings(save()));
    // The generic paths refuse both kinds; the dedicated APIs own them.
    Tl::SettingsContext s;
    for (const auto& c : {candidate(setting(F::FORMAT, 1)), save()}) {
        const auto refused = Tl::prepareSettings(s, c, facts(c), 2, 10, DEADLINE);
        assert(!refused && refused.detail == static_cast<int32_t>(MoveError::INVALID_OPERATION));
        assert(!Tl::prepareSettingsRead(s, binding(), c.kind, 0, 2, 10, DEADLINE));
        assert(s.state == ActionState::EMPTY);
    }
    // One FC03 word per field; the stored word is published as read.
    const uint16_t regs[] = {0x0020, 0x0021, 0x0028};
    for (uint8_t i = 0; i < 3; ++i) {
        const auto field = static_cast<F>(i);
        assert(Tl::prepareSerialRead(s, binding(), field, 2, 10, DEADLINE));
        const auto w = next(s);
        assert(w.function == 3 && w.reg == regs[i] && w.count == 1);
        const uint16_t top = field == F::ADDRESS ? 254 : 3;
        consume(s, reply(1, top));
        Tl::SerialSetting value;
        assert(Tl::getSerialSetting(s, value) && value.field == field && value.value == top);
        assert(Tl::prepareSerialRead(s, binding(), field, 2, 10, DEADLINE));
        consume(s, reply(1, static_cast<uint16_t>(top + 1)));
        assert(s.state == ActionState::SUCCEEDED && !Tl::getSerialSetting(s, value));
    }
    assert(!Tl::prepareSerialRead(s, binding(), static_cast<F>(3), 2, 10, DEADLINE));
}

void declarations() {
    using F = Tl::SerialField;
    Tl::SettingsContext s;
    const auto refused = [&](const Tl::SerialChange& c, const Tl::SettingsPrerequisites& p) {
        const auto status = Tl::prepareSerialChange(s, c, p, 2, 10, DEADLINE);
        return !status && s.state == ActionState::EMPTY;
    };
    // Every field needs a route back; the address needs SW1..SW4 OFF and a vacant
    // endpoint; the baud needs SW5 ON. The format has no switch.
    auto c = change(F::FORMAT, 2); c.routeBackQualified = false;
    assert(refused(c, facts(candidate(c.setting))));
    c = change(F::ADDRESS, 5); c.addressSwitchesOff = false;
    assert(refused(c, facts(candidate(c.setting))));
    c = change(F::ADDRESS, 5); c.endpointVacant = false;
    assert(refused(c, facts(candidate(c.setting))));
    c = change(F::BAUD, 3); c.baudSwitchOn = false;
    assert(refused(c, facts(candidate(c.setting))));
    c = change(F::FORMAT, 2); c.addressSwitchesOff = c.baudSwitchOn = c.endpointVacant = false;
    assert(Tl::prepareSerialChange(s, c, facts(candidate(c.setting)), 2, 10, DEADLINE));
    // The active route's own value is not a change: address 1, 8N1 (0), 38400 (1).
    for (const auto& same : {change(F::ADDRESS, 1), change(F::FORMAT, 0), change(F::BAUD, 1)}) {
        s = Tl::SettingsContext();
        assert(refused(same, facts(candidate(same.setting))));
    }
    // Out-of-domain values, a foreign inhibition and missing stationary state.
    s = Tl::SettingsContext();
    c = change(F::ADDRESS, 248);
    assert(refused(c, facts(candidate(c.setting))));
    c = change(F::ADDRESS, 5);
    assert(refused(c, facts(candidate(setting(F::ADDRESS, 6)))));
    auto p = facts(candidate(c.setting)); p.state.operationId = 0;
    assert(refused(c, p));
}

void acknowledgedWrite() {
    using F = Tl::SerialField;
    auto s = acknowledgedChange(F::ADDRESS, 5, 1);
    // Prior read, then one FC06 commissioning write at the old address. Nothing follows.
    assert(s.attempts == 2 && s.steps[0].function == 3 && s.steps[0].reg == 0x0020);
    assert((std::vector<uint8_t>(s.steps[1].request, s.steps[1].request + s.steps[1].requestLength) ==
            frame({1, 6, 0, 0x20, 0, 5})));
    assert(s.fields[0].execution == ActionExecution::ACKNOWLEDGED && noStep(s));
    assert(Tl::settingsEffect(s) == Tl::SettingsEffect::WRITTEN && !s.readbackKnown);
    Tl::SerialSetting value;
    assert(!Tl::getSerialSetting(s, value)); // An edit publishes no stored word.
    for (uint8_t i = 0; i < s.attempts; ++i) assert(s.steps[i].reg != 0x004F);
    // Format and baud codes go to their own words.
    s = acknowledgedChange(F::FORMAT, 2, 0);
    assert(s.steps[1].reg == 0x0021 && s.steps[1].value == 2);
    s = acknowledgedChange(F::BAUD, 3, 1);
    assert(s.steps[1].reg == 0x0028 && s.steps[1].value == 3);
}

void serialSource() {
    using F = Tl::SerialField;
    // A stored word that differs from the active route stops before any write.
    const struct { F field; uint16_t value, stored; } cases[] = {{F::BAUD, 3, 0}, {F::ADDRESS, 5, 9}, {F::FORMAT, 2, 1}};
    for (const auto& k : cases) {
        const auto c = change(k.field, k.value);
        Tl::SettingsContext s;
        assert(Tl::prepareSerialChange(s, c, facts(candidate(c.setting)), 2, 10, DEADLINE));
        consume(s, reply(1, k.stored));
        assert(s.state == ActionState::FAILED && s.check == Tl::SettingsCheck::SERIAL_SOURCE);
        assert(s.status.detail == static_cast<int32_t>(MoveError::READINESS) && s.attempts == 1);
        assert(s.fields[0].execution == ActionExecution::NOT_TRANSMITTED);
        assert(Tl::settingsEffect(s) == Tl::SettingsEffect::NOT_WRITTEN);
        Tl::SerialTransition t;
        assert(!Tl::beginSerialTransition(t, s, 0, 1, s.servicedUs, DEADLINE) && t.state == ActionState::EMPTY);
    }
}

void uncertainWrites() {
    using F = Tl::SerialField;
    const auto c = change(F::ADDRESS, 5);
    // A lost acknowledgement leaves execution unknown. No step is replayed.
    Tl::SettingsContext s;
    assert(Tl::prepareSerialChange(s, c, facts(candidate(c.setting)), 2, 10, DEADLINE));
    consume(s, reply(1, 1));
    timeout(s);
    assert(s.state == ActionState::FAILED && s.fields[0].execution == ActionExecution::UNKNOWN && noStep(s));
    assert(Tl::settingsEffect(s) == Tl::SettingsEffect::UNKNOWN && s.attempts == 2);
    Tl::SerialTransition t;
    assert(Tl::beginSerialTransition(t, s, 1000, 2, s.servicedUs, DEADLINE));
    assert(t.execution == ActionExecution::UNKNOWN && t.before == 1 && t.state == ActionState::ACTIVE);
    // An unconfirmed echo is also unknown.
    assert(Tl::prepareSerialChange(s, c, facts(candidate(c.setting)), 2, 10, DEADLINE));
    consume(s, reply(1, 1));
    const auto w = next(s);
    const auto bytes = echo(w);
    auto r = event(s, bytes, w.length);
    r.wire.responseConfirmed = false;
    assert(Tl::advanceSettings(s, r, r.wire.transport.latestUs));
    assert(s.outcome == ActionOutcome::UNCONFIRMED_RESPONSE && s.fields[0].execution == ActionExecution::UNKNOWN);
    // A documented rejection did not execute: there is nothing to check.
    assert(Tl::prepareSerialChange(s, c, facts(candidate(c.setting)), 2, 10, DEADLINE));
    consume(s, reply(1, 1));
    consume(s, frame({1, 0x86, 3}));
    assert(s.fields[0].execution == ActionExecution::REJECTED);
    Tl::SerialTransition rejected;
    assert(!Tl::beginSerialTransition(rejected, s, 0, 1, s.servicedUs, DEADLINE) && rejected.state == ActionState::EMPTY);
    // A read or an unsettled change cannot start a transition.
    assert(Tl::prepareSerialChange(s, c, facts(candidate(c.setting)), 2, 10, DEADLINE));
    assert(!Tl::beginSerialTransition(rejected, s, 0, 1, s.servicedUs, DEADLINE));
    assert(Tl::prepareSerialRead(s, binding(), F::ADDRESS, 2, 10, DEADLINE));
    consume(s, reply(1, 1));
    assert(!Tl::beginSerialTransition(rejected, s, 0, 1, s.servicedUs, DEADLINE));
}

// Run one check at route: a reply of word, or no reply.
Tl::SettingsContext check(Tl::SerialTransition& t, const Tl::ReadBinding& route, uint32_t id, uint64_t now,
                          bool answer, uint16_t word) {
    Tl::SettingsContext c;
    assert(Tl::prepareSerialCheck(t, c, route, id, now, t.deadlineUs));
    if (answer) consume(c, reply(route.target.address, word));
    else timeout(c);
    assert(c.state != ActionState::ACTIVE);
    return c;
}

void transitionChecks() {
    using F = Tl::SerialField;
    auto s = acknowledgedChange(F::ADDRESS, 5, 1);
    Tl::SerialTransition t;
    assert(!Tl::beginSerialTransition(t, s, 1000, 0, s.servicedUs, DEADLINE));
    assert(!Tl::beginSerialTransition(t, s, 1000, Tl::SERIAL_MAX_CHECKS + 1, s.servicedUs, DEADLINE));
    assert(!Tl::beginSerialTransition(t, s, DEADLINE, 2, s.servicedUs, DEADLINE));
    assert(Tl::beginSerialTransition(t, s, 1000, 3, s.servicedUs, DEADLINE));
    assert(t.eligibleUs == s.servicedUs + 1000 && t.requested.value == 5 && t.operationId == 2);
    assert(t.beforeRoute.route.address == 1 && t.requestedRoute.route.address == 5);
    assert(Tl::serialActivation(t) == Tl::SerialActivation::UNOBSERVED);
    const auto before = binding(), requested = binding(5);
    Tl::SettingsContext c;
    // Too early, a route that is neither, a wrong tuple and a long deadline are refused.
    assert(!Tl::prepareSerialCheck(t, c, requested, 7, t.eligibleUs - 1, t.deadlineUs));
    assert(!Tl::prepareSerialCheck(t, c, binding(6), 7, t.eligibleUs, t.deadlineUs));
    const auto wrongTuple = Tl::prepareSerialCheck(t, c, binding(5, 9600), 7, t.eligibleUs, t.deadlineUs);
    assert(!wrongTuple && wrongTuple.detail == static_cast<int32_t>(MoveError::WRONG_CORRELATION));
    assert(!Tl::prepareSerialCheck(t, c, requested, 7, t.eligibleUs, t.deadlineUs + 1));
    assert(t.checks == 0 && c.state == ActionState::EMPTY);
    // One check at a time; a different read is not the pending check.
    assert(Tl::prepareSerialCheck(t, c, before, 7, t.eligibleUs, t.deadlineUs));
    Tl::SettingsContext other;
    assert(!Tl::prepareSerialCheck(t, other, requested, 8, t.eligibleUs, t.deadlineUs));
    assert(!Tl::recordSerialCheck(t, c, t.eligibleUs)); // Not settled yet.
    consume(c, reply(1, 5));
    Tl::SettingsContext foreign = c; foreign.operationId = 9;
    assert(!Tl::recordSerialCheck(t, foreign, c.servicedUs));
    // The before route answers with the requested word: stored, not active there.
    assert(Tl::recordSerialCheck(t, c, c.servicedUs) && t.beforeRoute.answered && t.beforeRoute.word == 5);
    assert(Tl::serialActivation(t) == Tl::SerialActivation::STORED_INACTIVE && t.state == ActionState::ACTIVE);
    // The requested route answers with the requested word: active.
    const auto done = check(t, requested, 10, c.servicedUs, true, 5);
    assert(Tl::recordSerialCheck(t, done, done.servicedUs));
    assert(Tl::serialActivation(t) == Tl::SerialActivation::ACTIVE && t.state == ActionState::SUCCEEDED);
    assert(t.requestedRoute.operationId == 10 && t.checks == 2 && t.requestedRoute.checks == 1);
    assert(!Tl::prepareSerialCheck(t, other, requested, 11, done.servicedUs, t.deadlineUs));
}

void transitionLimits() {
    using F = Tl::SerialField;
    // Checks run out with no reply: the transition fails unobserved.
    auto s = acknowledgedChange(F::BAUD, 3, 1);
    Tl::SerialTransition t;
    assert(Tl::beginSerialTransition(t, s, 500, 2, s.servicedUs, DEADLINE));
    const auto requested = binding(1, 9600), before = binding();
    assert(t.requestedRoute.route.serial.baud == 9600);
    auto c = check(t, requested, 7, t.eligibleUs, false, 0);
    assert(Tl::recordSerialCheck(t, c, c.servicedUs) && t.state == ActionState::ACTIVE && !t.requestedRoute.answered);
    c = check(t, before, 8, c.servicedUs, true, 1);
    assert(Tl::recordSerialCheck(t, c, c.servicedUs) && t.state == ActionState::FAILED);
    assert(Tl::serialActivation(t) == Tl::SerialActivation::STORED_UNCHANGED);
    Tl::SettingsContext spare;
    assert(!Tl::prepareSerialCheck(t, spare, requested, 9, c.servicedUs, t.deadlineUs));
    // The deadline ends the transition at the next record.
    s = acknowledgedChange(F::FORMAT, 2, 0);
    assert(Tl::beginSerialTransition(t, s, 0, 4, s.servicedUs, s.servicedUs + 100));
    const auto even = binding(1, 38400, SerialParity::EVEN);
    assert(t.requestedRoute.route.serial.parity == SerialParity::EVEN);
    c = check(t, even, 7, t.eligibleUs, false, 0);
    assert(Tl::recordSerialCheck(t, c, t.deadlineUs) && t.state == ActionState::FAILED && t.checks == 1);
    // A third value at the before route conflicts with both stored states.
    s = acknowledgedChange(F::ADDRESS, 5, 1);
    assert(Tl::beginSerialTransition(t, s, 0, 2, s.servicedUs, DEADLINE));
    c = check(t, before, 7, t.eligibleUs, true, 9);
    assert(Tl::recordSerialCheck(t, c, c.servicedUs) && Tl::serialActivation(t) == Tl::SerialActivation::CONFLICT);
    // The requested route answering with another word conflicts too.
    assert(Tl::beginSerialTransition(t, s, 0, 2, s.servicedUs, DEADLINE));
    c = check(t, binding(5), 7, t.eligibleUs, true, 1);
    assert(Tl::recordSerialCheck(t, c, c.servicedUs) && Tl::serialActivation(t) == Tl::SerialActivation::CONFLICT);
    // A reply acquired before the declared delay is stale: no word is recorded.
    assert(Tl::beginSerialTransition(t, s, 50, 2, s.servicedUs, DEADLINE));
    c = check(t, binding(5), 7, t.eligibleUs, true, 5);
    c.steps[0].earliestUs = t.eligibleUs - 1;
    assert(Tl::recordSerialCheck(t, c, c.servicedUs) && !t.requestedRoute.answered);
    assert(Tl::serialActivation(t) == Tl::SerialActivation::UNOBSERVED && t.state == ActionState::ACTIVE);
}

Tl::ConfigurationObservation backup() {
    Tl::ConfigurationObservation b;
    b.binding = binding(); b.operationId = 7; b.earliestUs = 2; b.latestUs = 6;
    b.storedAddress = 1; b.storedSerialFormat = 0; b.storedBaud = 1;
    return b;
}

void saveCommand() {
    Tl::PersistenceRequest request;
    request.backup = backup();
    Tl::SettingsContext s;
    assert(Tl::preparePersistence(s, request, facts(save()), 2, 10, DEADLINE));
    // One FC06 0x004F = 0x0200 (TL-EX p. 12: 01 06 00 4F 02 00 B9 7D). No read before or after.
    assert(Tl::saveDurability(s) == Tl::SaveDurability::NOT_SAVED);
    const auto w = next(s);
    assert((std::vector<uint8_t>(w.bytes, w.bytes + w.length) == std::vector<uint8_t>{1, 6, 0, 0x4F, 2, 0, 0xB9, 0x7D}));
    assert(s.phase == Tl::SettingsPhase::WRITE && !s.priorKnown);
    consume(s, echo(w));
    assert(s.state == ActionState::SUCCEEDED && s.outcome == ActionOutcome::ACKNOWLEDGED && s.attempts == 1 && noStep(s));
    assert(Tl::saveDurability(s) == Tl::SaveDurability::UNVERIFIED && Tl::settingsEffect(s) == Tl::SettingsEffect::WRITTEN);
    assert(s.backup.operationId == 7 && s.backup.latestUs == 6 && s.backup.storedBaud == 1 && !s.backup.serialRouteChange);
    // A lost acknowledgement: unknown, never replayed.
    assert(Tl::preparePersistence(s, request, facts(save()), 2, 10, DEADLINE));
    timeout(s);
    assert(s.state == ActionState::FAILED && Tl::saveDurability(s) == Tl::SaveDurability::UNKNOWN && noStep(s));
    // A documented rejection saved nothing.
    assert(Tl::preparePersistence(s, request, facts(save()), 2, 10, DEADLINE));
    consume(s, frame({1, 0x86, 3}));
    assert(s.fields[0].execution == ActionExecution::REJECTED && Tl::saveDurability(s) == Tl::SaveDurability::NOT_SAVED);
}

void saveRefusals() {
    Tl::SettingsContext s;
    const auto refused = [&](const Tl::PersistenceRequest& r, const Tl::SettingsPrerequisites& p) {
        const auto status = Tl::preparePersistence(s, r, p, 2, 10, DEADLINE);
        return !status && s.state == ActionState::EMPTY;
    };
    Tl::PersistenceRequest r;
    r.backup = backup();
    // The backup must belong to this binding, generations included, and precede the save.
    auto other = r; other.backup.operationId = 0;
    assert(refused(other, facts(save())));
    other = r; other.backup.binding.configurationGeneration = 4;
    assert(refused(other, facts(save())));
    other = r; other.backup.latestUs = 11;
    assert(refused(other, facts(save())));
    // Stored serial words that differ from the active route need a declaration.
    other = r; other.backup.storedBaud = 0;
    assert(refused(other, facts(save())));
    other.serialRouteChange = true;
    assert(Tl::preparePersistence(s, other, facts(save()), 2, 10, DEADLINE) && s.backup.serialRouteChange);
    // Edit prerequisites still apply.
    s = Tl::SettingsContext();
    auto p = facts(save()); p.inhibition.candidate = candidate(setting(Tl::SerialField::FORMAT, 1));
    assert(refused(r, p));
    p = facts(save()); p.state.operationId = 0;
    assert(refused(r, p));
    // Factory restore is unsupported before any write.
    other = r; other.kind = Tl::PersistenceKind::FACTORY_RESTORE;
    const auto restore = Tl::preparePersistence(s, other, facts(save()), 2, 10, DEADLINE);
    assert(!restore && restore.code == Err::UNSUPPORTED && s.state == ActionState::EMPTY);
    other.kind = static_cast<Tl::PersistenceKind>(2);
    assert(refused(other, facts(save())));
}

void clearAlarmIsSeparate() {
    // Clear alarm is the stage 04 action 0x004F = 0x0300: not a save, restore or restart.
    Tl::ActionContext a;
    ActionRequest request;
    request.kind = ActionKind::CLEAR_ALARM;
    assert(Tl::prepareAction(a, binding(), request, 2, 10, DEADLINE));
    assert(a.reg == 0x004F && a.value == 0x0300);
}
} // namespace

int main() {
    domainsAndReads();
    declarations();
    acknowledgedWrite();
    serialSource();
    uncertainWrites();
    transitionChecks();
    transitionLimits();
    saveCommand();
    saveRefusals();
    clearAlarmIsSeparate();
    return 0;
}
