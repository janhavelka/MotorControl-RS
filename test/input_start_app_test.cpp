// SPDX-License-Identifier: MIT
// Input-start route (wired bench 08) through the actual cooperative application,
// its console and public API, on a fake bus with simulated ESS drives and a fake
// BenchIo::Port. The simulator's function-7 behaviour (one start per rising
// edge, optional repeats) and its function-12 PT behaviour (the record the
// PIN levels select starts on the trigger edge) belong to this fixture only and
// say nothing about the real bench; prompts 09 and 13 measure that. Both
// platform variants run it.
#include "../examples/probe_cli/ProbeApp.cpp"
#include "fakes/esp32_uart/UsbConsoleFixture.h"
#if MOTORCONTROLRS_TEST_IDF
#include "fakes/esp32_uart/FakeUsb.h"
#include "../examples/probe_idf/main/IdfPlatform.cpp"
#include "../examples/common/BoardPins.h"
#else
#include "../examples/probe_cli/ArduinoPlatform.cpp"
#include "../examples/probe_cli/main.cpp"
#endif
#include "TestCrc.h"
#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {
using namespace MotorControlRS;
using Phase = Probe::InputStartPhase;
using Outcome = ESS::InputStartOutcome;

// ------------------------------------------------------------ fake bench port
const int8_t OUTPUT_TERMINAL[4] = {2, 1, 0, 3}; // relay1 X2, relay2 X1, mosfet1 X0, mosfet2 X3.
struct FakeBench final : BenchIo::Port {
    const int8_t* terminals = OUTPUT_TERMINAL;
    BenchIo::OutputView outputs[BenchIo::OUTPUTS];
    unsigned applies = 0, onCalls = 0, offCalls = 0, quiesces = 0, showCalls = 0;
    bool failOn = false, stuck = false;
    bool failShow = false, failOff = false; // Audit A2-F6: FAILED with a default (not ready) view.
    unsigned failShowFrom = 0; // When nonzero: SHOW calls from this count on fail as failShow does.
    // Audit A2-F6: the ON drives the output (an edge reaches the drives), then
    // returns FAILED with a ready view showing it on, or with a view not ready.
    bool failOnActive = false, failOnUnready = false;
    uint32_t inputEdges = 0, inputOverwritten = 0; // aux1 ring counters (BenchIo::InputView).
    BenchIo::EdgeRing aux;
    bool simulatedAux = false, auxActive = true;
    std::function<void(uint8_t)> rising; // Simulator hook: the drives see an input edge.
    uint64_t now() const { return hardware.time; }
    void view(BenchIo::View& v) const {
        v = BenchIo::View(); v.ready = true; v.nowUs = now();
        for (uint8_t i = 0; i < BenchIo::OUTPUTS; ++i) v.outputs[i] = outputs[i];
        v.input.known = true; v.input.edges = inputEdges; v.input.overwritten = inputOverwritten;
        if (simulatedAux) {
            v.input.active = auxActive;
            aux.copy(v.input);
        }
    }
    void off(uint8_t i, BenchIo::OffReason reason) {
        if (!outputs[i].active || stuck) return;
        outputs[i].active = false; outputs[i].offUs = now(); outputs[i].offReason = reason;
        outputs[i].dueUs = 0;
    }
    BenchIo::Result apply(const BenchIo::Request& r, BenchIo::View& v) override {
        ++applies;
        if (r.op == BenchIo::Op::SHOW) ++showCalls;
        if (r.op == BenchIo::Op::SHOW && failShowFrom && showCalls >= failShowFrom) { v = BenchIo::View(); return BenchIo::Result::FAILED; }
        if ((failShow && r.op == BenchIo::Op::SHOW) || (failOff && r.op == BenchIo::Op::OFF)) {
            if (r.op == BenchIo::Op::OFF) ++offCalls;
            v = BenchIo::View(); return BenchIo::Result::FAILED;
        }
        if (r.op == BenchIo::Op::ON) {
            ++onCalls;
            if (failOn) { view(v); return BenchIo::Result::FAILED; }
            auto& o = outputs[r.output];
            const bool was = o.active;
            o.active = true; o.holdMs = r.holdMs; o.dueUs = now() + r.holdMs * 1000ull;
            if (!was) o.onUs = now();
            o.offReason = BenchIo::OffReason::NONE;
            if (!was) { ++o.ons; if (rising) rising(r.output); }
            if (failOnUnready) { v = BenchIo::View(); return BenchIo::Result::FAILED; }
            if (failOnActive) { view(v); return BenchIo::Result::FAILED; }
        } else if (r.op == BenchIo::Op::OFF) { ++offCalls; off(r.output, BenchIo::OffReason::REQUEST); }
        else if (r.op == BenchIo::Op::OFF_ALL) { ++offCalls; for (uint8_t i = 0; i < BenchIo::OUTPUTS; ++i) off(i, BenchIo::OffReason::REQUEST); }
        else if (r.op == BenchIo::Op::CLEAR_EDGES && simulatedAux) aux.clear();
        view(v);
        return BenchIo::Result::OK;
    }
    void quiesce(BenchIo::OffReason reason) override { ++quiesces; for (uint8_t i = 0; i < BenchIo::OUTPUTS; ++i) off(i, reason); }
    void service(uint64_t at) override {
        for (uint8_t i = 0; i < BenchIo::OUTPUTS; ++i)
            if (outputs[i].active && at >= outputs[i].dueUs) off(i, BenchIo::OffReason::LEASE);
    }
    uint16_t inputs() const {
        uint16_t bits = 0;
        for (uint8_t i = 0; i < BenchIo::OUTPUTS; ++i) if (outputs[i].active) bits |= static_cast<uint16_t>(1u << terminals[i]);
        return bits;
    }
} bench;

// ------------------------------------------------------- simulated ESS drives
struct Drive {
    bool present = true;
    uint16_t regs[0x140] = {};
    uint16_t positionReplyWords = 6; // Allow a valid CRC with the wrong FC03 payload length.
    unsigned runningReads = 0, starts = 0, repeats = 0, restartIn = 0; ///< repeats: further starts while the input stays active.
    int32_t pending = 0;
    uint64_t serialStart = 0;
    uint16_t recordRpm = 0;
    uint64_t silentUntil = 0, homeAt = 0;
    unsigned homePhase = 0, homeFinal = 0;
    int homeDirection = 0;
    bool reversePending = false, seekOrigin = false;
    int32_t serialOrigin = 0;
    bool runForever = false;
    bool ptRepeat = false; ///< repeats restart the PT record while X0 stays active.
    uint8_t lastRecord = 0;
    // Wired bench 14: a speed, JOG or PV run, and whether 0x0008 reports the level after inversion.
    bool velocityRun = false, afterInversion = false;
    uint8_t velocityTerminal = 0;
    int32_t velocityStep = 0;
    int32_t velocityOrigin = 0, velocityRpm = 0;
    uint64_t velocityStart = 0;
};
std::map<uint8_t, Drive> drives;
std::vector<std::vector<uint8_t>> frames;
std::function<uint32_t(const std::vector<uint8_t>&)> replyDelay;
unsigned servedWrites = 0;
using TestCrc::crc;
uint16_t word(const std::vector<uint8_t>& frame, std::size_t at) { return static_cast<uint16_t>(frame[at] << 8 | frame[at + 1]); }
// Pairs follow the drive's 0x0019 word order (1: low word at the lower address).
int32_t pair(const Drive& d, uint16_t first) {
    const uint16_t high = d.regs[0x0019] ? d.regs[first + 1] : d.regs[first], low = d.regs[0x0019] ? d.regs[first] : d.regs[first + 1];
    return static_cast<int32_t>(static_cast<uint32_t>(high) << 16 | low);
}
int32_t position(const Drive& d) { return pair(d, 0x000A); }
void setPosition(Drive& d, int32_t value) {
    const uint16_t high = static_cast<uint16_t>(static_cast<uint32_t>(value) >> 16), low = static_cast<uint16_t>(value);
    d.regs[0x000A] = d.regs[0x0019] ? low : high; d.regs[0x000B] = d.regs[0x0019] ? high : low;
}
void addDrive(uint8_t address) {
    Drive d;
    d.regs[0x0000] = 0x4EEA; d.regs[0x0001] = 0x0029; d.regs[0x0002] = address;
    d.regs[0x0007] = 1;
    d.regs[0x0010] = 0; d.regs[0x0011] = 1000; d.regs[0x0013] = address; d.regs[0x0019] = 0; // Order 1 moves are refused.
    d.regs[0x0040] = 0; d.regs[0x0041] = 1; d.regs[0x0042] = 2; d.regs[0x0043] = 3; d.regs[0x0044] = 0;
    d.regs[0x0100] = 2; d.regs[0x0101] = 4000;
    d.regs[0x0020] = 10; d.regs[0x0021] = 100; d.regs[0x0022] = 100; d.regs[0x0023] = 60;
    setPosition(d, 500);
    drives[address] = d;
}
// Function 7 on the switched terminal starts the staged profile on the rising edge.
void startOn(Drive& d) {
    const int32_t target = pair(d, 0x0024);
    d.pending = d.regs[0x0050] ? target : position(d) + target;
    d.runningReads = 2; ++d.starts;
}
// Function 12 on the switched terminal starts the record the PIN0..PIN3 levels select.
void startPt(Drive& d) {
    const uint16_t inputs = bench.inputs();
    uint8_t record = 1;
    for (uint8_t t = 0; t < 4; ++t) {
        const uint16_t f = d.regs[0x0041 + t];
        if (f >= 14 && f <= 17 && ((inputs >> t) & 1u)) record = static_cast<uint8_t>(record + (1u << (f - 14)));
    }
    const int32_t target = pair(d, static_cast<uint16_t>(0x0060 + 6 * (record - 1)));
    d.pending = d.regs[0x0050] ? target : position(d) + target;
    d.runningReads = 2; ++d.starts; d.lastRecord = record;
    if (bench.simulatedAux) {
        d.runningReads = 0;
        d.serialStart = hardware.time;
        d.serialOrigin = position(d);
        d.recordRpm = d.regs[0x0062 + 6 * (record - 1)];
    }
}
// Functions 8-10 and 13 run while their input is active (13 with 0x0051 = 1:
// until a stop): 9 forward, 10 backward, 8 by the sign of 0x001D, 13 by the
// sign of the selected PV record (simulator only; wired bench 14 measures it).
void startVelocity(Drive& d, uint8_t terminal) {
    const uint16_t function = d.regs[0x0041 + terminal];
    int16_t speed = static_cast<int16_t>(d.regs[0x001D]);
    if (function == 13) {
        const uint16_t inputs = bench.inputs();
        uint8_t record = 1;
        for (uint8_t t = 0; t < 4; ++t) {
            const uint16_t f = d.regs[0x0041 + t];
            if (f >= 14 && f <= 17 && ((inputs >> t) & 1u)) record = static_cast<uint8_t>(record + (1u << (f - 14)));
        }
        speed = static_cast<int16_t>(d.regs[0x00C0 + 3 * (record - 1)]); d.lastRecord = record;
    }
    d.velocityStep = function == 9 ? 10 : function == 10 ? -10 : speed < 0 ? -10 : 10;
    d.velocityOrigin = position(d);
    d.velocityRpm = (d.velocityStep < 0 ? -1 : 1) * std::abs(static_cast<int>(speed));
    d.velocityStart = hardware.time;
    d.velocityRun = true; d.velocityTerminal = terminal; ++d.starts;
}
void progressSerialMove(Drive& d);
void edge(uint8_t output) {
    const auto terminal = static_cast<uint8_t>(bench.terminals[output]);
    for (auto& entry : drives) {
        auto& d = entry.second;
        const uint16_t function = d.regs[0x0041 + terminal];
        if (d.present && function == 7) startOn(d);
        if (bench.simulatedAux && d.present && function == 7) {
            d.runForever = false;
            d.recordRpm = 0;
            d.runningReads = 0;
            d.serialOrigin = position(d);
            d.serialStart = hardware.time;
        }
        const bool towardLimit = (function == 2 && d.pending > d.serialOrigin)
            || (function == 3 && d.pending < d.serialOrigin);
        const bool inputStop = function == 4 || function == 5 || function == 6;
        if (bench.simulatedAux && d.present && d.runForever) {
            const auto rpm = static_cast<int16_t>(d.regs[0x001D]);
            if (inputStop || (function == 2 && rpm > 0) || (function == 3 && rpm < 0)) {
                d.runForever = false;
                d.regs[0x000C] = 0;
            }
        }
        if (bench.simulatedAux && d.present && (inputStop || towardLimit) && d.serialStart) {
            progressSerialMove(d);
            d.serialStart = 0;
            if (position(d) != d.pending) d.regs[7] &= ~1u;
            d.regs[0x000C] = 0;
        }
        if (d.present && function == 12) startPt(d);
        if (d.present && ((function >= 8 && function <= 10) || function == 13)) startVelocity(d, terminal);
    }
}
// The effective level of terminal t: the source, inverted by polarity 1.
bool effectiveLevel(const Drive& d, uint8_t t) { return (((bench.inputs() ^ d.regs[0x0040]) >> t) & 1u) != 0; }
// Constant speed at the simulated fixture's 1000 command counts per turn.
void progressSerialMove(Drive& d) {
    if (!d.serialStart) return;
    const int64_t delta = static_cast<int64_t>(d.pending) - d.serialOrigin;
    const auto rpm = d.recordRpm ? d.recordRpm : d.regs[0x0023];
    const auto travel = (hardware.time - d.serialStart) * rpm / 60000;
    if (travel >= static_cast<uint64_t>(std::abs(delta))) {
        setPosition(d, d.pending);
        d.serialStart = 0;
        d.regs[0x000C] = 0;
    } else {
        const auto sign = delta < 0 ? -1 : 1;
        d.regs[0x000C] = static_cast<uint16_t>(sign * rpm);
        setPosition(d, static_cast<int32_t>(d.serialOrigin + sign * static_cast<int64_t>(travel)));
    }
}
uint16_t finishHome(Drive& d) {
    d.homePhase = 0;
    d.regs[0x0C] = 0;
    const auto offset = pair(d, 0x35);
    const int32_t actual = position(d);
    const int32_t coords[] = {offset, 0, -offset, actual, actual + offset, actual - offset};
    setPosition(d, coords[d.regs[0x30] % 6]);
    return d.regs[7] = 3;
}

