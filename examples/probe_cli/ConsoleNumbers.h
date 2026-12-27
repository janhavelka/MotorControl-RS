// SPDX-License-Identifier: MIT
#pragma once
#include <MotorControlRS/Axis.h>
#include <cstdint>
#include <cstring>
#include <limits>

namespace MotorControlRSExample { namespace Probe { namespace ConsoleNumbers {
namespace Core = MotorControlRS;

template<typename UInt>
inline bool number(const char* text, UInt& value) noexcept {
    static_assert(std::numeric_limits<UInt>::is_integer && !std::numeric_limits<UInt>::is_signed,
                  "unsigned decimal input required");
    if (!*text) return false;
    UInt result = 0;
    for (const char* p = text; *p; ++p) {
        if (*p < '0' || *p > '9') return false;
        const UInt digit = static_cast<UInt>(*p - '0');
        if (result > (std::numeric_limits<UInt>::max() - digit) / 10) return false;
        result = static_cast<UInt>(result * 10 + digit);
    }
    value = result; return true;
}

inline const char* unitName(Core::PositionUnit unit) noexcept {
    const char* names[] = {"steps", "fullsteps", "counts", "turn", "deg", "rad", "mm"};
    const auto index = static_cast<unsigned>(unit);
    return index < 7 ? names[index] : "unknown";
}
inline bool positionUnit(const char* text, Core::PositionUnit& output) noexcept {
    for (unsigned i = 0; i < 7; ++i) {
        const auto value = static_cast<Core::PositionUnit>(i);
        if (std::strcmp(text, unitName(value)) == 0) { output = value; return true; }
    }
    return false;
}
inline bool coordinateFrame(const char* text, Core::CoordinateFrame& output) noexcept {
    if (std::strcmp(text, "native") == 0) output = Core::CoordinateFrame::NATIVE;
    else if (std::strcmp(text, "motor") == 0) output = Core::CoordinateFrame::MOTOR;
    else if (std::strcmp(text, "load") == 0) output = Core::CoordinateFrame::LOAD;
    else return false;
    return true;
}
inline bool encoderBasis(const char* text, Core::EncoderBasis& output) noexcept {
    if (!std::strcmp(text, "motor")) output = Core::EncoderBasis::MOTOR_TURN;
    else if (!std::strcmp(text, "load")) output = Core::EncoderBasis::LOAD_TURN;
    else if (!std::strcmp(text, "linear")) output = Core::EncoderBasis::MILLIMETRE;
    else return false;
    return true;
}
inline bool rounding(const char* text, Core::Rounding& output) noexcept {
    if (std::strcmp(text, "exact") == 0) output = Core::Rounding::EXACT;
    else if (std::strcmp(text, "nearest") == 0) output = Core::Rounding::NEAREST;
    else if (std::strcmp(text, "zero") == 0) output = Core::Rounding::TOWARD_ZERO;
    else if (std::strcmp(text, "floor") == 0) output = Core::Rounding::FLOOR;
    else if (std::strcmp(text, "ceil") == 0) output = Core::Rounding::CEIL;
    else return false;
    return true;
}
inline bool anglePath(const char* text, Core::AnglePath& output) noexcept {
    if (std::strcmp(text, "positive") == 0) output = Core::AnglePath::POSITIVE;
    else if (std::strcmp(text, "negative") == 0) output = Core::AnglePath::NEGATIVE;
    else if (std::strcmp(text, "shortest") == 0) output = Core::AnglePath::SHORTEST;
    else return false;
    return true;
}
inline bool halfTurnTie(const char* text, Core::HalfTurnTie& output) noexcept {
    if (std::strcmp(text, "reject") == 0) output = Core::HalfTurnTie::REJECT;
    else if (std::strcmp(text, "positive") == 0) output = Core::HalfTurnTie::POSITIVE;
    else if (std::strcmp(text, "negative") == 0) output = Core::HalfTurnTie::NEGATIVE;
    else return false;
    return true;
}
inline Core::Status allowance(const char* text, double& output) {
    Core::Rational value;
    const auto status = Core::parseExactNumber(text, value);
    if (!status) return status;
    if (value.numerator < 0)
        return Core::Status(Core::Err::INVALID_CONFIG, static_cast<int32_t>(Core::AxisError::INVALID_ARGUMENT), "invalid axis arguments");
    return Core::rationalToDouble(value, output);
}
}}}
