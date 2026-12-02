// SPDX-License-Identifier: MIT
#include "ProbeConsole.h"
#include "ConsoleNumbers.h"
#include "ConsoleReport.h"
#include <cstring>

namespace MotorControlRSExample { namespace Probe {
namespace {
namespace LC = MotorControlRS::Lichuan_LC57BK_RS485;
namespace Core = MotorControlRS;
using namespace ConsoleReport;

bool wordNumber(const char* text, uint16_t& output) {
    uint32_t value = 0;
    if (!ConsoleNumbers::number(text, value) || value > UINT16_MAX) return false;
    output = static_cast<uint16_t>(value);
    return true;
}

bool qualifiedScale(const char* text, Core::UnitScale& output) {
    Core::Rational value;
    if (!Core::parseExactNumber(text, value) || value.numerator <= 0 ||
        value.numerator > UINT32_MAX || value.denominator > UINT32_MAX) return false;
    output = Core::UnitScale(static_cast<uint32_t>(value.numerator),
        static_cast<uint32_t>(value.denominator), Core::ScaleSource::QUALIFIED);
    return true;
}

bool fixtureInputs(const char* mask, const char* value, uint8_t& expectedMask, uint8_t& expectedValue) {
    uint32_t rawMask = 0, rawValue = 0;
    if (!ConsoleNumbers::number(mask, rawMask) || !ConsoleNumbers::number(value, rawValue) ||
        rawMask > 15 || (rawValue & ~rawMask)) return false;
    expectedMask = static_cast<uint8_t>(rawMask);
    expectedValue = static_cast<uint8_t>(rawValue);
    return true;
}

bool optionalInputs(char** args, std::size_t count, std::size_t& next, uint8_t& mask, uint8_t& value) {
    if (next >= count || std::strcmp(args[next], "inputs")) return true;
    if (count - next < 3 || !fixtureInputs(args[next + 1], args[next + 2], mask, value)) return false;
    next += 3;
    return true;
}

bool commonPositionOption(char* token, Lc57PositionCommand& request) {
    char* value = std::strchr(token, '=');
    if (!value) return false;
    *value++ = '\0';
    auto& units = request.axis.units;
    auto& target = request.move.position;
    if (!std::strcmp(token, "gear")) return qualifiedScale(value, units.motorTurnsPerLoadTurn);
    if (!std::strcmp(token, "fullsteps")) return qualifiedScale(value, units.fullStepsPerMotorTurn);
    if (!std::strcmp(token, "lead")) return qualifiedScale(value, units.millimetresPerLoadTurn);
    if (!std::strcmp(token, "encoder")) {
        request.facts.encoderPositionQualified = qualifiedScale(value, units.encoder.countsPerUnit);
        return request.facts.encoderPositionQualified;
    }
    if (!std::strcmp(token, "encoder-source"))
        return ConsoleNumbers::number(value, units.encoder.sourceId) && units.encoder.sourceId != 0;
    if (!std::strcmp(token, "encoder-basis")) return ConsoleNumbers::encoderBasis(value, units.encoder.basis);
    const bool encoderOrigin = !std::strcmp(token, "encoder-origin");
    if (encoderOrigin || !std::strcmp(token, "origin")) {
        Core::Rational origin;
        if (!Core::parseExactNumber(value, origin) || origin.denominator != 1) return false;
        if (encoderOrigin) {
            request.axis.encoderOriginKnown = true;
            request.axis.encoderOriginNative = origin.numerator;
            request.axis.encoderOriginSource = Core::ScaleSource::QUALIFIED;
        } else {
            request.axis.originKnown = true;
            request.axis.originNative = origin.numerator;
            request.axis.originSource = Core::ScaleSource::QUALIFIED;
        }
        return true;
    }
    const bool encoderPolarity = !std::strcmp(token, "encoder-polarity");
    if (encoderPolarity || !std::strcmp(token, "polarity")) {
        auto& polarity = encoderPolarity ? units.encoder.polarity : units.commandPolarity;
        if (!std::strcmp(value, "1")) polarity = 1;
        else if (!std::strcmp(value, "-1")) polarity = -1;
        else return false;
        return true;
    }
    if (!std::strcmp(token, "approx")) {
        target.approximate = target.unit == Core::PositionUnit::RADIANS &&
            ConsoleNumbers::allowance(value, target.maximumApproximationError) && target.maximumApproximationError > 0;
        return target.approximate;
    }
    char* second = std::strchr(value, ':');
    if (!second) return false;
    *second++ = '\0';
    if (!std::strcmp(token, "inputs"))
        return fixtureInputs(value, second, request.facts.inputMask, request.facts.inputValue);
    if (!std::strcmp(token, "endpoint") && !std::strcmp(value, "encoder")) {
        request.facts.endpointSource = LC::EndpointSource::ENCODER;
        return ConsoleNumbers::number(second, request.facts.encoderToleranceNative);
    }
    if (!std::strcmp(token, "path")) return target.wrapped &&
        ConsoleNumbers::anglePath(value, target.path) && ConsoleNumbers::halfTurnTie(second, target.tie);
    if (!std::strcmp(token, "round")) return ConsoleNumbers::rounding(value, target.rounding) &&
        ConsoleNumbers::allowance(second, target.maximumQuantizationError);
    return false;
}

bool positionRamps(char** args, Lc57PositionCommand& request) {
    auto& segment = request.position.segment;
    auto& limits = request.facts.limits;
    return wordNumber(args[0], segment.speedRpm) && wordNumber(args[1], segment.accelerationMs) &&
        wordNumber(args[2], segment.decelerationMs) && wordNumber(args[3], limits.maximumRpm) &&
        wordNumber(args[4], limits.minimumRampMs);
}

bool parseNativePosition(char** args, std::size_t count, Lc57PositionCommand& request, std::size_t& next) {
    if (count < 11 || !positionRamps(args + 4, request) || std::strcmp(args[10], "triggers-inhibited")) return false;
    auto& segment = request.position.segment;
    if (!std::strcmp(args[2], "rel")) segment.mode = LC::POSITION_RELATIVE_MODE;
    else if (std::strcmp(args[2], "abs")) return false;
    if (!ConsoleNumbers::number(args[3], segment.targetBits)) return false;
    if (!std::strcmp(args[9], "observe")) request.position.completion = LC::MoveCompletion::NATIVE_COMPLETE;
    else if (std::strcmp(args[9], "ack")) return false;
    next = 11;
    return optionalInputs(args, count, next, request.facts.inputMask, request.facts.inputValue);
}

bool parseStoredPosition(char** args, std::size_t count, Lc57PositionCommand& request, std::size_t& next) {
    if (count < 6 || !wordNumber(args[2], request.facts.limits.maximumRpm) ||
        !wordNumber(args[3], request.facts.limits.minimumRampMs) ||
        std::strcmp(args[5], "triggers-inhibited")) return false;
    if (!std::strcmp(args[4], "observe")) request.position.completion = LC::MoveCompletion::NATIVE_COMPLETE;
    else if (std::strcmp(args[4], "ack")) return false;
    request.position.setup = Core::MoveSetup::USE_STORED;
    next = 6;
    return optionalInputs(args, count, next, request.facts.inputMask, request.facts.inputValue);
}

bool inputTerminal(const char* word, LC::InputTerminal& terminal) {
    if (std::strlen(word) != 3 || std::strncmp(word, "DI", 2) || word[2] < '1' || word[2] > '4')
        return false;
    terminal = static_cast<LC::InputTerminal>(word[2] - '1');
    return true;
}

bool parseHome(char** args, std::size_t count, Lc57HomeCommand& request, std::size_t& next) {
    if (count < 12) return false;
    auto& home = request.home;
    auto& p = home.parameters;
    if (!std::strcmp(args[0], "stage")) home.completion = LC::HomeCompletion::STAGE_ONLY;
    else if (!std::strcmp(args[0], "detect")) home.completion = LC::HomeCompletion::DETECTION;
    else if (std::strcmp(args[0], "ack")) return false;
    uint32_t method = 0;
    if (!ConsoleNumbers::number(args[1], method) || method < 4 || method > 19 ||
        !ConsoleNumbers::number(args[2], p.positionBits) || !wordNumber(args[3], p.searchSpeedRpm) ||
        !wordNumber(args[4], p.returnSpeedRpm) || !wordNumber(args[5], p.accelerationMs) ||
        !wordNumber(args[6], p.decelerationMs)) return false;
    p.method = static_cast<LC::HomeMethod>(method);
    next = 7;
    if (home.completion == LC::HomeCompletion::DETECTION) {
        uint32_t ms = 0;
        if (!ConsoleNumbers::number(args[next++], ms) || !ms || ms > UINT32_MAX / 1000) return false;
        home.observationLimitUs = ms * 1000;
    }
    auto& facts = request.facts;
    auto& controls = facts.settings;
    uint32_t polarity = 0;
    if (count - next < 5 || std::strcmp(args[next], "fixture-qualified") ||
        std::strcmp(args[next + 1], "triggers-inhibited") ||
        !fixtureInputs(args[next + 2], args[next + 3], controls.inputMask, controls.inputValue) ||
        !ConsoleNumbers::number(args[next + 4], polarity) || (polarity & ~controls.inputMask)) return false;
    facts.fixtureQualified = controls.inputTriggerInhibited = true;
    facts.normallyOpenMask = static_cast<uint8_t>(polarity);
    next += 5;
    bool origin = false, limit = false;
    while (next < count) {
        if (!std::strcmp(args[next], "origin")) {
            if (origin || count - next < 2 || !inputTerminal(args[next + 1], facts.originTerminal)) return false;
            origin = true;
        } else if (!std::strcmp(args[next], "limit")) {
            if (limit || count - next < 2 || !inputTerminal(args[next + 1], facts.limitTerminal)) return false;
            limit = true;
        } else if (!std::strcmp(args[next], "index")) {
            if (facts.indexQualified) return false;
            facts.indexQualified = true;
            ++next;
            continue;
        } else break;
        next += 2;
    }
    const auto* info = LC::homeMethodInfo(p.method);
    return info && origin == info->originInput && limit == (info->limit != LC::InputFunction::UNKNOWN) &&
        facts.indexQualified == (info->search == LC::HomeSearch::INDEX);
}

bool outputScope(char** args, LC::OutputScope& scope) {
    if (!std::strcmp(args[0], "DO1")) scope.terminal = LC::OutputTerminal::DO1;
    else if (!std::strcmp(args[0], "DO2")) scope.terminal = LC::OutputTerminal::DO2;
    else return false;
    if (!std::strcmp(args[1], "no")) scope.polarity = LC::OutputPolarity::NORMALLY_OPEN;
    else if (!std::strcmp(args[1], "nc")) scope.polarity = LC::OutputPolarity::NORMALLY_CLOSED;
    else return false;
    if (!std::strcmp(args[2], "disconnected")) scope.load = LC::OutputLoad::DISCONNECTED;
    else if (!std::strcmp(args[2], "indicator")) scope.load = LC::OutputLoad::INDICATOR;
    else if (!std::strcmp(args[2], "control")) scope.load = LC::OutputLoad::CONTROL_INPUT;
    else if (!std::strcmp(args[2], "brake")) scope.load = LC::OutputLoad::BRAKE;
    else return false;
    return true;
}

bool parseCommissioningSettings(char** args, std::size_t count, Lc57SettingsCommand& request, std::size_t& next) {
    std::size_t scope = 0;
    if (!std::strcmp(args[0], "address")) {
        uint32_t address = 0, baud = 0, delay = 0, budget = 0;
        if (count != 12 || !ConsoleNumbers::number(args[1], address) || !address || address > 247 ||
            !ConsoleNumbers::number(args[2], baud) || !ConsoleNumbers::number(args[3], delay) ||
            !ConsoleNumbers::number(args[4], budget) || !budget || delay >= budget ||
            std::strcmp(args[5], "software-dip") || std::strcmp(args[6], "endpoint-vacant") ||
            std::strcmp(args[7], "route-back")) return false;
        request.kind = Lc57SettingsKind::ADDRESS;
        auto& change = request.addressChange;
        change.requested.read.target.address = static_cast<uint8_t>(address);
        change.requested.read.activeSerial.baud = baud;
        change.softwareDip = change.endpointReserved = change.routeBackQualified = true;
        change.checkDelayUs = uint64_t(delay) * 1000;
        request.addressBudgetUs = uint64_t(budget) * 1000;
        scope = 8;
    } else {
        const bool restore = !std::strcmp(args[0], "factory-restore");
        if (count < (restore ? 10u : 5u) || std::strcmp(args[1], "effects-qualified")) return false;
        request.kind = Lc57SettingsKind::PERSISTENCE;
        auto& persistence = request.persistence;
        persistence.effectsQualified = true;
        scope = 2;
        if (restore) {
            if (std::strcmp(args[2], "isolated") || std::strcmp(args[3], "restart-controlled") ||
                std::strcmp(args[4], "route-back") || std::strcmp(args[5], "backup") ||
                !ConsoleNumbers::number(args[6], persistence.backupSource) || !persistence.backupSource) return false;
            persistence.kind = LC::PersistenceKind::FACTORY_RESTORE;
            persistence.isolated = persistence.restartControlled = persistence.routeBackQualified = true;
            scope = 7;
        }
    }
    if (std::strcmp(args[scope], "triggers-inhibited") ||
        !fixtureInputs(args[scope + 1], args[scope + 2], request.facts.inputMask, request.facts.inputValue)) return false;
    request.facts.inputTriggerInhibited = true;
    next = scope + 3;
    return true;
}

bool parseNativeSettings(char** args, std::size_t count, Lc57SettingsCommand& request, std::size_t& next) {
    if (count && (!std::strcmp(args[0], "address") || !std::strcmp(args[0], "save") ||
                  !std::strcmp(args[0], "factory-restore"))) return parseCommissioningSettings(args, count, request, next);
    if (count < 2) return false;
    request.kind = Lc57SettingsKind::NATIVE;
    auto& native = request.native;
    for (unsigned index = 0; index < static_cast<unsigned>(LC::NativeSetting::COUNT); ++index) {
        const auto field = static_cast<LC::NativeSetting>(index);
        if (!std::strcmp(args[1], LC::nativeSettingInfo(field)->name)) { native.field = field; break; }
    }
    if (native.field == LC::NativeSetting::COUNT) return false;
    if (!std::strcmp(args[0], "read")) { next = 2; return true; }
    if (count < 6 || std::strcmp(args[0], "set") || !wordNumber(args[2], native.value) ||
        std::strcmp(args[3], "triggers-inhibited") ||
        !fixtureInputs(args[4], args[5], request.facts.inputMask, request.facts.inputValue)) return false;
    native.readOnly = false;
    request.facts.inputTriggerInhibited = true;
    next = 6;
    while (next < count) {
        const char* token = args[next];
        if (!std::strcmp(token, "commissioning")) {
            if (native.commissioning) return false;
            native.commissioning = true;
        } else if (!std::strcmp(token, "encoder-calibrated")) {
            if (native.encoderCalibrated) return false;
            native.encoderCalibrated = true;
        } else if (!std::strcmp(token, "input-wiring")) {
            if (native.inputWiringQualified) return false;
            native.inputWiringQualified = true;
        } else if (!std::strcmp(token, "output")) {
            if (native.output.load != LC::OutputLoad::UNDECLARED || count - next < 4 ||
                !outputScope(args + next + 1, native.output)) return false;
            next += 3;
        } else if (!std::strcmp(token, "future-home")) {
            auto& scope = native.startupHome;
            uint32_t method = 0, polarity = 0;
            if (scope.qualified || count - next < 3 || !ConsoleNumbers::number(args[next + 1], method) ||
                method < 4 || method > 19 || !ConsoleNumbers::number(args[next + 2], polarity) ||
                (polarity & ~request.facts.inputMask)) return false;
            scope.method = static_cast<LC::HomeMethod>(method);
            scope.normallyOpenMask = static_cast<uint8_t>(polarity);
            scope.qualified = true;
            next += 2;
        } else if (!std::strcmp(token, "home-origin") || !std::strcmp(token, "home-limit")) {
            auto& terminal = token[5] == 'o' ? native.startupHome.origin : native.startupHome.limit;
            if (static_cast<uint8_t>(terminal) < LC::INPUT_COUNT || count - next < 2 ||
                !inputTerminal(args[++next], terminal)) return false;
        } else if (!std::strcmp(token, "home-index")) {
            if (native.startupHome.indexQualified) return false;
            native.startupHome.indexQualified = true;
        } else if (!std::strcmp(token, "prior")) {
            if (native.expectPrevious || next + 1 >= count || !wordNumber(args[++next], native.expectedPrevious)) return false;
            native.expectPrevious = true;
        } else break;
        ++next;
    }
    return true;
}

bool parseSegmentSettings(char** args, std::size_t count, Lc57SettingsCommand& request, std::size_t& next) {
    if (!std::strcmp(args[0], "set")) {
        auto& segment = request.segment;
        uint32_t index = 0, successor = 0;
        if (count < 10 || !ConsoleNumbers::number(args[1], index) || index >= LC::SEGMENT_COUNT ||
            !ConsoleNumbers::number(args[8], successor) || successor >= LC::SEGMENT_COUNT ||
            !ConsoleNumbers::number(args[3], segment.targetBits) ||
            !wordNumber(args[4], segment.speedRpm) || !wordNumber(args[5], segment.accelerationMs) ||
            !wordNumber(args[6], segment.decelerationMs) || !wordNumber(args[7], segment.delayMs) ||
            std::strcmp(args[9], "triggers-inhibited")) return false;
        segment.index = static_cast<LC::SegmentIndex>(index);
        segment.successor = static_cast<LC::SegmentIndex>(successor);
        segment.relative = !std::strcmp(args[2], "rel");
        if (!segment.relative && std::strcmp(args[2], "abs")) return false;
        next = 10;
    } else if (!std::strcmp(args[0], "input")) {
        if (count < 5 || !inputTerminal(args[1], request.terminal) ||
            !wordNumber(args[3], request.expectedPrevious) || std::strcmp(args[4], "triggers-inhibited")) return false;
        request.kind = Lc57SettingsKind::SEGMENT_INPUT;
        if (!std::strcmp(args[2], "trigger")) request.function = LC::InputFunction::SEGMENT_TRIGGER;
        else if (std::strlen(args[2]) == 4 && !std::strncmp(args[2], "cmd", 3) && args[2][3] >= '0' && args[2][3] <= '2')
            request.function = static_cast<LC::InputFunction>(40 + args[2][3] - '0');
        else return false;
        next = 5;
    } else return false;
    request.facts.inputTriggerInhibited = true;
    return optionalInputs(args, count, next, request.facts.inputMask, request.facts.inputValue);
}

bool parseCommonPosition(char** args, std::size_t count, Lc57PositionCommand& request, std::size_t& next) {
    if (count < 15 || std::strcmp(args[13], "qualified") || std::strcmp(args[14], "triggers-inhibited") ||
        !positionRamps(args + 6, request) || !wordNumber(args[11], request.facts.expectedSubdivision) ||
        !qualifiedScale(args[12], request.axis.units.commandStepsPerMotorTurn)) return false;
    auto& position = request.move.position;
    position.relative = !std::strcmp(args[2], "cmd");
    position.wrapped = !std::strcmp(args[2], "angle");
    if (!position.relative && !position.wrapped && std::strcmp(args[2], "abs")) return false;
    if (!Core::parseExactNumber(args[3], position.value) || !ConsoleNumbers::positionUnit(args[4], position.unit) ||
        !ConsoleNumbers::coordinateFrame(args[5], position.frame)) return false;
    position.basis = Core::RelativeBasis::COMMANDED;
    request.facts.relativeBasis = position.basis;
    request.facts.relativeBasisVerified = position.relative;
    if (position.relative) request.axis.supportedRelativeBases = 1u << static_cast<unsigned>(position.basis);
    request.facts.nativeScaleQualified = true;
    request.facts.commandedPositionQualified = true;
    request.move.ramp = Core::MoveRamp::VERIFIED_CONFIGURED;
    request.move.speedRpm = request.position.segment.speedRpm;
    request.position.completion = LC::MoveCompletion::TARGET_ARRIVAL;
    next = 15;
    while (next < count && std::strchr(args[next], '=')) {
        if (!commonPositionOption(args[next], request)) return false;
        for (std::size_t prior = 15; prior < next; ++prior)
            if (!std::strcmp(args[prior], args[next])) return false;
        ++next;
    }
    return true;
}

bool parseJog(char** args, std::size_t count, Lc57VelocityCommand& request, std::size_t& next) {
    if (!count) return false;
    request.common = !std::strcmp(args[0], "rpm");
    if (!request.common && std::strcmp(args[0], "native")) return false;
    const std::size_t triggerToken = request.common ? 10 : 8;
    if (count <= triggerToken || std::strcmp(args[triggerToken], "triggers-inhibited")) return false;
    auto& jog = request.native;
    if (!std::strcmp(args[1], "pos")) jog.direction = LC::JogDirection::POSITIVE;
    else if (!std::strcmp(args[1], "neg")) jog.direction = LC::JogDirection::NEGATIVE;
    else return false;
    uint32_t durationMs = 0;
    if (!wordNumber(args[3], jog.accelerationMs) || !wordNumber(args[4], jog.decelerationMs) ||
        !ConsoleNumbers::number(args[5], durationMs) || !durationMs || durationMs > UINT32_MAX / 1000 ||
        !wordNumber(args[6], request.facts.maximumSpeedWord) || !wordNumber(args[7], request.facts.minimumRampMs))
        return false;
    if (request.common && std::strcmp(args[9], "qualified")) return false;
    jog.durationUs = durationMs * 1000;
    jog.ramp = Core::VelocityRamp::VERIFIED_CONFIGURED;
    jog.stop.behavior = Core::StopBehavior::PROFILE_NORMAL;
    if (request.common) {
        if (!qualifiedScale(args[8], request.facts.rawWordsPerRpm) || !Core::parseExactNumber(args[2], request.velocity.value) ||
            request.velocity.value.numerator <= 0) return false;
        if (jog.direction == LC::JogDirection::NEGATIVE) request.velocity.value.numerator = -request.velocity.value.numerator;
        request.velocity.ramp = jog.ramp;
        request.velocity.durationUs = jog.durationUs;
        request.velocity.stop = jog.stop;
    } else if (!wordNumber(args[2], jog.speedWord)) return false;
    request.facts.inputTriggerInhibited = true;
    request.options.stopDispatchWindowUs = LC57_JOG_STOP_DISPATCH_US;
    const uint32_t interval = jog.durationUs / request.options.maxPolls +
        (jog.durationUs % request.options.maxPolls != 0);
    if (interval > request.options.pollIntervalUs) request.options.pollIntervalUs = interval;
    next = triggerToken + 1;
    return optionalInputs(args, count, next, request.facts.inputMask, request.facts.inputValue);
}

bool parseSegmentSpeed(char** args, std::size_t count, Lc57VelocityCommand& request, std::size_t& next) {
    auto& run = request.segmentSpeed;
    uint32_t slot = 0, durationMs = 0;
    if (count < 7 || !ConsoleNumbers::number(args[1], slot) || slot >= LC::SEGMENT_COUNT ||
        !ConsoleNumbers::number(args[3], durationMs) || !durationMs || durationMs > UINT32_MAX / 1000 ||
        !wordNumber(args[4], run.maximumRpm) || std::strcmp(args[6], "triggers-inhibited")) return false;
    if (!std::strcmp(args[2], "pos")) run.direction = LC::JogDirection::POSITIVE;
    else if (!std::strcmp(args[2], "neg")) run.direction = LC::JogDirection::NEGATIVE;
    else return false;
    run.requireObservedStop = !std::strcmp(args[5], "observe");
    if (!run.requireObservedStop && std::strcmp(args[5], "ack")) return false;
    request.storedSegmentSpeed = true;
    run.index = static_cast<LC::SegmentIndex>(slot);
    run.durationUs = durationMs * 1000;
    request.facts.inputTriggerInhibited = true;
    request.options.stopDispatchWindowUs = LC57_JOG_STOP_DISPATCH_US;
    const uint32_t interval = run.durationUs / request.options.maxPolls +
        (run.durationUs % request.options.maxPolls != 0);
    if (interval > request.options.pollIntervalUs) request.options.pollIntervalUs = interval;
    next = 7;
    return optionalInputs(args, count, next, request.facts.inputMask, request.facts.inputValue);
}

const char* positionRefusal(const Core::Status& refusal) {
    if (refusal.detail >= LC::POSITION_AXIS_ERROR_BASE) {
        switch (static_cast<Core::AxisError>(refusal.detail - LC::POSITION_AXIS_ERROR_BASE)) {
        case Core::AxisError::MISSING_ORIGIN: return "missing_origin";
        case Core::AxisError::MISSING_REFERENCE: return "missing_reference";
        case Core::AxisError::FRACTIONAL_TARGET: return "fractional_target";
        case Core::AxisError::QUANTIZATION_ERROR: return "quantization_error";
        case Core::AxisError::LIMIT: return "target_range";
        case Core::AxisError::APPROXIMATION_REQUIRED: return "approximation_required";
        default: return nullptr;
        }
    }
    switch (static_cast<Core::MoveError>(refusal.detail)) {
    case Core::MoveError::UNRESOLVED_UNITS: return "unresolved_units";
    case Core::MoveError::UNRESOLVED_SIGN: return "unresolved_sign";
    case Core::MoveError::UNRESOLVED_BASIS: return "unresolved_basis";
    case Core::MoveError::UNRESOLVED_RAMP: return "unresolved_ramp";
    case Core::MoveError::STALE_CONFIGURATION: return "stale_configuration";
    default: return nullptr;
    }
}

const char* completionPolicy(LC::MoveCompletion policy) {
    switch (policy) {
    case LC::MoveCompletion::ACKNOWLEDGED: return "acknowledged";
    case LC::MoveCompletion::NATIVE_COMPLETE: return "native_complete";
    case LC::MoveCompletion::TARGET_ARRIVAL: return "target_arrival";
    }
    return "unknown";
}

const char* positionCompletionName(LC::PositionCompletion completion) {
    switch (completion) {
    case LC::PositionCompletion::UNOBSERVED: return "unobserved";
    case LC::PositionCompletion::NATIVE_COMPLETE: return "native_complete";
    case LC::PositionCompletion::QUALIFIED_ENDPOINT: return "qualified_endpoint";
    }
    return "unknown";
}

bool lc57WriteEvidence(char* output, std::size_t capacity, std::size_t& used, uint8_t function,
                       uint16_t count, const LC::ActionStepObservation& evidence) {
    if (!evidence.reg) return append(output, capacity, used, "null");
    char raw[2 * sizeof(evidence.raw) + 1];
    hex(evidence.raw, evidence.length, raw, sizeof(raw));
    return append(output, capacity, used,
        "{\"function\":%u,\"first\":%u,\"count\":%u,\"value\":%u,\"rx_hex\":\"%s\","
        "\"received_length\":%u,\"tx_accepted\":%u,\"tx_complete\":%s,\"qualified\":%s,\"response_confirmed\":%s,"
        "\"earliest_us\":%llu,\"latest_us\":%llu,\"execution\":\"%s\",\"status\":\"%s\",\"detail\":%ld}",
        function, evidence.reg, count, evidence.value, raw, static_cast<unsigned>(evidence.receivedLength),
        static_cast<unsigned>(evidence.txAccepted), boolean(evidence.txComplete), boolean(evidence.qualified),
        boolean(evidence.responseConfirmed), static_cast<unsigned long long>(evidence.earliestUs),
        static_cast<unsigned long long>(evidence.latestUs), executionName(evidence.execution),
        Core::errToString(evidence.status.code), static_cast<long>(evidence.status.detail));
}
bool positionWriteEvidence(char* output, std::size_t capacity, std::size_t& used, const LC::MoveStepObservation& step) {
    return lc57WriteEvidence(output, capacity, used, step.function, step.count, step.evidence);
}

const char* variantName(LC::Variant variant) {
    switch (variant) {
    case LC::Variant::OPEN_LOOP_R: return "r";
    case LC::Variant::CLOSED_LOOP_RC: return "rc";
    case LC::Variant::UNDECLARED: return "undeclared";
    }
    return "unknown";
}
const char* loopName(LC::LoopMode mode) {
    return mode == LC::LoopMode::OPEN ? "open" : mode == LC::LoopMode::CLOSED ? "closed" : "unknown";
}
const char* settingValue(LC::BinarySetting value) {
    return value == LC::BinarySetting::ON ? "true" : value == LC::BinarySetting::OFF ? "false" : "null";
}
const char* readKind(LC::ReadKind kind) {
    switch (kind) {
    case LC::ReadKind::CONFIG: return "config";
    case LC::ReadKind::STATE: return "state";
    case LC::ReadKind::SEGMENT: return "segment";
    case LC::ReadKind::VELOCITY_PARAMETERS: return "jog";
    case LC::ReadKind::HOMING_PARAMETERS: return "home";
    }
    return "unknown";
}
const char* lcReadOutcome(MotorControlRS::ReadOutcome outcome) {
    using MotorControlRS::ReadOutcome;
    switch (outcome) {
    case ReadOutcome::NONE: return "none";
    case ReadOutcome::SUCCESS: return "success";
    case ReadOutcome::REPLY_ERROR: return "reply_error";
    case ReadOutcome::TRANSPORT_ERROR: return "transport_error";
    case ReadOutcome::CANCELLED: return "cancelled";
    case ReadOutcome::DEADLINE: return "deadline";
    case ReadOutcome::TIMING_UNQUALIFIED: return "timing_unqualified";
    }
    return "unknown";
}

bool formatPair(char* out, std::size_t size, std::size_t& used, const char* field, const LC::RawPair& pair) {
    return append(out, size, used, ",\"%s\":{\"low\":%u,\"high\":%u,\"bits\":%lu}", field,
        pair.low, pair.high, static_cast<unsigned long>(pair.bits));
}
bool formatObservation(char* out, std::size_t size, std::size_t& used, const LC::ReadContext& read) {
    switch (read.request.kind) {
    case LC::ReadKind::CONFIG: {
        LC::ConfigObservation value;
        if (!LC::getConfig(read, value) || !append(out, size, used,
            ",\"raw_subdivision\":%u,\"subdivision_in_documented_range\":%s,\"raw_encoder_lines\":%u,"
            "\"encoder_lines_in_documented_range\":%s,\"raw_loop_mode\":%u,\"loop_mode\":\"%s\","
            "\"raw_default_enable\":%u,\"default_enable\":%s,\"home_timeout_ms\":%u,"
            "\"raw_power_on_home\":%u,\"power_on_home\":%s,\"raw_clear_on_enable\":%u,\"clear_on_enable\":%s,"
            "\"raw_fault_detection_mask\":%u,\"raw_input_polarity\":%u,\"raw_stop_time\":%u,"
            "\"raw_emergency_stop_time\":%u,\"inputs\":[",
            value.rawSubdivision, boolean(value.subdivisionInDocumentedRange), value.rawEncoderLines,
            boolean(value.encoderLinesInDocumentedRange), value.rawLoopMode, loopName(value.loopMode),
            value.rawDefaultEnable, settingValue(value.defaultEnable), value.homeTimeoutMs,
            value.rawPowerOnHome, settingValue(value.powerOnHome), value.rawClearOnEnable, settingValue(value.clearOnEnable),
            value.rawFaultDetectionMask, value.rawInputPolarity, value.rawStopTime, value.rawEmergencyStopTime)) return false;
        for (uint8_t i = 0; i < LC::INPUT_COUNT; ++i) {
            const auto& input = value.inputs[i];
            if (!append(out, size, used, "%s{\"raw_function\":%u,\"function_documented\":%s,\"polarity\":\"%s\"}",
                i ? "," : "", input.raw, boolean(input.function != LC::InputFunction::UNKNOWN),
                input.polarity == LC::InputPolarity::NORMALLY_OPEN ? "normally_open" : "normally_closed")) return false;
        }
        return append(out, size, used, "]");
    }
    case LC::ReadKind::STATE: {
        LC::StateObservation value;
        if (!LC::getState(read, value) || !append(out, size, used,
            ",\"variant\":\"%s\",\"raw_loop_mode\":%u,\"loop_mode\":\"%s\",\"raw_inputs\":%u,\"raw_outputs\":%u,"
            "\"raw_speed\":%u,\"raw_absolute_speed\":%u,\"raw_status_2401\":%u,\"raw_status_2403\":%u,"
            "\"status_word_qualified\":%s,\"encoder_feedback_selected\":%s,\"measured_position_known\":false",
            variantName(value.variant), value.rawLoopMode, loopName(value.loopMode), value.rawInputs, value.rawOutputs,
            value.rawSpeed, value.rawAbsoluteSpeed, value.rawStatusWord, value.rawAlternateStatus,
            boolean(value.flags.decoded), boolean(value.encoderFeedbackSelected)) ||
            !formatPair(out, size, used, "commanded_position_raw", value.commandedPosition) ||
            !formatPair(out, size, used, "feedback_position_raw", value.feedbackPosition)) return false;
        if (!value.flags.decoded) return true;
        const auto& flags = value.flags;
        return append(out, size, used,
            ",\"status_flags\":{\"ready\":%s,\"alarm\":%s,\"position_complete_bit\":%s,"
            "\"home_complete_bit\":%s,\"speed_reached\":%s,\"limit\":%s}",
            boolean(flags.ready), boolean(flags.alarm), boolean(flags.positionCompleteBit),
            boolean(flags.homeCompleteBit), boolean(flags.speedReached), boolean(flags.limit));
    }
    case LC::ReadKind::SEGMENT: {
        LC::SegmentObservation value;
        return LC::getSegment(read, value) && append(out, size, used,
            ",\"segment\":%u,\"raw_mode\":%u,\"relative\":%s,\"automatic_successor\":%s,\"successor\":%u,"
            "\"speed_rpm\":%u,\"raw_acceleration_time\":%u,\"raw_deceleration_time\":%u,\"raw_delay\":%u",
            value.segment, value.rawMode, boolean(value.relative), boolean(value.automaticSuccessor),
            value.successor, value.speedRpm, value.rawAccelerationTime, value.rawDecelerationTime, value.rawDelay) &&
            formatPair(out, size, used, "target_raw", value.target);
    }
    case LC::ReadKind::VELOCITY_PARAMETERS: {
        LC::VelocityParametersObservation value;
        return LC::getVelocityParameters(read, value) && append(out, size, used,
            ",\"raw_speed\":%u,\"acceleration_ms\":%u,\"deceleration_ms\":%u",
            value.rawSpeed, value.accelerationMs, value.decelerationMs);
    }
    case LC::ReadKind::HOMING_PARAMETERS: {
        LC::HomingParametersObservation value;
        return LC::getHomingParameters(read, value) && append(out, size, used,
            ",\"raw_method\":%u,\"search_speed_rpm\":%u,\"return_speed_rpm\":%u,"
            "\"acceleration_ms\":%u,\"deceleration_ms\":%u", value.rawMethod, value.searchSpeedRpm,
            value.returnSpeedRpm, value.accelerationMs, value.decelerationMs) &&
            formatPair(out, size, used, "home_position_raw", value.position);
    }
    }
    return false;
}

const char* probeOutcome(MotorControlRS::ProbeOutcome value) {
    using MotorControlRS::ProbeOutcome;
    switch (value) {
    case ProbeOutcome::NONE: return "none";
    case ProbeOutcome::RESPONDER: return "responder";
    case ProbeOutcome::EXCEPTION: return "exception";
    case ProbeOutcome::MALFORMED: return "malformed";
    case ProbeOutcome::MISMATCH: return "mismatch";
    case ProbeOutcome::NO_RESPONSE: return "no_response";
    case ProbeOutcome::CANCELLED: return "cancelled";
    case ProbeOutcome::DEADLINE: return "deadline";
    case ProbeOutcome::TRANSPORT_ERROR: return "transport_error";
    case ProbeOutcome::TIMING_UNQUALIFIED: return "timing_unqualified";
    }
    return "unknown";
}
}

void Console::lc57Route(uint32_t id, char** args, std::size_t count) noexcept {
    if (count && !std::strcmp(args[0], "stop")) { lc57ActionRoute(id, args, count); return; }
    if (outputPending()) { ++inputDropped_; return; }
    if (count >= 2 && ((!std::strcmp(args[0], "alarm") && !std::strcmp(args[1], "reset")) ||
        (!std::strcmp(args[0], "position") && !std::strcmp(args[1], "zero")))) {
        lc57ActionRoute(id, args, count); return;
    }
    if (count && !std::strcmp(args[0], "read")) { lc57ReadRoute(id, args + 1, count - 1); return; }
    if (count && !std::strcmp(args[0], "settings")) { lc57SettingsRoute(id, args + 1, count - 1, true); return; }
    if (count && !std::strcmp(args[0], "home")) { lc57HomeRoute(id, args + 1, count - 1); return; }
    if (count && !std::strcmp(args[0], "position")) { lc57PositionRoute(id, args + 1, count - 1); return; }
    if (count >= 2 && !std::strcmp(args[0], "segment")) {
        if (!std::strcmp(args[1], "speed")) lc57VelocityRoute(id, args + 1, count - 1);
        else if (!std::strcmp(args[1], "start")) lc57PositionRoute(id, args + 1, count - 1);
        else lc57SettingsRoute(id, args + 1, count - 1);
        return;
    }
    if (count && !std::strcmp(args[0], "jog")) { lc57VelocityRoute(id, args + 1, count - 1); return; }
    if (count && !std::strcmp(args[0], "pause")) { lc57ActionRoute(id, args, count); return; }
    if (count && !std::strcmp(args[0], "resume")) { error(id, "lc57-action", "unsupported", LC57_PROFILE_ID); return; }
    if (count && !std::strcmp(args[0], "qualify")) { lc57QualificationRoute(id, args + 1, count - 1); return; }
    if (count == 1 && !std::strcmp(args[0], "caps")) {
        const auto read = LC::readCapabilities();
        const auto probe = LC::probeCapabilities();
        const auto actions = LC::actionCapabilities();
        std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"lc57-caps\",\"ok\":true,"
            "\"probe\":%s,\"identity\":%s,\"config\":%s,\"state\":%s,\"segment\":%s,\"jog_parameters\":%s,"
            "\"homing_parameters\":%s,\"scan\":%s,\"probe_first\":%u,\"probe_count\":%u,"
            "\"max_read_steps\":%u,\"max_read_reply_bytes\":%u,\"alarm_cause_read\":false,"
            "\"emergency_stop\":%s,\"alarm_reset\":%s,\"position_zero\":%s,"
            "\"normal_stop\":%s,\"enable\":%s,\"release\":%s,\"observed_stop\":%s,\"device_queue_guarantee\":%s,"
            "\"native_position_acknowledged\":%s,\"native_position_observed\":%s,\"common_position_target_arrival\":%s,"
            "\"position_n\":false,\"position_setup\":\"write_all\",\"position_ramp_unit\":\"ms\","
            "\"stored_segment_start\":%s,\"segment_staging\":%s,\"segment_input_assignment\":%s,"
            "\"automatic_segments\":false,\"bounded_segment_speed\":%s,\"segment_speed_observed_stop\":false,"
            "\"native_settings\":%s,\"software_address_change\":%s,\"save\":%s,\"factory_restore\":%s,"
            "\"software_baud_change\":false,\"durability_verified\":false,"
            "\"native_home\":%s,\"home_detection\":%s,\"home_reference\":false,\"home_travel_completion\":false,"
            "\"native_jog_bounded\":%s,\"common_jog_rpm\":%s,\"native_jog_indefinite\":false,"
            "\"pause_owned_finite_position\":%s,\"pause_active_jog\":false,\"resume\":false,\"jog_live_update\":false}",
            LC57_PROFILE_ID, static_cast<unsigned long>(id), boolean(host_.startLc57Probe && read.probe), boolean(read.identity),
            boolean(host_.startLc57Read && read.config), boolean(host_.startLc57Read && read.state), boolean(host_.startLc57Read),
            boolean(host_.startLc57Read && read.velocityParameters), boolean(host_.startLc57Read && read.homingParameters), boolean(host_.discovery),
            probe.probeFirst, probe.probeCount, read.maxSteps, read.maxReplyBytes,
            boolean(host_.startLc57Action && actions.emergencyStop), boolean(host_.startLc57Action && actions.alarmReset),
            boolean(host_.startLc57Action && actions.clearPosition), boolean(host_.startLc57Action && actions.normalStop),
            boolean(actions.enable), boolean(actions.release),
            boolean(actions.observedStop), boolean(actions.deviceQueueGuarantee),
            boolean(host_.startLc57Position), boolean(host_.startLc57Position), boolean(host_.startLc57Position),
            boolean(host_.startLc57Position), boolean(host_.startLc57Settings), boolean(host_.startLc57Settings),
            boolean(host_.startLc57Velocity), boolean(host_.startLc57Settings), boolean(host_.startLc57Settings),
            boolean(host_.startLc57Settings), boolean(host_.startLc57Settings), boolean(host_.startLc57Home), boolean(host_.startLc57Home),
            boolean(host_.startLc57Velocity), boolean(host_.startLc57Velocity), boolean(host_.startLc57Action));
        emit();
        return;
    }
    if (count == 2 && !std::strcmp(args[0], "alarm") && !std::strcmp(args[1], "help")) {
        std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"lc57-alarm-help\",\"ok\":true,"
            "\"help\":\"Read the physical red LED pattern. Register 0x0300 is a fault-detection enable mask.\","
            "\"led_table\":\"docs/reference/13_lichuan_lc57bk_rs485.md#alarm-led-table\"}",
            LC57_PROFILE_ID, static_cast<unsigned long>(id));
        emit();
        return;
    }
    if (!count || std::strcmp(args[0], "probe")) { error(id, "lc57", "unsupported", LC57_PROFILE_ID); return; }
    if (count > 2) { error(id, "lc57-probe", "invalid_arguments", LC57_PROFILE_ID); return; }
    uint32_t address = 0;
    if (count == 2) {
        if (!ConsoleNumbers::number(args[1], address)) address = 0;
    } else {
        if (!host_.snapshot) { error(id, "lc57-probe", "unavailable", LC57_PROFILE_ID); return; }
        Snapshot data;
        host_.snapshot(host_.context, data);
        address = data.address;
    }
    if (address < 1 || address > 247) { error(id, "lc57-probe", "invalid_address", LC57_PROFILE_ID); return; }
    if (!host_.startLc57Probe) { error(id, "lc57-probe", "unavailable", LC57_PROFILE_ID); return; }
    uint32_t operation = 0;
    const auto target = static_cast<uint8_t>(address);
    const bool available = availableSlot() != OUTSTANDING_SLOTS;
    if (available) beginWork();
    const Action result = available ? host_.startLc57Probe(host_.context, id, target, operation) : Action::BUSY;
    if (result == Action::OK) track(id, operation);
    action(id, "lc57-probe", result, target, result == Action::OK ? operation : 0, false, 0, false, LC57_PROFILE_ID);
}