// Simulated switch levels drive the search. No contact or index measurement.
uint16_t searchHome(Drive& d) {
    const int method = d.regs[0x31];
    const int family = method > 16 ? method - 16 : method;
    const int rpm = d.homePhase == 1 || d.seekOrigin ? d.regs[0x32] : d.regs[0x33];
    const auto elapsed = static_cast<int64_t>(hardware.time - d.velocityStart);
    const auto travel = elapsed * rpm / 60000;
    setPosition(d, static_cast<int32_t>(d.velocityOrigin + travel * d.homeDirection));
    d.regs[0x0C] = static_cast<uint16_t>(d.homeDirection * rpm);
    if (method == 33 || method == 34) return travel >= 250 ? finishHome(d) : 4;
    if (d.reversePending) {
        // Coast inside the switch window before reversing. This keeps both
        // directions observable even with the owner's asynchronous polls.
        if (travel < 160) return 4;
        d.reversePending = false;
        ++d.homePhase;
        d.homeDirection *= -1;
    } else {
        const bool limit = family <= 2;
        const bool contact = effectiveLevel(d, limit ? (family == 1 ? 2 : 1) : 0);
        const bool atLimit = effectiveLevel(d, d.homeDirection > 0 ? 1 : 2);
        if (!limit && atLimit && family < 7) {
            d.homePhase = 0;
            d.regs[0x0C] = 0;
            return 0;
        }
        if (!limit && atLimit && d.homePhase == 1) {
            // A search that started beyond the origin must return to it.
            d.homeFinal = family == 9 || family == 13 ? 5 : family == 7 || family == 11 ? 3 : 4;
            d.seekOrigin = true;
            d.homePhase = 2;
            d.reversePending = true;
        } else {
            if (contact != (d.homePhase % 2 == 1)) return 4;
            d.seekOrigin = false;
            if (d.homePhase >= d.homeFinal) return finishHome(d);
            d.reversePending = true;
        }
    }
    d.velocityOrigin = position(d);
    d.velocityStart = hardware.time;
    return 4;
}
uint16_t readWord(Drive& d, uint16_t reg) {
    if (reg == 7 && d.homePhase) return searchHome(d);
    if (reg == 7 && d.serialStart) {
        progressSerialMove(d);
        if (d.recordRpm && d.regs[0x44] == 5 && effectiveLevel(d, 3)) {
            d.serialStart = 0;
            d.regs[0x0C] = 0;
        }
        if (d.serialStart) return 4 | (d.regs[7] & 2);
    }
    if (bench.simulatedAux && reg == 7 && d.runForever && d.regs[0x44] == 5 && effectiveLevel(d, 3)) {
        d.runForever = false;
        d.regs[0x0C] = 0;
    }
    if (bench.simulatedAux && reg == 7) {
        for (uint8_t t = 0; t < 4; ++t)
            if (d.regs[0x0041 + t] == 4 && effectiveLevel(d, t)) return 16;
    }
    if (reg == 0x0008)
        return static_cast<uint16_t>((d.afterInversion ? bench.inputs() ^ d.regs[0x0040] : bench.inputs()) | d.regs[0x0008]);
    if (reg == 0x0007 && d.velocityRun) {
        bool stopped = false;
        for (uint8_t t = 0; t < 4; ++t) stopped = stopped || (d.regs[0x0041 + t] == 5 && effectiveLevel(d, t));
        const bool edgePv = d.regs[0x0041 + d.velocityTerminal] == 13 && d.regs[0x0051] == 1;
        if (!stopped && (edgePv || effectiveLevel(d, d.velocityTerminal))) {
            if (bench.simulatedAux) {
                const auto elapsed = static_cast<int64_t>(hardware.time - d.velocityStart);
                setPosition(d, static_cast<int32_t>(d.velocityOrigin + elapsed * d.velocityRpm / 60000));
                d.regs[0x000C] = static_cast<uint16_t>(d.velocityRpm);
                return 4;
            }
            setPosition(d, position(d) + d.velocityStep); d.regs[0x000C] = 60; return 4;
        }
        d.velocityRun = false; d.regs[0x000C] = 0; return 1;
    }
    if (reg == 0x0007 && d.runningReads) { // An active stop input (5) ends a finite move short, halfway (simulator only).
        bool stopped = false;
        for (uint8_t t = 0; t < 4; ++t) stopped = stopped || (d.regs[0x0041 + t] == 5 && effectiveLevel(d, t));
        if (stopped) { setPosition(d, position(d) + (d.pending - position(d)) / 2); d.runningReads = 0; d.repeats = 0; return 1; }
    }
    if (reg == 0x0007 && d.restartIn) { // One stopped report, then the repeated start.
        if (--d.restartIn) return 1;
        if (d.ptRepeat) startPt(d); else startOn(d);
        return 4;
    }
    if (reg == 0x0007 && (d.runningReads || d.runForever)) {
        if (d.runForever && bench.simulatedAux && d.regs[0x0018] == 1 && (d.regs[7] & 2)) {
            const auto rpm = static_cast<int16_t>(d.regs[0x001D]);
            const auto bound = pair(d, rpm > 0 ? 0x0037 : 0x0039);
            const auto next = d.velocityOrigin + static_cast<int64_t>(hardware.time - d.velocityStart) * rpm / 60000;
            if (rpm > 0 ? next < bound : next > bound) {
                setPosition(d, static_cast<int32_t>(next));
                return 6; // HOMED and RUNNING
            }
            setPosition(d, bound);
            d.runForever = false;
            d.regs[0x000C] = 0;
            return d.regs[7] = 2 | (rpm > 0 ? 32 : 64);
        }
        if (d.runForever) {
            if (bench.simulatedAux) {
                const auto rpm = static_cast<int16_t>(d.regs[0x001D]);
                const auto elapsed = static_cast<int64_t>(hardware.time - d.velocityStart);
                const auto ramp = static_cast<int64_t>(d.regs[0x001E]) * 1000;
                const auto travel = elapsed < ramp ? elapsed * elapsed / (2 * ramp) : elapsed - ramp / 2;
                setPosition(d, static_cast<int32_t>(d.velocityOrigin + travel * rpm / 60000));
            }
            return 4;
        }
        if (!--d.runningReads) {
            setPosition(d, d.pending);
            if (d.repeats && (bench.inputs() & (1u << (d.ptRepeat ? 0 : 3)))) { --d.repeats; d.restartIn = 2; }
            return 1;
        }
        return 4;
    }
    return reg < 0x140 ? d.regs[reg] : 0;
}
void writeWord(Drive& d, uint16_t reg, uint16_t value) {
    if (reg >= 0x140) return;
    d.regs[reg] = value;
#if MOTORCONTROLRS_LOAD_FIXTURE
    if (reg == 0x0027 && value == 16 && d.regs[0x31] != 35) {
        const int method = d.regs[0x31];
        const int family = method > 16 ? method - 16 : method;
        d.homePhase = 1;
        d.seekOrigin = false;
        d.homeFinal = family == 4 || family == 6 || family == 10 || family == 14 ? 1 :
                      (family == 8 || family == 12 ? 3 : 2);
        d.reversePending = false;
        d.homeDirection = family == 1 || family == 5 || family == 6 || (family >= 11 && family <= 14)
            || method == 33 ? -1 : 1;
        if (method <= 30 && effectiveLevel(d, family <= 2 ? (family == 1 ? 2 : 1) : 0)) {
            if (family < 9 || family == 11 || family == 12) d.homeDirection *= -1;
            d.homePhase = 2;
            d.homeFinal = family == 4 || family == 6 || family == 8 || family == 9 ||
                          family == 12 || family == 13 ? 3 : 2;
        }
        d.velocityOrigin = position(d);
        d.velocityStart = hardware.time;
        d.regs[7] = 0;
    }
    // Method 35 uses the current point. Only the two fixture choices
    // exercised here have a simulated final coordinate.
    if (reg == 0x0027 && value == 16 && d.regs[0x0031] == 35 &&
        (d.regs[0x0030] == 6 || d.regs[0x0030] == 7)) {
        if (d.regs[7] & 2) {
            d.homeAt = hardware.time + 13000;
            d.regs[7] = 1;
        } else d.regs[7] = 3;
        setPosition(d, d.regs[0x0030] == 6 ? pair(d, 0x0035) : 0);
    }
    if (reg == 0x0027 && value == 2) {
        d.velocityOrigin = position(d);
        d.velocityStart = hardware.time;
        d.runForever = true;
        d.regs[0x000C] = d.regs[0x001D];
    }
    if (reg == 0x0027 && (value & 1)) {
        d.recordRpm = 0;
        d.regs[7] |= 1;
        d.serialOrigin = position(d);
        d.pending = pair(d, 0x0024) + ((value & 4) ? 0 : d.serialOrigin);
        d.serialStart = hardware.time;
    }
    if (reg == 0x0027 && (value & 0x0300)) {
        d.homePhase = 0;
        progressSerialMove(d);
        d.serialStart = 0;
    }
    if (reg == 0x002D && (value == 17 || value == 18)) d.regs[0x0007] = value == 17 ? 16 : 1;
    // Inject the alarm and short no-reply interval for the two threshold
    // stimuli. This models the harness observations, not the motor dynamics.
    const bool alarmTrial = d.regs[0x010A] == 1 && (value == 2 || (value & 1 && d.regs[0x23] == 60));
    if (reg == 0x0027 && (alarmTrial || (value & 1 && d.regs[0x010A] == 8))) {
        d.regs[6] = 5;
        d.regs[7] = 24;
        d.regs[0x0C] = 0;
        d.serialStart = 0;
        d.runForever = false;
        if (d.regs[0x010A] == 1) d.silentUntil = hardware.time + 1300000;
    }
    if (reg == 0x0027 && (value & 0x0300) && d.regs[6] == 5) d.regs[7] = 24;
    if (reg == 0x002D && value == 33 && d.regs[6] == 5) {
        d.regs[6] = 0;
        d.regs[7] = 1;
    }
#endif
    if (reg == 0x0027 && (value & 0x0300)) { d.runningReads = 0; d.runForever = false; d.velocityRun = false; d.regs[0x000C] = 0; } // Stop.
}
// The two first-contact fixtures have one responder and no write path.
enum class ReadFixture { NONE, LC57BK, TL57 };
ReadFixture readFixture = ReadFixture::NONE;
uint16_t fixtureWord(uint16_t reg) {
    if (readFixture == ReadFixture::LC57BK) {
        switch (reg) {
            case 0x0010: return 1000;
            case 0x0013: return 2500;
            case 0x0016: return 500;
            case 0x2401: return 4;
            case 0x2413: return 100;
            case 0x2414: return 50;
            default: return 0;
        }
    }
    switch (reg) {
        case 1: return 0x1234;
        case 2: return 0x0102;
        case 0x10: return 1600;
        default: return 0;
    }
}
void serveBus() {
    if (hardware.writes == servedWrites) return;
    servedWrites = hardware.writes;
    const auto frame = hardware.tx;
    frames.push_back(frame);
    if (frame.size() < 8) return;
    if (readFixture != ReadFixture::NONE && (frame[0] != 2 || frame[1] != 3)) std::abort();
    const auto found = drives.find(frame[0]);
    if (found == drives.end() || !found->second.present) return;
    auto& d = found->second;
    if (hardware.time < d.silentUntil) return;
    const uint16_t first = word(frame, 2);
    std::vector<uint8_t> reply;
    if (frame[1] == 3) {
        const uint16_t count = first == 0x0020 && word(frame, 4) == 6 ? d.positionReplyWords : word(frame, 4);
        reply = {frame[0], 3, static_cast<uint8_t>(count * 2)};
        for (uint16_t i = 0; i < count; ++i) {
            const uint16_t value = readFixture == ReadFixture::NONE
                ? readWord(d, static_cast<uint16_t>(first + i)) : fixtureWord(first + i);
            reply.push_back(static_cast<uint8_t>(value >> 8)); reply.push_back(static_cast<uint8_t>(value));
        }
        reply = crc(reply);
    } else if (frame[1] == 6) { writeWord(d, first, word(frame, 4)); reply = frame; }
    else if (frame[1] == 16) {
        const uint16_t count = word(frame, 4);
        for (uint16_t i = 0; i < count; ++i) writeWord(d, static_cast<uint16_t>(first + i), word(frame, 7 + 2 * i));
        reply = crc(std::vector<uint8_t>(frame.begin(), frame.begin() + 6));
    } else return;
    if (readFixture != ReadFixture::NONE) {
        scheduleReply(std::max(hardware.time, hardware.writeStarted + frame.size() * uint64_t(hardware.txCharacterUs))
                      + 4000, reply, hardware.txCharacterUs);
    } else {
        scheduleReply(std::max(hardware.writeStarted + frame.size() * 87 + 1000, hardware.time + 1000) +
            (replyDelay ? replyDelay(frame) : 0), reply);
    }
}
void step(uint32_t us = 20) {
    advanceHardware(hardware.time + us);
    serviceApplication();
    serveBus();
    if (bench.simulatedAux) {
        for (auto& entry : drives) {
            auto& member = entry.second;
            if (member.homeAt && hardware.time >= member.homeAt) {
                member.homeAt = 0;
                member.regs[7] = 3;
            }
        }
        auto& d = drives.at(4);
        const auto function = d.regs[0x004C];
        // The fake bus sees a serial start when the first TX byte is queued.
        // Allow 5 ms for the frame and simulated output response before Y0.
        const bool running = d.runningReads || (d.serialStart && hardware.time - d.serialStart >= 5000)
            || d.runForever || d.velocityRun || d.homePhase;
        const bool signal = (function == 1 && d.regs[6]) || (function == 2 && running) || (function == 3 && (d.regs[7] & 2))
            || (function == 4 && !running && (d.regs[7] & 1)) || (function == 5 && !(d.regs[7] & 16))
            || (function == 9 && (d.regs[0x004F] & 1));
        const bool asserted = signal != ((d.regs[0x004B] & 1) != 0);
        if (function <= 5 || function == 9) {
            d.regs[9] = static_cast<uint16_t>((d.regs[9] & ~1u) | (asserted ? 1u : 0u));
            if (bench.auxActive == asserted) {
                bench.auxActive = !asserted;
                bench.aux.push(hardware.time, bench.auxActive);
            }
        }
    }
}
void pump(unsigned count = 64) { for (unsigned i = 0; i < count; ++i) step(); }
template <typename Done> void runUntil(Done done, unsigned limit = 600000) {
    for (unsigned i = 0; i < limit && !done(); ++i) step(20);
    assert(done());
}
void fresh(const std::vector<uint8_t>& present = {1, 2, 4, 5}, uint32_t enableWaitMs = ENABLE_WAIT_DEFAULT_MS,
           const int8_t* terminals = OUTPUT_TERMINAL, uint32_t observationMaxAgeMs = 0,
           bool threeDriveFixture = false) {
    if (app) { app->~App(); std::free(app); app = nullptr; }
    uart.~Esp32S3Uart(); new (&uart) Esp32S3Uart;
    resetHardware(); resetUsbConsole(); platformReady = false;
    drives.clear(); frames.clear(); replyDelay = nullptr; servedWrites = 0;
    bench.~FakeBench(); new (&bench) FakeBench(); bench.rising = edge; bench.terminals = terminals;
    for (const auto address : present) addDrive(address);
    ApplicationOptions options;
    if (!threeDriveFixture) options.moveTimeoutMs = 3000;
    options.benchIo = &bench;
    options.enableWaitMs = enableWaitMs; options.observationMaxAgeMs = observationMaxAgeMs;
    options.fixtureWiringSupplied = true; options.fixtureWiringCount = threeDriveFixture ? 3 : 4;
    const FixtureWiringEntry table[4] = {{1, 0xF, 0x0}, {2, 0xF, 0x0}, {4, 0xF, 0x1}, {5, 0xF, 0x0}};
    for (unsigned i = 0; i < options.fixtureWiringCount; ++i) options.fixtureWiring[i] = table[i];
    options.benchOutputTerminalsSupplied = true;
    for (unsigned i = 0; i < 4; ++i) options.benchOutputTerminals[i] = terminals[i];
    assert(beginApplication({Board::kRs485TxPin, Board::kRs485RxPin, Board::kRs485DeRePin,
        Board::kRs485DeReActiveHigh}, Board::kRs485ReceiverDisabledDuringTransmit, options));
    hardware.txCharacterUs = 87;
    assert(uart.startCapture(20, timing().holdUs));
    writeResponseConfirmed = true; // Simulated fixture topology only.
}
void command(const std::string& text) {
    Serial.input = text; Serial.output.clear();
    for (unsigned i = 0; i < 500 && !Serial.input.empty(); ++i) step();
    assert(Serial.input.empty()); pump();
}
bool said(const char* text) { return Serial.output.find(text) != std::string::npos; }
// Idle-only host commands (wiring, useaddr) wait for a gap between the session's samples.
void idleCommand(const std::string& text) {
    for (unsigned i = 0; i < 200; ++i) {
        command(text);
        if (said("\"ok\":true")) return;
        step(3000);
    }
    assert(false);
}
void contains(const char* text) {
    if (!said(text)) { std::fprintf(stderr, "missing %s in:\n%s\n", text, Serial.output.c_str()); assert(false); }
}
uint32_t latest() { return app->latestOperationId; }
void finish(uint32_t id) {
    runUntil([&] { const auto* r = findRecord(*app, id); return !r || terminal(*app, *r); });
    pump(); releaseOperation(id);
}
bool isStart(const std::vector<uint8_t>& f) { return f.size() >= 8 && f[1] == 6 && word(f, 2) == 0x0027 && (word(f, 4) & 1); }
bool isWrite(const std::vector<uint8_t>& f) { return f.size() >= 8 && (f[1] == 6 || f[1] == 16); }
unsigned count(const std::function<bool(const std::vector<uint8_t>&)>& match, std::size_t from = 0) {
    unsigned n = 0;
    for (std::size_t i = from; i < frames.size(); ++i) if (match(frames[i])) ++n;
    return n;
}
// Fresh facts of the selected axis as the guide's sequence: config, DRIVE
// settings (0x0050), motion profile, state, then the FINITE_MOVE record.
void selectedFacts(uint8_t address, uint16_t mode = 0, const char* facts = "triggers-inhibited") {
    if (app->axis.target.address != address) {
        command("@1 useaddr " + std::to_string(address) + "\n"); contains("\"ok\":true");
    }
    auto& drive = drives[address];
    if (drive.runningReads) { setPosition(drive, drive.pending); drive.runningReads = 0; } // An earlier move has ended.
    drive.regs[0x0044] = 7; drive.regs[0x0050] = mode;
    for (const char* line : {"@2 read config\n", "@3 driver read\n", "@4 motion-profile read\n", "@5 read state\n"}) {
        command(line);
        const auto id = latest(); finish(id);
    }
    command("@6 io qualification install " + std::to_string(address) + " x3 7 0 finite-move unknown " + facts + "\n");
}
const Probe::InputStartView& session() { return app->inputStart.view; }
// The session fields every arm kind sets when it commits, checked right after the arm.
void committed(uint32_t id, uint32_t first) {
    const auto& s = app->inputStart;
    assert(s.view.operationId == id && latest() == id && s.firstOperationId == first);
    assert(s.serialGeneration == app->serial.generation && s.bindingGeneration == app->bindingGeneration);
    assert(s.declaration == app->group.declaration && s.ownedMask && !s.disarming && !s.participantCount && !s.step);
    for (uint8_t i = 0; i < BenchIo::OUTPUTS; ++i) assert(s.ownedOns[i] == bench.outputs[i].ons);
    assert(s.aux1EdgesBase == bench.inputEdges && s.debugBase == debugOverwrites(*app));
}
uint32_t arm(const std::string& args) {
    command("@20 arm position " + args + "\n");
    if (!said("\"result\":\"accepted\"")) { std::fprintf(stderr, "arm refused: %s\n", Serial.output.c_str()); assert(false); }
    const auto id = session().operationId;
    committed(id, session().members[0].stageOperationId); // The selected stage's id, or the session's for a group.
    runUntil([] { return session().phase != Phase::STAGING; });
    assert(session().phase == Phase::ARMED);
    return id;
}
void trigger(uint32_t id, const char* output = "mosfet2", uint32_t width = 200) {
    command("@21 arm trigger " + std::to_string(id) + " " + output + " " + std::to_string(width) + "\n");
    contains("\"result\":\"accepted\"");
    runUntil([] { return session().phase != Phase::TRIGGERING; });
}
void done() { runUntil([] { return session().phase == Phase::DONE; }, 2000000); pump(); }
const ESS::InputStartResult& result(uint8_t index = 0) { return session().members[index].result; }
void refusedBeforeTx(const std::string& line, const char* reason) {
    const auto before = frames.size(); const auto ons = bench.onCalls; const auto id = session().operationId;
    command(line);
    if (!said(reason)) { std::fprintf(stderr, "expected %s: %s\n", reason, Serial.output.c_str()); assert(false); }
    contains("\"ok\":false");
    pump(200);
    if (frames.size() != before || bench.onCalls != ons || session().operationId != id) {
        std::fprintf(stderr, "traffic after refusal of %s: %u frames, %u ons, session %u -> %u\n%s\n", line.c_str(),
            static_cast<unsigned>(frames.size() - before), bench.onCalls - ons, static_cast<unsigned>(id),
            static_cast<unsigned>(session().operationId), Serial.output.c_str());
        assert(false);
    }
}

