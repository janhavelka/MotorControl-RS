// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/NativeSettings.h"
#include "MotorControlRS/MoveOperation.h"
#include "SettingsPlan.h"

namespace MotorControlRS { namespace Lichuan_LC57BK_RS485 {
namespace {

using Field = NativeSetting;
using Unit = SettingUnit;
using Kind = SettingKind;

constexpr NativeSettingInfo FIELDS[] = {
    {Field::HALF_CURRENT_TIME, "half-current-time", 0x0002, 0, 15000, Unit::NATIVE, Kind::NUMBER, false},
    {Field::HALF_CURRENT_RATIO, "half-current-ratio", 0x0003, 0, 100, Unit::NATIVE, Kind::NUMBER, false},
    {Field::MOTOR_IDENTIFICATION, "motor-identification", 0x0006, 0, 1, Unit::NATIVE, Kind::SWITCH, false},
    {Field::DIRECTION_LEVEL, "direction-level", 0x0007, 0, 1, Unit::NATIVE, Kind::RAW_LEVEL, true},
    {Field::SUBDIVISION, "subdivision", 0x0010, 200, 60000, Unit::PULSES_PER_TURN, Kind::NUMBER, true},
    {Field::OPEN_CURRENT, "open-current", 0x0011, 1000, 6000, Unit::NATIVE, Kind::NUMBER, false},
    {Field::CLOSED_CURRENT, "closed-current", 0x0012, 1000, 6000, Unit::NATIVE, Kind::NUMBER, false},
    {Field::ENCODER_LINES, "encoder-lines", 0x0013, 1000, 30000, Unit::LINES, Kind::NUMBER, true},
    {Field::LOOP_MODE, "loop-mode", 0x0015, 0, 1, Unit::NATIVE, Kind::LOOP_MODE, true},
    {Field::CURRENT_KP, "current-kp", 0x0009, 50, 5000, Unit::NATIVE, Kind::NUMBER, false},
    {Field::CURRENT_KI, "current-ki", 0x000A, 1, 500, Unit::NATIVE, Kind::NUMBER, false},
    {Field::POSITION_KP, "position-kp", 0x000B, 10, 5000, Unit::NATIVE, Kind::NUMBER, false},
    {Field::VELOCITY_FEEDFORWARD, "velocity-feedforward", 0x000C, 10, 5000, Unit::NATIVE, Kind::NUMBER, false},
    {Field::VELOCITY_KP, "velocity-kp", 0x000D, 10, 5000, Unit::NATIVE, Kind::NUMBER, false},
    {Field::VELOCITY_KI, "velocity-ki", 0x000E, 10, 5000, Unit::NATIVE, Kind::NUMBER, false},
    {Field::ACCELERATION_FEEDFORWARD, "acceleration-feedforward", 0x000F, 10, 5000, Unit::NATIVE, Kind::NUMBER, false},
    {Field::FIR_FILTER, "fir-filter", 0x0014, 1, 512, Unit::NATIVE, Kind::NUMBER, false},
    {Field::VIBRATION, "vibration", 0x001A, 0, 1000, Unit::NATIVE, Kind::NUMBER, false},
    {Field::ARRIVAL_THRESHOLD, "arrival-threshold", 0x001B, 0, 1000, Unit::NATIVE, Kind::NUMBER, false},
};
static_assert(sizeof(FIELDS) / sizeof(*FIELDS) == static_cast<unsigned>(Field::COUNT), "native setting inventory");

bool inRange(const NativeSettingInfo& field, uint16_t value) {
    return value >= field.minimum && value <= field.maximum;
}

Status admission(const NativeSettingRequest& request, Variant variant) {
    const auto field = request.field;
    if (field == Field::HALF_CURRENT_TIME || field == Field::HALF_CURRENT_RATIO ||
        field == Field::FIR_FILTER || field == Field::VIBRATION || field == Field::ARRIVAL_THRESHOLD) return Ok();
    if (!request.commissioning || (variant != Variant::OPEN_LOOP_R && variant != Variant::CLOSED_LOOP_RC))
        return Status(Err::INVALID_CONFIG, static_cast<int32_t>(MoveError::READINESS),
                      "LC57BK setting needs explicit commissioning on a declared motor variant");
    const bool encoderRequired = field == Field::ENCODER_LINES ||
        (field == Field::LOOP_MODE && request.value == static_cast<uint16_t>(SettingLoopMode::CLOSED));
    if ((encoderRequired || field == Field::CLOSED_CURRENT) && variant != Variant::CLOSED_LOOP_RC)
        return Status(Err::UNSUPPORTED, static_cast<int32_t>(MoveError::READINESS),
                      "LC57BK encoder or closed-loop current setting requires RC hardware");
    if (encoderRequired && !request.encoderCalibrated)
        return Status(Err::INVALID_CONFIG, static_cast<int32_t>(MoveError::READINESS),
                      "LC57BK setting requires the actual encoder calibration");
    return Ok();
}

} // namespace

const NativeSettingInfo* nativeSettingInfo(NativeSetting field) noexcept {
    const auto index = static_cast<uint8_t>(field);
    return index < static_cast<uint8_t>(NativeSetting::COUNT) ? &FIELDS[index] : nullptr;
}

Status prepareNativeSetting(SettingsContext& output, const NativeSettingRequest& request,
        const SettingsPrerequisites& facts, uint32_t operation, uint64_t now, uint64_t deadline) noexcept {
    const auto* field = nativeSettingInfo(request.field);
    if (!field) return Status(Err::INVALID_CONFIG, 0, "unknown LC57BK native setting");
    if (request.readOnly) return Detail::prepareSettingsRead(output, field->reg, facts.binding, operation, now, deadline);
    if (!inRange(*field, request.value))
        return Status(Err::ILLEGAL_VALUE, static_cast<int32_t>(MoveError::OPERATING_LIMIT),
                      "LC57BK setting is outside the documented range");
    const auto admitted = admission(request, facts.qualification.variant);
    if (!admitted) return admitted;
    if (field->coordinateAffecting && facts.binding.coordinateGeneration == UINT32_MAX)
        return Status(Err::INVALID_CONFIG, 0, "LC57BK coordinate generation exhausted");
    const auto planned = Detail::prepareSettings(output, field->reg, &request.value, 1, facts, operation, now, deadline);
    if (!planned) return planned;
    output.expectPrevious = request.expectPrevious;
    output.expectedPrevious = request.expectedPrevious;
    output.coordinateAffecting = field->coordinateAffecting;
    if (request.field == Field::OPEN_CURRENT || request.field == Field::CLOSED_CURRENT) {
        output.requiredRegister = 0x0015;
        output.requiredValue = request.field == Field::CLOSED_CURRENT ? 1 : 0;
    }
    return Ok();
}

Status getNativeSetting(const SettingsContext& context, NativeSetting field, NativeSettingObservation& output) noexcept {
    const auto* info = nativeSettingInfo(field);
    if (!info || context.count != 1 || context.reg != info->reg || !context.readbackKnown)
        return Status(Err::INVALID_CONFIG, 0, "LC57BK setting readback is unavailable");
    NativeSettingObservation next;
    next.binding = context.prerequisites.binding;
    next.operationId = context.operationId;
    next.field = field;
    next.raw = next.value = context.readback[0];
    next.valueKnown = inRange(*info, next.value);
    output = next;
    return Ok();
}

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
