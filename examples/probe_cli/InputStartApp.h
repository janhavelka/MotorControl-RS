// SPDX-License-Identifier: MIT
// Included inside the standalone application's private namespace.
// Input-start route (wired bench 08, docs/ess_input_start.md): arm a host
// observation session, pulse one owned bench output once, observe and attribute
// with the core InputStart contexts, disarm. Function 7 is delivered, PT
// records (function 12, wired bench 13: `arm segment`), speed input and JOG
// (8-10) and PV records (13, wired bench 14: `arm velocity`, `arm pv`, PV also
// for the declared group). Home (11) staging refuses before any traffic.
//
// - PT arm (`arm segment xN relative RECORD`): no write; `absolute` refuses
//   (wired bench 13 P2: records ran relative with 0x0050 = 1). Per drive the
//   trigger terminal holds 12 and the other three hold PIN0..PIN2 (14-16); the
//   fresh input status shows the PIN levels of RECORD (held by their own bench
//   outputs, set before the arm); a fresh read of that record (speed, ramps,
//   target pair decoded at word order 0 as two's complement, wired bench 21), its
//   speed inside the position rate ceiling, the endpoint inside the native and
//   bound soft limits, and the same stop/limit/soft-limit rules as a move. The
//   contexts arm at once (DISPLACEMENT, 0x0050 = 0 read fresh). At the trigger
//   the member row also needs the PIN levels and the record read unchanged, and
//   an output already on is admitted only off the trigger line and on a
//   terminal with no start function (7-13) on any participant.
//
// - Arm: per drive, cached fresh facts are checked before any frame; then each
//   drive's five 0x0021 words are staged and read back with no start (the
//   selected axis through startSelectedStage, members as the group STAGED phase
//   without its start). Any staging failure ends the arm; nothing is resent.
// - Trigger: the line-isolation reads (0x0040/5, 0x0006/7) of every drive the
//   board table declares connected on the terminal are the last bus traffic
//   before the ON (D14); non-members follow the shared truth table rows L1-L7
//   (test/line_isolation_cases.json), members their armed facts. One ON.
// - Observe: one 0x0006/7 sample per member at poll-ms, round-robin, through the
//   ordinary owner. The core contexts judge attribution; this file only feeds
//   them. No retrigger, no write, no replay.
// - Disarm closes observation and turns the owned output off; it neither stops
//   a drive nor changes an assignment.

constexpr uint16_t INPUT_IO_FIRST = 0x0040, INPUT_IO_WORDS = 5; // Input polarity and X0..X3 functions.

bool inputStartActive(const App& a) {
    const auto phase = a.inputStart.view.phase;
    return phase != Probe::InputStartPhase::NONE && phase != Probe::InputStartPhase::DONE;
}
uint8_t outputsForTerminal(const App& a, uint8_t terminal) {
    uint8_t mask = 0;
    if (a.benchOutputMap != FixtureState::APPLIED) return 0;
    for (uint8_t i = 0; i < BenchIo::OUTPUTS && i < FIXTURE_BENCH_OUTPUTS; ++i)
        if (a.benchOutputTerminals[i] == terminal) mask |= static_cast<uint8_t>(1u << i);
    return mask;
}
bool inputStartOwnsOutput(const App& a, uint8_t output) {
    return inputStartActive(a) && output < BenchIo::OUTPUTS && (a.inputStart.ownedMask >> output) & 1u;
}
bool mosfetOutput(uint8_t output) { return output == 2 || output == 3; }
Probe::Action refuseInputStart(App& a, Probe::Action result, const char* reason, uint8_t address = 0) {
    a.inputStartRefusal = Probe::InputStartReply();
    a.inputStartRefusal.reason = reason; a.inputStartRefusal.address = address;
    return result;
}
// Operations still pending that are not this session's own samples or reads
// (D14, line-level row L4). Returns the first one's address through address.
bool foreignPending(const App& a, uint8_t& address) {
    for (const auto& record : a.records)
        if (record.operationId && resultPending(a, record)) { address = record.address; return true; }
    address = 0;
    return groupPending(a) || a.stage.view.pending || a.profileCandidate.view.pending || a.parameterWrite.view.pending ||
        a.motionProfile.view.pending || a.simple.view.pending || a.persistenceCapture || a.persistenceRequest.owner ||
        a.persistenceReadRequest.owner || a.commissioningRequest.owner || a.owner.commissioningOwned() ||
        a.discovery.owned || a.monitorState.settings.enabled;
}
uint32_t debugOverwrites(const App& a) {
    return a.debug.state.mode == Probe::DebugMode::OFF ? 0 : a.debug.state.overwritten + a.debug.state.captureDropped;
}
// A SHOW that does not return OK is no evidence: its view is marked not ready,
// and every caller treats a view that is not ready as unknown (audit A2-F6).
const BenchIo::View& benchView(App& a) {
    const BenchIo::Request show;
    a.benchScratch = BenchIo::View();
    if (a.options.benchIo && a.options.benchIo->apply(show, a.benchScratch) != BenchIo::Result::OK)
        a.benchScratch.ready = false;
    return a.benchScratch;
}
bool anyOutputActive(const BenchIo::View& view) {
    for (const auto& output : view.outputs) if (output.active) return true;
    return false;
}

