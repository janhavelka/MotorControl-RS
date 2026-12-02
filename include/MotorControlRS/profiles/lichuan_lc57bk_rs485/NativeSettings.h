/** @file NativeSettings.h
 * @brief Typed LC57BK native setting descriptors and checked settings operations.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Settings.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {

enum class NativeSetting : uint8_t {
    HALF_CURRENT_TIME, HALF_CURRENT_RATIO, MOTOR_IDENTIFICATION, DIRECTION_LEVEL,
    SUBDIVISION, OPEN_CURRENT, CLOSED_CURRENT, ENCODER_LINES, LOOP_MODE,
    CURRENT_KP, CURRENT_KI, POSITION_KP, VELOCITY_FEEDFORWARD, VELOCITY_KP, VELOCITY_KI,
    ACCELERATION_FEEDFORWARD, FIR_FILTER, VIBRATION, ARRIVAL_THRESHOLD, COUNT
};
enum class SettingUnit : uint8_t { NATIVE, LINES, PULSES_PER_TURN };
enum class SettingKind : uint8_t { NUMBER, SWITCH, RAW_LEVEL, LOOP_MODE };
enum class SettingSwitch : uint16_t { OFF, ON };
enum class SettingLoopMode : uint16_t { OPEN, CLOSED };

struct NativeSettingInfo {
    NativeSetting field;
    const char* name;
    uint16_t reg, minimum, maximum;
    SettingUnit unit;
    SettingKind kind;
    bool coordinateAffecting;
};

/** Returns null for unknown field IDs. Addresses describe the reviewed field;
 * callers cannot select an arbitrary register via the settings operation. */
const NativeSettingInfo* nativeSettingInfo(NativeSetting) noexcept;

struct NativeSettingRequest {
    NativeSetting field = NativeSetting::COUNT;
    bool readOnly = true;
    uint16_t value = 0;
    bool commissioning = false, encoderCalibrated = false;
    bool expectPrevious = false;
    uint16_t expectedPrevious = 0; ///< Complete raw prior word when supplied.
};
struct NativeSettingObservation {
    ActionBinding binding;
    uint32_t operationId = 0;
    NativeSetting field = NativeSetting::COUNT;
    uint16_t raw = 0, value = 0;
    bool valueKnown = false; ///< False for an observed value outside the reviewed semantic range.
};

/** Read without quiescence. Updates require scoped stationary and input
 * inhibition facts, plus the selected field's commissioning prerequisites. */
Status prepareNativeSetting(SettingsContext&, const NativeSettingRequest&, const SettingsPrerequisites&,
                            uint32_t operationId, uint64_t nowUs, uint64_t deadlineUs) noexcept;
/** Extract the checked raw read/readback, including unknown raw values. */
Status getNativeSetting(const SettingsContext&, NativeSetting, NativeSettingObservation&) noexcept;

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