// Review F6: a member DRIVE read that a configuration change overtakes is not
// published as the member's mode (a DRIVE update lands between its steps).
void testStaleMemberModeReadIsNotPublished() {
    fresh();
    uint8_t list[2] = {1, 2}; uint32_t set = 0;
    assert(declareGroup(list, 2, set));
    runUntil([&] { return !groupOperation(*app, set)->result.pending; });
    command("@1 driver read 2\n"); const auto id = latest();
    const auto* r = findRecord(*app, id);
    assert(r && !terminal(*app, *r)); // Still between its steps.
    invalidateMemberConfiguration(*app, 2, nowUs()); // What a DRIVE update's TX does to the member.
    finish(id);
    assert(!groupMember(*app, 2)->modeKnown);
    command("@2 driver read 2\n"); finish(latest()); // A read admitted after the change publishes.
    assert(groupMember(*app, 2)->modeKnown);
}
// Review A2-F1 (prompt 08 item 3): a participant that changed since arming, or
// whose context already concluded, refuses the trigger before any port call.
void testChangedParticipantRefusesTheOn() {
    for (int variant = 0; variant < 3; ++variant) {
        fresh(); selectedFacts(1);
        const auto id = arm(variant == 2 ? "x3 relative 1000 60 window-ms 100" : "x3 relative 1000 60");
        auto& d = drives[1];
        if (variant == 0) setPosition(d, position(d) + 5);   // Position changed since arming.
        if (variant == 1) d.regs[0x000C] = 12;                // Speed without RUNNING.
        if (variant == 2) advanceHardware(hardware.time + 150000); // The armed window has expired.
        const auto ons = bench.onCalls; const auto applies = bench.applies;
        command("@21 arm trigger " + std::to_string(id) + " mosfet2 200\n");
        runUntil([] { return session().phase != Phase::TRIGGERING; });
        const auto& v = session();
        if (bench.onCalls != ons) std::fprintf(stderr, "variant %d: ON sent (%s)\n", variant, v.decisionReason);
        assert(bench.onCalls == ons && !v.triggered && !bench.outputs[3].active);
        assert(!v.admitted && v.decisionReason && std::strlen(v.decisionReason));
        (void)applies;
    }
}
// Wired bench 16 F4: a selected-axis input start stages under the core
// defaults whatever position-limits install is current, wider or narrower.
void testSelectedStageKeepsDefaultPositionLimits() {
    Probe::PositionLimitsCommand install; install.kind = Probe::PositionLimitsCommandKind::SET;
    install.limits.maximumRpm = 3000; install.limits.maximumCommandRate = Probe::POSITION_LIMITS_MAX_RATE;
    install.limits.minimumRampTime = 100; install.caseName[0] = 'w';
    Probe::PositionLimitsView v;
    fresh(); selectedFacts(1);
    assert(installPositionLimits(install, v) && v.source == Probe::PositionLimitsSource::INSTALLED);
    assert(v.maximumRpm == 3000 && v.defaultRpm == 2000); // Subdivision 1000.
    refusedBeforeTx("@20 arm position x3 relative 1000 2500\n", "stage_refused");
    assert(!session().operationId);
    fresh(); selectedFacts(1);
    install.limits.maximumRpm = 30; install.caseName[0] = 'n';
    assert(installPositionLimits(install, v) && v.maximumRpm == 30);
    arm("x3 relative 1000 60"); // Above the 30 rpm install, inside the defaults.
    assert(Probe::samePositionLimits(app->stagePrepared.prerequisites.limits, ESS::PositionLimits()));
    inspectPositionLimits(v); assert(v.source == Probe::PositionLimitsSource::INSTALLED); // Still current, not used.
}
void testSelectedRelativeStartIsAttributed() {
    fresh(); selectedFacts(1);
    const auto before = frames.size();
    const auto id = arm("x3 relative 1000 60");
    // Staged: one FC10 of 0x0021/5 and its FC03 readback; never a start word.
    assert(count([](const std::vector<uint8_t>& f) { return f[1] == 16 && word(f, 2) == 0x0021 && word(f, 4) == 5; }, before) == 1);
    assert(count([](const std::vector<uint8_t>& f) { return f[1] == 3 && word(f, 2) == 0x0021 && word(f, 4) == 5; }, before) == 1);
    assert(!count(isStart));
    assert(session().members[0].staged && session().members[0].expectedDisplacement == 1000);
    // The owned output refuses an ordinary bench on; off always works.
    command("@30 bench on mosfet2 100\n"); contains("\"result\":\"busy\""); assert(!bench.onCalls);
    { // Review F10: the refused ON makes no port call (called directly: no service turn in between).
        BenchIo::Request on; on.op = BenchIo::Op::ON; on.output = 3; on.holdMs = 100; // mosfet2
        BenchIo::View refusedView;
        const auto applies = bench.applies;
        assert(benchIoCommand(app, &on, refusedView) == Probe::Action::BUSY && bench.applies == applies);
    }
    command("@31 bench off mosfet2\n"); contains("\"ok\":true");
    trigger(id);
    const auto& v = session();
    assert(v.phase == Phase::OBSERVING && v.admitted && v.triggered && bench.onCalls == 1);
    assert(v.rowCount == 4 && v.rows[0].address == 2 && v.rows[1].address == 4 && v.rows[2].address == 5 && v.rows[3].address == 1);
    for (unsigned i = 0; i < 3; ++i) assert(!std::strcmp(v.rows[i].row, "L7") && v.rows[i].admit);
    assert(v.rows[3].member && !std::strcmp(v.rows[3].row, "M") && v.rows[3].stateAgeUs < 1000000);
    // The isolation reads were the last traffic before the ON: io then state per drive.
    done();
    const auto& r = result();
    assert(r.outcome == Outcome::ATTRIBUTED && !r.missing && r.positionChange == 1000 && r.positionMatches);
    assert(r.execution == ESS::InputStartExecution::OBSERVED && r.completion == ESS::InputStartCompletion::FINITE_STOPPED);
    assert(r.further == ESS::InputStartFurther::NONE_SEEN && r.changeStartUs <= v.onUs && r.changeEndUs > v.onUs);
    assert(r.spacingCount > 30 && r.spacingMinUs && r.spacingMaxUs <= 2 * 50000u && !r.lateSamples);
    assert(v.source == Probe::InputSourceState::HOLD_ELAPSED && bench.onCalls == 1 && drives[1].starts == 1);
    assert(!count(isStart)); // The drive input started it; the host sent no start.
    command("@40 arm inspect " + std::to_string(id) + "\n");
    contains("\"outcome\":\"attributed\""); contains("\"phase\":\"done\""); contains("\"row\":\"M\"");
    // A second trigger is refused; release frees the session.
    command("@41 arm trigger " + std::to_string(id) + " mosfet2 200\n"); contains("\"ok\":false");
    assert(bench.onCalls == 1 && releaseOperation(id) && !session().operationId);
    std::printf("input_start_app: session %u bytes, App %u bytes, %u contexts of %u bytes\n",
        static_cast<unsigned>(sizeof(App::InputStartSession)), static_cast<unsigned>(sizeof(App)),
        static_cast<unsigned>(Probe::INPUT_START_MEMBERS), static_cast<unsigned>(sizeof(ESS::InputStartContext)));
}
// Standalone 18: inputStartSession is the console route. The same arm sends the
// same frames; the API call writes nothing to the console.
void testApiSessionMatchesConsole() {
    fresh(); selectedFacts(1);
    auto before = frames.size();
    const auto consoleId = arm("x3 relative 1000 60");
    const std::vector<std::vector<uint8_t>> consoleFrames(frames.begin() + before, frames.end());
    command("@22 disarm " + std::to_string(consoleId) + "\n"); contains("\"ok\":true");
    runUntil([] { return session().phase == Phase::DONE; }); pump(); assert(releaseOperation(consoleId));

    fresh(); selectedFacts(1); before = frames.size();
    Probe::InputStartCommand armCommand;
    armCommand.kind = Probe::InputStartCommandKind::ARM; armCommand.armKind = Probe::InputStartKind::POSITION;
    armCommand.form = Probe::InputStartArmForm::RELATIVE; armCommand.terminal = 3;
    armCommand.value = 1000; armCommand.speedRpm = 60;
    Probe::InputStartReply reply; Probe::InputStartView copied;
    Serial.output.clear();
    assert(inputStartSession(armCommand, reply, &copied) && Serial.output.empty());
    const auto id = reply.operationId;
    assert(id && id == session().operationId && copied.operationId == id && copied.phase == Phase::STAGING);
    runUntil([] { return session().phase != Phase::STAGING; });
    assert(session().phase == Phase::ARMED);
    assert(std::vector<std::vector<uint8_t>>(frames.begin() + before, frames.end()) == consoleFrames);
    // A second arm is refused; the session and the copied view stay as they are.
    auto refused = inputStartSession(armCommand, reply, &copied);
    assert(!refused && refused.detail != 0 && std::strcmp(reply.reason, "none") && session().operationId == id);
    assert(copied.operationId == id && copied.phase == Phase::ARMED);
    Probe::InputStartCommand fire; fire.kind = Probe::InputStartCommandKind::TRIGGER;
    fire.operationId = id; fire.output = 3; fire.widthMs = 200; // mosfet2
    assert(inputStartSession(fire, reply) && reply.operationId == id);
    runUntil([] { return session().phase != Phase::TRIGGERING; }); done();
    assert(result().outcome == Outcome::ATTRIBUTED && bench.onCalls == 1 && !count(isStart));
    refused = inputStartSession(fire, reply);
    assert(!refused && bench.onCalls == 1);
    Probe::InputStartCommand look; look.operationId = id + 1;
    refused = inputStartSession(look, reply);
    assert(!refused && refused.detail == static_cast<int32_t>(Probe::Action::INVALID) && !std::strcmp(reply.reason, "unknown_session"));
    look.operationId = id;
    assert(inputStartSession(look, reply, &copied) && copied.phase == Phase::DONE);
    assert(releaseOperation(id) && !session().operationId);
    auto* started = app; app = nullptr;
    refused = inputStartSession(look, reply);
    assert(!refused && refused.detail == static_cast<int32_t>(Probe::Action::UNAVAILABLE) && !std::strcmp(reply.reason, "not_started"));
    app = started;
    std::printf("input_start_app: copied view %u bytes\n", static_cast<unsigned>(sizeof(Probe::InputStartView)));
}
void testArmRefusalsBeforeTx() {
    fresh();
    refusedBeforeTx("@1 arm home x3\n", "home_staging_prompt_12");
    refusedBeforeTx("@1 arm segment x3 relative 1\n", "target_unknown"); // Wired bench 13: delivered, facts first.
    refusedBeforeTx("@1 arm velocity x3\n", "target_unknown"); // Wired bench 14: delivered, facts first.
    refusedBeforeTx("@1 arm pv x0 1 pin3\n", "target_unknown");
    selectedFacts(1);
    drives[1].regs[0x0044] = 0; command("@7 read config\n"); finish(latest());
    refusedBeforeTx("@8 arm position x3 relative 1000 60\n", "function_not_7");
    fresh(); selectedFacts(1, 1);
    refusedBeforeTx("@8 arm position x3 relative 1000 60\n", "position_mode_mismatch");
    fresh(); drives[1].regs[0x0044] = 7;
    for (const char* line : {"@2 read config\n", "@4 motion-profile read\n", "@5 read state\n"}) { command(line); finish(latest()); }
    command("@6 io qualification install 1 x3 7 0 finite-move unknown triggers-inhibited\n");
    refusedBeforeTx("@8 arm position x3 relative 1000 60\n", "position_mode_unknown");
    fresh(); selectedFacts(1, 0, "");
    refusedBeforeTx("@8 arm position x3 relative 1000 60\n", "triggers_inhibited_required");
    fresh(); drives[1].regs[0x0040] = 8; selectedFacts(1, 0, "triggers-inhibited");
    refusedBeforeTx("@8 arm position x3 relative 1000 60\n", "\"reason\":\"");
    fresh(); selectedFacts(1); drives[1].regs[0x0008] = 8; command("@9 read state\n"); finish(latest());
    refusedBeforeTx("@8 arm position x3 relative 1000 60\n", "input_active");
    for (const auto& c : std::vector<std::pair<std::function<void()>, const char*>>{
             {[] { drives[1].regs[0x0006] = 5; }, "alarm"}, {[] { drives[1].regs[0x0007] = 16; }, "released"},
             {[] { drives[1].regs[0x000C] = 7; }, "moving"}}) {
        fresh(); selectedFacts(1); c.first(); command("@9 read state\n"); finish(latest());
        refusedBeforeTx("@8 arm position x3 relative 1000 60\n", c.second);
    }
    // Wired bench 11: an arm needs the soft limits known disabled, and no active limit input.
    fresh(); drives[1].regs[0x0018] = 1; selectedFacts(1);
    refusedBeforeTx("@8 arm position x3 relative 1000 60\n", "soft_limit_state_unknown");
    fresh(); drives[1].regs[0x0042] = 2; drives[1].regs[0x0008] = 2; selectedFacts(1);
    refusedBeforeTx("@8 arm position x3 relative 1000 60\n", "limit_input_active");
    fresh(); selectedFacts(1);
    refusedBeforeTx("@8 arm position x3 relative 1000 60 group\n", "group_not_declared");
    command("@10 bench on mosfet2 5000\n"); contains("\"ok\":true");
    refusedBeforeTx("@8 arm position x3 relative 1000 60\n", "output_active");
}
// The shared pre-checks of every arm kind refuse before any frame and before
// the per-drive facts, in their fixed order (period A review 3a item 1).
void testArmPreflightRefusals() {
    const char* const lines[] = {"@8 arm position x3 relative 1000 60\n", "@8 arm segment x3 relative 1\n",
                                 "@8 arm velocity x3\n", "@8 arm pv x3 1 pin3\n"};
    const auto stateRead = crc({1, 3, 0, 6, 0, 7});
    const auto otherAddress = [&](Probe::InputStartKind kind) { // The console always names the selected axis.
        Probe::InputStartRequest r;
        r.kind = kind; r.terminal = 3; r.record = 1; r.count = 1; r.members[0].address = 2;
        if (kind == Probe::InputStartKind::PV) r.layout = Probe::InputStartLayout::PIN3;
        auto& move = r.members[0].move;
        move.position.unit = PositionUnit::STEPS; move.position.frame = CoordinateFrame::NATIVE; move.position.relative = true;
        move.position.value = Rational(1000); move.speedRpm = 60; move.ramp = MoveRamp::VERIFIED_CONFIGURED;
        const auto before = frames.size(); const auto ons = bench.onCalls; const auto sessionId = session().operationId;
        uint32_t id = 0;
        assert(armInputStartIn(*app, r, id) == Probe::Action::INVALID && !id);
        assert(!std::strcmp(app->inputStartRefusal.reason, "not_selected") && app->inputStartRefusal.address == 2);
        pump(200);
        assert(frames.size() == before);
        assert(bench.onCalls == ons && session().operationId == sessionId);
    };
    const auto refusedWhileArmed = [&](const char* line) {
        const auto before = frames.size(); const auto ons = bench.onCalls; const auto sessionId = session().operationId;
        command(line); contains("\"reason\":\"session_active\""); contains("\"ok\":false"); contains("\"bus_traffic\":false");
        pump(200);
        assert(frames.size() == before);
        assert(bench.onCalls == ons && session().operationId == sessionId && session().phase == Phase::ARMED);
    };
    using Kind = Probe::InputStartKind;
    const Kind kinds[] = {Kind::POSITION, Kind::SEGMENT, Kind::VELOCITY, Kind::PV};
    for (const char* line : lines) {
        // X3 has no bench output; then the fixture table is missing as well (checked first).
        fresh(); selectedFacts(1);
        app->benchOutputTerminals[3] = FIXTURE_OUTPUT_NONE;
        refusedBeforeTx(line, "no_output_for_terminal");
        app->benchOutputTerminals[0] = 3; // Relay1 alone on X3: staged but never triggerable (audit A2-F5).
        refusedBeforeTx(line, "no_mosfet_for_terminal");
        app->fixtureState = FixtureState::ABSENT;
        refusedBeforeTx(line, "fixture_table_unavailable");
        // A read in flight: bus_busy, and the read is the only traffic.
        fresh(); selectedFacts(1);
        const auto before = frames.size(); const auto ons = bench.onCalls;
        Serial.input = "@5 read state\n"; Serial.output.clear();
        runUntil([] { return Serial.input.empty() && (app->owner.active() || app->owner.pending()); });
        const auto read = latest();
        command(line); contains("\"reason\":\"bus_busy\""); contains("\"ok\":false");
        finish(read);
        assert(frames.size() == before + 1 && frames.back() == stateRead);
        assert(bench.onCalls == ons && !session().operationId);
    }
    // An armed session refuses a second arm of any kind, also with the fixture
    // table missing; a request for another address refuses before that.
    fresh(); selectedFacts(1);
    // Keep refusals between scheduled samples. Even an identical extra FC03 must fail.
    const auto armed = arm("x3 relative 1000 60 poll-ms 500");
    const auto& member = app->inputStart.members[0];
    const auto& c = member.context;
    runUntil([&] { return c.samples == 1 && !member.sample.owner; });
    assert(frames.back() == stateRead);
    auto sample = frames.size();
    auto due = c.last.requestUs + 500000;
    const auto nextSample = [&] {
        assert(hardware.time < due && frames.size() == sample);
        const auto n = c.samples;
        runUntil([&] { return c.samples > n && !member.sample.owner; });
        assert(c.last.requestUs >= due && frames.size() == sample + 1 && frames.back() == stateRead);
        sample = frames.size();
        due = c.last.requestUs + 500000;
    };
    for (const char* line : lines) { refusedWhileArmed(line); nextSample(); }
    app->fixtureState = FixtureState::ABSENT;
    refusedWhileArmed(lines[0]); nextSample();
    for (const auto kind : kinds) { otherAddress(kind); nextSample(); }
    assert(session().operationId == armed && session().phase == Phase::ARMED);
    fresh();
    for (const auto kind : kinds) otherAddress(kind);
}
void testTriggerRefusals() {
    fresh(); selectedFacts(1);
    command("@20 arm position x3 relative 1000 60\n"); contains("\"result\":\"accepted\"");
    const auto id = session().operationId;
    command("@21 arm trigger " + std::to_string(id) + " mosfet2 200\n"); // Still staging: its own readback continues.
    contains("not_armed"); assert(!bench.onCalls);
    runUntil([] { return session().phase == Phase::ARMED; });
    const auto sid = std::to_string(id);
    for (const auto& c : std::vector<std::pair<std::string, const char*>>{
             {sid + " mosfet2 19", "width_out_of_range"}, {sid + " mosfet2 5001", "width_out_of_range"},
             {sid + " relay1 200", "relay_output"}, {sid + " mosfet1 200", "output_not_on_terminal"},
             {"99 mosfet2 200", "unknown_session"}}) {
        const auto before = bench.onCalls;
        command("@22 arm trigger " + c.first + "\n");
        if (!said(c.second)) { std::fprintf(stderr, "expected %s: %s\n", c.second, Serial.output.c_str()); assert(false); }
        assert(bench.onCalls == before && session().phase == Phase::ARMED);
    }
    for (const char* bad : {"@23 arm trigger\n", "@23 arm trigger 1 mosfet2\n", "@23 arm trigger 1 mosfet2 200 9\n",
                            "@23 arm position x4 relative 1 60\n", "@23 arm position x3 sideways 1 60\n",
                            "@23 arm position x3 relative 1 60 group group\n", "@23 arm position x3 relative 1 60 poll-ms 19\n",
                            "@23 arm position x3 relative 1 60 poll-ms 50 poll-ms 50\n", "@23 arm position x3 absolute 1 60 group\n",
                            "@23 arm position x3 relative 1 0\n", "@23 arm position x3 relative 1 60 extra\n", "@23 disarm\n",
                            "@23 disarm 1 2\n", "@23 arm inspect\n", "@23 arm\n"}) {
        command(bad); contains("invalid_arguments");
    }
    // A3 and A3n sampled a few widths on drive 4. Keep the owner minimum.
    static_assert(Probe::INPUT_START_MIN_WIDTH_MS == 20, "owner minimum start pulse");
    trigger(id, "mosfet2", Probe::INPUT_START_MIN_WIDTH_MS);
    assert(bench.outputs[3].holdMs == Probe::INPUT_START_MIN_WIDTH_MS);
    command("@24 arm trigger " + sid + " mosfet2 200\n"); contains("already_triggered");
    assert(bench.onCalls == 1);
    done();
}
void testStartsAwayFromLimits() {
    for (uint8_t address : {1, 2, 4}) for (bool positive : {true, false}) {
        const std::string move = positive ? "x3 relative -500 60" : "x3 relative 500 60";
        // S4 reported HOMED without IN_POSITION. Check both stationary forms.
        for (uint16_t homed : {2, 3}) {
            const uint16_t flagged = homed | (positive ? 32 : 64);
            fresh();
            drives[address].regs[0x0018] = 1;
            drives[address].regs[0x0007] = flagged;
            selectedFacts(address);
            refusedBeforeTx("@8 arm position " + move + "\n", "soft_limit_state_unknown");

            // A flag first seen in the trigger reads must end observation before ON.
            fresh(); drives[address].regs[0x0007] = homed; selectedFacts(address);
            const auto id = arm(move);
            drives[address].regs[0x0007] = flagged;
            const auto before = frames.size();
            trigger(id);
            assert(!session().triggered && !bench.onCalls && !count(isWrite, before));
            assert(result().outcome == Outcome::DRIVE_FAULT);
        }

        // L5b has two guards. Hold the shared relay before arm, then after a clean arm.
        for (bool heldAtArm : {true, false}) {
            fresh();
            for (auto peer : {1, 2, 4}) {
                drives[peer].regs[0x0042] = 2;
                drives[peer].regs[0x0043] = 3;
            }
            uint32_t id = 0;
            if (!heldAtArm) { selectedFacts(address); id = arm(move); }
            command(positive ? "@7 bench on relay2 3000\n" : "@7 bench on relay1 3000\n");
            contains("\"ok\":true");
            if (heldAtArm) {
                selectedFacts(address);
                refusedBeforeTx("@8 arm position " + move + "\n", "limit_input_active");
            } else {
                const auto before = frames.size();
                command("@9 arm trigger " + std::to_string(id) + " mosfet2 50\n");
                contains("output_already_on");
                assert(!session().triggered && !count(isWrite, before));
            }
            assert(bench.onCalls == 1 && !bench.outputs[3].active && !drives[address].starts);
        }
    }
}
// ------------------------------------------- shared line-isolation truth table
struct Json {
    enum Kind { NUL, BOOL, NUM, STR, ARR, OBJ } kind = NUL;
    bool b = false; double n = 0; std::string s;
    std::vector<Json> a; std::map<std::string, Json> o;
    const Json& operator[](const std::string& key) const { static const Json none; auto f = o.find(key); return f == o.end() ? none : f->second; }
};
struct Parser {
    const std::string& t; std::size_t i = 0;
    explicit Parser(const std::string& text) : t(text) {}
    void ws() { while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i; }
    Json value() {
        ws(); Json v;
        if (t[i] == '{') {
            v.kind = Json::OBJ; ++i; ws();
            if (t[i] == '}') { ++i; return v; }
            for (;;) { ws(); const auto key = value().s; ws(); assert(t[i] == ':'); ++i; v.o[key] = value(); ws(); if (t[i++] == '}') break; }
        } else if (t[i] == '[') {
            v.kind = Json::ARR; ++i; ws();
            if (t[i] == ']') { ++i; return v; }
            for (;;) { v.a.push_back(value()); ws(); if (t[i++] == ']') break; }
        } else if (t[i] == '"') {
            v.kind = Json::STR; ++i;
            while (t[i] != '"') { if (t[i] == '\\') ++i; v.s += t[i++]; }
            ++i;
        } else if (!t.compare(i, 4, "true")) { v.kind = Json::BOOL; v.b = true; i += 4; }
        else if (!t.compare(i, 5, "false")) { v.kind = Json::BOOL; i += 5; }
        else if (!t.compare(i, 4, "null")) i += 4;
        else { v.kind = Json::NUM; std::size_t used = 0; v.n = std::stod(t.substr(i), &used); i += used; }
        return v;
    }
};
Json loadCases() {
    std::ifstream in(MOTORCONTROLRS_LINE_ISOLATION_CASES);
    assert(in && "test/line_isolation_cases.json");
    std::stringstream text; text << in.rdbuf();
    const std::string body = text.str();
    Parser parser(body);
    return parser.value();
}
void applyCaseDrive(uint8_t address, const Json& d) {
    auto& drive = drives[address];
    if (d["silent"].b) { drive.present = false; return; }
    const auto& io = d["io"].a;
    for (unsigned i = 0; i < 9 && i < io.size(); ++i) drive.regs[0x0040 + i] = static_cast<uint16_t>(io[i].n);
    if (d["running"].b) drive.runForever = true;
    if (d["raw_alarm"].kind == Json::NUM) drive.regs[0x0006] = static_cast<uint16_t>(d["raw_alarm"].n);
    if (d["alarm_flag"].b) drive.regs[0x0007] |= 8;
}
// The member is drive 5 on the same line; drives 1, 2 and 4 carry the case words.
void testLineIsolationTruthTable() {
    const Json cases = loadCases();
    assert(cases["terminal"].s == "x3" && cases["output"].s == "mosfet2" && cases["max_age_ms"].n == 1000);
    unsigned run = 0;
    for (const auto& c : cases["cases"].a) {
        if (c["harness_only"].b) continue;
        const std::string id = c["id"].s;
        const auto& expect = c["expect"];
        fresh(); selectedFacts(5);
        const auto session_id = arm("x3 relative 1000 60");
        for (const auto& entry : c["drives"].o) applyCaseDrive(static_cast<uint8_t>(std::stoi(entry.first)), entry.second);
        if (id == "LI07") {
            // The firmware reads in address order, so its oldest reads are the first
            // drive's. The age backstop is checked through the same decision with
            // the case's age, then end to end below (testReadAgeBackstop).
            Probe::InputStartRow row; row.address = 2; row.ioKnown = row.stateKnown = true;
            row.io[0] = 0; row.io[1] = 1; row.io[2] = 2; row.io[3] = 3; row.io[4] = 0; row.state[1] = 1;
            row.ioStartedUs = row.stateStartedUs = 10000000;
            decideRow(*app, row, 3, 10000000 + 1200000, 0);
            assert(!row.admit && !std::strcmp(row.row, expect["row"].s.c_str()));
            row.ioStartedUs = row.stateStartedUs = 10000000 + 300000;
            decideRow(*app, row, 3, 10000000 + 1200000, 0);
            assert(row.admit && !std::strcmp(row.row, "L7"));
            ++run; continue;
        }
        if (!c["pending"].a.empty()) {
            // An accepted operation on drive 1 still pending when the trigger runs.
            uint32_t pending = 0;
            assert(typedRead(app, 0, 1, ESS::ReadKind::STATE, pending) == Probe::Action::OK);
            const auto result = triggerInputStartIn(*app, session_id, 3, 200);
            assert(result == Probe::Action::BUSY && !std::strcmp(session().decisionRow, expect["row"].s.c_str()));
            assert(session().decisionAddress == static_cast<uint8_t>(expect["address"].n) && !bench.onCalls);
            ++run; continue;
        }
        trigger(session_id);
        const bool admit = expect["decision"].s == "admit";
        if (admit != session().admitted || std::strcmp(session().decisionRow, expect["row"].s.c_str()) ||
            session().decisionAddress != static_cast<uint8_t>(expect["address"].n)) {
            std::fprintf(stderr, "%s: firmware %s %s %u (%s), table %s %s %u\n", id.c_str(), session().admitted ? "admit" : "refuse",
                session().decisionRow, session().decisionAddress, session().decisionReason, expect["decision"].s.c_str(),
                expect["row"].s.c_str(), static_cast<unsigned>(expect["address"].n));
            assert(false);
        }
        assert(bench.onCalls == (admit ? 1u : 0u));
        if (!admit) assert(session().phase == Phase::ARMED || session().phase == Phase::DONE);
        ++run;
    }
    assert(run == 10); // LI01-LI09 and LI14.
}
void testReadAgeBackstop() {
    fresh(); selectedFacts(5);
    const auto id = arm("x3 relative 1000 60");
    // Slow isolation replies: the first drive's reads are over 1000 ms old at the decision.
    replyDelay = [](const std::vector<uint8_t>& f) -> uint32_t { return f[1] == 3 && (word(f, 2) == 0x0040 || word(f, 4) == 7) ? 190000u : 0u; };
    trigger(id);
    assert(!session().admitted && !std::strcmp(session().decisionRow, "L1") && session().decisionAddress == 1 && !bench.onCalls);
}
void testStopOfInputStartedMotion() {
    fresh(); selectedFacts(1);
    const auto id = arm("x3 relative 1000 60");
    trigger(id, "mosfet2", 3000); // Held level.
    drives[1].runForever = true;
    runUntil([] { return result().runningObserved; });
    command("@50 stop fast\n"); contains("\"result\":\"accepted\"");
    const auto stopId = latest();
    // The stop quiesced the held output before its admission; no second ON follows.
    assert(!bench.outputs[3].active && bench.outputs[3].offReason == BenchIo::OffReason::STOP && bench.onCalls == 1);
    runUntil([] { return session().source == Probe::InputSourceState::QUIESCED_BY_STOP; });
    done();
    assert(result().outcome == Outcome::STOPPED && result().stopId == stopId && result().stoppedAfterStop);
    assert(session().members[0].stopId == stopId && !std::strcmp(session().members[0].stopResult, "confirmed"));
    assert(bench.onCalls == 1 && drives[1].regs[0x0044] == 7); // Assignment unchanged: removal stays explicit.
}
// Review A2-F8: a stop recorded while armed ends the start's eligibility. The
// trigger is refused before any port call, and the context ends STOPPED with
// the start never evaluated instead of running to its deadline.
void testStopWhileArmedRefusesTheOn() {
    fresh(); selectedFacts(1);
    const auto id = arm("x3 relative 1000 60");
    command("@50 stop normal\n"); contains("\"result\":\"accepted\"");
    const auto stopId = latest();
    runUntil([] { return !std::strcmp(session().members[0].stopResult, "confirmed"); });
    command("@21 arm trigger " + std::to_string(id) + " mosfet2 200\n"); contains("\"result\":\"accepted\"");
    runUntil([] { return session().phase != Phase::TRIGGERING; });
    assert(!session().admitted && !std::strcmp(session().decisionReason, "member stopped since arming"));
    assert(!bench.onCalls && !count(isStart));
    done();
    assert(result().outcome == Outcome::STOPPED && result().stopId == stopId && result().stoppedAfterStop);
    assert(result().start == ESS::InputStartEvidence::NOT_EVALUATED && !result().sourceCommanded);
    assert((result().missing & ESS::INPUT_START_MISSING_SOURCE_EDGE) && !bench.onCalls);
}
// Review A2-F10: a disarm while the staging frame is on the wire reports the stage
// session's own execution evidence, not NOT_TRANSMITTED.
void testDisarmDuringStagingReportsTheStageEvidence() {
    fresh(); selectedFacts(1);
    const auto before = frames.size();
    command("@20 arm position x3 relative 1000 60\n"); contains("\"result\":\"accepted\"");
    const auto id = session().operationId;
    runUntil([&] { return count([](const std::vector<uint8_t>& f) { return f[1] == 16 && word(f, 2) == 0x0021; }, before) == 1; });
    command("@60 disarm " + std::to_string(id) + "\n"); contains("\"ok\":true");
    pump(4000);
    command("@61 arm inspect " + std::to_string(id) + "\n");
    const auto execution = session().members[0].stageExecution;
    if (execution == MotorControlRS::ActionExecution::NOT_TRANSMITTED) std::fprintf(stderr, "stage execution not reported\n");
    assert(execution != MotorControlRS::ActionExecution::NOT_TRANSMITTED && execution == app->stage.view.execution);
    assert(!bench.onCalls && releaseOperation(id));
}
void testDisarmAndStuckPort() {
    fresh(); selectedFacts(1);
    auto id = arm("x3 relative 1000 60");
    command("@60 disarm " + std::to_string(id) + "\n"); contains("\"ok\":true");
    assert(session().phase == Phase::DONE && !std::strcmp(session().error, "disarmed") && !bench.onCalls);
    assert(result().outcome == Outcome::CANCELLED && drives[1].regs[0x0044] == 7);
    assert(releaseOperation(id));
    // Disarm during a held pulse turns the output off; it sends no stop.
    id = arm("x3 relative 1000 60");
    trigger(id, "mosfet2", 3000);
    const auto writes = count(isWrite);
    command("@61 disarm " + std::to_string(id) + "\n");
    assert(!bench.outputs[3].active && session().source == Probe::InputSourceState::QUIESCED_BY_DISARM);
    pump(2000); assert(count(isWrite) == writes);
    assert(releaseOperation(id));
    // A port that cannot quiesce: the result keeps the source active, never prevention.
    refusedBeforeTx("@63 arm position x3 relative 1000 60\n", "state_stale"); // The ON expired the cached state.
    selectedFacts(1);
    id = arm("x3 relative 1000 60");
    trigger(id, "mosfet2", 3000);
    bench.stuck = true;
    command("@62 disarm " + std::to_string(id) + "\n");
    if (!(bench.outputs[3].active && session().source == Probe::InputSourceState::ACTIVE && result().sourceActive))
        std::fprintf(stderr, "stuck: active %d source %s result.sourceActive %d phase %s\n%s\n", bench.outputs[3].active,
            Probe::inputSourceName(session().source), result().sourceActive, Probe::inputStartPhaseName(session().phase), Serial.output.c_str());
    assert(bench.outputs[3].active && session().source == Probe::InputSourceState::ACTIVE && result().sourceActive);
    bench.stuck = false;
}
// Audit A2-F6: a failed port call is never evidence of OFF, and a failed ON
// expires the members' cached state like a pulse.
void testPortFailures() {
    fresh(); selectedFacts(1);
    // A failed ON with the output reported off ends the session; the next arm needs fresh state.
    auto id = arm("x3 relative 1000 60");
    bench.failOn = true;
    trigger(id);
    bench.failOn = false;
    assert(session().phase == Phase::DONE && !std::strcmp(session().error, "trigger_port_failed"));
    assert(session().source == Probe::InputSourceState::PORT_FAILED && bench.onCalls == 1 && !drives[1].starts);
    assert(releaseOperation(id));
    refusedBeforeTx("@64 arm position x3 relative 1000 60\n", "state_stale");
    // A failed OFF (no view) during a held pulse is not a quiesce; the hold timer ends the pulse.
    selectedFacts(1);
    id = arm("x3 relative 1000 60");
    trigger(id, "mosfet2", 3000);
    bench.failOff = true; auto offs = bench.offCalls;
    command("@65 disarm " + std::to_string(id) + "\n");
    bench.failOff = false;
    assert(bench.offCalls == offs + 1 && bench.outputs[3].active);
    assert(session().source == Probe::InputSourceState::ACTIVE && result().sourceActive);
    runUntil([] { return !bench.outputs[3].active; }, 5000000);
    assert(releaseOperation(id));
    // A failed SHOW: the OFF is still sent and credited from its own view; the
    // source service records no release from the failed view.
    refusedBeforeTx("@66 arm position x3 relative 1000 60\n", "state_stale");
    selectedFacts(1);
    id = arm("x3 relative 1000 60");
    trigger(id, "mosfet2", 3000);
    bench.failShow = true;
    pump(200);
    assert(session().source == Probe::InputSourceState::ACTIVE && bench.outputs[3].active);
    offs = bench.offCalls;
    command("@67 disarm " + std::to_string(id) + "\n");
    bench.failShow = false;
    assert(bench.offCalls > offs && !bench.outputs[3].active);
    assert(session().source == Probe::InputSourceState::QUIESCED_BY_DISARM);
    assert(releaseOperation(id));
}
void testInvalidation() {
    fresh(); selectedFacts(1);
    auto id = arm("x3 relative 1000 60");
    // A settings write to the armed drive is refused by the reservation, with no frame.
    const auto before = frames.size();
    command("@70 io set x3 0\n"); contains("\"ok\":false"); pump(200);
    assert(count(isWrite, before) == 0 && session().phase == Phase::ARMED);
    idleCommand("@71 wiring x3 unknown\n"); // A host wiring change ends the session.
    runUntil([] { return session().phase == Phase::DONE; });
    assert(!std::strcmp(session().error, "invalidated") && result().outcome == Outcome::CANCELLED);
    assert(releaseOperation(id));
    command("@72 wiring x3 connected\n");
    selectedFacts(1);
    id = arm("x3 relative 1000 60");
    idleCommand("@73 useaddr 2\n");
    runUntil([] { return session().phase == Phase::DONE; });
    assert(result().outcome == Outcome::CANCELLED && !bench.onCalls);
}
void testStagingEdgeFailsArm() {
    fresh(); selectedFacts(1);
    command("@80 arm position x3 relative 1000 60\n"); contains("\"result\":\"accepted\"");
    // An ON of the owned output that bypasses the console during staging.
    BenchIo::Request on; on.op = BenchIo::Op::ON; on.output = 3; on.holdMs = 50; BenchIo::View v;
    bench.apply(on, v);
    runUntil([] { return session().phase == Phase::DONE; });
    assert(!std::strcmp(session().error, "trigger_during_staging") && !bench.outputs[3].active);
}
void testSecondStartAndUnattributedMotion() {
    fresh(); selectedFacts(1);
    auto id = arm("x3 relative 1000 60");
    drives[1].repeats = 1; // A second run while the level is held.
    trigger(id, "mosfet2", 1500);
    done();
    assert(result().outcome == Outcome::SECOND_START && result().further == ESS::InputStartFurther::SEEN);
    assert(!bench.outputs[3].active && bench.onCalls == 1); // Quiesced at the end; never retriggered.
    assert(releaseOperation(id));
    selectedFacts(1);
    id = arm("x3 relative 1000 60");
    startOn(drives[1]); // Motion before any edge.
    done();
    assert(result().outcome == Outcome::UNATTRIBUTED_MOTION && bench.onCalls == 1); // No ON for this session.
}
void testDeadlineWithoutTrigger() {
    fresh(); selectedFacts(1);
    arm("x3 relative 1000 60 window-ms 300");
    done();
    assert(result().outcome == Outcome::DEADLINE && !bench.onCalls && !count(isStart));
}
void testSampleClosingAfterDeadline() {
    fresh(); selectedFacts(1);
    bench.rising = nullptr; // No response to the edge until the final read.
    const auto id = arm("x3 relative 1000 60 window-ms 500");
    trigger(id);
    const auto& member = app->inputStart.members[0];
    const auto& c = member.context;
    runUntil([&] { return c.sampledAfterEdge && !member.sample.owner; });
    const auto before = frames.size();
    const auto last = c.last.requestUs;
    // The owner admits the sample in time. Its RTU reply cannot close in 1 ms.
    drives[1].runForever = true;
    assert(c.windowEndUs > hardware.time + c.options.pollIntervalUs + 1000);
    step(static_cast<uint32_t>(c.windowEndUs - hardware.time - 1000));
    assert(member.sample.owner && member.sampleRequestUs < c.windowEndUs);
    done();
    assert(frames.size() == before + 1 && frames.back()[1] == 3 && word(frames.back(), 2) == 6);
    assert(result().outcome == Outcome::DEADLINE && result().lastRequestUs == last);
    assert(result().execution == ESS::InputStartExecution::NOT_OBSERVED && !result().runningObserved);
    assert(result().start == ESS::InputStartEvidence::UNCONFIRMED && !member.sample.owner);
}
void testIncompletePostReleaseWindow() {
    for (bool cancel : {true, false}) {
        fresh(); selectedFacts(1);
        const auto id = arm("x3 relative 1000 60");
        trigger(id);
        const auto& c = app->inputStart.members[0].context;
        runUntil([&] { return c.samplesAfterRelease == 4; });
        assert(c.completed && c.last.replyEndUs < c.offUs + c.options.postReleaseUs);
        if (cancel) {
            command("@60 disarm " + std::to_string(id) + "\n"); contains("\"ok\":true");
        } else {
            step(c.options.postReleaseUs); // Leave the end unobserved, then let sampling resume.
        }
        done();
        const auto& x = result();
        assert(x.outcome == (cancel ? Outcome::CANCELLED : Outcome::INDETERMINATE));
        assert(x.start == (cancel ? ESS::InputStartEvidence::OBSERVED : ESS::InputStartEvidence::UNCONFIRMED));
        assert(x.execution == ESS::InputStartExecution::OBSERVED && x.completion == ESS::InputStartCompletion::FINITE_STOPPED);
        assert(x.further == ESS::InputStartFurther::NOT_EVALUATED && bench.onCalls == 1 && !count(isStart));
        command("@61 arm inspect " + std::to_string(id) + "\n");
        contains("\"further\":\"not_evaluated\"");
        contains(cancel ? "\"outcome\":\"cancelled\"" : "\"outcome\":\"indeterminate\"");
        contains(cancel ? "\"start\":\"observed\"" : "\"missing\":[\"spacing\"]");
    }
}
void testRepeatedAbsoluteEndpoint() {
    fresh(); selectedFacts(1, 1);
    const auto id = arm("x3 absolute 500 60");
    trigger(id);
    auto& d = drives[1];
    assert(d.starts == 1 && d.pending == position(d) && d.runningReads == 2);
    d.runningReads = 0; d.regs[0x000C] = 1; // One speed-only sample at the held endpoint.
    const auto& c = app->inputStart.members[0].context;
    runUntil([&] { return c.sampledAfterEdge; });
    assert(c.last.words[6] == 1 && !c.completed);
    d.regs[0x000C] = 0;
    done();
    const auto& x = result();
    assert(x.outcome == Outcome::INDETERMINATE && x.missing == ESS::INPUT_START_MISSING_RUNNING);
    assert(x.start == ESS::InputStartEvidence::UNCONFIRMED && !x.runningObserved);
    assert(x.execution == ESS::InputStartExecution::NOT_OBSERVED && x.completion == ESS::InputStartCompletion::NOT_OBSERVED);
    assert(x.positionChange == 0 && !x.positionMatches && bench.onCalls == 1 && !count(isStart));
    command("@62 arm inspect " + std::to_string(id) + "\n");
    contains("\"outcome\":\"indeterminate\""); contains("\"missing\":[\"running_not_sampled\"]");
    contains("\"start\":\"unconfirmed\""); contains("\"running_observed\":false");
    contains("\"execution\":\"not_observed\""); contains("\"completion\":\"not_observed\"");
}
void testAbsoluteAndAbsoluteBy() {
    fresh(); selectedFacts(1, 1);
    auto id = arm("x3 absolute 1500 60");
    assert(session().members[0].expectedEndpoint == 1500);
    trigger(id); done();
    if (result().outcome != Outcome::ATTRIBUTED || result().positionChange != 1000 || !result().positionMatches)
        std::fprintf(stderr, "absolute: %s missing %u change %lld expected %lld matches %d error %s\n",
            Probe::inputStartOutcomeName(result().outcome), result().missing, static_cast<long long>(result().positionChange),
            static_cast<long long>(result().expectedChange), result().positionMatches, session().error);
    assert(result().outcome == Outcome::ATTRIBUTED && result().positionChange == 1000 && result().positionMatches);
    assert(result().further == ESS::InputStartFurther::NOT_EXCLUDED);
    assert(releaseOperation(id));
    // After a configuration change, the old reads no longer admit an absolute arm.
    command("@90 wiring x3 unknown\n"); command("@91 wiring x3 connected\n");
    refusedBeforeTx("@92 arm position x3 absolute 1700 60\n", "\"ok\":false");
    // The documented sequence: read config, driver read, motion-profile read, read state, record.
    selectedFacts(1, 1);
    // Audit A2-F12: the typed API takes any signed 64-bit value (the console
    // caps it at 0x0FFFFFFF); a sum outside signed 64 bits refuses before any frame.
    // Returns the refusal reason; asserts no frame, no ON and no new session.
    const auto refusedBy = [](int64_t value) {
        Probe::InputStartCommand c; c.kind = Probe::InputStartCommandKind::ARM;
        c.armKind = Probe::InputStartKind::POSITION; c.form = Probe::InputStartArmForm::ABSOLUTE_BY;
        c.terminal = 3; c.value = value; c.speedRpm = 60;
        const auto before = frames.size(); const auto ons = bench.onCalls; const auto session0 = session().operationId;
        Probe::InputStartReply reply;
        const auto refused = inputStartSession(c, reply);
        pump(200);
        assert(!refused && frames.size() == before && bench.onCalls == ons && session().operationId == session0);
        return std::string(reply.reason);
    };
    assert(refusedBy(INT64_MAX) == "target_out_of_range"); // Position 1500 here.
    id = arm("x3 absolute-by 200 60");
    assert(session().members[0].expectedEndpoint == 1700);
    trigger(id); done();
    assert(result().outcome == Outcome::ATTRIBUTED && position(drives[1]) == 1700);
    assert(releaseOperation(id)); selectedFacts(1, 1);
    assert(refusedBy(INT64_MAX - 1699) == "target_out_of_range"); // 1700 + value is INT64_MAX + 1.
    assert(refusedBy(INT64_MAX - 1700) != "target_out_of_range"); // Exactly INT64_MAX: later range checks refuse.
}
// Allow an armed sample already in progress. The two interlock passes must
// follow in full, with no other traffic before the ON decision.
void positionTriggerReads(std::size_t mark, std::size_t end, bool group = false) {
    const std::size_t expected = group ? 12 : 10;
    assert(end >= mark + expected && end <= frames.size());
    std::size_t i = end - expected;
    for (std::size_t k = mark; k < i; ++k)
        assert(frames[k] == crc({1, 3, 0, 6, 0, 7}) || (group && frames[k] == crc({2, 3, 0, 6, 0, 7})));
    const auto read = [&](uint8_t address, uint8_t reg, uint8_t words) {
        assert(frames[i++] == crc({address, 3, 0, reg, 0, words}));
    };
    read(1, 0x50, 1); read(1, 0x20, 6);
    if (group) { read(2, 0x50, 1); read(2, 0x20, 6); }
    const auto participant = [&](uint8_t address) { read(address, 0x40, 5); read(address, 6, 7); };
    if (!group) participant(2);
    participant(4); participant(5); participant(1);
    if (group) participant(2);
    assert(i == end);
}
void positionGroupFacts(uint32_t observationMaxAgeMs = 0) {
    fresh({1, 2, 4, 5}, ENABLE_WAIT_DEFAULT_MS, OUTPUT_TERMINAL, observationMaxAgeMs);
    if (observationMaxAgeMs) advanceHardware(hardware.time + 600000);
    drives[2].regs[0x0020] = 30; // Each member binds its own start word.
    for (const auto address : {1, 2}) { drives[address].regs[0x0044] = 7; drives[address].regs[0x0050] = 0; }
    uint8_t list[2] = {1, 2}; uint32_t set = 0;
    assert(declareGroup(list, 2, set));
    runUntil([&] { return !groupOperation(*app, set)->result.pending; });
    assert(groupOperation(*app, set)->result.ok);
    uint32_t read = 0; assert(submitGroupStateRead(read));
    runUntil([&] { return !groupOperation(*app, read)->result.pending; });
    for (const char* line : {"@1 driver read 1\n", "@2 driver read 2\n"}) { command(line); finish(latest()); }
    // The selected axis is drive 1 as well; its own DRIVE cache is not a member fact.
    // Send both local installs together to avoid a second idle delay in the 500 ms cases.
    command("@3 io qualification install member 1 x3 7 0 finite-move unknown triggers-inhibited\n"
            "@4 io qualification install member 2 x3 7 0 finite-move unknown triggers-inhibited\n");
    contains("\"id\":3"); contains("\"id\":4"); assert(!said("\"ok\":false"));
}
uint64_t qualifyArmMember(uint8_t index, uint16_t minimum, uint64_t ageUs) {
    Probe::GroupView view; assert(inspectGroup(view) && index < view.count && view.nowUs >= ageUs);
    const auto& member = view.members[index];
    Probe::GroupStartSpeedRelation speed;
    speed.declaration = view.declaration; speed.serialGeneration = view.serialGeneration;
    speed.relation.target = member.target; speed.relation.configurationGeneration = member.configurationGeneration;
    speed.relation.rawStartSpeed = member.profile[0]; speed.relation.minimumPositionSpeedRpm = minimum;
    speed.relation.qualifiedUs = view.nowUs - ageUs;
    const auto from = hardware.writes;
    assert(installGroupStartSpeedRelation(speed) && hardware.writes == from);
    return speed.relation.qualifiedUs;
}
void testMemberDriverContradiction() {
    for (const auto reg : {0x0019, 0x0011}) {
        positionGroupFacts();
        qualifyArmMember(0, 47, 0); qualifyArmMember(1, 57, 0);
        drives[2].regs[reg] = reg == 0x0019 ? 1 : 2000;
        command("@24 driver read 2\n"); finish(latest());
        Probe::GroupView view; assert(inspectGroup(view));
        assert(view.members[0].current && view.members[0].startSpeedRelationValid);
        assert(!view.members[1].current && !view.members[1].startSpeedRelationValid);
        refusedBeforeTx("@25 arm position x3 relative 400 60 group\n", "member_not_current");
        assert(app->inputStartRefusal.address == 2 && !bench.onCalls && !count(isWrite));
    }
}
void testQualifiedGroupPositionTrigger() {
    positionGroupFacts();
    revokePositionStartSpeedRelation(*app, 2);
    refusedBeforeTx("@10 arm position x3 relative 400 60 group\n", "start_speed_relation");
    assert(app->inputStartRefusal.address == 2);
    qualifyArmMember(0, 47, 0); qualifyArmMember(1, 57, 0);
    refusedBeforeTx("@11 arm position x3 relative 400 56 group\n", "start_speed_above_request");
    assert(app->inputStartRefusal.address == 2);
    for (const auto ageUs : {300000u, 430000u}) {
        positionGroupFacts(500);
        revokePositionStartSpeedRelation(*app, 2);
        qualifyArmMember(0, 47, 0);
        const auto qualified = qualifyArmMember(1, 57, ageUs);
        const auto from = frames.size();
        const auto id = arm("x3 relative 400 57 group");
        for (const uint8_t address : {1, 2}) {
            const auto idx = from + (address - 1) * 2;
            assert(frames[idx] == crc({address, 16, 0, 0x21, 0, 5, 10, 0, 100, 0, 100, 0, 57, 0, 0, 1, 0x90}));
            assert(frames[idx+1] == crc({address, 3, 0, 0x21, 0, 5}));
            assert(session().members[address-1].staged && drives[address].regs[0x0023] == 57);
        }
        std::size_t onFrame = 0;
        bench.rising = [&onFrame](uint8_t output) { onFrame = frames.size(); edge(output); };
        const auto mark = frames.size();
        const auto triggerAge = hardware.time - qualified;
        assert(triggerAge < 500000);
        trigger(id);
        bench.rising = edge;
        const auto& last = session().rows[3];
        const auto decisionUs = last.stateStartedUs + last.stateAgeUs;
        const auto decisionAge = decisionUs - qualified;
        std::printf("input_start_app: member 2 qualification age (us) at trigger %u, at ON decision %u, profile age %u\n",
            static_cast<unsigned>(triggerAge), static_cast<unsigned>(decisionAge),
            static_cast<unsigned>(decisionUs - app->group.members[0].profile.view.closureEarliestUs));
        const bool admit = ageUs == 300000;
        assert(evidenceAgeValid(app->group.members[0].profile.view.closureEarliestUs, decisionUs, app->observationAgeUs()));
        assert((decisionAge < 500000) == admit && session().admitted == admit);
        assert(last.address == 2 && session().rows[2].admit && last.admit == admit);
        assert(count(isWrite, mark) == 0 && !count(isStart));
        positionTriggerReads(mark, admit ? onFrame : frames.size(), true);
        if (admit) {
            assert(bench.onCalls == 1); done();
            for (const uint8_t index : {0, 1}) assert(result(index).outcome == Outcome::ATTRIBUTED);
        } else {
            assert(!bench.onCalls && !session().triggered && session().decisionAddress == 2 &&
                   !std::strcmp(session().decisionReason, "start_speed_relation"));
            assert(session().members[0].staged && session().members[1].staged);
            assert(app->group.members[1].startSpeedRelation.relation.qualifiedUs == qualified);
            command("@50 stop normal 2\n"); contains("\"result\":\"accepted\"");
            runUntil([] { return !std::strcmp(session().members[1].stopResult, "confirmed"); });
            assert(!session().members[0].stopId && !bench.onCalls && !count(isStart));
        }
    }
}
void testDisarmDuringGroupWrite() {
    positionGroupFacts();
    const auto from = frames.size();
    command("@20 arm position x3 relative 400 60 group\n"); contains("\"result\":\"accepted\"");
    const auto id = session().operationId;
    runUntil([&] { return count(isWrite, from) == 1; });
    command("@21 disarm " + std::to_string(id) + "\n"); contains("\"ok\":true");
    pump(4000);
    assert(!app->group.members[0].stage.view.pending && !app->owner.active());
    assert(session().members[0].stageExecution == MotorControlRS::ActionExecution::ACKNOWLEDGED);
    assert(session().members[1].stageExecution == MotorControlRS::ActionExecution::NOT_TRANSMITTED);
    assert(!bench.onCalls && count(isWrite, from) == 1 && releaseOperation(id));
}
void testGroupArmRevokedDuringStaging() {
    positionGroupFacts();
    const auto mark = frames.size();
    command("@20 arm position x3 relative 400 60 group\n");
    contains("\"result\":\"accepted\"");
    runUntil([] { return session().members[0].staged; });
    assert(session().phase == Phase::STAGING && app->owner.pending());
    revokePositionStartSpeedRelation(*app, 2);
    runUntil([] { return session().phase != Phase::STAGING; });
    const auto& v = session();
    assert(v.phase == Phase::DONE && v.decisionAddress == 2 && !std::strcmp(v.error, "start_speed_relation"));
    assert(v.members[0].staged && !v.members[1].staged && !bench.onCalls && count(isWrite, mark) == 1);
}
uint32_t armPositionGroup(bool qualified = false) {
    positionGroupFacts();
    if (qualified) {
        revokePositionStartSpeedRelation(*app, 2);
        qualifyArmMember(1, 57, 0);
    }
    const auto id = arm("x3 relative 400 60 group");
    assert(session().count == 2 && session().members[0].staged && session().members[1].staged);
    assert(app->group.members[0].storedKnown && app->group.members[1].storedKnown);
    return id;
}
void testPositionTriggerInputs(bool group) {
    for (const auto reg : {0x0041, 0x0040, 0x0008}) {
        const uint8_t address = group ? 2 : 1;
        if (!group) { fresh(); selectedFacts(1); }
        const auto id = group ? armPositionGroup(true) : arm("x3 relative 400 60");
        const auto mark = frames.size();
        drives[address].regs[reg] = reg == 0x0041 ? 5 : 2;
        if (reg == 0x0041) drives[address].regs[0x0008] = 1;
        trigger(id);
        const auto& v = session();
        assert(v.decided && v.decisionAddress == address && !std::strcmp(v.decisionRow, "L4"));
        assert(!v.triggered && !v.admitted && !bench.onCalls && !count(isWrite, mark));
        assert(v.members[0].staged && v.rows[3].ioKnown);
        if (group) assert(v.members[1].staged && app->group.members[0].configuration.operationId);
        if (reg == 0x0008) {
            assert(!std::strcmp(v.decisionReason, "member input policy") && v.rows[3].state[2] == 2);
            positionTriggerReads(mark, frames.size(), group);
        } else {
            assert(!std::strcmp(v.decisionReason, "member assignment changed since arming"));
            const auto& config = group ? app->group.members[1].configuration : app->configuration;
            assert(!config.operationId && !v.rows[3].stateKnown);
        }
    }
}
void testGroupTriggerContradictsSelectedFacts() {
    for (const auto reg : {0x0041, 0x0040, 0x0008, 0x0006}) {
        positionGroupFacts();
        selectedFacts(1);
        command("@81 io qualification install member 1 x3 7 0 finite-move unknown triggers-inhibited\n");
        contains("\"ok\":true");
        qualifyArmMember(0, 47, 0);
        qualifyArmMember(1, 57, 0);
        const auto id = arm("x3 relative 400 60 group");
        const auto mark = frames.size();
        drives[1].regs[reg] = reg == 0x0041 ? 5 : 2;
        trigger(id);
        assert(!session().triggered && !bench.onCalls && session().decisionAddress == 1);
        if (session().phase != Phase::DONE) command("@21 disarm " + std::to_string(id) + "\n");
        pump(2000);
        assert(releaseOperation(id));
        uint32_t move = 777;
        assert(!moveBy(Rational(200), PositionUnit::STEPS, move, 60) && move == 777 && !count(isWrite, mark));
    }
}
void testGroupMembers() {
    const auto id = armPositionGroup();
    std::size_t onFrame = 0;
    bench.rising = [&onFrame](uint8_t output) { onFrame = frames.size(); edge(output); };
    const auto mark = frames.size();
    trigger(id);
    bench.rising = edge;
    assert(session().rowCount == 4 && session().rows[0].address == 4 && session().rows[1].address == 5);
    assert(!std::strcmp(session().rows[2].row, "M") && !std::strcmp(session().rows[3].row, "M"));
    // Wired bench 09 B1 on c31eb41: every member's mode and staged words are
    // read before any io or state read, so only the last row's io and state
    // reads separate drive 1's state read (its pre-edge sample) from the ON.
    positionTriggerReads(mark, onFrame, true);
    done();
    for (uint8_t i = 0; i < 2; ++i) assert(result(i).outcome == Outcome::ATTRIBUTED && result(i).positionChange == 400);
    assert(!count(isStart) && bench.onCalls == 1);

    for (const bool startWord : {true, false}) {
        const auto drift = armPositionGroup(startWord);
        const auto before = frames.size();
        ++drives[2].regs[startWord ? 0x0020 : 0x0025];
        trigger(drift);
        const auto& v = session();
        assert(!v.admitted && !v.triggered && !bench.onCalls && !count(isWrite, before));
        assert(v.decisionAddress == 2 && !std::strcmp(v.decisionRow, "L4") &&
               !std::strcmp(v.decisionReason, startWord ? "member start speed changed since arming" :
                                                         "member staged words changed since arming"));
        assert(v.members[0].staged && v.members[1].staged && v.rows[2].admit && !v.rows[3].admit);
        assert(app->group.members[0].profile.view.ok && !app->group.members[0].startSpeedRelationRequired);
        if (startWord) assert(!app->group.members[1].profile.view.ok && app->group.members[1].startSpeedRelationRequired &&
                              !app->group.members[1].startSpeedRelation.relation.target.id);
        positionTriggerReads(before, frames.size(), true);
    }
    const auto revoked = armPositionGroup(true);
    const auto before = frames.size();
    revokePositionStartSpeedRelation(*app, 2);
    trigger(revoked);
    assert(!session().triggered && !bench.onCalls && !count(isWrite, before));
    assert(session().decisionAddress == 2 && !std::strcmp(session().decisionReason, "start_speed_relation"));
    assert(session().members[0].staged && session().members[1].staged);
    positionTriggerReads(before, frames.size(), true);
}

