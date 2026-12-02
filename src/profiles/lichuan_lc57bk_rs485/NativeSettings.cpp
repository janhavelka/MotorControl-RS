// SPDX-License-Identifier: MIT
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/NativeSettings.h"
#include "MotorControlRS/MoveOperation.h"
#include "MotorControlRS/profiles/lichuan_lc57bk_rs485/Homing.h"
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
    {Field::DI1_POLARITY, "di1-polarity", 0x001F, 0, 1, Unit::NATIVE, Kind::INPUT_POLARITY, false, 0x0001},
    {Field::DI2_POLARITY, "di2-polarity", 0x001F, 0, 1, Unit::NATIVE, Kind::INPUT_POLARITY, false, 0x0002},
    {Field::DI3_POLARITY, "di3-polarity", 0x001F, 0, 1, Unit::NATIVE, Kind::INPUT_POLARITY, false, 0x0004},
    {Field::DI4_POLARITY, "di4-polarity", 0x001F, 0, 1, Unit::NATIVE, Kind::INPUT_POLARITY, false, 0x0008},
    {Field::DI1_FILTER, "di1-filter", 0x0021, 0, 65535, Unit::NATIVE, Kind::NUMBER, false},
    {Field::DI2_FILTER, "di2-filter", 0x0023, 0, 65535, Unit::NATIVE, Kind::NUMBER, false},
    {Field::DI3_FILTER, "di3-filter", 0x0025, 0, 65535, Unit::NATIVE, Kind::NUMBER, false},
    {Field::DI4_FILTER, "di4-filter", 0x0027, 0, 65535, Unit::NATIVE, Kind::NUMBER, false},
    {Field::DI1_FUNCTION, "di1-function", 0x0022, 32, 45, Unit::NATIVE, Kind::INPUT_FUNCTION, false},
    {Field::DI2_FUNCTION, "di2-function", 0x0024, 32, 45, Unit::NATIVE, Kind::INPUT_FUNCTION, false},
    {Field::DI3_FUNCTION, "di3-function", 0x0026, 32, 45, Unit::NATIVE, Kind::INPUT_FUNCTION, false},
    {Field::DI4_FUNCTION, "di4-function", 0x0028, 32, 45, Unit::NATIVE, Kind::INPUT_FUNCTION, false},
    {Field::DO1_POLARITY, "do1-polarity", 0x0020, 0, 1, Unit::NATIVE, Kind::OUTPUT_POLARITY, false, 0x0001},
    {Field::DO2_POLARITY, "do2-polarity", 0x0020, 0, 1, Unit::NATIVE, Kind::OUTPUT_POLARITY, false, 0x0002},
    {Field::DO1_FUNCTION, "do1-function", 0x002F, 1, 19, Unit::NATIVE, Kind::OUTPUT_FUNCTION, false},
    {Field::DO2_FUNCTION, "do2-function", 0x0030, 1, 19, Unit::NATIVE, Kind::OUTPUT_FUNCTION, false},
    {Field::DO1_LEVEL, "do1-level", 0x2400, 0, 1, Unit::NATIVE, Kind::DIGITAL_OUTPUT, false, 0x0001},
    {Field::DO2_LEVEL, "do2-level", 0x2400, 0, 1, Unit::NATIVE, Kind::DIGITAL_OUTPUT, false, 0x0002},
    {Field::DI1_STATE, "di1-state", 0x030B, 0, 1, Unit::NATIVE, Kind::INPUT_STATE, false, 0x0001},
    {Field::DI2_STATE, "di2-state", 0x030B, 0, 1, Unit::NATIVE, Kind::INPUT_STATE, false, 0x0002},
    {Field::DI3_STATE, "di3-state", 0x030B, 0, 1, Unit::NATIVE, Kind::INPUT_STATE, false, 0x0004},
    {Field::DI4_STATE, "di4-state", 0x030B, 0, 1, Unit::NATIVE, Kind::INPUT_STATE, false, 0x0008},
    {Field::DO1_STATE, "do1-state", 0x030D, 0, 1, Unit::NATIVE, Kind::OUTPUT_STATE, false, 0x0001},
    {Field::DO2_STATE, "do2-state", 0x030D, 0, 1, Unit::NATIVE, Kind::OUTPUT_STATE, false, 0x0002},
    {Field::HOME_TIMEOUT, "home-timeout", 0x0016, 0, 65535, Unit::MILLISECONDS, Kind::NUMBER, false},
    {Field::POWER_ON_HOME, "power-on-home", 0x0017, 0, 1, Unit::NATIVE, Kind::SWITCH, true},
    {Field::FOLLOWING_ERROR, "following-error", 0x0019, 1, 60000, Unit::NATIVE, Kind::NUMBER, false},
    {Field::BRAKE_APPLY_DELAY, "brake-apply-delay", 0x001C, 0, 3000, Unit::NATIVE, Kind::NUMBER, false},
    {Field::BRAKE_RELEASE_DELAY, "brake-release-delay", 0x001D, 0, 3000, Unit::NATIVE, Kind::NUMBER, false},
    {Field::CLEAR_ALARM_ON_ENABLE, "clear-alarm-on-enable", 0x001E, 0, 1, Unit::NATIVE, Kind::SWITCH, false},
    {Field::FAULT_DETECTION, "fault-detection", 0x0300, 1, REVIEWED_FAULT_DETECTORS, Unit::NATIVE,
     Kind::DETECTION_MASK, false, REVIEWED_FAULT_DETECTORS},
    {Field::STOP_TIME, "stop-time", 0x2413, 1, 32767, Unit::MILLISECONDS, Kind::NUMBER, false},
    {Field::EMERGENCY_STOP_TIME, "emergency-stop-time", 0x2414, 1, 32767, Unit::MILLISECONDS, Kind::NUMBER, false},
    {Field::DEFAULT_ENABLE, "default-enable", 0x0008, 0, 1, Unit::NATIVE, Kind::SWITCH, false},
    {Field::STORED_ADDRESS, "stored-address", 0x0036, 1, 255, Unit::NATIVE, Kind::NUMBER, false},
};
static_assert(sizeof(FIELDS) / sizeof(*FIELDS) == static_cast<unsigned>(Field::COUNT), "native setting inventory");

