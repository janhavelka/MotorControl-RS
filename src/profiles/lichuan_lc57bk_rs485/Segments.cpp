// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Segments.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {
namespace {

Status validate(const SegmentCandidate& candidate) {
    if (!validSegment(candidate.index) || !validSegment(candidate.successor))
        return Status(Err::INVALID_CONFIG, 0, "LC57BK segment index must be 0..7");
    if (candidate.automatic)
        return Status(Err::UNSUPPORTED, 0, "LC57BK automatic segment transitions are unqualified");
    if (candidate.targetBits > POSITION_MAX_WORD)
        return Status(Err::UNSUPPORTED, 0, "LC57BK negative segment target encoding is unresolved");
    if (candidate.speedRpm > 3000 || !candidate.accelerationMs || candidate.accelerationMs > 32767 ||
        !candidate.decelerationMs || candidate.decelerationMs > 32767)
        return Status(Err::ILLEGAL_VALUE, 0, "LC57BK segment speed or time exceeds the documented range");
    return Ok();
}

} // namespace

Status encodeSegment(const SegmentCandidate& candidate, uint16_t (&words)[SEGMENT_WORDS]) noexcept {
    const auto checked = validate(candidate);
    if (!checked) return checked;
    words[0] = static_cast<uint16_t>((candidate.relative ? POSITION_RELATIVE_MODE : 0) |
                                    (static_cast<uint16_t>(candidate.successor) << 8));
    words[1] = static_cast<uint16_t>(candidate.targetBits);
    words[2] = static_cast<uint16_t>(candidate.targetBits >> 16);
    words[3] = candidate.speedRpm;
    words[4] = candidate.accelerationMs;
    words[5] = candidate.decelerationMs;
    words[6] = candidate.delayMs;
    return Ok();
}

Status decodeSegment(const SegmentObservation& observed, SegmentCandidate& output) noexcept {
    if (observed.rawMode & ~(POSITION_RELATIVE_MODE | POSITION_SUCCESSOR_MASK | SEGMENT_AUTOMATIC))
        return Status(Err::UNSUPPORTED, 0, "LC57BK segment contains undocumented mode bits");
    SegmentCandidate next;
    next.index = static_cast<SegmentIndex>(observed.segment);
    next.relative = (observed.rawMode & POSITION_RELATIVE_MODE) != 0;
    next.successor = static_cast<SegmentIndex>((observed.rawMode & POSITION_SUCCESSOR_MASK) >> 8);
    next.automatic = (observed.rawMode & SEGMENT_AUTOMATIC) != 0;
    next.targetBits = joinPositionWords(observed.target.low, observed.target.high);
    next.speedRpm = observed.speedRpm;
    next.accelerationMs = observed.rawAccelerationTime;
    next.decelerationMs = observed.rawDecelerationTime;
    next.delayMs = observed.rawDelay;
    const auto checked = validate(next);
    if (checked) output = next;
    return checked;
}

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
