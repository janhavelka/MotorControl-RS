// SPDX-License-Identifier: MIT
// Input-start attribution core (wired bench 08). Every rule that admits an
// ATTRIBUTED outcome has a case here that turns INDETERMINATE (or another named
// outcome) when the witness is missing. Synthetic words only; no bench claim.
#include <MotorControlRS/profiles/ess_rs/InputStart.h>
#include "TestCrc.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>

using namespace MotorControlRS;
using namespace MotorControlRS::ESS_RS;

namespace {
constexpr uint32_t OP = 41;
constexpr uint16_t STOPPED_WORD = 1, RUNNING_WORD = 4, HOMED_WORD = 3;
ReadTarget target() { ReadTarget t; t.id = t.address = 4; t.generation = 7; return t; }
InputStartPrerequisites facts(uint16_t function = 7, uint16_t mode = 0) {
    InputStartPrerequisites p;
    p.target = target(); p.configurationGeneration = 3; p.terminal = 3; p.function = function;
    p.positionModeKnown = true; p.positionMode = mode;
    p.pvTriggerModeKnown = true; p.pvTriggerMode = 0;
    p.sourceInhibitedUntilArmed = true; p.wordOrderKnown = true; p.wordOrder = WordOrder::HIGH_WORD_FIRST;
    p.baselineKnown = true; p.baselineUs = 100;
    const uint16_t words[7] = {0, STOPPED_WORD, 0, 0, 0, 500, 0};
    std::memcpy(p.baselineWords, words, sizeof(words));
    p.expectedKnown = true; p.expectedDisplacement = 1000; p.expectedEndpoint = 1500;
    return p;
}
InputStartOptions options() { InputStartOptions o; o.pollIntervalUs = 50000; o.windowUs = 10000000; return o; }
struct Run {
    InputStartContext c;
    uint64_t now = 1000;
    uint8_t frame[19] = {};
    explicit Run(const InputStartPrerequisites& p = facts(), const InputStartOptions& o = options()) {
        assert(prepareInputStart(c, p, OP, o, now));
    }
    void words(uint16_t motion, int32_t position, uint16_t inputs = 0, uint16_t alarm = 0, uint16_t speed = 0) {
        const uint16_t w[7] = {alarm, motion, inputs, 0, static_cast<uint16_t>(static_cast<uint32_t>(position) >> 16),
                               static_cast<uint16_t>(position), speed};
        frame[0] = 4; frame[1] = 3; frame[2] = 14;
        for (unsigned i = 0; i < 7; ++i) { frame[3 + 2 * i] = static_cast<uint8_t>(w[i] >> 8); frame[4 + 2 * i] = static_cast<uint8_t>(w[i]); }
        const uint16_t crc = TestCrc::modbus(frame, 17);
        frame[17] = static_cast<uint8_t>(crc); frame[18] = static_cast<uint8_t>(crc >> 8);
    }
    InputStartEvent event(InputStartEventKind kind) {
        InputStartEvent e; e.kind = kind; e.operationId = OP; return e;
    }
    // One sample requested at now and answered 10 ms later.
    InputStartEvent reply(uint16_t motion, int32_t position, uint16_t inputs = 0, bool preEdge = false, uint16_t alarm = 0,
                          uint64_t requestUs = 0, uint16_t speed = 0) {
        words(motion, position, inputs, alarm, speed);
        InputStartEvent e = event(InputStartEventKind::SAMPLE);
        e.sequence = preEdge ? 0 : c.nextSequence; e.preEdge = preEdge;
        e.requestUs = requestUs ? requestUs : now; now += 10000;
        e.transport.kind = ReadEventKind::FRAME; e.transport.target = target();
        e.transport.frame = frame; e.transport.length = sizeof(frame);
        e.transport.qualified = true; e.transport.earliestUs = now - 1000; e.transport.latestUs = now;
        return e;
    }
    void sample(uint16_t motion, int32_t position, uint16_t inputs = 0, bool preEdge = false, uint16_t alarm = 0,
                uint64_t requestUs = 0, uint16_t speed = 0) {
        const auto e = reply(motion, position, inputs, preEdge, alarm, requestUs, speed);
        assert(advanceInputStart(c, e, now));
    }
    InputStartWork next() const {
        PreparedInputStart w;
        assert(nextInputStart(c, now, w));
        return w.kind;
    }
    void wait(uint64_t us) { now += us; }
    void lost() {
        InputStartEvent e = event(InputStartEventKind::LOST); e.sequence = c.nextSequence; e.requestUs = now;
        now += 10000; assert(advanceInputStart(c, e, now));
    }
    void isolation(bool held = true) { auto e = event(InputStartEventKind::ISOLATION); e.held = held; assert(advanceInputStart(c, e, now)); }
    void on() { assert(noteInputStartSource(c, now, true)); now += 1000; }
    void off() { assert(noteInputStartSource(c, now, false)); now += 1000; }
    void time() { assert(advanceInputStart(c, event(InputStartEventKind::TIME), now)); }
    // Post-release: stopped samples every 50 ms for 2.25 s.
    void stopped(int32_t position, unsigned count) {
        for (unsigned i = 0; i < count; ++i) { wait(40000); sample(STOPPED_WORD, position); }
    }
    void settle(int32_t position) { stopped(position, 45); time(); }
    InputStartResult result() { InputStartResult r; assert(getInputStart(c, r)); return r; }
};
// The clean relative start used by most cases: baseline 500, staged +1000.
void armToEdge(Run& r, bool preEdge = true, bool held = true) {
    r.sample(STOPPED_WORD, 500); r.wait(40000);
    if (held) r.isolation(true); else r.isolation(false);
    if (preEdge) r.sample(STOPPED_WORD, 500, 0, true);
    r.on();
}
void moveAndRelease(Run& r, int32_t end = 1500) {
    r.wait(40000); r.sample(RUNNING_WORD, 900); r.wait(40000); r.sample(STOPPED_WORD, end);
    r.off();
}

void testPrepareRefusalsPreserveOutput() {
    const auto refuseWith = [](InputStartPrerequisites p, InputStartError error, InputStartOptions o) {
        InputStartContext c; c.operationId = 777;
        const auto status = prepareInputStart(c, p, OP, o, 1000);
        assert(!status && status.detail == static_cast<int32_t>(error));
        assert(c.operationId == 777 && c.state == ActionState::EMPTY);
    };
    const auto refuse = [&](const InputStartPrerequisites& p, InputStartError error) { refuseWith(p, error, options()); };
    auto p = facts(); p.function = 5; refuse(p, InputStartError::INVALID_FUNCTION);
    p = facts(); p.function = 14; refuse(p, InputStartError::INVALID_FUNCTION);
    // Wired bench 14: speed input and JOG (8, 9, 10) arm as velocity runs, without 0x0050 or 0x0051.
    for (uint16_t f : {8, 9, 10}) {
        p = facts(); p.function = f; p.positionModeKnown = p.pvTriggerModeKnown = false; p.expectedKnown = false;
        InputStartContext v; assert(prepareInputStart(v, p, OP, options(), 1000) && v.effect == InputStartEffect::VELOCITY_RUN);
    }
    // The observer interprets supplied evidence. The owner separately refuses absolute PT.
    for (uint16_t f : {7, 12}) {
        assert(Run(facts(f, 0)).c.effect == InputStartEffect::DISPLACEMENT);
        assert(Run(facts(f, 1)).c.effect == InputStartEffect::ENDPOINT);
    }
    p = facts(); p.positionModeKnown = false; refuse(p, InputStartError::POSITION_MODE_UNKNOWN);
    p = facts(); p.positionMode = 2; refuse(p, InputStartError::POSITION_MODE_UNKNOWN);
    p = facts(13); p.pvTriggerModeKnown = false; refuse(p, InputStartError::PV_TRIGGER_MODE_UNKNOWN);
    p = facts(); p.polarity = 1; refuse(p, InputStartError::MAPPING_UNKNOWN);
    p = facts(); p.sourceInhibitedUntilArmed = false; refuse(p, InputStartError::SOURCE_NOT_INHIBITED);
    p = facts(); p.baselineKnown = false; refuse(p, InputStartError::BASELINE_REQUIRED);
    p = facts(); p.baselineWords[0] = 5; refuse(p, InputStartError::ALARM);
    p = facts(); p.baselineWords[1] = 16; refuse(p, InputStartError::RELEASED);
    p = facts(); p.baselineWords[1] = RUNNING_WORD; refuse(p, InputStartError::NOT_STATIONARY);
    for (uint16_t flagged : {34, 35, 66, 67}) {
        p = facts(); p.baselineWords[1] = flagged;
        refuse(p, InputStartError::NOT_STATIONARY);
    }
    p = facts(); p.baselineWords[6] = 3; refuse(p, InputStartError::NOT_STATIONARY);
    p = facts(); p.baselineWords[2] = 8; refuse(p, InputStartError::INPUT_ACTIVE);
    p = facts(); p.maximumAgeUs = 500; refuse(p, InputStartError::STALE_FACTS);
    p = facts(); p.expectedKnown = false; refuse(p, InputStartError::EXPECTED_REQUIRED);
    p = facts(); p.terminal = 4; refuse(p, InputStartError::INVALID_TERMINAL);
    auto o = options(); o.pollIntervalUs = 19999; refuseWith(facts(), InputStartError::INVALID_OPTIONS, o);
    o = options(); o.windowUs = 30000001; refuseWith(facts(), InputStartError::INVALID_OPTIONS, o);
    o = options(); o.postReleaseSamples = 3; refuseWith(facts(), InputStartError::INVALID_OPTIONS, o);
    // An inverted polarity with a stated mapping is admitted; the level follows the mapping.
    p = facts(); p.polarity = 1; p.statusMapping = IoStatusMapping::AFTER_INVERSION;
    InputStartContext c; assert(prepareInputStart(c, p, OP, options(), 1000));
    p.statusMapping = IoStatusMapping::BEFORE_INVERSION; // Bit 0 with inverted polarity reads active.
    assert(!prepareInputStart(c, p, OP, options(), 1000));
    p.baselineWords[2] = 8; assert(prepareInputStart(c, p, OP, options(), 1000));
}
void testSoftLimitAfterArming() {
    for (uint16_t flagged : {34, 35, 66, 67}) {
        auto p = facts();
        p.baselineWords[1] = flagged & 3; // Keep HOMED and the same IN_POSITION bit.
        Run r(p);
        r.sample(flagged, flagged & 32 ? 564 : -564, 0, true);
        const auto result = r.result();
        assert(result.outcome == InputStartOutcome::DRIVE_FAULT && !result.sourceCommanded);
        assert(result.start == InputStartEvidence::NOT_EVALUATED && !result.changeObserved);
        assert(!noteInputStartSource(r.c, r.now, true));
    }
}
void testWorkIsReadOnlyAndRepeats() {
    Run r;
    PreparedInputStart w;
    assert(nextInputStart(r.c, r.now, w) && w.kind == InputStartWork::SAMPLE && w.sequence == 1);
    const uint8_t expected[6] = {4, 3, 0x00, 0x06, 0x00, 0x07};
    assert(w.length == 8 && !std::memcmp(w.bytes, expected, 6));
    PreparedInputStart again;
    assert(nextInputStart(r.c, r.now, again) && again.sequence == 1);
    r.sample(STOPPED_WORD, 500);
    assert(nextInputStart(r.c, r.now, w) && w.kind == InputStartWork::WAIT && w.eligibleUs == r.c.nextSampleUs);
    // A wrong sequence or operation leaves the context unchanged.
    InputStartEvent e; e.kind = InputStartEventKind::LOST; e.operationId = OP; e.sequence = 9; e.requestUs = r.now;
    const auto before = r.c.nextSequence;
    assert(!advanceInputStart(r.c, e, r.now) && r.c.nextSequence == before);
    e.sequence = before; e.operationId = 3;
    assert(!advanceInputStart(r.c, e, r.now) && r.c.lostSamples == 0);
    // One ON per arm; isolation only before it.
    r.isolation(); r.on();
    assert(!noteInputStartSource(r.c, r.now, true) && r.c.sourceOns == 1);
    InputStartEvent iso; iso.kind = InputStartEventKind::ISOLATION; iso.operationId = OP; iso.held = false;
    assert(!advanceInputStart(r.c, iso, r.now) && r.c.isolationHeld);
    InputStartEvent cancel; cancel.kind = InputStartEventKind::CANCEL; cancel.operationId = OP;
    assert(advanceInputStart(r.c, cancel, r.now) && r.c.outcome == InputStartOutcome::CANCELLED);
    assert(nextInputStart(r.c, r.now, w) && w.kind == InputStartWork::DONE);
    InputStartResult empty; empty.samples = 99; InputStartContext none;
    assert(!getInputStart(none, empty) && empty.samples == 99);
}
void testAttributedRelativeStart() {
    Run r; armToEdge(r);
    const uint64_t preEdgeRequest = r.c.preEdge.requestUs;
    moveAndRelease(r);
    r.time();
    assert(r.c.state == ActionState::ACTIVE); // Post-release window and samples not yet complete.
    r.settle(1500);
    const auto x = r.result();
    assert(x.outcome == InputStartOutcome::ATTRIBUTED && !x.missing);
    assert(x.execution == InputStartExecution::OBSERVED && x.completion == InputStartCompletion::FINITE_STOPPED);
    assert(x.further == InputStartFurther::NONE_SEEN && x.runningObserved && x.positionMatches && x.positionChange == 1000);
    assert(x.changeStartUs == preEdgeRequest && x.changeEndUs > r.c.onUs); // Bracket, not a start time.
    assert(x.spacingCount >= 2 && x.spacingMinUs && x.spacingMedianUs >= x.spacingMinUs && x.spacingMaxUs >= x.spacingMedianUs);
}
// Review A2-F8: a context cancelled before its post-release window cannot report
// that no further start was seen.
void testCancelBeforePostReleaseWindowIsNotNoneSeen() {
    Run r; armToEdge(r); moveAndRelease(r);
    assert(r.c.state == ActionState::ACTIVE && r.c.samplesAfterRelease < r.c.options.postReleaseSamples);
    assert(advanceInputStart(r.c, r.event(InputStartEventKind::CANCEL), r.now));
    const auto x = r.result();
    assert(x.outcome == InputStartOutcome::CANCELLED && x.further != InputStartFurther::NONE_SEEN);
}
void testIncompletePostReleaseWindow() {
    for (bool moved : {false, true}) {
        Run r; armToEdge(r);
        if (moved) moveAndRelease(r);
        else { r.stopped(500, 1); r.off(); }
        r.stopped(moved ? 1500 : 500, 4);
        assert(r.c.samplesAfterRelease == 4 && r.c.last.replyEndUs == r.c.offUs + 201000);

        Run cancelled = r;
        assert(advanceInputStart(cancelled.c, cancelled.event(InputStartEventKind::CANCEL), cancelled.now));
        const auto x = cancelled.result();
        assert(x.outcome == InputStartOutcome::CANCELLED && x.further == InputStartFurther::NOT_EVALUATED);
        assert(x.start == (moved ? InputStartEvidence::OBSERVED : InputStartEvidence::UNCONFIRMED));

        Run stalled = r;
        stalled.wait(2000000);
        assert(stalled.now == stalled.c.offUs + 2201000 && stalled.next() == InputStartWork::SAMPLE);
        stalled.time();
        assert(stalled.result().state == ActionState::ACTIVE && stalled.result().start != InputStartEvidence::NONE_SEEN);
        stalled.sample(STOPPED_WORD, moved ? 1500 : 500);
        assert(stalled.next() == InputStartWork::CONCLUDE);
        stalled.time();
        const auto y = stalled.result();
        assert(y.outcome == InputStartOutcome::INDETERMINATE && (y.missing & INPUT_START_MISSING_SPACING));
        assert(y.start != InputStartEvidence::NONE_SEEN && y.further != InputStartFurther::NONE_SEEN);

        r.now = r.c.windowEndUs + 1;
        assert(r.next() == InputStartWork::CONCLUDE);
        r.time();
        const auto z = r.result();
        assert(z.outcome == InputStartOutcome::DEADLINE && z.start != InputStartEvidence::NONE_SEEN);
        assert(z.further == InputStartFurther::NOT_EVALUATED);
    }
}
void testPostReleaseEndCoverage() {
    Run r; armToEdge(r); moveAndRelease(r);
    r.stopped(1500, 39);
    Run spanning = r;
    spanning.stopped(1500, 1); // Request at +1991000, reply at +2001000.
    assert(spanning.next() == InputStartWork::WAIT);
    spanning.time();
    assert(spanning.c.state == ActionState::ACTIVE);
    spanning.stopped(1500, 1);
    assert(spanning.next() == InputStartWork::CONCLUDE);
    spanning.now = spanning.c.windowEndUs + 1; // Service lag after a complete observation.
    spanning.time();
    assert(spanning.result().outcome == InputStartOutcome::ATTRIBUTED && spanning.result().further == InputStartFurther::NONE_SEEN);

    for (uint32_t gap : {100000u, 100001u}) {
        Run end = r; end.now = end.c.last.requestUs + gap;
        end.sample(STOPPED_WORD, 1500);
        assert(end.next() == InputStartWork::CONCLUDE);
        end.time();
        const auto x = end.result();
        assert(x.spacingMaxUs == gap);
        if (gap == 100000) assert(x.outcome == InputStartOutcome::ATTRIBUTED && x.further == InputStartFurther::NONE_SEEN);
        else {
            assert(x.outcome == InputStartOutcome::INDETERMINATE && (x.missing & INPUT_START_MISSING_SPACING));
            assert(x.further == InputStartFurther::NOT_EVALUATED);
        }
    }
    Run slow = r; slow.wait(50000);
    auto wide = slow.reply(STOPPED_WORD, 1500);
    slow.wait(90001); wide.transport.latestUs = slow.now;
    assert(advanceInputStart(slow.c, wide, slow.now));
    slow.time();
    assert(slow.result().outcome == InputStartOutcome::INDETERMINATE && (slow.result().missing & INPUT_START_MISSING_SPACING));
    assert(slow.result().further != InputStartFurther::NONE_SEEN);

    for (bool lost : {false, true}) {
        Run degraded = r;
        if (lost) { degraded.wait(40000); degraded.lost(); }
        else {
            auto e = degraded.event(InputStartEventKind::DEGRADED); e.missing = INPUT_START_MISSING_OVERWRITE;
            assert(advanceInputStart(degraded.c, e, degraded.now));
        }
        degraded.stopped(1500, 2); degraded.time();
        const auto x = degraded.result();
        assert(x.outcome == InputStartOutcome::INDETERMINATE && x.further == InputStartFurther::NOT_EVALUATED);
        assert(x.missing == (lost ? INPUT_START_MISSING_SAMPLE : INPUT_START_MISSING_OVERWRITE));
    }
    // A later stop restarts both the count and duration.
    auto stop = r.event(InputStartEventKind::STOP); stop.stopId = 78;
    assert(advanceInputStart(r.c, stop, r.now) && !r.c.samplesAfterRelease);
    r.stopped(1500, 4); r.time();
    assert(r.c.state == ActionState::ACTIVE && r.c.stoppedAfterStop);
    r.stopped(1500, 37); r.time();
    const auto x = r.result();
    assert(x.outcome == InputStartOutcome::STOPPED && x.start == InputStartEvidence::OBSERVED);
    assert(x.further == InputStartFurther::NONE_SEEN && x.stopId == 78);
}
void testSampleDeadline() {
    Run r; r.wait(9920000); armToEdge(r);
    assert(r.c.onUs < r.c.windowEndUs);
    r.wait(40000);
    assert(r.now > r.c.windowEndUs && r.next() == InputStartWork::CONCLUDE);
    Run scheduled = r; scheduled.time();
    assert(scheduled.result().outcome == InputStartOutcome::DEADLINE);
    Run fault = r; fault.sample(RUNNING_WORD, 900, 0, false, 5);
    assert(fault.result().outcome == InputStartOutcome::DRIVE_FAULT && !fault.result().changeObserved);
    // Bypass nextInputStart deliberately. This is not a request from the owner.
    r.sample(RUNNING_WORD, 900);
    assert(r.result().outcome == InputStartOutcome::DEADLINE && !r.result().changeObserved);
    assert(r.result().execution == InputStartExecution::NOT_OBSERVED && r.next() == InputStartWork::DONE);
    const auto forced = r.reply(STOPPED_WORD, 1500);
    assert(!advanceInputStart(r.c, forced, r.now) && r.result().completion == InputStartCompletion::NOT_OBSERVED);

    // A request due in time can close late. Only the qualified interval counts.
    for (bool late : {false, true}) {
        auto o = options(); o.windowUs = 2212000;
        Run edge(facts(), o); armToEdge(edge); moveAndRelease(edge); edge.stopped(1500, 40);
        edge.wait(40000);
        assert(edge.next() == InputStartWork::SAMPLE);
        auto e = edge.reply(STOPPED_WORD, 1500);
        assert(e.transport.latestUs == edge.c.windowEndUs);
        if (late) ++e.transport.latestUs;
        edge.wait(2000000);
        assert(advanceInputStart(edge.c, e, edge.now));
        if (!late) { assert(edge.next() == InputStartWork::CONCLUDE); edge.time(); }
        const auto x = edge.result();
        assert(x.outcome == (late ? InputStartOutcome::DEADLINE : InputStartOutcome::ATTRIBUTED));
        assert(x.further == (late ? InputStartFurther::NOT_EVALUATED : InputStartFurther::NONE_SEEN));
        assert(x.lastReplyEndUs <= edge.c.windowEndUs && x.start == InputStartEvidence::OBSERVED);
    }
}
void testSampleAtClockLimit() {
    auto o = options();
    o.windowUs = 5000000;
    o.postReleaseUs = 4000000;
    o.postReleaseSamples = 8;
    Run reused(facts(), o);
    auto& c = reused.c;
    assert(advanceInputStart(c, reused.event(InputStartEventKind::CANCEL), reused.now));
    const uint64_t latest = UINT64_MAX - o.windowUs;
    assert(!prepareInputStart(c, c.prerequisites, OP + 1, c.options, latest + 1));
    assert(c.outcome == InputStartOutcome::CANCELLED && c.operationId == OP);
    assert(prepareInputStart(c, c.prerequisites, OP + 1, c.options, latest));
    assert(c.windowEndUs == UINT64_MAX && c.options.windowUs == o.windowUs);
    assert(c.options.postReleaseUs == o.postReleaseUs && c.options.postReleaseSamples == o.postReleaseSamples);

    o = options();
    o.windowUs = 440000;
    for (bool lost : {false, true}) {
        Run r;
        r.now = UINT64_MAX - o.windowUs;
        assert(prepareInputStart(r.c, facts(), OP, o, r.now));
        armToEdge(r);
        moveAndRelease(r);
        r.stopped(1500, 4);
        assert(r.c.samplesAfterRelease == 4 && r.now == r.c.offUs + 201000);
        r.time();
        assert(r.c.state == ActionState::ACTIVE);
        r.now = UINT64_MAX - 30000;
        // The next regular poll falls beyond the armed window.
        assert(r.next() == InputStartWork::SAMPLE);
        if (lost) r.lost();
        else r.sample(STOPPED_WORD, 1500);
        PreparedInputStart w;
        assert(nextInputStart(r.c, r.now, w) && w.kind == InputStartWork::WAIT && w.eligibleUs == UINT64_MAX);
        r.now = UINT64_MAX;
        r.time();
        assert(r.result().outcome == InputStartOutcome::DEADLINE && r.result().further != InputStartFurther::NONE_SEEN);
    }
}
void testFewerThanFourPostReleaseSamplesKeepObserving() {
    auto o = options(); o.postReleaseUs = 100000; // The time passes before four samples do.
    Run r(facts(), o); armToEdge(r); moveAndRelease(r);
    for (unsigned i = 0; i < 3; ++i) { r.wait(40000); r.sample(STOPPED_WORD, 1500); }
    r.time();
    assert(r.c.state == ActionState::ACTIVE && r.c.samplesAfterRelease == 3);
    r.wait(40000); r.sample(STOPPED_WORD, 1500); r.time();
    assert(r.c.outcome == InputStartOutcome::ATTRIBUTED);
}
// Each witness of the attribution rule, removed one at a time.
void testEachMissingWitnessIsIndeterminate() {
    const auto check = [](Run& r, uint16_t bit) {
        r.settle(1500);
        assert(r.c.outcome == InputStartOutcome::INDETERMINATE && (r.c.missing & bit));
    };
    { Run r; armToEdge(r, false); moveAndRelease(r); check(r, INPUT_START_MISSING_PRE_EDGE); }
    { Run r; r.isolation(); r.sample(STOPPED_WORD, 500, 8, true); r.on(); moveAndRelease(r);
      check(r, INPUT_START_MISSING_PRE_EDGE | INPUT_START_MISSING_INPUT_BEFORE_EDGE); }
    { Run r; armToEdge(r, true, false); moveAndRelease(r); check(r, INPUT_START_MISSING_ISOLATION); }
    { Run r; armToEdge(r); r.lost(); moveAndRelease(r); check(r, INPUT_START_MISSING_SAMPLE); }
    { Run r; armToEdge(r); r.wait(150000); moveAndRelease(r); check(r, INPUT_START_MISSING_SPACING); }
    for (uint16_t bit : {uint16_t(INPUT_START_MISSING_OVERWRITE), uint16_t(INPUT_START_MISSING_SERIAL_START),
                         uint16_t(INPUT_START_MISSING_GENERATION)}) {
        Run r; armToEdge(r);
        InputStartEvent e; e.kind = InputStartEventKind::DEGRADED; e.operationId = OP; e.missing = bit;
        assert(advanceInputStart(r.c, e, r.now));
        moveAndRelease(r); check(r, bit);
    }
    { // The first changed sample was requested before the noted edge.
        Run r; r.sample(STOPPED_WORD, 500); r.isolation(); r.sample(STOPPED_WORD, 500, 0, true);
        const uint64_t before = r.now; r.wait(30000); r.on();
        r.sample(RUNNING_WORD, 700, 0, false, 0, before + 1);
        r.wait(40000); r.sample(STOPPED_WORD, 1500); r.off();
        check(r, INPUT_START_MISSING_CHANGE_AFTER_EDGE);
    }
    { Run r; r.sample(STOPPED_WORD, 500); r.isolation(); r.sample(STOPPED_WORD, 500, 0, true);
      r.on(); r.off(); // Two edges cannot be noted again: a second ON is refused.
      assert(!noteInputStartSource(r.c, r.now, true) && r.c.sourceOns == 1); }
    // Every witness present: the same trace attributes (control).
    { Run r; armToEdge(r); moveAndRelease(r); r.settle(1500); assert(r.c.outcome == InputStartOutcome::ATTRIBUTED); }
}
void testMotionBeforeOrOutsideTheWindowIsUnattributed() {
    { Run r; r.sample(STOPPED_WORD, 500); r.sample(RUNNING_WORD, 520);
      assert(r.c.outcome == InputStartOutcome::UNATTRIBUTED_MOTION && r.c.state == ActionState::FAILED); }
    { Run r; r.isolation(); r.sample(STOPPED_WORD, 700, 0, true); assert(r.c.outcome == InputStartOutcome::UNATTRIBUTED_MOTION); }
    { // An edge noted after the window: every later change is unattributed.
        auto o = options(); o.windowUs = 100000; Run r(facts(), o);
        r.isolation(); r.sample(STOPPED_WORD, 500, 0, true); r.wait(200000);
        assert(noteInputStartSource(r.c, r.now, true) && r.c.sourceOutsideWindow);
        r.sample(RUNNING_WORD, 600);
        assert(r.c.outcome == InputStartOutcome::UNATTRIBUTED_MOTION);
    }
}
void testSecondStarts() {
    { Run r; armToEdge(r); r.wait(40000); r.sample(STOPPED_WORD, 1500); // Completed during the hold,
      r.wait(40000); r.sample(RUNNING_WORD, 1600);                       // then a second run while held.
      assert(r.c.outcome == InputStartOutcome::SECOND_START && r.result().further == InputStartFurther::SEEN); }
    { Run r; armToEdge(r); moveAndRelease(r); r.wait(600000); r.sample(STOPPED_WORD, 1500);
      r.wait(600000); r.sample(RUNNING_WORD, 1700); // After the falling edge, inside the post-release window.
      assert(r.c.outcome == InputStartOutcome::SECOND_START); }
    // A position change at standstill after the completion is not a start: it is
    // not excluded (settling or a start between samples), and never SECOND_START.
    { Run r; armToEdge(r); moveAndRelease(r); r.wait(40000); r.sample(STOPPED_WORD, 1500);
      r.wait(40000); r.sample(STOPPED_WORD, 2500); r.settle(2500);
      const auto x = r.result();
      assert(x.outcome == InputStartOutcome::ATTRIBUTED && x.further == InputStartFurther::NOT_EXCLUDED);
      assert(x.positionMatches && x.positionChange == 2000); } // The completion matched; the later change is reported.
}
void testCompletionBetweenSamplesHasNoInventedOnset() {
    Run r; armToEdge(r);
    const uint64_t preEdgeRequest = r.c.preEdge.requestUs;
    r.wait(40000); r.sample(STOPPED_WORD, 500); const uint64_t lastUnchanged = r.now - 10000;
    r.wait(40000); r.sample(STOPPED_WORD, 1499); r.off(); r.settle(1499);
    const auto x = r.result();
    assert(x.outcome == InputStartOutcome::ATTRIBUTED && !x.runningObserved);
    assert(x.changeStartUs == lastUnchanged && x.changeStartUs > preEdgeRequest);
    assert(x.completion == InputStartCompletion::FINITE_STOPPED);
    assert(x.positionChange == 999 && x.expectedChange == 1000 && !x.positionMatches); // Reported, not judged.
}
void testNoStartAndRepeatedEndpoint() {
    { Run r; armToEdge(r); r.wait(40000); r.sample(STOPPED_WORD, 500); r.off(); r.settle(500);
      const auto x = r.result();
      assert(x.outcome == InputStartOutcome::NO_START && x.execution == InputStartExecution::NOT_OBSERVED); }
    { auto p = facts(7, 1); p.expectedEndpoint = 500; // Absolute target already reached.
      Run r(p); armToEdge(r); r.wait(40000); r.sample(STOPPED_WORD, 500); r.off(); r.settle(500);
      assert(r.c.outcome == InputStartOutcome::INDETERMINATE && (r.c.missing & INPUT_START_MISSING_RUNNING));
      assert(r.result().start == InputStartEvidence::UNCONFIRMED && !r.result().runningObserved); }
    { auto p = facts(7, 1); p.expectedEndpoint = 500;
      Run r(p); armToEdge(r); r.wait(40000); r.sample(STOPPED_WORD, 500, 0, false, 0, 0, 1);
      r.stopped(500, 1); r.off(); r.settle(500);
      const auto x = r.result();
      assert(x.outcome == InputStartOutcome::INDETERMINATE && x.missing == INPUT_START_MISSING_RUNNING);
      assert(x.start == InputStartEvidence::UNCONFIRMED);
      assert(x.execution == InputStartExecution::NOT_OBSERVED);
      assert(!x.runningObserved && !x.changeObserved);
      assert(x.completion == InputStartCompletion::NOT_OBSERVED && !x.positionMatches); }
    { // Movement remains evidence, but a repeated target requires RUNNING for attribution.
      auto p = facts(7, 1); p.expectedEndpoint = 500;
      Run r(p); armToEdge(r); r.stopped(501, 1); r.off(); r.settle(501);
      const auto x = r.result();
      assert(x.outcome == InputStartOutcome::INDETERMINATE && x.missing == INPUT_START_MISSING_RUNNING);
      assert(x.start == InputStartEvidence::UNCONFIRMED && x.execution == InputStartExecution::OBSERVED);
      assert(x.positionChange == 1 && x.further == InputStartFurther::NOT_EXCLUDED); }
    { auto p = facts(7, 1); p.expectedEndpoint = 500;
      Run r(p); armToEdge(r); r.wait(40000); r.sample(RUNNING_WORD, 500); r.wait(40000); r.sample(STOPPED_WORD, 500);
      r.off(); r.settle(500);
      const auto x = r.result();
      assert(x.outcome == InputStartOutcome::ATTRIBUTED && x.further == InputStartFurther::NOT_EXCLUDED);
      assert(x.runningObserved && x.start == InputStartEvidence::OBSERVED && x.completion == InputStartCompletion::FINITE_STOPPED); }
    { Run r(facts(7, 1)); armToEdge(r); moveAndRelease(r); r.settle(1500);
      const auto x = r.result();
      assert(x.outcome == InputStartOutcome::ATTRIBUTED && x.expectedChange == 1000 && x.positionMatches);
      assert(x.further == InputStartFurther::NOT_EXCLUDED); }
}
void testStopFaultTransportDeadline() {
    { Run r; armToEdge(r); r.wait(40000); r.sample(RUNNING_WORD, 900);
      InputStartEvent stop; stop.kind = InputStartEventKind::STOP; stop.operationId = OP; stop.stopId = 77;
      assert(advanceInputStart(r.c, stop, r.now)); r.off(); // The stop quiesced the held source.
      r.time(); assert(r.c.state == ActionState::ACTIVE); // Not at the stop acknowledgement.
      r.wait(40000); r.sample(STOPPED_WORD, 1100); r.settle(1100);
      const auto x = r.result();
      assert(x.outcome == InputStartOutcome::STOPPED && x.stopId == 77 && x.stoppedAfterStop && x.execution == InputStartExecution::OBSERVED);
      assert(x.start == InputStartEvidence::OBSERVED && !x.missing); } // A stop after a witnessed start.
    { Run r; armToEdge(r); r.wait(40000); r.sample(RUNNING_WORD, 900, 0, false, 5);
      assert(r.c.outcome == InputStartOutcome::DRIVE_FAULT); }
    { Run r; armToEdge(r);
      InputStartEvent fault; fault.kind = InputStartEventKind::FAULT; fault.operationId = OP;
      assert(advanceInputStart(r.c, fault, r.now) && r.c.outcome == InputStartOutcome::TRANSPORT_ERROR); }
    { auto o = options(); o.windowUs = 100000; Run r(facts(), o);
      r.sample(STOPPED_WORD, 500); r.wait(200000);
      PreparedInputStart w; assert(nextInputStart(r.c, r.now, w) && w.kind == InputStartWork::CONCLUDE);
      r.time(); assert(r.c.outcome == InputStartOutcome::DEADLINE && (r.c.missing & INPUT_START_MISSING_SOURCE_EDGE)); }
}
void testHomeAndVelocityEffects() {
    // Function 11 observes the flag at first standstill. A stale high and
    // a later clear cannot distinguish a renewed reference from a stop.
    for (bool delayedClear : {false,true}) {
        auto p = facts(11); p.baselineWords[1] = HOMED_WORD;
        Run r(p);
        r.sample(HOMED_WORD, 500); r.wait(40000); r.isolation();
        r.sample(HOMED_WORD, 500, 0, true); r.on();
        r.wait(40000); r.sample(HOMED_WORD, 0, 8);
        const auto first = r.c.completedUs;
        r.off();
        for (unsigned i = 0; i < 45; ++i) {
            r.wait(40000); r.sample(delayedClear ? STOPPED_WORD : HOMED_WORD, 0);
        }
        r.time();
        const auto x = r.result();
        assert(first && r.c.completedUs == first && !r.c.runningObserved && r.c.homedObserved);
        assert(x.completion == InputStartCompletion::HOMED && !x.expectedKnown);
        assert(x.outcome == InputStartOutcome::ATTRIBUTED && x.execution == InputStartExecution::OBSERVED);
    }
    { Run r(facts(11)); armToEdge(r); r.wait(40000); r.sample(RUNNING_WORD, 300);
      r.wait(40000); r.sample(HOMED_WORD, 0); r.off(); r.settle(0);
      const auto x = r.result();
      assert(r.c.effect == InputStartEffect::HOME_COMPLETION && x.outcome == InputStartOutcome::ATTRIBUTED);
      assert(x.completion == InputStartCompletion::HOMED && !x.expectedKnown); }
    { // PV level trigger (0x0051 = 0): runs while held, stops after release.
      auto p = facts(13); p.pvTriggerMode = 0; Run r(p); armToEdge(r);
      r.wait(40000); r.sample(RUNNING_WORD, 800); r.wait(40000); r.sample(RUNNING_WORD, 1200); r.off();
      r.wait(40000); r.sample(STOPPED_WORD, 1300); r.settle(1300);
      const auto x = r.result();
      assert(r.c.effect == InputStartEffect::VELOCITY_RUN && x.outcome == InputStartOutcome::ATTRIBUTED);
      assert(x.completion == InputStartCompletion::VELOCITY_STOPPED && !x.expectedKnown && !x.positionMatches); }
    { // PV rising edge (0x0051 = 1): keeps running after release; only a stop concludes.
      auto p = facts(13); p.pvTriggerMode = 1; Run r(p); armToEdge(r);
      r.wait(40000); r.sample(RUNNING_WORD, 800); r.off();
      for (unsigned i = 0; i < 5; ++i) { r.wait(600000); r.sample(RUNNING_WORD, 900 + 100 * static_cast<int32_t>(i)); }
      r.time(); assert(r.c.state == ActionState::ACTIVE && r.result().completion == InputStartCompletion::NOT_OBSERVED);
      InputStartEvent stop; stop.kind = InputStartEventKind::STOP; stop.operationId = OP; stop.stopId = 5;
      assert(advanceInputStart(r.c, stop, r.now)); r.wait(40000); r.sample(STOPPED_WORD, 1500); r.settle(1500);
      assert(r.c.outcome == InputStartOutcome::STOPPED && r.result().completion == InputStartCompletion::VELOCITY_STOPPED); }
}
// Review A2-F8: STOPPED is a valid stop observation; the start evidence beside it
// is judged from the witnesses and never implied by the outcome.
void testStoppedKeepsStartEvidence() {
    const auto stop = [](Run& r, uint32_t id) {
        InputStartEvent e = r.event(InputStartEventKind::STOP); e.stopId = id; assert(advanceInputStart(r.c, e, r.now));
    };
    { // Stop before any start evidence: recorded while armed, before the ON.
        Run r; r.sample(STOPPED_WORD, 500); r.wait(40000); stop(r, 31);
        assert(!noteInputStartSource(r.c, r.now, true) && !r.c.sourceOns); // No ON after the stop.
        r.wait(40000); r.sample(STOPPED_WORD, 500); r.time(); assert(r.c.state == ActionState::ACTIVE);
        r.settle(500);
        const auto x = r.result();
        assert(x.outcome == InputStartOutcome::STOPPED && x.state == ActionState::SUCCEEDED && x.stoppedAfterStop && x.stopId == 31);
        assert(x.start == InputStartEvidence::NOT_EVALUATED && x.execution == InputStartExecution::NOT_OBSERVED);
        assert((x.missing & INPUT_START_MISSING_SOURCE_EDGE) && !x.sourceCommanded);
    }
    { // Stop after the ON, before any change: the window was cut short, so no start is excluded.
        Run r; armToEdge(r); r.wait(40000); r.sample(STOPPED_WORD, 500); stop(r, 32); r.off();
        r.wait(40000); r.sample(STOPPED_WORD, 500); r.settle(500);
        const auto x = r.result();
        assert(x.outcome == InputStartOutcome::STOPPED && !x.missing && x.execution == InputStartExecution::NOT_OBSERVED);
        assert(x.start == InputStartEvidence::UNCONFIRMED && x.start != InputStartEvidence::NONE_SEEN);
    }
    { // A stop while the line is still ON does not establish a falling edge.
        Run r; armToEdge(r); r.wait(40000); r.sample(RUNNING_WORD, 900, 8); stop(r, 81);
        for (unsigned i = 0; i < 41; ++i) {
            r.wait(40000); assert(r.next() == InputStartWork::SAMPLE);
            r.sample(STOPPED_WORD, 1500, 8);
        }
        r.time();
        assert(r.c.state == ActionState::ACTIVE && r.c.sourceActive && r.c.stoppedAfterStop);
        assert(!r.c.samplesAfterRelease && r.result().further == InputStartFurther::NOT_EVALUATED);
        Run held = r; held.now = held.c.windowEndUs; held.time();
        assert(held.result().outcome == InputStartOutcome::DEADLINE && held.result().sourceActive);
        assert(held.result().further == InputStartFurther::NOT_EVALUATED);
        r.off(); r.stopped(1500, 4); r.time(); assert(r.c.state == ActionState::ACTIVE);
        r.stopped(1500, 37); r.time();
        assert(r.result().outcome == InputStartOutcome::STOPPED && r.result().stopId == 81);
        assert(r.result().further == InputStartFurther::NONE_SEEN);
    }
    { // Stop during an incomplete observation: a lost sample before the change.
        Run r; armToEdge(r); r.lost(); r.wait(40000); r.sample(RUNNING_WORD, 800); stop(r, 33); r.off();
        r.wait(40000); r.sample(STOPPED_WORD, 1000); r.settle(1000);
        const auto x = r.result();
        assert(x.outcome == InputStartOutcome::STOPPED && x.execution == InputStartExecution::OBSERVED);
        assert(x.start == InputStartEvidence::UNCONFIRMED && (x.missing & INPUT_START_MISSING_SAMPLE));
    }
    { // The other outcomes carry the same field.
        Run r; armToEdge(r); r.wait(40000); r.sample(STOPPED_WORD, 500); r.off(); r.settle(500);
        assert(r.result().outcome == InputStartOutcome::NO_START && r.result().start == InputStartEvidence::NONE_SEEN);
        Run a; armToEdge(a); moveAndRelease(a); a.settle(1500);
        assert(a.result().outcome == InputStartOutcome::ATTRIBUTED && a.result().start == InputStartEvidence::OBSERVED);
        Run f; armToEdge(f); // Ended before any sample after the ON.
        assert(advanceInputStart(f.c, f.event(InputStartEventKind::FAULT), f.now));
        assert(f.result().outcome == InputStartOutcome::TRANSPORT_ERROR && f.result().start == InputStartEvidence::NOT_EVALUATED);
    }
}
// RUNNING clears while the speed word decays (wired bench 09, A6d). The standstill
// guard only delays the completion to the first speed-0 sample; when the armed
// window closes inside the tail the outcome is DEADLINE with the start evidence
// kept and no completion, never a completion invented from RUNNING alone.
void testRunningClearsBeforeSpeedZero() {
    { Run r; armToEdge(r); r.wait(40000); r.sample(RUNNING_WORD, 900, 0, false, 0, 0, 60);
      r.wait(40000); r.sample(0, 1400, 0, false, 0, 0, 40); r.off();
      r.wait(40000); r.sample(0, 1480, 0, false, 0, 0, 12);
      assert(!r.c.completed);
      r.wait(40000); r.sample(0, 1500); assert(r.c.completed && r.c.completedPosition == 1500);
      r.settle(1500);
      const auto x = r.result();
      assert(x.outcome == InputStartOutcome::ATTRIBUTED && x.positionMatches && x.further == InputStartFurther::NONE_SEEN); }
    { auto o = options(); o.windowUs = 400000; Run r(facts(), o); armToEdge(r);
      r.wait(40000); r.sample(RUNNING_WORD, 900, 0, false, 0, 0, 60); r.off();
      uint16_t speed = 40;
      while (r.now + 50000 <= r.c.windowEndUs) { r.wait(40000); r.sample(0, 1400 + speed, 0, false, 0, 0, speed); if (speed > 1) speed -= 1; }
      assert(r.c.last.words[6] && r.c.nextSampleUs == r.c.windowEndUs && r.next() == InputStartWork::WAIT);
      r.now = r.c.windowEndUs; // The next request would already be late.
      PreparedInputStart w; assert(nextInputStart(r.c, r.now, w) && w.kind == InputStartWork::CONCLUDE);
      r.time();
      const auto x = r.result();
      assert(x.outcome == InputStartOutcome::DEADLINE && x.state == ActionState::FAILED && !x.missing);
      assert(x.start == InputStartEvidence::OBSERVED && x.execution == InputStartExecution::OBSERVED);
      assert(x.completion == InputStartCompletion::NOT_OBSERVED && !x.positionMatches && x.positionKnown); }
}
} // namespace

