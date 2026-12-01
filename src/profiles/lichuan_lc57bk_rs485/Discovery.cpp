// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Discovery.h"
#include "../../ProbeEvidence.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {
namespace {
constexpr uint16_t SUBDIVISION = 0x0010; // LC-USER p6, configuration read, no documented consuming effect.
}

DiscoveryCapabilities probeCapabilities() noexcept {
    DiscoveryCapabilities caps;
    caps.probe = true; caps.nonChanging = true;
    caps.minimumAddress = 1; caps.maximumAddress = 247;
    caps.probeFirst = SUBDIVISION; caps.probeCount = 1;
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
    if (!activeSerial.known || activeSerial.dataBits != 8 || activeSerial.parity != SerialParity::NONE ||
        activeSerial.stopBits != 1 || (activeSerial.baud != 9600 && activeSerial.baud != 19200 && activeSerial.baud != 38400))
        return invalid(ReadError::INVALID_TUPLE, "LC57BK requires a declared 9600/19200/38400 8N1 tuple");
    PreparedProbe prepared;
    prepared.target = target; prepared.operationId = operationId;
    prepared.startedUs = nowUs; prepared.deadlineUs = deadlineUs; prepared.activeSerial = activeSerial;
    prepared.length = buildReadRegisters(target.address, SUBDIVISION, 1, prepared.bytes, sizeof(prepared.bytes));
    if (!prepared.length) return invalid(ReadError::INVALID_STATE, "invalid reviewed probe query");
    output = prepared;
    return Ok();
}

Status checkProbe(const PreparedProbe& prepared, const ReadEvent& event,
                  uint64_t nowUs, ProbeObservation& output) noexcept {
    if (prepared.profile != DriveProfile::LICHUAN_LC57BK)
        return Status(Err::UNSUPPORTED, 0, "expected LC57BK probe profile");
    PreparedProbe expected;
    const Status request = Lichuan_LC57BK_RS485::prepareProbe(expected, prepared.target, prepared.operationId,
        prepared.startedUs, prepared.deadlineUs, prepared.activeSerial);
    if (!request) return request;
    if (prepared.length != expected.length || std::memcmp(prepared.bytes, expected.bytes, expected.length))
        return ProbeDetail::invalid(ReadError::INVALID_STATE, "probe request snapshot was changed");
    const Status envelope = ProbeDetail::checkEvent(prepared, event, nowUs);
    if (!envelope) return envelope;
    ProbeObservation observed;
    ProbeDetail::observe(prepared, event, nowUs, SUBDIVISION, observed);
    if (event.txAccepted || event.executionUnknown) observed.execution = ActionExecution::UNKNOWN;
    if (observed.outcome == ProbeOutcome::NONE) {
        std::size_t count = 0;
        observed.status = parseRegisters(event.frame, event.length, prepared.target.address, SUBDIVISION, 1,
                                         &observed.rawSubdivision, 1, count, &observed.provenance.frameError);
        if (observed.status) {
            observed.outcome = ProbeOutcome::RESPONDER;
            observed.confidence = ProbeConfidence::RESPONDER_ONLY;
            observed.rawSubdivisionKnown = true;
            if (!event.executionUnknown) observed.execution = ActionExecution::ACKNOWLEDGED;
        } else if (observed.status.code == Err::EXCEPTION) {
            observed.outcome = ProbeOutcome::EXCEPTION;
            observed.confidence = ProbeConfidence::RESPONDER_ONLY;
            if (!event.executionUnknown && isDocumentedRejection(static_cast<uint8_t>(observed.status.detail)))
                observed.execution = ActionExecution::REJECTED;
        } else {
            observed.outcome = observed.provenance.frameError == FrameError::ADDRESS
                ? ProbeOutcome::MISMATCH : ProbeOutcome::MALFORMED;
        }
    }
    observed.provenance.status = observed.status;
    output = observed;
    return Ok();
}
}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
