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
    ACCELERATION_FEEDFORWARD, FIR_FILTER, VIBRATION, ARRIVAL_THRESHOLD,
    DI1_POLARITY, DI2_POLARITY, DI3_POLARITY, DI4_POLARITY,
    DI1_FILTER, DI2_FILTER, DI3_FILTER, DI4_FILTER,
    DI1_FUNCTION, DI2_FUNCTION, DI3_FUNCTION, DI4_FUNCTION,
    DO1_POLARITY, DO2_POLARITY, DO1_FUNCTION, DO2_FUNCTION, DO1_LEVEL, DO2_LEVEL,
    DI1_STATE, DI2_STATE, DI3_STATE, DI4_STATE, DO1_STATE, DO2_STATE, COUNT
};
enum class SettingUnit : uint8_t { NATIVE, LINES, PULSES_PER_TURN };
enum class SettingKind : uint8_t {
    NUMBER, SWITCH, RAW_LEVEL, LOOP_MODE, INPUT_POLARITY, OUTPUT_POLARITY,
    INPUT_FUNCTION, OUTPUT_FUNCTION, DIGITAL_OUTPUT, INPUT_STATE, OUTPUT_STATE
};
enum class SettingSwitch : uint16_t { OFF, ON };
enum class SettingLoopMode : uint16_t { OPEN, CLOSED };

enum class OutputTerminal : uint8_t { DO1, DO2, UNSELECTED };
enum class OutputPolarity : uint8_t { NORMALLY_OPEN, NORMALLY_CLOSED };
enum class OutputFunction : uint8_t {
    UNKNOWN, DIGITAL_EXTENSION, ALARM, BRAKE = 4, ARRIVAL = 8, MIRROR_DI1 = 16, MIRROR_DI2, MIRROR_DI3, MIRROR_DI4
};
enum class OutputLoad : uint8_t { UNDECLARED, DISCONNECTED, INDICATOR, CONTROL_INPUT, BRAKE };
/** The caller describes the actual selected output, polarity and load for
 * this update. The owner checks configuration. It cannot infer electrical state. */
struct OutputScope {
    OutputTerminal terminal = OutputTerminal::UNSELECTED;
    OutputLoad load = OutputLoad::UNDECLARED;
    OutputPolarity polarity = OutputPolarity::NORMALLY_OPEN;
};

struct NativeSettingInfo {
    NativeSetting field;
    const char* name;
    uint16_t reg, minimum, maximum;
    SettingUnit unit;
    SettingKind kind;
    bool coordinateAffecting;
    uint16_t mask; ///< Only reviewed bits change when a field shares a word.
    constexpr NativeSettingInfo(NativeSetting id, const char* key, uint16_t address, uint16_t low, uint16_t high,
                                SettingUnit units, SettingKind type, bool coordinates, uint16_t bits = UINT16_MAX)
        : field(id), name(key), reg(address), minimum(low), maximum(high), unit(units), kind(type),
          coordinateAffecting(coordinates), mask(bits) {}
};

/** Returns null for unknown field IDs. Addresses describe the reviewed field;
 * callers cannot select an arbitrary register via the settings operation. */
const NativeSettingInfo* nativeSettingInfo(NativeSetting) noexcept;

struct NativeSettingRequest {
    NativeSetting field = NativeSetting::COUNT;
    bool readOnly = true;
    uint16_t value = 0;
    bool commissioning = false, encoderCalibrated = false;
    bool inputWiringQualified = false; ///< Wiring, permitted raw level and function effects for the selected DI.
    OutputScope output;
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