void testSharedB1StartWord() {
    // Three independent absolute-by targets on X0. Change the simulated drive only.
    for (const bool restricted : {false, true}) for (const bool drift : {false, true}) {
        fresh();
        drives[5].regs[0x0041] = 0;
        const uint8_t addresses[] = {1, 2, 4};
        for (const auto address : addresses) {
            auto& d = drives[address];
            d.regs[0x0041] = 7;
            d.regs[0x0050] = 1;
            d.regs[0x0020] = restricted ? 30 : 10;
            d.regs[0x0025] = 5000;
            setPosition(d, address == 2 ? -5000 : 1000 * address);
        }
        if (restricted) revokePositionStartSpeedRelation(*app, 4);
        uint32_t set = 0, read = 0;
        assert(declareGroup(addresses, 3, set));
        runUntil([&] { return !groupOperation(*app, set)->result.pending; });
        assert(groupOperation(*app, set)->result.ok && submitGroupStateRead(read));
        runUntil([&] { return !groupOperation(*app, read)->result.pending; });
        assert(groupOperation(*app, read)->result.ok);
        for (const char* line : {"@1 driver read 1\n", "@2 driver read 2\n", "@3 driver read 4\n"}) {
            command(line);
            finish(latest());
        }
        command("@4 io qualification install member 1 x0 7 0 finite-move unknown triggers-inhibited\n"
                "@5 io qualification install member 2 x0 7 0 finite-move unknown triggers-inhibited\n"
                "@6 io qualification install member 4 x0 7 0 finite-move unknown triggers-inhibited\n");
        contains("\"id\":6"); assert(!said("\"ok\":false"));
        if (restricted) {
            refusedBeforeTx("@7 arm position x0 absolute-by 2000 60 group\n", "start_speed_relation");
            assert(app->inputStartRefusal.address == 4 && !bench.onCalls && !count(isWrite));
            qualifyArmMember(2, 47, 0);
        }
        const auto id = arm("x0 absolute-by 2000 60 group");
        assert(session().count == 3 && count(isWrite) == 3);
        const auto before = frames.size();
        if (drift) drives[2].regs[0x0020] = 61;
        trigger(id, "mosfet1", 50);
        assert(!count(isWrite, before));
        for (uint8_t i = 0; i < 3; ++i) {
            const auto& member = session().members[i];
            assert(member.address == addresses[i] && member.staged);
            assert(member.expectedEndpoint == member.baselinePosition + 2000);
            assert(pair(drives[member.address], 0x0024) == member.expectedEndpoint);
        }
        if (drift) {
            assert(!session().triggered && !bench.onCalls && session().decisionAddress == 2);
            assert(!std::strcmp(session().decisionReason, "member start speed changed since arming"));
            for (const auto address : addresses) assert(!drives[address].starts);
        } else {
            done();
            assert(bench.onCalls == 1 && !count(isStart));
            for (uint8_t i = 0; i < 3; ++i)
                assert(result(i).outcome == Outcome::ATTRIBUTED && result(i).positionChange == 2000);
        }
    }
}

