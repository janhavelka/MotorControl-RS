// SPDX-License-Identifier: MIT
#include "ProbeConsole.h"
#include "ConsoleNumbers.h"
#include "ConsoleReport.h"
#include <cstring>

namespace MotorControlRSExample { namespace Probe {
namespace {
namespace LC = MotorControlRS::Lichuan_LC57BK_RS485;
using namespace ConsoleReport;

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
    if (count && !std::strcmp(args[0], "qualify")) { lc57QualificationRoute(id, args + 1, count - 1); return; }
    if (count == 1 && !std::strcmp(args[0], "caps")) {
        const auto read = LC::readCapabilities();
        const auto probe = LC::probeCapabilities();
        const auto actions = LC::actionCapabilities();
        std::snprintf(output_, sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"lc57-caps\",\"ok\":true,"
            "\"probe\":%s,\"identity\":%s,\"config\":%s,\"state\":%s,\"segment\":true,\"jog_parameters\":%s,"
            "\"homing_parameters\":%s,\"scan\":false,\"probe_first\":%u,\"probe_count\":%u,"
            "\"max_read_steps\":%u,\"max_read_reply_bytes\":%u,\"alarm_cause_read\":false,"
            "\"emergency_stop\":%s,\"alarm_reset\":%s,\"position_zero\":%s,"
            "\"normal_stop\":%s,\"enable\":%s,\"release\":%s,\"observed_stop\":%s,\"device_queue_guarantee\":%s}",
            LC57_PROFILE_ID, static_cast<unsigned long>(id), boolean(read.probe), boolean(read.identity),
            boolean(read.config), boolean(read.state), boolean(read.velocityParameters), boolean(read.homingParameters),
            probe.probeFirst, probe.probeCount, read.maxSteps, read.maxReplyBytes,
            boolean(actions.emergencyStop), boolean(actions.alarmReset), boolean(actions.clearPosition),
            boolean(actions.normalStop), boolean(actions.enable), boolean(actions.release),
            boolean(actions.observedStop), boolean(actions.deviceQueueGuarantee));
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

void Console::lc57ActionRoute(uint32_t id, char** args, std::size_t count) noexcept {
    using MotorControlRS::ActionKind;
    using MotorControlRS::StopBehavior;
    const char* command = "lc57-action";
    Lc57ActionCommand request;
    const bool stop = !std::strcmp(args[0], "stop");
    std::size_t next = 2;
    if (stop) {
        if (count >= 2 && !std::strcmp(args[1], "emergency")) request.stop.behavior = StopBehavior::PROFILE_EMERGENCY;
        else if (count >= 2 && !std::strcmp(args[1], "normal")) request.stop.behavior = StopBehavior::PROFILE_NORMAL;
        else { error(id, command, "unsupported_policy", LC57_PROFILE_ID); return; }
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
    const char* kind = action.kind == ActionKind::STOP ? "emergency_stop" :
        action.kind == ActionKind::CLEAR_ALARM ? "alarm_reset" : "position_zero";
    std::size_t used = 0;
    if (!append(output_, sizeof(output_), used,
        "{\"type\":\"%s\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"%s\",\"command_id\":%lu,"
        "\"operation_id\":%lu,\"address\":%u,\"pending\":%s,\"action_kind\":\"%s\","
        "\"interrupted_operation_id\":%lu,\"interrupting_stop_id\":%lu,"
        "\"binding_generation\":%lu,\"configuration_generation\":%lu,\"deadline_us\":%llu,\"dispatch_deadline_us\":%llu",
        inspection ? "reply" : "lc57_action", LC57_PROFILE_ID, static_cast<unsigned long>(id),
        inspection ? "result" : "lc57-action", static_cast<unsigned long>(commandId),
        static_cast<unsigned long>(operationId), address, boolean(pending), kind,
        static_cast<unsigned long>(result.interruptedOperationId), static_cast<unsigned long>(result.interruptingStopId),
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