bool bitField(Kind kind) {
    return kind == Kind::INPUT_POLARITY || kind == Kind::OUTPUT_POLARITY || kind == Kind::DIGITAL_OUTPUT ||
        kind == Kind::INPUT_STATE || kind == Kind::OUTPUT_STATE;
}

bool inRange(const NativeSettingInfo& field, uint16_t value) {
    if (value < field.minimum || value > field.maximum) return false;
    if (field.kind == Kind::DETECTION_MASK) return (value & ~field.mask) == 0;
    if (field.kind == Kind::INPUT_FUNCTION) return value <= 42 || value == 44 || value == 45;
    if (field.kind == Kind::OUTPUT_FUNCTION)
        return value == 1 || value == 2 || value == 4 || value == 8 || value >= 16;
    return true;
}

bool isInputSetting(Field field) { return field >= Field::DI1_POLARITY && field <= Field::DI4_FUNCTION; }
bool isOutputSetting(Field field) { return field >= Field::DO1_POLARITY && field <= Field::DO2_LEVEL; }

uint8_t inputIndex(Field field) {
    if (field >= Field::DI1_FUNCTION) return static_cast<uint8_t>(field) - static_cast<uint8_t>(Field::DI1_FUNCTION);
    if (field >= Field::DI1_FILTER) return static_cast<uint8_t>(field) - static_cast<uint8_t>(Field::DI1_FILTER);
    return static_cast<uint8_t>(field) - static_cast<uint8_t>(Field::DI1_POLARITY);
}
bool validOutputScope(const OutputScope& output) {
    return output.terminal <= OutputTerminal::DO2 && output.load > OutputLoad::UNDECLARED &&
        output.load <= OutputLoad::BRAKE && output.polarity <= OutputPolarity::NORMALLY_CLOSED;
}

Status requireIo(const NativeSettingRequest& request, const SettingsPrerequisites& facts, Kind kind) {
    bool qualified = false;
    if (isInputSetting(request.field)) {
        const auto mask = 1u << inputIndex(request.field);
        qualified = request.inputWiringQualified && (facts.inputMask & mask) &&
            (kind == Kind::NUMBER || request.expectPrevious);
    } else {
        const auto offset = static_cast<uint8_t>(request.field) - static_cast<uint8_t>(Field::DO1_POLARITY);
        const auto terminal = static_cast<OutputTerminal>(offset % 2);
        qualified = validOutputScope(request.output) && request.output.terminal == terminal;
        if (kind == Kind::OUTPUT_FUNCTION) {
            const bool wantsBrake = request.value == static_cast<uint16_t>(OutputFunction::BRAKE);
            qualified = qualified && request.expectPrevious && wantsBrake == (request.output.load == OutputLoad::BRAKE);
        } else if (kind == Kind::OUTPUT_POLARITY) qualified = qualified && request.expectPrevious;
        else qualified = qualified && request.output.load != OutputLoad::BRAKE;
    }
    return qualified ? Ok() : Status(Err::INVALID_CONFIG, static_cast<int32_t>(MoveError::READINESS),
        "LC57BK terminal update requires the selected fixture, raw input policy or expected prior word");
}

