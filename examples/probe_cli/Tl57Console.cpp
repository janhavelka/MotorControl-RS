// SPDX-License-Identifier: MIT
#include "FamilyProbeReport.h"
#include "ConsoleNumbers.h"
#include <cstring>

namespace MotorControlRSExample { namespace Probe {
namespace {
namespace Tl = MotorControlRS::Lichuan_TL57_RS485;
using namespace ConsoleReport;

const char* readKind(Tl::ReadKind kind) {
    switch (kind) {
    case Tl::ReadKind::VERSIONS: return "versions";
    case Tl::ReadKind::STATE: return "state";
    case Tl::ReadKind::CONFIGURATION: return "config";
    }
    return "unknown";
}

bool formatState(char* out, std::size_t capacity, std::size_t& used, const Tl::StateObservation& s) {
    const auto& flags = s.flags;
    const char* meaning = s.positionMeaning == Tl::PositionMeaning::COMMAND_PULSES ? "command_pulses" :
        s.positionMeaning == Tl::PositionMeaning::UNSCALED_FEEDBACK ? "unscaled_feedback" : "unresolved";
    return append(out, capacity, used,
        ",\"raw_status\":%u,\"reserved_status\":%u,\"raw_alarm\":%u,\"alarm_kind\":%u,"
        "\"in_position\":%s,\"homed\":%s,\"running\":%s,\"fault\":%s,\"enabled\":%s,"
        "\"positive_soft_limit\":%s,\"negative_soft_limit\":%s,\"raw_inputs\":%u,\"raw_outputs\":%u,"
        "\"inputs\":[%s,%s,%s,%s,%s],\"outputs\":[%s,%s],\"raw_position\":%ld,\"position_meaning\":\"%s\",\"speed_rpm\":%d",
        s.rawStatus, s.reservedStatus, s.rawAlarm, static_cast<unsigned>(s.alarm), boolean(flags.inPosition),
        boolean(flags.homed), boolean(flags.running), boolean(flags.fault), boolean(flags.enabled),
        boolean(flags.positiveSoftLimit), boolean(flags.negativeSoftLimit), s.rawInputs, s.rawOutputs,
        boolean(s.inputs[0]), boolean(s.inputs[1]), boolean(s.inputs[2]), boolean(s.inputs[3]), boolean(s.inputs[4]),
        boolean(s.outputs[0]), boolean(s.outputs[1]), static_cast<long>(s.rawPosition), meaning, s.speedRpm);
}

template<std::size_t N>
bool formatWords(char* out, std::size_t capacity, std::size_t& used, const uint16_t (&words)[N]) {
    for (std::size_t i = 0; i < N; ++i)
        if (!append(out, capacity, used, "%s%u", i ? "," : "", words[i])) return false;
    return true;
}

bool formatConfiguration(char* out, std::size_t capacity, std::size_t& used, const Tl::ConfigurationObservation& c) {
    const char* loop = c.configuredLoop == Tl::LoopMode::OPEN ? "open" :
        c.configuredLoop == Tl::LoopMode::CLOSED ? "closed" : "unknown";
    if (!append(out, capacity, used, ",\"raw_input_polarity\":%u,\"input_assignments\":[", c.rawInputPolarity)) return false;
    for (std::size_t i = 0; i < Tl::INPUT_COUNT; ++i) {
        const auto& di = c.inputs[i];
        if (!append(out, capacity, used, "%s{\"raw_function\":%u,\"known\":%s,\"normally_closed\":%s}",
                    i ? "," : "", di.rawFunction, boolean(di.function != Tl::InputFunction::UNKNOWN),
                    boolean(di.normallyClosed))) return false;
    }
    return append(out, capacity, used,
        "],\"input_filter\":%u,\"raw_output_polarity\":%u,\"output_functions\":[%u,%u],\"raw_forced_output\":%u,"
        "\"stored_address\":%u,\"stored_format\":%u,\"stored_baud\":%u,\"raw_direction\":%u,\"subdivision\":%u,"
        "\"subdivision_in_range\":%s,\"raw_limit_stop_mode\":%u,\"raw_soft_limit_enable\":%u,"
        "\"raw_path_trigger_policy\":%u,\"raw_path_coordinate_mode\":%u,\"jog_speed_rpm\":%d,"
        "\"jog_acceleration_ms\":%u,\"jog_deceleration_ms\":%u,\"position_start_rpm\":%u,\"position_acceleration_ms\":%u,"
        "\"position_deceleration_ms\":%u,\"position_rpm\":%u,\"position_target\":%ld,\"home_method\":%u,"
        "\"home_search_rpm\":%u,\"home_creep_rpm\":%u,\"home_ramp_ms\":%u,\"home_offset\":%ld,"
        "\"positive_limit\":%ld,\"negative_limit\":%ld,\"configured_loop\":\"%s\",\"factory_0100\":[",
        c.inputFilter, c.rawOutputPolarity, c.rawOutputFunction[0], c.rawOutputFunction[1], c.rawForcedOutput,
        c.storedAddress, c.storedSerialFormat, c.storedBaud, c.rawDirection, c.subdivision, boolean(c.subdivisionInRange),
        c.rawLimitStopMode, c.rawSoftLimitEnable, c.rawPathTriggerPolicy, c.rawPathCoordinateMode, c.jogSpeedRpm,
        c.jogAccelerationMs, c.jogDecelerationMs, c.positionStartRpm, c.positionAccelerationMs, c.positionDecelerationMs,
        c.positionRpm, static_cast<long>(c.positionTarget), c.homeMethod, c.homeSearchRpm, c.homeCreepRpm,
        c.homeRampMs, static_cast<long>(c.homeOffset), static_cast<long>(c.positiveLimit), static_cast<long>(c.negativeLimit),
        loop) && formatWords(out, capacity, used, c.factory0100) &&
        append(out, capacity, used, "],\"factory_0109\":[") && formatWords(out, capacity, used, c.factory0109) &&
        append(out, capacity, used, "]");
}

const char* settingsKind(Tl::SettingsKind kind) {
    switch (kind) {
    case Tl::SettingsKind::PATH_POLICY: return "policy";
    case Tl::SettingsKind::POSITION_SLOT: return "position";
    case Tl::SettingsKind::SPEED_SLOT: return "speed";
    case Tl::SettingsKind::NONE: break;
    }
    return "none";
}

const char* settingsEffect(Tl::SettingsEffect effect) {
    switch (effect) {
    case Tl::SettingsEffect::NOT_WRITTEN: return "not_written";
    case Tl::SettingsEffect::UNCHANGED: return "unchanged";
    case Tl::SettingsEffect::PARTIAL: return "partial";
    case Tl::SettingsEffect::UNKNOWN: return "unknown";
    case Tl::SettingsEffect::WRITTEN: return "written";
    case Tl::SettingsEffect::VERIFIED: return "verified";
    }
    return "unknown";
}

// Input index of a path function; -1 when no input is assigned.
int pathInput(uint8_t input) { return input == Tl::NO_INPUT ? -1 : input; }

// Configured stored-path triggers and selectors. Armed is not executed.
bool formatArming(char* out, std::size_t capacity, std::size_t& used, const Tl::ConfigurationObservation& c) {
    Tl::PathArming a;
    if (!Tl::getPathArming(c, a)) return append(out, capacity, used, ",\"path_arming\":\"unresolved\"");
    return append(out, capacity, used,
        ",\"path_arming\":{\"position_trigger\":%d,\"speed_trigger\":%d,\"selectors\":[%d,%d,%d,%d],\"reachable_slots\":%u}",
        pathInput(a.positionTrigger), pathInput(a.speedTrigger), pathInput(a.selectors[0]), pathInput(a.selectors[1]),
        pathInput(a.selectors[2]), pathInput(a.selectors[3]), a.reachableSlots);
}

template<std::size_t N>
bool formatRegisterWords(char* out, std::size_t capacity, std::size_t& used, const char* key, const uint16_t (&words)[N],
                         uint8_t count) {
    if (!append(out, capacity, used, ",\"%s\":[", key)) return false;
    for (uint8_t i = 0; i < count && i < N; ++i)
        if (!append(out, capacity, used, "%s%u", i ? "," : "", words[i])) return false;
    return append(out, capacity, used, "]");
}

// The typed value a succeeded context publishes; known is false otherwise.
bool formatSettingsValue(char* out, std::size_t capacity, std::size_t& used, const Tl::SettingsContext& s) {
    Tl::PathPolicy policy;
    Tl::PositionSlot position;
    Tl::SpeedSlot speed;
    if (s.candidate.kind == Tl::SettingsKind::PATH_POLICY && Tl::getPathPolicy(s, policy))
        return append(out, capacity, used, ",\"value_known\":true,\"busy_policy\":\"%s\",\"coordinate\":\"%s\"",
            policy.busy == Tl::BusyPolicy::IGNORE ? "ignore" : "interrupt",
            policy.coordinate == Tl::PathCoordinate::ABSOLUTE ? "absolute" : "relative");
    if (s.candidate.kind == Tl::SettingsKind::POSITION_SLOT && Tl::getPositionSlot(s, position))
        return append(out, capacity, used,
            ",\"value_known\":true,\"target\":%ld,\"rpm\":%u,\"acceleration_ms\":%u,\"deceleration_ms\":%u",
            static_cast<long>(position.target), position.speedRpm, position.accelerationMs, position.decelerationMs);
    if (s.candidate.kind == Tl::SettingsKind::SPEED_SLOT && Tl::getSpeedSlot(s, speed))
        return append(out, capacity, used, ",\"value_known\":true,\"rpm\":%d,\"acceleration_ms\":%u,\"deceleration_ms\":%u",
            speed.speedRpm, speed.accelerationMs, speed.decelerationMs);
    return append(out, capacity, used, ",\"value_known\":false");
}

bool formatObservation(char* out, std::size_t capacity, std::size_t& used, const Tl::ReadContext& read) {
    if (read.kind == Tl::ReadKind::VERSIONS) {
        Tl::VersionObservation value;
        return Tl::getVersions(read, value) &&
            append(out, capacity, used, ",\"raw_version_1\":%u,\"raw_version_2\":%u", value.word1, value.word2);
    }
    if (read.kind == Tl::ReadKind::STATE) {
        Tl::StateObservation value;
        return Tl::getState(read, value) && formatState(out, capacity, used, value);
    }
    Tl::ConfigurationObservation value;
    return Tl::getConfiguration(read, value) && formatConfiguration(out, capacity, used, value) &&
        formatArming(out, capacity, used, value);
}
} // namespace

void Console::familyProbeRoute(uint32_t id, char** args, std::size_t count, const char* command,
                              const char* profile, StartProbe start) noexcept {
    if (count > 2) { error(id, command, "invalid_arguments", profile); return; }
    uint32_t address = 0;
    if (count == 2) {
        if (!ConsoleNumbers::number(args[1], address)) address = 0;
    } else {
        if (!host_.snapshot) { error(id, command, "unavailable", profile); return; }
        Snapshot data;
        host_.snapshot(host_.context, data);
        address = data.address;
    }
    if (address < 1 || address > 247) { error(id, command, "invalid_address", profile); return; }
    if (!start) { error(id, command, "unavailable", profile); return; }
    uint32_t operation = 0;
    const auto target = static_cast<uint8_t>(address);
    const bool available = availableSlot() != OUTSTANDING_SLOTS;
    if (available) beginWork();
    const Action result = available ? start(host_.context, id, target, operation) : Action::BUSY;
    if (result == Action::OK) track(id, operation);
    action(id, command, result, target, result == Action::OK ? operation : 0, false, 0, false, profile);
}

void Console::tl57Route(uint32_t id, char** args, std::size_t count) noexcept {
    const bool stop = count && !std::strcmp(args[0], "stop");
    if (outputPending() && !stop) { ++inputDropped_; return; }
    if (count && (!std::strcmp(args[0],"jog") || !std::strcmp(args[0],"velocity"))) {
        tl57JogRoute(id,args,count); return;
    }
    if (count && !std::strcmp(args[0], "move")) { tl57MoveRoute(id, args, count); return; }
    if (count && !std::strcmp(args[0], "path")) { tl57PathRoute(id, args, count); return; }
    if (count && (stop || !std::strcmp(args[0], "enable") || !std::strcmp(args[0], "release") ||
        !std::strcmp(args[0], "clear-alarm") || !std::strcmp(args[0], "clear-position"))) {
        tl57ActionRoute(id, args, count);
        return;
    }
    if (count && !std::strcmp(args[0], "probe")) {
        familyProbeRoute(id, args, count, "tl57-probe", TL57_PROFILE_ID, host_.startTl57Probe);
        return;
    }
    if (!count || std::strcmp(args[0], "read")) { error(id, "tl57", "unsupported", TL57_PROFILE_ID); return; }
    if (count < 2 || count > 3) { error(id, "tl57-read", "invalid_arguments", TL57_PROFILE_ID); return; }
    Tl::ReadKind kind;
    if (!std::strcmp(args[1], "versions")) kind = Tl::ReadKind::VERSIONS;
    else if (!std::strcmp(args[1], "state")) kind = Tl::ReadKind::STATE;
    else if (!std::strcmp(args[1], "config")) kind = Tl::ReadKind::CONFIGURATION;
    else { error(id, "tl57-read", "invalid_kind", TL57_PROFILE_ID); return; }
    if (!host_.startTl57Read || (count == 2 && !host_.snapshot)) {
        error(id, "tl57-read", "unavailable", TL57_PROFILE_ID);
        return;
    }
    uint32_t address = 0;
    if (count == 3) {
        if (!ConsoleNumbers::number(args[2], address)) address = 0;
    } else {
        Snapshot data;
        host_.snapshot(host_.context, data);
        address = data.address;
    }
    if (!address || address > 247) { error(id, "tl57-read", "invalid_address", TL57_PROFILE_ID); return; }
    const auto target = static_cast<uint8_t>(address);
    uint32_t operation = 0;
    const bool available = availableSlot() != OUTSTANDING_SLOTS;
    if (available) beginWork();
    const Action result = available ? host_.startTl57Read(host_.context, id, target, kind, operation) : Action::BUSY;
    if (result == Action::OK) track(id, operation);
    action(id, "tl57-read", result, target, operation, false, 0, false, TL57_PROFILE_ID);
}

void Console::tl57JogRoute(uint32_t id, char** args, std::size_t count) noexcept {
    const char* name = "tl57-jog";
    if (count == 2 && !std::strcmp(args[1],"help")) {
        std::snprintf(output_,sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"tl57-jog\",\"ok\":true,"
            "\"usage\":\"tl57 jog|velocity SIGNED_RPM ACCEL_MS DECEL_MS DURATION_MS MAX_RPM MIN_RAMP_MS triggers-inhibited [ADDRESS]\"}",
            TL57_PROFILE_ID,static_cast<unsigned long>(id));
        emit(); return;
    }
    MotorControlRS::Rational rpm;
    uint32_t accel, decel, duration, maxRpm, minRamp, address = selectedAddress();
    if ((count != 8 && count != 9) || !parseExactNumber(args[1],rpm) ||
        rpm.denominator != 1 || rpm.numerator < -3000 || rpm.numerator > 3000 ||
        !ConsoleNumbers::number(args[2],accel) || accel > 2000 ||
        !ConsoleNumbers::number(args[3],decel) || decel > 2000 ||
        !ConsoleNumbers::number(args[4],duration) || !duration || duration > UINT32_MAX/1000 ||
        !ConsoleNumbers::number(args[5],maxRpm) || maxRpm > 3000 ||
        !ConsoleNumbers::number(args[6],minRamp) || minRamp > 2000 ||
        std::strcmp(args[7],"triggers-inhibited") || (count == 9 && !ConsoleNumbers::number(args[8],address)) ||
        !address || address > 247) { error(id,name,"invalid_jog_parameters",TL57_PROFILE_ID); return; }
    Tl57JogCommand cmd;
    cmd.native.rpm = static_cast<int16_t>(rpm.numerator);
    cmd.native.accelerationMs = accel; cmd.native.decelerationMs = decel; cmd.native.durationUs = duration*1000;
    cmd.maximumRpm = maxRpm; cmd.minimumRampMs = minRamp; cmd.externalTriggersInhibited = true;
    cmd.common = !std::strcmp(args[0],"velocity");
    if (cmd.common) {
        cmd.velocity.value = rpm; cmd.velocity.durationUs = cmd.native.durationUs;
        cmd.velocity.stop.behavior = MotorControlRS::StopBehavior::PROFILE_NORMAL;
        cmd.velocity.ramp = MotorControlRS::VelocityRamp::VERIFIED_CONFIGURED;
    }
    if (!host_.startTl57Jog) { error(id,name,"unavailable",TL57_PROFILE_ID); return; }
    beginWork();
    uint32_t operation = 0;
    const auto target = static_cast<uint8_t>(address);
    const auto result = availableSlot() == OUTSTANDING_SLOTS ? Action::BUSY :
        host_.startTl57Jog(host_.context,id,target,cmd,operation);
    if (result == Action::OK) track(id,operation);
    action(id,name,result,target,operation,false,0,false,TL57_PROFILE_ID);
}
bool Console::reportTl57Jog(uint32_t id, uint8_t address, uint32_t operationId, const Tl57JogResult& result,
        const HostTuple* serial, uint32_t generation) noexcept {
    return reportFamilyResult(id,address,operationId,result,serial,generation,&Console::formatTl57Jog);
}
bool Console::formatTl57Jog(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
        const Tl57JogResult& result, bool inspection, bool pending) noexcept {
    const auto& j = result.jog;
    std::size_t used = 0;
    if (!familyHead(used,id,commandId,address,operationId,inspection,pending,TL57_PROFILE_ID,"tl57-jog","tl57_jog") ||
        !append(output_,sizeof(output_),used,
        ",\"jog_rpm\":%d,\"duration_us\":%lu,\"stop_due_us\":%llu,\"stop_dispatch_deadline_us\":%llu,\"deadline_us\":%llu",
        int(j.command.rpm),static_cast<unsigned long>(j.command.durationUs),static_cast<unsigned long long>(j.stopDueUs),
        static_cast<unsigned long long>(j.stopDispatchDeadlineUs),static_cast<unsigned long long>(j.deadlineUs))) return false;
    if (pending) return familyTail(used,operationId,inspection,true);
    const auto appendWire = [&](const Tl::ActionStepObservation& s) {
        char raw[2*sizeof(s.raw)+1]; hex(s.raw,s.length,raw,sizeof(raw));
        return append(output_,sizeof(output_),used,
            "{\"reg\":%u,\"value\":%u,\"rx_hex\":\"%s\",\"tx_accepted\":%u,\"confirmed\":%s,\"lo\":%llu,\"hi\":%llu}",
            s.reg,s.value,raw,static_cast<unsigned>(s.txAccepted),boolean(s.responseConfirmed && s.qualified),
            static_cast<unsigned long long>(s.earliestUs),static_cast<unsigned long long>(s.latestUs));
    };
    if (!append(output_,sizeof(output_),used,
        ",\"ok\":%s,\"stale\":%s,\"outcome\":\"%s\",\"detail\":%ld,\"execution\":\"%s\",\"running_observed\":%s,"
        "\"stop_outcome\":\"%s\",\"stop_execution\":\"%s\",\"stopped_observed\":%s,\"stop_required\":%s,"
        "\"service_missed\":%s,\"recovery_operation_id\":%lu,\"recovered\":%s,\"stop_held\":%s,\"recovery_attempted\":%s,"
        "\"recovery_id\":%llu,\"before_recovery_outcome\":\"%s\",\"before_recovery_reason\":\"%s\","
        "\"interrupting_stop_id\":%lu,\"settled_stop_id\":%lu,\"owner_outcome\":\"%s\",\"reason\":\"%s\",\"setup\":[",
        boolean(!result.stale && j.state == MotorControlRS::ActionState::SUCCEEDED),boolean(result.stale),
        motorOutcome(j.outcome),static_cast<long>(j.status.detail),executionName(j.setup[5].execution),boolean(j.runningObserved),
        motorOutcome(j.stop.outcome),executionName(j.stop.execution),boolean(j.stop.completion == MotorControlRS::ActionCompletion::OBSERVED),
        boolean(j.needsStop && !result.settledStopId),boolean(j.serviceMissed),static_cast<unsigned long>(result.recoveryOperationId),
        boolean(result.recovery.id && result.recovery.outcome == Rtu::RecoveryOutcome::RECOVERED),boolean(result.stopHeld),
        boolean(result.attemptedRecovery),static_cast<unsigned long long>(result.recoveryId),
        result.stopHeld ? outcomeName(result.beforeRecoveryOutcome) : "none",Rtu::reasonName(result.beforeRecoveryReason),
        static_cast<unsigned long>(result.interruptingStopId),static_cast<unsigned long>(result.settledStopId),
        outcomeName(result.outcome),Rtu::reasonName(result.reason))) return false;
    for (const auto& s : j.setup) {
        if (!s.reg) break;
        char raw[2*sizeof(s.raw)+1]; hex(s.raw,s.length,raw,sizeof(raw));
        if (!append(output_,sizeof(output_),used,
            "%s{\"reg\":%u,\"value\":%u,\"rx_hex\":\"%s\",\"execution\":\"%s\",\"confirmed\":%s,\"tx_accepted\":%u,\"transport_detail\":%ld,\"hi\":%llu}",
            &s==j.setup ? "" : ",",s.reg,s.value,raw,executionName(s.execution),boolean(s.responseConfirmed && s.qualified),
            static_cast<unsigned>(s.txAccepted),static_cast<long>(s.transportDetail),
            static_cast<unsigned long long>(s.latestUs))) return false;
    }
    char activity[2*sizeof(j.activity.raw)+1], poll[2*sizeof(j.lastPoll.raw)+1];
    hex(j.activity.raw,j.activity.length,activity,sizeof(activity)); hex(j.lastPoll.raw,j.lastPoll.length,poll,sizeof(poll));
    if (!append(output_,sizeof(output_),used,"],\"activity_hex\":\"%s\",\"activity_lo\":%llu,\"activity_hi\":%llu,"
        "\"last_poll_hex\":\"%s\",\"last_poll_transport_detail\":%ld,\"polls\":%u,\"stop_steps\":[",activity,
        static_cast<unsigned long long>(j.activity.earliestUs),static_cast<unsigned long long>(j.activity.latestUs),poll,static_cast<long>(j.lastPoll.transportDetail),j.polls)) return false;
    for (uint8_t i=0;i<j.stop.attempts;++i)
        if ((i && !append(output_,sizeof(output_),used,",")) || !appendWire(j.stop.steps[i])) return false;
    if (!append(output_,sizeof(output_),used,"]}")) return false;
    return familyTail(used,operationId,inspection);
}

void Console::tl57MoveRoute(uint32_t id, char** args, std::size_t count) noexcept {
    using namespace MotorControlRS;
    const char* name = "tl57-move";
    if (count == 2 && !std::strcmp(args[1],"help")) {
        std::snprintf(output_,sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"tl57-move\",\"ok\":true,"
            "\"usage\":\"tl57 move rel|abs PULSES RPM START_RPM ACCEL_MS DECEL_MS write|update|stored ignore|interrupt "
            "MAX_RPM MIN_RAMP_MS MAX_TRAVEL open|closed-actual|closed-commanded "
            "[BASE_PULSES COUNTS_PER_PULSE TOLERANCE target|cycle] [poll-ms N] triggers-inhibited [ADDRESS]\"}",
            TL57_PROFILE_ID,static_cast<unsigned long>(id));
        emit(); return;
    }
    Tl57MoveCommand cli;
    auto& c = cli.command;
    auto& pos = c.move.position;
    uint32_t speed, start, accel, decel, maxRpm, minRamp;
    if (count < 14 || (std::strcmp(args[1],"rel") && std::strcmp(args[1],"abs")) ||
        !parseExactNumber(args[2],pos.value) || pos.value.denominator != 1 ||
        !ConsoleNumbers::number(args[3],speed) || !ConsoleNumbers::number(args[4],start) ||
        !ConsoleNumbers::number(args[5],accel) || !ConsoleNumbers::number(args[6],decel) ||
        !ConsoleNumbers::number(args[9],maxRpm) || !ConsoleNumbers::number(args[10],minRamp) ||
        !ConsoleNumbers::number(args[11],cli.maximumTravel) || speed > 3000 || start > 3000 ||
        accel > 2000 || decel > 2000 || maxRpm > UINT16_MAX || minRamp > UINT16_MAX) {
        error(id,name,"invalid_position_parameters",TL57_PROFILE_ID); return;
    }
    pos.relative = !std::strcmp(args[1],"rel"); pos.basis = RelativeBasis::COMMANDED;
    c.move.speedRpm = speed; c.startRpm = start; c.accelerationMs = accel; c.decelerationMs = decel;
    cli.maximumRpm = maxRpm; cli.minimumRampMs = minRamp;
    if (!std::strcmp(args[7],"write")) c.move.setup = MoveSetup::WRITE_ALL;
    else if (!std::strcmp(args[7],"update")) c.move.setup = MoveSetup::VERIFY_AND_UPDATE;
    else if (!std::strcmp(args[7],"stored")) c.move.setup = MoveSetup::USE_STORED;
    else { error(id,name,"invalid_setup",TL57_PROFILE_ID); return; }
    if (!std::strcmp(args[8],"interrupt")) c.busy = Tl::BusyPolicy::INTERRUPT;
    else if (std::strcmp(args[8],"ignore")) { error(id,name,"invalid_busy_policy",TL57_PROFILE_ID); return; }
    std::size_t next = 13;
    if (!std::strcmp(args[12],"open")) cli.loop = Tl::LoopMode::OPEN;
    else if (!std::strcmp(args[12],"closed-actual") || !std::strcmp(args[12],"closed-commanded")) {
        Rational base, ratio;
        if (count < 18 || !parseExactNumber(args[13],base) || base.denominator != 1 ||
            base.numerator < INT32_MIN || base.numerator > INT32_MAX || !parseExactNumber(args[14],ratio) ||
            ratio.numerator < INT32_MIN || ratio.numerator > INT32_MAX || ratio.denominator > INT32_MAX ||
            !ConsoleNumbers::number(args[15],cli.feedback.tolerance) || (std::strcmp(args[16],"target") && std::strcmp(args[16],"cycle"))) {
            error(id,name,"invalid_feedback",TL57_PROFILE_ID); return;
        }
        cli.loop = Tl::LoopMode::CLOSED; cli.closedBase = static_cast<int32_t>(base.numerator);
        cli.feedback.numerator = static_cast<int32_t>(ratio.numerator); cli.feedback.denominator = ratio.denominator;
        pos.basis = !std::strcmp(args[12],"closed-actual") ? RelativeBasis::ACTUAL : RelativeBasis::COMMANDED;
        c.witness = !std::strcmp(args[16],"cycle") ? Tl::PositionWitness::NATIVE_CYCLE : Tl::PositionWitness::TARGET;
        next = 17;
    } else { error(id,name,"invalid_loop",TL57_PROFILE_ID); return; }
    if (!std::strcmp(args[next],"poll-ms")) {
        uint32_t milliseconds = 0;
        if (count < next+3 || !ConsoleNumbers::number(args[next+1],milliseconds) ||
            !milliseconds || milliseconds > UINT32_MAX / 1000) { error(id,name,"invalid_poll_interval",TL57_PROFILE_ID); return; }
        c.pollIntervalUs = milliseconds * 1000;
        next += 2;
    }
    if (std::strcmp(args[next++],"triggers-inhibited")) { error(id,name,"qualification_required",TL57_PROFILE_ID); return; }
    uint32_t address = 0;
    if (!trailingAddress(id, name, TL57_PROFILE_ID, args, count, next, address)) return;
    if (!host_.startTl57Move) { error(id,name,"unavailable",TL57_PROFILE_ID); return; }
    beginWork();
    uint32_t operation = 0;
    auto target = static_cast<uint8_t>(address);
    const auto result = availableSlot() == OUTSTANDING_SLOTS ? Action::BUSY :
        host_.startTl57Move(host_.context,id,target,cli,operation);
    if (result == Action::OK) track(id,operation);
    action(id,name,result,target,operation,false,0,false,TL57_PROFILE_ID);
}

bool Console::reportTl57Move(uint32_t id, uint8_t address, uint32_t operationId, const Tl57MoveResult& result,
        const HostTuple* serial, uint32_t generation) noexcept {
    return reportFamilyResult(id,address,operationId,result,serial,generation,&Console::formatTl57Move);
}
bool Console::formatTl57Move(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
        const Tl57MoveResult& result, bool inspection, bool pending) noexcept {
    const auto& m = result.move;
    std::size_t used = 0;
    if (!familyHead(used,id,commandId,address,operationId,inspection,pending,TL57_PROFILE_ID,"tl57-move","tl57_move") ||
        !append(output_,sizeof(output_),used,
        ",\"position_kind\":\"finite\",\"effective_pulses\":%ld,\"endpoint_pulses\":%ld,"
        "\"reference_generation\":%lu,\"interrupting_stop_id\":%lu",
        static_cast<long>(m.target.effectiveNative),static_cast<long>(m.target.endpointNative),
        static_cast<unsigned long>(m.binding.referenceGeneration),static_cast<unsigned long>(result.interruptingStopId))) return false;
    if (pending) return familyTail(used,operationId,inspection,true);
    const char* completions[] = {"unobserved","commanded_endpoint","feedback_endpoint","native_cycle"};
    if (!append(output_,sizeof(output_),used,
        ",\"ok\":%s,\"stale\":%s,\"execution\":\"%s\",\"completion\":\"%s\",\"outcome\":\"%s\","
        "\"status\":\"%s\",\"detail\":%ld,\"reason\":\"%s\",\"setup_verified\":%s,\"running_observed\":%s,\"polls\":%u,"
        "\"loop\":\"%s\",\"busy_policy\":\"%s\",\"relative\":%s,\"native_cycle_requested\":%s,"
        "\"feedback_ratio\":[%ld,%lu],\"feedback_origin\":%ld,\"command_origin\":%ld,\"feedback_tolerance\":%lu,"
        "\"state_operation_id\":%lu,\"owner_outcome\":\"%s\",\"cancellation\":\"%s\","
        "\"state_earliest_us\":%llu,\"state_latest_us\":%llu",
        boolean(!result.stale && m.state == MotorControlRS::ActionState::SUCCEEDED),boolean(result.stale),executionName(m.trigger),
        completions[unsigned(m.completion)],motorOutcome(m.outcome),MotorControlRS::errToString(m.status.code),
        static_cast<long>(m.status.detail),Rtu::reasonName(result.reason),boolean(m.setupVerified),boolean(m.runningObserved),m.polls,
        m.loop == Tl::LoopMode::OPEN ? "open" : "closed",m.command.busy == Tl::BusyPolicy::IGNORE ? "ignore" : "interrupt",
        boolean(m.command.move.position.relative),boolean(m.command.witness == Tl::PositionWitness::NATIVE_CYCLE),
        static_cast<long>(m.feedback.numerator),static_cast<unsigned long>(m.feedback.denominator),
        static_cast<long>(m.feedback.feedbackOrigin),static_cast<long>(m.feedback.commandOrigin),static_cast<unsigned long>(m.feedback.tolerance),
        static_cast<unsigned long>(m.lastState.operationId),outcomeName(result.outcome),cancellationName(result.cancellation),
        static_cast<unsigned long long>(m.lastState.earliestUs),static_cast<unsigned long long>(m.lastState.latestUs)) ||
        !formatState(output_,sizeof(output_),used,m.lastState) || !append(output_,sizeof(output_),used,",\"steps\":[")) return false;
    for (uint8_t i=0; i<m.attempts; ++i) {
        const auto& s = m.steps[i];
        char tx[2*sizeof(s.request)+1], rx[2*sizeof(s.raw)+1];
        hex(s.request,s.requestLength,tx,sizeof(tx)); hex(s.raw,s.length,rx,sizeof(rx));
        if (!append(output_,sizeof(output_),used,
            "%s{\"reg\":%u,\"function\":%u,\"tx_hex\":\"%s\",\"rx_hex\":\"%s\",\"tx_accepted\":%u,"
            "\"execution\":\"%s\",\"qualified\":%s,\"response_confirmed\":%s,\"earliest_us\":%llu,\"latest_us\":%llu}",
            i ? "," : "",s.reg,s.function,tx,rx,static_cast<unsigned>(s.txAccepted),executionName(s.execution),
            boolean(s.qualified),boolean(s.responseConfirmed),static_cast<unsigned long long>(s.earliestUs),
            static_cast<unsigned long long>(s.latestUs))) return false;
    }
    if (!append(output_,sizeof(output_),used,"]}")) return false;
    return familyTail(used,operationId,inspection);
}

void Console::tl57PathRoute(uint32_t id, char** args, std::size_t count) noexcept {
    const char* name = "tl57-path";
    if (count == 2 && !std::strcmp(args[1],"help")) {
        std::snprintf(output_,sizeof(output_),
            "{\"type\":\"reply\",\"profile\":\"%s\",\"id\":%lu,\"command\":\"tl57-path\",\"ok\":true,"
            "\"usage\":\"tl57 path read policy|position SLOT|speed SLOT [ADDRESS]; "
            "tl57 path policy interrupt|ignore relative|absolute triggers-inhibited [ADDRESS]; "
            "tl57 path position SLOT TARGET RPM ACCEL_MS DECEL_MS triggers-inhibited [ADDRESS]; "
            "tl57 path speed SLOT SIGNED_RPM ACCEL_MS DECEL_MS triggers-inhibited [ADDRESS]\"}",
            TL57_PROFILE_ID,static_cast<unsigned long>(id));
        emit(); return;
    }
    Tl57SettingsCommand cli;
    auto& c = cli.candidate;
    cli.readOnly = count > 1 && !std::strcmp(args[1],"read");
    std::size_t next = cli.readOnly ? 2 : 1;
    const char* kind = count > next ? args[next++] : "";
    uint32_t slot = 0, rpm = 0, accel = 0, decel = 0;
    MotorControlRS::Rational value;
    bool valid = true;
    if (!std::strcmp(kind,"policy")) {
        c.kind = Tl::SettingsKind::PATH_POLICY;
        if (!cli.readOnly) {
            valid = count >= next + 2 && (!std::strcmp(args[next],"interrupt") || !std::strcmp(args[next],"ignore")) &&
                (!std::strcmp(args[next+1],"relative") || !std::strcmp(args[next+1],"absolute"));
            if (valid && !std::strcmp(args[next],"ignore")) c.policy.busy = Tl::BusyPolicy::IGNORE;
            if (valid && !std::strcmp(args[next+1],"absolute")) c.policy.coordinate = Tl::PathCoordinate::ABSOLUTE;
            next += 2;
        }
    } else if (!std::strcmp(kind,"position") || !std::strcmp(kind,"speed")) {
        const bool position = !std::strcmp(kind,"position");
        c.kind = position ? Tl::SettingsKind::POSITION_SLOT : Tl::SettingsKind::SPEED_SLOT;
        valid = count > next && ConsoleNumbers::number(args[next],slot) && slot < Tl::PATH_SLOTS;
        c.slot = static_cast<uint8_t>(slot);
        ++next;
        if (valid && !cli.readOnly) {
            const std::size_t words = position ? 4 : 3;
            valid = count >= next + words && parseExactNumber(args[next],value) && value.denominator == 1 &&
                (position ? value.numerator >= INT32_MIN && value.numerator <= INT32_MAX :
                            value.numerator >= INT16_MIN && value.numerator <= INT16_MAX) &&
                (!position || (ConsoleNumbers::number(args[next+1],rpm) && rpm <= UINT16_MAX)) &&
                ConsoleNumbers::number(args[next+words-2],accel) && accel <= UINT16_MAX &&
                ConsoleNumbers::number(args[next+words-1],decel) && decel <= UINT16_MAX;
            if (position) {
                c.position.target = static_cast<int32_t>(value.numerator); c.position.speedRpm = static_cast<uint16_t>(rpm);
                c.position.accelerationMs = static_cast<uint16_t>(accel); c.position.decelerationMs = static_cast<uint16_t>(decel);
            } else {
                c.speed.speedRpm = static_cast<int16_t>(value.numerator);
                c.speed.accelerationMs = static_cast<uint16_t>(accel); c.speed.decelerationMs = static_cast<uint16_t>(decel);
            }
            next += words;
        }
    } else { error(id,name,"invalid_kind",TL57_PROFILE_ID); return; }
    if (!valid || !Tl::checkSettings(c)) { error(id,name,"invalid_path_parameters",TL57_PROFILE_ID); return; }
    if (!cli.readOnly && (count <= next || std::strcmp(args[next++],"triggers-inhibited"))) {
        error(id,name,"qualification_required",TL57_PROFILE_ID); return;
    }
    uint32_t address = 0;
    if (!trailingAddress(id, name, TL57_PROFILE_ID, args, count, next, address)) return;
    if (!host_.startTl57Settings) { error(id,name,"unavailable",TL57_PROFILE_ID); return; }
    beginWork();
    uint32_t operation = 0;
    const auto target = static_cast<uint8_t>(address);
    const auto result = availableSlot() == OUTSTANDING_SLOTS ? Action::BUSY :
        host_.startTl57Settings(host_.context,id,target,cli,operation);
    if (result == Action::OK) track(id,operation);
    action(id,name,result,target,operation,false,0,false,TL57_PROFILE_ID);
}

bool Console::reportTl57Settings(uint32_t id, uint8_t address, uint32_t operationId, const Tl57SettingsResult& result,
        const HostTuple* serial, uint32_t generation) noexcept {
    return reportFamilyResult(id,address,operationId,result,serial,generation,&Console::formatTl57Settings);
}

bool Console::formatTl57Settings(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
        const Tl57SettingsResult& result, bool inspection, bool pending) noexcept {
    const auto& s = result.settings;
    std::size_t used = 0;
    if (!familyHead(used,id,commandId,address,operationId,inspection,pending,TL57_PROFILE_ID,"tl57-path","tl57_path") ||
        !append(output_,sizeof(output_),used,
        ",\"path_kind\":\"%s\",\"slot\":%u,\"read_only\":%s,\"configuration_generation\":%lu,\"interrupting_stop_id\":%lu",
        settingsKind(s.candidate.kind),s.candidate.slot,boolean(s.readOnly),
        static_cast<unsigned long>(s.binding.configurationGeneration),static_cast<unsigned long>(result.interruptingStopId))) return false;
    if (pending) return familyTail(used,operationId,inspection,true);
    if (!append(output_,sizeof(output_),used,
        ",\"ok\":%s,\"stale\":%s,\"outcome\":\"%s\",\"effect\":\"%s\",\"status\":\"%s\",\"detail\":%ld,"
        "\"owner_outcome\":\"%s\",\"reason\":\"%s\",\"cancellation\":\"%s\",\"prior_known\":%s,\"readback_known\":%s",
        boolean(!result.stale && s.state == MotorControlRS::ActionState::SUCCEEDED),boolean(result.stale),
        motorOutcome(s.outcome),settingsEffect(Tl::settingsEffect(s)),MotorControlRS::errToString(s.status.code),
        static_cast<long>(s.status.detail),outcomeName(result.outcome),Rtu::reasonName(result.reason),
        cancellationName(result.cancellation),boolean(s.priorKnown),boolean(s.readbackKnown)) ||
        !formatSettingsValue(output_,sizeof(output_),used,s) || !append(output_,sizeof(output_),used,",\"fields\":[")) return false;
    for (uint8_t i = 0; i < s.fieldCount; ++i) {
        const auto& f = s.fields[i];
        if (!append(output_,sizeof(output_),used,"%s{\"reg\":%u,\"count\":%u",i ? "," : "",f.reg,f.count) ||
            (!s.readOnly && !formatRegisterWords(output_,sizeof(output_),used,"desired",f.desired,f.count)) ||
            !formatRegisterWords(output_,sizeof(output_),used,"prior",f.prior,s.priorKnown ? f.count : 0) ||
            !formatRegisterWords(output_,sizeof(output_),used,"readback",f.readback,s.readbackKnown ? f.count : 0) ||
            !append(output_,sizeof(output_),used,",\"changed\":%s,\"execution\":\"%s\"}",boolean(f.changed),
                    executionName(f.execution))) return false;
    }
    if (!append(output_,sizeof(output_),used,"],\"steps\":[")) return false;
    for (uint8_t i = 0; i < s.attempts; ++i) {
        const auto& step = s.steps[i];
        char tx[2*sizeof(step.request)+1], rx[2*sizeof(step.raw)+1];
        hex(step.request,step.requestLength,tx,sizeof(tx)); hex(step.raw,step.length,rx,sizeof(rx));
        if (!append(output_,sizeof(output_),used,
            "%s{\"reg\":%u,\"function\":%u,\"count\":%u,\"tx_hex\":\"%s\",\"rx_hex\":\"%s\",\"tx_accepted\":%u,"
            "\"execution\":\"%s\",\"qualified\":%s,\"response_confirmed\":%s,\"earliest_us\":%llu,\"latest_us\":%llu}",
            i ? "," : "",step.reg,step.function,step.count,tx,rx,static_cast<unsigned>(step.txAccepted),
            executionName(step.execution),boolean(step.qualified),boolean(step.responseConfirmed),
            static_cast<unsigned long long>(step.earliestUs),static_cast<unsigned long long>(step.latestUs))) return false;
    }
    if (!append(output_,sizeof(output_),used,"]}")) return false;
    return familyTail(used,operationId,inspection);
}

void Console::tl57ActionRoute(uint32_t id, char** args, std::size_t count) noexcept {
    using namespace MotorControlRS;
    ActionRequest request;
    const bool stop = !std::strcmp(args[0], "stop");
    std::size_t next = 1;
    if (stop) {
        request.kind = ActionKind::STOP;
        if (count > 1 && !std::strcmp(args[1], "normal")) request.stop.behavior = StopBehavior::PROFILE_NORMAL;
        else if (count > 1 && !std::strcmp(args[1], "emergency")) request.stop.behavior = StopBehavior::PROFILE_EMERGENCY;
        else { error(id, "tl57-action", "unsupported_policy", TL57_PROFILE_ID); return; }
        ++next;
    } else if (!std::strcmp(args[0], "clear-position")) {
        request.kind = ActionKind::CLEAR_POSITION;
        if (count < 2 || std::strcmp(args[1], "triggers-inhibited")) {
            error(id, "tl57-action", "qualification_required", TL57_PROFILE_ID); return;
        }
        request.positionClearQualified = true;
        ++next;
    } else if (!std::strcmp(args[0], "clear-alarm")) request.kind = ActionKind::CLEAR_ALARM;
    else if (!std::strcmp(args[0], "release")) request.kind = ActionKind::RELEASE;
    else request.kind = ActionKind::ENABLE;
    uint32_t address = 0;
    if (!trailingAddress(id, "tl57-action", TL57_PROFILE_ID, args, count, next, address)) return;
    if (!host_.startTl57Action) { error(id, "tl57-action", "unavailable", TL57_PROFILE_ID); return; }
    beginWork();
    uint32_t operation = 0;
    const auto target = static_cast<uint8_t>(address);
    const auto result = availableSlot(false, false, false, stop) == OUTSTANDING_SLOTS ? Action::BUSY :
        host_.startTl57Action(host_.context, id, target, request, operation);
    if (result == Action::OK) track(id, operation, false, false, false, stop);
    if (stop && outputPending()) retainStopReply(id, "tl57-action", result, target, operation, false, 0, false, TL57_PROFILE_ID);
    else action(id, "tl57-action", result, target, operation, false, 0, false, TL57_PROFILE_ID);
}

bool Console::reportTl57Action(uint32_t id, uint8_t address, uint32_t operationId, const Tl57ActionResult& result,
                             const HostTuple* serial, uint32_t generation) noexcept {
    return reportFamilyResult(id, address, operationId, result, serial, generation, &Console::formatTl57Action);
}

bool Console::formatTl57Action(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
        const Tl57ActionResult& result, bool inspection, bool pending) noexcept {
    const auto& a = result.action;
    std::size_t used = 0;
    if (!familyHead(used, id, commandId, address, operationId, inspection, pending, TL57_PROFILE_ID, "tl57-action", "tl57_action") ||
        !append(output_, sizeof(output_), used,
        ",\"action_register\":%u,\"action_word\":%u,\"interrupting_stop_id\":%lu,\"interrupted_operation_id\":%lu", a.reg, a.value,
        static_cast<unsigned long>(result.interruptingStopId), static_cast<unsigned long>(result.interruptedOperationId))) return false;
    if (pending) return familyTail(used, operationId, inspection, true);
    if (!append(output_, sizeof(output_), used,
        ",\"ok\":%s,\"stale\":%s,\"outcome\":\"%s\",\"execution\":\"%s\",\"completion\":\"%s\","
        "\"owner_outcome\":\"%s\",\"reason\":\"%s\",\"cancellation\":\"%s\",\"status\":\"%s\",\"detail\":%ld",
        boolean(!result.stale && a.state == MotorControlRS::ActionState::SUCCEEDED), boolean(result.stale),
        motorOutcome(a.outcome), executionName(a.execution),
        a.completion == MotorControlRS::ActionCompletion::OBSERVED ? "observed" : "not_observed",
        outcomeName(result.outcome), Rtu::reasonName(result.reason), cancellationName(result.cancellation),
        MotorControlRS::errToString(a.status.code), static_cast<long>(a.status.detail))) return false;
    if (a.observed.operationId && !formatState(output_, sizeof(output_), used, a.observed)) return false;
    if (!append(output_, sizeof(output_), used, ",\"steps\":[")) return false;
    for (uint8_t i = 0; i < a.attempts; ++i) {
        const auto& step = a.steps[i];
        char raw[2 * sizeof(step.raw) + 1];
        hex(step.raw, step.length, raw, sizeof(raw));
        if (!append(output_, sizeof(output_), used,
            "%s{\"reg\":%u,\"value\":%u,\"write\":%s,\"rx_hex\":\"%s\",\"tx_accepted\":%u,"
            "\"tx_complete\":%s,\"qualified\":%s,\"response_confirmed\":%s,\"earliest_us\":%llu,\"latest_us\":%llu}",
            i ? "," : "", step.reg, step.value, boolean(step.write), raw, static_cast<unsigned>(step.txAccepted),
            boolean(step.txComplete), boolean(step.qualified), boolean(step.responseConfirmed),
            static_cast<unsigned long long>(step.earliestUs), static_cast<unsigned long long>(step.latestUs))) return false;
    }
    if (!append(output_, sizeof(output_), used, "]}")) return false;
    return familyTail(used, operationId, inspection);
}

bool Console::reportTl57Probe(uint32_t id, uint8_t address, uint32_t operationId, const Tl57ProbeResult& result,
                              const HostTuple* serial, uint32_t generation) noexcept {
    return reportFamilyResult(id, address, operationId, result, serial, generation, &Console::formatTl57Probe);
}

bool Console::formatTl57Probe(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                              const Tl57ProbeResult& result, bool inspection, bool pending) noexcept {
    const auto& obs = result.observation;
    const auto frameError = obs.status.code == MotorControlRS::Err::FRAME_ERROR || obs.status.code == MotorControlRS::Err::CRC_ERROR
        ? static_cast<unsigned>(obs.status.detail) : 0u;
    return formatFamilyProbe(id, commandId, address, operationId, result, inspection, pending,
        TL57_PROFILE_ID, "tl57-probe", "tl57_probe", "raw_version", obs.rawVersionKnown,
        obs.rawVersion, frameError, result.interruptingStopId);
}

bool Console::reportTl57Read(uint32_t id, uint8_t address, uint32_t operationId, const Tl57ReadResult& result,
                             const HostTuple* serial, uint32_t generation) noexcept {
    return reportFamilyResult(id, address, operationId, result, serial, generation, &Console::formatTl57Read);
}

bool Console::formatTl57Read(uint32_t id, uint32_t commandId, uint8_t address, uint32_t operationId,
                             const Tl57ReadResult& result, bool inspection, bool pending) noexcept {
    const auto& read = result.read;
    std::size_t used = 0;
    if (!familyHead(used, id, commandId, address, operationId, inspection, pending, TL57_PROFILE_ID, "tl57-read", "tl57_read") ||
        !append(output_, sizeof(output_), used,
        ",\"read_kind\":\"%s\",\"binding_generation\":%lu,"
        "\"configuration_generation\":%lu,\"reference_generation\":%lu,\"interrupting_stop_id\":%lu", readKind(read.kind),
        static_cast<unsigned long>(read.binding.target.generation),
        static_cast<unsigned long>(read.binding.configurationGeneration),
        static_cast<unsigned long>(read.binding.referenceGeneration), static_cast<unsigned long>(result.interruptingStopId))) return false;
    if (pending) return familyTail(used, operationId, inspection, true);
    const bool ok = read.state == MotorControlRS::ReadState::SUCCEEDED && !result.stale;
    if (!append(output_, sizeof(output_), used,
        ",\"ok\":%s,\"stale\":%s,\"outcome\":\"%s\",\"owner_outcome\":\"%s\",\"reason\":\"%s\","
        "\"cancellation\":\"%s\",\"status\":\"%s\",\"detail\":%ld",
        boolean(ok), boolean(result.stale), readOutcome(read.outcome), outcomeName(result.outcome),
        Rtu::reasonName(result.reason), cancellationName(result.cancellation), MotorControlRS::errToString(read.status.code),
        static_cast<long>(read.status.detail))) return false;
    if (ok && (!append(output_, sizeof(output_), used, ",\"earliest_us\":%llu,\"latest_us\":%llu",
        static_cast<unsigned long long>(read.steps[0].earliestUs),
        static_cast<unsigned long long>(read.steps[read.attempts - 1].latestUs)) ||
        !formatObservation(output_, sizeof(output_), used, read))) return false;
    if (!append(output_, sizeof(output_), used, ",\"steps\":[")) return false;
    for (uint8_t i = 0; i < read.attempts; ++i) {
        const auto& step = read.steps[i];
        char raw[2 * sizeof(step.raw) + 1];
        hex(step.raw, step.length, raw, sizeof(raw));
        if (!append(output_, sizeof(output_), used,
            "%s{\"first\":%u,\"count\":%u,\"rx_hex\":\"%s\",\"received_length\":%u,\"tx_accepted\":%u,"
            "\"qualified\":%s,\"response_confirmed\":%s,\"earliest_us\":%llu,\"latest_us\":%llu,"
            "\"delivered_us\":%llu,\"status\":\"%s\",\"detail\":%ld}",
            i ? "," : "", step.first, step.count, raw, static_cast<unsigned>(step.receivedLength),
            static_cast<unsigned>(step.txAccepted), boolean(step.qualified), boolean(step.responseConfirmed),
            static_cast<unsigned long long>(step.earliestUs), static_cast<unsigned long long>(step.latestUs),
            static_cast<unsigned long long>(step.deliveredUs), MotorControlRS::errToString(step.status.code),
            static_cast<long>(step.status.detail))) return false;
    }
    if (!append(output_, sizeof(output_), used, "]}")) return false;
    return familyTail(used, operationId, inspection);
}
}}
