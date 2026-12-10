/** @file Segments.h
 * @brief ESS indexed stored records. Configuration never starts execution.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/profiles/ess_rs/DriverSettings.h"

namespace MotorControlRS { namespace ESS_RS {
constexpr uint8_t SEGMENT_RECORD_COUNT = 16;
enum class SegmentKind : uint8_t { POSITION, SPEED, START_SPEED };
/** Raw native words; targets are in pulses. The PT target pair (order 0) and the PV
 * speed are two's complement (wired bench 21); the start-speed sign is unresolved.
 * PT records contain a reserved sixth word which is never read or written.
 * Starting speed is shared by PT/PV, separately from active position speed. */
struct SegmentObservation {
    SegmentKind kind = SegmentKind::POSITION;
    uint8_t index = 1;
    ReadTarget target;
    uint32_t operationId = 0, configurationGeneration = 0, knownFields = 0;
    uint16_t speed = 0, acceleration = 0, deceleration = 0, startSpeed = 0;
    uint16_t pulseWords[2] = {};
    bool pairOrderKnown = false;
    uint32_t pulseBits = 0; ///< Ordered bits; cast to int32_t for the signed target at order 0.
    const char* unresolved = "signed encoding not qualified";
    DriverEvidence provenance;
};
/** These wrappers use DriverContext/nextDriver/advanceDriver, not another
 * sequence. Segment index is 1..16 and all rejected outputs stay unchanged. */
Status prepareSegmentRead(DriverContext&, const ReadTarget&, uint32_t operationId,
    uint32_t configurationGeneration, uint64_t nowUs, uint64_t deadlineUs,
    SegmentKind, uint8_t index) noexcept;
/** Candidate selects SEGMENT_* fields in a matching segment DriverGroup.
 * A stored PT target (SEGMENT_PULSE_TARGET) is written alone as one FC10 of its
 * pair at word order 0, signed within +-DRIVER_LIMIT_MAGNITUDE (DriverSettings.h).
 * PV speeds are signed 16-bit words within -3000..3000; PT speeds, ramps and
 * start speeds are non-negative (a negative start speed stays unresolved).
 * External-trigger inhibition and exact stored
 * baseline must be independently qualified for a stopped-state update. */
Status prepareSegmentSettings(DriverContext&, const ReadTarget&, uint32_t operationId,
    const DriverRequest&, const DriverPrerequisites&, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** No physical units are inferred; words stay raw. A PV speed word is known
 * when it reads -3000..3000 as int16 (cast it to read the sign). The caller may supply
 * independently qualified word order for this exact target/generation. */
Status getSegment(const DriverContext&, SegmentObservation&,
    bool qualifiedWordOrder = false, WordOrder = WordOrder::HIGH_WORD_FIRST) noexcept;
}} // namespace MotorControlRS::ESS_RS