void Console::lc57PositionRoute(uint32_t id, char** args, std::size_t count) noexcept {
    const char* command = "lc57-position";
    Lc57PositionCommand request;
    request.common = count && !std::strcmp(args[0], "common");
    const bool stored = count && !std::strcmp(args[0], "start");
    if (!count || (!stored && !request.common && std::strcmp(args[0], "native"))) {
        error(id, command, "unsupported", LC57_PROFILE_ID); return;
    }
    std::size_t next = 0;
    uint32_t slot = 0;
    const bool parsed = request.common ? parseCommonPosition(args, count, request, next) :
        stored ? parseStoredPosition(args, count, request, next) : parseNativePosition(args, count, request, next);
    if (!parsed || !ConsoleNumbers::number(args[1], slot) || slot > 7) {
        error(id, command, "invalid_arguments", LC57_PROFILE_ID); return;
    }
    uint32_t address = count == next ? selectedAddress() : 0;
    if (count > next + 1 || (count > next && !ConsoleNumbers::number(args[next], address)) || !address || address > 247) {
        error(id, command, "invalid_address", LC57_PROFILE_ID); return;
    }
    if (!host_.startLc57Position) { error(id, command, "unavailable", LC57_PROFILE_ID); return; }
    request.position.segment.segment = static_cast<uint8_t>(slot);
    request.position.ramp = Core::MoveRamp::VERIFIED_CONFIGURED;
    request.facts.inputTriggerInhibited = true;
    const auto target = static_cast<uint8_t>(address);
    const bool available = availableSlot() != OUTSTANDING_SLOTS;
    Core::Status refusal;
    uint32_t operation = 0;
    if (available) beginWork();
    const auto admitted = available ? host_.startLc57Position(host_.context, id, target, request, operation, refusal) : Action::BUSY;
    if (!refusal) {
        if (const char* reason = positionRefusal(refusal)) { error(id, command, reason, LC57_PROFILE_ID); return; }
    }
    if (admitted == Action::OK) track(id, operation);
    action(id, command, admitted, target, admitted == Action::OK ? operation : 0, false, 0, false, LC57_PROFILE_ID);
}

