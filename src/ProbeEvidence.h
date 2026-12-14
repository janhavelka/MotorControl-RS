// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/Discovery.h"
#include <cstring>

namespace MotorControlRS { namespace ProbeDetail {
template<class Error>
inline Status invalid(Error reason, const char* message) {
    return Status(Err::INVALID_CONFIG, static_cast<int32_t>(reason), message);
}
inline Status failure(ReadError reason, const char* message) {
    return Status(Err::ILLEGAL_VALUE, static_cast<int32_t>(reason), message);
}
inline bool sameTarget(const ReadTarget& a, const ReadTarget& b) {
    return a.id == b.id && a.address == b.address && a.generation == b.generation;
}
inline bool sameTuple(const ActiveSerialTuple& a, const ActiveSerialTuple& b) {
    return a.known == b.known && a.baud == b.baud && a.dataBits == b.dataBits &&
        a.parity == b.parity && a.stopBits == b.stopBits;
}

template<class Error = ReadError>
inline Status checkReadEvent(const ReadTarget& target, uint32_t operation, uint8_t step,
        uint64_t startedUs, uint64_t deadlineUs, std::size_t txLength,
        const ReadEvent& event, uint64_t nowUs) noexcept {
    if (!sameTarget(target, event.target) || operation != event.operationId || step != event.step)
        return invalid(Error::WRONG_CORRELATION, "read event correlation mismatch");
    if (nowUs < startedUs) return invalid(Error::CLOCK_ERROR, "read clock moved backwards");
    if (event.kind > ReadEventKind::DEADLINE || event.txAccepted > txLength)
        return invalid(Error::INVALID_EVENT, "invalid read event");
    if (event.kind == ReadEventKind::FRAME) {
        if (!event.frame || event.txAccepted != txLength || (event.qualified && (event.earliestUs < startedUs ||
            event.earliestUs > event.latestUs || event.latestUs > nowUs)) ||
            (!event.qualified && (event.earliestUs || event.latestUs)))
            return invalid(Error::INVALID_EVENT, "invalid read frame envelope");
    } else if ((!event.frame && event.length) || event.qualified || event.earliestUs || event.latestUs ||
               (event.kind == ReadEventKind::DEADLINE && nowUs < deadlineUs)) {
        return invalid(Error::INVALID_EVENT, "invalid local read envelope");
    }
    return Ok();
}
template<class Prepared>
Status checkEvent(const Prepared& prepared, const ReadEvent& event, uint64_t nowUs) noexcept {
    return checkReadEvent(prepared.target, prepared.operationId, 0, prepared.startedUs, prepared.deadlineUs,
                          prepared.length, event, nowUs);
}

// Copy bounded evidence before the profile interprets a qualified, on-time frame.
template<class Prepared, class Observation>
void observe(const Prepared& prepared, const ReadEvent& event, uint64_t nowUs, uint16_t first,
             Observation& observed) noexcept {
    observed.profile = prepared.profile; observed.target = prepared.target;
    observed.operationId = prepared.operationId; observed.activeSerial = prepared.activeSerial;
    auto& provenance = observed.provenance;
    provenance.first = first; provenance.count = 1;
    provenance.event = event.kind; provenance.attemptedUs = prepared.startedUs;
    provenance.deliveredUs = nowUs; provenance.transportDetail = event.transportDetail;
    provenance.txAccepted = event.txAccepted; provenance.executionUnknown = event.executionUnknown;
    provenance.qualified = event.qualified;
    provenance.earliestUs = event.earliestUs; provenance.latestUs = event.latestUs;
    if (event.frame) {
        provenance.receivedLength = event.length;
        provenance.length = event.length < sizeof(provenance.raw) ? event.length : sizeof(provenance.raw);
        if (provenance.length) std::memcpy(provenance.raw, event.frame, provenance.length);
    }
    if (event.kind == ReadEventKind::CANCEL) {
        observed.outcome = ProbeOutcome::CANCELLED;
        observed.status = failure(ReadError::CANCELLED, "probe locally cancelled");
    } else if (event.kind == ReadEventKind::TRANSPORT_FAILURE) {
        observed.outcome = ProbeOutcome::TRANSPORT_ERROR;
        observed.status = failure(ReadError::TRANSPORT_FAILURE, "probe transport failed");
    } else if (event.kind == ReadEventKind::DEADLINE) {
        observed.outcome = event.length ? ProbeOutcome::DEADLINE : ProbeOutcome::NO_RESPONSE;
        observed.status = failure(ReadError::DEADLINE_EXPIRED, "probe deadline expired");
    } else if (!event.qualified) {
        observed.outcome = ProbeOutcome::TIMING_UNQUALIFIED;
        observed.status = failure(ReadError::TIMING_UNQUALIFIED, "probe closure timing is unqualified");
    } else if (event.latestUs > prepared.deadlineUs) {
        observed.outcome = ProbeOutcome::DEADLINE;
        observed.status = failure(ReadError::DEADLINE_EXPIRED, "probe closure exceeds deadline");
    }
}
}} // namespace MotorControlRS::ProbeDetail