void testArmedGroupCannotSurviveDeclarationChange() {
    for (const uint8_t first : {2, 4}) {
        const auto id = armPositionGroup(true);
        const auto original = app->group.declaration;
        const auto prior = frames.size();
        const uint8_t members[] = {first, 1};
        uint32_t declaration = 0;
        assert(declareGroup(members, 2, declaration));
        runUntil([&] { return !groupOperation(*app, declaration)->result.pending; });
        assert(groupOperation(*app, declaration)->result.ok && app->group.declaration != original);
        assert(app->group.members[0].address == first && !app->group.members[0].startSpeedRelation.relation.target.id);
        assert(session().phase == Phase::DONE && result(0).outcome == Outcome::CANCELLED &&
               result(1).outcome == Outcome::CANCELLED);
        const auto before = frames.size();
        command("@31 arm trigger " + std::to_string(id) + " mosfet2 50\n");
        contains("\"ok\":false");
        pump(200);
        assert(frames.size() == before && !count(isWrite, prior) && !bench.onCalls);
        assert(session().members[0].address == 1 && session().members[1].address == 2 &&
               session().members[0].staged && session().members[1].staged);
    }
}
// Wired bench 09: the aux1 edge ring is never drained, so once it holds
// EDGE_CAPACITY edges its own overwrite counter grows with every new edge. That
// wrap-around is not lost session evidence; only session edges the ring no
// longer retains (more than EDGE_CAPACITY since arming, or a clear) degrade.
void testAux1RingWrapIsNotLostEvidence() {
    const uint32_t ring = static_cast<uint32_t>(BenchIo::EDGE_CAPACITY);
    // Recorded shape: 16 two-edge trials after `bench clear`, then every edge overwrites.
    fresh(); selectedFacts(1);
    bench.inputEdges = 2 * 16; bench.inputOverwritten = 0;
    auto id = arm("x3 relative 1000 60");
    trigger(id);
    bench.inputEdges += 2; bench.inputOverwritten += 2; // Y0 running on and off of this start.
    done();
    assert(result().outcome == Outcome::ATTRIBUTED && !result().missing && session().aux1Overwrites == 0);
    assert(releaseOperation(id));
    // A long-wrapped ring before arming changes nothing either.
    selectedFacts(1);
    bench.inputEdges = 500; bench.inputOverwritten = 468;
    id = arm("x3 relative 1000 60");
    trigger(id);
    bench.inputEdges += 2; bench.inputOverwritten += 2;
    done();
    assert(result().outcome == Outcome::ATTRIBUTED && !result().missing && session().aux1Overwrites == 0);
    assert(releaseOperation(id));
    // More session edges than the ring holds: the oldest of them are lost.
    selectedFacts(1);
    id = arm("x3 relative 1000 60");
    trigger(id);
    bench.inputEdges += ring + 3; bench.inputOverwritten += ring + 3;
    done();
    assert(result().outcome == Outcome::INDETERMINATE && (result().missing & ESS::INPUT_START_MISSING_OVERWRITE));
    assert(session().aux1Overwrites == 3);
    assert(releaseOperation(id));
    // A ring clear during the session loses its edges.
    selectedFacts(1);
    id = arm("x3 relative 1000 60");
    trigger(id);
    bench.inputEdges = 0; bench.inputOverwritten = 0;
    done();
    assert(result().outcome == Outcome::INDETERMINATE && (result().missing & ESS::INPUT_START_MISSING_OVERWRITE));
    assert(releaseOperation(id));
}
// --------------------------------------------- PT records (wired bench 13)
// Simulator only: X0 = 12 starts the record the PIN0..PIN2 levels select
// (record = PIN2*4 + PIN1*2 + PIN0 + 1, function manual p22-23) on the trigger's
// rising edge. Says nothing about the real drive; the bench measures that.
// PIN outputs: bit 0 relay2 (X1), bit 1 relay1 (X2), bit 2 mosfet2 (X3).
const uint8_t PIN_OUTPUT[3] = {1, 0, 3};
const char* const OUTPUT_NAME[4] = {"relay1", "relay2", "mosfet1", "mosfet2"};
void ptLayout(Drive& d) {
    d.regs[0x0041] = 12; d.regs[0x0042] = 14; d.regs[0x0043] = 15; d.regs[0x0044] = 16; d.regs[0x0019] = 0;
}
void setRecord(Drive& d, uint8_t n, int32_t target, uint16_t speed = 60) {
    const uint16_t base = static_cast<uint16_t>(0x0060 + 6 * (n - 1));
    d.regs[base] = static_cast<uint16_t>(static_cast<uint32_t>(target) >> 16); d.regs[base + 1] = static_cast<uint16_t>(target);
    d.regs[base + 2] = speed; d.regs[base + 3] = 100; d.regs[base + 4] = 100;
}
void selectPins(uint8_t record, const uint8_t* pins = PIN_OUTPUT) {
    for (uint8_t b = 0; b < 3; ++b) {
        const bool want = ((record - 1u) >> b) & 1u;
        if (want == bench.outputs[pins[b]].active) continue;
        const std::string name = OUTPUT_NAME[pins[b]];
        command(want ? "@15 bench on " + name + " 60000\n" : "@15 bench off " + name + "\n");
        contains("\"ok\":true");
    }
}
// The fresh reads and FINITE_MOVE records a PT arm needs, as the bench helper sends them.
void ptFacts(uint8_t address, uint8_t record, uint16_t mode = 0, const char* facts = "triggers-inhibited") {
    if (app->axis.target.address != address) { command("@1 useaddr " + std::to_string(address) + "\n"); contains("\"ok\":true"); }
    auto& drive = drives[address];
    if (drive.runningReads) { setPosition(drive, drive.pending); drive.runningReads = 0; }
    // A mode changed behind the application: the DRIVE read invalidates the
    // configuration it differs from, so the configuration read follows it.
    const bool changed = drive.regs[0x0050] != mode;
    drive.regs[0x0050] = mode;
    if (changed) { command("@3 driver read\n"); finish(latest()); }
    for (const std::string& line : {std::string("@2 read config\n"), std::string("@3 driver read\n"),
                                   "@4 segment position " + std::to_string(record) + " read\n", std::string("@5 read state\n")}) {
        command(line); finish(latest());
    }
    for (uint8_t t = 0; t < 4; ++t)
        command("@6 io qualification install " + std::to_string(address) + " x" + std::to_string(t) + " " +
            std::to_string(drive.regs[0x0041 + t]) + " 0 finite-move unknown " + facts + "\n");
}
uint32_t armPt(const std::string& args) {
    command("@20 arm segment " + args + "\n");
    if (!said("\"result\":\"accepted\"")) { std::fprintf(stderr, "PT arm refused: %s\n", Serial.output.c_str()); assert(false); }
    assert(session().phase == Phase::ARMED); // No staging: a PT arm writes nothing.
    committed(session().operationId, session().operationId);
    return session().operationId;
}
void testPtRecordsSelectedByPins() {
    fresh();
    auto& d = drives[1];
    ptLayout(d);
    for (uint8_t n = 1; n <= 16; ++n) setRecord(d, n, n <= 8 ? 100 * n : -1500, n <= 8 ? 60 : 15);
    // All eight PIN maps: each record runs its own target; records 9-16 never.
    for (uint8_t n = 1; n <= 8; ++n) {
        selectPins(n); ptFacts(1, n);
        const auto writes = count(isWrite);
        const auto id = armPt("x0 relative " + std::to_string(n));
        const auto& mv = session().members[0];
        assert(mv.record == n && mv.recordTarget == 100 * n && mv.expectedDisplacement == 100 * n && mv.function == 12);
        assert(mv.selectorTerminals[0] == 1 && mv.selectorTerminals[1] == 2 && mv.selectorTerminals[2] == 3);
        trigger(id, "mosfet1", 50);
        assert(session().admitted && !std::strcmp(session().rows[3].row, "M"));
        done();
        const auto& r = result();
        if (r.outcome != Outcome::ATTRIBUTED || r.positionChange != 100 * n || !r.positionMatches)
            std::fprintf(stderr, "PT record %u: %s change %lld error %s\n", n, Probe::inputStartOutcomeName(r.outcome),
                static_cast<long long>(r.positionChange), session().error);
        assert(r.outcome == Outcome::ATTRIBUTED && r.positionChange == 100 * n && r.positionMatches);
        assert(count(isWrite) == writes && !count(isStart)); // Neither the arm nor the trigger wrote.
        assert(releaseOperation(id));
    }
    assert(d.starts == 8);
    // Absolute mode refuses before any traffic: on the bench (wired bench 13 P2)
    // records moved their target from the trigger position with 0x0050 = 1.
    setRecord(d, 4, 900); selectPins(4); ptFacts(1, 4, 1);
    refusedBeforeTx("@20 arm segment x0 absolute 4\n", "pt_absolute_unresolved");
    std::printf("input_start_app: PT arm session %u bytes\n", static_cast<unsigned>(sizeof(App::InputStartSession)));
}
// Wired bench 21 W0b/W0c: a negative stored target (order 0, two's complement)
// arms relative with a signed expected displacement; absolute stays refused.
void testPtNegativeRecords() {
    fresh(); auto& d = drives[1]; ptLayout(d);
    setRecord(d, 1, -200); setRecord(d, 2, -70000, 300);
    for (const auto& c : {std::pair<uint8_t, int32_t>{1, -200}, std::pair<uint8_t, int32_t>{2, -70000}}) {
        selectPins(c.first); ptFacts(1, c.first);
        const auto id = armPt("x0 relative " + std::to_string(c.first));
        const auto& mv = session().members[0];
        assert(mv.recordTarget == c.second && mv.expectedDisplacement == c.second &&
               mv.expectedEndpoint == mv.baselinePosition + c.second);
        trigger(id, "mosfet1", 50);
        assert(session().admitted);
        done();
        const auto& r = result();
        assert(r.outcome == Outcome::ATTRIBUTED && r.positionChange == c.second && r.expectedChange == c.second && r.positionMatches);
        assert(releaseOperation(id));
    }
    setRecord(d, 3, -300); selectPins(3); ptFacts(1, 3, 1);
    refusedBeforeTx("@20 arm segment x0 absolute 3\n", "pt_absolute_unresolved");
}
void testPtArmRefusalsBeforeTx() {
    const auto setup = [](uint8_t record, uint16_t mode) {
        fresh(); auto& d = drives[1]; ptLayout(d);
        for (uint8_t n = 1; n <= 16; ++n) setRecord(d, n, 100 * n);
        selectPins(record); ptFacts(1, record, mode);
    };
    setup(3, 0);
    for (int n = 9; n <= 16; ++n)
        refusedBeforeTx("@8 arm segment x0 relative " + std::to_string(n) + "\n", "record_unreachable");
    refusedBeforeTx("@8 arm segment x0 relative 2\n", "pin_levels");          // Levels select record 3.
    refusedBeforeTx("@8 arm segment x0 absolute 3\n", "pt_absolute_unresolved");
    command("@9 segment position 2 read\n"); finish(latest());
    refusedBeforeTx("@8 arm segment x0 relative 3\n", "record_stale");        // The fresh read is of record 2.
    for (const char* bad : {"@8 arm segment x0 relative 0\n", "@8 arm segment x0 relative 17\n", "@8 arm segment x0 sideways 3\n",
                            "@8 arm segment x4 relative 3\n", "@8 arm segment x0 relative\n", "@8 arm segment x0 relative 3 group group\n"}) {
        command(bad); contains("invalid_arguments");
    }
    // Unknown 0x0050: no DRIVE read in this binding.
    fresh(); ptLayout(drives[1]); setRecord(drives[1], 1, 100);
    for (const char* line : {"@2 read config\n", "@4 segment position 1 read\n", "@5 read state\n"}) { command(line); finish(latest()); }
    for (uint8_t t = 0; t < 4; ++t)
        command("@6 io qualification install 1 x" + std::to_string(t) + " " + std::to_string(drives[1].regs[0x0041 + t]) +
            " 0 finite-move unknown triggers-inhibited\n");
    refusedBeforeTx("@8 arm segment x0 relative 1\n", "position_mode_unknown");
    // Selector facts are required on every PIN terminal, not only the trigger.
    fresh(); ptLayout(drives[1]); setRecord(drives[1], 1, 100); ptFacts(1, 1, 0, "");
    refusedBeforeTx("@8 arm segment x0 relative 1\n", "triggers_inhibited_required");
    // Layout: PIN3 instead of PIN2, or X0 not 12.
    fresh(); ptLayout(drives[1]); drives[1].regs[0x0044] = 17; setRecord(drives[1], 1, 100); ptFacts(1, 1);
    refusedBeforeTx("@8 arm segment x0 relative 1\n", "selector_layout");
    fresh(); ptLayout(drives[1]); drives[1].regs[0x0041] = 7; setRecord(drives[1], 1, 100); ptFacts(1, 1);
    refusedBeforeTx("@8 arm segment x0 relative 1\n", "function_not_12");
    // Trigger input already active at the arm.
    setup(1, 0); drives[1].regs[0x0008] = 1; command("@9 read state\n"); finish(latest());
    refusedBeforeTx("@8 arm segment x0 relative 1\n", "input_active");
    // Execution rate policy: 2500 rpm at subdivision 1000 is over the 2000 rpm ceiling; storage admitted it.
    fresh(); ptLayout(drives[1]); setRecord(drives[1], 1, 100, 2500); ptFacts(1, 1);
    refusedBeforeTx("@8 arm segment x0 relative 1\n", "record_rate_ceiling");
    fresh(); ptLayout(drives[1]); setRecord(drives[1], 1, 100, 0); ptFacts(1, 1);
    refusedBeforeTx("@8 arm segment x0 relative 1\n", "record_speed_zero");
    // Endpoint beyond the native range.
    fresh(); ptLayout(drives[1]); setRecord(drives[1], 1, 0x0FFFFFFF); ptFacts(1, 1);
    refusedBeforeTx("@8 arm segment x0 relative 1\n", "endpoint_outside_limits");
    // Word order 1 and an unknown soft-limit state refuse.
    fresh(); ptLayout(drives[1]); drives[1].regs[0x0019] = 1; setRecord(drives[1], 1, 100); ptFacts(1, 1);
    refusedBeforeTx("@8 arm segment x0 relative 1\n", "word_order_unqualified");
    fresh(); ptLayout(drives[1]); drives[1].regs[0x0018] = 1; setRecord(drives[1], 1, 100); ptFacts(1, 1);
    refusedBeforeTx("@8 arm segment x0 relative 1\n", "soft_limit_state_unknown");
    // A held trigger output refuses before any traffic.
    setup(1, 0);
    command("@10 bench on mosfet1 5000\n"); contains("\"ok\":true");
    refusedBeforeTx("@8 arm segment x0 relative 1\n", "output_active");
}
void testPtTriggerChecks() {
    fresh(); auto& d = drives[1]; ptLayout(d);
    for (uint8_t n = 1; n <= 8; ++n) setRecord(d, n, 100 * n);
    // A PIN level changed after the arm: the member row refuses, no ON, and the session stays armed.
    selectPins(3); ptFacts(1, 3);
    auto id = armPt("x0 relative 3");
    command("@30 bench off relay1\n"); contains("\"ok\":true");
    trigger(id, "mosfet1", 50);
    assert(!session().admitted && !std::strcmp(session().decisionRow, "L4") && !bench.outputs[2].active && !d.starts);
    assert(!std::strcmp(session().decisionReason, "PIN levels differ from the armed record"));
    command("@31 disarm " + std::to_string(id) + "\n"); assert(releaseOperation(id));
    // A non-member whose trigger terminal holds a start function: L5, no ON.
    selectPins(3); drives[2].regs[0x0041] = 7; ptFacts(1, 3);
    id = armPt("x0 relative 3");
    trigger(id, "mosfet1", 50);
    assert(!session().admitted && !std::strcmp(session().decisionRow, "L5") && session().decisionAddress == 2 && !d.starts);
    command("@32 disarm " + std::to_string(id) + "\n"); assert(releaseOperation(id));
    // A held selector on a terminal where a non-member holds a start function (13 here).
    drives[2].regs[0x0041] = 1; drives[2].regs[0x0043] = 13; ptFacts(1, 3);
    id = armPt("x0 relative 3");
    trigger(id, "mosfet1", 50);
    assert(!session().admitted && !std::strcmp(session().decisionReason, "an output is on at a terminal with a start function"));
    assert(!d.starts && bench.outputs[0].active); // relay1 (PIN1) still held; no trigger ON.
    command("@33 disarm " + std::to_string(id) + "\n"); assert(releaseOperation(id));
    drives[2].regs[0x0043] = 3;
    // A PIN hold that ends before the pulse plus its margin: refused before the
    // ON, outputs left as they were, no write (the hold expires after the decision).
    ptFacts(1, 3);
    id = armPt("x0 relative 3");
    bench.outputs[0].dueUs = hardware.time + 95000; // relay1 (PIN1) still on at the sample, hold ends in 95 ms.
    const auto writes = count(isWrite); const auto ons = bench.onCalls; const auto offs = bench.offCalls;
    trigger(id, "mosfet1", 50);
    if (session().admitted || std::strcmp(session().decisionReason, "a PIN output's hold ends before the trigger pulse and its margin"))
        std::fprintf(stderr, "hold check: admitted %d row %s reason %s\n", session().admitted, session().decisionRow, session().decisionReason);
    assert(!session().admitted && !std::strcmp(session().decisionReason, "a PIN output's hold ends before the trigger pulse and its margin"));
    assert(bench.onCalls == ons && bench.offCalls == offs && count(isWrite) == writes && !d.starts && !bench.outputs[2].active);
    command("@34 disarm " + std::to_string(id) + "\n"); pump(200); assert(releaseOperation(id));
    pump(20000); selectPins(3); // The shortened hold has ended; PIN1 on again for the next case.
    // Completion between polls: one stopped sample shows the change; no RUNNING time is invented.
    ptFacts(1, 3);
    id = armPt("x0 relative 3 poll-ms 500");
    replyDelay = nullptr;
    trigger(id, "mosfet1", 50);
    d.runningReads = 1; // The first sample after the edge already reads stopped.
    done();
    assert(result().outcome == Outcome::ATTRIBUTED && result().positionChange == 300 && !result().runningObserved);
    assert(result().changeStartUs <= session().onUs && result().changeEndUs > session().onUs);
    // P6: the original arm cannot send a second edge, even after settlement.
    const auto starts = d.starts;
    refusedBeforeTx("@35 arm trigger " + std::to_string(id) + " mosfet1 50\n", "already_triggered");
    assert(d.starts == starts && result().outcome == Outcome::ATTRIBUTED);
    assert(releaseOperation(id));
    // A second run after one edge: SECOND_START, never a retrigger.
    ptFacts(1, 3);
    id = armPt("x0 relative 3");
    d.repeats = 1; d.ptRepeat = true;
    trigger(id, "mosfet1", 1500);
    done();
    assert(result().outcome == Outcome::SECOND_START && result().further == ESS::InputStartFurther::SEEN);
    assert(releaseOperation(id));
}
// Wired bench 13 F8: a PT record write whose ACK is lost. One new accepted
// operation sends exactly one write, ends uncertain (execution unknown) and is
// never replayed. Its accepted TX drops the record read the arm relied on, so
// the arm refuses with zero TX until a fresh read of that record, then admits.
void lostRecordWriteAck(const std::string& write, uint16_t reg, const std::function<bool(const std::vector<uint8_t>&)>& exact) {
    auto& d = drives[1];
    ptFacts(1, 2);
    for (uint8_t t = 0; t < 4; ++t)
        command("@53 io qualification install 1 x" + std::to_string(t) + " " + std::to_string(d.regs[0x0041 + t]) +
            " 0 segment unknown triggers-inhibited\n");
    const auto readId = app->segmentSettings.operationId;
    assert(readId && app->segmentSettings.group == ESS::DriverGroup::POSITION_SEGMENT && app->segmentSettings.segmentIndex == 2);
    replyDelay = [reg](const std::vector<uint8_t>& f) -> uint32_t { return (f[1] == 6 || f[1] == 16) && word(f, 2) == reg ? 900000u : 0u; };
    const auto mark = frames.size(); const auto previous = latest();
    command(write); contains("\"result\":\"accepted\"");
    const auto writeId = latest();
    assert(writeId > previous);
    runUntil([&] { const auto* r = findRecord(*app, writeId); return r && terminal(*app, *r); });
    {
        const auto* r = findRecord(*app, writeId);
        unsigned selected = 0;
        for (const auto& p : r->driver.progress)
            if (p.selected) { ++selected; assert(p.execution == ActionExecution::UNKNOWN && !p.readbackKnown); }
        if (!r->driver.uncertain || r->driver.outcome == ESS::DriverOutcome::SUCCESS || selected != 1)
            std::fprintf(stderr, "lost ACK %s: outcome %u uncertain %d selected %u\n", write.c_str(),
                static_cast<unsigned>(r->driver.outcome), r->driver.uncertain, selected);
        assert(r->kind == App::OperationKind::DRIVER && r->driver.uncertain && r->driver.effects && selected == 1);
        assert(r->driver.outcome != ESS::DriverOutcome::SUCCESS);
    }
    pump(); assert(releaseOperation(writeId));
    replyDelay = nullptr;
    pump(20000);
    if (app->owner.needsRecovery() || uart.needsRecovery()) { command("@58 recover\n"); finish(latest()); pump(2000); }
    assert(count(isWrite, mark) == 1 && count(exact, mark) == 1); // One exact write; no replay.
    assert(app->segmentSettings.operationId != readId);            // The write's TX dropped the read.
    // Fresh state and configuration again; the record read the arm needs is gone.
    for (const char* line : {"@59 read config\n", "@60 driver read\n", "@61 read state\n"}) { command(line); finish(latest()); }
    for (uint8_t t = 0; t < 4; ++t)
        command("@6 io qualification install 1 x" + std::to_string(t) + " " + std::to_string(d.regs[0x0041 + t]) +
            " 0 finite-move unknown triggers-inhibited\n");
    refusedBeforeTx("@62 arm segment x0 relative 2\n", "record_stale");
    command("@63 segment position 2 read\n"); finish(latest());
    const auto id = armPt("x0 relative 2");
    assert(session().members[0].recordOperationId == app->segmentSettings.operationId);
    command("@64 disarm " + std::to_string(id) + "\n"); pump(200); assert(releaseOperation(id));
    assert(count(isWrite, mark) == 1);
}
void testPtStopAndRecordWrites() {
    fresh(); auto& d = drives[1]; ptLayout(d);
    for (uint8_t n = 1; n <= 8; ++n) setRecord(d, n, 100 * n);
    // Stop during a PT run: the stop request drops the selectors and the trigger first.
    selectPins(6); ptFacts(1, 6);
    auto id = armPt("x0 relative 6");
    trigger(id, "mosfet1", 50);
    d.runForever = true;
    runUntil([] { return result().runningObserved; });
    command("@50 stop fast\n"); contains("\"result\":\"accepted\"");
    for (uint8_t b = 0; b < 3; ++b) assert(!bench.outputs[PIN_OUTPUT[b]].active);
    assert(bench.outputs[1].offReason == BenchIo::OffReason::STOP && bench.outputs[3].offReason == BenchIo::OffReason::STOP);
    done();
    assert(result().outcome == Outcome::STOPPED && d.starts == 1);
    assert(releaseOperation(id));
    // A record write to the armed drive is refused by the reservation, with no frame.
    selectPins(2); ptFacts(1, 2);
    id = armPt("x0 relative 2");
    const auto before = frames.size();
    command("@51 segment position 2 set speed 61\n"); contains("\"ok\":false"); pump(200);
    assert(count(isWrite, before) == 0 && session().phase == Phase::ARMED);
    command("@52 disarm " + std::to_string(id) + "\n"); pump(200); assert(releaseOperation(id));
    // A lost record-write ACK, FC06 speed and FC10 target pair (wired bench 13 F8).
    lostRecordWriteAck("@57 segment position 2 set speed 61\n", 0x0068,
        [](const std::vector<uint8_t>& f) { return f[1] == 6 && word(f, 2) == 0x0068 && word(f, 4) == 61; });
    lostRecordWriteAck("@57 segment position 2 set target 400\n", 0x0066, [](const std::vector<uint8_t>& f) {
        return f[1] == 16 && word(f, 2) == 0x0066 && word(f, 4) == 2 && word(f, 7) == 0 && word(f, 9) == 400; });
    assert(d.regs[0x0068] == 61 && pair(d, 0x0066) == 400); // The simulated drive took both; only the ACKs were lost.
    // The promoted target setter (wired bench 13 W0a, 21 W0b/W0c): one FC10 of the
    // pair and a two-word readback at order 0, two's complement; a target outside
    // +-0x0FFFFFFF is refused with zero TX.
    for (uint8_t t = 0; t < 4; ++t)
        command("@63 io qualification install 1 x" + std::to_string(t) + " " + std::to_string(d.regs[0x0041 + t]) +
            " 0 segment unknown triggers-inhibited\n");
    command("@64 segment position 2 read\n"); finish(latest());
    auto mark = frames.size();
    command("@65 segment position 2 set target -268435456\n"); contains("\"ok\":false"); pump(200);
    assert(count(isWrite, mark) == 0);
    command("@66 segment position 2 read\n"); finish(latest());
    for (uint8_t t = 0; t < 4; ++t)
        command("@67 io qualification install 1 x" + std::to_string(t) + " " + std::to_string(d.regs[0x0041 + t]) +
            " 0 segment unknown triggers-inhibited\n");
    mark = frames.size();
    command("@65 segment position 2 set target -200\n"); contains("\"ok\":true");
    finish(latest());
    assert(count([](const std::vector<uint8_t>& f) {
        return f[1] == 16 && word(f, 2) == 0x0066 && word(f, 4) == 2 && word(f, 7) == 0xFFFF && word(f, 9) == 0xFF38; }, mark) == 1);
    assert(pair(d, 0x0066) == -200 && count(isWrite, mark) == 1);
    for (const char* line : {"@69 read config\n", "@69 driver read\n", "@69 read state\n", "@66 segment position 2 read\n"}) {
        command(line); finish(latest());
    }
    for (uint8_t t = 0; t < 4; ++t)
        command("@67 io qualification install 1 x" + std::to_string(t) + " " + std::to_string(d.regs[0x0041 + t]) +
            " 0 segment unknown triggers-inhibited\n");
    mark = frames.size();
    command("@68 segment position 2 set target 1200\n"); contains("\"ok\":true");
    finish(latest());
    assert(count([](const std::vector<uint8_t>& f) { return f[1] == 16 && word(f, 2) == 0x0066 && word(f, 4) == 2; }, mark) == 1);
    assert(pair(d, 0x0066) == 1200 && count(isWrite, mark) == 1);
}
void testPtGroupMembers() {
    fresh();
    for (const auto address : {1, 2}) {
        auto& d = drives[address]; ptLayout(d); d.regs[0x0050] = 0;
        for (uint8_t n = 1; n <= 8; ++n) setRecord(d, n, (address == 1 ? 400 : 200) * n);
    }
    uint8_t list[2] = {1, 2}; uint32_t set = 0;
    assert(declareGroup(list, 2, set));
    runUntil([&] { return !groupOperation(*app, set)->result.pending; });
    assert(groupOperation(*app, set)->result.ok);
    selectPins(5);
    uint32_t read = 0; assert(submitGroupStateRead(read));
    runUntil([&] { return !groupOperation(*app, read)->result.pending; });
    // A PV record read after the PT read (PT -> PV) keeps the member's PT evidence:
    // each member keeps its latest read of each kind.
    for (const char* line : {"@1 driver read 1\n", "@2 driver read 2\n", "@3 segment position 5 read 1\n", "@4 segment position 5 read 2\n",
                             "@6 segment speed 5 read 2\n"}) {
        command(line); finish(latest());
    }
    for (const auto address : {1, 2})
        for (uint8_t t = 0; t < 4; ++t)
            command("@5 io qualification install member " + std::to_string(address) + " x" + std::to_string(t) + " " +
                std::to_string(drives[address].regs[0x0041 + t]) + " 0 finite-move unknown triggers-inhibited\n");
    const auto ptWrites = count(isWrite);
    command("@20 arm segment x0 relative 5 group\n");
    if (!said("\"result\":\"accepted\"")) { std::fprintf(stderr, "group PT arm refused: %s\n", Serial.output.c_str()); assert(false); }
    const auto id = session().operationId;
    assert(count(isWrite) == ptWrites);
    assert(session().count == 2 && session().members[0].recordTarget == 2000 && session().members[1].recordTarget == 1000);
    trigger(id, "mosfet1", 50);
    assert(!std::strcmp(session().rows[2].row, "M") && !std::strcmp(session().rows[3].row, "M"));
    done();
    assert(result(0).outcome == Outcome::ATTRIBUTED && result(0).positionChange == 2000);
    assert(result(1).outcome == Outcome::ATTRIBUTED && result(1).positionChange == 1000);
    assert(bench.onCalls == 2 && drives[1].starts == 1 && drives[2].starts == 1 && !count(isStart));
}
// ------------------------------------------------ wired bench 14: velocity and PV
// The fresh reads and FINITE_MOVE records a velocity or PV arm needs.
void velocityFacts(uint8_t address, const std::string& stored, const char* mapping = "unknown") {
    if (app->axis.target.address != address) { command("@1 useaddr " + std::to_string(address) + "\n"); contains("\"ok\":true"); }
    auto& d = drives[address];
    for (const std::string& line : {std::string("@2 read config\n"), std::string("@3 driver read\n"), stored, std::string("@5 read state\n")}) {
        command(line); finish(latest());
    }
    for (uint8_t t = 0; t < 4; ++t)
        command("@6 io qualification install " + std::to_string(address) + " x" + std::to_string(t) + " " +
            std::to_string(d.regs[0x0041 + t]) + " " + std::to_string((d.regs[0x0040] >> t) & 1u) + " finite-move " +
            (t == 3 ? mapping : "unknown") + " triggers-inhibited\n");
}
void setJog(Drive& d, int16_t speed) { d.regs[0x001D] = static_cast<uint16_t>(speed); d.regs[0x001E] = 100; d.regs[0x001F] = 100; }
uint32_t armVelocity(const std::string& args) {
    command("@20 arm " + args + "\n");
    if (!said("\"result\":\"accepted\"")) { std::fprintf(stderr, "velocity arm refused: %s\n", Serial.output.c_str()); assert(false); }
    assert(session().phase == Phase::ARMED); // No staging: the stored words are already there.
    committed(session().operationId, session().operationId);
    return session().operationId;
}
void setPv(Drive& d, uint8_t n, int16_t speed);
// Wired bench 18 follow-up: `recover` while an input-started velocity arm
// (`arm velocity` JOG+, `arm pv` level mode) is armed or running ends the
// session, turns the owned output off (the level ends), sends no write and
// never pulses again.
void testRecoverDuringVelocityArm() {
    for (const bool pv : {false, true})
    for (const bool triggered : {false, true}) {
        fresh(); auto& d = drives[1];
        if (pv) {
            d.regs[0x0041] = 13; d.regs[0x0042] = 14; d.regs[0x0043] = 15; d.regs[0x0044] = 16; d.regs[0x0051] = 0;
            for (uint8_t n = 1; n <= 8; ++n) setPv(d, n, 30);
            selectPins(1); velocityFacts(1, "@4 segment speed 1 read\n");
        } else {
            d.regs[0x0041] = 9; setJog(d, 30);
            velocityFacts(1, "@4 velocity read\n");
        }
        const auto writes = count(isWrite);
        const auto id = armVelocity(pv ? "pv x0 1 pin3" : "velocity x0");
        if (triggered) {
            command("@21 arm trigger " + std::to_string(id) + " mosfet1 3000\n"); contains("\"result\":\"accepted\"");
            runUntil([] { return session().phase != Phase::TRIGGERING; });
            assert(session().phase == Phase::OBSERVING && bench.outputs[2].active);
        }
        const auto ons = bench.onCalls;
        command("@58 recover\n");
        if (!said("\"ok\":true")) { std::fprintf(stderr, "recover: %s\n", Serial.output.c_str()); assert(false); }
        finish(latest());
        runUntil([] { return session().phase == Phase::DONE; });
        pump(2000);
        if (std::strcmp(session().error, "invalidated") || bench.outputs[2].active)
            std::fprintf(stderr, "recover during %s arm: error %s source %s active %d\n", pv ? "pv" : "velocity", session().error,
                Probe::inputSourceName(session().source), bench.outputs[2].active);
        assert(!std::strcmp(session().error, "invalidated") && !bench.outputs[2].active);
        assert(bench.onCalls == ons && count(isWrite) == writes && !count(isStart));
        assert(result().outcome == Outcome::CANCELLED || triggered);
        if (triggered) assert(session().source != Probe::InputSourceState::ACTIVE);
        assert(releaseOperation(id));
    }
}
// A2-F5. X1 and X2 only have relays on the reference bench. Check their
// refusal there, then use a second simulated map to exercise them as triggers.
const int8_t SIMULATED_TERMINALS[4] = {3, 0, 1, 2};
struct TriggerCase {
    const int8_t* terminals;
    uint8_t output;
    std::string input() const { return "x" + std::to_string(terminals[output]); }
};
const TriggerCase TRIGGERS[] = {
    {OUTPUT_TERMINAL, 0}, {OUTPUT_TERMINAL, 1}, {OUTPUT_TERMINAL, 2}, {OUTPUT_TERMINAL, 3},
    {SIMULATED_TERMINALS, 2}, {SIMULATED_TERMINALS, 3}
};
void testVelocityInputArms() {
    // Both signs for every function and terminal. JOG+ and JOG- force direction.
    struct Case { uint16_t function; int16_t stored; int8_t direction; };
    const Case cases[] = {{8, 30, 1}, {8, -30, -1}, {9, 30, 1}, {9, -30, 1}, {10, 30, -1}, {10, -30, -1}};
    for (const auto& t : TRIGGERS) for (const auto& c : cases) {
        fresh({1, 2, 4, 5}, ENABLE_WAIT_DEFAULT_MS, t.terminals);
        auto& d = drives[1];
        d.regs[0x0041 + t.terminals[t.output]] = c.function; setJog(d, c.stored);
        velocityFacts(1, "@4 velocity read\n");
        if (t.output < 2) {
            refusedBeforeTx("@8 arm velocity " + t.input() + "\n", "no_mosfet_for_terminal");
            assert(!d.starts && !count(isWrite));
            continue;
        }
        const auto id = armVelocity("velocity " + t.input());
        const auto& mv = session().members[0];
        assert(session().kind == Probe::InputStartKind::VELOCITY && mv.function == c.function && mv.storedRpm == c.stored);
        assert(mv.expectedDirection == c.direction && mv.stagedWords[0] == static_cast<uint16_t>(c.stored) && mv.stagedWords[1] == 100);
        trigger(id, OUTPUT_NAME[t.output], 300);
        assert(session().admitted && !std::strcmp(session().rows[3].row, "M"));
        assert(session().terminal == t.terminals[t.output] && session().output == t.output && bench.onCalls == 1);
        done();
        const auto& r = result();
        if (r.outcome != Outcome::ATTRIBUTED) std::fprintf(stderr, "velocity arm %u: %s %s\n", c.function, Probe::inputStartOutcomeName(r.outcome), session().error);
        assert(r.outcome == Outcome::ATTRIBUTED && r.effect == ESS::InputStartEffect::VELOCITY_RUN);
        assert(r.completion == ESS::InputStartCompletion::VELOCITY_STOPPED && (r.positionChange > 0) == (c.direction > 0) && r.positionChange);
        assert(!count(isWrite) && d.starts == 1 && !bench.inputs());
        assert(releaseOperation(id));
    }
    // Refusals before any frame.
    const auto setup = [](uint16_t function, int16_t stored) {
        fresh(); auto& d = drives[1]; d.regs[0x0041] = function; setJog(d, stored); velocityFacts(1, "@4 velocity read\n");
    };
    setup(9, 61); refusedBeforeTx("@8 arm velocity x0\n", "outside_velocity_limits");
    setup(9, 0); refusedBeforeTx("@8 arm velocity x0\n", "speed_zero");
    setup(7, 30); refusedBeforeTx("@8 arm velocity x0\n", "function_not_8_9_10");
    setup(9, 30); refusedBeforeTx("@8 arm velocity x0 group\n", "invalid_arguments");
    fresh(); drives[1].regs[0x0041] = 9; setJog(drives[1], 30);
    for (const char* line : {"@2 read config\n", "@3 driver read\n", "@4 velocity read\n", "@5 read state\n"}) { command(line); finish(latest()); }
    refusedBeforeTx("@8 arm velocity x0\n", "triggers_inhibited_required"); // No FINITE_MOVE record on the trigger.
    fresh(); drives[1].regs[0x0041] = 9; setJog(drives[1], 30); velocityFacts(1, "@4 read state\n");
    refusedBeforeTx("@8 arm velocity x0\n", "velocity_read_stale");
    fresh(); drives[1].regs[0x0041] = 9; drives[1].regs[0x0018] = 1; setJog(drives[1], 30); velocityFacts(1, "@4 velocity read\n");
    refusedBeforeTx("@8 arm velocity x0\n", "soft_limit_state_unknown");
    setup(9, 30); drives[1].regs[0x0008] = 1; command("@9 read state\n"); finish(latest());
    refusedBeforeTx("@8 arm velocity x0\n", "input_active");
    // Audit F2: raised limits are serial-only; an arm keeps the legacy speed while raised.
    setup(9, 120); refusedBeforeTx("@8 arm velocity x0\n", "outside_velocity_limits");
    static Probe::VelocityCell promoted[1];
    promoted[0].rpm = 120; promoted[0].accelerationTime = promoted[0].decelerationTime = 100;
    promoted[0].subdivision = 1000; promoted[0].durationMs = 2000;
    app->velocityPromoted = promoted; app->velocityPromotedCount = 1;
    command("@9 velocity limits raise\n"); contains("\"raised\":true");
    refusedBeforeTx("@8 arm velocity x0\n", "outside_velocity_limits");
    // A non-member with a start function on the trigger terminal: L5, no ON.
    setup(9, 30); drives[2].regs[0x0041] = 10;
    auto id = armVelocity("velocity x0");
    trigger(id, "mosfet1", 300);
    assert(!session().admitted && !std::strcmp(session().decisionRow, "L5") && !drives[1].starts);
    command("@11 disarm " + std::to_string(id) + "\n"); pump(200); assert(releaseOperation(id));
}
void testVelocityDeadman() {
    // X3 = 5 with polarity 1 (AFTER_INVERSION, wired bench 05): the stop reads active
    // while mosfet2 is off, so the arm refuses; mosfet2 held makes it inactive.
    fresh(); auto& d = drives[1];
    d.regs[0x0041] = 9; d.regs[0x0044] = 5; d.regs[0x0040] = 8; d.afterInversion = true; setJog(d, 30);
    command("@12 bench on mosfet2 60000\n"); contains("\"ok\":true");
    velocityFacts(1, "@4 velocity read\n", "after");
    command("@13 bench off mosfet2\n"); contains("\"ok\":true");
    command("@14 read state\n"); finish(latest());
    refusedBeforeTx("@8 arm velocity x0\n", "stop_input_active");
    command("@12 bench on mosfet2 60000\n"); contains("\"ok\":true");
    velocityFacts(1, "@4 velocity read\n", "after");
    const auto id = armVelocity("velocity x0");
    trigger(id, "mosfet1", 3000);
    assert(session().admitted); // The held dead-man output is on a terminal without a start function.
    runUntil([] { return result().runningObserved; });
    command("@13 bench off mosfet2\n"); contains("\"ok\":true"); // The dead-man lapses: the drive stops itself.
    runUntil([] { return !drives[1].velocityRun; });
    assert(bench.outputs[2].active); // The JOG level is still on; the stop input ended the run.
    done();
    assert(result().completion == ESS::InputStartCompletion::VELOCITY_STOPPED && result().positionChange > 0 && d.starts == 1);
    assert(releaseOperation(id));
}
// Wired bench 21 item 1, pt2-deadman: X0 = 12, X1 = 14 (PIN0, relay2), X2 = 15
// (PIN1, relay1), X3 = 5 with polarity 1 (the dead-man, held inactive by mosfet2).
void ptDeadmanLayout(Drive& d) {
    d.regs[0x0041] = 12; d.regs[0x0042] = 14; d.regs[0x0043] = 15; d.regs[0x0044] = 5; d.regs[0x0040] = 8;
    d.regs[0x0019] = 0; d.afterInversion = true;
}
void testPtDeadman() {
    for (uint8_t n = 1; n <= 4; ++n) {
        fresh(); auto& drive = drives[1]; ptDeadmanLayout(drive);
        setRecord(drive, n, -100 * n);
        selectPins(n);
        command("@12 bench on mosfet2 60000\n"); contains("\"ok\":true");
        const std::string read = "@4 segment position " + std::to_string(n) + " read\n";
        velocityFacts(1, read.c_str(), "after");
        const auto id = armPt("x0 relative " + std::to_string(n) + " pt2-deadman");
        trigger(id, "mosfet1", 50);
        done();
        assert(drive.starts == 1 && drive.lastRecord == n && result().positionChange == -100 * n);
        assert(result().outcome == Outcome::ATTRIBUTED && releaseOperation(id));
    }
    fresh(); auto& d = drives[1]; ptDeadmanLayout(d);
    for (uint8_t n = 1; n <= 16; ++n) setRecord(d, n, 1000 * n);
    selectPins(2); // relay2 (PIN0) on, relay1 (PIN1) off.
    command("@12 bench on mosfet2 60000\n"); contains("\"ok\":true");
    velocityFacts(1, "@4 segment position 2 read\n", "after");
    command("@13 bench off mosfet2\n"); contains("\"ok\":true"); // The dead-man stop reads active.
    command("@14 read state\n"); finish(latest());
    refusedBeforeTx("@8 arm segment x0 relative 2 pt2-deadman\n", "stop_input_active");
    command("@12 bench on mosfet2 60000\n"); contains("\"ok\":true");
    velocityFacts(1, "@4 segment position 2 read\n", "after");
    refusedBeforeTx("@8 arm segment x0 relative 2\n", "selector_layout");     // pin3, the default, refuses X3 = 5.
    refusedBeforeTx("@8 arm segment x0 relative 2 pin3\n", "selector_layout");
    for (int n = 5; n <= 16; ++n)
        refusedBeforeTx("@8 arm segment x0 relative " + std::to_string(n) + " pt2-deadman\n", "record_unreachable");
    for (const char* bad : {"@8 arm segment x0 relative 2 pt2-deadman pin3\n", "@8 arm segment x0 relative 2 pv2-deadman\n",
                            "@8 arm pv x0 2 pt2-deadman\n"}) {
        command(bad); contains("invalid_arguments");
    }
    // A run: the trigger admits the held dead-man and PIN0; the lapse stops the drive short.
    auto id = armPt("x0 relative 2 pt2-deadman");
    const auto& mv = session().members[0];
    assert(mv.selectorCount == 2 && mv.layout == Probe::InputStartLayout::PT2_DEADMAN && mv.recordTarget == 2000);
    assert(mv.selectorTerminals[0] == 1 && mv.selectorTerminals[1] == 2);
    trigger(id, "mosfet1", 50);
    assert(session().admitted && !std::strcmp(session().rows[3].row, "M"));
    d.runningReads = 100000; // A long move: only the stop input ends it.
    runUntil([] { return result().runningObserved; });
    assert(!result().stopInputObserved);
    command("@13 bench off mosfet2\n"); contains("\"ok\":true");
    done();
    const auto& r = result();
    assert(r.stopInputObserved && r.stopInputUs >= r.onUs && r.completion == ESS::InputStartCompletion::FINITE_STOPPED);
    assert(r.outcome == Outcome::ATTRIBUTED && !r.positionMatches && r.positionChange == 1000 && r.expectedChange == 2000);
    assert(r.further == ESS::InputStartFurther::NONE_SEEN && d.starts == 1 && d.lastRecord == 2);
    command("@22 arm inspect " + std::to_string(id) + "\n");
    contains("\"stop_input_observed\":true"); contains("\"layout\":\"pt2-deadman\"");
    assert(releaseOperation(id));
    // A dead-man that lapses between the arm and the trigger: the member row refuses the ON.
    command("@12 bench on mosfet2 60000\n"); contains("\"ok\":true");
    velocityFacts(1, "@4 segment position 2 read\n", "after");
    id = armPt("x0 relative 2 pt2-deadman");
    command("@13 bench off mosfet2\n"); contains("\"ok\":true");
    trigger(id, "mosfet1", 50);
    assert(!session().admitted && !std::strcmp(session().decisionRow, "L4") && d.starts == 1);
    assert(!std::strcmp(session().decisionReason, "member stop input active"));
    command("@31 disarm " + std::to_string(id) + "\n"); pump(200); assert(releaseOperation(id));
    // Layout refusals: X3 polarity 0, a wrong selector function, a selector with polarity 1.
    const auto refusal = [](void (*change)(Drive&), const char* reason) {
        fresh(); auto& e = drives[1]; ptDeadmanLayout(e); setRecord(e, 1, 1000); change(e);
        command("@12 bench on mosfet2 60000\n"); contains("\"ok\":true");
        velocityFacts(1, "@4 segment position 1 read\n", "after");
        refusedBeforeTx("@8 arm segment x0 relative 1 pt2-deadman\n", reason);
    };
    refusal([](Drive& e) { e.regs[0x0040] = 0; }, "selector_layout");
    refusal([](Drive& e) { e.regs[0x0042] = 16; }, "selector_layout");
    refusal([](Drive& e) { e.regs[0x0043] = 14; }, "selector_layout");
    refusal([](Drive& e) { e.regs[0x0044] = 6; }, "selector_layout");
    refusal([](Drive& e) { e.regs[0x0040] = 8 | 4; }, "selector_polarity");
}
void setPv(Drive& d, uint8_t n, int16_t speed) {
    const uint16_t base = static_cast<uint16_t>(0x00C0 + 3 * (n - 1));
    d.regs[base] = static_cast<uint16_t>(speed); d.regs[base + 1] = 100; d.regs[base + 2] = 100;
}
// Every placement of trigger, PIN0, PIN1 and PIN2 on X0..X3. Exercise
// the actual output levels, cached record, trigger reread and terminal result.
void testSelectorPermutations() {
    for (const auto& t : TRIGGERS) for (bool pv : {false, true}) {
        uint8_t pins[3], used = 0;
        for (uint8_t o = 0; o < 4; ++o) if (o != t.output) pins[used++] = o;
        do {
            fresh({1, 2, 4, 5}, ENABLE_WAIT_DEFAULT_MS, t.terminals);
            auto& d = drives[1];
            d.regs[0x0041 + t.terminals[t.output]] = pv ? 13 : 12;
            for (uint8_t b = 0; b < 3; ++b) d.regs[0x0041 + t.terminals[pins[b]]] = 14 + b;
            for (uint8_t n = 1; n <= 8; ++n) {
                selectPins(n, pins);
                const auto record = std::to_string(n);
                const int16_t rpm = static_cast<int16_t>((n % 2 ? 5 : -5) * n);
                if (pv) {
                    setPv(d, n, rpm);
                    velocityFacts(1, "@4 segment speed " + record + " read\n");
                } else {
                    setRecord(d, n, 100 * n);
                    ptFacts(1, n);
                }
                const auto args = t.input() + (pv ? " " : " relative ") + record + " pin3";
                if (t.output < 2) {
                    refusedBeforeTx((pv ? "@8 arm pv " : "@8 arm segment ") + args + "\n", "no_mosfet_for_terminal");
                    assert(!d.starts && !count(isWrite));
                    continue;
                }
                const auto levels = bench.inputs();
                const auto ons = bench.onCalls;
                const auto id = pv ? armVelocity("pv " + args) : armPt(args);
                const auto& mv = session().members[0];
                assert(mv.record == n && mv.selectorCount == 3 && mv.function == (pv ? 13 : 12));
                for (uint8_t b = 0; b < 3; ++b) assert(mv.selectorTerminals[b] == t.terminals[pins[b]]);
                trigger(id, OUTPUT_NAME[t.output], pv ? 300 : 50);
                assert(session().admitted && session().output == t.output && session().terminal == t.terminals[t.output]);
                done();
                assert(bench.inputs() == levels && bench.onCalls == ons + 1 && d.starts == n && d.lastRecord == n);
                assert(!count(isWrite) && result().outcome == Outcome::ATTRIBUTED);
                if (pv) {
                    assert(mv.storedRpm == rpm && mv.expectedDirection == (rpm > 0 ? 1 : -1));
                    assert(result().completion == ESS::InputStartCompletion::VELOCITY_STOPPED && result().positionChange * rpm > 0);
                } else assert(mv.recordTarget == 100 * n && result().positionMatches && result().positionChange == 100 * n);
                assert(releaseOperation(id));
            }
        } while (std::next_permutation(pins, pins + 3));
    }
}
void testPvArms() {
    // pin3 layout (X0 = 13, X1-X3 PIN0-PIN2): every record its own speed, level mode ends with the trigger.
    fresh(); auto& d = drives[1];
    d.regs[0x0041] = 13; d.regs[0x0042] = 14; d.regs[0x0043] = 15; d.regs[0x0044] = 16; d.regs[0x0051] = 0;
    for (uint8_t n = 1; n <= 8; ++n) setPv(d, n, static_cast<int16_t>(5 * n));
    for (uint8_t n : {1, 6}) {
        selectPins(n); velocityFacts(1, "@4 segment speed " + std::to_string(n) + " read\n");
        const auto id = armVelocity("pv x0 " + std::to_string(n) + " pin3");
        const auto& mv = session().members[0];
        assert(session().kind == Probe::InputStartKind::PV && mv.record == n && mv.storedRpm == 5 * n && mv.selectorCount == 3);
        assert(mv.layout == Probe::InputStartLayout::PIN3 && mv.expectedDirection == 1);
        trigger(id, "mosfet1", 300);
        assert(session().admitted);
        done();
        assert(result().outcome == Outcome::ATTRIBUTED && result().positionChange > 0 && d.lastRecord == n);
        assert(releaseOperation(id));
    }
    // Refusals: a record the layout cannot reach, PIN levels, the record read, the sign, the layout and 0x0051.
    selectPins(2); velocityFacts(1, "@4 segment speed 2 read\n");
    for (int n = 9; n <= 16; ++n)
        refusedBeforeTx("@8 arm pv x0 " + std::to_string(n) + " pin3\n", "record_unreachable");
    refusedBeforeTx("@8 arm pv x0 3 pin3\n", "pin_levels");
    refusedBeforeTx("@8 arm pv x0 2 pv2-deadman\n", "selector_layout");
    command("@9 segment speed 3 read\n"); finish(latest());
    refusedBeforeTx("@8 arm pv x0 2 pin3\n", "record_stale");
    // A negative PV word runs in reverse (wired bench 21 PV4): function 13 follows the sign (p18-19).
    setPv(d, 2, -30); velocityFacts(1, "@4 segment speed 2 read\n");
    {
        const auto id = armVelocity("pv x0 2 pin3");
        const auto& mv = session().members[0];
        assert(mv.storedRpm == -30 && mv.expectedDirection == -1);
        trigger(id, "mosfet1", 300);
        assert(session().admitted);
        done();
        assert(result().outcome == Outcome::ATTRIBUTED && result().positionChange < 0 && d.lastRecord == 2);
        assert(releaseOperation(id));
    }
    for (int16_t rpm : {int16_t(61), int16_t(-61)}) {
        setPv(d, 2, rpm); velocityFacts(1, "@4 segment speed 2 read\n");
        refusedBeforeTx("@8 arm pv x0 2 pin3\n", "outside_velocity_limits");
    }
    for (const char* bad : {"@8 arm pv x0 2\n", "@8 arm pv x0 0 pin3\n", "@8 arm pv x0 2 pin4\n", "@8 arm pv x0 2 pin3 group group\n"}) {
        command(bad); contains("invalid_arguments");
    }
    refusedBeforeTx("@8 arm pv x0 2 pin3 group\n", "group_not_declared"); // Group PV needs a declared group.
    // No DRIVE read in this binding: 0x0051 is unknown.
    fresh(); auto& u = drives[1];
    u.regs[0x0041] = 13; u.regs[0x0042] = 14; u.regs[0x0043] = 15; u.regs[0x0044] = 16; setPv(u, 1, 20);
    for (const char* line : {"@2 read config\n", "@4 segment speed 1 read\n", "@5 read state\n"}) { command(line); finish(latest()); }
    for (uint8_t t = 0; t < 4; ++t)
        command("@6 io qualification install 1 x" + std::to_string(t) + " " + std::to_string(u.regs[0x0041 + t]) +
            " 0 finite-move unknown triggers-inhibited\n");
    refusedBeforeTx("@8 arm pv x0 1 pin3\n", "pv_trigger_mode_unknown");
    // pv2-deadman (X3 = 5 inverted) in edge mode (0x0051 = 1): the run continues after the
    // trigger until a stop; the dead-man lapse stops it here.
    fresh(); auto& e = drives[1];
    e.regs[0x0041] = 13; e.regs[0x0042] = 14; e.regs[0x0043] = 15; e.regs[0x0044] = 5; e.regs[0x0040] = 8; e.regs[0x0051] = 1;
    e.afterInversion = true;
    for (uint8_t n = 1; n <= 4; ++n) setPv(e, n, static_cast<int16_t>(10 * n));
    selectPins(2); // relay2 (PIN0) on; PIN1 off; mosfet2 is the dead-man here, not PIN2.
    command("@12 bench on mosfet2 60000\n"); contains("\"ok\":true");
    velocityFacts(1, "@4 segment speed 2 read\n", "after");
    refusedBeforeTx("@8 arm pv x0 2 pin3\n", "selector_layout"); // The pin3 helper refuses X3 = 5.
    for (int n = 5; n <= 16; ++n)
        refusedBeforeTx("@8 arm pv x0 " + std::to_string(n) + " pv2-deadman\n", "record_unreachable");
    const auto id = armVelocity("pv x0 2 pv2-deadman window-ms 20000");
    assert(session().members[0].selectorCount == 2 && session().members[0].layout == Probe::InputStartLayout::PV2_DEADMAN);
    trigger(id, "mosfet1", 50);
    assert(session().admitted);
    runUntil([] { return result().runningObserved; });
    pump(20000);
    assert(e.velocityRun && !bench.outputs[2].active); // Edge mode: still running after the trigger ended.
    command("@13 bench off mosfet2\n"); contains("\"ok\":true");
    runUntil([] { return !drives[1].velocityRun; });
    done();
    assert(result().completion == ESS::InputStartCompletion::VELOCITY_STOPPED && e.lastRecord == 2);
    assert(releaseOperation(id));
    // pv-pt-mix (X3 = 12): the pv2-deadman helper refuses it. The mix needs 0x0051 = 1 (p29),
    // and an edge-mode arm needs the dead-man layout (audit F3): refused in both modes.
    fresh(); auto& m = drives[1];
    m.regs[0x0041] = 13; m.regs[0x0042] = 14; m.regs[0x0043] = 15; m.regs[0x0044] = 12; m.regs[0x0051] = 1;
    for (uint8_t n = 1; n <= 4; ++n) setPv(m, n, 20);
    selectPins(1); velocityFacts(1, "@4 segment speed 1 read\n");
    refusedBeforeTx("@8 arm pv x0 1 pv2-deadman\n", "selector_layout");
    // Both mode guards precede the record range check, even for slots 5-16.
    for (int n = 1; n <= 16; ++n)
        refusedBeforeTx("@8 arm pv x0 " + std::to_string(n) + " pv-pt-mix\n", "pv_edge_needs_deadman");
    m.regs[0x0051] = 0; command("@3 driver read\n"); finish(latest()); // The changed mode invalidates the configuration.
    velocityFacts(1, "@4 segment speed 1 read\n");
    for (int n = 1; n <= 16; ++n)
        refusedBeforeTx("@8 arm pv x0 " + std::to_string(n) + " pv-pt-mix\n", "pv_pt_mix_needs_edge_mode");
    // Audit F3: edge mode in the three-selector layout (no dead-man) refuses before any frame or pulse.
    fresh(); auto& g = drives[1];
    g.regs[0x0041] = 13; g.regs[0x0042] = 14; g.regs[0x0043] = 15; g.regs[0x0044] = 16; g.regs[0x0051] = 1; setPv(g, 1, 20);
    velocityFacts(1, "@4 segment speed 1 read\n");
    refusedBeforeTx("@8 arm pv x0 1 pin3\n", "pv_edge_needs_deadman");
    g.regs[0x0051] = 0; command("@3 driver read\n"); finish(latest());
    velocityFacts(1, "@4 segment speed 1 read\n");
    const auto level = armVelocity("pv x0 1 pin3"); // Level mode ends with the trigger width.
    command("@14 disarm " + std::to_string(level) + "\n"); pump(200); assert(releaseOperation(level));
}
// Wired bench 14 F5 (case PV6): one trigger and one set of PIN levels start
// every member; each runs its own record words from its own segment speed read.
void pvGroupFacts(uint8_t record, bool driverRead2 = true) {
    for (const auto address : {1, 2}) {
        auto& d = drives[address];
        d.regs[0x0041] = 13; d.regs[0x0042] = 14; d.regs[0x0043] = 15; d.regs[0x0044] = 16; d.regs[0x0051] = 0; d.regs[0x0019] = 0;
        for (uint8_t n = 1; n <= 8; ++n) setPv(d, n, static_cast<int16_t>(address == 1 ? 5 * n : -4 * n));
    }
    uint8_t list[2] = {1, 2}; uint32_t set = 0;
    assert(declareGroup(list, 2, set));
    runUntil([&] { return !groupOperation(*app, set)->result.pending; });
    assert(groupOperation(*app, set)->result.ok);
    selectPins(record);
    uint32_t read = 0; assert(submitGroupStateRead(read));
    runUntil([&] { return !groupOperation(*app, read)->result.pending; });
    const std::string n = std::to_string(record);
    command("@1 driver read 1\n"); finish(latest());
    if (driverRead2) { command("@2 driver read 2\n"); finish(latest()); }
    for (const auto address : {1, 2}) {
        command("@3 segment speed " + n + " read " + std::to_string(address) + "\n"); finish(latest());
        for (uint8_t t = 0; t < 4; ++t)
            command("@5 io qualification install member " + std::to_string(address) + " x" + std::to_string(t) + " " +
                std::to_string(drives[address].regs[0x0041 + t]) + " 0 finite-move unknown triggers-inhibited\n");
    }
}
void testPvGroupMembers() {
    fresh(); pvGroupFacts(3);
    const auto writes = count(isWrite);
    command("@20 arm pv x0 3 pin3 group\n");
    if (!said("\"result\":\"accepted\"")) { std::fprintf(stderr, "group PV arm refused: %s\n", Serial.output.c_str()); assert(false); }
    const auto id = session().operationId;
    assert(session().kind == Probe::InputStartKind::PV && session().group && session().count == 2 && session().phase == Phase::ARMED);
    const auto& m1 = session().members[0];
    const auto& m2 = session().members[1];
    assert(m1.address == 1 && m1.record == 3 && m1.storedRpm == 15 && m1.expectedDirection == 1 && m1.selectorCount == 3);
    assert(m2.address == 2 && m2.record == 3 && m2.storedRpm == -12 && m2.expectedDirection == -1 && m2.recordOperationId != m1.recordOperationId);
    const auto ons = bench.onCalls;
    trigger(id, "mosfet1", 300);
    assert(session().admitted);
    for (uint8_t i = 0; i < session().rowCount; ++i)
        if (session().rows[i].member) assert(!std::strcmp(session().rows[i].row, "M"));
    done();
    assert(result(0).outcome == Outcome::ATTRIBUTED && result(0).effect == ESS::InputStartEffect::VELOCITY_RUN && result(0).positionChange > 0);
    assert(result(1).outcome == Outcome::ATTRIBUTED && result(1).effect == ESS::InputStartEffect::VELOCITY_RUN && result(1).positionChange < 0);
    assert(drives[1].lastRecord == 3 && drives[2].lastRecord == 3 && drives[1].starts == 1 && drives[2].starts == 1);
    assert(bench.onCalls == ons + 1 && count(isWrite) == writes && !count(isStart)); // One trigger ON; no writes.
    command("@21 arm inspect " + std::to_string(id) + "\n"); contains("\"kind\":\"pv\""); contains("\"group\":true");
    assert(releaseOperation(id));
    // A PT record read after the PV read (PV -> PT) keeps the member's PV evidence.
    fresh(); pvGroupFacts(3);
    command("@4 segment position 3 read 2\n"); finish(latest());
    const auto pvWrites = count(isWrite);
    command("@20 arm pv x0 3 pin3 group\n"); contains("\"result\":\"accepted\"");
    assert(session().phase == Phase::ARMED && session().members[1].address == 2 && count(isWrite) == pvWrites);
    // Refusals before any frame, naming the member: its latest PV read is another
    // record, or its PV trigger mode is unknown.
    fresh(); pvGroupFacts(3);
    command("@4 segment speed 4 read 2\n"); finish(latest());
    refusedBeforeTx("@8 arm pv x0 3 pin3 group\n", "record_stale"); contains("\"refused_address\":2");
    fresh(); pvGroupFacts(3, false);
    refusedBeforeTx("@8 arm pv x0 3 pin3 group\n", "pv_trigger_mode_unknown"); contains("\"refused_address\":2");
    // The JOG words have no member read: a group velocity arm refuses through the API.
    fresh(); pvGroupFacts(3);
    Probe::InputStartRequest r;
    r.kind = Probe::InputStartKind::VELOCITY; r.terminal = 0; r.group = true; r.count = 2;
    r.members[0].address = 1; r.members[1].address = 2;
    const auto before = frames.size(); uint32_t refused = 0;
    assert(armInputStartIn(*app, r, refused) == Probe::Action::UNSUPPORTED && !refused);
    assert(!std::strcmp(app->inputStartRefusal.reason, "velocity_group_unsupported") && frames.size() == before);
}
// Audit A2-F6: an ON that drove the output and then failed is an uncertain
// attempt, whether its view shows the output on or is not ready. The session
// ends trigger_port_failed with the source PORT_FAILED and no second ON; the
// OFF is sent; the members' state expires, so the next arm needs fresh reads.
void testOnFailureAfterEdge() {
    for (const bool unready : {false, true}) {
        fresh(); selectedFacts(1);
        const auto id = arm("x3 relative 1000 60");
        const auto offs = bench.offCalls;
        (unready ? bench.failOnUnready : bench.failOnActive) = true;
        trigger(id, "mosfet2", 3000);
        bench.failOnUnready = bench.failOnActive = false;
        assert(session().phase == Phase::DONE && !std::strcmp(session().error, "trigger_port_failed"));
        assert(session().source == Probe::InputSourceState::PORT_FAILED && session().triggered);
        assert(bench.onCalls == 1 && bench.offCalls == offs + 1 && !bench.outputs[3].active);
        assert(session().offUs == bench.outputs[3].offUs); // The confirmed OFF time; the source stays PORT_FAILED.
        assert(result().outcome == Outcome::CANCELLED && drives[1].starts == 1); // The edge reached the drive.
        pump(5000);
        assert(bench.onCalls == 1 && session().source == Probe::InputSourceState::PORT_FAILED);
        assert(releaseOperation(id));
        refusedBeforeTx("@64 arm position x3 relative 1000 60\n", "state_stale");
    }
    // An edge-mode PV drive keeps running after the output goes off: the failed
    // ON concludes nothing about it, and its next arm needs fresh state.
    fresh(); auto& e = drives[1];
    e.regs[0x0041] = 13; e.regs[0x0042] = 14; e.regs[0x0043] = 15; e.regs[0x0044] = 5; e.regs[0x0040] = 8; e.regs[0x0051] = 1;
    e.afterInversion = true;
    for (uint8_t n = 1; n <= 4; ++n) setPv(e, n, static_cast<int16_t>(10 * n));
    selectPins(2);
    command("@12 bench on mosfet2 60000\n"); contains("\"ok\":true");
    velocityFacts(1, "@4 segment speed 2 read\n", "after");
    const auto id = armVelocity("pv x0 2 pv2-deadman window-ms 20000");
    const auto ons = bench.onCalls;
    bench.failOnActive = true;
    trigger(id, "mosfet1", 50);
    bench.failOnActive = false;
    assert(session().phase == Phase::DONE && session().source == Probe::InputSourceState::PORT_FAILED);
    assert(!std::strcmp(session().error, "trigger_port_failed") && !bench.outputs[2].active);
    assert(result().outcome == Outcome::CANCELLED && result().completion != ESS::InputStartCompletion::VELOCITY_STOPPED);
    assert(releaseOperation(id));
    refusedBeforeTx("@8 arm pv x0 2 pv2-deadman\n", "state_stale");
    command("@14 read state\n"); finish(latest());
    assert(e.velocityRun && e.starts == 1 && bench.onCalls == ons + 1); // Still running; never pulsed again.
    refusedBeforeTx("@8 arm pv x0 2 pv2-deadman\n", "moving");          // The fresh state shows the run.
}
// Audit A2-F6: an arm commits from the ready SHOW its preflight checked; a SHOW
// failing after it changes neither the counters nor the arm. A position arm
// stays STAGING until a ready view checks the staging for an edge.
void testShowFailureAfterPreflight() {
    fresh(); auto& d = drives[1];
    d.regs[0x0041] = 9; setJog(d, 30);
    velocityFacts(1, "@4 velocity read\n");
    bench.outputs[2].ons = 5; bench.inputEdges = 7; // A default (failed) view would show zeros.
    bench.showCalls = 0; bench.failShowFrom = 2;      // Every SHOW after the preflight's fails.
    auto id = armVelocity("velocity x0");            // committed(): counters from the preflight view.
    assert(app->inputStart.ownedOns[2] == 5 && app->inputStart.aux1EdgesBase == 7);
    pump(200);
    assert(session().phase == Phase::ARMED && !session().triggered);
    bench.failShowFrom = 0;
    trigger(id, "mosfet1", 300);
    done();
    assert(result().outcome == Outcome::ATTRIBUTED && bench.onCalls == 1);
    assert(releaseOperation(id));
    // Position: the stage completes while every SHOW fails; ARMED waits for a ready view.
    fresh(); selectedFacts(1);
    bench.showCalls = 0; bench.failShowFrom = 2;
    command("@20 arm position x3 relative 1000 60\n"); contains("\"result\":\"accepted\"");
    id = session().operationId;
    pump(20000);
    assert(session().phase == Phase::STAGING && !app->stage.view.pending && app->stage.view.staged);
    bench.failShowFrom = 0;
    runUntil([] { return session().phase != Phase::STAGING; });
    assert(session().phase == Phase::ARMED);
    trigger(id);
    done();
    assert(result().outcome == Outcome::ATTRIBUTED && drives[1].starts == 1);
    assert(releaseOperation(id));
}
// Audit A2-F6: the debug ring's overwrites are the application's own evidence
// and degrade the observation while SHOW fails; aux1 and the output wait for a
// ready view (no release is taken from a failed one).
void testDebugOverwriteWithoutShow() {
    fresh(); selectedFacts(1);
    const auto id = arm("x3 relative 1000 60");
    trigger(id, "mosfet2", 3000);
    bench.failShow = true;
    app->debug.state.mode = Probe::DebugMode::RAW; app->debug.state.overwritten += 3;
    pump(200);
    assert(session().debugOverwrites >= 3 && session().aux1Overwrites == 0);
    assert(session().source == Probe::InputSourceState::ACTIVE && bench.outputs[3].active);
    assert(result().missing & ESS::INPUT_START_MISSING_OVERWRITE);
    app->debug.state.mode = Probe::DebugMode::OFF;
    bench.failShow = false;
    done();
    assert(result().outcome == Outcome::INDETERMINATE && (result().missing & ESS::INPUT_START_MISSING_OVERWRITE));
    assert(releaseOperation(id));
}
} // namespace