bool Console::reportLc57Position(uint32_t id, uint8_t address, uint32_t operationId, const Lc57PositionResult& result,
        const HostTuple* serial, uint32_t generation) noexcept {
    if (outputPending()) return false;
    setReportSerial(serial, generation);
    for (auto& item : outstanding_) {
        if (item.commandId != id || item.operationId != operationId || item.transferred) continue;
        outputFormat_ = item.format;
        syntax_ = helpCommand_ = nullptr;
        if (!formatLc57Position(id, id, address, operationId, result, false, false)) return false;
        if (item.operationId == operationId) item.transferred = true;
        return true;
    }
    return false;
}

bool Console::formatLc57Position(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
        const Lc57PositionResult& result, bool inspection, bool pending) noexcept {
    const auto& move = result.move;
    const auto& segment = move.command.segment;
    std::size_t used = 0;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,"
        "\"operation_id\":%lu,\"address\":%u,\"pending\":%s,\"position_kind\":\"%s\",\"completion_policy\":\"%s\","
        "\"segment\":%u,\"binding_generation\":%lu,\"configuration_generation\":%lu,\"coordinate_generation\":%lu,"
        "\"deadline_us\":%llu,\"interrupting_stop_id\":%lu,\"pause_action_id\":%lu,\"stop_required\":%s,\"settled_stop_id\":%lu",
        inspection ? "reply" : "lc57_position", LC57_PROFILE_ID, static_cast<unsigned long>(id),
        inspection ? "result" : "lc57-position", static_cast<unsigned long>(commandId),
        static_cast<unsigned long>(operationId), address, boolean(pending), move.common ? "common" : move.command.setup == Core::MoveSetup::USE_STORED ? "stored" : "native",
        completionPolicy(move.command.completion), segment.segment, static_cast<unsigned long>(move.binding.read.target.generation),
        static_cast<unsigned long>(move.binding.read.configurationGeneration), static_cast<unsigned long>(move.binding.coordinateGeneration),
        static_cast<unsigned long long>(move.deadlineUs), static_cast<unsigned long>(result.interruptingStopId),
        static_cast<unsigned long>(result.pauseActionId), boolean(result.stopRequired),
        static_cast<unsigned long>(result.settledStopId))) return false;
    if (pending) {
        if (!append(output_, sizeof(output_), used, ",\"ok\":true,\"result\":\"pending\"}")) return false;
    } else {
        char status[8] = "null", delay[8] = "null", endpoint[24] = "null", completionStatus[8] = "null";
        if (move.admissionStatusKnown) std::snprintf(status, sizeof(status), "%u", move.rawAdmissionStatus);
        if (move.delayKnown) std::snprintf(delay, sizeof(delay), "%u", move.rawDelay);
        if (move.prepared.endpointKnown) std::snprintf(endpoint, sizeof(endpoint), "%lld",
            static_cast<long long>(move.prepared.endpointNative));
        if (move.latestStatus.flags.decoded)
            std::snprintf(completionStatus, sizeof(completionStatus), "%u", move.latestStatus.rawStatusWord);
        const char* endpointSource = move.command.completion != LC::MoveCompletion::TARGET_ARRIVAL ? "null" :
            move.prerequisites.endpointSource == LC::EndpointSource::ENCODER ? "\"encoder\"" : "\"commanded\"";
        if (!append(output_, sizeof(output_), used,
            ",\"ok\":%s,\"stale\":%s,\"outcome\":\"%s\",\"owner_outcome\":\"%s\",\"reason\":\"%s\",\"cancellation\":\"%s\","
            "\"execution\":\"%s\",\"setup_execution\":\"%s\",\"clear_execution\":\"%s\",\"completion\":\"%s\","
            "\"status\":\"%s\",\"detail\":%ld,\"mode\":%u,\"native_target\":%lu,\"speed_rpm\":%u,"
            "\"acceleration_ms\":%u,\"deceleration_ms\":%u,\"raw_subdivision\":%u,\"raw_inputs\":%u,\"raw_input_polarity\":%u,"
            "\"stage_verified\":%s,\"raw_delay\":%s,\"admission_status_known\":%s,\"raw_admission_status\":%s,"
            "\"endpoint_source\":%s,\"endpoint_native\":%s,\"endpoint_matched\":%s,\"polls\":%u,"
            "\"raw_completion_status\":%s,\"post_start_complete_low_observed\":%s,\"writes\":[",
            boolean(move.state == Core::ActionState::SUCCEEDED && !result.stale), boolean(result.stale), motorOutcome(move.outcome),
            outcomeName(result.ownerOutcome), Rtu::reasonName(result.reason), cancellationName(result.cancellation),
            executionName(move.execution), executionName(move.setupExecution), executionName(move.clearExecution),
            positionCompletionName(move.completion), Core::errToString(move.status.code), static_cast<long>(move.status.detail),
            segment.mode, static_cast<unsigned long>(segment.targetBits), segment.speedRpm, segment.accelerationMs,
            segment.decelerationMs, move.rawSubdivision, move.rawInputs, move.rawInputPolarity, boolean(move.stageVerified),
            delay, boolean(move.admissionStatusKnown), status,
            endpointSource, endpoint, boolean(move.endpointMatched), move.polls, completionStatus,
            boolean(move.positionLowObserved)) ||
            !positionWriteEvidence(output_, sizeof(output_), used, move.stagingEvidence) ||
            !append(output_, sizeof(output_), used, ",") ||
            !positionWriteEvidence(output_, sizeof(output_), used, move.clearEvidence) ||
            !append(output_, sizeof(output_), used, ",") ||
            !positionWriteEvidence(output_, sizeof(output_), used, move.triggerEvidence) ||
            !append(output_, sizeof(output_), used, "]}")) return false;
    }
    if (!appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId);
    return true;
}

