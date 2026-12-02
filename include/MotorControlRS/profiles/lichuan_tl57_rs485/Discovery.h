/** @file Discovery.h
 * @brief Non-changing, bounded TL57-R responsiveness probe.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/ActionOperation.h"
#include "MotorControlRS/Discovery.h"
#include "MotorControlRS/profiles/lichuan_tl57_rs485/Codec.h"

namespace MotorControlRS { namespace Lichuan_TL57_RS485 {

/** Capabilities of the compiled probe. No identity query or firmware mapping is established. */
DiscoveryCapabilities probeCapabilities() noexcept;

/** A documented exception code indicating refusal. Other codes retain unknown execution. */
constexpr bool isDocumentedRejection(uint8_t code) noexcept { return code >= 1 && code <= 4; }

/** Immutable request and binding for one attempt at FC03 0x0001/1. */
struct PreparedProbe {
    DriveProfile profile = DriveProfile::LICHUAN_TL57;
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
};

/** A checked reply proves a responder. The raw version word has no identity or readiness meaning. */
struct ProbeObservation {
    DriveProfile profile = DriveProfile::LICHUAN_TL57;
    ReadTarget target;
    uint32_t operationId = 0;
    ActiveSerialTuple activeSerial;
    ProbeOutcome outcome = ProbeOutcome::NONE;
    ProbeConfidence confidence = ProbeConfidence::NONE;
    ActionExecution execution = ActionExecution::NOT_TRANSMITTED;
    bool rawVersionKnown = false;
    uint16_t rawVersion = 0;
    Status status;
    ProbeEvidence provenance;
};

/** Prepare one query using a declared TL57 baud and framing tuple (TL-USER p. 17).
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

}} // namespace MotorControlRS::Lichuan_TL57_RS485

namespace MotorControlRS {
/** Dispatch this concrete storage only for the TL57 profile. */
inline Status prepareProbe(Lichuan_TL57_RS485::PreparedProbe& output, DriveProfile profile,
        const ReadTarget& target, uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs,
        const ActiveSerialTuple& activeSerial) noexcept {
    if (profile != DriveProfile::LICHUAN_TL57) return Status(Err::UNSUPPORTED, 0, "expected TL57 probe profile");
    return Lichuan_TL57_RS485::prepareProbe(output, target, operationId, nowUs, deadlineUs, activeSerial);
}
/** Check the selected TL57 probe and retain only the evidence this read supplies. */
inline Status checkProbe(const Lichuan_TL57_RS485::PreparedProbe& prepared, const ReadEvent& event,
        uint64_t nowUs, Lichuan_TL57_RS485::ProbeObservation& output) noexcept {
    return Lichuan_TL57_RS485::checkProbe(prepared, event, nowUs, output);
}
} // namespace MotorControlRS
