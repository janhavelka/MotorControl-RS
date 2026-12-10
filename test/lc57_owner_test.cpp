// SPDX-License-Identifier: MIT
#include "BusOwnerFixture.h"
#include "../examples/common/Lc57RtuValidator.h"
#include "../examples/common/EssRtuValidator.h"
#include <MotorControlRS/profiles/lichuan_lc57bk_rs485/Discovery.h>
#include <cstring>

namespace Lc = MotorControlRS::Lichuan_LC57BK_RS485;
namespace Rtu = MotorControlRSExample::Rtu;
using namespace BusOwnerFixture;
namespace {
Rtu::BusRequest request(const uint8_t* bytes, std::size_t length, uint8_t function,
                        uint16_t first, uint16_t count, uint16_t value = 0) {
    Rtu::BusRequest b;
    b.wire.bytes = bytes; b.wire.length = length;
    b.wire.replyLength = function == 3 ? 5 + count * 2 : 8;
    b.wire.responseTimeoutUs = 10000; b.wire.deadlineUs = 20000;
    b.expected.profile = MotorControlRS::DriveProfile::LICHUAN_LC57BK;
    b.expected.target = 4; b.expected.targetGeneration = 9; b.expected.address = 1;
    b.expected.function = function; b.expected.first = first; b.expected.count = count; b.expected.value = value;
    b.validator = Rtu::lc57Validator();
    return b;
}
void checkAdmission() {
    uint8_t tx[Lc::MAX_REQUEST_LEN];
    auto n = Lc::buildReadRegisters(1, 0x10, 1, tx, sizeof(tx));
    auto b = request(tx, n, 3, 0x10, 1);
    Rig rig; Rtu::RequestId untouched;
    // Both families can read this word. Only the admitted family can validate it.
    b.validator = Rtu::essValidator();
    assert(rig.owner.admit(b, 1000, untouched) == Rtu::BusAdmission::INVALID);
    b.validator = Rtu::lc57Validator(); b.expected.profile = MotorControlRS::DriveProfile::ESS_RS;
    assert(rig.owner.admit(b, 1000, untouched) == Rtu::BusAdmission::INVALID);
    b.expected.profile = MotorControlRS::DriveProfile::LICHUAN_LC57BK;
    ++b.wire.replyLength;
    assert(!b.validator.checkRequest(b.expected, b.wire)); --b.wire.replyLength;
    tx[7] ^= 1; assert(!b.validator.checkRequest(b.expected, b.wire)); tx[7] ^= 1;
    n = Lc::buildWriteSingleRegister(1, 0x2402, 0x40, Lc::SingleWrite::ACTION, tx, sizeof(tx));
    b = request(tx, n, 6, 0x2402, 1, 0x40);
    assert(!b.validator.checkRequest(b.expected, b.wire));
    b.validator = Rtu::lc57Validator(Lc::SingleWrite::ACTION); assert(b.validator.checkRequest(b.expected, b.wire));
    b.validator = Rtu::lc57Validator(Lc::SingleWrite::COMMISSIONING); assert(!b.validator.checkRequest(b.expected, b.wire));
    n = Lc::buildWriteSingleRegister(1, 0x36, 247, Lc::SingleWrite::COMMISSIONING, tx, sizeof(tx));
    b = request(tx, n, 6, 0x36, 1, 247);
    assert(!b.validator.checkRequest(b.expected, b.wire));
    b.validator = Rtu::lc57Validator(Lc::SingleWrite::COMMISSIONING); assert(b.validator.checkRequest(b.expected, b.wire));
    assert(!untouched.owner && rig.fake.writes == 0);
}
void copiedMultipleWrite() {
    uint8_t tx[Lc::MAX_REQUEST_LEN];
    const uint16_t words[] = {4, 0xF123, 0x1234, 1, 2, 3, 4};
    auto b = request(tx, Lc::buildWriteMultipleRegisters(1, 0x240C, words, 7, tx, sizeof(tx)), 0x10, 0x240C, 7);
    assert(b.wire.length == 23);
    Rig rig(2, 2, Lc::MAX_REQUEST_LEN, Lc::MAX_RESPONSE_LEN);
    const auto id = admit(rig, b);
    const std::vector<uint8_t> original(tx, tx + b.wire.length);
    // Overwrite the caller's payload before dispatch. The owner and reply parser use its copy.
    std::memset(tx, 0xFF, sizeof(tx));
    rig.send(); assert(rig.fake.sent.size() == 1 && rig.fake.sent.front() == original);
    std::vector<uint8_t> ack(original.begin(), original.begin() + 6); appendCrc(ack);
    rig.fake.bytes(ack, rig.fake.txEnd + 350); rig.service(rig.fake.txEnd + 1500);
    assert(done(rig, id).outcome == Rtu::Outcome::SUCCESS && !done(rig, id).executionUnknown);
    assert(rig.owner.result(id) && rig.owner.release(id) && !rig.owner.result(id));
    bool rejected = true;
    assert(!b.validator.checkReplyWithRequest(b.expected, tx, sizeof(tx), ack.data(), ack.size(), rejected) && !rejected);
    Rig tooSmall(2, 2, 21, 41);
    b.wire.bytes = original.data(); Rtu::RequestId none;
    assert(tooSmall.owner.admit(b, 1000, none) == Rtu::BusAdmission::INVALID);
}
void localEchoIsNotAReply() {
    uint8_t bytes[8];
    const auto n = Lc::buildWriteSingleRegister(1, 0x2402, 0x40, Lc::SingleWrite::ACTION, bytes, sizeof(bytes));
    auto b = request(bytes, n, 6, 0x2402, 1, 0x40);
    b.validator = Rtu::lc57Validator(Lc::SingleWrite::ACTION);
    b.wire.echo = Rtu::Echo::REQUIRED;
    const std::vector<uint8_t> wire(bytes, bytes + n);
    for (bool answered : {false, true}) {
        Rig rig; const auto id = admit(rig, b);
        rig.send();
        rig.fake.bytes(wire, 1360); // Own bytes during TX; only a later frame can acknowledge.
        if (answered) rig.fake.bytes(wire, rig.fake.txEnd + 350);
        rig.service(20000, 2);
        const auto& c = done(rig, id);
        assert(c.transport.echoBytes == n && c.executionUnknown == !answered);
        assert(c.outcome == (answered ? Rtu::Outcome::SUCCESS : Rtu::Outcome::TRANSPORT));
        assert(rig.fake.writes == 1);
    }
}
void checkedExceptions() {
    MotorControlRS::ReadTarget target; target.id = 4; target.generation = 9; target.address = 1;
    MotorControlRS::ActiveSerialTuple tuple; tuple.known = true; tuple.baud = 19200;
    tuple.dataBits = 8; tuple.stopBits = 1; tuple.parity = MotorControlRS::SerialParity::NONE;
    Lc::PreparedProbe probe;
    assert(Lc::prepareProbe(probe, target, 8, 1000, 20000, tuple));
    const auto b = request(probe.bytes, probe.length, 3, 0x10, 1);
    for (unsigned code : {2, 3, 4, 5, 255}) {
        Rig rig; const auto id = admit(rig, b); rig.send();
        std::vector<uint8_t> reply = {1, 0x83, uint8_t(code)}; appendCrc(reply);
        rig.fake.bytes(reply, rig.fake.txEnd + 350); rig.service(4000);
        const auto& c = done(rig, id);
        assert(c.validation.code == MotorControlRS::Err::EXCEPTION && c.validation.detail == int(code));
        assert(c.outcome == (code <= 4 ? Rtu::Outcome::DEVICE_REJECTED : Rtu::Outcome::CHECKED_EXCEPTION));
        assert(c.executionUnknown == (code > 4) && !rig.owner.needsRecovery() && rig.fake.writes == 1);
        MotorControlRS::ReadEvent e;
        e.target = target; e.operationId = probe.operationId; e.frame = c.raw; e.length = c.transport.rxLength;
        e.earliestUs = c.transport.closureEarliestUs; e.latestUs = c.transport.closureLatestUs;
        e.qualified = c.transport.closureQualified; e.txAccepted = c.transport.txAccepted;
        e.executionUnknown = c.executionUnknown;
        Lc::ProbeObservation out;
        assert(Lc::checkProbe(probe, e, 4000, out));
        assert(out.execution == (code <= 4 ? MotorControlRS::ActionExecution::REJECTED : MotorControlRS::ActionExecution::UNKNOWN));
        assert(out.status.detail == int(code) && !out.rawSubdivisionKnown);
    }
    // Corrupt exceptions interlock the owner; loss likewise never schedules a replay.
    for (bool corrupt : {true, false}) {
        Rig rig; const auto id = admit(rig, b); rig.send();
        if (corrupt) rig.fake.bytes({1, 0x83, 5, 0, 0}, rig.fake.txEnd + 350);
        rig.service(20000, 2);
        const auto& c = done(rig, id);
        assert(c.outcome == (corrupt ? Rtu::Outcome::INVALID_REPLY : Rtu::Outcome::TRANSPORT));
        assert(c.executionUnknown && rig.owner.needsRecovery() && rig.fake.writes == 1);
    }
}
}
int main() {
    checkAdmission();
    copiedMultipleWrite();
    localEchoIsNotAReply();
    checkedExceptions();
}