void Console::lc57HomeRoute(uint32_t id, char** args, std::size_t count) noexcept {
    const char* command = "lc57-home";
    Lc57HomeCommand request;
    std::size_t next = 0;
    if (!parseHome(args, count, request, next)) {
        error(id, command, "invalid_arguments", LC57_PROFILE_ID); return;
    }
    uint32_t address = count == next ? selectedAddress() : 0;
    if (count > next + 1 || (count > next && !ConsoleNumbers::number(args[next], address)) || !address || address > 247) {
        error(id, command, "invalid_address", LC57_PROFILE_ID); return;
    }
    if (!host_.startLc57Home) { error(id, command, "unavailable", LC57_PROFILE_ID); return; }
    const auto target = static_cast<uint8_t>(address);
    const bool available = availableSlot() != OUTSTANDING_SLOTS;
    uint32_t operation = 0;
    Core::Status refusal;
    if (available) beginWork();
    const auto admitted = available ? host_.startLc57Home(host_.context, id, target, request, operation, refusal) : Action::BUSY;
    if (!refusal) {
        if (const char* reason = positionRefusal(refusal)) { error(id, command, reason, LC57_PROFILE_ID); return; }
    }
    if (admitted == Action::OK) track(id, operation);
    action(id, command, admitted, target, admitted == Action::OK ? operation : 0, false, 0, false, LC57_PROFILE_ID);
}