// ---------------------------------------------------------------- arm checks
struct ArmDrive {
    const MotorControlRS::AxisConfig* axis = nullptr;
    const ESS::ConfigObservation* configuration = nullptr;
    const Probe::StateCache* state = nullptr;
    const IoQualification* io = nullptr;
    const MotorControlRS::InputWiring* wiring = nullptr;
    const App::GroupMember* member = nullptr;
};
bool armDrive(const App& a, bool group, uint8_t address, ArmDrive& d) {
    if (group) {
        d.member = groupMember(a, address);
        if (!d.member) return false;
        d.axis = &d.member->axis; d.configuration = &d.member->configuration; d.state = &d.member->state;
        d.io = d.member->ioQualifications; d.wiring = d.member->inputWiring;
        return true;
    }
    if (address != a.axis.target.address) return false;
    d.axis = &a.axis; d.configuration = &a.configuration; d.state = &a.stateCache;
    d.io = a.ioQualifications; d.wiring = a.inputWiring;
    return true;
}
bool positionMode(const App& a, const ArmDrive& d, uint16_t& mode, uint16_t& pv) {
    if (d.member) {
        if (!d.member->modeKnown || d.member->modeGeneration != d.member->axis.generation || !d.member->axis.generation) return false;
        mode = d.member->positionMode; pv = d.member->pvTriggerMode; return true;
    }
    const auto& s = a.driverSettings;
    if (!s.operationId || s.group != ESS::DriverGroup::DRIVE || !Probe::sameTarget(s.target, a.axis.target) ||
        s.configurationGeneration != a.axis.generation || !a.axis.generation) return false;
    mode = s.raw[6]; pv = s.raw[5]; return true;
}
// Fresh state blocks, no alarm, enabled and stopped: the drive rule of every
// arm kind. Null when clear.
const char* stationaryProblem(const App& a, const ArmDrive& d, uint64_t now) {
    const auto age = a.observationAgeUs();
    const auto& motion = d.state->blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
    const auto& io = d.state->blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
    const auto& feedback = d.state->blocks[static_cast<uint8_t>(ESS::StateBlock::FEEDBACK)];
    if (!Probe::fresh(motion, d.axis->target, now, age) || !Probe::fresh(io, d.axis->target, now, age) ||
        !Probe::fresh(feedback, d.axis->target, now, age) || io.value.unknownInputBits || !feedback.value.pairKnown) return "state_stale";
    if (motion.value.rawAlarm || motion.value.alarmFlag) return "alarm";
    if (motion.value.released) return "released";
    if (motion.value.running || feedback.value.rawSpeed) return "moving";
    return nullptr;
}
// The stop and limit input rules of a move, with the refusal noted. Null when clear.
// stopsOut, when given, receives the stop check (its mask and active-low terminals).
const char* stopLimitProblem(App& a, const MotionFacts& facts, uint64_t now, StopInputCheck* stopsOut = nullptr) {
    const auto stops = stopInputs(facts, now);
    if (stopsOut) *stopsOut = stops;
    if (stops.result != StopInputs::CLEAR) {
        noteStopInputRefusal(a, stops); return a.settingsRefusal.reason ? a.settingsRefusal.reason : "stop_input";
    }
    const auto limits = limitInputs(facts, now);
    if (limits.result != LimitInputs::CLEAR) {
        noteLimitInputRefusal(a, limits); return a.settingsRefusal.reason ? a.settingsRefusal.reason : "limit_input";
    }
    return nullptr;
}
// Every fact the arm needs for one drive, from cached reads only: no traffic.
Probe::Action checkArmDrive(App& a, const Probe::InputStartRequest& r, const Probe::InputStartMember& want,
                            uint64_t now, ArmDrive& d, ESS::MovePrerequisites& prerequisites, const char*& reason) {
    using namespace MotorControlRS;
    const uint8_t t = r.terminal, address = want.address;
    if (!armDrive(a, r.group, address, d)) { reason = r.group ? "not_a_member" : "not_selected"; return Probe::Action::INVALID; }
    if (!knownTarget(a, address)) { reason = "target_unknown"; return Probe::Action::UNAVAILABLE; }
    if (d.member && !memberCurrent(a, *d.member)) { reason = "member_not_current"; return Probe::Action::UNAVAILABLE; }
    const auto& c = *d.configuration;
    if (!c.operationId || !Probe::sameTarget(c.target, d.axis->target) || !c.wordOrderKnown) {
        reason = "configuration_stale"; return Probe::Action::UNAVAILABLE;
    }
    if (!c.inputFunctionKnown[t] || c.raw.inputFunctions[t] != 7) { reason = "function_not_7"; return Probe::Action::UNAVAILABLE; }
    if (d.wiring[t] != InputWiring::CONNECTED) { reason = "terminal_not_connected"; return Probe::Action::UNAVAILABLE; }
    uint16_t mode = 0, pv = 0;
    if (!positionMode(a, d, mode, pv) || mode > 1) { reason = "position_mode_unknown"; return Probe::Action::UNAVAILABLE; }
    if (mode != (r.mode == Probe::InputStartMode::ABSOLUTE ? 1u : 0u)) { reason = "position_mode_mismatch"; return Probe::Action::UNAVAILABLE; }
    if (const char* problem = stationaryProblem(a, d, now)) { reason = problem; return Probe::Action::UNAVAILABLE; }
    const auto& io = d.state->blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
    const uint16_t polarity = (c.raw.inputPolarity >> t) & 1u;
    const auto& q = d.io[t];
    const bool qualified = q.target.id && q.purpose == IoPurpose::FINITE_MOVE && q.terminal == t &&
        Probe::sameTarget(q.target, d.axis->target) && q.configurationGeneration == d.axis->generation &&
        q.function == 7 && q.polarity == polarity && ioFactsValid(q, now);
    if (!qualified || !q.input.externalTriggersInhibited) { reason = "triggers_inhibited_required"; return Probe::Action::QUALIFICATION_REQUIRED; }
    bool active = false;
    if ((polarity && q.input.statusMapping == ESS::IoStatusMapping::UNKNOWN) ||
        !effectiveInput(io.value.rawInputs, t, polarity, polarity, q.input.statusMapping, active)) {
        reason = "mapping_unknown"; return Probe::Action::QUALIFICATION_REQUIRED;
    }
    if (active) { reason = "input_active"; return Probe::Action::UNAVAILABLE; }
    if (axisReserved(a, address)) { reason = "reserved"; return Probe::Action::AXIS_CONFLICT; }
    if (enableSettling(a, address, now)) { reason = "enable_settling"; return Probe::Action::BUSY; }
    if (want.move.position.configurationGeneration != d.axis->generation) { reason = "generation_mismatch"; return Probe::Action::INVALID; }
    AxisReference reference;
    if (!want.move.position.relative) reference = d.member ? memberReference(a, *d.member, now) : axisReference(a);
    if (d.member && d.member->coordinate.reference.nativeKnown && !memberReference(a, *d.member, now).nativeKnown) {
        reason = "member_reference_stale"; return Probe::Action::UNAVAILABLE;
    }
    MotionFacts facts = d.member ? memberFacts(a, *d.member, want.move.position.relative ? nullptr : &reference) :
        selectedFacts(a, want.move.position.relative ? nullptr : &reference);
    facts.softLimitBound = false; // Wired bench 11: an arm needs the soft limits known disabled.
    if (const char* problem = stopLimitProblem(a, facts, now)) { reason = problem; return Probe::Action::UNAVAILABLE; }
    if (d.member ? facts.configuration.raw.softLimitEnable != 0 : softLimitState(a, now) != SoftLimitState::KNOWN_DISABLED) {
        noteSoftLimitRefusal(a, "soft_limit_state_unknown"); reason = "soft_limit_state_unknown";
        return Probe::Action::UNAVAILABLE;
    }
    if (const char* problem = moveReadinessReason(facts, want.move, now, &prerequisites)) {
        reason = problem; return Probe::Action::UNAVAILABLE;
    }
    if (!d.member) capMoveIoAge(facts, prerequisites);
    return Probe::Action::OK;
}
// Baseline words in 0x0006/7 order from the three cached state blocks.
void baselineFromCache(const Probe::StateCache& state, ESS::InputStartPrerequisites& p) {
    const auto& motion = state.blocks[static_cast<uint8_t>(ESS::StateBlock::MOTION)];
    const auto& io = state.blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
    const auto& feedback = state.blocks[static_cast<uint8_t>(ESS::StateBlock::FEEDBACK)];
    const uint16_t words[7] = {motion.value.rawAlarm, motion.value.rawMotion, io.value.rawInputs, io.value.rawOutputs,
        feedback.value.rawPositionWords[0], feedback.value.rawPositionWords[1], feedback.value.rawSpeed};
    std::memcpy(p.baselineWords, words, sizeof(words));
    p.baselineKnown = true;
    p.baselineUs = std::min(motion.observedEarliestUs, std::min(io.observedEarliestUs, feedback.observedEarliestUs));
}
// ------------------------------------------------------- PT arm (wired bench 13)
// Shared pre-checks of every arm kind: request shape, group, session, bus,
// bench and the owned trigger output. No traffic; owned names the outputs and
// bench receives the ready SHOW that found them off. The arm commits from that
// snapshot (its ON counters and aux1 base): the arm takes no second SHOW, so a
// SHOW failing after the preflight cannot publish an unchecked view.
Probe::Action armPreflight(App& a, const Probe::InputStartRequest& r, uint8_t& owned, BenchIo::View& bench) {
    // A group pulse also reaches non-members on the shared wiring.
    if (pairHeld(a)) return refuseInputStart(a, Probe::Action::BUSY, "bus_busy");
    if (r.group) {
        if (!a.group.declared || r.count != a.group.count) return refuseInputStart(a, Probe::Action::UNAVAILABLE, "group_not_declared");
    } else if (r.count != 1 || r.members[0].address != a.axis.target.address)
        return refuseInputStart(a, Probe::Action::INVALID, "not_selected", r.members[0].address);
    if (inputStartActive(a) || a.inputStart.stageBegun || a.inputStart.members[0].sample.owner || a.inputStart.triggerRequest.owner)
        return refuseInputStart(a, Probe::Action::BUSY, "session_active");
    if (!platformReady) return refuseInputStart(a, Probe::Action::UNAVAILABLE, "platform");
    if (a.serial.blocked || a.serial.configuring || a.owner.configurationOwned() || a.owner.needsRecovery() || uart.needsRecovery())
        return refuseInputStart(a, Probe::Action::RECOVERY_REQUIRED, "recovery_required");
    if (a.owner.commissioningOwned() || a.discovery.owned || groupSequencing(a) || a.owner.active() || a.owner.pending())
        return refuseInputStart(a, Probe::Action::BUSY, "bus_busy");
    if (!a.nextOperationId || a.nextOperationId > UINT32_MAX - 2) return refuseInputStart(a, Probe::Action::IDS_EXHAUSTED, "ids_exhausted");
    if (!a.options.benchIo) return refuseInputStart(a, Probe::Action::UNAVAILABLE, "bench_unavailable");
    if (a.fixtureState != FixtureState::APPLIED) return refuseInputStart(a, Probe::Action::UNAVAILABLE, "fixture_table_unavailable");
    owned = outputsForTerminal(a, r.terminal);
    if (!owned) return refuseInputStart(a, Probe::Action::UNAVAILABLE, "no_output_for_terminal");
    // The trigger admits only a MOSFET: a terminal reached only through a relay
    // could be staged but never triggered (audit A2-F5).
    bool mosfet = false;
    for (uint8_t o = 0; o < BenchIo::OUTPUTS; ++o) mosfet = mosfet || (((owned >> o) & 1u) && mosfetOutput(o));
    if (!mosfet) return refuseInputStart(a, Probe::Action::UNAVAILABLE, "no_mosfet_for_terminal");
    const auto& view = benchView(a);
    if (!view.ready) return refuseInputStart(a, Probe::Action::UNAVAILABLE, "bench_unavailable");
    for (uint8_t i = 0; i < BenchIo::OUTPUTS; ++i)
        if (((owned >> i) & 1u) && view.outputs[i].active) return refuseInputStart(a, Probe::Action::BUSY, "output_active");
    bench = view;
    return Probe::Action::OK;
}
// The three-selector layout of one drive: the other terminals hold PIN0..PIN2
// (14, 15, 16) once each, so PIN3 (17) is absent. terminals[b] is PIN b's terminal.
bool threeSelectorLayout(const ESS::ConfigObservation& c, uint8_t trigger, uint8_t* terminals) {
    uint8_t found[Probe::INPUT_START_PT_SELECTORS] = {}, seen = 0;
    for (uint8_t t = 0; t < 4; ++t) {
        if (t == trigger) continue;
        if (!c.inputFunctionKnown[t]) return false;
        const uint16_t f = c.raw.inputFunctions[t];
        if (f < 14 || f > 16 || ((seen >> (f - 14)) & 1u)) return false;
        seen = static_cast<uint8_t>(seen | (1u << (f - 14))); found[f - 14] = t;
    }
    if (seen != 7) return false;
    std::memcpy(terminals, found, sizeof(found));
    return true;
}
// The selector layouts of a PT or PV arm. PIN3 is prompt 13's three-selector
// layout; the two-selector layouts name X0 as the trigger, X1 = 14 (PIN0),
// X2 = 15 (PIN1) and the use of X3: 5 with polarity 1 for the dead-man layouts
// (wired bench 14 and 21), 12 with polarity 0 for pv-pt-mix. terminals[b] is
// PIN b's terminal. The trigger function is checked by the caller.
bool armLayout(const ESS::ConfigObservation& c, uint8_t trigger, Probe::InputStartLayout layout, uint8_t* terminals,
               uint8_t& count) {
    using L = Probe::InputStartLayout;
    if (layout == L::PIN3) { count = Probe::INPUT_START_PT_SELECTORS; return threeSelectorLayout(c, trigger, terminals); }
    if (layout != L::PV2_DEADMAN && layout != L::PT2_DEADMAN && layout != L::PV_PT_MIX) return false;
    for (uint8_t t = 0; t < 4; ++t) if (!c.inputFunctionKnown[t]) return false;
    const auto& f = c.raw.inputFunctions;
    const bool deadman = layout != L::PV_PT_MIX;
    const uint16_t x3 = deadman ? 5 : 12, x3Polarity = deadman ? 1 : 0;
    if (trigger != 0 || f[1] != 14 || f[2] != 15 || f[3] != x3 || ((c.raw.inputPolarity >> 3) & 1u) != x3Polarity) return false;
    terminals[0] = 1; terminals[1] = 2; count = 2;
    return true;
}
// The selected axis's cached segment read of `group` record `record`, current
// and fresh: the first `count` raw words and the read's operation.
bool segmentCacheRead(const App& a, ESS::DriverGroup group, uint8_t record, uint64_t now, uint16_t* words,
                      std::size_t count, uint32_t& operationId) {
    const auto& c = a.segmentSettings;
    if (!c.operationId || c.group != group || c.segmentIndex != record || !a.axis.generation ||
        !Probe::sameTarget(c.target, a.axis.target) || c.configurationGeneration != a.axis.generation) return false;
    const uint64_t age = a.observationAgeUs();
    for (const auto& e : c.provenance)
        if (e.count && (!e.qualified || !e.status || !MotorControlRS::evidenceAgeValid(e.attemptedUs, now, age))) return false;
    std::memcpy(words, c.raw, count * sizeof(uint16_t)); operationId = c.operationId;
    return true;
}
// The checked read of `group` (PT or PV) record `record` for one drive, current
// and fresh: the selected axis's segment cache or the member's own record read.
// The first `count` raw words (5 for PT, 3 for PV).
bool recordRead(const App& a, const ArmDrive& d, ESS::DriverGroup group, uint8_t record, uint64_t now, uint16_t* words,
                std::size_t count, uint32_t& operationId) {
    if (d.member) {
        const auto* slot = d.member->record(group);
        if (!slot || !slot->known || slot->index != record || !d.member->axis.generation ||
            slot->generation != d.member->axis.generation || !slot->operationId ||
            !MotorControlRS::evidenceAgeValid(slot->observedUs, now, a.observationAgeUs())) return false;
        std::memcpy(words, slot->words, count * sizeof(uint16_t)); operationId = slot->operationId;
        return true;
    }
    return segmentCacheRead(a, group, record, now, words, count, operationId);
}
// Whether the `group` record read the arm relied on is still the latest of that drive.
bool recordWitness(const App& a, const Probe::InputStartMemberView& mv, bool member, ESS::DriverGroup group) {
    if (member) {
        const auto* m = groupMember(a, mv.address);
        const auto* slot = m ? m->record(group) : nullptr;
        return slot && slot->known && slot->operationId == mv.recordOperationId && slot->index == mv.record;
    }
    return a.segmentSettings.operationId && a.segmentSettings.operationId == mv.recordOperationId &&
        a.segmentSettings.group == group && a.segmentSettings.segmentIndex == mv.record;
}
struct SegmentArmFacts {
    uint16_t words[5] = {};
    uint32_t operationId = 0;
    int32_t target = 0, baseline = 0;
    int64_t endpoint = 0;
    uint8_t selectors[Probe::INPUT_START_PT_SELECTORS] = {};
    uint8_t selectorCount = 0, stopMask = 0, stopActiveLow = 0;
    uint16_t mode = 0, pv = 0, polarity = 0;
};
bool qualifiedTerminal(const ArmDrive& d, uint8_t t, uint64_t now) {
    const auto& c = *d.configuration;
    const auto& q = d.io[t];
    return q.target.id && q.purpose == IoPurpose::FINITE_MOVE && q.terminal == t && Probe::sameTarget(q.target, d.axis->target) &&
        q.configurationGeneration == d.axis->generation && q.function == c.raw.inputFunctions[t] &&
        q.polarity == ((c.raw.inputPolarity >> t) & 1u) && ioFactsValid(q, now) && q.input.externalTriggersInhibited;
}
// Every fact a PT arm needs for one drive, from cached reads only: no traffic.
Probe::Action checkSegmentArmDrive(App& a, const Probe::InputStartRequest& r, uint8_t address, uint64_t now, ArmDrive& d,
                                   SegmentArmFacts& f, const char*& reason) {
    using namespace MotorControlRS;
    const uint8_t t = r.terminal;
    if (!armDrive(a, r.group, address, d)) { reason = r.group ? "not_a_member" : "not_selected"; return Probe::Action::INVALID; }
    if (!knownTarget(a, address)) { reason = "target_unknown"; return Probe::Action::UNAVAILABLE; }
    if (d.member && !memberCurrent(a, *d.member)) { reason = "member_not_current"; return Probe::Action::UNAVAILABLE; }
    const auto& c = *d.configuration;
    if (!c.operationId || !Probe::sameTarget(c.target, d.axis->target) || !c.wordOrderKnown) {
        reason = "configuration_stale"; return Probe::Action::UNAVAILABLE;
    }
    // Wired bench 13 W0: stored PT targets are measured at word order 0 only.
    if (c.wordOrder != ESS::WordOrder::HIGH_WORD_FIRST) { reason = "word_order_unqualified"; return Probe::Action::UNSUPPORTED; }
    if (!c.inputFunctionKnown[t] || c.raw.inputFunctions[t] != 12) { reason = "function_not_12"; return Probe::Action::UNAVAILABLE; }
    const auto layout = r.layout == Probe::InputStartLayout::NONE ? Probe::InputStartLayout::PIN3 : r.layout;
    if (!armLayout(c, t, layout, f.selectors, f.selectorCount)) { reason = "selector_layout"; return Probe::Action::UNAVAILABLE; }
    for (uint8_t i = 0; i < 4; ++i)
        if (d.wiring[i] != InputWiring::CONNECTED) { reason = "terminal_not_connected"; return Probe::Action::UNAVAILABLE; }
    for (uint8_t b = 0; b < f.selectorCount; ++b)
        if ((c.raw.inputPolarity >> f.selectors[b]) & 1u) { reason = "selector_polarity"; return Probe::Action::UNSUPPORTED; }
    if (!positionMode(a, d, f.mode, f.pv) || f.mode > 1) { reason = "position_mode_unknown"; return Probe::Action::UNAVAILABLE; }
    if (f.mode != (r.mode == Probe::InputStartMode::ABSOLUTE ? 1u : 0u)) { reason = "position_mode_mismatch"; return Probe::Action::UNAVAILABLE; }
    if (const char* problem = stationaryProblem(a, d, now)) { reason = problem; return Probe::Action::UNAVAILABLE; }
    const auto& io = d.state->blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
    const auto& feedback = d.state->blocks[static_cast<uint8_t>(ESS::StateBlock::FEEDBACK)];
    f.polarity = (c.raw.inputPolarity >> t) & 1u;
    // The trigger and every selector need a FINITE_MOVE record with continued
    // inhibition (the same facts a serial move needs with 12 and 14-16 assigned).
    if (!qualifiedTerminal(d, t, now)) { reason = "triggers_inhibited_required"; return Probe::Action::QUALIFICATION_REQUIRED; }
    for (uint8_t b = 0; b < f.selectorCount; ++b)
        if (!qualifiedTerminal(d, f.selectors[b], now)) { reason = "triggers_inhibited_required"; return Probe::Action::QUALIFICATION_REQUIRED; }
    bool active = false;
    if ((f.polarity && d.io[t].input.statusMapping == ESS::IoStatusMapping::UNKNOWN) ||
        !effectiveInput(io.value.rawInputs, t, f.polarity, f.polarity, d.io[t].input.statusMapping, active)) {
        reason = "mapping_unknown"; return Probe::Action::QUALIFICATION_REQUIRED;
    }
    if (active) { reason = "input_active"; return Probe::Action::UNAVAILABLE; }
    // PIN b (polarity 0) reads its level directly; the levels must select the record.
    for (uint8_t b = 0; b < f.selectorCount; ++b)
        if (((io.value.rawInputs >> f.selectors[b]) & 1u) != (((r.record - 1u) >> b) & 1u)) {
            reason = "pin_levels"; return Probe::Action::UNAVAILABLE;
        }
    if (axisReserved(a, address)) { reason = "reserved"; return Probe::Action::AXIS_CONFLICT; }
    if (enableSettling(a, address, now)) { reason = "enable_settling"; return Probe::Action::BUSY; }
    if (!recordRead(a, d, ESS::DriverGroup::POSITION_SEGMENT, r.record, now, f.words, 5, f.operationId)) {
        reason = "record_stale"; return Probe::Action::UNAVAILABLE;
    }
    if (!ESS::decodeInt32(f.words + 3, 2, ESS::WordOrder::HIGH_WORD_FIRST, f.target)) {
        reason = "record_stale"; return Probe::Action::UNAVAILABLE;
    }
    // Execution rate policy: a PT record is a drive positioning, so the serial
    // position ceiling applies (HW-14, docs/ess_position.md). Storage keeps 0..3000.
    const uint16_t speed = f.words[0];
    if (!speed) { reason = "record_speed_zero"; return Probe::Action::UNAVAILABLE; }
    const uint16_t ceiling = ESS::positionSpeedLimit(c.raw.subdivision);
    if (!ceiling || speed > ceiling) { reason = "record_rate_ceiling"; return Probe::Action::UNSUPPORTED; }
    if (!ESS::decodeInt32(feedback.value.rawPositionWords, 2, c.wordOrder, f.baseline)) {
        reason = "state_stale"; return Probe::Action::UNAVAILABLE;
    }
    f.endpoint = f.mode ? static_cast<int64_t>(f.target) : static_cast<int64_t>(f.baseline) + f.target;
    const auto& axis = *d.axis;
    if (f.endpoint < -ESS::DRIVER_LIMIT_MAGNITUDE || f.endpoint > ESS::DRIVER_LIMIT_MAGNITUDE ||
        f.endpoint < axis.nativeMinimum || f.endpoint > axis.nativeMaximum) {
        reason = "endpoint_outside_limits"; return Probe::Action::UNAVAILABLE;
    }
    MotionFacts facts = d.member ? memberFacts(a, *d.member, nullptr) : selectedFacts(a, nullptr);
    StopInputCheck stops;
    if (const char* problem = stopLimitProblem(a, facts, now, &stops)) { reason = problem; return Probe::Action::UNAVAILABLE; }
    f.stopMask = stops.mask; f.stopActiveLow = stops.activeLow;
    // Soft limits: known disabled, or (selected axis) bound with the endpoint inside.
    const SoftLimitState softState = d.member ? (c.softLimitEnableKnown && c.raw.softLimitEnable == 0 ?
        SoftLimitState::KNOWN_DISABLED : SoftLimitState::UNKNOWN) : softLimitState(a, now);
    if (softState == SoftLimitState::UNKNOWN) {
        noteSoftLimitRefusal(a, "soft_limit_state_unknown"); reason = "soft_limit_state_unknown";
        return Probe::Action::UNAVAILABLE;
    }
    if ((softState == SoftLimitState::BOUND || axis.softLimitsKnown) &&
        (!axis.softLimitsKnown || f.endpoint < axis.softMinimum || f.endpoint > axis.softMaximum)) {
        noteSoftLimitRefusal(a, "soft_limit_endpoint"); reason = "soft_limit_endpoint";
        return Probe::Action::UNAVAILABLE;
    }
    return Probe::Action::OK;
}
// The session fields every arm kind sets when it commits. bench gives the output
// and aux1 counters the session counts from. The caller sets the phase, armedUs,
// mode, group, count and firstOperationId, then its members.
Probe::InputStartView& commitSession(App& a, const Probe::InputStartRequest& r, uint8_t owned,
                                     const BenchIo::View& bench, uint64_t now, uint32_t& operationId) {
    auto& s = a.inputStart;
    s.view.~InputStartView();
    auto& v = *new (&s.view) Probe::InputStartView();
    v.operationId = a.nextOperationId++;
    v.kind = r.kind;
    v.terminal = r.terminal;
    v.pollMs = r.pollMs;
    v.windowMs = r.windowMs;
    v.startedUs = now;
    if (&s.request != &r) s.request = r;
    s.next = 0;
    s.stageBegun = false;
    s.participantCount = 0;
    s.step = 0;
    s.triggerRequest = Rtu::RequestId();
    s.disarming = false;
    s.ownedMask = owned;
    for (uint8_t i = 0; i < BenchIo::OUTPUTS; ++i) s.ownedOns[i] = bench.outputs[i].ons;
    s.debugBase = debugOverwrites(a);
    s.aux1EdgesBase = bench.input.edges;
    s.serialGeneration = a.serial.generation;
    s.bindingGeneration = a.bindingGeneration;
    s.declaration = a.group.declaration;
    operationId = a.latestOperationId = v.operationId;
    return v;
}
Probe::Action armSegmentIn(App& a, const Probe::InputStartRequest& r, uint32_t& operationId) {
    using namespace MotorControlRS;
    if (r.terminal > 3 || !r.count || r.count > Probe::INPUT_START_MEMBERS || r.mode > Probe::InputStartMode::ABSOLUTE ||
        r.pollMs < Probe::INPUT_START_MIN_POLL_MS || r.pollMs > Probe::INPUT_START_MAX_POLL_MS ||
        r.windowMs < Probe::INPUT_START_MIN_WINDOW_MS || r.windowMs > Probe::INPUT_START_MAX_WINDOW_MS ||
        r.record < 1 || r.record > ESS::SEGMENT_RECORD_COUNT) return refuseInputStart(a, Probe::Action::INVALID, "invalid_request");
    using L = Probe::InputStartLayout;
    if (r.layout != L::NONE && r.layout != L::PIN3 && r.layout != L::PT2_DEADMAN)
        return refuseInputStart(a, Probe::Action::INVALID, "invalid_request");
    // Records 9-16 need PIN3, which a four-input drive cannot also give (p23);
    // the dead-man layout's two selectors reach records 1-4.
    if (r.record > (r.layout == L::PT2_DEADMAN ? Probe::INPUT_START_TWO_PIN_SELECTABLE : Probe::INPUT_START_PT_SELECTABLE))
        return refuseInputStart(a, Probe::Action::UNSUPPORTED, "record_unreachable");
    // Wired bench 13 P2 (0x4EEA/0x0029, drives 1 and 4, homed and not): with
    // 0x0050 = 1 every PT record still moved its target as a displacement from
    // the trigger position, so an absolute endpoint cannot be predicted.
    if (r.mode == Probe::InputStartMode::ABSOLUTE) return refuseInputStart(a, Probe::Action::UNSUPPORTED, "pt_absolute_unresolved");
    for (uint8_t i = 0; i < r.count; ++i) {
        if (!ESS::isValidAddress(r.members[i].address)) return refuseInputStart(a, Probe::Action::INVALID, "invalid_member_request");
        for (uint8_t j = 0; j < i; ++j)
            if (r.members[j].address == r.members[i].address)
                return refuseInputStart(a, Probe::Action::INVALID, "duplicate_member", r.members[i].address);
    }
    uint8_t owned = 0;
    BenchIo::View view;
    const auto pre = armPreflight(a, r, owned, view);
    if (pre != Probe::Action::OK) return pre;
    const uint64_t now = uart.sample();
    auto& s = a.inputStart;
    ArmDrive drives[Probe::INPUT_START_MEMBERS];
    SegmentArmFacts facts[Probe::INPUT_START_MEMBERS];
    for (uint8_t i = 0; i < r.count; ++i) {
        const char* reason = "none";
        const auto checked = checkSegmentArmDrive(a, r, r.members[i].address, now, drives[i], facts[i], reason);
        if (checked != Probe::Action::OK) return refuseInputStart(a, checked, reason, r.members[i].address);
    }
    // Arm every context before anything else changes; a refusal resets them.
    const uint32_t id = a.nextOperationId;
    ESS::InputStartOptions options;
    options.pollIntervalUs = r.pollMs * 1000u; options.windowUs = r.windowMs * 1000u;
    for (uint8_t i = 0; i < r.count; ++i) {
        auto& member = s.members[i];
        const auto& d = drives[i];
        const auto& f = facts[i];
        auto& p = member.prerequisites;
        p = ESS::InputStartPrerequisites();
        p.target = d.axis->target; p.configurationGeneration = d.axis->generation; p.terminal = r.terminal; p.function = 12;
        p.polarity = f.polarity; p.statusMapping = d.io[r.terminal].input.statusMapping;
        p.positionModeKnown = true; p.positionMode = f.mode; p.pvTriggerModeKnown = f.pv <= 1; p.pvTriggerMode = f.pv;
        p.sourceInhibitedUntilArmed = true; // The session owns the trigger output and checked it off.
        p.wordOrderKnown = true; p.wordOrder = d.configuration->wordOrder;
        baselineFromCache(*d.state, p);
        p.maximumAgeUs = a.observationAgeUs();
        p.expectedKnown = true; p.expectedDisplacement = f.target; p.expectedEndpoint = f.target;
        p.stagedKnown = true; std::memcpy(p.stagedWords, f.words, sizeof(p.stagedWords));
        p.stopInputMask = f.stopMask; p.stopInputActiveLow = f.stopActiveLow;
        member.context = ESS::InputStartContext(); member.sample = Rtu::RequestId();
        const Status prepared = ESS::prepareInputStart(member.context, p, id, options, now);
        if (!prepared) {
            for (uint8_t j = 0; j <= i; ++j) s.members[j].context = ESS::InputStartContext();
            return refuseInputStart(a, Probe::Action::UNAVAILABLE,
                prepared.detail == static_cast<int32_t>(ESS::InputStartError::STALE_FACTS) ? "baseline_stale" : "context_refused",
                r.members[i].address);
        }
    }
    // Commit: nothing above changed the session view.
    auto& v = commitSession(a, r, owned, view, now, operationId);
    v.mode = r.mode;
    v.group = r.group;
    v.phase = Probe::InputStartPhase::ARMED;
    v.armedUs = now;
    v.count = r.count;
    s.firstOperationId = v.operationId;
    for (uint8_t i = 0; i < r.count; ++i) {
        auto& member = s.members[i];
        const auto& f = facts[i];
        member.address = r.members[i].address; member.sampleSequence = 0; member.seenStopId = 0; member.stopTxSeen = false;
        auto& mv = s.view.members[i];
        mv = Probe::InputStartMemberView();
        mv.address = member.address; mv.configurationGeneration = drives[i].axis->generation; mv.function = 12;
        mv.polarity = f.polarity; mv.positionMode = f.mode; mv.assignmentKnown = true; mv.assignment = 12;
        std::memcpy(mv.stagedWords, f.words, sizeof(mv.stagedWords));
        mv.record = r.record; std::memcpy(mv.recordWords, f.words, sizeof(mv.recordWords));
        mv.recordOperationId = f.operationId; mv.recordTarget = f.target;
        std::memcpy(mv.selectorTerminals, f.selectors, sizeof(mv.selectorTerminals));
        mv.selectorCount = f.selectorCount;
        mv.layout = r.layout == Probe::InputStartLayout::NONE ? Probe::InputStartLayout::PIN3 : r.layout;
        mv.expectedDisplacement = f.mode ? 0 : f.target;
        mv.expectedEndpoint = static_cast<int32_t>(f.endpoint);
        mv.baselinePosition = f.baseline;
    }
    return Probe::Action::OK;
}
// ------------------------------------------- velocity and PV arms (wired bench 14)
// No write at arm: the JOG words (functions 8-10) come from a fresh checked
// `velocity read` (selected axis only), a PV record (function 13) from a fresh
// `segment speed N read [ADDRESS]`, both stored beforehand by their setters. A
// PV arm may name the declared group: every member is checked as the selected
// axis is, from its own facts (as the group PT arm: its own configuration,
// 0x0051, state, FINITE_MOVE records and speed record read, soft limits known
// disabled in its configuration), and all start on the one trigger edge with
// the one record the shared PIN lines select. The stored speed must lie within
// the input velocity limits (inputVelocityMaximumRpm).
// The level of 8, 9, 10 and of PV in level mode (0x0051 = 0) lasts the trigger
// width; an edge-started PV run (0x0051 = 1) runs until a stop, so it is armed
// only in the pv2-deadman layout. Input runs keep the legacy speed limit.
struct VelocityArmFacts {
    uint16_t words[3] = {};  ///< 0x001D/3, or the PV record's speed, acceleration, deceleration.
    uint32_t operationId = 0; ///< The checked read the arm relies on.
    int16_t rpm = 0;
    int8_t direction = 0;
    uint8_t selectors[Probe::INPUT_START_PT_SELECTORS] = {};
    uint8_t selectorCount = 0;
    uint16_t pv = 0, polarity = 0, function = 0;
    int32_t baseline = 0;
    uint8_t stopMask = 0, stopActiveLow = 0;
};
// The checked JOG words of the selected axis (velocity read), current and fresh.
bool jogRead(const App& a, uint64_t now, uint16_t* words, uint32_t& operationId) {
    const auto& v = a.velocityParameters;
    if (!v.operationId || !Probe::sameTarget(v.target, a.axis.target) || !a.axis.generation ||
        v.configurationGeneration != a.axis.generation || !v.provenance.qualified || !v.provenance.status ||
        !MotorControlRS::evidenceAgeValid(v.provenance.attemptedUs, now, a.observationAgeUs())) return false;
    words[0] = v.rawSpeed; words[1] = v.rawAccelerationTime; words[2] = v.rawDecelerationTime;
    operationId = v.operationId;
    return true;
}
// Whether the read a velocity or PV arm relied on is still the latest.
bool velocityReadWitness(const App& a, const Probe::InputStartMemberView& mv, Probe::InputStartKind kind, bool group) {
    if (kind == Probe::InputStartKind::VELOCITY) return a.velocityParameters.operationId == mv.recordOperationId;
    return recordWitness(a, mv, group, ESS::DriverGroup::SPEED_SEGMENT);
}
// Every fact a velocity (8-10) or PV (13) arm needs for one drive, from cached reads only.
Probe::Action checkVelocityArmDrive(App& a, const Probe::InputStartRequest& r, uint8_t address, uint64_t now, ArmDrive& d,
                                    VelocityArmFacts& f, const char*& reason) {
    using namespace MotorControlRS;
    const uint8_t t = r.terminal;
    const bool pv = r.kind == Probe::InputStartKind::PV;
    if (!armDrive(a, r.group, address, d)) { reason = r.group ? "not_a_member" : "not_selected"; return Probe::Action::INVALID; }
    if (!knownTarget(a, address)) { reason = "target_unknown"; return Probe::Action::UNAVAILABLE; }
    if (d.member && !memberCurrent(a, *d.member)) { reason = "member_not_current"; return Probe::Action::UNAVAILABLE; }
    const auto& c = *d.configuration;
    if (!c.operationId || !Probe::sameTarget(c.target, d.axis->target) || !c.wordOrderKnown || !c.inputFunctionKnown[t]) {
        reason = "configuration_stale"; return Probe::Action::UNAVAILABLE;
    }
    f.function = c.raw.inputFunctions[t];
    if (pv ? f.function != 13 : (f.function < 8 || f.function > 10)) {
        reason = pv ? "function_not_13" : "function_not_8_9_10"; return Probe::Action::UNAVAILABLE;
    }
    if (pv && (r.layout == Probe::InputStartLayout::PT2_DEADMAN || !armLayout(c, t, r.layout, f.selectors, f.selectorCount))) {
        reason = "selector_layout"; return Probe::Action::UNAVAILABLE;
    }
    for (uint8_t i = 0; i < 4; ++i)
        if (d.wiring[i] != InputWiring::CONNECTED) { reason = "terminal_not_connected"; return Probe::Action::UNAVAILABLE; }
    for (uint8_t b = 0; b < f.selectorCount; ++b)
        if ((c.raw.inputPolarity >> f.selectors[b]) & 1u) { reason = "selector_polarity"; return Probe::Action::UNSUPPORTED; }
    if (pv) {
        uint16_t mode = 0;
        if (!positionMode(a, d, mode, f.pv) || f.pv > 1) { reason = "pv_trigger_mode_unknown"; return Probe::Action::UNAVAILABLE; }
        // p29: mixing PV and PT needs 0x0051 = 1.
        if (r.layout == Probe::InputStartLayout::PV_PT_MIX && f.pv != 1) {
            reason = "pv_pt_mix_needs_edge_mode"; return Probe::Action::UNAVAILABLE;
        }
        // Audit F3: an edge-started run (0x0051 = 1) lasts until a stop and the
        // observation deadline only ends attribution, so the route owns its end
        // only through the checked dead-man layout (wired bench 14 R6).
        if (f.pv == 1 && r.layout != Probe::InputStartLayout::PV2_DEADMAN) {
            reason = "pv_edge_needs_deadman"; return Probe::Action::UNSUPPORTED;
        }
    }
    if (const char* problem = stationaryProblem(a, d, now)) { reason = problem; return Probe::Action::UNAVAILABLE; }
    const auto& io = d.state->blocks[static_cast<uint8_t>(ESS::StateBlock::IO)];
    const auto& feedback = d.state->blocks[static_cast<uint8_t>(ESS::StateBlock::FEEDBACK)];
    f.polarity = (c.raw.inputPolarity >> t) & 1u;
    // The trigger and every terminal holding a start or selector function (7-17)
    // need a FINITE_MOVE record with continued inhibition.
    if (!qualifiedTerminal(d, t, now)) { reason = "triggers_inhibited_required"; return Probe::Action::QUALIFICATION_REQUIRED; }
    for (uint8_t i = 0; i < 4; ++i)
        if (i != t && c.raw.inputFunctions[i] >= 7 && c.raw.inputFunctions[i] <= 17 && !qualifiedTerminal(d, i, now)) {
            reason = "triggers_inhibited_required"; return Probe::Action::QUALIFICATION_REQUIRED;
        }
    bool active = false;
    if ((f.polarity && d.io[t].input.statusMapping == ESS::IoStatusMapping::UNKNOWN) ||
        !effectiveInput(io.value.rawInputs, t, f.polarity, f.polarity, d.io[t].input.statusMapping, active)) {
        reason = "mapping_unknown"; return Probe::Action::QUALIFICATION_REQUIRED;
    }
    if (active) { reason = "input_active"; return Probe::Action::UNAVAILABLE; }
    // Another speed, JOG or PV input on the drive must read inactive (it would run at stored words).
    for (uint8_t i = 0; i < 4; ++i) {
        const uint16_t g = c.raw.inputFunctions[i];
        if (i == t || !((g >= 8 && g <= 10) || g == 13 || g == 7 || g == 11 || g == 12)) continue;
        const uint16_t p = (c.raw.inputPolarity >> i) & 1u;
        bool other = false;
        if (!effectiveInput(io.value.rawInputs, i, p, p, d.io[i].input.statusMapping, other)) {
            reason = "mapping_unknown"; return Probe::Action::QUALIFICATION_REQUIRED;
        }
        if (other) { reason = "input_active"; return Probe::Action::UNAVAILABLE; }
    }
    if (pv) {
        const uint8_t reachable = r.layout == Probe::InputStartLayout::PIN3 ? Probe::INPUT_START_PT_SELECTABLE : Probe::INPUT_START_TWO_PIN_SELECTABLE;
        if (r.record < 1 || r.record > reachable) { reason = "record_unreachable"; return Probe::Action::UNSUPPORTED; }
        for (uint8_t b = 0; b < f.selectorCount; ++b)
            if (((io.value.rawInputs >> f.selectors[b]) & 1u) != (((r.record - 1u) >> b) & 1u)) {
                reason = "pin_levels"; return Probe::Action::UNAVAILABLE;
            }
    }
    if (axisReserved(a, address)) { reason = "reserved"; return Probe::Action::AXIS_CONFLICT; }
    if (enableSettling(a, address, now)) { reason = "enable_settling"; return Probe::Action::BUSY; }
    // PV: the drive's checked segment speed N read (three words); a member uses its own.
    if (pv ? !recordRead(a, d, ESS::DriverGroup::SPEED_SEGMENT, r.record, now, f.words, 3, f.operationId) :
             !jogRead(a, now, f.words, f.operationId)) {
        reason = pv ? "record_stale" : "velocity_read_stale"; return Probe::Action::UNAVAILABLE;
    }
    f.rpm = static_cast<int16_t>(f.words[0]);
    // PV record speeds are 16-bit two's complement (wired bench 21 PV4), as
    // 0x001D (16 November 2026, drives 1, 2, 4).
    if (!f.rpm) { reason = "speed_zero"; return Probe::Action::UNAVAILABLE; }
    if (f.words[1] > Probe::VELOCITY_MAX_RAMP_WORD || f.words[2] > Probe::VELOCITY_MAX_RAMP_WORD) {
        reason = "ramp_out_of_range"; return Probe::Action::UNAVAILABLE;
    }
    const int32_t magnitude = f.rpm < 0 ? -static_cast<int32_t>(f.rpm) : f.rpm;
    if (magnitude > inputVelocityMaximumRpm(a)) { reason = "outside_velocity_limits"; return Probe::Action::INVALID; }
    // Function manual p18-19: 9 forces positive, 10 negative, 8 (and 13) follow the sign.
    f.direction = f.function == 9 ? 1 : f.function == 10 ? -1 : (f.rpm < 0 ? -1 : 1);
    if (!ESS::decodeInt32(feedback.value.rawPositionWords, 2, c.wordOrder, f.baseline)) {
        reason = "state_stale"; return Probe::Action::UNAVAILABLE;
    }
    MotionFacts facts = d.member ? memberFacts(a, *d.member, nullptr) : selectedFacts(a, nullptr);
    facts.softLimitBound = false;
    StopInputCheck stops;
    if (const char* problem = stopLimitProblem(a, facts, now, &stops)) { reason = problem; return Probe::Action::UNAVAILABLE; }
    f.stopMask = stops.mask; f.stopActiveLow = stops.activeLow;
    // A run has no endpoint: the soft limits must be known disabled (prompt 11);
    // a member's from its own configuration read, as the group PT arm.
    if (d.member ? !(c.softLimitEnableKnown && c.raw.softLimitEnable == 0) : softLimitState(a, now) != SoftLimitState::KNOWN_DISABLED) {
        noteSoftLimitRefusal(a, "soft_limit_state_unknown"); reason = "soft_limit_state_unknown";
        return Probe::Action::UNAVAILABLE;
    }
    return Probe::Action::OK;
}
Probe::Action armVelocityIn(App& a, const Probe::InputStartRequest& r, uint32_t& operationId) {
    using namespace MotorControlRS;
    const bool pv = r.kind == Probe::InputStartKind::PV;
    if (r.terminal > 3 || !r.count || r.count > Probe::INPUT_START_MEMBERS ||
        r.pollMs < Probe::INPUT_START_MIN_POLL_MS || r.pollMs > Probe::INPUT_START_MAX_POLL_MS ||
        r.windowMs < Probe::INPUT_START_MIN_WINDOW_MS || r.windowMs > Probe::INPUT_START_MAX_WINDOW_MS ||
        (pv && (r.record < 1 || r.record > ESS::SEGMENT_RECORD_COUNT || r.layout == Probe::InputStartLayout::NONE)))
        return refuseInputStart(a, Probe::Action::INVALID, "invalid_request");
    // The JOG words have no per-member read: a group arm is PV only.
    if (r.group && !pv) return refuseInputStart(a, Probe::Action::UNSUPPORTED, "velocity_group_unsupported");
    for (uint8_t i = 0; i < r.count; ++i) {
        if (!ESS::isValidAddress(r.members[i].address)) return refuseInputStart(a, Probe::Action::INVALID, "invalid_member_request");
        for (uint8_t j = 0; j < i; ++j)
            if (r.members[j].address == r.members[i].address)
                return refuseInputStart(a, Probe::Action::INVALID, "duplicate_member", r.members[i].address);
    }
    uint8_t owned = 0;
    BenchIo::View view;
    const auto pre = armPreflight(a, r, owned, view);
    if (pre != Probe::Action::OK) return pre;
    const uint64_t now = uart.sample();
    auto& s = a.inputStart;
    ArmDrive drives[Probe::INPUT_START_MEMBERS];
    VelocityArmFacts facts[Probe::INPUT_START_MEMBERS];
    for (uint8_t i = 0; i < r.count; ++i) {
        const char* reason = "none";
        const auto checked = checkVelocityArmDrive(a, r, r.members[i].address, now, drives[i], facts[i], reason);
        if (checked != Probe::Action::OK) return refuseInputStart(a, checked, reason, r.members[i].address);
    }
    // Arm every context before anything else changes; a refusal resets them.
    const uint32_t id = a.nextOperationId;
    ESS::InputStartOptions options;
    options.pollIntervalUs = r.pollMs * 1000u; options.windowUs = r.windowMs * 1000u;
    for (uint8_t i = 0; i < r.count; ++i) {
        auto& member = s.members[i];
        const auto& d = drives[i];
        const auto& f = facts[i];
        auto& p = member.prerequisites;
        p = ESS::InputStartPrerequisites();
        p.target = d.axis->target; p.configurationGeneration = d.axis->generation; p.terminal = r.terminal; p.function = f.function;
        p.polarity = f.polarity; p.statusMapping = d.io[r.terminal].input.statusMapping;
        p.pvTriggerModeKnown = pv; p.pvTriggerMode = f.pv;
        p.sourceInhibitedUntilArmed = true; // The session owns the trigger output and checked it off.
        p.wordOrderKnown = true; p.wordOrder = d.configuration->wordOrder;
        baselineFromCache(*d.state, p);
        p.maximumAgeUs = a.observationAgeUs();
        p.stagedKnown = true; std::memcpy(p.stagedWords, f.words, sizeof(f.words));
        p.stopInputMask = f.stopMask; p.stopInputActiveLow = f.stopActiveLow;
        member.context = ESS::InputStartContext(); member.sample = Rtu::RequestId();
        const Status prepared = ESS::prepareInputStart(member.context, p, id, options, now);
        if (!prepared) {
            for (uint8_t j = 0; j <= i; ++j) s.members[j].context = ESS::InputStartContext();
            return refuseInputStart(a, Probe::Action::UNAVAILABLE,
                prepared.detail == static_cast<int32_t>(ESS::InputStartError::STALE_FACTS) ? "baseline_stale" : "context_refused",
                r.members[i].address);
        }
    }
    // Commit: nothing above changed the session view.
    auto& v = commitSession(a, r, owned, view, now, operationId);
    v.mode = Probe::InputStartMode::RELATIVE;
    v.group = r.group;
    v.phase = Probe::InputStartPhase::ARMED;
    v.armedUs = now;
    v.count = r.count;
    s.firstOperationId = v.operationId;
    for (uint8_t i = 0; i < r.count; ++i) {
        auto& member = s.members[i];
        const auto& d = drives[i];
        const auto& f = facts[i];
        member.address = r.members[i].address; member.sampleSequence = 0; member.seenStopId = 0; member.stopTxSeen = false;
        auto& mv = s.view.members[i];
        mv = Probe::InputStartMemberView();
        mv.address = member.address; mv.configurationGeneration = d.axis->generation; mv.function = f.function;
        mv.polarity = f.polarity; mv.assignmentKnown = true; mv.assignment = f.function;
        std::memcpy(mv.stagedWords, f.words, sizeof(f.words));
        mv.recordOperationId = f.operationId; mv.baselinePosition = f.baseline;
        mv.storedRpm = f.rpm; mv.expectedDirection = f.direction; mv.layout = r.layout;
        if (pv) {
            mv.record = r.record; std::memcpy(mv.recordWords, f.words, sizeof(f.words));
            mv.selectorCount = f.selectorCount; std::memcpy(mv.selectorTerminals, f.selectors, sizeof(mv.selectorTerminals));
        }
    }
    return Probe::Action::OK;
}
// SEGMENT and PV trigger: every PIN the armed record needs on is driven by a bench
// output that is on with its hold ending no earlier than the trigger pulse plus
// INPUT_START_PT_PIN_HOLD_MARGIN_MS, and every PIN it needs off has its output
// off; otherwise a hold ending between the state sample and the edge could
// select another record. Null when admitted.
const char* selectorHoldProblem(const App& a, const BenchIo::View& bench, uint32_t widthMs) {
    const auto& s = a.inputStart;
    const uint64_t need = (static_cast<uint64_t>(widthMs) + Probe::INPUT_START_PT_PIN_HOLD_MARGIN_MS) * 1000;
    for (uint8_t i = 0; i < s.view.count; ++i) {
        const auto& mv = s.view.members[i];
        for (uint8_t b = 0; b < mv.selectorCount; ++b) {
            const bool on = ((mv.record - 1u) >> b) & 1u;
            bool driven = false;
            for (uint8_t o = 0; o < BenchIo::OUTPUTS && o < FIXTURE_BENCH_OUTPUTS; ++o) {
                if (a.benchOutputTerminals[o] != static_cast<int8_t>(mv.selectorTerminals[b])) continue;
                driven = true;
                const auto& out = bench.outputs[o];
                if (!on && out.active) return "a PIN output the armed record needs off is on";
                if (on && (!out.active || out.dueUs < bench.nowUs + need))
                    return "a PIN output's hold ends before the trigger pulse and its margin";
            }
            if (on && !driven) return "no bench output drives a PIN the armed record needs";
        }
    }
    return nullptr;
}
// Kinds whose trigger admits outputs already on: PIN selectors (PT, PV) and a
// held dead-man stop (velocity, PV), each judged by heldOutputProblem.
bool heldOutputsAdmitted(Probe::InputStartKind kind) {
    return kind == Probe::InputStartKind::SEGMENT || kind == Probe::InputStartKind::VELOCITY || kind == Probe::InputStartKind::PV;
}
// SEGMENT, VELOCITY and PV trigger: an output already on is admitted only when it
// is not the trigger's and its terminal holds no start function (7-13) on any
// participant read in this step (PIN selectors held through the run, a dead-man
// stop held inactive). Null when admitted.
const char* heldOutputProblem(const App& a, const BenchIo::View& bench) {
    const auto& s = a.inputStart;
    for (uint8_t o = 0; o < BenchIo::OUTPUTS; ++o) {
        if (!bench.outputs[o].active) continue;
        if ((s.ownedMask >> o) & 1u) return "the trigger output is already on";
        const int8_t t = o < FIXTURE_BENCH_OUTPUTS ? a.benchOutputTerminals[o] : FIXTURE_OUTPUT_NONE;
        if (a.benchOutputMap != FixtureState::APPLIED || t < 0 || t > 3) return "an output with no declared terminal is on";
        for (uint8_t i = 0; i < s.view.rowCount; ++i) {
            const uint16_t f = s.view.rows[i].io[1 + t];
            if (f >= 7 && f <= 13) return "an output is on at a terminal with a start function";
        }
    }
    return nullptr;
}
Probe::Action armInputStartIn(App& a, const Probe::InputStartRequest& r, uint32_t& operationId) {
    using namespace MotorControlRS;
    a.inputStartRefusal = Probe::InputStartReply();
    if (r.kind == Probe::InputStartKind::HOME) return refuseInputStart(a, Probe::Action::UNSUPPORTED, "home_staging_prompt_12");
    if (r.kind == Probe::InputStartKind::SEGMENT) return armSegmentIn(a, r, operationId);
    if (r.kind == Probe::InputStartKind::VELOCITY || r.kind == Probe::InputStartKind::PV) return armVelocityIn(a, r, operationId);
    if (r.kind != Probe::InputStartKind::POSITION || r.terminal > 3 || !r.count || r.count > Probe::INPUT_START_MEMBERS ||
        r.mode > Probe::InputStartMode::ABSOLUTE || r.pollMs < Probe::INPUT_START_MIN_POLL_MS ||
        r.pollMs > Probe::INPUT_START_MAX_POLL_MS || r.windowMs < Probe::INPUT_START_MIN_WINDOW_MS ||
        r.windowMs > Probe::INPUT_START_MAX_WINDOW_MS) return refuseInputStart(a, Probe::Action::INVALID, "invalid_request");
    for (uint8_t i = 0; i < r.count; ++i) {
        const auto& m = r.members[i];
        if (!ESS::isValidAddress(m.address) || m.move.position.relative != (r.mode == Probe::InputStartMode::RELATIVE) ||
            m.move.position.wrapped || m.move.position.frame != CoordinateFrame::NATIVE || !m.move.speedRpm ||
            m.move.ramp != MoveRamp::VERIFIED_CONFIGURED || m.move.setup != MoveSetup::WRITE_ALL ||
            m.move.position.basis != RelativeBasis::ACTUAL)
            return refuseInputStart(a, Probe::Action::INVALID, "invalid_member_request", m.address);
        for (uint8_t j = 0; j < i; ++j)
            if (r.members[j].address == m.address) return refuseInputStart(a, Probe::Action::INVALID, "duplicate_member", m.address);
    }
    uint8_t owned = 0;
    BenchIo::View view;
    const auto pre = armPreflight(a, r, owned, view);
    if (pre != Probe::Action::OK) return pre;
    const uint64_t now = uart.sample();
    auto& prerequisites = a.inputStart.prerequisites;
    ArmDrive drives[Probe::INPUT_START_MEMBERS];
    uint64_t writeDeadline = UINT64_MAX;
    for (uint8_t i = 0; i < r.count; ++i) {
        const char* reason = "none";
        const auto checked = checkArmDrive(a, r, r.members[i], now, drives[i], prerequisites[i], reason);
        if (checked != Probe::Action::OK) return refuseInputStart(a, checked, reason, r.members[i].address);
        if (r.group) writeDeadline = std::min(writeDeadline,
            memberWriteDeadline(memberFacts(a, *drives[i].member), true, prerequisites[i]));
    }
    auto& s = a.inputStart;
    const uint64_t deadline = now + static_cast<uint64_t>(a.options.moveTimeoutMs) * 1000;
    ActionOptions options;
    options.maxPolls = ESS::ACTION_MAX_POLLS;
    options.pollIntervalUs = ACTION_POLL_US;
    options.runningPollIntervalUs = RUNNING_POLL_US;
    // Members are prepared with the shared move rules into session scratch first;
    // a refusal here sends nothing. The selected axis prepares inside its stage.
    if (r.group) for (uint8_t i = 0; i < r.count; ++i) {
        auto& p = prerequisites[i];
        const auto& m = *drives[i].member;
        p.inputEvidenceDeadlineUs = writeDeadline;
        const auto reference = memberReference(a, m, now);
        const auto prepare = r.members[i].move.position.relative ? ESS::prepareMoveRelative : ESS::prepareMoveAbsolute;
        const Status prepared = prepare(s.members[i].prepared, m.axis, reference.nativeKnown ? &reference : nullptr,
            a.nextOperationId, r.members[i].move, p, now, deadline, options);
        if (!prepared) return refuseInputStart(a, prepared.code == Err::UNSUPPORTED ? Probe::Action::UNSUPPORTED :
            Probe::Action::INVALID, "move_preparation", m.address);
    }
    uint32_t stageId = 0;
    if (!r.group) {
        const auto staged = startSelectedStage(a, r.members[0].move, stageId, false); // Core defaults (wired bench 16).
        if (staged != Probe::Action::OK)
            return refuseInputStart(a, staged, a.settingsRefusal.reason ? a.settingsRefusal.reason : "stage_refused", r.members[0].address);
    }
    // Commit: nothing above changed the session view.
    const uint32_t first = stageId ? stageId : a.nextOperationId;
    auto& v = commitSession(a, r, owned, view, now, operationId);
    v.mode = r.mode;
    v.group = r.group;
    v.phase = Probe::InputStartPhase::STAGING;
    v.count = r.count;
    s.firstOperationId = first;
    for (uint8_t i = 0; i < r.count && i < Probe::INPUT_START_MEMBERS; ++i) {
        auto& member = s.members[i];
        const auto& d = drives[i];
        member.address = r.members[i].address;
        member.startSpeedWord = (d.member ? d.member->profile : a.motionProfile).view.current[0];
        member.context = ESS::InputStartContext(); member.sample = Rtu::RequestId();
        member.sampleSequence = 0; member.seenStopId = 0; member.stopTxSeen = false;
        auto& p = member.prerequisites;
        p = ESS::InputStartPrerequisites();
        p.target = d.axis->target; p.configurationGeneration = d.axis->generation; p.terminal = r.terminal; p.function = 7;
        p.polarity = (d.configuration->raw.inputPolarity >> r.terminal) & 1u;
        p.statusMapping = d.io[r.terminal].input.statusMapping;
        uint16_t mode = 0, pv = 0; positionMode(a, d, mode, pv);
        p.positionModeKnown = true; p.positionMode = mode; p.pvTriggerModeKnown = pv <= 1; p.pvTriggerMode = pv;
        // The session owned the trigger output from before staging and checked it off.
        p.sourceInhibitedUntilArmed = true;
        p.wordOrderKnown = d.configuration->wordOrderKnown; p.wordOrder = d.configuration->wordOrder;
        baselineFromCache(*d.state, p);
        p.maximumAgeUs = a.observationAgeUs();
        p.stopInputMask = prerequisites[i].stopInputMask; p.stopInputActiveLow = prerequisites[i].stopInputActiveLow;
        auto& mv = s.view.members[i];
        mv = Probe::InputStartMemberView();
        mv.address = member.address; mv.configurationGeneration = d.axis->generation; mv.function = 7;
        mv.polarity = p.polarity; mv.positionMode = mode; mv.assignmentKnown = true; mv.assignment = 7;
        mv.stageOperationId = r.group ? v.operationId : stageId;
        int32_t baseline = 0; ESS::decodeInt32(p.baselineWords + 4, 2, p.wordOrder, baseline);
        mv.baselinePosition = baseline;
    }
    return Probe::Action::OK;
}

