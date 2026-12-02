// SPDX-License-Identifier: MIT
#pragma once
#include "MotorControlRS/VelocityOperation.h"

namespace MotorControlRS { namespace detail {
/** Convert an exact common velocity directly to signed wire words using the
 * supplied words-per-motor-rpm ratio. Quantization error remains in motor rpm.
 * The exact request and the result must fit the symmetric word range. Outputs
 * remain unchanged on error. A profile handles zero speed and sign encoding. */
Status prepareScaledVelocityWord(const VelocityRequest&, const AxisConfig&, const UnitScale& wordsPerRpm,
                                 uint16_t maximumWord, int16_t& word, NativeQuantity& requestedWords,
                                 double& roundingErrorRpm) noexcept;
}}
