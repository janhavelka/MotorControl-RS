/** @file Discovery.h
 * @brief Non-changing, bounded LC57BK-R/RC responsiveness probe.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/ActionOperation.h"
#include "MotorControlRS/Discovery.h"
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Codec.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

/** Capabilities of the compiled probe. No identity query or firmware mapping is established. */
DiscoveryCapabilities probeCapabilities() noexcept;

/** Immutable request and binding for one attempt at FC03 0x0010/1. */
struct PreparedProbe {
    DriveProfile profile = DriveProfile::LICHUAN_LC57BK;
    ReadTarget target;
    uint32_t operationId = 0;
    uint64_t startedUs = 0, deadlineUs = 0;
    ActiveSerialTuple activeSerial;
    uint8_t bytes[8] = {};
    std::size_t length = 0;
};

/** Retained frame prefix, closure bounds and transport evidence for the attempted read. */
struct ProbeEvidence {
    uint16_t first = 0, count = 0;
    ReadEventKind event = ReadEventKind::FRAME;
    uint8_t raw[7] = {};
    std::size_t length = 0, receivedLength = 0;
    bool qualified = false;
    uint64_t attemptedUs = 0, earliestUs = 0, latestUs = 0, deliveredUs = 0;
    int32_t transportDetail = 0;
    std::size_t txAccepted = 0;
    bool executionUnknown = false; ///< Supplied transport flag. ProbeObservation::execution applies family evidence.
    Status status;
    FrameError frameError = FrameError::NONE;
};

/** A checked reply proves a responder. The subdivision word has no identity or readiness meaning. */
struct ProbeObservation {
    DriveProfile profile = DriveProfile::LICHUAN_LC57BK;
    ReadTarget target;
    uint32_t operationId = 0;
    ActiveSerialTuple activeSerial;
    ProbeOutcome outcome = ProbeOutcome::NONE;
    ProbeConfidence confidence = ProbeConfidence::NONE;
    ActionExecution execution = ActionExecution::NOT_TRANSMITTED;
    bool rawSubdivisionKnown = false;
    uint16_t rawSubdivision = 0;
    Status status;
    ProbeEvidence provenance;
};

/** Prepare one query using the caller-declared 8N1 tuple at 9600, 19200 or 38400 baud.
 * Target, generation and operation IDs must be nonzero. No serial settings change.
 * Failures leave output unchanged.
 */
Status prepareProbe(PreparedProbe& output, const ReadTarget& target, uint32_t operationId,
                    uint64_t nowUs, uint64_t deadlineUs, const ActiveSerialTuple& activeSerial) noexcept;
/** Correlate and consume one event. Invalid request snapshots or event envelopes leave output
 * unchanged. Consumed outcomes retain local/transport failures and the checked raw exception.
 */
Status checkProbe(const PreparedProbe& prepared, const ReadEvent& event,
                  uint64_t nowUs, ProbeObservation& output) noexcept;

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485

namespace MotorControlRS {
/** Dispatch this concrete storage only for the LC57BK profile. */
inline Status prepareProbe(Lichuan_LC57BK_RS485::PreparedProbe& output, DriveProfile profile,
        const ReadTarget& target, uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs,
        const ActiveSerialTuple& activeSerial) noexcept {
    if (profile != DriveProfile::LICHUAN_LC57BK) return Status(Err::UNSUPPORTED, 0, "expected LC57BK probe profile");
    return Lichuan_LC57BK_RS485::prepareProbe(output, target, operationId, nowUs, deadlineUs, activeSerial);
}
/** Check the selected LC57BK probe and retain only the evidence this read supplies. */
inline Status checkProbe(const Lichuan_LC57BK_RS485::PreparedProbe& prepared, const ReadEvent& event,
        uint64_t nowUs, Lichuan_LC57BK_RS485::ProbeObservation& output) noexcept {
    return Lichuan_LC57BK_RS485::checkProbe(prepared, event, nowUs, output);
}
} // namespace MotorControlRS