// ---------------------------------------------------------- session service
bool inputStartCurrent(const App& a, uint8_t* failedAddress = nullptr) {
    const auto& s = a.inputStart;
    for (uint8_t i = 0; i < s.view.count; ++i) {
        const auto& mv = s.view.members[i];
        if (failedAddress) *failedAddress = mv.address;
        if (s.serialGeneration != a.serial.generation || s.bindingGeneration != a.bindingGeneration) return false;
        if (s.view.group) {
            const auto* m = groupMember(a, mv.address);
            if (!m || !a.group.declared || a.group.declaration != s.declaration || m->axis.generation != mv.configurationGeneration ||
                m->axis.target.generation != a.bindingGeneration) return false;
        } else if (a.axis.target.address != mv.address || a.axis.generation != mv.configurationGeneration ||
                   a.axis.target.generation != a.bindingGeneration) return false;
    }
    return true;
}
void cancelSessionRequests(App& a, uint64_t now) {
    auto& s = a.inputStart;
    for (uint8_t i = 0; i < Probe::INPUT_START_MEMBERS; ++i)
        if (s.members[i].sample.owner && !a.owner.txAccepted(s.members[i].sample)) a.owner.cancelUnsent(s.members[i].sample, now);
    if (s.triggerRequest.owner && !a.owner.txAccepted(s.triggerRequest)) a.owner.cancelUnsent(s.triggerRequest, now);
}
// In a shared arm, even the first queued stage depends on the last member.
// Keep the failed check separate from the actual outcome of the stage in flight.
void cancelInvalidInputStages(App& a, uint64_t now) {
    auto& s = a.inputStart;
    auto& v = s.view;
    if (!v.group || v.phase != Probe::InputStartPhase::STAGING || v.decisionAddress) return;
    for (uint8_t i = 0; i < v.count; ++i) {
        const auto& member = s.members[i];
        const auto* m = groupMember(a, member.address);
        const char* reason = !m || s.declaration != a.group.declaration || s.serialGeneration != a.serial.generation ?
            "member_binding" : memberDispatchProblem(a, *m, member.prepared, now, true, false);
        if (!reason && i < s.next && !memberWitnessValid(a, *m, member.prepared.words)) reason = "staged_words";
        if (!reason) continue;
        v.decisionAddress = member.address; v.decisionReason = reason;
        if (s.stageBegun) cancelPositionStages(a, s.members[s.next].address, now);
        return;
    }
}
// Call before owner.service so stale queued reads or stages cannot reach TX first.
void cancelInvalidInputStart(App& a, uint64_t now) {
    cancelInvalidInputStages(a, now);
    if (inputStartActive(a) && !inputStartCurrent(a)) cancelSessionRequests(a, now);
}
void sendContextEvent(App& a, uint8_t i, const ESS::InputStartEvent& event, uint64_t now) {
    auto& c = a.inputStart.members[i].context;
    if (c.state == MotorControlRS::ActionState::ACTIVE) ESS::advanceInputStart(c, event, now);
}
void eventAll(App& a, ESS::InputStartEventKind kind, uint64_t now, uint16_t missing = 0) {
    for (uint8_t i = 0; i < a.inputStart.view.count; ++i) {
        ESS::InputStartEvent e; e.kind = kind; e.operationId = a.inputStart.view.operationId; e.missing = missing;
        sendContextEvent(a, i, e, now);
    }
}
// Turn every owned output off that is still on, or whose state is unknown; the
// hold timer stays the backstop. Only an OFF that returns OK with a view showing
// the output off is credited as the quiesce (audit A2-F6). After a failed ON the
// source keeps PORT_FAILED; a confirmed OFF records its time only.
void quiesceOwnedOutput(App& a, Probe::InputSourceState reason) {
    auto& s = a.inputStart;
    auto& v = s.view;
    if (!a.options.benchIo) return;
    for (uint8_t o = 0; o < BenchIo::OUTPUTS; ++o) {
        if (!((s.ownedMask >> o) & 1u)) continue;
        const auto& shown = benchView(a);
        if (shown.ready && !shown.outputs[o].active) continue;
        BenchIo::Request off; off.op = BenchIo::Op::OFF; off.output = o;
        a.benchScratch = BenchIo::View();
        const auto result = a.options.benchIo->apply(off, a.benchScratch);
        const bool confirmedOff = result == BenchIo::Result::OK && a.benchScratch.ready && !a.benchScratch.outputs[o].active;
        if (!v.triggered || o != v.output || !confirmedOff) continue;
        v.offUs = a.benchScratch.outputs[o].offUs;
        if (v.source == Probe::InputSourceState::PORT_FAILED) continue;
        v.source = reason;
        for (uint8_t i = 0; i < v.count; ++i)
            if (s.members[i].context.state == MotorControlRS::ActionState::ACTIVE)
                ESS::noteInputStartSource(s.members[i].context, v.offUs, false);
    }
}
void copyResults(App& a) {
    auto& s = a.inputStart;
    for (uint8_t i = 0; i < s.view.count; ++i) {
        auto& mv = s.view.members[i];
        mv.resultKnown = ESS::getInputStart(s.members[i].context, mv.result).isOk();
    }
}
void finishInputStart(App& a, const char* error, uint64_t now) {
    auto& v = a.inputStart.view;
    eventAll(a, ESS::InputStartEventKind::CANCEL, now);
    quiesceOwnedOutput(a, a.inputStart.disarming ? Probe::InputSourceState::QUIESCED_BY_DISARM :
        Probe::InputSourceState::QUIESCED_BY_CANCEL);
    cancelSessionRequests(a, now);
    copyResults(a);
    if (!std::strcmp(v.error, "none")) v.error = error;
    v.phase = Probe::InputStartPhase::DONE; v.finishedUs = now;
}
// The session can end during a write. Collect that exact member's completion
// even after a disarm, before releasing the result or admitting a new arm.
bool settleInputStage(App& a, uint64_t now) {
    auto& s = a.inputStart;
    if (!s.stageBegun) return true;
    auto& mv = s.view.members[s.next];
    auto* m = groupMember(a, mv.address);
    if (m && m->stage.view.operationId == mv.stageOperationId) {
        servicePositionStage(a, m->stage, now);
        const auto& stage = m->stage.view;
        mv.stageExecution = stage.execution;
        std::memcpy(mv.stagedWords, stage.words, sizeof(mv.stagedWords));
        if (stage.pending) return false;
        mv.staged = stage.staged;
    }
    s.stageBegun = false;
    return true;
}
// Staged phase: one drive at a time; any failure ends the arm with no start.
void serviceInputStaging(App& a, uint64_t now) {
    auto& s = a.inputStart;
    auto& v = s.view;
    cancelInvalidInputStages(a, now);
    if (v.decisionAddress) {
        if (settleInputStage(a, now)) finishInputStart(a, v.decisionReason, now);
        return;
    }
    const auto& bench = benchView(a);
    // A failed SHOW shows no edge either way: staging waits for a ready view, so
    // ARMED is published only after an edge check on one (audit A2-F6).
    if (!bench.ready) return;
    for (uint8_t i = 0; i < BenchIo::OUTPUTS; ++i)
        if (((s.ownedMask >> i) & 1u) && (bench.outputs[i].active || bench.outputs[i].ons != s.ownedOns[i])) {
            // A source edge before ARMED: the input may have started the staged move.
            cancelPositionStages(a, s.members[v.group ? (s.next < v.count ? s.next : 0) : 0].address, now);
            finishInputStart(a, "trigger_during_staging", now);
            return;
        }
    if (!v.group) {
        const auto& stage = a.stage.view;
        if (stage.pending) return;
        auto& mv = v.members[0];
        mv.staged = stage.staged && stage.operationId == mv.stageOperationId; mv.stageExecution = stage.execution;
        std::memcpy(mv.stagedWords, stage.words, sizeof(mv.stagedWords));
        if (!mv.staged) { finishInputStart(a, "stage_failed", now); return; }
    } else while (s.next < v.count) {
        auto& member = s.members[s.next];
        auto& mv = v.members[s.next];
        auto* m = groupMember(a, member.address);
        const auto fail = [&](const char* reason) {
            v.decisionAddress = member.address; v.decisionReason = reason;
            finishInputStart(a, reason, now);
        };
        if (!m) { fail("member_removed"); return; }
        if (!s.stageBegun) {
            ESS::PreparedMove work;
            const auto checked = ESS::nextMove(member.prepared, now, work);
            if (!checked || work.kind != ESS::ActionWork::TRANSACTION || work.deadlineUs <= now) {
                fail("stage_readiness_expired"); return;
            }
            const auto admitted = beginPositionStage(a, m->stage, m->axis.target, m->axis.generation, member.prepared.words,
                v.operationId, now, member.prepared.prerequisites.wordOrder,
                std::min(work.deadlineUs, now > UINT64_MAX - 2 * REQUEST_US ? UINT64_MAX : now + 2 * REQUEST_US));
            if (admitted == Probe::Action::QUEUE_FULL || admitted == Probe::Action::RESULTS_FULL) return;
            if (admitted != Probe::Action::OK) { fail("stage_not_admitted"); return; }
            s.stageBegun = true;
            return;
        }
        if (!settleInputStage(a, now)) return;
        if (!mv.staged) { fail("stage_failed"); return; }
        // The member's stored-word witness, as the group STAGED phase records it.
        m->storedKnown = true;
        std::memcpy(m->storedWords, m->stage.view.words, sizeof(m->storedWords));
        m->storedGeneration = m->stage.view.configurationGeneration;
        m->storedBinding = m->stage.view.target.generation; m->storedSerial = m->stage.view.serialGeneration;
        ++s.next;
    }
    // Every drive staged: arm the contexts from the arm-time baseline.
    ESS::InputStartOptions options;
    options.pollIntervalUs = v.pollMs * 1000u; options.windowUs = v.windowMs * 1000u;
    for (uint8_t i = 0; i < v.count; ++i) {
        auto& member = s.members[i];
        auto& p = member.prerequisites;
        auto& mv = v.members[i];
        std::memcpy(p.stagedWords, mv.stagedWords, sizeof(p.stagedWords)); p.stagedKnown = true;
        int32_t target = 0;
        p.expectedKnown = ESS::decodeInt32(mv.stagedWords + 3, 2, p.wordOrder, target).isOk();
        p.expectedDisplacement = target; p.expectedEndpoint = target;
        mv.expectedDisplacement = v.mode == Probe::InputStartMode::RELATIVE ? target : 0;
        mv.expectedEndpoint = v.mode == Probe::InputStartMode::ABSOLUTE ? target : 0;
        const auto prepared = ESS::prepareInputStart(member.context, p, v.operationId, options, now);
        if (!prepared) {
            v.error = prepared.detail == static_cast<int32_t>(ESS::InputStartError::STALE_FACTS) ? "baseline_stale" : "context_refused";
            finishInputStart(a, v.error, now); return;
        }
    }
    v.phase = Probe::InputStartPhase::ARMED; v.armedUs = now;
}
// Stops of armed drives: the context ends STOPPED only after a stopped sample
// and the post-release window, never at the stop acknowledgement.
void serviceInputStops(App& a, uint64_t now) {
    using namespace MotorControlRS;
    auto& s = a.inputStart;
    for (uint8_t i = 0; i < s.view.count; ++i) {
        auto& member = s.members[i];
        auto& mv = s.view.members[i];
        for (const auto& record : a.records) {
            if (record.kind != App::OperationKind::ACTION || record.action.request.kind != ActionKind::STOP ||
                record.address != member.address || record.operationId < s.firstOperationId) continue;
            if (record.operationId > member.seenStopId) {
                member.seenStopId = record.operationId; member.stopTxSeen = false;
                ESS::InputStartEvent e; e.kind = ESS::InputStartEventKind::STOP; e.operationId = s.view.operationId;
                e.stopId = record.operationId;
                sendContextEvent(a, i, e, now);
                mv.stopId = record.operationId;
            }
            if (record.operationId != mv.stopId) continue;
            const auto& c = record.action;
            mv.stopResult = c.state == ActionState::ACTIVE ? "pending" :
                c.state == ActionState::SUCCEEDED && c.completion == ActionCompletion::OBSERVED ? "confirmed" :
                c.execution == ActionExecution::UNKNOWN ? "unknown" : "failed";
            if (!member.stopTxSeen && record.requestId.owner && a.owner.txAccepted(record.requestId)) {
                member.stopTxSeen = true;
                mv.stopServiceDelayUs = now > c.startedUs ? now - c.startedUs : 0;
                if (mv.stopServiceDelayUs > s.view.stopServiceDelayMaxUs) s.view.stopServiceDelayMaxUs = mv.stopServiceDelayUs;
            }
        }
        // A serial start to an armed drive would break attribution; the reservation should refuse it.
        for (const auto& record : a.records)
            if (record.operationId >= s.firstOperationId && record.address == member.address &&
                ((record.kind == App::OperationKind::MOVE && record.move.triggerEvidence.txAccepted) ||
                 (record.kind == App::OperationKind::VELOCITY && record.velocity.triggerEvidence.txAccepted) ||
                 (record.kind == App::OperationKind::HOME && record.home.triggerEvidence.txAccepted))) {
                ESS::InputStartEvent e; e.kind = ESS::InputStartEventKind::DEGRADED; e.operationId = s.view.operationId;
                e.missing = ESS::INPUT_START_MISSING_SERIAL_START;
                sendContextEvent(a, i, e, now);
            }
    }
}
// aux1 edges recorded since arming that the edge ring no longer retains. The
// ring is never drained, so its own `overwritten` counter grows with every edge
// once it is full; that is wrap-around, not lost session evidence (wired bench
// 09: from the 17th two-edge trial after `bench clear` every session turned
// INDETERMINATE). A counter below the base (`bench clear`) loses the session's
// edges as well.
uint32_t aux1SessionLost(const BenchIo::InputView& input, uint32_t edgesBase) {
    if (input.edges < edgesBase) return input.edges + 1;
    const uint32_t since = input.edges - edgesBase;
    return since > BenchIo::EDGE_CAPACITY ? since - static_cast<uint32_t>(BenchIo::EDGE_CAPACITY) : 0;
}
// Source edges as the port reports them, and the ring-overwrite witnesses.
void serviceInputSource(App& a, uint64_t now) {
    auto& s = a.inputStart;
    auto& v = s.view;
    const auto& bench = benchView(a);
    // The debug ring is the application's own; a failed SHOW gives no aux1 or
    // output evidence, so neither a release nor lost edges (audit A2-F6).
    const uint32_t debug = debugOverwrites(a) > s.debugBase ? debugOverwrites(a) - s.debugBase : 0;
    const uint32_t aux1 = bench.ready ? aux1SessionLost(bench.input, s.aux1EdgesBase) : 0;
    if (debug > v.debugOverwrites || aux1 > v.aux1Overwrites) {
        v.debugOverwrites = std::max(debug, v.debugOverwrites); v.aux1Overwrites = std::max(aux1, v.aux1Overwrites);
        if (v.phase == Probe::InputStartPhase::OBSERVING || v.phase == Probe::InputStartPhase::TRIGGERING)
            eventAll(a, ESS::InputStartEventKind::DEGRADED, now, ESS::INPUT_START_MISSING_OVERWRITE);
    }
    if (!bench.ready || !v.triggered || v.source != Probe::InputSourceState::ACTIVE) return;
    const auto& output = bench.outputs[v.output];
    if (output.active) return;
    v.offUs = output.offUs;
    v.source = output.offReason == BenchIo::OffReason::STOP ? Probe::InputSourceState::QUIESCED_BY_STOP :
        output.offReason == BenchIo::OffReason::LEASE || output.offReason == BenchIo::OffReason::LATE ?
        Probe::InputSourceState::HOLD_ELAPSED : output.offReason == BenchIo::OffReason::REQUEST ?
        (s.disarming ? Probe::InputSourceState::QUIESCED_BY_DISARM : Probe::InputSourceState::OFF_REQUESTED) :
        Probe::InputSourceState::PORT_FAILED;
    for (uint8_t i = 0; i < v.count; ++i)
        if (s.members[i].context.state == MotorControlRS::ActionState::ACTIVE)
            ESS::noteInputStartSource(s.members[i].context, v.offUs, false);
}
Probe::Action admitInputRead(App& a, Rtu::RequestId& id, uint8_t* tx, uint8_t address, uint16_t first, uint16_t count, uint64_t now) {
    Rtu::BusRequest request;
    request.wire.length = ESS::buildReadRegisters(address, first, count, tx, 8);
    if (!request.wire.length) return Probe::Action::INVALID;
    request.wire.bytes = tx;
    request.wire.replyLength = ESS::expectedReadRegistersLen(count);
    request.wire.responseTimeoutUs = a.serial.timing.responseTimeoutUs; request.wire.replyGapUs = a.serial.timing.replyGapUs;
    request.wire.deadlineUs = now + REQUEST_US;
    request.expected.address = address; request.expected.target = address; request.expected.targetGeneration = a.bindingGeneration;
    request.expected.function = 3; request.expected.first = first; request.expected.count = count;
    request.validator = Rtu::essValidator();
    return admissionResult(a.owner.admit(request, now, id));
}
// Settle one member sample whose owner result is ready.
void settleSample(App& a, uint8_t i, uint64_t now) {
    auto& s = a.inputStart;
    auto& member = s.members[i];
    const auto* result = a.owner.result(member.sample);
    if (!result) return;
    ESS::InputStartEvent e;
    e.operationId = s.view.operationId; e.sequence = member.sampleSequence; e.requestUs = member.sampleRequestUs;
    const auto& t = result->transport;
    const bool frame = t.reason == Rtu::Reason::FRAME && result->outcome == Rtu::Outcome::SUCCESS;
    e.kind = frame ? ESS::InputStartEventKind::SAMPLE : ESS::InputStartEventKind::LOST;
    if (frame) {
        e.transport.kind = MotorControlRS::ReadEventKind::FRAME;
        copyCompletion(e.transport, *result);
        e.transport.target = member.prerequisites.target;
        if (e.transport.earliestUs < e.requestUs) e.requestUs = e.transport.earliestUs;
    }
    if (member.context.state == MotorControlRS::ActionState::ACTIVE && !ESS::advanceInputStart(member.context, e, now)) {
        e.kind = ESS::InputStartEventKind::LOST; ESS::advanceInputStart(member.context, e, now);
    }
    a.owner.release(member.sample); member.sample = Rtu::RequestId();
}
// Round-robin sampling through the ordinary owner: the most overdue sample first.
void serviceInputSamples(App& a, uint64_t now, bool admit) {
    auto& s = a.inputStart;
    for (uint8_t i = 0; i < s.view.count; ++i) if (s.members[i].sample.owner) settleSample(a, i, now);
    if (a.owner.needsRecovery() || uart.needsRecovery()) {
        // Sampling cannot continue; the observation ends with a transport error.
        if (s.view.phase == Probe::InputStartPhase::ARMED || s.view.phase == Probe::InputStartPhase::OBSERVING)
            eventAll(a, ESS::InputStartEventKind::FAULT, now);
        return;
    }
    int8_t due = -1; uint64_t dueUs = 0;
    for (uint8_t i = 0; i < s.view.count; ++i) {
        auto& member = s.members[i];
        if (member.sample.owner || member.context.state != MotorControlRS::ActionState::ACTIVE) continue;
        ESS::PreparedInputStart work;
        if (!ESS::nextInputStart(member.context, now, work)) continue;
        if (work.kind == ESS::InputStartWork::CONCLUDE) {
            ESS::InputStartEvent e; e.kind = ESS::InputStartEventKind::TIME; e.operationId = s.view.operationId;
            ESS::advanceInputStart(member.context, e, now);
        } else if (work.kind == ESS::InputStartWork::SAMPLE && admit && (due < 0 || work.eligibleUs < dueUs)) {
            due = static_cast<int8_t>(i); dueUs = work.eligibleUs;
        }
    }
    if (due < 0) return;
    auto& member = s.members[due];
    ESS::PreparedInputStart work;
    if (!ESS::nextInputStart(member.context, now, work) || work.kind != ESS::InputStartWork::SAMPLE) return;
    std::memcpy(member.tx, work.bytes, work.length);
    if (admitInputRead(a, member.sample, member.tx, member.address, ESS::Registers::ERROR_CODE,
                       ESS::INPUT_START_SAMPLE_WORDS, now) == Probe::Action::OK) {
        member.sampleSequence = work.sequence; member.sampleRequestUs = now;
    }
}