void requireOutput(SettingsContext& settings, const OutputScope& output, OutputFunction function) {
    const auto index = static_cast<uint8_t>(output.terminal);
    settings.outputPolarityMask = static_cast<uint16_t>(1u << index);
    settings.expectedOutputPolarity =
        output.polarity == OutputPolarity::NORMALLY_CLOSED ? settings.outputPolarityMask : 0;
    if (function != OutputFunction::UNKNOWN) {
        settings.requiredRegister = static_cast<uint16_t>(0x002F + index);
        settings.requiredValue = static_cast<uint16_t>(function);
    }
}

bool brakeSetting(Field field) { return field == Field::BRAKE_APPLY_DELAY || field == Field::BRAKE_RELEASE_DELAY; }

bool coveredInput(InputTerminal terminal, uint8_t mask) {
    const auto index = static_cast<uint8_t>(terminal);
    return index < INPUT_COUNT && (mask & (1u << index));
}

Status startupAdmission(const StartupHomeScope& scope, const SettingsPrerequisites& facts) {
    const auto* method = homeMethodInfo(scope.method);
    const auto mask = facts.inputMask;
    if (!scope.qualified || !method || (scope.normallyOpenMask & ~mask) ||
        (method->originInput && !coveredInput(scope.origin, mask)) ||
        (method->limit != InputFunction::UNKNOWN && !coveredInput(scope.limit, mask)) ||
        (method->originInput && method->limit != InputFunction::UNKNOWN && scope.origin == scope.limit) ||
        (method->search == HomeSearch::INDEX &&
         (!scope.indexQualified || facts.qualification.variant != Variant::CLOSED_LOOP_RC)))
        return Status(Err::INVALID_CONFIG, static_cast<int32_t>(MoveError::READINESS),
                      "LC57BK power-on home needs the applicable qualified fixture and stored method");
    return Ok();
}

void requireStartupHome(SettingsContext& settings, const StartupHomeScope& scope) {
    const auto& method = *homeMethodInfo(scope.method);
    settings.requiredRegister = 0x240C;
    settings.requiredValue = static_cast<uint16_t>(scope.method);
    settings.inputPolarityMask = settings.prerequisites.inputMask;
    settings.expectedInputPolarity = scope.normallyOpenMask;
    if (method.originInput)
        settings.requiredInputs[static_cast<uint8_t>(scope.origin)] = static_cast<uint16_t>(InputFunction::ORIGIN);
    if (method.limit != InputFunction::UNKNOWN)
        settings.requiredInputs[static_cast<uint8_t>(scope.limit)] = static_cast<uint16_t>(method.limit);
    if (method.search == HomeSearch::INDEX) {
        settings.secondRegister = 0x0015;
        settings.secondValue = 1;
    }
}