bool Console::reportLc57Home(uint32_t id, uint8_t address, uint32_t operationId, const Lc57HomeResult& result,
        const HostTuple* serial, uint32_t generation) noexcept {
    if (outputPending()) return false;
    setReportSerial(serial, generation);
    for (auto& item : outstanding_) {
        if (item.commandId != id || item.operationId != operationId || item.transferred) continue;
        outputFormat_ = item.format;
        syntax_ = helpCommand_ = nullptr;
        if (!formatLc57Home(id, id, address, operationId, result, false, false)) return false;
        if (item.operationId == operationId) item.transferred = true;
        return true;
    }
    return false;
}

bool Console::formatLc57Home(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
        const Lc57HomeResult& result, bool inspection, bool pending) noexcept {
    const auto& home = result.home;
    const auto& params = home.command.parameters;
    const auto& binding = home.prerequisites.settings.binding;
    const auto policy = home.command.completion;
    const char* kind = policy == LC::HomeCompletion::STAGE_ONLY ? "stage" :
        policy == LC::HomeCompletion::DETECTION ? "detect" : "ack";
    std::size_t used = 0;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,"
        "\"operation_id\":%lu,\"address\":%u,\"pending\":%s,\"home_kind\":\"%s\",\"method\":%u,"
        "\"position_bits\":%lu,\"search_rpm\":%u,\"low_rpm\":%u,\"acceleration_ms\":%u,\"deceleration_ms\":%u,"
        "\"post_home_travel\":%s,\"deadline_us\":%llu,\"coordinate_generation\":%lu,\"configuration_generation\":%lu",
        inspection ? "reply" : "lc57_home", LC57_PROFILE_ID, static_cast<unsigned long>(id),
        inspection ? "result" : "lc57-home", static_cast<unsigned long>(commandId),
        static_cast<unsigned long>(operationId), address, boolean(pending), kind, static_cast<unsigned>(params.method),
        static_cast<unsigned long>(params.positionBits), params.searchSpeedRpm, params.returnSpeedRpm,
        params.accelerationMs, params.decelerationMs, boolean(home.postHomeTravel),
        static_cast<unsigned long long>(home.deadlineUs), static_cast<unsigned long>(binding.coordinateGeneration),
        static_cast<unsigned long>(binding.read.configurationGeneration))) return false;
    if (pending) {
        if (!append(output_, sizeof(output_), used, ",\"ok\":true,\"result\":\"pending\"}")) return false;
    } else {
        char loop[8] = "null", timeout[8] = "null", power[8] = "null", faultMask[8] = "null", status[8] = "null";
        if (home.policyKnown) {
            std::snprintf(loop, sizeof(loop), "%u", home.rawLoopMode);
            std::snprintf(timeout, sizeof(timeout), "%u", home.rawTimeoutMs);
            std::snprintf(power, sizeof(power), "%u", home.rawPowerOnHome);
        }
        if (home.faultMaskKnown) std::snprintf(faultMask, sizeof(faultMask), "%u", home.rawFaultMask);
        if (home.statusKnown) std::snprintf(status, sizeof(status), "%u", home.rawStatus);
        if (!append(output_, sizeof(output_), used,
            ",\"ok\":%s,\"stale\":%s,\"outcome\":\"%s\",\"owner_outcome\":\"%s\",\"reason\":\"%s\",\"cancellation\":\"%s\","
            "\"status\":\"%s\",\"detail\":%ld,\"setup_execution\":\"%s\",\"stage_verified\":%s,\"execution\":\"%s\","
            "\"raw_loop_mode\":%s,\"raw_timeout_ms\":%s,\"raw_power_on_home\":%s,\"raw_fault_mask\":%s,"
            "\"raw_status\":%s,\"polls\":%u,\"observation_deadline_us\":%llu,\"home_complete_low_observed\":%s,"
            "\"detected\":%s,\"reference_established\":false,\"travel_completion_observed\":false,"
            "\"coordinate_invalidated\":%s,\"coordinate_generation_after\":%lu,\"configuration_generation_after\":%lu,"
            "\"stop_required\":%s,\"interrupting_stop_id\":%lu,\"settled_stop_id\":%lu,\"writes\":[",
            boolean(home.state == Core::ActionState::SUCCEEDED && !result.stale), boolean(result.stale), motorOutcome(home.outcome),
            outcomeName(result.ownerOutcome), Rtu::reasonName(result.reason), cancellationName(result.cancellation),
            Core::errToString(home.status.code), static_cast<long>(home.status.detail),
            executionName(home.settings.writeEvidence.execution), boolean(home.settings.verified), executionName(home.execution),
            loop, timeout, power, faultMask, status, home.polls, static_cast<unsigned long long>(home.observationDeadlineUs),
            boolean(home.lowObserved), boolean(home.detected), boolean(result.coordinateInvalidated),
            static_cast<unsigned long>(result.coordinateGenerationAfter), static_cast<unsigned long>(result.configurationGenerationAfter),
            boolean(result.stopRequired), static_cast<unsigned long>(result.interruptingStopId),
            static_cast<unsigned long>(result.settledStopId)) ||
            !lc57WriteEvidence(output_, sizeof(output_), used, 0x10, LC::HOME_WORDS, home.settings.writeEvidence) ||
            !append(output_, sizeof(output_), used, ",") ||
            !lc57WriteEvidence(output_, sizeof(output_), used, 6, 1, home.triggerEvidence) ||
            !append(output_, sizeof(output_), used, "]}")) return false;
    }
    if (!appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId);
    return true;
}

void Console::lc57SettingsRoute(uint32_t id, char** args, std::size_t count, bool native) noexcept {
    const char* command = "lc57-settings";
    Lc57SettingsCommand request;
    std::size_t next = 0;
    if (!count || !(native ? parseNativeSettings(args, count, request, next) :
                               parseSegmentSettings(args, count, request, next))) {
        error(id, command, "invalid_arguments", LC57_PROFILE_ID); return;
    }
    uint32_t address = count == next ? selectedAddress() : 0;
    if (count > next + 1 || (count > next && !ConsoleNumbers::number(args[next], address)) || !address || address > 247) {
        error(id, command, "invalid_address", LC57_PROFILE_ID); return;
    }
    if (!host_.startLc57Settings) { error(id, command, "unavailable", LC57_PROFILE_ID); return; }
    const auto target = static_cast<uint8_t>(address);
    const bool available = availableSlot() != OUTSTANDING_SLOTS;
    uint32_t operation = 0;
    Core::Status refusal;
    if (available) beginWork();
    const auto admitted = available ? host_.startLc57Settings(host_.context, id, target, request, operation, refusal) : Action::BUSY;
    if (admitted == Action::OK) track(id, operation);
    action(id, command, admitted, target, admitted == Action::OK ? operation : 0, false, 0, false, LC57_PROFILE_ID);
}

