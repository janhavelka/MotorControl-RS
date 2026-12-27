// SPDX-License-Identifier: MIT
#include "TestCrc.h"
#include <MotorControlRS/profiles/lichuan_tl57_rs485/Discovery.h>
#include <MotorControlRS/profiles/ess_rs/Discovery.h>
#include "../examples/common/Tl57RtuValidator.h"
#include <cassert>
#include <cstring>
#include <initializer_list>

namespace Tl = MotorControlRS::Lichuan_TL57_RS485;
using namespace MotorControlRS;
namespace {
ReadTarget target() {
    ReadTarget t; t.id = 4; t.generation = 9; t.address = 1; return t;
}
ActiveSerialTuple tuple(uint32_t baud = 19200) {
    ActiveSerialTuple t;
    t.known = true; t.baud = baud; t.dataBits = 8; t.parity = SerialParity::NONE; t.stopBits = 1;
    return t;
}
void inventoryAndGuards() {
    DiscoveryProfile profile;
    DiscoveryCapabilities caps;
    assert(getDiscoveryProfile(2, profile) && profile.profile == DriveProfile::LICHUAN_TL57);
    assert(profile.manufacturer == Manufacturer::LICHUAN && !profile.qualifiedReleaseSubset);
    assert(getDiscoveryCapabilities(profile.profile, caps) && caps.nonChanging && caps.probe);
    assert(caps.probeFirst == 1 && caps.probeCount == 1 && !caps.identity && !caps.exactModel &&
           !caps.firmware && !caps.probeHardwareTested);
    Tl::PreparedProbe probe;
    for (auto foreign : {DriveProfile::ESS_RS, DriveProfile::LICHUAN_LC57BK, DriveProfile::UNKNOWN}) {
        assert(MotorControlRS::prepareProbe(probe, foreign, target(), 1, 100, 1000, tuple()).code == Err::UNSUPPORTED);
        assert(!probe.operationId && !probe.length);
    }
    const uint8_t expected[] = {1, 3, 0, 1, 0, 1, 0xd5, 0xca};
    for (unsigned baud : {9600, 19200, 38400, 115200}) {
        for (auto parity : {SerialParity::NONE, SerialParity::EVEN, SerialParity::ODD}) {
            for (unsigned stops : {1, 2}) {
                auto host = tuple(baud); host.parity = parity; host.stopBits = stops;
                const auto ok = Tl::prepareProbe(probe, target(), 1, 100, 1000, host);
                assert(ok.isOk() == (stops == 1 || parity == SerialParity::NONE));
                if (ok) assert(probe.length == sizeof(expected) && !std::memcmp(expected, probe.bytes, sizeof(expected)));
            }
        }
    }
    assert(!Tl::prepareProbe(probe, target(), 2, 100, 1000, tuple(57600)) && probe.operationId == 1);
    auto validator = MotorControlRSExample::Rtu::tl57Validator();
    MotorControlRSExample::Rtu::Expectation binding;
    binding.address = binding.count = binding.first = 1; binding.function = 3;
    MotorControlRSExample::Rtu::Request wire;
    wire.bytes = expected; wire.length = 8; wire.replyLength = 7;
    assert(!validator.checkRequest(binding, wire));
    binding.profile = profile.profile;
    assert(validator.checkRequest(binding, wire));
    ++binding.first; assert(!validator.checkRequest(binding, wire));
    binding.first = 55; binding.function = 16; binding.count = 2;
    const uint16_t words[] = {0xabcd, 0x1234}; uint8_t tx[13];
    wire.bytes = tx; wire.length = Tl::buildWriteMultipleRegisters({1,55,2}, words, tx, sizeof(tx));
    wire.replyLength = 8;
    assert(wire.length == 13 && validator.checkRequest(binding, wire));
    tx[7] ^= 1;
    assert(!validator.checkRequest(binding, wire));
}
void seal(uint8_t* bytes, std::size_t length) {
    const uint16_t crc = TestCrc::modbus(bytes, length - 2);
    bytes[length - 2] = uint8_t(crc); bytes[length - 1] = uint8_t(crc >> 8);
}
void probeEvidence() {
    Tl::PreparedProbe p;
    assert(Tl::prepareProbe(p, target(), 17, 100, 1000, tuple()));
    Tl::ProbeObservation out;
    ReadEvent e; e.target = target(); e.operationId = 17; e.qualified = true;
    e.earliestUs = 499; e.latestUs = 500; e.txAccepted = 8;
    uint8_t response[] = {1, 3, 2, 0x4e, 0xea, 0, 0}; seal(response, sizeof(response));
    e.frame = response; e.length = sizeof(response);
    assert(MotorControlRS::checkProbe(p, e, 1200, out));
    assert(out.outcome == ProbeOutcome::RESPONDER && out.confidence == ProbeConfidence::RESPONDER_ONLY);
    assert(out.rawVersionKnown && out.rawVersion == 0x4EEA && out.execution == ActionExecution::ACKNOWLEDGED);
    assert(out.provenance.qualified && out.provenance.first == 1 && out.provenance.length == 7);
    for (unsigned code : {1, 2, 3, 4, 5, 255}) {
        uint8_t exception[] = {1, 0x83, uint8_t(code), 0, 0}; seal(exception, sizeof(exception));
        e.frame = exception; e.length = sizeof(exception);
        assert(Tl::checkProbe(p, e, 500, out));
        assert(out.status.code == Err::EXCEPTION && out.status.detail == int(code) && !out.rawVersionKnown);
        assert(out.outcome == ProbeOutcome::EXCEPTION && out.confidence == ProbeConfidence::RESPONDER_ONLY);
        assert(out.execution == (code <= 4 ? ActionExecution::REJECTED : ActionExecution::UNKNOWN));
        assert(!out.provenance.executionUnknown && !std::memcmp(out.provenance.raw, exception, 5));
    }
    e.frame = response; e.length = sizeof(response);
    for (unsigned change = 0; change < 6; ++change) {
        ReadEvent bad = e;
        Tl::PreparedProbe request = p;
        if (change == 0) bad.txAccepted = 7;
        if (change == 1) ++bad.target.generation;
        if (change == 2) ++bad.operationId;
        if (change == 3) ++bad.step;
        if (change == 4) request.profile = DriveProfile::ESS_RS;
        if (change == 5) request.bytes[2] ^= 1;
        assert(!Tl::checkProbe(request, bad, 500, out));
        assert(out.outcome == ProbeOutcome::EXCEPTION && out.status.detail == 255);
    }
    response[6] ^= 1;
    assert(Tl::checkProbe(p, e, 500, out) && out.outcome == ProbeOutcome::MALFORMED);
    assert(out.status.code == Err::CRC_ERROR && out.execution == ActionExecution::UNKNOWN);
    uint8_t overlong[12] = {};
    e.frame = overlong; e.length = sizeof(overlong);
    assert(Tl::checkProbe(p, e, 500, out) && out.outcome == ProbeOutcome::MALFORMED);
    assert(out.provenance.receivedLength == sizeof(overlong) && out.provenance.length == sizeof(out.provenance.raw));
    e.qualified = false; e.earliestUs = 0; e.latestUs = 0;
    assert(Tl::checkProbe(p, e, 500, out) && out.outcome == ProbeOutcome::TIMING_UNQUALIFIED);
    e.frame = nullptr; e.length = 0; e.kind = ReadEventKind::DEADLINE;
    assert(Tl::checkProbe(p, e, 1000, out) && out.outcome == ProbeOutcome::NO_RESPONSE);
    e.txAccepted = 0; e.kind = ReadEventKind::CANCEL;
    assert(Tl::checkProbe(p, e, 500, out) && out.execution == ActionExecution::NOT_TRANSMITTED);
}
}
int main() {
    inventoryAndGuards();
    probeEvidence();
}