Status admission(const NativeSettingRequest& request, const SettingsPrerequisites& facts, Kind kind) {
    const auto field = request.field;
    const auto variant = facts.qualification.variant;
    if (isInputSetting(field) || isOutputSetting(field)) return requireIo(request, facts, kind);
    if (field == Field::HALF_CURRENT_TIME || field == Field::HALF_CURRENT_RATIO ||
        field == Field::FIR_FILTER || field == Field::VIBRATION || field == Field::ARRIVAL_THRESHOLD ||
        field == Field::HOME_TIMEOUT || field == Field::STOP_TIME || field == Field::EMERGENCY_STOP_TIME) return Ok();
    if (field == Field::FAULT_DETECTION && request.commissioning) return Ok();
    if (!request.commissioning || (variant != Variant::OPEN_LOOP_R && variant != Variant::CLOSED_LOOP_RC))
        return Status(Err::INVALID_CONFIG, static_cast<int32_t>(MoveError::READINESS),
                      "LC57BK setting needs explicit commissioning on a declared motor variant");
    const bool encoderRequired = field == Field::ENCODER_LINES ||
        (field == Field::LOOP_MODE && request.value == static_cast<uint16_t>(SettingLoopMode::CLOSED));
    if ((encoderRequired || field == Field::CLOSED_CURRENT || field == Field::FOLLOWING_ERROR) &&
        variant != Variant::CLOSED_LOOP_RC)
        return Status(Err::UNSUPPORTED, static_cast<int32_t>(MoveError::READINESS),
                      "LC57BK encoder or closed-loop current setting requires RC hardware");
    if (encoderRequired && !request.encoderCalibrated)
        return Status(Err::INVALID_CONFIG, static_cast<int32_t>(MoveError::READINESS),
                      "LC57BK setting requires the actual encoder calibration");
    if (brakeSetting(field) && (!validOutputScope(request.output) || request.output.load != OutputLoad::BRAKE))
        return Status(Err::INVALID_CONFIG, static_cast<int32_t>(MoveError::READINESS),
                      "LC57BK brake delays require the brake output and connected brake");
    if (field == Field::POWER_ON_HOME && request.value == 1) return startupAdmission(request.startupHome, facts);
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
    if (field->kind == Kind::INPUT_STATE || field->kind == Kind::OUTPUT_STATE ||
        request.field == Field::DEFAULT_ENABLE || request.field == Field::STORED_ADDRESS)
        return Status(Err::UNSUPPORTED, 0, "LC57BK field is read-only in ordinary settings");
    const auto admitted = admission(request, facts, field->kind);
    if (!admitted) return admitted;
    if (field->coordinateAffecting && facts.binding.coordinateGeneration == UINT32_MAX)
        return Status(Err::INVALID_CONFIG, 0, "LC57BK coordinate generation exhausted");
    const uint16_t word = bitField(field->kind) ? (request.value ? field->mask : 0) : request.value;
    const auto planned = Detail::prepareSettings(output, field->reg, &word, 1, facts, operation, now, deadline);
    if (!planned) return planned;
    output.expectPrevious = request.expectPrevious;
    output.expectedPrevious = request.expectedPrevious;
    output.coordinateAffecting = field->coordinateAffecting;
    output.candidateMask = field->mask;
    if (isOutputSetting(request.field)) {
        const auto function = field->kind == Kind::DIGITAL_OUTPUT ? OutputFunction::DIGITAL_EXTENSION :
            field->kind == Kind::OUTPUT_POLARITY && request.output.load == OutputLoad::BRAKE ?
            OutputFunction::BRAKE : OutputFunction::UNKNOWN;
        requireOutput(output, request.output, function);
    }
    if (brakeSetting(request.field)) requireOutput(output, request.output, OutputFunction::BRAKE);
    if (request.field == Field::POWER_ON_HOME && request.value == 1) requireStartupHome(output, request.startupHome);
    if (request.field == Field::OPEN_CURRENT || request.field == Field::CLOSED_CURRENT || request.field == Field::FOLLOWING_ERROR) {
        output.requiredRegister = 0x0015;
        output.requiredValue = request.field == Field::OPEN_CURRENT ? 0 : 1;
    }
    if (request.field == Field::FAULT_DETECTION) {
        output.requiredRegister = 0x0015;
        output.modeSensitiveMask = static_cast<uint16_t>(FaultDetector::POSITION_DEVIATION);
    }
    return Ok();
}

Status getNativeSetting(const SettingsContext& context, NativeSetting field, NativeSettingObservation& output) noexcept {
    const auto* info = nativeSettingInfo(field);
    if (!info || context.count != 1 || context.reg != info->reg || !context.readbackKnown)
        return Status(Err::INVALID_CONFIG, 0, "LC57BK setting readback is unavailable");
    NativeSettingObservation next;
    next.binding = context.readbackBinding.read.target.address ? context.readbackBinding : context.prerequisites.binding;
    next.operationId = context.operationId;
    next.field = field;
    next.raw = context.readback[0];
    const auto selected = static_cast<uint16_t>(next.raw & info->mask);
    next.value = bitField(info->kind) ? static_cast<uint16_t>(selected != 0) : selected;
    next.valueKnown = inRange(*info, next.value);
    output = next;
    return Ok();
}

}} // namespace MotorControlRS::Lichuan_LC57BK_RS485