bool Console::reportLc57Settings(uint32_t id, uint8_t address, uint32_t operationId, const Lc57SettingsResult& result,
        const HostTuple* serial, uint32_t generation) noexcept {
    if (outputPending()) return false;
    setReportSerial(serial, generation);
    for (auto& item : outstanding_) {
        if (item.commandId != id || item.operationId != operationId || item.transferred) continue;
        outputFormat_ = item.format;
        syntax_ = helpCommand_ = nullptr;
        if (!formatLc57Settings(id, id, address, operationId, result, false, false)) return false;
        if (item.operationId == operationId) item.transferred = true;
        return true;
    }
    return false;
}

bool Console::formatLc57Settings(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
        const Lc57SettingsResult& result, bool inspection, bool pending) noexcept {
    const auto& settings = result.settings;
    const auto* field = LC::nativeSettingInfo(result.field);
    const bool persistence = result.kind == Lc57SettingsKind::PERSISTENCE;
    const bool addressChange = result.kind == Lc57SettingsKind::ADDRESS;
    const char* kind = persistence ? (settings.coordinateAffecting ? "factory_restore" : "save") :
        addressChange ? "address" : field ? (settings.readOnly ? "native_read" : "native_set") :
        settings.count == 1 ? "segment_input" : "segment";
    const bool acknowledged = settings.state == Core::ActionState::SUCCEEDED && settings.outcome == Core::ActionOutcome::ACKNOWLEDGED;
    std::size_t used = 0;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,"
        "\"operation_id\":%lu,\"address\":%u,\"pending\":%s,\"ok\":%s,\"settings_kind\":\"%s\","
        "\"register\":%u,\"count\":%u,\"deadline_us\":%llu",
        inspection ? "reply" : "lc57_settings", LC57_PROFILE_ID, static_cast<unsigned long>(id),
        inspection ? "result" : "lc57-settings", static_cast<unsigned long>(commandId),
        static_cast<unsigned long>(operationId), address, boolean(pending),
        boolean(pending || ((settings.verified || acknowledged) && !result.stale)), kind, settings.reg, settings.count, static_cast<unsigned long long>(settings.writeDeadlineUs))) return false;
    if (field && !append(output_, sizeof(output_), used, ",\"field\":\"%s\"", field->name)) return false;
    if (pending) {
        if (!append(output_, sizeof(output_), used, ",\"result\":\"pending\"}")) return false;
    } else {
        if (!append(output_, sizeof(output_), used,
            ",\"stale\":%s,\"outcome\":\"%s\",\"owner_outcome\":\"%s\",\"reason\":\"%s\",\"cancellation\":\"%s\","
            "\"status\":\"%s\",\"detail\":%ld,\"verified\":%s,\"configuration_generation_after\":%lu,"
            "\"interrupting_stop_id\":%lu,\"write\":",
            boolean(result.stale), motorOutcome(settings.outcome), outcomeName(result.ownerOutcome),
            Rtu::reasonName(result.reason), cancellationName(result.cancellation), Core::errToString(settings.status.code),
            static_cast<long>(settings.status.detail), boolean(settings.verified),
            static_cast<unsigned long>(result.configurationGenerationAfter), static_cast<unsigned long>(result.interruptingStopId)) ||
            !lc57WriteEvidence(output_, sizeof(output_), used, settings.count == 1 ? 6 : 0x10,
                               settings.count, settings.writeEvidence)) return false;
        if (persistence && !append(output_, sizeof(output_), used,
            ",\"durability\":\"unverified\",\"prior_register\":%u,\"backup_source\":%lu,\"coordinate_generation_after\":%lu",
            settings.priorRegister, static_cast<unsigned long>(result.backupSource),
            static_cast<unsigned long>(result.coordinateGenerationAfter))) return false;
        if (addressChange) {
            const auto execution = settings.writeEvidence.execution;
            const bool observed = settings.verified && !result.stale;
            const bool possibleWrite = execution == Core::ActionExecution::ACKNOWLEDGED || execution == Core::ActionExecution::UNKNOWN;
            if (!append(output_, sizeof(output_), used,
                ",\"requested_address\":%u,\"check_deadline_us\":%llu,\"check_eligible_us\":%llu,\"activation_observed\":%s,"
                "\"activation_unknown\":%s,\"check\":",
                settings.readbackBinding.read.target.address, static_cast<unsigned long long>(settings.deadlineUs),
                static_cast<unsigned long long>(settings.readbackEligibleUs), boolean(observed), boolean(possibleWrite && !observed)) ||
                !lc57WriteEvidence(output_, sizeof(output_), used, 3, 1, settings.readbackEvidence)) return false;
        }
        if (field) {
            LC::NativeSettingObservation observation;
            const bool known = LC::getNativeSetting(settings, result.field, observation).isOk();
            if (!append(output_, sizeof(output_), used, ",\"coordinate_generation_after\":%lu,\"value_known\":%s",
                static_cast<unsigned long>(result.coordinateGenerationAfter), boolean(known && observation.valueKnown))) return false;
            if (known && !append(output_, sizeof(output_), used, ",\"raw\":%u,\"value\":%u", observation.raw, observation.value))
                return false;
        }
        const char* names[] = {"candidate", "previous", "readback"};
        const uint16_t* values[] = {settings.readOnly ? nullptr : settings.candidate, settings.previousKnown ? settings.previous : nullptr,
                                    settings.readbackKnown ? settings.readback : nullptr};
        for (std::size_t i = 0; i < 3; ++i) {
            if (!append(output_, sizeof(output_), used, ",\"%s\":%s", names[i], values[i] ? "[" : "null")) return false;
            if (!values[i]) continue;
            for (uint8_t j = 0; j < settings.count; ++j)
                if (!append(output_, sizeof(output_), used, "%s%u", j ? "," : "", values[i][j])) return false;
            if (!append(output_, sizeof(output_), used, "]")) return false;
        }
        if (!append(output_, sizeof(output_), used, "}")) return false;
    }
    if (!appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId);
    return true;
}

void Console::lc57VelocityRoute(uint32_t id, char** args, std::size_t count) noexcept {
    const char* command = "lc57-velocity";
    Lc57VelocityCommand request;
    std::size_t next = 0;
    const bool segment = count && !std::strcmp(args[0], "speed");
    if (!(segment ? parseSegmentSpeed(args, count, request, next) : parseJog(args, count, request, next))) { error(id, command, "invalid_arguments", LC57_PROFILE_ID); return; }
    uint32_t address = count == next ? selectedAddress() : 0;
    if (count > next + 1 || (count > next && !ConsoleNumbers::number(args[next], address)) || !address || address > 247) {
        error(id, command, "invalid_address", LC57_PROFILE_ID); return;
    }
    if (!host_.startLc57Velocity) { error(id, command, "unavailable", LC57_PROFILE_ID); return; }
    const auto target = static_cast<uint8_t>(address);
    const bool available = availableSlot() != OUTSTANDING_SLOTS;
    Core::Status refusal;
    uint32_t operation = 0;
    if (available) beginWork();
    const auto admitted = available ? host_.startLc57Velocity(host_.context, id, target, request, operation, refusal) : Action::BUSY;
    if (admitted == Action::OK) track(id, operation);
    action(id, command, admitted, target, admitted == Action::OK ? operation : 0, false, 0, false, LC57_PROFILE_ID);
}

bool Console::reportLc57Velocity(uint32_t id, uint8_t address, uint32_t operationId, const Lc57VelocityResult& result,
        const HostTuple* serial, uint32_t generation) noexcept {
    if (outputPending()) return false;
    setReportSerial(serial, generation);
    for (auto& item : outstanding_) {
        if (item.commandId != id || item.operationId != operationId || item.transferred) continue;
        outputFormat_ = item.format;
        syntax_ = helpCommand_ = nullptr;
        if (!formatLc57Velocity(id, id, address, operationId, result, false, false)) return false;
        if (item.operationId == operationId) item.transferred = true;
        return true;
    }
    return false;
}

bool Console::formatLc57Velocity(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
        const Lc57VelocityResult& result, bool inspection, bool pending) noexcept {
    const auto& run = result.velocity;
    const auto& jog = run.command;
    std::size_t used = 0;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,"
        "\"operation_id\":%lu,\"address\":%u,\"pending\":%s,\"velocity_kind\":\"%s\",\"direction\":\"%s\","
        "\"speed_word\":%u,\"acceleration_ms\":%u,\"deceleration_ms\":%u,\"duration_us\":%lu,"
        "\"binding_generation\":%lu,\"configuration_generation\":%lu,\"coordinate_generation\":%lu,"
        "\"deadline_us\":%llu,\"stop_due_us\":%llu,\"stop_dispatch_deadline_us\":%llu,\"poll_interval_us\":%lu,"
        "\"interrupting_stop_id\":%lu,\"settled_stop_id\":%lu,\"recovery_operation_id\":%lu",
        inspection ? "reply" : "lc57_velocity", LC57_PROFILE_ID, static_cast<unsigned long>(id),
        inspection ? "result" : "lc57-velocity", static_cast<unsigned long>(commandId),
        static_cast<unsigned long>(operationId), address, boolean(pending), run.storedSegmentSpeed ? "stored_segment" : run.common ? "common" : "native",
        jog.direction == LC::JogDirection::POSITIVE ? "positive" : "negative", jog.speedWord, jog.accelerationMs, jog.decelerationMs,
        static_cast<unsigned long>(jog.durationUs), static_cast<unsigned long>(run.binding.read.target.generation),
        static_cast<unsigned long>(run.binding.read.configurationGeneration), static_cast<unsigned long>(run.binding.coordinateGeneration),
        static_cast<unsigned long long>(run.deadlineUs), static_cast<unsigned long long>(run.stopDueUs),
        static_cast<unsigned long long>(run.stopDispatchDeadlineUs), static_cast<unsigned long>(run.options.pollIntervalUs),
        static_cast<unsigned long>(result.interruptingStopId), static_cast<unsigned long>(result.settledStopId),
        static_cast<unsigned long>(result.recoveryOperationId))) return false;
    if (run.storedSegmentSpeed) {
        char rpm[8] = "null";
        if (!pending && run.storedSpeedKnown) std::snprintf(rpm, sizeof(rpm), "%u", run.storedSpeedRpm);
        if (!append(output_, sizeof(output_), used,
            ",\"segment\":%u,\"stored_speed_rpm\":%s,\"segment_stop_word\":64,\"segment_stop_qualified\":false",
            static_cast<unsigned>(run.segmentSpeed.index), rpm)) return false;
    }
    if (pending) {
        if (!append(output_, sizeof(output_), used, ",\"ok\":true,\"result\":\"pending\"}")) return false;
    } else {
        char admissionStatus[8] = "null", observedStatus[8] = "null";
        if (run.admissionStatusKnown) std::snprintf(admissionStatus, sizeof(admissionStatus), "%u", run.rawAdmissionStatus);
        if (run.observationKnown) std::snprintf(observedStatus, sizeof(observedStatus), "%u", run.rawStatus);
        if (!append(output_, sizeof(output_), used,
            ",\"ok\":%s,\"stale\":%s,\"outcome\":\"%s\",\"stop_outcome\":\"%s\",\"owner_outcome\":\"%s\","
            "\"reason\":\"%s\",\"cancellation\":\"%s\",\"execution\":\"%s\",\"setup_execution\":\"%s\","
            "\"stop_execution\":\"%s\",\"completion\":\"not_observed\",\"needs_stop\":%s,\"stop_required\":%s,"
            "\"service_missed\":%s,\"status\":\"%s\",\"detail\":%ld,\"stop_status\":\"%s\",\"stop_detail\":%ld,"
            "\"stage_verified\":%s,\"raw_admission_status\":%s,\"raw_status\":%s,\"speed_reached\":%s,\"polls\":%u,"
            "\"stop_binding_generation\":%lu,\"stop_rebound\":%s,\"recovery\":",
            boolean(run.state == Core::ActionState::SUCCEEDED && !result.stale), boolean(result.stale), motorOutcome(run.outcome),
            motorOutcome(run.stopOutcome), outcomeName(result.ownerOutcome), Rtu::reasonName(result.reason),
            cancellationName(result.cancellation), executionName(run.execution), executionName(run.setupExecution),
            executionName(run.stopExecution), boolean(run.needsStop), boolean(result.stopRequired), boolean(run.serviceMissed),
            Core::errToString(run.status.code), static_cast<long>(run.status.detail),
            Core::errToString(run.stopStatus.code), static_cast<long>(run.stopStatus.detail),
            boolean(run.stagingVerified), admissionStatus, observedStatus,
            run.flags.decoded ? boolean(run.flags.speedReached) : "null", run.polls,
            static_cast<unsigned long>(run.stopBinding.read.target.generation), boolean(run.stopRebound))) return false;
        if (result.recovery.id) {
            if (!append(output_, sizeof(output_), used,
                "{\"id\":%llu,\"ok\":%s,\"reason\":\"%s\",\"finished_us\":%llu}",
                static_cast<unsigned long long>(result.recovery.id), boolean(result.recovery.outcome == Rtu::RecoveryOutcome::RECOVERED),
                Rtu::reasonName(result.recovery.reason), static_cast<unsigned long long>(result.recovery.finishedUs))) return false;
        } else if (!append(output_, sizeof(output_), used, "null")) return false;
        if (!append(output_, sizeof(output_), used, ",\"stop_before_recovery\":")) return false;
        if (result.stopBeforeRecoveryKnown) {
            if (!append(output_, sizeof(output_), used,
                "{\"tx_accepted\":0,\"tx_complete\":false,\"execution_unknown\":false,\"outcome\":\"%s\",\"reason\":\"%s\"}",
                outcomeName(result.stopBeforeRecoveryOutcome), Rtu::reasonName(result.stopBeforeRecoveryReason))) return false;
        } else if (!append(output_, sizeof(output_), used, "null")) return false;
        if (!append(output_, sizeof(output_), used, ",\"writes\":[") ||
            !lc57WriteEvidence(output_, sizeof(output_), used, 0x10, 3, run.stagingEvidence) ||
            !append(output_, sizeof(output_), used, ",") ||
            !lc57WriteEvidence(output_, sizeof(output_), used, 6, 1, run.triggerEvidence) ||
            !append(output_, sizeof(output_), used, ",") ||
            !lc57WriteEvidence(output_, sizeof(output_), used, 6, 1, run.stopEvidence) ||
            !append(output_, sizeof(output_), used, "]}")) return false;
    }
    if (!appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId);
    return true;
}