// -------------------------------------------------------------- the trigger
// Shared line-isolation truth table (prompt 04, test/line_isolation_cases.json)
// for one non-member; armed members keep their armed facts instead.
// A PT or PV member's selectors, their levels and its layout's X3 at the trigger,
// against the arm. Null when unchanged.
const char* selectorRowProblem(const Probe::InputStartRow& row, const Probe::InputStartMemberView& mv) {
    using L = Probe::InputStartLayout;
    for (uint8_t b = 0; b < mv.selectorCount; ++b) {
        const uint8_t t = mv.selectorTerminals[b];
        if (row.io[1 + t] != 14 + b || ((row.io[0] >> t) & 1u)) return "member selector assignment changed since arming";
        if (((row.state[2] >> t) & 1u) != (((mv.record - 1u) >> b) & 1u)) return "PIN levels differ from the armed record";
    }
    const bool deadman = mv.layout == L::PV2_DEADMAN || mv.layout == L::PT2_DEADMAN, mix = mv.layout == L::PV_PT_MIX;
    const bool x3Inverted = (row.io[0] >> 3) & 1u;
    if ((deadman && (row.io[4] != 5 || !x3Inverted)) || (mix && (row.io[4] != 12 || x3Inverted)))
        return "member layout changed since arming";
    return nullptr;
}
// Audit A2-F2 and wired bench 13 F2: a member's mode word and the words its input
// runs, read at the trigger, against the armed facts. D14 ownership excludes
// host writes to a reserved drive, not a drive restart, which reloads stored
// values without host traffic. Null when unchanged.
const char* storedRowProblem(const App& a, const Probe::InputStartRow& row, uint8_t memberIndex) {
    using K = Probe::InputStartKind;
    const auto& s = a.inputStart;
    const auto& mv = s.view.members[memberIndex];
    if ((s.view.kind == K::POSITION || s.view.kind == K::SEGMENT) && row.mode != mv.positionMode)
        return "member position mode changed since arming";
    if (s.view.kind == K::PV && row.mode != s.members[memberIndex].prerequisites.pvTriggerMode)
        return "member PV trigger mode changed since arming";
    uint16_t armed[5] = {};
    std::size_t count = 3;
    if (s.view.kind == K::POSITION || s.view.kind == K::VELOCITY) std::memcpy(armed, mv.stagedWords, sizeof(armed));
    if (s.view.kind == K::PV) std::memcpy(armed, mv.recordWords, sizeof(armed));
    if (s.view.kind == K::POSITION) {
        const auto& member = s.members[memberIndex];
        if (member.triggerStartSpeedWord != member.startSpeedWord) return "member start speed changed since arming";
        count = 5;
    }
    if (s.view.kind == K::SEGMENT) { // Armed order: speed, acceleration, deceleration, pulse pair.
        const uint16_t wire[5] = {mv.recordWords[3], mv.recordWords[4], mv.recordWords[0], mv.recordWords[1], mv.recordWords[2]};
        std::memcpy(armed, wire, sizeof(armed)); count = 5;
    }
    if (std::memcmp(row.stored, armed, count * sizeof(uint16_t)))
        return s.view.kind == K::POSITION ? "member staged words changed since arming" :
               s.view.kind == K::VELOCITY ? "member JOG words changed since arming" : "member record words changed since arming";
    return nullptr;
}
void decideRow(const App& a, Probe::InputStartRow& row, uint8_t terminal, uint64_t now, uint8_t memberIndex) {
    const auto set = [&](const char* name, bool admit, const char* reason) {
        row.row[0] = name[0]; row.row[1] = name[1]; row.row[2] = 0; row.admit = admit; row.reason = reason;
    };
    const uint64_t limit = static_cast<uint64_t>(Probe::INPUT_START_MAX_READ_AGE_MS) * 1000;
    if (!row.ioKnown || !row.stateKnown) { set("L1", false, std::strcmp(row.reason, "silent") ? "unreadable" : "silent"); return; }
    row.ioAgeUs = static_cast<uint32_t>(std::min<uint64_t>(now - std::min(now, row.ioStartedUs), UINT32_MAX));
    row.stateAgeUs = static_cast<uint32_t>(std::min<uint64_t>(now - std::min(now, row.stateStartedUs), UINT32_MAX));
    if (row.member && !row.storedKnown) { set("L1", false, "member stored words not read"); return; }
    row.storedAgeUs = row.member ? static_cast<uint32_t>(std::min<uint64_t>(now - std::min(now, row.storedStartedUs), UINT32_MAX)) : 0;
    if (row.ioAgeUs > limit || row.stateAgeUs > limit || row.storedAgeUs > limit) { set("L1", false, "read older than 1000 ms"); return; }
    for (uint8_t i = 1; i < 5; ++i) if (row.io[i] > 17) { set("L1", false, "input function outside 0..17"); return; }
    if (row.io[0] > 0xF) { set("L1", false, "input polarity bits unknown"); return; }
    if (row.state[0] || (row.state[1] & static_cast<uint16_t>(ESS::MotionStatusBit::ALARM))) { set("L2", false, "alarm"); return; }
    const bool running = (row.state[1] & static_cast<uint16_t>(ESS::MotionStatusBit::RUNNING)) != 0;
    const uint16_t function = row.io[1 + terminal];
    if (row.member) {
        const auto& s = a.inputStart;
        const auto& mv = s.view.members[memberIndex];
        const uint16_t polarity = (row.io[0] >> terminal) & 1u;
        if (running) { set("L4", false, "armed member running"); return; }
        // A stop input the arm read inactive (a held dead-man) must still read inactive.
        const auto& prerequisites = s.members[memberIndex].prerequisites;
        if ((row.state[2] ^ prerequisites.stopInputActiveLow) & prerequisites.stopInputMask & 15u) {
            set("L4", false, "member stop input active"); return;
        }
        if (const char* problem = storedRowProblem(a, row, memberIndex)) { set("L4", false, problem); return; }
        if (s.view.kind == Probe::InputStartKind::VELOCITY || s.view.kind == Probe::InputStartKind::PV) {
            // Velocity or PV member: its function, layout and selector levels, and the read it armed on.
            if (function != mv.function || polarity != mv.polarity) { set("L4", false, "member assignment changed since arming"); return; }
            if (s.view.kind == Probe::InputStartKind::PV)
                if (const char* problem = selectorRowProblem(row, mv)) { set("L4", false, problem); return; }
            if (row.state[1] & static_cast<uint16_t>(ESS::MotionStatusBit::RELEASED)) { set("L4", false, "armed member released"); return; }
            if (!velocityReadWitness(a, mv, s.view.kind, s.view.group)) { set("L4", false, "stored speed read witness ended"); return; }
            set("M", true, "armed member, speed function, stopped, stored speed read current");
            row.row[1] = 0;
            return;
        }
        if (s.view.kind == Probe::InputStartKind::SEGMENT) {
            // PT member: function 12, its selectors and their levels, and the record read it armed on.
            if (function != 12 || polarity != mv.polarity) { set("L4", false, "member assignment changed since arming"); return; }
            if (const char* problem = selectorRowProblem(row, mv)) { set("L4", false, problem); return; }
            if (row.state[1] & static_cast<uint16_t>(ESS::MotionStatusBit::RELEASED)) { set("L4", false, "armed member released"); return; }
            if (!recordWitness(a, mv, s.view.group, ESS::DriverGroup::POSITION_SEGMENT)) { set("L4", false, "record read witness ended"); return; }
            set("M", true, "armed member, function 12, stopped, PIN levels select the armed record");
            row.row[1] = 0;
            return;
        }
        if (function != 7 || polarity != mv.polarity) { set("L4", false, "member assignment changed since arming"); return; }
        if (row.state[1] & static_cast<uint16_t>(ESS::MotionStatusBit::RELEASED)) { set("L4", false, "armed member released"); return; }
        // A matching FC03 cannot extend the original qualification through the interlock reads.
        const auto* member = s.view.group ? groupMember(a, mv.address) : nullptr;
        if (s.view.group && !member) { set("L4", false, "not_a_member"); return; }
        const auto facts = member ? memberFacts(a, *member) : selectedFacts(a);
        if (!moveInputPolicy(facts, now, row.state[2])) {
            set("L4", false, "member input policy"); return;
        }
        if (member) {
            if (const char* problem = memberDispatchProblem(a, *member, s.members[memberIndex].prepared, now, true, false)) {
                set("L4", false, problem); return;
            }
        } else {
            uint16_t minimumRpm = 0;
            if (const char* problem = positionSpeedProblem(facts, now, mv.stagedWords[2], minimumRpm)) {
                set("L4", false, problem); return;
            }
        }
        const bool witness = member ? memberWitnessValid(a, *member, mv.stagedWords) :
            rememberedMoveCurrent(a) && !std::memcmp(a.rememberedMoveWords, mv.stagedWords, sizeof(mv.stagedWords));
        if (!witness) { set("L4", false, "staged words witness ended"); return; }
        set("M", true, "armed member, function 7, stopped, staged words current");
        row.row[1] = 0;
        return;
    }
    if (running) { set("L4", false, "running and not a member"); return; }
    if (function >= 7 && function <= 13) { set("L5", false, "terminal holds a start function 7-13"); return; }
    if (function >= 14 && function <= 17)
        for (uint8_t i = 1; i < 5; ++i)
            if (row.io[i] == 12 || row.io[i] == 13) { set("L6", false, "selector with a 12/13 trigger on the drive"); return; }
    set("L7", true, "no start function on the terminal");
}
int8_t memberIndex(const App& a, uint8_t address) {
    for (uint8_t i = 0; i < a.inputStart.view.count; ++i) if (a.inputStart.members[i].address == address) return static_cast<int8_t>(i);
    return -1;
}
Probe::Action triggerInputStartIn(App& a, uint32_t id, uint8_t output, uint32_t widthMs) {
    auto& s = a.inputStart;
    auto& v = s.view;
    a.inputStartRefusal = Probe::InputStartReply();
    if (!id || id != v.operationId) return refuseInputStart(a, Probe::Action::INVALID, "unknown_session");
    if (v.triggered) return refuseInputStart(a, Probe::Action::UNAVAILABLE, "already_triggered");
    if (v.phase != Probe::InputStartPhase::ARMED) return refuseInputStart(a, Probe::Action::UNAVAILABLE, "not_armed");
    if (output >= BenchIo::OUTPUTS) return refuseInputStart(a, Probe::Action::INVALID, "invalid_output");
    if (!mosfetOutput(output)) return refuseInputStart(a, Probe::Action::INVALID, "relay_output");
    if (!((s.ownedMask >> output) & 1u)) return refuseInputStart(a, Probe::Action::INVALID, "output_not_on_terminal");
    if (widthMs < Probe::INPUT_START_MIN_WIDTH_MS || widthMs > Probe::INPUT_START_MAX_WIDTH_MS)
        return refuseInputStart(a, Probe::Action::INVALID, "width_out_of_range");
    if (!a.options.benchIo || !benchView(a).ready) return refuseInputStart(a, Probe::Action::UNAVAILABLE, "bench_unavailable");
    // A PT or PV trigger runs with its selectors held, a velocity or PV trigger
    // with a held dead-man stop; their outputs are judged at the decision.
    bool ownedOn = false;
    for (uint8_t o = 0; o < BenchIo::OUTPUTS; ++o) ownedOn = ownedOn || (((s.ownedMask >> o) & 1u) && a.benchScratch.outputs[o].active);
    if (heldOutputsAdmitted(v.kind) ? ownedOn : anyOutputActive(a.benchScratch))
        return refuseInputStart(a, Probe::Action::BUSY, "output_already_on");
    if (a.owner.needsRecovery() || uart.needsRecovery()) return refuseInputStart(a, Probe::Action::RECOVERY_REQUIRED, "recovery_required");
    // HW-15: the start the pulse causes is a start like any other. Armed members
    // are reserved, so no enable or alarm clear can begin a wait after the arm;
    // the trigger still checks each member's wait itself before the port call.
    const uint64_t now = uart.sample();
    for (uint8_t i = 0; i < v.count; ++i)
        if (enableSettling(a, s.members[i].address, now))
            return refuseInputStart(a, Probe::Action::BUSY, "enable_settling", s.members[i].address);
    uint8_t pendingAddress = 0;
    if (foreignPending(a, pendingAddress)) {
        v.decided = true; v.admitted = false; v.rowCount = 0; v.decisionAddress = pendingAddress;
        std::memcpy(v.decisionRow, "L4", 3); v.decisionReason = "an accepted operation is still pending";
        return refuseInputStart(a, Probe::Action::BUSY, "operation_pending", pendingAddress);
    }
    // Participants: every drive the board declares connected on the terminal;
    // non-members first, members last, so the pre-edge samples are the newest reads.
    uint8_t list[Probe::INPUT_START_MEMBERS] = {}, count = 0;
    for (uint8_t pass = 0; pass < 2; ++pass)
        for (uint8_t i = 0; i < a.boardWiringCount; ++i) {
            const auto& entry = a.boardWiring[i];
            if (!((entry.connectedInputs >> v.terminal) & 1u)) continue;
            if ((memberIndex(a, entry.address) >= 0) != (pass == 1)) continue;
            if (count == Probe::INPUT_START_MEMBERS) return refuseInputStart(a, Probe::Action::UNAVAILABLE, "too_many_participants");
            list[count++] = entry.address;
        }
    for (uint8_t i = 0; i < v.count; ++i) {
        bool listed = false;
        for (uint8_t j = 0; j < count; ++j) listed = listed || list[j] == s.members[i].address;
        if (!listed) return refuseInputStart(a, Probe::Action::UNAVAILABLE, "member_not_on_line", s.members[i].address);
    }
    // Sort each part by address, as the harness truth table reports them.
    for (uint8_t i = 1; i < count; ++i)
        for (uint8_t j = i; j && (memberIndex(a, list[j - 1]) >= 0) == (memberIndex(a, list[j]) >= 0) && list[j - 1] > list[j]; --j)
            std::swap(list[j - 1], list[j]);
    std::memcpy(s.participants, list, sizeof(list)); s.participantCount = count; s.step = 0;
    s.output = output; s.widthMs = widthMs;
    v.outputKnown = true; v.output = output; v.widthMs = widthMs;
    v.decided = v.admitted = false; v.decisionRow[0] = 0; v.decisionAddress = 0; v.decisionReason = "none";
    v.rowCount = count;
    for (uint8_t i = 0; i < count; ++i) {
        v.rows[i] = Probe::InputStartRow();
        v.rows[i].address = list[i]; v.rows[i].member = memberIndex(a, list[i]) >= 0;
    }
    s.triggerOperationMark = a.nextOperationId;
    v.phase = Probe::InputStartPhase::TRIGGERING;
    return Probe::Action::OK;
}
void refuseTrigger(App& a, const char* row, uint8_t address, const char* reason) {
    auto& v = a.inputStart.view;
    v.decided = true; v.admitted = false; v.decisionAddress = address; v.decisionReason = reason;
    v.decisionRow[0] = row[0]; v.decisionRow[1] = row[1]; v.decisionRow[2] = 0;
    v.phase = Probe::InputStartPhase::ARMED; // Nothing was switched; another trigger may follow.
}
void decideTrigger(App& a, uint64_t now) {
    auto& s = a.inputStart;
    auto& v = s.view;
    // D14 ordering: the reads were the last bus traffic and nothing else is pending.
    uint8_t pendingAddress = 0;
    if (a.nextOperationId != s.triggerOperationMark || a.owner.active() || a.owner.pending()) {
        refuseTrigger(a, "L1", 0, "interlock reads were not the last bus traffic"); return;
    }
    if (foreignPending(a, pendingAddress)) { refuseTrigger(a, "L4", pendingAddress, "an accepted operation is still pending"); return; }
    const auto& bench = benchView(a);
    if (!bench.ready) { refuseTrigger(a, "L1", 0, "bench view unavailable"); return; }
    const bool held = heldOutputsAdmitted(v.kind);
    const bool selectors = v.kind == Probe::InputStartKind::SEGMENT || v.kind == Probe::InputStartKind::PV;
    if (!held && anyOutputActive(bench)) { refuseTrigger(a, "L4", 0, "an output is already on"); return; }
    const uint64_t decision = uart.sample();
    Probe::InputStartRow* refused = nullptr;
    for (uint8_t i = 0; i < v.rowCount; ++i) {
        auto& row = v.rows[i];
        const int8_t index = memberIndex(a, row.address);
        decideRow(a, row, v.terminal, decision, index < 0 ? 0 : static_cast<uint8_t>(index));
        if (index >= 0 && row.ioKnown) { v.members[index].assignmentKnown = true; v.members[index].assignment = row.io[1 + v.terminal]; }
        if (!row.admit && !refused) refused = &row;
    }
    if (refused) { refuseTrigger(a, refused->row, refused->address, refused->reason); return; }
    if (held) if (const char* problem = heldOutputProblem(a, bench)) { refuseTrigger(a, "L4", 0, problem); return; }
    if (selectors) if (const char* hold = selectorHoldProblem(a, bench, s.widthMs)) { refuseTrigger(a, "L4", 0, hold); return; }
    v.decided = v.admitted = true; v.decisionAddress = v.rows[0].address; v.decisionReason = "every participant admitted";
    std::memcpy(v.decisionRow, v.rows[0].row, 3);
    // Before the ON: the isolation witness and the pre-edge sample of each member.
    for (uint8_t i = 0; i < v.rowCount; ++i) {
        const auto& row = v.rows[i];
        const int8_t index = memberIndex(a, row.address);
        if (index < 0) continue;
        ESS::InputStartEvent isolation; isolation.kind = ESS::InputStartEventKind::ISOLATION;
        isolation.operationId = v.operationId; isolation.held = true;
        sendContextEvent(a, static_cast<uint8_t>(index), isolation, now);
        uint8_t frame[19] = {static_cast<uint8_t>(row.address), 3, 14};
        for (uint8_t w = 0; w < 7; ++w) { frame[3 + 2 * w] = static_cast<uint8_t>(row.state[w] >> 8); frame[4 + 2 * w] = static_cast<uint8_t>(row.state[w]); }
        const uint16_t crc = ESS::calcCrc16(frame, 17);
        frame[17] = static_cast<uint8_t>(crc); frame[18] = static_cast<uint8_t>(crc >> 8);
        ESS::InputStartEvent sample; sample.kind = ESS::InputStartEventKind::SAMPLE; sample.operationId = v.operationId;
        sample.preEdge = true; sample.requestUs = row.stateStartedUs;
        sample.transport.kind = MotorControlRS::ReadEventKind::FRAME; sample.transport.target = s.members[index].prerequisites.target;
        sample.transport.frame = frame; sample.transport.length = sizeof(frame); sample.transport.qualified = true;
        sample.transport.earliestUs = sample.transport.latestUs = std::max(row.stateStartedUs, row.stateReplyUs);
        sendContextEvent(a, static_cast<uint8_t>(index), sample, std::max(std::max(now, decision), sample.transport.latestUs));
    }
    // Review A2-F1 (prompt 08 item 3): the pre-edge sample ends a member's context when
    // its position changed or its speed is nonzero since arming; a context that already
    // concluded or expired (also during the interlock reads) cannot be attributed. Any
    // such participant refuses before any port call.
    // A stop recorded since arming ends the start's eligibility: the context refuses
    // an ON after a stop, so the port is never called for it.
    for (uint8_t i = 0; i < v.count; ++i) {
        const auto& context = s.members[i].context;
        if (context.state == MotorControlRS::ActionState::ACTIVE && !context.stopRequested) continue;
        if (context.state == MotorControlRS::ActionState::ACTIVE) {
            refuseTrigger(a, "L4", v.members[i].address, "member stopped since arming"); return;
        }
        refuseTrigger(a, "L4", v.members[i].address,
            context.outcome == ESS::InputStartOutcome::UNATTRIBUTED_MOTION ? "member changed since arming (position or speed)" :
            "member context concluded before the ON");
        return;
    }
    // One ON with the hold; its GPIO-write times become the source edges.
    BenchIo::Request on; on.op = BenchIo::Op::ON; on.output = s.output; on.holdMs = s.widthMs;
    a.benchScratch = BenchIo::View();
    const auto result = a.options.benchIo->apply(on, a.benchScratch);
    const auto& out = a.benchScratch.outputs[s.output];
    v.triggered = true;
    if (result != BenchIo::Result::OK || !a.benchScratch.ready || !out.active) {
        // An uncertain attempt (audit A2-F6): a failed ON need not prove that no
        // edge reached the drives (the ESP32 port drives the line before its
        // timer fails), and a failed ON whose view shows the output on is not a
        // timed pulse. The source stays PORT_FAILED and the session ends with no
        // further ON; the OFF is sent and credited only from a ready view showing
        // the output off. The output going off is no evidence that a drive
        // started by the edge stopped: each member's cached state and position
        // reference expire as after a pulse, so the next admission reads fresh state.
        v.source = Probe::InputSourceState::PORT_FAILED;
        for (uint8_t i = 0; i < v.count; ++i) invalidateMotionObservations(a, s.members[i].address);
        finishInputStart(a, "trigger_port_failed", uart.sample()); return;
    }
    v.source = Probe::InputSourceState::ACTIVE; v.onUs = out.onUs;
    for (uint8_t i = 0; i < v.count; ++i) {
        if (s.members[i].context.state == MotorControlRS::ActionState::ACTIVE)
            ESS::noteInputStartSource(s.members[i].context, v.onUs, true);
        // The input may move the drive outside any host record: its cached state
        // and position reference expire, so the next admission reads fresh state.
        invalidateMotionObservations(a, s.members[i].address);
    }
    for (uint8_t i = 0; i < v.rowCount; ++i) {
        v.rows[i].ioAgeUs = static_cast<uint32_t>(std::min<uint64_t>(v.onUs - std::min(v.onUs, v.rows[i].ioStartedUs), UINT32_MAX));
        v.rows[i].stateAgeUs = static_cast<uint32_t>(std::min<uint64_t>(v.onUs - std::min(v.onUs, v.rows[i].stateStartedUs), UINT32_MAX));
        if (v.rows[i].member)
            v.rows[i].storedAgeUs = static_cast<uint32_t>(std::min<uint64_t>(v.onUs - std::min(v.onUs, v.rows[i].storedStartedUs), UINT32_MAX));
    }
    v.phase = Probe::InputStartPhase::OBSERVING;
}
// One interlock read of the trigger, in two passes. First every member, in row
// order, reads its mode word and the words its input runs (velocity: the words
// only). Then every participant, in row order, reads 0x0040/5 and 0x0006/7.
// Each state read is its row's last, and only later rows' io and state reads
// separate a member's state read (its pre-edge sample) from the ON. Reading the
// stored words row by row put eight reads between drive 1's state read and the
// ON in a three-member group, and its first sample after the ON broke the
// 2 x poll spacing rule (wired bench 09 B1, image c31eb41, 15 December 2026).
enum class TriggerReadKind : uint8_t { MODE, STORED, IO, STATE };
struct TriggerRead {
    uint8_t row = 0;
    int8_t member = -1;
    TriggerReadKind kind = TriggerReadKind::IO;
    uint16_t first = 0, count = 0;
};
// The read at `step`; false past the last.
bool triggerRead(const App& a, uint8_t step, TriggerRead& r) {
    using K = Probe::InputStartKind;
    using R = TriggerReadKind;
    const auto& v = a.inputStart.view;
    const bool velocity = v.kind == K::VELOCITY;
    bool found = false;
    for (uint8_t i = 0; i < v.rowCount && !found; ++i) {
        if (!v.rows[i].member) continue;
        const uint8_t n = velocity ? 1 : 2;
        if (step >= n) { step = static_cast<uint8_t>(step - n); continue; }
        r.row = i; r.kind = velocity || step ? R::STORED : R::MODE; found = true;
    }
    for (uint8_t i = 0; i < v.rowCount && !found; ++i) {
        if (step >= 2) { step = static_cast<uint8_t>(step - 2); continue; }
        r.row = i; r.kind = step ? R::STATE : R::IO; found = true;
    }
    if (!found) return false;
    r.member = memberIndex(a, v.rows[r.row].address);
    const uint8_t record = r.member < 0 ? 1 : v.members[r.member].record;
    switch (r.kind) {
    case R::MODE:
        r.first = v.kind == K::PV ? ESS::Registers::PV_TRIGGER_MODE : ESS::Registers::EXTERNAL_POSITION_MODE; r.count = 1; break;
    case R::STORED:
        r.first = v.kind == K::POSITION ? ESS::Registers::POSITION_START_SPEED :
                  velocity ? ESS::Registers::JOG_SPEED :
                  v.kind == K::SEGMENT ? static_cast<uint16_t>(ESS::Registers::POSITION_SEGMENT_01_PULSES + 6u * (record - 1u)) :
                  static_cast<uint16_t>(ESS::Registers::SPEED_SEGMENT_01_SPEED + 3u * (record - 1u));
        r.count = v.kind == K::POSITION ? 6 : v.kind == K::SEGMENT ? 5 : 3; break;
    case R::IO: r.first = INPUT_IO_FIRST; r.count = INPUT_IO_WORDS; break;
    case R::STATE: r.first = ESS::Registers::ERROR_CODE; r.count = ESS::INPUT_START_SAMPLE_WORDS; break;
    }
    return true;
}
// A disarm can end the session while this read is on the wire. A checked
// contradiction still invalidates readiness, even when no pulse is pending.
bool decodeTriggerRead(App& a, const TriggerRead& read, const Rtu::Completion& result, uint16_t (&words)[7], uint64_t now) {
    const auto& s = a.inputStart;
    const auto address = s.view.rows[read.row].address;
    const auto& t = result.transport;
    std::size_t count = 0;
    if ((read.kind == TriggerReadKind::STORED && read.member < 0) ||
        result.outcome != Rtu::Outcome::SUCCESS || t.reason != Rtu::Reason::FRAME ||
        !ESS::parseRegisters(result.raw, t.rxLength, address, read.count, words, 7, count).isOk() ||
        count != read.count) return false;
    if (read.member >= 0 && s.view.kind == Probe::InputStartKind::POSITION && inputStartCurrent(a)) {
        const auto* member = s.view.group ? groupMember(a, address) : nullptr;
        const auto facts = member ? memberFacts(a, *member) : selectedFacts(a);
        if (read.kind == TriggerReadKind::IO) {
            const auto changed = changedConfigWindow(facts.configuration.raw, read.first, words, count);
            if (changed) invalidateDriverAssumptions(a, address, changed, now);
        } else if (read.kind == TriggerReadKind::STATE) {
            const auto stationary = static_cast<uint16_t>(ESS::MotionStatusBit::IN_POSITION) |
                                    static_cast<uint16_t>(ESS::MotionStatusBit::HOMING_COMPLETE);
            if (words[0] || (words[1] & ~stationary) || words[6] || words[2] != facts.block(ESS::StateBlock::IO).value.rawInputs)
                invalidateObservations(a, address, now);
        }
    }
    if (read.kind == TriggerReadKind::STORED && s.view.kind == Probe::InputStartKind::POSITION) {
        if (words[0] != s.members[read.member].startSpeedWord) contradictPositionStartSpeed(a, address);
        else if (std::memcmp(words + 1, s.view.members[read.member].stagedWords, sizeof(s.view.rows[read.row].stored)))
            invalidatePositionProfile(a, address);
    }
    return true;
}
void serviceInputTrigger(App& a, uint64_t now) {
    using R = TriggerReadKind;
    auto& s = a.inputStart;
    auto& v = s.view;
    for (uint8_t i = 0; i < v.count; ++i) if (s.members[i].sample.owner) return; // Own samples settle first.
    TriggerRead read;
    if (s.triggerRequest.owner) {
        const auto* result = a.owner.result(s.triggerRequest);
        if (!result) return;
        triggerRead(a, s.step, read);
        auto& row = v.rows[read.row];
        uint16_t words[7] = {};
        const auto& t = result->transport;
        const bool ok = decodeTriggerRead(a, read, *result, words, now);
        if (ok && read.kind == R::MODE) row.mode = words[0];
        if (ok && read.kind == R::STORED) {
            if (v.kind == Probe::InputStartKind::POSITION) {
                s.members[read.member].triggerStartSpeedWord = words[0];
                std::memcpy(row.stored, words + 1, sizeof(row.stored));
            } else std::memcpy(row.stored, words, read.count * sizeof(uint16_t));
            row.storedKnown = true;
        }
        if (ok && read.kind == R::IO) { std::memcpy(row.io, words, sizeof(row.io)); row.ioKnown = true; }
        if (ok && read.kind == R::STATE) {
            std::memcpy(row.state, words, sizeof(row.state)); row.stateKnown = true;
            row.stateReplyUs = t.closureQualified ? t.closureLatestUs : now;
        }
        const bool silent = !ok && !t.rxLength;
        a.owner.release(s.triggerRequest); s.triggerRequest = Rtu::RequestId();
        if (ok && read.kind == R::IO && !inputStartCurrent(a)) {
            std::memcpy(row.row, "L4", 3);
            row.reason = "member assignment changed since arming";
            refuseTrigger(a, row.row, row.address, row.reason);
            finishInputStart(a, "invalidated", now);
            return;
        }
        if (!ok) {
            row.reason = silent ? "silent" : "unreadable";
            decideRow(a, row, v.terminal, now, 0);
            refuseTrigger(a, row.row, row.address, row.reason);
            return;
        }
        ++s.step;
    }
    if (!triggerRead(a, s.step, read)) { decideTrigger(a, now); return; }
    auto& row = v.rows[read.row];
    if (a.owner.needsRecovery() || uart.needsRecovery()) { refuseTrigger(a, "L1", row.address, "unreadable"); return; }
    const auto admitted = admitInputRead(a, s.triggerRequest, s.triggerTx, row.address, read.first, read.count, now);
    if (admitted == Probe::Action::QUEUE_FULL || admitted == Probe::Action::RESULTS_FULL) return;
    if (admitted != Probe::Action::OK) { refuseTrigger(a, "L1", row.address, "interlock read not admitted"); return; }
    if (read.kind == R::MODE || (read.kind == R::STORED && v.kind == Probe::InputStartKind::VELOCITY)) row.storedStartedUs = now;
    if (read.kind == R::IO) { row.ioStartedUs = now; row.ioOperationId = s.step + 1u; }
    if (read.kind == R::STATE) { row.stateStartedUs = now; row.stateOperationId = s.step + 1u; }
}
void serviceInputStart(App& a, uint64_t now) {
    auto& s = a.inputStart;
    auto& v = s.view;
    if (v.phase == Probe::InputStartPhase::NONE) return;
    if (v.phase == Probe::InputStartPhase::DONE) {
        settleInputStage(a, now);
        // Drain results of reads still in flight when the session ended.
        for (uint8_t i = 0; i < Probe::INPUT_START_MEMBERS; ++i)
            if (s.members[i].sample.owner && a.owner.result(s.members[i].sample)) {
                a.owner.release(s.members[i].sample); s.members[i].sample = Rtu::RequestId();
            }
        if (s.triggerRequest.owner) {
            const auto* result = a.owner.result(s.triggerRequest);
            if (!result) return;
            TriggerRead read;
            uint16_t words[7] = {};
            if (triggerRead(a, s.step, read)) decodeTriggerRead(a, read, *result, words, now);
            a.owner.release(s.triggerRequest); s.triggerRequest = Rtu::RequestId();
        }
        return;
    }
    uint8_t failedAddress = 0;
    if (!inputStartCurrent(a, &failedAddress)) {
        if (s.stageBegun) cancelPositionStages(a, s.members[s.next].address, now);
        if (v.group && v.kind == Probe::InputStartKind::POSITION && !v.triggered) {
            v.decisionAddress = failedAddress; v.decisionReason = "member_binding";
        }
        finishInputStart(a, "invalidated", now); return;
    }
    if (v.phase == Probe::InputStartPhase::STAGING) { serviceInputStaging(a, now); return; }
    serviceInputSource(a, now);
    serviceInputStops(a, now);
    if (v.phase == Probe::InputStartPhase::TRIGGERING) {
        serviceInputSamples(a, now, false);
        if (v.phase == Probe::InputStartPhase::TRIGGERING) serviceInputTrigger(a, now);
    } else serviceInputSamples(a, now, true);
    copyResults(a);
    bool active = false;
    for (uint8_t i = 0; i < v.count; ++i) active = active || s.members[i].context.state == MotorControlRS::ActionState::ACTIVE;
    if (!active && v.phase != Probe::InputStartPhase::DONE) {
        bool samples = false;
        for (uint8_t i = 0; i < v.count; ++i) samples = samples || s.members[i].sample.owner;
        if (!samples && !s.triggerRequest.owner) finishInputStart(a, "none", now);
    }
}
// Review A2-F10: a disarm during a staging frame ends the session before the frame
// settles. Each member reports the stage session's own execution evidence.
void refreshStageEvidence(App& a) {
    auto& v = a.inputStart.view;
    for (uint8_t i = 0; i < v.count; ++i) {
        auto& mv = v.members[i];
        if (!v.group) {
            if (a.stage.view.operationId && a.stage.view.operationId == mv.stageOperationId) mv.stageExecution = a.stage.view.execution;
        } else if (const auto* m = groupMember(a, a.inputStart.members[i].address)) {
            if (m->stage.view.operationId && m->stage.view.operationId == mv.stageOperationId) mv.stageExecution = m->stage.view.execution;
        }
    }
}
Probe::Action disarmInputStartIn(App& a, uint32_t id) {
    auto& s = a.inputStart;
    a.inputStartRefusal = Probe::InputStartReply();
    if (!id || id != s.view.operationId) return refuseInputStart(a, Probe::Action::INVALID, "unknown_session");
    if (!inputStartActive(a)) return refuseInputStart(a, Probe::Action::ALREADY_TERMINAL, "session_done");
    const uint64_t now = uart.sample();
    if (s.view.phase == Probe::InputStartPhase::STAGING) {
        // Unsent staging never goes out; a frame on the wire settles with its evidence.
        if (!s.view.group) cancelPositionStages(a, s.members[0].address, now);
        else if (auto* m = groupMember(a, s.members[s.next < s.view.count ? s.next : 0].address)) if (m->stage.view.pending) {
            m->stage.view.cancelled = true;
            if (m->stage.request.owner && !a.owner.txAccepted(m->stage.request)) a.owner.cancelUnsent(m->stage.request, now);
        }
    }
    s.disarming = true;
    finishInputStart(a, "disarmed", now);
    refreshStageEvidence(a);
    return Probe::Action::OK;
}
bool releaseInputStart(App& a) {
    auto& s = a.inputStart;
    if (!s.view.operationId || inputStartActive(a) || s.stageBegun || s.triggerRequest.owner) return false;
    for (const auto& member : s.members) if (member.sample.owner) return false;
    s.~InputStartSession(); new (&s) App::InputStartSession();
    return true;
}
// One input-start call (inputStartSession, ProbeApp.h): builds the per-member
// requests (absolute-by from fresh feedback).
Probe::Action inputStartIn(App& a, const Probe::InputStartCommand& c, Probe::InputStartReply& reply) {
    using namespace MotorControlRS;
    Probe::Action result = Probe::Action::OK;
    uint32_t id = 0;
    a.inputStartRefusal = Probe::InputStartReply();
    switch (c.kind) {
    case Probe::InputStartCommandKind::INSPECT:
        if (!c.operationId || c.operationId != a.inputStart.view.operationId)
            result = refuseInputStart(a, Probe::Action::INVALID, "unknown_session");
        else refreshStageEvidence(a);
        break;
    case Probe::InputStartCommandKind::TRIGGER: result = triggerInputStartIn(a, c.operationId, c.output, c.widthMs); id = c.operationId; break;
    case Probe::InputStartCommandKind::DISARM: result = disarmInputStartIn(a, c.operationId); id = c.operationId; break;
    case Probe::InputStartCommandKind::ARM: {
        auto& built = a.inputStart.scratch; // Built in App storage, never on the loop stack.
        built = Probe::InputStartRequest();
        built.kind = c.armKind; built.terminal = c.terminal; built.group = c.group;
        built.mode = c.form == Probe::InputStartArmForm::RELATIVE ? Probe::InputStartMode::RELATIVE : Probe::InputStartMode::ABSOLUTE;
        built.pollMs = c.pollMs; built.windowMs = c.windowMs;
        if (c.armKind == Probe::InputStartKind::SEGMENT || c.armKind == Probe::InputStartKind::VELOCITY ||
            c.armKind == Probe::InputStartKind::PV) {
            // One record for every member: the PIN selectors are one shared state. The
            // stored words come from their own reads (wired bench 14); armVelocityIn
            // refuses a group velocity (8-10) arm.
            built.record = c.record; built.layout = c.layout;
            if (c.group && (!a.group.declared || !a.group.count)) { result = refuseInputStart(a, Probe::Action::UNAVAILABLE, "group_not_declared"); break; }
            if (c.group && a.group.count > Probe::INPUT_START_MEMBERS) { result = refuseInputStart(a, Probe::Action::INVALID, "too_many_members"); break; }
            built.count = c.group ? a.group.count : 1;
            for (uint8_t i = 0; i < built.count; ++i) built.members[i].address = c.group ? a.group.members[i].address : a.axis.target.address;
            result = armInputStartIn(a, built, id); break;
        }
        if (c.armKind != Probe::InputStartKind::POSITION) { result = armInputStartIn(a, built, id); break; }
        if (c.form == Probe::InputStartArmForm::ABSOLUTE && c.group) { result = refuseInputStart(a, Probe::Action::INVALID, "absolute_needs_selected"); break; }
        if (c.group && (!a.group.declared || !a.group.count)) { result = refuseInputStart(a, Probe::Action::UNAVAILABLE, "group_not_declared"); break; }
        built.count = c.group ? static_cast<uint8_t>(std::min<uint8_t>(a.group.count, Probe::INPUT_START_MEMBERS)) : 1;
        if (c.group && a.group.count > Probe::INPUT_START_MEMBERS) { result = refuseInputStart(a, Probe::Action::INVALID, "too_many_members"); break; }
        const uint64_t now = uart.sample();
        for (uint8_t i = 0; result == Probe::Action::OK && i < built.count; ++i) {
            const auto* m = c.group ? &a.group.members[i] : nullptr;
            auto& member = built.members[i];
            member.address = m ? m->address : a.axis.target.address;
            auto& move = member.move;
            move.position.unit = PositionUnit::STEPS; move.position.frame = CoordinateFrame::NATIVE;
            move.position.relative = c.form == Probe::InputStartArmForm::RELATIVE;
            move.position.configurationGeneration = m ? m->axis.generation : a.axis.generation;
            move.speedRpm = c.speedRpm; move.ramp = MoveRamp::VERIFIED_CONFIGURED; move.setup = MoveSetup::WRITE_ALL;
            int64_t target = c.value;
            if (c.form == Probe::InputStartArmForm::ABSOLUTE_BY) {
                const auto& feedback = (m ? m->state : a.stateCache).blocks[static_cast<uint8_t>(ESS::StateBlock::FEEDBACK)];
                int64_t position = 0;
                if (!Probe::fresh(feedback, m ? m->axis.target : a.axis.target, now, a.observationAgeUs()) ||
                    !feedback.value.pairKnown || !signedFeedback(feedback.value.rawPosition, position)) {
                    result = refuseInputStart(a, Probe::Action::UNAVAILABLE, "position_unknown", member.address); break;
                }
                // Checked sum: the console value is any signed 64-bit number (audit A2-F12).
                if ((c.value > 0 && position > INT64_MAX - c.value) || (c.value < 0 && position < INT64_MIN - c.value)) {
                    result = refuseInputStart(a, Probe::Action::INVALID, "target_out_of_range", member.address); break;
                }
                target = position + c.value;
            }
            move.position.value = Rational(target);
        }
        if (result == Probe::Action::OK) result = armInputStartIn(a, built, id);
        break;
    }
    }
    reply = result == Probe::Action::OK ? Probe::InputStartReply() : a.inputStartRefusal;
    if (result == Probe::Action::OK) reply.operationId = id ? id : a.inputStart.view.operationId;
    return result;
}
