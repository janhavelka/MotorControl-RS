/** @file Segments.h
 * @brief Native LC57BK segment records and single-segment commands.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Reads.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

enum class SegmentIndex : uint8_t { S0, S1, S2, S3, S4, S5, S6, S7 };
constexpr uint8_t SEGMENT_WORDS = 7;
constexpr uint16_t POSITION_RELATIVE_MODE = 0x0080;
constexpr uint16_t POSITION_SUCCESSOR_MASK = 0x0700;
constexpr uint16_t SEGMENT_AUTOMATIC = 0x8000;
constexpr uint32_t POSITION_MAX_WORD = 0x7FFFFFFFu;

/** The target is a native nonnegative word pair. The delay is a native
 * millisecond setting for transition; it is not a completion witness. */
struct SegmentCandidate {
    SegmentIndex index = SegmentIndex::S0;
    bool relative = false, automatic = false;
    SegmentIndex successor = SegmentIndex::S0;
    uint32_t targetBits = 0;
    uint16_t speedRpm = 0, accelerationMs = 0, decelerationMs = 0, delayMs = 0;
};

constexpr bool validSegment(SegmentIndex index) noexcept {
    return static_cast<uint8_t>(index) < SEGMENT_COUNT;
}
constexpr uint16_t segmentAddress(SegmentIndex index) noexcept {
    return validSegment(index) ? static_cast<uint16_t>(0x2600 + 8 * static_cast<uint8_t>(index)) : 0;
}

/** Validate the full candidate before publishing any words. Automatic
 * transitions are guarded until a bounded path policy is established. */
Status encodeSegment(const SegmentCandidate&, uint16_t (&words)[SEGMENT_WORDS]) noexcept;
/** Decode a checked observation. Candidate output is unchanged for an
 * unsupported record. The original observation retains every raw word. */
Status decodeSegment(const SegmentObservation&, SegmentCandidate&) noexcept;

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