void Console::lc57ActionRoute(uint32_t id, char** args, std::size_t count) noexcept {
    using MotorControlRS::ActionKind;
    using MotorControlRS::StopBehavior;
    const char* command = "lc57-action";
    Lc57ActionCommand request;
    const bool stop = !std::strcmp(args[0], "stop");
    const bool pause = !std::strcmp(args[0], "pause");
    std::size_t next = pause ? 1 : 2;
    if (stop) {
        if (count >= 2 && !std::strcmp(args[1], "emergency")) request.stop.behavior = StopBehavior::PROFILE_EMERGENCY;
        else if (count >= 2 && !std::strcmp(args[1], "normal")) request.stop.behavior = StopBehavior::PROFILE_NORMAL;
        else { error(id, command, "unsupported_policy", LC57_PROFILE_ID); return; }
    } else if (pause) {
        request.nativeAction = LC::NativeActionKind::PAUSE;
    } else if (!std::strcmp(args[0], "alarm")) {
        request.kind = ActionKind::CLEAR_ALARM;
        if (count > next && !std::strcmp(args[next], "allow-enable-change")) { request.allowEnableChange = true; ++next; }
    } else request.kind = ActionKind::CLEAR_POSITION;
    uint32_t address = count == next ? selectedAddress() : 0;
    if (count > next + 1 || (count > next && !ConsoleNumbers::number(args[next], address)) || !address || address > 247) {
        error(id, command, "invalid_address", LC57_PROFILE_ID); return;
    }
    if (!host_.startLc57Action) { error(id, command, "unavailable", LC57_PROFILE_ID); return; }
    beginWork();
    uint32_t operation = 0;
    const auto target = static_cast<uint8_t>(address);
    const auto result = availableSlot(false, false, stop) == OUTSTANDING_SLOTS ? Action::BUSY :
        host_.startLc57Action(host_.context, id, target, request, operation);
    if (result == Action::OK) track(id, operation, false, false, stop);
    if (stop && outputPending()) retainStopReply(id, command, result, target, operation, false, 0, false, LC57_PROFILE_ID);
    else action(id, command, result, target, operation, false, 0, false, LC57_PROFILE_ID);
}

bool Console::reportLc57Action(uint32_t id, uint8_t address, uint32_t operationId, const Lc57ActionResult& result,
        const HostTuple* serial, uint32_t generation) noexcept {
    if (outputPending()) return false;
    setReportSerial(serial, generation);
    for (auto& item : outstanding_) {
        if (item.commandId != id || item.operationId != operationId || item.transferred) continue;
        outputFormat_ = item.format;
        syntax_ = helpCommand_ = nullptr;
        if (!formatLc57Action(id, id, address, operationId, result, false, false)) return false;
        if (item.operationId == operationId) item.transferred = true;
        return true;
    }
    return false;
}

bool Console::formatLc57Action(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
        const Lc57ActionResult& result, bool inspection, bool pending) noexcept {
    using MotorControlRS::ActionKind;
    using MotorControlRS::ActionState;
    const auto& action = result.action;
    const char* kind = action.nativeAction == LC::NativeActionKind::PAUSE ? "pause" :
        action.kind == ActionKind::STOP ? action.controlWord == 0 ? "normal_stop" : "emergency_stop" :
        action.kind == ActionKind::CLEAR_ALARM ? "alarm_reset" : "position_zero";
    std::size_t used = 0;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,"
        "\"operation_id\":%lu,\"address\":%u,\"pending\":%s,\"action_kind\":\"%s\","
        "\"interrupted_operation_id\":%lu,\"interrupting_stop_id\":%lu,\"owned_jog_operation_id\":%lu,"
        "\"binding_generation\":%lu,\"configuration_generation\":%lu,\"deadline_us\":%llu,\"dispatch_deadline_us\":%llu",
        inspection ? "reply" : "lc57_action", LC57_PROFILE_ID, static_cast<unsigned long>(id),
        inspection ? "result" : "lc57-action", static_cast<unsigned long>(commandId),
        static_cast<unsigned long>(operationId), address, boolean(pending), kind,
        static_cast<unsigned long>(result.interruptedOperationId), static_cast<unsigned long>(result.interruptingStopId),
        static_cast<unsigned long>(action.ownedJogOperationId),
        static_cast<unsigned long>(action.binding.read.target.generation),
        static_cast<unsigned long>(action.binding.read.configurationGeneration),
        static_cast<unsigned long long>(action.deadlineUs), static_cast<unsigned long long>(action.dispatchDeadlineUs))) return false;
    if (pending) {
        if (!append(output_, sizeof(output_), used, ",\"ok\":true,\"result\":\"pending\"}")) return false;
    } else {
        const bool ok = action.state == ActionState::SUCCEEDED && !result.stale;
        char prior[8] = "null", clear[8] = "null", alarm[8] = "null", status[8] = "null";
        if (action.defaultEnableKnown) std::snprintf(prior, sizeof(prior), "%u", action.rawDefaultEnable);
        if (action.clearOnEnableKnown) std::snprintf(clear, sizeof(clear), "%u", action.rawClearOnEnable);
        if (action.postResetAlarmKnown) {
            std::snprintf(status, sizeof(status), "%u", action.rawPostResetStatus);
            std::snprintf(alarm, sizeof(alarm), "%s", boolean(action.postResetAlarm));
        }
        if (!append(output_, sizeof(output_), used,
            ",\"ok\":%s,\"stale\":%s,\"outcome\":\"%s\",\"owner_outcome\":\"%s\",\"reason\":\"%s\","
            "\"cancellation\":\"%s\",\"execution\":\"%s\",\"completion\":\"not_observed\",\"acknowledged_writes\":%u,"
            "\"status\":\"%s\",\"detail\":%ld,\"prior_default_enable\":%s,\"clear_on_enable\":%s,"
            "\"post_reset_status\":%s,\"post_reset_alarm\":%s,\"allow_enable_change\":%s,"
            "\"coordinate_may_have_changed\":%s,\"coordinate_generation_before\":%lu,\"coordinate_generation_after\":%lu,"
            "\"steps\":[",
            boolean(ok), boolean(result.stale), motorOutcome(action.outcome), outcomeName(result.ownerOutcome),
            Rtu::reasonName(result.reason), cancellationName(result.cancellation), executionName(action.execution),
            action.acknowledgedWrites, MotorControlRS::errToString(action.status.code), static_cast<long>(action.status.detail),
            prior, clear, status, alarm, boolean(action.allowEnableChange), boolean(action.coordinateMayHaveChanged),
            static_cast<unsigned long>(action.binding.coordinateGeneration),
            static_cast<unsigned long>(result.coordinateGenerationAfter))) return false;
        for (const auto& step : action.observations) {
            if (!step.reg) break;
            char raw[2 * sizeof(step.raw) + 1];
            hex(step.raw, step.length, raw, sizeof(raw));
            if (!append(output_, sizeof(output_), used,
                "%s{\"reg\":%u,\"value\":%u,\"write\":%s,\"rx_hex\":\"%s\",\"received_length\":%u,"
                "\"tx_accepted\":%u,\"tx_complete\":%s,\"qualified\":%s,\"response_confirmed\":%s,"
                "\"earliest_us\":%llu,\"latest_us\":%llu,\"execution\":\"%s\",\"status\":\"%s\",\"detail\":%ld}",
                &step == action.observations ? "" : ",", step.reg, step.value, boolean(step.write), raw,
                static_cast<unsigned>(step.receivedLength), static_cast<unsigned>(step.txAccepted), boolean(step.txComplete),
                boolean(step.qualified), boolean(step.responseConfirmed), static_cast<unsigned long long>(step.earliestUs),
                static_cast<unsigned long long>(step.latestUs), executionName(step.execution),
                MotorControlRS::errToString(step.status.code), static_cast<long>(step.status.detail))) return false;
        }
        if (!append(output_, sizeof(output_), used, "]}")) return false;
    }
    if (!appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId);
    return true;
}

