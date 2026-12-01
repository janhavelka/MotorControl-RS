// SPDX-License-Identifier: MIT
// Method 18 experiment image (standalone 05, wired bench 12 H11). This target
// compiles Homing.cpp with MOTORCONTROLRS_METHOD18_EXPERIMENT; production
// builds keep method 18 UNRESOLVED (homing_test). The experiment requires both
// limit roles so that neither hypothesis' input revokes the home.
#include <MotorControlRS/profiles/ess_rs/Homing.h>
#include <cassert>
#include <cstring>
#include <vector>
using namespace MotorControlRS;
namespace Ess = MotorControlRS::ESS_RS;
#if !MOTORCONTROLRS_METHOD18_EXPERIMENT
#error "this test needs the method 18 experiment flag"
#endif
namespace {
void crc(std::vector<uint8_t>& b) {
    uint16_t value = 0xFFFF;
    for (auto byte : b) {
        value ^= byte;
        for (unsigned n = 0; n < 8; ++n) value = (value & 1) ? (value >> 1) ^ 0xA001 : value >> 1;
    }
    b.push_back(static_cast<uint8_t>(value)); b.push_back(static_cast<uint8_t>(value >> 8));
}
AxisConfig axis() { AxisConfig a; a.target.id = 3; a.target.address = 1; a.target.generation = 4; a.generation = 7; return a; }
Ess::HomePrerequisites prerequisites(uint8_t available, uint16_t rawInputs) {
    Ess::HomePrerequisites p; p.target = axis().target; p.configurationGeneration = 7;
    p.qualifiedMethod = Ess::HomingMethod::METHOD_18; p.qualifiedSearchSpeed = 16;
    p.qualifiedReturnSpeed = 12; p.qualifiedRampTime = 100;
    p.methodQualified = p.nativeRatesQualified = p.nativeRampQualified = p.zeroOffsetQualified = true;
    p.auxiliaryQualified = p.inputsQualified = p.readinessQualified = p.referenceSemanticsQualified = true;
    p.observedUs = 80; p.maximumAgeUs = 1000; p.rawMotion = 3;
    p.observeInputs = true; p.ioObservedUs = p.readbackObservedUs = 80;
    // Bench layout: X0 origin (1), X1 positive limit (2), X2 negative limit (3).
    for (unsigned slot = 0; slot < 3; ++slot) {
        p.inputFunctions[slot] = static_cast<uint16_t>(slot + 1); p.inputWiring[slot] = InputWiring::CONNECTED;
    }
    p.availableInputs = available; p.rawInputs = rawInputs;
    return p;
}
Ess::HomeRequest request() {
    Ess::HomeRequest r; r.configurationGeneration = 7; r.method = Ess::HomingMethod::METHOD_18;
    r.searchSpeed = 16; r.returnSpeed = 12; r.rampTime = 100; return r;
}
ActionOptions options() { ActionOptions o; o.pollIntervalUs = 100; o.maxPolls = 6; return o; }
} // namespace

int main() {
    const auto* method = Ess::homeMethod(Ess::HomingMethod::METHOD_18);
    assert(method && method->support == Ess::HomeSupport::IMPLEMENTED && method->requiredInputs == 6);
    assert(method->moves && !method->requiresIndex && std::strstr(method->reason, "experiment"));
    // Either limit may be active at the start (active branch of either hypothesis).
    for (const uint16_t inputs : {uint16_t(0), uint16_t(2), uint16_t(4)}) {
        Ess::HomeContext c;
        assert(Ess::prepareHome(c, axis(), 12, request(), prerequisites(7, inputs), 100, 10000, options()));
        Ess::PreparedHome work; assert(Ess::nextHome(c, 100, work));
        std::vector<uint8_t> staging = {1,16,0,0x31,0,6,12,0,18,0,16,0,12,0,100,0,0,0,0};
        crc(staging);
        assert(work.function == 16 && work.length == staging.size() &&
               std::memcmp(work.bytes, staging.data(), staging.size()) == 0);
    }
    // Both limit roles are required: a missing negative limit refuses before TX.
    Ess::HomeContext refused;
    const auto status = Ess::prepareHome(refused, axis(), 12, request(), prerequisites(3, 0), 100, 10000, options());
    assert(!status && status.detail == static_cast<int32_t>(Ess::HomeError::INPUT_REQUIRED));
    assert(refused.state == ActionState::EMPTY);
    return 0;
}
