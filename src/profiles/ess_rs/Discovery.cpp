// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/ess_rs/Discovery.h"
#include "MotorControlRS/profiles/ess_rs/Registers.h"
#include "../../ProbeEvidence.h"

namespace MotorControlRS { namespace ESS_RS {
namespace {
using ProbeDetail::invalid;
bool validTuple(const ActiveSerialTuple& tuple) {
    return !tuple.known || (tuple.baud && tuple.dataBits >= 5 && tuple.dataBits <= 8 &&
        tuple.parity >= SerialParity::NONE && tuple.parity <= SerialParity::ODD &&
        (tuple.stopBits == 1 || tuple.stopBits == 2));
}
} // namespace

DiscoveryCapabilities probeCapabilities() noexcept {
    DiscoveryCapabilities caps;
    const ReadCapabilities reads = readCapabilities();
    caps.probeHardwareTested = true;
    caps.probe = reads.probe; caps.identity = reads.identity; caps.nonChanging = true;
    caps.minimumAddress = 1; caps.maximumAddress = 247;
    caps.probeRequestBytes = READ_REQUEST_LEN;
    caps.probeReplyBytes = static_cast<uint8_t>(expectedReadRegistersLen(1));
    caps.exceptionReplyBytes = EXCEPTION_RESPONSE_LEN;
    caps.probeFirst = caps.identityFirst = Registers::DRIVER_MODEL;
    caps.probeCount = 1; caps.identityCount = 4;
    return caps;
}
Status prepareProbe(PreparedProbe& output, const ReadTarget& target,
                    uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs,
                    const ActiveSerialTuple& activeSerial) noexcept {
    if (!target.id || !target.generation || !isValidAddress(target.address))
        return invalid(ReadError::INVALID_TARGET, "invalid probe target");
    if (!operationId) return invalid(ReadError::INVALID_OPERATION, "zero probe operation id");
    if (deadlineUs <= nowUs) return invalid(ReadError::INVALID_DEADLINE, "expired probe deadline");
    if (!validTuple(activeSerial)) return invalid(ReadError::INVALID_TUPLE, "invalid observed serial tuple");
    PreparedProbe prepared;
    prepared.target = target; prepared.operationId = operationId;
    prepared.startedUs = nowUs; prepared.deadlineUs = deadlineUs; prepared.activeSerial = activeSerial;
    prepared.length = buildProbe(target.address, prepared.bytes, sizeof(prepared.bytes));
    if (!prepared.length) return invalid(ReadError::INVALID_STATE, "invalid reviewed probe query");
    output = prepared;
    return Ok();
}
Status checkProbe(const PreparedProbe& prepared, const ReadEvent& event,
                  uint64_t nowUs, ProbeObservation& output) noexcept {
    if (prepared.profile != DriveProfile::ESS_RS)
        return Status(Err::UNSUPPORTED, 0, "discovery profile is not implemented");
    PreparedProbe expected;
    const Status valid = ESS_RS::prepareProbe(expected, prepared.target, prepared.operationId,
        prepared.startedUs, prepared.deadlineUs, prepared.activeSerial);
    if (!valid) return valid;
    if (prepared.length != expected.length || std::memcmp(prepared.bytes, expected.bytes, expected.length))
        return invalid(ReadError::INVALID_STATE, "probe request snapshot was changed");
    const Status envelope = ProbeDetail::checkEvent(prepared, event, nowUs);
    if (!envelope) return envelope;
    ProbeObservation observed;
    ProbeDetail::observe(prepared, event, nowUs, Registers::DRIVER_MODEL, observed);
    ReadStepObservation& provenance = observed.provenance;
    if (observed.outcome == ProbeOutcome::NONE) {
        uint16_t model = 0;
        observed.status = parseProbe(event.frame, event.length, prepared.target.address,
            model, &provenance.frameError);
        if (observed.status) {
            observed.outcome = ProbeOutcome::RESPONDER;
            observed.confidence = ProbeConfidence::RESPONDER_MODEL_UNRESOLVED;
            observed.rawModelKnown = true; observed.rawModel = model;
        } else if (observed.status.code == Err::EXCEPTION) {
            observed.outcome = ProbeOutcome::EXCEPTION;
            observed.confidence = ProbeConfidence::RESPONDER_ONLY;
        } else {
            observed.outcome = provenance.frameError == FrameError::ADDRESS
                ? ProbeOutcome::MISMATCH : ProbeOutcome::MALFORMED;
        }
    }
    provenance.status = observed.status;
    output = observed;
    return Ok();
}
}} // namespace MotorControlRS::ESS_RS
