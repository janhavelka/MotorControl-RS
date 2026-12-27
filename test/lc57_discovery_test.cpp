// SPDX-License-Identifier: MIT
#include "TestCrc.h"
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Discovery.h>
#include <MotorControlRS/profiles/ess_rs/Discovery.h>
#include <cassert>
#include <cstring>
#include <initializer_list>

namespace Lc = MotorControlRS::Lichuan_LC57BK_RS485;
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
    assert(discoveryProfileCount() == 3);
    bool essSeen = false, lcSeen = false;
    for (std::size_t i = 0; i < discoveryProfileCount(); ++i) {
        DiscoveryProfile profile;
        DiscoveryCapabilities caps;
        assert(getDiscoveryProfile(i, profile) && getDiscoveryCapabilities(profile.profile, caps));
        assert(caps.probe && caps.nonChanging && !caps.exactModel && !caps.firmware);
        assert(caps.minimumAddress == 1 && caps.maximumAddress == 247 && caps.probeRequestBytes == 8);
        assert(caps.probeReplyBytes == 7 && caps.exceptionReplyBytes == 5 && caps.probeCount == 1);
        if (profile.profile == DriveProfile::ESS_RS) {
            assert(!essSeen && profile.manufacturer == Manufacturer::STEPPERONLINE);
            assert(!std::strcmp(profile.manufacturerId, "stepperonline") && !std::strcmp(profile.manufacturerName, "STEPPERONLINE"));
            assert(!std::strcmp(profile.profileId, "ess_rs") && !std::strcmp(profile.profileName, "ESS-RS"));
            assert(profile.qualifiedReleaseSubset && caps.identity && caps.probeHardwareTested);
            assert(caps.probeFirst == 0 && caps.identityFirst == 0 && caps.identityCount == 4);
            essSeen = true;
        } else if (profile.profile == DriveProfile::LICHUAN_LC57BK) {
            assert(!lcSeen && profile.profile == DriveProfile::LICHUAN_LC57BK && profile.manufacturer == Manufacturer::LICHUAN);
            assert(!std::strcmp(profile.manufacturerId, "lichuan") && !std::strcmp(profile.manufacturerName, "Lichuan"));
            assert(!std::strcmp(profile.profileId, "lichuan_lc57bk_rs485") && !std::strcmp(profile.profileName, "LC57BK-R/RC RS485"));
            assert(!profile.qualifiedReleaseSubset && !caps.identity && !caps.identityFirst && !caps.identityCount &&
                !caps.probeHardwareTested && caps.probeFirst == 0x0010);
            lcSeen = true;
        }
    }
    assert(essSeen && lcSeen);
    Lc::PreparedProbe lc;
    ESS_RS::PreparedProbe ess;
    // Both concrete storage types reject foreign/unknown profiles without publishing bytes.
    for (DriveProfile profile : {DriveProfile::ESS_RS, DriveProfile::LICHUAN_TL57, DriveProfile::UNKNOWN}) {
        assert(MotorControlRS::prepareProbe(lc, profile, target(), 1, 100, 1000, tuple()).code == Err::UNSUPPORTED);
        assert(lc.length == 0 && !lc.operationId);
    }
    for (DriveProfile profile : {DriveProfile::LICHUAN_LC57BK, DriveProfile::LICHUAN_TL57, DriveProfile::UNKNOWN}) {
        assert(MotorControlRS::prepareProbe(ess, profile, target(), 1, 100, 1000, tuple()).code == Err::UNSUPPORTED);
        assert(ess.length == 0 && !ess.operationId);
    }
    for (auto baud : {4800, 115200, 57600, 0}) assert(!Lc::prepareProbe(lc, target(), 1, 100, 1000, tuple(baud)));
    for (unsigned change = 0; change < 4; ++change) {
        auto bad = tuple();
        if (change == 0) bad.known = false;
        if (change == 1) bad.dataBits = 7;
        if (change == 2) bad.parity = SerialParity::EVEN;
        if (change == 3) bad.stopBits = 2;
        assert(!Lc::prepareProbe(lc, target(), 1, 100, 1000, bad));
    }
    for (auto baud : {9600, 19200, 38400}) {
        assert(MotorControlRS::prepareProbe(lc, DriveProfile::LICHUAN_LC57BK, target(), 1, 100, 1000, tuple(baud)));
        const uint8_t expected[] = {1, 3, 0, 0x10, 0, 1, 0x85, 0xCF};
        assert(lc.length == sizeof(expected) && !std::memcmp(lc.bytes, expected, sizeof(expected)));
    }
}
void seal(uint8_t* bytes, std::size_t length) {
    const uint16_t crc = TestCrc::modbus(bytes, length - 2);
    bytes[length - 2] = uint8_t(crc); bytes[length - 1] = uint8_t(crc >> 8);
}
void probeEvidence() {
    Lc::PreparedProbe p;
    assert(Lc::prepareProbe(p, target(), 17, 100, 1000, tuple()));
    Lc::ProbeObservation out;
    ReadEvent e; e.target = target(); e.operationId = 17; e.qualified = true;
    e.earliestUs = 499; e.latestUs = 500; e.txAccepted = 8;
    uint8_t response[] = {1, 3, 2, 0x4e, 0xea, 0, 0}; seal(response, sizeof(response));
    e.frame = response; e.length = sizeof(response);
    assert(MotorControlRS::checkProbe(p, e, 1200, out));
    assert(out.outcome == ProbeOutcome::RESPONDER && out.confidence == ProbeConfidence::RESPONDER_ONLY);
    assert(out.rawSubdivisionKnown && out.rawSubdivision == 0x4EEA && out.execution == ActionExecution::ACKNOWLEDGED);
    assert(out.provenance.qualified && out.provenance.first == 0x10 && out.provenance.length == 7);
    for (unsigned code : {2, 3, 4, 5, 255}) {
        uint8_t exception[] = {1, 0x83, uint8_t(code), 0, 0}; seal(exception, sizeof(exception));
        e.frame = exception; e.length = sizeof(exception);
        assert(Lc::checkProbe(p, e, 500, out));
        assert(out.status.code == Err::EXCEPTION && out.status.detail == int(code) && !out.rawSubdivisionKnown);
        assert(out.outcome == ProbeOutcome::EXCEPTION && out.confidence == ProbeConfidence::RESPONDER_ONLY);
        assert(out.execution == (code <= 4 ? ActionExecution::REJECTED : ActionExecution::UNKNOWN));
        assert(!out.provenance.executionUnknown && !std::memcmp(out.provenance.raw, exception, 5));
    }
    e.frame = response; e.length = sizeof(response);
    for (unsigned change = 0; change < 6; ++change) {
        ReadEvent bad = e;
        Lc::PreparedProbe request = p;
        if (change == 0) bad.txAccepted = 7;
        if (change == 1) ++bad.target.generation;
        if (change == 2) ++bad.operationId;
        if (change == 3) ++bad.step;
        if (change == 4) request.profile = DriveProfile::ESS_RS;
        if (change == 5) request.bytes[2] ^= 1;
        assert(!Lc::checkProbe(request, bad, 500, out));
        assert(out.outcome == ProbeOutcome::EXCEPTION && out.status.detail == 255);
    }
    response[6] ^= 1;
    assert(Lc::checkProbe(p, e, 500, out) && out.outcome == ProbeOutcome::MALFORMED);
    assert(out.status.code == Err::CRC_ERROR && out.execution == ActionExecution::UNKNOWN);
    uint8_t overlong[12] = {};
    e.frame = overlong; e.length = sizeof(overlong);
    assert(Lc::checkProbe(p, e, 500, out) && out.outcome == ProbeOutcome::MALFORMED);
    assert(out.provenance.receivedLength == sizeof(overlong) && out.provenance.length == sizeof(out.provenance.raw));
    e.qualified = false; e.earliestUs = 0; e.latestUs = 0;
    assert(Lc::checkProbe(p, e, 500, out) && out.outcome == ProbeOutcome::TIMING_UNQUALIFIED);
    e.frame = nullptr; e.length = 0; e.kind = ReadEventKind::DEADLINE;
    assert(Lc::checkProbe(p, e, 1000, out) && out.outcome == ProbeOutcome::NO_RESPONSE);
    e.txAccepted = 0; e.kind = ReadEventKind::CANCEL;
    assert(Lc::checkProbe(p, e, 500, out) && out.execution == ActionExecution::NOT_TRANSMITTED);
}
}
int main() {
    inventoryAndGuards();
    probeEvidence();
}