// Wired bench 16 (audit): accepted alarm-clear bytes hold an arm (no staging,
// no output) until the member's enable-wait deadline; from it the arm and its
// trigger proceed. Members are reserved while armed, so no wait can begin then;
// a wait set directly shows that the trigger also refuses before the port call.
// A 2 s ApplicationOptions::enableWaitMs still refuses the arm 1.5 s after the clear.
void testAlarmClearWaitHoldsArmAndTrigger(uint32_t waitMs) {
    fresh({1, 2, 4, 5}, waitMs); selectedFacts(1);
    command("@50 alarm-clear 1\n"); contains("\"result\":\"accepted\"");
    const auto clear = latest();
    runUntil([&] { const auto* r = findRecord(*app, clear); return r && terminal(*app, *r); });
    const auto until = app->enableWaits[1].untilUs;
    assert(app->enableWaits[1].operationId == clear && until > hardware.time + 200000);
    assert(until - app->enableWaits[1].observedUs == waitMs * 1000ULL);
    advanceHardware(until - 500000); // The fixture's fact reads take about 0.37 s of fake time.
    selectedFacts(1); // The clear's TX expired the cached state, as an enable does.
    assert(hardware.time < until - 5000 && enableSettling(*app, 1, hardware.time));
    refusedBeforeTx("@51 arm position x3 relative 1000 60\n", "enable_settling");
    advanceHardware(std::max(hardware.time, until));
    selectedFacts(1);
    const auto id = arm("x3 relative 1000 60");
    app->enableWaits[1].untilUs = hardware.time + 50000; // Not reachable through the routes: see above.
    const auto ons = bench.onCalls;
    command("@52 arm trigger " + std::to_string(id) + " mosfet2 200\n"); contains("enable_settling");
    assert(bench.onCalls == ons && session().phase == Phase::ARMED && !session().triggered);
    advanceHardware(app->enableWaits[1].untilUs);
    trigger(id);
    assert(bench.onCalls == ons + 1);
    done();
    assert(result().outcome == Outcome::ATTRIBUTED && drives[1].starts == 1);
}
// Audit A2-F2 and wired bench 13 F2: the trigger reads each member's mode word
// and the words its input runs, before the ON. A drive-side change with the host
// ids and generations unchanged (what a restart that reloads stored values does)
// refuses the trigger (L4; a silent member L1): no ON, no write, still ARMED.
struct ReadFrame { uint8_t address; uint16_t first, count; };
std::vector<ReadFrame> memberReads(uint8_t address, std::size_t from, std::size_t to) {
    std::vector<ReadFrame> out;
    for (std::size_t i = from; i < to && i < frames.size(); ++i)
        if (frames[i].size() >= 8 && frames[i][0] == address && frames[i][1] == 3) out.push_back({frames[i][0], word(frames[i], 2), word(frames[i], 4)});
    return out;
}
void refusedTrigger(uint32_t id, const char* output, const char* row, const char* reason) {
    const auto writes = count(isWrite); const auto ons = bench.onCalls;
    trigger(id, output, 200);
    const auto& v = session();
    if (v.admitted || std::strcmp(v.decisionReason, reason))
        std::fprintf(stderr, "trigger: admitted %d row %s address %u reason %s (want %s)\n", v.admitted, v.decisionRow,
            v.decisionAddress, v.decisionReason, reason);
    assert(!v.admitted && !v.triggered && v.decisionAddress == 1 && !std::strcmp(v.decisionRow, row) && !std::strcmp(v.decisionReason, reason));
    assert(bench.onCalls == ons && count(isWrite) == writes && v.phase == Phase::ARMED && !drives[1].starts);
}
uint64_t installStartSpeed(uint64_t ageUs = 0) {
    MotorControlRSExample::PositionStartSpeedRelation relation;
    relation.target = app->axis.target; relation.configurationGeneration = app->axis.generation;
    relation.rawStartSpeed = drives[1].regs[0x0020]; relation.minimumPositionSpeedRpm = 47;
    assert(hardware.time > ageUs);
    relation.qualifiedUs = hardware.time - ageUs;
    const auto before = hardware.writes;
    assert(installPositionStartSpeedRelation(relation) && hardware.writes == before);
    return relation.qualifiedUs;
}
void testArmStartSpeed() {
    fresh(); drives[1].regs[0x0020] = 30; selectedFacts(1);
    revokePositionStartSpeedRelation(*app, 1);
    refusedBeforeTx("@8 arm position x3 relative 1000 60\n", "start_speed_relation");
    assert(app->inputStartRefusal.address == 1);
    installStartSpeed();
    refusedBeforeTx("@8 arm position x3 relative 1000 46\n", "start_speed_above_request");
    assert(app->inputStartRefusal.address == 1);
    const auto id = arm("x3 relative 1000 47");
    assert(session().members[0].stagedWords[2] == 47 && drives[1].regs[0x0023] == 47);
    trigger(id);
    assert(session().admitted && bench.onCalls == 1); done();
}
void testTriggerStartSpeedAge() {
    struct Case { uint32_t ageUs; bool waitForExpiry, admit; };
    for (const auto c : {Case{430000, false, false}, Case{300000, false, true}, Case{430000, true, false}}) {
        fresh({1, 2, 4, 5}, ENABLE_WAIT_DEFAULT_MS, OUTPUT_TERMINAL, 500);
        advanceHardware(hardware.time + 600000);
        selectedFacts(1);
        const auto qualified = installStartSpeed(c.ageUs);
        const auto id = arm("x3 relative 1000 60");
        const auto& member = session().members[0];
        const auto stageId = member.stageOperationId;
        if (c.waitForExpiry) runUntil([&] { return hardware.time > qualified + 500000; });
        const auto mark = frames.size();
        Probe::InputStartCommand fire; fire.kind = Probe::InputStartCommandKind::TRIGGER;
        fire.operationId = id; fire.output = 3; fire.widthMs = 200;
        Probe::InputStartReply reply;
        assert(inputStartSession(fire, reply) && reply.operationId == id);
        const auto triggerAge = hardware.time - qualified;
        assert(triggerAge > c.ageUs && (triggerAge >= 500000) == c.waitForExpiry);
        runUntil([] { return session().phase != Phase::TRIGGERING; });
        const auto& row = session().rows[3];
        const auto decisionUs = row.stateStartedUs + row.stateAgeUs;
        const auto decisionAge = decisionUs - qualified;
        std::printf("input_start_app: qualification age (us) at trigger %u, at ON decision %u\n",
            static_cast<unsigned>(triggerAge), static_cast<unsigned>(decisionAge));
        assert(decisionAge > triggerAge && (decisionAge < 500000) == c.admit);
        assert(evidenceAgeValid(app->motionProfile.view.closureEarliestUs, decisionUs, app->observationAgeUs()));
        assert(app->positionStartSpeedRelation.qualifiedUs == qualified);
        assert(member.staged && stageId && member.stageOperationId == stageId);
        assert(row.storedKnown && !std::memcmp(row.stored, member.stagedWords, sizeof(row.stored)));
        assert(!count(isWrite, mark));
        positionTriggerReads(mark, frames.size());
        if (c.admit) {
            assert(session().admitted && bench.onCalls == 1); done();
        } else {
            assert(!session().admitted && !session().triggered && !bench.onCalls && !drives[1].starts);
            assert(session().decisionAddress == 1 && !std::strcmp(session().decisionRow, "L4") &&
                   !std::strcmp(session().decisionReason, "start_speed_relation"));
            command("@50 stop normal\n"); contains("\"result\":\"accepted\"");
            runUntil([] { return !std::strcmp(session().members[0].stopResult, "confirmed"); });
            assert(!bench.onCalls && !count(isStart));
        }
    }
}
void testDisarmDuringPositionRead() {
    for (unsigned changed : {0u, 0x0020u, 0x0025u}) {
        fresh(); selectedFacts(1); installStartSpeed();
        const auto id = arm("x3 relative 1000 60");
        if (changed) ++drives[1].regs[changed];
        const auto before = frames.size();
        Probe::InputStartCommand cmd;
        cmd.kind = Probe::InputStartCommandKind::TRIGGER;
        cmd.operationId = id; cmd.output = 3; cmd.widthMs = 200;
        Probe::InputStartReply reply;
        assert(inputStartSession(cmd, reply));
        runUntil([&] { return frames.size() > before && word(frames.back(), 2) == 0x0020 && word(frames.back(), 4) == 6; });
        assert(app->owner.txAccepted(app->inputStart.triggerRequest));
        cmd.kind = Probe::InputStartCommandKind::DISARM;
        assert(inputStartSession(cmd, reply));
        runUntil([] { return !app->inputStart.triggerRequest.owner; });
        assert(!bench.onCalls && !count(isWrite, before) && session().members[0].staged);
        assert(app->motionProfile.view.saved && app->motionProfile.view.ok == !changed);
        assert(app->positionStartSpeedRelationRequired);
        assert(bool(app->startSpeedRelationRevoked[0] & (1u << 1)) == (changed == 0x0020));
        assert(bool(app->positionStartSpeedRelation.target.id) == (changed != 0x0020));
        assert(releaseInputStart(*app));
        command("@10 move relative 1000 steps native 60 configured setup stored 1\n");
        contains(changed ? "\"result\":\"unavailable\"" : "\"result\":\"accepted\"");
        if (changed) assert(!count(isWrite, before));
    }
}
void testTriggerRereadsMemberWords() {
    // Position (7): only the start word changes. The five staged words still match.
    fresh(); drives[1].regs[0x0020] = 30; selectedFacts(1); installStartSpeed();
    auto id = arm("x3 relative 1000 60");
    const auto before = frames.size();
    drives[1].regs[0x0020] = 31;
    refusedTrigger(id, "mosfet2", "L4", "member start speed changed since arming");
    positionTriggerReads(before, frames.size());
    assert(app->positionStartSpeedRelationRequired && !app->positionStartSpeedRelation.target.id);
    assert(!app->motionProfile.view.ok && app->motionProfile.view.saved && app->motionProfile.view.original[0] == 30);
    assert(session().members[0].staged && session().rows[3].storedKnown);
    assert(!std::memcmp(session().rows[3].stored, session().members[0].stagedWords, sizeof(session().rows[3].stored)));
    drives[1].regs[0x0020] = 30; // Matching reads cannot renew the contradicted relation.
    refusedTrigger(id, "mosfet2", "L4", "start_speed_relation");

    // Startup policy binds the same word without an explicit qualification.
    fresh(); selectedFacts(1);
    id = arm("x3 relative 1000 60");
    drives[1].regs[0x0020] = 61;
    refusedTrigger(id, "mosfet2", "L4", "member start speed changed since arming");
    assert(!app->motionProfile.view.ok && app->positionStartSpeedRelationRequired);

    for (const auto words : {5u, 7u}) {
        fresh(); selectedFacts(1);
        id = arm("x3 relative 1000 60");
        drives[1].positionReplyWords = words;
        refusedTrigger(id, "mosfet2", "L1", "unreadable");
        assert(!session().rows[3].storedKnown && session().members[0].staged);
    }
    // The first pass alone expires. The final I/O and state reads are all fresh.
    fresh(); selectedFacts(1);
    id = arm("x3 relative 1000 60");
    replyDelay = [](const std::vector<uint8_t>& f) -> uint32_t {
        return word(f, 2) == 0x0020 ? 180000u : word(f, 2) == 0x0050 ? 0u : 102000u;
    };
    refusedTrigger(id, "mosfet2", "L1", "read older than 1000 ms");
    assert(session().rows[3].storedAgeUs > 1000000 && session().rows[0].ioAgeUs <= 1000000);
    fresh(); drives[1].regs[0x0020] = 30; selectedFacts(1); installStartSpeed();
    id = arm("x3 relative 1000 60");
    std::size_t onFrame = 0;
    bench.rising = [&onFrame](uint8_t output) { onFrame = frames.size(); edge(output); };
    auto mark = frames.size();
    trigger(id);
    assert(session().admitted && onFrame > mark);
    positionTriggerReads(mark, onFrame);
    {
        const auto& row = session().rows[3];
        assert(row.member && row.storedKnown && row.mode == 0 && row.storedAgeUs >= row.stateAgeUs && row.storedAgeUs < 1000000);
        assert(!std::memcmp(row.stored, session().members[0].stagedWords, sizeof(row.stored)));
    }
    done();
    assert(result().outcome == Outcome::ATTRIBUTED);
    for (int variant = 0; variant < 3; ++variant) {
        fresh(); selectedFacts(1);
        id = arm("x3 relative 1000 60");
        auto& d = drives[1];
        const auto generation = app->axis.generation, binding = app->bindingGeneration;
        if (variant == 0) d.regs[0x0025] = static_cast<uint16_t>(d.regs[0x0025] + 1); // The staged target's low word.
        if (variant == 1) d.regs[0x0050] = 1;                                         // Relative became absolute.
        if (variant == 2) // No reply to the member's first trigger read within the response timeout.
            replyDelay = [](const std::vector<uint8_t>& f) -> uint32_t { return f[0] == 1 && f[1] == 3 && word(f, 2) == 0x0050 ? 900000u : 0u; };
        refusedTrigger(id, "mosfet2", variant == 2 ? "L1" : "L4", variant == 0 ? "member staged words changed since arming" :
            variant == 1 ? "member position mode changed since arming" : "silent");
        assert(app->axis.generation == generation && app->bindingGeneration == binding);
        if (variant == 0) assert(!app->motionProfile.view.ok && app->motionProfile.view.saved);
    }
    // PT (12): the armed record in register order (pulse pair first).
    fresh(); auto& p = drives[1]; ptLayout(p);
    for (uint8_t n = 1; n <= 8; ++n) setRecord(p, n, 100 * n);
    selectPins(3); ptFacts(1, 3);
    id = armPt("x0 relative 3");
    trigger(id, "mosfet1", 50);
    {
        const auto& row = session().rows[3];
        assert(session().admitted && row.storedKnown && row.mode == 0);
        for (uint8_t w = 0; w < 5; ++w) assert(row.stored[w] == p.regs[0x006C + w]);
    }
    done(); assert(result().outcome == Outcome::ATTRIBUTED && releaseOperation(id));
    for (int variant = 0; variant < 2; ++variant) {
        setRecord(p, 3, 300); ptFacts(1, 3);
        id = armPt("x0 relative 3");
        const auto starts = p.starts; p.starts = 0;
        if (variant == 0) p.regs[0x006E] = 61; // The armed record's speed.
        if (variant == 1) p.regs[0x0050] = 1;
        refusedTrigger(id, "mosfet1", "L4", variant ? "member position mode changed since arming" : "member record words changed since arming");
        // The arm-time witness alone would still admit: the host read is unchanged.
        assert(recordWitness(*app, session().members[0], false, ESS::DriverGroup::POSITION_SEGMENT));
        p.starts = starts;
        command("@31 disarm " + std::to_string(id) + "\n"); pump(200); assert(releaseOperation(id));
    }
    // Velocity (9): 0x001D/3 only, no mode word.
    fresh(); auto& j = drives[1]; j.regs[0x0041] = 9; setJog(j, 30);
    velocityFacts(1, "@4 velocity read\n");
    id = armVelocity("velocity x0");
    bench.rising = [&onFrame](uint8_t output) { onFrame = frames.size(); edge(output); };
    mark = frames.size(); onFrame = 0;
    trigger(id, "mosfet1", 300);
    assert(session().admitted && session().rows[3].storedKnown && onFrame > mark);
    assert(session().rows[3].stored[0] == 30 && session().rows[3].stored[1] == 100 && session().rows[3].stored[2] == 100);
    auto reads = memberReads(1, mark, onFrame);
    assert(reads.size() >= 3);
    reads.erase(reads.begin(), reads.end() - 3);
    assert(reads[0].first == 0x001D && reads[0].count == 3 && reads[1].first == 0x0040 && reads[2].first == 0x0006);
    for (const auto& r : memberReads(1, mark, onFrame)) assert(r.first != 0x0050 && r.first != 0x0051);
    done(); assert(releaseOperation(id));
    velocityFacts(1, "@4 velocity read\n");
    id = armVelocity("velocity x0");
    j.starts = 0; j.regs[0x001D] = 31;
    refusedTrigger(id, "mosfet1", "L4", "member JOG words changed since arming");
    assert(app->velocityParameters.operationId == session().members[0].recordOperationId); // Host witness unchanged.
    // PV (13): 0x0051 level to edge, and the record's words.
    for (int variant = 0; variant < 2; ++variant) {
        fresh(); auto& e = drives[1];
        e.regs[0x0041] = 13; e.regs[0x0042] = 14; e.regs[0x0043] = 15; e.regs[0x0044] = 16; e.regs[0x0051] = 0;
        for (uint8_t n = 1; n <= 8; ++n) setPv(e, n, 20);
        selectPins(1); velocityFacts(1, "@4 segment speed 1 read\n");
        id = armVelocity("pv x0 1 pin3");
        if (variant == 0) e.regs[0x0051] = 1; // Edge mode would run until a stop.
        if (variant == 1) e.regs[0x00C0] = 25;
        refusedTrigger(id, "mosfet1", "L4", variant ? "member record words changed since arming" : "member PV trigger mode changed since arming");
        assert(session().rows[3].mode == e.regs[0x0051] && session().rows[3].stored[0] == e.regs[0x00C0]);
    }
}
// Wired bench 13 F4: the arm-time travel bound is the application's axis
// envelope (`axis config set native-limits`, and bound soft limits), checked from
// cached reads before any frame. The bound over all sixteen records in
// scripts/bench_pt.py stays harness policy: the firmware arm reads only the
// armed record, and the trigger checks that the PIN levels still select it.
void testPtArmTravelBound() {
    fresh(); auto& d = drives[1]; ptLayout(d);
    selectPins(3); setRecord(d, 3, 300); ptFacts(1, 3); // A fresh stationary reference for the axis change.
    command("@7 axis config set native-limits -1000 799\n"); contains("\"ok\":true");
    ptFacts(1, 3);
    refusedBeforeTx("@8 arm segment x0 relative 3\n", "endpoint_outside_limits"); // Baseline 500 + 300 > 799.
    setRecord(d, 3, -1501); ptFacts(1, 3);
    refusedBeforeTx("@8 arm segment x0 relative 3\n", "endpoint_outside_limits"); // 500 - 1501 < -1000.
    command("@7 axis config set native-limits -1000 800\n"); contains("\"ok\":true");
    setRecord(d, 3, 300); ptFacts(1, 3);
    const auto id = armPt("x0 relative 3"); // On the bound is inside.
    assert(session().members[0].expectedEndpoint == 800);
    command("@9 disarm " + std::to_string(id) + "\n"); pump(200); assert(releaseOperation(id));
}
// The G0 transport test drives both normal console implementations through
// the same memory-only UART, bench and register model as the tests above.
int simulatedConsole(ReadFixture fixture = ReadFixture::NONE) {
    readFixture = fixture;
    if (fixture == ReadFixture::NONE) {
        fresh({1, 2, 4}, ENABLE_WAIT_DEFAULT_MS, OUTPUT_TERMINAL, 0, true);
        bench.simulatedAux = true;
    } else {
        fresh({2});
        Probe::HostRequest setting; setting.tuple.baud = 38400;
        Probe::HostSnapshot state;
        assert(host(app).hostSerial(app, &setting, state) == Probe::Action::OK);
        hardware.txCharacterUs = 261;
    }
    for (unsigned i = 0; i < BenchIo::OUTPUTS; ++i) {
        bench.outputs[i].gpio = static_cast<int>(i);
        bench.outputs[i].offReason = BenchIo::OffReason::BOOT;
    }
    for (auto& entry : drives) {
        if (fixture != ReadFixture::NONE) break;
        std::string words;
        if (!std::getline(std::cin, words)) return 2;
        std::istringstream input(words);
        for (auto& reg : entry.second.regs)
            if (!(input >> reg)) return 2;
        entry.second.afterInversion = true;
    }
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.size() > 1024) return 2;
        const bool idle = !line.empty() && line[0] == '#';
        const auto elapsed = idle ? std::stoul(line.substr(1)) : 5000ul;
        if (!elapsed || elapsed > 2000000) return 2;
        Serial.input = line.empty() || idle ? "" : line + "\n";
        Serial.output.clear();
        const auto until = hardware.time + elapsed;
        while (hardware.time < until || !Serial.input.empty() || app->outputCount || app->console.outputPending()) {
            step();
            if (hardware.time > until + 500000) return 2;
        }
        std::cout << Serial.output << "\n#tick " << hardware.time << std::endl;
    }
    return 0;
}
int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--synthetic-lc57") return simulatedConsole(ReadFixture::LC57BK);
    if (argc == 2 && std::string(argv[1]) == "--synthetic-tl57") return simulatedConsole(ReadFixture::TL57);
    if (argc == 2 && std::string(argv[1]) == "--synthetic-console") return simulatedConsole();
    testGroupArmRevokedDuringStaging();
    testMemberDriverContradiction();
    testQualifiedGroupPositionTrigger();
    testPositionTriggerInputs(false);
    testPositionTriggerInputs(true);
    testDisarmDuringGroupWrite();
    testStaleMemberModeReadIsNotPublished();
    testChangedParticipantRefusesTheOn();
    testSelectedRelativeStartIsAttributed();
    testSelectedStageKeepsDefaultPositionLimits();
    testApiSessionMatchesConsole();
    testAlarmClearWaitHoldsArmAndTrigger(ENABLE_WAIT_DEFAULT_MS); testAlarmClearWaitHoldsArmAndTrigger(ENABLE_WAIT_MAX_MS);
    testArmRefusalsBeforeTx();
    testArmStartSpeed();
    testArmPreflightRefusals();
    testTriggerRefusals();
    testStartsAwayFromLimits();
    testLineIsolationTruthTable();
    testReadAgeBackstop();
    testStopOfInputStartedMotion();
    testStopWhileArmedRefusesTheOn();
    testDisarmDuringStagingReportsTheStageEvidence();
    testDisarmAndStuckPort();
    testPortFailures();
    testOnFailureAfterEdge();
    testShowFailureAfterPreflight();
    testDebugOverwriteWithoutShow();
    testRecoverDuringVelocityArm();
    testInvalidation();
    testStagingEdgeFailsArm();
    testSecondStartAndUnattributedMotion();
    testDeadlineWithoutTrigger();
    testSampleClosingAfterDeadline();
    testIncompletePostReleaseWindow();
    testRepeatedAbsoluteEndpoint();
    testAbsoluteAndAbsoluteBy();
    testGroupMembers();
    testSharedB1StartWord();
    testArmedGroupCannotSurviveDeclarationChange();
    testGroupTriggerContradictsSelectedFacts();
    testAux1RingWrapIsNotLostEvidence();
    testPtRecordsSelectedByPins();
    testPtNegativeRecords();
    testPtArmRefusalsBeforeTx();
    testPtTriggerChecks();
    testPtStopAndRecordWrites();
    testPtArmTravelBound();
    testTriggerRereadsMemberWords();
    testDisarmDuringPositionRead();
    testTriggerStartSpeedAge();
    testPtGroupMembers();
    testSelectorPermutations();
    testVelocityInputArms();
    testVelocityDeadman();
    testPtDeadman();
    testPvArms();
    testPvGroupMembers();
    std::puts("input_start_app: PASS");
    return 0;
}
