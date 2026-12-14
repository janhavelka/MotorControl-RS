// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Homing.h"
#include <algorithm>
#include <cassert>
#include <vector>

using namespace MotorControlRS;
namespace Tl = Lichuan_TL57_RS485;
namespace {
constexpr uint16_t IN_POSITION = 1, HOMED = 2, RUNNING = 4, FAULT = 8;

struct Fixture {
    Tl::HomeCommand cmd;
    Tl::HomePrerequisites facts;
    Tl::HomeContext h;
    std::vector<uint16_t> config = {35, 200, 20, 100, 0, 0};
    std::vector<uint16_t> inputs = {0, 1, 2, 3, 4, 5}; // Polarity, then DI0..DI4 = origin, +limit, -limit, 4, 5.
    explicit Fixture(Tl::HomeMethod method = Tl::HomeMethod::CURRENT_POSITION) {
        auto& b = facts.binding;
        b.target.id = b.target.address = b.target.generation = 1;
        b.activeSerial.known = true; b.activeSerial.baud = 38400; b.activeSerial.dataBits = 8;
        b.activeSerial.parity = SerialParity::NONE; b.activeSerial.stopBits = 1;
        b.configurationGeneration = b.referenceGeneration = 3;
        facts.state.binding = b; facts.state.operationId = 1; facts.state.earliestUs = 4; facts.state.latestUs = 8;
        facts.maximumAgeUs = 5000; facts.externalTriggersInhibited = true;
        facts.maximumRpm = 300; facts.minimumRampMs = 10; facts.switchQualified = true; facts.loop = Tl::LoopMode::OPEN;
        cmd.method = method; cmd.pollIntervalUs = 5; cmd.maxPolls = 3;
        config[0] = static_cast<uint16_t>(method);
    }
    Status prepare() { return Tl::prepareHome(h, cmd, facts, 2, 10, 10000); }
};
std::vector<uint8_t> frame(std::vector<uint8_t> bytes) {
    const auto crc = Tl::calcCrc16(bytes.data(), bytes.size());
    bytes.push_back(static_cast<uint8_t>(crc)); bytes.push_back(static_cast<uint8_t>(crc >> 8));
    return bytes;
}
std::vector<uint8_t> reply(const std::vector<uint16_t>& words) {
    std::vector<uint8_t> bytes = {1, 3, static_cast<uint8_t>(words.size() * 2)};
    for (auto v : words) { bytes.push_back(static_cast<uint8_t>(v >> 8)); bytes.push_back(static_cast<uint8_t>(v)); }
    return frame(bytes);
}
std::vector<uint8_t> state(uint16_t flags, int32_t position, uint16_t speed = 0, uint16_t alarm = 0) {
    const auto bits = static_cast<uint32_t>(position);
    return reply({flags, alarm, 0, 0, static_cast<uint16_t>(bits >> 16), static_cast<uint16_t>(bits), speed});
}
Tl::PreparedMove next(const Tl::HomeContext& h) {
    Tl::PreparedMove w;
    assert(Tl::nextHome(h, std::max(h.eligibleUs, h.servicedUs), w));
    return w;
}
Tl::ActionResponse event(const Tl::HomeContext& h, const std::vector<uint8_t>& bytes) {
    Tl::ActionResponse r;
    r.binding = h.binding;
    auto& e = r.wire.transport;
    e.target = h.binding.target; e.operationId = h.operationId; e.step = h.attempts;
    e.frame = bytes.data(); e.length = bytes.size(); e.txAccepted = next(h).length; e.qualified = true;
    e.earliestUs = e.latestUs = std::max(h.servicedUs, h.eligibleUs) + 2;
    r.wire.responseConfirmed = r.wire.txComplete = true;
    return r;
}
void consume(Tl::HomeContext& h, const std::vector<uint8_t>& bytes) {
    auto r = event(h, bytes);
    assert(Tl::advanceHome(h, r, r.wire.transport.latestUs));
}
// Fixture replies before the start: stored words, inputs, then a stationary unhomed sample at 500.
std::vector<uint8_t> response(const Fixture& f, uint16_t stateFlags = IN_POSITION, int32_t position = 500) {
    const auto w = next(f.h);
    if (w.function == 6) return {w.bytes, w.bytes + w.length};
    if (w.reg == 0x0040) return reply(f.config);
    if (w.reg == 0x0010) return reply(f.inputs);
    return state(stateFlags, position);
}
void throughStart(Fixture& f, uint16_t stateFlags = IN_POSITION, int32_t position = 500) {
    while (f.h.phase != Tl::HomePhase::POLL) {
        assert(f.h.state == ActionState::ACTIVE);
        consume(f.h, response(f, stateFlags, position));
    }
    assert(f.h.trigger == ActionExecution::ACKNOWLEDGED && f.h.coordinateMayHaveChanged);
}
Tl::ActionResponse local(const Tl::HomeContext& h, ReadEventKind kind, std::size_t txAccepted) {
    Tl::ActionResponse r;
    r.binding = h.binding;
    auto& e = r.wire.transport;
    e.kind = kind; e.target = h.binding.target; e.operationId = h.operationId; e.step = h.attempts; e.txAccepted = txAccepted;
    return r;
}

void methods() {
    const struct { unsigned raw; Tl::InputFunction function; uint8_t terminal; bool moves; } expected[] = {
        {17, Tl::InputFunction::NEGATIVE_LIMIT, 2, true}, {18, Tl::InputFunction::POSITIVE_LIMIT, 1, true},
        {24, Tl::InputFunction::ORIGIN, 0, true}, {29, Tl::InputFunction::ORIGIN, 0, true},
        {35, Tl::InputFunction::UNASSIGNED, Tl::NO_INPUT, false}};
    for (const auto& e : expected) {
        const auto* info = Tl::homeMethodInfo(static_cast<Tl::HomeMethod>(e.raw));
        assert(info && info->function == e.function && info->terminal == e.terminal && info->moves == e.moves);
    }
    // Values of the printed 17~35 range that are not methods are refused before TX.
    for (unsigned raw : {0u, 16u, 19u, 23u, 25u, 30u, 34u, 36u}) {
        assert(!Tl::homeMethodInfo(static_cast<Tl::HomeMethod>(raw)));
        Fixture f; f.cmd.method = static_cast<Tl::HomeMethod>(raw);
        assert(!f.prepare() && f.h.state == ActionState::EMPTY);
    }
}

void vectors() {
    // Method 35: stored words, state, one start write and polls. No input read, no other write.
    Fixture f;
    assert(f.prepare());
    auto w = next(f.h);
    assert(w.function == 3 && w.reg == 0x0040 && w.count == 6);
    throughStart(f);
    const auto start = frame({1, 6, 0, 0x4E, 0, 0x10});
    const auto& written = f.h.steps[static_cast<unsigned>(Tl::HomePhase::START)];
    assert(written.requestLength == 8 && std::equal(start.begin(), start.end(), written.request));
    assert(f.h.steps[static_cast<unsigned>(Tl::HomePhase::INPUTS)].requestLength == 0 && f.h.attempts == 3);
    assert(!f.h.needsStop); // Method 35 does not move.
    w = next(f.h);
    assert(w.function == 3 && w.reg == 0x0004 && w.count == 7);
    consume(f.h, state(IN_POSITION | HOMED, 0));
    assert(f.h.state == ActionState::SUCCEEDED && f.h.outcome == ActionOutcome::OBSERVED && f.h.completed);
    // Each switched method reads the inputs and writes the same start word once.
    for (auto method : {Tl::HomeMethod::NEGATIVE_LIMIT, Tl::HomeMethod::POSITIVE_LIMIT, Tl::HomeMethod::POSITIVE_ORIGIN,
                        Tl::HomeMethod::ORIGIN_DEPARTURE}) {
        Fixture m(method);
        assert(m.prepare());
        throughStart(m);
        const unsigned regs[] = {0x0040, 0x0010, 0x0004, 0x004E};
        for (unsigned i = 0; i < 4; ++i) assert(m.h.steps[i].reg == regs[i]);
        assert(m.h.steps[3].write && m.h.steps[3].value == 0x10 && m.h.needsStop && m.h.attempts == 4);
        consume(m.h, state(RUNNING, 300, 200));
        assert(m.h.state == ActionState::ACTIVE && m.h.runningObserved && m.h.needsStop);
        consume(m.h, state(IN_POSITION | HOMED, -7));
        assert(m.h.state == ActionState::SUCCEEDED && m.h.completed && !m.h.needsStop && m.h.polls == 2);
    }
}

void prerequisites() {
    auto refused = [](Fixture& f) {
        f.h.operationId = 77;
        const bool ok = static_cast<bool>(f.prepare());
        return !ok && f.h.operationId == 77 && f.h.state == ActionState::EMPTY;
    };
    Fixture f;
    f.facts.binding.target.address = 0; assert(refused(f));
    f = Fixture(); assert(!Tl::prepareHome(f.h, f.cmd, f.facts, 0, 10, 10000));
    f = Fixture(); assert(!Tl::prepareHome(f.h, f.cmd, f.facts, 2, 10, 10));
    f = Fixture(); f.cmd.pollIntervalUs = 0; assert(refused(f));
    f = Fixture(); f.cmd.maxPolls = 0; assert(refused(f));
    f = Fixture(); f.cmd.maxPolls = Tl::HOME_MAX_POLLS + 1; assert(refused(f));
    f = Fixture(); f.facts.loop = static_cast<Tl::LoopMode>(3); assert(refused(f));
    f = Fixture(); f.facts.externalTriggersInhibited = false; assert(refused(f));
    f = Fixture(); f.facts.state.flags.running = true; assert(refused(f));
    f = Fixture(); f.facts.state.speedRpm = 1; assert(refused(f));
    f = Fixture(); f.facts.state.operationId = 0; assert(refused(f));
    f = Fixture(); f.facts.maximumAgeUs = 5; assert(refused(f));
    f = Fixture(); f.facts.state.binding.referenceGeneration = 2; assert(refused(f));
    // Method 35 needs no switch declaration or envelope.
    f = Fixture(); f.facts.switchQualified = false; f.facts.maximumRpm = 0; f.facts.minimumRampMs = 0;
    assert(f.prepare());
    // A switched method needs both.
    Fixture m(Tl::HomeMethod::NEGATIVE_LIMIT);
    m.facts.switchQualified = false; assert(refused(m));
    m = Fixture(Tl::HomeMethod::NEGATIVE_LIMIT); m.facts.maximumRpm = 0; assert(refused(m));
    m = Fixture(Tl::HomeMethod::NEGATIVE_LIMIT); m.facts.maximumRpm = 3001; assert(refused(m));
    m = Fixture(Tl::HomeMethod::NEGATIVE_LIMIT); m.facts.minimumRampMs = 0; assert(refused(m));
    m = Fixture(Tl::HomeMethod::NEGATIVE_LIMIT); m.facts.minimumRampMs = 2001; assert(refused(m));
    // Pre-start reads and the start are dispatched within the state age; polls within the deadline.
    m = Fixture(Tl::HomeMethod::NEGATIVE_LIMIT);
    assert(m.prepare() && Tl::homeDispatchDeadline(m.h) == 5004);
    Tl::PreparedMove w;
    assert(!Tl::nextHome(m.h, 5004, w) && Tl::nextHome(m.h, 5003, w));
    throughStart(m);
    assert(Tl::homeDispatchDeadline(m.h) == 10000);
}

void configChecks() {
    struct Case { Tl::HomeMethod method; std::vector<uint16_t> config; Tl::HomeCheck check; MoveError why; };
    const Case cases[] = {
        {Tl::HomeMethod::NEGATIVE_LIMIT, {35, 200, 20, 100, 0, 0}, Tl::HomeCheck::METHOD_DIFFERS, MoveError::STALE_CONFIGURATION},
        {Tl::HomeMethod::CURRENT_POSITION, {30, 200, 20, 100, 0, 0}, Tl::HomeCheck::METHOD_DIFFERS, MoveError::STALE_CONFIGURATION},
        {Tl::HomeMethod::CURRENT_POSITION, {35, 3001, 20, 100, 0, 0}, Tl::HomeCheck::SETTINGS_DOMAIN, MoveError::INVALID_REQUEST},
        {Tl::HomeMethod::CURRENT_POSITION, {35, 200, 20, 2001, 0, 0}, Tl::HomeCheck::SETTINGS_DOMAIN, MoveError::INVALID_REQUEST},
        {Tl::HomeMethod::CURRENT_POSITION, {35, 0, 0, 0, 0xFFFF, 0xFFFF}, Tl::HomeCheck::OFFSET_NONZERO, MoveError::UNRESOLVED_BASIS},
        {Tl::HomeMethod::CURRENT_POSITION, {35, 0, 0, 0, 1, 0}, Tl::HomeCheck::OFFSET_NONZERO, MoveError::UNRESOLVED_BASIS},
        {Tl::HomeMethod::NEGATIVE_LIMIT, {17, 0, 20, 100, 0, 0}, Tl::HomeCheck::SPEED_ENVELOPE, MoveError::OPERATING_LIMIT},
        {Tl::HomeMethod::NEGATIVE_LIMIT, {17, 200, 0, 100, 0, 0}, Tl::HomeCheck::SPEED_ENVELOPE, MoveError::OPERATING_LIMIT},
        {Tl::HomeMethod::NEGATIVE_LIMIT, {17, 301, 20, 100, 0, 0}, Tl::HomeCheck::SPEED_ENVELOPE, MoveError::OPERATING_LIMIT},
        {Tl::HomeMethod::NEGATIVE_LIMIT, {17, 200, 301, 100, 0, 0}, Tl::HomeCheck::SPEED_ENVELOPE, MoveError::OPERATING_LIMIT},
        {Tl::HomeMethod::NEGATIVE_LIMIT, {17, 200, 20, 9, 0, 0}, Tl::HomeCheck::SPEED_ENVELOPE, MoveError::OPERATING_LIMIT},
    };
    for (const auto& c : cases) {
        Fixture f(c.method);
        assert(f.prepare());
        consume(f.h, reply(c.config));
        assert(f.h.state == ActionState::FAILED && f.h.check == c.check && f.h.status.detail == static_cast<int32_t>(c.why));
        assert(f.h.trigger == ActionExecution::NOT_TRANSMITTED && f.h.attempts == 1 && !f.h.needsStop && f.h.configKnown);
    }
    // A switched method accepts a signed nonzero offset; its effect stays unpublished.
    Fixture f(Tl::HomeMethod::POSITIVE_ORIGIN);
    f.config = {24, 300, 1, 10, 0x8000, 0};
    assert(f.prepare());
    throughStart(f);
}

void inputChecks() {
    struct Case { Tl::HomeMethod method; std::vector<uint16_t> inputs; bool normallyClosed; Tl::HomeCheck check; };
    const Case cases[] = {
        {Tl::HomeMethod::NEGATIVE_LIMIT, {0, 1, 2, 0, 4, 5}, false, Tl::HomeCheck::SWITCH_TERMINAL},
        {Tl::HomeMethod::NEGATIVE_LIMIT, {0, 3, 2, 1, 4, 5}, false, Tl::HomeCheck::SWITCH_TERMINAL},
        {Tl::HomeMethod::NEGATIVE_LIMIT, {0, 1, 2, 12, 4, 5}, false, Tl::HomeCheck::PATH_TRIGGER},
        {Tl::HomeMethod::POSITIVE_LIMIT, {0, 13, 14, 3, 4, 5}, false, Tl::HomeCheck::PATH_TRIGGER},
        {Tl::HomeMethod::POSITIVE_ORIGIN, {0, 15, 2, 3, 13, 5}, false, Tl::HomeCheck::PATH_TRIGGER},
        {Tl::HomeMethod::NEGATIVE_LIMIT, {0, 1, 2, 3, 3, 5}, false, Tl::HomeCheck::SWITCH_DUPLICATED},
        {Tl::HomeMethod::ORIGIN_DEPARTURE, {0, 1, 1, 3, 4, 5}, false, Tl::HomeCheck::SWITCH_DUPLICATED},
        {Tl::HomeMethod::NEGATIVE_LIMIT, {4, 1, 2, 3, 4, 5}, false, Tl::HomeCheck::CONTACT_TYPE},
        {Tl::HomeMethod::POSITIVE_LIMIT, {0, 1, 2, 3, 4, 5}, true, Tl::HomeCheck::CONTACT_TYPE},
    };
    for (const auto& c : cases) {
        Fixture f(c.method);
        f.inputs = c.inputs; f.facts.normallyClosed = c.normallyClosed;
        assert(f.prepare());
        consume(f.h, response(f));
        consume(f.h, response(f));
        assert(f.h.state == ActionState::FAILED && f.h.check == c.check && f.h.inputsKnown);
        assert(f.h.status.detail == static_cast<int32_t>(MoveError::READINESS) && f.h.trigger == ActionExecution::NOT_TRANSMITTED);
    }
    // A normally closed switch with its polarity bit set passes; other terminals' bits do not matter.
    Fixture f(Tl::HomeMethod::NEGATIVE_LIMIT);
    f.inputs = {0x0004 | 0x0001, 1, 2, 3, 4, 5}; f.facts.normallyClosed = true;
    assert(f.prepare());
    throughStart(f);
}

void stateChecks() {
    struct Case { Tl::HomeMethod method; uint16_t flags; int32_t position; uint16_t speed, alarm; Tl::HomeCheck check; };
    const Case cases[] = {
        {Tl::HomeMethod::CURRENT_POSITION, FAULT, 500, 0, 0, Tl::HomeCheck::FAULT},
        {Tl::HomeMethod::NEGATIVE_LIMIT, IN_POSITION, 500, 0, 3, Tl::HomeCheck::FAULT},
        {Tl::HomeMethod::NEGATIVE_LIMIT, RUNNING, 500, 0, 0, Tl::HomeCheck::NOT_STATIONARY},
        {Tl::HomeMethod::CURRENT_POSITION, IN_POSITION, 500, 1, 0, Tl::HomeCheck::NOT_STATIONARY},
        {Tl::HomeMethod::CURRENT_POSITION, IN_POSITION | HOMED, 0, 0, 0, Tl::HomeCheck::ALREADY_ZERO},
    };
    for (const auto& c : cases) {
        Fixture f(c.method);
        assert(f.prepare());
        while (f.h.phase != Tl::HomePhase::STATE) consume(f.h, response(f));
        consume(f.h, state(c.flags, c.position, c.speed, c.alarm));
        assert(f.h.state == ActionState::FAILED && f.h.check == c.check && f.h.trigger == ActionExecution::NOT_TRANSMITTED);
    }
}

void completion() {
    // A homed bit that stays high from before the start is never completion.
    Fixture f(Tl::HomeMethod::NEGATIVE_LIMIT);
    assert(f.prepare());
    throughStart(f, IN_POSITION | HOMED, 500);
    assert(!f.h.homedLowObserved);
    for (int i = 0; i < 3; ++i) consume(f.h, state(IN_POSITION | HOMED, 500));
    assert(f.h.state == ActionState::FAILED && f.h.outcome == ActionOutcome::OBSERVATION_LIMIT);
    assert(f.h.check == Tl::HomeCheck::HOMED_NOT_RENEWED && f.h.needsStop && !f.h.completed && f.h.polls == 3);
    Tl::PreparedMove w;
    assert(!Tl::nextHome(f.h, f.h.servicedUs + 100, w));
    // Low then high again is a fresh indication.
    assert(f.prepare());
    throughStart(f, IN_POSITION | HOMED, 500);
    consume(f.h, state(RUNNING, 400, 100));
    consume(f.h, state(IN_POSITION | HOMED, 12));
    assert(f.h.completed && f.h.state == ActionState::SUCCEEDED && !f.h.needsStop);
    // Homed while still running or with speed is not complete.
    assert(f.prepare());
    throughStart(f);
    consume(f.h, state(HOMED | RUNNING, 0, 10));
    consume(f.h, state(HOMED, 0, 1));
    assert(f.h.state == ActionState::ACTIVE && !f.h.completed);
    consume(f.h, state(HOMED, 0));
    assert(f.h.completed);
    // A fault during the search ends the sequence; the axis still needs a stop.
    assert(f.prepare());
    throughStart(f);
    consume(f.h, state(RUNNING | FAULT, 100, 50, 2));
    assert(f.h.state == ActionState::FAILED && f.h.check == Tl::HomeCheck::FAULT && f.h.needsStop);
    // Method 35 needs position 0 with a fresh low bit or a position change.
    Fixture z;
    assert(z.prepare());
    throughStart(z, IN_POSITION | HOMED, 500);
    consume(z.h, state(IN_POSITION | HOMED, 500));
    assert(z.h.state == ActionState::ACTIVE);
    consume(z.h, state(IN_POSITION | HOMED, 0));
    assert(z.h.completed && z.h.completionUs == z.h.lastState.earliestUs);
    assert(z.prepare());
    throughStart(z, IN_POSITION, 0);
    consume(z.h, state(IN_POSITION | HOMED, 0));
    assert(z.h.completed);
    assert(z.prepare());
    throughStart(z);
    for (int i = 0; i < 3; ++i) consume(z.h, state(IN_POSITION | HOMED, 500));
    assert(z.h.check == Tl::HomeCheck::HOMED_NOT_RENEWED && !z.h.needsStop && z.h.coordinateMayHaveChanged);
}

void reference() {
    Fixture f;
    f.facts.maximumAgeUs = 5000;
    assert(f.prepare());
    throughStart(f);
    consume(f.h, state(IN_POSITION | HOMED, 0));
    const uint64_t now = f.h.servicedUs;
    AxisReference ref;
    ref.nativePosition = 99;
    assert(!Tl::getHomeReference(f.h, 3, now, 1000, ref) && ref.nativePosition == 99); // The admission generation.
    assert(!Tl::getHomeReference(f.h, 0, now, 1000, ref));
    assert(!Tl::getHomeReference(f.h, 4, f.h.completionUs + 1001, 1000, ref));
    assert(!Tl::getHomeReference(f.h, 4, now - 1, 1000, ref));
    assert(Tl::getHomeReference(f.h, 4, now, 1000, ref));
    assert(ref.nativePosition == 0 && ref.configurationGeneration == 4 && ref.nativeKnown && ref.stationary);
    assert(ref.observedUs == f.h.completionUs && ref.target.address == 1);
    // A closed or unknown loop keeps the basis unresolved.
    for (auto loop : {Tl::LoopMode::CLOSED, Tl::LoopMode::UNKNOWN}) {
        Fixture c; c.facts.loop = loop;
        assert(c.prepare());
        throughStart(c);
        consume(c.h, state(IN_POSITION | HOMED, 0));
        assert(c.h.completed && !Tl::getHomeReference(c.h, 4, c.h.servicedUs, 1000, ref));
    }
    // Switched methods have no documented final coordinate.
    Fixture m(Tl::HomeMethod::POSITIVE_ORIGIN);
    assert(m.prepare());
    throughStart(m);
    consume(m.h, state(IN_POSITION | HOMED, 0));
    assert(m.h.completed && !Tl::getHomeReference(m.h, 4, m.h.servicedUs, 1000, ref));
    // An unfinished home publishes nothing.
    Fixture u;
    assert(u.prepare());
    throughStart(u);
    assert(!Tl::getHomeReference(u.h, 4, u.h.servicedUs, 1000, ref));
}

// Cancellation in each phase ends the sequence; a possible start keeps needsStop.
void cancellation() {
    for (auto method : {Tl::HomeMethod::NEGATIVE_LIMIT, Tl::HomeMethod::CURRENT_POSITION}) {
        const bool moving = method != Tl::HomeMethod::CURRENT_POSITION;
        for (unsigned phase = 0; phase < 5; ++phase) {
            Fixture f(method);
            assert(f.prepare());
            // Skip INPUTS for method 35.
            if (!moving && phase == static_cast<unsigned>(Tl::HomePhase::INPUTS)) continue;
            while (static_cast<unsigned>(f.h.phase) < phase) consume(f.h, response(f));
            const bool started = f.h.phase >= Tl::HomePhase::START;
            if (f.h.phase == Tl::HomePhase::START) {
                // The start is in flight: its reply settles first, then the cancellation ends the sequence.
                const auto bytes = response(f);
                auto r = event(f.h, bytes);
                r.cancelContinuation = true;
                assert(Tl::advanceHome(f.h, r, r.wire.transport.latestUs));
            } else {
                assert(Tl::advanceHome(f.h, local(f.h, ReadEventKind::CANCEL, 0), f.h.servicedUs + 1));
            }
            assert(f.h.state == ActionState::FAILED && f.h.outcome == ActionOutcome::CANCELLED);
            assert(f.h.trigger == (started ? ActionExecution::ACKNOWLEDGED : ActionExecution::NOT_TRANSMITTED));
            assert(f.h.needsStop == (started && moving) && f.h.coordinateMayHaveChanged == started);
            Tl::PreparedMove w;
            assert(!Tl::nextHome(f.h, f.h.servicedUs + 100, w));
        }
    }
}

// A start without a confirmed reply is UNKNOWN and is never resent.
void unknownTrigger() {
    for (unsigned variant = 0; variant < 4; ++variant) {
        Fixture f(Tl::HomeMethod::ORIGIN_DEPARTURE);
        assert(f.prepare());
        while (f.h.phase != Tl::HomePhase::START) consume(f.h, response(f));
        const auto w = next(f.h);
        const auto bytes = response(f);
        auto r = event(f.h, bytes);
        uint64_t now = r.wire.transport.latestUs;
        if (variant == 0) {
            // The request left completely and the reply was lost.
            r = local(f.h, ReadEventKind::TRANSPORT_FAILURE, w.length);
            r.wire.txComplete = true;
            now = f.h.servicedUs + 2;
        }
        if (variant == 1) r.wire.responseConfirmed = false;
        if (variant == 2) { r.wire.transport.latestUs = f.h.deadlineUs + 1; now = f.h.deadlineUs + 1; }
        if (variant == 3) r.wire.transport.executionUnknown = true;
        assert(Tl::advanceHome(f.h, r, now));
        assert(f.h.state == ActionState::FAILED && f.h.trigger == ActionExecution::UNKNOWN);
        assert(f.h.needsStop && f.h.coordinateMayHaveChanged && f.h.attempts == 4);
        Tl::PreparedMove again;
        assert(!Tl::nextHome(f.h, f.h.servicedUs + 1, again));
        AxisReference ref;
        assert(!Tl::getHomeReference(f.h, 4, f.h.servicedUs, 1000, ref));
    }
    // A documented exception is a rejected start: nothing moved.
    Fixture f(Tl::HomeMethod::NEGATIVE_LIMIT);
    assert(f.prepare());
    while (f.h.phase != Tl::HomePhase::START) consume(f.h, response(f));
    consume(f.h, frame({1, 0x86, 4}));
    assert(f.h.state == ActionState::FAILED && f.h.trigger == ActionExecution::REJECTED);
    assert(!f.h.needsStop && !f.h.coordinateMayHaveChanged);
    // An undocumented exception code leaves the start unknown.
    assert(f.prepare());
    while (f.h.phase != Tl::HomePhase::START) consume(f.h, response(f));
    consume(f.h, frame({1, 0x86, 6}));
    assert(f.h.trigger == ActionExecution::UNKNOWN && f.h.needsStop);
}

void deadlines() {
    // A pre-start reply after the state age bound ends the sequence before the start.
    Fixture f(Tl::HomeMethod::NEGATIVE_LIMIT);
    f.facts.maximumAgeUs = 100; // Dispatch bound 104.
    assert(f.prepare());
    auto bytes = response(f);
    auto r = event(f.h, bytes);
    r.wire.transport.earliestUs = r.wire.transport.latestUs = 104;
    assert(Tl::advanceHome(f.h, r, 104));
    assert(f.h.outcome == ActionOutcome::DEADLINE && f.h.trigger == ActionExecution::NOT_TRANSMITTED);
    // A start dispatched in time settles after that bound, then polls run to the operation deadline.
    assert(f.prepare());
    while (f.h.phase != Tl::HomePhase::START) consume(f.h, response(f));
    bytes = response(f);
    r = event(f.h, bytes);
    r.wire.transport.earliestUs = r.wire.transport.latestUs = 110;
    assert(Tl::advanceHome(f.h, r, 110));
    assert(f.h.phase == Tl::HomePhase::POLL && f.h.trigger == ActionExecution::ACKNOWLEDGED && f.h.needsStop);
    // A deadline in POLL leaves the drive possibly moving.
    assert(Tl::advanceHome(f.h, local(f.h, ReadEventKind::DEADLINE, 0), 10000));
    assert(f.h.outcome == ActionOutcome::DEADLINE && f.h.needsStop && !f.h.completed);
    // Envelope errors leave the context unchanged.
    assert(f.prepare());
    bytes = response(f);
    r = event(f.h, bytes);
    ++r.binding.referenceGeneration;
    assert(!Tl::advanceHome(f.h, r, 20) && f.h.attempts == 0);
    r = event(f.h, bytes); r.wire.transport.step = 1;
    assert(!Tl::advanceHome(f.h, r, 20) && f.h.attempts == 0);
    r = event(f.h, bytes); r.wire.transport.frame = reinterpret_cast<const uint8_t*>(&f.h);
    assert(!Tl::advanceHome(f.h, r, 20) && f.h.attempts == 0 && f.h.state == ActionState::ACTIVE);
    // A transport failure on a read ends the sequence without a start.
    assert(Tl::advanceHome(f.h, local(f.h, ReadEventKind::TRANSPORT_FAILURE, 0), f.h.servicedUs + 1));
    assert(f.h.outcome == ActionOutcome::TRANSPORT_ERROR && f.h.trigger == ActionExecution::NOT_TRANSMITTED);
}
} // namespace

int main() {
    methods();
    vectors();
    prerequisites();
    configChecks();
    inputChecks();
    stateChecks();
    completion();
    reference();
    cancellation();
    unknownTrigger();
    deadlines();
    return 0;
}