void Console::lc57ReadRoute(uint32_t id, char** args, std::size_t count) noexcept {
    const char* command = "lc57-read";
    LC::ReadRequest request;
    if (!count) { error(id, command, "invalid_arguments", LC57_PROFILE_ID); return; }
    if (!std::strcmp(args[0], "config")) request.kind = LC::ReadKind::CONFIG;
    else if (!std::strcmp(args[0], "state")) request.kind = LC::ReadKind::STATE;
    else if (!std::strcmp(args[0], "jog")) request.kind = LC::ReadKind::VELOCITY_PARAMETERS;
    else if (!std::strcmp(args[0], "home")) request.kind = LC::ReadKind::HOMING_PARAMETERS;
    else if (!std::strcmp(args[0], "segment")) request.kind = LC::ReadKind::SEGMENT;
    else { error(id, command, "unsupported", LC57_PROFILE_ID); return; }
    std::size_t next = 1;
    if (request.kind == LC::ReadKind::SEGMENT) {
        uint32_t segment = 0;
        if (count < 2 || !ConsoleNumbers::number(args[next++], segment) || segment >= LC::SEGMENT_COUNT) {
            error(id, command, "invalid_segment", LC57_PROFILE_ID); return;
        }
        request.segment = static_cast<uint8_t>(segment);
    }
    uint32_t address = count == next ? selectedAddress() : 0;
    if (count > next + 1 || (count > next && !ConsoleNumbers::number(args[next], address)) || !address || address > 247) {
        error(id, command, "invalid_address", LC57_PROFILE_ID); return;
    }
    if (!host_.startLc57Read) { error(id, command, "unavailable", LC57_PROFILE_ID); return; }
    beginWork();
    uint32_t operation = 0;
    const auto target = static_cast<uint8_t>(address);
    const auto result = availableSlot() == OUTSTANDING_SLOTS ? Action::BUSY :
        host_.startLc57Read(host_.context, id, target, request, operation);
    if (result == Action::OK) track(id, operation);
    action(id, command, result, target, result == Action::OK ? operation : 0, false, 0, false, LC57_PROFILE_ID);
}

void Console::lc57QualificationRoute(uint32_t id, char** args, std::size_t count) noexcept {
    const char* command = "lc57-qualify";
    uint32_t address = 0;
    if ((count != 1 && count != 3) || !ConsoleNumbers::number(args[0], address) || !address || address > 247) {
        error(id, command, "invalid_arguments", LC57_PROFILE_ID); return;
    }
    Lc57QualificationCommand requested;
    if (count == 3) {
        const char* fact = args[1];
        const char* value = args[2];
        if (!std::strcmp(fact, "variant")) {
            if (!std::strcmp(value, "r")) requested.variant = LC::Variant::OPEN_LOOP_R;
            else if (!std::strcmp(value, "rc")) requested.variant = LC::Variant::CLOSED_LOOP_RC;
            else if (std::strcmp(value, "clear")) { error(id, command, "invalid_variant", LC57_PROFILE_ID); return; }
        } else {
            if (!std::strcmp(fact, "status")) requested.fact = Lc57Fact::STATUS_WORD;
            else if (!std::strcmp(fact, "stationary")) requested.fact = Lc57Fact::STATIONARY;
            else { error(id, command, "unsupported", LC57_PROFILE_ID); return; }
            if (!std::strcmp(value, "set")) requested.enabled = true;
            else if (std::strcmp(value, "clear")) { error(id, command, "invalid_arguments", LC57_PROFILE_ID); return; }
        }
    }
    if (!host_.lc57Qualification) { error(id, command, "unavailable", LC57_PROFILE_ID); return; }
    LC::ReadQualification facts;
    const auto target = static_cast<uint8_t>(address);
    const auto result = host_.lc57Qualification(host_.context, target, count == 3 ? &requested : nullptr, facts);
    if (result != Action::OK) { action(id, command, result, target, 0, false, 0, false, LC57_PROFILE_ID); return; }
    const auto& serial = facts.binding.activeSerial;
    std::snprintf(output_, sizeof(output_),
        "{\"type\":\"reply\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"%s\",\"ok\":true,"
        "\"address\":%u,\"binding_generation\":%lu,\"configuration_generation\":%lu,\"baud\":%lu,\"format\":\"8N1\","
        "\"variant\":\"%s\",\"status_word_qualified\":%s,\"stationary_qualified\":%s,\"stationary_observed_us\":%llu}",
        LC57_PROFILE_ID, static_cast<unsigned long>(id), command, target,
        static_cast<unsigned long>(facts.binding.target.generation), static_cast<unsigned long>(facts.binding.configurationGeneration),
        static_cast<unsigned long>(serial.baud), variantName(facts.variant), boolean(facts.statusWordQualified),
        boolean(facts.stationaryQualified), static_cast<unsigned long long>(facts.stationaryObservedUs));
    emit();
}

bool Console::reportLc57Read(uint32_t id, uint8_t address, uint32_t operationId, const Lc57ReadResult& result,
        const HostTuple* serial, uint32_t generation) noexcept {
    if (outputPending()) return false;
    setReportSerial(serial, generation);
    for (auto& item : outstanding_) {
        if (item.commandId != id || item.operationId != operationId || item.transferred) continue;
        outputFormat_ = item.format;
        syntax_ = helpCommand_ = nullptr;
        if (!formatLc57Read(id, id, address, operationId, result, false, false)) return false;
        if (item.operationId == operationId) item.transferred = true;
        return true;
    }
    return false;
}

bool Console::formatLc57Read(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
        const Lc57ReadResult& result, bool inspection, bool pending) noexcept {
    const auto& read = result.read;
    std::size_t used = 0;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,"
        "\"operation_id\":%lu,\"address\":%u,\"pending\":%s,\"read_kind\":\"%s\","
        "\"binding_generation\":%lu,\"configuration_generation\":%lu,\"interrupting_stop_id\":%lu",
        inspection ? "reply" : "lc57_read", LC57_PROFILE_ID, static_cast<unsigned long>(id),
        inspection ? "result" : "lc57-read", static_cast<unsigned long>(commandId),
        static_cast<unsigned long>(operationId), address, boolean(pending), readKind(read.request.kind),
        static_cast<unsigned long>(read.binding.target.generation),
        static_cast<unsigned long>(read.binding.configurationGeneration),
        static_cast<unsigned long>(result.interruptingStopId))) return false;
    if (pending) {
        if (!append(output_, sizeof(output_), used, ",\"ok\":true,\"result\":\"pending\"}")) return false;
    } else {
        const bool ok = read.state == MotorControlRS::ReadState::SUCCEEDED && !result.stale;
        if (!append(output_, sizeof(output_), used,
            ",\"ok\":%s,\"stale\":%s,\"outcome\":\"%s\",\"owner_outcome\":\"%s\",\"reason\":\"%s\","
            "\"cancellation\":\"%s\",\"status\":\"%s\",\"detail\":%ld,\"completed_steps\":%u",
            boolean(ok), boolean(result.stale), lcReadOutcome(read.outcome), outcomeName(result.outcome),
            Rtu::reasonName(result.reason), cancellationName(result.cancellation), MotorControlRS::errToString(read.status.code),
            static_cast<long>(read.status.detail), read.step)) return false;
        if (ok && !formatObservation(output_, sizeof(output_), used, read)) return false;
        if (!append(output_, sizeof(output_), used, ",\"steps\":[")) return false;
        for (const auto& step : read.observations) {
            if (!step.count) break;
            char raw[2 * sizeof(step.raw) + 1];
            hex(step.raw, step.length, raw, sizeof(raw));
            if (!append(output_, sizeof(output_), used,
                "%s{\"first\":%u,\"count\":%u,\"rx_hex\":\"%s\",\"received_length\":%u,\"tx_accepted\":%u,"
                "\"qualified\":%s,\"response_confirmed\":%s,\"eligible_us\":%llu,\"earliest_us\":%llu,\"latest_us\":%llu,"
                "\"frame_error\":%u,\"status\":\"%s\",\"detail\":%ld}",
                &step == read.observations ? "" : ",", step.first, step.count, raw,
                static_cast<unsigned>(step.receivedLength), static_cast<unsigned>(step.txAccepted),
                boolean(step.qualified), boolean(step.responseConfirmed), static_cast<unsigned long long>(step.eligibleUs),
                static_cast<unsigned long long>(step.earliestUs),
                static_cast<unsigned long long>(step.latestUs), static_cast<unsigned>(step.frameError),
                MotorControlRS::errToString(step.status.code), static_cast<long>(step.status.detail))) return false;
        }
        if (!append(output_, sizeof(output_), used, "]}")) return false;
    }
    if (!appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId);
    return true;
}

bool Console::reportLc57Probe(uint32_t id, uint8_t address, uint32_t operationId, const Lc57ProbeResult& result,
                              const HostTuple* serial, uint32_t generation) noexcept {
    if (outputPending()) return false;
    setReportSerial(serial, generation);
    for (auto& item : outstanding_) {
        if (item.commandId != id || item.operationId != operationId || item.transferred) continue;
        outputFormat_ = item.format;
        syntax_ = helpCommand_ = nullptr;
        if (!formatLc57Probe(id, id, address, operationId, result, false, false)) return false;
        if (item.operationId == operationId) item.transferred = true;
        return true;
    }
    return false;
}

bool Console::formatLc57Probe(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                              const Lc57ProbeResult& result, bool inspection, bool pending) noexcept {
    using namespace ConsoleReport;
    std::size_t used = 0;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,"
        "\"operation_id\":%lu,\"address\":%u,\"pending\":%s,\"interrupting_stop_id\":%lu",
        inspection ? "reply" : "lc57_probe", LC57_PROFILE_ID, static_cast<unsigned long>(id),
        inspection ? "result" : "lc57-probe", static_cast<unsigned long>(commandId),
        static_cast<unsigned long>(operationId), address, boolean(pending),
        static_cast<unsigned long>(result.interruptingStopId))) return false;
    if (pending) {
        if (!append(output_, sizeof(output_), used, ",\"ok\":true,\"result\":\"pending\"}")) return false;
    } else {
        const auto& obs = result.observation;
        const auto& p = obs.provenance;
        const bool ok = obs.outcome == MotorControlRS::ProbeOutcome::RESPONDER && !result.stale;
        char rx[2 * sizeof(p.raw) + 1], subdivision[8] = "null";
        hex(p.raw, p.length, rx, sizeof(rx));
        if (obs.rawSubdivisionKnown) std::snprintf(subdivision, sizeof(subdivision), "%u", obs.rawSubdivision);
        if (!append(output_, sizeof(output_), used,
            ",\"ok\":%s,\"stale\":%s,\"owner_outcome\":\"%s\",\"reason\":\"%s\",\"cancellation\":\"%s\","
            "\"outcome\":\"%s\",\"execution\":\"%s\",\"status\":\"%s\",\"detail\":%ld,\"frame_error\":%u,"
            "\"confidence\":\"%s\",\"raw_subdivision\":%s,\"manufacturer_confirmed\":false,\"exact_model_confirmed\":false,"
            "\"first\":16,\"count\":1,\"target\":%lu,\"binding_generation\":%lu,\"timing_qualified\":%s,"
            "\"tx_accepted\":%u,\"rx_hex\":\"%s\",\"received_length\":%u,"
            "\"observed_earliest_us\":%llu,\"observed_latest_us\":%llu,\"delivered_us\":%llu}",
            boolean(ok), boolean(result.stale), outcomeName(result.outcome), Rtu::reasonName(result.reason),
            cancellationName(result.cancellation), probeOutcome(obs.outcome), executionName(obs.execution),
            MotorControlRS::errToString(obs.status.code), static_cast<long>(obs.status.detail), static_cast<unsigned>(p.frameError),
            obs.confidence == MotorControlRS::ProbeConfidence::RESPONDER_ONLY ? "responder_only" : "none", subdivision,
            static_cast<unsigned long>(obs.target.id), static_cast<unsigned long>(obs.target.generation), boolean(p.qualified),
            static_cast<unsigned>(p.txAccepted), rx, static_cast<unsigned>(p.receivedLength),
            static_cast<unsigned long long>(p.earliestUs), static_cast<unsigned long long>(p.latestUs),
            static_cast<unsigned long long>(p.deliveredUs))) return false;
    }
    if (!appendReportSerial(used)) return false;
    emit(inspection ? 0 : operationId);
    return true;
}

}}