// Wired bench 09 (A6d, drive 4, stop normal ~1 s into an input-started +3000
// move, back-to-back reads): the drive cleared RUNNING while its speed word was
// still 23 and the position still moved (50734 running, 50763 not running at
// speed 23, 50764 at speed 0, then fixed). Completion marked at the first sample
// without RUNNING turned that last increment into SECOND_START (B2: 10 of 30
// member results). Standstill is RUNNING clear and speed word 0.
void testStopTailIsNotASecondStart() {
    const uint16_t SPEED_58 = 58, SPEED_23 = 23;
    auto recorded = facts(); recorded.baselineWords[4] = 0; recorded.baselineWords[5] = 49406; recorded.expectedDisplacement = 3000;
    { Run r(recorded); r.sample(STOPPED_WORD, 49406); r.wait(40000); r.isolation(true); r.sample(STOPPED_WORD, 49406, 0, true); r.on();
      r.wait(40000); r.sample(RUNNING_WORD, 50734, 0, false, 0, 0, SPEED_58); r.off();
      InputStartEvent stop; stop.kind = InputStartEventKind::STOP; stop.operationId = OP; stop.stopId = 91;
      assert(advanceInputStart(r.c, stop, r.now));
      r.wait(40000); r.sample(0, 50763, 0, false, 0, 0, SPEED_23);
      r.wait(40000); r.sample(0, 50764);
      r.settle(50764);
      const auto x = r.result();
      assert(x.outcome == InputStartOutcome::STOPPED && x.further != InputStartFurther::SEEN && x.stoppedAfterStop);
      assert(x.completion == InputStartCompletion::FINITE_STOPPED && x.positionChange == 50764 - 49406); }
    // The same tail ended by a stop input (no serial stop): stopped short, attributed, never a second start.
    { Run r(recorded); r.sample(STOPPED_WORD, 49406); r.wait(40000); r.isolation(true); r.sample(STOPPED_WORD, 49406, 0, true); r.on();
      r.wait(40000); r.sample(RUNNING_WORD, 50734, 0, false, 0, 0, SPEED_58); r.off();
      r.wait(40000); r.sample(0, 50763, 0, false, 0, 0, SPEED_23);
      r.wait(40000); r.sample(0, 50764); r.settle(50764);
      const auto x = r.result();
      assert(x.outcome == InputStartOutcome::ATTRIBUTED && x.further == InputStartFurther::NONE_SEEN && !x.positionMatches); }
    // Not running with a nonzero speed is not a conclusion either.
    { Run r; armToEdge(r); r.wait(40000); r.sample(RUNNING_WORD, 900); r.off();
      for (unsigned i = 0; i < 50; ++i) { r.wait(40000); r.sample(0, 1500, 0, false, 0, 0, 1); }
      r.time(); assert(r.c.state == ActionState::ACTIVE); }
    // B2 on the speed rule alone (drives 1 and 2): one increment after the reported
    // standstill. It is settling, reported as not excluded, never a second start.
    { Run r; armToEdge(r); r.wait(40000); r.sample(RUNNING_WORD, 900); r.wait(40000); r.sample(0, 1500);
      r.wait(40000); r.sample(0, 1501); r.off(); r.settle(1501);
      const auto x = r.result();
      assert(x.outcome == InputStartOutcome::ATTRIBUTED && x.further == InputStartFurther::NOT_EXCLUDED);
      assert(x.positionChange == 1001 && x.completion == InputStartCompletion::FINITE_STOPPED); }
    // RUNNING again after the standstill is a further start.
    { Run r; armToEdge(r); r.wait(40000); r.sample(RUNNING_WORD, 900); r.wait(40000); r.sample(0, 1500);
      r.wait(40000); r.sample(RUNNING_WORD, 1501);
      assert(r.c.outcome == InputStartOutcome::SECOND_START && r.result().further == InputStartFurther::SEEN); }
}
// Wired bench 21: a masked stop input (a dead-man lapse) read active in a sample
// after the ON is recorded; the drive stops itself short of the expected change.
void testStopInputObserved() {
    const auto refuse = [](const InputStartPrerequisites& p, InputStartError error) {
        InputStartContext c; c.operationId = 777;
        const auto status = prepareInputStart(c, p, OP, options(), 1000);
        assert(!status && status.detail == static_cast<int32_t>(error) && c.operationId == 777);
    };
    auto p = facts(); p.stopInputMask = 8; refuse(p, InputStartError::INVALID_OPTIONS); // X3 is the trigger.
    p = facts(); p.stopInputMask = 16; refuse(p, InputStartError::INVALID_OPTIONS);
    p = facts(); p.stopInputMask = 2; p.stopInputActiveLow = 4; refuse(p, InputStartError::INVALID_OPTIONS);
    p = facts(); p.stopInputMask = 2; p.baselineWords[2] = 2; refuse(p, InputStartError::INPUT_ACTIVE);
    p = facts(); p.stopInputMask = 2; p.stopInputActiveLow = 2; refuse(p, InputStartError::INPUT_ACTIVE);
    // Active low on X1, held inactive (bit 1 reads 1) until the lapse clears it.
    p.baselineWords[2] = 2;
    Run r(p);
    r.sample(STOPPED_WORD, 500, 2); r.wait(40000); r.isolation(true); r.sample(STOPPED_WORD, 500, 2, true);
    r.on();
    r.wait(40000); r.sample(RUNNING_WORD, 700, 2);
    assert(!r.c.stopInputObserved);
    r.wait(40000); const uint64_t lapse = r.now; r.sample(RUNNING_WORD, 800, 0);
    r.wait(40000); r.sample(STOPPED_WORD, 820, 0);
    r.off(); r.settle(820);
    const auto x = r.result();
    assert(x.stopInputObserved && x.stopInputUs == lapse);
    assert(x.outcome == InputStartOutcome::ATTRIBUTED && x.completion == InputStartCompletion::FINITE_STOPPED);
    assert(!x.positionMatches && x.positionChange == 320 && x.further == InputStartFurther::NONE_SEEN);
    // Without the mask the same samples record nothing.
    Run plain; armToEdge(plain); moveAndRelease(plain); plain.settle(1500);
    assert(!plain.result().stopInputObserved);
}
// Wired bench 13 F7: completion, ARRIVED and settling are reported apart. The
// completion is the first standstill sample after the change, ARRIVED the first
// standstill sample with IN_POSITION, settling a position change after the
// completion. Evidence only: none of them changes the outcome rules.
void testCompletionArrivedAndSettling() {
    { Run r; armToEdge(r); moveAndRelease(r); r.settle(1500); // The completion sample carries IN_POSITION.
      const auto x = r.result();
      assert(x.completedUs && x.completedChange == 1000 && x.arrived && x.arrivedUs && !x.settled && !x.settledUs); }
    { Run r; armToEdge(r); r.wait(40000); r.sample(RUNNING_WORD, 900);
      r.wait(40000); const uint64_t done = r.now; r.sample(0, 1500); // Standstill without IN_POSITION.
      assert(r.c.completed && !r.c.arrived);
      r.wait(40000); const uint64_t drift = r.now; r.sample(0, 1502);
      r.wait(40000); const uint64_t arrived = r.now; r.sample(STOPPED_WORD, 1502);
      r.off(); r.settle(1502);
      const auto x = r.result();
      assert(x.outcome == InputStartOutcome::ATTRIBUTED && x.further == InputStartFurther::NOT_EXCLUDED);
      assert(x.completedUs == done + 10000 && x.completedChange == 1000 && x.positionMatches && x.positionChange == 1002);
      assert(x.settled && x.settledUs == drift && x.arrived && x.arrivedUs == arrived); }
    { Run r; armToEdge(r); r.wait(40000); r.sample(STOPPED_WORD, 500); r.off(); r.settle(500); // No start.
      const auto x = r.result();
      assert(x.outcome == InputStartOutcome::NO_START && !x.completedUs && !x.completedChange && !x.arrived && !x.settled); }
}
int main() {
    testIncompletePostReleaseWindow();
    testPostReleaseEndCoverage();
    testSampleDeadline();
    testSampleAtClockLimit();
    testCompletionArrivedAndSettling();
    testStopInputObserved();
    testStopTailIsNotASecondStart();
    testPrepareRefusalsPreserveOutput();
    testSoftLimitAfterArming();
    testWorkIsReadOnlyAndRepeats();
    testAttributedRelativeStart();
    testCancelBeforePostReleaseWindowIsNotNoneSeen();
    testFewerThanFourPostReleaseSamplesKeepObserving();
    testEachMissingWitnessIsIndeterminate();
    testMotionBeforeOrOutsideTheWindowIsUnattributed();
    testSecondStarts();
    testCompletionBetweenSamplesHasNoInventedOnset();
    testNoStartAndRepeatedEndpoint();
    testStopFaultTransportDeadline();
    testHomeAndVelocityEffects();
    testStoppedKeepsStartEvidence();
    testRunningClearsBeforeSpeedZero();
    std::puts("input_start: PASS");
    return 0;
}
