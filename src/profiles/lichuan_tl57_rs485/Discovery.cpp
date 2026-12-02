// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Discovery.h"
#include "../../ProbeEvidence.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {
namespace {
constexpr uint16_t VERSION_WORD = 0x0001; // TL-USER p. 15. The version labels conflict.
}

DiscoveryCapabilities probeCapabilities() noexcept {
    DiscoveryCapabilities caps;
    caps.probe = true; caps.nonChanging = true;
    caps.minimumAddress = 1; caps.maximumAddress = 247;
    caps.probeFirst = VERSION_WORD; caps.probeCount = 1;
    caps.probeRequestBytes = 8; caps.probeReplyBytes = 7; caps.exceptionReplyBytes = 5;
    return caps;
}

Status prepareProbe(PreparedProbe& output, const ReadTarget& target, uint32_t operationId,
                    uint64_t nowUs, uint64_t deadlineUs, const ActiveSerialTuple& activeSerial) noexcept {
    using ProbeDetail::invalid;
    if (!target.id || !target.generation || target.address == 0 || target.address > 247)
        return invalid(ReadError::INVALID_TARGET, "invalid probe target");
    if (!operationId) return invalid(ReadError::INVALID_OPERATION, "zero probe operation id");
    if (deadlineUs <= nowUs) return invalid(ReadError::INVALID_DEADLINE, "expired probe deadline");
    const bool framing = activeSerial.parity == SerialParity::NONE ?
        (activeSerial.stopBits == 1 || activeSerial.stopBits == 2) :
        ((activeSerial.parity == SerialParity::EVEN || activeSerial.parity == SerialParity::ODD) && activeSerial.stopBits == 1);
    if (!activeSerial.known || activeSerial.dataBits != 8 || !framing ||
        (activeSerial.baud != 9600 && activeSerial.baud != 19200 &&
         activeSerial.baud != 38400 && activeSerial.baud != 115200))
        return invalid(ReadError::INVALID_TUPLE, "unsupported or unknown TL57 serial tuple");
    PreparedProbe prepared;
    prepared.target = target; prepared.operationId = operationId;
    prepared.startedUs = nowUs; prepared.deadlineUs = deadlineUs; prepared.activeSerial = activeSerial;
    prepared.length = buildReadRegisters({target.address, VERSION_WORD, 1}, prepared.bytes, sizeof(prepared.bytes));
    if (!prepared.length) return invalid(ReadError::INVALID_STATE, "invalid reviewed probe query");
    output = prepared;
    return Ok();
}

Status checkProbe(const PreparedProbe& prepared, const ReadEvent& event,
                  uint64_t nowUs, ProbeObservation& output) noexcept {
    if (prepared.profile != DriveProfile::LICHUAN_TL57)
        return Status(Err::UNSUPPORTED, 0, "expected TL57 probe profile");
    PreparedProbe expected;
    const Status request = Lichuan_TL57_RS485::prepareProbe(expected, prepared.target, prepared.operationId,
        prepared.startedUs, prepared.deadlineUs, prepared.activeSerial);
    if (!request) return request;
    if (prepared.length != expected.length || std::memcmp(prepared.bytes, expected.bytes, expected.length))
        return ProbeDetail::invalid(ReadError::INVALID_STATE, "probe request snapshot was changed");
    const Status envelope = ProbeDetail::checkEvent(prepared, event, nowUs);
    if (!envelope) return envelope;
    ProbeObservation observed;
    ProbeDetail::observe(prepared, event, nowUs, VERSION_WORD, observed);
    if (event.txAccepted || event.executionUnknown) observed.execution = ActionExecution::UNKNOWN;
    if (observed.outcome == ProbeOutcome::NONE) {
        std::size_t count = 0;
        observed.status = parseRegisters(event.frame, event.length, {prepared.target.address, VERSION_WORD, 1},
                                         &observed.rawVersion, 1, count);
        if (observed.status) {
            observed.outcome = ProbeOutcome::RESPONDER;
            observed.confidence = ProbeConfidence::RESPONDER_ONLY;
            observed.rawVersionKnown = true;
            if (!event.executionUnknown) observed.execution = ActionExecution::ACKNOWLEDGED;
        } else if (observed.status.code == Err::EXCEPTION) {
            observed.outcome = ProbeOutcome::EXCEPTION;
            observed.confidence = ProbeConfidence::RESPONDER_ONLY;
            if (!event.executionUnknown && isDocumentedRejection(static_cast<uint8_t>(observed.status.detail)))
                observed.execution = ActionExecution::REJECTED;
        } else {
            observed.outcome = observed.status.code == Err::FRAME_ERROR && observed.status.detail == static_cast<int>(FrameError::ADDRESS)
                ? ProbeOutcome::MISMATCH : ProbeOutcome::MALFORMED;
        }
    }
    observed.provenance.status = observed.status;
    output = observed;
    return Ok();
}
}} // namespace MotorControlRS::Lichuan_TL57_RS485
